// add-ons and the manager's metadata, `test Addons`
#include <limen/engine/addon/addon.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/settings/settings.h>
#include <limen/ext/monocypher/monocypher.h>
#include <limen/ext/json/json.h>
#include <limen/engine/description/description.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/ext/ext.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/module/module.h>
#include <limen/utils/tests/tests.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#endif
#if LIMEN_USE_LUA
#include <limen/engine/asset/pack.h>
#endif
#if !LIMEN_ENV_DREAMCAST
#include <filesystem>
#include <fstream>
#endif
#if LIMEN_ENV_LINUX
#include <dlfcn.h>
#endif

#if !LIMEN_ENV_DREAMCAST
namespace {
	limen::stl::string basePath( const limen::stl::string& uri ) { return limen::vfs::resolveBase( uri ); }
	void removeFolder( const limen::stl::string& uri ) { std::filesystem::remove_all( ::basePath( uri ).c_str() ); }
	void removeFile( const limen::stl::string& uri ) { std::filesystem::remove( ::basePath( uri ).c_str() ); }
	bool writeText( const limen::stl::string& uri, const limen::stl::string& text ) { return limen::io::write( uri, text ) == text.size(); }
	bool writeBytes( const limen::stl::string& uri, const limen::stl::vector<uint8_t>& bytes ) { return limen::io::write( uri, bytes ) == bytes.size(); }
	// the addon of a list, none if it is not there
	pod::Addon findAddon( const limen::stl::vector<pod::Addon>& list, const limen::stl::string& name ) {
		for ( const auto& item : list ) if ( item.name == name ) return item;
		return {};
	}
	// the test folders sit under addons/ beside data/: the mount is there already; make it if this is the first run
	void readyAddons() { std::filesystem::create_directories( ::basePath( "addons://" ).c_str() ); }
}

// metadata gives the manager its name, icon, URL and what the addon loads; paths resolve against the addon's folder
TEST(Addon_AMetadataFileIsListedWithResolvedPathsAndFields, {
	::readyAddons();
	const limen::stl::string folder = "addons://zz_meta_addon/";
	::removeFolder( folder );
	EXPECT_TRUE( limen::io::mkdir( folder ) );
	EXPECT_TRUE( ::writeText( folder + "addon.json", limen::stl::string( R"({
		"name": "zz_meta_addon",
		"icon": "icon.png",
		"url": "https://example.test/meta",
		"description": "metadata fixture",
		"author": "the tests",
		"version": "1.2",
		"script": "main.lua",
		"enabled": true
	})" ) ) );
	EXPECT_TRUE( ::writeText( folder + "icon.png", limen::stl::string( "not an image" ) ) );
	EXPECT_TRUE( ::writeText( folder + "main.lua", limen::stl::string( "return nil" ) ) );

	limen::addon::refresh();
	const auto listed = limen::addon::list();
	const auto item = ::findAddon( listed, "zz_meta_addon" );
	EXPECT_EQ( item.name, limen::stl::string( "zz_meta_addon" ) );
	EXPECT_EQ( item.icon, limen::stl::string( "addons://zz_meta_addon/icon.png" ) );
	EXPECT_EQ( item.url, limen::stl::string( "https://example.test/meta" ) );
	EXPECT_EQ( item.description, limen::stl::string( "metadata fixture" ) );
	EXPECT_EQ( item.author, limen::stl::string( "the tests" ) );
	EXPECT_EQ( item.version, limen::stl::string( "1.2" ) );
	EXPECT_EQ( item.kind, limen::stl::string( "lua" ) );
	EXPECT_EQ( item.root, folder );
	EXPECT_EQ( item.script, limen::stl::string( "addons://zz_meta_addon/main.lua" ) );
	EXPECT_TRUE( item.library.empty() );
	EXPECT_FALSE( item.loaded );
	EXPECT_FALSE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "not loaded" ) );

	::removeFolder( folder );
	limen::addon::refresh();
})

#if LIMEN_USE_LUA
// a Lua addon runs when loaded; disable calls the cleanup its script returned, and enable runs it again
TEST(Addon_ALuaAddonRunsAndItsScriptCleanupUndoesIt, {
	::readyAddons();
	const limen::stl::string folder = "addons://zz_lua_addon/";
	::removeFolder( folder );
	EXPECT_TRUE( limen::io::mkdir( folder ) );
	EXPECT_TRUE( ::writeText( folder + "addon.json", limen::stl::string( R"({
		"name": "zz_lua_addon",
		"icon": "icon.png",
		"url": "https://example.test/lua",
		"description": "script fixture",
		"script": "main.lua"
	})" ) ) );
	EXPECT_TRUE( ::writeText( folder + "icon.png", limen::stl::string( "not an image" ) ) );
	EXPECT_TRUE( ::writeText( folder + "main.lua", limen::stl::string( R"(
		zz_lua_addon_runs = (zz_lua_addon_runs or 0) + 1
		return function() zz_lua_addon_undos = (zz_lua_addon_undos or 0) + 1 end
	)" ) ) );
	ext::lua::state["zz_lua_addon_runs"] = sol::lua_nil;
	ext::lua::state["zz_lua_addon_undos"] = sol::lua_nil;

	limen::addon::refresh();
	auto item = ::findAddon( limen::addon::list(), "zz_lua_addon" );
	EXPECT_EQ( item.kind, limen::stl::string( "lua" ) );

	EXPECT_TRUE( limen::addon::load( "zz_lua_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_lua_addon" );
	EXPECT_TRUE( item.loaded );
	EXPECT_TRUE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "running" ) );
	EXPECT_TRUE( limen::addon::enabled( "zz_lua_addon" ) );
	EXPECT_TRUE( ext::enabled( "zz_lua_addon" ) );
	{
		sol::object runs = ext::lua::state["zz_lua_addon_runs"];
		EXPECT_TRUE( runs.is<double>() && runs.as<double>() == 1.0 );
	}

	EXPECT_TRUE( limen::addon::disable( "zz_lua_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_lua_addon" );
	EXPECT_TRUE( item.loaded );
	EXPECT_FALSE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "disabled" ) );
	{
		sol::object undos = ext::lua::state["zz_lua_addon_undos"];
		EXPECT_TRUE( undos.is<double>() && undos.as<double>() == 1.0 );
	}

	EXPECT_TRUE( limen::addon::enable( "zz_lua_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_lua_addon" );
	EXPECT_TRUE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "running" ) );
	{
		sol::object runs = ext::lua::state["zz_lua_addon_runs"];
		EXPECT_TRUE( runs.is<double>() && runs.as<double>() == 2.0 );
	}

	EXPECT_TRUE( limen::addon::unload( "zz_lua_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_lua_addon" );
	EXPECT_FALSE( item.loaded );
	EXPECT_FALSE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "not loaded" ) );
	{
		sol::object undos = ext::lua::state["zz_lua_addon_undos"];
		EXPECT_TRUE( undos.is<double>() && undos.as<double>() == 2.0 );
	}

	ext::lua::state["zz_lua_addon_runs"] = sol::lua_nil;
	ext::lua::state["zz_lua_addon_undos"] = sol::lua_nil;
	::removeFolder( folder );
	limen::addon::refresh();
})

// the script an addon's change runs can't change addons meanwhile (the change holds places in their lists): refused, saying why
TEST(Addon_AnAddonsScriptCannotChangeAddonsWhileItRuns, {
	::readyAddons();
	const limen::stl::string folder = "addons://zz_nested_addon/";
	::removeFolder( folder );
	EXPECT_TRUE( limen::io::mkdir( folder ) );
	EXPECT_TRUE( ::writeText( folder + "addon.json", limen::stl::string( R"({ "name": "zz_nested_addon", "script": "main.lua" })" ) ) );
	EXPECT_TRUE( ::writeText( folder + "main.lua", limen::stl::string( R"(
		zz_nested_unloaded = addon.unload( "zz_nested_addon" )
		zz_nested_refused = addon.refused()
		addon.refresh()
		return function() zz_nested_reloaded = addon.reload( "zz_nested_addon" ) end
	)" ) ) );
	limen::addon::refresh();
	EXPECT_TRUE( limen::addon::load( "zz_nested_addon" ) );
	{
		sol::object unloaded = ext::lua::state["zz_nested_unloaded"];
		sol::object refused = ext::lua::state["zz_nested_refused"];
		EXPECT_TRUE( unloaded.is<bool>() && !unloaded.as<bool>() );
		EXPECT_TRUE( refused.is<limen::stl::string>() && refused.as<limen::stl::string>() == "an add-on is being changed" );
	}
	EXPECT_TRUE( ::findAddon( limen::addon::list(), "zz_nested_addon" ).loaded ); // (its refresh changed nothing)
	EXPECT_TRUE( limen::addon::unload( "zz_nested_addon" ) );
	{
		sol::object reloaded = ext::lua::state["zz_nested_reloaded"];
		EXPECT_TRUE( reloaded.is<bool>() && !reloaded.as<bool>() );
	}
	EXPECT_FALSE( ::findAddon( limen::addon::list(), "zz_nested_addon" ).loaded );

	for ( const auto* name : { "zz_nested_unloaded", "zz_nested_refused", "zz_nested_reloaded" } ) ext::lua::state[name] = sol::lua_nil;
	::removeFolder( folder );
	limen::addon::refresh();
})

// a script in an addon pack is read through the container, as a folder's is
TEST(Addon_ALuaAddonInAPackIsReadAndRun, {
	::readyAddons();
	const limen::stl::string pack = "addons://zz_pack_addon" LIMEN_PACK_SUFFIX;
	::removeFile( pack );
	limen::pack::Writer writer;
	const limen::stl::string metadata = R"({
		"name": "zz_pack_addon",
		"script": "main.lua",
		"url": "https://example.test/pack"
	})";
	const limen::stl::string script = R"(
		zz_pack_addon_runs = (zz_pack_addon_runs or 0) + 1
		return function() zz_pack_addon_undos = (zz_pack_addon_undos or 0) + 1 end
	)";
	EXPECT_TRUE( writer.add( "addon.json", metadata.data(), metadata.size() ) );
	EXPECT_TRUE( writer.add( "main.lua", script.data(), script.size() ) );
	EXPECT_TRUE( writer.write( pack ) );
	ext::lua::state["zz_pack_addon_runs"] = sol::lua_nil;
	ext::lua::state["zz_pack_addon_undos"] = sol::lua_nil;

	limen::addon::refresh();
	auto item = ::findAddon( limen::addon::list(), "zz_pack_addon" );
	EXPECT_EQ( item.kind, limen::stl::string( "lua" ) );
	EXPECT_EQ( item.script, limen::stl::string( "addons://zz_pack_addon" LIMEN_PACK_SUFFIX "/main.lua" ) );

	EXPECT_TRUE( limen::addon::load( "zz_pack_addon" ) );
	EXPECT_TRUE( limen::addon::enabled( "zz_pack_addon" ) );
	EXPECT_TRUE( limen::addon::unload( "zz_pack_addon" ) );
	{
		sol::object runs = ext::lua::state["zz_pack_addon_runs"];
		sol::object undos = ext::lua::state["zz_pack_addon_undos"];
		EXPECT_TRUE( runs.is<double>() && runs.as<double>() == 1.0 );
		EXPECT_TRUE( undos.is<double>() && undos.as<double>() == 1.0 );
	}

	ext::lua::state["zz_pack_addon_runs"] = sol::lua_nil;
	ext::lua::state["zz_pack_addon_undos"] = sol::lua_nil;
	::removeFile( pack );
	limen::addon::refresh();
})
#endif

// a native addon with metadata loads, disables, enables, reloads and unloads by its metadata name
TEST_WHEN(Addon_ANativeAddonLoadsAndUnloadsByItsMetadata, !limen::module::extension().empty() && limen::io::exists( "./test_addon." + limen::module::extension() ), {
	::readyAddons();
	const limen::stl::string folder = "addons://zz_native_addon/";
	::removeFolder( folder );
	EXPECT_TRUE( limen::io::mkdir( folder ) );
	limen::stl::vector<uint8_t> library;
	EXPECT_TRUE( limen::io::readAsBuffer( library, "./test_addon." + limen::module::extension() ) );
	EXPECT_TRUE( ::writeBytes( folder + "fixture." + limen::module::extension(), library ) );
	EXPECT_TRUE( ::writeText( folder + "addon.json", FMT_FORMAT( R"({{
		"name": "zz_native_addon",
		"icon": "icon.png",
		"url": "https://example.test/native",
		"description": "native fixture",
		"library": "fixture.{}"
	}})", limen::module::extension() ) ) );
	EXPECT_TRUE( ::writeText( folder + "icon.png", limen::stl::string( "not an image" ) ) );

	limen::addon::refresh();
	auto item = ::findAddon( limen::addon::list(), "zz_native_addon" );
	EXPECT_EQ( item.kind, limen::stl::string( "native" ) );
	EXPECT_EQ( item.library, folder + "fixture." + limen::module::extension() );
	// off until the user enables it, whatever its metadata says; enabling it is trusting this library: its hash is kept as theirs
	const auto trusted = [&]{ const auto all = limen::settings::get( "engine.addons.trusted" ); return all.is_object() && all.contains( item.library ); };
	EXPECT_FALSE( item.enabled );
	EXPECT_TRUE( item.why.starts_with( "off until it is enabled" ) );
	EXPECT_FALSE( limen::addon::load( "zz_native_addon" ) );
	EXPECT_TRUE( limen::addon::refused().starts_with( "off until it is enabled" ) );
	EXPECT_FALSE( ::findAddon( limen::addon::list(), "zz_native_addon" ).loaded );
	EXPECT_FALSE( trusted() );

	// and signed by a publisher the engine trusts: a key `addon keygen` makes (outside the data), a publisher for the test's while (not kept)
	const auto key = std::filesystem::temp_directory_path() / ( "zz_limen_addon_key_" + std::to_string( (uintptr_t) &item ) );
	std::filesystem::remove( key );
	const limen::stl::string keyFile = key.string().c_str();
	EXPECT_TRUE( limen::console::execute( "addon keygen " + keyFile ).starts_with( "the key is" ) );
	EXPECT_TRUE( limen::console::execute( "addon keygen " + keyFile ).ends_with( "a key is not written over" ) );
	ext::monocypher::seed_t seed{};
	{
		std::ifstream in( key );
		std::string text;
		in >> text;
		EXPECT_TRUE( ext::monocypher::unhex( limen::stl::string( text.c_str() ), seed ) );
	}
	const auto publishersBefore = limen::settings::get( "engine.addons.publishers" );
	ext::json::Value publishers;
	publishers["zz_tests"] = ext::monocypher::hex( ext::monocypher::publicKeyOf( seed ) );
	limen::settings::set( "engine.addons.publishers", publishers, false );
	const limen::stl::string libraryFile = folder + "fixture." + limen::module::extension();
	const auto sign = [&]( const limen::stl::vector<uint8_t>& bytes, const ext::monocypher::seed_t& by ) {
		return ::writeText( libraryFile + ".sig", ext::monocypher::hex( ext::monocypher::sign( by, bytes.data(), bytes.size() ) ) + "\n" );
	};
#if !LIMEN_ADDONS_UNSIGNED
	EXPECT_FALSE( limen::addon::enable( "zz_native_addon" ) );
	EXPECT_TRUE( ::findAddon( limen::addon::list(), "zz_native_addon" ).why.starts_with( "it is not signed: no fixture." ) );
	EXPECT_TRUE( sign( library, ext::monocypher::seed() ) ); // by a key no publisher has
	EXPECT_FALSE( limen::addon::enable( "zz_native_addon" ) );
	EXPECT_TRUE( ::findAddon( limen::addon::list(), "zz_native_addon" ).why.starts_with( "it is not signed by a publisher" ) );
	EXPECT_FALSE( trusted() );
#endif
	EXPECT_TRUE( limen::console::execute( "addon sign " + libraryFile + " " + keyFile ).starts_with( "signed " ) );

	EXPECT_TRUE( limen::addon::enable( "zz_native_addon" ) );
	EXPECT_TRUE( trusted() );
	item = ::findAddon( limen::addon::list(), "zz_native_addon" );
	EXPECT_TRUE( item.loaded );
	EXPECT_TRUE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "loaded" ) );
	EXPECT_TRUE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_TRUE( limen::asset::loaderOf( "x.zz_test_addon" ) != NULL ); // (its statics')
	// loaded after the engine started, it was initialized as it loaded (once: its image's own count)
	const limen::stl::string file = limen::vfs::resolveBase( item.library );
	const auto initializes = [&]{
		limen::module::Module peek; // (the same image, one more reference to it until unload)
		if ( !peek.open( file ) ) return -1;
		auto* count = (int (*)()) peek.symbol( "test_addon_initialize_count" );
		const int n = count ? count() : -1;
		peek.unload();
		return n;
	};
	EXPECT_EQ( initializes(), 1 );

	EXPECT_TRUE( limen::addon::disable( "zz_native_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_native_addon" );
	EXPECT_TRUE( item.loaded );
	EXPECT_FALSE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "disabled" ) );
	EXPECT_FALSE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_FALSE( trusted() ); // (not run at the next start)

	EXPECT_TRUE( limen::addon::enable( "zz_native_addon" ) );
	EXPECT_TRUE( limen::addon::enabled( "zz_native_addon" ) );
	EXPECT_TRUE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_TRUE( trusted() );

	EXPECT_TRUE( limen::addon::reload( "zz_native_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_native_addon" );
	EXPECT_TRUE( item.loaded );
	EXPECT_TRUE( item.enabled );
	EXPECT_TRUE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_EQ( initializes(), 1 ); // a new image: unloading closed the old one for good
	EXPECT_TRUE( limen::asset::loaderOf( "x.zz_test_addon" ) != NULL ); // its statics made again

	EXPECT_TRUE( limen::addon::unload( "zz_native_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_native_addon" );
	EXPECT_FALSE( item.loaded );
	EXPECT_FALSE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "not loaded" ) );
	EXPECT_FALSE( limen::console::commands.count( "test_addon_cmd" ) > 0 );
	EXPECT_TRUE( limen::instantiator::behaviorOf( "TestAddonBehavior" ) == NULL );
	EXPECT_TRUE( limen::asset::loaderOf( "x.zz_test_addon" ) == NULL ); // what its statics registered, undone as it closed
#if LIMEN_ENV_LINUX
	EXPECT_TRUE( dlopen( file.c_str(), RTLD_NOW | RTLD_NOLOAD ) == NULL ); // out of the process
#endif
	EXPECT_TRUE( trusted() ); // (unloading is not distrusting)

	// a library changed since it was enabled is not run until it is enabled again
	limen::stl::vector<uint8_t> changed = library;
	changed.push_back( 0 );
	EXPECT_TRUE( ::writeBytes( folder + "fixture." + limen::module::extension(), changed ) );
	EXPECT_TRUE( sign( changed, seed ) ); // (its publisher's new build: signed, but not what the user enabled)
	EXPECT_FALSE( limen::addon::load( "zz_native_addon" ) );
	item = ::findAddon( limen::addon::list(), "zz_native_addon" );
	EXPECT_FALSE( item.loaded );
	EXPECT_TRUE( item.why.starts_with( "its library changed since it was enabled" ) );
	EXPECT_TRUE( limen::addon::enable( "zz_native_addon" ) );
	EXPECT_TRUE( ::findAddon( limen::addon::list(), "zz_native_addon" ).loaded );
	EXPECT_TRUE( limen::addon::unload( "zz_native_addon" ) );
	EXPECT_TRUE( limen::addon::disable( "zz_native_addon" ) );
	EXPECT_FALSE( trusted() );

	limen::settings::set( "engine.addons.publishers", publishersBefore, false );
	std::filesystem::remove( key );
	::removeFolder( folder );
	limen::addon::refresh();
})

// an addon folder with no metadata and no native library is listed as mounted content
TEST(Addon_AContentFolderIsListedAsMounted, {
	::readyAddons();
	const limen::stl::string folder = "addons://zz_content_addon/";
	::removeFolder( folder );
	EXPECT_TRUE( limen::io::mkdir( folder ) );
	EXPECT_TRUE( ::writeText( folder + "data.txt", limen::stl::string( "content" ) ) );

	limen::addon::refresh();
	auto item = ::findAddon( limen::addon::list(), "zz_content_addon" );
	EXPECT_EQ( item.kind, limen::stl::string( "content" ) );
	EXPECT_TRUE( item.loaded );
	EXPECT_TRUE( item.enabled );
	EXPECT_EQ( item.status, limen::stl::string( "mounted" ) );
	EXPECT_TRUE( limen::addon::load( "zz_content_addon" ) );
	EXPECT_TRUE( limen::addon::enabled( "zz_content_addon" ) );
	EXPECT_FALSE( limen::addon::disable( "zz_content_addon" ) );
	EXPECT_FALSE( limen::addon::unload( "zz_content_addon" ) );

	::removeFolder( folder );
	limen::addon::refresh();
})

// the manager panel's definition and script are shipped where menu:Open looks for them
TEST(Addon_TheManagerPanelDefinitionReads, {
	EXPECT_TRUE( limen::io::exists( "ent://gui/addons/main.json" ) );
	EXPECT_TRUE( limen::io::exists( "ent://gui/addons/scripts/addons.lua" ) );
	const auto* description = limen::description::load( "ent://gui/addons/main.json" );
	EXPECT_TRUE( description != NULL );
	EXPECT_TRUE( description && description->scripted() );
})
#endif
