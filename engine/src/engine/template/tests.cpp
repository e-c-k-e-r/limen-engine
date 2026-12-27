// templates (`test Template`): its entities made about where it is told, each making's own names when they link to each other
#include "template.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/math/quaternion.h>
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
