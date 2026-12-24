#include <limen/utils/thread/thread.h>

#if LIMEN_USE_KOS_THREAD
struct KOSLock {
	mutex_t* m;
	KOSLock(mutex_t& mutex) : m(&mutex) { mutex_lock(m); }
	~KOSLock() { mutex_unlock(m); }
};

#define LOCK_MUTEX(m) KOSLock lock_##__LINE__(m)

namespace {
	limen::stl::unordered_map<limen::stl::string, limen::thread::Thread*> threads;
}
float limen::thread::limiter = 1.0f / 120.0f;
uint32_t limen::thread::workers = 1;
limen::thread::id_t limen::thread::mainThreadId = nullptr;
bool limen::thread::async = false;

namespace {
	mutex_t global_mutex = MUTEX_INITIALIZER;
}

static void* kos_thread_bootstrap(void* arg) {
	limen::thread::Thread* t = static_cast<limen::thread::Thread*>(arg);
	limen::thread::tick(*t);
	return nullptr;
}

void limen::thread::start( limen::thread::Thread& thread ) { if ( thread.running ) return;
	thread.running = true;
	thread.thread = thd_create(0, kos_thread_bootstrap, &thread);
	if ( thread.thread ) {
		if (!thread.name.empty()) {
			thd_set_label(thread.thread, thread.name.c_str());
		}

		if (thread.name != limen::thread::mainThreadName) {
			thd_set_prio(thread.thread, PRIO_DEFAULT);
		}
	}
}

void limen::thread::quit( limen::thread::Thread& thread ) { if ( !thread.running ) return;
	{
		LOCK_MUTEX(thread.mutex);
		thread.running = false;
	}
	cond_broadcast(&thread.conditions.queued);
	if ( thread.thread ) {
		thd_join(thread.thread, nullptr);
		thread.thread = nullptr;
	}
}

void limen::thread::tick( limen::thread::Thread& thread ) {
	thread.timer.start();
	while ( thread.running ) {
		limen::thread::process( thread );
	}
}

limen::thread::Thread& limen::thread::fetchWorker( const limen::stl::string& name ) {
	static volatile int current = 0;
	int limit = limen::thread::workers;
	int tries = 0;

	while ( tries++ < limit ) {
		int val = __atomic_fetch_add(&current, 1, __ATOMIC_RELAXED);
		auto workerName = FMT_FORMAT("{} {}", name, val % limit);
		auto& pod = limen::thread::get( workerName );
		if ( thd_get_current() == pod.thread ) continue;
		return pod;
	}
	// every worker is this thread (the only one, asked from it): its own queue, run after what it runs now
	return limen::thread::get( FMT_FORMAT("{} {}", name, __atomic_fetch_add(&current, 1, __ATOMIC_RELAXED) % ( limit > 0 ? limit : 1 )) );
}

uint32_t limen::thread::available( const limen::stl::string& name ) {
	uint32_t count = 0;
	for ( uint32_t i = 0; i < limen::thread::workers; ++i ) if ( thd_get_current() != limen::thread::get( FMT_FORMAT("{} {}", name, i) ).thread ) ++count;
	return count;
}

limen::thread::Thread::Tasks limen::thread::schedule( bool async, bool wait ) {
	// to-do: check if const char* overload works again
	return schedule( limen::stl::string( async ? limen::thread::asyncThreadName : limen::thread::mainThreadName ), wait );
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

	__atomic_store_n(&tracker->pending, tasks.container.size(), __ATOMIC_RELEASE);

	if ( tasks.name == limen::thread::mainThreadName ) {
		for ( auto& task : tasks.container ) task();
		tasks.container.clear();
		__atomic_store_n(&tracker->pending, 0, __ATOMIC_RELEASE);
	} else {
		for ( auto& task : tasks.container ) {
			auto& worker = limen::thread::fetchWorker( tasks.name );
			if ( thd_get_current() == worker.thread ) {
				// no worker but this thread: run here, as a task queued to itself would wait on itself
				task();
				if ( __atomic_sub_fetch(&tracker->pending, 1, __ATOMIC_RELEASE) == 0 ) { mutex_lock(&tracker->mutex); cond_broadcast(&tracker->cv); mutex_unlock(&tracker->mutex); }
				continue;
			}

			limen::thread::queue( worker, [task, tracker]() {
				struct Decrementer {
					std::shared_ptr<limen::thread::Thread::Tasks::Tracker> t;
					~Decrementer() {
						if ( __atomic_sub_fetch(&t->pending, 1, __ATOMIC_RELEASE) == 0 ) {
							mutex_lock(&t->mutex);
							cond_broadcast(&t->cv);
							mutex_unlock(&t->mutex);
						}
					}
				} dec{ tracker };

				task();
			});
		}
		tasks.container.clear();
		if ( tasks.waits ) limen::thread::wait( tracker );
	}
	return tracker;
}

void limen::thread::wait( std::shared_ptr<limen::thread::Thread::Tasks::Tracker> tracker ) {
	if ( !tracker ) return;
	mutex_lock(&tracker->mutex);
	while (__atomic_load_n(&tracker->pending, __ATOMIC_ACQUIRE) > 0) {
		cond_wait(&tracker->cv, &tracker->mutex);
	}
	mutex_unlock(&tracker->mutex);
}

void limen::thread::add( limen::thread::Thread& thread, const limen::thread::Thread::function_t& function ) {
	LOCK_MUTEX(thread.mutex);
	thread.container.emplace_back( function );
}

void limen::thread::queue( const limen::thread::Thread::container_t& functions ) {
	for ( auto& function : functions )
		limen::thread::queue( limen::thread::fetchWorker(), function );
}

void limen::thread::queue( const limen::thread::Thread::function_t& function ) {
	return limen::thread::queue( limen::thread::fetchWorker(), function );
}

void limen::thread::queue( limen::thread::Thread& thread, const limen::thread::Thread::function_t& function ) {
	{
		LOCK_MUTEX(thread.mutex);
		thread.queue.emplace_back( function );
		__atomic_add_fetch(&thread.pending, 1, __ATOMIC_SEQ_CST);
	}
	cond_signal(&thread.conditions.queued);
}

void limen::thread::process( limen::thread::Thread& thread ) { if ( !limen::thread::has(thread.name) ) return;
	STATIC_THREAD_LOCAL(limen::thread::Thread::container_t, local_queue);
	STATIC_THREAD_LOCAL(limen::thread::Thread::container_t, local_container);

	if ( thread.name == limen::thread::mainThreadName ) {
		if ( thread.queue.empty() ) return;
		mutex_lock(&thread.mutex);
		std::swap( local_queue, thread.queue );
		mutex_unlock(&thread.mutex);
		for ( auto& function : local_queue ) function();
		return;
	}

	if ( thread.limiter > 0 ) {
		long long sleep_ms = (thread.limiter * 1000.0f) - thread.timer.elapsed().asMilliseconds();
		if ( sleep_ms > 0 ) {
		//	thd_pass();
			thd_sleep(sleep_ms);
		}
		thread.timer.reset();
	}

	{
		mutex_lock(&thread.mutex);
		if ( thread.limiter <= 0 ) {
			while (thread.queue.empty() && thread.container.empty() && thread.running) {
				cond_wait(&thread.conditions.queued, &thread.mutex);
			}
		}

		if ( !thread.running ) {
			mutex_unlock(&thread.mutex);
			return;
		}
		std::swap( local_queue, thread.queue );
		mutex_unlock(&thread.mutex);
	}

	// iterate through queued work
	for ( auto& function : local_queue ) {
		function();
		if ( __atomic_sub_fetch(&thread.pending, 1, __ATOMIC_SEQ_CST) == 0 ) {
			mutex_lock(&thread.mutex);
			cond_broadcast(&thread.conditions.finished);
			mutex_unlock(&thread.mutex);
		}
	}

	// buffer persistent work
	{
		LOCK_MUTEX(thread.mutex);
		local_container = thread.container;
	}

	// iterate through persistent work
	for ( auto& function : local_container ) {
		function();
	}

	{
		LOCK_MUTEX(thread.mutex);
		cond_broadcast(&thread.conditions.finished);
	}
}

void limen::thread::wait( limen::thread::Thread& thread ) {
	mutex_lock(&thread.mutex);
	while (__atomic_load_n(&thread.pending, __ATOMIC_ACQUIRE) > 0) {
		cond_wait(&thread.conditions.finished, &thread.mutex);
	}
	mutex_unlock(&thread.mutex);
}

limen::stl::string limen::thread::name( id_t id ) {
	if ( id == limen::thread::mainThreadId ) return limen::thread::mainThreadName;
	for ( auto& [ name, thread ] : threads ) {
		if ( thread->thread == id ) return name;
	}
	return "?";
}

const limen::stl::string& limen::thread::name( const limen::thread::Thread& thread ) {
	return thread.name;
}

limen::thread::id_t limen::thread::id( const limen::thread::Thread& thread ) {
	if ( thread.name == limen::thread::mainThreadName ) return limen::thread::mainThreadId;
	return thread.thread;
}

limen::thread::Thread::id_t limen::thread::uid( const limen::thread::Thread& thread ) {
	return thread.uid;
}

bool limen::thread::running( const limen::thread::Thread& thread ) {
	return thread.running;
}

void limen::thread::terminate() {
	limen::stl::unordered_map<limen::stl::string, limen::thread::Thread*> local_threads;
	{
		LOCK_MUTEX(::global_mutex);
		std::swap( local_threads, threads );
	}

	for ( auto& [ key, thread ] : local_threads ) {
		limen::thread::quit( *thread );
		mutex_destroy(&thread->mutex);
		cond_destroy(&thread->conditions.queued);
		cond_destroy(&thread->conditions.finished);
		delete thread;
	}
}

limen::thread::Thread& limen::thread::create( const limen::stl::string& name, bool start, bool locks ) {
	if ( !limen::thread::mainThreadId ) {
		limen::thread::mainThreadId = thd_get_current();
	}

	if ( name == limen::thread::mainThreadName ) start = false;

	limen::thread::Thread* pointer = NULL;
	{
		LOCK_MUTEX(::global_mutex);
		threads[name] = (pointer = new limen::thread::Thread);
	}
	limen::thread::Thread& thread = *pointer;

	static auto limit = limen::thread::workers;
	static limen::thread::Thread::id_t uids = 0;

	mutex_init(&thread.mutex, MUTEX_TYPE_NORMAL);
	cond_init(&thread.conditions.queued);
	cond_init(&thread.conditions.finished);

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
		LOCK_MUTEX(::global_mutex);
		threads.erase( name );
	}
	delete &thread; // shortcut, references from threads should always be from the map anyways
}
bool limen::thread::has( const limen::stl::string& name ) {
	LOCK_MUTEX(::global_mutex);
	return threads.count( name ) > 0;
}

limen::thread::Thread& limen::thread::get( const limen::stl::string& name ) {
	if ( !limen::thread::has(name) ) return limen::thread::create(name);
	return *threads[name];
}

limen::thread::id_t limen::thread::current_id() {
	return thd_get_current();
}

#endif