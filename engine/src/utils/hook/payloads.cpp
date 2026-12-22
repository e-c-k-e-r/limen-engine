// the engine-wide hook payloads' property tables: what scripts and the console see of each
#include <uf/utils/hook/payloads.h>
#include <uf/utils/window/payloads.h>
#include <uf/engine/property/property.h>

namespace {
	// a window event's table: what every one says (its hook's name, what caused it), then its own
	template<typename Self> uf::property::Table windowEvent( const char* name, std::initializer_list<uf::property::Property> own ) {
		auto table = uf::property::table<Self>( name, {
			UF_PROPERTY( type, "type", "its hook's name" ),
			UF_PROPERTY( invoker, "invoker", "what caused it: os, settings, agent" ),
		} );
		table.properties.insert( table.properties.end(), own.begin(), own.end() );
		return table;
	}
}

const uf::property::Table& pod::payloads::menuOpen::properties() {
	using Self = pod::payloads::menuOpen;
	static const auto table = uf::property::table<Self>( "menu", {
		UF_PROPERTY( name, "name", "the menu: its scene's menus' key, else gui/<name>/main.json" ),
		UF_PROPERTY( metadata.dialogue.name, "metadata.dialogue.name", "a dialogue's speaker" ),
		UF_PROPERTY( metadata.dialogue.text, "metadata.dialogue.text", "a dialogue's line" ),
		UF_PROPERTY( metadata.dialogue.speed, "metadata.dialogue.speed", "a dialogue's seconds a character; unset: its own" ),
		UF_PROPERTY( metadata.play.tab, "metadata.play.tab", "the play menu's tab it opens on: new, load" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::sceneLoad::properties() {
	using Self = pod::payloads::sceneLoad;
	static const auto table = uf::property::table<Self>( "scene", {
		UF_PROPERTY( scene, "scene", "the scene loaded next" ),
		UF_PROPERTY( map, "map", "its graph's map: a model, or a file that names one; relative: from the scene's folder" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::speech::properties() {
	using Self = pod::payloads::speech;
	static const auto table = uf::property::table<Self>( "speech", {
		UF_PROPERTY( text, "text", "what is said" ),
		UF_PROPERTY( speaker, "speaker", "who says it: its first line's voice is kept for its later ones" ),
		UF_PROPERTY( callback, "callback", "a hook given it as a sound:Emit's waveform" ),
		UF_PROPERTY( play, "play", "played at once" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::vrInputDigital::properties() {
	using Self = pod::payloads::vrInputDigital;
	static const auto table = uf::property::table<Self>( "vr digital", {
		UF_PROPERTY( name, "name", "its action" ),
		UF_PROPERTY( hand, "hand", "left or right" ),
		UF_PROPERTY( action, "full name", "its action's path" ),
		UF_PROPERTY( deltaTime, "deltaTime", "seconds since it was read" ),
		UF_PROPERTY( state, "state", "held" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::vrInputAnalog::properties() {
	using Self = pod::payloads::vrInputAnalog;
	static const auto table = uf::property::table<Self>( "vr analog", {
		UF_PROPERTY( name, "name", "its action" ),
		UF_PROPERTY( hand, "hand", "left or right" ),
		UF_PROPERTY( action, "full name", "its action's path" ),
		UF_PROPERTY( deltaTime, "deltaTime", "seconds since the last frame" ),
		UF_PROPERTY( analog.position, "analog.position", "where it is" ),
		UF_PROPERTY( analog.delta, "analog.delta", "how far it moved" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::vrModelLoaded::properties() {
	using Self = pod::payloads::vrModelLoaded;
	static const auto table = uf::property::table<Self>( "vr model", {
		UF_PROPERTY( name, "name", "the render model's name" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::vrHaptics::properties() {
	using Self = pod::payloads::vrHaptics;
	static const auto table = uf::property::table<Self>( "vr haptics", {
		UF_PROPERTY( delay, "delay", "seconds from now" ),
		UF_PROPERTY( duration, "duration", "seconds" ),
		UF_PROPERTY( frequency, "frequency", "hertz" ),
		UF_PROPERTY( amplitude, "amplitude", "0 to 1" ),
	} );
	return table;
}

const uf::property::Table& pod::payloads::windowEvent::properties() {
	using Self = pod::payloads::windowEvent;
	static const auto table = ::windowEvent<Self>( "window", {} );
	return table;
}
const uf::property::Table& pod::payloads::windowResized::properties() {
	using Self = pod::payloads::windowResized;
	static const auto table = ::windowEvent<Self>( "window resized", {
		UF_PROPERTY( window.size, "window.size", "its size in pixels" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowFocusedChanged::properties() {
	using Self = pod::payloads::windowFocusedChanged;
	static const auto table = ::windowEvent<Self>( "window focus", {
		UF_PROPERTY( window.state, "window.state", "1 focused, -1 not" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowTitleChanged::properties() {
	using Self = pod::payloads::windowTitleChanged;
	static const auto table = ::windowEvent<Self>( "window title", {
		UF_PROPERTY( window.title, "window.title", "its title" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowTextEntered::properties() {
	using Self = pod::payloads::windowTextEntered;
	static const auto table = ::windowEvent<Self>( "window text", {
		UF_PROPERTY( text.utf32, "text.utf32", "the character" ),
		UF_PROPERTY( text.unicode, "text.unicode", "the character as UTF-8" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowKey::properties() {
	using Self = pod::payloads::windowKey;
	static const auto table = ::windowEvent<Self>( "window key", {
		UF_PROPERTY( key.code, "key.code", "its name" ),
		UF_PROPERTY( key.raw, "key.raw", "its platform code" ),
		UF_PROPERTY( key.state, "key.state", "-1 down, 1 up" ),
		UF_PROPERTY( key.async, "key.async", "read asynchronously" ),
		UF_PROPERTY( key.modifier.alt, "key.modifier.alt", "alt held" ),
		UF_PROPERTY( key.modifier.ctrl, "key.modifier.ctrl", "control held" ),
		UF_PROPERTY( key.modifier.shift, "key.modifier.shift", "shift held" ),
		UF_PROPERTY( key.modifier.sys, "key.modifier.sys", "the system key held" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowMouseWheel::properties() {
	using Self = pod::payloads::windowMouseWheel;
	static const auto table = ::windowEvent<Self>( "window wheel", {
		UF_PROPERTY( mouse.position, "mouse.position", "where the mouse is, pixels" ),
		UF_PROPERTY( mouse.delta, "mouse.delta", "how far it turned" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowMouseClick::properties() {
	using Self = pod::payloads::windowMouseClick;
	static const auto table = ::windowEvent<Self>( "window click", {
		UF_PROPERTY( mouse.position, "mouse.position", "where the mouse is, pixels" ),
		UF_PROPERTY( mouse.delta, "mouse.delta", "how far it moved" ),
		UF_PROPERTY( mouse.button, "mouse.button", "Left, Middle or Right" ),
		UF_PROPERTY( mouse.state, "mouse.state", "-1 down, 1 up" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowMouseMoved::properties() {
	using Self = pod::payloads::windowMouseMoved;
	static const auto table = ::windowEvent<Self>( "window mouse", {
		UF_PROPERTY( window.size, "window.size", "the window's size in pixels" ),
		UF_PROPERTY( mouse.position, "mouse.position", "where the mouse is, pixels" ),
		UF_PROPERTY( mouse.delta, "mouse.delta", "how far it moved" ),
		UF_PROPERTY( mouse.state, "mouse.state", "its buttons" ),
	} );
	return table;
}
const uf::property::Table& pod::payloads::windowMouseCursorVisibility::properties() {
	using Self = pod::payloads::windowMouseCursorVisibility;
	static const auto table = ::windowEvent<Self>( "window cursor", {
		UF_PROPERTY( mouse.visible, "mouse.visible", "the cursor shown (and the mouse let go)" ),
	} );
	return table;
}
