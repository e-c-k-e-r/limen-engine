#include <limen/utils/io/inputs.h>
#include <limen/utils/io/controller.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/window/payloads.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <limen/utils/io/console.h>
#include <limen/utils/io/fmt.h>

namespace {
	void capture();
	void runBinds();
}

limen::inputs::state_t limen::inputs::kbm::states::LShift = false;
limen::inputs::state_t limen::inputs::kbm::states::RShift = false;
limen::inputs::state_t limen::inputs::kbm::states::LAlt = false;
limen::inputs::state_t limen::inputs::kbm::states::RAlt = false;
limen::inputs::state_t limen::inputs::kbm::states::LControl = false;
limen::inputs::state_t limen::inputs::kbm::states::RControl = false;
limen::inputs::state_t limen::inputs::kbm::states::LSystem = false;
limen::inputs::state_t limen::inputs::kbm::states::RSystem = false;
limen::inputs::state_t limen::inputs::kbm::states::Menu = false;
limen::inputs::state_t limen::inputs::kbm::states::SemiColon = false;
limen::inputs::state_t limen::inputs::kbm::states::Slash = false;
limen::inputs::state_t limen::inputs::kbm::states::Equal = false;
limen::inputs::state_t limen::inputs::kbm::states::Dash = false;
limen::inputs::state_t limen::inputs::kbm::states::LBracket = false;
limen::inputs::state_t limen::inputs::kbm::states::RBracket = false;
limen::inputs::state_t limen::inputs::kbm::states::Comma = false;
limen::inputs::state_t limen::inputs::kbm::states::Period = false;
limen::inputs::state_t limen::inputs::kbm::states::Quote = false;
limen::inputs::state_t limen::inputs::kbm::states::BackSlash = false;
limen::inputs::state_t limen::inputs::kbm::states::Tilde = false;
limen::inputs::state_t limen::inputs::kbm::states::Escape = false;
limen::inputs::state_t limen::inputs::kbm::states::Space = false;
limen::inputs::state_t limen::inputs::kbm::states::Enter = false;
limen::inputs::state_t limen::inputs::kbm::states::BackSpace = false;
limen::inputs::state_t limen::inputs::kbm::states::Tab = false;
limen::inputs::state_t limen::inputs::kbm::states::PageUp = false;
limen::inputs::state_t limen::inputs::kbm::states::PageDown = false;
limen::inputs::state_t limen::inputs::kbm::states::End = false;
limen::inputs::state_t limen::inputs::kbm::states::Home = false;
limen::inputs::state_t limen::inputs::kbm::states::Insert = false;
limen::inputs::state_t limen::inputs::kbm::states::Delete = false;
limen::inputs::state_t limen::inputs::kbm::states::Add = false;
limen::inputs::state_t limen::inputs::kbm::states::Subtract = false;
limen::inputs::state_t limen::inputs::kbm::states::Multiply = false;
limen::inputs::state_t limen::inputs::kbm::states::Divide = false;
limen::inputs::state_t limen::inputs::kbm::states::Pause = false;
limen::inputs::state_t limen::inputs::kbm::states::F1 = false;
limen::inputs::state_t limen::inputs::kbm::states::F2 = false;
limen::inputs::state_t limen::inputs::kbm::states::F3 = false;
limen::inputs::state_t limen::inputs::kbm::states::F4 = false;
limen::inputs::state_t limen::inputs::kbm::states::F5 = false;
limen::inputs::state_t limen::inputs::kbm::states::F6 = false;
limen::inputs::state_t limen::inputs::kbm::states::F7 = false;
limen::inputs::state_t limen::inputs::kbm::states::F8 = false;
limen::inputs::state_t limen::inputs::kbm::states::F9 = false;
limen::inputs::state_t limen::inputs::kbm::states::F10 = false;
limen::inputs::state_t limen::inputs::kbm::states::F11 = false;
limen::inputs::state_t limen::inputs::kbm::states::F12 = false;
limen::inputs::state_t limen::inputs::kbm::states::F13 = false;
limen::inputs::state_t limen::inputs::kbm::states::F14 = false;
limen::inputs::state_t limen::inputs::kbm::states::F15 = false;
limen::inputs::state_t limen::inputs::kbm::states::Left = false;
limen::inputs::state_t limen::inputs::kbm::states::Right = false;
limen::inputs::state_t limen::inputs::kbm::states::Up = false;
limen::inputs::state_t limen::inputs::kbm::states::Down = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad0 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad1 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad2 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad3 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad4 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad5 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad6 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad7 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad8 = false;
limen::inputs::state_t limen::inputs::kbm::states::Numpad9 = false;
limen::inputs::state_t limen::inputs::kbm::states::Q = false;
limen::inputs::state_t limen::inputs::kbm::states::W = false;
limen::inputs::state_t limen::inputs::kbm::states::E = false;
limen::inputs::state_t limen::inputs::kbm::states::R = false;
limen::inputs::state_t limen::inputs::kbm::states::T = false;
limen::inputs::state_t limen::inputs::kbm::states::Y = false;
limen::inputs::state_t limen::inputs::kbm::states::U = false;
limen::inputs::state_t limen::inputs::kbm::states::I = false;
limen::inputs::state_t limen::inputs::kbm::states::O = false;
limen::inputs::state_t limen::inputs::kbm::states::P = false;
limen::inputs::state_t limen::inputs::kbm::states::A = false;
limen::inputs::state_t limen::inputs::kbm::states::S = false;
limen::inputs::state_t limen::inputs::kbm::states::D = false;
limen::inputs::state_t limen::inputs::kbm::states::F = false;
limen::inputs::state_t limen::inputs::kbm::states::G = false;
limen::inputs::state_t limen::inputs::kbm::states::H = false;
limen::inputs::state_t limen::inputs::kbm::states::J = false;
limen::inputs::state_t limen::inputs::kbm::states::K = false;
limen::inputs::state_t limen::inputs::kbm::states::L = false;
limen::inputs::state_t limen::inputs::kbm::states::Z = false;
limen::inputs::state_t limen::inputs::kbm::states::X = false;
limen::inputs::state_t limen::inputs::kbm::states::C = false;
limen::inputs::state_t limen::inputs::kbm::states::V = false;
limen::inputs::state_t limen::inputs::kbm::states::B = false;
limen::inputs::state_t limen::inputs::kbm::states::N = false;
limen::inputs::state_t limen::inputs::kbm::states::M = false;
limen::inputs::state_t limen::inputs::kbm::states::Num1 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num2 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num3 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num4 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num5 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num6 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num7 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num8 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num9 = false;
limen::inputs::state_t limen::inputs::kbm::states::Num0 = false;

limen::inputs::analog2_t limen::inputs::kbm::states::Mouse = {};
limen::inputs::state_t limen::inputs::kbm::states::Mouse1 = false;
limen::inputs::state_t limen::inputs::kbm::states::Mouse2 = false;
limen::inputs::state_t limen::inputs::kbm::states::Mouse3 = false;

limen::inputs::analog_t limen::inputs::kbm::states::MouseWheel = 0.0f;

limen::inputs::state_t limen::inputs::key( const limen::stl::string& key ) {
	if ( key == limen::inputs::kbm::enums::LShift ) return limen::inputs::kbm::states::LShift;
	else if ( key == limen::inputs::kbm::enums::RShift ) return limen::inputs::kbm::states::RShift;
	else if ( key == limen::inputs::kbm::enums::LControl ) return limen::inputs::kbm::states::LControl;
	else if ( key == limen::inputs::kbm::enums::RControl ) return limen::inputs::kbm::states::RControl;
	else if ( key == limen::inputs::kbm::enums::LAlt ) return limen::inputs::kbm::states::LAlt;
	else if ( key == limen::inputs::kbm::enums::RAlt ) return limen::inputs::kbm::states::RAlt;
	else if ( key == limen::inputs::kbm::enums::LSystem ) return limen::inputs::kbm::states::LSystem;
	else if ( key == limen::inputs::kbm::enums::RSystem ) return limen::inputs::kbm::states::RSystem;
	else if ( key == limen::inputs::kbm::enums::Menu ) return limen::inputs::kbm::states::Menu;
	else if ( key == limen::inputs::kbm::enums::SemiColon ) return limen::inputs::kbm::states::SemiColon;
	else if ( key == limen::inputs::kbm::enums::Slash ) return limen::inputs::kbm::states::Slash;
	else if ( key == limen::inputs::kbm::enums::Equal ) return limen::inputs::kbm::states::Equal;
	else if ( key == limen::inputs::kbm::enums::Dash ) return limen::inputs::kbm::states::Dash;
	else if ( key == limen::inputs::kbm::enums::LBracket ) return limen::inputs::kbm::states::LBracket;
	else if ( key == limen::inputs::kbm::enums::RBracket ) return limen::inputs::kbm::states::RBracket;
	else if ( key == limen::inputs::kbm::enums::Comma ) return limen::inputs::kbm::states::Comma;
	else if ( key == limen::inputs::kbm::enums::Period ) return limen::inputs::kbm::states::Period;
	else if ( key == limen::inputs::kbm::enums::Quote ) return limen::inputs::kbm::states::Quote;
	else if ( key == limen::inputs::kbm::enums::BackSlash ) return limen::inputs::kbm::states::BackSlash;
	else if ( key == limen::inputs::kbm::enums::Tilde ) return limen::inputs::kbm::states::Tilde;
	else if ( key == limen::inputs::kbm::enums::Escape ) return limen::inputs::kbm::states::Escape;
	else if ( key == limen::inputs::kbm::enums::Space ) return limen::inputs::kbm::states::Space;
	else if ( key == limen::inputs::kbm::enums::Enter ) return limen::inputs::kbm::states::Enter;
	else if ( key == limen::inputs::kbm::enums::BackSpace ) return limen::inputs::kbm::states::BackSpace;
	else if ( key == limen::inputs::kbm::enums::Tab ) return limen::inputs::kbm::states::Tab;
	else if ( key == limen::inputs::kbm::enums::PageUp ) return limen::inputs::kbm::states::PageUp;
	else if ( key == limen::inputs::kbm::enums::PageDown ) return limen::inputs::kbm::states::PageDown;
	else if ( key == limen::inputs::kbm::enums::End ) return limen::inputs::kbm::states::End;
	else if ( key == limen::inputs::kbm::enums::Home ) return limen::inputs::kbm::states::Home;
	else if ( key == limen::inputs::kbm::enums::Insert ) return limen::inputs::kbm::states::Insert;
	else if ( key == limen::inputs::kbm::enums::Delete ) return limen::inputs::kbm::states::Delete;
	else if ( key == limen::inputs::kbm::enums::Add ) return limen::inputs::kbm::states::Add;
	else if ( key == limen::inputs::kbm::enums::Subtract ) return limen::inputs::kbm::states::Subtract;
	else if ( key == limen::inputs::kbm::enums::Multiply ) return limen::inputs::kbm::states::Multiply;
	else if ( key == limen::inputs::kbm::enums::Divide ) return limen::inputs::kbm::states::Divide;
	else if ( key == limen::inputs::kbm::enums::Pause ) return limen::inputs::kbm::states::Pause;
	else if ( key == limen::inputs::kbm::enums::F1 ) return limen::inputs::kbm::states::F1;
	else if ( key == limen::inputs::kbm::enums::F2 ) return limen::inputs::kbm::states::F2;
	else if ( key == limen::inputs::kbm::enums::F3 ) return limen::inputs::kbm::states::F3;
	else if ( key == limen::inputs::kbm::enums::F4 ) return limen::inputs::kbm::states::F4;
	else if ( key == limen::inputs::kbm::enums::F5 ) return limen::inputs::kbm::states::F5;
	else if ( key == limen::inputs::kbm::enums::F6 ) return limen::inputs::kbm::states::F6;
	else if ( key == limen::inputs::kbm::enums::F7 ) return limen::inputs::kbm::states::F7;
	else if ( key == limen::inputs::kbm::enums::F8 ) return limen::inputs::kbm::states::F8;
	else if ( key == limen::inputs::kbm::enums::F9 ) return limen::inputs::kbm::states::F9;
	else if ( key == limen::inputs::kbm::enums::F10 ) return limen::inputs::kbm::states::F10;
	else if ( key == limen::inputs::kbm::enums::F11 ) return limen::inputs::kbm::states::F11;
	else if ( key == limen::inputs::kbm::enums::F12 ) return limen::inputs::kbm::states::F12;
	else if ( key == limen::inputs::kbm::enums::F13 ) return limen::inputs::kbm::states::F13;
	else if ( key == limen::inputs::kbm::enums::F14 ) return limen::inputs::kbm::states::F14;
	else if ( key == limen::inputs::kbm::enums::F15 ) return limen::inputs::kbm::states::F15;
	else if ( key == limen::inputs::kbm::enums::Left ) return limen::inputs::kbm::states::Left;
	else if ( key == limen::inputs::kbm::enums::Right ) return limen::inputs::kbm::states::Right;
	else if ( key == limen::inputs::kbm::enums::Up ) return limen::inputs::kbm::states::Up;
	else if ( key == limen::inputs::kbm::enums::Down ) return limen::inputs::kbm::states::Down;
	else if ( key == limen::inputs::kbm::enums::Numpad0 ) return limen::inputs::kbm::states::Numpad0;
	else if ( key == limen::inputs::kbm::enums::Numpad1 ) return limen::inputs::kbm::states::Numpad1;
	else if ( key == limen::inputs::kbm::enums::Numpad2 ) return limen::inputs::kbm::states::Numpad2;
	else if ( key == limen::inputs::kbm::enums::Numpad3 ) return limen::inputs::kbm::states::Numpad3;
	else if ( key == limen::inputs::kbm::enums::Numpad4 ) return limen::inputs::kbm::states::Numpad4;
	else if ( key == limen::inputs::kbm::enums::Numpad5 ) return limen::inputs::kbm::states::Numpad5;
	else if ( key == limen::inputs::kbm::enums::Numpad6 ) return limen::inputs::kbm::states::Numpad6;
	else if ( key == limen::inputs::kbm::enums::Numpad7 ) return limen::inputs::kbm::states::Numpad7;
	else if ( key == limen::inputs::kbm::enums::Numpad8 ) return limen::inputs::kbm::states::Numpad8;
	else if ( key == limen::inputs::kbm::enums::Numpad9 ) return limen::inputs::kbm::states::Numpad9;
	else if ( key == limen::inputs::kbm::enums::Q ) return limen::inputs::kbm::states::Q;
	else if ( key == limen::inputs::kbm::enums::W ) return limen::inputs::kbm::states::W;
	else if ( key == limen::inputs::kbm::enums::E ) return limen::inputs::kbm::states::E;
	else if ( key == limen::inputs::kbm::enums::R ) return limen::inputs::kbm::states::R;
	else if ( key == limen::inputs::kbm::enums::T ) return limen::inputs::kbm::states::T;
	else if ( key == limen::inputs::kbm::enums::Y ) return limen::inputs::kbm::states::Y;
	else if ( key == limen::inputs::kbm::enums::U ) return limen::inputs::kbm::states::U;
	else if ( key == limen::inputs::kbm::enums::I ) return limen::inputs::kbm::states::I;
	else if ( key == limen::inputs::kbm::enums::O ) return limen::inputs::kbm::states::O;
	else if ( key == limen::inputs::kbm::enums::P ) return limen::inputs::kbm::states::P;
	else if ( key == limen::inputs::kbm::enums::A ) return limen::inputs::kbm::states::A;
	else if ( key == limen::inputs::kbm::enums::S ) return limen::inputs::kbm::states::S;
	else if ( key == limen::inputs::kbm::enums::D ) return limen::inputs::kbm::states::D;
	else if ( key == limen::inputs::kbm::enums::F ) return limen::inputs::kbm::states::F;
	else if ( key == limen::inputs::kbm::enums::G ) return limen::inputs::kbm::states::G;
	else if ( key == limen::inputs::kbm::enums::H ) return limen::inputs::kbm::states::H;
	else if ( key == limen::inputs::kbm::enums::J ) return limen::inputs::kbm::states::J;
	else if ( key == limen::inputs::kbm::enums::K ) return limen::inputs::kbm::states::K;
	else if ( key == limen::inputs::kbm::enums::L ) return limen::inputs::kbm::states::L;
	else if ( key == limen::inputs::kbm::enums::Z ) return limen::inputs::kbm::states::Z;
	else if ( key == limen::inputs::kbm::enums::X ) return limen::inputs::kbm::states::X;
	else if ( key == limen::inputs::kbm::enums::C ) return limen::inputs::kbm::states::C;
	else if ( key == limen::inputs::kbm::enums::V ) return limen::inputs::kbm::states::V;
	else if ( key == limen::inputs::kbm::enums::B ) return limen::inputs::kbm::states::B;
	else if ( key == limen::inputs::kbm::enums::N ) return limen::inputs::kbm::states::N;
	else if ( key == limen::inputs::kbm::enums::M ) return limen::inputs::kbm::states::M;
	else if ( key == limen::inputs::kbm::enums::Num1 ) return limen::inputs::kbm::states::Num1;
	else if ( key == limen::inputs::kbm::enums::Num2 ) return limen::inputs::kbm::states::Num2;
	else if ( key == limen::inputs::kbm::enums::Num3 ) return limen::inputs::kbm::states::Num3;
	else if ( key == limen::inputs::kbm::enums::Num4 ) return limen::inputs::kbm::states::Num4;
	else if ( key == limen::inputs::kbm::enums::Num5 ) return limen::inputs::kbm::states::Num5;
	else if ( key == limen::inputs::kbm::enums::Num6 ) return limen::inputs::kbm::states::Num6;
	else if ( key == limen::inputs::kbm::enums::Num7 ) return limen::inputs::kbm::states::Num7;
	else if ( key == limen::inputs::kbm::enums::Num8 ) return limen::inputs::kbm::states::Num8;
	else if ( key == limen::inputs::kbm::enums::Num9 ) return limen::inputs::kbm::states::Num9;
	else if ( key == limen::inputs::kbm::enums::Num0 ) return limen::inputs::kbm::states::Num0;
	else if ( key == limen::inputs::kbm::enums::Mouse1 ) return limen::inputs::kbm::states::Mouse1;
	else if ( key == limen::inputs::kbm::enums::Mouse2 ) return limen::inputs::kbm::states::Mouse2;
	else if ( key == limen::inputs::kbm::enums::Mouse3 ) return limen::inputs::kbm::states::Mouse3;

	limen::controller::Kind kind; const pod::Control* control = NULL;
	if ( !limen::controller::parse( key, kind, control ) ) return false;
	for ( const auto& device : limen::controller::list() ) if ( device.connected && device.kind == kind && limen::controller::down( device, *control ) ) return true;
	return false;
}
limen::inputs::analog_t limen::inputs::analog( const limen::stl::string& key ) {
	if ( key == limen::inputs::kbm::enums::MouseWheel ) return limen::inputs::kbm::states::MouseWheel;

	limen::controller::Kind kind; const pod::Control* control = NULL;
	if ( !limen::controller::parse( key, kind, control ) ) return 0.0f;
	analog_t furthest = 0.0f;
	for ( const auto& device : limen::controller::list() ) {
		if ( !device.connected || device.kind != kind ) continue;
		const analog_t value = limen::controller::value( device, *control );
		if ( std::fabs( value ) > std::fabs( furthest ) ) furthest = value;
	}
	return furthest;
}
limen::inputs::analog2_t limen::inputs::analog2( const limen::stl::string& key ) {
	if ( key == limen::inputs::kbm::enums::Mouse ) return limen::inputs::kbm::states::Mouse;

	limen::controller::Kind kind; const pod::Control* control = NULL;
	if ( !limen::controller::parse( key, kind, control ) ) return {};
	analog2_t furthest = {};
	for ( const auto& device : limen::controller::list() ) {
		if ( !device.connected || device.kind != kind ) continue;
		const analog2_t value = limen::controller::stick( device, *control );
		if ( limen::vector::magnitude( value ) > limen::vector::magnitude( furthest ) ) furthest = value;
	}
	return furthest;
}

limen::inputs::key_t limen::inputs::nameToEnum( limen::stl::string key ) {
	key = limen::string::lowercase( key );
	if ( key == "lshift" ) return limen::inputs::kbm::enums::LShift;
	else if ( key == "rshift" ) return limen::inputs::kbm::enums::RShift;
	else if ( key == "lcontrol" ) return limen::inputs::kbm::enums::LControl;
	else if ( key == "rcontrol" ) return limen::inputs::kbm::enums::RControl;
	else if ( key == "lalt" ) return limen::inputs::kbm::enums::LAlt;
	else if ( key == "ralt" ) return limen::inputs::kbm::enums::RAlt;
	else if ( key == "lsystem" ) return limen::inputs::kbm::enums::LSystem;
	else if ( key == "rsystem" ) return limen::inputs::kbm::enums::RSystem;
	else if ( key == "menu" ) return limen::inputs::kbm::enums::Menu;
	else if ( key == "semicolon" ) return limen::inputs::kbm::enums::SemiColon;
	else if ( key == "slash" ) return limen::inputs::kbm::enums::Slash;
	else if ( key == "equal" ) return limen::inputs::kbm::enums::Equal;
	else if ( key == "dash" ) return limen::inputs::kbm::enums::Dash;
	else if ( key == "lbracket" ) return limen::inputs::kbm::enums::LBracket;
	else if ( key == "rbracket" ) return limen::inputs::kbm::enums::RBracket;
	else if ( key == "comma" ) return limen::inputs::kbm::enums::Comma;
	else if ( key == "period" ) return limen::inputs::kbm::enums::Period;
	else if ( key == "quote" ) return limen::inputs::kbm::enums::Quote;
	else if ( key == "backslash" ) return limen::inputs::kbm::enums::BackSlash;
	else if ( key == "tilde" ) return limen::inputs::kbm::enums::Tilde;
	else if ( key == "escape" ) return limen::inputs::kbm::enums::Escape;
	else if ( key == "space" ) return limen::inputs::kbm::enums::Space;
	else if ( key == "enter" ) return limen::inputs::kbm::enums::Enter;
	else if ( key == "backspace" ) return limen::inputs::kbm::enums::BackSpace;
	else if ( key == "tab" ) return limen::inputs::kbm::enums::Tab;
	else if ( key == "pageup" ) return limen::inputs::kbm::enums::PageUp;
	else if ( key == "pagedown" ) return limen::inputs::kbm::enums::PageDown;
	else if ( key == "end" ) return limen::inputs::kbm::enums::End;
	else if ( key == "home" ) return limen::inputs::kbm::enums::Home;
	else if ( key == "insert" ) return limen::inputs::kbm::enums::Insert;
	else if ( key == "delete" ) return limen::inputs::kbm::enums::Delete;
	else if ( key == "add" ) return limen::inputs::kbm::enums::Add;
	else if ( key == "subtract" ) return limen::inputs::kbm::enums::Subtract;
	else if ( key == "multiply" ) return limen::inputs::kbm::enums::Multiply;
	else if ( key == "divide" ) return limen::inputs::kbm::enums::Divide;
	else if ( key == "pause" ) return limen::inputs::kbm::enums::Pause;
	else if ( key == "f1" ) return limen::inputs::kbm::enums::F1;
	else if ( key == "f2" ) return limen::inputs::kbm::enums::F2;
	else if ( key == "f3" ) return limen::inputs::kbm::enums::F3;
	else if ( key == "f4" ) return limen::inputs::kbm::enums::F4;
	else if ( key == "f5" ) return limen::inputs::kbm::enums::F5;
	else if ( key == "f6" ) return limen::inputs::kbm::enums::F6;
	else if ( key == "f7" ) return limen::inputs::kbm::enums::F7;
	else if ( key == "f8" ) return limen::inputs::kbm::enums::F8;
	else if ( key == "f9" ) return limen::inputs::kbm::enums::F9;
	else if ( key == "f10" ) return limen::inputs::kbm::enums::F10;
	else if ( key == "f11" ) return limen::inputs::kbm::enums::F11;
	else if ( key == "f12" ) return limen::inputs::kbm::enums::F12;
	else if ( key == "f13" ) return limen::inputs::kbm::enums::F13;
	else if ( key == "f14" ) return limen::inputs::kbm::enums::F14;
	else if ( key == "f15" ) return limen::inputs::kbm::enums::F15;
	else if ( key == "left" ) return limen::inputs::kbm::enums::Left;
	else if ( key == "right" ) return limen::inputs::kbm::enums::Right;
	else if ( key == "up" ) return limen::inputs::kbm::enums::Up;
	else if ( key == "down" ) return limen::inputs::kbm::enums::Down;
	else if ( key == "numpad0" ) return limen::inputs::kbm::enums::Numpad0;
	else if ( key == "numpad1" ) return limen::inputs::kbm::enums::Numpad1;
	else if ( key == "numpad2" ) return limen::inputs::kbm::enums::Numpad2;
	else if ( key == "numpad3" ) return limen::inputs::kbm::enums::Numpad3;
	else if ( key == "numpad4" ) return limen::inputs::kbm::enums::Numpad4;
	else if ( key == "numpad5" ) return limen::inputs::kbm::enums::Numpad5;
	else if ( key == "numpad6" ) return limen::inputs::kbm::enums::Numpad6;
	else if ( key == "numpad7" ) return limen::inputs::kbm::enums::Numpad7;
	else if ( key == "numpad8" ) return limen::inputs::kbm::enums::Numpad8;
	else if ( key == "numpad9" ) return limen::inputs::kbm::enums::Numpad9;
	else if ( key == "q" ) return limen::inputs::kbm::enums::Q;
	else if ( key == "w" ) return limen::inputs::kbm::enums::W;
	else if ( key == "e" ) return limen::inputs::kbm::enums::E;
	else if ( key == "r" ) return limen::inputs::kbm::enums::R;
	else if ( key == "t" ) return limen::inputs::kbm::enums::T;
	else if ( key == "y" ) return limen::inputs::kbm::enums::Y;
	else if ( key == "u" ) return limen::inputs::kbm::enums::U;
	else if ( key == "i" ) return limen::inputs::kbm::enums::I;
	else if ( key == "o" ) return limen::inputs::kbm::enums::O;
	else if ( key == "p" ) return limen::inputs::kbm::enums::P;
	else if ( key == "a" ) return limen::inputs::kbm::enums::A;
	else if ( key == "s" ) return limen::inputs::kbm::enums::S;
	else if ( key == "d" ) return limen::inputs::kbm::enums::D;
	else if ( key == "f" ) return limen::inputs::kbm::enums::F;
	else if ( key == "g" ) return limen::inputs::kbm::enums::G;
	else if ( key == "h" ) return limen::inputs::kbm::enums::H;
	else if ( key == "j" ) return limen::inputs::kbm::enums::J;
	else if ( key == "k" ) return limen::inputs::kbm::enums::K;
	else if ( key == "l" ) return limen::inputs::kbm::enums::L;
	else if ( key == "z" ) return limen::inputs::kbm::enums::Z;
	else if ( key == "x" ) return limen::inputs::kbm::enums::X;
	else if ( key == "c" ) return limen::inputs::kbm::enums::C;
	else if ( key == "v" ) return limen::inputs::kbm::enums::V;
	else if ( key == "b" ) return limen::inputs::kbm::enums::B;
	else if ( key == "n" ) return limen::inputs::kbm::enums::N;
	else if ( key == "m" ) return limen::inputs::kbm::enums::M;
	else if ( key == "num1" ) return limen::inputs::kbm::enums::Num1;
	else if ( key == "num2" ) return limen::inputs::kbm::enums::Num2;
	else if ( key == "num3" ) return limen::inputs::kbm::enums::Num3;
	else if ( key == "num4" ) return limen::inputs::kbm::enums::Num4;
	else if ( key == "num5" ) return limen::inputs::kbm::enums::Num5;
	else if ( key == "num6" ) return limen::inputs::kbm::enums::Num6;
	else if ( key == "num7" ) return limen::inputs::kbm::enums::Num7;
	else if ( key == "num8" ) return limen::inputs::kbm::enums::Num8;
	else if ( key == "num9" ) return limen::inputs::kbm::enums::Num9;
	else if ( key == "num0" ) return limen::inputs::kbm::enums::Num0;
	else if ( key == "mouse1" ) return limen::inputs::kbm::enums::Mouse1;
	else if ( key == "mouse2" ) return limen::inputs::kbm::enums::Mouse2;
	else if ( key == "mouse3" ) return limen::inputs::kbm::enums::Mouse3;
	else if ( key == "mousewheel" ) return limen::inputs::kbm::enums::MouseWheel;
	else if ( key == "mouse" ) return limen::inputs::kbm::enums::Mouse;

	return 0;
}

namespace {
	std::mutex eventsMutex;
	limen::stl::vector<limen::inputs::Event> pending, current;
	limen::stl::unordered_map<limen::stl::string, bool> keysDown; // by name, from the events: a press of one that is down is a repeat
	std::atomic<const void*> owner{ NULL };
	std::atomic<bool> ownsMouse{ true };

	// the backends name some keys their own way (X11's keysyms)
	limen::stl::string normalize( const limen::stl::string& name ) {
		if ( name == "grave" || name == "asciitilde" || name == "dead_grave" ) return "Tilde";
		if ( name == "Prior" ) return "PageUp";
		if ( name == "Next" ) return "PageDown";
		if ( name == "KP_Enter" || name == "Return" ) return "Enter";
		if ( name == "ISO_Left_Tab" ) return "Tab";
		if ( name == "KP_Delete" ) return "Delete";
		return name;
	}
}

void limen::inputs::initialize() {
	static bool listening = false;
	if ( listening ) return;
	listening = true;
	limen::hook::add( "window:Key", []( pod::payloads::windowKey& payload ){
		Event event; event.type = Event::KEY; event.text = ::normalize( payload.key.code ); event.pressed = payload.key.state == -1;
		event.shift = payload.key.modifier.shift; event.ctrl = payload.key.modifier.ctrl; event.alt = payload.key.modifier.alt;
		limen::inputs::push( event );
	});
	limen::hook::add( "window:Text.Entered", []( pod::payloads::windowTextEntered& payload ){
		Event event; event.type = Event::TEXT; event.text = payload.text.unicode;
		limen::inputs::push( event );
	});
}
void limen::inputs::push( const Event& event ) {
	Event kept = event;
	if ( kept.type == Event::TEXT ) {
		// control characters (backspace, enter, escape...) come as keys
		kept.text.clear();
		for ( char c : event.text ) if ( (uint8_t) c >= 32 && c != 127 ) kept.text += c;
		if ( kept.text.empty() ) return;
	}
	std::lock_guard<std::mutex> lock( ::eventsMutex );
	if ( kept.type == Event::KEY ) {
		auto& held = ::keysDown[kept.text];
		kept.repeat = kept.pressed && held;
		held = kept.pressed;
	}
	::pending.emplace_back( kept );
	if ( ::pending.size() > 256 ) ::pending.erase( ::pending.begin(), ::pending.begin() + ( ::pending.size() - 256 ) ); // nobody took them
}
namespace {
	// every key and button that something reads as held
	limen::stl::vector<limen::inputs::state_t*>& held() {
		using namespace limen::inputs::kbm::states;
		static limen::stl::vector<limen::inputs::state_t*> keys = {
			&LShift, &RShift, &LAlt, &RAlt, &LControl, &RControl, &LSystem, &RSystem, &Menu, &SemiColon, &Slash, &Equal, &Dash, &LBracket, &RBracket, &Comma, &Period, &Quote,
			&BackSlash, &Tilde, &Escape, &Space, &Enter, &BackSpace, &Tab, &PageUp, &PageDown, &End, &Home, &Insert, &Delete, &Add, &Subtract, &Multiply, &Divide, &Pause,
			&F1, &F2, &F3, &F4, &F5, &F6, &F7, &F8, &F9, &F10, &F11, &F12, &F13, &F14, &F15, &Left, &Right, &Up, &Down,
			&Numpad0, &Numpad1, &Numpad2, &Numpad3, &Numpad4, &Numpad5, &Numpad6, &Numpad7, &Numpad8, &Numpad9,
			&Q, &W, &E, &R, &T, &Y, &U, &I, &O, &P, &A, &S, &D, &F, &G, &H, &J, &K, &L, &Z, &X, &C, &V, &B, &N, &M,
			&Num1, &Num2, &Num3, &Num4, &Num5, &Num6, &Num7, &Num8, &Num9, &Num0, &Mouse1, &Mouse2, &Mouse3,
		};
		return keys;
	}
	limen::stl::vector<bool> down, swallowed, hidden; // held when last seen by the one with focus; held when it let go (released before they count again); hidden from this frame
	bool masked = false;
}
void limen::inputs::frame() {
	{
		std::lock_guard<std::mutex> lock( ::eventsMutex );
		::current.swap( ::pending );
		::pending.clear();
		// a release that never came (focus lost, a remote desktop's keys) would leave a key down for good: what the states say is up is up
		for ( auto& [ name, held ] : ::keysDown ) {
			if ( !held ) continue;
			const auto canonical = limen::inputs::nameToEnum( name ); // (X11 names letters in lower case)
			if ( canonical && !limen::inputs::key( limen::stl::string( canonical ) ) ) held = false;
		}
	}
	::capture();
	auto& keys = ::held();
	::down.resize( keys.size(), false ); ::swallowed.resize( keys.size(), false ); ::hidden.assign( keys.size(), false );
	const bool owned = ::owner.load() != NULL;
	const bool mouse = owned && ::ownsMouse.load();
	using namespace limen::inputs::kbm::states;
	for ( size_t i = 0; i < keys.size(); ++i ) {
		const bool focused = owned && ( mouse || ( keys[i] != &Mouse1 && keys[i] != &Mouse2 && keys[i] != &Mouse3 ) );
		if ( focused ) ::down[i] = *keys[i];
		else if ( owned ) ::down[i] = false; // (not swallowed when it is given back)
		// something has the keyboard, or the key was held when it was given back (the Escape that closed the console): not held for this frame
		else if ( ::swallowed[i] && !*keys[i] ) ::swallowed[i] = false;
		if ( ( focused || ::swallowed[i] ) && *keys[i] ) { ::hidden[i] = true; *keys[i] = false; ::masked = true; }
	}
	if ( mouse ) {
		limen::inputs::kbm::states::Mouse = {};
		limen::inputs::kbm::states::MouseWheel = 0.0f;
	}
	::runBinds();
}
namespace {
	bool looked = false;
}
void limen::inputs::look( const analog2_t& delta ) { limen::inputs::kbm::states::Mouse = delta; ::looked = true; }
namespace { bool wheeled = false; }
bool limen::inputs::wheelTaken = false;
bool limen::inputs::wheelOver = false;
void limen::inputs::wheel( float notches ) { limen::inputs::kbm::states::MouseWheel = notches * 120.0f; ::wheeled = true; } // (a notch is 120)
void limen::inputs::endFrame() {
	if ( ::looked ) { limen::inputs::kbm::states::Mouse = {}; ::looked = false; }
	if ( ::wheeled ) { limen::inputs::kbm::states::MouseWheel = 0.0f; ::wheeled = false; }
	if ( !::masked ) return;
	::masked = false;
	auto& keys = ::held();
	for ( size_t i = 0; i < keys.size() && i < ::hidden.size(); ++i ) if ( ::hidden[i] ) *keys[i] = true;
}
const limen::stl::vector<limen::inputs::Event>& limen::inputs::events() { return ::current; }
void limen::inputs::focus( const void* owner, bool mouse ) { ::ownsMouse = mouse; ::owner = owner; }
void limen::inputs::release( const void* owner ) { const void* expected = owner; if ( ::owner.compare_exchange_strong( expected, NULL ) ) ::swallowed = ::down; }
const void* limen::inputs::focused() { return ::owner.load(); }

// binds
namespace {
	// what a bind can be of: a key or a mouse button, or a controller's control on any connected device of its kind (pad.south; a trigger past half way)
	struct Source {
		limen::stl::string name;
		limen::inputs::state_t* state = NULL;
		uint8_t kind = limen::controller::KINDS; // a controller's
		const pod::Control* control = NULL;
	};
	// the wheel's turns as keys, down for the frame it turns (Source's MWHEELUP, MWHEELDOWN: the next and last weapon)
	limen::inputs::state_t wheelUp = false, wheelDown = false;
	limen::stl::vector<Source> made() {
		using namespace limen::inputs;
		#define LIMEN_KBM(N) Source{ #N, &kbm::states::N }
		limen::stl::vector<Source> list = {
			LIMEN_KBM(LShift), LIMEN_KBM(RShift), LIMEN_KBM(LAlt), LIMEN_KBM(RAlt), LIMEN_KBM(LControl), LIMEN_KBM(RControl), LIMEN_KBM(LSystem), LIMEN_KBM(RSystem), LIMEN_KBM(Menu),
			LIMEN_KBM(SemiColon), LIMEN_KBM(Slash), LIMEN_KBM(Equal), LIMEN_KBM(Dash), LIMEN_KBM(LBracket), LIMEN_KBM(RBracket), LIMEN_KBM(Comma), LIMEN_KBM(Period), LIMEN_KBM(Quote),
			LIMEN_KBM(BackSlash), LIMEN_KBM(Tilde), LIMEN_KBM(Escape), LIMEN_KBM(Space), LIMEN_KBM(Enter), LIMEN_KBM(BackSpace), LIMEN_KBM(Tab), LIMEN_KBM(PageUp), LIMEN_KBM(PageDown),
			LIMEN_KBM(End), LIMEN_KBM(Home), LIMEN_KBM(Insert), LIMEN_KBM(Delete), LIMEN_KBM(Add), LIMEN_KBM(Subtract), LIMEN_KBM(Multiply), LIMEN_KBM(Divide), LIMEN_KBM(Pause), LIMEN_KBM(F1),
			LIMEN_KBM(F2), LIMEN_KBM(F3), LIMEN_KBM(F4), LIMEN_KBM(F5), LIMEN_KBM(F6), LIMEN_KBM(F7), LIMEN_KBM(F8), LIMEN_KBM(F9), LIMEN_KBM(F10), LIMEN_KBM(F11), LIMEN_KBM(F12), LIMEN_KBM(F13),
			LIMEN_KBM(F14), LIMEN_KBM(F15), LIMEN_KBM(Left), LIMEN_KBM(Right), LIMEN_KBM(Up), LIMEN_KBM(Down), LIMEN_KBM(Numpad0), LIMEN_KBM(Numpad1), LIMEN_KBM(Numpad2), LIMEN_KBM(Numpad3),
			LIMEN_KBM(Numpad4), LIMEN_KBM(Numpad5), LIMEN_KBM(Numpad6), LIMEN_KBM(Numpad7), LIMEN_KBM(Numpad8), LIMEN_KBM(Numpad9), LIMEN_KBM(Q), LIMEN_KBM(W), LIMEN_KBM(E), LIMEN_KBM(R),
			LIMEN_KBM(T), LIMEN_KBM(Y), LIMEN_KBM(U), LIMEN_KBM(I), LIMEN_KBM(O), LIMEN_KBM(P), LIMEN_KBM(A), LIMEN_KBM(S), LIMEN_KBM(D), LIMEN_KBM(F), LIMEN_KBM(G), LIMEN_KBM(H), LIMEN_KBM(J),
			LIMEN_KBM(K), LIMEN_KBM(L), LIMEN_KBM(Z), LIMEN_KBM(X), LIMEN_KBM(C), LIMEN_KBM(V), LIMEN_KBM(B), LIMEN_KBM(N), LIMEN_KBM(M), LIMEN_KBM(Num1), LIMEN_KBM(Num2), LIMEN_KBM(Num3),
			LIMEN_KBM(Num4), LIMEN_KBM(Num5), LIMEN_KBM(Num6), LIMEN_KBM(Num7), LIMEN_KBM(Num8), LIMEN_KBM(Num9), LIMEN_KBM(Num0), LIMEN_KBM(Mouse1), LIMEN_KBM(Mouse2), LIMEN_KBM(Mouse3),
			Source{ "MWheelUp", &::wheelUp }, Source{ "MWheelDown", &::wheelDown },
		};
		#undef LIMEN_KBM
		for ( uint8_t kind = 0; kind < limen::controller::KINDS; ++kind ) for ( const auto& control : limen::controller::controls( (limen::controller::Kind) kind ) ) {
			list.emplace_back( Source{ limen::stl::string( limen::controller::name( (limen::controller::Kind) kind ) ) + "." + control.name, NULL, kind, &control } );
		}
		return list;
	}
	const limen::stl::vector<Source>& sources() { static const auto list = ::made(); return list; }

	std::mutex bindsMutex;
	limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> given; // the keys' and the hands' binds, as bind() had them
	limen::stl::vector<pod::BindingSet> sets;
	limen::stl::string padSet; // input.pad.set: every pad's ("": each its own)
	// each set's sticks, by role
	struct Role { limen::stl::string set, role; const pod::Control* stick = NULL; float deadzone = 0; };
	limen::stl::vector<Role> roles;

	// the binding set a pad binds by: input.pad.set's, else the one its backend chose for it, else the platform's
	const char* fallbackSet() {
	#if LIMEN_ENV_DREAMCAST
		return "dreamcast";
	#else
		return "standard";
	#endif
	}
	const char* setOf( const pod::Controller& pad ) {
		if ( !::padSet.empty() ) return ::padSet.c_str();
		return pad.set[0] ? pad.set : ::fallbackSet();
	}
	// a key's state; a control on any connected device of its kind (a pad's: of those binding by `set`, when one is given; under bindsMutex)
	bool isDown( const Source& source, const char* set = NULL ) {
		if ( !source.control ) return source.state && *source.state;
		for ( const auto& device : limen::controller::list() ) {
			if ( !device.connected || device.kind != source.kind ) continue;
			if ( set && std::strcmp( ::setOf( device ), set ) != 0 ) continue;
			if ( limen::controller::down( device, *source.control ) ) return true;
		}
		return false;
	}

	struct Bind {
		const Source* source = NULL;
		limen::stl::string set; // a pad's: the binding set it is of
		limen::stl::vector<limen::stl::string> commands;
		bool held = false;
	};
	limen::stl::vector<Bind> bound;
	limen::stl::unordered_map<limen::stl::string, int> actions; // how many of its keys hold each (counted each frame; read while the frame ticks)
	limen::stl::vector<bool> rawWas;
	limen::stl::string pressedNow;

	// before what has focus hides them: the one that went down
	void capture() {
		const auto& list = ::sources();
		::rawWas.resize( list.size(), false );
		::pressedNow.clear();
		for ( size_t i = 0; i < list.size(); ++i ) {
			const bool now = ::isDown( list[i] );
			if ( now && !::rawWas[i] && ::pressedNow.empty() ) ::pressedNow = list[i].name;
			::rawWas[i] = now;
		}
	}
	// pressed: its commands run (an action's held while it is)
	void runBinds() {
		const float turned = limen::inputs::wheelTaken || limen::inputs::wheelOver ? 0.0f : limen::inputs::kbm::states::MouseWheel;
		::wheelUp = turned > 0.0f; ::wheelDown = turned < 0.0f;
		limen::stl::vector<limen::stl::string> run;
		{
			std::lock_guard<std::mutex> lock( ::bindsMutex );
			for ( auto& [ name, count ] : ::actions ) count = 0;
			for ( auto& bind : ::bound ) {
				const bool now = ::isDown( *bind.source, bind.set.empty() ? NULL : bind.set.c_str() );
				if ( now && !bind.held ) for ( auto& command : bind.commands ) if ( command[0] != '+' ) run.emplace_back( command );
				bind.held = now;
				if ( now ) for ( auto& command : bind.commands ) if ( command[0] == '+' ) ++::actions[command.substr( 1 )];
			}
			if ( limen::inputs::framed ) {
				limen::inputs::BindsFrame frame;
				for ( const auto& [ name, count ] : ::actions ) if ( count > 0 ) frame.held.emplace_back( name );
				std::sort( frame.held.begin(), frame.held.end() );
				frame.run = run;
				if ( limen::inputs::framed( frame ) ) {
					for ( auto& [ name, count ] : ::actions ) count = 0;
					for ( const auto& name : frame.held ) ++::actions[name];
					run = std::move( frame.run );
				}
			}
		}
		for ( auto& command : run ) limen::console::execute( command );
	}
}
bool (*limen::inputs::framed)( limen::inputs::BindsFrame& ) = NULL;
bool limen::inputs::bindable( const limen::stl::string& key, limen::stl::string* canonical ) {
	const auto lower = limen::string::lowercase( key );
	for ( const auto& source : ::sources() ) if ( limen::string::lowercase( source.name ) == lower ) { if ( canonical ) *canonical = source.name; return true; }
	return false;
}
void limen::inputs::bind( const limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>>& binds, const limen::stl::vector<pod::BindingSet>& sets, const limen::stl::string& padSet ) {
	limen::stl::vector<Bind> parsed;
	// a pad's are a binding set's, the rest are not
	const auto parse = [&]( const limen::stl::string& key, const limen::stl::string& line, const limen::stl::string& set ) {
		Bind bind; bind.set = set;
		const auto lower = limen::string::lowercase( key );
		for ( const auto& source : ::sources() ) if ( limen::string::lowercase( source.name ) == lower ) { bind.source = &source; break; }
		if ( !bind.source ) { LIMEN_MSG_WARNING( "binds: no key or button is named {}", key ); return; }
		const bool pad = bind.source->kind == limen::controller::PAD;
		if ( pad && set.empty() ) { LIMEN_MSG_WARNING( "binds: {} is a pad's, bound by a binding set (input.sets)", key ); return; }
		if ( !pad && !set.empty() ) { LIMEN_MSG_WARNING( "binds: {} is not a pad's, in the binding set {}", key, set ); return; }
		for ( auto& command : limen::string::split( line, ";" ) ) { auto trimmed = limen::string::trim( command ); if ( !trimmed.empty() ) bind.commands.emplace_back( trimmed ); }
		if ( !bind.commands.empty() ) parsed.emplace_back( std::move( bind ) );
	};
	for ( const auto& [ key, line ] : binds ) parse( key, line, "" );
	limen::stl::vector<Role> roles;
	for ( const auto& set : sets ) {
		for ( const auto& [ key, line ] : set.binds ) parse( key, line, set.name );
		for ( const auto& [ role, stick ] : set.sticks ) {
			const auto* control = limen::controller::find( limen::controller::PAD, stick );
			if ( !control || control->axes != 2 ) { if ( !stick.empty() ) LIMEN_MSG_WARNING( "binds: the binding set {} has no stick {} to {}", set.name, stick, role ); continue; }
			roles.emplace_back( Role{ set.name, role, control, std::clamp( set.deadzone, 0.0f, 0.95f ) } );
		}
	}
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	::given = binds; ::sets = sets; ::padSet = padSet; ::roles = std::move( roles );
	for ( auto& bind : parsed ) bind.held = ::isDown( *bind.source, bind.set.empty() ? NULL : bind.set.c_str() ); // (one held as it is bound is not a press)
	::bound = std::move( parsed );
}
limen::inputs::state_t limen::inputs::action( const limen::stl::string& name ) {
	auto it = ::actions.find( name );
	return it != ::actions.end() && it->second > 0;
}
limen::stl::string limen::inputs::pressed() { return ::pressedNow; }

limen::stl::string limen::inputs::set() {
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	if ( const auto* pad = limen::controller::first( limen::controller::PAD ) ) return ::setOf( *pad );
	return ::padSet.empty() ? ::fallbackSet() : ::padSet;
}
limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> limen::inputs::binds() {
	const auto inUse = limen::inputs::set();
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	auto list = ::given;
	for ( const auto& set : ::sets ) if ( set.name == inUse ) list.insert( list.end(), set.binds.begin(), set.binds.end() );
	return list;
}
limen::stl::string limen::inputs::setting( const limen::stl::string& name ) {
	limen::controller::Kind kind; const pod::Control* control = NULL;
	if ( limen::controller::parse( name, kind, control ) && kind == limen::controller::PAD ) return "input.sets." + limen::inputs::set() + "." + name;
	return "input.binds." + name;
}
limen::stl::string limen::inputs::label( const limen::stl::string& name ) {
	limen::controller::Kind kind; const pod::Control* control = NULL;
	if ( !limen::controller::parse( name, kind, control ) ) return name;
	// the first connected; none, what the platform's would be called
	pod::Controller device; device.kind = kind;
#if LIMEN_ENV_DREAMCAST
	device.labels = limen::controller::DREAMCAST;
#endif
	if ( const auto* first = limen::controller::first( kind ) ) device = *first;
	const limen::stl::string text = limen::controller::label( device, *control );
	if ( kind == limen::controller::LEFT_HAND ) return "Left " + text;
	if ( kind == limen::controller::RIGHT_HAND ) return "Right " + text;
	return text;
}
limen::inputs::analog2_t limen::inputs::stick( const limen::stl::string& role ) {
	analog2_t sum = {};
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	for ( const auto& device : limen::controller::list() ) {
		if ( !device.connected || device.kind != limen::controller::PAD ) continue;
		const char* set = ::setOf( device );
		for ( const auto& entry : ::roles ) {
			if ( entry.role != role || entry.set != set ) continue;
			const analog2_t value = limen::controller::stick( device, *entry.stick );
			const float length = limen::vector::norm( value );
			if ( length <= entry.deadzone ) continue;
			// past the dead middle: 0 at its edge to 1 at the rim
			sum += value * ( ( std::min( length, 1.0f ) - entry.deadzone ) / ( 1.0f - entry.deadzone ) / length );
		}
	}
	const float length = limen::vector::norm( sum );
	return length > 1.0f ? sum / length : sum;
}
