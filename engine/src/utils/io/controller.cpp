#include <limen/utils/io/controller.h>
#include <limen/utils/string/ext.h>

namespace {
	namespace button = limen::controller::button;
	namespace axis = limen::controller::axis;

	// a pad's controls, and what each is called on an Xbox, a Dreamcast and a PlayStation pad
	struct Named { pod::Control control; const char* labels[3]; };
	const limen::stl::vector<Named>& padNamed() {
		static const limen::stl::vector<Named> list = {
			{ { "south", button::SOUTH }, { "A", "A", "Cross" } },
			{ { "east", button::EAST }, { "B", "B", "Circle" } },
			{ { "west", button::WEST }, { "X", "X", "Square" } },
			{ { "north", button::NORTH }, { "Y", "Y", "Triangle" } },
			{ { "left_shoulder", button::LEFT_SHOULDER }, { "LB", "LB", "L1" } },
			{ { "right_shoulder", button::RIGHT_SHOULDER }, { "RB", "RB", "R1" } },
			{ { "left_trigger", 0, axis::LEFT_TRIGGER, 1 }, { "LT", "L", "L2" } },
			{ { "right_trigger", 0, axis::RIGHT_TRIGGER, 1 }, { "RT", "R", "R2" } },
			{ { "left_stick", button::LEFT_STICK, axis::LEFT_STICK_X, 2 }, { "LS", "Stick", "L3" } },
			{ { "right_stick", button::RIGHT_STICK, axis::RIGHT_STICK_X, 2 }, { "RS", "Stick 2", "R3" } },
			{ { "start", button::START }, { "Start", "Start", "Start" } },
			{ { "back", button::BACK }, { "Back", "Back", "Select" } },
			{ { "up", button::UP }, { "D-pad Up", "D-pad Up", "D-pad Up" } },
			{ { "down", button::DOWN }, { "D-pad Down", "D-pad Down", "D-pad Down" } },
			{ { "left", button::LEFT }, { "D-pad Left", "D-pad Left", "D-pad Left" } },
			{ { "right", button::RIGHT }, { "D-pad Right", "D-pad Right", "D-pad Right" } },
			{ { "c", button::C }, { "C", "C", "C" } },
			{ { "z", button::Z }, { "Z", "Z", "Z" } },
			{ { "d", button::D }, { "D", "D", "D" } },
			{ { "up2", button::UP2 }, { "D-pad 2 Up", "D-pad 2 Up", "D-pad 2 Up" } },
			{ { "down2", button::DOWN2 }, { "D-pad 2 Down", "D-pad 2 Down", "D-pad 2 Down" } },
			{ { "left2", button::LEFT2 }, { "D-pad 2 Left", "D-pad 2 Left", "D-pad 2 Left" } },
			{ { "right2", button::RIGHT2 }, { "D-pad 2 Right", "D-pad 2 Right", "D-pad 2 Right" } },
		};
		return list;
	}
	// a hand's (a Valve Index controller's), and what each is called
	const limen::stl::vector<Named>& handNamed() {
		static const limen::stl::vector<Named> list = {
			{ { "a", button::A }, { "A" } },
			{ { "b", button::B }, { "B" } },
			{ { "stick", button::STICK, axis::STICK_X, 2 }, { "Stick" } },
			{ { "trigger", button::TRIGGER, axis::TRIGGER, 1 }, { "Trigger" } },
			{ { "grip", button::GRIP, axis::GRIP, 1 }, { "Grip" } },
			{ { "trackpad", button::TRACKPAD, axis::TRACKPAD_X, 2 }, { "Trackpad" } },
			{ { "system", button::SYSTEM }, { "System" } },
		};
		return list;
	}
	const limen::stl::vector<Named>& named( limen::controller::Kind kind ) { return kind == limen::controller::PAD ? ::padNamed() : ::handNamed(); }
	limen::stl::vector<pod::Control> controlsOf( limen::controller::Kind kind ) {
		limen::stl::vector<pod::Control> list;
		for ( const auto& entry : ::named( kind ) ) list.emplace_back( entry.control );
		return list;
	}
}

limen::stl::vector<pod::Controller>& limen::controller::list() {
	static limen::stl::vector<pod::Controller> devices = []{
		limen::stl::vector<pod::Controller> list( PORTS + 2 );
		for ( size_t i = 0; i < PORTS; ++i ) list[i].port = (uint8_t) i;
		list[PORTS].kind = LEFT_HAND;
		list[PORTS + 1].kind = RIGHT_HAND;
		return list;
	}();
	return devices;
}
pod::Controller& limen::controller::at( Kind kind, size_t port ) {
	auto& devices = limen::controller::list();
	if ( kind == LEFT_HAND ) return devices[PORTS];
	if ( kind == RIGHT_HAND ) return devices[PORTS + 1];
	return devices[port < PORTS ? port : PORTS - 1];
}
const pod::Controller* limen::controller::first( Kind kind ) {
	for ( const auto& device : limen::controller::list() ) if ( device.connected && device.kind == kind ) return &device;
	return NULL;
}
void limen::controller::disconnect( pod::Controller& device ) {
	const uint8_t kind = device.kind, port = device.port;
	device = {};
	device.kind = kind; device.port = port;
}

const char* limen::controller::name( Kind kind ) {
	switch ( kind ) {
		case LEFT_HAND: return "left_hand";
		case RIGHT_HAND: return "right_hand";
		default: return "pad";
	}
}
const limen::stl::vector<pod::Control>& limen::controller::controls( Kind kind ) {
	static const limen::stl::vector<pod::Control> pad = ::controlsOf( PAD ), hand = ::controlsOf( LEFT_HAND );
	return kind == PAD ? pad : hand;
}
const pod::Control* limen::controller::find( Kind kind, const limen::stl::string& name ) {
	const auto lower = limen::string::lowercase( name );
	for ( const auto& control : limen::controller::controls( kind ) ) if ( lower == control.name ) return &control;
	return NULL;
}
bool limen::controller::parse( const limen::stl::string& name, Kind& kind, const pod::Control*& control ) {
	const size_t dot = name.find( '.' );
	if ( dot == limen::stl::string::npos ) return false;
	const auto device = limen::string::lowercase( name.substr( 0, dot ) );
	for ( uint8_t k = 0; k < KINDS; ++k ) {
		if ( device != limen::controller::name( (Kind) k ) ) continue;
		const auto* found = limen::controller::find( (Kind) k, name.substr( dot + 1 ) );
		if ( !found ) return false;
		kind = (Kind) k; control = found;
		return true;
	}
	return false;
}

bool limen::controller::has( const pod::Controller& device, const pod::Control& control ) {
	return ( control.button && ( device.has & control.button ) ) || ( control.axis >= 0 && ( device.analogs & ( 1u << control.axis ) ) );
}
bool limen::controller::down( const pod::Controller& device, const pod::Control& control ) {
	return ( device.buttons & control.button ) || ( control.axes == 1 && control.axis >= 0 && device.axes[control.axis] > 0.5f );
}
bool limen::controller::down( Kind kind, uint32_t buttons ) {
	for ( const auto& device : limen::controller::list() ) if ( device.connected && device.kind == kind && ( device.buttons & buttons ) ) return true;
	return false;
}
float limen::controller::value( const pod::Controller& device, const pod::Control& control ) {
	if ( control.axes == 1 && control.axis >= 0 ) return device.axes[control.axis];
	return ( device.buttons & control.button ) ? 1.0f : 0.0f;
}
pod::Vector2f limen::controller::stick( const pod::Controller& device, const pod::Control& control ) {
	if ( control.axes != 2 || control.axis < 0 ) return {};
	return { device.axes[control.axis], device.axes[control.axis + 1] };
}
const char* limen::controller::label( const pod::Controller& device, const pod::Control& control ) {
	const auto kind = (Kind) device.kind;
	for ( const auto& entry : ::named( kind ) ) {
		if ( limen::stl::string( entry.control.name ) != control.name ) continue;
		return kind == PAD ? entry.labels[device.labels <= PLAYSTATION ? device.labels : XBOX] : entry.labels[0];
	}
	return control.name;
}
