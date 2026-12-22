#pragma once

#include <uf/config.h>

#include <uf/utils/hook/payloads.h>

// a window's events, each its type's property table (each derived one its own: a base's would describe it short)
namespace pod {
	namespace payloads {
		struct UF_API windowEvent {
			uf::stl::string type = "";
			uf::stl::string invoker = "";
			static const uf::property::Table& properties();
		};
		struct UF_API windowResized : public windowEvent {
			struct {
				pod::Vector2ui size{};
			} window;
			static const uf::property::Table& properties();
		};
		struct UF_API windowFocusedChanged : public windowEvent {
			struct {
				int_fast8_t state{};
			} window;
			static const uf::property::Table& properties();
		};
		struct UF_API windowTitleChanged : public windowEvent {
			struct {
				uf::stl::string title;
			} window;
			static const uf::property::Table& properties();
		};
		struct UF_API windowTextEntered : public windowEvent {
			struct {
				uint32_t utf32;
				uf::stl::string unicode;
			} text;
			static const uf::property::Table& properties();
		};
		struct UF_API windowKey : public windowEvent {
			struct {
				uf::stl::string code;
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
			static const uf::property::Table& properties();
		};
		struct UF_API windowMouseWheel : public windowEvent {
			struct {
				pod::Vector2ui 		position{};
				float				delta = 0;
			} mouse;
			static const uf::property::Table& properties();
		};
		struct UF_API windowMouseClick : public windowEvent {
			struct {
				pod::Vector2i 		position = {};
				pod::Vector2i 		delta = {};
				uf::stl::string 	button = "";
				int_fast8_t 		state = 0;
			} mouse;
			static const uf::property::Table& properties();
		};
		struct UF_API windowMouseMoved : public windowResized {
			struct {
				pod::Vector2i position{};
				pod::Vector2i delta{};
				int_fast8_t state{};
			} mouse;
			static const uf::property::Table& properties();
		};

		struct UF_API windowMouseCursorVisibility : public windowEvent {
			struct {
				bool visible;
			} mouse;
			static const uf::property::Table& properties();
		};
	}
}
