#if UF_USE_LGS
#include "mis_internal.h"
#include "../../engine/ext/audio/song/behavior.h"
#include <uf/utils/string/ext.h>
#include <uf/engine/sound/sound.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace impl {
	void parseEnvSoundTree(
		uf::stl::reader& reader,
		const uf::stl::unordered_map<int32_t, uf::stl::string>& tagMap,
		const uf::stl::unordered_map<int32_t, uf::stl::string>& valueMap,
		uf::stl::string currentTags,
		impl::DarkContext& ctx
	) {
		const auto* dataSize = reader.read<int32_t>();
		if (!dataSize) return;

		for (int i = 0; i < *dataSize; ++i) {
			const auto* data = reader.read<sTagDBData>();
			if (!data) return;
			ctx.properties.classTag[data->objId] = currentTags;
		}

		const auto* branchSize = reader.read<int32_t>();
		if (!branchSize) return;

		for (int i = 0; i < *branchSize; ++i) {
			const auto* key = reader.read<cTagDBKey>();
			if (!key) return;

			uf::stl::string newTags = currentTags;
			if (!newTags.empty()) newTags += ", ";

			uf::stl::string tagName = tagMap.count(key->type) ? tagMap.at(key->type) : FMT_FORMAT("UnknownTag_{}", key->type);
			uf::stl::string valueNames = "";

			bool isEnum = false;
			for (int v = 0; v < 8; ++v) {
				if (key->aEnum[v] == 255) isEnum = true;
			}

			if (isEnum || valueMap.count(key->aEnum[0])) {
				for (int v = 0; v < 8; ++v) {
					if (key->aEnum[v] != 255 && key->aEnum[v] != 0) {
						if (!valueNames.empty()) valueNames += "|";
						valueNames += valueMap.count(key->aEnum[v]) ? valueMap.at(key->aEnum[v]) : TO_STRING(key->aEnum[v]);
					}
				}
				newTags += FMT_FORMAT("{} {}", tagName, valueNames);
			} else {
				newTags += FMT_FORMAT("{} [{}-{}]", tagName, key->minVal, key->maxVal);
			}

			parseEnvSoundTree(reader, tagMap, valueMap, newTags, ctx);
		}
	}

	void parseSchSamp( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());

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

				uf::stl::string sampleName(strData, strnlen(strData, strLen));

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
			uf::stl::string schemaName;

			if ( ctx.customNames.count(objId) ) {
				schemaName = ctx.customNames.at(objId);
			} else if ( ctx.archetypes.count(objId) ) {
				schemaName = ctx.archetypes.at(objId);
			} else {
				continue;
			}

			std::transform(schemaName.begin(), schemaName.end(), schemaName.begin(), ::tolower);

			auto& schema = ctx.schemas[objId];
			schema = {}; // (a mission's read after its game's: made again, not added to)
			schema.name = schemaName;

			ctx.findInheritedProperty(objId, ctx.properties.classTag, schema.classTag);
			ctx.findInheritedProperty(objId, ctx.properties.schMsg, schema.msg);
			ctx.findInheritedProperty(objId, ctx.properties.schAction, schema.action);

			for ( const auto& sample : wavs ) {
				uf::stl::string wavLower = sample.name;
				std::transform(wavLower.begin(), wavLower.end(), wavLower.begin(), ::tolower);
				if (!wavLower.ends_with(".wav")) wavLower += ".wav";

				uf::stl::string baseName = wavLower;
				size_t slashPos = baseName.find_last_of('/');
				if (slashPos != uf::stl::string::npos) {
					baseName = baseName.substr(slashPos + 1);
				}

				uf::stl::string resolvedPath = "SND://" + baseName;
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

	bool parseSong( const uf::stl::vector<uint8_t>& buffer, impl::Song& outSong ) {
		uf::stl::reader reader(buffer, 0, buffer.size());

		const auto* fileVersion = reader.read<uint32_t>();
		if ( !fileVersion ) return false;
		if ( *fileVersion != 1) {
			UF_MSG_WARNING("Song file version mismatch (expected 1, got {})", *fileVersion);
		}

		const auto* songInfo = reader.read<impl::sSongInfo>();
		if ( !songInfo ) return false;
		outSong.id = uf::stl::string(songInfo->id, strnlen(songInfo->id, kSONG_MaxStringLen));

		const auto* numGlobalEvents = reader.read<uint32_t>();
		if ( !numGlobalEvents ) return false;

		for ( uint32_t i = 0; i < *numGlobalEvents; ++i ) {
			const auto* evtInfo = reader.read<impl::sSongEventInfo>();
			if ( !evtInfo ) break;

			UF_MSG_DEBUG_IN(Asset, "Song Global Event: {}, flags: {}", evtInfo->eventString, evtInfo->flags);

			auto& evt = outSong.globalEvents.emplace_back();
			evt.eventString = uf::stl::string(evtInfo->eventString, strnlen(evtInfo->eventString, kSONG_MaxStringLen));
			evt.flags = evtInfo->flags;

			const auto* numGotos = reader.read<uint32_t>();
			if ( !numGotos ) break;

			for ( uint32_t j = 0; j < *numGotos; ++j ) {
				const auto* gotoInfo = reader.read<impl::sSongGotoInfo>();
				if ( !gotoInfo ) break;
				UF_MSG_DEBUG_IN(Asset, "  -> Goto section: {}, prob: {}", gotoInfo->sectionIndex, gotoInfo->probability);
				evt.gotos.emplace_back(SongGoto{ gotoInfo->sectionIndex, gotoInfo->probability });
			}
		}

		const auto* numSections = reader.read<uint32_t>();
		if ( !numSections ) return false;

		for ( uint32_t i = 0; i < *numSections; ++i ) {
			const auto* secInfo = reader.read<impl::sSongSectionInfo>();
			if ( !secInfo ) break;

			auto& sec = outSong.sections.emplace_back();
			sec.id = uf::stl::string(secInfo->id, strnlen(secInfo->id, kSONG_MaxStringLen));
			sec.volume = secInfo->volume;
			sec.loopCount = secInfo->loopCount;

			const auto* numSamples = reader.read<uint32_t>();
			if ( !numSamples ) break;

			for ( uint32_t j = 0; j < *numSamples; ++j ) {
				const auto* sampInfo = reader.read<impl::sSongSampleInfo>();
				if ( !sampInfo ) break;

				uf::stl::string sampleName = uf::stl::string(sampInfo->name, strnlen(sampInfo->name, kSONG_MaxStringLen));
				sec.samples.emplace_back(SongSample{ sampleName });
			}

			const auto* numSecEvents = reader.read<uint32_t>();
			if ( !numSecEvents ) break;

			for ( uint32_t j = 0; j < *numSecEvents; ++j ) {
				const auto* evtInfo = reader.read<impl::sSongEventInfo>();
				if ( !evtInfo ) break;

				auto& evt = sec.events.emplace_back();
				evt.eventString = uf::stl::string(evtInfo->eventString, strnlen(evtInfo->eventString, kSONG_MaxStringLen));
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

	void processSongs( uf::graph::ImportContext& graph, impl::DarkContext& ctx ) {
		uf::stl::vector<uf::stl::string> songFiles = uf::vfs::list("SND://song/", ".snc");
		if ( songFiles.empty() ) songFiles = uf::vfs::list("SND://", ".snc");

		auto& model = uf::graph::ownModel( graph );
		auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();

		model.root.children.emplace_back( nodeID );
		auto& builder = uf::graph::builderOf( graph, node );
		builder.name( "Song" );

		uf::stl::string missionSong = "";
		if ( ctx.inventory.count("SONGPARAMS") > 0 ) {
			const auto& item = ctx.inventory.at("SONGPARAMS");
			uf::stl::reader reader(ctx.buffer, item.start(), item.len());

			size_t readLen = std::min<size_t>(item.len(), 32);
			const char* songData = reader.read< char >(readLen);

			if ( songData ) {
				missionSong = uf::stl::string(songData, strnlen(songData, readLen));
			}
		}
		// the song player's (ext::SongBehavior's `music`): the mission's song, the places that change its theme, the songs
		builder.set( "music.song", missionSong );

		// the places: an ambient sound's of flag 16 (its AmbientHacked)
		uf::stl::vector<ext::SongBehavior::Marker> markers;
		for ( size_t other = 0; other < model.nodes.size(); ++other ) {
			auto object = ctx.nodeObjects.find( other );
			if ( object == ctx.nodeObjects.end() || !object->second.ambient || !( object->second.ambient->flags & 16 ) ) continue;
			auto& marker = markers.emplace_back();
			marker.position = uf::graph::localOf( graph, (int32_t) other ).position;
			marker.radius = object->second.ambient->radius;
			marker.theme = object->second.ambient->schema;
		}
		if ( !markers.empty() ) builder.set( "music.markers", markers );

		// the game's song as the player's
		const auto eventOf = []( const impl::SongEvent& from ) {
			ext::SongBehavior::Event event;
			event.event = from.eventString;
			event.flags = from.flags;
			for ( const auto& to : from.gotos ) event.gotos.emplace_back( ext::SongBehavior::Goto{ to.sectionIndex, to.probability } );
			return event;
		};
		uf::stl::map<uf::stl::string, ext::SongBehavior::Song> songs;
		for ( const auto& sncPath : songFiles ) {
			uf::stl::vector<uint8_t> sncBuf;
			impl::Song song;

			if ( !uf::io::readAsBuffer( sncBuf, sncPath ) || !impl::parseSong( sncBuf, song ) ) continue;

			uf::stl::string songId = sncPath;

			size_t slashPos = songId.find_last_of('/');
			if ( slashPos != uf::stl::string::npos ) songId = songId.substr(slashPos + 1);

			size_t dotPos = songId.find_last_of('.');
			if ( dotPos != uf::stl::string::npos ) songId = songId.substr(0, dotPos);

			std::transform(songId.begin(), songId.end(), songId.begin(), ::tolower);

			auto& played = songs[songId];
			for ( const auto& event : song.globalEvents ) played.events.emplace_back( eventOf( event ) );
			for ( const auto& from : song.sections ) {
				auto& section = played.sections.emplace_back();
				section.id = (int32_t) std::strtol( from.id.c_str(), nullptr, 10 ); // (the game's, as text)
				section.volume = (float) from.volume;
				section.loops = (uint32_t) std::max( 0, from.loopCount );
				for ( const auto& sample : from.samples ) section.samples.emplace_back( sample.name );
				for ( const auto& event : from.events ) section.events.emplace_back( eventOf( event ) );
			}
		}
		// what plays them
		if ( !songs.empty() ) {
			builder.set( "music.songs", songs );
			builder.behavior( "AudioEmitterBehavior" );
			builder.behavior( "SongBehavior" );
		}
	}
	// the mission's schemas -> `sound.schemas` (uf::sound `schema:`, `tags:`): volume from millibels, radius by the game's rule ((5000 + volume) / 55
	// feet), once if flagged
	void processSchema( uf::graph::ImportContext& graph, impl::DarkContext& ctx ) {
		uf::stl::vector<uf::sound::Schema> schemas;
		for ( const auto& [id, schema] : ctx.schemas ) {
			if ( schema.wavs.empty() ) continue;
			auto& made = schemas.emplace_back();
			made.name = uf::string::lowercase( schema.name );
			made.tags = uf::sound::tagsOf( schema.classTag );
			for ( const auto& wav : schema.wavs ) made.waves.emplace_back( wav.name );
			const float volume = schema.hasPlayParams ? (float) schema.playParams.volume : 0.0f;
			made.volume = std::pow( 10.0f, volume / 2000.0f );
			made.radius = std::max( 0.0f, 5000.0f + volume ) / 55.0f * impl::darkToMeters;
			made.once = schema.hasPlayParams && ( schema.playParams.flags & impl::PropertySchPlayParams::SCH_PLAY_ONCE ) != 0;
		}
		// (in the order of their names: what the game's tie-break was is not known, this one is the same each time)
		std::sort( schemas.begin(), schemas.end(), []( const uf::sound::Schema& a, const uf::sound::Schema& b ) { return a.name < b.name; } );
		if ( !schemas.empty() ) uf::graph::builderOf( graph ).set( "sound.schemas", schemas );
		UF_MSG_DEBUG_IN(Asset, "Processed schema: {}", schemas.size());
	}
}

#endif
