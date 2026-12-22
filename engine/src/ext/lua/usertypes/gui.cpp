#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/engine/gui/panel.h>
#include <limen/ext/lua/component.h>

// a panel to a script: `ent:panel("quit")`, then get / set its properties (a definition's), on( event, function ), find, add, remove, animate
namespace binds {
	using Handle = limen::gui::PanelHandle;
	limen::gui::Panel* of( const Handle& h ) { return limen::gui::find( h.id ); }
	sol::object wrap( limen::gui::Panel* panel ) {
		if ( !panel ) return sol::make_object( ext::lua::state, sol::lua_nil );
		return sol::make_object( ext::lua::state, Handle{ panel->id } );
	}
	sol::object toLua( const ext::json::Value& v ) {
		if ( v.is_boolean() ) return sol::make_object( ext::lua::state, v.get<bool>() );
		if ( v.is_number() ) return sol::make_object( ext::lua::state, v.get<double>() );
		if ( v.is_string() ) return sol::make_object( ext::lua::state, v.as<limen::stl::string>() );
		if ( v.is_array() || v.is_object() ) { auto table = ext::lua::decode( v ); if ( table ) return sol::make_object( ext::lua::state, table.value() ); }
		return sol::make_object( ext::lua::state, sol::lua_nil );
	}
	ext::json::Value fromLua( const sol::object& o ) {
		ext::json::Value v;
		switch ( o.get_type() ) {
			case sol::type::boolean: v = o.as<bool>(); break;
			case sol::type::number: v = o.as<double>(); break;
			case sol::type::string: v = o.as<limen::stl::string>(); break;
			case sol::type::table: { auto encoded = ext::lua::encode( o.as<sol::table>() ); if ( encoded ) v = encoded.value(); } break;
			default: break;
		}
		return v;
	}

	bool valid( const Handle& h ) { return of( h ) != NULL; }
	limen::stl::string name( const Handle& h ) { auto* p = of( h ); return p ? p->name : ""; }
	limen::stl::string kind( const Handle& h ) { auto* p = of( h ); return p ? p->kind : ""; }
	sol::object get( const Handle& h, const limen::stl::string& key ) { auto* p = of( h ); return p ? toLua( p->get( key ) ) : sol::make_object( ext::lua::state, sol::lua_nil ); }
	bool set( const Handle& h, const limen::stl::string& key, sol::object value ) { auto* p = of( h ); return p && p->set( key, fromLua( value ) ); }
	sol::object find( const Handle& h, const limen::stl::string& name ) { auto* p = of( h ); return wrap( p ? p->find( name ) : NULL ); }
	sol::object parent( const Handle& h ) { auto* p = of( h ); return wrap( p ? p->parent : NULL ); }
	sol::table children( const Handle& h ) {
		sol::table table = ext::lua::createTable();
		if ( auto* p = of( h ) ) for ( auto* c : p->children ) table.add( Handle{ c->id } );
		return table;
	}
	// a child from a definition (a table as the JSON's)
	sol::object add( const Handle& h, sol::table definition ) {
		auto* p = of( h );
		if ( !p ) return sol::make_object( ext::lua::state, sol::lua_nil );
		return wrap( p->add( limen::gui::make( fromLua( definition ) ) ) );
	}
	void remove( const Handle& h ) { auto* p = of( h ); if ( p && p->parent ) p->parent->remove( p ); }
	void on( const Handle& h, const limen::stl::string& type, LUA_FUN fun ) {
		auto* p = of( h );
		if ( !p ) return;
		p->on( type, [fun]( limen::gui::Panel& panel, const limen::gui::Event& event ) {
			sol::table e = ext::lua::createTable();
			e["type"] = event.type; e["x"] = event.mouse.x; e["y"] = event.mouse.y; e["wheel"] = event.wheel; e["dx"] = event.delta.x; e["dy"] = event.delta.y;
			if ( !event.value.is_null() ) e["value"] = toLua( event.value );
			auto result = fun( Handle{ panel.id }, e );
		#if LIMEN_LUA_PCALLS
			if ( !result.valid() ) { sol::error err = result; LIMEN_MSG_ERROR( "gui: {} handler: {}", event.type, err.what() ); }
		#endif
		});
	}
	void animate( const Handle& h, sol::table to, sol::optional<float> seconds, sol::optional<limen::stl::string> ease, sol::optional<LUA_FUN> done ) {
		auto* p = of( h );
		if ( !p ) return;
		std::function<void()> finished;
		if ( done ) { LUA_FUN fun = done.value(); finished = [fun]{ auto result = fun();
		#if LIMEN_LUA_PCALLS
			if ( !result.valid() ) { sol::error err = result; LIMEN_MSG_ERROR( "gui: animation's end: {}", err.what() ); }
		#endif
		}; }
		limen::gui::animate( *p, fromLua( to ), seconds.value_or( 0.25f ), ease.value_or( "smooth" ), finished );
	}
	limen::stl::string toString( const Handle& h ) { auto* p = of( h ); return p ? FMT_FORMAT( "{} {} ({})", p->kind, p->name, p->id ) : limen::stl::string( "a panel that is gone" ); }
}

LIMEN_LUA_REGISTER_COMPONENT(limen::gui::PanelHandle)
LIMEN_LUA_NATIVE_DEFINE( limen::gui, PanelHandle )

// bound by the Lua C API (native.h), as Sol had it: no constructor but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static limen::StaticInitialization nativePanel( []{
		ext::lua::onInitialization( []{
			Class<limen::gui::PanelHandle>( ext::lua::state.lua_state(), "PanelHandle" )
				.method<&binds::valid>( "valid" )
				.method<&binds::name>( "name" )
				.method<&binds::kind>( "kind" )
				.method<&binds::get>( "get" )
				.method<&binds::set>( "set" )
				.method<&binds::find>( "find" )
				.method<&binds::parent>( "parent" )
				.method<&binds::children>( "children" )
				.method<&binds::add>( "add" )
				.method<&binds::remove>( "remove" )
				.method<&binds::on>( "on" )
				.method<&binds::animate>( "animate" )
				.method<&make<limen::gui::PanelHandle>>( "new" )
				.meta( "__tostring", &bind<&binds::toString> )
				.global( "PanelHandle" )
				.done();
		} );
	} );
}
#endif
