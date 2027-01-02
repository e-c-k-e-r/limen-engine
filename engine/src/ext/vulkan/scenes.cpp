#if LIMEN_USE_VULKAN
#include <limen/ext/vulkan/vulkan.h>
#include <limen/engine/scene/settings.h>
#include "backend.h"
#include <limen/engine/graph/graph.h>
#include <limen/utils/camera/camera.h>
#include <limen/engine/ext.h>
#include <cstring>
#include <mutex>

// a scene's gpu arrays that its draws read: owned by the renderer, freed a tick after release once frames in flight are done
namespace {
	constexpr size_t ARRAYS = (size_t) limen::renderer::SceneArray::COUNT;
	struct Scene {
		bool live = false;
		ext::vulkan::Buffer arrays[ARRAYS];
		limen::stl::vector<limen::renderer::TextureId> flat, cubes; // its images (setImages)
		int32_t skyPlace = -1;
		limen::stl::vector<uint8_t> traced[3]; // INSTANCES, OBJECTS and MATERIALS as last sent, the tlas input when tracing
		uint64_t tracedVersion = 0;
		size_t sent[ARRAYS] = {}; // the bytes each was last sent
		uint64_t versions[ARRAYS] = {}; // bumped per send; with rt, LIGHTS only when its contents differ
		limen::stl::vector<uint8_t> lights; // last LIGHTS, to compare against
		ext::vulkan::Texture3D noise; // the view's, aliased: see setSceneNoise
		ext::vulkan::Buffer settings; // the deferred pass's uniforms, aliased: see setSceneSettings
	};
	std::mutex scenesMutex;
	limen::stl::vector<Scene> scenes( 1 ); // [0]: none
	limen::stl::vector<limen::renderer::SceneId> unused;
	struct Retired { ext::vulkan::Buffer arrays[ARRAYS]; uint8_t ticks = 1; };
	limen::stl::vector<Retired> retired;
	ext::vulkan::Buffer none; // a missing scene's arrays; bound but never read
	int tracedOf( limen::renderer::SceneArray array ) {
		using A = limen::renderer::SceneArray;
		if ( !ext::vulkan::canTrace() ) return -1; // copied even with rt off: a bake may trace
		return array == A::INSTANCES ? 0 : array == A::OBJECTS ? 1 : array == A::MATERIALS ? 2 : -1;
	}

	// an id is a slot and its generation, bumped on release, so a released id never names a new scene
	constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
	limen::stl::vector<uint32_t> generations( 1, 1 );
	Scene* sceneOf( limen::renderer::SceneId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::scenes.size() && ::scenes[slot].live && ::generations[slot] == ( id >> SLOT_BITS ) ? &::scenes[slot] : NULL;
	}
	// camera and time are uniforms, the rest storage buffers of a few initial elements
	void make( ext::vulkan::Buffer& buffer, limen::renderer::SceneArray array ) {
		using A = limen::renderer::SceneArray;
		const size_t elements = limen::renderer::initialBufferElements;
		size_t bytes = 0;
		switch ( array ) {
			case A::CAMERA: bytes = sizeof( pod::Camera::Viewports ); break;
			case A::TIME: bytes = sizeof( float ) * 4; break;
			case A::DRAW_COMMANDS: bytes = sizeof( pod::DrawCommand ) * elements; break;
			case A::INSTANCES: bytes = sizeof( pod::Instance ) * elements; break;
			case A::ADDRESSES: bytes = sizeof( pod::Instance::Addresses ) * elements; break;
			case A::LOD_METADATA: bytes = sizeof( pod::LODMetadata ) * elements; break;
			case A::JOINTS: case A::JOINTS_PREVIOUS: bytes = sizeof( pod::Matrix4f ) * elements; break;
			case A::OBJECTS: bytes = sizeof( pod::Instance::Object ) * elements; break;
			case A::MATERIALS: bytes = sizeof( pod::Material ) * elements; break;
			case A::TEXTURES: bytes = sizeof( pod::Texture ) * elements; break;
			case A::LIGHTS: bytes = sizeof( pod::Light ) * elements; break;
			case A::PORTALS: bytes = sizeof( limen::renderer::ViewPortals ); break;
			default: break;
		}
		const bool uniform = array == A::CAMERA || array == A::TIME || array == A::PORTALS;
		// (none to see through until its view says)
		if ( array == A::PORTALS ) { static const limen::renderer::ViewPortals none = {}; buffer.initialize( (const void*) &none, bytes, ext::vulkan::enums::Buffer::UNIFORM ); return; }
		if ( bytes == 0 ) {
			// the GI's and the path tracer's: nothing yet (a few zeros: a shader reads them as an empty grid), the light masks read back
			static const uint32_t nothing[32] = {};
			buffer.initialize( (const void*) nothing, sizeof( nothing ), array == A::GI_LIGHT_MASK ? ext::vulkan::enums::Buffer::STORAGE | ext::vulkan::enums::Buffer::TRANSFER_SRC : ext::vulkan::enums::Buffer::STORAGE );
			return;
		}
		buffer.initialize( (const void*) nullptr, bytes, uniform ? ext::vulkan::enums::Buffer::UNIFORM : ext::vulkan::enums::Buffer::STORAGE );
	}
}

limen::renderer::SceneId ext::vulkan::createScene() {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	uint32_t slot;
	if ( !::unused.empty() ) { slot = ::unused.back(); ::unused.pop_back(); }
	else { slot = (uint32_t) ::scenes.size(); ::scenes.emplace_back(); ::generations.emplace_back( 1 ); }
	const limen::renderer::SceneId id = ( ::generations[slot] << SLOT_BITS ) | slot;
	auto& scene = ::scenes[slot];
	scene = Scene{};
	for ( size_t i = 0; i < ARRAYS; ++i ) ::make( scene.arrays[i], (limen::renderer::SceneArray) i );
	scene.live = true;
	return id;
}
void ext::vulkan::destroyScene( limen::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return;
	auto& r = ::retired.emplace_back();
	for ( size_t i = 0; i < ARRAYS; ++i ) r.arrays[i] = scene->arrays[i];
	*scene = Scene{};
	const uint32_t slot = id & SLOT_MASK;
	::generations[slot] = ( ::generations[slot] + 1 ) & ( ~0u >> SLOT_BITS ) ? ( ::generations[slot] + 1 ) & ( ~0u >> SLOT_BITS ) : 1;
	::unused.emplace_back( slot );
}
namespace {
	// the arrays of what is drawn, which grow as things come: their draws, the moving ones the GI voxelizes, what glows (what reads them goes by the
	// counts it is given or their first entry's, not their lengths)
	bool grows( limen::renderer::SceneArray array ) {
		using A = limen::renderer::SceneArray;
		switch ( array ) {
			case A::DRAW_COMMANDS: case A::INSTANCES: case A::ADDRESSES: case A::LOD_METADATA: case A::JOINTS: case A::JOINTS_PREVIOUS: case A::OBJECTS: case A::VERTEX_LIGHTS: case A::GI_DYN_DRAWS: case A::PT_EMITTERS: return true;
			default: return false;
		}
	}
}
bool ext::vulkan::uploadArray( limen::renderer::SceneId id, limen::renderer::SceneArray array, const void* data, size_t bytes, const limen::stl::vector<limen::renderer::ByteRange>& changed ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) return false;
	auto& buffer = scene->arrays[(size_t) array];
	scene->sent[(size_t) array] = bytes;
	// the lights' projections, as the views' (backend.h, clipped)
	static thread_local limen::stl::vector<uint8_t> converted;
	if ( array == limen::renderer::SceneArray::LIGHTS && data && bytes ) {
		converted.assign( (const uint8_t*) data, (const uint8_t*) data + bytes );
		auto* lights = (pod::Light*) converted.data();
		for ( size_t i = 0; i < bytes / sizeof( pod::Light ); ++i ) lights[i].projection = ext::vulkan::clipped( lights[i].projection );
		data = converted.data();
	}
	if ( array == limen::renderer::SceneArray::LIGHTS && ext::vulkan::settings::pipelines::rt ) {
		if ( scene->lights.size() != bytes || std::memcmp( scene->lights.data(), data, bytes ) != 0 ) {
			scene->lights.assign( (const uint8_t*) data, (const uint8_t*) data + bytes );
			++scene->versions[(size_t) array];
		}
	} else ++scene->versions[(size_t) array];
	if ( const int t = ::tracedOf( array ); t >= 0 ) {
		auto& traced = scene->traced[t];
		const bool whole = changed.empty() || traced.size() != bytes;
		traced.resize( bytes );
		if ( whole ) std::memcpy( traced.data(), data, bytes );
		else for ( auto& range : changed ) if ( range.offset < bytes ) std::memcpy( traced.data() + range.offset, (const uint8_t*) data + range.offset, std::min<size_t>( range.length, bytes - range.offset ) );
		++scene->tracedVersion;
	}
	// an array of what is drawn that grows is made half as large again, the room zeros: a draw or an instance more each time something was made
	// made the buffer again to its size, and every mode rebuilt (30 ms hitches as a_01's cubes and pellets came)
	if ( ::grows( array ) && buffer.buffer && bytes > buffer.allocationInfo.size ) {
		static thread_local limen::stl::vector<uint8_t> room;
		room.assign( bytes + bytes / 2, 0 );
		if ( data ) std::memcpy( room.data(), data, bytes );
		return buffer.update( room.data(), room.size() );
	}
	if ( changed.empty() ) return buffer.update( data, bytes );
	static thread_local limen::stl::vector<std::pair<size_t, size_t>> ranges;
	ranges.clear();
	for ( auto& range : changed ) ranges.emplace_back( range.offset, range.length );
	return buffer.updateRanges( data, bytes, ranges );
}
void ext::vulkan::setImages( limen::renderer::SceneId id, const limen::stl::vector<limen::renderer::TextureId>& flat, const limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t sky ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return;
	scene->flat = flat;
	scene->cubes = cubes;
	scene->skyPlace = sky;
	// the shaders read up to engine.scenes.textures.max.2D; warned once per count past it
	static size_t told = 0;
	const size_t limit = limen::scene::settings.max.textures2D;
	if ( flat.size() > limit && flat.size() != told ) {
		told = flat.size();
		LIMEN_MSG_ERROR( "The scene has {} 2D images and the shaders read {} (engine.scenes.textures.max.2D): the {} that are past it draw as white. Raise it (`materials` of the console says which)", flat.size(), limit, flat.size() - limit );
	}
}
bool ext::vulkan::sceneImages( limen::renderer::SceneId id, limen::stl::vector<limen::renderer::TextureId>& flat, limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t& sky ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return false;
	flat = scene->flat; cubes = scene->cubes; sky = scene->skyPlace;
	return true;
}
// the scene's tlas input as last sent; false if unchanged since `version`
bool ext::vulkan::sceneTraced( limen::renderer::SceneId id, uint64_t& version, limen::stl::vector<pod::Instance>& instances, limen::stl::vector<pod::Matrix4f>& models, limen::stl::vector<int32_t>& notOpaque ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || scene->tracedVersion == version ) return false;
	version = scene->tracedVersion;
	const auto& rows = scene->traced[0];
	instances.resize( rows.size() / sizeof( pod::Instance ) );
	if ( !instances.empty() ) std::memcpy( (void*) instances.data(), rows.data(), instances.size() * sizeof( pod::Instance ) );
	const auto* objects = (const pod::Instance::Object*) scene->traced[1].data();
	models.resize( scene->traced[1].size() / sizeof( pod::Instance::Object ) );
	for ( size_t i = 0; i < models.size(); ++i ) models[i] = objects[i].model;
	// a material a ray may pass through: masked, blended, or thin glass
	const auto* materials = (const pod::Material*) scene->traced[2].data();
	notOpaque.resize( scene->traced[2].size() / sizeof( pod::Material ) );
	for ( size_t i = 0; i < notOpaque.size(); ++i ) {
		const auto& material = materials[i];
		const auto mode = material.modeAlpha;
		const bool thinGlass = material.factorTransmission > 0.0f && mode == pod::Material::AlphaMode::OPAQUE && ( material.factorThickness > 0.0f || material.factorRoughness <= 0.15f );
		notOpaque[i] = mode == pod::Material::AlphaMode::MASK || mode == pod::Material::AlphaMode::BLEND || mode == pod::Material::AlphaMode::ADDITIVE || thinGlass ? 1 : 0;
	}
	return true;
}
bool ext::vulkan::downloadArray( limen::renderer::SceneId id, limen::renderer::SceneArray array, void* data, size_t bytes ) {
	ext::vulkan::Buffer* buffer = NULL;
	{
		std::lock_guard<std::mutex> lock( ::scenesMutex );
		auto* scene = ::sceneOf( id );
		if ( !scene || (size_t) array >= ARRAYS ) return false;
		buffer = &scene->arrays[(size_t) array];
	}
	return buffer->download( data, bytes ); // (it waits for the GPU: not under the lock)
}
size_t ext::vulkan::arrayBytes( limen::renderer::SceneId id, limen::renderer::SceneArray array ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	return scene && (size_t) array < ARRAYS ? scene->arrays[(size_t) array].allocationInfo.size : 0;
}
size_t ext::vulkan::arrayLimit() { return ext::vulkan::device.properties.limits.maxStorageBufferRange; }
// what an array was last sent: its bytes, and a version (see Scene::versions)
size_t ext::vulkan::arraySent( limen::renderer::SceneId id, limen::renderer::SceneArray array, uint64_t* version ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) { if ( version ) *version = 0; return 0; }
	if ( version ) *version = scene->versions[(size_t) array];
	return scene->sent[(size_t) array];
}
bool ext::vulkan::sceneLive( limen::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	return ::sceneOf( id ) != NULL;
}
void ext::vulkan::setSceneNoise( limen::renderer::SceneId id, const ext::vulkan::Texture3D& noise ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	if ( auto* scene = ::sceneOf( id ) ) scene->noise.aliasTexture( noise );
}
void ext::vulkan::setSceneSettings( limen::renderer::SceneId id, const ext::vulkan::Buffer& settings ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	if ( auto* scene = ::sceneOf( id ) ) scene->settings.aliasBuffer( settings );
}
const ext::vulkan::Buffer& ext::vulkan::sceneSettings( limen::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	const auto* scene = ::sceneOf( id );
	return scene && scene->settings.buffer ? scene->settings : ext::vulkan::Buffer::empty;
}
ext::vulkan::Texture3D ext::vulkan::sceneNoise( limen::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	const auto* scene = ::sceneOf( id );
	return scene && scene->noise.image ? scene->noise : ext::vulkan::Texture3D::empty;
}
ext::vulkan::Buffer& ext::vulkan::sceneArray( limen::renderer::SceneId id, limen::renderer::SceneArray array ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) return ::none;
	return scene->arrays[(size_t) array];
}
// the ones let go of a tick ago; at the end, every one
void ext::vulkan::tickScenes( bool all ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		for ( auto& buffer : r.arrays ) buffer.destroy( !all );
		r = ::retired.back(); ::retired.pop_back();
	}
	if ( !all ) return;
	for ( auto& scene : ::scenes ) if ( scene.live ) for ( auto& buffer : scene.arrays ) buffer.destroy( false );
	::scenes.clear(); ::scenes.resize( 1 ); ::unused.clear(); ::generations.assign( 1, 1 );
}
#endif
