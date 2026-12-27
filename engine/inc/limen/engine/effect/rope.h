#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>

// a rope's shape: nodes held apart by springs that only pull, moved by verlet steps fifty a second (Source's rope physics), its ends held where
// they are given unless loose; drawn through a Catmull-Rom curve of them (limen::RopeBehavior, limen::effect::holdStrip)
namespace limen {
	namespace rope {
		struct LIMEN_API Simulation {
			limen::stl::vector<pod::Vector3f> x, previous;
			float rest = 0.0f; // each spring's length
			bool startHeld = true, endHeld = true;
			float accumulator = 0.0f;
			pod::Vector3f push = {}; // an impulse's acceleration, fading as it works
		};
		constexpr float STEP = 1.0f / 50.0f;
		// its nodes on the line from one end to the other, its springs as long as that and its slack shared among them (at least nothing)
		void LIMEN_API start( Simulation&, const pod::Vector3f& from, const pod::Vector3f& to, size_t nodes, float slack );
		// moved on by `dt` in whole steps, its held ends where they are given; whether anything in it moved more than `still` metres
		bool LIMEN_API step( Simulation&, const pod::Vector3f& from, const pod::Vector3f& to, const pod::Vector3f& gravity, float dt, float still = 0.004f );
		// its nodes with `between` more between each two along a Catmull-Rom curve through them
		limen::stl::vector<pod::Vector3f> LIMEN_API curve( const Simulation&, uint32_t between );
	}
}
