#include <uf/spec/controller/controller.h>

#ifdef UF_ENV_LINUX
// no pads polled yet: the console's `controller` makes them (the harness), ext::openvr the hands
void spec::linux::controller::initialize() {}
void spec::linux::controller::tick() {}
void spec::linux::controller::terminate() {}
#endif
