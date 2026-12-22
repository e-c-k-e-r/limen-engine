#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <cstdint>
#include <functional>

namespace limen {
	namespace profile {
		extern LIMEN_API bool enabled;

		uint64_t LIMEN_API now(); // ns, steady clock
		void LIMEN_API record( const char* name, uint64_t start, uint64_t end );
		const char* LIMEN_API intern( const limen::stl::string& );
		void LIMEN_API behavior( const void* function, uint64_t ns );
		void LIMEN_API behaviorName( const void* function, const char* name );
		const char* LIMEN_API enter( const char* name );
		void LIMEN_API leave( const char* previous );
		uint64_t LIMEN_API allocations();
		void LIMEN_API allocation( size_t bytes );
		void LIMEN_API gpu( const char* name, double ms );
		void LIMEN_API count( const char* name, int64_t amount = 1 );
		void LIMEN_API frame();
		void LIMEN_API nameThread( const limen::stl::string& name ); // what this thread's zones are shown under
		limen::stl::string LIMEN_API command( const limen::stl::string& arguments );

		// for drawing: the zones of every thread that overlap [from, to] (ns), by the thread's name (recorded while enabled)
		struct LIMEN_API Span { const char* name; uint64_t start, end; };
		void LIMEN_API spans( uint64_t from, uint64_t to, const std::function<void( const limen::stl::string& thread, const Span& span )>& visit );
		// the last `count` frames' times (ms, oldest first), and the last whole frame's start and end (ns)
		limen::stl::vector<double> LIMEN_API frameTimes( size_t count );
		bool LIMEN_API lastFrame( uint64_t& start, uint64_t& end );

		struct Zone {
			const char* name; uint64_t start; const char* parent = nullptr;
			explicit Zone( const char* name ) : name( name ), start( 0 ) { if ( enabled ) { parent = enter( name ); start = now(); } }
			~Zone() { if ( start ) { record( name, start, now() ); leave( parent ); } }
			Zone( const Zone& ) = delete; Zone& operator=( const Zone& ) = delete;
		};
	}
}

#define LIMEN_PROFILE_CAT2(a, b) a##b
#define LIMEN_PROFILE_CAT(a, b) LIMEN_PROFILE_CAT2(a, b)
#define LIMEN_PROFILE_ZONE(NAME) limen::profile::Zone LIMEN_PROFILE_CAT(ufProfileZone, __LINE__)( NAME )
