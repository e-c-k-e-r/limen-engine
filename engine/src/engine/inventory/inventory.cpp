#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/io/file.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include "../volume/behavior.h"

#include <algorithm>
#include <cctype>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::InventoryBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::InventoryBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::InventoryBehavior::State;
	using Item = limen::ItemBehavior::State;
	using Kind = limen::io::Kind;

	constexpr double PATIENCE = 10.0; // seconds what it starts with is looked for (an entity of its scene still loading)

	State* inventoryOf( limen::Entity& e ) { return e.hasComponent<State>() ? &e.getComponent<State>() : nullptr; }
	Item* itemOf( limen::Entity& e ) { return e.hasComponent<Item>() ? &e.getComponent<Item>() : nullptr; }
	// its items still there, the gone ones dropped from the list (its hand kept on the same one)
	limen::stl::vector<limen::Object*> present( limen::Object& holder, State& m ) {
		limen::stl::vector<limen::Object*> out;
		const size_t heldUid = m.run.held >= 0 && m.run.held < (int32_t) m.run.items.size() ? m.run.items[m.run.held] : 0;
		limen::stl::vector<size_t> kept;
		for ( const size_t uid : m.run.items ) {
			auto* e = limen::Entity::find( uid );
			auto* item = e ? ::itemOf( *e ) : nullptr;
			if ( !item || item->run.holder != holder.uid() ) continue;
			kept.emplace_back( uid );
			out.emplace_back( &e->as<limen::Object>() );
		}
		m.run.items = std::move( kept );
		m.run.held = -1;
		for ( size_t i = 0; i < m.run.items.size(); ++i ) if ( m.run.items[i] == heldUid ) m.run.held = (int32_t) i;
		return out;
	}
	void changed( limen::Object& holder, State& m, size_t item ) {
		limen::inventory::Changed payload;
		payload.holder = holder.uid();
		payload.item = item;
		payload.held = m.run.held;
		holder.callHook( "inventory:Changed.%UID%", payload );
	}
	void hand( limen::Object& holder, limen::Object& item, bool taken ) {
		auto& it = item.getComponent<Item>();
		if ( it.run.hand == taken ) return;
		it.run.hand = taken;
		limen::ItemBehavior::settle( item );
		limen::inventory::Hand payload;
		payload.holder = holder.uid();
		payload.item = item.uid();
		item.callHook( taken ? "item:Equip.%UID%" : "item:Holster.%UID%", payload );
		item.wake();
	}
	// how far its body reaches from its middle, 0 none
	float reachOf( limen::Object& item ) { return item.getComponent<Item>().run.reach; }
	// where the holder lets an item go: before its eye, clear of it by the item's size; or about it with a scatter (`spread` > 0)
	pod::Vector3f placeOf( limen::Object& holder, limen::Object& item, size_t nth, float spread ) {
		const auto at = limen::transform::flatten( holder.getComponent<pod::Transform<>>() );
		if ( spread <= 0.0f && holder.hasComponent<pod::Camera>() ) {
			const auto eye = limen::transform::flatten( holder.getComponent<pod::Camera>().transform );
			const auto axes = limen::transform::axes( eye );
			return eye.position + axes.forward * ( 0.6f + ::reachOf( item ) ) - axes.up * 0.3f;
		}
		const float angle = (float) nth * 2.39996323f; // (the golden angle: none lands on another)
		const float radius = spread * std::sqrt( (float) ( nth + 1 ) );
		return at.position + pod::Vector3f{ std::cos( angle ) * radius, 0.25f, std::sin( angle ) * radius };
	}
	// out into the world at `position`, moving as the holder does
	void letOut( limen::Object& holder, limen::Object& item, const pod::Vector3f& position ) {
		auto& it = item.getComponent<Item>();
		::hand( holder, item, false );
		it.run.holder = 0;
		it.run.out = false;
		auto& transform = item.getComponent<pod::Transform<>>();
		if ( transform.reference ) transform.position = limen::transform::applyInverse( limen::transform::flatten( *transform.reference ), position );
		else transform.position = position;
		item.freeze( false );
		if ( limen::ItemBehavior::settle( item ) && item.hasComponent<pod::PhysicsBody>() && holder.hasComponent<pod::PhysicsBody>() ) {
			auto& body = item.getComponent<pod::PhysicsBody>();
			if ( body.world && body.inverseMass > 0.0f ) limen::physics::setVelocity( body, holder.getComponent<pod::PhysicsBody>().velocity );
		}
		limen::io::fire( item, "OnDropped", {}, holder.uid() );
		item.wake();
	}
	// a description to make, not a target of its scene
	bool described( const limen::stl::string& entry ) { return entry.find( "://" ) != limen::stl::string::npos || limen::io::extension( entry ) == "json"; }

	void propertiesChanged( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration inventoryProperties( []{ limen::property::bind<limen::InventoryBehavior::State>( ::propertiesChanged ); } );
}

bool limen::inventory::give( limen::Object& holder, limen::Object& item ) {
	auto* m = ::inventoryOf( holder );
	auto* it = ::itemOf( item );
	if ( !m || !it || &holder == &item ) return false;
	if ( it->run.holder == holder.uid() ) return true;
	// out of what held it before
	if ( auto* before = it->run.holder ? limen::Entity::find( it->run.holder ) : nullptr ) if ( auto* from = ::inventoryOf( *before ) ) {
		::hand( before->as<limen::Object>(), item, false );
		auto& list = from->run.items;
		list.erase( std::remove( list.begin(), list.end(), item.uid() ), list.end() );
		::present( before->as<limen::Object>(), *from );
		::changed( before->as<limen::Object>(), *from, item.uid() );
	}
	// added to a stack of its kind with room
	const auto items = ::present( holder, *m );
	if ( it->stack > 1 ) for ( auto* other : items ) {
		auto& o = other->getComponent<Item>();
		if ( o.count >= o.stack || limen::ItemBehavior::kindOf( *other ) != limen::ItemBehavior::kindOf( item ) ) continue;
		const uint32_t moved = std::min( it->count, o.stack - o.count );
		o.count += moved;
		it->count -= moved;
		if ( it->count == 0 ) {
			it->run.holder = 0;
			limen::io::fire( item, "OnTaken", {}, holder.uid() );
			item.queueDeletion();
			::changed( holder, *m, other->uid() );
			return true;
		}
	}
	m->run.items.emplace_back( item.uid() );
	it->run.holder = holder.uid();
	it->run.out = true;
	it->run.hand = false;
	limen::ItemBehavior::settle( item );
	item.wake();
	limen::io::fire( item, "OnTaken", {}, holder.uid() );
	// nothing in hand: one to hold is taken in hand
	if ( m->run.held < 0 && it->slot > 0 && m->run.started ) limen::inventory::select( holder, (int32_t) m->run.items.size() - 1 );
	else ::changed( holder, *m, item.uid() );
	return true;
}
limen::Object* limen::inventory::make( limen::Object& holder, const limen::stl::string& description ) {
	auto& scene = holder.getRootParent<limen::Object>();
	auto* made = scene.loadChildPointer( description, true );
	if ( !made ) return nullptr;
	auto& item = made->as<limen::Object>();
	if ( !::itemOf( item ) ) { item.queueDeletion(); return nullptr; }
	auto& transform = item.getComponent<pod::Transform<>>();
	transform.position = limen::transform::flatten( holder.getComponent<pod::Transform<>>() ).position;
	if ( !give( holder, item ) ) { item.queueDeletion(); return nullptr; }
	return &item;
}
limen::Object* limen::inventory::drop( limen::Object& holder, int32_t index ) {
	auto* m = ::inventoryOf( holder );
	if ( !m ) return nullptr;
	const auto items = ::present( holder, *m );
	if ( index < 0 || index >= (int32_t) items.size() ) return nullptr;
	auto& item = *items[index];
	if ( item.getComponent<Item>().keep ) return nullptr;
	const bool wasHeld = m->run.held == index;
	if ( wasHeld ) m->run.held = -1;
	m->run.items.erase( m->run.items.begin() + index );
	if ( m->run.held > index ) --m->run.held;
	::letOut( holder, item, ::placeOf( holder, item, 0, 0.0f ) );
	// what was in hand: the next to hold is taken in hand
	if ( !wasHeld || !limen::inventory::cycle( holder, 1 ) ) ::changed( holder, *m, item.uid() );
	return &item;
}
size_t limen::inventory::dropAll( limen::Object& holder ) {
	auto* m = ::inventoryOf( holder );
	if ( !m ) return 0;
	size_t dropped = 0;
	limen::stl::vector<size_t> kept;
	for ( auto* item : ::present( holder, *m ) ) {
		if ( item->getComponent<Item>().keep ) { kept.emplace_back( item->uid() ); continue; }
		::letOut( holder, *item, ::placeOf( holder, *item, dropped++, 0.3f ) );
	}
	m->run.items = std::move( kept );
	m->run.held = -1;
	if ( dropped ) ::changed( holder, *m, 0 );
	return dropped;
}
size_t limen::inventory::transfer( limen::Object& from, limen::Object& to ) {
	auto* m = ::inventoryOf( from );
	if ( !m || !::inventoryOf( to ) ) return 0;
	size_t given = 0;
	for ( auto* item : ::present( from, *m ) ) if ( !item->getComponent<Item>().keep && give( to, *item ) ) ++given;
	return given;
}
bool limen::inventory::select( limen::Object& holder, int32_t index ) {
	auto* m = ::inventoryOf( holder );
	if ( !m ) return false;
	const auto items = ::present( holder, *m );
	if ( index >= (int32_t) items.size() || ( index >= 0 && items[index]->getComponent<Item>().slot == 0 ) ) return false;
	if ( index == m->run.held ) return true;
	if ( m->run.held >= 0 ) ::hand( holder, *items[m->run.held], false );
	m->run.held = index < 0 ? -1 : index;
	if ( index >= 0 ) ::hand( holder, *items[index], true );
	::changed( holder, *m, index >= 0 ? items[index]->uid() : 0 );
	return true;
}
bool limen::inventory::selectSlot( limen::Object& holder, uint32_t slot ) {
	auto* m = ::inventoryOf( holder );
	if ( !m || slot == 0 ) return false;
	const auto items = ::present( holder, *m );
	int32_t first = -1, next = -1;
	for ( int32_t i = 0; i < (int32_t) items.size(); ++i ) {
		if ( items[i]->getComponent<Item>().slot != slot ) continue;
		if ( first < 0 ) first = i;
		if ( next < 0 && i > m->run.held && m->run.held >= 0 && items[m->run.held]->getComponent<Item>().slot == slot ) next = i;
	}
	if ( first < 0 ) return false;
	return select( holder, next >= 0 ? next : first );
}
bool limen::inventory::cycle( limen::Object& holder, int32_t step ) {
	auto* m = ::inventoryOf( holder );
	if ( !m || step == 0 ) return false;
	const auto items = ::present( holder, *m );
	limen::stl::vector<int32_t> order;
	for ( int32_t i = 0; i < (int32_t) items.size(); ++i ) if ( items[i]->getComponent<Item>().slot > 0 ) order.emplace_back( i );
	if ( order.empty() ) return false;
	std::stable_sort( order.begin(), order.end(), [&]( int32_t a, int32_t b ) { return items[a]->getComponent<Item>().slot < items[b]->getComponent<Item>().slot; } );
	const auto at = std::find( order.begin(), order.end(), m->run.held );
	const int32_t n = (int32_t) order.size();
	const int32_t from = at == order.end() ? ( step > 0 ? -1 : 0 ) : (int32_t) ( at - order.begin() );
	return select( holder, order[( ( from + step ) % n + n ) % n] );
}
int32_t limen::inventory::heldIndex( limen::Object& holder ) {
	auto* m = ::inventoryOf( holder );
	if ( !m ) return -1;
	::present( holder, *m );
	return m->run.held;
}
limen::Object* limen::inventory::held( limen::Object& holder ) {
	auto* m = ::inventoryOf( holder );
	if ( !m ) return nullptr;
	const auto items = ::present( holder, *m );
	return m->run.held >= 0 ? items[m->run.held] : nullptr;
}
limen::stl::vector<limen::Object*> limen::inventory::items( limen::Object& holder ) {
	auto* m = ::inventoryOf( holder );
	return m ? ::present( holder, *m ) : limen::stl::vector<limen::Object*>{};
}
limen::Object* limen::inventory::holderOf( limen::Object& item ) {
	auto* it = ::itemOf( item );
	auto* holder = it && it->run.holder ? limen::Entity::find( it->run.holder ) : nullptr;
	return holder ? &holder->as<limen::Object>() : nullptr;
}
limen::stl::string limen::inventory::nameOf( limen::Object& item ) {
	auto* it = ::itemOf( item );
	if ( !it ) return item.name();
	const auto& name = it->name.empty() ? item.name() : it->name;
	return it->count > 1 ? FMT_FORMAT( "{} ({})", name, it->count ) : name;
}

void limen::InventoryBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( !m.run.started ) m.run.unresolved = m.items;
	limen::io::attach( self );
	// a chest: who uses it, and takes, is given what it holds
	limen::io::declare( self, limen::io::Input{ "Use", Kind::NONE, "who uses it is given what it holds, when it gives and that takes", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& inventory = e.getComponent<State>();
		auto* user = limen::Entity::find( msg.activator );
		auto* to = user ? ::inventoryOf( *user ) : nullptr;
		if ( !inventory.gives || inventory.takes || !to || !to->takes ) return;
		if ( limen::inventory::transfer( e.as<limen::Object>(), user->as<limen::Object>() ) ) limen::io::fire( e, "OnEmptied", {}, msg.activator );
	} } );
	limen::io::declare( self, limen::io::Input{ "DropAll", Kind::NONE, "what it holds falls where it is", []( limen::Entity& e, const limen::io::Message& ) { limen::inventory::dropAll( e.as<limen::Object>() ); } } );
	limen::io::declare( self, limen::io::Output{ "OnEmptied", Kind::NONE, "who used it took what it held (the activator)" } );
}
void limen::InventoryBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	// what it starts with: made, or found in its scene and taken in where it is; looked for a while, an entity of its scene may still be loading
	if ( !m.run.unresolved.empty() ) {
		auto* io = limen::io::stateOf( self );
		limen::stl::vector<limen::stl::string> left;
		for ( const auto& entry : m.run.unresolved ) {
			if ( ::described( entry ) ) { limen::inventory::make( self, entry ); continue; }
			const auto found = io ? limen::io::targets( *io, entry, &self ) : limen::stl::vector<limen::Entity*>{};
			bool took = false;
			for ( auto* e : found ) took = ( ::itemOf( *e ) && limen::inventory::give( self, e->as<limen::Object>() ) ) || took;
			if ( !took ) left.emplace_back( entry );
		}
		if ( !m.run.started ) m.run.since = limen::time::current;
		m.run.started = true;
		m.run.unresolved = limen::time::current - m.run.since < PATIENCE ? std::move( left ) : limen::stl::vector<limen::stl::string>{};
		if ( m.run.held < 0 && m.held >= 0 ) limen::inventory::select( self, m.held );
	}
	m.run.started = true;
	// its death: what it holds falls (HealthBehavior wakes it as it dies)
	if ( m.drops && !m.run.dropped && this->hasComponent<limen::HealthBehavior::State>() && this->getComponent<limen::HealthBehavior::State>().run.dead ) {
		m.run.dropped = true;
		limen::inventory::dropAll( self );
	}
	if ( m.run.unresolved.empty() ) this->sleepAt( limen::scene::SLEEP_MOVER, token );
}
static limen::init::Registration InventoryBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::InventoryBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::InventoryBehavior::render( limen::Object& self ) {}
void limen::InventoryBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::InventoryBehavior::State::properties() {
	using Self = limen::InventoryBehavior::State;
	static const auto table = limen::property::table<Self>( "inventory", {
		LIMEN_PROPERTY( items, "inventory.items", "what it starts with: a description made for it, or a target of its scene taken where it is" ),
		LIMEN_PROPERTY( takes, "inventory.takes", "a use of an item takes it" ),
		LIMEN_PROPERTY( gives, "inventory.gives", "a use of it gives what it holds to who uses it" ),
		LIMEN_PROPERTY( drops, "inventory.drops", "where it dies, what it holds falls" ),
		LIMEN_PROPERTY( held, "inventory.held", "which of what it starts with is in hand, by its place; -1 none" ).min( -1 ),
	} );
	return table;
}
// its items by reference, the one in hand, whether its start and its death's drop are done
void limen::InventoryBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.u32( (uint32_t) run.items.size() );
	for ( const size_t uid : run.items ) writer.entity( uid );
	writer.u32( (uint32_t) ( run.held + 1 ) );
	writer.u8( ( run.started ? 1 : 0 ) | ( run.dropped ? 2 : 0 ) );
}
void limen::InventoryBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const uint32_t count = reader.u32();
	limen::stl::vector<size_t> items;
	for ( uint32_t i = 0; i < count && reader.ok(); ++i ) if ( const size_t uid = reader.entity() ) items.emplace_back( uid );
	const int32_t held = (int32_t) reader.u32() - 1;
	const uint8_t flags = reader.u8();
	if ( !reader.ok() ) return;
	run.items = std::move( items );
	run.held = held < (int32_t) run.items.size() ? held : -1;
	run.started = ( flags & 1 ) != 0;
	run.dropped = ( flags & 2 ) != 0;
	if ( run.started ) run.unresolved.clear();
	self.wake();
}

const limen::property::Table& limen::inventory::Changed::properties() {
	using Self = limen::inventory::Changed;
	static const auto table = limen::property::table<Self>( "inventory", {
		LIMEN_PROPERTY( holder, "holder", "the uid of what holds them" ),
		LIMEN_PROPERTY( item, "item", "the uid of the item that came, went or was taken in hand, 0 none" ),
		LIMEN_PROPERTY( held, "held", "the place of the one in hand, -1 none" ),
	} );
	return table;
}
const limen::property::Table& limen::inventory::Hand::properties() {
	using Self = limen::inventory::Hand;
	static const auto table = limen::property::table<Self>( "hand", {
		LIMEN_PROPERTY( holder, "holder", "the uid of what holds it" ),
		LIMEN_PROPERTY( item, "item", "the uid of the item" ),
	} );
	return table;
}

// the console: the player's, or another's by uid
namespace {
	// (a command given nothing has one empty argument)
	bool given( const limen::stl::vector<limen::stl::string>& a, size_t at ) { return a.size() > at && !a[at].empty(); }
	limen::Object* holderArg( const limen::stl::vector<limen::stl::string>& a, size_t at ) {
		if ( ::given( a, at ) ) { auto* e = limen::Entity::find( (size_t) std::strtoull( a[at].c_str(), NULL, 10 ) ); return e ? &e->as<limen::Object>() : nullptr; }
		auto& scene = limen::scene::current();
		auto& player = scene.getPlayer();
		return player.uid() != scene.uid() ? &player.as<limen::Object>() : nullptr;
	}
	limen::stl::string listed( limen::Object& holder ) {
		if ( !::inventoryOf( holder ) ) return FMT_FORMAT( "error: {} holds nothing (no inventory)", holder.uid() );
		const auto items = limen::inventory::items( holder );
		const int32_t held = limen::inventory::heldIndex( holder );
		limen::stl::string out = FMT_FORMAT( "{} ({}): {} item{}", holder.name(), holder.uid(), items.size(), items.size() == 1 ? "" : "s" );
		for ( size_t i = 0; i < items.size(); ++i ) out += FMT_FORMAT( "\n{}{} {} ({}), slot {}", (int32_t) i == held ? "* " : "  ", i, limen::inventory::nameOf( *items[i] ), items[i]->uid(), items[i]->getComponent<Item>().slot );
		return out;
	}
	static limen::init::Registration inventoryCommands( []{
		limen::console::registerCommand( "inventory", "what an entity holds (the player's): inventory [uid]", []( const limen::stl::vector<limen::stl::string>& a ) -> limen::stl::string {
			auto* holder = ::holderArg( a, 0 );
			return holder ? ::listed( *holder ) : "error: no player";
		} );
		limen::console::registerCommand( "give", "an item to the player (or uid): give <description|item uid> [uid]", []( const limen::stl::vector<limen::stl::string>& a ) -> limen::stl::string {
			if ( !::given( a, 0 ) ) return "invalid invocation: give <description|item uid> [uid]";
			auto* holder = ::holderArg( a, 1 );
			if ( !holder ) return "error: no one to give it to";
			if ( auto* item = std::all_of( a[0].begin(), a[0].end(), ::isdigit ) ? limen::Entity::find( (size_t) std::strtoull( a[0].c_str(), NULL, 10 ) ) : nullptr ) {
				if ( !limen::inventory::give( *holder, item->as<limen::Object>() ) ) return "error: that is no item, or it has no inventory";
			} else if ( !limen::inventory::make( *holder, a[0] ) ) return FMT_FORMAT( "error: {} made no item", a[0] );
			return ::listed( *holder );
		} );
		limen::console::registerCommand( "drop", "lets go of what is in hand, or the item at an index: drop [index] [uid]", []( const limen::stl::vector<limen::stl::string>& a ) -> limen::stl::string {
			auto* holder = ::holderArg( a, 1 );
			if ( !holder ) return "error: no player";
			const int32_t index = ::given( a, 0 ) ? std::atoi( a[0].c_str() ) : limen::inventory::heldIndex( *holder );
			auto* item = limen::inventory::drop( *holder, index );
			return item ? FMT_FORMAT( "{} dropped", limen::inventory::nameOf( *item ) ) : "error: nothing there to drop";
		} );
		limen::console::registerCommand( "slot", "takes the next item of a slot in hand: slot <1-9>", []( const limen::stl::vector<limen::stl::string>& a ) -> limen::stl::string {
			auto* holder = ::holderArg( a, 1 );
			if ( !holder || !::given( a, 0 ) ) return "invalid invocation: slot <1-9>";
			if ( !limen::inventory::selectSlot( *holder, (uint32_t) std::atoi( a[0].c_str() ) ) ) return "";
			auto* item = limen::inventory::held( *holder );
			return item ? limen::inventory::nameOf( *item ) : "";
		} );
		for ( const char* way : { "invnext", "invprev" } ) limen::console::registerCommand( way, "takes the next (invnext) or last (invprev) item to hold in hand", [way]( const limen::stl::vector<limen::stl::string>& a ) -> limen::stl::string {
			auto* holder = ::holderArg( a, 0 );
			if ( !holder || !limen::inventory::cycle( *holder, limen::stl::string( way ) == "invnext" ? 1 : -1 ) ) return "";
			auto* item = limen::inventory::held( *holder );
			return item ? limen::inventory::nameOf( *item ) : "";
		} );
	} );
}
