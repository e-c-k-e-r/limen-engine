#include <limen/ext/lua/record.h>

#if LIMEN_USE_LUA
#include <limen/engine/entity/entity.h>
#include <cmath>

namespace {
	enum : uint8_t { NIL = 0, FALSE_ = 1, TRUE_ = 2, INTEGER = 3, NUMBER = 4, STRING = 5, TABLE = 6, ARRAY = 7, ENTITY = 8 };
	// an Object's entity, null for any other value
	limen::Entity* entityOf( const sol::object& value ) {
		lua_State* L = value.lua_state();
		value.push( L );
		auto* entity = ext::lua::native::to<limen::Entity>( L, -1 );
		lua_pop( L, 1 );
		return entity;
	}
}

bool ext::lua::pack( const sol::object& value, limen::record::Writer& writer, int depth ) {
	switch ( value.get_type() ) {
		case sol::type::none:
		case sol::type::lua_nil:
			writer.u8( NIL ); return true;
		case sol::type::boolean:
			writer.u8( value.as<bool>() ? TRUE_ : FALSE_ ); return true;
		case sol::type::number: {
			const double number = value.as<double>();
			double whole = 0.0;
			if ( std::modf( number, &whole ) == 0.0 && std::fabs( number ) < 9.0e15 ) { writer.u8( INTEGER ); writer.zigzag( (int64_t) number ); }
			else { writer.u8( NUMBER ); writer.f64( number ); }
			return true;
		}
		case sol::type::string:
			writer.u8( STRING ); writer.string( value.as<std::string>() ); return true;
		case sol::type::table: {
			if ( depth <= 0 ) return false;
			sol::table table = value.as<sol::table>();
			size_t count = 0;
			table.for_each( [&]( const sol::object&, const sol::object& ) { ++count; } );
			if ( count > 0 && table.size() == count ) {
				writer.u8( ARRAY ); writer.varint( count );
				for ( size_t i = 1; i <= count; ++i ) if ( !pack( table.get<sol::object>( i ), writer, depth - 1 ) ) return false;
				return true;
			}
			writer.u8( TABLE ); writer.varint( count );
			bool good = true;
			table.for_each( [&]( const sol::object& key, const sol::object& entry ) {
				if ( !good ) return;
				if ( key.get_type() != sol::type::string && key.get_type() != sol::type::number ) { good = false; return; }
				good = pack( key, writer, depth - 1 ) && pack( entry, writer, depth - 1 );
			});
			return good;
		}
		// an Object: its entity by persistent ID (one with none is said in the writer's references)
		case sol::type::userdata: {
			auto* entity = ::entityOf( value );
			if ( !entity ) return false;
			writer.u8( ENTITY ); writer.entity( entity->uid() );
			return true;
		}
		default:
			return false;
	}
}

sol::object ext::lua::unpack( limen::record::Reader& reader, sol::state_view state, int depth ) {
	const uint8_t tag = reader.u8();
	if ( !reader.ok() ) return sol::make_object( state, sol::lua_nil );
	switch ( tag ) {
		case NIL: return sol::make_object( state, sol::lua_nil );
		case FALSE_: return sol::make_object( state, false );
		case TRUE_: return sol::make_object( state, true );
		case INTEGER: return sol::make_object( state, (double) reader.zigzag() );
		case NUMBER: return sol::make_object( state, reader.f64() );
		case STRING: return sol::make_object( state, std::string( reader.string() ) );
		case ARRAY: case TABLE: {
			if ( depth <= 0 ) return sol::make_object( state, sol::lua_nil );
			sol::table table = state.create_table();
			const uint64_t count = reader.varint();
			for ( uint64_t i = 0; i < count && reader.ok(); ++i ) {
				if ( tag == ARRAY ) table[i + 1] = unpack( reader, state, depth - 1 );
				else {
					sol::object key = unpack( reader, state, depth - 1 );
					table[key] = unpack( reader, state, depth - 1 );
				}
			}
			if ( !reader.ok() ) return sol::make_object( state, sol::lua_nil ); // cut short: nothing, not part of a table
			return table;
		}
		case ENTITY: {
			auto* entity = limen::Entity::find( reader.entity() );
			return entity ? sol::make_object( state, entity ) : sol::make_object( state, sol::lua_nil );
		}
		default: return sol::make_object( state, sol::lua_nil );
	}
}
#endif
