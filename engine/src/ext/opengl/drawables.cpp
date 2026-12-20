#if UF_USE_OPENGL
#include <uf/ext/opengl/opengl.h>
#include "backend.h"
#include <uf/ext/opengl/graphic.h>
#include <uf/utils/debug/profile.h>
#include <mutex>

// drawables: a registered mesh (the engine's, by reference: GL draws from its arrays) drawn in a scene; the graphic is ours
namespace {
	constexpr uint8_t BURIED_TICKS = 8; // destroyed once nothing recorded uses it
	using A = uf::renderer::SceneArray;

	struct Mesh { uf::Mesh* mesh = NULL; bool live = false; };
	struct Held {
		uf::renderer::SceneId scene = 0;
		uf::renderer::MeshId mesh = 0;
		uf::renderer::DrawState state;
		ext::opengl::Graphic graphic;
		uf::stl::vector<pod::DrawCommand> commands; // the renderer's (updateDraws), what it draws instead of the mesh's
		uf::stl::vector<uint64_t> bound; // scene arrays as bound
		uint32_t images = 0; // scene images version as bound
	};
	std::mutex drawablesMutex;
	uf::stl::vector<Mesh> meshes( 1 ); // [0]: none
	uf::stl::vector<uf::renderer::MeshId> unusedMeshes;
	uf::stl::vector<Held*> drawables( 1 ); // [0]: none
	uf::stl::vector<uf::renderer::DrawableId> unusedDrawables;
	struct Buried { Held* drawable = NULL; uint8_t ticks = BURIED_TICKS; };
	uf::stl::vector<Buried> graveyard;

	// id = slot | generation << SLOT_BITS, so a stale id (an entity collected a frame after its scene) names nothing
	constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
	uf::stl::vector<uint32_t> drawableGenerations( 1, 1 ), meshGenerations( 1, 1 );
	uint32_t nextGeneration( uint32_t g ) { const uint32_t n = ( g + 1 ) & ( ~0u >> SLOT_BITS ); return n ? n : 1; }
	Held* drawableOf( uf::renderer::DrawableId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::drawables.size() && ::drawableGenerations[slot] == ( id >> SLOT_BITS ) ? ::drawables[slot] : NULL;
	}
	Mesh* meshOf( uf::renderer::MeshId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::meshes.size() && ::meshes[slot].live && ::meshGenerations[slot] == ( id >> SLOT_BITS ) ? &::meshes[slot] : NULL;
	}
	ext::opengl::Buffer& arrayOf( const Held& d, A array ) { return ext::opengl::sceneArray( d.scene, array ); }
	void resetBuffers( ext::opengl::Shader& shader ) { shader.metadata.aliases.buffers.clear(); }

	// textures: the scene's images, 2D then cubes (index = place among its kind); fixed function draws no cube, those stay empty
	void bindTextures( Held& d ) {
		static thread_local uf::stl::vector<uf::renderer::TextureId> flat, cubes;
		int32_t sky = -1;
		if ( !ext::opengl::sceneImages( d.scene, flat, cubes, sky ) ) { flat.clear(); cubes.clear(); }
		d.images = ext::opengl::sceneImagesVersion( d.scene );
		auto& textures = d.graphic.material.textures;
		textures.clear();
		for ( auto id : flat ) {
			auto& texture = textures.emplace_back();
			if ( !ext::opengl::textureOf( id, texture ) ) texture.aliasTexture( ext::opengl::Texture2D::empty );
		}
		for ( size_t i = 0; i < cubes.size(); ++i ) textures.emplace_back().aliasTexture( ext::opengl::Texture() );
	}
	void bindBuffers( Held& d ) {
		auto& graphic = d.graphic;
		{
			auto& shader = graphic.material.getShader("vertex");
			::resetBuffers( shader );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "object", ::arrayOf( d, A::OBJECTS ) );
			shader.aliasBuffer( "joint", ::arrayOf( d, A::JOINTS ) );
		}
		{
			auto& shader = graphic.material.getShader("fragment");
			::resetBuffers( shader );
			shader.aliasBuffer( "drawCommands", ::arrayOf( d, A::DRAW_COMMANDS ) );
			shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "addresses", ::arrayOf( d, A::ADDRESSES ) );
			shader.aliasBuffer( "material", ::arrayOf( d, A::MATERIALS ) );
			shader.aliasBuffer( "texture", ::arrayOf( d, A::TEXTURES ) );
			shader.aliasBuffer( "light", ::arrayOf( d, A::LIGHTS ) );
			shader.aliasBuffer( "object", ::arrayOf( d, A::OBJECTS ) );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			if ( shader.hasUniform( "SceneTime" ) ) shader.aliasBuffer( "sceneTime", ::arrayOf( d, A::TIME ) );
		}
		d.bound.clear();
		for ( size_t i = 0; i < (size_t) A::COUNT; ++i ) d.bound.emplace_back( (uint64_t) ::arrayOf( d, (A) i ).buffer );
	}
	// draw the renderer's commands, not the mesh's (initializeMesh/updateMesh point at the mesh's, whose instanceIDs are its own); CPU skinning reads them too
	void useCommands( Held& d ) {
		auto& indirect = d.graphic.descriptor.inputs.indirect;
		if ( d.commands.empty() || indirect.attributes.empty() ) return;
		auto& attribute = indirect.attributes.front();
		attribute.pointer = (uint8_t*) d.commands.data();
		attribute.length = d.commands.size() * sizeof(pod::DrawCommand);
		indirect.count = d.commands.size();
	}
	ext::opengl::enums::CullMode::type_t cullOf( uf::renderer::Cull cull ) {
		switch ( cull ) {
			case uf::renderer::Cull::NONE: return ext::opengl::enums::CullMode::NONE;
			case uf::renderer::Cull::FRONT: return ext::opengl::enums::CullMode::FRONT;
			case uf::renderer::Cull::BOTH: return ext::opengl::enums::CullMode::BOTH;
			default: return ext::opengl::enums::CullMode::BACK;
		}
	}
}

uf::renderer::MeshId ext::opengl::registerMesh( const uf::Mesh& mesh ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	uint32_t slot;
	if ( !::unusedMeshes.empty() ) { slot = ::unusedMeshes.back(); ::unusedMeshes.pop_back(); }
	else { slot = (uint32_t) ::meshes.size(); ::meshes.emplace_back(); ::meshGenerations.emplace_back( 1 ); }
	::meshes[slot] = { const_cast<uf::Mesh*>( &mesh ), true };
	return ( ::meshGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::opengl::destroyMesh( uf::renderer::MeshId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	if ( !::meshOf( id ) ) return;
	const uint32_t slot = id & SLOT_MASK;
	::meshes[slot] = {};
	::meshGenerations[slot] = ::nextGeneration( ::meshGenerations[slot] );
	::unusedMeshes.emplace_back( slot );
}
uf::renderer::DrawableId ext::opengl::addDrawable( uf::renderer::SceneId scene, uf::renderer::MeshId meshId, const uf::renderer::DrawState& state ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* held = ::meshOf( meshId );
	if ( !held ) return 0;
	auto& mesh = *held->mesh;
	auto* d = new Held;
	d->scene = scene; d->mesh = meshId; d->state = state;
	auto& graphic = d->graphic;
	graphic.initialize();
	graphic.initializeMesh( mesh );
	graphic.device = &ext::opengl::device;
	graphic.material.device = &ext::opengl::device;
	graphic.descriptor.frontFace = state.clockwise ? ext::opengl::enums::Face::CW : ext::opengl::enums::Face::CCW;
	graphic.descriptor.cullMode = ::cullOf( state.cull );
	if ( state.sky ) graphic.descriptor.aux = 1;
	if ( state.forward ) graphic.descriptor.renderTarget = 1;
	if ( state.giStatic ) graphic.material.metadata.json["gi"]["static"] = true;
	::bindTextures( *d );
	graphic.material.metadata.autoInitializeUniformBuffers = false;
	graphic.material.attachShader( state.vertex, ext::opengl::enums::Shader::VERTEX );
	graphic.material.attachShader( state.fragment, ext::opengl::enums::Shader::FRAGMENT );
	graphic.material.metadata.autoInitializeUniformBuffers = true;
	::bindBuffers( *d );
	graphic.process = true;

	uint32_t slot;
	if ( !::unusedDrawables.empty() ) { slot = ::unusedDrawables.back(); ::unusedDrawables.pop_back(); }
	else { slot = (uint32_t) ::drawables.size(); ::drawables.emplace_back(); ::drawableGenerations.emplace_back( 1 ); }
	::drawables[slot] = d;
	return ( ::drawableGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::opengl::removeDrawable( uf::renderer::DrawableId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d ) return;
	const uint32_t slot = id & SLOT_MASK;
	::drawables[slot] = NULL;
	::drawableGenerations[slot] = ::nextGeneration( ::drawableGenerations[slot] );
	::unusedDrawables.emplace_back( slot );
	::graveyard.emplace_back( Buried{ d } );
	ext::opengl::states::rebuild = true;
}
// GL draws from the mesh's arrays as it records: pointed at them again (they may have moved), recorded again
bool ext::opengl::updateMesh( uf::renderer::MeshId meshId, const uf::Mesh& given ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* held = ::meshOf( meshId );
	if ( !held ) return false;
	held->mesh = const_cast<uf::Mesh*>( &given );
	bool rebuilt = false;
	for ( auto* d : ::drawables ) {
		if ( !d || d->mesh != meshId ) continue;
		if ( d->graphic.updateMesh( *held->mesh ) ) rebuilt = true;
		::useCommands( *d );
	}
	if ( rebuilt ) ext::opengl::states::rebuild = true;
	return rebuilt;
}
void ext::opengl::updateDraws( uf::renderer::DrawableId id, const pod::DrawCommand* commands, size_t count ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d ) return;
	d->commands.assign( commands, commands + count );
	::useCommands( *d );
	ext::opengl::states::rebuild = true;
}
void ext::opengl::drawableGraphics( uf::stl::vector<ext::opengl::Graphic*>& out, bool initialized ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	uf::renderer::SceneId scene = 0; bool live = false; // asked again only for another scene: each ask takes the scenes' lock
	for ( auto* d : ::drawables ) {
		if ( !d || !d->graphic.process || d->graphic.initialized != initialized || !::meshOf( d->mesh ) ) continue;
		if ( d->scene != scene ) { scene = d->scene; live = ext::opengl::sceneLive( scene ); }
		if ( !live ) continue; // a scene or mesh let go of: its drawables go a frame on
		out.emplace_back( &d->graphic );
	}
}
// each tick: rebind to reallocated scene arrays and changed images, destroy the buried; all: every one (shutdown)
void ext::opengl::tickDrawables( bool all ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	// each scene asked once a tick, not per drawable: each ask takes the scenes' lock, which was most of the Dreamcast's renderer tick
	struct Seen { uf::renderer::SceneId scene = 0; bool live = false; uint32_t images = 0; uint64_t arrays[(size_t) A::COUNT] = {}; };
	static uf::stl::vector<Seen> seen; // (the renderer's tick is one thread's)
	seen.clear();
	auto seenOf = []( uf::renderer::SceneId id ) -> const Seen& {
		for ( auto& s : seen ) if ( s.scene == id ) return s;
		auto& s = seen.emplace_back();
		s.scene = id;
		s.live = ext::opengl::sceneLive( id );
		if ( !s.live ) return s;
		for ( size_t i = 0; i < (size_t) A::COUNT; ++i ) s.arrays[i] = (uint64_t) ext::opengl::sceneArray( id, (A) i ).buffer;
		s.images = ext::opengl::sceneImagesVersion( id );
		return s;
	};
	if ( !all ) for ( auto* d : ::drawables ) {
		if ( !d || !::meshOf( d->mesh ) ) continue;
		const Seen& s = seenOf( d->scene );
		if ( !s.live ) continue;
		bool same = d->bound.size() == (size_t) A::COUNT;
		for ( size_t i = 0; same && i < (size_t) A::COUNT; ++i ) same = d->bound[i] == s.arrays[i];
		if ( !same ) { ::bindBuffers( *d ); ext::opengl::states::rebuild = true; }
		if ( d->images != s.images ) { ::bindTextures( *d ); ext::opengl::states::rebuild = true; }
	}
	for ( size_t i = 0; i < ::graveyard.size(); ) {
		auto& b = ::graveyard[i];
		if ( !all && b.ticks-- > 0 ) { ++i; continue; }
		b.drawable->graphic.destroy();
		delete b.drawable;
		b = ::graveyard.back(); ::graveyard.pop_back();
	}
	if ( !all ) return;
	for ( auto*& d : ::drawables ) if ( d ) { d->graphic.destroy(); delete d; d = NULL; }
	::drawables.clear(); ::drawables.resize( 1 ); ::unusedDrawables.clear(); ::drawableGenerations.assign( 1, 1 );
	::meshes.clear(); ::meshes.resize( 1 ); ::unusedMeshes.clear(); ::meshGenerations.assign( 1, 1 );
}
#endif
