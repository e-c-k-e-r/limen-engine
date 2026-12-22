#pragma once


#define LIMEN_BEHAVIOR_DEFINE_TYPE() // static constexpr const char* type = __FILE__;
#define LIMEN_BEHAVIOR_DEFINE_TRAITS() namespace Traits { extern LIMEN_API bool ticks; extern LIMEN_API bool renders; extern LIMEN_API limen::stl::string thread; }
#define LIMEN_BEHAVIOR_DEFINE_STATE(...) struct State : public pod::Behavior::State {\
public:\
	__VA_ARGS__\
}

#define LIMEN_BEHAVIOR_DEFINE_FUNCTIONS()\
	void LIMEN_API attach( limen::Entity& );\
	void LIMEN_API initialize( limen::Object& );\
	void LIMEN_API tick( limen::Object& );\
	void LIMEN_API render( limen::Object& );\
	void LIMEN_API destroy( limen::Object& );

#define EXT_BEHAVIOR_DEFINE_TRAITS() namespace Traits { extern bool ticks; extern bool renders; extern limen::stl::string thread; }
#define EXT_BEHAVIOR_DEFINE_FUNCTIONS()\
	void attach( limen::Entity& );\
	void initialize( limen::Object& );\
	void tick( limen::Object& );\
	void render( limen::Object& );\
	void destroy( limen::Object& );

#define LIMEN_BEHAVIOR_TRAITS_CPP( OBJ, TICKS, RENDERS, THREAD)\
	bool OBJ::Traits::TICKS;\
	bool OBJ::Traits::RENDERS;\
	limen::stl::string OBJ::Traits::THREAD;

#define LIMEN_BEHAVIOR_ENTITY_STATE_H( OBJ, STATE )\
	namespace OBJ ## Behavior {\
		LIMEN_BEHAVIOR_DEFINE_TYPE;\
		LIMEN_BEHAVIOR_DEFINE_TRAITS;\
		LIMEN_BEHAVIOR_DEFINE_FUNCTIONS;\
		LIMEN_BEHAVIOR_DEFINE_STATE STATE;\
	};

#define LIMEN_BEHAVIOR_ENTITY_H( OBJ ) LIMEN_BEHAVIOR_ENTITY_STATE_H( OBJ, struct State{}; )

#define LIMEN_BEHAVIOR_ENTITY_CPP_BEGIN( OBJ )\
	void OBJ ## Behavior::attach( limen::Entity& self ) {\
		self.addBehavior(pod::Behavior{\
			.type = TYPE(OBJ ## Behavior::State)/*OBJ ## Behavior::type*/,\
			.traits = {\
				.ticks = OBJ ## Behavior::Traits::ticks,\
				.renders = OBJ ## Behavior::Traits::renders,\
				.thread = OBJ ## Behavior::Traits::thread,\
			},\
			.initialize = OBJ ## Behavior::initialize,\
			.tick = OBJ ## Behavior::tick,\
			.render = OBJ ## Behavior::render,\
			.destroy = OBJ ## Behavior::destroy,\
		});\
	}

#define LIMEN_BEHAVIOR_ENTITY_CPP_ATTACH( OBJ ) {\
	OBJ ## Behavior::attach( *this );\
}

#define LIMEN_BEHAVIOR_ENTITY_CPP_END( OBJ )

