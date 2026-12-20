// schema sounds (a graph's `sound.schemas`: Dark's schema database) for uf::sound: `schema:name`, and `tags:Event StateChange, ...` = the schema whose
// tags the query matches best (each of its tags in the query, its value the schema's or a generic one; untagged ones never match), as the game's tag
// database picks; ties go to the first by name
#include <uf/engine/sound/sound.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

const uf::property::Table& uf::sound::Schema::properties() {
	using Self = uf::sound::Schema;
	static const auto table = uf::property::table<Self>( "schema", {
		UF_PROPERTY( name, "name", "name" ),
		UF_PROPERTY( tags, "tags", "tags, each [ key, value ]" ),
		UF_PROPERTY( waves, "waves", "its waves, one played" ),
		UF_PROPERTY( volume, "volume", "volume" ),
		UF_PROPERTY( radius, "radius", "heard to, metres" ),
		UF_PROPERTY( once, "once", "played once (else looped)" ),
	} );
	return table;
}
const uf::property::Table& uf::sound::SurfaceSound::properties() {
	using Self = uf::sound::SurfaceSound;
	static const auto table = uf::property::table<Self>( "surface sound", {
		UF_PROPERTY( waves, "waves", "its waves, one played" ),
		UF_PROPERTY( volume, "volume", "volume, between" ),
		UF_PROPERTY( pitch, "pitch", "pitch, between" ),
	} );
	return table;
}
const uf::property::Table& uf::sound::GraphSounds::properties() {
	using Self = uf::sound::GraphSounds;
	static const auto table = uf::property::table<Self>( "sounds", {
		UF_PROPERTY( schemas, "sound.schemas", "sounds by name and tags" ),
		UF_PROPERTY( surfaces, "sound.surfaces", "sounds by surface, by event" ),
	} );
	return table;
}
uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> uf::sound::tagsOf( const uf::stl::string& text ) {
	uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> tags;
	for ( auto part : uf::string::split( text, "," ) ) {
		part = uf::string::lowercase( uf::string::trim( part ) );
		if ( part.empty() ) continue;
		const auto space = part.find_first_of( " \t" );
		if ( space == uf::stl::string::npos ) tags.emplace_back( part, "" );
		else tags.emplace_back( part.substr( 0, space ), uf::string::trim( part.substr( space + 1 ) ) );
	}
	return tags;
}

namespace {
	// (path only: read from the graph's layers)
	static uf::StaticInitialization graphSounds( []{ uf::property::bind( { &uf::sound::GraphSounds::properties(), []( uf::Entity& ) -> void* { return nullptr; } } ); } );

	using Schema = uf::sound::Schema;
	using Tags = uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>>;

	const std::pair<uf::stl::string, uf::stl::string>* find( const Tags& tags, const uf::stl::string& key ) {
		for ( const auto& tag : tags ) if ( tag.first == key ) return &tag;
		return nullptr;
	}
	// a schema's value matches a query's: the same, one of its `a|b`, or the schema's key alone
	bool matches( const uf::stl::string& schema, const uf::stl::string& query ) {
		if ( schema.empty() || schema == query ) return true;
		for ( const auto& piece : uf::string::split( schema, "|" ) ) if ( uf::string::trim( piece ) == query ) return true;
		return false;
	}
	// the nearest graph's schemas over the entity (re-read on reimport)
	const uf::stl::vector<Schema>* schemasOf( uf::Entity* at ) {
		for ( uf::Entity* owner = at; owner; owner = owner->hasParent() ? &owner->getParent() : nullptr ) {
			if ( !owner->hasComponent<pod::Graph>() ) continue;
			const auto& graph = owner->getComponent<pod::Graph>();
			auto& kept = owner->getComponent<uf::sound::Schemas>();
			const auto& imported = graph.model->imported;
			if ( kept.from != imported || ( !kept.from && kept.list.empty() ) ) {
				uf::sound::GraphSounds sounds;
				uf::description::load( uf::graph::layersOf( graph ), uf::sound::GraphSounds::properties(), &sounds );
				kept.list = std::move( sounds.schemas );
				kept.from = imported;
			}
			if ( !kept.list.empty() ) return &kept.list;
		}
		return nullptr;
	}
	bool resolved( const Schema& schema, uf::sound::Resolved& out ) {
		out.name = schema.name;
		out.waves = schema.waves;
		out.volume = { schema.volume, schema.volume };
		if ( schema.radius > 0.0f ) out.radius = schema.radius;
		out.loop = schema.once ? 0 : 1;
		return !out.waves.empty();
	}

	bool byName( const uf::stl::string& said, uf::Entity* at, uf::sound::Resolved& out ) {
		const auto* list = ::schemasOf( at );
		if ( !list ) return false;
		const auto name = uf::string::lowercase( uf::string::trim( said ) );
		for ( const auto& schema : *list ) if ( schema.name == name ) return ::resolved( schema, out );
		return false;
	}
	bool byTags( const uf::stl::string& said, uf::Entity* at, uf::sound::Resolved& out ) {
		const auto* list = ::schemasOf( at );
		if ( !list ) return false;
		const auto query = uf::sound::tagsOf( said );
		const bool event = ::find( query, "event" ) != nullptr;
		const Schema* best = nullptr;
		int bestScore = -1;
		for ( const auto& schema : *list ) {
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
		return best && ::resolved( *best, out );
	}
	static uf::StaticInitialization schemaSounds( []{
		uf::sound::resolver( "schema", &::byName );
		uf::sound::resolver( "tags", &::byTags );
	} );
}
