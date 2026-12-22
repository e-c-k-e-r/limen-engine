#include <limen/engine/property/declared.h>
#include <limen/engine/description/description.h>
#include <limen/engine/object/object.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/tests/tests.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#endif

namespace {
	using Type = limen::property::Type;
	ext::json::Value json( const char* text ) { ext::json::Value v; ext::json::decode( v, limen::stl::string( text ) ); return v; }
	// a door table as a script would declare it, interned for good like a script's
	const limen::property::Declared& doorTable() {
		static const limen::property::Declared* door = []{
			limen::property::Declared declaration;
			declaration.table.name = "door";
			declaration.add( "door.speed", "how fast it moves", Type::FLOAT, false, json( "100" ) ).min( 0 );
			declaration.add( "door.mode", "how it moves", Type::STRING, false, json( "\"slide\"" ) ).among( { "slide", "rotate" } );
			declaration.add( "door.axis", "what it turns about (none: it slides)", Type::VEC3, true, ext::json::Value() );
			declaration.add( "door.kind", "what it is", Type::INT, false, json( "\"brush\"" ) ).named( { { "brush", 1 }, { "model", 2 } } );
			declaration.add( "door.sounds.move", "what it plays", Type::STRING, false, json( "\"doors/default_move.wav\"" ) ).was( "valve.noise1" );
			declaration.add( "door.stops", "where it stops", Type::NUMBERS, false, json( "[ 0, 0.5, 1 ]" ) );
			return limen::property::declare( "test://declared_tests#door", std::move( declaration ) );
		}();
		return *door;
	}
	limen::stl::string text( const ext::json::Value& v ) { return v.as<limen::stl::string>( "" ); }
}

// a declared table's values are typed slots holding the declared defaults; a set is checked as any table's, a save writes what differs
TEST(PropertyDeclared_ItsValuesAreItsTypesInSlotsAndASetIsChecked, {
	const auto& door = doorTable();
	const auto& table = door.table;
	limen::property::Values values( door, &door.defaults );
	void* object = values.object();
	EXPECT_FLOAT_EQ( limen::property::get( table, object, "door.speed" ).as<double>( 0.0 ), 100.0 );
	EXPECT_EQ( text( limen::property::get( table, object, "door.mode" ) ), limen::stl::string( "slide" ) );
	EXPECT_TRUE( limen::property::get( table, object, "door.axis" ).is_null() ); // no default: unset
	EXPECT_EQ( text( limen::property::get( table, object, "door.kind" ) ), limen::stl::string( "brush" ) );
	EXPECT_EQ( *(const int64_t*) table.find( "door.kind" )->in( object ), (int64_t) 1 );
	EXPECT_EQ( limen::property::get( table, object, "door.stops" ).size(), (size_t) 3 );
	for ( const auto& property : table.properties ) EXPECT_TRUE( limen::property::isDefault( table, object, property ) );

	EXPECT_FALSE( limen::property::set( table, object, "door.speed", json( "-1" ) ).empty() );
	EXPECT_FALSE( limen::property::set( table, object, "door.speed", json( "\"fast\"" ) ).empty() );
	EXPECT_FALSE( limen::property::set( table, object, "door.mode", json( "\"spin\"" ) ).empty() );
	EXPECT_FALSE( limen::property::set( table, object, "door.kind", json( "\"train\"" ) ).empty() );
	EXPECT_EQ( limen::property::set( table, object, "door.axis", json( "[ 0, 1, 0 ]" ) ), limen::stl::string( "" ) );
	const auto& axis = *(const limen::property::Optional<pod::Vector3f>*) table.find( "door.axis" )->in( object );
	EXPECT_TRUE( axis.set ); EXPECT_FLOAT_EQ( axis.value.y, 1.0f );
	EXPECT_FALSE( limen::property::isDefault( table, object, *table.find( "door.axis" ) ) );
	EXPECT_EQ( limen::property::set( table, object, "door.axis", ext::json::Value() ), limen::stl::string( "" ) ); // null: its default, unset
	EXPECT_FALSE( axis.set );
	EXPECT_EQ( limen::property::set( table, object, "door.kind", json( "\"model\"" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( limen::property::set( table, object, "door.speed", json( "5" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( limen::property::set( table, object, "valve.noise1", json( "\"doors/x.wav\"" ) ), limen::stl::string( "" ) ); // by a former name

	ext::json::Value saved = json( R"({ "valve": { "noise1": "old.wav", "classname": "func_door" } })" );
	limen::property::save( table, object, saved );
	EXPECT_FLOAT_EQ( saved["door"]["speed"].as<double>( 0.0 ), 5.0 );
	EXPECT_EQ( text( saved["door"]["kind"] ), limen::stl::string( "model" ) );
	EXPECT_EQ( text( saved["door"]["sounds"]["move"] ), limen::stl::string( "doors/x.wav" ) );
	EXPECT_FALSE( saved["door"].contains( "mode" ) ); EXPECT_FALSE( saved["door"].contains( "axis" ) ); EXPECT_FALSE( saved["door"].contains( "stops" ) );
	EXPECT_FALSE( saved["valve"].contains( "noise1" ) ); // written under its own name now
	EXPECT_EQ( text( saved["valve"]["classname"] ), limen::stl::string( "func_door" ) );

	limen::property::Values copied = values; // its own slots
	EXPECT_EQ( limen::property::set( table, copied.object(), "door.speed", json( "7" ) ), limen::stl::string( "" ) );
	EXPECT_FLOAT_EQ( limen::property::get( table, object, "door.speed" ).as<double>( 0.0 ), 5.0 );
	EXPECT_TRUE( limen::property::declare( "test://declared_tests#door", limen::property::Declared() ) == &door ); // one per key
})

// an entity's values are read from its description, former names too, bound as any table for of, find, get and set, and report changes
TEST(PropertyDeclared_AnEntitysAreReadFromItsDescriptionAndBoundAsAnyTable, {
	const auto& door = doorTable();
	limen::Object entity;
	entity.setUid();
	limen::description::describe( entity, json( R"({ "door": { "speed": 5, "axis": [ 0, 0, 1 ] }, "valve": { "noise1": "doors/x.wav" } })" ) );
	auto& values = limen::property::attach( entity, door );
	EXPECT_TRUE( &limen::property::attach( entity, door ) == &values ); // once
	EXPECT_FLOAT_EQ( limen::property::get( entity, "door.speed" ).as<double>( 0.0 ), 5.0 );
	EXPECT_EQ( text( limen::property::get( entity, "door.sounds.move" ) ), limen::stl::string( "doors/x.wav" ) );
	EXPECT_FLOAT_EQ( limen::property::get( entity, "door.axis" )[2].as<float>( 0.0f ), 1.0f );
	EXPECT_EQ( text( limen::property::get( entity, "door.mode" ) ), limen::stl::string( "slide" ) );
	bool listed = false;
	for ( const auto& bound : limen::property::of( entity ) ) listed = listed || ( bound.binding == &door.binding && bound.object == values.object() );
	EXPECT_TRUE( listed );
	EXPECT_TRUE( limen::property::find( entity, "valve.noise1" ).property == door.table.find( "door.sounds.move" ) );

	limen::stl::vector<limen::stl::string> told;
	values.changed = [&]( limen::Entity& e, const limen::property::Values& v, const limen::property::Property& property ) { if ( &e == &entity && &v == &values ) told.emplace_back( property.name ); };
	EXPECT_EQ( limen::property::set( entity, "door.speed", json( "9" ) ), limen::stl::string( "" ) );
	EXPECT_FALSE( limen::property::set( entity, "door.speed", json( "-9" ) ).empty() );
	EXPECT_EQ( told.size(), (size_t) 1 ); EXPECT_TRUE( !told.empty() && told[0] == "door.speed" );

	EXPECT_FALSE( limen::property::get( entity, "door.speed" ).is_null() ); // held as values, no JSON copy
	EXPECT_FALSE( entity.hasComponent<limen::Serializer>() );
})

#if LIMEN_USE_LUA
// a script declares its own table once, shared by every entity running it, reads values typed, sets them checked, and hears of changes from anywhere
TEST(PropertyDeclared_AScriptDeclaresItsOwnAndReadsAndSetsThem, {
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
	limen::Object entity;
	entity.setUid();
	limen::description::describe( entity, json( R"({ "lamp": { "power": 5, "tint": [ 1, 0.5, 0.25 ] }, "old": { "on": true } })" ) );
	sol::environment env( lua, sol::create, lua.globals() );
	env["ent"] = &entity;
	auto result = lua.safe_script( script, env, sol::script_pass_on_error, "@declared_tests.lua" );
	EXPECT_TRUE( result.valid() );
	if ( !result.valid() ) { sol::error err = result; LIMEN_MSG_ERROR( "{}", err.what() ); return; }
	EXPECT_FLOAT_EQ( result.get<double>( 0 ), 5.0 );
	EXPECT_TRUE( result.get<bool>( 1 ) ); // old.on
	EXPECT_FLOAT_EQ( result.get<double>( 2 ), 0.5 );
	EXPECT_EQ( result.get<limen::stl::string>( 3 ), limen::stl::string( "point" ) );
	EXPECT_EQ( result.get<limen::stl::string>( 4 ), limen::stl::string( "lamp" ) );
	EXPECT_TRUE( result.get<sol::object>( 5 ).get_type() == sol::type::lua_nil );
	EXPECT_FLOAT_EQ( result.get<double>( 6 ), 2.0 );

	// set anywhere: the script is told
	EXPECT_EQ( limen::property::set( entity, "lamp.power", json( "7" ) ), limen::stl::string( "" ) );
	result = lua.safe_script( "return props.power, told[1], told.power", env, sol::script_pass_on_error );
	EXPECT_TRUE( result.valid() && result.get<double>( 0 ) == 7.0 && result.get<limen::stl::string>( 1 ) == "power" && result.get<double>( 2 ) == 7.0 );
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
		EXPECT_EQ( result.get<limen::stl::string>( 1 ), limen::stl::string( "parts.size" ) );
		EXPECT_FALSE( result.get<bool>( 2 ) );
		EXPECT_FLOAT_EQ( result.get<double>( 3 ), 7.0 );
		EXPECT_EQ( result.get<limen::stl::string>( 4 ), limen::stl::string( "spot" ) );
		EXPECT_TRUE( result.get<sol::object>( 5 ).get_type() == sol::type::lua_nil );
	}
	EXPECT_FLOAT_EQ( limen::property::get( entity, "lamp.parts.size" ).as<double>( 0.0 ), 2.0 );
	EXPECT_EQ( limen::property::get( entity, "lamp.kind" ).as<limen::stl::string>( "" ), limen::stl::string( "spot" ) );
	EXPECT_FLOAT_EQ( limen::property::get( entity, "lamp.tint" )[1].as<float>( 0.0f ), 1.0f );

	// another entity running it: the same table, its own values
	limen::Object other;
	other.setUid();
	sol::environment otherEnv( lua, sol::create, lua.globals() );
	otherEnv["ent"] = &other;
	result = lua.safe_script( script, otherEnv, sol::script_pass_on_error, "@declared_tests.lua" );
	EXPECT_TRUE( result.valid() && result.get<double>( 0 ) == 1.0 );
	const auto mine = limen::property::find( entity, "lamp.power" ), theirs = limen::property::find( other, "lamp.power" );
	EXPECT_TRUE( mine.binding && mine.binding == theirs.binding && mine.object != theirs.object );
	// an invalid declaration raises an error
	result = lua.safe_script( "return pcall( function() ent:properties( 'broken', { speed = { 'fast', 'how fast', kind = 'float' } } ) end )", otherEnv, sol::script_pass_on_error, "@declared_tests.lua" );
	EXPECT_TRUE( result.valid() && !result.get<bool>( 0 ) );
})

// an entity property: its script's Object, nil for none, set to an Object or nil and nothing else; its JSON the entity's uid, as any entity's
// (a record names it by its persistent ID)
TEST(PropertyDeclared_AnEntityPropertyIsAnObjectToItsScript, {
	if ( !ext::lua::enabled ) return;
	auto& lua = ext::lua::state;
	limen::Object entity, target;
	entity.setUid(); target.setUid();
	sol::environment env( lua, sol::create, lua.globals() );
	env["ent"] = &entity;
	env["target"] = &target;
	auto result = lua.safe_script( R"(
		local aim = ent:properties( "zzaim", { at = { nil, "what it aims at", kind = "entity" } } )
		local before = aim.at
		aim.at = target
		local same, uid = aim.at == target, aim.at:uid()
		local wrong = pcall( function() aim.at = 5 end )
		return before, same, uid, wrong
	)", env, sol::script_pass_on_error, "@declared_tests.lua" );
	EXPECT_TRUE( result.valid() );
	if ( !result.valid() ) { sol::error err = result; LIMEN_MSG_ERROR( "{}", err.what() ); return; }
	EXPECT_TRUE( result.get<sol::object>( 0 ).get_type() == sol::type::lua_nil );
	EXPECT_TRUE( result.get<bool>( 1 ) );
	EXPECT_TRUE( (size_t) result.get<double>( 2 ) == target.uid() );
	EXPECT_FALSE( result.get<bool>( 3 ) );
	EXPECT_TRUE( limen::property::get( entity, "zzaim.at" ).as<uint64_t>( 0 ) == (uint64_t) target.uid() );
	result = lua.safe_script( "local aim = ent:properties( 'zzaim' ); aim.at = nil; return aim.at", env, sol::script_pass_on_error );
	EXPECT_TRUE( result.valid() && result.get<sol::object>( 0 ).get_type() == sol::type::lua_nil );
})
#endif
