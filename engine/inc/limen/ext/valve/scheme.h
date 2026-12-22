#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/utils/serialize/serializer.h>

namespace ext {
	namespace valve {
		// a source vgui scheme, resource/SourceScheme.res, as gui skin keys: bevelled, BaseSettings colours, the Default font's size and file
		// the font file is its name, tahoma.ttf, tried before `fonts`, the game's own files
		ext::json::Value LIMEN_API schemeToSkin( const KeyValues& scheme, const limen::stl::vector<limen::stl::string>& fonts = {} );
		// from the vfs or a steam library, "Half-Life 2/hl2/resource/sourcescheme.res", over its #base files beside it or in platform/resource
		// CustomFontFiles are looked up where the game keeps them; null when it can't be read
		ext::json::Value LIMEN_API loadScheme( const limen::stl::string& path );
	}
}
#endif
