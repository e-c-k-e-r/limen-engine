#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

namespace uf { namespace record { class Writer; class Reader; } }

// func_breakable, or a prop with health: breaks when its Health dies, on Break, or on a hard enough hit, damage being impact speed times mass, scaled
// broken: OnBreak with the breaker, its sound, then hidden and out of the physics world, which its record keeps; Kill skips all that
// ticks only while something touches it
namespace ext {
	namespace BreakableBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool impact = true; // hits damage it
			float minSpeed = 4.5f; // m/s, slower hits do nothing
			float scale = 1.0f; // of an impact's damage
			bool immediate = false; // its first impact breaks it
			uf::stl::string sound; // a SoundRef, played on breaking

			// runtime state, not properties
			struct {
				bool broken = false;
				size_t breaker = 0;
				int8_t shown = -1; // hidden and out of the physics world once possible, -1: not yet
				double looked = -1.0; // physics time of the last contact read
			} run;

			static const uf::property::Table& properties();
			void pack( uf::Object&, uf::record::Writer& );
			void unpack( uf::Object&, uf::record::Reader& );
		);
		// a hit at `approach` m/s; true if it took damage
		bool hit( uf::Object&, uf::Entity& other, float approach );
		// breaks it, `breaker` a uid; false if already broken
		bool breaks( uf::Object&, size_t breaker = 0 );
	}
}
