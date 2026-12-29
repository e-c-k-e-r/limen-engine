#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/init/init.h>

#include <limits>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::CueBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::CueBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::CueBehavior::State;
	namespace common = limen::npc::common;
	// its NPC: the one it gave its scene, else the nearest of those it names (within its reach) that perform, one busy with another cue's last
	limen::Object* npcOf( limen::Object& self, State& m ) {
		if ( auto* e = m.run.npc ? limen::Entity::find( m.run.npc ) : nullptr; e && e->hasComponent<limen::PerformBehavior::State>() ) return &e->as<limen::Object>();
		auto* io = limen::io::stateOf( self );
		if ( !io || m.who.empty() ) return nullptr;
		const auto here = common::placeOf( self );
		auto found = limen::io::find( *io, m.who, "", here, m.within > 0.0f ? m.within : -1.0f );
		if ( found.empty() ) found = limen::io::find( *io, "", m.who, here, m.within > 0.0f ? m.within : -1.0f );
		limen::Object* best = nullptr;
		float bestScore = std::numeric_limits<float>::max();
		for ( auto* entity : found ) {
			if ( !entity || !entity->hasComponent<limen::PerformBehavior::State>() || !entity->hasComponent<pod::Transform<>>() ) continue;
			auto& npc = entity->as<limen::Object>();
			if ( npc.hasComponent<limen::NpcBehavior::State>() && npc.getComponent<limen::NpcBehavior::State>().run.dead ) continue;
			const float score = limen::vector::norm( common::placeOf( npc ) - here ) + ( limen::PerformBehavior::cueOf( npc ) && limen::PerformBehavior::cueOf( npc ) != self.uid() ? 1.0e6f : 0.0f );
			if ( score < bestScore ) { bestScore = score; best = &npc; }
		}
		return best;
	}
	static limen::init::Registration cueSetup( []{ limen::property::bind<limen::CueBehavior::State>(); } );
}

bool limen::CueBehavior::begin( limen::Object& self, bool whole ) {
	auto& m = this->getComponent<State>();
	if ( m.run.done && !m.again ) return false;
	auto* npc = ::npcOf( self, m );
	if ( !npc ) return false;
	m.run.npc = npc->uid();
	if ( whole ) m.run.done = true;
	limen::PerformBehavior::give( *npc, whole ? m.scene : m.waiting, self.uid() );
	return true;
}
void limen::CueBehavior::resume( limen::Object& self, limen::Object& npc ) {
	auto& m = this->getComponent<State>();
	m.run.npc = npc.uid();
	limen::PerformBehavior::give( npc, m.run.done ? m.scene : m.waiting, self.uid() );
}
void limen::CueBehavior::cancel( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	auto* npc = m.run.npc ? limen::Entity::find( m.run.npc ) : nullptr;
	if ( npc && limen::PerformBehavior::cancel( npc->as<limen::Object>(), self.uid() ) ) limen::io::fire( self, "OnCancelSequence", {}, npc->uid() );
}

void limen::CueBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	const auto in = [&]( const char* name, const char* says, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, says, handler } ); };
	in( "BeginSequence", "its NPC performs its scene", []( limen::Entity& e, const limen::io::Message& ) { begin( e.as<limen::Object>() ); } );
	in( "StartSchedule", "as BeginSequence", []( limen::Entity& e, const limen::io::Message& ) { begin( e.as<limen::Object>() ); } );
	in( "MoveToPosition", "its NPC goes there and waits for BeginSequence", []( limen::Entity& e, const limen::io::Message& ) { begin( e.as<limen::Object>(), false ); } );
	in( "CancelSequence", "its NPC no longer performs it", []( limen::Entity& e, const limen::io::Message& ) { cancel( e.as<limen::Object>() ); } );
	in( "StopSchedule", "as CancelSequence", []( limen::Entity& e, const limen::io::Message& ) { cancel( e.as<limen::Object>() ); } );
	limen::io::declare( self, limen::io::Output{ "OnBeginSequence", Kind::NONE, "its NPC begins its scene's action" } );
	limen::io::declare( self, limen::io::Output{ "OnEndSequence", Kind::NONE, "its NPC has performed its scene" } );
	limen::io::declare( self, limen::io::Output{ "OnCancelSequence", Kind::NONE, "its scene was cancelled" } );
	if ( m.start || m.waits ) limen::io::atStart( self, []( limen::Entity& e ) { begin( e.as<limen::Object>(), e.getComponent<State>().start ); } );
}
void limen::CueBehavior::tick( limen::Object& self ) {}
void limen::CueBehavior::render( limen::Object& self ) {}
void limen::CueBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::CueBehavior::State::properties() {
	using Self = limen::CueBehavior::State;
	static const auto table = limen::property::table<Self>( "cue", {
		LIMEN_PROPERTY( who, "cue.who", "the NPC it has perform: a name, else a kind" ),
		LIMEN_PROPERTY( within, "cue.within", "metres from it the NPC is looked for in; 0 anywhere" ).min( 0 ),
		LIMEN_PROPERTY( scene, "cue.scene", "what its NPC performs: { name, steps, priority } (its names !cue this)" ),
		LIMEN_PROPERTY( waiting, "cue.waiting", "what its NPC performs as it waits to begin: its way there, its idle (MoveToPosition)" ),
		LIMEN_PROPERTY( again, "cue.again", "it may be begun again after it ends" ),
		LIMEN_PROPERTY( start, "cue.start", "begun as its scene starts" ),
		LIMEN_PROPERTY( waits, "cue.waits", "its waiting given as its scene starts" ),
	} );
	return table;
}
// its NPC, whether it is done
void limen::CueBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.npc && !run.done ) return;
	writer.u8( 1 );
	writer.u8( run.done ? 1 : 0 );
}
void limen::CueBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool done = reader.u8() != 0;
	if ( !reader.ok() ) return;
	run.done = done;
}
