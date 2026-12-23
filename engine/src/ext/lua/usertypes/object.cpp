#include <limen/ext/lua/lua.h>
#include <limen/ext/lua/component.h>
#include <limen/ext/lua/properties.h>
#include <limen/ext/lua/io.h>
#include <limen/ext/lua/hook.h>
#if LIMEN_USE_LUA
#include <limen/utils/math/transform.h>
#include <limen/engine/object/behaviors/lua.h>
#include <limen/engine/gui/panel.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/property/property.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/description/description.h>
#include <limen/utils/io/fmt.h>

limen::stl::unordered_map<limen::stl::string, ext::lua::GetComponent> ext::lua::componentGetters;
limen::stl::unordered_map<limen::stl::string, ext::lua::HasComponent> ext::lua::componentCheckers;

namespace binds {
	// whether it has the named component, without creating one as getComponent would: a body created on an entity without one is a real body
	bool hasComponent( limen::Object& self, const limen::stl::string& name ) {
		const auto it = ext::lua::componentCheckers.find( name );
		return it != ext::lua::componentCheckers.end() && it->second( self );
	}
	// a limen::property by name as get returns it, named values by name, lists and objects as tables; nil when absent
	sol::object property( limen::Object& self, const limen::stl::string& name ) { return ext::lua::fromJson( limen::property::get( self, name ) ); }
	// "" or why it failed; its behavior's `changed` applies it; nil sets the default
	limen::stl::string setProperty( limen::Object& self, const limen::stl::string& name, sol::object value ) {
		const auto type = value.get_type();
		if ( type != sol::type::lua_nil && type != sol::type::boolean && type != sol::type::number && type != sol::type::string && type != sol::type::table ) return FMT_FORMAT( "a {} is not a value of {}", sol::type_name( ext::lua::state.lua_state(), type ), name );
		return limen::property::set( self, name, ext::lua::toJson( value ) );
	}
	// the name's hash, a number (a hashed_string would be a usertype whose __tostring sol2 makes through an ostringstream)
	size_t formatHookName(limen::Object& self, const limen::stl::string n ){
		return self.formatHookName(n);
	}

	void wake( limen::Object& self ) {
		self.wake();
	}
	// releases a joint entity holding its bone where a script put it, back to the animation; false: it held none
	bool letGo( limen::Object& self ) { return limen::animator::letGo( self ); }
	bool holding( limen::Object& self ) { return limen::animator::holding( self ); }
	// on an instance root: blends a graph `ik` chain, like "rfoot" or "lhand", toward a world target by `weight` from the animation pose
	bool ikTarget( limen::Object& self, const limen::stl::string& chain, const pod::Vector3f& target, float weight ) {
		return limen::animator::ikTarget( self, chain, target, weight );
	}
	bool ikRotation( limen::Object& self, const limen::stl::string& chain, const pod::Quaternion<>& rotation, float weight ) {
		return limen::animator::ikRotation( self, chain, rotation, weight );
	}
	bool ikRelease( limen::Object& self, const limen::stl::string& chain ) {
		return limen::animator::ikRelease( self, chain );
	}
	// pins a ragdoll chain's end to a point with a physics spring, to drag it by a hand
	bool ragdollPin( limen::Object& self, const limen::stl::string& chain, const pod::Vector3f& target, float frequency, float damping ) {
		return limen::animator::ragdollPin( self, chain, target, frequency, damping );
	}
	bool ragdollRelease( limen::Object& self, const limen::stl::string& chain ) {
		return limen::animator::ragdollRelease( self, chain );
	}
	bool bind(limen::Object& self, const limen::stl::string& type, LUA_FUN fun, sol::optional<sol::table> options = sol::nullopt ) {
		if ( !self.hasBehavior({.type = TYPE(limen::LuaBehavior::State)}) ) limen::instantiator::attach( "LuaBehavior", self );
		pod::Behavior* behaviorPointer = NULL;
		auto& behaviors = self.getBehaviors();
		for ( auto& b : behaviors ) {
		//	if ( b.type != limen::LuaBehavior::type ) continue;
			if ( b.type != TYPE(limen::LuaBehavior::State) ) continue;
			behaviorPointer = &b;
			break;
		}
		if ( !behaviorPointer ) return false;
		pod::Behavior& behavior = *behaviorPointer;

		auto& metadata = self.getComponent<limen::LuaBehavior::State>();
		limen::stl::vector<LUA_FUN>* functionPointer = NULL;
		if ( type == "initialize" ) functionPointer = &metadata.initialize;
		else if ( type == "tick" ) { functionPointer = &metadata.tick; behavior.traits.ticks = true; behavior.traits.thread = ""; }
		else if ( type == "render" ) { functionPointer = &metadata.render; behavior.traits.renders = true; }
		else if ( type == "destroy" ) functionPointer = &metadata.destroy;
		else if ( type == "pack" ) {
			auto& pack = metadata.packs.emplace_back();
			pack.pack = fun;
			if ( options && options.value().get<sol::optional<LUA_FUN>>( "unpack" ) ) pack.unpack = options.value().get<LUA_FUN>( "unpack" );
			return true;
		}
		if ( !functionPointer ) return false;
		functionPointer->emplace_back( fun );
		if ( type == "tick" ) {
			auto& tickOptions = metadata.tickOptions.emplace_back();
			if ( options ) {
				tickOptions.sleeps = options.value().get_or( "sleeps", false );
			}
		}

		self.generateGraph();
		return true;
	}

	// lookups: nil when nothing is found
	limen::Object* findByUid( limen::Object& self, size_t index ) { auto* found = self.findByUid( index ); return found ? &found->as<limen::Object>() : NULL; }
	limen::Object* findByName( limen::Object& self, const limen::stl::string& index ) { auto* found = self.findByName( index ); return found ? &found->as<limen::Object>() : NULL; }
	limen::Object* globalFindByUid( limen::Object& self, size_t index ) { auto* found = self.globalFindByUid( index ); return found ? &found->as<limen::Object>() : NULL; }
	limen::Object* globalFindByName( limen::Object& self, const limen::stl::string& index ) { auto* found = self.globalFindByName( index ); return found ? &found->as<limen::Object>() : NULL; }
	limen::Object& createChild( limen::Object& self, sol::optional<bool> init ) {
		return self.createChild( init.value_or( true ) );
	}
	limen::Object& addChild( limen::Object& self, limen::Object& child ) {
		self.addChild( child );
		return self;
	}
	limen::Object& removeChild( limen::Object& self, limen::Object& child ){
		self.removeChild( child );
		return self;
	}
	// from its file, or a table as an entity's JSON; nil if it could not be made. A spawn: a save carries it and a load makes it again
	// (limen::description::spawn), unless its script's first run made it
	limen::Object* loadChild( limen::Object& self, sol::object from, sol::optional<bool> init ) {
		limen::Entity* pointer = NULL;
		if ( from.get_type() == sol::type::table ) {
			auto encoded = ext::lua::encode( from.as<sol::table>() );
			if ( encoded ) pointer = self.loadChildPointer( limen::Serializer( encoded.value() ), false );
		} else pointer = self.loadChildPointer( from.is<limen::stl::string>() ? from.as<limen::stl::string>() : limen::stl::string(), false );
		if ( !pointer ) return NULL;
		const auto* origin = limen::description::originOf( *pointer );
		if ( !origin || !origin->description ) return &pointer->as<limen::Object>(); // left out: not made
		limen::description::spawn( *pointer );
		if ( init.value_or( true ) ) pointer->initialize();
		return &pointer->as<limen::Object>();
	}
	sol::table getChildren( limen::Object& self ){
		sol::table table = ext::lua::createTable();
		for ( auto* child : self.getChildren() ) {
			table.add(&child->as<limen::Object>());
		}
		return table;
	}
	limen::Object* getParent( limen::Object& self ) { return self.hasParent() ? &self.getParent().as<limen::Object>() : NULL; } // nil at the root
	// hooks of any payload: what the name's hooks take made from a table, see ext/lua/hook.h
	void addHook( limen::Object& self, const limen::stl::string& name, LUA_FUN fun ) {
		self.addHook( name, ext::lua::handler( fun ), pod::Hook::Type{ .any = true } );
	}
	void callHook( limen::Object& self, const limen::stl::string& name, sol::object table ) {
		const auto hashed = self.formatHookName( name );
		pod::Hook::userdata_t payload;
		if ( ext::lua::payload( hashed, table, payload ) ) self.callHook( (size_t) hashed, payload );
	}
	// queued by its name's text, which a load formats for the entity as it is then
	void lazyCallHook( limen::Object& self, const limen::stl::string& name, sol::object table ) {
		const auto hashed = self.formatHookName( name );
		pod::Hook::userdata_t payload;
		if ( ext::lua::payload( hashed, table, payload ) ) self.lazyCallHook( name, payload );
	}
	// hides or shows its graph node's draws, limen::graph::setHidden; false: not a graph node, or no instance yet
	bool setHidden( limen::Object& self, bool hidden ) {
		limen::Object* root = NULL;
		auto* node = limen::graph::nodeOf( self, &root );
		if ( !node || !root || !limen::graph::objectOf( &self ) ) return false;
		limen::graph::setHidden( *root, *node, hidden );
		return true;
	}
	void queueHook( limen::Object& self, const limen::stl::string& name, sol::object table, sol::optional<float> delay ) {
		const auto hashed = self.formatHookName( name );
		pod::Hook::userdata_t payload;
		if ( ext::lua::payload( hashed, table, payload ) ) self.queueHook( name, payload, delay.value_or( 0.0f ) );
	}
	limen::stl::string toString( limen::Object& self ) {
		return limen::string::toString( self );
	}

	// its Gui's named panel, or the Gui's root panel
	sol::object panel( limen::Object& self, sol::optional<limen::stl::string> name ) {
		limen::gui::Panel* found = NULL;
		if ( self.hasComponent<limen::gui::Root>() ) if ( auto* top = self.getComponent<limen::gui::Root>().panel ) found = name ? top->find( name.value() ) : top;
		if ( !found ) return sol::make_object( ext::lua::state, sol::lua_nil );
		return sol::make_object( ext::lua::state, limen::gui::PanelHandle{ found->id } );
	}
	size_t uid( const limen::Object& o ) { return o.uid(); }
	limen::stl::string name( const limen::Object& o ) { return o.name(); }
	// its file's folder: the root its relative names resolve from, see resolveURI
	limen::stl::string root( limen::Object& self ) { return self.hasComponent<limen::ObjectBehavior::State>() ? self.getComponent<limen::ObjectBehavior::State>().system.root : limen::stl::string(); }
	// plays one wave of a SoundRef through its emitter: a file, `script:` a Source sound script, `schema:` or `tags:`, see limen::sound;
	// options: loop, spatial, unique, volume replacing the resolved one, pitch multiplying it, radius; returns the file, "" none
	limen::stl::string playSound( limen::Object& self, const limen::stl::string& ref, sol::optional<sol::table> options ) {
		limen::sound::Resolved resolved;
		if ( !limen::sound::resolve( ref, &self, resolved ) ) return "";
		limen::sound::Play how;
		if ( options ) {
			const auto& table = options.value();
			how.loop = table.get_or( "loop", how.loop );
			how.spatial = table.get_or( "spatial", how.spatial );
			how.unique = table.get_or( "unique", how.unique );
			how.pitch = table.get_or( "pitch", how.pitch );
			how.radius = table.get_or( "radius", how.radius );
			if ( const auto volume = table.get<sol::optional<float>>( "volume" ) ) resolved.volume = { volume.value(), volume.value() };
		}
		return limen::sound::play( self, resolved, how );
	}
	// stops a file's playback
	void stopSound( limen::Object& self, const limen::stl::string& filename ) { limen::sound::stop( self, filename ); }
}


LIMEN_LUA_REGISTER_COMPONENT(limen::Object)
LIMEN_LUA_NATIVE_REFERENCES_DEFINE( limen, Entity ) // limen::Object

// bound through the Lua C API, native.h, matching the Sol bindings
namespace {
	using namespace ext::lua::native;
	// getComponent( name ): the getter cached in upvalue 1 keyed by Lua's interned string, filled from componentGetters on first use;
	// no string, hash or registry reference per call: Sol's way cost ~55 us a call on the Dreamcast
	int getComponent( lua_State* L ) {
		limen::Object& self = check<limen::Object>( L, 1 );
		size_t length = 0; const char* name = luaL_checklstring( L, 2, &length );
		lua_pushvalue( L, 2 );
		lua_rawget( L, lua_upvalueindex( 1 ) );
		if ( lua_type( L, -1 ) == LUA_TLIGHTUSERDATA ) {
			auto* get = static_cast<ext::lua::GetComponent*>( lua_touserdata( L, -1 ) );
			lua_pop( L, 1 );
			(*get)( L, self );
			return 1;
		}
		lua_pop( L, 1 );
		const limen::stl::string type( name, length );
		auto it = ext::lua::componentGetters.find( type );
		if ( it == ext::lua::componentGetters.end() ) {
			LIMEN_MSG_ERROR("Invalid component of {} requested for {}", type, limen::string::toString(self));
			lua_pushnil( L );
			return 1;
		}
		lua_pushvalue( L, 2 ); lua_pushlightuserdata( L, &it->second ); lua_rawset( L, lua_upvalueindex( 1 ) ); // map nodes never move
		it->second( L, self );
		return 1;
	}
	// Object( file or table, init ): made as any entity is, a child of the scene, which owns it; a reference to it, nil if it could not be made
	int construct( lua_State* L ) {
		if ( lua_isnone( L, 2 ) ) return luaL_error( L, "Object( file or table, init ) takes at least one argument" );
		const auto arg = sol::stack::get<sol::object>( L, 2 );
		const auto init = sol::stack::get<sol::optional<bool>>( L, 3 );
		return put<limen::Object*>( L, binds::loadChild( limen::scene::current(), arg, init ) );
	}
	static limen::init::Registration nativeObject( []{
		ext::lua::onInitialization( []{
			Class<limen::Object>( ext::lua::state.lua_state(), "Object" )
				.method<&binds::uid>( "uid" )
				.method<&binds::name>( "name" )
				.method<&binds::root>( "root" )
				.method<&binds::playSound>( "playSound" )
				.method<&binds::stopSound>( "stopSound" )
				.method<&binds::formatHookName>( "formatHookName" )
				.closure( "getComponent", &getComponent, ( lua_newtable( ext::lua::state.lua_state() ), 1 ) ) // one upvalue: the getter cache
				.method<&binds::hasComponent>( "hasComponent" )
				.method<&binds::property>( "property" )
				.method<&binds::setProperty>( "setProperty" )
				.closure( "properties", &ext::lua::properties )
				.closure( "inputs", &ext::lua::io::inputs )
				.closure( "outputs", &ext::lua::io::outputs )
				.closure( "fire", &ext::lua::io::fire )
				.closure( "broadcast", &ext::lua::io::broadcast )
				.closure( "input", &ext::lua::io::input )
				.closure( "links", &ext::lua::io::links )
				.closure( "incoming", &ext::lua::io::incoming )
				.closure( "link", &ext::lua::io::link )
				.closure( "unlink", &ext::lua::io::unlink )
				.closure( "id", &ext::lua::io::id )
				.method<&binds::panel>( "panel" )
				.method<&binds::bind>( "bind" )
				.method<&binds::wake>( "wake" )
				.method<&binds::letGo>( "letGo" )
				.method<&binds::holding>( "holding" )
				.method<&binds::ikTarget>( "ikTarget" )
				.method<&binds::ikRotation>( "ikRotation" )
				.method<&binds::ikRelease>( "ikRelease" )
				.method<&binds::ragdollPin>( "ragdollPin" )
				.method<&binds::ragdollRelease>( "ragdollRelease" )
				.method<&binds::findByUid>( "findByUid" )
				.method<&binds::findByName>( "findByName" )
				.method<&binds::globalFindByUid>( "globalFindByUid" )
				.method<&binds::globalFindByName>( "globalFindByName" )
				.method<&binds::createChild>( "createChild" )
				.method<&binds::addChild>( "addChild" )
				.method<&binds::removeChild>( "removeChild" )
				.method<&binds::loadChild>( "loadChild" )
				.method<&binds::getChildren>( "getChildren" )
				.method<&binds::getParent>( "getParent" )
				.method<&binds::addHook>( "addHook" )
				.method<&binds::callHook>( "callHook" )
				.method<&binds::lazyCallHook>( "lazyCallHook" )
				.method<&binds::queueHook>( "queueHook" )
				.method<&binds::setHidden>( "setHidden" )
				.meta( "__tostring", &bind<&binds::toString> )
				.global( "Object", &construct )
				.done();
		} );
	} );
}

#endif
