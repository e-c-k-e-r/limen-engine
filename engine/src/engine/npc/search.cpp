#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::SearchBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::SearchBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::SearchBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	using limen::npc::Going;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;
	using common::Known;
	constexpr double HEARD = 10.0; // seconds what it sensed stays worth looking into

	// what it sensed lately without seeing it (heard, or what hurt it: sensed since it was last seen), not its enemy, that it has not looked
	// into: the latest such
	const Known* heard( limen::Object& self ) {
		const auto& m = this->getComponent<Npc>();
		const auto& s = this->getComponent<State>();
		const Known* best = nullptr;
		for ( const auto& k : m.run.known ) {
			if ( k.uid == m.run.enemy || k.visible || k.level < 1 || k.contact <= s.run.looked || common::now() - k.contact > HEARD ) continue;
			if ( k.seen >= 0.0 && k.contact <= k.seen + 0.25 ) continue; // (its last contact was a sight of it)
			if ( !best || k.contact > best->contact ) best = &k;
		}
		return best;
	}
	// it looks on: since it last saw its enemy (or began looking) under its time, or while its alertness is over its calm
	bool looking( limen::Object& self ) {
		const auto& s = this->getComponent<State>();
		const auto& m = this->getComponent<Npc>();
		const auto* k = common::enemyOf( self );
		const double since = std::max( k && k->seen >= 0.0 ? k->seen : -1.0, s.run.began );
		return ( since >= 0.0 && common::now() - since < s.time ) || m.run.alert > s.calm;
	}

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// its enemy lost (not given up on since it was last seen), or it is still alert: hunted
		{ "search.hunt", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			const auto& m = this->getComponent<Npc>();
			if ( !m.on || !m.run.ready ) return 0.0f;
			const auto* k = common::enemyOf( self );
			if ( k && k->visible ) return 0.0f;
			// (one that walks goes after it while it knows of it; one that does not looks about only its time after it lost it)
			const bool lost = k && k->seen >= 0.0 && k->seen > s.run.gaveUp && ( npc::walks( self ) || common::now() - k->seen < s.time );
			return lost || m.run.alert > s.calm ? 30.0f : 0.0f;
		}, []( limen::Object& self ) {
			const auto& s = this->getComponent<State>();
			npc::Schedule out{ "hunt", { common::task( "release" ), common::task( "line", "search" ), common::task( "say", s.sounds.lost ) }, npc::SEE_ENEMY | npc::NEW_ENEMY | npc::TIPPED | npc::DISABLED };
			if ( npc::walks( self ) && common::enemyOf( self ) ) out.tasks.push_back( common::task( "search:goto", "enemy" ) );
			out.tasks.push_back( common::task( "search:look", "enemy" ) );
			return out;
		} },
		// what it sensed and did not see: looked into
		{ "search.listen", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			const auto& m = this->getComponent<Npc>();
			const auto* k = common::enemyOf( self );
			return m.on && m.run.ready && s.listens && !( k && k->visible ) && ::heard( self ) ? 25.0f : 0.0f;
		}, []( limen::Object& ) {
			return npc::Schedule{ "listen", { common::task( "search:goto", "heard" ), common::task( "search:look", "heard" ) }, npc::SEE_ENEMY | npc::NEW_ENEMY | npc::TIPPED | npc::DISABLED };
		} },
	};
	void defineTasks() {
		// to where its enemy was last ("enemy": run) or what it heard ("heard": walked), within a metre of it; one that does not walk looks at it
		npc::defineTask( "search:goto", []( limen::Object& self, const Task& task, bool first, float since ) -> Status {
			const bool hunting = task.text == "enemy";
			const auto* k = hunting ? common::enemyOf( self ) : ::heard( self );
			if ( !k ) return npc::FAILED;
			if ( !hunting && first ) this->getComponent<State>().run.looked = k->contact;
			if ( !npc::walks( self ) ) {
				npc::aim( self, npc::Aim::AT, k->at );
				return since >= 1.0f ? npc::DONE : npc::RUNNING;
			}
			npc::aim( self, npc::Aim::AHEAD );
			return npc::moveTo( self, k->at, hunting, 1.0f ) == Going::GOING ? npc::RUNNING : npc::DONE;
		} );
		// it looks about where it is (its aim's sweep, pinging) as long as it looks on; given up, a hunt waits for its enemy to be seen again
		npc::defineTask( "search:look", []( limen::Object& self, const Task& task, bool first, float ) -> Status {
			auto& s = this->getComponent<State>();
			const double at = common::now();
			if ( first ) { npc::halt( self ); npc::aim( self, npc::Aim::SWEEP ); s.run.began = at; }
			if ( s.ping > 0.0f && ( s.run.pinged < 0.0 || at - s.run.pinged >= s.ping ) ) { s.run.pinged = at; common::say( self, s.sounds.ping ); }
			if ( ::looking( self ) ) return npc::RUNNING;
			if ( task.text == "enemy" ) if ( const auto* k = common::enemyOf( self ) ) s.run.gaveUp = k->seen;
			s.run.began = -1.0;
			common::say( self, s.sounds.done );
			npc::aim( self, npc::Aim::AHEAD );
			return npc::DONE;
		} );
	}
	static limen::init::Registration searchSetup( []{ limen::property::bind<limen::SearchBehavior::State>(); ::defineTasks(); } );
}

void limen::SearchBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
	self.wake();
}
void limen::SearchBehavior::tick( limen::Object& self ) {}
void limen::SearchBehavior::render( limen::Object& self ) {}
void limen::SearchBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

// (nothing of it a load would put back: it looks again from what its NPC knows)
void limen::SearchBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::SearchBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

const limen::property::Table& limen::SearchBehavior::State::properties() {
	using Self = limen::SearchBehavior::State;
	static const auto table = limen::property::table<Self>( "search", {
		LIMEN_PROPERTY( time, "search.time", "seconds it looks for one it lost, or about what it heard" ).min( 0 ),
		LIMEN_PROPERTY( calm, "search.calm", "the alertness over which it looks on" ),
		LIMEN_PROPERTY( listens, "search.listens", "what it heard is looked into" ),
		LIMEN_PROPERTY( ping, "search.ping", "seconds between its pings while it looks" ).min( 0 ),
		LIMEN_PROPERTY( sounds.ping, "search.sounds.ping", "its ping" ),
		LIMEN_PROPERTY( sounds.lost, "search.sounds.lost", "as it goes after one it lost" ),
		LIMEN_PROPERTY( sounds.done, "search.sounds.done", "as it gives up" ),
	} );
	return table;
}
