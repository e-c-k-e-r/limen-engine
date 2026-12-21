#include <uf/engine/procgen/shapes.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cmath>

// a graph of shapes said in JSON (*.shapes): boxes, ramps, stairs, planes and spheres, each a node with its body (`physics`, as an entity's) and a material (a colour, a texture, how its alpha is)
// a file that is lightmapped (`lightmap`) has each face its own place in one lightmap, packed by the reader itself: the same st wherever it is read (no unwrap on the Dreamcast); faces are cut into pieces of `tessellate` metres or less
namespace {
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;
	typedef pod::Vector3f V;

	// a face: a to b along its texture's u, a to d along its v, counter-clockwise seen from outside (a triangle has c == d)
	struct Quad { V a, b, c, d; pod::Vector4ub color; bool smooth = false; }; // (smooth: its normals are its corners' from the middle, a sphere's)
	struct Part { size_t node = 0; int32_t material = -1; float tile = 1.0f; uf::stl::vector<Quad> quads; uf::stl::vector<pod::Vector4f> st; uf::stl::vector<uint32_t> cell; }; // (cell: each quad's, see `grid`)

	float length( const V& v ) { return std::sqrt( uf::vector::dot( v, v ) ); }
	pod::Vector4ub colourOf( const ext::json::Value& json ) {
		if ( !json.is_array() ) return { 255, 255, 255, 255 };
		pod::Vector4ub c = { 255, 255, 255, 255 };
		for ( size_t i = 0; i < 4 && i < json.size(); ++i ) c[i] = (uint8_t) std::clamp( json[i].as<float>( 1.0f ) * 255.0f + 0.5f, 0.0f, 255.0f );
		return c;
	}
	void box( uf::stl::vector<Quad>& out, const V& lo, const V& hi, pod::Vector4ub colour, bool bottom = true ) {
		out.push_back( { { lo.x, hi.y, hi.z }, { hi.x, hi.y, hi.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z }, colour } ); // up
		out.push_back( { { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z }, colour } ); // +z
		out.push_back( { { hi.x, lo.y, lo.z }, { lo.x, lo.y, lo.z }, { lo.x, hi.y, lo.z }, { hi.x, hi.y, lo.z }, colour } ); // -z
		out.push_back( { { hi.x, lo.y, hi.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, hi.y, hi.z }, colour } ); // +x
		out.push_back( { { lo.x, lo.y, lo.z }, { lo.x, lo.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, hi.y, lo.z }, colour } ); // -x
		if ( bottom ) out.push_back( { { lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, lo.y, hi.z }, { lo.x, lo.y, hi.z }, colour } );
	}
	// what a node's shape is made of, about its own origin (the middle of its box)
	void shape( ext::json::Value& json, uf::stl::vector<Quad>& out, pod::Vector4ub colour ) { // (not const: a missing key asserts on a const one)
		if ( json["box"].is_array() ) {
			const V h = uf::vector::decode( json["box"], V{ 1, 1, 1 } ) * 0.5f;
			box( out, -h, h, colour );
		} else if ( json["plane"].is_array() ) { // facing up
			const float w = json["plane"][0].as<float>( 1.0f ) * 0.5f, d = json["plane"][1].as<float>( 1.0f ) * 0.5f;
			out.push_back( { { -w, 0, d }, { w, 0, d }, { w, 0, -d }, { -w, 0, -d }, colour } );
		} else if ( json["ramp"].is_array() ) { // rising to -z: its high end there
			const V h = uf::vector::decode( json["ramp"], V{ 1, 1, 1 } ) * 0.5f;
			out.push_back( { { -h.x, -h.y, h.z }, { h.x, -h.y, h.z }, { h.x, h.y, -h.z }, { -h.x, h.y, -h.z }, colour } ); // the slope
			out.push_back( { { h.x, -h.y, -h.z }, { -h.x, -h.y, -h.z }, { -h.x, h.y, -h.z }, { h.x, h.y, -h.z }, colour } ); // its back
			out.push_back( { { -h.x, -h.y, -h.z }, { h.x, -h.y, -h.z }, { h.x, -h.y, h.z }, { -h.x, -h.y, h.z }, colour } ); // under
			out.push_back( { { h.x, -h.y, h.z }, { h.x, -h.y, -h.z }, { h.x, h.y, -h.z }, { h.x, h.y, -h.z }, colour } ); // +x side
			out.push_back( { { -h.x, -h.y, -h.z }, { -h.x, -h.y, h.z }, { -h.x, h.y, -h.z }, { -h.x, h.y, -h.z }, colour } ); // -x side
		} else if ( json["stairs"].is_array() ) { // [ w, h, d, steps ]: rising to -z
			const V h = uf::vector::decode( json["stairs"], V{ 1, 1, 1 } ) * 0.5f;
			const int32_t steps = std::max<int32_t>( 1, json["stairs"][3].as<int32_t>( 4 ) );
			for ( int32_t i = 0; i < steps; ++i ) {
				const float z1 = h.z - 2.0f * h.z * i / steps, z0 = h.z - 2.0f * h.z * ( i + 1 ) / steps, top = -h.y + 2.0f * h.y * ( i + 1 ) / steps;
				box( out, { -h.x, -h.y, z0 }, { h.x, top, z1 }, colour, false );
			}
		} else if ( json["sphere"].is_number() ) {
			const float r = json["sphere"].as<float>( 0.5f );
			const int32_t rings = std::max<int32_t>( 3, json["segments"].as<int32_t>( 8 ) ), sides = rings * 2;
			auto at = [&]( int32_t i, int32_t j ) {
				const float t = 3.14159265f * i / rings, p = 6.28318531f * j / sides;
				return V{ r * std::sin( t ) * std::cos( p ), r * std::cos( t ), r * std::sin( t ) * std::sin( p ) };
			};
			// (a row's quads, the top's a triangle: c and d are the pole)
			for ( int32_t i = 0; i < rings; ++i ) for ( int32_t j = 0; j < sides; ++j ) out.push_back( { at( i + 1, j + 1 ), at( i + 1, j ), at( i, j ), at( i, j + 1 ), colour, true } );
		}
	}

	// each face its own rectangle of its cell's lightmap, as big as it is at `density` texels a metre (a texel round it), packed in rows; smaller all round
	// until they fit, each cell on its own
	void pack( uf::stl::vector<Part>& parts, uint32_t size, float density, uint32_t cells );
	void packCell( uf::stl::vector<Part>& parts, uint32_t size, float density, uint32_t cell ) {
		struct Slot { size_t part, quad; uint32_t w, h; };
		uf::stl::vector<Slot> slots;
		for ( ; density > 0.25f; density *= 0.8f ) {
			slots.clear();
			for ( size_t p = 0; p < parts.size(); ++p ) for ( size_t q = 0; q < parts[p].quads.size(); ++q ) {
				if ( parts[p].cell[q] != cell ) continue;
				const auto& f = parts[p].quads[q];
				const uint32_t w = (uint32_t) std::ceil( std::max( length( f.b - f.a ), length( f.c - f.d ) ) * density ) + 2;
				const uint32_t h = (uint32_t) std::ceil( std::max( length( f.d - f.a ), length( f.c - f.b ) ) * density ) + 2;
				slots.push_back( { p, q, std::max<uint32_t>( w, 3 ), std::max<uint32_t>( h, 3 ) } );
			}
			std::stable_sort( slots.begin(), slots.end(), []( const Slot& a, const Slot& b ) { return a.h > b.h; } );
			uint32_t x = 0, y = 0, row = 0;
			bool fits = true;
			for ( auto& slot : slots ) {
				if ( x + slot.w > size ) { x = 0; y += row; row = 0; }
				if ( slot.w > size || y + slot.h > size ) { fits = false; break; }
				// (inside its texel of padding)
				parts[slot.part].st[slot.quad] = { ( x + 1.0f ) / size, ( y + 1.0f ) / size, ( x + slot.w - 1.0f ) / size, ( y + slot.h - 1.0f ) / size };
				x += slot.w; row = std::max( row, slot.h );
			}
			if ( fits ) return;
		}
		UF_MSG_WARNING( "shapes: the faces of cell {} do not fit a lightmap of {}", cell, size );
	}
	void pack( uf::stl::vector<Part>& parts, uint32_t size, float density, uint32_t cells ) {
		for ( auto& part : parts ) part.st.assign( part.quads.size(), {} );
		for ( uint32_t cell = 0; cell < cells; ++cell ) ::packCell( parts, size, density, cell );
	}

	// a texture: a file's (read through the asset system: the PC makes its dtex, the Dreamcast reads that), or made here: `{ "checker": cells, "size": pixels, "colors": [ a, b ] }`,
	// named as a file beside the shapes (`<file>#<material>.png`) so it is made into the cache as a file is, which what draws the Dreamcast's is given
	bool texture( ext::json::Value& json, const uf::stl::string& root, uf::Image& image, const uf::stl::string& file, const uf::stl::string& material ) {
		if ( json.is_string() ) {
			const auto filename = uf::io::resolveURI( json.as<uf::stl::string>(), root );
			uf::stl::string uri = filename;
			if ( !uf::asset::has( uri ) ) { auto payload = uf::asset::resolveToPayload( filename, "" ); uri = uf::asset::load( payload ); }
			if ( uri.empty() ) return false;
			image = uf::asset::get<uf::Image>( uri );
			uf::asset::remove( uri );
			return true;
		}
		if ( json.is_object() && json.contains( "checker" ) ) {
			const uint32_t size = std::max<uint32_t>( 4, json["size"].as<uint32_t>( 64 ) ), cells = std::max<uint32_t>( 1, json["checker"].as<uint32_t>( 8 ) );
			const auto a = colourOf( json["colors"][0] ), b = json["colors"].size() > 1 ? colourOf( json["colors"][1] ) : pod::Vector4ub{ 0, 0, 0, 255 };
			pod::Image::container_t pixels( size * size * 4 );
			for ( uint32_t y = 0; y < size; ++y ) for ( uint32_t x = 0; x < size; ++x ) {
				const auto& c = ( ( x * cells / size ) + ( y * cells / size ) ) % 2 ? b : a;
				for ( int k = 0; k < 4; ++k ) pixels[( y * size + x ) * 4 + k] = c[k];
			}
			image.loadFromBuffer( pixels, { size, size }, 8, 4 );
			const auto name = file + "#" + material + ".png";
			image.setFilename( name );
			uf::asset::convert( image, name, file );
			return true;
		}
		return false;
	}
}

void uf::procgen::loadShapes( uf::graph::ImportContext& graph, const uf::stl::string& filename ) {
	uf::graph::preprocess( graph, filename );
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
	auto& model = uf::graph::ownModel( graph );
	uf::Serializer file;
	if ( !file.readFromFile( filename ) ) return;
	const uf::stl::string root = uf::io::directory( filename ), key = ( !graph.model->key.empty() ? graph.model->key : filename ) + "/";

	// materials, and the textures they have
	uf::stl::unordered_map<uf::stl::string, int32_t> materials;
	ext::json::forEach( file["materials"], [&]( const uf::stl::string& name, ext::json::Value& json ) {
		pod::Material material;
		const auto c = colourOf( json["color"] );
		material.colorBase = { c.x / 255.0f, c.y / 255.0f, c.z / 255.0f, c.w / 255.0f };
		if ( json["emissive"].is_array() ) material.colorEmissive = uf::vector::decode( json["emissive"], pod::Vector4f{} );
		material.factorRoughness = json["roughness"].as<float>( 0.9f );
		material.factorMetallic = json["metallic"].as<float>( 0.0f );
		material.factorAlphaCutoff = json["cutoff"].as<float>( 0.5f );
		const auto alpha = json["alpha"].as<uf::stl::string>( "opaque" );
		material.modeAlpha = alpha == "blend" ? pod::Material::AlphaMode::BLEND : alpha == "mask" ? pod::Material::AlphaMode::MASK : alpha == "additive" ? pod::Material::AlphaMode::ADDITIVE : 0;
		uf::Image image;
		if ( !json["texture"].is_null() && ::texture( json["texture"], root, image, filename, name ) ) {
			const auto imageKey = key + name;
			model.images.emplace_back( imageKey );
			model.textures.emplace_back( imageKey );
			resources.textures[imageKey].index = (int32_t) model.images.size() - 1;
			resources.images[imageKey].data = std::move( image );
			material.indexAlbedo = (int32_t) model.textures.size() - 1;
		}
		materials[name] = (int32_t) model.materials.size();
		model.materials.emplace_back( key + name );
		resources.materials[key + name] = material;
	});

	// the nodes: a shape each (or none: `info_player_start`, a place), at its place and turn
	uf::stl::vector<Part> parts;
	ext::json::forEach( file["nodes"], [&]( ext::json::Value& json ) {
		const size_t nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		auto& builder = uf::graph::builderOf( graph, node );
		node.mesh = -1;
		builder.name( json["name"].as<uf::stl::string>( FMT_FORMAT( "shape{}", nodeID ) ) ).position( uf::vector::decode( json["at"], V{} ) );
		if ( json["turn"].is_number() ) builder.orientation( uf::quaternion::axisAngle<float>( V{ 0, 1, 0 }, json["turn"].as<float>() * 3.14159265f / 180.0f ) ); // degrees about up
		if ( json["physics"].is_object() ) { ext::json::Value keys; keys["physics"] = json["physics"]; builder.keys( keys, filename ); } // (the .shapes file's own)
		model.root.children.emplace_back( (int32_t) nodeID );

		Part part;
		part.node = nodeID;
		const auto name = json["material"].as<uf::stl::string>( "" );
		part.material = materials.count( name ) ? materials[name] : -1;
		part.tile = std::max( 0.01f, json["tile"].as<float>( file["materials"][name]["tile"].as<float>( 1.0f ) ) );
		::shape( json, part.quads, colourOf( json["color"] ) );
		if ( !part.quads.empty() ) parts.emplace_back( std::move( part ) );
	});

	const bool lightmapped = file["lightmap"].is_object();
	const float tessellate = std::max( 0.1f, file["tessellate"].as<float>( 2.0f ) ); // (metres)
	// a grid over it (`grid.size`: cells along x, y and z, the editor's Bake tab's): a face is of the cell its middle is in, which is a lightmap of its own and
	// a draw of its own of each node with faces in it (none: one cell)
	pod::Vector3ui divisions = { 1, 1, 1 };
	uint32_t cells = 1;
	if ( const auto& said = graph.importer.grid.size; said.x || said.y || said.z ) divisions = said;
	divisions = uf::vector::max( divisions, pod::Vector3ui{ 1, 1, 1 } );
	{
		const auto middleOf = [&]( const Part& part, const Quad& f ) {
			const auto transform = uf::graph::localOf( graph, (int32_t) part.node );
			return transform.position + uf::quaternion::rotate( transform.orientation, ( f.a + f.b + f.c + f.d ) * 0.25f );
		};
		V lo = {}, hi = {};
		bool any = false;
		for ( auto& part : parts ) for ( auto& f : part.quads ) { const V at = middleOf( part, f ); lo = any ? uf::vector::min( lo, at ) : at; hi = any ? uf::vector::max( hi, at ) : at; any = true; }
		const V span = uf::vector::max( hi - lo, V{ 1.0e-4f, 1.0e-4f, 1.0e-4f } );
		uf::stl::unordered_map<uint32_t, uint32_t> dense; // (the cells with faces, numbered in order)
		for ( auto& part : parts ) {
			part.cell.resize( part.quads.size() );
			for ( size_t q = 0; q < part.quads.size(); ++q ) {
				const V at = ( middleOf( part, part.quads[q] ) - lo ) / span;
				uint32_t c[3];
				for ( int k = 0; k < 3; ++k ) c[k] = std::min<uint32_t>( divisions[k] - 1, (uint32_t) std::max( 0.0f, at[k] * divisions[k] ) );
				const uint32_t index = c[0] + divisions.x * ( c[1] + divisions.y * c[2] );
				part.cell[q] = dense.emplace( index, (uint32_t) dense.size() ).first->second;
			}
		}
		cells = std::max<uint32_t>( 1, (uint32_t) dense.size() );
	}
	if ( lightmapped ) ::pack( parts, file["lightmap"]["size"].as<uint32_t>( 512 ), file["lightmap"]["density"].as<float>( 8.0f ), cells );

	// a mesh to each node with a shape (a primitive to it in each cell it has faces in)
	for ( auto& part : parts ) {
		uf::stl::vector<Meshlet> meshlets;
		uf::stl::unordered_map<uint32_t, size_t> ofCell;
		for ( size_t q = 0; q < part.quads.size(); ++q ) {
			const auto& f = part.quads[q];
			auto placed = ofCell.find( part.cell[q] );
			if ( placed == ofCell.end() ) { placed = ofCell.emplace( part.cell[q], meshlets.size() ).first; meshlets.emplace_back().primitive.instance.auxID = part.cell[q]; }
			Meshlet& meshlet = meshlets[placed->second];
			const V n = f.smooth ? V{} : uf::vector::normalize( uf::vector::cross( f.b - f.a, f.d - f.a ) );
			const float u = std::max( length( f.b - f.a ), length( f.c - f.d ) ) / part.tile, v = std::max( length( f.d - f.a ), length( f.c - f.b ) ) / part.tile;
			const pod::Vector4f st = lightmapped ? part.st[q] : pod::Vector4f{};
			// cut into pieces no wider than `tessellate` (GLdc clips a big triangle at the near plane badly; lights that move are lit at the corners), a quad's corners bilinear across it
			const bool quad = length( f.b - f.a ) > 1.0e-6f && length( f.c - f.d ) > 1.0e-6f;
			const int32_t nu = quad ? std::max<int32_t>( 1, (int32_t) std::ceil( std::max( length( f.b - f.a ), length( f.c - f.d ) ) / tessellate - 1.0e-4f ) ) : 1;
			const int32_t nv = quad ? std::max<int32_t>( 1, (int32_t) std::ceil( std::max( length( f.d - f.a ), length( f.c - f.b ) ) / tessellate - 1.0e-4f ) ) : 1;
			auto corner = [&]( float x, float y ) { // x along a->b, y along a->d
				uf::graph::mesh::Skinned vertex;
				const V bottom = f.a + ( f.b - f.a ) * x, top = f.d + ( f.c - f.d ) * x;
				vertex.position = bottom + ( top - bottom ) * y;
				vertex.normal = f.smooth ? uf::vector::normalize( vertex.position ) : n;
				vertex.uv = { u * x, v * ( 1.0f - y ) };
				vertex.st = { st.x + ( st.z - st.x ) * x, st.w + ( st.y - st.w ) * y };
				vertex.color = f.color;
				return vertex;
			};
			for ( int32_t i = 0; i < nu; ++i ) for ( int32_t j = 0; j < nv; ++j ) {
				const float x0 = (float) i / nu, x1 = (float) ( i + 1 ) / nu, y0 = (float) j / nv, y1 = (float) ( j + 1 ) / nv;
				const uint32_t first = (uint32_t) meshlet.vertices.size();
				// (a triangle's c is its d: x at the top is all one point)
				meshlet.vertices.emplace_back( corner( x0, y0 ) ); meshlet.vertices.emplace_back( corner( x1, y0 ) );
				meshlet.vertices.emplace_back( corner( x1, y1 ) ); meshlet.vertices.emplace_back( corner( x0, y1 ) );
				// (a corner that is another's makes one triangle of none)
				if ( length( f.b - f.a ) > 1.0e-6f ) for ( uint32_t k : { 0u, 1u, 2u } ) meshlet.indices.emplace_back( first + k );
				if ( length( f.c - f.d ) > 1.0e-6f ) for ( uint32_t k : { 0u, 2u, 3u } ) meshlet.indices.emplace_back( first + k );
			}
		}
		auto& node = model.nodes[part.node];
		const auto name = key + uf::graph::nameOf( graph, (int32_t) part.node ) + FMT_FORMAT( "_{}", part.node );
		for ( size_t m = 0; m < meshlets.size(); ++m ) {
			auto& meshlet = meshlets[m];
			meshlet.primitive.instance.materialID = (uint32_t) std::max<int32_t>( 0, part.material );
			meshlet.primitive.instance.lightmapID = -1;
			// (auxID: its cell's lightmap, lightmap.<cell>.png beside the file)
			meshlet.primitive.instance.primitiveID = (uint32_t) m;
			meshlet.primitive.drawCommand.indices = meshlet.indices.size();
			meshlet.primitive.drawCommand.vertices = meshlet.vertices.size();
			meshlet.primitive.instance.bounds = uf::mesh::bounds( meshlet.vertices );
			meshlet.primitive.instance.bounds.center = ( meshlet.primitive.instance.bounds.max + meshlet.primitive.instance.bounds.min ) * 0.5f;
			meshlet.primitive.instance.bounds.extent = uf::vector::abs( meshlet.primitive.instance.bounds.max - meshlet.primitive.instance.bounds.min ) * 0.5f;
			uf::mesh::tangents( meshlet.vertices, meshlet.indices );
		}
		model.meshes.emplace_back( name );
		model.primitives.emplace_back( name );
		resources.meshes[name].compile( meshlets, resources.primitives[name] );
		node.mesh = (int32_t) model.meshes.size() - 1;
	}

	if ( !lightmapped ) {
		uf::graph::builderOf( graph ).set( "graph.lights.lightmap", uf::property::Toggle::OFF ).set( "graph.baking.enabled", false );
	}
	uf::graph::postprocess( graph );
}
// read as a graph by uf::graph::load and the asset system
static uf::StaticInitialization shapesGraphReader( []{ uf::graph::registerReader( { "shapes" }, uf::procgen::loadShapes ); } );
