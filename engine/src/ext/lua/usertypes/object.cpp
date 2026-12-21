#include <uf/ext/lua/lua.h>
#include <uf/ext/lua/component.h>
#include <uf/ext/lua/properties.h>
#include <uf/ext/lua/io.h>
#include <uf/ext/lua/payload.h>
#if UF_USE_LUA
#include <uf/utils/math/transform.h>
#include <uf/engine/object/behaviors/lua.h>
#include <uf/engine/gui/panel.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/property/property.h>
#include <uf/engine/sound/sound.h>
#include <uf/engine/object/behavior.h>
#include <uf/utils/io/fmt.h>

uf::stl::unordered_map<uf::stl::string, ext::lua::GetComponent> ext::lua::componentGetters;
uf::stl::unordered_map<uf::stl::string, ext::lua::HasComponent> ext::lua::componentCheckers;

namespace binds {
	// whether it has the named component, without creating one as getComponent would: a body created on an entity without one is a real body
	bool hasComponent( uf::Object& self, const uf::stl::string& name ) {
		const auto it = ext::lua::componentCheckers.find( name );
		return it != ext::lua::componentCheckers.end() && it->second( self );
	}
	// a uf::property by name as get returns it, named values by name, lists and objects as tables; nil when absent
	sol::object property( uf::Object& self, const uf::stl::string& name ) { return ext::lua::fromJson( uf::property::get( self, name ) ); }
	// "" or why it failed; its behavior's `changed` applies it; nil sets the default
	uf::stl::string setProperty( uf::Object& self, const uf::stl::string& name, sol::object value ) {
		const auto type = value.get_type();
		if ( type != sol::type::lua_nil && type != sol::type::boolean && type != sol::type::number && type != sol::type::string && type != sol::type::table ) return FMT_FORMAT( "a {} is not a value of {}", sol::type_name( ext::lua::state.lua_state(), type ), name );
		return uf::property::set( self, name, ext::lua::toJson( value ) );
	}
	uf::hashed_string formatHookName(uf::Object& self, const uf::stl::string n ){
		return self.formatHookName(n);
	}

	void wake( uf::Object& self ) {
		self.wake();
	}
	// releases a joint entity holding its bone where a script put it, back to the animation; false: it held none
	bool letGo( uf::Object& self ) { return uf::animator::letGo( self ); }
	bool holding( uf::Object& self ) { return uf::animator::holding( self ); }
	// on an instance root: a node's entity by its name, a bone's made and kept for what a script puts on it (a socket); uid 0: none
	uf::Object& joint( uf::Object& self, const uf::stl::string& name ) {
		const auto& model = uf::graph::modelOf( self );
		const auto* node = uf::graph::find( model, name );
		if ( auto* entity = node ? uf::animator::attach( self, (int32_t) ( node - model.nodes.data() ), uf::animator::SCRIPT ) : NULL ) return *entity;
		static uf::Object null;
		return null;
	}
	// on an instance root: blends a graph `ik` chain, like "rfoot" or "lhand", toward a world target by `weight` from the animation pose
	bool ikTarget( uf::Object& self, const uf::stl::string& chain, const pod::Vector3f& target, float weight ) {
		return uf::animator::ikTarget( self, chain, target, weight );
	}
	bool ikRotation( uf::Object& self, const uf::stl::string& chain, const pod::Quaternion<>& rotation, float weight ) {
		return uf::animator::ikRotation( self, chain, rotation, weight );
	}
	bool ikRelease( uf::Object& self, const uf::stl::string& chain ) {
		return uf::animator::ikRelease( self, chain );
	}
	// pins a ragdoll chain's end to a point with a physics spring, to drag it by a hand
	bool ragdollPin( uf::Object& self, const uf::stl::string& chain, const pod::Vector3f& target, float frequency, float damping ) {
		return uf::animator::ragdollPin( self, chain, target, frequency, damping );
	}
	bool ragdollRelease( uf::Object& self, const uf::stl::string& chain ) {
		return uf::animator::ragdollRelease( self, chain );
	}
	bool bind(uf::Object& self, const uf::stl::string& type, LUA_FUN fun, sol::optional<sol::table> options = sol::nullopt ) {
		if ( !self.hasBehavior({.type = TYPE(uf::LuaBehavior::Metadata)}) ) uf::instantiator::bind( "LuaBehavior", self );
		pod::Behavior* behaviorPointer = NULL;
		auto& behaviors = self.getBehaviors();
		for ( auto& b : behaviors ) {
		//	if ( b.type != uf::LuaBehavior::type ) continue;
			if ( b.type != TYPE(uf::LuaBehavior::Metadata) ) continue;
			behaviorPointer = &b;
			break;
		}
		if ( !behaviorPointer ) return false;
		pod::Behavior& behavior = *behaviorPointer;

		auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
		uf::stl::vector<LUA_FUN>* functionPointer = NULL;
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

	uf::Object& findByUid( uf::Object& self, size_t index ) {
		auto* pointer = self.findByUid( index );
		if ( pointer ) return pointer->as<uf::Object>();
		static uf::Object null;
		return null;
	}
	uf::Object& findByName( uf::Object& self, const uf::stl::string& index ){
		auto* pointer = self.findByName( index );
		if ( pointer ) return pointer->as<uf::Object>();
		static uf::Object null;
		return null;
	}
	uf::Object& globalFindByUid( uf::Object& self, size_t index ) {
		auto* pointer = self.globalFindByUid( index );
		if ( pointer ) return pointer->as<uf::Object>();
		static uf::Object null;
		return null;
	}
	uf::Object& globalFindByName( uf::Object& self, const uf::stl::string& index ){
		auto* pointer = self.globalFindByName( index );
		if ( pointer ) return pointer->as<uf::Object>();
		static uf::Object null;
		return null;
	}
	uf::Object& createChild( uf::Object& self, sol::optional<bool> init ) {
		return self.createChild( init.value_or( true ) );
	}
	uf::Object& addChild( uf::Object& self, uf::Object& child ) {
		self.addChild( child );
		return self;
	}
	uf::Object& removeChild( uf::Object& self, uf::Object& child ){
		self.removeChild( child );
		return self;
	}
	// from its file, or a table as an entity's JSON
	uf::Object& loadChild( uf::Object& self, sol::object from, sol::optional<bool> init ) {
		uf::Entity* pointer = NULL;
		if ( from.get_type() == sol::type::table ) {
			auto encoded = ext::lua::encode( from.as<sol::table>() );
			if ( encoded ) pointer = self.loadChildPointer( uf::Serializer( encoded.value() ), init.value_or(true) );
		} else pointer = self.loadChildPointer( from.is<uf::stl::string>() ? from.as<uf::stl::string>() : uf::stl::string(), init.value_or(true) );
		if ( pointer ) return pointer->as<uf::Object>();
		static uf::Object null;
		return null;
	}
	sol::table getChildren( uf::Object& self ){
		sol::table table = ext::lua::createTable();
		for ( auto* child : self.getChildren() ) {
			table.add(&child->as<uf::Object>());
		}
		return table;
	}
	uf::Object& getParent( uf::Object& self ){
		return self.getParent().as<uf::Object>();
	}
	void addHook( uf::Object& self, const uf::stl::string& name, LUA_FUN fun ) {
		self.addHook( name, [fun](ext::json::Value& json){
			// cringe
			if ( ext::json::isNull( json ) ) {
				auto result = fun();
			#if UF_LUA_PCALLS
				if ( !result.valid() ) {
					sol::error err = result;
					UF_MSG_ERROR("{}", err.what());
					return;
				}
			#endif
				return;
			}

			auto decoded = ext::lua::decode( json );
			if ( !decoded ) return;
			sol::table table = decoded.value();
			auto result = fun( table );
		#if UF_LUA_PCALLS
			if ( !result.valid() ) {
				sol::error err = result;
				UF_MSG_ERROR("{}", err.what());
				return;
			}
		#endif
		});
	}
	// a hook with a struct payload gets the struct, see ext/lua/payload.h
	void callHook( uf::Object& self, const uf::stl::string& name, sol::table table = ext::lua::createTable() ) {
		if ( const auto* typed = ext::lua::payloadOf( name ) ) { typed->call( self, name, table ); return; }
		ext::json::Value payload = ext::lua::toSerializer(table);
		self.callHook( name, payload );
	}
	void lazyCallHook( uf::Object& self, const uf::stl::string& name, sol::table table = ext::lua::createTable() ) {
		if ( const auto* typed = ext::lua::payloadOf( name ) ) { if ( uf::Object::deferLazyCalls ) typed->queue( self, name, table, 0.0f ); else typed->call( self, name, table ); return; }
		ext::json::Value payload = ext::lua::toSerializer(table);
		self.lazyCallHook( name, payload );
	}
	// hides or shows its graph node's draws, uf::graph::setHidden; false: not a graph node, or no instance yet
	bool setHidden( uf::Object& self, bool hidden ) {
		uf::Object* root = NULL;
		auto* node = uf::graph::nodeOf( self, &root );
		if ( !node || !root || !uf::graph::objectOf( &self ) ) return false;
		uf::graph::setHidden( *root, *node, hidden );
		return true;
	}
	void queueHook( uf::Object& self, const uf::stl::string& name, sol::table table, sol::optional<float> delay ) {
		if ( const auto* typed = ext::lua::payloadOf( name ) ) { typed->queue( self, name, table, delay.value_or( 0.0f ) ); return; }
		ext::json::Value payload = ext::lua::toSerializer(table);
		self.queueHook( name, payload, delay.value_or(0.0f) );
	}
	uf::stl::string toString( uf::Object& self ) {
		return uf::string::toString( self );
	}

	// its Gui's named panel, or the Gui's root panel
	sol::object panel( uf::Object& self, sol::optional<uf::stl::string> name ) {
		uf::gui::Panel* found = NULL;
		if ( self.hasComponent<uf::gui::Root>() ) if ( auto* top = self.getComponent<uf::gui::Root>().panel ) found = name ? top->find( name.value() ) : top;
		if ( !found ) return sol::make_object( ext::lua::state, sol::lua_nil );
		return sol::make_object( ext::lua::state, uf::gui::PanelHandle{ found->id } );
	}
	size_t getUid( const uf::Object& o ) { return o.getUid(); }
	uf::stl::string getName( const uf::Object& o ) { return o.getName(); }
	// its file's folder: the root its relative names resolve from, see resolveURI
	uf::stl::string root( uf::Object& self ) { return self.hasComponent<uf::ObjectBehavior::Metadata>() ? self.getComponent<uf::ObjectBehavior::Metadata>().system.root : uf::stl::string(); }
	// plays one wave of a SoundRef through its emitter: a file, `script:` a Source sound script, `schema:` or `tags:`, see uf::sound;
	// options: loop, spatial, unique, volume replacing the resolved one, pitch multiplying it, radius; returns the file, "" none
	uf::stl::string playSound( uf::Object& self, const uf::stl::string& ref, sol::optional<sol::table> options ) {
		uf::sound::Resolved resolved;
		if ( !uf::sound::resolve( ref, &self, resolved ) ) return "";
		uf::sound::Play how;
		if ( options ) {
			const auto& table = options.value();
			how.loop = table.get_or( "loop", how.loop );
			how.spatial = table.get_or( "spatial", how.spatial );
			how.unique = table.get_or( "unique", how.unique );
			how.pitch = table.get_or( "pitch", how.pitch );
			how.radius = table.get_or( "radius", how.radius );
			if ( const auto volume = table.get<sol::optional<float>>( "volume" ) ) resolved.volume = { volume.value(), volume.value() };
		}
		return uf::sound::play( self, resolved, how );
	}
	// stops a file's playback
	void stopSound( uf::Object& self, const uf::stl::string& filename ) { uf::sound::stop( self, filename ); }
}


UF_LUA_REGISTER_COMPONENT(uf::Object)
UF_LUA_NATIVE_REFERENCES_DEFINE( uf, Entity ) // uf::Object

// bound through the Lua C API, native.h, matching the Sol bindings
namespace {
	using namespace ext::lua::native;
	// getComponent( name ): the getter cached in upvalue 1 keyed by Lua's interned string, filled from componentGetters on first use;
	// no string, hash or registry reference per call: Sol's way cost ~55 us a call on the Dreamcast
	int getComponent( lua_State* L ) {
		uf::Object& self = check<uf::Object>( L, 1 );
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
		const uf::stl::string type( name, length );
		auto it = ext::lua::componentGetters.find( type );
		if ( it == ext::lua::componentGetters.end() ) {
			UF_MSG_ERROR("Invalid component of {} requested for {}", type, uf::string::toString(self));
			lua_pushnil( L );
			return 1;
		}
		lua_pushvalue( L, 2 ); lua_pushlightuserdata( L, &it->second ); lua_rawset( L, lua_upvalueindex( 1 ) ); // map nodes never move
		it->second( L, self );
		return 1;
	}
	// Object( file or table, init ): built in the userdata for Lua to collect, as Sol's initializer did; no argument is an error
	int construct( lua_State* L ) {
		if ( lua_isnone( L, 2 ) ) return luaL_error( L, "Object( file or table, init ) takes at least one argument" );
		uf::Object& self = *push<uf::Object>( L );
		sol::object arg = sol::stack::get<sol::object>( L, 2 );
		auto init = sol::stack::get<sol::optional<bool>>( L, 3 );
		if ( arg.is<uf::stl::string>() ) {
			self.load( arg.as<uf::stl::string>() );
		} else if ( arg.is<sol::table>() ) {
			auto encoded = ext::lua::encode( arg.as<sol::table>() );
			if ( encoded ) {
				uf::Serializer json = encoded.value();
				self.load( json );
			}
		}
		if ( init.value_or( true ) ) self.initialize();
		return 1;
	}
	static uf::StaticInitialization nativeObject( []{
		ext::lua::onInitialization( []{
			Class<uf::Object>( ext::lua::state.lua_state(), "Object" )
				.method<&binds::getUid>( "uid" )
				.method<&binds::getName>( "name" )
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
				.method<&binds::joint>( "joint" )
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
