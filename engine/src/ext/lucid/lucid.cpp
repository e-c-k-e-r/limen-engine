#include <limen/ext/lucid/lucid.h>
#include <limen/ext/json/json.h>
#include <limen/utils/hook/hook.h>
#if LIMEN_USE_LUCID
#include <lucid/lucid.h>
#endif

bool ext::lucid::linked = false;

bool ext::lucid::initialize( const limen::stl::string& name ) {
#if LIMEN_USE_LUCID
	linked = lucid_init( name.c_str() ) == 0;
	if ( linked ) lucid_on_exit( [] { limen::hook::call( "system:Quit" ); } );
#endif
	return linked;
}

void ext::lucid::tick() {
#if LIMEN_USE_LUCID
	if ( linked ) lucid_poll();
#endif
}

bool ext::lucid::read( limen::stl::string& line ) {
#if LIMEN_USE_LUCID
	static char buffer[8192];
	while ( linked && lucid_console_read( buffer, sizeof( buffer ) ) ) {
		if ( !buffer[0] ) continue;
		line = buffer;
		return true;
	}
#endif
	return false;
}

void ext::lucid::write( const limen::stl::string& text ) {
#if LIMEN_USE_LUCID
	if ( linked ) lucid_console_write( text.data(), text.size() );
#endif
}
