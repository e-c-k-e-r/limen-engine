#pragma once

#include <limen/config.h>
#include <limen/utils/memory/vector.h>
#include <cstdint>
#include <algorithm>

// a software rasterizer: triangles on the screen, each pixel they cover handed to the caller, which tests, shades and blends it itself
// (the PVR backend's reference on the PC draws with it; a depth-only pass for visibility could later)
namespace limen {
	namespace raster {
		// x, y in pixels (y down, a pixel's centre at +0.5); z what the caller compares, interpolated linearly on the screen; invW 1/w, for attributes interpolated in perspective (1 for all three: on the screen)
		struct LIMEN_API Vertex {
			float x = 0.0f, y = 0.0f;
			float z = 0.0f;
			float invW = 1.0f;
		};
		// pixels [x0, x1) x [y0, y1): what a triangle is drawn into (a tile, the whole target)
		struct LIMEN_API Rect {
			int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		};
		// which winding, as it looks on the screen, is dropped
		enum class Cull : uint8_t { NONE, CW, CCW };

		// a pixel a triangle covers: its depth, and its weights of the triangle's vertices (in the order given) for attributes
		struct LIMEN_API Fragment {
			int32_t x = 0, y = 0;
			float z = 0.0f;
			float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
		};
		inline float interpolate( const Fragment& f, float a, float b, float c ) { return f.b0 * a + f.b1 * b + f.b2 * c; }

		// a triangle set up to draw: its edges in fixed point (SUBPIXEL bits a pixel), wound clockwise on the screen
		static constexpr int32_t SUBPIXEL = 8;
		struct LIMEN_API Triangle {
			int64_t x[3], y[3]; // fixed point, clockwise
			int64_t area = 0; // twice its area, > 0
			uint8_t order[3] = { 0, 1, 2 }; // the given vertex each of x/y is
			bool topLeft[3] = {}; // edge i (from vertex i to i + 1) is a top or left one: its pixel centres are covered
			float z[3] = {}, invW[3] = {}; // in the given order
			Rect bounds; // the pixels whose centres it may cover
			bool clockwise = true; // as given, on the screen
		};
		// false: nothing to draw (no area, culled)
		bool LIMEN_API setup( Triangle&, const Vertex& a, const Vertex& b, const Vertex& c, Cull cull = Cull::NONE );

		// calls fragment( const Fragment& ) for each pixel of the rect whose centre the triangle covers (a shared edge's pixels go to one of its two triangles)
		template<typename F>
		void draw( const Triangle& t, const Rect& clip, F&& fragment ) {
			const int32_t x0 = std::max( t.bounds.x0, clip.x0 ), x1 = std::min( t.bounds.x1, clip.x1 );
			const int32_t y0 = std::max( t.bounds.y0, clip.y0 ), y1 = std::min( t.bounds.y1, clip.y1 );
			if ( x0 >= x1 || y0 >= y1 ) return;

			// edge i: E(p) = A x + B y + C, > 0 inside; a pixel steps it by A (x) or B (y) times a pixel's fixed size
			int64_t A[3], B[3], C[3], bias[3];
			for ( int i = 0; i < 3; ++i ) {
				const int j = ( i + 1 ) % 3;
				A[i] = -( t.y[j] - t.y[i] );
				B[i] = t.x[j] - t.x[i];
				C[i] = -( A[i] * t.x[i] + B[i] * t.y[i] );
				bias[i] = t.topLeft[i] ? 0 : -1;
			}
			const int64_t one = int64_t(1) << SUBPIXEL, half = one >> 1;
			const int64_t px = int64_t(x0) * one + half, py = int64_t(y0) * one + half;
			int64_t row[3];
			for ( int i = 0; i < 3; ++i ) row[i] = A[i] * px + B[i] * py + C[i] + bias[i];

			const float inverseArea = 1.0f / (float) t.area;
			// vertex k's weight is the edge opposite it: edge 1 (k = 0), edge 2 (k = 1), edge 0 (k = 2), over the area
			const uint8_t* order = t.order;
			Fragment f;
			for ( int32_t y = y0; y < y1; ++y ) {
				int64_t e[3] = { row[0], row[1], row[2] };
				for ( int32_t x = x0; x < x1; ++x ) {
					if ( ( e[0] | e[1] | e[2] ) >= 0 ) {
						// the bias is a fraction of a sub-pixel's area: left in, it changes no weight measurably
						float w[3];
						w[0] = (float) ( e[1] - bias[1] ) * inverseArea;
						w[1] = (float) ( e[2] - bias[2] ) * inverseArea;
						w[2] = 1.0f - w[0] - w[1];
						float l[3]; // back in the given order
						l[order[0]] = w[0]; l[order[1]] = w[1]; l[order[2]] = w[2];
						f.x = x; f.y = y;
						f.z = l[0] * t.z[0] + l[1] * t.z[1] + l[2] * t.z[2];
						const float p0 = l[0] * t.invW[0], p1 = l[1] * t.invW[1], p2 = l[2] * t.invW[2];
						const float s = p0 + p1 + p2;
						const float inverse = s != 0.0f ? 1.0f / s : 0.0f;
						f.b0 = p0 * inverse; f.b1 = p1 * inverse; f.b2 = p2 * inverse;
						fragment( (const Fragment&) f );
					}
					e[0] += A[0] * one; e[1] += A[1] * one; e[2] += A[2] * one;
				}
				row[0] += B[0] * one; row[1] += B[1] * one; row[2] += B[2] * one;
			}
		}

		// a width x height grid of T, row by row
		template<typename T>
		struct Buffer {
			uint32_t width = 0, height = 0;
			limen::stl::vector<T> data;

			void resize( uint32_t w, uint32_t h, const T& value = T() ) { width = w; height = h; data.assign( (size_t) w * h, value ); }
			void fill( const T& value ) { std::fill( data.begin(), data.end(), value ); }
			T& at( int32_t x, int32_t y ) { return data[(size_t) y * width + x]; }
			const T& at( int32_t x, int32_t y ) const { return data[(size_t) y * width + x]; }
			Rect rect() const { return Rect{ 0, 0, (int32_t) width, (int32_t) height }; }
		};
	}
}
