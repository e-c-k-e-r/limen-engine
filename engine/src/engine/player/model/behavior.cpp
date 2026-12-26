#include "behavior.h"
#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>

#include <limen/ext/json/json.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/editor/editor.h>

namespace {
	void given( limen::Entity& );
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PlayerModelBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PlayerModelBehavior, ticks = true, renders = false, thread = limen::thread::asyncThreadName)
#define this ((limen::Scene*) &self)
void limen::PlayerModelBehavior::initialize( limen::Object& self ) {
	auto& scene = limen::scene::current();
	auto& controller = scene.getPlayer();
	auto& controllerTransform = controller.getComponent<pod::Transform<>>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& metadata = this->getComponent<limen::PlayerModelBehavior::State>();
//	transform.reference = &controllerTransform;
//	metadata.reference = &controllerTransform;

	limen::description::load( self, metadata );

	::given( self );
}
void limen::PlayerModelBehavior::tick( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::PlayerModelBehavior::State>();

	if ( metadata.track ) {
		auto& scene = limen::scene::current();
		auto& controller = scene.getPlayer();
		auto& controllerTransform = controller.getComponent<pod::Transform<>>();
	
		auto& transform = this->getComponent<pod::Transform<>>();
		
		transform.reference = &controllerTransform;
		metadata.reference = &controllerTransform;
	}

	// hidden or shown as `hide` says, once its draws are all in (a death shows it: PlayerLifeBehavior); seen by the editor's eye, not the player's, shown
	const bool hidden = metadata.hide && !limen::editor::editing();
	if ( metadata.set && hidden == metadata.hidden ) return;
	size_t draws = 0, made = 0;
	this->process([&](limen::Entity* entity){
		if ( !entity->hasComponent<pod::Drawable>() ) return;
		++draws;
		const auto object = entity->getComponent<pod::Drawable>().object;
		if ( !object ) return;
		++made;
		limen::renderer::setHidden( object, hidden );
	});
	metadata.hidden = hidden;
	metadata.set = draws > 0 && made == draws;
}

void limen::PlayerModelBehavior::render( limen::Object& self ){}
void limen::PlayerModelBehavior::destroy( limen::Object& self ){}
#undef this
const limen::property::Table& limen::PlayerModelBehavior::State::properties() {
	using Self = limen::PlayerModelBehavior::State;
	static const auto table = limen::property::table<Self>( "player model", {
		LIMEN_PROPERTY( track, "track", "follows the player" ),
		LIMEN_PROPERTY( hide, "hide", "hidden (own body, first person)" ),
	} );
	return table;
}
namespace {
	// applies its settings: hidden again per `hide`, tracking the player or not
	void given( limen::Entity& self ) {
		auto& metadata = self.getComponent<limen::PlayerModelBehavior::State>();
		auto& transform = self.getComponent<pod::Transform<>>();
		metadata.scale = transform.scale;
		metadata.set = false;
		transform.reference = metadata.track ? metadata.reference : NULL;
	}
	// a property change reapplies its settings
	void changed( limen::Entity& self, const limen::property::Property& ) { ::given( self ); }
	static limen::init::Registration playerModelProperties( []{ limen::property::bind<limen::PlayerModelBehavior::State>( ::changed ); } );
}
