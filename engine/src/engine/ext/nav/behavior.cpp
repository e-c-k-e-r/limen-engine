#include <array>
#include <uf/engine/description/description.h>
#include "behavior.h"

#include <uf/engine/graph/graph.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/console.h>
#include <uf/utils/debug/draw.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/narrowphase/ray.h>
#include <uf/engine/nav/nav.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>
#include "agent/behavior.h"
#include "../mover/behavior.h"
#if UF_USE_VALVE
#include <uf/ext/valve/nav.h>
#endif

#include <algorithm>
#include <sstream>

UF_BEHAVIOR_REGISTER_CPP(ext::NavBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::NavBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	uf::stl::vector<uf::Object*>& instances() {
		static auto* list = new uf::stl::vector<uf::Object*>;
		return *list;
	}
	ext::NavBehavior::Metadata* first() {
		return instances().empty() ? NULL : &instances().front()->getComponent<ext::NavBehavior::Metadata>();
	}
	pod::Vector3f controllerAt() {
		auto& controller = uf::scene::getCurrentScene().getController();
		return controller.hasComponent<pod::Transform<>>() ? uf::transform::flatten( controller.getComponent<pod::Transform<>>() ).position : pod::Vector3f{};
	}
	// where the map is, the mesh is measured from it
	pod::Vector3f originOf( const ext::NavBehavior::Metadata& metadata ) {
		if ( auto* host = uf::Entity::find( metadata.host ); host && host->hasComponent<pod::Transform<>>() ) return uf::transform::flatten( host->getComponent<pod::Transform<>>() ).position;
		return {};
	}
	void findHost( uf::Object& self, ext::NavBehavior::Metadata& metadata ) {
		if ( uf::Entity::find( metadata.host ) ) return;
		if ( self.hasComponent<pod::Graph>() ) { metadata.host = self.getUid(); return; }
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			for ( auto& node : entity->getComponent<pod::Graph>().nodes ) if ( node.name == "worldspawn" ) { metadata.host = entity->getUid(); return; }
		}
	}
	// the graph keeps the mesh made on import, packed (see uf::nav::pack)
	constexpr const char* GRAPH = "graph";
	uf::stl::string packedOf( const ext::NavBehavior::Metadata& metadata ) {
		auto* host = uf::Entity::find( metadata.host );
		return host && host->hasComponent<pod::Graph>() ? host->getComponent<pod::Graph>().made.nav.mesh : uf::stl::string();
	}
	// places the graph says its world has (what its importer made: its `nav.places`), the first that has the point wins
	struct Places { uf::stl::vector<uf::stl::string> names; uf::stl::vector<pod::Vector4f> rects; uf::stl::vector<int32_t> of; };
	Places placesOf( const ext::NavBehavior::Metadata& metadata ) {
		Places places;
		auto* host = uf::Entity::find( metadata.host );
		if ( !host || !host->hasComponent<pod::Graph>() ) return places;
		for ( const auto& place : host->getComponent<pod::Graph>().made.nav.places ) {
			if ( place.name.empty() ) continue;
			places.names.emplace_back( place.name );
			for ( const auto& rect : place.rects ) { places.rects.push_back( rect ); places.of.push_back( (int32_t) places.names.size() - 1 ); }
		}
		return places;
	}
	bool load( ext::NavBehavior::Metadata& metadata ) {
		metadata.loaded.clear(); metadata.error.clear(); metadata.mesh = uf::nav::Mesh();
		if ( metadata.source.empty() ) return false;
		if ( metadata.source == GRAPH ) {
			const auto bytes = uf::base64::decode( packedOf( metadata ) );
			if ( !uf::nav::unpack( bytes.data(), bytes.size(), metadata.mesh, metadata.error ) ) return false;
			metadata.loaded = GRAPH;
			UF_MSG_INFO( "Nav: the graph's: {} areas, {} links, {} places", metadata.mesh.areas.size(), metadata.mesh.links(), metadata.mesh.places.size() );
			return true;
		}
#if UF_USE_VALVE
		uf::stl::vector<uint8_t> bytes;
		if ( !uf::io::readAsBuffer( bytes, metadata.source ) ) { metadata.error = "the file cannot be read"; return false; }
		if ( !ext::valve::loadNav( bytes, metadata.mesh, metadata.error ) ) return false;
		metadata.loaded = metadata.source;
		UF_MSG_INFO( "Nav: {}: {} areas, {} links, {} places", metadata.loaded, metadata.mesh.areas.size(), metadata.mesh.links(), metadata.mesh.places.size() );
		return true;
#else
		metadata.error = "no reader for the file's format on this platform";
		return false;
#endif
	}
	bool inWorld( const ext::NavBehavior::Metadata& metadata, const pod::Vector3f& from, const pod::Vector3f& to, uf::nav::Path& path ) {
		if ( metadata.mesh.areas.empty() ) return false;
		const pod::Vector3f origin = originOf( metadata );
		uf::nav::Query query; query.radius = metadata.settings.radius;
		path = uf::nav::find( metadata.mesh, from - origin, to - origin, query );
		for ( auto& step : path.steps ) step.at = step.at + origin;
		return !path.steps.empty();
	}
	bool placeNear( const ext::NavBehavior::Metadata& metadata, const pod::Vector3f& from, const uf::stl::string& place, pod::Vector3f& at ) {
		const pod::Vector3f origin = originOf( metadata ), here = from - origin;
		float best = 1.0e30f; bool found = false;
		for ( auto& area : metadata.mesh.areas ) {
			if ( area.place < 0 || metadata.mesh.places[area.place] != place ) continue;
			const pod::Vector3f c = area.centre(); const float d = uf::vector::norm( c - here );
			if ( d < best ) { best = d; at = c + origin; found = true; }
		}
		return found;
	}
	uf::stl::string say( const uf::nav::Path& path ) {
		std::ostringstream out;
		out << ( path.complete ? "complete" : "partial" ) << ": " << path.steps.size() << " steps, " << path.length << " m, " << path.expanded << " areas looked at, from area " << path.from << " to " << path.to << "\n";
		for ( auto& step : path.steps ) out << "  " << ( step.kind == uf::nav::LADDER ? "ladder " : "walk   " ) << step.at.x << " " << step.at.y << " " << step.at.z << " (area " << step.area << ")\n";
		return out.str();
	}
	// what `nav build` asks of physics: standable floors at a place, and whether one point reaches another
	// (a door agents open is passed through: a Mover that lets them)
	bool isDoor( const pod::PhysicsBody* body ) {
		return body && body->object && body->object->hasComponent<ext::MoverBehavior::Metadata>() && body->object->getComponent<ext::MoverBehavior::Metadata>().npcs;
	}
	bool rayHits( const pod::Vector3f& at, const pod::Vector3f& direction, float distance ) {
		const auto hit = uf::physics::rayCast( pod::Ray{ at, direction }, uf::physics::getWorld(), NULL, distance, pod::Collider::CATEGORY_STATIC );
		return hit.hit && hit.contact.penetration < distance && !isDoor( hit.body );
	}
	void floorsAt( const ext::NavBehavior::Metadata& metadata, float x, float z, uf::stl::vector<float>& floors ) {
		auto& body = metadata.build;
		float y = body.top;
		for ( int k = 0; k < 8; ++k ) {
			const auto hit = uf::physics::rayCast( pod::Ray{ { x, y, z }, { 0, -1, 0 } }, uf::physics::getWorld(), NULL, y - body.bottom, pod::Collider::CATEGORY_STATIC );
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
	bool blockedBetween( const ext::NavBehavior::Metadata& metadata, const pod::Vector3f& a, const pod::Vector3f& b ) {
		const float lift = metadata.build.step + 0.1f;
		const pod::Vector3f from = { a.x, a.y + lift, a.z }, to = { b.x, b.y + lift, b.z }, d = to - from;
		const float length = std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z );
		return length > 1.0e-4f && rayHits( from, d * ( 1.0f / length ), length );
	}
	bool worldBox( ext::NavBehavior::Metadata& metadata, pod::Vector3f& lo, pod::Vector3f& hi ) {
		auto* host = uf::Entity::find( metadata.host );
		if ( !host || !host->hasComponent<pod::Graph>() ) return false;
		auto& graph = host->getComponent<pod::Graph>();
		auto& storage = uf::graph::getStorage( graph );
		bool any = false;
		for ( auto& node : graph.nodes ) {
			if ( node.name != "worldspawn" || node.mesh < 0 || node.mesh >= (int32_t) graph.primitives.size() ) continue;
			auto it = storage.primitives.map.find( graph.primitives[node.mesh] );
			if ( it == storage.primitives.map.end() ) continue;
			for ( auto& primitive : it->second ) {
				if ( !any ) { lo = primitive.instance.bounds.min; hi = primitive.instance.bounds.max; any = true; }
				lo = uf::vector::min( lo, primitive.instance.bounds.min ); hi = uf::vector::max( hi, primitive.instance.bounds.max );
			}
		}
		return any;
	}
	void startBuild( ext::NavBehavior::Metadata& metadata, float cell, const pod::Vector3f& lo, const pod::Vector3f& hi ) {
		uf::nav::Builder::Settings settings; settings.cell = cell; settings.step = metadata.build.step;
		const pod::Vector3f origin = originOf( metadata );
		metadata.build.top = hi.y + origin.y; metadata.build.bottom = lo.y + origin.y - 0.5f;
		metadata.builder = std::make_shared<uf::nav::Builder>( lo.x, lo.z, hi.x, hi.z, settings );
		metadata.build.started = uf::time::current;
	}
	void compare( const uf::nav::Mesh& a, const uf::nav::Mesh& b, size_t& on, size_t& of ) {
		on = of = 0;
		for ( auto& area : a.areas ) {
			for ( float u : { 0.25f, 0.75f } ) for ( float v : { 0.25f, 0.75f } ) {
				const float x = area.x0 + ( area.x1 - area.x0 ) * u, z = area.z0 + ( area.z1 - area.z0 ) * v;
				++of; on += 0 <= b.locate( { x, area.height( x, z ), z }, 0.5f, 0.5f );
			}
		}
	}
	void drawMesh( ext::NavBehavior::Metadata& metadata ) {
		const pod::Vector3f origin = originOf( metadata ), at = controllerAt() - origin;
		const float range = metadata.settings.debug.range;
		auto line = [&]( pod::Vector3f a, pod::Vector3f b, const pod::Vector4f& colour ) { uf::debug::drawLine( a + origin, b + origin, colour ); };
		for ( auto& area : metadata.mesh.areas ) {
			const float dx = std::max( std::max( area.x0 - at.x, at.x - area.x1 ), 0.0f ), dz = std::max( std::max( area.z0 - at.z, at.z - area.z1 ), 0.0f );
			if ( dx * dx + dz * dz > range * range ) continue;
			pod::Vector4f colour = { 0.8f, 0.8f, 0.8f, 1.0f };
			if ( 0 <= area.place ) { const uint32_t h = uf::algo::fnv1a<uint32_t>( metadata.mesh.places[area.place] ); colour = { 0.3f + ( h & 0xFF ) / 400.0f, 0.3f + ( ( h >> 8 ) & 0xFF ) / 400.0f, 0.3f + ( ( h >> 16 ) & 0xFF ) / 400.0f, 1.0f }; }
			const float lift = 0.05f;
			const pod::Vector3f c[4] = { { area.x0, area.y[0] + lift, area.z0 }, { area.x1, area.y[1] + lift, area.z0 }, { area.x1, area.y[3] + lift, area.z1 }, { area.x0, area.y[2] + lift, area.z1 } };
			for ( int k = 0; k < 4; ++k ) line( c[k], c[( k + 1 ) % 4], colour );
			for ( auto& link : area.links ) {
				if ( link.kind == uf::nav::LADDER ) { line( link.a, link.exit, { 1.0f, 0.2f, 1.0f, 1.0f } ); continue; }
				line( link.a + pod::Vector3f{ 0, lift, 0 }, link.b + pod::Vector3f{ 0, lift, 0 }, { 0.2f, 0.9f, 0.9f, 1.0f } );
			}
		}
		for ( size_t i = 1; i < metadata.shown.steps.size(); ++i ) uf::debug::drawLine( metadata.shown.steps[i - 1].at + pod::Vector3f{ 0, 0.15f, 0 }, metadata.shown.steps[i].at + pod::Vector3f{ 0, 0.15f, 0 }, { 0.1f, 1.0f, 0.1f, 1.0f } );
		for ( auto& step : metadata.shown.steps ) uf::debug::drawLine( step.at, step.at + pod::Vector3f{ 0, 0.6f, 0 }, { 1.0f, 1.0f, 0.1f, 1.0f } );
	}
	uf::stl::string describe( ext::NavBehavior::Metadata& metadata, const uf::stl::vector<uf::stl::string>& arguments ) {
		auto number = []( const uf::stl::string& text ) { return (float) std::strtod( text.c_str(), NULL ); };
		std::ostringstream out;
		const auto sub = arguments.empty() ? uf::stl::string() : arguments[0];
		if ( metadata.mesh.areas.empty() && sub != "build" && sub != "use" ) return metadata.error.empty() ? "no navigation mesh (`nav build` makes one of the physics world)" : uf::stl::string( "no navigation mesh: " ) + metadata.error;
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
			auto* host = uf::Entity::find( metadata.host );
			if ( !host || !host->hasComponent<pod::Graph>() ) return "no graph to keep it with";
			const auto bytes = uf::nav::pack( metadata.mesh );
			auto& nav = host->getComponent<pod::Graph>().made.nav;
			nav.mesh = uf::base64::encode( bytes.data(), bytes.size() );
			nav.baked = true; // (its export keeps it)
			out << "kept with the graph (its export has it): " << metadata.mesh.areas.size() << " areas, " << metadata.mesh.places.size() << " places, " << bytes.size() << " bytes\n";
			return out.str();
		}
		if ( sub == "compare" ) {
			const bool onGenerated = metadata.loaded == "generated";
			auto& game = onGenerated ? metadata.generated : metadata.mesh; auto& made = onGenerated ? metadata.mesh : metadata.generated;
			if ( game.areas.empty() || made.areas.empty() ) return "both meshes are needed (`nav build`; the map's own is the file's)";
			size_t a, b, c, d; compare( game, made, a, b ); compare( made, game, c, d );
			out << "of the game's mesh (" << game.areas.size() << " areas) " << a << " of " << b << " points (" << 100.0 * a / std::max<size_t>( b, 1 ) << "%) are on the generated one (" << made.areas.size() << " areas); of the generated, " << c << " of " << d << " (" << 100.0 * c / std::max<size_t>( d, 1 ) << "%) are on the game's\n";
			return out.str();
		}
		if ( sub == "draw" ) { metadata.settings.debug.draw = arguments.size() > 1 ? arguments[1] != "off" : !metadata.settings.debug.draw; for ( auto* instance : instances() ) instance->wake(); return metadata.settings.debug.draw ? "draw on" : "draw off"; }
		if ( sub == "here" ) {
			const pod::Vector3f at = controllerAt() - origin;
			const int32_t id = metadata.mesh.locate( at );
			if ( id < 0 ) { pod::Vector3f where; const int32_t near = metadata.mesh.nearest( at, 5.0f, &where ); out << "no area under " << at.x << " " << at.y << " " << at.z << ( 0 <= near ? uf::stl::string( "; the nearest is " ) + std::to_string( metadata.mesh.areas[near].key ) : uf::stl::string( "; none within 5 m" ) ) << "\n"; return out.str(); }
			const auto& area = metadata.mesh.areas[id];
			out << "area " << area.key << " place=" << ( 0 <= area.place ? metadata.mesh.places[area.place] : uf::stl::string( "-" ) ) << " flags=" << area.flags << " links=" << area.links.size() << " size=" << area.x1 - area.x0 << "x" << area.z1 - area.z0 << " height=" << area.height( at.x, at.z ) << "\n";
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
			uf::nav::Path path;
			if ( !inWorld( metadata, { number( arguments[1] ), number( arguments[2] ), number( arguments[3] ) }, { number( arguments[4] ), number( arguments[5] ), number( arguments[6] ) }, path ) ) return "no way: an end is not on the mesh";
			return say( path );
		}
		if ( sub == "goto" && arguments.size() >= 2 ) {
			pod::Vector3f to;
			if ( arguments.size() >= 4 && ( std::isdigit( (unsigned char) arguments[1][0] ) || arguments[1][0] == '-' ) ) to = { number( arguments[1] ), number( arguments[2] ), number( arguments[3] ) };
			else if ( !placeNear( metadata, controllerAt(), arguments[1], to ) ) return uf::stl::string( "no place called " ) + arguments[1];
			if ( !inWorld( metadata, controllerAt(), to, metadata.shown ) ) return "no way: an end is not on the mesh";
			metadata.settings.debug.draw = true;
			for ( auto* instance : instances() ) instance->wake();
			return say( metadata.shown );
		}
		return "nav, nav here, nav places, nav path x y z x y z, nav goto <x y z|place>, nav draw [on|off], nav build [cell], nav use <generated|file>, nav compare, nav bake";
	}
}

void ext::NavBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::NavBehavior::Metadata>();
	uf::description::load( self, metadata );
	instances().push_back( &self );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		uf::console::registerCommand( "nav", "The navigation mesh: `nav` (what it has), `nav here` (the area under the controller), `nav places`, `nav path x y z x y z`, `nav goto <x y z|place>` (a way from the controller, drawn), `nav draw [on|off]`", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
			auto* metadata = first();
			if ( !metadata ) return "no navigation behavior in the scene";
			return describe( *metadata, arguments );
		});
	}
}
void ext::NavBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<ext::NavBehavior::Metadata>();
	findHost( self, metadata );
	auto* host = uf::Entity::find( metadata.host );
	const bool graphed = host && host->hasComponent<pod::Graph>() && !host->getComponent<pod::Graph>().nodes.empty();
	if ( metadata.source.empty() && !metadata.settings.file.empty() ) metadata.source = metadata.settings.file;
	if ( metadata.source.empty() && metadata.error.empty() && metadata.loaded.empty() && graphed ) {
		const auto& nav = host->getComponent<pod::Graph>().made.nav;
		if ( !nav.mesh.empty() ) metadata.source = GRAPH;
		else metadata.source = nav.file;
	}
	if ( metadata.loaded != metadata.source && metadata.error.empty() && !metadata.source.empty() ) load( metadata );
	// a made world has no game nav file, build the mesh from the physics world (`nav.build` is cell size in metres)
	if ( graphed && !metadata.builder && !metadata.autoBuilt && metadata.mesh.areas.empty() && metadata.source.empty() && ++metadata.waited >= 90 ) {
		const float cell = host->getComponent<pod::Graph>().made.nav.build;
		pod::Vector3f lo, hi;
		if ( cell > 0.0f && worldBox( metadata, lo, hi ) ) { metadata.autoBuilt = true; startBuild( metadata, std::max( cell, 0.1f ), lo, hi ); }
		else if ( cell <= 0.0f ) metadata.autoBuilt = true; // it was not asked
	}
	if ( metadata.builder ) {
		const bool done = metadata.builder->advance( [&]( float x, float z, uf::stl::vector<float>& floors ) { floorsAt( metadata, x, z, floors ); }, [&]( const pod::Vector3f& a, const pod::Vector3f& b ) { return blockedBetween( metadata, a, b ); }, 4.0 );
		if ( done ) {
			uf::stl::vector<pod::Vector3f> seeds;
			seeds.push_back( controllerAt() );
			if ( auto* host = uf::Entity::find( metadata.host ); host && host->hasComponent<pod::Graph>() ) {
				for ( const auto& seed : host->getComponent<pod::Graph>().made.nav.seeds ) seeds.push_back( seed );
			}
			for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) if ( entity->hasComponent<ext::NavAgentBehavior::Metadata>() ) seeds.push_back( uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position );
			const pod::Vector3f origin = originOf( metadata );
			for ( auto& seed : seeds ) seed = seed - origin;
			const auto places = placesOf( metadata );
			metadata.builder->finish( metadata.generated, seeds, places.names.empty() ? uf::nav::Builder::Regions() : uf::nav::Builder::Regions( [&]( float x, float z ) -> int32_t {
				for ( size_t i = 0; i < places.rects.size(); ++i ) if ( places.rects[i][0] <= x && x < places.rects[i][2] && places.rects[i][1] <= z && z < places.rects[i][3] ) return places.of[i];
				return -1;
			} ) );
			metadata.generated.places = places.names;
			UF_MSG_INFO( "Nav: generated {} areas, {} links from {} cells in {:.1f} s", metadata.generated.areas.size(), metadata.generated.links(), metadata.builder->cells(), uf::time::current - metadata.build.started );
			metadata.builder.reset();
			if ( metadata.mesh.areas.empty() && metadata.autoBuilt ) { metadata.mesh = metadata.generated; metadata.loaded = "generated"; metadata.shown = {}; } // the world's own
		}
		this->stayAwake( uf::scene::SLEEP_NAV );
		return;
	}
	if ( metadata.settings.debug.draw && !metadata.mesh.areas.empty() ) { drawMesh( metadata ); this->stayAwake( uf::scene::SLEEP_NAV ); return; }
	if ( !metadata.mesh.areas.empty() || !metadata.error.empty() || ( graphed && metadata.source.empty() && metadata.autoBuilt ) ) this->sleepAt( uf::scene::SLEEP_NAV, token ); else this->stayAwake( uf::scene::SLEEP_NAV );
}
static uf::StaticInitialization NavBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::NavBehavior::tick, uf::scene::SLEEP_NAV ); } );
void ext::NavBehavior::render( uf::Object& self ){}
void ext::NavBehavior::destroy( uf::Object& self ){
	auto& list = instances();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
#undef this
const uf::property::Table& ext::NavBehavior::Metadata::properties() {
	using Self = ext::NavBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "nav", {
		UF_PROPERTY( settings.file, "nav.file", "nav mesh file; none = graph's" ).effects( MESH ),
		UF_PROPERTY( settings.radius, "nav.radius", "corner clearance, metres" ).min( 0 ),
		UF_PROPERTY( settings.debug.draw, "nav.debug.draw", "draw the mesh" ),
		UF_PROPERTY( settings.debug.range, "nav.debug.range", "debug draw range, metres" ).min( 0 ),
	} );
	return table;
}
namespace {
	// what a change of one of its properties makes again: its mesh, read again of another file; and a look (it sleeps once it has one)
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::NavBehavior::Metadata>();
		if ( property.changes & ext::NavBehavior::MESH ) {
			metadata.source.clear(); metadata.loaded.clear(); metadata.error.clear();
			metadata.mesh = uf::nav::Mesh(); metadata.shown = {};
		}
		self.wake();
	}
	static uf::StaticInitialization navProperties( []{ uf::property::bind<ext::NavBehavior::Metadata>( ::changed ); } );
}

bool ext::NavBehavior::available() {
	auto* metadata = first();
	return metadata && !metadata->mesh.areas.empty();
}
bool ext::NavBehavior::route( const pod::Vector3f& from, const pod::Vector3f& to, uf::nav::Path& path ) {
	auto* metadata = first();
	return metadata && inWorld( *metadata, from, to, path );
}
uf::stl::string ext::NavBehavior::placeAt( const pod::Vector3f& at ) {
	auto* metadata = first();
	if ( !metadata || metadata->mesh.areas.empty() ) return "";
	const int32_t id = metadata->mesh.locate( at - originOf( *metadata ) );
	return 0 <= id && 0 <= metadata->mesh.areas[id].place ? metadata->mesh.places[metadata->mesh.areas[id].place] : uf::stl::string();
}
bool ext::NavBehavior::furniture( const uf::stl::string& place, const uf::stl::string& kind, pod::Vector3f& at, float& yaw ) {
	auto* metadata = first();
	if ( !metadata ) return false;
	auto* host = uf::Entity::find( metadata->host );
	if ( !host || !host->hasComponent<pod::Graph>() ) return false;
	for ( const auto& house : host->getComponent<pod::Graph>().made.town.houses ) {
		if ( house.name != place ) continue;
		const auto found = house.furniture.find( kind );
		if ( found == house.furniture.end() ) continue;
		at = found->second + originOf( *metadata );
		yaw = house.yaw;
		return true;
	}
	return false;
}
bool ext::NavBehavior::placeTarget( const pod::Vector3f& from, const uf::stl::string& place, pod::Vector3f& at ) {
	auto* metadata = first();
	return metadata && placeNear( *metadata, from, place, at );
}
bool ext::NavBehavior::randomPoint( const uf::stl::string& place, const float random[3], pod::Vector3f& at ) {
	auto* metadata = first();
	if ( !metadata || metadata->mesh.areas.empty() ) return false;
	auto& mesh = metadata->mesh;
	int32_t wanted = -2; // -2: any place
	if ( !place.empty() ) { wanted = -1; for ( size_t p = 0; p < mesh.places.size(); ++p ) if ( mesh.places[p] == place ) wanted = (int32_t) p; if ( wanted < 0 ) return false; }
	float total = 0.0f;
	for ( auto& area : mesh.areas ) if ( !area.links.empty() && ( wanted == -2 || area.place == wanted ) ) total += ( area.x1 - area.x0 ) * ( area.z1 - area.z0 );
	if ( total <= 0.0f ) return false;
	float pick = std::clamp( random[0], 0.0f, 0.99999f ) * total;
	const uf::nav::Area* chosen = NULL;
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
uf::stl::vector<uf::stl::string> ext::NavBehavior::places() {
	auto* metadata = first();
	return metadata ? metadata->mesh.places : uf::stl::vector<uf::stl::string>();
}
bool ext::NavBehavior::floorAt( const pod::Vector3f& at, float above, float below, float& y ) {
	auto* metadata = first();
	if ( !metadata || metadata->mesh.areas.empty() ) return false;
	const pod::Vector3f local = at - originOf( *metadata );
	const int32_t id = metadata->mesh.locate( local, above, below );
	if ( id < 0 ) return false;
	y = metadata->mesh.areas[id].height( local.x, local.z ) + originOf( *metadata ).y;
	return true;
}
