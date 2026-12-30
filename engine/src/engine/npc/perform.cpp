#include "common.h"
#include <limen/utils/math/physics.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/ext/json/json.h>
#include <limen/utils/init/init.h>

#include <limits>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PerformBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PerformBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::PerformBehavior::State;
	using Scene = limen::PerformBehavior::Scene;
	using Step = limen::PerformBehavior::Step;
	using limen::npc::Task;
	using limen::npc::Status;
	using limen::npc::Going;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;

	constexpr int32_t GIVEN = -2; // (the scene it performs: the one given it)
	limen::Object* byUid( size_t uid ) { auto* e = uid ? limen::Entity::find( uid ) : nullptr; return e ? &e->as<limen::Object>() : nullptr; }
	// one by its name (an I/O target: a name, #id; "!cue" the cue whose scene it performs), else none
	limen::Object* named( limen::Object& self, const limen::stl::string& name ) {
		if ( name == "!cue" ) return ::byUid( this->getComponent<State>().run.cue );
		auto* io = limen::io::stateOf( self );
		if ( name.empty() || !io ) return nullptr;
		const auto found = limen::io::targets( *io, name, &self );
		return found.empty() ? nullptr : &found.front()->as<limen::Object>();
	}
	const Scene& sceneOf( const State& s, int32_t i ) { return i == GIVEN ? s.run.given : s.scenes[i]; }
	// its runs' lists as long as its scenes
	void fit( State& s ) {
		if ( s.run.next.size() != s.scenes.size() ) s.run.next.resize( s.scenes.size(), -1.0 );
		if ( s.run.told.size() != s.scenes.size() ) s.run.told.resize( s.scenes.size(), 0 );
	}
	// once a think: the scenes its watches see start (the player, or itself, within one's reach of its place, as aware as it says)
	void observe( limen::Object& self ) {
		auto& s = this->getComponent<State>();
		const auto& m = this->getComponent<Npc>();
		if ( s.run.observed == m.run.thought ) return;
		s.run.observed = m.run.thought;
		::fit( s );
		if ( limen::scene::scenes.empty() ) return;
		auto& player = limen::scene::current().getPlayer().as<limen::Object>();
		const bool seen = player.hasComponent<pod::Transform<>>();
		const auto playerAt = seen ? common::placeOf( player ) : pod::Vector3f{}, ownAt = common::placeOf( self );
		for ( size_t i = 0; i < s.scenes.size(); ++i ) {
			const auto& scene = s.scenes[i];
			if ( scene.watch.radius <= 0.0f || s.run.told[i] || common::now() < s.run.next[i] || ( !scene.watch.self && !seen ) ) continue;
			if ( m.run.alert < scene.watch.least || m.run.alert > scene.watch.most ) continue;
			auto* place = scene.watch.at.empty() ? &self : ::named( self, scene.watch.at );
			if ( !place ) continue;
			const auto d = ( scene.watch.self ? ownAt : playerAt ) - common::placeOf( *place );
			if ( d.x * d.x + d.z * d.z <= scene.watch.radius * scene.watch.radius && std::fabs( d.y ) <= scene.watch.height ) s.run.told[i] = 1;
		}
	}
	// the scene it performs, else the weightiest it is told to (the one given it too); -1 none
	int32_t chosen( limen::Object& self ) {
		auto& s = this->getComponent<State>();
		::fit( s );
		if ( s.run.scene != -1 ) return s.run.scene;
		int32_t best = -1;
		for ( size_t i = 0; i < s.scenes.size(); ++i ) if ( s.run.told[i] && common::now() >= s.run.next[i] && ( best < 0 || s.scenes[i].priority > s.scenes[best].priority ) ) best = (int32_t) i;
		if ( s.run.givenTold && ( best < 0 || s.run.given.priority >= s.scenes[best].priority ) ) best = GIVEN;
		return best;
	}

	// a step done (DONE), going on (RUNNING), or failed (FAILED: the scene ends)
	Status step( limen::Object& self, const Step& step, bool first, float since ) {
		auto& m = this->getComponent<Npc>();
		if ( step.kind == "goto" ) {
			auto* to = ::named( self, step.what );
			if ( !to ) return npc::DONE;
			const auto went = npc::moveTo( self, common::placeOf( *to ), step.number > 0.0f, 0.5f );
			return went == Going::GOING ? npc::RUNNING : npc::DONE;
		}
		if ( step.kind == "teleport" ) {
			auto* to = ::named( self, step.what );
			if ( !to || !to->hasComponent<pod::Transform<>>() ) return npc::DONE;
			npc::halt( self );
			auto& transform = this->getComponent<pod::Transform<>>();
			const auto there = limen::transform::flatten( to->getComponent<pod::Transform<>>() ), here = limen::transform::flatten( transform );
			transform.position += there.position - here.position; // (its own place moved as its world one is)
			transform.orientation = there.orientation;
			if ( this->hasComponent<pod::PhysicsBody>() ) limen::physics::setVelocity( this->getComponent<pod::PhysicsBody>(), pod::Vector3f{} ); // (its body is where its transform is)
			return npc::DONE;
		}
		if ( step.kind == "face" ) {
			auto* to = ::named( self, step.what );
			if ( !to ) return npc::DONE;
			const auto at = common::placeOf( *to ), here = common::placeOf( self );
			if ( first ) { npc::halt( self ); npc::aim( self, npc::Aim::AT, at ); }
			const auto way = limen::NpcBehavior::facingOf( self );
			pod::Vector3f to2 = at - here; to2.y = 0.0f;
			const float length = limen::vector::norm( to2 ), across = std::sqrt( way.x * way.x + way.z * way.z );
			const bool facing = length < 1.0e-3f || across < 1.0e-3f || ( way.x * to2.x + way.z * to2.z ) / ( length * across ) > 0.98f;
			return facing || since >= 2.0f ? npc::DONE : npc::RUNNING;
		}
		if ( step.kind == "align" ) {
			// (as `what` faces: its forward, level)
			auto* to = ::named( self, step.what );
			if ( !to || !to->hasComponent<pod::Transform<>>() ) return npc::DONE;
			auto way = limen::transform::axes( limen::transform::flatten( to->getComponent<pod::Transform<>>() ) ).forward;
			way.y = 0.0f;
			if ( limen::vector::norm( way ) < 1.0e-4f ) return npc::DONE;
			const auto here = common::placeOf( self ), at = here + limen::vector::normalize( way ) * 4.0f;
			if ( first ) { npc::halt( self ); npc::aim( self, npc::Aim::AT, at ); }
			const auto facing = limen::NpcBehavior::facingOf( self );
			const float across = std::sqrt( facing.x * facing.x + facing.z * facing.z );
			const bool aligned = across < 1.0e-3f || ( facing.x * way.x + facing.z * way.z ) / ( across * limen::vector::norm( way ) ) > 0.98f;
			return aligned || since >= 2.0f ? npc::DONE : npc::RUNNING;
		}
		if ( step.kind == "play" ) {
			// (`number`: the step is done so many seconds in, the clip playing on: a script's event in it)
			if ( first ) { if ( npc::walks( self ) ) npc::halt( self ); common::once( self, step.what ); }
			return since >= ( step.number > 0.0f ? step.number : common::lengthOf( self, step.what ) ) ? npc::DONE : npc::RUNNING;
		}
		if ( step.kind == "loop" ) {
			if ( first ) { if ( npc::walks( self ) ) npc::halt( self ); common::stand( self, step.what ); }
			return step.number > 0.0f && since >= step.number ? npc::DONE : npc::RUNNING; // (until it is cancelled, or its `number` s)
		}
		if ( step.kind == "say" ) { common::say( self, step.what ); return npc::DONE; }
		if ( step.kind == "wait" ) return since >= step.number ? npc::DONE : npc::RUNNING;
		if ( step.kind == "use" ) {
			if ( auto* to = ::named( self, step.what ) ) {
				limen::io::Message message;
				// (none named: its use, a press of a button, where it takes one, else TurnOn: a trap)
				message.input = !step.value.empty() ? step.value : limen::io::takes( *to, "Use" ) ? limen::stl::string( "Use" ) : limen::stl::string( "TurnOn" );
				message.caller = message.activator = self.uid();
				limen::io::input( *to, message );
			}
			return npc::DONE;
		}
		if ( step.kind == "signal" ) {
			limen::PerformBehavior::tell( self, step.what, step.value, step.number );
			return npc::DONE;
		}
		if ( step.kind == "set" ) {
			auto* on = step.on.empty() ? &self : ::named( self, step.on );
			if ( on ) limen::property::set( *on, step.what, ext::json::decode( step.value ) );
			return npc::DONE;
		}
		if ( step.kind == "link" || step.kind == "unlink" ) {
			auto* on = step.on.empty() ? &self : ::named( self, step.on );
			if ( !on || step.what.empty() ) return npc::DONE;
			if ( step.kind == "unlink" ) limen::io::removeLinks( *on, step.what, step.value );
			else { limen::io::Link link; link.relation = step.what; link.target = step.value; limen::io::addLink( *on, link ); }
			return npc::DONE;
		}
		if ( step.kind == "forget" ) {
			m.run.known.clear(); m.run.enemy = 0; m.run.seen = false;
			return npc::DONE;
		}
		if ( step.kind == "enemy" ) {
			// (wholly aware of it where it is, its enemy)
			auto* to = ::named( self, step.what );
			if ( !to || !to->hasComponent<pod::Transform<>>() ) return npc::DONE;
			const auto at = common::placeOf( *to );
			const double now = common::now();
			limen::NpcBehavior::Known* known = nullptr;
			for ( auto& k : m.run.known ) if ( k.uid == to->uid() ) known = &k;
			if ( !known ) { known = &m.run.known.emplace_back(); known->uid = to->uid(); }
			known->level = known->peak = 3; known->since = known->contact = known->rising = now; known->at = known->aim = at;
			m.run.enemy = to->uid();
			if ( m.run.alert < 3 ) m.run.alert = 3;
			return npc::DONE;
		}
		if ( step.kind == "cue" ) {
			if ( auto* cue = ::byUid( this->getComponent<State>().run.cue ) ) limen::io::fire( *cue, step.what, {}, self.uid() );
			return npc::DONE;
		}
		if ( step.kind == "output" ) { limen::io::fire( self, step.what, {}, self.uid() ); return npc::DONE; }
		if ( step.kind == "die" ) { npc::kill( self, self.uid() ); return npc::DONE; }
		(void) m;
		return npc::DONE; // (a kind it does not know: passed by)
	}

	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		// a scene it performs, or is told to: as weighty as it is
		{ "perform.scene", []( limen::Object& self ) -> float {
			if ( auto& s = this->getComponent<State>(); s.run.resume ) {
				if ( auto* cue = ::byUid( s.run.resume ); cue && cue->hasComponent<limen::CueBehavior::State>() ) limen::CueBehavior::resume( *cue, self );
				s.run.resume = 0;
			}
			::observe( self );
			const auto& m = this->getComponent<Npc>();
			if ( m.run.dead ) return 0.0f;
			const int32_t i = ::chosen( self );
			return i != -1 ? ::sceneOf( this->getComponent<State>(), i ).priority : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "perform", { common::task( "perform:scene" ) }, npc::DEAD | npc::DISABLED }; } },
	};
	void defineTasks() {
		// its scene's steps in turn; done, it may be performed again as its `again` says
		npc::defineTask( "perform:scene", []( limen::Object& self, const Task&, bool first, float ) -> Status {
			auto& s = this->getComponent<State>();
			const double at = common::now();
			if ( first && s.run.scene == -1 ) {
				s.run.scene = ::chosen( self );
				if ( s.run.scene == -1 ) return npc::DONE;
				s.run.step = 0; s.run.first = true; s.run.since = at;
				if ( s.run.scene == GIVEN ) s.run.givenTold = false; else s.run.told[s.run.scene] = 0;
				limen::io::fire( self, "OnSceneBegin", limen::io::Parameter( ::sceneOf( s, s.run.scene ).name ), self.uid() );
			}
			if ( s.run.scene == -1 || ( s.run.scene != GIVEN && ( s.run.scene < 0 || (size_t) s.run.scene >= s.scenes.size() ) ) ) { s.run.scene = -1; return npc::DONE; }
			const auto& scene = ::sceneOf( s, s.run.scene );
			for ( size_t guard = 0; guard < 16 && s.run.step < scene.steps.size(); ++guard ) {
				const auto status = ::step( self, scene.steps[s.run.step], s.run.first, (float) ( at - s.run.since ) );
				s.run.first = false;
				if ( status == npc::RUNNING ) return npc::RUNNING;
				if ( status == npc::FAILED ) break;
				++s.run.step; s.run.first = true; s.run.since = at;
			}
			if ( s.run.step < scene.steps.size() ) return npc::RUNNING; // (sixteen at once: the rest next tick)
			const auto name = scene.name;
			if ( s.run.scene == GIVEN ) { if ( !s.run.givenTold ) s.run.cue = 0; } // (done with what its cue gave it, unless it gave another meanwhile)
			else s.run.next[s.run.scene] = scene.again < 0.0f ? std::numeric_limits<double>::infinity() : at + scene.again;
			limen::io::fire( self, "OnSceneEnd", limen::io::Parameter( name ), self.uid() );
			s.run.scene = -1;
			return npc::DONE;
		} );
	}
	static limen::init::Registration performSetup( []{ limen::property::bind<limen::PerformBehavior::State>(); ::defineTasks(); } );
}

bool limen::PerformBehavior::perform( limen::Object& self, const limen::stl::string& name ) {
	if ( !self.hasComponent<State>() ) return false;
	auto& s = this->getComponent<State>();
	::fit( s );
	bool any = false;
	for ( size_t i = 0; i < s.scenes.size(); ++i ) if ( limen::string::lowercase( s.scenes[i].name ) == limen::string::lowercase( name ) && common::now() >= s.run.next[i] ) { s.run.told[i] = 1; any = true; }
	if ( any ) self.wake();
	return any;
}
void limen::PerformBehavior::tell( limen::Object& self, const limen::stl::string& name, const limen::stl::string& names, float within ) {
	limen::stl::vector<limen::Object*> told;
	if ( auto* io = limen::io::stateOf( self ) ) for ( const auto& one : limen::string::split( names, "," ) ) {
		const auto trimmed = limen::string::trim( one );
		if ( trimmed.empty() ) continue;
		for ( auto* found : limen::io::targets( *io, trimmed, &self ) ) told.emplace_back( &found->as<limen::Object>() );
	}
	if ( within > 0.0f && !limen::scene::scenes.empty() ) {
		const auto here = common::placeOf( self );
		for ( auto* entity : limen::scene::current().getGraph() ) {
			if ( !entity->hasComponent<State>() || !entity->hasComponent<pod::Transform<>>() ) continue;
			if ( limen::vector::norm( common::placeOf( entity->as<limen::Object>() ) - here ) <= within ) told.emplace_back( &entity->as<limen::Object>() );
		}
	}
	for ( auto* one : told ) perform( *one, name );
}

void limen::PerformBehavior::give( limen::Object& self, const Scene& scene, size_t cue ) {
	auto& s = this->getComponent<State>();
	if ( s.run.scene == GIVEN ) s.run.scene = -1; // (what it performed for another cue ends: this one is begun afresh)
	s.run.given = scene; s.run.cue = cue; s.run.givenTold = true;
	self.wake();
}
bool limen::PerformBehavior::cancel( limen::Object& self, size_t cue ) {
	if ( !self.hasComponent<State>() ) return false;
	auto& s = this->getComponent<State>();
	if ( !s.run.cue || ( cue && s.run.cue != cue ) ) return false;
	s.run.givenTold = false; s.run.cue = 0;
	if ( s.run.scene == GIVEN ) { s.run.scene = -1; if ( npc::walks( self ) ) npc::halt( self ); }
	self.wake();
	return true;
}
size_t limen::PerformBehavior::cueOf( limen::Object& self ) { return self.hasComponent<State>() ? this->getComponent<State>().run.cue : 0; }

void limen::PerformBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	limen::io::attach( self );
	::fit( s );
	using Kind = limen::io::Kind;
	limen::io::declare( self, limen::io::Input{ "Perform", Kind::STRING, "it performs its scene of this name (a signal)", []( limen::Entity& e, const limen::io::Message& msg ) { perform( e.as<limen::Object>(), msg.parameter.text ); } } );
	limen::io::declare( self, limen::io::Output{ "OnSceneBegin", Kind::STRING, "it begins a scene (its name)" } );
	limen::io::declare( self, limen::io::Output{ "OnSceneEnd", Kind::STRING, "it has performed a scene (its name)" } );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
	self.wake();
}
void limen::PerformBehavior::tick( limen::Object& self ) {}
void limen::PerformBehavior::render( limen::Object& self ) {}
void limen::PerformBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

// which scenes are done for good, and when the others may come again (one begun is begun again); the cue whose scene it performs (given again
// from its start as it is read back: limen::CueBehavior::resume)
void limen::PerformBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 2 );
	writer.u32( (uint32_t) run.next.size() );
	for ( size_t i = 0; i < run.next.size(); ++i ) { writer.f64( run.next[i] ); writer.u8( i < run.told.size() ? run.told[i] : 0 ); }
	writer.entity( run.cue );
}
void limen::PerformBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8();
	if ( version != 1 && version != 2 ) return;
	const uint32_t count = reader.u32();
	limen::stl::vector<double> next; limen::stl::vector<uint8_t> told;
	for ( uint32_t i = 0; i < count && i < 4096; ++i ) { next.emplace_back( reader.f64() ); told.emplace_back( reader.u8() ); }
	const size_t cue = version >= 2 ? reader.entity() : 0;
	if ( !reader.ok() ) return;
	run.next = std::move( next ); run.told = std::move( told );
	if ( run.scene >= 0 && (size_t) run.scene < run.told.size() ) run.told[run.scene] = 1;
	run.scene = -1;
	run.givenTold = false; run.cue = 0;
	run.resume = cue; // (at its next think: its cue's own record read by then)
	self.wake();
}

const limen::property::Table& limen::PerformBehavior::Step::properties() {
	using Self = limen::PerformBehavior::Step;
	static const auto table = limen::property::table<Self>( "step", {
		LIMEN_PROPERTY( kind, "kind", "goto, teleport, face, align, play, loop, say, wait, use, signal, set, link, unlink, forget, enemy, output, cue, die" ),
		LIMEN_PROPERTY( what, "what", "what it goes, teleports to, faces, aligns with, plays, says, uses, signals, sets, fires; a link's relation" ),
		LIMEN_PROPERTY( value, "value", "use: the input sent (TurnOn); signal: the names told; set: the value, JSON; link: its target" ),
		LIMEN_PROPERTY( on, "on", "set, link: whose, by name (none: its own)" ),
		LIMEN_PROPERTY( number, "number", "goto: 1 runs; wait: seconds; play: seconds of it before the next step, 0 all; signal: metres within which those that perform are told" ),
	} );
	return table;
}
const limen::property::Table& limen::PerformBehavior::Scene::properties() {
	using Self = limen::PerformBehavior::Scene;
	static const auto table = limen::property::table<Self>( "scene", {
		LIMEN_PROPERTY( name, "name", "its name: what tells it to perform it (Perform, a signal)" ),
		LIMEN_PROPERTY( steps, "steps", "what it does, in turn" ),
		LIMEN_PROPERTY( priority, "priority", "its bid over what it does (a fight's 50)" ),
		LIMEN_PROPERTY( watch.radius, "watch.radius", "metres across within which the player starts it; 0 none (told only)" ).min( 0 ),
		LIMEN_PROPERTY( watch.height, "watch.height", "metres up or down within which" ).min( 0 ),
		LIMEN_PROPERTY( watch.at, "watch.at", "the place it watches, by name (none: its own)" ),
		LIMEN_PROPERTY( watch.least, "watch.least", "the least aware it may be" ),
		LIMEN_PROPERTY( watch.most, "watch.most", "the most aware it may be" ),
		LIMEN_PROPERTY( watch.self, "watch.self", "it watches itself come within, not the player" ),
		LIMEN_PROPERTY( again, "again", "seconds before it may be performed again; less than 0 once" ),
	} );
	return table;
}
const limen::property::Table& limen::PerformBehavior::State::properties() {
	using Self = limen::PerformBehavior::State;
	static const auto table = limen::property::table<Self>( "perform", {
		LIMEN_PROPERTY( scenes, "perform.scenes", "the scenes it performs: { name, steps, priority, watch, again }" ),
	} );
	return table;
}
