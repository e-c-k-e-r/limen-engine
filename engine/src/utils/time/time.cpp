#include <uf/utils/time/time.h> // time(r)

namespace {
	pod::Time<> zero = spec::time::getTime(); 	// Program epoch, used for getting time deltas (without pod::Timer)
}
// extern UF_API pod::Timer<> clock; 				// System timer, used for getting time deltas

pod::Timer<> uf::time::clock;
size_t uf::time::frame = 0;
double uf::time::current = 0;
double uf::time::previous = 0;
float uf::time::delta = 0;
float uf::time::clamp = 0;
double uf::time::simulation::current = 0;
double uf::time::simulation::previous = 0;
float uf::time::simulation::delta = 0;
bool uf::time::simulation::paused = false;
uint32_t uf::time::simulation::steps = 0;