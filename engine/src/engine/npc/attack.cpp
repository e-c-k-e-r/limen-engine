#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AttackBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AttackBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::AttackBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	using limen::npc::Going;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;
	using common::Known;

	// once a think: when it last saw its enemy, and a new one found said
	void observe( limen::Object& self ) {
		auto& s = this->getComponent<State>();
		const auto& m = this->getComponent<Npc>();
		if ( s.run.observed == m.run.thought ) return;
		s.run.observed = m.run.thought;
		if ( !( m.run.conditions & npc::SEE_ENEMY ) ) return;
		s.run.lost = common::now();
		if ( m.run.enemy != s.run.found ) { s.run.found = m.run.enemy; common::say( self, s.sounds.alert ); }
	}
	// its enemy fought where it stands: in sight, or seen within its `lost`
	bool engaged( limen::Object& self, const Known& k ) {
		const auto& s = this->getComponent<State>();
		return k.visible || ( s.lost > 0.0f && k.seen >= 0.0 && common::now() - k.seen < s.lost );
	}

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// one in sight (or lately): its grace, then its fire while it sees it (closing in where it walks)
		{ "attack.fight", []( limen::Object& self ) -> float {
			::observe( self );
			const auto& m = this->getComponent<Npc>();
			const auto* k = common::enemyOf( self );
			return m.on && m.run.ready && k && ::engaged( self, *k ) ? 50.0f : 0.0f;
		}, []( limen::Object& self ) {
			const auto& s = this->getComponent<State>();
			const uint64_t lost = s.lost > 0.0f || npc::walks( self ) ? 0 : npc::LOST_ENEMY;
			return npc::Schedule{ "fight", { common::task( "aim", "enemy" ), common::task( "attack:grace" ), common::task( "attack:shoot" ) }, lost | npc::NO_ENEMY | npc::TIPPED | npc::DISABLED };
		} },
		// one it lost: it fires where it was a while
		{ "attack.suppress", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			const auto& m = this->getComponent<Npc>();
			return m.on && m.run.ready && s.suppress > 0.0f && ( m.run.conditions & npc::LOST_ENEMY ) && s.run.lost >= 0.0 && common::now() - s.run.lost < s.suppress ? 40.0f : 0.0f;
		}, []( limen::Object& self ) {
			const auto& s = this->getComponent<State>();
			const float left = std::max( 0.1f, s.suppress - (float) ( common::now() - s.run.lost ) );
			return npc::Schedule{ "suppress", { common::task( "aim", "enemy" ), common::task( "fire", "wild", left ), common::task( "release" ) }, npc::NO_ENEMY | npc::TIPPED | npc::DISABLED };
		} },
	};
	void defineTasks() {
		// before its first shot at one it has found: a moment (longer for the player, and by distance); none while it is still at it
		npc::defineTask( "attack:grace", []( limen::Object& self, const Task&, bool, float since ) -> Status {
			auto& s = this->getComponent<State>();
			auto& m = this->getComponent<Npc>();
			auto* enemy = npc::enemy( self );
			if ( !enemy ) return npc::FAILED;
			if ( s.run.target == m.run.enemy && s.run.shot >= 0.0 && common::now() - s.run.shot < 1.0 ) return npc::DONE;
			const bool player = !limen::scene::scenes.empty() && (limen::Entity*) &limen::scene::current().getPlayer() == (limen::Entity*) enemy;
			const float range = m.sight.cones.empty() ? 1.0f : std::max( 0.01f, m.sight.cones.front().range );
			const float share = limen::vector::norm( npc::centreOf( *enemy ) - limen::NpcBehavior::eyeAt( self ) ) / range;
			const float grace = ( player ? s.grace.player : s.grace.other ) + s.grace.far * share * share;
			s.run.target = m.run.enemy;
			return since >= grace ? npc::DONE : npc::RUNNING;
		} );
		// its fire while it sees its enemy: a warning first (a lock), its trigger held for a burst (or for as long as it may), its fire's clip each
		// shot, a pause, again. One that walks closes in first on one beyond its reach or out of its sight, and steps aside from an ally in its line
		npc::defineTask( "attack:shoot", []( limen::Object& self, const Task&, bool first, float ) -> Status {
			auto& s = this->getComponent<State>();
			const double at = common::now();
			const auto* k = common::enemyOf( self );
			if ( !k ) { npc::trigger( self, false ); return npc::DONE; }
			if ( npc::walks( self ) ) {
				const float away = limen::vector::norm( k->at - common::placeOf( self ) ), reach = common::reachOf( self, s.reach );
				if ( !k->visible || ( reach > 0.0f && away > reach ) ) {
					npc::trigger( self, false );
					s.run.firing = false;
					if ( npc::moveTo( self, k->at, true, k->visible ? reach * 0.7f : 1.0f ) == Going::GOING ) return npc::RUNNING;
					if ( !k->visible ) return npc::DONE; // (nowhere to go: its search's)
				}
				// one it likes in its line of fire (its fire holds for it): a step aside, away from that one, until its line is clear
				if ( auto* ally = this->getComponent<Npc>().aim.spares ? npc::allyInTheWay( self ) : nullptr ) {
					const auto here = common::placeOf( self );
					const pod::Vector3f ahead = { k->at.x - here.x, 0.0f, k->at.z - here.z };
					const float length = limen::vector::norm( ahead );
					pod::Vector3f side = length > 1.0e-3f ? pod::Vector3f{ ahead.z / length, 0.0f, -ahead.x / length } : pod::Vector3f{};
					if ( limen::vector::dot( common::placeOf( *ally ) - here, side ) > 0.0f ) side = side * -1.0f;
					npc::trigger( self, false );
					s.run.firing = false;
					if ( length > 1.0e-3f && npc::moveTo( self, here + side * 1.5f, false, 0.3f ) == Going::GOING ) return npc::RUNNING;
				}
				npc::halt( self );
			}
			if ( s.empty ) {
				// out of ammo: clicks at random
				if ( at >= s.run.clicked ) { common::say( self, s.sounds.dry ); s.run.clicked = at + ( common::uniform() < 0.5f ? 0.1 : 1.0 + 1.5 * common::uniform() ); }
				return npc::RUNNING;
			}
			const auto skin = [&]( int32_t which ) { if ( which >= 0 && self.hasComponent<limen::AnimatedBehavior::State>() ) limen::AnimatedBehavior::setSkin( self, which ); };
			const auto warn = [&]() { if ( s.fire.lock > 0.0f ) { common::say( self, s.fire.lockSound ); skin( s.fire.lockSkin ); } };
			const float rate = common::rateOf( self );
			const float lock = s.fire.lock, burst = s.fire.burst > 0 ? s.fire.burst * rate : 0.0f, rest = std::max( s.fire.pause, s.fire.cooldown );
			if ( first ) { s.run.burst = at; s.run.firing = false; warn(); }
			const float in = (float) ( at - s.run.burst );
			const bool firing = in >= lock && ( burst <= 0.0f || in < lock + burst );
			if ( firing && !s.run.firing ) { common::say( self, s.fire.lockedSound ); skin( s.fire.lockedSkin ); common::say( self, s.sounds.active ); npc::line( self, "active" ); }
			if ( !firing && s.run.firing && s.fire.lock > 0.0f ) skin( 0 );
			s.run.firing = firing;
			if ( firing && !s.activities.empty() && at - s.run.shot >= rate - 1.0e-4 ) { common::once( self, s.activities[s.run.shots++ % s.activities.size()] ); s.run.shot = at; }
			else if ( firing && s.activities.empty() ) s.run.shot = at;
			npc::trigger( self, firing, true );
			if ( burst > 0.0f && in >= lock + burst + rest ) { s.run.burst = at; warn(); }
			return npc::RUNNING;
		} );
	}
	static limen::init::Registration attackSetup( []{ limen::property::bind<limen::AttackBehavior::State>(); ::defineTasks(); } );
}

void limen::AttackBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	limen::io::declare( self, limen::io::Input{ "DepleteAmmo", Kind::NONE, "it is out of ammo: it clicks", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "attack.empty", true ); } } );
	limen::io::declare( self, limen::io::Input{ "RestoreAmmo", Kind::NONE, "it has ammo again", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "attack.empty", false ); } } );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
	self.wake();
}
void limen::AttackBehavior::tick( limen::Object& self ) {}
void limen::AttackBehavior::render( limen::Object& self ) {}
void limen::AttackBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

// (nothing of it a load would put back: its fight starts again from what its NPC knows)
void limen::AttackBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::AttackBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

const limen::property::Table& limen::AttackBehavior::State::properties() {
	using Self = limen::AttackBehavior::State;
	static const auto table = limen::property::table<Self>( "attack", {
		LIMEN_PROPERTY( grace.player, "attack.grace.player", "seconds before its first shot at the player" ).min( 0 ),
		LIMEN_PROPERTY( grace.other, "attack.grace.other", "seconds before its first shot at another" ).min( 0 ),
		LIMEN_PROPERTY( grace.far, "attack.grace.far", "seconds more by the square of the share of its sight's range away one is" ).min( 0 ),
		LIMEN_PROPERTY( reach, "attack.reach", "metres it fights from (no further than its weapon reaches), closing in from further where it walks; 0 as far as it sees" ).min( 0 ),
		LIMEN_PROPERTY( lost, "attack.lost", "seconds out of its sight it still fights one where it stands" ).min( 0 ),
		LIMEN_PROPERTY( suppress, "attack.suppress", "seconds it fires where it lost one; 0 none" ).min( 0 ),
		LIMEN_PROPERTY( fire.burst, "attack.fire.burst", "shots a burst; 0 as long as it may" ),
		LIMEN_PROPERTY( fire.pause, "attack.fire.pause", "seconds between bursts" ).min( 0 ),
		LIMEN_PROPERTY( fire.lock, "attack.fire.lock", "seconds of warning before each burst" ).min( 0 ),
		LIMEN_PROPERTY( fire.cooldown, "attack.fire.cooldown", "seconds after each burst" ).min( 0 ),
		LIMEN_PROPERTY( fire.lockSound, "attack.fire.lockSound", "as its warning starts" ),
		LIMEN_PROPERTY( fire.lockedSound, "attack.fire.lockedSound", "as it fires" ),
		LIMEN_PROPERTY( fire.lockSkin, "attack.fire.lockSkin", "its skin while it warns; -1 none" ),
		LIMEN_PROPERTY( fire.lockedSkin, "attack.fire.lockedSkin", "its skin while it fires; -1 none" ),
		LIMEN_PROPERTY( activities, "attack.activities", "what it plays as it fires, in turn" ),
		LIMEN_PROPERTY( empty, "attack.empty", "out of ammo: it clicks" ),
		LIMEN_PROPERTY( sounds.alert, "attack.sounds.alert", "as it finds one" ),
		LIMEN_PROPERTY( sounds.active, "attack.sounds.active", "as it starts firing" ),
		LIMEN_PROPERTY( sounds.dry, "attack.sounds.dry", "a click with nothing to fire" ),
	} );
	return table;
}
