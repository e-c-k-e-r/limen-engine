#include "../damage/behavior.h"
#include <algorithm>
#include "template.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/init/init.h>
#include <limen/utils/time/time.h>
#include <limen/engine/sound/sound.h>

#include <functional>
#include <random>
#include "../volume/behavior.h"
#include <limen/engine/npc/behavior.h>
#include <limen/engine/scene/scene.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TemplateBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TemplateBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::MakerBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::MakerBehavior, ticks = true, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::SpawnPlaceBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::SpawnPlaceBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::LauncherBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LauncherBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	using Kind = limen::io::Kind;
	using Description = limen::description::Description;
	static limen::init::Registration templateProperties( []{ limen::property::bind<limen::TemplateBehavior::State>(); limen::property::bind<limen::MakerBehavior::State>(); limen::property::bind<limen::SpawnPlaceBehavior::State>(); limen::property::bind<limen::LauncherBehavior::State>(); } );
	uint32_t instances = 0; // makings that took names of their own: name&0001 on (Source's, one count for every template)

	pod::Transform<> worldOf( limen::Object& e ) { return limen::transform::flatten( e.getComponent<pod::Transform<>>() ); }
	ext::json::Value* memberOf( ext::json::Value& json, const char* a, const char* b ) {
		if ( !json.contains( "metadata" ) || !json["metadata"].contains( a ) || !json["metadata"][a].contains( b ) ) return nullptr;
		return &json["metadata"][a][b];
	}
	limen::stl::string nameIn( ext::json::Value& json ) { const auto* name = ::memberOf( json, "io", "name" ); return name && name->is_string() ? name->as<limen::stl::string>( "" ) : limen::stl::string(); }
	bool alike( const limen::stl::string& a, const limen::stl::string& b ) { return a.size() == b.size() && std::equal( a.begin(), a.end(), b.begin(), []( char x, char y ) { return std::tolower( (unsigned char) x ) == std::tolower( (unsigned char) y ); } ); }
}

limen::stl::vector<limen::Object*> limen::TemplateBehavior::make( limen::Object& self, const pod::Transform<>& at ) {
	limen::stl::vector<limen::Object*> made;
	auto& m = this->getComponent<State>();
	if ( m.entities.empty() ) return made;
	auto descriptions = m.entities; // (each making's own copy, its names and places its own)
	// its own names when they link to each other: each name&NNNN, and the links to them
	limen::stl::vector<limen::stl::string> names;
	for ( auto& json : descriptions ) names.emplace_back( ::nameIn( json ) );
	const auto named = [&]( const limen::stl::string& target ) { return std::any_of( names.begin(), names.end(), [&]( const auto& n ) { return !n.empty() && ::alike( n, target ); } ); };
	bool linked = false;
	if ( !m.names ) for ( auto& json : descriptions ) if ( auto* links = ::memberOf( json, "io", "links" ) ) for ( const auto& link : limen::io::linksOf( *links ) ) linked |= named( link.target );
	if ( linked ) {
		const auto suffix = FMT_FORMAT( "&{:04}", ++::instances );
		for ( auto& json : descriptions ) {
			if ( auto* name = ::memberOf( json, "io", "name" ); name && name->is_string() && !name->as<limen::stl::string>( "" ).empty() ) {
				const auto before = name->as<limen::stl::string>( "" );
				*name = before + suffix;
				if ( json.contains( "name" ) && json["name"].is_string() && json["name"].as<limen::stl::string>( "" ) == before ) json["name"] = before + suffix;
			}
			if ( auto* links = ::memberOf( json, "io", "links" ) ) {
				auto list = limen::io::linksOf( *links );
				for ( auto& link : list ) if ( named( link.target ) ) link.target += suffix;
				*links = limen::io::jsonOf( list );
			}
		}
	}
	auto& scene = self.getRootParent<limen::Object>();
	const auto root = scene.getComponent<limen::ObjectBehavior::State>().system.root;
	// each under the one its parent names: one of its own made first, it made under that as it is about it; another (the map's) taken by SetParent
	// where it was made (Source's SpawnHierarchicalList)
	const size_t count = descriptions.size();
	limen::stl::vector<int32_t> within( count, -1 );
	for ( size_t i = 0; i < count && i < m.parents.size(); ++i ) if ( !m.parents[i].empty() ) for ( size_t j = 0; j < count; ++j ) if ( j != i && !names[j].empty() && ::alike( names[j], m.parents[i] ) ) { within[i] = (int32_t) j; break; }
	limen::stl::vector<limen::Object*> each( count, nullptr );
	const std::function<limen::Object*( size_t, size_t )> makeOne = [&]( size_t i, size_t depth ) -> limen::Object* {
		if ( each[i] ) return each[i];
		limen::Object* under = within[i] >= 0 && depth < count ? makeOne( (size_t) within[i], depth + 1 ) : nullptr;
		if ( each[i] ) return each[i]; // (made as its parent's parent: a loop)
		auto description = std::make_shared<Description>( limen::description::fromJson( descriptions[i], "", root ) );
		const auto local = description->transform;
		if ( under ) {
			const auto& parent = descriptions[(size_t) within[i]];
			const auto about = limen::description::fromJson( parent, "", root ).transform;
			const auto relative = limen::transform::relative( about, local );
			description->transform.position = relative.position;
			description->transform.orientation = relative.orientation;
			description->transformSet |= Description::REFERENCE;
		} else {
			// placed about `at` as it is about the template
			description->transform.position = limen::transform::apply( at, local.position );
			description->transform.orientation = limen::quaternion::multiply( at.orientation, local.orientation );
			description->transformSet &= ~Description::REFERENCE;
		}
		description->transformSet |= Description::POSITION | Description::ORIENTATION;
		description->transformSet &= ~Description::OFFSET;
		auto& entity = ( under ? *under : scene ).makeChild( std::shared_ptr<const Description>( description ), false );
		limen::description::spawn( entity ); // (a save makes it again)
		entity.initialize();
		each[i] = &entity.as<limen::Object>();
		return each[i];
	};
	for ( size_t i = 0; i < count; ++i ) made.emplace_back( makeOne( i, 0 ) );
	for ( size_t i = 0; i < count && i < m.parents.size(); ++i ) if ( within[i] < 0 && !m.parents[i].empty() ) limen::io::input( *made[i], limen::io::Message{ "SetParent", limen::io::Parameter( m.parents[i] ) } );
	return made;
}

void limen::TemplateBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "ForceSpawn", Kind::NONE, "its entities made where they were", []( limen::Entity& e, const limen::io::Message& ) {
		auto& self = e.as<limen::Object>();
		const auto made = make( self, ::worldOf( self ) );
		if ( !made.empty() ) limen::io::fire( self, "OnEntitySpawned", {}, made.front()->uid() );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnEntitySpawned", Kind::NONE, "it made its entities (the first the activator)" } );
	// what it was made from is the template's alone, unless kept
	if ( !m.keep && !m.originals.empty() ) limen::io::atStart( self, []( limen::Entity& e ) {
		auto* io = limen::io::stateOf( e );
		if ( !io ) return;
		for ( const auto& name : e.getComponent<State>().originals ) for ( auto* original : limen::io::targets( *io, name, &e ) ) if ( !limen::description::spawned( *original ) ) original->queueDeletion();
	} );
}
void limen::TemplateBehavior::tick( limen::Object& self ) {}
void limen::TemplateBehavior::render( limen::Object& self ) {}
void limen::TemplateBehavior::destroy( limen::Object& self ) {}

namespace {
	using Maker = limen::MakerBehavior::State;
	// what it made that is not dead (its health's, its NPC's) and still there
	bool living( size_t uid ) {
		auto* e = limen::Entity::find( uid );
		if ( !e ) return false;
		if ( e->hasComponent<limen::HealthBehavior::State>() && e->getComponent<limen::HealthBehavior::State>().run.dead ) return false;
		return !( e->hasComponent<limen::NpcBehavior::State>() && e->getComponent<limen::NpcBehavior::State>().run.dead );
	}
	// a living player or NPC across its place, 34 units about it and through its height (Source's CanMakeNPC): what it makes would be in it
	bool occupied( const pod::Vector3f& at ) {
		constexpr float REACH = 34.0f * 0.0254f;
		for ( auto* actor : limen::npc::actors() ) {
			if ( !actor || !::living( actor->uid() ) ) continue;
			pod::AABB box;
			if ( actor->hasComponent<pod::PhysicsBody>() && actor->getComponent<pod::PhysicsBody>().world ) box = impl::computeAABB( actor->getComponent<pod::PhysicsBody>() );
			else { const auto place = ::worldOf( *actor ).position; box = { place, place }; box.max.y = std::max( place.y, limen::npc::eyeOf( *actor ).y ); }
			if ( box.min.x <= at.x + REACH && box.max.x >= at.x - REACH && box.min.z <= at.z + REACH && box.max.z >= at.z - REACH && box.min.y <= at.y && box.max.y >= at.y ) return true;
		}
		return false;
	}
	using Place = limen::SpawnPlaceBehavior::State;
	// the player sees a point: nothing that blocks sight between its eye and it (`cone`: and it is before the player, within 60 degrees of its
	// look, Source's FInViewCone)
	bool playerSees( const pod::Vector3f& at, bool cone ) {
		if ( limen::scene::scenes.empty() ) return false;
		auto& scene = limen::scene::current();
		auto& player = scene.getPlayer().as<limen::Object>();
		if ( (limen::Entity*) &player == (limen::Entity*) &scene ) return false;
		const auto eye = limen::npc::eyeOf( player ), to = at - eye;
		const float distance = limen::vector::norm( to );
		if ( distance < 1.0e-3f ) return true;
		if ( cone ) {
			const auto look = limen::transform::flatten( scene.getCamera( player ).transform );
			if ( limen::vector::dot( limen::quaternion::rotate( look.orientation, pod::Vector3f{ 0, 0, 1 } ), to / distance ) < 0.5f ) return false;
		}
		const auto* body = player.hasComponent<pod::PhysicsBody>() ? &player.getComponent<pod::PhysicsBody>() : nullptr;
		const auto hit = limen::physics::rayCast( pod::Ray{ eye, to / distance }, limen::physics::getWorld(), body && body->world ? body : nullptr, distance, pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_DYNAMIC );
		return !hit.hit || hit.contact.penetration >= distance - 0.05f;
	}
	// one of its places to make at: ready, seen or not as it asks (the place or a man's height over it), with room, the nearest, the farthest or
	// any (Source's FindSpawnDestination); none
	limen::Object* placeFor( limen::Object& self, const Maker& m ) {
		auto* io = limen::io::stateOf( self );
		if ( !io ) return nullptr;
		const double now = limen::time::current;
		limen::stl::vector<limen::Object*> fit;
		for ( auto* e : limen::io::targets( *io, m.places, &self ) ) {
			if ( !e || !e->hasComponent<Place>() || e->getComponent<Place>().run.next > now ) continue;
			const auto at = ::worldOf( e->as<limen::Object>() ).position;
			if ( m.sight != "any" ) {
				const bool seen = ::playerSees( at, false ) || ::playerSees( at + pod::Vector3f{ 0, 72.0f * 0.0254f, 0 }, false );
				if ( seen != ( m.sight == "seen" ) ) continue;
			}
			if ( !::occupied( at ) ) fit.emplace_back( &e->as<limen::Object>() );
		}
		if ( fit.empty() ) return nullptr;
		if ( ( m.choose != "nearest" && m.choose != "farthest" ) || limen::scene::scenes.empty() ) { static std::mt19937 random( 0x504C4143 ); return fit[random() % fit.size()]; }
		const auto player = ::worldOf( limen::scene::current().getPlayer().as<limen::Object>() ).position;
		const auto by = [&]( limen::Object* e ) { return limen::vector::norm( ::worldOf( *e ).position - player ); };
		return *std::min_element( fit.begin(), fit.end(), [&]( limen::Object* a, limen::Object* b ) { return m.choose == "nearest" ? by( a ) < by( b ) : by( a ) > by( b ); } );
	}
	// its template's entities made at a place (counted: one of its places, where it has them), sent off at its velocity; false: none (its count
	// reached, its living ones at most, its place taken or seen, none to make)
	bool make( limen::Object& self, pod::Transform<> at, bool counted ) {
		auto& m = self.getComponent<Maker>();
		if ( counted && ( ( m.count > 0 && m.run.spawned >= m.count ) || ( m.alive > 0 && m.run.made.size() >= m.alive ) || ( m.places.empty() && ::occupied( at.position ) ) ) ) return false;
		if ( counted && m.hidden && ::playerSees( at.position, true ) ) return false;
		limen::Object* place = nullptr;
		if ( counted && !m.places.empty() ) {
			if ( !( place = ::placeFor( self, m ) ) ) return false;
			at = ::worldOf( *place );
		}
		limen::Object* from = nullptr;
		if ( m.from.empty() ) { if ( self.hasComponent<limen::TemplateBehavior::State>() ) from = &self; }
		else if ( auto* io = limen::io::stateOf( self ) ) for ( auto* e : limen::io::targets( *io, m.from, &self ) ) if ( e->hasComponent<limen::TemplateBehavior::State>() ) { from = &e->as<limen::Object>(); break; }
		const auto made = from ? limen::TemplateBehavior::make( *from, at ) : limen::stl::vector<limen::Object*>{};
		if ( made.empty() ) { limen::io::fire( self, "OnEntityFailedSpawn" ); return false; }
		if ( limen::vector::magnitude( m.velocity ) > 0.0f ) {
			static std::mt19937 random( 0x4D414B45 );
			std::uniform_real_distribution<float> spread( -m.spread, m.spread );
			const float speed = limen::vector::norm( m.velocity );
			auto way = limen::vector::normalize( limen::quaternion::rotate( at.orientation, m.velocity ) );
			way = limen::vector::normalize( way + pod::Vector3f{ spread( random ), spread( random ), spread( random ) } );
			for ( auto* e : made ) if ( e->hasComponent<pod::PhysicsBody>() && e->getComponent<pod::PhysicsBody>().world ) limen::physics::setVelocity( e->getComponent<pod::PhysicsBody>(), way * speed );
				else e->getComponent<limen::ObjectBehavior::State>().physics.velocity = way * speed; // (its body is made as its model comes in)
		}
		if ( place ) {
			auto& p = place->getComponent<Place>();
			p.run.next = limen::time::current + p.reuse;
			if ( !p.rename.empty() ) limen::property::set( *made.front(), "io.name", p.rename );
			limen::io::fire( *place, "OnEntitySpawned", {}, made.front()->uid() );
		}
		m.run.made.emplace_back( made.front()->uid() );
		++m.run.spawned;
		m.run.told = false;
		limen::io::fire( self, "OnEntitySpawned", {}, made.front()->uid() );
		if ( m.count > 0 && m.run.spawned == m.count ) limen::io::fire( self, "OnAllSpawned" );
		self.wake();
		return true;
	}
}
void limen::MakerBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	in( "ForceSpawn", Kind::NONE, "its template's entities made here", []( limen::Entity& e, const limen::io::Message& ) { ::make( e.as<limen::Object>(), ::worldOf( e.as<limen::Object>() ), false ); } );
	in( "ForceSpawnAtEntityOrigin", Kind::STRING, "made where the one named is, turned as it is", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto* io = limen::io::stateOf( e );
		if ( !io ) return;
		const auto at = limen::io::targets( *io, msg.parameter.text, &e );
		if ( !at.empty() ) ::make( e.as<limen::Object>(), ::worldOf( at.front()->as<limen::Object>() ), false );
	} );
	in( "Spawn", Kind::NONE, "one made here, as its counts allow", []( limen::Entity& e, const limen::io::Message& ) { ::make( e.as<limen::Object>(), ::worldOf( e.as<limen::Object>() ), true ); } );
	in( "Enable", Kind::NONE, "it makes them as its time comes, the first at once", []( limen::Entity& e, const limen::io::Message& ) { auto& m = e.getComponent<State>(); m.on = true; m.run.next = limen::time::current; e.wake(); } );
	in( "Disable", Kind::NONE, "it makes none of itself", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().on = false; } );
	in( "Toggle", Kind::NONE, "Enable if off, else Disable", []( limen::Entity& e, const limen::io::Message& ) { auto& m = e.getComponent<State>(); m.on = !m.on; e.wake(); } );
	in( "SetMaxChildren", Kind::INT, "how many it makes in all", []( limen::Entity& e, const limen::io::Message& msg ) { e.getComponent<State>().count = (uint32_t) std::max<int64_t>( 0, msg.parameter.integer ); e.wake(); } );
	in( "AddMaxChildren", Kind::INT, "that many more", []( limen::Entity& e, const limen::io::Message& msg ) { auto& m = e.getComponent<State>(); m.count = (uint32_t) std::max<int64_t>( 0, (int64_t) m.count + msg.parameter.integer ); e.wake(); } );
	in( "SetMaxLiveChildren", Kind::INT, "how many alive at once", []( limen::Entity& e, const limen::io::Message& msg ) { e.getComponent<State>().alive = (uint32_t) std::max<int64_t>( 0, msg.parameter.integer ); e.wake(); } );
	in( "SetSpawnFrequency", Kind::FLOAT, "seconds between its makings", []( limen::Entity& e, const limen::io::Message& msg ) { e.getComponent<State>().every = msg.parameter.number; e.wake(); } );
	const auto out = [&]( const char* name, const char* description ) { limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } ); };
	out( "OnEntitySpawned", "it made its template's entities (the first the activator)" );
	out( "OnEntityFailedSpawn", "it had nothing to make" );
	out( "OnAllSpawned", "it made as many as its count" );
	out( "OnAllLiveChildrenDead", "all it made that lived are dead" );
	out( "OnAllSpawnedDead", "it made its count, and all of them are dead" );
	self.wake();
}
// its makings as its time comes (on, every so often, as its counts allow); its made ones' deaths told
void limen::MakerBehavior::tick( limen::Object& self ) {
	const uint32_t token = self.wakeToken();
	auto& m = this->getComponent<State>();
	const double now = limen::time::current;
	const size_t had = m.run.made.size();
	m.run.made.erase( std::remove_if( m.run.made.begin(), m.run.made.end(), []( size_t uid ) { return !::living( uid ); } ), m.run.made.end() );
	if ( had > 0 && m.run.made.empty() ) {
		limen::io::fire( self, "OnAllLiveChildrenDead" );
		if ( m.count > 0 && m.run.spawned >= m.count && !m.run.told ) { m.run.told = true; limen::io::fire( self, "OnAllSpawnedDead" ); }
	}
	if ( m.on && m.every >= 0.0f ) {
		if ( m.run.next < 0.0 ) m.run.next = now; // (its first at once, as Source's maker)
		if ( now >= m.run.next ) { ::make( self, ::worldOf( self ), true ); m.run.next = now + m.every; } // (made or not, its next try `every` on: Source's MakerThink)
	}
	// (awake while what it made lives, a little at a time; else until its next making, while it has room for one)
	double wake = m.run.made.empty() ? -1.0 : now + 0.5;
	const bool more = m.on && m.every >= 0.0f && !( m.count > 0 && m.run.spawned >= m.count ) && !( m.alive > 0 && m.run.made.size() >= m.alive );
	if ( more ) wake = wake < 0.0 ? std::max( now, m.run.next ) : std::min( wake, std::max( now, m.run.next ) );
	if ( wake < 0.0 ) self.sleepAt( limen::scene::SLEEP_MOVER, token );
	else self.sleepUntil( limen::scene::SLEEP_MOVER, token, wake );
}
static limen::init::Registration MakerBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::MakerBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::SpawnPlaceBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Output{ "OnEntitySpawned", Kind::NONE, "a maker made one here (it the activator)" } );
}
void limen::SpawnPlaceBehavior::tick( limen::Object& self ) {}
void limen::SpawnPlaceBehavior::render( limen::Object& self ) {}
void limen::SpawnPlaceBehavior::destroy( limen::Object& self ) {}
void limen::MakerBehavior::render( limen::Object& self ) {}
void limen::MakerBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::TemplateBehavior::State::properties() {
	using Self = limen::TemplateBehavior::State;
	static const auto table = limen::property::table<Self>( "template", {
		LIMEN_PROPERTY( entities, "template.entities", "descriptions of what it makes, placed about it" ),
		LIMEN_PROPERTY( parents, "template.parents", "by entity, the name of what it goes under as it is made; empty none" ),
		LIMEN_PROPERTY( originals, "template.originals", "the map's entities it was made from, by name, taken out as it starts" ),
		LIMEN_PROPERTY( keep, "template.keep", "the originals stay" ),
		LIMEN_PROPERTY( names, "template.names", "names as described, never a making's own" ),
	} );
	return table;
}
void limen::TemplateBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::TemplateBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

#define this (&self)
namespace {
	// one it sent off went off, or was taken out by Kill (Source's combine ball's InputKill tells its spawner as its going off does): another after
	// `respawn`, once (one taken out otherwise is not made again)
	void lost( size_t launcher, size_t ball ) {
		auto* e = limen::Entity::find( launcher );
		if ( !e || !e->hasComponent<limen::LauncherBehavior::State>() ) return;
		auto& m = e->getComponent<limen::LauncherBehavior::State>();
		if ( std::find( m.run.heard.begin(), m.run.heard.end(), ball ) == m.run.heard.end() ) return;
		m.run.out.erase( std::remove( m.run.out.begin(), m.run.out.end(), ball ), m.run.out.end() );
		m.run.heard.erase( std::remove( m.run.heard.begin(), m.run.heard.end(), ball ), m.run.heard.end() );
		if ( m.respawn < 0.0f ) return;
		m.run.due.emplace_back( m.on ? limen::time::current + m.respawn : (double) m.respawn );
		e->wake();
	}
	void hear( limen::Object& self, limen::Object& made ) {
		auto& m = self.getComponent<limen::LauncherBehavior::State>();
		if ( std::find( m.run.heard.begin(), m.run.heard.end(), made.uid() ) != m.run.heard.end() ) return;
		m.run.heard.emplace_back( made.uid() );
		made.addHook( "explosive:Exploded.%UID%", [launcher = self.uid(), ball = made.uid()]() { ::lost( launcher, ball ); } );
		if ( !made.hasComponent<limen::io::Links>() ) return;
		limen::io::declare( made, limen::io::Input{ "Kill", Kind::NONE, "taken out of the world, what sent it off told", [launcher = self.uid()]( limen::Entity& e, const limen::io::Message& ) {
			::lost( launcher, e.uid() );
			e.queueDeletion();
		} } );
	}
}
limen::Object* limen::LauncherBehavior::launch( limen::Object& self ) {
	auto& m = self.getComponent<State>();
	if ( m.what.empty() ) return nullptr;
	const auto at = ::worldOf( self );
	auto& scene = self.getRootParent<limen::Object>();
	// one of a description made where it is, turned as it is
	const auto make = [&]( const limen::stl::string& what ) -> limen::Object* {
		const auto* description = limen::description::load( limen::io::resolveURI( what, self.getComponent<limen::ObjectBehavior::State>().system.root ) );
		if ( !description ) return nullptr;
		auto& made = scene.makeChild( *description, false );
		limen::description::spawn( made );
		auto& transform = made.getComponent<pod::Transform<>>();
		transform.position = at.position;
		transform.orientation = at.orientation;
		transform.reference = &scene.getComponent<pod::Transform<>>();
		made.initialize();
		return &made;
	};
	// (each its owner's, spared its contact: a goo egg's spits leave the egg they come out of; a launcher let out passes its owner on)
	const size_t owner = m.run.owner ? m.run.owner : self.uid();
	const auto owned = [&]( limen::Object* made ) {
		if ( !made ) return;
		if ( made->hasComponent<limen::ExplosiveBehavior::State>() ) limen::ExplosiveBehavior::own( *made, owner );
		if ( made->hasComponent<limen::LauncherBehavior::State>() ) made->getComponent<limen::LauncherBehavior::State>().run.owner = owner;
	};
	for ( const auto& also : m.more ) owned( make( also ) );
	auto* sent = make( m.what );
	if ( !sent ) return nullptr;
	owned( sent );
	auto& made = *sent;
	if ( m.given.is_object() ) for ( const auto& [ name, value ] : m.given.items() ) {
		const auto why = limen::property::set( made, name, value );
		if ( !why.empty() ) LIMEN_MSG_WARNING( "{}: what it sends off is not given {}: {}", self.name(), name, why );
	}
	const auto velocity = limen::quaternion::rotate( at.orientation, pod::Vector3f{ 0, 0, 1 } ) * m.speed;
	if ( made.hasComponent<pod::PhysicsBody>() && made.getComponent<pod::PhysicsBody>().world ) limen::physics::setVelocity( made.getComponent<pod::PhysicsBody>(), velocity );
	else if ( made.hasComponent<limen::ObjectBehavior::State>() ) made.getComponent<limen::ObjectBehavior::State>().physics.velocity = velocity; // (its body is made as its model comes in)
	m.run.out.emplace_back( made.uid() );
	::hear( self, made );
	if ( !m.sound.empty() ) limen::sound::play( self, m.sound );
	limen::io::fire( self, "OnPostSpawnBall", {}, made.uid() );
	self.wake();
	return &made;
}

void limen::LauncherBehavior::initialize( limen::Object& self ) {
	auto& m = self.getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	// (while off, what is due is kept as how long from when it is on: Source's spawner's)
	limen::io::declare( self, limen::io::Input{ "Enable", Kind::NONE, "it sends them off", []( limen::Entity& e, const limen::io::Message& ) {
		auto& m = e.getComponent<State>();
		if ( m.on ) return;
		m.on = true;
		for ( auto& when : m.run.due ) when += limen::time::current;
		e.wake();
	} } );
	limen::io::declare( self, limen::io::Input{ "Disable", Kind::NONE, "it sends none off", []( limen::Entity& e, const limen::io::Message& ) {
		auto& m = e.getComponent<State>();
		if ( !m.on ) return;
		m.on = false;
		for ( auto& when : m.run.due ) when -= limen::time::current;
	} } );
	limen::io::declare( self, limen::io::Input{ "LaunchBall", Kind::NONE, "one sent off now", []( limen::Entity& e, const limen::io::Message& ) { limen::LauncherBehavior::launch( e.as<limen::Object>() ); } } );
	// (one signals reach, Dark's: as LaunchBall; System Shock 2's egg lets out its grub or swarm as its tripwire turns it on)
	if ( !self.getComponent<limen::io::Links>().signals.empty() ) limen::io::declare( self, limen::io::Input{ "TurnOn", Kind::NONE, "as LaunchBall", []( limen::Entity& e, const limen::io::Message& ) { limen::LauncherBehavior::launch( e.as<limen::Object>() ); } } );
	limen::io::declare( self, limen::io::Output{ "OnPostSpawnBall", Kind::NONE, "one was sent off (it the activator)" } );
}
void limen::LauncherBehavior::tick( limen::Object& self ) {
	const uint32_t token = self.wakeToken();
	auto& m = self.getComponent<State>();
	const double now = limen::time::current;
	if ( !m.run.started ) { m.run.started = true; for ( uint32_t i = 0; i < m.count; ++i ) m.run.due.emplace_back( ( m.on ? now : 0.0 ) + i * std::max( 0.0f, m.every ) ); }
	// what it sent off, brought back by a load: heard again (one gone meanwhile: gone, not made again)
	for ( size_t i = 0; i < m.run.out.size(); ) {
		auto* ball = limen::Entity::find( m.run.out[i] );
		if ( !ball ) { m.run.out.erase( m.run.out.begin() + (std::ptrdiff_t) i ); continue; }
		::hear( self, ball->as<limen::Object>() );
		++i;
	}
	if ( m.on ) for ( size_t i = 0; i < m.run.due.size(); ) {
		if ( m.run.due[i] > now ) { ++i; continue; }
		m.run.due.erase( m.run.due.begin() + (std::ptrdiff_t) i );
		limen::LauncherBehavior::launch( self );
	}
	// nothing due while it is on: it sleeps until it is told (one it sent off went off, Enable)
	if ( m.run.due.empty() || !m.on ) self.sleepAt( limen::scene::SLEEP_MOVER, token );
}
static limen::init::Registration LauncherBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::LauncherBehavior::tick, limen::scene::SLEEP_MOVER ); } );
void limen::LauncherBehavior::render( limen::Object& self ) {}
void limen::LauncherBehavior::destroy( limen::Object& self ) {}
#undef this
const limen::property::Table& limen::LauncherBehavior::State::properties() {
	using Self = limen::LauncherBehavior::State;
	static const auto table = limen::property::table<Self>( "launcher", {
		LIMEN_PROPERTY( what, "launcher.what", "a description it sends off" ).file(),
		LIMEN_PROPERTY( speed, "launcher.speed", "along its +z, m/s" ).min( 0 ),
		LIMEN_PROPERTY( count, "launcher.count", "as many as it starts on" ),
		LIMEN_PROPERTY( respawn, "launcher.respawn", "seconds after one explodes until another; less than 0 none" ),
		LIMEN_PROPERTY( on, "launcher.on", "it sends them off" ),
		LIMEN_PROPERTY( given, "launcher.given", "properties set on each, by name" ),
		LIMEN_PROPERTY( sound, "launcher.sound", "as one is sent off" ),
		LIMEN_PROPERTY( every, "launcher.every", "seconds between those it starts with" ).min( 0 ),
		LIMEN_PROPERTY( more, "launcher.more", "descriptions let out where it is with each it sends off" ).file(),
	} );
	return table;
}
// its record: started, what is due (seconds from now, or while off how long from when it is on), what it sent off that is still out
void limen::LauncherBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.started ) return;
	writer.u8( 1 );
	writer.u32( (uint32_t) run.due.size() );
	for ( const double when : run.due ) writer.f32( (float) ( on ? when - limen::time::current : when ) );
	writer.u32( (uint32_t) run.out.size() );
	for ( const size_t uid : run.out ) writer.entity( uid );
}
void limen::LauncherBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	limen::stl::vector<double> due( reader.u32() );
	for ( auto& when : due ) { const float left = reader.f32(); when = on ? limen::time::current + left : left; }
	limen::stl::vector<size_t> out( reader.u32() );
	for ( auto& uid : out ) uid = reader.entity();
	if ( !reader.ok() ) return;
	run.started = true;
	run.due = std::move( due );
	run.out.clear(); run.heard.clear();
	for ( const size_t uid : out ) if ( uid ) run.out.emplace_back( uid );
	self.wake(); // (its tick hears them again)
}

const limen::property::Table& limen::MakerBehavior::State::properties() {
	using Self = limen::MakerBehavior::State;
	static const auto table = limen::property::table<Self>( "maker", {
		LIMEN_PROPERTY( from, "maker.template", "the template it makes, by name" ),
		LIMEN_PROPERTY( velocity, "maker.velocity", "what it makes is sent off at, in its own space, m/s" ),
		LIMEN_PROPERTY( spread, "maker.spread", "and this far off that at random, 0 to 1" ).min( 0 ),
		LIMEN_PROPERTY( count, "maker.count", "how many it makes in all; 0 no end" ),
		LIMEN_PROPERTY( alive, "maker.alive", "how many of them alive at once; 0 any" ),
		LIMEN_PROPERTY( every, "maker.every", "seconds between its makings while it is on; less than 0 only as told" ),
		LIMEN_PROPERTY( on, "maker.on", "it makes them as its time comes" ),
		LIMEN_PROPERTY( places, "maker.places", "the places it makes at, by name (spawn places); none where it is" ),
		LIMEN_PROPERTY( sight, "maker.sight", "at a place the player sees (seen), does not (unseen), or any" ),
		LIMEN_PROPERTY( choose, "maker.choose", "the place nearest the player, the farthest, or any" ),
		LIMEN_PROPERTY( hidden, "maker.hidden", "none made while the player sees where it makes" ),
	} );
	return table;
}
const limen::property::Table& limen::SpawnPlaceBehavior::State::properties() {
	using Self = limen::SpawnPlaceBehavior::State;
	static const auto table = limen::property::table<Self>( "spawn place", {
		LIMEN_PROPERTY( reuse, "spawnPlace.reuse", "seconds before a maker makes here again" ).min( 0 ),
		LIMEN_PROPERTY( rename, "spawnPlace.rename", "what is made here is named so; none as it is" ),
	} );
	return table;
}
void limen::SpawnPlaceBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::SpawnPlaceBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
// its record: how many it made, those living, when its next is (seconds from now), whether it is on
void limen::MakerBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( !run.spawned && on ) return;
	writer.u8( 1 );
	writer.u32( run.spawned ); writer.u8( on ? 1 : 0 ); writer.u8( run.told ? 1 : 0 );
	writer.f32( run.next < 0.0 ? -1.0f : (float) std::max( 0.0, run.next - limen::time::current ) );
	writer.u32( (uint32_t) run.made.size() );
	for ( const size_t uid : run.made ) writer.entity( uid );
}
void limen::MakerBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const uint32_t spawned = reader.u32(); const bool wasOn = reader.u8() != 0, told = reader.u8() != 0;
	const float next = reader.f32();
	limen::stl::vector<size_t> made( reader.u32() );
	for ( auto& uid : made ) uid = reader.entity();
	if ( !reader.ok() ) return;
	run.spawned = spawned; on = wasOn; run.told = told;
	run.next = next < 0.0f ? -1.0 : limen::time::current + next;
	run.made.clear();
	for ( const size_t uid : made ) if ( uid ) run.made.emplace_back( uid );
	self.wake();
}
