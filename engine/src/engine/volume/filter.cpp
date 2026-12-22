#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/singletons/pre_main.h>

#include <algorithm>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::FilterBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FilterBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::FilterBehavior::State;
	using Kind = limen::io::Kind;
	constexpr size_t DEEPEST = 8; // nesting bound, so a filter naming itself cannot hang

	// case-insensitive, a trailing * matches any rest; `!player` is the player
	bool matches( const limen::stl::string& pattern, const limen::stl::string& name, limen::Entity& other ) {
		if ( pattern.empty() ) return false;
		const auto lower = limen::string::lowercase( pattern );
		if ( lower == "!player" ) { auto& scene = limen::scene::current(); return scene.getPlayer().uid() == other.uid() && scene.uid() != other.uid(); }
		const auto against = limen::string::lowercase( name );
		if ( lower.back() == '*' ) return against.compare( 0, lower.size() - 1, lower, 0, lower.size() - 1 ) == 0;
		return lower == against;
	}
	limen::stl::string nameOf( limen::Entity& e ) { return e.hasComponent<limen::io::Links>() ? e.getComponent<limen::io::Links>().name : limen::stl::string(); }
	limen::stl::string classOf( limen::Entity& e ) { return e.hasComponent<limen::io::Links>() && !e.getComponent<limen::io::Links>().kind.empty() ? e.getComponent<limen::io::Links>().kind : e.name(); }
	// the Filters a name targets, as `from` resolves them
	limen::stl::vector<limen::Entity*> filters( limen::Entity& from, const limen::stl::string& name ) {
		limen::stl::vector<limen::Entity*> found;
		auto* state = limen::io::stateOf( from );
		if ( !state || name.empty() ) return found;
		for ( auto* e : limen::io::targets( *state, name, &from ) ) if ( e && e->hasComponent<State>() ) found.emplace_back( e );
		return found;
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::StaticInitialization filterProperties( []{ limen::property::bind<limen::FilterBehavior::State>( ::changed ); } );
}

bool limen::FilterBehavior::passes( limen::Object& self, limen::Entity& other, size_t depth ) {
	const auto& m = this->getComponent<State>();
	bool ok = true;
	if ( !m.names.empty() ) { const auto name = ::nameOf( other ); ok = std::any_of( m.names.begin(), m.names.end(), [&]( const limen::stl::string& n ) { return ::matches( n, name, other ); } ); }
	if ( ok && !m.classes.empty() ) { const auto kind = ::classOf( other ); ok = std::any_of( m.classes.begin(), m.classes.end(), [&]( const limen::stl::string& c ) { return ::matches( c, kind, other ); } ); }
	if ( ok && !m.members.empty() && depth < DEEPEST ) {
		bool all = true, some = false, any = false;
		for ( const auto& member : m.members ) for ( auto* filter : ::filters( self, member ) ) {
			const bool passed = passes( filter->as<limen::Object>(), other, depth + 1 );
			all = all && passed; some = some || passed; any = true;
		}
		if ( any ) ok = m.any ? some : all;
	}
	return m.negate ? !ok : ok;
}
bool limen::FilterBehavior::passes( limen::Entity& from, const limen::stl::string& name, limen::Entity& other ) {
	const auto found = ::filters( from, name );
	return found.empty() || passes( found.front()->as<limen::Object>(), other ); // no filter of that name passes all, as Source
}

void limen::FilterBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "TestActivator", Kind::NONE, "OnPass if what began it passes, else OnFail", []( limen::Entity& e, const limen::io::Message& msg ) {
		auto* activator = msg.activator ? limen::Entity::find( msg.activator ) : nullptr;
		limen::io::fire( e, activator && passes( e.as<limen::Object>(), *activator ) ? "OnPass" : "OnFail", {}, msg.activator );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnPass", Kind::NONE, "TestActivator: it passes" } );
	limen::io::declare( self, limen::io::Output{ "OnFail", Kind::NONE, "TestActivator: it does not" } );
}
void limen::FilterBehavior::tick( limen::Object& self ) {}
void limen::FilterBehavior::render( limen::Object& self ) {}
void limen::FilterBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::FilterBehavior::State::properties() {
	using Self = limen::FilterBehavior::State;
	static const auto table = limen::property::table<Self>( "filter", {
		LIMEN_PROPERTY( names, "filter.names", "names that pass (any case, trailing *)" ),
		LIMEN_PROPERTY( classes, "filter.classes", "classes that pass" ),
		LIMEN_PROPERTY( members, "filter.members", "other filters by name" ),
		LIMEN_PROPERTY( any, "filter.any", "any member passing suffices (else all)" ),
		LIMEN_PROPERTY( negate, "filter.negate", "invert the result" ),
	} );
	return table;
}
// nothing recorded
void limen::FilterBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::FilterBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
