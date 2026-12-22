#include <limen/utils/tests/tests.h>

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

limen::stl::string limen::unit_test::execute( const limen::stl::string& filter, size_t* failed ) {
	limen::stl::string report;
	size_t run = 0, failures = 0, skipped = 0;
	for ( auto& name : ::tests.keys ) {
		if ( !filter.empty() && name.find( filter ) == limen::stl::string::npos ) continue;
		auto& test = ::tests[name];
		if ( test.when && !test.when() ) { ++skipped; continue; }
		test.passes = true; test.expectations = 0; test.failures.clear();
		::current = name;
		test.function();
		::current.clear();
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
