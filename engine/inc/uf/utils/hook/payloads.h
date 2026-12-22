#pragma once

#include <uf/config.h>

#include <uf/utils/memory/string.h>
#include <uf/utils/math/vector.h>

#include <cmath>

namespace uf { namespace property { struct Table; } }

// engine-wide hook payloads, each described by its property table: what scripts and the console see of it
namespace pod {
	namespace payloads {
		// menu:Open: a menu by name, and what its description is given over its file, typed by the menus that read it
		struct UF_API menuOpen {
			uf::stl::string name = "";
			struct {
				struct { uf::stl::string name, text; float speed = NAN; } dialogue; // a line said: who says it, what, seconds a character (NaN: its own)
				struct { uf::stl::string tab; } play; // the play menu's tab it opens on ("": New Game)
			} metadata;
			static const uf::property::Table& properties();
		};
		// game:Scene.Load: the scene loaded next, and the map its graph loads (a template's: a model, or a file that names one and says more)
		struct UF_API sceneLoad {
			uf::stl::string scene = "";
			uf::stl::string map = "";
			static const uf::property::Table& properties();
		};
		// llm:VALL-E.synthesize: a line spoken; `speaker` keeps a voice per name, `callback` a sound:Emit hook given it as its waveform, `play` plays it at once
		struct UF_API speech {
			uf::stl::string text = "";
			uf::stl::string speaker = "";
			uf::stl::string callback = "";
			bool play = false;
			static const uf::property::Table& properties();
		};

		// VR:Input.Digital: a button action changed
		struct UF_API vrInputDigital {
			uf::stl::string name = "", hand = "", action = ""; // its action, left or right, its action's path
			float deltaTime = 0;
			bool state = false;
			static const uf::property::Table& properties();
		};
		// VR:Input.Analog: a stick, pad or trigger moved
		struct UF_API vrInputAnalog {
			uf::stl::string name = "", hand = "", action = "";
			float deltaTime = 0;
			struct { pod::Vector3f position{}, delta{}; } analog;
			static const uf::property::Table& properties();
		};
		// VR:Model.Loaded: a render model by name
		struct UF_API vrModelLoaded {
			uf::stl::string name = "";
			static const uf::property::Table& properties();
		};
		// VR:Haptics.<action>: a vibration
		struct UF_API vrHaptics {
			float delay = 0, duration = 0, frequency = 0, amplitude = 0;
			static const uf::property::Table& properties();
		};
	}
}
