#include <limen/engine/drawable/drawable.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/property/property.h>
#include <limen/utils/io/console.h>
#include <algorithm>
#include <cmath>

#include <atomic>
#include <cstring>

const limen::property::Table& pod::Drawable::Overrides::properties() {
	using Self = pod::Drawable::Overrides;
	static const auto table = limen::property::table<Self>( "drawn", {
		LIMEN_PROPERTY( sky, "sky", "3D sky room (behind the world)" ),
		LIMEN_PROPERTY( fog.enabled, "fog.enabled", "3D sky room fogged" ),
		LIMEN_PROPERTY( fog.color, "fog.color", "3D sky room fog colour" ),
		LIMEN_PROPERTY( fog.start, "fog.start", "3D sky room fog start, metres" ),
		LIMEN_PROPERTY( fog.end, "fog.end", "3D sky room fog end, metres" ),
		LIMEN_PROPERTY( still, "gi.static", "part of the static GI world" ),
		LIMEN_PROPERTY( shadowless, "shadow.none", "casts no shadow" ),
		LIMEN_PROPERTY( follows, "ambient.follow", "its ambient follows it as it moves (what a body with mass or a skin has anyway)" ),
		LIMEN_PROPERTY( color, "color", "colour its draws are multiplied by" ),
		LIMEN_PROPERTY( ambient, "ambient", "light of its place, +x -x +y -y +z -z; none = where it stands" ),
	#if !LIMEN_ENV_DREAMCAST
		LIMEN_PROPERTY( vertexLight, "light.vertex", "its vertices' baked light, RGBE a key its mesh's st names (a static prop's VRAD lighting)" ),
	#endif
	} );
	return table;
}
const limen::property::Table& pod::Drawable::Overrides::ofDefaults() {
	using Self = pod::Drawable::Overrides;
	using Cull = limen::renderer::Cull;
	using Face = limen::graph::DrawDefaults;
	static const auto table = limen::property::table<Self>( "drawn defaults", {
		LIMEN_PROPERTY( face, "graph.renderer.front face", "front face winding; none = its graph's" ).named( { { "auto", Face::AUTO }, { "cw", Face::CW }, { "ccw", Face::CCW } } ),
		LIMEN_PROPERTY( cull, "graph.renderer.cull mode", "culled faces; none = its graph's" ).named( { { "back", (int64_t) Cull::BACK }, { "front", (int64_t) Cull::FRONT }, { "none", (int64_t) Cull::NONE }, { "both", (int64_t) Cull::BOTH } } ),
	#if !LIMEN_ENV_DREAMCAST
		LIMEN_PROPERTY( fragment, "graph.shaders.fragment", "fragment shader; none = its graph's" ).file(),
	#endif
	} );
	return table;
}
bool limen::drawable::loadsModel( limen::Entity& entity ) {
	const auto* origin = limen::description::originOf( entity );
	if ( !origin ) return false;
	for ( const auto* layer : origin->layers() ) if ( layer && layer->graphed() ) return true;
	return false;
}
namespace {
	static limen::init::Registration drawnProperties( []{
		limen::property::Binding binding{ &pod::Drawable::Overrides::properties(), []( limen::Entity& entity ) -> void* { return entity.hasComponent<pod::Drawable>() ? (void*) &entity.getComponent<pod::Drawable>().overrides : nullptr; } };
		binding.recorded = false; // build-time state, not recorded
		limen::property::bind( binding );
		// (not on one that loads a model of its own: the names are that model's draw defaults there)
		limen::property::Binding defaults{ &pod::Drawable::Overrides::ofDefaults(), []( limen::Entity& entity ) -> void* { return entity.hasComponent<pod::Drawable>() && !limen::drawable::loadsModel( entity ) ? (void*) &entity.getComponent<pod::Drawable>().overrides : nullptr; } };
		defaults.recorded = false;
		limen::property::bind( defaults );
	} );
}

limen::drawable::Drawables& limen::drawable::current() {
	return limen::scene::current().getComponent<limen::drawable::Drawables>();
}

limen::renderer::ObjectId limen::drawable::add( limen::Object& entity, limen::renderer::SceneId scene, limen::renderer::MeshId mesh, const pod::Instance::Object& value, bool follows ) {
	auto& drawable = entity.getComponent<pod::Drawable>();
	if ( drawable.object ) limen::drawable::remove( drawable.object );
	drawable.mesh = mesh;
	drawable.object = limen::renderer::addObject( scene, mesh, drawable.joints, drawable.still, drawable.overrides.shadowless );
	if ( !drawable.object ) return 0;
	limen::renderer::setObject( drawable.object, value );
#if !LIMEN_ENV_DREAMCAST
	if ( !drawable.overrides.vertexLight.empty() ) limen::renderer::setVertexLight( drawable.object, drawable.overrides.vertexLight.data(), drawable.overrides.vertexLight.size() );
#endif

	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	auto& item = list.items.emplace_back();
	item.entity = &entity;
	item.scene = scene;
	item.object = drawable.object;
	item.value = value;
	item.follows = follows;
	return drawable.object;
}
void limen::drawable::remove( limen::renderer::ObjectId object ) {
	if ( !object ) return;
	limen::renderer::removeObject( object );
	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) if ( item.object == object ) { item.entity = NULL; item.object = 0; } // (dropped next tick)
}
void limen::drawable::follow( limen::renderer::ObjectId object, bool follows ) {
	if ( !object ) return;
	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) if ( item.object == object ) { item.follows = follows; item.ambientValid = false; item.ambientRevision = ~0u; }
}
void limen::drawable::color( limen::Object& entity, const pod::Vector4f& color ) {
	if ( !entity.hasComponent<pod::Drawable>() ) return;
	auto& drawable = entity.getComponent<pod::Drawable>();
	drawable.overrides.color = color;
	if ( !drawable.object ) return;
	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) if ( item.object == drawable.object ) { item.value.color = color; item.dirty = true; }
}
void limen::drawable::forget( limen::renderer::SceneId scene ) {
	if ( !scene ) return;
	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) if ( item.scene == scene ) { item.entity = NULL; item.object = 0; }
}
void limen::drawable::remove( limen::Object& entity ) {
	if ( !entity.hasComponent<pod::Drawable>() ) return;
	auto& drawable = entity.getComponent<pod::Drawable>();
	limen::drawable::remove( drawable.object );
	drawable.object = 0;
	drawable.drawn = false;
}

namespace {
	// limen::settings block engine.scenes.ambient: how fast what moves takes its new place's ambient light (Source's r_lightinterp, 5)
	struct AmbientSettings {
		float interp = 5.0f;
		static const limen::property::Table& properties() {
			using Self = AmbientSettings;
			static const auto table = limen::property::table<Self>( "ambient", {
				LIMEN_PROPERTY( interp, "interp", "how fast a mover's ambient light eases to its new place's, of the way a second; 0 at once" ).min( 0 ),
			} );
			return table;
		}
	} ambientSettings;
	static limen::init::Registration ambientBlock( []{ limen::settings::add( "engine.scenes.ambient", ::ambientSettings ); } );
}
void limen::drawable::tick( const pod::AmbientProbes* probes, const pod::ReflectionProbes* reflections ) {
	LIMEN_PROFILE_ZONE("drawables tick");
	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	auto& items = list.items;
	std::erase_if( items, []( const auto& item ) { return !item.entity || !item.object; } ); // (gone)
	const size_t count = items.size();
	// the matrix is only rebuilt when the flattened transform changed
	auto tick = [&]( size_t i ) {
		auto& item = items[i];
		limen::Entity* entity = item.entity;
		if ( item.revision != entity->componentRevision() ) {
			item.transform = const_cast<pod::Transform<>*>( static_cast<const limen::Component*>( entity )->getComponentPointer<pod::Transform<>>() );
			item.revision = entity->componentRevision();
		}
		if ( !item.transform ) return;
		auto flat = limen::transform::flatten( *item.transform );
		const bool moved = !item.flatValid || std::memcmp( &flat.position, &item.flat.position, sizeof(flat.position) ) != 0 || std::memcmp( &flat.orientation, &item.flat.orientation, sizeof(flat.orientation) ) != 0 || std::memcmp( &flat.scale, &item.flat.scale, sizeof(flat.scale) ) != 0;
		// the nearest reflection probe, again once it is half a metre from where it took it or the probes changed
		if ( reflections && ( !item.probeValid || item.probeRevision != reflections->revision || ( moved && limen::vector::distanceSquared( flat.position, item.probeAt ) > 0.25f ) ) ) {
			const int32_t probe = limen::graph::reflection::nearest( *reflections, flat.position );
			item.probeAt = flat.position;
			item.probeRevision = reflections->revision;
			item.probeValid = true;
			if ( probe != item.probe ) { item.probe = probe; item.probeDirty = true; }
		}
		// (probes that came or went since it took its light, as a map's that arrive after what stands still in it: it takes it again where it is. Only a
		// move took it before: a turret standing still from the start had none until it fell)
		const bool probed = item.follows && probes && item.ambientRevision != probes->revision;
		if ( !moved && !item.prevStale && !item.ambientEasing && !probed ) return;
		auto& object = item.value;
		object.previous = object.model;
		if ( moved || probed ) {
			if ( moved ) {
				object.model = limen::transform::model( *item.transform );
				item.flat = flat; item.flatValid = true;
			}
			if ( probed ) { item.ambientRevision = probes->revision; item.ambientValid = false; }
			// its place's ambient: at once the first time (or with easing off), else eased into
			const bool first = !item.ambientValid;
			if ( item.follows && probes && limen::graph::followAmbient( *probes, flat.position, item.ambientAt, item.ambientValid, item.ambientTo ) ) {
				if ( first || ::ambientSettings.interp <= 0.0f ) { std::copy( item.ambientTo, item.ambientTo + 6, item.ambientNow ); limen::graph::setAmbient( object, item.ambientNow ); item.ambientEasing = false; }
				else item.ambientEasing = true;
			}
		}
		// (a step toward it a frame: Source's lighting state moves r_lightinterp of the way a second)
		if ( item.ambientEasing ) {
			item.ambientEasing = limen::graph::easeAmbient( item.ambientNow, item.ambientTo, ::ambientSettings.interp, limen::time::delta );
			limen::graph::setAmbient( object, item.ambientNow );
		}
		item.prevStale = moved;
		item.dirty = true;
	};
	// big ones on the workers
	constexpr size_t chunk = 128;
	if ( count >= chunk * 4 && limen::thread::workers > 0 ) {
		std::atomic<size_t> next{ 0 };
		auto work = [&]{ for ( size_t begin = next.fetch_add( chunk ); begin < count; begin = next.fetch_add( chunk ) ) for ( size_t i = begin; i < std::min( begin + chunk, count ); ++i ) tick( i ); };
		auto tasks = limen::thread::schedule( true, false );
		for ( size_t i = 0, workers = std::min<size_t>( limen::thread::workers, count / chunk ); i < workers; ++i ) tasks.queue( work );
		auto tracker = limen::thread::execute( tasks );
		work();
		limen::thread::wait( tracker );
	} else for ( size_t i = 0; i < count; ++i ) tick( i );
	for ( auto& item : items ) {
		if ( item.dirty ) { item.dirty = false; limen::renderer::setObject( item.object, item.value ); }
		if ( item.probeDirty ) { item.probeDirty = false; limen::renderer::setProbe( item.object, item.probe ); }
	}
}

void limen::drawable::lost() {
	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) {
		item.hidden = item.object && limen::renderer::isHidden( item.object );
		item.object = 0;
		if ( item.entity ) { auto& drawable = item.entity->getComponent<pod::Drawable>(); drawable.object = 0; drawable.mesh = 0; }
	}
}
void limen::drawable::gained( limen::renderer::SceneId scene ) {
	auto& list = limen::drawable::current();
	std::lock_guard<std::mutex> lock( *list.mutex );
	for ( auto& item : list.items ) {
		if ( !item.entity ) continue;
		auto& drawable = item.entity->getComponent<pod::Drawable>();
		item.scene = scene;
		drawable.object = item.object = limen::renderer::addObject( scene, drawable.mesh, drawable.joints, drawable.still, drawable.overrides.shadowless );
		limen::renderer::setObject( item.object, item.value );
	#if !LIMEN_ENV_DREAMCAST
		if ( !drawable.overrides.vertexLight.empty() ) limen::renderer::setVertexLight( item.object, drawable.overrides.vertexLight.data(), drawable.overrides.vertexLight.size() );
	#endif
		if ( item.probe >= 0 ) limen::renderer::setProbe( item.object, item.probe );
		if ( item.hidden ) limen::renderer::setHidden( item.object, true );
	}
}

// `drawables <part of a name>`: what is drawn of the entities of that name, whether its ambient follows it, the ambient it is drawn with and
// where it took it
namespace {
	static limen::init::Registration DrawablesCommand( []{
		limen::console::registerCommand( "drawables", "What is drawn of the entities whose name has the given part: whether its ambient follows it, where it took it, the ambient it is drawn with (+x -x +y -y +z -z)", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			const limen::stl::string part = arguments.empty() ? limen::stl::string() : arguments.front();
			auto& list = limen::drawable::current();
			std::lock_guard<std::mutex> lock( *list.mutex );
			limen::stl::string out;
			size_t shown = 0;
			for ( const auto& item : list.items ) {
				if ( !item.entity || ( !part.empty() && item.entity->name().find( part ) == limen::stl::string::npos ) ) continue;
				pod::Vector3f cube[6];
				const bool lit = limen::graph::ambientOf( item.value, cube );
				out += FMT_FORMAT( "{} #{}: follows {}, taken {} at {:.2f} {:.2f} {:.2f}, easing {}, drawn at {:.2f} {:.2f} {:.2f}, ambient", item.entity->name(), item.entity->uid(), item.follows, item.ambientValid, item.ambientAt.x, item.ambientAt.y, item.ambientAt.z, item.ambientEasing, item.flat.position.x, item.flat.position.y, item.flat.position.z );
				if ( !lit ) out += " none";
				else for ( const auto& c : cube ) out += FMT_FORMAT( " ({:.2f} {:.2f} {:.2f})", c.x, c.y, c.z );
				out += "\n";
				if ( ++shown >= 64 ) break;
			}
			return out.empty() ? limen::stl::string( "none\n" ) : out;
		});
	});
}
