#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/singletons/pre_main.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::BrushBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::BrushBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::BrushBehavior::State;
	using Solidity = limen::BrushBehavior::Solidity;
	using Kind = limen::io::Kind;

	// applies shown and solid once its node's instance and body exist, which may come later; true once both match
	bool applied( limen::Object& self, State& m ) {
		auto& run = m.run;
		const int8_t shown = m.enabled ? 1 : 0;
		if ( run.shown != shown ) {
			limen::Object* root = NULL;
			auto* node = limen::graph::nodeOf( self, &root );
			if ( !node || !root ) run.shown = shown; // no graph node: nothing to hide
			else if ( limen::graph::objectOf( &self ) ) { limen::graph::setHidden( *root, *node, !m.enabled ); run.shown = shown; }
		}
		const int8_t solid = m.solidity == Solidity::NEVER ? 0 : ( m.enabled || m.solidity == Solidity::ALWAYS ) ? 1 : 0;
		if ( run.solid != solid ) {
			auto* body = self.hasComponent<pod::PhysicsBody>() && self.getComponent<pod::PhysicsBody>().world ? &self.getComponent<pod::PhysicsBody>() : nullptr;
			const bool bodiless = self.hasComponent<limen::ObjectBehavior::State>() && self.getComponent<limen::ObjectBehavior::State>().physics.type == limen::ObjectBehavior::NONE;
			if ( body ) {
				if ( run.category == 0 && body->collider.category != pod::Collider::CATEGORY_NONE ) run.category = body->collider.category; // its original category
				limen::physics::setColliderCategory( *body, solid ? ( run.category ? run.category : (uint32_t) pod::Collider::CATEGORY_STATIC ) : (uint32_t) pod::Collider::CATEGORY_NONE );
				run.solid = solid;
			} else if ( bodiless ) run.solid = solid;
		}
		return run.shown == shown && run.solid == solid;
	}
	void set( limen::Object& self, bool enabled ) {
		self.getComponent<State>().enabled = enabled;
		self.wake();
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::StaticInitialization brushProperties( []{ limen::property::bind<limen::BrushBehavior::State>( ::changed ); } );
}

void limen::BrushBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );

	const auto in = [&]( const char* name, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, Kind::NONE, description, handler } ); };
	in( "Enable", "it is drawn and solid", []( limen::Entity& e, const limen::io::Message& ) { ::set( e.as<limen::Object>(), true ); } );
	in( "Disable", "it is not drawn, and not solid (unless it is always)", []( limen::Entity& e, const limen::io::Message& ) { ::set( e.as<limen::Object>(), false ); } );
	in( "Toggle", "enabled if it is not, else disabled", []( limen::Entity& e, const limen::io::Message& ) { ::set( e.as<limen::Object>(), !e.getComponent<State>().enabled ); } );
	if ( limen::description::sets( self, "io.signals" ) ) {
		in( "TurnOn", "as Enable", []( limen::Entity& e, const limen::io::Message& ) { ::set( e.as<limen::Object>(), true ); } );
		in( "TurnOff", "as Disable", []( limen::Entity& e, const limen::io::Message& ) { ::set( e.as<limen::Object>(), false ); } );
	}
}
void limen::BrushBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	if ( ::applied( self, this->getComponent<State>() ) ) this->sleepAt( limen::scene::SLEEP_MOVER, token ); // applied: asleep until an input
}
static limen::StaticInitialization BrushBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::BrushBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::BrushBehavior::render( limen::Object& self ) {}
void limen::BrushBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::BrushBehavior::State::properties() {
	using Self = limen::BrushBehavior::State;
	static const auto table = limen::property::table<Self>( "brush", {
		LIMEN_PROPERTY( enabled, "brush.enabled", "drawn and solid" ),
		LIMEN_PROPERTY( solidity, "brush.solidity", "normal (solid when enabled), never, always" ).named( { { "normal", 0 }, { "never", 1 }, { "always", 2 } } ),
	} );
	return table;
}
// nothing recorded beyond properties; version 1 held enabled
void limen::BrushBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::BrushBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool on = reader.u8() != 0;
	if ( !reader.ok() ) return;
	enabled = on;
	self.wake();
}
