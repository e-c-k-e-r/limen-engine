#include <limen/utils/math/random.h>
#include <mutex>

namespace {
	std::mutex mutex; // (draws are rare: one lock for every stream)
	// splitmix64: a seed's every value a full state
	uint64_t mix( uint64_t x ) {
		x += 0x9E3779B97F4A7C15ull;
		x = ( x ^ ( x >> 30 ) ) * 0xBF58476D1CE4E5B9ull;
		x = ( x ^ ( x >> 27 ) ) * 0x94D049BB133111EBull;
		return x ^ ( x >> 31 );
	}
}

limen::random::Stream limen::random::world{ 0x574F524C44ull };
limen::random::Stream limen::random::sound{ 0x534F554E44ull };

// xorshift64*
uint32_t limen::random::Stream::next() {
	std::lock_guard<std::mutex> lock( ::mutex );
	if ( state == 0 ) state = 0x9E3779B97F4A7C15ull;
	state ^= state >> 12; state ^= state << 25; state ^= state >> 27;
	return (uint32_t) ( ( state * 0x2545F4914F6CDD1Dull ) >> 32 );
}
float limen::random::Stream::unit() { return (float) ( next() >> 8 ) * ( 1.0f / 16777216.0f ); }
float limen::random::Stream::between( float lo, float hi ) { return hi <= lo ? lo : lo + ( hi - lo ) * unit(); }
size_t limen::random::Stream::below( size_t count ) { return count <= 1 ? 0 : (size_t) ( (uint64_t) next() * count >> 32 ); }
void limen::random::Stream::seed( uint64_t value ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	state = ::mix( value );
	if ( state == 0 ) state = 1;
}

void limen::random::seed( uint64_t value ) {
	world.seed( value );
	sound.seed( value ^ 0x534F554E44ull );
}
