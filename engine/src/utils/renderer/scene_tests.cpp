// the renderer's indirection: object slots, rows laid out by mesh, joints, what moved (`test RendererScene`)
#include <limen/utils/renderer/scene.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/tests/tests.h>

#include <algorithm>
#include <cstring>
#include <deque>

namespace {
	using limen::renderer::ObjectId;
	using limen::renderer::MeshId;
	using limen::renderer::SceneArrays;

	// a scene and meshes to place objects of, registered only: no graphic is created
	struct Bench {
		limen::renderer::SceneId scene = limen::renderer::createScene();
		std::deque<limen::Mesh> meshes;
		limen::stl::vector<MeshId> ids;
		~Bench() { limen::renderer::destroyScene( scene ); for ( auto id : ids ) limen::renderer::destroyMesh( id ); }
		// a mesh of `draws` draws, told apart by its mark: its commands' indexID is mark * 100 + the draw, with 3 * ( draw + 1 ) indices
		MeshId mesh( uint32_t mark, size_t draws ) {
			meshes.emplace_back();
			const auto id = limen::renderer::registerMesh( meshes.back() );
			ids.emplace_back( id );
			give( id, mark, draws );
			return id;
		}
		void give( MeshId id, uint32_t mark, size_t draws, uint32_t material = 0 ) {
			limen::stl::vector<pod::Primitive> list( draws );
			for ( uint32_t d = 0; d < draws; ++d ) {
				list[d].drawCommand.indices = 3 * ( d + 1 );
				list[d].drawCommand.indexID = mark * 100 + d;
				list[d].instance.primitiveID = d;
				list[d].instance.materialID = material;
			}
			limen::renderer::setDraws( scene, id, list );
		}
		// an object of a mesh, told apart by its colour's red
		ObjectId object( MeshId mesh, float red, uint32_t joints = 0, bool still = false ) {
			const auto id = limen::renderer::addObject( scene, mesh, joints, still );
			pod::Instance::Object value;
			value.color = { red, 0, 0, 1 };
			limen::renderer::setObject( id, value );
			return id;
		}
		SceneArrays update() { limen::renderer::updateScene( scene ); return limen::renderer::sceneArrays( scene ); }
	};

	// a mesh's draw among the flat commands, -1 none
	int32_t drawOf( const SceneArrays& a, uint32_t mark, uint32_t draw ) {
		for ( size_t i = 0; i < a.drawCommands.size(); ++i ) if ( a.drawCommands[i].indexID == mark * 100 + draw && a.drawCommands[i].indices == 3 * ( draw + 1 ) ) return (int32_t) i;
		return -1;
	}
	uint32_t row0Of( const SceneArrays& a, uint32_t mark ) { const int32_t at = drawOf( a, mark, 0 ); return at < 0 ? ~0u : a.drawCommands[at].instanceID; }
	int32_t slotOf( const SceneArrays& a, float red ) {
		for ( size_t i = 0; i < a.objects.size(); ++i ) if ( a.objects[i].color.x == red ) return (int32_t) i;
		return -1;
	}

	// what was put in a mesh: its draws, and the reds of its shown objects in the order they were added
	struct Put { uint32_t mark = 0; size_t draws = 0; limen::stl::vector<float> reds; };
	// what is not as was put ("" when all is): each mesh's draws one after another, its rows where its commands say, of its objects in order, no rows shared
	limen::stl::string problem( const SceneArrays& a, const limen::stl::vector<Put>& puts ) {
		limen::stl::vector<std::pair<uint32_t, uint32_t>> taken;
		for ( const auto& put : puts ) {
			const auto name = std::to_string( put.mark );
			const int32_t first = drawOf( a, put.mark, 0 );
			if ( first < 0 ) return limen::stl::string( "no draws of " ) + name.c_str();
			const uint32_t count = (uint32_t) put.reds.size(), row0 = a.drawCommands[first].instanceID;
			for ( uint32_t d = 0; d < put.draws; ++d ) {
				const int32_t at = drawOf( a, put.mark, d );
				if ( at != first + (int32_t) d ) return limen::stl::string( "draws apart of " ) + name.c_str();
				const auto& command = a.drawCommands[at];
				if ( command.instances != count || command.total != count ) return limen::stl::string( "count of " ) + name.c_str();
				if ( command.instanceID != row0 + d * count ) return limen::stl::string( "rows of " ) + name.c_str();
				for ( uint32_t i = 0; i < count; ++i ) {
					const uint32_t row = command.instanceID + i;
					if ( row >= a.instances.size() ) return limen::stl::string( "past the rows: " ) + name.c_str();
					const auto& instance = a.instances[row];
					if ( (int32_t) instance.objectID != slotOf( a, put.reds[i] ) || instance.primitiveID != d ) return limen::stl::string( "row of " ) + name.c_str();
				}
				if ( count ) taken.emplace_back( command.instanceID, command.instanceID + count );
			}
		}
		std::sort( taken.begin(), taken.end() );
		for ( size_t i = 1; i < taken.size(); ++i ) if ( taken[i].first < taken[i - 1].second ) return "rows shared";
		return "";
	}
}

TEST(RendererScene_EachMeshHasARoomOneAfterAnotherAndItsRowsAreWhereItsCommandsSay, {
	Bench bench;
	const auto a = bench.mesh( 1, 2 ), b = bench.mesh( 2, 1 ), c = bench.mesh( 3, 3 );
	Put pa{ 1, 2 }, pb{ 2, 1 }, pc{ 3, 3 };
	for ( float red : { 10.0f, 11.0f, 12.0f } ) { bench.object( a, red ); pa.reds.emplace_back( red ); }
	bench.object( b, 20.0f ); pb.reds.emplace_back( 20.0f );
	for ( float red : { 30.0f, 31.0f } ) { bench.object( c, red ); pc.reds.emplace_back( red ); }
	const auto arrays = bench.update();
	EXPECT_EQ( problem( arrays, { pa, pb, pc } ), limen::stl::string( "" ) );
	EXPECT_EQ( row0Of( arrays, 1 ), 0u );
	EXPECT_EQ( row0Of( arrays, 2 ), 6u );
	EXPECT_EQ( row0Of( arrays, 3 ), 7u );
	EXPECT_EQ( drawOf( arrays, 3, 0 ), 3 );
	EXPECT_EQ( arrays.instances.size(), size_t(13) );
	EXPECT_EQ( arrays.drawCommands.size(), size_t(6) );
	EXPECT_EQ( arrays.drawCommands[1].instanceID, 3u );
	EXPECT_EQ( arrays.instances[4].primitiveID, 1u );
	EXPECT_EQ( (int32_t) arrays.instances[4].objectID, slotOf( arrays, 11.0f ) );
})

TEST(RendererScene_WhatChangesInsideTheRoomOfAMeshMovesNothingAfterIt, {
	Bench bench;
	const auto a = bench.mesh( 1, 2 ), b = bench.mesh( 2, 1 );
	Put pa{ 1, 2 }, pb{ 2, 1 };
	limen::stl::vector<ObjectId> objects;
	for ( float red : { 10.0f, 11.0f, 12.0f } ) { objects.emplace_back( bench.object( a, red ) ); pa.reds.emplace_back( red ); }
	for ( float red : { 20.0f, 21.0f } ) { bench.object( b, red ); pb.reds.emplace_back( red ); }
	auto arrays = bench.update();
	const auto roomOfB = row0Of( arrays, 2 );
	// an object less
	limen::renderer::removeObject( objects[1] );
	pa.reds = { 10.0f, 12.0f };
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { pa, pb } ), limen::stl::string( "" ) );
	EXPECT_EQ( row0Of( arrays, 2 ), roomOfB );
	// and one more again, as many as it had room for
	bench.object( a, 13.0f ); pa.reds.emplace_back( 13.0f );
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { pa, pb } ), limen::stl::string( "" ) );
	EXPECT_EQ( row0Of( arrays, 2 ), roomOfB );
})

TEST(RendererScene_AMeshThatGoesLeavesItsRoomAndANewOneTakesItWithoutMovingAnything, {
	Bench bench;
	const auto a = bench.mesh( 1, 2 ), b = bench.mesh( 2, 1 ), c = bench.mesh( 3, 1 );
	Put pb{ 2, 1, { 20.0f, 21.0f } }, pc{ 3, 1, { 30.0f } };
	limen::stl::vector<ObjectId> objects;
	for ( float red : { 10.0f, 11.0f, 12.0f } ) objects.emplace_back( bench.object( a, red ) );
	for ( float red : pb.reds ) bench.object( b, red );
	bench.object( c, 30.0f );
	auto arrays = bench.update();
	const auto roomOfB = row0Of( arrays, 2 ), roomOfC = row0Of( arrays, 3 );
	for ( auto id : objects ) limen::renderer::removeObject( id );
	limen::renderer::destroyMesh( a );
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { pb, pc } ), limen::stl::string( "" ) );
	EXPECT_EQ( drawOf( arrays, 1, 0 ), -1 );
	EXPECT_EQ( row0Of( arrays, 2 ), roomOfB );
	EXPECT_EQ( row0Of( arrays, 3 ), roomOfC );
	// another that is no larger takes its room
	const auto d = bench.mesh( 4, 2 );
	Put pd{ 4, 2, { 40.0f, 41.0f } };
	for ( float red : pd.reds ) bench.object( d, red );
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { pb, pc, pd } ), limen::stl::string( "" ) );
	EXPECT_EQ( row0Of( arrays, 4 ), 0u );
	EXPECT_EQ( drawOf( arrays, 4, 0 ), 0 );
	EXPECT_EQ( row0Of( arrays, 2 ), roomOfB );
	EXPECT_EQ( row0Of( arrays, 3 ), roomOfC );
	EXPECT_EQ( arrays.instances.size(), size_t(9) );
})

TEST(RendererScene_AMeshThatGrowsPastItsRoomHasMoreAndMovesTheOnesAfterIt, {
	Bench bench;
	const auto a = bench.mesh( 1, 2 ), b = bench.mesh( 2, 1 );
	Put pa{ 1, 2 }, pb{ 2, 1, { 200.0f, 201.0f } }; // (apart from a's reds, which count up from 10)
	float red = 10.0f;
	const auto add = [&]( size_t n ) { for ( size_t i = 0; i < n; ++i ) { bench.object( a, red ); pa.reds.emplace_back( red ); red += 1.0f; } };
	add( 3 );
	for ( float r : pb.reds ) bench.object( b, r );
	auto arrays = bench.update();
	EXPECT_EQ( row0Of( arrays, 2 ), 6u );
	add( 5 ); // 16 rows: past its 6
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { pa, pb } ), limen::stl::string( "" ) );
	EXPECT_EQ( row0Of( arrays, 2 ), 16u );
	add( 1 ); // 18: half again as much
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { pa, pb } ), limen::stl::string( "" ) );
	EXPECT_EQ( row0Of( arrays, 2 ), 24u );
	for ( int i = 0; i < 3; ++i ) {
		add( 1 );
		arrays = bench.update();
		EXPECT_EQ( problem( arrays, { pa, pb } ), limen::stl::string( "" ) );
		EXPECT_EQ( row0Of( arrays, 2 ), 24u );
	}
})

TEST(RendererScene_DrawsGivenAgainAreLaidOutAgainInTheirRoom, {
	Bench bench;
	const auto a = bench.mesh( 1, 2 ), b = bench.mesh( 2, 1 );
	bench.object( a, 10.0f ); bench.object( a, 11.0f ); bench.object( b, 20.0f );
	auto arrays = bench.update();
	const auto roomOfA = row0Of( arrays, 1 ), roomOfB = row0Of( arrays, 2 );
	bench.give( a, 1, 2, 5 );
	arrays = bench.update();
	EXPECT_EQ( row0Of( arrays, 1 ), roomOfA );
	EXPECT_EQ( row0Of( arrays, 2 ), roomOfB );
	for ( uint32_t row = roomOfA; row < roomOfA + 4 && row < arrays.instances.size(); ++row ) EXPECT_EQ( arrays.instances[row].materialID, 5u );
	EXPECT_EQ( arrays.instances[roomOfB].materialID, 0u );
})

TEST(RendererScene_WhatIsLaidOutIsWhatWasPutWhateverCameAndWent, {
	Bench bench;
	struct Expected { MeshId mesh = 0; size_t draws = 0; limen::stl::vector<std::pair<ObjectId, float>> objects; limen::stl::unordered_map<ObjectId, bool> hidden; };
	limen::stl::vector<Expected> expected( 6 );
	for ( size_t k = 0; k < expected.size(); ++k ) expected[k].draws = 1 + k % 3;
	uint32_t seed = 20261219;
	const auto next = [&]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
	float red = 10.0f;
	for ( int step = 0; step < 300; ++step ) {
		auto& k = expected[next() % expected.size()];
		const uint32_t mark = uint32_t( &k - expected.data() ) + 1;
		switch ( next() % 5 ) {
			case 0: case 1: // an object
				if ( !k.mesh ) k.mesh = bench.mesh( mark, k.draws );
				k.objects.emplace_back( bench.object( k.mesh, red ), red );
				red += 1.0f;
			break;
			case 2: // one less
				if ( !k.objects.empty() ) {
					const size_t at = next() % k.objects.size();
					limen::renderer::removeObject( k.objects[at].first );
					k.hidden.erase( k.objects[at].first );
					k.objects.erase( k.objects.begin() + at );
				}
			break;
			case 3: // hidden or shown
				if ( !k.objects.empty() ) {
					const auto id = k.objects[next() % k.objects.size()].first;
					const bool hidden = !k.hidden[id];
					limen::renderer::setHidden( id, hidden );
					k.hidden[id] = hidden;
				}
			break;
			case 4: // gone
				if ( k.mesh ) {
					for ( auto& [ id, r ] : k.objects ) limen::renderer::removeObject( id );
					limen::renderer::destroyMesh( k.mesh );
					k.mesh = 0; k.objects.clear(); k.hidden.clear();
				}
			break;
		}
		const auto arrays = bench.update();
		limen::stl::vector<Put> puts;
		for ( size_t i = 0; i < expected.size(); ++i ) {
			if ( !expected[i].mesh ) continue;
			auto& put = puts.emplace_back();
			put.mark = uint32_t( i ) + 1; put.draws = expected[i].draws;
			for ( auto& [ id, r ] : expected[i].objects ) if ( !expected[i].hidden[id] ) put.reds.emplace_back( r );
		}
		const auto found = problem( arrays, puts );
		EXPECT_EQ( found, limen::stl::string( "" ) );
		if ( !found.empty() ) break;
	}
})

TEST(RendererScene_AnObjectIsPutWhereTheOneThatWasRemovedWas, {
	Bench bench;
	const auto mesh = bench.mesh( 1, 1 );
	limen::stl::vector<ObjectId> objects;
	for ( float red : { 10.0f, 11.0f, 12.0f, 13.0f } ) objects.emplace_back( bench.object( mesh, red ) );
	auto arrays = bench.update();
	for ( int i = 0; i < 4; ++i ) EXPECT_EQ( slotOf( arrays, 10.0f + i ), i );
	limen::renderer::removeObject( objects[1] );
	arrays = bench.update();
	EXPECT_EQ( arrays.objects.size(), size_t(4) );
	EXPECT_EQ( slotOf( arrays, 11.0f ), -1 );
	EXPECT_EQ( slotOf( arrays, 12.0f ), 2 );
	// what was given back is the next, and after it the end
	bench.object( mesh, 20.0f );
	bench.object( mesh, 21.0f );
	arrays = bench.update();
	EXPECT_EQ( slotOf( arrays, 20.0f ), 1 );
	EXPECT_EQ( slotOf( arrays, 21.0f ), 4 );
	EXPECT_EQ( arrays.objects.size(), size_t(5) );
	// an id that was removed names nothing, whatever took its slot
	limen::renderer::removeObject( objects[1] );
	limen::renderer::setHidden( objects[1], true );
	EXPECT_FALSE( limen::renderer::isHidden( objects[1] ) );
	arrays = bench.update();
	EXPECT_EQ( slotOf( arrays, 20.0f ), 1 );
})

TEST(RendererScene_ARemovedObjectsSlotIsAnEmptyOneNoRowNames, {
	Bench bench;
	const auto mesh = bench.mesh( 1, 2 );
	limen::stl::vector<ObjectId> objects;
	for ( float red : { 10.0f, 11.0f, 12.0f } ) objects.emplace_back( bench.object( mesh, red ) );
	auto arrays = bench.update();
	const int32_t slot = slotOf( arrays, 11.0f );
	limen::renderer::removeObject( objects[1] );
	arrays = bench.update();
	static const pod::Instance::Object empty = {};
	EXPECT_TRUE( slot >= 0 && slot < (int32_t) arrays.objects.size() && std::memcmp( &arrays.objects[slot], &empty, sizeof(empty) ) == 0 );
	EXPECT_EQ( problem( arrays, { Put{ 1, 2, { 10.0f, 12.0f } } } ), limen::stl::string( "" ) );
})

TEST(RendererScene_TheJointsAfterARemovedObjectStayWhereTheyWereAndItsRoomIsKept, {
	Bench bench;
	const auto mesh = bench.mesh( 1, 1 );
	const auto a = bench.object( mesh, 10.0f, 3 ), b = bench.object( mesh, 11.0f, 2 ), c = bench.object( mesh, 12.0f, 4 );
	auto arrays = bench.update();
	const auto jointOf = [&]( const SceneArrays& s, float red ) -> int32_t { for ( const auto& row : s.instances ) if ( (int32_t) row.objectID == slotOf( s, red ) ) return row.jointID; return -2; };
	EXPECT_EQ( jointOf( arrays, 10.0f ), 0 ); EXPECT_EQ( jointOf( arrays, 11.0f ), 3 ); EXPECT_EQ( jointOf( arrays, 12.0f ), 5 );
	EXPECT_EQ( arrays.joints.size(), size_t(9) );
	// its own, written where its room is
	limen::stl::vector<pod::Matrix4f> joints( 4, limen::matrix::identity() );
	joints[2][12] = 7.0f;
	limen::renderer::setJoints( c, joints.data(), joints.size() );
	limen::renderer::removeObject( b );
	arrays = bench.update();
	EXPECT_EQ( jointOf( arrays, 12.0f ), 5 );
	EXPECT_EQ( arrays.joints.size(), size_t(9) );
	EXPECT_TRUE( arrays.joints.size() == 9 && arrays.joints[7][12] == 7.0f );
	// a room as big is taken, a smaller one is not
	bench.object( mesh, 13.0f, 1 );
	bench.object( mesh, 14.0f, 2 );
	arrays = bench.update();
	EXPECT_EQ( jointOf( arrays, 13.0f ), 9 );
	EXPECT_EQ( jointOf( arrays, 14.0f ), 3 );
	EXPECT_EQ( arrays.joints.size(), size_t(10) );
	(void) a;
})

#if !LIMEN_ENV_DREAMCAST
TEST(RendererScene_AnObjectsVertexLightIsWhereItsObjectSaysThroughWhatItIsGivenAndItsRoomIsKept, {
	Bench bench;
	const auto a = bench.mesh( 1, 1 );
	const auto one = bench.object( a, 10.0f ), two = bench.object( a, 11.0f );
	const uint32_t first[3] = { 1, 2, 3 }, second[2] = { 4, 5 };
	limen::renderer::setVertexLight( one, first, 3 );
	limen::renderer::setVertexLight( two, second, 2 );
	auto arrays = bench.update();
	const int32_t at = arrays.objects[slotOf( arrays, 10.0f )].vertexLight, at2 = arrays.objects[slotOf( arrays, 11.0f )].vertexLight;
	EXPECT_TRUE( at >= 0 && at2 >= 0 && at != at2 );
	if ( at >= 0 && at + 3 <= (int32_t) arrays.vertexLights.size() ) EXPECT_TRUE( arrays.vertexLights[at] == 1 && arrays.vertexLights[at + 2] == 3 );
	if ( at2 >= 0 && at2 + 2 <= (int32_t) arrays.vertexLights.size() ) EXPECT_TRUE( arrays.vertexLights[at2 + 1] == 5 );
	// what its drawable gives it again (its place, its colour) keeps where its light is: the renderer's
	pod::Instance::Object value; value.color = { 10.0f, 0, 0, 1 }; value.model = limen::matrix::translate( limen::matrix::identity(), pod::Vector3f{ 1, 2, 3 } );
	limen::renderer::setObject( one, value );
	arrays = bench.update();
	EXPECT_EQ( arrays.objects[slotOf( arrays, 10.0f )].vertexLight, at );
	// gone, its room is the next of its size's
	limen::renderer::removeObject( one );
	const auto three = bench.object( a, 12.0f );
	const uint32_t third[3] = { 7, 8, 9 };
	limen::renderer::setVertexLight( three, third, 3 );
	arrays = bench.update();
	EXPECT_EQ( arrays.objects[slotOf( arrays, 12.0f )].vertexLight, at );
	EXPECT_EQ( arrays.objects[slotOf( arrays, 11.0f )].vertexLight, at2 );
	if ( at >= 0 && at < (int32_t) arrays.vertexLights.size() ) EXPECT_EQ( arrays.vertexLights[at], 7u );
	// an object without any has none
	const auto four = bench.object( a, 13.0f );
	arrays = bench.update();
	EXPECT_EQ( arrays.objects[slotOf( arrays, 13.0f )].vertexLight, -1 );
	(void) four;
})
#endif

TEST(RendererScene_AHiddenObjectIsLeftOutOfItsMeshsRowsAndPutBackWhereItWas, {
	Bench bench;
	const auto a = bench.mesh( 1, 2 ), b = bench.mesh( 2, 1 );
	limen::stl::vector<ObjectId> objects;
	for ( float red : { 10.0f, 11.0f, 12.0f } ) objects.emplace_back( bench.object( a, red ) );
	bench.object( b, 20.0f );
	auto arrays = bench.update();
	const auto commandOfB = arrays.drawCommands[drawOf( arrays, 2, 0 )];
	const auto roomOfA = row0Of( arrays, 1 );
	limen::renderer::setHidden( objects[1], true );
	EXPECT_TRUE( limen::renderer::isHidden( objects[1] ) );
	EXPECT_FALSE( limen::renderer::isHidden( objects[0] ) );
	EXPECT_EQ( limen::renderer::hiddenObjects( bench.scene ), size_t(1) );
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { Put{ 1, 2, { 10.0f, 12.0f } } } ), limen::stl::string( "" ) );
	EXPECT_EQ( row0Of( arrays, 1 ), roomOfA );
	// what is of its room that is not filled any more is dead
	static const pod::Instance dead = {};
	EXPECT_TRUE( roomOfA + 5 < arrays.instances.size() && std::memcmp( &arrays.instances[roomOfA + 4], &dead, sizeof(dead) ) == 0 && std::memcmp( &arrays.instances[roomOfA + 5], &dead, sizeof(dead) ) == 0 );
	// what is after does not move or change
	EXPECT_EQ( std::memcmp( &arrays.drawCommands[drawOf( arrays, 2, 0 )], &commandOfB, sizeof(commandOfB) ), 0 );
	// every one hidden: nothing drawn
	limen::renderer::setHidden( objects[0], true ); limen::renderer::setHidden( objects[2], true );
	arrays = bench.update();
	EXPECT_EQ( arrays.drawCommands[drawOf( arrays, 1, 0 )].instances, 0u );
	// shown again, it is as it was
	for ( auto id : objects ) limen::renderer::setHidden( id, false );
	EXPECT_EQ( limen::renderer::hiddenObjects( bench.scene ), size_t(0) );
	arrays = bench.update();
	EXPECT_EQ( problem( arrays, { Put{ 1, 2, { 10.0f, 11.0f, 12.0f } }, Put{ 2, 1, { 20.0f } } } ), limen::stl::string( "" ) );
	EXPECT_EQ( std::memcmp( &arrays.drawCommands[drawOf( arrays, 2, 0 )], &commandOfB, sizeof(commandOfB) ), 0 );
})

// what moved last update, for what caches a picture of it (shadow maps): found where it was and where it is, everywhere when unknown
TEST(RendererScene_WhatMovedIsFoundWhereItWasAndWhereItIs, {
	Bench bench;
	const auto mesh = bench.mesh( 1, 1 );
	{
		limen::stl::vector<pod::Primitive> draws( 1 );
		draws[0].drawCommand.indices = 3; draws[0].drawCommand.indexID = 100;
		draws[0].instance.bounds.min = { -1, -1, -1 }; draws[0].instance.bounds.max = { 1, 1, 1 };
		limen::renderer::setDraws( bench.scene, mesh, draws );
	}
	const auto object = limen::renderer::addObject( bench.scene, mesh );
	pod::Instance::Object value;
	value.model = limen::matrix::translate( limen::matrix::identity(), pod::Vector3f{ 10, 0, 0 } );
	limen::renderer::setObject( object, value );
	bench.update();
	EXPECT_TRUE( limen::renderer::changedWithin( bench.scene, { 1000, 0, 0, 1 } ) ); // (laid out: all of it)
	bench.update();
	EXPECT_FALSE( limen::renderer::changedWithin( bench.scene, { 12, 0, 0, 1 } ) ); // nothing moved
	value.model = limen::matrix::translate( limen::matrix::identity(), pod::Vector3f{ -50, 0, 0 } );
	limen::renderer::setObject( object, value );
	bench.update();
	EXPECT_TRUE( limen::renderer::changedWithin( bench.scene, { 12, 0, 0, 1 } ) ); // where it was
	EXPECT_TRUE( limen::renderer::changedWithin( bench.scene, { -48, 0, 0, 1 } ) ); // where it is
	EXPECT_FALSE( limen::renderer::changedWithin( bench.scene, { -20, 0, 0, 1 } ) ); // in neither
	EXPECT_FALSE( limen::renderer::changedWithin( bench.scene, { 1000, 0, 0, 1 } ) );
	// one whose draws have no box moved: anywhere
	const auto unboxed = bench.mesh( 2, 1 );
	const auto other = limen::renderer::addObject( bench.scene, unboxed );
	bench.update();
	value.model = limen::matrix::translate( limen::matrix::identity(), pod::Vector3f{ 0, 5, 0 } );
	limen::renderer::setObject( other, value );
	bench.update();
	EXPECT_TRUE( limen::renderer::changedWithin( bench.scene, { 1000, 0, 0, 1 } ) );
})

// rows the GI voxelizes each frame: of objects that are not still, whose material stops light
TEST(RendererScene_RowsThatMoveForTheGIAreOfObjectsNotStillWhoseMaterialStopsLight, {
	Bench bench;
	pod::Material opaque, additive;
	opaque.modeAlpha = pod::Material::AlphaMode::OPAQUE;
	additive.modeAlpha = pod::Material::AlphaMode::ADDITIVE;
	limen::renderer::setMaterials( bench.scene, { opaque, additive } );
	const auto mesh = bench.mesh( 1, 2 );
	{
		limen::stl::vector<pod::Primitive> draws( 2 );
		for ( uint32_t d = 0; d < 2; ++d ) { draws[d].drawCommand.indices = 3 * ( d + 1 ); draws[d].drawCommand.indexID = 100 + d; draws[d].instance.primitiveID = d; draws[d].instance.materialID = d; }
		limen::renderer::setDraws( bench.scene, mesh, draws );
	}
	bench.object( mesh, 10.0f );
	bench.object( mesh, 11.0f, 0, true ); // still
	const auto arrays = bench.update();
	limen::stl::vector<uint32_t> rows, triangles;
	limen::renderer::dynamicRows( bench.scene, rows, triangles );
	EXPECT_EQ( rows.size(), size_t(1) );
	EXPECT_EQ( triangles.size(), size_t(1) );
	if ( rows.size() != 1 || triangles.size() != 1 ) return;
	EXPECT_TRUE( rows[0] < arrays.instances.size() && (int32_t) arrays.instances[rows[0]].objectID == slotOf( arrays, 10.0f ) && arrays.instances[rows[0]].primitiveID == 0 );
	EXPECT_EQ( triangles[0], 1u );
})

TEST(RendererScene_AnObjectsRowsReflectItsProbeWhereTheirDrawHasNoCubeMap, {
	Bench bench;
	const auto mesh = bench.mesh( 1, 2 );
	{
		limen::stl::vector<pod::Primitive> draws( 2 );
		for ( uint32_t d = 0; d < 2; ++d ) { draws[d].drawCommand.indices = 3 * ( d + 1 ); draws[d].drawCommand.indexID = 100 + d; draws[d].instance.primitiveID = d; }
		draws[1].instance.cubemapID = 7; // the draw's own
		limen::renderer::setDraws( bench.scene, mesh, draws );
	}
	const auto a = bench.object( mesh, 10.0f );
	const auto b = bench.object( mesh, 11.0f );
	limen::renderer::setProbe( a, 3 );
	auto arrays = bench.update();
	const auto rowOf = [&]( uint32_t draw, float red ) -> const pod::Instance* {
		const int32_t at = drawOf( arrays, 1, draw );
		if ( at < 0 ) return NULL;
		for ( uint32_t i = 0; i < arrays.drawCommands[at].instances; ++i ) {
			const auto& row = arrays.instances[arrays.drawCommands[at].instanceID + i];
			if ( (int32_t) row.objectID == slotOf( arrays, red ) ) return &row;
		}
		return NULL;
	};
	EXPECT_TRUE( rowOf( 0, 10.0f ) && rowOf( 0, 10.0f )->cubemapID == 3 );
	EXPECT_TRUE( rowOf( 1, 10.0f ) && rowOf( 1, 10.0f )->cubemapID == 7 );
	EXPECT_TRUE( rowOf( 0, 11.0f ) && rowOf( 0, 11.0f )->cubemapID == -1 ); // none given
	// another is laid out again
	limen::renderer::setProbe( b, 5 );
	limen::renderer::setProbe( a, -1 );
	arrays = bench.update();
	EXPECT_TRUE( rowOf( 0, 11.0f ) && rowOf( 0, 11.0f )->cubemapID == 5 );
	EXPECT_TRUE( rowOf( 0, 10.0f ) && rowOf( 0, 10.0f )->cubemapID == -1 );
})

// a ghost (what is halfway through a portal) is drawn again by the drawable of its object's mesh alone, which setPortals names for the backend; an object
// whose mesh is not drawn has no ghost (there is nothing to draw again)
TEST(RendererScene_AGhostNamesItsObjectsDrawableAndAnObjectNotDrawnHasNone, {
	Bench b;
	const auto drawn = b.mesh( 1, 1 ), undrawn = b.mesh( 2, 1 );
	const auto cube = b.object( drawn, 0.5f ), other = b.object( undrawn, 0.25f );
	static limen::renderer::ViewPortals sent;
	sent = {};
	limen::renderer::Backend table = limen::renderer::backend ? *limen::renderer::backend : limen::renderer::Backend{};
	table.addDrawable = []( limen::renderer::SceneId, MeshId, const limen::renderer::DrawState& ) -> limen::renderer::DrawableId { return 4242; };
	table.removeDrawable = []( limen::renderer::DrawableId ) {};
	table.addressesOf = NULL;
	table.setPortals = []( limen::renderer::ViewId, const limen::renderer::ViewPortals& portals ) { sent = portals; };
	const auto* live = limen::renderer::backend;
	limen::renderer::backend = &table;
	limen::renderer::drawMesh( b.scene, drawn, {} );
	limen::renderer::ViewPortals portals;
	portals.ghosts = 2;
	portals.ghost[0].object = other;
	portals.ghost[1].object = cube;
	limen::renderer::setPortals( 1, portals );
	limen::renderer::undrawMesh( drawn );
	limen::renderer::backend = live;
	EXPECT_EQ( sent.ghosts, 1u );
	EXPECT_EQ( sent.ghost[0].drawable, 4242u );
})
