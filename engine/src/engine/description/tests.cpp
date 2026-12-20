#include <uf/engine/description/description.h>
#include <uf/utils/tests/tests.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/utils/io/fmt.h>
#include <cstring>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/string/ext.h>
#include <algorithm>
#if !UF_ENV_DREAMCAST
#include <filesystem>
#endif

namespace {
	ext::json::Value parsed( const char* text ) { ext::json::Value v; ext::json::decode( v, uf::stl::string( text ) ); return v; }
	const uf::stl::string FOLDER = "user://tmp/description_test/";
	// a file of the test's (made again each run)
	uf::stl::string file( const uf::stl::string& name, const char* text ) {
		uf::vfs::mkdir( FOLDER );
		const auto filename = FOLDER + name;
		uf::io::write( filename, uf::stl::string( text ) );
		uf::description::clear();
		return filename;
	}
	// what a chain says of a property, its farthest first: as a struct's field is made from it
	template<typename T> T resolved( const uf::description::Description& d, const uf::stl::string& name, T field ) {
		const auto* path = uf::description::path( name );
		if ( !path ) return field;
		const auto chain = d.chain();
		for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) {
			uf::description::Value value;
			if ( uf::description::find( (*it)->values, path->hash, value ) ) uf::description::apply( value, *path, &field );
		}
		return field;
	}
}

// a description's bytes say what is under its file's folder from there: read as another file (a pack's entry), they name what is beside that
TEST(Description_ItsBytesReadTheSameWhereverTheyAre, {
	const auto json = parsed( R"({ "name": "Moved", "assets": [ "./model.glb", "mdl://shared/thing.glb" ] })" );
	const auto bytes = uf::description::streamOf( json, "data://scenes/a/scene.json" );
	const auto moved = uf::description::fromStream( bytes, nullptr, "scene://b.pack/scene.json" );
	EXPECT_EQ( moved.assets.size(), (size_t) 2 );
	if ( moved.assets.size() == 2 ) {
		EXPECT_TRUE( moved.assets[0].uri == "scene://b.pack/model.glb" );
		EXPECT_TRUE( moved.assets[1].uri == "mdl://shared/thing.glb" );
	}
	EXPECT_TRUE( moved.source == "scene://b.pack/scene.json" );
})
// what a file says, its bytes and what code says of it are one description, the same bytes (`test Description`)
TEST(Description_JsonStreamAndCodeMakeTheSameBytes, {
	const auto json = parsed( R"({ "name": "Lamp", "type": "Object", "behaviors": [ "LightBehavior" ], "transform": { "position": [ 1, 2, 3 ] },
		"renderer": { "mode": "once" }, "metadata": { "light": { "power": 6, "color": [ 1, 0.5, 0.25 ], "type": "spot", "cascades": [ 4, 12 ] } } })" );
	const auto fromJson = uf::description::fromJson( json );
	const auto bytes = uf::description::toStream( fromJson );
	EXPECT_EQ( uf::description::valuesOf( fromJson.values ).size(), (size_t) 5 );

	const auto fromStream = uf::description::fromStream( bytes );
	EXPECT_TRUE( uf::description::toStream( fromStream ) == bytes );
	EXPECT_TRUE( fromStream.values.bytes == fromJson.values.bytes );

	uf::description::Builder builder;
	builder.name( "Lamp" ).type( "Object" ).behavior( "LightBehavior" ).position( { 1, 2, 3 } )
		.set( "light.cascades", uf::stl::vector<float>{ 4, 12 } ).set( "system.renderer.mode", "once" ).set( "light.type", "spot" )
		.set( "light.color", pod::Vector3f{ 1, 0.5f, 0.25f } ).set( "light.power", 6.0f );
	EXPECT_TRUE( builder.report().messages.empty() );
	EXPECT_TRUE( uf::description::toStream( builder.description() ) == bytes );

	// (and as JSON again: what it writes is read as it was)
	const auto again = uf::description::fromJson( uf::description::toJson( fromJson ) );
	EXPECT_TRUE( uf::description::toStream( again ) == bytes );
	EXPECT_EQ( uf::description::json( again.values, "system.renderer.mode" ).as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
	EXPECT_EQ( uf::description::toJson( fromJson )["renderer"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "once" ) ); // (a system's at the root)
})

// its imports are its prefabs, in the order it says them, each its file's (not flattened); its behaviors bound are its own, then theirs, breadth first (`test Description`)
TEST(Description_ImportsArePrefabsInOrder, {
	file( "a.json", R"({ "name": "A", "behaviors": [ "TimerBehavior" ], "metadata": { "light": { "power": 1 } } })" );
	file( "b.json", R"({ "import": "./a.json", "behaviors": [ "RelayBehavior" ] })" );
	file( "c.json", R"({ "behaviors": [ "CounterBehavior" ], "metadata": { "light": { "power": 3 } } })" );
	const auto instance = file( "i.json", R"({ "imports": [ "./b.json", "./c.json" ], "behaviors": [ "LightBehavior" ] })" );
	uf::description::Report report;
	const auto* d = uf::description::load( instance, &report );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	EXPECT_TRUE( report.messages.empty() );
	EXPECT_EQ( d->prefabs.size(), (size_t) 2 );
	if ( d->prefabs.size() != 2 ) return;
	EXPECT_TRUE( d->prefabs[0]->source.ends_with( "b.json" ) );
	EXPECT_TRUE( d->prefabs[1]->source.ends_with( "c.json" ) );
	EXPECT_EQ( d->prefabs[0]->prefabs.size(), (size_t) 1 );
	EXPECT_TRUE( d->values.empty() ); // (what its prefabs say is theirs)
	const auto chain = d->chain();
	EXPECT_EQ( chain.size(), (size_t) 4 );
	if ( chain.size() == 4 ) EXPECT_EQ( chain[3]->name, uf::stl::string( "A" ) );
	const auto bound = d->bound();
	EXPECT_EQ( bound.size(), (size_t) 4 );
	if ( bound.size() == 4 ) {
		const auto& behaviors = *uf::instantiator::behaviors;
		EXPECT_TRUE( bound[0] == &behaviors.at( "LightBehavior" ) );
		EXPECT_TRUE( bound[1] == &behaviors.at( "RelayBehavior" ) );
		EXPECT_TRUE( bound[2] == &behaviors.at( "CounterBehavior" ) );
		EXPECT_TRUE( bound[3] == &behaviors.at( "TimerBehavior" ) );
	}
	EXPECT_FLOAT_EQ( resolved( *d, "light.power", 0.0f ), 3.0f ); // (c is read before a: breadth first)
	// (and read once: a second load is the first's)
	EXPECT_TRUE( uf::description::load( instance ) == d );
})

// a `system.*` property is what the file says at its root (where its root says nothing of it, its `system` block); its metadata's `system` is not read (`test Description`)
TEST(Description_SystemPathsReadTheFilesRoot, {
	const auto d = uf::description::fromJson( parsed( R"({ "renderer": { "mode": "once" }, "system": { "renderer": { "mode": "round robin" }, "hot reload": { "enabled": true } },
		"transform": { "position": [ 1, 2, 3 ], "track": true }, "metadata": { "system": { "transform": { "track": false } } } })" ) );
	EXPECT_EQ( uf::description::json( d.values, "system.renderer.mode" ).as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
	EXPECT_TRUE( uf::description::json( d.values, "system.hot reload.enabled" ).as<bool>( false ) );
	EXPECT_TRUE( uf::description::json( d.values, "system.transform.track" ).as<bool>( false ) );
	EXPECT_TRUE( ( d.transformSet & uf::description::Description::POSITION ) != 0 );
	EXPECT_FLOAT_EQ( d.transform.position[2], 3.0f );
})

// an older file's keys are made as the tables read them as it is built, of what that file says itself: an instance that says no fov keeps its prefab's
// cone (`test Description`)
TEST(Description_LegacyKeysAreUpgradedOnce, {
	file( "spot.json", R"({ "behaviors": [ "LightBehavior" ], "metadata": { "light": { "fov": 60, "resolution": 512 } } })" );
	const auto plain = file( "plain.json", R"({ "import": "./spot.json", "metadata": { "light": { "power": 5 } } })" );
	const auto wide = file( "wide.json", R"({ "import": "./spot.json", "metadata": { "light": { "fov": 100 } } })" );
	const auto* a = uf::description::load( plain );
	const auto* b = uf::description::load( wide );
	EXPECT_TRUE( a && b );
	if ( !a || !b ) return;
	EXPECT_TRUE( ext::json::isNull( uf::description::json( a->values, "light.cone.outer" ) ) ); // (it says no fov: none made)
	EXPECT_FLOAT_EQ( resolved( *a, "light.cone.outer", 0.0f ), 30.0f );
	EXPECT_FLOAT_EQ( resolved( *a, "light.cone.inner", 0.0f ), 22.5f );
	EXPECT_FLOAT_EQ( resolved( *b, "light.cone.outer", 0.0f ), 50.0f );
	const auto resolution = resolved( *a, "light.resolution", pod::Vector2ui{ 0, 0 } );
	EXPECT_EQ( resolution[0], 512u ); EXPECT_EQ( resolution[1], 512u );
})

// a vector said in part says those of its components: the rest are its prefab's (`test Description`)
TEST(Description_APartialVectorKeepsThePrefabs, {
	file( "coloured.json", R"({ "behaviors": [ "LightBehavior" ], "metadata": { "light": { "color": [ 0.1, 0.2, 0.3 ] } } })" );
	const auto green = file( "green.json", R"({ "import": "./coloured.json", "metadata": { "light": { "color": [ null, 0.9 ] } } })" );
	const auto* d = uf::description::load( green );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	uf::description::Value value;
	EXPECT_TRUE( uf::description::find( d->values, uf::description::hashOf( "light.color" ), value ) );
	EXPECT_EQ( (int) value.mask, 2 );
	const auto color = resolved( *d, "light.color", pod::Vector3f{ 1, 1, 1 } );
	EXPECT_FLOAT_EQ( color[0], 0.1f ); EXPECT_FLOAT_EQ( color[1], 0.9f ); EXPECT_FLOAT_EQ( color[2], 0.3f );
	// (its bytes say the same)
	const auto again = uf::description::fromStream( uf::description::toStream( *d ) );
	EXPECT_TRUE( again.values.bytes == d->values.bytes );
	const auto json = uf::description::json( d->values, "light.color" );
	EXPECT_TRUE( json.is_array() && json[0].is_null() && !json[1].is_null() && json[2].is_null() );
})

// what an instance says is kept, its code's default too: over its prefab's other value (`test Description`)
TEST(Description_ADefaultSaidOverAPrefabIsKept, {
	const auto* path = uf::description::path( "light.power" );
	EXPECT_TRUE( path != nullptr );
	if ( !path ) return;
	const float fallback = uf::property::fallback( *path->binding->table, *path->property ).as<float>( -1.0f );
	file( "bright.json", R"({ "behaviors": [ "LightBehavior" ], "metadata": { "light": { "power": 50 } } })" );
	const auto plain = file( "default.json", FMT_FORMAT( R"({{ "import": "./bright.json", "metadata": {{ "light": {{ "power": {} }} }} }})", fallback ).c_str() );
	const auto* d = uf::description::load( plain );
	EXPECT_TRUE( d != nullptr );
	if ( !d ) return;
	uf::description::Value value;
	EXPECT_TRUE( uf::description::find( d->values, path->hash, value ) );
	EXPECT_FLOAT_EQ( resolved( *d, "light.power", -1.0f ), fallback );
})

// a value of a property this build does not have (a table lost it) is passed over as its bytes are read, with a message; the rest is read (`test Description`)
TEST(Description_AnUnknownPropertyIsSkippedWithAMessage, {
	uf::description::Builder builder;
	builder.name( "Lost" ).set( "light.power", 6.0f ).set( "light.shadows", true );
	auto bytes = uf::description::toStream( builder.description() );
	const uint32_t hash = uf::description::hashOf( "light.power" ), lost = 0x0BADF00Du;
	size_t replaced = 0;
	for ( size_t i = 0; i + 4 <= bytes.size(); i += 4 ) if ( std::memcmp( &bytes[i], &hash, 4 ) == 0 ) { std::memcpy( &bytes[i], &lost, 4 ); ++replaced; }
	EXPECT_EQ( replaced, (size_t) 1 );
	uf::description::Report report;
	const auto d = uf::description::fromStream( bytes, &report );
	EXPECT_EQ( report.messages.size(), (size_t) 1 );
	EXPECT_EQ( d.name, uf::stl::string( "Lost" ) );
	EXPECT_EQ( uf::description::valuesOf( d.values ).size(), (size_t) 1 );
	EXPECT_TRUE( uf::description::json( d.values, "light.shadows" ).as<bool>( false ) );
})

#if !UF_ENV_DREAMCAST
// every entity file and scene shipped (not a graph's export) builds: what it says has an owner, its bytes and its JSON read back as the same
// description (`test Description`)
TEST(Description_EveryShippedFileBuilds, {
	const auto base = uf::vfs::resolveBase( "data://" );
	size_t files = 0;
	for ( const char* folder : { "entities", "scenes" } ) {
		for ( const auto& entry : std::filesystem::recursive_directory_iterator( ( base + folder ).c_str() ) ) {
			if ( !entry.is_regular_file() || entry.path().extension() != ".json" ) continue;
			const uf::stl::string relative = std::filesystem::relative( entry.path(), base.c_str() ).generic_string().c_str();
			if ( relative.find( "/zz_" ) != uf::stl::string::npos || entry.path().filename() == "graph.json" ) continue;
			const auto uri = "data://" + relative;
			++files;
			uf::description::Report report;
			uf::description::clear();
			const auto* d = uf::description::load( uri, &report );
			UF_EXPECT_( d != nullptr, "EXPECT", "{} is not a description", uri );
			if ( !d ) continue;
			for ( const auto& message : report.messages ) UF_EXPECT_( false, "EXPECT", "{}: {}", uri, message );
			for ( const auto& key : report.unclaimed ) UF_EXPECT_( false, "EXPECT", "{}: {} has no owner", uri, key );
			const auto bytes = uf::description::toStream( *d );
			const auto streamed = uf::description::fromStream( bytes, nullptr, d->source );
			UF_EXPECT_( uf::description::toStream( streamed ) == bytes, "EXPECT", "{}: its bytes read back as another", uri );
			auto again = uf::description::fromJson( uf::description::toJson( *d ), d->source );
			again.source = d->source;
			UF_EXPECT_( uf::description::toStream( again ) == bytes, "EXPECT", "{}: its JSON reads back as another: {}", uri, ext::json::encode( uf::description::toJson( *d ) ) );
		}
	}
	EXPECT_GE( files, (size_t) 200 );
})
#endif

#include <uf/engine/scene/scene.h>
#include <uf/engine/object/object.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/serialize/serializer.h>

namespace {
	// a struct of the tests' own, bound as a behavior's metadata is: what a reload sets is told
	struct Reloaded {
		float a = 1.0f;
		pod::Vector3f b = { 0, 0, 0 };
		uf::stl::string c;
		static const uf::property::Table& properties() {
			using Self = Reloaded;
			static const auto table = uf::property::table<Self>( "zz reload", {
				UF_PROPERTY( a, "zz reload.a", "a number" ),
				UF_PROPERTY( b, "zz reload.b", "a vector" ),
				UF_PROPERTY( c, "zz reload.c", "a name" ),
			} );
			return table;
		}
	};
	uf::stl::vector<uf::stl::string>& told() { static uf::stl::vector<uf::stl::string> list; return list; }
	static uf::StaticInitialization reloadedProperties( []{ uf::property::bind<Reloaded>( []( uf::Entity&, const uf::property::Property& property ) { ::told().emplace_back( property.name ); } ); } );
}

// what an entity is made from is its description: no entity of the scene keeps JSON once it is loaded (`test Description`)
TEST_WHEN(Description_NoEntityKeepsJson, !uf::scene::scenes.empty(), {
	auto& scene = uf::scene::getCurrentScene();
	size_t entities = 0, made = 0;
	uf::stl::vector<uf::stl::string> holding;
	const auto look = [&]( uf::Entity* entity ) {
		if ( !entity ) return;
		++entities;
		if ( entity->hasComponent<uf::Serializer>() ) holding.emplace_back( entity->getName() );
		if ( uf::description::originOf( *entity ) ) ++made;
	};
	look( &scene );
	scene.process( look );
	EXPECT_GT( made, (size_t) 0 );
	for ( const auto& name : holding ) UF_EXPECT_( false, "EXPECT", "{} keeps JSON", name );
})

// its file read again: what it says otherwise now is set (what it makes again told), what it no longer says is its default again, the rest is left (`test Description`)
TEST(Description_HotReloadSetsWhatChanged, {
	const auto filename = file( "reload.json", R"({ "metadata": { "zz reload": { "a": 2, "c": "x" } } })" );
	const auto* before = uf::description::load( filename );
	EXPECT_TRUE( before != nullptr );
	if ( !before ) return;
	uf::Object entity;
	uf::description::make( entity, *before );
	auto& reloaded = entity.getComponent<Reloaded>();
	uf::description::load( entity, reloaded );
	EXPECT_FLOAT_EQ( reloaded.a, 2.0f ); EXPECT_EQ( reloaded.c, uf::stl::string( "x" ) );
	::told().clear();
	file( "reload.json", R"({ "metadata": { "zz reload": { "a": 2, "b": [ 0, 1, 0 ] } } })" );
	const auto* now = uf::description::load( filename );
	EXPECT_TRUE( now != nullptr && now != before );
	if ( !now ) return;
	EXPECT_EQ( uf::description::reload( entity, *now ), (size_t) 2 );
	EXPECT_EQ( ::told().size(), (size_t) 2 );
	if ( ::told().size() == 2 ) { EXPECT_EQ( ::told()[0], uf::stl::string( "zz reload.b" ) ); EXPECT_EQ( ::told()[1], uf::stl::string( "zz reload.c" ) ); }
	EXPECT_FLOAT_EQ( reloaded.a, 2.0f ); EXPECT_FLOAT_EQ( reloaded.b[1], 1.0f ); EXPECT_TRUE( reloaded.c.empty() );
	EXPECT_FALSE( entity.hasComponent<uf::Serializer>() );
})
