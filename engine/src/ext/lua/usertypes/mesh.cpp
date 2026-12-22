#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>

namespace binds {
	void updateDescriptor( uf::Mesh& self ) {
		self.updateDescriptor();
	}

	std::tuple<uint32_t, uint32_t> unpackID( uf::Mesh& self, size_t packedID ) {
		return pod::BVH::unpackID( packedID );
	}
	std::tuple<const uf::Mesh::View*, size_t> fetchView( uf::Mesh& self, size_t triID ) {
		const auto* view = uf::mesh::fetchView( self, triID );
		return std::make_tuple( view, triID );
	}
	// to-do: fix
	const pod::DrawCommand& fetchDrawCommand( uf::Mesh& mesh, size_t viewID ) {
		return uf::mesh::fetchDrawCommand( mesh, mesh.buffer_views[viewID] );
	}

	size_t fetchIndex( const uf::Mesh::View& view, const uf::stl::string& name, size_t index ) {
		return uf::mesh::fetchIndex( view, name, index );
	}
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(uf::Mesh::View)
UF_LUA_REGISTER_COMPONENT(uf::Mesh)

// bound by the Lua C API (native.h), as Sol had them: no constructors but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeMesh( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<uf::Mesh::View>( L, "View" )
				.field<&uf::Mesh::View::indirectIndex>( "indirectIndex" )
				.method<&make<uf::Mesh::View>>( "new" )
				.global( "View" )
				.done();
			Class<uf::Mesh>( L, "Mesh" )
				.method<&binds::updateDescriptor>( "updateDescriptor" )
				.method<&binds::fetchView>( "fetchView" )
				.method<&binds::fetchDrawCommand>( "fetchDrawCommand" )
				.method<&binds::fetchIndex>( "fetchIndex" )
				.method<&binds::unpackID>( "unpackID" )
				.method<&make<uf::Mesh>>( "new" )
				.global( "Mesh" )
				.done();
		} );
	} );
}
#endif
