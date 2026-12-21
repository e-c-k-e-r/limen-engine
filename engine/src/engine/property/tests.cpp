#include <uf/engine/property/property.h>
#include <uf/utils/tests/tests.h>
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
		uf::stl::vector<float> cascades = { 6.0f, 20.0f, 60.0f };
		struct { uf::stl::string mode = "in-range"; } renderer;
		struct { uint64_t frame = 0; bool dirty = true; } drawn; // runtime state, not a property

		static const uf::property::Table& properties() {
			using Self = Mock;
			static const auto table = uf::property::table<Self>( "mock", {
				UF_PROPERTY( color, "light.color", "its colour" ).effects( DRAW ),
				UF_PROPERTY( power, "light.power", "how bright" ).min( 0 ).effects( DRAW ),
				UF_PROPERTY( type, "light.type", "what it is" ).named( { { "point", 1 }, { "spot", 2 }, { "directional", 4 } } ).effects( MAP ),
				UF_PROPERTY( shadows, "light.shadows", "whether it casts them" ).effects( MAP ),
				UF_PROPERTY( attenuation, "light.attenuation", "its falloff (all 0: the engine's own)" ),
				UF_PROPERTY( cascades, "light.cascades", "a sun's cascades, metres from the eye" ).effects( MAP ),
				UF_PROPERTY( renderer.mode, "system.renderer.mode", "when its map is drawn" ).among( { "in-range", "round robin", "once" } ),
			} );
			return table;
		}
	};
	// an unset NaN vector and a list of structs with their own tables
	struct Box {
		pod::Vector3f max = { 1, 1, 1 };
		uf::stl::string kind = "water";
		static const uf::property::Table& properties() {
			using Self = Box;
			static const auto table = uf::property::table<Self>( "box", { UF_PROPERTY( max, "max", "its corner" ), UF_PROPERTY( kind, "kind", "what it is" ) } );
			return table;
		}
	};
	struct Holder {
		pod::Vector3f gravity = { NAN, NAN, NAN };
		uf::stl::vector<Box> boxes;
		static const uf::property::Table& properties() {
			using Self = Holder;
			static const auto table = uf::property::table<Self>( "holder", { UF_PROPERTY( gravity, "body.gravity", "(not said: the world's)" ), UF_PROPERTY( boxes, "boxes", "its volumes" ) } );
			return table;
		}
	};
	template<typename T> ext::json::Value v( const T& x ) { ext::json::Value j; j = x; return j; }
	ext::json::Value parsed( const char* text ) { ext::json::Value v; ext::json::decode( v, uf::stl::string( text ) ); return v; }
}

// present keys are read, absent ones keep their defaults, wrong kinds are refused
TEST(Property_ALoadReadsWhatIsPresentAndKeepsTheRest, {
	Mock m;
	uf::property::load( m, parsed( R"({ "light": { "power": 250, "shadows": true, "color": [ 1, 0.5, 0.25 ], "cascades": [ 4, 12 ], "attenuation": "no" },
		"system": { "renderer": { "mode": "once" } }, "other": 1 })" ) );
	EXPECT_FLOAT_EQ( m.power, 250.0f );
	EXPECT_TRUE( m.shadows );
	EXPECT_FLOAT_EQ( m.color[1], 0.5f ); EXPECT_FLOAT_EQ( m.color[2], 0.25f );
	EXPECT_EQ( m.cascades.size(), (size_t) 2 ); EXPECT_FLOAT_EQ( m.cascades[1], 12.0f );
	EXPECT_EQ( m.renderer.mode, uf::stl::string( "once" ) );
	EXPECT_EQ( m.type, 1 ); // absent
	EXPECT_FLOAT_EQ( m.attenuation[0], 0.0f ); // not a list: unchanged
	EXPECT_TRUE( m.drawn.dirty ); // not a property
})

// a vector's null keeps that component, like a camera's limits; a boolean is 0 or 1; anything else is refused
TEST(Property_AVectorsNullKeepsWhatItHasAndABooleanIsANumber, {
	Mock m;
	uf::property::load( m, parsed( R"({ "light": { "color": [ null, 0.5, null ] } })" ) );
	EXPECT_FLOAT_EQ( m.color[0], 1.0f ); EXPECT_FLOAT_EQ( m.color[1], 0.5f ); EXPECT_FLOAT_EQ( m.color[2], 1.0f );
	EXPECT_EQ( uf::property::set( m, "light.color", parsed( "[ false, true, false ]" ) ), uf::stl::string( "" ) );
	EXPECT_FLOAT_EQ( m.color[0], 0.0f ); EXPECT_FLOAT_EQ( m.color[1], 1.0f );
	EXPECT_FALSE( uf::property::set( m, "light.color", parsed( R"([ "red", 1, 1 ])" ) ).empty() );
	EXPECT_FLOAT_EQ( m.color[1], 1.0f ); // refused: unchanged
})

// a named number reads by name in any case or by number, and writes by name
TEST(Property_ANamedNumberIsReadAndWrittenByName, {
	Mock m;
	uf::property::load( m, parsed( R"({ "light": { "type": "Spot" } })" ) );
	EXPECT_EQ( m.type, 2 );
	uf::property::load( m, parsed( R"({ "light": { "type": 4 } })" ) );
	EXPECT_EQ( m.type, 4 );
	EXPECT_EQ( uf::property::get( m, "light.type" ).as<uf::stl::string>( "" ), uf::stl::string( "directional" ) );
	uf::property::load( m, parsed( R"({ "light": { "type": "laser" } })" ) );
	EXPECT_EQ( m.type, 4 ); // unknown name: unchanged
})

// a save writes only non-defaults, erases defaults and the parents they leave empty, keeps other keys, and reads back the same
TEST(Property_ASaveWritesOnlyWhatDiffersFromTheDefaults, {
	Mock m;
	ext::json::Value json = parsed( R"({ "light": { "power": 3, "bias": 0.5 }, "system": { "renderer": { "mode": "once" } }, "name": "lamp" })" );
	m.color = { 1, 0, 0 };
	m.type = 2;
	m.cascades = {};
	uf::property::save( m, json );
	EXPECT_FALSE( json["light"].contains( "power" ) ); // 0 is its default
	EXPECT_FALSE( json.contains( "system" ) ); // in-range is its default, nothing else was there
	EXPECT_FALSE( json["light"].contains( "shadows" ) );
	EXPECT_EQ( json["light"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "spot" ) );
	EXPECT_TRUE( json["light"]["cascades"].is_array() ); EXPECT_EQ( json["light"]["cascades"].size(), (size_t) 0 ); // empty, not null
	EXPECT_FLOAT_EQ( json["light"]["bias"].as<float>( 0.0f ), 0.5f ); // not a property: untouched
	EXPECT_EQ( json["name"].as<uf::stl::string>( "" ), uf::stl::string( "lamp" ) );

	Mock n;
	uf::property::load( n, json );
	for ( const auto& property : Mock::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &m ), property.in( &n ) ) );
})

// a set by name returns why it failed: unknown, wrong kind, out of range, not among its values; and which property it set, for its effects
TEST(Property_ASetReturnsWhyNotAndWhatItChanges, {
	Mock m;
	const uf::property::Property* which = NULL;
	EXPECT_EQ( uf::property::set( m, "light.power", v( 12.5 ), &which ), uf::stl::string( "" ) );
	EXPECT_FLOAT_EQ( m.power, 12.5f );
	EXPECT_TRUE( which && ( which->changes & Mock::DRAW ) );
	EXPECT_EQ( uf::property::set( m, "light.type", v( uf::stl::string( "directional" ) ), &which ), uf::stl::string( "" ) );
	EXPECT_EQ( m.type, 4 ); EXPECT_TRUE( which && ( which->changes & Mock::MAP ) );

	EXPECT_FALSE( uf::property::set( m, "light.colour", parsed( "[1,1,1]" ), &which ).empty() ); EXPECT_TRUE( which == NULL );
	EXPECT_FALSE( uf::property::set( m, "light.power", v( -1 ) ).empty() ); EXPECT_FLOAT_EQ( m.power, 12.5f );
	EXPECT_FALSE( uf::property::set( m, "light.power", v( uf::stl::string( "bright" ) ) ).empty() );
	EXPECT_FALSE( uf::property::set( m, "light.type", v( uf::stl::string( "laser" ) ) ).empty() ); EXPECT_EQ( m.type, 4 );
	EXPECT_FALSE( uf::property::set( m, "system.renderer.mode", v( uf::stl::string( "always" ) ) ).empty() );
	EXPECT_EQ( uf::property::set( m, "system.renderer.mode", v( uf::stl::string( "round robin" ) ) ), uf::stl::string( "" ) );
	EXPECT_EQ( m.renderer.mode, uf::stl::string( "round robin" ) );
	EXPECT_FALSE( uf::property::set( m, "light.color", parsed( "\"red\"" ) ).empty() ); // not numbers
	EXPECT_EQ( uf::property::set( m, "light.color", parsed( "[0.5,0.25]" ) ), uf::stl::string( "" ) ); // fewer: the rest unchanged
	EXPECT_FLOAT_EQ( m.color[1], 0.25f ); EXPECT_FLOAT_EQ( m.color[2], 1.0f );
})

// the table holds what an inspector shows: each property's path, kind, description and values, in order
TEST(Property_ATableDescribesItsProperties, {
	const auto& table = Mock::properties();
	EXPECT_EQ( table.properties.size(), (size_t) 7 );
	EXPECT_EQ( table.properties[0].name, uf::stl::string( "light.color" ) );
	EXPECT_EQ( uf::stl::string( table.properties[0].codec->type ), uf::stl::string( "vec3" ) );
	EXPECT_EQ( table.properties[6].path.size(), (size_t) 3 );
	EXPECT_EQ( uf::stl::string( table.find( "light.power" )->codec->type ), uf::stl::string( "float" ) );
	EXPECT_FLOAT_EQ( table.find( "light.power" )->values["min"].as<float>( -1.0f ), 0.0f );
	EXPECT_EQ( table.find( "light.type" )->values.size(), (size_t) 3 );
	EXPECT_EQ( uf::stl::string( table.find( "light.cascades" )->codec->type ), uf::stl::string( "list" ) );
	EXPECT_TRUE( table.find( "drawn.frame" ) == NULL );
})

// a vector's NaN is unset, like a body's gravity deferring to the world's: written null, read back as itself, default, no change;
// a struct with its own table is an object of its properties, a list of them any length, absent ones default
TEST(Property_AVectorsNaNIsUnsetAndAStructIsAnObject, {
	Holder h;
	ext::json::Value saved;
	uf::property::save( h, saved, true );
	EXPECT_TRUE( saved["body"]["gravity"].is_array() && saved["body"]["gravity"][0].is_null() );
	EXPECT_TRUE( uf::property::isDefault( Holder::properties(), &h, *Holder::properties().find( "body.gravity" ) ) );
	int changes = 0;
	const auto counted = [&]( const uf::property::Property& ){ ++changes; };
	uf::property::load( Holder::properties(), &h, saved, counted );
	EXPECT_EQ( changes, 0 );
	EXPECT_TRUE( uf::property::isUnset( h.gravity.y ) );
	uf::property::load( Holder::properties(), &h, parsed( R"({ "boxes": [ { "max": [ 2, 2, 2 ] }, { "kind": "ladder" } ] })" ), counted );
	EXPECT_EQ( changes, 1 );
	EXPECT_EQ( h.boxes.size(), (size_t) 2 );
	EXPECT_FLOAT_EQ( h.boxes[0].max.x, 2.0f ); EXPECT_EQ( h.boxes[0].kind, uf::stl::string( "water" ) );
	EXPECT_FLOAT_EQ( h.boxes[1].max.x, 1.0f ); EXPECT_EQ( h.boxes[1].kind, uf::stl::string( "ladder" ) );
	EXPECT_FALSE( uf::property::set( h, "boxes", parsed( "[ 1, 2 ]" ) ).empty() ); EXPECT_EQ( h.boxes.size(), (size_t) 2 ); // not objects: refused
	ext::json::Value again;
	uf::property::save( h, again );
	EXPECT_EQ( again["boxes"][1]["kind"].as<uf::stl::string>( "" ), uf::stl::string( "ladder" ) );
	Holder back;
	uf::property::load( back, again );
	for ( const auto& property : Holder::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &h ), property.in( &back ) ) );
})

// setting what get returned restores it, for an undo: every property, unset ones too; null is the default fallback returns; a load's null keeps the value
TEST(Property_ASetOfWhatGetReturnedPutsItBack, {
	const auto& table = Mock::properties();
	EXPECT_EQ( uf::property::fallback( table, *table.find( "light.type" ) ).as<uf::stl::string>( "" ), uf::stl::string( "point" ) );
	EXPECT_FLOAT_EQ( uf::property::fallback( table, *table.find( "light.power" ) ).as<float>( -1.0f ), 0.0f );
	EXPECT_EQ( uf::property::fallback( table, *table.find( "light.cascades" ) ).size(), (size_t) 3 );

	Mock m;
	ext::json::Value got;
	for ( const auto& property : table.properties ) got[property.name] = uf::property::get( m, property.name );
	m.color = { 0.5f, 0.25f, 0.0f }; m.power = 12.0f; m.type = 2; m.shadows = true; m.attenuation[1] = 0.5f; m.cascades = { 1.0f }; m.renderer.mode = "once";
	for ( const auto& property : table.properties ) EXPECT_EQ( uf::property::set( m, property.name, got[property.name] ), uf::stl::string( "" ) );
	Mock fresh;
	for ( const auto& property : table.properties ) EXPECT_TRUE( property.codec->equal( property.in( &m ), property.in( &fresh ) ) );

	m.power = 3.0f; m.renderer.mode = "once"; m.cascades = {};
	EXPECT_EQ( uf::property::set( m, "light.power", ext::json::Value() ), uf::stl::string( "" ) ); EXPECT_FLOAT_EQ( m.power, 0.0f );
	EXPECT_EQ( uf::property::set( m, "system.renderer.mode", ext::json::Value() ), uf::stl::string( "" ) ); EXPECT_EQ( m.renderer.mode, uf::stl::string( "in-range" ) );
	EXPECT_EQ( uf::property::set( m, "light.cascades", ext::json::Value() ), uf::stl::string( "" ) ); EXPECT_EQ( m.cascades.size(), (size_t) 3 );

	Holder h;
	const auto& holder = Holder::properties();
	const auto unset = uf::property::get( h, "body.gravity" );
	EXPECT_EQ( uf::property::set( h, "body.gravity", parsed( "[ 0, -5, 0 ]" ) ), uf::stl::string( "" ) ); EXPECT_FLOAT_EQ( h.gravity.y, -5.0f );
	EXPECT_FALSE( uf::property::isDefault( holder, &h, *holder.find( "body.gravity" ) ) );
	EXPECT_EQ( uf::property::set( h, "body.gravity", unset ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::property::isUnset( h.gravity.x ) && uf::property::isUnset( h.gravity.y ) && uf::property::isUnset( h.gravity.z ) );
	EXPECT_TRUE( uf::property::isDefault( holder, &h, *holder.find( "body.gravity" ) ) );
	EXPECT_EQ( uf::property::set( h, "body.gravity", parsed( "[ 1, null, 2 ]" ) ), uf::stl::string( "" ) );
	EXPECT_FLOAT_EQ( h.gravity.x, 1.0f ); EXPECT_TRUE( uf::property::isUnset( h.gravity.y ) ); EXPECT_FLOAT_EQ( h.gravity.z, 2.0f );
	uf::property::load( h, parsed( R"({ "body": { "gravity": [ 3, null, null ] } })" ) );
	EXPECT_FLOAT_EQ( h.gravity.x, 3.0f ); EXPECT_FLOAT_EQ( h.gravity.z, 2.0f ); // a load's null: unchanged
})

// a reload resets absent or invalid properties to default, a short vector taking the default's rest; a copy reports each difference;
// a part of a table is its properties under a prefix, the same fields
TEST(Property_AReloadIsAllOfItACopyIsAnothersAPartIsUnderAPrefix, {
	Mock m;
	m.power = 9.0f; m.shadows = true; m.type = 2;
	uf::stl::vector<uf::stl::string> told;
	uf::property::reload( Mock::properties(), &m, parsed( R"({ "light": { "color": [ 0.5 ], "type": "directional", "shadows": "no" } })" ), [&]( const uf::property::Property& p ){ told.emplace_back( p.name ); } );
	EXPECT_FLOAT_EQ( m.power, 0.0f ); // absent: default
	EXPECT_FALSE( m.shadows ); // wrong kind: default
	EXPECT_EQ( m.type, 4 );
	EXPECT_FLOAT_EQ( m.color.x, 0.5f ); EXPECT_FLOAT_EQ( m.color.y, 1.0f ); EXPECT_FLOAT_EQ( m.color.z, 1.0f );
	EXPECT_EQ( (int) told.size(), 4 ); // color, power, type, shadows

	Mock other;
	other.power = 3.0f; other.renderer.mode = "once"; other.cascades = { 1.0f };
	told.clear();
	uf::property::copy( Mock::properties(), &m, &other, [&]( const uf::property::Property& p ){ told.emplace_back( p.name ); } );
	EXPECT_FLOAT_EQ( m.power, 3.0f ); EXPECT_EQ( m.renderer.mode, uf::stl::string( "once" ) ); EXPECT_EQ( (int) m.cascades.size(), 1 ); EXPECT_EQ( m.type, 1 );
	EXPECT_EQ( (int) told.size(), 5 ); // color, power, type, cascades, mode

	const auto part = uf::property::under( Mock::properties(), "light", "lights" );
	EXPECT_EQ( (int) part.properties.size(), 6 );
	EXPECT_TRUE( part.find( "power" ) != NULL ); EXPECT_TRUE( part.find( "light.power" ) == NULL ); EXPECT_TRUE( part.find( "mode" ) == NULL );
	Mock read;
	uf::property::load( part, &read, parsed( R"({ "power": 7, "type": "spot" })" ) );
	EXPECT_FLOAT_EQ( read.power, 7.0f ); EXPECT_EQ( read.type, 2 );
	EXPECT_EQ( uf::property::get( part, &read, "type" ).as<uf::stl::string>( "" ), uf::stl::string( "spot" ) );
})

// unclaimed description keys: not a table's like io name, links, kind, from or holdable, nor the engine's io id, nor under a whole property;
// an unknown key is reported to its first unknown step
#include <uf/engine/description/description.h>
#include <uf/engine/property/unclaimed.h>
#include <algorithm>
TEST(Property_WhatNothingClaimsIsFound, {
	uf::description::Report report;
	uf::description::fromJson( parsed( R"({ "metadata": { "io": { "name": "a", "id": 3, "kind": "door", "links": [ { "relation": "OnA", "target": "b" } ], "note": 1,
		"from": [ { "relation": "SwitchLink", "target": "#9" } ] },
		"zz unknown": { "songs": { "song02": { "sections": [] } } }, "holdable": true, "gone": null } })" ), "", "", &report );
	auto found = report.unclaimed;
	std::sort( found.begin(), found.end() );
	EXPECT_EQ( found.size(), (size_t) 2 );
	if ( found.size() == 2 ) {
		EXPECT_EQ( found[0], uf::stl::string( "io.note" ) );
		EXPECT_EQ( found[1], uf::stl::string( "zz unknown.*" ) );
	}
})

// every scene started this run had no unclaimed keys: each description key has an owner; reports exist in dev builds only
TEST_WHEN(Unclaimed_NoneInTheShippedScenes, !uf::property::unclaimedOfScenes().empty(), {
	for ( const auto& report : uf::property::unclaimedOfScenes() ) {
		uf::stl::string keys;
		for ( const auto& [ key, file ] : report.keys ) keys += FMT_FORMAT( " {} ({})", key, file );
		UF_EXPECT_( report.keys.empty(), "EXPECT", "{} says what nothing claims:{}", report.scene, keys );
	}
})

// a string-keyed map is a json object of any size, like a scene's menus, each value read by its own codec
TEST(Property_AMapIsAnObjectOfItsValues, {
	struct Mock {
		uf::stl::map<uf::stl::string, uf::stl::string> menus;
		uf::stl::map<uf::stl::string, pod::Vector2f> fades;
		static const uf::property::Table& properties() {
			using Self = Mock;
			static const auto table = uf::property::table<Self>( "mock", {
				UF_PROPERTY( menus, "menus", "" ),
				UF_PROPERTY( fades, "fades", "" ),
			} );
			return table;
		}
	} mock;
	ext::json::Value json;
	ext::json::decode( json, uf::stl::string( R"({ "menus": { "pause": "/gui/pause.json", "dialogue": "/gui/dialogue.json" }, "fades": { "a": [ 1, 2 ] } })" ) );
	uf::property::load( mock, json );
	EXPECT_EQ( mock.menus.size(), (size_t) 2 );
	EXPECT_EQ( mock.menus["pause"], uf::stl::string( "/gui/pause.json" ) );
	EXPECT_NEAR( mock.fades["a"].y, 2.0f, 1.0e-6f );
	ext::json::Value saved;
	uf::property::save( mock, saved );
	EXPECT_EQ( saved["menus"]["dialogue"].as<uf::stl::string>( "" ), uf::stl::string( "/gui/dialogue.json" ) );
	EXPECT_EQ( uf::property::set( mock, "menus", ext::json::Value() ), uf::stl::string( "" ) ); // its default: empty
	EXPECT_TRUE( mock.menus.empty() );
	EXPECT_FALSE( uf::property::set( mock, "fades", ext::json::Value( 1 ) ).empty() ); // not an object
	// put under a prefix, the same fields
	const auto prefixed = uf::property::prefixed( Mock::properties(), "graph", "graph" );
	EXPECT_TRUE( prefixed.find( "graph.menus" ) != NULL && prefixed.find( "menus" ) == NULL );
	ext::json::Value under; under["graph"] = json;
	Mock again;
	uf::property::load( prefixed, &again, under );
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
	const auto typed = []( const uf::property::Property& p, const void* object ) { return uf::property::shape::of( *p.codec, p.in( object ) ); };
	const auto json = []( const uf::property::Property& p, const void* object ) { return uf::property::shape::of( uf::property::write( p, object ) ); };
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
	uf::stl::map<uf::stl::string, uf::stl::string> menus = { { "pause", "/gui/pause.json" } };
	const auto& codec = uf::property::codecOf<uf::stl::map<uf::stl::string, uf::stl::string>>();
	const auto one = uf::property::shape::of( codec, &menus );
	menus["pause"] = "/gui/other.json";
	EXPECT_EQ( uf::property::shape::of( codec, &menus ), one );
	menus["dialogue"] = "/gui/dialogue.json";
	EXPECT_TRUE( uf::property::shape::of( codec, &menus ) != one );
})
