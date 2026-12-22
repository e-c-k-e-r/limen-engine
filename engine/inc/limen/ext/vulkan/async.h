#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <functional>

namespace ext {
	namespace vulkan {
		// slow driver work goes to a worker, its result is handled on the poll() thread
		namespace async {
			typedef std::function<bool()> Work;
			typedef std::function<void( bool succeeded )> Done; // on the thread that polls

			LIMEN_API void schedule( const void* owner, const limen::stl::string& name, Work work, Done done = Done() );
			LIMEN_API void poll();
			LIMEN_API bool wait( const void* owner, size_t milliseconds = ~size_t( 0 ) );
			LIMEN_API void cancel( const void* owner );
			LIMEN_API size_t pending( const void* owner = nullptr ); // queued or running, of `owner` or of all
			LIMEN_API void shutdown();
		}
	}
}
