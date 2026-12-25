#include <limen/engine/mapper/geom.h>
#include <limen/engine/asset/asset.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cmath>
#include <mutex>

namespace {
	constexpr uint32_t MAGIC = 0x45474655; // "UFGE"
	constexpr uint16_t VERSION = 2; // 1 had no colour
	typedef limen::Meshlet_T<limen::graph::mesh::Skinned, uint32_t> Meshlet;

	const char* collisionName( uint8_t collision ) { return collision == pod::Geom::NONE ? "none" : collision == pod::Geom::HULL ? "hull" : "mesh"; }
	uint8_t collisionOf( const limen::stl::string& name ) { return name == "none" ? pod::Geom::NONE : name == "hull" ? pod::Geom::HULL : pod::Geom::MESH; }
}

uint32_t limen::geom::add( pod::Geom& geom, pod::Geom::Object&& object ) {
	object.id = geom.next++;
	geom.objects.emplace_back( std::move( object ) );
	return geom.objects.back().id;
}
pod::Geom::Object* limen::geom::find( pod::Geom& geom, uint32_t id ) {
	for ( auto& object : geom.objects ) if ( object.id == id ) return &object;
	return NULL;
}

// header, the next ID, then each object: ID, name, transform, body, region, mesh as limen::polymesh bytes
void limen::geom::toStream( const pod::Geom& geom, limen::stl::writer& w ) {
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
		limen::polymesh::toStream( object.mesh, w );
	}
}
bool limen::geom::fromStream( limen::stl::reader& r, pod::Geom& geom ) {
	geom = {};
	if ( r.u32() != ::MAGIC || !r.ok() ) return false;
	const uint16_t version = r.u16();
	if ( version > ::VERSION ) return false; // a newer build's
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
		if ( !r.ok() || !limen::polymesh::fromStream( r, object.mesh ) ) return false;
		geom.next = std::max( geom.next, object.id + 1 );
	}
	return r.ok();
}
ext::json::Value limen::geom::encode( const pod::Geom& geom ) {
	ext::json::Value json;
	json["next"] = geom.next;
	const auto numbers = []( std::initializer_list<float> values ) { ext::json::Value array = ext::json::array(); for ( const auto v : values ) array.emplace_back( v ); return array; };
	for ( const auto& object : geom.objects ) {
		ext::json::Value entry;
		entry["id"] = object.id;
		if ( !object.name.empty() ) entry["name"] = object.name;
		const auto& t = object.transform;
		entry["position"] = numbers( { t.position.x, t.position.y, t.position.z } );
		entry["orientation"] = numbers( { t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w } );
		entry["scale"] = numbers( { t.scale.x, t.scale.y, t.scale.z } );
		entry["collision"] = ::collisionName( object.collision );
		if ( !object.region.empty() ) entry["region"] = object.region;
		if ( object.color != pod::Vector4f{ 1, 1, 1, 1 } ) entry["color"] = numbers( { object.color.x, object.color.y, object.color.z, object.color.w } );
		entry["mesh"] = limen::polymesh::encode( object.mesh );
		json["objects"].emplace_back( entry );
	}
	return json;
}
bool limen::geom::decode( const ext::json::Value& json, pod::Geom& geom ) {
	geom = {};
	if ( !json.is_object() ) return false;
	if ( json.contains( "next" ) ) geom.next = json["next"].as<uint32_t>( 1 );
	if ( !json.contains( "objects" ) || !json["objects"].is_array() ) return true;
	const auto number = []( const ext::json::Value& array, size_t at, float fallback ) { return array.is_array() && at < array.size() ? array[at].as<float>( fallback ) : fallback; };
	for ( size_t i = 0; i < json["objects"].size(); ++i ) {
		const auto& entry = json["objects"][i];
		if ( !entry.is_object() ) return false;
		auto& object = geom.objects.emplace_back();
		object.id = entry.contains( "id" ) ? entry["id"].as<uint32_t>( 0 ) : 0;
		if ( entry.contains( "name" ) ) object.name = entry["name"].as<limen::stl::string>( "" );
		auto& t = object.transform;
		if ( entry.contains( "position" ) ) t.position = { number( entry["position"], 0, 0 ), number( entry["position"], 1, 0 ), number( entry["position"], 2, 0 ) };
		if ( entry.contains( "orientation" ) ) t.orientation = { number( entry["orientation"], 0, 0 ), number( entry["orientation"], 1, 0 ), number( entry["orientation"], 2, 0 ), number( entry["orientation"], 3, 1 ) };
		if ( entry.contains( "scale" ) ) t.scale = { number( entry["scale"], 0, 1 ), number( entry["scale"], 1, 1 ), number( entry["scale"], 2, 1 ) };
		if ( entry.contains( "collision" ) ) object.collision = ::collisionOf( entry["collision"].as<limen::stl::string>( "mesh" ) );
		if ( entry.contains( "region" ) ) object.region = entry["region"].as<limen::stl::string>( "" );
		if ( entry.contains( "color" ) ) object.color = limen::vector::decode( entry["color"], pod::Vector4f{ 1, 1, 1, 1 } );
		if ( entry.contains( "mesh" ) && !limen::polymesh::decode( entry["mesh"], object.mesh ) ) return false;
	}
	// a hand-written object without an ID or with a taken one gets the next free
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
	limen::stl::unordered_map<limen::stl::string, pod::Geom> holds;
	limen::stl::string heldKey( const limen::stl::string& filename ) { const auto layout = limen::vfs::layoutOf( filename ); return layout.empty() ? limen::io::normalize( filename ) : layout; }
}
void limen::geom::hold( const limen::stl::string& filename, const pod::Geom* geom ) {
	std::lock_guard<std::mutex> lock( ::holding );
	if ( geom ) ::holds[::heldKey( filename )] = *geom;
	else ::holds.erase( ::heldKey( filename ) );
}
bool limen::geom::held( const limen::stl::string& filename ) {
	std::lock_guard<std::mutex> lock( ::holding );
	return ::holds.count( ::heldKey( filename ) ) > 0;
}
bool limen::geom::read( const limen::stl::string& filename, pod::Geom& geom ) {
	{
		std::lock_guard<std::mutex> lock( ::holding );
		if ( auto it = ::holds.find( ::heldKey( filename ) ); it != ::holds.end() ) { geom = it->second; return true; }
	}
	limen::stl::vector<uint8_t> bytes;
	if ( !limen::vfs::read( filename, bytes ) || bytes.empty() ) return false;
	limen::stl::reader r( bytes.data(), bytes.size() );
	if ( bytes.size() >= 4 && *r.peek<uint32_t>() == ::MAGIC ) return limen::geom::fromStream( r, geom );
	ext::json::Value json;
	ext::json::decode( json, bytes );
	return limen::geom::decode( json, geom );
}
bool limen::geom::write( const limen::stl::string& filename, const pod::Geom& geom, bool json ) {
	if ( json ) {
		const auto text = ext::json::encode( limen::geom::encode( geom ), ext::json::EncodingSettings{ .pretty = true } );
		return limen::vfs::write( filename, text.data(), text.size() ) == text.size();
	}
	limen::stl::writer w;
	limen::geom::toStream( geom, w );
	return limen::vfs::write( filename, w.data().data(), w.data().size() ) == w.data().size();
}

void limen::geom::load( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	limen::graph::preprocess( import, filename );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	pod::Geom geom;
	if ( !limen::geom::read( filename, geom ) ) { LIMEN_MSG_ERROR( "{} is not a .geom (or not read)", filename ); return; }
	const bool held = limen::geom::held( filename );
	if ( held ) limen::graph::builderOf( import ).set( "graph.lights.lightmap", limen::property::Toggle::OFF ); // its lightmaps belong to the saved file
	const limen::stl::string root = limen::io::directory( filename ), key = ( !import.model->key.empty() ? import.model->key : filename ) + "/";

	// one graph material per material asset path, shared by every user; a plain one when unnamed or unreadable
	limen::stl::unordered_map<limen::stl::string, int32_t> materials;
	const auto materialOf = [&]( const limen::stl::string& asset ) -> int32_t {
		if ( auto it = materials.find( asset ); it != materials.end() ) return it->second;
		pod::Material material;
		material.colorBase = { 1, 1, 1, 1 }; // plain white and opaque; a material's own default draws nothing
		material.modeAlpha = pod::Material::AlphaMode::OPAQUE;
		limen::stl::string name = key + ( asset.empty() ? "default" : asset );
		if ( !asset.empty() ) {
			const auto path = limen::io::resolveURI( asset, root );
			if ( limen::graph::linkMaterial( import, path, material ) ) name = path;
			else LIMEN_MSG_WARNING( "{}: material {} is not read", filename, asset );
		}
		const int32_t index = (int32_t) model.materials.size();
		model.materials.emplace_back( name );
		resources.materials[name] = material;
		return materials[asset] = index;
	};

	pod::PolyMesh::Triangles triangles;
	for ( const auto& object : geom.objects ) {
		const int32_t index = (int32_t) model.nodes.size();
		auto& node = model.nodes.emplace_back();
		node.mesh = -1;
		auto& builder = limen::graph::builderOf( import, node );
		builder.name( object.name.empty() ? FMT_FORMAT( "geom{}", object.id ) : object.name ).position( object.transform.position ).orientation( object.transform.orientation ).scale( object.transform.scale );
		builder.id( { limen::description::Id::SOURCE, object.id } );
		if ( object.color != pod::Vector4f{ 1, 1, 1, 1 } ) builder.set( "color", object.color );
		if ( object.collision == pod::Geom::MESH ) builder.set( "physics.type", limen::stl::string( "mesh" ) ).set( "physics.category", limen::stl::string( "static" ) ).set( "physics.mass", 0.0f );
		else if ( object.collision == pod::Geom::HULL ) builder.set( "physics.type", limen::stl::string( "hull" ) );
		model.root.children.emplace_back( index );

		// a draw each material its faces have
		limen::polymesh::triangulate( object.mesh, triangles );
		if ( triangles.indices.empty() ) continue;
		limen::stl::vector<Meshlet> meshlets;
		for ( const auto& part : triangles.parts ) {
			auto& meshlet = meshlets.emplace_back();
			limen::stl::unordered_map<uint32_t, uint32_t> corners;
			for ( uint32_t i = part.first; i < part.first + part.count; ++i ) {
				const uint32_t corner = triangles.indices[i];
				auto [ it, added ] = corners.emplace( corner, (uint32_t) meshlet.vertices.size() );
				if ( added ) {
					const auto& from = triangles.vertices[corner];
					auto& vertex = meshlet.vertices.emplace_back();
					vertex.position = from.position;
					vertex.normal = from.normal;
					vertex.uv = from.uv;
					vertex.color.w = (uint8_t) std::lround( std::clamp( from.paint, 0.0f, 1.0f ) * 255.0f ); // paint: the blend toward its second textures
				}
				meshlet.indices.emplace_back( it->second );
			}
			const auto& names = object.mesh.materials;
			meshlet.primitive.instance.materialID = (uint32_t) materialOf( part.material >= 0 && part.material < (int32_t) names.size() ? names[part.material] : limen::stl::string() );
			meshlet.primitive.instance.lightmapID = -1;
			meshlet.primitive.instance.primitiveID = (uint32_t) meshlets.size() - 1;
			meshlet.primitive.drawCommand.indices = meshlet.indices.size();
			meshlet.primitive.drawCommand.vertices = meshlet.vertices.size();
			auto& bounds = meshlet.primitive.instance.bounds;
			bounds = limen::mesh::bounds( meshlet.vertices );
			bounds.center = ( bounds.max + bounds.min ) * 0.5f;
			bounds.extent = limen::vector::abs( bounds.max - bounds.min ) * 0.5f;
			limen::mesh::tangents( meshlet.vertices, meshlet.indices );
		}
		const auto name = key + limen::graph::nameOf( import, index ) + FMT_FORMAT( "_{}", object.id );
		model.meshes.emplace_back( name );
		resources.meshes[name].compile( meshlets, resources.primitives[name] );
		node.mesh = (int32_t) model.meshes.size() - 1;
	}
	limen::asset::processIO( import.reads, false, true ); // material images queued by limen::graph::linkMaterial
	// no STs of its own: unwrap every mesh unless the loader sets none; the stock "meshes" means all of them here. Held, it has no lightmaps to
	// unwrap for, and the unwrap is most of what each of the editor's edits costs
	if ( held ) import.importer.unwrap = limen::graph::Importer::NONE;
	else if ( import.importer.unwrap != limen::graph::Importer::NONE ) {
		import.importer.unwrap = limen::graph::Importer::ALL;
		limen::graph::builderOf( import ).set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::ALL ); // (said, so its export reads back the same)
	}
	limen::graph::postprocess( import );
}

// read as a graph by limen::graph::load and the asset system; the Dreamcast reads its export instead
#if !LIMEN_ENV_DREAMCAST
static limen::init::Registration geomGraphReader( []{
	limen::graph::registerReader( { "geom" }, limen::geom::load );
} );
#endif
