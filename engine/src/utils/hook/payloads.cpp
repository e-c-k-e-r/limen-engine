// the engine-wide hook payloads' property tables: what scripts and the console see of each
#include <limen/utils/hook/payloads.h>
#include <limen/utils/window/payloads.h>
#include <limen/engine/property/property.h>

namespace {
	// a window event's table: what every one says (its hook's name, what caused it), then its own
	template<typename Self> limen::property::Table windowEvent( const char* name, std::initializer_list<limen::property::Property> own ) {
		auto table = limen::property::table<Self>( name, {
			LIMEN_PROPERTY( type, "type", "its hook's name" ),
			LIMEN_PROPERTY( invoker, "invoker", "what caused it: os, settings, agent" ),
		} );
		table.properties.insert( table.properties.end(), own.begin(), own.end() );
		return table;
	}
}

const limen::property::Table& pod::payloads::menuOpen::properties() {
	using Self = pod::payloads::menuOpen;
	static const auto table = limen::property::table<Self>( "menu", {
		LIMEN_PROPERTY( name, "name", "the menu: its scene's menus' key, else gui/<name>/main.json" ),
		LIMEN_PROPERTY( metadata.dialogue.name, "metadata.dialogue.name", "a dialogue's speaker" ),
		LIMEN_PROPERTY( metadata.dialogue.text, "metadata.dialogue.text", "a dialogue's line" ),
		LIMEN_PROPERTY( metadata.dialogue.speed, "metadata.dialogue.speed", "a dialogue's seconds a character; unset: its own" ),
		LIMEN_PROPERTY( metadata.play.tab, "metadata.play.tab", "the play menu's tab it opens on: new, load" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::sceneLoad::properties() {
	using Self = pod::payloads::sceneLoad;
	static const auto table = limen::property::table<Self>( "scene", {
		LIMEN_PROPERTY( scene, "scene", "the scene loaded next" ),
		LIMEN_PROPERTY( map, "map", "its graph's map: a model, or a file that names one; relative: from the scene's folder" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::speech::properties() {
	using Self = pod::payloads::speech;
	static const auto table = limen::property::table<Self>( "speech", {
		LIMEN_PROPERTY( text, "text", "what is said" ),
		LIMEN_PROPERTY( speaker, "speaker", "who says it: its first line's voice is kept for its later ones" ),
		LIMEN_PROPERTY( callback, "callback", "a hook given it as a sound:Emit's waveform" ),
		LIMEN_PROPERTY( play, "play", "played at once" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::vrInputDigital::properties() {
	using Self = pod::payloads::vrInputDigital;
	static const auto table = limen::property::table<Self>( "vr digital", {
		LIMEN_PROPERTY( name, "name", "its action" ),
		LIMEN_PROPERTY( hand, "hand", "left or right" ),
		LIMEN_PROPERTY( action, "full name", "its action's path" ),
		LIMEN_PROPERTY( deltaTime, "deltaTime", "seconds since it was read" ),
		LIMEN_PROPERTY( state, "state", "held" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::vrInputAnalog::properties() {
	using Self = pod::payloads::vrInputAnalog;
	static const auto table = limen::property::table<Self>( "vr analog", {
		LIMEN_PROPERTY( name, "name", "its action" ),
		LIMEN_PROPERTY( hand, "hand", "left or right" ),
		LIMEN_PROPERTY( action, "full name", "its action's path" ),
		LIMEN_PROPERTY( deltaTime, "deltaTime", "seconds since the last frame" ),
		LIMEN_PROPERTY( analog.position, "analog.position", "where it is" ),
		LIMEN_PROPERTY( analog.delta, "analog.delta", "how far it moved" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::vrModelLoaded::properties() {
	using Self = pod::payloads::vrModelLoaded;
	static const auto table = limen::property::table<Self>( "vr model", {
		LIMEN_PROPERTY( name, "name", "the render model's name" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::vrHaptics::properties() {
	using Self = pod::payloads::vrHaptics;
	static const auto table = limen::property::table<Self>( "vr haptics", {
		LIMEN_PROPERTY( delay, "delay", "seconds from now" ),
		LIMEN_PROPERTY( duration, "duration", "seconds" ),
		LIMEN_PROPERTY( frequency, "frequency", "hertz" ),
		LIMEN_PROPERTY( amplitude, "amplitude", "0 to 1" ),
	} );
	return table;
}

const limen::property::Table& pod::payloads::windowEvent::properties() {
	using Self = pod::payloads::windowEvent;
	static const auto table = ::windowEvent<Self>( "window", {} );
	return table;
}
const limen::property::Table& pod::payloads::windowResized::properties() {
	using Self = pod::payloads::windowResized;
	static const auto table = ::windowEvent<Self>( "window resized", {
		LIMEN_PROPERTY( window.size, "window.size", "its size in pixels" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowFocusedChanged::properties() {
	using Self = pod::payloads::windowFocusedChanged;
	static const auto table = ::windowEvent<Self>( "window focus", {
		LIMEN_PROPERTY( window.state, "window.state", "1 focused, -1 not" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowTitleChanged::properties() {
	using Self = pod::payloads::windowTitleChanged;
	static const auto table = ::windowEvent<Self>( "window title", {
		LIMEN_PROPERTY( window.title, "window.title", "its title" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowTextEntered::properties() {
	using Self = pod::payloads::windowTextEntered;
	static const auto table = ::windowEvent<Self>( "window text", {
		LIMEN_PROPERTY( text.utf32, "text.utf32", "the character" ),
		LIMEN_PROPERTY( text.unicode, "text.unicode", "the character as UTF-8" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowKey::properties() {
	using Self = pod::payloads::windowKey;
	static const auto table = ::windowEvent<Self>( "window key", {
		LIMEN_PROPERTY( key.code, "key.code", "its name" ),
		LIMEN_PROPERTY( key.raw, "key.raw", "its platform code" ),
		LIMEN_PROPERTY( key.state, "key.state", "-1 down, 1 up" ),
		LIMEN_PROPERTY( key.async, "key.async", "read asynchronously" ),
		LIMEN_PROPERTY( key.modifier.alt, "key.modifier.alt", "alt held" ),
		LIMEN_PROPERTY( key.modifier.ctrl, "key.modifier.ctrl", "control held" ),
		LIMEN_PROPERTY( key.modifier.shift, "key.modifier.shift", "shift held" ),
		LIMEN_PROPERTY( key.modifier.sys, "key.modifier.sys", "the system key held" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowMouseWheel::properties() {
	using Self = pod::payloads::windowMouseWheel;
	static const auto table = ::windowEvent<Self>( "window wheel", {
		LIMEN_PROPERTY( mouse.position, "mouse.position", "where the mouse is, pixels" ),
		LIMEN_PROPERTY( mouse.delta, "mouse.delta", "how far it turned" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowMouseClick::properties() {
	using Self = pod::payloads::windowMouseClick;
	static const auto table = ::windowEvent<Self>( "window click", {
		LIMEN_PROPERTY( mouse.position, "mouse.position", "where the mouse is, pixels" ),
		LIMEN_PROPERTY( mouse.delta, "mouse.delta", "how far it moved" ),
		LIMEN_PROPERTY( mouse.button, "mouse.button", "Left, Middle or Right" ),
		LIMEN_PROPERTY( mouse.state, "mouse.state", "-1 down, 1 up" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowMouseMoved::properties() {
	using Self = pod::payloads::windowMouseMoved;
	static const auto table = ::windowEvent<Self>( "window mouse", {
		LIMEN_PROPERTY( window.size, "window.size", "the window's size in pixels" ),
		LIMEN_PROPERTY( mouse.position, "mouse.position", "where the mouse is, pixels" ),
		LIMEN_PROPERTY( mouse.delta, "mouse.delta", "how far it moved" ),
		LIMEN_PROPERTY( mouse.state, "mouse.state", "its buttons" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::windowMouseCursorVisibility::properties() {
	using Self = pod::payloads::windowMouseCursorVisibility;
	static const auto table = ::windowEvent<Self>( "window cursor", {
		LIMEN_PROPERTY( mouse.visible, "mouse.visible", "the cursor shown (and the mouse let go)" ),
	} );
	return table;
}
