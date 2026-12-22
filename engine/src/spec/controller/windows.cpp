#include <limen/spec/controller/controller.h>

#ifdef LIMEN_ENV_WINDOWS
// no pads polled yet: the console's `controller` makes them (the harness), ext::openvr the hands
void spec::win32::controller::initialize() {}
void spec::win32::controller::tick() {}
void spec::win32::controller::terminate() {}
#endif
