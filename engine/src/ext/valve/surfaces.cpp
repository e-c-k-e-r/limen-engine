// source material surfaces: a vmt's $surfaceprop or a model's own, and each surface's sounds by event
// scripts/surfaceproperties*.txt maps an event to a sound script, a surface's base fills what it lacks
// scripts/game_sounds*.txt has each script's waves, volume and pitch
#include <uf/config.h>
#if UF_USE_VALVE
#include <uf/ext/valve/common.h>
#include <uf/ext/valve/keyvalues.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/string/ext.h>
#include <uf/engine/sound/sound.h>
#include <uf/utils/singletons/pre_main.h>

#include <mutex>

namespace {
	// the game's tables, read once: its archives stay mounted while the program runs
	struct Tables {
		bool read = false;
		uf::stl::unordered_map<uf::stl::string, ext::valve::KeyValues> surfaces; // by name, lowercase
		uf::stl::unordered_map<uf::stl::string, ext::valve::KeyValues> scripts; // by name, lowercase
	};
	std::mutex tablesMutex;
	Tables tables;

	// a file of a game archive's mount as text
	bool readOf( pod::Mount& mount, const uf::stl::string& file, uf::stl::string& text ) {
		uf::stl::vector<uint8_t> bytes;
		if ( !mount.exists || !mount.read || !mount.exists( mount, file ) || !mount.read( mount, file, bytes ) ) return false;
		text.assign( bytes.begin(), bytes.end() );
		return true;
	}
	// each top block by name, the first read wins
	void readBlocks( const uf::stl::string& text, uf::stl::unordered_map<uf::stl::string, ext::valve::KeyValues>& into ) {
		ext::valve::KeyValues root;
		ext::valve::parseKeyValues( root, text );
		for ( auto& block : root.children ) {
			if ( !block.block ) continue;
			const auto name = uf::string::lowercase( block.key );
			if ( !into.count( name ) ) into[name] = std::move( block );
		}
	}
	// the files each mounted game's manifest lists under `keys`, read from that game's archives in mount order, then `fallback`
	// per game: a derived game's manifest is its own, counter-strike's lists none of half-life 2's level sounds
	void readGames( const char* manifest, const uf::stl::vector<uf::stl::string>& keys, const uf::stl::vector<uf::stl::string>& fallback, uf::stl::unordered_map<uf::stl::string, ext::valve::KeyValues>& into ) {
		uf::stl::string prefix, relative;
		uf::io::splitUri( "valve://scripts", prefix, relative );
		uf::vfs::Lock mounted; // the loader thread reads these while others mount
		for ( auto& mount : uf::vfs::mounts ) {
			uf::stl::string text;
			if ( mount.prefix != prefix || !::readOf( mount, manifest, text ) ) continue;
			ext::valve::KeyValues root;
			if ( !ext::valve::parseKeyValues( root, text ) ) continue;
			uf::stl::vector<uf::stl::string> files;
			for ( const auto& block : root.children ) for ( const auto& entry : block.children ) {
				if ( entry.block ) continue;
				for ( const auto& key : keys ) if ( uf::string::lowercase( entry.key ) == key ) {
					const auto file = uf::string::lowercase( uf::string::replace( entry.value, "\\", "/" ) );
					if ( std::find( files.begin(), files.end(), file ) == files.end() ) files.emplace_back( file );
				}
			}
			for ( const auto& file : files ) {
				// its own archive first, else any: a manifest lists files in its game's other archives
				text.clear();
				if ( !::readOf( mount, file, text ) && uf::io::exists( "valve://" + file ) ) text = uf::io::readAsString( "valve://" + file );
				if ( !text.empty() ) ::readBlocks( text, into );
			}
		}
		for ( const auto& file : fallback ) if ( uf::io::exists( "valve://" + file ) ) ::readBlocks( uf::io::readAsString( "valve://" + file ), into );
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
	pod::Vector2f rangeOf( const uf::stl::string& text, float fallback, const uf::stl::unordered_map<uf::stl::string, float>& names ) {
		float low = fallback, high = fallback;
		const auto parts = uf::string::split( text, "," );
		const auto valueOf = [&]( uf::stl::string part, float otherwise ) {
			part = uf::string::trim( part );
			if ( auto it = names.find( uf::string::uppercase( part ) ); it != names.end() ) return it->second;
			char* end = NULL;
			const float value = std::strtof( part.c_str(), &end );
			return end != part.c_str() ? value : otherwise;
		};
		if ( !text.empty() && !parts.empty() ) { low = valueOf( parts[0], fallback ); high = parts.size() > 1 ? valueOf( parts[1], low ) : low; }
		return { low, high };
	}
	// a sound script's waves as archive paths, their playback prefix characters stripped, and its volume and pitch factor
	uf::sound::SurfaceSound soundOf( const ext::valve::KeyValues& script ) {
		uf::sound::SurfaceSound sound;
		const auto addWave = [&]( const uf::stl::string& wave ) {
			size_t at = 0;
			while ( at < wave.size() && uf::stl::string( "*#@<>^)($?!~%&}" ).find( wave[at] ) != uf::stl::string::npos ) ++at;
			if ( at < wave.size() ) sound.waves.emplace_back( "valve://sound/" + uf::string::lowercase( uf::string::replace( wave.substr( at ), "\\", "/" ) ) );
		};
		for ( const auto& entry : script.children ) {
			const auto key = uf::string::lowercase( entry.key );
			if ( key == "wave" && !entry.block ) addWave( entry.value );
			else if ( key == "rndwave" && entry.block ) for ( const auto& wave : entry.children ) if ( uf::string::lowercase( wave.key ) == "wave" ) addWave( wave.value );
		}
		sound.volume = ::rangeOf( script.get( "volume" ), 1.0f, { { "VOL_NORM", 1.0f } } );
		sound.pitch = ::rangeOf( script.get( "pitch" ), 100.0f, { { "PITCH_NORM", 100.0f }, { "PITCH_LOW", 95.0f }, { "PITCH_HIGH", 120.0f } } ) / 100.0f;
		return sound;
	}
}

namespace {
	// a SoundRef `script:Name`: the sound script of that name
	bool script( const uf::stl::string& name, uf::Entity*, uf::sound::Resolved& out ) {
		std::lock_guard<std::mutex> lock( ::tablesMutex );
		auto& t = ::read();
		auto found = t.scripts.find( uf::string::lowercase( uf::string::trim( name ) ) );
		if ( found == t.scripts.end() ) return false;
		const auto sound = ::soundOf( found->second );
		out.name = name;
		out.waves = sound.waves;
		out.volume = sound.volume;
		out.pitch = sound.pitch;
		return !out.waves.empty();
	}
	static uf::StaticInitialization scriptSounds( []{ uf::sound::resolver( "script", &::script ); } );
}

void impl::describeSurfaces( uf::graph::ImportContext& import ) {
	static const char* EVENTS[] = { "stepleft", "stepright", "impactsoft", "impacthard", "scrapesmooth", "scraperough", "bulletimpact", "rolling", "break", "strain" };
	uf::sound::SurfaceSounds sounds;
	const auto& surfaceOf = uf::graph::ofHolder<uf::sound::Surfaces>( import ).byMaterial;
	// only its materials' surfaces: a base is folded into its surface, and "default" is the engine's unless a material uses it
	uf::stl::vector<uf::stl::string> surfaces;
	for ( const auto& material : import.model->materials ) {
		const auto found = surfaceOf.find( material );
		if ( found == surfaceOf.end() ) continue;
		const auto name = uf::string::lowercase( found->second );
		if ( !name.empty() && std::find( surfaces.begin(), surfaces.end(), name ) == surfaces.end() ) surfaces.emplace_back( name );
	}
	std::lock_guard<std::mutex> lock( ::tablesMutex );
	auto& t = ::read();
	for ( const auto& surface : surfaces ) {
		for ( const char* event : EVENTS ) {
			// the surface's, else its base's, else "default": a surface with no base derives from it, as in the game's lookup
			uf::stl::string script, at = surface;
			for ( int depth = 0; depth < 16 && script.empty() && !at.empty(); ++depth ) {
				auto found = t.surfaces.find( at );
				if ( found == t.surfaces.end() ) break;
				script = found->second.get( event );
				const auto base = uf::string::lowercase( found->second.get( "base" ) );
				at = !base.empty() ? base : at != "default" ? uf::stl::string( "default" ) : uf::stl::string();
			}
			if ( script.empty() ) continue;
			auto found = t.scripts.find( uf::string::lowercase( script ) );
			if ( found == t.scripts.end() ) continue;
			auto sound = ::soundOf( found->second );
			if ( !sound.waves.empty() ) sounds[surface][event] = sound;
		}
	}
	if ( !sounds.empty() ) uf::graph::builderOf( import ).set( "sound.surfaces", sounds );
}
#endif
