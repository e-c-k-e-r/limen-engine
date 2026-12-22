// lightmaps that change with their lights, see lightmap.inl
#include <limen/engine/graph/graph.h>
#include <limen/utils/math/quant.h>
#include <limen/utils/time/time.h>
#include <limen/utils/debug/profile.h>
#include <limen/engine/scene/scene.h>
#include "graph_internal.h"

namespace {
	// Source light styles 1 to 12: a letter per tenth of a second, 'a' dark, 'm' baked, 'z' 2.5x, 0 is steady
	const char* const PRESETS[13] = {
		"m",
		"mmnmmommommnonmmonqnmmo",
		"abcdefghijklmnopqrstuvwxyzyxwvutsrqponmlkjihgfedcba",
		"mmmmmaaaaammmmmaaaaaabcdefgabcdefg",
		"mamamamamama",
		"jklmnopqrstuvwxyzyxwvutsrqponmlkj",
		"nmonqnmomnmomomno",
		"mmmaaaabcdefgmmmmaaaammmmmmmmmaaaaabcdefgmmmmmmm",
		"mmmaaammmaaammmabcdefaaaammmmabcdefmmmaaaa",
		"aaaaaaaazzzzzzzz",
		"mmamammmmammamamaaamammma",
		"abcdefghijklmnopqrrqponmlkjihgfedcba",
		"mmnnmmnnnmmnn",
	};

	float levelOf( const pod::LightLayers& lights, int32_t id ) {
		auto it = lights.levels.find( id );
		return it == lights.levels.end() ? 1.0f : it->second;
	}
	// the lock is the caller's
	void setLevel( pod::LightLayers& lights, int32_t id, float level ) {
		level = std::max( level, 0.0f );
		if ( std::abs( levelOf( lights, id ) - level ) < 1.0e-4f ) return;
		lights.levels[id] = level;
		lights.changed.insert( id );
	}
}

void limen::lightmap::dilate( pod::Image& image, size_t passes ) {
	if ( image.channels != 4 || image.bpp != 32 || image.size.x == 0 || image.size.y == 0 ) return;
	const int32_t w = (int32_t) image.size.x, h = (int32_t) image.size.y;
	auto& pixels = image.pixels;
	limen::stl::vector<uint8_t> was;
	for ( size_t pass = 0; pass < passes; ++pass ) {
		was = pixels;
		bool any = false;
		for ( int32_t y = 0; y < h; ++y ) for ( int32_t x = 0; x < w; ++x ) {
			const size_t at = ( (size_t) y * w + x ) * 4;
			if ( was[at + 3] != 0 ) continue;
			pod::Vector3f sum = { 0, 0, 0 };
			int32_t count = 0;
			for ( int32_t dy = -1; dy <= 1; ++dy ) for ( int32_t dx = -1; dx <= 1; ++dx ) {
				const int32_t nx = x + dx, ny = y + dy;
				if ( ( !dx && !dy ) || nx < 0 || ny < 0 || nx >= w || ny >= h ) continue;
				const uint8_t* texel = &was[( (size_t) ny * w + nx ) * 4];
				if ( texel[3] == 0 ) continue;
				const auto light = limen::quant::decodeRGBE( texel );
				sum = { sum.x + light.x, sum.y + light.y, sum.z + light.z };
				++count;
			}
			if ( !count ) continue;
			limen::quant::encodeRGBE( { sum.x / count, sum.y / count, sum.z / count }, &pixels[at] );
			if ( pixels[at + 3] == 0 ) pixels[at + 3] = 1; // black but covered, so the next pass treats it as a face's
			any = true;
		}
		if ( !any ) break;
	}
}
float limen::lightmap::level( const pod::LightLayers& lights, int32_t id ) {
	return levelOf( lights, id );
}
const char* limen::lightmap::pattern( int32_t style ) {
	return style < 0 || style > 12 ? "" : PRESETS[style];
}
float limen::lightmap::preset( int32_t style, double seconds ) {
	if ( style < 0 || style > 12 ) return 1.0f;
	const char* pattern = PRESETS[style];
	const size_t length = std::strlen( pattern );
	const char letter = pattern[ (size_t) std::max( 0.0, std::floor( seconds * 10.0 ) ) % length ];
	return std::max( 0, letter - 'a' ) / 12.0f;
}

void limen::lightmap::composite( const pod::LightmapTile& tile, const pod::LightLayers& lights, uint8_t* out ) {
	const size_t texels = (size_t) tile.size.x * tile.size.y;
	if ( texels == 0 ) return;

	// the layers that are lit at all
	struct Lit { const uint8_t* pixels; float level; };
	limen::stl::vector<Lit> lit;
	for ( auto& layer : tile.layers ) {
		const float level = levelOf( lights, layer.id );
		if ( level > 0.0f && layer.pixels.size() >= texels * 4 ) lit.push_back({ layer.pixels.data(), level });
	}
	const bool hasBase = tile.base.size() >= texels * 4;
	if ( lit.empty() ) {
		if ( hasBase ) std::memcpy( out, tile.base.data(), texels * 4 );
		else std::memset( out, 0, texels * 4 );
		return;
	}
	for ( size_t i = 0; i < texels; ++i ) {
		pod::Vector3f sum = hasBase ? limen::quant::decodeRGBE( &tile.base[i * 4] ) : pod::Vector3f{ 0, 0, 0 };
		for ( auto& l : lit ) sum = sum + limen::quant::decodeRGBE( l.pixels + i * 4 ) * l.level;
		limen::quant::encodeRGBE( sum, out + i * 4 );
	}
}

void limen::graph::setLightLevel( limen::Component& holder, int32_t id, float level ) {
	auto& layers = holder.getComponent<pod::LightLayers>();
	std::lock_guard<std::mutex> lock(*holder.getComponent<limen::graph::Resources>().mutex);
	::setLevel( layers, id, level );
}
void limen::graph::setLightLevel( int32_t id, float level ) {
	auto& layers = limen::graph::ofCurrentScene<pod::LightLayers>();
	std::lock_guard<std::mutex> lock(*limen::graph::ofCurrentScene<limen::graph::Resources>().mutex);
	::setLevel( layers, id, level );
}
float limen::graph::lightLevel( int32_t id ) {
	const auto& layers = limen::graph::ofCurrentScene<pod::LightLayers>();
	std::lock_guard<std::mutex> lock(*limen::graph::ofCurrentScene<limen::graph::Resources>().mutex);
	return levelOf( layers, id );
}

size_t limen::graph::updateLightmaps( pod::LightLayers& lights, limen::graph::Resources& resources, bool upload ) {
	if ( lights.atlases.empty() ) return 0;
	// the styles the engine runs itself
	if ( lights.presetStyles ) for ( int32_t style = 1; style <= 12; ++style ) ::setLevel( lights, style, limen::lightmap::preset( style, limen::time::simulation::current ) );
	if ( lights.changed.empty() ) return 0;

	LIMEN_PROFILE_ZONE("graph tick: lightmaps");
	auto changed = std::move( lights.changed );
	lights.changed.clear();

	size_t updated = 0;
	limen::stl::vector<uint8_t> scratch;
	for ( auto& [key, tiles] : lights.atlases ) {
		auto found = resources.images.map.find( key );
		if ( found == resources.images.map.end() ) continue;
		auto& image = found->second.data;
		const size_t width = image.size.x, height = image.size.y;
		if ( image.pixels.size() < width * height * 4 ) continue;
		uint8_t* pixels = const_cast<uint8_t*>( image.pixels.data() );

		bool dirty = false;
		pod::Vector2ui low = { (uint32_t) width, (uint32_t) height }, high = { 0, 0 };
		for ( auto& tile : tiles ) {
			bool affected = false;
			for ( auto& layer : tile.layers ) if ( changed.count( layer.id ) ) { affected = true; break; }
			if ( !affected || tile.coord.x + tile.size.x > width || tile.coord.y + tile.size.y > height ) continue;

			scratch.resize( (size_t) tile.size.x * tile.size.y * 4 );
			limen::lightmap::composite( tile, lights, scratch.data() );
			for ( uint32_t y = 0; y < tile.size.y; ++y ) std::memcpy( pixels + ( ( (size_t) tile.coord.y + y ) * width + tile.coord.x ) * 4, scratch.data() + (size_t) y * tile.size.x * 4, (size_t) tile.size.x * 4 );

			dirty = true; ++updated;
			low = { std::min( low.x, tile.coord.x ), std::min( low.y, tile.coord.y ) };
			high = { std::max( high.x, tile.coord.x + tile.size.x ), std::max( high.y, tile.coord.y + tile.size.y ) };
		}
		if ( !dirty || !upload ) continue;

		const auto texture = found->second.texture;
		if ( !texture ) continue;
		if ( limen::renderer::caps().regions && !limen::renderer::caps().dtex ) {
			// what changed, as one rectangle
			const uint32_t w = high.x - low.x, h = high.y - low.y;
			scratch.resize( (size_t) w * h * 4 );
			for ( uint32_t y = 0; y < h; ++y ) std::memcpy( scratch.data() + (size_t) y * w * 4, pixels + ( ( (size_t) low.y + y ) * width + low.x ) * 4, (size_t) w * 4 );
			pod::Image region;
			limen::image::load( region, scratch, { w, h }, 8, 4 );
			limen::renderer::updateTextureRegion( texture, region, { low.x, low.y, w, h } );
		} else {
			// GL writes it whole in place; the Dreamcast's twiddled formats take no rectangle, so its drawn image is rebuilt as on first upload
			pod::Image drawn;
			limen::renderer::updateTexture( texture, graphdetail::drawnImage( image, found->second.desc, 0, drawn ) );
		}
	}
	return updated;
}

// saved light layers: structure in the export's manifest, pixels in one blob, each tile's base then its layers
bool limen::lightmap::pack( const pod::LightLayers& lights, const limen::stl::vector<limen::stl::string>& imageKeys, const limen::stl::string& keyPrefix, limen::graph::Manifest::LightLayers& layout, limen::stl::vector<uint8_t>& blob ) {
	using Layout = limen::graph::Manifest::LightLayers;
	for ( auto& key : imageKeys ) {
		auto it = lights.atlases.find( key );
		if ( it == lights.atlases.end() || it->second.empty() ) continue;
		auto& atlas = layout.atlases.emplace_back();
		atlas.image = !keyPrefix.empty() && key.starts_with( keyPrefix ) ? key.substr( keyPrefix.size() ) : key;
		for ( auto& tile : it->second ) {
			auto& entry = atlas.tiles.emplace_back( Layout::Tile{ tile.coord.x, tile.coord.y, tile.size.x, tile.size.y, tile.base.size() } );
			blob.insert( blob.end(), tile.base.begin(), tile.base.end() );
			for ( auto& layer : tile.layers ) {
				entry.layers.emplace_back( Layout::Layer{ layer.id, layer.pixels.size() } );
				blob.insert( blob.end(), layer.pixels.begin(), layer.pixels.end() );
			}
		}
	}
	if ( layout.atlases.empty() ) return false;
	for ( auto& pair : lights.levels ) layout.levels.emplace_back( pair.first, pair.second );
	layout.presetStyles = lights.presetStyles;
	return true;
}
bool limen::lightmap::unpack( const limen::graph::Manifest::LightLayers& layout, const limen::stl::vector<uint8_t>& blob, const std::function<limen::stl::string( const limen::stl::string& )>& nameOf, pod::LightLayers& lights ) {
	if ( layout.atlases.empty() ) return false;
	pod::LightLayers loaded;
	size_t at = 0;
	const auto take = [&]( size_t length, limen::stl::vector<uint8_t>& out ) {
		if ( length > blob.size() - at ) return false;
		out.assign( blob.begin() + at, blob.begin() + at + length );
		at += length;
		return true;
	};
	for ( const auto& atlas : layout.atlases ) {
		auto& tiles = loaded.atlases[nameOf( atlas.image )];
		for ( const auto& entry : atlas.tiles ) {
			pod::LightmapTile tile;
			tile.coord = { entry.x, entry.y };
			tile.size = { entry.w, entry.h };
			if ( !take( entry.base, tile.base ) ) return false;
			for ( const auto& l : entry.layers ) {
				pod::LightmapTile::Layer layer;
				layer.id = l.id;
				if ( !take( l.length, layer.pixels ) ) return false;
				tile.layers.emplace_back( std::move( layer ) );
			}
			tiles.emplace_back( std::move( tile ) );
		}
	}
	for ( const auto& pair : layout.levels ) loaded.levels[pair.first] = pair.second;
	loaded.presetStyles = layout.presetStyles;

	for ( auto& pair : loaded.atlases ) lights.atlases[pair.first] = std::move( pair.second );
	for ( auto& pair : loaded.levels ) lights.levels.emplace( pair.first, pair.second );
	lights.presetStyles = lights.presetStyles || loaded.presetStyles;
	return true;
}
