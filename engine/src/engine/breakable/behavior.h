#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// func_breakable, or a prop with health: breaks when its Health dies, on Break, or on a hard enough hit, damage being impact speed times mass, scaled
// broken: OnBreak with the breaker, its sound, what it leaves, then hidden and out of the physics world, which its record keeps; Kill skips all that
// ticks only while something touches it
namespace limen {
	namespace BreakableBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool impact = true; // hits damage it
			float minSpeed = 4.5f; // m/s, slower hits do nothing
			float scale = 1.0f; // of an impact's damage
			bool immediate = false; // its first impact breaks it
			limen::stl::string sound; // a SoundRef, played on breaking
			limen::stl::vector<limen::stl::string> leaves; // descriptions made where it breaks, turned as it was (Source's spawnobject, Dark's Corpse links)

			// runtime state, not properties
			struct {
				bool broken = false;
				size_t breaker = 0;
				int8_t shown = -1; // hidden and out of the physics world once possible, -1: not yet
				double looked = -1.0; // physics time of the last contact read
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// a hit at `approach` m/s; true if it took damage
		bool hit( limen::Object&, limen::Entity& other, float approach );
		// breaks it, `breaker` a uid; false if already broken
		bool breaks( limen::Object&, size_t breaker = 0 );
	}
}
