// the world's signed distance bricks, `test Brick`
#include <limen/engine/gi/brick.h>
#include <limen/utils/tests/tests.h>

#if !LIMEN_ENV_DREAMCAST
#include <cmath>
#include <random>

namespace {
	using limen::gi::Triangle;
	Triangle tri( pod::Vector3f a, pod::Vector3f b, pod::Vector3f c, pod::Vector3f n ) { Triangle t; t.points[0] = a; t.points[1] = b; t.points[2] = c; t.normal = n; return t; }
	// a square of the plane y = height, from (x0, z0) to (x1, z1), facing up
	void floorOf( limen::gi::BrickGrid& grid, float x0, float z0, float x1, float z1, float height = 0.0f ) {
		grid.add( tri( { x0, height, z0 }, { x1, height, z0 }, { x1, height, z1 }, { 0, 1, 0 } ) );
		grid.add( tri( { x0, height, z0 }, { x1, height, z1 }, { x0, height, z1 }, { 0, 1, 0 } ) );
	}
	float dist2( const pod::Vector3f& a, const pod::Vector3f& b ) { return ( a.x - b.x ) * ( a.x - b.x ) + ( a.y - b.y ) * ( a.y - b.y ) + ( a.z - b.z ) * ( a.z - b.z ); }
}

TEST(Brick_TheNearestPointOfATriangleIsTheOneNoSampleBeats, {
	std::mt19937 rng( 7 ); std::uniform_real_distribution<float> any( -3.0f, 3.0f );
	for ( int i = 0; i < 200; ++i ) {
		const pod::Vector3f a = { any( rng ), any( rng ), any( rng ) }, b = { any( rng ), any( rng ), any( rng ) }, c = { any( rng ), any( rng ), any( rng ) }, p = { any( rng ) * 2, any( rng ) * 2, any( rng ) * 2 };
		const pod::Vector3f q = limen::gi::closestPoint( p, a, b, c );
		float best = 1.0e9f;
		for ( int u = 0; u <= 40; ++u ) for ( int v = 0; v <= 40 - u; ++v ) {
			const float s = u / 40.0f, t = v / 40.0f;
			const pod::Vector3f at = { a.x + ( b.x - a.x ) * s + ( c.x - a.x ) * t, a.y + ( b.y - a.y ) * s + ( c.y - a.y ) * t, a.z + ( b.z - a.z ) * s + ( c.z - a.z ) * t };
			best = std::min( best, dist2( p, at ) );
		}
		EXPECT_LE( dist2( p, q ), best + 1.0e-4f ); // nothing sampled is nearer
		EXPECT_LE( dist2( p, q ), best + 0.5f );
	}
})

TEST(Brick_ANormalSurvivesItsPacking, {
	std::mt19937 rng( 3 ); std::uniform_real_distribution<float> any( -1.0f, 1.0f );
	for ( int i = 0; i < 300; ++i ) {
		pod::Vector3f n = { any( rng ), any( rng ), any( rng ) };
		const float l = std::sqrt( n.x * n.x + n.y * n.y + n.z * n.z ); if ( l < 0.1f ) continue;
		n = { n.x / l, n.y / l, n.z / l };
		const pod::Vector3f u = limen::gi::unpackNormal( limen::gi::packNormal( n ) );
		EXPECT_GE( u.x * n.x + u.y * n.y + u.z * n.z, 0.995f ); // within 6 degrees: 8 bits each way
	}
	for ( const pod::Vector3f n : { pod::Vector3f{ 0, 1, 0 }, pod::Vector3f{ 0, -1, 0 }, pod::Vector3f{ 0, 0, -1 }, pod::Vector3f{ 1, 0, 0 } } ) {
		const pod::Vector3f u = limen::gi::unpackNormal( limen::gi::packNormal( n ) );
		EXPECT_GE( u.x * n.x + u.y * n.y + u.z * n.z, 0.999f );
	}
})

TEST(Brick_AFloorIsAPlaneOfDistanceThatFlipsAtIt, {
	limen::gi::BrickGrid grid( 0.25f, 3 ); // the band is 0.75 m
	floorOf( grid, -4, -4, 4, 4 );
	float d = 0;
	// voxel centres are at 0.125 + 0.25 k, so distance is that of the voxel centre
	EXPECT_TRUE( grid.distance( { 1.0f, 0.3f, 1.0f }, d ) ); EXPECT_NEAR( d, 0.375f, 0.002f );
	EXPECT_TRUE( grid.distance( { 1.0f, 0.1f, 1.0f }, d ) ); EXPECT_NEAR( d, 0.125f, 0.002f );
	EXPECT_TRUE( grid.distance( { 1.0f, -0.1f, 1.0f }, d ) ); EXPECT_NEAR( d, -0.125f, 0.002f ); // behind the face: negative
	EXPECT_TRUE( grid.distance( { 1.0f, 0.6f, 1.0f }, d ) ); EXPECT_NEAR( d, 0.625f, 0.002f );
	EXPECT_FALSE( grid.distance( { 1.0f, 0.9f, 1.0f }, d ) );
	EXPECT_FALSE( grid.distance( { 10.0f, 0.1f, 1.0f }, d ) ); // off the floor
	EXPECT_FALSE( grid.distance( { 1.0f, 5.0f, 1.0f }, d ) ); // no brick
})

TEST(Brick_OnlyTheBricksNearASurfaceAreAllocated, {
	limen::gi::BrickGrid grid( 0.25f, 3 ); // a brick is 2 m
	floorOf( grid, 0, 0, 16, 16, 1.0f );
	EXPECT_EQ( grid.bricks().size(), size_t( 100 ) );
	EXPECT_GE( grid.known(), size_t( 64 * 64 * 6 ) );
	EXPECT_LE( grid.known(), size_t( 64 * 64 * 6 + 4 * 64 * 3 * 6 ) ); // and a rim of at most 3 voxels about it
	limen::gi::BrickGrid edge( 0.25f, 3 );
	floorOf( edge, 0, 0, 16, 16, 0.0f );
	EXPECT_EQ( edge.bricks().size(), size_t( 200 ) );
})

TEST(Brick_AClosedBoxIsNegativeInsideItAndPositiveOutside, {
	limen::gi::BrickGrid grid( 0.25f, 3 );
	const float h = 2.0f;
	const pod::Vector3f v[8] = { {-h,-h,-h},{h,-h,-h},{h,h,-h},{-h,h,-h},{-h,-h,h},{h,-h,h},{h,h,h},{-h,h,h} };
	// a brush's (lightmapped): all of the band behind it is inside; a model's is a shell a voxel thick (Brick_AModelIsAShellAVoxelThick)
	auto brush = [&]( Triangle t ) { t.lightmap = 0; return t; };
	auto quad = [&]( int a, int b, int c, int d, pod::Vector3f n ) { grid.add( brush( tri( v[a], v[b], v[c], n ) ) ); grid.add( brush( tri( v[a], v[c], v[d], n ) ) ); };
	quad( 0, 3, 2, 1, { 0, 0, -1 } ); quad( 4, 5, 6, 7, { 0, 0, 1 } ); quad( 0, 4, 7, 3, { -1, 0, 0 } ); quad( 1, 2, 6, 5, { 1, 0, 0 } ); quad( 0, 1, 5, 4, { 0, -1, 0 } ); quad( 3, 7, 6, 2, { 0, 1, 0 } );
	float d = 0;
	for ( const pod::Vector3f p : { pod::Vector3f{ 2.3f, 0.1f, 0.1f }, pod::Vector3f{ -2.3f, 0.1f, 0.1f }, pod::Vector3f{ 0.1f, 2.3f, 0.1f }, pod::Vector3f{ 0.1f, -2.3f, 0.1f }, pod::Vector3f{ 0.1f, 0.1f, 2.3f }, pod::Vector3f{ 0.1f, 0.1f, -2.3f } } ) {
		EXPECT_TRUE( grid.distance( p, d ) ); EXPECT_GT( d, 0.0f ); EXPECT_NEAR( d, 0.3f, 0.13f ); // outside
	}
	for ( const pod::Vector3f p : { pod::Vector3f{ 1.7f, 0.1f, 0.1f }, pod::Vector3f{ -1.7f, 0.1f, 0.1f }, pod::Vector3f{ 0.1f, 1.7f, 0.1f }, pod::Vector3f{ 0.1f, -1.7f, 0.1f }, pod::Vector3f{ 0.1f, 0.1f, 1.7f }, pod::Vector3f{ 0.1f, 0.1f, -1.7f } } ) {
		EXPECT_TRUE( grid.distance( p, d ) ); EXPECT_LT( d, 0.0f ); EXPECT_NEAR( d, -0.3f, 0.13f ); // inside
	}
	// past the corner of two faces, positive though one face is behind
	EXPECT_TRUE( grid.distance( { 2.2f, 2.2f, 0.1f }, d ) ); EXPECT_GT( d, 0.0f );
	EXPECT_FALSE( grid.distance( { 0.1f, 0.1f, 0.1f }, d ) );
})

TEST(Brick_AModelIsAShellAVoxelThick, {
	// a model's box (no lightmap): behind its faces is inside within a voxel of them, air past that (an open back was a slab to rays)
	limen::gi::BrickGrid grid( 0.25f, 3 );
	const float h = 2.0f;
	const pod::Vector3f v[8] = { {-h,-h,-h},{h,-h,-h},{h,h,-h},{-h,h,-h},{-h,-h,h},{h,-h,h},{h,h,h},{-h,h,h} };
	auto quad = [&]( int a, int b, int c, int d, pod::Vector3f n ) { grid.add( tri( v[a], v[b], v[c], n ) ); grid.add( tri( v[a], v[c], v[d], n ) ); };
	quad( 0, 3, 2, 1, { 0, 0, -1 } ); quad( 4, 5, 6, 7, { 0, 0, 1 } ); quad( 0, 4, 7, 3, { -1, 0, 0 } ); quad( 1, 2, 6, 5, { 1, 0, 0 } ); quad( 0, 1, 5, 4, { 0, -1, 0 } ); quad( 3, 7, 6, 2, { 0, 1, 0 } );
	float d = 0;
	EXPECT_TRUE( grid.distance( { 1.9f, 0.1f, 0.1f }, d ) ); EXPECT_LT( d, 0.0f ); // within a voxel behind its face
	EXPECT_TRUE( grid.distance( { 1.6f, 0.1f, 0.1f }, d ) ); EXPECT_GT( d, 0.0f ); // past that
	EXPECT_TRUE( grid.distance( { 2.3f, 0.1f, 0.1f }, d ) ); EXPECT_GT( d, 0.0f );
})

TEST(Brick_TheNearestSurfaceKeepsTheVoxelWhateverTheOrder, {
	// two floors at 0 and 0.25 facing up: a voxel at 0.125 is equally near, the one in front wins the tie either way round
	auto make = [&]( bool upperFirst ) {
		limen::gi::BrickGrid grid( 0.25f, 3 );
		if ( upperFirst ) floorOf( grid, -2, -2, 2, 2, 0.25f );
		floorOf( grid, -2, -2, 2, 2, 0.0f );
		if ( !upperFirst ) floorOf( grid, -2, -2, 2, 2, 0.25f );
		return grid;
	};
	const auto a = make( true ), b = make( false );
	EXPECT_EQ( a.known(), b.known() ); EXPECT_EQ( a.bricks().size(), b.bricks().size() );
	for ( float y = -0.6f; y < 1.1f; y += 0.25f ) {
		float da = 0, db = 0;
		const bool ka = a.distance( { 0.3f, y, 0.3f }, da ), kb = b.distance( { 0.3f, y, 0.3f }, db );
		EXPECT_EQ( ka, kb ); if ( ka && kb ) EXPECT_FLOAT_EQ( da, db );
	}
	float d = 0;
	EXPECT_TRUE( a.distance( { 0.3f, 0.12f, 0.3f }, d ) ); EXPECT_NEAR( d, 0.125f, 0.002f );
	EXPECT_TRUE( a.distance( { 0.3f, 0.38f, 0.3f }, d ) ); EXPECT_NEAR( d, 0.125f, 0.002f );
	EXPECT_TRUE( a.distance( { 0.3f, -0.12f, 0.3f }, d ) ); EXPECT_NEAR( d, -0.125f, 0.002f ); // behind the lower one
})

TEST(Brick_AVoxelHasTheMaterialAndNormalOfTheNearestSurface, {
	limen::gi::BrickGrid grid( 0.25f, 3 );
	auto a = tri( { -2, 0, -2 }, { 2, 0, 2 }, { 2, 0, -2 }, { 0, 1, 0 } ); a.material = 5;
	auto b = tri( { -2, 0, -2 }, { -2, 0, 2 }, { 2, 0, 2 }, { 0, 1, 0 } ); b.material = 5;
	grid.add( a ); grid.add( b );
	auto wall = tri( { 1, -2, -2 }, { 1, 2, -2 }, { 1, 2, 2 }, { -1, 0, 0 } ); wall.material = 9;
	grid.add( wall );
	const auto* floor = grid.voxelAt( { -1.0f, 0.1f, 0.0f } );
	EXPECT_TRUE( floor != NULL );
	if ( floor ) { EXPECT_EQ( floor->material, uint16_t( 5 ) ); const auto n = limen::gi::unpackNormal( floor->normal ); EXPECT_GE( n.y, 0.99f ); }
	const auto* near = grid.voxelAt( { 0.9f, 1.0f, 0.0f } );
	EXPECT_TRUE( near != NULL );
	if ( near ) { EXPECT_EQ( near->material, uint16_t( 9 ) ); const auto n = limen::gi::unpackNormal( near->normal ); EXPECT_LE( n.x, -0.99f ); }
	EXPECT_TRUE( grid.voxelAt( { 0.0f, 1.0f, 0.0f } ) == NULL ); // nothing near that
})

TEST(Brick_ALightInASlotIsWhatTheVoxelsAtTheSlotsMouthAreOf, {
	// a light 0.4 up a ceiling at 0 (facing down), the ceiling's edge at x 0: the voxels under the ceiling in front of the light, to the band,
	// are of it, their distance the ceiling's (a slot narrower than a voxel, Portal's recessed strips 16 units up: the voxels within a voxel of the
	// light are inside the ceiling, where no ray reads them). (What covers a light is not known to them: it is a slot to them as well.)
	for ( int order = 0; order < 2; ++order ) {
		limen::gi::BrickGrid grid( 0.25f, 3 );
		auto a = tri( { -2, 0, -2 }, { 0, 0, -2 }, { 0, 0, 2 }, { 0, -1, 0 } ), b = tri( { -2, 0, -2 }, { 0, 0, 2 }, { -2, 0, 2 }, { 0, -1, 0 } );
		a.material = b.material = 5;
		auto c = tri( { -2, 0.4f, -2 }, { 2, 0.4f, -2 }, { 2, 0.4f, 2 }, { 0, -1, 0 } ), d = tri( { -2, 0.4f, -2 }, { 2, 0.4f, 2 }, { -2, 0.4f, 2 }, { 0, -1, 0 } );
		c.material = d.material = 7; c.light = d.light = true;
		if ( order == 0 ) { grid.add( a ); grid.add( b ); grid.add( c ); grid.add( d ); }
		else { grid.add( c ); grid.add( d ); grid.add( a ); grid.add( b ); }
		const auto* mouth = grid.voxelAt( { -0.1f, -0.1f, 0.1f } );
		EXPECT_TRUE( mouth != NULL );
		if ( mouth ) { EXPECT_EQ( mouth->material, uint16_t( 7 ) ); EXPECT_EQ( mouth->t, uint16_t( 0xFFFF ) ); EXPECT_GE( mouth->s, uint16_t( 65000 ) ); } // all of its footprint lit
		float distance = 0;
		EXPECT_TRUE( grid.distance( { -0.1f, -0.1f, 0.1f }, distance ) ); EXPECT_NEAR( std::abs( distance ), 0.125f, 0.002f ); // the ceiling's
		const auto* behind = grid.voxelAt( { -0.1f, 0.9f, 0.1f } ); // behind the light past a voxel: none of it
		if ( behind ) EXPECT_TRUE( behind->material != uint16_t( 7 ) || behind->s == 0 );
	}
})

TEST(Brick_AStripNarrowerThanAVoxelLightsItsShareOfIt, {
	// a lit strip 0.1 wide along z at x 0.05..0.15 (inside the voxel x 0..0.25): that voxel's share is 0.4, its neighbours' none
	limen::gi::BrickGrid grid( 0.25f, 3 );
	auto a = tri( { 0.05f, 0, -2 }, { 0.15f, 0, 2 }, { 0.15f, 0, -2 }, { 0, 1, 0 } ), b = tri( { 0.05f, 0, -2 }, { 0.05f, 0, 2 }, { 0.15f, 0, 2 }, { 0, 1, 0 } );
	a.material = b.material = 3; a.light = b.light = true;
	grid.add( a ); grid.add( b );
	const auto* over = grid.voxelAt( { 0.1f, 0.1f, 0.6f } );
	EXPECT_TRUE( over != NULL );
	if ( over ) { EXPECT_EQ( over->t, uint16_t( 0xFFFF ) ); EXPECT_NEAR( over->s / 65535.0f, 0.4f, 0.01f ); }
	const auto* beside = grid.voxelAt( { 0.35f, 0.1f, 0.6f } );
	if ( beside ) EXPECT_LE( beside->s / 65535.0f, 0.01f );
})

TEST(Brick_AMergeEqualsAddingBothToOneGrid, {
	std::mt19937 rng( 11 ); std::uniform_real_distribution<float> at( -6.0f, 6.0f ), small( -1.2f, 1.2f );
	std::vector<Triangle> all;
	for ( int i = 0; i < 80; ++i ) {
		const pod::Vector3f c = { at( rng ), at( rng ) * 0.4f, at( rng ) };
		Triangle t = tri( { c.x + small( rng ), c.y + small( rng ), c.z + small( rng ) }, { c.x + small( rng ), c.y + small( rng ), c.z + small( rng ) }, { c.x + small( rng ), c.y + small( rng ), c.z + small( rng ) }, { 0, 1, 0 } );
		const pod::Vector3f g = { ( t.points[1].y - t.points[0].y ) * ( t.points[2].z - t.points[0].z ) - ( t.points[1].z - t.points[0].z ) * ( t.points[2].y - t.points[0].y ), ( t.points[1].z - t.points[0].z ) * ( t.points[2].x - t.points[0].x ) - ( t.points[1].x - t.points[0].x ) * ( t.points[2].z - t.points[0].z ), ( t.points[1].x - t.points[0].x ) * ( t.points[2].y - t.points[0].y ) - ( t.points[1].y - t.points[0].y ) * ( t.points[2].x - t.points[0].x ) };
		const float l = std::sqrt( g.x * g.x + g.y * g.y + g.z * g.z ); if ( l < 1.0e-3f ) continue;
		t.normal = { g.x / l, g.y / l, g.z / l }; t.material = i;
		all.emplace_back( t );
	}
	limen::gi::BrickGrid direct( 0.25f, 3 ), left( 0.25f, 3 ), right( 0.25f, 3 ), merged( 0.25f, 3 );
	for ( const auto& t : all ) {
		direct.add( t );
		const float x = ( t.points[0].x + t.points[1].x + t.points[2].x ) / 3.0f;
		( x < 0 ? left : right ).add( t );
	}
	merged.merge( right ); merged.merge( left );
	EXPECT_EQ( merged.bricks().size(), direct.bricks().size() );
	EXPECT_EQ( merged.known(), direct.known() );
	size_t different = 0;
	for ( const auto& brick : direct.bricks() ) {
		const auto* other = merged.find( brick.cell );
		if ( !other ) { ++different; continue; }
		for ( uint32_t v = 0; v < limen::gi::BRICK_VOXELS; ++v ) if ( brick.voxels[v].distance != other->voxels[v].distance ) ++different;
	}
	EXPECT_EQ( different, size_t( 0 ) ); // every distance the same
	limen::gi::BrickGrid coarse( 0.5f, 3 ); coarse.add( all.front() );
	const size_t before = merged.bricks().size(); merged.merge( coarse ); EXPECT_EQ( merged.bricks().size(), before );
})

TEST(Brick_AVoxelKnowsWhereOnItsLightmapItsSurfaceIs, {
	// floor 4 x 4 m with lightmap st = (x / 4, z / 4) as the 5th: a voxel has the st of the point under it
	limen::gi::BrickGrid grid( 0.25f, 3 );
	auto lit = [&]( pod::Vector3f a, pod::Vector3f b, pod::Vector3f c ) {
		Triangle t = tri( a, b, c, { 0, 1, 0 } ); t.lightmap = 4;
		for ( int i = 0; i < 3; ++i ) t.st[i] = { t.points[i].x / 4.0f, t.points[i].z / 4.0f };
		grid.add( t );
	};
	lit( { 0, 0, 0 }, { 4, 0, 4 }, { 4, 0, 0 } ); lit( { 0, 0, 0 }, { 0, 0, 4 }, { 4, 0, 4 } );
	const auto* voxel = grid.voxelAt( { 1.1f, 0.1f, 3.1f } );
	EXPECT_TRUE( voxel != NULL );
	if ( voxel ) {
		EXPECT_EQ( voxel->lightmap, uint16_t( 5 ) ); // the texture's index plus one
		EXPECT_NEAR( float( voxel->s ) / 65535.0f, 1.125f / 4.0f, 0.002f );
		EXPECT_NEAR( float( voxel->t ) / 65535.0f, 3.125f / 4.0f, 0.002f );
	}
	limen::gi::BrickGrid plain( 0.25f, 3 ); plain.add( tri( { 0, 0, 0 }, { 4, 0, 4 }, { 4, 0, 0 }, { 0, 1, 0 } ) );
	const auto* none = plain.voxelAt( { 3.1f, 0.1f, 1.1f } ); EXPECT_TRUE( none != NULL ); if ( none ) EXPECT_EQ( none->lightmap, uint16_t( 0 ) );
})

TEST(Brick_AnOwnerIsOfTheBrickNotOfWhatCameInFirst, {
	limen::gi::BrickGrid grid( 0.25f, 3 );
	grid.owner = []( const pod::Vector3f& centre ) { return centre.x < 0 ? 7u : 9u; }; // two halves of a map
	floorOf( grid, -8, -4, 8, 4 );
	size_t left = 0, right = 0;
	for ( const auto& brick : grid.bricks() ) {
		const float x = ( brick.cell.x + 0.5f ) * grid.brickSize();
		EXPECT_EQ( brick.owner, x < 0 ? 7u : 9u );
		( brick.owner == 7u ? left : right )++;
	}
	EXPECT_GT( left, size_t( 0 ) ); EXPECT_EQ( left, right );
	float d = 0;
	EXPECT_TRUE( grid.distance( { -1.0f, 0.1f, 0.0f }, d ) ); EXPECT_TRUE( grid.distance( { 1.0f, 0.1f, 0.0f }, d ) );
})
#endif
