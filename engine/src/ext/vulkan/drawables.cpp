#if UF_USE_VULKAN
#include <uf/ext/vulkan/vulkan.h>
#include <uf/engine/scene/settings.h>
#include "backend.h"
#include <uf/ext/vulkan/graphic.h>
#include <uf/ext/vulkan/rendermodes/deferred.h>
#include <uf/utils/debug/profile.h>
#include <uf/engine/ext.h>
#include <uf/utils/string/ext.h>
#include <mutex>

// drawables: a registered mesh (the engine's, by reference) drawn in a scene; the graphic (pipelines, bindings, sets) is ours
namespace {
	constexpr size_t MIN_CULLED_DRAWS = 16; // fewer draws cost more to cull than to draw
	constexpr uint8_t BURIED_TICKS = 8; // destroyed once the frames in flight are done with it
	using A = uf::renderer::SceneArray;

	struct Mesh { uf::Mesh* mesh = NULL; bool live = false; };
	struct Held {
		uf::renderer::SceneId scene = 0;
		uf::renderer::MeshId mesh = 0;
		uf::renderer::DrawState state;
		ext::vulkan::Graphic graphic;
		uf::stl::vector<pod::DrawCommand> commands; // the renderer's (updateDraws), what the indirect buffer holds
		uf::stl::vector<uint64_t> bound; // scene arrays as bound, rebound when one is remade
	};
	std::mutex drawablesMutex;
	uf::stl::vector<Mesh> meshes( 1 ); // [0]: none
	uf::stl::vector<uf::renderer::MeshId> unusedMeshes;
	uf::stl::vector<Held*> drawables( 1 ); // [0]: none; pointers, a render mode keeps its graphics' while it records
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
	ext::vulkan::Buffer& arrayOf( const Held& d, A array ) { return ext::vulkan::sceneArray( d.scene, array ); }
	void resetBuffers( ext::vulkan::Shader& shader ) { shader.metadata.aliases.buffers.clear(); }

	// skinning pass buffers (the joints can be remade bigger)
	void bindSkinning( Held& d, const uf::Mesh& mesh ) {
		auto& graphic = d.graphic;
		if ( !graphic.material.hasShader("compute", "skinning") || graphic.metadata.buffers.count("vertexSkinned") == 0 ) return;
		auto& shader = graphic.material.getShader("compute", "skinning");
		struct PushConstant { uint32_t instanceID; uint32_t vertexCount; };
		auto& pushConstant = shader.pushConstants.front().get<PushConstant>();
		pushConstant = {
			.instanceID = d.commands.empty() ? 0u : d.commands.front().instanceID, // its first row
			.vertexCount = (uint32_t) mesh.vertex.count,
		};
		::resetBuffers( shader );
		shader.aliasBuffer( "joints", ::arrayOf( d, A::JOINTS ) );
		shader.aliasBuffer( "verticesInPos", graphic.buffers.at( graphic.metadata.buffers.at("vertex[position]") ) );
		shader.aliasBuffer( "verticesInJoints", graphic.buffers.at( graphic.metadata.buffers.at("vertex[joints]") ) );
		shader.aliasBuffer( "verticesInWeights", graphic.buffers.at( graphic.metadata.buffers.at("vertex[weights]") ) );
		shader.aliasBuffer( "verticesOutPos", graphic.buffers.at( graphic.metadata.buffers.at("vertexSkinned") ) );
		shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
	}

	// the engine's shaders, plus ours (depth, culling, baking, rt skinning)
	void attachShaders( Held& d, uf::Mesh& mesh ) {
		auto& graphic = d.graphic;
		const auto& state = d.state;
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( state.vertex, ext::vulkan::enums::Shader::VERTEX );
		graphic.material.attachShader( state.fragment, ext::vulkan::enums::Shader::FRAGMENT );
		if ( !state.geometry.empty() && ext::vulkan::device.enabledFeatures.geometryShader ) graphic.material.attachShader( state.geometry, ext::vulkan::enums::Shader::GEOMETRY );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		graphic.material.getShader("vertex").setSpecializationConstants({ { "PASSES", uint32_t( 6 ) } });
		graphic.material.getShader("fragment").setSpecializationConstants({ { "TEXTURES", uf::scene::settings.max.textures2D }, { "CUBEMAPS", uf::scene::settings.max.texturesCube } });

		// depth only (shadow maps)
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( state.depth, ext::vulkan::enums::Shader::FRAGMENT, "depth" );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		graphic.material.getShader("fragment", "depth").setSpecializationConstants({ { "TEXTURES", uf::scene::settings.max.textures2D } });

		if ( ext::vulkan::settings::pipelines::culling && graphic.descriptor.inputs.indirect.count >= ::MIN_CULLED_DRAWS ) {
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			const uf::stl::string culling = !state.culling.empty() ? state.culling : uf::io::resolveURI( ext::vulkan::settings::pipelines::occlusion ? "/graph/cull/occlusion.comp.spv" : "/graph/cull/comp.spv" ); // the engine's, else ours
			graphic.material.attachShader( culling, ext::vulkan::enums::Shader::COMPUTE, ext::vulkan::settings::pipelines::names::culling );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
		}
		if ( state.baking ) {
			uf::stl::string vertexShaderFilename = uf::io::resolveURI("/graph/baking/vert.spv");
			uf::stl::string fragmentShaderFilename = uf::io::resolveURI("/graph/baking/frag.spv"); // surface pass: which face each texel is of
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( vertexShaderFilename, ext::vulkan::enums::Shader::VERTEX, "baking" );
			graphic.material.attachShader( fragmentShaderFilename, ext::vulkan::enums::Shader::FRAGMENT, "baking" );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			graphic.material.getShader("vertex", "baking").setSpecializationConstants({ { "PASSES", uint32_t( 6 ) } });
		}
		// rt: a skinned mesh is skinned into its own buffer, its BLAS built from that
		if ( ext::vulkan::settings::pipelines::rt && mesh.vertex.count ) {
			if ( state.skinned ) {
				graphic.material.attachShader( state.skinning, ext::vulkan::enums::Shader::COMPUTE, "skinning" );
				graphic.descriptor.bind.width = mesh.vertex.count;
				graphic.descriptor.bind.height = 1;
				graphic.descriptor.bind.depth = 1;
				uf::Mesh::Attribute vertexPos;
				for ( auto& attribute : graphic.descriptor.inputs.vertex.attributes ) if ( attribute.buffer >= 0 && attribute.descriptor.name == "position" ) vertexPos = attribute;
				auto& source = mesh.buffers[vertexPos.buffer];
				const size_t skinned = graphic.initializeBuffer( (const void*) source.data(), source.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR );
				graphic.metadata.buffers["vertexSkinned"] = skinned;
				::bindSkinning( d, mesh );
			}
			graphic.generateBottomAccelerationStructures();
		}
	}

	// bind buffers: the scene's arrays, its own indirect buffer
	void bindBuffers( Held& d, uf::Mesh& mesh ) {
		auto& graphic = d.graphic;
		ext::vulkan::Buffer* indirect = NULL;
		for ( auto& buffer : graphic.buffers ) if ( !indirect && buffer.usage & ext::vulkan::enums::Buffer::INDIRECT ) indirect = &buffer;
		{
			auto& shader = graphic.material.getShader("vertex");
			::resetBuffers( shader );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			if ( indirect ) shader.aliasBuffer( "drawCommands", *indirect );
			shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "objects", ::arrayOf( d, A::OBJECTS ) );
			shader.aliasBuffer( "joints", ::arrayOf( d, A::JOINTS ) );
		}
		{
			auto& shader = graphic.material.getShader("fragment");
			::resetBuffers( shader );
			shader.aliasBuffer( "drawCommands", ::arrayOf( d, A::DRAW_COMMANDS ) );
			shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "addresses", ::arrayOf( d, A::ADDRESSES ) );
			shader.aliasBuffer( "materials", ::arrayOf( d, A::MATERIALS ) );
			shader.aliasBuffer( "textures", ::arrayOf( d, A::TEXTURES ) );
			shader.aliasBuffer( "lights", ::arrayOf( d, A::LIGHTS ) );
			shader.aliasBuffer( "objects", ::arrayOf( d, A::OBJECTS ) );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			if ( shader.hasUniform( "SceneTime" ) ) shader.aliasBuffer( "sceneTime", ::arrayOf( d, A::TIME ) );
			if ( shader.hasUniform( "UBO" ) ) shader.aliasBuffer( "ubo", ext::vulkan::sceneSettings( d.scene ) );
			shader.textures.clear();
			if ( shader.hasTexture( "samplerNoise" ) ) shader.addTexture( "samplerNoise" ).aliasTexture( ext::vulkan::sceneNoise( d.scene ) );
		}
		{
			auto& shader = graphic.material.getShader("fragment", "depth");
			::resetBuffers( shader );
			shader.aliasBuffer( "drawCommands", ::arrayOf( d, A::DRAW_COMMANDS ) );
			shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "addresses", ::arrayOf( d, A::ADDRESSES ) );
			shader.aliasBuffer( "materials", ::arrayOf( d, A::MATERIALS ) );
			shader.aliasBuffer( "textures", ::arrayOf( d, A::TEXTURES ) );
			shader.aliasBuffer( "lights", ::arrayOf( d, A::LIGHTS ) );
		}
		if ( ext::vulkan::settings::pipelines::culling && indirect && graphic.descriptor.inputs.indirect.count >= ::MIN_CULLED_DRAWS ) {
			auto& shader = graphic.material.getShader("compute", ext::vulkan::settings::pipelines::names::culling);
			::resetBuffers( shader );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			shader.aliasBuffer( "drawCommands", *indirect );
			shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "objects", ::arrayOf( d, A::OBJECTS ) );
			shader.textures.clear();
			// last frame's depth: the one view's, until a drawable is drawn by more than one
			if ( ext::vulkan::settings::pipelines::occlusion && ext::vulkan::hasRenderMode( "", true ) ) shader.addTexture( "samplerDepth" ).aliasTexture( ( (ext::vulkan::DeferredRenderMode&) ext::vulkan::getRenderMode( "", true ) ).depthPyramid );
		}
		if ( graphic.material.hasShader("vertex", "baking") ) {
			{
				auto& shader = graphic.material.getShader("vertex", "baking");
				::resetBuffers( shader );
				shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
				if ( indirect ) shader.aliasBuffer( "drawCommands", *indirect );
				shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
				shader.aliasBuffer( "objects", ::arrayOf( d, A::OBJECTS ) );
				shader.aliasBuffer( "joints", ::arrayOf( d, A::JOINTS ) );
			}
			{
				// instances for their pages; it writes to BAKE_SET
				auto& shader = graphic.material.getShader("fragment", "baking");
				::resetBuffers( shader );
				shader.textures.clear();
				shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
			}
		}
		::bindSkinning( d, mesh );
		d.bound.clear();
		for ( size_t i = 0; i < (size_t) A::COUNT; ++i ) d.bound.emplace_back( (uint64_t) ::arrayOf( d, (A) i ).buffer );
	}

	// device addresses of its buffers (the deferred pass reads vertices by them); drawID is the renderer's to set
	bool addressesOf( const Held& d, const uf::Mesh& mesh, pod::Instance::Addresses& addresses ) {
		const auto& graphic = d.graphic;
		if ( !ext::vulkan::settings::invariant::deviceAddressing || !mesh.indirect.count ) return false;
		addresses = {};
		if ( mesh.vertex.count ) for ( auto& attribute : graphic.descriptor.inputs.vertex.attributes ) {
			if ( attribute.buffer < 0 || !graphic.buffers.at( attribute.buffer ).buffer ) continue; // none made: nothing in it
			const auto address = graphic.buffers.at( attribute.buffer ).getAddress();
			if ( attribute.descriptor.name == "position" ) addresses.position = address;
			else if ( attribute.descriptor.name == "uv" ) addresses.uv = address;
			else if ( attribute.descriptor.name == "color" ) addresses.color = address;
			else if ( attribute.descriptor.name == "st" ) addresses.st = address;
			else if ( attribute.descriptor.name == "normal" ) addresses.normal = address;
			else if ( attribute.descriptor.name == "tangent" ) addresses.tangent = address;
			else if ( attribute.descriptor.name == "joints" ) addresses.joints = address;
			else if ( attribute.descriptor.name == "weights" ) addresses.weights = address;
		}
		if ( mesh.index.count && graphic.buffers.at( graphic.descriptor.inputs.index.attributes.front().buffer ).buffer ) addresses.index = graphic.buffers.at( graphic.descriptor.inputs.index.attributes.front().buffer ).getAddress();
		addresses.indirect = graphic.buffers.at( graphic.descriptor.inputs.indirect.attributes.front().buffer ).getAddress();
		return true;
	}

	// the renderer's commands, not the mesh's: into the indirect buffer, the BLAS's rows, the skinning push constant
	// (initializeMesh/updateMesh take the engine mesh's commands, whose instanceIDs are its own)
	void useCommands( Held& d ) {
		auto& graphic = d.graphic;
		auto& indirect = graphic.descriptor.inputs.indirect;
		if ( d.commands.empty() || indirect.attributes.empty() ) return;
		auto& attribute = indirect.attributes.front();
		attribute.pointer = (uint8_t*) d.commands.data();
		attribute.length = d.commands.size() * sizeof(pod::DrawCommand);
		indirect.count = d.commands.size();
		auto found = graphic.metadata.buffers.find( "indirect[" + attribute.descriptor.name + "]" );
		if ( found != graphic.metadata.buffers.end() ) graphic.updateBuffer( (const void*) attribute.pointer, attribute.length, found->second );
		auto& bottoms = graphic.accelerationStructures.bottoms;
		for ( size_t i = 0; i < bottoms.size() && i < d.commands.size(); ++i ) {
			bottoms[i].instanceID = d.commands[i].instanceID;
			bottoms[i].instances = std::max<uint32_t>( 1u, std::max( d.commands[i].total, d.commands[i].instances ) );
		}
		if ( graphic.material.hasShader("compute", "skinning") && graphic.metadata.buffers.count("vertexSkinned") > 0 ) {
			struct PushConstant { uint32_t instanceID; uint32_t vertexCount; };
			graphic.material.getShader("compute", "skinning").pushConstants.front().get<PushConstant>().instanceID = d.commands.front().instanceID;
		}
	}

	ext::vulkan::enums::CullMode::type_t cullOf( uf::renderer::Cull cull ) {
		switch ( cull ) {
			case uf::renderer::Cull::NONE: return ext::vulkan::enums::CullMode::NONE;
			case uf::renderer::Cull::FRONT: return ext::vulkan::enums::CullMode::FRONT;
			case uf::renderer::Cull::BOTH: return ext::vulkan::enums::CullMode::BOTH;
			default: return ext::vulkan::enums::CullMode::BACK;
		}
	}
}

uf::renderer::MeshId ext::vulkan::registerMesh( const uf::Mesh& mesh ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	uint32_t slot;
	if ( !::unusedMeshes.empty() ) { slot = ::unusedMeshes.back(); ::unusedMeshes.pop_back(); }
	else { slot = (uint32_t) ::meshes.size(); ::meshes.emplace_back(); ::meshGenerations.emplace_back( 1 ); }
	::meshes[slot] = { const_cast<uf::Mesh*>( &mesh ), true };
	return ( ::meshGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::vulkan::destroyMesh( uf::renderer::MeshId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	if ( !::meshOf( id ) ) return;
	const uint32_t slot = id & SLOT_MASK;
	::meshes[slot] = {};
	::meshGenerations[slot] = ::nextGeneration( ::meshGenerations[slot] );
	::unusedMeshes.emplace_back( slot );
}
uf::renderer::DrawableId ext::vulkan::addDrawable( uf::renderer::SceneId scene, uf::renderer::MeshId meshId, const uf::renderer::DrawState& state ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* held = ::meshOf( meshId );
	if ( !held ) return 0;
	auto& mesh = *held->mesh;
	auto* d = new Held;
	d->scene = scene; d->mesh = meshId; d->state = state;
	auto& graphic = d->graphic;
	graphic.initialize();
	graphic.initializeMesh( mesh );
	graphic.device = &ext::vulkan::device;
	graphic.material.device = &ext::vulkan::device;
	graphic.descriptor.frontFace = state.clockwise ? ext::vulkan::enums::Face::CW : ext::vulkan::enums::Face::CCW;
	graphic.descriptor.cullMode = ::cullOf( state.cull );
	if ( state.sky ) graphic.descriptor.aux = 1;
	if ( state.forward ) graphic.descriptor.renderTarget = 1;
	if ( state.giStatic ) graphic.material.metadata.json["gi"]["static"] = true;
	::attachShaders( *d, mesh );
	::bindBuffers( *d, mesh );
	graphic.process = true;

	uint32_t slot;
	if ( !::unusedDrawables.empty() ) { slot = ::unusedDrawables.back(); ::unusedDrawables.pop_back(); }
	else { slot = (uint32_t) ::drawables.size(); ::drawables.emplace_back(); ::drawableGenerations.emplace_back( 1 ); }
	::drawables[slot] = d;
	return ( ::drawableGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::vulkan::removeDrawable( uf::renderer::DrawableId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d ) return;
	const uint32_t slot = id & SLOT_MASK;
	::drawables[slot] = NULL;
	::drawableGenerations[slot] = ::nextGeneration( ::drawableGenerations[slot] );
	::unusedDrawables.emplace_back( slot );
	::graveyard.emplace_back( Buried{ d } ); // no new command buffer has it; the ones in flight still draw it
	ext::vulkan::states::rebuild = true;
}
// a mesh streamed in or changed: its drawables' buffers again, rebound where remade
bool ext::vulkan::updateMesh( uf::renderer::MeshId meshId, const uf::Mesh& given ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* held = ::meshOf( meshId );
	if ( !held ) return false;
	held->mesh = const_cast<uf::Mesh*>( &given );
	auto& mesh = *held->mesh;
	bool rebuilt = false;
	for ( auto* d : ::drawables ) {
		if ( !d || d->mesh != meshId ) continue;
		const bool remade = d->graphic.updateMesh( mesh );
		::useCommands( *d ); // updateMesh wrote the mesh's own commands
		if ( !remade ) continue;
		::bindBuffers( *d, mesh );
		d->graphic.updateAllDescriptorSets();
		rebuilt = true;
	}
	if ( rebuilt ) ext::vulkan::states::rebuild = true;
	return rebuilt;
}
void ext::vulkan::updateDraws( uf::renderer::DrawableId id, const pod::DrawCommand* commands, size_t count ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d || !::meshOf( d->mesh ) ) return;
	d->commands.assign( commands, commands + count );
	::useCommands( *d );
}
bool ext::vulkan::addressesOf( uf::renderer::DrawableId id, pod::Instance::Addresses& addresses ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d || !::meshOf( d->mesh ) ) return false;
	return ::addressesOf( *d, *::meshOf( d->mesh )->mesh, addresses );
}
// what the render modes record (initialized, or not yet: the tick makes their pipelines)
void ext::vulkan::drawableGraphics( uf::stl::vector<ext::vulkan::Graphic*>& out, bool initialized, uf::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || !d->graphic.process || d->graphic.initialized != initialized || ( scene && d->scene != scene ) || !ext::vulkan::sceneLive( d->scene ) || !::meshOf( d->mesh ) ) continue; // a scene or mesh let go of: its drawables go a frame on
		out.emplace_back( &d->graphic );
	}
}
// rebind a scene's drawables (what they bake into changed), unmade ones too
void ext::vulkan::rebindDrawables( uf::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || d->scene != scene || !::meshOf( d->mesh ) ) continue;
		::bindBuffers( *d, *::meshOf( d->mesh )->mesh );
		if ( d->graphic.initialized ) d->graphic.updateAllDescriptorSets();
	}
}
// a bake tracing rays with `rt` off: BLASes for a scene's drawables made without them (skinned ones move: not baked)
void ext::vulkan::traceDrawables( uf::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || d->scene != scene || !d->graphic.initialized || d->state.skinned || !::meshOf( d->mesh ) ) continue;
		if ( !::meshOf( d->mesh )->mesh->vertex.count || !d->graphic.accelerationStructures.bottoms.empty() ) continue;
		d->graphic.generateBottomAccelerationStructures();
	}
}
// a render mode gone (a bake's): drop every drawable's pipelines and sets for it
void ext::vulkan::releaseRenderModeDrawables( const uf::stl::string& name ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) if ( d ) d->graphic.releaseRenderMode( name );
}
// each tick: rebind to remade scene arrays, destroy the buried; all: every one (shutdown)
void ext::vulkan::tickDrawables( bool all ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	size_t rebound = 0, written = 0;
	if ( !all ) for ( auto* d : ::drawables ) {
		if ( !d || !d->graphic.initialized || !ext::vulkan::sceneLive( d->scene ) || !::meshOf( d->mesh ) ) continue;
		bool same = d->bound.size() == (size_t) A::COUNT;
		for ( size_t i = 0; same && i < (size_t) A::COUNT; ++i ) same = d->bound[i] == (uint64_t) ::arrayOf( *d, (A) i ).buffer;
		if ( same ) continue;
		::bindBuffers( *d, *::meshOf( d->mesh )->mesh );
		written += d->graphic.updateAllDescriptorSets();
		++rebound;
	}
	if ( rebound ) uf::profile::count( "graph graphics bound to buffers made again", int64_t( rebound ) );
	if ( written ) uf::profile::count( "graph descriptor sets written", int64_t( written ) );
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
