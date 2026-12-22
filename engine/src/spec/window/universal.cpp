#if UF_ENV_WINDOWS
	#include <uf/spec/windows.h> // (Win32's: windows.h, its clashing macros undone)
#endif
#include <uf/spec/window/window.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h>

#include <uf/utils/serialize/serializer.h>
#include <sstream>

bool spec::uni::Window::focused = false;

// each event to its own hook, of its own type
void spec::uni::Window::dispatchEvents() {
	while ( !this->m_events.empty() ) {
		auto& event = this->m_events.front();
		uf::hooks.call( event.name, event.payload );
		this->m_events.pop();
	}
}
void spec::uni::Window::pushEvent( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload ) {
	auto& event = this->m_events.emplace();
	event.name = name;
	event.payload.copy( payload ); // (an assignment copies only into one made already)
}

#include <uf/engine/ext.h>

spec::uni::Window* spec::uni::Window::live = nullptr;

spec::uni::Window::Window() {
	live = this;
}
spec::uni::Window::~Window() {
	if ( live == this ) live = nullptr;
}

bool spec::uni::Window::isKeyPressed( const uf::stl::string& key ) {
	if ( live ) return live->isKeyPressed_v( key );
	return false;
}
pod::Vector2ui spec::uni::Window::getResolution() {
	// no window alive yet; the client only asks before creating one when the config has no size
	if ( live ) return live->getResolution_v();
	return { 0, 0 };
}

spec::uni::Window* spec::uni::Window::get() {
	return live;
}

spec::uni::Window* spec::uni::Window::create_instance( const vector_t& size, const title_t& title ) {
	if ( uf::headless ) return new spec::null::Window( size, title );
#if UF_ENV_LINUX
	return new spec::x11::Window( size, title );
#elif UF_ENV_WINDOWS
	return new spec::win32::Window( size, title ); // win32 audited against the current uni::Window interface; first MSYS2 compile is still pending
#elif UF_ENV_DREAMCAST
	// (its keyboard is read here: the null window had none; not run yet, there is no Dreamcast/Flycast harness)
	auto* window = new spec::dreamcast::Window();
	window->create( size, title );
	return window;
#else
	return new spec::null::Window( size, title ); // no OS backend here; null is all there is
#endif
}
