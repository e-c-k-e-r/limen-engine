#include <limen/utils/module/module.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <utility>

#if LIMEN_ENV_WINDOWS
	#include <limen/spec/windows.h>
	#include <string>
#elif LIMEN_ENV_LINUX || LIMEN_ENV_OSX || LIMEN_ENV_FREEBSD
	#include <dlfcn.h>
	#if LIMEN_ENV_LINUX
		#include <link.h>
	#endif
#elif LIMEN_ENV_DREAMCAST
	#include <kos/library.h>
	#include <kos/exports.h>
	#include <kos/nmmgr.h>
	#include <string>
	extern "C" {
		extern export_sym_t limen_engine_exports[];
		__attribute__((weak)) export_sym_t limen_engine_exports[] = { { nullptr, 0 } }; // the generated table overrides this in the final link
		extern char limen_link_id[]; // its address is this link's id (the link's --defsym): what a limen.syms says it lists
	}
	#include <limen/utils/io/file.h>
	static_assert( sizeof( pod::ModuleSymbol ) == sizeof( export_sym_t ) && offsetof( pod::ModuleSymbol, address ) == offsetof( export_sym_t, ptr ), "a ModuleSymbol is an export_sym_t" );
#endif

limen::module::Module::Module( limen::module::Module&& other ) noexcept : m_handle( other.m_handle ), m_error( std::move( other.m_error ) ) {
	other.m_handle = NULL;
	other.m_error.clear();
}
limen::module::Module& limen::module::Module::operator=( limen::module::Module&& other ) noexcept {
	if ( this == &other ) return *this;
	this->m_handle = other.m_handle;
	this->m_error = std::move( other.m_error );
	other.m_handle = NULL;
	other.m_error.clear();
	return *this;
}
#if LIMEN_ENV_DREAMCAST
namespace {
	// the engine's symbols, registered with KOS's name manager so loaded ELF addons can resolve them
	symtab_handler_t engineExports = {
		{
			"sym/engine",
			0,
			0x00010000,
			0,
			NMMGR_TYPE_SYMTAB,
			NMMGR_LIST_INIT
		},
		limen_engine_exports
	};
	limen::init::Registration EngineExportTable( []{
		if ( !limen_engine_exports[0].name ) return; // a build without DC_ADDONS: the empty table
		if ( nmmgr_handler_add( &engineExports.nmmgr ) < 0 ) LIMEN_MSG_ERROR( "module: engine exports could not be registered" );
	} );
}
#endif
limen::module::Module::~Module() {
	// unloading is explicit: a Module that was never unload()'d leaves its handle open
}

bool limen::module::Module::open( const limen::stl::string& filename ) {
	this->m_error.clear();
	if ( this->m_handle ) {
		this->m_error = "module is already loaded";
		return false;
	}
#if LIMEN_ENV_WINDOWS
	// windows.h is contained to this translation unit; UTF-8 to UTF-16 for LoadLibraryW
	const int length = MultiByteToWideChar( CP_UTF8, 0, filename.c_str(), -1, NULL, 0 );
	if ( length <= 0 ) {
		this->m_error = "module path is not valid UTF-8";
		return false;
	}
	std::wstring wide( (size_t) length, L'\0' );
	MultiByteToWideChar( CP_UTF8, 0, filename.c_str(), -1, wide.data(), length );
	HMODULE handle = LoadLibraryW( wide.c_str() );
	if ( !handle ) {
		this->m_error = "LoadLibraryW failed (" + std::to_string( (unsigned long) GetLastError() ) + ")";
		return false;
	}
	this->m_handle = (void*) handle;
	return true;
#elif LIMEN_ENV_LINUX || LIMEN_ENV_OSX || LIMEN_ENV_FREEBSD
	dlerror();
	void* handle = dlopen( filename.c_str(), RTLD_NOW | RTLD_LOCAL );
	if ( !handle ) {
		const char* why = dlerror();
		this->m_error = why ? why : "dlopen failed";
		return false;
	}
	this->m_handle = handle;
	return true;
#elif LIMEN_ENV_DREAMCAST
	// library_open copies the ELF into its own image (a ramdisk source file can be unlinked once this returns), its symbols patched as it does
	klibrary_t* library = NULL;
	if ( limen_engine_exports[0].name ) library = library_open( NULL, filename.c_str() );
	else {
		// a disc built with DC_ADDONS=all has no table: the engine's symbols are its limen.syms (the disc's, or lucid's /pc for a pushed
		// program), registered only while the library opens
		if ( !filename.empty() && filename[0] == '/' && !limen::io::exists( "sys:/" + filename ) ) { this->m_error = "library_open failed: " + filename; return false; } // (before reading the symbols for it)
		limen::stl::vector<uint8_t> text;
		limen::stl::vector<pod::ModuleSymbol> table;
		bool found = false;
		for ( const char* path : { "sys://cd/limen.syms", "sys://pc/limen.syms" } ) {
			if ( !limen::io::readAsBuffer( text, path ) ) continue;
			if ( ( found = limen::module::readSymbols( text, (uint32_t) (uintptr_t) limen_link_id, table ) ) ) break;
		}
		if ( !found ) {
			this->m_error = "this build has no table of the engine's symbols for a library to use, nor a limen.syms of its link (DC_ADDONS, the modules' .elf files or all, builds one)";
			return false;
		}
		symtab_handler_t symbols = { { "sym/engine", 0, 0x00010000, 0, NMMGR_TYPE_SYMTAB, NMMGR_LIST_INIT }, (export_sym_t*) table.data() };
		if ( nmmgr_handler_add( &symbols.nmmgr ) < 0 ) { this->m_error = "the engine's symbols could not be registered"; return false; }
		library = library_open( NULL, filename.c_str() );
		nmmgr_handler_remove( &symbols.nmmgr );
	}
	if ( !library ) {
		this->m_error = "library_open failed: " + filename;
		return false;
	}
	this->m_handle = library;
	return true;
#else
	(void) filename;
	this->m_error = "dynamic module loading is not available on this platform";
	return false;
#endif
}

void* limen::module::Module::symbol( const limen::stl::string& name ) {
	this->m_error.clear();
	if ( !this->m_handle ) {
		this->m_error = "module is not loaded";
		return NULL;
	}
#if LIMEN_ENV_WINDOWS
	void* symbol = (void*) GetProcAddress( (HMODULE) this->m_handle, name.c_str() );
	if ( !symbol ) {
		this->m_error = "GetProcAddress failed (" + std::to_string( (unsigned long) GetLastError() ) + ")";
		return NULL;
	}
	return symbol;
#elif LIMEN_ENV_LINUX || LIMEN_ENV_OSX || LIMEN_ENV_FREEBSD
	dlerror();
	void* symbol = dlsym( this->m_handle, name.c_str() );
	const char* why = dlerror();
	if ( why ) {
		this->m_error = why;
		return NULL;
	}
	return symbol;
#elif LIMEN_ENV_DREAMCAST
	const char* addonName = library_get_name( (klibrary_t*) this->m_handle );
	if ( !addonName ) { this->m_error = "library has no name"; return NULL; }
	const std::string path = "sym/addon/" + std::string( addonName );
	export_sym_t* symbol = export_lookup_path( name.c_str(), path.c_str() );
	if ( !symbol ) { this->m_error = "symbol not exported by addon: " + name; return NULL; }
	return (void*) symbol->ptr;
#else
	(void) name;
	this->m_error = "dynamic module loading is not available on this platform";
	return NULL;
#endif
}

bool limen::module::Module::contains( const void* address ) const {
	if ( !this->m_handle || !address ) return false;
#if LIMEN_ENV_WINDOWS
	HMODULE owner = NULL;
	if ( !GetModuleHandleExW( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) address, &owner ) ) return false;
	return owner == (HMODULE) this->m_handle;
#elif LIMEN_ENV_LINUX && defined(__GLIBC__)
	struct link_map* own = NULL;
	if ( dlinfo( this->m_handle, RTLD_DI_LINKMAP, &own ) != 0 || !own ) return false;
	Dl_info info;
	struct link_map* found = NULL;
	if ( !dladdr1( address, &info, (void**) &found, RTLD_DL_LINKMAP ) || !found ) return false;
	return found == own;
#elif LIMEN_ENV_DREAMCAST
	const auto& image = ( (klibrary_t*) this->m_handle )->image;
	const uintptr_t at = (uintptr_t) address, from = (uintptr_t) image.data;
	return at >= from && at < from + image.size;
#else
	return false;
#endif
}

bool limen::module::mapped( const void* address ) {
	if ( !address ) return false;
#if LIMEN_ENV_WINDOWS
	HMODULE owner = NULL;
	return GetModuleHandleExW( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) address, &owner ) && owner;
#elif LIMEN_ENV_LINUX && defined(__GLIBC__)
	Dl_info info;
	return dladdr( address, &info ) != 0;
#else
	return false;
#endif
}

bool limen::module::Module::unload() {
	this->m_error.clear();
	if ( !this->m_handle ) {
		this->m_error = "module is not loaded";
		return false;
	}
#if LIMEN_ENV_WINDOWS
	if ( !FreeLibrary( (HMODULE) this->m_handle ) ) {
		this->m_error = "FreeLibrary failed (" + std::to_string( (unsigned long) GetLastError() ) + ")";
		return false;
	}
	this->m_handle = NULL;
	return true;
#elif LIMEN_ENV_LINUX || LIMEN_ENV_OSX || LIMEN_ENV_FREEBSD
	if ( dlclose( this->m_handle ) != 0 ) {
		const char* why = dlerror();
		this->m_error = why ? why : "dlclose failed";
		return false;
	}
	this->m_handle = NULL;
	return true;
#elif LIMEN_ENV_DREAMCAST
	if ( library_close( (klibrary_t*) this->m_handle ) != 0 ) {
		this->m_error = "library_close failed";
		return false;
	}
	this->m_handle = NULL;
	return true;
#else
	this->m_error = "dynamic module loading is not available on this platform";
	return false;
#endif
}

bool limen::module::readSymbols( limen::stl::vector<uint8_t>& text, uint32_t id, limen::stl::vector<pod::ModuleSymbol>& out ) {
	out.clear();
	static constexpr char HEADER[] = "limen-symbols ";
	const size_t header = sizeof( HEADER ) - 1;
	if ( text.size() <= header || std::memcmp( text.data(), HEADER, header ) != 0 ) return false;
	text.push_back( 0 ); // (where strtoul stops at the latest; before the names point in)
	char* at = (char*) text.data() + header;
	char* const end = (char*) text.data() + text.size() - 1;
	if ( (uint32_t) std::strtoul( at, &at, 16 ) != id || *at != '\n' ) return false;
	out.reserve( (size_t) std::count( at, end, '\n' ) + 1 );
	while ( at < end ) {
		if ( *at == '\n' ) { ++at; continue; }
		const uintptr_t address = (uintptr_t) std::strtoul( at, &at, 16 );
		if ( *at != ' ' ) { out.clear(); return false; }
		char* name = ++at;
		while ( at < end && *at != '\n' ) ++at;
		*at++ = '\0';
		out.push_back( { name, address } );
	}
	out.push_back( {} );
	return true;
}

const limen::stl::string& limen::module::extension() {
	static const limen::stl::string value =
	#if LIMEN_ENV_WINDOWS
		"dll";
	#elif LIMEN_ENV_OSX
		"dylib";
	#elif LIMEN_ENV_LINUX || LIMEN_ENV_FREEBSD
		"so";
	#elif LIMEN_ENV_DREAMCAST
		"elf";
	#else
		"";
	#endif
	return value;
}
