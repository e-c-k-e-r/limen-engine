#include <limen/config.h>
#include <limen/ext/ext.h>

// perform unit tests
#include <limen/utils/tests/tests.h>

void EXT_API ext::initialize() {
	// tests run on demand (`test [filter]` over the console); LIMEN_UNIT_TESTS=1 runs them all at startup
	if ( const char* run = std::getenv( "LIMEN_UNIT_TESTS" ) ) if ( run[0] && run[0] != '0' ) limen::unit_test::execute();
}
void EXT_API ext::tick() {
	
}
void EXT_API ext::render() {
	
}
void EXT_API ext::terminate() {
	
}