#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/object/object.h>
#include <limen/utils/io/fmt.h>
#include <cstring>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
#include <algorithm>
#if !LIMEN_ENV_DREAMCAST
#include <filesystem>
#endif

namespace {
	ext::json::Value parse( const char* text ) { ext::json::Value v; ext::json::decode( v, limen::stl::string( text ) ); return v; }
	const limen::stl::string FOLDER = "user://tmp/description_test/";
	// a test file, rewritten each run
	limen::stl::string writeFile( const limen::stl::string& name, const char* text ) {
		limen::vfs::mkdir( FOLDER );
		const auto filename = FOLDER + name;
		limen::io::write( filename, limen::stl::string( text ) );
		limen::description::clear();
		return filename;
	}
	// a property read through a chain farthest first, as a struct's field is made from it
	template<typename T> T readChain( const limen::description::Description& d, const limen::stl::string& name, T field ) {
		auto chain = d.chain();
		std::reverse( chain.begin(), chain.end() );
		limen::description::read( chain, name, field );
		return field;
	}
}

// paths under a description's folder are stored relative, so its bytes read as another file (a pack entry) name what is beside that file
TEST(Description_ItsBytesReadTheSameWhereverTheyAre, {
	const auto json = parse( R"({ "name": "Moved", "assets": [ "./model.glb", "mdl://shared/thing.glb" ] })" );
	const auto bytes = limen::description::streamOf( json, "data://scenes/a/scene.json" );
	const auto relocated = limen::description::fromStream( bytes, nullptr, "scene://b" LIMEN_PACK_SUFFIX "/scene.json" );
	EXPECT_EQ( relocated.assets.size(), (size_t) 2 );
	if ( relocated.assets.size() == 2 ) {
		EXPECT_TRUE( relocated.assets[0].uri == "scene://b" LIMEN_PACK_SUFFIX "/model.glb" );
		EXPECT_TRUE( relocated.assets[1].uri == "mdl://shared/thing.glb" );
	}
	EXPECT_TRUE( relocated.source == "scene://b" LIMEN_PACK_SUFFIX "/scene.json" );
})
// a file's JSON, its bytes and a code-built description produce the same bytes (`test Description`)
TEST(Description_JsonStreamAndCodeMakeTheSameBytes, {
	const auto json = parse( R"({ "name": "Lamp", "type": "Object", "behaviors": [ "LightBehavior" ], "transform": { "position": [ 1, 2, 3 ] },
		"renderer": { "mode": "once" }, "metadata": { "light": { "power": 6, "color": [ 1, 0.5, 0.25 ], "type": "spot", "cascades": [ 4, 12 ] } } })" );
	const auto fromJson = limen::description::fromJson( json );
	const auto bytes = limen::description::toStream( fromJson );
	EXPECT_EQ( limen::description::valuesOf( fromJson.values ).size(), (size_t) 5 );

	const auto fromStream = limen::description::fromStream( bytes );
	EXPECT_TRUE( limen::description::toStream( fromStream ) == bytes );
	EXPECT_TRUE( fromStream.values.bytes == fromJson.values.bytes );

	limen::description::Builder builder;
	builder.name( "Lamp" ).type( "Object" ).behavior( "LightBehavior" ).position( { 1, 2, 3 } )
		.set( "light.cascades", limen::stl::vector<float>{ 4, 12 } ).set( "system.renderer.mode", "once" ).set( "light.type", "spot" )
		.set( "light.color", pod::Vector3f{ 1, 0.5f, 0.25f } ).set( "light.power", 6.0f );
	EXPECT_TRUE( builder.report().messages.empty() );
	EXPECT_TRUE( limen::description::toStream( builder.draft() ) == bytes );

	// its JSON written back reads as the same
	const auto again = limen::description::fromJson( limen::description::toJson( fromJson ) );
	EXPECT_TRUE( limen::description::toStream( again ) == bytes );
	EXPECT_EQ( limen::description::json( again.values, "system.renderer.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "once" ) );
	EXPECT_EQ( limen::description::toJson( fromJson )["renderer"]["mode"].as<limen::stl::string>( "" ), limen::stl::string( "once" ) ); // system keys at the root
})

// imports are prefabs in written order, each its own file's, not flattened; bound behaviors are its own, then its prefabs', breadth first (`test Description`)
TEST_WHEN(Description_ImportsArePrefabsInOrder, limen::unit_test::writable(), {
	writeFile( "a.json", R"({ "name": "A", "behaviors": [ "TimerBehavior" ], "metadata": { "light": { "power": 1 } } })" );
	writeFile( "b.json", R"({ "import": "./a.json", "behaviors": [ "RelayBehavior" ] })" );
	writeFile( "c.json", R"({ "behaviors": [ "CounterBehavior" ], "metadata": { "light": { "power": 3 } } })" );
	const auto instance = writeFile( "i.json", R"({ "imports": [ "./b.json", "./c.json" ], "behaviors": [ "LightBehavior" ] })" );
	limen::description::Report report;
	const auto* d = limen::description::load( instance, &report );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	EXPECT_TRUE( report.messages.empty() );
	EXPECT_EQ( d->prefabs.size(), (size_t) 2 );
	if ( d->prefabs.size() != 2 ) return;
	EXPECT_TRUE( d->prefabs[0]->source.ends_with( "b.json" ) );
	EXPECT_TRUE( d->prefabs[1]->source.ends_with( "c.json" ) );
	EXPECT_EQ( d->prefabs[0]->prefabs.size(), (size_t) 1 );
	EXPECT_TRUE( d->values.empty() ); // its prefabs' values stay theirs
	const auto chain = d->chain();
	EXPECT_EQ( chain.size(), (size_t) 4 );
	if ( chain.size() == 4 ) EXPECT_EQ( chain[3]->name, limen::stl::string( "A" ) );
	const auto bound = d->bound();
	EXPECT_EQ( bound.size(), (size_t) 4 );
	if ( bound.size() == 4 ) {
		EXPECT_TRUE( bound[0] == limen::instantiator::behaviorOf( "LightBehavior" ) );
		EXPECT_TRUE( bound[1] == limen::instantiator::behaviorOf( "RelayBehavior" ) );
		EXPECT_TRUE( bound[2] == limen::instantiator::behaviorOf( "CounterBehavior" ) );
		EXPECT_TRUE( bound[3] == limen::instantiator::behaviorOf( "TimerBehavior" ) );
	}
	EXPECT_FLOAT_EQ( readChain( *d, "light.power", 0.0f ), 3.0f ); // breadth first: c before a
	// cached: a second load returns the first
	EXPECT_TRUE( limen::description::load( instance ) == d );
})

// `system.*` properties come from the file's root, else its `system` block; a `system` under metadata is ignored (`test Description`)
TEST(Description_SystemPathsReadTheFilesRoot, {
	const auto d = limen::description::fromJson( parse( R"({ "renderer": { "mode": "once" }, "system": { "renderer": { "mode": "round robin" }, "hot reload": { "enabled": true } },
		"transform": { "position": [ 1, 2, 3 ], "track": true }, "metadata": { "system": { "transform": { "track": false } } } })" ) );
	EXPECT_EQ( limen::description::json( d.values, "system.renderer.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "once" ) );
	EXPECT_TRUE( limen::description::json( d.values, "system.hot reload.enabled" ).as<bool>( false ) );
	EXPECT_TRUE( limen::description::json( d.values, "system.transform.track" ).as<bool>( false ) );
	EXPECT_TRUE( ( d.transformSet & limen::description::Description::POSITION ) != 0 );
	EXPECT_FLOAT_EQ( d.transform.position[2], 3.0f );
})

// a file's legacy keys are upgraded once as it is built, only from what that file itself says: an instance without fov keeps its prefab's cone
// (`test Description`)
TEST_WHEN(Description_LegacyKeysAreUpgradedOnce, limen::unit_test::writable(), {
	writeFile( "spot.json", R"({ "behaviors": [ "LightBehavior" ], "metadata": { "light": { "fov": 60, "resolution": 512 } } })" );
	const auto plain = writeFile( "plain.json", R"({ "import": "./spot.json", "metadata": { "light": { "power": 5 } } })" );
	const auto wide = writeFile( "wide.json", R"({ "import": "./spot.json", "metadata": { "light": { "fov": 100 } } })" );
	const auto* a = limen::description::load( plain );
	const auto* b = limen::description::load( wide );
	EXPECT_TRUE( a && b );
	if ( !a || !b ) return;
	EXPECT_TRUE( ext::json::isNull( limen::description::json( a->values, "light.cone.outer" ) ) ); // no fov, no cone of its own
	EXPECT_FLOAT_EQ( readChain( *a, "light.cone.outer", 0.0f ), 30.0f );
	EXPECT_FLOAT_EQ( readChain( *a, "light.cone.inner", 0.0f ), 22.5f );
	EXPECT_FLOAT_EQ( readChain( *b, "light.cone.outer", 0.0f ), 50.0f );
	const auto resolution = readChain( *a, "light.resolution", pod::Vector2ui{ 0, 0 } );
	EXPECT_EQ( resolution[0], 512u ); EXPECT_EQ( resolution[1], 512u );
})

// a partly given vector sets only those components; the rest stay its prefab's (`test Description`)
TEST_WHEN(Description_APartialVectorKeepsThePrefabs, limen::unit_test::writable(), {
	writeFile( "coloured.json", R"({ "behaviors": [ "LightBehavior" ], "metadata": { "light": { "color": [ 0.1, 0.2, 0.3 ] } } })" );
	const auto green = writeFile( "green.json", R"({ "import": "./coloured.json", "metadata": { "light": { "color": [ null, 0.9 ] } } })" );
	const auto* d = limen::description::load( green );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	limen::description::Value value;
	EXPECT_TRUE( limen::description::find( d->values, limen::description::hashOf( "light.color" ), value ) );
	EXPECT_EQ( (int) value.mask, 2 );
	const auto color = readChain( *d, "light.color", pod::Vector3f{ 1, 1, 1 } );
	EXPECT_FLOAT_EQ( color[0], 0.1f ); EXPECT_FLOAT_EQ( color[1], 0.9f ); EXPECT_FLOAT_EQ( color[2], 0.3f );
	// the mask survives its bytes
	const auto again = limen::description::fromStream( limen::description::toStream( *d ) );
	EXPECT_TRUE( again.values.bytes == d->values.bytes );
	const auto json = limen::description::json( d->values, "light.color" );
	EXPECT_TRUE( json.is_array() && json[0].is_null() && !json[1].is_null() && json[2].is_null() );
})

// an instance's value, even the code's default, overrides its prefab's other value (`test Description`)
TEST_WHEN(Description_AnInstancesDefaultOverridesItsPrefab, limen::unit_test::writable(), {
	const auto* path = limen::description::path( "light.power" );
	EXPECT_TRUE( path != nullptr );
	if ( !path ) return;
	const float fallback = limen::property::fallback( *path->binding->table, *path->property ).as<float>( -1.0f );
	writeFile( "bright.json", R"({ "behaviors": [ "LightBehavior" ], "metadata": { "light": { "power": 50 } } })" );
	const auto plain = writeFile( "default.json", FMT_FORMAT( R"({{ "import": "./bright.json", "metadata": {{ "light": {{ "power": {} }} }} }})", fallback ).c_str() );
	const auto* d = limen::description::load( plain );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	limen::description::Value value;
	EXPECT_TRUE( limen::description::find( d->values, path->hash, value ) );
	EXPECT_FLOAT_EQ( readChain( *d, "light.power", -1.0f ), fallback );
})

// a value of a property this build lacks is skipped with a message as its bytes are read; the rest is read (`test Description`)
TEST(Description_AnUnknownPropertyIsSkippedWithAMessage, {
	limen::description::Builder builder;
	builder.name( "Lost" ).set( "light.power", 6.0f ).set( "light.shadows", true );
	auto bytes = limen::description::toStream( builder.draft() );
	const uint32_t hash = limen::description::hashOf( "light.power" ), unknown = 0x0BADF00Du;
	size_t hits = 0;
	for ( size_t i = 0; i + 4 <= bytes.size(); i += 4 ) if ( std::memcmp( &bytes[i], &hash, 4 ) == 0 ) { std::memcpy( &bytes[i], &unknown, 4 ); ++hits; }
	EXPECT_EQ( hits, (size_t) 1 );
	limen::description::Report report;
	const auto d = limen::description::fromStream( bytes, &report );
	EXPECT_EQ( report.messages.size(), (size_t) 1 );
	EXPECT_EQ( d.name, limen::stl::string( "Lost" ) );
	EXPECT_EQ( limen::description::valuesOf( d.values ).size(), (size_t) 1 );
	EXPECT_TRUE( limen::description::json( d.values, "light.shadows" ).as<bool>( false ) );
})

#if !LIMEN_ENV_DREAMCAST
// every shipped entity and scene file but graph exports builds: every key has an owner, and its bytes and JSON read back as the same description
// (`test Description`)
TEST(Description_EveryShippedFileBuilds, {
	const auto base = limen::vfs::resolveBase( "data://" );
	size_t files = 0;
	for ( const char* folder : { "entities", "scenes" } ) {
		for ( const auto& entry : std::filesystem::recursive_directory_iterator( ( base + folder ).c_str() ) ) {
			if ( !entry.is_regular_file() || entry.path().extension() != ".json" ) continue;
			const limen::stl::string relative = std::filesystem::relative( entry.path(), base.c_str() ).generic_string().c_str();
			if ( relative.find( "/zz_" ) != limen::stl::string::npos || entry.path().filename() == "graph.json" ) continue;
			const auto uri = "data://" + relative;
			++files;
			limen::description::Report report;
			limen::description::clear();
			const auto* d = limen::description::load( uri, &report );
			LIMEN_EXPECT_( d != nullptr, "EXPECT", "{} is not a description", uri );
			if ( !d ) continue;
			for ( const auto& message : report.messages ) LIMEN_EXPECT_( false, "EXPECT", "{}: {}", uri, message );
			for ( const auto& key : report.unclaimed ) LIMEN_EXPECT_( false, "EXPECT", "{}: {} has no owner", uri, key );
			const auto bytes = limen::description::toStream( *d );
			const auto fromBytes = limen::description::fromStream( bytes, nullptr, d->source );
			LIMEN_EXPECT_( limen::description::toStream( fromBytes ) == bytes, "EXPECT", "{}: its bytes read back as another", uri );
			auto again = limen::description::fromJson( limen::description::toJson( *d ), d->source );
			again.source = d->source;
			LIMEN_EXPECT_( limen::description::toStream( again ) == bytes, "EXPECT", "{}: its JSON reads back as another: {}", uri, ext::json::encode( limen::description::toJson( *d ) ) );
		}
	}
	EXPECT_GE( files, (size_t) 200 );
})
#endif

#include <limen/engine/scene/scene.h>
#include <limen/engine/object/object.h>
#include <limen/engine/property/entity.h>
#include <limen/ext/json/json.h>

namespace {
	// a test struct bound as a behavior's metadata is; a reload's changes are logged
	struct Reloadable {
		float a = 1.0f;
		pod::Vector3f b = { 0, 0, 0 };
		limen::stl::string c;
		static const limen::property::Table& properties() {
			using Self = Reloadable;
			static const auto table = limen::property::table<Self>( "zz reload", {
				LIMEN_PROPERTY( a, "zz reload.a", "a number" ),
				LIMEN_PROPERTY( b, "zz reload.b", "a vector" ),
				LIMEN_PROPERTY( c, "zz reload.c", "a name" ),
			} );
			return table;
		}
	};
	limen::stl::vector<limen::stl::string>& changedNames() { static limen::stl::vector<limen::stl::string> list; return list; }
	static limen::init::Registration reloadableBinding( []{ limen::property::bind<Reloadable>( []( limen::Entity&, const limen::property::Property& property ) { ::changedNames().emplace_back( property.name ); } ); } );
}

// entities are made from descriptions: none in the scene holds JSON once loaded; one is loaded from a test file here, since the scene's may still be
// loading as tests start (`test Description`)
TEST_WHEN(Description_NoEntityKeepsJson, !limen::scene::scenes.empty() && limen::unit_test::writable(), {
	auto& scene = limen::scene::current();
	const auto* lamp = limen::description::load( ::writeFile( "kept.json", R"({ "name": "Kept Lamp", "metadata": { "light": { "power": 5 } } })" ) );
	EXPECT_TRUE( lamp != nullptr );
	if ( !lamp ) return;
	auto& own = *new limen::Object;
	scene.addChild( own );
	own.load( *lamp );
	size_t entities = 0, withOrigin = 0;
	limen::stl::vector<limen::stl::string> withJson;
	const auto visit = [&]( limen::Entity* entity ) {
		if ( !entity ) return;
		++entities;
		if ( entity->hasComponent<ext::json::Value>() ) withJson.emplace_back( entity->name() );
		if ( limen::description::originOf( *entity ) ) ++withOrigin;
	};
	visit( &scene );
	scene.process( visit );
	EXPECT_GT( withOrigin, (size_t) 0 );
	EXPECT_TRUE( limen::description::originOf( own ) != nullptr && !own.hasComponent<ext::json::Value>() );
	for ( const auto& name : withJson ) LIMEN_EXPECT_( false, "EXPECT", "{} keeps JSON", name );
	own.queueDeletion();
})

// a transform composes its layers farthest first: a given part replaces, an offset adds, an anchor goes through the placement's
TEST(Description_ItsTransformIsItsLayersFarthestFirst, {
	using Description = limen::description::Description;
	limen::description::Builder own;
	own.position( { 1, 2, 3 } ).scale( { 2, 2, 2 } );
	limen::description::Builder offsetLayer;
	offsetLayer.position( { 0, 1, 0 } );
	auto offset = offsetLayer.build();
	offset.transformSet |= Description::OFFSET;
	limen::description::Builder anchorLayer;
	auto under = anchorLayer.build();
	under.anchor = "elsewhere";
	limen::description::Placement placement;
	placement.over = { std::make_shared<const Description>( std::move( offset ) ), std::make_shared<const Description>( std::move( under ) ) };
	limen::stl::string anchorName;
	placement.anchor = [&]( pod::Transform<>& transform, const Description& layer ) { anchorName = layer.anchor; transform.scale = { 3, 3, 3 }; };
	limen::Object entity;
	entity.load( std::make_shared<const Description>( own.build() ), std::move( placement ) );
	const auto& transform = entity.getComponent<pod::Transform<>>();
	EXPECT_FLOAT_EQ( transform.position.x, 1.0f ); EXPECT_FLOAT_EQ( transform.position.y, 3.0f ); EXPECT_FLOAT_EQ( transform.position.z, 3.0f );
	EXPECT_EQ( anchorName, limen::stl::string( "elsewhere" ) );
	EXPECT_FLOAT_EQ( transform.scale.x, 3.0f );
})

// an overlay of two layers loads as the two do: values (a partial vector's components over the rest), transform (an offset adds), flags, behaviors and
// nested deltas by ID; a layer over itself is unchanged (`test Description`)
TEST(Description_AnOverlayIsWhatItsLayersSay, {
	using Description = limen::description::Description;
	const auto under = limen::description::fromJson( parse( R"({ "behaviors": [ "LightBehavior" ], "transform": { "position": [ 1, 2, 3 ], "scale": [ 2, 2, 2 ] },
		"metadata": { "light": { "power": 1, "color": [ 0.1, 0.2, 0.3 ] }, "graph": { "nodes": { "n1": { "metadata": { "light": { "power": 2 } } } } } } })" ) );
	const auto over = limen::description::fromJson( parse( R"({ "behaviors": [ "TimerBehavior" ], "ignore": true, "transform": { "position": [ 0, 1, 0 ], "offset": true },
		"metadata": { "light": { "power": 5, "color": [ null, 0.9 ] }, "graph": { "nodes": { "n2": { "metadata": { "light": { "power": 7 } } }, "n1": { "metadata": { "light": { "shadows": false } } } } } } })" ) );
	auto merged = under;
	limen::description::overlay( merged, over );
	const limen::stl::vector<const Description*> layers{ &under, &over }, one{ &merged };
	for ( const char* name : { "light.power", "light.color" } ) EXPECT_TRUE( limen::description::jsonOf( one, name ) == limen::description::jsonOf( layers, name ) );
	const auto color = limen::description::json( merged.values, "light.color" );
	EXPECT_TRUE( color.is_array() && color.size() == 3 && !color[0].is_null() && !color[2].is_null() ); // whole again
	const auto apart = limen::description::placed( layers ), together = limen::description::placed( one );
	EXPECT_FLOAT_EQ( together.position.y, 3.0f ); EXPECT_FLOAT_EQ( together.position.y, apart.position.y ); EXPECT_FLOAT_EQ( together.scale.x, apart.scale.x );
	EXPECT_TRUE( ( merged.transformSet & Description::OFFSET ) == 0 );
	EXPECT_TRUE( merged.ignored() );
	EXPECT_EQ( merged.behaviors.size(), (size_t) 2 );
	EXPECT_EQ( merged.deltas.size(), (size_t) 2 );
	if ( merged.deltas.size() == 2 ) {
		EXPECT_TRUE( merged.deltas[0].id == limen::description::Id::of( limen::stl::string( "n1" ) ) );
		EXPECT_FLOAT_EQ( limen::description::json( merged.deltas[0].values, "light.power" ).as<float>( 0.0f ), 2.0f );
		EXPECT_FALSE( limen::description::json( merged.deltas[0].values, "light.shadows" ).as<bool>( true ) );
		EXPECT_FLOAT_EQ( limen::description::json( merged.deltas[1].values, "light.power" ).as<float>( 0.0f ), 7.0f );
	}
	// an offset over a layer with no transform stays an offset
	Description nowhere;
	limen::description::overlay( nowhere, over );
	EXPECT_TRUE( ( nowhere.transformSet & Description::OFFSET ) != 0 );
	auto again = under;
	limen::description::overlay( again, under );
	EXPECT_TRUE( limen::description::toStream( again ) == limen::description::toStream( under ) );
})

// a typed read takes layers farthest first, a partial vector over the rest; unset, another type or an unknown property returns false and leaves
// the value (`test Description`)
TEST(Description_ATypedReadIsItsLayersFarthestFirst, {
	using Description = limen::description::Description;
	const auto under = limen::description::fromJson( parse( R"({ "behaviors": [ "LightBehavior" ], "metadata": { "light": { "power": 1, "color": [ 0.1, 0.2, 0.3 ], "attenuation": [ 1, 2, 3 ] } } })" ) );
	const auto over = limen::description::fromJson( parse( R"({ "metadata": { "light": { "power": 5, "color": [ null, 0.9 ] } } })" ) );
	const limen::stl::vector<const Description*> layers{ &under, &over };
	float power = 0.0f;
	EXPECT_TRUE( limen::description::read( layers, "light.power", power ) );
	EXPECT_FLOAT_EQ( power, 5.0f );
	EXPECT_TRUE( limen::description::read( { &over, &under }, "light.power", power ) );
	EXPECT_FLOAT_EQ( power, 1.0f );
	pod::Vector3f color = { 1, 1, 1 };
	EXPECT_TRUE( limen::description::read( layers, "light.color", color ) );
	EXPECT_FLOAT_EQ( color[0], 0.1f ); EXPECT_FLOAT_EQ( color[1], 0.9f ); EXPECT_FLOAT_EQ( color[2], 0.3f );
	float attenuation[3] = {};
	EXPECT_TRUE( limen::description::read( layers, "light.attenuation", attenuation ) );
	EXPECT_FLOAT_EQ( attenuation[2], 3.0f );
	float range = 7.0f;
	EXPECT_FALSE( limen::description::read( layers, "light.range", range ) );
	EXPECT_FLOAT_EQ( range, 7.0f );
	int32_t wrong = 4;
	EXPECT_FALSE( limen::description::read( layers, "light.power", wrong ) );
	EXPECT_EQ( wrong, 4 );
	EXPECT_FALSE( limen::description::read( layers, "light.nothing", power ) );
	EXPECT_FLOAT_EQ( power, 1.0f );
})

// a reloaded file sets what changed, with its change handler called, resets what it no longer gives to the default, and leaves the rest
// (`test Description`)
TEST_WHEN(Description_HotReloadSetsWhatChanged, limen::unit_test::writable(), {
	const auto filename = writeFile( "reload.json", R"({ "metadata": { "zz reload": { "a": 2, "c": "x" } } })" );
	const auto* before = limen::description::load( filename );
	EXPECT_TRUE( before != nullptr );
	if ( !before ) return;
	limen::Object entity;
	entity.load( *before );
	auto& reloadable = entity.getComponent<Reloadable>();
	limen::description::load( entity, reloadable );
	EXPECT_FLOAT_EQ( reloadable.a, 2.0f ); EXPECT_EQ( reloadable.c, limen::stl::string( "x" ) );
	::changedNames().clear();
	writeFile( "reload.json", R"({ "metadata": { "zz reload": { "a": 2, "b": [ 0, 1, 0 ] } } })" );
	const auto* now = limen::description::load( filename );
	EXPECT_TRUE( now != nullptr && now != before );
	if ( !now ) return;
	EXPECT_EQ( limen::description::reload( entity, *now ), (size_t) 2 );
	EXPECT_EQ( ::changedNames().size(), (size_t) 2 );
	if ( ::changedNames().size() == 2 ) { EXPECT_EQ( ::changedNames()[0], limen::stl::string( "zz reload.b" ) ); EXPECT_EQ( ::changedNames()[1], limen::stl::string( "zz reload.c" ) ); }
	EXPECT_FLOAT_EQ( reloadable.a, 2.0f ); EXPECT_FLOAT_EQ( reloadable.b[1], 1.0f ); EXPECT_TRUE( reloadable.c.empty() );
	EXPECT_FALSE( entity.hasComponent<ext::json::Value>() );
})

// a layer over another description, a node's delta or an entry over its prefab's entity, makes no assets nor child files: listing them is refused as
// the file is read, naming the key (`test Description`)
TEST(Description_ALayersAssetsAreRefusedNamingTheKey, {
	limen::description::Report report;
	const auto d = limen::description::fromJson( parse( R"({ "metadata": { "graph": { "nodes": { "n3": { "assets": [ "/x/lamp.glb" ], "metadata": { "light": { "power": 2 } } } } } } })" ), "test://ds2/scene.json", "", &report );
	EXPECT_EQ( d.deltas.size(), (size_t) 1 );
	if ( d.deltas.size() == 1 ) { EXPECT_TRUE( d.deltas[0].assets.empty() ); EXPECT_FALSE( d.deltas[0].values.empty() ); }
	EXPECT_TRUE( std::any_of( report.messages.begin(), report.messages.end(), []( const limen::stl::string& m ) { return m.find( "n3" ) != limen::stl::string::npos; } ) );
	// an entity of its own file keeps its assets
	const auto own = limen::description::fromJson( parse( R"({ "entities": { "7": { "assets": [ "/x/lamp.glb" ] } } })" ), "test://ds2/room.json" );
	EXPECT_TRUE( own.entities.size() == 1 && own.entities[0].assets.size() == 1 );
})

// a reread of its file places an entity as its load did: an import's place with an offset over it (`test Description`)
TEST_WHEN(Description_AReloadPlacesAsALoadDoes, limen::unit_test::writable(), {
	writeFile( "placed.json", R"({ "transform": { "position": [ 5, 0, 0 ] } })" );
	const auto over = writeFile( "offset.json", R"({ "import": "./placed.json", "transform": { "offset": true, "position": [ 0, 1, 0 ] } })" );
	const auto* d = limen::description::load( over );
	if ( !d ) { EXPECT_TRUE( d != NULL ); return; }
	limen::Object entity;
	entity.load( *d );
	const auto& transform = entity.getComponent<pod::Transform<>>();
	EXPECT_NEAR( transform.position.x, 5.0f, 1.0e-5f ); EXPECT_NEAR( transform.position.y, 1.0f, 1.0e-5f );
	limen::description::reload( entity, *d );
	EXPECT_NEAR( transform.position.x, 5.0f, 1.0e-5f ); EXPECT_NEAR( transform.position.y, 1.0f, 1.0e-5f );
})

// an inline entity holds the layer it is made of: a description its parent owns outlives the parent's hold on it (`test Description`)
TEST_WHEN(Description_AnInlineEntityHoldsTheLayerItIsMadeOf, !limen::scene::scenes.empty(), {
	auto owned = std::make_shared<const limen::description::Description>( limen::description::fromJson( parse( R"({ "entities": { "1": { "name": "zz inline" } } })" ), "" ) );
	const std::weak_ptr<const limen::description::Description> held = owned;
	auto& parent = limen::instantiator::instantiate( "Object" ).as<limen::Object>();
	limen::scene::current().addChild( parent );
	limen::description::Placement placement;
	placement.start = false;
	parent.load( std::move( owned ), std::move( placement ) );
	EXPECT_EQ( parent.getChildren().size(), (size_t) 1 );
	parent.getComponent<limen::description::Origin>().own.clear(); // the parent lets go of it
	EXPECT_FALSE( held.expired() );
	parent.queueDeletion();
})
