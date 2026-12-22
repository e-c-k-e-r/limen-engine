#pragma once

#include <limen/config.h>

#include <limen/utils/memory/string.h>
#include <limen/utils/math/vector.h>

#include <cmath>

namespace limen { namespace property { struct Table; } }

// engine-wide hook payloads, each described by its property table: what scripts and the console see of it
namespace pod {
	namespace payloads {
		// menu:Open: a menu by name, and what its description is given over its file, typed by the menus that read it
		struct LIMEN_API menuOpen {
			limen::stl::string name = "";
			struct {
				struct { limen::stl::string name, text; float speed = NAN; } dialogue; // a line said: who says it, what, seconds a character (NaN: its own)
				struct { limen::stl::string tab; } play; // the play menu's tab it opens on ("": New Game)
			} metadata;
			static const limen::property::Table& properties();
		};
		// game:Scene.Load: the scene loaded next, and the map its graph loads (a template's: a model, or a file that names one and says more)
		struct LIMEN_API sceneLoad {
			limen::stl::string scene = "";
			limen::stl::string map = "";
			static const limen::property::Table& properties();
		};
		// llm:VALL-E.synthesize: a line spoken; `speaker` keeps a voice per name, `callback` a sound:Emit hook given it as its waveform, `play` plays it at once
		struct LIMEN_API speech {
			limen::stl::string text = "";
			limen::stl::string speaker = "";
			limen::stl::string callback = "";
			bool play = false;
			static const limen::property::Table& properties();
		};

		// VR:Input.Digital: a button action changed
		struct LIMEN_API vrInputDigital {
			limen::stl::string name = "", hand = "", action = ""; // its action, left or right, its action's path
			float deltaTime = 0;
			bool state = false;
			static const limen::property::Table& properties();
		};
		// VR:Input.Analog: a stick, pad or trigger moved
		struct LIMEN_API vrInputAnalog {
			limen::stl::string name = "", hand = "", action = "";
			float deltaTime = 0;
			struct { pod::Vector3f position{}, delta{}; } analog;
			static const limen::property::Table& properties();
		};
		// VR:Model.Loaded: a render model by name
		struct LIMEN_API vrModelLoaded {
			limen::stl::string name = "";
			static const limen::property::Table& properties();
		};
		// VR:Haptics.<action>: a vibration
		struct LIMEN_API vrHaptics {
			float delay = 0, duration = 0, frequency = 0, amplitude = 0;
			static const limen::property::Table& properties();
		};
	}
}
