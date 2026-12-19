#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/io/io.h>
#include <uf/engine/record/record.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/property/entity.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cstdlib>

UF_BEHAVIOR_REGISTER_CPP(ext::CaseBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::CaseBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Metadata = ext::CaseBehavior::Metadata;
	using Kind = uf::io::Kind;
	using ext::CaseBehavior::CASES;

	uf::stl::string outputOf( size_t i ) { return FMT_FORMAT( "OnCase{:02}", i + 1 ); }
	// the cases it has outputs of (Source's case map: what a pick picks among)
	uf::stl::vector<uint8_t> linked( uf::Object& self ) {
		uf::stl::vector<uint8_t> cases;
		for ( size_t i = 0; i < CASES; ++i ) if ( !uf::io::linksOf( self, ::outputOf( i ) ).empty() ) cases.emplace_back( (uint8_t) i );
		return cases;
	}

	void changed( uf::Entity& entity, const uf::property::Property& ) {}
	static uf::StaticInitialization caseProperties( []{ uf::property::bind<ext::CaseBehavior::Metadata>( ::changed ); } );
}

int32_t ext::CaseBehavior::match( const Metadata& m, const uf::stl::string& value ) {
	const auto said = uf::string::lowercase( value );
	for ( size_t i = 0; i < std::min( m.cases.size(), CASES ); ++i ) if ( !m.cases[i].empty() && uf::string::lowercase( m.cases[i] ) == said ) return (int32_t) i;
	return -1;
}
// Source's PickRandomShuffle: a batch of every case it has outputs of, none picked twice in it, nor the last of a batch first in the next
int32_t ext::CaseBehavior::shuffle( Metadata& m, const uf::stl::vector<uint8_t>& cases, uint32_t random ) {
	auto& run = m.run;
	size_t count = run.shuffle.size();
	if ( count == 0 ) {
		run.shuffle = cases;
		count = run.shuffle.size();
		// (the one picked last is out of this pick: at the end, past what is picked from)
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

void ext::CaseBehavior::initialize( uf::Object& self ) {
	auto& m = this->getComponent<Metadata>();
	uf::description::load( self, m );
	UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( m );
	if ( m.cases.size() > CASES ) m.cases.resize( CASES );
	uf::io::attach( self );

	const auto in = [&]( const char* name, Kind kind, const char* description, uf::io::Handler handler ) { uf::io::declare( self, uf::io::Input{ name, kind, description, handler } ); };
	in( "InValue", Kind::STRING, "the OnCase of the case it is (any case), else OnDefault with it", []( uf::Entity& e, const uf::io::Message& msg ) {
		const int32_t i = match( e.getComponent<Metadata>(), msg.parameter.text );
		if ( i >= 0 ) uf::io::fire( e, ::outputOf( i ), {}, msg.activator );
		else uf::io::fire( e, "OnDefault", msg.parameter, msg.activator );
	} );
	in( "PickRandom", Kind::NONE, "the OnCase of one it has outputs of, at random", []( uf::Entity& e, const uf::io::Message& msg ) {
		const auto cases = ::linked( e.as<uf::Object>() );
		if ( !cases.empty() ) uf::io::fire( e, ::outputOf( cases[(size_t) std::rand() % cases.size()] ), {}, msg.activator );
	} );
	in( "PickRandomShuffle", Kind::NONE, "as PickRandom, none again until each has been", []( uf::Entity& e, const uf::io::Message& msg ) {
		const int32_t i = shuffle( e.getComponent<Metadata>(), ::linked( e.as<uf::Object>() ), (uint32_t) std::rand() );
		if ( i >= 0 ) uf::io::fire( e, ::outputOf( i ), {}, msg.activator );
	} );
	for ( size_t i = 0; i < CASES; ++i ) uf::io::declare( self, uf::io::Output{ ::outputOf( i ), Kind::NONE, FMT_FORMAT( "the value is its case {}, or it is picked", i + 1 ) } );
	uf::io::declare( self, uf::io::Output{ "OnDefault", Kind::STRING, "the value is none of its cases (it is said)" } );
}
void ext::CaseBehavior::tick( uf::Object& self ) {}
void ext::CaseBehavior::render( uf::Object& self ) {}
void ext::CaseBehavior::destroy( uf::Object& self ) {}
#undef this

const uf::property::Table& ext::CaseBehavior::Metadata::properties() {
	using Self = ext::CaseBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "case", {
		UF_PROPERTY( cases, "case.cases", "values for OnCase01-16 (\"\" = none)" ),
	} );
	return table;
}
// what a record keeps: a shuffle's rest and its last pick
void ext::CaseBehavior::Metadata::pack( uf::Object& self, uf::record::Writer& writer ) {
	if ( run.last < 0 && run.shuffle.empty() ) return;
	writer.u8( 1 );
	writer.zigzag( run.last );
	writer.varint( run.shuffle.size() );
	for ( auto i : run.shuffle ) writer.u8( i );
}
void ext::CaseBehavior::Metadata::unpack( uf::Object& self, uf::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const int32_t last = (int32_t) reader.zigzag();
	uf::stl::vector<uint8_t> left( std::min<uint64_t>( reader.varint(), CASES ) );
	for ( auto& i : left ) i = reader.u8();
	if ( !reader.ok() ) return;
	run.last = last;
	run.shuffle = std::move( left );
}
