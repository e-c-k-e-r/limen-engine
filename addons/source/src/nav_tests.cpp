// a source navigation mesh as the engine's (`test ValveNav`)
#if LIMEN_USE_VALVE
#include <limen/ext/valve/nav.h>
#include <limen/utils/tests/tests.h>

#include <cstring>

namespace {
	// a version 9 file as the game writes it: two areas side by side along x, 0-100 and 100-200 at heights 10 and 30, one place, a ladder
	struct File {
		limen::stl::vector<uint8_t> bytes;
		template<typename T> void put( T value ) { const auto* p = (const uint8_t*) &value; bytes.insert( bytes.end(), p, p + sizeof( T ) ); }
		void area( uint32_t id, float x0, float y0, float x1, float y1, float z0, float z1, uint32_t east, uint32_t west, uint16_t place ) {
			put<uint32_t>( id ); put<uint16_t>( 0 );
			for ( float f : { x0, y0, z0, x1, y1, z1 } ) put<float>( f ); // north west, then south east
			put<float>( z1 ); put<float>( z0 ); // north east, south west
			put<uint32_t>( 0 ); // north
			put<uint32_t>( east ? 1 : 0 ); if ( east ) put<uint32_t>( east );
			put<uint32_t>( 0 ); // south
			put<uint32_t>( west ? 1 : 0 ); if ( west ) put<uint32_t>( west );
			put<uint8_t>( 0 ); put<uint8_t>( 0 ); put<uint32_t>( 0 );
			put<uint16_t>( place );
			put<uint32_t>( 0 ); put<uint32_t>( 0 ); // ladders
			put<float>( 0 ); put<float>( 0 );
		}
	};
	File sample() {
		File file;
		file.put<uint32_t>( 0xFEEDFACE ); file.put<uint32_t>( 9 ); file.put<uint32_t>( 1234 );
		file.put<uint16_t>( 1 ); file.put<uint16_t>( 5 ); for ( char c : { 'H', 'a', 'l', 'l', '\0' } ) file.put<char>( c );
		file.put<uint32_t>( 2 );
		file.area( 7, 0, 0, 100, 100, 10, 10, 8, 0, 1 );
		file.area( 8, 100, 0, 200, 100, 30, 30, 0, 7, 0 );
		file.put<uint32_t>( 1 );
		file.put<uint32_t>( 1 ); file.put<float>( 20 ); for ( float f : { 100.0f, 50.0f, 30.0f, 100.0f, 50.0f, 10.0f } ) file.put<float>( f ); file.put<float>( 20 ); file.put<uint32_t>( 0 );
		file.put<uint32_t>( 8 ); file.put<uint32_t>( 0 ); file.put<uint32_t>( 0 ); file.put<uint32_t>( 0 ); file.put<uint32_t>( 7 );
		return file;
	}
}

TEST(ValveNav_AMapsNavigationMeshBecomesTheEnginesAreas, {
	auto file = sample();
	limen::nav::Mesh mesh; limen::stl::string error;
	EXPECT_TRUE( ext::valve::loadNav( file.bytes, mesh, error, 0.01f ) );
	EXPECT_EQ( mesh.areas.size(), size_t( 2 ) );
	EXPECT_EQ( mesh.places.size(), size_t( 1 ) );
	if ( mesh.areas.size() != 2 || mesh.places.empty() ) return;
	EXPECT_TRUE( mesh.places[0] == "Hall" );
	EXPECT_EQ( mesh.areas[0].place, 0 ); EXPECT_EQ( mesh.areas[1].place, -1 );
	// engine x is map -y, z is map x, y is map z
	EXPECT_NEAR( mesh.areas[0].x0, -1.0f, 1.0e-5f ); EXPECT_NEAR( mesh.areas[0].x1, 0.0f, 1.0e-5f );
	EXPECT_NEAR( mesh.areas[0].z0, 0.0f, 1.0e-5f ); EXPECT_NEAR( mesh.areas[0].z1, 1.0f, 1.0e-5f );
	EXPECT_NEAR( mesh.areas[0].height( -0.5f, 0.5f ), 0.1f, 1.0e-5f );
	EXPECT_NEAR( mesh.areas[1].z0, 1.0f, 1.0e-5f ); EXPECT_NEAR( mesh.areas[1].height( -0.5f, 1.5f ), 0.3f, 1.0e-5f );
	EXPECT_EQ( mesh.areas[0].links.size() >= 1, true );
	bool walk = false;
	for ( auto& link : mesh.areas[0].links ) if ( link.kind == limen::nav::WALK && link.to == 1 ) { walk = true; EXPECT_NEAR( link.a.z, 1.0f, 1.0e-5f ); }
	EXPECT_TRUE( walk );
	auto path = limen::nav::find( mesh, { -0.5f, 0.1f, 0.5f }, { -0.5f, 0.3f, 1.5f } );
	EXPECT_TRUE( path.complete );
	bool climbs = false;
	for ( auto& link : mesh.areas[0].links ) climbs = climbs || link.kind == limen::nav::LADDER;
	EXPECT_TRUE( climbs );
})

TEST(ValveNav_AFileThatIsNotOneOrEndsTooSoonIsRefusedWithAReason, {
	auto file = sample();
	limen::nav::Mesh mesh; limen::stl::string error;
	auto broken = file.bytes; broken[0] = 0;
	EXPECT_FALSE( ext::valve::loadNav( broken, mesh, error ) );
	EXPECT_FALSE( error.empty() );
	broken = file.bytes; broken.resize( broken.size() / 2 ); // it ends in the middle of an area
	error.clear();
	EXPECT_FALSE( ext::valve::loadNav( broken, mesh, error ) );
	EXPECT_FALSE( error.empty() );
	broken = file.bytes; broken[4] = 99; // a version that is not read
	EXPECT_FALSE( ext::valve::loadNav( broken, mesh, error ) );
})

namespace {
	limen::stl::vector<uint8_t> graph() {
		File file;
		file.put<uint32_t>( 37 ); file.put<uint32_t>( 1 ); file.put<uint32_t>( 4 );
		auto node = [&]( float x, uint8_t type ) {
			for ( float f : { x, 0.0f, 16.0f, 0.0f } ) file.put<float>( f ); // the origin, the yaw
			for ( int i = 0; i < 10; ++i ) file.put<float>( -10.0f );
			file.put<uint8_t>( type ); file.put<uint32_t>( 0 );
		};
		node( 0, 2 ); node( 200, 2 ); node( 400, 2 ); node( 600, 3 );
		file.put<uint32_t>( 5 );
		auto link = [&]( uint16_t a, uint16_t b, uint8_t move, int hull = 0 ) { file.put<uint16_t>( a ); file.put<uint16_t>( b ); for ( int i = 0; i < 10; ++i ) file.put<uint8_t>( i == hull ? move : 0 ); };
		link( 0, 1, 1 ); link( 1, 2, 1 ); link( 2, 3, 1 ); link( 0, 2, 0 );
		link( 0, 2, 1, 3 ); // (a headcrab's, HULL_TINY: under a rail)
		return file.bytes;
	}
}

// a node graph: an area per ground node, linked where a human walks between them (not where no hull moves, nor where only a headcrab does)
TEST(ValveNav_ANodeGraphBecomesAnAreaPerGroundNodeWithItsLinks, {
	const auto bytes = graph();
	limen::nav::Mesh mesh; limen::stl::string error;
	EXPECT_TRUE( ext::valve::loadNav( bytes, mesh, error, 0.01f ) );
	EXPECT_EQ( mesh.areas.size(), size_t( 3 ) ); // the node of the air is not one
	if ( mesh.areas.size() != 3 ) return;
	EXPECT_NEAR( mesh.areas[1].centre().z, 2.0f, 1.0e-4f ); EXPECT_NEAR( mesh.areas[1].height( mesh.areas[1].centre().x, 2.0f ), 0.16f, 1.0e-4f );
	EXPECT_EQ( mesh.areas[0].links.size(), size_t( 1 ) );
	auto path = limen::nav::find( mesh, mesh.areas[0].centre(), mesh.areas[2].centre() );
	EXPECT_TRUE( path.complete );
	auto broken = bytes; broken[0] = 9;
	EXPECT_FALSE( ext::valve::loadNav( broken, mesh, error ) );
	broken = bytes; broken.resize( 12 + 61 * 2 + 10 );
	error.clear();
	EXPECT_FALSE( ext::valve::loadNav( broken, mesh, error ) );
	EXPECT_FALSE( error.empty() );
})
#endif
