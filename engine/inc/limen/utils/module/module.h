#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#include <cstdint>

namespace pod {
	// a symbol of the engine's a library can resolve (laid out as KallistiOS's export_sym_t)
	struct LIMEN_API ModuleSymbol { const char* name = NULL; uintptr_t address = 0; };
}

namespace limen {
	namespace module {
		// a loaded native library: open() loads it, symbol() resolves a symbol; unload() closes it and must come after every
		// registration and live reference into it is gone. The destructor does not unload (a module that was never explicitly
		// unloaded stays open for the process lifetime).
		class LIMEN_API Module {
		public:
			Module() = default;
			Module( const Module& ) = delete;
			Module& operator=( const Module& ) = delete;
			Module( Module&& ) noexcept;
			Module& operator=( Module&& ) noexcept;
			~Module();

			// false with error() set: missing, unreadable, or already loaded
			bool open( const limen::stl::string& filename );
			bool loaded() const { return m_handle != NULL; }
			// NULL with error() set if the name is not there, or the module is not loaded; a symbol that is there is the module's address
			void* symbol( const limen::stl::string& name );
			const limen::stl::string& error() const { return m_error; }
			// whether an address (a function's, a static's) is in the module's image; false where the platform can't tell
			bool contains( const void* address ) const;
			// false with error() set: not loaded, or the platform could not close it
			bool unload();
		private:
			void* m_handle = NULL;
			limen::stl::string m_error;
		};

		// the extension native addon libraries use on this platform ("so", "dll", "dylib", "elf", or "" where dynamic loading is not available)
		const limen::stl::string& LIMEN_API extension();
		// whether the code at `address` is in a library still in the process (false where that can't be told)
		bool LIMEN_API mapped( const void* address );

		// the engine's symbols as a file of its link lists them (a Dreamcast disc built with DC_ADDONS=all: limen.syms): "limen-symbols <link id>",
		// then "<address> <name>" lines, read in place (each name ends where its line did), and a last { NULL, 0 }. False: not one, or another link's
		bool LIMEN_API readSymbols( limen::stl::vector<uint8_t>& text, uint32_t id, limen::stl::vector<pod::ModuleSymbol>& out );
	}
}
