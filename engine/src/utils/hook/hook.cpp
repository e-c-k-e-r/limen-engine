#include <limen/utils/hook/hook.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/debug/profile.h>
#include <limen/engine/property/property.h>

#include <algorithm>
#include <mutex>

namespace {
	struct Entry {
		limen::hook::Hook hook;
		std::atomic<bool> removed{ false };
		// muted: skipped by call(), its entity is out of the scene; missed: a notification (a call that says nothing) skipped meanwhile
		std::atomic<bool> muted{ false }, missed{ false };
	};
	typedef limen::stl::vector<std::shared_ptr<Entry>> entries_t;
	struct Name {
		std::shared_ptr<entries_t> entries;
		pod::Hook::Payload payload;
		bool declared = false; // its payload is kept while it has no hooks
	};
	typedef limen::stl::unordered_map<limen::hook::name_t, Name> container_t;

	// the module's state: one registry, kept out of the header
	struct Registry {
		std::atomic<size_t> uids{ 0 };
		container_t container;
		mutable std::shared_mutex mutex;
		std::function<void(const limen::hook::name_t&, const pod::Hook::userdata_t&)> callObserver;
	};
	Registry& registry() { static auto* instance = new Registry; return *instance; }

	// described payload types by hash: a map's nodes stay where they are, so what describe returns does
	struct Descriptions { std::shared_mutex mutex; limen::stl::unordered_map<LIMEN_USERDATA_CTTI_TYPE, pod::Hook::Described> types; };
	Descriptions& descriptions() { static auto* instance = new Descriptions; return *instance; }

	// a name's payload set by a hook or a declaration; false (said) when it has another
	bool typed( Name& name, size_t hash, const pod::Hook::Type& type ) {
		auto& payload = name.payload;
		if ( !payload.known ) {
			payload.known = true;
			payload.type = type;
			payload.described = type.none() ? nullptr : limen::hook::described( type.hash );
			return true;
		}
		if ( payload.type.same( type ) ) return true;
		LIMEN_MSG_ERROR( "hook {}: a hook of {} refused, its hooks take {}", hash, limen::hook::nameOf( type ), limen::hook::nameOf( payload.type ) );
		return false;
	}
}

limen::stl::string limen::hook::nameOf( const pod::Hook::Type& type ) {
	if ( type.any ) return "any";
	if ( type.none() ) return "nothing";
	limen::stl::string name = limen::userdata::getTrait( type.hash ).name;
	if ( name.empty() ) return FMT_FORMAT( "type {}", (size_t) type.hash );
	constexpr limen::stl::string_view WITH = "[with T = "; // (CTTI's name of a type)
	if ( name.starts_with( WITH ) ) name = name.substr( WITH.size() );
	if ( name.ends_with( "]" ) ) name.pop_back();
	return name;
}
limen::stl::string limen::hook::fromJson( const limen::hook::name_t& name, const ext::json::Value& json, pod::Hook::userdata_t& out ) {
	const auto expects = limen::hook::payloadOf( name );
	const bool nothing = json.is_null() || ( json.is_object() && json.empty() );
	if ( !expects.known ) return nothing ? "" : "none of its hooks says what it takes";
	if ( expects.type.none() ) return nothing ? "" : "it takes no payload";
	if ( !expects.described ) return FMT_FORMAT( "its payload, {}, has no property table (C++'s only)", nameOf( expects.type ) );
	if ( !nothing && !json.is_object() ) return "its payload is an object";
	const auto& table = *expects.described->properties;
	if ( !nothing ) { // what no property reads, refused: what is left once each one's path is taken out
		ext::json::Value left = json;
		for ( const auto& property : table.properties ) {
			limen::property::erase( left, property.name );
			for ( const auto& older : property.formerly ) limen::property::erase( left, older );
		}
		if ( left.is_object() && !left.empty() ) {
			limen::stl::string keys;
			for ( const auto& [ key, value ] : ( (const ext::json::base_value&) left ).items() ) keys += ( keys.empty() ? "" : ", " ) + key;
			return FMT_FORMAT( "{} {} none of its properties ({})", keys, keys.find( ',' ) == limen::stl::string::npos ? "is" : "are", table.name );
		}
	}
	out = expects.described->make();
	limen::property::load( table, out.data().data, json );
	return "";
}
bool limen::hook::toJson( const pod::Hook::userdata_t& payload, ext::json::Value& json ) {
	const auto* described = payload.size() > 0 ? limen::hook::described( payload.type() ) : nullptr;
	if ( !described ) return false;
	limen::property::save( *described->properties, payload.data().data, json, true );
	return true;
}

const pod::Hook::Described* limen::hook::described( LIMEN_USERDATA_CTTI_TYPE hash ) {
	auto& registry = ::descriptions();
	std::shared_lock lock( registry.mutex );
	auto it = registry.types.find( hash );
	return it == registry.types.end() ? nullptr : &it->second;
}
const pod::Hook::Described* limen::hook::describe( LIMEN_USERDATA_CTTI_TYPE hash, const pod::Hook::Described& described ) {
	auto& registry = ::descriptions();
	std::unique_lock lock( registry.mutex );
	return &registry.types.emplace( hash, described ).first->second; // a library's second registration of a type: the first
}

// hooks are called from several threads while others add and remove, so a name's vector is never modified in place
// a change swaps in a modified copy, call() walks its reference unlocked, removed hooks are flagged
// in place looks safe but use_count() is relaxed: a data race (TSAN)
size_t limen::hook::add( const limen::hook::name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& type ) {
	auto entry = std::make_shared<Entry>();
	entry->hook.uid = ++registry().uids;
	entry->hook.type = type;
	entry->hook.callback = callback;
	auto uid = entry->hook.uid;

	auto& reg = registry();
	std::unique_lock lock( reg.mutex );
	auto& node = reg.container[name];
	if ( !type.any && !::typed( node, name, type ) ) {
		if ( ( !node.entries || node.entries->empty() ) && !node.declared ) reg.container.erase( name );
		return 0;
	}
	auto next = node.entries ? std::make_shared<entries_t>( *node.entries ) : std::make_shared<entries_t>();
	next->emplace_back( std::move( entry ) );
	node.entries = std::move( next );
	return uid;
}
bool limen::hook::declare( const limen::hook::name_t& name, const pod::Hook::Type& type ) {
	auto& reg = registry();
	std::unique_lock lock( reg.mutex );
	auto& node = reg.container[name];
	if ( !::typed( node, name, type ) ) return false;
	node.declared = true;
	return true;
}
pod::Hook::Payload limen::hook::payloadOf( const limen::hook::name_t& name ) {
	auto& reg = registry();
	std::shared_lock lock( reg.mutex );
	auto found = reg.container.find( name );
	return found == reg.container.end() ? pod::Hook::Payload{} : found->second.payload;
}
void limen::hook::remove( const limen::hook::name_t& name, size_t uid ) {
	auto& reg = registry();
	std::unique_lock lock( reg.mutex );
	auto found = reg.container.find( name );
	if ( found == reg.container.end() || !found->second.entries ) return; // subscripting here used to create an entry for every name ever removed
	auto& list = found->second.entries;
	auto it = std::find_if( list->begin(), list->end(), [&]( const std::shared_ptr<Entry>& entry ){ return entry->hook.uid == uid; } );
	if ( it == list->end() ) return;

	(*it)->removed.store( true, std::memory_order_release );
	auto copy = std::make_shared<entries_t>();
	copy->reserve( list->size() - 1 );
	for ( auto& entry : *list ) if ( entry != *it ) copy->emplace_back( entry );
	// its payload type goes with its last hook, unless declared
	if ( copy->empty() && !found->second.declared ) reg.container.erase( found );
	else list = std::move( copy );
}
void limen::hook::mute( const limen::hook::name_t& name, size_t uid, bool muted ) {
	std::shared_ptr<Entry> entry; {
		auto& reg = registry();
		std::shared_lock lock( reg.mutex );
		auto found = reg.container.find( name );
		if ( found == reg.container.end() || !found->second.entries ) return;
		for ( auto& each : *found->second.entries ) if ( each->hook.uid == uid ) { entry = each; break; }
	}
	if ( !entry ) return;
	entry->muted.store( muted, std::memory_order_release );
	if ( muted || !entry->missed.exchange( false, std::memory_order_acq_rel ) || entry->removed.load( std::memory_order_acquire ) ) return;
	pod::Hook::userdata_t none;
	entry->hook.callback( none );
}
void limen::hook::removeAll() {
	auto& reg = registry();
	std::unique_lock lock( reg.mutex );
	for ( auto& [ name, node ] : reg.container ) if ( node.entries ) for ( auto& entry : *node.entries ) entry->removed.store( true, std::memory_order_release );
	reg.container.clear();
}
limen::hook::return_t limen::hook::call( const limen::hook::name_t& name, const pod::Hook::userdata_t& payload ) {
	static char profileKey; static const bool profileNamed = ( limen::profile::behaviorName( &profileKey, "hooks: call (every name, nested included)" ), true );
	const uint64_t profileStart = limen::profile::enabled ? limen::profile::now() : 0;
	struct Profile { const uint64_t start; ~Profile() { if ( start ) limen::profile::behavior( &profileKey, limen::profile::now() - start ); } } profile{ profileStart };
	std::shared_ptr<entries_t> list;
	pod::Hook::Payload expects; {
		auto& reg = registry();
		std::shared_lock lock( reg.mutex );
		auto found = reg.container.find( name );
		if ( found == reg.container.end() ) return {}; // entity hooks are named with a fresh uid, so the subscript leaked a node per entity ever called
		list = found->second.entries;
		expects = found->second.payload;
	}
	const pod::Hook::Type given{ payload.size() > 0 ? payload.type() : LIMEN_USERDATA_CTTI(void), payload.size() };
	if ( !given.none() && expects.known && !expects.type.same( given ) ) {
		LIMEN_MSG_ERROR( "hook {}: a call with {} refused, its hooks take {}", (size_t) name, nameOf( given ), nameOf( expects.type ) );
		return {};
	}
	if ( !list || list->empty() ) return {};
	limen::stl::vector<pod::Hook::userdata_t> results;
	results.reserve( list->size() );
	for ( auto& entry : *list ) {
		if ( entry->removed.load( std::memory_order_acquire ) ) continue;
		auto& hook = entry->hook;
		if ( !hook.type.any && !hook.type.same( given ) ) continue;
		// out of the scene: a notification is said again as it comes back, anything else it never hears
		if ( entry->muted.load( std::memory_order_acquire ) ) { if ( given.none() ) entry->missed.store( true, std::memory_order_release ); continue; }

		pod::Hook::userdata_t& unconst_payload = const_cast<pod::Hook::userdata_t&>(payload);
		pod::Hook::userdata_t hookResult = hook.callback(unconst_payload);
		auto& returnResult = results.emplace_back();
		returnResult.move( hookResult );
	}

	if ( registry().callObserver ) registry().callObserver( name, payload );

	return results;
}

// specialization: void function
size_t limen::hook::add( const limen::hook::name_t& name, const std::function<void()>& callback ) {
	return limen::hook::add( name, [=]( const pod::Hook::userdata_t& ){
		callback();
		pod::Hook::userdata_t ret;
		return ret;
	}, pod::Hook::Type{} );
}

bool limen::hook::exists( const limen::hook::name_t& name ) {
	auto& reg = registry();
	std::shared_lock lock( reg.mutex );
	auto found = reg.container.find( name );
	return found != reg.container.end() && found->second.entries && !found->second.entries->empty();
}

void limen::hook::observe( std::function<void(const limen::hook::name_t&, const pod::Hook::userdata_t&)> callback ) {
	registry().callObserver = std::move( callback );
}
