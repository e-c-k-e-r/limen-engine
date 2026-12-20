#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::BrushBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::BrushBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::BrushBehavior::Metadata;
	using Solidity = ext::BrushBehavior::Solidity;
	using Kind = uf::io::Kind;

	// what it is shown and solid as, once it has them (its node's instance and its body may come after it): true when it is as it says
	bool applied( uf::Object& self, Metadata& m ) {
		auto& run = m.run;
		const int8_t shown = m.enabled ? 1 : 0;
		if ( run.shown != shown ) {
			pod::Graph* graph = NULL;
			auto* node = uf::graph::nodeOf( self, &graph );
			if ( !node || !graph ) run.shown = shown; // (no graph's node: nothing to hide)
			else if ( uf::graph::hasObject( *node ) ) { uf::graph::setHidden( *graph, *node, !m.enabled ); run.shown = shown; }
		}
		const int8_t solid = m.solidity == Solidity::NEVER ? 0 : ( m.enabled || m.solidity == Solidity::ALWAYS ) ? 1 : 0;
		if ( run.solid != solid ) {
			auto* body = self.hasComponent<pod::PhysicsBody>() && self.getComponent<pod::PhysicsBody>().world ? &self.getComponent<pod::PhysicsBody>() : nullptr;
			const bool bodiless = self.hasComponent<uf::ObjectBehavior::Metadata>() && self.getComponent<uf::ObjectBehavior::Metadata>().physics.type == uf::ObjectBehavior::NONE;
			if ( body ) {
				if ( run.category == 0 && body->collider.category != pod::Collider::CATEGORY_NONE ) run.category = body->collider.category; // (its own, as it was made)
				uf::physics::setColliderCategory( *body, solid ? ( run.category ? run.category : (uint32_t) pod::Collider::CATEGORY_STATIC ) : (uint32_t) pod::Collider::CATEGORY_NONE );
				run.solid = solid;
			} else if ( bodiless ) run.solid = solid;
		}
		return run.shown == shown && run.solid == solid;
	}
	void set( uf::Object& self, bool enabled ) {
		self.getComponent<Metadata>().enabled = enabled;
		self.wake();
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) { entity.wake(); }
	static uf::StaticInitialization brushProperties( []{ uf::property::bind<ext::BrushBehavior::Metadata>( ::changed ); } );
}

void ext::BrushBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );

	const auto in = [&]( const char* name, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, Kind::NONE, description, handler } ); };
	in( "Enable", "it is drawn and solid", []( uf::Entity& e, const uf::io::Message& ) { ::set( e.as<uf::Object>(), true ); } );
	in( "Disable", "it is not drawn, and not solid (unless it is always)", []( uf::Entity& e, const uf::io::Message& ) { ::set( e.as<uf::Object>(), false ); } );
	in( "Toggle", "enabled if it is not, else disabled", []( uf::Entity& e, const uf::io::Message& ) { ::set( e.as<uf::Object>(), !e.getComponent<Metadata>().enabled ); } );
	if ( uf::description::sets( self, "io.signals" ) ) {
		in( "TurnOn", "as Enable", []( uf::Entity& e, const uf::io::Message& ) { ::set( e.as<uf::Object>(), true ); } );
		in( "TurnOff", "as Disable", []( uf::Entity& e, const uf::io::Message& ) { ::set( e.as<uf::Object>(), false ); } );
	}
}
void ext::BrushBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	if ( ::applied( self, this->getComponent<Metadata>() ) ) this->sleepAt( uf::scene::SLEEP_MOVER, token ); // (as it says: asleep until it is told)
}
static uf::StaticInitialization BrushBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::BrushBehavior::tick, uf::scene::SLEEP_MOVER ); } );
void ext::BrushBehavior::render( uf::Object& self ) {}
void ext::BrushBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::BrushBehavior::Metadata::properties() {
	using Self = ext::BrushBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "brush", {
		UF_PROPERTY( enabled, "brush.enabled", "drawn and solid" ),
		UF_PROPERTY( solidity, "brush.solidity", "normal (solid when enabled), never, always" ).named( { { "normal", 0 }, { "never", 1 }, { "always", 2 } } ),
	} );
	return table;
}
// what a record keeps of it: nothing of its own (whether it is there: its record's properties); an older record's, whether it was
void ext::BrushBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::BrushBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const bool on = reader.u8() != 0;
	if ( !reader.ok() ) return;
	enabled = on;
	self.wake();
}
