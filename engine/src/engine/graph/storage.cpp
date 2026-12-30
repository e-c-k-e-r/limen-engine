
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/gi/static.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/memcpy.h>

#include <limen/engine/ext.h>

#include "graph_internal.h"
#include <limen/ext/texconv/texconv.h>
#include <limen/utils/io/file.h>
#include <limen/utils/init/init.h>
#include <cstdlib>
#include <limits>
#include <mutex>

using namespace graphdetail;

// same names as the scene's keys
const limen::property::Table& limen::graph::Scenery::properties() {
	using Self = limen::graph::Scenery;
	static const auto table = limen::property::table<Self>( "scenery", {
		LIMEN_PROPERTY( sky, "sky.image", "sky cube map, an image's key" ),
		LIMEN_PROPERTY( fog.distance.x, "light.fog.distance.from", "distance fog start, metres" ),
		LIMEN_PROPERTY( fog.distance.y, "light.fog.distance.to", "distance fog end, metres" ),
		LIMEN_PROPERTY( fog.distance.z, "light.fog.distance.most", "distance fog max; 0 = none" ).range( 0, 1 ),
		LIMEN_PROPERTY( fog.color, "light.fog.distance.color", "distance fog colour" ),
		LIMEN_PROPERTY( ambient, "sky.ambient", "the sky's light (a map's), over the scene's light.ambient; unset: the scene's" ),
		LIMEN_PROPERTY( bounced, "lightmaps.bounced", "its lightmaps hold bounced light; false: the GI adds the still world's over them" ),
	} );
	return table;
}
namespace {
	// paths only: read from the graph's layers at process
	static limen::init::Registration sceneryProperties( []{ limen::property::bind( { &limen::graph::Scenery::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ); } );
}

limen::Component& limen::graph::currentHolder() {
	return limen::scene::current();
}
limen::Component& limen::graph::holderOf( const limen::graph::ImportContext& import ) {
	if ( import.store ) return *import.store;
	return limen::graph::currentHolder();
}
limen::Component& limen::graph::holderOf( const limen::Object& root ) {
	const auto* instance = limen::graph::instanceOf( root );
	if ( instance && instance->hold.home && !instance->hold.alive.expired() ) return *instance->hold.home;
	return limen::graph::currentHolder();
}

pod::AABB limen::graph::bounds( limen::Object& root, const pod::Matrix4f& into ) {
	constexpr float big = std::numeric_limits<float>::max();
	pod::AABB out{ .min = { big, big, big }, .max = { -big, -big, -big } };
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	std::lock_guard<std::mutex> lock( *resources.mutex );
	const auto& model = limen::graph::modelOf( root );
	for ( size_t index = 0; index < model.nodes.size(); ++index ) {
		const auto& node = model.nodes[index];
		auto* entity = limen::graph::entityOf( root, (int32_t) index );
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() || !entity || limen::graph::despawned( root, (int32_t) index ) ) continue; // in the scene only
		auto found = resources.primitives.map.find( model.meshes[node.mesh] );
		if ( found == resources.primitives.map.end() ) continue;
		const auto place = limen::matrix::multiply( into, limen::transform::model( entity->getComponent<pod::Transform<>>(), true ) );
		for ( const auto& primitive : found->second ) {
			const auto& b = primitive.instance.bounds;
			if ( b.min.x > b.max.x ) continue;
			for ( int i = 0; i < 8; ++i ) {
				const auto p = limen::matrix::multiply( place, pod::Vector3f{ i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z } );
				out.min = limen::vector::min( out.min, p ); out.max = limen::vector::max( out.max, p );
			}
		}
	}
	return out;
}
void limen::graph::initialize( limen::Object& scene ) {
	// its graph components, all created now: other threads look them up later, and a lookup creating one would change components under them
	scene.getComponent<limen::graph::Resources>();
	scene.getComponent<limen::graph::Residency>();
	scene.getComponent<limen::graph::Scenery>();
	scene.getComponent<pod::LightLayers>();
	scene.getComponent<pod::AmbientProbes>();
	scene.getComponent<pod::ReflectionProbes>();
	scene.getComponent<limen::sound::Surfaces>();
	scene.getComponent<limen::Animators>();
#if !LIMEN_ENV_DREAMCAST
	scene.getComponent<limen::gi::SceneGrid>();
#endif
	limen::graph::initialize( scene.getComponent<limen::graph::Drawn>() );
}
void limen::graph::initialize( limen::graph::Drawn& drawn ) {
	// its GPU side is its renderer scene: its arrays, the GI's, the path tracer's emitters; frame-sized ones are the view's
	if ( !drawn.scene ) drawn.scene = limen::renderer::createScene();
}

pod::Image graphdetail::halvedTimes( const pod::Image& image, int times ) {
	pod::Image out;
	out = image;
	for ( int i = 0; i < times; ++i ) out = limen::image::halve( out );
	return out;
}
const pod::Image& graphdetail::drawnImage( const pod::Image& image, const limen::renderer::TextureDesc& desc, int detail, pod::Image& scratch ) {
	namespace Format = limen::renderer::enums::Format;
	const bool packed = image.format >= Format::PVR_ARGB1555_TWID && image.format <= Format::PVR_ARGB4444_VQ_MIPMAP;
	if ( !limen::renderer::caps().dtex || packed || desc.kind != limen::renderer::TextureKind::FLAT || desc.usage != limen::renderer::TextureUsage::COLOR || image.pixels.empty() ) {
		if ( detail <= 0 || packed ) return image;
		return scratch = graphdetail::halvedTimes( image, detail );
	}
	// a file's image converts once into cache://<file>.dtex, as the loader converts files, staged for the Dreamcast to read there; a lightmap is its graph's
	const auto& file = image.filename;
	const auto extension = limen::string::lowercase( limen::io::extension( file ) );
	const bool own = LIMEN_IMPLICIT_CACHE && !desc.rgbe && ( extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga" || extension == "vtf" );
	const auto cached = own ? "cache://" + limen::io::replace_extension( file, "dtex" ) : limen::stl::string();
	limen::stl::vector<uint8_t> bytes;
	if ( own && limen::io::exists( cached ) && limen::io::mtime( file ) <= limen::io::mtime( cached ) && limen::io::readAsBuffer( bytes, cached ) && limen::image::open( scratch, bytes, "dtex", false ) ) return scratch;
	bytes.clear();
#if LIMEN_USE_DC_TEXCONV
	ext::texconv::save( ext::texconv::dreamcast( image, desc.rgbe ), bytes );
	if ( bytes.empty() || !limen::image::open( scratch, bytes, "dtex", false ) ) return image;
	if ( own ) limen::io::write( cached, bytes.data(), bytes.size() );
	return scratch;
#else
	if ( desc.rgbe ) return image; // the Dreamcast's lightmaps are in its format already
	const auto size = ext::texconv::dreamcastSize( image, false );
	if ( size == image.size ) return image;
	return scratch = limen::image::scale( image, size, "linear" );
#endif
}
namespace {
	// an image's pixels read again where a model of the holder reads them from (an export's region of its file): one's let go once drawn (the Dreamcast's)
	bool readAgain( const limen::graph::Resources& resources, const limen::stl::string& key, pod::Image& image ) {
		for ( const auto& [ as, held ] : resources.shared.models ) {
			const auto model = held.lock();
			if ( !model ) continue;
			const auto found = model->streams.images.find( key );
			if ( found == model->streams.images.end() ) continue;
			const auto& region = found->second.buffer;
			const size_t length = region.length > 0 ? region.length : limen::io::size( region.filename );
			limen::stl::vector<uint8_t> bytes;
			if ( length == 0 || !limen::io::readAsBuffer( bytes, region.filename, region.offset, length ) ) return false;
			return limen::image::open( image, bytes, region.filename.find( ".dtex" ) != limen::stl::string::npos ? "dtex" : limen::io::extension( region.filename ), false );
		}
		return false;
	}
}
size_t limen::graph::useImages( limen::graph::Resources& resources ) {
	using Usage = limen::renderer::TextureUsage;
	// the flat images in their places, as sendImages lists them (pod::Texture::index counts among them)
	limen::stl::vector<std::pair<const limen::stl::string*, pod::ImageTexture*>> flat;
	for ( const auto& key : resources.images.keys ) {
		auto& entry = resources.images.map[key];
		if ( entry.kind == limen::renderer::TextureKind::FLAT ) flat.emplace_back( &key, &entry );
	}
	limen::stl::vector<uint8_t> uses( flat.size(), 0 ); // (1: a colour slot's, 2: a data slot's)
	for ( const auto& key : resources.materials.keys ) {
		const auto& material = resources.materials.map[key];
		for ( const auto& slot : limen::graph::materialTextures() ) {
			const int32_t id = material.*slot.index;
			if ( id < 0 || (size_t) id >= resources.textures.keys.size() ) continue;
			const int32_t place = resources.textures.map[resources.textures.keys[id]].index;
			// (a detail at st is drawn as a texture of its own where no shader lays it: an eye's iris, GL's and the PVR's second texture)
			const bool drawn = slot.usage == Usage::COLOR || ( slot.index == &pod::Material::indexDetail && ( material.flags & pod::Material::Flags::DETAIL_AT_ST ) );
			if ( place >= 0 && (size_t) place < flat.size() ) uses[place] |= drawn ? 1 : 2;
		}
	}
	size_t remade = 0;
	for ( size_t i = 0; i < flat.size(); ++i ) {
		auto& entry = *flat[i].second;
		const Usage usage = uses[i] == 2 ? Usage::DATA : Usage::COLOR;
		if ( entry.desc.usage == usage ) continue;
		entry.desc.usage = usage;
		if ( !entry.texture ) continue; // (made at it when placed or streamed in)
		limen::renderer::destroyTexture( entry.texture );
		entry.texture = 0;
		pod::Image read;
		const bool kept = !entry.data.pixels.empty();
		if ( !kept && !::readAgain( resources, *flat[i].first, read ) ) continue; // (made at it when streamed in again)
		pod::Image scratch;
		entry.desc.kind = entry.kind;
		entry.texture = limen::renderer::createTexture( graphdetail::drawnImage( kept ? entry.data : read, entry.desc, entry.detail, scratch ), entry.desc );
		++remade;
	}
	return remade;
}
size_t limen::graph::reupload( limen::graph::Resources& resources ) {
	size_t uploaded = 0;
	for ( auto& key : resources.images.keys ) {
		auto& entry = resources.images.map[key];
		entry.texture = 0; // the renderer's, gone with it
		const auto& image = entry.data;
		if ( image.pixels.empty() || image.size.x == 0 || image.size.y == 0 ) { entry.detail = 0; continue; } // streamed in again; the empty one of its kind until then
		entry.desc.kind = entry.kind;
		pod::Image scratch;
		entry.texture = limen::renderer::createTexture( graphdetail::drawnImage( image, entry.desc, entry.detail, scratch ), entry.desc ); // at the detail it was streamed at
		++uploaded;
	}
	return uploaded;
}
namespace {
	// each holder of graph components once: every initialized scene and every instance's own store
	void eachHolder( const std::function<void( limen::Component& )>& fn ) {
		limen::stl::vector<limen::Component*> seen;
		const auto visit = [&]( limen::Component* holder ) {
			if ( !holder || std::find( seen.begin(), seen.end(), holder ) != seen.end() ) return;
			seen.emplace_back( holder );
			fn( *holder );
		};
		for ( auto* scene : limen::scene::scenes ) {
			if ( !scene ) continue;
			if ( scene->hasComponent<limen::graph::Drawn>() ) visit( scene );
			scene->process( [&]( limen::Entity* entity ) {
				if ( const auto* instance = limen::graph::instanceOf( std::as_const( *entity ) ) ) visit( instance->hold.own.get() );
			} );
		}
	}
	void eachDrawable( const std::function<void( limen::Object&, pod::Drawable& )>& fn ) {
		for ( auto* scene : limen::scene::scenes ) if ( scene ) scene->process( [&]( limen::Entity* entity ) {
			if ( entity->hasComponent<pod::Drawable>() ) fn( entity->as<limen::Object>(), entity->getComponent<pod::Drawable>() );
		} );
	}
}
void limen::graph::lost() {
	limen::drawable::lost(); // keeps what is hidden
	limen::renderer::forgetScenes(); // objects and draws, added again on gained
	::eachHolder( []( limen::Component& holder ) {
		auto& drawn = holder.getComponent<limen::graph::Drawn>();
		drawn.scene = 0;
		for ( auto& [ key, entry ] : holder.getComponent<limen::graph::Resources>().images.map ) entry.texture = 0; // its detail kept, uploaded again at it
		drawn.meshIds.clear();
	#if !LIMEN_ENV_DREAMCAST
		holder.getComponent<limen::gi::SceneGrid>().dirty = true; // its grid sent again
	#endif
	} );
}
void limen::graph::gained() {
	// a swap: images read in the Dreamcast's layouts for the last renderer are read plainly for this one before upload
	for ( auto* scene : limen::scene::scenes ) if ( scene ) scene->process( [&]( limen::Entity* entity ) {
		if ( entity->hasComponent<limen::graph::Instance>() ) limen::graph::readImagesAgain( *entity );
	} );
	::eachHolder( []( limen::Component& holder ) {
		auto& drawn = holder.getComponent<limen::graph::Drawn>();
		auto& resources = holder.getComponent<limen::graph::Resources>();
		limen::graph::initialize( drawn );
		const size_t uploaded = limen::graph::reupload( resources );
		LIMEN_MSG_DEBUG_IN(Graph, "renderer gained: {} of {} images made again (the rest are streamed in again)", uploaded, resources.images.keys.size() );
		limen::graph::touch( drawn );
		drawn.stale = true;
	} );
	// objects added again as they were, their meshes registered again
	auto& drawn = limen::graph::ofCurrentScene<limen::graph::Drawn>();
	auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	::eachDrawable( [&]( limen::Object&, pod::Drawable& drawable ) { if ( !drawable.key.empty() ) drawable.mesh = graphdetail::meshIdOf( drawn, resources, drawable.key ); } );
	limen::drawable::gained( drawn.scene );
	// a swap: meshes read for the last renderer's caps are read again for this one's before drawing; graphs read without static GI get its grid
#if !LIMEN_ENV_DREAMCAST
	limen::stl::vector<limen::Component*> withoutGI;
	::eachHolder( [&]( limen::Component& holder ) { if ( !holder.getComponent<limen::gi::SceneGrid>().world ) withoutGI.emplace_back( &holder ); } );
#endif
	for ( auto* scene : limen::scene::scenes ) if ( scene ) scene->process( [&]( limen::Entity* entity ) {
		if ( !entity->hasComponent<limen::graph::Instance>() ) return;
		limen::graph::readMeshesAgain( *entity );
	#if !LIMEN_ENV_DREAMCAST
		if ( limen::renderer::caps().gi && std::find( withoutGI.begin(), withoutGI.end(), &limen::graph::holderOf( *entity ) ) != withoutGI.end() ) limen::gi::meshChanged( *entity );
	#endif
	} );
	// drawn again as they were; streamed-out ones once streamed in
	::eachDrawable( [&]( limen::Object& entity, pod::Drawable& drawable ) {
		if ( !drawable.drawn || !drawable.object ) return;
		auto found = resources.meshes.map.find( drawable.key );
		if ( found == resources.meshes.map.end() ) return;
		const auto& mesh = found->second;
		if ( mesh.vertex.attributes.empty() || mesh.vertex.attributes.front().buffer >= mesh.buffers.size() || mesh.buffers[mesh.vertex.attributes.front().buffer].empty() ) { drawable.drawn = false; return; }
		const auto state = drawn.states.find( drawable.key );
		if ( state == drawn.states.end() ) { drawable.drawn = false; return; } // not drawn in this scene
		limen::renderer::drawMesh( drawn.scene, drawable.mesh, state->second );
	} );
}
// its BVHs, light layers, probes, surfaces, scenery and GI go with their components
void limen::graph::destroy( limen::Component& holder ) {
	auto& drawn = holder.getComponent<limen::graph::Drawn>();
	auto& residency = holder.getComponent<limen::graph::Residency>();
	auto& resources = holder.getComponent<limen::graph::Resources>();
	for ( auto& [ key, id ] : drawn.meshIds ) limen::renderer::destroyMesh( id );
	drawn = {};
	residency = {};
	// cleanup graphic handles
	for ( auto& pair : resources.images.map ) {
		limen::image::clear( pair.second.data );
		limen::renderer::destroyTexture( pair.second.texture );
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
	limen::drawable::forget( drawn.scene );
	limen::renderer::destroyScene( drawn.scene );
	drawn.scene = 0;

	limen::renderer::states::rebuild = true;
}

limen::stl::string limen::graph::getMaterialName( size_t materialID ) {
	auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	if ( !(0 <= materialID && materialID < resources.materials.keys.size() ) ) return "";
	return resources.materials.keys[materialID];
}
limen::stl::string limen::graph::colliderOf( const limen::graph::Model& model, const limen::stl::string& meshName ) {
	const auto name = limen::graph::colliderNameOf( meshName );
	const auto& colliders = model.colliders;
	return std::find( colliders.begin(), colliders.end(), name ) != colliders.end() ? name : limen::stl::string();
}
pod::Material limen::graph::getMaterial( size_t materialID ) {
	auto& resources = limen::graph::ofCurrentScene<limen::graph::Resources>();
	auto key = limen::graph::getMaterialName( materialID );
	// find, not `map[key]`: a missing id would insert an entry with no key
	auto found = resources.materials.map.find( key );
	return found == resources.materials.map.end() ? pod::Material{} : found->second;
}

int32_t limen::graph::materialOf( const limen::graph::Resources& resources, const limen::Mesh& mesh, uint32_t feature ) {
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
