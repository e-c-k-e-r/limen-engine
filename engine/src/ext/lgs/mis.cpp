#if UF_USE_LGS
#include <uf/engine/asset/asset.h>
#include "mis_internal.h"
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/string/ext.h>
#include <cctype>

namespace impl {
	pod::Atlas::hash_t darkFaceHash(size_t cellIdx, size_t polyIdx) {
		return FMT_FORMAT("c_{}_p_{}", cellIdx, polyIdx);
	}

	template<typename T>
	void extractProperty( impl::DarkContext& ctx, const uf::stl::string& name, uf::stl::unordered_map<int32_t, T>& map, size_t prefixSkip = 0 ) {
		auto invName = FMT_FORMAT("P${}", name).substr(0, 11);
		if ( ctx.inventory.count(invName) == 0 ) return;

		const auto& item = ctx.inventory.at( invName );
		uf::stl::reader reader( ctx.buffer, item.start(), item.len());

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
				uf::stl::memcpy(&copy, data, len);
				map[entry->objectId] = copy;
			}

			if ( entry->size > len ) {
				reader.skip( entry->size - len );
			}
		}
	}

	template<>
	void extractProperty( impl::DarkContext& ctx, const uf::stl::string& propName, uf::stl::unordered_map<int32_t, uf::stl::string>& map, size_t prefixSkip ) {
		auto fullName = FMT_FORMAT("P${}", propName).substr(0, 11);
		if (ctx.inventory.count(fullName) == 0) return;

		const auto& item = ctx.inventory.at(fullName);

		uf::stl::reader reader( ctx.buffer, item.start(), item.len());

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
			if ( data ) map[entry->objectId] = uf::stl::string(data, strnlen(data, len));
		}
	}

	template<>
	void extractProperty( impl::DarkContext& ctx, const uf::stl::string& propName, uf::stl::unordered_map<int32_t, impl::DarkScripts>& map, size_t prefixSkip ) {
		auto fullName = FMT_FORMAT("P${}", propName).substr(0, 11);
		if (ctx.inventory.count(fullName) == 0) return;

		const auto& item = ctx.inventory.at(fullName);
		uf::stl::reader reader( ctx.buffer, item.start(), item.len());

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

			// four names of 32 bytes each, any of them empty, then a word: its donors' are not taken
			if ( data ) {
				constexpr size_t SLOT = 32;
				auto& scripts = map[entry->objectId];
				scripts = {};
				for ( size_t s = 0; s < 4 && ( s + 1 ) * SLOT <= len; ++s ) {
					const char* slot = data + s * SLOT;
					const auto script = uf::stl::string( slot, strnlen( slot, SLOT ) );
					if ( !script.empty() ) scripts.names.emplace_back( script );
				}
				if ( 4 * SLOT + sizeof(uint32_t) <= len ) {
					uint32_t flag = 0;
					uf::stl::memcpy( &flag, data + 4 * SLOT, sizeof(uint32_t) );
					scripts.inherit = flag == 0;
				}
			}
		}
	}

	void parseRelations( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());

		uint16_t flavorId = 1;
		while ( reader.remaining() >= 32 ) {
			const char* relNameData = reader.read< char >(32);
			if ( relNameData ) {
				uf::stl::string relName(relNameData, strnlen(relNameData, 32));
				if ( !relName.empty() ) ctx.linkFlavorNames[flavorId] = relName;
			}
			flavorId++;
		}
	}

	void parsePartitionedLinks( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());

		size_t count = item.len() / sizeof(impl::DarkPartitionedLink);
		uf::stl::vector<impl::DarkPartitionedLink> chunkLinks;

		if ( reader.read(count, chunkLinks) ) {
			for ( const auto& l : chunkLinks ) {
				ctx.links.emplace_back(DarkLinkData{l.src, l.dest, l.flavor, l.id});
			}
		}
	}

	// LD$MetaProp: its data's size (4), then each link's id and priority
	void parseMetaPropPriorities( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());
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

	void parseTerrainPaths( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());
		if ( !reader.read<uint32_t>() ) return;
		while ( reader.remaining() >= sizeof(uint32_t) + sizeof(impl::PropertyTerrainPath) ) {
			const auto* id = reader.read<uint32_t>();
			const auto* path = reader.read<impl::PropertyTerrainPath>();
			if ( !id || !path ) break;
			ctx.terrainPaths[*id] = *path;
		}
	}

	void parseObjVec( pod::Graph& graph, impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());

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

	void parseTextures( pod::Graph& graph, impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
	//	uf::stl::reader reader(ctx.buffer, item.start(), item.len()); // should be item.length?
		uf::stl::reader reader(ctx.buffer, item.start(), item.length); // should be item.length?

		const auto* header = reader.read<DarkDBTXLIST_Header>();
		if ( !header ) return;

		uf::stl::vector<DarkDBTXLIST_fam> fams;
		if ( reader.read( header->fam_count, fams ) ) {
			ctx.families.resize( header->fam_count );
			for ( auto i = 0; i < header->fam_count; ++i ) {
				ctx.families[i] = uf::stl::string(fams[i].name, strnlen(fams[i].name, 16));
				std::transform(ctx.families[i].begin(), ctx.families[i].end(), ctx.families[i].begin(), ::tolower);
				std::replace(ctx.families[i].begin(), ctx.families[i].end(), '\\', '/');
			}
		}

		auto& storage = uf::graph::getStorage(graph);
		ctx.textureToMaterialId.resize( header->txt_count, -1 );

		uf::stl::vector<DarkDBTXLIST_texture> texs;
		if ( reader.read( header->txt_count, texs ) ) {
			for (uint32_t i = 0; i < texs.size() /*header->txt_count*/; ++i) {
				const auto& tex = texs[i];
				uf::stl::string texName(tex.name, strnlen(tex.name, 16));
				if (texName.empty() || texName == "null") continue;

				std::transform(texName.begin(), texName.end(), texName.begin(), ::tolower);
				std::replace(texName.begin(), texName.end(), '\\', '/');

				uf::stl::string matName = texName;
				if (tex.fam > 0 && tex.fam < ctx.families.size() && !ctx.families[tex.fam].empty()) {
					matName = ctx.families[tex.fam] + "/" + texName;
				}

				auto it = std::find( graph.materials.begin(), graph.materials.end(), matName );
				if ( it == graph.materials.end() ) {
					ctx.textureToMaterialId[i] = graph.materials.size();
					graph.materials.emplace_back(matName);
					storage.materials[matName].indexAlbedo = -1;
				} else {
					ctx.textureToMaterialId[i] = std::distance(graph.materials.begin(), it);
				}
			}
		}
	}

	uf::stl::unordered_map<int32_t, uf::stl::string> parseNameMap( uf::stl::reader& reader ) {
		uf::stl::unordered_map<int32_t, uf::stl::string> map;

		const auto* upperBound = reader.read<int32_t>();
		const auto* lowerBound = reader.read<int32_t>();
		const auto* size = reader.read<int32_t>();

		if (!upperBound || !lowerBound || !size) return map;

		for (int i = 0; i < *size; ++i) {
			const auto* flag = reader.read< char >();
			if (!flag) break;

			if (*flag == '+') {
				uf::stl::vector< char > text;
				if (!reader.read(16, text)) break;
				map[i + *lowerBound] = uf::stl::string(text.data(), strnlen(text.data(), 16));
			}
		}
		return map;
	}

	void readInventory( impl::DarkContext& ctx, const impl::DarkDBHeader& header ) {
		auto& buffer = ctx.buffer;
		auto& inventory = ctx.inventory;

		uf::stl::reader reader(buffer, header.inv_offset, buffer.size() - header.inv_offset);

		const auto* chunkCount = reader.read<uint32_t>();
		if ( chunkCount ) {
			for ( uint32_t i = 0; i < *chunkCount; ++i ) {
				const auto* item = reader.read<impl::DarkDBInvItem>();
				if ( !item ) break;
				uf::stl::string name = item->name;
				inventory[name] = *item;
			}
		}

		impl::extractProperty( ctx, "SymName", 			ctx.archetypes, 4 );
		impl::extractProperty( ctx, "ModelName", 		ctx.modelNames );
		impl::extractProperty( ctx, "Class Tag", 		ctx.properties.classTag, 4 );
		impl::extractProperty( ctx, "SchMsg", 			ctx.properties.schMsg, 4 );
		impl::extractProperty( ctx, "SchAction", 		ctx.properties.schAction, 4 );
		impl::extractProperty( ctx, "Scripts",			ctx.properties.script );

		impl::extractProperty( ctx, "HasRefs", 			ctx.properties.hasRefs );
		impl::extractProperty( ctx, "RenderAlpha", 		ctx.properties.renderAlpha );
		impl::extractProperty( ctx, "SelfIllum", 		ctx.properties.selfIllum );
		impl::extractProperty( ctx, "ObjShad", 			ctx.properties.objShad );
		impl::extractProperty( ctx, "RenderType", 		ctx.properties.renderType );
		impl::extractProperty( ctx, "INVISIBLE", 		ctx.properties.invisible );
		impl::extractProperty( ctx, "JointPos", 		ctx.properties.jointPos );
		impl::extractProperty( ctx, "BitmapWorld", 		ctx.properties.bitmapWorldspace );
		impl::extractProperty( ctx, "BitmapAnimation", 	ctx.properties.bitmapAnimation );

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
		impl::extractProperty( ctx, "SchPlayParams", 	ctx.properties.schPlayParams );
		impl::extractProperty( ctx, "SchLoopParams", 	ctx.properties.schLoopParams );
		impl::extractProperty( ctx, "TripFlags", 		ctx.properties.tripFlags );
		impl::extractProperty( ctx, "Locked", 			ctx.properties.locked );
		impl::extractProperty( ctx, "DelayTime", 		ctx.properties.delayTime );
		impl::extractProperty( ctx, "QBName", 			ctx.properties.qbName, 4 );
		impl::extractProperty( ctx, "QBVal", 			ctx.properties.qbVal );
		impl::extractProperty( ctx, "RoomGrav", 		ctx.properties.roomGrav );
		impl::extractProperty( ctx, "MovingTerrain", 	ctx.properties.movingTerrain );
		impl::extractProperty( ctx, "UseMsg", 			ctx.properties.useMsg, 4 );
		impl::extractProperty( ctx, "AI", 				ctx.properties.ai, 0 );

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
			}
		}
		// what each object takes from (its schemas' too)
		impl::bindDonors( ctx );

		// parse schsamp
		if ( inventory.count("SchSamp") > 0 ) {
			impl::parseSchSamp( ctx, inventory["SchSamp"] );
		}
		impl::parseSchemas( ctx );

		// parse tags
		if ( inventory.count("Speech_DB") > 0 ) {
			const auto& item = inventory["Speech_DB"];
			uf::stl::reader speechReader(ctx.buffer, item.start(), item.len());

			auto concepts = impl::parseNameMap(speechReader);
			auto tags = impl::parseNameMap(speechReader);
			auto values = impl::parseNameMap(speechReader);

			if ( inventory.count("ENV_SOUND") > 0 ) {
				const auto& envItem = inventory["ENV_SOUND"];
				uf::stl::reader envReader(ctx.buffer, envItem.start(), envItem.len());

				const auto* numRequiredTags = envReader.read<int32_t>();
				if ( numRequiredTags ) {
					envReader.skip(*numRequiredTags);
					impl::parseEnvSoundTree(envReader, tags, values, "", ctx);
				}
			}
		}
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
		// (its archetype is 0: last)
		for ( auto& [ id, list ] : ctx.donorMap ) std::stable_sort( list.begin(), list.end(), []( const impl::DarkDonor& a, const impl::DarkDonor& b ) { return a.priority > b.priority; } );
	}

	void loadGam( impl::DarkContext& ctx, const uf::stl::string& filename ) {
		uf::stl::vector<uint8_t> buffer;
		if ( !uf::io::readAsBuffer( buffer, filename ) ) {
			UF_MSG_WARNING("Failed to read Gamesys data: {}. Archetypes will be missing!", filename);
			return;
		}

		uf::stl::reader reader(buffer, 0, buffer.size());
		const auto* header = reader.read<impl::DarkDBHeader>();
		if ( !header ) return;
		if ( header->dead_beef != 0xEFBEADDE ) {
			UF_MSG_ERROR("Invalid DB in GAM: DEADBEEF not found.");
			return;
		}

		uf::stl::unordered_map<uf::stl::string, impl::DarkDBInvItem> inventory;
		std::swap( ctx.inventory, inventory );
		std::swap( ctx.buffer, buffer );
		impl::readInventory( ctx, *header );
		std::swap( ctx.buffer, buffer );
		std::swap( ctx.inventory, inventory );
	}
}

uf::stl::unordered_map<uf::stl::string, uf::stl::string> impl::parseStrings( const uf::stl::string& text ) {
	uf::stl::unordered_map<uf::stl::string, uf::stl::string> strings;
	size_t at = 0;
	const auto space = [&]{ while ( at < text.size() && std::isspace( (unsigned char) text[at] ) ) ++at; };
	while ( at < text.size() ) {
		space();
		if ( text.compare( at, 2, "//" ) == 0 ) { at = text.find( '\n', at ); if ( at == uf::stl::string::npos ) break; continue; }
		const size_t colon = text.find( ':', at ), line = text.find( '\n', at );
		if ( colon == uf::stl::string::npos || ( line != uf::stl::string::npos && line < colon ) ) { at = line == uf::stl::string::npos ? text.size() : line + 1; continue; }
		const auto name = uf::string::lowercase( uf::string::trim( text.substr( at, colon - at ) ) );
		at = colon + 1;
		space();
		if ( at >= text.size() || text[at] != '"' ) continue;
		const size_t end = text.find( '"', at + 1 );
		if ( end == uf::stl::string::npos ) break;
		if ( !name.empty() ) strings[name] = text.substr( at + 1, end - at - 1 );
		at = end + 1;
	}
	return strings;
}
uf::stl::string impl::useMessage( const uf::stl::unordered_map<uf::stl::string, uf::stl::string>& messages, const uf::stl::string& said ) {
	const auto colon = said.find( ':' );
	const auto name = uf::string::lowercase( uf::string::trim( said.substr( 0, colon ) ) );
	if ( auto it = messages.find( name ); it != messages.end() ) return it->second;
	if ( colon == uf::stl::string::npos ) return "";
	const auto first = said.find( '"', colon ), last = said.rfind( '"' );
	return first != uf::stl::string::npos && last > first ? said.substr( first + 1, last - first - 1 ) : "";
}

int32_t impl::DarkContext::archetypeOf( int32_t objId ) const {
	const auto& list = donors( objId );
	for ( auto it = list.rbegin(); it != list.rend(); ++it ) if ( it->priority == 0 ) return it->id;
	return 0;
}
uf::stl::string impl::DarkContext::archetypeName( int32_t objId ) const {
	int32_t id = archetypeOf( objId );
	for ( int depth = 0; id != 0 && depth < 64; ++depth, id = archetypeOf( id ) ) {
		auto it = archetypes.find( id );
		if ( it != archetypes.end() && !it->second.empty() ) return it->second;
	}
	return "";
}
uf::stl::vector<uf::stl::string> impl::DarkContext::scriptsOf( int32_t objId ) const {
	uf::stl::vector<uf::stl::string> scripts;
	uf::stl::unordered_set<uf::stl::string> seen;
	const auto gather = [&]( const auto& gather, int32_t id, int depth ) -> void {
		auto it = properties.script.find( id );
		if ( it != properties.script.end() ) {
			for ( const auto& name : it->second.names ) if ( seen.insert( uf::string::lowercase( name ) ).second ) scripts.emplace_back( name );
			if ( !it->second.inherit ) return;
		}
		if ( depth >= 64 ) return; // (a loop)
		for ( const auto& donor : donors( id ) ) gather( gather, donor.id, depth + 1 );
	};
	gather( gather, objId, 0 );
	return scripts;
}

namespace {
	std::mutex darkGameMutex;
	std::weak_ptr<impl::DarkGame> darkGameKept;
	// a mission's: its game, and its texture families (read alone as `mission.mis#texture/<name>`)
	struct DarkMission {
		std::shared_ptr<impl::DarkGame> game;
		uf::stl::vector<uf::stl::string> families;
	};
	std::mutex missionsMutex;
	uf::stl::unordered_map<uf::stl::string, std::weak_ptr<DarkMission>> missions;
}
std::shared_ptr<impl::DarkGame> impl::darkGame() {
	std::lock_guard<std::mutex> lock( ::darkGameMutex );
	if ( auto shared = ::darkGameKept.lock() ) return shared;
	auto game = std::make_shared<impl::DarkGame>();
	// (a mount's handle is copied into the game's; the one returned is let go without unmounting)
	const auto keep = []( uf::vfs::Mount& into, uf::vfs::Mount made ) { into = made; made.temp = false; };
	keep( game->fam, uf::vfs::mount(ext::zlib::createZipMount("FAM://", "game://Data/res/FAM.CRF", 1000), true) );
	keep( game->msh, uf::vfs::mount(ext::zlib::createZipMount("OBJ://", "game://Data/res/MESH.CRF", 1000), true) );
	keep( game->bmp, uf::vfs::mount(ext::zlib::createZipMount("OBJ://", "game://Data/res/BITMAP.CRF", 1000), true) );
	keep( game->obj, uf::vfs::mount(ext::zlib::createZipMount("OBJ://", "game://Data/res/OBJ.CRF", 1000), true) );
	keep( game->mot, uf::vfs::mount(ext::zlib::createZipMount("MOT://", "game://Data/res/MOTIONS.CRF", 1000), true) ); // the poses of the creatures

	// the game's messages, what a UseMsg names
	{
		auto strings = uf::vfs::mount( ext::zlib::createZipMount( "STR://", "game://Data/res/STRINGS.CRF", 1000 ), true );
		uf::stl::vector<uint8_t> text;
		if ( uf::io::exists( "STR://usemsg.str" ) && uf::io::readAsBuffer( text, "STR://usemsg.str" ) ) game->useMessages = impl::parseStrings( uf::stl::string( text.begin(), text.end() ) );
	}

	auto sndMount = uf::vfs::mount(ext::zlib::createZipMount("SND://", "game://Data/res/SND.CRF", 1000)); // not temp
	auto snd2Mount = uf::vfs::mount(ext::zlib::createZipMount("SND://", "game://Data/res/SND2.CRF", 1000)); // not temp
	auto songMount = uf::vfs::mount(ext::zlib::createZipMount("SND://", "game://Data/res/SONG.CRF", 1000)); // not temp

	// the names in them: a sound or a texture by its file name, a texture also by its family
	{
		auto wavs = uf::vfs::list( "SND://", ".wav", true );
		uf::stl::vector<uf::stl::string> imgExts = { ".png", ".dds", ".tga", ".pcx", ".gif", ".bmp" };
		uf::stl::vector<uf::stl::string> texMounts = { "FAM://", "OBJ://" };

		for ( const auto& path : wavs ) {
			uf::stl::string filename = path;

			size_t slashPos = filename.find_last_of('/');
			if (slashPos != uf::stl::string::npos) filename = filename.substr(slashPos + 1);

			std::transform(filename.begin(), filename.end(), filename.begin(), ::tolower);

			uf::stl::string absolutePath = path;
			if ( !absolutePath.starts_with("SND://") && !absolutePath.starts_with("snd://") ) {
				if ( absolutePath.starts_with("/") ) absolutePath = "SND:/" + absolutePath;
				else absolutePath = "SND://" + absolutePath;
			}

			game->fileDatabase[filename] = absolutePath;
		}


		for ( const auto& mount : texMounts ) {
			for ( const auto& ext : imgExts ) {
				auto files = uf::vfs::list(mount, ext, true);
				for ( const auto& path : files ) {
					uf::stl::string lowerPath = path;
					std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(), ::tolower);

					uf::stl::string filename = lowerPath;
					size_t slashPos = filename.find_last_of('/');
					if (slashPos != uf::stl::string::npos) filename = filename.substr(slashPos + 1);
					uf::stl::string baseName = filename.substr(0, filename.find_last_of('.'));

					if (game->fileDatabase.count(baseName) == 0) {
						game->fileDatabase[baseName] = path;
					}
					// also by whole name, how a creature model asks: CORPSE.gif and CORPSE.pcx share a base name
					if (game->fileDatabase.count(filename) == 0) {
						game->fileDatabase[filename] = path;
					}

					if (lowerPath.starts_with("fam://")) {
						size_t famEnd = lowerPath.find('/', 6);
						if (famEnd != uf::stl::string::npos) {
							uf::stl::string family = lowerPath.substr(6, famEnd - 6);
							game->fileDatabase[family + "/" + baseName] = path;
						}
					}
				}
			}
		}
	}
	::darkGameKept = game;
	return game;
}
void ext::lgs::loadMis( pod::Graph& graph, const uf::stl::string& filename ) {
	impl::DarkContext ctx;
	auto& buffer = ctx.buffer;
	if ( !uf::io::readAsBuffer( buffer, filename ) ) {
		UF_MSG_ERROR("Failed to read MIS data: {}", filename);
		return;
	}

	uf::stl::reader reader(buffer, 0, buffer.size());
	const auto* header = reader.read<impl::DarkDBHeader>();
	if ( !header ) {
		UF_MSG_ERROR("Failed to read DB header: {}", filename);
		return;
	}
	if ( header->dead_beef != 0xEFBEADDE ) {
		UF_MSG_ERROR("Invalid DB: DEADBEEF not found: {}", filename);
		return;
	}
	if ( header->inv_offset >= buffer.size() ) {
		UF_MSG_ERROR("Inventory offset is past EOF: {}", filename);
		return;
	}
	uf::graph::preprocess( graph, filename );
	auto& storage = uf::graph::getStorage( graph );

	// the game's archives and the names in them: mounted with the first mission, kept while a graph of one is (the sounds' stay mounted)
	auto game = impl::darkGame();
	ctx.fileDatabase = game->fileDatabase;
	ctx.useMessages = game->useMessages;

	// load initial data
	impl::loadGam( ctx, /*metadata["game"].as<uf::stl::string>*/("game://Data/SHOCK2.GAM") ); // to-do: deduce path from metadata
	impl::readInventory( ctx, *header );
	// mission parsing
	if ( ctx.inventory.count("TXLIST") > 0 ) {
		impl::parseTextures( graph, ctx, ctx.inventory["TXLIST"] );
		impl::loadMaterials( graph, ctx );
	}
	if ( ctx.inventory.count("WRRGB") > 0 ) {
		impl::parseWorld( graph, ctx, ctx.inventory["WRRGB"] );
	}
	if ( ctx.inventory.count("ROOM_DB") > 0 ) {
		impl::parseRooms( ctx, ctx.inventory["ROOM_DB"] );
	}
	if ( ctx.inventory.count("ROOM_EAX") > 0 ) {
		impl::parseRoomEAX( ctx, ctx.inventory["ROOM_EAX"] );
	}
	if ( ctx.inventory.count("ObjVec") > 0 ) {
		impl::parseObjVec( graph, ctx, ctx.inventory["ObjVec"] );
		impl::processRooms( graph, ctx );
		impl::loadObjects( graph, ctx );
		impl::loadMaterials( graph, ctx );
	}
	impl::processLinks( graph, ctx );
	// what its objects are as the engine's classes (a door's Mover, a Button), from what was read of them
	for ( auto& node : graph.nodes ) ext::lgs::describeClass( graph, node );
	impl::processSongs( graph, ctx );
	impl::processSchema( graph, ctx );
	impl::processMaterials( graph, ctx );

	// kept while a graph of the mission is: the game's archives, and the mission's families (its textures read alone again)
	{
		auto mission = std::make_shared<::DarkMission>( ::DarkMission{ game, ctx.families } );
		graph.source = mission;
		std::lock_guard<std::mutex> lock( ::missionsMutex );
		::missions[filename] = mission;
	}

	// disable postprocessing flags
	if ( filename.starts_with("game://") && graph.exporter.path.empty() ) graph.exporter.enabled = false; // disable exporting if loaded from a game's archives (unless to an `exporter.path`)
	graph.importer.unwrap = pod::Graph::Importer::NONE; // do not unwrap UVs for baking (we already have those)
	uf::graph::saidOf( graph )["baking"]["enabled"] = false; // disable lightmap baking (we already have those)
	graph.importer.parented = false; // disable parenting node transforms
	// its objects' properties and links are what they were made of: past import nothing reads them
	for ( auto& node : graph.nodes ) if ( uf::graph::saidOf( graph, node ).contains( "dark" ) ) uf::graph::saidOf( graph, node ).erase( "dark" );
	if ( uf::graph::saidOf( graph ).contains( "dark" ) && ext::json::isObject( uf::graph::saidOf( graph )["dark"] ) ) {
		auto& dark = uf::graph::saidOf( graph )["dark"];
		if ( dark.contains( "materials" ) ) dark.erase( "materials" ); // (its models' materials' see-through and glow: its materials are made of them)
		if ( dark.empty() ) uf::graph::saidOf( graph ).erase( "dark" );
	}

	uf::graph::postprocess(graph);
}
// read as a graph by uf::graph::load and the asset system
static uf::StaticInitialization misGraphReader( []{ uf::graph::registerReader( { "mis" }, ext::lgs::loadMis ); } );
// a loaded mission's texture alone (uf::asset::load<uf::Image>): `mission.mis#texture/<name>`, as its materials have it (registered after the reader: a mission is a graph when not asked as an image)
static uf::StaticInitialization misTextureLoader( []{
	uf::asset::registerLoader<uf::Image>( uf::asset::Type::IMAGE, { "mis" }, []( uf::Image& image, uf::asset::Payload& payload ) {
		if ( !payload.selector.starts_with( "texture/" ) ) return false;
		std::shared_ptr<::DarkMission> mission;
		{
			std::lock_guard<std::mutex> lock( ::missionsMutex );
			if ( auto it = ::missions.find( payload.filename ); it != ::missions.end() ) mission = it->second.lock();
		}
		if ( !mission || !mission->game ) return false; // (not loaded: its game's archives are not mounted)
		std::lock_guard<std::mutex> lock( mission->game->mutex );
		return impl::readTexture( mission->game->fileDatabase, mission->families, mission->game->palettes, payload.selector.substr( 8 ), image );
	} );
} );
#endif
