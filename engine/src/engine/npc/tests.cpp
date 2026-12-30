// `test Npc`: factions, what an NPC knows and how it comes to, its bids and schedules, its settings as a file has them
#include <limen/engine/npc/npc.h>
#include <limen/engine/npc/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/property/property.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/quaternion.h>
#include <limen/engine/io/io.h>
#include <limen/ext/json/json.h>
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
	ext::json::Value lines; ext::json::decode( lines, limen::stl::string( R"({ "npc": { "lines": { "search": { "sounds": [ "script:NPC_FloorTurret.TalkSearch" ], "quiet": 1.75, "again": [ 2, 3 ] } }, "death": { "skin": 1 } } })" ) );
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

// capped (Dark's AI_AlertCap): it comes to know one no better than its `most`, and at 0 heeds none, a hurt either
TEST(Npc_ItComesToKnowOneNoBetterThanItsMost, {
	Clock clock( 4000.0 );
	limen::Object self, other;
	other.setUid();
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.memory.moderate = 0.0f; m.memory.reaction = 0.0f; m.memory.alerted = 0.0f;
	m.memory.most = 2;
	limen::NpcBehavior::sense( self, other.uid(), 3, { 1, 0, 0 }, true, { 1, 0, 0 } );
	EXPECT_EQ( m.run.known.size(), size_t( 1 ) );
	if ( !m.run.known.empty() ) EXPECT_EQ( m.run.known[0].level, 2 );
	limen::Object docile;
	auto& d = docile.getComponent<limen::NpcBehavior::State>();
	d.memory.most = 0;
	limen::NpcBehavior::sense( docile, other.uid(), 3, { 1, 0, 0 }, true, { 1, 0, 0 } );
	other.getComponent<limen::ActorBehavior::State>();
	limen::NpcBehavior::hurt( docile, 5.0f, other.uid() );
	EXPECT_TRUE( d.run.known.empty() );
})

// hurt, it flinches over what it does (its flinch's bid over its fight's): once a hurt, again for another
TEST(Npc_HurtItFlinchesOnceAHurt, {
	Clock clock( 5000.0 );
	limen::Object self;
	self.setUid();
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f;
	m.sight.cones.clear();
	m.activities = { { "flinch", { "zz_flinch" } } };
	limen::FlinchBehavior::initialize( self );
	auto& f = self.getComponent<limen::FlinchBehavior::State>();
	limen::NpcBehavior::tick( self );
	EXPECT_TRUE( f.run.flinched < 0.0 ); // (not hurt)
	clock.at( 5000.1 ); limen::NpcBehavior::hurt( self, 5.0f, 0 ); limen::NpcBehavior::tick( self );
	EXPECT_NEAR( f.run.flinched, 5000.1, 1.0e-6 );
	clock.at( 5000.2 ); limen::NpcBehavior::tick( self );
	EXPECT_NEAR( f.run.flinched, 5000.1, 1.0e-6 ); // (the same hurt: once)
	clock.at( 5000.4 ); limen::NpcBehavior::hurt( self, 5.0f, 0 ); limen::NpcBehavior::tick( self );
	EXPECT_NEAR( f.run.flinched, 5000.4, 1.0e-6 );
	limen::FlinchBehavior::destroy( self );
	EXPECT_TRUE( m.run.bidders.empty() );
})

// it says what it comes to: the same one not again before its `again` is up; nothing over what it is saying unless it matters more (that cuts
// it short); its chatter where it stays (its first after a while: not all at once as a map starts); not over an ally talking near it
TEST(Npc_ItSaysWhatItComesToNotTooOftenAndAHigherLineCutsItShort, {
	Clock clock( 6000.0 );
	limen::Object self;
	self.setUid();
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f;
	m.sight.cones.clear();
	const auto line = []( const char* sound, float quiet, pod::Vector2f again, int32_t priority ) { limen::NpcBehavior::Line l; l.sounds = { sound }; l.quiet = quiet; l.again = again; l.priority = priority; return l; };
	m.lines = { { "found", line( "zz_found", 1, { 5, 5 }, 0 ) }, { "hurt", line( "zz_hurt", 1, { 0, 0 }, 1 ) }, { "lost", line( "zz_lost", 1, { 0, 0 }, 0 ) }, { "at 0", line( "zz_idle", 0.5f, { 2, 2 }, 0 ) } };
	limen::npc::line( self, "found" );
	EXPECT_NEAR( m.run.talked, 6001.0, 1.0e-6 );
	clock.at( 6000.5 ); limen::npc::line( self, "lost" );
	EXPECT_NEAR( m.run.talked, 6001.0, 1.0e-6 ); // (saying something as weighty)
	limen::npc::line( self, "hurt" );
	EXPECT_NEAR( m.run.talked, 6001.5, 1.0e-6 );
	EXPECT_EQ( m.run.saying.priority, 1 );
	clock.at( 6002.0 ); limen::npc::line( self, "found" );
	EXPECT_NEAR( m.run.talked, 6001.5, 1.0e-6 ); // (not again within its 5 s)
	clock.at( 6005.1 ); limen::npc::line( self, "found" );
	EXPECT_NEAR( m.run.talked, 6006.1, 1.0e-6 );

	// its chatter at 0: none at its first think, then every 2 s
	limen::Object quiet;
	quiet.setUid();
	auto& q = quiet.getComponent<limen::NpcBehavior::State>();
	q.think = q.idle = 0.1f; q.sight.cones.clear();
	q.lines = { { "at 0", line( "zz_idle", 0.5f, { 2, 2 }, 0 ) } };
	clock.at( 6010.0 ); limen::NpcBehavior::tick( quiet );
	EXPECT_TRUE( q.run.talked < 6010.0 );
	clock.at( 6012.05 ); limen::NpcBehavior::tick( quiet );
	EXPECT_NEAR( q.run.talked, 6012.55, 1.0e-6 );

	// allies a metre apart: one talking, the other says nothing over it (forced, it does)
	limen::Object a, b;
	a.setUid(); b.setUid();
	for ( auto* e : { &a, &b } ) { e->getComponent<limen::ActorBehavior::State>().faction = "zz_s"; auto& n = e->getComponent<limen::NpcBehavior::State>(); n.lines = { { "found", line( "zz_found", 2, { 0, 0 }, 0 ) } }; n.apart = 10.0f; }
	b.getComponent<pod::Transform<>>().position = { 1, 0, 0 };
	a.getComponent<pod::Transform<>>();
	clock.at( 6020.0 ); limen::npc::line( a, "found" );
	EXPECT_NEAR( a.getComponent<limen::NpcBehavior::State>().run.talked, 6022.0, 1.0e-6 );
	limen::npc::line( b, "found" );
	EXPECT_TRUE( b.getComponent<limen::NpcBehavior::State>().run.talked < 6020.0 );
	limen::npc::line( b, "found", true );
	EXPECT_NEAR( b.getComponent<limen::NpcBehavior::State>().run.talked, 6022.0, 1.0e-6 );
	clock.at( 6030.0 ); limen::npc::line( b, "found" ); // (its quiet over: the list keeps none of them)
})

// it performs a scene it is told to, its steps in turn over what it does (a property set, a wait, an output); once done, not again where it is
// once; one whose watch has no player to see waits
TEST(Npc_ItPerformsAScenesStepsInTurnWhenItIsToldTo, {
	Clock clock( 7000.0 );
	limen::Object self;
	self.setUid();
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f;
	m.sight.cones.clear();
	auto& s = self.getComponent<limen::PerformBehavior::State>();
	limen::PerformBehavior::Scene scene;
	scene.name = "zz_signal";
	limen::PerformBehavior::Step set; set.kind = "set"; set.what = "npc.memory.most"; set.value = "1";
	limen::PerformBehavior::Step wait; wait.kind = "wait"; wait.number = 0.5f;
	limen::PerformBehavior::Step die; die.kind = "zz_unknown"; // (a kind it does not know: passed by)
	scene.steps = { set, wait, die };
	s.scenes = { scene };
	limen::PerformBehavior::initialize( self );
	limen::NpcBehavior::tick( self );
	EXPECT_TRUE( m.run.bidder.empty() ); // (not told)
	EXPECT_FALSE( limen::PerformBehavior::perform( self, "zz_nothing" ) );
	EXPECT_TRUE( limen::PerformBehavior::perform( self, "ZZ_Signal" ) ); // (its name as signals have it, any case)
	clock.at( 7000.1 ); limen::NpcBehavior::tick( self );
	EXPECT_EQ( m.run.bidder, limen::stl::string( "perform.scene" ) );
	EXPECT_EQ( m.memory.most, 1 ); // (its first step at once)
	EXPECT_EQ( s.run.step, size_t( 1 ) );
	clock.at( 7000.7 ); limen::NpcBehavior::tick( self );
	EXPECT_EQ( s.run.scene, -1 ); // (done)
	EXPECT_FALSE( limen::PerformBehavior::perform( self, "zz_signal" ) ); // (once)
	limen::PerformBehavior::destroy( self );
})

// a scene that teleports it to a place (turned as the place is), links it to it and has it forget what it knew; a watch of itself then sees it
// come within its place's reach, and its scene starts
TEST(Npc_ItTeleportsLinksAndForgetsInASceneAndItsOwnWatchSeesItCome, {
	Clock clock( 7100.0 );
	const size_t key = 0x40B20001;
	limen::Object spot;
	spot.setUid();
	ext::json::Value named;
	ext::json::decode( named, limen::stl::string( R"({ "io": { "name": "zz_spot" } })" ) );
	limen::description::describe( spot, named );
	limen::io::attach( spot, key );
	auto& there = spot.getComponent<pod::Transform<>>();
	there.position = { 5, 0, 2 };
	there.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.0f );
	limen::Object self;
	self.setUid();
	limen::io::attach( self, key );
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f;
	m.sight.cones.clear();
	m.move.motor = "none";
	self.getComponent<pod::Transform<>>();
	m.run.known.emplace_back(); m.run.known.back().uid = 99; m.run.enemy = 99;
	auto& s = self.getComponent<limen::PerformBehavior::State>();
	limen::PerformBehavior::Scene go, arrive;
	go.name = "zz_go";
	limen::PerformBehavior::Step teleport; teleport.kind = "teleport"; teleport.what = "zz_spot";
	limen::PerformBehavior::Step link; link.kind = "link"; link.what = "zz_relation"; link.value = "zz_spot";
	limen::PerformBehavior::Step forget; forget.kind = "forget";
	go.steps = { teleport, link, forget };
	arrive.name = "zz_arrive";
	arrive.watch.radius = 1.0f; arrive.watch.height = 1.0f; arrive.watch.at = "zz_spot"; arrive.watch.self = true;
	limen::PerformBehavior::Step hush; hush.kind = "set"; hush.what = "npc.silent"; hush.value = "true";
	arrive.steps = { hush };
	s.scenes = { go, arrive };
	limen::PerformBehavior::initialize( self );
	limen::NpcBehavior::tick( self );
	EXPECT_TRUE( m.run.bidder.empty() ); // (far from its place, not told)
	EXPECT_TRUE( limen::PerformBehavior::perform( self, "zz_go" ) );
	clock.at( 7100.1 ); limen::NpcBehavior::tick( self );
	const auto& here = self.getComponent<pod::Transform<>>();
	EXPECT_NEAR( here.position.x, 5.0f, 1.0e-5f ); EXPECT_NEAR( here.position.z, 2.0f, 1.0e-5f );
	EXPECT_NEAR( here.orientation.y, there.orientation.y, 1.0e-5f );
	EXPECT_EQ( limen::io::linksOf( self, "zz_relation" ).size(), (size_t) 1 );
	EXPECT_TRUE( m.run.known.empty() ); EXPECT_EQ( m.run.enemy, (size_t) 0 );
	EXPECT_FALSE( m.silent );
	clock.at( 7100.2 ); limen::NpcBehavior::tick( self );
	clock.at( 7100.3 ); limen::NpcBehavior::tick( self );
	EXPECT_TRUE( m.silent ); // (its own watch: there)
	limen::PerformBehavior::destroy( self );
	limen::io::detach( self ); limen::io::detach( spot ); limen::io::forget( key );
})

// a cue has the NPC it names perform its scene as it is told to begin: the scene's cue steps fire its outputs; its first steps alone as it is told
// to move to its place; cancelled, the NPC performs it no longer and the cue says so; once begun wholly, not again
TEST(Npc_ACueHasTheNpcItNamesPerformItsSceneAndFiresItsOutputs, {
	Clock clock( 7200.0 );
	const size_t key = 0x40B20002;
	limen::stl::vector<limen::stl::string> log;
	limen::Object self;
	self.setUid();
	ext::json::Value named;
	ext::json::decode( named, limen::stl::string( R"({ "io": { "name": "zz_actor" } })" ) );
	limen::description::describe( self, named );
	limen::io::attach( self, key );
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f;
	m.sight.cones.clear();
	m.move.motor = "none";
	self.getComponent<pod::Transform<>>();
	self.getComponent<limen::PerformBehavior::State>();
	limen::PerformBehavior::initialize( self );
	limen::Object cue;
	cue.setUid();
	ext::json::Value cued;
	ext::json::decode( cued, limen::stl::string( R"({ "io": { "name": "zz_cue", "links": [ { "relation": "OnBeginSequence", "target": "!self", "data": { "input": "Logged", "parameter": "begin" } },
		{ "relation": "OnEndSequence", "target": "!self", "data": { "input": "Logged", "parameter": "end" } }, { "relation": "OnCancelSequence", "target": "!self", "data": { "input": "Logged", "parameter": "cancel" } } ] },
		"cue": { "who": "zz_actor", "waiting": { "name": "zz_waiting", "priority": 90, "steps": [ { "kind": "wait", "number": 0.2 } ] },
		"scene": { "name": "zz_scripted", "priority": 90, "steps": [ { "kind": "wait", "number": 0.2 }, { "kind": "cue", "what": "OnBeginSequence" },
		{ "kind": "wait", "number": 0.5 }, { "kind": "cue", "what": "OnEndSequence" } ] } } })" ) );
	limen::description::describe( cue, cued );
	limen::io::attach( cue, key );
	limen::CueBehavior::initialize( cue );
	limen::io::declare( cue, limen::io::Input{ "Logged", limen::io::Kind::STRING, "", [&]( limen::Entity&, const limen::io::Message& msg ) { log.emplace_back( msg.parameter.text ); } } );
	auto* io = limen::io::stateOf( self );
	double ioClock = 50.0;
	io->clock = &ioClock;
	const auto step = [&]( double t ) { clock.at( t ); ioClock += 0.1; limen::NpcBehavior::tick( self ); limen::io::tick( *io ); };
	// moved to its place: its waiting alone, then nothing
	limen::io::Message move; move.input = "MoveToPosition"; limen::io::input( cue, move ); limen::io::tick( *io );
	EXPECT_EQ( limen::PerformBehavior::cueOf( self ), cue.uid() );
	for ( double t = 7200.1; t < 7200.6; t += 0.1 ) step( t );
	EXPECT_TRUE( log.empty() );
	// begun: its outputs as its steps come to them
	limen::io::Message begin; begin.input = "BeginSequence"; limen::io::input( cue, begin ); limen::io::tick( *io );
	for ( double t = 7200.7; t < 7201.0; t += 0.1 ) step( t );
	EXPECT_TRUE( log == limen::stl::vector<limen::stl::string>( { "begin" } ) );
	for ( double t = 7201.0; t < 7201.8; t += 0.1 ) step( t );
	EXPECT_TRUE( log == limen::stl::vector<limen::stl::string>( { "begin", "end" } ) );
	EXPECT_EQ( limen::PerformBehavior::cueOf( self ), (size_t) 0 );
	// once: begun again, nothing; another given and cancelled says so
	EXPECT_FALSE( limen::CueBehavior::begin( cue ) );
	auto& again = cue.getComponent<limen::CueBehavior::State>();
	again.again = true;
	EXPECT_TRUE( limen::CueBehavior::begin( cue ) );
	step( 7201.9 );
	limen::io::Message stop; stop.input = "CancelSequence"; limen::io::input( cue, stop ); limen::io::tick( *io );
	EXPECT_TRUE( log == limen::stl::vector<limen::stl::string>( { "begin", "end", "cancel" } ) );
	EXPECT_EQ( limen::PerformBehavior::cueOf( self ), (size_t) 0 );
	// read back from a record mid-way: its cue gives it its scene again at its next think
	self.getComponent<limen::PerformBehavior::State>().run.resume = cue.uid();
	step( 7202.5 );
	EXPECT_EQ( limen::PerformBehavior::cueOf( self ), cue.uid() );
	EXPECT_EQ( self.getComponent<limen::PerformBehavior::State>().run.resume, (size_t) 0 );
	limen::PerformBehavior::destroy( self );
	limen::io::detach( self ); limen::io::detach( cue ); limen::io::forget( key );
})

// an NPC's word that holds while a quest bit is set (Source's metrocop and gordon_precriminal): over the table while it is set, not once it is
// cleared, nor for its `provoked` seconds after the one it regards hurt it
TEST(Npc_AWordThatHoldsWhileAQuestBitIsSetAndUntilItIsHurt, {
	Clock clock( 7300.0 );
	const size_t key = 0x40B20003;
	limen::npc::forget( "zz_a" ); limen::npc::forget( "zz_b" );
	limen::npc::relate( "zz_a", "zz_b", { limen::npc::HATE, 0 } );
	limen::Object self, other;
	self.setUid(); other.setUid();
	limen::io::attach( self, key );
	auto* io = limen::io::stateOf( self );
	self.getComponent<limen::ActorBehavior::State>().faction = "zz_a";
	other.getComponent<limen::ActorBehavior::State>().faction = "zz_b";
	limen::NpcBehavior::Regard tolerated; tolerated.who = "zz_b"; tolerated.disposition = "neutral"; tolerated.quest = "zz_precriminal"; tolerated.provoked = 5.0f;
	auto& m = self.getComponent<limen::NpcBehavior::State>();
	m.relations = { tolerated };
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::HATE ); // (its bit clear)
	limen::io::quest( *io, "zz_precriminal", 1 );
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::NEUTRAL );
	m.run.provoked = 7300.0; m.run.provokedBy = other.uid();
	clock.at( 7302.0 );
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::HATE ); // (provoked)
	clock.at( 7306.0 );
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::NEUTRAL );
	limen::io::quest( *io, "zz_precriminal", 0 );
	EXPECT_EQ( limen::npc::regard( self, other ).disposition, limen::npc::HATE );
	limen::npc::forget( "zz_a" ); limen::npc::forget( "zz_b" );
	limen::io::detach( self ); limen::io::forget( key );
})

// one hurt by one its allies tolerate: those that see it within its `shared` reach are provoked as it is, and know the one that did it as it
// does, where it was, enough to make it their enemy unseen (Source's squad); one past its reach is not
TEST(Npc_AnAllyThatSeesItHurtIsProvokedAsItIs, {
	Clock clock( 7400.0 );
	const size_t key = 0x40B20009;
	limen::npc::forget( "zz_a" ); limen::npc::forget( "zz_b" );
	limen::npc::relate( "zz_a", "zz_b", { limen::npc::HATE, 0 } );
	limen::Object self, near, far, attacker;
	limen::NpcBehavior::Regard tolerated; tolerated.who = "zz_b"; tolerated.disposition = "neutral"; tolerated.provoked = 15.0f;
	const std::pair<limen::Object*, float> placed[] = { { &self, 0.0f }, { &near, 5.0f }, { &far, 30.0f }, { &attacker, -10.0f } };
	for ( const auto& [ e, x ] : placed ) {
		e->setUid();
		limen::io::attach( *e, key );
		limen::ActorBehavior::initialize( *e );
		e->getComponent<limen::ActorBehavior::State>().faction = e == &attacker ? "zz_b" : "zz_a";
		e->getComponent<pod::Transform<>>().position = { x, 0, 0 };
		if ( e == &attacker ) continue;
		auto& m = e->getComponent<limen::NpcBehavior::State>();
		m.on = true; m.relations = { tolerated }; m.memory.shared = 13.0f;
	}
	EXPECT_EQ( limen::npc::regard( near, attacker ).disposition, limen::npc::NEUTRAL );
	limen::NpcBehavior::hurt( self, 5.0f, attacker.uid() );
	EXPECT_EQ( limen::npc::regard( self, attacker ).disposition, limen::npc::HATE );
	EXPECT_EQ( limen::npc::regard( near, attacker ).disposition, limen::npc::HATE );
	EXPECT_EQ( limen::npc::regard( far, attacker ).disposition, limen::npc::NEUTRAL );
	EXPECT_EQ( near.getComponent<limen::NpcBehavior::State>().run.known.size(), (size_t) 1 );
	if ( !near.getComponent<limen::NpcBehavior::State>().run.known.empty() ) {
		const auto& told = near.getComponent<limen::NpcBehavior::State>().run.known.front();
		EXPECT_EQ( (int) told.level, 3 );
		EXPECT_TRUE( told.seen >= 0.0 );
		EXPECT_NEAR( told.at.x, -10.0f, 1.0e-3f ); // (where the one that did it was)
	}
	EXPECT_TRUE( far.getComponent<limen::NpcBehavior::State>().run.known.empty() );
	EXPECT_EQ( near.getComponent<limen::NpcBehavior::State>().run.hurt, -1.0 ); // (provoked, not hurt)
	clock.at( 7416.0 );
	EXPECT_EQ( limen::npc::regard( near, attacker ).disposition, limen::npc::NEUTRAL );
	for ( const auto& [ e, x ] : placed ) { limen::ActorBehavior::destroy( *e ); limen::io::detach( *e ); }
	limen::npc::forget( "zz_a" ); limen::npc::forget( "zz_b" );
	limen::io::forget( key );
})

// a busy goal sends the NPC it names to the nearest free busy spot within its reach that it has the clips of as it is activated, the spot's scene
// given it by the spot;
// deactivated, it lets it go and the spot is free again
TEST(Npc_ABusyGoalSendsItsNpcToTheNearestFreeSpotAndLetsItGo, {
	Clock clock( 7400.0 );
	const size_t key = 0x40B20004;
	const auto make = [&]( limen::Object& e, const char* json, const pod::Vector3f& at ) {
		e.setUid();
		ext::json::Value d; ext::json::decode( d, limen::stl::string( json ) ); limen::description::describe( e, d );
		e.getComponent<pod::Transform<>>().position = at;
		limen::io::attach( e, key );
	};
	limen::Object npc, near, far, goal;
	make( npc, R"({ "io": { "name": "zz_busy_npc" } })", { 0, 0, 0 } );
	npc.getComponent<limen::NpcBehavior::State>().move.motor = "none";
	npc.getComponent<limen::NpcBehavior::State>().activities["zz_idle"] = { "zz_idle_clip" }; // (what it can be busy with)
	limen::PerformBehavior::initialize( npc );
	make( near, R"({ "busySpot": { "scene": { "name": "zz_lean", "priority": 40, "steps": [ { "kind": "loop", "what": "zz_idle" } ] } } })", { 2, 0, 0 } );
	make( far, R"({ "busySpot": { "scene": { "name": "zz_far", "priority": 40, "steps": [ { "kind": "loop", "what": "zz_idle" } ] } } })", { 20, 0, 0 } );
	limen::Object other;
	make( other, R"({ "busySpot": { "scene": { "name": "zz_bench", "priority": 40, "steps": [ { "kind": "loop", "what": "zz_sit" } ] } } })", { 1, 0, 0 } ); // (nearer, but not its)
	limen::BusySpotBehavior::initialize( other );
	limen::BusySpotBehavior::initialize( near ); limen::BusySpotBehavior::initialize( far );
	make( goal, R"({ "busy": { "who": "zz_busy_npc", "within": 10 } })", { 0, 0, 0 } );
	limen::BusyBehavior::initialize( goal );
	EXPECT_EQ( limen::BusyBehavior::activate( goal ), (size_t) 1 );
	EXPECT_EQ( limen::PerformBehavior::cueOf( npc ), near.uid() );
	EXPECT_EQ( near.getComponent<limen::BusySpotBehavior::State>().run.taken, npc.uid() );
	EXPECT_EQ( limen::BusyBehavior::activate( goal ), (size_t) 0 ); // (busy already)
	limen::BusyBehavior::deactivate( goal );
	EXPECT_EQ( limen::PerformBehavior::cueOf( npc ), (size_t) 0 );
	EXPECT_EQ( near.getComponent<limen::BusySpotBehavior::State>().run.taken, (size_t) 0 );
	limen::PerformBehavior::destroy( npc );
	for ( auto* e : { &npc, &near, &far, &other, &goal } ) limen::io::detach( *e );
	limen::io::forget( key );
})

// one a busy goal is told of (ForceThisNPCToActBusy) is busy at the nearest free spot for the spot's time, then comes away (OnNPCFinishedBusy);
// sent off (ForceThisNPCToLeave), it goes to a way out by its busy's way out, and is there (OnNPCLeft) before it leaves the world
TEST(Npc_OneToldOfIsBusyForTheSpotsTimeThenSentOffToAWayOut, {
	Clock clock( 7600.0 );
	const size_t key = 0x40B2000A;
	limen::stl::vector<limen::stl::string> log;
	const auto make = [&]( limen::Object& e, const char* json, const pod::Vector3f& at ) {
		e.setUid();
		ext::json::Value d; ext::json::decode( d, limen::stl::string( json ) ); limen::description::describe( e, d );
		e.getComponent<pod::Transform<>>().position = at;
		limen::io::attach( e, key );
	};
	limen::Object npc, spot, way, goal;
	make( npc, R"({ "io": { "name": "zz_busy2" } })", { 0, 0, 0 } );
	auto& m = npc.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f; m.sight.cones.clear(); m.move.motor = "none";
	m.activities["zz_idle"] = { "zz_idle_clip" };
	limen::PerformBehavior::initialize( npc );
	make( spot, R"({ "busySpot": { "time": [ 0.3, 0.3 ], "scene": { "name": "zz_lean", "priority": 40, "steps": [ { "kind": "loop", "what": "zz_idle" }, { "kind": "play", "what": "zz_out" } ] } } })", { 2, 0, 0 } );
	make( way, R"({ "busySpot": { "exit": true } })", { 1, 0, 0 } ); // (nearer, but a way out)
	limen::BusySpotBehavior::initialize( spot ); limen::BusySpotBehavior::initialize( way );
	make( goal, R"({ "io": { "links": [ { "relation": "OnNPCFinishedBusy", "target": "!self", "data": { "input": "Logged", "parameter": "finished" } },
		{ "relation": "OnNPCLeft", "target": "!self", "data": { "input": "Logged", "parameter": "left" } } ] }, "busy": { "who": "zz_nobody", "within": 10 } })", { 0, 0, 0 } );
	limen::BusyBehavior::initialize( goal );
	limen::io::declare( goal, limen::io::Input{ "Logged", limen::io::Kind::STRING, "", [&]( limen::Entity&, const limen::io::Message& msg ) { log.emplace_back( msg.parameter.text ); } } );
	auto* io = limen::io::stateOf( npc );
	double ioClock = 60.0;
	io->clock = &ioClock;
	const auto send = [&]( limen::Object& to, const char* input ) { limen::io::Message message; message.input = input; message.activator = npc.uid(); limen::io::input( to, message ); limen::io::tick( *io ); };
	const auto step = [&]( double t ) { clock.at( t ); ioClock += 0.1; limen::NpcBehavior::tick( npc ); limen::io::tick( *io ); };
	send( goal, "ForceThisNPCToActBusy" );
	EXPECT_EQ( limen::PerformBehavior::cueOf( npc ), spot.uid() );
	const auto& given = npc.getComponent<limen::PerformBehavior::State>().run.given.steps;
	EXPECT_EQ( given.size(), (size_t) 3 );
	EXPECT_NEAR( given.front().number, 0.3f, 1.0e-4f ); // (its loop for the spot's time)
	EXPECT_EQ( given.back().value, limen::stl::string( "Finished" ) );
	for ( double t = 7600.1; t < 7600.95; t += 0.1 ) step( t );
	EXPECT_TRUE( log == limen::stl::vector<limen::stl::string>( { "finished" } ) );
	EXPECT_EQ( spot.getComponent<limen::BusySpotBehavior::State>().run.taken, (size_t) 0 );
	// sent off: to the way out, there told it is, then taken out (its last step)
	send( goal, "ForceThisNPCToLeave" );
	EXPECT_EQ( limen::PerformBehavior::cueOf( npc ), way.uid() );
	const auto& away = npc.getComponent<limen::PerformBehavior::State>().run.given.steps;
	EXPECT_EQ( away.size(), (size_t) 3 );
	EXPECT_EQ( away.back().what, limen::stl::string( "!self" ) );
	EXPECT_EQ( away.back().value, limen::stl::string( "Kill" ) );
	EXPECT_EQ( way.getComponent<limen::BusySpotBehavior::State>().run.sent.size(), (size_t) 1 );
	send( way, "Left" );
	limen::io::tick( *io );
	EXPECT_TRUE( log == limen::stl::vector<limen::stl::string>( { "finished", "left" } ) );
	EXPECT_TRUE( goal.getComponent<limen::BusyBehavior::State>().run.leaving.empty() );
	limen::PerformBehavior::destroy( npc );
	for ( auto* e : { &npc, &spot, &way, &goal } ) limen::io::detach( *e );
	limen::io::forget( key );
})

// a busy queue fills its spots front first; moved up, its front one leaves for its exit (its scene its goal's: OnNPCLeftQueue there) and the next
// takes the front spot
TEST(Npc_ABusyQueueFillsFrontFirstAndMovesUp, {
	Clock clock( 7500.0 );
	const size_t key = 0x40B20005;
	const auto make = [&]( limen::Object& e, const limen::stl::string& json, const pod::Vector3f& at ) {
		e.setUid();
		ext::json::Value d; ext::json::decode( d, json ); limen::description::describe( e, d );
		e.getComponent<pod::Transform<>>().position = at;
		limen::io::attach( e, key );
	};
	limen::Object a, b, first, second, third, goal;
	for ( auto* npc : { &a, &b } ) {
		make( *npc, FMT_FORMAT( R"({{ "io": {{ "name": "zz_q{}" }} }})", npc == &a ? "a" : "b" ), { npc == &a ? 9.0f : 1.0f, 0, 0 } );
		npc->getComponent<limen::NpcBehavior::State>().move.motor = "none";
		npc->getComponent<limen::NpcBehavior::State>().activities["zz_wait"] = { "zz_wait_clip" };
		limen::PerformBehavior::initialize( *npc );
	}
	int n = 0;
	for ( auto* spot : { &first, &second, &third } ) {
		make( *spot, FMT_FORMAT( R"({{ "io": {{ "name": "zz_spot{}" }}, "busySpot": {{ "scene": {{ "name": "zz_queue", "priority": 40, "steps": [ {{ "kind": "loop", "what": "zz_wait" }} ] }} }} }})", ++n ), { (float) n * 2.0f, 0, 0 } );
		limen::BusySpotBehavior::initialize( *spot );
	}
	make( goal, R"({ "busy": { "who": "zz_q*", "queue": [ "zz_spot1", "zz_spot2", "zz_spot3" ], "exit": "zz_spot3" } })", { 0, 0, 0 } );
	limen::BusyBehavior::initialize( goal );
	EXPECT_EQ( limen::BusyBehavior::activate( goal ), (size_t) 2 );
	EXPECT_TRUE( first.getComponent<limen::BusySpotBehavior::State>().run.taken != 0 );
	EXPECT_TRUE( second.getComponent<limen::BusySpotBehavior::State>().run.taken != 0 );
	EXPECT_EQ( third.getComponent<limen::BusySpotBehavior::State>().run.taken, (size_t) 0 );
	const size_t front = first.getComponent<limen::BusySpotBehavior::State>().run.taken, next = second.getComponent<limen::BusySpotBehavior::State>().run.taken;
	EXPECT_TRUE( limen::BusyBehavior::moveUp( goal ) );
	auto* leaving = limen::Entity::find( front );
	EXPECT_TRUE( leaving && limen::PerformBehavior::cueOf( leaving->as<limen::Object>() ) == goal.uid() ); // (off to its exit)
	EXPECT_EQ( first.getComponent<limen::BusySpotBehavior::State>().run.taken, next );
	EXPECT_EQ( second.getComponent<limen::BusySpotBehavior::State>().run.taken, (size_t) 0 );
	for ( auto* npc : { &a, &b } ) limen::PerformBehavior::destroy( *npc );
	for ( auto* e : { &a, &b, &first, &second, &third, &goal } ) limen::io::detach( *e );
	limen::io::forget( key );
})

// a follow goal gives the NPC it names a leader (none: the player) and takes it back; an NPC with a leader beyond its reach bids to go to it
TEST(Npc_AFollowGoalGivesALeaderAndItsNpcGoesToIt, {
	Clock clock( 7600.0 );
	const size_t key = 0x40B20006;
	const auto make = [&]( limen::Object& e, const char* json, const pod::Vector3f& at ) {
		e.setUid();
		ext::json::Value d; ext::json::decode( d, limen::stl::string( json ) ); limen::description::describe( e, d );
		e.getComponent<pod::Transform<>>().position = at;
		limen::io::attach( e, key );
	};
	limen::Object npc, lead, goal;
	make( npc, R"({ "io": { "name": "zz_follower" } })", { 0, 0, 0 } );
	auto& m = npc.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.1f; m.sight.cones.clear(); m.move.motor = "path";
	limen::FollowBehavior::initialize( npc );
	make( lead, R"({ "io": { "name": "zz_lead" } })", { 10, 0, 0 } );
	make( goal, R"({ "followGoal": { "who": "zz_follower", "leader": "zz_lead" } })", { 0, 0, 0 } );
	limen::FollowGoalBehavior::initialize( goal );
	limen::NpcBehavior::tick( npc );
	EXPECT_TRUE( m.run.bidder != "follow.leader" ); // (none to follow yet)
	EXPECT_EQ( limen::FollowGoalBehavior::set( goal, true ), (size_t) 1 );
	EXPECT_EQ( npc.getComponent<limen::FollowBehavior::State>().leader, limen::stl::string( "zz_lead" ) );
	clock.at( 7600.2 ); limen::NpcBehavior::tick( npc );
	EXPECT_EQ( m.run.bidder, limen::stl::string( "follow.leader" ) );
	lead.getComponent<pod::Transform<>>().position = { 1, 0, 0 }; // (within its reach)
	clock.at( 7600.4 ); limen::NpcBehavior::tick( npc );
	clock.at( 7600.6 ); limen::NpcBehavior::tick( npc );
	EXPECT_TRUE( m.run.bidder != "follow.leader" );
	limen::FollowGoalBehavior::set( goal, false );
	EXPECT_TRUE( npc.getComponent<limen::FollowBehavior::State>().leader.empty() );
	limen::FollowBehavior::destroy( npc );
	for ( auto* e : { &npc, &lead, &goal } ) limen::io::detach( *e );
	limen::io::forget( key );
})

// asked by one going its way, it steps out of that way to its side, stands there while the other goes by, then goes back where it stood
TEST(Npc_ItMakesWayToItsSideThenGoesBackWhereItStood, {
	Clock clock( 7700.0 );
	limen::Object npc, walker;
	npc.setUid(); walker.setUid();
	auto& m = npc.getComponent<limen::NpcBehavior::State>();
	m.think = m.idle = 0.05f; m.sight.cones.clear();
	m.move.motor = "path"; m.move.walk = 2.0f; m.move.turn = 360.0f;
	npc.getComponent<pod::Transform<>>().position = { 0, 0, 0 };
	walker.getComponent<pod::Transform<>>().position = { 0, 0, -2 };
	limen::MakeWayBehavior::initialize( npc );
	auto& s = npc.getComponent<limen::MakeWayBehavior::State>();
	s.wait = 0.5f;
	EXPECT_TRUE( limen::MakeWayBehavior::ask( npc, walker, { 0, 0, 1 } ) );
	EXPECT_NEAR( std::abs( s.run.aside.x ), s.aside, 1.0e-4f ); // (across the way the walker goes)
	EXPECT_NEAR( s.run.aside.z, 0.0f, 1.0e-4f );
	double t = 7700.0;
	const auto run = [&]( double seconds ) { for ( double end = t + seconds; t < end; ) { clock.at( t += 1.0 / 60.0 ); limen::NpcBehavior::tick( npc ); } };
	run( 0.2 );
	EXPECT_EQ( m.run.bidder, limen::stl::string( "makeWay" ) );
	run( 1.2 );
	const auto& place = npc.getComponent<pod::Transform<>>().position;
	EXPECT_NEAR( std::abs( place.x ), s.aside, m.move.arrive + 0.05f ); // (as near as it comes to where it goes)
	EXPECT_EQ( s.run.phase, (uint8_t) 2 ); // (the walker not yet by)
	walker.getComponent<pod::Transform<>>().position = { 0, 0, 3 }; // (gone by)
	run( 2.5 );
	EXPECT_EQ( s.run.phase, (uint8_t) 0 );
	EXPECT_LT( std::abs( place.x ) + std::abs( place.z ), m.move.arrive + 0.05f );
	limen::MakeWayBehavior::destroy( npc );
})
