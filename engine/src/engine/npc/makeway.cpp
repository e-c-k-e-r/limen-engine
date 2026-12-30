#include "common.h"
#include <limen/engine/description/description.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/init/init.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase/ray.h>
#include <limen/utils/math/physics/narrowphase/sweep.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::MakeWayBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::MakeWayBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::MakeWayBehavior::State;
	using limen::npc::Task;
	using limen::npc::Status;
	using limen::npc::Going;
	namespace npc = limen::npc;
	namespace common = limen::npc::common;
	using common::Npc;
	constexpr float BID = 42.0f; // (over act busy's 40, under a scripted scene's 45 and a fight's 50)
	limen::Object* byUid( size_t uid ) { auto* e = uid ? limen::Entity::find( uid ) : nullptr; return e ? &e->as<limen::Object>() : nullptr; }
	float across( const pod::Vector3f& v ) { return std::sqrt( v.x * v.x + v.z * v.z ); }
	pod::PhysicsBody* bodyOf( limen::Object& self ) {
		if ( !self.hasComponent<pod::PhysicsBody>() ) return nullptr;
		auto& body = self.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	// a place it walks straight to from where it stands, a floor under it: its body swept a little over the floor against what is still,
	// what moves and who stands
	bool clear( limen::Object& self, const pod::Vector3f& to ) {
		auto* body = ::bodyOf( self );
		if ( !body ) return true;
		const auto here = common::placeOf( self );
		pod::Vector3f way = to - here; way.y = 0.0f;
		const auto met = limen::physics::sweep( *body, pod::Vector3f{ 0, 0.25f, 0 }, way, *body->world, (uint32_t) pod::Collider::CATEGORY_STATIC | (uint32_t) pod::Collider::CATEGORY_DYNAMIC | (uint32_t) pod::Collider::CATEGORY_NPC, 0.01f );
		if ( met.hit ) return false;
		pod::Ray down; down.origin = pod::Vector3f{ to.x, body->bounds.min.y + 0.5f, to.z }; down.direction = { 0, -1, 0 };
		const auto floor = limen::physics::rayCast( down, *body->world, body, 1.0f, (uint32_t) pod::Collider::CATEGORY_STATIC | (uint32_t) pod::Collider::CATEGORY_DYNAMIC );
		return floor.hit;
	}
	// where it steps: out to its own side of the way the other goes, else the other side, else on ahead along it (Source's TASK_MOVE_AWAY_PATH:
	// away, then across either way)
	bool asideOf( limen::Object& self, const State& s, const pod::Vector3f& from, const pod::Vector3f& way, pod::Vector3f& to ) {
		const auto here = common::placeOf( self );
		pod::Vector3f side = { -way.z, 0.0f, way.x };
		if ( ( here.x - from.x ) * side.x + ( here.z - from.z ) * side.z < 0.0f ) side = side * -1.0f;
		for ( const auto& by : { side * s.aside, side * s.aside + way * ( s.aside * 0.5f ), side * -s.aside, way * ( s.aside * 1.5f ) } ) {
			const auto at = here + by;
			if ( ::clear( self, at ) ) { to = at; return true; }
		}
		return false;
	}
	// the player walking into it: touching it, going faster than a stroll (Source's TestPlayerPushing: 50 units a second) toward it
	void pushedByPlayer( limen::Object& self, State& s ) {
		if ( !s.player || s.run.phase != 0 || limen::scene::scenes.empty() ) return;
		auto& player = limen::scene::current().getPlayer().as<limen::Object>();
		auto* body = ::bodyOf( self );
		if ( &player == &self || !body || !player.hasComponent<pod::PhysicsBody>() ) return;
		const auto& theirs = player.getComponent<pod::PhysicsBody>();
		const pod::Vector3f v = { theirs.velocity.x, 0.0f, theirs.velocity.z };
		const float speed = ::across( v );
		if ( speed < 1.27f ) return;
		pod::Vector3f to = common::placeOf( self ) - common::placeOf( player ); to.y = 0.0f;
		const float apart = ::across( to );
		if ( apart > impl::radiusOf( *body ) + impl::radiusOf( theirs ) + 0.15f || ( to.x * v.x + to.z * v.z ) <= 0.0f ) return;
		limen::MakeWayBehavior::ask( self, player, v / speed );
	}
	struct Turn { const char* name; float (*bid)( limen::Object& ); npc::Schedule (*schedule)( limen::Object& ); };
	const Turn TURNS[] = {
		{ "makeWay", []( limen::Object& self ) -> float {
			const auto& m = this->getComponent<Npc>();
			auto& s = this->getComponent<State>();
			if ( m.run.dead || !m.on || m.run.enemy ) { s.run.phase = 0; return 0.0f; }
			::pushedByPlayer( self, s );
			// (asked, but what it does bids over it: let be)
			if ( s.run.phase == 1 && m.run.bidder != "makeWay" && common::now() - s.run.asked > 1.0 ) s.run.phase = 0;
			return s.run.phase != 0 ? BID : 0.0f;
		}, []( limen::Object& ) { return npc::Schedule{ "make way", { common::task( "makeWay:aside" ), common::task( "makeWay:wait" ), common::task( "makeWay:back" ) }, npc::DEAD | npc::DISABLED | npc::NEW_ENEMY }; } },
	};
	void defineTasks() {
		npc::defineTask( "makeWay:aside", []( limen::Object& self, const Task&, bool first, float since ) -> Status {
			auto& s = this->getComponent<State>();
			if ( s.run.phase != 1 ) return npc::DONE;
			const auto went = npc::moveTo( self, s.run.aside, false, 0.25f );
			if ( went == Going::GOING && since < 4.0f ) return npc::RUNNING;
			s.run.phase = 2; s.run.since = common::now();
			npc::halt( self );
			return npc::DONE;
		} );
		npc::defineTask( "makeWay:wait", []( limen::Object& self, const Task&, bool first, float since ) -> Status {
			auto& s = this->getComponent<State>();
			if ( s.run.phase != 2 ) return npc::DONE;
			// (it looks at who it made way for until that one has gone by, a metre past where it stood along its way, or is gone; no longer than
			// four times its wait)
			auto* by = ::byUid( s.run.by );
			const double waited = common::now() - s.run.since;
			if ( by ) npc::aim( self, npc::Aim::AT, common::placeOf( *by ) + pod::Vector3f{ 0, 1.5f, 0 } );
			const auto gone = by ? common::placeOf( *by ) - s.run.home : pod::Vector3f{};
			const bool past = !by || gone.x * s.run.way.x + gone.z * s.run.way.z > 1.0f;
			if ( waited < s.wait || ( !past && waited < s.wait * 4.0f ) ) return npc::RUNNING;
			s.run.phase = 3;
			return npc::DONE;
		} );
		npc::defineTask( "makeWay:back", []( limen::Object& self, const Task&, bool first, float since ) -> Status {
			auto& s = this->getComponent<State>();
			if ( s.run.phase != 3 ) { s.run.phase = 0; return npc::DONE; }
			const auto went = npc::moveTo( self, s.run.home, false, 0.2f );
			if ( went == Going::GOING && since < 6.0f ) return npc::RUNNING;
			npc::halt( self );
			npc::aim( self, npc::Aim::AT, s.run.home + s.run.facing * 4.0f + pod::Vector3f{ 0, 1.5f, 0 } );
			s.run.phase = 0;
			return npc::DONE;
		} );
	}
	static limen::init::Registration makeWaySetup( []{ limen::property::bind<limen::MakeWayBehavior::State>(); ::defineTasks(); } );
}

bool limen::MakeWayBehavior::ask( limen::Object& self, limen::Object& by, const pod::Vector3f& way ) {
	if ( !this->hasComponent<State>() || !this->hasComponent<Npc>() || &by == &self ) return false;
	auto& s = this->getComponent<State>();
	const auto& m = this->getComponent<Npc>();
	if ( m.run.dead || !m.on || m.run.enemy || !npc::walks( self ) ) return false;
	// (already: who asked and the way, anew)
	if ( s.run.phase == 1 || s.run.phase == 2 ) { s.run.by = by.uid(); s.run.asked = common::now(); return true; }
	if ( s.run.phase == 3 || m.run.move.status == Going::GOING ) return false;
	const auto regard = npc::regard( self, by );
	if ( regard.disposition == npc::HATE || regard.disposition == npc::FEAR ) return false;
	pod::Vector3f along = { way.x, 0.0f, way.z };
	const float length = ::across( along );
	if ( length < 1.0e-4f ) return false;
	along = along / length;
	pod::Vector3f to;
	if ( !::asideOf( self, s, common::placeOf( by ), along, to ) ) return false;
	s.run.home = common::placeOf( self );
	s.run.facing = limen::NpcBehavior::facingOf( self );
	s.run.aside = to; s.run.way = along; s.run.by = by.uid();
	s.run.asked = s.run.since = common::now();
	s.run.phase = 1;
	self.wake();
	return true;
}

void limen::MakeWayBehavior::initialize( limen::Object& self ) {
	auto& s = this->getComponent<State>();
	limen::description::load( self, s );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( s );
	for ( const auto& turn : ::TURNS ) npc::offer( self, npc::Bidder{ turn.name, turn.bid, turn.schedule } );
}
void limen::MakeWayBehavior::tick( limen::Object& self ) {}
void limen::MakeWayBehavior::render( limen::Object& self ) {}
void limen::MakeWayBehavior::destroy( limen::Object& self ) { for ( const auto& turn : ::TURNS ) npc::withdraw( self, turn.name ); }
#undef this

const limen::property::Table& limen::MakeWayBehavior::State::properties() {
	using Self = limen::MakeWayBehavior::State;
	static const auto table = limen::property::table<Self>( "make way", {
		LIMEN_PROPERTY( aside, "makeWay.aside", "metres it steps out of the way" ).min( 0 ),
		LIMEN_PROPERTY( wait, "makeWay.wait", "seconds it stands aside at least" ).min( 0 ),
		LIMEN_PROPERTY( player, "makeWay.player", "the player walking into it asks it" ),
	} );
	return table;
}
// (made way, it is back where it stood as a record is read: what it made way for is gone)
void limen::MakeWayBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::MakeWayBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
