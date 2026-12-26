#include <limen/engine/addon/addon.h>
#include <limen/ext/ext.h>
#include <limen/engine/property/property.h>
#include <limen/ext/json/json.h>
#include <limen/utils/init/init.h>
#include <limen/utils/module/module.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/engine/asset/asset.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/io/console.h>
#if LIMEN_ENV_DREAMCAST
#include <kos/fs.h>
#endif
#include <limen/utils/string/ext.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/hook/payloads.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/ext/monocypher/monocypher.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/ext.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/scene/behavior.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#endif

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#if !LIMEN_ENV_DREAMCAST
#include <filesystem>
#include <fstream>
#endif
#if LIMEN_ENV_WINDOWS
#include <process.h>
#elif !LIMEN_ENV_DREAMCAST
#include <unistd.h>
#endif

const limen::property::Table& pod::Addon::properties() {
	using Self = pod::Addon;
	static const auto table = limen::property::table<Self>( "addon", {
		LIMEN_PROPERTY( name, "name", "what it is called and listed as" ),
		LIMEN_PROPERTY( icon, "icon", "its image; none: none" ).file(),
		LIMEN_PROPERTY( url, "url", "its home" ),
		LIMEN_PROPERTY( description, "description", "what it is" ),
		LIMEN_PROPERTY( author, "author", "who made it" ),
		LIMEN_PROPERTY( version, "version", "its version" ),
		LIMEN_PROPERTY( library, "library", "its native library, in its folder; none: none" ).file(),
		LIMEN_PROPERTY( script, "script", "its Lua script, in its folder; none: none" ).file(),
		LIMEN_PROPERTY( root, "root", "its folder or pack" ),
		LIMEN_PROPERTY( kind, "kind", "native, lua, or content" ),
		LIMEN_PROPERTY( loaded, "loaded", "its library or script is loaded" ),
		LIMEN_PROPERTY( enabled, "enabled", "it is on" ),
		LIMEN_PROPERTY( status, "status", "loaded, running, disabled, not loaded, mounted, or error" ),
		LIMEN_PROPERTY( why, "why", "why it is not loaded or not running" ),
	} );
	return table;
}

namespace {
	enum class Kind : uint8_t { NONE, NATIVE, SCRIPT, CONTENT };

	const char* kindName( Kind kind ) {
		switch ( kind ) {
			case Kind::NATIVE: return "native";
			case Kind::SCRIPT: return "lua";
			case Kind::CONTENT: return "content";
			default: return "";
		}
	}

	struct Entry {
		pod::Addon meta;
		bool wantedEnabled = true; // the user's on/off, kept across unload so reload restores it
		bool hasMetadata = false;
		bool nameExplicit = false; // metadata named it; an Entry::name does not override
	};

	struct Loaded {
		limen::stl::string name;
		limen::stl::string root;
		Kind kind = Kind::NONE;
		limen::module::Module module; // native only
		const ext::Entry* entry = nullptr; // native only
		limen::init::Handle handle; // native only
		limen::stl::string library; // native only
		limen::stl::string temp; // a staged physical file for a pack-hosted native library
		limen::stl::string hash; // native: its library's, as it was loaded
		limen::stl::string script; // Lua only
		bool enabled = false;
		bool initialized = false; // native: its initialize has run, so unloading it runs its terminate
		bool scriptRan = false;
		uint64_t token = 0;
		std::function<void()> cleanup; // a Lua script's returned undo
	};

	struct Registry {
		bool discovered = false;
		bool luaReady = false;
		bool luaMarkerQueued = false;
		bool started = false; // limen::addon::initialize has run: one loaded or enabled after is initialized then
		bool busy = false; // an addon is being changed (its script may run): another change meanwhile is refused
		limen::stl::string refused; // why the last change was refused
		uint64_t nextToken = 1ull << 48; // (apart from the init services' ids: an owner is one or the other, limen::addon::mountOf)
		limen::stl::vector<Entry> entries;
		limen::stl::vector<Loaded> loaded;
		limen::stl::vector<limen::stl::string> linked; // natives built into the engine: their folders are content
	};
	Registry& registry() {
		static auto* instance = new Registry; // never destroyed: loaded modules outlive main
		return *instance;
	}

	// a change under way: the scripts it runs can't change the lists it holds places in
	struct Busy {
		bool was;
		Busy() : was( registry().busy ) { registry().busy = true; }
		~Busy() { registry().busy = was; }
	};
	// addons change at the start menu, where no game's entities use what they made, and one at a time; why not, kept for refused()
	bool refuse() {
		Registry& r = registry();
		r.refused.clear();
		if ( r.busy ) r.refused = "an add-on is being changed";
		else if ( !limen::scene::scenes.empty() ) {
			const auto start = limen::config["engine"]["scenes"]["start"].as<limen::stl::string>( "" );
			if ( limen::scene::current().getComponent<limen::SceneBehavior::State>().name != start ) r.refused = "add-ons change at the start menu, not in a game";
		}
		return !r.refused.empty();
	}

	uint64_t processId() {
	#if LIMEN_ENV_WINDOWS
		return (uint64_t) _getpid();
	#elif LIMEN_ENV_DREAMCAST
		return 0;
	#else
		return (uint64_t) getpid();
	#endif
	}

	// a native addon's initialize, once the engine's has run, and its terminate, once for each initialize
	void initializeNative( Loaded& item ) {
		if ( !registry().started || item.initialized || !item.enabled ) return;
		item.initialized = true;
		if ( !item.entry || !item.entry->initialize ) return;
		limen::init::claim( item.token );
		item.entry->initialize();
		limen::init::claim( 0 );
	}
	void terminateNative( Loaded& item ) {
		if ( !item.initialized ) return;
		item.initialized = false;
		if ( item.entry && item.entry->terminate ) item.entry->terminate();
	}

	limen::stl::string baseNameOf( const limen::stl::string& rootName ) {
		limen::stl::string base = limen::io::filename( rootName );
		if ( base.ends_with( LIMEN_PACK_SUFFIX ) ) base.erase( base.size() - LIMEN_PACK_SUFFIX_SIZE );
		return base;
	}

	limen::stl::string rootNameOf( const limen::stl::string& rootUri ) {
		limen::stl::string root = rootUri;
		if ( !root.empty() && root.back() == '/' ) root.pop_back();
		return ::baseNameOf( root );
	}

	// where addons live: disc, lucid's /pc root, and the ramdisk (the latter two are KOS paths through sys://)
	limen::stl::vector<limen::stl::string> addonBases() {
		limen::stl::vector<limen::stl::string> bases;
#if LIMEN_ENV_DREAMCAST
		bases.emplace_back( "sys://pc/addons/" );
		bases.emplace_back( "sys://ram/addons/" );
#endif
		bases.emplace_back( "addons://" );
		return bases;
	}

#if LIMEN_ENV_DREAMCAST
	bool writeRamFile( const limen::stl::string& path, const limen::stl::vector<uint8_t>& bytes ) {
		file_t fd = fs_open( path.c_str(), O_WRONLY | O_CREAT | O_TRUNC );
		if ( fd == FILEHND_INVALID ) return false;
		size_t done = 0;
		while ( done < bytes.size() ) {
			const ssize_t wrote = fs_write( fd, bytes.data() + done, bytes.size() - done );
			if ( wrote <= 0 ) { fs_close( fd ); fs_unlink( path.c_str() ); return false; }
			done += (size_t) wrote;
		}
		fs_close( fd );
		return true;
	}
	void removeRamFile( const limen::stl::string& path ) {
		fs_unlink( path.c_str() );
	}
#endif

	void removeTemporary( const limen::stl::string& path ) {
		if ( path.empty() ) return;
#if LIMEN_ENV_DREAMCAST
		::removeRamFile( path );
#else
		limen::vfs::remove( path );
#endif
	}

	// a native addon runs with the engine's permissions: it loads only from what was put in an addons folder (a file there, or an entry of a
	// pack there; not what a mounted pack says is under addons://), and only once the user has enabled it, and only the library they enabled:
	// its hash is kept as theirs, engine.addons.trusted ({ library: hash }), and a library changed since is not run until enabled again
	constexpr const char* TRUSTED = "engine.addons.trusted";
	const char* OFF = "off until it is enabled: a native add-on runs with the engine's permissions";
	// a dev build's own: the hash the build recorded of a library it just built (exe/built/<file>.sha512, beside the engine: not in addons/, where
	// anything put there could vouch for itself), so a rebuilt game addon runs without being enabled again; "" none, or not a dev build
	limen::stl::string builtHash( const limen::stl::string& library ) {
	#if LIMEN_DEV_ENV && !LIMEN_ENV_DREAMCAST
		std::ifstream file( ( "./exe/built/" + limen::io::filename( library ) + ".sha512" ).c_str() );
		std::string hash;
		if ( file && file >> hash && hash.size() == 128 ) return limen::stl::string( hash.c_str() );
	#endif
		return "";
	}
	limen::stl::string trustOf( const limen::stl::string& library ) {
		const ext::json::Value trusted = limen::settings::get( TRUSTED );
		if ( !trusted.is_object() || !trusted.contains( library ) ) return ::builtHash( library );
		return trusted[library].as<limen::stl::string>( "" );
	}
	void trust( const limen::stl::string& library, const limen::stl::string& hash ) {
		ext::json::Value trusted = limen::settings::get( TRUSTED );
		if ( !trusted.is_object() ) trusted = ext::json::Value(); // (null: an object as a key is written)
		if ( hash.empty() ) { if ( trusted.is_object() ) trusted.erase( library ); }
		else trusted[library] = hash;
		if ( !trusted.is_object() || trusted.empty() ) limen::settings::reset( TRUSTED );
		else limen::settings::set( TRUSTED, trusted );
	}
	// a native addon not loaded: on (loaded at start) if the user enabled it, else off saying so
	void markNative( Entry& entry ) {
		entry.wantedEnabled = !::trustOf( entry.meta.library ).empty();
		entry.meta.why = entry.wantedEnabled ? "" : ::OFF;
	}
	limen::stl::string hashOf( const limen::stl::vector<uint8_t>& bytes ) {
		return ext::monocypher::hex( ext::monocypher::sha512( bytes.data(), bytes.size() ) );
	}
	// a native library's bytes from where it was installed: "" or why not
	limen::stl::string installedBytes( const limen::stl::string& library, limen::stl::vector<uint8_t>& bytes ) {
		for ( const auto& base : ::addonBases() ) {
			if ( !library.starts_with( base ) ) continue;
			const limen::stl::string rest = library.substr( base.size() );
			const size_t slash = rest.find( '/' );
			const limen::stl::string root = slash == limen::stl::string::npos ? "" : rest.substr( 0, slash );
			if ( root.ends_with( LIMEN_PACK_SUFFIX ) ) {
				// read from the pack itself, what a mount over the same name says aside
				if ( !limen::vfs::isPhysical( base + root ) ) return "its pack is not a file in an addons folder";
				limen::pack::Reader reader;
				if ( !reader.open( base + root ) ) return "its pack could not be read: " + reader.why;
				const auto* found = reader.find( rest.substr( slash + 1 ) );
				if ( !found || !reader.read( *found, bytes ) ) return "its library is not in its pack";
				return "";
			}
			if ( !limen::vfs::isPhysical( library ) ) return "its library is not a file in an addons folder";
			if ( !limen::io::readAsBuffer( bytes, library ) ) return "its library could not be read: " + library;
			return "";
		}
		return "its library is not in an addons folder";
	}

	// and it is signed by a publisher the engine trusts: Ed25519 over its bytes, as hex in <library>.sig beside it (in its pack for one in a
	// pack), checked against the public keys of engine.addons.publishers ({ name: hex }). The user enables it still: a signature says who
	// made it, the user that they want it. A build with LIMEN_ADDONS_UNSIGNED (make ADDONS_UNSIGNED=1) skips this, as the Dreamcast does
	constexpr const char* PUBLISHERS = "engine.addons.publishers";
	limen::stl::string attested( const limen::stl::string& library, const limen::stl::vector<uint8_t>& bytes ) {
	#if LIMEN_ADDONS_UNSIGNED || LIMEN_ENV_DREAMCAST
		return "";
	#else
		const limen::stl::string file = limen::io::filename( library ) + ".sig";
		limen::stl::vector<uint8_t> text;
		if ( !::installedBytes( library + ".sig", text ).empty() ) return "it is not signed: no " + file + " beside it";
		ext::monocypher::signature_t signature;
		if ( !ext::monocypher::unhex( limen::string::trim( limen::stl::string( text.begin(), text.end() ) ), signature ) ) return file + " is not a signature (128 hex digits)";
		bool known = false;
		const auto publishers = limen::settings::get( PUBLISHERS );
		for ( const auto& value : publishers ) {
			ext::monocypher::key_t key;
			if ( ext::monocypher::unhex( value.as<limen::stl::string>( "" ), key ) && ext::monocypher::check( signature, key, bytes.data(), bytes.size() ) ) { known = true; break; }
		}
		return known ? "" : "it is not signed by a publisher this engine trusts (engine.addons.publishers)";
	#endif
	}

	// a metadata path relative to its addon root; a full URI is left as it is
	limen::stl::string resolveInRoot( const limen::stl::string& path, const limen::stl::string& root ) {
		if ( path.empty() ) return "";
		if ( path.find( "://" ) != limen::stl::string::npos ) return limen::io::normalize( path );
		limen::stl::string relative = path;
		while ( !relative.empty() && relative.front() == '/' ) relative.erase( 0, 1 );
		return limen::io::resolveURI( relative, root );
	}

	Entry* entryOf( const limen::stl::string& name ) {
		for ( auto& entry : registry().entries ) if ( entry.meta.name == name ) return &entry;
		return NULL;
	}
	Loaded* loadedOf( const limen::stl::string& name, uint64_t token = 0 ) {
		for ( auto& item : registry().loaded ) {
			if ( item.name != name ) continue;
			if ( token && item.token != token ) continue;
			return &item;
		}
		return NULL;
	}
	void eraseLoaded( const limen::stl::string& name, uint64_t token ) {
		auto& loaded = registry().loaded;
		loaded.erase( std::remove_if( loaded.begin(), loaded.end(), [&]( const Loaded& item ){ return item.name == name && item.token == token; } ), loaded.end() );
	}

	void setError( Entry& entry, const limen::stl::string& why ) {
		entry.meta.loaded = false;
		entry.meta.enabled = false;
		entry.meta.status = "error";
		entry.meta.why = why;
	}

	void applyLoadedStatus( Entry& entry, const Loaded& item ) {
		entry.meta.loaded = true;
		entry.meta.enabled = item.enabled;
		entry.wantedEnabled = item.enabled;
		if ( item.kind == Kind::NATIVE ) entry.meta.status = item.enabled ? "loaded" : "disabled";
		else if ( item.kind == Kind::SCRIPT ) entry.meta.status = item.enabled ? ( item.scriptRan ? "running" : "pending" ) : "disabled";
		entry.meta.why.clear();
	}

	// content is what addons:// mounted as the engine started; a root found elsewhere (the Dreamcast's /pc and /ram) is listed, not mounted
	void markContent( Entry& entry ) {
		const bool mounted = entry.meta.root.starts_with( "addons://" );
		entry.wantedEnabled = true;
		entry.meta.loaded = mounted;
		entry.meta.enabled = mounted;
		entry.meta.status = mounted ? "mounted" : "not mounted";
		entry.meta.why = mounted ? "" : "content is mounted from addons/ as the engine starts";
	}

	bool addEntry( Entry&& entry ) {
		for ( const auto& other : registry().entries ) if ( other.meta.name == entry.meta.name ) {
			LIMEN_MSG_ERROR( "addon {}: its name is already used by {}", entry.meta.name, other.meta.root );
			return false;
		}
		registry().entries.emplace_back( std::move( entry ) );
		return true;
	}

	bool hasFallbackLibraryUnder( const limen::stl::string& root ) {
		for ( const auto& entry : registry().entries ) {
			if ( entry.meta.kind == "native" && !entry.hasMetadata && entry.meta.library.starts_with( root ) ) return true;
		}
		return false;
	}

	void ensureLuaMarker() {
#if LIMEN_USE_LUA
		Registry& r = registry();
		if ( r.luaReady || r.luaMarkerQueued ) return;
		r.luaMarkerQueued = true;
		ext::lua::onBeforeMain( []{ registry().luaReady = true; }, []{ registry().luaReady = false; } );
#endif
	}

	bool luaEnabled() {
#if LIMEN_USE_LUA
		return ext::lua::enabled;
#else
		return false;
#endif
	}

#if LIMEN_USE_LUA
	// read through the VFS, as ext::lua::run does: a script in an addon folder or pack
	struct ScriptReader {
		limen::stl::vector<uint8_t> buffer;
		bool used = false;
		static const char* read( lua_State*, void* data, size_t* size ) {
			auto* reader = (ScriptReader*) data;
			if ( !reader->used && !reader->buffer.empty() ) {
				*size = reader->buffer.size();
				reader->used = true;
				return (const char*) reader->buffer.data();
			}
			*size = 0;
			return NULL;
		}
	};
	// runs a script; one that returns a function gives the cleanup that disable/unload calls
	bool runScriptFile( const limen::stl::string& uri, std::function<void()>& cleanup, limen::stl::string& why ) {
		cleanup = {};
		if ( !ext::lua::enabled ) { why = "Lua is disabled"; return false; }
		const limen::stl::string resolved = limen::io::resolveURI( uri );
		limen::stl::vector<uint8_t> buffer;
		if ( !limen::io::readAsBuffer( buffer, resolved ) ) { why = "script could not be read: " + resolved; LIMEN_MSG_ERROR( "addon script {}: {}", resolved, why ); return false; }
		::ScriptReader reader{ std::move( buffer ), false };
		const limen::stl::string chunk = "@" + resolved;
		sol::load_result loaded = ext::lua::state.load( &::ScriptReader::read, &reader, chunk.c_str(), sol::load_mode::text ); // (no bytecode: LuaJIT runs it unchecked)
		if ( !loaded.valid() ) { sol::error err = loaded; why = err.what(); LIMEN_MSG_ERROR( "addon script {}: {}", resolved, why ); return false; }
		sol::protected_function script = loaded;
		auto result = script();
		if ( !result.valid() ) { sol::error err = result; why = err.what(); LIMEN_MSG_ERROR( "addon script {}: {}", resolved, why ); return false; }
		sol::object value = result.get<sol::object>();
		if ( value.get_type() == sol::type::function ) {
			sol::protected_function fn = value.as<sol::protected_function>();
			cleanup = [fn]{
				auto done = fn();
				if ( !done.valid() ) { sol::error err = done; LIMEN_MSG_ERROR( "addon script cleanup: {}", err.what() ); }
			};
		}
		return true;
	}
#endif

	bool loadNative( Entry& entryEntry ) {
		if ( limen::module::extension().empty() ) { setError( entryEntry, "dynamic module loading is not available on this platform" ); return false; }
		if ( entryEntry.meta.library.empty() ) { setError( entryEntry, "it names no library" ); return false; }
		if ( !limen::vfs::exists( entryEntry.meta.library ) ) { setError( entryEntry, "its library does not exist: " + entryEntry.meta.library ); return false; }
		limen::stl::vector<uint8_t> bytes;
		if ( const auto why = ::installedBytes( entryEntry.meta.library, bytes ); !why.empty() ) { setError( entryEntry, why ); return false; }
		const limen::stl::string hash = ::hashOf( bytes ), trusted = ::trustOf( entryEntry.meta.library );
		if ( trusted.empty() ) { registry().refused = entryEntry.meta.why = ::OFF; return false; }
		if ( trusted != hash ) { setError( entryEntry, "its library changed since it was enabled: enable it again to run it" ); return false; }
		if ( hash != ::builtHash( entryEntry.meta.library ) ) if ( const auto why = ::attested( entryEntry.meta.library, bytes ); !why.empty() ) { setError( entryEntry, why ); return false; }

		Loaded item;
		item.name = entryEntry.meta.name;
		item.root = entryEntry.meta.root;
		item.kind = Kind::NATIVE;
		item.enabled = entryEntry.wantedEnabled;
		item.library = entryEntry.meta.library;
		item.hash = hash;
		item.token = registry().nextToken++;

		limen::stl::string base;
		limen::stl::string temp;
#if LIMEN_ENV_DREAMCAST
		if ( !limen::vfs::isPhysical( entryEntry.meta.library ) ) {
			// a KOS loader only opens a KOS VFS file; a library in a pack is copied to the ramdisk first
			temp = "/ram/limen_addon_" + std::to_string( item.token ) + ".elf";
			if ( !::writeRamFile( temp, bytes ) ) { setError( entryEntry, "its library could not be written to the ramdisk" ); return false; }
			base = temp;
		} else {
			base = limen::vfs::resolveBase( entryEntry.meta.library );
		}
#else
		if ( !limen::vfs::isPhysical( entryEntry.meta.library ) ) {
			// the OS loader only opens a path; a library in a pack is staged as a temporary file first (the bytes trusted)
			temp = "user://tmp/limen_addon_" + std::to_string( ::processId() ) + "_" + std::to_string( item.token ) + "." + limen::module::extension(); // (an engine of its own each)
			if ( limen::io::write( temp, bytes ) != bytes.size() ) { ::removeTemporary( temp ); setError( entryEntry, "its library could not be written to " + temp ); return false; }
			base = limen::stl::string( std::filesystem::absolute( std::filesystem::path( limen::vfs::resolveBase( temp ).c_str() ) ).string().c_str() );
		} else {
			base = limen::vfs::resolveBase( entryEntry.meta.library );
		}
#endif
		auto failNative = [&]( limen::stl::string why ) -> bool {
			// a library whose statics registered what can't be undone stays open: closing it would leave them calling into nothing
			if ( item.module.loaded() && !limen::init::permanent( item.token ) ) item.module.unload();
			::removeTemporary( temp );
			temp.clear();
			item.temp.clear();
			setError( entryEntry, why );
			return false;
		};
		// its statics' registrations are made as it opens: under its token, so unloading it can tell what they left
		limen::init::claim( item.token );
		const bool opened = item.module.open( base );
		limen::init::claim( 0 );
		if ( !opened ) return failNative( item.module.error() );
#if LIMEN_ENV_DREAMCAST
		// KOS's loader has copied the ELF into its own image; the ramdisk source can go now
		::removeTemporary( temp );
		temp.clear();
#else
		item.temp = temp; // the OS loader may keep the staged file open until unload
#endif
		auto* resolve = (const ext::Entry* (*)()) item.module.symbol( "limen_ext_entry" );
		if ( !resolve ) return failNative( item.module.error() );
		const auto* entry = resolve();
		if ( !entry ) return failNative( "limen_ext_entry returned null" );
		if ( entry->version != 1 ) return failNative( FMT_FORMAT( "entry version {} (expected 1)", entry->version ) );

		// a library with no metadata takes the name the module gives itself; a metadata addon keeps its name (or its folder's)
		if ( !entryEntry.hasMetadata && entry->name && entry->name[0] && limen::stl::string( entry->name ) != entryEntry.meta.name ) {
			const limen::stl::string named = entry->name;
			for ( const auto& other : registry().entries ) if ( &other != &entryEntry && other.meta.name == named ) return failNative( "its module names it " + named + ", which is another addon's name" );
			if ( ::loadedOf( named ) ) return failNative( "there is already a loaded addon named " + named );
			entryEntry.meta.name = named;
			item.name = named;
		}
		if ( ::loadedOf( item.name ) ) return failNative( "there is already a loaded addon named " + item.name );

		{
			// (gone before a failure closes the module: what it holds is the module's code)
			limen::init::Service service( item.name );
			if ( entry->registerAll ) entry->registerAll( service );
			item.handle = limen::init::install( std::move( service ) );
		}
		if ( !item.handle.valid() ) return failNative( "its service was not installed" );
		item.entry = entry;
		if ( !entryEntry.wantedEnabled && !limen::init::disable( item.handle ) ) {
			if ( item.handle.valid() ) limen::init::remove( item.handle );
			item.handle = {};
			return failNative( "its service could not be disabled" );
		}
		item.enabled = entryEntry.wantedEnabled;
		registry().loaded.emplace_back( std::move( item ) );
		::initializeNative( registry().loaded.back() );
		entryEntry.meta.loaded = true;
		entryEntry.meta.enabled = entryEntry.wantedEnabled;
		entryEntry.meta.status = entryEntry.wantedEnabled ? "loaded" : "disabled";
		entryEntry.meta.why.clear();
		return true;
	}

	bool loadScript( Entry& entryEntry ) {
#if !LIMEN_USE_LUA
		setError( entryEntry, "Lua is not built in" );
		return false;
#else
		if ( entryEntry.meta.script.empty() ) { setError( entryEntry, "it names no script" ); return false; }
		if ( !limen::vfs::exists( entryEntry.meta.script ) ) { setError( entryEntry, "its script does not exist: " + entryEntry.meta.script ); return false; }
		if ( ::loadedOf( entryEntry.meta.name ) ) { setError( entryEntry, "there is already a loaded addon named " + entryEntry.meta.name ); return false; }

		Loaded item;
		item.name = entryEntry.meta.name;
		item.root = entryEntry.meta.root;
		item.kind = Kind::SCRIPT;
		item.script = entryEntry.meta.script;
		item.enabled = entryEntry.wantedEnabled;
		item.token = registry().nextToken++;
		const limen::stl::string name = item.name, script = item.script;
		const uint64_t token = item.token;
		registry().loaded.emplace_back( std::move( item ) );
		entryEntry.meta.loaded = true;
		entryEntry.meta.enabled = entryEntry.wantedEnabled;
		entryEntry.meta.status = entryEntry.wantedEnabled ? "pending" : "disabled";
		entryEntry.meta.why.clear();

		if ( registry().luaReady ) {
			if ( !entryEntry.wantedEnabled ) return true;
			if ( !luaEnabled() ) { setError( entryEntry, "Lua is disabled" ); ::eraseLoaded( name, token ); return false; }
			limen::stl::string why;
			std::function<void()> cleanup;
			if ( !runScriptFile( script, cleanup, why ) ) {
				setError( entryEntry, why );
				::eraseLoaded( name, token );
				return false;
			}
			if ( Loaded* stored = ::loadedOf( name, token ) ) { stored->cleanup = std::move( cleanup ); stored->scriptRan = true; }
			entryEntry.meta.status = "running";
			return true;
		}

		// before the Lua state is up: run when the state's tables are made, before the main script. A disabled addon is skipped
		// there, and enable() runs it directly once the state is ready.
		if ( !luaEnabled() && registry().luaMarkerQueued ) { setError( entryEntry, "Lua is disabled" ); ::eraseLoaded( name, token ); return false; }
		::ensureLuaMarker();
		ext::lua::onBeforeMain( [name, token]{
			const Loaded* item = ::loadedOf( name, token );
			if ( !item || !item->enabled || item->scriptRan ) return;
			::Busy busy;
			const limen::stl::string script = item->script;
			limen::stl::string why;
			std::function<void()> cleanup;
			const bool ran = ::runScriptFile( script, cleanup, why );
			Entry* entry = ::entryOf( name );
			if ( !ran ) {
				if ( entry ) ::setError( *entry, why );
				::eraseLoaded( name, token );
				return;
			}
			if ( Loaded* stored = ::loadedOf( name, token ) ) { stored->cleanup = std::move( cleanup ); stored->scriptRan = true; }
			if ( entry ) { entry->meta.loaded = true; entry->meta.enabled = true; entry->meta.status = "running"; entry->meta.why.clear(); }
		} );
		return true;
#endif
	}

	bool loadInternal( Entry& entry ) {
		if ( entry.meta.kind == "native" ) return ::loadNative( entry );
		if ( entry.meta.kind == "lua" ) return ::loadScript( entry );
		return false;
	}

	limen::stl::string whyOf( const limen::stl::string& name ) {
		for ( const auto& item : limen::addon::list() ) if ( item.name == name ) return item.why;
		return "";
	}

	limen::stl::string listText() {
		limen::stl::string out;
		for ( const auto& item : limen::addon::list() ) {
			if ( !out.empty() ) out += "\n";
			out += item.name + " [" + item.kind + "] (" + item.status + ")";
			if ( !item.why.empty() ) out += " - " + item.why;
		}
		return out.empty() ? limen::stl::string( "no add-ons found" ) : out;
	}

#if !LIMEN_ENV_DREAMCAST
	// a publisher's signing key: its seed as hex in a file of their own, outside the data and any repository
	limen::stl::string keygen( const limen::stl::string& path ) {
		const std::filesystem::path file( path.c_str() );
		if ( std::filesystem::exists( file ) ) return path + " is there already: a key is not written over";
		const auto seed = ext::monocypher::seed();
		{
			std::ofstream out( file, std::ios::binary );
			if ( !out ) return "could not write " + path;
			out << ext::monocypher::hex( seed ) << "\n";
		}
		std::error_code ignored;
		std::filesystem::permissions( file, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, std::filesystem::perm_options::replace, ignored );
		return "the key is " + path + " (keep it to yourself); its public key, for engine.addons.publishers: " + ext::monocypher::hex( ext::monocypher::publicKeyOf( seed ) );
	}
	// a library's signature, written beside it (before it goes into a pack)
	limen::stl::string signLibrary( const limen::stl::string& library, const limen::stl::string& path ) {
		std::ifstream in( std::filesystem::path( path.c_str() ) );
		std::string text;
		in >> text;
		ext::monocypher::seed_t seed;
		if ( !ext::monocypher::unhex( limen::stl::string( text.c_str() ), seed ) ) return path + " is not a key (`addon keygen <file>` makes one)";
		limen::stl::vector<uint8_t> bytes;
		if ( !limen::io::readAsBuffer( bytes, library ) ) return "could not read " + library;
		const auto signature = ext::monocypher::hex( ext::monocypher::sign( seed, bytes.data(), bytes.size() ) ) + "\n";
		const limen::stl::string written = library + ".sig";
		if ( limen::io::write( written, signature ) != signature.size() ) return "could not write " + written;
		return "signed " + library + " (" + written + ") by the key " + ext::monocypher::hex( ext::monocypher::publicKeyOf( seed ) );
	}
#endif
}

limen::stl::vector<pod::Addon> limen::addon::list() {
	if ( !registry().discovered ) limen::addon::refresh();
	limen::stl::vector<pod::Addon> out;
	out.reserve( registry().entries.size() );
	for ( const auto& entry : registry().entries ) out.emplace_back( entry.meta );
	return out;
}

namespace {
	// the loaded native add-on of an owner (its library's claim, or its service's handle); "" none
	limen::stl::string ownedBy( uint64_t owner ) {
		if ( !owner ) return "";
		for ( const auto& item : registry().loaded ) if ( item.kind == Kind::NATIVE && ( owner == item.token || owner == item.handle.id ) ) return item.name;
		return "";
	}
}
limen::stl::string limen::addon::mountOf( const limen::stl::string& uri ) { return ::ownedBy( limen::vfs::ownerOf( uri ) ); }
limen::stl::string limen::addon::readerOf( const limen::stl::string& uri ) {
	const auto* loader = limen::asset::loaderOf( uri );
	return loader ? ::ownedBy( loader->owner ) : "";
}
void limen::addon::linked( const limen::stl::string& name ) {
	auto& linked = registry().linked;
	if ( std::find( linked.begin(), linked.end(), name ) == linked.end() ) linked.emplace_back( name );
}

void limen::addon::refresh() {
	Registry& r = registry();
	if ( r.busy ) { r.refused = "an add-on is being changed"; return; } // (a script of one: the change holds a place in the list)
	r.entries.clear();

	limen::stl::vector<limen::stl::string> claimed; // metadata roots; their libraries are the metadata's, not fallbacks
	limen::stl::vector<limen::stl::string> undescribed;
	const auto bases = ::addonBases();
	for ( const auto& base : bases ) {
		auto files = limen::vfs::list( base, "", true );
		limen::stl::vector<limen::stl::string> roots;
		for ( const auto& file : files ) {
			const size_t slash = file.find( '/' );
			limen::stl::string root;
			if ( slash != limen::stl::string::npos ) root = file.substr( 0, slash );
			else if ( file.ends_with( LIMEN_PACK_SUFFIX ) ) root = file;
			if ( root.empty() ) continue;
			if ( std::find( roots.begin(), roots.end(), root ) == roots.end() ) roots.emplace_back( root );
		}
		std::sort( roots.begin(), roots.end() );

		for ( const auto& root : roots ) {
			const limen::stl::string rootUri = base + root + "/";
			const limen::stl::string metaFile = rootUri + "addon.json";
			if ( !limen::vfs::exists( metaFile ) ) { undescribed.emplace_back( rootUri ); continue; }

			limen::stl::string text;
			ext::json::Value json;
			const bool read = limen::io::readAsString( text, metaFile );
			if ( read ) ext::json::decode( json, text );
			claimed.emplace_back( rootUri );

			Entry entry;
			entry.meta.root = rootUri;
			entry.meta.name = ::baseNameOf( root );
			entry.hasMetadata = true;
			if ( !read || json.is_null() || !json.is_object() ) {
				LIMEN_MSG_ERROR( "addon {}: addon.json could not be read", root );
				entry.wantedEnabled = false;
				::setError( entry, "addon.json could not be read" );
				::addEntry( std::move( entry ) );
				continue;
			}

			limen::property::load( pod::Addon::properties(), &entry.meta, json );
			entry.nameExplicit = !entry.meta.name.empty();
			if ( entry.meta.name.empty() ) entry.meta.name = ::baseNameOf( root );
			entry.meta.icon = ::resolveInRoot( entry.meta.icon, rootUri );
			entry.meta.library = ::resolveInRoot( entry.meta.library, rootUri );
			// a library named without its extension is this platform's (source: source.so, source.dll)
			if ( !entry.meta.library.empty() && limen::io::filename( entry.meta.library ).find( '.' ) == limen::stl::string::npos && !limen::module::extension().empty() ) entry.meta.library += "." + limen::module::extension();
			entry.meta.script = ::resolveInRoot( entry.meta.script, rootUri );
			const bool hasLibrary = !entry.meta.library.empty();
			const bool hasScript = !entry.meta.script.empty();
			if ( hasLibrary && hasScript ) LIMEN_MSG_WARNING( "addon {}: it has both a library and a script; loading the library", root );
			entry.meta.kind = hasLibrary ? "native" : hasScript ? "lua" : "content";
			// built into the engine: its folder is all of it that is left to mount
			if ( hasLibrary && std::find( registry().linked.begin(), registry().linked.end(), entry.meta.name ) != registry().linked.end() ) { entry.meta.kind = "content"; entry.meta.library.clear(); }
			const bool wanted = entry.meta.enabled;
			entry.wantedEnabled = wanted;
			if ( entry.meta.kind == "content" ) {
				::markContent( entry );
			} else {
				entry.meta.loaded = false;
				entry.meta.enabled = false;
				entry.meta.status = "not loaded";
				entry.meta.why.clear();
				// a native one is the user's to turn on, not its metadata's
				if ( entry.meta.kind == "native" ) ::markNative( entry );
			}
			::addEntry( std::move( entry ) );
		}
	}

	// native libraries in the addon bases that no addon.json claims, as before
	const limen::stl::string extension = limen::module::extension();
	if ( !extension.empty() ) {
		for ( const auto& base : bases ) {
			auto libraries = limen::vfs::list( base, extension, true );
			std::sort( libraries.begin(), libraries.end() );
			for ( const auto& file : libraries ) {
				const limen::stl::string uri = base + file;
				bool claimedByMetadata = false;
				for ( const auto& root : claimed ) if ( uri.starts_with( root ) ) { claimedByMetadata = true; break; }
				if ( claimedByMetadata || !limen::vfs::isPhysical( uri ) ) continue;

				Entry entry;
				entry.meta.name = limen::io::basename( file );
				entry.meta.library = uri;
				entry.meta.root = limen::io::directory( uri );
				entry.meta.kind = "native";
				entry.meta.loaded = false;
				entry.meta.enabled = false;
				entry.meta.status = "not loaded";
				::markNative( entry );
				// a loaded library that its module renamed keeps that name across a refresh
				for ( const auto& item : r.loaded ) if ( item.kind == Kind::NATIVE && item.library == uri ) { entry.meta.name = item.name; break; }
				::addEntry( std::move( entry ) );
			}
		}
	}

	// addon roots without metadata or a native library are content
	for ( const auto& rootUri : undescribed ) {
		if ( ::hasFallbackLibraryUnder( rootUri ) ) continue;
		Entry entry;
		entry.meta.name = ::rootNameOf( rootUri );
		entry.meta.root = rootUri;
		entry.meta.kind = "content";
		::markContent( entry );
		::addEntry( std::move( entry ) );
	}

	// a loaded addon keeps its state, even if its metadata changed or went away
	for ( const auto& item : r.loaded ) {
		if ( Entry* found = ::entryOf( item.name ) ) ::applyLoadedStatus( *found, item );
		else {
			Entry made;
			made.meta.name = item.name;
			made.meta.root = item.root;
			made.meta.kind = ::kindName( item.kind );
			made.meta.loaded = true;
			made.meta.enabled = item.enabled;
			made.wantedEnabled = item.enabled;
			made.meta.status = item.kind == Kind::SCRIPT ? ( item.enabled ? ( item.scriptRan ? "running" : "pending" ) : "disabled" ) : ( item.enabled ? "loaded" : "disabled" );
			::addEntry( std::move( made ) );
		}
	}

	std::sort( r.entries.begin(), r.entries.end(), []( const Entry& a, const Entry& b ) {
		const auto lower = []( const limen::stl::string& s ){ return limen::string::lowercase( s ); };
		const auto la = lower( a.meta.name ), lb = lower( b.meta.name );
		return la != lb ? la < lb : a.meta.root < b.meta.root;
	} );
	r.discovered = true;
}

namespace {
	// the changes, each under a Busy of its caller's
	bool loadOf( const limen::stl::string& name ) {
		Entry* entry = ::entryOf( name );
		if ( !entry ) return false;
		if ( entry->meta.kind == "content" ) return true;
		if ( entry->meta.loaded ) return true;
		return ::loadInternal( *entry );
	}
	bool unloadOf( const limen::stl::string& name );
	bool enableOf( const limen::stl::string& name );
	bool disableOf( const limen::stl::string& name );
}

void limen::addon::loadAll() {
	limen::addon::refresh();
	::ensureLuaMarker();
	limen::stl::vector<limen::stl::string> names;
	for ( const auto& entry : registry().entries ) {
		if ( entry.meta.kind == "content" || entry.meta.loaded || !entry.wantedEnabled ) continue;
		names.emplace_back( entry.meta.name );
	}
	::Busy busy;
	for ( const auto& name : names ) ::loadOf( name );
}

limen::stl::string limen::addon::refused() { return registry().refused; }

bool limen::addon::load( const limen::stl::string& name ) {
	if ( !registry().discovered ) limen::addon::refresh();
	if ( ::refuse() ) return false;
	::Busy busy;
	return ::loadOf( name );
}

bool limen::addon::unload( const limen::stl::string& name ) {
	if ( !registry().discovered ) limen::addon::refresh();
	if ( ::refuse() ) return false;
	::Busy busy;
	return ::unloadOf( name );
}

namespace {
bool unloadOf( const limen::stl::string& name ) {
	Entry* entry = ::entryOf( name );
	if ( !entry || entry->meta.kind == "content" ) return false;
	Loaded* item = ::loadedOf( name );
	if ( !item ) return false;

	if ( item->kind == Kind::NATIVE ) {
		// what its statics registered with no undo would be left calling into a closed library
		if ( const size_t left = limen::init::permanent( item->token ) ) {
			registry().refused = FMT_FORMAT( "its library made {} registration(s) as it opened that can't be undone: it unloads when the engine restarts", left );
			return false;
		}
		limen::instantiator::collect( true ); // entities queued for deletion are destroyed while their behaviors' code is there
		::terminateNative( *item );
		if ( item->handle.valid() && !limen::init::remove( item->handle ) ) {
			LIMEN_MSG_ERROR( "addon {}: its registrations could not be removed", item->name );
			item->enabled = false;
			entry->wantedEnabled = false;
			entry->meta.enabled = false;
			entry->meta.status = "error";
			entry->meta.why = "its registrations could not be removed";
			return false;
		}
		const auto& module = item->module;
		const auto inModule = [&]( const void* address ){ return module.contains( address ); };
		// a mount its code reads left over (one it made as a scene loaded) goes while its code is there
		if ( const size_t left = limen::vfs::forget( inModule ) ) LIMEN_MSG_WARNING( "addon {}: {} mount(s) read by its code were still mounted", item->name, left );
		// a userdata of a type of its own left over is not destroyed through its closed code
		limen::userdata::forget( inModule );
		const void* code = item->module.symbol( "limen_ext_entry" );
		if ( !item->module.unload() ) {
			LIMEN_MSG_ERROR( "addon {}: {}", item->name, item->module.error() );
			item->enabled = false;
			item->handle = {};
			entry->wantedEnabled = false;
			entry->meta.enabled = false;
			entry->meta.status = "error";
			entry->meta.why = item->module.error();
			return false;
		}
		// still there: another handle to it, or a thread_local of its with a destructor (glibc keeps such a library until the thread ends);
		// its statics were not destroyed, so what they registered stays, and opening it again does not make them again
		if ( limen::module::mapped( code ) ) LIMEN_MSG_WARNING( "addon {}: its library stays loaded after closing it", item->name );
		::removeTemporary( item->temp );
		item->temp.clear();
		const uint64_t token = item->token;
		::eraseLoaded( item->name, token );
	} else {
		// its cleanup runs once its place is gone: what the script does can't reach it
		auto cleanup = std::move( item->cleanup );
		const bool ran = item->scriptRan;
		::eraseLoaded( item->name, item->token );
		if ( ran && cleanup ) cleanup();
	}

	entry->meta.loaded = false;
	entry->meta.enabled = false;
	entry->meta.status = "not loaded";
	entry->meta.why.clear();
	return true;
}
}

bool limen::addon::reload( const limen::stl::string& name ) {
	if ( !registry().discovered ) limen::addon::refresh();
	if ( ::refuse() ) return false;
	::Busy busy;
	Entry* entry = ::entryOf( name );
	if ( !entry || entry->meta.kind == "content" ) return false;
	if ( entry->meta.loaded && !::unloadOf( name ) ) return false;
	return ::loadOf( name );
}

bool limen::addon::enable( const limen::stl::string& name ) {
	if ( !registry().discovered ) limen::addon::refresh();
	if ( ::refuse() ) return false;
	::Busy busy;
	return ::enableOf( name );
}

namespace {
bool enableOf( const limen::stl::string& name ) {
	Entry* entry = ::entryOf( name );
	if ( !entry ) return false;
	if ( entry->meta.kind == "content" ) return true;
	if ( entry->meta.kind == "native" && !entry->meta.loaded ) {
		// the user's enabling it is their trust in its library, as it is now
		limen::stl::vector<uint8_t> bytes;
		if ( const auto why = ::installedBytes( entry->meta.library, bytes ); !why.empty() ) { setError( *entry, why ); return false; }
		if ( const auto why = ::attested( entry->meta.library, bytes ); !why.empty() ) { setError( *entry, why ); return false; }
		::trust( entry->meta.library, ::hashOf( bytes ) );
	}
	entry->wantedEnabled = true;
	if ( !entry->meta.loaded && !::loadOf( name ) ) return false;
	Loaded* item = ::loadedOf( name );
	if ( !item ) return false;
	if ( item->enabled ) {
		entry->meta.enabled = true;
		entry->meta.status = item->kind == Kind::NATIVE ? "loaded" : ( item->scriptRan ? "running" : "pending" );
		entry->meta.why.clear();
		return true;
	}

	if ( item->kind == Kind::NATIVE ) {
		::trust( item->library, item->hash ); // (the library running, which the file may no longer be)
		if ( !item->handle.valid() || !limen::init::enable( item->handle ) ) { setError( *entry, "its service could not be enabled" ); return false; }
		item->enabled = true;
		::initializeNative( *item );
		entry->meta.enabled = true;
		entry->meta.status = "loaded";
		entry->meta.why.clear();
		return true;
	}
	if ( item->kind == Kind::SCRIPT ) {
#if LIMEN_USE_LUA
		limen::stl::string why;
		if ( registry().luaReady ) {
			if ( !luaEnabled() ) { setError( *entry, "Lua is disabled" ); return false; }
			const limen::stl::string script = item->script;
			const uint64_t token = item->token;
			std::function<void()> cleanup;
			if ( !::runScriptFile( script, cleanup, why ) ) { entry->meta.enabled = false; entry->meta.status = "error"; entry->meta.why = why; return false; }
			item = ::loadedOf( name, token );
			if ( !item ) return false;
			item->cleanup = std::move( cleanup );
			item->scriptRan = true;
			item->enabled = true;
			entry->meta.enabled = true;
			entry->meta.status = "running";
			entry->meta.why.clear();
			return true;
		}
		if ( !luaEnabled() ) { setError( *entry, "Lua is disabled" ); return false; }
		// the callback queued at load runs it when the state is ready; a disabled-at-load item still has its callback
		item->enabled = true;
		entry->wantedEnabled = true;
		entry->meta.enabled = true;
		entry->meta.status = "pending";
		entry->meta.why.clear();
		return true;
#else
		setError( *entry, "Lua is not built in" );
		return false;
#endif
	}
	return false;
}

bool disableOf( const limen::stl::string& name ) {
	Entry* entry = ::entryOf( name );
	if ( !entry || entry->meta.kind == "content" ) return false;
	entry->wantedEnabled = false;
	if ( entry->meta.kind == "native" ) ::trust( entry->meta.library, "" ); // not run at the next start
	Loaded* item = ::loadedOf( name );
	if ( !item ) { if ( entry->meta.kind == "native" ) entry->meta.why = ::OFF; return true; }
	if ( item->kind == Kind::NATIVE ) {
		if ( item->handle.valid() && !limen::init::disable( item->handle ) ) {
			entry->meta.enabled = false;
			entry->meta.status = "error";
			entry->meta.why = "its service could not be disabled";
			return false;
		}
		item->enabled = false;
	} else {
		auto cleanup = std::move( item->cleanup );
		const bool ran = item->scriptRan;
		item->cleanup = {};
		item->scriptRan = false;
		item->enabled = false;
		if ( ran && cleanup ) cleanup();
	}
	entry->meta.loaded = true;
	entry->meta.enabled = false;
	entry->meta.status = "disabled";
	entry->meta.why.clear();
	return true;
}
}

bool limen::addon::disable( const limen::stl::string& name ) {
	if ( !registry().discovered ) limen::addon::refresh();
	if ( ::refuse() ) return false;
	::Busy busy;
	return ::disableOf( name );
}

bool limen::addon::enabled( const limen::stl::string& name ) {
	if ( !registry().discovered ) limen::addon::refresh();
	Entry* entry = ::entryOf( name );
	if ( !entry ) return false;
	return entry->meta.enabled;
}

void limen::addon::initialize() {
	Registry& r = registry();
	r.started = true;
	::Busy busy;
	for ( auto& item : r.loaded ) if ( item.kind == Kind::NATIVE ) ::initializeNative( item );
#if LIMEN_USE_LUA
	// Lua was disabled at launch: script callbacks never ran
	if ( !r.luaReady ) {
		limen::stl::vector<uint64_t> tokens;
		for ( const auto& item : r.loaded ) if ( item.kind == Kind::SCRIPT ) tokens.emplace_back( item.token );
		for ( const uint64_t token : tokens ) {
			Loaded* item = NULL;
			for ( auto& candidate : r.loaded ) if ( candidate.token == token ) { item = &candidate; break; }
			if ( !item ) continue;
			if ( Entry* entry = ::entryOf( item->name ) ) ::setError( *entry, "Lua is disabled" );
			::eraseLoaded( item->name, token );
		}
	}
#endif
}

void limen::addon::tick() {
	for ( auto& item : registry().loaded ) if ( item.kind == Kind::NATIVE && item.enabled && item.entry && item.entry->tick ) item.entry->tick();
}

void limen::addon::render() {
	for ( auto& item : registry().loaded ) if ( item.kind == Kind::NATIVE && item.enabled && item.entry && item.entry->render ) item.entry->render();
}

void limen::addon::terminate() {
	::Busy busy;
	auto& loaded = registry().loaded;
	for ( auto item = loaded.rbegin(); item != loaded.rend(); ++item ) {
		if ( item->kind == Kind::NATIVE ) {
			::terminateNative( *item );
			if ( item->handle.valid() ) limen::init::remove( item->handle );
			::removeTemporary( item->temp ); // (where the platform lets a loaded library's file go)
			item->temp.clear();
		} else if ( item->kind == Kind::SCRIPT ) {
			auto cleanup = std::move( item->cleanup );
			item->cleanup = {};
			if ( item->scriptRan && cleanup ) cleanup();
			item->scriptRan = false;
		}
	}
}

namespace {
	// the console's addon commands: `addon` lists/controls, `addons` opens the manager panel
	static limen::init::Registration AddonCommands( []{
		limen::console::registerCommand( "addon", "Add-ons: `addon` (list), `addon refresh`, `addon enable|disable|load|unload|reload <name>`, `addon keygen <key file>`, `addon sign <library> <key file>`", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			if ( arguments.empty() || arguments[0].empty() ) return ::listText();
			if ( arguments.size() == 1 && arguments[0] == "refresh" ) { limen::addon::refresh(); return ::listText(); }
		#if !LIMEN_ENV_DREAMCAST
			if ( arguments.size() == 2 && arguments[0] == "keygen" ) return ::keygen( arguments[1] );
			if ( arguments.size() == 3 && arguments[0] == "sign" ) return ::signLibrary( arguments[1], arguments[2] );
		#endif
			if ( arguments.size() == 2 && !arguments[1].empty() ) {
				const auto& verb = arguments[0], name = arguments[1];
				bool ok = false;
				if ( verb == "enable" ) ok = limen::addon::enable( name );
				else if ( verb == "disable" ) ok = limen::addon::disable( name );
				else if ( verb == "load" ) ok = limen::addon::load( name );
				else if ( verb == "unload" ) ok = limen::addon::unload( name );
				else if ( verb == "reload" ) ok = limen::addon::reload( name );
				if ( ok ) return verb + " " + name;
				const auto refused = limen::addon::refused();
				const auto why = refused.empty() ? ::whyOf( name ) : refused;
				return "could not " + verb + " " + name + ( why.empty() ? "" : ": " + why );
			}
			return limen::stl::string( "addon | addon refresh | addon enable|disable|load|unload|reload <name> | addon keygen <key file> | addon sign <library> <key file>" );
		} );
		limen::console::registerCommand( "addons", "The add-on manager panel; `addons list`: what addons/ has", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			const limen::stl::string text = limen::string::trim( arguments.empty() ? limen::stl::string() : arguments[0] );
			if ( text.empty() ) {
				pod::payloads::menuOpen payload;
				payload.name = "addons";
				limen::hook::call( "menu:Open", payload );
				return "add-on manager";
			}
			if ( text == "list" ) return ::listText();
			return "invalid invocation: addons [list]";
		} );
	} );
}
