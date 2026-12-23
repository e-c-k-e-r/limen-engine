#include <limen/ext/lua/properties.h>
#if LIMEN_USE_LUA
#include <limen/engine/property/declared.h>
#include <limen/engine/object/object.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <cstring>

namespace {
	using namespace ext::lua::native;
	using Type = limen::property::Type;

	// a script's view of an entity's values of a table: reads are typed, JSON only for json properties; writes are checked and reported
	// as any property set; a group is a view of its own
	struct View {
		limen::Entity* entity = nullptr;
		const limen::property::Declared* declared = nullptr;
		void* object = nullptr; // its slots, stable while it has them
		int names = LUA_NOREF; // registry ref of name -> slot, or a group's -ref of its own names
	};

	// a property's name relative to its table: "door.sounds.open" is sounds.open
	limen::stl::string shortOf( const limen::property::Declared& declared, const limen::property::Property& property ) {
		const auto& prefix = declared.table.name;
		return property.name.size() > prefix.size() + 1 && property.name.compare( 0, prefix.size(), prefix ) == 0 && property.name[prefix.size()] == '.' ? property.name.substr( prefix.size() + 1 ) : property.name;
	}
	// a table's names, built once
	int namesOf( lua_State* L, const limen::property::Declared& declared ) {
		static limen::stl::unordered_map<const limen::property::Declared*, int> cached;
		if ( auto it = cached.find( &declared ); it != cached.end() ) return it->second;
		limen::stl::unordered_map<limen::stl::string, int> groups;
		lua_newtable( L );
		const int root = luaL_ref( L, LUA_REGISTRYINDEX );
		const auto put = [L]( int names, const limen::stl::string& key, lua_Integer value ) {
			lua_rawgeti( L, LUA_REGISTRYINDEX, names );
			lua_pushlstring( L, key.data(), key.size() );
			lua_pushinteger( L, value );
			lua_rawset( L, -3 );
			lua_pop( L, 1 );
		};
		for ( size_t i = 0; i < declared.table.properties.size(); ++i ) {
			const auto parts = limen::string::split( ::shortOf( declared, declared.table.properties[i] ), "." );
			int names = root;
			limen::stl::string path;
			for ( size_t k = 0; k + 1 < parts.size(); ++k ) {
				path += ( path.empty() ? "" : "." ) + parts[k];
				auto it = groups.find( path );
				if ( it == groups.end() ) {
					lua_newtable( L );
					it = groups.emplace( path, luaL_ref( L, LUA_REGISTRYINDEX ) ).first;
					put( names, parts[k], -it->second );
				}
				names = it->second;
			}
			if ( !parts.empty() ) put( names, parts.back(), (lua_Integer) i );
		}
		return cached[&declared] = root;
	}

	// values to Lua: vec3 and vec4 as Vector3f and Vector4f, vec2 and lists as tables, json as a table, named ones by name, unset nil
	void pushOf( lua_State* L, bool v ) { lua_pushboolean( L, v ); }
	void pushOf( lua_State* L, int64_t v ) { lua_pushinteger( L, (lua_Integer) v ); }
	void pushOf( lua_State* L, double v ) { lua_pushnumber( L, v ); }
	void pushOf( lua_State* L, const limen::stl::string& v ) { lua_pushlstring( L, v.data(), v.size() ); }
	void pushOf( lua_State* L, const pod::Vector2f& v ) { lua_createtable( L, 2, 0 ); for ( int i = 0; i < 2; ++i ) { lua_pushnumber( L, v[i] ); lua_rawseti( L, -2, i + 1 ); } }
	void pushOf( lua_State* L, const pod::Vector3f& v ) { push<pod::Vector3f>( L, v ); }
	void pushOf( lua_State* L, const pod::Vector4f& v ) { push<pod::Vector4f>( L, v ); }
	template<typename T> void pushOf( lua_State* L, const limen::stl::vector<T>& v ) { lua_createtable( L, (int) v.size(), 0 ); for ( size_t i = 0; i < v.size(); ++i ) { pushOf( L, v[i] ); lua_rawseti( L, -2, (int) i + 1 ); } }
	void pushOf( lua_State* L, const ext::json::Value& v ) { sol::stack::push( L, ext::lua::fromJson( v ) ); }
	template<typename T> void pushAt( lua_State* L, const void* at, bool optional ) {
		if ( !optional ) { pushOf( L, *(const T*) at ); return; }
		const auto& o = *(const limen::property::Optional<T>*) at;
		if ( o.set ) pushOf( L, o.value ); else lua_pushnil( L );
	}
	void pushEntity( lua_State* L, const pod::Resolvable<limen::Entity>& entity );
	// a slot's value by its type
	void pushSlot( lua_State* L, Type type, bool optional, const void* at ) {
		switch ( type ) {
			case Type::BOOL: pushAt<bool>( L, at, optional ); break;
			case Type::INT: pushAt<int64_t>( L, at, optional ); break;
			case Type::FLOAT: pushAt<double>( L, at, optional ); break;
			case Type::STRING: pushAt<limen::stl::string>( L, at, optional ); break;
			case Type::VEC2: pushAt<pod::Vector2f>( L, at, optional ); break;
			case Type::VEC3: pushAt<pod::Vector3f>( L, at, optional ); break;
			case Type::VEC4: pushAt<pod::Vector4f>( L, at, optional ); break;
			case Type::NUMBERS: pushAt<limen::stl::vector<double>>( L, at, optional ); break;
			case Type::STRINGS: pushAt<limen::stl::vector<limen::stl::string>>( L, at, optional ); break;
			case Type::ENTITY: ::pushEntity( L, *(const pod::Resolvable<limen::Entity>*) at ); break;
			default: pushOf( L, *(const ext::json::Value*) at ); break;
		}
	}
	void pushValue( lua_State* L, const limen::property::Declared& declared, size_t i, const void* object ) {
		const auto& property = declared.table.properties[i];
		const void* at = property.in( object );
		const bool optional = declared.optional[i];
		if ( !property.names.empty() && declared.types[i] == Type::INT && !optional ) { // named: by name
			const int64_t number = *(const int64_t*) at;
			for ( const auto& n : property.names ) if ( n.value == number ) { lua_pushstring( L, n.name ); return; }
		}
		::pushSlot( L, declared.types[i], optional, at );
	}
	// a script's finder of the files a value names: its function, given the value, answers a file or a list of them
	limen::property::Property::FileFinder finderOf( LUA_FUN function, Type type, bool optional ) {
		return [function, type, optional]( const void* at, const limen::property::Found& found ) {
			lua_State* L = function.lua_state();
			::pushSlot( L, type, optional, at );
			const auto value = sol::stack::pop<sol::object>( L );
			auto result = function( value );
		#if LIMEN_LUA_PCALLS
			if ( !result.valid() ) {
				sol::error err = result;
				LIMEN_MSG_ERROR( "{}", err.what() );
				return;
			}
		#endif
			const sol::object answer = result;
			if ( answer.get_type() == sol::type::string ) found( answer.as<limen::stl::string>() );
			else if ( answer.get_type() == sol::type::table ) for ( const auto& [ _, file ] : answer.as<sol::table>() ) if ( file.get_type() == sol::type::string ) found( file.as<limen::stl::string>() );
		};
	}
	// a Lua value as JSON; false for functions, entities and other non-values
	bool jsonOf( lua_State* L, int i, ext::json::Value& out ) {
		switch ( lua_type( L, i ) ) {
			case LUA_TNIL: case LUA_TNONE: out = ext::json::Value(); return true;
			case LUA_TBOOLEAN: out = (bool) lua_toboolean( L, i ); return true;
			case LUA_TNUMBER: out = (double) lua_tonumber( L, i ); return true;
			case LUA_TSTRING: { size_t n = 0; const char* s = lua_tolstring( L, i, &n ); out = limen::stl::string( s, n ); return true; }
			case LUA_TTABLE: out = ext::lua::toJson( sol::stack::get<sol::object>( L, i ) ); return true;
			case LUA_TUSERDATA:
				if ( const auto* v = to<pod::Vector3f>( L, i ) ) { out = limen::vector::encode( *v ); return true; }
				if ( const auto* v = to<pod::Vector4f>( L, i ) ) { out = limen::vector::encode( *v ); return true; }
				return false;
			default: return false;
		}
	}
	// a view's name: a slot >= 0, a group's names < 0, or none
	bool lookup( lua_State* L, const View& view, int key, lua_Integer& at ) {
		lua_rawgeti( L, LUA_REGISTRYINDEX, view.names );
		lua_pushvalue( L, key );
		lua_rawget( L, -2 );
		const bool found = lua_type( L, -1 ) == LUA_TNUMBER;
		if ( found ) at = lua_tointeger( L, -1 );
		lua_pop( L, 2 );
		return found;
	}
	int viewIndex( lua_State* L ) {
		const View* view = to<View>( L, 1 );
		lua_Integer at = 0;
		if ( !view || !::lookup( L, *view, 2, at ) ) { lua_pushnil( L ); return 1; }
		if ( at < 0 ) push<View>( L, View{ view->entity, view->declared, view->object, (int) -at } );
		else ::pushValue( L, *view->declared, (size_t) at, view->object );
		return 1;
	}
	// sets as limen::property does, checking kind, values or range, nil the default; then calls its changed
	int viewNewIndex( lua_State* L ) {
		const View* view = to<View>( L, 1 );
		lua_Integer at = 0;
		if ( !view || !::lookup( L, *view, 2, at ) ) return luaL_error( L, "no property %s", lua_type( L, 2 ) == LUA_TSTRING ? lua_tostring( L, 2 ) : "?" );
		if ( at < 0 ) return luaL_error( L, "%s is a group of properties", lua_tostring( L, 2 ) );
		const auto& property = view->declared->table.properties[(size_t) at];
		// an entity: an Object, or nil for none
		if ( view->declared->types[(size_t) at] == Type::ENTITY ) {
			auto& entity = *(pod::Resolvable<limen::Entity>*) property.in( view->object );
			if ( lua_isnil( L, 3 ) ) entity = pod::Resolvable<limen::Entity>{};
			else if ( auto* object = to<limen::Entity>( L, 3 ) ) entity = pod::Resolvable<limen::Entity>{ object->uid(), object };
			else return luaL_error( L, "%s is an entity: an Object, or nil", property.name.c_str() );
			if ( view->declared->binding.changed ) view->declared->binding.changed( *view->entity, property );
			return 0;
		}
		bool failed = false;
		{ // scoped: luaL_error longjmps past C++ destructors
			ext::json::Value value;
			const auto why = ::jsonOf( L, 3, value ) ? limen::property::set( view->declared->table, view->object, property.name, value ) : FMT_FORMAT( "a {} is not a value of {}", luaL_typename( L, 3 ), property.name );
			if ( !why.empty() ) { lua_pushlstring( L, why.data(), why.size() ); failed = true; }
		}
		if ( failed ) return luaL_error( L, "%s", lua_tostring( L, -1 ) );
		if ( view->declared->binding.changed ) view->declared->binding.changed( *view->entity, property );
		return 0;
	}
	int viewString( lua_State* L ) {
		const View* view = to<View>( L, 1 );
		lua_pushfstring( L, "properties(%s)", view ? view->declared->table.name.c_str() : "?" );
		return 1;
	}

	// a declaration's entries by dotted name below the table's, sorted since Lua tables have no order; groups are walked into
	struct Entry { limen::stl::string name; sol::object value; };
	bool isGroup( const sol::object& value ) {
		if ( value.get_type() != sol::type::table ) return false;
		const auto t = value.as<sol::table>();
		return t.get<sol::object>( 1 ).get_type() == sol::type::lua_nil && t.get<sol::object>( 2 ).get_type() == sol::type::lua_nil && t.get<sol::object>( "kind" ).get_type() == sol::type::lua_nil;
	}
	limen::stl::string entriesOf( const sol::table& table, const limen::stl::string& path, limen::stl::vector<Entry>& entries ) {
		limen::stl::string why;
		for ( const auto& [ key, value ] : table ) {
			if ( !why.empty() ) break;
			if ( key.get_type() != sol::type::string ) { why = FMT_FORMAT( "a name {}is not a string", path.empty() ? "" : "in " + path + " " ); break; }
			const auto name = key.as<limen::stl::string>();
			if ( name.empty() || name.find( '.' ) != limen::stl::string::npos ) { why = FMT_FORMAT( "\"{}\" is not a name (a group is a table of them)", name ); break; }
			const auto full = path.empty() ? name : path + "." + name;
			if ( ::isGroup( value ) ) why = ::entriesOf( value.as<sol::table>(), full, entries );
			else entries.push_back( { full, value } );
		}
		return why;
	}
	// a type from `kind`, else from the default: boolean, number as float since int needs its kind, string, 2 to 4 numbers a vector,
	// numbers or strings a list, else json
	bool kindOf( const limen::stl::string& kind, const ext::json::Value& fallback, Type& type ) {
		const auto first = fallback.is_array() && !fallback.empty() ? fallback[0] : ext::json::Value();
		const size_t n = fallback.is_array() ? fallback.size() : 0;
		if ( kind == "bool" ) type = Type::BOOL;
		else if ( kind == "int" ) type = Type::INT;
		else if ( kind == "float" || kind == "number" ) type = Type::FLOAT;
		else if ( kind == "string" ) type = Type::STRING;
		else if ( kind == "vec2" ) type = Type::VEC2;
		else if ( kind == "vec3" ) type = Type::VEC3;
		else if ( kind == "vec4" ) type = Type::VEC4;
		else if ( kind == "colour" || kind == "color" ) type = n == 3 ? Type::VEC3 : Type::VEC4;
		else if ( kind == "list" ) type = first.is_string() ? Type::STRINGS : Type::NUMBERS;
		else if ( kind == "json" ) type = Type::JSON;
		else if ( kind == "entity" ) type = Type::ENTITY;
		else if ( !kind.empty() ) return false;
		else if ( fallback.is_boolean() ) type = Type::BOOL;
		else if ( fallback.is_number() ) type = Type::FLOAT;
		else if ( fallback.is_string() ) type = Type::STRING;
		else if ( fallback.is_array() && n > 0 ) {
			bool numbers = true, strings = true;
			for ( size_t i = 0; i < n; ++i ) { numbers = numbers && fallback[i].is_number(); strings = strings && fallback[i].is_string(); }
			type = numbers ? ( n == 2 ? Type::VEC2 : n == 3 ? Type::VEC3 : n == 4 ? Type::VEC4 : Type::NUMBERS ) : strings ? Type::STRINGS : Type::JSON;
		}
		else type = Type::JSON;
		return true;
	}
	// a declaration entry as a property: { default, description, kind =, min =, max =, among =, named =, was = } or a bare default; "" or why it failed
	limen::stl::string added( limen::property::Declared& building, const Entry& entry ) {
		const bool described = entry.value.get_type() == sol::type::table;
		const sol::table options = described ? entry.value.as<sol::table>() : sol::table();
		const sol::object value = described ? options.get<sol::object>( 1 ) : entry.value;
		const sol::object description = described ? options.get<sol::object>( 2 ) : sol::object();
		const sol::object kind = described ? options.get<sol::object>( "kind" ) : sol::object();
		const sol::object named = described ? options.get<sol::object>( "named" ) : sol::object();
		if ( description.valid() && description.get_type() != sol::type::lua_nil && description.get_type() != sol::type::string ) return FMT_FORMAT( "{}: its description is not a string", entry.name );
		if ( kind.valid() && kind.get_type() != sol::type::lua_nil && kind.get_type() != sol::type::string ) return FMT_FORMAT( "{}: its kind is not a string", entry.name );
		const auto fallback = value.valid() ? ext::lua::toJson( value ) : ext::json::Value();
		const bool isNamed = named.valid() && named.get_type() == sol::type::table;
		Type type;
		if ( isNamed ) type = Type::INT;
		else if ( !::kindOf( kind.valid() && kind.get_type() == sol::type::string ? kind.as<limen::stl::string>() : limen::stl::string(), fallback, type ) ) return FMT_FORMAT( "{}: no kind {}", entry.name, kind.as<limen::stl::string>() );
		if ( fallback.is_null() && type == Type::JSON && !( kind.valid() && kind.get_type() == sol::type::string ) ) return FMT_FORMAT( "{}: no default, and no kind said", entry.name );
		if ( building.table.properties.size() >= limen::property::SLOTS ) return FMT_FORMAT( "{}: more than {} properties", entry.name, limen::property::SLOTS );
		auto& property = building.add( building.table.name + "." + entry.name, description.valid() && description.get_type() == sol::type::string ? description.as<limen::stl::string>() : limen::stl::string(), type, fallback.is_null(), fallback );
		if ( !described ) return "";
		if ( const auto v = options.get<sol::object>( "min" ); v.get_type() == sol::type::number ) property.min( v.as<double>() );
		if ( const auto v = options.get<sol::object>( "max" ); v.get_type() == sol::type::number ) property.max( v.as<double>() );
		if ( const auto v = options.get<sol::object>( "among" ); v.get_type() == sol::type::table ) {
			const auto among = ext::lua::toJson( v );
			if ( !among.is_array() ) return FMT_FORMAT( "{}: what it is among is not a list", entry.name );
			property.among( among );
		}
		if ( isNamed ) { // sorted by number then name: a number reads back as its first name
			limen::stl::vector<std::pair<int64_t, limen::stl::string>> names;
			for ( const auto& [ k, n ] : named.as<sol::table>() ) {
				if ( k.get_type() != sol::type::string || n.get_type() != sol::type::number ) return FMT_FORMAT( "{}: its names are not name = number", entry.name );
				names.emplace_back( (int64_t) n.as<double>(), k.as<limen::stl::string>() );
			}
			std::sort( names.begin(), names.end() );
			if ( !names.empty() ) property.values = ext::json::array(); // (none named: null, any value; an empty list would be none)
			for ( const auto& [ number, name ] : names ) {
				property.names.push_back( { building.intern( name ), number } );
				property.values.emplace_back( name );
			}
		}
		if ( const auto v = options.get<sol::object>( "was" ); v.get_type() == sol::type::string ) property.was( v.as<limen::stl::string>().c_str() );
		else if ( v.get_type() == sol::type::table ) for ( const auto& [ _, older ] : v.as<sol::table>() ) if ( older.get_type() == sol::type::string ) property.was( older.as<limen::stl::string>().c_str() );
		// the files it names, as a C++ property's (limen::property::Property::files): true its strings, "keys" a table's keys, or a finder
		// function given the value, answering a file or a list of them
		if ( const auto v = options.get<sol::object>( "file" ); v.get_type() == sol::type::boolean ) { if ( v.as<bool>() ) property.file(); }
		else if ( v.get_type() == sol::type::string && v.as<limen::stl::string>() == "keys" ) property.file( limen::property::Property::KEYS );
		else if ( v.get_type() == sol::type::function ) property.file( ::finderOf( v.as<LUA_FUN>(), type, building.optional.back() != 0 ) );
		else if ( v.valid() && v.get_type() != sol::type::lua_nil ) return FMT_FORMAT( "{}: its file is not true, \"keys\" or a function", entry.name );
		return "";
	}
	limen::stl::string declaredFrom( const sol::table& declaration, limen::property::Declared& building ) {
		limen::stl::vector<Entry> entries;
		auto why = ::entriesOf( declaration, "", entries );
		if ( !why.empty() ) return why;
		std::sort( entries.begin(), entries.end(), []( const Entry& a, const Entry& b ) { return a.name < b.name; } );
		for ( const auto& entry : entries ) if ( !( why = ::added( building, entry ) ).empty() ) return why;
		return "";
	}
	// change callback: the script's function, given the relative name and value
	void tell( LUA_FUN function, limen::property::Values& values ) {
		values.changed = [function]( limen::Entity&, const limen::property::Values& values, const limen::property::Property& property ) {
			lua_State* L = function.lua_state();
			const auto& declared = *values.declared;
			::pushValue( L, declared, declared.indexOf( property ), values.object() );
			const auto value = sol::stack::pop<sol::object>( L );
			auto result = function( ::shortOf( declared, property ), value );
		#if LIMEN_LUA_PCALLS
			if ( !result.valid() ) {
				sol::error err = result;
				LIMEN_MSG_ERROR( "{}", err.what() );
			}
		#endif
		};
	}

	// a described struct's fields, typed by their codecs' kinds and widths (Codec::scalar, width)
	using Kind = limen::property::Kind;
	template<typename T> T loaded( const void* at ) { T v; std::memcpy( &v, at, sizeof v ); return v; }
	template<typename T> void stored( void* at, T v ) { std::memcpy( at, &v, sizeof v ); }
	// a number `width` bytes wide; unset (NaN) nil
	void pushNumber( lua_State* L, Kind kind, uint8_t width, const void* at ) {
		switch ( kind ) {
			case Kind::BOOL: lua_pushboolean( L, *(const bool*) at ); return;
			case Kind::FLOAT: {
				const double v = width == sizeof( double ) ? loaded<double>( at ) : (double) loaded<float>( at );
				if ( limen::property::isUnset( v ) ) lua_pushnil( L ); else lua_pushnumber( L, v );
			} return;
			case Kind::INT: lua_pushinteger( L, (lua_Integer) ( width == 1 ? loaded<int8_t>( at ) : width == 2 ? loaded<int16_t>( at ) : width == 4 ? loaded<int32_t>( at ) : loaded<int64_t>( at ) ) ); return;
			case Kind::UINT: lua_pushinteger( L, (lua_Integer) ( width == 1 ? loaded<uint8_t>( at ) : width == 2 ? loaded<uint16_t>( at ) : width == 4 ? loaded<uint32_t>( at ) : loaded<uint64_t>( at ) ) ); return;
			default: lua_pushnil( L ); return;
		}
	}
	// false: not a number nor a bool, left as it is
	bool toNumber( lua_State* L, int i, Kind kind, uint8_t width, void* at ) {
		const int type = lua_type( L, i );
		if ( type != LUA_TNUMBER && type != LUA_TBOOLEAN ) return false;
		const bool flag = type == LUA_TBOOLEAN && lua_toboolean( L, i );
		if ( kind == Kind::BOOL ) { *(bool*) at = type == LUA_TBOOLEAN ? flag : lua_tonumber( L, i ) != 0; return true; }
		if ( kind == Kind::FLOAT ) {
			const double v = type == LUA_TBOOLEAN ? (double) flag : (double) lua_tonumber( L, i );
			if ( width == sizeof( double ) ) stored<double>( at, v ); else stored<float>( at, (float) v );
			return true;
		}
		int64_t v = flag;
		if ( type == LUA_TNUMBER ) {
		#if LUA_VERSION_NUM >= 503
			v = lua_isinteger( L, i ) ? (int64_t) lua_tointeger( L, i ) : (int64_t) lua_tonumber( L, i ); // (an integer as one: a float's 24 bits would round one past 2^24)
		#else
			v = (int64_t) lua_tonumber( L, i );
		#endif
		}
		switch ( width ) { // (two's complement: an unsigned one's bits as the signed one's)
			case 1: stored<int8_t>( at, (int8_t) v ); break;
			case 2: stored<int16_t>( at, (int16_t) v ); break;
			case 4: stored<int32_t>( at, (int32_t) v ); break;
			default: stored<int64_t>( at, v ); break;
		}
		return true;
	}
	// vec3 and vec4 of floats as Vector3f and Vector4f, as a declared one's; another vector a table of numbers
	void pushVector( lua_State* L, const limen::property::Codec& codec, const void* at ) {
		const bool floats = codec.scalar == Kind::FLOAT && codec.width == sizeof( float );
		if ( floats && codec.components == 3 ) { push<pod::Vector3f>( L, *(const pod::Vector3f*) at ); return; }
		if ( floats && codec.components == 4 ) { push<pod::Vector4f>( L, *(const pod::Vector4f*) at ); return; }
		lua_createtable( L, codec.components, 0 );
		for ( int c = 0; c < codec.components; ++c ) { ::pushNumber( L, codec.scalar, codec.width, (const uint8_t*) at + c * codec.width ); lua_rawseti( L, -2, c + 1 ); }
	}
	void toVector( lua_State* L, int i, const limen::property::Codec& codec, void* at ) {
		const float* given = nullptr;
		if ( const auto* v = to<pod::Vector3f>( L, i ) ) given = &v->x;
		else if ( const auto* v = to<pod::Vector4f>( L, i ) ) given = &v->x;
		if ( given ) {
			const int n = to<pod::Vector3f>( L, i ) ? 3 : 4;
			for ( int c = 0; c < codec.components && c < n; ++c ) { lua_pushnumber( L, given[c] ); ::toNumber( L, -1, codec.scalar, codec.width, (uint8_t*) at + c * codec.width ); lua_pop( L, 1 ); }
			return;
		}
		if ( lua_type( L, i ) != LUA_TTABLE ) return;
		for ( int c = 0; c < codec.components; ++c ) { lua_rawgeti( L, i, c + 1 ); ::toNumber( L, -1, codec.scalar, codec.width, (uint8_t*) at + c * codec.width ); lua_pop( L, 1 ); }
	}
	// an entity as its Object; one gone nil, said (LU1)
	void pushEntity( lua_State* L, const pod::Resolvable<limen::Entity>& entity ) {
		limen::Entity* found = entity.uid ? limen::Entity::find( entity.uid ) : entity.pointer;
		if ( found ) { pushRef<limen::Entity>( L, found ); return; }
		if ( entity.uid ) LIMEN_MSG_ERROR( "entity {} is gone", entity.uid );
		lua_pushnil( L );
	}
	void toEntity( lua_State* L, int i, pod::Resolvable<limen::Entity>& entity ) {
		if ( auto* object = to<limen::Entity>( L, i ) ) { entity.uid = object->uid(); entity.pointer = object; }
		else if ( lua_type( L, i ) == LUA_TNUMBER ) { entity.uid = (size_t) lua_tonumber( L, i ); entity.pointer = NULL; }
	}
	void pushField( lua_State* L, const limen::property::Property& property, const void* object ) {
		const auto& codec = *property.codec;
		const void* at = property.in( object );
		if ( !property.names.empty() && ( codec.kind == Kind::INT || codec.kind == Kind::UINT ) && codec.width ) { // named: by name
			int64_t number = 0;
			switch ( codec.width ) { case 1: number = codec.kind == Kind::INT ? loaded<int8_t>( at ) : loaded<uint8_t>( at ); break; case 2: number = codec.kind == Kind::INT ? loaded<int16_t>( at ) : loaded<uint16_t>( at ); break; case 4: number = codec.kind == Kind::INT ? loaded<int32_t>( at ) : loaded<uint32_t>( at ); break; default: number = loaded<int64_t>( at ); break; }
			for ( const auto& n : property.names ) if ( n.value == number ) { lua_pushstring( L, n.name ); return; }
		}
		switch ( codec.kind ) {
			case Kind::BOOL: case Kind::INT: case Kind::UINT: case Kind::FLOAT: if ( codec.width ) { ::pushNumber( L, codec.scalar, codec.width, at ); return; } break;
			case Kind::STRING: ::pushOf( L, *(const limen::stl::string*) at ); return;
			case Kind::VECTOR: if ( codec.width ) { ::pushVector( L, codec, at ); return; } break;
			case Kind::ENTITY: ::pushEntity( L, *(const pod::Resolvable<limen::Entity>*) at ); return;
			default: break;
		}
		::pushOf( L, limen::property::write( property, object ) );
	}
	void readField( lua_State* L, int i, const limen::property::Property& property, void* object ) {
		const auto& codec = *property.codec;
		void* at = property.in( object );
		if ( lua_type( L, i ) == LUA_TSTRING && !property.names.empty() ) { // named: by name
			ext::json::Value name; name = limen::stl::string( lua_tostring( L, i ) );
			limen::property::read( property, object, name );
			return;
		}
		switch ( codec.kind ) {
			case Kind::BOOL: case Kind::INT: case Kind::UINT: case Kind::FLOAT: if ( codec.width ) { ::toNumber( L, i, codec.scalar, codec.width, at ); return; } break;
			case Kind::STRING: if ( lua_type( L, i ) == LUA_TSTRING ) { size_t n = 0; const char* s = lua_tolstring( L, i, &n ); *(limen::stl::string*) at = limen::stl::string( s, n ); } return;
			case Kind::VECTOR: if ( codec.width ) { ::toVector( L, i, codec, at ); return; } break;
			case Kind::ENTITY: ::toEntity( L, i, *(pod::Resolvable<limen::Entity>*) at ); return;
			default: break;
		}
		ext::json::Value value;
		if ( ::jsonOf( L, i, value ) ) limen::property::read( property, object, value );
	}

	static limen::init::Registration nativeProperties( []{
		ext::lua::onInitialization( []{
			Class<View>( ext::lua::state.lua_state(), "Properties" )
				.meta( "__index", &::viewIndex )
				.meta( "__newindex", &::viewNewIndex )
				.meta( "__tostring", &::viewString )
				.done();
		} );
	} );
}

int ext::lua::properties( lua_State* L ) {
	limen::Object& self = check<limen::Object>( L, 1 );
	luaL_checkstring( L, 2 );
	const bool declaring = lua_type( L, 3 ) == LUA_TTABLE;
	if ( !declaring && !lua_isnoneornil( L, 3 ) ) return luaL_error( L, "properties( name, declaration, changed ): a declaration is a table" );
	const limen::property::Declared* declared = nullptr;
	void* object = nullptr;
	bool failed = false;
	{ // scoped: luaL_error longjmps past C++ destructors
		const limen::stl::string name = lua_tostring( L, 2 );
		if ( !declaring ) {
			auto* declarations = limen::property::declarationsOf( self );
			auto* values = declarations ? declarations->find( name ) : nullptr;
			if ( values ) { declared = values->declared; object = values->object(); }
		} else {
			// one per script: keyed by its chunk name and the table name
			lua_Debug ar;
			limen::stl::string source;
			if ( lua_getstack( L, 1, &ar ) && lua_getinfo( L, "S", &ar ) && ar.source ) source = ar.source;
			const auto key = source + "#" + name;
			limen::stl::string why;
			declared = limen::property::declared( key );
			if ( !declared ) {
				limen::property::Declared building;
				building.table.name = name;
				why = ::declaredFrom( sol::table( L, 3 ), building );
				if ( why.empty() ) declared = limen::property::declare( key, std::move( building ), &why );
			}
			if ( declared ) {
				auto& values = limen::property::attach( self, *declared );
				if ( lua_type( L, 4 ) == LUA_TFUNCTION ) ::tell( LUA_FUN( L, 4 ), values );
				object = values.object();
			} else {
				why = FMT_FORMAT( "properties {}: {}", name, why );
				lua_pushlstring( L, why.data(), why.size() );
				failed = true;
			}
		}
	}
	if ( failed ) return luaL_error( L, "%s", lua_tostring( L, -1 ) );
	if ( !declared ) { lua_pushnil( L ); return 1; }
	push<View>( L, View{ &self, declared, object, ::namesOf( L, *declared ) } );
	return 1;
}

void ext::lua::pushDescribed( lua_State* L, const limen::property::Table& table, const void* object ) {
	lua_createtable( L, 0, (int) table.properties.size() );
	const int root = lua_gettop( L );
	for ( const auto& property : table.properties ) {
		if ( property.path.empty() ) continue;
		lua_pushvalue( L, root );
		for ( size_t k = 0; k + 1 < property.path.size(); ++k ) { // its groups, made as they are first met
			const auto& key = property.path[k];
			lua_pushlstring( L, key.data(), key.size() );
			lua_rawget( L, -2 );
			if ( lua_type( L, -1 ) != LUA_TTABLE ) {
				lua_pop( L, 1 );
				lua_newtable( L );
				lua_pushlstring( L, key.data(), key.size() );
				lua_pushvalue( L, -2 );
				lua_rawset( L, -4 );
			}
			lua_remove( L, -2 );
		}
		const auto& key = property.path.back();
		lua_pushlstring( L, key.data(), key.size() );
		::pushField( L, property, object );
		lua_rawset( L, -3 );
		lua_pop( L, 1 );
	}
}
void ext::lua::fromTable( const limen::property::Table& table, void* object, const sol::table& from ) {
	lua_State* L = from.lua_state();
	from.push();
	const int root = lua_gettop( L );
	for ( const auto& property : table.properties ) {
		lua_pushvalue( L, root );
		bool reached = true;
		for ( const auto& key : property.path ) {
			if ( lua_type( L, -1 ) != LUA_TTABLE ) { reached = false; break; }
			lua_pushlstring( L, key.data(), key.size() );
			lua_rawget( L, -2 );
			lua_remove( L, -2 );
		}
		if ( reached && !lua_isnil( L, -1 ) ) ::readField( L, lua_gettop( L ), property, object );
		lua_pop( L, 1 );
	}
	lua_settop( L, root - 1 );
}
#endif
