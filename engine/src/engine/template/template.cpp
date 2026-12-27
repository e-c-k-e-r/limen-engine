#include "template.h"
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/init/init.h>

#include <functional>
#include <random>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::TemplateBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::TemplateBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::MakerBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::MakerBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Kind = limen::io::Kind;
	using Description = limen::description::Description;
	static limen::init::Registration templateProperties( []{ limen::property::bind<limen::TemplateBehavior::State>(); limen::property::bind<limen::MakerBehavior::State>(); } );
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

void limen::MakerBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	// its template's entities made at a place, sent off at its velocity
	const auto spawn = []( limen::Object& self, const pod::Transform<>& at ) {
		const auto& m = self.getComponent<State>();
		auto* io = limen::io::stateOf( self );
		limen::Object* from = nullptr;
		if ( io ) for ( auto* e : limen::io::targets( *io, m.from, &self ) ) if ( e->hasComponent<limen::TemplateBehavior::State>() ) { from = &e->as<limen::Object>(); break; }
		const auto made = from ? limen::TemplateBehavior::make( *from, at ) : limen::stl::vector<limen::Object*>{};
		if ( made.empty() ) { limen::io::fire( self, "OnEntityFailedSpawn" ); return; }
		if ( limen::vector::magnitude( m.velocity ) > 0.0f ) {
			static std::mt19937 random( 0x4D414B45 );
			std::uniform_real_distribution<float> spread( -m.spread, m.spread );
			const float speed = limen::vector::norm( m.velocity );
			auto way = limen::vector::normalize( limen::quaternion::rotate( at.orientation, m.velocity ) );
			way = limen::vector::normalize( way + pod::Vector3f{ spread( random ), spread( random ), spread( random ) } );
			for ( auto* e : made ) if ( e->hasComponent<pod::PhysicsBody>() && e->getComponent<pod::PhysicsBody>().world ) limen::physics::setVelocity( e->getComponent<pod::PhysicsBody>(), way * speed );
				else e->getComponent<limen::ObjectBehavior::State>().physics.velocity = way * speed; // (its body is made as its model comes in)
		}
		limen::io::fire( self, "OnEntitySpawned", {}, made.front()->uid() );
	};
	limen::io::declare( self, limen::io::Input{ "ForceSpawn", Kind::NONE, "its template's entities made here", [spawn]( limen::Entity& e, const limen::io::Message& ) { spawn( e.as<limen::Object>(), ::worldOf( e.as<limen::Object>() ) ); } } );
	limen::io::declare( self, limen::io::Input{ "ForceSpawnAtEntityOrigin", Kind::STRING, "made where the one named is, turned as it is", [spawn]( limen::Entity& e, const limen::io::Message& msg ) {
		auto* io = limen::io::stateOf( e );
		if ( !io ) return;
		const auto at = limen::io::targets( *io, msg.parameter.text, &e );
		if ( !at.empty() ) spawn( e.as<limen::Object>(), ::worldOf( at.front()->as<limen::Object>() ) );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnEntitySpawned", Kind::NONE, "it made its template's entities (the first the activator)" } );
	limen::io::declare( self, limen::io::Output{ "OnEntityFailedSpawn", Kind::NONE, "it had nothing to make" } );
}
void limen::MakerBehavior::tick( limen::Object& self ) {}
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

const limen::property::Table& limen::MakerBehavior::State::properties() {
	using Self = limen::MakerBehavior::State;
	static const auto table = limen::property::table<Self>( "maker", {
		LIMEN_PROPERTY( from, "maker.template", "the template it makes, by name" ),
		LIMEN_PROPERTY( velocity, "maker.velocity", "what it makes is sent off at, in its own space, m/s" ),
		LIMEN_PROPERTY( spread, "maker.spread", "and this far off that at random, 0 to 1" ).min( 0 ),
	} );
	return table;
}
void limen::MakerBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::MakerBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
