#define LIMEN_NS_GET_LAST(name) limen::string::namespaceGetLast(#name)
#define LIMEN_NS_REMOVE_FIRST(name) limen::string::namespaceRemoveFirst(#name)

#define TOKEN__PASTE(x, y) x ## y
#define TOKEN_PASTE(x, y) TOKEN__PASTE(x, y)

#define LIMEN_LUA_REGISTER_USERTYPE_BEGIN(type) \
namespace {\
	static limen::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		ext::lua::onInitialization( []{\
			limen::stl::string name = LIMEN_NS_GET_LAST(type);\
			auto usertype = ext::lua::state.new_usertype<type>(name);

#define LIMEN_LUA_REGISTER_USERTYPE_DEFINE_RT(k, v) usertype[#k] = v;
#define LIMEN_LUA_REGISTER_USERTYPE_MEMBER_RT(member) usertype[LIMEN_NS_GET_LAST(member)] = &member;
#define LIMEN_LUA_REGISTER_USERTYPE_MEMBER_FUN_RT(member) usertype[LIMEN_NS_GET_LAST(member)] = LIMEN_LUA_C_FUN(member);

#define LIMEN_LUA_REGISTER_USERTYPE_END() \
		});\
	});\
}
/*

namespace sol {\
	template <>\
	struct is_automagical<type> : std::false_type {};\
}\

*/

#define LIMEN_LUA_REGISTER_USERTYPE(type, ...) \
namespace {\
	static limen::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		ext::lua::onInitialization( []{\
			ext::lua::state.new_usertype<type>(LIMEN_NS_GET_LAST(type), __VA_ARGS__);\
			ext::lua::componentGetters[LIMEN_NS_REMOVE_FIRST(type)] = &ext::lua::getComponent<type>;\
			ext::lua::componentCheckers[LIMEN_NS_REMOVE_FIRST(type)] = &ext::lua::hasComponent<type>;\
		});\
	});\
}
#define LIMEN_LUA_REGISTER_COMPONENT(type, ...) \
namespace {\
	static limen::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		ext::lua::onInitialization( []{\
			ext::lua::componentGetters[LIMEN_NS_REMOVE_FIRST(type)] = &ext::lua::getComponent<type>;\
			ext::lua::componentCheckers[LIMEN_NS_REMOVE_FIRST(type)] = &ext::lua::hasComponent<type>;\
		});\
	});\
}
#define LIMEN_LUA_REGISTER_USERTYPE_AND_COMPONENT(type, ...) \
namespace {\
	static limen::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		ext::lua::onInitialization( []{\
			ext::lua::state.new_usertype<type>(LIMEN_NS_GET_LAST(type), __VA_ARGS__);\
			ext::lua::componentGetters[LIMEN_NS_REMOVE_FIRST(type)] = &ext::lua::getComponent<type>;\
			ext::lua::componentCheckers[LIMEN_NS_REMOVE_FIRST(type)] = &ext::lua::hasComponent<type>;\
		});\
	});\
}


#define LIMEN_LUA_REGISTER_USERTYPE_DEFINE(k, v) #k, v
#define LIMEN_LUA_REGISTER_USERTYPE_MEMBER(member) LIMEN_NS_GET_LAST(member), &member
#define LIMEN_LUA_REGISTER_USERTYPE_MEMBER_FUN(member) LIMEN_NS_GET_LAST(member), LIMEN_LUA_C_FUN(member)

#define LIMEN_LUA_REGISTER_ENUM(type, ...) \
namespace {\
	static limen::StaticInitialization TOKEN_PASTE(STATIC_INITIALIZATION_, __LINE__)( []{\
		ext::lua::onInitialization( []{\
			ext::lua::state.new_enum(LIMEN_NS_GET_LAST(type), __VA_ARGS__);\
		});\
	});\
}

#define LIMEN_LUA_C_FUN(x) &x
#define LIMEN_LUA_WRAP_FUN(x) LIMEN_LUA_C_FUN(x)