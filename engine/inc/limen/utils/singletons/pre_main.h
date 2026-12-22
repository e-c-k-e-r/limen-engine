#pragma once

#include <limen/config.h>
#include <functional>

namespace limen {
	struct LIMEN_API StaticInitialization {
	public:
		StaticInitialization(std::function<void()>);
		static void LIMEN_API runAll();
	};
}