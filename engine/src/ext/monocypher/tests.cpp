// Ed25519 and SHA-512 as everyone makes them (`test Monocypher`)
#include <limen/ext/monocypher/monocypher.h>
#include <limen/utils/tests/tests.h>

// RFC 8032 7.1, test 1: a seed's public key and its signature of nothing; a byte changed is not signed
TEST(Monocypher_Ed25519IsRfc8032s, {
	ext::monocypher::seed_t seed;
	EXPECT_TRUE( ext::monocypher::unhex( "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", seed ) );
	const auto key = ext::monocypher::publicKeyOf( seed );
	EXPECT_EQ( ext::monocypher::hex( key ), limen::stl::string( "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a" ) );
	const auto signature = ext::monocypher::sign( seed, nullptr, 0 );
	EXPECT_EQ( ext::monocypher::hex( signature ), limen::stl::string( "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b" ) );
	EXPECT_TRUE( ext::monocypher::check( signature, key, nullptr, 0 ) );
	const uint8_t byte = 0;
	EXPECT_FALSE( ext::monocypher::check( signature, key, &byte, 1 ) );
	EXPECT_FALSE( ext::monocypher::unhex( "9d61", seed ) );
})

// SHA-512 of "abc" (FIPS 180-2)
TEST(Monocypher_Sha512IsFipsS, {
	const char* abc = "abc";
	EXPECT_EQ( ext::monocypher::hex( ext::monocypher::sha512( (const uint8_t*) abc, 3 ) ), limen::stl::string(
		"ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f" ) );
})
