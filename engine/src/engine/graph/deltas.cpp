// what a graph's description says of its parts over what its importer made of them: deltas by ID (a node's own, another part's place in its graph's
// list), and what said it before by a name (tags) read as them
#include <uf/engine/graph/graph.h>
#include <uf/engine/io/io.h>
#include <uf/engine/description/description.h>
#include <uf/utils/string/ext.h>
#include <uf/ext/valve/classes.h>
#include <uf/ext/lgs/mis.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// a member, none when it is not there (a const index of a key that is not there asserts)
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	const char* const BLOCKS[] = { "nodes", "materials", "meshes", "images" };
	uf::stl::string idOf( size_t index ) { return FMT_FORMAT( "{}", index ); }
	// whether a node's mesh is drawn with a material (its graph's storage's)
	bool drawnWith( const pod::Graph& graph, const pod::Node& node, const char* material ) {
		if ( !graph.home || node.mesh < 0 || node.mesh >= (int32_t) graph.primitives.size() ) return false;
		const auto& storage = *graph.home;
		const auto found = storage.primitives.map.find( graph.primitives[node.mesh] );
		if ( found == storage.primitives.map.end() ) return false;
		for ( const auto& primitive : found->second ) {
			const auto id = primitive.instance.materialID;
			if ( 0 <= id && id < (int32_t) storage.materials.keys.size() && uf::string::lowercase( storage.materials.keys[id] ) == material ) return true;
		}
		return false;
	}
	// a name in a list, once
	void once( ext::json::Value& list, const char* name ) {
		for ( size_t i = 0; i < list.size(); ++i ) if ( list[i].is<uf::stl::string>() && list[i].as<uf::stl::string>() == name ) return;
		list.emplace_back( name );
	}
	// what the load read of a node's keys (`valve`, `dark`) before its importer said them as the engine's: its name (Source's targetname), its links (Source's
	// outputs, Dark's links), its ID (Dark's object's, Source's hammerid), what links to it (Dark's), a song's player (its music, ext::SongBehavior), its
	// ambient cube
	void olderKeys( pod::Node& node ) {
		auto& metadata = node.metadata;
		const auto valve = ::at( metadata, "valve" ), dark = ::at( metadata, "dark" ); // (copies: its metadata is added to)
		const auto& targetname = ::at( valve, "targetname" );
		if ( ( targetname.is_string() || targetname.is_number() ) && !::at( ::at( metadata, "io" ), "name" ).is_string() ) metadata["io"]["name"] = targetname.is_number() ? FMT_FORMAT( "{}", targetname.get<double>() ) : targetname.get<uf::stl::string>();
		if ( ::at( valve, "connections" ).is_array() ) {
			auto links = uf::io::linksOf( ::at( ::at( metadata, "io" ), "links" ) );
			for ( auto& link : uf::io::linksOf( ::at( valve, "connections" ) ) ) if ( std::find( links.begin(), links.end(), link ) == links.end() ) links.emplace_back( std::move( link ) );
			metadata["io"]["links"] = uf::io::jsonOf( links );
		}
		if ( !ext::json::isNull( ::at( valve, "hammerid" ) ) && ext::json::isNull( ::at( ::at( metadata, "io" ), "id" ) ) ) metadata["io"]["id"] = ::at( valve, "hammerid" );
		if ( ::at( dark, "id" ).is_number() && !::at( dark, "is_room" ).as<bool>( false ) && ext::json::isNull( ::at( ::at( metadata, "io" ), "id" ) ) ) metadata["io"]["id"] = ::at( dark, "id" );
		if ( ::at( dark, "connections" ).is_array() && !::at( ::at( metadata, "io" ), "links" ).is_array() ) {
			uf::stl::vector<uf::io::Link> links;
			for ( auto& link : uf::io::linksOf( ::at( dark, "connections" ) ) ) if ( std::find( links.begin(), links.end(), link ) == links.end() ) links.emplace_back( std::move( link ) );
			metadata["io"]["links"] = uf::io::jsonOf( links );
		}
		if ( const auto& in = ::at( dark, "incoming_connections" ); in.is_array() && !::at( ::at( metadata, "io" ), "from" ).is_array() ) {
			uf::stl::vector<uf::io::Link> from;
			for ( size_t i = 0; i < in.size(); ++i ) {
				if ( !ext::json::isObject( in[i] ) || ext::json::isNull( ::at( in[i], "source_id" ) ) ) continue;
				auto& link = from.emplace_back();
				link.relation = ::at( in[i], "flavor" ).as<uf::stl::string>( "" );
				link.target = FMT_FORMAT( "#{}", ::at( in[i], "source_id" ).as<int64_t>( 0 ) );
				ext::json::forEach( in[i], [&]( const uf::stl::string& key, const ext::json::Value& value ) { if ( key != "flavor" && key != "source_id" ) link.data[key] = value; } );
			}
			metadata["io"]["from"] = uf::io::jsonOf( from );
		}
		if ( ext::json::isObject( ::at( dark, "songs" ) ) && !metadata.contains( "music" ) ) {
			auto& music = metadata["music"];
			music["song"] = ::at( dark, "mission song" );
			music["songs"] = ::at( dark, "songs" );
			music["markers"] = ::at( dark, "music markers" );
			::once( metadata["behaviors"], "AudioEmitterBehavior" );
			::once( metadata["behaviors"], "SongBehavior" );
		}
		if ( ext::json::isArray( ::at( valve, "ambient" ) ) && !metadata.contains( "ambient" ) ) metadata["ambient"] = ::at( valve, "ambient" );
	}
	// whether a Source entity's keys say what this build's importer is not here to say (a prop's body, a dynamic prop's or a hostage's model, a brush's
	// body, a light's kind, the sky's camera, what is of the 3D sky)
	[[maybe_unused]] bool sourceSays( const pod::Node& node ) {
		const auto& valve = ::at( node.metadata, "valve" );
		const auto classname = ::at( valve, "classname" ).as<uf::stl::string>( "" );
		const bool body = ext::json::isObject( ::at( node.metadata, "physics" ) );
		return ( ( classname.starts_with( "prop_" ) || classname == "func_physbox" ) && node.mesh >= 0 ) || classname == "hostage_entity" || ( classname.starts_with( "func_" ) && classname != "func_ladder" && !body )
			|| classname == "sky_camera" || classname == "light_spot" || classname == "light_environment" || ::at( valve, "skyboxed" ).as<bool>( false );
	}
	// a texture of a material as a delta says it: its index, or a texture's key (its texture's image)
	void textureOf( int32_t& index, const ext::json::Value& said, const pod::Graph::Storage& storage ) {
		if ( said.is<uf::stl::string>() ) {
			const auto found = storage.textures.map.find( said.as<uf::stl::string>() );
			if ( found != storage.textures.map.end() ) index = found->second.index;
		} else index = said.as( index );
	}
}

uf::stl::string uf::graph::idOf( const pod::Graph& graph, int32_t index ) {
	if ( index < 0 || index >= (int32_t) graph.nodes.size() ) return "";
	const auto& node = graph.nodes[index];
	if ( node.description ) return node.description->id.text(); // (as its graph was described: none where another said it first)
	// (before: as its importer said it)
	const auto& said = ::at( node.metadata, "id" );
	auto id = uf::description::Id::of( !ext::json::isNull( said ) ? said : ::at( ::at( node.metadata, "io" ), "id" ) );
	if ( !id.said() ) id = { uf::description::Id::NODE, (uint32_t) index };
	return id.text();
}
int32_t uf::graph::nodeOf( const pod::Graph& graph, const uf::stl::string& id ) {
	if ( id.empty() ) return -1;
	for ( size_t i = 0; i < graph.nodes.size(); ++i ) if ( uf::graph::idOf( graph, (int32_t) i ) == id ) return (int32_t) i;
	return -1;
}

const ext::json::Value& uf::graph::deltaOf( const pod::Graph& graph, const char* block, int32_t id ) {
	const auto& said = ::at( graph.metadata, block );
	if ( id < 0 || !ext::json::isObject( said ) ) return ::none();
	const auto key = strcmp( block, "nodes" ) == 0 ? uf::graph::idOf( graph, id ) : ::idOf( id );
	return !key.empty() && said.contains( key ) ? said[key] : ::none();
}

ext::json::Value uf::graph::deltasOfTags( const pod::Graph& graph, const ext::json::Value& tags, uf::stl::vector<uf::stl::string>* notes ) {
	ext::json::Value out = ext::json::object();
	const auto note = [&]( const uf::stl::string& text ) { if ( notes ) notes->emplace_back( text ); };
	ext::json::forEach( tags, [&]( const uf::stl::string& name, const ext::json::Value& tag ) {
		if ( uf::string::isRegex( name ) ) return note( FMT_FORMAT( "tags.{}: a pattern, no longer read (say it of each by its ID)", name ) );
		if ( !ext::json::isObject( tag ) ) return;
		// what it says of a node (as its entity's description says it), a material, an image, a mesh
		ext::json::Value node = ext::json::object(), mesh = ext::json::object(), image = ext::json::object();
		const ext::json::Value& material = ::at( tag, "material" );
		for ( const char* key : { "ignore", "static", "transform" } ) if ( !ext::json::isNull( ::at( tag, key ) ) ) node[key] = ::at( tag, key );
		if ( ext::json::isObject( ::at( tag, "metadata" ) ) ) node["metadata"] = ::at( tag, "metadata" );
		for ( const char* key : { "physics", "light", "grid" } ) if ( !ext::json::isNull( ::at( tag, key ) ) ) node["metadata"][key] = ::at( tag, key );
		const std::pair<const char*, const char*> meshKeys[] = { { "grid", "grid" }, { "unwrap mesh", "unwrap" }, { "lightmap scale", "lightmap scale" }, { "optimize mesh", "optimize" } };
		for ( const auto& [ from, to ] : meshKeys ) if ( !ext::json::isNull( ::at( tag, from ) ) ) mesh[to] = ::at( tag, from );
		if ( ::at( ::at( tag, "renderer" ), "filter" ).is<uf::stl::string>() ) image["filter"] = ::at( ::at( tag, "renderer" ), "filter" );
		ext::json::forEach( tag, [&]( const uf::stl::string& key, const ext::json::Value& ) {
			static const char* const read[] = { "ignore", "static", "transform", "metadata", "physics", "light", "grid", "unwrap mesh", "lightmap scale", "optimize mesh", "renderer", "material" };
			if ( std::find_if( std::begin( read ), std::end( read ), [&]( const char* k ) { return key == k; } ) == std::end( read ) ) note( FMT_FORMAT( "tags.{}.{}: no longer read", name, key ) );
		});

		bool applied = false;
		if ( !node.empty() ) for ( size_t i = 0; i < graph.nodes.size(); ++i ) if ( graph.nodes[i].name == name ) { const auto id = uf::graph::idOf( graph, (int32_t) i ); if ( !id.empty() ) out["nodes"][id] = node; applied = true; }
		if ( ext::json::isObject( material ) ) for ( size_t i = 0; i < graph.materials.size(); ++i ) if ( graph.materials[i] == name ) { out["materials"][::idOf( i )] = material; applied = true; }
		if ( !image.empty() ) for ( size_t i = 0; i < graph.images.size(); ++i ) if ( graph.images[i] == name ) { out["images"][::idOf( i )] = image; applied = true; }
		if ( !mesh.empty() ) for ( size_t i = 0; i < graph.meshes.size(); ++i ) if ( graph.meshes[i] == name ) { out["meshes"][::idOf( i )] = mesh; applied = true; }
		if ( !applied ) note( FMT_FORMAT( "tags.{}: names nothing it says something of", name ) );
	});
	return out;
}

void uf::graph::upgrade( pod::Graph& graph ) {
	auto& metadata = graph.metadata;
	if ( metadata.contains( "tags" ) && !ext::json::isNull( metadata["tags"] ) ) {
		uf::stl::vector<uf::stl::string> notes;
		const auto converted = uf::graph::deltasOfTags( graph, metadata["tags"], &notes );
		for ( const char* block : ::BLOCKS ) ext::json::forEach( ::at( converted, block ), [&]( const uf::stl::string& id, const ext::json::Value& delta ) {
			ext::json::Value merged = delta;
			ext::json::overlay( merged, ::at( ::at( metadata, block ), id.c_str() ) ); // (what it says by ID wins)
			metadata[block][id] = merged;
		});
		UF_MSG_WARNING( "{}: its description's tags are read as its parts' deltas by ID (`nodes`, `materials`, `meshes`, `images`): save it again in the editor (`editor save`) to write them so", graph.name );
		for ( const auto& text : notes ) UF_MSG_WARNING( "{}: {}", graph.name, text );
		metadata.erase( "tags" );
	}
	// a map's export from before its importer said its world: what its importer says of it now (a Source or a Dark graph's: what its importer made says so)
	const bool map = ext::json::isObject( ::at( metadata, "valve" ) ) || ext::json::isObject( ::at( metadata, "dark" ) ) || !graph.made.models.empty() || !graph.made.lightmaps.empty();
	if ( map ) {
		for ( size_t i = 0; i < graph.nodes.size(); ++i ) {
			auto& node = graph.nodes[i];
			if ( node.name != "worldspawn" || ext::json::isObject( ::at( node.metadata, "physics" ) ) ) continue;
			if ( ext::json::isObject( ::at( ::at( uf::graph::deltaOf( graph, "nodes", (int32_t) i ), "metadata" ), "physics" ) ) ) continue;
			uf::graph::describeWorld( node );
			UF_MSG_WARNING( "{}: exported before its importer said its world's body: export it again", graph.name );
		}
		// one from before its importer said its entities as the engine's classes (a door's Mover, a Button, a relay, a timer, a Trigger): what its importer
		// says of them now, where this build has it (not the Dreamcast's). A trigger's body is then of its mesh (its brush's bounds are not in it)
		size_t described = 0, undescribed = 0;
		for ( auto& node : graph.nodes ) {
			const auto& valve = ::at( node.metadata, "valve" );
			if ( ext::json::isObject( valve ) && !node.metadata.contains( "behaviors" ) ) {
				const auto classname = ::at( valve, "classname" ).as<uf::stl::string>( "" );
				const bool touched = ::drawnWith( graph, node, "tools/toolstrigger" );
			#if UF_USE_VALVE
				if ( ext::valve::describesClass( classname ) || touched ) described += ext::valve::describeClass( node, NULL, touched ) ? 1 : 0;
			#else
				static const char* const classes[] = { "func_door", "func_door_rotating", "prop_door_rotating", "func_button", "func_rotating", "func_brush", "func_movelinear", "logic_relay", "logic_timer", "math_counter", "logic_case", "logic_auto", "filter_activator_name", "filter_activator_class", "filter_multi", "func_tracktrain", "func_train", "path_track", "path_corner", "ambient_generic", "func_breakable" };
				// (a light that is switched or runs a pattern; a prop that says its health)
				const bool lit = classname.starts_with( "light" ) && ( !::at( valve, "targetname" ).as<uf::stl::string>( "" ).empty() || ::at( valve, "style" ).as<int>( 0 ) != 0 || ::at( valve, "pattern" ).is<uf::stl::string>() );
				const bool breaks = classname.starts_with( "prop_physics" ) && ::at( valve, "health" ).as<float>( 0.0f ) > 0.0f;
				if ( touched || lit || breaks || classname.starts_with( "trigger_" ) || std::any_of( std::begin( classes ), std::end( classes ), [&]( const char* name ) { return classname == name; } ) ) ++undescribed;
			#endif
			}
			if ( ext::json::isObject( ::at( node.metadata, "dark" ) ) ) {
			#if UF_USE_LGS
				described += ext::lgs::describeClass( node ) ? 1 : 0;
			#else
				const auto& dark = ::at( node.metadata, "dark" );
				bool relays = false, traps = false, lights = false, sounds = false, messages = false; // (a relay trap's or a quest bit's script, a destroyer's or a teleporter's, a switched light's, a sound trap's, a message trap's, any case)
				const auto& scripts = ::at( dark, "scripts" );
				if ( scripts.is_array() ) for ( size_t i = 0; i < scripts.size(); ++i ) {
					const auto name = uf::string::lowercase( scripts[i].as<uf::stl::string>( "" ) );
					relays = relays || name.ends_with( "router" ) || name.starts_with( "trapqb" ) || name == "relaytrap" || name == "trapdelay" || name == "trapinverter" || name == "requirealltrap" || name == "frobqb" || name == "trapquestbitsimple" || name.ends_with( "elevatorbutton" );
					traps = traps || name == "trapdestroyer" || name == "trapdestroy" || name == "trapterminator" || name == "destroyallbyname" || name == "trapteleport";
					lights = lights || name == "baselight" || name == "lightsoundon";
					sounds = sounds || name == "trapsound" || name == "trapsoundamb";
					messages = messages || name == "trapmessage";
				}
				const bool tripwire = ::at( ::at( node.metadata, "physics" ), "category" ).as<uf::stl::string>( "" ) == "trigger" && !::at( dark, "is_room" ).as<bool>( false );
				// (moving terrain, the TerrPts of its TPath links)
				const auto flavoured = [&]( const char* list, std::initializer_list<const char*> flavors ) {
					const auto& links = ::at( dark, list );
					if ( links.is_array() ) for ( size_t i = 0; i < links.size(); ++i ) for ( const char* f : flavors ) if ( ::at( links[i], "flavor" ).as<uf::stl::string>( "" ) == f ) return true;
					return false;
				};
				const bool lift = ( ext::json::isObject( ::at( dark, "moving_terrain" ) ) || flavoured( "connections", { "TPathInit" } ) ) && flavoured( "connections", { "TPathInit", "TPathNext" } );
				const bool point = flavoured( "connections", { "TPath" } ) || flavoured( "incoming_connections", { "TPath", "TPathInit", "TPathNext" } );
				if ( ( ext::json::isObject( ::at( dark, "door" ) ) && !node.metadata.contains( "mover" ) ) || ( relays && !node.metadata.contains( "relay" ) && !node.metadata.contains( "quest" ) )
					|| ( tripwire && !node.metadata.contains( "trigger" ) ) || ( traps && !node.metadata.contains( "remove" ) && !node.metadata.contains( "teleport" ) )
					|| ( lift && !node.metadata.contains( "follower" ) ) || ( point && !node.metadata.contains( "pathNode" ) ) || ( lights && !node.metadata.contains( "lightControl" ) ) || ( messages && !node.metadata.contains( "textMessage" ) )
					|| ( ( sounds || ext::json::isObject( ::at( dark, "ambient" ) ) || ::at( ::at( dark, "sound" ), "flags" ).is_number() ) && !node.metadata.contains( "ambientSound" ) ) ) ++undescribed;
			#endif
			}
		}
		if ( described ) UF_MSG_WARNING( "{}: exported before its importer said its entities' classes ({} of them made so as it is loaded): export it again", graph.name, described );
		if ( undescribed ) UF_MSG_WARNING( "{}: exported before its importer said its entities' classes ({} of them do nothing here): export it again", graph.name, undescribed );
	}
	// one from before its importer said its sound schemas as its own (a node's `dark.schema_db`): read as them
	if ( graph.made.schemas.empty() ) for ( auto& node : graph.nodes ) {
		const auto& db = ::at( ::at( node.metadata, "dark" ), "schema_db" );
		if ( !db.is_array() ) continue;
		for ( size_t i = 0; i < db.size(); ++i ) {
			const auto& said = db[i];
			if ( !ext::json::isObject( said ) ) continue;
			pod::Graph::Made::Schema schema;
			schema.name = uf::string::lowercase( ::at( said, "name" ).as<uf::stl::string>( "" ) );
			schema.tags = uf::graph::tagsOf( ::at( said, "tags" ).as<uf::stl::string>( "" ) );
			ext::json::forEach( ::at( said, "wavs" ), [&]( const ext::json::Value& wave ) { if ( wave.is<uf::stl::string>() ) schema.waves.emplace_back( wave.as<uf::stl::string>() ); } );
			const float volume = ::at( said, "schema_volume" ).as<float>( 0.0f ); // (millibels)
			schema.volume = std::pow( 10.0f, volume / 2000.0f );
			schema.radius = std::max( 0.0f, 5000.0f + volume ) / 55.0f * 0.3048f;
			schema.once = ::at( said, "play_once" ).as<bool>( false );
			if ( !schema.waves.empty() ) graph.made.schemas.emplace_back( std::move( schema ) );
		}
		std::sort( graph.made.schemas.begin(), graph.made.schemas.end(), []( const pod::Graph::Made::Schema& a, const pod::Graph::Made::Schema& b ) { return a.name < b.name; } );
		UF_MSG_WARNING( "{}: exported before its importer said its sound schemas as its own ({} read from its node {}): export it again", graph.name, graph.made.schemas.size(), node.name );
		break;
	}
	// one from before its importer took its entities' keys out, saying at import what they are to the engine (their names, links and IDs, a prop's body, a
	// dynamic prop's or a hostage's model, a light's kind and facing, the sky's camera, what is of the 3D sky, a song's player): said now as its importer
	// says them where this build has it (what the load read of them on every build: their I/O, a song, an ambient cube), then taken out
	{
		size_t keyed = 0, unsaid = 0;
		bool source = !graph.made.models.empty();
		for ( size_t i = 0; i < graph.nodes.size(); ++i ) {
			auto& node = graph.nodes[i];
			const bool valve = ext::json::isObject( ::at( node.metadata, "valve" ) ), dark = ext::json::isObject( ::at( node.metadata, "dark" ) );
			if ( !valve && !dark ) continue;
			++keyed;
			source = source || valve;
		#if UF_USE_VALVE
			if ( valve ) ext::valve::describeEntity( graph, (int32_t) i );
		#else
			if ( valve && ::sourceSays( node ) ) ++unsaid;
		#endif
			::olderKeys( node );
			if ( valve ) node.metadata.erase( "valve" );
			if ( dark ) node.metadata.erase( "dark" );
		}
		if ( keyed ) UF_MSG_WARNING( "{}: exported before its importer took its entities' keys out ({} of them said as its importer says them, as it is loaded): export it again", graph.name, keyed );
		if ( unsaid ) UF_MSG_WARNING( "{}: exported before its importer took its entities' keys out ({} of them are not here what its importer says they are: their bodies, models, lights or sky): export it again", graph.name, unsaid );
		// what the tools paint (a Source graph's: nodraw, clips, triggers) hidden, as its importer hides it
		size_t hidden = 0;
		if ( source && graph.home ) {
			auto& storage = uf::graph::getStorage( graph );
			for ( const auto& name : graph.materials ) {
				if ( !name.starts_with( "tools/" ) || !storage.materials.map.count( name ) ) continue;
				auto& material = storage.materials.map[name];
				if ( material.modeAlpha == pod::Material::AlphaMode::MASK && material.colorBase.w == 0.0f && material.indexAlbedo == -1 ) continue;
				material.colorBase.w = 0.0f;
				material.modeAlpha = pod::Material::AlphaMode::MASK;
				material.factorAlphaCutoff = 1.0f;
				material.indexAlbedo = -1;
				++hidden;
			}
		}
		if ( hidden ) UF_MSG_WARNING( "{}: exported before its importer hid what the tools paint ({} materials hidden as it is loaded): export it again", graph.name, hidden );
	}
	// one from before its song player was the engine's (a script asset beside its `music`): the engine's
	{
		size_t songs = 0;
		for ( auto& node : graph.nodes ) {
			auto& assets = node.metadata;
			if ( !assets.contains( "assets" ) || !assets["assets"].is_array() ) continue;
			auto& list = (ext::json::base_value&) assets["assets"];
			const auto before = list.size();
			list.erase( std::remove_if( list.begin(), list.end(), []( const ext::json::base_value& asset ) { return asset.is_string() && asset.get<uf::stl::string>() == "lua://dark/music.lua"; } ), list.end() );
			if ( list.size() == before ) continue;
			if ( list.empty() ) node.metadata.erase( "assets" );
			::once( node.metadata["behaviors"], "SongBehavior" );
			++songs;
		}
		if ( songs ) UF_MSG_WARNING( "{}: exported before its song player was the engine's ({} of them made so as it is loaded): export it again", graph.name, songs );
	}
	// one from before a map's lightmaps were by cell (its one atlas): its importer's own lightmap
	if ( graph.made.lightmaps.empty() ) for ( size_t i = 0; i < graph.textures.size(); ++i ) {
		if ( graph.textures[i] != "lightmap_atlas" ) continue;
		graph.made.lightmaps[graph.textures[i]] = (int32_t) i;
		UF_MSG_WARNING( "{}: exported before its lightmaps were by cell (one atlas read as its importer's): export it again", graph.name );
		break;
	}
}

void uf::graph::applyMaterial( pod::Material& material, const ext::json::Value& delta, const pod::Graph::Storage& storage ) {
	if ( !ext::json::isObject( delta ) ) return;
	const auto& said = [&]( const char* key ) -> const ext::json::Value& { return ::at( delta, key ); };
	material.colorBase = uf::vector::decode( said( "base" ), material.colorBase );
	material.colorEmissive = uf::vector::decode( said( "emissive" ), material.colorEmissive );
	material.factorAbsorption = uf::vector::decode( said( "absorption" ), material.factorAbsorption );
	material.factorMetallic = said( "fMetallic" ).as( material.factorMetallic );
	material.factorRoughness = said( "fRoughness" ).as( material.factorRoughness );
	material.factorOcclusion = said( "fOcclusion" ).as( material.factorOcclusion );
	material.factorAlphaCutoff = said( "fAlphaCutoff" ).as( material.factorAlphaCutoff );
	material.factorTransmission = said( "fTransmission" ).as( material.factorTransmission );
	material.factorIor = said( "fIor" ).as( material.factorIor );
	material.factorThickness = said( "fThickness" ).as( material.factorThickness );
	// (a texture by its slot's name: iAlbedo, iNormal, ... iMask)
	for ( const auto& field : uf::graph::materialTextures() ) {
		uf::stl::string tag = uf::stl::string( "i" ) + field.name;
		tag[1] = (char) std::toupper( (unsigned char) tag[1] );
		::textureOf( material.*field.index, said( tag.c_str() ), storage );
	}
	// (a mask by its effect's name, mTint, mReflection, mGlow: where it is read from, by name or number)
	for ( const auto& mask : uf::graph::materialMasks() ) {
		uf::stl::string tag = uf::stl::string( "m" ) + mask.name;
		tag[1] = (char) std::toupper( (unsigned char) tag[1] );
		const auto& value = said( tag.c_str() );
		if ( value.is<uf::stl::string>() ) { const int32_t from = uf::graph::maskFrom( value.as<uf::stl::string>() ); if ( from >= 0 ) material.*mask.from = from; else UF_MSG_WARNING( "Invalid mask source: {}", value.as<uf::stl::string>() ); }
		else material.*mask.from = value.as( material.*mask.from );
	}
	if ( said( "modeAlpha" ).is<uf::stl::string>() ) {
		const auto mode = uf::string::lowercase( said( "modeAlpha" ).as<uf::stl::string>() );
		if ( mode == "opaque" ) material.modeAlpha = pod::Material::AlphaMode::OPAQUE;
		else if ( mode == "blend" ) material.modeAlpha = pod::Material::AlphaMode::BLEND;
		else if ( mode == "mask" ) material.modeAlpha = pod::Material::AlphaMode::MASK;
		else if ( mode == "emissive" ) material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
		else if ( mode == "additive" ) material.modeAlpha = pod::Material::AlphaMode::ADDITIVE;
		else UF_MSG_WARNING( "Invalid AlphaMode enum string specified: {}", mode );
	} else material.modeAlpha = said( "modeAlpha" ).as( material.modeAlpha );
}

void uf::graph::describeWorld( pod::Node& node ) {
	auto& physics = node.metadata["physics"];
	physics = ext::json::object();
	physics["type"] = "mesh";
	physics["mass"] = 0;
}
