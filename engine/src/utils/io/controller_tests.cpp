// the controllers as devices, a bind's names, and a pad binding by the set its capabilities chose (`test Controller`)
#include <uf/utils/io/controller.h>
#include <uf/utils/io/inputs.h>
#include <uf/spec/controller/dreamcast.h>
#include <uf/engine/settings/settings.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/tests/tests.h>
#include <cmath>

namespace {
	namespace button = uf::controller::button;
	namespace axis = uf::controller::axis;
	// KallistiOS' capability masks: its own controller's (CONT_TYPE_STANDARD_CONTROLLER: A B X Y Start, the triggers, the D-pad, one stick), a BlueRetro adapter's
	// (that, C and Z, the second stick), an arcade stick's (no stick: A B X Y Start, C Z, the D-pad), one with half a second stick
	constexpr uint32_t DREAMCAST = 0xfe060f00, BLUERETRO = 0xff073f00, ARCADE = 0xff070000, HALF = 0xfe061f00;
	// cont_state_t's bits
	constexpr uint32_t CONT_C = 1u << 0, CONT_A = 1u << 2, CONT_Y = 1u << 9;

	// the devices as they were, and the binds read again from the settings, whatever a test did
	struct Restore {
		uf::stl::vector<pod::Controller> devices = uf::controller::list();
		~Restore() {
			uf::controller::list() = devices;
			uf::settings::Changed changed; changed.name = "input.binds";
			uf::hooks.call( "settings:Changed", changed );
		}
	};
	// a frame of the binds: the actions they hold now
	void frame() { uf::inputs::frame(); uf::inputs::endFrame(); }
	const pod::Control& control( uf::controller::Kind kind, const char* name ) { static const pod::Control none; const auto* c = uf::controller::find( kind, name ); return c ? *c : none; }
}

TEST(Controller_DevicesArePadsByPortThenTheHands, {
	auto& list = uf::controller::list();
	EXPECT_EQ( list.size(), uf::controller::PORTS + 2 );
	for ( size_t port = 0; port < uf::controller::PORTS; ++port ) {
		auto& pad = uf::controller::at( uf::controller::PAD, port );
		EXPECT_TRUE( &pad == &list[port] );
		EXPECT_EQ( (int) pad.kind, (int) uf::controller::PAD );
		EXPECT_EQ( (size_t) pad.port, port );
	}
	EXPECT_EQ( (int) uf::controller::at( uf::controller::LEFT_HAND ).kind, (int) uf::controller::LEFT_HAND );
	EXPECT_EQ( (int) uf::controller::at( uf::controller::RIGHT_HAND ).kind, (int) uf::controller::RIGHT_HAND );
	EXPECT_TRUE( &uf::controller::at( uf::controller::LEFT_HAND ) != &uf::controller::at( uf::controller::RIGHT_HAND ) );
})

// a device's state read by its controls: a button, a trigger past half, a stick; let go, only its kind and port stay
TEST(Controller_AStateReadsByItsControls, {
	Restore restore;
	auto& pad = uf::controller::at( uf::controller::PAD, 3 );
	uf::controller::disconnect( pad );
	pad.connected = true;
	pad.has = button::SOUTH | button::START;
	pad.analogs = 1u << axis::LEFT_TRIGGER | 1u << axis::LEFT_STICK_X | 1u << axis::LEFT_STICK_Y;
	pad.buttons = button::SOUTH;
	pad.axes[axis::LEFT_TRIGGER] = 0.7f; pad.axes[axis::LEFT_STICK_X] = 0.3f; pad.axes[axis::LEFT_STICK_Y] = -0.4f;
	const auto& south = ::control( uf::controller::PAD, "south" ), &east = ::control( uf::controller::PAD, "east" );
	const auto& trigger = ::control( uf::controller::PAD, "left_trigger" ), &stick = ::control( uf::controller::PAD, "left_stick" );
	EXPECT_TRUE( uf::controller::down( pad, south ) );
	EXPECT_FALSE( uf::controller::down( pad, east ) );
	EXPECT_TRUE( uf::controller::has( pad, south ) ); EXPECT_FALSE( uf::controller::has( pad, east ) );
	EXPECT_TRUE( uf::controller::has( pad, stick ) ); EXPECT_TRUE( uf::controller::has( pad, trigger ) );
	EXPECT_TRUE( uf::controller::down( pad, trigger ) ); // (past half)
	EXPECT_FLOAT_EQ( uf::controller::value( pad, trigger ), 0.7f );
	EXPECT_FLOAT_EQ( uf::controller::stick( pad, stick ).x, 0.3f ); EXPECT_FLOAT_EQ( uf::controller::stick( pad, stick ).y, -0.4f );
	EXPECT_FALSE( uf::controller::down( pad, stick ) ); // (a stick is down by its click)
	pad.axes[axis::LEFT_TRIGGER] = 0.3f;
	EXPECT_FALSE( uf::controller::down( pad, trigger ) );
	EXPECT_TRUE( uf::inputs::key( "pad.south" ) );
	EXPECT_TRUE( uf::controller::down( uf::controller::PAD, button::SOUTH | button::START ) );
	uf::controller::disconnect( pad );
	EXPECT_FALSE( pad.connected ); EXPECT_EQ( pad.buttons, 0u ); EXPECT_EQ( pad.has, 0u ); EXPECT_FLOAT_EQ( pad.axes[axis::LEFT_STICK_X], 0.0f );
	EXPECT_EQ( (int) pad.port, 3 ); EXPECT_EQ( (int) pad.kind, (int) uf::controller::PAD );
})

// a bind names a device and its control (pad.south, right_hand.a; any case), the old names none; each is called on a pad as that pad's buttons are
TEST(Controller_ABindNamesADeviceAndAControl, {
	uf::controller::Kind kind = uf::controller::KINDS; const pod::Control* control = NULL;
	EXPECT_TRUE( uf::controller::parse( "pad.south", kind, control ) );
	EXPECT_EQ( (int) kind, (int) uf::controller::PAD ); EXPECT_TRUE( control && control->button == button::SOUTH );
	EXPECT_TRUE( uf::controller::parse( "PAD.Left_Trigger", kind, control ) );
	EXPECT_TRUE( control && control->axis == axis::LEFT_TRIGGER && control->axes == 1 );
	EXPECT_TRUE( uf::controller::parse( "pad.right_stick", kind, control ) );
	EXPECT_TRUE( control && control->button == button::RIGHT_STICK && control->axis == axis::RIGHT_STICK_X && control->axes == 2 );
	EXPECT_TRUE( uf::controller::parse( "right_hand.a", kind, control ) );
	EXPECT_EQ( (int) kind, (int) uf::controller::RIGHT_HAND ); EXPECT_TRUE( control && control->button == button::A );
	EXPECT_TRUE( uf::controller::parse( "left_hand.trackpad", kind, control ) );
	EXPECT_EQ( (int) kind, (int) uf::controller::LEFT_HAND ); EXPECT_TRUE( control && control->axis == axis::TRACKPAD_X );
	EXPECT_FALSE( uf::controller::parse( "pad.a", kind, control ) ); // (a pad's are by where they are)
	EXPECT_FALSE( uf::controller::parse( "pad.trigger", kind, control ) );
	EXPECT_FALSE( uf::controller::parse( "left_hand.south", kind, control ) );
	EXPECT_FALSE( uf::controller::parse( "pad", kind, control ) );
	EXPECT_FALSE( uf::controller::parse( "pad.south.x", kind, control ) );
	EXPECT_FALSE( uf::controller::parse( "R_A", kind, control ) );
	EXPECT_FALSE( uf::controller::parse( "W", kind, control ) );
	uf::stl::string name;
	EXPECT_TRUE( uf::inputs::bindable( "Pad.C", &name ) ); EXPECT_EQ( name, uf::stl::string( "pad.c" ) );
	EXPECT_TRUE( uf::inputs::bindable( "left_hand.grip", &name ) ); EXPECT_EQ( name, uf::stl::string( "left_hand.grip" ) );
	EXPECT_FALSE( uf::inputs::bindable( "START" ) ); EXPECT_FALSE( uf::inputs::bindable( "L_DPAD_UP" ) );

	pod::Controller pad;
	const auto& south = ::control( uf::controller::PAD, "south" ), &trigger = ::control( uf::controller::PAD, "left_trigger" );
	pad.labels = uf::controller::XBOX; EXPECT_EQ( uf::stl::string( uf::controller::label( pad, south ) ), uf::stl::string( "A" ) ); EXPECT_EQ( uf::stl::string( uf::controller::label( pad, trigger ) ), uf::stl::string( "LT" ) );
	pad.labels = uf::controller::DREAMCAST; EXPECT_EQ( uf::stl::string( uf::controller::label( pad, south ) ), uf::stl::string( "A" ) ); EXPECT_EQ( uf::stl::string( uf::controller::label( pad, trigger ) ), uf::stl::string( "L" ) );
	pad.labels = uf::controller::PLAYSTATION; EXPECT_EQ( uf::stl::string( uf::controller::label( pad, south ) ), uf::stl::string( "Cross" ) ); EXPECT_EQ( uf::stl::string( uf::controller::label( pad, trigger ) ), uf::stl::string( "L2" ) );
	pod::Controller hand; hand.kind = uf::controller::RIGHT_HAND;
	EXPECT_EQ( uf::stl::string( uf::controller::label( hand, ::control( uf::controller::RIGHT_HAND, "trigger" ) ) ), uf::stl::string( "Trigger" ) );
	EXPECT_EQ( uf::inputs::label( "right_hand.a" ), uf::stl::string( "Right A" ) );
	EXPECT_EQ( uf::inputs::label( "LShift" ), uf::stl::string( "LShift" ) );
})

// a Dreamcast pad as KallistiOS gives it: what it has by its capabilities, its binding set by whether it has the second stick (its name says nothing: a BlueRetro is a "Dreamcast Controller" too)
TEST(Controller_ADreamcastPadsSetIsChosenByItsCapabilities, {
	pod::Controller pad;
	spec::dreamcast::controller::describe( pad, ::DREAMCAST, "Dreamcast Controller" );
	EXPECT_TRUE( pad.connected );
	EXPECT_EQ( uf::stl::string( pad.set ), uf::stl::string( "dreamcast" ) );
	EXPECT_EQ( (int) pad.labels, (int) uf::controller::DREAMCAST );
	EXPECT_EQ( pad.has, button::SOUTH | button::EAST | button::WEST | button::NORTH | button::START | button::UP | button::DOWN | button::LEFT | button::RIGHT );
	EXPECT_EQ( pad.analogs, 1u << axis::LEFT_TRIGGER | 1u << axis::RIGHT_TRIGGER | 1u << axis::LEFT_STICK_X | 1u << axis::LEFT_STICK_Y );
	EXPECT_FALSE( uf::controller::has( pad, ::control( uf::controller::PAD, "right_stick" ) ) );
	EXPECT_FALSE( uf::controller::has( pad, ::control( uf::controller::PAD, "c" ) ) );
	// its state: A and Y down (C it has not), the stick up and right, the left trigger in, the second stick it has not
	spec::dreamcast::controller::read( pad, ::CONT_A | ::CONT_Y | ::CONT_C, 255, 0, 127, -128, 100, 0 );
	EXPECT_EQ( pad.buttons, button::SOUTH | button::NORTH );
	EXPECT_FLOAT_EQ( pad.axes[axis::LEFT_TRIGGER], 1.0f ); EXPECT_FLOAT_EQ( pad.axes[axis::RIGHT_TRIGGER], 0.0f );
	EXPECT_NEAR( pad.axes[axis::LEFT_STICK_X], 1.0f, 0.01f ); EXPECT_FLOAT_EQ( pad.axes[axis::LEFT_STICK_Y], 1.0f ); // (+y up)
	EXPECT_FLOAT_EQ( pad.axes[axis::RIGHT_STICK_X], 0.0f );

	pod::Controller blueRetro;
	spec::dreamcast::controller::describe( blueRetro, ::BLUERETRO, "Dreamcast Controller" );
	EXPECT_EQ( uf::stl::string( blueRetro.set ), uf::stl::string( "standard" ) );
	EXPECT_TRUE( uf::controller::has( blueRetro, ::control( uf::controller::PAD, "right_stick" ) ) );
	EXPECT_TRUE( uf::controller::has( blueRetro, ::control( uf::controller::PAD, "c" ) ) && uf::controller::has( blueRetro, ::control( uf::controller::PAD, "z" ) ) );
	EXPECT_FALSE( uf::controller::has( blueRetro, ::control( uf::controller::PAD, "d" ) ) );
	spec::dreamcast::controller::read( blueRetro, ::CONT_C, 0, 0, 0, 0, -128, 64 );
	EXPECT_EQ( blueRetro.buttons, button::C );
	EXPECT_FLOAT_EQ( blueRetro.axes[axis::RIGHT_STICK_X], -1.0f ); EXPECT_FLOAT_EQ( blueRetro.axes[axis::RIGHT_STICK_Y], -0.5f );

	pod::Controller arcade, half;
	spec::dreamcast::controller::describe( arcade, ::ARCADE );
	spec::dreamcast::controller::describe( half, ::HALF );
	EXPECT_EQ( uf::stl::string( arcade.set ), uf::stl::string( "dreamcast" ) ); // (one stick or none: the Dreamcast's)
	EXPECT_EQ( uf::stl::string( half.set ), uf::stl::string( "dreamcast" ) ); // (both of the second stick's axes, or not it)
})

// each pad binds by its set: a Dreamcast pad's south is the dreamcast set's, a BlueRetro's the standard's; its sticks as its set gives them roles, past its dead middle;
// input.pad.set binds every pad by one; a pad's button outside a set binds nothing
TEST(Controller_EachPadBindsByItsSet, {
	Restore restore;
	auto& dreamcast = uf::controller::at( uf::controller::PAD, 2 ), &blueRetro = uf::controller::at( uf::controller::PAD, 3 );
	spec::dreamcast::controller::describe( dreamcast, ::DREAMCAST );
	spec::dreamcast::controller::describe( blueRetro, ::BLUERETRO );
	pod::BindingSet one, two;
	one.name = "dreamcast"; one.binds = { { "pad.south", "+tests_dreamcast" } }; one.sticks = { { "look", "left_stick" } }; one.deadzone = 0.2f;
	two.name = "standard"; two.binds = { { "pad.south", "+tests_standard" } }; two.sticks = { { "move", "left_stick" }, { "look", "right_stick" } }; two.deadzone = 0.2f;
	uf::inputs::bind( { { "pad.east", "+tests_outside" } }, { one, two }, "" );

	dreamcast.buttons = button::SOUTH; ::frame();
	EXPECT_TRUE( uf::inputs::action( "tests_dreamcast" ) ); EXPECT_FALSE( uf::inputs::action( "tests_standard" ) );
	dreamcast.buttons = 0; blueRetro.buttons = button::SOUTH | button::EAST; ::frame();
	EXPECT_FALSE( uf::inputs::action( "tests_dreamcast" ) ); EXPECT_TRUE( uf::inputs::action( "tests_standard" ) );
	EXPECT_FALSE( uf::inputs::action( "tests_outside" ) );
	blueRetro.buttons = 0;

	dreamcast.axes[axis::LEFT_STICK_Y] = 1.0f;
	EXPECT_FLOAT_EQ( uf::inputs::stick( "look" ).y, 1.0f ); EXPECT_FLOAT_EQ( uf::inputs::stick( "move" ).y, 0.0f );
	dreamcast.axes[axis::LEFT_STICK_Y] = 0.0f;
	blueRetro.axes[axis::LEFT_STICK_X] = 0.1f; // (in the dead middle)
	EXPECT_FLOAT_EQ( uf::inputs::stick( "move" ).x, 0.0f );
	blueRetro.axes[axis::LEFT_STICK_X] = 0.6f; // (half way from its edge to the rim)
	EXPECT_FLOAT_EQ( uf::inputs::stick( "move" ).x, 0.5f ); EXPECT_FLOAT_EQ( uf::inputs::stick( "look" ).x, 0.0f );
	blueRetro.axes[axis::LEFT_STICK_X] = 0.0f;

	uf::inputs::bind( {}, { one, two }, "standard" );
	dreamcast.buttons = button::SOUTH; ::frame();
	EXPECT_TRUE( uf::inputs::action( "tests_standard" ) ); EXPECT_FALSE( uf::inputs::action( "tests_dreamcast" ) );
	dreamcast.buttons = 0; ::frame();
	EXPECT_EQ( uf::inputs::setting( "pad.south" ), "input.sets." + uf::inputs::set() + ".pad.south" );
	EXPECT_EQ( uf::inputs::setting( "W" ), uf::stl::string( "input.binds.W" ) );
	EXPECT_EQ( uf::inputs::setting( "right_hand.a" ), uf::stl::string( "input.binds.right_hand.a" ) );
})

// a hand is a device of its own: its buttons are not the other's nor a pad's; its trigger is down past half or clicked
TEST(Controller_HandsAreDevicesOfTheirOwn, {
	Restore restore;
	auto& right = uf::controller::at( uf::controller::RIGHT_HAND ), &left = uf::controller::at( uf::controller::LEFT_HAND );
	uf::controller::disconnect( left ); uf::controller::disconnect( right );
	right.connected = left.connected = true;
	right.has = left.has = button::A | button::B | button::TRIGGER;
	right.analogs = left.analogs = 1u << axis::TRIGGER;
	right.buttons = button::A;
	EXPECT_TRUE( uf::inputs::key( "right_hand.a" ) );
	EXPECT_FALSE( uf::inputs::key( "left_hand.a" ) );
	EXPECT_FALSE( uf::controller::down( uf::controller::PAD, button::A ) );
	right.axes[axis::TRIGGER] = 0.7f; EXPECT_TRUE( uf::inputs::key( "right_hand.trigger" ) );
	right.axes[axis::TRIGGER] = 0.3f; EXPECT_FALSE( uf::inputs::key( "right_hand.trigger" ) );
	EXPECT_FLOAT_EQ( uf::inputs::analog( "right_hand.trigger" ), 0.3f );
	right.buttons |= button::TRIGGER; EXPECT_TRUE( uf::inputs::key( "right_hand.trigger" ) );
	uf::inputs::bind( { { "right_hand.a", "+tests_hand" }, { "left_hand.b", "+tests_left" } } );
	right.buttons = 0; ::frame();
	right.buttons = button::A; ::frame();
	EXPECT_TRUE( uf::inputs::action( "tests_hand" ) ); EXPECT_FALSE( uf::inputs::action( "tests_left" ) );
	right.buttons = 0; ::frame();
	EXPECT_FALSE( uf::inputs::action( "tests_hand" ) );
})
