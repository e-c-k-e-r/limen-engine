#pragma once

#include <limen/utils/mesh/mesh.h>
#include <cmath>
#if LIMEN_USE_SH4ZAM
#include <shz_scalar.h>
#endif

namespace pod { struct Light; }

// lighting on the CPU, for a renderer with no shader for it (the PVR): a vertex's light, the sum of the lights that reach it as the engine's Lambert path has
// them (lambert.slangh: the light's falloff, its window to nothing at its radius, a spot's cone, a sun along its direction with none), worked out in the
// draw's object's space so a vertex is read as it is stored
namespace limen {
	namespace mesh {
		// (what the per-vertex parts are built on: the SH4's fsrra and fipr through SH4ZAM, plain floats elsewhere)
		namespace lighting {
			FORCE_INLINE float inverseRoot( float x ) {
			#if LIMEN_USE_SH4ZAM
				return shz_inv_sqrtf_fsrra( x );
			#else
				return 1.0f / std::sqrt( x );
			#endif
			}
			// 1 / x of a positive x
			FORCE_INLINE float inverse( float x ) {
			#if LIMEN_USE_SH4ZAM
				return shz_invf_fsrra( x );
			#else
				return 1.0f / x;
			#endif
			}
			FORCE_INLINE float dot( const pod::Vector3f& a, const pod::Vector3f& b ) {
			#if LIMEN_USE_SH4ZAM
				return shz_dot6f( a.x, a.y, a.z, b.x, b.y, b.z );
			#else
				return a.x * b.x + a.y * b.y + a.z * b.z;
			#endif
			}
			// a light's display value by the root of the light (DISPLAYED_STEPS a unit of it: lights to 64, finer near black than the tone's 256ths)
			constexpr float DISPLAYED_STEPS = 128.0f;
			extern LIMEN_API uint8_t displayedTable[1024];
		}

		struct LIMEN_API Lighting {
			// a light as a draw's vertices read it: in its object's space, its colour times its power
			struct Light {
				pod::Vector3f position = {}, direction = {}; // (a sun's direction: the way to it; a spot's: the way it shines)
				pod::Vector3f color = {};
				float inverseRadius2 = 0.0f; // 1 / its window's radius squared, in the world's lengths (0: none)
				float cosOuter = -1.0f, cosInner = -1.0f, exponent = 1.0f; // (cosOuter -1: no cone)
				bool lobe = false; // (pod::Light::lobe: a Source spot's cosine from its axis)
				float attenuation[3] = {};
				bool directional = false, falloff = false; // (falloff: its own attenuation, else 1 / (1 + d^2))
				int32_t source = -1; // (its place in the scene's LIGHTS)
			};
			limen::stl::vector<Light> lights;
			int32_t shadowed = -1; // the one of `lights` a shadow map is of: at() takes how much of it reaches a vertex
			float scale = 1.0f, scale2 = 1.0f; // its object's lengths in the world's (its matrix's first column), and squared
			pod::Vector3f center = {}; // the draw's centre in its object's space, and its radius in the world's (choose's)
			float radius = 0.0f;
			pod::Vector3f cube[6] = {}; // the light from all around, +x -x +y -y +z -z of its object's axes (an ambient cube), lights folded in
			bool cubed = false;

			// the lights of a scene's LIGHTS that reach a draw whose bounds are a sphere in the world, at most `most` of them, those that give it the most;
			// `moving`: only the ones that move (a lightmap has the rest). A sun's later cascades are the same light, and an empty entry ends the array
			void choose( const pod::Light* all, size_t count, const pod::Matrix4f& model, const pod::Vector3f& center, float radius, bool moving, size_t most );
			// which of them choose() takes, strongest first (their places in `all`, `most` of them at most: no more than MOST): how many. Cheap, as the rest
			// of choose() is not (the lights into its object's space): a draw whose selection and place are as before can keep what it chose
			static constexpr size_t MOST = 8;
			static size_t select( const pod::Light* all, size_t count, const pod::Vector3f& center, float radius, bool moving, size_t most, size_t chosen[MOST] );
			// choose() of a selection
			void choose( const pod::Light* all, const size_t* chosen, size_t n, const pod::Matrix4f& model, const pod::Vector3f& center, float radius );
			// the one of them that gives such a draw the most (as choose weighs them), -1: none; `casting`: of the ones that cast shadows (a map, or pod::Light::CASTS)
			static int strongest( const pod::Light* all, size_t count, const pod::Vector3f& center, float radius, bool casting = false );
			// then the light all around it: a cube of the world's axes (probes') read along its object's axes, or one colour every way
			void ambient( const pod::Vector3f world[6], const pod::Matrix4f& model );
			void ambient( const pod::Vector3f& color );
			// then how its lights are read: each at every vertex (VERTEX); one far from the draw as a direction, with the light it gives the draw's centre
			// (DIRECTIONAL: a near one stays as it is); all of them so and folded into the cube (AMBIENT)
			enum class Mode : uint8_t { VERTEX, DIRECTIONAL, AMBIENT };
			void simplify( Mode mode );
			// then which of them a shadow map is of (its place in LIGHTS; -1, or folded into the cube: none)
			void shadow( int32_t source ) { shadowed = -1; for ( size_t k = 0; k < lights.size(); ++k ) if ( lights[k].source == source ) shadowed = (int32_t) k; }
			bool empty() const { return lights.empty() && !cubed; }
			// whether at() gives what another's gives at every vertex (what it reads the same)
			bool same( const Lighting& other ) const;
			// the light at a vertex: its position and normal (of any length) in its object's space; `visibility`: how much of the shadowed light reaches it
			FORCE_INLINE pod::Vector3f at( const pod::Vector3f& position, const pod::Vector3f& normal, float visibility = 1.0f ) const {
				using namespace limen::mesh::lighting;
				float r = 0.0f, g = 0.0f, b = 0.0f;
				const float n2 = dot( normal, normal );
				if ( !( n2 > 0.0f ) ) return { r, g, b };
				const float unit = inverseRoot( n2 );
				if ( cubed ) {
					// the cube by the normal: each axis's face (the one it points to) weighed by that component squared
					const float u2 = unit * unit, wx = normal.x * normal.x * u2, wy = normal.y * normal.y * u2, wz = normal.z * normal.z * u2;
					const pod::Vector3f& fx = cube[normal.x >= 0.0f ? 0 : 1];
					const pod::Vector3f& fy = cube[normal.y >= 0.0f ? 2 : 3];
					const pod::Vector3f& fz = cube[normal.z >= 0.0f ? 4 : 5];
					r = wx * fx.x + wy * fy.x + wz * fz.x; g = wx * fx.y + wy * fy.y + wz * fz.y; b = wx * fx.z + wy * fy.z + wz * fz.z;
				}
				for ( size_t index = 0; index < lights.size(); ++index ) {
					const auto& l = lights[index];
					float k = (int32_t) index == shadowed ? visibility : 1.0f;
					if ( !( k > 0.0f ) ) continue;
					float c;
					if ( l.directional ) {
						c = dot( normal, l.direction ) * unit;
						if ( !( c > 0.0f ) ) continue;
						k *= c;
					} else {
						const pod::Vector3f to = { l.position.x - position.x, l.position.y - position.y, l.position.z - position.z };
						const float o2 = dot( to, to );
						if ( !( o2 > 0.0f ) ) continue;
						const float inv = inverseRoot( o2 );
						c = dot( normal, to ) * inv * unit;
						if ( !( c > 0.0f ) ) continue;
						k *= c;
						const float d2 = o2 * scale2;
						if ( l.inverseRadius2 > 0.0f ) {
							const float x = d2 * l.inverseRadius2;
							if ( x >= 1.0f ) continue;
							const float w = 1.0f - x * x;
							k *= w * w;
						}
						if ( l.falloff ) {
							const float d = std::max( o2 * inv * scale, 0.01f );
							k *= inverse( l.attenuation[0] + l.attenuation[1] * d + l.attenuation[2] * d * d );
						} else k *= inverse( 1.0f + d2 );
						if ( l.cosOuter > -1.0f ) {
							const float cosAngle = -dot( to, l.direction ) * inv; // (the way from it to the vertex against the way it shines)
							if ( cosAngle <= l.cosOuter ) continue;
							if ( l.lobe ) k *= cosAngle;
							if ( cosAngle < l.cosInner ) k *= std::pow( ( cosAngle - l.cosOuter ) / ( l.cosInner - l.cosOuter ), l.exponent );
						}
					}
					r += l.color.x * k; g += l.color.y * k; b += l.color.z * k;
				}
				return { r, g, b };
			}
		};

		// a light as a display shows it, 0-255: tone-mapped (x / (1 + x)) and gamma-encoded (1 / 2.2), as a lightmap is turned into colour for a renderer that does
		// not decode it as it draws (limen::image::decodeRGBE)
		// (one table read by the light's root, light / sqrt(light): no reciprocal and no tone worked out a channel)
		FORCE_INLINE uint8_t displayed( float light ) {
			if ( !( light > 0.0f ) ) return 0;
			const int32_t i = (int32_t) ( light * limen::mesh::lighting::inverseRoot( light ) * limen::mesh::lighting::DISPLAYED_STEPS + 0.5f );
			return limen::mesh::lighting::displayedTable[i > 1023 ? 1023 : i];
		}
		// a light as displayed, packed as a colour's channels are (red 16, green 8, blue 0)
		FORCE_INLINE uint32_t displayedRGB( const pod::Vector3f& light ) { return (uint32_t) displayed( light.x ) << 16 | (uint32_t) displayed( light.y ) << 8 | displayed( light.z ); }
		// a packed ARGB colour lit by a light as displayedRGB packs it: each channel times its light, the alpha kept (c v / 255 rounded, by shifts: the SH4 divides
		// in software)
		FORCE_INLINE uint32_t lit( uint32_t argb, uint32_t rgb ) {
			auto times = []( uint32_t c, uint32_t v ) { const uint32_t t = c * v + 128; return ( t + ( t >> 8 ) ) >> 8; };
			return ( argb & 0xFF000000u ) | ( times( ( argb >> 16 ) & 255, ( rgb >> 16 ) & 255 ) << 16 ) | ( times( ( argb >> 8 ) & 255, ( rgb >> 8 ) & 255 ) << 8 ) | times( argb & 255, rgb & 255 );
		}
		FORCE_INLINE uint32_t displayed( const pod::Vector3f& light, uint32_t argb ) { return lit( argb, displayedRGB( light ) ); }
	}
}
