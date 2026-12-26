#include <limen/utils/init/init.h>
#include <limen/utils/io/fmt.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace {
	struct CoreEntry {
		limen::init::Phase phase;
		uint64_t order;
		std::function<void()> install;
		std::function<void()> undo;
		bool installed = false;
		uint64_t owner = 0;
	};
	struct State {
		std::mutex mutex;
		uint64_t nextCoreId = 1;
		uint64_t nextServiceId = 1;
		uint64_t nextOrder = 1;
		uint64_t claimed = 0;
		bool ran = false;
		bool exiting = false; // the process is ending: what static registrations undo is being destroyed with them
		std::map<uint64_t, CoreEntry> core;
		std::map<uint64_t, std::unique_ptr<limen::init::Service>> services;
	};
	State& state() {
		static auto* instance = new State; // never destroyed: static registrations outlive main
		return *instance;
	}

	// the service a registration of which runs now: set around each install and undo of a service's entries
	thread_local uint64_t running = 0;
	struct Running {
		uint64_t previous;
		explicit Running( uint64_t id ) : previous( running ) { running = id; }
		~Running() { running = previous; }
	};

	// drops a core registration; after run it calls its undo (if one was given), outside the lock, as its owner (a module's closing: its
	// registries take out its own). not as the process ends: the registries go with the statics, in no order
	void dropCore( uint64_t id ) {
		if ( !id ) return;
		std::function<void()> undo;
		uint64_t owner = 0;
		{
			State& st = state();
			std::lock_guard<std::mutex> lock( st.mutex );
			auto it = st.core.find( id );
			if ( it != st.core.end() ) {
				if ( it->second.installed && !st.exiting ) undo = std::move( it->second.undo ), owner = it->second.owner;
				st.core.erase( it );
			}
		}
		if ( !undo ) return;
		::Running scope( owner );
		undo();
	}

	uint64_t addCore( limen::init::Phase phase, std::function<void()> install, std::function<void()> undo ) {
		if ( !install ) return 0;
		State& st = state();
		uint64_t id = 0;
		bool immediate = false;
		{
			std::lock_guard<std::mutex> lock( st.mutex );
			id = st.nextCoreId++;
			immediate = st.ran;
			st.core[id] = CoreEntry{ phase, st.nextOrder++, std::move( install ), std::move( undo ), false, st.claimed };
		}
		if ( immediate ) {
			std::function<void()> fn;
			uint64_t owner = 0;
			{
				std::lock_guard<std::mutex> lock( st.mutex );
				auto it = st.core.find( id );
				if ( it != st.core.end() ) fn = it->second.install, owner = it->second.owner;
			}
			// a module's, as it opens: what it registers is its own (current() is its claim: an addon's loaders, readers and mounts say whose they are)
			if ( fn && owner ) { ::Running scope( owner ); fn(); }
			else if ( fn ) fn();
			std::lock_guard<std::mutex> lock( st.mutex );
			auto it = st.core.find( id );
			if ( it != st.core.end() ) it->second.installed = true;
		}
		return id;
	}
}

limen::init::Registration::Registration( std::function<void()> install, limen::init::Phase phase ) {
	this->m_id = ::addCore( phase, std::move( install ), {} );
}
limen::init::Registration::Registration( std::function<void()> install, std::function<void()> undo, limen::init::Phase phase ) {
	this->m_id = ::addCore( phase, std::move( install ), std::move( undo ) );
}
limen::init::Registration::Registration( limen::init::Registration&& other ) noexcept : m_id( other.m_id ) {
	other.m_id = 0;
}
limen::init::Registration& limen::init::Registration::operator=( limen::init::Registration&& other ) noexcept {
	if ( this == &other ) return *this;
	::dropCore( this->m_id );
	this->m_id = other.m_id;
	other.m_id = 0;
	return *this;
}
limen::init::Registration::~Registration() {
	::dropCore( this->m_id );
}

limen::init::Service::Service( const limen::stl::string& name, limen::init::Phase phase ) : m_name( name ), m_phase( phase ) {}
limen::init::Service::Service( limen::init::Service&& other ) noexcept
	: m_name( std::move( other.m_name ) ), m_phase( other.m_phase ), m_entries( std::move( other.m_entries ) ), m_enabled( other.m_enabled ), m_order( other.m_order ) {
	other.m_entries.clear();
	other.m_enabled = true;
	other.m_order = 0;
}
limen::init::Service& limen::init::Service::operator=( limen::init::Service&& other ) noexcept {
	if ( this == &other ) return *this;
	this->m_name = std::move( other.m_name );
	this->m_phase = other.m_phase;
	this->m_entries = std::move( other.m_entries );
	this->m_enabled = other.m_enabled;
	this->m_order = other.m_order;
	other.m_entries.clear();
	other.m_enabled = true;
	other.m_order = 0;
	return *this;
}
limen::init::Service::~Service() = default;
void limen::init::Service::add( std::function<void()> install ) {
	this->m_entries.push_back( Entry{ std::move( install ), {}, false } );
}
void limen::init::Service::add( std::function<void()> install, std::function<void()> undo ) {
	this->m_entries.push_back( Entry{ std::move( install ), std::move( undo ), false } );
}

limen::init::Handle limen::init::install( limen::init::Service&& service ) {
	State& st = ::state();
	uint64_t id = 0;
	std::vector<size_t> installNow;
	{
		std::lock_guard<std::mutex> lock( st.mutex );
		if ( !service.m_name.empty() ) {
			for ( const auto& [ otherId, other ] : st.services ) {
				if ( other->m_name == service.m_name ) {
					LIMEN_MSG_ERROR( "init: service {} is already installed", service.m_name );
					return {};
				}
			}
		}
		id = st.nextServiceId++;
		service.m_order = st.nextOrder++;
		auto owned = std::make_unique<limen::init::Service>( std::move( service ) );
		limen::init::Service* stored = owned.get();
		st.services[id] = std::move( owned );
		if ( st.ran && stored->m_enabled ) {
			for ( size_t i = 0; i < stored->m_entries.size(); ++i ) if ( !stored->m_entries[i].installed && stored->m_entries[i].install ) installNow.push_back( i );
		}
	}
	for ( size_t i : installNow ) {
		std::function<void()> install;
		{
			std::lock_guard<std::mutex> lock( st.mutex );
			auto it = st.services.find( id );
			if ( it == st.services.end() || i >= it->second->m_entries.size() ) continue;
			install = it->second->m_entries[i].install;
		}
		if ( install ) { ::Running scope( id ); install(); }
		std::lock_guard<std::mutex> lock( st.mutex );
		auto it = st.services.find( id );
		if ( it != st.services.end() && i < it->second->m_entries.size() ) it->second->m_entries[i].installed = true;
	}
	return { id };
}

bool limen::init::enable( limen::init::Handle handle ) {
	if ( !handle.valid() ) return false;
	State& st = ::state();
	std::vector<std::function<void()>> installs;
	std::vector<size_t> indices;
	{
		std::lock_guard<std::mutex> lock( st.mutex );
		auto it = st.services.find( handle.id );
		if ( it == st.services.end() ) return false;
		limen::init::Service& service = *it->second;
		if ( !service.m_enabled ) service.m_enabled = true;
		if ( st.ran ) {
			for ( size_t i = 0; i < service.m_entries.size(); ++i ) {
				if ( !service.m_entries[i].installed && service.m_entries[i].install ) {
					installs.push_back( service.m_entries[i].install );
					indices.push_back( i );
				}
			}
		}
	}
	for ( size_t n = 0; n < installs.size(); ++n ) {
		if ( installs[n] ) { ::Running scope( handle.id ); installs[n](); }
		std::lock_guard<std::mutex> lock( st.mutex );
		auto it = st.services.find( handle.id );
		if ( it != st.services.end() && indices[n] < it->second->m_entries.size() && it->second->m_enabled ) it->second->m_entries[indices[n]].installed = true;
	}
	return true;
}

bool limen::init::disable( limen::init::Handle handle ) {
	if ( !handle.valid() ) return false;
	State& st = ::state();
	std::vector<std::function<void()>> undos;
	{
		std::lock_guard<std::mutex> lock( st.mutex );
		auto it = st.services.find( handle.id );
		if ( it == st.services.end() ) return false;
		limen::init::Service& service = *it->second;
		service.m_enabled = false;
		for ( auto& entry : service.m_entries ) {
			if ( !entry.installed ) continue;
			entry.installed = false;
			if ( entry.undo ) undos.push_back( entry.undo );
		}
	}
	::Running scope( handle.id );
	for ( auto& undo : undos ) if ( undo ) undo();
	return true;
}

bool limen::init::remove( limen::init::Handle handle ) {
	if ( !handle.valid() ) return false;
	if ( !limen::init::disable( handle ) ) return false;
	State& st = ::state();
	std::lock_guard<std::mutex> lock( st.mutex );
	return st.services.erase( handle.id ) > 0;
}

void limen::init::run() {
	State& st = ::state();
	struct Job {
		limen::init::Phase phase;
		uint64_t order;
		size_t index;
		bool core;
		uint64_t id;
		uint64_t serviceId;
		std::function<void()> install;
	};
	std::vector<Job> jobs;
	{
		std::lock_guard<std::mutex> lock( st.mutex );
		if ( st.ran ) return;
		st.ran = true;
		// set before the statics made until now are destroyed (atexit runs in reverse), after those made later: a module opened since
		// closes with the registries it undoes from still there
		std::atexit( []{
			State& ending = ::state();
			std::lock_guard<std::mutex> lock( ending.mutex );
			ending.exiting = true;
		} );
		for ( const auto& [ id, entry ] : st.core ) {
			if ( entry.installed || !entry.install ) continue;
			jobs.push_back( Job{ entry.phase, entry.order, 0, true, id, 0, entry.install } );
		}
		for ( const auto& [ serviceId, service ] : st.services ) {
			if ( !service->m_enabled ) continue;
			for ( size_t i = 0; i < service->m_entries.size(); ++i ) {
				const auto& entry = service->m_entries[i];
				if ( entry.installed || !entry.install ) continue;
				jobs.push_back( Job{ service->m_phase, service->m_order, i, false, 0, serviceId, entry.install } );
			}
		}
		std::stable_sort( jobs.begin(), jobs.end(), []( const Job& a, const Job& b ) {
			if ( a.phase != b.phase ) return (uint8_t) a.phase < (uint8_t) b.phase;
			if ( a.order != b.order ) return a.order < b.order;
			return a.index < b.index;
		} );
	}
	for ( auto& job : jobs ) {
		if ( job.install ) { ::Running scope( job.serviceId ); job.install(); }
		std::lock_guard<std::mutex> lock( st.mutex );
		if ( job.core ) {
			auto it = st.core.find( job.id );
			if ( it != st.core.end() ) it->second.installed = true;
		} else {
			auto it = st.services.find( job.serviceId );
			if ( it != st.services.end() && job.index < it->second->m_entries.size() && it->second->m_enabled ) {
				it->second->m_entries[job.index].installed = true;
			}
		}
	}
}

limen::init::Handle limen::init::current() { return { ::running }; }
void limen::init::claim( uint64_t owner ) {
	State& st = ::state();
	std::lock_guard<std::mutex> lock( st.mutex );
	st.claimed = owner;
}
size_t limen::init::permanent( uint64_t owner ) {
	if ( !owner ) return 0;
	State& st = ::state();
	std::lock_guard<std::mutex> lock( st.mutex );
	size_t count = 0;
	for ( const auto& [ id, entry ] : st.core ) if ( entry.owner == owner && entry.installed && !entry.undo ) ++count;
	return count;
}
