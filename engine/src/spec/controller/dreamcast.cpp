#include <limen/spec/controller/controller.h>
#include <limen/spec/controller/dreamcast.h>
#include <limen/utils/string/ext.h>
#include <algorithm>
#include <cstring>

// a maple controller read the same on any platform: KallistiOS' bits (dc/maple/controller.h), checked against its own on the Dreamcast
namespace {
	namespace maple {
		// cont_state_t's buttons
		constexpr uint32_t C = 1u << 0, B = 1u << 1, A = 1u << 2, START = 1u << 3, UP = 1u << 4, DOWN = 1u << 5, LEFT = 1u << 6, RIGHT = 1u << 7;
		constexpr uint32_t Z = 1u << 8, Y = 1u << 9, X = 1u << 10, D = 1u << 11, UP2 = 1u << 12, DOWN2 = 1u << 13, LEFT2 = 1u << 14, RIGHT2 = 1u << 15;
		// a controller's capabilities (its function data)
		namespace capability {
			constexpr uint32_t RTRIG = 1u << 8, LTRIG = 1u << 9, ANALOG_X = 1u << 10, ANALOG_Y = 1u << 11, ANALOG2_X = 1u << 12, ANALOG2_Y = 1u << 13;
			constexpr uint32_t Z = 1u << 16, Y = 1u << 17, X = 1u << 18, D = 1u << 19, UP2 = 1u << 20, DOWN2 = 1u << 21, LEFT2 = 1u << 22, RIGHT2 = 1u << 23;
			constexpr uint32_t C = 1u << 24, B = 1u << 25, A = 1u << 26, START = 1u << 27, UP = 1u << 28, DOWN = 1u << 29, LEFT = 1u << 30, RIGHT = 1u << 31;
		}
	}
	namespace button = limen::controller::button;
	namespace axis = limen::controller::axis;

	// a maple button: its bit, its capability's, and the engine's by where it is (A south, B east, X west, Y north)
	struct Button { uint32_t bit, capability, engine; };
	constexpr Button buttons[] = {
		{ maple::A, maple::capability::A, button::SOUTH }, { maple::B, maple::capability::B, button::EAST },
		{ maple::X, maple::capability::X, button::WEST }, { maple::Y, maple::capability::Y, button::NORTH },
		{ maple::START, maple::capability::START, button::START },
		{ maple::UP, maple::capability::UP, button::UP }, { maple::DOWN, maple::capability::DOWN, button::DOWN },
		{ maple::LEFT, maple::capability::LEFT, button::LEFT }, { maple::RIGHT, maple::capability::RIGHT, button::RIGHT },
		{ maple::C, maple::capability::C, button::C }, { maple::Z, maple::capability::Z, button::Z }, { maple::D, maple::capability::D, button::D },
		{ maple::UP2, maple::capability::UP2, button::UP2 }, { maple::DOWN2, maple::capability::DOWN2, button::DOWN2 },
		{ maple::LEFT2, maple::capability::LEFT2, button::LEFT2 }, { maple::RIGHT2, maple::capability::RIGHT2, button::RIGHT2 },
	};
	// an axis: its capability's and the engine's (the stick the left, the second the right)
	struct Axis { uint32_t capability; uint8_t engine; };
	constexpr Axis axes[] = {
		{ maple::capability::LTRIG, axis::LEFT_TRIGGER }, { maple::capability::RTRIG, axis::RIGHT_TRIGGER },
		{ maple::capability::ANALOG_X, axis::LEFT_STICK_X }, { maple::capability::ANALOG_Y, axis::LEFT_STICK_Y },
		{ maple::capability::ANALOG2_X, axis::RIGHT_STICK_X }, { maple::capability::ANALOG2_Y, axis::RIGHT_STICK_Y },
	};
	template<size_t N> void copy( char (&into)[N], const limen::stl::string& text ) {
		const size_t n = std::min( text.size(), N - 1 );
		std::memcpy( into, text.data(), n );
		into[n] = '\0';
	}
}

void spec::dreamcast::controller::describe( pod::Controller& pad, uint32_t capabilities, const limen::stl::string& name ) {
	const uint8_t port = pad.port;
	pad = {};
	pad.kind = limen::controller::PAD; pad.port = port;
	pad.labels = limen::controller::DREAMCAST;
	pad.connected = true;
	for ( const auto& mapped : ::buttons ) if ( capabilities & mapped.capability ) pad.has |= mapped.engine;
	for ( const auto& mapped : ::axes ) if ( capabilities & mapped.capability ) pad.analogs |= 1u << mapped.engine;
	// cont_has_capabilities( device, CONT_CAPABILITY_ANALOG2_X | CONT_CAPABILITY_ANALOG2_Y ): the standard dual-stick set
	// else the Dreamcast's: its own controller (cont_is_type( device, CONT_TYPE_STANDARD_CONTROLLER ): one stick), and the rest with one stick or none
	const uint32_t second = maple::capability::ANALOG2_X | maple::capability::ANALOG2_Y;
	::copy( pad.set, ( capabilities & second ) == second ? "standard" : "dreamcast" );
	::copy( pad.name, name );
}
void spec::dreamcast::controller::read( pod::Controller& pad, uint32_t buttons, int ltrig, int rtrig, int joyx, int joyy, int joy2x, int joy2y ) {
	pad.buttons = 0;
	for ( const auto& mapped : ::buttons ) if ( buttons & mapped.bit ) pad.buttons |= mapped.engine;
	pad.buttons &= pad.has; // (what it does not have reads as up)
	const auto trigger = []( int value ) { return std::clamp( value / 255.0f, 0.0f, 1.0f ); };
	const auto stick = []( int value ) { return std::clamp( value / 128.0f, -1.0f, 1.0f ); };
	const float values[] = { trigger( ltrig ), trigger( rtrig ), stick( joyx ), -stick( joyy ), stick( joy2x ), -stick( joy2y ) }; // (+y up)
	for ( size_t i = 0; i < sizeof( ::axes ) / sizeof( ::axes[0] ); ++i ) pad.axes[::axes[i].engine] = ( pad.analogs & ( 1u << ::axes[i].engine ) ) ? values[i] : 0.0f;
}

#if LIMEN_ENV_DREAMCAST
#include <kos.h>
#include <limen/utils/io/fmt.h>

static_assert( ::maple::C == CONT_C && ::maple::B == CONT_B && ::maple::A == CONT_A && ::maple::START == CONT_START && ::maple::UP == CONT_DPAD_UP && ::maple::DOWN == CONT_DPAD_DOWN
	&& ::maple::LEFT == CONT_DPAD_LEFT && ::maple::RIGHT == CONT_DPAD_RIGHT && ::maple::Z == CONT_Z && ::maple::Y == CONT_Y && ::maple::X == CONT_X && ::maple::D == CONT_D
	&& ::maple::UP2 == CONT_DPAD2_UP && ::maple::DOWN2 == CONT_DPAD2_DOWN && ::maple::LEFT2 == CONT_DPAD2_LEFT && ::maple::RIGHT2 == CONT_DPAD2_RIGHT, "maple's buttons as KallistiOS has them" );
static_assert( ::maple::capability::RTRIG == CONT_CAPABILITY_RTRIG && ::maple::capability::LTRIG == CONT_CAPABILITY_LTRIG && ::maple::capability::ANALOG_X == CONT_CAPABILITY_ANALOG_X
	&& ::maple::capability::ANALOG_Y == CONT_CAPABILITY_ANALOG_Y && ::maple::capability::ANALOG2_X == CONT_CAPABILITY_ANALOG2_X && ::maple::capability::ANALOG2_Y == CONT_CAPABILITY_ANALOG2_Y
	&& ::maple::capability::Z == CONT_CAPABILITY_Z && ::maple::capability::Y == CONT_CAPABILITY_Y && ::maple::capability::X == CONT_CAPABILITY_X && ::maple::capability::D == CONT_CAPABILITY_D
	&& ::maple::capability::UP2 == CONT_CAPABILITY_DPAD2_UP && ::maple::capability::DOWN2 == CONT_CAPABILITY_DPAD2_DOWN && ::maple::capability::LEFT2 == CONT_CAPABILITY_DPAD2_LEFT
	&& ::maple::capability::RIGHT2 == CONT_CAPABILITY_DPAD2_RIGHT && ::maple::capability::C == CONT_CAPABILITY_C && ::maple::capability::B == CONT_CAPABILITY_B && ::maple::capability::A == CONT_CAPABILITY_A
	&& ::maple::capability::START == CONT_CAPABILITY_START && ::maple::capability::UP == CONT_CAPABILITY_DPAD_UP && ::maple::capability::DOWN == CONT_CAPABILITY_DPAD_DOWN
	&& ::maple::capability::LEFT == CONT_CAPABILITY_DPAD_LEFT && ::maple::capability::RIGHT == CONT_CAPABILITY_DPAD_RIGHT, "maple's capabilities as KallistiOS has them" );

namespace {
	bool ours[limen::controller::PORTS] = {}; // a port's pad is a maple controller's (not the console's)
	// its capabilities, by KallistiOS' test of each
	uint32_t capabilitiesOf( const maple_device_t* device ) {
		uint32_t capabilities = 0;
		for ( uint32_t bit = 0; bit < 32; ++bit ) if ( cont_has_capabilities( device, 1u << bit ) > 0 ) capabilities |= 1u << bit;
		return capabilities;
	}
	limen::stl::string nameOf( const maple_device_t* device ) {
		const char* name = device->info.product_name;
		return limen::string::trim( limen::stl::string( name, std::find( name, name + sizeof( device->info.product_name ), '\0' ) ) ); // (not always ended)
	}
}

void spec::dreamcast::controller::initialize() {}
void spec::dreamcast::controller::tick() {
	for ( size_t port = 0; port < limen::controller::PORTS && port < MAPLE_PORT_COUNT; ++port ) {
		auto& pad = limen::controller::at( limen::controller::PAD, port );
		maple_device_t* device = maple_enum_dev( (int) port, 0 );
		cont_state_t* state = device && device->valid && ( device->info.functions & MAPLE_FUNC_CONTROLLER ) ? (cont_state_t*) maple_dev_status( device ) : NULL;
		if ( !state ) {
			if ( ::ours[port] ) { LIMEN_MSG_INFO( "pad {}: gone", (char) ( 'A' + port ) ); limen::controller::disconnect( pad ); ::ours[port] = false; }
			continue;
		}
		if ( !::ours[port] || !pad.connected ) {
			const uint32_t capabilities = ::capabilitiesOf( device );
			spec::dreamcast::controller::describe( pad, capabilities, ::nameOf( device ) );
			::ours[port] = true;
			LIMEN_MSG_INFO( "pad {}: {} (capabilities {:#010x}, a standard controller: {}, a second stick: {}), the {} binding set", (char) ( 'A' + port ), (const char*) pad.name, capabilities,
				cont_is_type( device, CONT_TYPE_STANDARD_CONTROLLER ) == 1, cont_has_capabilities( device, CONT_CAPABILITY_ANALOG2_X | CONT_CAPABILITY_ANALOG2_Y ) == 1, (const char*) pad.set );
		}
		spec::dreamcast::controller::read( pad, state->buttons, state->ltrig, state->rtrig, state->joyx, state->joyy, state->joy2x, state->joy2y );
	}
}
void spec::dreamcast::controller::terminate() {}
#endif
