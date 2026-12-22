#include <limen/utils/mesh/skinning.h>
#include <limen/utils/math/matrix.h>
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace {
	// a vertex's attribute as what it stands for (limen::mesh::read): floats, or integers (joints)
	template<typename T, size_t N> void readAttribute( const limen::Mesh::Attribute& attribute, size_t vertex, T* out ) {
		if constexpr ( std::is_integral_v<T> ) {
			uint32_t values[N] = {};
			limen::mesh::readIntegers( attribute, vertex, values, N );
			for ( size_t i = 0; i < N; ++i ) out[i] = (T) values[i];
		} else {
			float values[N] = {};
			limen::mesh::read( attribute, vertex, values, N );
			for ( size_t i = 0; i < N; ++i ) out[i] = (T) values[i];
		}
	}
}

bool limen::mesh::Skin::prepare( const limen::Mesh::Attribute& position, const limen::Mesh::Attribute& jointsOf, const limen::Mesh::Attribute& weights, const pod::DrawCommand* commands, size_t drawCount, size_t vertexCount, const limen::Mesh::Attribute* normal ) {
	// (the attributes as they are stored, quantized or interleaved, read and turned once, not each frame)
	const bool wantsNormals = normal && normal->pointer;
	if ( source == position.pointer && count == vertexCount && draws.size() == drawCount && ( !wantsNormals || normals.size() == vertexCount ) ) return false;
	source = position.pointer; count = vertexCount;
	positions.resize( vertexCount );
	for ( size_t v = 0; v < vertexCount; ++v ) { float p[3]; readAttribute<float, 3>( position, v, p ); positions[v] = { p[0], p[1], p[2] }; }
	normals.clear();
	if ( wantsNormals ) {
		normals.resize( vertexCount );
		for ( size_t v = 0; v < vertexCount; ++v ) { float n[3]; readAttribute<float, 3>( *normal, v, n ); normals[v] = { n[0], n[1], n[2] }; }
	}
	draws.assign( drawCount, {} );
	const pod::Vector3f none[2] = { { FLT_MAX, FLT_MAX, FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX } }; // (a box whose least is past its most)
	const auto grow = []( pod::Vector3f* box, const pod::Vector3f& p ) {
		box[0] = { std::min( box[0].x, p.x ), std::min( box[0].y, p.y ), std::min( box[0].z, p.z ) };
		box[1] = { std::max( box[1].x, p.x ), std::max( box[1].y, p.y ), std::max( box[1].z, p.z ) };
	};
	for ( size_t d = 0; d < drawCount; ++d ) {
		auto& draw = draws[d];
		draw.first = std::min<size_t>( commands[d].vertexID, vertexCount );
		const size_t end = std::min<size_t>( (size_t) commands[d].vertexID + commands[d].vertices, vertexCount );
		limen::stl::vector<pod::Vector3f> byJoint; // (each joint's vertices' box)
		pod::Vector3f unweighted[2] = { none[0], none[1] };
		draw.boxed = true;
		draw.counts.reserve( end - draw.first );
		for ( size_t v = draw.first; v < end; ++v ) {
			float w[4]; uint32_t j[4];
			readAttribute<uint32_t, 4>( jointsOf, v, j );
			readAttribute<float, 4>( weights, v, w );
			// its joints in order (summed in that order)
			Draw::Influence in[4];
			uint8_t c = 0;
			float sum = 0.0f;
			for ( int k = 0; k < 4; ++k ) {
				if ( w[k] == 0.0f ) continue;
				uint8_t at = c++;
				for ( ; at > 0 && in[at - 1].joint > j[k]; --at ) in[at] = in[at - 1];
				in[at] = { w[k], j[k] };
				if ( byJoint.size() <= 2 * j[k] ) for ( size_t b = byJoint.size() / 2; b <= j[k]; ++b ) byJoint.insert( byJoint.end(), none, none + 2 );
				grow( &byJoint[2 * j[k]], positions[v] );
				sum += w[k];
				if ( w[k] < 0.0f ) draw.boxed = false;
			}
			if ( !c ) grow( unweighted, positions[v] );
			else if ( std::fabs( sum - 1.0f ) > 1.0e-3f ) draw.boxed = false;
			draw.counts.emplace_back( c );
			draw.influences.insert( draw.influences.end(), in, in + c );
		}
		draw.top = (uint32_t) ( byJoint.size() / 2 );
		for ( uint32_t joint = 0; joint < draw.top; ++joint ) {
			if ( !( byJoint[2 * joint].x <= byJoint[2 * joint + 1].x ) ) continue; // (no vertex)
			draw.joints.emplace_back( joint );
			draw.boxes.insert( draw.boxes.end(), &byJoint[2 * joint], &byJoint[2 * joint] + 2 );
		}
		draw.boxes.insert( draw.boxes.end(), unweighted, unweighted + 2 );
	}
	return true;
}

bool limen::mesh::Skin::bounds( size_t d, const pod::Matrix4f* joints, size_t jointCount, size_t base, pod::Vector3f& min, pod::Vector3f& max ) const {
	if ( d >= draws.size() || !draws[d].boxed ) return false;
	const auto& draw = draws[d];
	// (the unweighted's, as they are: none, a box whose least is past its most)
	min = draw.boxes[draw.boxes.size() - 2];
	max = draw.boxes.back();
	for ( size_t k = 0; k < draw.joints.size(); ++k ) {
		if ( base + draw.joints[k] >= jointCount ) return false;
		const auto& m = joints[base + draw.joints[k]];
		const pod::Vector3f& lo = draw.boxes[2 * k];
		const pod::Vector3f& hi = draw.boxes[2 * k + 1];
		// its middle moved, and how far its corners reach from it (each axis's extent by the turn's magnitudes)
		const pod::Vector3f c = ( lo + hi ) * 0.5f, e = ( hi - lo ) * 0.5f;
		for ( int r = 0; r < 3; ++r ) {
			const float at = m(r,0) * c.x + m(r,1) * c.y + m(r,2) * c.z + m(r,3);
			const float reach = std::fabs( m(r,0) ) * e.x + std::fabs( m(r,1) ) * e.y + std::fabs( m(r,2) ) * e.z;
			( &min.x )[r] = std::min( ( &min.x )[r], at - reach );
			( &max.x )[r] = std::max( ( &max.x )[r], at + reach );
		}
	}
	if ( !( min.x <= max.x ) ) return false;
	// (weights summing to one within a thousandth: a vertex as far again as a thousandth of where it is)
	for ( int r = 0; r < 3; ++r ) {
		const float room = 1.0e-3f * std::max( std::fabs( ( &min.x )[r] ), std::fabs( ( &max.x )[r] ) ) + 1.0e-4f;
		( &min.x )[r] -= room; ( &max.x )[r] += room;
	}
	return true;
}

namespace {
	using Influence = limen::mesh::Skin::Draw::Influence;
	struct alignas(8) Held { pod::Matrix4f m; }; // (a joint copied for the SH4's paired moves)

	// a joint's matrix over a place (w 1) and its normal (w 0), weighted into their sums
#if LIMEN_ENV_DREAMCAST
	// (one block: XMTRX by paired moves, the place in FV8 and the normal in FV4 through ftrv, fmac's FR0 the weight: nothing moved out of FR0 and back as
	// with sh4.h's FV0, no call as sh4zam's load is at -Os)
	template<bool TURNING> FORCE_INLINE void weigh( const pod::Matrix4f& m, const pod::Vector3f& p, const pod::Vector3f& q, float w, float& ox, float& oy, float& oz, float& tx, float& ty, float& tz ) {
		register float weight asm("fr0") = w;
		const float* mm = &m[0], * pp = &p.x, * qq = &q.x;
		if constexpr ( TURNING ) {
			asm volatile(
				"fschg\n\t"
				"fmov.d @%[m]+, xd0\n\t" "fmov.d @%[m]+, xd2\n\t" "fmov.d @%[m]+, xd4\n\t" "fmov.d @%[m]+, xd6\n\t"
				"fmov.d @%[m]+, xd8\n\t" "fmov.d @%[m]+, xd10\n\t" "fmov.d @%[m]+, xd12\n\t" "fmov.d @%[m], xd14\n\t"
				"fschg\n\t"
				"fmov.s @%[p]+, fr8\n\t" "fmov.s @%[p]+, fr9\n\t" "fmov.s @%[p], fr10\n\t" "fldi1 fr11\n\t"
				"ftrv xmtrx, fv8\n\t"
				"fmov.s @%[q]+, fr4\n\t" "fmov.s @%[q]+, fr5\n\t" "fmov.s @%[q], fr6\n\t" "fldi0 fr7\n\t"
				"ftrv xmtrx, fv4\n\t"
				"fmac fr0, fr8, %[ox]\n\t" "fmac fr0, fr9, %[oy]\n\t" "fmac fr0, fr10, %[oz]\n\t"
				"fmac fr0, fr4, %[tx]\n\t" "fmac fr0, fr5, %[ty]\n\t" "fmac fr0, fr6, %[tz]\n\t"
				: [m] "+r" (mm), [p] "+r" (pp), [q] "+r" (qq), [ox] "+f" (ox), [oy] "+f" (oy), [oz] "+f" (oz), [tx] "+f" (tx), [ty] "+f" (ty), [tz] "+f" (tz)
				: "f" (weight), "m" (m), "m" (p), "m" (q)
				: "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11" );
		} else {
			asm volatile(
				"fschg\n\t"
				"fmov.d @%[m]+, xd0\n\t" "fmov.d @%[m]+, xd2\n\t" "fmov.d @%[m]+, xd4\n\t" "fmov.d @%[m]+, xd6\n\t"
				"fmov.d @%[m]+, xd8\n\t" "fmov.d @%[m]+, xd10\n\t" "fmov.d @%[m]+, xd12\n\t" "fmov.d @%[m], xd14\n\t"
				"fschg\n\t"
				"fmov.s @%[p]+, fr8\n\t" "fmov.s @%[p]+, fr9\n\t" "fmov.s @%[p], fr10\n\t" "fldi1 fr11\n\t"
				"ftrv xmtrx, fv8\n\t"
				"fmac fr0, fr8, %[ox]\n\t" "fmac fr0, fr9, %[oy]\n\t" "fmac fr0, fr10, %[oz]\n\t"
				: [m] "+r" (mm), [p] "+r" (pp), [ox] "+f" (ox), [oy] "+f" (oy), [oz] "+f" (oz)
				: "f" (weight), "m" (m), "m" (p)
				: "fr8", "fr9", "fr10", "fr11" );
		}
	}
#else
	template<bool TURNING> FORCE_INLINE void weigh( const pod::Matrix4f& m, const pod::Vector3f& p, const pod::Vector3f& q, float w, float& ox, float& oy, float& oz, float& tx, float& ty, float& tz ) {
	#if LIMEN_USE_SIMD
		const limen::simd::matrix_value<float> s = m;
		const pod::Vector4t<float> r = limen::simd::matMult( s, limen::simd::vector<float>( p.x, p.y, p.z, 1.0f ) );
		ox += r.x * w; oy += r.y * w; oz += r.z * w;
		if constexpr ( TURNING ) { const pod::Vector4t<float> n = limen::simd::matMult( s, limen::simd::vector<float>( q.x, q.y, q.z, 0.0f ) ); tx += n.x * w; ty += n.y * w; tz += n.z * w; }
	#else
		ox += ( p.x * m(0,0) + p.y * m(0,1) + p.z * m(0,2) + m(0,3) ) * w;
		oy += ( p.x * m(1,0) + p.y * m(1,1) + p.z * m(1,2) + m(1,3) ) * w;
		oz += ( p.x * m(2,0) + p.y * m(2,1) + p.z * m(2,2) + m(2,3) ) * w;
		if constexpr ( TURNING ) {
			tx += ( q.x * m(0,0) + q.y * m(0,1) + q.z * m(0,2) ) * w;
			ty += ( q.x * m(1,0) + q.y * m(1,1) + q.z * m(1,2) ) * w;
			tz += ( q.x * m(2,0) + q.y * m(2,1) + q.z * m(2,2) ) * w;
		}
	#endif
	}
#endif
	// a vertex at a time, in order: its place (and normal) read once, its joints weighed into sums in their order, written once (the mesh walked once,
	// not once a joint: the Dreamcast's operand cache is 16 KB)
	template<bool TURNING> void skin( const Influence* influence, const uint8_t* counts, size_t n, const pod::Matrix4f* matrices, const pod::Vector3f* positions, const pod::Vector3f* normals, pod::Vector3f* out, pod::Vector3f* normalsOut ) {
		for ( size_t v = 0; v < n; ++v ) {
			uint32_t k = counts[v];
			if ( !k ) { out[v] = positions[v]; if constexpr ( TURNING ) normalsOut[v] = normals[v]; continue; }
			float ox = 0, oy = 0, oz = 0, tx = 0, ty = 0, tz = 0;
			do { weigh<TURNING>( matrices[influence->joint], positions[v], TURNING ? normals[v] : positions[v], influence->weight, ox, oy, oz, tx, ty, tz ); ++influence; } while ( --k );
			out[v] = { ox, oy, oz };
			if constexpr ( TURNING ) normalsOut[v] = { tx, ty, tz };
		}
	}
}

void limen::mesh::Skin::apply( size_t d, const pod::Matrix4f* joints, size_t jointCount, size_t base, pod::Vector3f* out, size_t outCount, pod::Vector3f* normalsOut ) const {
	if ( d >= draws.size() || positions.size() > outCount ) return;
	const auto& draw = draws[d];
	// the instance's joints where they are, else copied: zero past those given (they move nothing), 8-byte aligned for the SH4's paired moves
	const size_t given = base < jointCount ? jointCount - base : 0;
	const pod::Matrix4f* matrices = given ? joints + base : NULL;
#if LIMEN_ENV_DREAMCAST
	const bool misaligned = ( (uintptr_t) matrices & 7 ) != 0;
#else
	const bool misaligned = false;
#endif
	limen::stl::vector<Held> held;
	if ( draw.top && ( draw.top > given || misaligned ) ) {
		held.resize( draw.top );
		for ( size_t j = 0; j < std::min<size_t>( given, draw.top ); ++j ) held[j].m = matrices[j];
		matrices = &held[0].m;
	}
	const size_t f = draw.first;
	if ( normalsOut && normals.size() == positions.size() ) ::skin<true>( draw.influences.data(), draw.counts.data(), draw.counts.size(), matrices, positions.data() + f, normals.data() + f, out + f, normalsOut + f );
	else ::skin<false>( draw.influences.data(), draw.counts.data(), draw.counts.size(), matrices, positions.data() + f, NULL, out + f, NULL );
}
