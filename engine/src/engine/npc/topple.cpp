#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ToppleBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ToppleBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::ToppleBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;

	// once a think: held or let go (told, and its line)
	void observe( limen::Object& self ) {
		auto& s = this->getComponent<State>();
		const auto& m = this->getComponent<Npc>();
		if ( s.run.observed == m.run.thought ) return;
		s.run.observed = m.run.thought;
		if ( m.run.held == s.run.held ) return;
		s.run.held = m.run.held;
		limen::io::fire( self, s.run.held ? "OnPhysGunPickup" : "OnPhysGunDrop" );
		if ( s.run.held && !m.run.dead ) npc::line( self, "pickup", true );
	}

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// tipped over: its alarm, it thrashes (firing wildly), then it faces ahead, closes (where it opens) and dies
		{ "topple.tipped", []( limen::Object& self ) -> float {
			::observe( self );
			const auto& s = this->getComponent<State>();
			return s.run.dying || ( this->getComponent<Npc>().run.conditions & npc::TIPPED ) ? 100.0f : 0.0f;
		}, []( limen::Object& self ) {
			const auto& s = this->getComponent<State>();
			const float thrash = s.thrash + s.more * common::uniform();
			const bool empty = self.hasComponent<limen::AttackBehavior::State>() && self.getComponent<limen::AttackBehavior::State>().empty;
			npc::Schedule out{ "tipped", { common::task( "topple:tip" ), common::task( "aim", "wild" ), s.fires && !empty ? common::task( "fire", "wild", thrash ) : common::task( "wait", "", thrash ) } };
			out.tasks.insert( out.tasks.end(), { common::task( "release" ), common::task( "face", "ahead", 2.0f ), common::task( "line", "disabled", 1 ) } );
			if ( self.hasComponent<limen::DeployBehavior::State>() ) out.tasks.push_back( common::task( "deploy:close" ) );
			out.tasks.insert( out.tasks.end(), { common::task( "output", "OnTipped" ), common::task( "die" ) } );
			return out;
		} },
		// held: it clicks at random (Portal's)
		{ "topple.held", []( limen::Object& self ) -> float {
			return this->getComponent<State>().clicks && ( this->getComponent<Npc>().run.conditions & npc::HELD ) ? 80.0f : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "held", { common::task( "release" ), common::task( "aim", "wild" ), common::task( "topple:dry" ) } }; } },
	};
	void defineTasks() {
		// tipped: dying from now on, its alarm and its line
		npc::defineTask( "topple:tip", []( limen::Object& self, const Task&, bool, float ) -> Status {
			auto& s = this->getComponent<State>();
			if ( s.run.dying ) return npc::DONE;
			s.run.dying = true;
			common::say( self, s.sounds.alarm );
			npc::line( self, "tipped", true );
			return npc::DONE;
		} );
		// held: clicks at random, no rounds
		npc::defineTask( "topple:dry", []( limen::Object& self, const Task&, bool first, float ) -> Status {
			auto& s = this->getComponent<State>();
			const double at = common::now();
			if ( first || at >= s.run.clicked ) { if ( !first ) common::say( self, s.sounds.dry ); s.run.clicked = at + 0.25 + 0.5 * common::uniform(); }
			return npc::RUNNING;
		} );
	}
	static limen::init::Registration toppleSetup( []{ limen::property::bind<limen::ToppleBehavior::State>(); ::defineTasks(); } );
}

void limen::ToppleBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	limen::io::attach( self );
	for ( const char* name : { "OnTipped", "OnPhysGunPickup", "OnPhysGunDrop" } ) limen::io::declare( self, limen::io::Output{ name, limen::io::Kind::NONE, "" } );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
	self.wake();
}
void limen::ToppleBehavior::tick( limen::Object& self ) {}
void limen::ToppleBehavior::render( limen::Object& self ) {}
void limen::ToppleBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

void limen::ToppleBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.dying ) return;
	writer.u8( 1 );
}
void limen::ToppleBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 || !reader.ok() ) return;
	run.dying = true;
	self.wake();
}

const limen::property::Table& limen::ToppleBehavior::State::properties() {
	using Self = limen::ToppleBehavior::State;
	static const auto table = limen::property::table<Self>( "topple", {
		LIMEN_PROPERTY( thrash, "topple.thrash", "seconds it thrashes once tipped over" ).min( 0 ),
		LIMEN_PROPERTY( more, "topple.more", "up to so many seconds more" ).min( 0 ),
		LIMEN_PROPERTY( fires, "topple.fires", "it fires wildly as it thrashes" ),
		LIMEN_PROPERTY( clicks, "topple.clicks", "held, it clicks and does not fire" ),
		LIMEN_PROPERTY( sounds.alarm, "topple.sounds.alarm", "tipped over" ),
		LIMEN_PROPERTY( sounds.dry, "topple.sounds.dry", "its clicks while held" ),
	} );
	return table;
}
