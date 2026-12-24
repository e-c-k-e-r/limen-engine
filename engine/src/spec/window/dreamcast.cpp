#include <limen/utils/string/utf.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/io/inputs.h>
#include <algorithm>

#define LIMEN_OPENGL_CONTEXT_IN_WINDOW 0
#include <limen/spec/context/context.h>

#if LIMEN_ENV_DREAMCAST

/*

INIT_NONE			-- don't do any auto init
INIT_IRQ	 		-- Enable IRQs
INIT_THD_PREEMPT 	-- Enable pre-emptive threading
INIT_NET	 		-- Enable networking (including sockets)
INIT_MALLOCSTATS 	-- Enable a call to malloc_stats() right before shutdown

*/

#include <kos.h>

KOS_INIT_FLAGS(INIT_DEFAULT | INIT_MALLOCSTATS | INIT_EXPORT);

// std::terminate's own handler names the exception's type, through libstdc++'s demangler: none are thrown here, so it only says it was called
namespace __gnu_cxx {
	void __verbose_terminate_handler() {
		dbglog( DBG_CRITICAL, "terminate called\n" );
		abort();
	}
}

#if LIMEN_USE_ROMDISK
	extern uint8 romdisk[];
	KOS_INIT_ROMDISK(romdisk);
#endif

namespace {
	bool asyncParse = true;

	struct {
		maple_device_t* device = NULL;
		kbd_state_t* state = NULL;
	} keyboard;
	struct {
		maple_device_t* device = NULL;
		mouse_state_t* state = NULL;
	} mouse;
	// each key as it was the frame before (KallistiOS's was_down is the poll before, a 60th of a second, not a frame: edges were missed)
	bool keysDown[KBD_MAX_KEYS] = {};
	// a cursor moved by the mouse's motion (a maple mouse gives only that): the client's recentring reads it as a PC's (window.mouse.center)
	pod::Vector2i cursor = { 320, 240 };

	pod::Vector2ui resolution = { 640, 480 };

	bool GetModifier( uint8_t modifier ) {
		return ::keyboard.state && ( ::keyboard.state->cond.modifiers.raw & modifier );
	}
	uint8_t GetKeyState( uint8_t key ) {
		if ( !::keyboard.state || key >= KBD_MAX_KEYS ) return 0;
		return ::keyboard.state->key_states[key].is_down;
	}
	limen::stl::string GetKeyName( uint8_t key ) {
		switch ( key ) {
			case KBD_KEY_A: return "A";
			case KBD_KEY_B: return "B";
			case KBD_KEY_C: return "C";
			case KBD_KEY_D: return "D";
			case KBD_KEY_E: return "E";
			case KBD_KEY_F: return "F";
			case KBD_KEY_G: return "G";
			case KBD_KEY_H: return "H";
			case KBD_KEY_I: return "I";
			case KBD_KEY_J: return "J";
			case KBD_KEY_K: return "K";
			case KBD_KEY_L: return "L";
			case KBD_KEY_M: return "M";
			case KBD_KEY_N: return "N";
			case KBD_KEY_O: return "O";
			case KBD_KEY_P: return "P";
			case KBD_KEY_Q: return "Q";
			case KBD_KEY_R: return "R";
			case KBD_KEY_S: return "S";
			case KBD_KEY_T: return "T";
			case KBD_KEY_U: return "U";
			case KBD_KEY_V: return "V";
			case KBD_KEY_W: return "W";
			case KBD_KEY_X: return "X";
			case KBD_KEY_Y: return "Y";
			case KBD_KEY_Z: return "Z";
			case KBD_KEY_1: return "1";
			case KBD_KEY_2: return "2";
			case KBD_KEY_3: return "3";
			case KBD_KEY_4: return "4";
			case KBD_KEY_5: return "5";
			case KBD_KEY_6: return "6";
			case KBD_KEY_7: return "7";
			case KBD_KEY_8: return "8";
			case KBD_KEY_9: return "9";
			case KBD_KEY_0: return "0";
			case KBD_KEY_NONE: return "NONE";
			case KBD_KEY_ERROR: return "ERROR";
			case KBD_KEY_ERR2: return "ERR2";
			case KBD_KEY_ERR3: return "ERR3";
			case KBD_KEY_ENTER: return "Return";
			case KBD_KEY_ESCAPE: return "Escape";
			case KBD_KEY_BACKSPACE: return "BackSpace";
			case KBD_KEY_TAB: return "Tab";
			case KBD_KEY_SPACE: return "space";
			case KBD_KEY_MINUS: return "MINUS";
			case KBD_KEY_PLUS: return "PLUS";
			case KBD_KEY_LBRACKET: return "LBRACKET";
			case KBD_KEY_RBRACKET: return "RBRACKET";
			case KBD_KEY_BACKSLASH: return "BACKSLASH";
			case KBD_KEY_SEMICOLON: return "SEMICOLON";
			case KBD_KEY_QUOTE: return "QUOTE";
			case KBD_KEY_TILDE: return "grave";
			case KBD_KEY_COMMA: return "COMMA";
			case KBD_KEY_PERIOD: return "PERIOD";
			case KBD_KEY_SLASH: return "SLASH";
			case KBD_KEY_CAPSLOCK: return "CAPSLOCK";
			case KBD_KEY_F1: return "F1";
			case KBD_KEY_F2: return "F2";
			case KBD_KEY_F3: return "F3";
			case KBD_KEY_F4: return "F4";
			case KBD_KEY_F5: return "F5";
			case KBD_KEY_F6: return "F6";
			case KBD_KEY_F7: return "F7";
			case KBD_KEY_F8: return "F8";
			case KBD_KEY_F9: return "F9";
			case KBD_KEY_F10: return "F10";
			case KBD_KEY_F11: return "F11";
			case KBD_KEY_F12: return "F12";
			case KBD_KEY_PRINT: return "PRINT";
			case KBD_KEY_SCRLOCK: return "SCRLOCK";
			case KBD_KEY_PAUSE: return "PAUSE";
			case KBD_KEY_INSERT: return "Insert";
			case KBD_KEY_HOME: return "Home";
			case KBD_KEY_PGUP: return "Prior";
			case KBD_KEY_DEL: return "Delete";
			case KBD_KEY_END: return "End";
			case KBD_KEY_PGDOWN: return "Next";
			case KBD_KEY_RIGHT: return "Right";
			case KBD_KEY_LEFT: return "Left";
			case KBD_KEY_DOWN: return "Down";
			case KBD_KEY_UP: return "Up";
			case KBD_KEY_PAD_NUMLOCK: return "PAD_NUMLOCK";
			case KBD_KEY_PAD_DIVIDE: return "PAD_DIVIDE";
			case KBD_KEY_PAD_MULTIPLY: return "PAD_MULTIPLY";
			case KBD_KEY_PAD_MINUS: return "PAD_MINUS";
			case KBD_KEY_PAD_PLUS: return "PAD_PLUS";
			case KBD_KEY_PAD_ENTER: return "KP_Enter";
			case KBD_KEY_PAD_1: return "PAD_1";
			case KBD_KEY_PAD_2: return "PAD_2";
			case KBD_KEY_PAD_3: return "PAD_3";
			case KBD_KEY_PAD_4: return "PAD_4";
			case KBD_KEY_PAD_5: return "PAD_5";
			case KBD_KEY_PAD_6: return "PAD_6";
			case KBD_KEY_PAD_7: return "PAD_7";
			case KBD_KEY_PAD_8: return "PAD_8";
			case KBD_KEY_PAD_9: return "PAD_9";
			case KBD_KEY_PAD_0: return "PAD_0";
			case KBD_KEY_PAD_PERIOD: return "PAD_PERIOD";
			case KBD_KEY_S3: return "S3";
		}
		return "";
	}
	uint8_t GetKeyCode( const limen::stl::string& _key ) {
		limen::stl::string key = limen::string::uppercase(_key);

		if ( key == "A" ) return KBD_KEY_A;
		else if ( key == "B" ) return KBD_KEY_B;
		else if ( key == "C" ) return KBD_KEY_C;
		else if ( key == "D" ) return KBD_KEY_D;
		else if ( key == "E" ) return KBD_KEY_E;
		else if ( key == "F" ) return KBD_KEY_F;
		else if ( key == "G" ) return KBD_KEY_G;
		else if ( key == "H" ) return KBD_KEY_H;
		else if ( key == "I" ) return KBD_KEY_I;
		else if ( key == "J" ) return KBD_KEY_J;
		else if ( key == "K" ) return KBD_KEY_K;
		else if ( key == "L" ) return KBD_KEY_L;
		else if ( key == "M" ) return KBD_KEY_M;
		else if ( key == "N" ) return KBD_KEY_N;
		else if ( key == "O" ) return KBD_KEY_O;
		else if ( key == "P" ) return KBD_KEY_P;
		else if ( key == "Q" ) return KBD_KEY_Q;
		else if ( key == "R" ) return KBD_KEY_R;
		else if ( key == "S" ) return KBD_KEY_S;
		else if ( key == "T" ) return KBD_KEY_T;
		else if ( key == "U" ) return KBD_KEY_U;
		else if ( key == "V" ) return KBD_KEY_V;
		else if ( key == "W" ) return KBD_KEY_W;
		else if ( key == "X" ) return KBD_KEY_X;
		else if ( key == "Y" ) return KBD_KEY_Y;
		else if ( key == "Z" ) return KBD_KEY_Z;
		else if ( key == "1" ) return KBD_KEY_1;
		else if ( key == "2" ) return KBD_KEY_2;
		else if ( key == "3" ) return KBD_KEY_3;
		else if ( key == "4" ) return KBD_KEY_4;
		else if ( key == "5" ) return KBD_KEY_5;
		else if ( key == "6" ) return KBD_KEY_6;
		else if ( key == "7" ) return KBD_KEY_7;
		else if ( key == "8" ) return KBD_KEY_8;
		else if ( key == "9" ) return KBD_KEY_9;
		else if ( key == "0" ) return KBD_KEY_0;
		else if ( key == "NONE" ) return KBD_KEY_NONE;
		else if ( key == "ERROR" ) return KBD_KEY_ERROR;
		else if ( key == "ERR2" ) return KBD_KEY_ERR2;
		else if ( key == "ERR3" ) return KBD_KEY_ERR3;
		else if ( key == "ENTER" || key == "RETURN" ) return KBD_KEY_ENTER;
		else if ( key == "ESCAPE" ) return KBD_KEY_ESCAPE;
		else if ( key == "BACKSPACE" ) return KBD_KEY_BACKSPACE;
		else if ( key == "TAB" ) return KBD_KEY_TAB;
		else if ( key == "SPACE" ) return KBD_KEY_SPACE;
		else if ( key == "MINUS" ) return KBD_KEY_MINUS;
		else if ( key == "PLUS" ) return KBD_KEY_PLUS;
		else if ( key == "LBRACKET" ) return KBD_KEY_LBRACKET;
		else if ( key == "RBRACKET" ) return KBD_KEY_RBRACKET;
		else if ( key == "BACKSLASH" ) return KBD_KEY_BACKSLASH;
		else if ( key == "SEMICOLON" ) return KBD_KEY_SEMICOLON;
		else if ( key == "QUOTE" ) return KBD_KEY_QUOTE;
		else if ( key == "TILDE" || key == "GRAVE" ) return KBD_KEY_TILDE;
		else if ( key == "COMMA" ) return KBD_KEY_COMMA;
		else if ( key == "PERIOD" ) return KBD_KEY_PERIOD;
		else if ( key == "SLASH" ) return KBD_KEY_SLASH;
		else if ( key == "CAPSLOCK" ) return KBD_KEY_CAPSLOCK;
		else if ( key == "F1" ) return KBD_KEY_F1;
		else if ( key == "F2" ) return KBD_KEY_F2;
		else if ( key == "F3" ) return KBD_KEY_F3;
		else if ( key == "F4" ) return KBD_KEY_F4;
		else if ( key == "F5" ) return KBD_KEY_F5;
		else if ( key == "F6" ) return KBD_KEY_F6;
		else if ( key == "F7" ) return KBD_KEY_F7;
		else if ( key == "F8" ) return KBD_KEY_F8;
		else if ( key == "F9" ) return KBD_KEY_F9;
		else if ( key == "F10" ) return KBD_KEY_F10;
		else if ( key == "F11" ) return KBD_KEY_F11;
		else if ( key == "F12" ) return KBD_KEY_F12;
		else if ( key == "PRINT" ) return KBD_KEY_PRINT;
		else if ( key == "SCRLOCK" ) return KBD_KEY_SCRLOCK;
		else if ( key == "PAUSE" ) return KBD_KEY_PAUSE;
		else if ( key == "INSERT" ) return KBD_KEY_INSERT;
		else if ( key == "HOME" ) return KBD_KEY_HOME;
		else if ( key == "PGUP" || key == "PRIOR" ) return KBD_KEY_PGUP;
		else if ( key == "DEL" || key == "DELETE" ) return KBD_KEY_DEL;
		else if ( key == "END" ) return KBD_KEY_END;
		else if ( key == "PGDOWN" || key == "NEXT" ) return KBD_KEY_PGDOWN;
		else if ( key == "RIGHT" ) return KBD_KEY_RIGHT;
		else if ( key == "LEFT" ) return KBD_KEY_LEFT;
		else if ( key == "DOWN" ) return KBD_KEY_DOWN;
		else if ( key == "UP" ) return KBD_KEY_UP;
		else if ( key == "PAD_NUMLOCK" ) return KBD_KEY_PAD_NUMLOCK;
		else if ( key == "PAD_DIVIDE" ) return KBD_KEY_PAD_DIVIDE;
		else if ( key == "PAD_MULTIPLY" ) return KBD_KEY_PAD_MULTIPLY;
		else if ( key == "PAD_MINUS" ) return KBD_KEY_PAD_MINUS;
		else if ( key == "PAD_PLUS" ) return KBD_KEY_PAD_PLUS;
		else if ( key == "PAD_ENTER" || key == "KP_ENTER" ) return KBD_KEY_PAD_ENTER;
		else if ( key == "PAD_1" ) return KBD_KEY_PAD_1;
		else if ( key == "PAD_2" ) return KBD_KEY_PAD_2;
		else if ( key == "PAD_3" ) return KBD_KEY_PAD_3;
		else if ( key == "PAD_4" ) return KBD_KEY_PAD_4;
		else if ( key == "PAD_5" ) return KBD_KEY_PAD_5;
		else if ( key == "PAD_6" ) return KBD_KEY_PAD_6;
		else if ( key == "PAD_7" ) return KBD_KEY_PAD_7;
		else if ( key == "PAD_8" ) return KBD_KEY_PAD_8;
		else if ( key == "PAD_9" ) return KBD_KEY_PAD_9;
		else if ( key == "PAD_0" ) return KBD_KEY_PAD_0;
		else if ( key == "PAD_PERIOD" ) return KBD_KEY_PAD_PERIOD;
		else if ( key == "S3" ) return KBD_KEY_S3;
		return 0;
	}
}

#include <dc/pvr.h>

#if LIMEN_USE_OPENGL_GLDC
extern "C" {
	unsigned int _glMaxTextureMemory();
	unsigned int _glFreeTextureMemory();
	unsigned int _glUsedTextureMemory();
	unsigned int _glFreeContiguousTextureMemory();
}
#elif LIMEN_USE_PVR
#include <limen/ext/pvr/vram.h>
#endif


limen::stl::string spec::dreamcast::malloc_stats( bool verbose ) {
	auto info = mallinfo();
	if ( verbose ) {
		return FMT_FORMAT("malloc Info:\n"
			"\tarena {} (non-mmapped space allocated from system)\n"
			"\tordblks {} (number of free chunks)\n"
			"\tsmblks {} (number of fastbin blocks)\n"
			"\tusmblks {} (maximum total allocated space)\n"
			"\tfsmblks {} (space available in freed fastbin blocks)\n"
			"\tuordblks {} (total allocated space)\n"
			"\tfordblks {} (total free space)\n"
			"\tkeepcost {} (top-most, releasable (via malloc_trim) space)\n",
			limen::string::si( info.arena, "B" ),
			limen::string::si( info.ordblks, "B" ),
			limen::string::si( info.smblks, "B" ),
			limen::string::si( info.usmblks, "B" ),
			limen::string::si( info.fsmblks, "B" ),
			limen::string::si( info.uordblks, "B" ),
			limen::string::si( info.fordblks, "B" ),
			limen::string::si( info.keepcost, "B" )
		);
	}

	return FMT_FORMAT("malloc Info: Free: {} | Used: {}", limen::string::si( info.arena - info.uordblks, "B" ), limen::string::si( info.uordblks, "B" ));
}

limen::stl::string spec::dreamcast::pvr_malloc_stats( bool verbose ) {
	pvr_stats_t stats;
	bool has_stats = (pvr_get_stats(&stats) >= 0);

#if LIMEN_USE_OPENGL_GLDC
	uint32_t total_tex = _glMaxTextureMemory();
	uint32_t free_tex  = _glFreeTextureMemory();
	uint32_t used_tex  = _glUsedTextureMemory();
	uint32_t cont_tex  = _glFreeContiguousTextureMemory();
#elif LIMEN_USE_PVR
	// the PVR backend's textures in KallistiOS's video memory
	uint32_t free_tex  = pvr_mem_available();
	uint32_t used_tex  = ext::pvr::vram::used();
	uint32_t total_tex = free_tex + used_tex;
	uint32_t cont_tex  = free_tex;
#else
	uint32_t total_tex = 0, free_tex = 0, used_tex = 0, cont_tex = 0;
#endif

	float free_tex_mb = (float)(free_tex) / (1024 * 1024);
	float total_tex_mb = (float)(total_tex) / (1024 * 1024);
	float used_tex_mb = (float)(used_tex) / (1024 * 1024);

	float use_pct = (total_tex > 0) ? ((float)used_tex / total_tex) * 100.0f : 0.0f;

	if ( verbose ) {
		return FMT_FORMAT("PVR:\n"
			"\tTexture Pool: {} / {} Used ({:.1f}%)\n"
			"\tTexture Free: {} (Contiguous: {})\n"
			"\tPerformance:       {:.2f} FPS (Frame: {}, VBL: {})\n",
			limen::string::si( used_tex, "B" ),
			limen::string::si( total_tex, "B" ),
			use_pct,
			limen::string::si( free_tex, "B" ),
			limen::string::si( cont_tex, "B" ),
			has_stats ? stats.frame_rate : 0.0f,
			has_stats ? stats.frame_count : 0,
			has_stats ? stats.vbl_count : 0
		);
	}

	return FMT_FORMAT("PVR: Free: {} ({:.2f}MB) | Used: {} ({:.2f}MB) | Max Contiguous: {} | FPS: {:.2f}",
		limen::string::si( free_tex, "B" ),
		free_tex_mb,
		limen::string::si( used_tex, "B" ),
		used_tex_mb,
		limen::string::si( cont_tex, "B" ),
		has_stats ? stats.frame_rate : 0.0f
	);
}

spec::dreamcast::Window::Window() : m_context(NULL) {}
void spec::dreamcast::Window::create( const spec::dreamcast::Window::vector_t& _size, const spec::dreamcast::Window::title_t& title ) {
	// gdb_init(); // i guess this is specifically when using dcload and not an emulator with gdb support......

	this->setSize(_size);

#if LIMEN_USE_OPENGL && LIMEN_OPENGL_CONTEXT_IN_WINDOW
	this->m_context = (void*) spec::uni::Context::create( settings, *this );
#endif
}

spec::dreamcast::Window::~Window() {
#if LIMEN_OPENGL_CONTEXT_IN_WINDOW
	if ( this->m_context ) {
		spec::Context* context = (spec::Context*) this->m_context;
		context->terminate();
		delete context;
		this->m_context = NULL;
	}
#endif
}
void spec::dreamcast::Window::terminate() {
}

spec::dreamcast::Window::handle_t spec::dreamcast::Window::getHandle() const {
	return NULL; // this->m_handle;
}
spec::dreamcast::Window::vector_t spec::dreamcast::Window::getPosition() const {
	return { 0, 0 };
}
spec::dreamcast::Window::vector_t spec::dreamcast::Window::getSize() const {
	return ::resolution;
}
size_t spec::dreamcast::Window::getRefreshRate() const {
	return 60;
}

void spec::dreamcast::Window::centerWindow() {
}
void spec::dreamcast::Window::setPosition( const spec::dreamcast::Window::vector_t& position ) {
}
void spec::dreamcast::Window::setMousePosition( const spec::dreamcast::Window::vector_t& position ) {
	::cursor = position;
}
spec::dreamcast::Window::vector_t spec::dreamcast::Window::getMousePosition( ) {
	return ::cursor;
}
void spec::dreamcast::Window::setSize( const spec::dreamcast::Window::vector_t& size ) {
	int e = 0;
	vid_pixel_mode_t p = PM_RGB565;

	if ( size.x == 320 && size.y == 240 ) e = DM_320x240;
	else if ( size.x == 640 && size.y == 480 ) e = DM_640x480;
	//else if ( size.x == 800 && size.y == 608 ) e = DM_800x608;
	else if ( size.x == 256 && size.y == 256 ) e = DM_256x256;
	else if ( size.x == 768 && size.y == 480 ) e = DM_768x480;
	else if ( size.x == 768 && size.y == 576 ) e = DM_768x576;

	if ( !e ) {
		LIMEN_MSG_ERROR("invalid resolution set");
		return;
	}

	::resolution = size;
	vid_set_mode(e, p);
	LIMEN_MSG_DEBUG_IN(Render, "Changing resolution to {}", limen::vector::toString( size ));
}

void spec::dreamcast::Window::setTitle( const spec::dreamcast::Window::title_t& title ) {
}
void spec::dreamcast::Window::setIcon( const spec::dreamcast::Window::vector_t& size, uint8_t* pixels ) {
}
void spec::dreamcast::Window::setVisible( bool visibility ) {
}
// a cursor shown (a menu's) with no mouse to move it is nowhere, not resting at the screen's middle for the Gui to take as one hovering there
// (hidden again, the scene's Mouse.Lock has put it back in the middle first)
void spec::dreamcast::Window::setCursorVisible( bool visibility ) {
	if ( visibility && !::mouse.device ) ::cursor = { -1, -1 };
}
void spec::dreamcast::Window::setKeyRepeatEnabled( bool state ) {
//	this->m_keyRepeatEnabled = state;
}

void spec::dreamcast::Window::requestFocus() {
}
bool spec::dreamcast::Window::hasFocus() const {
//	return (limen::Window::focused = true);
	return limen::Window::focused;
}


#include <limen/ext/json/json.h>
void spec::dreamcast::Window::bufferInputs() {
	limen::Window::focused = true;
	// (first in the frame, before processEvents) the keyboard and mouse looked up each frame: one plugged in later, or into another port, is found, one pulled out let go
	::keyboard.device = maple_enum_type( 0, MAPLE_FUNC_KEYBOARD );
	::keyboard.state = ::keyboard.device ? (kbd_state_t*) maple_dev_status( ::keyboard.device ) : NULL;
	::mouse.device = maple_enum_type( 0, MAPLE_FUNC_MOUSE );
	::mouse.state = ::mouse.device ? (mouse_state_t*) maple_dev_status( ::mouse.device ) : NULL;


	limen::inputs::kbm::states::LShift = GetModifier(KBD_MOD_LSHIFT);
	limen::inputs::kbm::states::RShift = GetModifier(KBD_MOD_RSHIFT);

	limen::inputs::kbm::states::LAlt = GetModifier(KBD_MOD_LALT);
	limen::inputs::kbm::states::RAlt = GetModifier(KBD_MOD_RALT);

	limen::inputs::kbm::states::LControl = GetModifier(KBD_MOD_LCTRL);
	limen::inputs::kbm::states::RControl = GetModifier(KBD_MOD_RCTRL);

	limen::inputs::kbm::states::LSystem = GetModifier(KBD_MOD_S1);
	limen::inputs::kbm::states::RSystem = GetModifier(KBD_MOD_S2);

//	limen::inputs::kbm::states::Menu = GetKeyState(KBD_KEY_APPS);
	limen::inputs::kbm::states::SemiColon = GetKeyState(KBD_KEY_SEMICOLON);
	limen::inputs::kbm::states::Slash = GetKeyState(KBD_KEY_SLASH);
//	limen::inputs::kbm::states::Equal = GetKeyState(KBD_KEY_EQUAL);
	limen::inputs::kbm::states::Dash = GetKeyState(KBD_KEY_MINUS);
	limen::inputs::kbm::states::LBracket = GetKeyState(KBD_KEY_LBRACKET);
	limen::inputs::kbm::states::RBracket = GetKeyState(KBD_KEY_RBRACKET);
	limen::inputs::kbm::states::Comma = GetKeyState(KBD_KEY_COMMA);
	limen::inputs::kbm::states::Period = GetKeyState(KBD_KEY_PERIOD);
	limen::inputs::kbm::states::Quote = GetKeyState(KBD_KEY_QUOTE);
	limen::inputs::kbm::states::BackSlash = GetKeyState(KBD_KEY_BACKSLASH);
	limen::inputs::kbm::states::Tilde = GetKeyState(KBD_KEY_TILDE);

	limen::inputs::kbm::states::Escape = GetKeyState(KBD_KEY_ESCAPE);
	limen::inputs::kbm::states::Space = GetKeyState(KBD_KEY_SPACE);
	limen::inputs::kbm::states::Enter = GetKeyState(KBD_KEY_ENTER);
	limen::inputs::kbm::states::BackSpace = GetKeyState(KBD_KEY_BACKSPACE);
	limen::inputs::kbm::states::Tab = GetKeyState(KBD_KEY_TAB);
	limen::inputs::kbm::states::PageUp = GetKeyState(KBD_KEY_PGUP);
	limen::inputs::kbm::states::PageDown = GetKeyState(KBD_KEY_PGDOWN);
	limen::inputs::kbm::states::End = GetKeyState(KBD_KEY_END);
	limen::inputs::kbm::states::Home = GetKeyState(KBD_KEY_HOME);
	limen::inputs::kbm::states::Insert = GetKeyState(KBD_KEY_INSERT);
	limen::inputs::kbm::states::Delete = GetKeyState(KBD_KEY_DEL);
	limen::inputs::kbm::states::Add = GetKeyState(KBD_KEY_PAD_PLUS);
	limen::inputs::kbm::states::Subtract = GetKeyState(KBD_KEY_PAD_MINUS);
	limen::inputs::kbm::states::Multiply = GetKeyState(KBD_KEY_PAD_MULTIPLY);
	limen::inputs::kbm::states::Divide = GetKeyState(KBD_KEY_PAD_DIVIDE);
	limen::inputs::kbm::states::Pause = GetKeyState(KBD_KEY_PAUSE);
	
	limen::inputs::kbm::states::F1 = GetKeyState(KBD_KEY_F1);
	limen::inputs::kbm::states::F2 = GetKeyState(KBD_KEY_F2);
	limen::inputs::kbm::states::F3 = GetKeyState(KBD_KEY_F3);
	limen::inputs::kbm::states::F4 = GetKeyState(KBD_KEY_F4);
	limen::inputs::kbm::states::F5 = GetKeyState(KBD_KEY_F5);
	limen::inputs::kbm::states::F6 = GetKeyState(KBD_KEY_F6);
	limen::inputs::kbm::states::F7 = GetKeyState(KBD_KEY_F7);
	limen::inputs::kbm::states::F8 = GetKeyState(KBD_KEY_F8);
	limen::inputs::kbm::states::F9 = GetKeyState(KBD_KEY_F9);
	limen::inputs::kbm::states::F10 = GetKeyState(KBD_KEY_F10);
	limen::inputs::kbm::states::F11 = GetKeyState(KBD_KEY_F11);
	limen::inputs::kbm::states::F12 = GetKeyState(KBD_KEY_F12);
//	limen::inputs::kbm::states::F13 = GetKeyState(KBD_KEY_F13);
//	limen::inputs::kbm::states::F14 = GetKeyState(KBD_KEY_F14);
//	limen::inputs::kbm::states::F15 = GetKeyState(KBD_KEY_F15);
	
	limen::inputs::kbm::states::Left = GetKeyState(KBD_KEY_LEFT);
	limen::inputs::kbm::states::Right = GetKeyState(KBD_KEY_RIGHT);
	limen::inputs::kbm::states::Up = GetKeyState(KBD_KEY_UP);
	limen::inputs::kbm::states::Down = GetKeyState(KBD_KEY_DOWN);

	limen::inputs::kbm::states::Numpad0 = GetKeyState(KBD_KEY_PAD_0);
	limen::inputs::kbm::states::Numpad1 = GetKeyState(KBD_KEY_PAD_1);
	limen::inputs::kbm::states::Numpad2 = GetKeyState(KBD_KEY_PAD_2);
	limen::inputs::kbm::states::Numpad3 = GetKeyState(KBD_KEY_PAD_3);
	limen::inputs::kbm::states::Numpad4 = GetKeyState(KBD_KEY_PAD_4);
	limen::inputs::kbm::states::Numpad5 = GetKeyState(KBD_KEY_PAD_5);
	limen::inputs::kbm::states::Numpad6 = GetKeyState(KBD_KEY_PAD_6);
	limen::inputs::kbm::states::Numpad7 = GetKeyState(KBD_KEY_PAD_7);
	limen::inputs::kbm::states::Numpad8 = GetKeyState(KBD_KEY_PAD_8);
	limen::inputs::kbm::states::Numpad9 = GetKeyState(KBD_KEY_PAD_9);

	limen::inputs::kbm::states::Q = GetKeyState(KBD_KEY_Q);
	limen::inputs::kbm::states::W = GetKeyState(KBD_KEY_W);
	limen::inputs::kbm::states::E = GetKeyState(KBD_KEY_E);
	limen::inputs::kbm::states::R = GetKeyState(KBD_KEY_R);
	limen::inputs::kbm::states::T = GetKeyState(KBD_KEY_T);
	limen::inputs::kbm::states::Y = GetKeyState(KBD_KEY_Y);
	limen::inputs::kbm::states::U = GetKeyState(KBD_KEY_U);
	limen::inputs::kbm::states::I = GetKeyState(KBD_KEY_I);
	limen::inputs::kbm::states::O = GetKeyState(KBD_KEY_O);
	limen::inputs::kbm::states::P = GetKeyState(KBD_KEY_P);
	
	limen::inputs::kbm::states::A = GetKeyState(KBD_KEY_A);
	limen::inputs::kbm::states::S = GetKeyState(KBD_KEY_S);
	limen::inputs::kbm::states::D = GetKeyState(KBD_KEY_D);
	limen::inputs::kbm::states::F = GetKeyState(KBD_KEY_F);
	limen::inputs::kbm::states::G = GetKeyState(KBD_KEY_G);
	limen::inputs::kbm::states::H = GetKeyState(KBD_KEY_H);
	limen::inputs::kbm::states::J = GetKeyState(KBD_KEY_J);
	limen::inputs::kbm::states::K = GetKeyState(KBD_KEY_K);
	limen::inputs::kbm::states::L = GetKeyState(KBD_KEY_L);
	
	limen::inputs::kbm::states::Z = GetKeyState(KBD_KEY_Z);
	limen::inputs::kbm::states::X = GetKeyState(KBD_KEY_X);
	limen::inputs::kbm::states::C = GetKeyState(KBD_KEY_C);
	limen::inputs::kbm::states::V = GetKeyState(KBD_KEY_V);
	limen::inputs::kbm::states::B = GetKeyState(KBD_KEY_B);
	limen::inputs::kbm::states::N = GetKeyState(KBD_KEY_N);
	limen::inputs::kbm::states::M = GetKeyState(KBD_KEY_M);
	
	limen::inputs::kbm::states::Num1 = GetKeyState(KBD_KEY_1);
	limen::inputs::kbm::states::Num2 = GetKeyState(KBD_KEY_2);
	limen::inputs::kbm::states::Num3 = GetKeyState(KBD_KEY_3);
	limen::inputs::kbm::states::Num4 = GetKeyState(KBD_KEY_4);
	limen::inputs::kbm::states::Num5 = GetKeyState(KBD_KEY_5);
	limen::inputs::kbm::states::Num6 = GetKeyState(KBD_KEY_6);
	limen::inputs::kbm::states::Num7 = GetKeyState(KBD_KEY_7);
	limen::inputs::kbm::states::Num8 = GetKeyState(KBD_KEY_8);
	limen::inputs::kbm::states::Num9 = GetKeyState(KBD_KEY_9);
	limen::inputs::kbm::states::Num0 = GetKeyState(KBD_KEY_0);

	// the mouse: its buttons (left, right, the side's), its wheel (a notch 120 as the PC's; which way is up unverified: no mouse to try), and
	// its motion moving the cursor the client recentres each frame (window.mouse.center), so it looks as a PC's does. (KallistiOS keeps a
	// poll's motion, not their sum: a frame slower than the 60 Hz polls sees the last one's)
	const mouse_state_t* m = ::mouse.state;
	limen::inputs::kbm::states::Mouse1 = m && ( m->buttons & MOUSE_LEFTBUTTON );
	limen::inputs::kbm::states::Mouse2 = m && ( m->buttons & MOUSE_RIGHTBUTTON );
	limen::inputs::kbm::states::Mouse3 = m && ( m->buttons & MOUSE_SIDEBUTTON );
	limen::inputs::kbm::states::MouseWheel = m ? (float) -m->dz * 120.0f : 0.0f;
	if ( m ) {
		using Coordinate = decltype( ::cursor.x );
		::cursor.x = std::clamp<Coordinate>( ::cursor.x + m->dx, 0, (Coordinate) ::resolution.x - 1 );
		::cursor.y = std::clamp<Coordinate>( ::cursor.y + m->dy, 0, (Coordinate) ::resolution.y - 1 );
	}
}
void spec::dreamcast::Window::processEvents() {
	/* Key inputs */ if ( ::asyncParse ) {
		// a key's press and release, against how it was the frame before (all of them let go as a keyboard is pulled out), named as the PC's
		// window names them (what the Gui reads: Return, BackSpace, Left...)
		pod::payloads::windowKey event{
			{ "window:Key", "os" },
			{ "", 0, -1, false, {
				.alt = GetModifier( KBD_MOD_LALT ) || GetModifier( KBD_MOD_RALT ),
				.ctrl = GetModifier( KBD_MOD_LCTRL ) || GetModifier( KBD_MOD_RCTRL ),
				.shift = GetModifier( KBD_MOD_LSHIFT ) || GetModifier( KBD_MOD_RSHIFT ),
				.sys = GetModifier( KBD_MOD_S1 ) || GetModifier( KBD_MOD_S2 ),
			} }
		};
		for ( int key = KBD_KEY_A; key < KBD_MAX_KEYS; ++key ) { // (below A: no key and the rollover errors, a state of the report, not keys)
			const bool down = ::keyboard.state && ::keyboard.state->key_states[key].is_down;
			if ( down == ::keysDown[key] ) continue;
			::keysDown[key] = down;
			const auto code = GetKeyName( (uint8_t) key );
			if ( code.empty() ) continue;
			event.key.code = code;
			event.key.raw = (unsigned long) key;
			event.key.state = down ? -1 : 1;
			this->pushEvent( event.type, event );
			this->pushEvent( event.type + "." + code, event );
		}
		// what is typed: KallistiOS's queue of keys, repeated while held, as its keymap and Shift make them characters (control characters come as
		// keys). Popped raw and translated here: translated, a key with no character comes back as its code, Up's 0x52 an 'R'
		if ( ::keyboard.device ) for ( int raw; ( raw = kbd_queue_pop( ::keyboard.device, false ) ) != KBD_QUEUE_END; ) {
			kbd_mods_t mods; mods.raw = ( raw >> 8 ) & 0xff;
			kbd_leds_t leds; leds.raw = ( raw >> 16 ) & 0xff;
			const int c = (unsigned char) kbd_key_to_ascii( (kbd_key_t) ( raw & 0xff ), ::keyboard.state ? ::keyboard.state->region : KBD_REGION_US, mods, leds );
			if ( c < 32 || c > 126 ) continue;
			pod::payloads::windowTextEntered text{ { "window:Text.Entered", "os" }, { (uint32_t) c, limen::stl::string( 1, (char) c ) } };
			this->pushEvent( text.type, text );
		}
	}
}
bool spec::dreamcast::Window::pollEvents( bool block ) {
	if ( this->m_events.empty() ) {
		do {
			this->processEvents();
		} while ( block && this->m_events.empty() );
	}

	this->dispatchEvents();
	return true;
}

void spec::dreamcast::Window::registerWindowClass() {
}
void spec::dreamcast::Window::processEvent(/*UINT message, WPARAM wParam, LPARAM lParam*/) {
}

void spec::dreamcast::Window::setTracking(bool state) {
}
void spec::dreamcast::Window::setMouseGrabbed(bool state) {
//	this->m_mouseGrabbed = state;
	this->grabMouse(state);
}
void spec::dreamcast::Window::grabMouse(bool state) {
}
pod::Vector2ui spec::dreamcast::Window::getResolution_v() {
	return ::resolution;
}

void spec::dreamcast::Window::toggleFullscreen( bool borderless ) {
}

bool spec::dreamcast::Window::isKeyPressed_v(const limen::stl::string& key) {
	const auto code = GetKeyCode(key);
	return code && GetKeyState( code );
}

void spec::dreamcast::Window::display() {
#if LIMEN_USE_OPENGL && LIMEN_OPENGL_CONTEXT_IN_WINDOW
	if ( this->m_context ){
		spec::Context* context = (spec::Context*) this->m_context;
		if ( context->setActive(true) ) context->display();
	}
#endif
}

#endif