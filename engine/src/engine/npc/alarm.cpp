#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AlarmBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AlarmBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::AlarmBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;
	using common::Known;
	// the one it watches: its enemy, else the one it heeds it knows best of, sensed within its hold
	const Known* watched( limen::Object& self ) {
		const auto& a = this->getComponent<State>();
		const auto& m = this->getComponent<Npc>();
		const Known* best = nullptr;
		for ( const auto& k : m.run.known ) {
			if ( k.level < std::max<uint8_t>( 1, a.follows ) || common::now() - k.contact > a.hold ) continue;
			if ( k.uid == m.run.enemy ) return &k;
			if ( !best || k.level > best->level ) best = &k;
		}
		return best;
	}
	// what it says as its alertness changes (Dark's camera: back to 0, to 1 from 0, to 2 or 3 from under), its signal at 3
	void observe( limen::Object& self ) {
		auto& a = this->getComponent<State>();
		const auto& m = this->getComponent<Npc>();
		if ( m.run.alert == a.run.alert ) return;
		const uint8_t was = a.run.alert, is = m.run.alert;
		a.run.alert = is;
		if ( is < a.levels.size() && ( is == 0 || is > was ) ) common::say( self, a.levels[is] );
		if ( a.signals && is >= 3 && was < 3 ) limen::io::signal( self, true );
	}

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// one it heeds, in sight or lately sensed: it follows it, and alarms where it is angry
		{ "alarm.follow", []( limen::Object& self ) -> float {
			::observe( self );
			return this->getComponent<Npc>().on && ::watched( self ) ? 50.0f : 0.0f;
		}, []( limen::Object& self ) {
			const auto& a = this->getComponent<State>();
			npc::Schedule out{ "follow", { common::task( "alarm:follow" ) }, npc::DISABLED };
			if ( a.angry ) out.tasks.insert( out.tasks.begin(), common::task( "say", a.sounds.angry ) );
			return out;
		} },
	};
	void defineTasks() {
		// it follows the one it watches; found within its near: its found sound, and its alarm's clicks where it is angry; none left: its lost sound
		npc::defineTask( "alarm:follow", []( limen::Object& self, const Task&, bool, float ) -> Status {
			auto& a = this->getComponent<State>();
			const auto* k = ::watched( self );
			if ( !k ) {
				if ( a.run.following ) common::say( self, a.sounds.lost );
				a.run.following = false;
				a.run.found = 0;
				return npc::DONE;
			}
			a.run.following = true;
			npc::aim( self, npc::Aim::AT, k->visible ? k->aim : k->at );
			const double at = common::now();
			const bool near = a.near <= 0.0f || limen::vector::norm( k->at - limen::NpcBehavior::eyeAt( self ) ) <= a.near;
			if ( near && a.run.found != k->uid ) { a.run.found = k->uid; common::say( self, a.sounds.found ); a.run.flash = at + 0.4; a.run.flashes = 0; }
			if ( a.angry && near && at >= a.run.flash ) { common::say( self, a.sounds.click ); a.run.flash = at + 0.5; ++a.run.flashes; }
			return npc::RUNNING;
		} );
	}
	static limen::init::Registration alarmSetup( []{ limen::property::bind<limen::AlarmBehavior::State>(); ::defineTasks(); } );
}

void limen::AlarmBehavior::initialize( limen::Object& self ) {
	auto& a = this->getComponent<State>();
	limen::description::load( self, a );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( a );
	limen::io::attach( self );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
	self.wake();
}
void limen::AlarmBehavior::tick( limen::Object& self ) {}
void limen::AlarmBehavior::render( limen::Object& self ) {}
void limen::AlarmBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

// (nothing of it a load would put back: it watches again from what its NPC knows)
void limen::AlarmBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::AlarmBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

const limen::property::Table& limen::AlarmBehavior::State::properties() {
	using Self = limen::AlarmBehavior::State;
	static const auto table = limen::property::table<Self>( "alarm", {
		LIMEN_PROPERTY( near, "alarm.near", "metres within which it has found one; 0 anywhere it sees" ).min( 0 ),
		LIMEN_PROPERTY( angry, "alarm.angry", "it alarms at one it has found: its angry sound, clicks" ),
		LIMEN_PROPERTY( hold, "alarm.hold", "seconds it watches one it no longer senses" ).min( 0 ),
		LIMEN_PROPERTY( follows, "alarm.follows", "how aware of one it is to follow it" ),
		LIMEN_PROPERTY( sounds.found, "alarm.sounds.found", "as it finds one" ),
		LIMEN_PROPERTY( sounds.lost, "alarm.sounds.lost", "as it stops following one" ),
		LIMEN_PROPERTY( sounds.angry, "alarm.sounds.angry", "its alarm" ),
		LIMEN_PROPERTY( sounds.click, "alarm.sounds.click", "its alarm's clicks" ),
		LIMEN_PROPERTY( levels, "alarm.levels", "what it says as its alertness comes to 0, 1, 2, 3" ),
		LIMEN_PROPERTY( signals, "alarm.signals", "its alertness come to 3, it signals (TurnOn along its links)" ),
	} );
	return table;
}
