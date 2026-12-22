#include <limen/ext/lua/hook.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/properties.h>
#include <limen/utils/io/fmt.h>

#include <atomic>
#include <memory>

namespace {
	bool given( const sol::object& value ) { return value.valid() && value.get_type() != sol::type::lua_nil && value.get_type() != sol::type::none; }
	limen::stl::string nameOf( const pod::Hook::userdata_t& payload ) { return limen::hook::nameOf( pod::Hook::Type{ payload.type(), payload.size() } ); }
}

pod::Hook::function_t ext::lua::handler( const LUA_FUN& function ) {
	auto said = std::make_shared<std::atomic<bool>>( false ); // a payload it cannot be given, said once
	return [function, said]( const pod::Hook::userdata_t& payload ) -> pod::Hook::userdata_t {
		lua_State* L = function.lua_state();
		const pod::Hook::Described* described = nullptr;
		sol::object argument;
		if ( payload.size() > 0 ) {
			if ( payload.is<ext::lua::Reference>() ) argument = payload.get<ext::lua::Reference>( false ).value;
			else if ( ( described = limen::hook::described( payload.type() ) ) ) {
				ext::lua::pushDescribed( L, *described->properties, payload.data().data );
				argument = sol::stack::pop<sol::object>( L );
			} else {
				if ( !said->exchange( true ) ) LIMEN_MSG_ERROR( "a script's hook is not called: its payload, {}, has no property table (C++'s only)", ::nameOf( payload ) );
				return {};
			}
		}
		auto result = ::given( argument ) ? function( argument ) : function();
	#if LIMEN_LUA_PCALLS
		if ( !result.valid() ) {
			sol::error err = result;
			LIMEN_MSG_ERROR( "{}", err.what() );
			return {};
		}
	#endif
		// what the script wrote reaches the caller, as a C++ hook's does
		if ( described ) ext::lua::fromTable( *described->properties, payload.data().data, argument.as<sol::table>() );
		pod::Hook::userdata_t returned;
		if ( result.return_count() > 0 ) {
			sol::object value = result;
			if ( ::given( value ) ) returned.create<ext::lua::Reference>( ext::lua::Reference{ value } );
		}
		return returned;
	};
}

bool ext::lua::payload( const limen::hook::name_t& name, const sol::object& value, pod::Hook::userdata_t& out ) {
	const auto expects = limen::hook::payloadOf( name );
	if ( !expects.known ) {
		if ( ::given( value ) ) out.create<ext::lua::Reference>( ext::lua::Reference{ value } );
		return true;
	}
	if ( expects.type.none() ) return true; // a notification: what the script gives is not said
	if ( !expects.described ) {
		LIMEN_MSG_ERROR( "hook {}: a script cannot send its payload, {}, which has no property table (C++'s only)", (size_t) name, limen::hook::nameOf( expects.type ) );
		return false;
	}
	out = expects.described->make();
	if ( value.get_type() == sol::type::table ) ext::lua::fromTable( *expects.described->properties, out.data().data, value.as<sol::table>() );
	return true;
}

sol::object ext::lua::result( const limen::hook::return_t& results ) {
	for ( const auto& result : results ) {
		if ( result.size() == 0 ) continue;
		if ( result.is<ext::lua::Reference>() ) return result.get<ext::lua::Reference>( false ).value;
		if ( const auto* described = limen::hook::described( result.type() ) ) {
			lua_State* L = ext::lua::state.lua_state();
			ext::lua::pushDescribed( L, *described->properties, result.data().data );
			return sol::stack::pop<sol::object>( L );
		}
	}
	return sol::lua_nil;
}
#endif
