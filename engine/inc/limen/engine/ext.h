#include <limen/config.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/serialize/serializer.h>

namespace limen {
	extern bool LIMEN_API ready;
	extern bool LIMEN_API headless;
	extern limen::stl::vector<limen::stl::string> LIMEN_API arguments;

	extern limen::Serializer LIMEN_API config;
	extern float LIMEN_API frameLimiter;
	extern bool LIMEN_API paused;
	extern uint32_t LIMEN_API stepBudget;
	extern bool LIMEN_API socketRequested;
	extern limen::stl::string LIMEN_API socketPath;
	extern limen::stl::string LIMEN_API rendererRequested; // --renderer / LIMEN_RENDERER: the backend over engine.renderer

	extern void LIMEN_API load();
	extern void LIMEN_API load( ext::json::Value& );
	extern void LIMEN_API initialize();
	extern bool LIMEN_API running();
	extern void LIMEN_API tick();
	extern void LIMEN_API render();
	extern void LIMEN_API terminate();
}
