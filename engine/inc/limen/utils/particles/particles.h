#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/memory/vector.h>
#include <functional>

// particles: what an emitter sends out and what pulls them (attractors, Godot's GPUParticlesAttractor3D). A particle starts as a function of its emitter's
// settings and its spawn index (its randoms a hash of the two: the CPU's and a GPU's agree), then either is worked out from its age (closed: gravity and
// damping, nothing kept per particle) or is moved each frame (simulated: attractors too)
namespace pod {
	struct LIMEN_API ParticleSettings {
		enum Shape : uint8_t { POINT, SPHERE, BOX, RING };
		enum Facing : uint8_t { EYE, VELOCITY, LEVEL }; // LEVEL: lying level, facing up (Source's world z aligned: a mist over water)
		enum Simulation : uint8_t { AUTO, CLOSED, SIMULATED };
		float rate = 10.0f; // a second
		uint32_t cap = 64; // the most alive at once: past it the oldest go
		pod::Vector2f lifetime = { 1, 1 }; // (s) from, to
		// where they start, in the emitter's space: a point; a sphere (its radii: extents.x, y and z, a missing one x's); a box (its half extents); a ring
		// round its y (extents.x and z its radii, y how thick); in it or on its surface
		Shape shape = POINT;
		pod::Vector3f extents = {};
		bool surface = false;
		pod::Vector3f direction = { 0, 1, 0 }; // the way they go, in its space
		float spread = 0.0f; // (degrees) round it, 180 every way
		pod::Vector2f speed = { 1, 1 }; // (m/s) from, to
		pod::Vector2f radial = { 0, 0 }; // (m/s) from, to, away from its shape's middle, on top
		float inherit = 0.0f; // of the emitter's velocity
		pod::Vector3f gravity = { 0, -9.81f, 0 }; // (m/s^2) in the world
		float damping = 0.0f; // (1/s) of their velocity
		pod::Vector2f size = { 0.1f, 0.1f }; // (m) across at their start and end
		pod::Vector4f colorStart = { 1, 1, 1, 1 }, colorEnd = { 1, 1, 1, 0 };
		Facing facing = EYE; // to the eye, along their velocity (stretched by `stretch` metres a m/s), or level
		float stretch = 0.0f;
		bool local = false; // they move with the emitter
		Simulation simulation = AUTO; // (the CPU's) closed where no attractor reaches them, else simulated
		uint32_t mask = 1; // the attractors' layers that reach them
		uint32_t seed = 0;
	};
	struct LIMEN_API ParticleAttractor {
		enum Shape : uint8_t { SPHERE, BOX };
		pod::Matrix4f model = limen::matrix::identity(); // where it is; its -z the way it pulls at directionality 1
		Shape shape = SPHERE;
		pod::Vector3f extents = { 1, 1, 1 }; // a sphere's radius (x), a box's half extents
		float strength = 1.0f; // (m/s^2) at its middle; less repels
		float attenuation = 1.0f; // how it falls off to its edge: (1 - distance)^attenuation
		float directionality = 0.0f; // 0 to its middle, 1 along its -z
		uint32_t mask = 1;
	};
	struct LIMEN_API Particle {
		pod::Vector3f position = {}; float age = 0;
		pod::Vector3f velocity = {}; float life = 0; // (0: none here)
		uint64_t index = 0; // its spawn index
	};
}

namespace limen {
	namespace particles {
		// a random number in [0, 1), the k-th of a spawn index of a seed (the shaders' hash)
		float LIMEN_API random( uint32_t seed, uint64_t index, uint32_t k );
		// where a particle starts, how fast and how long it lives (in the emitter's space when it is local, else in the world: its model and velocity)
		pod::Particle LIMEN_API start( const pod::ParticleSettings&, uint64_t index, const pod::Matrix4f& model, const pod::Vector3f& velocity );
		// where it is at an age, and how fast (gravity and damping, worked out)
		void LIMEN_API at( const pod::Vector3f& gravity, float damping, const pod::Particle& start, float age, pod::Vector3f& position, pod::Vector3f& velocity );
		// the attractors' pull on a place in the world (m/s^2), of those in its layers
		pod::Vector3f LIMEN_API pull( const pod::ParticleAttractor*, size_t count, uint32_t mask, const pod::Vector3f& at );
		// whether any of them reaches those of a layer
		bool LIMEN_API reached( const pod::ParticleAttractor*, size_t count, uint32_t mask );

		// an emitter's particles from frame to frame (the CPU's)
		struct LIMEN_API Emitter {
			pod::ParticleSettings settings;
			uint64_t spawned = 0; // how many it has sent out
			float time = 0.0f; // its own clock
			// closed: what it sent out each frame of the last while, and where it was then
			struct Batch { uint64_t first = 0; uint32_t count = 0; float time = 0, dt = 0; pod::Matrix4f model; pod::Vector3f velocity; };
			limen::stl::vector<Batch> batches;
			// simulated: those alive, by spawn index % cap
			limen::stl::vector<pod::Particle> particles;
			bool simulated = false;

			// a frame: `count` new ones over it (sent from where it is), then each moved (`simulate`: by the attractors too, else worked out from its age)
			void step( float dt, uint32_t count, const pod::Matrix4f& model, const pod::Vector3f& velocity, const pod::ParticleAttractor* attractors, size_t attractorCount, bool simulate );
			// each alive (world: `model` takes a local one's there): where it is, how fast, how much of its life is gone (0-1), its age
			struct Shown { pod::Vector3f position, velocity; float t, age; uint64_t index; };
			void each( const pod::Matrix4f& model, const std::function<void( const Shown& )>& ) const;
			size_t alive() const;
		};
	}
}
