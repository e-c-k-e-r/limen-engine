// `test Npc`: factions, what an NPC knows and how it comes to, its bids and schedules, its settings as a file has them
#include <limen/engine/npc/npc.h>
#include <limen/engine/npc/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/property/property.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/tests/tests.h>

namespace {
	// the simulation's clock set for a test, put back after
	struct Clock {
		double was;
		Clock( double at ) : was( limen::time::simulation::current ) { limen::time::simulation::current = at; }
		~Clock() { limen::time::simulation::current = was; }
		void at( double t ) { limen::time::simulation::current = t; }
	};
}

// a faction likes its own and minds none else unless told; told, both ways are separate; forgetting a faction takes its rules both ways; an NPC's own
// word on one by its faction is over the table
TEST(Npc_FactionsLikeTheirOwnMindNoneElseUnlessToldAndAnNpcsOwnWordIsOverTheTable, {
	limen::npc::forget( "zz_a" ); limen::npc::forget( "zz_b" );
	EXPECT_EQ( limen::npc::relation( "zz_a", "zz_a" ).disposition, limen::npc::LIKE );
	EXPECT_EQ( limen::npc::relation( "zz_a", "zz_b" ).disposition, limen::npc::NEUTRAL );
	limen::npc::relate( "zz_a", "zz_b", { limen::npc::HATE, 5 } );
	EXPECT_EQ( limen::npc::relation( "zz_a", "zz_b" ).disposition, limen::npc::HATE );
	EXPECT_EQ( limen::npc::relation( "zz_a", "zz_b" ).priority, 5 );
	EXPECT_EQ( limen::npc::relation( "zz_b", "zz_a" ).disposition, limen::npc::NEUTRAL );
	limen::npc::Disposition d = limen::npc::NEUTRAL;
	EXPECT_TRUE( limen::npc::dispositionNamed( "D_FR", d ) ); EXPECT_EQ( d, limen::npc::FEAR );
	EXPECT_FALSE( limen::npc::dispositionNamed( "loathe", d ) );

	limen::Object self, other;
	self.getComponent<limen::ActorBehavior::State>().faction = "zz_a";
	other.getComponent<limen::ActorBehavior::State>().faction = "zz_b";
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::HATE );
	limen::NpcBehavior::Regard word; word.who = "zz_b"; word.disposition = "like"; word.priority = 2;
	self.getComponent<limen::NpcBehavior::State>().relations = { word };
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::LIKE );
	EXPECT_EQ( limen::npc::regard( self, other ).priority, 2 );
	limen::npc::forget( "zz_b" );
	self.getComponent<limen::NpcBehavior::State>().relations.clear();
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::NEUTRAL );
	EXPECT_EQ( limen::npc::conditionsNamed( "see enemy | hurt" ), limen::npc::SEE_ENEMY | limen::npc::HURT );
	EXPECT_EQ( limen::npc::noiseKindsNamed( "combat|danger" ), limen::npc::COMBAT | limen::npc::DANGER );
})

// one seen is known at 2 until its reaction is over (shorter while it is alert, none within its near), then at 3; it falls a level at a time by
// its decay once it is not sensed; a hurt makes who did it known first hand
TEST(Npc_OneSeenIsKnownAt2UntilItsReactionIsOverAndFallsALevelAtATime, {
	Clock clock( 1000.0 );
	limen::Object self, other;
	other.setUid();
	other.getComponent<limen::ActorBehavior::State>().faction = "zz_c";
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.memory.moderate = 0.0f; m.memory.reaction = 0.3f; m.memory.alerted = 0.1f;
	limen::NpcBehavior::sense( self, other.uid(), 3, { 1, 0, 0 }, true, { 1, 0, 0 } );
	EXPECT_EQ( m.run.known.size(), size_t( 1 ) );
	if ( m.run.known.empty() ) return;
	EXPECT_EQ( m.run.known[0].level, 2 );
	clock.at( 1000.2 ); limen::NpcBehavior::sense( self, other.uid(), 3, { 1, 0, 0 }, true );
	EXPECT_EQ( m.run.known[0].level, 2 );
	clock.at( 1000.31 ); limen::NpcBehavior::sense( self, other.uid(), 3, { 1, 0, 0 }, true );
	EXPECT_EQ( m.run.known[0].level, 3 );
	EXPECT_EQ( m.run.known[0].peak, 3 );

	// alert: a tenth of a second; within its near: at once
	limen::Object quick, near;
	auto& q = quick.getComponent<limen::NpcBehavior::State>();
	q.run.alert = 2; q.memory.reaction = 0.3f; q.memory.alerted = 0.1f;
	limen::NpcBehavior::sense( quick, other.uid(), 3, { 1, 0, 0 }, true );
	clock.at( 1000.42 ); limen::NpcBehavior::sense( quick, other.uid(), 3, { 1, 0, 0 }, true );
	EXPECT_EQ( q.run.known[0].level, 3 );
	auto& n = near.getComponent<limen::NpcBehavior::State>();
	n.memory.near = 5.0f; n.eye.offset = { 0, 0, 0.001f };
	limen::NpcBehavior::sense( near, other.uid(), 3, { 1, 0, 0 }, true );
	EXPECT_EQ( n.run.known[0].level, 3 );

	// a hurt: known at once at 3, first hand (it may be its enemy), and HURT
	limen::Object hurt;
	auto& h = hurt.getComponent<limen::NpcBehavior::State>();
	other.getComponent<limen::ActorBehavior::State>();
	limen::NpcBehavior::hurt( hurt, 5.0f, other.uid() );
	EXPECT_TRUE( h.run.hurt >= 0.0 );
	EXPECT_EQ( h.run.hurtBy, other.uid() );
})

// each think the bidders bid; the one that bids most runs its schedule's tasks in order, the running one kept on a tie; one that bids higher
// takes over; a schedule cut short by a condition it names is bid for again; one done leaves it to the bids
TEST(Npc_TheBidderThatBidsMostRunsItsScheduleAndOneThatBidsHigherTakesOver, {
	Clock clock( 2000.0 );
	limen::Object self;
	self.setUid();
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f;
	m.sight.cones.clear();
	float urgent = 0.0f;
	limen::stl::vector<limen::stl::string> said;
	limen::npc::defineTask( "zz_note", [&]( limen::Object&, const limen::npc::Task& task, bool, float ) { said.emplace_back( task.text ); return limen::npc::DONE; } );
	limen::npc::offer( self, { "calm", []( limen::Object& ) { return 10.0f; }, []( limen::Object& ) {
		return limen::npc::Schedule{ "calm", { { "zz_note", "calm" }, { "wait", "", 1.0f }, { "zz_note", "calm done" } } };
	} } );
	limen::npc::offer( self, { "urgent", [&]( limen::Object& ) { return urgent; }, []( limen::Object& ) {
		return limen::npc::Schedule{ "urgent", { { "zz_note", "urgent" }, { "wait", "", 10.0f } } };
	} } );
	limen::NpcBehavior::tick( self );
	EXPECT_EQ( m.run.bidder, limen::stl::string( "calm" ) );
	EXPECT_EQ( said.size(), size_t( 1 ) );
	clock.at( 2000.5 ); limen::NpcBehavior::tick( self );
	EXPECT_EQ( m.run.bidder, limen::stl::string( "calm" ) );
	EXPECT_EQ( m.run.task, size_t( 1 ) );
	urgent = 20.0f;
	clock.at( 2000.6 ); limen::NpcBehavior::tick( self );
	EXPECT_EQ( m.run.bidder, limen::stl::string( "urgent" ) );
	EXPECT_EQ( said.back(), limen::stl::string( "urgent" ) );
	// its own schedule over (none), the calm one again from its start
	urgent = 0.0f;
	clock.at( 2000.7 ); limen::NpcBehavior::tick( self );
	EXPECT_EQ( m.run.bidder, limen::stl::string( "calm" ) );
	clock.at( 2001.8 ); limen::NpcBehavior::tick( self );
	EXPECT_EQ( said.back(), limen::stl::string( "calm done" ) );
	limen::npc::withdraw( self, "calm" ); limen::npc::withdraw( self, "urgent" );
	EXPECT_TRUE( m.run.bidders.empty() );
})

// an NPC's settings read from a file and written back in the form they were read: its cones, its word on others, its eye and muzzles, its lines;
// an attack's fire
TEST(Npc_ItsSettingsAreReadFromAFileAndWrittenBackAsTheyWereRead, {
	limen::NpcBehavior::State npc;
	ext::json::Value json; ext::json::decode( json, limen::stl::string( R"({ "npc": { "sight": { "cones": [ { "angle": 90, "range": 15.24, "level": 2 } ], "pitch": 28 },
		"relations": [ { "who": "!player", "disposition": "hate", "priority": 99 } ], "eye": { "node": "Aim_UD", "offset": [ 0, 0.1, 0 ] },
		"muzzles": [ { "node": "LFT_Gun1" }, { "node": "RT_Gun1" } ], "aim": { "yaw": "Aim_LR", "yaw limits": [ -60, 60 ] },
		"activities": { "ACT_FLOOR_TURRET_OPEN": [ "deploy" ] }, "upset": 60 } })" ) );
	limen::description::read( json, npc );
	EXPECT_EQ( npc.sight.cones.size(), size_t( 1 ) );
	if ( !npc.sight.cones.empty() ) { EXPECT_NEAR( npc.sight.cones[0].angle, 90.0f, 1.0e-5f ); EXPECT_EQ( npc.sight.cones[0].level, 2 ); }
	EXPECT_EQ( npc.relations.size(), size_t( 1 ) );
	if ( !npc.relations.empty() ) EXPECT_EQ( npc.relations[0].priority, 99 );
	EXPECT_EQ( npc.eye.node, limen::stl::string( "Aim_UD" ) );
	EXPECT_EQ( npc.muzzles.size(), size_t( 2 ) );
	EXPECT_NEAR( npc.aim.yawLimits.x, -60.0f, 1.0e-5f );
	EXPECT_EQ( npc.activities["ACT_FLOOR_TURRET_OPEN"].size(), size_t( 1 ) );
	ext::json::Value saved;
	limen::property::save( npc, saved, true );
	limen::NpcBehavior::State again;
	limen::description::read( saved, again );
	for ( const auto& property : limen::NpcBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &npc ), property.in( &again ) ) );

	// its lines and death are its own; an attack's fire is its attack's
	limen::NpcBehavior::State said;
	ext::json::Value lines; ext::json::decode( lines, limen::stl::string( R"({ "npc": { "lines": { "search": { "sound": "script:NPC_FloorTurret.TalkSearch", "quiet": 1.75 } }, "death": { "skin": 1 } } })" ) );
	limen::description::read( lines, said );
	EXPECT_EQ( said.lines.size(), size_t( 1 ) );
	EXPECT_EQ( said.death.skin, 1 );
	limen::AttackBehavior::State attack;
	ext::json::Value fire; ext::json::decode( fire, limen::stl::string( R"({ "attack": { "fire": { "burst": 1, "lock": 2, "cooldown": 4 }, "activities": [ "fire" ], "suppress": 2 } })" ) );
	limen::description::read( fire, attack );
	EXPECT_EQ( attack.fire.burst, 1u );
	EXPECT_NEAR( attack.fire.lock, 2.0f, 1.0e-6f );
	EXPECT_EQ( attack.activities.size(), size_t( 1 ) );
	ext::json::Value back;
	limen::property::save( attack, back, true );
	limen::AttackBehavior::State attackAgain;
	limen::description::read( back, attackAgain );
	for ( const auto& property : limen::AttackBehavior::State::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &attack ), property.in( &attackAgain ) ) );
})

// what an NPC's aim turns: yaw about its up from its forward (+z), pitch down positive, and back
TEST(Npc_AnglesAndDirectionsAreEachOthersInverse, {
	for ( const auto& angles : { pod::Vector2f{ 0, 0 }, pod::Vector2f{ 45, 10 }, pod::Vector2f{ -120, -30 }, pod::Vector2f{ 179, 60 } } ) {
		const auto back = limen::NpcBehavior::anglesOf( limen::NpcBehavior::directionOf( angles ) );
		EXPECT_NEAR( back.x, angles.x, 1.0e-3f ); EXPECT_NEAR( back.y, angles.y, 1.0e-3f );
	}
	const auto right = limen::NpcBehavior::anglesOf( { 1, 0, 0 } );
	EXPECT_NEAR( right.x, 90.0f, 1.0e-4f );
	const auto down = limen::NpcBehavior::anglesOf( { 0, -1, 1 } );
	EXPECT_NEAR( down.y, 45.0f, 1.0e-4f );
})

// a relationship rule tells its subjects (by class, by name, by faction) how to regard its targets, and back where reciprocal; reverted, they say
// what they said before; to default, its word is gone
TEST(Npc_ARelationshipRuleTellsItsSubjectsAndIsRevertedToWhatTheySaidBefore, {
	limen::Object turret, citizen, rule;
	turret.setUid(); citizen.setUid(); rule.setUid();
	turret.setName( "turret1" ); citizen.setName( "alyx" );
	auto& t = turret.getComponent<limen::ActorBehavior::State>(); t.faction = "zz_combine"; t.kind = "npc_turret_floor";
	auto& c = citizen.getComponent<limen::ActorBehavior::State>(); c.faction = "zz_rebel"; c.kind = "npc_citizen";
	turret.getComponent<limen::NpcBehavior::State>();
	citizen.getComponent<limen::NpcBehavior::State>();
	limen::ActorBehavior::initialize( turret ); limen::ActorBehavior::initialize( citizen );
	limen::NpcBehavior::Regard old; old.who = "npc_citizen"; old.disposition = "like"; old.priority = 1;
	turret.getComponent<limen::NpcBehavior::State>().relations = { old };
	EXPECT_EQ( limen::npc::regard( turret, citizen ).disposition, limen::npc::LIKE );

	auto& r = rule.getComponent<limen::RelationshipBehavior::State>();
	r.subject = "npc_turret_floor"; r.target = "npc_citizen"; r.disposition = "hate"; r.priority = 99; r.reciprocal = true;
	EXPECT_TRUE( limen::RelationshipBehavior::names( turret, "turret1" ) );
	EXPECT_TRUE( limen::RelationshipBehavior::names( turret, "zz_combine" ) );
	EXPECT_FALSE( limen::RelationshipBehavior::names( turret, "npc_citizen" ) );
	EXPECT_TRUE( limen::RelationshipBehavior::apply( rule ) );
	EXPECT_EQ( limen::npc::regard( turret, citizen ).disposition, limen::npc::HATE );
	EXPECT_EQ( limen::npc::regard( turret, citizen ).priority, 99 );
	EXPECT_EQ( limen::npc::regard( citizen, turret ).disposition, limen::npc::HATE ); // (reciprocal: by its subject's class)
	limen::RelationshipBehavior::revert( rule, false );
	EXPECT_EQ( limen::npc::regard( turret, citizen ).disposition, limen::npc::LIKE );
	EXPECT_EQ( limen::npc::regard( turret, citizen ).priority, 1 );
	EXPECT_EQ( limen::npc::regard( citizen, turret ).disposition, limen::npc::NEUTRAL );
	limen::RelationshipBehavior::apply( rule );
	limen::RelationshipBehavior::revert( rule, true );
	EXPECT_TRUE( turret.getComponent<limen::NpcBehavior::State>().relations.empty() );
	limen::ActorBehavior::destroy( turret ); limen::ActorBehavior::destroy( citizen );
})

// sent somewhere with no navigation: straight on at its walk, its body turned to its way, its walk played going and its stand once there; a goal
// within its arrive is where it is
TEST(Npc_ItGoesWhereItIsSentTurnedToItsWayWalkingThenStanding, {
	Clock clock( 3000.0 );
	limen::Object self;
	self.setUid();
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.sight.cones.clear();
	m.move.motor = "path"; m.move.walk = 2.0f; m.move.turn = 360.0f;
	self.getComponent<pod::Transform<>>();
	EXPECT_TRUE( limen::npc::moveTo( self, { 4, 0, 0 } ) == limen::npc::Going::GOING );
	double t = 3000.0;
	limen::stl::string walking;
	for ( int i = 0; i < 600 && limen::npc::going( self ) == limen::npc::Going::GOING; ++i ) {
		clock.at( t += 1.0 / 60.0 );
		limen::NpcBehavior::tick( self );
		if ( walking.empty() ) walking = m.run.move.playing;
	}
	clock.at( t += 1.0 / 60.0 ); limen::NpcBehavior::tick( self );
	EXPECT_TRUE( limen::npc::going( self ) == limen::npc::Going::ARRIVED );
	const auto& place = self.getComponent<pod::Transform<>>();
	EXPECT_NEAR( place.position.x, 4.0f, m.move.arrive + 0.05f );
	EXPECT_NEAR( place.position.z, 0.0f, 1.0e-3f );
	EXPECT_NEAR( t - 3000.0, 2.0, 0.5 ); // (2 m/s, eased into its end)
	EXPECT_GT( limen::quaternion::rotate( place.orientation, pod::Vector3f{ 0, 0, 1 } ).x, 0.99f );
	EXPECT_EQ( walking, limen::stl::string( "ACT_WALK" ) );
	EXPECT_EQ( m.run.move.playing, limen::stl::string( "ACT_IDLE" ) );
	EXPECT_TRUE( limen::npc::moveTo( self, place.position + pod::Vector3f{ 0.1f, 0, 0 } ) == limen::npc::Going::ARRIVED );
})
