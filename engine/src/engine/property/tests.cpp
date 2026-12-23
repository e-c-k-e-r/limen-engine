#include <limen/engine/property/property.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	// a typical behaviour metadata: numbers, a colour, a named enum, a nested struct, a fixed array, a list, and runtime state
	struct Mock {
		enum Changes : uint32_t { NOTHING = 0, MAP = 1, DRAW = 2 };
		pod::Vector3f color = { 1, 1, 1 };
		float power = 0.0f;
		int32_t type = 1;
		bool shadows = false;
		float attenuation[3] = { 0, 0, 0 };
		limen::stl::vector<float> cascades = { 6.0f, 20.0f, 60.0f };
		struct { limen::stl::string mode = "in-range"; } renderer;
		struct { uint64_t frame = 0; bool dirty = true; } drawn; // runtime state, not a property

		static const limen::property::Table& properties() {
			using Self = Mock;
			static const auto table = limen::property::table<Self>( "mock", {
				LIMEN_PROPERTY( color, "light.color", "its colour" ).effects( DRAW ),
				LIMEN_PROPERTY( power, "light.power", "how bright" ).min( 0 ).effects( DRAW ),
				LIMEN_PROPERTY( type, "light.type", "what it is" ).named( { { "point", 1 }, { "spot", 2 }, { "directional", 4 } } ).effects( MAP ),
				LIMEN_PROPERTY( shadows, "light.shadows", "whether it casts them" ).effects( MAP ),
				LIMEN_PROPERTY( attenuation, "light.attenuation", "its falloff (all 0: the engine's own)" ),
				LIMEN_PROPERTY( cascades, "light.cascades", "a sun's cascades, metres from the eye" ).effects( MAP ),
				LIMEN_PROPERTY( renderer.mode, "system.renderer.mode", "when its map is drawn" ).among( { "in-range", "round robin", "once" } ),
			} );
			return table;
		}
	};
	// an unset NaN vector and a list of structs with their own tables
	struct Box {
		pod::Vector3f max = { 1, 1, 1 };
		limen::stl::string kind = "water";
		static const limen::property::Table& properties() {
			using Self = Box;
			static const auto table = limen::property::table<Self>( "box", { LIMEN_PROPERTY( max, "max", "its corner" ), LIMEN_PROPERTY( kind, "kind", "what it is" ) } );
			return table;
		}
	};
	struct Holder {
		pod::Vector3f gravity = { NAN, NAN, NAN };
		limen::stl::vector<Box> boxes;
		static const limen::property::Table& properties() {
			using Self = Holder;
			static const auto table = limen::property::table<Self>( "holder", { LIMEN_PROPERTY( gravity, "body.gravity", "(not said: the world's)" ), LIMEN_PROPERTY( boxes, "boxes", "its volumes" ) } );
			return table;
		}
	};
	template<typename T> ext::json::Value v( const T& x ) { ext::json::Value j; j = x; return j; }
	ext::json::Value parsed( const char* text ) { ext::json::Value v; ext::json::decode( v, limen::stl::string( text ) ); return v; }
}

// present keys are read, absent ones keep their defaults, wrong kinds are refused
TEST(Property_ALoadReadsWhatIsPresentAndKeepsTheRest, {
	Mock m;
	limen::property::load( m, parsed( R"({ "light": { "power": 250, "shadows": true, "color": [ 1, 0.5, 0.25 ], "cascades": [ 4, 12 ], "attenuation": "no" },
		"system": { "renderer": { "mode": "once" } }, "other": 1 })" ) );
	EXPECT_FLOAT_EQ( m.power, 250.0f );
	EXPECT_TRUE( m.shadows );
	EXPECT_FLOAT_EQ( m.color[1], 0.5f ); EXPECT_FLOAT_EQ( m.color[2], 0.25f );
	EXPECT_EQ( m.cascades.size(), (size_t) 2 ); EXPECT_FLOAT_EQ( m.cascades[1], 12.0f );
	EXPECT_EQ( m.renderer.mode, limen::stl::string( "once" ) );
	EXPECT_EQ( m.type, 1 ); // absent
	EXPECT_FLOAT_EQ( m.attenuation[0], 0.0f ); // not a list: unchanged
	EXPECT_TRUE( m.drawn.dirty ); // not a property
})

// a vector's null keeps that component, like a camera's limits; a boolean is 0 or 1; anything else is refused
TEST(Property_AVectorsNullKeepsWhatItHasAndABooleanIsANumber, {
	Mock m;
	limen::property::load( m, parsed( R"({ "light": { "color": [ null, 0.5, null ] } })" ) );
	EXPECT_FLOAT_EQ( m.color[0], 1.0f ); EXPECT_FLOAT_EQ( m.color[1], 0.5f ); EXPECT_FLOAT_EQ( m.color[2], 1.0f );
	EXPECT_EQ( limen::property::set( m, "light.color", parsed( "[ false, true, false ]" ) ), limen::stl::string( "" ) );
	EXPECT_FLOAT_EQ( m.color[0], 0.0f ); EXPECT_FLOAT_EQ( m.color[1], 1.0f );
	EXPECT_FALSE( limen::property::set( m, "light.color", parsed( R"([ "red", 1, 1 ])" ) ).empty() );
	EXPECT_FLOAT_EQ( m.color[1], 1.0f ); // refused: unchanged
})

// a named number reads by name in any case or by number, and writes by name
TEST(Property_ANamedNumberIsReadAndWrittenByName, {
	Mock m;
	limen::property::load( m, parsed( R"({ "light": { "type": "Spot" } })" ) );
	EXPECT_EQ( m.type, 2 );
	limen::property::load( m, parsed( R"({ "light": { "type": 4 } })" ) );
	EXPECT_EQ( m.type, 4 );
	EXPECT_EQ( limen::property::get( m, "light.type" ).as<limen::stl::string>( "" ), limen::stl::string( "directional" ) );
	limen::property::load( m, parsed( R"({ "light": { "type": "laser" } })" ) );
	EXPECT_EQ( m.type, 4 ); // unknown name: unchanged
})

// a save writes only non-defaults, erases defaults and the parents they leave empty, keeps other keys, and reads back the same
TEST(Property_ASaveWritesOnlyWhatDiffersFromTheDefaults, {
	Mock m;
	ext::json::Value json = parsed( R"({ "light": { "power": 3, "bias": 0.5 }, "system": { "renderer": { "mode": "once" } }, "name": "lamp" })" );
	m.color = { 1, 0, 0 };
	m.type = 2;
	m.cascades = {};
	limen::property::save( m, json );
	EXPECT_FALSE( json["light"].contains( "power" ) ); // 0 is its default
	EXPECT_FALSE( json.contains( "system" ) ); // in-range is its default, nothing else was there
	EXPECT_FALSE( json["light"].contains( "shadows" ) );
	EXPECT_EQ( json["light"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "spot" ) );
	EXPECT_TRUE( json["light"]["cascades"].is_array() ); EXPECT_EQ( json["light"]["cascades"].size(), (size_t) 0 ); // empty, not null
	EXPECT_FLOAT_EQ( json["light"]["bias"].as<float>( 0.0f ), 0.5f ); // not a property: untouched
	EXPECT_EQ( json["name"].as<limen::stl::string>( "" ), limen::stl::string( "lamp" ) );

	Mock n;
	limen::property::load( n, json );
	for ( const auto& property : Mock::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &m ), property.in( &n ) ) );
})

// a set by name returns why it failed: unknown, wrong kind, out of range, not among its values; and which property it set, for its effects
TEST(Property_ASetReturnsWhyNotAndWhatItChanges, {
	Mock m;
	const limen::property::Property* which = NULL;
	EXPECT_EQ( limen::property::set( m, "light.power", v( 12.5 ), &which ), limen::stl::string( "" ) );
	EXPECT_FLOAT_EQ( m.power, 12.5f );
	EXPECT_TRUE( which && ( which->changes & Mock::DRAW ) );
	EXPECT_EQ( limen::property::set( m, "light.type", v( limen::stl::string( "directional" ) ), &which ), limen::stl::string( "" ) );
	EXPECT_EQ( m.type, 4 ); EXPECT_TRUE( which && ( which->changes & Mock::MAP ) );

	EXPECT_FALSE( limen::property::set( m, "light.colour", parsed( "[1,1,1]" ), &which ).empty() ); EXPECT_TRUE( which == NULL );
	EXPECT_FALSE( limen::property::set( m, "light.power", v( -1 ) ).empty() ); EXPECT_FLOAT_EQ( m.power, 12.5f );
	EXPECT_FALSE( limen::property::set( m, "light.power", v( limen::stl::string( "bright" ) ) ).empty() );
	EXPECT_FALSE( limen::property::set( m, "light.type", v( limen::stl::string( "laser" ) ) ).empty() ); EXPECT_EQ( m.type, 4 );
	EXPECT_FALSE( limen::property::set( m, "system.renderer.mode", v( limen::stl::string( "always" ) ) ).empty() );
	EXPECT_EQ( limen::property::set( m, "system.renderer.mode", v( limen::stl::string( "round robin" ) ) ), limen::stl::string( "" ) );
	EXPECT_EQ( m.renderer.mode, limen::stl::string( "round robin" ) );
	EXPECT_FALSE( limen::property::set( m, "light.color", parsed( "\"red\"" ) ).empty() ); // not numbers
	EXPECT_EQ( limen::property::set( m, "light.color", parsed( "[0.5,0.25]" ) ), limen::stl::string( "" ) ); // fewer: the rest unchanged
	EXPECT_FLOAT_EQ( m.color[1], 0.25f ); EXPECT_FLOAT_EQ( m.color[2], 1.0f );
})

// the table holds what an inspector shows: each property's path, kind, description and values, in order
TEST(Property_ATableDescribesItsProperties, {
	const auto& table = Mock::properties();
	EXPECT_EQ( table.properties.size(), (size_t) 7 );
	EXPECT_EQ( table.properties[0].name, limen::stl::string( "light.color" ) );
	EXPECT_EQ( limen::stl::string( table.properties[0].codec->type ), limen::stl::string( "vec3" ) );
	EXPECT_EQ( table.properties[6].path.size(), (size_t) 3 );
	EXPECT_EQ( limen::stl::string( table.find( "light.power" )->codec->type ), limen::stl::string( "float" ) );
	EXPECT_FLOAT_EQ( table.find( "light.power" )->values["min"].as<float>( -1.0f ), 0.0f );
	EXPECT_EQ( table.find( "light.type" )->values.size(), (size_t) 3 );
	EXPECT_EQ( limen::stl::string( table.find( "light.cascades" )->codec->type ), limen::stl::string( "list" ) );
	EXPECT_TRUE( table.find( "drawn.frame" ) == NULL );
})

// a vector's NaN is unset, like a body's gravity deferring to the world's: written null, read back as itself, default, no change;
// a struct with its own table is an object of its properties, a list of them any length, absent ones default
TEST(Property_AVectorsNaNIsUnsetAndAStructIsAnObject, {
	Holder h;
	ext::json::Value saved;
	limen::property::save( h, saved, true );
	EXPECT_TRUE( saved["body"]["gravity"].is_array() && saved["body"]["gravity"][0].is_null() );
	EXPECT_TRUE( limen::property::isDefault( Holder::properties(), &h, *Holder::properties().find( "body.gravity" ) ) );
	int changes = 0;
	const auto counted = [&]( const limen::property::Property& ){ ++changes; };
	limen::property::load( Holder::properties(), &h, saved, counted );
	EXPECT_EQ( changes, 0 );
	EXPECT_TRUE( limen::property::isUnset( h.gravity.y ) );
	limen::property::load( Holder::properties(), &h, parsed( R"({ "boxes": [ { "max": [ 2, 2, 2 ] }, { "kind": "ladder" } ] })" ), counted );
	EXPECT_EQ( changes, 1 );
	EXPECT_EQ( h.boxes.size(), (size_t) 2 );
	EXPECT_FLOAT_EQ( h.boxes[0].max.x, 2.0f ); EXPECT_EQ( h.boxes[0].kind, limen::stl::string( "water" ) );
	EXPECT_FLOAT_EQ( h.boxes[1].max.x, 1.0f ); EXPECT_EQ( h.boxes[1].kind, limen::stl::string( "ladder" ) );
	EXPECT_FALSE( limen::property::set( h, "boxes", parsed( "[ 1, 2 ]" ) ).empty() ); EXPECT_EQ( h.boxes.size(), (size_t) 2 ); // not objects: refused
	ext::json::Value again;
	limen::property::save( h, again );
	EXPECT_EQ( again["boxes"][1]["kind"].as<limen::stl::string>( "" ), limen::stl::string( "ladder" ) );
	Holder back;
	limen::property::load( back, again );
	for ( const auto& property : Holder::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &h ), property.in( &back ) ) );
})

// setting what get returned restores it, for an undo: every property, unset ones too; null is the default fallback returns; a load's null keeps the value
TEST(Property_ASetOfWhatGetReturnedPutsItBack, {
	const auto& table = Mock::properties();
	EXPECT_EQ( limen::property::fallback( table, *table.find( "light.type" ) ).as<limen::stl::string>( "" ), limen::stl::string( "point" ) );
	EXPECT_FLOAT_EQ( limen::property::fallback( table, *table.find( "light.power" ) ).as<float>( -1.0f ), 0.0f );
	EXPECT_EQ( limen::property::fallback( table, *table.find( "light.cascades" ) ).size(), (size_t) 3 );

	Mock m;
	ext::json::Value got;
	for ( const auto& property : table.properties ) got[property.name] = limen::property::get( m, property.name );
	m.color = { 0.5f, 0.25f, 0.0f }; m.power = 12.0f; m.type = 2; m.shadows = true; m.attenuation[1] = 0.5f; m.cascades = { 1.0f }; m.renderer.mode = "once";
	for ( const auto& property : table.properties ) EXPECT_EQ( limen::property::set( m, property.name, got[property.name] ), limen::stl::string( "" ) );
	Mock fresh;
	for ( const auto& property : table.properties ) EXPECT_TRUE( property.codec->equal( property.in( &m ), property.in( &fresh ) ) );

	m.power = 3.0f; m.renderer.mode = "once"; m.cascades = {};
	EXPECT_EQ( limen::property::set( m, "light.power", ext::json::Value() ), limen::stl::string( "" ) ); EXPECT_FLOAT_EQ( m.power, 0.0f );
	EXPECT_EQ( limen::property::set( m, "system.renderer.mode", ext::json::Value() ), limen::stl::string( "" ) ); EXPECT_EQ( m.renderer.mode, limen::stl::string( "in-range" ) );
	EXPECT_EQ( limen::property::set( m, "light.cascades", ext::json::Value() ), limen::stl::string( "" ) ); EXPECT_EQ( m.cascades.size(), (size_t) 3 );

	Holder h;
	const auto& holder = Holder::properties();
	const auto unset = limen::property::get( h, "body.gravity" );
	EXPECT_EQ( limen::property::set( h, "body.gravity", parsed( "[ 0, -5, 0 ]" ) ), limen::stl::string( "" ) ); EXPECT_FLOAT_EQ( h.gravity.y, -5.0f );
	EXPECT_FALSE( limen::property::isDefault( holder, &h, *holder.find( "body.gravity" ) ) );
	EXPECT_EQ( limen::property::set( h, "body.gravity", unset ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::property::isUnset( h.gravity.x ) && limen::property::isUnset( h.gravity.y ) && limen::property::isUnset( h.gravity.z ) );
	EXPECT_TRUE( limen::property::isDefault( holder, &h, *holder.find( "body.gravity" ) ) );
	EXPECT_EQ( limen::property::set( h, "body.gravity", parsed( "[ 1, null, 2 ]" ) ), limen::stl::string( "" ) );
	EXPECT_FLOAT_EQ( h.gravity.x, 1.0f ); EXPECT_TRUE( limen::property::isUnset( h.gravity.y ) ); EXPECT_FLOAT_EQ( h.gravity.z, 2.0f );
	limen::property::load( h, parsed( R"({ "body": { "gravity": [ 3, null, null ] } })" ) );
	EXPECT_FLOAT_EQ( h.gravity.x, 3.0f ); EXPECT_FLOAT_EQ( h.gravity.z, 2.0f ); // a load's null: unchanged
})

// a reload resets absent or invalid properties to default, a short vector taking the default's rest; a copy reports each difference;
// a part of a table is its properties under a prefix, the same fields
TEST(Property_AReloadIsAllOfItACopyIsAnothersAPartIsUnderAPrefix, {
	Mock m;
	m.power = 9.0f; m.shadows = true; m.type = 2;
	limen::stl::vector<limen::stl::string> told;
	limen::property::reload( Mock::properties(), &m, parsed( R"({ "light": { "color": [ 0.5 ], "type": "directional", "shadows": "no" } })" ), [&]( const limen::property::Property& p ){ told.emplace_back( p.name ); } );
	EXPECT_FLOAT_EQ( m.power, 0.0f ); // absent: default
	EXPECT_FALSE( m.shadows ); // wrong kind: default
	EXPECT_EQ( m.type, 4 );
	EXPECT_FLOAT_EQ( m.color.x, 0.5f ); EXPECT_FLOAT_EQ( m.color.y, 1.0f ); EXPECT_FLOAT_EQ( m.color.z, 1.0f );
	EXPECT_EQ( (int) told.size(), 4 ); // color, power, type, shadows

	Mock other;
	other.power = 3.0f; other.renderer.mode = "once"; other.cascades = { 1.0f };
	told.clear();
	limen::property::copy( Mock::properties(), &m, &other, [&]( const limen::property::Property& p ){ told.emplace_back( p.name ); } );
	EXPECT_FLOAT_EQ( m.power, 3.0f ); EXPECT_EQ( m.renderer.mode, limen::stl::string( "once" ) ); EXPECT_EQ( (int) m.cascades.size(), 1 ); EXPECT_EQ( m.type, 1 );
	EXPECT_EQ( (int) told.size(), 5 ); // color, power, type, cascades, mode

	const auto part = limen::property::under( Mock::properties(), "light", "lights" );
	EXPECT_EQ( (int) part.properties.size(), 6 );
	EXPECT_TRUE( part.find( "power" ) != NULL ); EXPECT_TRUE( part.find( "light.power" ) == NULL ); EXPECT_TRUE( part.find( "mode" ) == NULL );
	Mock read;
	limen::property::load( part, &read, parsed( R"({ "power": 7, "type": "spot" })" ) );
	EXPECT_FLOAT_EQ( read.power, 7.0f ); EXPECT_EQ( read.type, 2 );
	EXPECT_EQ( limen::property::get( part, &read, "type" ).as<limen::stl::string>( "" ), limen::stl::string( "spot" ) );
})

// unclaimed description keys: not a table's like io name, links, kind, from or holdable, nor the engine's io id, nor under a whole property;
// an unknown key is reported to its first unknown step
#include <limen/engine/description/description.h>
#include <limen/engine/property/unclaimed.h>
#include <algorithm>
TEST(Property_WhatNothingClaimsIsFound, {
	limen::description::Report report;
	limen::description::fromJson( parsed( R"({ "metadata": { "io": { "name": "a", "id": 3, "kind": "door", "links": [ { "relation": "OnA", "target": "b" } ], "note": 1,
		"from": [ { "relation": "SwitchLink", "target": "#9" } ] },
		"zz unknown": { "songs": { "song02": { "sections": [] } } }, "holdable": true, "gone": null } })" ), "", "", &report );
	auto found = report.unclaimed;
	std::sort( found.begin(), found.end() );
	EXPECT_EQ( found.size(), (size_t) 2 );
	if ( found.size() == 2 ) {
		EXPECT_EQ( found[0], limen::stl::string( "io.note" ) );
		EXPECT_EQ( found[1], limen::stl::string( "zz unknown.*" ) );
	}
})

// every scene started this run had no unclaimed keys: each description key has an owner; reports exist in dev builds only
TEST_WHEN(Unclaimed_NoneInTheShippedScenes, !limen::property::unclaimedOfScenes().empty(), {
	for ( const auto& report : limen::property::unclaimedOfScenes() ) {
		limen::stl::string keys;
		for ( const auto& [ key, file ] : report.keys ) keys += FMT_FORMAT( " {} ({})", key, file );
		LIMEN_EXPECT_( report.keys.empty(), "EXPECT", "{} says what nothing claims:{}", report.scene, keys );
	}
})

// a string-keyed map is a json object of any size, like a scene's menus, each value read by its own codec
TEST(Property_AMapIsAnObjectOfItsValues, {
	struct Mock {
		limen::stl::map<limen::stl::string, limen::stl::string> menus;
		limen::stl::map<limen::stl::string, pod::Vector2f> fades;
		static const limen::property::Table& properties() {
			using Self = Mock;
			static const auto table = limen::property::table<Self>( "mock", {
				LIMEN_PROPERTY( menus, "menus", "" ),
				LIMEN_PROPERTY( fades, "fades", "" ),
			} );
			return table;
		}
	} mock;
	ext::json::Value json;
	ext::json::decode( json, limen::stl::string( R"({ "menus": { "pause": "/gui/pause.json", "dialogue": "/gui/dialogue.json" }, "fades": { "a": [ 1, 2 ] } })" ) );
	limen::property::load( mock, json );
	EXPECT_EQ( mock.menus.size(), (size_t) 2 );
	EXPECT_EQ( mock.menus["pause"], limen::stl::string( "/gui/pause.json" ) );
	EXPECT_NEAR( mock.fades["a"].y, 2.0f, 1.0e-6f );
	ext::json::Value saved;
	limen::property::save( mock, saved );
	EXPECT_EQ( saved["menus"]["dialogue"].as<limen::stl::string>( "" ), limen::stl::string( "/gui/dialogue.json" ) );
	EXPECT_EQ( limen::property::set( mock, "menus", ext::json::Value() ), limen::stl::string( "" ) ); // its default: empty
	EXPECT_TRUE( mock.menus.empty() );
	EXPECT_FALSE( limen::property::set( mock, "fades", ext::json::Value( 1 ) ).empty() ); // not an object
	// put under a prefix, the same fields
	const auto prefixed = limen::property::prefixed( Mock::properties(), "graph", "graph" );
	EXPECT_TRUE( prefixed.find( "graph.menus" ) != NULL && prefixed.find( "menus" ) == NULL );
	ext::json::Value under; under["graph"] = json;
	Mock again;
	limen::property::load( prefixed, &again, under );
	EXPECT_EQ( again.menus.size(), (size_t) 2 );
})

// a field's shape, read typed, is its JSON's (kinds, lengths, keys, nulls): the same while only values change, another when its structure does
TEST(Property_AShapeIsItsJsonsStructure, {
	Mock m;
	Holder h;
	h.boxes.resize( 2 );
	const auto& cascades = *Mock::properties().find( "light.cascades" );
	const auto& gravity = *Holder::properties().find( "body.gravity" );
	const auto& boxes = *Holder::properties().find( "boxes" );
	const auto typed = []( const limen::property::Property& p, const void* object ) { return limen::property::shape::of( *p.codec, p.in( object ) ); };
	const auto json = []( const limen::property::Property& p, const void* object ) { return limen::property::shape::of( limen::property::write( p, object ) ); };
	EXPECT_EQ( typed( cascades, &m ), json( cascades, &m ) );
	EXPECT_EQ( typed( gravity, &h ), json( gravity, &h ) ); // nulls
	const auto before = typed( cascades, &m ), boxed = typed( boxes, &h ), unset = typed( gravity, &h );
	m.cascades[0] = 99.0f; h.boxes[1].max.x = 4.0f; h.boxes[0].kind = "ladder";
	EXPECT_EQ( typed( cascades, &m ), before );
	EXPECT_EQ( typed( boxes, &h ), boxed );
	m.cascades.emplace_back( 1.0f ); h.boxes.resize( 3 ); h.gravity.y = -9.8f;
	EXPECT_TRUE( typed( cascades, &m ) != before );
	EXPECT_TRUE( typed( boxes, &h ) != boxed );
	EXPECT_TRUE( typed( gravity, &h ) != unset );
	EXPECT_EQ( typed( cascades, &m ), json( cascades, &m ) );
	limen::stl::map<limen::stl::string, limen::stl::string> menus = { { "pause", "/gui/pause.json" } };
	const auto& codec = limen::property::codecOf<limen::stl::map<limen::stl::string, limen::stl::string>>();
	const auto one = limen::property::shape::of( codec, &menus );
	menus["pause"] = "/gui/other.json";
	EXPECT_EQ( limen::property::shape::of( codec, &menus ), one );
	menus["dialogue"] = "/gui/dialogue.json";
	EXPECT_TRUE( limen::property::shape::of( codec, &menus ) != one );
})

namespace {
	// every kind of container a property can be, each with what its codec does to it pinned: its JSON, its packed bytes, its shape, its files
	struct Every {
		limen::stl::vector<float> floats = { 1.5f, -2.0f };
		limen::stl::vector<limen::stl::string> names = { "a.png", "b.png" };
		limen::stl::vector<Box> boxes = { Box{}, Box{ { 2, 3, 4 }, "lava" } };
		int32_t fixed[3] = { 7, 8, 9 };
		limen::stl::map<limen::stl::string, pod::Vector3f> points = { { "b", { 1, 2, 3 } }, { "a", { 4, 5, NAN } } };
		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<int32_t>> lists = { { "y", { 1, -2 } }, { "x", {} }, { "z", { 3 } } };
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> textures = { { "albedo.png", "diffuse.png" }, { "normal.png", "bump.png" } };
		std::pair<float, limen::stl::string> pair = { 0.25f, "half.png" };
		std::optional<int32_t> some = 5;
		std::optional<pod::Vector2f> none;
		Box box = { { 9, 9, 9 }, "glass" };
		limen::stl::vector<limen::stl::vector<float>> nested = { { 1 }, { 2, 3 } };
		static const limen::property::Table& properties() {
			using Self = Every;
			static const auto table = limen::property::table<Self>( "every", {
				LIMEN_PROPERTY( floats, "floats", "" ), LIMEN_PROPERTY( names, "names", "" ).file(), LIMEN_PROPERTY( boxes, "boxes", "" ),
				LIMEN_PROPERTY( fixed, "fixed", "" ), LIMEN_PROPERTY( points, "points", "" ), LIMEN_PROPERTY( lists, "lists", "" ),
				LIMEN_PROPERTY( textures, "textures", "" ).file( limen::property::Property::STRINGS | limen::property::Property::KEYS ),
				LIMEN_PROPERTY( pair, "pair", "" ).file(), LIMEN_PROPERTY( some, "some", "" ), LIMEN_PROPERTY( none, "none", "" ),
				LIMEN_PROPERTY( box, "box", "" ), LIMEN_PROPERTY( nested, "nested", "" ),
			} );
			return table;
		}
	};
	limen::stl::string hexOf( const limen::stl::vector<uint8_t>& bytes ) {
		limen::stl::string out;
		for ( const auto b : bytes ) out += FMT_FORMAT( "{:02x}", b );
		return out;
	}
}

// what each container's codec makes of it, as it made it before the codecs shared one implementation a kind: the same JSON, packed bytes,
// shapes and files; and each read back the same
TEST(Property_EveryContainerIsWrittenPackedAndHashedAsItWas, {
	const auto& table = Every::properties();
	Every every;
	ext::json::Value json;
	limen::property::save( table, &every, json, true );
	const limen::stl::string text = ext::json::encode( json, ext::json::EncodingSettings{ .encoding = "json" } );
	// (each by its codec: packAll packs what differs from the defaults, which this is)
	limen::stl::writer writer;
	for ( const auto& property : table.properties ) property.codec->pack( property.in( &every ), writer );
	const limen::stl::string packed = ::hexOf( writer.data() );
	size_t shapes = 0;
	limen::stl::string files;
	for ( const auto& property : table.properties ) {
		limen::hash( shapes, property.name, limen::property::shape::of( *property.codec, property.in( &every ) ) );
		limen::property::filesIn( property, property.in( &every ), [&]( const limen::stl::string& file ) { files += file + ";"; } );
	}
	EXPECT_EQ( text, limen::stl::string( R"({"box":{"kind":"glass","max":[9.0,9.0,9.0]},"boxes":[{"kind":"water","max":[1.0,1.0,1.0]},{"kind":"lava","max":[2.0,3.0,4.0]}],)"
		R"("fixed":[7,8,9],"floats":[1.5,-2.0],"lists":{"x":[],"y":[1,-2],"z":[3]},"names":["a.png","b.png"],"nested":[[1.0],[2.0,3.0]],"none":null,)"
		R"("pair":[0.25,"half.png"],"points":{"a":[4.0,5.0,null],"b":[1.0,2.0,3.0]},"some":5,"textures":{"albedo.png":"diffuse.png","normal.png":"bump.png"}})" ) );
	EXPECT_EQ( packed, limen::stl::string( "020000000000c03f000000c00205612e706e6705622e706e6702000219e3a2d70c00000040000040400000804043e213d905046c6176610e1012"
		"020161000000000080400000a0400000c07f016200000000803f0000004000004040030178000179020203017a0106020a616c6265646f2e706e670b646966667573652e706e67"
		"0a6e6f726d616c2e706e670862756d702e706e670000000000803e0868616c662e706e67010a000219e3a2d70c00001041000010410000104143e213d90605676c6173730201"
		"000000803f020000000000004000004040" ) );
	EXPECT_EQ( files, limen::stl::string( "a.png;b.png;albedo.png;diffuse.png;normal.png;bump.png;half.png;" ) );
#if !LIMEN_ENV_DREAMCAST
	EXPECT_EQ( shapes, (size_t) 8193239222306862756ull ); // (a 64-bit hash)
#endif
	// read back from its JSON and from its bytes: what does not come back equal, as before (and packed again, the same bytes)
	Every fromJson, fromBytes;
	fromJson.floats.clear(); fromJson.points.clear(); fromJson.some.reset(); fromJson.box.kind = "";
	limen::property::load( table, &fromJson, json );
	limen::stl::reader reader( writer.data() );
	limen::stl::string unequal;
	for ( const auto& property : table.properties ) {
		EXPECT_TRUE( property.codec->unpack( property.in( &fromBytes ), reader ) );
		if ( !property.codec->equal( property.in( &fromJson ), property.in( &every ) ) ) unequal += "json " + property.name + ";";
		if ( !property.codec->equal( property.in( &fromBytes ), property.in( &every ) ) ) unequal += "bytes " + property.name + ";";
	}
	EXPECT_EQ( unequal, limen::stl::string( "json points;" ) ); // (a map's new entry is its type's default: a component written null reads as 0, not unset)
	limen::stl::writer again;
	for ( const auto& property : table.properties ) property.codec->pack( property.in( &fromBytes ), again );
	EXPECT_EQ( ::hexOf( again.data() ), packed );
})
