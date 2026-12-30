#if LIMEN_USE_LGS
#include "mis_internal.h"
#include <limen/engine/audio/music/behavior.h>
#include <limen/utils/string/ext.h>
#include <limen/engine/sound/sound.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace impl {
	void walkTagTree(
		limen::stl::reader& reader,
		const limen::stl::unordered_map<int32_t, limen::stl::string>& tagMap,
		const limen::stl::unordered_map<int32_t, limen::stl::string>& valueMap,
		const limen::stl::string& currentTags,
		const std::function<void( int32_t, float, const limen::stl::string& )>& each
	) {
		const auto* dataSize = reader.read<int32_t>();
		if (!dataSize) return;

		for (int i = 0; i < *dataSize; ++i) {
			const auto* data = reader.read<sTagDBData>();
			if (!data) return;
			each( data->objId, data->weight, currentTags );
		}

		const auto* branchSize = reader.read<int32_t>();
		if (!branchSize) return;

		for (int i = 0; i < *branchSize; ++i) {
			const auto* key = reader.read<cTagDBKey>();
			if (!key) return;

			limen::stl::string newTags = currentTags;
			if (!newTags.empty()) newTags += ", ";

			limen::stl::string tagName = tagMap.count(key->type) ? tagMap.at(key->type) : FMT_FORMAT("UnknownTag_{}", key->type);
			limen::stl::string valueNames = "";

			// its values: an enum's, up to eight, the slots unused 255 (0 is one: Event's Shoot); else an integer range (WeaponMode, Damage), two
			// small numbers, no byte 255
			bool unused = false;
			for (int v = 0; v < 8; ++v) {
				if (key->aEnum[v] == 255) unused = true;
			}
			const bool ranged = !unused && 0 <= key->minVal && key->minVal <= key->maxVal && key->maxVal < 65536;

			if (!ranged) {
				for (int v = 0; v < 8; ++v) {
					if (key->aEnum[v] != 255) {
						if (!valueNames.empty()) valueNames += "|";
						valueNames += valueMap.count(key->aEnum[v]) ? valueMap.at(key->aEnum[v]) : TO_STRING(key->aEnum[v]);
					}
				}
				newTags += FMT_FORMAT("{} {}", tagName, valueNames);
			} else {
				newTags += FMT_FORMAT("{} [{}-{}]", tagName, key->minVal, key->maxVal);
			}

			walkTagTree(reader, tagMap, valueMap, newTags, each);
		}
	}

	void parseSchSamp( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());

		while ( !reader.eof() ) {
			const auto* pObjId = reader.read<int32_t>();
			if ( !pObjId ) break;
			int32_t objId = *pObjId;

			const auto* pNumSamples = reader.read<int32_t>();
			if ( !pNumSamples ) break;
			int32_t numSamples = *pNumSamples;

			for ( int32_t i = 0; i < numSamples; ++i ) {
				const auto* pStrLen = reader.read<int32_t>();
				if ( !pStrLen ) break;
				int32_t strLen = *pStrLen;

				const char* strData = reader.read< char >(strLen);
				if ( !strData ) break;

				limen::stl::string sampleName(strData, strnlen(strData, strLen));

				const auto* pFreq = reader.read<uint8_t>();
				if ( !pFreq ) break;
				uint8_t freq = *pFreq;

				ctx.properties.schSamps[objId].emplace_back(PropertySchSamp{
					.name = sampleName,
					.weight = freq,
				});
			}
		}
	}

	void parseSchemas( impl::DarkContext& ctx ) {
		for ( const auto& [objId, wavs] : ctx.properties.schSamps ) {
			limen::stl::string schemaName;

			if ( ctx.customNames.count(objId) ) {
				schemaName = ctx.customNames.at(objId);
			} else if ( ctx.archetypes.count(objId) ) {
				schemaName = ctx.archetypes.at(objId);
			} else {
				continue;
			}

			std::transform(schemaName.begin(), schemaName.end(), schemaName.begin(), ::tolower);

			auto& schema = ctx.schemas[objId];
			schema = {}; // the mission's is read after the game's and replaces it
			schema.name = schemaName;

			ctx.findInheritedProperty(objId, ctx.properties.classTag, schema.classTag);
			ctx.findInheritedProperty(objId, ctx.properties.schMsg, schema.msg);
			ctx.findInheritedProperty(objId, ctx.properties.schAction, schema.action);

			for ( const auto& sample : wavs ) {
				limen::stl::string wavLower = sample.name;
				std::transform(wavLower.begin(), wavLower.end(), wavLower.begin(), ::tolower);
				if (!wavLower.ends_with(".wav")) wavLower += ".wav";

				limen::stl::string baseName = wavLower;
				size_t slashPos = baseName.find_last_of('/');
				if (slashPos != limen::stl::string::npos) {
					baseName = baseName.substr(slashPos + 1);
				}

				limen::stl::string resolvedPath = "SND://" + baseName;
				if ( ctx.fileDatabase.count(baseName) ) {
					resolvedPath = ctx.fileDatabase[baseName];
				}

				schema.wavs.emplace_back(PropertySchSamp{
					.name = resolvedPath,
					.weight = sample.weight,
				});
			}

			schema.hasPlayParams = ctx.findInheritedProperty(objId, ctx.properties.schPlayParams, schema.playParams);
			schema.hasLoopParams = ctx.findInheritedProperty(objId, ctx.properties.schLoopParams, schema.loopParams);
		}
	}

	bool parseSong( const limen::stl::vector<uint8_t>& buffer, impl::Song& outSong ) {
		limen::stl::reader reader(buffer, 0, buffer.size());

		const auto* fileVersion = reader.read<uint32_t>();
		if ( !fileVersion ) return false;
		if ( *fileVersion != 1) {
			LIMEN_MSG_WARNING("Song file version mismatch (expected 1, got {})", *fileVersion);
		}

		const auto* songInfo = reader.read<impl::sSongInfo>();
		if ( !songInfo ) return false;
		outSong.id = limen::stl::string(songInfo->id, strnlen(songInfo->id, kSONG_MaxStringLen));

		const auto* numGlobalEvents = reader.read<uint32_t>();
		if ( !numGlobalEvents ) return false;

		for ( uint32_t i = 0; i < *numGlobalEvents; ++i ) {
			const auto* evtInfo = reader.read<impl::sSongEventInfo>();
			if ( !evtInfo ) break;

			LIMEN_MSG_DEBUG_IN(Asset, "Song Global Event: {}, flags: {}", evtInfo->eventString, evtInfo->flags);

			auto& evt = outSong.globalEvents.emplace_back();
			evt.eventString = limen::stl::string(evtInfo->eventString, strnlen(evtInfo->eventString, kSONG_MaxStringLen));
			evt.flags = evtInfo->flags;

			const auto* numGotos = reader.read<uint32_t>();
			if ( !numGotos ) break;

			for ( uint32_t j = 0; j < *numGotos; ++j ) {
				const auto* gotoInfo = reader.read<impl::sSongGotoInfo>();
				if ( !gotoInfo ) break;
				LIMEN_MSG_DEBUG_IN(Asset, "  -> Goto section: {}, prob: {}", gotoInfo->sectionIndex, gotoInfo->probability);
				evt.gotos.emplace_back(SongGoto{ gotoInfo->sectionIndex, gotoInfo->probability });
			}
		}

		const auto* numSections = reader.read<uint32_t>();
		if ( !numSections ) return false;

		for ( uint32_t i = 0; i < *numSections; ++i ) {
			const auto* secInfo = reader.read<impl::sSongSectionInfo>();
			if ( !secInfo ) break;

			auto& sec = outSong.sections.emplace_back();
			sec.id = limen::stl::string(secInfo->id, strnlen(secInfo->id, kSONG_MaxStringLen));
			sec.volume = secInfo->volume;
			sec.loopCount = secInfo->loopCount;

			const auto* numSamples = reader.read<uint32_t>();
			if ( !numSamples ) break;

			for ( uint32_t j = 0; j < *numSamples; ++j ) {
				const auto* sampInfo = reader.read<impl::sSongSampleInfo>();
				if ( !sampInfo ) break;

				limen::stl::string sampleName = limen::stl::string(sampInfo->name, strnlen(sampInfo->name, kSONG_MaxStringLen));
				sec.samples.emplace_back(SongSample{ sampleName });
			}

			const auto* numSecEvents = reader.read<uint32_t>();
			if ( !numSecEvents ) break;

			for ( uint32_t j = 0; j < *numSecEvents; ++j ) {
				const auto* evtInfo = reader.read<impl::sSongEventInfo>();
				if ( !evtInfo ) break;

				auto& evt = sec.events.emplace_back();
				evt.eventString = limen::stl::string(evtInfo->eventString, strnlen(evtInfo->eventString, kSONG_MaxStringLen));
				evt.flags = evtInfo->flags;

				const auto* numGotos = reader.read<uint32_t>();
				if ( !numGotos ) break;

				for ( uint32_t k = 0; k < *numGotos; ++k ) {
					const auto* gotoInfo = reader.read<impl::sSongGotoInfo>();
					if ( !gotoInfo ) break;
					evt.gotos.emplace_back(SongGoto{ gotoInfo->sectionIndex, gotoInfo->probability });
				}
			}
		}

		return true;
	}

	void processSongs( limen::graph::ImportContext& import, impl::DarkContext& ctx ) {
		limen::stl::vector<limen::stl::string> songFiles = limen::vfs::list("SND://song/", ".snc");
		if ( songFiles.empty() ) songFiles = limen::vfs::list("SND://", ".snc");

		auto& model = limen::graph::ownModel( import );
		auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();

		model.root.children.emplace_back( nodeID );
		auto& builder = limen::graph::builderOf( import, node );
		builder.name( "Song" );

		limen::stl::string missionSong = "";
		if ( ctx.inventory.count("SONGPARAMS") > 0 ) {
			const auto& item = ctx.inventory.at("SONGPARAMS");
			limen::stl::reader reader(ctx.buffer, item.start(), item.len());

			size_t readLen = std::min<size_t>(item.len(), 32);
			const char* songData = reader.read< char >(readLen);

			if ( songData ) {
				missionSong = limen::stl::string(songData, strnlen(songData, readLen));
			}
		}
		// limen::MusicBehavior's `music`: the mission's song, its theme markers as zones, the songs
		builder.set( "music.song", missionSong );

		// theme markers: ambient sounds with AmbientHacked flag 16
		limen::stl::vector<limen::MusicBehavior::Zone> zones;
		for ( size_t other = 0; other < model.nodes.size(); ++other ) {
			auto object = ctx.nodeObjects.find( other );
			if ( object == ctx.nodeObjects.end() || !object->second.ambient || !( object->second.ambient->flags & 16 ) ) continue;
			auto& zone = zones.emplace_back();
			zone.position = limen::graph::localOf( import, (int32_t) other ).position;
			zone.radius = object->second.ambient->radius;
			zone.theme = object->second.ambient->schema;
		}
		if ( !zones.empty() ) builder.set( "music.zones", zones );

		// the game's song as the player's
		const auto eventOf = []( const impl::SongEvent& from ) {
			limen::MusicBehavior::Event event;
			event.event = from.eventString.empty() ? limen::stl::string( "begin" ) : from.eventString; // the game's "": as a section begins
			for ( const auto& to : from.gotos ) event.gotos.emplace_back( limen::MusicBehavior::Goto{ to.sectionIndex, to.probability } );
			return event;
		};
		limen::stl::map<limen::stl::string, limen::MusicBehavior::Song> songs;
		for ( const auto& sncPath : songFiles ) {
			limen::stl::vector<uint8_t> sncBuf;
			impl::Song song;

			if ( !limen::io::readAsBuffer( sncBuf, sncPath ) || !impl::parseSong( sncBuf, song ) ) continue;

			limen::stl::string songId = sncPath;

			size_t slashPos = songId.find_last_of('/');
			if ( slashPos != limen::stl::string::npos ) songId = songId.substr(slashPos + 1);

			size_t dotPos = songId.find_last_of('.');
			if ( dotPos != limen::stl::string::npos ) songId = songId.substr(0, dotPos);

			std::transform(songId.begin(), songId.end(), songId.begin(), ::tolower);

			auto& played = songs[songId];
			for ( const auto& event : song.globalEvents ) played.events.emplace_back( eventOf( event ) );
			for ( const auto& from : song.sections ) {
				auto& section = played.sections.emplace_back();
				section.plays = (uint32_t) std::max( 0, from.loopCount );
				// its first sample, as the game's player plays it: songs/<sample>.wav of the game's sounds
				if ( !from.samples.empty() ) {
					section.sound = "SND://songs/" + limen::string::lowercase( from.samples.front().name );
					if ( !section.sound.ends_with( ".wav" ) ) section.sound += ".wav";
				}
				for ( const auto& event : from.events ) section.events.emplace_back( eventOf( event ) );
			}
		}
		// what plays them
		if ( !songs.empty() ) {
			builder.set( "music.songs", songs );
			builder.behavior( "AudioEmitterBehavior" );
			builder.behavior( "MusicBehavior" );
		}
	}
	// the mission's schemas as `sound.schemas` for limen::sound's `schema:` and `tags:`
	void processSchema( limen::graph::ImportContext& import, impl::DarkContext& ctx ) {
		const auto schemas = impl::soundSchemas( ctx );
		if ( !schemas.empty() ) limen::graph::builderOf( import ).set( "sound.schemas", schemas );
		// the player's footsteps by what it walks on (a texture's Material Tags: Event Footstep, CreatureType Player, Material Metal), each of the
		// materials a schema says; "default" the footstep of none, for a floor whose texture says none
		limen::sound::SurfaceSounds surfaces;
		const auto step = []( const limen::sound::Schema& schema ) { limen::sound::SurfaceSound sound; for ( const auto& wave : schema.waves ) sound.waves.emplace_back( wave ); sound.volume = { schema.volume, schema.volume }; return sound; };
		for ( const auto& schema : schemas ) {
			const limen::stl::string* event = nullptr; const limen::stl::string* who = nullptr; const limen::stl::string* material = nullptr; bool other = false;
			for ( const auto& [ key, value ] : schema.tags ) {
				if ( key == "event" ) event = &value; else if ( key == "creaturetype" ) who = &value; else if ( key == "material" ) material = &value; else other = true; // (landing, a second material)
			}
			if ( !event || *event != "footstep" || !who || who->find( "player" ) == limen::stl::string::npos || !material || other || schema.waves.empty() ) continue;
			for ( const auto& one : limen::string::split( *material, "|" ) ) {
				const auto name = limen::string::trim( one );
				if ( name.empty() || surfaces.count( name ) ) continue;
				surfaces[name]["stepleft"] = surfaces[name]["stepright"] = step( schema );
			}
		}
		if ( const auto* plain = limen::sound::schemaTagged( schemas, "Event Footstep, CreatureType Player" ); plain && !plain->waves.empty() ) surfaces["default"]["stepleft"] = surfaces["default"]["stepright"] = step( *plain );
		else if ( surfaces.count( "metal" ) ) surfaces["default"] = surfaces["metal"]; // (the station's floors are mostly metal)
		if ( !surfaces.empty() ) limen::graph::builderOf( import ).set( "sound.surfaces", surfaces );
		LIMEN_MSG_DEBUG_IN(Asset, "Footsteps: {} surfaces", surfaces.size());
		LIMEN_MSG_DEBUG_IN(Asset, "Processed schema: {}", schemas.size());
	}
}
// the game's schemas as limen::sound's: volume from millibels, radius by the game's rule, 5000 + volume over 55 feet; once if flagged; by name
limen::stl::vector<limen::sound::Schema> impl::soundSchemas( impl::DarkContext& ctx ) {
	limen::stl::vector<limen::sound::Schema> schemas;
	for ( const auto& [id, schema] : ctx.schemas ) {
		if ( schema.wavs.empty() ) continue;
		auto& converted = schemas.emplace_back();
		converted.name = limen::string::lowercase( schema.name );
		converted.tags = limen::sound::tagsOf( schema.classTag );
		for ( const auto& wav : schema.wavs ) converted.waves.emplace_back( wav.name );
		const float volume = schema.hasPlayParams ? (float) schema.playParams.volume : 0.0f;
		converted.volume = std::pow( 10.0f, volume / 2000.0f );
		converted.radius = std::max( 0.0f, 5000.0f + volume ) / 55.0f * impl::darkToMeters;
		converted.once = schema.hasPlayParams && ( schema.playParams.flags & impl::PropertySchPlayParams::SCH_PLAY_ONCE ) != 0;
	}
	// sorted by name: the game's tie-break is unknown, this one is stable
	std::sort( schemas.begin(), schemas.end(), []( const limen::sound::Schema& a, const limen::sound::Schema& b ) { return a.name < b.name; } );
	return schemas;
}

#endif
