#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
namespace spec {
	namespace uni {
		// a platform's pads: tick() polls them into uf::controller's devices (a pad by its port)
		namespace controller {
			void UF_API initialize();
			void UF_API tick();
			void UF_API terminate();
		};
	};
}