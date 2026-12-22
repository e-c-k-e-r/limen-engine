#include <limen/engine/scene/scene.h>
#include <limen/engine/description/description.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/math/physics.h>
#include <limen/engine/graph/graph.h>

LIMEN_BEHAVIOR_ENTITY_CPP_BEGIN(limen::Scene)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::SceneBehavior, ticks = false, renders = false, thread = "")
#define this ((limen::Scene*) &self)
void limen::SceneBehavior::initialize( limen::Object& self ) {
	limen::renderer::states::rebuild = true;

	this->addHook( "system:Destroy", [&](pod::payloads::Entity& payload){
		auto& entity = limen::Entity::resolve( payload.entity ); // by uid: the pointer may be freed before the queued hook runs
		if ( &entity == &limen::Entity::null ) return;
		entity.as<limen::Object>().queueDeletion();
	});

	limen::physics::initialize( self );
	limen::graph::initialize( self );

	auto& metadata = this->getComponent<limen::SceneBehavior::State>();
}
void limen::SceneBehavior::tick( limen::Object& self ) {}
void limen::SceneBehavior::render( limen::Object& self ) {}
void limen::SceneBehavior::destroy( limen::Object& self ) {
	limen::renderer::states::rebuild = true;
}
#undef self
LIMEN_BEHAVIOR_ENTITY_CPP_END(Scene)