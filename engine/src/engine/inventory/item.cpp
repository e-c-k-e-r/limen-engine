#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ItemBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ItemBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::ItemBehavior::State;
	using Kind = limen::io::Kind;

	// its body once it is in a world
	pod::PhysicsBody* bodyOf( limen::Entity& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = entity.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	// it will have one: its description says a shape
	bool bodied( limen::Entity& entity ) { return entity.hasComponent<limen::ObjectBehavior::State>() && entity.getComponent<limen::ObjectBehavior::State>().physics.type != limen::ObjectBehavior::NONE; }

	// its draws hidden or shown: a node's of the graph it is in, every node's of one it roots; false while one is still to come
	bool drawn( limen::Object& self, bool hidden ) {
		bool done = true;
		limen::Object* root = NULL;
		if ( const auto* node = limen::graph::nodeOf( self, &root ); node && root && node->mesh >= 0 ) {
			if ( limen::graph::objectOf( &self ) ) limen::graph::setHidden( *root, *node, hidden );
			else done = false;
		}
		if ( limen::graph::instanceOf( self ) ) {
			const auto& model = limen::graph::modelOf( self );
			for ( size_t i = 0; i < model.nodes.size(); ++i ) {
				if ( model.nodes[i].mesh < 0 ) continue;
				if ( limen::graph::hasObject( self, (int32_t) i ) ) limen::graph::setHidden( self, model.nodes[i], hidden );
				else done = false;
			}
		} else if ( const auto* origin = limen::description::originOf( self ); origin && origin->description && origin->description->graphed() ) done = false; // (its graph is still loading)
		return done;
	}
	// its body out of collisions and frozen, or back as it was; false while it is still to come
	bool bodily( limen::Object& self, State& m, bool out ) {
		auto* body = ::bodyOf( self );
		if ( !body ) return !::bodied( self );
		if ( out ) {
			if ( !m.run.categorized ) {
				m.run.category = body->collider.category;
				m.run.categorized = true;
				const float reach = limen::vector::norm( body->bounds.max - body->bounds.min ) * 0.5f;
				m.run.reach = reach > 0.0f && reach < 4.0f ? reach : 0.5f; // (a box not yet fitted, or none)
			}
			limen::physics::setColliderCategory( *body, (uint32_t) pod::Collider::CATEGORY_NONE );
			if ( body->inverseMass > 0.0f ) limen::physics::freeze( *body );
		} else if ( m.run.categorized ) {
			limen::physics::setColliderCategory( *body, m.run.category );
			m.run.categorized = false;
			if ( body->inverseMass > 0.0f ) limen::physics::freeze( *body, false );
		}
		return true;
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration itemProperties( []{ limen::property::bind<limen::ItemBehavior::State>( ::changed ); } );
}

bool limen::ItemBehavior::settle( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	const bool out = m.run.out;
	const bool done = ::drawn( self, out ) & ::bodily( self, m, out );
	if ( !done ) { self.freeze( false ); return false; }
	// stowed and not in hand: nothing of it ticks until it is let out or taken in hand
	self.freeze( out && !m.run.hand );
	return true;
}
const limen::stl::string& limen::ItemBehavior::kindOf( limen::Object& self ) {
	const auto& m = this->getComponent<State>();
	if ( !m.kind.empty() ) return m.kind;
	if ( !m.name.empty() ) return m.name;
	return self.name();
}

void limen::ItemBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( m.stowed && !m.run.holder ) m.run.out = true; // (until what holds it takes it in)
	m.stack = std::max<uint32_t>( 1, m.stack );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Use", Kind::NONE, "taken by who uses it, when that takes", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& item = e.getComponent<State>();
		auto* user = limen::Entity::find( msg.activator );
		if ( !item.take || item.run.holder || !user || !user->hasComponent<limen::InventoryBehavior::State>() || !user->getComponent<limen::InventoryBehavior::State>().takes ) return;
		limen::inventory::give( user->as<limen::Object>(), e.as<limen::Object>() );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnTaken", Kind::NONE, "something took it (the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnDropped", Kind::NONE, "what held it let it go (the activator)" } );
}
void limen::ItemBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	if ( settle( self ) ) this->sleepAt( limen::scene::SLEEP_MOVER, token );
}
static limen::init::Registration ItemBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::ItemBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::ItemBehavior::render( limen::Object& self ) {}
void limen::ItemBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::ItemBehavior::State::properties() {
	using Self = limen::ItemBehavior::State;
	static const auto table = limen::property::table<Self>( "item", {
		LIMEN_PROPERTY( name, "item.name", "as shown; its entity's name when empty" ),
		LIMEN_PROPERTY( slot, "item.slot", "1 to 9: held in hand, chosen by that key; 0 never in hand" ).min( 0 ).max( 9 ),
		LIMEN_PROPERTY( count, "item.count", "how many it is" ).min( 1 ),
		LIMEN_PROPERTY( stack, "item.stack", "most in one: one of its kind is added where one has room" ).min( 1 ),
		LIMEN_PROPERTY( kind, "item.kind", "what stacks with it; its name when empty" ),
		LIMEN_PROPERTY( take, "item.take", "a use takes it, by one that takes" ),
		LIMEN_PROPERTY( keep, "item.keep", "never let go: not dropped, not given on" ),
		LIMEN_PROPERTY( stowed, "item.stowed", "in something from its start: out of the world until taken in" ),
	} );
	return table;
}
// what holds it, how many it is, whether it is out of the world and in hand
void limen::ItemBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.entity( run.holder );
	writer.u32( count );
	writer.u8( ( run.out ? 1 : 0 ) | ( run.hand ? 2 : 0 ) );
}
void limen::ItemBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const size_t holder = reader.entity();
	const uint32_t had = reader.u32();
	const uint8_t flags = reader.u8();
	if ( !reader.ok() ) return;
	run.holder = holder;
	count = std::max<uint32_t>( 1, had );
	run.out = ( flags & 1 ) != 0;
	run.hand = ( flags & 2 ) != 0;
	self.freeze( false ); // (settled again on its tick)
	self.wake();
}
