#include <limen/engine/npc/behavior.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/animation/animated.h>
#include <limen/engine/description/description.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/inventory/behavior.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/inventory/weapon.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/damage/damage.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/matrix.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/fmt.h>

#include "../volume/behavior.h"

#include <algorithm>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::NpcBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::NpcBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::NpcBehavior::State;
	using Known = limen::NpcBehavior::Known;
	namespace npc = limen::npc;
	constexpr float DEGREES = 180.0f / 3.14159265f;
	constexpr double AIMING = 1.0 / 30.0; // its aim's turns a second while it turns
	double now() { return limen::time::simulation::current; }
	uint32_t seed = 0x9e3779b9u;
	float uniform() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return ( seed & 0xffffff ) / (float) 0x1000000; }
	// when a line may be said again: between its two
	double againOf( const limen::NpcBehavior::Line& line ) { return line.again.x + ( line.again.y - line.again.x ) * ::uniform(); }
	pod::Transform<> worldOf( limen::Object& e ) { return limen::transform::flatten( e.getComponent<pod::Transform<>>() ); }
	limen::Object* find( size_t uid ) { auto* e = uid ? limen::Entity::find( uid ) : nullptr; return e ? &e->as<limen::Object>() : nullptr; }
	// the root of the graph its model is in: its own (a model of its own: a Source NPC), else the graph it is a node of (a Dark mission's)
	limen::Object* rootOf( limen::Object& self ) {
		if ( limen::graph::instanceOf( std::as_const( self ) ) ) return &self;
		limen::Object* root = nullptr;
		return limen::graph::nodeOf( self, &root ) ? root : nullptr;
	}
	int32_t nodeNamed( limen::Object& self, const limen::stl::string& name ) {
		auto* root = ::rootOf( self );
		if ( name.empty() || !root ) return -1;
		const auto& model = limen::graph::modelOf( *root );
		for ( int32_t i = 0; i < (int32_t) model.nodes.size(); ++i ) if ( limen::graph::nameOf( model, i ) == name ) return i;
		return -1;
	}
	// a place on its model in the world: its node's, else its own
	pod::Vector3f placeOf( limen::Object& self, const limen::NpcBehavior::Place& place ) {
		auto* root = ::rootOf( self );
		const int32_t node = ::nodeNamed( self, place.node );
		if ( node >= 0 && root && limen::animator::of( *root ) ) return limen::matrix::multiply<float>( limen::animator::worldOf( *root, node ), place.offset, 1.0f );
		return limen::transform::apply( ::worldOf( self ), place.offset );
	}
	// a model-space direction in the space of a node's parent
	pod::Vector3f underParent( limen::Animator* animator, const limen::graph::Model& model, int32_t node, const pod::Vector3f& direction ) {
		const int32_t parent = 0 <= node && node < (int32_t) model.nodes.size() ? model.nodes[node].parent : -1;
		if ( parent < 0 ) return direction;
		const auto inverse = limen::matrix::inverse( limen::animator::world( animator, parent ) );
		return limen::vector::normalize( limen::matrix::multiply<float>( inverse, direction, 0.0f ) );
	}
	// its aim's bones and the axes they turn about, once its model is in; false while it is not
	bool bones( limen::Object& self, State& m ) {
		if ( m.run.bones ) return true;
		if ( m.aim.yaw.empty() && m.aim.pitch.empty() ) return false;
		auto* root = ::rootOf( self );
		auto* animator = root ? limen::animator::of( *root ) : nullptr;
		if ( !animator ) return false;
		const auto& model = limen::graph::modelOf( *root );
		m.run.yaw = ::nodeNamed( self, m.aim.yaw );
		m.run.pitch = ::nodeNamed( self, m.aim.pitch );
		if ( m.run.yaw < 0 && m.run.pitch < 0 ) return false;
		// (its pitch about its own right at rest: the model's right turned by its rest's yaw)
		const float restYaw = m.aim.rest.x / DEGREES;
		if ( m.run.yaw >= 0 ) { limen::animator::add( model, *animator, m.run.yaw ); m.run.yawAxis = ::underParent( animator, model, m.run.yaw, { 0, 1, 0 } ); }
		if ( m.run.pitch >= 0 ) { limen::animator::add( model, *animator, m.run.pitch ); m.run.pitchAxis = ::underParent( animator, model, m.run.pitch, { std::cos( restYaw ), 0, -std::sin( restYaw ) } ); }
		m.run.bones = true;
		return true;
	}
	bool hostile( const npc::Relation& r ) { return r.disposition == npc::HATE || r.disposition == npc::FEAR; }
	Known* knownOf( State& m, size_t uid ) { for ( auto& k : m.run.known ) if ( k.uid == uid ) return &k; return nullptr; }
	bool isPlayer( limen::Object& e ) { return !limen::scene::scenes.empty() && (limen::Entity*) &limen::scene::current().getPlayer() == (limen::Entity*) &e; }
	limen::Object* weaponOf( limen::Object& self ) {
		auto* held = self.hasComponent<limen::InventoryBehavior::State>() ? limen::inventory::held( self ) : nullptr;
		return held && limen::weapon::is( *held ) ? held : nullptr;
	}
	pod::Vector3f up( limen::Object& self ) { return limen::quaternion::rotate( ::worldOf( self ).orientation, pod::Vector3f{ 0, 1, 0 } ); }

	// ---- senses
	// the first of its cones `point` is in from its eye, by its facing and its alertness's boost: the awareness it gives, 0 none
	uint8_t coneOf( limen::Object& self, const State& m, const pod::Vector3f& eye, const pod::Vector3f& point ) {
		const auto placed = ::worldOf( self );
		auto local = limen::quaternion::rotate( limen::quaternion::inverse( placed.orientation ), point - eye );
		// (measured from where its model faces, or where it faces now for cones that turn with its aim)
		const float facing = m.sight.turns ? m.run.turned.x : m.aim.rest.x;
		if ( facing != 0.0f ) local = limen::quaternion::rotate( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -facing / DEGREES ), local );
		const float distance = limen::vector::norm( local );
		const auto boost = m.sight.boost[std::min<uint8_t>( m.run.alert, 3 )];
		const float flat = std::sqrt( local.x * local.x + local.z * local.z );
		for ( const auto& cone : m.sight.cones ) {
			if ( !( cone.alerts & ( 1u << std::min<uint8_t>( m.run.alert, 3 ) ) ) ) continue;
			if ( distance > cone.range * boost.y ) continue;
			// across: the angle from its forward (its back's, `behind`), on the level
			float across = flat > 1.0e-4f ? std::acos( std::clamp( local.z / flat, -1.0f, 1.0f ) ) * DEGREES : 0.0f;
			if ( cone.behind ) across = 180.0f - across;
			if ( cone.angle < 360.0f && across > cone.angle * boost.x * 0.5f ) continue;
			if ( cone.height > 0.0f && cone.height < 360.0f && std::fabs( std::atan2( local.y, flat ) ) * DEGREES > cone.height * boost.x * 0.5f ) continue;
			return cone.level;
		}
		return 0;
	}
	// what hides one from an NPC's sight: the world and what moves, not another NPC nor the player, nor what it sees through (glass) (Source's
	// MASK_BLOCKLOS; its fire holds for an ally in the way, limen::npc::allyInTheWay)
	constexpr uint32_t SIGHT = pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_DYNAMIC;
	bool hides( const pod::PhysicsBody& body ) { return !body.seeThrough; }
	// nothing that blocks sight between its eye and `point` but the one it looks for
	bool clear( limen::Object& self, limen::Object& other, const pod::Vector3f& eye, const pod::Vector3f& point ) {
		const auto to = point - eye;
		const float distance = limen::vector::norm( to );
		if ( distance < 1.0e-3f ) return true;
		const auto* mine = self.hasComponent<pod::PhysicsBody>() ? &self.getComponent<pod::PhysicsBody>() : nullptr;
		const auto hit = limen::physics::rayCast( pod::Ray{ eye, to / distance }, limen::physics::getWorld(), mine && mine->world ? mine : nullptr, distance, ::SIGHT, &::hides );
		return !hit.hit || hit.contact.penetration >= distance - 0.05f || ( hit.body && hit.body->object == &other );
	}
	// seen through an open portal: its image's place on this side (where to aim), when a way from its eye through the portal reaches it
	bool throughPortal( limen::Object& self, limen::Object& other, const State& m, const pod::Vector3f& eye, const pod::Vector3f& point, pod::Vector3f& image, uint8_t& level ) {
		auto& world = limen::physics::getWorld();
		const auto* mine = self.hasComponent<pod::PhysicsBody>() ? &self.getComponent<pod::PhysicsBody>() : nullptr;
		for ( const auto& near : limen::physics::getPortals( world ) ) {
			pod::Portal far;
			if ( !near.partner || near.partner == near.id || !limen::physics::getPortal( world, near.partner, far ) ) continue;
			// (what is beyond `far` is seen where passing `far` into `near` puts it)
			const auto across = limen::physics::through( far, near );
			const auto seen = limen::transform::apply( across, point );
			const auto to = seen - eye;
			const float distance = limen::vector::norm( to );
			if ( distance < 1.0e-3f ) continue;
			// (it faces the eye, and the way goes into it)
			if ( limen::vector::dot( limen::quaternion::rotate( near.orientation, pod::Vector3f{ 0, 0, 1 } ), eye - near.position ) <= 0.0f ) continue;
			const uint8_t cone = ::coneOf( self, m, eye, seen );
			if ( !cone ) continue;
			pod::Ray ray{ eye, to / distance }, last = ray;
			const auto hit = limen::physics::rayCastThrough( ray, world, mine && mine->world ? mine : nullptr, distance + 0.5f, ::SIGHT, &last );
			if ( last.origin == ray.origin ) continue; // (it went through none)
			if ( hit.hit && !( hit.body && hit.body->object == &other ) && hit.contact.penetration < distance - 0.05f ) continue;
			image = seen; level = cone;
			return true;
		}
		return false;
	}
	void look( limen::Object& self, State& m ) {
		const auto eye = limen::NpcBehavior::eyeAt( self );
		for ( auto& k : m.run.known ) k.visible = k.through = false;
		for ( auto* other : npc::actors() ) {
			if ( !other || other == &self || !npc::noticeable( *other ) ) continue;
			const auto regard = npc::regard( self, *other );
			const bool player = ::isPlayer( *other );
			// (it heeds the player and what it hates or fears)
			if ( !::hostile( regard ) && !player ) continue;
			const auto point = npc::eyeOf( *other );
			uint8_t level = ::coneOf( self, m, eye, point );
			pod::Vector3f aim = npc::centreOf( *other );
			bool through = false;
			if ( !level || !::clear( self, *other, eye, point ) ) {
				level = 0;
				pod::Vector3f image;
				if ( m.sight.portals && ::throughPortal( self, *other, m, eye, point, image, level ) ) { aim = image + ( aim - point ); through = true; }
			}
			if ( !level ) continue;
			limen::NpcBehavior::sense( self, other->uid(), level, npc::centreOf( *other ), true, aim );
			if ( auto* k = ::knownOf( m, other->uid() ) ) { k->visible = true; k->through = through; }
			if ( player ) m.run.conditions |= npc::SEE_PLAYER;
			if ( regard.disposition == npc::HATE ) m.run.conditions |= npc::SEE_HATE;
			if ( regard.disposition == npc::FEAR ) m.run.conditions |= npc::SEE_FEAR;
		}
	}
	void listen( limen::Object& self, State& m ) {
		if ( m.hearing.reach <= 0.0f ) return;
		const auto ear = limen::NpcBehavior::eyeAt( self );
		for ( const auto& noise : npc::noises() ) {
			if ( !( noise.kinds & m.hearing.kinds ) || noise.source == self.uid() ) continue;
			if ( limen::vector::norm( noise.at - ear ) > noise.radius * m.hearing.reach ) continue;
			if ( noise.kinds & npc::COMBAT ) m.run.conditions |= npc::HEAR_COMBAT;
			if ( noise.kinds & npc::DANGER ) m.run.conditions |= npc::HEAR_DANGER;
			if ( noise.kinds & npc::WORLD ) m.run.conditions |= npc::HEAR_WORLD;
			if ( noise.kinds & npc::PLAYER ) m.run.conditions |= npc::HEAR_PLAYER;
			if ( noise.kinds & npc::IMPACT ) m.run.conditions |= npc::HEAR_IMPACT;
			// (one it has a stake in is known by it: a fight 3, an impact 2, else 1; heard is not seen, it is no enemy for it)
			auto* source = ::find( noise.source );
			if ( !source || !source->hasComponent<limen::ActorBehavior::State>() || !npc::noticeable( *source ) ) continue;
			const auto regard = npc::regard( self, *source );
			if ( !::hostile( regard ) && !::isPlayer( *source ) ) continue;
			const uint8_t level = ( noise.kinds & ( npc::COMBAT | npc::DANGER ) ) ? 3 : ( noise.kinds & npc::IMPACT ) ? 2 : 1;
			limen::NpcBehavior::sense( self, noise.source, level, noise.at, false );
		}
	}
	// what it knows ages: one lost is followed a while, falls a level at a time, is forgotten; its alertness is the most it knows of one it heeds
	void age( limen::Object& self, State& m ) {
		const double at = ::now();
		uint8_t alert = 0;
		for ( size_t i = 0; i < m.run.known.size(); ) {
			auto& k = m.run.known[i];
			auto* other = ::find( k.uid );
			if ( !other || !npc::noticeable( *other ) || at - k.contact > m.memory.forget ) { m.run.known.erase( m.run.known.begin() + i ); continue; }
			if ( !k.visible && at - k.contact < m.memory.free ) k.at = npc::centreOf( *other );
			while ( k.level > 0 && at - k.since > m.memory.decay[k.level - 1] ) { k.since += m.memory.decay[k.level - 1]; --k.level; }
			if ( k.level == 0 ) k.rising = -1.0;
			// (only what it hates or fears puts it on its guard: Dark's alerting awareness)
			if ( ::hostile( npc::regard( self, *other ) ) ) alert = std::max( alert, k.level );
			++i;
		}
		if ( alert >= 3 ) m.run.peak = 3;
		if ( m.run.peak >= 3 ) alert = std::max( alert, m.memory.floor );
		static const limen::stl::string RISEN[] = { "calm", "alert 1", "alert 2", "alert 3" }, AT[] = { "at 0", "at 1", "at 2", "at 3" };
		if ( alert != m.run.alert ) {
			const uint8_t was = m.run.alert;
			m.run.alert = alert;
			limen::io::fire( self, "OnAlertness", limen::io::Parameter::of( (int32_t) alert ) );
			if ( alert == 3 && was < 3 ) limen::io::fire( self, "OnHighAlert" );
			// what it says as it comes to it (up, or back down to calm), and its chatter there not before its time is up
			if ( m.on && ( alert > was || alert == 0 ) ) limen::npc::line( self, RISEN[std::min<uint8_t>( alert, 3 )] );
			m.run.said.erase( AT[std::min<uint8_t>( was, 3 )] );
		}
		const auto& chatter = AT[std::min<uint8_t>( alert, 3 )];
		if ( const auto line = m.lines.find( chatter ); m.on && line != m.lines.end() ) {
			if ( !m.run.said.count( chatter ) ) m.run.said[chatter] = at + ::againOf( line->second );
			limen::npc::line( self, chatter );
		}
	}
	// its enemy: of those it hates or fears and has seen, known well enough, the most it cares for, in sight, nearest
	void choose( limen::Object& self, State& m ) {
		const auto eye = limen::NpcBehavior::eyeAt( self );
		const auto placed = ::worldOf( self );
		Known* best = nullptr; int32_t bestPriority = 0; float bestDistance = 0.0f;
		for ( auto& k : m.run.known ) {
			if ( k.level < m.memory.engage || k.seen < 0.0 ) continue;
			auto* other = ::find( k.uid );
			if ( !other ) continue;
			const auto regard = npc::regard( self, *other );
			if ( !::hostile( regard ) ) continue;
			const float distance = limen::vector::norm( k.at - eye );
			// (too far up or down off its facing for its aim, Source's floor turret)
			if ( m.sight.pitch > 0.0f && distance > m.sight.near ) {
				const auto local = limen::quaternion::rotate( limen::quaternion::inverse( placed.orientation ), k.aim - eye );
				if ( std::fabs( limen::NpcBehavior::anglesOf( local ).y - m.aim.rest.y ) > m.sight.pitch ) continue;
			}
			const bool better = !best || regard.priority > bestPriority || ( regard.priority == bestPriority && ( ( k.visible && !best->visible ) || ( k.visible == best->visible && ( distance < bestDistance || k.uid == m.run.enemy ) ) ) );
			if ( better ) { best = &k; bestPriority = regard.priority; bestDistance = distance; }
		}
		const size_t was = m.run.enemy;
		// (in its sight at its last think: this think's look has its sight now)
		const bool wasSeen = was && m.run.seen;
		m.run.enemy = best ? best->uid : 0;
		m.run.seen = best && best->visible;
		if ( !m.run.enemy ) { m.run.conditions |= npc::NO_ENEMY; return; }
		auto* enemy = ::find( m.run.enemy );
		if ( m.run.enemy != was ) {
			m.run.conditions |= npc::NEW_ENEMY;
			limen::npc::line( self, "found" );
			limen::io::fire( self, "OnFoundEnemy", {}, m.run.enemy );
			if ( enemy && ::isPlayer( *enemy ) ) limen::io::fire( self, "OnFoundPlayer", {}, m.run.enemy );
		}
		if ( best->visible ) m.run.conditions |= npc::SEE_ENEMY;
		else {
			m.run.conditions |= npc::LOST_ENEMY;
			if ( wasSeen && m.run.enemy == was ) {
				limen::npc::line( self, "lost" );
				limen::io::fire( self, "OnLostEnemy", {}, m.run.enemy );
				if ( enemy && ::isPlayer( *enemy ) ) limen::io::fire( self, "OnLostPlayer", {}, m.run.enemy );
			}
		}
	}

	// ---- aim
	pod::Vector3f facing( limen::Object& self, const State& m ) {
		return limen::quaternion::rotate( ::worldOf( self ).orientation, limen::NpcBehavior::directionOf( m.run.turned ) );
	}
	// its head toward what it looks at, over where its aim is turned (back to it once the look is over), a step at a time; its eyes the rest of the
	// way, quicker; with nothing to look at, the player within its `near` and in front of it
	template<typename F> void lookAbout( limen::Object& self, State& m, float dt, F&& toward ) {
		auto& l = m.run.looking;
		if ( m.look.node.empty() && m.look.eyes.empty() ) return;
		auto* root = ::rootOf( self );
		auto* animator = root ? limen::animator::of( *root ) : nullptr;
		if ( !animator ) return;
		if ( !l.found ) {
			l.found = true;
			const auto& model = limen::graph::modelOf( *root );
			const float restYaw = m.aim.rest.x / DEGREES;
			const pod::Vector3f right = { std::cos( restYaw ), 0, -std::sin( restYaw ) };
			l.node = m.look.node.empty() ? -1 : ::nodeNamed( self, m.look.node );
			if ( l.node >= 0 ) {
				limen::animator::add( model, *animator, l.node );
				l.yawAxis = ::underParent( animator, model, l.node, { 0, 1, 0 } );
				l.pitchAxis = ::underParent( animator, model, l.node, right );
			}
			for ( int32_t n = 0; !m.look.eyes.empty() && n < 8; ++n ) {
				const int32_t node = ::nodeNamed( self, m.look.eyes + std::to_string( n ) );
				if ( node < 0 ) break;
				limen::animator::add( model, *animator, node );
				l.eyes.push_back( { node, ::underParent( animator, model, node, { 0, 1, 0 } ), ::underParent( animator, model, node, right ) } );
			}
		}
		if ( l.node < 0 && l.eyes.empty() ) return;
		// what it looks at: a scene's, else the player near and in front
		limen::Object* target = l.target && ::now() < l.until ? ::find( l.target ) : nullptr;
		if ( !target ) l.target = 0;
		pod::Vector2f wanted = {}; // (off its aim, degrees, the shorter way round)
		const auto off = [&]( limen::Object& at ) {
			pod::Vector2f goal = toward( npc::eyeOf( at ) ) - m.run.turned;
			while ( goal.x > 180.0f ) goal.x -= 360.0f;
			while ( goal.x < -180.0f ) goal.x += 360.0f;
			return goal;
		};
		if ( target && target->hasComponent<pod::Transform<>>() ) wanted = off( *target );
		else if ( m.look.near > 0.0f && !limen::scene::scenes.empty() && !m.run.dead ) {
			auto& player = limen::scene::current().getPlayer().as<limen::Object>();
			if ( &player != &self && limen::vector::norm( npc::eyeOf( player ) - limen::NpcBehavior::eyeAt( self ) ) <= m.look.near ) {
				const auto goal = off( player );
				if ( std::fabs( goal.x ) <= m.look.limits.x + m.look.eyeLimits.x && std::fabs( goal.y ) <= m.look.limits.y + m.look.eyeLimits.y ) wanted = goal;
			}
		}
		const auto step = [&]( float from, float to, float most ) { return from < to ? std::min( to, from + most ) : std::max( to, from - most ); };
		if ( l.node >= 0 ) {
			const pod::Vector2f goal = { std::clamp( wanted.x, -m.look.limits.x, m.look.limits.x ), std::clamp( wanted.y, -m.look.limits.y, m.look.limits.y ) };
			const float most = m.look.speed * dt;
			l.turned = { step( l.turned.x, goal.x, most ), step( l.turned.y, goal.y, most ) };
			animator->turns[l.node] = limen::quaternion::multiply( limen::quaternion::axisAngle( l.yawAxis, l.turned.x / DEGREES ), limen::quaternion::axisAngle( l.pitchAxis, l.turned.y / DEGREES ) );
		}
		if ( !l.eyes.empty() ) {
			// (the rest of the way past its head's turn, three times as quick as it)
			const pod::Vector2f goal = { std::clamp( wanted.x - l.turned.x, -m.look.eyeLimits.x, m.look.eyeLimits.x ), std::clamp( wanted.y - l.turned.y, -m.look.eyeLimits.y, m.look.eyeLimits.y ) };
			const float most = m.look.speed * 3.0f * dt;
			l.eyesTurned = { step( l.eyesTurned.x, goal.x, most ), step( l.eyesTurned.y, goal.y, most ) };
			for ( const auto& eye : l.eyes ) animator->turns[eye.node] = limen::quaternion::multiply( limen::quaternion::axisAngle( eye.yawAxis, l.eyesTurned.x / DEGREES ), limen::quaternion::axisAngle( eye.pitchAxis, l.eyesTurned.y / DEGREES ) );
		}
	}
	// where its aim goes now: its goal by what it aims at, then a step toward it
	void turn( limen::Object& self, State& m, float dt ) {
		const double at = ::now();
		const auto& a = m.aim;
		const auto toward = [&]( const pod::Vector3f& point ) {
			const auto local = limen::quaternion::rotate( limen::quaternion::inverse( ::worldOf( self ).orientation ), point - limen::NpcBehavior::eyeAt( self ) );
			return limen::NpcBehavior::anglesOf( local );
		};
		switch ( m.run.aiming ) {
			case npc::Aim::ENEMY: {
				const auto* k = ::knownOf( m, m.run.enemy );
				if ( k ) m.run.goal = toward( k->visible ? k->aim : k->at );
			} break;
			case npc::Aim::AT: m.run.goal = toward( m.run.aimAt ); break;
			case npc::Aim::AHEAD: m.run.goal = a.rest; break;
			case npc::Aim::SWEEP: m.run.goal = a.rest + pod::Vector2f{ std::sin( (float) at * a.sweepRate.x ) * a.sweep.x, std::sin( (float) at * a.sweepRate.y ) * a.sweep.y }; break;
			case npc::Aim::WILD: if ( at >= m.run.wild ) {
				m.run.goal = a.rest + pod::Vector2f{ a.yawLimits.x + ( a.yawLimits.y - a.yawLimits.x ) * ::uniform(), a.pitchLimits.x + ( a.pitchLimits.y - a.pitchLimits.x ) * ::uniform() };
				m.run.wild = at + 0.1 + 0.2 * ::uniform();
			} break;
			default: break;
		}
		// (its turn off its rest within its limits, the shorter way round)
		float yaw = m.run.goal.x - a.rest.x;
		while ( yaw > 180.0f ) yaw -= 360.0f;
		while ( yaw < -180.0f ) yaw += 360.0f;
		m.run.goal.x = a.rest.x + std::clamp( yaw, a.yawLimits.x, a.yawLimits.y );
		m.run.goal.y = a.rest.y + std::clamp( m.run.goal.y - a.rest.y, a.pitchLimits.x, a.pitchLimits.y );
		// (from where it is turned, the shorter way)
		while ( m.run.goal.x - m.run.turned.x > 180.0f ) m.run.turned.x += 360.0f;
		while ( m.run.goal.x - m.run.turned.x < -180.0f ) m.run.turned.x -= 360.0f;
		// (a share of the way left a second, `follow`, no faster than `speed`: Source's floor turret closes two thirds of the way a twentieth of a
		// second, at most 240 degrees a second; either alone, or neither: at once)
		const auto step = [&]( float from, float to ) {
			float most = a.speed > 0.0f ? a.speed * dt : std::fabs( to - from );
			if ( a.follow > 0.0f ) most = std::min( most, std::fabs( to - from ) * std::min( 1.0f, a.follow * dt ) );
			return from < to ? std::min( to, from + most ) : std::max( to, from - most );
		};
		m.run.turned = { step( m.run.turned.x, m.run.goal.x ), step( m.run.turned.y, m.run.goal.y ) };
		// (kept about its forward, the goal with it)
		while ( m.run.turned.x > 180.0f ) { m.run.turned.x -= 360.0f; m.run.goal.x -= 360.0f; }
		while ( m.run.turned.x <= -180.0f ) { m.run.turned.x += 360.0f; m.run.goal.x += 360.0f; }
		if ( !a.parameters.yaw.empty() || !a.parameters.pitch.empty() ) if ( auto* root = ::rootOf( self ) ) {
			if ( !a.parameters.yaw.empty() ) limen::animator::setParameter( *root, a.parameters.yaw, ( m.run.turned.x - a.rest.x ) * a.parameters.ways.x );
			if ( !a.parameters.pitch.empty() ) limen::animator::setParameter( *root, a.parameters.pitch, ( m.run.turned.y - a.rest.y ) * a.parameters.ways.y );
		}
		::lookAbout( self, m, dt, toward );
		if ( !::bones( self, m ) ) return;
		auto* root = ::rootOf( self );
		auto* animator = root ? limen::animator::of( *root ) : nullptr;
		if ( !animator ) return;
		if ( m.run.yaw >= 0 ) animator->turns[m.run.yaw] = limen::quaternion::axisAngle( m.run.yawAxis, ( m.run.turned.x - a.rest.x ) / DEGREES );
		if ( m.run.pitch >= 0 ) animator->turns[m.run.pitch] = limen::quaternion::axisAngle( m.run.pitchAxis, ( m.run.turned.y - a.rest.y ) / DEGREES );
	}
	// its enemy within its fire's cone of where it faces
	bool inCone( limen::Object& self, State& m ) {
		const auto* k = ::knownOf( m, m.run.enemy );
		if ( !k ) return false;
		const auto eye = limen::NpcBehavior::eyeAt( self );
		const auto to = ( k->visible ? k->aim : k->at ) - eye;
		const float distance = limen::vector::norm( to );
		if ( distance < 1.0e-3f ) return true;
		return limen::vector::dot( to / distance, ::facing( self, m ) ) >= std::cos( m.aim.cone / DEGREES );
	}
	// its body righted while it is let be and slow
	void right( limen::Object& self, State& m, float dt ) {
		if ( m.upright.turn <= 0.0f || m.run.held || !self.hasComponent<pod::PhysicsBody>() ) return;
		auto& body = self.getComponent<pod::PhysicsBody>();
		if ( !body.world || body.inverseMass <= 0.0f ) return;
		if ( limen::vector::norm( body.velocity ) > m.upright.fastest || limen::vector::norm( body.angularVelocity ) * DEGREES > m.upright.spin ) return;
		const auto u = ::up( self );
		const float cosine = std::clamp( u.y, -1.0f, 1.0f );
		if ( cosine > 0.9995f ) return;
		auto axis = limen::vector::cross( u, pod::Vector3f{ 0, 1, 0 } );
		if ( limen::vector::norm( axis ) < 1.0e-4f ) return;
		axis = limen::vector::normalize( axis );
		const float left = std::acos( cosine ), rate = std::min( left * 5.0f, m.upright.turn / DEGREES );
		body.angularVelocity = body.angularVelocity - axis * limen::vector::dot( body.angularVelocity, axis ) + axis * rate;
		self.wake();
		(void) dt;
	}

	// ---- its turn
	// its glow where it is on it, while it is on and alive (held by its uid, moved with it each tick: a camera's lens turns)
	void glow( limen::Object& self, State& m ) {
		if ( m.glow.image.empty() || !m.on || m.run.dead ) {
			if ( m.run.glowing ) { limen::effect::release( self.uid() ); m.run.glowing = false; }
			return;
		}
		const auto at = limen::NpcBehavior::placeAt( self, m.glow.at.node.empty() ? m.eye : m.glow.at );
		limen::effect::Sprite sprite;
		sprite.image = m.glow.image; sprite.size = m.glow.size; sprite.texel = m.glow.texel; sprite.color = m.glow.color;
		sprite.at = at - limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position;
		sprite.blend = limen::renderer::WorldSprite::ADDITIVE; sprite.glow = true;
		limen::effect::hold( self.uid(), sprite );
		m.run.glowing = true;
	}
	// its beam along its aim to what it meets, while it is on and alive (held by its uid: one a tick)
	void beam( limen::Object& self, State& m ) {
		if ( m.beam.image.empty() || !m.on || m.run.dead ) {
			if ( m.run.beaming ) { limen::effect::release( self.uid() ); m.run.beaming = false; }
			return;
		}
		const auto from = limen::NpcBehavior::placeAt( self, m.beam.from ), way = limen::NpcBehavior::facingOf( self );
		const auto* body = self.hasComponent<pod::PhysicsBody>() ? &self.getComponent<pod::PhysicsBody>() : nullptr;
		const auto hit = limen::physics::rayCast( pod::Ray{ from, way }, limen::physics::getWorld(), body && body->world ? body : nullptr, m.beam.range, pod::Collider::MASK_SHOT );
		const float reach = hit.hit && hit.contact.penetration < m.beam.range ? hit.contact.penetration : m.beam.range;
		limen::effect::Strip strip;
		strip.points = { from, from + way * reach };
		strip.colors = { m.beam.color, m.beam.color };
		strip.image = m.beam.image;
		strip.width = m.beam.width;
		limen::effect::holdStrip( self.uid(), std::move( strip ) );
		m.run.beaming = true;
	}
	void release( limen::Object& self, State& m ) {
		m.run.trigger = false;
		if ( auto* weapon = ::weaponOf( self ) ) limen::weapon::trigger( *weapon, 0, false );
	}
	void decide( limen::Object& self, State& m ) {
		// each bids; the one that bids most has its turn, the running one kept on a tie while its schedule goes on
		const limen::npc::Bidder* top = nullptr; float most = 0.0f, current = 0.0f;
		for ( const auto& bidder : m.run.bidders ) {
			const float bid = bidder.bid ? bidder.bid( self ) : 0.0f;
			if ( bidder.name == m.run.bidder ) current = bid;
			if ( bid > most || ( bid == most && bid > 0.0f && bidder.name == m.run.bidder ) ) { most = bid; top = &bidder; }
		}
		const bool running = !m.run.bidder.empty() && m.run.task < m.run.schedule.tasks.size();
		const bool cut = running && ( m.run.conditions & m.run.schedule.interrupts );
		// (one still bidding as much as any goes on; one that no longer bids, or is outbid, stops)
		if ( running && !cut && current > 0.0f && current >= most ) { m.run.bid = current; return; }
		// a new turn: its trigger let go, the winner's schedule from its start
		::release( self, m );
		m.run.bidder.clear(); m.run.schedule = {}; m.run.task = 0; m.run.started = false;
		if ( !top || most <= 0.0f ) return;
		m.run.bidder = top->name;
		m.run.bid = most;
		m.run.schedule = top->schedule ? top->schedule( self ) : limen::npc::Schedule{};
	}
	void work( limen::Object& self, State& m ) {
		const double at = ::now();
		for ( size_t guard = 0; guard < 16 && m.run.task < m.run.schedule.tasks.size(); ++guard ) {
			const auto task = m.run.schedule.tasks[m.run.task];
			const auto* kind = limen::npc::taskOf( task.kind );
			const bool first = !m.run.started;
			if ( first ) { m.run.started = true; m.run.taskSince = at; }
			const auto status = kind ? ( *kind )( self, task, first, (float) ( at - m.run.taskSince ) ) : limen::npc::FAILED;
			if ( !kind ) LIMEN_MSG_ERROR( "NPC {}: no task `{}` (schedule {})", self.name(), task.kind, m.run.schedule.name );
			if ( status == limen::npc::RUNNING ) return;
			if ( status == limen::npc::FAILED ) { m.run.task = m.run.schedule.tasks.size(); m.run.bidder.clear(); ::release( self, m ); return; }
			++m.run.task; m.run.started = false;
		}
		if ( m.run.task >= m.run.schedule.tasks.size() ) { m.run.bidder.clear(); ::release( self, m ); }
	}
	void conditions( limen::Object& self, State& m ) {
		const double at = ::now();
		if ( !m.on ) m.run.conditions |= npc::DISABLED;
		if ( m.run.dead ) m.run.conditions |= npc::DEAD;
		if ( m.run.hurt >= 0.0 && at - m.run.hurt <= std::max( m.think, 0.05f ) * 1.5 ) m.run.conditions |= npc::HURT;
		m.run.tipped = false; m.run.held = false;
		if ( self.hasComponent<pod::PhysicsBody>() ) {
			const auto& body = self.getComponent<pod::PhysicsBody>();
			m.run.held = body.drive.active;
			if ( m.upset > 0.0f && ::up( self ).y < std::cos( m.upset / DEGREES ) ) m.run.tipped = true;
			if ( m.drowns && body.water.kind == pod::Medium::WATER && body.water.submerged > 0.5f ) m.run.tipped = true;
		}
		if ( m.run.tipped ) m.run.conditions |= npc::TIPPED;
		if ( m.run.held ) m.run.conditions |= npc::HELD;
		if ( m.run.enemy && ::inCone( self, m ) ) m.run.conditions |= npc::IN_RANGE;
	}

	// ---- the core's tasks
	void defineTasks() {
		using limen::npc::Status;
		// an activity's clip once (`number` > 0: for so long), done at its end; none such: done
		limen::npc::defineTask( "play", []( limen::Object& self, const limen::npc::Task& task, bool first, float since ) -> Status {
			const auto clip = limen::npc::clipFor( self, task.text );
			if ( clip.empty() ) return limen::npc::DONE;
			if ( first ) limen::npc::play( self, clip );
			const float lasts = task.number > 0.0f ? task.number : limen::npc::length( self, clip );
			return since >= lasts ? limen::npc::DONE : limen::npc::RUNNING;
		} );
		// an activity's clip as what it plays when nothing else does
		limen::npc::defineTask( "loop", []( limen::Object& self, const limen::npc::Task& task, bool, float ) -> Status {
			const auto clip = limen::npc::clipFor( self, task.text );
			if ( clip.empty() ) return limen::npc::DONE;
			limen::npc::play( self, clip, true );
			return limen::npc::DONE;
		} );
		limen::npc::defineTask( "wait", []( limen::Object&, const limen::npc::Task& task, bool, float since ) -> Status { return since >= task.number ? limen::npc::DONE : limen::npc::RUNNING; } );
		// what it aims at: enemy, ahead, sweep, wild, hold
		const auto aimOf = []( const limen::stl::string& text ) {
			if ( text == "enemy" ) return limen::npc::Aim::ENEMY;
			if ( text == "ahead" ) return limen::npc::Aim::AHEAD;
			if ( text == "sweep" ) return limen::npc::Aim::SWEEP;
			if ( text == "wild" ) return limen::npc::Aim::WILD;
			return limen::npc::Aim::HOLD;
		};
		limen::npc::defineTask( "aim", [aimOf]( limen::Object& self, const limen::npc::Task& task, bool, float ) -> Status { limen::npc::aim( self, aimOf( task.text ) ); return limen::npc::DONE; } );
		// aims, done once it faces its goal within `number` degrees (none: its fire's cone), failed after 3 s or with no enemy to face
		limen::npc::defineTask( "face", [aimOf]( limen::Object& self, const limen::npc::Task& task, bool first, float since ) -> Status {
			auto& m = self.getComponent<State>();
			const auto mode = aimOf( task.text );
			if ( first ) limen::npc::aim( self, mode );
			if ( mode == limen::npc::Aim::ENEMY && !m.run.enemy ) return limen::npc::FAILED;
			const float within = task.number > 0.0f ? task.number : m.aim.cone;
			if ( std::fabs( m.run.turned.x - m.run.goal.x ) <= within && std::fabs( m.run.turned.y - m.run.goal.y ) <= within && since > 0.0f ) return limen::npc::DONE;
			return since > 3.0f ? limen::npc::FAILED : limen::npc::RUNNING;
		} );
		// its trigger held (`wild`: whatever it faces), for `number` seconds or until its turn ends
		limen::npc::defineTask( "fire", []( limen::Object& self, const limen::npc::Task& task, bool first, float since ) -> Status {
			if ( first ) limen::npc::trigger( self, true, task.text != "wild" );
			if ( task.number > 0.0f && since >= task.number ) { limen::npc::trigger( self, false ); return limen::npc::DONE; }
			return limen::npc::RUNNING;
		} );
		limen::npc::defineTask( "release", []( limen::Object& self, const limen::npc::Task&, bool, float ) -> Status { limen::npc::trigger( self, false ); return limen::npc::DONE; } );
		limen::npc::defineTask( "say", []( limen::Object& self, const limen::npc::Task& task, bool, float ) -> Status { if ( !task.text.empty() ) limen::sound::play( self, task.text, { .mix = "voice" } ); return limen::npc::DONE; } );
		// its line for an event (`number` > 0: at once, its quiet over)
		limen::npc::defineTask( "line", []( limen::Object& self, const limen::npc::Task& task, bool, float ) -> Status { limen::npc::line( self, task.text, task.number > 0.0f ); return limen::npc::DONE; } );
		limen::npc::defineTask( "output", []( limen::Object& self, const limen::npc::Task& task, bool, float ) -> Status { limen::io::fire( self, task.text, {}, self.getComponent<State>().run.enemy ); return limen::npc::DONE; } );
		limen::npc::defineTask( "skin", []( limen::Object& self, const limen::npc::Task& task, bool, float ) -> Status { if ( self.hasComponent<limen::AnimatedBehavior::State>() ) limen::AnimatedBehavior::setSkin( self, (int32_t) task.number ); return limen::npc::DONE; } );
		limen::npc::defineTask( "die", []( limen::Object& self, const limen::npc::Task&, bool, float ) -> Status { limen::npc::kill( self ); return limen::npc::DONE; } );
	}
	static limen::init::Registration npcSetup( []{
		limen::property::bind<limen::NpcBehavior::State>( []( limen::Entity& e, const limen::property::Property& p ) { if ( p.changes & limen::NpcBehavior::ON ) e.wake(); } );
		::defineTasks();
	} );
}

// ---- limen::npc's, on an NPC
void limen::npc::offer( limen::Object& self, const Bidder& bidder ) {
	auto& bidders = this->getComponent<State>().run.bidders;
	for ( auto& b : bidders ) if ( b.name == bidder.name ) { b = bidder; return; }
	bidders.emplace_back( bidder );
	self.wake();
}
void limen::npc::withdraw( limen::Object& self, const limen::stl::string& name ) {
	auto& bidders = this->getComponent<State>().run.bidders;
	bidders.erase( std::remove_if( bidders.begin(), bidders.end(), [&]( const Bidder& b ) { return b.name == name; } ), bidders.end() );
}
void limen::npc::aim( limen::Object& self, Aim mode, const pod::Vector3f& at ) {
	auto& m = this->getComponent<State>();
	m.run.aiming = mode;
	m.run.aimAt = at;
	if ( mode == Aim::WILD ) m.run.wild = -1.0;
	self.wake();
}
void limen::npc::trigger( limen::Object& self, bool down, bool aimed ) {
	auto& m = this->getComponent<State>();
	m.run.trigger = down;
	m.run.aimedOnly = aimed;
	if ( !down ) if ( auto* weapon = ::weaponOf( self ) ) limen::weapon::trigger( *weapon, 0, false );
	self.wake();
}
limen::Object* limen::npc::allyInTheWay( limen::Object& self ) {
	if ( !self.hasComponent<State>() ) return nullptr;
	auto& m = this->getComponent<State>();
	const auto* k = ::knownOf( m, m.run.enemy );
	if ( !k ) return nullptr;
	const auto eye = limen::NpcBehavior::eyeAt( self );
	const auto to = ( k->visible ? k->aim : k->at ) - eye;
	const float distance = limen::vector::norm( to );
	if ( distance < 1.0e-3f ) return nullptr;
	const auto* mine = self.hasComponent<pod::PhysicsBody>() ? &self.getComponent<pod::PhysicsBody>() : nullptr;
	const auto hit = limen::physics::rayCast( pod::Ray{ eye, to / distance }, limen::physics::getWorld(), mine && mine->world ? mine : nullptr, distance, pod::Collider::CATEGORY_CHARACTER );
	auto* other = hit.hit && hit.body ? hit.body->object : nullptr;
	if ( !other || other->uid() == m.run.enemy || !other->hasComponent<limen::ActorBehavior::State>() ) return nullptr;
	return npc::regard( self, *other ).disposition == npc::LIKE ? other : nullptr;
}
bool limen::npc::muzzle( limen::Object& self, pod::Transform<>& eye, pod::Vector3f& at ) {
	if ( !self.hasComponent<State>() ) return false;
	auto& m = this->getComponent<State>();
	eye.position = limen::NpcBehavior::eyeAt( self );
	const auto way = ::facing( self, m );
	eye.orientation = limen::quaternion::lookAt( way, std::fabs( way.y ) < 0.99f ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 0, 0, 1 } );
	at = m.muzzles.empty() ? eye.position : ::placeOf( self, m.muzzles[m.run.muzzle++ % m.muzzles.size()] );
	return true;
}
limen::Object* limen::npc::animatorOf( limen::Object& self ) {
	if ( self.hasComponent<limen::AnimatedBehavior::State>() || limen::graph::instanceOf( std::as_const( self ) ) ) return &self;
	limen::Object* root = nullptr;
	return limen::graph::nodeOf( self, &root ) && root ? root : nullptr;
}
void limen::npc::look( limen::Object& self, size_t target, float seconds ) {
	if ( !self.hasComponent<State>() ) return;
	auto& l = this->getComponent<State>().run.looking;
	l.target = target;
	l.until = ::now() + std::max( 0.0f, seconds );
	self.wake();
}
bool limen::npc::gesture( limen::Object& self, const limen::stl::string& clip ) {
	auto* root = limen::npc::animatorOf( self );
	const auto name = limen::npc::clipFor( self, clip );
	return root && !name.empty() && limen::animator::overlay( *root, name );
}
bool limen::npc::play( limen::Object& self, const limen::stl::string& clip, bool loops ) {
	if ( clip.empty() ) return false;
	// (a one-off that moves it: taken along as it plays, limen::NpcBehavior::locomote; another one-off ends it)
	if ( !loops && self.hasComponent<State>() ) {
		auto& carried = this->getComponent<State>().run.carried;
		carried = {};
		pod::Vector4f at = {};
		if ( auto* root = limen::npc::animatorOf( self ); root && limen::animator::motionOf( *root, clip, 0.0f, at ) ) {
			carried.clip = clip; carried.since = ::now(); carried.at = at;
			carried.length = limen::animator::length( *root, clip );
		}
	}
	if ( self.hasComponent<limen::AnimatedBehavior::State>() ) { if ( loops ) limen::AnimatedBehavior::setDefault( self, clip ); else limen::AnimatedBehavior::play( self, clip ); return true; }
	if ( limen::graph::instanceOf( std::as_const( self ) ) ) return loops ? limen::animator::play( self, clip, clip ) : limen::animator::play( self, clip );
	// (a node of a bigger graph: on its skin)
	limen::Object* root = nullptr;
	const auto* node = limen::graph::nodeOf( self, &root );
	const int32_t skin = node && root ? node->skin : -1;
	if ( skin < 0 ) return false;
	auto* m = self.hasComponent<State>() ? &this->getComponent<State>() : nullptr;
	if ( loops && m ) m->run.looping = clip;
	// (what it loops waits for a one-off playing to end, as what it plays when nothing else does)
	if ( loops && limen::animator::followOn( *root, skin, clip ) ) return true;
	return limen::animator::playOn( *root, skin, clip, loops, 0.0f, loops || !m ? limen::stl::string() : m->run.looping );
}
float limen::npc::length( limen::Object& self, const limen::stl::string& clip ) {
	if ( clip.empty() ) return 0.0f;
	auto* root = limen::npc::animatorOf( self );
	return root ? limen::animator::length( *root, clip ) : 0.0f;
}
limen::stl::string limen::npc::activityOf( limen::Object& self, const limen::stl::string& activity ) {
	auto* weapon = ::weaponOf( self );
	if ( !weapon || !weapon->hasComponent<limen::WeaponBehavior::State>() ) return activity;
	const auto& instead = weapon->getComponent<limen::WeaponBehavior::State>().activities;
	const auto found = instead.find( activity );
	if ( found == instead.end() ) return activity;
	// (one it has no clips of: its own, as Source's TranslateActivity falls back)
	if ( self.hasComponent<State>() ) {
		const auto& activities = this->getComponent<State>().activities;
		if ( const auto clips = activities.find( found->second ); clips != activities.end() && !clips->second.empty() ) return found->second;
	}
	return limen::npc::length( self, found->second ) > 0.0f ? found->second : activity;
}
limen::stl::string limen::npc::clipFor( limen::Object& self, const limen::stl::string& wanted ) {
	if ( wanted.empty() ) return "";
	const auto activity = limen::npc::activityOf( self, wanted );
	if ( self.hasComponent<State>() ) {
		const auto& activities = this->getComponent<State>().activities;
		if ( const auto found = activities.find( activity ); found != activities.end() && !found->second.empty() ) return found->second[(size_t) ( ::uniform() * found->second.size() ) % found->second.size()];
	}
	return limen::npc::length( self, activity ) > 0.0f ? activity : "";
}
limen::Object* limen::npc::enemy( limen::Object& self ) { return self.hasComponent<State>() ? ::find( this->getComponent<State>().run.enemy ) : nullptr; }
void limen::npc::kill( limen::Object& self, size_t killer ) {
	if ( self.hasComponent<limen::HealthBehavior::State>() && !self.getComponent<limen::HealthBehavior::State>().run.dead ) { limen::HealthBehavior::set( self, 0.0f, killer ); }
	else if ( self.hasComponent<State>() && !this->getComponent<State>().run.dead ) limen::io::fire( self, "OnDeath", {}, killer );
	if ( !self.hasComponent<State>() ) return;
	auto& m = this->getComponent<State>();
	if ( !m.run.dead ) {
		// (what it was saying cut short by its last words)
		limen::npc::line( self, "die", true );
		if ( !m.death.sound.empty() ) limen::sound::play( self, m.death.sound );
		if ( m.death.skin >= 0 && self.hasComponent<limen::AnimatedBehavior::State>() ) limen::AnimatedBehavior::setSkin( self, m.death.skin );
	}
	m.run.dead = true;
	::release( self, m );
	m.run.bidder.clear(); m.run.schedule = {}; m.run.task = 0;
	self.wake();
}

namespace {
	// who is talking (said a line, its quiet not yet over), and where: allies keep apart from it
	struct Talker { size_t uid; double until; pod::Vector3f at; };
	limen::stl::vector<Talker>& talkers() { static auto* list = new limen::stl::vector<Talker>; return *list; }
	bool allyTalking( limen::Object& self, float apart, double at ) {
		auto& list = talkers();
		const auto here = ::worldOf( self ).position;
		for ( size_t i = 0; i < list.size(); ) {
			if ( list[i].until <= at ) { list[i] = list.back(); list.pop_back(); continue; }
			auto* other = list[i].uid != self.uid() ? ::find( list[i].uid ) : nullptr;
			if ( other && limen::vector::norm( list[i].at - here ) <= apart && limen::npc::regard( self, *other ).disposition == limen::npc::LIKE ) return true;
			++i;
		}
		return false;
	}
}
void limen::npc::line( limen::Object& self, const limen::stl::string& event, bool force ) {
	if ( !self.hasComponent<State>() ) return;
	auto& m = this->getComponent<State>();
	const auto found = m.lines.find( event );
	if ( m.silent || found == m.lines.end() || found->second.sounds.empty() ) return;
	const auto& line = found->second;
	const double at = ::now();
	auto& again = m.run.said[event];
	if ( !force ) {
		// (quiet, or saying something that matters as much; not this one so soon; not where an ally is talking; not this time)
		if ( at < m.run.talked && line.priority <= m.run.saying.priority ) return;
		if ( at < again ) return;
		if ( m.apart > 0.0f && ::allyTalking( self, m.apart, at ) ) return;
		if ( line.chance < 1.0f && ::uniform() >= line.chance ) { again = at + ::againOf( line ); return; }
	}
	if ( at < m.run.talked && !m.run.saying.file.empty() ) limen::sound::stop( self, m.run.saying.file );
	m.run.saying.file = limen::sound::play( self, line.sounds[(size_t) ( ::uniform() * line.sounds.size() ) % line.sounds.size()], { .mix = "voice" } );
	m.run.saying.priority = line.priority;
	m.run.talked = at + line.quiet;
	again = at + ::againOf( line );
	if ( m.apart > 0.0f ) talkers().push_back( Talker{ self.uid(), m.run.talked, ::worldOf( self ).position } );
}
bool limen::npc::walks( limen::Object& self ) { return self.hasComponent<State>() && this->getComponent<State>().move.motor != "none"; }
bool limen::npc::ready( limen::Object& self ) { return self.hasComponent<State>() && this->getComponent<State>().run.ready; }

// ---- NpcBehavior's
pod::Vector2f limen::NpcBehavior::anglesOf( const pod::Vector3f& d ) {
	return { std::atan2( d.x, d.z ) * DEGREES, -std::atan2( d.y, std::sqrt( d.x * d.x + d.z * d.z ) ) * DEGREES };
}
pod::Vector3f limen::NpcBehavior::directionOf( const pod::Vector2f& angles ) {
	const float yaw = angles.x / DEGREES, pitch = angles.y / DEGREES;
	return { std::sin( yaw ) * std::cos( pitch ), -std::sin( pitch ), std::cos( yaw ) * std::cos( pitch ) };
}
pod::Vector3f limen::NpcBehavior::eyeAt( limen::Object& self ) {
	const auto& m = this->getComponent<State>();
	if ( !m.eye.node.empty() || m.eye.offset != pod::Vector3f{} ) return ::placeOf( self, m.eye );
	const auto offset = self.hasComponent<limen::ActorBehavior::State>() ? self.getComponent<limen::ActorBehavior::State>().eye : pod::Vector3f{ 0, 1.6f, 0 };
	return limen::transform::apply( ::worldOf( self ), offset );
}
pod::Vector3f limen::NpcBehavior::placeAt( limen::Object& self, const Place& place ) { return ::placeOf( self, place ); }
bool limen::NpcBehavior::move( limen::Object& self, const limen::stl::string& name, const pod::Vector3f& offset ) {
	auto* root = ::rootOf( self );
	auto* animator = root ? limen::animator::of( *root ) : nullptr;
	const int32_t node = ::nodeNamed( self, name );
	if ( !animator || node < 0 ) return false;
	const auto& model = limen::graph::modelOf( *root );
	limen::animator::add( model, *animator, node );
	// (its model's offset in its parent's space)
	const float length = limen::vector::norm( offset );
	animator->moves[node] = length > 0.0f ? ::underParent( animator, model, node, offset / length ) * length : pod::Vector3f{};
	return true;
}
pod::Vector3f limen::NpcBehavior::facingOf( limen::Object& self ) { return ::facing( self, this->getComponent<State>() ); }
void limen::NpcBehavior::sense( limen::Object& self, size_t uid, uint8_t level, const pod::Vector3f& at, bool seen, const pod::Vector3f& aim ) {
	auto& m = this->getComponent<State>();
	level = std::min( level, m.memory.most );
	if ( !uid || !level ) return;
	const double t = ::now();
	auto* k = ::knownOf( m, uid );
	if ( !k ) { m.run.known.emplace_back( Known{ uid } ); k = &m.run.known.back(); k->since = t; }
	// its reaction: a first sense past 1 starts it; within `near` none (Dark's toTwo, toThree; Source's reaction delay, shorter when alert)
	if ( level >= 2 && level > k->level ) {
		if ( k->rising < 0.0 ) k->rising = t;
		const float waited = (float) ( t - k->rising );
		auto* other = ::find( uid );
		const bool close = other && m.memory.near > 0.0f && limen::vector::norm( at - eyeAt( self ) ) <= m.memory.near;
		if ( !close ) {
			const float toThree = m.run.alert >= 2 ? m.memory.alerted : m.memory.reaction;
			if ( level == 3 && waited < toThree ) level = waited >= m.memory.moderate ? 2 : 1;
			if ( level == 2 && waited < m.memory.moderate ) level = 1;
			if ( level <= k->level ) level = k->level;
			// (it looks again as its reaction is due)
			self.wakeAt( t + std::max( 0.01, (double) std::min( toThree, m.memory.moderate > 0.0f ? m.memory.moderate : toThree ) - waited ) );
		}
	}
	if ( level >= k->level ) { k->level = level; k->since = t; }
	k->peak = std::max( k->peak, k->level );
	k->contact = t;
	k->at = at;
	if ( seen ) { k->seen = t; k->aim = aim; }
}
void limen::NpcBehavior::hurt( limen::Object& self, float amount, size_t attacker ) {
	auto& m = this->getComponent<State>();
	if ( m.run.dead || amount <= 0.0f ) return;
	m.run.hurt = m.run.provoked = ::now();
	m.run.hurtBy = m.run.provokedBy = attacker;
	limen::npc::line( self, "hurt" );
	auto* by = ::find( attacker );
	if ( m.memory.hurts && by && by != &self && by->hasComponent<limen::ActorBehavior::State>() ) {
		const auto at = npc::centreOf( *by );
		sense( self, attacker, 3, at, false );
		// (one that hurt it is known first hand: it may be its enemy)
		if ( auto* k = ::knownOf( m, attacker ) ) if ( k->seen < 0.0 ) { k->seen = ::now(); k->aim = at; }
		// (and to its allies that see it hurt, within its reach: provoked as it is, where the one that did it is known to them)
		if ( m.memory.shared > 0.0f ) {
			const auto centre = npc::centreOf( self );
			for ( auto* other : npc::actors() ) {
				if ( !other || other == &self || other == by || !other->hasComponent<State>() || !npc::noticeable( *other ) ) continue;
				auto& o = other->getComponent<State>();
				if ( !o.on || !o.memory.hurts || npc::regard( *other, self ).disposition != npc::LIKE || limen::vector::norm( npc::centreOf( *other ) - centre ) > m.memory.shared ) continue;
				if ( !::clear( *other, self, npc::eyeOf( *other ), centre ) ) continue;
				o.run.provoked = ::now(); o.run.provokedBy = attacker;
				// (told of it as a squad's are, Source's CAI_Squad::UpdateEnemyMemory: known as the one hurt knows it, where it was, its enemy with no
				// reaction of its own to wait out, whether it sees it or not)
				auto* k = ::knownOf( o, attacker );
				if ( !k ) { o.run.known.emplace_back( Known{ attacker } ); k = &o.run.known.back(); k->since = ::now(); }
				const uint8_t level = std::min<uint8_t>( 3, o.memory.most );
				if ( level > k->level ) { k->level = level; k->since = ::now(); }
				k->peak = std::max( k->peak, k->level );
				k->contact = ::now(); k->at = at;
				if ( k->seen < 0.0 ) { k->seen = ::now(); k->aim = at; }
				other->wake();
			}
		}
	}
	self.wake();
}

void limen::NpcBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	m.run.turned = m.run.goal = m.aim.rest;
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	using Kind = limen::io::Kind;
	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	in( "Enable", Kind::NONE, "it senses and acts", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "npc.on", true ); } );
	in( "Disable", Kind::NONE, "it neither senses nor acts", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "npc.on", false ); } );
	in( "Toggle", Kind::NONE, "Enable if off, else Disable", []( limen::Entity& e, const limen::io::Message& ) { limen::property::set( e, "npc.on", !e.getComponent<State>().on ); } );
	// "who disposition priority" (Source's SetRelationship: "player D_HT 99")
	in( "SetRelationship", Kind::STRING, "how it regards one: who, hate/fear/like/neutral, priority", []( limen::Entity& e, const limen::io::Message& message ) {
		const auto parts = limen::string::split( limen::string::trim( message.parameter.string() ), " " );
		if ( parts.size() < 2 ) return;
		limen::NpcBehavior::Regard regard; regard.who = parts[0]; regard.disposition = parts[1];
		limen::npc::Disposition d;
		if ( !limen::npc::dispositionNamed( regard.disposition, d ) ) return;
		regard.disposition = limen::npc::nameOf( d );
		if ( parts.size() > 2 ) regard.priority = std::atoi( parts[2].c_str() );
		auto& relations = e.getComponent<State>().relations;
		for ( auto& r : relations ) if ( r.who == regard.who ) { r = regard; return; }
		relations.emplace_back( regard );
	} );
	if ( m.falls ) in( "Ragdoll", Kind::NONE, "it stops and falls (its body held still moves)", []( limen::Entity& e, const limen::io::Message& ) {
		limen::property::set( e, "npc.on", false );
		limen::property::set( e, "physics.still", false );
	} );
	const auto out = [&]( const char* name, Kind kind, const char* description ) { limen::io::declare( self, limen::io::Output{ name, kind, description } ); };
	out( "OnFoundEnemy", Kind::NONE, "it took an enemy (activator: it)" );
	out( "OnLostEnemy", Kind::NONE, "its enemy went out of its sight" );
	out( "OnFoundPlayer", Kind::NONE, "it took the player for its enemy" );
	out( "OnLostPlayer", Kind::NONE, "the player, its enemy, went out of its sight" );
	out( "OnAlertness", Kind::INT, "its alertness changed (0 to 3)" );
	out( "OnHighAlert", Kind::NONE, "its alertness came to 3" );
	if ( !self.hasComponent<limen::HealthBehavior::State>() ) out( "OnDeath", Kind::NONE, "it died" );
	self.wake();
}
void limen::NpcBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	const double at = ::now();
	const float dt = m.run.aimed < 0.0 ? 0.0f : (float) std::min( 0.25, at - m.run.aimed );
	m.run.aimed = at;
	if ( self.hasComponent<limen::HealthBehavior::State>() && self.getComponent<limen::HealthBehavior::State>().run.dead && !m.run.dead ) limen::npc::kill( self );
	if ( m.run.dead ) {
		// (its behaviours' own a last time; its beam put out)
		for ( const auto& bidder : m.run.bidders ) if ( bidder.tick ) bidder.tick( self );
		::beam( self, m );
		::glow( self, m );
		this->sleepAt( limen::scene::SLEEP_NPC, token );
		return;
	}
	::right( self, m, dt );
	// its thinks: its senses at their rate, what it knows aged, its conditions, the bids, its tasks
	const float interval = m.run.alert > 0 || m.run.enemy || !m.run.bidder.empty() ? m.think : m.idle;
	if ( m.run.thought < 0.0 || at - m.run.thought >= interval - 1.0e-4 ) {
		m.run.thought = at;
		m.run.conditions = 0;
		if ( m.on && !m.frozen ) {
			if ( m.run.looked < 0.0 || at - m.run.looked >= m.sight.every - 1.0e-4 ) { m.run.looked = at; ::look( self, m ); }
			::listen( self, m );
		}
		::age( self, m );
		::choose( self, m );
		::conditions( self, m );
		::decide( self, m );
		::work( self, m );
	}
	// its skin for how alert it is, as that changes (once its model is in to take it)
	if ( !m.skins.empty() && m.run.dressed != (int32_t) m.run.alert && self.hasComponent<limen::AnimatedBehavior::State>() ) {
		const int32_t skin = m.skins[std::min<size_t>( m.run.alert, m.skins.size() - 1 )];
		if ( skin < 0 || limen::AnimatedBehavior::setSkin( self, skin ) ) m.run.dressed = (int32_t) m.run.alert;
	}
	// its going, its aim each frame it turns; its behaviours' own each tick; its trigger as its aim allows
	limen::NpcBehavior::locomote( self, dt );
	::turn( self, m, dt );
	for ( const auto& bidder : m.run.bidders ) if ( bidder.tick ) bidder.tick( self );
	::beam( self, m );
	::glow( self, m );
	if ( auto* weapon = ::weaponOf( self ) ) limen::weapon::trigger( *weapon, 0, m.run.trigger && ( !m.run.aimedOnly || ( m.run.enemy && ::inCone( self, m ) && !( m.aim.spares && npc::allyInTheWay( self ) ) ) ) );
	const bool turning = std::fabs( m.run.turned.x - m.run.goal.x ) > 0.01f || std::fabs( m.run.turned.y - m.run.goal.y ) > 0.01f || m.run.aiming == npc::Aim::SWEEP || m.run.aiming == npc::Aim::WILD || m.run.aiming == npc::Aim::ENEMY;
	const double next = m.run.thought + ( m.run.alert > 0 || m.run.enemy || !m.run.bidder.empty() ? m.think : m.idle );
	// (each tick while it goes, or its body still moves of its own going)
	const bool going = m.run.move.status == npc::Going::GOING || ( !m.run.move.playing.empty() && self.hasComponent<pod::PhysicsBody>() && limen::vector::norm( pod::Vector3f{ self.getComponent<pod::PhysicsBody>().velocity.x, 0.0f, self.getComponent<pod::PhysicsBody>().velocity.z } ) > 0.05f );
	if ( going ) { this->stayAwake( limen::scene::SLEEP_NPC ); return; }
	// (its beam seen moving: each frame while it turns, as Source's client draws a turret's laser from its turning bones)
	if ( turning && m.run.beaming ) { this->stayAwake( limen::scene::SLEEP_NPC ); return; }
	this->sleepUntil( limen::scene::SLEEP_NPC, token, turning || m.run.trigger ? std::min( next, at + AIMING ) : next );
}
static limen::init::Registration NpcBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::NpcBehavior::tick, limen::scene::SLEEP_NPC ); } );
// `npc`: each NPC, how alert it is, its enemy, what it does; `npc <name or uid>`: and what it knows
static limen::init::Registration NpcCommands( []{
	limen::console::registerCommand( "npc", "the NPCs: npc [name or uid] | npc hurt <name or uid> <amount> (by the player) | npc goto <name or uid> <x> <y> <z> [run]", []( const limen::stl::vector<limen::stl::string>& args ) -> limen::stl::string {
		limen::stl::string out;
		// (one sent somewhere, as a task of its would: what it does there is its schedule's)
		if ( args.size() >= 5 && args[0] == "goto" ) {
			for ( auto* actor : limen::npc::actors() ) if ( actor && ( actor->name() == args[1] || std::to_string( actor->uid() ) == args[1] ) ) {
				const pod::Vector3f at = { (float) std::atof( args[2].c_str() ), (float) std::atof( args[3].c_str() ), (float) std::atof( args[4].c_str() ) };
				const auto going = limen::npc::moveTo( *actor, at, args.size() >= 6 && args[5] == "run" );
				return FMT_FORMAT( "{} going: {}", actor->uid(), (int) going );
			}
			return "no such NPC";
		}
		// (one hurt by the player, as a shot of its would)
		if ( args.size() >= 3 && args[0] == "hurt" ) {
			for ( auto* actor : limen::npc::actors() ) if ( actor && ( actor->name() == args[1] || std::to_string( actor->uid() ) == args[1] ) ) {
				const size_t player = limen::scene::scenes.empty() ? 0 : limen::scene::current().getPlayer().uid();
				limen::damage::apply( *actor, (float) std::atof( args[2].c_str() ), limen::damage::BULLET, player, player );
				return FMT_FORMAT( "{} hurt {}", actor->uid(), args[2] );
			}
			return "no such NPC";
		}
		const auto named = args.empty() ? limen::stl::string() : args[0];
		for ( auto* actor : limen::npc::actors() ) {
			if ( !actor || !actor->hasComponent<State>() ) continue;
			auto& self = *actor;
			if ( !named.empty() && self.name() != named && std::to_string( self.uid() ) != named ) continue;
			const auto& m = self.getComponent<State>();
			const auto at = limen::transform::flatten( self.getComponent<pod::Transform<>>() ).position;
			out += FMT_FORMAT( "{} #{} [{}] at ({:.2f}, {:.2f}, {:.2f}) {}alert {} enemy {} {} task {}/{} aim ({:.1f}, {:.1f}) to ({:.1f}, {:.1f}){}{}\n", self.name(), self.uid(),
				self.hasComponent<limen::ActorBehavior::State>() ? self.getComponent<limen::ActorBehavior::State>().faction : limen::stl::string(), at.x, at.y, at.z,
				m.run.dead ? "dead " : !m.on ? "off " : "", m.run.alert, m.run.enemy, m.run.bidder.empty() ? limen::stl::string( "-" ) : m.run.bidder + "/" + m.run.schedule.name,
				m.run.task, m.run.schedule.tasks.size(), m.run.turned.x, m.run.turned.y, m.run.goal.x, m.run.goal.y, m.run.tipped ? " tipped" : "", m.run.held ? " held" : !m.run.ready ? " closed" : "" );
			if ( named.empty() ) continue;
			auto* root = ::rootOf( self );
			auto* animator = root ? limen::animator::of( *root ) : nullptr;
			out += FMT_FORMAT( "  look: head node {} turned ({:.1f}, {:.1f}), {} eyes turned ({:.1f}, {:.1f}), target #{}\n", m.run.looking.node, m.run.looking.turned.x, m.run.looking.turned.y, m.run.looking.eyes.size(), m.run.looking.eyesTurned.x, m.run.looking.eyesTurned.y, m.run.looking.target );
			out += FMT_FORMAT( "  aim nodes yaw {} ({}) pitch {}; its graph's root #{}, animator {}, turns {}, moves {}\n", m.run.yaw, m.aim.yaw, m.run.pitch, root ? root->uid() : 0, animator ? "yes" : "no",
				animator ? animator->turns.size() : 0, animator ? animator->moves.size() : 0 );
			if ( animator ) out += FMT_FORMAT( "  animating {} at {:.2f}s{}, {} queued, {} joints, {} skins, {} players{}\n", animator->timed.empty() ? limen::stl::string( "nothing" ) : animator->timed, animator->time,
				animator->loop ? " looped" : "", animator->sequence.size(), animator->joints.size(), animator->skinned.size(), animator->players.size(), animator->ragdolled ? ", ragdolled" : "" );
			const auto muzzleAt = m.muzzles.empty() ? limen::NpcBehavior::eyeAt( self ) : ::placeOf( self, m.muzzles.front() ), eyeAt = limen::NpcBehavior::eyeAt( self );
			const auto facing = limen::NpcBehavior::facingOf( self );
			out += FMT_FORMAT( "  eye ({:.2f}, {:.2f}, {:.2f}) facing ({:.3f}, {:.3f}, {:.3f}) muzzle ({:.2f}, {:.2f}, {:.2f})", eyeAt.x, eyeAt.y, eyeAt.z, facing.x, facing.y, facing.z, muzzleAt.x, muzzleAt.y, muzzleAt.z );
			if ( !m.beam.image.empty() ) { const auto from = limen::NpcBehavior::placeAt( self, m.beam.from ); out += FMT_FORMAT( " beam from ({:.2f}, {:.2f}, {:.2f})", from.x, from.y, from.z ); }
			out += "\n";
			{
				static const char* const GOING[] = { "still", "going", "arrived", "no way", "stuck" };
				const auto& go = m.run.move;
				out += FMT_FORMAT( "  going {} to ({:.2f}, {:.2f}, {:.2f}) step {}/{}{} playing {}\n", GOING[(int) go.status], go.goal.x, go.goal.y, go.goal.z, go.next, go.path.steps.size(), go.running ? " running" : "", go.playing );
				if ( go.next < go.path.steps.size() ) out += FMT_FORMAT( "  next step at ({:.2f}, {:.2f}, {:.2f}), {} more\n", go.path.steps[go.next].at.x, go.path.steps[go.next].at.y, go.path.steps[go.next].at.z, go.path.steps.size() - go.next - 1 );
				if ( ::now() < m.run.talked ) out += FMT_FORMAT( "  saying {} (priority {}) {:.1f} s more\n", m.run.saying.file.empty() ? limen::stl::string( "(nothing played)" ) : m.run.saying.file, m.run.saying.priority, m.run.talked - ::now() );
			}
			auto* weapon = ::weaponOf( self );
			out += FMT_FORMAT( "  in hand: {}; items: {}\n", weapon ? weapon->name() : limen::stl::string( "none" ), self.hasComponent<limen::InventoryBehavior::State>() ? limen::inventory::items( self ).size() : 0 );
			for ( const auto& [ activity, clips ] : m.activities ) for ( const auto& clip : clips ) out += FMT_FORMAT( "  {}: {} {:.2f}s\n", activity, clip, limen::npc::length( self, clip ) );
			for ( const auto& k : m.run.known ) out += FMT_FORMAT( "  knows #{} at {} (peak {}) {} seen {:.2f}s ago at ({:.2f}, {:.2f}, {:.2f})\n", k.uid, k.level, k.peak, k.visible ? ( k.through ? "in sight through a portal," : "in sight," ) : "unseen,",
				k.seen < 0.0 ? -1.0 : ::now() - k.seen, k.at.x, k.at.y, k.at.z );
		}
		return out.empty() ? limen::stl::string( "no NPCs" ) : out;
	} );
} );
void limen::NpcBehavior::render( limen::Object& self ) {}
void limen::NpcBehavior::destroy( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	if ( m.run.beaming ) { limen::effect::release( self.uid() ); m.run.beaming = false; }
	m.run.bidders.clear();
	auto* root = ::rootOf( self );
	if ( auto* animator = root ? limen::animator::of( *root ) : nullptr ) {
		// (its own turns: another's in the same graph keep theirs)
		if ( m.run.yaw >= 0 ) animator->turns.erase( m.run.yaw );
		if ( m.run.pitch >= 0 ) animator->turns.erase( m.run.pitch );
	}
}
#undef this

// its record: how alert it is, dead, its aim, what it knows (its schedule is bid for again)
void limen::NpcBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 1 );
	writer.u8( run.alert ); writer.u8( run.peak ); writer.u8( run.dead ? 1 : 0 );
	writer.f32( run.turned.x ); writer.f32( run.turned.y );
	writer.u32( (uint32_t) run.known.size() );
	const double t = ::now();
	for ( const auto& k : run.known ) {
		writer.entity( k.uid ); writer.u8( k.level ); writer.u8( k.peak );
		writer.f32( (float) ( t - k.since ) ); writer.f32( (float) ( t - k.contact ) ); writer.f32( k.seen < 0.0 ? -1.0f : (float) ( t - k.seen ) );
		writer.vec3( k.at ); writer.vec3( k.aim );
	}
	writer.entity( run.enemy );
}
void limen::NpcBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	run.alert = reader.u8(); run.peak = reader.u8(); run.dead = reader.u8() != 0;
	run.turned.x = reader.f32(); run.turned.y = reader.f32(); run.goal = run.turned;
	const uint32_t count = reader.u32();
	run.known.clear();
	const double t = ::now();
	for ( uint32_t i = 0; i < count && reader.ok(); ++i ) {
		Known k;
		k.uid = reader.entity(); k.level = reader.u8(); k.peak = reader.u8();
		k.since = t - reader.f32(); k.contact = t - reader.f32();
		const float seen = reader.f32(); k.seen = seen < 0.0f ? -1.0 : t - seen;
		k.at = reader.vec3(); k.aim = reader.vec3();
		if ( k.uid ) run.known.emplace_back( k );
	}
	run.enemy = reader.entity();
	self.wake();
}

const limen::property::Table& limen::NpcBehavior::Line::properties() {
	using Self = limen::NpcBehavior::Line;
	static const auto table = limen::property::table<Self>( "line", {
		LIMEN_PROPERTY( sounds, "sounds", "what it says, sound refs: one at random" ),
		LIMEN_PROPERTY( quiet, "quiet", "seconds it says no other after" ).min( 0 ),
		LIMEN_PROPERTY( again, "again", "seconds before it says this one again, between the two (an \"at\" line: so often)" ),
		LIMEN_PROPERTY( chance, "chance", "the share of the times it comes to it it says it" ).range( 0, 1 ),
		LIMEN_PROPERTY( priority, "priority", "one higher cuts short what it is saying" ),
	} );
	return table;
}
const limen::property::Table& limen::NpcBehavior::Cone::properties() {
	using Self = limen::NpcBehavior::Cone;
	static const auto table = limen::property::table<Self>( "cone", {
		LIMEN_PROPERTY( angle, "angle", "how wide across it sees, degrees whole" ),
		LIMEN_PROPERTY( height, "height", "how high, degrees whole; 0 any height" ),
		LIMEN_PROPERTY( range, "range", "how far, metres" ).min( 0 ),
		LIMEN_PROPERTY( level, "level", "how aware of one in it it is, 1 to 3" ),
		LIMEN_PROPERTY( alerts, "alerts", "at which of its alertness it sees by it, bits 0-3" ),
		LIMEN_PROPERTY( behind, "behind", "measured from its back" ),
	} );
	return table;
}
const limen::property::Table& limen::NpcBehavior::Regard::properties() {
	using Self = limen::NpcBehavior::Regard;
	static const auto table = limen::property::table<Self>( "regard", {
		LIMEN_PROPERTY( who, "who", "a name, a faction, or !player" ),
		LIMEN_PROPERTY( disposition, "disposition", "hate, fear, like or neutral" ),
		LIMEN_PROPERTY( priority, "priority", "how much it cares, over others it regards so" ),
		LIMEN_PROPERTY( quest, "quest", "it holds while this quest bit is set (the scene's); none: always" ),
		LIMEN_PROPERTY( provoked, "provoked", "it holds no longer for so many seconds after that one hurt it; less than 0: hurt or not" ),
	} );
	return table;
}
const limen::property::Table& limen::NpcBehavior::Place::properties() {
	using Self = limen::NpcBehavior::Place;
	static const auto table = limen::property::table<Self>( "place", {
		LIMEN_PROPERTY( node, "node", "a node of its model by name; none: itself" ),
		LIMEN_PROPERTY( offset, "offset", "where on it, metres" ),
	} );
	return table;
}
const limen::property::Table& limen::NpcBehavior::State::properties() {
	using Self = limen::NpcBehavior::State;
	static const auto table = limen::property::table<Self>( "npc", {
		LIMEN_PROPERTY( on, "npc.on", "it senses and acts" ).effects( ON ),
		LIMEN_PROPERTY( think, "npc.think", "seconds between its thinks while it is alert" ).min( 0 ),
		LIMEN_PROPERTY( idle, "npc.idle", "seconds between its thinks while it is not" ).min( 0 ),
		LIMEN_PROPERTY( sight.cones, "npc.sight.cones", "where it sees: the first it is in is how aware of one it is" ),
		LIMEN_PROPERTY( sight.every, "npc.sight.every", "seconds between its looks" ).min( 0 ),
		LIMEN_PROPERTY( sight.portals, "npc.sight.portals", "it sees through open portals" ),
		LIMEN_PROPERTY( sight.turns, "npc.sight.turns", "its cones turn with its aim (a camera's head), else they are its body's" ),
		LIMEN_PROPERTY( sight.pitch, "npc.sight.pitch", "degrees up or down off its facing past which one is not its enemy; 0 any" ).min( 0 ),
		LIMEN_PROPERTY( sight.near, "npc.sight.near", "metres within which its pitch does not matter" ).min( 0 ),
		LIMEN_PROPERTY( sight.boost, "npc.sight.boost", "how much wider and further it sees at each alertness: angle, range" ),
		LIMEN_PROPERTY( hearing.reach, "npc.hearing.reach", "how far it hears, times a noise's reach; 0 deaf" ).min( 0 ),
		LIMEN_PROPERTY( hearing.kinds, "npc.hearing.kinds", "the noises it hears, bits: combat 1, world 2, player 4, danger 8, impact 16, physics 32" ),
		LIMEN_PROPERTY( memory.moderate, "npc.memory.moderate", "seconds until one is seen at 2" ).min( 0 ),
		LIMEN_PROPERTY( memory.reaction, "npc.memory.reaction", "seconds until one is seen at 3 while it is calm" ).min( 0 ),
		LIMEN_PROPERTY( memory.alerted, "npc.memory.alerted", "seconds until one is seen at 3 while it is alert" ).min( 0 ),
		LIMEN_PROPERTY( memory.near, "npc.memory.near", "metres within which it reacts at once" ).min( 0 ),
		LIMEN_PROPERTY( memory.decay, "npc.memory.decay", "seconds at 1, 2, 3 before it falls a level" ),
		LIMEN_PROPERTY( memory.free, "npc.memory.free", "seconds it knows where one it lost goes" ).min( 0 ),
		LIMEN_PROPERTY( memory.forget, "npc.memory.forget", "seconds it keeps one it does not sense" ).min( 0 ),
		LIMEN_PROPERTY( memory.floor, "npc.memory.floor", "the alertness it never falls below once it has been at 3" ),
		LIMEN_PROPERTY( memory.most, "npc.memory.most", "the most aware of one it becomes; 0 it heeds none" ),
		LIMEN_PROPERTY( memory.engage, "npc.memory.engage", "how aware of one it is to make it its enemy" ),
		LIMEN_PROPERTY( memory.hurts, "npc.memory.hurts", "what hurts it is known to it" ),
		LIMEN_PROPERTY( memory.shared, "npc.memory.shared", "metres within which an ally that sees it hurt knows who did, provoked as it is" ).min( 0 ),
		LIMEN_PROPERTY( relations, "npc.relations", "how it regards some, over the factions' table: { who, disposition, priority }" ),
		LIMEN_PROPERTY( eye, "npc.eye", "where it sees from: { node, offset }; none its actor eye" ),
		LIMEN_PROPERTY( muzzles, "npc.muzzles", "where its shots leave by, in turn: { node, offset }" ),
		LIMEN_PROPERTY( aim.yaw, "npc.aim.yaw", "its node turned about its model's up to aim" ),
		LIMEN_PROPERTY( aim.pitch, "npc.aim.pitch", "its node turned about its model's right to aim" ),
		LIMEN_PROPERTY( aim.parameters.yaw, "npc.aim.parameters.yaw", "its animator's parameter set to its yaw off its rest, degrees" ),
		LIMEN_PROPERTY( aim.parameters.pitch, "npc.aim.parameters.pitch", "and to its pitch" ),
		LIMEN_PROPERTY( aim.parameters.ways, "npc.aim.parameters.ways", "each times this" ),
		LIMEN_PROPERTY( look.node, "npc.look.node", "the node its head's look turns (a scene's look at one); none: it looks with its aim" ),
		LIMEN_PROPERTY( look.limits, "npc.look.limits", "how far its head turns off its aim: yaw, pitch, degrees" ),
		LIMEN_PROPERTY( look.speed, "npc.look.speed", "degrees a second its head turns" ).min( 0 ),
		LIMEN_PROPERTY( look.eyes, "npc.look.eyes", "its eyes' nodes, named this and a number (eye.0, eye.1): turned the rest of the way its head looks" ),
		LIMEN_PROPERTY( look.eyeLimits, "npc.look.eye limits", "how far its eyes turn off its head: yaw, pitch, degrees" ),
		LIMEN_PROPERTY( look.near, "npc.look.near", "metres within which it looks at the player in front of it, with nothing else to; 0 never" ).min( 0 ),
		LIMEN_PROPERTY( aim.speed, "npc.aim.speed", "degrees a second its aim turns; 0 at once" ).min( 0 ),
		LIMEN_PROPERTY( aim.follow, "npc.aim.follow", "the share of the way left it turns each second, no faster than its speed; 0: its speed alone" ).min( 0 ),
		LIMEN_PROPERTY( aim.yawLimits, "npc.aim.yaw limits", "its least and most yaw off its rest, degrees" ),
		LIMEN_PROPERTY( aim.pitchLimits, "npc.aim.pitch limits", "its least and most pitch off its rest, degrees" ),
		LIMEN_PROPERTY( aim.rest, "npc.aim.rest", "where it faces with its nodes unturned, degrees yaw and pitch off its forward" ),
		LIMEN_PROPERTY( aim.cone, "npc.aim.cone", "degrees off its enemy within which it fires" ).min( 0 ),
		LIMEN_PROPERTY( aim.spares, "npc.aim.spares", "its fire holds while one it likes is in its way" ),
		LIMEN_PROPERTY( aim.sweep, "npc.aim.sweep", "its search's reach to either side, degrees: yaw, pitch" ),
		LIMEN_PROPERTY( aim.sweepRate, "npc.aim.sweep rate", "its search's rate, radians a second: yaw, pitch" ),
		LIMEN_PROPERTY( activities, "npc.activities", "clips by activity (Source's ACT_*)" ),
		LIMEN_PROPERTY( upset, "npc.upset", "degrees off upright that tip it over; 0 never" ).min( 0 ),
		LIMEN_PROPERTY( drowns, "npc.drowns", "under water tips it over too" ),
		LIMEN_PROPERTY( upright.turn, "npc.upright.turn", "degrees a second it rights itself while let be; 0 never" ).min( 0 ),
		LIMEN_PROPERTY( upright.fastest, "npc.upright.fastest", "metres a second over which it does not" ).min( 0 ),
		LIMEN_PROPERTY( upright.spin, "npc.upright.spin", "degrees a second of its own spin over which it does not" ).min( 0 ),
		LIMEN_PROPERTY( lines, "npc.lines", "what it says by what it comes to: { sounds, quiet, again, chance, priority }" ),
		LIMEN_PROPERTY( apart, "npc.apart", "metres within which it says nothing over an ally that is talking; 0 it does" ).min( 0 ),
		LIMEN_PROPERTY( silent, "npc.silent", "it says none of its lines" ),
		LIMEN_PROPERTY( frozen, "npc.frozen", "held: it neither senses nor moves, its scenes still performed (a stasis field)" ),
		LIMEN_PROPERTY( death.skin, "npc.death.skin", "its skin once dead; -1 none" ),
		LIMEN_PROPERTY( skins, "npc.skins", "its skin at each of its alertness, 0 to 3; -1 as it is" ),
		LIMEN_PROPERTY( death.sound, "npc.death.sound", "as it dies" ),
		LIMEN_PROPERTY( beam.image, "npc.beam.image", "its beam's picture; none: no beam" ),
		LIMEN_PROPERTY( beam.width, "npc.beam.width", "metres across" ).min( 0 ),
		LIMEN_PROPERTY( beam.range, "npc.beam.range", "metres it reaches" ).min( 0 ),
		LIMEN_PROPERTY( beam.color, "npc.beam.color", "its colour" ),
		LIMEN_PROPERTY( beam.from, "npc.beam.from", "where on it it starts: { node, offset }" ),
		LIMEN_PROPERTY( glow.image, "npc.glow.image", "a glow on it while it is on and alive, its picture; none: none" ).file(),
		LIMEN_PROPERTY( glow.size, "npc.glow.size", "metres across; 0: its picture's width times its texel" ).min( 0 ),
		LIMEN_PROPERTY( glow.texel, "npc.glow.texel", "metres a texel of its picture, where its size is 0" ).min( 0 ),
		LIMEN_PROPERTY( glow.color, "npc.glow.color", "its colour" ),
		LIMEN_PROPERTY( glow.at, "npc.glow.at", "where on it: { node, offset }; none: its eye" ),
		LIMEN_PROPERTY( falls, "npc.falls", "Ragdoll lets it fall" ),
		LIMEN_PROPERTY( move.walk, "npc.move.walk", "its walk, metres a second" ).min( 0 ),
		LIMEN_PROPERTY( move.run, "npc.move.run", "its run, metres a second" ).min( 0 ),
		LIMEN_PROPERTY( move.accel, "npc.move.accel", "how fast it gets to them, metres a second each second" ).min( 0 ),
		LIMEN_PROPERTY( move.turn, "npc.move.turn", "degrees a second its body turns to its way or its aim; 0 never" ).min( 0 ),
		LIMEN_PROPERTY( move.arrive, "npc.move.arrive", "metres within which a step of its way is reached" ).min( 0 ),
		LIMEN_PROPERTY( move.step, "npc.move.step", "how high a step it takes, metres" ).min( 0 ),
		LIMEN_PROPERTY( move.doors, "npc.move.doors", "metres within which it opens the doors its walkers open as it goes; 0 none" ).min( 0 ),
		LIMEN_PROPERTY( move.above, "npc.move.above", "its motor path: metres over the floor its place keeps (a flyer's); 0 on it" ).min( 0 ),
		LIMEN_PROPERTY( move.feet, "npc.move.feet", "metres its place is over its feet (a model whose origin is its middle)" ).min( 0 ),
		LIMEN_PROPERTY( move.motor, "npc.move.motor", "body: its body simulated as the player's; path: moved along its way, its feet on the navigation's floor; none: it goes nowhere" ),
		LIMEN_PROPERTY( move.walking, "npc.move.walking", "the activity it plays walking" ),
		LIMEN_PROPERTY( move.running, "npc.move.running", "running" ),
		LIMEN_PROPERTY( move.standing, "npc.move.standing", "standing, once it has gone somewhere" ),
		LIMEN_PROPERTY( move.wary, "npc.move.wary", "standing with an enemy, or alert (where it has that activity)" ),
	} );
	return table;
}
