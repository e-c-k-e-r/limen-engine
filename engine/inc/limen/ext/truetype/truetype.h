#pragma once

#include <limen/config.h>
#if LIMEN_USE_TRUETYPE

#include <limen/utils/string/string.h>
#include <limen/utils/memory/vector.h>
#include <memory>

namespace ext {
	namespace truetype {
		class LIMEN_API Font {
		public:
			void* info = nullptr;
			float scale = 1.0f;
			uint64_t current_codepoint = 0;

			Font();
			~Font();
		};
		bool LIMEN_API initialize();
		void LIMEN_API terminate();

		bool LIMEN_API initialize( ext::truetype::Font&, const limen::stl::string& );
		void LIMEN_API destroy( ext::truetype::Font& );

		void LIMEN_API setPixelSizes( ext::truetype::Font&, size_t );

		bool LIMEN_API load( ext::truetype::Font&, uint64_t );
		bool LIMEN_API load( ext::truetype::Font&, const limen::stl::string& );
	}
}

#endif
