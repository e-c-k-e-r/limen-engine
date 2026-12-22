#if LIMEN_USE_PVR && !LIMEN_ENV_DREAMCAST

#include <limen/ext/pvr/reference.h>
#include <limen/ext/pvr/vram.h>
#include <limen/utils/math/vector.h>
#include <algorithm>
#include <cmath>

namespace {
	using namespace ext::pvr;

	typedef pod::Vector4f Color; // (red, green, blue, alpha: x, y, z, w)
	Color fromARGB( uint32_t c ) { return { ( ( c >> 16 ) & 255 ) / 255.0f, ( ( c >> 8 ) & 255 ) / 255.0f, ( c & 255 ) / 255.0f, ( ( c >> 24 ) & 255 ) / 255.0f }; }
	uint32_t toARGB( const Color& c ) { return ext::pvr::argb( c.x, c.y, c.z, c.w ); }

	// a texture as a header names it, in video memory: its top level (0) and, mipmapped, each level half the size below it down to 1 x 1
	struct Texture {
		const uint8_t* base = NULL; // where its levels are (VQ: after its codebook)
		const uint16_t* codebook = NULL;
		TextureLayout layout;
		uint32_t levels = 1;
		bool valid = false;
	};
	// a level's place from the base, in bytes: a mipmapped one keeps its levels smallest first
	size_t levelOffset( const TextureLayout& l, uint32_t level ) {
		if ( !l.mipmap ) return 0;
		const uint32_t size = std::max( 1u, (uint32_t) l.width >> level );
		if ( l.vq ) {
			// a byte for the 1 x 1 level, then a byte for each 2 x 2 texels of each level above it
			if ( size == 1 ) return 0;
			size_t offset = 1;
			for ( uint32_t s = 2; s < size; s <<= 1 ) offset += ( s / 2 ) * ( s / 2 );
			return offset;
		}
		// three texels of padding, then each level
		size_t texels = 3;
		for ( uint32_t s = 1; s < size; s <<= 1 ) texels += s * s;
		return texels * 2;
	}
	Texture textureOf( const HeaderDesc& d, const uint8_t* vram ) {
		Texture t;
		t.layout = d.texture.layout;
		if ( !vram || !d.texture.enabled ) return t;
		const auto& l = t.layout;
		size_t offset = l.address;
		if ( l.vq ) { t.codebook = (const uint16_t*) ( vram + offset ); offset += 2048; }
		if ( l.mipmap ) { t.levels = 1; while ( ( 1u << ( t.levels - 1 ) ) < l.width ) ++t.levels; }
		const size_t bytes = levelOffset( l, 0 ) + ( l.vq ? (size_t) ( l.width / 2 ) * ( l.height / 2 ) : (size_t) l.width * l.height * 2 );
		if ( offset + bytes > ext::pvr::vram::SIZE ) return t;
		t.base = vram + offset;
		t.valid = true;
		return t;
	}
	uint16_t fetch( const Texture& t, uint32_t level, uint32_t x, uint32_t y ) {
		const auto& l = t.layout;
		const uint32_t w = std::max( 1u, (uint32_t) l.width >> level ), h = std::max( 1u, (uint32_t) l.height >> level );
		const uint8_t* data = t.base + levelOffset( l, level );
		if ( l.vq ) {
			if ( w == 1 || h == 1 ) return t.codebook[data[0] * 4];
			const uint8_t index = data[twiddled( x >> 1, y >> 1, w >> 1, h >> 1 )];
			return t.codebook[index * 4 + ( ( ( x & 1 ) << 1 ) | ( y & 1 ) )]; // a 2 x 2 entry, twiddled
		}
		const uint16_t* texels = (const uint16_t*) data;
		return texels[l.twiddled ? twiddled( x, y, w, h ) : y * w + x];
	}
	int32_t wrap( int32_t i, int32_t size, bool clamp, bool flip ) {
		if ( clamp ) return std::clamp( i, 0, size - 1 );
		if ( flip ) { const int32_t period = size * 2, m = ( ( i % period ) + period ) % period; return m < size ? m : period - 1 - m; }
		return ( ( i % size ) + size ) % size;
	}
	Color sample( const Texture& t, const HeaderDesc& d, float u, float v, uint32_t level ) {
		const auto& s = d.texture;
		const auto& l = t.layout;
		const int32_t w = std::max( 1, l.width >> level ), h = std::max( 1, l.height >> level );
		auto read = [&]( int32_t x, int32_t y ) {
			uint8_t rgba[4];
			unpack( fetch( t, level, wrap( x, w, s.clampU, s.flipU ), wrap( y, h, s.clampV, s.flipV ) ), l.pixel, rgba );
			return Color{ rgba[0] / 255.0f, rgba[1] / 255.0f, rgba[2] / 255.0f, rgba[3] / 255.0f };
		};
		constexpr float LIMIT = 1 << 24;
		const float fx = std::clamp( u * w, -LIMIT, LIMIT ), fy = std::clamp( v * h, -LIMIT, LIMIT );
		Color c;
		if ( s.filter == Filter::NEAREST ) {
			c = read( (int32_t) std::floor( fx ), (int32_t) std::floor( fy ) );
		} else {
			const float sx = fx - 0.5f, sy = fy - 0.5f;
			const int32_t x0 = (int32_t) std::floor( sx ), y0 = (int32_t) std::floor( sy );
			const float ax = sx - x0, ay = sy - y0;
			c = limen::vector::mix( limen::vector::mix( read( x0, y0 ), read( x0 + 1, y0 ), ax ), limen::vector::mix( read( x0, y0 + 1 ), read( x0 + 1, y0 + 1 ), ax ), ay );
		}
		if ( s.ignoreAlpha ) c.w = 1.0f;
		return c;
	}

	struct Corner {
		float x = 0.0f, y = 0.0f, z = 0.0f, u = 0.0f, v = 0.0f;
		Color color, offset;
	};
	// a triangle's UV across the screen: u/w, v/w and 1/w as planes (value at the origin, per x, per y), so a pixel's UV and how fast it changes there can be had
	struct Gradient { pod::Vector3f a = {}, b = {}, c = {}; bool valid = false; };
	Gradient gradientOf( const Corner& p0, const Corner& p1, const Corner& p2 ) {
		Gradient g;
		const float det = ( p1.x - p0.x ) * ( p2.y - p0.y ) - ( p2.x - p0.x ) * ( p1.y - p0.y );
		if ( std::fabs( det ) < 1.0e-12f ) return g;
		auto plane = [&]( float q0, float q1, float q2 ) {
			const float dx = ( ( q1 - q0 ) * ( p2.y - p0.y ) - ( q2 - q0 ) * ( p1.y - p0.y ) ) / det;
			const float dy = ( ( q2 - q0 ) * ( p1.x - p0.x ) - ( q1 - q0 ) * ( p2.x - p0.x ) ) / det;
			return pod::Vector3f{ q0 - dx * p0.x - dy * p0.y, dx, dy };
		};
		g.a = plane( p0.u * p0.z, p1.u * p1.z, p2.u * p2.z );
		g.b = plane( p0.v * p0.z, p1.v * p1.z, p2.v * p2.z );
		g.c = plane( p0.z, p1.z, p2.z );
		g.valid = true;
		return g;
	}
	// a pixel's level: as many halvings as texels it spans across, nearest, with the header's D adjust (4: none)
	uint32_t levelOf( const Gradient& g, const limen::raster::Fragment& f, const Texture& t, uint8_t bias ) {
		if ( t.levels <= 1 || !g.valid ) return 0;
		const float x = f.x + 0.5f, y = f.y + 0.5f;
		const pod::Vector3f at = { 1, x, y };
		const float A = limen::vector::dot( g.a, at ), B = limen::vector::dot( g.b, at ), C = limen::vector::dot( g.c, at );
		if ( !( C > 0.0f ) ) return 0;
		const float ic2 = 1.0f / ( C * C );
		const float dudx = ( g.a[1] * C - A * g.c[1] ) * ic2, dudy = ( g.a[2] * C - A * g.c[2] ) * ic2;
		const float dvdx = ( g.b[1] * C - B * g.c[1] ) * ic2, dvdy = ( g.b[2] * C - B * g.c[2] ) * ic2;
		const float w = t.layout.width, h = t.layout.height;
		const float rho = std::max( std::hypot( dudx * w, dvdx * h ), std::hypot( dudy * w, dvdy * h ) ) * std::max( 1, (int) bias ) / 4.0f;
		if ( !( rho > 1.0f ) ) return 0;
		return (uint32_t) std::clamp( (int) std::floor( std::log2( rho ) + 0.5f ), 0, (int) t.levels - 1 );
	}

	Color interpolate( const limen::raster::Fragment& f, const Color& a, const Color& b, const Color& c ) {
		return { limen::raster::interpolate( f, a.x, b.x, c.x ), limen::raster::interpolate( f, a.y, b.y, c.y ), limen::raster::interpolate( f, a.z, b.z, c.z ), limen::raster::interpolate( f, a.w, b.w, c.w ) };
	}

	// what a pixel of a triangle is before it is blended: the vertex colour (gouraud, else the last vertex's), the texel shaded with it, the offset colour added,
	// fogged (Flycast's order: the second table mode's colour, the fog's, is the vertex colour)
	struct Fogging { const FogTable& table; float scale; Color color, vertexColor; };
	// (and, asked, what the punch-through test reads of its alpha: ((t + 1) x (a + 1)) >> 8 of its texel's alpha and its vertices', each a byte and 255
	// where its shading does not take it; what was measured on the console, which at a vertex alpha of 255 is the texel's alpha)
	Color shade( const HeaderDesc& d, const Texture& t, const Corner* c[3], const limen::raster::Fragment& f, const Gradient& g, const Fogging& fog, uint32_t* tested = NULL ) {
		Color color = d.gouraud ? interpolate( f, c[0]->color, c[1]->color, c[2]->color ) : c[2]->color;
		if ( !d.alpha ) color.w = 1.0f;
		if ( d.fog == Fog::TABLE2 ) color = { fog.color.x, fog.color.y, fog.color.z, fog.table.at( f.z, fog.scale ) / 255.0f };
		Color out = color;
		long texel = 255, vertex = std::lround( color.w * 255.0f );
		if ( d.texture.enabled && t.valid ) {
			const Color tx = sample( t, d, limen::raster::interpolate( f, c[0]->u, c[1]->u, c[2]->u ), limen::raster::interpolate( f, c[0]->v, c[1]->v, c[2]->v ), ::levelOf( g, f, t, d.texture.mipBias ) );
			texel = std::lround( tx.w * 255.0f );
			switch ( d.texture.shading ) {
				case Shading::REPLACE: out = tx; vertex = 255; break;
				case Shading::MODULATE: out = color * tx; out.w = tx.w; vertex = 255; break;
				case Shading::DECAL: out = limen::vector::mix( color, tx, tx.w ); out.w = color.w; texel = 255; break;
				case Shading::MODULATE_ALPHA: out = color * tx; break;
			}
		}
		if ( tested ) *tested = (uint32_t) ( ( ( texel + 1 ) * ( vertex + 1 ) ) >> 8 );
		Color o;
		if ( d.offset ) {
			o = d.gouraud ? interpolate( f, c[0]->offset, c[1]->offset, c[2]->offset ) : c[2]->offset;
			out = { std::min( 1.0f, out.x + o.x ), std::min( 1.0f, out.y + o.y ), std::min( 1.0f, out.z + o.z ), out.w };
		}
		auto toward = [&]( const Color& to, float k ) { const float alpha = out.w; out = limen::vector::mix( out, to, k ); out.w = alpha; };
		if ( d.fog == Fog::TABLE ) toward( fog.color, fog.table.at( f.z, fog.scale ) / 255.0f );
		else if ( d.fog == Fog::VERTEX && d.offset ) toward( fog.vertexColor, o.w );
		return out;
	}

	Color blend( Blend source, Blend destination, const Color& s, const Color& d ) {
		auto factor = [&]( Blend b, const Color& other ) -> Color {
			switch ( b ) {
				case Blend::ZERO: return { 0, 0, 0, 0 };
				case Blend::ONE: return { 1, 1, 1, 1 };
				case Blend::OTHER_COLOR: return other;
				case Blend::INVERSE_OTHER_COLOR: return 1.0f - other;
				case Blend::SOURCE_ALPHA: return { s.w, s.w, s.w, s.w };
				case Blend::INVERSE_SOURCE_ALPHA: return 1.0f - Color{ s.w, s.w, s.w, s.w };
				case Blend::DESTINATION_ALPHA: return { d.w, d.w, d.w, d.w };
				case Blend::INVERSE_DESTINATION_ALPHA: return 1.0f - Color{ d.w, d.w, d.w, d.w };
			}
			return { 0, 0, 0, 0 };
		};
		const Color fs = factor( source, d ), fd = factor( destination, s );
		return limen::vector::clamp( s * fs + d * fd, 0.0f, 1.0f );
	}

	bool passes( Depth test, float z, float stored ) {
		switch ( test ) {
			case Depth::NEVER: return false;
			case Depth::LESS: return z < stored;
			case Depth::EQUAL: return z == stored;
			case Depth::LEQUAL: return z <= stored;
			case Depth::GREATER: return z > stored;
			case Depth::NOTEQUAL: return z != stored;
			case Depth::GEQUAL: return z >= stored;
			case Depth::ALWAYS: return true;
		}
		return false;
	}
	limen::raster::Cull cullOf( Cull cull ) {
		switch ( cull ) {
			case Cull::CW: return limen::raster::Cull::CW;
			case Cull::CCW: return limen::raster::Cull::CCW;
			default: return limen::raster::Cull::NONE; // (SMALL: the hardware's own threshold, not modelled)
		}
	}

	// a list's triangles: a header names what the vertices after it are drawn with, every three vertices of a strip are a triangle, every other one turned so all wind as the first
	template<typename F>
	void triangles( const ParameterList& list, const uint8_t* vram, F&& triangle ) {
		HeaderDesc desc;
		Texture texture;
		bool headed = false;
		Corner strip[2];
		uint32_t count = 0;
		for ( const auto& parameter : list ) {
			const uint32_t type = parameter.type();
			if ( type == pcw::POLYGON ) {
				desc = describe( parameter.header() );
				texture = textureOf( desc, vram );
				headed = true;
				count = 0;
				continue;
			}
			if ( type != pcw::VERTEX || !headed ) continue; // (sprites, user clips, object list sets: not drawn)
			const Vertex v = parameter.vertex();
			Corner c;
			c.x = v.x; c.y = v.y; c.z = v.z; c.u = v.u; c.v = v.v;
			c.color = fromARGB( v.argb ); c.offset = fromARGB( v.oargb );
			if ( count >= 2 ) {
				if ( ( count - 2 ) & 1 ) triangle( desc, texture, strip[1], strip[0], c );
				else triangle( desc, texture, strip[0], strip[1], c );
			}
			strip[0] = strip[1]; strip[1] = c;
			++count;
			if ( v.flags & pcw::END_OF_STRIP ) count = 0;
		}
	}
	bool setup( limen::raster::Triangle& t, const HeaderDesc& d, const Corner& a, const Corner& b, const Corner& c ) {
		auto at = []( const Corner& k ) { limen::raster::Vertex v; v.x = k.x; v.y = k.y; v.z = k.z; v.invW = k.z; return v; };
		return limen::raster::setup( t, at( a ), at( b ), at( c ), cullOf( d.cull ) );
	}

	// the opaque modifier list's volumes: a pixel is inside one when an odd number of its triangles are in front of what is there; what was drawn there
	// with `modifier` is darker inside, by the frame's shadow scale (inclusion volumes: an exclusion volume is not drawn)
	void shadow( const Frame& frame, const limen::raster::Buffer<float>& depth, const limen::raster::Buffer<uint8_t>& affected, limen::raster::Buffer<uint32_t>& out ) {
		const auto& list = frame.lists[(uint8_t) List::OP_MODIFIER];
		if ( list.empty() ) return;
		limen::raster::Buffer<uint8_t> parity, inside;
		parity.resize( out.width, out.height, 0 );
		inside.resize( out.width, out.height, 0 );
		const limen::raster::Rect all = out.rect();
		Volume instruction = Volume::OTHER;
		Cull cull = Cull::NONE;
		for ( size_t i = 0; i < list.size(); ++i ) {
			const auto& parameter = list[i];
			if ( parameter.type() == pcw::POLYGON ) {
				const Header h = parameter.header();
				instruction = volumeOf( h );
				cull = (Cull) ( ( h.mode1 >> 27 ) & 3 );
				continue;
			}
			if ( parameter.type() != pcw::VERTEX || i + 1 >= list.size() ) continue;
			VolumeTriangle t;
			memcpy( (void*) &t, (const void*) &list[i], sizeof( t ) ); // (its two parameters' words)
			++i;
			auto at = []( const float* k ) { limen::raster::Vertex v; v.x = k[0]; v.y = k[1]; v.z = k[2]; v.invW = k[2]; return v; };
			limen::raster::Triangle triangle;
			if ( limen::raster::setup( triangle, at( t.a ), at( t.b ), at( t.c ), cullOf( cull ) ) ) {
				limen::raster::draw( triangle, all, [&]( const limen::raster::Fragment& f ) { if ( f.z > depth.at( f.x, f.y ) ) parity.at( f.x, f.y ) ^= 1; } );
			}
			if ( instruction == Volume::OTHER ) continue;
			for ( size_t k = 0; k < parity.data.size(); ++k ) {
				if ( instruction == Volume::INCLUDE_LAST ) inside.data[k] |= parity.data[k];
				parity.data[k] = 0;
			}
			instruction = Volume::OTHER;
		}
		const float scale = frame.shadowScale / 256.0f;
		for ( size_t k = 0; k < out.data.size(); ++k ) {
			if ( !inside.data[k] || !affected.data[k] ) continue;
			Color c = ::fromARGB( out.data[k] );
			c = { c.x * scale, c.y * scale, c.z * scale, c.w };
			out.data[k] = ::toARGB( c );
		}
	}
}

void ext::pvr::reference::draw( const Frame& frame, const uint8_t* vram, limen::raster::Buffer<uint32_t>& out ) {
	out.resize( frame.width, frame.height, frame.background );
	const Fogging fog{ frame.fog, frame.fog.scale(), ::fromARGB( frame.fog.color ), ::fromARGB( frame.fog.vertexColor ) };
	limen::raster::Buffer<float> depth;
	depth.resize( frame.width, frame.height, 0.0f ); // the background's 1/w: anything in front of the eye is nearer
	limen::raster::Buffer<uint8_t> affected; // (what modifier volumes darken: the pixel's polygon has `modifier`)
	affected.resize( frame.width, frame.height, 0 );
	const limen::raster::Rect all = out.rect();

	// opaque, then punch-through: each pixel drawn as it comes and kept by the depth test
	auto solid = [&]( List list ) {
		triangles( frame.lists[(uint8_t) list], vram, [&]( const HeaderDesc& d, const Texture& texture, const Corner& a, const Corner& b, const Corner& c ) {
			limen::raster::Triangle t;
			if ( !::setup( t, d, a, b, c ) ) return;
			const Corner* corners[3] = { &a, &b, &c };
			const Gradient gradient = texture.levels > 1 ? ::gradientOf( a, b, c ) : Gradient{};
			limen::raster::draw( t, all, [&]( const limen::raster::Fragment& f ) {
				float& stored = depth.at( f.x, f.y );
				if ( !::passes( d.depth, f.z, stored ) ) return;
				uint32_t tested = 0;
				const Color s = ::shade( d, texture, corners, f, gradient, fog, &tested );
				if ( list == List::PT && tested <= frame.punchThrough ) return; // (drawn above the reference)
				uint32_t& pixel = out.at( f.x, f.y );
				pixel = ::toARGB( ::blend( d.source, d.destination, s, ::fromARGB( pixel ) ) );
				if ( d.depthWrite ) { stored = f.z; affected.at( f.x, f.y ) = d.modifier; }
			} );
		} );
	};
	solid( List::OP );
	solid( List::PT );
	if ( frame.shadows ) ::shadow( frame, depth, affected, out );
	if ( !frame.autosort ) { solid( List::TR ); return; }

	// translucent, sorted: each pixel's layers that pass the depth test, blended farthest first (a tie in the order sent)
	struct Layer {
		uint32_t pixel;
		float z;
		uint32_t order;
		Color color;
		Blend source, destination;
	};
	limen::stl::vector<Layer> layers;
	uint32_t order = 0;
	triangles( frame.lists[(uint8_t) List::TR], vram, [&]( const HeaderDesc& d, const Texture& texture, const Corner& a, const Corner& b, const Corner& c ) {
		limen::raster::Triangle t;
		if ( !::setup( t, d, a, b, c ) ) return;
		const Corner* corners[3] = { &a, &b, &c };
		const Gradient gradient = texture.levels > 1 ? ::gradientOf( a, b, c ) : Gradient{};
		++order;
		limen::raster::draw( t, all, [&]( const limen::raster::Fragment& f ) {
			if ( !::passes( d.depth, f.z, depth.at( f.x, f.y ) ) ) return;
			layers.push_back( { (uint32_t) f.y * frame.width + f.x, f.z, order, ::shade( d, texture, corners, f, gradient, fog ), d.source, d.destination } );
		} );
	} );
	std::sort( layers.begin(), layers.end(), []( const Layer& a, const Layer& b ) {
		if ( a.pixel != b.pixel ) return a.pixel < b.pixel;
		if ( a.z != b.z ) return a.z < b.z;
		return a.order < b.order;
	} );
	for ( const auto& layer : layers ) {
		uint32_t& pixel = out.data[layer.pixel];
		pixel = ::toARGB( ::blend( layer.source, layer.destination, layer.color, ::fromARGB( pixel ) ) );
	}
}

#endif
