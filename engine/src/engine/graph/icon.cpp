// a model's picture drawn on the CPU for the spawn menu's icons, from its triangles and textures loaded into a store of its own
#include <limen/engine/graph/icon.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/math/hash.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

namespace {
	using Triangle = limen::graph::pictures::Triangle;

	// an image's colour at a uv, bilinear, repeating; 8-bit channels: 1 grey, 3 RGB, 4 RGBA
	pod::Vector4f sample( const pod::Image& image, pod::Vector2f uv ) {
		const auto& size = image.size;
		const auto& pixels = image.pixels;
		const size_t channels = image.channels;
		if ( size.x == 0 || size.y == 0 || pixels.empty() || ( channels != 1 && channels != 3 && channels != 4 ) || image.bpp != channels * 8 ) return { 1, 1, 1, 1 };
		uv.x -= std::floor( uv.x ); uv.y -= std::floor( uv.y );
		const float x = uv.x * size.x - 0.5f, y = uv.y * size.y - 0.5f;
		const int x0 = (int) std::floor( x ), y0 = (int) std::floor( y );
		const float fx = x - x0, fy = y - y0;
		const auto at = [&]( int px, int py ) {
			px = ( px % (int) size.x + (int) size.x ) % (int) size.x; py = ( py % (int) size.y + (int) size.y ) % (int) size.y;
			const uint8_t* p = &pixels[( (size_t) py * size.x + px ) * channels];
			if ( channels == 1 ) return pod::Vector4f{ p[0] / 255.0f, p[0] / 255.0f, p[0] / 255.0f, 1.0f };
			return pod::Vector4f{ p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, channels == 4 ? p[3] / 255.0f : 1.0f };
		};
		const auto a = at( x0, y0 ), b = at( x0 + 1, y0 ), c = at( x0, y0 + 1 ), d = at( x0 + 1, y0 + 1 );
		return limen::vector::mix( limen::vector::mix( a, b, fx ), limen::vector::mix( c, d, fx ), fy );
	}
}

pod::Image limen::graph::pictures::draw( const limen::stl::vector<Triangle>& triangles, uint32_t size, const pod::Vector3f& toEye ) {
	const uint32_t fine = size * 2; // drawn at twice the size and halved, for smooth edges
	limen::stl::vector<pod::Vector4f> colour( (size_t) fine * fine, pod::Vector4f{ 0, 0, 0, 0 } );
	limen::stl::vector<float> depth( (size_t) fine * fine, std::numeric_limits<float>::max() );

	// the eye's axes: looking along -toEye, up as near the world's as it can be
	const pod::Vector3f back = limen::vector::normalize( toEye );
	pod::Vector3f right = limen::vector::cross( pod::Vector3f{ 0, 1, 0 }, back );
	if ( limen::vector::dot( right, right ) < 1.0e-6f ) right = { 1, 0, 0 };
	right = limen::vector::normalize( right );
	const pod::Vector3f up = limen::vector::cross( back, right );
	const auto project = [&]( const pod::Vector3f& p ) { return pod::Vector3f{ limen::vector::dot( p, right ), limen::vector::dot( p, up ), -limen::vector::dot( p, back ) }; }; // z: away from the eye

	// framed: its projected bounds fit the square with a margin
	float x0 = std::numeric_limits<float>::max(), y0 = x0, x1 = -x0, y1 = -x0;
	for ( const auto& t : triangles ) for ( const auto& p : t.position ) { const auto q = project( p ); x0 = std::min( x0, q.x ); x1 = std::max( x1, q.x ); y0 = std::min( y0, q.y ); y1 = std::max( y1, q.y ); }
	pod::Image out;
	limen::stl::vector<uint8_t> pixels( (size_t) size * size * 4, 0 );
	if ( triangles.empty() || x1 <= x0 || y1 <= y0 ) { limen::image::load( out, pixels.data(), { size, size }, 8, 4 ); return out; }
	const float span = std::max( x1 - x0, y1 - y0 ) * 1.08f, cx = ( x0 + x1 ) * 0.5f, cy = ( y0 + y1 ) * 0.5f;
	const float scale = fine / span;
	const auto toScreen = [&]( const pod::Vector3f& q ) { return pod::Vector3f{ ( q.x - cx ) * scale + fine * 0.5f, ( cy - q.y ) * scale + fine * 0.5f, q.z }; };

	// a key light from over the eye's left, a little fill
	const pod::Vector3f light = limen::vector::normalize( up * 1.2f + back * 0.8f - right * 0.6f );
	for ( const auto& t : triangles ) {
		pod::Vector3f s[3];
		for ( int i = 0; i < 3; ++i ) s[i] = toScreen( project( t.position[i] ) );
		const float area = ( s[1].x - s[0].x ) * ( s[2].y - s[0].y ) - ( s[2].x - s[0].x ) * ( s[1].y - s[0].y );
		if ( std::fabs( area ) < 1.0e-9f ) continue;
		const int ax = std::max( 0, (int) std::floor( std::min( { s[0].x, s[1].x, s[2].x } ) ) ), bx = std::min( (int) fine - 1, (int) std::ceil( std::max( { s[0].x, s[1].x, s[2].x } ) ) );
		const int ay = std::max( 0, (int) std::floor( std::min( { s[0].y, s[1].y, s[2].y } ) ) ), by = std::min( (int) fine - 1, (int) std::ceil( std::max( { s[0].y, s[1].y, s[2].y } ) ) );
		for ( int py = ay; py <= by; ++py ) for ( int px = ax; px <= bx; ++px ) {
			const float x = px + 0.5f, y = py + 0.5f;
			// weights for either winding: drawn from both sides
			const float w0 = ( ( s[1].x - x ) * ( s[2].y - y ) - ( s[2].x - x ) * ( s[1].y - y ) ) / area;
			const float w1 = ( ( s[2].x - x ) * ( s[0].y - y ) - ( s[0].x - x ) * ( s[2].y - y ) ) / area;
			const float w2 = 1.0f - w0 - w1;
			if ( w0 < 0 || w1 < 0 || w2 < 0 ) continue;
			const float z = s[0].z * w0 + s[1].z * w1 + s[2].z * w2;
			const size_t at = (size_t) py * fine + px;
			if ( z >= depth[at] ) continue;
			pod::Vector4f albedo = t.color;
			if ( t.image ) {
				const pod::Vector2f uv = t.uv[0] * w0 + t.uv[1] * w1 + t.uv[2] * w2;
				albedo = albedo * sample( *t.image, uv );
				if ( t.cutout && albedo.w < 0.5f ) continue;
			}
			pod::Vector3f n = limen::vector::normalize( t.normal[0] * w0 + t.normal[1] * w1 + t.normal[2] * w2 );
			if ( limen::vector::dot( n, n ) < 0.5f ) n = limen::vector::normalize( limen::vector::cross( t.position[1] - t.position[0], t.position[2] - t.position[0] ) );
			if ( limen::vector::dot( n, back ) < 0 ) n = n * -1.0f; // the side facing the eye
			const float shade = 0.4f + 0.75f * std::max( 0.0f, limen::vector::dot( n, light ) );
			depth[at] = z;
			colour[at] = { std::min( 1.0f, albedo.x * shade ), std::min( 1.0f, albedo.y * shade ), std::min( 1.0f, albedo.z * shade ), 1.0f };
		}
	}
	// halved: each pixel the mean of its four, by how much of it is covered
	for ( uint32_t y = 0; y < size; ++y ) for ( uint32_t x = 0; x < size; ++x ) {
		pod::Vector4f sum = {};
		for ( int k = 0; k < 4; ++k ) { const auto& c = colour[(size_t) ( y * 2 + k / 2 ) * fine + x * 2 + k % 2]; sum = sum + pod::Vector4f{ c.x * c.w, c.y * c.w, c.z * c.w, c.w }; }
		uint8_t* p = &pixels[( (size_t) y * size + x ) * 4];
		const float a = sum.w * 0.25f;
		if ( sum.w > 0 ) { p[0] = (uint8_t) std::lround( sum.x / sum.w * 255 ); p[1] = (uint8_t) std::lround( sum.y / sum.w * 255 ); p[2] = (uint8_t) std::lround( sum.z / sum.w * 255 ); }
		p[3] = (uint8_t) std::lround( a * 255 );
	}
	limen::image::load( out, pixels.data(), { size, size }, 8, 4 );
	return out;
}

bool limen::graph::picture( const limen::stl::string& model, pod::Image& out, uint32_t size ) {
	limen::graph::ImportContext import;
	limen::description::Builder overrides;
	overrides.set( "graph.storage.own", true ); // not the scene's: nothing goes to the GPU, and it is freed with the import
	overrides.set( "graph.exporter.enabled", false );
	overrides.set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::NONE );
	overrides.set( "graph.exporter.optimize.enabled", false );
	overrides.set( "graph.baking.enabled", false );
	overrides.set( "graph.stream.enabled", limen::property::Toggle::OFF ); // its meshes read now, to draw from
	overrides.set( "graph.renderer.render", false );
	import.layers = { std::make_shared<const limen::description::Description>( overrides.build() ) };
	limen::graph::load( import, model );
	if ( !import.store ) return false;
	auto& resources = import.store->getComponent<limen::graph::Resources>(); // the import's own store

	limen::stl::vector<Triangle> triangles;
	const auto& graphModel = *import.model;
	for ( size_t index = 0; index < graphModel.nodes.size(); ++index ) {
		const auto& node = graphModel.nodes[index];
		if ( node.mesh < 0 || node.mesh >= (int32_t) graphModel.meshes.size() ) continue;
		auto mesh = resources.meshes.map.find( graphModel.meshes[node.mesh] );
		auto primitives = resources.primitives.map.find( graphModel.meshes[node.mesh] );
		if ( mesh == resources.meshes.map.end() ) continue;
		const pod::Matrix4f place = limen::graph::placeOf( import, (int32_t) index );

		const auto views = mesh->second.makeViews( { "position", "uv", "normal" } );
		for ( size_t v = 0; v < views.size(); ++v ) {
			const auto& view = views[v];
			if ( !view.has( "position" ) || view.index.count < 3 ) continue;
			// its material and albedo image, by graph-local ids: it was never processed
			Triangle base;
			const size_t draw = view.indirectIndex >= 0 ? (size_t) view.indirectIndex : v;
			if ( primitives != resources.primitives.map.end() && draw < primitives->second.size() ) {
				const int32_t materialID = primitives->second[draw].instance.materialID;
				if ( 0 <= materialID && materialID < (int32_t) graphModel.materials.size() ) {
					auto material = resources.materials.map.find( graphModel.materials[materialID] );
					if ( material != resources.materials.map.end() ) {
						base.color = material->second.colorBase;
						base.cutout = material->second.modeAlpha == pod::Material::AlphaMode::MASK || material->second.modeAlpha == pod::Material::AlphaMode::BLEND || material->second.modeAlpha == pod::Material::AlphaMode::ADDITIVE;
						const int32_t texture = material->second.indexAlbedo;
						if ( 0 <= texture && texture < (int32_t) graphModel.textures.size() ) {
							auto found = resources.textures.map.find( graphModel.textures[texture] );
							if ( found != resources.textures.map.end() && 0 <= found->second.index && found->second.index < (int32_t) graphModel.images.size() ) {
								auto image = resources.images.map.find( graphModel.images[found->second.index] );
								if ( image != resources.images.map.end() && !image->second.data.pixels.empty() ) base.image = &image->second.data;
							}
						}
					}
				}
				if ( base.color.w <= 0.0f ) continue; // nodraw
			}
			const auto positions = view["position"];
			const bool uvs = view.has( "uv" ), normals = view.has( "normal" );
			for ( size_t i = 0; i + 2 < view.index.count; i += 3 ) {
				Triangle t = base;
				for ( int k = 0; k < 3; ++k ) {
					const size_t index = limen::mesh::fetchIndex( view, i + k );
					t.position[k] = limen::matrix::multiply( place, limen::mesh::fetchVertex( view, positions, index ) );
					if ( uvs ) t.uv[k] = limen::mesh::fetchVertexAttribute<pod::Vector2f>( view, view["uv"], index );
					if ( normals ) t.normal[k] = limen::matrix::multiply( place, limen::mesh::fetchVertexAttribute<pod::Vector3f>( view, view["normal"], index ), 0.0f );
				}
				triangles.emplace_back( t );
			}
		}
	}
	// from the front left, a little above; a Source model's front is +z here
	out = limen::graph::pictures::draw( triangles, size, { -1.0f, 0.75f, 1.25f } );
	return !triangles.empty();
}

namespace {
	std::mutex iconsMutex;
	limen::stl::unordered_set<limen::stl::string> making, failed;
}
limen::stl::string limen::graph::icon( const limen::stl::string& model, uint32_t size, bool* failed ) {
	if ( failed ) *failed = false;
	const auto file = FMT_FORMAT( "user://cache/icons/{:016x}.{}.png", (uint64_t) limen::algo::fnv1a<uint64_t>( model ), size );
	std::lock_guard<std::mutex> lock( ::iconsMutex );
	// one being written is written in place, so it may exist half-written
	if ( ::making.count( file ) ) return "";
	if ( limen::io::exists( file ) ) return file;
	if ( ::failed.count( file ) ) { if ( failed ) *failed = true; return ""; }
	// two at a time on the async thread, which also loads assets: a spawned prop waits behind two at most; later asks start the rest
	if ( ::making.size() >= 2 ) return "";
	::making.insert( file );
	limen::thread::queue( limen::thread::asyncThreadName, [model, size, file] {
		pod::Image image;
		bool saved = limen::graph::picture( model, image, size );
		if ( saved ) { limen::io::mkdir( "user://cache/icons" ); saved = limen::image::save( image, file ); }
		std::lock_guard<std::mutex> lock( ::iconsMutex );
		::making.erase( file );
		if ( !saved ) ::failed.insert( file );
	});
	return "";
}
