#include "behavior.h"
#include <limen/utils/math/random.h>
#include <limen/engine/description/description.h>

#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cstdlib>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::CaseBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::CaseBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::CaseBehavior::State;
	using Kind = limen::io::Kind;
	using limen::CaseBehavior::CASES;

	limen::stl::string outputOf( size_t i ) { return FMT_FORMAT( "OnCase{:02}", i + 1 ); }
	// the cases with outputs: what a random pick chooses among
	limen::stl::vector<uint8_t> linked( limen::Object& self ) {
		limen::stl::vector<uint8_t> cases;
		for ( size_t i = 0; i < CASES; ++i ) if ( !limen::io::linksOf( self, ::outputOf( i ) ).empty() ) cases.emplace_back( (uint8_t) i );
		return cases;
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) {}
	static limen::init::Registration caseProperties( []{ limen::property::bind<limen::CaseBehavior::State>( ::changed ); } );
}

int32_t limen::CaseBehavior::match( const State& m, const limen::stl::string& value ) {
	const auto lower = limen::string::lowercase( value );
	for ( size_t i = 0; i < std::min( m.cases.size(), CASES ); ++i ) if ( !m.cases[i].empty() && limen::string::lowercase( m.cases[i] ) == lower ) return (int32_t) i;
	return -1;
}
// Source's PickRandomShuffle: each batch picks every linked case once, and never starts with the previous batch's last pick
int32_t limen::CaseBehavior::shuffle( State& m, const limen::stl::vector<uint8_t>& cases, uint32_t random ) {
	auto& run = m.run;
	size_t count = run.shuffle.size();
	if ( count == 0 ) {
		run.shuffle = cases;
		count = run.shuffle.size();
		// the last pick moves past the end, out of this pick
		if ( count > 1 && run.last >= 0 ) for ( size_t i = 0; i < count; ++i ) if ( run.shuffle[i] == run.last ) { std::swap( run.shuffle[i], run.shuffle[count - 1] ); --count; break; }
	}
	if ( count == 0 ) return -1;
	const size_t at = random % count;
	const int32_t picked = run.shuffle[at];
	run.shuffle[at] = run.shuffle.back();
	run.shuffle.pop_back();
	run.last = picked;
	return picked;
}

void limen::CaseBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	if ( m.cases.size() > CASES ) m.cases.resize( CASES );
	limen::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, limen::io::Handler handler ) { limen::io::declare( self, limen::io::Input{ name, kind, description, handler } ); };
	in( "InValue", Kind::STRING, "the OnCase of the case it is (any case), else OnDefault with it", []( limen::Entity& e, const limen::io::Message& msg ) {
		const int32_t i = match( e.getComponent<State>(), msg.parameter.text );
		if ( i >= 0 ) limen::io::fire( e, ::outputOf( i ), {}, msg.activator );
		else limen::io::fire( e, "OnDefault", msg.parameter, msg.activator );
	} );
	in( "PickRandom", Kind::NONE, "the OnCase of one it has outputs of, at random", []( limen::Entity& e, const limen::io::Message& msg ) {
		const auto cases = ::linked( e.as<limen::Object>() );
		if ( !cases.empty() ) limen::io::fire( e, ::outputOf( cases[limen::random::below( cases.size() )] ), {}, msg.activator );
	} );
	in( "PickRandomShuffle", Kind::NONE, "as PickRandom, none again until each has been", []( limen::Entity& e, const limen::io::Message& msg ) {
		const int32_t i = shuffle( e.getComponent<State>(), ::linked( e.as<limen::Object>() ), limen::random::next() );
		if ( i >= 0 ) limen::io::fire( e, ::outputOf( i ), {}, msg.activator );
	} );
	for ( size_t i = 0; i < CASES; ++i ) limen::io::declare( self, limen::io::Output{ ::outputOf( i ), Kind::NONE, FMT_FORMAT( "the value is its case {}, or it is picked", i + 1 ) } );
	limen::io::declare( self, limen::io::Output{ "OnDefault", Kind::STRING, "the value is none of its cases (it is said)" } );
}
void limen::CaseBehavior::tick( limen::Object& self ) {}
void limen::CaseBehavior::render( limen::Object& self ) {}
void limen::CaseBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::CaseBehavior::State::properties() {
	using Self = limen::CaseBehavior::State;
	static const auto table = limen::property::table<Self>( "case", {
		LIMEN_PROPERTY( cases, "case.cases", "values for OnCase01-16 (\"\" = none)" ),
	} );
	return table;
}
// recorded: the shuffle's remaining cases and its last pick
void limen::CaseBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( run.last < 0 && run.shuffle.empty() ) return;
	writer.u8( 1 );
	writer.zigzag( run.last );
	writer.varint( run.shuffle.size() );
	for ( auto i : run.shuffle ) writer.u8( i );
}
void limen::CaseBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const int32_t last = (int32_t) reader.zigzag();
	limen::stl::vector<uint8_t> left( std::min<uint64_t>( reader.varint(), CASES ) );
	for ( auto& i : left ) i = reader.u8();
	if ( !reader.ok() ) return;
	run.last = last;
	run.shuffle = std::move( left );
}
