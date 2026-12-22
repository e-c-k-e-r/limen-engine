#pragma once

#include <uf/config.h>
#if UF_USE_TRUETYPE

#include <uf/utils/string/string.h>
#include <uf/utils/memory/vector.h>
#include <memory>

namespace ext {
	namespace truetype {
		class UF_API Font {
		public:
			void* info = nullptr;
			float scale = 1.0f;
			uint64_t current_codepoint = 0;

			Font();
			~Font();
		};
		bool UF_API initialize();
		void UF_API terminate();

		bool UF_API initialize( ext::truetype::Font&, const uf::stl::string& );
		void UF_API destroy( ext::truetype::Font& );

		void UF_API setPixelSizes( ext::truetype::Font&, size_t );

		bool UF_API load( ext::truetype::Font&, uint64_t );
		bool UF_API load( ext::truetype::Font&, const uf::stl::string& );
	}
}

#endif
