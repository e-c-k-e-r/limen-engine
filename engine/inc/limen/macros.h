#define TOKEN__PASTE(x, y) x ## y
#define TOKEN_PASTE(x, y) TOKEN__PASTE(x, y)

#define LIMEN_NS_GET_LAST(name) limen::string::namespaceGetLast(#name)
#define LIMEN_NS_REMOVE_FIRST(name) limen::string::namespaceRemoveFirst(#name)

#define S_1(x) #x
#define S_2(x) S_1(x)

// negligible increase in the lib size, mainly to ensure SIMD intrinsics do inline
#define FORCE_INLINE __attribute__((always_inline)) inline
// #define FORCE_INLINE inline

#if defined(__GNUC__) || defined(__clang__)
	#define NO_INLINE __attribute__((noinline))
#elif defined(_MSC_VER)
	#define NO_INLINE __declspec(noinline)
#else
	#define NO_INLINE
#endif

#if defined(__GNUC__) || defined(__clang__)
	#define NO_LTO_ICE __attribute__((noinline, noclone))
#elif defined(_MSC_VER)
	#define NO_LTO_ICE __declspec(noinline)
#else
	#define NO_LTO_ICE
#endif

#define TIMER(x, ...)\
	static bool first = true;\
	static pod::Timer<long long> timer(false);\
	if ( !timer.running() ) timer.start(pod::Time<long long>(-1000000));\
	struct { bool should = true; } timerState = { __VA_ARGS__ };\
	double time = timer.elapsed();\
	if ( first ) {\
		time = x;\
		first = false;\
	}\
	if ( time >= x && timerState.should && (timer.reset(), true) )

#define FMT_FORMAT limen::_fmt_format
#define TO_STRING(x) FMT_FORMAT("{}", x)

#if LIMEN_USE_FMT
	#define LIMEN_MSG(CATEGORY, ...) limen::io::log(CATEGORY, __FILE__, __FUNCTION__, __LINE__, FMT_FORMAT(__VA_ARGS__));
#else
	#define LIMEN_MSG(CATEGORY, ...) limen::io::log(CATEGORY, __FILE__, __FUNCTION__, __LINE__, #__VA_ARGS__);
#endif

// debug lines have a runtime category; LIMEN_MSG_DEBUG is the "General" one
#define LIMEN_MSG_DEBUG_IN(CATEGORY, ...) if ( LIMEN_DEBUG && limen::io::wanted( limen::io::category::CATEGORY ) ) LIMEN_MSG("DEBUG " #CATEGORY, __VA_ARGS__);
#define LIMEN_MSG_DEBUG(...) 					LIMEN_MSG_DEBUG_IN(General, __VA_ARGS__)
#define LIMEN_MSG_INFO(...) 					LIMEN_MSG("INFO", __VA_ARGS__);
#define LIMEN_MSG_WARNING(...) 				LIMEN_MSG("WARNING", __VA_ARGS__);
#define LIMEN_MSG_ERROR(...) 					LIMEN_MSG("ERROR", __VA_ARGS__);

#define LIMEN_MSG_ECHO(f) 						{ LIMEN_MSG_DEBUG("{}", #f); f; }

#if LIMEN_NO_EXCEPTIONS
	#define LIMEN_EXCEPTIONS 0
	#define LIMEN_EXCEPTION(...) {\
		LIMEN_MSG_ERROR(__VA_ARGS__);\
		std::abort();\
	}
#else
	#define LIMEN_NO_EXCEPTIONS 0
	#define LIMEN_EXCEPTIONS 1
	#define LIMEN_EXCEPTION(...) {\
		auto msg = LIMEN_MSG_ERROR(__VA_ARGS__);\
		throw std::runtime_error(msg);\
	}
#endif

#define LIMEN_ASSERT(condition, ...) if ( !(condition) ) { LIMEN_EXCEPTION("Assert failed: {}", #condition); }
#define LIMEN_ASSERT_BREAK(condition, ...) if ( !(condition) ) { LIMEN_MSG_ERROR("Assert failed: {}", #condition); break; }
#define LIMEN_ASSERT_SAFE(condition) if ( !(condition) ) { LIMEN_MSG_ERROR("Assertion failed: {}", #condition); }

#define LIMEN_ASSERT_MSG(condition, ...) if ( !(condition) ) { LIMEN_EXCEPTION("Assert failed: {} {}", #condition, FMT_FORMAT(__VA_ARGS__)); }
#define LIMEN_ASSERT_BREAK_MSG(condition, ...) if ( !(condition) ) { LIMEN_MSG_ERROR("Assert failed: {} {}", #condition, FMT_FORMAT(__VA_ARGS__)); break; }
#define LIMEN_ASSERT_SAFE_MSG(condition, ...) if ( !(condition) ) { LIMEN_MSG_ERROR("Assertion failed: {} {}", #condition, FMT_FORMAT(__VA_ARGS__)); }

#define LIMEN_TIMER_TRACE_INIT() pod::Timer<long long> TIMER_TRACE;

#define LIMEN_TIMER_TRACE(...) {\
	auto elapsed = TIMER_TRACE.elapsed().asMicroseconds();\
	if ( elapsed > 0 ) LIMEN_MSG_DEBUG("{} us\t{}", TIMER_TRACE.elapsed().asMicroseconds(), FMT_FORMAT(__VA_ARGS__));\
}

#define LIMEN_TIMER_TRACE_RESET(...) {\
	auto elapsed = TIMER_TRACE.elapsed().asMicroseconds();\
	if ( elapsed > 0 ) LIMEN_MSG_DEBUG("{} us\t{}", TIMER_TRACE.elapsed().asMicroseconds(), FMT_FORMAT(__VA_ARGS__));\
	TIMER_TRACE.reset();\
}

#define LIMEN_TIMER_MULTITRACE_START(...)\
	LIMEN_TIMER_TRACE_INIT();\
	long long TIMER_TRACE_PREV = 0, TIMER_TRACE_CUR = 0;\
	LIMEN_MSG_DEBUG(__VA_ARGS__);\

#define LIMEN_TIMER_MULTITRACE(...) {\
	TIMER_TRACE_CUR = TIMER_TRACE.elapsed().asMicroseconds();\
	LIMEN_MSG_DEBUG("{} us\t{} us\t{}", TIMER_TRACE_CUR, (TIMER_TRACE_CUR - TIMER_TRACE_PREV), FMT_FORMAT(__VA_ARGS__));\
	TIMER_TRACE_PREV = TIMER_TRACE_CUR;\
}

#define LIMEN_TIMER_MULTITRACE_END(...) LIMEN_MSG_DEBUG(__VA_ARGS__);

#include <type_traits>
#define TYPE_SANITIZE(T) std::remove_cv_t<std::remove_reference_t<T>>

#if LIMEN_CTTI
	#include <ctti/type_id.hpp>
	#define TYPE_INDEX_T ctti::type_id_t
	#define TYPE_HASH_T ctti::detail::hash_t
	#define TYPE(T) ctti::type_id<TYPE_SANITIZE(T)>()
	#define TYPE_HASH(T) TYPE(T).hash()
	#define TYPE_NAME(T) ctti::nameof<T>().str()
#else
	#define TYPE_INDEX_T std::type_index
	#define TYPE_HASH_T std::size_t
	#define TYPE(T) typeid(TYPE_SANITIZE(T))
	#define TYPE_HASH(T) TYPE(T).hash_code()
	#define TYPE_NAME(T) TYPE(T).name()
#endif

#define MIN(X, Y) ((X) < (Y) ? (X) : (Y))
#define MAX(X, Y) ((X) > (Y) ? (X) : (Y))
#define CLAMP(X, LO, HI) MAX(LO, MIN(HI, X))
#define LENGTH_OF(X) *(&X + 1) - X
#define FOR_ARRAY(X) for ( auto i = 0; i < LENGTH_OF(X); ++i )

#define ALIGNED_SIZE(V, A) ((V + A - 1) & ~(A - 1))

#define LIMEN_MSG_PEEK(X) #X": {}", X

#if LIMEN_ENV_DREAMCAST
	#define DC_STATS() {\
		LIMEN_MSG_DEBUG("{}", spec::dreamcast::malloc_stats());\
		LIMEN_MSG_DEBUG("{}", spec::dreamcast::pvr_malloc_stats());\
	}
#endif

#if __STDCPP_FLOAT16_T__ && !defined(LIMEN_USE_FLOAT16)
	#define LIMEN_USE_FLOAT16 1
#endif
#if __STDCPP_BFLOAT16_T__ && !defined(LIMEN_USE_BFLOAT16)
	#define LIMEN_USE_BFLOAT16 1
#endif

#if LIMEN_USE_FLOAT16 || LIMEN_USE_BFLOAT16
	#include <stdfloat>
	using float16_t = std::float16_t;
	using bfloat16_t = std::bfloat16_t;

	using float16 = float16_t;
	using bfloat16 = bfloat16_t;
#endif

#if LIMEN_LEAN_AND_MEAN
	#define LIMEN_DEBUG 0
	#undef TYPE_NAME
	#define TYPE_NAME(T) TO_STRING(TYPE_HASH(T))

	#undef LIMEN_MSG
	#define LIMEN_MSG(...) {}
	#undef LIMEN_MSG_DEBUG_IN
	#define LIMEN_MSG_DEBUG_IN(...) {}
#endif

// a scratch container kept per thread and emptied on each entry: its capacity stays, so a warm caller allocates nothing (KallistiOS has TLS too)
#define STATIC_THREAD_LOCAL(T, name) static thread_local T name; name.clear();

#ifndef LIMEN_DEBUG
	#define LIMEN_DEBUG 1
#endif

#define LIMEN_CONVERSION_TO_CACHE 1
// a load also writes what it converted into cache:// (a JSON file as msgpack.lz4, an image as .dtex, a sound as .adp) and reads it back after:
// off, the editor's export makes what a disc needs (kept for when it is wanted again)
#define LIMEN_IMPLICIT_CACHE 0

#if LIMEN_DEBUG
	#include <limen/utils/io/fmt.h>
#endif