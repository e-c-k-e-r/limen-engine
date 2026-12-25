#include <limen/utils/init/init.h>
#include <limen/utils/io/console.h>
#include <limen/utils/tests/tests.h>

TEST(Init_A_ServiceInstallsAndUndoes, {
	int installs = 0, undos = 0;
	limen::init::Service service( "test:Init.Service" );
	service.add( [&]{ ++installs; }, [&]{ ++undos; } );
	auto handle = limen::init::install( std::move( service ) );
	EXPECT_TRUE( handle.valid() );
	EXPECT_EQ( installs, 1 ); // init::run has happened: installed now
	EXPECT_TRUE( limen::init::disable( handle ) );
	EXPECT_EQ( undos, 1 );
	EXPECT_TRUE( limen::init::disable( handle ) ); // idempotent
	EXPECT_EQ( undos, 1 );
	EXPECT_TRUE( limen::init::enable( handle ) );
	EXPECT_EQ( installs, 2 );
	EXPECT_TRUE( limen::init::remove( handle ) );
	EXPECT_EQ( undos, 2 );
	EXPECT_FALSE( limen::init::enable( handle ) );
	EXPECT_FALSE( limen::init::disable( handle ) );
	EXPECT_FALSE( limen::init::remove( handle ) );
})

TEST(Init_A_RegistrationUndoesOnDestruction, {
	int installs = 0, undos = 0;
	{
		limen::init::Registration registration( [&]{ ++installs; }, [&]{ ++undos; } );
		EXPECT_EQ( installs, 1 );
	}
	EXPECT_EQ( undos, 1 );
})

TEST(Init_AServiceWithNoNameIsIndependent, {
	limen::init::Service first, second;
	first.add( []{} );
	second.add( []{} );
	auto a = limen::init::install( std::move( first ) );
	auto b = limen::init::install( std::move( second ) );
	EXPECT_TRUE( a.valid() );
	EXPECT_TRUE( b.valid() );
	EXPECT_TRUE( a != b );
	EXPECT_TRUE( limen::init::remove( a ) );
	EXPECT_TRUE( limen::init::remove( b ) );
})

TEST(Init_A_ServiceRestoresAConsoleCommand, {
	const limen::stl::string name = "test_init_command";
	EXPECT_FALSE( limen::console::commands.count( name ) > 0 );
	int installs = 0, undos = 0;
	limen::init::Service service( "test:Init.ConsoleCommand" );
	service.add( [&]{
		++installs;
		limen::console::registerCommand( name, "init test", []()->limen::stl::string{ return "one"; } );
	}, [&]{
		++undos;
		limen::console::unregisterCommand( name );
	} );
	auto handle = limen::init::install( std::move( service ) );
	EXPECT_TRUE( handle.valid() );
	EXPECT_TRUE( limen::console::commands.count( name ) > 0 );
	EXPECT_EQ( limen::console::execute( name ), limen::stl::string( "one" ) );
	EXPECT_TRUE( limen::init::disable( handle ) );
	EXPECT_FALSE( limen::console::commands.count( name ) > 0 );
	EXPECT_TRUE( limen::init::enable( handle ) );
	EXPECT_TRUE( limen::console::commands.count( name ) > 0 );
	EXPECT_TRUE( limen::init::remove( handle ) );
	EXPECT_FALSE( limen::console::commands.count( name ) > 0 );
	EXPECT_EQ( installs, 2 );
	EXPECT_EQ( undos, 2 );
})

// what a module's statics register as it opens is claimed for it: those with no undo are what closing it would leave
TEST(Init_RegistrationsMadeUnderAClaimAreCountedWhenTheyCannotBeUndone, {
	constexpr uint64_t OWNER = 0x7e57;
	int installs = 0;
	{
		limen::init::claim( OWNER );
		limen::init::Registration bare( [&]{ ++installs; } );
		limen::init::Registration undone( [&]{ ++installs; }, [&]{ --installs; } );
		limen::init::claim( 0 );
		limen::init::Registration engines( [&]{ ++installs; } );
		EXPECT_EQ( installs, 3 );
		EXPECT_EQ( limen::init::permanent( OWNER ), (size_t) 1 );
		EXPECT_EQ( limen::init::permanent( 0 ), (size_t) 0 ); // (the engine's own are not counted)
	}
	EXPECT_EQ( limen::init::permanent( OWNER ), (size_t) 0 );
	EXPECT_EQ( installs, 2 );
})

// a module's statics run as its own as they install (what an addon's library registers says whose it is: a loader's, a mount's owner)
TEST(Init_AClaimedRegistrationRunsAsItsOwner, {
	constexpr uint64_t OWNER = 0x7e58;
	uint64_t during = 0;
	{
		limen::init::claim( OWNER );
		limen::init::Registration claimed( [&]{ during = limen::init::current().id; }, []{} );
		limen::init::claim( 0 );
		EXPECT_EQ( during, OWNER );
	}
	EXPECT_FALSE( limen::init::current().valid() );
})

// while a service's registration runs, it is the current one: a registry keeps whose entry is whose by it
TEST(Init_TheServiceBeingInstalledIsCurrent, {
	uint64_t during = 0, undoing = 0;
	limen::init::Service service( "test:Init.Current" );
	service.add( [&]{ during = limen::init::current().id; }, [&]{ undoing = limen::init::current().id; } );
	auto handle = limen::init::install( std::move( service ) );
	EXPECT_EQ( during, handle.id );
	EXPECT_TRUE( limen::init::remove( handle ) );
	EXPECT_EQ( undoing, handle.id );
	EXPECT_FALSE( limen::init::current().valid() );
})
