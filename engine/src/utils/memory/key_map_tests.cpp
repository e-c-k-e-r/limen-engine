#include <limen/utils/memory/key_map.h>
#include <limen/utils/tests/tests.h>

namespace {
	typedef limen::stl::KeyMap<int> Ints;
	Ints numbered( std::initializer_list<const char*> names, bool reuse = true ) {
		Ints map( reuse );
		int value = 0;
		for ( auto* name : names ) map[name] = ++value;
		return map;
	}
}

TEST(KeyMap_AnErasedKeyLeavesAHoleAndTheKeysAfterItDoNotMove, {
	auto map = numbered({ "a", "b", "c" });
	const auto revision = map.revision;
	EXPECT_TRUE( map.erase( "b", -7 ) );
	EXPECT_GT( map.revision, revision );
	EXPECT_EQ( map.keys.size(), size_t(3) );
	EXPECT_EQ( map.live(), size_t(2) );
	EXPECT_EQ( map.indices["a"], size_t(0) );
	EXPECT_EQ( map.indices["c"], size_t(2) );
	EXPECT_TRUE( map.isHole( 1 ) );
	EXPECT_FALSE( map.isHole( 0 ) );
	EXPECT_EQ( map.map.count( "b" ), size_t(0) );
	const auto flat = map.flatten();
	EXPECT_EQ( flat.size(), size_t(3) );
	EXPECT_EQ( flat[0], 1 );
	EXPECT_EQ( flat[1], -7 );
	EXPECT_EQ( flat[2], 3 );
	int sum = 0;
	for ( auto& key : map.keys ) sum += map.map[key];
	EXPECT_EQ( sum, 1 - 7 + 3 );
})

TEST(KeyMap_AKeyThatIsNewTakesTheLastHoleBeforeItGoesAfterTheLastKey, {
	auto map = numbered({ "a", "b", "c" });
	map.erase( "a" ); map.erase( "c" );
	EXPECT_EQ( map.claim(), size_t(2) );
	map["d"] = 4;
	EXPECT_EQ( map.indices["d"], size_t(2) );
	map["e"] = 5;
	EXPECT_EQ( map.indices["e"], size_t(0) );
	map["f"] = 6;
	EXPECT_EQ( map.indices["f"], size_t(3) );
	EXPECT_EQ( map.keys.size(), size_t(4) );
	EXPECT_EQ( map.live(), size_t(4) );
	EXPECT_TRUE( map.holes.empty() );
	EXPECT_EQ( map.map.size(), size_t(4) );
	EXPECT_EQ( map.indices.size(), size_t(4) );
	EXPECT_EQ( map.id( "b" ), size_t(1) );
})

TEST(KeyMap_AMapThatDoesNotReuseAddsAfterTheLastKeyAndPlacesWhereItIsTold, {
	auto map = numbered({ "a", "b", "c" }, false);
	map.erase( "b" );
	map["d"] = 4;
	EXPECT_EQ( map.indices["d"], size_t(3) );
	EXPECT_TRUE( map.isHole( 1 ) );
	// the place that is next is the hole's, and a key put there is at it, not after the last
	EXPECT_EQ( map.claim(), size_t(1) );
	map.place( 1, "x" ) = 9;
	EXPECT_EQ( map.indices["x"], size_t(1) );
	EXPECT_EQ( map.keys[1], limen::stl::string( "x" ) );
	EXPECT_FALSE( map.isHole( 1 ) );
	EXPECT_TRUE( map.holes.empty() );
	// with no hole it is the one after the last
	EXPECT_EQ( map.claim(), size_t(4) );
	map.place( 4, "y" ) = 10;
	EXPECT_EQ( map.keys.size(), size_t(5) );
	EXPECT_EQ( map.map["y"], 10 );
})

TEST(KeyMap_ErasingWhatIsNotThereOrIsAHoleDoesNothing, {
	auto map = numbered({ "a", "b" });
	EXPECT_FALSE( map.erase( "z" ) );
	EXPECT_TRUE( map.erase( "a" ) );
	EXPECT_FALSE( map.erase( "a" ) );
	EXPECT_FALSE( map.erase( map.keys[0] ) ); // the key of the hole is not a name
	EXPECT_EQ( map.holes.size(), size_t(1) );
	EXPECT_TRUE( map.erase( map.keys[1] ) );
	EXPECT_EQ( map.live(), size_t(0) );
})

TEST(KeyMap_AHoleKeepsTheSizeOfWhatWasThere, {
	limen::stl::KeyMap<limen::stl::vector<float>> joints( false );
	joints["0"] = limen::stl::vector<float>( 3, 1.0f );
	joints["1"] = limen::stl::vector<float>( 2, 1.0f );
	joints["2"] = limen::stl::vector<float>( 4, 1.0f );
	joints.erase( "1", limen::stl::vector<float>( joints["1"].size(), 0.0f ) );
	size_t before2 = 0;
	for ( auto& key : joints.keys ) { if ( key == "2" ) break; before2 += joints.map[key].size(); }
	EXPECT_EQ( before2, size_t(5) );
	EXPECT_EQ( joints.flatten().size(), size_t(3) );
})

TEST(KeyMap_MergingAndImportingLeaveTheHolesOfTheOtherBehind, {
	auto from = numbered({ "a", "b", "c" });
	from.erase( "b" );
	Ints into = numbered({ "x" });
	into.import( from );
	EXPECT_EQ( into.keys.size(), size_t(3) );
	EXPECT_EQ( into.live(), size_t(3) );
	EXPECT_EQ( into.map["a"], 1 );
	EXPECT_EQ( into.map["c"], 3 );
	Ints moved = numbered({ "y" });
	moved.merge( std::move( from ) );
	EXPECT_EQ( moved.keys.size(), size_t(3) );
	EXPECT_TRUE( moved.holes.empty() );
	EXPECT_EQ( moved.map["c"], 3 );
	EXPECT_TRUE( from.keys.empty() );
})

TEST(KeyMap_ClearingForgetsTheHoles, {
	auto map = numbered({ "a", "b" });
	map.erase( "a" );
	map.clear();
	EXPECT_TRUE( map.holes.empty() );
	map["c"] = 3;
	EXPECT_EQ( map.indices["c"], size_t(0) );
})

TEST(KeyMap_AKeyThatIsPutInAgainGoesWithTheLastThatGivesItBack, {
	auto a = numbered({ "x", "y" });
	auto b = numbered({ "y", "z" });
	a.import( b );
	EXPECT_FALSE( a.unshare( "y" ) ); // one more still has it
	EXPECT_TRUE( a.unshare( "y" ) );
	// what only one put in is the one's
	EXPECT_TRUE( a.unshare( "x" ) );
	EXPECT_TRUE( a.unshare( "z" ) );
	// and what is not there has nothing to give back
	EXPECT_FALSE( a.unshare( "nothing" ) );
})

TEST(KeyMap_AMergeSharesWhatIsThereToo, {
	auto a = numbered({ "x", "y" });
	a.merge( numbered({ "y", "z" }) );
	a.merge( numbered({ "y" }) );
	EXPECT_FALSE( a.unshare( "y" ) );
	EXPECT_FALSE( a.unshare( "y" ) ); // three had it
	EXPECT_TRUE( a.unshare( "y" ) );
	EXPECT_TRUE( a.unshare( "z" ) );
})

TEST(KeyMap_TheCountOfAKeyThatWasErasedDoesNotComeBackInItsPlace, {
	auto a = numbered({ "x", "y" });
	a.import( numbered({ "y" }) );
	a.erase( "y" );
	a["n"] = 5; // takes the place of y
	EXPECT_EQ( a.indices["n"], size_t(1) );
	EXPECT_TRUE( a.unshare( "n" ) );
})

TEST(KeyMap_AMergeAndAnImportPutNewKeysInTheHolesToo, {
	auto a = numbered({ "a", "b", "c" });
	a.erase( "a" ); a.erase( "c" );
	a.merge( numbered({ "x", "y" }) );
	EXPECT_EQ( a.keys.size(), size_t(3) );
	EXPECT_EQ( a.indices["x"], size_t(2) );
	EXPECT_EQ( a.indices["y"], size_t(0) );
	EXPECT_TRUE( a.holes.empty() );
	auto b = numbered({ "a", "b", "c" }, false);
	b.erase( "a" );
	b.import( numbered({ "x" }) );
	EXPECT_EQ( b.keys.size(), size_t(4) );
	EXPECT_EQ( b.indices["x"], size_t(3) );
	EXPECT_TRUE( b.isHole( 0 ) );
})
