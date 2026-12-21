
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
const uf::property::Table& uf::graph::Scenery::properties() {
	using Self = uf::graph::Scenery;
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
	static uf::StaticInitialization sceneryProperties( []{ uf::property::bind( { &uf::graph::Scenery::properties(), []( uf::Entity& ) -> void* { return nullptr; } } ); } );
}

uf::Component& uf::graph::currentHolder() {
	return uf::scene::getCurrentScene();
}
uf::Component& uf::graph::holderOf( const uf::graph::ImportContext& import ) {
	if ( import.store ) return *import.store;
	return uf::graph::currentHolder();
}
uf::Component& uf::graph::holderOf( const uf::Object& root ) {
	const auto* instance = uf::graph::instanceOf( root );
	if ( instance && instance->hold.home && !instance->hold.alive.expired() ) return *instance->hold.home;
	return uf::graph::currentHolder();
}

pod::AABB uf::graph::bounds( uf::Object& root, const pod::Matrix4f& into ) {
	constexpr float big = std::numeric_limits<float>::max();
	pod::AABB out{ .min = { big, big, big }, .max = { -big, -big, -big } };
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	const auto& model = uf::graph::modelOf( root );
	for ( size_t index = 0; index < model.nodes.size(); ++index ) {
		const auto& node = model.nodes[index];
		auto* entity = uf::graph::entityOf( root, (int32_t) index );
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.primitives.size() || !entity ) continue;
		auto found = resources.primitives.map.find( model.primitives[node.mesh] );
		if ( found == resources.primitives.map.end() ) continue;
		const auto place = uf::matrix::multiply( into, uf::transform::model( entity->getComponent<pod::Transform<>>(), true ) );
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
void uf::graph::initialize() {
	uf::graph::initialize( uf::scene::getCurrentScene() );
}
void uf::graph::initialize( uf::Object& scene ) {
	// what it holds of its graphs, all made now: they are looked up from other threads after (one made by a lookup would change its components under them)
	scene.getComponent<uf::graph::Resources>();
	scene.getComponent<uf::graph::Residency>();
	scene.getComponent<uf::graph::Scenery>();
	scene.getComponent<pod::LightLayers>();
	scene.getComponent<pod::AmbientProbes>();
	scene.getComponent<uf::sound::Surfaces>();
#if !UF_ENV_DREAMCAST
	scene.getComponent<uf::gi::SceneGrid>();
#endif
	uf::graph::initialize( scene.getComponent<uf::graph::Drawn>() );
}
void uf::graph::initialize( uf::graph::Drawn& drawn ) {
	// what it is on the GPU is its renderer scene's: its arrays, the GI's, the path tracer's emitters (a view's own, a frame's size, are the view's)
	if ( !drawn.scene ) drawn.scene = uf::renderer::createScene();
}

void uf::graph::destroy() {
	uf::graph::destroy( uf::graph::currentHolder() );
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
size_t uf::graph::reupload( uf::graph::Resources& resources ) {
	size_t made = 0;
	for ( auto& key : resources.images.keys ) {
		auto& entry = resources.images.map[key];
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
	// what holds graphs' components: every scene (one made: uf::graph::initialize), and the stores instances' imports kept of their own, each once
	void eachHolder( const std::function<void( uf::Component& )>& fn ) {
		uf::stl::vector<uf::Component*> seen;
		const auto visit = [&]( uf::Component* holder ) {
			if ( !holder || std::find( seen.begin(), seen.end(), holder ) != seen.end() ) return;
			seen.emplace_back( holder );
			fn( *holder );
		};
		for ( auto* scene : uf::scene::scenes ) {
			if ( !scene ) continue;
			if ( scene->hasComponent<uf::graph::Drawn>() ) visit( scene );
			scene->process( [&]( uf::Entity* entity ) {
				if ( const auto* instance = uf::graph::instanceOf( std::as_const( *entity ) ) ) visit( instance->hold.own.get() );
			} );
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
	::eachHolder( []( uf::Component& holder ) {
		auto& drawn = holder.getComponent<uf::graph::Drawn>();
		drawn.scene = 0;
		for ( auto& [ key, entry ] : holder.getComponent<uf::graph::Resources>().images.map ) entry.texture = 0; // (its detail kept: made again at it)
		drawn.meshIds.clear();
	#if !UF_ENV_DREAMCAST
		holder.getComponent<uf::gi::SceneGrid>().dirty = true; // (its grid sent again)
	#endif
	} );
}
void uf::graph::gained() {
	// (a swap: images read as the Dreamcast's layouts for the last renderer read as themselves for this one, before they are uploaded again)
	for ( auto* scene : uf::scene::scenes ) if ( scene ) scene->process( [&]( uf::Entity* entity ) {
		if ( entity->hasComponent<uf::graph::Instance>() ) uf::graph::readImagesAgain( *entity );
	} );
	::eachHolder( []( uf::Component& holder ) {
		auto& drawn = holder.getComponent<uf::graph::Drawn>();
		auto& resources = holder.getComponent<uf::graph::Resources>();
		uf::graph::initialize( drawn );
		const size_t made = uf::graph::reupload( resources );
		UF_MSG_DEBUG_IN(Graph, "renderer gained: {} of {} images made again (the rest are streamed in again)", made, resources.images.keys.size() );
		uf::graph::touch( drawn );
		drawn.stale = true;
	} );
	// objects added again, as they were, of their meshes registered again
	auto& drawn = uf::graph::ofCurrentScene<uf::graph::Drawn>();
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	::eachDrawable( [&]( uf::Object&, pod::Drawable& drawable ) { if ( !drawable.key.empty() ) drawable.mesh = graphdetail::meshIdOf( drawn, resources, drawable.key ); } );
	uf::drawable::gained( drawn.scene );
	// (a swap: meshes read for the last renderer's caps read again for this one's, before what draws them is made; the static GI's grid made for graphs read under a renderer without it)
#if !UF_ENV_DREAMCAST
	uf::stl::vector<uf::Component*> withoutGI;
	::eachHolder( [&]( uf::Component& holder ) { if ( !holder.getComponent<uf::gi::SceneGrid>().world ) withoutGI.emplace_back( &holder ); } );
#endif
	for ( auto* scene : uf::scene::scenes ) if ( scene ) scene->process( [&]( uf::Entity* entity ) {
		if ( !entity->hasComponent<uf::graph::Instance>() ) return;
		uf::graph::readMeshesAgain( *entity );
	#if !UF_ENV_DREAMCAST
		if ( uf::renderer::caps().gi && std::find( withoutGI.begin(), withoutGI.end(), &uf::graph::holderOf( *entity ) ) != withoutGI.end() ) uf::gi::meshChanged( *entity );
	#endif
	} );
	// drawn again, as they were (streamed out: drawn when streamed in)
	::eachDrawable( [&]( uf::Object& entity, pod::Drawable& drawable ) {
		if ( !drawable.drawn || !drawable.object ) return;
		auto found = resources.meshes.map.find( drawable.key );
		if ( found == resources.meshes.map.end() ) return;
		const auto& mesh = found->second;
		if ( mesh.vertex.attributes.empty() || mesh.vertex.attributes.front().buffer >= mesh.buffers.size() || mesh.buffers[mesh.vertex.attributes.front().buffer].empty() ) { drawable.drawn = false; return; }
		uf::renderer::drawMesh( drawn.scene, drawable.mesh, drawable.state );
	} );
}
// (its BVHs, light layers, probes, surfaces, scenery and GI go with their components)
void uf::graph::destroy( uf::Component& holder ) {
	auto& drawn = holder.getComponent<uf::graph::Drawn>();
	auto& residency = holder.getComponent<uf::graph::Residency>();
	auto& resources = holder.getComponent<uf::graph::Resources>();
	for ( auto& [ key, id ] : drawn.meshIds ) uf::renderer::destroyMesh( id );
	drawn = {};
	residency = {};
	// cleanup graphic handles
	for ( auto& pair : resources.images.map ) {
		pair.second.data.clear();
		uf::renderer::destroyTexture( pair.second.texture );
		pair.second.texture = 0;
	}

	for ( auto& pair : resources.meshes.map ) pair.second.destroy();

	// cleanup the registry
	resources.primitives.clear();
	resources.meshes.clear();
	resources.images.clear();
	resources.materials.clear();
	resources.textures.clear();
	resources.samplers.clear();
	resources.skins.clear();
	resources.animations.clear();

	// its renderer scene's arrays and objects are freed by the renderer when the frames in flight are done with them
	uf::drawable::forget( drawn.scene );
	uf::renderer::destroyScene( drawn.scene );
	drawn.scene = 0;

	uf::renderer::states::rebuild = true;
}

uf::stl::string uf::graph::getMaterialName( size_t materialID ) {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	if ( !(0 <= materialID && materialID < resources.materials.keys.size() ) ) return "";
	return resources.materials.keys[materialID];
}
uf::stl::string uf::graph::colliderOf( const uf::graph::Model& model, const uf::stl::string& meshName ) {
	const auto name = uf::graph::colliderNameOf( meshName );
	const auto& colliders = model.colliders;
	return std::find( colliders.begin(), colliders.end(), name ) != colliders.end() ? name : uf::stl::string();
}
uf::stl::string uf::graph::surfaceOf( int32_t materialID ) {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	if ( materialID < 0 || (size_t) materialID >= resources.materials.keys.size() ) return "default";
	const auto& surfaces = uf::graph::ofCurrentScene<uf::sound::Surfaces>().byMaterial;
	auto found = surfaces.find( resources.materials.keys[materialID] );
	return found == surfaces.end() ? uf::stl::string( "default" ) : found->second;
}
uf::graph::Sound uf::graph::soundOf( int32_t materialID, const uf::stl::string& event ) {
	auto& sounds = uf::graph::ofCurrentScene<uf::sound::Surfaces>().sounds;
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
	const auto surface = uf::graph::surfaceOf( materialID );
	const uf::sound::SurfaceSound* sound = NULL;
	for ( const auto* from : { &sounds, &own } ) {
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
pod::Material uf::graph::getMaterial( size_t materialID ) {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	auto key = uf::graph::getMaterialName( materialID );
	// looked for, not made: `map[key]` of a missing id inserts an entry with no key
	auto found = resources.materials.map.find( key );
	return found == resources.materials.map.end() ? pod::Material{} : found->second;
}

int32_t uf::graph::materialOf( const uf::graph::Resources& resources, const uf::Mesh& mesh, uint32_t feature ) {
	if ( feature == (uint32_t) -1 ) return -1;
	const auto [ viewID, triID ] = pod::BVH::unpackID( feature );
	if ( viewID >= mesh.buffer_views.size() || mesh.buffer_views[viewID].indirectIndex < 0 ) return -1;
	const size_t draw = (size_t) mesh.buffer_views[viewID].indirectIndex;
	for ( auto& [ key, held ] : resources.meshes.map ) {
		if ( &held != &mesh ) continue;
		auto found = resources.primitives.map.find( key );
		if ( found == resources.primitives.map.end() || draw >= found->second.size() ) return -1;
		return (int32_t) found->second[draw].instance.materialID;
	}
	return -1;
}
