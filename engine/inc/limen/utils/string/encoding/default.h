#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace limen {
	namespace locale {
		class LIMEN_API Literal {
		public:
			typedef uint8_t min_t;
			typedef uint32_t max_t;
			typedef uint32_t default_t;
		};

		// Internal encoding used is UTF-32
		class LIMEN_API Encoding {
		public:
			typedef limen::locale::Literal::default_t literal_t;
		protected:
			typedef literal_t Literal;
			Literal m_literal;
		public:
		// 	Converts from [this encoding] to [arbitrary encoding]
			template<typename Input>
			static Input LIMEN_API_CALL decode( Input begin, Input end, Literal& output, Literal fallback = 0 );
			template<typename Input>
			inline static Literal LIMEN_API_CALL decode( Input begin, Input end, Literal fallback = 0 ) {
				return *begin++;
			}
		// 	Converts from [arbitrary encoding] to [this encoding]
			template<typename Input, typename Output>
			static Output LIMEN_API_CALL encode( Input input, Output output, Literal fallback = 0 );
		// 	Go to the next character in [this encoding]'s sequence
			template<typename Input>
			static Input LIMEN_API_CALL next(Input begin, Input end);
		// 	Number of characters in [this encoding]'s sequence
			template<typename Input>
			static Input LIMEN_API_CALL length(Input begin, Input end);
		// 	Encoding's name
			static limen::stl::string LIMEN_API_CALL getName() { return "UTF-32"; }
		};

	}
}
/*
#include "encoding_constructor.h"
ENCODING_CONSTRUCTOR(Encoding, limen::locale::Literal::default_t, "UTF-32")
*/
#include "default.inl"