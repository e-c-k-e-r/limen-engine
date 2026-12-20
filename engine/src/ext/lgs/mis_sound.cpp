#if UF_USE_LGS
#include "mis_internal.h"
#include <uf/utils/string/ext.h>

#include <algorithm>
#include <cmath>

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

	void processSongs( pod::Graph& graph, impl::DarkContext& ctx ) {
		uf::stl::vector<uf::stl::string> songFiles = uf::vfs::list("SND://song/", ".snc");
		if ( songFiles.empty() ) songFiles = uf::vfs::list("SND://", ".snc");

		auto nodeID = graph.nodes.size();
		auto& node = graph.nodes.emplace_back();
		
		graph.root.children.emplace_back( nodeID );
		node.name = "Song";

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
		auto& music = uf::graph::saidOf( graph, node )["music"];
		music["song"] = missionSong;

		// (an ambient sound's of flag 16: its AmbientHacked, `dark.ambient`)
		auto& musicMarkersMeta = music["markers"];
		for ( const auto& other : graph.nodes ) {
			auto& said = uf::graph::saidOf( graph, other );
			const auto* dark = said.contains( "dark" ) ? &said["dark"] : nullptr;
			if ( !dark || !ext::json::isObject( *dark ) || !dark->contains( "ambient" ) || !ext::json::isObject( (*dark)["ambient"] ) ) continue;
			auto soundMeta = (*dark)["ambient"]; // (a copy: what it does not say is read as nothing)
			int flags = soundMeta["flags"].as<int>(0);
			if ((flags & 16) != 0) {
				auto& marker = musicMarkersMeta.emplace_back();

				marker["position"] = uf::vector::encode(other.transform.position);
				marker["radius"] = soundMeta["radius"].as<float>();
				marker["theme"] = soundMeta["schema"].as<uf::stl::string>();
			}
		}

		auto& songMeta = music["songs"];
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

			auto& sm = songMeta[songId];

			for ( const auto& evt : song.globalEvents ) {
				auto& em = sm["events"].emplace_back();
				em["event"] = evt.eventString;
				em["flags"] = evt.flags;
				for ( const auto& gt : evt.gotos ) {
					auto& gm = em["gotos"].emplace_back();
					gm["section"] = gt.sectionIndex;
					gm["probability"] = gt.probability;
				}
			}

			for ( const auto& sec : song.sections ) {
				auto& secm = sm["sections"].emplace_back();
				secm["id"] = sec.id;
				secm["volume"] = sec.volume;
				secm["loop_count"] = sec.loopCount;

				for ( const auto& samp : sec.samples ) {
					secm["samples"].emplace_back(samp.name);
				}

				for ( const auto& evt : sec.events ) {
					auto& em = secm["events"].emplace_back();
					em["event"] = evt.eventString;
					em["flags"] = evt.flags;
					for ( const auto& gt : evt.gotos ) {
						auto& gm = em["gotos"].emplace_back();
						gm["section"] = gt.sectionIndex;
						gm["probability"] = gt.probability;
					}
				}
			}
		}
		// what plays them
		if ( ext::json::isObject( songMeta ) ) {
			uf::graph::saidOf( graph, node )["behaviors"].emplace_back( "AudioEmitterBehavior" );
			uf::graph::saidOf( graph, node )["behaviors"].emplace_back( "SongBehavior" );
		}
	}
	// the mission's schemas as its graph's (pod::Graph::Made::schemas, what uf::sound's `schema:` and `tags:` find): a schema's volume (millibels) a factor,
	// heard to the game's rule for it (gone at (5000 + its volume) / 55 feet), once where it says it plays once
	void processSchema( pod::Graph& graph, impl::DarkContext& ctx ) {
		auto& schemas = graph.made.schemas;
		for ( const auto& [id, schema] : ctx.schemas ) {
			if ( schema.wavs.empty() ) continue;
			auto& made = schemas.emplace_back();
			made.name = uf::string::lowercase( schema.name );
			made.tags = uf::graph::tagsOf( schema.classTag );
			for ( const auto& wav : schema.wavs ) made.waves.emplace_back( wav.name );
			const float volume = schema.hasPlayParams ? (float) schema.playParams.volume : 0.0f;
			made.volume = std::pow( 10.0f, volume / 2000.0f );
			made.radius = std::max( 0.0f, 5000.0f + volume ) / 55.0f * impl::darkToMeters;
			made.once = schema.hasPlayParams && ( schema.playParams.flags & impl::PropertySchPlayParams::SCH_PLAY_ONCE ) != 0;
		}
		// (in the order of their names: what the game's tie-break was is not known, this one is the same each time)
		std::sort( schemas.begin(), schemas.end(), []( const pod::Graph::Made::Schema& a, const pod::Graph::Made::Schema& b ) { return a.name < b.name; } );
		UF_MSG_DEBUG_IN(Asset, "Processed schema: {}", schemas.size());
	}
}

#endif
