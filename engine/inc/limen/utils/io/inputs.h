#pragma once

#include <limen/config.h>
#include <limen/utils/string/string.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/vector.h>

#define LIMEN_INPUT_USE_ENUM_MOUSE 1

namespace pod {
	// a binding set (input.sets.<name>): a pad's binds (pad.south: its command line), what each stick does (move: left_stick), and the sticks' dead middle (0 to 1)
	struct LIMEN_API BindingSet {
		limen::stl::string name;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> binds;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> sticks;
		float deadzone = 0;
	};
}

namespace limen {
	namespace inputs {
		#if LIMEN_WINDOW_KEYCODE_STRINGS
			typedef uint_fast8_t key_t;
			#define LIMEN_KEY(x) __LINE__
		#else
			typedef const char* key_t;
			#define LIMEN_KEY(x) x
		#endif

		typedef bool state_t;
		typedef float analog_t;
		typedef pod::Vector2t<analog_t> analog2_t;

		namespace kbm {
			namespace enums {
				constexpr key_t LShift = LIMEN_KEY("LShift");
				constexpr key_t RShift = LIMEN_KEY("RShift");

				constexpr key_t LControl = LIMEN_KEY("LControl");
				constexpr key_t RControl = LIMEN_KEY("RControl");

				constexpr key_t LAlt = LIMEN_KEY("LAlt");
				constexpr key_t RAlt = LIMEN_KEY("RAlt");

				constexpr key_t LSystem = LIMEN_KEY("LSystem");
				constexpr key_t RSystem = LIMEN_KEY("RSystem");

				constexpr key_t Menu = LIMEN_KEY("Menu");
				constexpr key_t SemiColon = LIMEN_KEY("SemiColon");
				constexpr key_t Slash = LIMEN_KEY("Slash");
				constexpr key_t Equal = LIMEN_KEY("Equal");
				constexpr key_t Dash = LIMEN_KEY("Dash");
				constexpr key_t LBracket = LIMEN_KEY("LBracket");
				constexpr key_t RBracket = LIMEN_KEY("RBracket");
				constexpr key_t Comma = LIMEN_KEY("Comma");
				constexpr key_t Period = LIMEN_KEY("Period");
				constexpr key_t Quote = LIMEN_KEY("Quote");
				constexpr key_t BackSlash = LIMEN_KEY("BackSlash");
				constexpr key_t Tilde = LIMEN_KEY("Tilde");
				constexpr key_t Escape = LIMEN_KEY("Escape");
				constexpr key_t Space = LIMEN_KEY("Space");
				constexpr key_t Enter = LIMEN_KEY("Enter");
				constexpr key_t BackSpace = LIMEN_KEY("BackSpace");
				constexpr key_t Tab = LIMEN_KEY("Tab");
				constexpr key_t PageUp = LIMEN_KEY("PageUp");
				constexpr key_t PageDown = LIMEN_KEY("PageDown");
				constexpr key_t End = LIMEN_KEY("End");
				constexpr key_t Home = LIMEN_KEY("Home");
				constexpr key_t Insert = LIMEN_KEY("Insert");
				constexpr key_t Delete = LIMEN_KEY("Delete");
				constexpr key_t Add = LIMEN_KEY("Add");
				constexpr key_t Subtract = LIMEN_KEY("Subtract");
				constexpr key_t Multiply = LIMEN_KEY("Multiply");
				constexpr key_t Divide = LIMEN_KEY("Divide");
				constexpr key_t Pause = LIMEN_KEY("Pause");
				constexpr key_t F1 = LIMEN_KEY("F1");
				constexpr key_t F2 = LIMEN_KEY("F2");
				constexpr key_t F3 = LIMEN_KEY("F3");
				constexpr key_t F4 = LIMEN_KEY("F4");
				constexpr key_t F5 = LIMEN_KEY("F5");
				constexpr key_t F6 = LIMEN_KEY("F6");
				constexpr key_t F7 = LIMEN_KEY("F7");
				constexpr key_t F8 = LIMEN_KEY("F8");
				constexpr key_t F9 = LIMEN_KEY("F9");
				constexpr key_t F10 = LIMEN_KEY("F10");
				constexpr key_t F11 = LIMEN_KEY("F11");
				constexpr key_t F12 = LIMEN_KEY("F12");
				constexpr key_t F13 = LIMEN_KEY("F13");
				constexpr key_t F14 = LIMEN_KEY("F14");
				constexpr key_t F15 = LIMEN_KEY("F15");
				constexpr key_t Left = LIMEN_KEY("Left");
				constexpr key_t Right = LIMEN_KEY("Right");
				constexpr key_t Up = LIMEN_KEY("Up");
				constexpr key_t Down = LIMEN_KEY("Down");
				constexpr key_t Numpad0 = LIMEN_KEY("Numpad0");
				constexpr key_t Numpad1 = LIMEN_KEY("Numpad1");
				constexpr key_t Numpad2 = LIMEN_KEY("Numpad2");
				constexpr key_t Numpad3 = LIMEN_KEY("Numpad3");
				constexpr key_t Numpad4 = LIMEN_KEY("Numpad4");
				constexpr key_t Numpad5 = LIMEN_KEY("Numpad5");
				constexpr key_t Numpad6 = LIMEN_KEY("Numpad6");
				constexpr key_t Numpad7 = LIMEN_KEY("Numpad7");
				constexpr key_t Numpad8 = LIMEN_KEY("Numpad8");
				constexpr key_t Numpad9 = LIMEN_KEY("Numpad9");
				constexpr key_t Q = LIMEN_KEY("Q");
				constexpr key_t W = LIMEN_KEY("W");
				constexpr key_t E = LIMEN_KEY("E");
				constexpr key_t R = LIMEN_KEY("R");
				constexpr key_t T = LIMEN_KEY("T");
				constexpr key_t Y = LIMEN_KEY("Y");
				constexpr key_t U = LIMEN_KEY("U");
				constexpr key_t I = LIMEN_KEY("I");
				constexpr key_t O = LIMEN_KEY("O");
				constexpr key_t P = LIMEN_KEY("P");
				constexpr key_t A = LIMEN_KEY("A");
				constexpr key_t S = LIMEN_KEY("S");
				constexpr key_t D = LIMEN_KEY("D");
				constexpr key_t F = LIMEN_KEY("F");
				constexpr key_t G = LIMEN_KEY("G");
				constexpr key_t H = LIMEN_KEY("H");
				constexpr key_t J = LIMEN_KEY("J");
				constexpr key_t K = LIMEN_KEY("K");
				constexpr key_t L = LIMEN_KEY("L");
				constexpr key_t Z = LIMEN_KEY("Z");
				constexpr key_t X = LIMEN_KEY("X");
				constexpr key_t C = LIMEN_KEY("C");
				constexpr key_t V = LIMEN_KEY("V");
				constexpr key_t B = LIMEN_KEY("B");
				constexpr key_t N = LIMEN_KEY("N");
				constexpr key_t M = LIMEN_KEY("M");
				constexpr key_t Num1 = LIMEN_KEY("Num1");
				constexpr key_t Num2 = LIMEN_KEY("Num2");
				constexpr key_t Num3 = LIMEN_KEY("Num3");
				constexpr key_t Num4 = LIMEN_KEY("Num4");
				constexpr key_t Num5 = LIMEN_KEY("Num5");
				constexpr key_t Num6 = LIMEN_KEY("Num6");
				constexpr key_t Num7 = LIMEN_KEY("Num7");
				constexpr key_t Num8 = LIMEN_KEY("Num8");
				constexpr key_t Num9 = LIMEN_KEY("Num9");
				constexpr key_t Num0 = LIMEN_KEY("Num0");
				
				constexpr key_t Mouse = LIMEN_KEY("Mouse");
				constexpr key_t Mouse1 = LIMEN_KEY("Mouse1");
				constexpr key_t Mouse2 = LIMEN_KEY("Mouse2");
				constexpr key_t Mouse3 = LIMEN_KEY("Mouse3");
				constexpr key_t MouseWheel = LIMEN_KEY("MouseWheel");
			};
			namespace states {
				extern LIMEN_API state_t LShift;
				extern LIMEN_API state_t RShift;
				extern LIMEN_API state_t LAlt;
				extern LIMEN_API state_t RAlt;
				extern LIMEN_API state_t LControl;
				extern LIMEN_API state_t RControl;
				extern LIMEN_API state_t LSystem;
				extern LIMEN_API state_t RSystem;
				extern LIMEN_API state_t Menu;
				extern LIMEN_API state_t SemiColon;
				extern LIMEN_API state_t Slash;
				extern LIMEN_API state_t Equal;
				extern LIMEN_API state_t Dash;
				extern LIMEN_API state_t LBracket;
				extern LIMEN_API state_t RBracket;
				extern LIMEN_API state_t Comma;
				extern LIMEN_API state_t Period;
				extern LIMEN_API state_t Quote;
				extern LIMEN_API state_t BackSlash;
				extern LIMEN_API state_t Tilde;
				extern LIMEN_API state_t Escape;
				extern LIMEN_API state_t Space;
				extern LIMEN_API state_t Enter;
				extern LIMEN_API state_t BackSpace;
				extern LIMEN_API state_t Tab;
				extern LIMEN_API state_t PageUp;
				extern LIMEN_API state_t PageDown;
				extern LIMEN_API state_t End;
				extern LIMEN_API state_t Home;
				extern LIMEN_API state_t Insert;
				extern LIMEN_API state_t Delete;
				extern LIMEN_API state_t Add;
				extern LIMEN_API state_t Subtract;
				extern LIMEN_API state_t Multiply;
				extern LIMEN_API state_t Divide;
				extern LIMEN_API state_t Pause;
				extern LIMEN_API state_t F1;
				extern LIMEN_API state_t F2;
				extern LIMEN_API state_t F3;
				extern LIMEN_API state_t F4;
				extern LIMEN_API state_t F5;
				extern LIMEN_API state_t F6;
				extern LIMEN_API state_t F7;
				extern LIMEN_API state_t F8;
				extern LIMEN_API state_t F9;
				extern LIMEN_API state_t F10;
				extern LIMEN_API state_t F11;
				extern LIMEN_API state_t F12;
				extern LIMEN_API state_t F13;
				extern LIMEN_API state_t F14;
				extern LIMEN_API state_t F15;
				extern LIMEN_API state_t Left;
				extern LIMEN_API state_t Right;
				extern LIMEN_API state_t Up;
				extern LIMEN_API state_t Down;
				extern LIMEN_API state_t Numpad0;
				extern LIMEN_API state_t Numpad1;
				extern LIMEN_API state_t Numpad2;
				extern LIMEN_API state_t Numpad3;
				extern LIMEN_API state_t Numpad4;
				extern LIMEN_API state_t Numpad5;
				extern LIMEN_API state_t Numpad6;
				extern LIMEN_API state_t Numpad7;
				extern LIMEN_API state_t Numpad8;
				extern LIMEN_API state_t Numpad9;
				extern LIMEN_API state_t Q;
				extern LIMEN_API state_t W;
				extern LIMEN_API state_t E;
				extern LIMEN_API state_t R;
				extern LIMEN_API state_t T;
				extern LIMEN_API state_t Y;
				extern LIMEN_API state_t U;
				extern LIMEN_API state_t I;
				extern LIMEN_API state_t O;
				extern LIMEN_API state_t P;
				extern LIMEN_API state_t A;
				extern LIMEN_API state_t S;
				extern LIMEN_API state_t D;
				extern LIMEN_API state_t F;
				extern LIMEN_API state_t G;
				extern LIMEN_API state_t H;
				extern LIMEN_API state_t J;
				extern LIMEN_API state_t K;
				extern LIMEN_API state_t L;
				extern LIMEN_API state_t Z;
				extern LIMEN_API state_t X;
				extern LIMEN_API state_t C;
				extern LIMEN_API state_t V;
				extern LIMEN_API state_t B;
				extern LIMEN_API state_t N;
				extern LIMEN_API state_t M;
				extern LIMEN_API state_t Num1;
				extern LIMEN_API state_t Num2;
				extern LIMEN_API state_t Num3;
				extern LIMEN_API state_t Num4;
				extern LIMEN_API state_t Num5;
				extern LIMEN_API state_t Num6;
				extern LIMEN_API state_t Num7;
				extern LIMEN_API state_t Num8;
				extern LIMEN_API state_t Num9;
				extern LIMEN_API state_t Num0;
				
				extern LIMEN_API analog2_t Mouse;
				extern LIMEN_API state_t Mouse1;
				extern LIMEN_API state_t Mouse2;
				extern LIMEN_API state_t Mouse3;
				
				extern LIMEN_API analog_t MouseWheel;
			};
		}
		// a key's, the mouse's, or a controller's by its bind's name (pad.south: any pad's; pad.left_trigger, pad.left_stick: the pad's furthest)
		state_t LIMEN_API key( const limen::stl::string& );
		analog_t LIMEN_API analog( const limen::stl::string& );
		analog2_t LIMEN_API analog2( const limen::stl::string& );

		key_t LIMEN_API nameToEnum( limen::stl::string );

		// what was typed and pressed, a frame at a time, for whatever has the keyboard (the console, a text field)
		struct LIMEN_API Event {
			enum Type : uint8_t { TEXT, KEY } type = TEXT;
			limen::stl::string text; // TEXT: printable UTF-8; KEY: the key's name (Enter, BackSpace, Tilde, PageUp, ...)
			bool pressed = true; // KEY: false when released (a key held down repeats its press)
			bool repeat = false; // KEY: a press of a key that was already down (a toggle wants only the first)
			bool shift = false, ctrl = false, alt = false;
		};
		void LIMEN_API initialize(); // listens to window:Key and window:Text.Entered
		void LIMEN_API push( const Event& event );
		// once a frame, after the window's events: what came since the last is this frame's, and the keyboard and mouse read as released while something has focus
		void LIMEN_API frame();
		// the end of the frame: the keys hidden from it are as they were (the next poll, or a headless `key`, is not overwritten)
		void LIMEN_API endFrame();
		const limen::stl::vector<Event>& LIMEN_API events();
		void LIMEN_API focus( const void* owner, bool mouse = true ); // the mouse too, or only the keyboard (a text field that is clicked out of)
		void LIMEN_API release( const void* owner );
		const void* LIMEN_API focused();
		// binds (Source's): a key or a controller's button runs its command line when pressed (`;` between commands); a command that starts with `+` is an action, held while a key bound to it is
		// what the game reads is actions, not keys; the engine gives them from the settings (input.binds: the keys' and the hands', input.sets: the pads'), and frame() runs them
		// a key is named as the window names it (W, LShift, Mouse1), a controller's button by its device and itself (pad.south, pad.left_trigger, right_hand.a)
		// a pad binds by its binding set: input.pad.set's (`padSet`), else the one its backend chose for it as it connected (a Dreamcast pad by whether it has a second stick)
		void LIMEN_API bind( const limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>>& binds, const limen::stl::vector<pod::BindingSet>& sets = {}, const limen::stl::string& padSet = "" );
		bool LIMEN_API bindable( const limen::stl::string& key, limen::stl::string* canonical = NULL ); // a key's or button's name, any case
		state_t LIMEN_API action( const limen::stl::string& name );
		limen::stl::string LIMEN_API pressed(); // the key or button that went down this frame ("" none), as binds name it, even while something has focus
		// the binding set in use: the first connected pad's; none, input.pad.set's or the platform's (the Dreamcast's "dreamcast", else "standard")
		limen::stl::string LIMEN_API set();
		// what is bound as it was given (an empty line: unbound): the keys' and the hands', and the pad's of the set in use (pad.south)
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> LIMEN_API binds();
		// the setting a bind is kept under: input.binds.<key> (input.binds.right_hand.a), a pad's in the set in use's (input.sets.<set>.pad.south)
		limen::stl::string LIMEN_API setting( const limen::stl::string& name );
		// what a bind's key or button is called on the device in use, for prompts: pad.south "A" or "Cross", right_hand.a "Right A", a key its name
		limen::stl::string LIMEN_API label( const limen::stl::string& name );
		// the pads' sticks their sets give a role (move, look), past each set's dead middle, added (no longer than 1)
		analog2_t LIMEN_API stick( const limen::stl::string& role );
		// a mouse look for one frame, as a grabbed window's mouse gives it (the console's `mouse look`, headless)
		void LIMEN_API look( const analog2_t& );
		// the wheel turned for one frame, in notches (`mouse wheel`, headless)
		void LIMEN_API wheel( float notches );
		// a script holds the wheel this frame (the physics gun pushing and pulling what it holds): its binds (MWheelUp, MWheelDown) do not run
		extern LIMEN_API bool wheelTaken;
		// the cursor is over a Gui that is up (a menu, the paused game's): the wheel scrolls it, no bind (the binds the next frame runs read it)
		extern LIMEN_API bool wheelOver;
		// a frame's binds as they were read: the actions held (sorted) and the command lines their presses run; `framed` sees each (a demo records
		// it), and what it returns true for is the frame's instead (a demo playing its own back)
		struct BindsFrame { limen::stl::vector<limen::stl::string> held, run; };
		extern LIMEN_API bool (*framed)( BindsFrame& );
	}
}