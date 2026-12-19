#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_REGISTER_CPP(ext::PathNodeBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PathNodeBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::PathNodeBehavior::Metadata;
	using Kind = uf::io::Kind;

	bool isNode( uf::Entity* e ) { return e && e->hasComponent<Metadata>(); }
	// the node its first link of a relation names (found once for what it says: again when that changes or it is gone)
	uf::Object* linked( uf::Object& self, const uf::stl::string& relation, ext::PathNodeBehavior::Found& found ) {
		if ( relation.empty() ) return nullptr;
		const auto links = uf::io::linksOf( self, relation );
		if ( links.empty() || links.front()->target.empty() ) { found = {}; return nullptr; }
		const auto& said = links.front()->target;
		if ( found.uid && found.said == said ) {
			auto* e = uf::Entity::find( found.uid );
			if ( ::isNode( e ) ) return &e->as<uf::Object>();
		}
		found = { said, 0 };
		auto* state = uf::io::stateOf( self );
		if ( !state ) return nullptr;
		for ( auto* e : uf::io::targets( *state, said, &self ) ) if ( e != &self && ::isNode( e ) ) { found.uid = e->getUid(); return &e->as<uf::Object>(); }
		return nullptr;
	}
	// a node's alternate is the way on, or not (only one that has an alternate)
	void take( uf::Object& self, bool taken ) {
		auto& m = this->getComponent<Metadata>();
		m.alternateTaken = taken && linked( self, m.alternate, m.run.alternate ) != nullptr;
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization nodeProperties( []{ uf::property::bind<ext::PathNodeBehavior::Metadata>( ::changed ); } );
}

uf::Object* ext::PathNodeBehavior::nextOf( uf::Object& self, int way ) {
	auto& m = this->getComponent<Metadata>();
	auto* alternate = m.alternateTaken ? ::linked( self, m.alternate, m.run.alternate ) : nullptr;
	if ( alternate && m.reverseBranch == ( way < 0 ) ) return alternate;
	return way > 0 ? ::linked( self, m.next, m.run.next ) : previousOf( self );
}
uf::Object* ext::PathNodeBehavior::previousOf( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	for ( const auto& in : uf::io::incoming( self, m.next ) ) if ( in.source != &self && ::isNode( in.source ) ) return &in.source->as<uf::Object>();
	// (one whose alternate it is, but its own alternate: Source's SetPrevious)
	auto* own = ::linked( self, m.alternate, m.run.alternate );
	for ( const auto& in : uf::io::incoming( self, m.alternate ) ) if ( in.source != &self && in.source != own && ::isNode( in.source ) ) return &in.source->as<uf::Object>();
	return nullptr;
}
pod::Vector3f ext::PathNodeBehavior::placeOf( uf::Object& self ) {
	return uf::transform::flatten( this->getComponent<pod::Transform<>>() ).position;
}
pod::Vector3f ext::PathNodeBehavior::wayOf( uf::Object& self, int way ) {
	auto& m = this->getComponent<Metadata>();
	if ( uf::vector::norm( m.facing ) > 1.0e-6f ) return uf::vector::normalize( m.facing );
	pod::Vector3f d = {};
	if ( auto* after = nextOf( self, way ) ) d = placeOf( *after ) - placeOf( self );
	else if ( auto* before = nextOf( self, -way ) ) d = placeOf( self ) - placeOf( *before );
	const float n = uf::vector::norm( d );
	return n > 1.0e-6f ? d / n : pod::Vector3f{};
}

void ext::PathNodeBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	m.run.disabled = m.disabled;
	m.run.alternateTaken = m.alternateTaken;
	uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	const auto meta = []( uf::Entity& e ) -> Metadata& { return e.getComponent<Metadata>(); };
	in( "EnablePath", Kind::NONE, "it is not the end of the line", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).disabled = false; } );
	in( "DisablePath", Kind::NONE, "it is the end of the line", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).disabled = true; } );
	in( "TogglePath", Kind::NONE, "the end of the line if it is not, else not", [=]( uf::Entity& e, const uf::io::Message& ) { meta( e ).disabled = !meta( e ).disabled; } );
	in( "EnableAlternatePath", Kind::NONE, "its alternate is the way on", [=]( uf::Entity& e, const uf::io::Message& ) { ::take( e.as<uf::Object>(), true ); } );
	in( "DisableAlternatePath", Kind::NONE, "its next is the way on", [=]( uf::Entity& e, const uf::io::Message& ) { ::take( e.as<uf::Object>(), false ); } );
	in( "ToggleAlternatePath", Kind::NONE, "its alternate is the way on if it is not, else its next", [=]( uf::Entity& e, const uf::io::Message& ) { ::take( e.as<uf::Object>(), !meta( e ).alternateTaken ); } );
	in( "SetNextPathCorner", Kind::STRING, "its next is what this names", [=]( uf::Entity& e, const uf::io::Message& msg ) {
		auto& m = meta( e );
		uf::io::removeLinks( e, m.next );
		if ( !msg.parameter.text.empty() ) { uf::io::Link link; link.relation = m.next; link.target = msg.parameter.text; uf::io::addLink( e, link ); }
		m.run.next = {};
	} );
	for ( const auto& [ name, description ] : std::initializer_list<std::pair<const char*, const char*>>{
		{ "OnPass", "a follower comes to it (the follower is the activator)" }, { "OnTeleport", "a follower is put on it" },
	} ) uf::io::declare( self, uf::io::Output{ name, Kind::NONE, description } );
}
void ext::PathNodeBehavior::tick( uf::Object& self ) {}
void ext::PathNodeBehavior::render( uf::Object& self ) {}
void ext::PathNodeBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::PathNodeBehavior::Metadata::properties() {
	using Self = ext::PathNodeBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "pathNode", {
		UF_PROPERTY( next, "pathNode.next", "link relation to the next node" ),
		UF_PROPERTY( alternate, "pathNode.alternate", "link relation to the alternate" ),
		UF_PROPERTY( speed, "pathNode.speed", "speed from here, m/s; 0 = unchanged" ).min( 0 ),
		UF_PROPERTY( wait, "pathNode.wait", "wait here, seconds; < 0 = until told" ),
		UF_PROPERTY( stop, "pathNode.stop", "stop here until told" ),
		UF_PROPERTY( disabled, "pathNode.disabled", "end of the line" ),
		UF_PROPERTY( alternateTaken, "pathNode.alternateTaken", "take the alternate" ),
		UF_PROPERTY( reverseBranch, "pathNode.reverseBranch", "alternate is the way back" ),
		UF_PROPERTY( stopControl, "pathNode.stopControl", "trains use node speeds after this" ),
		UF_PROPERTY( teleport, "pathNode.teleport", "teleport here from the previous node" ),
		UF_PROPERTY( facing, "pathNode.facing", "facing here; none = along the path" ),
	} );
	return table;
}
// what a record keeps: nothing as it was made; else whether it is the end of the line, and whether its alternate is taken
void ext::PathNodeBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( disabled == run.disabled && alternateTaken == run.alternateTaken ) return;
	writer.u8( 1 );
	writer.u8( ( disabled ? 1 : 0 ) | ( alternateTaken ? 2 : 0 ) );
}
void ext::PathNodeBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const uint8_t flags = reader.u8();
	if ( !reader.ok() ) return;
	disabled = flags & 1;
	alternateTaken = flags & 2;
}
