#pragma once

#include <limen/config.h>

#include <limen/utils/hook/payloads.h>

// a window's events, each its type's property table (each derived one its own: a base's would describe it short)
namespace pod {
	namespace payloads {
		struct LIMEN_API windowEvent {
			limen::stl::string type = "";
			limen::stl::string invoker = "";
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowResized : public windowEvent {
			struct {
				pod::Vector2ui size{};
			} window;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowFocusedChanged : public windowEvent {
			struct {
				int_fast8_t state{};
			} window;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowTitleChanged : public windowEvent {
			struct {
				limen::stl::string title;
			} window;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowTextEntered : public windowEvent {
			struct {
				uint32_t utf32;
				limen::stl::string unicode;
			} text;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowKey : public windowEvent {
			struct {
				limen::stl::string code;
				uint32_t raw;

				int_fast8_t state = -1;
				bool async;
				struct {
					bool alt;
					bool ctrl;
					bool shift;
					bool sys;
				} modifier;
			} key;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowMouseWheel : public windowEvent {
			struct {
				pod::Vector2ui 		position{};
				float				delta = 0;
			} mouse;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowMouseClick : public windowEvent {
			struct {
				pod::Vector2i 		position = {};
				pod::Vector2i 		delta = {};
				limen::stl::string 	button = "";
				int_fast8_t 		state = 0;
			} mouse;
			static const limen::property::Table& properties();
		};
		struct LIMEN_API windowMouseMoved : public windowResized {
			struct {
				pod::Vector2i position{};
				pod::Vector2i delta{};
				int_fast8_t state{};
			} mouse;
			static const limen::property::Table& properties();
		};

		struct LIMEN_API windowMouseCursorVisibility : public windowEvent {
			struct {
				bool visible;
			} mouse;
			static const limen::property::Table& properties();
		};
	}
}
