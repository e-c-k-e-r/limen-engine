#include <array>
#include <limen/engine/description/description.h>
#include "behavior.h"

#include <limen/engine/graph/graph.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/console.h>
#include <limen/utils/debug/draw.h>
#include <limen/utils/math/transform.h>
#include <limen/ext/json/json.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/narrowphase/ray.h>
#include <limen/utils/math/physics/narrowphase/sweep.h>
#include <limen/engine/nav/nav.h>
#include <limen/utils/string/base64.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/io/io.h>
#include "agent/behavior.h"
#include "../mover/behavior.h"

#include <algorithm>
#include <mutex>
#include <sstream>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::NavBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::NavBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	std::mutex blocking; // (walkers on their threads: its blocked links)
	limen::stl::vector<limen::Object*>& instances() {
		static auto* list = new limen::stl::vector<limen::Object*>;
		return *list;
	}
	limen::NavBehavior::State* first() {
		return instances().empty() ? NULL : &instances().front()->getComponent<limen::NavBehavior::State>();
	}
	pod::Vector3f controllerAt() {
		auto& controller = limen::scene::current().getController();
		return controller.hasComponent<pod::Transform<>>() ? limen::transform::flatten( controller.getComponent<pod::Transform<>>() ).position : pod::Vector3f{};
	}
	// the map's origin; the mesh is relative to it
	pod::Vector3f originOf( const limen::NavBehavior::State& metadata ) {
		if ( auto* host = limen::Entity::find( metadata.host ); host && host->hasComponent<pod::Transform<>>() ) return limen::transform::flatten( host->getComponent<pod::Transform<>>() ).position;
		return {};
	}
	void findHost( limen::Object& self, limen::NavBehavior::State& metadata ) {
		if ( limen::Entity::find( metadata.host ) ) return;
		metadata.worldRead = false;
		if ( limen::graph::instanceOf( std::as_const( self ) ) ) { metadata.host = self.uid(); return; }
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !limen::graph::instanceOf( std::as_const( *entity ) ) ) continue;
			const auto& model = limen::graph::modelOf( *entity );
			for ( size_t i = 0; i < model.nodes.size(); ++i ) if ( limen::graph::nameOf( model, (int32_t) i ) == "worldspawn" ) { metadata.host = entity->uid(); return; }
		}
	}
	// source name of the root's packed mesh, `nav.mesh` from limen::nav::pack
	constexpr const char* GRAPH = "graph";
	// the root's `nav.places` from its importer; the first containing a point wins
	struct Places { limen::stl::vector<limen::stl::string> names; limen::stl::vector<pod::Vector4f> rects; limen::stl::vector<int32_t> of; };
	Places placesOf( const limen::NavBehavior::State& metadata ) {
		Places places;
		for ( const auto& place : metadata.world.places ) {
			if ( place.name.empty() ) continue;
			places.names.emplace_back( place.name );
			for ( const auto& rect : place.rects ) { places.rects.push_back( rect ); places.of.push_back( (int32_t) places.names.size() - 1 ); }
		}
		return places;
	}
	bool load( limen::NavBehavior::State& metadata ) {
		metadata.loaded.clear(); metadata.error.clear(); metadata.mesh = limen::nav::Mesh();
		if ( metadata.source.empty() ) return false;
		if ( metadata.source == GRAPH ) {
			const auto bytes = limen::base64::decode( metadata.world.mesh );
			if ( !limen::nav::unpack( bytes.data(), bytes.size(), metadata.mesh, metadata.error ) ) return false;
			metadata.loaded = GRAPH;
			LIMEN_MSG_INFO( "Nav: the graph's: {} areas, {} links, {} places", metadata.mesh.areas.size(), metadata.mesh.links(), metadata.mesh.places.size() );
			return true;
		}
		if ( !limen::nav::read( metadata.source, metadata.mesh, metadata.error ) ) return false;
		metadata.loaded = metadata.source;
		LIMEN_MSG_INFO( "Nav: {}: {} areas, {} links, {} places", metadata.loaded, metadata.mesh.areas.size(), metadata.mesh.links(), metadata.mesh.places.size() );
		return true;
	}
	bool blockedBetween( const limen::NavBehavior::State& metadata, const pod::Vector3f& a, const pod::Vector3f& b, bool high = false );
	bool isDoor( const pod::PhysicsBody* body );
	bool passes( const pod::PhysicsBody& body ) { return !isDoor( &body ); }
	bool inWorld( const limen::NavBehavior::State& metadata, const pod::Vector3f& from, const pod::Vector3f& to, limen::nav::Path& path, float radius = 0.0f, const pod::PhysicsBody* body = nullptr ) {
		if ( metadata.mesh.areas.empty() ) return false;
		const pod::Vector3f origin = originOf( metadata );
		limen::nav::Query query; query.radius = radius > 0.0f ? radius : metadata.settings.radius; query.snap = metadata.settings.snap;
		// (an end off the mesh, a node graph's between its nodes: onto the nearest it walks to straight: its body swept there a little over the
		// floor, else rays over a step and at a body's half)
		query.reaches = [&]( const pod::Vector3f& a, const pod::Vector3f& b ) {
			if ( !body || !body->world ) return !blockedBetween( metadata, a + origin, b + origin, true );
			constexpr float LIFT = 0.25f; // (over a curb, under a lintel)
			const auto met = limen::physics::sweep( *body, a + origin - from + pod::Vector3f{ 0, LIFT, 0 }, b - a, *body->world, pod::Collider::CATEGORY_STATIC, 0.01f, &::passes );
			return !met.hit;
		};
		std::lock_guard<std::mutex> lock( ::blocking );
		const double now = limen::time::simulation::current;
		if ( !metadata.blocked.empty() ) query.skips = [&]( uint32_t a, uint32_t b ) { const auto found = metadata.blocked.find( ( (uint64_t) a << 32 ) | b ); return found != metadata.blocked.end() && now < found->second; };
		path = limen::nav::find( metadata.mesh, from - origin, to - origin, query );
		for ( auto& step : path.steps ) step.at = step.at + origin;
		return !path.steps.empty();
	}
	bool placeNear( const limen::NavBehavior::State& metadata, const pod::Vector3f& from, const limen::stl::string& place, pod::Vector3f& at ) {
		const pod::Vector3f origin = originOf( metadata ), here = from - origin;
		float best = 1.0e30f; bool found = false;
		for ( auto& area : metadata.mesh.areas ) {
			if ( area.place < 0 || metadata.mesh.places[area.place] != place ) continue;
			const pod::Vector3f c = area.centre(); const float d = limen::vector::norm( c - here );
			if ( d < best ) { best = d; at = c + origin; found = true; }
		}
		return found;
	}
	limen::stl::string say( const limen::nav::Path& path ) {
		limen::string::Builder out;
		out << ( path.complete ? "complete" : "partial" ) << ": " << path.steps.size() << " steps, " << path.length << " m, " << path.expanded << " areas looked at, from area " << path.from << " to " << path.to << "\n";
		for ( auto& step : path.steps ) out << "  " << ( step.kind == limen::nav::LADDER ? "ladder " : "walk   " ) << step.at.x << " " << step.at.y << " " << step.at.z << " (area " << step.area << ")\n";
		return out.str();
	}
	// `nav build`'s physics queries: standable floors at a place, and whether one point reaches another
	// agent-openable Movers are passed through
	bool isDoor( const pod::PhysicsBody* body ) {
		return body && body->object && body->object->hasComponent<limen::MoverBehavior::State>() && body->object->getComponent<limen::MoverBehavior::State>().npcs;
	}
	// the doors walkers open, found again every 3 s (not every look)
	const limen::stl::vector<limen::Entity*>& doors( double now ) {
		static limen::stl::vector<limen::Entity*> list; static double found = -1.0e9; static void* scene = NULL;
		void* current = &limen::scene::current();
		if ( now - found < 3.0 && scene == current ) return list;
		found = now; scene = current; list.clear();
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !entity->hasComponent<limen::MoverBehavior::State>() || !entity->hasComponent<pod::Transform<>>() ) continue;
			if ( !entity->getComponent<limen::MoverBehavior::State>().npcs ) continue;
			list.emplace_back( entity );
		}
		return list;
	}
	bool rayHits( const pod::Vector3f& at, const pod::Vector3f& direction, float distance ) {
		const auto hit = limen::physics::rayCast( pod::Ray{ at, direction }, limen::physics::getWorld(), NULL, distance, pod::Collider::CATEGORY_STATIC );
		return hit.hit && hit.contact.penetration < distance && !isDoor( hit.body );
	}
	void floorsAt( const limen::NavBehavior::State& metadata, float x, float z, limen::stl::vector<float>& floors ) {
		auto& body = metadata.build;
		float y = body.top;
		for ( int k = 0; k < 8; ++k ) {
			const auto hit = limen::physics::rayCast( pod::Ray{ { x, y, z }, { 0, -1, 0 } }, limen::physics::getWorld(), NULL, y - body.bottom, pod::Collider::CATEGORY_STATIC );
			if ( !hit.hit || hit.contact.penetration >= y - body.bottom ) break;
			const float floor = y - hit.contact.penetration;
			y = floor - 0.05f;
			if ( isDoor( hit.body ) || std::abs( hit.contact.normal.y ) < body.slope ) continue;
			if ( rayHits( { x, floor + 0.02f, z }, { 0, 1, 0 }, body.height ) ) continue; // no room over it
			bool wall = false;
			for ( int d = 0; d < 8 && !wall; ++d ) {
				const float angle = d * 0.78539816f; const pod::Vector3f direction = { std::cos( angle ), 0, std::sin( angle ) };
				for ( float height : { body.step + 0.1f, body.height * 0.5f } ) wall = wall || rayHits( { x, floor + height, z }, direction, body.radius );
			}
			if ( !wall ) floors.push_back( floor );
		}
	}
	// what is between two places on the floor: over a step (a rail's post), and as high as half a body (its bar) where `high`
	bool blockedBetween( const limen::NavBehavior::State& metadata, const pod::Vector3f& a, const pod::Vector3f& b, bool high ) {
		for ( const float lift : { metadata.build.step + 0.1f, metadata.build.height * 0.5f } ) {
			const pod::Vector3f from = { a.x, a.y + lift, a.z }, to = { b.x, b.y + lift, b.z }, d = to - from;
			const float length = std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z );
			if ( length > 1.0e-4f && rayHits( from, d * ( 1.0f / length ), length ) ) return true;
			if ( !high ) break;
		}
		return false;
	}
	bool worldBox( limen::NavBehavior::State& metadata, pod::Vector3f& lo, pod::Vector3f& hi ) {
		auto* host = limen::Entity::find( metadata.host );
		if ( !host || !limen::graph::instanceOf( std::as_const( *host ) ) ) return false;
		const auto& primitives = limen::graph::ofHolder<limen::graph::Resources>( *host ).primitives;
		bool any = false;
		const auto& model = limen::graph::modelOf( *host );
		for ( const auto& node : model.nodes ) {
			if ( limen::graph::nameOf( model, (int32_t) ( &node - model.nodes.data() ) ) != "worldspawn" || node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) continue;
			auto it = primitives.map.find( model.meshes[node.mesh] );
			if ( it == primitives.map.end() ) continue;
			for ( auto& primitive : it->second ) {
				if ( !any ) { lo = primitive.instance.bounds.min; hi = primitive.instance.bounds.max; any = true; }
				lo = limen::vector::min( lo, primitive.instance.bounds.min ); hi = limen::vector::max( hi, primitive.instance.bounds.max );
			}
		}
		return any;
	}
	void startBuild( limen::NavBehavior::State& metadata, float cell, const pod::Vector3f& lo, const pod::Vector3f& hi ) {
		limen::nav::Builder::Settings settings; settings.cell = cell; settings.step = metadata.build.step;
		const pod::Vector3f origin = originOf( metadata );
		metadata.build.top = hi.y + origin.y; metadata.build.bottom = lo.y + origin.y - 0.5f;
		metadata.builder = std::make_shared<limen::nav::Builder>( lo.x, lo.z, hi.x, hi.z, settings );
		metadata.build.started = limen::time::current;
	}
	void compare( const limen::nav::Mesh& a, const limen::nav::Mesh& b, size_t& on, size_t& of ) {
		on = of = 0;
		for ( auto& area : a.areas ) {
			for ( float u : { 0.25f, 0.75f } ) for ( float v : { 0.25f, 0.75f } ) {
				const float x = area.x0 + ( area.x1 - area.x0 ) * u, z = area.z0 + ( area.z1 - area.z0 ) * v;
				++of; on += 0 <= b.locate( { x, area.height( x, z ), z }, 0.5f, 0.5f );
			}
		}
	}
	void drawMesh( limen::NavBehavior::State& metadata ) {
		const pod::Vector3f origin = originOf( metadata ), at = controllerAt() - origin;
		const float range = metadata.settings.debug.range;
		auto line = [&]( pod::Vector3f a, pod::Vector3f b, const pod::Vector4f& colour ) { limen::debug::drawLine( a + origin, b + origin, colour ); };
		for ( auto& area : metadata.mesh.areas ) {
			const float dx = std::max( std::max( area.x0 - at.x, at.x - area.x1 ), 0.0f ), dz = std::max( std::max( area.z0 - at.z, at.z - area.z1 ), 0.0f );
			if ( dx * dx + dz * dz > range * range ) continue;
			pod::Vector4f colour = { 0.8f, 0.8f, 0.8f, 1.0f };
			if ( 0 <= area.place ) { const uint32_t h = limen::algo::fnv1a<uint32_t>( metadata.mesh.places[area.place] ); colour = { 0.3f + ( h & 0xFF ) / 400.0f, 0.3f + ( ( h >> 8 ) & 0xFF ) / 400.0f, 0.3f + ( ( h >> 16 ) & 0xFF ) / 400.0f, 1.0f }; }
			const float lift = 0.05f;
			if ( area.corners.size() >= 3 ) for ( size_t k = 0, n = area.corners.size(); k < n; ++k ) line( area.corners[k] + pod::Vector3f{ 0, lift, 0 }, area.corners[( k + 1 ) % n] + pod::Vector3f{ 0, lift, 0 }, colour );
			else {
				const pod::Vector3f c[4] = { { area.x0, area.y[0] + lift, area.z0 }, { area.x1, area.y[1] + lift, area.z0 }, { area.x1, area.y[3] + lift, area.z1 }, { area.x0, area.y[2] + lift, area.z1 } };
				for ( int k = 0; k < 4; ++k ) line( c[k], c[( k + 1 ) % 4], colour );
			}
			for ( auto& link : area.links ) {
				if ( link.kind == limen::nav::LADDER ) { line( link.a, link.exit, { 1.0f, 0.2f, 1.0f, 1.0f } ); continue; }
				line( link.a + pod::Vector3f{ 0, lift, 0 }, link.b + pod::Vector3f{ 0, lift, 0 }, { 0.2f, 0.9f, 0.9f, 1.0f } );
			}
		}
		for ( size_t i = 1; i < metadata.shown.steps.size(); ++i ) limen::debug::drawLine( metadata.shown.steps[i - 1].at + pod::Vector3f{ 0, 0.15f, 0 }, metadata.shown.steps[i].at + pod::Vector3f{ 0, 0.15f, 0 }, { 0.1f, 1.0f, 0.1f, 1.0f } );
		for ( auto& step : metadata.shown.steps ) limen::debug::drawLine( step.at, step.at + pod::Vector3f{ 0, 0.6f, 0 }, { 1.0f, 1.0f, 0.1f, 1.0f } );
	}
	limen::stl::string describe( limen::NavBehavior::State& metadata, const limen::stl::vector<limen::stl::string>& arguments ) {
		auto number = []( const limen::stl::string& text ) { return (float) std::strtod( text.c_str(), NULL ); };
		limen::string::Builder out;
		const auto sub = arguments.empty() ? limen::stl::string() : arguments[0];
		if ( metadata.mesh.areas.empty() && sub != "build" && sub != "use" ) return metadata.error.empty() ? "no navigation mesh (`nav build` makes one of the physics world)" : limen::stl::string( "no navigation mesh: " ) + metadata.error;
		const pod::Vector3f origin = originOf( metadata );
		if ( sub.empty() ) {
			pod::Vector3f lo, hi; metadata.mesh.bounds( lo, hi );
			out << metadata.loaded << ": " << metadata.mesh.areas.size() << " areas, " << metadata.mesh.links() << " links, " << metadata.mesh.places.size() << " places; from " << lo.x << " " << lo.y << " " << lo.z << " to " << hi.x << " " << hi.y << " " << hi.z << " (the map's own space, at " << origin.x << " " << origin.y << " " << origin.z << ") draw=" << ( metadata.settings.debug.draw ? "on" : "off" ) << "\n";
			return out.str();
		}
		if ( sub == "build" ) {
			pod::Vector3f lo, hi;
			if ( !worldBox( metadata, lo, hi ) ) return "no world: no graph with a worldspawn";
			const float cell = arguments.size() > 1 ? number( arguments[1] ) : 0.5f;
			startBuild( metadata, std::max( cell, 0.1f ), lo, hi );
			for ( auto* instance : instances() ) instance->wake();
			out << "building: " << hi.x - lo.x << " x " << hi.z - lo.z << " m at " << cell << " m, rays from " << metadata.build.top << " to " << metadata.build.bottom << "\n";
			return out.str();
		}
		if ( sub == "use" ) {
			const bool generated = arguments.size() > 1 && arguments[1] == "generated";
			if ( generated && metadata.generated.areas.empty() ) return "nothing generated yet";
			if ( generated != ( metadata.loaded == "generated" ) ) { std::swap( metadata.mesh, metadata.generated ); metadata.loaded = generated ? "generated" : metadata.source; metadata.shown = {}; }
			return metadata.loaded + ": " + std::to_string( metadata.mesh.areas.size() ) + " areas";
		}
		if ( sub == "bake" ) {
			const auto bytes = limen::nav::pack( metadata.mesh );
			metadata.world.mesh = limen::base64::encode( bytes.data(), bytes.size() );
			out << "kept while its graph is loaded: " << metadata.mesh.areas.size() << " areas, " << metadata.mesh.places.size() << " places, " << bytes.size() << " bytes\n";
			return out.str();
		}
		if ( sub == "compare" ) {
			const bool onGenerated = metadata.loaded == "generated";
			auto& game = onGenerated ? metadata.generated : metadata.mesh; auto& built = onGenerated ? metadata.mesh : metadata.generated;
			if ( game.areas.empty() || built.areas.empty() ) return "both meshes are needed (`nav build`; the map's own is the file's)";
			size_t a, b, c, d; compare( game, built, a, b ); compare( built, game, c, d );
			out << "of the game's mesh (" << game.areas.size() << " areas) " << a << " of " << b << " points (" << 100.0 * a / std::max<size_t>( b, 1 ) << "%) are on the generated one (" << built.areas.size() << " areas); of the generated, " << c << " of " << d << " (" << 100.0 * c / std::max<size_t>( d, 1 ) << "%) are on the game's\n";
			return out.str();
		}
		if ( sub == "draw" ) { metadata.settings.debug.draw = arguments.size() > 1 ? arguments[1] != "off" : !metadata.settings.debug.draw; for ( auto* instance : instances() ) instance->wake(); return metadata.settings.debug.draw ? "draw on" : "draw off"; }
		if ( sub == "here" ) {
			const pod::Vector3f at = controllerAt() - origin;
			const int32_t id = metadata.mesh.locate( at );
			if ( id < 0 ) { pod::Vector3f where; const int32_t near = metadata.mesh.nearest( at, 5.0f, &where ); out << "no area under " << at.x << " " << at.y << " " << at.z << ( 0 <= near ? limen::stl::string( "; the nearest is " ) + std::to_string( metadata.mesh.areas[near].key ) : limen::stl::string( "; none within 5 m" ) ) << "\n"; return out.str(); }
			const auto& area = metadata.mesh.areas[id];
			out << "area " << area.key << " place=" << ( 0 <= area.place ? metadata.mesh.places[area.place] : limen::stl::string( "-" ) ) << " flags=" << area.flags << " links=" << area.links.size() << " size=" << area.x1 - area.x0 << "x" << area.z1 - area.z0 << " height=" << area.height( at.x, at.z ) << "\n";
			return out.str();
		}
		if ( sub == "places" ) {
			for ( size_t p = 0; p < metadata.mesh.places.size(); ++p ) {
				size_t n = 0; pod::Vector3f sum = {};
				for ( auto& area : metadata.mesh.areas ) if ( area.place == (int32_t) p ) { ++n; sum = sum + area.centre(); }
				if ( n ) { sum = sum * ( 1.0f / n ); out << metadata.mesh.places[p] << ": " << n << " areas, around " << sum.x + origin.x << " " << sum.y + origin.y << " " << sum.z + origin.z << "\n"; }
			}
			return out.str();
		}
		if ( sub == "path" && arguments.size() >= 7 ) {
			limen::nav::Path path;
			if ( !inWorld( metadata, { number( arguments[1] ), number( arguments[2] ), number( arguments[3] ) }, { number( arguments[4] ), number( arguments[5] ), number( arguments[6] ) }, path ) ) return FMT_FORMAT( "no way: {}", path.from < 0 ? "its start is not on the mesh" : path.to < 0 ? "its end is not on the mesh" : "none between them" );
			return say( path );
		}
		if ( sub == "goto" && arguments.size() >= 2 ) {
			pod::Vector3f to;
			if ( arguments.size() >= 4 && ( std::isdigit( (unsigned char) arguments[1][0] ) || arguments[1][0] == '-' ) ) to = { number( arguments[1] ), number( arguments[2] ), number( arguments[3] ) };
			else if ( !placeNear( metadata, controllerAt(), arguments[1], to ) ) return limen::stl::string( "no place called " ) + arguments[1];
			if ( !inWorld( metadata, controllerAt(), to, metadata.shown ) ) return "no way: an end is not on the mesh";
			metadata.settings.debug.draw = true;
			for ( auto* instance : instances() ) instance->wake();
			return say( metadata.shown );
		}
		return "nav, nav here, nav places, nav path x y z x y z, nav goto <x y z|place>, nav draw [on|off], nav build [cell], nav use <generated|file>, nav compare, nav bake";
	}
}

void limen::NavBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::NavBehavior::State>();
	limen::description::load( self, metadata );
	instances().push_back( &self );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		limen::console::registerCommand( "nav", "The navigation mesh: `nav` (what it has), `nav here` (the area under the controller), `nav places`, `nav path x y z x y z`, `nav goto <x y z|place>` (a way from the controller, drawn), `nav draw [on|off]`", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			auto* metadata = first();
			if ( !metadata ) return "no navigation behavior in the scene";
			return describe( *metadata, arguments );
		});
	}
}
void limen::NavBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<limen::NavBehavior::State>();
	findHost( self, metadata );
	auto* host = limen::Entity::find( metadata.host );
	const bool graphed = host && limen::graph::instanceOf( std::as_const( *host ) ) && !limen::graph::modelOf( *host ).nodes.empty();
	if ( graphed && !metadata.worldRead ) {
		metadata.world = {};
		limen::description::load( limen::graph::layersOf( *host ), limen::nav::World::properties(), &metadata.world );
		metadata.worldRead = true;
	}
	if ( metadata.source.empty() && !metadata.settings.file.empty() ) metadata.source = metadata.settings.file;
	if ( metadata.source.empty() && metadata.error.empty() && metadata.loaded.empty() && graphed ) {
		if ( !metadata.world.mesh.empty() ) metadata.source = GRAPH;
		else metadata.source = metadata.world.file;
	}
	if ( metadata.loaded != metadata.source && metadata.error.empty() && !metadata.source.empty() ) load( metadata );
	// a generated world has no game nav file: build the mesh from the physics world, `nav.build` cell size in metres
	if ( graphed && !metadata.builder && !metadata.autoBuilt && metadata.mesh.areas.empty() && metadata.source.empty() && ++metadata.waited >= 90 ) {
		const float cell = metadata.world.build;
		pod::Vector3f lo, hi;
		if ( cell > 0.0f && worldBox( metadata, lo, hi ) ) { metadata.autoBuilt = true; startBuild( metadata, std::max( cell, 0.1f ), lo, hi ); }
		else if ( cell <= 0.0f ) metadata.autoBuilt = true; // not requested
	}
	if ( metadata.builder ) {
		const bool done = metadata.builder->advance( [&]( float x, float z, limen::stl::vector<float>& floors ) { floorsAt( metadata, x, z, floors ); }, [&]( const pod::Vector3f& a, const pod::Vector3f& b ) { return blockedBetween( metadata, a, b ); }, 4.0 );
		if ( done ) {
			limen::stl::vector<pod::Vector3f> seeds;
			seeds.push_back( controllerAt() );
			for ( const auto& seed : metadata.world.seeds ) seeds.push_back( seed );
			for ( auto* entity : limen::scene::current().getGraph() ) if ( entity->hasComponent<limen::NavAgentBehavior::State>() ) seeds.push_back( limen::transform::flatten( entity->getComponent<pod::Transform<>>() ).position );
			const pod::Vector3f origin = originOf( metadata );
			for ( auto& seed : seeds ) seed = seed - origin;
			const auto places = placesOf( metadata );
			metadata.builder->finish( metadata.generated, seeds, places.names.empty() ? limen::nav::Builder::Regions() : limen::nav::Builder::Regions( [&]( float x, float z ) -> int32_t {
				for ( size_t i = 0; i < places.rects.size(); ++i ) if ( places.rects[i][0] <= x && x < places.rects[i][2] && places.rects[i][1] <= z && z < places.rects[i][3] ) return places.of[i];
				return -1;
			} ) );
			metadata.generated.places = places.names;
			LIMEN_MSG_INFO( "Nav: generated {} areas, {} links from {} cells in {:.1f} s", metadata.generated.areas.size(), metadata.generated.links(), metadata.builder->cells(), limen::time::current - metadata.build.started );
			metadata.builder.reset();
			if ( metadata.mesh.areas.empty() && metadata.autoBuilt ) { metadata.mesh = metadata.generated; metadata.loaded = "generated"; metadata.shown = {}; } // the world's own
		}
		this->stayAwake( limen::scene::SLEEP_NAV );
		return;
	}
	if ( metadata.settings.debug.draw && !metadata.mesh.areas.empty() ) { drawMesh( metadata ); this->stayAwake( limen::scene::SLEEP_NAV ); return; }
	if ( !metadata.mesh.areas.empty() || !metadata.error.empty() || ( graphed && metadata.source.empty() && metadata.autoBuilt ) ) this->sleepAt( limen::scene::SLEEP_NAV, token ); else this->stayAwake( limen::scene::SLEEP_NAV );
}
static limen::init::Registration NavBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::NavBehavior::tick, limen::scene::SLEEP_NAV ); } );
void limen::NavBehavior::render( limen::Object& self ){}
void limen::NavBehavior::destroy( limen::Object& self ){
	auto& list = instances();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
#undef this
const limen::property::Table& limen::NavBehavior::State::properties() {
	using Self = limen::NavBehavior::State;
	static const auto table = limen::property::table<Self>( "nav", {
		LIMEN_PROPERTY( settings.file, "nav.file", "nav mesh file; none = graph's" ).effects( MESH ).file(),
		LIMEN_PROPERTY( settings.radius, "nav.radius", "corner clearance, metres" ).min( 0 ),
		LIMEN_PROPERTY( settings.snap, "nav.snap", "metres an end of a way may be off the mesh, met at its nearest area" ).min( 0 ),
		LIMEN_PROPERTY( settings.debug.draw, "nav.debug.draw", "draw the mesh" ),
		LIMEN_PROPERTY( settings.debug.range, "nav.debug.range", "debug draw range, metres" ).min( 0 ),
	} );
	return table;
}
namespace {
	// a property change rereads its mesh, and wakes it: it sleeps once it has one
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::NavBehavior::State>();
		if ( property.changes & limen::NavBehavior::MESH ) {
			metadata.source.clear(); metadata.loaded.clear(); metadata.error.clear();
			metadata.mesh = limen::nav::Mesh(); metadata.shown = {};
		}
		self.wake();
	}
	static limen::init::Registration navProperties( []{ limen::property::bind<limen::NavBehavior::State>( ::changed ); } );
}

bool limen::NavBehavior::available() {
	auto* metadata = first();
	return metadata && !metadata->mesh.areas.empty();
}
bool limen::NavBehavior::route( const pod::Vector3f& from, const pod::Vector3f& to, limen::nav::Path& path, float radius, const pod::PhysicsBody* body ) {
	auto* metadata = first();
	return metadata && inWorld( *metadata, from, to, path, radius, body );
}
bool limen::NavBehavior::walks( const pod::PhysicsBody& body, const pod::Vector3f& from, const pod::Vector3f& to, float step ) {
	if ( !body.world ) return false;
	constexpr float LIFT = 0.25f; // (over a curb, under a lintel: as a way's ends are reached)
	const uint32_t world = (uint32_t) pod::Collider::CATEGORY_STATIC | (uint32_t) pod::Collider::CATEGORY_CLIP;
	if ( limen::physics::sweep( body, pod::Vector3f{ 0, LIFT, 0 }, to - from, *body.world, world & (uint32_t) body.collider.mask, 0.01f, &::passes ).hit ) return false;
	// (its floor every half metre: no drop, no gap, no climb on the way)
	const float length = std::sqrt( ( to.x - from.x ) * ( to.x - from.x ) + ( to.z - from.z ) * ( to.z - from.z ) );
	const int32_t samples = std::max<int32_t>( 1, (int32_t) std::ceil( length / 0.5f ) );
	for ( int32_t i = 1; i <= samples; ++i ) {
		const pod::Vector3f at = from + ( to - from ) * ( (float) i / samples );
		pod::Ray ray; ray.origin = at + pod::Vector3f{ 0, step + 0.1f, 0 }; ray.direction = { 0, -1, 0 };
		const auto hit = limen::physics::rayCast( ray, *body.world, &body, 2.0f * step + 0.2f, world );
		if ( !hit.hit || std::fabs( ray.origin.y - hit.contact.penetration - at.y ) > step ) return false;
	}
	return true;
}
void limen::NavBehavior::block( int32_t from, int32_t to, float seconds ) {
	auto* metadata = first();
	if ( !metadata || from < 0 || to < 0 || from == to ) return;
	std::lock_guard<std::mutex> lock( ::blocking );
	const double now = limen::time::simulation::current;
	std::erase_if( metadata->blocked, [&]( const auto& link ) { return link.second <= now; } );
	metadata->blocked[( (uint64_t) from << 32 ) | (uint32_t) to] = now + seconds;
}
limen::stl::string limen::NavBehavior::placeAt( const pod::Vector3f& at ) {
	auto* metadata = first();
	if ( !metadata || metadata->mesh.areas.empty() ) return "";
	const int32_t id = metadata->mesh.locate( at - originOf( *metadata ) );
	return 0 <= id && 0 <= metadata->mesh.areas[id].place ? metadata->mesh.places[metadata->mesh.areas[id].place] : limen::stl::string();
}
bool limen::NavBehavior::furniture( const limen::stl::string& place, const limen::stl::string& kind, pod::Vector3f& at, float& yaw ) {
	auto* metadata = first();
	if ( !metadata ) return false;
	for ( const auto& house : metadata->world.houses ) {
		if ( house.name != place ) continue;
		const auto found = house.furniture.find( kind );
		if ( found == house.furniture.end() ) continue;
		at = found->second + originOf( *metadata );
		yaw = house.yaw;
		return true;
	}
	return false;
}
bool limen::NavBehavior::placeTarget( const pod::Vector3f& from, const limen::stl::string& place, pod::Vector3f& at ) {
	auto* metadata = first();
	return metadata && placeNear( *metadata, from, place, at );
}
bool limen::NavBehavior::randomPoint( const limen::stl::string& place, const float random[3], pod::Vector3f& at ) {
	auto* metadata = first();
	if ( !metadata || metadata->mesh.areas.empty() ) return false;
	auto& mesh = metadata->mesh;
	int32_t wanted = -2; // -2: any place
	if ( !place.empty() ) { wanted = -1; for ( size_t p = 0; p < mesh.places.size(); ++p ) if ( mesh.places[p] == place ) wanted = (int32_t) p; if ( wanted < 0 ) return false; }
	float total = 0.0f;
	for ( auto& area : mesh.areas ) if ( !area.links.empty() && ( wanted == -2 || area.place == wanted ) ) total += ( area.x1 - area.x0 ) * ( area.z1 - area.z0 );
	if ( total <= 0.0f ) return false;
	float pick = std::clamp( random[0], 0.0f, 0.99999f ) * total;
	const limen::nav::Area* chosen = NULL;
	for ( auto& area : mesh.areas ) {
		if ( area.links.empty() || !( wanted == -2 || area.place == wanted ) ) continue;
		chosen = &area;
		const float size = ( area.x1 - area.x0 ) * ( area.z1 - area.z0 );
		if ( pick < size ) break;
		pick -= size;
	}
	if ( !chosen ) return false;
	const float margin = std::min( 0.4f, 0.5f * std::min( chosen->x1 - chosen->x0, chosen->z1 - chosen->z0 ) );
	const float x = chosen->x0 + margin + std::clamp( random[1], 0.0f, 1.0f ) * ( chosen->x1 - chosen->x0 - 2.0f * margin );
	const float z = chosen->z0 + margin + std::clamp( random[2], 0.0f, 1.0f ) * ( chosen->z1 - chosen->z0 - 2.0f * margin );
	at = pod::Vector3f{ x, chosen->height( x, z ), z } + originOf( *metadata );
	return true;
}
limen::stl::vector<limen::stl::string> limen::NavBehavior::places() {
	auto* metadata = first();
	return metadata ? metadata->mesh.places : limen::stl::vector<limen::stl::string>();
}
bool limen::NavBehavior::floorAt( const pod::Vector3f& at, float above, float below, float& y ) {
	auto* metadata = first();
	if ( !metadata || metadata->mesh.areas.empty() ) return false;
	const pod::Vector3f local = at - originOf( *metadata );
	const int32_t id = metadata->mesh.locate( local, above, below );
	if ( id < 0 ) return false;
	y = metadata->mesh.areas[id].height( local.x, local.z ) + originOf( *metadata ).y;
	return true;
}

void limen::nav::openDoors( limen::Entity& opener, const pod::Vector3f& at, float range, float cooldown, limen::stl::unordered_map<size_t, double>& opened ) {
	if ( range <= 0.0f || limen::scene::scenes.empty() ) return;
	const double now = limen::physics::time::current;
	for ( auto* door : ::doors( now ) ) {
		const pod::Vector3f d = limen::transform::flatten( door->getComponent<pod::Transform<>>() ).position - at;
		if ( d.x * d.x + d.z * d.z > range * range || std::abs( d.y ) > 3.0f ) continue;
		auto& when = opened[door->uid()];
		if ( when > 0.0 && now - when < cooldown ) continue;
		when = now;
		limen::io::Message message;
		message.input = "Open";
		message.caller = message.activator = opener.uid();
		limen::io::input( *door, message );
	}
}
