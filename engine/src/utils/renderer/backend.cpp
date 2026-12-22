#include <uf/utils/renderer/backend.h>
#include <uf/utils/image/image.h>
#include <uf/utils/memory/vector.h>

namespace {
	uf::stl::vector<const uf::renderer::Backend*>& registered() {
		static uf::stl::vector<const uf::renderer::Backend*> backends;
		return backends;
	}
}

#if UF_ENV_DREAMCAST
uint32_t uf::renderer::settings::width = 640;
uint32_t uf::renderer::settings::height = 480;
#else
uint32_t uf::renderer::settings::width = 1280;
uint32_t uf::renderer::settings::height = 720;
#endif
uint8_t uf::renderer::settings::msaa = 1;
bool uf::renderer::settings::experimental::dedicatedThread = false;

bool uf::renderer::states::rebuild = false;
bool uf::renderer::states::resized = false;

const uf::renderer::Backend* uf::renderer::backend = NULL; // constant-initialized, so set before any backend registers
spec::uni::Window* uf::renderer::window = NULL;
size_t uf::renderer::initialBufferElements = 1024;

bool uf::renderer::select( const uf::stl::string& name ) {
	for ( auto* table : registered() ) if ( name == table->name ) { uf::renderer::backend = table; return true; }
	return false;
}
uf::stl::vector<uf::stl::string> uf::renderer::backends() {
	uf::stl::vector<uf::stl::string> names;
	for ( auto* table : registered() ) names.emplace_back( table->name );
	return names;
}
namespace {
	bool asked = false;
	uf::stl::string askedFor;
}
void uf::renderer::restart( const uf::stl::string& name ) { ::asked = true; ::askedFor = name; }
bool uf::renderer::restartAsked( uf::stl::string& name ) {
	if ( !::asked ) return false;
	::asked = false; name = ::askedFor; ::askedFor.clear();
	return true;
}
pod::Image uf::renderer::screenshot( Capture capture ) { return backend->screenshot( capture ); }
pod::Image uf::renderer::bakedLayer( BakeId id, uint32_t layer ) { return id && backend->bakedLayer ? backend->bakedLayer( id, layer ) : pod::Image(); }

bool uf::renderer::registerBackend( const Backend& table ) {
	registered().emplace_back( &table );
	if ( !uf::renderer::backend ) uf::renderer::backend = &table;
	return true;
}
