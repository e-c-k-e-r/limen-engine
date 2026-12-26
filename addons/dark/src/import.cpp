#if LIMEN_USE_LGS
// a Dark import's own settings (`graph.dark.*`), registered with the engine's graphs (limen/engine/graph/importer.h)
#include <limen/ext/lgs/import.h>
#include <limen/engine/graph/importer.h>
#include <limen/utils/init/init.h>

const limen::property::Table& ext::lgs::Import::properties() {
	using Self = ext::lgs::Import;
	static const auto table = limen::property::table<Self>( "dark import", {
		LIMEN_PROPERTY( idle, "dark.creatures.idle", "creatures stand in their idle pose" ),
	} );
	return table;
}
namespace {
	static limen::init::Registration importSettings( []{ limen::graph::registerImporterSettings<ext::lgs::Import>(); }, []{ limen::graph::unregisterImporterSettings<ext::lgs::Import>(); } );
}
#endif
