#pragma once


#define UF_BEHAVIOR_DEFINE_TYPE() // static constexpr const char* type = __FILE__;
#define UF_BEHAVIOR_DEFINE_TRAITS() namespace Traits { extern UF_API bool ticks; extern UF_API bool renders; extern UF_API uf::stl::string thread; }
#define UF_BEHAVIOR_DEFINE_STATE(...) struct State : public pod::Behavior::State {\
public:\
	__VA_ARGS__\
}

#define UF_BEHAVIOR_DEFINE_FUNCTIONS()\
	void UF_API attach( uf::Entity& );\
	void UF_API initialize( uf::Object& );\
	void UF_API tick( uf::Object& );\
	void UF_API render( uf::Object& );\
	void UF_API destroy( uf::Object& );

#define EXT_BEHAVIOR_DEFINE_TRAITS() namespace Traits { extern bool ticks; extern bool renders; extern uf::stl::string thread; }
#define EXT_BEHAVIOR_DEFINE_FUNCTIONS()\
	void attach( uf::Entity& );\
	void initialize( uf::Object& );\
	void tick( uf::Object& );\
	void render( uf::Object& );\
	void destroy( uf::Object& );

#define UF_BEHAVIOR_TRAITS_CPP( OBJ, TICKS, RENDERS, THREAD)\
	bool OBJ::Traits::TICKS;\
	bool OBJ::Traits::RENDERS;\
	uf::stl::string OBJ::Traits::THREAD;

#define UF_BEHAVIOR_ENTITY_STATE_H( OBJ, STATE )\
	namespace OBJ ## Behavior {\
		UF_BEHAVIOR_DEFINE_TYPE;\
		UF_BEHAVIOR_DEFINE_TRAITS;\
		UF_BEHAVIOR_DEFINE_FUNCTIONS;\
		UF_BEHAVIOR_DEFINE_STATE STATE;\
	};

#define UF_BEHAVIOR_ENTITY_H( OBJ ) UF_BEHAVIOR_ENTITY_STATE_H( OBJ, struct State{}; )

#define UF_BEHAVIOR_ENTITY_CPP_BEGIN( OBJ )\
	void OBJ ## Behavior::attach( uf::Entity& self ) {\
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

#define UF_BEHAVIOR_ENTITY_CPP_ATTACH( OBJ ) {\
	OBJ ## Behavior::attach( *this );\
}

#define UF_BEHAVIOR_ENTITY_CPP_END( OBJ )

