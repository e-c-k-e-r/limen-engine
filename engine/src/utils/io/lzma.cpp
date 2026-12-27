#include <limen/utils/io/lzma.h>
#include <cstring>

namespace {
	// a model of a bit: the chance it is 0, of 2048, moved a 32nd toward what is decoded
	using Prob = uint16_t;
	constexpr uint32_t TOP = 1u << 24;
	constexpr Prob HALF = 1024;

	struct Range {
		const uint8_t* in; size_t size, at = 0;
		uint32_t range = 0xFFFFFFFFu, code = 0;
		bool bad = false;
		uint8_t next() { if ( at >= size ) { bad = true; return 0; } return in[at++]; }
		bool start() { if ( next() != 0 ) return false; for ( int i = 0; i < 4; ++i ) code = ( code << 8 ) | next(); return !bad && code != range; }
		void normalize() { if ( range < TOP ) { range <<= 8; code = ( code << 8 ) | next(); } }
		uint32_t bit( Prob& p ) {
			const uint32_t bound = ( range >> 11 ) * p;
			uint32_t symbol;
			if ( code < bound ) { range = bound; p = (Prob) ( p + ( ( 2048 - p ) >> 5 ) ); symbol = 0; }
			else { range -= bound; code -= bound; p = (Prob) ( p - ( p >> 5 ) ); symbol = 1; }
			normalize();
			return symbol;
		}
		uint32_t direct( int bits ) {
			uint32_t result = 0;
			for ( ; bits > 0; --bits ) {
				range >>= 1; code -= range;
				const uint32_t t = 0u - ( code >> 31 );
				code += range & t;
				result = ( result << 1 ) + ( t + 1 );
				normalize();
			}
			return result;
		}
		// a tree of `bits` levels, from its top; and read from its bottom
		uint32_t tree( Prob* probs, int bits ) { uint32_t m = 1; for ( int i = 0; i < bits; ++i ) m = ( m << 1 ) + bit( probs[m] ); return m - ( 1u << bits ); }
		uint32_t reverse( Prob* probs, int bits ) { uint32_t m = 1, symbol = 0; for ( int i = 0; i < bits; ++i ) { const uint32_t b = bit( probs[m] ); m = ( m << 1 ) + b; symbol |= b << i; } return symbol; }
	};

	// a match's length less 2: 0-7 low (by position state), 8-15 mid, 16-271 high
	struct Length {
		Prob choice = HALF, choice2 = HALF, low[16][8], mid[16][8], high[256];
		Length() { for ( auto& row : low ) for ( auto& p : row ) p = HALF; for ( auto& row : mid ) for ( auto& p : row ) p = HALF; for ( auto& p : high ) p = HALF; }
		uint32_t decode( Range& rc, uint32_t posState ) {
			if ( !rc.bit( choice ) ) return rc.tree( low[posState], 3 );
			if ( !rc.bit( choice2 ) ) return 8 + rc.tree( mid[posState], 3 );
			return 16 + rc.tree( high, 8 );
		}
	};
}

bool limen::lzma::decode( const uint8_t properties[5], const uint8_t* in, size_t inSize, uint8_t* out, size_t outSize ) {
	uint32_t d = properties[0];
	if ( d >= 9 * 5 * 5 ) return false;
	const uint32_t lc = d % 9; d /= 9;
	const uint32_t lp = d % 5, pb = d / 5;
	if ( outSize == 0 ) return true;

	limen::stl::vector<Prob> literals( (size_t) 0x300 << ( lc + lp ), HALF );
	Prob isMatch[12 << 4], isRep[12], isRepG0[12], isRepG1[12], isRepG2[12], isRep0Long[12 << 4];
	Prob posSlot[4][64], posDecoders[1 + 114], align[16];
	for ( auto* each : { isMatch, isRep0Long } ) for ( size_t i = 0; i < ( 12u << 4 ); ++i ) each[i] = HALF;
	for ( auto* each : { isRep, isRepG0, isRepG1, isRepG2 } ) for ( size_t i = 0; i < 12; ++i ) each[i] = HALF;
	for ( auto& row : posSlot ) for ( auto& p : row ) p = HALF;
	for ( auto& p : posDecoders ) p = HALF;
	for ( auto& p : align ) p = HALF;
	Length lengths, repLengths;

	Range rc{ in, inSize };
	if ( !rc.start() ) return false;
	uint32_t state = 0, rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
	size_t pos = 0;
	const uint32_t posMask = ( 1u << pb ) - 1, litMask = ( 1u << lp ) - 1;
	while ( pos < outSize ) {
		if ( rc.bad ) return false;
		const uint32_t posState = (uint32_t) pos & posMask;
		if ( !rc.bit( isMatch[( state << 4 ) + posState] ) ) {
			// a literal: by the byte before it, and after a match by the byte the match would have given
			const uint8_t previous = pos > 0 ? out[pos - 1] : 0;
			Prob* probs = &literals[(size_t) 0x300 * ( ( ( (uint32_t) pos & litMask ) << lc ) + ( previous >> ( 8 - lc ) ) )];
			uint32_t symbol = 1;
			if ( state >= 7 ) {
				if ( pos < (size_t) rep0 + 1 ) return false;
				uint32_t matchByte = out[pos - rep0 - 1];
				do {
					const uint32_t matchBit = ( matchByte >> 7 ) & 1;
					matchByte <<= 1;
					const uint32_t b = rc.bit( probs[( ( 1 + matchBit ) << 8 ) + symbol] );
					symbol = ( symbol << 1 ) | b;
					if ( matchBit != b ) break;
				} while ( symbol < 0x100 );
			}
			while ( symbol < 0x100 ) symbol = ( symbol << 1 ) | rc.bit( probs[symbol] );
			out[pos++] = (uint8_t) symbol;
			state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
			continue;
		}
		uint32_t length;
		if ( rc.bit( isRep[state] ) ) {
			// a match at a distance used before: the last (a byte alone, or as long as it says), or the second, third or fourth last
			if ( pos == 0 ) return false;
			if ( !rc.bit( isRepG0[state] ) ) {
				if ( !rc.bit( isRep0Long[( state << 4 ) + posState] ) ) {
					state = state < 7 ? 9 : 11;
					if ( pos < (size_t) rep0 + 1 ) return false;
					out[pos] = out[pos - rep0 - 1]; ++pos;
					continue;
				}
			} else {
				uint32_t distance;
				if ( !rc.bit( isRepG1[state] ) ) distance = rep1;
				else {
					if ( !rc.bit( isRepG2[state] ) ) distance = rep2;
					else { distance = rep3; rep3 = rep2; }
					rep2 = rep1;
				}
				rep1 = rep0; rep0 = distance;
			}
			length = repLengths.decode( rc, posState );
			state = state < 7 ? 8 : 11;
		} else {
			// a match at a new distance (its slot, then its bits: modelled below 128, direct then aligned above)
			rep3 = rep2; rep2 = rep1; rep1 = rep0;
			length = lengths.decode( rc, posState );
			state = state < 7 ? 7 : 10;
			const uint32_t slot = rc.tree( posSlot[length < 3 ? length : 3], 6 );
			if ( slot < 4 ) rep0 = slot;
			else {
				const int bits = (int) ( slot >> 1 ) - 1;
				uint32_t distance = ( 2 | ( slot & 1 ) ) << bits;
				if ( slot < 14 ) distance += rc.reverse( posDecoders + distance - slot, bits );
				else {
					distance += rc.direct( bits - 4 ) << 4;
					distance += rc.reverse( align, 4 );
				}
				rep0 = distance;
			}
			if ( rep0 == 0xFFFFFFFFu ) return pos == outSize; // (its end marker)
		}
		length += 2;
		if ( pos < (size_t) rep0 + 1 ) return false;
		for ( ; length > 0 && pos < outSize; --length, ++pos ) out[pos] = out[pos - rep0 - 1];
	}
	return !rc.bad;
}

bool limen::lzma::decodeValve( const uint8_t* in, size_t inSize, limen::stl::vector<uint8_t>& out ) {
	if ( inSize < 17 || std::memcmp( in, "LZMA", 4 ) != 0 ) return false;
	uint32_t actual = 0, packed = 0;
	std::memcpy( &actual, in + 4, 4 );
	std::memcpy( &packed, in + 8, 4 );
	if ( (size_t) packed + 17 > inSize ) return false;
	out.resize( actual );
	return decode( in + 12, in + 17, packed, out.data(), out.size() );
}
