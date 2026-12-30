// The areas that can be walked and the way through them (`test Nav`)
#include <limen/engine/nav/nav.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/broadphase/bvh.h>
#include <limen/engine/object/object.h>
#include "behavior.h"

#include <cmath>
#include <deque>

namespace {
	limen::nav::Area rect( uint32_t key, float x0, float z0, float x1, float z1, float y = 0.0f ) {
		limen::nav::Area area; area.key = key; area.x0 = x0; area.z0 = z0; area.x1 = x1; area.z1 = z1;
		for ( float& h : area.y ) h = y;
		return area;
	}
	bool near( const pod::Vector3f& a, float x, float z, float eps = 1.0e-3f ) { return std::abs( a.x - x ) < eps && std::abs( a.z - z ) < eps; }
	// corridor along x of 10 m that turns at its end: area 1 (x 0..10, z 0..2) and area 2 (2 m wide at x0..x0+2, z from zEdge to zFar)
	limen::nav::Mesh elbow( float x0, float zEdge, float zFar ) {
		limen::nav::Mesh mesh;
		mesh.add( rect( 1, 0, 0, 10, 2 ) );
		mesh.add( rect( 2, x0, std::min( zEdge, zFar ), x0 + 2, std::max( zEdge, zFar ) ) );
		mesh.link( 0, 1 );
		mesh.finish();
		return mesh;
	}
}

TEST(Nav_TheSurfaceOfAnAreaIsBilinearBetweenItsCorners, {
	limen::nav::Area area = rect( 1, 0, 0, 4, 4 );
	area.y[0] = 0; area.y[1] = 4; area.y[2] = 0; area.y[3] = 4; // a ramp up along x
	EXPECT_NEAR( area.height( 2, 1 ), 2.0f, 1.0e-5f );
	EXPECT_NEAR( area.height( 4, 4 ), 4.0f, 1.0e-5f );
	EXPECT_NEAR( area.height( 10, 0 ), 4.0f, 1.0e-5f ); // outside: the edge
})

TEST(Nav_AStraightCorridorIsItsTwoEnds, {
	limen::nav::Mesh mesh;
	for ( uint32_t i = 0; i < 3; ++i ) mesh.add( rect( i + 1, i * 4.0f, 0, i * 4.0f + 4, 2 ) );
	mesh.link( 0, 1 ); mesh.link( 1, 2 );
	mesh.finish();
	auto path = limen::nav::find( mesh, { 1, 0, 1 }, { 11, 0, 1 } );
	EXPECT_TRUE( path.complete );
	EXPECT_EQ( path.steps.size(), size_t( 2 ) );
	EXPECT_NEAR( path.length, 10.0f, 1.0e-4f );
	EXPECT_EQ( path.from, 0 ); EXPECT_EQ( path.to, 2 );
})

TEST(Nav_ACornerIsGoneRoundAtTheRadiusFromItInAllFourTurns, {
	limen::nav::Query query; query.radius = 0.3f;
	{ auto mesh = elbow( 8, 2, 10 ); auto path = limen::nav::find( mesh, { 1, 0, 1 }, { 9, 0, 9 }, query ); EXPECT_TRUE( path.complete ); EXPECT_EQ( path.steps.size(), size_t( 3 ) ); if ( path.steps.size() == 3 ) EXPECT_TRUE( near( path.steps[1].at, 8.3f, 2.0f ) ); }
	{ auto mesh = elbow( 8, 0, -8 ); auto path = limen::nav::find( mesh, { 1, 0, 1 }, { 9, 0, -7 }, query ); EXPECT_TRUE( path.complete ); EXPECT_EQ( path.steps.size(), size_t( 3 ) ); if ( path.steps.size() == 3 ) EXPECT_TRUE( near( path.steps[1].at, 8.3f, 0.0f ) ); }
	{ auto mesh = elbow( 0, 2, 10 ); auto path = limen::nav::find( mesh, { 9, 0, 1 }, { 1, 0, 9 }, query ); EXPECT_TRUE( path.complete ); EXPECT_EQ( path.steps.size(), size_t( 3 ) ); if ( path.steps.size() == 3 ) EXPECT_TRUE( near( path.steps[1].at, 1.7f, 2.0f ) ); }
	{ auto mesh = elbow( 0, 0, -8 ); auto path = limen::nav::find( mesh, { 9, 0, 1 }, { 1, 0, -7 }, query ); EXPECT_TRUE( path.complete ); EXPECT_EQ( path.steps.size(), size_t( 3 ) ); if ( path.steps.size() == 3 ) EXPECT_TRUE( near( path.steps[1].at, 1.7f, 0.0f ) ); }
})

TEST(Nav_TheShorterOfTwoWaysIsTaken, {
	limen::nav::Mesh mesh;
	mesh.add( rect( 1, 0, 0, 4, 4 ) ); mesh.add( rect( 2, 4, 0, 12, 4 ) ); mesh.add( rect( 3, 12, 0, 16, 4 ) );
	mesh.add( rect( 4, 0, 4, 4, 24 ) ); mesh.add( rect( 5, 4, 20, 12, 24 ) ); mesh.add( rect( 6, 12, 4, 16, 24 ) );
	mesh.link( 0, 1 ); mesh.link( 1, 2 ); mesh.link( 0, 3 ); mesh.link( 3, 4 ); mesh.link( 4, 5 ); mesh.link( 5, 2 );
	mesh.finish();
	auto path = limen::nav::find( mesh, { 2, 0, 2 }, { 14, 0, 2 } );
	EXPECT_TRUE( path.complete );
	EXPECT_NEAR( path.length, 12.0f, 1.0e-3f );
	for ( auto& step : path.steps ) { EXPECT_LT( step.at.z, 5.0f ); }
	mesh.areas[0].links.erase( mesh.areas[0].links.begin() ); // the link of the first into the corridor
	mesh.areas[1].links.erase( mesh.areas[1].links.begin() );
	auto around = limen::nav::find( mesh, { 2, 0, 2 }, { 14, 0, 2 } );
	EXPECT_TRUE( around.complete );
	EXPECT_GT( around.length, 40.0f );
})

// a link a walker found it could not get along is skipped: the way goes the long way round
TEST(Nav_ALinkSkippedIsGoneRound, {
	limen::nav::Mesh mesh;
	mesh.add( rect( 1, 0, 0, 4, 4 ) ); mesh.add( rect( 2, 4, 0, 12, 4 ) ); mesh.add( rect( 3, 12, 0, 16, 4 ) );
	mesh.add( rect( 4, 0, 4, 4, 24 ) ); mesh.add( rect( 5, 4, 20, 12, 24 ) ); mesh.add( rect( 6, 12, 4, 16, 24 ) );
	mesh.link( 0, 1 ); mesh.link( 1, 2 ); mesh.link( 0, 3 ); mesh.link( 3, 4 ); mesh.link( 4, 5 ); mesh.link( 5, 2 );
	mesh.finish();
	limen::nav::Query query;
	query.skips = []( uint32_t from, uint32_t to ) { return from == 0 && to == 1; };
	auto path = limen::nav::find( mesh, { 2, 0, 2 }, { 14, 0, 2 }, query );
	EXPECT_TRUE( path.complete );
	EXPECT_GT( path.length, 40.0f );
})

// an end off the mesh is put on the nearest area it reaches, not a nearer one behind a rail; none reached, the nearest; between two of a node graph's
// far apart, one it reaches further off
TEST(Nav_AnEndOffTheMeshGoesOnTheNearestAreaItReaches, {
	limen::nav::Mesh mesh;
	mesh.add( rect( 1, 0, 0, 1, 1 ) ); mesh.add( rect( 2, 0, 3, 1, 4 ) ); mesh.add( rect( 3, 20, 0, 21, 1 ) );
	mesh.link( 0, 1 ); mesh.link( 1, 2 );
	mesh.finish();
	// (a rail along z = 1.5 between the first two)
	const auto rail = []( const pod::Vector3f& a, const pod::Vector3f& b ) { return ( a.z < 1.5f ) == ( b.z < 1.5f ); };
	limen::nav::Query query;
	query.reaches = rail;
	auto path = limen::nav::find( mesh, { 0.5f, 0, 1.8f }, { 20.5f, 0, 0.5f }, query );
	EXPECT_EQ( path.from, 1 );
	EXPECT_EQ( limen::nav::find( mesh, { 0.5f, 0, 1.8f }, { 20.5f, 0, 0.5f } ).from, 0 ); // (unasked: the nearer)
	query.reaches = []( const pod::Vector3f&, const pod::Vector3f& ) { return false; };
	EXPECT_EQ( limen::nav::find( mesh, { 0.5f, 0, 1.8f }, { 20.5f, 0, 0.5f }, query ).from, 0 );
	// (8.5 m from the nearest: none within its snap of 3 m, one it reaches within four times that)
	query.reaches = []( const pod::Vector3f&, const pod::Vector3f& ) { return true; };
	EXPECT_EQ( limen::nav::find( mesh, { 9.5f, 0, 0.5f }, { 20.5f, 0, 0.5f }, query ).from, 0 );
	EXPECT_EQ( limen::nav::find( mesh, { 9.5f, 0, 0.5f }, { 20.5f, 0, 0.5f } ).from, -1 );
})

TEST(Nav_AGoalThatCannotBeGotToHasTheWayToTheNearestThatCan, {
	limen::nav::Mesh mesh;
	mesh.add( rect( 1, 0, 0, 4, 4 ) ); mesh.add( rect( 2, 4, 0, 8, 4 ) );
	mesh.add( rect( 3, 20, 0, 24, 4 ) ); // an island
	mesh.link( 0, 1 );
	mesh.finish();
	auto path = limen::nav::find( mesh, { 1, 0, 2 }, { 22, 0, 2 } );
	EXPECT_FALSE( path.complete );
	EXPECT_GT( path.steps.size(), size_t( 1 ) );
	EXPECT_GT( path.steps.back().at.x, 3.9f );
	EXPECT_LT( path.steps.back().at.x, 8.1f );
})

TEST(Nav_ALadderIsAStepOfItsOwnKindWhereTheTwoAreasAreNotJoinedOtherwise, {
	limen::nav::Mesh mesh;
	mesh.add( rect( 1, 0, 0, 4, 4, 0 ) ); mesh.add( rect( 2, 0, 6, 4, 10, 5 ) );
	mesh.ladder( 0, 1, { 2, 0, 4 }, { 2, 5, 6 } );
	mesh.finish();
	auto path = limen::nav::find( mesh, { 1, 0, 1 }, { 3, 5, 9 } );
	EXPECT_TRUE( path.complete );
	bool climbs = false;
	for ( auto& step : path.steps ) climbs = climbs || step.kind == limen::nav::LADDER;
	EXPECT_TRUE( climbs );
	EXPECT_NEAR( path.steps.back().at.y, 5.0f, 1.0e-4f );
	auto down = limen::nav::find( mesh, { 3, 5, 9 }, { 1, 0, 1 } );
	EXPECT_TRUE( down.complete );
})

TEST(Nav_APointIsOnTheAreaThatHasItsFloorNearestAndAFloorOverThePointIsOnlyNearby, {
	limen::nav::Mesh mesh;
	mesh.add( rect( 1, 0, 0, 10, 10, 0 ) ); mesh.add( rect( 2, 0, 0, 10, 10, 4 ) ); // two floors, one over the other
	mesh.finish();
	EXPECT_EQ( mesh.locate( { 5, 0.1f, 5 } ), 0 ); // standing on the lower
	EXPECT_EQ( mesh.locate( { 5, 4.1f, 5 } ), 1 );
	EXPECT_EQ( mesh.locate( { 5, 2.0f, 5 }, 0.6f, 3.0f ), 0 );
	EXPECT_EQ( mesh.locate( { 50, 0, 5 } ), -1 );
	pod::Vector3f where;
	EXPECT_EQ( mesh.nearest( { 11, 0, 5 }, 2.0f, &where ), 0 );
	EXPECT_NEAR( where.x, 10.0f, 1.0e-4f );
})

TEST(Nav_APortalNarrowerThanTheBodyIsItsMiddle, {
	limen::nav::Mesh mesh;
	mesh.add( rect( 1, 0, 0, 4, 4 ) ); mesh.add( rect( 2, 4, 1.8f, 8, 2.2f ) ); // a gap of 0.4 m
	mesh.link( 0, 1 );
	mesh.finish();
	auto path = limen::nav::find( mesh, { 1, 0, 0.5f }, { 7, 0, 2.0f } );
	EXPECT_TRUE( path.complete );
	bool through = false;
	for ( auto& step : path.steps ) through = through || near( step.at, 4.0f, 2.0f, 0.01f );
	EXPECT_TRUE( through );
})

namespace {
	// a mesh built from `floors` over a rectangle (x, z from 0 to `size`), the one pass
	limen::nav::Mesh built( float size, const limen::nav::Builder::Floors& floors, const limen::nav::Builder::Blocked& blocked, const limen::stl::vector<pod::Vector3f>& seeds = {}, double budget = 1.0e9, size_t* calls = NULL ) {
		limen::nav::Builder builder( 0, 0, size, size );
		size_t n = 0;
		while ( !builder.advance( floors, blocked, budget ) && ++n < 100000 ) {}
		if ( calls ) *calls = n + 1;
		limen::nav::Mesh mesh; builder.finish( mesh, seeds );
		return mesh;
	}
	void flatFloor( float x, float z, limen::stl::vector<float>& floors ) { floors.push_back( 0.0f ); }
}

TEST(NavBuilder_AFlatFloorIsOneRectangle, {
	auto mesh = built( 10, flatFloor, NULL );
	EXPECT_EQ( mesh.areas.size(), size_t( 1 ) );
	if ( mesh.areas.empty() ) return;
	EXPECT_NEAR( mesh.areas[0].x0, 0.0f, 1.0e-4f ); EXPECT_NEAR( mesh.areas[0].x1, 10.0f, 1.0e-4f );
	EXPECT_NEAR( mesh.areas[0].z0, 0.0f, 1.0e-4f ); EXPECT_NEAR( mesh.areas[0].z1, 10.0f, 1.0e-4f );
})

TEST(NavBuilder_ARectangleIsOfOnePlaceWhereTheWorldGivesItsPlaces, {
	limen::nav::Builder builder( 0, 0, 10, 10 );
	while ( !builder.advance( flatFloor, NULL, 1.0e9 ) ) {}
	limen::nav::Mesh mesh;
	builder.finish( mesh, {}, []( float x, float z ) { return x > 6 && x < 8 && z > 6 && z < 8 ? -1 : ( x < 4 ? 0 : 1 ); } );
	EXPECT_TRUE( mesh.areas.size() > 3 );
	for ( auto& area : mesh.areas ) {
		const pod::Vector3f c = area.centre();
		const int32_t want = c.x > 6 && c.x < 8 && c.z > 6 && c.z < 8 ? -1 : ( c.x < 4 ? 0 : 1 );
		EXPECT_EQ( area.place, want );
		EXPECT_TRUE( area.x0 >= 4 || area.x1 <= 4 ); // none goes across the edge of a place
	}
})

TEST(NavBuilder_AWallThatIsBetweenCellsIsGoneRoundThroughTheGapInIt, {
	// wall across x = 5, z 0 to 8, thinner than a cell
	auto blocked = []( const pod::Vector3f& a, const pod::Vector3f& b ) { return ( a.x < 5.0f ) != ( b.x < 5.0f ) && a.z < 8.0f; };
	auto mesh = built( 10, flatFloor, blocked );
	EXPECT_GT( mesh.areas.size(), size_t( 1 ) );
	auto path = limen::nav::find( mesh, { 1, 0, 1 }, { 9, 0, 1 } );
	EXPECT_TRUE( path.complete );
	EXPECT_GT( path.length, 15.0f );
	bool through = false;
	for ( auto& step : path.steps ) through = through || step.at.z > 7.5f;
	EXPECT_TRUE( through );
})

TEST(NavBuilder_AStepIsWalkedUpTheHeightOfOneAndNotOfTwo, {
	auto stepOf = [] ( float height ) { return [height]( float x, float z, limen::stl::vector<float>& floors ) { floors.push_back( x < 5.0f ? 0.0f : height ); }; };
	auto low = built( 10, stepOf( 0.3f ), NULL );
	EXPECT_TRUE( limen::nav::find( low, { 1, 0, 5 }, { 9, 0.3f, 5 } ).complete );
	auto high = built( 10, stepOf( 0.8f ), NULL );
	EXPECT_FALSE( limen::nav::find( high, { 1, 0, 5 }, { 9, 0.8f, 5 } ).complete );
})

TEST(NavBuilder_OnlyWhatTheSeedsCanWalkToIsKept, {
	auto islands = []( float x, float z, limen::stl::vector<float>& floors ) { if ( x < 4.0f || x > 6.0f ) floors.push_back( 0.0f ); }; // two floors with a gap between them
	auto all = built( 10, islands, NULL );
	EXPECT_EQ( all.areas.size(), size_t( 2 ) );
	auto one = built( 10, islands, NULL, { { 1, 0, 1 } } );
	EXPECT_EQ( one.areas.size(), size_t( 1 ) );
})

TEST(NavBuilder_TheWorkIsDoneOverCallsAndIsTheSameWhole, {
	auto wavy = []( float x, float z, limen::stl::vector<float>& floors ) { floors.push_back( 0.3f * std::sin( x ) ); floors.push_back( 5.0f + 0.2f * std::cos( z ) ); };
	size_t calls = 0;
	auto whole = built( 12, wavy, NULL );
	auto parts = built( 12, wavy, NULL, {}, 1.0e-6, &calls );
	EXPECT_GT( calls, size_t( 2 ) );
	EXPECT_EQ( whole.areas.size(), parts.areas.size() );
	EXPECT_EQ( whole.links(), parts.links() );
})

TEST(Nav_AMeshIsTheSameOnceItIsPackedAndUnpacked, {
	limen::nav::Mesh mesh;
	for ( uint32_t i = 0; i < 3; ++i ) { auto area = rect( i + 7, i * 4.0f, 0, i * 4.0f + 4, 2, 0.25f * i ); area.place = i == 1 ? 0 : -1; area.flags = i; mesh.add( area ); }
	mesh.places.push_back( "Hall" );
	mesh.link( 0, 1 ); mesh.link( 1, 2 );
	mesh.ladder( 0, 2, { 1, 0, 1 }, { 9, 0.5f, 1 }, false );
	mesh.finish();
	auto bytes = limen::nav::pack( mesh );
	limen::nav::Mesh back; limen::stl::string error;
	EXPECT_TRUE( limen::nav::unpack( bytes.data(), bytes.size(), back, error ) );
	EXPECT_EQ( back.areas.size(), mesh.areas.size() );
	EXPECT_EQ( back.links(), mesh.links() );
	EXPECT_EQ( back.places.size(), size_t( 1 ) );
	if ( back.places.size() == 1 && back.areas.size() == 3 ) {
		EXPECT_EQ( back.places[0], limen::stl::string( "Hall" ) );
		EXPECT_EQ( back.areas[1].place, 0 );
	}
	EXPECT_EQ( back.index( 9 ), 2 );
	auto a = limen::nav::find( mesh, { 1, 0, 1 }, { 11, 0.5f, 1 } ), b = limen::nav::find( back, { 1, 0, 1 }, { 11, 0.5f, 1 } );
	EXPECT_EQ( a.steps.size(), b.steps.size() );
	EXPECT_NEAR( a.length, b.length, 1.0e-5f );
})

TEST(Nav_BytesThatAreNotAMeshAreRejectedAndLeaveNothing, {
	limen::nav::Mesh mesh; mesh.add( rect( 1, 0, 0, 4, 4 ) ); mesh.finish();
	auto bytes = limen::nav::pack( mesh );
	limen::nav::Mesh out; limen::stl::string error;
	EXPECT_FALSE( limen::nav::unpack( bytes.data(), bytes.size() - 3, out, error ) ); // cut short
	EXPECT_TRUE( out.areas.empty() );
	EXPECT_FALSE( error.empty() );
	bytes[0] ^= 0xFF;
	EXPECT_FALSE( limen::nav::unpack( bytes.data(), bytes.size(), out, error ) );
	EXPECT_FALSE( limen::nav::unpack( bytes.data(), 0, out, error ) );
})

// an area may be a polygon on a plane (Dark's path cells): a point is in it by its edges, at the height of its plane; a way crosses from one
// to another over their shared edge; its corners are kept when it is packed
TEST(Nav_AnAreaMayBeAPolygonOnAPlane, {
	// two triangles of a square 4 m on a side, rising 1 m along x, split along its diagonal from (0, 0) to (4, 4)
	const auto triangle = [&]( uint32_t key, std::initializer_list<pod::Vector3f> corners ) {
		limen::nav::Area area; area.key = key; area.corners = corners;
		area.x0 = area.z0 = 1.0e9f; area.x1 = area.z1 = -1.0e9f;
		for ( const auto& c : area.corners ) { area.x0 = std::min( area.x0, c.x ); area.z0 = std::min( area.z0, c.z ); area.x1 = std::max( area.x1, c.x ); area.z1 = std::max( area.z1, c.z ); }
		return area;
	};
	limen::nav::Mesh mesh;
	mesh.add( triangle( 1, { { 0, 0, 0 }, { 4, 1, 0 }, { 4, 1, 4 } } ) ); // (below the diagonal)
	mesh.add( triangle( 2, { { 0, 0, 0 }, { 0, 0, 4 }, { 4, 1, 4 } } ) ); // (above it, the other way round)
	mesh.linkAcross( 0, 1, { 0, 0, 0 }, { 4, 1, 4 } );
	mesh.finish();
	EXPECT_TRUE( mesh.areas[0].contains( 3, 1 ) );
	EXPECT_FALSE( mesh.areas[0].contains( 1, 3 ) );
	EXPECT_TRUE( mesh.areas[1].contains( 1, 3 ) );
	EXPECT_FALSE( mesh.areas[1].contains( 3, 1 ) );
	EXPECT_NEAR( mesh.areas[0].height( 2, 1 ), 0.5f, 1.0e-5f );
	EXPECT_NEAR( mesh.areas[1].height( 2, 3 ), 0.5f, 1.0e-5f );
	EXPECT_EQ( mesh.locate( { 3, 0.75f, 1 } ), 0 );
	EXPECT_EQ( mesh.locate( { 1, 0.25f, 3 } ), 1 );
	const auto path = limen::nav::find( mesh, { 3.5f, 0.9f, 0.5f }, { 0.5f, 0.1f, 3.5f } );
	EXPECT_TRUE( path.complete );
	if ( !path.steps.empty() ) EXPECT_NEAR( path.steps.back().at.y, 0.125f, 1.0e-3f );
	// (nearest to a point outside: on its edge)
	pod::Vector3f where;
	EXPECT_EQ( mesh.nearest( { 6, 1, 2 }, 3.0f, &where ), 0 );
	EXPECT_NEAR( where.x, 4.0f, 1.0e-4f ); EXPECT_NEAR( where.z, 2.0f, 1.0e-4f );
	limen::nav::Mesh back;
	limen::stl::string error;
	const auto bytes = limen::nav::pack( mesh );
	EXPECT_TRUE( limen::nav::unpack( bytes.data(), bytes.size(), back, error ) );
	EXPECT_EQ( back.areas.size(), (size_t) 2 );
	if ( back.areas.size() == 2 ) EXPECT_EQ( back.areas[1].corners.size(), (size_t) 3 );
})

// a body walks straight where nothing of the world is in its way and a floor is under it all the way: round a wall's end, not through it, nor over
// a gap between two floors (NavBehavior::walks, Source's local route)
TEST(Nav_ABodyWalksStraightWhereTheWorldLetsItAndAFloorIsUnderIt, {
	const auto saved = limen::physics::settings;
	{
		limen::physics::World world;
		std::deque<limen::Object> objects;
		auto add = [&]( const auto& shape, float mass, const pod::Vector3f& at ) -> pod::PhysicsBody& {
			auto& object = objects.emplace_back();
			object.getComponent<pod::Transform<>>().position = at;
			return limen::physics::initialize( limen::physics::create( world, object, mass ), shape );
		};
		add( pod::OBB{ .center = {}, .extent = { 2.5f, 0.5f, 3.0f } }, 0.0f, { 1.5f, -0.5f, 0.0f } ); // (a floor, x -1 to 4)
		add( pod::OBB{ .center = {}, .extent = { 2.0f, 0.5f, 3.0f } }, 0.0f, { 8.0f, -0.5f, 0.0f } ); // (another past a gap, x 6 to 10)
		add( pod::OBB{ .center = {}, .extent = { 0.1f, 1.0f, 1.5f } }, 0.0f, { 2.0f, 1.0f, 1.5f } ); // (a wall at x 2, z 0 to 3)
		auto& walker = add( pod::Capsule{ 0.3f, pod::Vector3f{ 0, 0.6f, 0 } }, 80.0f, { 0.0f, 0.9f, 0.0f } ); // (1.8 m, its feet at 0)
		for ( auto* b : world.bodies ) b->bounds = impl::computeAABB( *b );
		impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );
		EXPECT_TRUE( limen::NavBehavior::walks( walker, { 0, 0, 0 }, { 3.0f, 0, -1.5f }, 0.45f ) );
		EXPECT_FALSE( limen::NavBehavior::walks( walker, { 0, 0, 0 }, { 3.0f, 0, 1.5f }, 0.45f ) );
		EXPECT_FALSE( limen::NavBehavior::walks( walker, { 0, 0, 0 }, { 8.0f, 0, 0 }, 0.45f ) );
		for ( auto& o : objects ) limen::physics::destroy( o );
	}
	limen::physics::settings = saved;
})
