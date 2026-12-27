// particles (limen::particles): what an emitter sends out starts the same by its index however it is moved, its closed form and its simulation agree
// where nothing pulls, attractors pull, the oldest go past the cap, `test Particles`
#include <limen/utils/particles/particles.h>
#include <limen/utils/tests/tests.h>

namespace {
	pod::Matrix4f placedAt( const pod::Vector3f& p ) { auto m = limen::matrix::identity(); m(0,3) = p.x; m(1,3) = p.y; m(2,3) = p.z; return m; }
}

TEST(Particles_AParticleStartsByItsIndex, {
	pod::ParticleSettings s;
	s.shape = pod::ParticleSettings::SPHERE; s.extents = { 2, 0, 0 }; s.spread = 30; s.speed = { 1, 3 }; s.lifetime = { 1, 2 }; s.seed = 7;
	const auto m = ::placedAt( { 10, 0, 0 } );
	const auto a = limen::particles::start( s, 42, m, {} ), b = limen::particles::start( s, 42, m, {} ), c = limen::particles::start( s, 43, m, {} );
	EXPECT_EQ( a.position == b.position && a.velocity == b.velocity && a.life == b.life, true );
	EXPECT_TRUE( !( a.position == c.position ) );
	// in its sphere round where it is, within its cone, as fast and as long as it may
	EXPECT_TRUE( limen::vector::norm( a.position - pod::Vector3f{ 10, 0, 0 } ) <= 2.0f + 1.0e-4f );
	const float speed = limen::vector::norm( a.velocity );
	EXPECT_TRUE( speed >= 1.0f - 1.0e-4f && speed <= 3.0f + 1.0e-4f );
	EXPECT_TRUE( limen::vector::dot( a.velocity / speed, pod::Vector3f{ 0, 1, 0 } ) >= std::cos( 30.0f * 3.14159265f / 180.0f ) - 1.0e-4f );
	EXPECT_TRUE( a.life >= 1.0f && a.life <= 2.0f );
})

TEST(Particles_ClosedAndSimulatedAgreeWhereNothingPulls, {
	pod::ParticleSettings s;
	s.rate = 0; s.cap = 16; s.lifetime = { 5, 5 }; s.speed = { 4, 4 }; s.spread = 60; s.damping = 0.5f; s.seed = 3;
	limen::particles::Emitter closed, simulated;
	closed.settings = simulated.settings = s;
	const auto m = limen::matrix::identity();
	const float dt = 1.0f / 240.0f;
	closed.step( dt, 8, m, {}, nullptr, 0, false );
	simulated.step( dt, 8, m, {}, nullptr, 0, true );
	for ( int i = 0; i < 239; ++i ) { closed.step( dt, 0, m, {}, nullptr, 0, false ); simulated.step( dt, 0, m, {}, nullptr, 0, true ); }
	EXPECT_EQ( closed.alive(), (size_t) 8 );
	EXPECT_EQ( simulated.alive(), (size_t) 8 );
	limen::stl::vector<pod::Vector3f> a( 8 ), b( 8 );
	closed.each( m, [&]( const limen::particles::Emitter::Shown& p ) { a[p.index] = p.position; } );
	simulated.each( m, [&]( const limen::particles::Emitter::Shown& p ) { b[p.index] = p.position; } );
	// (a second of semi-implicit steps at 240 Hz against the worked-out path: a few centimetres)
	for ( int i = 0; i < 8; ++i ) EXPECT_NEAR( limen::vector::norm( a[i] - b[i] ), 0.0f, 0.05f );
})

TEST(Particles_AnAttractorPullsThemIn, {
	pod::ParticleSettings s;
	s.rate = 0; s.cap = 32; s.lifetime = { 10, 10 }; s.speed = { 0, 0 }; s.gravity = {}; s.shape = pod::ParticleSettings::BOX; s.extents = { 1, 1, 1 };
	pod::ParticleAttractor a;
	a.model = ::placedAt( { 3, 0, 0 } ); a.extents = { 10, 10, 10 }; a.strength = 20; a.attenuation = 0;
	EXPECT_TRUE( limen::particles::reached( &a, 1, s.mask ) );
	EXPECT_TRUE( !limen::particles::reached( &a, 1, 2 ) );
	limen::particles::Emitter e;
	e.settings = s;
	const auto m = limen::matrix::identity();
	e.step( 0.01f, 32, m, {}, &a, 1, true );
	float before = 0; e.each( m, [&]( const limen::particles::Emitter::Shown& p ) { before += limen::vector::norm( p.position - pod::Vector3f{ 3, 0, 0 } ); } );
	for ( int i = 0; i < 20; ++i ) e.step( 0.01f, 0, m, {}, &a, 1, true );
	float after = 0; e.each( m, [&]( const limen::particles::Emitter::Shown& p ) { after += limen::vector::norm( p.position - pod::Vector3f{ 3, 0, 0 } ); } );
	EXPECT_TRUE( after < before * 0.9f );
	// past its edge it does not pull
	EXPECT_NEAR( limen::vector::norm( limen::particles::pull( &a, 1, 1, { 30, 0, 0 } ) ), 0.0f, 1.0e-6f );
})

TEST(Particles_PastTheCapTheOldestGo, {
	pod::ParticleSettings s;
	s.rate = 0; s.cap = 10; s.lifetime = { 100, 100 };
	for ( const bool simulate : { false, true } ) {
		limen::particles::Emitter e;
		e.settings = s;
		const auto m = limen::matrix::identity();
		for ( int i = 0; i < 5; ++i ) e.step( 0.1f, 4, m, {}, nullptr, 0, simulate );
		EXPECT_EQ( e.alive(), (size_t) 10 );
		uint64_t oldest = ~0ull;
		e.each( m, [&]( const limen::particles::Emitter::Shown& p ) { oldest = std::min( oldest, p.index ); } );
		EXPECT_EQ( oldest, (uint64_t) 10 );
	}
})
