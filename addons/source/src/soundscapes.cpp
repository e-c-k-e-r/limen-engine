#if LIMEN_USE_VALVE
// Source's soundscapes (c_soundscape.cpp): scripts of loops, random sounds and other soundscapes, as the engine's (limen::SoundscapeBehavior)
#include <limen/ext/valve/soundscapes.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/ext/valve/common.h>
#include <limen/engine/audio/soundscape.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>

#include <cmath>
#include <mutex>

namespace {
	using KeyValues = ext::valve::KeyValues;
	using Loop = limen::SoundscapeBehavior::Loop;
	using Random = limen::SoundscapeBehavior::Random;
	constexpr int DEPTH = 8; // how deep soundscapes play soundscapes (c_soundscape.cpp's MAX_SOUNDSCAPE_RECURSION)

	// the scripts read: each map's soundscapes by name (lowercase), its own file's over its game's
	struct Scripts {
		std::mutex mutex;
		limen::stl::unordered_map<limen::stl::string, limen::stl::unordered_map<limen::stl::string, KeyValues>> byMap;
	};
	Scripts& scripts() { static auto* instance = new Scripts; return *instance; }

	bool readFile( pod::Mount& mount, const limen::stl::string& file, KeyValues& root ) {
		if ( !mount.exists || !mount.read || !mount.exists( mount, file ) ) return false;
		limen::stl::vector<uint8_t> bytes;
		if ( !mount.read( mount, file, bytes ) || bytes.empty() ) return false;
		ext::valve::parseKeyValues( root, limen::stl::string( bytes.begin(), bytes.end() ) );
		return true;
	}
	// a file's soundscapes into `into`, later over earlier
	void take( const KeyValues& root, limen::stl::unordered_map<limen::stl::string, KeyValues>& into ) {
		for ( const auto& block : root.children ) if ( block.block && !block.children.empty() ) into[limen::string::lowercase( block.key )] = block;
	}
	// every game's manifest's files, the first game's soundscape of a name kept; then the map's own file of each game over them
	const limen::stl::unordered_map<limen::stl::string, KeyValues>& soundscapesOf( const limen::stl::string& map ) {
		auto& s = ::scripts();
		auto found = s.byMap.find( map );
		if ( found != s.byMap.end() ) return found->second;
		auto& out = s.byMap[map];
		limen::stl::string prefix, relative;
		limen::io::splitUri( "valve://scripts", prefix, relative );
		limen::vfs::Lock mounted;
		for ( auto& mount : limen::vfs::mounts ) {
			if ( mount.prefix != prefix ) continue;
			KeyValues manifest;
			if ( !::readFile( mount, "scripts/soundscapes_manifest.txt", manifest ) ) continue;
			limen::stl::unordered_map<limen::stl::string, KeyValues> game;
			for ( const auto& list : manifest.children ) for ( const auto& entry : list.children ) {
				if ( entry.block || limen::string::lowercase( entry.key ) != "file" ) continue;
				KeyValues file;
				if ( ::readFile( mount, limen::string::lowercase( limen::string::replace( entry.value, "\\", "/" ) ), file ) ) ::take( file, game );
			}
			for ( auto& [ name, block ] : game ) if ( !out.count( name ) ) out[name] = std::move( block );
		}
		if ( !map.empty() ) for ( auto& mount : limen::vfs::mounts ) {
			KeyValues file;
			if ( mount.prefix == prefix && ::readFile( mount, FMT_FORMAT( "scripts/soundscapes_{}.txt", map ), file ) ) ::take( file, out );
		}
		return out;
	}

	// "a,b" or "a" (interval.cpp)
	pod::Vector2f interval( const limen::stl::string& text, float fallback ) {
		if ( limen::string::trim( text ).empty() ) return { fallback, fallback };
		const auto comma = text.find( ',' );
		const float a = (float) std::atof( text.c_str() );
		const float b = comma == limen::stl::string::npos ? a : (float) std::atof( text.c_str() + comma + 1 );
		return { a, b };
	}
	// SNDLVL_70dB (any case) or a number, else 75; attenuation a: 50 + 20 / a (soundflags.h)
	float soundlevel( const KeyValues& block, float fallback ) {
		float level = fallback;
		for ( const auto& entry : block.children ) {
			const auto key = limen::string::lowercase( entry.key );
			if ( key == "attenuation" ) { const float a = (float) std::atof( entry.value.c_str() ); level = a > 0.0f ? 50.0f + 20.0f / a : 0.0f; }
			else if ( key == "soundlevel" ) {
				const auto value = limen::string::lowercase( limen::string::trim( entry.value ) );
				if ( value.starts_with( "sndlvl_" ) ) {
					const auto rest = value.substr( 7 );
					if ( rest == "none" ) level = 0.0f;
					else if ( rest == "norm" ) level = 75.0f;
					else if ( rest == "idle" ) level = 60.0f;
					else if ( rest == "talking" ) level = 80.0f;
					else if ( rest == "static" ) level = 66.0f;
					else if ( rest == "statement" ) level = 70.0f;
					else if ( rest == "gunfire" ) level = 140.0f;
					else { const int n = std::atoi( rest.c_str() ); level = n >= 1 && n <= 180 ? (float) n : 75.0f; }
				} else level = (float) std::atoi( value.c_str() );
			}
		}
		return level;
	}
	// how far a sound of that level is heard: where Source's falloff (1000 units over its attenuation) reaches nothing; nan for none
	float radiusOf( float level ) {
		if ( !( level > 0.0f ) ) return NAN;
		const float attenuation = level > 50.0f ? 20.0f / ( level - 50.0f ) : 4.0f;
		return 1000.0f / attenuation * impl::sourceToMeters;
	}
	limen::stl::string wave( const limen::stl::string& name ) {
		size_t at = 0;
		while ( at < name.size() && limen::stl::string( "*#@<>^)($?!~%&}" ).find( name[at] ) != limen::stl::string::npos ) ++at;
		const auto rest = limen::string::lowercase( limen::string::replace( limen::string::trim( name.substr( at ) ), "\\", "/" ) );
		return rest.empty() ? rest : "valve://sound/" + rest;
	}
	float middle( const pod::Vector2f& range ) { return ( range.x + range.y ) * 0.5f; }

	// where a sound of a block is heard: an override, its position after the offset, "random", else an ambient override or everywhere
	int32_t placeOf( const KeyValues& block, int32_t offset, int32_t override, int32_t ambient ) {
		if ( override >= 0 ) return override;
		const auto* position = block.find( "position" );
		if ( position && limen::string::lowercase( position->value ) == "random" ) return -2;
		if ( position ) return offset + std::atoi( position->value.c_str() );
		return ambient;
	}
	void flatten( const limen::stl::unordered_map<limen::stl::string, KeyValues>& all, const KeyValues& soundscape, float volume, int32_t offset, int32_t override, int32_t ambient, int depth,
		limen::stl::vector<Loop>& loops, limen::stl::vector<Random>& randoms ) {
		if ( depth > DEPTH ) return;
		for ( const auto& entry : soundscape.children ) {
			const auto kind = limen::string::lowercase( entry.key );
			if ( kind == "playlooping" ) {
				Loop loop;
				loop.sound = ::wave( entry.get( "wave" ) );
				loop.volume = ::middle( ::interval( entry.get( "volume" ), 0.0f ) ) * volume;
				if ( loop.sound.empty() || !( loop.volume > 0.0f ) ) continue; // (Source plays none of volume 0)
				loop.pitch = ::middle( ::interval( entry.get( "pitch" ), 100.0f ) ) / 100.0f;
				loop.place = ::placeOf( entry, offset, override, ambient );
				loop.radius = ::radiusOf( ::soundlevel( entry, 75.0f ) );
				loops.emplace_back( std::move( loop ) );
			} else if ( kind == "playrandom" ) {
				Random random;
				if ( const auto* waves = entry.find( "rndwave" ) ) for ( const auto& w : waves->children ) if ( !w.block ) if ( const auto name = ::wave( w.value ); !name.empty() ) random.sounds.emplace_back( name );
				if ( random.sounds.empty() ) continue;
				random.volume = ::interval( entry.get( "volume" ), 0.0f ) * volume;
				random.pitch = ::interval( entry.get( "pitch" ), 0.0f ) / 100.0f;
				random.time = ::interval( entry.get( "time" ), 0.0f );
				random.place = ::placeOf( entry, offset, override, ambient );
				random.radius = ::radiusOf( ::soundlevel( entry, 0.0f ) );
				randoms.emplace_back( std::move( random ) );
			} else if ( kind == "playsoundscape" ) {
				const auto found = all.find( limen::string::lowercase( entry.get( "name" ) ) );
				if ( found == all.end() ) continue;
				const auto* over = entry.find( "positionoverride" );
				const auto* ambientOver = entry.find( "ambientpositionoverride" );
				::flatten( all, found->second, volume * ::middle( ::interval( entry.get( "volume" ), 1.0f ) ), offset + std::atoi( entry.get( "position", "0" ).c_str() ),
					override >= 0 ? override : over ? std::atoi( over->value.c_str() ) : -1,
					ambient >= 0 ? ambient : ambientOver ? std::atoi( ambientOver->value.c_str() ) : -1, depth + 1, loops, randoms );
			}
		}
	}
}

bool ext::valve::soundscape( const limen::stl::string& name, const limen::stl::string& map, limen::description::Builder& b ) {
	auto& s = ::scripts();
	std::lock_guard<std::mutex> lock( s.mutex );
	const auto& all = ::soundscapesOf( limen::string::lowercase( map ) );
	const auto found = all.find( limen::string::lowercase( name ) );
	if ( found == all.end() ) return false;
	limen::stl::vector<Loop> loops;
	limen::stl::vector<Random> randoms;
	::flatten( all, found->second, 1.0f, 0, -1, -1, 0, loops, randoms );
	b.set( "soundscape.loops", loops );
	b.set( "soundscape.randoms", randoms );
	return true;
}
float ext::valve::soundlevelDistance( float decibels ) {
	return decibels > 0.0f ? 0.9144f * std::pow( 10.0f, ( decibels - 60.0f ) / 20.0f ) : NAN;
}
void ext::valve::sounding( limen::description::Builder& b ) {
	b.behavior( "AudioEmitterBehavior" );
	b.set( "audio.referenceDistance", ext::valve::soundlevelDistance( 75.0f ) );
}
#endif
