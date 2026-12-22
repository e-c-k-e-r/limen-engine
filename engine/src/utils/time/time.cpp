#include <limen/utils/time/time.h> // time(r)

namespace {
	pod::Time<> zero = spec::time::getTime(); 	// Program epoch, used for getting time deltas (without pod::Timer)
}
// extern LIMEN_API pod::Timer<> clock; 				// System timer, used for getting time deltas

pod::Timer<> limen::time::clock;
size_t limen::time::frame = 0;
double limen::time::current = 0;
double limen::time::previous = 0;
float limen::time::delta = 0;
float limen::time::clamp = 0;
double limen::time::simulation::current = 0;
double limen::time::simulation::previous = 0;
float limen::time::simulation::delta = 0;
bool limen::time::simulation::paused = false;
uint32_t limen::time::simulation::steps = 0;