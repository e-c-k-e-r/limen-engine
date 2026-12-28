#include <limen/engine/portal/behavior.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/inventory/behavior.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/particles/behavior.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/sound/sound.h>
#include <limen/ext/json/json.h>

#include <algorithm>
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
		const auto& sound = open ? m.sounds.open : m.sounds.close;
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
	// what each active detector of its group whose box it meets is told of a portal put there (Portal's CProp_Portal::NewLocation)
	void detect( limen::Object& portal, limen::Object* only = nullptr ) {
		const auto& m = portal.getComponent<limen::PortalBehavior::State>();
		if ( !m.open ) return;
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
			if ( who ) {
				limen::portal::Passed passed;
				passed.from = from ? from->uid() : 0; passed.to = to ? to->uid() : 0;
				who->callHook( "portal:Passed.%UID%", passed );
			}
		}
	}

	// the surface it was set into (`settle`): behind it, a ray from a unit before it to `settle` behind; else the nearest to its middle of those
	// along its other axes, rays in to its middle from `settle` out. Its place on it and its turn out of it, its up kept as near as it can be.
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
		at = point;
		orientation = limen::portal::frame( normal, axes.up );
		return true;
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
	::detect( self );
	// (a gun's shot put it there: Portal's OnPlacedSuccessfully, by the gun)
	if ( by ) limen::io::fire( self, "OnPlacedSuccessfully", {}, by );
}
bool limen::portal::takes( const pod::PhysicsBody& body, uint32_t feature ) {
	if ( body.inverseMass != 0.0f || body.activity.kinematic ) return false;
	const int32_t material = limen::graph::materialAt( body, feature );
	if ( material < 0 ) return true;
	return !( limen::graph::getMaterial( (size_t) material ).flags & pod::Material::Flags::NO_PORTAL );
}
const limen::property::Table& limen::portal::Passed::properties() {
	using Self = limen::portal::Passed;
	static const auto table = limen::property::table<Self>( "passed", {
		LIMEN_PROPERTY( from, "from", "the uid of the portal it went in by" ),
		LIMEN_PROPERTY( to, "to", "the uid of the one it came out of" ),
	} );
	return table;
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
		if ( open && !was ) ::detect( o );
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
	}
	// moved (an editor, a script), or its partner came after it: told again
	const auto placed = limen::transform::flatten( this->getComponent<pod::Transform<>>() );
	const bool moved = placed.position != m.run.position || placed.orientation != m.run.orientation;
	const bool unpaired = ( !m.partner.empty() || m.group >= 0 ) && m.open && !m.run.partner;
	const bool elsewhere = m.run.world != &limen::physics::getWorld(); // (the scene's world made again)
	if ( moved || unpaired || elsewhere ) limen::PortalBehavior::update( self );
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
		LIMEN_PROPERTY( sounds.open, "portal.sounds.open", "heard as it opens" ),
		LIMEN_PROPERTY( sounds.close, "portal.sounds.close", "heard as it closes or leaves for another place" ),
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
			for ( const auto* fire : { &weapon.primary, &weapon.secondary } ) if ( fire->kind == limen::WeaponBehavior::PORTAL ) fizzled |= limen::portal::close( fire->group );
		}
		if ( fizzled ) limen::io::fire( self, "OnFizzle", {}, uid );
		return;
	}
	// what is loose: taken out
	if ( !body || body->inverseMass == 0.0f ) return;
	const bool boxed = !m.box.empty() && who.hasComponent<limen::io::Links>() && who.getComponent<limen::io::Links>().kind == m.box;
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
		LIMEN_PROPERTY( box, "cleanser.box", "a class whose taking out is also told as OnDissolveBox" ),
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
bool limen::portal::refused( const pod::Vector3f& point ) {
	for ( auto* volume : ::noPortals ) {
		if ( !volume->getComponent<limen::NoPortalBehavior::State>().active || !volume->hasComponent<pod::PhysicsBody>() ) continue;
		const auto& b = volume->getComponent<pod::PhysicsBody>().bounds;
		if ( point.x >= b.min.x && point.x <= b.max.x && point.y >= b.min.y && point.y <= b.max.y && point.z >= b.min.z && point.z <= b.max.z ) return true;
	}
	return false;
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
	} );
	return table;
}
void limen::NoPortalBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::NoPortalBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
