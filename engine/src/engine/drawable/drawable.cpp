#include <uf/engine/drawable/drawable.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/math/transform.h>

#include <atomic>
#include <cstring>

const uf::property::Table& pod::Drawable::Overrides::properties() {
	using Self = pod::Drawable::Overrides;
	static const auto table = uf::property::table<Self>( "drawn", {
		UF_PROPERTY( sky, "sky", "3D sky room (behind the world)" ),
		UF_PROPERTY( fog.enabled, "fog.enabled", "3D sky room fogged" ),
		UF_PROPERTY( fog.color, "fog.color", "3D sky room fog colour" ),
		UF_PROPERTY( fog.start, "fog.start", "3D sky room fog start, metres" ),
		UF_PROPERTY( fog.end, "fog.end", "3D sky room fog end, metres" ),
		UF_PROPERTY( still, "gi.static", "part of the static GI world" ),
		UF_PROPERTY( color, "color", "colour its draws are multiplied by" ),
		UF_PROPERTY( ambient, "ambient", "light of its place, +x -x +y -y +z -z; none = where it stands" ),
	} );
	return table;
}
const uf::property::Table& pod::Drawable::Overrides::ofDefaults() {
	using Self = pod::Drawable::Overrides;
	using Cull = uf::renderer::Cull;
	using Face = uf::graph::DrawDefaults;
	static const auto table = uf::property::table<Self>( "drawn defaults", {
		UF_PROPERTY( face, "graph.renderer.front face", "front face winding; none = its graph's" ).named( { { "auto", Face::AUTO }, { "cw", Face::CW }, { "ccw", Face::CCW } } ),
		UF_PROPERTY( cull, "graph.renderer.cull mode", "culled faces; none = its graph's" ).named( { { "back", (int64_t) Cull::BACK }, { "front", (int64_t) Cull::FRONT }, { "none", (int64_t) Cull::NONE }, { "both", (int64_t) Cull::BOTH } } ),
	#if !UF_ENV_DREAMCAST
		UF_PROPERTY( fragment, "graph.shaders.fragment", "fragment shader; none = its graph's" ).file(),
	#endif
	} );
	return table;
}
bool pod::Drawable::Overrides::loadsModel( uf::Entity& entity ) {
	const auto* origin = uf::description::originOf( entity );
	if ( !origin ) return false;
	for ( const auto* layer : origin->layers() ) if ( layer && layer->graphed() ) return true;
	return false;
}
namespace {
	static uf::StaticInitialization drawnProperties( []{
		uf::property::Binding binding{ &pod::Drawable::Overrides::properties(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Drawable>() ? (void*) &entity.getComponent<pod::Drawable>().overrides : nullptr; } };
		binding.recorded = false; // build-time state, not recorded
		uf::property::bind( binding );
		// (not on one that loads a model of its own: the names are that model's draw defaults there)
		uf::property::Binding defaults{ &pod::Drawable::Overrides::ofDefaults(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Drawable>() && !pod::Drawable::Overrides::loadsModel( entity ) ? (void*) &entity.getComponent<pod::Drawable>().overrides : nullptr; } };
		defaults.recorded = false;
		uf::property::bind( defaults );
	} );
}

pod::Drawables& uf::drawable::drawables() {
	return uf::scene::getCurrentScene().getComponent<pod::Drawables>();
}

uf::renderer::ObjectId uf::drawable::add( uf::Object& entity, uf::renderer::SceneId scene, uf::renderer::MeshId mesh, const pod::Instance::Object& value, bool follows ) {
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( drawable.object ) uf::drawable::remove( drawable.object );
	drawable.mesh = mesh;
	drawable.object = uf::renderer::addObject( scene, mesh, drawable.joints, drawable.still );
	if ( !drawable.object ) return 0;
	uf::renderer::setObject( drawable.object, value );

	auto& list = uf::drawable::drawables();
	std::lock_guard<std::mutex> lock( *list.mutex );
	auto& item = list.items.emplace_back();
	item.entity = &entity;
	item.scene = scene;
	item.object = drawable.object;
	item.value = value;
	item.follows = follows;
	return drawable.object;
}
void uf::drawable::remove( uf::renderer::ObjectId object ) {
	if ( !object ) return;
	uf::renderer::removeObject( object );
	auto& list = uf::drawable::drawables();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) if ( item.object == object ) { item.entity = NULL; item.object = 0; } // (dropped next tick)
}
void uf::drawable::follow( uf::renderer::ObjectId object, bool follows ) {
	if ( !object ) return;
	auto& list = uf::drawable::drawables();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) if ( item.object == object ) { item.follows = follows; item.ambientValid = false; }
}
void uf::drawable::forget( uf::renderer::SceneId scene ) {
	if ( !scene ) return;
	auto& list = uf::drawable::drawables();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) if ( item.scene == scene ) { item.entity = NULL; item.object = 0; }
}
void uf::drawable::remove( uf::Object& entity ) {
	if ( !entity.hasComponent<pod::Drawable>() ) return;
	auto& drawable = entity.getComponent<pod::Drawable>();
	uf::drawable::remove( drawable.object );
	drawable.object = 0;
	drawable.drawn = false;
}

void uf::drawable::tick( const pod::AmbientProbes* probes ) {
	UF_PROFILE_ZONE("drawables tick");
	auto& list = uf::drawable::drawables();
	std::lock_guard<std::mutex> lock( *list.mutex );
	auto& items = list.items;
	std::erase_if( items, []( const auto& item ) { return !item.entity || !item.object; } ); // (gone)
	const size_t count = items.size();
	// the matrix is only rebuilt when the flattened transform changed
	auto tick = [&]( size_t i ) {
		auto& item = items[i];
		uf::Entity* entity = item.entity;
		if ( item.revision != entity->componentRevision() ) {
			item.transform = const_cast<pod::Transform<>*>( static_cast<const uf::Component*>( entity )->getComponentPointer<pod::Transform<>>() );
			item.revision = entity->componentRevision();
		}
		if ( !item.transform ) return;
		auto flat = uf::transform::flatten( *item.transform );
		const bool moved = !item.flatValid || std::memcmp( &flat.position, &item.flat.position, sizeof(flat.position) ) != 0 || std::memcmp( &flat.orientation, &item.flat.orientation, sizeof(flat.orientation) ) != 0 || std::memcmp( &flat.scale, &item.flat.scale, sizeof(flat.scale) ) != 0;
		if ( !moved && !item.prevStale ) return;
		auto& object = item.value;
		object.previous = object.model;
		if ( moved ) {
			object.model = uf::transform::model( *item.transform );
			item.flat = flat; item.flatValid = true;
			if ( item.follows && probes ) uf::graph::followAmbient( *probes, flat.position, item.ambientAt, item.ambientValid, object );
		}
		item.prevStale = moved;
		item.dirty = true;
	};
	// big ones on the workers
	constexpr size_t chunk = 128;
	if ( count >= chunk * 4 && uf::thread::workers > 0 ) {
		std::atomic<size_t> next{ 0 };
		auto work = [&]{ for ( size_t begin = next.fetch_add( chunk ); begin < count; begin = next.fetch_add( chunk ) ) for ( size_t i = begin; i < std::min( begin + chunk, count ); ++i ) tick( i ); };
		auto tasks = uf::thread::schedule( true, false );
		for ( size_t i = 0, workers = std::min<size_t>( uf::thread::workers, count / chunk ); i < workers; ++i ) tasks.queue( work );
		auto tracker = uf::thread::execute( tasks );
		work();
		uf::thread::wait( tracker );
	} else for ( size_t i = 0; i < count; ++i ) tick( i );
	for ( auto& item : items ) if ( item.dirty ) { item.dirty = false; uf::renderer::setObject( item.object, item.value ); }
}

void uf::drawable::lost() {
	auto& list = uf::drawable::drawables();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) {
		item.hidden = item.object && uf::renderer::isHidden( item.object );
		item.object = 0;
		if ( item.entity ) { auto& drawable = item.entity->getComponent<pod::Drawable>(); drawable.object = 0; drawable.mesh = 0; }
	}
}
void uf::drawable::gained( uf::renderer::SceneId scene ) {
	auto& list = uf::drawable::drawables();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) {
		if ( !item.entity ) continue;
		auto& drawable = item.entity->getComponent<pod::Drawable>();
		item.scene = scene;
		drawable.object = item.object = uf::renderer::addObject( scene, drawable.mesh, drawable.joints, drawable.still );
		uf::renderer::setObject( item.object, item.value );
		if ( item.hidden ) uf::renderer::setHidden( item.object, true );
	}
}
