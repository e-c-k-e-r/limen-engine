#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h> 	// uf::iostream
#include <uf/utils/debug/profile.h>

#include <algorithm>

std::atomic<size_t> uf::Hooks::uids{0};
uf::Hooks uf::hooks;

// hooks are called from several threads while others add and remove, so a name's vector is never modified in place
// a change swaps in a modified copy, call() walks its reference unlocked, removed hooks are flagged
// in place looks safe but use_count() is relaxed: a data race (TSAN)
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& type ) {
	auto entry = std::make_shared<Entry>();
	entry->hook.uid = ++uids;
	entry->hook.type = type;
	entry->hook.callback = callback;
	auto uid = entry->hook.uid;

	std::unique_lock lock( this->m_mutex );
	auto& list = this->m_container[name];
	auto next = list ? std::make_shared<entries_t>( *list ) : std::make_shared<entries_t>();
	next->emplace_back( std::move( entry ) );
	list = std::move( next );
	return uid;
}
void uf::Hooks::removeHook( const uf::Hooks::name_t& name, size_t uid ) {
	std::unique_lock lock( this->m_mutex );
	auto found = this->m_container.find( name );
	if ( found == this->m_container.end() ) return; // subscripting here used to create an entry for every name ever removed
	auto& list = found->second;
	auto it = std::find_if( list->begin(), list->end(), [&]( const std::shared_ptr<Entry>& entry ){ return entry->hook.uid == uid; } );
	if ( it == list->end() ) return;

	(*it)->removed.store( true, std::memory_order_release );
	auto copy = std::make_shared<entries_t>();
	copy->reserve( list->size() - 1 );
	for ( auto& entry : *list ) if ( entry != *it ) copy->emplace_back( entry );
	if ( copy->empty() ) this->m_container.erase( found );
	else list = std::move( copy );
}
void uf::Hooks::mute( const uf::Hooks::name_t& name, size_t uid, bool muted ) {
	std::shared_ptr<Entry> entry; {
		std::shared_lock lock( this->m_mutex );
		auto found = this->m_container.find( name );
		if ( found == this->m_container.end() ) return;
		for ( auto& each : *found->second ) if ( each->hook.uid == uid ) { entry = each; break; }
	}
	if ( !entry ) return;
	entry->muted.store( muted, std::memory_order_release );
	if ( muted || !entry->missed.exchange( false, std::memory_order_acq_rel ) || entry->removed.load( std::memory_order_acquire ) ) return;
	pod::Hook::userdata_t none;
	entry->hook.callback( none );
}
void uf::Hooks::removeHooks() {
	std::unique_lock lock( this->m_mutex );
	for ( auto& [ name, list ] : this->m_container ) for ( auto& entry : *list ) entry->removed.store( true, std::memory_order_release );
	this->m_container.clear();
}
uf::Hooks::return_t uf::Hooks::call( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload ) {
	static char profileKey; static const bool profileNamed = ( uf::profile::behaviorName( &profileKey, "hooks: call (every name, nested included)" ), true );
	const uint64_t profileStart = uf::profile::enabled ? uf::profile::now() : 0;
	struct Profile { const uint64_t start; ~Profile() { if ( start ) uf::profile::behavior( &profileKey, uf::profile::now() - start ); } } profile{ profileStart };
	std::shared_ptr<entries_t> list; {
		std::shared_lock lock( this->m_mutex );
		auto found = this->m_container.find( name );
		if ( found == this->m_container.end() ) return {}; // entity hooks are named with a fresh uid, so the subscript leaked a node per entity ever called
		list = found->second;
	}
	uf::stl::vector<pod::Hook::userdata_t> results;
	results.reserve( list->size() );
	for ( auto& entry : *list ) {
		if ( entry->removed.load( std::memory_order_acquire ) ) continue;
		auto& hook = entry->hook;
		if ( payload.size() != hook.type.size /*&& hook.type.size > 0*/ ) continue;
		// out of the scene: a notification is said again as it comes back, anything else it never hears
		if ( entry->muted.load( std::memory_order_acquire ) ) { if ( payload.size() == 0 ) entry->missed.store( true, std::memory_order_release ); continue; }

		pod::Hook::userdata_t& unconst_payload = const_cast<pod::Hook::userdata_t&>(payload);
		pod::Hook::userdata_t hookResult = hook.callback(unconst_payload);
		auto& returnResult = results.emplace_back();
		returnResult.move( hookResult );
	}

	if ( callObserver ) callObserver( name, payload );

	return results;
}

// specialization: void function
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const std::function<void()>& callback ) {
	return addHook( name, [=]( const pod::Hook::userdata_t& userdata ){
		callback();
		pod::Hook::userdata_t ret;
		return ret;
	});
}

bool uf::Hooks::exists( const uf::Hooks::name_t& name ) {
	std::shared_lock lock( this->m_mutex );
	return this->m_container.count(name) > 0;
}
