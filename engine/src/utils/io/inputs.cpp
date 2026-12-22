#include <uf/utils/io/inputs.h>
#include <uf/utils/io/controller.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/window/payloads.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <uf/utils/io/console.h>
#include <uf/utils/io/fmt.h>

namespace {
	void capture();
	void runBinds();
}

uf::inputs::state_t uf::inputs::kbm::states::LShift = false;
uf::inputs::state_t uf::inputs::kbm::states::RShift = false;
uf::inputs::state_t uf::inputs::kbm::states::LAlt = false;
uf::inputs::state_t uf::inputs::kbm::states::RAlt = false;
uf::inputs::state_t uf::inputs::kbm::states::LControl = false;
uf::inputs::state_t uf::inputs::kbm::states::RControl = false;
uf::inputs::state_t uf::inputs::kbm::states::LSystem = false;
uf::inputs::state_t uf::inputs::kbm::states::RSystem = false;
uf::inputs::state_t uf::inputs::kbm::states::Menu = false;
uf::inputs::state_t uf::inputs::kbm::states::SemiColon = false;
uf::inputs::state_t uf::inputs::kbm::states::Slash = false;
uf::inputs::state_t uf::inputs::kbm::states::Equal = false;
uf::inputs::state_t uf::inputs::kbm::states::Dash = false;
uf::inputs::state_t uf::inputs::kbm::states::LBracket = false;
uf::inputs::state_t uf::inputs::kbm::states::RBracket = false;
uf::inputs::state_t uf::inputs::kbm::states::Comma = false;
uf::inputs::state_t uf::inputs::kbm::states::Period = false;
uf::inputs::state_t uf::inputs::kbm::states::Quote = false;
uf::inputs::state_t uf::inputs::kbm::states::BackSlash = false;
uf::inputs::state_t uf::inputs::kbm::states::Tilde = false;
uf::inputs::state_t uf::inputs::kbm::states::Escape = false;
uf::inputs::state_t uf::inputs::kbm::states::Space = false;
uf::inputs::state_t uf::inputs::kbm::states::Enter = false;
uf::inputs::state_t uf::inputs::kbm::states::BackSpace = false;
uf::inputs::state_t uf::inputs::kbm::states::Tab = false;
uf::inputs::state_t uf::inputs::kbm::states::PageUp = false;
uf::inputs::state_t uf::inputs::kbm::states::PageDown = false;
uf::inputs::state_t uf::inputs::kbm::states::End = false;
uf::inputs::state_t uf::inputs::kbm::states::Home = false;
uf::inputs::state_t uf::inputs::kbm::states::Insert = false;
uf::inputs::state_t uf::inputs::kbm::states::Delete = false;
uf::inputs::state_t uf::inputs::kbm::states::Add = false;
uf::inputs::state_t uf::inputs::kbm::states::Subtract = false;
uf::inputs::state_t uf::inputs::kbm::states::Multiply = false;
uf::inputs::state_t uf::inputs::kbm::states::Divide = false;
uf::inputs::state_t uf::inputs::kbm::states::Pause = false;
uf::inputs::state_t uf::inputs::kbm::states::F1 = false;
uf::inputs::state_t uf::inputs::kbm::states::F2 = false;
uf::inputs::state_t uf::inputs::kbm::states::F3 = false;
uf::inputs::state_t uf::inputs::kbm::states::F4 = false;
uf::inputs::state_t uf::inputs::kbm::states::F5 = false;
uf::inputs::state_t uf::inputs::kbm::states::F6 = false;
uf::inputs::state_t uf::inputs::kbm::states::F7 = false;
uf::inputs::state_t uf::inputs::kbm::states::F8 = false;
uf::inputs::state_t uf::inputs::kbm::states::F9 = false;
uf::inputs::state_t uf::inputs::kbm::states::F10 = false;
uf::inputs::state_t uf::inputs::kbm::states::F11 = false;
uf::inputs::state_t uf::inputs::kbm::states::F12 = false;
uf::inputs::state_t uf::inputs::kbm::states::F13 = false;
uf::inputs::state_t uf::inputs::kbm::states::F14 = false;
uf::inputs::state_t uf::inputs::kbm::states::F15 = false;
uf::inputs::state_t uf::inputs::kbm::states::Left = false;
uf::inputs::state_t uf::inputs::kbm::states::Right = false;
uf::inputs::state_t uf::inputs::kbm::states::Up = false;
uf::inputs::state_t uf::inputs::kbm::states::Down = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad0 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad1 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad2 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad3 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad4 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad5 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad6 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad7 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad8 = false;
uf::inputs::state_t uf::inputs::kbm::states::Numpad9 = false;
uf::inputs::state_t uf::inputs::kbm::states::Q = false;
uf::inputs::state_t uf::inputs::kbm::states::W = false;
uf::inputs::state_t uf::inputs::kbm::states::E = false;
uf::inputs::state_t uf::inputs::kbm::states::R = false;
uf::inputs::state_t uf::inputs::kbm::states::T = false;
uf::inputs::state_t uf::inputs::kbm::states::Y = false;
uf::inputs::state_t uf::inputs::kbm::states::U = false;
uf::inputs::state_t uf::inputs::kbm::states::I = false;
uf::inputs::state_t uf::inputs::kbm::states::O = false;
uf::inputs::state_t uf::inputs::kbm::states::P = false;
uf::inputs::state_t uf::inputs::kbm::states::A = false;
uf::inputs::state_t uf::inputs::kbm::states::S = false;
uf::inputs::state_t uf::inputs::kbm::states::D = false;
uf::inputs::state_t uf::inputs::kbm::states::F = false;
uf::inputs::state_t uf::inputs::kbm::states::G = false;
uf::inputs::state_t uf::inputs::kbm::states::H = false;
uf::inputs::state_t uf::inputs::kbm::states::J = false;
uf::inputs::state_t uf::inputs::kbm::states::K = false;
uf::inputs::state_t uf::inputs::kbm::states::L = false;
uf::inputs::state_t uf::inputs::kbm::states::Z = false;
uf::inputs::state_t uf::inputs::kbm::states::X = false;
uf::inputs::state_t uf::inputs::kbm::states::C = false;
uf::inputs::state_t uf::inputs::kbm::states::V = false;
uf::inputs::state_t uf::inputs::kbm::states::B = false;
uf::inputs::state_t uf::inputs::kbm::states::N = false;
uf::inputs::state_t uf::inputs::kbm::states::M = false;
uf::inputs::state_t uf::inputs::kbm::states::Num1 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num2 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num3 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num4 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num5 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num6 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num7 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num8 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num9 = false;
uf::inputs::state_t uf::inputs::kbm::states::Num0 = false;

uf::inputs::analog2_t uf::inputs::kbm::states::Mouse = {};
uf::inputs::state_t uf::inputs::kbm::states::Mouse1 = false;
uf::inputs::state_t uf::inputs::kbm::states::Mouse2 = false;
uf::inputs::state_t uf::inputs::kbm::states::Mouse3 = false;

uf::inputs::analog_t uf::inputs::kbm::states::MouseWheel = 0.0f;

uf::inputs::state_t uf::inputs::key( const uf::stl::string& key ) {
	if ( key == uf::inputs::kbm::enums::LShift ) return uf::inputs::kbm::states::LShift;
	else if ( key == uf::inputs::kbm::enums::RShift ) return uf::inputs::kbm::states::RShift;
	else if ( key == uf::inputs::kbm::enums::LControl ) return uf::inputs::kbm::states::LControl;
	else if ( key == uf::inputs::kbm::enums::RControl ) return uf::inputs::kbm::states::RControl;
	else if ( key == uf::inputs::kbm::enums::LAlt ) return uf::inputs::kbm::states::LAlt;
	else if ( key == uf::inputs::kbm::enums::RAlt ) return uf::inputs::kbm::states::RAlt;
	else if ( key == uf::inputs::kbm::enums::LSystem ) return uf::inputs::kbm::states::LSystem;
	else if ( key == uf::inputs::kbm::enums::RSystem ) return uf::inputs::kbm::states::RSystem;
	else if ( key == uf::inputs::kbm::enums::Menu ) return uf::inputs::kbm::states::Menu;
	else if ( key == uf::inputs::kbm::enums::SemiColon ) return uf::inputs::kbm::states::SemiColon;
	else if ( key == uf::inputs::kbm::enums::Slash ) return uf::inputs::kbm::states::Slash;
	else if ( key == uf::inputs::kbm::enums::Equal ) return uf::inputs::kbm::states::Equal;
	else if ( key == uf::inputs::kbm::enums::Dash ) return uf::inputs::kbm::states::Dash;
	else if ( key == uf::inputs::kbm::enums::LBracket ) return uf::inputs::kbm::states::LBracket;
	else if ( key == uf::inputs::kbm::enums::RBracket ) return uf::inputs::kbm::states::RBracket;
	else if ( key == uf::inputs::kbm::enums::Comma ) return uf::inputs::kbm::states::Comma;
	else if ( key == uf::inputs::kbm::enums::Period ) return uf::inputs::kbm::states::Period;
	else if ( key == uf::inputs::kbm::enums::Quote ) return uf::inputs::kbm::states::Quote;
	else if ( key == uf::inputs::kbm::enums::BackSlash ) return uf::inputs::kbm::states::BackSlash;
	else if ( key == uf::inputs::kbm::enums::Tilde ) return uf::inputs::kbm::states::Tilde;
	else if ( key == uf::inputs::kbm::enums::Escape ) return uf::inputs::kbm::states::Escape;
	else if ( key == uf::inputs::kbm::enums::Space ) return uf::inputs::kbm::states::Space;
	else if ( key == uf::inputs::kbm::enums::Enter ) return uf::inputs::kbm::states::Enter;
	else if ( key == uf::inputs::kbm::enums::BackSpace ) return uf::inputs::kbm::states::BackSpace;
	else if ( key == uf::inputs::kbm::enums::Tab ) return uf::inputs::kbm::states::Tab;
	else if ( key == uf::inputs::kbm::enums::PageUp ) return uf::inputs::kbm::states::PageUp;
	else if ( key == uf::inputs::kbm::enums::PageDown ) return uf::inputs::kbm::states::PageDown;
	else if ( key == uf::inputs::kbm::enums::End ) return uf::inputs::kbm::states::End;
	else if ( key == uf::inputs::kbm::enums::Home ) return uf::inputs::kbm::states::Home;
	else if ( key == uf::inputs::kbm::enums::Insert ) return uf::inputs::kbm::states::Insert;
	else if ( key == uf::inputs::kbm::enums::Delete ) return uf::inputs::kbm::states::Delete;
	else if ( key == uf::inputs::kbm::enums::Add ) return uf::inputs::kbm::states::Add;
	else if ( key == uf::inputs::kbm::enums::Subtract ) return uf::inputs::kbm::states::Subtract;
	else if ( key == uf::inputs::kbm::enums::Multiply ) return uf::inputs::kbm::states::Multiply;
	else if ( key == uf::inputs::kbm::enums::Divide ) return uf::inputs::kbm::states::Divide;
	else if ( key == uf::inputs::kbm::enums::Pause ) return uf::inputs::kbm::states::Pause;
	else if ( key == uf::inputs::kbm::enums::F1 ) return uf::inputs::kbm::states::F1;
	else if ( key == uf::inputs::kbm::enums::F2 ) return uf::inputs::kbm::states::F2;
	else if ( key == uf::inputs::kbm::enums::F3 ) return uf::inputs::kbm::states::F3;
	else if ( key == uf::inputs::kbm::enums::F4 ) return uf::inputs::kbm::states::F4;
	else if ( key == uf::inputs::kbm::enums::F5 ) return uf::inputs::kbm::states::F5;
	else if ( key == uf::inputs::kbm::enums::F6 ) return uf::inputs::kbm::states::F6;
	else if ( key == uf::inputs::kbm::enums::F7 ) return uf::inputs::kbm::states::F7;
	else if ( key == uf::inputs::kbm::enums::F8 ) return uf::inputs::kbm::states::F8;
	else if ( key == uf::inputs::kbm::enums::F9 ) return uf::inputs::kbm::states::F9;
	else if ( key == uf::inputs::kbm::enums::F10 ) return uf::inputs::kbm::states::F10;
	else if ( key == uf::inputs::kbm::enums::F11 ) return uf::inputs::kbm::states::F11;
	else if ( key == uf::inputs::kbm::enums::F12 ) return uf::inputs::kbm::states::F12;
	else if ( key == uf::inputs::kbm::enums::F13 ) return uf::inputs::kbm::states::F13;
	else if ( key == uf::inputs::kbm::enums::F14 ) return uf::inputs::kbm::states::F14;
	else if ( key == uf::inputs::kbm::enums::F15 ) return uf::inputs::kbm::states::F15;
	else if ( key == uf::inputs::kbm::enums::Left ) return uf::inputs::kbm::states::Left;
	else if ( key == uf::inputs::kbm::enums::Right ) return uf::inputs::kbm::states::Right;
	else if ( key == uf::inputs::kbm::enums::Up ) return uf::inputs::kbm::states::Up;
	else if ( key == uf::inputs::kbm::enums::Down ) return uf::inputs::kbm::states::Down;
	else if ( key == uf::inputs::kbm::enums::Numpad0 ) return uf::inputs::kbm::states::Numpad0;
	else if ( key == uf::inputs::kbm::enums::Numpad1 ) return uf::inputs::kbm::states::Numpad1;
	else if ( key == uf::inputs::kbm::enums::Numpad2 ) return uf::inputs::kbm::states::Numpad2;
	else if ( key == uf::inputs::kbm::enums::Numpad3 ) return uf::inputs::kbm::states::Numpad3;
	else if ( key == uf::inputs::kbm::enums::Numpad4 ) return uf::inputs::kbm::states::Numpad4;
	else if ( key == uf::inputs::kbm::enums::Numpad5 ) return uf::inputs::kbm::states::Numpad5;
	else if ( key == uf::inputs::kbm::enums::Numpad6 ) return uf::inputs::kbm::states::Numpad6;
	else if ( key == uf::inputs::kbm::enums::Numpad7 ) return uf::inputs::kbm::states::Numpad7;
	else if ( key == uf::inputs::kbm::enums::Numpad8 ) return uf::inputs::kbm::states::Numpad8;
	else if ( key == uf::inputs::kbm::enums::Numpad9 ) return uf::inputs::kbm::states::Numpad9;
	else if ( key == uf::inputs::kbm::enums::Q ) return uf::inputs::kbm::states::Q;
	else if ( key == uf::inputs::kbm::enums::W ) return uf::inputs::kbm::states::W;
	else if ( key == uf::inputs::kbm::enums::E ) return uf::inputs::kbm::states::E;
	else if ( key == uf::inputs::kbm::enums::R ) return uf::inputs::kbm::states::R;
	else if ( key == uf::inputs::kbm::enums::T ) return uf::inputs::kbm::states::T;
	else if ( key == uf::inputs::kbm::enums::Y ) return uf::inputs::kbm::states::Y;
	else if ( key == uf::inputs::kbm::enums::U ) return uf::inputs::kbm::states::U;
	else if ( key == uf::inputs::kbm::enums::I ) return uf::inputs::kbm::states::I;
	else if ( key == uf::inputs::kbm::enums::O ) return uf::inputs::kbm::states::O;
	else if ( key == uf::inputs::kbm::enums::P ) return uf::inputs::kbm::states::P;
	else if ( key == uf::inputs::kbm::enums::A ) return uf::inputs::kbm::states::A;
	else if ( key == uf::inputs::kbm::enums::S ) return uf::inputs::kbm::states::S;
	else if ( key == uf::inputs::kbm::enums::D ) return uf::inputs::kbm::states::D;
	else if ( key == uf::inputs::kbm::enums::F ) return uf::inputs::kbm::states::F;
	else if ( key == uf::inputs::kbm::enums::G ) return uf::inputs::kbm::states::G;
	else if ( key == uf::inputs::kbm::enums::H ) return uf::inputs::kbm::states::H;
	else if ( key == uf::inputs::kbm::enums::J ) return uf::inputs::kbm::states::J;
	else if ( key == uf::inputs::kbm::enums::K ) return uf::inputs::kbm::states::K;
	else if ( key == uf::inputs::kbm::enums::L ) return uf::inputs::kbm::states::L;
	else if ( key == uf::inputs::kbm::enums::Z ) return uf::inputs::kbm::states::Z;
	else if ( key == uf::inputs::kbm::enums::X ) return uf::inputs::kbm::states::X;
	else if ( key == uf::inputs::kbm::enums::C ) return uf::inputs::kbm::states::C;
	else if ( key == uf::inputs::kbm::enums::V ) return uf::inputs::kbm::states::V;
	else if ( key == uf::inputs::kbm::enums::B ) return uf::inputs::kbm::states::B;
	else if ( key == uf::inputs::kbm::enums::N ) return uf::inputs::kbm::states::N;
	else if ( key == uf::inputs::kbm::enums::M ) return uf::inputs::kbm::states::M;
	else if ( key == uf::inputs::kbm::enums::Num1 ) return uf::inputs::kbm::states::Num1;
	else if ( key == uf::inputs::kbm::enums::Num2 ) return uf::inputs::kbm::states::Num2;
	else if ( key == uf::inputs::kbm::enums::Num3 ) return uf::inputs::kbm::states::Num3;
	else if ( key == uf::inputs::kbm::enums::Num4 ) return uf::inputs::kbm::states::Num4;
	else if ( key == uf::inputs::kbm::enums::Num5 ) return uf::inputs::kbm::states::Num5;
	else if ( key == uf::inputs::kbm::enums::Num6 ) return uf::inputs::kbm::states::Num6;
	else if ( key == uf::inputs::kbm::enums::Num7 ) return uf::inputs::kbm::states::Num7;
	else if ( key == uf::inputs::kbm::enums::Num8 ) return uf::inputs::kbm::states::Num8;
	else if ( key == uf::inputs::kbm::enums::Num9 ) return uf::inputs::kbm::states::Num9;
	else if ( key == uf::inputs::kbm::enums::Num0 ) return uf::inputs::kbm::states::Num0;
	else if ( key == uf::inputs::kbm::enums::Mouse1 ) return uf::inputs::kbm::states::Mouse1;
	else if ( key == uf::inputs::kbm::enums::Mouse2 ) return uf::inputs::kbm::states::Mouse2;
	else if ( key == uf::inputs::kbm::enums::Mouse3 ) return uf::inputs::kbm::states::Mouse3;

	uf::controller::Kind kind; const pod::Control* control = NULL;
	if ( !uf::controller::parse( key, kind, control ) ) return false;
	for ( const auto& device : uf::controller::list() ) if ( device.connected && device.kind == kind && uf::controller::down( device, *control ) ) return true;
	return false;
}
uf::inputs::analog_t uf::inputs::analog( const uf::stl::string& key ) {
	if ( key == uf::inputs::kbm::enums::MouseWheel ) return uf::inputs::kbm::states::MouseWheel;

	uf::controller::Kind kind; const pod::Control* control = NULL;
	if ( !uf::controller::parse( key, kind, control ) ) return 0.0f;
	analog_t furthest = 0.0f;
	for ( const auto& device : uf::controller::list() ) {
		if ( !device.connected || device.kind != kind ) continue;
		const analog_t value = uf::controller::value( device, *control );
		if ( std::fabs( value ) > std::fabs( furthest ) ) furthest = value;
	}
	return furthest;
}
uf::inputs::analog2_t uf::inputs::analog2( const uf::stl::string& key ) {
	if ( key == uf::inputs::kbm::enums::Mouse ) return uf::inputs::kbm::states::Mouse;

	uf::controller::Kind kind; const pod::Control* control = NULL;
	if ( !uf::controller::parse( key, kind, control ) ) return {};
	analog2_t furthest = {};
	for ( const auto& device : uf::controller::list() ) {
		if ( !device.connected || device.kind != kind ) continue;
		const analog2_t value = uf::controller::stick( device, *control );
		if ( uf::vector::magnitude( value ) > uf::vector::magnitude( furthest ) ) furthest = value;
	}
	return furthest;
}

uf::inputs::key_t uf::inputs::nameToEnum( uf::stl::string key ) {
	key = uf::string::lowercase( key );
	if ( key == "lshift" ) return uf::inputs::kbm::enums::LShift;
	else if ( key == "rshift" ) return uf::inputs::kbm::enums::RShift;
	else if ( key == "lcontrol" ) return uf::inputs::kbm::enums::LControl;
	else if ( key == "rcontrol" ) return uf::inputs::kbm::enums::RControl;
	else if ( key == "lalt" ) return uf::inputs::kbm::enums::LAlt;
	else if ( key == "ralt" ) return uf::inputs::kbm::enums::RAlt;
	else if ( key == "lsystem" ) return uf::inputs::kbm::enums::LSystem;
	else if ( key == "rsystem" ) return uf::inputs::kbm::enums::RSystem;
	else if ( key == "menu" ) return uf::inputs::kbm::enums::Menu;
	else if ( key == "semicolon" ) return uf::inputs::kbm::enums::SemiColon;
	else if ( key == "slash" ) return uf::inputs::kbm::enums::Slash;
	else if ( key == "equal" ) return uf::inputs::kbm::enums::Equal;
	else if ( key == "dash" ) return uf::inputs::kbm::enums::Dash;
	else if ( key == "lbracket" ) return uf::inputs::kbm::enums::LBracket;
	else if ( key == "rbracket" ) return uf::inputs::kbm::enums::RBracket;
	else if ( key == "comma" ) return uf::inputs::kbm::enums::Comma;
	else if ( key == "period" ) return uf::inputs::kbm::enums::Period;
	else if ( key == "quote" ) return uf::inputs::kbm::enums::Quote;
	else if ( key == "backslash" ) return uf::inputs::kbm::enums::BackSlash;
	else if ( key == "tilde" ) return uf::inputs::kbm::enums::Tilde;
	else if ( key == "escape" ) return uf::inputs::kbm::enums::Escape;
	else if ( key == "space" ) return uf::inputs::kbm::enums::Space;
	else if ( key == "enter" ) return uf::inputs::kbm::enums::Enter;
	else if ( key == "backspace" ) return uf::inputs::kbm::enums::BackSpace;
	else if ( key == "tab" ) return uf::inputs::kbm::enums::Tab;
	else if ( key == "pageup" ) return uf::inputs::kbm::enums::PageUp;
	else if ( key == "pagedown" ) return uf::inputs::kbm::enums::PageDown;
	else if ( key == "end" ) return uf::inputs::kbm::enums::End;
	else if ( key == "home" ) return uf::inputs::kbm::enums::Home;
	else if ( key == "insert" ) return uf::inputs::kbm::enums::Insert;
	else if ( key == "delete" ) return uf::inputs::kbm::enums::Delete;
	else if ( key == "add" ) return uf::inputs::kbm::enums::Add;
	else if ( key == "subtract" ) return uf::inputs::kbm::enums::Subtract;
	else if ( key == "multiply" ) return uf::inputs::kbm::enums::Multiply;
	else if ( key == "divide" ) return uf::inputs::kbm::enums::Divide;
	else if ( key == "pause" ) return uf::inputs::kbm::enums::Pause;
	else if ( key == "f1" ) return uf::inputs::kbm::enums::F1;
	else if ( key == "f2" ) return uf::inputs::kbm::enums::F2;
	else if ( key == "f3" ) return uf::inputs::kbm::enums::F3;
	else if ( key == "f4" ) return uf::inputs::kbm::enums::F4;
	else if ( key == "f5" ) return uf::inputs::kbm::enums::F5;
	else if ( key == "f6" ) return uf::inputs::kbm::enums::F6;
	else if ( key == "f7" ) return uf::inputs::kbm::enums::F7;
	else if ( key == "f8" ) return uf::inputs::kbm::enums::F8;
	else if ( key == "f9" ) return uf::inputs::kbm::enums::F9;
	else if ( key == "f10" ) return uf::inputs::kbm::enums::F10;
	else if ( key == "f11" ) return uf::inputs::kbm::enums::F11;
	else if ( key == "f12" ) return uf::inputs::kbm::enums::F12;
	else if ( key == "f13" ) return uf::inputs::kbm::enums::F13;
	else if ( key == "f14" ) return uf::inputs::kbm::enums::F14;
	else if ( key == "f15" ) return uf::inputs::kbm::enums::F15;
	else if ( key == "left" ) return uf::inputs::kbm::enums::Left;
	else if ( key == "right" ) return uf::inputs::kbm::enums::Right;
	else if ( key == "up" ) return uf::inputs::kbm::enums::Up;
	else if ( key == "down" ) return uf::inputs::kbm::enums::Down;
	else if ( key == "numpad0" ) return uf::inputs::kbm::enums::Numpad0;
	else if ( key == "numpad1" ) return uf::inputs::kbm::enums::Numpad1;
	else if ( key == "numpad2" ) return uf::inputs::kbm::enums::Numpad2;
	else if ( key == "numpad3" ) return uf::inputs::kbm::enums::Numpad3;
	else if ( key == "numpad4" ) return uf::inputs::kbm::enums::Numpad4;
	else if ( key == "numpad5" ) return uf::inputs::kbm::enums::Numpad5;
	else if ( key == "numpad6" ) return uf::inputs::kbm::enums::Numpad6;
	else if ( key == "numpad7" ) return uf::inputs::kbm::enums::Numpad7;
	else if ( key == "numpad8" ) return uf::inputs::kbm::enums::Numpad8;
	else if ( key == "numpad9" ) return uf::inputs::kbm::enums::Numpad9;
	else if ( key == "q" ) return uf::inputs::kbm::enums::Q;
	else if ( key == "w" ) return uf::inputs::kbm::enums::W;
	else if ( key == "e" ) return uf::inputs::kbm::enums::E;
	else if ( key == "r" ) return uf::inputs::kbm::enums::R;
	else if ( key == "t" ) return uf::inputs::kbm::enums::T;
	else if ( key == "y" ) return uf::inputs::kbm::enums::Y;
	else if ( key == "u" ) return uf::inputs::kbm::enums::U;
	else if ( key == "i" ) return uf::inputs::kbm::enums::I;
	else if ( key == "o" ) return uf::inputs::kbm::enums::O;
	else if ( key == "p" ) return uf::inputs::kbm::enums::P;
	else if ( key == "a" ) return uf::inputs::kbm::enums::A;
	else if ( key == "s" ) return uf::inputs::kbm::enums::S;
	else if ( key == "d" ) return uf::inputs::kbm::enums::D;
	else if ( key == "f" ) return uf::inputs::kbm::enums::F;
	else if ( key == "g" ) return uf::inputs::kbm::enums::G;
	else if ( key == "h" ) return uf::inputs::kbm::enums::H;
	else if ( key == "j" ) return uf::inputs::kbm::enums::J;
	else if ( key == "k" ) return uf::inputs::kbm::enums::K;
	else if ( key == "l" ) return uf::inputs::kbm::enums::L;
	else if ( key == "z" ) return uf::inputs::kbm::enums::Z;
	else if ( key == "x" ) return uf::inputs::kbm::enums::X;
	else if ( key == "c" ) return uf::inputs::kbm::enums::C;
	else if ( key == "v" ) return uf::inputs::kbm::enums::V;
	else if ( key == "b" ) return uf::inputs::kbm::enums::B;
	else if ( key == "n" ) return uf::inputs::kbm::enums::N;
	else if ( key == "m" ) return uf::inputs::kbm::enums::M;
	else if ( key == "num1" ) return uf::inputs::kbm::enums::Num1;
	else if ( key == "num2" ) return uf::inputs::kbm::enums::Num2;
	else if ( key == "num3" ) return uf::inputs::kbm::enums::Num3;
	else if ( key == "num4" ) return uf::inputs::kbm::enums::Num4;
	else if ( key == "num5" ) return uf::inputs::kbm::enums::Num5;
	else if ( key == "num6" ) return uf::inputs::kbm::enums::Num6;
	else if ( key == "num7" ) return uf::inputs::kbm::enums::Num7;
	else if ( key == "num8" ) return uf::inputs::kbm::enums::Num8;
	else if ( key == "num9" ) return uf::inputs::kbm::enums::Num9;
	else if ( key == "num0" ) return uf::inputs::kbm::enums::Num0;
	else if ( key == "mouse1" ) return uf::inputs::kbm::enums::Mouse1;
	else if ( key == "mouse2" ) return uf::inputs::kbm::enums::Mouse2;
	else if ( key == "mouse3" ) return uf::inputs::kbm::enums::Mouse3;
	else if ( key == "mousewheel" ) return uf::inputs::kbm::enums::MouseWheel;
	else if ( key == "mouse" ) return uf::inputs::kbm::enums::Mouse;

	return 0;
}

namespace {
	std::mutex eventsMutex;
	uf::stl::vector<uf::inputs::Event> pending, current;
	uf::stl::unordered_map<uf::stl::string, bool> keysDown; // by name, from the events: a press of one that is down is a repeat
	std::atomic<const void*> owner{ NULL };
	std::atomic<bool> ownsMouse{ true };

	// the backends name some keys their own way (X11's keysyms)
	uf::stl::string normalize( const uf::stl::string& name ) {
		if ( name == "grave" || name == "asciitilde" || name == "dead_grave" ) return "Tilde";
		if ( name == "Prior" ) return "PageUp";
		if ( name == "Next" ) return "PageDown";
		if ( name == "KP_Enter" || name == "Return" ) return "Enter";
		if ( name == "ISO_Left_Tab" ) return "Tab";
		if ( name == "KP_Delete" ) return "Delete";
		return name;
	}
}

void uf::inputs::initialize() {
	static bool listening = false;
	if ( listening ) return;
	listening = true;
	uf::hooks.addHook( "window:Key", []( pod::payloads::windowKey& payload ){
		Event event; event.type = Event::KEY; event.text = ::normalize( payload.key.code ); event.pressed = payload.key.state == -1;
		event.shift = payload.key.modifier.shift; event.ctrl = payload.key.modifier.ctrl; event.alt = payload.key.modifier.alt;
		uf::inputs::push( event );
	});
	uf::hooks.addHook( "window:Text.Entered", []( pod::payloads::windowTextEntered& payload ){
		Event event; event.type = Event::TEXT; event.text = payload.text.unicode;
		uf::inputs::push( event );
	});
}
void uf::inputs::push( const Event& event ) {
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
	uf::stl::vector<uf::inputs::state_t*>& held() {
		using namespace uf::inputs::kbm::states;
		static uf::stl::vector<uf::inputs::state_t*> keys = {
			&LShift, &RShift, &LAlt, &RAlt, &LControl, &RControl, &LSystem, &RSystem, &Menu, &SemiColon, &Slash, &Equal, &Dash, &LBracket, &RBracket, &Comma, &Period, &Quote,
			&BackSlash, &Tilde, &Escape, &Space, &Enter, &BackSpace, &Tab, &PageUp, &PageDown, &End, &Home, &Insert, &Delete, &Add, &Subtract, &Multiply, &Divide, &Pause,
			&F1, &F2, &F3, &F4, &F5, &F6, &F7, &F8, &F9, &F10, &F11, &F12, &F13, &F14, &F15, &Left, &Right, &Up, &Down,
			&Numpad0, &Numpad1, &Numpad2, &Numpad3, &Numpad4, &Numpad5, &Numpad6, &Numpad7, &Numpad8, &Numpad9,
			&Q, &W, &E, &R, &T, &Y, &U, &I, &O, &P, &A, &S, &D, &F, &G, &H, &J, &K, &L, &Z, &X, &C, &V, &B, &N, &M,
			&Num1, &Num2, &Num3, &Num4, &Num5, &Num6, &Num7, &Num8, &Num9, &Num0, &Mouse1, &Mouse2, &Mouse3,
		};
		return keys;
	}
	uf::stl::vector<bool> down, swallowed, hidden; // held when last seen by the one with focus; held when it let go (released before they count again); hidden from this frame
	bool masked = false;
}
void uf::inputs::frame() {
	{
		std::lock_guard<std::mutex> lock( ::eventsMutex );
		::current.swap( ::pending );
		::pending.clear();
		// a release that never came (focus lost, a remote desktop's keys) would leave a key down for good: what the states say is up is up
		for ( auto& [ name, held ] : ::keysDown ) {
			if ( !held ) continue;
			const auto canonical = uf::inputs::nameToEnum( name ); // (X11 names letters in lower case)
			if ( canonical && !uf::inputs::key( uf::stl::string( canonical ) ) ) held = false;
		}
	}
	::capture();
	auto& keys = ::held();
	::down.resize( keys.size(), false ); ::swallowed.resize( keys.size(), false ); ::hidden.assign( keys.size(), false );
	const bool owned = ::owner.load() != NULL;
	const bool mouse = owned && ::ownsMouse.load();
	using namespace uf::inputs::kbm::states;
	for ( size_t i = 0; i < keys.size(); ++i ) {
		const bool focused = owned && ( mouse || ( keys[i] != &Mouse1 && keys[i] != &Mouse2 && keys[i] != &Mouse3 ) );
		if ( focused ) ::down[i] = *keys[i];
		else if ( owned ) ::down[i] = false; // (not swallowed when it is given back)
		// something has the keyboard, or the key was held when it was given back (the Escape that closed the console): not held for this frame
		else if ( ::swallowed[i] && !*keys[i] ) ::swallowed[i] = false;
		if ( ( focused || ::swallowed[i] ) && *keys[i] ) { ::hidden[i] = true; *keys[i] = false; ::masked = true; }
	}
	if ( mouse ) {
		uf::inputs::kbm::states::Mouse = {};
		uf::inputs::kbm::states::MouseWheel = 0.0f;
	}
	::runBinds();
}
namespace {
	bool looked = false;
}
void uf::inputs::look( const analog2_t& delta ) { uf::inputs::kbm::states::Mouse = delta; ::looked = true; }
namespace { bool wheeled = false; }
void uf::inputs::wheel( float notches ) { uf::inputs::kbm::states::MouseWheel = notches * 120.0f; ::wheeled = true; } // (a notch is 120)
void uf::inputs::endFrame() {
	if ( ::looked ) { uf::inputs::kbm::states::Mouse = {}; ::looked = false; }
	if ( ::wheeled ) { uf::inputs::kbm::states::MouseWheel = 0.0f; ::wheeled = false; }
	if ( !::masked ) return;
	::masked = false;
	auto& keys = ::held();
	for ( size_t i = 0; i < keys.size() && i < ::hidden.size(); ++i ) if ( ::hidden[i] ) *keys[i] = true;
}
const uf::stl::vector<uf::inputs::Event>& uf::inputs::events() { return ::current; }
void uf::inputs::focus( const void* owner, bool mouse ) { ::ownsMouse = mouse; ::owner = owner; }
void uf::inputs::release( const void* owner ) { const void* expected = owner; if ( ::owner.compare_exchange_strong( expected, NULL ) ) ::swallowed = ::down; }
const void* uf::inputs::focused() { return ::owner.load(); }

// binds
namespace {
	// what a bind can be of: a key or a mouse button, or a controller's control on any connected device of its kind (pad.south; a trigger past half way)
	struct Source {
		uf::stl::string name;
		uf::inputs::state_t* state = NULL;
		uint8_t kind = uf::controller::KINDS; // a controller's
		const pod::Control* control = NULL;
	};
	uf::stl::vector<Source> made() {
		using namespace uf::inputs;
		#define UF_KBM(N) Source{ #N, &kbm::states::N }
		uf::stl::vector<Source> list = {
			UF_KBM(LShift), UF_KBM(RShift), UF_KBM(LAlt), UF_KBM(RAlt), UF_KBM(LControl), UF_KBM(RControl), UF_KBM(LSystem), UF_KBM(RSystem), UF_KBM(Menu),
			UF_KBM(SemiColon), UF_KBM(Slash), UF_KBM(Equal), UF_KBM(Dash), UF_KBM(LBracket), UF_KBM(RBracket), UF_KBM(Comma), UF_KBM(Period), UF_KBM(Quote),
			UF_KBM(BackSlash), UF_KBM(Tilde), UF_KBM(Escape), UF_KBM(Space), UF_KBM(Enter), UF_KBM(BackSpace), UF_KBM(Tab), UF_KBM(PageUp), UF_KBM(PageDown),
			UF_KBM(End), UF_KBM(Home), UF_KBM(Insert), UF_KBM(Delete), UF_KBM(Add), UF_KBM(Subtract), UF_KBM(Multiply), UF_KBM(Divide), UF_KBM(Pause), UF_KBM(F1),
			UF_KBM(F2), UF_KBM(F3), UF_KBM(F4), UF_KBM(F5), UF_KBM(F6), UF_KBM(F7), UF_KBM(F8), UF_KBM(F9), UF_KBM(F10), UF_KBM(F11), UF_KBM(F12), UF_KBM(F13),
			UF_KBM(F14), UF_KBM(F15), UF_KBM(Left), UF_KBM(Right), UF_KBM(Up), UF_KBM(Down), UF_KBM(Numpad0), UF_KBM(Numpad1), UF_KBM(Numpad2), UF_KBM(Numpad3),
			UF_KBM(Numpad4), UF_KBM(Numpad5), UF_KBM(Numpad6), UF_KBM(Numpad7), UF_KBM(Numpad8), UF_KBM(Numpad9), UF_KBM(Q), UF_KBM(W), UF_KBM(E), UF_KBM(R),
			UF_KBM(T), UF_KBM(Y), UF_KBM(U), UF_KBM(I), UF_KBM(O), UF_KBM(P), UF_KBM(A), UF_KBM(S), UF_KBM(D), UF_KBM(F), UF_KBM(G), UF_KBM(H), UF_KBM(J),
			UF_KBM(K), UF_KBM(L), UF_KBM(Z), UF_KBM(X), UF_KBM(C), UF_KBM(V), UF_KBM(B), UF_KBM(N), UF_KBM(M), UF_KBM(Num1), UF_KBM(Num2), UF_KBM(Num3),
			UF_KBM(Num4), UF_KBM(Num5), UF_KBM(Num6), UF_KBM(Num7), UF_KBM(Num8), UF_KBM(Num9), UF_KBM(Num0), UF_KBM(Mouse1), UF_KBM(Mouse2), UF_KBM(Mouse3),
		};
		#undef UF_KBM
		for ( uint8_t kind = 0; kind < uf::controller::KINDS; ++kind ) for ( const auto& control : uf::controller::controls( (uf::controller::Kind) kind ) ) {
			list.emplace_back( Source{ uf::stl::string( uf::controller::name( (uf::controller::Kind) kind ) ) + "." + control.name, NULL, kind, &control } );
		}
		return list;
	}
	const uf::stl::vector<Source>& sources() { static const auto list = ::made(); return list; }

	std::mutex bindsMutex;
	uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> given; // the keys' and the hands' binds, as bind() had them
	uf::stl::vector<pod::BindingSet> sets;
	uf::stl::string padSet; // input.pad.set: every pad's ("": each its own)
	// each set's sticks, by role
	struct Role { uf::stl::string set, role; const pod::Control* stick = NULL; float deadzone = 0; };
	uf::stl::vector<Role> roles;

	// the binding set a pad binds by: input.pad.set's, else the one its backend chose for it, else the platform's
	const char* fallbackSet() {
	#if UF_ENV_DREAMCAST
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
		for ( const auto& device : uf::controller::list() ) {
			if ( !device.connected || device.kind != source.kind ) continue;
			if ( set && std::strcmp( ::setOf( device ), set ) != 0 ) continue;
			if ( uf::controller::down( device, *source.control ) ) return true;
		}
		return false;
	}

	struct Bind {
		const Source* source = NULL;
		uf::stl::string set; // a pad's: the binding set it is of
		uf::stl::vector<uf::stl::string> commands;
		bool held = false;
	};
	uf::stl::vector<Bind> bound;
	uf::stl::unordered_map<uf::stl::string, int> actions; // how many of its keys hold each (counted each frame; read while the frame ticks)
	uf::stl::vector<bool> rawWas;
	uf::stl::string pressedNow;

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
		uf::stl::vector<uf::stl::string> run;
		{
			std::lock_guard<std::mutex> lock( ::bindsMutex );
			for ( auto& [ name, count ] : ::actions ) count = 0;
			for ( auto& bind : ::bound ) {
				const bool now = ::isDown( *bind.source, bind.set.empty() ? NULL : bind.set.c_str() );
				if ( now && !bind.held ) for ( auto& command : bind.commands ) if ( command[0] != '+' ) run.emplace_back( command );
				bind.held = now;
				if ( now ) for ( auto& command : bind.commands ) if ( command[0] == '+' ) ++::actions[command.substr( 1 )];
			}
		}
		for ( auto& command : run ) uf::console::execute( command );
	}
}
bool uf::inputs::bindable( const uf::stl::string& key, uf::stl::string* canonical ) {
	const auto lower = uf::string::lowercase( key );
	for ( const auto& source : ::sources() ) if ( uf::string::lowercase( source.name ) == lower ) { if ( canonical ) *canonical = source.name; return true; }
	return false;
}
void uf::inputs::bind( const uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>>& binds, const uf::stl::vector<pod::BindingSet>& sets, const uf::stl::string& padSet ) {
	uf::stl::vector<Bind> parsed;
	// a pad's are a binding set's, the rest are not
	const auto parse = [&]( const uf::stl::string& key, const uf::stl::string& line, const uf::stl::string& set ) {
		Bind bind; bind.set = set;
		const auto lower = uf::string::lowercase( key );
		for ( const auto& source : ::sources() ) if ( uf::string::lowercase( source.name ) == lower ) { bind.source = &source; break; }
		if ( !bind.source ) { UF_MSG_WARNING( "binds: no key or button is named {}", key ); return; }
		const bool pad = bind.source->kind == uf::controller::PAD;
		if ( pad && set.empty() ) { UF_MSG_WARNING( "binds: {} is a pad's, bound by a binding set (input.sets)", key ); return; }
		if ( !pad && !set.empty() ) { UF_MSG_WARNING( "binds: {} is not a pad's, in the binding set {}", key, set ); return; }
		for ( auto& command : uf::string::split( line, ";" ) ) { auto trimmed = uf::string::trim( command ); if ( !trimmed.empty() ) bind.commands.emplace_back( trimmed ); }
		if ( !bind.commands.empty() ) parsed.emplace_back( std::move( bind ) );
	};
	for ( const auto& [ key, line ] : binds ) parse( key, line, "" );
	uf::stl::vector<Role> roles;
	for ( const auto& set : sets ) {
		for ( const auto& [ key, line ] : set.binds ) parse( key, line, set.name );
		for ( const auto& [ role, stick ] : set.sticks ) {
			const auto* control = uf::controller::find( uf::controller::PAD, stick );
			if ( !control || control->axes != 2 ) { if ( !stick.empty() ) UF_MSG_WARNING( "binds: the binding set {} has no stick {} to {}", set.name, stick, role ); continue; }
			roles.emplace_back( Role{ set.name, role, control, std::clamp( set.deadzone, 0.0f, 0.95f ) } );
		}
	}
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	::given = binds; ::sets = sets; ::padSet = padSet; ::roles = std::move( roles );
	for ( auto& bind : parsed ) bind.held = ::isDown( *bind.source, bind.set.empty() ? NULL : bind.set.c_str() ); // (one held as it is bound is not a press)
	::bound = std::move( parsed );
}
uf::inputs::state_t uf::inputs::action( const uf::stl::string& name ) {
	auto it = ::actions.find( name );
	return it != ::actions.end() && it->second > 0;
}
uf::stl::string uf::inputs::pressed() { return ::pressedNow; }

uf::stl::string uf::inputs::set() {
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	if ( const auto* pad = uf::controller::first( uf::controller::PAD ) ) return ::setOf( *pad );
	return ::padSet.empty() ? ::fallbackSet() : ::padSet;
}
uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> uf::inputs::binds() {
	const auto inUse = uf::inputs::set();
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	auto list = ::given;
	for ( const auto& set : ::sets ) if ( set.name == inUse ) list.insert( list.end(), set.binds.begin(), set.binds.end() );
	return list;
}
uf::stl::string uf::inputs::setting( const uf::stl::string& name ) {
	uf::controller::Kind kind; const pod::Control* control = NULL;
	if ( uf::controller::parse( name, kind, control ) && kind == uf::controller::PAD ) return "input.sets." + uf::inputs::set() + "." + name;
	return "input.binds." + name;
}
uf::stl::string uf::inputs::label( const uf::stl::string& name ) {
	uf::controller::Kind kind; const pod::Control* control = NULL;
	if ( !uf::controller::parse( name, kind, control ) ) return name;
	// the first connected; none, what the platform's would be called
	pod::Controller device; device.kind = kind;
#if UF_ENV_DREAMCAST
	device.labels = uf::controller::DREAMCAST;
#endif
	if ( const auto* first = uf::controller::first( kind ) ) device = *first;
	const uf::stl::string text = uf::controller::label( device, *control );
	if ( kind == uf::controller::LEFT_HAND ) return "Left " + text;
	if ( kind == uf::controller::RIGHT_HAND ) return "Right " + text;
	return text;
}
uf::inputs::analog2_t uf::inputs::stick( const uf::stl::string& role ) {
	analog2_t sum = {};
	std::lock_guard<std::mutex> lock( ::bindsMutex );
	for ( const auto& device : uf::controller::list() ) {
		if ( !device.connected || device.kind != uf::controller::PAD ) continue;
		const char* set = ::setOf( device );
		for ( const auto& entry : ::roles ) {
			if ( entry.role != role || entry.set != set ) continue;
			const analog2_t value = uf::controller::stick( device, *entry.stick );
			const float length = uf::vector::norm( value );
			if ( length <= entry.deadzone ) continue;
			// past the dead middle: 0 at its edge to 1 at the rim
			sum += value * ( ( std::min( length, 1.0f ) - entry.deadzone ) / ( 1.0f - entry.deadzone ) / length );
		}
	}
	const float length = uf::vector::norm( sum );
	return length > 1.0f ? sum / length : sum;
}
