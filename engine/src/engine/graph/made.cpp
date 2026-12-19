// what a graph's importer made of its source beside its parts (pod::Graph::Made): read from its description (an export's) by its keys, written into an
// export's the same
#include <uf/engine/graph/graph.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/memory/reader.h>
#include <uf/utils/memory/writer.h>

#include <algorithm>

namespace {
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// a member, none when it is not there (a const index of a key that is not there asserts)
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	pod::Vector2f rangeOf( const ext::json::Value& json, const pod::Vector2f& fallback ) {
		if ( !ext::json::isArray( json ) || json.size() < 2 ) return fallback;
		const float low = json[0].as<float>( fallback.x );
		return { low, json[1].as<float>( low ) };
	}
	ext::json::Value pairOf( float a, float b ) { ext::json::Value json = ext::json::array(); json.emplace_back( a ); json.emplace_back( b ); return json; }
	// the keys it is said by: taken out of a description it was read from
	const char* const KEYS[] = { "surfaces", "sounds", "schemas", "cubemaps", "fog", "lightmaps", "regions", "chunks", "town" };
}

uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> uf::graph::tagsOf( const uf::stl::string& text ) {
	uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> tags;
	for ( auto part : uf::string::split( text, "," ) ) {
		part = uf::string::lowercase( uf::string::trim( part ) );
		if ( part.empty() ) continue;
		const auto space = part.find_first_of( " \t" );
		if ( space == uf::stl::string::npos ) tags.emplace_back( part, "" );
		else tags.emplace_back( part.substr( 0, space ), uf::string::trim( part.substr( space + 1 ) ) );
	}
	return tags;
}

void uf::graph::loadMade( pod::Graph::Made& made, const ext::json::Value& description ) {
	if ( !ext::json::isObject( description ) ) return;
	ext::json::forEach( ::at( description, "surfaces" ), [&]( const uf::stl::string& material, const ext::json::Value& surface ) { if ( surface.is<uf::stl::string>() ) made.surfaces[material] = surface.as<uf::stl::string>(); } );
	ext::json::forEach( ::at( description, "sounds" ), [&]( const uf::stl::string& surface, const ext::json::Value& events ) {
		ext::json::forEach( events, [&]( const uf::stl::string& event, const ext::json::Value& said ) {
			if ( !ext::json::isObject( said ) ) return;
			auto& sound = made.sounds[surface][event];
			sound.waves.clear();
			ext::json::forEach( ::at( said, "waves" ), [&]( const ext::json::Value& wave ) { if ( wave.is<uf::stl::string>() ) sound.waves.emplace_back( wave.as<uf::stl::string>() ); } );
			sound.volume = ::rangeOf( ::at( said, "volume" ), { 1, 1 } );
			sound.pitch = ::rangeOf( ::at( said, "pitch" ), { 1, 1 } );
		});
	});
	ext::json::forEach( ::at( description, "schemas" ), [&]( const ext::json::Value& said ) {
		if ( !ext::json::isObject( said ) ) return;
		auto& schema = made.schemas.emplace_back();
		schema.name = uf::string::lowercase( ::at( said, "name" ).as<uf::stl::string>( "" ) );
		schema.tags = uf::graph::tagsOf( ::at( said, "tags" ).as<uf::stl::string>( "" ) );
		ext::json::forEach( ::at( said, "waves" ), [&]( const ext::json::Value& wave ) { if ( wave.is<uf::stl::string>() ) schema.waves.emplace_back( wave.as<uf::stl::string>() ); } );
		schema.volume = ::at( said, "volume" ).as<float>( 1.0f );
		schema.radius = ::at( said, "radius" ).as<float>( 0.0f );
		schema.once = ::at( said, "once" ).as<bool>( false );
	});
	ext::json::forEach( ::at( description, "cubemaps" ), [&]( const ext::json::Value& name ) {
		if ( name.is<uf::stl::string>() && std::find( made.cubemaps.begin(), made.cubemaps.end(), name.as<uf::stl::string>() ) == made.cubemaps.end() ) made.cubemaps.emplace_back( name.as<uf::stl::string>() );
	});
	const auto& sky = ::at( description, "sky" );
	if ( ::at( sky, "image" ).is<uf::stl::string>() ) made.sky.image = ::at( sky, "image" ).as<uf::stl::string>();
	if ( const auto& fog = ::at( sky, "fog" ); ext::json::isObject( fog ) ) {
		made.sky.fogged = true;
		made.sky.color = uf::vector::decode( ::at( fog, "color" ), pod::Vector3f{} );
		made.sky.start = ::at( fog, "start" ).as<float>( 0.0f );
		made.sky.end = ::at( fog, "end" ).as<float>( 0.0f );
	}
	if ( const auto& fog = ::at( description, "fog" ); ext::json::isObject( fog ) ) {
		made.fog.said = true;
		made.fog.from = ::at( fog, "from" ).as<float>( 0.0f );
		made.fog.to = ::at( fog, "to" ).as<float>( 0.0f );
		made.fog.most = ::at( fog, "most" ).as<float>( 1.0f );
		made.fog.color = uf::vector::decode( ::at( fog, "color" ), pod::Vector3f{ 1, 1, 1 } );
	}
	ext::json::forEach( ::at( description, "lightmaps" ), [&]( const uf::stl::string& key, const ext::json::Value& texture ) { made.lightmaps[key] = texture.as<int32_t>( -1 ); } );
	ext::json::forEach( ::at( description, "regions" ), [&]( const ext::json::Value& said ) {
		if ( !ext::json::isObject( said ) || !::at( said, "id" ).is<int64_t>() ) return;
		pod::Graph::Made::Region region;
		region.id = ::at( said, "id" ).as<int64_t>();
		const auto& box = ::at( said, "bounds" );
		if ( ext::json::isArray( box ) && box.size() == 2 && ext::json::isArray( box[0] ) && ext::json::isArray( box[1] ) ) {
			region.bounded = true;
			region.min = uf::vector::decode( box[0], pod::Vector3f{} );
			region.max = uf::vector::decode( box[1], pod::Vector3f{} );
		}
		if ( ext::json::isArray( ::at( said, "anchor" ) ) ) { region.anchored = true; region.anchor = uf::vector::decode( ::at( said, "anchor" ), pod::Vector3f{} ); }
		ext::json::forEach( ::at( said, "visible" ), [&]( const ext::json::Value& run ) {
			if ( !ext::json::isArray( run ) || run.empty() ) return;
			const int64_t first = run[0].as<int64_t>( 0 );
			region.visible.emplace_back( first, run.size() > 1 ? run[1].as<int64_t>( first ) : first );
		});
		made.regions.emplace_back( std::move( region ) );
	});
	ext::json::forEach( ::at( description, "chunks" ), [&]( const ext::json::Value& chunk ) {
		auto& clusters = made.chunks.emplace_back();
		ext::json::forEach( ::at( chunk, "clusters" ), [&]( const ext::json::Value& cluster ) { clusters.emplace_back( cluster.as<int64_t>( 0 ) ); } );
	});
	ext::json::forEach( ::at( ::at( description, "valve" ), "models" ), [&]( const uf::stl::string& name, const ext::json::Value& said ) {
		auto& model = made.models[name];
		model.mass = ::at( said, "mass" ).as<float>( model.mass );
		if ( ::at( said, "surfaceprop" ).is<uf::stl::string>() ) model.surface = ::at( said, "surfaceprop" ).as<uf::stl::string>();
		if ( const auto& center = ::at( ::at( said, "collider" ), "center" ); ext::json::isArray( center ) ) { model.centered = true; model.center = uf::vector::decode( center, pod::Vector3f{} ); }
	});
	const auto& nav = ::at( description, "nav" );
	if ( ::at( nav, "mesh" ).is<uf::stl::string>() ) made.nav.mesh = ::at( nav, "mesh" ).as<uf::stl::string>();
	if ( ::at( nav, "file" ).is<uf::stl::string>() ) made.nav.file = ::at( nav, "file" ).as<uf::stl::string>();
	made.nav.build = ::at( nav, "build" ).as<float>( made.nav.build );
	ext::json::forEach( ::at( nav, "seeds" ), [&]( const ext::json::Value& seed ) { made.nav.seeds.emplace_back( uf::vector::decode( seed, pod::Vector3f{} ) ); } );
	ext::json::forEach( ::at( nav, "places" ), [&]( const ext::json::Value& said ) {
		auto& place = made.nav.places.emplace_back();
		place.name = ::at( said, "name" ).as<uf::stl::string>( "" );
		ext::json::forEach( ::at( said, "rects" ), [&]( const ext::json::Value& rect ) { place.rects.emplace_back( uf::vector::decode( rect, pod::Vector4f{} ) ); } );
	});
	const auto& town = ::at( description, "town" );
	ext::json::forEach( ::at( town, "houses" ), [&]( const ext::json::Value& said ) {
		auto& house = made.town.houses.emplace_back();
		house.name = ::at( said, "name" ).as<uf::stl::string>( "" );
		house.position = uf::vector::decode( ::at( said, "position" ), pod::Vector3f{} );
		house.door = uf::vector::decode( ::at( said, "door" ), pod::Vector3f{} );
		house.yaw = ::at( said, "yaw" ).as<float>( 0.0f );
		ext::json::forEach( ::at( said, "furniture" ), [&]( const uf::stl::string& kind, const ext::json::Value& where ) { house.furniture[kind] = uf::vector::decode( where, pod::Vector3f{} ); } );
	});
	if ( ::at( town, "sky" ).is<uf::stl::string>() ) made.town.sky = ::at( town, "sky" ).as<uf::stl::string>();
	if ( ::at( ::at( description, "gi" ), "cache" ).is<uf::stl::string>() ) made.cache = ::at( ::at( description, "gi" ), "cache" ).as<uf::stl::string>();
}

void uf::graph::saveMade( const pod::Graph::Made& made, ext::json::Value& description ) {
	for ( const auto& [ material, surface ] : made.surfaces ) description["surfaces"][material] = surface;
	for ( const auto& [ surface, events ] : made.sounds ) for ( const auto& [ event, sound ] : events ) {
		auto& said = description["sounds"][surface][event];
		said["waves"] = ext::json::array();
		for ( const auto& wave : sound.waves ) said["waves"].emplace_back( wave );
		said["volume"] = ::pairOf( sound.volume.x, sound.volume.y );
		said["pitch"] = ::pairOf( sound.pitch.x, sound.pitch.y );
	}
	for ( const auto& schema : made.schemas ) {
		auto& said = description["schemas"].emplace_back();
		said["name"] = schema.name;
		uf::stl::string tags;
		for ( const auto& [ key, value ] : schema.tags ) tags += ( tags.empty() ? "" : ", " ) + key + ( value.empty() ? "" : " " + value );
		said["tags"] = tags;
		said["waves"] = ext::json::array();
		for ( const auto& wave : schema.waves ) said["waves"].emplace_back( wave );
		said["volume"] = schema.volume;
		if ( schema.radius > 0.0f ) said["radius"] = schema.radius;
		if ( schema.once ) said["once"] = true;
	}
	for ( const auto& name : made.cubemaps ) description["cubemaps"].emplace_back( name );
	if ( !made.sky.image.empty() ) description["sky"]["image"] = made.sky.image;
	if ( made.sky.fogged ) {
		auto& fog = description["sky"]["fog"];
		fog["color"] = uf::vector::encode( made.sky.color );
		fog["start"] = made.sky.start;
		fog["end"] = made.sky.end;
	}
	if ( made.fog.said ) {
		auto& fog = description["fog"];
		fog["from"] = made.fog.from; fog["to"] = made.fog.to; fog["most"] = made.fog.most;
		fog["color"] = uf::vector::encode( made.fog.color );
	}
	for ( const auto& [ key, texture ] : made.lightmaps ) description["lightmaps"][key] = texture;
	for ( const auto& region : made.regions ) {
		auto& said = description["regions"].emplace_back();
		said["id"] = region.id;
		if ( region.bounded ) { said["bounds"][0] = uf::vector::encode( region.min ); said["bounds"][1] = uf::vector::encode( region.max ); }
		if ( region.anchored ) said["anchor"] = uf::vector::encode( region.anchor );
		for ( size_t i = 0; i < region.visible.size(); ++i ) { said["visible"][i][0] = region.visible[i].first; said["visible"][i][1] = region.visible[i].second; }
	}
	for ( const auto& clusters : made.chunks ) {
		auto& said = description["chunks"].emplace_back();
		said["clusters"] = ext::json::array();
		for ( const auto cluster : clusters ) said["clusters"].emplace_back( cluster );
	}
	for ( const auto& [ name, model ] : made.models ) {
		auto& said = description["valve"]["models"][name];
		said["mass"] = model.mass;
		if ( !model.surface.empty() ) said["surfaceprop"] = model.surface;
		if ( model.centered ) said["collider"]["center"] = uf::vector::encode( model.center );
	}
	if ( !made.nav.mesh.empty() ) description["nav"]["mesh"] = made.nav.mesh;
	if ( !made.nav.file.empty() ) description["nav"]["file"] = made.nav.file;
	if ( made.nav.build > 0.0f ) description["nav"]["build"] = made.nav.build;
	for ( const auto& seed : made.nav.seeds ) description["nav"]["seeds"].emplace_back( uf::vector::encode( seed ) );
	for ( const auto& place : made.nav.places ) {
		auto& said = description["nav"]["places"].emplace_back();
		said["name"] = place.name;
		for ( const auto& rect : place.rects ) said["rects"].emplace_back( uf::vector::encode( rect ) );
	}
	for ( const auto& house : made.town.houses ) {
		auto& said = description["town"]["houses"].emplace_back();
		said["name"] = house.name;
		said["position"] = uf::vector::encode( house.position );
		said["door"] = uf::vector::encode( house.door );
		said["yaw"] = house.yaw;
		for ( const auto& [ kind, where ] : house.furniture ) said["furniture"][kind] = uf::vector::encode( where );
	}
	if ( !made.town.sky.empty() ) description["town"]["sky"] = made.town.sky;
	if ( !made.cache.empty() ) description["gi"]["cache"] = made.cache;
}

void uf::graph::loadMade( pod::Graph& graph ) {
	auto& description = graph.metadata;
	uf::graph::loadMade( graph.made, description );
	if ( !ext::json::isObject( description ) ) return;
	for ( const char* key : ::KEYS ) if ( description.contains( key ) ) description.erase( key );
	// (what else is under these is its description's: a Source model's sequences, a map's chunk sizes, its sky's...)
	const auto without = [&]( const char* key, std::initializer_list<const char*> members ) {
		if ( !description.contains( key ) || !ext::json::isObject( description[key] ) ) return;
		auto& block = description[key];
		for ( const char* member : members ) if ( block.contains( member ) ) block.erase( member );
		if ( block.empty() ) description.erase( key );
	};
	without( "sky", { "image", "fog" } );
	without( "valve", { "models" } );
	without( "nav", { "mesh", "file", "build", "seeds", "places", "source" } );
	without( "gi", { "cache" } );
}

// as bytes (an export's in a pack): each of its fields in order
namespace {
	// (by key: the same bytes whatever order a map was filled in)
	template<typename M> uf::stl::vector<const typename M::value_type*> sorted( const M& map ) {
		uf::stl::vector<const typename M::value_type*> out;
		for ( const auto& item : map ) out.emplace_back( &item );
		std::sort( out.begin(), out.end(), []( const auto* a, const auto* b ) { return a->first < b->first; } );
		return out;
	}
	void put( uf::stl::writer& w, float v ) { uf::property::bytes::put( w, v ); }
	void put( uf::stl::writer& w, const pod::Vector3f& v ) { for ( size_t i = 0; i < 3; ++i ) put( w, v[i] ); }
	void put( uf::stl::writer& w, const pod::Vector4f& v ) { for ( size_t i = 0; i < 4; ++i ) put( w, v[i] ); }
	void put( uf::stl::writer& w, const uf::stl::vector<uf::stl::string>& list ) { w.varint( list.size() ); for ( const auto& s : list ) w.string( s ); }
	float f32( uf::stl::reader& r ) { float v = 0; uf::property::bytes::get( r, v ); return v; }
	pod::Vector3f v3( uf::stl::reader& r ) { pod::Vector3f v; for ( size_t i = 0; i < 3; ++i ) v[i] = f32( r ); return v; }
	pod::Vector4f v4( uf::stl::reader& r ) { pod::Vector4f v; for ( size_t i = 0; i < 4; ++i ) v[i] = f32( r ); return v; }
	uf::stl::vector<uf::stl::string> strings( uf::stl::reader& r ) { uf::stl::vector<uf::stl::string> list( (size_t) r.varint() ); for ( auto& s : list ) s = r.string(); return list; }
	constexpr uint16_t MADE = 1;
}
void uf::graph::packMade( const pod::Graph::Made& made, uf::stl::writer& w ) {
	w.u16( ::MADE );
	w.varint( made.surfaces.size() );
	for ( const auto* item : ::sorted( made.surfaces ) ) { w.string( item->first ); w.string( item->second ); }
	w.varint( made.sounds.size() );
	for ( const auto* item : ::sorted( made.sounds ) ) {
		w.string( item->first );
		w.varint( item->second.size() );
		for ( const auto* e : ::sorted( item->second ) ) { const auto& sound = e->second; w.string( e->first ); ::put( w, sound.waves ); ::put( w, sound.volume.x ); ::put( w, sound.volume.y ); ::put( w, sound.pitch.x ); ::put( w, sound.pitch.y ); }
	}
	w.varint( made.schemas.size() );
	for ( const auto& schema : made.schemas ) {
		w.string( schema.name );
		w.varint( schema.tags.size() );
		for ( const auto& [ key, value ] : schema.tags ) { w.string( key ); w.string( value ); }
		::put( w, schema.waves ); ::put( w, schema.volume ); ::put( w, schema.radius ); w.u8( schema.once ? 1 : 0 );
	}
	::put( w, made.cubemaps );
	w.string( made.sky.image ); w.u8( made.sky.fogged ? 1 : 0 ); ::put( w, made.sky.color ); ::put( w, made.sky.start ); ::put( w, made.sky.end );
	w.u8( made.fog.said ? 1 : 0 ); ::put( w, made.fog.from ); ::put( w, made.fog.to ); ::put( w, made.fog.most ); ::put( w, made.fog.color );
	w.varint( made.lightmaps.size() );
	for ( const auto* item : ::sorted( made.lightmaps ) ) { w.string( item->first ); w.zigzag( item->second ); }
	w.varint( made.regions.size() );
	for ( const auto& region : made.regions ) {
		w.zigzag( region.id );
		w.u8( ( region.bounded ? 1 : 0 ) | ( region.anchored ? 2 : 0 ) );
		if ( region.bounded ) { ::put( w, region.min ); ::put( w, region.max ); }
		if ( region.anchored ) ::put( w, region.anchor );
		w.varint( region.visible.size() );
		for ( const auto& [ first, last ] : region.visible ) { w.zigzag( first ); w.zigzag( last - first ); }
	}
	w.varint( made.chunks.size() );
	for ( const auto& clusters : made.chunks ) { w.varint( clusters.size() ); for ( const auto cluster : clusters ) w.zigzag( cluster ); }
	w.varint( made.models.size() );
	for ( const auto* item : ::sorted( made.models ) ) { const auto& model = item->second; w.string( item->first ); ::put( w, model.mass ); w.string( model.surface ); w.u8( model.centered ? 1 : 0 ); ::put( w, model.center ); }
	w.string( made.nav.mesh ); w.string( made.nav.file ); ::put( w, made.nav.build ); w.u8( made.nav.baked ? 1 : 0 );
	w.varint( made.nav.seeds.size() );
	for ( const auto& seed : made.nav.seeds ) ::put( w, seed );
	w.varint( made.nav.places.size() );
	for ( const auto& place : made.nav.places ) { w.string( place.name ); w.varint( place.rects.size() ); for ( const auto& rect : place.rects ) ::put( w, rect ); }
	w.varint( made.town.houses.size() );
	for ( const auto& house : made.town.houses ) {
		w.string( house.name ); ::put( w, house.position ); ::put( w, house.door ); ::put( w, house.yaw );
		w.varint( house.furniture.size() );
		for ( const auto* item : ::sorted( house.furniture ) ) { w.string( item->first ); ::put( w, item->second ); }
	}
	w.string( made.town.sky );
	w.string( made.cache );
}
bool uf::graph::unpackMade( pod::Graph::Made& made, uf::stl::reader& r ) {
	if ( r.u16() > ::MADE ) return false;
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) { auto material = r.string(); made.surfaces[material] = r.string(); }
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
		auto& events = made.sounds[r.string()];
		for ( size_t m = (size_t) r.varint(), j = 0; j < m && r.ok(); ++j ) {
			auto& sound = events[r.string()];
			sound.waves = ::strings( r );
			sound.volume.x = ::f32( r ); sound.volume.y = ::f32( r ); sound.pitch.x = ::f32( r ); sound.pitch.y = ::f32( r );
		}
	}
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
		auto& schema = made.schemas.emplace_back();
		schema.name = r.string();
		for ( size_t m = (size_t) r.varint(), j = 0; j < m && r.ok(); ++j ) { auto key = r.string(); schema.tags.emplace_back( key, r.string() ); }
		schema.waves = ::strings( r ); schema.volume = ::f32( r ); schema.radius = ::f32( r ); schema.once = r.u8() != 0;
	}
	made.cubemaps = ::strings( r );
	made.sky.image = r.string(); made.sky.fogged = r.u8() != 0; made.sky.color = ::v3( r ); made.sky.start = ::f32( r ); made.sky.end = ::f32( r );
	made.fog.said = r.u8() != 0; made.fog.from = ::f32( r ); made.fog.to = ::f32( r ); made.fog.most = ::f32( r ); made.fog.color = ::v3( r );
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) { auto key = r.string(); made.lightmaps[key] = (int32_t) r.zigzag(); }
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
		auto& region = made.regions.emplace_back();
		region.id = r.zigzag();
		const uint8_t bits = r.u8();
		region.bounded = bits & 1; region.anchored = bits & 2;
		if ( region.bounded ) { region.min = ::v3( r ); region.max = ::v3( r ); }
		if ( region.anchored ) region.anchor = ::v3( r );
		for ( size_t m = (size_t) r.varint(), j = 0; j < m && r.ok(); ++j ) { const int64_t first = r.zigzag(); region.visible.emplace_back( first, first + r.zigzag() ); }
	}
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) { auto& clusters = made.chunks.emplace_back(); for ( size_t m = (size_t) r.varint(), j = 0; j < m && r.ok(); ++j ) clusters.emplace_back( r.zigzag() ); }
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
		auto& model = made.models[r.string()];
		model.mass = ::f32( r ); model.surface = r.string(); model.centered = r.u8() != 0; model.center = ::v3( r );
	}
	made.nav.mesh = r.string(); made.nav.file = r.string(); made.nav.build = ::f32( r ); made.nav.baked = r.u8() != 0;
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) made.nav.seeds.emplace_back( ::v3( r ) );
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
		auto& place = made.nav.places.emplace_back();
		place.name = r.string();
		for ( size_t m = (size_t) r.varint(), j = 0; j < m && r.ok(); ++j ) place.rects.emplace_back( ::v4( r ) );
	}
	for ( size_t n = (size_t) r.varint(), i = 0; i < n && r.ok(); ++i ) {
		auto& house = made.town.houses.emplace_back();
		house.name = r.string(); house.position = ::v3( r ); house.door = ::v3( r ); house.yaw = ::f32( r );
		for ( size_t m = (size_t) r.varint(), j = 0; j < m && r.ok(); ++j ) { auto kind = r.string(); house.furniture[kind] = ::v3( r ); }
	}
	made.town.sky = r.string();
	made.cache = r.string();
	return r.ok();
}
