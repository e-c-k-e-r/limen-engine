#include <limen/engine/inventory/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/inventory/weapon.h>
#include <limen/engine/portal/behavior.h>
#include <limen/engine/npc/npc.h>

#include <limen/engine/io/io.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/light/flash.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/particles/behavior.h>
#include <limen/utils/renderer/backend.h>
#include <limen/engine/object/object.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/utils/io/console.h>

#include "../damage/behavior.h"
#include "../volume/behavior.h"
#include <limen/engine/object/behavior.h>
#include "../player/input/behavior.h"
#include "../player/camera/behavior.h"

#include <algorithm>
#include <cmath>
#include <limen/utils/math/random.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::WeaponBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::WeaponBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::WeaponBehavior::State;
	using Fire = limen::WeaponBehavior::Fire;
	using Item = limen::ItemBehavior::State;
	namespace Kind = limen::WeaponBehavior;
	constexpr float RAD = 3.14159265358979f / 180.0f;

	float uniform() { return limen::random::unit(); }

	const Fire& fireOf( const State& m, uint32_t which ) { return which ? m.secondary : m.primary; }
	limen::Object* holderOf( limen::Object& self ) { return limen::inventory::holderOf( self ); }
	// in its holder's hand
	bool inHand( limen::Object& self, limen::Object* holder ) { return holder && limen::inventory::held( *holder ) == &self; }
	// where its holder looks from: its camera's eye, else its place and facing
	pod::Transform<> eyeOf( limen::Object& holder ) {
		if ( holder.hasComponent<pod::Camera>() ) return limen::transform::flatten( holder.getComponent<pod::Camera>().transform );
		return limen::transform::flatten( holder.getComponent<pod::Transform<>>() );
	}
	const pod::PhysicsBody* bodyOf( limen::Object& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return nullptr;
		const auto& body = entity.getComponent<pod::PhysicsBody>();
		return body.world ? &body : nullptr;
	}
	// the clip a trigger fires from: its own, or the first's when it shares it
	uint32_t clipOf( const State& m, uint32_t which ) { return which == 1 && m.secondary.shares ? 0 : which; }
	// the kind a trigger fires: its clip's (its own, or the alternate it holds), else its own
	const limen::stl::string& kindOf( const State& m, uint32_t which ) {
		const uint32_t from = ::clipOf( m, which );
		const auto& fire = ::fireOf( m, from );
		const uint32_t with = m.run.with[from];
		return with > 0 && with <= fire.alternates.size() ? fire.alternates[with - 1] : ::fireOf( m, which ).ammo;
	}
	// a round's damage: its alternate's where it has one
	float damageOf( const State& m, uint32_t which ) {
		const uint32_t from = ::clipOf( m, which ), with = m.run.with[from];
		const auto& alternates = ::fireOf( m, from ).alternateDamage;
		return with > 0 && with <= alternates.size() && alternates[with - 1] > 0.0f ? alternates[with - 1] : ::fireOf( m, which ).damage;
	}
	// a round's damage's kinds: its alternate's where it has some
	uint32_t hurtsOf( const State& m, uint32_t which ) {
		const uint32_t from = ::clipOf( m, which ), with = m.run.with[from];
		const auto& alternates = ::fireOf( m, from ).alternateHurts;
		return with > 0 && with <= alternates.size() && alternates[with - 1] ? alternates[with - 1] : ::fireOf( m, which ).hurts;
	}
	// what it has to fire: its clip's, else its holder's ammo
	bool loaded( limen::Object& holder, const State& m, uint32_t which ) {
		const auto& fire = ::fireOf( m, which );
		const uint32_t from = ::clipOf( m, which );
		if ( ::fireOf( m, from ).clip > 0 ) return m.run.clip[from] >= (int32_t) fire.uses;
		const auto& kind = ::kindOf( m, which );
		if ( kind.empty() ) return true;
		return limen::inventory::count( holder, kind ) >= fire.uses;
	}
	void spend( limen::Object& holder, State& m, uint32_t which ) {
		const auto& fire = ::fireOf( m, which );
		const uint32_t from = ::clipOf( m, which );
		const auto& kind = ::kindOf( m, which );
		if ( ::fireOf( m, from ).clip > 0 ) m.run.clip[from] = std::max<int32_t>( 0, m.run.clip[from] - (int32_t) fire.uses );
		else if ( !kind.empty() ) limen::inventory::spend( holder, kind, fire.uses );
	}
	// its holder told what it holds changed (its rounds)
	void told( limen::Object& holder, limen::Object& self ) {
		limen::inventory::Changed payload;
		payload.holder = holder.uid();
		payload.item = self.uid();
		payload.held = limen::inventory::heldIndex( holder );
		holder.callHook( "inventory:Changed.%UID%", payload );
	}
	// a direction in a cone about `forward` `degrees` across
	pod::Vector3f spread( const pod::Transform<>& eye, float degrees ) {
		const auto axes = limen::transform::axes( eye );
		if ( degrees <= 0.0f ) return axes.forward;
		const float radius = std::tan( degrees * 0.5f * RAD ) * std::sqrt( ::uniform() ), turn = ::uniform() * 6.28318530718f;
		return limen::vector::normalize( axes.forward + axes.right * ( radius * std::cos( turn ) ) + axes.up * ( radius * std::sin( turn ) ) );
	}
	// where a shot leaves from in the world: before the eye, a little to the right and down (a gun held)
	pod::Vector3f muzzleOf( const pod::Transform<>& eye ) { const auto axes = limen::transform::axes( eye ); return eye.position + axes.forward * 0.8f + axes.right * 0.15f - axes.up * 0.1f; }
	// a hit's blood: a puff of it there, growing as it goes, and a splat of it darkening what is still behind where it was struck
	void bleed( const limen::HealthBehavior::State& health, const pod::Vector3f& at, const pod::Vector3f& way, const pod::PhysicsBody* skip ) {
		limen::effect::Sprite puff;
		puff.image = "effect://disk"; puff.at = at - way * 0.05f; puff.size = 0.12f; puff.grow = 0.35f; puff.seconds = 0.35f;
		puff.color = health.blood; puff.roll = ::uniform() * 6.28318530718f;
		limen::effect::add( puff );
		pod::Ray ray; ray.origin = at; ray.direction = limen::vector::normalize( way + pod::Vector3f{ 0, -0.25f, 0 } );
		// (past what bleeds and what moves: the wall, the floor)
		const auto still = []( const pod::PhysicsBody& b ) { return b.inverseMass == 0.0f && !b.activity.kinematic && !( b.object && b.object->hasComponent<limen::HealthBehavior::State>() ); };
		const auto behind = limen::physics::rayCast( ray, limen::physics::getWorld(), skip, 2.0f, pod::Collider::MASK_SHOT, +still );
		if ( !behind.hit || !behind.body ) return;
		pod::Vector3f normal = behind.contact.normal;
		if ( limen::vector::dot( normal, ray.direction ) > 0.0f ) normal = -normal;
		limen::effect::Sprite splat;
		splat.image = "effect://disk"; splat.at = behind.contact.point; splat.normal = normal; splat.size = 0.3f + 0.3f * ::uniform();
		splat.color = { health.blood.x * 0.6f, health.blood.y * 0.6f, health.blood.z * 0.6f, 1.0f }; splat.roll = ::uniform() * 6.28318530718f;
		splat.seconds = 600.0f; splat.blend = limen::renderer::WorldSprite::MODULATE;
		limen::effect::add( splat );
	}
	// a ray from the eye: what it hits is hurt and pushed, a bullet's impact heard there, its mark left on what does not move, its streak from the muzzle;
	// false it hit nothing
	bool strike( limen::Object& self, limen::Object& holder, const pod::Vector3f& from, const pod::Vector3f& way, const Fire& fire, float damage, uint32_t hurts, bool streaked = false, const pod::Vector3f& muzzle = {} ) {
		pod::Ray ray; ray.origin = from; ray.direction = way;
		// through portals: what it meets where it is, along its last stretch's way
		pod::Ray last = ray;
		const auto query = limen::physics::rayCastThrough( ray, limen::physics::getWorld(), ::bodyOf( holder ), fire.range, pod::Collider::MASK_SHOT, &last );
		const bool hit = query.hit && query.body && query.contact.penetration < fire.range;
		const pod::Vector3f direction = last.direction;
		// its streak: a piece of the way, from a little past the muzzle, a tenth to six tenths of it long, gone at once; none for a near hit (Source's
		// tracer: clientsideeffects_test.cpp, its 256 units)
		if ( streaked && !fire.tracer.empty() && last.origin == ray.origin ) {
			const pod::Vector3f end = from + direction * ( hit ? query.contact.penetration : std::min( fire.range, 64.0f ) );
			const float way = limen::vector::norm( end - muzzle );
			if ( way >= 6.5f ) {
				const pod::Vector3f along = ( end - muzzle ) / way;
				const float start = std::clamp( ( 8.0f - 24.0f + 88.0f * ::uniform() ) * 0.0254f, 0.0f, way ), length = way * ( 0.1f + 0.5f * ::uniform() );
				limen::effect::streak( muzzle + along * start, muzzle + along * std::min( way, start + length ), fire.tracer, fire.tracerWidth, { 1, 0.9f, 0.6f, 1 }, 0.03f );
			}
		}
		if ( !hit ) return false;
		const pod::Vector3f point = query.contact.point;
		auto* body = const_cast<pod::PhysicsBody*>( query.body );
		const float push = fire.kind == Kind::MELEE ? limen::damage::push( fire.damage ) : fire.impulse;
		if ( body->inverseMass > 0.0f && push > 0.0f ) limen::physics::applyImpulseAtPoint( *body, direction * push, point );
		const auto* health = body->object && body->object->hasComponent<limen::HealthBehavior::State>() ? &body->object->getComponent<limen::HealthBehavior::State>() : nullptr;
		const bool alive = health && !health->run.dead; // (as it was struck: a blow that kills it is still a blow on flesh)
		if ( body->object ) {
			limen::damage::apply( *body->object, damage, hurts, self.uid(), holder.uid() );
			body->object->wake();
		}
		const int32_t material = limen::graph::materialAt( *body, query.contact.featureA );
		if ( fire.kind == Kind::MELEE ) {
			const auto& sound = !alive && !fire.hitWorld.empty() ? fire.hitWorld : fire.hit;
			// (its `tags:` found from the weapon's graph, else what it struck's: a Dark wrench's on a hybrid)
			if ( !sound.empty() ) limen::sound::playAt( point, sound, {}, &self, body->object );
		}
		else limen::sound::playAt( point, limen::sound::waveOf( material, "bulletimpact" ) );
		// what bleeds: a puff of its blood where it is struck, a splat of it on what is still behind it, within a couple of metres (Source's
		// SpawnBlood and TraceBleed)
		if ( health && health->blood.w > 0.0f ) ::bleed( *health, point, direction, ::bodyOf( holder ) );
		// its mark, on what does not move (what moves would leave it behind, a character carried by its motion too)
		if ( !fire.decals.empty() && body->inverseMass == 0.0f && !body->activity.kinematic && !health ) {
			auto found = fire.decals.find( limen::sound::surfaceOf( material ) );
			if ( found == fire.decals.end() || found->second.empty() ) found = fire.decals.find( "default" );
			if ( found != fire.decals.end() && !found->second.empty() ) {
				limen::effect::Sprite mark;
				mark.image = found->second[(size_t) ( ::uniform() * found->second.size() ) % found->second.size()];
				pod::Vector3f normal = query.contact.normal;
				if ( limen::vector::dot( normal, direction ) > 0.0f ) normal = -normal; // (toward where it came from)
				mark.at = point; mark.normal = normal; mark.size = fire.decal; mark.roll = ::uniform() * 6.28318530718f;
				mark.seconds = 600.0f; mark.blend = limen::renderer::WorldSprite::MODULATE;
				limen::effect::add( mark );
			}
		}
		return true;
	}
	// a portal where its aim meets what takes one (limen::portal::takes), through portals: on that surface, its up the world's (on a floor or ceiling the way
	// the aim went), moved in from an edge it overhangs and off its group's other portal (Portal's FitPortalOnSurface: searched outwards). `fitted`: there
	// and so turned; else where the aim met what it met (none: nothing near)
	struct Aim { bool fitted = false, hit = false; pod::Vector3f at = {}, normal = {}; pod::Quaternion<> orientation = { 0, 0, 0, 1 }; };
	Aim aim( limen::Object& holder, const pod::Transform<>& eye, const Fire& fire, uint32_t which ) {
		Aim out;
		auto& world = limen::physics::getWorld();
		pod::Ray ray; ray.origin = eye.position; ray.direction = limen::transform::axes( eye ).forward;
		pod::Ray last = ray;
		const auto query = limen::physics::rayCastThrough( ray, world, ::bodyOf( holder ), fire.range, pod::Collider::MASK_PORTAL, &last );
		if ( !query.hit || !query.body ) return out;
		out.hit = true;
		out.at = query.contact.point;
		pod::Vector3f normal = limen::vector::normalize( query.contact.normal );
		if ( limen::vector::dot( normal, last.direction ) > 0.0f ) normal = -normal;
		out.normal = normal;
		// an emancipation grill on its last stretch stops it there, facing back along it
		if ( pod::Vector3f stopped; limen::portal::cleansed( last.origin, query.contact.point, &stopped ) ) { out.at = stopped; out.normal = -last.direction; return out; }
		if ( !limen::portal::takes( *query.body, query.contact.featureA ) ) return out;
		// (up the surface, as the world's up runs along it, unless it is level: a floor or a ceiling takes the shot's way, as Portal's FirePortal;
		// a 45 degree panel's portal stands up its slope whichever way it was shot from)
		pod::Vector3f up = std::fabs( normal.x ) < 1.0e-3f && std::fabs( normal.z ) < 1.0e-3f ? last.direction : pod::Vector3f{ 0, 1, 0 };
		up = up - normal * limen::vector::dot( up, normal );
		if ( limen::vector::norm( up ) < 1.0e-3f ) up = pod::Vector3f{ 0, 0, 1 } - normal * normal.z;
		up = limen::vector::normalize( up );
		const auto right = limen::vector::cross( up, normal );
		const auto half = limen::PortalBehavior::State{}.size * 0.5f;
		// the other of its group, open on this surface: none may overlap it (Portal's FitPortalAroundOtherPortals, a player's alone)
		const auto* other = limen::PortalBehavior::find( fire.group, which == 0 );
		const bool against = other && other->getComponent<limen::PortalBehavior::State>().open;
		const auto otherAt = against ? limen::transform::flatten( other->getComponent<pod::Transform<>>() ) : pod::Transform<>{};
		const bool sameSurface = against && limen::vector::dot( limen::quaternion::rotate( otherAt.orientation, pod::Vector3f{ 0, 0, 1 } ), normal ) > 0.99f
			&& std::fabs( limen::vector::dot( otherAt.position - query.contact.point, normal ) ) < 0.05f;
		const auto clear = [&]( const pod::Vector3f& centre ) {
			if ( !sameSurface ) return true;
			const auto apart = centre - otherAt.position;
			const auto otherRight = limen::quaternion::rotate( otherAt.orientation, pod::Vector3f{ 1, 0, 0 } ), otherUp = limen::quaternion::rotate( otherAt.orientation, pod::Vector3f{ 0, 1, 0 } );
			// (each a box: apart along either's axes less than the two halves across them)
			const float x = std::fabs( limen::vector::dot( apart, otherRight ) ), y = std::fabs( limen::vector::dot( apart, otherUp ) );
			const float reachX = half.x * std::fabs( limen::vector::dot( right, otherRight ) ) + half.y * std::fabs( limen::vector::dot( up, otherRight ) ) + half.x;
			const float reachY = half.x * std::fabs( limen::vector::dot( right, otherUp ) ) + half.y * std::fabs( limen::vector::dot( up, otherUp ) ) + half.y;
			return !( x < reachX && y < reachY );
		};
		pod::Vector3f at = query.contact.point;
		const bool found = limen::portal::fit( at, normal, up, clear );
		if ( !found ) return out;
		out.orientation = limen::portal::frame( normal, up );
		out.at = at;
		out.fitted = true;
		return out;
	}
	// its group's portal of its kind (`which`) put where it aims, made from `projectile` where there is none: there after its flight from the muzzle at
	// `speed` (none: at once), its `tracer` going there, tinted; where it fits nowhere, its `fizzle` effect where the aim met. False: it fits nowhere
	bool place( limen::Object& self, limen::Object& holder, const pod::Transform<>& eye, const Fire& fire, uint32_t which, const pod::Vector3f& muzzle ) {
		// its own closed while it is aimed and fitted (it may go where it was, and is no way through for its own shot)
		auto* portal = limen::PortalBehavior::find( fire.group, which != 0 );
		const bool wasOpen = portal && portal->getComponent<limen::PortalBehavior::State>().open;
		if ( wasOpen ) { portal->getComponent<limen::PortalBehavior::State>().open = false; limen::PortalBehavior::update( *portal ); }
		const auto aimed = ::aim( holder, eye, fire, which );
		if ( wasOpen ) { portal->getComponent<limen::PortalBehavior::State>().open = true; limen::PortalBehavior::update( *portal ); }
		if ( !aimed.fitted ) {
			if ( aimed.hit && !fire.fizzle.empty() ) {
				// (facing out of the surface, a centimetre off it)
				limen::particles::play( fire.fizzle, aimed.at + aimed.normal * 0.01f, limen::portal::frame( aimed.normal, pod::Vector3f{ 0, 1, 0 } ) );
			}
			return false;
		}
		if ( !portal ) {
			const auto* description = fire.projectile.empty() ? nullptr : limen::description::load( limen::io::resolveURI( fire.projectile, self.getComponent<limen::ObjectBehavior::State>().system.root ) );
			if ( !description ) return false;
			auto& scene = holder.getRootParent<limen::Object>();
			auto& made = scene.makeChild( *description, false );
			limen::description::spawn( made );
			made.initialize(); // (its description read: what is set here is over it)
			if ( !made.hasComponent<limen::PortalBehavior::State>() ) return false;
			auto& m = made.getComponent<limen::PortalBehavior::State>();
			m.group = fire.group;
			m.second = which != 0;
			m.open = false; // (until its shot is there)
			limen::PortalBehavior::update( made );
			portal = &made;
		}
		// its shot: from the muzzle to where it goes at its speed, then it is put there; its stream curving from along the aim onto there (C_PortalBlast's
		// path, from its start toward a point as far along the aim, that point drawn toward where it goes), else a glow straight there
		const float distance = limen::vector::norm( aimed.at - muzzle );
		const float flight = fire.speed > 0.0f ? distance / fire.speed : 0.0f;
		bool streamed = false;
		if ( flight > 0.0f && !fire.stream.empty() ) {
			const pod::Vector3f along = muzzle + limen::transform::axes( eye ).forward * distance, to = aimed.at;
			const double start = limen::time::simulation::current;
			streamed = limen::particles::play( fire.stream, muzzle, eye.orientation, flight + 1.0f, [=]( pod::Vector3f& at ) {
				const float t = std::clamp( (float) ( ( limen::time::simulation::current - start ) / flight ), 0.0f, 1.0f );
				at = muzzle * ( 1.0f - t ) + ( along * ( 1.0f - t ) + to * t ) * t;
				return t < 1.0f;
			} ) != nullptr;
		}
		if ( flight > 0.0f && !fire.tracer.empty() && !streamed ) {
			limen::effect::Sprite shot;
			shot.image = fire.tracer; shot.at = muzzle; shot.size = fire.tracerWidth; shot.color = fire.tint; shot.seconds = flight;
			shot.blend = limen::renderer::WorldSprite::ADDITIVE;
			const double start = limen::time::simulation::current;
			shot.follow = [=]( pod::Vector3f& at ) { const float t = std::clamp( (float) ( ( limen::time::simulation::current - start ) / flight ), 0.0f, 1.0f ); at = muzzle + ( aimed.at - muzzle ) * t; return true; };
			limen::effect::add( shot );
		}
		limen::PortalBehavior::place( *portal, aimed.at, aimed.orientation, flight, self.uid() );
		return true;
	}
	// its projectile made ahead of the eye (an NPC's: at its muzzle, `from`), flying as it was sent and as its holder moves, its owner's; a thrown one turns
	bool launch( limen::Object& self, limen::Object& holder, const pod::Transform<>& eye, const Fire& fire, const pod::Vector3f* from = nullptr ) {
		if ( fire.projectile.empty() ) return false;
		auto& scene = holder.getRootParent<limen::Object>();
		const auto* description = limen::description::load( limen::io::resolveURI( fire.projectile, self.getComponent<limen::ObjectBehavior::State>().system.root ) );
		if ( !description ) return false;
		auto& thing = scene.makeChild( *description, false );
		limen::description::spawn( thing ); // (in flight, a save makes it again)
		const auto axes = limen::transform::axes( eye );
		auto& transform = thing.getComponent<pod::Transform<>>();
		transform.position = from ? *from : eye.position + axes.forward * 0.6f - axes.up * 0.1f;
		transform.orientation = limen::quaternion::multiply( eye.orientation, transform.orientation ); // (turned as the eye, its model as its description turns it: a Dark one faces +x)
		const pod::Vector3f carried = holder.hasComponent<pod::PhysicsBody>() ? holder.getComponent<pod::PhysicsBody>().velocity : pod::Vector3f{};
		const pod::Vector3f velocity = axes.forward * fire.speed + ( fire.kind == Kind::THROWN ? carried : pod::Vector3f{} );
		const pod::Vector3f spin = fire.kind == Kind::THROWN ? axes.right * ( 10.0f + 10.0f * ::uniform() ) : pod::Vector3f{};
		thing.initialize();
		if ( thing.hasComponent<limen::ObjectBehavior::State>() ) {
			auto& physics = thing.getComponent<limen::ObjectBehavior::State>().physics;
			physics.velocity = velocity;
			physics.angularVelocity = spin;
		}
		if ( thing.hasComponent<pod::PhysicsBody>() ) {
			auto& body = thing.getComponent<pod::PhysicsBody>();
			body.spared = holder.uid(); // (it never meets who launched it: from a turret's muzzle inside its own box)
			if ( body.world ) { limen::physics::setVelocity( body, velocity ); body.angularVelocity = spin; }
		}
		limen::ExplosiveBehavior::own( thing, holder.uid() );
		return true;
	}
	// its holder's view kicked by a shot, more the longer it is held
	void kick( limen::Object& holder, const State& m, uint32_t which ) {
		const auto& k = ::fireOf( m, which ).kick;
		const auto between = [&]( float a, float b ) { return a + ( b - a ) * ::uniform(); };
		const auto either = []() { return ::uniform() < 0.5f ? -1.0f : 1.0f; };
		const float held = k.climbs > 0.0f ? std::min( 1.0f, (float) ( limen::time::current - m.run.since[which] ) / k.climbs ) : 0.0f;
		const float climb = k.climb * held;
		const pod::Vector3f degrees = { between( k.min.x, k.max.x ) + climb, between( k.min.y, k.max.y ) + either() * climb / 3.0f, between( k.min.z, k.max.z ) + either() * climb / 8.0f };
		if ( degrees.x != 0.0f || degrees.y != 0.0f || degrees.z != 0.0f ) limen::PlayerCameraBehavior::kick( holder, degrees );
	}
	// its holder's eye carried ahead as it swings, short of what is before it (Dark's head is a body the world stops)
	void lunge( limen::Object& holder, const Fire& fire ) {
		if ( fire.lunge.by <= 0.0f ) return;
		const auto eye = ::eyeOf( holder );
		pod::Vector3f ahead = limen::transform::axes( eye ).forward; ahead.y = 0.0f;
		const float level = limen::vector::norm( ahead );
		if ( level < 1.0e-3f ) return;
		constexpr float CLEAR = 0.15f; // (its lens's near plane and some)
		const auto hit = limen::physics::rayCast( pod::Ray{ eye.position, ahead / level }, limen::physics::getWorld(), ::bodyOf( holder ), fire.lunge.by + CLEAR, pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_DYNAMIC | pod::Collider::CATEGORY_NPC );
		const float by = hit.hit ? std::max( 0.0f, std::min( fire.lunge.by, hit.contact.penetration - CLEAR ) ) : fire.lunge.by;
		if ( by > 0.0f ) limen::PlayerCameraBehavior::lunge( holder, by, fire.lunge.out, fire.lunge.back );
	}
	// where its shots leave it while nothing holds it: its barrel in the world, facing the way they go
	pod::Transform<> barrelOf( limen::Object& self, const State& m ) {
		const auto placed = limen::transform::flatten( self.getComponent<pod::Transform<>>() );
		pod::Transform<> eye;
		eye.position = limen::transform::apply( placed, m.barrel.at );
		const auto way = limen::vector::normalize( limen::quaternion::rotate( placed.orientation, m.barrel.way ) );
		eye.orientation = limen::quaternion::lookAt( way, std::fabs( way.y ) < 0.99f ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 0, 0, 1 } );
		return eye;
	}
	// a shot: its sound, its view model's animation, then what it does; from its holder's eye (out of its view's muzzle), or with none (`holder` itself:
	// Fire) out of its barrel
	void shoot( limen::Object& self, limen::Object& holder, State& m, uint32_t which ) {
		const auto& fire = ::fireOf( m, which );
		m.run.last = (uint8_t) ( which + 1 );
		const bool held = &holder != &self;
		if ( held ) ::kick( holder, m, which );
		auto eye = held ? ::eyeOf( holder ) : ::barrelOf( self, m );
		// its muzzle: an NPC's (its aim's way, out of its muzzles in turn), its view's where the eye sees it, else before the eye
		pod::Vector3f muzzle = eye.position; float scale = 1.0f;
		const bool aimed = held && limen::npc::muzzle( holder, eye, muzzle );
		const bool viewed = held && !aimed && limen::inventory::muzzle( self, muzzle, &scale );
		if ( held && !viewed && !aimed ) muzzle = ::muzzleOf( eye );
		// heard by NPCs: a shot as far as Source's gunfire (1500 units), and whose it is
		if ( fire.kind == Kind::HITSCAN || fire.kind == Kind::PROJECTILE ) limen::npc::noise( muzzle, 38.1f, limen::npc::COMBAT, holder.uid(), 0.5f );
		// its flash there, over its view; its light: Source's, 256 units about, warm, for a twentieth of a second
		if ( !fire.muzzle.images.empty() && fire.muzzle.size > 0.0f ) {
			limen::effect::Sprite flash;
			flash.image = fire.muzzle.images[(size_t) ( ::uniform() * fire.muzzle.images.size() ) % fire.muzzle.images.size()];
			flash.at = muzzle; flash.size = fire.muzzle.size * scale; flash.roll = ::uniform() * 6.28318530718f; flash.seconds = 0.05f;
			flash.blend = limen::renderer::WorldSprite::ADDITIVE; flash.view = viewed; // (where its gun is before it, hidden by it: the AR2's barrel)
			flash.color = { 3, 3, 3, 1 }; // (Source's FX_MuzzleEffect stacks eight along the barrel: seen down it, about three over one another)
			if ( viewed ) flash.follow = [item = self.uid()]( pod::Vector3f& at ) { auto* gun = limen::Entity::find( item ); return gun && limen::inventory::muzzle( gun->as<limen::Object>(), at ); }; // (on its gun as it kicks)
			limen::effect::add( flash );
		}
		// its light: about the gun, not the room (Source's muzzle flash light: 32 to 64 units, 255 192 64, a twentieth of a second)
		if ( fire.flash > 0.0f ) limen::light::flash( muzzle, { 1.0f, 0.75f, 0.25f }, fire.flash, 0.8f + 0.8f * ::uniform(), 0.05f );
		limen::inventory::sound( self, holder, fire.sound );
		bool struck = false;
		switch ( fire.kind ) {
			case Kind::HITSCAN: for ( uint32_t i = 0; i < std::max<uint32_t>( 1, fire.bullets ); ++i ) {
				const bool streaked = fire.tracers > 0 && ( m.run.bullets++ % fire.tracers ) == 0;
				::strike( self, holder, eye.position, ::spread( eye, fire.spread ), fire, ::damageOf( m, which ), ::hurtsOf( m, which ), streaked, muzzle );
			} break;
			case Kind::MELEE: struck = ::strike( self, holder, eye.position, limen::transform::axes( eye ).forward, fire, fire.damage, fire.hurts ); break;
			case Kind::PROJECTILE: case Kind::THROWN: ::launch( self, holder, eye, fire, aimed ? &muzzle : nullptr ); break;
			case Kind::PORTAL: if ( !::place( self, holder, eye, fire, which, muzzle ) && !fire.hitWorld.empty() ) limen::inventory::sound( self, holder, fire.hitWorld ); break;
			default: break;
		}
		// (one wound up strikes some way into its swing, which plays on)
		if ( !fire.windsUp ) limen::inventory::animate( self, fire.kind == Kind::MELEE ? ( struck ? "hit" : "miss" ) : !fire.animation.empty() ? fire.animation : which ? "fire2" : "fire" );
		limen::io::fire( self, which ? "OnFire2" : "OnFire", {}, holder.uid() );
	}
	// its clip's rounds from its holder's ammo: all it can take, or one for one that loads a round at a time
	void fill( limen::Object& holder, State& m ) {
		for ( uint32_t which = 0; which < 2; ++which ) {
			const auto& fire = ::fireOf( m, which );
			const auto& kind = ::kindOf( m, which );
			if ( fire.clip <= 0 || kind.empty() || m.run.clip[which] >= fire.clip ) continue;
			const uint32_t room = (uint32_t) ( fire.clip - m.run.clip[which] );
			m.run.clip[which] += (int32_t) limen::inventory::spend( holder, kind, m.single ? 1u : room );
		}
	}
	// a clip with room and ammo to fill it
	bool fillable( limen::Object& holder, const State& m ) {
		for ( uint32_t which = 0; which < 2; ++which ) {
			const auto& fire = ::fireOf( m, which );
			const auto& kind = ::kindOf( m, which );
			if ( fire.clip > 0 && !kind.empty() && m.run.clip[which] < fire.clip && limen::inventory::count( holder, kind ) > 0 ) return true;
		}
		return false;
	}
	// its holder's eye zoomed to `fov`, or back as it was (0)
	void zoom( limen::Object& holder, State& m, float fov ) {
		if ( fov > 0.0f ) {
			if ( m.run.unzoomed <= 0.0f ) { float was = 90.0f; limen::property::get( holder, "camera.settings.fov", was ); m.run.unzoomed = was; }
			limen::property::set( holder, "camera.settings.fov", ext::json::Value( fov ) );
		} else if ( m.run.unzoomed > 0.0f ) {
			limen::property::set( holder, "camera.settings.fov", ext::json::Value( m.run.unzoomed ) );
			m.run.unzoomed = 0.0f;
		}
	}
	bool startReload( limen::Object& self, limen::Object& holder, State& m ) {
		if ( m.run.loaded > 0.0 || !::fillable( holder, m ) ) return false;
		::zoom( holder, m, 0.0f ); // (a reload looks away)
		m.run.after = 0.0;
		// one that loads a round at a time: its start first, its rounds' animation looping on from it; begun from empty, it pumps once it is done
		const bool starts = m.single && !m.run.reloading;
		if ( starts ) m.run.pump = m.run.clip[0] == 0;
		m.run.loaded = limen::time::current + m.reload + ( starts ? m.reloadStart : 0.0f );
		m.run.next = std::max( m.run.next, m.run.loaded );
		limen::inventory::sound( self, holder, m.sounds.reload );
		if ( starts ) { m.run.reloading = true; if ( !limen::inventory::animate( self, "reload start", "reload" ) ) limen::inventory::animate( self, "reload", "reload" ); }
		else if ( !m.single ) limen::inventory::animate( self, "reload" );
		return true;
	}
	// one that loads a round at a time is done: its end
	void endReload( limen::Object& self, State& m ) {
		if ( !m.run.reloading ) return;
		m.run.reloading = false;
		m.run.next = std::max( m.run.next, limen::time::current + m.reloadEnd );
		if ( !limen::inventory::animate( self, "reload end" ) ) limen::inventory::animate( self, "idle" );
		const auto& after = m.primary.after;
		if ( m.run.pump && ( !after.animation.empty() || !after.sound.empty() ) ) { m.run.after = limen::time::current + m.reloadEnd; m.run.afterOf = 0; m.run.next = std::max( m.run.next, m.run.after + after.delay ); }
		m.run.pump = false;
	}

	void propertiesChanged( limen::Entity& entity, const limen::property::Property& ) { entity.wake(); }
	static limen::init::Registration weaponProperties( []{ limen::property::bind<limen::WeaponBehavior::State>( ::propertiesChanged ); } );
}

int limen::WeaponBehavior::taken( limen::Object& holder, limen::Object& item ) {
	if ( !item.hasComponent<State>() || !item.hasComponent<Item>() ) return 0;
	auto& m = item.getComponent<State>();
	const auto& kind = limen::ItemBehavior::kindOf( item );
	bool had = false;
	for ( auto* other : limen::inventory::items( holder ) ) had = had || ( other != &item && other->hasComponent<State>() && limen::ItemBehavior::kindOf( *other ) == kind );
	// the first: what it brings given as ammo, once, to one that takes (not a container: it stays with the weapon)
	if ( !had ) {
		const bool takes = holder.hasComponent<limen::InventoryBehavior::State>() && holder.getComponent<limen::InventoryBehavior::State>().takes;
		if ( !takes ) return 0;
		if ( !m.run.brought ) for ( uint32_t which = 0; which < 2; ++which ) {
			const auto& fire = ::fireOf( m, which );
			if ( fire.brings > 0 && !fire.ammo.empty() ) limen::inventory::add( holder, fire.ammo, fire.brings, fire.most );
		}
		m.run.brought = true;
		return 0;
	}
	// another of its kind with a trigger the held one has none of: that trigger taken into it, and it goes (Portal's second gun: its orange portals,
	// portal_player.cpp's BumpWeapon). A portal gun goes whatever it brings: one owns a portal gun once (the one where each chamber starts)
	limen::Object* own = nullptr;
	for ( auto* other : limen::inventory::items( holder ) ) if ( !own && other != &item && other->hasComponent<State>() && limen::ItemBehavior::kindOf( *other ) == kind ) own = other;
	if ( own ) {
		auto& mine = own->getComponent<State>();
		bool gained = false, portals = false;
		for ( uint32_t which = 0; which < 2; ++which ) {
			auto& had = which ? mine.secondary : mine.primary;
			const auto& brought = which ? m.secondary : m.primary;
			portals = portals || brought.kind == Kind::PORTAL || had.kind == Kind::PORTAL;
			if ( had.kind == Kind::NONE && brought.kind != Kind::NONE ) { had = brought; gained = true; }
		}
		if ( gained || portals ) {
			limen::inventory::taken( item, holder );
			item.queueDeletion();
			::told( holder, *own );
			own->wake();
			return 1;
		}
	}
	// another of its kind: its clips' rounds (full, as it was made) and what it brings given as ammo, as much as fits; none taken leaves it
	uint32_t took = 0;
	for ( uint32_t which = 0; which < 2; ++which ) {
		const auto& fire = ::fireOf( m, which );
		if ( fire.ammo.empty() || ( which == 1 && fire.shares ) ) continue;
		uint32_t rounds = m.run.brought ? 0 : fire.brings;
		if ( fire.clip > 0 ) rounds += (uint32_t) ( m.run.clip[which] < 0 ? fire.clip : m.run.clip[which] );
		took += limen::inventory::add( holder, fire.ammo, rounds, fire.most );
	}
	if ( took == 0 ) return -1;
	limen::inventory::taken( item, holder );
	item.queueDeletion();
	return 1;
}

void limen::weapon::trigger( limen::Object& weapon, uint32_t which, bool down ) {
	if ( !weapon.hasComponent<State>() || which > 1 ) return;
	weapon.getComponent<State>().run.down[which] = down;
	weapon.wake();
}
bool limen::weapon::reload( limen::Object& weapon ) {
	if ( !weapon.hasComponent<State>() ) return false;
	auto* holder = ::holderOf( weapon );
	return holder && ::inHand( weapon, holder ) && ::startReload( weapon, *holder, weapon.getComponent<State>() );
}
int32_t limen::weapon::clip( limen::Object& weapon, uint32_t which ) {
	if ( !weapon.hasComponent<State>() || which > 1 ) return -1;
	const auto& m = weapon.getComponent<State>();
	return ::fireOf( m, which ).clip > 0 ? std::max<int32_t>( 0, m.run.clip[which] ) : -1;
}
uint32_t limen::weapon::ammo( limen::Object& weapon, uint32_t which ) {
	if ( !weapon.hasComponent<State>() || which > 1 ) return 0;
	const auto& m = weapon.getComponent<State>();
	const auto& fire = ::fireOf( m, which );
	if ( which == 1 && fire.ammo == m.primary.ammo ) return 0; // (the first's)
	auto* holder = ::holderOf( weapon );
	const auto& kind = ::kindOf( m, which );
	return holder && !kind.empty() ? limen::inventory::count( *holder, kind ) : 0;
}
limen::stl::string limen::weapon::ammoKind( limen::Object& weapon, uint32_t which ) {
	if ( !weapon.hasComponent<State>() || which > 1 ) return "";
	return ::kindOf( weapon.getComponent<State>(), which );
}
bool limen::weapon::switchAmmo( limen::Object& weapon ) {
	if ( !weapon.hasComponent<State>() ) return false;
	auto& m = weapon.getComponent<State>();
	auto* holder = ::holderOf( weapon );
	const auto& fire = m.primary;
	if ( !holder || fire.alternates.empty() || fire.clip <= 0 || m.run.loaded > 0.0 ) return false;
	const uint32_t kinds = (uint32_t) fire.alternates.size() + 1;
	for ( uint32_t step = 1; step < kinds; ++step ) {
		const uint32_t next = ( m.run.with[0] + step ) % kinds;
		const auto& kind = next == 0 ? fire.ammo : fire.alternates[next - 1];
		if ( kind.empty() || limen::inventory::count( *holder, kind ) == 0 ) continue;
		// its clip's rounds given back, the other's loaded
		if ( m.run.clip[0] > 0 ) limen::inventory::add( *holder, ::kindOf( m, 0 ), (uint32_t) m.run.clip[0], fire.most );
		m.run.clip[0] = 0;
		m.run.with[0] = next;
		::startReload( weapon, *holder, m );
		::told( *holder, weapon );
		weapon.wake();
		return true;
	}
	return false;
}
bool limen::weapon::is( limen::Object& weapon ) { return weapon.hasComponent<State>(); }
uint32_t limen::weapon::last( limen::Object& weapon ) { return weapon.hasComponent<State>() ? weapon.getComponent<State>().run.last : 0; }
bool limen::weapon::portal( limen::Object& weapon, uint32_t which ) { return weapon.hasComponent<State>() && ::fireOf( weapon.getComponent<State>(), which ? 1 : 0 ).kind == Kind::PORTAL; }
bool limen::weapon::placeable( limen::Object& weapon, uint32_t which ) {
	if ( !limen::weapon::portal( weapon, which ) ) return false;
	auto* holder = ::holderOf( weapon );
	if ( !holder ) return false;
	// (as it was while the eye and the portals are where they were: a fit that finds nothing tries a thousand places, a crosshair asks ten times a
	// second of each portal)
	struct Asked { size_t weapon = 0; uint32_t which = 0; pod::Transform<> eye; limen::stl::vector<pod::Vector3f> portals; bool fitted = false; };
	static thread_local Asked asked[2];
	const auto eye = ::eyeOf( *holder );
	limen::stl::vector<pod::Vector3f> portals;
	for ( const uint32_t second : { 0u, 1u } ) if ( const auto* p = limen::PortalBehavior::find( ::fireOf( weapon.getComponent<State>(), which ? 1 : 0 ).group, second != 0 ); p && p->getComponent<limen::PortalBehavior::State>().open ) portals.emplace_back( limen::transform::flatten( p->getComponent<pod::Transform<>>() ).position );
	auto& last = asked[which ? 1 : 0];
	if ( last.weapon == weapon.uid() && last.which == which && limen::vector::distanceSquared( last.eye.position, eye.position ) < 1.0e-6f
		&& limen::vector::dot( last.eye.orientation, eye.orientation ) > 0.9999999f && last.portals == portals ) return last.fitted;
	last = { weapon.uid(), which, eye, portals, ::aim( *holder, eye, ::fireOf( weapon.getComponent<State>(), which ? 1 : 0 ), which ? 1 : 0 ).fitted };
	return last.fitted;
}
float limen::weapon::charged( limen::Object& weapon ) {
	if ( !weapon.hasComponent<State>() ) return -1.0f;
	const auto& m = weapon.getComponent<State>();
	if ( m.primary.clip <= 0 || !m.primary.ammo.empty() ) return -1.0f;
	return std::clamp( (float) std::max<int32_t>( 0, m.run.clip[0] < 0 ? m.primary.clip : m.run.clip[0] ) / (float) m.primary.clip, 0.0f, 1.0f );
}
bool limen::weapon::charge( limen::Object& weapon, float share ) {
	const float now = limen::weapon::charged( weapon );
	if ( now < 0.0f || now >= 1.0f || share <= 0.0f ) return false;
	auto& m = weapon.getComponent<State>();
	const int32_t full = m.primary.clip, at = m.run.clip[0] < 0 ? full : m.run.clip[0];
	m.run.clip[0] = std::min<int32_t>( full, at + std::max<int32_t>( 1, (int32_t) std::ceil( share * (float) full ) ) );
	if ( auto* holder = ::holderOf( weapon ) ) ::told( *holder, weapon );
	weapon.wake();
	return true;
}

void limen::WeaponBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	// full as it starts
	for ( uint32_t which = 0; which < 2; ++which ) if ( m.run.clip[which] < 0 && ::fireOf( m, which ).clip > 0 ) m.run.clip[which] = ::fireOf( m, which ).clip;
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Output{ "OnFire", limen::io::Kind::NONE, "its first trigger fired (its holder the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnFire2", limen::io::Kind::NONE, "its second trigger fired (its holder the activator)" } );
	// told to fire, by its holder's eye, else out of its own barrel (Portal's gun on its pedestal), with nothing spent; told to charge, its effect
	const auto fireBy = []( uint32_t which ) {
		return [which]( limen::Entity& e, const limen::io::Message& ) {
			auto& o = e.as<limen::Object>();
			auto& m = o.getComponent<State>();
			if ( ::fireOf( m, which ).kind == Kind::NONE ) return;
			auto* holder = ::holderOf( o );
			::shoot( o, holder ? *holder : o, m, which );
		};
	};
	const auto chargeBy = []( uint32_t which ) {
		return [which]( limen::Entity& e, const limen::io::Message& ) {
			auto& o = e.as<limen::Object>();
			auto& m = o.getComponent<State>();
			const auto& charge = ::fireOf( m, which ).charge;
			if ( charge.effect.empty() ) return;
			auto* holder = ::holderOf( o );
			pod::Vector3f at = {};
			const auto eye = holder ? ::eyeOf( *holder ) : ::barrelOf( o, m );
			if ( !holder || !limen::inventory::muzzle( o, at ) ) at = holder ? ::muzzleOf( eye ) : eye.position;
			limen::particles::play( charge.effect, at, eye.orientation );
		};
	};
	limen::io::declare( self, limen::io::Input{ "Fire", limen::io::Kind::NONE, "its first trigger's shot", fireBy( 0 ) } );
	limen::io::declare( self, limen::io::Input{ "Fire2", limen::io::Kind::NONE, "its second trigger's shot", fireBy( 1 ) } );
	limen::io::declare( self, limen::io::Input{ "Charge", limen::io::Kind::NONE, "its first trigger's charge effect at its muzzle", chargeBy( 0 ) } );
	limen::io::declare( self, limen::io::Input{ "Charge2", limen::io::Kind::NONE, "its second trigger's", chargeBy( 1 ) } );
	// (Portal's names)
	limen::io::declare( self, limen::io::Input{ "FirePortal1", limen::io::Kind::NONE, "as Fire", fireBy( 0 ) } );
	limen::io::declare( self, limen::io::Input{ "FirePortal2", limen::io::Kind::NONE, "as Fire2", fireBy( 1 ) } );
	limen::io::declare( self, limen::io::Input{ "ChargePortal1", limen::io::Kind::NONE, "as Charge", chargeBy( 0 ) } );
	limen::io::declare( self, limen::io::Input{ "ChargePortal2", limen::io::Kind::NONE, "as Charge2", chargeBy( 1 ) } );
	// taken in hand: drawn, it fires once it is ready; put away, its reload is dropped
	this->addHook( "item:Equip.%UID%", [&]( limen::inventory::Hand& hand ) {
		auto& m = this->getComponent<State>();
		m.run.next = std::max( m.run.next, limen::time::current + m.deploy );
		m.run.down[0] = m.run.down[1] = m.run.was[0] = m.run.was[1] = false;
		if ( auto* holder = limen::Entity::find( hand.holder ) ) limen::inventory::sound( self, *holder, m.sounds.deploy );
	} );
	this->addHook( "item:Holster.%UID%", [&]( limen::inventory::Hand& hand ) {
		auto& m = this->getComponent<State>();
		m.run.loaded = 0.0;
		m.run.after = 0.0;
		m.run.charged = 0.0;
		m.run.reloading = false;
		m.run.down[0] = m.run.down[1] = false;
		m.run.wound[0] = m.run.wound[1] = false;
		if ( auto* holder = limen::Entity::find( hand.holder ) ) ::zoom( holder->as<limen::Object>(), m, 0.0f );
	} );
}
void limen::WeaponBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& m = this->getComponent<State>();
	auto* holder = ::holderOf( self );
	// out of hand: nothing (its item freezes it while stowed)
	if ( !::inHand( self, holder ) ) { m.run.hand = false; this->sleepAt( limen::scene::SLEEP_MOVER, token ); return; }
	m.run.hand = true;
	const double now = limen::time::current;
	const bool wasDown[2] = { m.run.was[0], m.run.was[1] };
	bool reloadPressed = false;
	if ( limen::inventory::controls( *holder ) ) {
		m.run.down[0] = limen::inputs::action( "attack" );
		m.run.down[1] = limen::inputs::action( "attack2" );
		const bool reloadHeld = limen::inputs::action( "reload" );
		reloadPressed = reloadHeld && !m.run.reloadHeld;
		m.run.reloadHeld = reloadHeld;
	}
	// its reload done: its clip filled; one that loads a round at a time goes on until it is full or a trigger is pulled
	if ( m.run.loaded > 0.0 && now >= m.run.loaded ) {
		m.run.loaded = 0.0;
		::fill( *holder, m );
		::told( *holder, self );
		if ( m.single && !m.run.down[0] && !m.run.down[1] && ::fillable( *holder, m ) ) ::startReload( self, *holder, m );
		else if ( m.single ) ::endReload( self, m );
	}
	if ( reloadPressed ) ::startReload( self, *holder, m );
	// a shot, its ammo spent
	const auto release = [&]( uint32_t which ) {
		const auto& fire = ::fireOf( m, which );
		::spend( *holder, m, which );
		::shoot( self, *holder, m, which );
		m.run.next = now + fire.rate;
		// its after (a pump) while rounds are left to chamber; the last one's is the reload's (Source's shotgun: m_bNeedPump)
		if ( ( !fire.after.animation.empty() || !fire.after.sound.empty() ) && ( fire.clip <= 0 || m.run.clip[which] > 0 ) ) { m.run.after = now + fire.after.delay; m.run.afterOf = which; }
		::told( *holder, self );
	};
	// a charged one goes, if it still has what to fire
	if ( m.run.charged > 0.0 && now >= m.run.charged ) {
		m.run.charged = 0.0;
		if ( ::loaded( *holder, m, m.run.chargeOf ) ) release( m.run.chargeOf );
	}
	for ( uint32_t which = 0; which < 2; ++which ) {
		const auto& fire = ::fireOf( m, which );
		const bool down = m.run.down[which], pressed = down && !wasDown[which], released = !down && wasDown[which];
		if ( !down ) m.run.dry[which] = false;
		if ( pressed ) m.run.since[which] = now;
		if ( fire.kind == Kind::NONE ) continue;
		// one that zooms: a pull zooms its holder's eye, another back
		if ( fire.kind == Kind::ZOOM ) { if ( pressed ) ::zoom( *holder, m, m.run.unzoomed > 0.0f ? 0.0f : fire.fov ); continue; }
		// one that loads a round at a time stops loading for a pull
		if ( pressed && m.single && m.run.loaded > 0.0 && ::loaded( *holder, m, which ) ) { m.run.loaded = 0.0; m.run.next = now; m.run.reloading = false; }
		// a thrown one goes as its trigger is let go, one that winds up as it is let go once wound, others as it is pulled (or held, automatic)
		const double ready = pressed && fire.tap > 0.0f ? m.run.next - ( fire.rate - fire.tap ) : m.run.next;
		const bool idle = now >= ready && m.run.loaded <= 0.0 && m.run.charged <= 0.0;
		if ( fire.windsUp ) {
			if ( pressed && idle && ::loaded( *holder, m, which ) ) { m.run.wound[which] = true; limen::inventory::animate( self, "windup", "", true ); }
			if ( !released || !m.run.wound[which] ) continue;
			m.run.wound[which] = false;
		}
		const bool wants = fire.windsUp || ( fire.kind == Kind::THROWN ? released : ( pressed || ( down && fire.automatic ) ) );
		if ( !wants || !idle ) continue;
		if ( !::loaded( *holder, m, which ) ) {
			// nothing to fire: a click, and a reload where there is ammo to fill it with
			if ( !m.run.dry[which] ) {
				m.run.dry[which] = true;
				limen::inventory::sound( self, *holder, m.sounds.empty );
				limen::inventory::animate( self, "empty" );
				m.run.next = now + std::max( 0.2f, fire.tap > 0.0f ? fire.tap : 0.0f );
			}
			::startReload( self, *holder, m );
			continue;
		}
		// one that charges: its charge, its shot once that is done
		::lunge( *holder, fire );
		if ( fire.charge.delay > 0.0f ) {
			m.run.charged = m.run.next = now + fire.charge.delay;
			m.run.chargeOf = which;
			limen::inventory::sound( self, *holder, fire.charge.sound );
			if ( !fire.charge.animation.empty() ) limen::inventory::animate( self, fire.charge.animation );
			continue;
		}
		release( which );
	}
	// an empty clip fills itself once it can (Source's)
	if ( m.run.loaded <= 0.0 && now >= m.run.next ) {
		const auto& fire = m.primary;
		if ( fire.clip > 0 && !::kindOf( m, 0 ).empty() && m.run.clip[0] == 0 && !m.run.down[0] ) ::startReload( self, *holder, m );
	}
	// a shot's after (a pump), once its animation is done
	if ( m.run.after > 0.0 && now >= m.run.after ) {
		const auto& after = ::fireOf( m, m.run.afterOf ).after;
		m.run.after = 0.0;
		limen::inventory::sound( self, *holder, after.sound );
		if ( !after.animation.empty() ) limen::inventory::animate( self, after.animation );
	}
	m.run.was[0] = m.run.down[0]; m.run.was[1] = m.run.down[1];
	// (in hand it ticks: its triggers are read each frame)
}
static limen::init::Registration WeaponBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::WeaponBehavior::tick, limen::scene::SLEEP_MOVER ); } );
// `ammo`: the player's weapon in hand switched to its next kind of ammo
static limen::init::Registration WeaponCommands( []{
	limen::console::registerCommand( "ammo", "switches the weapon in hand to its next kind of ammo it has (AP rounds): ammo", []( const limen::stl::vector<limen::stl::string>& ) -> limen::stl::string {
		if ( limen::scene::scenes.empty() ) return "error: no scene";
		auto& player = limen::scene::current().getPlayer().as<limen::Object>();
		auto* weapon = limen::inventory::held( player );
		if ( !weapon || !limen::weapon::is( *weapon ) ) return "error: no weapon in hand";
		return limen::weapon::switchAmmo( *weapon ) ? limen::weapon::ammoKind( *weapon ) : "";
	} );
} );
void limen::WeaponBehavior::render( limen::Object& self ) {}
void limen::WeaponBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::WeaponBehavior::State::properties() {
	using Self = limen::WeaponBehavior::State;
	using K = limen::WeaponBehavior::Kind;
	#define LIMEN_WEAPON_FIRE( TRIGGER, NAME ) \
		LIMEN_PROPERTY( TRIGGER.kind, "weapon." NAME ".kind", "what it does: hitscan (bullets), projectile (launched), melee (a strike), thrown (as it is let go); none" ).named( { { "none", K::NONE }, { "hitscan", K::HITSCAN }, { "projectile", K::PROJECTILE }, { "melee", K::MELEE }, { "thrown", K::THROWN }, { "zoom", K::ZOOM }, { "portal", K::PORTAL } } ), \
		LIMEN_PROPERTY( TRIGGER.group, "weapon." NAME ".group", "portal: its portals' group (each trigger its own of the two)" ), \
		LIMEN_PROPERTY( TRIGGER.damage, "weapon." NAME ".damage", "a bullet's or a strike's damage" ), \
		LIMEN_PROPERTY( TRIGGER.hurts, "weapon." NAME ".hurts", "its damage's kinds (limen::damage bits)" ), \
		LIMEN_PROPERTY( TRIGGER.bullets, "weapon." NAME ".bullets", "bullets a shot (pellets)" ).min( 1 ), \
		LIMEN_PROPERTY( TRIGGER.spread, "weapon." NAME ".spread", "degrees across the cone bullets leave in" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.range, "weapon." NAME ".range", "metres a bullet goes, a strike reaches" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.rate, "weapon." NAME ".rate", "seconds from a shot to the next" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.tap, "weapon." NAME ".tap", "seconds from a shot to one pressed for again, sooner than its rate; 0 none" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.automatic, "weapon." NAME ".automatic", "held, it fires again" ), \
		LIMEN_PROPERTY( TRIGGER.impulse, "weapon." NAME ".impulse", "N s a bullet pushes what it hits" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.ammo, "weapon." NAME ".ammo", "the kind of item it uses; none: it needs none" ), \
		LIMEN_PROPERTY( TRIGGER.alternates, "weapon." NAME ".alternates", "other kinds of ammo it takes, switched to in turn" ), \
		LIMEN_PROPERTY( TRIGGER.alternateDamage, "weapon." NAME ".alternateDamage", "each other kind's damage, by place; 0 its own" ), \
		LIMEN_PROPERTY( TRIGGER.alternateHurts, "weapon." NAME ".alternateHurts", "each other kind's damage's kinds, by place; 0 its own" ), \
		LIMEN_PROPERTY( TRIGGER.uses, "weapon." NAME ".uses", "ammo a shot" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.clip, "weapon." NAME ".clip", "rounds its clip holds; -1 none, it fires from its holder's ammo" ).min( -1 ), \
		LIMEN_PROPERTY( TRIGGER.shares, "weapon." NAME ".shares", "it fires from the first trigger's clip" ), \
		LIMEN_PROPERTY( TRIGGER.brings, "weapon." NAME ".brings", "rounds its first holder is given as ammo" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.most, "weapon." NAME ".most", "the most of its ammo one holds, for what it gives; 0 no limit" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.projectile, "weapon." NAME ".projectile", "what it launches, a description" ).file(), \
		LIMEN_PROPERTY( TRIGGER.fov, "weapon." NAME ".fov", "zoom: its holder's eye's field of view while zoomed, degrees up and down" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.speed, "weapon." NAME ".speed", "its projectile's speed, m/s" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.sound, "weapon." NAME ".sound", "a shot's sound, a strike's that misses" ).file(), \
		LIMEN_PROPERTY( TRIGGER.hit, "weapon." NAME ".hit", "a strike's sound where it hits" ).file(), \
		LIMEN_PROPERTY( TRIGGER.hitWorld, "weapon." NAME ".hitWorld", "a strike's sound where it hits what has no health (a wall); none its hit" ).file(), \
		LIMEN_PROPERTY( TRIGGER.animation, "weapon." NAME ".animation", "its view model's animation; fire (fire2 the second's) when none" ), \
		LIMEN_PROPERTY( TRIGGER.kick.min, "weapon." NAME ".kick.min", "its holder's view thrown a shot, degrees up, right, rolled: at least" ), \
		LIMEN_PROPERTY( TRIGGER.kick.max, "weapon." NAME ".kick.max", "its holder's view thrown a shot: at most" ), \
		LIMEN_PROPERTY( TRIGGER.kick.climb, "weapon." NAME ".kick.climb", "degrees more up as it is held (a third across, an eighth rolled)" ), \
		LIMEN_PROPERTY( TRIGGER.kick.climbs, "weapon." NAME ".kick.climbs", "seconds held until it climbs all of that" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.flash, "weapon." NAME ".flash", "its muzzle's light at a shot, its power; 0 none" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.muzzle.images, "weapon." NAME ".muzzle.images", "its muzzle's flash at a shot, one of these pictures; none none" ).file(), \
		LIMEN_PROPERTY( TRIGGER.muzzle.size, "weapon." NAME ".muzzle.size", "its muzzle's flash, metres across as its view is drawn" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.after.animation, "weapon." NAME ".after.animation", "its view's animation once its shot's is done (a pump)" ), \
		LIMEN_PROPERTY( TRIGGER.after.sound, "weapon." NAME ".after.sound", "a sound then" ).file(), \
		LIMEN_PROPERTY( TRIGGER.after.delay, "weapon." NAME ".after.delay", "seconds after the shot" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.charge.delay, "weapon." NAME ".charge.delay", "seconds from the pull to its shot (a charge); 0 none" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.charge.sound, "weapon." NAME ".charge.sound", "a sound as it charges" ).file(), \
		LIMEN_PROPERTY( TRIGGER.charge.animation, "weapon." NAME ".charge.animation", "its view's animation as it charges" ), \
		LIMEN_PROPERTY( TRIGGER.charge.effect, "weapon." NAME ".charge.effect", "an effect at its muzzle as it is told to charge (Charge)" ), \
		LIMEN_PROPERTY( TRIGGER.windsUp, "weapon." NAME ".windsUp", "held, it winds up (its view's windup) and goes as it is let go" ), \
		LIMEN_PROPERTY( TRIGGER.lunge.by, "weapon." NAME ".lunge.by", "its holder's eye carried this far ahead as it swings, metres; 0 none" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.lunge.out, "weapon." NAME ".lunge.out", "seconds it is carried ahead over" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.lunge.back, "weapon." NAME ".lunge.back", "seconds it comes back over" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.decals, "weapon." NAME ".decals", "a hit's mark on what does not move, pictures by surface (`default` any other's)" ).file(), \
		LIMEN_PROPERTY( TRIGGER.decal, "weapon." NAME ".decal", "a mark's size, metres across" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.tracer, "weapon." NAME ".tracer", "a bullet's streak from the muzzle, a picture (a portal's shot: what flies); none: none" ).file(), \
		LIMEN_PROPERTY( TRIGGER.tint, "weapon." NAME ".tint", "its tracer's colour" ), \
		LIMEN_PROPERTY( TRIGGER.fizzle, "weapon." NAME ".fizzle", "a portal's: an effect where its shot fits none" ), \
		LIMEN_PROPERTY( TRIGGER.stream, "weapon." NAME ".stream", "a portal's: an effect that flies with its shot, its tracer where none" ), \
		LIMEN_PROPERTY( TRIGGER.tracers, "weapon." NAME ".tracers", "every how many bullets has a streak" ).min( 0 ), \
		LIMEN_PROPERTY( TRIGGER.tracerWidth, "weapon." NAME ".tracer width", "its streak's width, metres" ).min( 0 )
	static const auto table = limen::property::table<Self>( "weapon", {
		LIMEN_WEAPON_FIRE( primary, "primary" ),
		LIMEN_WEAPON_FIRE( secondary, "secondary" ),
		LIMEN_PROPERTY( reload, "weapon.reload", "seconds a reload takes; a round's when it loads one at a time" ).min( 0 ),
		LIMEN_PROPERTY( single, "weapon.single", "it loads a round at a time" ),
		LIMEN_PROPERTY( reloadStart, "weapon.reloadStart", "one that loads a round at a time: seconds before its first round" ).min( 0 ),
		LIMEN_PROPERTY( reloadEnd, "weapon.reloadEnd", "one that loads a round at a time: seconds after its last" ).min( 0 ),
		LIMEN_PROPERTY( deploy, "weapon.deploy", "seconds from being taken in hand until it fires" ).min( 0 ),
		LIMEN_PROPERTY( activities, "weapon.activities", "what its holder (an NPC) plays in place of its own activities while it holds it, by them" ),
		LIMEN_PROPERTY( sounds.empty, "weapon.sounds.empty", "its trigger pulled with nothing to fire" ).file(),
		LIMEN_PROPERTY( sounds.reload, "weapon.sounds.reload", "reloading" ).file(),
		LIMEN_PROPERTY( sounds.deploy, "weapon.sounds.deploy", "taken in hand" ).file(),
		LIMEN_PROPERTY( barrel.at, "weapon.barrel.at", "where its shots leave it while nothing holds it, in its own frame" ),
		LIMEN_PROPERTY( barrel.way, "weapon.barrel.way", "which way they go, in its own frame" ),
	} );
	#undef LIMEN_WEAPON_FIRE
	return table;
}
// its clips' rounds, which ammo each holds (2; 1 had none), the eye's field of view it zoomed from (3)
void limen::WeaponBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	writer.u8( 4 );
	writer.u32( (uint32_t) ( run.clip[0] + 1 ) );
	writer.u32( (uint32_t) ( run.clip[1] + 1 ) );
	writer.u8( run.brought ? 1 : 0 );
	writer.u8( (uint8_t) run.with[0] );
	writer.u8( (uint8_t) run.with[1] );
	writer.f32( run.unzoomed );
	writer.u8( run.last );
}
void limen::WeaponBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	const uint8_t version = reader.u8();
	if ( version < 1 || version > 4 ) return;
	const int32_t a = (int32_t) reader.u32() - 1, b = (int32_t) reader.u32() - 1;
	const bool brought = reader.u8() != 0;
	const uint32_t with0 = version >= 2 ? reader.u8() : 0, with1 = version >= 2 ? reader.u8() : 0;
	const float unzoomed = version >= 3 ? reader.f32() : 0.0f;
	const uint8_t last = version >= 4 ? reader.u8() : 0;
	if ( !reader.ok() ) return;
	run.last = last;
	run.clip[0] = a;
	run.clip[1] = b;
	run.brought = brought;
	run.with[0] = with0;
	run.with[1] = with1;
	run.unzoomed = unzoomed;
}
