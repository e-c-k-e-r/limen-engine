
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/animation/animator.h>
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
	// paths only: read from the graph's layers at process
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
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() || !entity || uf::graph::despawned( root, (int32_t) index ) ) continue; // in the scene only
		auto found = resources.primitives.map.find( model.meshes[node.mesh] );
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
void uf::graph::initialize( uf::Object& scene ) {
	// its graph components, all created now: other threads look them up later, and a lookup creating one would change components under them
	scene.getComponent<uf::graph::Resources>();
	scene.getComponent<uf::graph::Residency>();
	scene.getComponent<uf::graph::Scenery>();
	scene.getComponent<pod::LightLayers>();
	scene.getComponent<pod::AmbientProbes>();
	scene.getComponent<uf::sound::Surfaces>();
	scene.getComponent<uf::Animators>();
#if !UF_ENV_DREAMCAST
	scene.getComponent<uf::gi::SceneGrid>();
#endif
	uf::graph::initialize( scene.getComponent<uf::graph::Drawn>() );
}
void uf::graph::initialize( uf::graph::Drawn& drawn ) {
	// its GPU side is its renderer scene: its arrays, the GI's, the path tracer's emitters; frame-sized ones are the view's
	if ( !drawn.scene ) drawn.scene = uf::renderer::createScene();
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
	// a file's image converts once into cache://<file>.dtex, as the loader converts files, staged for the Dreamcast to read there; a lightmap is its graph's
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
	if ( desc.rgbe ) return image; // the Dreamcast's lightmaps are in its format already
	const auto size = ext::texconv::dreamcastSize( image, false );
	if ( size == image.getDimensions() ) return image;
	return scratch = image.scale( size, "linear" );
#endif
}
namespace {
	// an image's pixels read again where a model of the holder reads them from (an export's region of its file): one's let go once drawn (the Dreamcast's)
	bool readAgain( const uf::graph::Resources& resources, const uf::stl::string& key, uf::Image& image ) {
		for ( const auto& [ as, held ] : resources.shared.models ) {
			const auto model = held.lock();
			if ( !model ) continue;
			const auto found = model->streams.images.find( key );
			if ( found == model->streams.images.end() ) continue;
			const auto& region = found->second.buffer;
			const size_t length = region.length > 0 ? region.length : uf::io::size( region.filename );
			uf::stl::vector<uint8_t> bytes;
			if ( length == 0 || !uf::io::readAsBuffer( bytes, region.filename, region.offset, length ) ) return false;
			return uf::image::open( image, bytes, region.filename.find( ".dtex" ) != uf::stl::string::npos ? "dtex" : uf::io::extension( region.filename ), false );
		}
		return false;
	}
}
size_t uf::graph::useImages( uf::graph::Resources& resources ) {
	using Usage = uf::renderer::TextureUsage;
	// the flat images in their places, as sendImages lists them (pod::Texture::index counts among them)
	uf::stl::vector<std::pair<const uf::stl::string*, pod::ImageTexture*>> flat;
	for ( const auto& key : resources.images.keys ) {
		auto& entry = resources.images.map[key];
		if ( entry.kind == uf::renderer::TextureKind::FLAT ) flat.emplace_back( &key, &entry );
	}
	uf::stl::vector<uint8_t> uses( flat.size(), 0 ); // (1: a colour slot's, 2: a data slot's)
	for ( const auto& key : resources.materials.keys ) {
		const auto& material = resources.materials.map[key];
		for ( const auto& slot : uf::graph::materialTextures() ) {
			const int32_t id = material.*slot.index;
			if ( id < 0 || (size_t) id >= resources.textures.keys.size() ) continue;
			const int32_t place = resources.textures.map[resources.textures.keys[id]].index;
			if ( place >= 0 && (size_t) place < flat.size() ) uses[place] |= slot.usage == Usage::COLOR ? 1 : 2;
		}
	}
	size_t remade = 0;
	for ( size_t i = 0; i < flat.size(); ++i ) {
		auto& entry = *flat[i].second;
		const Usage usage = uses[i] == 2 ? Usage::DATA : Usage::COLOR;
		if ( entry.desc.usage == usage ) continue;
		entry.desc.usage = usage;
		if ( !entry.texture ) continue; // (made at it when placed or streamed in)
		uf::renderer::destroyTexture( entry.texture );
		entry.texture = 0;
		uf::Image read;
		const bool kept = !entry.data.getPixels().empty();
		if ( !kept && !::readAgain( resources, *flat[i].first, read ) ) continue; // (made at it when streamed in again)
		uf::Image scratch;
		entry.desc.kind = entry.kind;
		entry.texture = uf::renderer::createTexture( graphdetail::drawnImage( kept ? entry.data : read, entry.desc, entry.detail, scratch ), entry.desc );
		++remade;
	}
	return remade;
}
size_t uf::graph::reupload( uf::graph::Resources& resources ) {
	size_t uploaded = 0;
	for ( auto& key : resources.images.keys ) {
		auto& entry = resources.images.map[key];
		entry.texture = 0; // the renderer's, gone with it
		const auto& image = entry.data;
		if ( image.getPixels().empty() || image.size.x == 0 || image.size.y == 0 ) { entry.detail = 0; continue; } // streamed in again; the empty one of its kind until then
		entry.desc.kind = entry.kind;
		uf::Image scratch;
		entry.texture = uf::renderer::createTexture( graphdetail::drawnImage( image, entry.desc, entry.detail, scratch ), entry.desc ); // at the detail it was streamed at
		++uploaded;
	}
	return uploaded;
}
namespace {
	// each holder of graph components once: every initialized scene and every instance's own store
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
	uf::drawable::lost(); // keeps what is hidden
	uf::renderer::forgetScenes(); // objects and draws, added again on gained
	::eachHolder( []( uf::Component& holder ) {
		auto& drawn = holder.getComponent<uf::graph::Drawn>();
		drawn.scene = 0;
		for ( auto& [ key, entry ] : holder.getComponent<uf::graph::Resources>().images.map ) entry.texture = 0; // its detail kept, uploaded again at it
		drawn.meshIds.clear();
	#if !UF_ENV_DREAMCAST
		holder.getComponent<uf::gi::SceneGrid>().dirty = true; // its grid sent again
	#endif
	} );
}
void uf::graph::gained() {
	// a swap: images read in the Dreamcast's layouts for the last renderer are read plainly for this one before upload
	for ( auto* scene : uf::scene::scenes ) if ( scene ) scene->process( [&]( uf::Entity* entity ) {
		if ( entity->hasComponent<uf::graph::Instance>() ) uf::graph::readImagesAgain( *entity );
	} );
	::eachHolder( []( uf::Component& holder ) {
		auto& drawn = holder.getComponent<uf::graph::Drawn>();
		auto& resources = holder.getComponent<uf::graph::Resources>();
		uf::graph::initialize( drawn );
		const size_t uploaded = uf::graph::reupload( resources );
		UF_MSG_DEBUG_IN(Graph, "renderer gained: {} of {} images made again (the rest are streamed in again)", uploaded, resources.images.keys.size() );
		uf::graph::touch( drawn );
		drawn.stale = true;
	} );
	// objects added again as they were, their meshes registered again
	auto& drawn = uf::graph::ofCurrentScene<uf::graph::Drawn>();
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	::eachDrawable( [&]( uf::Object&, pod::Drawable& drawable ) { if ( !drawable.key.empty() ) drawable.mesh = graphdetail::meshIdOf( drawn, resources, drawable.key ); } );
	uf::drawable::gained( drawn.scene );
	// a swap: meshes read for the last renderer's caps are read again for this one's before drawing; graphs read without static GI get its grid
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
	// drawn again as they were; streamed-out ones once streamed in
	::eachDrawable( [&]( uf::Object& entity, pod::Drawable& drawable ) {
		if ( !drawable.drawn || !drawable.object ) return;
		auto found = resources.meshes.map.find( drawable.key );
		if ( found == resources.meshes.map.end() ) return;
		const auto& mesh = found->second;
		if ( mesh.vertex.attributes.empty() || mesh.vertex.attributes.front().buffer >= mesh.buffers.size() || mesh.buffers[mesh.vertex.attributes.front().buffer].empty() ) { drawable.drawn = false; return; }
		const auto state = drawn.states.find( drawable.key );
		if ( state == drawn.states.end() ) { drawable.drawn = false; return; } // not drawn in this scene
		uf::renderer::drawMesh( drawn.scene, drawable.mesh, state->second );
	} );
}
// its BVHs, light layers, probes, surfaces, scenery and GI go with their components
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
pod::Material uf::graph::getMaterial( size_t materialID ) {
	auto& resources = uf::graph::ofCurrentScene<uf::graph::Resources>();
	auto key = uf::graph::getMaterialName( materialID );
	// find, not `map[key]`: a missing id would insert an entry with no key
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
