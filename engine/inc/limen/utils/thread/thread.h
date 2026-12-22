#pragma once

#include <limen/config.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/math.h>

#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/queue.h>

#include <functional>

#if LIMEN_ENV_DREAMCAST
	#define LIMEN_USE_KOS_THREAD 1
#endif

#if LIMEN_USE_KOS_THREAD
	#include <kos/thread.h>
	#include <kos/mutex.h>
	#include <kos/cond.h>
	
	#define LIMEN_THREAD_METRICS 0

	#include "kos.h"
#else
	#include <thread>
	#include <mutex>
	#include <condition_variable>
	#include <atomic>
	#define LIMEN_THREAD_METRICS 1

	namespace limen {
		namespace stl {
			template <typename T>
			using atomic = std::atomic<T>;

			using atomic_bool = std::atomic<bool>;
			using atomic_int = std::atomic<int>;
			using atomic_uint = std::atomic<unsigned int>;
		}
	}
#endif

namespace limen {
	namespace thread {
		inline constexpr const char* mainThreadName = "Main";
		inline constexpr const char* workerThreadName = "Worker";
		inline constexpr const char* asyncThreadName = "Async";
	}
}

namespace limen {
	namespace thread {
		// a thread owns its OS handle, lock and condition variables; operations are in limen::thread
		class LIMEN_API Thread {
		public:
			typedef uint16_t id_t;
		typedef std::function<void()> function_t;
		typedef limen::stl::vector<limen::thread::Thread::function_t> container_t;

		struct LIMEN_API Tasks {
			struct LIMEN_API Tracker {
			#if LIMEN_USE_KOS_THREAD
				volatile uint32_t pending{0};
				mutex_t mutex;
				condvar_t cv;

				Tracker() {
					mutex_init(&mutex, MUTEX_TYPE_NORMAL);
					cond_init(&cv);
				}
				~Tracker() {
					mutex_destroy(&mutex);
					cond_destroy(&cv);
				}
			#else
				limen::stl::atomic<uint32_t> pending{0};
				std::mutex mutex;
				std::condition_variable cv;
			#endif
			};

			limen::stl::string name = limen::thread::workerThreadName;
			bool waits = true;

			limen::thread::Thread::container_t container;

			inline void add( const limen::thread::Thread::function_t& fun ) { container.emplace_back(fun); }
			inline void emplace( const limen::thread::Thread::function_t& fun ) { container.emplace_back(fun); }
			inline void queue( const limen::thread::Thread::function_t& fun ) { container.emplace_back(fun); }
			inline bool empty() { return container.empty(); }
			inline void clear() { container = {}; }
		};

		limen::thread::Thread::id_t uid;
		limen::stl::string name;

		pod::Timer<long long> timer;
		float limiter;
		bool terminates;

	#if LIMEN_USE_KOS_THREAD
		mutex_t mutex;
		struct {
			condvar_t queued;
			condvar_t finished;
		} conditions;
		volatile int pending{0};
		volatile bool running;

		kthread_t* thread = nullptr;
	#else
		std::mutex mutex;
		struct {
			std::condition_variable queued;
			std::condition_variable finished;
		} conditions;
		limen::stl::atomic<int> pending{0};
		limen::stl::atomic<bool> running;

		std::thread thread;
	#endif

		limen::thread::Thread::container_t queue;
		limen::thread::Thread::container_t container;

		uint32_t affinity = 0;
	#if LIMEN_THREAD_METRICS
		struct Performance {
			typedef std::tuple<float, float, float, uint32_t> tuple_t;

			limen::stl::atomic<float> activeTimeMs{0.0f};
			limen::stl::atomic<float> idleTimeMs{0.0f};
			limen::stl::atomic<float> totalFrameTimeMs{0.0f};
			limen::stl::atomic<uint32_t> tasksProcessed{0};

			inline tuple_t collect() {
				return std::make_tuple( activeTimeMs.load(), idleTimeMs.load(), totalFrameTimeMs.load(), tasksProcessed.load() );
			}
		} metrics;
	#endif
		};
	}
}

namespace limen {
	namespace thread {
	#if LIMEN_USE_KOS_THREAD
		typedef kthread_t* id_t;
	#else
		typedef std::thread::id id_t;
	#endif
		extern LIMEN_API float limiter;
		extern LIMEN_API uint32_t workers;
		extern LIMEN_API limen::thread::id_t mainThreadId;
		extern LIMEN_API bool async;

	/* 	Easy to use async helper functions */
		limen::thread::Thread& LIMEN_API fetchWorker( const limen::stl::string& name = limen::thread::workerThreadName );
		inline limen::thread::Thread& LIMEN_API fetchWorker( const char* s ) { return fetchWorker( limen::stl::string( s ) ); } // ugh
		limen::thread::Thread::Tasks LIMEN_API schedule( bool multithread, bool waits = true );
		limen::thread::Thread::Tasks LIMEN_API schedule( const limen::stl::string& name = limen::thread::workerThreadName, bool waits = true );
		std::shared_ptr<limen::thread::Thread::Tasks::Tracker> LIMEN_API execute( limen::thread::Thread::Tasks& tasks );
		uint32_t LIMEN_API available( const limen::stl::string& name = limen::thread::workerThreadName ); // the workers tasks queued from this thread run on side by side: every one, but this one when it is one
		void LIMEN_API wait( std::shared_ptr<limen::thread::Thread::Tasks::Tracker> );

	/* Acts on global threads */
		void LIMEN_API terminate();

		limen::thread::Thread& LIMEN_API create( const limen::stl::string& = "", bool = true, bool = true );
		void LIMEN_API destroy( limen::thread::Thread& );
	
		bool LIMEN_API has( const limen::stl::string& );
		limen::thread::Thread& LIMEN_API get( const limen::stl::string& );
	/*
		bool LIMEN_API has( limen::thread::Thread::id_t );
		bool LIMEN_API has( limen::thread::id_t );
		bool LIMEN_API has( const limen::stl::string& );
		limen::thread::Thread& LIMEN_API get( limen::thread::Thread::id_t );
		limen::thread::Thread& LIMEN_API get( limen::thread::id_t );
		limen::thread::Thread& LIMEN_API get( const limen::stl::string& );

		bool LIMEN_API isMain();
		limen::thread::Thread& LIMEN_API currentThread();
	*/

	/* Acts on thread */
		void LIMEN_API start( limen::thread::Thread& );
		void LIMEN_API quit( limen::thread::Thread& );

		void LIMEN_API tick( limen::thread::Thread& );

		// schedules to worker thread
		void LIMEN_API queue( const limen::thread::Thread::function_t& fun );
		void LIMEN_API queue( const limen::thread::Thread::container_t& funs );
		// schedules to target thread
		void LIMEN_API queue( limen::thread::Thread& thread, const limen::thread::Thread::function_t& fun );
		void LIMEN_API add( limen::thread::Thread& thread, const limen::thread::Thread::function_t& fun );
		// schedules to named thread
		inline void queue( const limen::stl::string& name, const limen::thread::Thread::function_t& fun ) { return limen::thread::queue( limen::thread::get(name), fun ); }
		inline void add( const limen::stl::string& name, const limen::thread::Thread::function_t& fun ) { return limen::thread::add( limen::thread::get(name), fun ); }

	/*
		template<typename F>
		inline void queue( const limen::stl::string& name, const F& fun ) { return limen::thread::queue( limen::thread::get(name), [=](){ fun(); } ); }
	*/
		void LIMEN_API process( limen::thread::Thread& );

		void LIMEN_API wait( limen::thread::Thread& );

		limen::stl::string LIMEN_API name( limen::thread::id_t id );
		const limen::stl::string& LIMEN_API name( const limen::thread::Thread& );
		limen::thread::id_t LIMEN_API id( const limen::thread::Thread& );
		limen::thread::Thread::id_t LIMEN_API uid( const limen::thread::Thread& );
		bool LIMEN_API running( const limen::thread::Thread& );

		limen::thread::id_t LIMEN_API current_id();

	#if LIMEN_THREAD_METRICS
		limen::stl::unordered_map<limen::stl::string, limen::thread::Thread::Performance::tuple_t> collectStats();
	#endif
	}
}