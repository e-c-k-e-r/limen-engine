#include <uf/ext/lucid/lucid.h>
#include <uf/ext/json/json.h>
#include <uf/utils/hook/hook.h>
#if UF_USE_LUCID
#include <lucid/lucid.h>
#endif

bool ext::lucid::linked = false;

bool ext::lucid::initialize( const uf::stl::string& name ) {
#if UF_USE_LUCID
	linked = lucid_init( name.c_str() ) == 0;
	if ( linked ) lucid_on_exit( [] { uf::hooks.call( "system:Quit" ); } );
#endif
	return linked;
}

void ext::lucid::tick() {
#if UF_USE_LUCID
	if ( linked ) lucid_poll();
#endif
}

bool ext::lucid::read( uf::stl::string& line ) {
#if UF_USE_LUCID
	static char buffer[8192];
	while ( linked && lucid_console_read( buffer, sizeof( buffer ) ) ) {
		if ( !buffer[0] ) continue;
		line = buffer;
		return true;
	}
#endif
	return false;
}

void ext::lucid::write( const uf::stl::string& text ) {
#if UF_USE_LUCID
	if ( linked ) lucid_console_write( text.data(), text.size() );
#endif
}
