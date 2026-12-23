#include <limen/utils/string/ext.h>
#include <algorithm>
#include <bitset>
#include <cmath>
#include <ctime>
#include <re.h>

bool limen::string::isRegex( const limen::stl::string& str ) {
	return str.size() > 2 && str.front() == '/' && str.back() == '/';
}

bool limen::string::matched( const limen::stl::string& str, const limen::stl::string& r ) {
	limen::stl::string pattern = limen::string::isRegex(r) ? r.substr(1, r.length() - 2) : r;

	int match_length;
	int match_idx = re_match(pattern.c_str(), str.c_str(), &match_length);
	return (match_idx != -1);
}

bool limen::string::globbed( const limen::stl::string& text, const limen::stl::string& pattern ) {
	size_t p = 0, t = 0, star = limen::stl::string::npos, mark = 0;
	while ( t < text.size() ) {
		if ( p < pattern.size() && ( pattern[p] == '?' || pattern[p] == text[t] ) ) { ++p; ++t; }
		else if ( p < pattern.size() && pattern[p] == '*' ) { star = p++; mark = t; }
		else if ( star != limen::stl::string::npos ) { p = star + 1; t = ++mark; }
		else return false;
	}
	while ( p < pattern.size() && pattern[p] == '*' ) ++p;
	return p == pattern.size();
}

limen::stl::vector<limen::stl::string> limen::string::match( const limen::stl::string& str, const limen::stl::string& r ) {
	limen::stl::vector<limen::stl::string> matches;
	limen::stl::string pattern = limen::string::isRegex(r) ? r.substr(1, r.length() - 2) : r;

	re_t regex = re_compile(pattern.c_str());
	if ( !regex ) return matches;

	const char* cursor = str.c_str();
	int match_length = 0;

	int match_idx;
	while ( (match_idx = re_matchp(regex, cursor, &match_length)) != -1 ) {
		matches.emplace_back(cursor + match_idx, match_length);
		cursor += match_idx + match_length;
		if ( match_length == 0 ) {
			if (*cursor == '\0') break;
			cursor++;
		}
	}

	return matches;
}

limen::stl::string limen::string::replace( const limen::stl::string& string, const limen::stl::string& search, const limen::stl::string& replace, bool regexp ) {
	limen::stl::string result;

	if ( !regexp ) {
		result = string;
		if ( search.empty() ) return result;
		size_t start_pos = 0;
		while ( (start_pos = result.find(search, start_pos)) != limen::stl::string::npos ) {
			result.replace(start_pos, search.length(), replace);
			start_pos += replace.length();
		}
		return result;
	}

	limen::stl::string pattern = search.substr(1, search.length() - 2);
	re_t regex = re_compile(pattern.c_str());
	if ( !regex ) return string;

	const char* cursor = string.c_str();
	int match_length = 0;
	int match_idx = 0;

	while ( (match_idx = re_matchp(regex, cursor, &match_length)) != -1 ) {
		result.append(cursor, match_idx);

		result.append(replace);

		cursor += match_idx + match_length;

		if ( match_length == 0 ) {
			if (*cursor == '\0') break;
			result += *cursor;
			cursor++;
		}
	}

	result.append(cursor);
	return result;
}

limen::stl::string limen::string::lowercase( const limen::stl::string& str ) {
	limen::stl::string lower = str;
	std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
	return lower;
}
limen::stl::string limen::string::uppercase( const limen::stl::string& str ) {
	limen::stl::string upper = str;
	std::transform(upper.begin(), upper.end(), upper.begin(), ::toupper);
	return upper;
}
limen::stl::vector<limen::stl::string> limen::string::split( const limen::stl::string& str, const limen::stl::string& delim ) {
	limen::stl::vector<limen::stl::string> tokens;
	size_t prev = 0, pos = 0;
	do {
		pos = str.find(delim, prev);
		if (pos == limen::stl::string::npos) pos = str.length();
		limen::stl::string token = str.substr(prev, pos-prev);
		if (!token.empty()) tokens.emplace_back(token);
		prev = pos + delim.length();
	} while (pos < str.length() && prev < str.length());
	if ( tokens.empty() ) tokens.emplace_back(str);
	return tokens;
}
limen::stl::vector<limen::stl::string> limen::string::split( const limen::stl::string& str, char delim ) {
	limen::stl::string d = FMT_FORMAT("{}", delim); // because it's such a pain apparently to convert a char to str
	return limen::string::split( str, d );
}
/*
limen::stl::string limen::string::join( const limen::stl::vector<limen::stl::string>& strings, const limen::stl::string& delim, bool trailing ) {
	limen::stl::stringstream ss;
	size_t len = strings.size();
	for ( size_t i = 0; i < len; ++i ) {
		ss << strings[i];
		if ( trailing || i + 1 < len ) ss << delim;
	}
	return ss.str();
}
*/
limen::stl::vector<const char*> limen::string::cStrings( const limen::stl::vector<limen::stl::string>& strings ) {
	limen::stl::vector<const char*> v;
	v.reserve( strings.size() );

	for ( auto& s : strings ) {
		v.emplace_back(s.c_str());
	}

	return v;
}

limen::stl::string limen::string::ltrim( const limen::stl::string& str ) {
	auto s = str;
	s.erase(s.begin(), std::find_if(s.begin(), s.end(), [](unsigned char ch) {
		return !std::isspace(ch);
	}));
	return s;
}

limen::stl::string limen::string::rtrim( const limen::stl::string& str ) {
	auto s = str;
	s.erase(std::find_if(s.rbegin(), s.rend(), [](unsigned char ch) {
		return !std::isspace(ch);
	}).base(), s.end());
	return s;
}
limen::stl::string limen::string::trim( const limen::stl::string& str ) {
	return limen::string::rtrim( limen::string::ltrim( str ) );
}

limen::stl::string limen::string::replace( const limen::stl::string& string, const limen::stl::string& search, const limen::stl::string& replace ) {
	return limen::string::replace( string, search, replace, limen::string::isRegex( search ) );
}

bool limen::string::contains( const limen::stl::string& string, const limen::stl::string& search ) {
	return string.find(search) != limen::stl::string::npos;
}
limen::stl::string limen::string::si( double value, const limen::stl::string& unit, size_t precision ) {
	static const struct {
		int exp;
		const char* prefix;
	} SI[] = {
		{24, "Y"}, {21, "Z"}, {18, "E"}, {15, "P"}, {12, "T"},
		{ 9, "G"}, { 6, "M"}, { 3, "k"}, { 0, "" },
		{-3, "m"}, {-6, "μ"}, {-9, "n"}, {-12, "p"}
	};

	if (value == 0.0) {
		return "0" + unit;
	}

	int exp = static_cast<int>(std::floor(std::log10(std::fabs(value))));
	int exp3 = exp / 3 * 3; // Round down to nearest multiple of 3

	// Clamp to available SI prefixes
	if (exp3 > 24) exp3 = 24;
	if (exp3 < -12) exp3 = -12;

	// Find matching SI prefix
	const char* prefix = "";
	for (const auto& si : SI) {
		if (exp3 == si.exp) {
			prefix = si.prefix;
			break;
		}
	}

	double scaled = value / std::pow(10, exp3);

	return FMT_FORMAT( "{:.{}f}{}{}", scaled, precision, prefix, unit );
}

limen::stl::string limen::string::time( const char* format, std::time_t at ) {
	std::tm parts{};
#if LIMEN_ENV_WINDOWS
	localtime_s( &parts, &at );
#else
	localtime_r( &at, &parts );
#endif
	char out[128];
	return limen::stl::string( out, std::strftime( out, sizeof out, format, &parts ) );
}

limen::stl::string limen::string::namespaceGetLast( const limen::stl::string& name ) {
	return limen::string::replace( limen::string::split( name, "::" ).back(), "<>", "" );
}
limen::stl::string limen::string::namespaceRemoveFirst( const limen::stl::string& name ) {
	auto split = limen::string::split( name, "::" );
	split.erase(split.begin());
	return limen::string::replace( limen::string::join( split, "::" ), "<>", "" );
}
limen::stl::string limen::string::namespaceRemoveLast( const limen::stl::string& name ) {
	auto split = limen::string::split( name, "::" );
	if ( !split.empty() ) split.pop_back();
	return limen::string::replace( limen::string::join( split, "::" ), "<>", "" );
}