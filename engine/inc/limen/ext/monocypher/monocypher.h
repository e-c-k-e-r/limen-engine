#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

#include <array>
#include <cstddef>
#include <cstdint>

// Monocypher (dep/src/monocypher, CC0 or BSD-2): Ed25519 signatures (RFC 8032, as other tools make them) and SHA-512
namespace ext {
	namespace monocypher {
		typedef std::array<uint8_t, 32> seed_t; // what a key pair is made from: the secret to keep
		typedef std::array<uint8_t, 32> key_t; // a public key
		typedef std::array<uint8_t, 64> signature_t;
		typedef std::array<uint8_t, 64> hash_t;

		seed_t LIMEN_API seed(); // from the platform's random source
		key_t LIMEN_API publicKeyOf( const seed_t& );
		signature_t LIMEN_API sign( const seed_t&, const uint8_t* message, size_t size );
		bool LIMEN_API check( const signature_t&, const key_t&, const uint8_t* message, size_t size );
		hash_t LIMEN_API sha512( const uint8_t* data, size_t size );

		// lowercase hex, and back: false unless it is exactly that many bytes of it
		limen::stl::string LIMEN_API hex( const uint8_t* data, size_t size );
		bool LIMEN_API unhex( const limen::stl::string& text, uint8_t* out, size_t size );
		template<size_t N> limen::stl::string hex( const std::array<uint8_t, N>& bytes ) { return hex( bytes.data(), N ); }
		template<size_t N> bool unhex( const limen::stl::string& text, std::array<uint8_t, N>& out ) { return unhex( text, out.data(), N ); }
	}
}
