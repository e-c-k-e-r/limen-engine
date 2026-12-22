#include <uf/engine/settings/settings.h>
#include <uf/engine/ext.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/io/file.h>
#include <uf/utils/renderer/backend.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/inputs.h>

#include <uf/utils/io/vfs.h>
#include <uf/utils/string/ext.h>
#if !UF_ENV_DREAMCAST
#include <filesystem>
#endif

namespace {
	template<typename T> ext::json::Value json( const T& x ) { ext::json::Value v; v = x; return v; }
	// a block of the tests' own (tests.block): what a subsystem's settings are
	struct Block {
		int32_t number = 0;
		uf::stl::string name = "code";
		bool flag = false;
		pod::Vector3f vector = { 1, 2, 3 };
		float view = 0, renderer = 0, launch = 0;
		static const uf::property::Table& properties() {
			using Self = Block;
			static const auto table = uf::property::table<Self>( "block", {
				UF_PROPERTY( number, "number", "a number" ).range( 0, 10 ).effects( uf::settings::MENU ),
				UF_PROPERTY( name, "name", "a name" ),
				UF_PROPERTY( flag, "flag", "a flag" ),
				UF_PROPERTY( vector, "vector", "a vector" ),
				UF_PROPERTY( view, "apply.view", "the view's" ).effects( uf::settings::VIEW_AGAIN ),
				UF_PROPERTY( renderer, "apply.renderer", "the renderer's" ).effects( uf::settings::RENDERER_AGAIN ),
				UF_PROPERTY( launch, "apply.launch", "the next launch's" ).effects( uf::settings::NEXT_LAUNCH ),
			} );
			return table;
		}
	};
	bool fileHas( const uf::stl::string& file, const uf::stl::string& name, ext::json::Value& value ) {
		uf::stl::string text;
		if ( !uf::io::readAsString( text, file ) ) return false;
		for ( const auto& line : uf::string::split( text, "\n" ) ) { uf::stl::string n; if ( uf::settings::parse( line, n, value ) && n == name ) return true; }
		return false;
	}
}

// a line of user.cfg is `name value`: the name quoted if it has a space, the value JSON or else a word (`test Settings`)
TEST(Settings_ALineIsANameAndAValueAsJSONOrAWord, {
	uf::stl::string name; ext::json::Value value;
	EXPECT_TRUE( uf::settings::parse( "engine.audio.volumes.sfx 0.5", name, value ) );
	EXPECT_EQ( name, uf::stl::string( "engine.audio.volumes.sfx" ) ); EXPECT_FLOAT_EQ( value.as<float>(), 0.5f );
	EXPECT_TRUE( uf::settings::parse( "  window.size [ 1920, 1080 ]\r", name, value ) );
	EXPECT_EQ( ext::json::encode( value ), uf::stl::string( "[1920,1080]" ) );
	EXPECT_TRUE( uf::settings::parse( "window.mode fullscreen", name, value ) );
	EXPECT_EQ( value.as<uf::stl::string>(), uf::stl::string( "fullscreen" ) );
	EXPECT_TRUE( uf::settings::parse( "\"engine.memory pool.size\" \"512 MiB\"", name, value ) );
	EXPECT_EQ( name, uf::stl::string( "engine.memory pool.size" ) ); EXPECT_EQ( value.as<uf::stl::string>(), uf::stl::string( "512 MiB" ) );
	EXPECT_FALSE( uf::settings::parse( "// a comment", name, value ) ); EXPECT_TRUE( name.empty() );
	EXPECT_FALSE( uf::settings::parse( "   ", name, value ) );
	EXPECT_FALSE( uf::settings::parse( "window.mode", name, value ) ); EXPECT_EQ( name, uf::stl::string( "window.mode" ) );

	// what is written reads back
	ext::json::Value size; ext::json::decode( size, uf::stl::string( "[1280,720]" ) );
	EXPECT_TRUE( uf::settings::parse( uf::settings::line( "engine.memory pool.size", size ), name, value ) );
	EXPECT_EQ( name, uf::stl::string( "engine.memory pool.size" ) ); EXPECT_TRUE( value == size );
})

// a setting set is in uf::config, kept as the user's (saved) and its hook is called; reset takes it back out (`test Settings`)
TEST(Settings_ASetIsKeptAndHookedAndAResetTakesItOut, {
	const uf::stl::string name = "tests.settings.value";
	const auto user = uf::settings::user;
	uf::settings::user = "user://tmp/settings_test.cfg";

	ext::json::Value heard;
	uf::stl::string told;
	size_t hook = uf::hooks.addHook( "settings:" + name, [&]( uf::settings::Changed& changed ){ told = changed.name; heard = uf::settings::get( changed.name ); } );
	EXPECT_EQ( uf::settings::set( name, ::json( 3 ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::settings::get( name ).as<int>(), 3 );
	EXPECT_TRUE( ext::json::isNull( uf::settings::fallback( name ) ) );
	EXPECT_TRUE( uf::settings::changed( name ) );
	EXPECT_EQ( told, name ); EXPECT_EQ( heard.as<int>(), 3 ); // (its hook hears it once it is the setting's)
	uf::stl::string saved; uf::io::readAsString( saved, uf::settings::user );
	EXPECT_TRUE( saved.find( name + " 3\n" ) != uf::stl::string::npos );

	// not kept: in uf::config only
	EXPECT_EQ( uf::settings::set( name, ::json( 4 ), false ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::settings::get( name ).as<int>(), 4 ); EXPECT_EQ( heard.as<int>(), 4 );

	uf::settings::reset( name );
	EXPECT_TRUE( ext::json::isNull( uf::settings::get( name ) ) );
	EXPECT_FALSE( uf::settings::changed( name ) );
	EXPECT_FALSE( uf::config["tests"]["settings"].contains( "value" ) );
	uf::io::readAsString( saved, uf::settings::user );
	EXPECT_TRUE( saved.find( name ) == uf::stl::string::npos );

	uf::hooks.removeHook( "settings:" + name, hook );
	uf::config.erase( "tests" );
	uf::settings::user = user;
})

// a declared setting takes only what it may be, and one that makes the view again asks for it (`test Settings`)
TEST(Settings_ADeclaredSettingTakesWhatItMayBe, {
	const uf::stl::string name = "tests.settings.declared";
	const auto user = uf::settings::user;
	uf::settings::user = "";
	ext::json::Value range; range["min"] = 0; range["max"] = 1;
	uf::settings::declare( { name, "a test's", uf::settings::Apply::VIEW, range } );

	EXPECT_FALSE( uf::settings::set( name, ::json( 2 ) ).empty() );
	EXPECT_FALSE( uf::settings::set( name, ::json( "loud" ) ).empty() );
	EXPECT_TRUE( ext::json::isNull( uf::settings::get( name ) ) );
	const bool resized = uf::renderer::states::resized;
	uf::renderer::states::resized = false;
	EXPECT_EQ( uf::settings::set( name, ::json( 0.5 ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::renderer::states::resized );
	uf::renderer::states::resized = resized;

	// what it is bound to is called once a change, and let go when it is declared again or undeclared
	int calls = 0;
	ext::json::Value modes; ext::json::decode( modes, uf::stl::string( "[\"windowed\",\"fullscreen\"]" ) );
	uf::settings::declare( { name, "a test's", uf::settings::Apply::LIVE, modes }, [&]( uf::settings::Changed& ){ calls += 100; } );
	uf::settings::declare( { name, "a test's", uf::settings::Apply::LIVE, modes }, [&]( uf::settings::Changed& changed ){ ++calls; EXPECT_EQ( uf::settings::get( changed.name ).as<uf::stl::string>(), uf::stl::string( "fullscreen" ) ); } );
	EXPECT_FALSE( uf::settings::set( name, ::json( "sideways" ) ).empty() );
	EXPECT_EQ( uf::settings::set( name, ::json( "fullscreen" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( calls, 1 );

	uf::settings::undeclare( name );
	EXPECT_TRUE( uf::settings::find( name ) == NULL );
	uf::settings::reset( name );
	EXPECT_EQ( calls, 1 );
	uf::config.erase( "tests" );
	uf::settings::user = user;
})

// every change is told once more under settings:Changed (a family of them: input.binds.*), a reset that takes one out too (`test Settings`)
TEST(Settings_EveryChangeIsToldUnderChanged, {
	const auto user = uf::settings::user;
	uf::settings::user = "";
	uf::stl::vector<uf::stl::string> heard;
	size_t hook = uf::hooks.addHook( "settings:Changed", [&]( uf::settings::Changed& changed ){ heard.emplace_back( changed.name + "=" + ext::json::encode( uf::settings::get( changed.name ) ) ); } );
	uf::settings::set( "tests.settings.family.a", ::json( 1 ) );
	uf::settings::set( "tests.settings.family.a", ::json( 1 ) ); // (the same: nothing)
	uf::settings::reset( "tests.settings.family.a" );
	uf::hooks.removeHook( "settings:Changed", hook );
	EXPECT_EQ( (int) heard.size(), 2 );
	if ( heard.size() == 2 ) { EXPECT_EQ( heard[0], uf::stl::string( "tests.settings.family.a=1" ) ); EXPECT_EQ( heard[1], uf::stl::string( "tests.settings.family.a=null" ) ); }
	uf::config.erase( "tests" );
	uf::settings::user = user;
})

// a bind's key is a key's or a pad button's name, any case (`test Settings`)
TEST(Settings_ABindsKeyIsAKeysOrAPadButtonsName, {
	uf::stl::string name;
	EXPECT_TRUE( uf::inputs::bindable( "w", &name ) ); EXPECT_EQ( name, uf::stl::string( "W" ) );
	EXPECT_TRUE( uf::inputs::bindable( "lshift", &name ) ); EXPECT_EQ( name, uf::stl::string( "LShift" ) );
	EXPECT_TRUE( uf::inputs::bindable( "PAD.Right_Trigger", &name ) ); EXPECT_EQ( name, uf::stl::string( "pad.right_trigger" ) );
	EXPECT_TRUE( uf::inputs::bindable( "right_hand.a", &name ) ); EXPECT_EQ( name, uf::stl::string( "right_hand.a" ) );
	EXPECT_FALSE( uf::inputs::bindable( "R_TRIGGER" ) ); // (the old names are gone)
	EXPECT_TRUE( uf::inputs::bindable( "Mouse2" ) );
	EXPECT_FALSE( uf::inputs::bindable( "Nope" ) );
})

#if !UF_ENV_DREAMCAST
// a block is read from uf::config as the realms lay it: what ships (its files in name order), the user's over it, the launch's over that; what none sets is its default (`test Settings`)
TEST(Settings_ABlockIsReadAsTheRealmsLayIt, {
	const uf::stl::string folder = "user://tmp/settings_realms/", user = "user://tmp/settings_realms.cfg";
	std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
	EXPECT_TRUE( uf::vfs::mkdir( folder ) );
	uf::io::write( folder + "a.json", uf::stl::string( R"({ "tests": { "block": { "number": 1, "name": "shipped", "vector": [ 4, 5, 6 ] } } })" ) );
	uf::io::write( folder + "b.json", uf::stl::string( R"({ "tests": { "block": { "flag": true, "number": 3 } } })" ) ); // (after a.json: over it)
	uf::io::write( user, uf::stl::string( "// the user's\ntests.block.number 7\n" ) );
	uf::stl::map<uf::stl::string, ext::json::Value> users;
	auto tree = uf::settings::layered( folder, user, { "--tests.block.name=launch", "--tests.block.vector=[7,8]", "unsaid" }, &users );
	EXPECT_EQ( (int) users.size(), 1 );

	uf::config["tests"] = tree["tests"];
	Block block;
	uf::settings::add( "tests.block", block );
	EXPECT_EQ( block.number, 7 ); // (the user's over b.json's over a.json's)
	EXPECT_EQ( block.name, uf::stl::string( "launch" ) ); // (the launch's over what ships)
	EXPECT_TRUE( block.flag );
	EXPECT_FLOAT_EQ( block.vector.x, 7.0f ); EXPECT_FLOAT_EQ( block.vector.y, 8.0f ); EXPECT_FLOAT_EQ( block.vector.z, 3.0f ); // (the launch's replaced what shipped: its rest the default's)
	EXPECT_FLOAT_EQ( block.view, 0.0f );
	EXPECT_EQ( uf::settings::get( "tests.block.number" ).as<int>(), 7 );

	// uf::config read again: what it no longer has is its default
	uf::config["tests"]["block"].erase( "flag" );
	uf::settings::refresh( "tests.block.flag" );
	EXPECT_FALSE( block.flag );

	uf::settings::remove( &block );
	EXPECT_TRUE( uf::settings::find( "tests.block.number" ) == NULL );
	uf::config.erase( "tests" );
	std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
	uf::vfs::remove( user );
})
#endif

// a block's property set is its struct's at once, kept in the user's file as `name value` (read back as it was), and a reset takes it out: its default again (`test Settings`)
TEST(Settings_ABlocksSetIsKeptAsTheUsersAndAResetTakesItOut, {
	const auto user = uf::settings::user;
	uf::settings::user = "user://tmp/settings_block.cfg";
	Block block;
	uf::settings::add( "tests.block", block );

	EXPECT_FALSE( uf::settings::set( "tests.block.number", ::json( 11 ) ).empty() ); // (out of its range)
	EXPECT_FALSE( uf::settings::set( "tests.block.flag", ::json( "loud" ) ).empty() ); // (not one of its kind)
	EXPECT_FALSE( block.flag ); EXPECT_EQ( block.number, 0 );
	EXPECT_EQ( uf::settings::set( "tests.block.number", ::json( 5 ) ), uf::stl::string( "" ) );
	EXPECT_EQ( block.number, 5 );
	EXPECT_TRUE( uf::settings::changed( "tests.block.number" ) );
	ext::json::Value saved;
	EXPECT_TRUE( ::fileHas( uf::settings::user, "tests.block.number", saved ) );
	EXPECT_EQ( saved.as<int>( -1 ), 5 );
	EXPECT_EQ( uf::settings::set( "tests.block.vector", ext::json::decode( saved, uf::stl::string( "[ 0, 1 ]" ) ) ), uf::stl::string( "" ) );
	EXPECT_FLOAT_EQ( block.vector.y, 1.0f ); EXPECT_FLOAT_EQ( block.vector.z, 3.0f );

	uf::settings::reset( "tests.block.number" );
	uf::settings::reset( "tests.block.vector" );
	EXPECT_EQ( block.number, 0 ); EXPECT_FLOAT_EQ( block.vector.y, 2.0f ); // (nothing ships them: their defaults)
	EXPECT_FALSE( uf::settings::changed( "tests.block.number" ) );
	EXPECT_FALSE( ::fileHas( uf::settings::user, "tests.block.number", saved ) );
	EXPECT_EQ( uf::settings::fallback( "tests.block.name" ).as<uf::stl::string>( "" ), uf::stl::string( "code" ) ); // (not shipped: its default)

	uf::settings::remove( &block );
	uf::config.erase( "tests" );
	uf::settings::user = user;
})

// a change of a block's property takes per its apply (the view rebuilt, the renderer restarted: a backend's own only while it draws) and is told: its block's, its hook;
// the menu's are declared, and a declared one a block has is its property (`test Settings`)
TEST(Settings_ABlocksPropertyTakesPerItsApply, {
	const auto user = uf::settings::user;
	uf::settings::user = "";
	Block block, elsewhere;
	uf::stl::vector<uf::stl::string> told;
	uf::settings::add( { "tests.block", &Block::properties(), &block, "", [&]( const uf::property::Property& p ){ told.emplace_back( p.name ); } } );
	uf::settings::add( { "tests.elsewhere", &Block::properties(), &elsewhere, "no such backend", {} } );
	float heard = -1.0f;
	size_t hook = uf::hooks.addHook( "settings:tests.block.apply.view", [&]( uf::settings::Changed& ){ heard = block.view; } ); // the struct is the truth
	uf::stl::string name;
	uf::renderer::restartAsked( name ); // (none asked before)

	const bool resized = uf::renderer::states::resized;
	uf::renderer::states::resized = false;
	EXPECT_EQ( uf::settings::set( "tests.block.apply.view", ::json( 1 ), false ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::renderer::states::resized );
	EXPECT_FALSE( uf::renderer::restartAsked( name ) );
	EXPECT_EQ( (int) told.size(), 1 ); if ( !told.empty() ) EXPECT_EQ( told[0], uf::stl::string( "apply.view" ) );
	EXPECT_FLOAT_EQ( heard, 1.0f );
	uf::renderer::states::resized = false;
	EXPECT_EQ( uf::settings::set( "tests.block.apply.renderer", ::json( 1 ), false ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::renderer::restartAsked( name ) ); // (asked, and forgotten here)
	EXPECT_EQ( uf::settings::set( "tests.elsewhere.apply.renderer", ::json( 1 ), false ), uf::stl::string( "" ) );
	EXPECT_FALSE( uf::renderer::restartAsked( name ) ); // (another backend's)
	EXPECT_EQ( uf::settings::set( "tests.block.apply.launch", ::json( 1 ), false ), uf::stl::string( "" ) );
	EXPECT_FALSE( uf::renderer::restartAsked( name ) ); EXPECT_FALSE( uf::renderer::states::resized );
	EXPECT_TRUE( uf::settings::find( "tests.block.apply.launch" ) && uf::settings::find( "tests.block.apply.launch" )->apply == uf::settings::Apply::LAUNCH );
	EXPECT_EQ( uf::settings::set( "tests.block.apply.launch", ::json( 1 ), false ), uf::stl::string( "" ) ); // (the same: nothing told)
	EXPECT_EQ( (int) told.size(), 3 );
	uf::renderer::states::resized = resized;

	// the menu's
	EXPECT_TRUE( uf::settings::find( "tests.block.number" ) && uf::settings::find( "tests.block.number" )->menu );
	EXPECT_TRUE( uf::settings::find( "tests.block.name" ) && !uf::settings::find( "tests.block.name" )->menu );
	bool number = false, other = false;
	for ( const auto* setting : uf::settings::declared() ) { number = number || setting->name == "tests.block.number"; other = other || setting->name == "tests.block.name"; }
	EXPECT_TRUE( number ); EXPECT_FALSE( other );
	// a declared one a block has: its hook bound, the rest its property's
	int calls = 0;
	uf::settings::declare( { "tests.block.name", "another's" }, [&]( uf::settings::Changed& ){ ++calls; } );
	EXPECT_EQ( uf::settings::find( "tests.block.name" )->description, uf::stl::string( "a name" ) );
	EXPECT_EQ( uf::settings::set( "tests.block.name", ::json( "x" ), false ), uf::stl::string( "" ) );
	EXPECT_EQ( calls, 1 ); EXPECT_EQ( block.name, uf::stl::string( "x" ) );
	uf::settings::undeclare( "tests.block.name" );
	EXPECT_TRUE( uf::settings::find( "tests.block.name" ) != NULL );
	EXPECT_EQ( uf::settings::set( "tests.block.name", ::json( "y" ), false ), uf::stl::string( "" ) );
	EXPECT_EQ( calls, 1 );

	uf::hooks.removeHook( "settings:tests.block.apply.view", hook );
	uf::settings::remove( &block );
	uf::settings::remove( &elsewhere );
	uf::config.erase( "tests" );
	uf::settings::user = user;
})
