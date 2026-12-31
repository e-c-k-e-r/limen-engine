#if LIMEN_USE_LGS
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/asset/asset.h>
#include "mis_internal.h"
#include <limen/utils/string/base64.h>
#include <limen/utils/init/init.h>
#include <limen/utils/string/ext.h>
#include <cctype>
#include <functional>
#include <limen/utils/memory/unordered_set.h>

namespace impl {
	pod::Atlas::hash_t darkFaceHash(size_t cellIdx, size_t polyIdx) {
		return FMT_FORMAT("c_{}_p_{}", cellIdx, polyIdx);
	}

	template<typename T>
	void extractProperty( impl::DarkContext& ctx, const limen::stl::string& name, limen::stl::unordered_map<int32_t, T>& map, size_t prefixSkip = 0 ) {
		auto invName = FMT_FORMAT("P${}", name).substr(0, 11);
		if ( ctx.inventory.count(invName) == 0 ) return;

		const auto& item = ctx.inventory.at( invName );
		limen::stl::reader reader( ctx.buffer, item.start(), item.len());

		while ( !reader.eof() ) {
			const auto* entry = reader.read<PropertyEntry>();
			if ( !entry ) break;

			if ( entry->size <= 0 ) {
				reader.skip( entry->size );
				continue;
			}

			T copy{};
			size_t len = std::min<size_t>(entry->size, sizeof(T));
			const void* data = reader.read< char >(len);
			if ( data ) {
				limen::stl::memcpy(&copy, data, len);
				map[entry->objectId] = copy;
			}

			if ( entry->size > len ) {
				reader.skip( entry->size - len );
			}
		}
	}

	// (as they are: a property of its own size, AI_SigRsp's eight or sixteen steps)
	template<>
	void extractProperty( impl::DarkContext& ctx, const limen::stl::string& propName, limen::stl::unordered_map<int32_t, limen::stl::vector<uint8_t>>& map, size_t prefixSkip ) {
		auto fullName = FMT_FORMAT("P${}", propName).substr(0, 11);
		if (ctx.inventory.count(fullName) == 0) return;
		const auto& item = ctx.inventory.at(fullName);
		limen::stl::reader reader( ctx.buffer, item.start(), item.len());
		while ( !reader.eof() ) {
			const auto* entry = reader.read<PropertyEntry>();
			if ( !entry ) break;
			const auto* data = entry->size > 0 ? reader.read< uint8_t >( entry->size ) : nullptr;
			if ( data && entry->objectId != 0 ) map[entry->objectId].assign( data, data + entry->size );
		}
	}
	template<>
	void extractProperty( impl::DarkContext& ctx, const limen::stl::string& propName, limen::stl::unordered_map<int32_t, limen::stl::string>& map, size_t prefixSkip ) {
		auto fullName = FMT_FORMAT("P${}", propName).substr(0, 11);
		if (ctx.inventory.count(fullName) == 0) return;

		const auto& item = ctx.inventory.at(fullName);

		limen::stl::reader reader( ctx.buffer, item.start(), item.len());

		while ( !reader.eof() ) {
			const auto* entry = reader.read<PropertyEntry>();
			if ( !entry ) break;

			if ( entry->objectId == 0 || entry->size <= prefixSkip ) {
				reader.skip(entry->size);
				continue;
			}
			reader.skip( prefixSkip );
			size_t len = entry->size - prefixSkip;
			const char* data = reader.read< char >(len);
			if ( data ) map[entry->objectId] = limen::stl::string(data, strnlen(data, len));
		}
	}

	template<>
	void extractProperty( impl::DarkContext& ctx, const limen::stl::string& propName, limen::stl::unordered_map<int32_t, impl::DarkScripts>& map, size_t prefixSkip ) {
		auto fullName = FMT_FORMAT("P${}", propName).substr(0, 11);
		if (ctx.inventory.count(fullName) == 0) return;

		const auto& item = ctx.inventory.at(fullName);
		limen::stl::reader reader( ctx.buffer, item.start(), item.len());

		while ( !reader.eof() ) {
			const auto* entry = reader.read<PropertyEntry>();
			if ( !entry ) break;

			if ( entry->objectId == 0 || entry->size <= prefixSkip ) {
				reader.skip(entry->size);
				continue;
			}
			reader.skip( prefixSkip );
			size_t len = entry->size - prefixSkip;
			const char* data = reader.read< char >(len);

			// four 32-byte names, any empty, then a "don't inherit" word
			if ( data ) {
				constexpr size_t SLOT = 32;
				auto& scripts = map[entry->objectId];
				scripts = {};
				for ( size_t s = 0; s < 4 && ( s + 1 ) * SLOT <= len; ++s ) {
					const char* slot = data + s * SLOT;
					const auto script = limen::stl::string( slot, strnlen( slot, SLOT ) );
					if ( !script.empty() ) scripts.names.emplace_back( script );
				}
				if ( 4 * SLOT + sizeof(uint32_t) <= len ) {
					uint32_t flag = 0;
					limen::stl::memcpy( &flag, data + 4 * SLOT, sizeof(uint32_t) );
					scripts.inherit = flag == 0;
				}
			}
		}
	}

	void parseRelations( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());

		uint16_t flavorId = 1;
		while ( reader.remaining() >= 32 ) {
			const char* relNameData = reader.read< char >(32);
			if ( relNameData ) {
				limen::stl::string relName(relNameData, strnlen(relNameData, 32));
				if ( !relName.empty() ) ctx.linkFlavorNames[flavorId] = relName;
			}
			flavorId++;
		}
	}

	void parsePartitionedLinks( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());

		size_t count = item.len() / sizeof(impl::DarkPartitionedLink);
		limen::stl::vector<impl::DarkPartitionedLink> chunkLinks;

		if ( reader.read(count, chunkLinks) ) {
			for ( const auto& l : chunkLinks ) {
				ctx.links.emplace_back(DarkLinkData{l.src, l.dest, l.flavor, l.id});
			}
		}
	}

	// LD$MetaProp: the data size, 4, then each link's id and priority
	void parseMetaPropPriorities( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());
		const auto* size = reader.read<uint32_t>();
		if ( !size || *size < sizeof(int32_t) ) return;
		while ( reader.remaining() >= sizeof(uint32_t) + *size ) {
			const auto* id = reader.read<uint32_t>();
			const auto* priority = reader.read<int32_t>();
			if ( !id || !priority ) break;
			if ( *size > sizeof(int32_t) ) reader.skip( *size - sizeof(int32_t) );
			ctx.metaPropPriority[*id] = *priority;
		}
	}

	// LD$<flavor>: a word, then each link's id and its `size` bytes of data
	void parseLinkData( impl::DarkContext& ctx, const impl::DarkDBInvItem& item, size_t size, const std::function<void( uint32_t, const uint8_t* )>& each ) {
		limen::stl::reader reader( ctx.buffer, item.start(), item.len() );
		if ( !reader.read<uint32_t>() ) return;
		while ( reader.remaining() >= sizeof( uint32_t ) + size ) {
			const auto* id = reader.read<uint32_t>();
			const auto* data = reader.read<uint8_t>( size );
			if ( !id || !data ) break;
			each( *id, data );
		}
	}

	void parseTerrainPaths( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());
		if ( !reader.read<uint32_t>() ) return;
		while ( reader.remaining() >= sizeof(uint32_t) + sizeof(impl::PropertyTerrainPath) ) {
			const auto* id = reader.read<uint32_t>();
			const auto* path = reader.read<impl::PropertyTerrainPath>();
			if ( !id || !path ) break;
			ctx.terrainPaths[*id] = *path;
		}
	}

	void parseObjVec( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());

		const auto* header = reader.read<DarkDBObjVec_Header>();
		if ( !header || header->maxID <= 0 ) return;

		ctx.objects.assign( header->maxID, false );

		uint32_t bitArraySizeBytes = item.len() - sizeof(DarkDBObjVec_Header);
		const uint8_t* bitmap = reader.read<uint8_t>(bitArraySizeBytes);
		if ( !bitmap ) return;

		for ( int32_t id = header->minID; id < header->maxID; ++id ) {
			if ( id < 0 ) continue;

			int32_t startByte = header->minID >> 3;
			int32_t myByte = id >> 3;
			int32_t byteIndex = myByte - startByte;
			int32_t bitOffset = id & 0x07;

			if ( byteIndex >= 0 && byteIndex < bitArraySizeBytes ) {
				ctx.objects[id] = (bitmap[byteIndex] & (1 << bitOffset)) != 0;
			}
		}
	}

	void parseTextures( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
	//	limen::stl::reader reader(ctx.buffer, item.start(), item.len()); // should be item.length?
		limen::stl::reader reader(ctx.buffer, item.start(), item.length); // should be item.length?

		const auto* header = reader.read<DarkDBTXLIST_Header>();
		if ( !header ) return;

		limen::stl::vector<DarkDBTXLIST_fam> fams;
		if ( reader.read( header->fam_count, fams ) ) {
			ctx.families.resize( header->fam_count );
			for ( auto i = 0; i < header->fam_count; ++i ) {
				ctx.families[i] = limen::stl::string(fams[i].name, strnlen(fams[i].name, 16));
				std::transform(ctx.families[i].begin(), ctx.families[i].end(), ctx.families[i].begin(), ::tolower);
				std::replace(ctx.families[i].begin(), ctx.families[i].end(), '\\', '/');
			}
		}

		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& model = limen::graph::ownModel( import );
		ctx.textureToMaterialId.resize( header->txt_count, -1 );

		limen::stl::vector<DarkDBTXLIST_texture> texs;
		if ( reader.read( header->txt_count, texs ) ) {
			for (uint32_t i = 0; i < texs.size() /*header->txt_count*/; ++i) {
				const auto& tex = texs[i];
				limen::stl::string texName(tex.name, strnlen(tex.name, 16));
				if (texName.empty() || texName == "null") continue;

				std::transform(texName.begin(), texName.end(), texName.begin(), ::tolower);
				std::replace(texName.begin(), texName.end(), '\\', '/');

				limen::stl::string matName = texName;
				if (tex.fam > 0 && tex.fam < ctx.families.size() && !ctx.families[tex.fam].empty()) {
					matName = ctx.families[tex.fam] + "/" + texName;
				}

				auto it = std::find( model.materials.begin(), model.materials.end(), matName );
				if ( it == model.materials.end() ) {
					ctx.textureToMaterialId[i] = model.materials.size();
					model.materials.emplace_back(matName);
					resources.materials[matName].indexAlbedo = -1;
				} else {
					ctx.textureToMaterialId[i] = std::distance(model.materials.begin(), it);
				}
			}
		}
	}

	limen::stl::unordered_map<int32_t, limen::stl::string> parseNameMap( limen::stl::reader& reader, int32_t* slots, int32_t* lowest ) {
		limen::stl::unordered_map<int32_t, limen::stl::string> map;

		const auto* upperBound = reader.read<int32_t>();
		const auto* lowerBound = reader.read<int32_t>();
		const auto* size = reader.read<int32_t>();

		if (!upperBound || !lowerBound || !size) return map;
		if ( slots ) *slots = *size;
		if ( lowest ) *lowest = *lowerBound;

		for (int i = 0; i < *size; ++i) {
			const auto* flag = reader.read< char >();
			if (!flag) break;

			if (*flag == '+') {
				limen::stl::vector< char > text;
				if (!reader.read(16, text)) break;
				map[i + *lowerBound] = limen::stl::string(text.data(), strnlen(text.data(), 16));
			}
		}
		return map;
	}

	// the schemas' sound tags (Speech_DB's names, ENV_SOUND's tree): the game's file has them
	void readSoundTags( impl::DarkContext& ctx ) {
		auto& inventory = ctx.inventory;
		if ( inventory.count("Speech_DB") > 0 ) {
			const auto& item = inventory["Speech_DB"];
			limen::stl::reader speechReader(ctx.buffer, item.start(), item.len());

			int32_t slots = 0, lowest = 0;
			auto concepts = impl::parseNameMap(speechReader, &slots, &lowest);
			auto tags = impl::parseNameMap(speechReader);
			auto values = impl::parseNameMap(speechReader);

			if ( inventory.count("ENV_SOUND") > 0 ) {
				const auto& envItem = inventory["ENV_SOUND"];
				limen::stl::reader envReader(ctx.buffer, envItem.start(), envItem.len());

				const auto* numRequiredTags = envReader.read<int32_t>();
				if ( numRequiredTags ) {
					envReader.skip(*numRequiredTags);
					impl::walkTagTree( envReader, tags, values, "", [&]( int32_t id, float, const limen::stl::string& tagged ) { ctx.properties.classTag[id] = tagged; } );
				}
			}
			// the domain's concepts' priorities, its tags' flags, then its voices: a tag database for each concept slot (cSpeechVoice::Load)
			auto& speech = ctx.speech;
			speech = {}; // (a file's own, the last read: the game's)
			speech.concepts.assign( std::max( 0, slots ), "" );
			for ( const auto& [ index, name ] : concepts ) if ( 0 <= index - lowest && index - lowest < slots ) speech.concepts[index - lowest] = limen::string::lowercase( name );
			const auto* priorities = speechReader.read<int32_t>();
			for ( int32_t i = 0; priorities && i < *priorities && i < 4096; ++i ) if ( const auto* p = speechReader.read<int32_t>() ) speech.priorities.emplace_back( *p );
			const auto* flags = speechReader.read<int32_t>();
			if ( flags && *flags >= 0 && *flags < 4096 ) speechReader.skip( *flags * sizeof( int32_t ) );
			const auto* voices = speechReader.read<int32_t>();
			for ( int32_t v = 0; voices && v < *voices && v < 1024; ++v ) {
				auto& voice = speech.voices.emplace_back( speech.concepts.size() );
				for ( auto& said : voice ) impl::walkTagTree( speechReader, tags, values, "", [&]( int32_t id, float weight, const limen::stl::string& tagged ) { said.emplace_back( impl::DarkSpeech::Said{ id, weight, tagged } ); } );
			}
			LIMEN_MSG_DEBUG_IN( Asset, "Speech_DB: {} concepts, {} voices", speech.concepts.size(), speech.voices.size() );
		}
	}
	void readInventory( impl::DarkContext& ctx, const impl::DarkDBHeader& header ) {
		auto& buffer = ctx.buffer;
		auto& inventory = ctx.inventory;

		limen::stl::reader reader(buffer, header.inv_offset, buffer.size() - header.inv_offset);

		const auto* chunkCount = reader.read<uint32_t>();
		if ( chunkCount ) {
			for ( uint32_t i = 0; i < *chunkCount; ++i ) {
				const auto* item = reader.read<impl::DarkDBInvItem>();
				if ( !item ) break;
				limen::stl::string name = item->name;
				inventory[name] = *item;
			}
		}

		impl::extractProperty( ctx, "SymName", 			ctx.archetypes, 4 );
		impl::extractProperty( ctx, "ModelName", 		ctx.modelNames );
		impl::extractProperty( ctx, "Class Tag", 		ctx.properties.classTag, 4 );
		impl::extractProperty( ctx, "Material Tags", 	ctx.properties.materialTag, 4 );
		impl::extractProperty( ctx, "SchMsg", 			ctx.properties.schMsg, 4 );
		impl::extractProperty( ctx, "SchAction", 		ctx.properties.schAction, 4 );
		impl::extractProperty( ctx, "Scripts",			ctx.properties.script );

		impl::extractProperty( ctx, "RenderAlpha", 		ctx.properties.renderAlpha );
		impl::extractProperty( ctx, "SelfIllum", 		ctx.properties.selfIllum );
		impl::extractProperty( ctx, "RenderType", 		ctx.properties.renderType );
		impl::extractProperty( ctx, "AnimTex", 			ctx.properties.animTex );
		impl::extractProperty( ctx, "CfgTweqModels", 	ctx.properties.tweqModels );
		impl::extractProperty( ctx, "StTweqModels", 	ctx.properties.tweqModelsState );

		impl::extractProperty( ctx, "Position", 		ctx.properties.position );
		impl::extractProperty( ctx, "Light", 			ctx.properties.light );
		impl::extractProperty( ctx, "LightColor", 		ctx.properties.lightColor );
		impl::extractProperty( ctx, "CretPose", 		ctx.properties.cretPose );
		impl::extractProperty( ctx, "MotActorTagList", ctx.properties.motActorTags, 0 );
		impl::extractProperty( ctx, "Scale", 			ctx.properties.scale );
		impl::extractProperty( ctx, "TransDoor", 		ctx.properties.transDoor );
		impl::extractProperty( ctx, "RotDoor", 			ctx.properties.rotDoor );
		impl::extractProperty( ctx, "FrobInfo",			ctx.properties.frobInfo );
		impl::extractProperty( ctx, "Ambient", 			ctx.properties.ambient );
		impl::extractProperty( ctx, "AmbientHacked", 	ctx.properties.ambient );
		impl::extractProperty( ctx, "ObjSoundN",		ctx.properties.objSoundName, 0 );
		impl::extractProperty( ctx, "PhysType", 		ctx.properties.physType );
		impl::extractProperty( ctx, "PhysAttr", 		ctx.properties.physAttr );
		impl::extractProperty( ctx, "PhysDims", 		ctx.properties.physDims );
		impl::extractProperty( ctx, "PhysState", 		ctx.properties.physState );
		impl::extractProperty( ctx, "PhysControl", 	ctx.properties.physControl );
		impl::extractProperty( ctx, "SchPlayParams", 	ctx.properties.schPlayParams );
		impl::extractProperty( ctx, "SchLoopParams", 	ctx.properties.schLoopParams );
		impl::extractProperty( ctx, "TripFlags", 		ctx.properties.tripFlags );
		impl::extractProperty( ctx, "Locked", 			ctx.properties.locked );
		impl::extractProperty( ctx, "DelayTime", 		ctx.properties.delayTime );
		impl::extractProperty( ctx, "QBName", 			ctx.properties.qbName, 4 );
		impl::extractProperty( ctx, "QBVal", 			ctx.properties.qbVal );
		impl::extractProperty( ctx, "RoomGrav", 		ctx.properties.roomGrav );
		for ( int deck = 0; deck < 9; ++deck ) impl::extractProperty( ctx, FMT_FORMAT( "Logs{}", deck + 1 ), ctx.logs[deck], 0 );
		impl::extractProperty( ctx, "MovingTerrain", 	ctx.properties.movingTerrain );
		impl::extractProperty( ctx, "UseMsg", 			ctx.properties.useMsg, 4 );
		impl::extractProperty( ctx, "AI", 				ctx.properties.ai, 0 );
		impl::extractProperty( ctx, "AI_Device", 		ctx.properties.aiDevice );
		impl::extractProperty( ctx, "AI_Camera", 		ctx.properties.aiCamera );
		impl::extractProperty( ctx, "AI_Turret", 		ctx.properties.aiTurret );
		impl::extractProperty( ctx, "AI_VisDesc", 		ctx.properties.aiVision );
		impl::extractProperty( ctx, "AI_AwrDel2", 		ctx.properties.aiAwareDelay );
		impl::extractProperty( ctx, "AI_AlertCap", 		ctx.properties.aiAlertCap );
		impl::extractProperty( ctx, "AI_AwareCap", 		ctx.properties.aiAwareCap );
		impl::extractProperty( ctx, "AIGunDesc", 		ctx.properties.aiGun );
		impl::extractProperty( ctx, "AI_TurnRate", 		ctx.properties.aiTurnRate );
		impl::extractProperty( ctx, "AI_Hearing", 		ctx.properties.aiHearing );
		impl::extractProperty( ctx, "AI_Team", 			ctx.properties.aiTeam );
		impl::extractProperty( ctx, "AI_FreeKnow", 		ctx.properties.aiFreeKnow );
		impl::extractProperty( ctx, "HTHCombatDist", 	ctx.properties.hthCombat );
		impl::extractProperty( ctx, "AIRCRanges", 		ctx.properties.aiRanges );
		impl::extractProperty( ctx, "TimeWarp", 		ctx.properties.timeWarp );
		impl::extractProperty( ctx, "AI_Patrol", 		ctx.properties.aiPatrol );
		impl::extractProperty( ctx, "ProtocolExpl", 	ctx.properties.protocolExplode );
		impl::extractProperty( ctx, "SpchVoice", 		ctx.properties.speechVoice, 0 );
		impl::extractProperty( ctx, "VoiceIdx", 		ctx.properties.voiceIndex );
		impl::extractProperty( ctx, "AI_MoveSpeed", 	ctx.properties.aiMoveSpeed );
		impl::extractProperty( ctx, "AI_MoveZOffset", 	ctx.properties.aiMoveZOffset );
		impl::extractProperty( ctx, "AI_BcstSet", 		ctx.properties.aiBroadcast );
		impl::extractProperty( ctx, "AI_Grub_Combat", 	ctx.properties.aiGrubCombat );
		impl::extractProperty( ctx, "AI_Swarm", 		ctx.properties.aiSwarm );
		impl::extractProperty( ctx, "AI_SigRsp", 		ctx.properties.aiSignalResponse );
		impl::extractProperty( ctx, "SignalType", 		ctx.properties.signalType, 4 );
		impl::extractProperty( ctx, "BaseGunDesc", 		ctx.properties.baseGunDesc );
		impl::extractProperty( ctx, "PlayerGunDesc", 	ctx.properties.playerGun );
		impl::extractProperty( ctx, "GunKick", 			ctx.properties.gunKick );
		impl::extractProperty( ctx, "StackCount", 		ctx.properties.stackCount );
		impl::extractProperty( ctx, "CombineType", 		ctx.properties.combineType, 0 );
		impl::extractProperty( ctx, "Projectile", 		ctx.properties.spray );
		impl::extractProperty( ctx, "Melee Type", 		ctx.properties.meleeType );
		impl::extractProperty( ctx, "Z-Bias", 			ctx.properties.zBias );
		impl::extractProperty( ctx, "HasRefs", 			ctx.properties.hasRefs );
		impl::extractProperty( ctx, "AI_BlkVis", 		ctx.properties.blocksVision );
		impl::extractProperty( ctx, "InvLimbModel", 	ctx.properties.limbModel, 0 );
		impl::extractProperty( ctx, "MotPlyrLimbOff", 	ctx.properties.limbOffsets );
		impl::extractProperty( ctx, "HitPoints", 		ctx.properties.hitPoints );
		impl::extractProperty( ctx, "ShockWeapon", 		ctx.properties.weaponType );
		impl::extractProperty( ctx, "PhysInitVel", 		ctx.properties.initialVelocity );
		impl::extractProperty( ctx, "Collision Type", 	ctx.properties.collision );
		impl::extractProperty( ctx, "CfgTweqDelete", 	ctx.properties.tweqDelete );
		impl::extractProperty( ctx, "ParticleGroup", 	ctx.properties.particleGroup );
		impl::extractProperty( ctx, "PGLaunchInfo", 	ctx.properties.particleLaunch );
		impl::extractProperty( ctx, "AnimLight", 		ctx.properties.animLight );
		impl::extractProperty( ctx, "CfgTweqEmit", 		ctx.properties.tweqEmit );
		impl::extractProperty( ctx, "CfgTweqScale", 	ctx.properties.tweqScale );
		impl::extractProperty( ctx, "FrameAniConfig", 	ctx.properties.frameAnimation );

		// the creatures' saved poses
		if ( inventory.count("CRET_SYSTEM") > 0 ) {
			impl::parseCreatures( ctx, inventory["CRET_SYSTEM"] );
		}

		// parse links
		if ( inventory.count("Relations") > 0 ) {
			impl::parseRelations( ctx, inventory["Relations"] );
		}
		for ( const auto& [ name, item ] : inventory ) {
			if ( name.starts_with("L$") && !name.starts_with("LD$")) {
				impl::parsePartitionedLinks( ctx, item );
			} else if ( name == "LD$TPath" ) {
				impl::parseTerrainPaths( ctx, item );
			} else if ( name == "LD$MetaProp" ) {
				impl::parseMetaPropPriorities( ctx, item );
			} else if ( name == "LD$Projecti" ) {
				impl::parseLinkData( ctx, item, sizeof( impl::LinkProjectile ), [&]( uint32_t id, const uint8_t* data ) { limen::stl::memcpy( &ctx.projectileLinks[id], data, sizeof( impl::LinkProjectile ) ); } );
			} else if ( name == "LD$AIWatchO" ) {
				// sAIWatchPoint (aiwtctyp.h): its settings, then its steps (System Shock 2's eight, Thief 2's sixteen): its own size, its leading word
				limen::stl::reader sizing( ctx.buffer, item.start(), item.len() );
				const auto* leading = sizing.read<uint32_t>();
				const uint32_t size = leading ? *leading : 0;
				if ( size >= 116 && size < 65536 ) impl::parseLinkData( ctx, item, size, [&]( uint32_t id, const uint8_t* data ) { ctx.aiWatchLinks[id].assign( data, data + size ); } );
			} else if ( name == "LD$AIProjec" ) {
				impl::parseLinkData( ctx, item, sizeof( impl::LinkAIProjectile ), [&]( uint32_t id, const uint8_t* data ) { limen::stl::memcpy( &ctx.aiProjectileLinks[id], data, sizeof( impl::LinkAIProjectile ) ); } );
			} else if ( name == "LD$Receptro" ) {
				// sReceptron: its order, trigger (min, max, flags), its reaction's name (32), its objects (2), its parameter (sDamageParam: amount, kind,
				// coeff, use_stim); its leading word is not its size, which is 88
				impl::parseLinkData( ctx, item, 88, [&]( uint32_t id, const uint8_t* data ) {
					const limen::stl::string reaction( (const char*) data + 16, strnlen( (const char*) data + 16, 32 ) );
					if ( reaction == "damage" ) limen::stl::memcpy( &ctx.receptronDamage[id], data + 64, sizeof( float ) );
				} );
			} else if ( name == "LD$GunFlash" ) {
				impl::parseLinkData( ctx, item, sizeof( impl::LinkGunFlash ), [&]( uint32_t id, const uint8_t* data ) { limen::stl::memcpy( &ctx.gunFlashLinks[id], data, sizeof( impl::LinkGunFlash ) ); } );
			} else if ( name == "LD$arSrcDes" ) {
				// sStimSourceDesc: its propagator, then its intensity; its leading word is not its size, which is 108
				impl::parseLinkData( ctx, item, 108, [&]( uint32_t id, const uint8_t* data ) {
					limen::stl::memcpy( &ctx.stimIntensity[id], data + 4, sizeof( float ) );
					int32_t propagator = 0;
					limen::stl::memcpy( &propagator, data, sizeof( int32_t ) );
					if ( propagator == 2 ) limen::stl::memcpy( &ctx.stimRadius[id], data + 12, sizeof( float ) ); // (a radius's)
				} );
			}
		}
		// each object's donors, schemas' too
		impl::bindDonors( ctx );

		// the sound tags first: a schema's are read from them (else only a file read after this one's had them)
		impl::readSoundTags( ctx );
		// parse schsamp
		if ( inventory.count("SchSamp") > 0 ) {
			impl::parseSchSamp( ctx, inventory["SchSamp"] );
		}
		impl::parseSchemas( ctx );
	}

	void bindDonors( impl::DarkContext& ctx ) {
		ctx.donorMap.clear();
		bool found = false;
		uint16_t flavor = 0;
		for ( const auto& [ id, name ] : ctx.linkFlavorNames ) if ( name == "MetaProp" ) { flavor = id; found = true; break; }
		if ( !found ) return;
		for ( const auto& link : ctx.links ) {
			if ( link.flavor != flavor || link.sourceId == link.destId ) continue;
			auto& list = ctx.donorMap[link.sourceId];
			if ( std::any_of( list.begin(), list.end(), [&]( const impl::DarkDonor& d ) { return d.id == link.destId; } ) ) continue;
			auto it = ctx.metaPropPriority.find( link.id );
			list.emplace_back( impl::DarkDonor{ link.destId, it != ctx.metaPropPriority.end() ? it->second : 0 } );
		}
		// the archetype's priority is 0, so it sorts last
		for ( auto& [ id, list ] : ctx.donorMap ) std::stable_sort( list.begin(), list.end(), []( const impl::DarkDonor& a, const impl::DarkDonor& b ) { return a.priority > b.priority; } );
	}

	void loadGam( impl::DarkContext& ctx, const limen::stl::string& filename ) {
		limen::stl::vector<uint8_t> buffer;
		if ( !limen::io::readAsBuffer( buffer, filename ) ) {
			LIMEN_MSG_WARNING("Failed to read Gamesys data: {}. Archetypes will be missing!", filename);
			return;
		}

		limen::stl::reader reader(buffer, 0, buffer.size());
		const auto* header = reader.read<impl::DarkDBHeader>();
		if ( !header ) return;
		if ( header->dead_beef != 0xEFBEADDE ) {
			LIMEN_MSG_ERROR("Invalid DB in GAM: DEADBEEF not found.");
			return;
		}

		limen::stl::unordered_map<limen::stl::string, impl::DarkDBInvItem> inventory;
		std::swap( ctx.inventory, inventory );
		std::swap( ctx.buffer, buffer );
		impl::readInventory( ctx, *header );
		std::swap( ctx.buffer, buffer );
		std::swap( ctx.inventory, inventory );
	}
}

limen::stl::unordered_map<limen::stl::string, limen::stl::string> impl::parseStrings( const limen::stl::string& text ) {
	limen::stl::unordered_map<limen::stl::string, limen::stl::string> strings;
	size_t at = 0;
	const auto space = [&]{ while ( at < text.size() && std::isspace( (unsigned char) text[at] ) ) ++at; };
	while ( at < text.size() ) {
		space();
		if ( text.compare( at, 2, "//" ) == 0 ) { at = text.find( '\n', at ); if ( at == limen::stl::string::npos ) break; continue; }
		const size_t colon = text.find( ':', at ), line = text.find( '\n', at );
		if ( colon == limen::stl::string::npos || ( line != limen::stl::string::npos && line < colon ) ) { at = line == limen::stl::string::npos ? text.size() : line + 1; continue; }
		const auto name = limen::string::lowercase( limen::string::trim( text.substr( at, colon - at ) ) );
		at = colon + 1;
		space();
		if ( at >= text.size() || text[at] != '"' ) continue;
		const size_t end = text.find( '"', at + 1 );
		if ( end == limen::stl::string::npos ) break;
		if ( !name.empty() ) strings[name] = text.substr( at + 1, end - at - 1 );
		at = end + 1;
	}
	return strings;
}
limen::stl::string impl::useMessage( const limen::stl::unordered_map<limen::stl::string, limen::stl::string>& messages, const limen::stl::string& useMsg ) {
	const auto colon = useMsg.find( ':' );
	const auto name = limen::string::lowercase( limen::string::trim( useMsg.substr( 0, colon ) ) );
	if ( auto it = messages.find( name ); it != messages.end() ) return it->second;
	if ( colon == limen::stl::string::npos ) return "";
	const auto first = useMsg.find( '"', colon ), last = useMsg.rfind( '"' );
	return first != limen::stl::string::npos && last > first ? useMsg.substr( first + 1, last - first - 1 ) : "";
}

int32_t impl::DarkContext::archetypeOf( int32_t objId ) const {
	const auto& list = donors( objId );
	for ( auto it = list.rbegin(); it != list.rend(); ++it ) if ( it->priority == 0 ) return it->id;
	return 0;
}
limen::stl::string impl::DarkContext::archetypeName( int32_t objId ) const {
	int32_t id = archetypeOf( objId );
	for ( int depth = 0; id != 0 && depth < 64; ++depth, id = archetypeOf( id ) ) {
		auto it = archetypes.find( id );
		if ( it != archetypes.end() && !it->second.empty() ) return it->second;
	}
	return "";
}
limen::stl::vector<limen::stl::string> impl::DarkContext::scriptsOf( int32_t objId ) const {
	limen::stl::vector<limen::stl::string> scripts;
	limen::stl::unordered_set<limen::stl::string> seen;
	const auto gather = [&]( const auto& gather, int32_t id, int depth ) -> void {
		auto it = properties.script.find( id );
		if ( it != properties.script.end() ) {
			for ( const auto& name : it->second.names ) if ( seen.insert( limen::string::lowercase( name ) ).second ) scripts.emplace_back( name );
			if ( !it->second.inherit ) return;
		}
		if ( depth >= 64 ) return; // a donor loop
		for ( const auto& donor : donors( id ) ) gather( gather, donor.id, depth + 1 );
	};
	gather( gather, objId, 0 );
	return scripts;
}

namespace {
	std::mutex darkGameMutex;
	std::weak_ptr<impl::DarkGame> sharedDarkGame;
	// a mission's game and texture families, for standalone `mission.mis#texture/<name>` reads
	struct DarkMission {
		std::shared_ptr<impl::DarkGame> game;
		limen::stl::vector<limen::stl::string> families;
	};
	std::mutex missionsMutex;
	limen::stl::unordered_map<limen::stl::string, std::weak_ptr<DarkMission>> missions;
}
std::shared_ptr<impl::DarkGame> impl::darkGame() {
	std::lock_guard<std::mutex> lock( ::darkGameMutex );
	if ( auto shared = ::sharedDarkGame.lock() ) return shared;
	auto game = std::make_shared<impl::DarkGame>();
	// the game holds the mount; the returned handle is released without unmounting
	const auto keep = []( limen::vfs::Mount& into, limen::vfs::Mount mounted ) { into = mounted; mounted.temp = false; };
	keep( game->fam, limen::vfs::mount(ext::zlib::createZipMount("FAM://", "game://Data/res/FAM.CRF", 1000), true) );
	keep( game->msh, limen::vfs::mount(ext::zlib::createZipMount("OBJ://", "game://Data/res/MESH.CRF", 1000), true) );
	keep( game->bmp, limen::vfs::mount(ext::zlib::createZipMount("OBJ://", "game://Data/res/BITMAP.CRF", 1000), true) );
	keep( game->obj, limen::vfs::mount(ext::zlib::createZipMount("OBJ://", "game://Data/res/OBJ.CRF", 1000), true) );
	keep( game->mot, limen::vfs::mount(ext::zlib::createZipMount("MOT://", "game://Data/res/MOTIONS.CRF", 1000), true) ); // the poses of the creatures

	// the game's messages, what a UseMsg names
	{
		auto strings = limen::vfs::mount( ext::zlib::createZipMount( "STR://", "game://Data/res/STRINGS.CRF", 1000 ), true );
		limen::stl::vector<uint8_t> text;
		if ( limen::io::exists( "STR://usemsg.str" ) && limen::io::readAsBuffer( text, "STR://usemsg.str" ) ) game->useMessages = impl::parseStrings( limen::stl::string( text.begin(), text.end() ) );
		if ( limen::io::exists( "STR://objshort.str" ) && limen::io::readAsBuffer( text, "STR://objshort.str" ) ) game->shortNames = impl::parseStrings( limen::stl::string( text.begin(), text.end() ) );
		// each deck's e-mails' and logs' names and texts (System Shock 2's; none in Thief's)
		for ( int level = 1; level <= 9; ++level ) {
			const auto name = FMT_FORMAT( "STR://level{:02d}.str", level );
			auto& strings = game->levelStrings.emplace_back();
			if ( limen::io::exists( name ) && limen::io::readAsBuffer( text, name ) ) strings = impl::parseStrings( limen::stl::string( text.begin(), text.end() ) );
		}
	}

	auto sndMount = limen::vfs::mount(ext::zlib::createZipMount("SND://", "game://Data/res/SND.CRF", 1000)); // not temp
	auto snd2Mount = limen::vfs::mount(ext::zlib::createZipMount("SND://", "game://Data/res/SND2.CRF", 1000)); // not temp
	auto songMount = limen::vfs::mount(ext::zlib::createZipMount("SND://", "game://Data/res/SONG.CRF", 1000)); // not temp

	// the names in them: a sound or a texture by its file name, a texture also by its family
	{
		auto wavs = limen::vfs::list( "SND://", ".wav", true );
		limen::stl::vector<limen::stl::string> imgExts = { ".png", ".dds", ".tga", ".pcx", ".gif", ".bmp" };
		limen::stl::vector<limen::stl::string> texMounts = { "FAM://", "OBJ://" };

		for ( const auto& path : wavs ) {
			limen::stl::string filename = path;

			size_t slashPos = filename.find_last_of('/');
			if (slashPos != limen::stl::string::npos) filename = filename.substr(slashPos + 1);

			std::transform(filename.begin(), filename.end(), filename.begin(), ::tolower);

			limen::stl::string absolutePath = path;
			if ( !absolutePath.starts_with("SND://") && !absolutePath.starts_with("snd://") ) {
				if ( absolutePath.starts_with("/") ) absolutePath = "SND:/" + absolutePath;
				else absolutePath = "SND://" + absolutePath;
			}

			game->fileDatabase[filename] = absolutePath;
		}


		for ( const auto& mount : texMounts ) {
			for ( const auto& ext : imgExts ) {
				auto files = limen::vfs::list(mount, ext, true);
				for ( const auto& listed : files ) {
					// an archive lists its own paths: read under its scheme, FAM's first folder the family (a family's own `skyhw/skyn`, not another's `sky/skyn`)
					const limen::stl::string path = listed.find( "://" ) != limen::stl::string::npos ? listed : mount + ( listed.starts_with( "/" ) ? listed.substr( 1 ) : listed );
					limen::stl::string lowerPath = path;
					std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), ::tolower);

					limen::stl::string filename = lowerPath;
					size_t slashPos = filename.find_last_of('/');
					if (slashPos != limen::stl::string::npos) filename = filename.substr(slashPos + 1);
					limen::stl::string baseName = filename.substr(0, filename.find_last_of('.'));

					if (game->fileDatabase.count(baseName) == 0) {
						game->fileDatabase[baseName] = path;
					}
					// also by whole name, how a creature model asks: CORPSE.gif and CORPSE.pcx share a base name
					if (game->fileDatabase.count(filename) == 0) {
						game->fileDatabase[filename] = path;
					}

					if (lowerPath.starts_with("fam://")) {
						size_t famEnd = lowerPath.find('/', 6);
						if (famEnd != limen::stl::string::npos) {
							limen::stl::string family = lowerPath.substr(6, famEnd - 6);
							game->fileDatabase[family + "/" + baseName] = path;
						}
					}
				}
			}
		}
	}
	::sharedDarkGame = game;
	return game;
}
void ext::lgs::loadMis( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	impl::DarkContext ctx;
	auto& buffer = ctx.buffer;
	if ( !limen::io::readAsBuffer( buffer, filename ) ) {
		LIMEN_MSG_ERROR("Failed to read MIS data: {}", filename);
		return;
	}

	limen::stl::reader reader(buffer, 0, buffer.size());
	const auto* header = reader.read<impl::DarkDBHeader>();
	if ( !header ) {
		LIMEN_MSG_ERROR("Failed to read DB header: {}", filename);
		return;
	}
	if ( header->dead_beef != 0xEFBEADDE ) {
		LIMEN_MSG_ERROR("Invalid DB: DEADBEEF not found: {}", filename);
		return;
	}
	if ( header->inv_offset >= buffer.size() ) {
		LIMEN_MSG_ERROR("Inventory offset is past EOF: {}", filename);
		return;
	}
	limen::graph::preprocess( import, filename );

	// the game's archives and file index: mounted with the first mission, held while a mission model is; sounds stay mounted
	auto game = impl::darkGame();
	ctx.fileDatabase = game->fileDatabase;
	ctx.useMessages = game->useMessages;
	ctx.levelStrings = game->levelStrings;
	ctx.shortNames = game->shortNames;

	// load initial data
	impl::loadGam( ctx, /*metadata["game"].as<limen::stl::string>*/("game://Data/SHOCK2.GAM") ); // to-do: deduce path from metadata
	impl::readInventory( ctx, *header );
	// mission parsing
	if ( ctx.inventory.count("TXLIST") > 0 ) {
		impl::parseTextures( import, ctx, ctx.inventory["TXLIST"] );
		impl::loadMaterials( import, ctx );
	}
	if ( ctx.inventory.count("FAMILY") > 0 ) {
		impl::loadSky( import, ctx, ctx.inventory["FAMILY"] );
	}
	if ( ctx.inventory.count("WRRGB") > 0 ) {
		impl::parseWorld( import, ctx, ctx.inventory["WRRGB"] );
		impl::loadMaterials( import, ctx ); // the sky's
	}
	if ( ctx.inventory.count("ROOM_EAX") > 0 ) { // before the rooms, which each take theirs
		impl::parseRoomEAX( ctx, ctx.inventory["ROOM_EAX"] );
	}
	if ( ctx.inventory.count("ROOM_DB") > 0 ) {
		impl::parseRooms( ctx, ctx.inventory["ROOM_DB"] );
	}
	if ( ctx.inventory.count("ObjVec") > 0 ) {
		impl::parseObjVec( import, ctx, ctx.inventory["ObjVec"] );
		impl::processRooms( import, ctx );
		impl::loadObjects( import, ctx );
		impl::loadMaterials( import, ctx );
	}
	impl::processLinks( import, ctx );
	// objects as engine classes: Mover, Button...
	const auto& nodes = import.model->nodes;
	for ( size_t index = 0; index < nodes.size(); ++index ) if ( auto object = ctx.nodeObjects.find( index ); object != ctx.nodeObjects.end() ) ext::lgs::describeClass( import, nodes[index], object->second );
	impl::processSongs( import, ctx );
	impl::processSchema( import, ctx );
	if ( !ctx.animations.empty() ) limen::graph::builderOf( import ).set( "textures.animated", ctx.animations );
	// its AI's path database as the scene's navigation (`nav.mesh`, read by limen::NavBehavior)
	if ( auto paths = ctx.inventory.find( "AIPATH" ); paths != ctx.inventory.end() ) {
		limen::nav::Mesh mesh;
		if ( impl::parsePaths( ctx, paths->second, mesh ) ) {
			const auto packed = limen::nav::pack( mesh );
			limen::graph::builderOf( import ).set( "nav.mesh", limen::base64::encode( packed.data(), packed.size() ) );
		}
	}

	// held by the model: the game's archives, and the families standalone texture reads need
	{
		auto mission = std::make_shared<::DarkMission>( ::DarkMission{ game, ctx.families } );
		limen::graph::ownModel( import ).source = mission;
		std::lock_guard<std::mutex> lock( ::missionsMutex );
		::missions[filename] = mission;
	}

	// disable postprocessing flags
	if ( filename.starts_with("game://") && import.exporter.path.empty() && import.exporter.into.empty() ) import.exporter.enabled = false; // archives are written only to `exporter.path` or into a pack
	import.importer.unwrap = limen::graph::Importer::NONE; // the mission has its lightmap uvs
	limen::graph::builderOf( import ).set( "graph.baking.enabled", false ).set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::NONE ); // and its lightmaps; said, so its export reads back the same
	limen::graph::builderOf( import ).set( "lightmaps.bounced", false ); // they hold its lights' direct light and ambient, no bounce: the GI adds it

	limen::graph::postprocess(import);
}
namespace {
	// a model alone that is the player's arm (System Shock 2's hand models, wrench_h, armsw2: its joints the arm creature's five, shkcrarm.cpp), posed and
	// moved as the game's arm is by its melee's motions (shkmel_.c's skills): idle (ready), draw (begin), windup, fire (the swing), from the arm's
	// actor in the motion database; skinned. Not an arm: as it rests
	void arm( limen::graph::ImportContext& import, int32_t nodeID, const ext::lgs::Skeleton& skeleton ) {
		size_t joints = 0;
		for ( const float fraction : skeleton.fractions ) joints += fraction >= 1.0f ? 1 : 0;
		if ( joints != 5 ) return;
		static std::mutex mutex;
		static impl::MotionDatabase motions;
		static const struct { const char* name; const char* tags; } skills[] = {
			{ "idle", "PlyrMelee 0" }, { "draw", "PlyrMelee 4" }, { "windup", "PlyrMelee 1, PlyrMeleeSwing 1, Direction 1" }, { "fire", "PlyrMelee 2, PlyrMeleeSwing 1, Direction 1" },
		};
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> found;
		{
			std::lock_guard<std::mutex> lock( mutex );
			if ( !motions.loaded && !motions.failed ) motions.load();
			if ( !motions.loaded ) return;
			for ( const auto& skill : skills ) { limen::stl::string motion; if ( motions.find( impl::actorOfCreature( 1 ), skill.tags, motion, 1 ) ) found[skill.name] = motion; }
		}
		limen::stl::unordered_map<int32_t, pod::Vector4f> pose;
		if ( !found.count( "idle" ) || !impl::readPose( found["idle"], 0.0f, pose ) ) { LIMEN_MSG_DEBUG_IN( Asset, "{}: the player's arm, but its ready motion ({}) did not read", limen::graph::nameOf( import, nodeID ), found.count( "idle" ) ? found["idle"] : "none" ); return; }
		impl::buildCreature( import, nodeID, skeleton, pose );
		// (its windup played as its trigger is held, its swing as it is let go: the weapon's windsUp)
		size_t clips = 0;
		for ( const auto& [ name, motion ] : found ) if ( impl::MotionClip clip; impl::readClip( motion, clip ) && !impl::clipCreature( import, nodeID, skeleton, clip, motion, impl::Rooted::IN_PLACE, name ).empty() ) ++clips;
		limen::graph::builderOf( import ).set( "graph.renderer.skinned", true );
		LIMEN_MSG_DEBUG_IN( Asset, "{}: the player's arm, {} of its motions ({})", limen::graph::nameOf( import, nodeID ), clips, found.count( "fire" ) ? found["fire"] : "no swing" );
	}
}
void ext::lgs::readBin( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	limen::graph::preprocess( import, filename );
	auto game = impl::darkGame(); // (its archives: OBJ:// and its textures)
	impl::DarkContext ctx;
	ctx.fileDatabase = game->fileDatabase;
	auto& model = limen::graph::ownModel( import );
	const int32_t mesh = (int32_t) model.meshes.size();
	ext::lgs::Skeleton skeleton;
	if ( !ext::lgs::loadBin( import, filename, &skeleton ) ) { LIMEN_MSG_ERROR( "Failed to read the model {}", filename ); return; }
	const int32_t index = (int32_t) model.nodes.size();
	{ auto& node = model.nodes.emplace_back(); node.mesh = mesh; }
	model.root.children.emplace_back( index );
	limen::graph::builderOf( import, index ).name( limen::io::basename( filename ) );
	::arm( import, index, skeleton );
	impl::loadMaterials( import, ctx );
	model.source = std::make_shared<::DarkMission>( ::DarkMission{ game, {} } );
	import.importer.unwrap = limen::graph::Importer::NONE;
	limen::graph::builderOf( import ).set( "graph.baking.enabled", false ).set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::NONE ); // (said, so its export reads back the same)
	if ( filename.starts_with( "OBJ://" ) && import.exporter.path.empty() && import.exporter.into.empty() ) import.exporter.enabled = false; // (an archive's: written only where asked)
	limen::graph::postprocess( import );
}
namespace {
	// the game's archetypes, its gamesys read once (dark-object://)
	std::mutex gamesysMutex;
	impl::DarkContext* gamesys() {
		static std::unique_ptr<impl::DarkContext> ctx;
		static bool tried = false;
		if ( !tried ) {
			tried = true;
			if ( !limen::io::exists( "game://Data/SHOCK2.GAM" ) ) return NULL;
			ctx = std::make_unique<impl::DarkContext>();
			ctx->fileDatabase = impl::darkGame()->fileDatabase; // (its schemas' sounds by where they are in the archives, as a mission's)
			ctx->shortNames = impl::darkGame()->shortNames; // (its items' names as the game shows them: Electro Shock is the laser rapier)
			impl::loadGam( *ctx, "game://Data/SHOCK2.GAM" ); // to-do: the game's own name
		}
		return ctx.get();
	}
	int32_t archetypeOf( const limen::stl::string& path ) {
		auto name = path;
		while ( !name.empty() && name.front() == '/' ) name.erase( name.begin() );
		if ( name.ends_with( ".json" ) ) name.resize( name.size() - 5 );
		return name.empty() ? 0 : std::atoi( name.c_str() );
	}
	// the game's schemas as limen::sound's, read once with the game
	const limen::stl::vector<limen::sound::Schema>& gameSchemas( impl::DarkContext& ctx ) {
		static limen::stl::vector<limen::sound::Schema> list;
		static const impl::DarkContext* from = nullptr;
		if ( from != &ctx ) { list = impl::soundSchemas( ctx ); from = &ctx; }
		return list;
	}
	// what a description's sounds (its `schema:` and `tags:`, wherever they are in it) find in the game's schemas, carried as its own `sound.schemas`:
	// what is made from the game's data is heard outside a mission too (a Source map's), its sounds found from it (limen::inventory::sound)
	limen::stl::string withSchemas( impl::DarkContext& ctx, const limen::stl::string& text ) {
		if ( text.empty() ) return text;
		auto json = ext::json::decode( text );
		const auto& schemas = ::gameSchemas( ctx );
		limen::stl::vector<const limen::sound::Schema*> picked;
		std::function<void( const ext::json::Value& )> walk = [&]( const ext::json::Value& value ) {
			if ( value.is_string() ) {
				const auto ref = value.get<limen::stl::string>();
				const limen::sound::Schema* found = nullptr;
				if ( ref.starts_with( "tags:" ) && ref.find( '{' ) == limen::stl::string::npos ) found = limen::sound::schemaTagged( schemas, ref.substr( 5 ) ); // (not one filled in as it plays: a door's state)
				else if ( ref.starts_with( "schema:" ) ) found = limen::sound::schemaNamed( schemas, ref.substr( 7 ) );
				if ( found && std::find( picked.begin(), picked.end(), found ) == picked.end() ) picked.emplace_back( found );
			} else if ( ext::json::isArray( value ) || ext::json::isObject( value ) ) for ( const auto& member : value ) walk( member );
		};
		walk( json );
		if ( picked.empty() ) return text;
		auto& list = json["metadata"]["sound"]["schemas"];
		for ( const auto* schema : picked ) {
			ext::json::Value one;
			limen::property::save( limen::sound::Schema::properties(), schema, one, true );
			list.emplace_back( one );
		}
		return ext::json::encode( json );
	}
	// <id>.json an archetype as a projectile; corpse/<id>.json as what something leaves as it dies (a Corpse link's); item/<id>.json as an item to give;
	// gun/<id>.json as an AI's gun, held (a turret's); swing/<id>.json and shot/<id>.json an AI walker's melee weapon and projectile, held; ai/<id>.json
	// an AI as the game makes one (an egg's grub or swarm)
	limen::stl::string objectText( const limen::stl::string& path ) {
		auto name = path;
		while ( !name.empty() && name.front() == '/' ) name.erase( name.begin() );
		const bool corpse = name.starts_with( "corpse/" ), item = name.starts_with( "item/" ), gun = name.starts_with( "gun/" ), swing = name.starts_with( "swing/" ), shot = name.starts_with( "shot/" ), ai = name.starts_with( "ai/" );
		const int32_t id = ::archetypeOf( corpse ? name.substr( 7 ) : item ? name.substr( 5 ) : gun ? name.substr( 4 ) : swing ? name.substr( 6 ) : shot ? name.substr( 5 ) : ai ? name.substr( 3 ) : name );
		if ( id >= 0 ) return ""; // (archetypes only)
		std::lock_guard<std::mutex> lock( ::gamesysMutex );
		auto* ctx = ::gamesys();
		if ( !ctx ) return "";
		return ::withSchemas( *ctx, corpse ? impl::corpseDescription( *ctx, id ) : item ? impl::itemDescription( *ctx, id ) : gun ? impl::gunDescription( *ctx, id ) : swing ? impl::swingDescription( *ctx, id ) : shot ? impl::shotDescription( *ctx, id ) : ai ? impl::aiDescription( *ctx, id ) : impl::projectileDescription( *ctx, id ) );
	}
	bool objectExists( pod::Mount&, const limen::stl::string& path ) { return !::objectText( path ).empty(); }
	bool objectRead( pod::Mount&, const limen::stl::string& path, limen::stl::vector<uint8_t>& out ) {
		const auto text = ::objectText( path );
		out.assign( text.begin(), text.end() );
		return !text.empty();
	}
	size_t objectSize( pod::Mount&, const limen::stl::string& path ) { return ::objectText( path ).size(); }
	size_t objectTime( pod::Mount&, const limen::stl::string& ) { return 0; }
}
// System Shock 2's weapons, ammo and the items a use of does something (hypos, kits, batteries) in the spawn menu's Weapons (limen::inventory::offer), as
// dark-object://item/<id>.json makes them; the game's archetypes read once for it, by their names in the game's strings
namespace {
	limen::stl::vector<limen::inventory::Offer> darkOffers() {
		static limen::stl::vector<limen::inventory::Offer> listed;
		static bool read = false;
		std::lock_guard<std::mutex> lock( ::gamesysMutex );
		if ( read ) return listed;
		auto* ctx = ::gamesys();
		if ( !ctx ) return listed; // (no game: asked again next time)
		read = true;
		// each item archetype's description: the player's weapons (a trigger, and picked up as the game has it: not a turret's, a creature's or the
		// Rickenbacker's guns), what a use of does something, and stacks; of the stacks only the ammo those weapons take (a clip's or an alternate's
		// kind), not the game's other piles (nanites, chemicals, keys)
		const auto picked = [&]( int32_t id ) { impl::PropertyFrobInfo frob{}; return ctx->findInheritedProperty( id, ctx->properties.frobInfo, frob ) && ( frob.world_action & 1 ); };
		struct Read { int32_t id; limen::stl::string name; ext::json::Value json; };
		limen::stl::vector<Read> items;
		limen::stl::unordered_set<limen::stl::string> ammo;
		for ( const auto& [ id, name ] : ctx->archetypes ) {
			if ( id >= 0 ) continue;
			const auto text = impl::itemDescription( *ctx, id );
			if ( text.empty() ) continue;
			auto& read = items.emplace_back( Read{ id, name } );
			ext::json::decode( read.json, text );
			auto& weapon = read.json["metadata"]["weapon"]; // (not const: a missing key is null, not undefined)
			if ( !weapon.is_object() || !picked( id ) ) continue;
			for ( auto* trigger : { &weapon["primary"], &weapon["secondary"] } ) if ( trigger->is_object() ) {
				if ( ( *trigger )["ammo"].is_string() ) ammo.insert( ( *trigger )["ammo"].as<limen::stl::string>( "" ) );
				if ( ( *trigger )["alternates"].is_array() ) for ( const auto& other : ( *trigger )["alternates"] ) if ( other.is_string() ) ammo.insert( other.as<limen::stl::string>( "" ) );
			}
		}
		limen::stl::vector<std::pair<int, limen::inventory::Offer>> found; // (weapons, ammo, usables)
		for ( auto& read : items ) {
			auto& metadata = read.json["metadata"];
			auto& item = metadata["item"];
			const bool weapon = metadata["weapon"].is_object() && metadata["weapon"]["primary"].is_object() && picked( read.id );
			const bool armed = metadata["weapon"].is_object() && metadata["weapon"]["primary"].is_object(); // (a gun of something else's: not offered as anything)
			const bool clip = !armed && item["kind"].is_string() && ammo.count( item["kind"].as<limen::stl::string>( "" ) );
			const bool usable = !armed && item["use"].is_object();
			if ( !weapon && !clip && !usable ) continue;
			const auto shown = read.json["name"].is_string() ? read.json["name"].as<limen::stl::string>( read.name ) : read.name;
			found.push_back( { weapon ? 0 : clip ? 1 : 2, { "System Shock 2", shown, FMT_FORMAT( "dark-object://item/{}.json", read.id ) } } );
		}
		std::stable_sort( found.begin(), found.end(), []( const auto& a, const auto& b ) { return a.first != b.first ? a.first < b.first : a.second.name < b.second.name; } );
		for ( auto& [ order, offer ] : found ) listed.emplace_back( std::move( offer ) );
		return listed;
	}
	static limen::init::Registration darkOffered( []{ limen::inventory::offer( "System Shock 2", &::darkOffers ); }, []{ limen::inventory::unoffer( "System Shock 2" ); } );
}
limen::vfs::Mount ext::lgs::mountObjects() {
	pod::Mount mount;
	mount.prefix = "dark-object://";
	mount.priority = 10;
	mount.exists = ::objectExists;
	mount.read = ::objectRead;
	mount.size = ::objectSize;
	mount.mtime = ::objectTime;
	return limen::vfs::mount( mount );
}
// read as a graph by limen::graph::load and the asset system
static limen::init::Registration misGraphReader( []{ limen::graph::registerReader( { "mis" }, ext::lgs::loadMis ); }, []{ limen::graph::unregisterReader( { "mis" } ); } );
static limen::init::Registration binGraphReader( []{ limen::graph::registerReader( { "bin" }, ext::lgs::readBin ); }, []{ limen::graph::unregisterReader( { "bin" } ); } );
// one texture of a loaded mission: `mission.mis#texture/<name>`, named as its materials are
// registered after the graph reader, so a mission without a selector is still a graph
static limen::init::Registration misTextureLoader( []{
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "mis" }, []( pod::Image& image, limen::asset::Payload& payload ) {
		if ( !payload.selector.starts_with( "texture/" ) ) return false;
		std::shared_ptr<::DarkMission> mission;
		{
			std::lock_guard<std::mutex> lock( ::missionsMutex );
			if ( auto it = ::missions.find( payload.filename ); it != ::missions.end() ) mission = it->second.lock();
		}
		if ( !mission || !mission->game ) return false; // not loaded: the game's archives are not mounted
		std::lock_guard<std::mutex> lock( mission->game->mutex );
		return impl::readTexture( mission->game->fileDatabase, mission->families, mission->game->palettes, payload.selector.substr( 8 ), image );
	} );
}, []{ limen::asset::unregisterLoader( { "mis" }, TYPE_HASH( pod::Image ) ); } );
#endif
