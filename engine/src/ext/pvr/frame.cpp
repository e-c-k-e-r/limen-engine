#if LIMEN_USE_PVR

#include "backend.h"
#include <limen/engine/graph/graph.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/mesh/lighting.h>
#include <limen/utils/debug/profile.h>
#include <limen/engine/light/behavior.h>
#include <cmath>
#include <cstring>
#if LIMEN_USE_SH4ZAM
#include <shz_xmtrx.h>
#include <shz_mem.h>
#endif
#if LIMEN_USE_MESHOPT
#include <meshoptimizer.h>
#endif
// (the Dreamcast's: the encoder at -O2, not the build's -Os, which spilled its loops' registers to the stack)
#if LIMEN_ENV_DREAMCAST
	#pragma GCC optimize( "O2" )
#endif

// a frame: the view's sky, each draw of each drawable of its scene (as GL draws it on the Dreamcast), world text and debug lines, the Gui's layer over all, sent as the TA's parameters
// a draw's vertices are prepared once (transformed, placed on the screen, marked by which of its edges and the near plane they are past),
// then a triangle is a few tests and three copies: off the screen or facing away it is not sent, across the near plane it is cut there
namespace {
	using namespace ext::pvr;
	using A = limen::renderer::SceneArray;
	namespace Type = limen::renderer::enums::Type;

	enum : uint8_t { NEAR_PLANE = 1, LEFT = 2, RIGHT = 4, BELOW = 8, ABOVE = 16, OUTSIDE = LEFT | RIGHT | BELOW | ABOVE }; // (past the near plane, past an edge of the screen)

	// (the Dreamcast's) what sends a draw's strips and lights their vertices, one after the other for each vertex: one section of their own, so they lie
	// side by side, and none of the one shares a line of the SH4's instruction cache (8 KB, each place in memory one line of it) with the other: where the
	// link happened to put them, it was up to 1.5 ms a frame of waiting on instructions
#if LIMEN_ENV_DREAMCAST
	#define SENDING __attribute__(( section( ".text.pvr.sending" ) ))
#else
	#define SENDING
#endif

	// (the hot ones always inlined: at -Os they were calls)
	// how far inside the near plane, as the platform's projection has it (limen::matrix::perspective)
#if LIMEN_ENV_DREAMCAST
	FORCE_INLINE float inside( float z, float w ) { return z + w; } // GL's: depth -1 at the near plane
#else
	FORCE_INLINE float inside( float z, float w ) { return w - z; } // reversed: depth 1 at the near plane
#endif

	// a draw's vertex, ready for the PVR when it is in front of the near plane: a cache line of its own (the SH4's are 32 bytes), its codes where its
	// control word goes (written as it is sent); what only a cut or a lightmap pass reads kept apart
	typedef Parameter Transformed; // words: codes, screen x, y, 1/w, u, v, ARGB, 0
	struct Extra { float s = 0, t = 0; float cx = 0, cy = 0, cz = 0, cw = 1; };
	FORCE_INLINE const Vertex& vertexOf( const Transformed& m ) { return *(const Vertex*) &m; }
	FORCE_INLINE uint8_t codesOf( const Transformed& m ) { return (uint8_t) m.words[0]; }
	// the screen, and what 1/w is scaled by as it is sent (the sky's: far behind everything, its texture still in perspective)
	struct Screen { float halfWidth = 0, halfHeight = 0, depth = 1.0f; };
	// 1 / w of a vertex in front of the near plane (w > 0): fsrra's on the SH4 (an fdiv holds its FPU some 11 cycles)
	FORCE_INLINE float inverseW( float w ) {
	#if LIMEN_USE_SH4ZAM
		return shz_invf_fsrra( w );
	#else
		return 1.0f / w;
	#endif
	}
	FORCE_INLINE void project( Vertex& v, float cx, float cy, float cw, const Screen& screen ) {
		const float iw = ::inverseW( cw );
		v.x = ( cx * iw + 1.0f ) * screen.halfWidth;
		v.y = ( 1.0f - cy * iw ) * screen.halfHeight;
		v.z = iw * screen.depth;
	}
	// a vertex in clip space prepared: its codes, its place on the screen
	FORCE_INLINE void make( Transformed& transformed, Extra& extra, float cx, float cy, float cz, float cw, const Screen& screen ) {
		Vertex& m = *(Vertex*) &transformed;
		extra.cx = cx; extra.cy = cy; extra.cz = cz; extra.cw = cw;
		uint8_t codes = ::inside( cz, cw ) < 0.0f ? NEAR_PLANE : 0;
		if ( cx < -cw ) codes |= LEFT;
		if ( cx > cw ) codes |= RIGHT;
		if ( cy < -cw ) codes |= BELOW;
		if ( cy > cw ) codes |= ABOVE;
		m.flags = codes;
		if ( !( codes & NEAR_PLANE ) ) ::project( m, cx, cy, cw, screen );
	}
	FORCE_INLINE pod::Vector4f clipOf( const pod::Matrix4f& m, const pod::Vector3f& p ) { return limen::matrix::multiply( m, pod::Vector4f{ p.x, p.y, p.z, 1.0f } ); }
	// whether two of one struct (each zeroed before it was filled) hold the same, word by word: memcmp on the SH4 went a byte at a time, 2% of a busy frame
	template<typename T> FORCE_INLINE bool sameWords( const T& a, const T& b ) {
		static_assert( sizeof( T ) % 4 == 0 && alignof( T ) >= 4, "compared a word at a time" );
		const uint32_t* x = (const uint32_t*) (const void*) &a; const uint32_t* y = (const uint32_t*) (const void*) &b;
		for ( size_t i = 0; i < sizeof( T ) / 4; ++i ) if ( x[i] != y[i] ) return false;
		return true;
	}
	// what a clip matrix sees, as planes of the world's places (a point's distance, facing in): past the left, right, bottom and top edges and the near
	// plane (as ::inside reads it); none far. A sphere wholly inside all of them has every point of it on the screen's side of each, one wholly outside
	// one none
	struct Frustum {
		pod::Vector4f planes[5];
		explicit Frustum( const pod::Matrix4f& m ) {
			for ( int c = 0; c < 4; ++c ) {
				const float x = m( 0, c ), y = m( 1, c ), z = m( 2, c ), w = m( 3, c );
				planes[0][c] = w + x; planes[1][c] = w - x; planes[2][c] = w + y; planes[3][c] = w - y; planes[4][c] = ::inside( z, w );
			}
			for ( auto& p : planes ) {
				const float l = std::sqrt( p.x * p.x + p.y * p.y + p.z * p.z );
				if ( l > 0.0f ) p = p * ( 1.0f / l );
			}
		}
		// 1: wholly inside, 0: wholly outside one, -1: across one
		int8_t holds( const pod::Vector3f& c, float r ) const {
			int8_t out = 1;
			for ( const auto& p : planes ) {
				const float d = p.x * c.x + p.y * c.y + p.z * c.z + p.w;
				if ( d < -r ) return 0;
				if ( d < r ) out = -1;
			}
			return out;
		}
	};
	// points through one matrix, loaded into the SH4's XMTRX once (clipOf loads it for each, after aligning a copy of it): nothing between two of them may
	// load another
	struct Through {
		const pod::Matrix4f& m;
		explicit Through( const pod::Matrix4f& m ) : m( m ) {
		#if LIMEN_USE_SH4ZAM
			shz_xmtrx_load_unaligned_4x4( &m[0] );
		#endif
		}
		FORCE_INLINE pod::Vector4f operator()( const pod::Vector3f& p ) const {
		#if LIMEN_USE_SH4ZAM
			shz_vec4_t in; in.x = p.x; in.y = p.y; in.z = p.z; in.w = 1.0f;
			const shz_vec4_t c = shz_xmtrx_transform_vec4( in );
			return { c.x, c.y, c.z, c.w };
		#else
			return ::clipOf( m, p );
		#endif
		}
	};

	// a mesh attribute of a draw (ext::pvr::Attribute), read as the floats it stands for as limen::mesh::read does: a quantized one's integers through its
	// scale and offset, the engine's older 16-bit quantization (unsigned, not quantized) and halves as IEEE halves, bytes over 255
	Attribute attributeOf( const limen::Mesh::View& view, const char* name, size_t first ) {
		Attribute a;
		for ( const auto& attribute : view.attributes ) {
			if ( attribute.attribute.descriptor.name != name || !attribute.valid() ) continue;
			a.data = (const uint8_t*) attribute.data( first );
			a.stride = attribute.stride();
			a.type = attribute.type();
			a.components = (uint32_t) attribute.components();
			const auto& descriptor = attribute.attribute.descriptor;
			a.quantized = descriptor.quantized();
			a.octahedral = descriptor.encoding == limen::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL;
			if ( a.quantized ) for ( int c = 0; c < 4; ++c ) { a.scale[c] = descriptor.quantization->scale[c]; a.offset[c] = descriptor.quantization->offset[c]; }
			break;
		}
		return a;
	}
	// a quantized position's: its integers as they are, the matrix given them turning them into what they stand for (dequantizing(): times it)
	Attribute integersOf( const Attribute& a ) { Attribute raw = a; raw.quantized = false; return raw; }
	pod::Matrix4f dequantizing( const Attribute& a ) {
		pod::Matrix4f m = limen::matrix::identity();
		m[0] = a.scale[0]; m[5] = a.scale[1]; m[10] = a.scale[2];
		m[12] = a.offset[0]; m[13] = a.offset[1]; m[14] = a.offset[2];
		return m;
	}
	FORCE_INLINE float half( uint16_t h ) {
		const uint32_t sign = (uint32_t) ( h & 0x8000 ) << 16;
		const int32_t em = h & 0x7fff;
		int32_t r = ( em + ( 112 << 10 ) ) << 13;
		r = em < ( 1 << 10 ) ? 0 : r;
		r += em >= ( 31 << 10 ) ? ( 112 << 23 ) : 0;
		const uint32_t bits = sign | (uint32_t) r;
		float f;
		memcpy( &f, &bits, sizeof( f ) );
		return f;
	}
	FORCE_INLINE void fetch( const Attribute& a, size_t i, float* out, uint32_t n ) {
		const uint8_t* p = a.data + a.stride * i;
		if ( a.octahedral ) { // (a normal folded onto an octahedron: limen::mesh::unfold)
			float v[3];
			if ( a.type == Type::SHORT ) limen::mesh::unfold( ( (const int16_t*) p )[0] * ( 1.0f / 32767.0f ), ( (const int16_t*) p )[1] * ( 1.0f / 32767.0f ), v );
			else limen::mesh::unfold( ( (const int8_t*) p )[0] * ( 1.0f / 127.0f ), ( (const int8_t*) p )[1] * ( 1.0f / 127.0f ), v );
			for ( uint32_t c = 0; c < n && c < 3; ++c ) out[c] = v[c];
			return;
		}
		const uint32_t k = std::min( n, a.components );
		switch ( a.type ) {
			case Type::FLOAT: for ( uint32_t c = 0; c < k; ++c ) out[c] = ( (const float*) p )[c]; break;
			case Type::SHORT:
				if ( a.quantized ) for ( uint32_t c = 0; c < k; ++c ) out[c] = ( (const int16_t*) p )[c] * a.scale[c] + a.offset[c];
				else for ( uint32_t c = 0; c < k; ++c ) out[c] = ( (const int16_t*) p )[c];
				break;
			case Type::USHORT:
				if ( a.quantized ) for ( uint32_t c = 0; c < k; ++c ) out[c] = ( (const uint16_t*) p )[c] * a.scale[c] + a.offset[c];
				else for ( uint32_t c = 0; c < k; ++c ) out[c] = ::half( ( (const uint16_t*) p )[c] );
				break;
			case Type::HALF: for ( uint32_t c = 0; c < k; ++c ) out[c] = ::half( ( (const uint16_t*) p )[c] ); break;
			case Type::UBYTE:
				if ( a.quantized ) for ( uint32_t c = 0; c < k; ++c ) out[c] = p[c] * a.scale[c] + a.offset[c];
				else for ( uint32_t c = 0; c < k; ++c ) out[c] = p[c] / 255.0f;
				break;
			case Type::BFLOAT: for ( uint32_t c = 0; c < k; ++c ) { const uint32_t bits = (uint32_t) ( (const uint16_t*) p )[c] << 16; memcpy( &out[c], &bits, 4 ); } break;
			default: break;
		}
	}
	// the kinds a vertex is read as most (floats; a quantized mesh's 16-bit integers: what is minified) without the general one's switch and loop, `n`
	// (2 or 3) of them; the rest through it
	template<uint32_t n> FORCE_INLINE void fetchOf( const Attribute& a, size_t i, float* out ) {
		const uint8_t* p = a.data + a.stride * i;
		if ( a.components >= n && !a.octahedral ) {
			if ( a.type == Type::FLOAT ) {
				const float* f = (const float*) p;
				out[0] = f[0]; out[1] = f[1]; if constexpr ( n > 2 ) out[2] = f[2];
				return;
			}
			if ( a.type == Type::SHORT ) {
				const int16_t* q = (const int16_t*) p;
				if ( a.quantized ) {
					out[0] = q[0] * a.scale[0] + a.offset[0]; out[1] = q[1] * a.scale[1] + a.offset[1];
					if constexpr ( n > 2 ) out[2] = q[2] * a.scale[2] + a.offset[2];
				} else {
					out[0] = q[0]; out[1] = q[1]; if constexpr ( n > 2 ) out[2] = q[2];
				}
				return;
			}
		}
		::fetch( a, i, out, n );
	}
	FORCE_INLINE uint32_t indexAt( const uint8_t* indices, size_t stride, size_t i ) {
		switch ( stride ) {
			case 2: return ( (const uint16_t*) indices )[i];
			case 1: return indices[i];
			default: return ( (const uint32_t*) indices )[i];
		}
	}
	// a draw's next triangle from `t` on, its corners in `i`: three indices each, or along its strips (limen::mesh::Topology::STRIP: none across an end or with
	// two corners the same, every other one turned back, a strip starting at an even place); false past its last
	FORCE_INLINE bool nextTriangle( const Attribute& indices, size_t n, bool strips, size_t& t, uint32_t i[3] ) {
		if ( !strips ) {
			if ( t + 2 >= n ) return false;
			i[0] = ::indexAt( indices.data, indices.stride, t ); i[1] = ::indexAt( indices.data, indices.stride, t + 1 ); i[2] = ::indexAt( indices.data, indices.stride, t + 2 );
			t += 3;
			return true;
		}
		const uint32_t end = (uint32_t) limen::mesh::restartOf( indices.stride );
		for ( ; t + 2 < n; ++t ) {
			const uint32_t a = ::indexAt( indices.data, indices.stride, t ), b = ::indexAt( indices.data, indices.stride, t + 1 ), c = ::indexAt( indices.data, indices.stride, t + 2 );
			if ( a == end || b == end || c == end || a == b || b == c || a == c ) continue;
			const bool odd = t & 1;
			i[0] = odd ? b : a; i[1] = odd ? a : b; i[2] = c;
			++t;
			return true;
		}
		return false;
	}
	// a colour attribute as packed ARGB: bytes as they are, else 0-1 each
	FORCE_INLINE uint32_t colorAt( const Attribute& a, size_t i ) {
		if ( a.type == Type::UBYTE ) {
			const uint8_t* p = a.data + a.stride * i;
			return ( (uint32_t) ( a.components > 3 ? p[3] : 255 ) << 24 ) | ( (uint32_t) p[0] << 16 ) | ( (uint32_t) p[1] << 8 ) | p[2];
		}
		float c[4] = { 1, 1, 1, 1 };
		::fetch( a, i, c, 4 );
		return ext::pvr::argb( c[0], c[1], c[2], c[3] );
	}
	FORCE_INLINE uint32_t argbOf( const pod::Vector4f& c ) { return ext::pvr::argb( c.x, c.y, c.z, c.w ); }
	// a packed colour times a hue (each at most 1)
	FORCE_INLINE uint32_t tinted( uint32_t argb, const pod::Vector4f& hue ) {
		return ( argb & 0xFF000000u ) | ( (uint32_t) ( ( ( argb >> 16 ) & 255 ) * hue.x ) << 16 ) | ( (uint32_t) ( ( ( argb >> 8 ) & 255 ) * hue.y ) << 8 ) | (uint32_t) ( ( argb & 255 ) * hue.z );
	}

	// what one pass of a draw is drawn with, and which of its UVs it reads (and, vertex fogged, the table its vertices' fog is read from)
	struct Pass {
		Header header;
		List list = List::OP;
		Cull cull = Cull::NONE;
		bool st = false;
		const FogTable* fog = NULL;
		float fogScale = 0;
		const struct Shade* shade = NULL;
	};
	// a draw's vertices lit as they are first sent (what is behind the eye, off the screen or facing away is never lit): where its positions and normals are,
	// its lights; without a lightmap its colour is lit (with the ambient), with one its offset colour has the lights that move
	enum : uint32_t { UNLIT = 32 }; // (a transformed vertex's word 0, past its codes: not lit yet)

	// a map's square in the world along a light (its axes across the light, where its middle is along them, its side): render-to-texture shadows' and shadow maps'
	struct Projection { pod::Vector3f u = {}, v = {}, light = {}; float u0 = 0, v0 = 0, size = 16; };
	FORCE_INLINE pod::Vector2f onMap( const Projection& p, const pod::Vector3f& w ) { return { ( limen::vector::dot( w, p.u ) - p.u0 ) / p.size + 0.5f, ( limen::vector::dot( w, p.v ) - p.v0 ) / p.size + 0.5f }; }
	// the same from an object's space (its model matrix, column by column), `scale` times: the two rows that take a place there straight to it, and the
	// light's way there (how a normal there looks at it, unturned: n . (M^T l) = (M n) . l)
	struct ObjectOnMap { float s[4], t[4]; pod::Vector3f light; };
	ObjectOnMap onMapOf( const Projection& p, const pod::Matrix4f& m, float scale ) {
		ObjectOnMap o;
		const float k = scale / p.size;
		for ( int c = 0; c < 4; ++c ) {
			o.s[c] = ( m[c * 4] * p.u.x + m[c * 4 + 1] * p.u.y + m[c * 4 + 2] * p.u.z ) * k;
			o.t[c] = ( m[c * 4] * p.v.x + m[c * 4 + 1] * p.v.y + m[c * 4 + 2] * p.v.z ) * k;
		}
		o.s[3] += ( 0.5f - p.u0 / p.size ) * scale;
		o.t[3] += ( 0.5f - p.v0 / p.size ) * scale;
		for ( int c = 0; c < 3; ++c ) o.light[c] = m[c * 4] * p.light.x + m[c * 4 + 1] * p.light.y + m[c * 4 + 2] * p.light.z;
		return o;
	}
	FORCE_INLINE pod::Vector2f onMap( const ObjectOnMap& o, const float* p ) {
		return { o.s[0] * p[0] + o.s[1] * p[1] + o.s[2] * p[2] + o.s[3], o.t[0] * p[0] + o.t[1] * p[1] + o.t[2] * p[2] + o.t[3] };
	}
	// along the light casting shadows that gives `eye` the most (a sun's way, or from the light to the eye), `size` metres round the eye, snapped to its texels
	// so what it shows does not crawl as the eye moves; the light's place in LIGHTS, -1: none
	int32_t projectionOf( Projection& p, const pod::Light* lights, size_t count, const pod::Vector3f& eye, float size, uint32_t side ) {
		const int strongest = limen::mesh::Lighting::strongest( lights, count, eye, 0.0f, true );
		if ( strongest < 0 ) return -1;
		pod::Vector3f light = std::abs( lights[strongest].type ) == limen::LightBehavior::DIRECTIONAL ? lights[strongest].direction : eye - lights[strongest].position;
		const float l = limen::vector::dot( light, light );
		if ( !( l > 1.0e-8f ) ) return -1;
		light = light * ( 1.0f / std::sqrt( l ) );
		const pod::Vector3f across = std::fabs( light.y ) > 0.9f ? pod::Vector3f{ 0, 0, 1 } : pod::Vector3f{ 0, 1, 0 };
		p.u = limen::vector::normalize( limen::vector::cross( light, across ) );
		p.v = limen::vector::cross( p.u, light );
		p.light = light;
		p.size = size;
		const float texel = size / side;
		p.u0 = std::floor( limen::vector::dot( eye, p.u ) / texel ) * texel;
		p.v0 = std::floor( limen::vector::dot( eye, p.v ) / texel ) * texel;
		return strongest;
	}

	// shadow maps: the depth along the strongest light of what is nearest it, in a map round the eye drawn by the SH4 (limen::raster), filled as a frame's casters
	// are drawn and read by the next frame's vertices (two: one drawn while the other is read)
	// (depths as 16 bits over RANGE metres either side of the eye along the light: a few millimetres a step, half a float map's memory)
	struct DepthMap {
		static constexpr float RANGE = 64.0f;
		limen::raster::Buffer<uint16_t> depth;
		Projection projection;
		float near = 0, scale = 1; // (a depth along the light: ( d - near ) * scale)
		int32_t light = -1;
		float bias = 0;
		bool valid = false;
		FORCE_INLINE float stepOf( float d ) const { return std::clamp( ( d - near ) * scale, 0.0f, 65535.0f ); }
	};
	DepthMap depthMaps[2];
	uint32_t drawingMap = 0;
	// a map begun round the eye along the light that gives it the most (MAP_SIZE metres square, a texel MAP_SIZE / DEPTH_SIDE across), all of it far; false: no light
	constexpr float MAP_SIZE = 16.0f;
	constexpr uint32_t MAP_SIDE = 128, DEPTH_SIDE = 128;
	bool startMap( DepthMap& map, const pod::Light* lights, size_t count, const pod::Vector3f& eye ) {
		map.valid = false;
		if ( ( map.light = ::projectionOf( map.projection, lights, count, eye, MAP_SIZE, DEPTH_SIDE ) ) < 0 ) return false;
		map.depth.resize( DEPTH_SIDE, DEPTH_SIDE, 0xFFFF );
		map.near = limen::vector::dot( eye, map.projection.light ) - DepthMap::RANGE;
		map.scale = 65535.0f / ( 2.0f * DepthMap::RANGE );
		map.bias = 2.0f * MAP_SIZE / DEPTH_SIDE;
		return map.valid = true;
	}
	// how much of its light reaches a place in the world: the four texels round it, each lit when nothing in it is nearer the light than the place, less a bias
	float visibilityOf( const DepthMap& map, const pod::Vector3f& w ) {
		const pod::Vector2f st = ::onMap( map.projection, w );
		const float side = (float) map.depth.width, x = st.x * side - 0.5f, y = st.y * side - 0.5f;
		if ( !( x >= 0.0f && y >= 0.0f && x < side - 1.0f && y < side - 1.0f ) ) return 1.0f;
		const int ix = (int) x, iy = (int) y;
		const float fx = x - ix, fy = y - iy, d = map.stepOf( limen::vector::dot( w, map.projection.light ) - map.bias );
		const float a = d <= map.depth.at( ix, iy ) ? 1.0f : 0.0f, b = d <= map.depth.at( ix + 1, iy ) ? 1.0f : 0.0f;
		const float c = d <= map.depth.at( ix, iy + 1 ) ? 1.0f : 0.0f, e = d <= map.depth.at( ix + 1, iy + 1 ) ? 1.0f : 0.0f;
		return ( a + ( b - a ) * fx ) * ( 1.0f - fy ) + ( c + ( e - c ) * fx ) * fy;
	}
	// a triangle (its corners in the world) drawn into a map: its depth along the light, the nearest kept. Floats stepped over its bounds, not limen::raster's
	// 64-bit edges (the SH4 multiplies those in software, and a map's triangles are a few texels each, their shared edges drawn twice no harm to a minimum)
	void rasterize( DepthMap& map, const pod::Vector3f& wa, const pod::Vector3f& wb, const pod::Vector3f& wc ) {
		const float side = (float) map.depth.width;
		float x[3], y[3], z[3];
		const pod::Vector3f* w[3] = { &wa, &wb, &wc };
		for ( int k = 0; k < 3; ++k ) {
			const pod::Vector2f st = ::onMap( map.projection, *w[k] );
			x[k] = st.x * side; y[k] = st.y * side; z[k] = map.stepOf( limen::vector::dot( *w[k], map.projection.light ) );
		}
		const float area = ( x[1] - x[0] ) * ( y[2] - y[0] ) - ( y[1] - y[0] ) * ( x[2] - x[0] );
		if ( !( std::fabs( area ) > 1.0e-6f ) ) return;
		const int x0 = std::max( 0, (int) std::floor( std::min( { x[0], x[1], x[2] } ) ) ), x1 = std::min( (int) map.depth.width - 1, (int) std::ceil( std::max( { x[0], x[1], x[2] } ) ) );
		const int y0 = std::max( 0, (int) std::floor( std::min( { y[0], y[1], y[2] } ) ) ), y1 = std::min( (int) map.depth.height - 1, (int) std::ceil( std::max( { y[0], y[1], y[2] } ) ) );
		if ( x0 > x1 || y0 > y1 ) return;
		// the corners' weights at a texel's middle (over the area, so each is 0-1 inside), and how they change a texel across and down
		const float inv = 1.0f / area;
		const float ax = ( y[1] - y[2] ) * inv, ay = ( x[2] - x[1] ) * inv, bx = ( y[2] - y[0] ) * inv, by = ( x[0] - x[2] ) * inv;
		const float px = x0 + 0.5f, py = y0 + 0.5f;
		float rowA = ( ( x[2] - x[1] ) * ( py - y[1] ) - ( y[2] - y[1] ) * ( px - x[1] ) ) * inv, rowB = ( ( x[0] - x[2] ) * ( py - y[2] ) - ( y[0] - y[2] ) * ( px - x[2] ) ) * inv;
		for ( int ty = y0; ty <= y1; ++ty, rowA += ay, rowB += by ) {
			float a = rowA, b = rowB;
			uint16_t* row = &map.depth.at( 0, ty );
			for ( int tx = x0; tx <= x1; ++tx, a += ax, b += bx ) {
				const float c = 1.0f - a - b;
				if ( a < 0.0f || b < 0.0f || c < 0.0f ) continue;
				const float d = a * z[0] + b * z[1] + c * z[2];
				if ( d < row[tx] ) row[tx] = (uint16_t) d;
			}
		}
	}

	struct Shade {
		Attribute from, turned;
		const limen::mesh::Lighting* lighting = NULL;
		bool lit = false;
		bool floats = false; // (both read as they are: floats, three or more)
		const DepthMap* map = NULL; // (the shadowed light's, and where the object is in the world)
		const pod::Matrix4f* model = NULL;
		uint32_t* kept = NULL; // (its vertices' light as lit before, KEPT once it is: read instead of lit again, written as it is lit)
	};
	enum : uint32_t { KEPT = 0xFF000000u }; // (over a kept light's RGB)
	size_t litVertices = 0; // (this frame's light() calls: State::counts.lit)
	// a vertex given its light (limen::mesh::displayedRGB): its colour lit, or (a lightmap's) its offset colour
	FORCE_INLINE void shine( Transformed& m, uint32_t rgb, bool lit ) {
		Vertex& v = *(Vertex*) &m;
		if ( lit ) v.argb = limen::mesh::lit( v.argb, rgb );
		else v.oargb |= limen::mesh::lit( 0x00FFFFFFu, rgb );
	}
	SENDING void light( Transformed& m, uint32_t index, const Shade& shade ) {
		if ( shade.kept && ( shade.kept[index] & KEPT ) ) { m.words[0] &= ~UNLIT; ::shine( m, shade.kept[index], shade.lit ); return; } // (prepared so: not here)
		++litVertices;
		m.words[0] &= ~UNLIT;
		pod::Vector3f p, n;
		if ( shade.floats ) {
			p = *(const pod::Vector3f*) ( shade.from.data + shade.from.stride * index );
			n = *(const pod::Vector3f*) ( shade.turned.data + shade.turned.stride * index );
		} else {
			float a[3] = { 0, 0, 0 }, b[3] = { 0, 0, 0 };
			::fetchOf<3>( shade.from, index, a );
			::fetchOf<3>( shade.turned, index, b );
			p = { a[0], a[1], a[2] }; n = { b[0], b[1], b[2] };
		}
		float visibility = 1.0f;
		if ( shade.map ) {
			const pod::Vector4f w = ::clipOf( *shade.model, p );
			visibility = ::visibilityOf( *shade.map, { w.x, w.y, w.z } );
		}
		const uint32_t rgb = limen::mesh::displayedRGB( shade.lighting->at( p, n, visibility ) );
		if ( shade.kept ) shade.kept[index] = rgb | KEPT;
		::shine( m, rgb, shade.lit );
	}
	// (what the strips' loop holds of it: a test and a call, its kept light given as its vertices were prepared; the light's own code apart, so the loop
	// keeps its registers)
	FORCE_INLINE void shaded( const Pass& pass, const Transformed* transformed, uint32_t index ) {
		if ( !pass.shade || !( transformed[index].words[0] & UNLIT ) ) return;
		::light( const_cast<Transformed&>( transformed[index] ), index, *pass.shade );
	}

	// twice a triangle's area on the screen, in pixels (> 0: clockwise, y down), and what is under it is none: a triangle of no area draws a bright line
	// on the console (an emulator draws nothing), and with culling off it can fill whole rows of tiles
	constexpr float DEGENERATE = 0.01f;
	FORCE_INLINE float areaOf( const Vertex& a, const Vertex& b, const Vertex& c ) { return ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x ); }
	// whether the PVR would draw it: of an area, and facing as it does (its CW is clockwise on the screen, y down)
	FORCE_INLINE bool facing( const Vertex& a, const Vertex& b, const Vertex& c, Cull cull ) {
		const float area = ::areaOf( a, b, c );
		if ( !( std::fabs( area ) >= DEGENERATE ) ) return false;
		if ( cull != Cull::CW && cull != Cull::CCW ) return true;
		return cull == Cull::CW ? area < 0.0f : area > 0.0f;
	}
	// (word by word: at -Os a memcpy of it is a call; all of it written, so on the SH4 its cache line is taken without reading it from memory first)
	FORCE_INLINE void put( Parameter* to, const Transformed& m, const Extra* st, bool last ) {
	#if LIMEN_USE_SH4ZAM
		shz_dcache_alloc_line( to );
	#endif
		const uint32_t* from = m.words;
		uint32_t* words = to->words;
		words[0] = last ? pcw::VERTEX | pcw::END_OF_STRIP : pcw::VERTEX;
		words[1] = from[1]; words[2] = from[2]; words[3] = from[3];
		if ( st ) { const uint32_t* lightmap = (const uint32_t*) &st->s; words[4] = lightmap[0]; words[5] = lightmap[1]; }
		else { words[4] = from[4]; words[5] = from[5]; }
		words[6] = from[6]; words[7] = from[7];
	}

	// a triangle across the near plane: cut there (a triangle or a quad left), sent as one strip
	struct Cut { pod::Vector4f clip; pod::Vector2f uv, st; pod::Vector4f color, offset; };
	Cut cutOf( const Transformed& m, const Extra& e ) {
		const Vertex& v = vertexOf( m );
		Cut c{ { e.cx, e.cy, e.cz, e.cw }, { v.u, v.v }, { e.s, e.t } };
		for ( int k = 0; k < 4; ++k ) { c.color[k] = ( v.argb >> ( 8 * k ) ) & 255; c.offset[k] = ( v.oargb >> ( 8 * k ) ) & 255; }
		return c;
	}
	// a convex polygon cut by a plane: what is on its side (`d`, each corner's distance from it, >= 0), into `out` (a corner more at most); how many corners
	uint32_t clipBy( const Cut* in, uint32_t n, const float* d, Cut* out ) {
		uint32_t m = 0;
		for ( uint32_t e = 0; e < n; ++e ) {
			const uint32_t f = ( e + 1 ) % n;
			if ( d[e] >= 0 ) out[m++] = in[e];
			if ( ( d[e] >= 0 ) == ( d[f] >= 0 ) ) continue;
			const float t = d[e] / ( d[e] - d[f] );
			out[m++] = { limen::vector::mix( in[e].clip, in[f].clip, t ), limen::vector::mix( in[e].uv, in[f].uv, t ), limen::vector::mix( in[e].st, in[f].st, t ), limen::vector::mix( in[e].color, in[f].color, t ), limen::vector::mix( in[e].offset, in[f].offset, t ) };
		}
		return m;
	}
	// a convex polygon in front of the near plane (8 corners at most), sent as one strip: 0 1 n-1 2 n-2 ... (its every other triangle turned back, so all
	// wind as it does)
	constexpr uint32_t POLYGON = 8;
	size_t polygon( ParameterList& list, const Pass& pass, const Cut* corners, uint32_t n, const Screen& screen ) {
		Vertex left[POLYGON];
		for ( uint32_t i = 0; i < n; ++i ) {
			if ( !( corners[i].clip.w > 1.0e-6f ) ) return 0;
			Vertex& v = left[i];
			v.flags = pcw::VERTEX;
			::project( v, corners[i].clip.x, corners[i].clip.y, corners[i].clip.w, screen );
			v.u = pass.st ? corners[i].st.x : corners[i].uv.x; v.v = pass.st ? corners[i].st.y : corners[i].uv.y;
			v.argb = v.oargb = 0;
			for ( int k = 0; k < 4; ++k ) {
				v.argb |= (uint32_t) ( std::clamp( corners[i].color[k], 0.0f, 255.0f ) + 0.5f ) << ( 8 * k );
				v.oargb |= (uint32_t) ( std::clamp( corners[i].offset[k], 0.0f, 255.0f ) + 0.5f ) << ( 8 * k );
			}
			if ( pass.fog ) v.oargb = ( v.oargb & 0x00FFFFFFu ) | (uint32_t) pass.fog->at( v.z, pass.fogScale ) << 24; // (its fog at its own depth)
		}
		// (a corner on the line between its neighbours, as where a plane cuts at a corner: the strip would have a triangle of no area)
		for ( uint32_t i = 0; n > 3 && i < n; ) {
			if ( std::fabs( ::areaOf( left[( i + n - 1 ) % n], left[i], left[( i + 1 ) % n] ) ) < DEGENERATE ) { for ( uint32_t k = i; k + 1 < n; ++k ) left[k] = left[k + 1]; --n; }
			else ++i;
		}
		if ( n < 3 || !::facing( left[0], left[1], left[2], pass.cull ) ) return 0;
		Parameter* to = list.grow( n );
		for ( uint32_t i = 0, lo = 1, hi = n - 1; i < n; ++i ) {
			to[i] = Parameter( left[i == 0 ? 0 : ( i & 1 ? lo++ : hi-- )] );
			if ( i + 1 == n ) to[i].words[0] |= pcw::END_OF_STRIP;
		}
		return n;
	}
	size_t cut( ParameterList& list, const Pass& pass, const Transformed* transformed, const Extra* extra, uint32_t ia, uint32_t ib, uint32_t ic, const Screen& screen ) {
		const Cut in[3] = { cutOf( transformed[ia], extra[ia] ), cutOf( transformed[ib], extra[ib] ), cutOf( transformed[ic], extra[ic] ) };
		float d[3];
		for ( int i = 0; i < 3; ++i ) d[i] = ::inside( in[i].clip.z, in[i].clip.w );
		Cut out[4];
		const uint32_t n = ::clipBy( in, 3, d, out );
		return n < 3 ? 0 : ::polygon( list, pass, out, n, screen );
	}
	// a triangle of transformed vertices: not sent behind the eye, off the screen or facing away, cut at the near plane; how many vertices it sent
	FORCE_INLINE size_t triangle( ParameterList& out, const Pass& pass, const Transformed* transformed, const Extra* extra, uint32_t ia, uint32_t ib, uint32_t ic, const Screen& screen ) {
		const Transformed& a = transformed[ia];
		const Transformed& b = transformed[ib];
		const Transformed& c = transformed[ic];
		const uint8_t all = codesOf( a ) & codesOf( b ) & codesOf( c ), any = codesOf( a ) | codesOf( b ) | codesOf( c );
		if ( all & NEAR_PLANE ) return 0; // behind the eye
		if ( any & NEAR_PLANE ) { ::shaded( pass, transformed, ia ); ::shaded( pass, transformed, ib ); ::shaded( pass, transformed, ic ); return ::cut( out, pass, transformed, extra, ia, ib, ic, screen ); }
		if ( all & OUTSIDE ) return 0; // past one edge of the screen
		if ( !::facing( vertexOf( a ), vertexOf( b ), vertexOf( c ), pass.cull ) ) return 0;
		::shaded( pass, transformed, ia ); ::shaded( pass, transformed, ib ); ::shaded( pass, transformed, ic );
		Parameter* to = out.grow( 3 );
		::put( to, a, pass.st ? &extra[ia] : NULL, false );
		::put( to + 1, b, pass.st ? &extra[ib] : NULL, false );
		::put( to + 2, c, pass.st ? &extra[ic] : NULL, true );
		return 3;
	}

	// a draw's strips (restarts of ~0 between them): each triangle tested as a list's is, the ones kept sent as strips again, a strip broken where one is not;
	// culled, a strip that would begin on an odd triangle (its area the other way to the PVR, which takes a strip's first as even) has that one sent alone,
	// its first two corners swapped, and begins at the next (not led by its first vertex twice: a triangle of no area) (16- or 32-bit indices, an end all
	// ones of its size)
	template<typename I> FORCE_INLINE size_t stripsOf( ParameterList& out, const Pass& pass, const Transformed* transformed, const Extra* extra, const I* strip, size_t n, const Screen& screen ) {
		size_t sent = 0;
		const bool culls = pass.cull == Cull::CW || pass.cull == Cull::CCW, keepClockwise = pass.cull == Cull::CCW;
		for ( size_t start = 0; start < n; ) {
			size_t end = start;
			while ( end < n && strip[end] != (I) ~0u ) ++end;
			bool open = false; // (the triangle before was sent: the list's last vertex is its strip's)
			for ( size_t j = start + 2; j < end; ++j ) {
				if ( j + 2 < end ) __builtin_prefetch( &transformed[strip[j + 2]] ); // (the vertex two along: its line on its way while this one is tested)
				const bool odd = ( j - start ) & 1;
				const uint32_t i0 = strip[j - 2], i1 = strip[j - 1], i2 = strip[j];
				const Transformed& m0 = transformed[i0];
				const Transformed& m1 = transformed[i1];
				const Transformed& m2 = transformed[i2];
				const uint8_t c0 = codesOf( m0 ), c1 = codesOf( m1 ), c2 = codesOf( m2 );
				const uint8_t all = c0 & c1 & c2, any = c0 | c1 | c2;
				bool kept = !( all & ( NEAR_PLANE | OUTSIDE ) );
				if ( kept && ( any & NEAR_PLANE ) ) {
					if ( open ) { out[out.size() - 1].words[0] |= pcw::END_OF_STRIP; open = false; }
					::shaded( pass, transformed, i0 ); ::shaded( pass, transformed, i1 ); ::shaded( pass, transformed, i2 );
					sent += odd ? ::cut( out, pass, transformed, extra, i1, i0, i2, screen ) : ::cut( out, pass, transformed, extra, i0, i1, i2, screen );
					continue;
				}
				if ( kept ) {
					const float area = ::areaOf( vertexOf( m0 ), vertexOf( m1 ), vertexOf( m2 ) ) * ( odd ? -1.0f : 1.0f ); // > 0: clockwise, as the source winds it
					kept = std::fabs( area ) >= DEGENERATE && ( !culls || ( area > 0.0f ? keepClockwise : !keepClockwise ) );
				}
				if ( !kept ) {
					if ( open ) { out[out.size() - 1].words[0] |= pcw::END_OF_STRIP; open = false; }
					continue;
				}
				if ( open ) {
					::shaded( pass, transformed, i2 );
					::put( out.grow( 1 ), m2, pass.st ? &extra[i2] : NULL, false );
					sent += 1;
					continue;
				}
				::shaded( pass, transformed, i0 ); ::shaded( pass, transformed, i1 ); ::shaded( pass, transformed, i2 );
				Parameter* to = out.grow( 3 );
				const bool alone = odd && culls;
				::put( to, alone ? m1 : m0, pass.st ? &extra[alone ? i1 : i0] : NULL, false );
				::put( to + 1, alone ? m0 : m1, pass.st ? &extra[alone ? i0 : i1] : NULL, false );
				::put( to + 2, m2, pass.st ? &extra[i2] : NULL, alone );
				sent += 3;
				open = !alone;
			}
			if ( open ) out[out.size() - 1].words[0] |= pcw::END_OF_STRIP;
			start = end + 1;
		}
		return sent;
	}
	// (16-bit strips, what is sent most, beside the lighting; 32-bit ones, of a draw of 0xFFFF vertices or more, apart)
	SENDING size_t strips( ParameterList& out, const Pass& pass, const Transformed* transformed, const Extra* extra, const uint16_t* strip, size_t n, const Screen& screen ) { return ::stripsOf( out, pass, transformed, extra, strip, n, screen ); }
	size_t strips( ParameterList& out, const Pass& pass, const Transformed* transformed, const Extra* extra, const uint32_t* strip, size_t n, const Screen& screen ) { return ::stripsOf( out, pass, transformed, extra, strip, n, screen ); }

	// the engine's clockwise is as a screen with y down sees it (Vulkan's), and so is the PVR's: the back faces of clockwise fronts wind counter-clockwise (GLdc's mapping too)
	Cull cullOf( const limen::renderer::DrawState& state ) {
		switch ( state.cull ) {
			case limen::renderer::Cull::BACK: return state.clockwise ? Cull::CCW : Cull::CW;
			case limen::renderer::Cull::FRONT: return state.clockwise ? Cull::CW : Cull::CCW;
			default: return Cull::NONE;
		}
	}
	// a scene array as its elements, NULL past its end
	template<typename T> const T* element( const Scene& scene, A array, size_t i ) {
		const auto& bytes = scene.arrays[(size_t) array];
		return ( i + 1 ) * sizeof( T ) <= bytes.size() ? (const T*) bytes.data() + i : NULL;
	}
	// a texture of the scene's (pod::Texture's place in its images) that the PVR can draw
	// (one it holds, in video memory or not: what is known of it, its average)
	const Texture* heldOf( State& s, const Scene& scene, int32_t index ) {
		if ( index < 0 ) return NULL;
		const auto* texture = element<pod::Texture>( scene, A::TEXTURES, index );
		if ( !texture || texture->index < 0 || (size_t) texture->index >= scene.flat.size() ) return NULL;
		return s.textures.get( scene.flat[texture->index] );
	}
	const Texture* textureOf( State& s, const Scene& scene, int32_t index ) {
		const auto* t = ::heldOf( s, scene, index );
		return t && t->memory != vram::NONE ? t : NULL;
	}
	void sample( HeaderDesc& desc, const TextureLayout& layout, const limen::renderer::TextureDesc& from, Shading shading ) {
		desc.texture.enabled = true;
		desc.texture.layout = layout;
		desc.texture.shading = shading;
		desc.texture.filter = from.filter == limen::renderer::TextureFilter::NEAREST ? Filter::NEAREST : Filter::BILINEAR;
		desc.texture.clampU = desc.texture.clampV = from.address == limen::renderer::TextureAddress::CLAMP_TO_EDGE;
		desc.texture.flipU = desc.texture.flipV = from.address == limen::renderer::TextureAddress::MIRRORED_REPEAT;
	}
	void sample( HeaderDesc& desc, const Texture& t, Shading shading ) { ::sample( desc, t.layout, t.desc, shading ); }

	// scratch for the vertices transformed each frame (the renderer's thread's: grown, never shrunk)
	limen::stl::vector<Transformed> transformed;
	limen::stl::vector<Extra> extra;
	void reserve( size_t n ) { if ( transformed.size() < n ) { transformed.resize( n ); extra.resize( n ); } }

	// the sky: the cube's faces, each a quad round the eye where GL's sky (and the deferred shader's ray) has it, behind everything
	void sky( State& s, const View& view, Frame& frame, const Screen& base ) {
		// the map's sky once a face of it is in, else the view's own
		const auto resident = []( const auto* cube ) { if ( cube ) for ( int f = 0; f < 6; ++f ) if ( cube->faceMemory[f] != vram::NONE ) return true; return false; };
		const auto* scene = s.scenes.get( view.scene );
		const auto* cube = scene && scene->sky >= 0 && scene->sky < (int32_t) scene->cubes.size() ? s.textures.get( scene->cubes[scene->sky] ) : NULL;
		if ( !resident( cube ) ) cube = s.textures.get( view.sky );
		if ( !cube || view.camera.count == 0 ) return;
		static const pod::Vector3f axes[6][3] = {
			{ { 1, 0, 0 }, { 0, 0, -1 }, { 0, -1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } },
			{ { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
			{ { 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 } }, { { 0, 0, -1 }, { -1, 0, 0 }, { 0, -1, 0 } },
		};
		static const pod::Vector2f corners[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
		pod::Matrix4f turn = view.camera.eyes[0].view;
		turn[12] = turn[13] = turn[14] = 0; // (its turn only: the sky is as far as anything)
		const pod::Matrix4f clip = limen::matrix::multiply( view.camera.eyes[0].projection, turn );
		Screen screen = base;
		screen.depth = 1.0e-6f; // (behind anything the scene has nearer than 500 km, and the map's sky geometry nearer than 500 m to its camera; its own 1/w kept in proportion)
		auto& out = frame.lists[(uint8_t) List::OP];
		::reserve( 4 );
		for ( int f = 0; f < 6; ++f ) {
			if ( cube->faceMemory[f] == vram::NONE ) continue;
			Pass pass;
			HeaderDesc desc;
			::sample( desc, cube->faces[f], cube->desc, Shading::REPLACE );
			desc.texture.clampU = desc.texture.clampV = true;
			pass.header = compile( desc );
			for ( int k = 0; k < 4; ++k ) {
				const pod::Vector3f p = axes[f][0] + axes[f][1] * ( corners[k].x * 2 - 1 ) + axes[f][2] * ( corners[k].y * 2 - 1 );
				const pod::Vector4f c = ::clipOf( clip, p );
				::make( transformed[k], extra[k], c.x, c.y, c.z, c.w, screen );
				Vertex& v = *(Vertex*) &transformed[k];
				v.u = corners[k].x; v.v = corners[k].y; v.argb = 0xFFFFFFFF; v.oargb = 0;
			}
			*out.grow( 1 ) = Parameter( pass.header );
			++s.counts.headers;
			s.counts.vertices += ::triangle( out, pass, transformed.data(), extra.data(), 0, 1, 2, screen );
			s.counts.vertices += ::triangle( out, pass, transformed.data(), extra.data(), 0, 2, 3, screen );
		}
	}

	// the fog of the water the eye is in, rebuilt when it changes: each channel's light left after a depth is its colour to the depth over `end` (Vulkan's
	// composite), the table the mean of the three, toward 1.5 times its colour (the light the water scatters back), as far as its brightest channel is a 255th
	void underwater( const pod::Vector3f& color, float end, FogTable& fog ) {
		const float key[8] = { color.x, color.y, color.z, end, 0, 0, 0, 0 };
		if ( !memcmp( fog.key, key, sizeof( key ) ) ) return;
		memcpy( fog.key, key, sizeof( key ) );
		const float c[3] = { std::clamp( color.x, 0.01f, 0.99f ), std::clamp( color.y, 0.01f, 0.99f ), std::clamp( color.z, 0.01f, 0.99f ) };
		fog.color = ext::pvr::argb( c[0] * 1.5f, c[1] * 1.5f, c[2] * 1.5f, 1.0f );
		fog.vertexColor = 0xFFFFFFFF; // (a lightmap's pass multiplies what is there: fogged toward one, the fog the first pass left stays)
		const float brightest = std::max( { c[0], c[1], c[2] } );
		fog.make( end * std::min( 32.0f, std::log( 255.0f ) / -std::log( brightest ) ), [&]( float depth ) {
			const float n = depth / end;
			return 1.0f - ( std::pow( c[0], n ) + std::pow( c[1], n ) + std::pow( c[2], n ) ) / 3.0f;
		} );
	}

	// a scene's fog by distance: linearly from `distance.x` to `.y` metres of depth, at most `.z`, toward its colour (as the bytes it is shown as: the map's
	// fog colour; Vulkan's curve shows the same values nearly so); a lightmap's pass fogged toward one, as under water
	void distanced( const pod::Vector3f& color, const pod::Vector3f& distance, FogTable& fog ) {
		const float key[8] = { color.x, color.y, color.z, -2.0f, distance.x, distance.y, distance.z, 1.0f };
		if ( !memcmp( fog.key, key, sizeof( key ) ) ) return;
		memcpy( fog.key, key, sizeof( key ) );
		fog.color = ext::pvr::argb( std::clamp( color.x, 0.0f, 1.0f ), std::clamp( color.y, 0.0f, 1.0f ), std::clamp( color.z, 0.0f, 1.0f ), 1.0f );
		fog.vertexColor = 0xFFFFFFFF;
		fog.make( distance.y * 1.05f, [&]( float depth ) { return std::clamp( ( depth - distance.x ) / ( distance.y - distance.x ), 0.0f, 1.0f ) * std::clamp( distance.z, 0.0f, 1.0f ); } );
	}

	// a convex shape round what casts a shadow, in its object's space: its corners and its faces (each a convex loop of corners), and its edges: each the
	// corners it joins as its first face goes round, and the two faces it is between
	struct Shape {
		static constexpr uint8_t CORNERS = 16, FACES = 10, LOOP = 8, EDGES = 24;
		struct Edge { uint8_t a, b, f, g; };
		struct Edges { Edge edges[EDGES]; uint8_t count = 0; };
		pod::Vector3f corners[CORNERS];
		uint8_t faces[FACES][LOOP], sizes[FACES];
		uint8_t count = 0, faceCount = 0;
		const Edges* edges = NULL;
	};
	// (a kind of shape's edges, found once: its faces are the same whatever its size)
	Shape::Edges edgesOf( const Shape& shape ) {
		Shape::Edges out;
		for ( uint8_t f = 0; f < shape.faceCount; ++f ) for ( uint8_t k = 0; k < shape.sizes[f]; ++k ) {
			const uint8_t a = shape.faces[f][k], b = shape.faces[f][( k + 1 ) % shape.sizes[f]];
			for ( uint8_t g = f + 1; g < shape.faceCount; ++g ) for ( uint8_t j = 0; j < shape.sizes[g]; ++j ) {
				const uint8_t c = shape.faces[g][j], d = shape.faces[g][( j + 1 ) % shape.sizes[g]];
				if ( ( ( a == c && b == d ) || ( a == d && b == c ) ) && out.count < Shape::EDGES ) out.edges[out.count++] = { a, b, f, g };
			}
		}
		return out;
	}
	// its bounds: a box, or (round, `prism`) an eight-sided prism up its y inside the box
	Shape shapeOf( const pod::Vector3f& min, const pod::Vector3f& max, bool prism ) {
		Shape shape;
		if ( !prism ) {
			static const uint8_t faces[6][4] = { { 0, 2, 6, 4 }, { 1, 5, 7, 3 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 1, 3, 2 }, { 4, 6, 7, 5 } }; // (corner i: x i&1, y i&2, z i&4)
			for ( int i = 0; i < 8; ++i ) shape.corners[i] = { i & 1 ? max.x : min.x, i & 2 ? max.y : min.y, i & 4 ? max.z : min.z };
			shape.count = 8;
			for ( int f = 0; f < 6; ++f ) { for ( int k = 0; k < 4; ++k ) shape.faces[f][k] = faces[f][k]; shape.sizes[f] = 4; }
			shape.faceCount = 6;
			static const Shape::Edges edges = ::edgesOf( shape );
			shape.edges = &edges;
			return shape;
		}
		const float cx = ( min.x + max.x ) * 0.5f, cz = ( min.z + max.z ) * 0.5f, rx = ( max.x - min.x ) * 0.5f, rz = ( max.z - min.z ) * 0.5f;
		for ( int k = 0; k < 8; ++k ) {
			const float a = ( k + 0.5f ) * 0.78539816f;
			shape.corners[k] = { cx + rx * std::cos( a ), min.y, cz + rz * std::sin( a ) };
			shape.corners[k + 8] = { cx + rx * std::cos( a ), max.y, cz + rz * std::sin( a ) };
		}
		shape.count = 16;
		for ( int k = 0; k < 8; ++k ) {
			const uint8_t q[4] = { (uint8_t) k, (uint8_t) ( ( k + 1 ) % 8 ), (uint8_t) ( ( k + 1 ) % 8 + 8 ), (uint8_t) ( k + 8 ) };
			for ( int c = 0; c < 4; ++c ) shape.faces[k][c] = q[c];
			shape.sizes[k] = 4;
		}
		for ( int k = 0; k < 8; ++k ) { shape.faces[8][k] = (uint8_t) k; shape.faces[9][k] = (uint8_t) ( k + 8 ); }
		shape.sizes[8] = shape.sizes[9] = 8;
		shape.faceCount = 10;
		static const Shape::Edges edges = ::edgesOf( shape );
		shape.edges = &edges;
		return shape;
	}

	// a caster's shadow volume in the world (Drawable::Item::Cast): the faces of its shape that do not look at its light, a hair past where they are and
	// pushed away from it, and between them a quad on each edge where one kind of face meets the other: what is behind the caster and not the caster (so
	// it is darkened by another's, not its own); and the caster's faces that look at the light, which close it with them (a convex whole). False: none (a
	// corner on its light)
	using Cast = Drawable::Item::Cast;
	constexpr float PAST = 0.02f; // (metres: what is on the shape's faces is not in it)
	bool cast( Cast& out, const pod::Matrix4f& model, const Shape& shape, const pod::Light& light ) {
		out.valid = false;
		const bool directional = std::abs( light.type ) == limen::LightBehavior::DIRECTIONAL;
		const uint8_t n = shape.count;
		out.corners.resize( n ); out.away.resize( n ); out.near.resize( n );
		pod::Vector3f middle = {};
		const ::Through world( model );
		for ( uint8_t i = 0; i < n; ++i ) {
			const pod::Vector4f p = world( shape.corners[i] );
			out.corners[i] = { p.x, p.y, p.z };
			middle += out.corners[i] * ( 1.0f / n );
		}
		for ( uint8_t i = 0; i < n; ++i ) {
			pod::Vector3f away = directional ? light.direction : out.corners[i] - light.position;
			const float l = limen::vector::dot( away, away );
			if ( !( l > 0.0f ) ) return false;
			out.away[i] = away * ( 1.0f / std::sqrt( l ) );
			out.near[i] = out.corners[i] + out.away[i] * PAST;
		}
		bool lit[Shape::FACES];
		for ( uint8_t f = 0; f < shape.faceCount; ++f ) {
			pod::Vector3f centre = {};
			for ( uint8_t k = 0; k < shape.sizes[f]; ++k ) centre += out.near[shape.faces[f][k]] * ( 1.0f / shape.sizes[f] );
			const pod::Vector3f toward = directional ? light.direction * -1.0f : light.position - centre, outward = centre - middle;
			// (one edge on, a wall under a sun overhead, counts as looking at it: it adds nothing, and its sweep would lie on the sides, which the PVR counts twice)
			const float lengths = limen::vector::dot( outward, outward ) * limen::vector::dot( toward, toward );
			const float facing = limen::vector::dot( outward, toward );
			lit[f] = facing >= 0.0f || facing * facing < 1.0e-6f * lengths;
		}
		// (the faces of one kind, `o` along: 0 where they are, n pushed)
		const auto faces = [&]( limen::stl::vector<uint8_t>& into, bool looking, uint8_t o ) {
			for ( uint8_t f = 0; f < shape.faceCount; ++f ) {
				if ( lit[f] != looking ) continue;
				for ( uint8_t k = 1; k + 1 < shape.sizes[f] && into.size() < 96 * 3; ++k ) { into.push_back( shape.faces[f][0] + o ); into.push_back( shape.faces[f][k] + o ); into.push_back( shape.faces[f][k + 1] + o ); }
			}
		};
		auto& sent = out.sent;
		sent.clear();
		faces( sent, false, n );
		// each edge: a quad where one of its faces looks at the light and the other does not
		for ( uint8_t e = 0; shape.edges && e < shape.edges->count; ++e ) {
			const auto& edge = shape.edges->edges[e];
			if ( lit[edge.f] == lit[edge.g] || sent.size() + 6 > 96 * 3 ) continue;
			const uint8_t a = edge.a, b = edge.b;
			sent.push_back( a ); sent.push_back( b ); sent.push_back( b + n ); sent.push_back( a ); sent.push_back( b + n ); sent.push_back( a + n );
		}
		out.closing.clear();
		faces( out.closing, true, 0 );
		faces( sent, false, 0 );
		out.type = light.type; out.position = light.position; out.direction = light.direction;
		out.valid = true;
		return true;
	}
	// a caster's shadow volume, in the opaque modifier list: as it was made (`kept`, made again when its light changed), pushed `length` but no further
	// than the near plane; not sent when the eye is in it, which would turn it inside out (the PVR counts what is in front of a pixel), nor when it is off
	// the screen
	size_t volume( Frame& frame, const pod::Matrix4f& viewProjection, const pod::Matrix4f& model, const pod::Vector3f& min, const pod::Vector3f& max, bool prism, const pod::Light& light, const pod::Vector3f& eye, float length, const Screen& screen, Cast* kept ) {
		static Cast scratch; // (the renderer's thread's)
		Cast* made = kept ? kept : &scratch;
		// (a sun's by its way alone: where it is follows the eye, for its shadow maps' cascades; another's by where it is)
		const bool directional = std::abs( light.type ) == limen::LightBehavior::DIRECTIONAL;
		if ( !kept || !kept->valid || kept->type != light.type || ( directional ? kept->direction != light.direction : kept->position != light.position ) ) {
			if ( !::cast( *made, model, ::shapeOf( min, max, prism ), light ) ) return 0;
		}
		// pushed as far as `length`, but no further than the near plane (where it is linear along the push: each corner's room is one division). How far inside
		// the near plane a place is, as ::inside reads its clip place, is linear in it: a plane of the world's places, the clip matrix's z and w rows as
		// ::inside takes them; along a direction, the plane's own
		pod::Vector4f plane;
		for ( int c = 0; c < 4; ++c ) plane[c] = ::inside( viewProjection( 2, c ), viewProjection( 3, c ) );
		const pod::Vector3f inward = { plane.x, plane.y, plane.z };
		const uint8_t n = (uint8_t) made->corners.size();
		for ( uint8_t i = 0; i < n; ++i ) {
			const float room = limen::vector::dot( inward, made->corners[i] ) + plane.w, toward = limen::vector::dot( inward, made->away[i] );
			if ( room < 0.0f ) return 0;
			if ( toward < 0.0f ) length = std::min( length, 0.95f * room / -toward );
		}
		if ( length < 0.05f ) return 0;
		pod::Vector3f at[2 * Shape::CORNERS]; // (near, then pushed)
		pod::Vector3f lo = { 1e30f, 1e30f, 1e30f }, hi = { -1e30f, -1e30f, -1e30f };
		for ( uint8_t i = 0; i < n; ++i ) {
			at[i] = made->near[i]; at[i + n] = made->corners[i] + made->away[i] * length;
			for ( const auto& p : { at[i], at[i + n] } ) { lo = { std::min( lo.x, p.x ), std::min( lo.y, p.y ), std::min( lo.z, p.z ) }; hi = { std::max( hi.x, p.x ), std::max( hi.y, p.y ), std::max( hi.z, p.z ) }; }
		}
		// the eye inside it (the caster with it closing it): within its box, and on the same side as its middle of every face it has
		if ( lo.x <= eye.x && eye.x <= hi.x && lo.y <= eye.y && eye.y <= hi.y && lo.z <= eye.z && eye.z <= hi.z ) {
			pod::Vector3f centroid = {};
			for ( uint8_t i = 0; i < 2 * n; ++i ) centroid += at[i] * ( 0.5f / n );
			bool inside = true;
			const auto outside = [&]( const uint8_t* t ) {
				const pod::Vector3f& a = at[t[0]];
				const pod::Vector3f normal = limen::vector::cross( at[t[1]] - a, at[t[2]] - a );
				const float side = limen::vector::dot( normal, centroid - a );
				return side != 0.0f && side * limen::vector::dot( normal, eye - a ) < 0.0f;
			};
			// (its far faces and sides: what it is sent as that reaches past the caster; its near faces that do not look at the light are not of the whole)
			for ( size_t t = 0; t + 2 < made->sent.size() && inside; t += 3 ) if ( made->sent[t] >= n || made->sent[t + 1] >= n || made->sent[t + 2] >= n ) inside = !outside( &made->sent[t] );
			for ( size_t t = 0; t + 2 < made->closing.size() && inside; t += 3 ) inside = !outside( &made->closing[t] );
			if ( inside ) return 0;
		}
		// on the screen (not all past one edge)
		float screenAt[2 * Shape::CORNERS][3];
		uint8_t all = OUTSIDE;
		const ::Through onScreen( viewProjection );
		for ( uint8_t i = 0; i < 2 * n; ++i ) {
			const pod::Vector4f c = onScreen( at[i] );
			if ( !( c.w > 1.0e-6f ) ) return 0;
			uint8_t codes = 0;
			if ( c.x < -c.w ) codes |= LEFT;
			if ( c.x > c.w ) codes |= RIGHT;
			if ( c.y < -c.w ) codes |= BELOW;
			if ( c.y > c.w ) codes |= ABOVE;
			all &= codes;
			Vertex v;
			::project( v, c.x, c.y, c.w, screen );
			screenAt[i][0] = v.x; screenAt[i][1] = v.y; screenAt[i][2] = v.z;
		}
		if ( all ) return 0;
		// (the sides seen edge on are of no area on the screen, and cover nothing)
		uint8_t triangles[96][3];
		size_t count = 0;
		for ( size_t t = 0; t + 2 < made->sent.size(); t += 3 ) {
			const uint8_t* corner = &made->sent[t];
			const float* a = screenAt[corner[0]]; const float* b = screenAt[corner[1]]; const float* c = screenAt[corner[2]];
			if ( !( std::fabs( ( b[0] - a[0] ) * ( c[1] - a[1] ) - ( b[1] - a[1] ) * ( c[0] - a[0] ) ) >= DEGENERATE ) ) continue;
			for ( int k = 0; k < 3; ++k ) triangles[count][k] = corner[k];
			++count;
		}
		for ( size_t t = 0; t < count; ++t ) {
			if ( t == 0 ) frame.add( List::OP_MODIFIER, compileVolume( List::OP_MODIFIER, Volume::OTHER ) );
			if ( t + 1 == count ) frame.add( List::OP_MODIFIER, compileVolume( List::OP_MODIFIER, Volume::INCLUDE_LAST ) );
			VolumeTriangle v;
			for ( int k = 0; k < 3; ++k ) { v.a[k] = screenAt[triangles[t][0]][k]; v.b[k] = screenAt[triangles[t][1]][k]; v.c[k] = screenAt[triangles[t][2]][k]; } // (not memcpy: a call at -Os)
			frame.add( List::OP_MODIFIER, v );
		}
		return count;
	}

	// blob shadows: where a caster stands (its bounds' middle across, how far it reaches across, its lowest point), and its texture, a soft dark disc (its
	// middle `scale` 256ths, white past its edge: what is multiplied by it there is as it was)
	struct Blob { float x = 0, z = 0, radius = 0, bottom = 0; };
	bool blobTexture( State& s, uint8_t scale ) {
		auto& b = s.blob;
		if ( b.memory != vram::NONE && b.scale == scale ) return true;
		if ( b.memory != vram::NONE ) s.retired.push_back( { b.memory } );
		b.memory = vram::NONE;
		b.scale = scale;
		constexpr uint32_t SIDE = 32;
		uint8_t rgba[SIDE * SIDE * 4];
		uint16_t texels[SIDE * SIDE];
		for ( uint32_t y = 0; y < SIDE; ++y ) for ( uint32_t x = 0; x < SIDE; ++x ) {
			const float dx = ( x + 0.5f ) / SIDE * 2.0f - 1.0f, dy = ( y + 0.5f ) / SIDE * 2.0f - 1.0f, r2 = std::min( 1.0f, ( dx * dx + dy * dy ) * 1.1f );
			const float dark = ( 1.0f - r2 ) * ( 1.0f - r2 ); // (1 in its middle, 0 at its edge and past it)
			const uint8_t v = (uint8_t) ( 255.0f * ( 1.0f - ( 1.0f - scale / 256.0f ) * dark ) + 0.5f );
			uint8_t* p = &rgba[( y * SIDE + x ) * 4];
			p[0] = p[1] = p[2] = v; p[3] = 255;
		}
		ext::pvr::convert( rgba, SIDE, SIDE, Pixel::RGB565, true, texels );
		b.memory = vram::allocate( sizeof( texels ) );
		if ( b.memory == vram::NONE ) return false;
		vram::write( b.memory, texels, sizeof( texels ) );
		b.layout = { b.memory, (uint16_t) SIDE, (uint16_t) SIDE, Pixel::RGB565 };
		return true;
	}
	// a receiver pass's triangle: its draw's transformed vertices `i` with their own texture coordinates and colours, a hair nearer (tested GEQUAL: its triangles
	// are not the receiver's strips, so their depths differ in the last bits); how it is shown (Shown::CUT: across the near plane, cut there as the draw's
	// own are); one reaching far past `square` (the texture coordinates it changes, from and to: past them a blob's edge or the map's white, drawn over for
	// nothing) cut to it; the header before its first
	enum class Shown : uint8_t { NO, YES, CUT };
	Shown shownOf( const Transformed* transformed, const uint32_t* i, Cull cull ) {
		const uint8_t all = codesOf( transformed[i[0]] ) & codesOf( transformed[i[1]] ) & codesOf( transformed[i[2]] ), any = codesOf( transformed[i[0]] ) | codesOf( transformed[i[1]] ) | codesOf( transformed[i[2]] );
		if ( all & NEAR_PLANE ) return Shown::NO;
		if ( any & NEAR_PLANE ) return Shown::CUT;
		return !( all & OUTSIDE ) && ::facing( vertexOf( transformed[i[0]] ), vertexOf( transformed[i[1]] ), vertexOf( transformed[i[2]] ), cull ) ? Shown::YES : Shown::NO;
	}
	struct Over { float u = 0, v = 0; uint32_t argb = 0, oargb = 0; };
	constexpr float NEARER = 1.0005f;
	size_t over( ParameterList& out, const Header& header, bool& headed, const Transformed* transformed, const Extra* extra, const uint32_t* i, const Over* corners, Shown shown, Cull cull, const Screen& screen, const pod::Vector4f& square ) {
		// (past it by more than half its side: within that, the pixels it would save are not worth the cut)
		const float u0 = std::min( { corners[0].u, corners[1].u, corners[2].u } ), u1 = std::max( { corners[0].u, corners[1].u, corners[2].u } );
		const float v0 = std::min( { corners[0].v, corners[1].v, corners[2].v } ), v1 = std::max( { corners[0].v, corners[1].v, corners[2].v } );
		const float hu = ( square.z - square.x ) * 0.5f, hv = ( square.w - square.y ) * 0.5f;
		const bool wide = u0 < square.x - hu || u1 > square.z + hu || v0 < square.y - hv || v1 > square.w + hv;
		const size_t before = out.size();
		if ( !headed ) *out.grow( 1 ) = Parameter( header );
		if ( shown == Shown::CUT || wide ) {
			Cut a[POLYGON], b[POLYGON];
			for ( int k = 0; k < 3; ++k ) {
				const Extra& e = extra[i[k]];
				a[k].clip = { e.cx, e.cy, e.cz, e.cw }; a[k].uv = { corners[k].u, corners[k].v }; a[k].st = {};
				for ( int c = 0; c < 4; ++c ) { a[k].color[c] = ( corners[k].argb >> ( 8 * c ) ) & 255; a[k].offset[c] = ( corners[k].oargb >> ( 8 * c ) ) & 255; }
			}
			uint32_t n = 3;
			float d[POLYGON];
			const auto by = [&]( auto distance ) {
				for ( uint32_t k = 0; k < n; ++k ) d[k] = distance( a[k] );
				n = ::clipBy( a, n, d, b );
				for ( uint32_t k = 0; k < n; ++k ) a[k] = b[k];
			};
			if ( shown == Shown::CUT ) by( []( const Cut& c ) { return ::inside( c.clip.z, c.clip.w ); } );
			if ( wide ) {
				by( [&]( const Cut& c ) { return c.uv.x - square.x; } ); by( [&]( const Cut& c ) { return square.z - c.uv.x; } );
				by( [&]( const Cut& c ) { return c.uv.y - square.y; } ); by( [&]( const Cut& c ) { return square.w - c.uv.y; } );
			}
			Pass pass;
			pass.cull = cull;
			Screen nearer = screen;
			nearer.depth *= NEARER;
			const size_t sent = n < 3 ? 0 : ::polygon( out, pass, a, n, nearer );
			if ( !sent ) { out.shrink( before ); return 0; }
			headed = true;
			return sent;
		}
		headed = true;
		Parameter* to = out.grow( 3 );
		for ( int k = 0; k < 3; ++k ) {
			Vertex v = vertexOf( transformed[i[k]] );
			v.flags = pcw::VERTEX | ( k == 2 ? pcw::END_OF_STRIP : 0 );
			v.z *= NEARER;
			v.u = corners[k].u; v.v = corners[k].v; v.argb = corners[k].argb; v.oargb = corners[k].oargb;
			to[k] = Parameter( v );
		}
		return 3;
	}
	// a receiver's triangles under blobs drawn again over what is there, multiplied by each one's texture laid on them from above (a vertex's place under its
	// middle), the less the further below the caster's feet a vertex is (none `below` metres under them, nor above them); its triangles walked once
	size_t blobbed( ParameterList& out, const Header& header, const Transformed* transformed, const Extra* extra, const Screen& screen, const pod::Vector3f* worlds, const Attribute& indices, size_t n, bool strips, Cull cull, const Blob* const* blobs, size_t count, float below ) {
		size_t sent = 0;
		bool headed = false;
		uint32_t i[3];
		for ( size_t t = 0; ::nextTriangle( indices, n, strips, t, i ); ) {
			const pod::Vector3f& w0 = worlds[i[0]];
			const pod::Vector3f& w1 = worlds[i[1]];
			const pod::Vector3f& w2 = worlds[i[2]];
			const float x0 = std::min( { w0.x, w1.x, w2.x } ), x1 = std::max( { w0.x, w1.x, w2.x } );
			const float z0 = std::min( { w0.z, w1.z, w2.z } ), z1 = std::max( { w0.z, w1.z, w2.z } );
			const float y0 = std::min( { w0.y, w1.y, w2.y } ), y1 = std::max( { w0.y, w1.y, w2.y } );
			bool tested = false;
			Shown shown = Shown::NO;
			for ( size_t b = 0; b < count; ++b ) {
				const Blob& blob = *blobs[b];
				if ( x1 < blob.x - blob.radius || x0 > blob.x + blob.radius || z1 < blob.z - blob.radius || z0 > blob.z + blob.radius ) continue;
				if ( y0 > blob.bottom + 0.1f || y1 < blob.bottom - below ) continue;
				if ( !tested ) { tested = true; shown = ::shownOf( transformed, i, cull ); }
				if ( shown == Shown::NO ) break;
				Over corners[3];
				for ( int k = 0; k < 3; ++k ) {
					const pod::Vector3f& w = worlds[i[k]];
					corners[k].u = 0.5f + ( w.x - blob.x ) / ( 2.0f * blob.radius );
					corners[k].v = 0.5f + ( w.z - blob.z ) / ( 2.0f * blob.radius );
					const float strength = w.y > blob.bottom + 0.1f ? 0.0f : std::clamp( 1.0f - ( blob.bottom - w.y ) / below, 0.0f, 1.0f );
					const uint32_t c = (uint32_t) ( strength * 255.0f + 0.5f );
					corners[k].argb = 0xFF000000u | ( c << 16 ) | ( c << 8 ) | c; // (texel x strength + (1 - strength): as much of the blob as it is near)
					corners[k].oargb = ( ( 255 - c ) << 16 ) | ( ( 255 - c ) << 8 ) | ( 255 - c );
				}
				sent += ::over( out, header, headed, transformed, extra, i, corners, shown, cull, screen, { 0, 0, 1, 1 } );
			}
		}
		return sent;
	}

	// render-to-texture shadows' texture (128 x 128, 16-bit rows as the PVR renders them)
	bool shadowMapTexture( State& s, uint32_t side ) {
		auto& m = s.shadowMap;
		if ( m.memory != vram::NONE ) return true;
		m.memory = vram::allocate( side * side * 2 );
		if ( m.memory == vram::NONE ) return false;
		m.layout = { m.memory, (uint16_t) side, (uint16_t) side, Pixel::RGB565, false };
		return true;
	}
	// the map's polygons: flat, each over what is there (depth ALWAYS: the last sent wins)
	Header flatHeader() {
		HeaderDesc d;
		d.list = List::OP; d.depth = Depth::ALWAYS; d.gouraud = false;
		return compile( d );
	}
	void flatRectangle( Frame& f, float x0, float y0, float x1, float y1, uint32_t argb ) {
		f.add( List::OP, flatHeader() );
		const float corners[4][2] = { { x0, y0 }, { x1, y0 }, { x0, y1 }, { x1, y1 } };
		for ( int k = 0; k < 4; ++k ) {
			Vertex v;
			v.flags = pcw::VERTEX | ( k == 3 ? pcw::END_OF_STRIP : 0 );
			v.x = corners[k][0]; v.y = corners[k][1]; v.z = 1.0f; v.argb = argb;
			f.add( List::OP, v );
		}
	}
	// a receiver's triangles under a caster's square in the map, looking at the light, drawn again over what is there multiplied by the map: each vertex
	// where it is along the light, and how it looks at it (below 0 toward it), worked out as a triangle shown on the screen first needs it (`from` its
	// places, `turned` its normals, if it has them)
	size_t projected( ParameterList& out, const Header& header, const Transformed* transformed, const Extra* extra, const Screen& screen, const ObjectOnMap& map, const Attribute& from, const Attribute& turned, uint32_t reached, const Attribute& indices, size_t n, bool strips, Cull cull, const pod::Vector4f* casters, size_t count ) {
		static limen::stl::vector<pod::Vector2f> onMaps;
		static limen::stl::vector<float> facings;
		static limen::stl::vector<uint32_t> stamps; // (a vertex's is `stamp` when it is worked out for this draw)
		static uint32_t stamp = 0;
		if ( stamps.size() < reached ) { onMaps.resize( reached ); facings.resize( reached ); stamps.resize( reached, 0 ); }
		if ( ++stamp == 0 ) { std::fill( stamps.begin(), stamps.end(), 0 ); stamp = 1; }
		size_t sent = 0;
		bool headed = false;
		uint32_t i[3];
		for ( size_t t = 0; ::nextTriangle( indices, n, strips, t, i ); ) {
			const Shown shown = ::shownOf( transformed, i, cull );
			if ( shown == Shown::NO ) continue;
			for ( int k = 0; k < 3; ++k ) {
				const uint32_t v = i[k];
				if ( stamps[v] == stamp ) continue;
				stamps[v] = stamp;
				float p[3] = { 0, 0, 0 };
				::fetch( from, v, p, 3 );
				onMaps[v] = ::onMap( map, p );
				if ( turned.data ) {
					float m[3] = { 0, 0, 0 };
					::fetch( turned, v, m, 3 );
					facings[v] = m[0] * map.light.x + m[1] * map.light.y + m[2] * map.light.z;
				}
			}
			if ( turned.data && facings[i[0]] + facings[i[1]] + facings[i[2]] >= 0.0f ) continue;
			const pod::Vector2f& a = onMaps[i[0]];
			const pod::Vector2f& b = onMaps[i[1]];
			const pod::Vector2f& c = onMaps[i[2]];
			const float s0 = std::min( std::min( a.x, b.x ), c.x ), s1 = std::max( std::max( a.x, b.x ), c.x ), t0 = std::min( std::min( a.y, b.y ), c.y ), t1 = std::max( std::max( a.y, b.y ), c.y );
			// (the casters' squares it is under, as one)
			pod::Vector4f square = { 1e30f, 1e30f, -1e30f, -1e30f };
			for ( size_t k = 0; k < count; ++k ) {
				if ( s1 < casters[k].x || s0 > casters[k].z || t1 < casters[k].y || t0 > casters[k].w ) continue;
				square = { std::min( square.x, casters[k].x ), std::min( square.y, casters[k].y ), std::max( square.z, casters[k].z ), std::max( square.w, casters[k].w ) };
			}
			if ( !( square.x <= square.z ) ) continue;
			Over corners[3];
			for ( int k = 0; k < 3; ++k ) { corners[k].u = onMaps[i[k]].x; corners[k].v = onMaps[i[k]].y; corners[k].argb = 0xFFFFFFFF; }
			sent += ::over( out, header, headed, transformed, extra, i, corners, shown, cull, screen, square );
		}
		return sent;
	}

	// a draw's silhouette, as a map draws it: its triangles fewer (a map's texel is MAP_SIZE / MAP_SIDE across, a caster a few dozen of them), and the
	// vertices they use; built once
	const ext::pvr::Mesh::Silhouette& silhouetteOf( ext::pvr::Mesh& held, size_t draw, size_t draws, const Attribute& positions, const Attribute& indices, size_t count, bool strips, uint32_t reached ) {
		if ( held.silhouettes.size() != draws ) held.silhouettes.assign( draws, {} );
		auto& silhouette = held.silhouettes[draw];
		if ( !silhouette.triangles.empty() ) return silhouette;
		limen::stl::vector<uint32_t> list;
		list.reserve( count );
		uint32_t corners[3];
		for ( size_t t = 0; ::nextTriangle( indices, count, strips, t, corners ); ) list.insert( list.end(), { corners[0], corners[1], corners[2] } );
	#if LIMEN_USE_MESHOPT
		constexpr size_t MOST = 256 * 3;
		if ( list.size() > MOST ) {
			limen::stl::vector<float> at( (size_t) reached * 3 );
			for ( uint32_t v = 0; v < reached; ++v ) ::fetch( positions, v, &at[v * 3], 3 );
			limen::stl::vector<uint32_t> fewer( list.size() );
			fewer.resize( meshopt_simplify( fewer.data(), list.data(), list.size(), at.data(), reached, sizeof( float ) * 3, MOST, 1.0f, 0, NULL ) );
			// (seams keep a mesh from going as far as asked: a silhouette need not keep them)
			if ( fewer.size() > MOST ) fewer.resize( meshopt_simplifySloppy( fewer.data(), list.data(), list.size(), at.data(), reached, sizeof( float ) * 3, MOST, 1.0f ) );
			if ( !fewer.empty() ) list.swap( fewer );
		}
	#endif
		limen::stl::unordered_map<uint32_t, uint32_t> corner;
		for ( auto v : list ) {
			auto it = corner.find( v );
			if ( it == corner.end() ) { it = corner.emplace( v, (uint32_t) silhouette.corners.size() ).first; silhouette.corners.push_back( v ); }
			silhouette.triangles.push_back( it->second );
		}
		return silhouette;
	}

	// quads of world-space corners (a, b, c, d in order), each corner's UV and colour, sent as two triangles of a pass
	struct Corner { pod::Vector3f position; pod::Vector2f uv; uint32_t argb; };
	size_t quad( ParameterList& out, const Pass& pass, const pod::Matrix4f& clip, const Corner corners[4], const Screen& screen ) {
		for ( int k = 0; k < 4; ++k ) {
			const pod::Vector4f c = ::clipOf( clip, corners[k].position );
			::make( transformed[k], extra[k], c.x, c.y, c.z, c.w, screen );
			Vertex& v = *(Vertex*) &transformed[k];
			v.u = corners[k].uv.x; v.v = corners[k].uv.y; v.argb = corners[k].argb; v.oargb = 0;
		}
		return ::triangle( out, pass, transformed.data(), extra.data(), 0, 1, 2, screen ) + ::triangle( out, pass, transformed.data(), extra.data(), 0, 2, 3, screen );
	}

	// world text's masks, rebuilt when its atlas is: 1 bit of alpha, white, where the signed distance is past the outline's edge and the fill's (GL's 0.30 and 0.5)
	bool textMasks( State& s, const Texture& atlas, limen::renderer::TextureId id ) {
		auto& m = s.textMasks;
		if ( m.atlas == id && m.version == atlas.version && m.edgeMemory != vram::NONE ) return true;
		if ( m.edgeMemory != vram::NONE ) s.retired.push_back( { m.edgeMemory } );
		if ( m.fillMemory != vram::NONE ) s.retired.push_back( { m.fillMemory } );
		m.edgeMemory = m.fillMemory = vram::NONE;
		m.atlas = id; m.version = atlas.version;
		const uint32_t w = atlas.layout.width, h = atlas.layout.height;
		if ( atlas.alpha.size() != (size_t) w * h ) return false;
		static limen::stl::vector<uint8_t> rgba;
		static limen::stl::vector<uint16_t> texels;
		rgba.resize( (size_t) w * h * 4 ); texels.resize( (size_t) w * h );
		for ( int which = 0; which < 2; ++which ) {
			const uint8_t edge = which == 0 ? 77 : 128; // (0.30, 0.5 of 255)
			for ( size_t i = 0; i < (size_t) w * h; ++i ) { rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255; rgba[i * 4 + 3] = atlas.alpha[i] >= edge ? 255 : 0; }
			ext::pvr::convert( rgba.data(), w, h, Pixel::ARGB1555, true, texels.data() );
			uint32_t& memory = which == 0 ? m.edgeMemory : m.fillMemory;
			TextureLayout& layout = which == 0 ? m.edge : m.fill;
			memory = vram::allocate( texels.size() * 2 );
			if ( memory == vram::NONE ) return false;
			vram::write( memory, texels.data(), texels.size() * 2 );
			layout = { memory, (uint16_t) w, (uint16_t) h, Pixel::ARGB1555 };
		}
		return true;
	}
	// shadow maps' static occluders (the inventory's KEEP_CAST): what is opaque and does not move (the world) drawn into a map of its own that stays where it
	// was drawn, and each frame's map begun as a copy of it, its casters drawn over. Redrawn, KEPT_BUDGET triangles a frame (the one before used until
	// then), when the maps' middle has gone a quarter of their side from its middle or along the light, the light is another, or the drawables changed;
	// what moves among them later (a mover too big to be a caster) is where it was then
	constexpr float CASTER_RADIUS = 8.0f;
	constexpr size_t KEPT_BUDGET = 512;
	struct Kept {
		DepthMap map, next; // (the one used, the one being drawn)
		bool building = false;
		limen::renderer::SceneId scene = 0;
		uint32_t drawn = 0; // (State::drawn when the one being drawn was begun)
		uint32_t slot = 1, command = 0, instance = 0; // (where the making is: a drawable's slot, its draw, its instance, its triangle)
		size_t triangle = 0;
	};
	Kept kept;
	// whether a material is drawn over what is behind it (blended or added), what casts no shadow and takes none
	FORCE_INLINE bool translucent( const pod::Material& material ) { return material.modeAlpha == pod::Material::AlphaMode::BLEND || material.modeAlpha == pod::Material::AlphaMode::ADDITIVE; }
	// an added colour fogged: its alpha less by the fog (0-255), so it fades out (Source's fog to black) and the table's colour is not added
	FORCE_INLINE uint32_t faded( uint32_t argb, uint8_t fog ) { const uint32_t t = ( argb >> 24 ) * ( 255u - fog ) + 128u; return ( argb & 0x00FFFFFFu ) | ( ( t + ( t >> 8 ) ) >> 8 ) << 24; }

	// what a draw's vertices are prepared from, once for all its passes: its places (a quantized one's integers, the clip matrix dequantizing them), UVs, STs
	// and colours, and how its colour is made: one for all of them, its vertices' own (in the water's hue), or that one with their alpha (the paint its blend
	// pass reads); its fog by the table in its offset colour's alpha (a pass after the first fogged by its vertices), an added one faded by it
	struct Source {
		Attribute places, uvs, sts, colors;
		uint32_t constant = 0;
		pod::Vector4f hue = { 1, 1, 1, 1 };
		bool own = false, hued = false, paint = false;
		bool unlit = false; // (lit as it is first sent)
		bool clipped = true; // (its places in clip space kept: a triangle of it may be cut at the near plane, or a receiver's pass cuts its own)
		const FogTable* fog = NULL; // (the frame's, when it is fogged by its vertices or faded)
		bool vertexFog = false, fades = false;
		float fogScale = 0;
		const uint32_t* kept = NULL; // (its vertices' light as kept from before: given as they are prepared, those KEPT; `keptLit` its colour's, else its offset's)
		bool keptLit = false;
	};
	// how a place or a UV is stored: the kinds read straight (floats; 16-bit integers, a quantized one's through its scale and offset), the rest as
	// limen::mesh::read reads them (and none)
	enum class Kind : uint8_t { NONE, FLOATS, SHORTS, OTHER };
	Kind kindOf( const Attribute& a, uint32_t n ) {
		if ( !a.data ) return Kind::NONE;
		if ( a.components < n || a.octahedral ) return Kind::OTHER;
		return a.type == Type::FLOAT ? Kind::FLOATS : a.type == Type::SHORT ? Kind::SHORTS : Kind::OTHER;
	}
	// `n` of a vertex's components, as fetchOf reads them (a 16-bit one not quantized: a scale of one, no offset)
	template<Kind K, uint32_t n> FORCE_INLINE void readAs( const uint8_t* at, const Attribute& a, const float* scale, const float* offset, size_t i, float* out ) {
		if constexpr ( K == Kind::FLOATS ) { const float* f = (const float*) at; for ( uint32_t c = 0; c < n; ++c ) out[c] = f[c]; }
		else if constexpr ( K == Kind::SHORTS ) { const int16_t* q = (const int16_t*) at; for ( uint32_t c = 0; c < n; ++c ) out[c] = q[c] * scale[c] + offset[c]; }
		else if constexpr ( K == Kind::OTHER ) { if ( a.data ) ::fetchOf<n>( a, i, out ); }
	}
	// a draw's vertices prepared (its clip matrix SH4ZAM's XMTRX already, else `clip`), BLOCK of them at a time: a pass over them for each thing a vertex may
	// be given (its place in clip space, its codes and where it is on the screen, its UV and the draw's colour; its ST; its own colour and fog), each pass's
	// choices made once for it, not once a vertex (the SH4 has no branch prediction), the block's vertices in the operand cache between the passes. Every word of a transformed vertex
	// is written (a near one's screen place as 0), so on the SH4 its cache line is taken without reading it from memory first (movca.l)
	constexpr uint32_t BLOCK = 64;
	static_assert( sizeof( Transformed ) == 32 && alignof( Transformed ) == 32, "a transformed vertex is a cache line of its own" );
	template<Kind P, Kind U> void prepareAs( const Source& source, const pod::Matrix4f& clip, uint32_t reached, const Screen& screen, Transformed* transformed, Extra* extra ) {
		const Attribute places = source.places, uvs = source.uvs, sts = source.sts, colors = source.colors;
		float placeScale[3], placeOffset[3], uvScale[2], uvOffset[2], stScale[2], stOffset[2];
		for ( int c = 0; c < 3; ++c ) { placeScale[c] = places.quantized ? places.scale[c] : 1.0f; placeOffset[c] = places.quantized ? places.offset[c] : 0.0f; }
		for ( int c = 0; c < 2; ++c ) { uvScale[c] = uvs.quantized ? uvs.scale[c] : 1.0f; uvOffset[c] = uvs.quantized ? uvs.offset[c] : 0.0f; }
		for ( int c = 0; c < 2; ++c ) { stScale[c] = sts.quantized ? sts.scale[c] : 1.0f; stOffset[c] = sts.quantized ? sts.offset[c] : 0.0f; }
		const Kind st = ::kindOf( sts, 2 );
		const uint32_t constant = source.constant, unlit = source.unlit ? UNLIT : 0;
		const bool own = source.own, hued = source.hued, paint = source.paint, vertexFog = source.vertexFog, fades = source.fades;
		const FogTable* fog = source.fog;
		const float fogScale = source.fogScale;
		const float halfWidth = screen.halfWidth, halfHeight = screen.halfHeight, depth = screen.depth;
		const size_t placeStride = places.stride, uvStride = uvs.stride;
		// its places: clip space (kept, `clipped`: one of its triangles may be cut), its codes, the screen; its UVs (none: 0) and the draw's colour with
		// them, as each is the same kind for all of it (its vertices' colours and fog, when it has them, a pass of their own after)
		const auto placed = [&]( uint32_t first, uint32_t last, auto clipped ) {
			const uint8_t* place = places.data + placeStride * first;
			const uint8_t* uv = uvs.data + uvStride * first;
			for ( uint32_t v = first; v < last; ++v, place += placeStride, uv += uvStride ) {
			#if LIMEN_USE_SH4ZAM
				shz_dcache_alloc_line( &transformed[v] );
			#endif
				float p[3] = { 0, 0, 0 };
				::readAs<P, 3>( place, places, placeScale, placeOffset, v, p );
			#if LIMEN_USE_SH4ZAM
				shz_vec4_t in; in.x = p[0]; in.y = p[1]; in.z = p[2]; in.w = 1.0f;
				const shz_vec4_t c = shz_xmtrx_transform_vec4( in );
			#else
				const pod::Vector4f c = ::clipOf( clip, { p[0], p[1], p[2] } );
			#endif
				Vertex& m = *(Vertex*) &transformed[v];
				uint8_t codes = ::inside( c.z, c.w ) < 0.0f ? NEAR_PLANE : 0;
				if ( c.x < -c.w ) codes |= LEFT;
				if ( c.x > c.w ) codes |= RIGHT;
				if ( c.y < -c.w ) codes |= BELOW;
				if ( c.y > c.w ) codes |= ABOVE;
				m.flags = codes | unlit;
				if ( !( codes & NEAR_PLANE ) ) {
					const float iw = ::inverseW( c.w );
					m.x = ( c.x * iw + 1.0f ) * halfWidth; m.y = ( 1.0f - c.y * iw ) * halfHeight; m.z = iw * depth;
				} else m.x = m.y = m.z = 0.0f;
				if constexpr ( decltype( clipped )::value ) { Extra& e = extra[v]; e.cx = c.x; e.cy = c.y; e.cz = c.z; e.cw = c.w; }
				float t[2] = { 0, 0 };
				::readAs<U, 2>( uv, uvs, uvScale, uvOffset, v, t );
				m.u = t[0]; m.v = t[1];
				m.argb = constant; m.oargb = 0;
			}
		};
		for ( uint32_t first = 0; first < reached; first += BLOCK ) {
			const uint32_t last = std::min( reached, first + BLOCK );
			if ( source.clipped ) placed( first, last, std::true_type{} );
			else placed( first, last, std::false_type{} );
			// its STs (a lightmap's)
			if ( st == Kind::FLOATS ) for ( uint32_t v = first; v < last; ++v ) ::readAs<Kind::FLOATS, 2>( sts.data + sts.stride * v, sts, stScale, stOffset, v, &extra[v].s );
			else if ( st == Kind::SHORTS ) for ( uint32_t v = first; v < last; ++v ) ::readAs<Kind::SHORTS, 2>( sts.data + sts.stride * v, sts, stScale, stOffset, v, &extra[v].s );
			else if ( st == Kind::OTHER ) for ( uint32_t v = first; v < last; ++v ) ::fetchOf<2>( sts, v, &extra[v].s );
			// its vertices' colours (or their alpha, painted) and its fog
			if ( own || paint || fog ) for ( uint32_t v = first; v < last; ++v ) {
				Vertex& m = *(Vertex*) &transformed[v];
				uint32_t argb = constant;
				if ( own ) argb = hued ? ::tinted( ::colorAt( colors, v ), source.hue ) : ::colorAt( colors, v );
				else if ( paint ) argb = ( argb & 0x00FFFFFFu ) | ( ::colorAt( colors, v ) & 0xFF000000u );
				const uint8_t fogged = fog ? fog->at( m.z, fogScale ) : 0;
				if ( fades ) argb = ::faded( argb, fogged );
				m.argb = argb;
				m.oargb = vertexFog ? (uint32_t) fogged << 24 : 0;
			}
			// its light as kept, over its colour (or in its offset colour) as it is now
			if ( const uint32_t* kept = source.kept ) {
				const bool keptLit = source.keptLit;
				for ( uint32_t v = first; v < last; ++v ) if ( kept[v] & KEPT ) { transformed[v].words[0] &= ~UNLIT; ::shine( transformed[v], kept[v], keptLit ); }
			}
		}
	}
	void prepare( const Source& source, const pod::Matrix4f& clip, uint32_t reached, const Screen& screen, Transformed* transformed, Extra* extra ) {
	#if LIMEN_USE_SH4ZAM
		shz_xmtrx_load_unaligned_4x4( &clip[0] );
	#endif
		const Kind p = ::kindOf( source.places, 3 ), u = ::kindOf( source.uvs, 2 );
		#define PREPARE_AS( P, U ) if ( p == Kind::P && u == Kind::U ) return ::prepareAs<Kind::P, Kind::U>( source, clip, reached, screen, transformed, extra );
		PREPARE_AS( FLOATS, NONE ) PREPARE_AS( FLOATS, FLOATS ) PREPARE_AS( FLOATS, SHORTS )
		PREPARE_AS( SHORTS, NONE ) PREPARE_AS( SHORTS, FLOATS ) PREPARE_AS( SHORTS, SHORTS )
		#undef PREPARE_AS
		::prepareAs<Kind::OTHER, Kind::OTHER>( source, clip, reached, screen, transformed, extra );
	}
	// whether an instance is a static occluder: not blended, not skinned, and no caster (what has a lightmap, or is bigger than CASTER_RADIUS metres round)
	bool occludes( State& s, const Scene& scene, const pod::Instance& instance, const pod::Instance::Object& object, const pod::Material& material, bool sts ) {
		if ( ::translucent( material ) || instance.jointID >= 0 ) return false;
		if ( sts && ::textureOf( s, scene, instance.lightmapID ) ) return true;
		const auto& b = instance.bounds;
		if ( !( b.min.x <= b.max.x ) ) return true;
		const float scale2 = object.model[0] * object.model[0] + object.model[1] * object.model[1] + object.model[2] * object.model[2];
		return limen::vector::dot( b.extent, b.extent ) * scale2 > CASTER_RADIUS * CASTER_RADIUS;
	}
	// up to `budget` more of the static occluders' triangles into the map being drawn, from where the last call stopped; true when it is done
	bool keep( State& s, const Scene& scene, size_t budget ) {
		auto& k = kept;
		auto& slots = s.drawables.slots;
		for ( ; k.slot < slots.size(); ++k.slot, k.command = 0, k.instance = 0, k.triangle = 0 ) {
			const auto& slot = slots[k.slot];
			if ( !slot.live ) continue;
			const Drawable& d = slot.value;
			if ( d.scene != k.scene || d.state.sky || d.state.cull == limen::renderer::Cull::BOTH ) continue;
			const auto* held = s.meshes.get( d.mesh );
			if ( !held || !held->mesh || held->mesh->indirect.count == 0 ) continue;
			const limen::Mesh& mesh = *held->mesh;
			if ( d.commands.size() < mesh.indirect.count ) continue; // not laid out yet
			const auto* commands = d.commands.data();
			for ( ; k.command < mesh.indirect.count && k.command < mesh.buffer_views.size(); ++k.command, k.instance = 0, k.triangle = 0 ) {
				const auto& command = commands[k.command];
				const auto& mv = mesh.buffer_views[k.command];
				const Attribute positions = ::attributeOf( mv, "position", mv.vertex.first );
				const Attribute indices = ::attributeOf( mv, "index", mv.index.first );
				if ( !positions.data || !indices.data || command.indices < 3 ) continue;
				const bool sts = ::attributeOf( mv, "st", mv.vertex.first ).data != NULL;
				const bool strips = mv.topology == limen::mesh::Topology::STRIP;
				for ( ; k.instance < command.instances; ++k.instance, k.triangle = 0 ) {
					const auto* instance = element<pod::Instance>( scene, A::INSTANCES, command.instanceID + k.instance );
					const auto* object = instance ? element<pod::Instance::Object>( scene, A::OBJECTS, instance->objectID ) : NULL;
					const auto* material = instance ? element<pod::Material>( scene, A::MATERIALS, instance->materialID ) : NULL;
					if ( !object || !material || !::occludes( s, scene, *instance, *object, *material, sts ) ) continue;
					// (its bounds off the map: none of it)
					const auto& b = instance->bounds;
					if ( k.triangle == 0 && b.min.x <= b.max.x ) {
						pod::Vector4f square = { 1e30f, 1e30f, -1e30f, -1e30f };
						for ( int c = 0; c < 8; ++c ) {
							const pod::Vector4f w = ::clipOf( object->model, { c & 1 ? b.max.x : b.min.x, c & 2 ? b.max.y : b.min.y, c & 4 ? b.max.z : b.min.z } );
							const pod::Vector2f m = ::onMap( k.next.projection, { w.x, w.y, w.z } );
							square = { std::min( square.x, m.x ), std::min( square.y, m.y ), std::max( square.z, m.x ), std::max( square.w, m.y ) };
						}
						if ( square.z < 0.0f || square.x > 1.0f || square.w < 0.0f || square.y > 1.0f ) continue;
					}
					uint32_t i[3];
					while ( ::nextTriangle( indices, command.indices, strips, k.triangle, i ) ) {
						pod::Vector3f w[3];
						for ( int c = 0; c < 3; ++c ) {
							float p[3] = { 0, 0, 0 };
							::fetch( positions, i[c], p, 3 );
							const pod::Vector4f at = ::clipOf( object->model, { p[0], p[1], p[2] } );
							w[c] = { at.x, at.y, at.z };
						}
						::rasterize( k.next, w[0], w[1], w[2] );
						if ( --budget == 0 ) return false;
					}
				}
			}
		}
		return true;
	}
	// a frame's map begun: the kept one's copy when there is one along its light, redrawn (a part a frame) when it is behind; else round `ahead`
	void beginMap( State& s, const Scene& scene, limen::renderer::SceneId id, DepthMap& making, const pod::Light* lights, size_t count, const pod::Vector3f& ahead ) {
		auto& k = kept;
		Projection wanted;
		const int32_t light = ::projectionOf( wanted, lights, count, ahead, MAP_SIZE, DEPTH_SIDE );
		if ( light < 0 ) { making.valid = false; return; }
		const auto away = [&]( const DepthMap& map ) {
			if ( !map.valid || map.light != light || limen::vector::dot( map.projection.light, wanted.light ) < 0.9999f ) return true;
			const float du = limen::vector::dot( ahead, map.projection.u ) - map.projection.u0, dv = limen::vector::dot( ahead, map.projection.v ) - map.projection.v0;
			const float along = limen::vector::dot( ahead, map.projection.light ) - ( map.near + DepthMap::RANGE );
			return std::fabs( du ) > MAP_SIZE * 0.25f || std::fabs( dv ) > MAP_SIZE * 0.25f || std::fabs( along ) > DepthMap::RANGE * 0.5f;
		};
		// (another scene, or its drawables changed: what was kept, or is being drawn, is not what is there)
		if ( k.scene != id || k.drawn != s.drawn ) { k.map.valid = false; k.building = false; }
		if ( !k.building && ( !k.map.valid || away( k.map ) ) ) {
			k.building = true; k.scene = id; k.drawn = s.drawn;
			k.slot = 1; k.command = k.instance = 0; k.triangle = 0;
			::startMap( k.next, lights, count, ahead );
		}
		if ( k.building && ( k.next.light != light || away( k.next ) ) ) { k.building = false; k.map.valid = false; } // (the light changed while it was drawn)
		if ( k.building && ::keep( s, scene, KEPT_BUDGET ) ) { std::swap( k.map, k.next ); k.building = false; }
		if ( !k.map.valid || k.map.light != light ) { ::startMap( making, lights, count, ahead ); return; }
		making.projection = k.map.projection; making.near = k.map.near; making.scale = k.map.scale; making.bias = k.map.bias; making.light = k.map.light;
		making.depth = k.map.depth;
		making.valid = true;
	}
	// whether the eye drawing `view` may see a box (its object's, placed by `model`) by the world's own visibility (setSeen): one meeting the world's boxes,
	// none of them its eye's, is not seen; one meeting none is. What it meets is kept with its instance, found again when it moves or they change
	bool seenBy( const ext::pvr::Scene& scene, const ext::pvr::View& view, ext::pvr::Drawable& d, size_t place, const pod::Matrix4f& model, const pod::Vector3f& lo, const pod::Vector3f& hi ) {
		const auto& boxes = scene.boxes;
		if ( !boxes.version || view.eye >= view.eyes || !view.words ) return true;
		if ( d.placed.size() <= place ) d.placed.resize( place + 1 );
		auto& placed = d.placed[place];
		// (its place and box, word by word: FNV-1a over them)
		uint32_t key = 2166136261u;
		const auto mix = [&]( const float* at, size_t n ) { for ( size_t k = 0; k < n; ++k ) { uint32_t word; std::memcpy( &word, at + k, 4 ); key = ( key ^ word ) * 16777619u; } };
		mix( &model[0], 16 ); mix( &lo.x, 3 ); mix( &hi.x, 3 );
		if ( placed.version != boxes.version || placed.key != key ) {
			pod::Vector3f a = { INFINITY, INFINITY, INFINITY }, b = { -INFINITY, -INFINITY, -INFINITY };
			for ( int c = 0; c < 8; ++c ) {
				const pod::Vector4f w = ::clipOf( model, { c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z } );
				a = { std::min( a.x, w.x ), std::min( a.y, w.y ), std::min( a.z, w.z ) }; b = { std::max( b.x, w.x ), std::max( b.y, w.y ), std::max( b.z, w.z ) };
			}
			placed.boxes.clear();
			for ( uint32_t r = 0; r < boxes.lo.size(); ++r ) {
				const auto& rl = boxes.lo[r], & rh = boxes.hi[r];
				if ( rl.x <= b.x && a.x <= rh.x && rl.y <= b.y && a.y <= rh.y && rl.z <= b.z && a.z <= rh.z ) placed.boxes.push_back( r );
			}
			placed.version = boxes.version; placed.key = key;
		}
		if ( placed.boxes.empty() ) return true;
		const uint32_t* bits = view.seen.data() + (size_t) view.eye * view.words;
		for ( uint32_t r : placed.boxes ) if ( ( r >> 5 ) < view.words && ( bits[r >> 5] & ( 1u << ( r & 31 ) ) ) ) return true;
		return false;
	}
}

void ext::pvr::forgetMaps() {
	for ( auto& map : depthMaps ) map.valid = false;
	kept.map.valid = kept.next.valid = kept.building = false;
}
void ext::pvr::begin( State& s, Frame& frame ) {
	frame.clear();
	frame.width = limen::renderer::settings::width;
	frame.height = limen::renderer::settings::height;
	frame.background = 0xFF000000;
	frame.punchThrough = 128; // (unless a cut material sets another: world text's masks are 0 or 1)
	s.counts = {};
	s.shadowMap.drawn = false; s.shadowMap.frame.clear(); // (a frame with no view draws none)
}

// the Gui's layer: GL's (each run of triangles of a texture blended over what is there, untested), in the translucent list nearer than anything else,
// each triangle a step nearer than the one before so the PVR's sort keeps the Gui's order (a step of a 4096th: the tiles keep a depth to 19 bits);
// encoded first, so the list sent first begins with it and a vertex buffer that fills loses the world's last, not it
void ext::pvr::encodeOverlay( State& s, Frame& frame ) {
	const auto& o = s.overlay;
	if ( o.indices.empty() ) return;
	auto& out = frame.lists[(uint8_t) List::TR];
	const Texture* drawn = NULL;
	bool headed = false;
	float z = 1.0e6f; // (over the scene's 1/w, under 1/near, and debug lines drawn over it)
	for ( size_t t = 0; t + 2 < o.indices.size(); t += 3 ) {
		const uint32_t i[3] = { o.indices[t], o.indices[t + 1], o.indices[t + 2] };
		if ( i[0] >= o.vertices.size() || i[1] >= o.vertices.size() || i[2] >= o.vertices.size() ) continue;
		const auto& style = o.vertices[i[0]].style;
		const size_t slot = style.x > 3.5f && style.x < 4.5f ? (size_t) ( style.y + 0.5f ) : 0; // an image's (style 4), else the glyphs'
		const Texture* texture = slot < o.textures.size() ? s.textures.get( o.textures[slot] ) : NULL;
		if ( !texture || texture->memory == vram::NONE ) continue;
		if ( !headed || texture != drawn ) {
			HeaderDesc desc;
			desc.list = List::TR;
			desc.depth = Depth::ALWAYS;
			desc.depthWrite = false;
			desc.alpha = true;
			desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA;
			::sample( desc, *texture, Shading::MODULATE_ALPHA );
			*out.grow( 1 ) = Parameter( compile( desc ) );
			++s.counts.headers;
			drawn = texture; headed = true;
		}
		Parameter* to = out.grow( 3 );
		for ( int k = 0; k < 3; ++k ) {
			const auto& v = o.vertices[i[k]];
			Vertex vertex;
			vertex.flags = k == 2 ? pcw::VERTEX | pcw::END_OF_STRIP : pcw::VERTEX;
			vertex.x = v.position.x; vertex.y = v.position.y; vertex.z = z;
			vertex.u = v.uv.x; vertex.v = v.uv.y;
			vertex.argb = ::argbOf( v.color );
			to[k] = Parameter( vertex );
		}
		s.counts.vertices += 3;
		z *= 1.0f + 1.0f / 4096.0f;
	}
}

// world text: GL's billboards (a quad a glyph along the eye's axes), its outlines then its fills cut from the signed distances (two masks), the ones tested against depth first;
// debug lines as quads their width in pixels across, debug labels as GL lays them out (not turned to the eye), both blended
void ext::pvr::encodeWorld( State& s, const View* view, Frame& frame ) {
	const Screen screen{ frame.width * 0.5f, frame.height * 0.5f };
	::reserve( 4 );

	const auto& text = s.worldText;
	const auto* atlas = text.glyphs.empty() ? NULL : s.textures.get( text.atlas );
	if ( atlas && ::textMasks( s, *atlas, text.atlas ) ) {
		const pod::Matrix4f clip = limen::matrix::multiply( text.projection, text.view );
		const pod::Vector3f right = { text.view(0,0), text.view(0,1), text.view(0,2) }, up = { text.view(1,0), text.view(1,1), text.view(1,2) };
		auto& out = frame.lists[(uint8_t) List::PT];
		for ( bool depth : { true, false } ) for ( bool edge : { true, false } ) {
			Pass pass;
			pass.list = List::PT;
			HeaderDesc desc;
			desc.list = List::PT;
			desc.depth = depth ? Depth::GEQUAL : Depth::ALWAYS;
			desc.depthWrite = false;
			desc.alpha = true;
			desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA;
			::sample( desc, edge ? s.textMasks.edge : s.textMasks.fill, atlas->desc, Shading::MODULATE_ALPHA );
			pass.header = compile( desc );
			bool headed = false;
			for ( const auto& g : text.glyphs ) {
				if ( g.depth != depth ) continue;
				// where an offset (the glyph's corner, its y down) puts it: along the eye's axes in metres, or as far on the screen whatever the distance
				const float w = text.view(2,0) * g.anchor.x + text.view(2,1) * g.anchor.y + text.view(2,2) * g.anchor.z + text.view(2,3);
				auto at = [&]( float x, float y ) {
					if ( !g.screen ) return g.anchor + right * x - up * y;
					return g.anchor + right * ( x * w / text.projection(0,0) ) - up * ( y * w / std::abs( text.projection(1,1) ) );
				};
				const uint32_t color = edge ? 0xFF000000 : ::argbOf( pod::Vector4f{ g.color.x, g.color.y, g.color.z, 1 } );
				const Corner corners[4] = {
					{ at( g.box.x, g.box.y + g.box.w ), { g.uv.x, g.uv.w }, color }, { at( g.box.x, g.box.y ), { g.uv.x, g.uv.y }, color },
					{ at( g.box.x + g.box.z, g.box.y ), { g.uv.z, g.uv.y }, color }, { at( g.box.x + g.box.z, g.box.y + g.box.w ), { g.uv.z, g.uv.w }, color },
				};
				if ( !headed ) { *out.grow( 1 ) = Parameter( pass.header ); ++s.counts.headers; headed = true; }
				s.counts.vertices += ::quad( out, pass, clip, corners, screen );
			}
		}
	}

	// pictures in the world (limen::effect), translucent: a header for each run of one texture, blend and depth; added ones by their colour
	// (premultiplied by its alpha, the texel's not read), darkening ones twice the texel times what is behind (Source's DecalModulate)
	const auto& sprites = s.worldSprites;
	if ( !sprites.sprites.empty() ) {
		using Sprite = limen::renderer::WorldSprite;
		const pod::Matrix4f clip = limen::matrix::multiply( sprites.projection, sprites.view );
		auto& out = frame.lists[(uint8_t) List::TR];
		Pass pass;
		pass.list = List::TR;
		const Sprite* run = NULL;
		// (a portal's frame: its fire is a shader's; here its ring in its colour, added)
		static limen::stl::vector<Sprite> ringed;
		ringed.clear();
		for ( const auto& sprite : sprites.sprites ) if ( sprite.ramp && sprite.ring ) {
			auto& r = ringed.emplace_back( sprite );
			r.texture = sprite.ring; r.color = sprite.tint; r.blend = Sprite::ADDITIVE; r.ramp = 0;
		}
		static limen::stl::vector<const Sprite*> order;
		order.clear();
		for ( const auto& sprite : sprites.sprites ) if ( !sprite.ramp ) order.emplace_back( &sprite );
		for ( const auto& sprite : ringed ) order.emplace_back( &sprite );
		for ( const Sprite* each : order ) {
			const auto& sprite = *each;
			const auto* texture = s.textures.get( sprite.texture );
			if ( !texture || texture->memory == vram::NONE ) continue;
			if ( !run || run->texture != sprite.texture || run->blend != sprite.blend || run->depth != sprite.depth || run->view != sprite.view ) {
				run = &sprite;
				HeaderDesc desc;
				desc.list = List::TR;
				desc.depth = sprite.depth && !sprite.view ? Depth::GEQUAL : Depth::ALWAYS; // (a view model's: over all, its gun having no band of its own here)
				desc.depthWrite = false;
				desc.alpha = true;
				Shading shading = Shading::MODULATE_ALPHA;
				if ( sprite.blend == Sprite::ADDITIVE ) { desc.source = Blend::ONE; desc.destination = Blend::ONE; shading = Shading::MODULATE; }
				else if ( sprite.blend == Sprite::MODULATE ) { desc.source = Blend::OTHER_COLOR; desc.destination = Blend::OTHER_COLOR; shading = Shading::MODULATE; }
				else { desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA; }
				::sample( desc, *texture, shading );
				pass.header = compile( desc );
				*out.grow( 1 ) = Parameter( pass.header );
				++s.counts.headers;
			}
			pod::Vector4f c = sprite.color;
			if ( sprite.blend == Sprite::ADDITIVE ) c = { c.x * c.w, c.y * c.w, c.z * c.w, 1.0f };
			else if ( sprite.blend == Sprite::MODULATE ) c = { 1, 1, 1, 1 };
			// one added brighter than white (a muzzle's flash, x3): as many quads as it takes, each a share (a vertex colour is at most 1)
			const int passes = sprite.blend == Sprite::ADDITIVE ? std::clamp<int>( (int) std::ceil( std::max( { c.x, c.y, c.z } ) ), 1, 4 ) : 1;
			for ( int k = 0; k < 3; ++k ) c[k] = std::clamp( c[k] / (float) passes, 0.0f, 1.0f );
			c.w = std::clamp( c.w, 0.0f, 1.0f );
			const uint32_t argb = ::argbOf( c );
			const auto& uv = sprite.uv;
			pod::Vector3f at[4];
			limen::renderer::cornersOf( sprite, sprites.view, at );
			const Corner corners[4] = {
				{ at[0], { uv.x, uv.w }, argb }, { at[1], { uv.x, uv.y }, argb },
				{ at[2], { uv.z, uv.y }, argb }, { at[3], { uv.z, uv.w }, argb },
			};
			for ( int p = 0; p < passes; ++p ) s.counts.vertices += ::quad( out, pass, clip, corners, screen );
		}
	}

	const auto& debug = s.debug;
	if ( ( debug.lines.empty() && debug.labels.empty() ) || !view || view->camera.count == 0 ) return;
	const pod::Matrix4f clip = limen::matrix::multiply( view->camera.eyes[0].projection, view->camera.eyes[0].view );
	auto& out = frame.lists[(uint8_t) List::TR];
	// (not hidden: nearer than the scene, under the Gui's layer)
	Screen screen2 = screen;
	if ( !debug.depth ) screen2.depth = 1.0e3f;
	HeaderDesc desc;
	desc.list = List::TR;
	desc.depth = debug.depth ? Depth::GEQUAL : Depth::ALWAYS;
	desc.depthWrite = false;
	desc.alpha = true;
	desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA;
	if ( !debug.lines.empty() ) {
		Pass pass;
		pass.list = List::TR;
		pass.header = compile( desc );
		*out.grow( 1 ) = Parameter( pass.header );
		++s.counts.headers;
		const float half = std::max( 0.5f, debug.width * 0.5f );
		for ( size_t i = 0; i + 1 < debug.lines.size(); i += 2 ) {
			// the segment cut at the near plane in clip space, then widened across on the screen
			pod::Vector4f a = ::clipOf( clip, debug.lines[i].position ), b = ::clipOf( clip, debug.lines[i + 1].position );
			const float da = ::inside( a.z, a.w ), db = ::inside( b.z, b.w );
			if ( da < 0 && db < 0 ) continue;
			if ( da < 0 ) a = a + ( b - a ) * ( da / ( da - db ) );
			else if ( db < 0 ) b = b + ( a - b ) * ( db / ( db - da ) );
			if ( !( a.w > 1.0e-6f ) || !( b.w > 1.0e-6f ) ) continue;
			Vertex pa, pb;
			::project( pa, a.x, a.y, a.w, screen2 ); ::project( pb, b.x, b.y, b.w, screen2 );
			float nx = pb.y - pa.y, ny = pa.x - pb.x;
			const float length = std::sqrt( nx * nx + ny * ny );
			if ( length <= 0.0f ) continue;
			nx *= half / length; ny *= half / length;
			const uint32_t ca = ::argbOf( debug.lines[i].color ), cb = ::argbOf( debug.lines[i + 1].color );
			Parameter* to = out.grow( 4 );
			const Vertex corners[4] = {
				{ pcw::VERTEX, pa.x + nx, pa.y + ny, pa.z, 0, 0, ca, 0 }, { pcw::VERTEX, pa.x - nx, pa.y - ny, pa.z, 0, 0, ca, 0 },
				{ pcw::VERTEX, pb.x + nx, pb.y + ny, pb.z, 0, 0, cb, 0 }, { pcw::VERTEX | pcw::END_OF_STRIP, pb.x - nx, pb.y - ny, pb.z, 0, 0, cb, 0 },
			};
			for ( int k = 0; k < 4; ++k ) to[k] = Parameter( corners[k] );
			s.counts.vertices += 4;
		}
	}
	const auto* labels = debug.labels.empty() ? NULL : s.textures.get( debug.atlas );
	if ( labels && labels->memory != vram::NONE ) {
		Pass pass;
		pass.list = List::TR;
		::sample( desc, *labels, Shading::MODULATE_ALPHA );
		pass.header = compile( desc );
		*out.grow( 1 ) = Parameter( pass.header );
		++s.counts.headers;
		for ( const auto& g : debug.labels ) {
			const uint32_t color = ::argbOf( g.color );
			auto at = [&]( float x, float y ) { return pod::Vector3f{ g.anchor.x + x, g.anchor.y + y, g.anchor.z }; };
			const Corner corners[4] = {
				{ at( g.box.x, g.box.y + g.box.w ), { g.uv.x, g.uv.w }, color }, { at( g.box.x, g.box.y ), { g.uv.x, g.uv.y }, color },
				{ at( g.box.x + g.box.z, g.box.y ), { g.uv.z, g.uv.y }, color }, { at( g.box.x + g.box.z, g.box.y + g.box.w ), { g.uv.z, g.uv.w }, color },
			};
			s.counts.vertices += ::quad( out, pass, clip, corners, screen2 );
		}
	}
}

void ext::pvr::encode( State& s, const View& view, Frame& frame, const pod::Matrix4f* through ) {
	const bool secondary = through != NULL; // (a portal view's: the frame's shadows and kept counts are the camera's)
	auto* scene = s.scenes.get( view.scene );
	if ( !scene || view.camera.count == 0 ) return;

	const Screen screen{ frame.width * 0.5f, frame.height * 0.5f };
	{
		LIMEN_PROFILE_ZONE( "pvr: sky" );
		::sky( s, view, frame, screen );
	}
	bool cutoff = false;
	// under water, the world is fogged by its depth from the eye (Vulkan's fogs by the length of each ray in the water: what is past the surface is
	// as fogged here as if it were in the water, but for the sky, which is not fogged, so it is seen through the surface), and its colours are
	// the water's hue (Vulkan's tint as it is past a few metres)
	const auto& water = view.settings.water;
	const bool underwater = water.under && water.end > 0.0f;
	pod::Vector4f hue = { 1, 1, 1, 1 };
	if ( underwater ) {
		::underwater( water.color, water.end, frame.fog );
		const float most = std::max( { water.color.x, water.color.y, water.color.z, 1.0e-3f } );
		hue = { 0.4f + 0.6f * std::max( water.color.x, 0.01f ) / most, 0.4f + 0.6f * std::max( water.color.y, 0.01f ) / most, 0.4f + 0.6f * std::max( water.color.z, 0.01f ) / most, 1.0f };
	}
	// out of the water, the scene's fog by distance (Source's env_fog_controller), if it has one (one table a frame: the water's first)
	const auto& distance = view.settings.fog.distance;
	const bool distant = !underwater && distance.z > 0.0f && distance.y > distance.x;
	if ( distant ) ::distanced( view.settings.fog.distanceColor, distance, frame.fog );
	const float fogScale = frame.fog.scale();
	const auto lightingMode = view.lightingMode();
	const auto shadowsMode = secondary ? ext::pvr::settings::Shadows::OFF : view.shadowsMode();
	// shadow volumes: what moves (not lightmapped, not too big) casts its bounds away from the light casting shadows that gives it the most, and what is in
	// them (but the casters themselves, which their own would darken) is drawn darker; every mode's light is one that casts them (pod::Light::CASTS)
	using S = ext::pvr::settings::Shadows;
	constexpr float VOLUME_LENGTH = 20.0f;
	// the scene's lights (its last entry empty: none past it) and the light everything has
	const auto& lightBytes = scene->arrays[(size_t) A::LIGHTS];
	const pod::Light* lights = (const pod::Light*) lightBytes.data();
	const size_t lightCount = lightBytes.size() / sizeof( pod::Light );
	const bool lighted = lightCount > 1;
	const bool shadowing = ( shadowsMode == S::VOLUMES || shadowsMode == S::MAPS ) && lighted; // (maps: volumes on what is not lit by its vertices)
	frame.shadows = shadowing;
	frame.shadowScale = (uint8_t) std::min( 255.0f, ext::pvr::settings::shadowScale * 256.0f );
	// the maps' middle: ahead of the eye by 3/8 of their side, so what it looks at is in them more than what is behind it
	const pod::Vector3f ahead = view.camera.position + limen::vector::normalize( pod::Vector3f{ view.camera.eyes[0].view[2], view.camera.eyes[0].view[6], view.camera.eyes[0].view[10] } ) * ( MAP_SIZE * 0.375f );
	// render-to-texture shadows: one map a frame, along the light that gives that place the most, MAP_SIZE metres square round it (snapped to its texels, so
	// shadows do not crawl as the eye moves): white, the casters drawn flat into it, a white edge (past the square is lit); what is under a caster in it and
	// looks at the light drawn again multiplied by it
	Projection projection;
	static limen::stl::vector<pod::Vector4f> shadowed; // (each caster's square in the map: s, t from, s, t to)
	shadowed.clear();
	auto& shadowMap = s.shadowMap;
	if ( !secondary ) {
		shadowMap.drawn = false;
		shadowMap.frame.clear();
	}
	bool projecting = shadowsMode == S::PROJECTED && lighted && ::shadowMapTexture( s, MAP_SIDE );
	if ( projecting ) {
		projecting = ::projectionOf( projection, lights, lightCount, ahead, MAP_SIZE, MAP_SIDE ) >= 0;
		if ( projecting ) {
			auto& f = shadowMap.frame;
			f.width = f.height = MAP_SIDE;
			f.background = 0xFFFFFFFF;
			::flatRectangle( f, 0, 0, (float) MAP_SIDE, (float) MAP_SIDE, 0xFFFFFFFF );
		}
	}
	// shadow maps: this frame's casters drawn into one (a texel MAP_SIZE / DEPTH_SIDE across), the one before read by the vertices its light lights, less what is
	// in front of them by two texels (the silhouettes are simplified)
	const bool mapping = shadowsMode == S::MAPS && lighted;
	static DepthMap none; // (a portal view's: none made, none read)
	DepthMap& making = secondary ? none : depthMaps[drawingMap];
	const DepthMap& reading = secondary ? none : depthMaps[drawingMap ^ 1];
	if ( !secondary ) drawingMap ^= 1;
	making.valid = false;
	if ( mapping ) ::beginMap( s, *scene, view.scene, making, lights, lightCount, ahead );
	const bool shadowRead = mapping && reading.valid;
	// blobs: where each caster stands, gathered first so that what is under it is drawn again as it comes (no light needed); a map's casters' squares likewise
	constexpr float BLOB_BELOW = 2.0f;
	static limen::stl::vector<Blob> blobs; // (the renderer's thread's)
	blobs.clear();
	const bool blobbing = shadowsMode == S::BLOB && ::blobTexture( s, frame.shadowScale );
	if ( blobbing || projecting ) s.drawables.each( [&]( uint32_t, Drawable& d ) {
		if ( d.scene != view.scene || d.state.sky || d.state.view > 0.0f || d.state.cull == limen::renderer::Cull::BOTH ) return;
		auto* held = s.meshes.get( d.mesh );
		if ( !held || !held->mesh || held->mesh->indirect.count == 0 ) return;
		const limen::Mesh& mesh = *held->mesh;
		if ( d.commands.size() < mesh.indirect.count ) return; // not laid out yet
		const auto* commands = d.commands.data();
		for ( size_t i = 0; i < mesh.indirect.count && i < mesh.buffer_views.size(); ++i ) {
			const bool sts = ::attributeOf( mesh.buffer_views[i], "st", mesh.buffer_views[i].vertex.first ).data != NULL;
			for ( uint32_t k = 0; k < commands[i].instances; ++k ) {
				const auto* instance = element<pod::Instance>( *scene, A::INSTANCES, commands[i].instanceID + k );
				const auto* object = instance ? element<pod::Instance::Object>( *scene, A::OBJECTS, instance->objectID ) : NULL;
				const auto* material = instance ? element<pod::Material>( *scene, A::MATERIALS, instance->materialID ) : NULL;
				if ( !object || !material || ::translucent( *material ) || ( sts && ::textureOf( s, *scene, instance->lightmapID ) ) ) continue;
				const auto& bounds = instance->bounds;
				if ( !( bounds.min.x <= bounds.max.x ) ) continue;
				pod::Vector3f lo = { 1e30f, 1e30f, 1e30f }, hi = { -1e30f, -1e30f, -1e30f };
				for ( int c = 0; c < 8; ++c ) {
					const pod::Vector4f p = ::clipOf( object->model, { c & 1 ? bounds.max.x : bounds.min.x, c & 2 ? bounds.max.y : bounds.min.y, c & 4 ? bounds.max.z : bounds.min.z } );
					lo = { std::min( lo.x, p.x ), std::min( lo.y, p.y ), std::min( lo.z, p.z ) }; hi = { std::max( hi.x, p.x ), std::max( hi.y, p.y ), std::max( hi.z, p.z ) };
				}
				const pod::Vector3f half = ( hi - lo ) * 0.5f;
				const float scale = std::sqrt( object->model[0] * object->model[0] + object->model[1] * object->model[1] + object->model[2] * object->model[2] );
				if ( limen::vector::dot( bounds.extent, bounds.extent ) * scale * scale > CASTER_RADIUS * CASTER_RADIUS ) continue; // (as the draw's own loop measures it)
				if ( blobbing ) blobs.push_back( { ( lo.x + hi.x ) * 0.5f, ( lo.z + hi.z ) * 0.5f, std::max( half.x, half.z ) * 1.1f, lo.y } );
				if ( projecting ) {
					pod::Vector4f square = { 1e30f, 1e30f, -1e30f, -1e30f };
					for ( int c = 0; c < 8; ++c ) {
						const pod::Vector2f m = ::onMap( projection, { c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z } );
						square = { std::min( square.x, m.x ), std::min( square.y, m.y ), std::max( square.z, m.x ), std::max( square.w, m.y ) };
					}
					if ( square.z >= 0.0f && square.x <= 1.0f && square.w >= 0.0f && square.y <= 1.0f ) shadowed.push_back( square );
				}
			}
		}
	} );
	static limen::stl::vector<pod::Vector3f> skinned, skinnedNormals; // (the renderer's thread's)
	static uint32_t encoded = 0, staggered = 0; // (frames encoded; skinned models kept anew)
	if ( !secondary ) ++encoded;
	static limen::mesh::Lighting lighting;
	::litVertices = 0;
	// the eye's view and projection, of the world and of the sky's room, once for all the draws (a view model's is its own)
	const pod::Matrix4f worldViewProjection = limen::matrix::multiply( secondary ? *through : view.camera.eyes[0].projection, view.camera.eyes[0].view );
	const pod::Matrix4f skyViewProjection = limen::matrix::multiply( view.camera.eyes[0].projection, view.camera.sky[0] );
	const ::Frustum worldFrustum( worldViewProjection ), skyFrustum( skyViewProjection );

	s.drawables.each( [&]( uint32_t drawable, Drawable& d ) {
		if ( d.scene != view.scene || d.state.cull == limen::renderer::Cull::BOTH ) return;
		if ( secondary && d.state.view > 0.0f ) return; // (a portal's eye holds no gun)
		auto* held = s.meshes.get( d.mesh );
		if ( !held || !held->mesh || held->mesh->indirect.count == 0 ) return;
		const limen::Mesh& mesh = *held->mesh;
		if ( d.commands.size() < mesh.indirect.count ) return; // not laid out yet
		const auto* commands = d.commands.data();
		const auto& eye = view.camera.eyes[0];
		pod::Matrix4f lens = eye.projection;
		// a view model: the eye's projection narrowed to its own field of view, its near nearer, its 1/w scaled up in front of everything
		if ( d.state.view > 0.0f ) {
			const float k = ( 1.0f / std::tan( 0.5f * d.state.view ) ) / std::max( 1.0e-6f, std::abs( lens(1,1) ) );
			for ( int r = 0; r < 4; ++r ) { lens(r,0) *= k; lens(r,1) *= k; }
			if ( lens(2,2) == 1.0f ) lens(2,3) = -2.0f * 0.01f; // (an infinite one's near, 1 cm)
		}
		if ( secondary && !d.state.sky ) lens = *through;
		const pod::Matrix4f viewProjection = d.state.view > 0.0f ? limen::matrix::multiply( lens, d.state.sky ? view.camera.sky[0] : eye.view ) : d.state.sky ? skyViewProjection : worldViewProjection;
		const ::Frustum* frustum = d.state.view > 0.0f ? NULL : d.state.sky ? &skyFrustum : &worldFrustum; // (a view model's: its box alone)
		const Cull cull = ::cullOf( d.state );
		const bool fogged = ( underwater || distant ) && !d.state.sky, hued = underwater && !d.state.sky; // (by the table; in the water's hue)
		// a map's sky geometry (seen by the sky's camera) behind the world and in front of the sky's cube: its 1/w scaled down as the cube's is, less
		Screen placed = screen;
		if ( d.state.sky ) placed.depth = 1.0e-3f;
		else if ( d.state.view > 0.0f ) placed.depth = 100.0f; // (a view model: nearer than the world's near plane, 1/w 10)
		if ( held->reached.size() != mesh.indirect.count ) held->reached.assign( mesh.indirect.count, ~0u );
		// what skins it, when an instance of it has joints (the mesh's positions, joints and weights)
		auto& skinning = held->skinning;
		if ( !skinning.found ) {
			for ( const auto& attribute : mesh.vertex.attributes ) {
				if ( !attribute.pointer ) continue;
				if ( attribute.descriptor.name == "position" ) skinning.position = &attribute;
				else if ( attribute.descriptor.name == "joints" ) skinning.joints = &attribute;
				else if ( attribute.descriptor.name == "weights" ) skinning.weights = &attribute;
				else if ( attribute.descriptor.name == "normal" ) skinning.normal = &attribute;
			}
			skinning.found = true;
		}
		const limen::Mesh::Attribute* skinPosition = skinning.position, * skinJoints = skinning.joints, * skinWeights = skinning.weights, * skinNormal = skinning.normal;
		const auto& jointBytes = scene->arrays[(size_t) A::JOINTS];
		const bool skinnable = skinPosition && skinJoints && skinWeights && !jointBytes.empty();
		const bool lightable = lighted && !d.state.sky && lightingMode != ext::pvr::settings::Lighting::FLAT; // (the sky's geometry is as it is painted)
		// lit with no normals (a minified mesh: they are left out): its geometry's, built once
		limen::Mesh::Attribute geometryNormal;
		if ( lightable && !skinNormal && mesh.vertex.count > 0 ) {
			if ( held->normals.size() != mesh.vertex.count ) limen::mesh::normalsOf( mesh, held->normals );
			geometryNormal.descriptor.name = "normal";
			geometryNormal.descriptor.type = limen::renderer::enums::Type::FLOAT;
			geometryNormal.descriptor.components = 3;
			geometryNormal.stride = sizeof( pod::Vector3f );
			geometryNormal.pointer = (uint8_t*) held->normals.data();
			skinNormal = &geometryNormal;
		}
		if ( skinnable ) held->skin.prepare( *skinPosition, *skinJoints, *skinWeights, commands, mesh.indirect.count, mesh.vertex.count, lightable ? skinNormal : NULL );

		size_t slot = 0; // (each draw's instance in turn: its place in what is kept of it)
		for ( size_t i = 0; i < mesh.indirect.count && i < mesh.buffer_views.size(); ++i ) {
			const auto& command = commands[i];
			const auto& mv = mesh.buffer_views[i];
			if ( command.indices < 3 ) continue;
			if ( held->draws.size() != mesh.indirect.count ) held->draws.clear();
			if ( held->draws.empty() ) {
				held->draws.resize( mesh.indirect.count );
				for ( size_t j = 0; j < held->draws.size() && j < mesh.buffer_views.size(); ++j ) {
					const auto& view = mesh.buffer_views[j];
					auto& draw = held->draws[j];
					draw.positions = ::attributeOf( view, "position", view.vertex.first ); draw.uvs = ::attributeOf( view, "uv", view.vertex.first );
					draw.sts = ::attributeOf( view, "st", view.vertex.first ); draw.colors = ::attributeOf( view, "color", view.vertex.first );
					draw.normals = ::attributeOf( view, "normal", view.vertex.first ); draw.indices = ::attributeOf( view, "index", view.index.first );
				}
			}
			const auto& draw = held->draws[i];
			const Attribute& positions = draw.positions, & uvs = draw.uvs, & sts = draw.sts, & colors = draw.colors, & indices = draw.indices;
			Attribute normals = draw.normals;
			if ( !normals.data && skinNormal == &geometryNormal ) normals = Attribute{ (const uint8_t*) ( held->normals.data() + mv.vertex.first ), sizeof( pod::Vector3f ), Type::FLOAT, 3 };
			if ( !positions.data || !indices.data ) continue;

			// as many vertices as its indices reach (a draw's vertex count is not kept by every mesh), found once
			const bool stripMesh = mv.topology == limen::mesh::Topology::STRIP; // (strips already: an export's)
			uint32_t& reached = held->reached[i];
			if ( reached == ~0u ) {
				reached = 0;
				const uint32_t end = stripMesh ? (uint32_t) limen::mesh::restartOf( indices.stride ) : ~0u;
				for ( size_t t = 0; t < command.indices; ++t ) {
					const uint32_t index = ::indexAt( indices.data, indices.stride, t );
					if ( !stripMesh || index != end ) reached = std::max( reached, index + 1 );
				}
			}
			// its triangles as strips, built once: in the order that makes them long, then strung together (each kept triangle a vertex instead of three); a
			// mesh of strips is sent as it is. Read in 16 bits where its vertices are fewer than 0xFFFF (Mesh::narrow: a 16-bit mesh's where they are, others'
			// narrowed once), else in 32
			const uint32_t* strip = NULL;
			const uint16_t* strip16 = NULL;
			size_t stripLength = 0;
			const bool narrows = reached < 0xFFFFu;
			if ( held->narrow.size() != mesh.indirect.count ) held->narrow.assign( mesh.indirect.count, {} );
			auto& narrowed = held->narrow[i];
			if ( stripMesh && command.indices > 0 ) {
				if ( indices.stride == sizeof( uint16_t ) ) { strip16 = (const uint16_t*) indices.data; stripLength = command.indices; }
				else if ( indices.stride == sizeof( uint32_t ) && !narrows ) { strip = (const uint32_t*) indices.data; stripLength = command.indices; }
				else {
					if ( narrowed.empty() ) {
						const uint32_t end = (uint32_t) limen::mesh::restartOf( indices.stride );
						narrowed.resize( command.indices );
						for ( size_t t = 0; t < command.indices; ++t ) { const uint32_t index = ::indexAt( indices.data, indices.stride, t ); narrowed[t] = index == end ? 0xFFFFu : (uint16_t) index; }
					}
					strip16 = narrowed.data(); stripLength = narrowed.size();
				}
			}
		#if LIMEN_USE_MESHOPT
			if ( !stripMesh && ext::pvr::settings::strips ) {
				if ( held->strips.size() != mesh.indirect.count ) held->strips.assign( mesh.indirect.count, {} );
				auto& stripped = held->strips[i];
				if ( stripped.empty() && narrowed.empty() ) {
					limen::stl::vector<uint32_t> list( command.indices - command.indices % 3 ), ordered( list.size() );
					for ( size_t t = 0; t < list.size(); ++t ) list[t] = ::indexAt( indices.data, indices.stride, t );
					meshopt_optimizeVertexCacheStrip( ordered.data(), list.data(), list.size(), reached );
					stripped.resize( meshopt_stripifyBound( ordered.size() ) );
					stripped.resize( meshopt_stripify( stripped.data(), ordered.data(), ordered.size(), reached, (uint32_t) ~0u ) );
					// (its restarts, ~0, all ones in 16 bits too)
					if ( narrows && !stripped.empty() ) { narrowed.assign( stripped.begin(), stripped.end() ); limen::stl::vector<uint32_t>().swap( stripped ); }
				}
				if ( !narrowed.empty() ) { strip16 = narrowed.data(); stripLength = narrowed.size(); }
				else if ( !stripped.empty() ) { strip = stripped.data(); stripLength = stripped.size(); }
			}
		#endif

			for ( uint32_t k = 0; k < command.instances; ++k ) {
				const size_t place = slot++;
				const auto* instance = element<pod::Instance>( *scene, A::INSTANCES, command.instanceID + k );
				if ( !instance ) continue;
				const auto* object = element<pod::Instance::Object>( *scene, A::OBJECTS, instance->objectID );
				const auto* material = element<pod::Material>( *scene, A::MATERIALS, instance->materialID );
				if ( !object || !material ) continue;

				// what it was recorded with (Drawable::Item), recorded again when what decided it changed: the camera's view records, a portal's decides as it goes
				Drawable::Item scratch;
				Drawable::Item* item = &scratch;
				bool again = true;
				{
					Drawable::Item::Stamp stamp;
					std::memset( (void*) &stamp, 0, sizeof( stamp ) );
					stamp.model = object->model; stamp.bounds = instance->bounds;
					stamp.material = instance->materialID; stamp.object = instance->objectID; stamp.lightmap = instance->lightmapID; stamp.joint = instance->jointID;
					stamp.mesh = held->version; stamp.recorded = scene->recorded; stamp.textures = s.textures.changed;
					stamp.shadows = ( shadowing ? 1 : 0 ) | ( blobbing ? 2 : 0 ) | ( projecting ? 4 : 0 ) | ( mapping ? 8 : 0 );
					if ( !secondary ) {
						if ( d.items.size() <= place ) d.items.resize( place + 1 );
						item = &d.items[place];
						again = !item->valid || !::sameWords( stamp, item->stamp );
					}
					if ( again ) {
						std::memcpy( (void*) &item->stamp, (const void*) &stamp, sizeof( stamp ) );
						item->valid = true; item->passesValid = false; item->cast.valid = false;
						// a detail that multiplies its colour (a monitor's scanlines, a wall's grime) as its texels' average, the PVR drawing one texture a pass
						item->tint = { 1, 1, 1 };
						if ( material->modeDetail == pod::Material::DetailMode::MULTIPLY || material->modeDetail == pod::Material::DetailMode::MOD2X ) if ( const auto* detail = ::heldOf( s, *scene, material->indexDetail ) ) {
							const float twice = material->modeDetail == pod::Material::DetailMode::MOD2X ? 2.0f : 1.0f, f = material->factorDetail;
							for ( int c = 0; c < 3; ++c ) item->tint[c] = 1.0f + ( detail->average[c] * twice - 1.0f ) * f;
						}
						// what it is drawn with: its texture by its UVs (modulated by a colour), its lightmap by its STs as a second pass multiplying what is there
						// (GLdc's); an additive one is light added, unlit and with no lightmap (whose pass would darken what it is added to as well), its fog fading
						// it out; an unlit one is its colour, with neither
						item->additive = material->modeAlpha == pod::Material::AlphaMode::ADDITIVE;
						item->unlit = item->additive || ( material->flags & pod::Material::Flags::UNLIT ) != 0;
						item->albedo = ::textureOf( s, *scene, material->indexAlbedo );
						item->lightmap = sts.data && !item->unlit ? ::textureOf( s, *scene, instance->lightmapID ) : NULL;
						// toward its blend texture where its vertices are painted (their alpha: the shaders' blend, its mask not read here): a pass over the first,
						// before its lightmap's
						item->blendAlbedo = uvs.data && colors.data && !item->additive ? ::textureOf( s, *scene, material->indexBlendAlbedo ) : NULL;
						// an iris over its eyeball at its st (DETAIL_AT_ST: Source's eyes), where it has no lightmap: a pass of its own over the first
						item->iris = ( material->flags & pod::Material::Flags::DETAIL_AT_ST ) && material->modeDetail == pod::Material::DetailMode::OVER && sts.data && !item->lightmap ? ::textureOf( s, *scene, material->indexDetail ) : NULL;
						// where it is: its bounds' centre in the world and its radius
						const auto& bounds = instance->bounds;
						item->bounded = bounds.min.x <= bounds.max.x;
						const pod::Vector4f middle = ::clipOf( object->model, item->bounded ? bounds.center : pod::Vector3f{} );
						item->center = { middle.x, middle.y, middle.z };
						const float scale = std::sqrt( object->model[0] * object->model[0] + object->model[1] * object->model[1] + object->model[2] * object->model[2] );
						item->radius = item->bounded ? std::sqrt( bounds.extent.x * bounds.extent.x + bounds.extent.y * bounds.extent.y + bounds.extent.z * bounds.extent.z ) * scale : 0.0f;
						// (the sphere round its bounds, however its axes are scaled)
						float most = scale;
						for ( int axis = 1; axis < 3; ++axis ) most = std::max( most, std::sqrt( object->model[axis * 4] * object->model[axis * 4] + object->model[axis * 4 + 1] * object->model[axis * 4 + 1] + object->model[axis * 4 + 2] * object->model[axis * 4 + 2] ) );
						item->reach = item->bounded ? std::sqrt( bounds.extent.x * bounds.extent.x + bounds.extent.y * bounds.extent.y + bounds.extent.z * bounds.extent.z ) * most : 0.0f;
						// (a blended one casts none: Vulkan's shadows take only its solid texels, few; a masked one casts as a solid one)
						item->caster = ( shadowing || blobbing || projecting || mapping ) && !item->lightmap && !d.state.sky && item->bounded && item->radius <= CASTER_RADIUS && !::translucent( *material );
						item->list = ::translucent( *material ) ? List::TR : material->modeAlpha == pod::Material::AlphaMode::MASK ? List::PT : List::OP;
					}
				}

				// its colour: the object's times the material's, all of it when it is not white (GL's: then its vertex colours are not read), as it is now
				pod::Vector4f constant = object->color * material->colorBase;
				for ( int c = 0; c < 3; ++c ) constant[c] *= item->tint[c];
				if ( constant.w == 0.0f ) continue;
				const bool uniform = constant != pod::Vector4f{ 1, 1, 1, 1 };
				const uint32_t constantARGB = ::argbOf( hued ? constant * hue : constant );
				const bool additive = item->additive, fades = additive && fogged, unlit = item->unlit;
				const auto* albedo = item->albedo, * blendAlbedo = item->blendAlbedo, * iris = item->iris;
				const auto* lightmap = item->lightmap;
				const auto& bounds = instance->bounds;
				const bool bounded = item->bounded, caster = item->caster;
				const pod::Vector3f center = item->center;
				const float radius = item->radius;
				// where it is drawn: its bounds, a skinned one's where its joints take it this frame (Skin::bounds, from its joints alone; none known: anywhere)
				const bool posed = skinnable && instance->jointID >= 0;
				pod::Vector3f lo = bounds.min, hi = bounds.max;
				const bool boxed = posed ? held->skin.bounds( i, (const pod::Matrix4f*) jointBytes.data(), jointBytes.size() / sizeof( pod::Matrix4f ), (size_t) instance->jointID, lo, hi ) : bounded && instance->jointID < 0;
				// whether any of it is on the screen: that box not wholly past one edge or behind the eye; one that is not is not lit, transformed or sent, and
				// is no receiver, but what it casts is still cast. What any of the box's corners is past (not known: all of it): none past the near plane, none
				// of its triangles is cut there
				bool seen = true;
				uint8_t past = NEAR_PLANE | OUTSIDE;
				const pod::Matrix4f toClip = limen::matrix::multiply( viewProjection, object->model );
				// (first its bounds' sphere, as it was recorded: wholly on the screen, or wholly past one edge, its corners are not needed)
				const int8_t sphere = boxed && !posed && frustum ? frustum->holds( center, item->reach ) : -1;
				if ( sphere >= 0 ) {
					seen = sphere == 1;
					past = seen ? 0 : OUTSIDE;
					if ( seen && !d.state.sky && d.state.view <= 0.0f ) seen = ::seenBy( *scene, view, d, place, object->model, lo, hi );
				} else if ( boxed ) {
					uint8_t all = NEAR_PLANE | OUTSIDE;
					past = 0;
					const ::Through corner( toClip );
					for ( int c = 0; c < 8; ++c ) {
						const pod::Vector4f q = corner( { c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z } );
						uint8_t codes = ::inside( q.z, q.w ) < 0.0f ? NEAR_PLANE : 0;
						if ( q.x < -q.w ) codes |= LEFT;
						if ( q.x > q.w ) codes |= RIGHT;
						if ( q.y < -q.w ) codes |= BELOW;
						if ( q.y > q.w ) codes |= ABOVE;
						all &= codes;
						past |= codes;
					}
					seen = all == 0;
					// nor is what the world's own visibility says its eye cannot see (a view model, the sky's room: not of the world)
					if ( seen && !d.state.sky && d.state.view <= 0.0f ) seen = ::seenBy( *scene, view, d, place, object->model, lo, hi );
				}
				// lit (Vulkan's Lambert): without a lightmap by the lights that reach it and the ambient, in its vertices' colours; with one by the lights that
				// move alone, added to its lightmap in the offset colour of the pass that draws it
				bool lit = false, offsetLit = false;
				const limen::mesh::Lighting* lighted = &lighting; // (what lights it: read only when it is lit)
				uint32_t generation = 0;
				if ( seen && lightable && normals.data && !unlit ) {
					// its lights as it chose them before, unless what chose them changed: as it was recorded, the scene's lights as they were, its ambient as
					// it was, they are, and are read as they were; else as the same lights, read the same, as it chose
					if ( d.chosen.size() <= place ) d.chosen.resize( place + 1 );
					auto& chosen = d.chosen[place];
					const int32_t shadowLight = shadowRead ? reading.light : -2;
					const bool kept = !again && chosen.valid && chosen.lit == scene->lit && chosen.key.mode == (uint8_t) lightingMode && chosen.key.shadow == shadowLight
						&& ( lightmap || ( ::sameWords( *(const decltype( object->ambient )*) (const void*) chosen.key.ambient, object->ambient ) && chosen.key.sceneAmbient == view.settings.ambient ) );
					if ( !kept ) {
						Drawable::Chosen::Key key;
						std::memset( (void*) &key, 0, sizeof( key ) );
						key.model = object->model; key.center = center; key.radius = radius;
						key.mode = (uint8_t) lightingMode; key.moving = lightmap != NULL; key.shadow = shadowLight;
						size_t picked[limen::mesh::Lighting::MOST];
						key.count = (uint32_t) limen::mesh::Lighting::select( lights, lightCount, center, radius, key.moving, ext::pvr::LIGHTS, picked );
						for ( uint32_t k = 0; k < key.count; ++k ) {
							const auto& l = lights[picked[k]];
							auto& taken = key.seen[k];
							key.sources[k] = (uint32_t) picked[k];
							taken.position = l.position; taken.color = l.color; taken.direction = l.direction; taken.range = l.range; taken.intensity = l.intensity;
							taken.cosOuter = l.cosOuter; taken.cosInner = l.cosInner; taken.exponent = l.exponent; taken.lobe = l.lobe; taken.type = l.type;
							for ( int a = 0; a < 3; ++a ) taken.attenuation[a] = l.attenuation[a];
						}
						if ( !lightmap ) { std::memcpy( key.ambient, (const void*) object->ambient, sizeof( key.ambient ) ); key.sceneAmbient = view.settings.ambient; }
						if ( !chosen.valid || !::sameWords( key, chosen.key ) ) {
							lighting.choose( lights, picked, key.count, object->model, center, radius );
							// the light all around it (a lightmap has its own): its place's, else the scene's
							if ( !lightmap ) {
								pod::Vector3f world[6];
								if ( limen::graph::ambientOf( *object, world ) ) lighting.ambient( world, object->model );
								else lighting.ambient( view.settings.ambient );
							}
							using L = ext::pvr::settings::Lighting;
							const auto mode = lightingMode;
							lighting.simplify( mode == L::AMBIENT ? limen::mesh::Lighting::Mode::AMBIENT : mode == L::DIRECTIONAL ? limen::mesh::Lighting::Mode::DIRECTIONAL : limen::mesh::Lighting::Mode::VERTEX );
							if ( shadowRead ) lighting.shadow( reading.light );
							if ( !chosen.valid || !lighting.same( chosen.lighting ) ) { chosen.lighting = lighting; ++chosen.generation; }
							std::memcpy( (void*) &chosen.key, (const void*) &key, sizeof( key ) );
							chosen.valid = true;
						}
						chosen.lit = scene->lit;
					}
					lighted = &chosen.lighting;
					generation = chosen.generation;
					lit = lightmap == NULL;
					offsetLit = lightmap != NULL && !chosen.lighting.empty();
				}
				const bool colored = uniform || colors.data || hued || lit || fades;
				const List list = item->list;
				if ( list == List::PT ) {
					// one reference for the frame (a register): the first cut material's, drawn at an alpha at least its cutoff (as the shaders' test, a byte at
					// least the reference); one of another cutoff is drawn by the first's, with a warning once
					const uint8_t reference = (uint8_t) std::clamp( std::ceil( std::fabs( material->factorAlphaCutoff ) * 255.0f - 1.0e-3f ), 0.0f, 255.0f );
					if ( !cutoff ) { frame.punchThrough = reference; cutoff = true; }
					else if ( reference != frame.punchThrough ) {
						static limen::stl::unordered_set<uint32_t> warned;
						if ( warned.emplace( ( (uint32_t) frame.punchThrough << 8 ) | reference ).second ) LIMEN_MSG_WARNING( "pvr: cut materials of cutoffs {:.3f} and {:.3f} in one frame: the PVR tests a frame's against one, the first's", frame.punchThrough / 255.0f, reference / 255.0f );
					}
				}
				// its passes as recorded, unless what they were recorded from changed
				{
					Drawable::Item::Passed passed;
					std::memset( (void*) &passed, 0, sizeof( passed ) );
					passed.fogScale = fogScale; passed.colored = colored; passed.lit = lit; passed.offsetLit = offsetLit; passed.fogged = fogged;
					passed.shadowing = shadowing; passed.mapping = mapping;
					if ( again || !item->passesValid || !::sameWords( passed, item->passed ) ) {
						std::memcpy( (void*) &item->passed, (const void*) &passed, sizeof( passed ) );
						item->passesValid = true;
						auto* recorded = item->passes;
						uint32_t count = 0;
						const auto* lightmapped = lightmap; // (taken by the first pass where it has no albedo: no pass of its own)
						{
							HeaderDesc desc;
							desc.list = list;
							desc.cull = cull;
							desc.alpha = list != List::OP;
							desc.fog = fogged && !additive ? Fog::TABLE : Fog::NONE;
							desc.modifier = shadowing && !d.state.sky && list != List::TR && !( mapping && lit ); // (in a shadow volume: darker; a caster too, in another's)
							if ( list != List::OP ) { desc.source = Blend::SOURCE_ALPHA; desc.destination = additive ? Blend::ONE : Blend::INVERSE_SOURCE_ALPHA; }
							if ( list == List::TR ) desc.depthWrite = false; // (what is seen through it is drawn after it, in the PVR's order; a punch-through is solid where drawn, and writes)
							bool st = false;
							if ( albedo && uvs.data ) ::sample( desc, *albedo, colored ? Shading::MODULATE_ALPHA : Shading::REPLACE );
							else if ( lightmapped ) { ::sample( desc, *lightmapped, Shading::MODULATE_ALPHA ); st = true; lightmapped = NULL; desc.offset = offsetLit; }
							recorded[count++] = { compile( desc ), list, cull, st, false };
						}
						if ( blendAlbedo && albedo ) {
							HeaderDesc desc;
							desc.list = List::TR;
							desc.cull = cull;
							desc.depth = Depth::GEQUAL; // (at its first pass's depth, as a lightmap's)
							desc.depthWrite = false;
							desc.alpha = true;
							desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA;
							desc.fog = fogged ? Fog::TABLE : Fog::NONE;
							::sample( desc, *blendAlbedo, Shading::MODULATE_ALPHA );
							desc.texture.ignoreAlpha = true; // (as far as its vertices say, not its texels)
							recorded[count++] = { compile( desc ), List::TR, cull, false, false };
						}
						if ( iris ) {
							HeaderDesc desc;
							desc.list = List::TR;
							desc.cull = cull;
							desc.depth = Depth::GEQUAL; // (at its first pass's depth)
							desc.depthWrite = false;
							desc.alpha = true;
							desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA; // (by the iris's alpha)
							desc.fog = fogged ? Fog::TABLE : Fog::NONE;
							::sample( desc, *iris, Shading::MODULATE ); // (lit as its eyeball, its alpha the iris's)
							desc.texture.clampU = desc.texture.clampV = true; // (none past its edges: no iris on the eyeball's sides)
							recorded[count++] = { compile( desc ), List::TR, cull, true, false };
						}
						if ( lightmapped && albedo && uvs.data ) {
							HeaderDesc desc;
							desc.list = List::TR;
							desc.cull = cull;
							desc.depth = Depth::GEQUAL; // (the translucent list's, whatever is asked: its own first pass is at its depth, and is not missed)
							desc.depthWrite = false;
							desc.source = Blend::ZERO; desc.destination = Blend::OTHER_COLOR; // what is there, times the lightmap
							::sample( desc, *lightmapped, Shading::REPLACE );
							// (fogged by its vertices: the table's colour is the first pass's)
							if ( fogged ) { desc.fog = Fog::VERTEX; desc.offset = true; }
							if ( offsetLit ) desc.offset = true;
							recorded[count++] = { compile( desc ), List::TR, cull, true, fogged };
						}
						item->count = count;
						item->vertexFog = false; // (a pass after the first fogged by its vertices: a lightmap's)
						for ( uint32_t p = 1; p < count; ++p ) item->vertexFog |= recorded[p].fogged;
					}
				}
				Pass passes[4];
				const uint32_t count = item->count;
				for ( uint32_t p = 0; p < count; ++p ) {
					const auto& recorded = item->passes[p];
					passes[p] = { recorded.header, recorded.list, recorded.cull, recorded.st, recorded.fogged ? &frame.fog : NULL, recorded.fogged ? fogScale : 0.0f };
				}
				const bool vertexFog = item->vertexFog;

				// skinned on the CPU: its positions (and normals, lit), the sum of its weighted joints, read instead of the mesh's; only when a pass draws it:
				// seen, or a caster whose box is on a map's square (a shadow volume is its bounds')
				bool mapped = caster && ( projecting || mapping );
				if ( mapped && posed && boxed ) {
					pod::Vector2f a[2] = { { 1e30f, 1e30f }, { 1e30f, 1e30f } }, b[2] = { { -1e30f, -1e30f }, { -1e30f, -1e30f } }; // (each map's least and most)
					for ( int c = 0; c < 8; ++c ) {
						const pod::Vector4f w = ::clipOf( object->model, { c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z } );
						for ( int m = 0; m < 2; ++m ) {
							const pod::Vector2f at = ::onMap( m == 0 ? projection : making.projection, { w.x, w.y, w.z } );
							a[m] = { std::min( a[m].x, at.x ), std::min( a[m].y, at.y ) }; b[m] = { std::max( b[m].x, at.x ), std::max( b[m].y, at.y ) };
						}
					}
					const auto on = [&]( int m ) { return b[m].x >= 0.0f && a[m].x <= 1.0f && b[m].y >= 0.0f && a[m].y <= 1.0f; };
					mapped = ( projecting && on( 0 ) ) || ( mapping && making.valid && on( 1 ) );
				}
				Attribute from = positions, turned = normals;
				uint32_t pose = 0; // (which places its light is of: its mesh's, else a kept skinning's, ~0 one of this frame alone)
				bool windowed = false; // (its light kept through a window of frames, whatever lights it meanwhile: settings::skinnedLightEvery)
				if ( posed && ( seen || mapped ) ) {
					pose = ~0u;
					const bool turning = ( lit || offsetLit ) && held->skin.normals.size() == held->skin.positions.size();
					// further from the eye than settings::skinFarDistance, skinned again every skinFarEvery frames, as it was kept between (its own, not the
					// frame's scratch)
					pod::Vector3f at = center;
					if ( boxed ) { const pod::Vector4f w = ::clipOf( object->model, ( lo + hi ) * 0.5f ); at = { w.x, w.y, w.z }; }
					const pod::Vector3f away = at - view.camera.position;
					const uint32_t every = ext::pvr::settings::skinFarEvery;
					const float beyond = ext::pvr::settings::skinFarDistance;
					pod::Vector3f* into = NULL, * intoNormals = NULL;
					size_t room = 0;
					bool skin = true;
					if ( every > 1 && limen::vector::dot( away, away ) > beyond * beyond ) {
						if ( d.posed.size() <= place ) d.posed.resize( place + 1 );
						auto& kept = d.posed[place];
						const bool same = kept.version == held->version && kept.draw == i && kept.turned == turning && kept.positions.size() >= mesh.vertex.count;
						if ( kept.positions.size() < mesh.vertex.count ) kept.positions.resize( mesh.vertex.count );
						if ( turning && kept.normals.size() < mesh.vertex.count ) kept.normals.resize( mesh.vertex.count );
						skin = !same || encoded - kept.frame >= every;
						// (one kept anew is skinned again sooner by a share of the interval: not all of them on the same frames)
						if ( skin ) { kept.frame = same ? encoded : encoded - staggered++ % every; kept.version = held->version; kept.draw = (uint32_t) i; kept.turned = turning; ++kept.skinned; }
						into = kept.positions.data(); intoNormals = kept.normals.data(); room = kept.positions.size();
						pose = kept.skinned;
					} else {
						if ( skinned.size() < mesh.vertex.count ) skinned.resize( mesh.vertex.count );
						if ( turning && skinnedNormals.size() < mesh.vertex.count ) skinnedNormals.resize( mesh.vertex.count );
						into = skinned.data(); intoNormals = skinnedNormals.data(); room = skinned.size();
						// lit every skinnedLightEvery frames, its window's (one model's staggered from another's by where it is drawn), its light kept between
						if constexpr ( ext::pvr::settings::skinnedLightEvery > 1 ) {
							pose = 0x80000000u | ( ( encoded + drawable + (uint32_t) place ) / ext::pvr::settings::skinnedLightEvery );
							windowed = true;
						}
					}
					if ( skin ) {
						LIMEN_PROFILE_ZONE( "pvr: skin" );
						held->skin.apply( i, (const pod::Matrix4f*) jointBytes.data(), jointBytes.size() / sizeof( pod::Matrix4f ), (size_t) instance->jointID, into, room, turning ? intoNormals : NULL );
						s.counts.skinned += reached;
					}
					from = Attribute{ (const uint8_t*) ( into + mv.vertex.first ), sizeof( pod::Vector3f ), Type::FLOAT, 3 };
					if ( turning ) turned = Attribute{ (const uint8_t*) ( intoNormals + mv.vertex.first ), sizeof( pod::Vector3f ), Type::FLOAT, 3 };
				}
				Shade shade;
				shade.from = from; shade.turned = turned; shade.lighting = lighted; shade.lit = lit;
				shade.floats = from.type == Type::FLOAT && turned.type == Type::FLOAT && from.components >= 3 && turned.components >= 3;
				if ( shadowRead && lighted->shadowed >= 0 ) { shade.map = &reading; shade.model = &object->model; }
				for ( uint32_t p = 0; p < count; ++p ) passes[p].shade = lit || offsetLit ? &shade : NULL;
				// its light kept from the frames before while what lights it is the same (its places its mesh's or a kept skinning's; not read against a
				// shadow map, which changes as what casts moves): lit again when its lights, its transform or how they are read change (a windowed one's,
				// when its window does)
				if ( seen && ( lit || offsetLit ) && pose != ~0u && !shade.map ) {
					if ( d.lit.size() <= place ) d.lit.resize( place + 1 );
					auto& kept = d.lit[place];
					if ( kept.version != held->version || kept.draw != i || kept.pose != pose || kept.light.size() != reached || ( !windowed && kept.generation != generation ) ) {
						kept.generation = generation; kept.version = held->version; kept.draw = (uint32_t) i; kept.pose = pose;
						kept.light.assign( reached, 0 );
					}
					shade.kept = kept.light.data();
				}

				// its vertices, transformed once for all its passes (quantized positions' integers taken as they are, the clip matrix dequantizing them)
				const bool integers = from.quantized;
				const Attribute places = integers ? ::integersOf( from ) : from;
				const pod::Matrix4f clip = integers ? limen::matrix::multiply( toClip, ::dequantizing( from ) ) : toClip;
				::reserve( reached );
				if ( seen ) {
					Source source;
					source.places = places; source.uvs = uvs; source.sts = sts; source.colors = colors;
					source.constant = constantARGB; source.hue = hue;
					source.own = !uniform && colors.data; source.hued = hued; source.paint = blendAlbedo && uniform;
					source.unlit = lit || offsetLit;
				source.kept = shade.kept; source.keptLit = shade.lit;
					source.clipped = ( past & NEAR_PLANE ) || blobbing || projecting;
					source.fog = vertexFog || fades ? &frame.fog : NULL; source.vertexFog = vertexFog; source.fades = fades; source.fogScale = fogScale;
					LIMEN_PROFILE_ZONE( "pvr: transform" );
					::prepare( source, clip, reached, placed, ::transformed.data(), ::extra.data() );
					s.counts.prepared += reached;
				}

				if ( seen ) {
					LIMEN_PROFILE_ZONE( "pvr: send (lit as sent)" );
					for ( uint32_t p = 0; p < count; ++p ) {
						const auto& pass = passes[p];
						auto& out = frame.lists[(uint8_t) pass.list];
						*out.grow( 1 ) = Parameter( pass.header );
						++s.counts.headers;
						if ( strip ) { s.counts.vertices += ::strips( out, pass, ::transformed.data(), ::extra.data(), strip, stripLength, placed ); continue; }
						if ( strip16 ) { s.counts.vertices += ::strips( out, pass, ::transformed.data(), ::extra.data(), strip16, stripLength, placed ); continue; }
						for ( size_t t = 0; t + 2 < command.indices; t += 3 ) {
							s.counts.vertices += ::triangle( out, pass, ::transformed.data(), ::extra.data(), ::indexAt( indices.data, indices.stride, t ), ::indexAt( indices.data, indices.stride, t + 1 ), ::indexAt( indices.data, indices.stride, t + 2 ), placed );
						}
					}
				}
				// the blobs over it, as a receiver
				if ( seen && blobbing && !caster && !d.state.sky && list != List::TR && !blobs.empty() ) {
					pod::Vector3f lo = { 1e30f, 1e30f, 1e30f }, hi = { -1e30f, -1e30f, -1e30f };
					if ( bounded ) for ( int c = 0; c < 8; ++c ) {
						const pod::Vector4f p = ::clipOf( object->model, { c & 1 ? bounds.max.x : bounds.min.x, c & 2 ? bounds.max.y : bounds.min.y, c & 4 ? bounds.max.z : bounds.min.z } );
						lo = { std::min( lo.x, p.x ), std::min( lo.y, p.y ), std::min( lo.z, p.z ) }; hi = { std::max( hi.x, p.x ), std::max( hi.y, p.y ), std::max( hi.z, p.z ) };
					}
					// the blobs that reach it, then its vertices in the world, then its triangles under them
					static limen::stl::vector<const Blob*> reaching;
					reaching.clear();
					for ( const auto& blob : blobs ) {
						if ( bounded && ( hi.x < blob.x - blob.radius || lo.x > blob.x + blob.radius || hi.z < blob.z - blob.radius || lo.z > blob.z + blob.radius || lo.y > blob.bottom + 0.1f || hi.y < blob.bottom - BLOB_BELOW ) ) continue;
						reaching.push_back( &blob );
					}
					if ( !reaching.empty() ) {
						static limen::stl::vector<pod::Vector3f> worlds;
						if ( worlds.size() < reached ) worlds.resize( reached );
						for ( uint32_t v = 0; v < reached; ++v ) {
							float p[3] = { 0, 0, 0 };
							::fetch( from, v, p, 3 );
							const pod::Vector4f c = ::clipOf( object->model, { p[0], p[1], p[2] } );
							worlds[v] = { c.x, c.y, c.z };
						}
						HeaderDesc desc;
						desc.list = List::TR; desc.cull = cull; desc.depth = Depth::GEQUAL; desc.depthWrite = false; desc.offset = true;
						desc.source = Blend::ZERO; desc.destination = Blend::OTHER_COLOR; // (what is there, times the blob)
						desc.texture.enabled = true; desc.texture.layout = s.blob.layout; desc.texture.shading = Shading::MODULATE;
						desc.texture.clampU = desc.texture.clampV = true;
						const size_t sent = ::blobbed( frame.lists[(uint8_t) List::TR], compile( desc ), ::transformed.data(), ::extra.data(), placed, worlds.data(), indices, command.indices, stripMesh, cull, reaching.data(), reaching.size(), BLOB_BELOW );
						if ( sent ) { ++s.counts.headers; s.counts.vertices += sent; }
					}
				}
				// the map's casters over it, as a receiver (its vertices along the light, how each looks at it)
				static limen::stl::vector<pod::Vector4f> squares; // (the casters' squares its bounds are under)
				squares.clear();
				if ( seen && projecting && !caster && !d.state.sky && list != List::TR && !shadowed.empty() ) {
					// (its bounds along the light first: under no caster's square, nothing to do)
					pod::Vector4f square = { 1e30f, 1e30f, -1e30f, -1e30f };
					for ( int c = 0; c < 8 && bounded; ++c ) {
						const pod::Vector4f p = ::clipOf( object->model, { c & 1 ? bounds.max.x : bounds.min.x, c & 2 ? bounds.max.y : bounds.min.y, c & 4 ? bounds.max.z : bounds.min.z } );
						const pod::Vector2f m = ::onMap( projection, { p.x, p.y, p.z } );
						square = { std::min( square.x, m.x ), std::min( square.y, m.y ), std::max( square.z, m.x ), std::max( square.w, m.y ) };
					}
					for ( const auto& other : shadowed ) if ( !bounded || !( square.z < other.x || square.x > other.z || square.w < other.y || square.y > other.w ) ) squares.push_back( other );
				}
				if ( !squares.empty() ) {
					HeaderDesc desc;
					desc.list = List::TR; desc.cull = cull; desc.depth = Depth::GEQUAL; desc.depthWrite = false;
					desc.source = Blend::ZERO; desc.destination = Blend::OTHER_COLOR; // (what is there, times the map)
					desc.texture.enabled = true; desc.texture.layout = shadowMap.layout; desc.texture.shading = Shading::REPLACE;
					desc.texture.clampU = desc.texture.clampV = true;
					const size_t sent = ::projected( frame.lists[(uint8_t) List::TR], compile( desc ), ::transformed.data(), ::extra.data(), placed, ::onMapOf( projection, object->model, 1.0f ), from, turned, reached, indices, command.indices, stripMesh, cull, squares.data(), squares.size() );
					if ( sent ) { ++s.counts.headers; s.counts.vertices += sent; }
				}
				// its silhouette in the map
				const bool known = !posed || seen || mapped; // (its places this frame: a skinned one not skinned is off the maps)
				if ( caster && projecting && known ) {
					const auto& silhouette = ::silhouetteOf( *held, i, mesh.indirect.count, positions, indices, command.indices, stripMesh, reached );
					// each corner along the light, flat, and which edges of the map it is past (a triangle wholly past one not sent)
					static limen::stl::vector<pod::Vector2f> pixels;
					static limen::stl::vector<uint8_t> past;
					if ( pixels.size() < silhouette.corners.size() ) { pixels.resize( silhouette.corners.size() ); past.resize( silhouette.corners.size() ); }
					const ObjectOnMap toPixels = ::onMapOf( projection, object->model, (float) MAP_SIDE );
					for ( size_t k = 0; k < silhouette.corners.size(); ++k ) {
						float p[3] = { 0, 0, 0 };
						::fetch( from, silhouette.corners[k], p, 3 );
						const pod::Vector2f at = pixels[k] = ::onMap( toPixels, p );
						past[k] = ( at.x < 0.0f ? 1 : 0 ) | ( at.x > MAP_SIDE ? 2 : 0 ) | ( at.y < 0.0f ? 4 : 0 ) | ( at.y > MAP_SIDE ? 8 : 0 );
					}
					auto& out = shadowMap.frame.lists[(uint8_t) List::OP];
					const uint32_t grey = ext::pvr::argb( frame.shadowScale / 256.0f, frame.shadowScale / 256.0f, frame.shadowScale / 256.0f, 1.0f );
					bool headed = false;
					for ( size_t t = 0; t + 2 < silhouette.triangles.size(); t += 3 ) {
						const uint32_t* tri = &silhouette.triangles[t];
						if ( past[tri[0]] & past[tri[1]] & past[tri[2]] ) continue;
						const pod::Vector2f& a = pixels[tri[0]];
						const pod::Vector2f& b = pixels[tri[1]];
						const pod::Vector2f& c = pixels[tri[2]];
						if ( !( std::fabs( ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x ) ) >= DEGENERATE ) ) continue;
						if ( !headed ) { *out.grow( 1 ) = Parameter( ::flatHeader() ); headed = true; }
						Parameter* to = out.grow( 3 );
						for ( int k = 0; k < 3; ++k ) {
							Vertex v;
							v.flags = pcw::VERTEX | ( k == 2 ? pcw::END_OF_STRIP : 0 );
							v.x = pixels[tri[k]].x; v.y = pixels[tri[k]].y; v.z = 1.0f; v.argb = grey;
							to[k] = Parameter( v );
						}
					}
				}
				// its silhouette's depth in this frame's shadow map
				if ( caster && mapping && making.valid && known ) {
					const auto& silhouette = ::silhouetteOf( *held, i, mesh.indirect.count, positions, indices, command.indices, stripMesh, reached );
					static limen::stl::vector<pod::Vector3f> corners;
					if ( corners.size() < silhouette.corners.size() ) corners.resize( silhouette.corners.size() );
					for ( size_t k = 0; k < silhouette.corners.size(); ++k ) {
						float p[3] = { 0, 0, 0 };
						::fetch( from, silhouette.corners[k], p, 3 );
						const pod::Vector4f c = ::clipOf( object->model, { p[0], p[1], p[2] } );
						corners[k] = { c.x, c.y, c.z };
					}
					for ( size_t t = 0; t + 2 < silhouette.triangles.size(); t += 3 ) ::rasterize( making, corners[silhouette.triangles[t]], corners[silhouette.triangles[t + 1]], corners[silhouette.triangles[t + 2]] );
				}
				// its shadow
				if ( caster && shadowing ) {
					LIMEN_PROFILE_ZONE( "pvr: shadow volume" );
					// (the light it is cast from, as it was recorded while the scene's lights are as they were)
					if ( again || item->strongestLit != scene->lit ) { item->strongest = limen::mesh::Lighting::strongest( lights, lightCount, center, radius, true ); item->strongestLit = scene->lit; }
					const int strongest = item->strongest;
					if ( strongest >= 0 ) s.counts.vertices += ::volume( frame, viewProjection, object->model, bounds.min, bounds.max, instance->jointID >= 0, lights[strongest], view.camera.position, VOLUME_LENGTH, placed, secondary ? NULL : &item->cast );
				}
				++s.counts.items;
			}
		}
	} );
	s.counts.lit = ::litVertices;
	// the map's white edge, over its casters (drawn whenever a caster is in it: what is under it was drawn again reading it)
	if ( secondary ) return;
	shadowMap.drawn = projecting && !shadowed.empty();
	if ( shadowMap.drawn ) {
		const float side = (float) MAP_SIDE;
		::flatRectangle( shadowMap.frame, 0, 0, side, 1, 0xFFFFFFFF ); ::flatRectangle( shadowMap.frame, 0, side - 1, side, side, 0xFFFFFFFF );
		::flatRectangle( shadowMap.frame, 0, 0, 1, side, 0xFFFFFFFF ); ::flatRectangle( shadowMap.frame, side - 1, 0, side, side, 0xFFFFFFFF );
	}
}

// portals: each first-level view (settings::portals of them) drawn as a frame of its own into its texture, what the camera would see of it within its
// opening's box on the screen; the opening drawn in the camera's frame with it, a texel where the camera sees that place of the screen (no stencil here)
namespace {
	using namespace ext::pvr;
	bool portalTexture( State& s, State::Portal& portal, uint32_t side ) {
		if ( portal.memory != vram::NONE && portal.layout.width == side ) return true;
		if ( portal.memory != vram::NONE ) { s.retired.push_back( { portal.memory } ); portal.memory = vram::NONE; }
		portal.memory = vram::allocate( side * side * 2 );
		if ( portal.memory == vram::NONE ) return false;
		portal.layout = { portal.memory, (uint16_t) side, (uint16_t) side, Pixel::RGB565, false };
		return true;
	}
}
void ext::pvr::encodePortals( State& s, const View& view, Frame& frame ) {
	for ( auto& portal : s.portals ) portal.drawn = false;
	const auto& portals = view.portals;
	const uint32_t most = std::min<uint32_t>( ext::pvr::settings::portals, State::PORTALS );
	if ( view.camera.count == 0 || portals.count == 0 || most == 0 ) return;
	uint32_t side = 32;
	while ( side < std::min<uint32_t>( ext::pvr::settings::portalSide, 1024 ) ) side <<= 1; // (a power of two)
	const auto& eye = view.camera.eyes[0];
	const pod::Matrix4f clip = limen::matrix::multiply( eye.projection, eye.view );
	const Screen screen{ frame.width * 0.5f, frame.height * 0.5f };
	constexpr uint32_t SIDES = 32, RINGS = 4;
	constexpr float SKIN = 0.01f; // (portals.slangh's PORTAL_SKIN: in front of what it is on)
	uint32_t used = 0;
	for ( uint32_t k = 0; k < std::min( portals.count, limen::renderer::ViewPortals::MAX ) && used < most; ++k ) {
		const auto& v = portals.views[k];
		if ( v.eye.w != 0.0f ) continue; // (the camera's own: one deep)
		const pod::Vector3f centre = { v.centre.x, v.centre.y, v.centre.z }, right = { v.right.x, v.right.y, v.right.z }, up = { v.up.x, v.up.y, v.up.z }, normal = { v.normal.x, v.normal.y, v.normal.z };
		// its opening's box on the screen (all of it when the eye is at its plane), a texel's margin round it
		float x0 = 1, y0 = 1, x1 = -1, y1 = -1;
		bool near = false;
		for ( uint32_t i = 0; i < SIDES; ++i ) {
			const float a = 6.2831853f * (float) i / (float) SIDES;
			const float square = v.centre.w > 0.5f ? 1.0f / std::max( std::fabs( std::cos( a ) ), std::fabs( std::sin( a ) ) ) : 1.0f; // (its whole rectangle)
			const pod::Vector4f c = ::clipOf( clip, centre + ( right * std::cos( a ) + up * std::sin( a ) ) * square );
			if ( c.w <= 1.0e-3f ) { near = true; break; }
			x0 = std::min( x0, c.x / c.w ); x1 = std::max( x1, c.x / c.w ); y0 = std::min( y0, c.y / c.w ); y1 = std::max( y1, c.y / c.w );
		}
		if ( near ) { x0 = y0 = -1; x1 = y1 = 1; }
		const float margin = 2.0f / (float) side;
		x0 = std::max( -1.0f, x0 - margin ); y0 = std::max( -1.0f, y0 - margin ); x1 = std::min( 1.0f, x1 + margin ); y1 = std::min( 1.0f, y1 + margin );
		if ( x0 >= x1 || y0 >= y1 ) continue; // (off the screen)
		auto& portal = s.portals[used];
		if ( !::portalTexture( s, portal, side ) ) break;
		// its eye: the camera's projection onto that box; its world's with the near plane where it comes out (what `back` takes behind the opening), in its eye
		const float cx = ( x0 + x1 ) * 0.5f, cy = ( y0 + y1 ) * 0.5f, hx = ( x1 - x0 ) * 0.5f, hy = ( y1 - y0 ) * 0.5f;
		pod::Matrix4f boxed = eye.projection;
		for ( int c = 0; c < 4; ++c ) {
			boxed(0,c) = ( eye.projection(0,c) - cx * eye.projection(3,c) ) / hx;
			boxed(1,c) = ( eye.projection(1,c) - cy * eye.projection(3,c) ) / hy;
		}
		float plane[4];
		for ( int c = 0; c < 3; ++c ) plane[c] = -( v.back(0,c) * normal.x + v.back(1,c) * normal.y + v.back(2,c) * normal.z );
		plane[3] = normal.x * ( centre.x - v.back(0,3) ) + normal.y * ( centre.y - v.back(1,3) ) + normal.z * ( centre.z - v.back(2,3) );
		const pod::Matrix4f toWorld = limen::matrix::inverse( v.view );
		pod::Matrix4f cut = boxed;
		for ( int c = 0; c < 4; ++c ) {
			float seen = 0; // (the plane in its eye's space)
			for ( int r = 0; r < 4; ++r ) seen += plane[r] * toWorld(r,c);
		#if LIMEN_ENV_DREAMCAST
			cut(2,c) = seen - boxed(3,c); // (inside: z + w)
		#else
			cut(2,c) = boxed(3,c) - seen; // (inside: w - z)
		#endif
		}
		View through = view;
		through.ownShadows = true; through.shadows = ext::pvr::settings::Shadows::OFF;
		through.camera.count = 1;
		through.eye = k + 1; // (setSeen's eyes: the camera's, then each view's)
		through.camera.eyes[0].view = v.view;
		through.camera.eyes[0].projection = boxed;
		through.camera.position = { v.eye.x, v.eye.y, v.eye.z };
		// (its sky camera: the sky's place and its eye's over the sky's scale, turned as its eye is)
		through.camera.sky[0] = v.view;
		if ( portals.sky.w > 0.0f ) {
			const pod::Vector3f at = pod::Vector3f{ portals.sky.x, portals.sky.y, portals.sky.z } + pod::Vector3f{ v.eye.x, v.eye.y, v.eye.z } / portals.sky.w;
			for ( int r = 0; r < 3; ++r ) through.camera.sky[0](r,3) = -( v.view(r,0) * at.x + v.view(r,1) * at.y + v.view(r,2) * at.z );
		}
		auto& f = portal.frame;
		f.clear();
		f.width = f.height = side;
		f.background = frame.background;
		f.punchThrough = frame.punchThrough;
		ext::pvr::encode( s, through, f, &cut );
		portal.drawn = true;
		++used;

		// the opening in the camera's frame: rings round its middle, each corner's texel where the camera sees it in the box (the texture's rows from the top)
		HeaderDesc desc;
		desc.list = List::OP; desc.depth = Depth::GEQUAL; desc.depthWrite = true;
		desc.texture.enabled = true; desc.texture.layout = portal.layout; desc.texture.shading = Shading::REPLACE;
		desc.texture.clampU = desc.texture.clampV = true;
		Pass pass;
		pass.header = compile( desc );
		auto& out = frame.lists[(uint8_t) List::OP];
		*out.grow( 1 ) = Parameter( pass.header );
		++s.counts.headers;
		const uint32_t corners = 1 + RINGS * SIDES;
		::reserve( corners );
		const pod::Vector3f middle = centre + normal * SKIN;
		for ( uint32_t i = 0; i < corners; ++i ) {
			const uint32_t ring = i == 0 ? 0 : 1 + ( i - 1 ) / SIDES, at = i == 0 ? 0 : ( i - 1 ) % SIDES;
			const float a = 6.2831853f * (float) at / (float) SIDES, r = (float) ring / (float) RINGS;
			const float square = v.centre.w > 0.5f ? 1.0f / std::max( std::fabs( std::cos( a ) ), std::fabs( std::sin( a ) ) ) : 1.0f;
			const pod::Vector4f c = ::clipOf( clip, middle + ( right * std::cos( a ) + up * std::sin( a ) ) * ( r * square ) );
			::make( transformed[i], extra[i], c.x, c.y, c.z, c.w, screen );
			Vertex& m = *(Vertex*) &transformed[i];
			const float w = c.w > 1.0e-6f ? c.w : 1.0e-6f;
			m.u = ( ( c.x / w - cx ) / hx + 1.0f ) * 0.5f; m.v = ( 1.0f - ( c.y / w - cy ) / hy ) * 0.5f;
			m.argb = 0xFFFFFFFF; m.oargb = 0;
		}
		const auto corner = []( uint32_t ring, uint32_t at ) { return ring == 0 ? 0u : 1 + ( ring - 1 ) * SIDES + at % SIDES; };
		for ( uint32_t ring = 0; ring < RINGS; ++ring ) for ( uint32_t at = 0; at < SIDES; ++at ) {
			const uint32_t a = corner( ring, at ), b = corner( ring, at + 1 ), c = corner( ring + 1, at + 1 ), d = corner( ring + 1, at );
			if ( ring > 0 ) s.counts.vertices += ::triangle( out, pass, transformed.data(), extra.data(), a, c, b, screen );
			s.counts.vertices += ::triangle( out, pass, transformed.data(), extra.data(), a, d, c, screen );
		}
	}
}

size_t ext::pvr::volumeForTests( Frame& frame, const pod::Matrix4f& viewProjection, const pod::Vector3f& min, const pod::Vector3f& max, const pod::Light& light, const pod::Vector3f& eye ) {
	return ::volume( frame, viewProjection, limen::matrix::identity(), min, max, false, light, eye, 20.0f, Screen{ frame.width * 0.5f, frame.height * 0.5f }, NULL );
}
bool ext::pvr::visibilityForTests( const pod::Light* lights, size_t count, const pod::Vector3f& eye, const pod::Vector3f* casters, size_t corners, const pod::Vector3f* at, float* seen, size_t places ) {
	DepthMap map;
	if ( !::startMap( map, lights, count, eye ) ) return false;
	for ( size_t k = 0; k + 2 < corners; k += 3 ) ::rasterize( map, casters[k], casters[k + 1], casters[k + 2] );
	for ( size_t k = 0; k < places; ++k ) seen[k] = ::visibilityOf( map, at[k] );
	return true;
}
size_t ext::pvr::sendForTests( ParameterList& out, const pod::Vector4f* clip, const uint32_t* colors, size_t count, const uint32_t* indices, size_t n, bool strip, Cull cull, uint32_t width, uint32_t height ) {
	const Screen screen{ width * 0.5f, height * 0.5f };
	::reserve( count );
	for ( size_t v = 0; v < count; ++v ) {
		::make( ::transformed[v], ::extra[v], clip[v].x, clip[v].y, clip[v].z, clip[v].w, screen );
		Vertex& m = *(Vertex*) &::transformed[v];
		m.u = m.v = 0; m.argb = colors[v]; m.oargb = 0;
	}
	Pass pass;
	pass.cull = cull;
	HeaderDesc desc;
	desc.cull = cull;
	pass.header = compile( desc );
	*out.grow( 1 ) = Parameter( pass.header );
	if ( strip ) return ::strips( out, pass, ::transformed.data(), ::extra.data(), indices, n, screen );
	size_t sent = 0;
	for ( size_t t = 0; t + 2 < n; t += 3 ) sent += ::triangle( out, pass, ::transformed.data(), ::extra.data(), indices[t], indices[t + 1], indices[t + 2], screen );
	return sent;
}

#endif
