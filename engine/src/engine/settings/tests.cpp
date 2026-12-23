#include <limen/engine/settings/settings.h>
#include <limen/engine/ext.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/io/file.h>
#include <limen/utils/renderer/backend.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/inputs.h>

#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
#if !LIMEN_ENV_DREAMCAST
#include <filesystem>
#endif

namespace {
	template<typename T> ext::json::Value json( const T& x ) { ext::json::Value v; v = x; return v; }
	// a block of the tests' own (tests.block): what a subsystem's settings are
	struct Block {
		int32_t number = 0;
		limen::stl::string name = "code";
		bool flag = false;
		pod::Vector3f vector = { 1, 2, 3 };
		float view = 0, renderer = 0, launch = 0;
		static const limen::property::Table& properties() {
			using Self = Block;
			static const auto table = limen::property::table<Self>( "block", {
				LIMEN_PROPERTY( number, "number", "a number" ).range( 0, 10 ).effects( limen::settings::MENU ),
				LIMEN_PROPERTY( name, "name", "a name" ),
				LIMEN_PROPERTY( flag, "flag", "a flag" ),
				LIMEN_PROPERTY( vector, "vector", "a vector" ),
				LIMEN_PROPERTY( view, "apply.view", "the view's" ).effects( limen::settings::VIEW_AGAIN ),
				LIMEN_PROPERTY( renderer, "apply.renderer", "the renderer's" ).effects( limen::settings::RENDERER_AGAIN ),
				LIMEN_PROPERTY( launch, "apply.launch", "the next launch's" ).effects( limen::settings::NEXT_LAUNCH ),
			} );
			return table;
		}
	};
	bool fileHas( const limen::stl::string& file, const limen::stl::string& name, ext::json::Value& value ) {
		limen::stl::string text;
		if ( !limen::io::readAsString( text, file ) ) return false;
		for ( const auto& line : limen::string::split( text, "\n" ) ) { limen::stl::string n; if ( limen::settings::parse( line, n, value ) && n == name ) return true; }
		return false;
	}
}

// a line of user.cfg is `name value`: the name quoted if it has a space, the value JSON or else a word (`test Settings`)
TEST(Settings_ALineIsANameAndAValueAsJSONOrAWord, {
	limen::stl::string name; ext::json::Value value;
	EXPECT_TRUE( limen::settings::parse( "engine.audio.volumes.sfx 0.5", name, value ) );
	EXPECT_EQ( name, limen::stl::string( "engine.audio.volumes.sfx" ) ); EXPECT_FLOAT_EQ( value.as<float>(), 0.5f );
	EXPECT_TRUE( limen::settings::parse( "  window.size [ 1920, 1080 ]\r", name, value ) );
	EXPECT_EQ( ext::json::encode( value ), limen::stl::string( "[1920,1080]" ) );
	EXPECT_TRUE( limen::settings::parse( "window.mode fullscreen", name, value ) );
	EXPECT_EQ( value.as<limen::stl::string>(), limen::stl::string( "fullscreen" ) );
	EXPECT_TRUE( limen::settings::parse( "\"engine.memory pool.size\" \"512 MiB\"", name, value ) );
	EXPECT_EQ( name, limen::stl::string( "engine.memory pool.size" ) ); EXPECT_EQ( value.as<limen::stl::string>(), limen::stl::string( "512 MiB" ) );
	EXPECT_FALSE( limen::settings::parse( "// a comment", name, value ) ); EXPECT_TRUE( name.empty() );
	EXPECT_FALSE( limen::settings::parse( "   ", name, value ) );
	EXPECT_FALSE( limen::settings::parse( "window.mode", name, value ) ); EXPECT_EQ( name, limen::stl::string( "window.mode" ) );

	// what is written reads back
	ext::json::Value size; ext::json::decode( size, limen::stl::string( "[1280,720]" ) );
	EXPECT_TRUE( limen::settings::parse( limen::settings::line( "engine.memory pool.size", size ), name, value ) );
	EXPECT_EQ( name, limen::stl::string( "engine.memory pool.size" ) ); EXPECT_TRUE( value == size );
})

// a setting set is in limen::config, kept as the user's (saved) and its hook is called; reset takes it back out (`test Settings`)
TEST_WHEN(Settings_ASetIsKeptAndHookedAndAResetTakesItOut, limen::unit_test::writable(), {
	const limen::stl::string name = "tests.settings.value";
	const auto user = limen::settings::user;
	limen::settings::user = "user://tmp/settings_test.cfg";

	ext::json::Value heard;
	limen::stl::string told;
	size_t hook = limen::hook::add( "settings:" + name, [&]( limen::settings::Changed& changed ){ told = changed.name; heard = limen::settings::get( changed.name ); } );
	EXPECT_EQ( limen::settings::set( name, ::json( 3 ) ), limen::stl::string( "" ) );
	EXPECT_EQ( limen::settings::get( name ).as<int>(), 3 );
	EXPECT_TRUE( ext::json::isNull( limen::settings::fallback( name ) ) );
	EXPECT_TRUE( limen::settings::changed( name ) );
	EXPECT_EQ( told, name ); EXPECT_EQ( heard.as<int>(), 3 ); // (its hook hears it once it is the setting's)
	limen::stl::string saved; limen::io::readAsString( saved, limen::settings::user );
	EXPECT_TRUE( saved.find( name + " 3\n" ) != limen::stl::string::npos );

	// not kept: in limen::config only
	EXPECT_EQ( limen::settings::set( name, ::json( 4 ), false ), limen::stl::string( "" ) );
	EXPECT_EQ( limen::settings::get( name ).as<int>(), 4 ); EXPECT_EQ( heard.as<int>(), 4 );

	limen::settings::reset( name );
	EXPECT_TRUE( ext::json::isNull( limen::settings::get( name ) ) );
	EXPECT_FALSE( limen::settings::changed( name ) );
	EXPECT_FALSE( limen::config["tests"]["settings"].contains( "value" ) );
	limen::io::readAsString( saved, limen::settings::user );
	EXPECT_TRUE( saved.find( name ) == limen::stl::string::npos );

	limen::hook::remove( "settings:" + name, hook );
	limen::config.erase( "tests" );
	limen::settings::user = user;
})

// a declared setting takes only what it may be, and one that makes the view again asks for it (`test Settings`)
TEST(Settings_ADeclaredSettingTakesWhatItMayBe, {
	const limen::stl::string name = "tests.settings.declared";
	const auto user = limen::settings::user;
	limen::settings::user = "";
	ext::json::Value range; range["min"] = 0; range["max"] = 1;
	limen::settings::declare( { name, "a test's", limen::settings::Apply::VIEW, range } );

	EXPECT_FALSE( limen::settings::set( name, ::json( 2 ) ).empty() );
	EXPECT_FALSE( limen::settings::set( name, ::json( "loud" ) ).empty() );
	EXPECT_TRUE( ext::json::isNull( limen::settings::get( name ) ) );
	const bool resized = limen::renderer::states::resized;
	limen::renderer::states::resized = false;
	EXPECT_EQ( limen::settings::set( name, ::json( 0.5 ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::renderer::states::resized );
	limen::renderer::states::resized = resized;

	// what it is bound to is called once a change, and let go when it is declared again or undeclared
	int calls = 0;
	ext::json::Value modes; ext::json::decode( modes, limen::stl::string( "[\"windowed\",\"fullscreen\"]" ) );
	limen::settings::declare( { name, "a test's", limen::settings::Apply::LIVE, modes }, [&]( limen::settings::Changed& ){ calls += 100; } );
	limen::settings::declare( { name, "a test's", limen::settings::Apply::LIVE, modes }, [&]( limen::settings::Changed& changed ){ ++calls; EXPECT_EQ( limen::settings::get( changed.name ).as<limen::stl::string>(), limen::stl::string( "fullscreen" ) ); } );
	EXPECT_FALSE( limen::settings::set( name, ::json( "sideways" ) ).empty() );
	EXPECT_EQ( limen::settings::set( name, ::json( "fullscreen" ) ), limen::stl::string( "" ) );
	EXPECT_EQ( calls, 1 );

	limen::settings::undeclare( name );
	EXPECT_TRUE( limen::settings::find( name ) == NULL );
	limen::settings::reset( name );
	EXPECT_EQ( calls, 1 );
	limen::config.erase( "tests" );
	limen::settings::user = user;
})

// every change is told once more under settings:Changed (a family of them: input.binds.*), a reset that takes one out too (`test Settings`)
TEST(Settings_EveryChangeIsToldUnderChanged, {
	const auto user = limen::settings::user;
	limen::settings::user = "";
	limen::stl::vector<limen::stl::string> heard;
	size_t hook = limen::hook::add( "settings:Changed", [&]( limen::settings::Changed& changed ){ heard.emplace_back( changed.name + "=" + ext::json::encode( limen::settings::get( changed.name ) ) ); } );
	limen::settings::set( "tests.settings.family.a", ::json( 1 ) );
	limen::settings::set( "tests.settings.family.a", ::json( 1 ) ); // (the same: nothing)
	limen::settings::reset( "tests.settings.family.a" );
	limen::hook::remove( "settings:Changed", hook );
	EXPECT_EQ( (int) heard.size(), 2 );
	if ( heard.size() == 2 ) { EXPECT_EQ( heard[0], limen::stl::string( "tests.settings.family.a=1" ) ); EXPECT_EQ( heard[1], limen::stl::string( "tests.settings.family.a=null" ) ); }
	limen::config.erase( "tests" );
	limen::settings::user = user;
})

// a bind's key is a key's or a pad button's name, any case (`test Settings`)
TEST(Settings_ABindsKeyIsAKeysOrAPadButtonsName, {
	limen::stl::string name;
	EXPECT_TRUE( limen::inputs::bindable( "w", &name ) ); EXPECT_EQ( name, limen::stl::string( "W" ) );
	EXPECT_TRUE( limen::inputs::bindable( "lshift", &name ) ); EXPECT_EQ( name, limen::stl::string( "LShift" ) );
	EXPECT_TRUE( limen::inputs::bindable( "PAD.Right_Trigger", &name ) ); EXPECT_EQ( name, limen::stl::string( "pad.right_trigger" ) );
	EXPECT_TRUE( limen::inputs::bindable( "right_hand.a", &name ) ); EXPECT_EQ( name, limen::stl::string( "right_hand.a" ) );
	EXPECT_FALSE( limen::inputs::bindable( "R_TRIGGER" ) ); // (the old names are gone)
	EXPECT_TRUE( limen::inputs::bindable( "Mouse2" ) );
	EXPECT_FALSE( limen::inputs::bindable( "Nope" ) );
})

#if !LIMEN_ENV_DREAMCAST
// a block is read from limen::config as the realms lay it: what ships (its files in name order), the user's over it, the launch's over that; what none sets is its default (`test Settings`)
TEST_WHEN(Settings_ABlockIsReadAsTheRealmsLayIt, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/settings_realms/", user = "user://tmp/settings_realms.cfg";
	std::filesystem::remove_all( limen::vfs::resolveBase( folder ).c_str() );
	EXPECT_TRUE( limen::vfs::mkdir( folder ) );
	limen::io::write( folder + "a.json", limen::stl::string( R"({ "tests": { "block": { "number": 1, "name": "shipped", "vector": [ 4, 5, 6 ] } } })" ) );
	limen::io::write( folder + "b.json", limen::stl::string( R"({ "tests": { "block": { "flag": true, "number": 3 } } })" ) ); // (after a.json: over it)
	limen::io::write( user, limen::stl::string( "// the user's\ntests.block.number 7\n" ) );
	limen::stl::map<limen::stl::string, ext::json::Value> users;
	auto tree = limen::settings::layered( folder, user, { "--tests.block.name=launch", "--tests.block.vector=[7,8]", "unsaid" }, &users );
	EXPECT_EQ( (int) users.size(), 1 );

	limen::config["tests"] = tree["tests"];
	Block block;
	limen::settings::add( "tests.block", block );
	EXPECT_EQ( block.number, 7 ); // (the user's over b.json's over a.json's)
	EXPECT_EQ( block.name, limen::stl::string( "launch" ) ); // (the launch's over what ships)
	EXPECT_TRUE( block.flag );
	EXPECT_FLOAT_EQ( block.vector.x, 7.0f ); EXPECT_FLOAT_EQ( block.vector.y, 8.0f ); EXPECT_FLOAT_EQ( block.vector.z, 3.0f ); // (the launch's replaced what shipped: its rest the default's)
	EXPECT_FLOAT_EQ( block.view, 0.0f );
	EXPECT_EQ( limen::settings::get( "tests.block.number" ).as<int>(), 7 );

	// limen::config read again: what it no longer has is its default
	limen::config["tests"]["block"].erase( "flag" );
	limen::settings::refresh( "tests.block.flag" );
	EXPECT_FALSE( block.flag );

	limen::settings::remove( &block );
	EXPECT_TRUE( limen::settings::find( "tests.block.number" ) == NULL );
	limen::config.erase( "tests" );
	std::filesystem::remove_all( limen::vfs::resolveBase( folder ).c_str() );
	limen::vfs::remove( user );
})
#endif

// a block's property set is its struct's at once, kept in the user's file as `name value` (read back as it was), and a reset takes it out: its default again (`test Settings`)
TEST_WHEN(Settings_ABlocksSetIsKeptAsTheUsersAndAResetTakesItOut, limen::unit_test::writable(), {
	const auto user = limen::settings::user;
	limen::settings::user = "user://tmp/settings_block.cfg";
	Block block;
	limen::settings::add( "tests.block", block );

	EXPECT_FALSE( limen::settings::set( "tests.block.number", ::json( 11 ) ).empty() ); // (out of its range)
	EXPECT_FALSE( limen::settings::set( "tests.block.flag", ::json( "loud" ) ).empty() ); // (not one of its kind)
	EXPECT_FALSE( block.flag ); EXPECT_EQ( block.number, 0 );
	EXPECT_EQ( limen::settings::set( "tests.block.number", ::json( 5 ) ), limen::stl::string( "" ) );
	EXPECT_EQ( block.number, 5 );
	EXPECT_TRUE( limen::settings::changed( "tests.block.number" ) );
	ext::json::Value saved;
	EXPECT_TRUE( ::fileHas( limen::settings::user, "tests.block.number", saved ) );
	EXPECT_EQ( saved.as<int>( -1 ), 5 );
	EXPECT_EQ( limen::settings::set( "tests.block.vector", ext::json::decode( saved, limen::stl::string( "[ 0, 1 ]" ) ) ), limen::stl::string( "" ) );
	EXPECT_FLOAT_EQ( block.vector.y, 1.0f ); EXPECT_FLOAT_EQ( block.vector.z, 3.0f );

	limen::settings::reset( "tests.block.number" );
	limen::settings::reset( "tests.block.vector" );
	EXPECT_EQ( block.number, 0 ); EXPECT_FLOAT_EQ( block.vector.y, 2.0f ); // (nothing ships them: their defaults)
	EXPECT_FALSE( limen::settings::changed( "tests.block.number" ) );
	EXPECT_FALSE( ::fileHas( limen::settings::user, "tests.block.number", saved ) );
	EXPECT_EQ( limen::settings::fallback( "tests.block.name" ).as<limen::stl::string>( "" ), limen::stl::string( "code" ) ); // (not shipped: its default)

	limen::settings::remove( &block );
	limen::config.erase( "tests" );
	limen::settings::user = user;
})

// a change of a block's property takes per its apply (the view rebuilt, the renderer restarted: a backend's own only while it draws) and is told: its block's, its hook;
// the menu's are declared, and a declared one a block has is its property (`test Settings`)
TEST(Settings_ABlocksPropertyTakesPerItsApply, {
	const auto user = limen::settings::user;
	limen::settings::user = "";
	Block block, elsewhere;
	limen::stl::vector<limen::stl::string> told;
	limen::settings::add( { "tests.block", &Block::properties(), &block, "", [&]( const limen::property::Property& p ){ told.emplace_back( p.name ); } } );
	limen::settings::add( { "tests.elsewhere", &Block::properties(), &elsewhere, "no such backend", {} } );
	float heard = -1.0f;
	size_t hook = limen::hook::add( "settings:tests.block.apply.view", [&]( limen::settings::Changed& ){ heard = block.view; } ); // the struct is the truth
	limen::stl::string name;
	limen::renderer::restartAsked( name ); // (none asked before)

	const bool resized = limen::renderer::states::resized;
	limen::renderer::states::resized = false;
	EXPECT_EQ( limen::settings::set( "tests.block.apply.view", ::json( 1 ), false ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::renderer::states::resized );
	EXPECT_FALSE( limen::renderer::restartAsked( name ) );
	EXPECT_EQ( (int) told.size(), 1 ); if ( !told.empty() ) EXPECT_EQ( told[0], limen::stl::string( "apply.view" ) );
	EXPECT_FLOAT_EQ( heard, 1.0f );
	limen::renderer::states::resized = false;
	EXPECT_EQ( limen::settings::set( "tests.block.apply.renderer", ::json( 1 ), false ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::renderer::restartAsked( name ) ); // (asked, and forgotten here)
	EXPECT_EQ( limen::settings::set( "tests.elsewhere.apply.renderer", ::json( 1 ), false ), limen::stl::string( "" ) );
	EXPECT_FALSE( limen::renderer::restartAsked( name ) ); // (another backend's)
	EXPECT_EQ( limen::settings::set( "tests.block.apply.launch", ::json( 1 ), false ), limen::stl::string( "" ) );
	EXPECT_FALSE( limen::renderer::restartAsked( name ) ); EXPECT_FALSE( limen::renderer::states::resized );
	EXPECT_TRUE( limen::settings::find( "tests.block.apply.launch" ) && limen::settings::find( "tests.block.apply.launch" )->apply == limen::settings::Apply::LAUNCH );
	EXPECT_EQ( limen::settings::set( "tests.block.apply.launch", ::json( 1 ), false ), limen::stl::string( "" ) ); // (the same: nothing told)
	EXPECT_EQ( (int) told.size(), 3 );
	limen::renderer::states::resized = resized;

	// the menu's
	EXPECT_TRUE( limen::settings::find( "tests.block.number" ) && limen::settings::find( "tests.block.number" )->menu );
	EXPECT_TRUE( limen::settings::find( "tests.block.name" ) && !limen::settings::find( "tests.block.name" )->menu );
	bool number = false, other = false;
	for ( const auto* setting : limen::settings::declared() ) { number = number || setting->name == "tests.block.number"; other = other || setting->name == "tests.block.name"; }
	EXPECT_TRUE( number ); EXPECT_FALSE( other );
	// a declared one a block has: its hook bound, the rest its property's
	int calls = 0;
	limen::settings::declare( { "tests.block.name", "another's" }, [&]( limen::settings::Changed& ){ ++calls; } );
#if !LIMEN_ENV_DREAMCAST // (the Dreamcast drops properties' descriptions)
	EXPECT_EQ( limen::settings::find( "tests.block.name" )->description, limen::stl::string( "a name" ) );
#endif
	EXPECT_EQ( limen::settings::set( "tests.block.name", ::json( "x" ), false ), limen::stl::string( "" ) );
	EXPECT_EQ( calls, 1 ); EXPECT_EQ( block.name, limen::stl::string( "x" ) );
	limen::settings::undeclare( "tests.block.name" );
	EXPECT_TRUE( limen::settings::find( "tests.block.name" ) != NULL );
	EXPECT_EQ( limen::settings::set( "tests.block.name", ::json( "y" ), false ), limen::stl::string( "" ) );
	EXPECT_EQ( calls, 1 );

	limen::hook::remove( "settings:tests.block.apply.view", hook );
	limen::settings::remove( &block );
	limen::settings::remove( &elsewhere );
	limen::config.erase( "tests" );
	limen::settings::user = user;
})
