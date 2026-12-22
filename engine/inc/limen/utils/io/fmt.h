#pragma once

#if LIMEN_USE_FMT
	#include <fmt/core.h>
	#include <fmt/format.h>
	#if LIMEN_ENV_DREAMCAST || LIMEN_ENV_LINUX
		// fmt is compiled once, in dep/src/fmt/format.cpp, and so is the formatting every message goes through
		FMT_BEGIN_NAMESPACE
		namespace detail { extern template FMT_API void vformat_to( buffer<char>&, string_view, basic_format_args<FMT_BUFFER_CONTEXT(char)>, locale_ref ); }
		FMT_END_NAMESPACE
	#endif
#endif
#include <limen/utils/memory/string.h>
#include <vector>
#include <cstdint>


namespace limen {
#if LIMEN_USE_FMT
	using namespace fmt;
#endif
	namespace io {
	//	void LIMEN_API exception( const limen::stl::string& message );

		// what a LIMEN_MSG_DEBUG_IN line belongs to, on or off at run time (engine.debug.log.<name>, console `log <name> on|off`), all start on
		namespace category {
			enum : uint32_t {
				General = 1 << 0,
				Engine = 1 << 1,
				Asset = 1 << 2,
				Graph = 1 << 3, // graph processing and saving
				Scene = 1 << 4,
				Render = 1 << 5, // the renderer, shaders, upscaling, VR
				Audio = 1 << 6, // the audio backends
				Input = 1 << 7, // controller state dumps
				Memory = 1 << 8, // pools, garbage collection, leak reports
				Thread = 1 << 9, // worker threads
			};
		}
		extern LIMEN_API uint32_t debugCategories;
		inline bool wanted( uint32_t category ) { return debugCategories & category; }
		size_t LIMEN_API categoryCount();
		const char* LIMEN_API categoryName( size_t index );
		bool LIMEN_API setCategory( const limen::stl::string& name, bool on );
		limen::stl::string LIMEN_API describeCategories(); // "name=on name=off ..." one per category
		limen::stl::string LIMEN_API log( const limen::stl::string& category, const limen::stl::string& file, const limen::stl::string& function, size_t line, const limen::stl::string& message );
		// the log lines written so far, in order
		std::vector<limen::stl::string> LIMEN_API logHistory();
	}
}

namespace limen {
	template <typename... Args>
	inline limen::stl::string _fmt_format(fmt::format_string<Args...> fmt_str, Args&&... args) {
		fmt::memory_buffer buffer;
		fmt::format_to(std::back_inserter(buffer), fmt_str, std::forward<Args>(args)...);
		return limen::stl::string(buffer.data(), buffer.size());
	}
}