#include <uf/utils/io/fmt.h>

#include <uf/utils/hook/hook.h>
#include <uf/utils/io/console.h>

#include <mutex>
#include <sstream>

/*
void uf::io::exception( const uf::stl::string& exception ) {
	std::abort(-1);
}
*/
namespace {
	struct Category { const char* name; uint32_t bit; };
	const Category categories[] = {
		{ "general", uf::io::category::General }, { "engine", uf::io::category::Engine }, { "asset", uf::io::category::Asset }, { "graph", uf::io::category::Graph },
		{ "scene", uf::io::category::Scene }, { "render", uf::io::category::Render }, { "audio", uf::io::category::Audio }, { "input", uf::io::category::Input },
		{ "memory", uf::io::category::Memory }, { "thread", uf::io::category::Thread },
	};
	// what has been logged, kept for the shutdown flush; workers log beside the main thread, so under a lock
	std::mutex historyMutex;
	uf::stl::vector<uf::stl::string> history;
}
uint32_t uf::io::debugCategories = ~0u;
size_t uf::io::categoryCount() { return sizeof(categories) / sizeof(categories[0]); }
const char* uf::io::categoryName( size_t index ) { return index < categoryCount() ? categories[index].name : ""; }
bool uf::io::setCategory( const uf::stl::string& name, bool on ) {
	if ( name == "all" ) { debugCategories = on ? ~0u : 0u; return true; }
	for ( auto& category : categories ) {
		if ( name != category.name ) continue;
		if ( on ) debugCategories |= category.bit;
		else debugCategories &= ~category.bit;
		return true;
	}
	return false;
}
uf::stl::string uf::io::describeCategories() {
	uf::stl::string string;
	for ( auto& category : categories ) string += FMT_FORMAT("{}{}={}", string.empty() ? "" : " ", category.name, ( debugCategories & category.bit ) ? "on" : "off");
	return string;
}

uf::stl::string uf::io::log( const uf::stl::string& category, const uf::stl::string& file, const uf::stl::string& function, size_t line, const uf::stl::string& message ) {
	auto string = FMT_FORMAT("[{}] [{}:{}@{}]: {}", category, file, function, line, message);
	{
		std::lock_guard<std::mutex> lock( historyMutex );
		history.emplace_back( string );
	}
#if 1 || !UF_ENV_DREAMCAST
	::fmt::print("{}\n", string);
	fflush(stdout);
#endif

	uf::console::print( string );

	return string;
}
uf::stl::vector<uf::stl::string> uf::io::logHistory() {
	std::lock_guard<std::mutex> lock( historyMutex );
	return history;
}