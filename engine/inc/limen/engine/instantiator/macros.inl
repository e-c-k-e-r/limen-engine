#pragma once

// each registration is undone as its module closes (an addon's, unloaded); the BEGIN..END form is not, the engine's own

#define LIMEN_OBJECT_REGISTER_CPP( OBJ ) \
namespace {\
	static limen::init::Registration TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		limen::instantiator::registerObject<OBJ>( LIMEN_NS_GET_LAST(OBJ) );\
	}, []{ limen::instantiator::unregisterObject( LIMEN_NS_GET_LAST(OBJ) ); });\
}

#define LIMEN_BEHAVIOR_REGISTER_CPP( BEHAVIOR ) \
namespace {\
	static limen::init::Registration TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		limen::instantiator::registerBehavior(LIMEN_NS_GET_LAST(BEHAVIOR), pod::Behavior{\
			.type = TYPE(BEHAVIOR::State),\
			.traits = {\
				.ticks = BEHAVIOR::Traits::ticks,\
				.renders = BEHAVIOR::Traits::renders,\
				.thread = BEHAVIOR::Traits::thread,\
			},\
			.initialize = BEHAVIOR::initialize,\
			.tick = BEHAVIOR::tick,\
			.render = BEHAVIOR::render,\
			.destroy = BEHAVIOR::destroy,\
		});\
	}, []{ limen::instantiator::unregisterBehavior( LIMEN_NS_GET_LAST(BEHAVIOR) ); });\
}

#define LIMEN_BEHAVIOR_REGISTER_AS_OBJECT( BEHAVIOR, OBJ )\
namespace {\
	static limen::init::Registration TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		limen::instantiator::registerBinding( LIMEN_NS_GET_LAST(OBJ), LIMEN_NS_GET_LAST(BEHAVIOR) );\
	}, []{ limen::instantiator::unregisterBinding( LIMEN_NS_GET_LAST(OBJ), LIMEN_NS_GET_LAST(BEHAVIOR) ); });\
}

#define LIMEN_OBJECT_REGISTER_BEGIN( OBJ )\
namespace {\
	static limen::init::Registration TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		limen::stl::string name = LIMEN_NS_GET_LAST(OBJ);\
		limen::instantiator::registerObject<OBJ>( name );

#define LIMEN_OBJECT_BIND_BEHAVIOR( BEHAVIOR )\
		limen::instantiator::registerBinding( name, LIMEN_NS_GET_LAST(BEHAVIOR) );

#define LIMEN_OBJECT_REGISTER_BEHAVIOR( BEHAVIOR )\
		limen::instantiator::registerBehavior(LIMEN_NS_GET_LAST(BEHAVIOR), pod::Behavior{\
			.type = TYPE(BEHAVIOR::State),\
			.traits = {\
				.ticks = BEHAVIOR::Traits::ticks,\
				.renders = BEHAVIOR::Traits::renders,\
				.thread = BEHAVIOR::Traits::thread,\
			},\
			.initialize = BEHAVIOR::initialize,\
			.tick = BEHAVIOR::tick,\
			.render = BEHAVIOR::render,\
			.destroy = BEHAVIOR::destroy,\
		});\
		LIMEN_OBJECT_BIND_BEHAVIOR( BEHAVIOR )

#define LIMEN_OBJECT_REGISTER_END()\
	});\
}
