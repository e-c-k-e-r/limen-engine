// the controllers as devices, a bind's names, and a pad binding by the set its capabilities chose (`test Controller`)
#include <limen/utils/io/controller.h>
#include <limen/utils/io/inputs.h>
#include <limen/spec/controller/dreamcast.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/tests/tests.h>
#include <cmath>

namespace {
	namespace button = limen::controller::button;
	namespace axis = limen::controller::axis;
	// KallistiOS' capability masks: its own controller's (CONT_TYPE_STANDARD_CONTROLLER: A B X Y Start, the triggers, the D-pad, one stick), a BlueRetro adapter's
	// (that, C and Z, the second stick), an arcade stick's (no stick: A B X Y Start, C Z, the D-pad), one with half a second stick
	constexpr uint32_t DREAMCAST = 0xfe060f00, BLUERETRO = 0xff073f00, ARCADE = 0xff070000, HALF = 0xfe061f00;
	// cont_state_t's bits
	constexpr uint32_t CONT_C = 1u << 0, CONT_A = 1u << 2, CONT_Y = 1u << 9;

	// the devices as they were, and the binds read again from the settings, whatever a test did
	struct Restore {
		limen::stl::vector<pod::Controller> devices = limen::controller::list();
		~Restore() {
			limen::controller::list() = devices;
			limen::settings::Changed changed; changed.name = "input.binds";
			limen::hook::call( "settings:Changed", changed );
		}
	};
	// a frame of the binds: the actions they hold now
	void frame() { limen::inputs::frame(); limen::inputs::endFrame(); }
	const pod::Control& control( limen::controller::Kind kind, const char* name ) { static const pod::Control none; const auto* c = limen::controller::find( kind, name ); return c ? *c : none; }
}

TEST(Controller_DevicesArePadsByPortThenTheHands, {
	auto& list = limen::controller::list();
	EXPECT_EQ( list.size(), limen::controller::PORTS + 2 );
	for ( size_t port = 0; port < limen::controller::PORTS; ++port ) {
		auto& pad = limen::controller::at( limen::controller::PAD, port );
		EXPECT_TRUE( &pad == &list[port] );
		EXPECT_EQ( (int) pad.kind, (int) limen::controller::PAD );
		EXPECT_EQ( (size_t) pad.port, port );
	}
	EXPECT_EQ( (int) limen::controller::at( limen::controller::LEFT_HAND ).kind, (int) limen::controller::LEFT_HAND );
	EXPECT_EQ( (int) limen::controller::at( limen::controller::RIGHT_HAND ).kind, (int) limen::controller::RIGHT_HAND );
	EXPECT_TRUE( &limen::controller::at( limen::controller::LEFT_HAND ) != &limen::controller::at( limen::controller::RIGHT_HAND ) );
})

// a device's state read by its controls: a button, a trigger past half, a stick; let go, only its kind and port stay
TEST(Controller_AStateReadsByItsControls, {
	Restore restore;
	auto& pad = limen::controller::at( limen::controller::PAD, 3 );
	limen::controller::disconnect( pad );
	pad.connected = true;
	pad.has = button::SOUTH | button::START;
	pad.analogs = 1u << axis::LEFT_TRIGGER | 1u << axis::LEFT_STICK_X | 1u << axis::LEFT_STICK_Y;
	pad.buttons = button::SOUTH;
	pad.axes[axis::LEFT_TRIGGER] = 0.7f; pad.axes[axis::LEFT_STICK_X] = 0.3f; pad.axes[axis::LEFT_STICK_Y] = -0.4f;
	const auto& south = ::control( limen::controller::PAD, "south" ), &east = ::control( limen::controller::PAD, "east" );
	const auto& trigger = ::control( limen::controller::PAD, "left_trigger" ), &stick = ::control( limen::controller::PAD, "left_stick" );
	EXPECT_TRUE( limen::controller::down( pad, south ) );
	EXPECT_FALSE( limen::controller::down( pad, east ) );
	EXPECT_TRUE( limen::controller::has( pad, south ) ); EXPECT_FALSE( limen::controller::has( pad, east ) );
	EXPECT_TRUE( limen::controller::has( pad, stick ) ); EXPECT_TRUE( limen::controller::has( pad, trigger ) );
	EXPECT_TRUE( limen::controller::down( pad, trigger ) ); // (past half)
	EXPECT_FLOAT_EQ( limen::controller::value( pad, trigger ), 0.7f );
	EXPECT_FLOAT_EQ( limen::controller::stick( pad, stick ).x, 0.3f ); EXPECT_FLOAT_EQ( limen::controller::stick( pad, stick ).y, -0.4f );
	EXPECT_FALSE( limen::controller::down( pad, stick ) ); // (a stick is down by its click)
	pad.axes[axis::LEFT_TRIGGER] = 0.3f;
	EXPECT_FALSE( limen::controller::down( pad, trigger ) );
	EXPECT_TRUE( limen::inputs::key( "pad.south" ) );
	EXPECT_TRUE( limen::controller::down( limen::controller::PAD, button::SOUTH | button::START ) );
	limen::controller::disconnect( pad );
	EXPECT_FALSE( pad.connected ); EXPECT_EQ( pad.buttons, 0u ); EXPECT_EQ( pad.has, 0u ); EXPECT_FLOAT_EQ( pad.axes[axis::LEFT_STICK_X], 0.0f );
	EXPECT_EQ( (int) pad.port, 3 ); EXPECT_EQ( (int) pad.kind, (int) limen::controller::PAD );
})

// a bind names a device and its control (pad.south, right_hand.a; any case), the old names none; each is called on a pad as that pad's buttons are
TEST(Controller_ABindNamesADeviceAndAControl, {
	limen::controller::Kind kind = limen::controller::KINDS; const pod::Control* control = NULL;
	EXPECT_TRUE( limen::controller::parse( "pad.south", kind, control ) );
	EXPECT_EQ( (int) kind, (int) limen::controller::PAD ); EXPECT_TRUE( control && control->button == button::SOUTH );
	EXPECT_TRUE( limen::controller::parse( "PAD.Left_Trigger", kind, control ) );
	EXPECT_TRUE( control && control->axis == axis::LEFT_TRIGGER && control->axes == 1 );
	EXPECT_TRUE( limen::controller::parse( "pad.right_stick", kind, control ) );
	EXPECT_TRUE( control && control->button == button::RIGHT_STICK && control->axis == axis::RIGHT_STICK_X && control->axes == 2 );
	EXPECT_TRUE( limen::controller::parse( "right_hand.a", kind, control ) );
	EXPECT_EQ( (int) kind, (int) limen::controller::RIGHT_HAND ); EXPECT_TRUE( control && control->button == button::A );
	EXPECT_TRUE( limen::controller::parse( "left_hand.trackpad", kind, control ) );
	EXPECT_EQ( (int) kind, (int) limen::controller::LEFT_HAND ); EXPECT_TRUE( control && control->axis == axis::TRACKPAD_X );
	EXPECT_FALSE( limen::controller::parse( "pad.a", kind, control ) ); // (a pad's are by where they are)
	EXPECT_FALSE( limen::controller::parse( "pad.trigger", kind, control ) );
	EXPECT_FALSE( limen::controller::parse( "left_hand.south", kind, control ) );
	EXPECT_FALSE( limen::controller::parse( "pad", kind, control ) );
	EXPECT_FALSE( limen::controller::parse( "pad.south.x", kind, control ) );
	EXPECT_FALSE( limen::controller::parse( "R_A", kind, control ) );
	EXPECT_FALSE( limen::controller::parse( "W", kind, control ) );
	limen::stl::string name;
	EXPECT_TRUE( limen::inputs::bindable( "Pad.C", &name ) ); EXPECT_EQ( name, limen::stl::string( "pad.c" ) );
	EXPECT_TRUE( limen::inputs::bindable( "left_hand.grip", &name ) ); EXPECT_EQ( name, limen::stl::string( "left_hand.grip" ) );
	EXPECT_FALSE( limen::inputs::bindable( "START" ) ); EXPECT_FALSE( limen::inputs::bindable( "L_DPAD_UP" ) );

	pod::Controller pad;
	const auto& south = ::control( limen::controller::PAD, "south" ), &trigger = ::control( limen::controller::PAD, "left_trigger" );
	pad.labels = limen::controller::XBOX; EXPECT_EQ( limen::stl::string( limen::controller::label( pad, south ) ), limen::stl::string( "A" ) ); EXPECT_EQ( limen::stl::string( limen::controller::label( pad, trigger ) ), limen::stl::string( "LT" ) );
	pad.labels = limen::controller::DREAMCAST; EXPECT_EQ( limen::stl::string( limen::controller::label( pad, south ) ), limen::stl::string( "A" ) ); EXPECT_EQ( limen::stl::string( limen::controller::label( pad, trigger ) ), limen::stl::string( "L" ) );
	pad.labels = limen::controller::PLAYSTATION; EXPECT_EQ( limen::stl::string( limen::controller::label( pad, south ) ), limen::stl::string( "Cross" ) ); EXPECT_EQ( limen::stl::string( limen::controller::label( pad, trigger ) ), limen::stl::string( "L2" ) );
	pod::Controller hand; hand.kind = limen::controller::RIGHT_HAND;
	EXPECT_EQ( limen::stl::string( limen::controller::label( hand, ::control( limen::controller::RIGHT_HAND, "trigger" ) ) ), limen::stl::string( "Trigger" ) );
	EXPECT_EQ( limen::inputs::label( "right_hand.a" ), limen::stl::string( "Right A" ) );
	EXPECT_EQ( limen::inputs::label( "LShift" ), limen::stl::string( "LShift" ) );
})

// a Dreamcast pad as KallistiOS gives it: what it has by its capabilities, its binding set by whether it has the second stick (its name says nothing: a BlueRetro is a "Dreamcast Controller" too)
TEST(Controller_ADreamcastPadsSetIsChosenByItsCapabilities, {
	pod::Controller pad;
	spec::dreamcast::controller::describe( pad, ::DREAMCAST, "Dreamcast Controller" );
	EXPECT_TRUE( pad.connected );
	EXPECT_EQ( limen::stl::string( pad.set ), limen::stl::string( "dreamcast" ) );
	EXPECT_EQ( (int) pad.labels, (int) limen::controller::DREAMCAST );
	EXPECT_EQ( pad.has, button::SOUTH | button::EAST | button::WEST | button::NORTH | button::START | button::UP | button::DOWN | button::LEFT | button::RIGHT );
	EXPECT_EQ( pad.analogs, 1u << axis::LEFT_TRIGGER | 1u << axis::RIGHT_TRIGGER | 1u << axis::LEFT_STICK_X | 1u << axis::LEFT_STICK_Y );
	EXPECT_FALSE( limen::controller::has( pad, ::control( limen::controller::PAD, "right_stick" ) ) );
	EXPECT_FALSE( limen::controller::has( pad, ::control( limen::controller::PAD, "c" ) ) );
	// its state: A and Y down (C it has not), the stick up and right, the left trigger in, the second stick it has not
	spec::dreamcast::controller::read( pad, ::CONT_A | ::CONT_Y | ::CONT_C, 255, 0, 127, -128, 100, 0 );
	EXPECT_EQ( pad.buttons, button::SOUTH | button::NORTH );
	EXPECT_FLOAT_EQ( pad.axes[axis::LEFT_TRIGGER], 1.0f ); EXPECT_FLOAT_EQ( pad.axes[axis::RIGHT_TRIGGER], 0.0f );
	EXPECT_NEAR( pad.axes[axis::LEFT_STICK_X], 1.0f, 0.01f ); EXPECT_FLOAT_EQ( pad.axes[axis::LEFT_STICK_Y], 1.0f ); // (+y up)
	EXPECT_FLOAT_EQ( pad.axes[axis::RIGHT_STICK_X], 0.0f );

	pod::Controller blueRetro;
	spec::dreamcast::controller::describe( blueRetro, ::BLUERETRO, "Dreamcast Controller" );
	EXPECT_EQ( limen::stl::string( blueRetro.set ), limen::stl::string( "standard" ) );
	EXPECT_TRUE( limen::controller::has( blueRetro, ::control( limen::controller::PAD, "right_stick" ) ) );
	EXPECT_TRUE( limen::controller::has( blueRetro, ::control( limen::controller::PAD, "c" ) ) && limen::controller::has( blueRetro, ::control( limen::controller::PAD, "z" ) ) );
	EXPECT_FALSE( limen::controller::has( blueRetro, ::control( limen::controller::PAD, "d" ) ) );
	spec::dreamcast::controller::read( blueRetro, ::CONT_C, 0, 0, 0, 0, -128, 64 );
	EXPECT_EQ( blueRetro.buttons, button::C );
	EXPECT_FLOAT_EQ( blueRetro.axes[axis::RIGHT_STICK_X], -1.0f ); EXPECT_FLOAT_EQ( blueRetro.axes[axis::RIGHT_STICK_Y], -0.5f );

	pod::Controller arcade, half;
	spec::dreamcast::controller::describe( arcade, ::ARCADE );
	spec::dreamcast::controller::describe( half, ::HALF );
	EXPECT_EQ( limen::stl::string( arcade.set ), limen::stl::string( "dreamcast" ) ); // (one stick or none: the Dreamcast's)
	EXPECT_EQ( limen::stl::string( half.set ), limen::stl::string( "dreamcast" ) ); // (both of the second stick's axes, or not it)
})

// each pad binds by its set: a Dreamcast pad's south is the dreamcast set's, a BlueRetro's the standard's; its sticks as its set gives them roles, past its dead middle;
// input.pad.set binds every pad by one; a pad's button outside a set binds nothing
TEST(Controller_EachPadBindsByItsSet, {
	Restore restore;
	auto& dreamcast = limen::controller::at( limen::controller::PAD, 2 ), &blueRetro = limen::controller::at( limen::controller::PAD, 3 );
	spec::dreamcast::controller::describe( dreamcast, ::DREAMCAST );
	spec::dreamcast::controller::describe( blueRetro, ::BLUERETRO );
	pod::BindingSet one, two;
	one.name = "dreamcast"; one.binds = { { "pad.south", "+tests_dreamcast" } }; one.sticks = { { "look", "left_stick" } }; one.deadzone = 0.2f;
	two.name = "standard"; two.binds = { { "pad.south", "+tests_standard" } }; two.sticks = { { "move", "left_stick" }, { "look", "right_stick" } }; two.deadzone = 0.2f;
	limen::inputs::bind( { { "pad.east", "+tests_outside" } }, { one, two }, "" );

	dreamcast.buttons = button::SOUTH; ::frame();
	EXPECT_TRUE( limen::inputs::action( "tests_dreamcast" ) ); EXPECT_FALSE( limen::inputs::action( "tests_standard" ) );
	dreamcast.buttons = 0; blueRetro.buttons = button::SOUTH | button::EAST; ::frame();
	EXPECT_FALSE( limen::inputs::action( "tests_dreamcast" ) ); EXPECT_TRUE( limen::inputs::action( "tests_standard" ) );
	EXPECT_FALSE( limen::inputs::action( "tests_outside" ) );
	blueRetro.buttons = 0;

	dreamcast.axes[axis::LEFT_STICK_Y] = 1.0f;
	EXPECT_FLOAT_EQ( limen::inputs::stick( "look" ).y, 1.0f ); EXPECT_FLOAT_EQ( limen::inputs::stick( "move" ).y, 0.0f );
	dreamcast.axes[axis::LEFT_STICK_Y] = 0.0f;
	blueRetro.axes[axis::LEFT_STICK_X] = 0.1f; // (in the dead middle)
	EXPECT_FLOAT_EQ( limen::inputs::stick( "move" ).x, 0.0f );
	blueRetro.axes[axis::LEFT_STICK_X] = 0.6f; // (half way from its edge to the rim)
	EXPECT_FLOAT_EQ( limen::inputs::stick( "move" ).x, 0.5f ); EXPECT_FLOAT_EQ( limen::inputs::stick( "look" ).x, 0.0f );
	blueRetro.axes[axis::LEFT_STICK_X] = 0.0f;

	limen::inputs::bind( {}, { one, two }, "standard" );
	dreamcast.buttons = button::SOUTH; ::frame();
	EXPECT_TRUE( limen::inputs::action( "tests_standard" ) ); EXPECT_FALSE( limen::inputs::action( "tests_dreamcast" ) );
	dreamcast.buttons = 0; ::frame();
	EXPECT_EQ( limen::inputs::setting( "pad.south" ), "input.sets." + limen::inputs::set() + ".pad.south" );
	EXPECT_EQ( limen::inputs::setting( "W" ), limen::stl::string( "input.binds.W" ) );
	EXPECT_EQ( limen::inputs::setting( "right_hand.a" ), limen::stl::string( "input.binds.right_hand.a" ) );
})

// a hand is a device of its own: its buttons are not the other's nor a pad's; its trigger is down past half or clicked
TEST(Controller_HandsAreDevicesOfTheirOwn, {
	Restore restore;
	auto& right = limen::controller::at( limen::controller::RIGHT_HAND ), &left = limen::controller::at( limen::controller::LEFT_HAND );
	limen::controller::disconnect( left ); limen::controller::disconnect( right );
	right.connected = left.connected = true;
	right.has = left.has = button::A | button::B | button::TRIGGER;
	right.analogs = left.analogs = 1u << axis::TRIGGER;
	right.buttons = button::A;
	EXPECT_TRUE( limen::inputs::key( "right_hand.a" ) );
	EXPECT_FALSE( limen::inputs::key( "left_hand.a" ) );
	EXPECT_FALSE( limen::controller::down( limen::controller::PAD, button::A ) );
	right.axes[axis::TRIGGER] = 0.7f; EXPECT_TRUE( limen::inputs::key( "right_hand.trigger" ) );
	right.axes[axis::TRIGGER] = 0.3f; EXPECT_FALSE( limen::inputs::key( "right_hand.trigger" ) );
	EXPECT_FLOAT_EQ( limen::inputs::analog( "right_hand.trigger" ), 0.3f );
	right.buttons |= button::TRIGGER; EXPECT_TRUE( limen::inputs::key( "right_hand.trigger" ) );
	limen::inputs::bind( { { "right_hand.a", "+tests_hand" }, { "left_hand.b", "+tests_left" } } );
	right.buttons = 0; ::frame();
	right.buttons = button::A; ::frame();
	EXPECT_TRUE( limen::inputs::action( "tests_hand" ) ); EXPECT_FALSE( limen::inputs::action( "tests_left" ) );
	right.buttons = 0; ::frame();
	EXPECT_FALSE( limen::inputs::action( "tests_hand" ) );
})
