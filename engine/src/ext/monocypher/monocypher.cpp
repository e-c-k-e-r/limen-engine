#include <limen/ext/monocypher/monocypher.h>

#include <monocypher.h>
#include <monocypher-ed25519.h>

#include <random>

ext::monocypher::seed_t ext::monocypher::seed() {
	// (std::random_device: getrandom on Linux, rand_s on MinGW: the platform's cryptographic source)
	std::random_device random;
	seed_t seed;
	for ( size_t i = 0; i < seed.size(); i += 4 ) {
		const uint32_t word = random();
		for ( size_t j = 0; j < 4; ++j ) seed[i + j] = (uint8_t) ( word >> ( 8 * j ) );
	}
	return seed;
}
ext::monocypher::key_t ext::monocypher::publicKeyOf( const seed_t& seed ) {
	seed_t copy = seed; // (made from, then wiped)
	uint8_t secret[64];
	key_t key;
	crypto_ed25519_key_pair( secret, key.data(), copy.data() );
	crypto_wipe( secret, sizeof secret );
	return key;
}
ext::monocypher::signature_t ext::monocypher::sign( const seed_t& seed, const uint8_t* message, size_t size ) {
	seed_t copy = seed;
	uint8_t secret[64];
	key_t key;
	crypto_ed25519_key_pair( secret, key.data(), copy.data() );
	signature_t signature;
	crypto_ed25519_sign( signature.data(), secret, message, size );
	crypto_wipe( secret, sizeof secret );
	return signature;
}
bool ext::monocypher::check( const signature_t& signature, const key_t& key, const uint8_t* message, size_t size ) {
	return crypto_ed25519_check( signature.data(), key.data(), message, size ) == 0;
}
ext::monocypher::hash_t ext::monocypher::sha512( const uint8_t* data, size_t size ) {
	hash_t hash;
	crypto_sha512( hash.data(), data, size );
	return hash;
}

limen::stl::string ext::monocypher::hex( const uint8_t* data, size_t size ) {
	static constexpr char DIGITS[] = "0123456789abcdef";
	limen::stl::string out( size * 2, '0' );
	for ( size_t i = 0; i < size; ++i ) { out[i * 2] = DIGITS[data[i] >> 4]; out[i * 2 + 1] = DIGITS[data[i] & 15]; }
	return out;
}
bool ext::monocypher::unhex( const limen::stl::string& text, uint8_t* out, size_t size ) {
	if ( text.size() != size * 2 ) return false;
	const auto digit = []( char c ) -> int {
		if ( c >= '0' && c <= '9' ) return c - '0';
		if ( c >= 'a' && c <= 'f' ) return c - 'a' + 10;
		if ( c >= 'A' && c <= 'F' ) return c - 'A' + 10;
		return -1;
	};
	for ( size_t i = 0; i < size; ++i ) {
		const int high = digit( text[i * 2] ), low = digit( text[i * 2 + 1] );
		if ( high < 0 || low < 0 ) return false;
		out[i] = (uint8_t) ( high << 4 | low );
	}
	return true;
}
