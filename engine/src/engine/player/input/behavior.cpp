#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/ext/json/json.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/window/window.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/io/controller.h>
#include <limen/engine/viewpoint/viewpoint.h>
#include <limen/utils/io/inputs.h>
#include <limen/engine/demo/demo.h>
#include <limen/engine/gui/panel.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/save/save.h>
#include <limen/utils/init/init.h>

#define ONE_OVER_SIXTY 0.016666f

namespace {
	// limen::settings block input.pad: the look stick's turn at full tilt, a second, in the mouse's look (window.mouse's sensitivity and smoothing over it)
	struct Pad {
		pod::Vector2f turn = { 0.015f, 0.015f };
		static const limen::property::Table& properties() {
			using Self = Pad;
			static const auto table = limen::property::table<Self>( "pad", {
				LIMEN_PROPERTY( turn, "turn", "the pad's look at full tilt [x, y]" ).effects( limen::settings::MENU ),
			} );
			return table;
		}
	} pad;
	static limen::init::Registration padBlock( []{ limen::settings::add( "input.pad", ::pad ); } );

	// this tick's controls as a demo records them
	pod::DemoInput demoInput( const limen::PlayerInputBehavior::State& state ) {
		pod::DemoInput input;
		input.movement = state.movement; input.look = state.look; input.magnitude = state.magnitude;
		input.keys = ( state.jump ? limen::demo::KEY_JUMP : 0 ) | ( state.crouch ? limen::demo::KEY_CROUCH : 0 ) | ( state.run ? limen::demo::KEY_RUN : 0 ) | ( state.walk ? limen::demo::KEY_WALK : 0 ) | ( state.use ? limen::demo::KEY_USE : 0 ) | ( state.noclipToggle ? limen::demo::KEY_NOCLIP : 0 ) | ( state.menuToggle ? limen::demo::KEY_MENU : 0 );
		return input;
	}
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::PlayerInputBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::PlayerInputBehavior, ticks = true, renders = false, thread = limen::thread::asyncThreadName)
#define this (&self)
void limen::PlayerInputBehavior::initialize(limen::Object& self) {
	auto& transform = this->getComponent<pod::Transform<>>();

	auto& state = this->getComponent<limen::PlayerInputBehavior::State>();
	
	auto& scene = limen::scene::current();

	this->addHook( "window:Mouse.CursorVisibility", [&](pod::payloads::windowMouseCursorVisibility& payload){
		state.control = !payload.mouse.visible;
	});
	this->addHook( "system:Control.%UID%", [&]( limen::PlayerInputBehavior::Control& control ){
		state.control = control.control == limen::property::Toggle::AUTO ? !state.control : control.control == limen::property::Toggle::ON;
	});

	pod::payloads::Entity payload;
	payload.entity = this->resolvable();
	this->queueHook("controller:Ready", payload, 0.0f );
}

void limen::PlayerInputBehavior::tick(limen::Object& self) {
	auto& state = this->getComponent<limen::PlayerInputBehavior::State>();
	limen::inputs::wheelTaken = state.wheelTaken; // (the binds the next frame runs read it)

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

	if ( limen::demo::overridesInput() ) {
		const auto input = limen::demo::playInput();
		state.movement = input.movement; state.look = input.look; state.magnitude = input.magnitude;
		state.jump = input.keys & limen::demo::KEY_JUMP; state.crouch = input.keys & limen::demo::KEY_CROUCH; state.run = input.keys & limen::demo::KEY_RUN; state.walk = input.keys & limen::demo::KEY_WALK;
		state.use = input.keys & limen::demo::KEY_USE; state.noclipToggle = input.keys & limen::demo::KEY_NOCLIP; state.menuToggle = input.keys & limen::demo::KEY_MENU;
		return;
	}

	// the menu key's press, seen out of control too: one still held as a menu closes does not open the pause menu
	const bool menuDown = limen::Window::focused && ( limen::inputs::kbm::states::Escape || limen::controller::down( limen::controller::PAD, limen::controller::button::START ) );
	const bool menuPressed = menuDown && !state.menuHeld;
	state.menuHeld = menuDown;

	// not in control (given back as the cursor hides: the scene's regainControl), or a save's load not given yet
	if ( !state.control || limen::save::holding() ) { limen::demo::recordInput( ::demoInput( state ) ); return; }
	// held while it sees from elsewhere (limen::viewpoint: a waking body's eyes): it neither moves nor looks, its menu still opens
	const bool held = limen::viewpoint::holds();
	const auto looked = state.look;

	// actions bound to keys and pad buttons: configs/input.json, `bind`
	if ( limen::Window::focused ) {
		using limen::inputs::action;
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

	// the pads' sticks, as their binding sets give them roles: one moves (as far as it is pushed), one looks (+y up); a one-stick pad's drives, as
	// Metroid Prime's did: forward and back, and turns; strafes while +strafe is held, looks about (and stands) while +freelook is
	if ( limen::Window::focused ) {
		auto move = limen::inputs::stick( "move" );
		auto look = limen::inputs::stick( "look" );
		const auto drive = limen::inputs::stick( "drive" );
		if ( drive.x != 0 || drive.y != 0 ) {
			if ( limen::inputs::action( "freelook" ) ) look += drive;
			else if ( limen::inputs::action( "strafe" ) ) move += drive;
			else { move.y += drive.y; look.x += drive.x; }
		}
		if ( move.x != 0 || move.y != 0 ) {
			state.movement = move;
			state.magnitude = limen::vector::norm( move );
		}
		state.look.x += look.x * ::pad.turn.x * limen::time::delta;
		state.look.y -= look.y * ::pad.turn.y * limen::time::delta;
	}

	if ( state.movement.x != 0 && state.movement.y != 0 && state.magnitude == 1.0f ) {
		state.movement = limen::vector::normalize( state.movement );
	}

	{
		if ( !limen::gui::modal() ) state.menu = "";
		if ( state.menu == "" && state.menuToggle ) {
			state.menu = "paused";
			state.control = false;

			pod::payloads::menuOpen payload;
			payload.name = "pause";
			limen::hook::call("menu:Open", payload);
		} else {
			state.control = state.menu == "";
		}
	}

// the mouse's look (the client's recentring of the cursor; on the Dreamcast, a maple mouse's motion moving its window's cursor)
#if LIMEN_INPUT_USE_ENUM_MOUSE
	const auto& mouseDelta = limen::inputs::kbm::states::Mouse;
	state.look.x += mouseDelta.x * ONE_OVER_SIXTY;
	state.look.y += mouseDelta.y * ONE_OVER_SIXTY;
#endif
	if ( held ) {
		state.movement = {}; state.magnitude = 0.0f; state.look = looked;
		state.run = state.walk = state.jump = state.crouch = state.use = state.noclipToggle = false;
	}

	limen::demo::recordInput( ::demoInput( state ) );
}

void limen::PlayerInputBehavior::render(limen::Object& self) {}
void limen::PlayerInputBehavior::destroy(limen::Object& self) {}
#undef this
const limen::property::Table& limen::PlayerInputBehavior::Control::properties() {
	using Self = limen::PlayerInputBehavior::Control;
	static const auto table = limen::property::table<Self>( "control", {
		LIMEN_PROPERTY( control, "control", "the player in control: true, false, or auto, the other" ),
	} );
	return table;
}

#include <limen/ext/lua/component.h>
// bound by the Lua C API, native.h, as Sol had it; nothing else hands this type to Lua
// Sol named all four behaviors' metadata "State", each global overwriting the last, so there is no global, only the component
LIMEN_LUA_NATIVE( limen::PlayerInputBehavior, State )
LIMEN_LUA_REGISTER_COMPONENT(limen::PlayerInputBehavior::State)
namespace {
	static limen::init::Registration nativePlayerInputBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<limen::PlayerInputBehavior::State>( ext::lua::state.lua_state(), "PlayerInputBehavior::State" )
				.field<&limen::PlayerInputBehavior::State::control>( "control" )
				.field<&limen::PlayerInputBehavior::State::menu>( "menu" )
				.field<&limen::PlayerInputBehavior::State::movement>( "movement" )
				.field<&limen::PlayerInputBehavior::State::look>( "look" )
				.field<&limen::PlayerInputBehavior::State::lookTaken>( "lookTaken" )
				.field<&limen::PlayerInputBehavior::State::wheelTaken>( "wheelTaken" )
				.field<&limen::PlayerInputBehavior::State::taken>( "taken" )
				.field<&limen::PlayerInputBehavior::State::jump>( "jump" )
				.field<&limen::PlayerInputBehavior::State::crouch>( "crouch" )
				.field<&limen::PlayerInputBehavior::State::run>( "run" )
				.field<&limen::PlayerInputBehavior::State::walk>( "walk" )
				.field<&limen::PlayerInputBehavior::State::use>( "use" )
				.field<&limen::PlayerInputBehavior::State::magnitude>( "magnitude" )
				.done();
		} );
	} );
}
