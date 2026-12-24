#if LIMEN_ENV_WINDOWS
	#include <limen/spec/windows.h> // (Win32's: windows.h, its clashing macros undone)
#endif
#include <limen/utils/thread/thread.h>
#include <limen/utils/debug/profile.h>
#include <future>

#if !LIMEN_USE_KOS_THREAD
namespace {
	limen::stl::unordered_map<limen::stl::string, limen::thread::Thread*> threads;
}
float limen::thread::limiter = 1.0f / 120.0f;
uint32_t limen::thread::workers = 1;
limen::thread::id_t limen::thread::mainThreadId = std::this_thread::get_id();
bool limen::thread::async = false;

namespace {
	std::mutex mutex;
}

#define LIMEN_THREAD_ANNOUNCE(...) LIMEN_MSG_DEBUG_IN(Thread, __VA_ARGS__)

void limen::thread::start( limen::thread::Thread& thread ) { if ( thread.running ) return;
	// running must be set before the OS thread exists: tick() is `while ( thread.running )`, a thread that ran first read false and exited
	// its pod stayed in the thread map swallowing every queued task, an unrecoverable hang
	thread.running = true;
	thread.thread = std::thread( limen::thread::tick, std::ref(thread) );
}
void limen::thread::quit( limen::thread::Thread& thread ) { if ( !thread.running ) return;
	{
		std::lock_guard<std::mutex> lock(thread.mutex);
		thread.running = false;
	}
	thread.conditions.queued.notify_all();
	if ( thread.thread.joinable() ) thread.thread.join();
}
void limen::thread::tick( limen::thread::Thread& thread ) {
#if LIMEN_ENV_WINDOWS
	bool res = SetThreadAffinityMask(GetCurrentThread(), (1ull << thread.affinity));
#endif
	limen::profile::nameThread( thread.name );
	thread.timer.start();
	
	while ( thread.running ) {
		limen::thread::process( thread );
	}
}

namespace {
	// the round-robin cursor is shared by fetchWorker() and execute()
	limen::stl::atomic<int> workerCursor = 0;

	// one lock and one wake-up for a whole batch instead of one of each per task
	void queueBatch( limen::thread::Thread& thread, limen::stl::vector<limen::thread::Thread::function_t>& batch ) {
		if ( batch.empty() ) return;
		{
			std::lock_guard<std::mutex> lock(thread.mutex);
			thread.queue.reserve( thread.queue.size() + batch.size() );
			for ( auto& function : batch ) thread.queue.emplace_back( std::move(function) );
			thread.pending.fetch_add( batch.size() );
		}
		thread.conditions.queued.notify_one();
		batch.clear();
	}
}

limen::thread::Thread& limen::thread::fetchWorker( const limen::stl::string& name ) {
	auto& current = ::workerCursor;
	int limit = limen::thread::workers;
	int tries = 0;

	while ( tries++ < limit ) {
		int val = current.fetch_add(1, std::memory_order_relaxed);
		auto workerName = FMT_FORMAT("{} {}", name, val % limit);
		auto& pod = limen::thread::get( workerName );
		if ( std::this_thread::get_id() == pod.thread.get_id() ) continue; // do not queue to current thread
		return pod;
	}
	// every worker is this thread (the only one, asked from it): its own queue, run after what it runs now
	return limen::thread::get( FMT_FORMAT("{} {}", name, current.fetch_add(1, std::memory_order_relaxed) % std::max( limit, 1 )) );
}
uint32_t limen::thread::available( const limen::stl::string& name ) {
	uint32_t count = 0;
	for ( uint32_t i = 0; i < limen::thread::workers; ++i ) if ( std::this_thread::get_id() != limen::thread::get( FMT_FORMAT("{} {}", name, i) ).thread.get_id() ) ++count;
	return count;
}
limen::thread::Thread::Tasks limen::thread::schedule( bool async, bool wait ) {
	// to-do: check if const char* overload works again
	return schedule( limen::stl::string( async ? limen::thread::workerThreadName : limen::thread::mainThreadName ), wait );
}
limen::thread::Thread::Tasks limen::thread::schedule( const limen::stl::string& name, bool wait ) {
	limen::thread::Thread::Tasks tasks = {
		.name = name,
		.waits = wait,
	};

	return tasks;
}
std::shared_ptr<limen::thread::Thread::Tasks::Tracker> limen::thread::execute( limen::thread::Thread::Tasks& tasks ) {
	auto tracker = std::make_shared<limen::thread::Thread::Tasks::Tracker>();
	if ( tasks.container.empty() ) return tracker;

	tracker->pending.store( tasks.container.size(), std::memory_order_relaxed );
	limen::profile::count( tasks.name == limen::thread::mainThreadName ? "tasks: main thread" : "tasks: workers", tasks.container.size() );

	if ( tasks.name == limen::thread::mainThreadName ) {
	#if LIMEN_THREAD_METRICS
		auto& thread = limen::thread::get( limen::thread::mainThreadName );
		uint32_t tasksThisFrame = 0;
		for ( auto& task : tasks.container ) {
			task();
			++tasksThisFrame;
		}
		thread.metrics.tasksProcessed.store(tasksThisFrame, std::memory_order_relaxed);
	#else
		for ( auto& task : tasks.container ) task();
	#endif
		tasks.container.clear();
		tracker->pending.store(0, std::memory_order_release);
	} else {
		// resolve the pool once per call, fetchWorker() took the thread-map lock per task (~800 a frame)
		const int limit = limen::thread::workers;
		static thread_local limen::stl::vector<limen::thread::Thread*> pool;
		pool.clear();
		for ( int i = 0; i < limit; ++i ) pool.emplace_back( &limen::thread::get( FMT_FORMAT("{} {}", tasks.name, i) ) );

		static thread_local limen::stl::vector<limen::stl::vector<limen::thread::Thread::function_t>> batches;
		batches.resize( limit );
		for ( auto& batch : batches ) batch.clear();
		for ( auto& task : tasks.container ) {
			int picked = -1;
			for ( int tries = 0; tries < limit && picked < 0; ++tries ) {
				int candidate = ::workerCursor.fetch_add( 1, std::memory_order_relaxed ) % limit;
				if ( std::this_thread::get_id() == pool[candidate]->thread.get_id() ) continue; // do not queue to current thread
				picked = candidate;
			}
			if ( picked < 0 ) {
				// no worker but this thread (the only one, asked from it): run here, as a task queued to itself would wait on itself
				task();
				if ( tracker->pending.fetch_sub( 1, std::memory_order_release ) == 1 ) { std::lock_guard<std::mutex> lock( tracker->mutex ); tracker->cv.notify_all(); }
				continue;
			}

			batches[picked].emplace_back( [task, tracker]() {
				struct Decrementer {
					std::shared_ptr<limen::thread::Thread::Tasks::Tracker> t;
					~Decrementer() {
						if ( t->pending.fetch_sub(1, std::memory_order_release) == 1 ) {
							std::lock_guard<std::mutex> lock(t->mutex);
							t->cv.notify_all();
						}
					}
				} dec{ tracker };

				task();
			});
		}
		for ( int i = 0; i < limit; ++i ) ::queueBatch( *pool[i], batches[i] );
		tasks.container.clear();
		if ( tasks.waits ) limen::thread::wait( tracker );
	}
	return tracker;
}
void limen::thread::wait( std::shared_ptr<limen::thread::Thread::Tasks::Tracker> tracker ) {
	if ( !tracker ) return;
	std::unique_lock<std::mutex> lock(tracker->mutex);
	tracker->cv.wait(lock, [&]{ return tracker->pending.load(std::memory_order_acquire) == 0; });
}

void limen::thread::add( limen::thread::Thread& thread, const limen::thread::Thread::function_t& function ) {
	std::lock_guard<std::mutex> lock(thread.mutex);
	thread.container.emplace_back( function );
}
void limen::thread::queue( const limen::thread::Thread::container_t& functions ) {
	for ( auto& function : functions )
		limen::thread::queue( limen::thread::fetchWorker(), function ); // dispatch tasks across all worker threads
}
void limen::thread::queue( const limen::thread::Thread::function_t& function ) {
	return limen::thread::queue( limen::thread::fetchWorker(), function );
}
void limen::thread::queue( limen::thread::Thread& thread, const limen::thread::Thread::function_t& function ) {
	{
		std::lock_guard<std::mutex> lock(thread.mutex);
		thread.queue.emplace_back( function );
		thread.pending.fetch_add(1);
	}
	thread.conditions.queued.notify_one();
}
void limen::thread::process( limen::thread::Thread& thread ) { if ( !limen::thread::has(thread.name) ) return; // ops
	STATIC_THREAD_LOCAL(limen::thread::Thread::container_t, local_queue);
	STATIC_THREAD_LOCAL(limen::thread::Thread::container_t, local_container);

	// hardcoded cringe
	if ( thread.name == limen::thread::mainThreadName ) {
		if ( thread.queue.empty() ) return;
		std::unique_lock<std::mutex> lock(thread.mutex);
		std::swap( local_queue, thread.queue );
		for ( auto& function : local_queue ) function();
		return;
	}

#if LIMEN_THREAD_METRICS
	uint32_t tasksThisFrame = 0;
	auto frameStart = std::chrono::high_resolution_clock::now();
	auto idleStart = std::chrono::high_resolution_clock::now();
#endif

	// wait for work
	{
		std::unique_lock<std::mutex> lock(thread.mutex);
		if ( thread.limiter > 0 ) {
			long long sleep_ms = (thread.limiter * 1000.0f) - thread.timer.elapsed().asMilliseconds();
			if ( sleep_ms > 0 ) {
				thread.conditions.queued.wait_for(lock, std::chrono::milliseconds(sleep_ms), [&]{
					return !thread.queue.empty() || !thread.running;
				});
			}
			thread.timer.reset();
		} else {
			thread.conditions.queued.wait(lock, [&]{
				return (!thread.container.empty() || !thread.queue.empty()) || !thread.running;
			});
		}

		if ( !thread.running ) return;
		std::swap( local_queue, thread.queue );
	}

	// update stats
#if LIMEN_THREAD_METRICS
	{	
		std::chrono::duration<float, std::milli> idleTime = std::chrono::high_resolution_clock::now() - idleStart;
		thread.metrics.idleTimeMs.store(idleTime.count(), std::memory_order_relaxed);
	}
	auto activeStart = std::chrono::high_resolution_clock::now();
#endif

	// iterate through queued work
	for ( auto& function : local_queue ) {
	#if LIMEN_EXCEPTIONS
		try {
	#endif
			function();
	#if LIMEN_EXCEPTIONS
		} catch ( std::exception& e ) {
			LIMEN_MSG_ERROR("Thread {} (UID: {}) caught exception: {}", thread.name, thread.uid, e.what());
		}
	#endif
		if ( thread.pending.fetch_sub(1) == 1 ) {
			thread.conditions.finished.notify_all();
		}
	#if LIMEN_THREAD_METRICS
		++tasksThisFrame;
	#endif
	}

	// buffer persistent work
	{
		std::lock_guard<std::mutex> lock(thread.mutex);
		local_container = thread.container;
	}

	// iterate through persistent work
	for ( auto& function : local_container ) {
	#if LIMEN_EXCEPTIONS
		try {
	#endif
			function();
	#if LIMEN_EXCEPTIONS
		} catch ( std::exception& e ) {
			LIMEN_MSG_ERROR("Thread {} (UID: {}) caught exception: {}", thread.name, thread.uid, e.what());
		}
	#endif
	#if LIMEN_THREAD_METRICS
		++tasksThisFrame;
	#endif
	}

	{
		std::lock_guard<std::mutex> lock(thread.mutex);
		thread.conditions.finished.notify_all();
	}

	// update metrics
#if LIMEN_THREAD_METRICS
	{
		std::chrono::duration<float, std::milli> activeTime = std::chrono::high_resolution_clock::now() - activeStart;
		std::chrono::duration<float, std::milli> frameTime = std::chrono::high_resolution_clock::now() - frameStart;

		thread.metrics.activeTimeMs.store(activeTime.count(), std::memory_order_relaxed);
		thread.metrics.totalFrameTimeMs.store(frameTime.count(), std::memory_order_relaxed);
		thread.metrics.tasksProcessed.store(tasksThisFrame, std::memory_order_relaxed);
	}
#endif
}
void limen::thread::wait( limen::thread::Thread& thread ) {
	std::unique_lock<std::mutex> lock(thread.mutex);
	thread.conditions.finished.wait(lock, [&]{ return thread.pending.load() == 0; });
//	while ( thread.pending.load() > 0 ) std::this_thread::yield();
}

limen::stl::string limen::thread::name( limen::thread::id_t id ) {
	if ( id == limen::thread::mainThreadId ) return limen::thread::mainThreadName;
	for ( auto& [ name, thread ] : threads ) {
		if ( thread->thread.get_id() == id ) return name;
	}
	return "?";
}
const limen::stl::string& limen::thread::name( const limen::thread::Thread& thread ) {
	return thread.name;
}
limen::thread::id_t limen::thread::id( const limen::thread::Thread& thread ) {
	if ( thread.name == limen::thread::mainThreadName ) return limen::thread::mainThreadId;
	return thread.thread.get_id();
}
limen::thread::Thread::id_t limen::thread::uid( const limen::thread::Thread& thread ) {
	return thread.uid;
}
bool limen::thread::running( const limen::thread::Thread& thread ) {
	return thread.running;
}
limen::thread::id_t limen::thread::current_id() {
	return std::this_thread::get_id();
}

void limen::thread::terminate() {
	limen::stl::unordered_map<limen::stl::string, limen::thread::Thread*> local_threads;
	{
		std::unique_lock<std::mutex> lock(::mutex);
		std::swap( local_threads, threads );
	}

	for ( auto& [ key, thread ] : local_threads ) {
		limen::thread::quit( *thread );
		delete thread;
	}
}
limen::thread::Thread& limen::thread::create( const limen::stl::string& name, bool start, bool locks ) {
	if ( name == limen::thread::mainThreadName ) start = false;

	limen::thread::Thread* pointer = NULL;
	{
		std::unique_lock<std::mutex> lock(::mutex);
		threads[name] = (pointer = new limen::thread::Thread);
	}
	limen::thread::Thread& thread = *pointer;

	static auto limit = limen::thread::workers;
	static limen::thread::Thread::id_t uids = 0;
	static limen::thread::Thread::id_t threads = std::thread::hardware_concurrency();

	thread.name = name;
	thread.uid = uids++;
	thread.running = false;
	thread.limiter = limen::thread::limiter;
	thread.affinity = (thread.uid % limit) + 1;

	if ( start ) limen::thread::start( thread );

	return thread;
}
void limen::thread::destroy( limen::thread::Thread& thread ) {
	auto& name = thread.name;
	if ( !limen::thread::has( name ) ) return; // oops

	limen::thread::quit( thread );
	{
		std::unique_lock<std::mutex> lock(::mutex);
		threads.erase( name );
	}
	delete &thread; // shortcut, references from threads should always be from the map anyways
}
bool limen::thread::has( const limen::stl::string& name ) {
	std::unique_lock<std::mutex> lock(::mutex);
	return threads.count( name ) > 0;
}

limen::thread::Thread& limen::thread::get( const limen::stl::string& name ) {
	{
		std::unique_lock<std::mutex> lock(::mutex);
		if ( auto it = threads.find( name ); it != threads.end() ) return *it->second;
	}
	return limen::thread::create(name);
}

#if LIMEN_THREAD_METRICS
limen::stl::unordered_map<limen::stl::string, limen::thread::Thread::Performance::tuple_t> limen::thread::collectStats() {
	limen::stl::unordered_map<limen::stl::string, limen::thread::Thread::Performance::tuple_t> stats;
	// possible mutex issue
	for ( auto& [ key, thread ] : threads ) stats[thread->name] = thread->metrics.collect();
	return stats;
}
#endif
#endif