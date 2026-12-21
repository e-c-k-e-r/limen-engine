#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

UF_BEHAVIOR_REGISTER_CPP(ext::FilterBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::FilterBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::FilterBehavior::Metadata;
	using Kind = uf::io::Kind;
	constexpr size_t DEEPEST = 8; // nesting bound, so a filter naming itself cannot hang

	// case-insensitive, a trailing * matches any rest; `!player` is the player
	bool matches( const uf::stl::string& pattern, const uf::stl::string& name, uf::Entity& other ) {
		if ( pattern.empty() ) return false;
		const auto lower = uf::string::lowercase( pattern );
		if ( lower == "!player" ) { auto& scene = uf::scene::getCurrentScene(); return scene.getPlayer().getUid() == other.getUid() && scene.getUid() != other.getUid(); }
		const auto against = uf::string::lowercase( name );
		if ( lower.back() == '*' ) return against.compare( 0, lower.size() - 1, lower, 0, lower.size() - 1 ) == 0;
		return lower == against;
	}
	uf::stl::string nameOf( uf::Entity& e ) { return e.hasComponent<uf::io::Links>() ? e.getComponent<uf::io::Links>().name : uf::stl::string(); }
	uf::stl::string classOf( uf::Entity& e ) { return e.hasComponent<uf::io::Links>() && !e.getComponent<uf::io::Links>().kind.empty() ? e.getComponent<uf::io::Links>().kind : e.getName(); }
	// the Filters a name targets, as `from` resolves them
	uf::stl::vector<uf::Entity*> filters( uf::Entity& from, const uf::stl::string& name ) {
		uf::stl::vector<uf::Entity*> found;
		auto* state = uf::io::stateOf( from );
		if ( !state || name.empty() ) return found;
		for ( auto* e : uf::io::targets( *state, name, &from ) ) if ( e && e->hasComponent<Metadata>() ) found.emplace_back( e );
		return found;
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization filterProperties( []{ uf::property::bind<ext::FilterBehavior::Metadata>( ::changed ); } );
}

bool ext::FilterBehavior::passes( uf::Object& self, uf::Entity& other, size_t depth ) {
	const auto& m = this->getComponent<Metadata>();
	bool ok = true;
	if ( !m.names.empty() ) { const auto name = ::nameOf( other ); ok = std::any_of( m.names.begin(), m.names.end(), [&]( const uf::stl::string& n ) { return ::matches( n, name, other ); } ); }
	if ( ok && !m.classes.empty() ) { const auto kind = ::classOf( other ); ok = std::any_of( m.classes.begin(), m.classes.end(), [&]( const uf::stl::string& c ) { return ::matches( c, kind, other ); } ); }
	if ( ok && !m.members.empty() && depth < DEEPEST ) {
		bool all = true, some = false, any = false;
		for ( const auto& member : m.members ) for ( auto* filter : ::filters( self, member ) ) {
			const bool passed = passes( filter->as<uf::Object>(), other, depth + 1 );
			all = all && passed; some = some || passed; any = true;
		}
		if ( any ) ok = m.any ? some : all;
	}
	return m.negate ? !ok : ok;
}
bool ext::FilterBehavior::passes( uf::Entity& from, const uf::stl::string& name, uf::Entity& other ) {
	const auto found = ::filters( from, name );
	return found.empty() || passes( found.front()->as<uf::Object>(), other ); // no filter of that name passes all, as Source
}

void ext::FilterBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	uf::io::attach( self );
	uf::io::declare( self, uf::io::Input{ "TestActivator", Kind::NONE, "OnPass if what began it passes, else OnFail", []( uf::Entity& e, const uf::io::Message& msg ) {
		auto* activator = msg.activator ? uf::Entity::find( msg.activator ) : nullptr;
		uf::io::fire( e, activator && passes( e.as<uf::Object>(), *activator ) ? "OnPass" : "OnFail", {}, msg.activator );
	} } );
	uf::io::declare( self, uf::io::Output{ "OnPass", Kind::NONE, "TestActivator: it passes" } );
	uf::io::declare( self, uf::io::Output{ "OnFail", Kind::NONE, "TestActivator: it does not" } );
}
void ext::FilterBehavior::tick( uf::Object& self ) {}
void ext::FilterBehavior::render( uf::Object& self ) {}
void ext::FilterBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::FilterBehavior::Metadata::properties() {
	using Self = ext::FilterBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "filter", {
		UF_PROPERTY( names, "filter.names", "names that pass (any case, trailing *)" ),
		UF_PROPERTY( classes, "filter.classes", "classes that pass" ),
		UF_PROPERTY( members, "filter.members", "other filters by name" ),
		UF_PROPERTY( any, "filter.any", "any member passing suffices (else all)" ),
		UF_PROPERTY( negate, "filter.negate", "invert the result" ),
	} );
	return table;
}
// nothing recorded
void ext::FilterBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {}
void ext::FilterBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {}
