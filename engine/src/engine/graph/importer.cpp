// importers' own settings, registered by the importers (limen/engine/graph/importer.h)
#include <limen/engine/graph/importer.h>

#include <algorithm>

namespace {
	limen::stl::vector<limen::graph::ImporterSettings>& registry() { static limen::stl::vector<limen::graph::ImporterSettings> list; return list; }
}

void limen::graph::registerImporterSettings( const ImporterSettings& settings ) {
	::registry().emplace_back( settings );
	limen::property::Binding binding;
	binding.table = settings.table;
	binding.of = settings.of;
	binding.upgrade = settings.upgrade;
	binding.recorded = false; // (they shape the model: a record of the running instance leaves them out, as the engine's own)
	limen::property::bind( binding );
}
bool limen::graph::unregisterImporterSettings( const limen::property::Table* table ) {
	auto& list = ::registry();
	const size_t before = list.size();
	list.erase( std::remove_if( list.begin(), list.end(), [&]( const ImporterSettings& settings ){ return settings.table == table; } ), list.end() );
	limen::property::unbind( table );
	return list.size() != before;
}
const limen::stl::vector<limen::graph::ImporterSettings>& limen::graph::registeredImporterSettings() { return ::registry(); }
bool limen::graph::isImporterTable( const limen::property::Table* table ) {
	if ( table == &limen::graph::importerTable() ) return true;
	for ( const auto& settings : ::registry() ) if ( settings.table == table ) return true;
	return false;
}
