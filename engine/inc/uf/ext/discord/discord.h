#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>

namespace uf { namespace property { struct Table; } }

namespace ext {
	namespace discord {
		// discord:Activity.Update: what the activity shows; an empty one keeps what it showed
		struct UF_API Activity {
			uf::stl::string details, state, smallImage, smallText, largeImage, largeText;
			static const uf::property::Table& properties();
		};
		void UF_API initialize();
		void UF_API tick();
	}
}