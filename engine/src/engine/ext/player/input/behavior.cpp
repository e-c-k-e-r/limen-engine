#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/window.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/io/controller.h>
#include <uf/utils/io/inputs.h>
#include <uf/engine/demo/demo.h>
#include <uf/engine/gui/panel.h>
#include <uf/engine/settings/settings.h>
#include <uf/utils/singletons/pre_main.h>

#define ONE_OVER_SIXTY 0.016666f

namespace {
	// uf::settings block input.pad: the look stick's turn at full tilt, a second, in the mouse's look (window.mouse's sensitivity and smoothing over it)
	struct Pad {
		pod::Vector2f turn = { 0.015f, 0.015f };
		static const uf::property::Table& properties() {
			using Self = Pad;
			static const auto table = uf::property::table<Self>( "pad", {
				UF_PROPERTY( turn, "turn", "the pad's look at full tilt [x, y]" ).effects( uf::settings::MENU ),
			} );
			return table;
		}
	} pad;
	static uf::StaticInitialization padBlock( []{ uf::settings::add( "input.pad", ::pad ); } );

	// this tick's controls as a demo records them
	pod::DemoInput demoInput( const ext::PlayerInputBehavior::Metadata& state ) {
		pod::DemoInput input;
		input.movement = state.movement; input.look = state.look; input.magnitude = state.magnitude;
		input.keys = ( state.jump ? uf::demo::KEY_JUMP : 0 ) | ( state.crouch ? uf::demo::KEY_CROUCH : 0 ) | ( state.run ? uf::demo::KEY_RUN : 0 ) | ( state.walk ? uf::demo::KEY_WALK : 0 ) | ( state.use ? uf::demo::KEY_USE : 0 ) | ( state.noclipToggle ? uf::demo::KEY_NOCLIP : 0 ) | ( state.menuToggle ? uf::demo::KEY_MENU : 0 );
		return input;
	}
}

UF_BEHAVIOR_REGISTER_CPP(ext::PlayerInputBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PlayerInputBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)
void ext::PlayerInputBehavior::initialize(uf::Object& self) {
	auto& transform = this->getComponent<pod::Transform<>>();

	auto& state = this->getComponent<ext::PlayerInputBehavior::Metadata>();
	
	auto& scene = uf::scene::getCurrentScene();

	this->addHook( "window:Mouse.CursorVisibility", [&](pod::payloads::windowMouseCursorVisibility& payload){
		state.control = !payload.mouse.visible;
	});
	this->addHook( "system:Control.%UID%", [&]( ext::PlayerInputBehavior::Control& control ){
		state.control = control.control == uf::property::Toggle::AUTO ? !state.control : control.control == uf::property::Toggle::ON;
	});

	pod::payloads::Entity payload;
	payload.entity = this->resolvable();
	this->queueHook("controller:Ready", payload, 0.0f );
}

void ext::PlayerInputBehavior::tick(uf::Object& self) {
	auto& state = this->getComponent<ext::PlayerInputBehavior::Metadata>();

	// reset state
	state.movement = {};
	state.look = {};
	state.magnitude = 1.0f;
	state.jump = false;
	state.crouch = false;
	state.run = false;
	state.walk = false;
	state.use = false;
	state.noclipToggle = false;
	state.menuToggle = false;

	if ( uf::demo::overridesInput() ) {
		const auto input = uf::demo::playInput();
		state.movement = input.movement; state.look = input.look; state.magnitude = input.magnitude;
		state.jump = input.keys & uf::demo::KEY_JUMP; state.crouch = input.keys & uf::demo::KEY_CROUCH; state.run = input.keys & uf::demo::KEY_RUN; state.walk = input.keys & uf::demo::KEY_WALK;
		state.use = input.keys & uf::demo::KEY_USE; state.noclipToggle = input.keys & uf::demo::KEY_NOCLIP; state.menuToggle = input.keys & uf::demo::KEY_MENU;
		return;
	}

	// the menu key's press, seen out of control too: one still held as a menu closes does not open the pause menu
	const bool menuDown = uf::Window::focused && ( uf::inputs::kbm::states::Escape || uf::controller::down( uf::controller::PAD, uf::controller::button::START ) );
	const bool menuPressed = menuDown && !state.menuHeld;
	state.menuHeld = menuDown;

	// not in control
	if ( !state.control ) { uf::demo::recordInput( ::demoInput( state ) ); return; }

	// actions bound to keys and pad buttons: configs/input.json, `bind`
	if ( uf::Window::focused ) {
		using uf::inputs::action;
		if ( action( "forward" ) ) state.movement.y += 1.0f;
		if ( action( "back" ) ) state.movement.y -= 1.0f;
		if ( action( "moveright" ) ) state.movement.x += 1.0f;
		if ( action( "moveleft" ) ) state.movement.x -= 1.0f;

		state.run = action( "speed" );
		state.walk = action( "walk" );
		state.jump = action( "jump" );
		state.crouch = action( "duck" );
		state.menuToggle = menuPressed;
		state.noclipToggle = action( "noclip" );
		state.use = action( "use" );
	}

	// the pads' sticks, as their binding sets give them roles: one moves (as far as it is pushed), one looks (+y up)
	if ( uf::Window::focused ) {
		const auto move = uf::inputs::stick( "move" );
		if ( move.x != 0 || move.y != 0 ) {
			state.movement = move;
			state.magnitude = uf::vector::norm( move );
		}
		const auto look = uf::inputs::stick( "look" );
		state.look.x += look.x * ::pad.turn.x * uf::time::delta;
		state.look.y -= look.y * ::pad.turn.y * uf::time::delta;
	}

	if ( state.movement.x != 0 && state.movement.y != 0 && state.magnitude == 1.0f ) {
		state.movement = uf::vector::normalize( state.movement );
	}

	{
		if ( !uf::gui::modal() ) state.menu = "";
		if ( state.menu == "" && state.menuToggle ) {
			state.menu = "paused";
			state.control = false;

			pod::payloads::menuOpen payload;
			payload.name = "pause";
			uf::hooks.call("menu:Open", payload);
		} else {
			state.control = state.menu == "";
		}
	}

#if UF_INPUT_USE_ENUM_MOUSE && !UF_ENV_DREAMCAST
	const auto& mouseDelta = uf::inputs::kbm::states::Mouse;
	state.look.x += mouseDelta.x * ONE_OVER_SIXTY;
	state.look.y += mouseDelta.y * ONE_OVER_SIXTY;
#endif

	uf::demo::recordInput( ::demoInput( state ) );
}

void ext::PlayerInputBehavior::render(uf::Object& self) {}
void ext::PlayerInputBehavior::destroy(uf::Object& self) {}
#undef this
const uf::property::Table& ext::PlayerInputBehavior::Control::properties() {
	using Self = ext::PlayerInputBehavior::Control;
	static const auto table = uf::property::table<Self>( "control", {
		UF_PROPERTY( control, "control", "the player in control: true, false, or auto, the other" ),
	} );
	return table;
}

#include <uf/ext/lua/component.h>
// bound by the Lua C API, native.h, as Sol had it; nothing else hands this type to Lua
// Sol named all four behaviors' metadata "Metadata", each global overwriting the last, so there is no global, only the component
UF_LUA_NATIVE( ext::PlayerInputBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::PlayerInputBehavior::Metadata)
namespace {
	static uf::StaticInitialization nativePlayerInputBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::PlayerInputBehavior::Metadata>( ext::lua::state.lua_state(), "PlayerInputBehavior::Metadata" )
				.field<&ext::PlayerInputBehavior::Metadata::control>( "control" )
				.field<&ext::PlayerInputBehavior::Metadata::menu>( "menu" )
				.field<&ext::PlayerInputBehavior::Metadata::movement>( "movement" )
				.field<&ext::PlayerInputBehavior::Metadata::look>( "look" )
				.field<&ext::PlayerInputBehavior::Metadata::jump>( "jump" )
				.field<&ext::PlayerInputBehavior::Metadata::crouch>( "crouch" )
				.field<&ext::PlayerInputBehavior::Metadata::run>( "run" )
				.field<&ext::PlayerInputBehavior::Metadata::walk>( "walk" )
				.field<&ext::PlayerInputBehavior::Metadata::use>( "use" )
				.field<&ext::PlayerInputBehavior::Metadata::magnitude>( "magnitude" )
				.done();
		} );
	} );
}
