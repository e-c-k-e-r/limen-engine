#include <uf/utils/tests/tests.h>

namespace {
	struct Test {
		bool passes = true; // false once any expectation failed
		size_t expectations = 0;
		uf::stl::vector<uf::stl::string> failures;
		std::function<void()> function;
		std::function<bool()> when; // (none: always)
	};
	uf::stl::KeyMap<Test> tests;
	uf::stl::string current;
}

void uf::unit_test::add( const uf::stl::string& name, void (*function)(), std::function<bool()> when ) {
	::tests[name] = Test{ true, 0, {}, function, std::move( when ) };
}
void uf::unit_test::expect( bool ok ) {
	if ( ::current.empty() ) return;
	++::tests[::current].expectations;
}
void uf::unit_test::fail( const uf::stl::string& message ) {
	if ( ::current.empty() ) return;
	auto& test = ::tests[::current];
	test.passes = false;
	test.failures.emplace_back( message );
}

uf::stl::string uf::unit_test::execute( const uf::stl::string& filter, size_t* failed ) {
	uf::stl::string report;
	size_t run = 0, failures = 0, skipped = 0;
	for ( auto& name : ::tests.keys ) {
		if ( !filter.empty() && name.find( filter ) == uf::stl::string::npos ) continue;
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
	UF_MSG_DEBUG("{}", report);
	return report;
}
