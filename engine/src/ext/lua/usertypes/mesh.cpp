#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/algorithms.h>

namespace binds {
	void updateDescriptor( limen::Mesh& self ) {
		self.updateDescriptor();
	}

	std::tuple<uint32_t, uint32_t> unpackID( limen::Mesh& self, size_t packedID ) {
		return pod::BVH::unpackID( packedID );
	}
	std::tuple<const limen::Mesh::View*, size_t> fetchView( limen::Mesh& self, size_t triID ) {
		const auto* view = limen::mesh::fetchView( self, triID );
		return std::make_tuple( view, triID );
	}
	// (a view or attribute the mesh does not have: said, and an empty draw, index 0)
	const pod::DrawCommand& fetchDrawCommand( limen::Mesh& mesh, size_t viewID ) {
		static const pod::DrawCommand none{};
		if ( viewID >= mesh.buffer_views.size() ) { LIMEN_MSG_ERROR( "Lua: mesh:fetchDrawCommand( {} ) of a mesh of {} views", viewID, mesh.buffer_views.size() ); return none; }
		return limen::mesh::fetchDrawCommand( mesh, mesh.buffer_views[viewID] );
	}

	size_t fetchIndex( const limen::Mesh::View& view, const limen::stl::string& name, size_t index ) {
		if ( !view.has( name ) ) { LIMEN_MSG_ERROR( "Lua: view:fetchIndex( {} ) of a view with no {}", name, name ); return 0; }
		const auto& indices = view[name];
		if ( index >= view.index.count ) { LIMEN_MSG_ERROR( "Lua: view:fetchIndex( {}, {} ) of a view of {} indices", name, index, view.index.count ); return 0; }
		return limen::mesh::fetchIndex( view, indices, index );
	}
}

#include <limen/ext/lua/component.h>
LIMEN_LUA_REGISTER_COMPONENT(limen::Mesh::View)
LIMEN_LUA_REGISTER_COMPONENT(limen::Mesh)

// bound by the Lua C API (native.h), as Sol had them: no constructors but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static limen::init::Registration nativeMesh( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<limen::Mesh::View>( L, "View" )
				.field<&limen::Mesh::View::indirectIndex>( "indirectIndex" )
				.method<&make<limen::Mesh::View>>( "new" )
				.global( "View" )
				.done();
			Class<limen::Mesh>( L, "Mesh" )
				.method<&binds::updateDescriptor>( "updateDescriptor" )
				.method<&binds::fetchView>( "fetchView" )
				.method<&binds::fetchDrawCommand>( "fetchDrawCommand" )
				.method<&binds::fetchIndex>( "fetchIndex" )
				.method<&binds::unpackID>( "unpackID" )
				.method<&make<limen::Mesh>>( "new" )
				.global( "Mesh" )
				.done();
		} );
	} );
}
#endif
