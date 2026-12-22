#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/ext/lua/properties.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/icon.h>
#include <uf/engine/sound/sound.h>

// the `graph` table: what the current scene's registry has (its instances' methods are Object's: ikTarget, ragdollPin, ...)
namespace binds {
	uf::stl::string getMaterialName( size_t id ) {
		return uf::graph::getMaterialName( id );
	}
	pod::Material getMaterial( size_t id ) {
		return uf::graph::getMaterial( id );
	}
	// material of a mesh's triangle (a collision's feature), -1 for none
	int32_t materialOf( const uf::Mesh& mesh, size_t feature ) {
		return uf::graph::materialOf( uf::graph::ofCurrentScene<uf::graph::Resources>(), mesh, (uint32_t) feature );
	}
	// what a material is to walk on and hit, and a sound of it for an event (uf::sound::waveOf: `filename` "" when it has none)
	uf::stl::string surfaceOf( int32_t id ) {
		return uf::sound::surfaceOf( id );
	}
	// a plain table by its property table: filename, volume, pitch
	sol::table waveOf( int32_t id, const uf::stl::string& event ) {
		const auto wave = uf::sound::waveOf( id, event );
		lua_State* L = ext::lua::state.lua_state();
		ext::lua::pushDescribed( L, uf::sound::Wave::properties(), &wave );
		return sol::stack::pop<sol::table>( L );
	}
	// a model's cached icon, drawn on the async thread two at a time so ask again: its file, "" until then, and whether it failed
	std::tuple<uf::stl::string, bool> icon( const uf::stl::string& model, sol::optional<uint32_t> size ) {
		bool failed = false;
		auto file = uf::graph::icon( model, size.value_or( 128 ), &failed );
		return { file, failed };
	}
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(pod::Material)
UF_LUA_NATIVE_DEFINE( pod, Material )

// bound by the Lua C API (native.h), as Sol had them: no constructors but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeGraph( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<pod::Material>( L, "Material" )
				.field<&pod::Material::colorBase>( "colorBase" ).field<&pod::Material::colorEmissive>( "colorEmissive" )
				.field<&pod::Material::factorMetallic>( "factorMetallic" ).field<&pod::Material::factorRoughness>( "factorRoughness" )
				.field<&pod::Material::factorOcclusion>( "factorOcclusion" ).field<&pod::Material::factorAlphaCutoff>( "factorAlphaCutoff" )
				.field<&pod::Material::indexAlbedo>( "indexAlbedo" ).field<&pod::Material::indexNormal>( "indexNormal" )
				.field<&pod::Material::indexEmissive>( "indexEmissive" ).field<&pod::Material::indexOcclusion>( "indexOcclusion" )
				.field<&pod::Material::indexMetallicRoughness>( "indexMetallicRoughness" )
				.field<&pod::Material::modeCull>( "modeCull" ).field<&pod::Material::modeAlpha>( "modeAlpha" )
				.field<&pod::Material::factorTransmission>( "factorTransmission" ).field<&pod::Material::factorIor>( "factorIor" )
				.field<&pod::Material::factorThickness>( "factorThickness" ).field<&pod::Material::indexTransmission>( "indexTransmission" )
				.field<&pod::Material::factorAbsorption>( "factorAbsorption" )
				.method<&make<pod::Material>>( "new" )
				.global( "Material" )
				.done();
			auto graph = ext::lua::state["graph"].get_or_create<sol::table>();
			set<&binds::getMaterialName>( graph, "getMaterialName" );
			set<&binds::getMaterial>( graph, "getMaterial" );
			set<&binds::materialOf>( graph, "materialOf" );
			set<&binds::icon>( graph, "icon" );
			auto sound = ext::lua::state["sound"].get_or_create<sol::table>();
			set<&binds::surfaceOf>( sound, "surfaceOf" );
			set<&binds::waveOf>( sound, "waveOf" );
		} );
	} );
}
#endif
