#pragma once

#include <limen/config.h>
#include <limen/engine/particles/behavior.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>

// Source's particle systems (particles/*.pcf: binary DMX of DmeParticleSystemDefinitions) as the engine's emitters (limen::ParticleEmitterBehavior):
// a definition and each of its children a part. What maps: its emitters (continuously, at once), its sphere and box, lifetime, radius, colour and alpha,
// speeds, gravity and drag, alpha fades, radius scale, colour fade; sprites and sprite trails. Control points, warps, oscillation and the rest do not
namespace ext {
	namespace valve {
		struct ParticleEffect {
			limen::stl::vector<limen::particles::Part> parts; // the definition's first, then its children's (a picture: valve://materials/<its vmt>)
		};
		// the definitions of a PCF file's bytes, by name; false: not one
		bool readPcf( const limen::stl::vector<uint8_t>& bytes, limen::stl::unordered_map<limen::stl::string, ParticleEffect>& out );
		// an effect by its name, from the games' PCFs (every mounted one's particles/*.pcf, read the first time one is asked for); none: NULL
		const ParticleEffect* particleEffect( const limen::stl::string& name );
	}
}
