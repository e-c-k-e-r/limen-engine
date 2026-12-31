#include <limen/engine/portal/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/mesh/bvh.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/utils/string/ext.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/inventory/behavior.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/particles/behavior.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/sound/sound.h>
#include <limen/ext/json/json.h>
#include <limen/engine/settings/settings.h>

#include <algorithm>
#include <array>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PortalBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PortalBehavior, ticks = true, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::NoPortalBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::NoPortalBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::PortalDetectorBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PortalDetectorBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::CleanserBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::CleanserBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	// it opens or closes where it is: its sound and effect there (out of the surface it is on)
	void announce( limen::Object& self, bool open, const pod::Transform<>& at ) {
		const auto& m = self.getComponent<limen::PortalBehavior::State>();
		const auto& sound = open ? m.sounds.open : m.run.fizzled && !m.sounds.fizzle.empty() ? m.sounds.fizzle : m.sounds.close;
		const auto& effect = open ? m.effects.open : m.effects.close;
		if ( !sound.empty() ) limen::sound::playAt( at.position, sound );
		if ( !effect.empty() ) limen::particles::play( effect, at.position + limen::quaternion::rotate( at.orientation, pod::Vector3f{ 0, 0, 0.01f } ), at.orientation );
	}
}
namespace {
	using State = limen::PortalBehavior::State;
	using Kind = limen::io::Kind;

	// the portals there are (by group they find each other), and where none may be put
	limen::stl::vector<limen::Object*> portals, noPortals, detectors, cleansers;
	limen::Object* partnerOf( limen::Object& self );
	// a portal's opening (its rectangle, flat) meets a detector's box
	bool meets( limen::Object& portal, limen::Object& detector ) {
		if ( !detector.hasComponent<pod::PhysicsBody>() ) return false;
		const auto& box = detector.getComponent<pod::PhysicsBody>().bounds;
		const auto& m = portal.getComponent<limen::PortalBehavior::State>();
		const auto at = limen::transform::flatten( portal.getComponent<pod::Transform<>>() );
		const auto right = limen::quaternion::rotate( at.orientation, pod::Vector3f{ m.size.x * 0.5f, 0, 0 } ), up = limen::quaternion::rotate( at.orientation, pod::Vector3f{ 0, m.size.y * 0.5f, 0 } );
		pod::Vector3f lo = at.position, hi = at.position;
		for ( const float x : { -1.0f, 1.0f } ) for ( const float y : { -1.0f, 1.0f } ) { const auto corner = at.position + right * x + up * y; lo = limen::vector::min( lo, corner ); hi = limen::vector::max( hi, corner ); }
		return lo.x <= box.max.x && hi.x >= box.min.x && lo.y <= box.max.y && hi.y >= box.min.y && lo.z <= box.max.z && hi.z >= box.min.z;
	}
	// what is held still to the surface where it opens and falls when told (Ragdoll) is told so: a security camera falls off its wall; what is held
	// still (physics.still) whose place is on its opening, a quarter metre round it, half a metre off its plane
	void release( limen::Object& portal ) {
		const auto& m = portal.getComponent<limen::PortalBehavior::State>();
		const auto placed = limen::transform::flatten( portal.getComponent<pod::Transform<>>() );
		const auto axes = limen::transform::axes( placed );
		limen::stl::vector<limen::Object*> held;
		portal.getRootParent().process( [&]( limen::Entity* entity ) {
			if ( entity == &portal || !entity->hasComponent<limen::ObjectBehavior::State>() || !entity->getComponent<limen::ObjectBehavior::State>().physics.still || !limen::io::takes( *entity, "Ragdoll" ) ) return;
			if ( !entity->hasComponent<pod::Transform<>>() ) return;
			const auto d = limen::transform::flatten( entity->getComponent<pod::Transform<>>() ).position - placed.position;
			if ( std::abs( limen::vector::dot( d, axes.forward ) ) > 0.5f ) return;
			if ( std::abs( limen::vector::dot( d, axes.right ) ) > 0.5f * m.size.x + 0.25f || std::abs( limen::vector::dot( d, axes.up ) ) > 0.5f * m.size.y + 0.25f ) return;
			held.emplace_back( &entity->as<limen::Object>() );
		} );
		for ( auto* object : held ) {
			limen::io::Message message; message.input = "Ragdoll"; message.caller = portal.uid();
			limen::io::input( *object, message );
		}
	}
	// what each active detector of its group whose box it meets is told of a portal put there (Portal's CProp_Portal::NewLocation)
	void detect( limen::Object& portal, limen::Object* only = nullptr ) {
		const auto& m = portal.getComponent<limen::PortalBehavior::State>();
		if ( !m.open ) return;
		if ( !only ) ::release( portal );
		for ( auto* detector : ::detectors ) {
			if ( only && detector != only ) continue;
			const auto& d = detector->getComponent<limen::PortalDetectorBehavior::State>();
			if ( !d.active || ( d.group >= 0 && d.group != m.group ) || !::meets( portal, *detector ) ) continue;
			limen::io::fire( *detector, m.second ? "OnStartTouchPortal2" : "OnStartTouchPortal1", {}, portal.uid() );
			auto* partner = ::partnerOf( portal );
			if ( !partner || !partner->getComponent<limen::PortalBehavior::State>().open ) continue;
			limen::io::fire( *detector, "OnStartTouchLinkedPortal", {}, portal.uid() );
			if ( ::meets( *partner, *detector ) ) limen::io::fire( *detector, "OnStartTouchBothLinkedPortals", {}, detector->uid() );
		}
	}
	// by group, as Portal links them (CProp_Portal::UpdatePortalLinkage): an open one keeps the open one it was with while that one keeps it, else takes
	// one of its group that is open and with none (the other of the two first)
	limen::Object* portalOf( size_t uid ) {
		auto* e = uid ? limen::Entity::find( uid ) : nullptr;
		return e && e->hasComponent<State>() ? &e->as<limen::Object>() : nullptr;
	}
	limen::Object* keptBy( limen::Object& self ) {
		const auto& m = self.getComponent<State>();
		auto* other = ::portalOf( m.run.partner );
		if ( !m.open || !other ) return nullptr;
		const auto& o = other->getComponent<State>();
		return o.open && o.group == m.group && ( o.run.partner == self.uid() || o.run.partner == 0 ) ? other : nullptr;
	}
	// its partner: by group (above); else as an input would find its `partner`, a portal; none: NULL
	limen::Object* partnerOf( limen::Object& self ) {
		const auto& m = self.getComponent<State>();
		if ( m.group >= 0 ) {
			if ( !m.open ) return nullptr;
			if ( auto* kept = ::keptBy( self ) ) return kept;
			limen::Object* found = nullptr;
			for ( auto* other : ::portals ) {
				if ( other == &self ) continue;
				const auto& o = other->getComponent<State>();
				if ( o.group != m.group || !o.open || ( ::keptBy( *other ) && o.run.partner != self.uid() ) ) continue;
				if ( !found || ( o.second != m.second && found->getComponent<State>().second == m.second ) ) found = other;
			}
			return found;
		}
		if ( m.partner.empty() ) return nullptr;
		auto* state = limen::io::stateOf( self );
		if ( !state ) return nullptr;
		limen::io::Message message; message.caller = self.uid();
		for ( auto* e : limen::io::targets( *state, m.partner, &self, message ) ) {
			if ( !e || e == &self || !e->hasComponent<State>() ) continue;
			return &e->as<limen::Object>();
		}
		return nullptr;
	}
	// what the physics is told of it: where it is, how big, where it leads (its partner while both are open)
	void push( limen::Object& self ) {
		auto& m = self.getComponent<State>();
		auto& world = limen::physics::getWorld();
		const auto placed = limen::transform::flatten( self.getComponent<pod::Transform<>>() );
		pod::Portal portal;
		portal.position = placed.position;
		portal.orientation = placed.orientation;
		portal.half = m.size * 0.5f;
		portal.rectangle = m.rectangle;
		portal.depth = m.depth;
		portal.rise = m.rise; portal.riseBetweenFloors = m.riseBetweenFloors; portal.riseCharacter = m.riseCharacter; portal.fastest = m.fastest;
		portal.owner = &self;
		auto* partner = ::partnerOf( self );
		m.run.partner = partner ? partner->uid() : 0;
		if ( partner && m.group >= 0 ) partner->getComponent<State>().run.partner = self.uid(); // (taken: it is with this one)
		// (one of another world, the scene's before it was made again, leads nowhere until it is given to this one)
		if ( m.run.world != &world ) m.run.id = 0;
		if ( m.open && partner && partner->getComponent<State>().open && partner->getComponent<State>().run.world == &world ) portal.partner = partner->getComponent<State>().run.id;
		if ( m.run.id ) { portal.id = m.run.id; if ( !limen::physics::setPortal( world, portal ) ) m.run.id = 0; }
		if ( !m.run.id ) m.run.id = limen::physics::addPortal( world, portal );
		m.run.world = &world;
		m.run.placed = true;
		m.run.position = placed.position;
		m.run.orientation = placed.orientation;
	}
	// who passed portals: told to the portals they went into and came out of (Portal's outputs), once a frame
	void told() {
		static size_t frame = (size_t) -1;
		if ( frame == limen::time::frame ) return;
		frame = limen::time::frame;
		const auto passes = limen::physics::takePortalPasses( limen::physics::getWorld() );
		if ( passes.empty() ) return;
		const auto portals = limen::physics::getPortals( limen::physics::getWorld() );
		auto ownerOf = [&]( uint32_t id ) -> limen::Object* {
			for ( const auto& p : portals ) if ( p.id == id ) return (limen::Object*) p.owner;
			return nullptr;
		};
		for ( const auto& pass : passes ) {
			auto* who = pass.uid ? limen::Entity::find( pass.uid ) : nullptr;
			const bool player = who && limen::scene::current().getPlayer().uid() == who->uid();
			auto* from = ownerOf( pass.from ); auto* to = ownerOf( pass.to );
			if ( from ) limen::io::fire( *from, player ? "OnPlayerTeleportFromMe" : "OnEntityTeleportFromMe", {}, pass.uid );
			if ( to ) limen::io::fire( *to, player ? "OnPlayerTeleportToMe" : "OnEntityTeleportToMe", {}, pass.uid );
			// (the player hears itself go in and come out, lower and softer the slower it goes: Portal's 80 + 0.03 a unit a second of pitch, 0.3 +
			// 0.00075 of volume, over its sounds' half volume)
			if ( player ) {
				const float speed = who->hasComponent<pod::PhysicsBody>() ? limen::vector::norm( who->getComponent<pod::PhysicsBody>().velocity ) / 0.0254f : 0.0f;
				limen::sound::Play played;
				played.pitch = ( 80.0f + speed * 0.03f ) / 100.0f;
				played.volume = std::min( 0.3f + speed * 0.00075f, 1.0f ) / 0.5f;
				if ( from && !from->getComponent<State>().sounds.enter.empty() ) limen::sound::play( *who, from->getComponent<State>().sounds.enter, played );
				if ( to && !to->getComponent<State>().sounds.exit.empty() ) limen::sound::play( *who, to->getComponent<State>().sounds.exit, played );
			}
			if ( who ) {
				limen::portal::Passed passed;
				passed.from = from ? from->uid() : 0; passed.to = to ? to->uid() : 0;
				who->callHook( "portal:Passed.%UID%", passed );
			}
		}
	}

	// the surface it was set into (`settle`): behind it, a ray from a unit before it to `settle` behind; else the nearest to its middle of those
	// along its other axes, rays in to its middle from `settle` out. Its place on it (fitted) and its turn out of it, its up kept as near as it
	// can be.
	// (Portal's own, with nothing behind, faces its map's +x: the way its walls face where a fixed one was put on its wall turned wrong)
	bool settled( limen::Object& self, pod::Vector3f& at, pod::Quaternion<>& orientation ) {
		const float reach = self.getComponent<State>().settle;
		if ( reach <= 0.0f ) return false;
		const auto placed = limen::transform::flatten( self.getComponent<pod::Transform<>>() );
		const auto axes = limen::transform::axes( placed );
		auto& world = limen::physics::getWorld();
		constexpr float HAIR = 0.0254f;
		const auto meets = [&]( const pod::Vector3f& from, const pod::Vector3f& way, float length, pod::Vector3f& point, pod::Vector3f& normal ) {
			pod::Ray ray; ray.origin = from; ray.direction = way;
			const auto query = limen::physics::rayCast( ray, world, NULL, length );
			if ( !query.hit || !query.body || query.body->inverseMass != 0.0f ) return false;
			normal = limen::vector::normalize( query.contact.normal );
			if ( limen::vector::dot( normal, way ) > 0.0f ) return false; // (its back: from within what it is of)
			point = query.contact.point;
			return true;
		};
		pod::Vector3f point = {}, normal = {};
		bool found = meets( placed.position + axes.forward * HAIR, -axes.forward, reach + HAIR, point, normal );
		if ( !found ) {
			float nearest = reach + HAIR;
			for ( const auto& way : { axes.right, -axes.right, axes.up, -axes.up, axes.forward } ) {
				pod::Vector3f p, n;
				if ( !meets( placed.position + way * reach, -way, reach + HAIR, p, n ) ) continue;
				const float off = limen::vector::norm( p - placed.position );
				if ( off < nearest ) { nearest = off; point = p; normal = n; found = true; }
			}
		}
		if ( !found ) return false;
		// (fitted there as a fired one is: Portal's SetActivatedState verifies a fixed one's place too, a map's portal set into its floor stood on it)
		orientation = limen::portal::frame( normal, axes.up );
		limen::portal::fit( point, normal, limen::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );
		at = point;
		return true;
	}

	// what is behind each of its corners (a little in from them, Portal's PORTAL_BUMP_FORGIVENESS): its entity, null where nothing is (Portal's
	// TestRestingSurfaceThink: brushes alone, so nothing that moves of itself)
	limen::stl::vector<limen::Object*> behind( limen::Object& self, bool& missing ) {
		const auto& m = this->getComponent<State>();
		const auto at = limen::transform::flatten( this->getComponent<pod::Transform<>>() );
		const auto axes = limen::transform::axes( at );
		constexpr float HAIR = 0.0254f;
		const float in = 2.2f * HAIR;
		limen::stl::vector<limen::Object*> found;
		missing = false;
		auto& world = limen::physics::getWorld();
		for ( int corner = 0; corner < 4; ++corner ) {
			const pod::Vector3f from = at.position + axes.right * ( ( corner % 2 ? -1.0f : 1.0f ) * ( m.size.x * 0.5f - in ) ) + axes.up * ( ( corner < 2 ? 1.0f : -1.0f ) * ( m.size.y * 0.5f - in ) ) + axes.forward * HAIR;
			pod::Ray ray; ray.origin = from; ray.direction = -axes.forward;
			const auto query = limen::physics::rayCast( ray, world, NULL, 2.0f * HAIR + 0.02f, pod::Collider::MASK_PHYSICAL, []( const pod::PhysicsBody& body ) { return body.inverseMass == 0.0f; } ); // (past what moves of itself: a box against it)
			if ( !query.hit || !query.body ) { missing = true; found.emplace_back( nullptr ); continue; }
			found.emplace_back( query.body->object );
		}
		return found;
	}
	// the world's, never moving: its brushes, and its static props (Source's DidHitWorld: an autoportal frame's model round a portal in it)
	bool worldly( const limen::Object* o ) { return o && ( o->name().starts_with( "worldspawn" ) || o->name() == "prop_static" ); }
	// what it rests on, watched when it is not the world's alone; where it is on it
	void rest( limen::Object& self ) {
		auto& m = this->getComponent<State>();
		m.run.surface = {};
		if ( !m.open ) return;
		bool missing = false;
		for ( auto* o : ::behind( self, missing ) ) {
			if ( !o || ::worldly( o ) ) continue;
			m.run.surface.uid = o->uid();
			const auto on = limen::transform::flatten( o->getComponent<pod::Transform<>>() );
			const auto at = limen::transform::flatten( this->getComponent<pod::Transform<>>() );
			m.run.surface.on.position = limen::transform::applyInverse( on, at.position );
			m.run.surface.on.orientation = limen::quaternion::multiply( limen::quaternion::inverse( on.orientation ), at.orientation );
			m.run.surface.tested = limen::time::simulation::current;
			break;
		}
	}
	// limen::settings block engine.portals: whether every portal rides what it is on (as each's `portal.rides`)
	struct PortalSettings {
		bool rides = false;
		static const limen::property::Table& properties() {
			using Self = PortalSettings;
			static const auto table = limen::property::table<Self>( "portals", {
				LIMEN_PROPERTY( rides, "rides", "a portal on what moves goes with it while it fits on it; off: it stays, closing once a corner has nothing behind it (Portal's)" ).effects( limen::settings::MENU ),
			} );
			return table;
		}
	} portalSettings;
	static limen::init::Registration portalBlock( []{ limen::settings::add( "engine.portals", ::portalSettings ); } );

	// on what may move: riding, it goes with it; each tenth of a second it closes, fizzling, once a corner has nothing behind it, and stops watching
	// once it is on the world's alone
	void watch( limen::Object& self ) {
		auto& m = this->getComponent<State>();
		if ( !m.run.surface.uid ) return;
		if ( !m.open ) { m.run.surface = {}; return; }
		auto* surface = limen::Entity::find( m.run.surface.uid );
		if ( ( m.rides || ::portalSettings.rides ) && surface ) {
			const auto on = limen::transform::flatten( surface->getComponent<pod::Transform<>>() );
			const pod::Vector3f at = limen::transform::apply( on, m.run.surface.on.position );
			const auto orientation = limen::quaternion::multiply( on.orientation, m.run.surface.on.orientation );
			auto& transform = this->getComponent<pod::Transform<>>();
			const auto now = limen::transform::flatten( transform );
			if ( limen::vector::distanceSquared( now.position, at ) > 1.0e-8f || now.orientation != orientation ) {
				if ( transform.reference ) {
					const auto parent = limen::transform::flatten( *transform.reference );
					transform.position = limen::transform::applyInverse( parent, at );
					transform.orientation = limen::quaternion::multiply( limen::quaternion::inverse( parent.orientation ), orientation );
				} else { transform.position = at; transform.orientation = orientation; }
				limen::PortalBehavior::update( self );
			}
		}
		if ( limen::time::simulation::current - m.run.surface.tested < 0.1 ) return;
		m.run.surface.tested = limen::time::simulation::current;
		bool missing = false;
		const auto found = ::behind( self, missing );
		if ( missing || !surface ) {
			m.open = false;
			m.run.fizzled = true;
			m.run.surface = {};
			limen::PortalBehavior::update( self );
			return;
		}
		if ( std::all_of( found.begin(), found.end(), ::worldly ) ) m.run.surface = {};
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {
		if ( entity.hasComponent<State>() && entity.getComponent<State>().run.placed ) limen::PortalBehavior::update( entity.as<limen::Object>() );
	}
	static limen::init::Registration portalProperties( []{ limen::property::bind<limen::PortalBehavior::State>( ::changed ); limen::property::bind<limen::CleanserBehavior::State>(); limen::property::bind<limen::NoPortalBehavior::State>(); limen::property::bind<limen::PortalDetectorBehavior::State>(); } );
}

void limen::PortalBehavior::update( limen::Object& self ) {
	if ( !this->hasComponent<State>() ) return;
	self.wake(); // (its tick hears and shows it open or close)
	::push( self );
	if ( auto* partner = ::partnerOf( self ) ) ::push( *partner );
	// (its group's find their partners again: one opened or closed)
	const auto group = this->getComponent<State>().group;
	if ( group >= 0 ) for ( auto* other : ::portals ) if ( other != &self && other->getComponent<State>().group == group ) ::push( *other );
}
limen::Object* limen::PortalBehavior::find( int32_t group, bool second ) {
	// (an open one first, as Portal's FindPortal: the one a gun moves)
	limen::Object* closed = nullptr;
	for ( auto* portal : ::portals ) {
		const auto& m = portal->getComponent<State>();
		if ( m.group != group || m.second != second ) continue;
		if ( m.open ) return portal;
		if ( !closed ) closed = portal;
	}
	return closed;
}
void limen::PortalBehavior::place( limen::Object& self, const pod::Vector3f& at, const pod::Quaternion<>& orientation, float after, size_t by ) {
	auto& m = this->getComponent<State>();
	if ( after > 0.0f ) {
		m.run.pending = { .due = true, .when = limen::time::simulation::current + after, .at = at, .orientation = orientation, .by = by };
		limen::io::Message arrive; arrive.input = "Arrive"; arrive.caller = self.uid();
		limen::io::input( self, arrive, after );
		return;
	}
	m.run.pending.due = false;
	// it leaves where it was open: it closes up there as it opens here
	auto& transform = this->getComponent<pod::Transform<>>();
	if ( m.open && m.run.shown ) {
		m.run.left = limen::transform::flatten( transform );
		m.run.closed = limen::time::simulation::current;
		::announce( self, false, m.run.left );
		m.run.shown = false; // (it opens again: heard and seen opening)
	}
	if ( transform.reference ) {
		const auto parent = limen::transform::flatten( *transform.reference );
		transform.position = limen::transform::applyInverse( parent, at );
		transform.orientation = limen::quaternion::multiply( limen::quaternion::inverse( parent.orientation ), orientation );
	} else {
		transform.position = at;
		transform.orientation = orientation;
	}
	this->getComponent<State>().open = true;
	limen::PortalBehavior::update( self );
	::rest( self );
	::detect( self );
	// (a gun's shot put it there: Portal's OnPlacedSuccessfully, by the gun)
	if ( by ) limen::io::fire( self, "OnPlacedSuccessfully", {}, by );
}
bool limen::portal::takes( const pod::PhysicsBody& body, uint32_t feature ) {
	if ( body.inverseMass != 0.0f || body.activity.kinematic ) return false;
	// (by its draw's material, the same for each of that draw's triangles: kept by body and draw while the world's bodies are the same, as the
	// crosshair asks each look, and finding a triangle's material looks through every mesh of the scene)
	struct Kept { const void* world = nullptr; uint64_t revision = 0; limen::stl::unordered_map<uint64_t, bool> takes; };
	static thread_local Kept kept;
	if ( kept.world != body.world || ( body.world && kept.revision != body.world->bodiesRevision ) ) {
		kept.takes.clear();
		kept.world = body.world;
		kept.revision = body.world ? body.world->bodiesRevision : 0;
	}
	uint32_t view = 0xffffffffu;
	if ( body.collider.type == pod::ShapeType::MESH && feature != (uint32_t) -1 ) { const auto [ viewID, triangle ] = pod::BVH::unpackID( feature ); view = (uint32_t) viewID; }
	const uint64_t key = ( (uint64_t) (uintptr_t) &body << 20 ) ^ view;
	if ( auto found = kept.takes.find( key ); found != kept.takes.end() ) return found->second;
	const int32_t material = limen::graph::materialAt( body, feature );
	const bool takes = material < 0 || !( limen::graph::getMaterial( (size_t) material ).flags & pod::Material::Flags::NO_PORTAL );
	kept.takes[key] = takes;
	return takes;
}
const limen::property::Table& limen::portal::Passed::properties() {
	using Self = limen::portal::Passed;
	static const auto table = limen::property::table<Self>( "passed", {
		LIMEN_PROPERTY( from, "from", "the uid of the portal it went in by" ),
		LIMEN_PROPERTY( to, "to", "the uid of the one it came out of" ),
	} );
	return table;
}
float limen::portal::openness( const limen::Object& portal ) {
	const auto* m = std::as_const( portal ).getComponentPointer<limen::PortalBehavior::State>();
	if ( !m || !m->open ) return 0.0f;
	if ( m->opening <= 0.0f || m->run.opened < 0.0 ) return 1.0f;
	return std::clamp( (float) ( ( limen::time::simulation::current - m->run.opened ) / m->opening ), 0.0f, 1.0f );
}
pod::Quaternion<> limen::portal::frame( const pod::Vector3f& normal, const pod::Vector3f& up ) {
	// a turn of +z onto the normal, then about it onto `up` (as it lies on the surface)
	const pod::Vector3f z = { 0, 0, 1 };
	const float facing = limen::vector::dot( z, normal );
	const pod::Quaternion<> onto = facing < -0.9999f ? limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 3.14159265f ) : facing > 0.9999f ? pod::Quaternion<>{ 0, 0, 0, 1 } : limen::quaternion::axisAngle( limen::vector::normalize( limen::vector::cross( z, normal ) ), std::acos( std::clamp( facing, -1.0f, 1.0f ) ) );
	const auto on = up - normal * limen::vector::dot( up, normal );
	if ( limen::vector::norm( on ) < 1.0e-3f ) return onto;
	const auto turnedUp = limen::quaternion::rotate( onto, pod::Vector3f{ 0, 1, 0 } );
	const auto wanted = limen::vector::normalize( on );
	const float roll = std::atan2( limen::vector::dot( limen::vector::cross( turnedUp, wanted ), normal ), limen::vector::dot( turnedUp, wanted ) );
	return limen::quaternion::multiply( limen::quaternion::axisAngle( normal, roll ), onto );
}
namespace {
	// Portal's portal_placement.cpp in metres: a unit, PORTAL_BUMP_FORGIVENESS
	constexpr float UNIT = 0.0254f;
	constexpr float FORGIVEN = 2.0f * UNIT;
	// the world's surfaces alone, not the models standing on them (Portal's MASK_SOLID_BRUSHONLY: an autoportal frame round a wall bumps none)
	bool brushes( const pod::PhysicsBody& body ) { return body.collider.type == pod::ShapeType::MESH; }
	// a segment's way into a box: where it goes in (0 to 1) and that face's normal out of the box; one it starts in or misses, false
	bool enters( const pod::Vector3f& from, const pod::Vector3f& to, const pod::Vector3f& min, const pod::Vector3f& max, float& fraction, pod::Vector3f& normal ) {
		const auto way = to - from;
		float enter = 0.0f, leave = 1.0f, side = 0.0f;
		int axis = -1;
		for ( int a = 0; a < 3; ++a ) {
			if ( std::fabs( way[a] ) < 1.0e-8f ) { if ( from[a] < min[a] || from[a] > max[a] ) return false; continue; }
			float t0 = ( min[a] - from[a] ) / way[a], t1 = ( max[a] - from[a] ) / way[a], s = -1.0f;
			if ( t0 > t1 ) { std::swap( t0, t1 ); s = 1.0f; }
			if ( t0 > enter ) { enter = t0; axis = a; side = s; }
			leave = std::min( leave, t1 );
			if ( enter > leave ) return false;
		}
		if ( axis < 0 ) return false;
		fraction = enter;
		normal = {};
		normal[axis] = side;
		return true;
	}
	// how far a point is from a line through `on` along `along` (Source's CalcDistanceToLine)
	float toLine( const pod::Vector3f& point, const pod::Vector3f& on, const pod::Vector3f& along ) {
		const auto off = point - on;
		const float length = limen::vector::dot( along, along );
		if ( length < 1.0e-12f ) return limen::vector::norm( off );
		return limen::vector::norm( off - along * ( limen::vector::dot( off, along ) / length ) );
	}
	// two boxes, each a middle, its axes and its half sizes along them, overlap (separated along none of their axes nor those across them, by more
	// than `touching`: what only touches does not)
	bool overlap( const pod::Vector3f& c1, const pod::Vector3f ( &a1 )[3], const pod::Vector3f& e1, const pod::Vector3f& c2, const pod::Vector3f ( &a2 )[3], const pod::Vector3f& e2, float touching = 0.0f ) {
		const auto apart = c2 - c1;
		const auto separates = [&]( const pod::Vector3f& axis ) {
			if ( limen::vector::dot( axis, axis ) < 1.0e-10f ) return false;
			float r1 = 0.0f, r2 = 0.0f;
			for ( int i = 0; i < 3; ++i ) { r1 += std::fabs( limen::vector::dot( a1[i], axis ) ) * e1[i]; r2 += std::fabs( limen::vector::dot( a2[i], axis ) ) * e2[i]; }
			return std::fabs( limen::vector::dot( apart, axis ) ) > r1 + r2 - touching * std::sqrt( limen::vector::dot( axis, axis ) );
		};
		for ( int i = 0; i < 3; ++i ) if ( separates( a1[i] ) || separates( a2[i] ) ) return false;
		for ( int i = 0; i < 3; ++i ) for ( int j = 0; j < 3; ++j ) if ( separates( limen::vector::cross( a1[i], a2[j] ) ) ) return false;
		return true;
	}
	// what a trace from a portal's middle out to a corner met (Portal's CPortalCornerFitData): how far toward the corner, its plane's normal (toward
	// the middle), where on the way, the line it makes across the surface and the way off it; a soft bumper's (it moves a portal off once)
	struct Corner {
		bool hit = false, soft = false;
		float fraction = 1.0f;
		pod::Vector3f normal = {}, point = {}, along = {}, bump = {};
		const limen::Object* bumper = nullptr;
	};
	// a portal fitted on a surface as Portal's FitPortalOnSurface does it
	struct Fitter {
		const limen::physics::World& world;
		pod::Vector3f forward = {}, right = {}, up = {};
		pod::Vector2f half = {};
		pod::Vector3f top = {}, bottom = {}, rightEdge = {}, leftEdge = {};
		limen::stl::vector<pod::Transform<>> others; // the open portals facing as it does (a player's)
		limen::stl::vector<const limen::Object*> bumped; // soft bumpers it was moved off (g_FuncBumpingEntityList)

		// where the surface under a way across it from `origin` toward `to` ends, within `within` of the way (Source traces a unit behind the
		// surface, through what it is of; here the world is its faces alone, a slab's hidden sides none): from triangle to triangle of what is
		// under it within a unit of it, the first one's side with nothing past it, its fraction of the way and its line's normal toward the middle
		bool ends( const pod::Vector3f& origin, const pod::Vector3f& to, float within, float& fraction, pod::Vector3f& normal ) const {
			const auto way = to - origin;
			const float length = limen::vector::norm( way );
			if ( length < 1.0e-5f ) return false;
			const auto direction = way / length;
			const pod::Vector2f d = { limen::vector::dot( direction, right ), limen::vector::dot( direction, up ) };
			const auto under = [&]( const pod::Vector3f& point, pod::RayQuery& hit ) {
				pod::Ray probe; probe.origin = point + forward * UNIT; probe.direction = -forward;
				hit = limen::physics::rayCast( probe, world, NULL, 2.0f * UNIT, pod::Collider::MASK_PORTAL, &::brushes );
				return hit.hit && hit.body && hit.body->collider.type == pod::ShapeType::MESH && hit.body->collider.mesh.mesh;
			};
			float t = 0.0f;
			pod::RayQuery hit;
			if ( !under( origin, hit ) ) return false;
			for ( int step = 0; step < 32; ++step ) {
				// (its triangle flat on the surface, about where the way is: the way out of it, by the side it crosses first)
				const auto [ view, triangle ] = pod::BVH::unpackID( hit.contact.featureA );
				const auto tri = limen::mesh::fetchTriangle( *hit.body->collider.mesh.mesh, view, triangle );
				const auto placed = impl::getTransform( *hit.body );
				const auto here = origin + direction * t;
				pod::Vector2f v[3];
				for ( int i = 0; i < 3; ++i ) { const auto w = impl::apply( placed, tri.points[i] ) - here; v[i] = { limen::vector::dot( w, right ), limen::vector::dot( w, up ) }; }
				const float area = ( v[1].x - v[0].x ) * ( v[2].y - v[0].y ) - ( v[1].y - v[0].y ) * ( v[2].x - v[0].x );
				float out = 0.01f;
				pod::Vector2f side = d; // (a sliver of a triangle: its side across the way)
				if ( std::fabs( area ) > 1.0e-8f ) {
					out = FLT_MAX;
					for ( int i = 0; i < 3; ++i ) {
						const auto& p0 = v[i];
						const auto& p1 = v[( i + 1 ) % 3];
						// (its side's normal out of it, away from the third corner)
						pod::Vector2f n = { p1.y - p0.y, p0.x - p1.x };
						if ( n.x * ( v[( i + 2 ) % 3].x - p0.x ) + n.y * ( v[( i + 2 ) % 3].y - p0.y ) > 0.0f ) n = { -n.x, -n.y };
						const float toward = n.x * d.x + n.y * d.y;
						if ( toward <= 1.0e-8f ) continue;
						const float s = std::max( 0.0f, ( n.x * p0.x + n.y * p0.y ) / toward );
						if ( s < out ) { out = s; side = n; }
					}
					if ( out == FLT_MAX ) return false;
				}
				const float left = t + out;
				if ( left >= length * within ) return false;
				t = left + 0.001f;
				if ( under( origin + direction * t, hit ) ) continue;
				fraction = left / length;
				const float l = std::sqrt( side.x * side.x + side.y * side.y );
				normal = -( right * ( side.x / l ) + up * ( side.y / l ) );
				return true;
			}
			return false;
		}
		// from its middle out to `to` across the surface (TracePortalCorner): the nearest of where the surface ends under it (ends), a wall in its
		// way (a unit off it), an open portal's box on that surface (64 units out), a bumper, cleanser or active no-portal volume (2 units short of
		// one). False: none
		bool corner( const pod::Vector3f& origin, const pod::Vector3f& to, Corner& out ) const {
			out = {};
			const auto way = to - origin;
			const float length = limen::vector::norm( way );
			if ( length < 1.0e-5f ) return false;
			const auto direction = way / length;
			// (each plane's normal turned toward the middle: what a surface is of is not told by its triangles' winding, a model's or a flipped face's)
			const auto toward = [&]( const pod::Vector3f& normal ) { const auto n = limen::vector::normalize( normal ); return limen::vector::dot( n, direction ) > 0.0f ? -n : n; };
			float wall = 1.0f;
			pod::Vector3f wallNormal = {};
			{
				pod::Ray ray; ray.origin = origin + forward * UNIT; ray.direction = direction;
				const auto met = limen::physics::rayCast( ray, world, NULL, length, (uint32_t) pod::Collider::MASK_PORTAL | (uint32_t) pod::Collider::CATEGORY_GRATE, &::brushes );
				if ( met.hit ) { wall = met.contact.penetration / length; wallNormal = toward( met.contact.normal ); }
			}
			{
				float f; pod::Vector3f n;
				if ( ends( origin, to, std::min( wall, 1.0f ), f, n ) ) { wall = f; wallNormal = n; }
			}
			const auto start = origin + forward * UNIT, end = to + forward * UNIT;
			float portal = 1.0f;
			pod::Vector3f portalNormal = {};
			for ( const auto& other : others ) {
				const auto inverse = limen::quaternion::inverse( other.orientation );
				float f; pod::Vector3f n;
				if ( !::enters( limen::quaternion::rotate( inverse, start - other.position ), limen::quaternion::rotate( inverse, end - other.position ), { -half.x, -half.y, 0.0f }, { half.x, half.y, 64.0f * UNIT }, f, n ) || f >= portal ) continue;
				portal = f;
				portalNormal = limen::quaternion::rotate( other.orientation, n );
			}
			float bumping = 1.0f;
			pod::Vector3f bumpingNormal = {};
			bool soft = false;
			const limen::Object* bumper = nullptr;
			for ( auto* volume : ::noPortals ) {
				const auto& v = volume->getComponent<limen::NoPortalBehavior::State>();
				if ( !v.active || !volume->hasComponent<pod::PhysicsBody>() ) continue;
				if ( v.bumps && std::find( bumped.begin(), bumped.end(), volume ) != bumped.end() ) continue;
				const auto& b = volume->getComponent<pod::PhysicsBody>().bounds;
				float f; pod::Vector3f n;
				if ( !::enters( start, end, b.min, b.max, f, n ) ) continue;
				if ( !v.bumps ) f = std::max( 0.0f, f - 2.0f * UNIT / length ); // (moved 2 units short of it, so as not to touch it)
				if ( f >= bumping ) continue;
				bumping = f; bumpingNormal = n; soft = v.bumps; bumper = volume;
			}
			for ( auto* cleanser : ::cleansers ) {
				if ( !cleanser->getComponent<limen::CleanserBehavior::State>().enabled || !cleanser->hasComponent<pod::PhysicsBody>() ) continue;
				const auto& b = cleanser->getComponent<pod::PhysicsBody>().bounds;
				float f; pod::Vector3f n;
				if ( !::enters( start, end, b.min, b.max, f, n ) || f >= bumping ) continue;
				bumping = f; bumpingNormal = n; soft = false; bumper = nullptr;
			}
			if ( wall >= 1.0f && portal >= 1.0f && bumping >= 1.0f ) return false;
			if ( wall <= portal && wall <= bumping ) { out.fraction = wall; out.normal = wallNormal; }
			else if ( portal <= bumping ) { out.fraction = portal; out.normal = portalNormal; }
			else { out.fraction = bumping; out.normal = bumpingNormal; out.soft = soft; out.bumper = bumper; }
			return true;
		}
		// the way a portal moves to fit two corners against lines meeting at an angle (FindBumpVectorInCorner): the triangle the corners' points and
		// where those lines meet make, grown until its base is as long as the portal's edge between them
		pod::Vector3f inCorner( const pod::Vector3f& corner1, const pod::Vector3f& corner2, const Corner& one, const Corner& two ) const {
			// (where the lines come nearest each other: Source's CalcLineToLineIntersectionSegment)
			const auto across = one.point - two.point;
			const float d1 = limen::vector::dot( across, two.along ), d2 = limen::vector::dot( two.along, one.along ), d3 = limen::vector::dot( across, one.along );
			const float aa = limen::vector::dot( one.along, one.along ), bb = limen::vector::dot( two.along, two.along ), denominator = aa * bb - d2 * d2;
			if ( std::fabs( denominator ) < 1.0e-10f || bb < 1.0e-10f ) return {};
			const float s = ( d1 * d2 - d3 * bb ) / denominator, t = ( d1 + d2 * s ) / bb;
			const auto meet = ( one.point + one.along * s + two.point + two.along * t ) * 0.5f;
			auto leg = one.point - meet, leg2 = two.point - meet;
			const float legLength = limen::vector::norm( leg ), leg2Length = limen::vector::norm( leg2 );
			if ( legLength == 0.0f || leg2Length == 0.0f ) return {};
			leg = leg / legLength;
			leg2 = leg2 / leg2Length;
			const auto edge = limen::vector::normalize( corner2 - corner1 );
			const float edgeLeg = limen::vector::dot( edge, leg ), edgeLeg2 = limen::vector::dot( edge, leg2 );
			// (a corner along one of the lines: each corner moved off its own line)
			if ( edgeLeg < -0.9999f || edgeLeg > 0.9999f || edgeLeg2 < -0.9999f || edgeLeg2 > 0.9999f )
				return one.bump * ( ::toLine( corner1, one.point, one.along ) + FORGIVEN ) + two.bump * ( ::toLine( corner2, two.point, two.along ) + FORGIVEN );
			const float longBase = limen::vector::norm( corner1 - corner2 );
			const float leg2Angle = std::acos( std::clamp( limen::vector::dot( edge, -leg ), -1.0f, 1.0f ) );
			const float baseAngle = std::acos( std::clamp( limen::vector::dot( leg, leg2 ), -1.0f, 1.0f ) );
			const float legAngle = 3.14159265f - baseAngle - leg2Angle;
			if ( std::sin( legAngle ) == 0.0f ) return pod::Vector3f{ 1000.0f, 1000.0f, 1000.0f } * UNIT;
			const float shortBase = std::sin( baseAngle ) * ( legLength / std::sin( legAngle ) );
			if ( shortBase == 0.0f ) return {};
			return meet + leg * ( longBase * ( legLength / shortBase ) ) - corner1;
		}
		// walls on either side of it along `along`, as two parallel lines meet it: moved half its width away from the one there is (a soft one's
		// side when both are, the way along `along` otherwise). False: hard walls both ways
		bool scoot( pod::Vector3f& origin, const pod::Vector3f& along ) const {
			Corner one, two;
			bool first = corner( origin, origin + along * half.x * 2.0f, one );
			const bool second = corner( origin, origin - along * half.x * 2.0f, two );
			if ( first && second ) {
				if ( one.soft ) first = false;
				else if ( two.soft ) first = true;
				else return false;
			}
			if ( !first && !second ) first = true;
			origin = origin + along * ( first ? -half.x : half.x );
			return true;
		}
		// its corners traced from its middle, moved off what they meet, again with what they met kept, at most six times (FitPortalOnSurface)
		bool surface( pod::Vector3f& origin, int recursions, std::array<Corner, 4> data, std::array<int, 4> index, int count ) {
			if ( recursions >= 6 ) return false;
			const pod::Vector3f corners[4] = { origin + top + leftEdge, origin + top + rightEdge, origin + bottom + leftEdge, origin + bottom + rightEdge };
			const int had = count;
			for ( int i = 0; i < 4 && count < 4; ++i ) {
				if ( data[i].hit ) { data[i].fraction = 1.0f; continue; }
				data[i].hit = corner( origin, corners[i], data[i] ) && limen::vector::norm( data[i].normal ) > 1.0e-6f;
				if ( !data[i].hit ) continue;
				data[i].point = origin + ( corners[i] - origin ) * data[i].fraction;
				data[i].normal = limen::vector::normalize( data[i].normal );
				data[i].along = limen::vector::normalize( limen::vector::cross( data[i].normal, forward ) );
				data[i].bump = limen::vector::normalize( limen::vector::cross( forward, data[i].along ) );
				index[count++] = i;
			}
			for ( const auto& d : data ) if ( d.soft && d.bumper ) bumped.emplace_back( d.bumper );
			if ( had == count || count == 0 ) return true;
			const auto again = [&]() { return surface( origin, recursions + 1, data, index, count ); };
			const auto same = []( float a, float b ) { return std::fabs( a - b ) < 1.0e-5f; };
			if ( count == 1 ) {
				const auto& d = data[index[0]];
				origin = origin + d.bump * ( ::toLine( corners[index[0]], d.point, d.along ) + FORGIVEN );
				return again();
			}
			if ( count == 2 ) {
				auto& a = data[index[0]];
				auto& b = data[index[1]];
				if ( limen::vector::norm( a.point - b.point ) < 1.0e-6f ) return false;
				const float dot = limen::vector::dot( a.bump, b.bump );
				// (parallel, facing: off a wall near either side)
				if ( dot < -0.9f ) {
					if ( !scoot( origin, a.along ) ) return false;
					count = 0; a.hit = b.hit = false;
					return again();
				}
				// (the same way: moved off the nearer line as far as the corner furthest past it)
				if ( dot > 0.9f ) {
					const int closest = limen::vector::norm( origin - a.point ) < limen::vector::norm( origin - b.point ) ? 0 : 1;
					const Corner c = data[index[closest]];
					const float by[2] = { ::toLine( corners[index[0]], c.point, c.along ) + FORGIVEN, ::toLine( corners[index[1]], c.point, c.along ) + FORGIVEN };
					const int largest = by[0] > by[1] ? 0 : 1;
					origin = origin + c.bump * by[largest];
					if ( same( by[0], by[1] ) ) { a.hit = b.hit = false; count = 0; return again(); }
					data[index[largest]] = c;
					data[index[largest == 0 ? 1 : 0]].hit = false;
					index[0] = index[largest];
					count = 1;
					return again();
				}
				origin = origin + inCorner( corners[index[0]], corners[index[1]], a, b );
				return again();
			}
			if ( count == 3 ) {
				const float dots[3] = { limen::vector::dot( data[index[0]].bump, data[index[1]].bump ), limen::vector::dot( data[index[1]].bump, data[index[2]].bump ), limen::vector::dot( data[index[2]].bump, data[index[0]].bump ) };
				int similar = 0;
				for ( int k = 0; k < 3; ++k ) {
					if ( dots[k] < -0.99f ) {
						if ( !scoot( origin, data[index[k]].along ) ) return false;
						count = 0; data[index[0]].hit = data[index[1]].hit = data[index[2]].hit = false;
						return again();
					}
					if ( dots[k] > 0.99f ) ++similar;
				}
				// (in a triangle: it cannot fit, unless one is a soft bumper's)
				if ( similar == 0 ) {
					float total = 0.0f;
					for ( const float d : dots ) total += std::acos( std::clamp( d, -1.0f, 1.0f ) );
					if ( std::fabs( total - 3.14159265f ) < 0.01f ) {
						if ( !data[index[0]].soft && !data[index[1]].soft && !data[index[2]].soft ) return false;
						count = 0; data[index[0]].hit = data[index[1]].hit = data[index[2]].hit = false;
						return again();
					}
				}
				if ( similar == 3 ) {
					int closest = 0;
					float nearest = limen::vector::norm( origin - data[index[0]].point );
					for ( int k = 1; k < 3; ++k ) { const float d = limen::vector::norm( origin - data[index[k]].point ); if ( nearest > d ) { closest = k; nearest = d; } }
					const Corner c = data[index[closest]];
					float by[3];
					for ( int k = 0; k < 3; ++k ) by[k] = ::toLine( corners[index[k]], c.point, c.along ) + FORGIVEN;
					int largest = by[0] > by[1] ? 0 : 1;
					largest = by[largest] > by[2] ? largest : 2;
					origin = origin + c.bump * by[largest];
					int still = 0;
					for ( int k = 0; k < 3; ++k ) {
						if ( !same( by[k], by[largest] ) ) { data[index[k]].hit = false; --count; }
						else { data[index[k]] = c; index[still++] = index[k]; }
					}
					return again();
				}
				// (the two furthest apart are across from each other; at a right angle, square to it: each moved off its own line)
				float longest = 0.0f;
				int at = 0;
				for ( int k = 0; k < 3; ++k ) { const float d = limen::vector::norm( corners[index[k]] - corners[index[( k + 1 ) % 3]] ); if ( longest < d ) { longest = d; at = k; } }
				const int i1 = index[at], i2 = index[( at + 1 ) % 3], i3 = index[( at + 2 ) % 3];
				const float square = limen::vector::dot( data[i1].along, data[i2].along );
				if ( std::fabs( square ) < 1.0e-4f ) {
					const float facing = limen::vector::dot( data[i1].along, right );
					if ( std::fabs( facing ) < 1.0e-4f || std::fabs( facing ) > 0.9999f ) {
						origin = origin + data[i1].bump * ( ::toLine( corners[i1], data[i1].point, data[i1].along ) + FORGIVEN ) + data[i2].bump * ( ::toLine( corners[i2], data[i2].point, data[i2].along ) + FORGIVEN );
						count = 0; data[i1].hit = data[i2].hit = data[i3].hit = false;
						return again();
					}
				}
				origin = origin + inCorner( corners[i1], corners[i2], data[i1], data[i2] );
				count = 0; data[i3].hit = false;
				return again();
			}
			// (all four: it cannot fit, unless one is a soft bumper's)
			bool soft = false;
			for ( int k = 0; k < 4; ++k ) soft = soft || data[index[k]].soft;
			if ( !soft ) return false;
			count = 0;
			for ( auto& d : data ) d.hit = false;
			return again();
		}
	};
}
bool limen::portal::fit( pod::Vector3f& at, const pod::Vector3f& normal, const pod::Vector3f& up, const limen::Object* placing, bool player ) {
	::Fitter fitter{ limen::physics::getWorld() };
	fitter.forward = normal;
	fitter.up = up;
	fitter.right = limen::vector::cross( up, normal );
	const auto& right = fitter.right;
	const auto half = fitter.half = limen::PortalBehavior::State{}.size * 0.5f;
	const auto& world = fitter.world;
	if ( player ) for ( auto* portal : ::portals ) {
		if ( portal == placing || !portal->getComponent<State>().open ) continue;
		const auto there = limen::transform::flatten( portal->getComponent<pod::Transform<>>() );
		if ( limen::vector::dot( limen::quaternion::rotate( there.orientation, pod::Vector3f{ 0, 0, 1 } ), normal ) < 0.95f ) continue;
		fitter.others.emplace_back( there );
	}
	const auto aimed = at;
	// off the open portals on that surface (FitPortalAroundOtherPortals: sideways, while within half of one's size of it)
	for ( const auto& other : fitter.others ) {
		const auto apart = at - other.position;
		const float x = limen::vector::dot( apart, right ), y = limen::vector::dot( apart, up );
		const auto side = std::fabs( x ) < UNIT || x > 0.0f ? right : -right;
		if ( std::fabs( y ) < half.y && std::fabs( x ) < half.x ) at = at + side * ( half.x - std::fabs( x ) + UNIT );
	}
	fitter.top = up * ( half.y - FORGIVEN );
	fitter.bottom = -fitter.top;
	fitter.rightEdge = right * ( half.x - FORGIVEN );
	fitter.leftEdge = -fitter.rightEdge;
	if ( !fitter.surface( at, 0, {}, {}, 0 ) ) return false;
	// not moved further than half its size's square (MAXIMUM_BUMP_DISTANCE)
	const auto moved = at - aimed;
	if ( limen::vector::dot( moved, moved ) > ( 4.0f * half.x * half.x + 4.0f * half.y * half.y ) * 0.5f ) return false;
	// upright on a wall with its foot within a unit and a half of the floor: stood on it (VerifyPortalPlacement's "help game movement code")
	if ( up.y > 0.7f ) {
		pod::Ray down; down.origin = at + normal * ( 0.05f * UNIT ); down.direction = -up;
		const auto floor = limen::physics::rayCast( down, world, NULL, half.y + 1.5f * UNIT, pod::Collider::CATEGORY_STATIC, &::brushes );
		if ( floor.hit && floor.contact.penetration > half.y - 0.1f * UNIT ) at = down.origin - up * floor.contact.penetration + up * half.y - normal * ( 0.05f * UNIT );
	}
	// in no active no-portal volume (IsPortalIntersectingNoPortalVolume: its box less the forgiveness across the surface, against its opening; one
	// behind the surface only touches it, as Source's portal stands a hair off it)
	const pod::Vector3f frame[3] = { right, up, normal };
	for ( auto* volume : ::noPortals ) {
		const auto& v = volume->getComponent<limen::NoPortalBehavior::State>();
		if ( !v.active || v.bumps || !volume->hasComponent<pod::PhysicsBody>() ) continue;
		const auto& b = volume->getComponent<pod::PhysicsBody>().bounds;
		pod::Vector3f extent = ( b.max - b.min ) * 0.5f;
		for ( int a = 0; a < 3; ++a ) if ( std::fabs( normal[a] ) <= 0.5f ) extent[a] = std::max( 0.0f, extent[a] - FORGIVEN );
		static const pod::Vector3f world3[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
		if ( ::overlap( ( b.min + b.max ) * 0.5f, world3, extent, at, frame, { half.x, half.y, 0.0f }, 0.001f ) ) return false;
	}
	// a player's overlapping no open portal on that surface (IsPortalOverlappingOtherPortals: each a box a unit in from its opening, 63 units out)
	const pod::Vector3f inset = { half.x - UNIT, half.y - UNIT, 31.0f * UNIT };
	for ( const auto& other : fitter.others ) {
		const pod::Vector3f theirs[3] = { limen::quaternion::rotate( other.orientation, pod::Vector3f{ 1, 0, 0 } ), limen::quaternion::rotate( other.orientation, pod::Vector3f{ 0, 1, 0 } ), limen::quaternion::rotate( other.orientation, pod::Vector3f{ 0, 0, 1 } ) };
		if ( ::overlap( at + normal * ( 32.0f * UNIT ), frame, inset, other.position + theirs[2] * ( 32.0f * UNIT ), theirs, inset ) ) return false;
	}
	// its middle and corners (in by the forgiveness and a tenth) on what takes one, within a unit of it (IsPortalOnValidSurface)
	const pod::Vector2f in = { half.x - FORGIVEN * 1.1f, half.y - FORGIVEN * 1.1f };
	for ( const auto& [ x, y ] : { std::pair{ 0.0f, 0.0f }, std::pair{ -1.0f, 1.0f }, std::pair{ 1.0f, 1.0f }, std::pair{ -1.0f, -1.0f }, std::pair{ 1.0f, -1.0f } } ) {
		const auto point = at + right * ( x * in.x ) + up * ( y * in.y );
		pod::Ray probe; probe.origin = point + normal * UNIT; probe.direction = -normal;
		const auto hit = limen::physics::rayCast( probe, world, NULL, 2.1f * UNIT, (uint32_t) pod::Collider::MASK_PORTAL | (uint32_t) pod::Collider::CATEGORY_GRATE, &::brushes );
		if ( !hit.hit || !hit.body ) {
			// (a bumper's box is a surface for it)
			bool bumper = false;
			for ( auto* volume : ::noPortals ) {
				const auto& v = volume->getComponent<limen::NoPortalBehavior::State>();
				if ( !v.active || !v.bumps || !volume->hasComponent<pod::PhysicsBody>() ) continue;
				const auto& b = volume->getComponent<pod::PhysicsBody>().bounds;
				float f; pod::Vector3f n;
				if ( ::enters( probe.origin, probe.origin - normal * ( 2.0f * UNIT ), b.min, b.max, f, n ) ) { bumper = true; break; }
			}
			if ( bumper ) continue;
			return false;
		}
		if ( hit.body->collider.category & pod::Collider::CATEGORY_GRATE ) return false; // (what a shot passes)
		if ( !limen::portal::takes( *hit.body, hit.contact.featureA ) ) return false;
	}
	return true;
}
uint32_t limen::PortalBehavior::idOf( limen::Entity& entity ) {
	return entity.hasComponent<State>() ? entity.getComponent<State>().run.id : 0;
}

void limen::PortalBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	auto set = []( limen::Entity& e, bool open ) {
		auto& o = e.as<limen::Object>();
		const bool was = o.getComponent<State>().open;
		o.getComponent<State>().open = open;
		limen::PortalBehavior::update( o );
		if ( open && !was ) { ::rest( o ); ::detect( o ); }
	};
	limen::io::declare( self, limen::io::Input{ "Open", Kind::NONE, "it leads to its partner", [set]( limen::Entity& e, const limen::io::Message& ) { set( e, true ); } } );
	limen::io::declare( self, limen::io::Input{ "Close", Kind::NONE, "it is the surface it is on", [set]( limen::Entity& e, const limen::io::Message& ) { set( e, false ); } } );
	limen::io::declare( self, limen::io::Input{ "Toggle", Kind::NONE, "open if closed, else closed", [set]( limen::Entity& e, const limen::io::Message& ) { set( e, !e.getComponent<State>().open ); } } );
	// (Portal's names)
	limen::io::declare( self, limen::io::Input{ "SetActivatedState", Kind::BOOL, "open (1), on the surface it is set into (`settle`), or closed (0)", [set]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& o = e.as<limen::Object>();
		pod::Vector3f at; pod::Quaternion<> orientation;
		if ( msg.parameter.boolean && ::settled( o, at, orientation ) ) limen::PortalBehavior::place( o, at, orientation );
		else set( e, msg.parameter.boolean );
	} } );
	limen::io::declare( self, limen::io::Input{ "Fizzle", Kind::NONE, "closed", [set]( limen::Entity& e, const limen::io::Message& ) { set( e, false ); } } );
	limen::io::declare( self, limen::io::Input{ "Arrive", Kind::NONE, "put where the gun's last shot of it went, as it gets there", []( limen::Entity& e, const limen::io::Message& ) {
		auto& o = e.as<limen::Object>();
		const auto pending = o.getComponent<State>().run.pending;
		if ( pending.due ) limen::PortalBehavior::place( o, pending.at, pending.orientation, 0.0f, pending.by );
	} } );
	limen::io::declare( self, limen::io::Input{ "SetPartner", Kind::STRING, "the portal it leads to", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto& o = e.as<limen::Object>();
		const auto was = ::partnerOf( o );
		o.getComponent<State>().partner = msg.parameter.text;
		limen::PortalBehavior::update( o );
		if ( was ) ::push( *was ); // (it no longer leads here)
	} } );
	limen::io::declare( self, limen::io::Output{ "OnEntityTeleportFromMe", Kind::NONE, "something went in (by what it was)" } );
	limen::io::declare( self, limen::io::Output{ "OnPlayerTeleportFromMe", Kind::NONE, "the player went in" } );
	limen::io::declare( self, limen::io::Output{ "OnEntityTeleportToMe", Kind::NONE, "something came out (by what it was)" } );
	limen::io::declare( self, limen::io::Output{ "OnPlayerTeleportToMe", Kind::NONE, "the player came out" } );
	limen::io::declare( self, limen::io::Output{ "OnPlacedSuccessfully", Kind::NONE, "a gun's shot put it where it went (by the gun)" } );
	::portals.emplace_back( &self );
	m.run.shown = m.open; // (one open as it starts was open all along: neither heard nor seen opening)
	limen::PortalBehavior::update( self );
}
void limen::PortalBehavior::tick( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	::told();
	// opened or closed since: it opens out, or closes up where it is, heard and seen
	if ( m.open != m.run.shown ) {
		const auto at = limen::transform::flatten( this->getComponent<pod::Transform<>>() );
		if ( m.open ) m.run.opened = limen::time::simulation::current;
		else { m.run.closed = limen::time::simulation::current; m.run.left = at; }
		::announce( self, m.open, at );
		m.run.shown = m.open;
		m.run.fizzled = false;
	}
	// moved (an editor, a script), or its partner came after it: told again
	const auto placed = limen::transform::flatten( this->getComponent<pod::Transform<>>() );
	const bool moved = placed.position != m.run.position || placed.orientation != m.run.orientation;
	const bool unpaired = ( !m.partner.empty() || m.group >= 0 ) && m.open && !m.run.partner;
	const bool elsewhere = m.run.world != &limen::physics::getWorld(); // (the scene's world made again)
	if ( moved || unpaired || elsewhere ) limen::PortalBehavior::update( self );
	::watch( self );
	// its edge: an emitter of its effect's look on a ring round its opening (the ring's plane, its y's, turned onto its own), on while it is open
	if ( !m.edge.empty() ) {
		auto* edge = m.run.edge ? limen::Entity::find( m.run.edge ) : nullptr;
		if ( !edge ) {
			limen::stl::vector<limen::particles::Part> parts;
			if ( !limen::particles::effect( m.edge, parts ) || parts.empty() ) { LIMEN_MSG_WARNING( "portal: no edge effect {}", m.edge ); m.edge.clear(); return; }
			ext::json::Value json;
			json["name"] = m.edge;
			json["behaviors"][0] = "ParticleEmitterBehavior";
			auto& made = self.loadChild( json, true );
			auto& transform = made.getComponent<pod::Transform<>>();
			transform.reference = &this->getComponent<pod::Transform<>>();
			transform.orientation = limen::quaternion::axisAngle( { 1, 0, 0 }, 1.5707963f );
			auto& e = made.getComponent<limen::ParticleEmitterBehavior::State>();
			const auto& part = parts.front();
			e.settings = part.settings; e.image = part.image; e.columns = part.columns; e.rows = part.rows; e.fps = part.fps; e.blend = part.blend;
			e.run.parted = true; // (its effect's first part's look alone)
			e.settings.shape = pod::ParticleSettings::RING;
			e.settings.extents = { m.size.x * 0.5f, 0.02f, m.size.y * 0.5f };
			e.settings.surface = true;
			e.settings.speed = { 0.0f, 0.2f }; e.settings.spread = 180.0f;
			e.settings.radial = { 0.0f, 0.1f };
			e.settings.gravity = {};
			m.run.edge = made.uid();
			edge = &made;
		}
		edge->getComponent<limen::ParticleEmitterBehavior::State>().emitting = m.open;
	}
}
void limen::PortalBehavior::render( limen::Object& self ) {}
void limen::PortalBehavior::destroy( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::physics::removePortals( limen::physics::getWorld(), &self );
	m.run.id = 0;
	m.run.placed = false;
	::portals.erase( std::remove( ::portals.begin(), ::portals.end(), &self ), ::portals.end() );
	if ( m.group >= 0 ) for ( auto* other : ::portals ) if ( other->getComponent<State>().group == m.group ) ::push( *other );
}
#undef this

const limen::property::Table& limen::PortalBehavior::State::properties() {
	using Self = limen::PortalBehavior::State;
	static const auto table = limen::property::table<Self>( "portal", {
		LIMEN_PROPERTY( partner, "portal.partner", "the portal it leads to (name, #id, class); none: nowhere" ),
		LIMEN_PROPERTY( group, "portal.group", "its group (0 and up): it leads to the open one of it that is the other of the two; -1: to its partner" ),
		LIMEN_PROPERTY( second, "portal.second", "the second of its group's two (Portal's orange)" ),
		LIMEN_PROPERTY( open, "portal.open", "it leads to its partner; closed it is the surface it is on" ),
		LIMEN_PROPERTY( size, "portal.size", "its opening, wide and high (m)" ),
		LIMEN_PROPERTY( rectangle, "portal.rectangle", "seen through all of its rectangle (a doorway: Portal 2's world portals), else the oval in it (Portal 1's)" ),
		LIMEN_PROPERTY( color, "portal.color", "its frame's colour where it has no ramp (alpha: how strong); none, and no ramp: no frame" ),
		LIMEN_PROPERTY( noise, "portal.noise", "its frame's noise picture, scrolled two ways (none: the engine's)" ).file(),
		LIMEN_PROPERTY( ramp, "portal.ramp", "the colours its frame's flames take, a row dark to bright (none: its colour's)" ).file(),
		LIMEN_PROPERTY( brightness, "portal.brightness", "how bright its frame is" ).min( 0 ),
		LIMEN_PROPERTY( edge, "portal.edge", "an effect sent out round its opening while it is open (Portal's portal_1_edge); none: none" ),
		LIMEN_PROPERTY( depth, "portal.depth", "how far behind it what is in it may reach (m)" ).min( 0 ),
		LIMEN_PROPERTY( rise, "portal.rise", "out of it facing up, at least this fast upwards (m/s)" ).min( 0 ),
		LIMEN_PROPERTY( riseBetweenFloors, "portal.riseBetweenFloors", "as rise, in by one that faces up too (m/s)" ).min( 0 ),
		LIMEN_PROPERTY( riseCharacter, "portal.riseCharacter", "as rise, for a character (m/s)" ).min( 0 ),
		LIMEN_PROPERTY( fastest, "portal.fastest", "out of it no faster (m/s); 0: any" ).min( 0 ),
		LIMEN_PROPERTY( opening, "portal.opening", "seconds its frame takes to open out and to close up" ).min( 0 ),
		LIMEN_PROPERTY( settle, "portal.settle", "opened by SetActivatedState, put on the surface behind it within this (m); 0: where it is" ).min( 0 ),
		LIMEN_PROPERTY( rides, "portal.rides", "on what moves it goes with it while it fits on it; else it stays, closing once a corner has nothing behind (Portal's)" ),
		LIMEN_PROPERTY( sounds.open, "portal.sounds.open", "heard as it opens" ),
		LIMEN_PROPERTY( sounds.close, "portal.sounds.close", "heard as it closes or leaves for another place" ),
		LIMEN_PROPERTY( sounds.enter, "portal.sounds.enter", "heard as the player goes in by it" ),
		LIMEN_PROPERTY( sounds.exit, "portal.sounds.exit", "heard as the player comes out of it" ),
		LIMEN_PROPERTY( sounds.fizzle, "portal.sounds.fizzle", "heard as a cleanser closes it; none: as it closes" ),
		LIMEN_PROPERTY( effects.open, "portal.effects.open", "an effect where it opens" ),
		LIMEN_PROPERTY( effects.close, "portal.effects.close", "an effect where it closes or leaves" ),
	} );
	return table;
}
// nothing recorded but its properties (where it leads, open)
void limen::PortalBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::PortalBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

void limen::portal::frames( limen::stl::vector<limen::renderer::WorldSprite>& out ) {
	const float time = (float) std::fmod( limen::time::simulation::current, 1000.0 );
	const double now = limen::time::simulation::current;
	for ( auto* portal : ::portals ) {
		const auto& m = portal->getComponent<limen::PortalBehavior::State>();
		if ( m.ramp.empty() && m.color.w <= 0.0f ) continue;
		// open, opening out; and where it was, closing up (it closed, or left for another place)
		const float open = m.open ? ( m.opening > 0.0f && m.run.opened >= 0.0 ? std::clamp( (float) ( ( now - m.run.opened ) / m.opening ), 0.0f, 1.0f ) : 1.0f ) : 0.0f;
		const float closing = m.opening > 0.0f && m.run.closed >= 0.0 ? 1.0f - (float) ( ( now - m.run.closed ) / m.opening ) : 0.0f;
		if ( !m.open && closing <= 0.0f ) continue;
		const auto* noise = limen::effect::picture( m.noise.empty() ? "effect://noise" : m.noise );
		const auto* ramp = limen::effect::picture( !m.ramp.empty() ? m.ramp : FMT_FORMAT( "effect://ramp/{},{},{}", m.color.x, m.color.y, m.color.z ) );
		if ( !noise || !ramp ) continue;
		const auto* ring = limen::effect::picture( "effect://ring" ); // (a backend without the fire's shader: a ring in its colour)
		auto* partner = ::partnerOf( *portal );
		const bool paired = partner && partner->getComponent<limen::PortalBehavior::State>().open;
		// its quad: the opening, as Portal draws it (the rim's outer border shows toward its corners only, not below it), a centimetre out of the surface;
		// corners from its bottom left round
		const auto frame = [&]( const pod::Transform<>& at, float openness, bool joined ) {
			const auto right = limen::quaternion::rotate( at.orientation, pod::Vector3f{ m.size.x * 0.5f, 0, 0 } );
			const auto up = limen::quaternion::rotate( at.orientation, pod::Vector3f{ 0, m.size.y * 0.5f, 0 } );
			const auto middle = at.position + limen::quaternion::rotate( at.orientation, pod::Vector3f{ 0, 0, 0.01f } );
			auto& sprite = out.emplace_back();
			sprite.corners[0] = middle - right - up; sprite.corners[1] = middle - right + up; sprite.corners[2] = middle + right + up; sprite.corners[3] = middle + right - up;
			sprite.texture = noise->frames.front();
			sprite.ramp = ramp->frames.front();
			sprite.color = { m.brightness * ( m.ramp.empty() ? m.color.w : 1.0f ), openness, joined ? 0.0f : 1.0f, time };
			if ( ring ) { sprite.ring = ring->frames.front(); sprite.tint = { m.color.x * 1.5f, m.color.y * 1.5f, m.color.z * 1.5f, ( m.color.w > 0.0f ? m.color.w : 1.0f ) * openness }; }
		};
		if ( m.open ) frame( limen::transform::flatten( portal->getComponent<pod::Transform<>>() ), open, paired );
		if ( closing > 0.0f ) frame( m.run.left, closing, false );
	}
}

bool limen::portal::close( int32_t group ) {
	bool closed = false;
	for ( auto* portal : ::portals ) {
		auto& m = portal->getComponent<limen::PortalBehavior::State>();
		if ( m.group != group || !m.open ) continue;
		m.open = false;
		m.run.fizzled = true;
		closed = true;
		limen::PortalBehavior::update( *portal );
	}
	return closed;
}

#define this (&self)
void limen::CleanserBehavior::entered( limen::Object& self, size_t uid ) {
	const auto& m = this->getComponent<State>();
	auto* other = limen::Entity::find( uid );
	if ( !m.enabled || !other || other == &self ) return;
	auto& who = other->as<limen::Object>();
	const auto* body = who.hasComponent<pod::PhysicsBody>() ? &who.getComponent<pod::PhysicsBody>() : nullptr;
	// a carrier: the portals of the guns it carries close
	if ( body && ( body->collider.category & pod::Collider::CATEGORY_CHARACTER ) ) {
		bool fizzled = false;
		for ( auto* item : limen::inventory::items( who ) ) {
			if ( !item || !item->hasComponent<limen::WeaponBehavior::State>() ) continue;
			const auto& weapon = item->getComponent<limen::WeaponBehavior::State>();
			bool closed = false;
			for ( const auto* fire : { &weapon.primary, &weapon.secondary } ) if ( fire->kind == limen::WeaponBehavior::PORTAL ) closed |= limen::portal::close( fire->group );
			// (the gun shakes as its portals go, its insides flaring: Portal's ACT_VM_FIZZLE, in its holder's hand, and m_fEffectsMaxSize1)
			if ( closed ) { limen::inventory::animate( *item, "fizzle" ); limen::inventory::flare( *item ); }
			fizzled |= closed;
		}
		if ( fizzled ) limen::io::fire( self, "OnFizzle", {}, uid );
		return;
	}
	// what is loose: taken out, but of a class it spares
	if ( !body || body->inverseMass == 0.0f ) return;
	const auto* links = who.hasComponent<limen::io::Links>() ? &who.getComponent<limen::io::Links>() : nullptr;
	if ( links && std::find( m.spares.begin(), m.spares.end(), links->kind ) != m.spares.end() ) return;
	const bool boxed = !m.box.empty() && links && limen::string::lowercase( links->name ) == limen::string::lowercase( m.box );
	who.queueDeletion();
	limen::io::fire( self, "OnDissolve", {}, uid );
	if ( boxed ) limen::io::fire( self, "OnDissolveBox", {}, uid );
}
void limen::CleanserBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	auto set = []( limen::Entity& e, bool on ) { e.getComponent<State>().enabled = on; };
	limen::io::declare( self, limen::io::Input{ "Enable", Kind::NONE, "it cleans", [set]( limen::Entity& e, const limen::io::Message& ) { set( e, true ); } } );
	limen::io::declare( self, limen::io::Input{ "Disable", Kind::NONE, "it lets all through", [set]( limen::Entity& e, const limen::io::Message& ) { set( e, false ); } } );
	limen::io::declare( self, limen::io::Output{ "OnFizzle", Kind::NONE, "portals were closed (by who carried their gun)" } );
	limen::io::declare( self, limen::io::Output{ "OnDissolve", Kind::NONE, "something was taken out (by what it was)" } );
	limen::io::declare( self, limen::io::Output{ "OnDissolveBox", Kind::NONE, "and it was of its box's class" } );
	::cleansers.emplace_back( &self );
}
void limen::CleanserBehavior::tick( limen::Object& self ) {}
void limen::CleanserBehavior::render( limen::Object& self ) {}
void limen::CleanserBehavior::destroy( limen::Object& self ) { ::cleansers.erase( std::remove( ::cleansers.begin(), ::cleansers.end(), &self ), ::cleansers.end() ); }
#undef this

const limen::property::Table& limen::CleanserBehavior::State::properties() {
	using Self = limen::CleanserBehavior::State;
	static const auto table = limen::property::table<Self>( "cleanser", {
		LIMEN_PROPERTY( enabled, "cleanser.enabled", "it cleans" ),
		LIMEN_PROPERTY( box, "cleanser.box", "a name whose taking out is also told as OnDissolveBox" ),
		LIMEN_PROPERTY( spares, "cleanser.spares", "classes it lets through" ),
	} );
	return table;
}
void limen::CleanserBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::CleanserBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

bool limen::portal::cleansed( const pod::Vector3f& from, const pod::Vector3f& to, pod::Vector3f* at ) {
	const pod::Vector3f way = to - from;
	float nearest = 2.0f;
	for ( auto* cleanser : ::cleansers ) {
		if ( !cleanser->getComponent<limen::CleanserBehavior::State>().enabled || !cleanser->hasComponent<pod::PhysicsBody>() ) continue;
		// (its bounds, as Portal's IntersectRayWithBox: where the way goes in, its start if it starts in them)
		const auto& b = cleanser->getComponent<pod::PhysicsBody>().bounds;
		float enter = 0.0f, leave = 1.0f;
		bool crosses = true;
		for ( int axis = 0; axis < 3 && crosses; ++axis ) {
			if ( std::fabs( way[axis] ) < 1.0e-8f ) { crosses = from[axis] >= b.min[axis] && from[axis] <= b.max[axis]; continue; }
			float t0 = ( b.min[axis] - from[axis] ) / way[axis], t1 = ( b.max[axis] - from[axis] ) / way[axis];
			if ( t0 > t1 ) std::swap( t0, t1 );
			enter = std::max( enter, t0 );
			leave = std::min( leave, t1 );
			crosses = enter <= leave;
		}
		if ( crosses && enter < nearest ) nearest = enter;
	}
	if ( nearest > 1.0f ) return false;
	if ( at ) *at = from + way * nearest;
	return true;
}
#define this (&self)
void limen::PortalDetectorBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	// (enabled: told of the portals in it now, as Portal's OnActivate)
	const auto enable = []( limen::Entity& e, bool on ) {
		auto& m = e.getComponent<State>();
		const bool was = m.active;
		m.active = on;
		if ( on && !was ) for ( auto* portal : ::portals ) ::detect( *portal, &e.as<limen::Object>() );
	};
	limen::io::declare( self, limen::io::Input{ "Enable", Kind::NONE, "it tells of portals put in it (and of those in it now)", [=]( limen::Entity& e, const limen::io::Message& ) { enable( e, true ); } } );
	limen::io::declare( self, limen::io::Input{ "Disable", Kind::NONE, "it tells of none", [=]( limen::Entity& e, const limen::io::Message& ) { enable( e, false ); } } );
	limen::io::declare( self, limen::io::Input{ "Toggle", Kind::NONE, "as it is not", [=]( limen::Entity& e, const limen::io::Message& ) { enable( e, !e.getComponent<State>().active ); } } );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnStartTouchPortal1", "its group's first portal was put in it" }, { "OnStartTouchPortal2", "its group's second portal was put in it" },
		{ "OnStartTouchLinkedPortal", "one leading on was put in it" }, { "OnStartTouchBothLinkedPortals", "and its partner is in it too" },
	} ) limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } );
	::detectors.emplace_back( &self );
}
void limen::PortalDetectorBehavior::tick( limen::Object& self ) {}
void limen::PortalDetectorBehavior::render( limen::Object& self ) {}
void limen::PortalDetectorBehavior::destroy( limen::Object& self ) { ::detectors.erase( std::remove( ::detectors.begin(), ::detectors.end(), &self ), ::detectors.end() ); }
#undef this
const limen::property::Table& limen::PortalDetectorBehavior::State::properties() {
	using Self = limen::PortalDetectorBehavior::State;
	static const auto table = limen::property::table<Self>( "portalDetector", {
		LIMEN_PROPERTY( active, "portalDetector.active", "it tells of portals put in it" ),
		LIMEN_PROPERTY( group, "portalDetector.group", "the portals' group it tells of; -1 any" ),
	} );
	return table;
}
void limen::PortalDetectorBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::PortalDetectorBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

#define this (&self)
void limen::NoPortalBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Activate", Kind::NONE, "no portal may be put in it", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().active = true; } } );
	limen::io::declare( self, limen::io::Input{ "Deactivate", Kind::NONE, "portals may be put in it", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().active = false; } } );
	limen::io::declare( self, limen::io::Input{ "Toggle", Kind::NONE, "as it is not", []( limen::Entity& e, const limen::io::Message& ) { auto& m = e.getComponent<State>(); m.active = !m.active; } } );
	::noPortals.emplace_back( &self );
}
void limen::NoPortalBehavior::tick( limen::Object& self ) {}
void limen::NoPortalBehavior::render( limen::Object& self ) {}
void limen::NoPortalBehavior::destroy( limen::Object& self ) { ::noPortals.erase( std::remove( ::noPortals.begin(), ::noPortals.end(), &self ), ::noPortals.end() ); }
#undef this
const limen::property::Table& limen::NoPortalBehavior::State::properties() {
	using Self = limen::NoPortalBehavior::State;
	static const auto table = limen::property::table<Self>( "noPortal", {
		LIMEN_PROPERTY( active, "noPortal.active", "no portal may be put in it" ),
		LIMEN_PROPERTY( bumps, "noPortal.bumps", "a bumper's: a portal is moved off it once, never refused" ),
	} );
	return table;
}
void limen::NoPortalBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::NoPortalBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
