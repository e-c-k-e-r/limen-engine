#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace limen { namespace property { struct Table; } }

namespace ext {
	namespace discord {
		// discord:Activity.Update: what the activity shows; an empty one keeps what it showed
		struct LIMEN_API Activity {
			limen::stl::string details, state, smallImage, smallText, largeImage, largeText;
			static const limen::property::Table& properties();
		};
		void LIMEN_API initialize();
		void LIMEN_API tick();
	}
}