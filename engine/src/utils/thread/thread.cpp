#if UF_ENV_WINDOWS
	#include <uf/spec/windows.h> // (Win32's: windows.h, its clashing macros undone)
#endif
#include <uf/utils/thread/thread.h>
#include <uf/utils/debug/profile.h>
#include <future>

#if !UF_USE_KOS_THREAD
namespace {
	uf::stl::unordered_map<uf::stl::string, uf::thread::Thread*> threads;
}
float uf::thread::limiter = 1.0f / 120.0f;
uint32_t uf::thread::workers = 1;
uf::thread::id_t uf::thread::mainThreadId = std::this_thread::get_id();
bool uf::thread::async = false;

namespace {
	std::mutex mutex;
}

#define UF_THREAD_ANNOUNCE(...) UF_MSG_DEBUG_IN(Thread, __VA_ARGS__)

void uf::thread::start( uf::thread::Thread& thread ) { if ( thread.running ) return;
	// running must be set before the OS thread exists: tick() is `while ( thread.running )`, a thread that ran first read false and exited
	// its pod stayed in the thread map swallowing every queued task, an unrecoverable hang
	thread.running = true;
	thread.thread = std::thread( uf::thread::tick, std::ref(thread) );
}
void uf::thread::quit( uf::thread::Thread& thread ) { if ( !thread.running ) return;
	{
		std::lock_guard<std::mutex> lock(thread.mutex);
		thread.running = false;
	}
	thread.conditions.queued.notify_all();
	if ( thread.thread.joinable() ) thread.thread.join();
}
void uf::thread::tick( uf::thread::Thread& thread ) {
#if UF_ENV_WINDOWS
	bool res = SetThreadAffinityMask(GetCurrentThread(), (1ull << thread.affinity));
#endif
	uf::profile::nameThread( thread.name );
	thread.timer.start();
	
	while ( thread.running ) {
		uf::thread::process( thread );
	}
}

namespace {
	// the round-robin cursor is shared by fetchWorker() and execute()
	uf::stl::atomic<int> workerCursor = 0;

	// one lock and one wake-up for a whole batch instead of one of each per task
	void queueBatch( uf::thread::Thread& thread, uf::stl::vector<uf::thread::Thread::function_t>& batch ) {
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

uf::thread::Thread& uf::thread::fetchWorker( const uf::stl::string& name ) {
	auto& current = ::workerCursor;
	int limit = uf::thread::workers;
	int tries = 0;

	while ( tries++ < limit ) {
		int val = current.fetch_add(1, std::memory_order_relaxed);
		auto workerName = FMT_FORMAT("{} {}", name, val % limit);
		auto& pod = uf::thread::get( workerName );
		if ( std::this_thread::get_id() == pod.thread.get_id() ) continue; // do not queue to current thread
		return pod;
	}
	UF_EXCEPTION("cannot find free worker");
}
uint32_t uf::thread::available( const uf::stl::string& name ) {
	uint32_t count = 0;
	for ( uint32_t i = 0; i < uf::thread::workers; ++i ) if ( std::this_thread::get_id() != uf::thread::get( FMT_FORMAT("{} {}", name, i) ).thread.get_id() ) ++count;
	return count;
}
uf::thread::Thread::Tasks uf::thread::schedule( bool async, bool wait ) {
	// to-do: check if const char* overload works again
	return schedule( uf::stl::string( async ? uf::thread::workerThreadName : uf::thread::mainThreadName ), wait );
}
uf::thread::Thread::Tasks uf::thread::schedule( const uf::stl::string& name, bool wait ) {
	uf::thread::Thread::Tasks tasks = {
		.name = name,
		.waits = wait,
	};

	return tasks;
}
std::shared_ptr<uf::thread::Thread::Tasks::Tracker> uf::thread::execute( uf::thread::Thread::Tasks& tasks ) {
	auto tracker = std::make_shared<uf::thread::Thread::Tasks::Tracker>();
	if ( tasks.container.empty() ) return tracker;

	tracker->pending.store( tasks.container.size(), std::memory_order_relaxed );
	uf::profile::count( tasks.name == uf::thread::mainThreadName ? "tasks: main thread" : "tasks: workers", tasks.container.size() );

	if ( tasks.name == uf::thread::mainThreadName ) {
	#if UF_THREAD_METRICS
		auto& thread = uf::thread::get( uf::thread::mainThreadName );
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
		const int limit = uf::thread::workers;
		static thread_local uf::stl::vector<uf::thread::Thread*> pool;
		pool.clear();
		for ( int i = 0; i < limit; ++i ) pool.emplace_back( &uf::thread::get( FMT_FORMAT("{} {}", tasks.name, i) ) );

		static thread_local uf::stl::vector<uf::stl::vector<uf::thread::Thread::function_t>> batches;
		batches.resize( limit );
		for ( auto& batch : batches ) batch.clear();
		for ( auto& task : tasks.container ) {
			int picked = -1;
			for ( int tries = 0; tries < limit && picked < 0; ++tries ) {
				int candidate = ::workerCursor.fetch_add( 1, std::memory_order_relaxed ) % limit;
				if ( std::this_thread::get_id() == pool[candidate]->thread.get_id() ) continue; // do not queue to current thread
				picked = candidate;
			}
			if ( picked < 0 ) UF_EXCEPTION("cannot find free worker");

			batches[picked].emplace_back( [task, tracker]() {
				struct Decrementer {
					std::shared_ptr<uf::thread::Thread::Tasks::Tracker> t;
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
		if ( tasks.waits ) uf::thread::wait( tracker );
	}
	return tracker;
}
void uf::thread::wait( std::shared_ptr<uf::thread::Thread::Tasks::Tracker> tracker ) {
	if ( !tracker ) return;
	std::unique_lock<std::mutex> lock(tracker->mutex);
	tracker->cv.wait(lock, [&]{ return tracker->pending.load(std::memory_order_acquire) == 0; });
}

void uf::thread::add( uf::thread::Thread& thread, const uf::thread::Thread::function_t& function ) {
	std::lock_guard<std::mutex> lock(thread.mutex);
	thread.container.emplace_back( function );
}
void uf::thread::queue( const uf::thread::Thread::container_t& functions ) {
	for ( auto& function : functions )
		uf::thread::queue( uf::thread::fetchWorker(), function ); // dispatch tasks across all worker threads
}
void uf::thread::queue( const uf::thread::Thread::function_t& function ) {
	return uf::thread::queue( uf::thread::fetchWorker(), function );
}
void uf::thread::queue( uf::thread::Thread& thread, const uf::thread::Thread::function_t& function ) {
	{
		std::lock_guard<std::mutex> lock(thread.mutex);
		thread.queue.emplace_back( function );
		thread.pending.fetch_add(1);
	}
	thread.conditions.queued.notify_one();
}
void uf::thread::process( uf::thread::Thread& thread ) { if ( !uf::thread::has(thread.name) ) return; // ops
	STATIC_THREAD_LOCAL(uf::thread::Thread::container_t, local_queue);
	STATIC_THREAD_LOCAL(uf::thread::Thread::container_t, local_container);

	// hardcoded cringe
	if ( thread.name == uf::thread::mainThreadName ) {
		if ( thread.queue.empty() ) return;
		std::unique_lock<std::mutex> lock(thread.mutex);
		std::swap( local_queue, thread.queue );
		for ( auto& function : local_queue ) function();
		return;
	}

#if UF_THREAD_METRICS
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
#if UF_THREAD_METRICS
	{	
		std::chrono::duration<float, std::milli> idleTime = std::chrono::high_resolution_clock::now() - idleStart;
		thread.metrics.idleTimeMs.store(idleTime.count(), std::memory_order_relaxed);
	}
	auto activeStart = std::chrono::high_resolution_clock::now();
#endif

	// iterate through queued work
	for ( auto& function : local_queue ) {
	#if UF_EXCEPTIONS
		try {
	#endif
			function();
	#if UF_EXCEPTIONS
		} catch ( std::exception& e ) {
			UF_MSG_ERROR("Thread {} (UID: {}) caught exception: {}", thread.name, thread.uid, e.what());
		}
	#endif
		if ( thread.pending.fetch_sub(1) == 1 ) {
			thread.conditions.finished.notify_all();
		}
	#if UF_THREAD_METRICS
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
	#if UF_EXCEPTIONS
		try {
	#endif
			function();
	#if UF_EXCEPTIONS
		} catch ( std::exception& e ) {
			UF_MSG_ERROR("Thread {} (UID: {}) caught exception: {}", thread.name, thread.uid, e.what());
		}
	#endif
	#if UF_THREAD_METRICS
		++tasksThisFrame;
	#endif
	}

	{
		std::lock_guard<std::mutex> lock(thread.mutex);
		thread.conditions.finished.notify_all();
	}

	// update metrics
#if UF_THREAD_METRICS
	{
		std::chrono::duration<float, std::milli> activeTime = std::chrono::high_resolution_clock::now() - activeStart;
		std::chrono::duration<float, std::milli> frameTime = std::chrono::high_resolution_clock::now() - frameStart;

		thread.metrics.activeTimeMs.store(activeTime.count(), std::memory_order_relaxed);
		thread.metrics.totalFrameTimeMs.store(frameTime.count(), std::memory_order_relaxed);
		thread.metrics.tasksProcessed.store(tasksThisFrame, std::memory_order_relaxed);
	}
#endif
}
void uf::thread::wait( uf::thread::Thread& thread ) {
	std::unique_lock<std::mutex> lock(thread.mutex);
	thread.conditions.finished.wait(lock, [&]{ return thread.pending.load() == 0; });
//	while ( thread.pending.load() > 0 ) std::this_thread::yield();
}

uf::stl::string uf::thread::name( uf::thread::id_t id ) {
	if ( id == uf::thread::mainThreadId ) return uf::thread::mainThreadName;
	for ( auto& [ name, thread ] : threads ) {
		if ( thread->thread.get_id() == id ) return name;
	}
	return "?";
}
const uf::stl::string& uf::thread::name( const uf::thread::Thread& thread ) {
	return thread.name;
}
uf::thread::id_t uf::thread::id( const uf::thread::Thread& thread ) {
	if ( thread.name == uf::thread::mainThreadName ) return uf::thread::mainThreadId;
	return thread.thread.get_id();
}
uf::thread::Thread::id_t uf::thread::uid( const uf::thread::Thread& thread ) {
	return thread.uid;
}
bool uf::thread::running( const uf::thread::Thread& thread ) {
	return thread.running;
}
uf::thread::id_t uf::thread::current_id() {
	return std::this_thread::get_id();
}

void uf::thread::terminate() {
	uf::stl::unordered_map<uf::stl::string, uf::thread::Thread*> local_threads;
	{
		std::unique_lock<std::mutex> lock(::mutex);
		std::swap( local_threads, threads );
	}

	for ( auto& [ key, thread ] : local_threads ) {
		uf::thread::quit( *thread );
		delete thread;
	}
}
uf::thread::Thread& uf::thread::create( const uf::stl::string& name, bool start, bool locks ) {
	if ( name == uf::thread::mainThreadName ) start = false;

	uf::thread::Thread* pointer = NULL;
	{
		std::unique_lock<std::mutex> lock(::mutex);
		threads[name] = (pointer = new uf::thread::Thread);
	}
	uf::thread::Thread& thread = *pointer;

	static auto limit = uf::thread::workers;
	static uf::thread::Thread::id_t uids = 0;
	static uf::thread::Thread::id_t threads = std::thread::hardware_concurrency();

	thread.name = name;
	thread.uid = uids++;
	thread.running = false;
	thread.limiter = uf::thread::limiter;
	thread.affinity = (thread.uid % limit) + 1;

	if ( start ) uf::thread::start( thread );

	return thread;
}
void uf::thread::destroy( uf::thread::Thread& thread ) {
	auto& name = thread.name;
	if ( !uf::thread::has( name ) ) return; // oops

	uf::thread::quit( thread );
	{
		std::unique_lock<std::mutex> lock(::mutex);
		threads.erase( name );
	}
	delete &thread; // shortcut, references from threads should always be from the map anyways
}
bool uf::thread::has( const uf::stl::string& name ) {
	std::unique_lock<std::mutex> lock(::mutex);
	return threads.count( name ) > 0;
}

uf::thread::Thread& uf::thread::get( const uf::stl::string& name ) {
	{
		std::unique_lock<std::mutex> lock(::mutex);
		if ( auto it = threads.find( name ); it != threads.end() ) return *it->second;
	}
	return uf::thread::create(name);
}

#if UF_THREAD_METRICS
uf::stl::unordered_map<uf::stl::string, uf::thread::Thread::Performance::tuple_t> uf::thread::collectStats() {
	uf::stl::unordered_map<uf::stl::string, uf::thread::Thread::Performance::tuple_t> stats;
	// possible mutex issue
	for ( auto& [ key, thread ] : threads ) stats[thread->name] = thread->metrics.collect();
	return stats;
}
#endif
#endif