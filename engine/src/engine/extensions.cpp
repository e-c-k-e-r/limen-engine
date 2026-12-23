#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/addon/addon.h>

// perform unit tests
#include <limen/utils/tests/tests.h>

#include <cstdlib>

void LIMEN_API ext::load() {
	limen::addon::loadAll();
}
bool LIMEN_API ext::load( const limen::stl::string& name ) {
	return limen::addon::load( name );
}
bool LIMEN_API ext::reload( const limen::stl::string& name ) {
	return limen::addon::reload( name );
}
void LIMEN_API ext::initialize() {
	limen::addon::initialize();

	// tests run on demand (`test [filter]` over the console); LIMEN_UNIT_TESTS=1 runs them all at startup
	if ( const char* run = std::getenv( "LIMEN_UNIT_TESTS" ) ) if ( run[0] && run[0] != '0' ) limen::unit_test::execute();
}
void LIMEN_API ext::tick() {
	limen::addon::tick();
}
void LIMEN_API ext::render() {
	limen::addon::render();
}
void LIMEN_API ext::terminate() {
	limen::addon::terminate();
}
bool LIMEN_API ext::enable( const limen::stl::string& name ) {
	return limen::addon::enable( name );
}
bool LIMEN_API ext::disable( const limen::stl::string& name ) {
	return limen::addon::disable( name );
}
bool LIMEN_API ext::enabled( const limen::stl::string& name ) {
	return limen::addon::enabled( name );
}
bool LIMEN_API ext::unload( const limen::stl::string& name ) {
	return limen::addon::unload( name );
}
