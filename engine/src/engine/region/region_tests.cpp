// regions, the policies and the streamer (`test Region`)
#include <uf/engine/region/region.h>
#include <uf/engine/region/graph.h>
#include <uf/utils/tests/tests.h>

#include <algorithm>
#include <cmath>

namespace {
	using namespace uf::region;

	uf::region::Region box( float x0, float y0, float z0, float x1, float y1, float z1 ) {
		uf::region::Region region;
		region.bounds.lo = { x0, y0, z0 }; region.bounds.hi = { x1, y1, z1 }; region.bounds.valid = true;
		return region;
	}
	uf::region::Region point( float x, float y, float z ) {
		uf::region::Region region;
		region.anchor = { x, y, z };
		return region;
	}
	Viewpoint at( float x, float y, float z, Id region = NONE ) {
		Viewpoint viewpoint;
		viewpoint.position = { x, y, z }; viewpoint.region = region;
		return viewpoint;
	}
	float valueOf( const uf::stl::vector<Score>& scores, Id id ) {
		for ( auto& score : scores ) if ( score.id == id ) return score.value;
		return -1.0f;
	}
	bool has( const uf::stl::vector<Id>& list, Id id ) { return std::find( list.begin(), list.end(), id ) != list.end(); }

	// what is asked of it, and what it says: one that is done at once, or only when told
	struct Recorder : Provider {
		Streamer* streamer = NULL;
		bool immediate = true;
		uf::stl::vector<Id> loads, unloads;
		void load( Id id ) override { loads.push_back( id ); if ( immediate && streamer ) streamer->loaded( id ); }
		void unload( Id id ) override { unloads.push_back( id ); if ( immediate && streamer ) streamer->unloaded( id ); }
	};
	uf::stl::vector<Score> scores( std::initializer_list<Score> list ) { return uf::stl::vector<Score>( list ); }
}

TEST(Region_ABoxKnowsWhatIsInItAndHowFarAPointIsFromIt, {
	Bounds bounds = box( 0, 0, 0, 2, 4, 6 ).bounds;
	EXPECT_TRUE( bounds.contains( { 1, 1, 1 } ) );
	EXPECT_TRUE( bounds.contains( { 2, 4, 6 } ) ); // the edge is in
	EXPECT_FALSE( bounds.contains( { 3, 1, 1 } ) );
	EXPECT_FLOAT_EQ( bounds.distance( { 1, 1, 1 } ), 0.0f );
	EXPECT_FLOAT_EQ( bounds.distance( { 5, 1, 1 } ), 3.0f );
	EXPECT_FLOAT_EQ( bounds.distance( { 5, 8, 1 } ), 5.0f );
	EXPECT_FLOAT_EQ( bounds.volume(), 48.0f );
	Bounds none;
	EXPECT_FALSE( none.contains( { 0, 0, 0 } ) ); // a region with no box has nothing in it
	EXPECT_FLOAT_EQ( none.volume(), 0.0f );
})

TEST(Region_ABoxOverlapsAnotherThatHasAPointInCommonWithItAndTheMapSaysWhichOfItsRegionsDo, {
	EXPECT_TRUE( box( 0, 0, 0, 2, 2, 2 ).bounds.overlaps( box( 1, 1, 1, 3, 3, 3 ).bounds ) );
	EXPECT_TRUE( box( 0, 0, 0, 2, 2, 2 ).bounds.overlaps( box( 2, 0, 0, 4, 2, 2 ).bounds ) ); // touching is
	EXPECT_FALSE( box( 0, 0, 0, 2, 2, 2 ).bounds.overlaps( box( 2.01f, 0, 0, 4, 2, 2 ).bounds ) );
	EXPECT_FALSE( box( 0, 0, 0, 2, 2, 2 ).bounds.overlaps( box( 0, 5, 0, 1, 6, 1 ).bounds ) ); // apart along one axis is apart
	EXPECT_FALSE( box( 0, 0, 0, 2, 2, 2 ).bounds.overlaps( point( 1, 1, 1 ).bounds ) );

	Map map;
	const Id a = map.add( box( 0, 0, 0, 10, 10, 10 ) ), b = map.add( box( 10, 0, 0, 20, 10, 10 ) ), c = map.add( box( 30, 0, 0, 40, 10, 10 ) );
	map.add( point( 5, 5, 5 ) );
	uf::stl::vector<Id> found;
	map.overlapping( box( 8, 2, 2, 12, 4, 4 ).bounds, found );
	EXPECT_EQ( found.size(), size_t(2) ); EXPECT_TRUE( found.size() == 2 && found[0] == a && found[1] == b );
	map.overlapping( box( 35, 2, 2, 36, 4, 4 ).bounds, found );
	EXPECT_EQ( found.size(), size_t(1) ); EXPECT_TRUE( found.size() == 1 && found[0] == c );
	map.overlapping( box( 21, 2, 2, 29, 4, 4 ).bounds, found );
	EXPECT_TRUE( found.empty() );
})

TEST(Region_ByOverlapABoxHasTheLowestScoreOfTheRegionsItOverlapsAndNoneWhenThoseHaveNone, {
	const uf::stl::vector<uf::stl::vector<Id>> overlapped = { { 0, 1 }, { 2 }, {}, { 3 } };
	const uf::stl::vector<Score> scores = { { 0, 5.0f }, { 1, 2.0f }, { 2, 7.0f } };
	uf::stl::vector<Score> out;
	uf::region::scoreByOverlap( 4, overlapped, scores, out );
	EXPECT_EQ( out.size(), size_t(2) );
	EXPECT_NEAR( valueOf( out, 0 ), 2.0f, 1.0e-6f );
	EXPECT_NEAR( valueOf( out, 1 ), 7.0f, 1.0e-6f );
	EXPECT_NEAR( valueOf( out, 2 ), -1.0f, 1.0e-6f );
	EXPECT_NEAR( valueOf( out, 3 ), -1.0f, 1.0e-6f );
	uf::region::scoreByOverlap( 2, overlapped, { { 9, 1.0f } }, out );
	EXPECT_TRUE( out.empty() );
})

TEST(Region_AMapHasRegionsByKeyAndLinksThatAreBothWaysAndOnce, {
	Map map;
	const Id a = map.add( point( 0, 0, 0 ) );
	const Id b = map.add( point( 1, 0, 0 ) );
	const Id c = map.ensure( 77, point( 2, 0, 0 ) );
	EXPECT_EQ( map.size(), size_t(3) );
	EXPECT_EQ( map.ensure( 77, point( 9, 9, 9 ) ), c );
	EXPECT_EQ( map.size(), size_t(3) );
	EXPECT_FLOAT_EQ( map.at( c ).anchor.x, 2.0f );
	EXPECT_EQ( map.at( c ).key, uint64_t(77) );
	EXPECT_EQ( map.find( 77 ), c );
	EXPECT_EQ( map.find( 78 ), NONE );

	map.link( a, b ); map.link( b, a ); map.link( a, b ); map.link( a, a ); map.link( a, 99 );
	EXPECT_EQ( map.neighbours( a ).size(), size_t(1) );
	EXPECT_EQ( map.neighbours( b ).size(), size_t(1) );
	EXPECT_EQ( map.neighbours( b )[0], a );
	EXPECT_EQ( map.neighbours( c ).size(), size_t(0) );
	EXPECT_EQ( map.neighbours( 99 ).size(), size_t(0) ); // there is no such region: nothing
})

TEST(Region_APointIsInTheSmallestRegionThatHasItInItsBox, {
	Map map;
	const Id hall = map.add( box( 0, 0, 0, 20, 4, 20 ) );
	const Id room = map.add( box( 5, 0, 5, 9, 4, 9 ) );
	map.add( point( 100, 0, 0 ) ); // no box
	EXPECT_EQ( map.locate( { 7, 1, 7 } ), room );
	EXPECT_EQ( map.locate( { 15, 1, 15 } ), hall );
	EXPECT_EQ( map.locate( { 50, 1, 50 } ), NONE );
})

TEST(Region_TheLevelOfDetailGetsCoarserTheFartherItIsOfTheWayToTheLoadDistance, {
	EXPECT_EQ( levelByDistance( 0.0f, 100.0f ), 0 );
	EXPECT_EQ( levelByDistance( 31.0f, 100.0f ), 0 );
	EXPECT_EQ( levelByDistance( 32.0f, 100.0f ), 1 );
	EXPECT_EQ( levelByDistance( 54.0f, 100.0f ), 1 );
	EXPECT_EQ( levelByDistance( 55.0f, 100.0f ), 2 );
	EXPECT_EQ( levelByDistance( 77.0f, 100.0f ), 2 );
	EXPECT_EQ( levelByDistance( 78.0f, 100.0f ), 3 );
	EXPECT_EQ( levelByDistance( 500.0f, 100.0f ), 3 ); // never past the coarsest
})

TEST(Region_ADrawAtAThresholdKeepsItsLevelUntilItIsPastTheMargin, {
	EXPECT_EQ( levelByDistance( 33.0f, 100.0f, 0.0f, 0 ), 0 ); // past 0.316, but within the margin of it
	EXPECT_EQ( levelByDistance( 36.0f, 100.0f, 0.0f, 0 ), 1 ); // past the margin
	EXPECT_EQ( levelByDistance( 30.0f, 100.0f, 0.0f, 1 ), 1 );
	EXPECT_EQ( levelByDistance( 27.0f, 100.0f, 0.0f, 1 ), 0 );
	EXPECT_EQ( levelByDistance( 80.0f, 100.0f, 0.0f, 2 ), 2 );
	EXPECT_EQ( levelByDistance( 90.0f, 100.0f, 0.0f, 0 ), 3 ); // a jump of levels is not held back
	EXPECT_EQ( levelByDistance( 10.0f, 100.0f, 0.0f, 3 ), 0 );
	EXPECT_EQ( levelByDistance( 20.0f, 100.0f, 30.0f, 3 ), 0 ); // inside `whole`: always 0
})

TEST(Region_TheLevelIsAlwaysTheWholeWhereBodiesMoveAndWithNoLoadDistanceItIsTheCoarsest, {
	EXPECT_EQ( levelByDistance( 90.0f, 100.0f, 95.0f ), 0 ); // inside `whole`
	EXPECT_EQ( levelByDistance( 95.0f, 100.0f, 95.0f ), 0 ); // as far as `whole` is still inside it
	EXPECT_EQ( levelByDistance( 96.0f, 100.0f, 95.0f ), 3 );
	EXPECT_EQ( levelByDistance( 10.0f, 0.0f ), 3 ); // no distance to be near within
})

TEST(Region_ByDistanceTheNearestViewpointCountsAndARegionWithoutABoxIsMeasuredFromItsAnchor, {
	Map map;
	const Id inside = map.add( box( 0, 0, 0, 10, 10, 10 ) );
	const Id near = map.add( box( 15, 0, 0, 30, 10, 10 ) );
	const Id far = map.add( box( 100, 0, 0, 110, 10, 10 ) );
	const Id anchored = map.add( point( 0, 0, 40 ) );
	uf::stl::vector<Score> out;
	scoreByDistance( map, { at( 5, 5, 5 ) }, 20.0f, out );
	EXPECT_FLOAT_EQ( valueOf( out, inside ), 0.0f );
	EXPECT_FLOAT_EQ( valueOf( out, near ), 10.0f );
	EXPECT_FLOAT_EQ( valueOf( out, far ), -1.0f ); // not within the limit: not scored
	EXPECT_FLOAT_EQ( valueOf( out, anchored ), -1.0f );

	// two viewers: each region is as near as the nearer of them
	scoreByDistance( map, { at( 5, 5, 5 ), at( 0, 0, 38 ) }, 20.0f, out );
	EXPECT_FLOAT_EQ( valueOf( out, anchored ), 2.0f );
	EXPECT_FLOAT_EQ( valueOf( out, near ), 10.0f );
	scoreByDistance( map, {}, 20.0f, out );
	EXPECT_TRUE( out.empty() ); // nobody is looking: nothing is wanted
})

TEST(Region_ByHopsTheViewersRegionIsZeroAndThoseThroughItsLinksCountUpToTheLimit, {
	Map map;
	// a corridor of rooms a - b - c - d, and a branch b - e; f is not joined to any
	const Id a = map.add( box( 0, 0, 0, 10, 4, 10 ) ), b = map.add( box( 10, 0, 0, 20, 4, 10 ) ), c = map.add( box( 20, 0, 0, 30, 4, 10 ) ), d = map.add( box( 30, 0, 0, 40, 4, 10 ) );
	const Id e = map.add( box( 10, 0, 10, 20, 4, 20 ) ), f = map.add( box( 100, 0, 0, 110, 4, 10 ) );
	map.link( a, b ); map.link( b, c ); map.link( c, d ); map.link( b, e );
	uf::stl::vector<Score> out;
	scoreByHops( map, { at( 5, 1, 5 ) }, 2, out ); // in a, by its box
	EXPECT_FLOAT_EQ( valueOf( out, a ), 0.0f );
	EXPECT_FLOAT_EQ( valueOf( out, b ), 1.0f );
	EXPECT_FLOAT_EQ( valueOf( out, c ), 2.0f );
	EXPECT_FLOAT_EQ( valueOf( out, e ), 2.0f );
	EXPECT_FLOAT_EQ( valueOf( out, d ), -1.0f ); // 3 hops
	EXPECT_FLOAT_EQ( valueOf( out, f ), -1.0f );
	EXPECT_EQ( out.size(), size_t(4) );

	// a viewer that names its region is taken at its word, two viewers walk at once
	scoreByHops( map, { at( 5, 1, 5, d ), at( 105, 1, 5 ) }, 1, out );
	EXPECT_FLOAT_EQ( valueOf( out, d ), 0.0f );
	EXPECT_FLOAT_EQ( valueOf( out, c ), 1.0f );
	EXPECT_FLOAT_EQ( valueOf( out, f ), 0.0f );
	EXPECT_FLOAT_EQ( valueOf( out, a ), -1.0f );

	// a viewer that is in no region (and says none) wants nothing
	scoreByHops( map, { at( -50, 1, -50 ) }, 3, out );
	EXPECT_TRUE( out.empty() );
})

TEST(Region_AGridHasTheCellAPositionIsInAboutTheMiddleOfEachAndKeysThatComeBack, {
	Grid grid;
	grid.size = { 8, 8, 8 };
	EXPECT_EQ( grid.cellOf( { 0, 0, 0 } ).x, 0 );
	EXPECT_EQ( grid.cellOf( { 3.9f, 0, 0 } ).x, 0 );
	EXPECT_EQ( grid.cellOf( { 4.1f, 0, 0 } ).x, 1 );
	EXPECT_EQ( grid.cellOf( { -3.9f, 0, 0 } ).x, 0 );
	EXPECT_EQ( grid.cellOf( { -4.1f, 0, 0 } ).x, -1 );
	grid.origin = { 100, 0, 0 };
	EXPECT_EQ( grid.cellOf( { 100, 0, 0 } ).x, 0 );

	for ( pod::Vector3i cell : { pod::Vector3i{ 0, 0, 0 }, pod::Vector3i{ -5, 3, 1000 }, pod::Vector3i{ 100000, -100000, -7 } } ) {
		const pod::Vector3i back = grid.cell( grid.key( cell ) );
		EXPECT_EQ( back.x, cell.x ); EXPECT_EQ( back.y, cell.y ); EXPECT_EQ( back.z, cell.z );
	}
	EXPECT_TRUE( grid.key( { 1, 0, 0 } ) != grid.key( { 0, 1, 0 } ) );

	const auto region = grid.region( { 1, 0, 0 } );
	EXPECT_FLOAT_EQ( region.anchor.x, 108.0f );
	EXPECT_FLOAT_EQ( region.bounds.lo.x, 104.0f );
	EXPECT_FLOAT_EQ( region.bounds.hi.x, 112.0f );
	EXPECT_TRUE( region.bounds.valid );
})

TEST(Region_TheCellsOfAGridAreMadeAsTheyComeIntoReachAndScoredByTheMostOfTheAxes, {
	Map map;
	Grid grid;
	grid.size = { 10, 10, 10 };
	uf::stl::vector<Score> out;
	// a reach of 10 m along x and z and 5 along y: the cells whose face is no further than that
	scoreGrid( map, grid, { at( 0, 0, 0 ) }, { 10, 5, 10 }, 1.0f, out );
	EXPECT_EQ( out.size(), size_t(27) );
	EXPECT_EQ( map.size(), size_t(27) );
	const Id middle = map.find( grid.key( { 0, 0, 0 } ) );
	EXPECT_FLOAT_EQ( valueOf( out, middle ), 0.0f );
	EXPECT_FLOAT_EQ( valueOf( out, map.find( grid.key( { 1, 0, 0 } ) ) ), 0.5f ); // its face is at 5 m of 10
	EXPECT_FLOAT_EQ( valueOf( out, map.find( grid.key( { 0, 1, 0 } ) ) ), 1.0f ); // at 5 m of 5
	EXPECT_FLOAT_EQ( valueOf( out, map.find( grid.key( { 1, 1, 1 } ) ) ), 1.0f ); // the most of the axes

	// the same cells are the same regions, and a viewer that moved makes the cells it comes to
	scoreGrid( map, grid, { at( 0, 0, 0 ) }, { 10, 5, 10 }, 1.0f, out );
	EXPECT_EQ( map.size(), size_t(27) );
	EXPECT_EQ( map.find( grid.key( { 0, 0, 0 } ) ), middle );
	scoreGrid( map, grid, { at( 100, 0, 0 ) }, { 10, 5, 10 }, 1.0f, out );
	EXPECT_EQ( map.size(), size_t(54) );
	EXPECT_FLOAT_EQ( valueOf( out, middle ), -1.0f );

	// a larger limit is a wider look (what the streamer keeps), by the same measure
	scoreGrid( map, grid, { at( 0, 0, 0 ) }, { 10, 5, 10 }, 1.5f, out );
	EXPECT_GT( out.size(), size_t(27) );
	EXPECT_FLOAT_EQ( valueOf( out, middle ), 0.0f );
	for ( auto& score : out ) EXPECT_LE( score.value, 1.5f );
	scoreGrid( map, grid, { at( 0, 0, 0 ) }, { 0, 5, 10 }, 1.0f, out );
	EXPECT_TRUE( out.empty() );
})

TEST(Region_TheStreamerLoadsWhatIsWantedNearestFirstAndOnlyWhatIsNotThere, {
	Streamer streamer; Recorder provider; provider.streamer = &streamer;
	streamer.settings.load = 10.0f; streamer.settings.keep = 15.0f;
	const auto plan = streamer.update( scores( { { 3, 8.0f }, { 1, 2.0f }, { 2, 5.0f }, { 4, 12.0f } } ), provider );
	EXPECT_EQ( provider.loads.size(), size_t(3) ); // 4 is past `load`
	EXPECT_EQ( provider.loads[0], 1u ); EXPECT_EQ( provider.loads[1], 2u ); EXPECT_EQ( provider.loads[2], 3u );
	EXPECT_EQ( plan.load.size(), size_t(3) );
	EXPECT_FALSE( plan.more );
	EXPECT_EQ( streamer.state( 1 ), Streamer::RESIDENT );
	EXPECT_EQ( streamer.state( 4 ), Streamer::UNLOADED );
	EXPECT_EQ( streamer.count( Streamer::RESIDENT ), size_t(3) );

	// what is there is not loaded again
	provider.loads.clear();
	streamer.update( scores( { { 1, 2.0f }, { 2, 5.0f }, { 3, 8.0f } } ), provider );
	EXPECT_TRUE( provider.loads.empty() );
	EXPECT_TRUE( provider.unloads.empty() );
})

TEST(Region_ARegionIsKeptUntilItIsPastKeepAndOneThatWasNotThereIsNotLoadedInBetween, {
	Streamer streamer; Recorder provider; provider.streamer = &streamer;
	streamer.settings.load = 10.0f; streamer.settings.keep = 15.0f;
	streamer.update( scores( { { 0, 9.0f } } ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::RESIDENT );

	// the viewer shakes about the edge: 12 is past what is loaded and not past what is kept
	streamer.update( scores( { { 0, 12.0f }, { 1, 12.0f } } ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::RESIDENT );
	EXPECT_EQ( streamer.state( 1 ), Streamer::UNLOADED );
	EXPECT_TRUE( provider.unloads.empty() );
	streamer.update( scores( { { 0, 15.0f } } ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::RESIDENT ); // 15 is kept
	streamer.update( scores( { { 0, 15.5f } } ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::UNLOADED );
	EXPECT_EQ( provider.unloads.size(), size_t(1) );

	// a region that has no score at all is not wanted
	streamer.update( scores( { { 5, 1.0f } } ), provider );
	streamer.update( scores( {} ), provider );
	EXPECT_EQ( streamer.state( 5 ), Streamer::UNLOADED );

	// `keep` under `load` is `load`: nothing that was just loaded is let go of at once
	Streamer odd; Recorder other; other.streamer = &odd;
	odd.settings.load = 10.0f; odd.settings.keep = 2.0f;
	odd.update( scores( { { 0, 9.0f } } ), other );
	odd.update( scores( { { 0, 9.0f } } ), other );
	EXPECT_EQ( odd.state( 0 ), Streamer::RESIDENT );
})

TEST(Region_APinnedRegionIsNotLetGoOfWhateverItsScoreAndAnUnpinnedOneIsAgain, {
	Streamer streamer; Recorder provider; provider.streamer = &streamer;
	streamer.settings.load = 10.0f; streamer.settings.keep = 12.0f;
	streamer.update( scores( { { 0, 1.0f }, { 1, 1.0f } } ), provider );
	streamer.pin( 0 ); streamer.pin( 0 );
	EXPECT_TRUE( streamer.pinned( 0 ) );
	EXPECT_FALSE( streamer.pinned( 1 ) );
	streamer.update( scores( {} ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::RESIDENT );
	EXPECT_EQ( streamer.state( 1 ), Streamer::UNLOADED );
	streamer.unpin( 0 );
	streamer.update( scores( {} ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::RESIDENT ); // pins are counted: one is left
	streamer.unpin( 0 ); streamer.unpin( 0 ); // and more than there were is nothing
	EXPECT_FALSE( streamer.pinned( 0 ) );
	streamer.update( scores( {} ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::UNLOADED );
})

TEST(Region_AProviderThatIsNotDoneAtOnceHasTheRegionLoadingAndItIsNotAskedForAgain, {
	Streamer streamer; Recorder provider; provider.streamer = &streamer; provider.immediate = false;
	streamer.settings.load = 10.0f; streamer.settings.keep = 12.0f;
	streamer.update( scores( { { 0, 1.0f } } ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::LOADING );
	streamer.update( scores( { { 0, 1.0f } } ), provider );
	EXPECT_EQ( provider.loads.size(), size_t(1) );
	streamer.update( scores( {} ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::LOADING );
	EXPECT_TRUE( provider.unloads.empty() );
	streamer.loaded( 0 );
	EXPECT_EQ( streamer.state( 0 ), Streamer::RESIDENT );
	streamer.update( scores( {} ), provider );
	EXPECT_EQ( streamer.state( 0 ), Streamer::UNLOADING );
	EXPECT_EQ( provider.unloads.size(), size_t(1) );

	// it is not loaded again until it has been let go of, and not asked to unload twice
	streamer.update( scores( { { 0, 1.0f } } ), provider );
	EXPECT_EQ( provider.loads.size(), size_t(1) );
	streamer.update( scores( {} ), provider );
	EXPECT_EQ( provider.unloads.size(), size_t(1) );
	streamer.unloaded( 0 );
	EXPECT_EQ( streamer.state( 0 ), Streamer::UNLOADED );
	streamer.update( scores( { { 0, 1.0f } } ), provider );
	EXPECT_EQ( provider.loads.size(), size_t(2) );

	// what is said of a region that was not asked is not heeded
	streamer.loaded( 7 ); streamer.unloaded( 7 );
	EXPECT_EQ( streamer.state( 7 ), Streamer::UNLOADED );
	streamer.unloaded( 0 ); // it is loading again
	EXPECT_EQ( streamer.state( 0 ), Streamer::LOADING );
})

TEST(Region_ACapStartsTheNearestAndTheRestAreForTheNextUpdate, {
	Streamer streamer; Recorder provider; provider.streamer = &streamer;
	streamer.settings.load = 10.0f; streamer.settings.keep = 12.0f; streamer.settings.maxLoads = 2;
	const auto all = scores( { { 0, 9.0f }, { 1, 1.0f }, { 2, 4.0f }, { 3, 6.0f }, { 4, 2.0f } } );
	auto plan = streamer.update( all, provider );
	EXPECT_TRUE( plan.more );
	EXPECT_EQ( provider.loads.size(), size_t(2) );
	EXPECT_EQ( provider.loads[0], 1u ); EXPECT_EQ( provider.loads[1], 4u );
	plan = streamer.update( all, provider );
	EXPECT_TRUE( plan.more );
	EXPECT_EQ( provider.loads[2], 2u ); EXPECT_EQ( provider.loads[3], 3u );
	plan = streamer.update( all, provider );
	EXPECT_FALSE( plan.more ); // the last one fits
	EXPECT_EQ( provider.loads.size(), size_t(5) );
	EXPECT_EQ( streamer.count( Streamer::RESIDENT ), size_t(5) );

	// the same for what goes, the farthest first
	streamer.settings.maxUnloads = 2;
	plan = streamer.update( scores( {} ), provider );
	EXPECT_TRUE( plan.more );
	EXPECT_EQ( provider.unloads.size(), size_t(2) );
	EXPECT_EQ( provider.unloads[0], 0u ); // every one has no score: by id
	EXPECT_EQ( streamer.count( Streamer::RESIDENT ), size_t(3) );
})

TEST(Region_TeleportingLetsGoOfTheOldRegionsAndLoadsTheNewOnesWithTheOldFirstAndItIsOneStepAtAtime, {
	Map map; Grid grid; grid.size = { 10, 10, 10 };
	Streamer streamer; Recorder provider; provider.streamer = &streamer;
	streamer.settings.load = 1.0f; streamer.settings.keep = 1.25f;
	uf::stl::vector<Score> out;
	scoreGrid( map, grid, { at( 0, 0, 0 ) }, { 10, 10, 10 }, streamer.settings.keep, out );
	streamer.update( out, provider );
	const size_t before = streamer.count( Streamer::RESIDENT );
	EXPECT_GT( before, size_t(0) );

	scoreGrid( map, grid, { at( 500, 0, 0 ) }, { 10, 10, 10 }, streamer.settings.keep, out );
	provider.loads.clear(); provider.unloads.clear();
	streamer.update( out, provider );
	EXPECT_EQ( provider.unloads.size(), before );
	EXPECT_GT( provider.loads.size(), size_t(0) );
	for ( Id id : provider.unloads ) EXPECT_EQ( streamer.state( id ), Streamer::UNLOADED );
	for ( Id id : provider.loads ) EXPECT_EQ( streamer.state( id ), Streamer::RESIDENT );
	EXPECT_EQ( provider.loads[0], map.find( grid.key( { 50, 0, 0 } ) ) );

	const Id lost = provider.loads[0];
	streamer.forget( lost );
	EXPECT_EQ( streamer.state( lost ), Streamer::UNLOADED );
	provider.loads.clear();
	streamer.update( out, provider );
	EXPECT_EQ( provider.loads.size(), size_t(1) );
	EXPECT_EQ( provider.loads[0], lost );
	EXPECT_TRUE( has( streamer.active(), lost ) );
})

TEST(Region_APortalIsWhereTheLinkWasMadeAndOtherwiseHalfwayBetweenTheCentres, {
	Map map;
	const Id a = map.add( box( 0, 0, 0, 10, 4, 10 ) ), b = map.add( box( 10, 0, 0, 20, 4, 10 ) ), c = map.add( point( 30, 0, 0 ) );
	EXPECT_FLOAT_EQ( map.at( a ).center().x, 5.0f );
	EXPECT_FLOAT_EQ( map.at( c ).center().x, 30.0f );
	map.link( a, b, { 10, 2, 7 } );
	map.link( b, c );
	EXPECT_FLOAT_EQ( map.portals( a )[0].z, 7.0f );
	EXPECT_FLOAT_EQ( map.portals( b )[0].z, 7.0f ); // the same portal from either side
	EXPECT_FLOAT_EQ( map.portals( b )[1].x, 22.5f ); // halfway from 15 to 30
	EXPECT_EQ( map.portals( c ).size(), map.neighbours( c ).size() );
	map.link( b, a, { 99, 99, 99 } ); // made again: it keeps the portal it had
	EXPECT_EQ( map.neighbours( a ).size(), size_t(1) );
	EXPECT_FLOAT_EQ( map.portals( a )[0].z, 7.0f );
})

TEST(Region_APointInTheGapBetweenRoomsIsInTheNearestOneWithinTheSlack, {
	Map map;
	const Id a = map.add( box( 0, 0, 0, 10, 4, 10 ) ), b = map.add( box( 11, 0, 0, 20, 4, 10 ) );
	EXPECT_EQ( map.locate( { 10.2f, 1, 5 } ), NONE ); // a doorway between them: no box has it
	EXPECT_EQ( map.locate( { 10.2f, 1, 5 }, 0.5f ), a );
	EXPECT_EQ( map.locate( { 10.8f, 1, 5 }, 0.5f ), b );
	EXPECT_EQ( map.locate( { 50, 1, 5 }, 0.5f ), NONE ); // too far from any
	EXPECT_EQ( map.locate( { 5, 1, 5 }, 0.5f ), a ); // in one: the slack is not looked at
})

namespace {
	// a U of rooms a - b - d - e - f - c, c is behind a wall from a with no portal
	struct U {
		Map map; Id a, b, c, d, e, f;
		U() {
			a = map.add( box( 0, 0, 0, 10, 4, 10 ) ); b = map.add( box( 10, 0, 0, 20, 4, 10 ) ); d = map.add( box( 20, 0, 0, 30, 4, 10 ) );
			e = map.add( box( 20, 0, 10, 30, 4, 20 ) ); f = map.add( box( 10, 0, 10, 20, 4, 20 ) ); c = map.add( box( 0, 0, 10, 10, 4, 20 ) );
			map.link( a, b, { 10, 2, 5 } ); map.link( b, d, { 20, 2, 5 } ); map.link( d, e, { 25, 2, 10 } ); map.link( e, f, { 20, 2, 15 } ); map.link( f, c, { 10, 2, 15 } );
		}
	};
}

TEST(Region_ByPathARoomThatIsNearThroughAWallIsAsFarAsTheWayRoundAndNotAsNearAsTheWall, {
	U u;
	uf::stl::vector<Score> path, distance, hops;
	scoreByPath( u.map, { at( 5, 2, 5 ) }, 30.0f, path );
	EXPECT_FLOAT_EQ( valueOf( path, u.a ), 0.0f );
	EXPECT_NEAR( valueOf( path, u.b ), 5.0f, 1.0e-3f ); // to the portal
	EXPECT_NEAR( valueOf( path, u.d ), 15.0f, 1.0e-3f );
	EXPECT_NEAR( valueOf( path, u.e ), 15.0f + std::sqrt( 50.0f ), 1.0e-3f );
	EXPECT_NEAR( valueOf( path, u.f ), 15.0f + 2.0f * std::sqrt( 50.0f ), 1.0e-3f );
	EXPECT_FLOAT_EQ( valueOf( path, u.c ), -1.0f ); // 39 m of walking: past the limit

	// the naive measure has the room behind the wall as the nearest after the one it is in
	scoreByDistance( u.map, { at( 5, 2, 5 ) }, 30.0f, distance );
	EXPECT_NEAR( valueOf( distance, u.c ), 5.0f, 1.0e-3f );
	// and the count of portals has it as far as it is (five of them), though not how far each is
	scoreByHops( u.map, { at( 5, 2, 5 ) }, 5, hops );
	EXPECT_FLOAT_EQ( valueOf( hops, u.c ), 5.0f );
	EXPECT_FLOAT_EQ( valueOf( hops, u.b ), 1.0f );

	// a longer limit gets there, by the way round
	scoreByPath( u.map, { at( 5, 2, 5 ) }, 50.0f, path );
	EXPECT_NEAR( valueOf( path, u.c ), 15.0f + 2.0f * std::sqrt( 50.0f ) + 10.0f, 1.0e-3f );
	EXPECT_EQ( path.size(), size_t(6) );
})

TEST(Region_ByPathTheNearerViewerCountsAndARoomWithNoWayInIsNotReached, {
	U u;
	const Id island = u.map.add( box( 100, 0, 0, 110, 4, 10 ) ); // no portal
	uf::stl::vector<Score> path;
	scoreByPath( u.map, { at( 5, 2, 5 ), at( 5, 2, 15 ) }, 30.0f, path );
	EXPECT_FLOAT_EQ( valueOf( path, u.a ), 0.0f );
	EXPECT_FLOAT_EQ( valueOf( path, u.c ), 0.0f );
	EXPECT_NEAR( valueOf( path, u.f ), 5.0f, 1.0e-3f ); // from c's portal to f: 5 m
	EXPECT_NEAR( valueOf( path, u.b ), 5.0f, 1.0e-3f );
	EXPECT_FLOAT_EQ( valueOf( path, island ), -1.0f );
	// each is made once
	std::sort( path.begin(), path.end(), []( const Score& l, const Score& r ) { return l.id < r.id; } );
	for ( size_t i = 1; i < path.size(); ++i ) EXPECT_TRUE( path[i].id != path[i - 1].id );
	scoreByPath( u.map, {}, 30.0f, path );
	EXPECT_TRUE( path.empty() );
	// a viewer in the gap beside a room is taken to be in it, from the gap's distance
	scoreByPath( u.map, { at( 5, 2, -1.0f ) }, 30.0f, path, 2.0f );
	EXPECT_NEAR( valueOf( path, u.a ), 1.0f, 1.0e-3f );
	scoreByPath( u.map, { at( 5, 2, -9.0f ) }, 30.0f, path, 2.0f );
	EXPECT_TRUE( path.empty() ); // too far from any
})

TEST(Region_APortalHasTheWidthItWasMadeWithAndAPlainLinkHasNone, {
	Map map;
	const Id a = map.add( point( 0, 0, 0 ) ), b = map.add( point( 10, 0, 0 ) ), c = map.add( point( 20, 0, 0 ) );
	map.link( a, b, { 5, 0, 0 }, 1.5f );
	map.link( b, c );
	EXPECT_FLOAT_EQ( map.radii( a )[0], 1.5f ); EXPECT_FLOAT_EQ( map.radii( b )[0], 1.5f );
	EXPECT_TRUE( map.radii( b )[1] < 0.0f );
	EXPECT_EQ( map.radii( 99 ).size(), size_t(0) );
})

namespace {
	// corridor a - b - d - f along x, room e off b by a side door, room c off a, doors 1 m wide
	struct Corridor {
		Map map; Id a, b, d, f, e, c;
		Corridor( float first = 1.0f ) {
			a = map.add( box( 0, 0, 0, 10, 4, 10 ) ); b = map.add( box( 10, 0, 0, 20, 4, 10 ) ); d = map.add( box( 20, 0, 0, 30, 4, 10 ) ); f = map.add( box( 30, 0, 0, 40, 4, 10 ) );
			e = map.add( box( 10, 0, 10, 20, 4, 20 ) ); c = map.add( box( 0, 0, 10, 10, 4, 20 ) );
			map.link( a, b, { 10, 2, 5 }, first ); map.link( b, d, { 20, 2, 5 }, 1.0f ); map.link( d, f, { 30, 2, 5 }, 1.0f ); map.link( b, e, { 15, 2, 10 }, 1.0f ); map.link( a, c, { 5, 2, 10 }, 1.0f );
		}
	};
}

TEST(Region_ByViewTheRoomsInLineThroughThePortalsAreSeenAndASideRoomOfTheNextOneIsNotFromTheEnd, {
	Corridor corridor;
	uf::stl::vector<Score> view;
	scoreByView( corridor.map, { at( 0, 2, 5 ) }, 100.0f, view );
	EXPECT_FLOAT_EQ( valueOf( view, corridor.a ), 0.0f );
	EXPECT_NEAR( valueOf( view, corridor.b ), 9.0f, 1.0e-3f );
	EXPECT_NEAR( valueOf( view, corridor.d ), 19.0f, 1.0e-3f );
	EXPECT_NEAR( valueOf( view, corridor.f ), 29.0f, 1.0e-3f );
	// the room off the viewer's own is seen: through its door the view is all round
	EXPECT_NEAR( valueOf( view, corridor.c ), std::sqrt( 50.0f ) - 1.0f, 1.0e-3f );
	// the side room of b is a door far to the side of the line through the first: not seen from here, the portals reach it
	EXPECT_FLOAT_EQ( valueOf( view, corridor.e ), -1.0f );
	uf::stl::vector<Score> path;
	scoreByPath( corridor.map, { at( 0, 2, 5 ) }, 100.0f, path );
	EXPECT_TRUE( valueOf( path, corridor.e ) >= 0.0f );

	// a range stops it: the portal of b to d is 20 m off
	scoreByView( corridor.map, { at( 0, 2, 5 ) }, 15.0f, view );
	EXPECT_TRUE( valueOf( view, corridor.b ) >= 0.0f ); EXPECT_FLOAT_EQ( valueOf( view, corridor.d ), -1.0f );
	// nobody looking, or nobody in a region
	scoreByView( corridor.map, {}, 100.0f, view );
	EXPECT_TRUE( view.empty() );
	scoreByView( corridor.map, { at( 0, 2, -50 ) }, 100.0f, view );
	EXPECT_TRUE( view.empty() );
})

TEST(Region_ByViewAWideDoorSeesTheSideRoomAndAViewerInTheDoorwaySeesAllRound, {
	Corridor wide( 4.0f );
	uf::stl::vector<Score> view;
	scoreByView( wide.map, { at( 0, 2, 5 ) }, 100.0f, view );
	EXPECT_TRUE( valueOf( view, wide.e ) >= 0.0f );

	Corridor narrow;
	scoreByView( narrow.map, { at( 10, 2, 5 ) }, 100.0f, view ); // in the doorway between a and b
	EXPECT_TRUE( valueOf( view, narrow.e ) >= 0.0f );
	EXPECT_TRUE( valueOf( view, narrow.f ) >= 0.0f );
	EXPECT_TRUE( valueOf( view, narrow.c ) >= 0.0f );
})

TEST(Region_ByViewARoomSeenByTwoWaysIsAtTheNearer, {
	Map map;
	// a viewer in a, and x that is seen through b (far) and through c (near)
	const Id a = map.add( box( 0, 0, 0, 10, 4, 10 ) ), b = map.add( box( 10, 0, 0, 40, 4, 10 ) ), c = map.add( box( 0, 0, 10, 10, 4, 20 ) ), x = map.add( box( 10, 0, 10, 40, 4, 20 ) );
	map.link( a, b, { 10, 2, 5 }, 1 ); map.link( b, x, { 30, 2, 10 }, 6 ); map.link( a, c, { 5, 2, 10 }, 1 ); map.link( c, x, { 6, 2, 12 }, 1 );
	uf::stl::vector<Score> view;
	scoreByView( map, { at( 5, 2, 5 ) }, 100.0f, view );
	// c: portal 7.07 m, 1 m wide; b: 25.5 m, 6 m wide (19.5); c is nearer
	EXPECT_NEAR( valueOf( view, x ), std::sqrt( 50.0f ) - 1.0f, 1.0e-3f );
})

TEST(Region_ByViewARegionThatIsReachedByManyWaysIsLookedAtAFewTimesAndNotOnceForEach, {
	constexpr int N = 12;
	Map map;
	uf::stl::vector<Id> ids;
	for ( int y = 0; y < N; ++y ) for ( int x = 0; x < N; ++x ) ids.push_back( map.add( box( x * 5.0f, 0, y * 5.0f, x * 5.0f + 5.0f, 4, y * 5.0f + 5.0f ) ) );
	for ( int y = 0; y < N; ++y ) for ( int x = 0; x < N; ++x ) {
		if ( x + 1 < N ) map.link( ids[y * N + x], ids[y * N + x + 1], { x * 5.0f + 5.0f, 2, y * 5.0f + 2.5f }, 1.2f );
		if ( y + 1 < N ) map.link( ids[y * N + x], ids[( y + 1 ) * N + x], { x * 5.0f + 2.5f, 2, y * 5.0f + 5.0f }, 1.2f );
	}
	uf::stl::vector<Score> view;
	scoreByView( map, { at( 2.5f, 2, 2.5f ) }, 1000.0f, view );
	EXPECT_GT( view.size(), size_t(20) );
	EXPECT_FLOAT_EQ( valueOf( view, ids[0] ), 0.0f );
	// what is along the line of the first portals is seen, and the room that is nearest is the nearest
	EXPECT_TRUE( valueOf( view, ids[1] ) >= 0.0f ); EXPECT_TRUE( valueOf( view, ids[N] ) >= 0.0f );
	EXPECT_TRUE( valueOf( view, ids[1] ) < valueOf( view, ids[3] ) );
})

TEST(Region_ByPvsWhatIsSeenFromTheRegionsThatHaveTheViewpointIsScoredByHowFarItIs, {
	Map map;
	const Id a = map.add( box( 0, 0, 0, 10, 10, 10 ) ), b = map.add( box( 5, 0, 0, 15, 10, 10 ) );
	const Id c = map.add( box( 40, 0, 0, 50, 10, 10 ) ), d = map.add( box( 100, 0, 0, 110, 10, 10 ) ), e = map.add( box( 200, 0, 0, 210, 10, 10 ) );
	map.see( a, c ); map.see( b, d ); map.see( c, a );
	map.see( a, c ); // again: once
	EXPECT_EQ( map.visible( a ).size(), size_t(1) );
	uf::stl::vector<Score> out;
	scoreByPvs( map, { at( 2, 5, 5 ) }, 1000.0f, out );
	EXPECT_EQ( out.size(), size_t(2) ); // a, and c that it sees
	EXPECT_FLOAT_EQ( valueOf( out, a ), 0.0f ); EXPECT_FLOAT_EQ( valueOf( out, c ), 38.0f ); EXPECT_FLOAT_EQ( valueOf( out, b ), -1.0f );
	// in two regions: what either sees (the safe side)
	scoreByPvs( map, { at( 7, 5, 5 ) }, 1000.0f, out );
	EXPECT_EQ( out.size(), size_t(4) ); // a, b, c, d
	EXPECT_FLOAT_EQ( valueOf( out, a ), 0.0f ); EXPECT_FLOAT_EQ( valueOf( out, b ), 0.0f );
	EXPECT_FLOAT_EQ( valueOf( out, c ), 33.0f ); EXPECT_FLOAT_EQ( valueOf( out, d ), 93.0f );
	EXPECT_FLOAT_EQ( valueOf( out, e ), -1.0f );
	// within a distance: what is seen from farther is not wanted
	scoreByPvs( map, { at( 7, 5, 5 ) }, 50.0f, out );
	EXPECT_EQ( out.size(), size_t(3) ); EXPECT_FLOAT_EQ( valueOf( out, d ), -1.0f );
	// a viewpoint that is in none is in the nearest that is near enough, or in none
	scoreByPvs( map, { at( 21, 5, 5 ) }, 1000.0f, out, 2.0f ); EXPECT_TRUE( out.empty() );
	scoreByPvs( map, { at( 16, 5, 5 ) }, 1000.0f, out, 2.0f ); EXPECT_FLOAT_EQ( valueOf( out, b ), 0.0f );
	Map blind; blind.add( box( 0, 0, 0, 1, 1, 1 ) );
	scoreByPvs( blind, { at( 0.5f, 0.5f, 0.5f ) }, 10.0f, out ); EXPECT_EQ( out.size(), size_t(1) );
	scoreByPvs( map, {}, 10.0f, out ); EXPECT_TRUE( out.empty() );
})

TEST(Region_TwoSetsOfScoresAreMergedAtTheLowerOfEachRegionsValues, {
	uf::stl::vector<Score> out;
	mergeScores( scores( { { 1, 5.0f }, { 2, 10.0f } } ), scores( { { 2, 2.0f }, { 3, 4.0f } } ), 2.5f, out );
	EXPECT_EQ( out.size(), size_t(3) );
	EXPECT_FLOAT_EQ( valueOf( out, 1 ), 5.0f );
	EXPECT_FLOAT_EQ( valueOf( out, 2 ), 5.0f ); // 2.0 x 2.5 is under 10
	EXPECT_FLOAT_EQ( valueOf( out, 3 ), 10.0f );
	mergeScores( {}, {}, 1.0f, out );
	EXPECT_TRUE( out.empty() );
})

// The regions that a graph says it has (`test RegionGraph`)
namespace {
	// a node's region as its importer gives it (read when it is described: uf::graph::describe)
	void say( uf::graph::ImportContext& import, const pod::Node& node, const char* json ) {
		ext::json::Value keys;
		ext::json::decode( keys["region"], uf::stl::string( json ) );
		uf::graph::describeKeys( import, (int32_t) ( &node - import.model->nodes.data() ), keys );
	}
	// an instance of what an import made, on a root of its own (what the regions are read from)
	void rooted( uf::graph::ImportContext& import, uf::Object& root ) { root.getComponent<uf::graph::Instance>().model = import.model; }
}

TEST(RegionGraph_TheNodesThatSayRegionAreRegionsAndTheNodesBelowThemAreTheirMembers, {
	uf::graph::ImportContext graph;
	uf::Object root;
	auto& model = uf::graph::ownModel( graph );
	model.nodes.resize( 8 );
	model.nodes[0].children = { 3, 4 };
	model.nodes[4].children = { 6 };
	model.nodes[1].children = { 5 };
	model.nodes[3].children = { 7 };
	say( graph, model.nodes[0], R"({"id": 10, "bounds": [[0,0,0],[10,4,10]], "portals": [{"to": 20, "at": [10,2,5], "radius": 1.25}]})" );
	say( graph, model.nodes[1], R"({"id": 20, "bounds": [[10,0,0],[20,4,10]], "portals": [{"to": 99}]})" ); // 99 is not a region
	say( graph, model.nodes[7], R"({"id": 30, "anchor": [5, 1, 5]})" ); // a region of its own, with no box
	say( graph, model.nodes[2], R"({"id": 40})" ); // no box and no anchor: not a region
	uf::graph::describe( graph );
	::rooted( graph, root );

	uf::region::GraphRegions regions;
	EXPECT_EQ( uf::region::fromGraph( root, regions ), size_t(3) );
	using uf::region::Id; using uf::region::NONE;
	const Id a = regions.map.find( 10 ), b = regions.map.find( 20 ), c = regions.map.find( 30 );
	EXPECT_TRUE( a != NONE ); EXPECT_TRUE( b != NONE ); EXPECT_TRUE( c != NONE );
	EXPECT_EQ( regions.map.find( 40 ), NONE );
	EXPECT_EQ( regions.node[a], 0 ); EXPECT_EQ( regions.node[b], 1 );
	EXPECT_TRUE( regions.map.at( a ).bounds.valid );
	EXPECT_FALSE( regions.map.at( c ).bounds.valid );
	EXPECT_FLOAT_EQ( regions.map.at( c ).anchor.x, 5.0f );

	// who is in what: the nearest region above a node
	EXPECT_EQ( regions.regionOf[3], a ); EXPECT_EQ( regions.regionOf[4], a ); EXPECT_EQ( regions.regionOf[6], a );
	EXPECT_EQ( regions.regionOf[5], b );
	EXPECT_EQ( regions.regionOf[7], c );
	EXPECT_EQ( regions.regionOf[2], NONE );
	EXPECT_EQ( regions.regionOf[0], a ); // a region node is in the region it is
	EXPECT_EQ( regions.members[a].size(), size_t(3) ); // 3, 4, 6
	EXPECT_EQ( regions.members[a][0], 3 ); EXPECT_EQ( regions.members[a][2], 6 );
	EXPECT_EQ( regions.members[b].size(), size_t(1) );
	EXPECT_EQ( regions.members[c].size(), size_t(0) );

	// the portal that one side said is both ways, where it was said, and the one to nothing is counted
	EXPECT_EQ( regions.map.neighbours( a ).size(), size_t(1) );
	EXPECT_EQ( regions.map.neighbours( a )[0], b );
	EXPECT_EQ( regions.map.neighbours( b )[0], a );
	EXPECT_FLOAT_EQ( regions.map.portals( b )[0].x, 10.0f );
	EXPECT_FLOAT_EQ( regions.map.radii( a )[0], 1.25f ); EXPECT_FLOAT_EQ( regions.map.radii( b )[0], 1.25f );
	EXPECT_EQ( regions.unresolved, size_t(1) );

	// reading again is not adding to
	EXPECT_EQ( uf::region::fromGraph( root, regions ), size_t(3) );
	EXPECT_EQ( regions.map.neighbours( a ).size(), size_t(1) );
})

TEST(RegionGraph_ARegionThatTheGraphListsHasNoNodeAndTheNodesThatSayTheyAreInItAreItsMembers, {
	uf::graph::ImportContext graph;
	uf::Object root;
	auto& model = uf::graph::ownModel( graph );
	model.nodes.resize( 6 );
	ext::json::Value listed;
	ext::json::decode( listed, uf::stl::string( R"([
		{"id": 0, "bounded": true, "min": [0,0,0], "max": [10,4,10], "visible": [[0, 2]]},
		{"id": 1, "bounded": true, "min": [10,0,0], "max": [20,4,10], "visible": [[0, 0], [2, 2]]},
		{"id": 2, "bounded": true, "min": [20,0,0], "max": [30,4,10]},
		{"id": 2, "bounded": true, "min": [90,0,0], "max": [91,4,10]},
		{"id": 7} ])" ) );
	uf::property::codecOf<uf::stl::vector<uf::region::Outline>>().read( &graph.regions, listed ); // (as an importer lists them)
	model.nodes[0].children = { 3 };
	auto& in = graph.in;
	in.emplace_back( 1, 0 );
	in.emplace_back( 2, 1 );
	in.emplace_back( 0, 2 ); // and what is below it: 3
	in.emplace_back( 4, 99 ); // a region that is not there
	uf::graph::describe( graph );
	::rooted( graph, root );
	uf::region::GraphRegions regions;
	EXPECT_EQ( uf::region::fromGraph( root, regions ), size_t(3) );
	using uf::region::Id; using uf::region::NONE;
	const Id a = regions.map.find( 0 ), b = regions.map.find( 1 ), c = regions.map.find( 2 );
	EXPECT_TRUE( a != NONE && b != NONE && c != NONE );
	EXPECT_EQ( regions.node[a], -1 ); EXPECT_EQ( regions.node[c], -1 );
	EXPECT_FLOAT_EQ( regions.map.at( c ).bounds.lo.x, 20.0f );
	EXPECT_EQ( regions.members[a].size(), size_t(1) ); EXPECT_EQ( regions.members[a][0], 1 );
	EXPECT_EQ( regions.members[b].size(), size_t(1) ); EXPECT_EQ( regions.members[b][0], 2 );
	EXPECT_EQ( regions.members[c].size(), size_t(2) ); // 0 and the child of it, 3
	EXPECT_EQ( regions.regionOf[0], c ); EXPECT_EQ( regions.regionOf[3], c );
	EXPECT_EQ( regions.regionOf[4], NONE ); EXPECT_EQ( regions.regionOf[5], NONE );
	// what each sees, by its runs, once each
	EXPECT_EQ( regions.map.visible( a ).size(), size_t(3) ); EXPECT_EQ( regions.map.visible( b ).size(), size_t(2) ); EXPECT_EQ( regions.map.visible( c ).size(), size_t(0) );
	EXPECT_TRUE( std::find( regions.map.visible( b ).begin(), regions.map.visible( b ).end(), c ) != regions.map.visible( b ).end() );
	EXPECT_EQ( regions.map.neighbours( a ).size(), size_t(0) ); // no portals: they are not what a BSP says
	EXPECT_EQ( uf::region::fromGraph( root, regions ), size_t(3) );
	EXPECT_EQ( regions.map.visible( a ).size(), size_t(3) ); // reading again is not adding to
})

TEST(RegionGraph_ABoxGivenTheWrongWayAboutIsTheSameBoxAndTwoNodesOfOneIdAreOneRegion, {
	uf::graph::ImportContext graph;
	uf::Object root;
	auto& model = uf::graph::ownModel( graph );
	model.nodes.resize( 2 );
	say( graph, model.nodes[0], R"({"id": 1, "bounds": [[10,4,10],[0,0,0]]})" );
	say( graph, model.nodes[1], R"({"id": 1, "bounds": [[50,0,0],[60,4,10]]})" );
	uf::graph::describe( graph );
	::rooted( graph, root );
	uf::region::GraphRegions regions;
	EXPECT_EQ( uf::region::fromGraph( root, regions ), size_t(1) );
	EXPECT_FLOAT_EQ( regions.map.at( 0 ).bounds.lo.x, 0.0f );
	EXPECT_FLOAT_EQ( regions.map.at( 0 ).bounds.hi.x, 10.0f );
	EXPECT_EQ( regions.node[0], 0 ); // the first
	uf::Object none; // (roots no instance)
	EXPECT_EQ( uf::region::fromGraph( none, regions ), size_t(0) );
})
