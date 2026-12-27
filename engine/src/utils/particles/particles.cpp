#include <limen/utils/particles/particles.h>
#include <algorithm>
#include <cmath>

namespace {
	constexpr float TURN = 6.2831853f;
	// a 32-bit hash (Chris Wellons' lowbias32), the shaders' too
	inline uint32_t hash( uint32_t x ) {
		x ^= x >> 16; x *= 0x7FEB352Du;
		x ^= x >> 15; x *= 0x846CA68Bu;
		x ^= x >> 16;
		return x;
	}
	pod::Vector3f along( const pod::Matrix4f& m, const pod::Vector3f& v ) { const auto w = limen::matrix::multiply( m, pod::Vector4f{ v.x, v.y, v.z, 0.0f } ); return { w.x, w.y, w.z }; }
	pod::Vector3f placed( const pod::Matrix4f& m, const pod::Vector3f& v ) { const auto w = limen::matrix::multiply( m, pod::Vector4f{ v.x, v.y, v.z, 1.0f } ); return { w.x, w.y, w.z }; }
	// any two ways across one (a unit one)
	void across( const pod::Vector3f& n, pod::Vector3f& a, pod::Vector3f& b ) {
		const pod::Vector3f helper = std::fabs( n.y ) < 0.9f ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 1, 0, 0 };
		a = limen::vector::normalize( limen::vector::cross( helper, n ) );
		b = limen::vector::cross( n, a );
	}
}

float limen::particles::random( uint32_t seed, uint64_t index, uint32_t k ) {
	const uint32_t h = ::hash( ::hash( ::hash( seed ^ 0x9E3779B9u ) ^ (uint32_t) index ) ^ ( (uint32_t) ( index >> 32 ) * 0x85EBCA6Bu ) ^ ( k * 0xC2B2AE35u ) );
	return ( h >> 8 ) * ( 1.0f / 16777216.0f );
}

pod::Particle limen::particles::start( const pod::ParticleSettings& s, uint64_t index, const pod::Matrix4f& model, const pod::Vector3f& emitterVelocity ) {
	const auto r = [&]( uint32_t k ) { return limen::particles::random( s.seed, index, k ); };
	pod::Particle p;
	p.index = index;
	// where, in its space
	switch ( s.shape ) {
		case pod::ParticleSettings::SPHERE: {
			const float u = 2.0f * r( 0 ) - 1.0f, a = TURN * r( 1 ), ring = std::sqrt( std::max( 0.0f, 1.0f - u * u ) );
			const float radius = s.surface ? 1.0f : std::cbrt( r( 2 ) );
			const pod::Vector3f radii = { s.extents.x, s.extents.y > 0.0f ? s.extents.y : s.extents.x, s.extents.z > 0.0f ? s.extents.z : s.extents.x };
			p.position = pod::Vector3f{ ring * std::cos( a ) * radii.x, u * radii.y, ring * std::sin( a ) * radii.z } * radius;
		} break;
		case pod::ParticleSettings::BOX: {
			p.position = { ( 2.0f * r( 0 ) - 1.0f ) * s.extents.x, ( 2.0f * r( 1 ) - 1.0f ) * s.extents.y, ( 2.0f * r( 2 ) - 1.0f ) * s.extents.z };
			if ( s.surface ) {
				// (a face by its share of the surface, then its side)
				const float xy = s.extents.x * s.extents.y, yz = s.extents.y * s.extents.z, zx = s.extents.z * s.extents.x, all = std::max( xy + yz + zx, 1.0e-12f );
				const float pick = r( 3 ) * all, side = r( 4 ) < 0.5f ? -1.0f : 1.0f;
				if ( pick < xy ) p.position.z = side * s.extents.z;
				else if ( pick < xy + yz ) p.position.x = side * s.extents.x;
				else p.position.y = side * s.extents.y;
			}
		} break;
		case pod::ParticleSettings::RING: {
			const float a = TURN * r( 0 ), out = s.surface ? 1.0f : 1.0f + ( r( 1 ) - 0.5f ) * ( s.extents.y > 0.0f && s.extents.x > 0.0f ? s.extents.y / s.extents.x : 0.0f );
			p.position = { std::cos( a ) * s.extents.x * out, 0.0f, std::sin( a ) * s.extents.z * out };
		} break;
		default: break;
	}
	// which way, in a cone round its direction
	const pod::Vector3f way = limen::vector::dot( s.direction, s.direction ) > 0.0f ? limen::vector::normalize( s.direction ) : pod::Vector3f{ 0, 1, 0 };
	const float cosMost = std::cos( std::clamp( s.spread, 0.0f, 180.0f ) * ( TURN / 360.0f ) );
	const float cosT = 1.0f - r( 5 ) * ( 1.0f - cosMost ), sinT = std::sqrt( std::max( 0.0f, 1.0f - cosT * cosT ) ), a = TURN * r( 6 );
	pod::Vector3f x, y;
	::across( way, x, y );
	const pod::Vector3f direction = way * cosT + ( x * std::cos( a ) + y * std::sin( a ) ) * sinT;
	const float speed = s.speed.x + ( s.speed.y - s.speed.x ) * r( 7 );
	p.life = std::max( 1.0e-3f, s.lifetime.x + ( s.lifetime.y - s.lifetime.x ) * r( 8 ) );
	// (and away from its shape's middle)
	const float outward = s.radial.x + ( s.radial.y - s.radial.x ) * r( 9 ), from = limen::vector::norm( p.position );
	const pod::Vector3f away = from > 1.0e-6f ? p.position / from * outward : pod::Vector3f{};
	if ( s.local ) { p.velocity = direction * speed + away; return p; }
	// in the world: turned (not stretched) as the emitter is
	p.position = ::placed( model, p.position );
	const pod::Vector3f turned = ::along( model, direction );
	const float length = limen::vector::norm( turned );
	const pod::Vector3f outward3 = ::along( model, away );
	const float awayLength = limen::vector::norm( outward3 ), awayWas = limen::vector::norm( away );
	p.velocity = ( length > 1.0e-12f ? turned / length : direction ) * speed + emitterVelocity * s.inherit + ( awayLength > 1.0e-12f ? outward3 / awayLength * awayWas : pod::Vector3f{} );
	return p;
}

void limen::particles::at( const pod::Vector3f& gravity, float damping, const pod::Particle& p, float age, pod::Vector3f& position, pod::Vector3f& velocity ) {
	if ( damping <= 1.0e-6f ) {
		position = p.position + p.velocity * age + gravity * ( 0.5f * age * age );
		velocity = p.velocity + gravity * age;
		return;
	}
	// dv/dt = g - k v: v = g/k + (v0 - g/k) e^(-kt)
	const float k = damping, fade = std::exp( -k * age );
	const pod::Vector3f terminal = gravity / k;
	velocity = terminal + ( p.velocity - terminal ) * fade;
	position = p.position + terminal * age + ( p.velocity - terminal ) * ( ( 1.0f - fade ) / k );
}

pod::Vector3f limen::particles::pull( const pod::ParticleAttractor* attractors, size_t count, uint32_t mask, const pod::Vector3f& at ) {
	pod::Vector3f total = {};
	for ( size_t i = 0; i < count; ++i ) {
		const auto& a = attractors[i];
		if ( !( a.mask & mask ) || a.strength == 0.0f ) continue;
		// how far in it, 0 at its middle to 1 at its edge (in its space: the box's or the sphere's)
		const pod::Vector3f local = ::placed( limen::matrix::inverse( a.model ), at );
		float distance = 0.0f;
		if ( a.shape == pod::ParticleAttractor::BOX ) {
			distance = std::max( { std::fabs( local.x ) / std::max( a.extents.x, 1.0e-6f ), std::fabs( local.y ) / std::max( a.extents.y, 1.0e-6f ), std::fabs( local.z ) / std::max( a.extents.z, 1.0e-6f ) } );
		} else distance = limen::vector::norm( local ) / std::max( a.extents.x, 1.0e-6f );
		if ( distance >= 1.0f ) continue;
		const float amount = a.strength * std::pow( 1.0f - distance, std::max( a.attenuation, 0.0f ) );
		// to its middle, or along its -z
		const pod::Vector3f middle = { a.model(0,3), a.model(1,3), a.model(2,3) };
		const pod::Vector3f to = middle - at;
		const float toLength = limen::vector::norm( to );
		const pod::Vector3f toward = toLength > 1.0e-6f ? to / toLength : pod::Vector3f{};
		pod::Vector3f axis = ::along( a.model, { 0, 0, -1 } );
		const float axisLength = limen::vector::norm( axis );
		axis = axisLength > 1.0e-12f ? axis / axisLength : pod::Vector3f{};
		const float d = std::clamp( a.directionality, 0.0f, 1.0f );
		pod::Vector3f way = toward * ( 1.0f - d ) + axis * d;
		const float wayLength = limen::vector::norm( way );
		if ( wayLength <= 1.0e-6f ) continue;
		total += way / wayLength * amount;
	}
	return total;
}
bool limen::particles::reached( const pod::ParticleAttractor* attractors, size_t count, uint32_t mask ) {
	for ( size_t i = 0; i < count; ++i ) if ( ( attractors[i].mask & mask ) && attractors[i].strength != 0.0f ) return true;
	return false;
}

void limen::particles::Emitter::step( float dt, uint32_t count, const pod::Matrix4f& model, const pod::Vector3f& velocity, const pod::ParticleAttractor* attractors, size_t attractorCount, bool simulate ) {
	const auto& s = this->settings;
	const uint32_t cap = std::max<uint32_t>( s.cap, 1 );
	const float begun = this->time;
	this->time += dt;
	// (closed to simulated: those alive as they are worked out now, kept from here)
	if ( simulate && !this->simulated ) {
		this->particles.assign( cap, pod::Particle{} );
		for ( const auto& b : this->batches ) for ( uint32_t i = 0; i < b.count; ++i ) {
			const uint64_t index = b.first + i;
			if ( index + cap < this->spawned ) continue;
			auto p = limen::particles::start( s, index, b.model, b.velocity );
			const float age = begun - ( b.time + b.dt * ( i + 0.5f ) / b.count );
			if ( age < 0.0f || age >= p.life ) continue;
			pod::Vector3f position, moving;
			limen::particles::at( s.gravity, s.damping, p, age, position, moving );
			p.position = position; p.velocity = moving; p.age = age;
			this->particles[index % cap] = p;
		}
		this->batches.clear();
	}
	if ( !simulate && this->simulated ) this->particles.clear(); // (simulated to closed: those already out are let go)
	this->simulated = simulate;

	if ( !simulate ) {
		// what was sent out longer ago than any lives goes
		const float longest = std::max( s.lifetime.x, s.lifetime.y );
		size_t gone = 0;
		while ( gone < this->batches.size() && this->batches[gone].time + this->batches[gone].dt + longest < begun ) ++gone;
		if ( gone ) this->batches.erase( this->batches.begin(), this->batches.begin() + gone );
		if ( count ) this->batches.emplace_back( Batch{ this->spawned, count, begun, dt, model, velocity } );
		this->spawned += count;
		return;
	}
	if ( this->particles.size() != cap ) this->particles.resize( cap );
	// the ones alive moved (gravity, damping, the attractors), as it would at its middle: its velocity's change first
	const pod::Matrix4f toLocal = s.local ? limen::matrix::inverse( model ) : limen::matrix::identity();
	const pod::Vector3f gravity = s.local ? ::along( toLocal, s.gravity ) : s.gravity;
	const auto move = [&]( pod::Particle& p, float by ) {
		pod::Vector3f accel = gravity - p.velocity * s.damping;
		if ( attractorCount ) {
			const pod::Vector3f world = s.local ? ::placed( model, p.position ) : p.position;
			const pod::Vector3f pulled = limen::particles::pull( attractors, attractorCount, s.mask, world );
			accel += s.local ? ::along( toLocal, pulled ) : pulled;
		}
		p.velocity += accel * by;
		p.position += p.velocity * by;
		p.age += by;
		if ( p.age >= p.life ) p.life = 0.0f;
	};
	for ( auto& p : this->particles ) if ( p.life > 0.0f ) move( p, dt );
	// the new ones, each sent out at its share of the frame and moved for what is left of it (the oldest put out where there is no room)
	for ( uint32_t i = 0; i < count; ++i ) {
		const uint64_t index = this->spawned + i;
		auto p = limen::particles::start( s, index, model, velocity );
		const float left = dt * ( 1.0f - ( i + 0.5f ) / count );
		move( p, left );
		this->particles[index % cap] = p;
	}
	this->spawned += count;
}

void limen::particles::Emitter::each( const pod::Matrix4f& model, const std::function<void( const Shown& )>& f ) const {
	const auto& s = this->settings;
	const uint32_t cap = std::max<uint32_t>( s.cap, 1 );
	const auto shown = [&]( const pod::Vector3f& position, const pod::Vector3f& velocity, float age, float life, uint64_t index ) {
		Shown out{ position, velocity, std::clamp( age / life, 0.0f, 1.0f ), age, index };
		if ( s.local ) { out.position = ::placed( model, position ); out.velocity = ::along( model, velocity ); }
		f( out );
	};
	if ( this->simulated ) {
		for ( const auto& p : this->particles ) if ( p.life > 0.0f ) shown( p.position, p.velocity, p.age, p.life, p.index );
		return;
	}
	const pod::Vector3f gravity = s.local ? ::along( limen::matrix::inverse( model ), s.gravity ) : s.gravity; // (a local one's: in its space as it is now)
	for ( const auto& b : this->batches ) for ( uint32_t i = 0; i < b.count; ++i ) {
		const uint64_t index = b.first + i;
		if ( index + cap < this->spawned ) continue; // (past the cap: the oldest are gone)
		const auto p = limen::particles::start( s, index, b.model, b.velocity );
		const float age = this->time - ( b.time + b.dt * ( i + 0.5f ) / b.count );
		if ( age < 0.0f || age >= p.life ) continue;
		pod::Vector3f position, velocity;
		limen::particles::at( gravity, s.damping, p, age, position, velocity );
		shown( position, velocity, age, p.life, index );
	}
}
size_t limen::particles::Emitter::alive() const {
	size_t n = 0;
	this->each( limen::matrix::identity(), [&]( const Shown& ) { ++n; } );
	return n;
}
