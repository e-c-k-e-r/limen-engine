#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::FlinchBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FlinchBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::FlinchBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// hurt since its last flinch began (over its fight), or still flinching
		{ "flinch.hurt", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			const auto& m = this->getComponent<Npc>();
			if ( !m.on || m.run.dead ) return 0.0f;
			const bool hurt = m.run.hurt >= 0.0 && m.run.hurt > s.run.flinched && ( m.run.conditions & npc::HURT );
			return ( hurt && !npc::clipFor( self, s.activity ).empty() ) || common::now() < s.run.until ? 60.0f : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "flinch", { common::task( "release" ), common::task( "flinch:play" ) }, npc::DEAD | npc::TIPPED | npc::DISABLED }; } },
	};
	void defineTasks() {
		// where it stands, its flinch once, as long as it lasts
		npc::defineTask( "flinch:play", []( limen::Object& self, const Task&, bool first, float since ) -> Status {
			auto& s = this->getComponent<State>();
			if ( first ) {
				s.run.flinched = common::now();
				if ( npc::walks( self ) ) npc::halt( self );
				common::once( self, s.activity );
				s.run.until = s.run.flinched + common::lengthOf( self, s.activity );
			}
			return common::now() < s.run.until ? npc::RUNNING : npc::DONE;
		} );
	}
	static limen::init::Registration flinchSetup( []{ limen::property::bind<limen::FlinchBehavior::State>(); ::defineTasks(); } );
}

void limen::FlinchBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
	self.wake();
}
void limen::FlinchBehavior::tick( limen::Object& self ) {}
void limen::FlinchBehavior::render( limen::Object& self ) {}
void limen::FlinchBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

// (a flinch is not put back by a load)
void limen::FlinchBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::FlinchBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

const limen::property::Table& limen::FlinchBehavior::State::properties() {
	using Self = limen::FlinchBehavior::State;
	static const auto table = limen::property::table<Self>( "flinch", {
		LIMEN_PROPERTY( activity, "flinch.activity", "what it plays once as it is hurt" ),
	} );
	return table;
}
