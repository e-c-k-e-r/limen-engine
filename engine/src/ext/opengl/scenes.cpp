#if LIMEN_USE_OPENGL
#include <limen/ext/opengl/opengl.h>
#include "backend.h"
#include <limen/engine/graph/graph.h>
#include <limen/utils/camera/camera.h>
#include <mutex>

// a scene's gpu arrays that its draws read: owned by the renderer, freed a tick after release once frames in flight are done
namespace {
	constexpr size_t ARRAYS = (size_t) limen::renderer::SceneArray::COUNT;
	struct Scene {
		bool live = false;
		ext::opengl::Buffer arrays[ARRAYS];
		limen::stl::vector<limen::renderer::TextureId> flat, cubes; // its images (setImages)
		int32_t skyPlace = -1;
		uint32_t imagesVersion = 1; // bumped when the images change, so drawables rebind their textures
	};
	std::mutex scenesMutex;
	limen::stl::vector<Scene> scenes( 1 ); // [0]: none
	limen::stl::vector<limen::renderer::SceneId> unused;
	struct Retired { ext::opengl::Buffer arrays[ARRAYS]; uint8_t ticks = 1; };
	limen::stl::vector<Retired> retired;
	ext::opengl::Buffer none; // a missing scene's arrays; bound but never read

	// what a draw's recording copies of its material (graphic.cpp's record): its textures, blend and detail; the rest is read as it is drawn (its
	// colour, its object's colour and place, its vertices)
	bool recordedDiffers( const pod::Material& a, const pod::Material& b ) {
		return a.indexAlbedo != b.indexAlbedo || a.modeAlpha != b.modeAlpha || a.factorAlphaCutoff != b.factorAlphaCutoff
			|| a.flags != b.flags || a.modeDetail != b.modeDetail || a.indexDetail != b.indexDetail || a.factorDetail != b.factorDetail || a.indexBlendAlbedo != b.indexBlendAlbedo;
	}
	// an upload of the materials, textures or instances that changes what the draws were recorded with (an animated texture's frame), not what
	// they read as they are drawn (a pulsing colour: Portal's chambers' were every frame's, each recording every mode again)
	template<typename T, typename Differs>
	bool rerecords( const ext::opengl::Buffer& buffer, const void* data, size_t bytes, const limen::stl::vector<limen::renderer::ByteRange>& changed, Differs differs ) {
		const T* old = NULL; // (what it holds now: only fixed function's arrays are the CPU's, as its recording reads them)
	#if LIMEN_USE_OPENGL_FIXED_FUNCTION
		if ( buffer.device && buffer.buffer ) old = (const T*) buffer.device->getBuffer( buffer.buffer );
	#endif
		if ( !old || bytes > (size_t) buffer.allocationInfo.size ) return true;
		const auto* fresh = (const T*) data;
		const size_t count = bytes / sizeof( T );
		const auto any = [&]( size_t from, size_t to ) { for ( size_t i = from; i < to && i < count; ++i ) if ( differs( old[i], fresh[i] ) ) return true; return false; };
		if ( changed.empty() ) return any( 0, count );
		for ( const auto& range : changed ) if ( any( range.offset / sizeof( T ), ( range.offset + range.length + sizeof( T ) - 1 ) / sizeof( T ) ) ) return true;
		return false;
	}

	// an id is a slot and its generation, bumped on release, so a released id never names a new scene
	constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
	limen::stl::vector<uint32_t> generations( 1, 1 );
	Scene* sceneOf( limen::renderer::SceneId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::scenes.size() && ::scenes[slot].live && ::generations[slot] == ( id >> SLOT_BITS ) ? &::scenes[slot] : NULL;
	}
	// camera and time are uniforms, the rest storage buffers of a few initial elements
	void make( ext::opengl::Buffer& buffer, limen::renderer::SceneArray array ) {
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
			default: break;
		}
		const bool uniform = array == A::CAMERA || array == A::TIME;
		if ( bytes == 0 ) {
			// the GI's and the path tracer's: nothing yet (a few zeros: a shader reads them as an empty grid), the light masks read back
			static const uint32_t nothing[32] = {};
			buffer.initialize( (const void*) nothing, sizeof( nothing ), array == A::GI_LIGHT_MASK ? ext::opengl::enums::Buffer::STORAGE : ext::opengl::enums::Buffer::STORAGE );
			return;
		}
		buffer.initialize( (const void*) nullptr, bytes, uniform ? ext::opengl::enums::Buffer::UNIFORM : ext::opengl::enums::Buffer::STORAGE );
	}
}

limen::renderer::SceneId ext::opengl::createScene() {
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
void ext::opengl::destroyScene( limen::renderer::SceneId id ) {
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
bool ext::opengl::uploadArray( limen::renderer::SceneId id, limen::renderer::SceneArray array, const void* data, size_t bytes, const limen::stl::vector<limen::renderer::ByteRange>& changed ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) return false;
	auto& buffer = scene->arrays[(size_t) array];
	// draws are recorded with their material's texture and blend: recorded again for a change of them (an animated texture's frame)
	if ( array == limen::renderer::SceneArray::MATERIALS && ::rerecords<pod::Material>( buffer, data, bytes, changed, ::recordedDiffers ) ) ext::opengl::states::rerecord = true;
	// (and with its instance's material, lightmap, object and skin)
	if ( array == limen::renderer::SceneArray::INSTANCES && ::rerecords<pod::Instance>( buffer, data, bytes, changed, []( const pod::Instance& a, const pod::Instance& b ) { return a.materialID != b.materialID || a.lightmapID != b.lightmapID || a.objectID != b.objectID || a.jointID != b.jointID; } ) ) ext::opengl::states::rerecord = true;
	if ( array == limen::renderer::SceneArray::TEXTURES && ::rerecords<pod::Texture>( buffer, data, bytes, changed, []( const pod::Texture& a, const pod::Texture& b ) { return a.index != b.index; } ) ) ext::opengl::states::rerecord = true;
	if ( changed.empty() ) return buffer.update( data, bytes );
	static thread_local limen::stl::vector<std::pair<size_t, size_t>> ranges;
	ranges.clear();
	for ( auto& range : changed ) ranges.emplace_back( range.offset, range.length );
	return buffer.updateRanges( data, bytes, ranges );
}
void ext::opengl::setImages( limen::renderer::SceneId id, const limen::stl::vector<limen::renderer::TextureId>& flat, const limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t sky ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return;
	if ( scene->flat == flat && scene->cubes == cubes && scene->skyPlace == sky ) return;
	scene->flat = flat;
	scene->cubes = cubes;
	scene->skyPlace = sky;
	++scene->imagesVersion;
}
uint32_t ext::opengl::sceneImagesVersion( limen::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	return scene ? scene->imagesVersion : 0;
}
bool ext::opengl::sceneImages( limen::renderer::SceneId id, limen::stl::vector<limen::renderer::TextureId>& flat, limen::stl::vector<limen::renderer::TextureId>& cubes, int32_t& sky ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene ) return false;
	flat = scene->flat; cubes = scene->cubes; sky = scene->skyPlace;
	return true;
}
limen::renderer::TextureId ext::opengl::sceneSky( limen::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	return scene && scene->skyPlace >= 0 && scene->skyPlace < (int32_t) scene->cubes.size() ? scene->cubes[scene->skyPlace] : 0;
}
bool ext::opengl::sceneLive( limen::renderer::SceneId id ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	return ::sceneOf( id ) != NULL;
}
ext::opengl::Buffer& ext::opengl::sceneArray( limen::renderer::SceneId id, limen::renderer::SceneArray array ) {
	std::lock_guard<std::mutex> lock( ::scenesMutex );
	auto* scene = ::sceneOf( id );
	if ( !scene || (size_t) array >= ARRAYS ) return ::none;
	return scene->arrays[(size_t) array];
}
// the ones let go of a tick ago; at the end, every one
void ext::opengl::tickScenes( bool all ) {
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
