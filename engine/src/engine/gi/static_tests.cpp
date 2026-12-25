// the static grid of a graph follows the loaded part of its mesh, `test GiStatic`
#include <limen/engine/description/description.h>
#include <limen/engine/gi/static.h>
#include <limen/engine/scene/settings.h>
#include <limen/utils/renderer/backend.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/engine/ext.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/light/behavior.h>

#if !LIMEN_ENV_DREAMCAST
namespace {
	using Meshlet = limen::Meshlet_T<limen::graph::mesh::Base, uint32_t>;
	// 2 m square floor facing up at (x, 0, 0) as a draw of slice `slice`
	Meshlet floorOf( float x, uint32_t slice ) {
		Meshlet meshlet;
		for ( auto corner : { pod::Vector2f{ 0, 0 }, pod::Vector2f{ 2, 0 }, pod::Vector2f{ 2, 2 }, pod::Vector2f{ 0, 2 } } ) {
			auto& vertex = meshlet.vertices.emplace_back();
			vertex.position = { x + corner.x, 0, corner.y };
			vertex.normal = { 0, 1, 0 };
		}
		meshlet.indices = { 0, 2, 1, 0, 3, 2 };
		meshlet.primitive.instance.auxID = slice;
		meshlet.primitive.instance.materialID = 3;
		return meshlet;
	}
	// a floor of `n` by `n` squares of 1 m, as the one draw of the slice 1
	Meshlet gridOf( int n ) {
		Meshlet meshlet;
		for ( int z = 0; z <= n; ++z ) for ( int x = 0; x <= n; ++x ) { auto& vertex = meshlet.vertices.emplace_back(); vertex.position = { (float) x, 0, (float) z }; vertex.normal = { 0, 1, 0 }; }
		for ( int z = 0; z < n; ++z ) for ( int x = 0; x < n; ++x ) {
			const uint32_t a = z * ( n + 1 ) + x, b = a + 1, c = a + n + 1, d = c + 1;
			for ( uint32_t i : { a, d, b, a, c, d } ) meshlet.indices.emplace_back( i );
		}
		meshlet.primitive.instance.auxID = 1;
		meshlet.primitive.instance.materialID = 3;
		return meshlet;
	}
	// a world mesh in its own store, an instance of it on a root, and its grid
	struct World {
		limen::graph::ImportContext import;
		limen::Object root;
		bool was;
		World( int squares = 0 ) {
			limen::graph::storeOf( import );
			was = limen::scene::settings.gi.enabled;
			limen::scene::settings.gi.enabled = true;
			auto& built = limen::graph::ownModel( import );
			built.nodes.resize( 1 );
			limen::graph::builderOf( import, 0 ).name( "worldspawn" ); built.nodes[0].mesh = 0;
			built.meshes.emplace_back( "world" );
			auto& resources = this->resources();
			if ( squares > 0 ) resources.meshes["world"].compile( limen::stl::vector<Meshlet>{ gridOf( squares ) }, resources.primitives["world"] );
			else resources.meshes["world"].compile( limen::stl::vector<Meshlet>{ floorOf( 0, 1 ), floorOf( 40, 2 ) }, resources.primitives["world"] );
			limen::graph::describe( import );
			// the instance on its root, by hand
			auto& instance = root.getComponent<limen::graph::Instance>();
			instance.model = import.model;
			instance.hold.home = &limen::graph::storeOf( import );
			instance.hold.alive = resources.mutex;
		}
		~World() { limen::scene::settings.gi.enabled = was; }
		limen::graph::Resources& resources() { return limen::graph::ofHolder<limen::graph::Resources>( import ); }
		limen::gi::SceneGrid& grid() { return limen::graph::ofHolder<limen::gi::SceneGrid>( import ); }
		// the instance's own model, to change
		limen::graph::Model& model() { return limen::graph::ownModel( root ); }
		pod::DrawCommand* draws() { auto& mesh = resources().meshes["world"]; return (pod::DrawCommand*) mesh.buffers[mesh.indirect.attributes.front().buffer].data(); }
		size_t slices() { return grid().world ? grid().world->slices.size() : 0; }
	};
}

TEST_WHEN(GiStatic_ASliceIsAGridOfItsOwnDraws, limen::renderer::caps().gi, {
	World world;
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 2 ) );
	EXPECT_EQ( world.slices(), size_t( 2 ) );
	for ( auto& [key, slice] : world.grid().world->slices ) {
		EXPECT_EQ( slice.triangles, size_t( 2 ) );
		EXPECT_GT( slice.grid.bricks().size(), size_t( 0 ) );
		for ( const auto& brick : slice.grid.bricks() ) { EXPECT_TRUE( brick.owner == 1 || brick.owner == 2 ); } // owned by its source slice
	}
	EXPECT_TRUE( world.grid().dirty );
})

// a static world under a root placed elsewhere is voxelized where it is: the grid is sampled at world positions
TEST_WHEN(GiStatic_AWorldUnderAMovedRootIsVoxelizedWhereItIs, limen::renderer::caps().gi, {
	World world;
	world.root.getComponent<pod::Transform<>>().position = { 20, 0, 0 };
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 2 ) );
	bool there = false, here = false;
	for ( auto& [key, slice] : world.grid().world->slices ) {
		there = there || slice.grid.find( slice.grid.cellOf( { 21, 0, 1 } ) ) != NULL;
		here = here || slice.grid.find( slice.grid.cellOf( { 1, 0, 1 } ) ) != NULL;
	}
	EXPECT_TRUE( there );
	EXPECT_FALSE( here );
})

TEST_WHEN(GiStatic_WithAReachOnlyWhatIsNearTheEyeIsInTheGridAndItFollowsTheEye, limen::renderer::caps().gi, {
	World world;
	const auto was = limen::scene::settings.gi.reach;
	limen::scene::settings.gi.reach = 10.0f;
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 0 ) ); // the eye is unknown: nothing is built
	EXPECT_EQ( world.slices(), size_t( 0 ) );
	// eye at the first floor, the floor 40 m away is out of reach
	EXPECT_EQ( limen::gi::follow( world.root, { 1, 1, 1 } ), size_t( 2 ) );
	size_t near = 0, far = 0;
	for ( auto& [key, slice] : world.grid().world->slices ) ( key.ends_with( ":1" ) ? near : far ) += slice.triangles;
	EXPECT_EQ( near, size_t( 2 ) );
	EXPECT_EQ( far, size_t( 0 ) );
	EXPECT_EQ( limen::gi::follow( world.root, { 1.5f, 1, 1.5f } ), size_t( 0 ) );
	EXPECT_GT( limen::gi::follow( world.root, { 41, 1, 1 } ), size_t( 0 ) );
	near = far = 0;
	for ( auto& [key, slice] : world.grid().world->slices ) ( key.ends_with( ":1" ) ? near : far ) += slice.triangles;
	EXPECT_EQ( near, size_t( 0 ) );
	EXPECT_EQ( far, size_t( 2 ) );
	limen::scene::settings.gi.reach = was;
})

TEST_WHEN(GiStatic_AGridForTheEyeIsBuiltOverTheCallsThatAreGivenABudget, limen::renderer::caps().gi, {
	World world;
	const auto was = limen::scene::settings.gi.reach;
	limen::scene::settings.gi.reach = 100.0f;
	EXPECT_EQ( limen::gi::follow( world.root, { 1, 1, 1 }, 1.0e-9 ), size_t( 1 ) );
	EXPECT_TRUE( world.grid().world->more );
	EXPECT_EQ( world.slices(), size_t( 1 ) );
	EXPECT_EQ( limen::gi::follow( world.root, { 1, 1, 1 }, 1.0e-9 ), size_t( 1 ) ); // the same cell: it goes on
	EXPECT_EQ( world.slices(), size_t( 2 ) );
	EXPECT_EQ( limen::gi::follow( world.root, { 1, 1, 1 }, 1.0e-9 ), size_t( 0 ) ); // fully built: nothing
	EXPECT_FALSE( world.grid().world->more );
	limen::scene::settings.gi.reach = was;
})

TEST_WHEN(GiStatic_ASliceOverTheBudgetIsBuiltOverSeveralCallsAndMatchesOneBuiltAtOnce, limen::renderer::caps().gi, {
	World once( 12 ), over( 12 );
	limen::gi::meshChanged( once.root );
	const auto& whole = once.grid().world->slices.begin()->second;
	EXPECT_EQ( whole.triangles, size_t( 288 ) );
	const auto was = limen::scene::settings.gi.reach;
	limen::scene::settings.gi.reach = 100.0f;
	size_t calls = 0;
	do { limen::gi::follow( over.root, { 6, 1, 6 }, 1.0e-9 ); } while ( over.grid().world->more && ++calls < 1000 );
	EXPECT_GT( calls, size_t( 1 ) ); // one slice over several calls
	const auto& stepped = over.grid().world->slices.begin()->second;
	EXPECT_EQ( stepped.triangles, whole.triangles );
	EXPECT_EQ( stepped.grid.bricks().size(), whole.grid.bricks().size() );
	EXPECT_EQ( stepped.grid.known(), whole.grid.known() );
	EXPECT_EQ( stepped.signature, stepped.building ); // finished: signed with what it was building
	EXPECT_EQ( limen::gi::follow( over.root, { 6, 1, 6 }, 1.0e-9 ), size_t( 0 ) );
	limen::scene::settings.gi.reach = was;
})

TEST_WHEN(GiStatic_WhatHasNotChangedIsNotRebuilt, limen::renderer::caps().gi, {
	World world;
	limen::gi::meshChanged( world.root );
	world.grid().dirty = false;
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 0 ) );
	EXPECT_FALSE( world.grid().dirty ); // nothing to upload
})

TEST_WHEN(GiStatic_ASliceWhoseDrawsAreEvictedIsDroppedAndComesBack, limen::renderer::caps().gi, {
	World world;
	limen::gi::meshChanged( world.root );
	// the draw is evicted the way streaming does it, counts 0
	const auto before = world.draws()[0];
	world.draws()[0].indices = 0;
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 1 ) );
	EXPECT_EQ( world.slices(), size_t( 1 ) );
	for ( auto& [key, slice] : world.grid().world->slices ) { EXPECT_TRUE( key.ends_with( ":2" ) ); }
	world.draws()[0] = before;
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 1 ) );
	EXPECT_EQ( world.slices(), size_t( 2 ) );
})

TEST_WHEN(GiStatic_NothingIsBuiltUnlessItIsOn, limen::renderer::caps().gi, {
	World world;
	limen::scene::settings.gi.enabled = false;
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 0 ) );
	EXPECT_EQ( world.slices(), size_t( 0 ) );
})

TEST_WHEN(GiStatic_OnlyTheWorldIsStatic, limen::renderer::caps().gi, {
	World world;
	limen::description::Builder prop;
	prop.name( "a prop" );
	auto& model = world.model(); auto d = std::make_shared<const limen::description::Description>( prop.build() ); model.descriptions.emplace_back( d ); model.nodes[0].description = d.get();
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 0 ) );
	ext::json::Value keys;
	keys["gi"]["static"] = true;
	auto d2 = limen::description::fromKeys( keys ); model.descriptions.emplace_back( d2 ); model.nodes[0].description = d2.get();
	EXPECT_EQ( limen::gi::meshChanged( world.root ), size_t( 2 ) );
})
TEST_WHEN(GiStatic_TheVolumeOfWhatMovesIsKeptOnceNothingHasChangedForAWhile, limen::renderer::caps().gi, {
	limen::gi::DynamicStill still;
	const pod::Vector3f eye = { 1, 1, 1 };
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
	// moved, appeared or vanished: redo until still again
	EXPECT_FALSE( still.update( true, eye, 0.25f, false ) );
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
	// a field still warming up is not reused
	EXPECT_FALSE( still.update( false, eye, 0.25f, true ) );
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
})

TEST_WHEN(GiStatic_TheVolumeOfWhatMovesIsRebuiltWhereTheEyeHasMovedItTo, limen::renderer::caps().gi, {
	limen::gi::DynamicStill still;
	// a cell is 16 voxels, 4 m at 0.25 m
	for ( int i = 0; i < 4; ++i ) still.update( false, { 1, 1, 1 }, 0.25f, false );
	EXPECT_TRUE( still.update( false, { 3.9f, 1, 1 }, 0.25f, false ) ); // the same cell
	EXPECT_FALSE( still.update( false, { 4.1f, 1, 1 }, 0.25f, false ) ); // the next one
	EXPECT_FALSE( still.update( false, { 4.1f, 1, 1 }, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, { 4.1f, 1, 1 }, 0.25f, false ) );
	EXPECT_FALSE( still.update( false, { 4.1f, -0.1f, 1 }, 0.25f, false ) );
	EXPECT_FALSE( still.update( false, { 4.1f, -0.1f, 1 }, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, { 4.1f, -0.1f, 1 }, 0.25f, false ) );
	// a bigger voxel is a bigger cell
	EXPECT_FALSE( still.update( false, { 4.1f, -0.1f, 1 }, 0.5f, false ) );
})

TEST_WHEN(GiStatic_TheVolumeIsOnlyKeptWhereThereIsOneToKeep, limen::renderer::caps().gi, {
	EXPECT_FALSE( limen::gi::dynamicFrozen( { 0, 0, 0 }, false ) );
})
TEST_WHEN(GiStatic_TheFieldSettlesWhenNothingThatLightsItHasChangedForAWhile, limen::renderer::caps().gi, {
	limen::gi::FieldIdle idle;
	for ( uint32_t i = 1; i < 5; ++i ) EXPECT_FALSE( idle.update( false, false, 5 ) );
	EXPECT_TRUE( idle.update( false, false, 5 ) );
	EXPECT_TRUE( idle.update( false, false, 5 ) );
	// any change restarts the wait
	EXPECT_FALSE( idle.update( true, false, 5 ) );
	for ( uint32_t i = 1; i < 5; ++i ) EXPECT_FALSE( idle.update( false, false, 5 ) );
	EXPECT_TRUE( idle.update( false, false, 5 ) );
	// a field still warming up is not settled
	EXPECT_FALSE( idle.update( false, true, 5 ) );
	EXPECT_EQ( idle.frames, uint32_t( 0 ) );
	// 0 frames needed means never
	for ( uint32_t i = 0; i < 20; ++i ) EXPECT_FALSE( idle.update( false, false, 0 ) );
})

namespace {
	pod::Light someLight( float x ) {
		pod::Light light;
		light.position = { x, 2, 3 }; light.color = { 1, 0.5f, 0.25f }; light.intensity = 4; light.range = 32; light.type = limen::LightBehavior::POINT; light.indexMap = -1;
		return light;
	}
}
TEST_WHEN(GiStatic_TheLightsAreTheSameWhateverOrderTheyComeIn, limen::renderer::caps().gi, {
	pod::Light a = someLight( 1 ), b = someLight( 2 ), c = someLight( 3 );
	const pod::Light one[] = { a, b, c }, other[] = { c, a, b };
	EXPECT_EQ( limen::gi::lightsHash( one, 3 ), limen::gi::lightsHash( other, 3 ) );
	// and not the same when one of them is not
	pod::Light moved = b; moved.position.x += 0.01f;
	const pod::Light changed[] = { a, moved, c };
	EXPECT_TRUE( limen::gi::lightsHash( one, 3 ) != limen::gi::lightsHash( changed, 3 ) );
	pod::Light dimmer = b; dimmer.intensity = 3;
	const pod::Light dimmed[] = { a, dimmer, c };
	EXPECT_TRUE( limen::gi::lightsHash( one, 3 ) != limen::gi::lightsHash( dimmed, 3 ) );
	// fewer of them is not the same, nor is the same one twice
	EXPECT_TRUE( limen::gi::lightsHash( one, 3 ) != limen::gi::lightsHash( one, 2 ) );
	const pod::Light twice[] = { a, b, b };
	EXPECT_TRUE( limen::gi::lightsHash( one, 3 ) != limen::gi::lightsHash( twice, 3 ) );
})

TEST_WHEN(GiStatic_TheLightsHashIgnoresWhereTheirShadowMapsAreButNotThatTheyHaveOne, limen::renderer::caps().gi, {
	pod::Light a = someLight( 1 ), b = someLight( 2 );
	a.indexMap = 7; b.indexMap = 9;
	const pod::Light shadowed[] = { a, b };
	// shadow map place in the shader follows the light order, which follows the eye
	a.indexMap = 12; b.indexMap = 3;
	const pod::Light elsewhere[] = { a, b };
	EXPECT_EQ( limen::gi::lightsHash( shadowed, 2 ), limen::gi::lightsHash( elsewhere, 2 ) );
	a.view(0,3) += 0.5f; b.projection(1,1) *= 2.0f;
	const pod::Light followed[] = { a, b };
	EXPECT_EQ( limen::gi::lightsHash( shadowed, 2 ), limen::gi::lightsHash( followed, 2 ) );
	a.indexMap = -1;
	const pod::Light unshadowed[] = { a, b };
	EXPECT_TRUE( limen::gi::lightsHash( shadowed, 2 ) != limen::gi::lightsHash( unshadowed, 2 ) );
})

TEST_WHEN(GiStatic_TheShapesOfTheBodiesAreTheSameWhateverOrderTheyComeIn, limen::renderer::caps().gi, {
	pod::Vector4f center[3], extent[3], rotation[3], albedo[3];
	for ( int i = 0; i < 3; ++i ) { center[i] = { float( i ), 1, 2, 2 }; extent[i] = { 0.5f, 0.5f, 0.5f, 1 }; rotation[i] = { 0, 0, 0, 1 }; albedo[i] = { 0.5f, 0.5f, 0.5f, 1 }; }
	pod::Vector4f center2[3] = { center[2], center[0], center[1] }, extent2[3] = { extent[2], extent[0], extent[1] }, rotation2[3] = { rotation[2], rotation[0], rotation[1] }, albedo2[3] = { albedo[2], albedo[0], albedo[1] };
	EXPECT_EQ( limen::gi::proxiesHash( center, extent, rotation, albedo, 3 ), limen::gi::proxiesHash( center2, extent2, rotation2, albedo2, 3 ) );
	center[1].x += 0.01f;
	EXPECT_TRUE( limen::gi::proxiesHash( center, extent, rotation, albedo, 3 ) != limen::gi::proxiesHash( center2, extent2, rotation2, albedo2, 3 ) );
	EXPECT_TRUE( limen::gi::proxiesHash( center, extent, rotation, albedo, 3 ) != limen::gi::proxiesHash( center, extent, rotation, albedo, 2 ) );
})

TEST_WHEN(GiStatic_TheMasksAreForTheLightsThatDoNotMove, limen::renderer::caps().gi, {
	pod::Light a = someLight( 1 ), b = someLight( 2 ), c = someLight( 3 );
	using limen::LightBehavior::POINT, limen::LightBehavior::SPOT, limen::LightBehavior::DIRECTIONAL;
	a.type = POINT; b.type = SPOT; c.type = POINT;
	const pod::Light one[] = { a, b, c };
	const uint32_t epoch = limen::gi::lightEpoch( one, 3 );
	EXPECT_TRUE( epoch != 0 );
	EXPECT_EQ( limen::gi::lightEpoch( one, 3 ), epoch );
	pod::Light moved = b; moved.position.x += 0.01f;
	const pod::Light movedAll[] = { a, moved, c };
	EXPECT_TRUE( limen::gi::lightEpoch( movedAll, 3 ) != epoch );
	const pod::Light swapped[] = { b, a, c };
	EXPECT_TRUE( limen::gi::lightEpoch( swapped, 3 ) != epoch );
	EXPECT_TRUE( limen::gi::lightEpoch( one, 2 ) != epoch );
	// brightness and shadow maps don't change visibility
	pod::Light dimmer = b; dimmer.intensity = 0; dimmer.indexMap = 7;
	const pod::Light dimmed[] = { a, dimmer, c };
	EXPECT_EQ( limen::gi::lightEpoch( dimmed, 3 ), epoch );
	// a moving light, negative type, is a candidate wherever it is and however it turns
	pod::Light dynamic = b; dynamic.type = -SPOT;
	pod::Light sun = c; sun.type = DIRECTIONAL;
	const pod::Light withDynamic[] = { a, dynamic, sun }, withDynamicMoved[] = { a, [&]{ pod::Light d = dynamic; d.position.y += 5; d.direction.x += 0.3f; return d; }(), sun };
	EXPECT_EQ( limen::gi::lightEpoch( withDynamic, 3 ), limen::gi::lightEpoch( withDynamicMoved, 3 ) );
	// a sun not declared to move gets masks for its turn, not the engine's placement
	pod::Light turned = sun; turned.direction.x += 0.3f;
	const pod::Light withSunTurned[] = { a, dynamic, turned };
	EXPECT_TRUE( limen::gi::lightEpoch( withDynamic, 3 ) != limen::gi::lightEpoch( withSunTurned, 3 ) );
	pod::Light carried = sun; carried.position.x += 40.0f; carried.range = 3.0f;
	const pod::Light withSunCarried[] = { a, dynamic, carried };
	EXPECT_EQ( limen::gi::lightEpoch( withDynamic, 3 ), limen::gi::lightEpoch( withSunCarried, 3 ) );
	// and one that is declared to is a light that moves
	pod::Light movingSun = turned; movingSun.type = -DIRECTIONAL;
	const pod::Light withMovingSun[] = { a, dynamic, movingSun }, withMovingSunTurned[] = { a, dynamic, [&]{ pod::Light d = movingSun; d.direction.y += 0.3f; return d; }() };
	EXPECT_EQ( limen::gi::lightEpoch( withMovingSun, 3 ), limen::gi::lightEpoch( withMovingSunTurned, 3 ) );
	EXPECT_TRUE( limen::gi::lightEpoch( nullptr, 0 ) != 0 );
})

TEST_WHEN(GiStatic_TheMasksHaveRoomForTheLightsTheSceneHasAndMoreWhenItGetsThem, limen::renderer::caps().gi, {
	const uint32_t most = limen::gi::lightWordsMax();
	uint32_t before = 0;
	for ( size_t lights = 0; lights <= 300; ++lights ) {
		const uint32_t words = limen::gi::lightWordsFor( lights );
		EXPECT_TRUE( words >= 1 && words <= most );
		EXPECT_TRUE( size_t( words ) * 32 >= std::min<size_t>( lights, size_t( most ) * 32 ) );
		EXPECT_TRUE( words == most || ( words & ( words - 1 ) ) == 0 );
		EXPECT_TRUE( words >= before ); // more lights are never fewer words
		before = words;
	}
	EXPECT_EQ( limen::gi::lightWordsFor( 1 ), uint32_t( 1 ) );
	EXPECT_EQ( limen::gi::lightWordsFor( 32 ), uint32_t( 1 ) );
	if ( most >= 2 ) { EXPECT_EQ( limen::gi::lightWordsFor( 33 ), uint32_t( 2 ) ); EXPECT_EQ( limen::gi::lightWordsFor( 64 ), uint32_t( 2 ) ); }
	if ( most >= 4 ) EXPECT_EQ( limen::gi::lightWordsFor( 65 ), uint32_t( 4 ) );
	EXPECT_EQ( limen::gi::lightWordsFor( 100000 ), most );
	const uint64_t big = 1ull << 30;
	EXPECT_EQ( limen::gi::lightWordsToGrow( 2, 1000, 1, big ), uint32_t( 2 ) );
	EXPECT_EQ( limen::gi::lightWordsToGrow( 2, 1000, 2, big ), uint32_t( 2 ) );
	EXPECT_EQ( limen::gi::lightWordsToGrow( 2, 1000, 4, big ), uint32_t( 4 ) );
	EXPECT_EQ( limen::gi::lightWordsToGrow( 2, 1000, 8, 12000000 ), uint32_t( 4 ) );
	EXPECT_EQ( limen::gi::lightWordsToGrow( 2, 1000, 8, 7000000 ), uint32_t( 2 ) );
	EXPECT_EQ( limen::gi::lightWordsToGrow( 2, 1000, 8, 1000 ), uint32_t( 2 ) );
})

TEST_WHEN(GiStatic_TheMasksAreNotBuiltForLightsThatKeepChanging, limen::renderer::caps().gi, {
	limen::gi::LightEpochGuard guard;
	// steady lights: masks for their epoch
	for ( int i = 0; i < 5; ++i ) EXPECT_EQ( guard.update( 11 ), 11u );
	// one change is followed, a light turned on or moved once
	EXPECT_EQ( guard.update( 12 ), 12u );
	for ( int i = 0; i < 10; ++i ) EXPECT_EQ( guard.update( 12 ), 12u );
	// a light that keeps moving gets no masks after the third change
	EXPECT_EQ( guard.update( 13 ), 13u );
	EXPECT_EQ( guard.update( 14 ), 0u );
	for ( uint32_t e = 15; e < 40; ++e ) EXPECT_EQ( guard.update( e ), 0u );
	// once it has been still a while, they are built again
	for ( int i = 0; i < 120; ++i ) EXPECT_EQ( guard.update( 40 ), 0u );
	EXPECT_EQ( guard.update( 40 ), 40u );
})

TEST_WHEN(GiStatic_AGeneratedWorldCachesItsMasksUnderItsSeed, limen::renderer::caps().gi, {
	World plain, seeded, other;
	plain.model().uri = "a.town"; seeded.model().uri = "a.town"; other.model().uri = "a.town";
	const auto cacheOf = []( const char* name ) { ext::json::Value keys; keys["gi"]["cache"] = name; return limen::description::fromKeys( keys ); };
	seeded.model().imported = cacheOf( "seed 1" ); other.model().imported = cacheOf( "seed 2" );
	limen::gi::meshChanged( plain.root ); limen::gi::meshChanged( seeded.root ); limen::gi::meshChanged( other.root );
	EXPECT_EQ( plain.grid().world->name, limen::stl::string( "a.town" ) );
	EXPECT_TRUE( seeded.grid().world->name != plain.grid().world->name );
	EXPECT_TRUE( seeded.grid().world->name != other.grid().world->name );
})
#endif
