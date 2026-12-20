#pragma once

#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/engine/property/property.h>
#include <uf/engine/entity/entity.h>

// a hook's payload a script gives as a table, read into its struct (one with a property table: uf::property) a field at a time through its properties'
// codecs, no JSON document in between: ent:callHook and ent:queueHook of a hook registered here give its handlers the struct
//
//	static uf::StaticInitialization typed( []{ ext::lua::payload<ext::AudioEmitterBehavior::Emit>( "sound:Emit" ); } );
//	ent:callHook( "sound:Emit.%UID%", { filename = "...", volume = "sfx", spatial = true } ) -- its handler is given an Emit
namespace ext {
	namespace lua {
		struct Payload {
			void (*call)( uf::Entity&, const uf::stl::string& name, const sol::table& ) = nullptr;
			void (*queue)( uf::Entity&, const uf::stl::string& name, const sol::table&, float delay ) = nullptr;
		};
		// by the hook's name before its '.' ("sound:Emit" of "sound:Emit.%UID%")
		void UF_API payload( const uf::stl::string& hook, const Payload& );
		const Payload* UF_API payloadOf( const uf::stl::string& name );
		// a table's fields into a struct's properties, as their codecs read them (what it does not say is left as it is)
		void UF_API fromTable( const uf::property::Table&, void* object, const sol::table& );
		template<uf::property::Described T> void payload( const uf::stl::string& hook ) {
			payload( hook, Payload{
				[]( uf::Entity& entity, const uf::stl::string& name, const sol::table& table ) { T value{}; fromTable( T::properties(), &value, table ); entity.callHook( name, value ); },
				[]( uf::Entity& entity, const uf::stl::string& name, const sol::table& table, float delay ) { T value{}; fromTable( T::properties(), &value, table ); entity.queueHook( name, value, delay ); },
			} );
		}
	}
}

#endif
