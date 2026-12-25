#include <limen/engine/path/behavior.h>
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/init/init.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PathNodeBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PathNodeBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::PathNodeBehavior::State;
	using Kind = limen::io::Kind;

	bool isNode( limen::Entity* e ) { return e && e->hasComponent<State>(); }
	// the node named by the first link of a relation, resolved again when its target changes or the node is gone
	limen::Object* linked( limen::Object& self, const limen::stl::string& relation, limen::PathNodeBehavior::Found& found ) {
		if ( relation.empty() ) return nullptr;
		const auto links = limen::io::linksOf( self, relation );
		if ( links.empty() || links.front()->target.empty() ) { found = {}; return nullptr; }
		const auto& ref = links.front()->target;
		if ( found.uid && found.ref == ref ) {
			auto* e = limen::Entity::find( found.uid );
			if ( ::isNode( e ) ) return &e->as<limen::Object>();
		}
		found = { ref, 0 };
		auto* state = limen::io::stateOf( self );
		if ( !state ) return nullptr;
		for ( auto* e : limen::io::targets( *state, ref, &self ) ) if ( e != &self && ::isNode( e ) ) { found.uid = e->uid(); return &e->as<limen::Object>(); }
		return nullptr;
	}
	// only a node with an alternate can take it
	void take( limen::Object& self, bool taken ) {
		auto& m = this->getComponent<State>();
		m.alternateTaken = taken && linked( self, m.alternate, m.run.alternate ) != nullptr;
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::init::Registration nodeProperties( []{ limen::property::bind<limen::PathNodeBehavior::State>( ::changed ); } );
}

limen::Object* limen::PathNodeBehavior::nextOf( limen::Object& self, int way ) {
	auto& m = this->getComponent<State>();
	auto* alternate = m.alternateTaken ? ::linked( self, m.alternate, m.run.alternate ) : nullptr;
	if ( alternate && m.reverseBranch == ( way < 0 ) ) return alternate;
	return way > 0 ? ::linked( self, m.next, m.run.next ) : previousOf( self );
}
limen::Object* limen::PathNodeBehavior::previousOf( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	for ( const auto& in : limen::io::incoming( self, m.next ) ) if ( in.source != &self && ::isNode( in.source ) ) return &in.source->as<limen::Object>();
	// Source's SetPrevious: one whose alternate it is, other than its own alternate
	auto* own = ::linked( self, m.alternate, m.run.alternate );
	for ( const auto& in : limen::io::incoming( self, m.alternate ) ) if ( in.source != &self && in.source != own && ::isNode( in.source ) ) return &in.source->as<limen::Object>();
	return nullptr;
}
pod::Vector3f limen::PathNodeBehavior::placeOf( limen::Object& self ) {
	return limen::transform::flatten( this->getComponent<pod::Transform<>>() ).position;
}
pod::Vector3f limen::PathNodeBehavior::wayOf( limen::Object& self, int way ) {
	auto& m = this->getComponent<State>();
	if ( limen::vector::norm( m.facing ) > 1.0e-6f ) return limen::vector::normalize( m.facing );
	pod::Vector3f d = {};
	if ( auto* after = nextOf( self, way ) ) d = placeOf( *after ) - placeOf( self );
	else if ( auto* before = nextOf( self, -way ) ) d = placeOf( self ) - placeOf( *before );
	const float n = limen::vector::norm( d );
	return n > 1.0e-6f ? d / n : pod::Vector3f{};
}

void limen::PathNodeBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	m.run.disabled = m.disabled;
	m.run.alternateTaken = m.alternateTaken;
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	in( "EnablePath", Kind::NONE, "it is not the end of the line", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).disabled = false; } );
	in( "DisablePath", Kind::NONE, "it is the end of the line", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).disabled = true; } );
	in( "TogglePath", Kind::NONE, "the end of the line if it is not, else not", [=]( limen::Entity& e, const limen::io::Message& ) { meta( e ).disabled = !meta( e ).disabled; } );
	in( "EnableAlternatePath", Kind::NONE, "its alternate is the way on", [=]( limen::Entity& e, const limen::io::Message& ) { ::take( e.as<limen::Object>(), true ); } );
	in( "DisableAlternatePath", Kind::NONE, "its next is the way on", [=]( limen::Entity& e, const limen::io::Message& ) { ::take( e.as<limen::Object>(), false ); } );
	in( "ToggleAlternatePath", Kind::NONE, "its alternate is the way on if it is not, else its next", [=]( limen::Entity& e, const limen::io::Message& ) { ::take( e.as<limen::Object>(), !meta( e ).alternateTaken ); } );
	in( "SetNextPathCorner", Kind::STRING, "its next is what this names", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		limen::io::removeLinks( e, m.next );
		if ( !msg.parameter.text.empty() ) { limen::io::Link link; link.relation = m.next; link.target = msg.parameter.text; limen::io::addLink( e, link ); }
		m.run.next = {};
	} );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnPass", "a follower comes to it (the follower is the activator)" }, { "OnTeleport", "a follower is put on it" },
	} ) limen::io::declare( self, limen::io::Output{ name, Kind::NONE, description } );
}
void limen::PathNodeBehavior::tick( limen::Object& self ) {}
void limen::PathNodeBehavior::render( limen::Object& self ) {}
void limen::PathNodeBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::PathNodeBehavior::State::properties() {
	using Self = limen::PathNodeBehavior::State;
	static const auto table = limen::property::table<Self>( "pathNode", {
		LIMEN_PROPERTY( next, "pathNode.next", "link relation to the next node" ),
		LIMEN_PROPERTY( alternate, "pathNode.alternate", "link relation to the alternate" ),
		LIMEN_PROPERTY( speed, "pathNode.speed", "speed from here, m/s; 0 = unchanged" ).min( 0 ),
		LIMEN_PROPERTY( wait, "pathNode.wait", "wait here, seconds; < 0 = until told" ),
		LIMEN_PROPERTY( stop, "pathNode.stop", "stop here until told" ),
		LIMEN_PROPERTY( disabled, "pathNode.disabled", "end of the line" ),
		LIMEN_PROPERTY( alternateTaken, "pathNode.alternateTaken", "take the alternate" ),
		LIMEN_PROPERTY( reverseBranch, "pathNode.reverseBranch", "alternate is the way back" ),
		LIMEN_PROPERTY( stopControl, "pathNode.stopControl", "trains use node speeds after this" ),
		LIMEN_PROPERTY( teleport, "pathNode.teleport", "teleport here from the previous node" ),
		LIMEN_PROPERTY( facing, "pathNode.facing", "facing here; none = along the path" ),
	} );
	return table;
}
// nothing recorded while as created; else disabled and alternateTaken
void limen::PathNodeBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( disabled == run.disabled && alternateTaken == run.alternateTaken ) return;
	writer.u8( 1 );
	writer.u8( ( disabled ? 1 : 0 ) | ( alternateTaken ? 2 : 0 ) );
}
void limen::PathNodeBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const uint8_t flags = reader.u8();
	if ( !reader.ok() ) return;
	disabled = flags & 1;
	alternateTaken = flags & 2;
}
