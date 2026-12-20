#include <uf/engine/property/declared.h>
#include <uf/engine/description/description.h>
#include <uf/engine/object/object.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#if UF_USE_LUA
#include <uf/ext/lua/lua.h>
#endif

namespace {
	using Type = uf::property::Type;
	ext::json::Value json( const char* text ) { ext::json::Value v; ext::json::decode( v, uf::stl::string( text ) ); return v; }
	// a door's, as a script would say it: kept for good (as a script's are)
	const uf::property::Declared& doorTable() {
		static const uf::property::Declared* kept = []{
			uf::property::Declared made;
			made.table.name = "door";
			made.add( "door.speed", "how fast it moves", Type::FLOAT, false, json( "100" ) ).min( 0 );
			made.add( "door.mode", "how it moves", Type::STRING, false, json( "\"slide\"" ) ).among( { "slide", "rotate" } );
			made.add( "door.axis", "what it turns about (none: it slides)", Type::VEC3, true, ext::json::Value() );
			made.add( "door.kind", "what it is", Type::INT, false, json( "\"brush\"" ) ).named( { { "brush", 1 }, { "model", 2 } } );
			made.add( "door.sounds.move", "what it plays", Type::STRING, false, json( "\"doors/default_move.wav\"" ) ).was( "valve.noise1" );
			made.add( "door.stops", "where it stops", Type::NUMBERS, false, json( "[ 0, 0.5, 1 ]" ) );
			return uf::property::declare( "test://declared_tests#door", std::move( made ) );
		}();
		return *kept;
	}
	uf::stl::string text( const ext::json::Value& v ) { return v.as<uf::stl::string>( "" ); }
}

// a declared table's values are typed slots, its defaults as said; a set is checked as any table's, a save writes what differs (`test PropertyDeclared`)
TEST(PropertyDeclared_ItsValuesAreItsTypesInSlotsAndASetIsChecked, {
	const auto& door = doorTable();
	const auto& table = door.table;
	uf::property::Values values( door, &door.defaults );
	void* object = values.object();
	EXPECT_FLOAT_EQ( uf::property::get( table, object, "door.speed" ).as<double>( 0.0 ), 100.0 );
	EXPECT_EQ( text( uf::property::get( table, object, "door.mode" ) ), uf::stl::string( "slide" ) );
	EXPECT_TRUE( uf::property::get( table, object, "door.axis" ).is_null() ); // (not said)
	EXPECT_EQ( text( uf::property::get( table, object, "door.kind" ) ), uf::stl::string( "brush" ) );
	EXPECT_EQ( *(const int64_t*) table.find( "door.kind" )->in( object ), (int64_t) 1 );
	EXPECT_EQ( uf::property::get( table, object, "door.stops" ).size(), (size_t) 3 );
	for ( const auto& property : table.properties ) EXPECT_TRUE( uf::property::isDefault( table, object, property ) );

	EXPECT_FALSE( uf::property::set( table, object, "door.speed", json( "-1" ) ).empty() );
	EXPECT_FALSE( uf::property::set( table, object, "door.speed", json( "\"fast\"" ) ).empty() );
	EXPECT_FALSE( uf::property::set( table, object, "door.mode", json( "\"spin\"" ) ).empty() );
	EXPECT_FALSE( uf::property::set( table, object, "door.kind", json( "\"train\"" ) ).empty() );
	EXPECT_EQ( uf::property::set( table, object, "door.axis", json( "[ 0, 1, 0 ]" ) ), uf::stl::string( "" ) );
	const auto& axis = *(const uf::property::Optional<pod::Vector3f>*) table.find( "door.axis" )->in( object );
	EXPECT_TRUE( axis.set ); EXPECT_FLOAT_EQ( axis.value.y, 1.0f );
	EXPECT_FALSE( uf::property::isDefault( table, object, *table.find( "door.axis" ) ) );
	EXPECT_EQ( uf::property::set( table, object, "door.axis", ext::json::Value() ), uf::stl::string( "" ) ); // (null: its default, nothing)
	EXPECT_FALSE( axis.set );
	EXPECT_EQ( uf::property::set( table, object, "door.kind", json( "\"model\"" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::property::set( table, object, "door.speed", json( "5" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::property::set( table, object, "valve.noise1", json( "\"doors/x.wav\"" ) ), uf::stl::string( "" ) ); // (by a name it was)

	ext::json::Value saved = json( R"({ "valve": { "noise1": "old.wav", "classname": "func_door" } })" );
	uf::property::save( table, object, saved );
	EXPECT_FLOAT_EQ( saved["door"]["speed"].as<double>( 0.0 ), 5.0 );
	EXPECT_EQ( text( saved["door"]["kind"] ), uf::stl::string( "model" ) );
	EXPECT_EQ( text( saved["door"]["sounds"]["move"] ), uf::stl::string( "doors/x.wav" ) );
	EXPECT_FALSE( saved["door"].contains( "mode" ) ); EXPECT_FALSE( saved["door"].contains( "axis" ) ); EXPECT_FALSE( saved["door"].contains( "stops" ) );
	EXPECT_FALSE( saved["valve"].contains( "noise1" ) ); // (said by its own name now)
	EXPECT_EQ( text( saved["valve"]["classname"] ), uf::stl::string( "func_door" ) );

	uf::property::Values copied = values; // (its own slots)
	EXPECT_EQ( uf::property::set( table, copied.object(), "door.speed", json( "7" ) ), uf::stl::string( "" ) );
	EXPECT_FLOAT_EQ( uf::property::get( table, object, "door.speed" ).as<double>( 0.0 ), 5.0 );
	EXPECT_TRUE( uf::property::declare( "test://declared_tests#door", uf::property::Declared() ) == &door ); // (one a key)
})

// an entity's are read from its description (a name it was too), bound as any table (of, find, get, set), and told of a change (`test PropertyDeclared`)
TEST(PropertyDeclared_AnEntitysAreReadFromItsDescriptionAndBoundAsAnyTable, {
	const auto& door = doorTable();
	uf::Object entity;
	entity.setUid();
	uf::description::describe( entity, json( R"({ "door": { "speed": 5, "axis": [ 0, 0, 1 ] }, "valve": { "noise1": "doors/x.wav" } })" ) );
	auto& values = uf::property::attach( entity, door );
	EXPECT_TRUE( &uf::property::attach( entity, door ) == &values ); // (once)
	EXPECT_FLOAT_EQ( uf::property::get( entity, "door.speed" ).as<double>( 0.0 ), 5.0 );
	EXPECT_EQ( text( uf::property::get( entity, "door.sounds.move" ) ), uf::stl::string( "doors/x.wav" ) );
	EXPECT_FLOAT_EQ( uf::property::get( entity, "door.axis" )[2].as<float>( 0.0f ), 1.0f );
	EXPECT_EQ( text( uf::property::get( entity, "door.mode" ) ), uf::stl::string( "slide" ) );
	bool listed = false;
	for ( const auto& bound : uf::property::of( entity ) ) listed = listed || ( bound.binding == &door.binding && bound.object == values.object() );
	EXPECT_TRUE( listed );
	EXPECT_TRUE( uf::property::find( entity, "valve.noise1" ).property == door.table.find( "door.sounds.move" ) );

	uf::stl::vector<uf::stl::string> told;
	values.changed = [&]( uf::Entity& e, const uf::property::Values& v, const uf::property::Property& property ) { if ( &e == &entity && &v == &values ) told.emplace_back( property.name ); };
	EXPECT_EQ( uf::property::set( entity, "door.speed", json( "9" ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( uf::property::set( entity, "door.speed", json( "-9" ) ).empty() );
	EXPECT_EQ( told.size(), (size_t) 1 ); EXPECT_TRUE( !told.empty() && told[0] == "door.speed" );

	EXPECT_FALSE( uf::property::get( entity, "door.speed" ).is_null() ); // (what it holds is its values: no JSON of it is kept)
	EXPECT_FALSE( entity.hasComponent<uf::Serializer>() );
})

#if UF_USE_LUA
// a script says its own (once a script: another entity's are of the same table), reads them typed, sets them checked, and is told of a change made
// anywhere (`test PropertyDeclared`)
TEST(PropertyDeclared_AScriptSaysItsOwnAndReadsAndSetsThem, {
	if ( !ext::lua::enabled ) return;
	auto& lua = ext::lua::state;
	const char* script = R"(
		told = {}
		props = ent:properties( "lamp", {
			power = { 1.0, "how bright", min = 0 },
			on = { false, "it is lit", was = "old.on" },
			tint = { { 1, 1, 1 }, "its colour" },
			kind = { "point", "what it is", named = { point = 1, spot = 2 } },
			parts = { label = { "lamp", "its name" }, size = { nil, "how big", kind = "float" } },
			count = { 2, "how many", kind = "int" },
		}, function( name, value ) told[#told + 1] = name; told[name] = value end )
		return props.power, props.on, props.tint.y, props.kind, props.parts.label, props.parts.size, props.count
	)";
	uf::Object entity;
	entity.setUid();
	uf::description::describe( entity, json( R"({ "lamp": { "power": 5, "tint": [ 1, 0.5, 0.25 ] }, "old": { "on": true } })" ) );
	sol::environment env( lua, sol::create, lua.globals() );
	env["ent"] = &entity;
	auto result = lua.safe_script( script, env, sol::script_pass_on_error, "@declared_tests.lua" );
	EXPECT_TRUE( result.valid() );
	if ( !result.valid() ) { sol::error err = result; UF_MSG_ERROR( "{}", err.what() ); return; }
	EXPECT_FLOAT_EQ( result.get<double>( 0 ), 5.0 );
	EXPECT_TRUE( result.get<bool>( 1 ) ); // (old.on)
	EXPECT_FLOAT_EQ( result.get<double>( 2 ), 0.5 );
	EXPECT_EQ( result.get<uf::stl::string>( 3 ), uf::stl::string( "point" ) );
	EXPECT_EQ( result.get<uf::stl::string>( 4 ), uf::stl::string( "lamp" ) );
	EXPECT_TRUE( result.get<sol::object>( 5 ).get_type() == sol::type::lua_nil );
	EXPECT_FLOAT_EQ( result.get<double>( 6 ), 2.0 );

	// set anywhere: the script is told
	EXPECT_EQ( uf::property::set( entity, "lamp.power", json( "7" ) ), uf::stl::string( "" ) );
	result = lua.safe_script( "return props.power, told[1], told.power", env, sol::script_pass_on_error );
	EXPECT_TRUE( result.valid() && result.get<double>( 0 ) == 7.0 && result.get<uf::stl::string>( 1 ) == "power" && result.get<double>( 2 ) == 7.0 );
	// set by the script: checked, then told
	result = lua.safe_script( R"(
		props.parts.size = 2
		props.kind = "spot"
		props.tint = Vector3f( 0, 1, 0 )
		local bad = pcall( function() props.power = -1 end )
		local none = pcall( function() props.nothing = 1 end )
		local wrong = pcall( function() props.on = "yes" end )
		return props.parts.size, told[2], bad or none or wrong, props.power, ent:properties( "lamp" ).kind, ent:properties( "nothing" )
	)", env, sol::script_pass_on_error );
	EXPECT_TRUE( result.valid() );
	if ( result.valid() ) {
		EXPECT_FLOAT_EQ( result.get<double>( 0 ), 2.0 );
		EXPECT_EQ( result.get<uf::stl::string>( 1 ), uf::stl::string( "parts.size" ) );
		EXPECT_FALSE( result.get<bool>( 2 ) );
		EXPECT_FLOAT_EQ( result.get<double>( 3 ), 7.0 );
		EXPECT_EQ( result.get<uf::stl::string>( 4 ), uf::stl::string( "spot" ) );
		EXPECT_TRUE( result.get<sol::object>( 5 ).get_type() == sol::type::lua_nil );
	}
	EXPECT_FLOAT_EQ( uf::property::get( entity, "lamp.parts.size" ).as<double>( 0.0 ), 2.0 );
	EXPECT_EQ( uf::property::get( entity, "lamp.kind" ).as<uf::stl::string>( "" ), uf::stl::string( "spot" ) );
	EXPECT_FLOAT_EQ( uf::property::get( entity, "lamp.tint" )[1].as<float>( 0.0f ), 1.0f );

	// another entity running it: the same table, its own values
	uf::Object other;
	other.setUid();
	sol::environment otherEnv( lua, sol::create, lua.globals() );
	otherEnv["ent"] = &other;
	result = lua.safe_script( script, otherEnv, sol::script_pass_on_error, "@declared_tests.lua" );
	EXPECT_TRUE( result.valid() && result.get<double>( 0 ) == 1.0 );
	const auto mine = uf::property::find( entity, "lamp.power" ), theirs = uf::property::find( other, "lamp.power" );
	EXPECT_TRUE( mine.binding && mine.binding == theirs.binding && mine.object != theirs.object );
	// a declaration that is not one says why
	result = lua.safe_script( "return pcall( function() ent:properties( 'broken', { speed = { 'fast', 'how fast', kind = 'float' } } ) end )", otherEnv, sol::script_pass_on_error, "@declared_tests.lua" );
	EXPECT_TRUE( result.valid() && !result.get<bool>( 0 ) );
})
#endif
