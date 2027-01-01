#include <limen/engine/editor/editor.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/inventory/weapon.h>
#include <limen/engine/effect/effect.h>
#include <limen/utils/debug/profile.h>
#include <limen/ext/lua/lua.h>

#include <algorithm>

#if LIMEN_USE_LUA

bool ext::lua::enabled = true;
sol::state ext::lua::state;
limen::stl::string ext::lua::main;
limen::stl::unordered_map<limen::stl::string, limen::stl::string> ext::lua::modules;

#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/ext/json/json.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/graph/icon.h>
#include <limen/engine/object/behaviors/lua.h>
#include <limen/utils/string/io.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/window/window.h>
#include <limen/engine/gui/gui.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/io/vfs.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/game/game.h>
#include <limen/engine/save/save.h>
#include <limen/engine/addon/addon.h>
#include <limen/ext/lua/io.h>
#include <limen/ext/lua/hook.h>
#include <limen/ext/lua/properties.h>
#include <limen/utils/math/random.h>
#include <algorithm>
#include <cmath>

namespace {
	struct vfs_reader {
		limen::stl::vector<uint8_t> buffer;
		bool read_once;

		vfs_reader(const limen::stl::string& filename) : read_once(false) {
			limen::io::readAsBuffer(buffer, filename);
		}

		static const char* read(lua_State*, void* data, size_t* size) {
			vfs_reader* reader = static_cast<vfs_reader*>(data);

			if (!reader->read_once && !reader->buffer.empty()) {
				*size = reader->buffer.size();
				reader->read_once = true;
				return reinterpret_cast<const char*>(reader->buffer.data());
			}

			*size = 0;
			return nullptr;
		}
	};

	ext::json::Value encodeNode( sol::object obj ) {
		if ( obj.get_type() == sol::type::boolean ) return ext::json::Value(obj.as<bool>());
		if ( obj.get_type() == sol::type::number ) return ext::json::Value(obj.as<double>());
		if ( obj.get_type() == sol::type::string ) return ext::json::Value(obj.as<limen::stl::string>());

		if ( obj.get_type() == sol::type::table ) {
			sol::table t = obj.as<sol::table>();
			ext::json::Value json;

			bool isArray = true;
			size_t expectedIndex = 1;
			for (auto& kv : t) {
				if (kv.first.get_type() != sol::type::number || kv.first.as<size_t>() != expectedIndex++) {
					isArray = false;
					break;
				}
			}

			if ( isArray ) {
				for ( auto& kv : t ) json.emplace_back( encodeNode(kv.second) );
			} else {
				for ( auto& kv : t ) {
					if ( kv.first.get_type() == sol::type::string ) {
						json[kv.first.as<limen::stl::string>()] = encodeNode( kv.second );
					}
				}
			}
			return json;
		}
		return ext::json::Value();
	}

	sol::object decodeNode(const ext::json::Value& json) {
		if ( json.is_null() ) return sol::lua_nil;
		if ( json.is_boolean() ) return sol::make_object(ext::lua::state, json.as<bool>());
		if ( json.is_number() ) return sol::make_object(ext::lua::state, json.as<double>());
		if ( json.is_string() ) return sol::make_object(ext::lua::state, json.as<limen::stl::string>());

		if ( json.is_array() ) {
			sol::table t = ext::lua::state.create_table();
			for ( size_t i = 0; i < json.size(); ++i ) t[i + 1] = decodeNode(json[i]);
			return t;
		}

		if ( json.is_object() ) {
			sol::table t = ext::lua::state.create_table();
			for ( const auto& [ key, val ] : json.items() ) t[key] = decodeNode(val);
			return t;
		}
		return sol::lua_nil;
	}
}

sol::table ext::lua::createTable() {
	return sol::table(ext::lua::state, sol::create);
}
limen::stl::string ext::lua::sanitize( const limen::stl::string& dirty, int index  ) {
	auto split = limen::string::split( dirty, "::" );
	if ( index < 0 ) index = split.size() + index;
	limen::stl::string part = split.at(index);
	part = limen::string::replace( part, "<>", "" );
	return part;
}

/*
std::optional<limen::stl::string> ext::lua::encode( sol::table table ) {
	LUA_FUN fun = ext::lua::state["json"]["encode"];
	auto result = fun( table );
#if LIMEN_LUA_PCALLS
	if ( !result.valid() ) {
		sol::error err = result;
		LIMEN_MSG_ERROR("{}", err.what())
		return "{}";
	}
#endif
	return result;
}
std::optional<sol::table> ext::lua::decode( const limen::stl::string& string ) {
	LUA_FUN fun = ext::lua::state["json"]["decode"];
	auto result = fun( string );
#if LIMEN_LUA_PCALLS
	if ( !result.valid() ) {
		sol::error err = result;
		LIMEN_MSG_ERROR("{}", err.what())
		return createTable();
	}
#endif
	return result;
}
*/

limen::stl::string ext::json::encode( const sol::table& table ) {
	return ext::lua::state["json"]["encode"]( table );
}

std::optional<ext::json::Value> ext::lua::encode(sol::table table) {
	return ::encodeNode(table);
}
std::optional<sol::table> ext::lua::decode(const ext::json::Value& json) {
	sol::object obj = ::decodeNode(json);
	if ( obj.is<sol::table>() ) return obj.as<sol::table>();
	return ext::lua::state.create_table();
}
sol::object ext::lua::fromJson( const ext::json::Value& json ) { return ::decodeNode( json ); }
ext::json::Value ext::lua::toJson( const sol::object& object ) { return ::encodeNode( object ); }

limen::stl::vector<ext::lua::OnInitialization>* ext::lua::onInitializationFunctions = NULL;
limen::stl::vector<ext::lua::OnBeforeMain>* ext::lua::beforeMainFunctions = NULL;
size_t ext::lua::onInitialization( const std::function<void()>& function, const std::function<void()>& undo ) {
	static size_t next = 1;
	if ( !ext::lua::onInitializationFunctions ) {
		ext::lua::onInitializationFunctions = new limen::stl::vector<ext::lua::OnInitialization>;
	}
	auto& functions = *ext::lua::onInitializationFunctions;
	const size_t id = next++;
	functions.push_back( OnInitialization{ id, function, undo, false } );
	return id;
}
bool ext::lua::offInitialization( size_t id ) {
	if ( !ext::lua::onInitializationFunctions ) return false;
	auto& functions = *ext::lua::onInitializationFunctions;
	auto it = std::find_if( functions.begin(), functions.end(), [&]( const auto& entry ){ return entry.id == id; } );
	if ( it == functions.end() ) return false;
	std::function<void()> undo;
	if ( it->ran ) {
		if ( !it->undo ) return false; // already run and nothing to undo it with
		undo = it->undo;
	}
	functions.erase( it );
	if ( undo ) undo();
	return true;
}
size_t ext::lua::onBeforeMain( const std::function<void()>& function, const std::function<void()>& undo ) {
	static size_t next = 1; // (the two lists' ids are independent)
	if ( !ext::lua::beforeMainFunctions ) {
		ext::lua::beforeMainFunctions = new limen::stl::vector<ext::lua::OnBeforeMain>;
	}
	auto& functions = *ext::lua::beforeMainFunctions;
	const size_t id = next++;
	functions.push_back( OnBeforeMain{ id, function, undo, false } );
	return id;
}
bool ext::lua::offBeforeMain( size_t id ) {
	if ( !ext::lua::beforeMainFunctions ) return false;
	auto& functions = *ext::lua::beforeMainFunctions;
	auto it = std::find_if( functions.begin(), functions.end(), [&]( const auto& entry ){ return entry.id == id; } );
	if ( it == functions.end() ) return false;
	std::function<void()> undo;
	if ( it->ran ) {
		if ( !it->undo ) return false; // already run and nothing to undo it with
		undo = it->undo;
	}
	functions.erase( it );
	if ( undo ) undo();
	return true;
}


namespace binds {
	// hooks of any payload, see ext/lua/hook.h
	namespace hook {
		// its id
		size_t add( const limen::stl::string& name, LUA_FUN function ) {
			return limen::hook::add( name, ext::lua::handler( function ), pod::Hook::Type{ .any = true } );
		}
		// the first result a script can take, nil if none
		sol::object call( const limen::stl::string& name, sol::object payload ) {
			pod::Hook::userdata_t made;
			if ( !ext::lua::payload( name, payload, made ) ) return sol::lua_nil;
			return ext::lua::result( limen::hook::call( name, made ) );
		}
	}
	// what an entity holds, its places from 1 as Lua counts (nil, or 0: none)
	namespace inventory {
		bool give( limen::Object& holder, limen::Object& item ) { return limen::inventory::give( holder, item ); }
		limen::Object* make( limen::Object& holder, const limen::stl::string& description ) { return limen::inventory::make( holder, description ); }
		// what can be given (limen::inventory::offers): { group, name, file } each
		sol::table offers() {
			sol::table out = ext::lua::createTable();
			for ( const auto& one : limen::inventory::offers() ) {
				sol::table row = ext::lua::createTable();
				row["group"] = one.group; row["name"] = one.name; row["file"] = one.file;
				out.add( row );
			}
			return out;
		}
		limen::Object* drop( limen::Object& holder, sol::optional<int32_t> index ) { return limen::inventory::drop( holder, index ? *index - 1 : limen::inventory::heldIndex( holder ) ); }
		size_t dropAll( limen::Object& holder ) { return limen::inventory::dropAll( holder ); }
		size_t transfer( limen::Object& from, limen::Object& to ) { return limen::inventory::transfer( from, to ); }
		bool select( limen::Object& holder, sol::optional<int32_t> index ) { return limen::inventory::select( holder, index ? *index - 1 : -1 ); }
		bool slot( limen::Object& holder, uint32_t slot ) { return limen::inventory::selectSlot( holder, slot ); }
		bool cycle( limen::Object& holder, int32_t step ) { return limen::inventory::cycle( holder, step ); }
		limen::Object* held( limen::Object& holder ) { return limen::inventory::held( holder ); }
		int32_t heldIndex( limen::Object& holder ) { return limen::inventory::heldIndex( holder ) + 1; }
		limen::stl::vector<limen::Object*> items( limen::Object& holder ) { return limen::inventory::items( holder ); }
		limen::Object* holder( limen::Object& item ) { return limen::inventory::holderOf( item ); }
		limen::stl::string name( limen::Object& item ) { return limen::inventory::nameOf( item ); }
		uint32_t count( limen::Object& holder, const limen::stl::string& kind ) { return limen::inventory::count( holder, kind ); }
		uint32_t add( limen::Object& holder, const limen::stl::string& kind, uint32_t n ) { return limen::inventory::add( holder, kind, n ); }
		uint32_t spend( limen::Object& holder, const limen::stl::string& kind, uint32_t n ) { return limen::inventory::spend( holder, kind, n ); }
		bool animate( limen::Object& item, const limen::stl::string& what, sol::optional<limen::stl::string> then ) { return limen::inventory::animate( item, what, then.value_or( "idle" ) ); } // (`then` what plays after it, idle unless said)
		bool use( limen::Object& holder, limen::Object& item ) { return limen::inventory::use( holder, item ); }
		// where its shots leave its view model, as the eye sees it; nil none
		sol::optional<pod::Vector3f> muzzle( limen::Object& item ) { pod::Vector3f at; if ( limen::inventory::muzzle( item, at ) ) return at; return sol::nullopt; }
	}
	// pictures in the world for a while (limen::effect): blend "alpha", "additive" or "modulate"; a normal lays it on a surface
	namespace effect {
		void add( const limen::stl::string& image, const pod::Vector3f& at, float size, float seconds, sol::optional<limen::stl::string> blend, sol::optional<pod::Vector3f> normal ) {
			limen::effect::Sprite sprite;
			sprite.image = image; sprite.at = at; sprite.size = size; sprite.seconds = seconds;
			const auto way = blend.value_or( "alpha" );
			sprite.blend = way == "additive" ? 1 : way == "modulate" ? 2 : 0;
			if ( normal ) sprite.normal = *normal;
			limen::effect::add( sprite );
		}
		void streak( const pod::Vector3f& from, const pod::Vector3f& to, const limen::stl::string& image, float width, float seconds, sol::optional<pod::Vector4f> color ) { limen::effect::streak( from, to, image, width, color.value_or( pod::Vector4f{ 1, 1, 1, 1 } ), seconds ); }
		// one at an item's muzzle, as its view model is drawn (`size` metres across in its view's lens, on it as it moves, hidden by it where it is in
		// front, over the world: a gun's glow); false: it has no view to be on
		bool view( const limen::stl::string& image, limen::Object& item, float size, float seconds, sol::optional<limen::stl::string> blend ) {
			limen::effect::Sprite sprite;
			float scale = 1.0f;
			if ( !limen::inventory::muzzle( item, sprite.at, &scale ) ) return false;
			sprite.image = image; sprite.size = size * scale; sprite.seconds = seconds; sprite.view = true;
			const auto way = blend.value_or( "alpha" );
			sprite.blend = way == "additive" ? 1 : way == "modulate" ? 2 : 0;
			sprite.follow = [uid = item.uid()]( pod::Vector3f& at ) { auto* gun = limen::Entity::find( uid ); return gun && limen::inventory::muzzle( gun->as<limen::Object>(), at ); };
			limen::effect::add( sprite );
			return true;
		}
	}
	// a weapon's triggers, 1 and 2 as Lua counts; its clip (-1 none) and its holder's ammo for it
	namespace window {
		// the screen's size, in the Gui's pixels
		pod::Vector2f screen() { return limen::gui::screen(); }
	}
	namespace weapon {
		void trigger( limen::Object& weapon, uint32_t which, bool down ) { limen::weapon::trigger( weapon, which > 1 ? 1 : 0, down ); }
		bool reload( limen::Object& weapon ) { return limen::weapon::reload( weapon ); }
		int32_t clip( limen::Object& weapon, sol::optional<uint32_t> which ) { return limen::weapon::clip( weapon, which && *which > 1 ? 1 : 0 ); }
		uint32_t ammo( limen::Object& weapon, sol::optional<uint32_t> which ) { return limen::weapon::ammo( weapon, which && *which > 1 ? 1 : 0 ); }
		bool is( limen::Object& weapon ) { return limen::weapon::is( weapon ); }
		// its next kind of ammo, its kind now
		bool switchAmmo( limen::Object& weapon ) { return limen::weapon::switchAmmo( weapon ); }
		limen::stl::string ammoKind( limen::Object& weapon, sol::optional<uint32_t> which ) { return limen::weapon::ammoKind( weapon, which && *which > 1 ? 1 : 0 ); }
		// an energy gun's charge, 0 to 1 (-1 none); filled by a share
		float charged( limen::Object& weapon ) { return limen::weapon::charged( weapon ); }
		// a trigger places portals; its portal would go where its holder aims
		bool portal( limen::Object& weapon, sol::optional<uint32_t> which ) { return limen::weapon::portal( weapon, which && *which > 1 ? 1 : 0 ); }
		bool placeable( limen::Object& weapon, sol::optional<uint32_t> which ) { return limen::weapon::placeable( weapon, which && *which > 1 ? 1 : 0 ); }
	}
	namespace entities {
		limen::Object* get( const uint& uid ) { auto* found = limen::Entity::globalFindByUid( uid ); return found ? &found->as<limen::Object>() : NULL; } // nil when there is none
		limen::Object& create( sol::optional<bool> init ) {
			auto& entity = limen::instantiator::instantiate("Object");
			if ( init.value_or(true) ) entity.initialize();
			return entity;
		};
		limen::Object& currentScene() {
			return limen::scene::current().as<limen::Object>();
		};
		limen::Object& controller(){
			return limen::scene::current().getPlayer().as<limen::Object>();
		};
		void destroy( limen::Object& object ) {
			object.queueDeletion();
		//	object.as<limen::Entity>().destroy();
		//	object.destroy();
		//	delete &object;
		};
		// the thing a part belongs to, as a game takes it whole (a bone of a character or a ragdoll: its model's root); else itself
		limen::Object* whole( limen::Object& part ) {
			limen::Object* root = NULL;
			if ( limen::graph::nodeOf( part, &root ) && root && root != &limen::scene::current().as<limen::Object>() && limen::animator::of( *root ) ) return root;
			return &part;
		}
		limen::stl::vector<limen::Entity*> all() {
			return limen::scene::current().getGraph().get();
		}
	}
	namespace string {
		limen::stl::string extension( const limen::stl::string& filename ) {
			return limen::io::extension( filename );
		};
		limen::stl::string resolveURI( const limen::stl::string& filename, sol::variadic_args va ) {
			auto it = va.begin();
			limen::stl::string root = it != va.end() ? *(it++) : limen::stl::string("");
			return limen::io::resolveURI( filename, root );
		};
		limen::stl::string si( sol::variadic_args va ) {
			auto it = va.begin();
			double value = *(it++);
			limen::stl::string unit = *(it++);
			size_t precision = va.size() > 2 ? *(it++) : 3;
			return limen::string::si( value, unit, precision );
		};
	}
	namespace lightmaps {
		void setLevel( int32_t id, float level ) { limen::graph::setLightLevel( id, level ); }
		float lightLevel( int32_t id ) { return limen::graph::lightLevel( id ); }
	}
	namespace ambient {
		sol::table at( const pod::Vector3f& position ) {
			auto result = ext::lua::createTable();
			const auto& probes = limen::graph::ofCurrentScene<pod::AmbientProbes>();
			pod::Vector3f cube[6];
			if ( !limen::graph::ambient::sample( probes, position, cube ) ) return result;
			for ( size_t i = 0; i < 6; ++i ) {
				auto color = ext::lua::createTable();
				color[1] = cube[i].x; color[2] = cube[i].y; color[3] = cube[i].z;
				result[i + 1] = color;
			}
			return result;
		}
	}
	namespace io {
		void print( sol::variadic_args va ) {
			size_t count = va.size();
			for ( auto value : va ) {
				limen::stl::string str = ext::lua::state["tostring"]( value );
				::fmt::print("{}", str);
				if ( --count != 0 ) ::fmt::print("\t");
			}
			::fmt::print("\n");
			fflush(stdout);
		};
		// a file by its vfs name, `valve://scripts/...` and mounted archives too; "" if none
		limen::stl::string readAsString( const limen::stl::string& uri ) {
			limen::stl::string contents;
			if ( !limen::io::readAsString( contents, uri ) ) return "";
			return contents;
		};
	}
	namespace vfs {
		bool exists( const limen::stl::string& uri ) {
			return limen::vfs::exists( uri );
		};
		// files of an extension under a vfs folder like `valve://models/`, recursive, unique and sorted
		sol::table list( const limen::stl::string& uri, sol::optional<limen::stl::string> extension, sol::optional<bool> recursive ) {
			auto files = limen::vfs::list( uri, extension.value_or( "" ), recursive.value_or( false ) );
			std::sort( files.begin(), files.end() );
			files.erase( std::unique( files.begin(), files.end() ), files.end() );
			sol::table table = ext::lua::createTable();
			for ( size_t i = 0; i < files.size(); ++i ) table.raw_set( (int) i + 1, files[i] ); // (by index: Sol's add is luaL_ref, whose free list Lua 5.4.3+ keeps in the table, a number at [3])
			return table;
		};
	}
	namespace math {
		double clamp( double value, double min, double max ) {
			return std::clamp( value, min, max );
		};
		double unit() { return limen::random::unit(); }
	}
	namespace time {
		double current(){ return limen::physics::time::current; };
		double previous(){ return limen::physics::time::previous; };
		double delta(){ return limen::physics::time::delta; };
		double clock(){ return limen::profile::now() * 1.0e-9; } // steady seconds, for timing script work
	}
	namespace physics {
		pod::PhysicsBody& create( limen::Object& object, sol::optional<float> mass, sol::optional<pod::Vector3f> center ) {
			return limen::physics::create( object, mass.value_or(0.0f), center.value_or(pod::Vector3f{}) );
		}
	}
	namespace json {
		limen::stl::string pretty( const limen::stl::string& json ){
			return ext::json::encode( ext::json::decode( json ), { .pretty = true } );
		};
		sol::table read( const limen::stl::string& filename ){
			ext::json::Value json;
			ext::json::read( filename, json );
			auto decoded = ext::lua::decode( json );
			return decoded ? decoded.value() : ext::lua::createTable();
		};
		bool write( sol::table table, const limen::stl::string& path ) {
			if ( limen::io::extension(path) != "json" ) return false;
			auto encoded = ext::lua::encode( table );
			if ( encoded ) {
				ext::json::Value json = encoded.value();
				ext::json::write( path, json );
				return true;
			}
			return false;
		};
	}
	namespace inputs {
		bool action( const limen::stl::string& name ) { return limen::inputs::action( name ); }
		// { [key] = its command line }: the keys' and hands' binds and the pad's of the set in use (pad.south)
		sol::table binds() {
			sol::table table = ext::lua::createTable();
			for ( const auto& [ key, line ] : limen::inputs::binds() ) table[key] = line;
			return table;
		}
		void listen( bool on ) {
			static const char owner = 0;
			if ( on ) limen::inputs::focus( &owner, true ); else limen::inputs::release( &owner );
		}
	}
	// limen::settings for the menu: values got and set by name
	namespace settings {
		// Lua numbers are all doubles: write whole ones as integers, msaa 4 not 4.0
		void whole( ext::json::Value& value ) {
			if ( value.is_number_float() ) { const double d = value.get<double>(); if ( d == std::floor( d ) && std::fabs( d ) < 9.0e15 ) value = (int64_t) d; }
			else if ( value.is_structured() ) for ( auto& child : value ) whole( child );
		}
		sol::table declared() {
			static const char* applies[] = { "live", "view", "renderer", "launch" };
			sol::table list = ext::lua::createTable();
			int at = 0;
			for ( const auto* setting : limen::settings::declared() ) {
				sol::table entry = ext::lua::createTable();
				entry["name"] = setting->name;
				entry["description"] = setting->description;
				entry["apply"] = applies[(int) setting->apply];
				entry["values"] = ::decodeNode( setting->values );
				entry["backend"] = setting->backend;
				list.raw_set( ++at, entry ); // (by index, as vfs.list: not Sol's add)
			}
			return list;
		}
		sol::object get( const limen::stl::string& name ) { return ::decodeNode( limen::settings::get( name ) ); }
		sol::object fallback( const limen::stl::string& name ) { return ::decodeNode( limen::settings::fallback( name ) ); }
		// engine.addons is the add-on manager's (the native libraries the user trusts), not a script's to write
		bool managers( const limen::stl::string& name ) { return name == "engine" || name == "engine.addons" || name.starts_with( "engine.addons." ); }
		limen::stl::string set( const limen::stl::string& name, sol::object value ) {
			if ( managers( name ) ) return "engine.addons is the add-on manager's";
			ext::json::Value json = ::encodeNode( value );
			whole( json );
			return limen::settings::set( name, json );
		}
		void reset( const limen::stl::string& name ) { if ( !managers( name ) ) limen::settings::reset( name ); }
		bool changed( const limen::stl::string& name ) { return limen::settings::changed( name ); }
	}
	// a list of described structs as plain tables, by their property table
	template<typename T> sol::table described( const limen::stl::vector<T>& list ) {
		lua_State* L = ext::lua::state.lua_state();
		lua_createtable( L, (int) list.size(), 0 );
		for ( size_t i = 0; i < list.size(); ++i ) {
			ext::lua::pushDescribed( L, T::properties(), &list[i] );
			lua_rawseti( L, -2, (int) i + 1 );
		}
		return sol::stack::pop<sol::table>( L );
	}
	// limen::game: what New Game lists, each { name, icon, scene, map, of }
	namespace game {
		sol::table list() { return described( limen::game::list() ); }
	}
	// limen::save: saved games; write's report { save = { file, name, scene, map, icon, time, date }, why, records, spawned, unsaid, reasons }, load's why
	// ("": loading)
	namespace save {
		sol::table write( sol::optional<limen::stl::string> name ) {
			const auto report = limen::save::write( name.value_or( "" ) );
			lua_State* L = ext::lua::state.lua_state();
			ext::lua::pushDescribed( L, pod::SaveReport::properties(), &report );
			return sol::stack::pop<sol::table>( L );
		}
		limen::stl::string load( const limen::stl::string& file ) { return limen::save::load( file ); }
		sol::table list() { return described( limen::save::list() ); }
		limen::stl::string status() { return limen::save::status(); }
	}
	namespace addon {
		sol::table list() { return described( limen::addon::list() ); }
		void refresh() { limen::addon::refresh(); }
		bool load( const limen::stl::string& name ) { return limen::addon::load( name ); }
		bool unload( const limen::stl::string& name ) { return limen::addon::unload( name ); }
		bool reload( const limen::stl::string& name ) { return limen::addon::reload( name ); }
		bool enable( const limen::stl::string& name ) { return limen::addon::enable( name ); }
		bool disable( const limen::stl::string& name ) { return limen::addon::disable( name ); }
		bool enabled( const limen::stl::string& name ) { return limen::addon::enabled( name ); }
		limen::stl::string refused() { return limen::addon::refused(); }
	}
	namespace os {
		limen::stl::string arch() {
			return LIMEN_ENV;
		}
	}
}

namespace {
	std::mutex mutex;
}

void ext::lua::initialize() {
	if ( !ext::lua::enabled ) return;

	// a script (a map's, a pack's, an addon's) reaches the engine through its tables and nothing past them: no native code (ffi, package's
	// loaders), no file read past the VFS (dofile, loadfile), and no bytecode, which LuaJIT runs unchecked (load and loadstring read text)
	state.open_libraries(
		 sol::lib::base
		,sol::lib::table
		,sol::lib::math
		,sol::lib::string
		,sol::lib::bit32
	);
	state.script( R"(
		local load_ = load
		load = function( chunk, name, mode, env ) return load_( chunk, name, "t", env ) end
		loadstring = function( text, name ) return load_( text, name, "t" ) end
		dofile, loadfile = nil, nil
	)", "=sandbox" );

	// load modules
	for ( auto pair : modules ) {
		const limen::stl::string& name = pair.first;
		const limen::stl::string& script = pair.second;
		if ( limen::io::extension(script) == "lua" ) {
			limen::stl::string code;
			if ( limen::io::readAsString(code, script) ) {
				// Pass 'script' as the chunk name so your modules also have proper error tracing!
				state.require_script(name, code, true, script, sol::load_mode::text);
			} else {
				LIMEN_MSG_ERROR("Lua: failed to load module via VFS: {}", script);
			}
		} else {
			state.require_script(name, script, true, sol::detail::default_chunk_name(), sol::load_mode::text);
		}
	}

	// load on-initialization defines
	if ( ext::lua::onInitializationFunctions ) {
		auto& functions = *ext::lua::onInitializationFunctions;
		for ( auto& entry : functions ) if ( entry.function ) { entry.function(); entry.ran = true; }
	}
	
	// `hook` table
	{

		auto hook = state["hook"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::hook::add>( hook, "add" );
		ext::lua::native::set<&::binds::hook::call>( hook, "call" );
	}
	// `entities` table
	{
		auto entities = state["entities"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::entities::get>( entities, "get" );
		ext::lua::native::set<&::binds::entities::create>( entities, "create" );
		ext::lua::native::set<&::binds::entities::currentScene>( entities, "currentScene" );
		ext::lua::native::set<&::binds::entities::controller>( entities, "controller" );
		ext::lua::native::set<&::binds::entities::destroy>( entities, "destroy" );
		ext::lua::native::set<&::binds::entities::whole>( entities, "whole" );
		ext::lua::native::set<&::binds::entities::all>( entities, "all" );
		// by name, class and place; by persistent id, limen::io
		entities.push();
		lua_pushcfunction( state.lua_state(), &ext::lua::io::find ); lua_setfield( state.lua_state(), -2, "find" );
		lua_pushcfunction( state.lua_state(), &ext::lua::io::byId ); lua_setfield( state.lua_state(), -2, "byId" );
		lua_pop( state.lua_state(), 1 );
	}
	// `string` table
	{
		auto string = state["string"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::string::extension>( string, "extension" );
		ext::lua::native::set<&::binds::string::resolveURI>( string, "resolveURI" );
		ext::lua::native::set<&::binds::string::si>( string, "si" );
		
	//	ext::lua::native::set<&limen::string::match>( string, "match" );
		ext::lua::native::set<&limen::string::matched>( string, "matched" );
	}
	// `lightmaps` table: brightness of a map's switchable lightmap lights, Source light styles or Dark animated lights by object number; 1 as baked, 0 off
	{
		auto lightmaps = state["lightmaps"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::lightmaps::setLevel>( lightmaps, "setLevel" );
		ext::lua::native::set<&::binds::lightmaps::lightLevel>( lightmaps, "lightLevel" );
	}
	// `ambient` table
	{
		auto ambient = state["ambient"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::ambient::at>( ambient, "at" );
	}
	// `io` table
	{
		auto io = state["io"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::io::print>( io, "print" );
		ext::lua::native::set<&::binds::io::readAsString>( io, "readAsString" );
		auto vfs = state["vfs"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::vfs::exists>( vfs, "exists" );
		ext::lua::native::set<&::binds::vfs::list>( vfs, "list" );
	}
	// `math` table
	{
		auto math = state["math"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::math::clamp>( math, "clamp" );
		// math.random from the game's stream (limen::random: a demo's play draws what its recording drew), as Lua's: [0, 1), [1, m], [m, n]
		ext::lua::native::set<&::binds::math::unit>( math, "unit" );
		state.script( R"(
			local unit, floor = math.unit, math.floor
			math.unit = nil
			math.random = function( m, n )
				local u = unit()
				if m == nil then return u end
				if n == nil then m, n = 1, m end
				return m + floor( u * ( n - m + 1 ) )
			end
			math.randomseed = function() end
		)" );
	}
	// `time` table
	{
		auto time = state["time"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::time::current>( time, "current" );
		ext::lua::native::set<&::binds::time::previous>( time, "previous" );
		ext::lua::native::set<&::binds::time::delta>( time, "delta" );
		ext::lua::native::set<&::binds::time::clock>( time, "clock" );
	}
	// `physics` table
	{
		auto physics = state["physics"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::physics::create>( physics, "create" );
	}
	// `json` table
	{
		auto json = state["json"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::json::pretty>( json, "pretty" );
		ext::lua::native::set<&::binds::json::read>( json, "read" );
		ext::lua::native::set<&::binds::json::write>( json, "write" );
	}
	// `window` table
	{
		auto window = state["window"].get_or_create<sol::table>();
		ext::lua::native::set<&limen::Window::isKeyPressed>( window, "keyPressed" );
		ext::lua::native::set<&::binds::window::screen>( window, "screen" );
	}
	// the binds: an action held, the key pressed this frame, and keys captured from other readers, as a menu waiting to bind a key does;
	// what is bound, the setting a bind is kept under, what a key or button is called (pad.south: "A"), the pads' binding set in use
	{
		auto inputs = state["inputs"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::inputs::action>( inputs, "action" );
		ext::lua::native::set<&limen::inputs::pressed>( inputs, "pressed" );
		ext::lua::native::set<&::binds::inputs::listen>( inputs, "listen" );
		ext::lua::native::set<&::binds::inputs::binds>( inputs, "binds" );
		ext::lua::native::set<&limen::inputs::setting>( inputs, "setting" );
		ext::lua::native::set<&limen::inputs::label>( inputs, "label" );
		ext::lua::native::set<&limen::inputs::set>( inputs, "set" );
	}
	// `settings` table
	{
		auto settings = state["settings"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::settings::declared>( settings, "declared" );
		ext::lua::native::set<&::binds::settings::get>( settings, "get" );
		ext::lua::native::set<&::binds::settings::fallback>( settings, "fallback" );
		ext::lua::native::set<&::binds::settings::set>( settings, "set" );
		ext::lua::native::set<&::binds::settings::reset>( settings, "reset" );
		ext::lua::native::set<&::binds::settings::changed>( settings, "changed" );
	}
	// `game` table
	{
		auto game = state["game"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::game::list>( game, "list" );
	}
	// `save` table
	{
		auto save = state["save"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::save::write>( save, "write" );
		ext::lua::native::set<&::binds::save::load>( save, "load" );
		ext::lua::native::set<&::binds::save::list>( save, "list" );
		ext::lua::native::set<&::binds::save::status>( save, "status" );
	}
	// `addon` table
	{
		auto addon = state["addon"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::addon::list>( addon, "list" );
		ext::lua::native::set<&::binds::addon::refresh>( addon, "refresh" );
		ext::lua::native::set<&::binds::addon::load>( addon, "load" );
		ext::lua::native::set<&::binds::addon::unload>( addon, "unload" );
		ext::lua::native::set<&::binds::addon::reload>( addon, "reload" );
		ext::lua::native::set<&::binds::addon::enable>( addon, "enable" );
		ext::lua::native::set<&::binds::addon::disable>( addon, "disable" );
		ext::lua::native::set<&::binds::addon::enabled>( addon, "enabled" );
		ext::lua::native::set<&::binds::addon::refused>( addon, "refused" );
	}
	// `os` table
	{
		auto os = state["os"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::os::arch>( os, "arch" );
	}
	// `editor` table: whether the editor is open, and an add through it (undone and saved as any: what a spawn menu spawns while editing)
	{
		auto editor = state["editor"].get_or_create<sol::table>();
		ext::lua::native::set<&limen::editor::editing>( editor, "editing" );
		ext::lua::native::set<&limen::editor::add>( editor, "add" );
		ext::lua::native::set<&limen::editor::inspect>( editor, "inspect" );
	}
	// `inventory` table: what an entity holds (limen::inventory)
	{
		auto inventory = state["inventory"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::inventory::give>( inventory, "give" );
		ext::lua::native::set<&::binds::inventory::make>( inventory, "make" );
		ext::lua::native::set<&::binds::inventory::drop>( inventory, "drop" );
		ext::lua::native::set<&::binds::inventory::dropAll>( inventory, "dropAll" );
		ext::lua::native::set<&::binds::inventory::transfer>( inventory, "transfer" );
		ext::lua::native::set<&::binds::inventory::select>( inventory, "select" );
		ext::lua::native::set<&::binds::inventory::slot>( inventory, "slot" );
		ext::lua::native::set<&::binds::inventory::cycle>( inventory, "cycle" );
		ext::lua::native::set<&::binds::inventory::held>( inventory, "held" );
		ext::lua::native::set<&::binds::inventory::heldIndex>( inventory, "heldIndex" );
		ext::lua::native::set<&::binds::inventory::items>( inventory, "items" );
		ext::lua::native::set<&::binds::inventory::holder>( inventory, "holder" );
		ext::lua::native::set<&::binds::inventory::name>( inventory, "name" );
		ext::lua::native::set<&::binds::inventory::count>( inventory, "count" );
		ext::lua::native::set<&::binds::inventory::add>( inventory, "add" );
		ext::lua::native::set<&::binds::inventory::spend>( inventory, "spend" );
		ext::lua::native::set<&::binds::inventory::animate>( inventory, "animate" );
		ext::lua::native::set<&::binds::inventory::use>( inventory, "use" );
		ext::lua::native::set<&::binds::inventory::muzzle>( inventory, "muzzle" );
		ext::lua::native::set<&::binds::inventory::offers>( inventory, "offers" );
	}
	// `effect` table: pictures in the world (limen::effect)
	{
		auto effect = state["effect"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::effect::add>( effect, "add" );
		ext::lua::native::set<&::binds::effect::view>( effect, "view" );
		ext::lua::native::set<&::binds::effect::streak>( effect, "streak" );
	}
	// `weapon` table: what shoots (limen::weapon)
	{
		auto weapon = state["weapon"].get_or_create<sol::table>();
		ext::lua::native::set<&::binds::weapon::trigger>( weapon, "trigger" );
		ext::lua::native::set<&::binds::weapon::reload>( weapon, "reload" );
		ext::lua::native::set<&::binds::weapon::clip>( weapon, "clip" );
		ext::lua::native::set<&::binds::weapon::ammo>( weapon, "ammo" );
		ext::lua::native::set<&::binds::weapon::is>( weapon, "is" );
		ext::lua::native::set<&::binds::weapon::switchAmmo>( weapon, "switchAmmo" );
		ext::lua::native::set<&::binds::weapon::ammoKind>( weapon, "ammoKind" );
		ext::lua::native::set<&::binds::weapon::charged>( weapon, "charged" );
		ext::lua::native::set<&::binds::weapon::portal>( weapon, "portal" );
		ext::lua::native::set<&::binds::weapon::placeable>( weapon, "placeable" );
	}
	// `inputs` table
	{
		auto inputs = state["inputs"].get_or_create<sol::table>();
		ext::lua::native::set<&limen::inputs::key>( inputs, "key" );
		ext::lua::native::set<&limen::inputs::analog>( inputs, "analog" );
		ext::lua::native::set<&limen::inputs::analog2>( inputs, "analog2" );
	}
	// after the global tables are made, before the main script: addon scripts and other callbacks that need them
	if ( ext::lua::beforeMainFunctions ) {
		auto& functions = *ext::lua::beforeMainFunctions;
		for ( auto& entry : functions ) if ( entry.function ) { entry.function(); entry.ran = true; }
	}
	run(main);
}
bool ext::lua::run( const limen::stl::string& s ) {
	// is file
	if ( limen::io::extension(s) == "lua" ) {
		limen::stl::string resolved = limen::io::resolveURI(s);
		vfs_reader reader(resolved);

		limen::stl::string chunkname = "@" + resolved;
		sol::load_result loaded = state.load(vfs_reader::read, &reader, chunkname.c_str(), sol::load_mode::text);

		if ( !loaded.valid() ) {
			sol::error err = loaded;
			LIMEN_MSG_ERROR("{}", err.what());
			return false;
		}

		sol::protected_function script = loaded;
		auto result = script();
		if ( !result.valid() ) {
			sol::error err = result;
			LIMEN_MSG_ERROR("{}", err.what());
			return false;
		}
	// is string with lua
	} else {
		auto result = state.safe_script( s, sol::script_pass_on_error, sol::detail::default_chunk_name(), sol::load_mode::text );
		if ( !result.valid() ) {
			sol::error err = result;
			LIMEN_MSG_ERROR("{}", err.what());
			return false;
		}
	}
	return true;
}

ext::lua::Script ext::lua::script( const limen::stl::string& filename ) {
	ext::lua::Script script;
	ext::lua::script( filename, script );
	return script;
}
void ext::lua::script( const limen::stl::string& filename, ext::lua::Script& script ) {
	if ( !ext::lua::enabled ) return;
	std::lock_guard<std::mutex> lock(::mutex);
	script.file = filename;
	script.env = sol::environment( ext::lua::state, sol::create, ext::lua::state.globals() );
}
bool ext::lua::run( const ext::lua::Script& s ) {
	// is file
	if ( limen::io::extension(s.file) == "lua" ) {
		limen::stl::string resolved = limen::io::resolveURI(s.file);
		vfs_reader reader(resolved);

		limen::stl::string chunkname = "@" + resolved;
		sol::load_result loaded = state.load(vfs_reader::read, &reader, chunkname.c_str(), sol::load_mode::text);

		if ( !loaded.valid() ) {
			sol::error err = loaded;
			LIMEN_MSG_ERROR("{}", err.what());
			return false;
		}

		sol::protected_function script = loaded;

		s.env.set_on(script);

		auto result = script();
		if ( !result.valid() ) {
			sol::error err = result;
			LIMEN_MSG_ERROR("{}", err.what());
			return false;
		}
	// is string with lua
	} else {
		auto result = state.safe_script( s.file, s.env, sol::script_pass_on_error, sol::detail::default_chunk_name(), sol::load_mode::text );
		if ( !result.valid() ) {
			sol::error err = result;
			LIMEN_MSG_ERROR("{}", err.what());
			return false;
		}
	}
	return true;
}
void ext::lua::terminate() {
	if ( ext::lua::onInitializationFunctions ) {
		delete ext::lua::onInitializationFunctions;
		ext::lua::onInitializationFunctions = NULL;
	}
	if ( ext::lua::beforeMainFunctions ) {
		delete ext::lua::beforeMainFunctions;
		ext::lua::beforeMainFunctions = NULL;
	}
}
#endif