#include <limen/engine/npc/npc.h>
#include <limen/engine/npc/behavior.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/time/time.h>
#include <limen/utils/memory/unordered_map.h>

#include "../volume/behavior.h"

#include <algorithm>

namespace {
	limen::stl::unordered_map<limen::stl::string, limen::stl::unordered_map<limen::stl::string, limen::npc::Relation>>& table() {
		static limen::stl::unordered_map<limen::stl::string, limen::stl::unordered_map<limen::stl::string, limen::npc::Relation>> rules;
		return rules;
	}
	limen::stl::vector<limen::npc::Noise>& heard() { static limen::stl::vector<limen::npc::Noise> noises; return noises; }
	limen::stl::unordered_map<limen::stl::string, limen::npc::TaskWork>& tasks() { static limen::stl::unordered_map<limen::stl::string, limen::npc::TaskWork> kinds; return kinds; }
	double now() { return limen::time::simulation::current; }
	void prune() {
		auto& noises = ::heard();
		const double at = ::now();
		noises.erase( std::remove_if( noises.begin(), noises.end(), [&]( const limen::npc::Noise& n ) { return n.until < at; } ), noises.end() );
	}
	// a list of names by bits, "a|b"
	template<typename T, size_t N> uint64_t bitsNamed( const limen::stl::string& text, const std::pair<const char*, T> (&names)[N] ) {
		uint64_t bits = 0;
		for ( auto part : limen::string::split( limen::string::lowercase( text ), "|" ) ) {
			part = limen::string::trim( part );
			for ( const auto& [ name, bit ] : names ) if ( part == name ) bits |= (uint64_t) bit;
		}
		return bits;
	}
}
namespace limen { namespace npc { limen::stl::vector<limen::Object*>& actorList() { static limen::stl::vector<limen::Object*> list; return list; } } }

bool limen::npc::dispositionNamed( const limen::stl::string& text, Disposition& out ) {
	const auto name = limen::string::lowercase( limen::string::trim( text ) );
	if ( name == "hate" || name == "d_ht" ) { out = HATE; return true; }
	if ( name == "fear" || name == "d_fr" ) { out = FEAR; return true; }
	if ( name == "like" || name == "d_li" ) { out = LIKE; return true; }
	if ( name == "neutral" || name == "d_nu" ) { out = NEUTRAL; return true; }
	return false;
}
const char* limen::npc::nameOf( Disposition d ) {
	switch ( d ) { case HATE: return "hate"; case FEAR: return "fear"; case LIKE: return "like"; default: return "neutral"; }
}

void limen::npc::relate( const limen::stl::string& from, const limen::stl::string& to, const Relation& relation ) { ::table()[from][to] = relation; }
limen::npc::Relation limen::npc::relation( const limen::stl::string& from, const limen::stl::string& to ) {
	if ( from.empty() || to.empty() ) return {};
	auto& rules = ::table();
	if ( auto row = rules.find( from ); row != rules.end() ) if ( auto cell = row->second.find( to ); cell != row->second.end() ) return cell->second;
	return from == to ? Relation{ LIKE, 0 } : Relation{};
}
void limen::npc::forget( const limen::stl::string& faction ) {
	auto& rules = ::table();
	rules.erase( faction );
	for ( auto& [ from, row ] : rules ) row.erase( faction );
}
limen::npc::Relation limen::npc::regard( limen::Object& self, limen::Object& other ) {
	if ( &self == &other ) return { LIKE, 0 };
	const auto factionOf = []( limen::Object& e ) { return e.hasComponent<limen::ActorBehavior::State>() ? e.getComponent<limen::ActorBehavior::State>().faction : limen::stl::string(); };
	const auto mine = factionOf( self ), theirs = factionOf( other );
	const auto kind = other.hasComponent<limen::ActorBehavior::State>() ? other.getComponent<limen::ActorBehavior::State>().kind : limen::stl::string();
	// its own word: one by name first, then the player, then a faction or a class
	if ( self.hasComponent<limen::NpcBehavior::State>() ) {
		const auto& m = self.getComponent<limen::NpcBehavior::State>();
		const auto& relations = m.relations;
		if ( !relations.empty() ) {
			const bool isPlayer = !limen::scene::scenes.empty() && (limen::Entity*) &limen::scene::current().getPlayer() == (limen::Entity*) &other;
			const auto name = other.name(), id = limen::io::attached( other ) ? limen::io::idOf( other ) : limen::stl::string();
			const limen::NpcBehavior::Regard* byName = nullptr, *byPlayer = nullptr, *byFaction = nullptr;
			auto* io = limen::io::stateOf( self );
			for ( const auto& r : relations ) {
				if ( r.who.empty() ) continue;
				// (one that holds while a quest bit is set, or until they provoke it)
				if ( !r.quest.empty() && ( !io || limen::io::quest( *io, r.quest ) == 0 ) ) continue;
				if ( r.provoked >= 0.0f && m.run.provokedBy == other.uid() && m.run.provoked >= 0.0 && limen::time::simulation::current - m.run.provoked <= r.provoked ) continue;
				if ( r.who == name || r.who == id ) byName = &r;
				else if ( isPlayer && ( r.who == "!player" || r.who == "player" ) ) byPlayer = &r;
				else if ( ( !theirs.empty() && r.who == theirs ) || ( !kind.empty() && r.who == kind ) ) byFaction = &r;
			}
			if ( const auto* r = byName ? byName : byPlayer ? byPlayer : byFaction ) {
				Relation out; out.priority = r->priority;
				if ( !dispositionNamed( r->disposition, out.disposition ) ) out.disposition = NEUTRAL;
				return out;
			}
		}
	}
	return relation( mine, theirs );
}

const limen::stl::vector<limen::Object*>& limen::npc::actors() { return actorList(); }
pod::Vector3f limen::npc::eyeOf( limen::Object& actor ) {
	// the player's camera; an NPC's eye on its model; else its actor eye over where it is
	if ( !limen::scene::scenes.empty() ) {
		auto& scene = limen::scene::current();
		if ( (limen::Entity*) &scene.getController() == (limen::Entity*) &actor && (limen::Entity*) &actor != (limen::Entity*) &scene ) return limen::transform::flatten( scene.getCamera( actor ).transform ).position;
	}
	if ( actor.hasComponent<limen::NpcBehavior::State>() && !actor.getComponent<limen::NpcBehavior::State>().eye.node.empty() ) return limen::NpcBehavior::eyeAt( actor );
	const auto placed = limen::transform::flatten( actor.getComponent<pod::Transform<>>() );
	const auto offset = actor.hasComponent<limen::ActorBehavior::State>() ? actor.getComponent<limen::ActorBehavior::State>().eye : pod::Vector3f{ 0, 1.6f, 0 };
	return limen::transform::apply( placed, offset );
}
pod::Vector3f limen::npc::centreOf( limen::Object& actor ) {
	if ( actor.hasComponent<pod::PhysicsBody>() ) {
		const auto& body = actor.getComponent<pod::PhysicsBody>();
		if ( body.world && body.collider.category != pod::Collider::CATEGORY_NONE ) return ( body.bounds.min + body.bounds.max ) * 0.5f;
	}
	const auto placed = limen::transform::flatten( actor.getComponent<pod::Transform<>>() );
	return ( placed.position + eyeOf( actor ) ) * 0.5f;
}
bool limen::npc::noticeable( limen::Object& actor ) {
	if ( !actor.hasComponent<limen::ActorBehavior::State>() || actor.getComponent<limen::ActorBehavior::State>().hidden ) return false;
	if ( actor.hasComponent<limen::HealthBehavior::State>() && actor.getComponent<limen::HealthBehavior::State>().run.dead ) return false;
	if ( actor.hasComponent<limen::NpcBehavior::State>() && actor.getComponent<limen::NpcBehavior::State>().run.dead ) return false;
	return true;
}

void limen::npc::noise( const pod::Vector3f& at, float radius, uint32_t kinds, size_t source, float seconds ) {
	if ( radius <= 0.0f || !kinds ) return;
	::prune();
	auto& noises = ::heard();
	if ( noises.size() >= 64 ) noises.erase( noises.begin() ); // (Source's pool of 64)
	noises.emplace_back( Noise{ at, radius, kinds, source, ::now() + seconds } );
}
const limen::stl::vector<limen::npc::Noise>& limen::npc::noises() { ::prune(); return ::heard(); }
uint32_t limen::npc::noiseKindsNamed( const limen::stl::string& text ) {
	static const std::pair<const char*, uint32_t> names[] = { { "combat", COMBAT }, { "world", WORLD }, { "player", PLAYER }, { "danger", DANGER }, { "impact", IMPACT }, { "physics", PHYSICS } };
	return (uint32_t) ::bitsNamed( text, names );
}
uint64_t limen::npc::conditionsNamed( const limen::stl::string& text ) {
	static const std::pair<const char*, uint64_t> names[] = {
		{ "see enemy", SEE_ENEMY }, { "new enemy", NEW_ENEMY }, { "lost enemy", LOST_ENEMY }, { "no enemy", NO_ENEMY }, { "see hate", SEE_HATE },
		{ "see fear", SEE_FEAR }, { "see player", SEE_PLAYER }, { "hear combat", HEAR_COMBAT }, { "hear danger", HEAR_DANGER }, { "hear world", HEAR_WORLD },
		{ "hear player", HEAR_PLAYER }, { "hear impact", HEAR_IMPACT }, { "hear", HEAR_ANY }, { "hurt", HURT }, { "tipped", TIPPED }, { "held", HELD },
		{ "disabled", DISABLED }, { "dead", DEAD }, { "in range", IN_RANGE },
	};
	return ::bitsNamed( text, names );
}

void limen::npc::defineTask( const limen::stl::string& kind, const TaskWork& work ) { ::tasks()[kind] = work; }
const limen::npc::TaskWork* limen::npc::taskOf( const limen::stl::string& kind ) {
	auto& kinds = ::tasks();
	const auto found = kinds.find( kind );
	return found == kinds.end() ? nullptr : &found->second;
}
