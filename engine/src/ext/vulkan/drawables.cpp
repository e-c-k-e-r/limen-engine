#if LIMEN_USE_VULKAN
#include <limen/ext/vulkan/vulkan.h>
#include <limen/engine/scene/settings.h>
#include "backend.h"
#include <limen/ext/vulkan/graphic.h>
#include <limen/ext/vulkan/rendermodes/deferred.h>
#include <limen/utils/debug/profile.h>
#include <limen/engine/ext.h>
#include <limen/utils/string/ext.h>
#include <mutex>

// drawables: a registered mesh (the engine's, by reference) drawn in a scene; the graphic (pipelines, bindings, sets) is ours
namespace {
	constexpr size_t MIN_CULLED_DRAWS = 16; // fewer draws cost more to cull than to draw
	constexpr uint8_t BURIED_TICKS = 8; // destroyed once the frames in flight are done with it
	using A = limen::renderer::SceneArray;

	struct Mesh { limen::Mesh* mesh = NULL; bool live = false; };
	struct Held {
		limen::renderer::SceneId scene = 0;
		limen::renderer::MeshId mesh = 0;
		limen::renderer::DrawState state;
		ext::vulkan::Graphic graphic;
		limen::stl::vector<pod::DrawCommand> commands; // the renderer's (updateDraws), what the indirect buffer holds
		limen::stl::vector<uint64_t> bound; // scene arrays as bound, rebound when one is reallocated
		uint32_t skinnedObjects = 0; // rt: the objects its skinned vertices are for, a copy and a BLAS a draw each (0: none skinned)
	};
	// the rt skinning's push constant: its first object's row, its vertices, its objects (the rows after the first, each skinned into its own copy)
	struct SkinningPush { uint32_t instanceID; uint32_t vertexCount; uint32_t objects; };
	std::mutex drawablesMutex;
	limen::stl::vector<Mesh> meshes( 1 ); // [0]: none
	limen::stl::vector<limen::renderer::MeshId> unusedMeshes;
	limen::stl::vector<Held*> drawables( 1 ); // [0]: none; pointers, a render mode keeps its graphics' while it records
	limen::stl::vector<limen::renderer::DrawableId> unusedDrawables;
	struct Buried { Held* drawable = NULL; uint8_t ticks = BURIED_TICKS; };
	limen::stl::vector<Buried> graveyard;

	// id = slot | generation << SLOT_BITS, so a stale id (an entity collected a frame after its scene) names nothing
	constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
	limen::stl::vector<uint32_t> drawableGenerations( 1, 1 ), meshGenerations( 1, 1 );
	uint32_t nextGeneration( uint32_t g ) { const uint32_t n = ( g + 1 ) & ( ~0u >> SLOT_BITS ); return n ? n : 1; }
	Held* drawableOf( limen::renderer::DrawableId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::drawables.size() && ::drawableGenerations[slot] == ( id >> SLOT_BITS ) ? ::drawables[slot] : NULL;
	}
	Mesh* meshOf( limen::renderer::MeshId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::meshes.size() && ::meshes[slot].live && ::meshGenerations[slot] == ( id >> SLOT_BITS ) ? &::meshes[slot] : NULL;
	}
	ext::vulkan::Buffer& arrayOf( const Held& d, A array ) { return ext::vulkan::sceneArray( d.scene, array ); }
	void resetBuffers( ext::vulkan::Shader& shader ) { shader.metadata.aliases.buffers.clear(); }

	// skinning pass buffers (the joints can be reallocated bigger)
	void bindSkinning( Held& d, const limen::Mesh& mesh ) {
		auto& graphic = d.graphic;
		if ( !graphic.material.hasShader("compute", "skinning") || graphic.metadata.buffers.count("vertexSkinned") == 0 ) return;
		auto& shader = graphic.material.getShader("compute", "skinning");
		auto& pushConstant = shader.pushConstants.front().get<SkinningPush>();
		pushConstant = {
			.instanceID = d.commands.empty() ? 0u : d.commands.front().instanceID, // its first row
			.vertexCount = (uint32_t) mesh.vertex.count,
			.objects = std::max<uint32_t>( 1u, d.skinnedObjects ),
		};
		::resetBuffers( shader );
		shader.aliasBuffer( "joints", ::arrayOf( d, A::JOINTS ) );
		shader.aliasBuffer( "verticesInPos", graphic.buffers.at( graphic.metadata.buffers.at("vertex[position]") ) );
		shader.aliasBuffer( "verticesInJoints", graphic.buffers.at( graphic.metadata.buffers.at("vertex[joints]") ) );
		shader.aliasBuffer( "verticesInWeights", graphic.buffers.at( graphic.metadata.buffers.at("vertex[weights]") ) );
		shader.aliasBuffer( "verticesOutPos", graphic.buffers.at( graphic.metadata.buffers.at("vertexSkinned") ) );
		shader.aliasBuffer( "instances", ::arrayOf( d, A::INSTANCES ) );
	}

	// rt: the skinned vertices, a copy of the mesh's positions for each object (each object's pose of its own; the bind pose until the first skinning);
	// false: the mesh has no positions here to copy
	bool skinnedCopies( Held& d, const limen::Mesh& mesh, uint32_t objects ) {
		auto& graphic = d.graphic;
		limen::Mesh::Attribute vertexPos;
		for ( auto& attribute : graphic.descriptor.inputs.vertex.attributes ) if ( attribute.buffer >= 0 && attribute.descriptor.name == "position" ) vertexPos = attribute;
		if ( vertexPos.buffer < 0 || vertexPos.buffer >= (int32_t) mesh.buffers.size() || mesh.buffers[vertexPos.buffer].empty() ) return false;
		const auto& source = mesh.buffers[vertexPos.buffer];
		limen::stl::vector<uint8_t> copies( source.size() * objects );
		for ( uint32_t k = 0; k < objects; ++k ) std::memcpy( copies.data() + k * source.size(), source.data(), source.size() );
		const VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
		if ( auto found = graphic.metadata.buffers.find( "vertexSkinned" ); found != graphic.metadata.buffers.end() ) {
			auto& buffer = graphic.buffers.at( found->second );
			ext::vulkan::device.retire( VK_NULL_HANDLE, &buffer ); // (the frames in flight skin into it and trace it)
			buffer.initialize( (const void*) copies.data(), copies.size(), usage );
		} else graphic.metadata.buffers["vertexSkinned"] = graphic.initializeBuffer( (const void*) copies.data(), copies.size(), usage );
		d.skinnedObjects = objects;
		return true;
	}

	// the engine's shaders, plus ours (depth, culling, baking, rt skinning)
	void attachShaders( Held& d, limen::Mesh& mesh ) {
		auto& graphic = d.graphic;
		const auto& state = d.state;
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( state.vertex, ext::vulkan::enums::Shader::VERTEX );
		graphic.material.attachShader( state.fragment, ext::vulkan::enums::Shader::FRAGMENT );
		if ( !state.geometry.empty() && ext::vulkan::device.enabledFeatures.geometryShader ) graphic.material.attachShader( state.geometry, ext::vulkan::enums::Shader::GEOMETRY );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		graphic.material.getShader("vertex").setSpecializationConstants({ { "PASSES", uint32_t( 6 ) } });
		graphic.material.getShader("fragment").setSpecializationConstants({ { "TEXTURES", limen::scene::settings.max.textures2D }, { "CUBEMAPS", limen::scene::settings.max.texturesCube } });

		// depth only (shadow maps)
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( state.depth, ext::vulkan::enums::Shader::FRAGMENT, "depth" );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		graphic.material.getShader("fragment", "depth").setSpecializationConstants({ { "TEXTURES", limen::scene::settings.max.textures2D } });

		if ( ext::vulkan::settings::pipelines::culling && graphic.descriptor.inputs.indirect.count >= ::MIN_CULLED_DRAWS ) {
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			const limen::stl::string culling = !state.culling.empty() ? state.culling : limen::io::resolveURI( ext::vulkan::settings::pipelines::occlusion ? "/graph/cull/occlusion.comp.spv" : "/graph/cull/comp.spv" ); // the engine's, else ours
			graphic.material.attachShader( culling, ext::vulkan::enums::Shader::COMPUTE, ext::vulkan::settings::pipelines::names::culling );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
		}
		if ( state.baking ) {
			limen::stl::string vertexShaderFilename = limen::io::resolveURI("/graph/baking/vert.spv");
			limen::stl::string fragmentShaderFilename = limen::io::resolveURI("/graph/baking/frag.spv"); // surface pass: which face each texel is of
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( vertexShaderFilename, ext::vulkan::enums::Shader::VERTEX, "baking" );
			graphic.material.attachShader( fragmentShaderFilename, ext::vulkan::enums::Shader::FRAGMENT, "baking" );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			graphic.material.getShader("vertex", "baking").setSpecializationConstants({ { "PASSES", uint32_t( 6 ) } });
		}
		// rt: a skinned mesh is skinned into buffers of its own, a copy of its vertices for each object and a BLAS of each draw for each copy (one object until
		// the renderer's commands say how many: useCommands)
		if ( ext::vulkan::settings::pipelines::rt && mesh.vertex.count ) {
			if ( state.skinned ) {
				graphic.material.attachShader( state.skinning, ext::vulkan::enums::Shader::COMPUTE, "skinning" );
				graphic.descriptor.bind.width = mesh.vertex.count;
				graphic.descriptor.bind.height = 1;
				graphic.descriptor.bind.depth = 1;
				::skinnedCopies( d, mesh, 1 );
				::bindSkinning( d, mesh );
			}
			graphic.generateBottomAccelerationStructures( std::max<uint32_t>( 1u, d.skinnedObjects ) );
		}
	}

	// bind buffers: the scene's arrays, its own indirect buffer
	void bindBuffers( Held& d, limen::Mesh& mesh ) {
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
			shader.aliasBuffer( "portals", ::arrayOf( d, A::PORTALS ) );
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
			shader.aliasBuffer( "portals", ::arrayOf( d, A::PORTALS ) );
			// the GI's, which the forward pass lights by as the deferred shading does
			static const struct { const char* name; A array; } gi[] = {
				{ "giPages", A::GI_PAGES }, { "giVoxels", A::GI_VOXELS }, { "giRadiance", A::GI_RADIANCE }, { "giRadianceMoving", A::GI_RADIANCE_MOVING }, { "giLattice", A::GI_LATTICE }, { "giSurface", A::GI_SURFACE },
				{ "giCascades", A::GI_CASCADES }, { "giDynDraws", A::GI_DYN_DRAWS }, { "giDynamic", A::GI_DYNAMIC }, { "giDynRadiance", A::GI_DYN_RADIANCE }, { "giLightMask", A::GI_LIGHT_MASK },
			};
			for ( const auto& array : gi ) shader.aliasBuffer( array.name, ::arrayOf( d, array.array ) );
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
				shader.aliasBuffer( "portals", ::arrayOf( d, A::PORTALS ) );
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
	bool addressesOf( const Held& d, const limen::Mesh& mesh, pod::Instance::Addresses& addresses ) {
		const auto& graphic = d.graphic;
		if ( !ext::vulkan::settings::invariant::deviceAddressing || !mesh.indirect.count ) return false;
		addresses = {};
		if ( mesh.vertex.count ) for ( auto& attribute : graphic.descriptor.inputs.vertex.attributes ) {
			if ( attribute.buffer < 0 || !graphic.buffers.at( attribute.buffer ).buffer ) continue; // none allocated: nothing in it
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

	// the renderer's commands, not the mesh's: into the indirect buffer, the BLASes' rows, the skinning push constant
	// (initializeMesh/updateMesh take the engine mesh's commands, whose instanceIDs are its own)
	void useCommands( Held& d, const limen::Mesh& mesh ) {
		auto& graphic = d.graphic;
		auto& indirect = graphic.descriptor.inputs.indirect;
		if ( d.commands.empty() || indirect.attributes.empty() ) return;
		auto& attribute = indirect.attributes.front();
		attribute.pointer = (uint8_t*) d.commands.data();
		attribute.length = d.commands.size() * sizeof(pod::DrawCommand);
		indirect.count = d.commands.size();
		auto found = graphic.metadata.buffers.find( "indirect[" + attribute.descriptor.name + "]" );
		if ( found != graphic.metadata.buffers.end() ) graphic.updateBuffer( (const void*) attribute.pointer, attribute.length, found->second );
		// rt: a skinned mesh's copies follow its objects (every draw has a row for each), its BLASes built again from them
		const uint32_t objects = std::max<uint32_t>( 1u, d.commands.front().instances );
		if ( d.skinnedObjects && objects != d.skinnedObjects && ::skinnedCopies( d, mesh, objects ) ) {
			graphic.generateBottomAccelerationStructures( d.skinnedObjects );
			::bindSkinning( d, mesh );
			if ( graphic.initialized ) graphic.updateAllDescriptorSets();
			ext::vulkan::states::rebuild = true;
		}
		// (a skinned mesh's: draw-major, a draw's BLAS for each object in turn, each one row; else a draw's one BLAS for all its rows)
		auto& bottoms = graphic.accelerationStructures.bottoms;
		const size_t copies = std::max<uint32_t>( 1u, d.skinnedObjects );
		for ( size_t i = 0; i < d.commands.size(); ++i ) for ( size_t k = 0; k < copies && i * copies + k < bottoms.size(); ++k ) {
			auto& bottom = bottoms[i * copies + k];
			bottom.instanceID = d.commands[i].instanceID + k;
			bottom.instances = d.skinnedObjects ? 1u : std::max<uint32_t>( 1u, std::max( d.commands[i].total, d.commands[i].instances ) );
		}
		if ( graphic.material.hasShader("compute", "skinning") && graphic.metadata.buffers.count("vertexSkinned") > 0 ) {
			auto& pushConstant = graphic.material.getShader("compute", "skinning").pushConstants.front().get<SkinningPush>();
			pushConstant.instanceID = d.commands.front().instanceID;
			pushConstant.objects = (uint32_t) copies;
		}
	}

	ext::vulkan::enums::CullMode::type_t cullOf( limen::renderer::Cull cull ) {
		switch ( cull ) {
			case limen::renderer::Cull::NONE: return ext::vulkan::enums::CullMode::NONE;
			case limen::renderer::Cull::FRONT: return ext::vulkan::enums::CullMode::FRONT;
			case limen::renderer::Cull::BOTH: return ext::vulkan::enums::CullMode::BOTH;
			default: return ext::vulkan::enums::CullMode::BACK;
		}
	}
}

limen::renderer::MeshId ext::vulkan::registerMesh( const limen::Mesh& mesh ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	uint32_t slot;
	if ( !::unusedMeshes.empty() ) { slot = ::unusedMeshes.back(); ::unusedMeshes.pop_back(); }
	else { slot = (uint32_t) ::meshes.size(); ::meshes.emplace_back(); ::meshGenerations.emplace_back( 1 ); }
	::meshes[slot] = { const_cast<limen::Mesh*>( &mesh ), true };
	return ( ::meshGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::vulkan::destroyMesh( limen::renderer::MeshId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	if ( !::meshOf( id ) ) return;
	const uint32_t slot = id & SLOT_MASK;
	::meshes[slot] = {};
	::meshGenerations[slot] = ::nextGeneration( ::meshGenerations[slot] );
	::unusedMeshes.emplace_back( slot );
}
limen::renderer::DrawableId ext::vulkan::addDrawable( limen::renderer::SceneId scene, limen::renderer::MeshId meshId, const limen::renderer::DrawState& state ) {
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
	else if ( state.view > 0.0f ) graphic.descriptor.aux = 2; // a view model: drawn last, nearest of all, with its own field of view
	if ( state.forward ) graphic.descriptor.renderTarget = 1;
	graphic.descriptor.depth.write = state.depthWrite;
	::attachShaders( *d, mesh );
	::bindBuffers( *d, mesh );
	graphic.process = true;

	uint32_t slot;
	if ( !::unusedDrawables.empty() ) { slot = ::unusedDrawables.back(); ::unusedDrawables.pop_back(); }
	else { slot = (uint32_t) ::drawables.size(); ::drawables.emplace_back(); ::drawableGenerations.emplace_back( 1 ); }
	::drawables[slot] = d;
	return ( ::drawableGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::vulkan::removeDrawable( limen::renderer::DrawableId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d ) return;
	const uint32_t slot = id & SLOT_MASK;
	::drawables[slot] = NULL;
	::drawableGenerations[slot] = ::nextGeneration( ::drawableGenerations[slot] );
	::unusedDrawables.emplace_back( slot );
	::graveyard.emplace_back( Buried{ d } ); // no new command buffer has it; the ones in flight still draw it
	ext::vulkan::states::rerecord = true;
}
// a mesh streamed in or changed: its drawables' buffers again, rebound where reallocated
bool ext::vulkan::updateMesh( limen::renderer::MeshId meshId, const limen::Mesh& given ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* held = ::meshOf( meshId );
	if ( !held ) return false;
	held->mesh = const_cast<limen::Mesh*>( &given );
	auto& mesh = *held->mesh;
	bool rebuilt = false;
	for ( auto* d : ::drawables ) {
		if ( !d || d->mesh != meshId ) continue;
		const bool reallocated = d->graphic.updateMesh( mesh );
		::useCommands( *d, mesh ); // updateMesh wrote the mesh's own commands
		if ( !reallocated ) continue;
		::bindBuffers( *d, mesh );
		d->graphic.updateAllDescriptorSets();
		rebuilt = true;
	}
	if ( rebuilt ) ext::vulkan::states::rebuild = true;
	return rebuilt;
}
void ext::vulkan::updateDraws( limen::renderer::DrawableId id, const pod::DrawCommand* commands, size_t count ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d || !::meshOf( d->mesh ) ) return;
	d->commands.assign( commands, commands + count );
	::useCommands( *d, *::meshOf( d->mesh )->mesh );
}
bool ext::vulkan::addressesOf( limen::renderer::DrawableId id, pod::Instance::Addresses& addresses ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d || !::meshOf( d->mesh ) ) return false;
	return ::addressesOf( *d, *::meshOf( d->mesh )->mesh, addresses );
}
// what the render modes record (initialized, or not yet: the tick makes their pipelines)
void ext::vulkan::drawableGraphics( limen::stl::vector<ext::vulkan::Graphic*>& out, bool initialized, limen::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || !d->graphic.process || d->graphic.initialized != initialized || ( scene && d->scene != scene ) || !ext::vulkan::sceneLive( d->scene ) || !::meshOf( d->mesh ) ) continue; // a scene or mesh let go of: its drawables go a frame on
		out.emplace_back( &d->graphic );
	}
}
ext::vulkan::Graphic* ext::vulkan::drawableGraphic( limen::renderer::DrawableId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	return d ? &d->graphic : NULL;
}
// rebind a scene's drawables (what they bake into changed), uninitialized ones too
void ext::vulkan::rebindDrawables( limen::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || d->scene != scene || !::meshOf( d->mesh ) ) continue;
		::bindBuffers( *d, *::meshOf( d->mesh )->mesh );
		if ( d->graphic.initialized ) d->graphic.updateAllDescriptorSets();
	}
}
// a bake tracing rays with `rt` off: BLASes for a scene's drawables created without them (skinned ones move: not baked)
void ext::vulkan::traceDrawables( limen::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || d->scene != scene || !d->graphic.initialized || d->state.skinned || !::meshOf( d->mesh ) ) continue;
		if ( !::meshOf( d->mesh )->mesh->vertex.count || !d->graphic.accelerationStructures.bottoms.empty() ) continue;
		d->graphic.generateBottomAccelerationStructures();
	}
}
// a render mode gone (a bake's): drop every drawable's pipelines and sets for it
void ext::vulkan::releaseRenderModeDrawables( const limen::stl::string& name ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) if ( d ) d->graphic.releaseRenderMode( name );
}
// each tick: rebind to reallocated scene arrays, destroy the buried; all: every one (shutdown)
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
	if ( rebound ) limen::profile::count( "graph graphics bound to buffers made again", int64_t( rebound ) );
	if ( written ) limen::profile::count( "graph descriptor sets written", int64_t( written ) );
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
