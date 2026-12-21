#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/engine/graph/graph.h>

namespace binds {
	uf::stl::string getMaterialName( pod::Graph& self, size_t id ) {
		return uf::graph::getMaterialName( self, id );
	}
	pod::Material getMaterial( pod::Graph& self, size_t id ) {
		return uf::graph::getMaterial( self, id );
	}
	// material of a mesh's triangle (a collision's feature), -1 for none
	int32_t getMaterialOf( pod::Graph& self, const uf::Mesh& mesh, size_t feature ) {
		return uf::graph::materialOf( uf::graph::ofGraph<uf::graph::Resources>( self ), mesh, (uint32_t) feature );
	}
	// what a material is to walk on and hit, and a sound of it for an event (uf::graph::soundOf: `filename` "" when it has none)
	uf::stl::string getSurface( pod::Graph& self, int32_t id ) {
		return uf::graph::surfaceOf( self, id );
	}
	uf::graph::Sound getSound( pod::Graph& self, int32_t id, const uf::stl::string& event ) {
		return uf::graph::soundOf( self, id, event );
	}
	// put a graph `ik` chain (a source "rfoot", "lhand") at a world place by `weight` from the animation pose
	bool ikTarget( pod::Graph& self, const uf::stl::string& chain, const pod::Vector3f& target, float weight ) {
		return uf::graph::ikTarget( self, chain, target, weight );
	}
	bool ikRotation( pod::Graph& self, const uf::stl::string& chain, const pod::Quaternion<>& rotation, float weight ) {
		return uf::graph::ikRotation( self, chain, rotation, weight );
	}
	bool ikRelease( pod::Graph& self, const uf::stl::string& chain ) {
		return uf::graph::ikRelease( self, chain );
	}
	// the end of a chain of a ragdoll held at a place by the physics (what drags the ragdoll by a hand)
	bool ragdollPin( pod::Graph& self, const uf::stl::string& chain, const pod::Vector3f& target, float frequency, float damping ) {
		return uf::graph::ragdollPin( self, chain, target, frequency, damping );
	}
	bool ragdollRelease( pod::Graph& self, const uf::stl::string& chain ) {
		return uf::graph::ragdollRelease( self, chain );
	}
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(pod::DrawCommand)
UF_LUA_REGISTER_COMPONENT(pod::Instance)
UF_LUA_REGISTER_COMPONENT(pod::Primitive)
UF_LUA_REGISTER_COMPONENT(pod::Material)
UF_LUA_REGISTER_COMPONENT(pod::Graph)
UF_LUA_NATIVE_DEFINE( pod, Graph )
UF_LUA_NATIVE_DEFINE( pod, Material )
UF_LUA_NATIVE_DEFINE( uf::graph, Sound )

// bound by the Lua C API (native.h), as Sol had them: no constructors but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeGraph( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<pod::DrawCommand>( L, "DrawCommand" )
				.field<&pod::DrawCommand::indices>( "indices" ).field<&pod::DrawCommand::instances>( "instances" )
				.field<&pod::DrawCommand::indexID>( "indexID" ).field<&pod::DrawCommand::vertexID>( "vertexID" )
				.field<&pod::DrawCommand::instanceID>( "instanceID" ).field<&pod::DrawCommand::total>( "total" )
				.method<&make<pod::DrawCommand>>( "new" )
				.global( "DrawCommand" )
				.done();
			Class<pod::Instance>( L, "Instance" )
				.field<&pod::Instance::materialID>( "materialID" ).field<&pod::Instance::primitiveID>( "primitiveID" ).field<&pod::Instance::objectID>( "objectID" )
				.method<&make<pod::Instance>>( "new" )
				.global( "Instance" )
				.done();
			Class<pod::Primitive>( L, "Primitive" )
				.field<&pod::Primitive::drawCommand>( "drawCommand" ).field<&pod::Primitive::instance>( "instance" )
				.method<&make<pod::Primitive>>( "new" )
				.global( "Primitive" )
				.done();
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
			Class<uf::graph::Sound>( L, "GraphSound" )
				.field<&uf::graph::Sound::filename>( "filename" ).field<&uf::graph::Sound::volume>( "volume" ).field<&uf::graph::Sound::pitch>( "pitch" )
				.done();
			Class<pod::Graph>( L, "Graph" )
				.method<&binds::getMaterialName>( "getMaterialName" )
				.method<&binds::getSurface>( "getSurface" )
				.method<&binds::getSound>( "getSound" )
				.method<&binds::getMaterial>( "getMaterial" )
				.method<&binds::getMaterialOf>( "getMaterialOf" )
				.method<&binds::ikTarget>( "ikTarget" )
				.method<&binds::ikRotation>( "ikRotation" )
				.method<&binds::ikRelease>( "ikRelease" )
				.method<&binds::ragdollPin>( "ragdollPin" )
				.method<&binds::ragdollRelease>( "ragdollRelease" )
				.method<&make<pod::Graph>>( "new" )
				.global( "Graph" )
				.done();
		} );
	} );
}
#endif
