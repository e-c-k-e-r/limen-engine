// `test Region`: world region settings from the scene's file, and entities while their region is away
#include "behavior.h"
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/math/physics.h>
#include <limen/engine/property/property.h>
#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/io/vfs.h>

// `stream` is true, false or "auto", the renderer's choice, and round-trips as written; the rest round-trip too
TEST(Region_AWorldsStreamIsTrueFalseOrAutoAndRoundTrips, {
	using Streaming = limen::WorldRegionBehavior::Streaming;
	limen::Object self;
	const auto check = [&]( const char* text, Streaming streaming, bool stream, const char* written ) {
		limen::WorldRegionBehavior::State metadata;
		ext::json::Value json; ext::json::decode( json, limen::stl::string( text ) );
		limen::description::read( json, metadata );
		limen::WorldRegionBehavior::loaded( metadata );
		EXPECT_TRUE( metadata.settings.streaming == streaming );
		EXPECT_EQ( metadata.settings.stream, stream );
		ext::json::Value saved;
		limen::property::save( metadata, saved, true );
		EXPECT_EQ( ext::json::encode( saved["regions"]["stream"] ), limen::stl::string( written ) );
	};
	check( R"({ "regions": { "stream": "auto" } })", Streaming::AUTO, limen::renderer::caps().streams, R"("auto")" );
	check( R"({ "regions": { "stream": true } })", Streaming::ON, true, "true" );
	check( R"({ "regions": { "stream": false } })", Streaming::OFF, false, "false" );
	check( R"({ "regions": {} })", Streaming::OFF, false, "false" );
	check( R"({ "regions": { "stream": "sometimes" } })", Streaming::OFF, false, "false" ); // invalid: unchanged

	limen::WorldRegionBehavior::State metadata;
	ext::json::Value json; ext::json::decode( json, limen::stl::string( R"({ "regions": { "policy": "path+view", "load": 30, "despawn": true, "entities": { "budget": 3, "ms": 1.5 }, "world": { "lod": true, "arrival": 6 }, "debug": { "log": true } } })" ) );
	limen::description::read( json, metadata );
	limen::WorldRegionBehavior::loaded( metadata );
	EXPECT_EQ( metadata.settings.policy, limen::stl::string( "path+view" ) );
	EXPECT_NEAR( metadata.settings.load, 30.0f, 1.0e-6f ); EXPECT_NEAR( metadata.settings.keep, -1.0f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.despawn ); EXPECT_FALSE( metadata.settings.evict );
	EXPECT_EQ( metadata.settings.entities.budget, 3u ); EXPECT_EQ( metadata.settings.entities.nodes, 6u ); EXPECT_NEAR( metadata.settings.entities.ms, 1.5f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.world.lod ); EXPECT_NEAR( metadata.settings.world.arrival, 6.0f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.debug.log );
	ext::json::Value saved;
	limen::property::save( metadata, saved );
	limen::WorldRegionBehavior::State again;
	ext::json::Value back = saved;
	limen::description::read( back, again );
	limen::WorldRegionBehavior::loaded( again );
	for ( const auto& property : limen::WorldRegionBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );
})

// setting `regions.stream` by name re-resolves whether it streams
TEST(Region_AScenesWorldIsSetToStreamByItsPropertysName, {
	limen::Object self;
	auto& metadata = self.getComponent<limen::WorldRegionBehavior::State>();
	EXPECT_EQ( limen::property::set( self, "regions.stream", ext::json::Value( true ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( metadata.settings.stream );
	EXPECT_EQ( limen::property::set( self, "regions.stream", ext::json::Value( false ) ), limen::stl::string( "" ) );
	EXPECT_FALSE( metadata.settings.stream );
	EXPECT_EQ( limen::property::get( self, "regions.stream" ).as<bool>( true ), false );
	EXPECT_EQ( limen::property::set( self, "regions.stream", ext::json::Value( "auto" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( metadata.settings.stream, limen::renderer::caps().streams );
	EXPECT_EQ( limen::property::get( self, "regions.stream" ).as<limen::stl::string>( "" ), limen::stl::string( "auto" ) );
	EXPECT_FALSE( limen::property::set( self, "regions.stream", ext::json::Value( "sometimes" ) ).empty() );
})

namespace {
	// two regions of one node each, in a hand-built instance on its own root under the scene: region 0 a crate with a dynamic body (and a file child when
	// given), region 1 a plain node; the streaming behavior's metadata sits on a separate unbound entity, its functions called directly
	struct Away {
		limen::graph::ImportContext import;
		limen::Object* root = NULL;
		limen::Object self;
		explicit Away( bool detach, const limen::stl::string& child = "" ) {
			auto& scene = limen::scene::current();
			root = new limen::Object;
			scene.addChild( *root );
			root->setName( "zz regions away bench" );
			root->initialize();
			auto& instance = root->getComponent<limen::graph::Instance>();
			auto& holder = limen::graph::holderOf( import );
			instance.hold.home = &holder;
			instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
			limen::graph::tokenOf( *root );
			{
				auto& model = limen::graph::ownModel( import );
				model.uri = "zz_regions_away";
				model.root.children = { 0, 1 };
				auto& crate = limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "crate" ).set( "physics.type", "box" ).set( "physics.mass", 1.0f );
				if ( !child.empty() ) crate.child( child );
				limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "post" );
			}
			limen::graph::describe( import );
			instance.model = import.model;
			for ( int32_t node = 0; node < 2; ++node ) {
				limen::graph::makeSubtree( *root, node, *root );
				if ( auto* entity = limen::graph::entityOf( *root, node ) ) entity->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
			}
			auto& world = metadata();
			world.settings.entities.away = detach ? limen::WorldRegionBehavior::Away::DETACH : limen::WorldRegionBehavior::Away::DESTROY;
			for ( int32_t node = 0; node < 2; ++node ) {
				limen::region::Region region;
				region.key = 10 + node;
				region.bounds.lo = { node * 10.0f, 0, 0 }; region.bounds.hi = { node * 10.0f + 5.0f, 5, 5 }; region.bounds.valid = true;
				world.regions.map.add( region );
				world.regions.members.push_back( { node } );
			}
			world.root = root->uid();
			world.nodes = 2;
			world.built = true;
		}
		~Away() {
			limen::WorldRegionBehavior::destroy( self ); // frees its detached entities
			root->queueDeletion();
		}
		limen::WorldRegionBehavior::State& metadata() { return self.getComponent<limen::WorldRegionBehavior::State>(); }
		limen::Object* crate() { return limen::graph::entityOf( *root, 0 ); }
		// a node's record as a save takes it, empty if none
		limen::stl::vector<uint8_t> recordOf( int32_t node ) {
			auto capture = limen::WorldRegionBehavior::recordOf( self, node );
			return capture.kind == limen::record::Kind::DIRTY ? capture.bytes : limen::stl::vector<uint8_t>{};
		}
		static bool markedForDeletion( limen::Object& entity ) { return entity.getComponent<limen::ObjectBehavior::State>().system.markedForDeletion; }
	};
}

// detached, a region's entity stays the same object and its node's while away, with no parent, no body in the world, and not findable;
// it returns under its parent as it was: moved position, velocity and parent transform intact
TEST(Region_AnEntityDetachedWhileItsRegionIsAwayIsPutBackAsItWas, {
	Away bench( true );
	auto* crate = bench.crate();
	EXPECT_TRUE( crate && crate->hasComponent<pod::PhysicsBody>() && crate->getComponent<pod::PhysicsBody>().world );
	if ( !crate ) return;
	auto& transform = crate->getComponent<pod::Transform<>>();
	transform.position = { 3, 0, 0 };
	const auto* under = transform.reference;
	limen::physics::setVelocity( crate->getComponent<pod::PhysicsBody>(), { 0, 0, 2 } );
	const size_t uid = crate->uid();

	EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_TRUE( bench.crate() == crate );
	EXPECT_TRUE( limen::graph::despawned( *bench.root, 0 ) );
	EXPECT_FALSE( crate->hasParent() );
	EXPECT_FALSE( crate->hasComponent<pod::PhysicsBody>() && crate->getComponent<pod::PhysicsBody>().world );
	EXPECT_TRUE( limen::scene::current().findByUid( uid ) == NULL );
	EXPECT_FALSE( Away::markedForDeletion( *crate ) );
	EXPECT_EQ( bench.metadata().detached.count( uid ), size_t( 1 ) );
	EXPECT_TRUE( limen::graph::entityOf( *bench.root, 1 ) && limen::graph::entityOf( *bench.root, 1 )->hasParent() ); // the other region's stays

	EXPECT_EQ( limen::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	EXPECT_TRUE( bench.crate() == crate );
	EXPECT_FALSE( limen::graph::despawned( *bench.root, 0 ) );
	EXPECT_TRUE( crate->hasParent() && &crate->getParent() == bench.root );
	EXPECT_TRUE( limen::scene::current().findByUid( uid ) == crate );
	EXPECT_TRUE( crate->getComponent<pod::Transform<>>().reference == under );
	EXPECT_NEAR( crate->getComponent<pod::Transform<>>().position.x, 3.0f, 1.0e-6f );
	const auto& part = crate->getComponent<limen::graph::Part>();
	EXPECT_TRUE( part.root == bench.root && part.node == 0 && part.under == NULL );
	EXPECT_TRUE( crate->hasComponent<pod::PhysicsBody>() && crate->getComponent<pod::PhysicsBody>().world );
	if ( crate->hasComponent<pod::PhysicsBody>() ) EXPECT_NEAR( crate->getComponent<pod::PhysicsBody>().velocity.z, 2.0f, 1.0e-6f );
	EXPECT_TRUE( bench.metadata().detached.empty() );
})

// a save while a region is away records its entities the same whether detached, captured live, or destroyed, from their records
TEST(Region_ASaveWhileARegionIsAwayRecordsItsEntitiesDetachedOrDestroyed, {
	limen::stl::vector<uint8_t> saved[2];
	for ( int detach = 0; detach < 2; ++detach ) {
		Away bench( detach == 1 );
		auto* crate = bench.crate();
		if ( !crate ) { EXPECT_TRUE( crate != NULL ); return; }
		crate->getComponent<pod::Transform<>>().position = { 3, 0, 0 };
		const auto here = bench.recordOf( 0 );
		EXPECT_FALSE( here.empty() );
		EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
		EXPECT_TRUE( ( bench.crate() != NULL ) == ( detach == 1 ) );
		saved[detach] = bench.recordOf( 0 );
		EXPECT_TRUE( saved[detach] == here );
	}
	EXPECT_TRUE( saved[0] == saved[1] );
})

// destroying the streaming behavior queues its detached entities, since the GC frees only what is queued; they are not marked gone
TEST(Region_WhatKeepsARegionsEntitiesDetachedQueuesThemAsItGoes, {
	Away bench( true );
	auto* crate = bench.crate();
	if ( !crate ) { EXPECT_TRUE( crate != NULL ); return; }
	const size_t uid = crate->uid();
	EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_FALSE( Away::markedForDeletion( *crate ) );
	limen::WorldRegionBehavior::destroy( bench.self );
	EXPECT_TRUE( Away::markedForDeletion( *crate ) );
	EXPECT_TRUE( limen::Entity::find( uid ) == NULL );
	EXPECT_TRUE( bench.crate() == NULL );
	EXPECT_TRUE( limen::graph::despawned( *bench.root, 0 ) );
	EXPECT_FALSE( limen::graph::gone( *bench.root, 0 ) );
	EXPECT_TRUE( bench.metadata().detached.empty() );
})

// switched to destroy while a region is away, its detached entities are recorded and destroyed, then respawn with their records;
// a save loaded while detached is applied on return
TEST(Region_SetToDestroyWhileARegionIsAwayItsDetachedEntitiesAreRecordedAndDestroyed, {
	Away bench( true );
	auto* crate = bench.crate();
	if ( !crate ) { EXPECT_TRUE( crate != NULL ); return; }
	crate->getComponent<pod::Transform<>>().position = { 3, 0, 0 };
	const auto moved = bench.recordOf( 0 );
	const size_t uid = crate->uid();
	EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_EQ( limen::property::set( bench.self, "regions.entities.away", ext::json::Value( "destroy" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( limen::property::get( bench.self, "regions.entities.away" ).as<limen::stl::string>( "" ), limen::stl::string( "destroy" ) );
	EXPECT_TRUE( Away::markedForDeletion( *crate ) );
	EXPECT_TRUE( limen::Entity::find( uid ) == NULL && bench.crate() == NULL );
	EXPECT_TRUE( limen::graph::despawned( *bench.root, 0 ) );
	EXPECT_TRUE( bench.metadata().detached.empty() );
	EXPECT_TRUE( bench.recordOf( 0 ) == moved );
	EXPECT_EQ( limen::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	EXPECT_TRUE( bench.crate() != NULL && bench.crate() != crate );
	EXPECT_TRUE( bench.recordOf( 0 ) == moved ); // waiting to be applied

	// detached again: a save loaded while away waits for it
	EXPECT_EQ( limen::property::set( bench.self, "regions.entities.away", ext::json::Value( "detach" ) ), limen::stl::string( "" ) );
	bench.metadata().waiting.clear();
	auto* again = bench.crate();
	if ( !again ) return;
	again->getComponent<pod::Transform<>>().position = {};
	EXPECT_FALSE( limen::WorldRegionBehavior::keep( bench.self, 0, moved ) ); // in: the save gives it
	EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_TRUE( limen::WorldRegionBehavior::keep( bench.self, 0, moved ) );
	EXPECT_NEAR( again->getComponent<pod::Transform<>>().position.x, 0.0f, 1.0e-6f ); // not while away
	EXPECT_EQ( bench.metadata().records.count( limen::graph::keyOf( limen::graph::modelOf( *bench.root ), 0 ) ), size_t( 1 ) );
	EXPECT_EQ( limen::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	EXPECT_TRUE( bench.crate() == again );
	EXPECT_EQ( bench.metadata().waiting.count( limen::graph::keyOf( limen::graph::modelOf( *bench.root ), 0 ) ), size_t( 1 ) );
})

// a reload makes its root a new instance with every node's entity: the streaming takes what is away from it again, and an away entity's record goes to
// the entity it makes; streamed by its own tick, from a viewer far from both regions (a scene with a player of its own has no place for one)
TEST_WHEN(Region_AReloadedInstancesAwayRegionsAreTakenAgainAndTheirRecordsKept, !limen::scene::current().findByName( "Player" ), {
	auto& scene = limen::scene::current();
	auto* viewer = new limen::Object;
	viewer->setName( "Player" );
	scene.addChild( *viewer );
	viewer->getComponent<pod::Transform<>>().position = { 1000, 0, 0 };
	scene.invalidateGraph();
	auto* root = new limen::Object;
	scene.addChild( *root );
	root->setName( "zz regions reload bench" );
	root->initialize();
	// region 10 the crate's, 11 the post's, as an importer lists them
	limen::graph::ImportContext import;
	{
		auto& model = limen::graph::ownModel( import );
		model.uri = "zz_regions_reload";
		model.root.children = { 0, 1 };
		limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "crate" ).set( "physics.type", "box" ).set( "physics.mass", 1.0f );
		limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "post" );
		ext::json::Value listed;
		ext::json::decode( listed, limen::stl::string( R"([ { "id": 10, "bounded": true, "min": [ 0, 0, 0 ], "max": [ 5, 5, 5 ] }, { "id": 11, "bounded": true, "min": [ 10, 0, 0 ], "max": [ 15, 5, 5 ] } ])" ) );
		limen::property::codecOf<limen::stl::vector<limen::region::Outline>>().read( &import.regions, listed );
		import.in = { { 0, 10 }, { 1, 11 } };
	}
	limen::graph::describe( import );
	auto& holder = limen::graph::holderOf( import );
	const auto instantiate = [&]{
		auto& instance = root->getComponent<limen::graph::Instance>();
		instance.hold.home = &holder;
		instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
		instance.model = import.model;
		limen::graph::tokenOf( *root );
		for ( int32_t node = 0; node < 2; ++node ) {
			limen::graph::makeSubtree( *root, node, *root );
			if ( auto* entity = limen::graph::entityOf( *root, node ) ) entity->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
		}
	};
	instantiate();
	auto& world = root->getComponent<limen::WorldRegionBehavior::State>();
	world.settings.despawn = true;
	world.settings.cooldown = 0.0f;
	const auto look = [&]{ world.checkTime = 0.0; limen::WorldRegionBehavior::tick( *root ); };
	const auto key = limen::graph::keyOf( *import.model, 0 );
	if ( auto* crate = limen::graph::entityOf( *root, 0 ) ) crate->getComponent<pod::Transform<>>().position = { 3, 0, 0 };
	look();
	EXPECT_TRUE( limen::graph::despawned( *root, 0 ) && limen::graph::despawned( *root, 1 ) );
	const auto moved = world.records.count( key ) ? world.records[key] : limen::stl::vector<uint8_t>{};
	EXPECT_FALSE( moved.empty() );

	limen::graph::unload( *root ); // reloaded
	instantiate();
	EXPECT_FALSE( limen::graph::despawned( *root, 0 ) );
	look();
	EXPECT_TRUE( limen::graph::despawned( *root, 0 ) && limen::graph::despawned( *root, 1 ) ); // taken from the new instance
	EXPECT_TRUE( world.records.count( key ) && world.records[key] == moved );
	EXPECT_EQ( limen::WorldRegionBehavior::spawn( *root, 0 ), size_t( 1 ) );
	EXPECT_TRUE( world.waiting.count( key ) && world.waiting[key].bytes == moved );

	limen::WorldRegionBehavior::destroy( *root );
	root->queueDeletion();
	viewer->queueDeletion();
	scene.invalidateGraph();
})

// a node's file child taken with its node's region is not recorded as removed by the game (its node lets go of its entity first, so the child has no ID
// as it goes): it comes back with its node
TEST_WHEN(Region_ANodesFileChildTakenWithItsRegionIsNotRecordedRemoved, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/zz_region_child/";
	limen::vfs::mkdir( folder );
	const auto put = [&]( const char* name, const limen::stl::string& text ) { limen::vfs::write( folder + name, text.data(), text.size() ); limen::description::forget( folder + name ); };
	put( "child.json", "{\n\t\"name\": \"zz region child\"\n}\n" );
	put( "root.json", "{\n\t\"name\": \"zz regions away bench\"\n}\n" );
	Away bench( false, folder + "child.json" );
	// the root placed by a file: its nodes and their children have IDs
	auto& origin = bench.root->getComponent<limen::description::Origin>();
	origin.description = limen::description::load( folder + "root.json" );
	origin.fromFile = true;
	limen::Object* child = NULL;
	if ( auto* crate = bench.crate() ) crate->process( [&]( limen::Entity* e ) { if ( e->name() == "zz region child" ) child = &e->as<limen::Object>(); } );
	EXPECT_TRUE( child != NULL );
	if ( !child ) return;
	const auto id = limen::description::idOf( *child );
	EXPECT_FALSE( id.empty() );
	auto& scene = limen::scene::current();
	EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_EQ( limen::record::goneOf( scene ).count( id ), size_t( 0 ) );
	EXPECT_EQ( limen::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	child = NULL;
	if ( auto* crate = bench.crate() ) crate->process( [&]( limen::Entity* e ) { if ( e->name() == "zz region child" ) child = &e->as<limen::Object>(); } );
	EXPECT_TRUE( child != NULL ); // made again with its node
	limen::record::unmark( scene, id );
	limen::vfs::remove( folder + "child.json" ); limen::vfs::remove( folder + "root.json" );
})

namespace {
	// the ground under what moves, far from anything else of the scene: a world of two draws, a room each (keys 10 and 11, x 5000..5005 and 5010..5015),
	// whose draw commands say whether they are in memory, and a graph's static mesh body to come (x 5020..5025); what moves is a box in a world of its
	// own under the root, stepped by the test, frozen and thawed by the streaming behavior's tick (on a separate unbound entity) as a scene's would be
	struct Ground {
		limen::graph::ImportContext import;
		limen::Object* root = NULL;
		limen::Object self;
		limen::physics::World world;
		limen::stl::vector<limen::Object*> boxes;
		Ground() {
			auto& scene = limen::scene::current();
			root = new limen::Object;
			scene.addChild( *root );
			root->setName( "zz regions ground bench" );
			root->initialize();
			auto& instance = root->getComponent<limen::graph::Instance>();
			auto& holder = limen::graph::holderOf( import );
			instance.hold.home = &holder;
			instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
			limen::graph::tokenOf( *root );
			auto& resources = holder.getComponent<limen::graph::Resources>();
			{
				auto& model = limen::graph::ownModel( import );
				model.uri = "zz_regions_ground";
				model.root.children = { 0, 1 };
				model.meshes = { "zz_ground_world", "zz_ground_floor" };
				model.world = 0;
				model.streams.meshes["zz_ground_world"].buffers.emplace_back( pod::StreamRegion{ "zz_ground.bin", 0, 1 } ); // read from a stream: its draws stream
				limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "world" );
				limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "floor" ).set( "physics.type", limen::stl::string( "mesh" ) ).set( "physics.mass", 0.0f );
				model.nodes[0].mesh = 0;
				model.nodes[1].mesh = 1;
				for ( const float x : { 5000.0f, 5010.0f } ) {
					auto& draw = resources.primitives["zz_ground_world"].emplace_back();
					draw.instance.bounds.min = { x, -0.5f, 0 }; draw.instance.bounds.max = { x + 5, 0, 5 };
					draw.lod.levels[0].indices = 6;
					draw.drawCommand.indices = 6;
				}
				auto& floor = resources.primitives["zz_ground_floor"].emplace_back();
				floor.instance.bounds.min = { -2.5f, -0.5f, -2.5f }; floor.instance.bounds.max = { 2.5f, 0, 2.5f };
			}
			limen::graph::describe( import );
			instance.model = import.model;
			// the floor's entity, its body to come with its mesh, as its graph leaves it until then; the world's none (its draws are what is read)
			auto& floor = *new limen::Object;
			root->addChild( floor );
			floor.setUid();
			floor.setName( "floor" );
			limen::graph::setEntity( *root, 1, &floor );
			floor.getComponent<pod::Transform<>>().position = { 5022.5f, 0, 2.5f };
			auto& object = floor.getComponent<limen::ObjectBehavior::State>();
			object.physics.type = limen::ObjectBehavior::MESH;
			object.physics.mass = 0.0f;
			object.deserialized = true;
			auto& metadata = this->metadata();
			metadata.settings.stream = true;
			for ( int32_t room = 0; room < 2; ++room ) {
				limen::region::Region region;
				region.key = 10 + room;
				region.bounds.lo = { 5000.0f + room * 10, -1, 0 }; region.bounds.hi = { 5005.0f + room * 10, 5, 5 }; region.bounds.valid = true;
				metadata.regions.map.add( region );
				metadata.regions.members.push_back( {} );
			}
			metadata.regions.regionOf.assign( 2, limen::region::NONE );
			metadata.root = root->uid();
			metadata.instance = instance.lifetime;
			metadata.nodes = 2;
			metadata.built = true;
		}
		~Ground() {
			limen::WorldRegionBehavior::destroy( self );
			for ( auto* box : boxes ) limen::physics::destroy( *box );
			root->queueDeletion();
		}
		limen::WorldRegionBehavior::State& metadata() { return self.getComponent<limen::WorldRegionBehavior::State>(); }
		pod::Primitive& draw( size_t i ) { return limen::graph::holderOf( import ).getComponent<limen::graph::Resources>().primitives["zz_ground_world"][i]; }
		// a 1 m box of 10 kg in the bench's own world, its bottom `above` its place
		limen::Object& box( const pod::Vector3f& at ) {
			auto* box = new limen::Object;
			root->addChild( *box );
			box->setUid();
			box->setName( "zz ground box" );
			box->getComponent<pod::Transform<>>().position = at;
			auto& body = limen::physics::create( world, *box, 10.0f );
			limen::physics::initialize( body, pod::AABB{ { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } } );
			limen::physics::update( body );
			boxes.push_back( box );
			return *box;
		}
		// static ground in the bench's world where a draw or the floor is
		void floorAt( float x ) {
			auto* floor = new limen::Object;
			root->addChild( *floor );
			auto& body = limen::physics::create( world, *floor, 0.0f );
			limen::physics::initialize( body, pod::AABB{ { x, -0.5f, 0 }, { x + 5, 0, 5 } } );
			limen::physics::update( body );
			boxes.push_back( floor );
		}
		void look() { metadata().ground.next = 0.0; limen::WorldRegionBehavior::settle( self ); } // (its tick's, with no viewer to look about)
		void step( int frames ) { for ( int i = 0; i < frames; ++i ) limen::physics::step( world, 1.0f / 60.0f ); }
		static float heightOf( limen::Object& e ) { return e.getComponent<pod::PhysicsBody>().transform->position.y; }
	};
}

// rings nest: a body over a world draw that is not in memory is frozen and does not fall; once the draw comes in it is thawed where it was and rests
// there on what came (`test Region`)
TEST(Region_ABodyBeyondTheResidentWorldDrawsIsFrozenUntilTheyComeAndRestsWhereItWas, {
	Ground bench;
	bench.draw( 1 ).drawCommand.indices = 0; // room 11's draw not in memory
	auto& near = bench.box( { 5002, 0.5f, 2 } ), &far = bench.box( { 5012, 0.5f, 2 } );
	bench.floorAt( 5000 ); // what the draw in memory gives
	bench.look();
	EXPECT_FALSE( near.frozen() );
	EXPECT_TRUE( far.frozen() );
	EXPECT_TRUE( bench.metadata().grounding.count( far.uid() ) == 1 );
	bench.step( 30 );
	EXPECT_NEAR( Ground::heightOf( far ), 0.5f, 1.0e-4f ); // held where it is
	EXPECT_NEAR( Ground::heightOf( near ), 0.5f, 5.0e-3f ); // resting on its ground

	// the draw comes in, and with it the ground
	bench.draw( 1 ).drawCommand.indices = 6;
	bench.floorAt( 5010 );
	bench.look();
	EXPECT_FALSE( far.frozen() );
	EXPECT_TRUE( bench.metadata().grounding.empty() );
	EXPECT_TRUE( far.getComponent<pod::PhysicsBody>().inverseMass > 0.0f );
	bench.step( 60 );
	EXPECT_NEAR( Ground::heightOf( far ), 0.5f, 5.0e-3f );
	EXPECT_NEAR( far.getComponent<pod::PhysicsBody>().transform->position.x, 5012.0f, 1.0e-3f );

	// and frozen again as it goes
	bench.draw( 1 ).drawCommand.indices = 0;
	bench.look();
	EXPECT_TRUE( far.frozen() );
})

// a body made where a graph's static ground is still to come (its mesh body made as its mesh arrives) does not move until it is (`test Region`)
TEST(Region_ABodyLoadedWhereItsGroundIsStillToComeDoesNotMoveUntilItIs, {
	Ground bench;
	auto* floor = limen::graph::entityOf( *bench.root, 1 );
	EXPECT_TRUE( floor != NULL );
	if ( !floor ) return;
	auto& box = bench.box( { 5022, 0.5f, 2 } );
	bench.look();
	EXPECT_TRUE( box.frozen() );
	bench.step( 30 );
	EXPECT_NEAR( Ground::heightOf( box ), 0.5f, 1.0e-4f );

	// its body made, as the graph makes it from its mesh
	limen::Mesh mesh;
	mesh.bindIndirect<pod::DrawCommand>();
	mesh.bind<pod::Vertex_3F, uint32_t>();
	mesh.insertVertices<pod::Vertex_3F>( { { pod::Vector3f{ -2.5f, 0, -2.5f } }, { pod::Vector3f{ 2.5f, 0, -2.5f } }, { pod::Vector3f{ 2.5f, 0, 2.5f } }, { pod::Vector3f{ -2.5f, 0, 2.5f } } } );
	mesh.insertIndices<uint32_t>( { 0, 2, 1, 2, 0, 3 } );
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	mesh.insertIndirect( command );
	mesh.updateDescriptor();
	limen::physics::initialize( limen::physics::create( bench.world, *floor, 0.0f ), mesh );
	limen::physics::update( floor->getComponent<pod::PhysicsBody>() );
	bench.look();
	EXPECT_FALSE( box.frozen() );
	bench.step( 60 );
	EXPECT_NEAR( Ground::heightOf( box ), 0.5f, 5.0e-3f );
	limen::physics::destroy( *floor ); // (before its mesh goes)
})

// an entity away with its region hears no hook said to everyone until it is back, kept detached or destroyed alike; a notification (a hook that says
// nothing) said while it was kept detached reaches it once as it comes back
TEST(Region_AnEntityAwayHearsNoHookSaidToEveryoneUntilItIsBack, {
	int heard = 0, told = 0;
	for ( const bool detach : { true, false } ) {
		Away bench( detach );
		auto* crate = bench.crate();
		if ( !crate ) { EXPECT_TRUE( crate != NULL ); return; }
		heard = told = 0;
		crate->addHook( "test:Region.Said", [&]( pod::payloads::sceneLoad& ){ ++heard; } ); // (a hook that says something)
		crate->addHook( "test:Region.Told", [&](){ ++told; } );
		limen::hook::call( "test:Region.Said", pod::payloads::sceneLoad{} );
		EXPECT_EQ( heard, 1 );
		EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
		limen::hook::call( "test:Region.Said", pod::payloads::sceneLoad{} );
		limen::hook::call( "test:Region.Told" );
		limen::hook::call( "test:Region.Told" );
		EXPECT_EQ( heard, 1 );
		EXPECT_EQ( told, 0 );
		EXPECT_EQ( limen::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
		EXPECT_EQ( told, detach ? 1 : 0 ); // destroyed: the crate made again bound none
		limen::hook::call( "test:Region.Said", pod::payloads::sceneLoad{} );
		EXPECT_EQ( heard, detach ? 2 : 1 );
	}
})
