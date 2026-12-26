// schema sounds from a graph's `sound.schemas`, Dark's schema database: `schema:name`, or `tags:Event StateChange, ...` for the best match
// as the game's tag database picks: every schema tag must be in the query with its value or a generic one, untagged schemas never match, ties go by name
#include <limen/engine/sound/sound.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cstdlib>

const limen::property::Table& limen::sound::Schema::properties() {
	using Self = limen::sound::Schema;
	static const auto table = limen::property::table<Self>( "schema", {
		LIMEN_PROPERTY( name, "name", "name" ),
		LIMEN_PROPERTY( tags, "tags", "tags, each [ key, value ]" ),
		LIMEN_PROPERTY( waves, "waves", "its waves, one played" ).file(),
		LIMEN_PROPERTY( volume, "volume", "volume" ),
		LIMEN_PROPERTY( radius, "radius", "heard to, metres" ),
		LIMEN_PROPERTY( once, "once", "played once (else looped)" ),
	} );
	return table;
}
const limen::property::Table& limen::sound::SurfaceSound::properties() {
	using Self = limen::sound::SurfaceSound;
	static const auto table = limen::property::table<Self>( "surface sound", {
		LIMEN_PROPERTY( waves, "waves", "its waves, one played" ).file(),
		LIMEN_PROPERTY( volume, "volume", "volume, between" ),
		LIMEN_PROPERTY( pitch, "pitch", "pitch, between" ),
	} );
	return table;
}
const limen::property::Table& limen::sound::GraphSounds::properties() {
	using Self = limen::sound::GraphSounds;
	static const auto table = limen::property::table<Self>( "sounds", {
		LIMEN_PROPERTY( schemas, "sound.schemas", "sounds by name and tags" ),
		LIMEN_PROPERTY( surfaces, "sound.surfaces", "sounds by surface, by event" ),
	} );
	return table;
}
limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> limen::sound::tagsOf( const limen::stl::string& text ) {
	limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> tags;
	for ( auto part : limen::string::split( text, "," ) ) {
		part = limen::string::lowercase( limen::string::trim( part ) );
		if ( part.empty() ) continue;
		const auto space = part.find_first_of( " \t" );
		if ( space == limen::stl::string::npos ) tags.emplace_back( part, "" );
		else tags.emplace_back( part.substr( 0, space ), limen::string::trim( part.substr( space + 1 ) ) );
	}
	return tags;
}

namespace {
	// path only: read from the graph's layers
	static limen::init::Registration graphSounds( []{ limen::property::bind( { &limen::sound::GraphSounds::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ); } );

	using Schema = limen::sound::Schema;
	using Tags = limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>>;

	const std::pair<limen::stl::string, limen::stl::string>* find( const Tags& tags, const limen::stl::string& key ) {
		for ( const auto& tag : tags ) if ( tag.first == key ) return &tag;
		return nullptr;
	}
	// a schema's value matches a query's: the same, one of its `a|b`, a number in its `[a-b]` (Dark's integer tags), or the schema's key alone
	bool matches( const limen::stl::string& schema, const limen::stl::string& query ) {
		if ( schema.empty() || schema == query ) return true;
		if ( schema.size() > 2 && schema.front() == '[' && schema.back() == ']' && !query.empty() ) {
			const auto dash = schema.find( '-', 2 ); // (after a leading minus)
			if ( dash == limen::stl::string::npos ) return false;
			char* end = nullptr;
			const long at = std::strtol( query.c_str(), &end, 10 );
			if ( !end || *end ) return false;
			return std::atol( schema.substr( 1, dash - 1 ).c_str() ) <= at && at <= std::atol( schema.substr( dash + 1, schema.size() - dash - 2 ).c_str() );
		}
		for ( const auto& piece : limen::string::split( schema, "|" ) ) if ( limen::string::trim( piece ) == query ) return true;
		return false;
	}
	// the nearest instance's schemas above the entity, cached on its root, re-read on reimport
	const limen::stl::vector<Schema>* schemasOf( limen::Entity* at ) {
		for ( limen::Entity* owner = at; owner; owner = owner->hasParent() ? &owner->getParent() : nullptr ) {
			if ( !owner->hasComponent<limen::graph::Instance>() ) continue;
			auto& cached = owner->getComponent<limen::sound::Schemas>();
			const auto& imported = limen::graph::modelOf( *owner ).imported;
			if ( cached.from != imported || ( !cached.from && cached.list.empty() ) ) {
				limen::sound::GraphSounds sounds;
				limen::description::load( limen::graph::layersOf( *owner ), limen::sound::GraphSounds::properties(), &sounds );
				cached.list = std::move( sounds.schemas );
				cached.from = imported;
			}
			if ( !cached.list.empty() ) return &cached.list;
		}
		return nullptr;
	}
	bool resolved( const Schema& schema, limen::sound::Resolved& out ) {
		out.name = schema.name;
		out.waves = schema.waves;
		out.volume = { schema.volume, schema.volume };
		if ( schema.radius > 0.0f ) out.radius = schema.radius;
		out.loop = schema.once ? 0 : 1;
		return !out.waves.empty();
	}

	bool byName( const limen::stl::string& ref, limen::Entity* at, limen::sound::Resolved& out ) {
		const auto* list = ::schemasOf( at );
		const auto* found = list ? limen::sound::schemaNamed( *list, ref ) : nullptr;
		return found && ::resolved( *found, out );
	}
	bool byTags( const limen::stl::string& ref, limen::Entity* at, limen::sound::Resolved& out ) {
		const auto* list = ::schemasOf( at );
		const auto* found = list ? limen::sound::schemaTagged( *list, ref ) : nullptr;
		return found && ::resolved( *found, out );
	}
}
const limen::sound::Schema* limen::sound::schemaNamed( const limen::stl::vector<Schema>& list, const limen::stl::string& ref ) {
	const auto name = limen::string::lowercase( limen::string::trim( ref ) );
	for ( const auto& schema : list ) if ( schema.name == name ) return &schema;
	return nullptr;
}
const limen::sound::Schema* limen::sound::schemaTagged( const limen::stl::vector<Schema>& list, const limen::stl::string& ref ) {
	const auto query = limen::sound::tagsOf( ref );
	const bool event = ::find( query, "event" ) != nullptr;
	const Schema* best = nullptr;
	int bestScore = -1;
	for ( const auto& schema : list ) {
		if ( schema.tags.empty() || ( event && !::find( schema.tags, "event" ) ) ) continue;
		int score = 0;
		bool valid = true;
		for ( const auto& [ key, value ] : schema.tags ) {
			const auto* asked = ::find( query, key );
			if ( !asked ) { valid = false; break; }
			if ( ::matches( value, asked->second ) ) score += 10;
			else if ( ::matches( value, "gen" ) || ::matches( value, "generic" ) ) score += 5;
			else { valid = false; break; }
		}
		if ( valid && ( score > bestScore || ( score == bestScore && best && schema.name < best->name ) ) ) { best = &schema; bestScore = score; }
	}
	return best;
}
namespace {
	static limen::init::Registration schemaSounds( []{
		limen::sound::resolver( "schema", &::byName );
		limen::sound::resolver( "tags", &::byTags );
	} );
}
