#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/math/vector.h>

namespace limen {
	// the controllers, a device each: the pads by port (the Dreamcast's four, a PC's as its backend finds them), then the VR hands
	// a backend (spec::controller, ext::openvr) writes them; the binds (limen::inputs), the Gui and the player read them
	namespace controller {
		enum Kind : uint8_t { PAD, LEFT_HAND, RIGHT_HAND, KINDS };
		constexpr size_t PORTS = 4;

		// what a pad's buttons are called for prompts: A/B/X/Y (Xbox's, the Dreamcast's with L/R its triggers), PlayStation's symbols
		enum Labels : uint8_t { XBOX, DREAMCAST, PLAYSTATION };

		// a pad's buttons by where they are, a hand's by name: bits of pod::Controller's `buttons` (down) and `has`
		namespace button {
			enum : uint32_t {
				SOUTH = 1u << 0, EAST = 1u << 1, WEST = 1u << 2, NORTH = 1u << 3,
				LEFT_SHOULDER = 1u << 4, RIGHT_SHOULDER = 1u << 5,
				LEFT_STICK = 1u << 6, RIGHT_STICK = 1u << 7, // (clicks)
				START = 1u << 8, BACK = 1u << 9,
				UP = 1u << 10, DOWN = 1u << 11, LEFT = 1u << 12, RIGHT = 1u << 13, // the D-pad
				C = 1u << 14, Z = 1u << 15, D = 1u << 16, // a Dreamcast pad's extras, when it has them
				UP2 = 1u << 17, DOWN2 = 1u << 18, LEFT2 = 1u << 19, RIGHT2 = 1u << 20, // its second D-pad
				A = 1u << 21, B = 1u << 22, STICK = 1u << 23, TRIGGER = 1u << 24, GRIP = 1u << 25, TRACKPAD = 1u << 26, SYSTEM = 1u << 27, // a hand's (the stick's, trigger's, grip's and trackpad's: clicks)
			};
		}
		// a pad's and a hand's axes: indices into pod::Controller's `axes`, bits (1 << axis) of its `analogs`; triggers 0 to 1, sticks -1 to 1 (+y up)
		namespace axis {
			enum : uint8_t {
				LEFT_TRIGGER, RIGHT_TRIGGER, LEFT_STICK_X, LEFT_STICK_Y, RIGHT_STICK_X, RIGHT_STICK_Y,
				TRIGGER, GRIP, STICK_X, STICK_Y, TRACKPAD_X, TRACKPAD_Y,
				COUNT,
			};
		}
	}
}

namespace pod {
	// a controller: what it is (its backend's, as it connects) and its state (each poll)
	struct LIMEN_API Controller {
		uint8_t kind = limen::controller::PAD;
		uint8_t port = 0; // a pad's (the Dreamcast's A to D: 0 to 3)
		uint8_t labels = limen::controller::XBOX;
		bool connected = false;
		uint32_t has = 0; // the buttons it has (limen::controller::button)
		uint32_t analogs = 0; // the axes it has (1 << limen::controller::axis)
		uint32_t buttons = 0; // down
		float axes[limen::controller::axis::COUNT] = {};
		char name[32] = {}; // what it calls itself (a BlueRetro adapter says "Dreamcast Controller" too: nothing is decided by it)
		char set[16] = {}; // the binding set its backend chose for it (input.sets.<set>; input.pad.set over it)
	};
	// what a bind names on a device: a button, an axis (down past half), or a stick (its two axes from `axis`, its button its click)
	struct LIMEN_API Control {
		const char* name = "";
		uint32_t button = 0;
		int8_t axis = -1;
		uint8_t axes = 0;
	};
}

namespace limen {
	namespace controller {
		// every device, connected or not: the pads by port, then the left hand and the right
		limen::stl::vector<pod::Controller>& LIMEN_API list();
		pod::Controller& LIMEN_API at( Kind kind, size_t port = 0 );
		const pod::Controller* LIMEN_API first( Kind kind = PAD ); // the first connected (NULL: none)
		void LIMEN_API disconnect( pod::Controller& ); // only its kind and port kept

		const char* LIMEN_API name( Kind ); // a bind's first part: pad, left_hand, right_hand
		// the controls a device of a kind has; one by its name (any case)
		const limen::stl::vector<pod::Control>& LIMEN_API controls( Kind );
		const pod::Control* LIMEN_API find( Kind, const limen::stl::string& name );
		// a bind's name (pad.south, right_hand.a; any case): its device's kind and its control
		bool LIMEN_API parse( const limen::stl::string& name, Kind& kind, const pod::Control*& control );

		bool LIMEN_API has( const pod::Controller&, const pod::Control& );
		bool LIMEN_API down( const pod::Controller&, const pod::Control& ); // its button, or its axis past half
		bool LIMEN_API down( Kind, uint32_t buttons ); // one of them on any connected device of the kind
		float LIMEN_API value( const pod::Controller&, const pod::Control& ); // its axis, else its button's 0 or 1
		pod::Vector2f LIMEN_API stick( const pod::Controller&, const pod::Control& );
		const char* LIMEN_API label( const pod::Controller&, const pod::Control& ); // what it is called on that device
	}
}
