#include <limen/utils/io/fmt.h>

#include <limen/utils/hook/hook.h>
#include <limen/utils/io/console.h>

#include <mutex>
#include <sstream>

/*
void limen::io::exception( const limen::stl::string& exception ) {
	std::abort(-1);
}
*/
namespace {
	struct Category { const char* name; uint32_t bit; };
	const Category categories[] = {
		{ "general", limen::io::category::General }, { "engine", limen::io::category::Engine }, { "asset", limen::io::category::Asset }, { "graph", limen::io::category::Graph },
		{ "scene", limen::io::category::Scene }, { "render", limen::io::category::Render }, { "audio", limen::io::category::Audio }, { "input", limen::io::category::Input },
		{ "memory", limen::io::category::Memory }, { "thread", limen::io::category::Thread },
	};
	// what has been logged, kept for the shutdown flush; workers log beside the main thread, so under a lock
	std::mutex historyMutex;
	std::vector<limen::stl::string> history;
}
uint32_t limen::io::debugCategories = ~0u;
size_t limen::io::categoryCount() { return sizeof(categories) / sizeof(categories[0]); }
const char* limen::io::categoryName( size_t index ) { return index < categoryCount() ? categories[index].name : ""; }
bool limen::io::setCategory( const limen::stl::string& name, bool on ) {
	if ( name == "all" ) { debugCategories = on ? ~0u : 0u; return true; }
	for ( auto& category : categories ) {
		if ( name != category.name ) continue;
		if ( on ) debugCategories |= category.bit;
		else debugCategories &= ~category.bit;
		return true;
	}
	return false;
}
limen::stl::string limen::io::describeCategories() {
	limen::stl::string string;
	for ( auto& category : categories ) string += FMT_FORMAT("{}{}={}", string.empty() ? "" : " ", category.name, ( debugCategories & category.bit ) ? "on" : "off");
	return string;
}

limen::stl::string limen::io::log( const limen::stl::string& category, const limen::stl::string& file, const limen::stl::string& function, size_t line, const limen::stl::string& message ) {
	auto string = FMT_FORMAT("[{}] [{}:{}@{}]: {}", category, file, function, line, message);
	{
		std::lock_guard<std::mutex> lock( historyMutex );
		history.emplace_back( string );
	}
#if 1 || !LIMEN_ENV_DREAMCAST
	::fmt::print("{}\n", string);
	fflush(stdout);
#endif

	limen::console::print( string );

	return string;
}
std::vector<limen::stl::string> limen::io::logHistory() {
	std::lock_guard<std::mutex> lock( historyMutex );
	return history;
}