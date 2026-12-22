#pragma once

// an entity that isn't running and picks up where it was when let go
// only what the scene would do with it each frame stops, it stays in memory (see limen::Component)

#include <limen/engine/object/object.h>

namespace limen {
	namespace object {
		void LIMEN_API freeze( limen::Object& entity, bool frozen = true );
		// whether it's left out of freezing, `region.persist` entities keep going when far
		bool LIMEN_API persists( limen::Object& entity );
	}
}
