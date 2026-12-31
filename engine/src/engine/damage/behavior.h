#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/engine/damage/damage.h>

namespace limen { namespace record { class Writer; class Reader; } }

namespace limen {
	// what explodes (a grenade, a rocket, a barrel): limen::damage::radius where it is, as its fuse runs out, as it touches something, as it dies or is told;
	// until then what it touches may be struck (an energy ball's)
	namespace ExplosiveBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float damage = 100.0f; // at its middle
			float radius = 6.35f; // metres to none (Source's 250 units)
			uint32_t kind = limen::damage::BLAST;
			float fuse = 0.0f; // seconds from its start, 0 none
			bool contact = false; // as it touches something (a rocket)
			bool gone = true; // removed as it explodes
			limen::stl::string sound; // its bang, a sound ref
			float flash = 0.0f; // its light as it goes off (Source's dlight), its power; 0 none
			struct { limen::stl::string image; float size = 0.0f, seconds = 1.0f; pod::Vector4f color = { 1, 1, 1, 1 }; } sprite; // its fire, a picture (a Source sprite's frames) added to what is behind, tinted
			// its shock rings, each turned to the eye, spreading from its middle to `size` across as it fades over `seconds`, as bright as `alpha`
			struct Ring { limen::stl::string image; float size = 0.0f, seconds = 0.5f, alpha = 1.0f; static const limen::property::Table& properties(); };
			limen::stl::vector<Ring> rings;
			float speed = 0.0f; // its speed held as it bounces, m/s (an energy ball's: Source renormalises it); 0 its own
			float afterPortal = 0.0f; // seconds of its fuse at least left as it comes out of a portal (Portal's energy ball's MinLifeAfterPortal); 0 none
			bool straight = false; // in an open portal's opening it goes along the portal's axis, in or out (Portal's energy ball: no bouncing at odd angles there)
			// until it goes off: `damage` to each thing with health it touches, once, `sound` there; `bounce` heard as it touches anything else (Source's
			// prop_combine_ball), `mark` left where it touched what is still, `markSize` across, and `effect` played there; 0 none. `dissolves`: an NPC
			// or a ragdoll it touches is taken out, its "dissolved" line heard where it was (the combine ball's DissolveEntity: Portal's turrets)
			struct { float damage = 0.0f; uint32_t kind = limen::damage::DISSOLVE; limen::stl::string sound, bounce, mark, effect; float markSize = 0.3f; bool dissolves = false; } strike;

			// runtime state, not properties
			struct {
				double since = -1.0; // when its fuse was lit
				bool exploded = false;
				size_t attacker = 0; // whose it is (who threw it), spared its contact
				limen::stl::vector<size_t> struck, touching; // what its strike took; what it touched at its last tick
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// it explodes now; false when it has
		bool explode( limen::Object& );
		// whose it is: its damage is theirs, and touching them does not set it off
		void own( limen::Object&, size_t attacker );
	}
}
