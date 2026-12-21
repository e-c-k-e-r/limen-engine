#include <uf/ext/lua/payload.h>
#if UF_USE_LUA
#include <uf/utils/memory/unordered_map.h>

#include <mutex>

namespace {
	struct Registry { std::mutex mutex; uf::stl::unordered_map<uf::stl::string, ext::lua::Payload> hooks; };
	Registry& registry() { static auto* instance = new Registry; return *instance; }
}

void ext::lua::payload( const uf::stl::string& hook, const Payload& payload ) {
	auto& registry = ::registry();
	std::lock_guard<std::mutex> lock( registry.mutex );
	registry.hooks[hook] = payload;
}
const ext::lua::Payload* ext::lua::payloadOf( const uf::stl::string& name ) {
	auto& registry = ::registry();
	if ( registry.hooks.empty() ) return nullptr;
	const auto dot = name.rfind( '.' );
	std::lock_guard<std::mutex> lock( registry.mutex );
	auto it = registry.hooks.find( dot == uf::stl::string::npos ? name : name.substr( 0, dot ) );
	return it == registry.hooks.end() ? nullptr : &it->second;
}
void ext::lua::fromTable( const uf::property::Table& table, void* object, const sol::table& from ) {
	for ( const auto& property : table.properties ) {
		sol::object value = from;
		for ( const auto& key : property.path ) {
			if ( value.get_type() != sol::type::table ) { value = sol::object(); break; }
			value = value.as<sol::table>().raw_get<sol::object>( key );
		}
		const auto type = value.get_type();
		if ( type == sol::type::lua_nil || type == sol::type::none ) continue;
		// scalars convert as values; only tables become a list or object property's JSON
		property.codec->read( property.in( object ), ext::lua::toJson( value ) );
	}
}

#endif
