#include <uf/engine/mapper/geom.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace {
	constexpr uint32_t MAGIC = 0x45474655; // "UFGE"
	constexpr uint16_t VERSION = 2; // (1: no colour)
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;

	const char* collisionName( uint8_t collision ) { return collision == pod::Geom::NONE ? "none" : collision == pod::Geom::HULL ? "hull" : "mesh"; }
	uint8_t collisionOf( const uf::stl::string& name ) { return name == "none" ? pod::Geom::NONE : name == "hull" ? pod::Geom::HULL : pod::Geom::MESH; }
}

uint32_t uf::geom::add( pod::Geom& geom, pod::Geom::Object&& object ) {
	object.id = geom.next++;
	geom.objects.emplace_back( std::move( object ) );
	return geom.objects.back().id;
}
pod::Geom::Object* uf::geom::find( pod::Geom& geom, uint32_t id ) {
	for ( auto& object : geom.objects ) if ( object.id == id ) return &object;
	return NULL;
}

// header, the next ID, then each object: its ID, name, transform, body, region, mesh (uf::polymesh's bytes)
void uf::geom::toStream( const pod::Geom& geom, uf::stl::writer& w ) {
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	w.varint( geom.next );
	w.varint( geom.objects.size() );
	for ( const auto& object : geom.objects ) {
		w.varint( object.id );
		w.string( object.name );
		const auto& t = object.transform;
		for ( const float value : { t.position.x, t.position.y, t.position.z, t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w, t.scale.x, t.scale.y, t.scale.z } ) w.f32( value );
		w.u8( object.collision );
		w.string( object.region );
		for ( int i = 0; i < 4; ++i ) w.f32( object.color[i] );
		uf::polymesh::toStream( object.mesh, w );
	}
}
bool uf::geom::fromStream( uf::stl::reader& r, pod::Geom& geom ) {
	geom = {};
	if ( r.u32() != ::MAGIC || !r.ok() ) return false;
	const uint16_t version = r.u16();
	if ( version > ::VERSION ) return false; // (a newer build's)
	r.u16();
	geom.next = (uint32_t) r.varint();
	const uint64_t count = r.varint();
	if ( !r.ok() || count > r.remaining() ) return false;
	for ( uint64_t i = 0; i < count; ++i ) {
		auto& object = geom.objects.emplace_back();
		object.id = (uint32_t) r.varint();
		object.name = r.string();
		float t[10];
		for ( auto& value : t ) value = r.f32();
		object.transform.position = { t[0], t[1], t[2] };
		object.transform.orientation = { t[3], t[4], t[5], t[6] };
		object.transform.scale = { t[7], t[8], t[9] };
		object.collision = r.u8();
		object.region = r.string();
		if ( version >= 2 ) for ( int i = 0; i < 4; ++i ) object.color[i] = r.f32();
		if ( !r.ok() || !uf::polymesh::fromStream( r, object.mesh ) ) return false;
		geom.next = std::max( geom.next, object.id + 1 );
	}
	return r.ok();
}
ext::json::Value uf::geom::encode( const pod::Geom& geom ) {
	ext::json::Value json;
	json["next"] = geom.next;
	const auto numbers = []( std::initializer_list<float> values ) { ext::json::Value array = ext::json::array(); for ( const auto v : values ) array.emplace_back( v ); return array; };
	for ( const auto& object : geom.objects ) {
		ext::json::Value said;
		said["id"] = object.id;
		if ( !object.name.empty() ) said["name"] = object.name;
		const auto& t = object.transform;
		said["position"] = numbers( { t.position.x, t.position.y, t.position.z } );
		said["orientation"] = numbers( { t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w } );
		said["scale"] = numbers( { t.scale.x, t.scale.y, t.scale.z } );
		said["collision"] = ::collisionName( object.collision );
		if ( !object.region.empty() ) said["region"] = object.region;
		if ( object.color != pod::Vector4f{ 1, 1, 1, 1 } ) said["color"] = numbers( { object.color.x, object.color.y, object.color.z, object.color.w } );
		said["mesh"] = uf::polymesh::encode( object.mesh );
		json["objects"].emplace_back( said );
	}
	return json;
}
bool uf::geom::decode( const ext::json::Value& json, pod::Geom& geom ) {
	geom = {};
	if ( !json.is_object() ) return false;
	if ( json.contains( "next" ) ) geom.next = json["next"].as<uint32_t>( 1 );
	if ( !json.contains( "objects" ) || !json["objects"].is_array() ) return true;
	const auto number = []( const ext::json::Value& array, size_t at, float fallback ) { return array.is_array() && at < array.size() ? array[at].as<float>( fallback ) : fallback; };
	for ( size_t i = 0; i < json["objects"].size(); ++i ) {
		const auto& said = json["objects"][i];
		if ( !said.is_object() ) return false;
		auto& object = geom.objects.emplace_back();
		object.id = said.contains( "id" ) ? said["id"].as<uint32_t>( 0 ) : 0;
		if ( said.contains( "name" ) ) object.name = said["name"].as<uf::stl::string>( "" );
		auto& t = object.transform;
		if ( said.contains( "position" ) ) t.position = { number( said["position"], 0, 0 ), number( said["position"], 1, 0 ), number( said["position"], 2, 0 ) };
		if ( said.contains( "orientation" ) ) t.orientation = { number( said["orientation"], 0, 0 ), number( said["orientation"], 1, 0 ), number( said["orientation"], 2, 0 ), number( said["orientation"], 3, 1 ) };
		if ( said.contains( "scale" ) ) t.scale = { number( said["scale"], 0, 1 ), number( said["scale"], 1, 1 ), number( said["scale"], 2, 1 ) };
		if ( said.contains( "collision" ) ) object.collision = ::collisionOf( said["collision"].as<uf::stl::string>( "mesh" ) );
		if ( said.contains( "region" ) ) object.region = said["region"].as<uf::stl::string>( "" );
		if ( said.contains( "color" ) ) object.color = uf::vector::decode( said["color"], pod::Vector4f{ 1, 1, 1, 1 } );
		if ( said.contains( "mesh" ) && !uf::polymesh::decode( said["mesh"], object.mesh ) ) return false;
	}
	// (one said by hand with no ID, or one taken: the next free)
	for ( auto& object : geom.objects ) geom.next = std::max( geom.next, object.id + 1 );
	for ( size_t i = 0; i < geom.objects.size(); ++i ) {
		auto& object = geom.objects[i];
		bool taken = object.id == 0;
		for ( size_t j = 0; j < i && !taken; ++j ) taken = geom.objects[j].id == object.id;
		if ( taken ) object.id = geom.next++;
	}
	return true;
}
namespace {
	std::mutex holding;
	uf::stl::unordered_map<uf::stl::string, pod::Geom> holds;
	uf::stl::string heldKey( const uf::stl::string& filename ) { const auto layout = uf::vfs::layoutOf( filename ); return layout.empty() ? uf::io::normalize( filename ) : layout; }
}
void uf::geom::hold( const uf::stl::string& filename, const pod::Geom* geom ) {
	std::lock_guard<std::mutex> lock( ::holding );
	if ( geom ) ::holds[::heldKey( filename )] = *geom;
	else ::holds.erase( ::heldKey( filename ) );
}
bool uf::geom::held( const uf::stl::string& filename ) {
	std::lock_guard<std::mutex> lock( ::holding );
	return ::holds.count( ::heldKey( filename ) ) > 0;
}
bool uf::geom::read( const uf::stl::string& filename, pod::Geom& geom ) {
	{
		std::lock_guard<std::mutex> lock( ::holding );
		if ( auto it = ::holds.find( ::heldKey( filename ) ); it != ::holds.end() ) { geom = it->second; return true; }
	}
	uf::stl::vector<uint8_t> bytes;
	if ( !uf::vfs::read( filename, bytes ) || bytes.empty() ) return false;
	uf::stl::reader r( bytes.data(), bytes.size() );
	if ( bytes.size() >= 4 && *r.peek<uint32_t>() == ::MAGIC ) return uf::geom::fromStream( r, geom );
	ext::json::Value json;
	ext::json::decode( json, bytes );
	return uf::geom::decode( json, geom );
}
bool uf::geom::write( const uf::stl::string& filename, const pod::Geom& geom, bool json ) {
	if ( json ) {
		const auto text = ext::json::encode( uf::geom::encode( geom ), ext::json::EncodingSettings{ .pretty = true } );
		return uf::vfs::write( filename, text.data(), text.size() ) == text.size();
	}
	uf::stl::writer w;
	uf::geom::toStream( geom, w );
	return uf::vfs::write( filename, w.data().data(), w.data().size() ) == w.data().size();
}

void uf::geom::load( pod::Graph& graph, const uf::stl::string& filename ) {
	uf::graph::preprocess( graph, filename );
	auto& storage = uf::graph::getStorage( graph );
	pod::Geom geom;
	if ( !uf::geom::read( filename, geom ) ) { UF_MSG_ERROR( "{} is not a .geom (or not read)", filename ); return; }
	if ( uf::geom::held( filename ) ) uf::graph::saidOf( graph )["lights"]["lightmap"] = false; // (its lightmaps are of what was saved)
	const uf::stl::string root = uf::io::directory( filename ), key = ( !graph.settings.key.empty() ? graph.settings.key : filename ) + "/";

	// a material asset by its path: one material of the graph each, whoever names it (none, or one not read: a plain one)
	uf::stl::unordered_map<uf::stl::string, int32_t> materials;
	const auto materialOf = [&]( const uf::stl::string& said ) -> int32_t {
		if ( auto it = materials.find( said ); it != materials.end() ) return it->second;
		pod::Material material;
		material.colorBase = { 1, 1, 1, 1 }; // (a plain one: white and solid, as a bare image's is; a material's own default is none at all, drawn as nothing)
		material.modeAlpha = pod::Material::AlphaMode::OPAQUE;
		uf::stl::string name = key + ( said.empty() ? "default" : said );
		if ( !said.empty() ) {
			const auto path = uf::io::resolveURI( said, root );
			if ( uf::graph::linkMaterial( graph, path, material ) ) name = path;
			else UF_MSG_WARNING( "{}: material {} is not read", filename, said );
		}
		const int32_t index = (int32_t) graph.materials.size();
		graph.materials.emplace_back( name );
		storage.materials[name] = material;
		return materials[said] = index;
	};

	pod::PolyMesh::Triangles triangles;
	for ( const auto& object : geom.objects ) {
		const int32_t index = (int32_t) graph.nodes.size();
		auto& node = graph.nodes.emplace_back();
		node.index = index;
		node.name = object.name.empty() ? FMT_FORMAT( "geom{}", object.id ) : object.name;
		node.mesh = -1;
		node.transform.position = object.transform.position;
		node.transform.orientation = object.transform.orientation;
		node.transform.scale = object.transform.scale;
		uf::graph::saidOf( graph, node )["id"] = object.id;
		if ( object.color != pod::Vector4f{ 1, 1, 1, 1 } ) for ( int i = 0; i < 4; ++i ) uf::graph::saidOf( graph, node )["color"][i] = object.color[i]; // (its object's colour: uf::graph::process)
		if ( object.collision == pod::Geom::MESH ) {
			uf::graph::saidOf( graph, node )["physics"]["type"] = "mesh";
			uf::graph::saidOf( graph, node )["physics"]["static"] = true;
			uf::graph::saidOf( graph, node )["physics"]["mass"] = 0;
		} else if ( object.collision == pod::Geom::HULL ) uf::graph::saidOf( graph, node )["physics"]["type"] = "hull";
		graph.root.children.emplace_back( index );

		// a draw each material its faces have
		uf::polymesh::triangulate( object.mesh, triangles );
		if ( triangles.indices.empty() ) continue;
		uf::stl::vector<Meshlet> meshlets;
		for ( const auto& part : triangles.parts ) {
			auto& meshlet = meshlets.emplace_back();
			uf::stl::unordered_map<uint32_t, uint32_t> corners;
			for ( uint32_t i = part.first; i < part.first + part.count; ++i ) {
				const uint32_t corner = triangles.indices[i];
				auto [ it, added ] = corners.emplace( corner, (uint32_t) meshlet.vertices.size() );
				if ( added ) {
					const auto& from = triangles.vertices[corner];
					auto& vertex = meshlet.vertices.emplace_back();
					vertex.position = from.position;
					vertex.normal = from.normal;
					vertex.uv = from.uv;
					vertex.color.w = (uint8_t) std::lround( std::clamp( from.paint, 0.0f, 1.0f ) * 255.0f ); // (its paint: how far toward its blend textures)
				}
				meshlet.indices.emplace_back( it->second );
			}
			const auto& names = object.mesh.materials;
			meshlet.primitive.instance.materialID = (uint32_t) materialOf( part.material >= 0 && part.material < (int32_t) names.size() ? names[part.material] : uf::stl::string() );
			meshlet.primitive.instance.lightmapID = -1;
			meshlet.primitive.instance.primitiveID = (uint32_t) meshlets.size() - 1;
			meshlet.primitive.drawCommand.indices = meshlet.indices.size();
			meshlet.primitive.drawCommand.vertices = meshlet.vertices.size();
			auto& bounds = meshlet.primitive.instance.bounds;
			bounds = uf::mesh::bounds( meshlet.vertices );
			bounds.center = ( bounds.max + bounds.min ) * 0.5f;
			bounds.extent = uf::vector::abs( bounds.max - bounds.min ) * 0.5f;
			uf::mesh::tangents( meshlet.vertices, meshlet.indices );
		}
		const auto name = key + node.name + FMT_FORMAT( "_{}", object.id );
		graph.meshes.emplace_back( name );
		graph.primitives.emplace_back( name );
		storage.meshes[name].compile( meshlets, storage.primitives[name] );
		node.mesh = (int32_t) graph.meshes.size() - 1;
	}
	uf::asset::processIO( graph.streams.queue, false, true ); // (its materials' images: read as a graph's are, queued by uf::graph::linkMaterial)
	// (its lightmaps laid out: it has no STs of its own, so all of its meshes, unless what loads it says none; the stock "meshes", those tagged, is all of them)
	if ( graph.importer.unwrap != pod::Graph::Importer::NONE ) graph.importer.unwrap = pod::Graph::Importer::ALL;
	uf::graph::postprocess( graph );
}

// read as a graph by uf::graph::load and the asset system (not on the Dreamcast: it reads what was exported of it)
#if !UF_ENV_DREAMCAST
static uf::StaticInitialization geomGraphReader( []{
	uf::graph::registerReader( { "geom" }, uf::geom::load );
	uf::graph::keepSource( { "geom" } );
} );
#endif
