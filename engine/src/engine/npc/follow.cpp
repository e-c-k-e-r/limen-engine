#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::FollowBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FollowBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::FollowGoalBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FollowGoalBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::FollowBehavior::State;
	using Goal = limen::FollowGoalBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	using limen::npc::Going;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;
	// its leader, none
	limen::Object* leaderOf( limen::Object& self ) {
		const auto& s = this->getComponent<State>();
		auto* io = limen::io::stateOf( self );
		if ( s.leader.empty() || !io ) return nullptr;
		const auto found = limen::io::targets( *io, s.leader, &self );
		return found.empty() || !found.front()->hasComponent<pod::Transform<>>() || found.front() == &self ? nullptr : &found.front()->as<limen::Object>();
	}
	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// (beyond its reach of its leader: to it, over idling and keeping a post, under a fight's 50 and a scene's)
		{ "follow.leader", []( limen::Object& self ) -> float {
			const auto& m = this->getComponent<Npc>();
			const auto& s = this->getComponent<State>();
			if ( m.run.dead || !m.on || !npc::walks( self ) ) return 0.0f;
			auto* leader = ::leaderOf( self );
			if ( !leader ) return 0.0f;
			const auto d = common::placeOf( *leader ) - common::placeOf( self );
			const float across = std::sqrt( d.x * d.x + d.z * d.z );
			// (once going, until within its reach; else only past a little beyond it, so it does not shuffle)
			const bool going = m.run.bidder == "follow.leader";
			return across > s.near + ( going ? 0.0f : 1.0f ) ? 30.0f : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "follow", { common::task( "follow:go" ) }, npc::DEAD | npc::DISABLED }; } },
	};
	void defineTasks() {
		npc::defineTask( "follow:go", []( limen::Object& self, const Task&, bool first, float ) -> Status {
			const auto& s = this->getComponent<State>();
			auto* leader = ::leaderOf( self );
			if ( !leader ) return npc::DONE;
			const auto d = common::placeOf( *leader ) - common::placeOf( self );
			const float across = std::sqrt( d.x * d.x + d.z * d.z );
			const auto went = npc::moveTo( self, common::placeOf( *leader ), across > s.far, s.near * 0.8f );
			return went == Going::GOING ? npc::RUNNING : npc::DONE;
		} );
	}
	static limen::init::Registration followSetup( []{ limen::property::bind<limen::FollowBehavior::State>(); limen::property::bind<limen::FollowGoalBehavior::State>(); ::defineTasks(); } );
}

size_t limen::FollowGoalBehavior::set( limen::Object& self, bool on ) {
	auto& m = this->getComponent<Goal>();
	auto* io = limen::io::stateOf( self );
	if ( !io || m.who.empty() ) return 0;
	auto found = limen::io::find( *io, m.who, "" );
	if ( found.empty() ) found = limen::io::find( *io, "", m.who );
	size_t set = 0;
	for ( auto* entity : found ) {
		if ( !entity || !entity->hasComponent<limen::FollowBehavior::State>() ) continue;
		entity->getComponent<limen::FollowBehavior::State>().leader = on ? ( m.leader.empty() ? limen::stl::string( "!player" ) : m.leader ) : limen::stl::string();
		entity->wake();
		++set;
	}
	return set;
}

void limen::FollowBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	limen::io::declare( self, limen::io::Input{ "SetLeader", Kind::STRING, "it follows the one named (none: none)", []( limen::Entity& e, const limen::io::Message& msg ) { e.getComponent<State>().leader = msg.parameter.text; e.wake(); } } );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
}
void limen::FollowBehavior::tick( limen::Object& self ) {}
void limen::FollowBehavior::render( limen::Object& self ) {}
void limen::FollowBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }

void limen::FollowGoalBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<Goal>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	limen::io::declare( self, limen::io::Input{ "Activate", Kind::NONE, "its NPCs follow its leader", []( limen::Entity& e, const limen::io::Message& ) { set( e.as<limen::Object>(), true ); } } );
	limen::io::declare( self, limen::io::Input{ "Deactivate", Kind::NONE, "its NPCs follow none", []( limen::Entity& e, const limen::io::Message& ) { set( e.as<limen::Object>(), false ); } } );
	if ( m.start ) limen::io::atStart( self, []( limen::Entity& e ) { set( e.as<limen::Object>(), true ); } );
}
void limen::FollowGoalBehavior::tick( limen::Object& self ) {}
void limen::FollowGoalBehavior::render( limen::Object& self ) {}
void limen::FollowGoalBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::FollowBehavior::State::properties() {
	using Self = limen::FollowBehavior::State;
	static const auto table = limen::property::table<Self>( "follow", {
		LIMEN_PROPERTY( leader, "follow.leader", "the one it follows, by name (!player); none: none" ),
		LIMEN_PROPERTY( near, "follow.near", "metres from its leader it keeps within" ).min( 0 ),
		LIMEN_PROPERTY( far, "follow.far", "metres beyond which it runs to it" ).min( 0 ),
	} );
	return table;
}
// (its leader is a property: a record keeps it)
void limen::FollowBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::FollowBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
const limen::property::Table& limen::FollowGoalBehavior::State::properties() {
	using Self = limen::FollowGoalBehavior::State;
	static const auto table = limen::property::table<Self>( "follow goal", {
		LIMEN_PROPERTY( who, "followGoal.who", "the NPCs it gives a leader: a name, else a kind" ),
		LIMEN_PROPERTY( leader, "followGoal.leader", "the leader, by name; none: the player" ),
		LIMEN_PROPERTY( start, "followGoal.start", "activated as its scene starts" ),
	} );
	return table;
}
void limen::FollowGoalBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::FollowGoalBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
