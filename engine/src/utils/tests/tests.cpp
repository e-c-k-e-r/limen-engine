#include <limen/utils/tests/tests.h>
#include <limen/utils/io/vfs.h>
#include <chrono>

namespace {
	struct Test {
		bool passes = true; // false once any expectation failed
		size_t expectations = 0;
		limen::stl::vector<limen::stl::string> failures;
		std::function<void()> function;
		std::function<bool()> when; // (none: always)
	};
	limen::stl::KeyMap<Test> tests;
	limen::stl::string current;
}

void limen::unit_test::add( const limen::stl::string& name, void (*function)(), std::function<bool()> when ) {
	::tests[name] = Test{ true, 0, {}, function, std::move( when ) };
}
void limen::unit_test::remove( const limen::stl::string& name ) {
	::tests.erase( name );
}
void limen::unit_test::expect( bool ok ) {
	if ( ::current.empty() ) return;
	++::tests[::current].expectations;
}
void limen::unit_test::fail( const limen::stl::string& message ) {
	if ( ::current.empty() ) return;
	auto& test = ::tests[::current];
	test.passes = false;
	test.failures.emplace_back( message );
}

limen::stl::string limen::unit_test::execute( const limen::stl::string& filter, size_t* failed, bool trace ) {
	limen::stl::string report;
	size_t run = 0, failures = 0, skipped = 0;
	// by place, those there as it starts: a test can open or close a module, which adds or takes out its own
	for ( size_t at = 0, count = ::tests.keys.size(); at < count && at < ::tests.keys.size(); ++at ) {
		if ( ::tests.isHole( at ) ) continue;
		const limen::stl::string name = ::tests.keys[at];
		if ( !filter.empty() && name.find( filter ) == limen::stl::string::npos ) continue;
		auto& test = ::tests[name];
		if ( test.when && !test.when() ) { ++skipped; continue; }
		test.passes = true; test.expectations = 0; test.failures.clear();
		if ( trace ) LIMEN_MSG_INFO( "test: {}", name );
		::current = name;
		const auto started = std::chrono::steady_clock::now();
		test.function();
		::current.clear();
		if ( trace ) LIMEN_MSG_INFO( "test: {} took {:.1f} ms", name, std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count() );
		++run;
		if ( test.expectations == 0 ) { test.passes = false; test.failures.emplace_back( "no expectations were checked" ); }
		if ( test.passes ) continue;
		++failures;
		report += FMT_FORMAT( "FAIL {} ({} of {} expectations failed)\n", name, test.failures.size(), test.expectations );
		for ( auto& message : test.failures ) report += "    " + message + "\n";
	}
	report += FMT_FORMAT( "{} / {} tests passed{}{}", run - failures, run, run ? "" : " (no test matches)", skipped ? FMT_FORMAT( " ({} skipped: what they need is not here)", skipped ) : "" );
	if ( failed ) *failed = failures;
	LIMEN_MSG_DEBUG("{}", report);
	return report;
}

bool limen::unit_test::writable() {
	static const bool can = []{
		const limen::stl::string folder = "user://tmp/zz_writable/", probe = folder + "probe";
		limen::vfs::mkdir( folder );
		return limen::vfs::write( probe, "1", 1 ) == 1 && limen::vfs::exists( probe );
	}();
	return can;
}
