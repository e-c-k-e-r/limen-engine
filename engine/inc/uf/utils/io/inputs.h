#pragma once

#include <uf/config.h>
#include <uf/utils/string/string.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/vector.h>

#define UF_INPUT_USE_ENUM_MOUSE 1

namespace pod {
	// a binding set (input.sets.<name>): a pad's binds (pad.south: its command line), what each stick does (move: left_stick), and the sticks' dead middle (0 to 1)
	struct UF_API BindingSet {
		uf::stl::string name;
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> binds;
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> sticks;
		float deadzone = 0;
	};
}

namespace uf {
	namespace inputs {
		#if UF_WINDOW_KEYCODE_STRINGS
			typedef uint_fast8_t key_t;
			#define UF_KEY(x) __LINE__
		#else
			typedef const char* key_t;
			#define UF_KEY(x) x
		#endif

		typedef bool state_t;
		typedef float analog_t;
		typedef pod::Vector2t<analog_t> analog2_t;

		namespace kbm {
			namespace enums {
				constexpr key_t LShift = UF_KEY("LShift");
				constexpr key_t RShift = UF_KEY("RShift");

				constexpr key_t LControl = UF_KEY("LControl");
				constexpr key_t RControl = UF_KEY("RControl");

				constexpr key_t LAlt = UF_KEY("LAlt");
				constexpr key_t RAlt = UF_KEY("RAlt");

				constexpr key_t LSystem = UF_KEY("LSystem");
				constexpr key_t RSystem = UF_KEY("RSystem");

				constexpr key_t Menu = UF_KEY("Menu");
				constexpr key_t SemiColon = UF_KEY("SemiColon");
				constexpr key_t Slash = UF_KEY("Slash");
				constexpr key_t Equal = UF_KEY("Equal");
				constexpr key_t Dash = UF_KEY("Dash");
				constexpr key_t LBracket = UF_KEY("LBracket");
				constexpr key_t RBracket = UF_KEY("RBracket");
				constexpr key_t Comma = UF_KEY("Comma");
				constexpr key_t Period = UF_KEY("Period");
				constexpr key_t Quote = UF_KEY("Quote");
				constexpr key_t BackSlash = UF_KEY("BackSlash");
				constexpr key_t Tilde = UF_KEY("Tilde");
				constexpr key_t Escape = UF_KEY("Escape");
				constexpr key_t Space = UF_KEY("Space");
				constexpr key_t Enter = UF_KEY("Enter");
				constexpr key_t BackSpace = UF_KEY("BackSpace");
				constexpr key_t Tab = UF_KEY("Tab");
				constexpr key_t PageUp = UF_KEY("PageUp");
				constexpr key_t PageDown = UF_KEY("PageDown");
				constexpr key_t End = UF_KEY("End");
				constexpr key_t Home = UF_KEY("Home");
				constexpr key_t Insert = UF_KEY("Insert");
				constexpr key_t Delete = UF_KEY("Delete");
				constexpr key_t Add = UF_KEY("Add");
				constexpr key_t Subtract = UF_KEY("Subtract");
				constexpr key_t Multiply = UF_KEY("Multiply");
				constexpr key_t Divide = UF_KEY("Divide");
				constexpr key_t Pause = UF_KEY("Pause");
				constexpr key_t F1 = UF_KEY("F1");
				constexpr key_t F2 = UF_KEY("F2");
				constexpr key_t F3 = UF_KEY("F3");
				constexpr key_t F4 = UF_KEY("F4");
				constexpr key_t F5 = UF_KEY("F5");
				constexpr key_t F6 = UF_KEY("F6");
				constexpr key_t F7 = UF_KEY("F7");
				constexpr key_t F8 = UF_KEY("F8");
				constexpr key_t F9 = UF_KEY("F9");
				constexpr key_t F10 = UF_KEY("F10");
				constexpr key_t F11 = UF_KEY("F11");
				constexpr key_t F12 = UF_KEY("F12");
				constexpr key_t F13 = UF_KEY("F13");
				constexpr key_t F14 = UF_KEY("F14");
				constexpr key_t F15 = UF_KEY("F15");
				constexpr key_t Left = UF_KEY("Left");
				constexpr key_t Right = UF_KEY("Right");
				constexpr key_t Up = UF_KEY("Up");
				constexpr key_t Down = UF_KEY("Down");
				constexpr key_t Numpad0 = UF_KEY("Numpad0");
				constexpr key_t Numpad1 = UF_KEY("Numpad1");
				constexpr key_t Numpad2 = UF_KEY("Numpad2");
				constexpr key_t Numpad3 = UF_KEY("Numpad3");
				constexpr key_t Numpad4 = UF_KEY("Numpad4");
				constexpr key_t Numpad5 = UF_KEY("Numpad5");
				constexpr key_t Numpad6 = UF_KEY("Numpad6");
				constexpr key_t Numpad7 = UF_KEY("Numpad7");
				constexpr key_t Numpad8 = UF_KEY("Numpad8");
				constexpr key_t Numpad9 = UF_KEY("Numpad9");
				constexpr key_t Q = UF_KEY("Q");
				constexpr key_t W = UF_KEY("W");
				constexpr key_t E = UF_KEY("E");
				constexpr key_t R = UF_KEY("R");
				constexpr key_t T = UF_KEY("T");
				constexpr key_t Y = UF_KEY("Y");
				constexpr key_t U = UF_KEY("U");
				constexpr key_t I = UF_KEY("I");
				constexpr key_t O = UF_KEY("O");
				constexpr key_t P = UF_KEY("P");
				constexpr key_t A = UF_KEY("A");
				constexpr key_t S = UF_KEY("S");
				constexpr key_t D = UF_KEY("D");
				constexpr key_t F = UF_KEY("F");
				constexpr key_t G = UF_KEY("G");
				constexpr key_t H = UF_KEY("H");
				constexpr key_t J = UF_KEY("J");
				constexpr key_t K = UF_KEY("K");
				constexpr key_t L = UF_KEY("L");
				constexpr key_t Z = UF_KEY("Z");
				constexpr key_t X = UF_KEY("X");
				constexpr key_t C = UF_KEY("C");
				constexpr key_t V = UF_KEY("V");
				constexpr key_t B = UF_KEY("B");
				constexpr key_t N = UF_KEY("N");
				constexpr key_t M = UF_KEY("M");
				constexpr key_t Num1 = UF_KEY("Num1");
				constexpr key_t Num2 = UF_KEY("Num2");
				constexpr key_t Num3 = UF_KEY("Num3");
				constexpr key_t Num4 = UF_KEY("Num4");
				constexpr key_t Num5 = UF_KEY("Num5");
				constexpr key_t Num6 = UF_KEY("Num6");
				constexpr key_t Num7 = UF_KEY("Num7");
				constexpr key_t Num8 = UF_KEY("Num8");
				constexpr key_t Num9 = UF_KEY("Num9");
				constexpr key_t Num0 = UF_KEY("Num0");
				
				constexpr key_t Mouse = UF_KEY("Mouse");
				constexpr key_t Mouse1 = UF_KEY("Mouse1");
				constexpr key_t Mouse2 = UF_KEY("Mouse2");
				constexpr key_t Mouse3 = UF_KEY("Mouse3");
				constexpr key_t MouseWheel = UF_KEY("MouseWheel");
			};
			namespace states {
				extern UF_API state_t LShift;
				extern UF_API state_t RShift;
				extern UF_API state_t LAlt;
				extern UF_API state_t RAlt;
				extern UF_API state_t LControl;
				extern UF_API state_t RControl;
				extern UF_API state_t LSystem;
				extern UF_API state_t RSystem;
				extern UF_API state_t Menu;
				extern UF_API state_t SemiColon;
				extern UF_API state_t Slash;
				extern UF_API state_t Equal;
				extern UF_API state_t Dash;
				extern UF_API state_t LBracket;
				extern UF_API state_t RBracket;
				extern UF_API state_t Comma;
				extern UF_API state_t Period;
				extern UF_API state_t Quote;
				extern UF_API state_t BackSlash;
				extern UF_API state_t Tilde;
				extern UF_API state_t Escape;
				extern UF_API state_t Space;
				extern UF_API state_t Enter;
				extern UF_API state_t BackSpace;
				extern UF_API state_t Tab;
				extern UF_API state_t PageUp;
				extern UF_API state_t PageDown;
				extern UF_API state_t End;
				extern UF_API state_t Home;
				extern UF_API state_t Insert;
				extern UF_API state_t Delete;
				extern UF_API state_t Add;
				extern UF_API state_t Subtract;
				extern UF_API state_t Multiply;
				extern UF_API state_t Divide;
				extern UF_API state_t Pause;
				extern UF_API state_t F1;
				extern UF_API state_t F2;
				extern UF_API state_t F3;
				extern UF_API state_t F4;
				extern UF_API state_t F5;
				extern UF_API state_t F6;
				extern UF_API state_t F7;
				extern UF_API state_t F8;
				extern UF_API state_t F9;
				extern UF_API state_t F10;
				extern UF_API state_t F11;
				extern UF_API state_t F12;
				extern UF_API state_t F13;
				extern UF_API state_t F14;
				extern UF_API state_t F15;
				extern UF_API state_t Left;
				extern UF_API state_t Right;
				extern UF_API state_t Up;
				extern UF_API state_t Down;
				extern UF_API state_t Numpad0;
				extern UF_API state_t Numpad1;
				extern UF_API state_t Numpad2;
				extern UF_API state_t Numpad3;
				extern UF_API state_t Numpad4;
				extern UF_API state_t Numpad5;
				extern UF_API state_t Numpad6;
				extern UF_API state_t Numpad7;
				extern UF_API state_t Numpad8;
				extern UF_API state_t Numpad9;
				extern UF_API state_t Q;
				extern UF_API state_t W;
				extern UF_API state_t E;
				extern UF_API state_t R;
				extern UF_API state_t T;
				extern UF_API state_t Y;
				extern UF_API state_t U;
				extern UF_API state_t I;
				extern UF_API state_t O;
				extern UF_API state_t P;
				extern UF_API state_t A;
				extern UF_API state_t S;
				extern UF_API state_t D;
				extern UF_API state_t F;
				extern UF_API state_t G;
				extern UF_API state_t H;
				extern UF_API state_t J;
				extern UF_API state_t K;
				extern UF_API state_t L;
				extern UF_API state_t Z;
				extern UF_API state_t X;
				extern UF_API state_t C;
				extern UF_API state_t V;
				extern UF_API state_t B;
				extern UF_API state_t N;
				extern UF_API state_t M;
				extern UF_API state_t Num1;
				extern UF_API state_t Num2;
				extern UF_API state_t Num3;
				extern UF_API state_t Num4;
				extern UF_API state_t Num5;
				extern UF_API state_t Num6;
				extern UF_API state_t Num7;
				extern UF_API state_t Num8;
				extern UF_API state_t Num9;
				extern UF_API state_t Num0;
				
				extern UF_API analog2_t Mouse;
				extern UF_API state_t Mouse1;
				extern UF_API state_t Mouse2;
				extern UF_API state_t Mouse3;
				
				extern UF_API analog_t MouseWheel;
			};
		}
		// a key's, the mouse's, or a controller's by its bind's name (pad.south: any pad's; pad.left_trigger, pad.left_stick: the pad's furthest)
		state_t UF_API key( const uf::stl::string& );
		analog_t UF_API analog( const uf::stl::string& );
		analog2_t UF_API analog2( const uf::stl::string& );

		key_t UF_API nameToEnum( uf::stl::string );

		// what was typed and pressed, a frame at a time, for whatever has the keyboard (the console, a text field)
		struct UF_API Event {
			enum Type : uint8_t { TEXT, KEY } type = TEXT;
			uf::stl::string text; // TEXT: printable UTF-8; KEY: the key's name (Enter, BackSpace, Tilde, PageUp, ...)
			bool pressed = true; // KEY: false when released (a key held down repeats its press)
			bool repeat = false; // KEY: a press of a key that was already down (a toggle wants only the first)
			bool shift = false, ctrl = false, alt = false;
		};
		void UF_API initialize(); // listens to window:Key and window:Text.Entered
		void UF_API push( const Event& event );
		// once a frame, after the window's events: what came since the last is this frame's, and the keyboard and mouse read as released while something has focus
		void UF_API frame();
		// the end of the frame: the keys hidden from it are as they were (the next poll, or a headless `key`, is not overwritten)
		void UF_API endFrame();
		const uf::stl::vector<Event>& UF_API events();
		void UF_API focus( const void* owner, bool mouse = true ); // the mouse too, or only the keyboard (a text field that is clicked out of)
		void UF_API release( const void* owner );
		const void* UF_API focused();
		// binds (Source's): a key or a controller's button runs its command line when pressed (`;` between commands); a command that starts with `+` is an action, held while a key bound to it is
		// what the game reads is actions, not keys; the engine gives them from the settings (input.binds: the keys' and the hands', input.sets: the pads'), and frame() runs them
		// a key is named as the window names it (W, LShift, Mouse1), a controller's button by its device and itself (pad.south, pad.left_trigger, right_hand.a)
		// a pad binds by its binding set: input.pad.set's (`padSet`), else the one its backend chose for it as it connected (a Dreamcast pad by whether it has a second stick)
		void UF_API bind( const uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>>& binds, const uf::stl::vector<pod::BindingSet>& sets = {}, const uf::stl::string& padSet = "" );
		bool UF_API bindable( const uf::stl::string& key, uf::stl::string* canonical = NULL ); // a key's or button's name, any case
		state_t UF_API action( const uf::stl::string& name );
		uf::stl::string UF_API pressed(); // the key or button that went down this frame ("" none), as binds name it, even while something has focus
		// the binding set in use: the first connected pad's; none, input.pad.set's or the platform's (the Dreamcast's "dreamcast", else "standard")
		uf::stl::string UF_API set();
		// what is bound as it was given (an empty line: unbound): the keys' and the hands', and the pad's of the set in use (pad.south)
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> UF_API binds();
		// the setting a bind is kept under: input.binds.<key> (input.binds.right_hand.a), a pad's in the set in use's (input.sets.<set>.pad.south)
		uf::stl::string UF_API setting( const uf::stl::string& name );
		// what a bind's key or button is called on the device in use, for prompts: pad.south "A" or "Cross", right_hand.a "Right A", a key its name
		uf::stl::string UF_API label( const uf::stl::string& name );
		// the pads' sticks their sets give a role (move, look), past each set's dead middle, added (no longer than 1)
		analog2_t UF_API stick( const uf::stl::string& role );
		// a mouse look for one frame, as a grabbed window's mouse gives it (the console's `mouse look`, headless)
		void UF_API look( const analog2_t& );
		// the wheel turned for one frame, in notches (`mouse wheel`, headless)
		void UF_API wheel( float notches );
	}
}