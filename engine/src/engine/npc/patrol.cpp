#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PatrolBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PatrolBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::PatrolBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	using limen::npc::Going;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;

	// where it started and how it faced, its post (once, as it first bids)
	void posted( limen::Object& self ) {
		auto& s = this->getComponent<State>();
		if ( s.run.posted ) return;
		s.run.posted = true;
		s.run.post = common::placeOf( self );
		auto facing = limen::quaternion::rotate( limen::transform::flatten( self.getComponent<pod::Transform<>>() ).orientation, limen::NpcBehavior::directionOf( { this->getComponent<Npc>().aim.rest.x, 0.0f } ) );
		facing.y = 0.0f;
		if ( limen::vector::norm( facing ) > 1.0e-4f ) s.run.facing = limen::vector::normalize( facing );
	}

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// calm: its route walked
		{ "patrol.route", []( limen::Object& self ) -> float {
			::posted( self );
			return this->getComponent<Npc>().on && common::calm( self ) && npc::walks( self ) && !this->getComponent<State>().route.empty() ? 15.0f : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "route", { common::task( "aim", "ahead" ), common::task( "patrol:route" ) }, common::DISTURBED }; } },
		// calm, away from its post: back to it
		{ "patrol.return", []( limen::Object& self ) -> float {
			const auto& s = this->getComponent<State>();
			return this->getComponent<Npc>().on && common::calm( self ) && npc::walks( self ) && s.post && s.run.posted && limen::vector::norm( common::placeOf( self ) - s.run.post ) > 1.0f ? 12.0f : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "return", { common::task( "aim", "ahead" ), common::task( "patrol:return" ) }, common::DISTURBED }; } },
		// else it stands as it idles
		{ "patrol.idle", []( limen::Object& self ) -> float { return this->getComponent<Npc>().on ? 5.0f : 0.0f; }, []( limen::Object& ) {
			return npc::Schedule{ "idle", { common::task( "patrol:idle" ) }, common::DISTURBED };
		} },
	};
	void defineTasks() {
		// its route's places in turn (names, its I/O's), a pause at each
		npc::defineTask( "patrol:route", []( limen::Object& self, const Task&, bool first, float ) -> Status {
			auto& s = this->getComponent<State>();
			if ( s.route.empty() ) return npc::DONE;
			s.run.next %= s.route.size();
			auto* io = limen::io::stateOf( self );
			const auto found = io ? limen::io::targets( *io, s.route[s.run.next], &self ) : limen::stl::vector<limen::Entity*>{};
			if ( found.empty() || !found.front()->hasComponent<pod::Transform<>>() ) { ++s.run.next; return npc::RUNNING; }
			const auto to = limen::transform::flatten( found.front()->getComponent<pod::Transform<>>() ).position;
			if ( first ) s.run.paused = -1.0;
			const auto went = npc::moveTo( self, to, false );
			if ( went == Going::GOING ) return npc::RUNNING;
			if ( went == Going::ARRIVED && s.run.paused < 0.0 ) s.run.paused = common::now();
			if ( went == Going::ARRIVED && common::now() - s.run.paused < s.pause ) return npc::RUNNING;
			++s.run.next; s.run.paused = -1.0;
			return npc::RUNNING;
		} );
		// back to its post (none reaches it: where it is is its post now)
		npc::defineTask( "patrol:return", []( limen::Object& self, const Task&, bool, float ) -> Status {
			auto& s = this->getComponent<State>();
			const auto went = npc::moveTo( self, s.run.post, false );
			if ( went == Going::GOING ) return npc::RUNNING;
			if ( went != Going::ARRIVED ) s.run.post = common::placeOf( self );
			return npc::DONE;
		} );
		// it stands: facing as it did at its post, ahead, sweeping its aim (pinging), or holding it
		npc::defineTask( "patrol:idle", []( limen::Object& self, const Task&, bool first, float ) -> Status {
			auto& s = this->getComponent<State>();
			if ( first ) {
				const auto here = common::placeOf( self );
				if ( npc::walks( self ) ) npc::moveTo( self, here ); // (where it was sent: here; it stands as it does)
				if ( s.idle == "sweep" ) npc::aim( self, npc::Aim::SWEEP );
				else if ( s.idle == "hold" ) npc::aim( self, npc::Aim::HOLD );
				else if ( s.idle == "ahead" ) npc::aim( self, npc::Aim::AHEAD );
				else npc::aim( self, npc::Aim::AT, here + s.run.facing * 10.0f + ( limen::NpcBehavior::eyeAt( self ) - here ) );
			}
			const double at = common::now();
			if ( s.ping > 0.0f && !s.sounds.ping.empty() && ( s.run.pinged < 0.0 || at - s.run.pinged >= s.ping ) ) { s.run.pinged = at; common::say( self, s.sounds.ping ); }
			return npc::RUNNING;
		} );
	}
	static limen::init::Registration patrolSetup( []{ limen::property::bind<limen::PatrolBehavior::State>(); ::defineTasks(); } );
}

void limen::PatrolBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	limen::io::attach( self );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
	self.wake();
}
void limen::PatrolBehavior::tick( limen::Object& self ) {}
void limen::PatrolBehavior::render( limen::Object& self ) {}
void limen::PatrolBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

// its post and its route's next
void limen::PatrolBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.posted ) return;
	writer.u8( 1 );
	writer.vec3( run.post ); writer.vec3( run.facing );
	writer.u32( (uint32_t) run.next );
}
void limen::PatrolBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const auto post = reader.vec3(), facing = reader.vec3();
	const uint32_t next = reader.u32();
	if ( !reader.ok() ) return;
	run.posted = true; run.post = post; run.facing = facing; run.next = next;
	self.wake();
}

const limen::property::Table& limen::PatrolBehavior::State::properties() {
	using Self = limen::PatrolBehavior::State;
	static const auto table = limen::property::table<Self>( "patrol", {
		LIMEN_PROPERTY( route, "patrol.route", "what it walks to in turn while calm (names)" ),
		LIMEN_PROPERTY( pause, "patrol.pause", "seconds it stands at each" ).min( 0 ),
		LIMEN_PROPERTY( post, "patrol.post", "calm, it goes back to where it started" ),
		LIMEN_PROPERTY( idle, "patrol.idle", "how it stands: post (facing as it did there), ahead, sweep, hold" ),
		LIMEN_PROPERTY( ping, "patrol.ping", "seconds between its pings while it sweeps" ).min( 0 ),
		LIMEN_PROPERTY( sounds.ping, "patrol.sounds.ping", "its ping" ),
	} );
	return table;
}
