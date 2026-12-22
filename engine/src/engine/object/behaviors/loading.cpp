#include <limen/engine/object/behaviors/loading.h>
#include <limen/engine/description/description.h>

#include <limen/engine/scene/scene.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/thread/thread.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::LoadingBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LoadingBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void limen::LoadingBehavior::initialize( limen::Object& self ) {
	this->addHook( "system:Load.Finished.%UID%", [&](){
		auto& scene = limen::scene::current();
		auto& parent = this->getParent();
		auto& metadata = this->getComponent<limen::ObjectBehavior::State>();

		if ( !metadata.system.loaded ) {
			LIMEN_MSG_ERROR("invalid hook invocation: system:Load.Finished: {}", this->uid());
			return;
		}

		// unbind loading behavior
		this->removeBehavior(pod::Behavior{.type = TYPE(limen::LoadingBehavior::State)});

		// 
		if ( parent.uid() == scene.uid() ) return;

		// re-parent to main scene
		scene.moveChild(*this);
		// erase previous parent
		parent.getParent().removeChild(parent);
		// ???
		parent.process([&]( limen::Entity* entity ) {
			if ( !entity || !entity->isValid() || !entity->hasComponent<pod::Transform<>>() ) return;
			auto& transform = entity->getComponent<pod::Transform<>>();
			transform.scale = { 0, 0, 0 };
			entity->render();
		});	
		// queue destruction of parent
		pod::payloads::Entity payload;
		payload.entity = parent.resolvable();
		scene.queueHook("system:Destroy", payload);
	});
}
void limen::LoadingBehavior::tick( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();

	if ( metadata.system.loaded ) return;

	size_t loading = 0;
	size_t loaded = 1;

	this->process([&]( limen::Entity* entity ) {
		if ( !entity || !entity->isValid() || !entity->hasComponent<limen::ObjectBehavior::State>() ) return;
		auto& metadata = entity->getComponent<limen::ObjectBehavior::State>();

		if ( metadata.system.load.ignore ) return;

		++loading;
		// loading not finished
		if ( metadata.system.load.progress < metadata.system.load.total ) return;
		++loaded;
	});

	if ( loading == loaded ) {
		metadata.system.loaded = true;
		this->lazyCallHook("system:Load.Finished.%UID%");
	}
}
void limen::LoadingBehavior::render( limen::Object& self ) {}
void limen::LoadingBehavior::destroy( limen::Object& self ) {}
#undef this