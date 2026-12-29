// templates (`test Template`): its entities made about where it is told, each making's own names when they link to each other; a maker's counts
#include "template.h"
#include "../volume/behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include <limen/ext/json/json.h>
#include <limen/utils/tests/tests.h>

namespace {
	ext::json::Value json( const limen::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
}

TEST(Template_ItsEntitiesAreMadeAboutWhereItIsToldWithNamesOfTheirOwn, {
	limen::Object root;
	root.setUid();
	auto& self = root.createChild().as<limen::Object>();
	self.setUid();
	auto& m = self.getComponent<limen::TemplateBehavior::State>();
	// a light 1 m ahead of it and a relay that turns it on: they link to each other
	m.entities.emplace_back( ::json( R"({ "name": "lamp", "transform": { "position": [ 0, 0, 1 ] }, "metadata": { "io": { "name": "lamp" } } })" ) );
	m.entities.emplace_back( ::json( R"({ "name": "relay", "transform": { "position": [ 1, 0, 0 ] }, "metadata": { "io": { "name": "relay", "links": [ { "relation": "OnTrigger", "target": "lamp", "data": { "input": "TurnOn" } } ] } } })" ) );
	pod::Transform<> at;
	at.position = { 10, 0, 0 };
	at.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 3.14159265f / 2.0f ); // turned a quarter about up
	const auto made = limen::TemplateBehavior::make( self, at );
	EXPECT_EQ( made.size(), (size_t) 2 );
	if ( made.size() != 2 ) return;
	const auto lamp = made[0]->getComponent<pod::Transform<>>().position, relay = made[1]->getComponent<pod::Transform<>>().position;
	EXPECT_NEAR( lamp.x, 11.0f, 1.0e-4f ); EXPECT_NEAR( lamp.z, 0.0f, 1.0e-4f ); // (z turned onto x)
	EXPECT_NEAR( relay.x, 10.0f, 1.0e-4f ); EXPECT_NEAR( relay.z, -1.0f, 1.0e-4f );
	const auto& links = made[1]->getComponent<limen::io::Links>();
	EXPECT_TRUE( made[0]->getComponent<limen::io::Links>().name.starts_with( "lamp&" ) );
	EXPECT_EQ( links.links.size(), (size_t) 1 );
	if ( !links.links.empty() ) EXPECT_EQ( links.links[0].target, made[0]->getComponent<limen::io::Links>().name );
	// names kept as described
	m.names = true;
	const auto again = limen::TemplateBehavior::make( self, at );
	EXPECT_EQ( again.size(), (size_t) 2 );
	if ( !again.empty() ) EXPECT_EQ( again[0]->getComponent<limen::io::Links>().name, limen::stl::string( "lamp" ) );
	for ( auto* e : made ) root.removeChild( *e );
	for ( auto* e : again ) root.removeChild( *e );
	root.removeChild( self );
})

// one whose parent is another of its own is made under it, where it is about the template, and goes where that goes (Source's SpawnHierarchicalList)
TEST(Template_OneUnderAnotherOfItsOwnIsMadeUnderItWhereItIs, {
	limen::Object root;
	root.setUid();
	auto& self = root.createChild().as<limen::Object>();
	self.setUid();
	auto& m = self.getComponent<limen::TemplateBehavior::State>();
	// a ball 2 m over the template, under a housing 1 m ahead of it that is turned a quarter about up (listed after it)
	m.entities.emplace_back( ::json( R"({ "name": "ball", "transform": { "position": [ 0, 2, 1 ] }, "metadata": { "io": { "name": "ball" } } })" ) );
	m.entities.emplace_back( ::json( R"({ "name": "housing", "transform": { "position": [ 0, 0, 1 ], "rotation": { "axis": [ 0, 1, 0 ], "angle": 1.5707963 } }, "metadata": { "io": { "name": "housing" } } })" ) );
	m.parents = { "housing", "" };
	pod::Transform<> at;
	at.position = { 10, 0, 0 };
	const auto made = limen::TemplateBehavior::make( self, at );
	EXPECT_EQ( made.size(), (size_t) 2 );
	if ( made.size() != 2 ) return;
	EXPECT_TRUE( made[0]->hasParent() && &made[0]->getParent() == made[1] );
	auto world = limen::transform::flatten( made[0]->getComponent<pod::Transform<>>() );
	EXPECT_NEAR( world.position.x, 10.0f, 1.0e-4f ); EXPECT_NEAR( world.position.y, 2.0f, 1.0e-4f ); EXPECT_NEAR( world.position.z, 1.0f, 1.0e-4f );
	// the housing moved up a metre: the ball with it
	made[1]->getComponent<pod::Transform<>>().position.y += 1.0f;
	world = limen::transform::flatten( made[0]->getComponent<pod::Transform<>>() );
	EXPECT_NEAR( world.position.y, 3.0f, 1.0e-4f ); EXPECT_NEAR( world.position.x, 10.0f, 1.0e-4f );
	root.removeChild( *made[1] );
	root.removeChild( self );
})

// a maker on a template of its own makes as many alive at once and in all as it is told, another as one dies (Source's npc_template_maker)
TEST(Template_AMakerMakesAsManyAliveAtOnceAndInAllAsItIsTold, {
	limen::Object root;
	root.setUid();
	auto& self = root.createChild().as<limen::Object>();
	self.setUid();
	self.getComponent<limen::TemplateBehavior::State>().entities.emplace_back( ::json( R"({ "name": "made", "transform": { "position": [ 0, 0, 0 ] } })" ) );
	auto& m = self.getComponent<limen::MakerBehavior::State>();
	m.count = 2; m.alive = 1; m.every = 0.0f; m.on = true;
	const auto tick = [&]() { limen::MakerBehavior::tick( self ); };
	tick();
	EXPECT_EQ( m.run.spawned, 1u );
	tick(); // (one alive: no more)
	EXPECT_EQ( m.run.spawned, 1u );
	const auto first = m.run.made.empty() ? 0 : m.run.made.front();
	if ( auto* e = limen::Entity::find( first ) ) e->getComponent<limen::HealthBehavior::State>().run.dead = true;
	tick();
	EXPECT_EQ( m.run.spawned, 2u );
	EXPECT_EQ( m.run.made.size(), (size_t) 1 );
	if ( !m.run.made.empty() ) EXPECT_TRUE( m.run.made.front() != first );
	if ( auto* e = limen::Entity::find( m.run.made.empty() ? 0 : m.run.made.front() ) ) e->getComponent<limen::HealthBehavior::State>().run.dead = true;
	tick(); // (its count made: none more, all of them dead told)
	EXPECT_EQ( m.run.spawned, 2u );
	EXPECT_TRUE( m.run.made.empty() );
	EXPECT_TRUE( m.run.told );
	while ( root.getChildren().size() > 0 ) root.removeChild( *root.getChildren().back() );
})

// a maker with places makes at one of them that is ready (not again until its reuse is up), named as the place says, and none while all are
// waiting
TEST(Template_AMakerMakesAtItsPlacesEachReadyAgainAfterItsReuse, {
	const size_t key = 0x40B3000A;
	limen::Object root;
	root.setUid();
	limen::io::attach( root, key );
	auto& self = root.createChild().as<limen::Object>();
	self.setUid();
	limen::io::attach( self, key );
	self.getComponent<limen::TemplateBehavior::State>().entities.emplace_back( ::json( R"({ "name": "made", "transform": { "position": [ 0, 0, 0 ] } })" ) );
	limen::Object near, far;
	for ( auto* place : { &near, &far } ) {
		place->setUid();
		limen::description::describe( *place, ::json( place == &near ? R"({ "io": { "name": "zz_place" }, "spawnPlace": { "reuse": 5, "rename": "zz_renamed" } })" : R"({ "io": { "name": "zz_place" }, "spawnPlace": { "reuse": 5 } })" ) );
		place->getComponent<pod::Transform<>>().position = { place == &near ? 10.0f : 20.0f, 0, 0 };
		limen::io::attach( *place, key );
		limen::SpawnPlaceBehavior::initialize( *place );
	}
	auto& m = self.getComponent<limen::MakerBehavior::State>();
	m.count = 0; m.alive = 0; m.every = 0.0f; m.on = true; m.places = "zz_place";
	const double was = limen::time::current;
	limen::time::current = 100.0;
	const auto madeAt = [&]() { auto* e = limen::Entity::find( m.run.made.back() ); return e ? limen::transform::flatten( e->getComponent<pod::Transform<>>() ).position.x : -1.0f; };
	limen::MakerBehavior::tick( self );
	EXPECT_EQ( m.run.spawned, 1u );
	const float first = madeAt();
	EXPECT_TRUE( first == 10.0f || first == 20.0f );
	limen::MakerBehavior::tick( self );
	EXPECT_EQ( m.run.spawned, 2u );
	EXPECT_NEAR( madeAt(), first == 10.0f ? 20.0f : 10.0f, 1.0e-4f ); // (the other: the first waits)
	for ( const size_t uid : m.run.made ) if ( auto* e = limen::Entity::find( uid ); e && limen::transform::flatten( e->getComponent<pod::Transform<>>() ).position.x == 10.0f ) EXPECT_EQ( e->getComponent<limen::io::Links>().name, limen::stl::string( "zz_renamed" ) );
	limen::MakerBehavior::tick( self );
	EXPECT_EQ( m.run.spawned, 2u ); // (both waiting)
	limen::time::current = 106.0;
	limen::MakerBehavior::tick( self );
	EXPECT_EQ( m.run.spawned, 3u );
	limen::time::current = was;
	for ( auto* e : { &root, &self, &near, &far } ) limen::io::detach( *e );
	while ( root.getChildren().size() > 0 ) root.removeChild( *root.getChildren().back() );
	limen::io::forget( key );
})
