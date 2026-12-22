#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h> 	// uf::iostream
#include <uf/utils/io/fmt.h>
#include <uf/utils/debug/profile.h>
#include <uf/engine/property/property.h>

#include <algorithm>
#include <mutex>

std::atomic<size_t> uf::Hooks::uids{0};
uf::Hooks uf::hooks;

namespace {
	// described payload types by hash: a map's nodes stay where they are, so what describe returns does
	struct Descriptions { std::shared_mutex mutex; uf::stl::unordered_map<UF_USERDATA_CTTI_TYPE, pod::Hook::Described> types; };
	Descriptions& descriptions() { static auto* instance = new Descriptions; return *instance; }

	// a name's payload set by a hook or a declaration; false (said) when it has another
	bool typed( uf::Hooks::Name& name, size_t hash, const pod::Hook::Type& type ) {
		auto& payload = name.payload;
		if ( !payload.known ) {
			payload.known = true;
			payload.type = type;
			payload.described = type.none() ? nullptr : uf::Hooks::described( type.hash );
			return true;
		}
		if ( payload.type.same( type ) ) return true;
		UF_MSG_ERROR( "hook {}: a hook of {} refused, its hooks take {}", hash, uf::Hooks::nameOf( type ), uf::Hooks::nameOf( payload.type ) );
		return false;
	}
}

uf::stl::string uf::Hooks::nameOf( const pod::Hook::Type& type ) {
	if ( type.any ) return "any";
	if ( type.none() ) return "nothing";
	uf::stl::string name = uf::userdata::getTrait( type.hash ).name;
	if ( name.empty() ) return FMT_FORMAT( "type {}", (size_t) type.hash );
	constexpr uf::stl::string_view WITH = "[with T = "; // (CTTI's name of a type)
	if ( name.starts_with( WITH ) ) name = name.substr( WITH.size() );
	if ( name.ends_with( "]" ) ) name.pop_back();
	return name;
}
uf::stl::string uf::Hooks::fromJson( const uf::Hooks::name_t& name, const ext::json::Value& json, pod::Hook::userdata_t& out ) const {
	const auto expects = this->payloadOf( name );
	const bool nothing = json.is_null() || ( json.is_object() && json.empty() );
	if ( !expects.known ) return nothing ? "" : "none of its hooks says what it takes";
	if ( expects.type.none() ) return nothing ? "" : "it takes no payload";
	if ( !expects.described ) return FMT_FORMAT( "its payload, {}, has no property table (C++'s only)", nameOf( expects.type ) );
	if ( !nothing && !json.is_object() ) return "its payload is an object";
	const auto& table = *expects.described->properties;
	if ( !nothing ) { // what no property reads, refused: what is left once each one's path is taken out
		ext::json::Value left = json;
		for ( const auto& property : table.properties ) {
			uf::property::erase( left, property.name );
			for ( const auto& older : property.formerly ) uf::property::erase( left, older );
		}
		if ( left.is_object() && !left.empty() ) {
			uf::stl::string keys;
			for ( const auto& [ key, value ] : ( (const ext::json::base_value&) left ).items() ) keys += ( keys.empty() ? "" : ", " ) + key;
			return FMT_FORMAT( "{} {} none of its properties ({})", keys, keys.find( ',' ) == uf::stl::string::npos ? "is" : "are", table.name );
		}
	}
	out = expects.described->make();
	uf::property::load( table, out.data().data, json );
	return "";
}
bool uf::Hooks::toJson( const pod::Hook::userdata_t& payload, ext::json::Value& json ) {
	const auto* described = payload.size() > 0 ? uf::Hooks::described( payload.type() ) : nullptr;
	if ( !described ) return false;
	uf::property::save( *described->properties, payload.data().data, json, true );
	return true;
}

const pod::Hook::Described* uf::Hooks::described( UF_USERDATA_CTTI_TYPE hash ) {
	auto& registry = ::descriptions();
	std::shared_lock lock( registry.mutex );
	auto it = registry.types.find( hash );
	return it == registry.types.end() ? nullptr : &it->second;
}
const pod::Hook::Described* uf::Hooks::describe( UF_USERDATA_CTTI_TYPE hash, const pod::Hook::Described& described ) {
	auto& registry = ::descriptions();
	std::unique_lock lock( registry.mutex );
	return &registry.types.emplace( hash, described ).first->second; // a library's second registration of a type: the first
}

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
	auto& node = this->m_container[name];
	if ( !type.any && !::typed( node, name, type ) ) {
		if ( ( !node.entries || node.entries->empty() ) && !node.declared ) this->m_container.erase( name );
		return 0;
	}
	auto next = node.entries ? std::make_shared<entries_t>( *node.entries ) : std::make_shared<entries_t>();
	next->emplace_back( std::move( entry ) );
	node.entries = std::move( next );
	return uid;
}
bool uf::Hooks::declare( const uf::Hooks::name_t& name, const pod::Hook::Type& type ) {
	std::unique_lock lock( this->m_mutex );
	auto& node = this->m_container[name];
	if ( !::typed( node, name, type ) ) return false;
	node.declared = true;
	return true;
}
uf::Hooks::Payload uf::Hooks::payloadOf( const uf::Hooks::name_t& name ) const {
	std::shared_lock lock( this->m_mutex );
	auto found = this->m_container.find( name );
	return found == this->m_container.end() ? Payload{} : found->second.payload;
}
void uf::Hooks::removeHook( const uf::Hooks::name_t& name, size_t uid ) {
	std::unique_lock lock( this->m_mutex );
	auto found = this->m_container.find( name );
	if ( found == this->m_container.end() || !found->second.entries ) return; // subscripting here used to create an entry for every name ever removed
	auto& list = found->second.entries;
	auto it = std::find_if( list->begin(), list->end(), [&]( const std::shared_ptr<Entry>& entry ){ return entry->hook.uid == uid; } );
	if ( it == list->end() ) return;

	(*it)->removed.store( true, std::memory_order_release );
	auto copy = std::make_shared<entries_t>();
	copy->reserve( list->size() - 1 );
	for ( auto& entry : *list ) if ( entry != *it ) copy->emplace_back( entry );
	// its payload type goes with its last hook, unless declared
	if ( copy->empty() && !found->second.declared ) this->m_container.erase( found );
	else list = std::move( copy );
}
void uf::Hooks::mute( const uf::Hooks::name_t& name, size_t uid, bool muted ) {
	std::shared_ptr<Entry> entry; {
		std::shared_lock lock( this->m_mutex );
		auto found = this->m_container.find( name );
		if ( found == this->m_container.end() || !found->second.entries ) return;
		for ( auto& each : *found->second.entries ) if ( each->hook.uid == uid ) { entry = each; break; }
	}
	if ( !entry ) return;
	entry->muted.store( muted, std::memory_order_release );
	if ( muted || !entry->missed.exchange( false, std::memory_order_acq_rel ) || entry->removed.load( std::memory_order_acquire ) ) return;
	pod::Hook::userdata_t none;
	entry->hook.callback( none );
}
void uf::Hooks::removeHooks() {
	std::unique_lock lock( this->m_mutex );
	for ( auto& [ name, node ] : this->m_container ) if ( node.entries ) for ( auto& entry : *node.entries ) entry->removed.store( true, std::memory_order_release );
	this->m_container.clear();
}
uf::Hooks::return_t uf::Hooks::call( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload ) {
	static char profileKey; static const bool profileNamed = ( uf::profile::behaviorName( &profileKey, "hooks: call (every name, nested included)" ), true );
	const uint64_t profileStart = uf::profile::enabled ? uf::profile::now() : 0;
	struct Profile { const uint64_t start; ~Profile() { if ( start ) uf::profile::behavior( &profileKey, uf::profile::now() - start ); } } profile{ profileStart };
	std::shared_ptr<entries_t> list;
	Payload expects; {
		std::shared_lock lock( this->m_mutex );
		auto found = this->m_container.find( name );
		if ( found == this->m_container.end() ) return {}; // entity hooks are named with a fresh uid, so the subscript leaked a node per entity ever called
		list = found->second.entries;
		expects = found->second.payload;
	}
	const pod::Hook::Type given{ payload.size() > 0 ? payload.type() : UF_USERDATA_CTTI(void), payload.size() };
	if ( !given.none() && expects.known && !expects.type.same( given ) ) {
		UF_MSG_ERROR( "hook {}: a call with {} refused, its hooks take {}", (size_t) name, nameOf( given ), nameOf( expects.type ) );
		return {};
	}
	if ( !list || list->empty() ) return {};
	uf::stl::vector<pod::Hook::userdata_t> results;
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
	auto found = this->m_container.find( name );
	return found != this->m_container.end() && found->second.entries && !found->second.entries->empty();
}
