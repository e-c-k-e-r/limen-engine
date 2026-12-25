#include <limen/engine/procgen/sky.h>
#include <limen/utils/init/init.h>
#include <limen/engine/procgen/town_graph.h>
#include <limen/engine/nav/nav.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/algorithms.h>

#include <algorithm>
#include <cmath>
#include <limen/utils/memory/map.h>
#include <limen/engine/light/behavior.h>

namespace {
	typedef limen::Meshlet_T<limen::graph::mesh::Skinned, uint32_t> Meshlet;
	typedef pod::Vector3f V;

	enum Paint { GRASS, ROAD, WALL, ROOF, DOOR, WINDOW, TRUNK, LEAVES, PATH, FLOOR, BED, SHOPWALL, SHOPROOF, STONE, WATER, PAINTS };
	struct Colour { const char* name; pod::Vector3f color; };
	const Colour PAINT[PAINTS] = {
		{ "town/grass", { 0.30f, 0.55f, 0.20f } }, { "town/road", { 0.25f, 0.25f, 0.27f } }, { "town/wall", { 0.92f, 0.88f, 0.78f } }, { "town/roof", { 0.62f, 0.18f, 0.14f } }, { "town/door", { 0.33f, 0.20f, 0.10f } },
		{ "town/window", { 0.45f, 0.65f, 0.85f } }, { "town/trunk", { 0.30f, 0.20f, 0.10f } }, { "town/leaves", { 0.14f, 0.42f, 0.16f } }, { "town/path", { 0.62f, 0.56f, 0.44f } }, { "town/floor", { 0.55f, 0.38f, 0.22f } }, { "town/bed", { 0.25f, 0.35f, 0.62f } }, { "town/shopwall", { 0.80f, 0.86f, 0.90f } }, { "town/shoproof", { 0.18f, 0.30f, 0.55f } }, { "town/stone", { 0.50f, 0.50f, 0.52f } }, { "town/water", { 0.20f, 0.45f, 0.70f } },
	};

	// the shapes, by what they are painted and the chunk that they are in (a slice of the world each)
	struct Shapes {
		limen::stl::map<std::pair<int32_t, int32_t>, Meshlet> parts; // chunk, paint
		int32_t chunk = 0;
		Meshlet& part( int32_t paint ) { return parts[{ chunk, paint }]; }
		void triangle( int32_t paint, const V& a, const V& b, const V& c ) {
			const V cut = limen::vector::cross( b - a, c - a );
			const float length = std::sqrt( limen::vector::dot( cut, cut ) );
			if ( length < 1.0e-9f ) return;
			const V n = cut / length;
			// planar coordinates of the plane it faces most
			const V m = limen::vector::abs( n );
			auto& mesh = part( paint );
			const uint32_t first = (uint32_t) mesh.vertices.size();
			for ( const V& p : { a, b, c } ) {
				limen::graph::mesh::Skinned vertex;
				vertex.position = p; vertex.normal = n;
				vertex.uv = m.y >= m.x && m.y >= m.z ? pod::Vector2f{ p.x, p.z } : ( m.z >= m.x ? pod::Vector2f{ p.x, p.y } : pod::Vector2f{ p.z, p.y } );
				vertex.uv = vertex.uv * 0.25f;
				vertex.st = {};
				mesh.vertices.emplace_back( vertex );
			}
			mesh.indices.emplace_back( first ); mesh.indices.emplace_back( first + 1 ); mesh.indices.emplace_back( first + 2 );
		}
		void quad( int32_t paint, const V& a, const V& b, const V& c, const V& d ) { triangle( paint, a, b, c ); triangle( paint, a, c, d ); }
		void box( int32_t paint, const V& lo, const V& hi, bool bottom = false ) {
			quad( paint, { lo.x, hi.y, hi.z }, { hi.x, hi.y, hi.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z } ); // up
			quad( paint, { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z } ); // +z
			quad( paint, { hi.x, lo.y, lo.z }, { lo.x, lo.y, lo.z }, { lo.x, hi.y, lo.z }, { hi.x, hi.y, lo.z } ); // -z
			quad( paint, { hi.x, lo.y, hi.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, hi.y, hi.z } ); // +x
			quad( paint, { lo.x, lo.y, lo.z }, { lo.x, lo.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, hi.y, lo.z } ); // -x
			if ( bottom ) quad( paint, { lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, lo.y, hi.z }, { lo.x, lo.y, hi.z } );
		}
		// a pyramid on a rectangle at `y`, to a point at `top`
		void pyramid( int32_t paint, float x0, float z0, float x1, float z1, float y, const V& top ) {
			triangle( paint, { x0, y, z1 }, { x1, y, z1 }, top );
			triangle( paint, { x1, y, z0 }, { x0, y, z0 }, top );
			triangle( paint, { x1, y, z1 }, { x1, y, z0 }, top );
			triangle( paint, { x0, y, z0 }, { x0, y, z1 }, top );
		}
		void flat( int32_t paint, float x0, float z0, float x1, float z1, float y ) { quad( paint, { x0, y, z1 }, { x1, y, z1 }, { x1, y, z0 }, { x0, y, z0 } ); }
	};

	// ground height at the plot corners (a plot's own is bilinear), flat means the same at all four
	struct Terrain {
		float x0 = 0.0f, z0 = 0.0f, cell = 8.0f; int32_t w = 0, d = 0;
		limen::stl::vector<float> corner; // w + 1 by d + 1
		float& at( int32_t i, int32_t j ) { return corner[size_t( j ) * ( w + 1 ) + i]; }
		float height( float x, float z ) const {
			if ( corner.empty() ) return 0.0f;
			const float u = std::clamp( ( x - x0 ) / cell, 0.0f, float( w ) ), v = std::clamp( ( z - z0 ) / cell, 0.0f, float( d ) );
			const int32_t i = std::min( int32_t( u ), w - 1 ), j = std::min( int32_t( v ), d - 1 );
			const float fu = u - i, fv = v - j;
			auto c = [&]( int32_t a, int32_t b ) { return corner[size_t( b ) * ( w + 1 ) + a]; };
			return ( c( i, j ) * ( 1 - fu ) + c( i + 1, j ) * fu ) * ( 1 - fv ) + ( c( i, j + 1 ) * ( 1 - fu ) + c( i + 1, j + 1 ) * fu ) * fv;
		}
	};
	struct Place {
		V centre; uint8_t rotation = 0;
		V operator()( float x, float y, float z ) const {
			for ( uint8_t k = 0; k < rotation; ++k ) { const float t = x; x = -z; z = t; }
			return { centre.x + x, centre.y + y, centre.z + z };
		}
	};
	// shapes in a plot's own coordinates, so a turned plot is described like an unturned one
	struct Local {
		Shapes& shapes; Place place; const Terrain* terrain = NULL;
		void quad( int32_t paint, const V& a, const V& b, const V& c, const V& d ) { shapes.quad( paint, place( a.x, a.y, a.z ), place( b.x, b.y, b.z ), place( c.x, c.y, c.z ), place( d.x, d.y, d.z ) ); }
		void triangle( int32_t paint, const V& a, const V& b, const V& c ) { shapes.triangle( paint, place( a.x, a.y, a.z ), place( b.x, b.y, b.z ), place( c.x, c.y, c.z ) ); }
		void box( int32_t paint, const V& lo, const V& hi ) {
			quad( paint, { lo.x, hi.y, hi.z }, { hi.x, hi.y, hi.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z } );
			quad( paint, { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z } );
			quad( paint, { hi.x, lo.y, lo.z }, { lo.x, lo.y, lo.z }, { lo.x, hi.y, lo.z }, { hi.x, hi.y, lo.z } );
			quad( paint, { hi.x, lo.y, hi.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, hi.y, hi.z } );
			quad( paint, { lo.x, lo.y, lo.z }, { lo.x, lo.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, hi.y, lo.z } );
		}
		void pyramid( int32_t paint, float x0, float z0, float x1, float z1, float y, const V& top ) {
			triangle( paint, { x0, y, z1 }, { x1, y, z1 }, top ); triangle( paint, { x1, y, z0 }, { x0, y, z0 }, top );
			triangle( paint, { x1, y, z1 }, { x1, y, z0 }, top ); triangle( paint, { x0, y, z0 }, { x0, y, z1 }, top );
		}
		void flat( int32_t paint, float x0, float z0, float x1, float z1, float y ) { quad( paint, { x0, y, z1 }, { x1, y, z1 }, { x1, y, z0 }, { x0, y, z0 } ); }
		// ground surface cut into pieces of 2 m or less at the ground height of their corners
		void ground( int32_t paint, float x0, float z0, float x1, float z1, float lift ) {
			const int32_t nx = std::max<int32_t>( 1, std::ceil( ( x1 - x0 ) / 2.0f - 1.0e-4f ) ), nz = std::max<int32_t>( 1, std::ceil( ( z1 - z0 ) / 2.0f - 1.0e-4f ) );
			auto at = [&]( float x, float z ) { const V w = place( x, 0.0f, z ); return V{ w.x, ( terrain ? terrain->height( w.x, w.z ) : 0.0f ) + lift, w.z }; };
			for ( int32_t i = 0; i < nx; ++i ) for ( int32_t j = 0; j < nz; ++j ) {
				const float xa = x0 + ( x1 - x0 ) * i / nx, xb = x0 + ( x1 - x0 ) * ( i + 1 ) / nx, za = z0 + ( z1 - z0 ) * j / nz, zb = z0 + ( z1 - z0 ) * ( j + 1 ) / nz;
				shapes.quad( paint, at( xa, zb ), at( xb, zb ), at( xb, za ), at( xa, za ) );
			}
		}
	};

	uint32_t hashOf( int32_t x, int32_t z, uint64_t seed ) {
		uint64_t h = seed * 0x9E3779B97F4A7C15ull ^ ( uint64_t( uint32_t( x ) ) << 32 | uint32_t( z ) );
		h = ( h ^ ( h >> 30 ) ) * 0xBF58476D1CE4E5B9ull; h = ( h ^ ( h >> 27 ) ) * 0x94D049BB133111EBull;
		return uint32_t( h ^ ( h >> 31 ) );
	}
	float unit( uint32_t h ) { return float( h & 0xFFFFFF ) / float( 0x1000000 ); }

	// the road about a plot's middle: which of its four sides it goes to (+x, -x, +z, -z)
	void road( Local& at, float cell, bool px, bool nx, bool pz, bool nz ) {
		const float h = cell * 0.5f, w = cell * 0.25f, y = 0.03f; // a road that is half as wide as a plot is
		at.ground( ROAD, -w, -w, w, w, y );
		if ( px ) at.ground( ROAD, w, -w, h, w, y );
		if ( nx ) at.ground( ROAD, -h, -w, -w, w, y );
		if ( pz ) at.ground( ROAD, -w, w, w, h, y );
		if ( nz ) at.ground( ROAD, -w, -h, w, -w, y );
	}
	// house shell facing +z: 0.25 m walls, doorway in front, ceiling and floor
	constexpr float DOORWAY = 0.6f, DOOR_HEIGHT = 2.1f, WALL_HEIGHT = 3.0f;
	struct Spec { float width, depth; int wall, roof; };
	const Spec HOUSE = { 0.55f, 0.5f, WALL, ROOF }, SHOP = { 0.8f, 0.7f, SHOPWALL, SHOPROOF };
	void house( Local& at, float cell, const Spec& spec ) {
		const float f = cell * 0.5f, hw = f * spec.width, hd = f * spec.depth, wall = WALL_HEIGHT, roof = 2.2f, t = 0.25f;
		at.box( spec.wall, { -hw, 0.0f, -hd }, { hw, wall, -hd + t } ); // back
		at.box( spec.wall, { -hw, 0.0f, -hd + t }, { -hw + t, wall, hd } ); // left
		at.box( spec.wall, { hw - t, 0.0f, -hd + t }, { hw, wall, hd } ); // right
		at.box( spec.wall, { -hw + t, 0.0f, hd - t }, { -DOORWAY, wall, hd } ); // front, either side of the doorway
		at.box( spec.wall, { DOORWAY, 0.0f, hd - t }, { hw - t, wall, hd } );
		at.box( spec.wall, { -DOORWAY, DOOR_HEIGHT, hd - t }, { DOORWAY, wall, hd } ); // and over it
		at.box( spec.wall, { -hw + t, wall - 0.2f, -hd + t }, { hw - t, wall, hd - t } );
		at.quad( spec.wall, { -hw + t, wall - 0.2f, -hd + t }, { hw - t, wall - 0.2f, -hd + t }, { hw - t, wall - 0.2f, hd - t }, { -hw + t, wall - 0.2f, hd - t } );
		at.flat( FLOOR, -hw + t, -hd + t, hw - t, hd - t, 0.03f );
		// a bed in the back corner and a table by the wall, so the way through goes round
		at.box( BED, { -hw + t + 0.1f, 0.03f, -hd + t + 0.1f }, { -hw + t + 1.1f, 0.5f, -hd + t + 2.1f } );
		at.box( FLOOR, { hw - t - 1.2f, 0.03f, -hd + t + 0.1f }, { hw - t - 0.2f, 0.75f, -hd + t + 0.9f } );
		at.box( FLOOR, { hw - t - 0.9f, 0.03f, -hd + t + 1.2f }, { hw - t - 0.5f, 0.45f, -hd + t + 1.6f } ); // and a chair at it
		at.pyramid( spec.roof, -hw - 0.4f, -hd - 0.4f, hw + 0.4f, hd + 0.4f, wall, { 0.0f, wall + roof, 0.0f } );
		for ( float x : { -hw * 0.65f, hw * 0.65f } ) at.quad( WINDOW, { x - 0.4f, 1.1f, hd + 0.02f }, { x + 0.4f, 1.1f, hd + 0.02f }, { x + 0.4f, 2.0f, hd + 0.02f }, { x - 0.4f, 2.0f, hd + 0.02f } );
		at.ground( PATH, -0.8f, hd, 0.8f, f, 0.03f ); // from the door to the road
	}
	// middle of the town: paving about a fountain, at the crossing of the roads
	void plaza( Local& at, float cell ) {
		const float h = cell * 0.5f - 0.5f;
		road( at, cell, true, true, true, true );
		at.ground( PATH, -h, -h, h, h, 0.04f );
		at.box( STONE, { -1.6f, 0.04f, -1.6f }, { 1.6f, 0.6f, 1.6f } );
		at.flat( WATER, -1.4f, -1.4f, 1.4f, 1.4f, 0.55f );
		at.box( STONE, { -0.25f, 0.55f, -0.25f }, { 0.25f, 1.8f, 0.25f } );
	}
	void tree( Local& at, float x, float z, float size ) {
		at.box( TRUNK, { x - 0.25f * size, 0.0f, z - 0.25f * size }, { x + 0.25f * size, 2.2f * size, z + 0.25f * size } );
		at.pyramid( LEAVES, x - 1.5f * size, z - 1.5f * size, x + 1.5f * size, z + 1.5f * size, 1.8f * size, { x, 5.6f * size, z } );
	}
}

void limen::procgen::makeTown( limen::graph::ImportContext& import, const Town& town, float cell, float relief ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	// names under its key or file, so a second town does not take the first's
	const limen::stl::string scope = ( !import.model->key.empty() ? import.model->key : import.model->uri ) + "/";
	const size_t first = model.materials.size();
	for ( const auto& paint : PAINT ) {
		pod::Material material;
		material.colorBase = { paint.color.x, paint.color.y, paint.color.z, 1.0f };
		material.factorRoughness = 0.9f;
		resources.materials[model.materials.emplace_back( scope + paint.name )] = material;
	}

	Shapes shapes;
	constexpr int32_t CHUNK = 4; // plots to a side of a slice of the world
	const int32_t chunks = ( town.width + CHUNK - 1 ) / CHUNK;
	const float x0 = -0.5f * cell * town.width, z0 = -0.5f * cell * town.depth;
	// smooth hills of up to `relief` metres (two noise scales from the seed), building plots flat at a quarter metre step
	// a plot sharing a corner with an earlier building takes its height, so no two buildings share a slope
	Terrain terrain; terrain.x0 = x0; terrain.z0 = z0; terrain.cell = cell; terrain.w = town.width; terrain.d = town.depth;
	if ( relief > 0.0f ) {
		terrain.corner.assign( size_t( town.width + 1 ) * ( town.depth + 1 ), 0.0f );
		auto lattice = [&]( int32_t i, int32_t j ) { return unit( hashOf( i, j, town.seed ^ 0xA5A5ull ) ); };
		auto noise = [&]( float x, float z, float scale ) {
			const float u = x / scale, v = z / scale; const int32_t i = (int32_t) std::floor( u ), j = (int32_t) std::floor( v );
			float fu = u - i, fv = v - j; fu = fu * fu * ( 3 - 2 * fu ); fv = fv * fv * ( 3 - 2 * fv );
			return ( lattice( i, j ) * ( 1 - fu ) + lattice( i + 1, j ) * fu ) * ( 1 - fv ) + ( lattice( i, j + 1 ) * ( 1 - fu ) + lattice( i + 1, j + 1 ) * fu ) * fv;
		};
		for ( int32_t j = 0; j <= town.depth; ++j ) for ( int32_t i = 0; i <= town.width; ++i ) {
			const float x = x0 + i * cell, z = z0 + j * cell;
			terrain.at( i, j ) = relief * ( ( noise( x, z, 40.0f ) - 0.5f ) * 1.4f + ( noise( x, z, 14.0f ) - 0.5f ) * 0.6f );
		}
		limen::stl::vector<uint8_t> pinned( terrain.corner.size(), 0 );
		auto pad = [&]( int32_t x, int32_t z ) {
			const int32_t ci[4] = { x, x + 1, x, x + 1 }, cj[4] = { z, z, z + 1, z + 1 };
			float height = 0.0f; bool found = false;
			for ( int k = 0; k < 4 && !found; ++k ) if ( pinned[size_t( cj[k] ) * ( town.width + 1 ) + ci[k]] ) { height = terrain.at( ci[k], cj[k] ); found = true; }
			if ( !found ) { for ( int k = 0; k < 4; ++k ) height += terrain.at( ci[k], cj[k] ) * 0.25f; height = std::round( height * 4.0f ) / 4.0f; }
			for ( int k = 0; k < 4; ++k ) { terrain.at( ci[k], cj[k] ) = height; pinned[size_t( cj[k] ) * ( town.width + 1 ) + ci[k]] = 1; }
		};
		pad( town.width / 2, town.depth / 2 );
		for ( int32_t z = 0; z < town.depth; ++z ) for ( int32_t x = 0; x < town.width; ++x ) if ( town.at( x, z ).kind == "house" || town.at( x, z ).kind == "shop" ) pad( x, z );
	}
	auto base = [&]( int32_t x, int32_t z ) { return terrain.corner.empty() ? 0.0f : terrain.at( x, z ); };

	size_t houses = 0;
	struct Door { V hinge; uint8_t rotation; };
	limen::stl::vector<Door> doors;
	limen::stl::vector<V> lights;
	limen::nav::World world; // (its nav keys: houses, places, build)
	auto& places = world.houses;
	for ( int32_t z = 0; z < town.depth; ++z ) for ( int32_t x = 0; x < town.width; ++x ) {
		const auto& plot = town.at( x, z );
		shapes.chunk = ( z / CHUNK ) * chunks + x / CHUNK;
		const bool building = plot.kind == "house" || plot.kind == "shop" || plot.kind == "road_plaza";
		Place place; place.centre = { x0 + ( x + 0.5f ) * cell, building ? base( x, z ) : 0.0f, z0 + ( z + 0.5f ) * cell }; place.rotation = plot.rotation;
		Local at{ shapes, place, &terrain };
		const float h = cell * 0.5f;
		Place ground; ground.centre = place.centre; ground.centre.y = 0.0f;
		Local flat{ shapes, ground, &terrain };
		flat.ground( GRASS, -h, -h, h, h, 0.0f );
		const uint32_t hash = hashOf( x, z, town.seed );
		if ( plot.kind == "road" || plot.kind == "road_front" ) road( at, cell, true, true, false, false );
		else if ( plot.kind == "road_corner" ) road( at, cell, true, false, true, false );
		else if ( plot.kind == "road_t" ) road( at, cell, true, true, true, false );
		else if ( plot.kind == "road_cross" ) road( at, cell, true, true, true, true );
		else if ( plot.kind == "road_end" ) road( at, cell, true, false, false, false );
		else if ( plot.kind == "road_plaza" ) plaza( at, cell );
		else if ( plot.kind == "house" || plot.kind == "shop" ) {
			const bool shop = plot.kind == "shop";
			const Spec& spec = shop ? SHOP : HOUSE;
			house( at, cell, spec );
			const float hd = cell * 0.5f * spec.depth;
			lights.push_back( place( 0.0f, WALL_HEIGHT - 0.5f, 0.0f ) );
			doors.push_back( { place( -DOORWAY, 0.03f, hd - 0.125f ), plot.rotation } );
			if ( !shop ) {
				auto& entry = places.emplace_back();
				++houses;
				// where it lies and sits for those living in it: middle of the bed, floor at the chair (poses carry furniture height), facing the back wall
				const float hw2 = cell * 0.5f * spec.width, hd2 = cell * 0.5f * spec.depth, t2 = 0.25f;
				const V back = place( 0.0f, 0.0f, -1.0f ), mid = place( 0.0f, 0.0f, 0.0f );
				entry.name = FMT_FORMAT( "House {}", houses );
				entry.yaw = std::atan2( back.x - mid.x, back.z - mid.z );
				entry.furniture["bed"] = place( -hw2 + t2 + 0.6f, 0.03f, -hd2 + t2 + 1.1f );
				entry.furniture["chair"] = place( hw2 - t2 - 0.7f, 0.03f, -hd2 + t2 + 1.4f );
			}
		} else if ( plot.kind == "tree" ) {
			const float tx = ( unit( hash ) - 0.5f ) * cell * 0.4f, tz = ( unit( hash >> 8 ) - 0.5f ) * cell * 0.4f;
			Place stood = place; stood.centre.y = terrain.height( place.centre.x + tx, place.centre.z + tz ); // on the ground where it is
			Local on{ shapes, stood, &terrain };
			tree( on, tx, tz, 0.8f + unit( hash >> 16 ) * 0.6f );
		}
	}

	// places for `nav build`: a house each, the plaza, streets by direction, the rest meadow
	{
		struct Named { limen::stl::string name; limen::stl::vector<pod::Vector4f> rects; };
		limen::stl::vector<Named> named;
		auto add = [&]( const limen::stl::string& name, int32_t x, int32_t z ) {
			Named* found = NULL;
			for ( auto& n : named ) if ( n.name == name ) { found = &n; break; }
			if ( !found ) { named.emplace_back(); named.back().name = name; found = &named.back(); }
			found->rects.push_back( { x0 + x * cell, z0 + z * cell, x0 + ( x + 1 ) * cell, z0 + ( z + 1 ) * cell } );
		};
		size_t number = 0;
		size_t shops = 0;
		for ( int32_t z = 0; z < town.depth; ++z ) for ( int32_t x = 0; x < town.width; ++x ) {
			const auto& plot = town.at( x, z );
			if ( plot.kind != "house" && plot.kind != "shop" ) continue;
			const bool shop = plot.kind == "shop";
			const Spec& spec = shop ? SHOP : HOUSE;
			const float f = cell * 0.5f, hw = f * spec.width - 0.25f, hd = f * spec.depth - 0.25f;
			Place place; place.centre = { x0 + ( x + 0.5f ) * cell, 0.0f, z0 + ( z + 0.5f ) * cell }; place.rotation = plot.rotation;
			const V a = place( -hw, 0.0f, -hd ), b = place( hw, 0.0f, hd );
			const limen::stl::string name = shop ? FMT_FORMAT( "Shop {}", ++shops ) : FMT_FORMAT( "House {}", ++number );
			named.push_back( { name, { { std::min( a.x, b.x ), std::min( a.z, b.z ), std::max( a.x, b.x ), std::max( a.z, b.z ) } } } );
		}
		for ( int32_t z = 0; z < town.depth; ++z ) for ( int32_t x = 0; x < town.width; ++x ) if ( town.at( x, z ).kind == "house" || town.at( x, z ).kind == "shop" ) add( "Garden", x, z );
		add( "Plaza", town.width / 2, town.depth / 2 );
		for ( int32_t z = 0; z < town.depth; ++z ) for ( int32_t x = 0; x < town.width; ++x ) {
			const auto& plot = town.at( x, z );
			if ( plot.road() ) add( z == town.depth / 2 ? "Main Street" : ( x == town.width / 2 ? "Center Avenue" : "Side Street" ), x, z );
			else if ( plot.kind != "house" && plot.kind != "shop" ) add( "Meadow", x, z );
		}
		for ( auto& n : named ) world.places.push_back( { n.name, n.rects } );
	}

	// the shapes as one mesh, a world slice per chunk
	auto compile = [&]( Shapes& shapes, const limen::stl::string& part ) {
		const limen::stl::string name = scope + part;
		limen::stl::vector<Meshlet> meshlets;
		size_t primitiveID = 0;
		for ( auto& [key, mlet] : shapes.parts ) {
			if ( mlet.indices.empty() ) continue;
			mlet.primitive.instance.materialID = (uint32_t) ( first + key.second );
			mlet.primitive.instance.lightmapID = -1;
			mlet.primitive.instance.auxID = (uint32_t) key.first;
			mlet.primitive.instance.primitiveID = (uint32_t) primitiveID++;
			mlet.primitive.drawCommand.indices = mlet.indices.size();
			mlet.primitive.drawCommand.vertices = mlet.vertices.size();
			mlet.primitive.instance.bounds = limen::mesh::bounds( mlet.vertices );
			mlet.primitive.instance.bounds.center = ( mlet.primitive.instance.bounds.max + mlet.primitive.instance.bounds.min ) * 0.5f;
			mlet.primitive.instance.bounds.extent = limen::vector::abs( mlet.primitive.instance.bounds.max - mlet.primitive.instance.bounds.min ) * 0.5f;
			limen::mesh::tangents( mlet.vertices, mlet.indices );
			meshlets.emplace_back( std::move( mlet ) );
		}
		model.meshes.emplace_back( name );
		auto& mesh = resources.meshes[name];
		auto& primitives = resources.primitives[name];
		mesh.compile( meshlets, primitives );
		return (int32_t) ( model.meshes.size() - 1 );
	};

	const auto nodeID = model.nodes.size();
	auto& node = model.nodes.emplace_back();
	limen::graph::builderOf( import, node ).name( "worldspawn" );
	node.mesh = compile( shapes, "town_world" );
	model.root.children.emplace_back( nodeID );
	limen::graph::describeWorld( import, node ); // (static body: walked on, nav built on it)

	// a point light under each house's ceiling (its graph's `graph.lights` scale it)
	for ( auto& at : lights ) {
		const auto id = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		limen::graph::builderOf( import, node ).name( "town_light" ).position( at ).prefab( "/light.json" )
			.set( "light.type", limen::LightBehavior::POINT ).set( "light.color", pod::Vector3f{ 1.0f, 0.86f, 0.62f } ).set( "light.power", 0.4f ).set( "light.range", 7.0f );
		node.mesh = -1;
		model.root.children.emplace_back( id );
	}

	// doors: a node each, a panel hinged at the side of the doorway, a Mover that turns away from what opens it (a use, an agent) and back after a while
	if ( !doors.empty() ) {
		Shapes panel;
		panel.box( DOOR, { 0.0f, 0.0f, -0.04f }, { 2.0f * DOORWAY, DOOR_HEIGHT, 0.04f } );
		const int32_t panelMesh = compile( panel, "town_door" );
		for ( auto& door : doors ) {
			const auto id = model.nodes.size();
			auto& node = model.nodes.emplace_back();
			node.mesh = panelMesh;
			limen::graph::builderOf( import, node )
				.name( "door" )
				.position( door.hinge )
				.orientation( limen::quaternion::axisAngle<float>( V{ 0, 1, 0 }, -1.5707963f * door.rotation ) ) // a quarter turn of a plot takes +x to +z
				.behavior( "MoverBehavior" )
				.set( "mover.mode", limen::stl::string( "rotate" ) )
				.set( "mover.axis", V{ 0, 1, 0 } )
				.set( "mover.angle", 100.0f ) // degrees
				.set( "mover.turnSpeed", 120.0f )
				.set( "mover.wait", 3.0f )
				.set( "mover.swing", limen::stl::string( "away" ) )
				.set( "mover.use", true )
				.set( "physics.type", limen::stl::string( "bounding box" ) )
				.set( "physics.mass", 0.0f );
			model.root.children.emplace_back( id );
		}
	}

	world.build = 0.5f;
	world.seeds = { V{ x0 + ( town.width / 2 + 0.5f ) * cell + 3.0f, base( town.width / 2, town.depth / 2 ) + 0.04f, z0 + ( town.depth / 2 + 0.5f ) * cell + 3.0f } };
	limen::graph::builderOf( import ).set( "nav.build", world.build ).set( "nav.seeds", world.seeds ).set( "nav.places", world.places ).set( "town.houses", world.houses );
	import.exporter.enabled = false;
	import.importer.unwrap = limen::graph::Importer::NONE;
	limen::graph::builderOf( import ).set( "graph.baking.enabled", false ).set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::NONE ); // (said, so its export reads back the same)
	// the sky cube map, built for noon and rebuilt as the day goes, see limen::DaySkyBehavior
	{
		const limen::stl::string key = scope + "skybox";
		limen::stl::vector<uint8_t> pixels;
		limen::procgen::paintSky( limen::procgen::SKY_SIZE, limen::procgen::skyAt( 12.0f ), pixels );
		model.images.emplace_back( key ); model.textures.emplace_back( key ); model.materials.emplace_back( key );
		resources.textures[key].index = model.images.size() - 1;
		resources.materials[key].colorBase = { 1.0f, 1.0f, 1.0f, 1.0f };
		limen::graph::builderOf( import ).set( "sky.image", key );
		limen::image::load( resources.images[key].data, pixels, { limen::procgen::SKY_SIZE, limen::procgen::SKY_SIZE * 6 }, 8, 4 );
		resources.images[key].kind = limen::renderer::TextureKind::CUBE;
	}
#if !LIMEN_ENV_DREAMCAST
	limen::graph::builderOf( import ).set( "gi.cache", FMT_FORMAT( "seed{} {}x{} cell{} relief{} {}", town.seed, town.width, town.depth, cell, relief, town.plots.size() ) );
#endif
	limen::graph::builderOf( import ).set( "graph.lights.lightmap", limen::property::Toggle::OFF );
}

void limen::procgen::loadTown( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	limen::graph::preprocess( import, filename );
	ext::json::Value file;
	ext::json::read( filename, file );
	TownSettings settings;
	settings.seed = file["seed"].as<uint64_t>( settings.seed );
	settings.width = file["width"].as<int32_t>( settings.width ); settings.depth = file["depth"].as<int32_t>( settings.depth );
	settings.tries = file["tries"].as<uint32_t>( settings.tries ); settings.houses = file["houses"].as<uint32_t>( 0 );
	const float cell = file["cell"].as<float>( 8.0f ), relief = file["relief"].as<float>( 0.0f );
	Town town;
	if ( !generate( settings, town ) ) { LIMEN_MSG_ERROR( "Town: no plan with its roads joined and its houses in {} seeds from {}: the last is used", town.tried, settings.seed ); }
	else { LIMEN_MSG_INFO( "Town: seed {} ({} tried): {}x{} plots, {} houses, {} trees", town.seed, town.tried, town.width, town.depth, town.count( "house" ), town.count( "tree" ) ); }
	if ( town.plots.empty() ) return;
	makeTown( import, town, cell, relief );
	limen::graph::postprocess( import );
}
// read as a graph by limen::graph::load and the asset system
static limen::init::Registration townGraphReader( []{ limen::graph::registerReader( { "town" }, limen::procgen::loadTown ); } );
