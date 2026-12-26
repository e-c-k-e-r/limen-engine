#include "./input/behavior.h"
#include "./movement/behavior.h"
#include "./interaction/behavior.h"
#include "./camera/behavior.h"
#include "./model/behavior.h"
#include "./life/behavior.h"

namespace limen {
	class Player : public limen::Object {
	};
}

LIMEN_OBJECT_REGISTER_BEGIN(limen::Player)
	LIMEN_OBJECT_BIND_BEHAVIOR(limen::PlayerInputBehavior)
	LIMEN_OBJECT_BIND_BEHAVIOR(limen::PlayerMovementBehavior)
	LIMEN_OBJECT_BIND_BEHAVIOR(limen::PlayerInteractionBehavior)
	LIMEN_OBJECT_BIND_BEHAVIOR(limen::PlayerCameraBehavior)
	LIMEN_OBJECT_BIND_BEHAVIOR(limen::PlayerLifeBehavior)
LIMEN_OBJECT_REGISTER_END()