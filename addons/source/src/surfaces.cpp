// source material surfaces: a vmt's $surfaceprop or a model's own, and each surface's sounds by event
// scripts/surfaceproperties*.txt maps an event to a sound script, a surface's base fills what it lacks
// scripts/game_sounds*.txt has each script's waves, volume and pitch
#include <limen/config.h>
#if LIMEN_USE_VALVE
#include <limen/ext/valve/soundscapes.h>
#include <limen/ext/valve/common.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
#include <limen/engine/sound/sound.h>
#include <limen/utils/init/init.h>
#include <cmath>

#include <cstring>
#include <mutex>

namespace {
	// the game's tables, read once: its archives stay mounted while the program runs
	struct Tables {
		bool read = false;
		limen::stl::unordered_map<limen::stl::string, ext::valve::KeyValues> surfaces; // by name, lowercase
		limen::stl::unordered_map<limen::stl::string, ext::valve::KeyValues> scripts; // by name, lowercase
	};
	std::mutex tablesMutex;
	Tables tables;

	// a file of a game archive's mount as text
	bool readOf( pod::Mount& mount, const limen::stl::string& file, limen::stl::string& text ) {
		limen::stl::vector<uint8_t> bytes;
		if ( !mount.exists || !mount.read || !mount.exists( mount, file ) || !mount.read( mount, file, bytes ) ) return false;
		text.assign( bytes.begin(), bytes.end() );
		return true;
	}
	// each top block by name, the first read wins
	void readBlocks( const limen::stl::string& text, limen::stl::unordered_map<limen::stl::string, ext::valve::KeyValues>& into ) {
		ext::valve::KeyValues root;
		ext::valve::parseKeyValues( root, text );
		for ( auto& block : root.children ) {
			if ( !block.block ) continue;
			const auto name = limen::string::lowercase( block.key );
			if ( !into.count( name ) ) into[name] = std::move( block );
		}
	}
	// the files each mounted game's manifest lists under `keys`, read from that game's archives in mount order, then `fallback`
	// per game: a derived game's manifest is its own, counter-strike's lists none of half-life 2's level sounds
	void readGames( const char* manifest, const limen::stl::vector<limen::stl::string>& keys, const limen::stl::vector<limen::stl::string>& fallback, limen::stl::unordered_map<limen::stl::string, ext::valve::KeyValues>& into ) {
		limen::stl::string prefix, relative;
		limen::io::splitUri( "valve://scripts", prefix, relative );
		limen::vfs::Lock mounted; // the loader thread reads these while others mount
		for ( auto& mount : limen::vfs::mounts ) {
			limen::stl::string text;
			if ( mount.prefix != prefix || !::readOf( mount, manifest, text ) ) continue;
			ext::valve::KeyValues root;
			if ( !ext::valve::parseKeyValues( root, text ) ) continue;
			limen::stl::vector<limen::stl::string> files;
			for ( const auto& block : root.children ) for ( const auto& entry : block.children ) {
				if ( entry.block ) continue;
				for ( const auto& key : keys ) if ( limen::string::lowercase( entry.key ) == key ) {
					const auto file = limen::string::lowercase( limen::string::replace( entry.value, "\\", "/" ) );
					if ( std::find( files.begin(), files.end(), file ) == files.end() ) files.emplace_back( file );
				}
			}
			for ( const auto& file : files ) {
				// its own archive first, else any: a manifest lists files in its game's other archives
				text.clear();
				if ( !::readOf( mount, file, text ) && limen::io::exists( "valve://" + file ) ) text = limen::io::readAsString( "valve://" + file );
				if ( !text.empty() ) ::readBlocks( text, into );
			}
		}
		for ( const auto& file : fallback ) if ( limen::io::exists( "valve://" + file ) ) ::readBlocks( limen::io::readAsString( "valve://" + file ), into );
	}
	Tables& read() {
		if ( tables.read ) return tables;
		tables.read = true;
		::readGames( "scripts/surfaceproperties_manifest.txt", { "file" }, { "scripts/surfaceproperties.txt", "scripts/surfaceproperties_hl2.txt" }, tables.surfaces );
		::readGames( "scripts/game_sounds_manifest.txt", { "precache_file", "preload_file" }, {
			"scripts/game_sounds_physics.txt", "scripts/game_sounds_player.txt", "scripts/game_sounds_world.txt",
			"scripts/sounds/hl2_game_sounds_player.txt", "scripts/sounds/hl2_game_sounds_physics.txt", "scripts/sounds/hl2_game_sounds_world.txt",
		}, tables.scripts );
		return tables;
	}

	// a sound script value: a number, a range "0.3, 0.5", or a name like VOL_NORM
	pod::Vector2f rangeOf( const limen::stl::string& text, float fallback, const limen::stl::unordered_map<limen::stl::string, float>& names ) {
		float low = fallback, high = fallback;
		const auto parts = limen::string::split( text, "," );
		const auto valueOf = [&]( limen::stl::string part, float otherwise ) {
			part = limen::string::trim( part );
			if ( auto it = names.find( limen::string::uppercase( part ) ); it != names.end() ) return it->second;
			char* end = NULL;
			const float value = std::strtof( part.c_str(), &end );
			return end != part.c_str() ? value : otherwise;
		};
		if ( !text.empty() && !parts.empty() ) { low = valueOf( parts[0], fallback ); high = parts.size() > 1 ? valueOf( parts[1], low ) : low; }
		return { low, high };
	}
	// a sound script's soundlevel in decibels: SNDLVL_NORM (75), SNDLVL_GUNFIRE (140), SNDLVL_<n>dB, or a number, else its older attenuation (ATTN_NORM,
	// 50 dB + 20 over it: soundflags.h's ATTN_TO_SNDLVL); 0 heard everywhere alike (SNDLVL_NONE, ATTN_NONE), NAN unset
	float levelOf( const ext::valve::KeyValues& script ) {
		const auto number = []( const limen::stl::string& text, const limen::stl::unordered_map<limen::stl::string, float>& named, const char* prefix ) -> float {
			const auto name = limen::string::uppercase( limen::string::trim( text ) );
			if ( name.empty() ) return NAN;
			if ( const auto it = named.find( name ); it != named.end() ) return it->second;
			const auto digits = name.starts_with( prefix ) ? name.substr( strlen( prefix ) ) : name;
			char* end = NULL;
			const float value = std::strtof( digits.c_str(), &end );
			return end != digits.c_str() ? value : NAN;
		};
		static const limen::stl::unordered_map<limen::stl::string, float> LEVELS = { { "SNDLVL_NONE", 0 }, { "SNDLVL_IDLE", 60 }, { "SNDLVL_STATIC", 66 },
			{ "SNDLVL_NORM", 75 }, { "SNDLVL_TALKING", 80 }, { "SNDLVL_GUNFIRE", 140 } };
		static const limen::stl::unordered_map<limen::stl::string, float> ATTENUATIONS = { { "ATTN_NONE", 0 }, { "ATTN_NORM", 0.8f }, { "ATTN_IDLE", 2.0f },
			{ "ATTN_STATIC", 1.25f }, { "ATTN_RICOCHET", 1.5f }, { "ATTN_GUNFIRE", 0.27f } };
		const float level = number( script.get( "soundlevel" ), LEVELS, "SNDLVL_" );
		if ( !std::isnan( level ) ) return std::max( 0.0f, level );
		const float attenuation = number( script.get( "attenuation" ), ATTENUATIONS, "ATTN_" );
		if ( std::isnan( attenuation ) ) return NAN;
		return attenuation > 0.0f ? 50.0f + 20.0f / attenuation : 0.0f;
	}
	// a sound script's waves as archive paths, their playback prefix characters stripped, and its volume and pitch factor
	limen::sound::SurfaceSound soundOf( const ext::valve::KeyValues& script ) {
		limen::sound::SurfaceSound sound;
		const auto addWave = [&]( const limen::stl::string& wave ) {
			size_t at = 0;
			while ( at < wave.size() && limen::stl::string( "*#@<>^)($?!~%&}" ).find( wave[at] ) != limen::stl::string::npos ) ++at;
			if ( at < wave.size() ) sound.waves.emplace_back( "valve://sound/" + limen::string::lowercase( limen::string::replace( wave.substr( at ), "\\", "/" ) ) );
		};
		for ( const auto& entry : script.children ) {
			const auto key = limen::string::lowercase( entry.key );
			if ( key == "wave" && !entry.block ) addWave( entry.value );
			else if ( key == "rndwave" && entry.block ) for ( const auto& wave : entry.children ) if ( limen::string::lowercase( wave.key ) == "wave" ) addWave( wave.value );
		}
		sound.volume = ::rangeOf( script.get( "volume" ), 1.0f, { { "VOL_NORM", 1.0f } } );
		sound.pitch = ::rangeOf( script.get( "pitch" ), 100.0f, { { "PITCH_NORM", 100.0f }, { "PITCH_LOW", 95.0f }, { "PITCH_HIGH", 120.0f } } ) / 100.0f;
		return sound;
	}
}

namespace {
	// a SoundRef `script:Name`: the sound script of that name
	bool script( const limen::stl::string& name, limen::Entity*, limen::sound::Resolved& out ) {
		std::lock_guard<std::mutex> lock( ::tablesMutex );
		auto& t = ::read();
		auto found = t.scripts.find( limen::string::lowercase( limen::string::trim( name ) ) );
		if ( found == t.scripts.end() ) return false;
		const auto sound = ::soundOf( found->second );
		out.name = name;
		out.waves = sound.waves;
		out.volume = sound.volume;
		out.pitch = sound.pitch;
		// its channel: a weapon's, an item's, a voice's, a body's cut the entity's last on it; auto and static play over others (snd_dma.cpp)
		const auto channel = limen::string::lowercase( limen::string::trim( found->second.get( "channel" ) ) );
		if ( channel == "chan_weapon" || channel == "chan_item" || channel == "chan_voice" || channel == "chan_body" || channel == "chan_stream" ) out.channel = channel.substr( 5 );
		if ( channel == "chan_voice" || channel == "chan_voice2" ) out.mix = "voice"; // (a character's: heard at the voices' volume)
		// its soundlevel as where it is heard whole (sound_shared.cpp); none: everywhere alike, not panned (snd_dma.cpp: "don't pan sounds with no
		// attenuation"); unset: the entity's (Source's SNDLVL_NORM)
		const float level = ::levelOf( found->second );
		if ( level > 0.0f ) out.reference = ext::valve::soundlevelDistance( level );
		else if ( level == 0.0f ) out.everywhere = true;
		return !out.waves.empty();
	}
	static limen::init::Registration scriptSounds( []{ limen::sound::resolver( "script", &::script ); }, []{ limen::sound::resolver( "script", nullptr ); } );
}

void impl::describeSurfaces( limen::graph::ImportContext& import ) {
	static const char* EVENTS[] = { "stepleft", "stepright", "impactsoft", "impacthard", "scrapesmooth", "scraperough", "bulletimpact", "rolling", "break", "strain" };
	limen::sound::SurfaceSounds sounds;
	const auto& surfaceOf = limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial;
	// only its materials' surfaces: a base is folded into its surface, and "default" is the engine's unless a material uses it
	limen::stl::vector<limen::stl::string> surfaces;
	for ( const auto& material : import.model->materials ) {
		const auto found = surfaceOf.find( material );
		if ( found == surfaceOf.end() ) continue;
		const auto name = limen::string::lowercase( found->second );
		if ( !name.empty() && std::find( surfaces.begin(), surfaces.end(), name ) == surfaces.end() ) surfaces.emplace_back( name );
	}
	std::lock_guard<std::mutex> lock( ::tablesMutex );
	auto& t = ::read();
	for ( const auto& surface : surfaces ) {
		for ( const char* event : EVENTS ) {
			// the surface's, else its base's, else "default": a surface with no base derives from it, as in the game's lookup
			limen::stl::string script, at = surface;
			for ( int depth = 0; depth < 16 && script.empty() && !at.empty(); ++depth ) {
				auto found = t.surfaces.find( at );
				if ( found == t.surfaces.end() ) break;
				script = found->second.get( event );
				const auto base = limen::string::lowercase( found->second.get( "base" ) );
				at = !base.empty() ? base : at != "default" ? limen::stl::string( "default" ) : limen::stl::string();
			}
			if ( script.empty() ) continue;
			auto found = t.scripts.find( limen::string::lowercase( script ) );
			if ( found == t.scripts.end() ) continue;
			auto sound = ::soundOf( found->second );
			if ( !sound.waves.empty() ) sounds[surface][event] = sound;
		}
	}
	if ( !sounds.empty() ) limen::graph::builderOf( import ).set( "sound.surfaces", sounds );
}
#endif
