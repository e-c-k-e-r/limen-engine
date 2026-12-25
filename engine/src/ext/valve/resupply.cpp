// Source's item_dynamic_resupply: what the player needs most (ext::valve::resupplyFor) made where it is as it comes out into the world (a map's, at its
// start; a crate's, as it breaks), and it is gone
#include <limen/config.h>
#if LIMEN_USE_VALVE
#include <limen/ext/valve/items.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/object/object.h>
#include <limen/engine/description/description.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/init/init.h>
#include "../../engine/inventory/behavior.h"

namespace limen {
	namespace ResupplyBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct { bool done = false; double looked = -1.0; } run;
		);
	}
}
LIMEN_BEHAVIOR_REGISTER_CPP(limen::ResupplyBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ResupplyBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

void limen::ResupplyBehavior::initialize( limen::Object& self ) { self.wake(); } // (a map's entity starts asleep)
void limen::ResupplyBehavior::tick( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.run.done ) return;
	// in something (a crate): not yet
	if ( this->hasComponent<limen::ItemBehavior::State>() && this->getComponent<limen::ItemBehavior::State>().run.out ) return;
	auto& scene = limen::scene::current();
	auto& player = scene.getPlayer();
	if ( &player == &scene ) return; // (no player yet)
	// the world under it in (its region's streamed): what it makes would fall through otherwise; looked for a few times a second
	const auto at = limen::transform::flatten( this->getComponent<pod::Transform<>>() ).position;
	if ( limen::time::current - m.run.looked < 0.25 ) return;
	m.run.looked = limen::time::current;
	pod::Ray ray; ray.origin = at + pod::Vector3f{ 0, 0.25f, 0 }; ray.direction = { 0, -1, 0 };
	const auto ground = limen::physics::rayCast( ray, limen::physics::getWorld(), 8.0f );
	if ( !ground.hit || !ground.body || ground.body->inverseMass > 0.0f ) return; // (the world's, not a prop's)
	m.run.done = true;
	const auto chosen = ext::valve::resupplyFor( player.as<limen::Object>() );
	if ( !chosen.empty() ) {
		const auto* description = limen::description::load( FMT_FORMAT( "valve-item://{}.json", chosen ) );
		if ( description ) {
			auto& made = scene.as<limen::Object>().makeChild( *description, false );
			limen::description::spawn( made );
			made.getComponent<pod::Transform<>>().position = at;
			made.initialize();
		}
	}
	self.queueDeletion();
}
void limen::ResupplyBehavior::render( limen::Object& self ) {}
void limen::ResupplyBehavior::destroy( limen::Object& self ) {}
#undef this
#endif
