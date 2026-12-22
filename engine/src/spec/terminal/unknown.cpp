#include <limen/spec/terminal/terminal.h>

#if LIMEN_ENV_UNKNOWN

void spec::Terminal::clear() {
	spec::uni::Terminal::clear();
}
void spec::Terminal::setLocale() {
	spec::uni::Terminal::setLocale();
}

#endif