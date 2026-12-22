// `test Region`: world region settings from the scene's file, and entities while their region is away
#include "behavior.h"
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/math/physics.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/io/vfs.h>

// `stream` is true, false or "auto", the renderer's choice, and round-trips as written; the rest round-trip too
TEST(Region_AWorldsStreamIsTrueFalseOrAutoAndRoundTrips, {
	using Streaming = ext::WorldRegionBehavior::Streaming;
	uf::Object self;
	const auto check = [&]( const char* text, Streaming streaming, bool stream, const char* written ) {
		ext::WorldRegionBehavior::Metadata metadata;
		uf::Serializer json; json.deserialize( uf::stl::string( text ) );
		uf::description::read( json, metadata );
		metadata.loaded();
		EXPECT_TRUE( metadata.settings.streaming == streaming );
		EXPECT_EQ( metadata.settings.stream, stream );
		uf::Serializer saved;
		uf::property::save( metadata, saved, true );
		EXPECT_EQ( ext::json::encode( saved["regions"]["stream"] ), uf::stl::string( written ) );
	};
	check( R"({ "regions": { "stream": "auto" } })", Streaming::AUTO, uf::renderer::caps().streams, R"("auto")" );
	check( R"({ "regions": { "stream": true } })", Streaming::ON, true, "true" );
	check( R"({ "regions": { "stream": false } })", Streaming::OFF, false, "false" );
	check( R"({ "regions": {} })", Streaming::OFF, false, "false" );
	check( R"({ "regions": { "stream": "sometimes" } })", Streaming::OFF, false, "false" ); // invalid: unchanged

	ext::WorldRegionBehavior::Metadata metadata;
	uf::Serializer json; json.deserialize( uf::stl::string( R"({ "regions": { "policy": "path+view", "load": 30, "despawn": true, "entities": { "budget": 3, "ms": 1.5 }, "world": { "lod": true, "arrival": 6 }, "debug": { "log": true } } })" ) );
	uf::description::read( json, metadata );
	metadata.loaded();
	EXPECT_EQ( metadata.settings.policy, uf::stl::string( "path+view" ) );
	EXPECT_NEAR( metadata.settings.load, 30.0f, 1.0e-6f ); EXPECT_NEAR( metadata.settings.keep, -1.0f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.despawn ); EXPECT_FALSE( metadata.settings.evict );
	EXPECT_EQ( metadata.settings.entities.budget, 3u ); EXPECT_EQ( metadata.settings.entities.nodes, 6u ); EXPECT_NEAR( metadata.settings.entities.ms, 1.5f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.world.lod ); EXPECT_NEAR( metadata.settings.world.arrival, 6.0f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.debug.log );
	ext::json::Value saved;
	uf::property::save( metadata, saved );
	ext::WorldRegionBehavior::Metadata again;
	uf::Serializer back; (ext::json::Value&) back = saved;
	uf::description::read( back, again );
	again.loaded();
	for ( const auto& property : ext::WorldRegionBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );
})

// setting `regions.stream` by name re-resolves whether it streams
TEST(Region_AScenesWorldIsSetToStreamByItsPropertysName, {
	uf::Object self;
	auto& metadata = self.getComponent<ext::WorldRegionBehavior::Metadata>();
	EXPECT_EQ( uf::property::set( self, "regions.stream", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( metadata.settings.stream );
	EXPECT_EQ( uf::property::set( self, "regions.stream", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( metadata.settings.stream );
	EXPECT_EQ( uf::property::get( self, "regions.stream" ).as<bool>( true ), false );
	EXPECT_EQ( uf::property::set( self, "regions.stream", ext::json::Value( "auto" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( metadata.settings.stream, uf::renderer::caps().streams );
	EXPECT_EQ( uf::property::get( self, "regions.stream" ).as<uf::stl::string>( "" ), uf::stl::string( "auto" ) );
	EXPECT_FALSE( uf::property::set( self, "regions.stream", ext::json::Value( "sometimes" ) ).empty() );
})

namespace {
	// two regions of one node each, in a hand-built instance on its own root under the scene: region 0 a crate with a dynamic body (and a file child when
	// given), region 1 a plain node; the streaming behavior's metadata sits on a separate unbound entity, its functions called directly
	struct Away {
		uf::graph::ImportContext import;
		uf::Object* root = NULL;
		uf::Object self;
		explicit Away( bool detach, const uf::stl::string& child = "" ) {
			auto& scene = uf::scene::getCurrentScene();
			root = new uf::Object;
			scene.addChild( *root );
			root->setName( "zz regions away bench" );
			root->initialize();
			auto& instance = root->getComponent<uf::graph::Instance>();
			auto& holder = uf::graph::holderOf( import );
			instance.hold.home = &holder;
			instance.hold.alive = holder.getComponent<uf::graph::Resources>().mutex;
			uf::graph::tokenOf( *root );
			{
				auto& model = uf::graph::ownModel( import );
				model.uri = "zz_regions_away";
				model.root.children = { 0, 1 };
				auto& crate = uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "crate" ).set( "physics.type", "box" ).set( "physics.mass", 1.0f );
				if ( !child.empty() ) crate.child( child );
				uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "post" );
			}
			uf::graph::describe( import );
			instance.model = import.model;
			for ( int32_t node = 0; node < 2; ++node ) {
				uf::graph::makeSubtree( *root, node, *root );
				if ( auto* entity = uf::graph::entityOf( *root, node ) ) entity->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
			}
			auto& world = metadata();
			world.settings.entities.away = detach ? ext::WorldRegionBehavior::Away::DETACH : ext::WorldRegionBehavior::Away::DESTROY;
			for ( int32_t node = 0; node < 2; ++node ) {
				uf::region::Region region;
				region.key = 10 + node;
				region.bounds.lo = { node * 10.0f, 0, 0 }; region.bounds.hi = { node * 10.0f + 5.0f, 5, 5 }; region.bounds.valid = true;
				world.regions.map.add( region );
				world.regions.members.push_back( { node } );
			}
			world.root = root->getUid();
			world.nodes = 2;
			world.built = true;
		}
		~Away() {
			ext::WorldRegionBehavior::destroy( self ); // frees its detached entities
			root->queueDeletion();
		}
		ext::WorldRegionBehavior::Metadata& metadata() { return self.getComponent<ext::WorldRegionBehavior::Metadata>(); }
		uf::Object* crate() { return uf::graph::entityOf( *root, 0 ); }
		// a node's saved record, empty if none
		uf::stl::vector<uint8_t> recordOf( int32_t node ) {
			size_t complex = 0;
			for ( auto& entry : ext::WorldRegionBehavior::recordsOf( self, complex ) ) if ( entry.id == uf::graph::idOf( uf::graph::modelOf( *root ), node ) ) return entry.bytes;
			return {};
		}
		static bool markedForDeletion( uf::Object& entity ) { return entity.getComponent<uf::ObjectBehavior::Metadata>().system.markedForDeletion; }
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
	uf::physics::setVelocity( crate->getComponent<pod::PhysicsBody>(), { 0, 0, 2 } );
	const size_t uid = crate->getUid();

	EXPECT_EQ( (int) ext::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_TRUE( bench.crate() == crate );
	EXPECT_TRUE( uf::graph::despawned( *bench.root, 0 ) );
	EXPECT_FALSE( crate->hasParent() );
	EXPECT_FALSE( crate->hasComponent<pod::PhysicsBody>() && crate->getComponent<pod::PhysicsBody>().world );
	EXPECT_TRUE( uf::scene::getCurrentScene().findByUid( uid ) == NULL );
	EXPECT_FALSE( Away::markedForDeletion( *crate ) );
	EXPECT_EQ( bench.metadata().detached.count( uid ), size_t( 1 ) );
	EXPECT_TRUE( uf::graph::entityOf( *bench.root, 1 ) && uf::graph::entityOf( *bench.root, 1 )->hasParent() ); // the other region's stays

	EXPECT_EQ( ext::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	EXPECT_TRUE( bench.crate() == crate );
	EXPECT_FALSE( uf::graph::despawned( *bench.root, 0 ) );
	EXPECT_TRUE( crate->hasParent() && &crate->getParent() == bench.root );
	EXPECT_TRUE( uf::scene::getCurrentScene().findByUid( uid ) == crate );
	EXPECT_TRUE( crate->getComponent<pod::Transform<>>().reference == under );
	EXPECT_NEAR( crate->getComponent<pod::Transform<>>().position.x, 3.0f, 1.0e-6f );
	const auto& part = crate->getComponent<uf::graph::Part>();
	EXPECT_TRUE( part.root == bench.root && part.node == 0 && part.under == NULL );
	EXPECT_TRUE( crate->hasComponent<pod::PhysicsBody>() && crate->getComponent<pod::PhysicsBody>().world );
	if ( crate->hasComponent<pod::PhysicsBody>() ) EXPECT_NEAR( crate->getComponent<pod::PhysicsBody>().velocity.z, 2.0f, 1.0e-6f );
	EXPECT_TRUE( bench.metadata().detached.empty() );
})

// a save while a region is away records its entities the same whether detached, captured live, or destroyed, from their records
TEST(Region_ASaveWhileARegionIsAwayRecordsItsEntitiesDetachedOrDestroyed, {
	uf::stl::vector<uint8_t> saved[2];
	for ( int detach = 0; detach < 2; ++detach ) {
		Away bench( detach == 1 );
		auto* crate = bench.crate();
		if ( !crate ) { EXPECT_TRUE( crate != NULL ); return; }
		crate->getComponent<pod::Transform<>>().position = { 3, 0, 0 };
		const auto here = bench.recordOf( 0 );
		EXPECT_FALSE( here.empty() );
		EXPECT_EQ( (int) ext::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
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
	const size_t uid = crate->getUid();
	EXPECT_EQ( (int) ext::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_FALSE( Away::markedForDeletion( *crate ) );
	ext::WorldRegionBehavior::destroy( bench.self );
	EXPECT_TRUE( Away::markedForDeletion( *crate ) );
	EXPECT_TRUE( uf::Entity::find( uid ) == NULL );
	EXPECT_TRUE( bench.crate() == NULL );
	EXPECT_TRUE( uf::graph::despawned( *bench.root, 0 ) );
	EXPECT_FALSE( uf::graph::gone( *bench.root, 0 ) );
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
	const size_t uid = crate->getUid();
	EXPECT_EQ( (int) ext::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_EQ( uf::property::set( bench.self, "regions.entities.away", ext::json::Value( "destroy" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::property::get( bench.self, "regions.entities.away" ).as<uf::stl::string>( "" ), uf::stl::string( "destroy" ) );
	EXPECT_TRUE( Away::markedForDeletion( *crate ) );
	EXPECT_TRUE( uf::Entity::find( uid ) == NULL && bench.crate() == NULL );
	EXPECT_TRUE( uf::graph::despawned( *bench.root, 0 ) );
	EXPECT_TRUE( bench.metadata().detached.empty() );
	EXPECT_TRUE( bench.recordOf( 0 ) == moved );
	EXPECT_EQ( ext::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	EXPECT_TRUE( bench.crate() != NULL && bench.crate() != crate );
	EXPECT_TRUE( bench.recordOf( 0 ) == moved ); // waiting to be applied

	// detached again: a save loaded while away waits for it
	EXPECT_EQ( uf::property::set( bench.self, "regions.entities.away", ext::json::Value( "detach" ) ), uf::stl::string( "" ) );
	bench.metadata().waiting.clear();
	auto* again = bench.crate();
	if ( !again ) return;
	again->getComponent<pod::Transform<>>().position = {};
	EXPECT_EQ( (int) ext::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	uf::record::Entry entry;
	entry.id = uf::graph::idOf( uf::graph::modelOf( *bench.root ), 0 );
	entry.bytes = moved;
	ext::WorldRegionBehavior::place( bench.self, { entry } );
	EXPECT_NEAR( again->getComponent<pod::Transform<>>().position.x, 0.0f, 1.0e-6f ); // not while away
	EXPECT_EQ( bench.metadata().records.count( uf::graph::keyOf( uf::graph::modelOf( *bench.root ), 0 ) ), size_t( 1 ) );
	EXPECT_EQ( ext::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	EXPECT_TRUE( bench.crate() == again );
	EXPECT_EQ( bench.metadata().waiting.count( uf::graph::keyOf( uf::graph::modelOf( *bench.root ), 0 ) ), size_t( 1 ) );
})

// a reload makes its root a new instance with every node's entity: the streaming takes what is away from it again, and an away entity's record goes to
// the entity it makes; streamed by its own tick, from a viewer far from both regions (a scene with a player of its own has no place for one)
TEST_WHEN(Region_AReloadedInstancesAwayRegionsAreTakenAgainAndTheirRecordsKept, !uf::scene::getCurrentScene().findByName( "Player" ), {
	auto& scene = uf::scene::getCurrentScene();
	auto* viewer = new uf::Object;
	viewer->setName( "Player" );
	scene.addChild( *viewer );
	viewer->getComponent<pod::Transform<>>().position = { 1000, 0, 0 };
	scene.invalidateGraph();
	auto* root = new uf::Object;
	scene.addChild( *root );
	root->setName( "zz regions reload bench" );
	root->initialize();
	// region 10 the crate's, 11 the post's, as an importer lists them
	uf::graph::ImportContext import;
	{
		auto& model = uf::graph::ownModel( import );
		model.uri = "zz_regions_reload";
		model.root.children = { 0, 1 };
		uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "crate" ).set( "physics.type", "box" ).set( "physics.mass", 1.0f );
		uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "post" );
		ext::json::Value listed;
		ext::json::decode( listed, uf::stl::string( R"([ { "id": 10, "bounded": true, "min": [ 0, 0, 0 ], "max": [ 5, 5, 5 ] }, { "id": 11, "bounded": true, "min": [ 10, 0, 0 ], "max": [ 15, 5, 5 ] } ])" ) );
		uf::property::codecOf<uf::stl::vector<uf::region::Outline>>().read( &import.regions, listed );
		import.in = { { 0, 10 }, { 1, 11 } };
	}
	uf::graph::describe( import );
	auto& holder = uf::graph::holderOf( import );
	const auto instantiate = [&]{
		auto& instance = root->getComponent<uf::graph::Instance>();
		instance.hold.home = &holder;
		instance.hold.alive = holder.getComponent<uf::graph::Resources>().mutex;
		instance.model = import.model;
		uf::graph::tokenOf( *root );
		for ( int32_t node = 0; node < 2; ++node ) {
			uf::graph::makeSubtree( *root, node, *root );
			if ( auto* entity = uf::graph::entityOf( *root, node ) ) entity->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
		}
	};
	instantiate();
	auto& world = root->getComponent<ext::WorldRegionBehavior::Metadata>();
	world.settings.despawn = true;
	world.settings.cooldown = 0.0f;
	const auto look = [&]{ world.checkTime = 0.0; ext::WorldRegionBehavior::tick( *root ); };
	const auto key = uf::graph::keyOf( *import.model, 0 );
	if ( auto* crate = uf::graph::entityOf( *root, 0 ) ) crate->getComponent<pod::Transform<>>().position = { 3, 0, 0 };
	look();
	EXPECT_TRUE( uf::graph::despawned( *root, 0 ) && uf::graph::despawned( *root, 1 ) );
	const auto moved = world.records.count( key ) ? world.records[key] : uf::stl::vector<uint8_t>{};
	EXPECT_FALSE( moved.empty() );

	uf::graph::unload( *root ); // reloaded
	instantiate();
	EXPECT_FALSE( uf::graph::despawned( *root, 0 ) );
	look();
	EXPECT_TRUE( uf::graph::despawned( *root, 0 ) && uf::graph::despawned( *root, 1 ) ); // taken from the new instance
	EXPECT_TRUE( world.records.count( key ) && world.records[key] == moved );
	EXPECT_EQ( ext::WorldRegionBehavior::spawn( *root, 0 ), size_t( 1 ) );
	EXPECT_TRUE( world.waiting.count( key ) && world.waiting[key].bytes == moved );

	ext::WorldRegionBehavior::destroy( *root );
	root->queueDeletion();
	viewer->queueDeletion();
	scene.invalidateGraph();
})

// a node's file child taken with its node's region is not recorded as removed by the game (its node lets go of its entity first, so the child has no ID
// as it goes): it comes back with its node
TEST(Region_ANodesFileChildTakenWithItsRegionIsNotRecordedRemoved, {
	const uf::stl::string folder = "user://tmp/zz_region_child/";
	uf::vfs::mkdir( folder );
	const auto put = [&]( const char* name, const uf::stl::string& text ) { uf::vfs::write( folder + name, text.data(), text.size() ); uf::description::forget( folder + name ); };
	put( "child.json", "{\n\t\"name\": \"zz region child\"\n}\n" );
	put( "root.json", "{\n\t\"name\": \"zz regions away bench\"\n}\n" );
	Away bench( false, folder + "child.json" );
	// the root placed by a file: its nodes and their children have IDs
	auto& origin = bench.root->getComponent<uf::description::Origin>();
	origin.description = uf::description::load( folder + "root.json" );
	origin.fromFile = true;
	uf::Object* child = NULL;
	if ( auto* crate = bench.crate() ) crate->process( [&]( uf::Entity* e ) { if ( e->getName() == "zz region child" ) child = &e->as<uf::Object>(); } );
	EXPECT_TRUE( child != NULL );
	if ( !child ) return;
	const auto id = uf::description::idOf( *child );
	EXPECT_FALSE( id.empty() );
	auto& scene = uf::scene::getCurrentScene();
	EXPECT_EQ( (int) ext::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
	EXPECT_EQ( uf::record::goneOf( scene ).count( id ), size_t( 0 ) );
	EXPECT_EQ( ext::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
	child = NULL;
	if ( auto* crate = bench.crate() ) crate->process( [&]( uf::Entity* e ) { if ( e->getName() == "zz region child" ) child = &e->as<uf::Object>(); } );
	EXPECT_TRUE( child != NULL ); // made again with its node
	uf::record::unmark( scene, id );
	uf::vfs::remove( folder + "child.json" ); uf::vfs::remove( folder + "root.json" );
})

namespace {
	// the ground under what moves, far from anything else of the scene: a world of two draws, a room each (keys 10 and 11, x 5000..5005 and 5010..5015),
	// whose draw commands say whether they are in memory, and a graph's static mesh body to come (x 5020..5025); what moves is a box in a world of its
	// own under the root, stepped by the test, frozen and thawed by the streaming behavior's tick (on a separate unbound entity) as a scene's would be
	struct Ground {
		uf::graph::ImportContext import;
		uf::Object* root = NULL;
		uf::Object self;
		pod::World world;
		uf::stl::vector<uf::Object*> boxes;
		Ground() {
			auto& scene = uf::scene::getCurrentScene();
			root = new uf::Object;
			scene.addChild( *root );
			root->setName( "zz regions ground bench" );
			root->initialize();
			auto& instance = root->getComponent<uf::graph::Instance>();
			auto& holder = uf::graph::holderOf( import );
			instance.hold.home = &holder;
			instance.hold.alive = holder.getComponent<uf::graph::Resources>().mutex;
			uf::graph::tokenOf( *root );
			auto& resources = holder.getComponent<uf::graph::Resources>();
			{
				auto& model = uf::graph::ownModel( import );
				model.uri = "zz_regions_ground";
				model.root.children = { 0, 1 };
				model.meshes = { "zz_ground_world", "zz_ground_floor" };
				model.world = 0;
				model.streams.meshes["zz_ground_world"].buffers.emplace_back( pod::StreamRegion{ "zz_ground.bin", 0, 1 } ); // read from a stream: its draws stream
				uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "world" );
				uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "floor" ).set( "physics.type", uf::stl::string( "mesh" ) ).set( "physics.mass", 0.0f );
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
			uf::graph::describe( import );
			instance.model = import.model;
			// the floor's entity, its body to come with its mesh, as its graph leaves it until then; the world's none (its draws are what is read)
			auto& floor = *new uf::Object;
			root->addChild( floor );
			floor.setUid();
			floor.setName( "floor" );
			uf::graph::setEntity( *root, 1, &floor );
			floor.getComponent<pod::Transform<>>().position = { 5022.5f, 0, 2.5f };
			auto& object = floor.getComponent<uf::ObjectBehavior::Metadata>();
			object.physics.type = uf::ObjectBehavior::MESH;
			object.physics.mass = 0.0f;
			object.deserialized = true;
			auto& metadata = this->metadata();
			metadata.settings.stream = true;
			for ( int32_t room = 0; room < 2; ++room ) {
				uf::region::Region region;
				region.key = 10 + room;
				region.bounds.lo = { 5000.0f + room * 10, -1, 0 }; region.bounds.hi = { 5005.0f + room * 10, 5, 5 }; region.bounds.valid = true;
				metadata.regions.map.add( region );
				metadata.regions.members.push_back( {} );
			}
			metadata.regions.regionOf.assign( 2, uf::region::NONE );
			metadata.root = root->getUid();
			metadata.instance = instance.lifetime;
			metadata.nodes = 2;
			metadata.built = true;
		}
		~Ground() {
			ext::WorldRegionBehavior::destroy( self );
			for ( auto* box : boxes ) uf::physics::destroy( *box );
			root->queueDeletion();
		}
		ext::WorldRegionBehavior::Metadata& metadata() { return self.getComponent<ext::WorldRegionBehavior::Metadata>(); }
		pod::Primitive& draw( size_t i ) { return uf::graph::holderOf( import ).getComponent<uf::graph::Resources>().primitives["zz_ground_world"][i]; }
		// a 1 m box of 10 kg in the bench's own world, its bottom `above` its place
		uf::Object& box( const pod::Vector3f& at ) {
			auto* box = new uf::Object;
			root->addChild( *box );
			box->setUid();
			box->setName( "zz ground box" );
			box->getComponent<pod::Transform<>>().position = at;
			auto& body = uf::physics::create( world, *box, 10.0f );
			uf::physics::initialize( body, pod::AABB{ { -0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, 0.5f } } );
			uf::physics::update( body );
			boxes.push_back( box );
			return *box;
		}
		// static ground in the bench's world where a draw or the floor is
		void floorAt( float x ) {
			auto* floor = new uf::Object;
			root->addChild( *floor );
			auto& body = uf::physics::create( world, *floor, 0.0f );
			uf::physics::initialize( body, pod::AABB{ { x, -0.5f, 0 }, { x + 5, 0, 5 } } );
			uf::physics::update( body );
			boxes.push_back( floor );
		}
		void look() { metadata().ground.next = 0.0; ext::WorldRegionBehavior::settle( self ); } // (its tick's, with no viewer to look about)
		void step( int frames ) { for ( int i = 0; i < frames; ++i ) uf::physics::step( world, 1.0f / 60.0f ); }
		static float heightOf( uf::Object& e ) { return e.getComponent<pod::PhysicsBody>().transform->position.y; }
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
	EXPECT_TRUE( bench.metadata().grounding.count( far.getUid() ) == 1 );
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
	auto* floor = uf::graph::entityOf( *bench.root, 1 );
	EXPECT_TRUE( floor != NULL );
	if ( !floor ) return;
	auto& box = bench.box( { 5022, 0.5f, 2 } );
	bench.look();
	EXPECT_TRUE( box.frozen() );
	bench.step( 30 );
	EXPECT_NEAR( Ground::heightOf( box ), 0.5f, 1.0e-4f );

	// its body made, as the graph makes it from its mesh
	uf::Mesh mesh;
	mesh.bindIndirect<pod::DrawCommand>();
	mesh.bind<pod::Vertex_3F, uint32_t>();
	mesh.insertVertices<pod::Vertex_3F>( { { pod::Vector3f{ -2.5f, 0, -2.5f } }, { pod::Vector3f{ 2.5f, 0, -2.5f } }, { pod::Vector3f{ 2.5f, 0, 2.5f } }, { pod::Vector3f{ -2.5f, 0, 2.5f } } } );
	mesh.insertIndices<uint32_t>( { 0, 2, 1, 2, 0, 3 } );
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	mesh.insertIndirect( command );
	mesh.updateDescriptor();
	uf::physics::initialize( uf::physics::create( bench.world, *floor, 0.0f ), mesh );
	uf::physics::update( floor->getComponent<pod::PhysicsBody>() );
	bench.look();
	EXPECT_FALSE( box.frozen() );
	bench.step( 60 );
	EXPECT_NEAR( Ground::heightOf( box ), 0.5f, 5.0e-3f );
	uf::physics::destroy( *floor ); // (before its mesh goes)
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
		uf::hooks.call( "test:Region.Said", pod::payloads::sceneLoad{} );
		EXPECT_EQ( heard, 1 );
		EXPECT_EQ( (int) ext::WorldRegionBehavior::despawn( bench.self, 0 ), 1 );
		uf::hooks.call( "test:Region.Said", pod::payloads::sceneLoad{} );
		uf::hooks.call( "test:Region.Told" );
		uf::hooks.call( "test:Region.Told" );
		EXPECT_EQ( heard, 1 );
		EXPECT_EQ( told, 0 );
		EXPECT_EQ( ext::WorldRegionBehavior::spawn( bench.self, 0 ), size_t( 1 ) );
		EXPECT_EQ( told, detach ? 1 : 0 ); // destroyed: the crate made again bound none
		uf::hooks.call( "test:Region.Said", pod::payloads::sceneLoad{} );
		EXPECT_EQ( heard, detach ? 2 : 1 );
	}
})
