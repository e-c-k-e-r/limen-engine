#include <limen/utils/renderer/backend.h>
#include <limen/utils/image/image.h>
#include <limen/utils/memory/vector.h>

namespace {
	limen::stl::vector<const limen::renderer::Backend*>& registered() {
		static limen::stl::vector<const limen::renderer::Backend*> backends;
		return backends;
	}
}

#if LIMEN_ENV_DREAMCAST
uint32_t limen::renderer::settings::width = 640;
uint32_t limen::renderer::settings::height = 480;
#else
uint32_t limen::renderer::settings::width = 1280;
uint32_t limen::renderer::settings::height = 720;
#endif
uint8_t limen::renderer::settings::msaa = 1;
limen::renderer::Display limen::renderer::settings::display;
bool limen::renderer::settings::experimental::dedicatedThread = false;

bool limen::renderer::states::rebuild = false;
bool limen::renderer::states::resized = false;

const limen::renderer::Backend* limen::renderer::backend = NULL; // constant-initialized, so set before any backend registers
spec::uni::Window* limen::renderer::window = NULL;
size_t limen::renderer::initialBufferElements = 1024;

bool limen::renderer::select( const limen::stl::string& name ) {
	for ( auto* table : registered() ) if ( name == table->name ) { limen::renderer::backend = table; return true; }
	return false;
}
limen::stl::vector<limen::stl::string> limen::renderer::backends() {
	limen::stl::vector<limen::stl::string> names;
	for ( auto* table : registered() ) names.emplace_back( table->name );
	return names;
}
namespace {
	bool asked = false;
	limen::stl::string askedFor;
}
void limen::renderer::restart( const limen::stl::string& name ) { ::asked = true; ::askedFor = name; }
bool limen::renderer::restartAsked( limen::stl::string& name ) {
	if ( !::asked ) return false;
	::asked = false; name = ::askedFor; ::askedFor.clear();
	return true;
}
pod::Image limen::renderer::screenshot( Capture capture ) { return backend->screenshot( capture ); }
pod::Image limen::renderer::bakedLayer( BakeId id, uint32_t layer ) { return id && backend->bakedLayer ? backend->bakedLayer( id, layer ) : pod::Image(); }

bool limen::renderer::registerBackend( const Backend& table ) {
	registered().emplace_back( &table );
	if ( !limen::renderer::backend ) limen::renderer::backend = &table;
	return true;
}
