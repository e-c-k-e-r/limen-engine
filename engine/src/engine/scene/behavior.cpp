#include <uf/engine/scene/scene.h>
#include <uf/engine/description/description.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/math/physics.h>
#include <uf/engine/graph/graph.h>

UF_BEHAVIOR_ENTITY_CPP_BEGIN(uf::Scene)
UF_BEHAVIOR_TRAITS_CPP(uf::SceneBehavior, ticks = false, renders = false, thread = "")
#define this ((uf::Scene*) &self)
void uf::SceneBehavior::initialize( uf::Object& self ) {
	uf::renderer::states::rebuild = true;

	this->addHook( "system:Destroy", [&](pod::payloads::Entity& payload){
		auto& entity = uf::Entity::resolve( payload.entity ); // by uid: the pointer may be freed before the queued hook runs
		if ( &entity == &uf::Entity::null ) return;
		entity.as<uf::Object>().queueDeletion();
	});

	uf::physics::initialize( self );
	uf::graph::initialize( self );

	auto& metadata = this->getComponent<uf::SceneBehavior::Metadata>();
}
void uf::SceneBehavior::tick( uf::Object& self ) {}
void uf::SceneBehavior::render( uf::Object& self ) {}
void uf::SceneBehavior::destroy( uf::Object& self ) {
	uf::renderer::states::rebuild = true;
}
#undef self
UF_BEHAVIOR_ENTITY_CPP_END(Scene)