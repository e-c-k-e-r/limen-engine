#pragma once

#include <limen/config.h>
#if LIMEN_ENV_DREAMCAST

#include <limen/ext/ext.h>
#include <kos/library.h>
#include <kos/exports.h>
#include <kos/nmmgr.h>

#include <cstdint>
#include <cstddef>

// KOS's loader wants a loadable library with lib_get_name/lib_get_version/lib_open/lib_close, and resolves
// the addon's symbols through a registered symtab. It is auto-included from ext.h when the DC addon build
// defines LIMEN_BUILDING_ADDON; LIMEN_ADDON_NAME names the library (else Entry::name), and LIMEN_ADDON_CTORS
// runs the constructor/destructor arrays from the DC addon linker script. The engine it loads into is built with
// DC_ADDONS (the modules' .elf files, or all): the table of its symbols an addon resolves against.
extern "C" const ext::Entry* LIMEN_MODULE_EXPORT limen_ext_entry();
#if defined( LIMEN_ADDON_CTORS )
extern "C" char __ctors[], __ctors_end[], __dtors[], __dtors_end[];
extern "C" char __init_array_start[], __init_array_end[], __fini_array_start[], __fini_array_end[];
#endif

namespace limen::addon::dreamcast {
	inline export_sym_t exports[] = {
		{ "limen_ext_entry", (uintptr_t) &limen_ext_entry },
		{ nullptr, 0 },
	};
	inline symtab_handler_t handler = {
		{
			"",
			0,
			0x00010000,
			0,
			NMMGR_TYPE_SYMTAB,
			NMMGR_LIST_INIT
		},
		exports
	};
	inline void setPath( const char* name ) {
		const char prefix[] = "sym/addon/";
		size_t pos = 0;
		for ( size_t i = 0; i < sizeof( prefix ) - 1; ++i ) handler.nmmgr.pathname[pos++] = prefix[i];
		for ( size_t i = 0; name[i] && pos < NAME_MAX - 1; ++i ) handler.nmmgr.pathname[pos++] = name[i];
		handler.nmmgr.pathname[pos] = '\0';
	}
#if defined( LIMEN_ADDON_CTORS )
	// the addon's linker script gives us the constructor/destructor arrays; KOS's loader copies and relocates them but does not run them
	inline void callForward( char* begin, char* end ) {
		for ( char* p = begin; p < end; p += sizeof( void* ) ) {
			void* fn = *(void**) p;
			if ( !fn || fn == (void*) -1 ) continue;
			reinterpret_cast<void(*)()>( fn )();
		}
	}
	inline void callBackward( char* begin, char* end ) {
		for ( char* p = end; p > begin; p -= sizeof( void* ) ) {
			void* fn = *(void**) ( p - sizeof( void* ) );
			if ( !fn || fn == (void*) -1 ) continue;
			reinterpret_cast<void(*)()>( fn )();
		}
	}
	inline void runConstructors() { callForward( __ctors, __ctors_end ); callForward( __init_array_start, __init_array_end ); }
	inline void runDestructors() { callBackward( __fini_array_start, __fini_array_end ); callBackward( __dtors, __dtors_end ); }
#endif
}

extern "C" __attribute__((used)) inline const char* lib_get_name() {
#if defined( LIMEN_ADDON_NAME )
	return LIMEN_ADDON_NAME;
#else
	const ext::Entry* entry = limen_ext_entry();
	return entry && entry->name && entry->name[0] ? entry->name : "limen_addon";
#endif
}
extern "C" __attribute__((used)) inline uint32_t lib_get_version() { return 1; }
extern "C" __attribute__((used)) inline int lib_open( klibrary_t* ) {
	limen::addon::dreamcast::setPath( lib_get_name() );
	if ( nmmgr_handler_add( &limen::addon::dreamcast::handler.nmmgr ) < 0 ) return -1;
#if defined( LIMEN_ADDON_CTORS )
	limen::addon::dreamcast::runConstructors();
#endif
	return 0;
}
extern "C" __attribute__((used)) inline int lib_close( klibrary_t* ) {
#if defined( LIMEN_ADDON_CTORS )
	limen::addon::dreamcast::runDestructors();
#endif
	return nmmgr_handler_remove( &limen::addon::dreamcast::handler.nmmgr ) < 0 ? -1 : 0;
}

#endif
