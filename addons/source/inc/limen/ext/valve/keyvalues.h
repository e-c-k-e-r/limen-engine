#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

namespace ext {
	namespace valve {
		// Valve KeyValues text: VMT, BSP entity lump, .phy, .vdf
		struct KeyValues {
			limen::stl::string key;
			limen::stl::string value; // of a pair
			limen::stl::vector<KeyValues> children; // of a block, in the file's order
			bool block = false;

			// first entry with the key, case insensitive like the game's FindKey, NULL if none
			const KeyValues* find( const limen::stl::string& key ) const;
			// value of the last pair with the key, `fallback` when none
			limen::stl::string get( const limen::stl::string& key, const limen::stl::string& fallback = "" ) const;
		};

		struct KeyValuesOptions {
			bool escapes = false;
			limen::stl::vector<limen::stl::string> defines = { "WIN32", "WINDOWS" };
		};

		// what was read is in `root` even if the text was cut short, false when not whole
		bool parseKeyValues( KeyValues& root, const limen::stl::string& text, const KeyValuesOptions& options = KeyValuesOptions{} );
		// UTF-16 (little end first, a BOM or none: Source's resource files) as UTF-8
		limen::stl::string utf8Of( const limen::stl::vector<uint8_t>& bytes );
	}
}
#endif
