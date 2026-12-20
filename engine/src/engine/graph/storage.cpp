
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>

#include <uf/engine/ext.h>

#include "graph_internal.h"
#include <uf/ext/texconv/texconv.h>
#include <uf/utils/io/file.h>
#include <uf/utils/singletons/pre_main.h>
#include <cstdlib>
#include <limits>
#include <mutex>

using namespace graphdetail;

// same names as the scene's keys
const uf::property::Table& pod::Graph::Storage::Scenery::properties() {
	using Self = pod::Graph::Storage::Scenery;
	static const auto table = uf::property::table<Self>( "scenery", {
		UF_PROPERTY( sky, "sky.image", "sky cube map, an image's key" ),
		UF_PROPERTY( fog.distance.x, "light.fog.distance.from", "distance fog start, metres" ),
		UF_PROPERTY( fog.distance.y, "light.fog.distance.to", "distance fog end, metres" ),
		UF_PROPERTY( fog.distance.z, "light.fog.distance.most", "distance fog max; 0 = none" ).range( 0, 1 ),
		UF_PROPERTY( fog.color, "light.fog.distance.color", "distance fog colour" ),
	} );
	return table;
}
namespace {
	// (path only: read from the graph's layers at process)
	static uf::StaticInitialization sceneryProperties( []{ uf::property::bind( { &pod::Graph::Storage::Scenery::properties(), []( uf::Entity& ) -> void* { return nullptr; } } ); } );
}

// a graph's storage is the current scene's, or its own (`storage.own`: an icon's)
pod::AABB uf::graph::bounds( pod::Graph& graph, const pod::Matrix4f& into ) {
	constexpr float big = std::numeric_limits<float>::max();
	pod::AABB out{ .min = { big, big, big }, .max = { -big, -big, -big } };
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	for ( auto& node : graph.nodes ) {
		if ( node.mesh < 0 || node.mesh >= (int32_t) graph.primitives.size() || !node.entity ) continue;
		auto found = storage.primitives.map.find( graph.primitives[node.mesh] );
		if ( found == storage.primitives.map.end() ) continue;
		const auto place = uf::matrix::multiply( into, uf::transform::model( node.entity->getComponent<pod::Transform<>>(), true ) );
		for ( const auto& primitive : found->second ) {
			const auto& b = primitive.instance.bounds;
			if ( b.min.x > b.max.x ) continue;
			for ( int i = 0; i < 8; ++i ) {
				const auto p = uf::matrix::multiply( place, pod::Vector3f{ i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z } );
				out.min = uf::vector::min( out.min, p ); out.max = uf::vector::max( out.max, p );
			}
		}
	}
	return out;
}
pod::Graph::Storage& uf::graph::getStorage( pod::Graph& graph ) {
	if ( graph.storage ) return *graph.storage; // just fetch it if it already exists
	return uf::scene::getCurrentScene().getComponent<pod::Graph::Storage>();
}

pod::Graph::Storage& uf::graph::getStorage( uf::Object& object ) {
	return uf::scene::getCurrentScene().getComponent<pod::Graph::Storage>();
}

// yucky
const pod::Graph::Storage& uf::graph::getStorage( const uf::Object& object ) {
	auto& o = const_cast<uf::Object&>( object );
	return uf::graph::getStorage( o );
}
const pod::Graph::Storage& uf::graph::getStorage( const pod::Graph& graph ) {
	auto& g = const_cast<pod::Graph&>( graph );
	return uf::graph::getStorage( g );
}

void uf::graph::initialize() {
	uf::graph::initialize( uf::scene::getCurrentScene() );
}
void uf::graph::initialize( uf::Object& object, size_t initialElements ) {
	auto& storage = uf::graph::getStorage( object );
	return uf::graph::initialize( storage, initialElements );
}

void uf::graph::initialize( pod::Graph::Storage& storage, size_t initialElements ) {
	// what it is on the GPU is its renderer scene's: its arrays, the GI's, the path tracer's emitters (a view's own, a frame's size, are the view's)
	if ( !storage.scene ) storage.scene = uf::renderer::createScene();
}

void uf::graph::destroy( bool soft ) {
	return uf::graph::destroy( uf::scene::getCurrentScene(), soft );
}
void uf::graph::destroy( uf::Object& object, bool soft ) {
	auto& storage = uf::graph::getStorage( object );
	return uf::graph::destroy( storage, soft );
}
uf::Image graphdetail::halvedTimes( const uf::Image& image, int times ) {
	uf::Image out;
	static_cast<pod::Image&>( out ) = image;
	for ( int i = 0; i < times; ++i ) static_cast<pod::Image&>( out ) = uf::image::halve( out );
	return out;
}
const uf::Image& graphdetail::drawnImage( const uf::Image& image, const uf::renderer::TextureDesc& desc, int detail, uf::Image& scratch ) {
	namespace Format = uf::renderer::enums::Format;
	const bool packed = image.getFormat() >= Format::PVR_ARGB1555_TWID && image.getFormat() <= Format::PVR_ARGB4444_VQ_MIPMAP;
	if ( !uf::renderer::caps().dtex || packed || desc.kind != uf::renderer::TextureKind::FLAT || desc.usage != uf::renderer::TextureUsage::COLOR || image.getPixels().empty() ) {
		if ( detail <= 0 || packed ) return image;
		return scratch = graphdetail::halvedTimes( image, detail );
	}
	// (one of a file, or named as one, is converted once, into the cache as the loader converts a file: cache://<file>.dtex, staged for the Dreamcast,
	// which reads it there; a lightmap is its graph's)
	const auto& file = image.getFilename();
	const auto extension = uf::string::lowercase( uf::io::extension( file ) );
	const bool own = !desc.rgbe && ( extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga" || extension == "vtf" );
	const auto cached = own ? "cache://" + uf::io::replace_extension( file, "dtex" ) : uf::stl::string();
	uf::stl::vector<uint8_t> bytes;
	if ( own && uf::io::exists( cached ) && uf::io::mtime( file ) <= uf::io::mtime( cached ) && uf::io::readAsBuffer( bytes, cached ) && uf::image::open( scratch, bytes, "dtex", false ) ) return scratch;
	bytes.clear();
#if UF_USE_DC_TEXCONV
	ext::texconv::save( ext::texconv::dreamcast( image, desc.rgbe ), bytes );
	if ( bytes.empty() || !uf::image::open( scratch, bytes, "dtex", false ) ) return image;
	if ( own ) uf::io::write( cached, bytes.data(), bytes.size() );
	return scratch;
#else
	if ( desc.rgbe ) return image; // (the Dreamcast's lightmaps are its own already)
	const auto size = ext::texconv::dreamcastSize( image, false );
	if ( size == image.getDimensions() ) return image;
	return scratch = image.scale( size, "linear" );
#endif
}
size_t uf::graph::reupload( pod::Graph::Storage& storage ) {
	size_t made = 0;
	for ( auto& key : storage.images.keys ) {
		auto& entry = storage.images.map[key];
		entry.texture = 0; // (the renderer's, gone with it)
		const auto& image = entry.data;
		if ( image.getPixels().empty() || image.size.x == 0 || image.size.y == 0 ) { entry.detail = 0; continue; } // (streamed in again, or the empty one of its kind until then)
		entry.desc.kind = entry.kind;
		uf::Image scratch;
		entry.texture = uf::renderer::createTexture( graphdetail::drawnImage( image, entry.desc, entry.detail, scratch ), entry.desc ); // (at the detail it was streamed at)
		++made;
	}
	return made;
}
namespace {
	// every scene's storage, and the graphs' own (an icon's), each once
	void eachStorage( const std::function<void( pod::Graph::Storage& )>& fn ) {
		uf::stl::vector<pod::Graph::Storage*> seen;
		const auto visit = [&]( pod::Graph::Storage* storage ) {
			if ( !storage || std::find( seen.begin(), seen.end(), storage ) != seen.end() ) return;
			seen.emplace_back( storage );
			fn( *storage );
		};
		for ( auto* scene : uf::scene::scenes ) {
			if ( !scene ) continue;
			if ( scene->hasComponent<pod::Graph::Storage>() ) visit( &scene->getComponent<pod::Graph::Storage>() );
			scene->process( [&]( uf::Entity* entity ) { if ( entity->hasComponent<pod::Graph>() ) visit( entity->getComponent<pod::Graph>().storage ); } );
		}
	}
	void eachDrawable( const std::function<void( uf::Object&, pod::Drawable& )>& fn ) {
		for ( auto* scene : uf::scene::scenes ) if ( scene ) scene->process( [&]( uf::Entity* entity ) {
			if ( entity->hasComponent<pod::Drawable>() ) fn( entity->as<uf::Object>(), entity->getComponent<pod::Drawable>() );
		} );
	}
}
void uf::graph::lost() {
	uf::drawable::lost(); // (what is hidden kept)
	uf::renderer::forgetScenes(); // (objects and draws, added again when gained)
	::eachStorage( []( pod::Graph::Storage& storage ) {
		storage.scene = 0;
		for ( auto& [ key, entry ] : storage.images.map ) entry.texture = 0; // (its detail kept: made again at it)
		storage.drawn.meshIds.clear();
	#if !UF_ENV_DREAMCAST
		storage.giStaticDirty = true; // (its grid sent again)
	#endif
	} );
}
void uf::graph::gained() {
	// (a swap: images read as the Dreamcast's layouts for the last renderer read as themselves for this one, before they are uploaded again)
	for ( auto* scene : uf::scene::scenes ) if ( scene ) scene->process( [&]( uf::Entity* entity ) {
		if ( entity->hasComponent<pod::Graph>() ) uf::graph::readImagesAgain( entity->getComponent<pod::Graph>() );
	} );
	::eachStorage( []( pod::Graph::Storage& storage ) {
		uf::graph::initialize( storage );
		const size_t made = uf::graph::reupload( storage );
		UF_MSG_DEBUG_IN(Graph, "renderer gained: {} of {} images made again (the rest are streamed in again)", made, storage.images.keys.size() );
		uf::graph::touch( storage );
		storage.stale = true;
	} );
	// objects added again, as they were, of their meshes registered again
	auto& storage = uf::graph::getStorage( uf::scene::getCurrentScene() );
	::eachDrawable( [&]( uf::Object&, pod::Drawable& drawable ) { if ( !drawable.key.empty() ) drawable.mesh = graphdetail::meshIdOf( storage, drawable.key ); } );
	uf::drawable::gained( storage.scene );
	for ( auto* scene : uf::scene::scenes ) if ( scene ) scene->process( [&]( uf::Entity* entity ) {
		if ( !entity->hasComponent<pod::Graph>() ) return;
		for ( auto& node : entity->getComponent<pod::Graph>().nodes ) if ( uf::graph::hasObject( node ) && node.entity && node.entity->hasComponent<pod::Drawable>() ) node.object = node.entity->getComponent<pod::Drawable>().object;
	} );
	// (a swap: meshes read for the last renderer's caps read again for this one's, before what draws them is made; the static GI's grid made for graphs read under a renderer without it)
#if !UF_ENV_DREAMCAST
	uf::stl::vector<pod::Graph::Storage*> withoutGI;
	::eachStorage( [&]( pod::Graph::Storage& storage ) { if ( !storage.giWorld ) withoutGI.emplace_back( &storage ); } );
#endif
	for ( auto* scene : uf::scene::scenes ) if ( scene ) scene->process( [&]( uf::Entity* entity ) {
		if ( !entity->hasComponent<pod::Graph>() ) return;
		auto& graph = entity->getComponent<pod::Graph>();
		uf::graph::readMeshesAgain( graph );
	#if !UF_ENV_DREAMCAST
		if ( uf::renderer::caps().gi && std::find( withoutGI.begin(), withoutGI.end(), &uf::graph::getStorage( graph ) ) != withoutGI.end() ) uf::gi::meshChanged( graph );
	#endif
	} );
	// drawn again, as they were (streamed out: drawn when streamed in)
	::eachDrawable( []( uf::Object& entity, pod::Drawable& drawable ) {
		if ( !drawable.drawn || !drawable.object ) return;
		auto& storage = uf::graph::getStorage( entity );
		auto found = storage.meshes.map.find( drawable.key );
		if ( found == storage.meshes.map.end() ) return;
		const auto& mesh = found->second;
		if ( mesh.vertex.attributes.empty() || mesh.vertex.attributes.front().buffer >= mesh.buffers.size() || mesh.buffers[mesh.vertex.attributes.front().buffer].empty() ) { drawable.drawn = false; return; }
		uf::renderer::drawMesh( storage.scene, drawable.mesh, drawable.state );
	} );
}
void uf::graph::destroy( pod::Graph::Storage& storage, bool soft ) {
	for ( auto& [ key, id ] : storage.drawn.meshIds ) uf::renderer::destroyMesh( id );
	storage.drawn = {};
	// cleanup graphic handles
	for ( auto& pair : storage.images.map ) {
		pair.second.data.clear();
		uf::renderer::destroyTexture( pair.second.texture );
		pair.second.texture = 0;
	}

	for ( auto& pair : storage.atlases.map ) pair.second.clear();
	for ( auto& pair : storage.meshes.map ) pair.second.destroy();

	// cleanup storage cache
	storage.primitives.clear();
	storage.meshes.clear();
	storage.images.clear();
	storage.materials.clear();
	storage.textures.clear();
	storage.samplers.clear();
	storage.skins.clear();
	storage.animations.clear();
	storage.atlases.clear();

	// its renderer scene's arrays and objects are freed by the renderer when the frames in flight are done with them
	uf::drawable::forget( storage.scene );
	uf::renderer::destroyScene( storage.scene );
	storage.scene = 0;

	uf::renderer::states::rebuild = true;
}

const pod::Graph::Flags& uf::graph::flags( pod::Graph& graph ) {
	return graph.flags;
}

uf::stl::string uf::graph::getMaterialName( pod::Graph& graph, size_t materialID ) {
	auto& storage = uf::graph::getStorage( graph );
	if ( !(0 <= materialID && materialID < storage.materials.keys.size() ) ) return "";
	return storage.materials.keys[materialID];
}
uf::stl::string uf::graph::colliderOf( const pod::Graph& graph, const uf::stl::string& meshName ) {
	const auto name = uf::graph::colliderNameOf( meshName );
	return std::find( graph.colliders.begin(), graph.colliders.end(), name ) != graph.colliders.end() ? name : uf::stl::string();
}
uf::stl::string uf::graph::surfaceOf( pod::Graph& graph, int32_t materialID ) {
	auto& storage = uf::graph::getStorage( graph );
	if ( materialID < 0 || (size_t) materialID >= storage.materials.keys.size() ) return "default";
	auto found = storage.surfaces.find( storage.materials.keys[materialID] );
	return found == storage.surfaces.end() ? uf::stl::string( "default" ) : found->second;
}
uf::graph::Sound uf::graph::soundOf( pod::Graph& graph, int32_t materialID, const uf::stl::string& event ) {
	auto& storage = uf::graph::getStorage( graph );
	// (what the engine's own surfaces sound like, for what no graph says: read once, as a graph's are)
	static std::mutex mutex;
	static uf::sound::SurfaceSounds own;
	static bool read = false;
	static uf::stl::unordered_map<uf::stl::string, size_t> last;
	std::lock_guard<std::mutex> lock( mutex );
	if ( !read ) {
		read = true;
		uf::Serializer file;
		if ( uf::io::exists( "snd://surfaces.json" ) && file.readFromFile( "snd://surfaces.json" ) ) uf::property::codecOf<uf::sound::SurfaceSounds>().read( &own, file );
	}
	const auto surface = uf::graph::surfaceOf( graph, materialID );
	const uf::sound::SurfaceSound* sound = NULL;
	for ( const auto* from : { &storage.sounds, &own } ) {
		for ( const auto& name : { surface, uf::stl::string( "default" ) } ) {
			if ( sound ) continue;
			const auto events = from->find( name );
			if ( events == from->end() ) continue;
			const auto candidate = events->second.find( event );
			if ( candidate != events->second.end() && !candidate->second.waves.empty() ) sound = &candidate->second;
		}
	}
	uf::graph::Sound chosen;
	if ( !sound ) return chosen;
	const auto& waves = sound->waves;
	const size_t count = waves.size();
	const auto at = surface + "/" + event;
	size_t index = (size_t) std::rand() % count;
	if ( count > 1 && last.count( at ) && index == last[at] ) index = ( index + 1 ) % count;
	last[at] = index;
	chosen.filename = waves[index];
	const auto between = []( const pod::Vector2f& range ) { return range.x + ( range.y - range.x ) * ( (float) std::rand() / (float) RAND_MAX ); };
	chosen.volume = between( sound->volume );
	chosen.pitch = between( sound->pitch );
	return chosen;
}
pod::Material uf::graph::getMaterial( pod::Graph& graph, size_t materialID ) {
	auto& storage = uf::graph::getStorage( graph );
	auto key = uf::graph::getMaterialName( graph, materialID );
	// looked for, not made: `map[key]` of a missing id inserts an entry with no key
	auto found = storage.materials.map.find( key );
	return found == storage.materials.map.end() ? pod::Material{} : found->second;
}

int32_t uf::graph::materialOf( pod::Graph::Storage& storage, const uf::Mesh& mesh, uint32_t feature ) {
	if ( feature == (uint32_t) -1 ) return -1;
	const auto [ viewID, triID ] = pod::BVH::unpackID( feature );
	if ( viewID >= mesh.buffer_views.size() || mesh.buffer_views[viewID].indirectIndex < 0 ) return -1;
	const size_t draw = (size_t) mesh.buffer_views[viewID].indirectIndex;
	for ( auto& [ key, held ] : storage.meshes.map ) {
		if ( &held != &mesh ) continue;
		auto found = storage.primitives.map.find( key );
		if ( found == storage.primitives.map.end() || draw >= found->second.size() ) return -1;
		return (int32_t) found->second[draw].instance.materialID;
	}
	return -1;
}
