#include <uf/engine/editor/editor.h>
#include <uf/utils/io/fmt.h>

#include <cstring>

// the engine's JSON has comments and trailing commas, and a file is read by people: a value is changed where it is written, and a missing key is added after its object's last member, the rest left as it was
namespace {
	struct Member {
		uf::stl::string key;
		size_t keyStart = 0;
		size_t valueStart = 0;
		size_t valueEnd = 0;
	};
	struct Members {
		size_t open = 0;
		size_t close = 0;
		uf::stl::vector<Member> members;
	};

	struct Scanner {
		const uf::stl::string& s;
		size_t i = 0;

		// whitespace and comments
		void skip() {
			while ( i < s.size() ) {
				if ( std::isspace( (unsigned char) s[i] ) ) ++i;
				else if ( s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/' ) { while ( i < s.size() && s[i] != '\n' ) ++i; }
				else if ( s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*' ) { i += 2; while ( i + 1 < s.size() && !( s[i] == '*' && s[i + 1] == '/' ) ) ++i; i = std::min( s.size(), i + 2 ); }
				else break;
			}
		}
		bool string() {
			if ( i >= s.size() || s[i] != '"' ) return false;
			for ( ++i; i < s.size() && s[i] != '"'; ++i ) if ( s[i] == '\\' ) ++i;
			if ( i >= s.size() ) return false;
			++i;
			return true;
		}
		bool value() {
			skip();
			if ( i >= s.size() ) return false;
			const char c = s[i];
			if ( c == '"' ) return string();
			if ( c == '{' || c == '[' ) {
				const char close = c == '{' ? '}' : ']';
				for ( ++i;; ) {
					skip();
					if ( i >= s.size() ) return false;
					if ( s[i] == close ) { ++i; return true; }
					if ( c == '{' ) {
						if ( !string() ) return false;
						skip();
						if ( i >= s.size() || s[i] != ':' ) return false;
						++i;
					}
					if ( !value() ) return false;
					skip();
					if ( i < s.size() && s[i] == ',' ) ++i;
				}
			}
			const size_t start = i;
			while ( i < s.size() && !std::strchr( ",}] \t\r\n/", s[i] ) ) ++i;
			return i > start;
		}
		// the object at i, its members where they are
		bool object( Members& out ) {
			skip();
			if ( i >= s.size() || s[i] != '{' ) return false;
			out.open = i++;
			for (;;) {
				skip();
				if ( i >= s.size() ) return false;
				if ( s[i] == '}' ) { out.close = i++; return true; }
				Member member;
				member.keyStart = i;
				if ( !string() ) return false;
				member.key = s.substr( member.keyStart + 1, i - member.keyStart - 2 );
				skip();
				if ( i >= s.size() || s[i] != ':' ) return false;
				++i;
				skip();
				member.valueStart = i;
				if ( !value() ) return false;
				member.valueEnd = i;
				out.members.emplace_back( member );
				skip();
				if ( i < s.size() && s[i] == ',' ) ++i;
			}
		}
	};

	uf::stl::string quoted( const uf::stl::string& key ) {
		uf::stl::string out = "\"";
		for ( char c : key ) { if ( c == '"' || c == '\\' ) out += '\\'; out += c; }
		return out + "\"";
	}
	// `{ "a": { "b": value } }` for the keys from `from` on
	uf::stl::string nest( const uf::stl::vector<uf::stl::string>& path, size_t from, const uf::stl::string& value ) {
		if ( from >= path.size() ) return value;
		return "{ " + ::quoted( path[from] ) + ": " + ::nest( path, from + 1, value ) + " }";
	}
	// an object's members (from their keys) or an array's values: where each starts and ends
	struct Span { size_t open = 0, close = 0; uf::stl::vector<std::pair<size_t, size_t>> items; };
	Span spanOf( const Members& object ) { Span s; s.open = object.open; s.close = object.close; for ( const auto& m : object.members ) s.items.push_back( { m.keyStart, m.valueEnd } ); return s; }
	// the array at i, its values where they are
	bool array( Scanner& scanner, Span& out ) {
		auto& s = scanner.s; auto& i = scanner.i;
		scanner.skip();
		if ( i >= s.size() || s[i] != '[' ) return false;
		out.open = i++;
		for (;;) {
			scanner.skip();
			if ( i >= s.size() ) return false;
			if ( s[i] == ']' ) { out.close = i++; return true; }
			const size_t start = i;
			if ( !scanner.value() ) return false;
			out.items.push_back( { start, i } );
			scanner.skip();
			if ( i < s.size() && s[i] == ',' ) ++i;
		}
	}
	// adds an item (`"key": value`, or a value) after the last, in its layout
	void insert( uf::stl::string& text, const Span& span, const uf::stl::string& member ) {
		if ( span.items.empty() ) {
			text.replace( span.open + 1, span.close - span.open - 1, " " + member + " " );
			return;
		}
		const auto& last = span.items.back();
		const bool multiline = text.find( '\n', span.open ) < span.items.front().first;
		// a comma after the last value (and before the brace or another comment) is already there
		Scanner after{ text, last.second };
		after.skip();
		const bool comma = after.i < text.size() && text[after.i] == ',';
		if ( !multiline ) {
			if ( comma ) text.insert( after.i + 1, " " + member + "," );
			else text.insert( last.second, ", " + member );
			return;
		}
		const size_t lineStart = text.rfind( '\n', last.first ) == uf::stl::string::npos ? 0 : text.rfind( '\n', last.first ) + 1;
		const uf::stl::string indent = text.substr( lineStart, last.first - lineStart );
		// at the end of the last item's line, past a comment on it
		size_t lineEnd = text.find( '\n', comma ? after.i : last.second );
		if ( lineEnd == uf::stl::string::npos || lineEnd > span.close ) lineEnd = span.close;
		if ( lineEnd > 0 && text[lineEnd - 1] == '\r' ) --lineEnd;
		const uf::stl::string newline = text.find( "\r\n" ) != uf::stl::string::npos ? "\r\n" : "\n";
		text.insert( lineEnd, newline + indent + member + ( comma ? "," : "" ) );
		if ( !comma ) text.insert( last.second, "," );
	}
	void insert( uf::stl::string& text, const Members& object, const uf::stl::string& member ) { ::insert( text, ::spanOf( object ), member ); }
	// where the value at a path (an object's keys) starts
	bool valueAt( const uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, size_t& start ) {
		size_t at = 0;
		for ( size_t depth = 0; depth < path.size(); ++depth ) {
			Scanner scanner{ text, at };
			Members object;
			if ( !scanner.object( object ) ) return false;
			const Member* found = NULL;
			for ( const auto& member : object.members ) if ( member.key == path[depth] ) found = &member;
			if ( !found ) return false;
			at = found->valueStart;
		}
		start = at;
		return true;
	}
}

bool uf::editor::append( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value ) {
	size_t start = 0;
	if ( !::valueAt( text, path, start ) ) return uf::editor::patch( text, path, "[ " + value + " ]" ); // (none: one made)
	Scanner scanner{ text, start };
	Span items;
	if ( !::array( scanner, items ) ) return false;
	::insert( text, items, value );
	return true;
}
namespace {
	// an item (an array's value, an object's member) taken out with its comma, and its line when nothing else is on it (but a comment, its own)
	void cut( uf::stl::string& text, const Span& span, size_t k ) {
		const auto [ from, to ] = span.items[k];
		// it and its comma; the last one's comma is the one before it (taken out after it, being before it)
		size_t begin = from, end = to, before = uf::stl::string::npos;
		Scanner after{ text, to };
		after.skip();
		if ( after.i < text.size() && text[after.i] == ',' ) end = after.i + 1;
		else if ( k > 0 ) { const size_t comma = text.rfind( ',', from ); if ( comma != uf::stl::string::npos && comma >= span.items[k - 1].second ) before = comma; }
		const size_t lineStart = text.rfind( '\n', begin ) == uf::stl::string::npos ? 0 : text.rfind( '\n', begin ) + 1;
		size_t lineEnd = text.find( '\n', end );
		if ( lineEnd == uf::stl::string::npos ) lineEnd = text.size();
		const auto blank = [&]( size_t a, size_t b ) { for ( size_t i = a; i < b; ++i ) if ( !std::isspace( (unsigned char) text[i] ) ) return false; return true; };
		const auto commented = [&]( size_t a, size_t b ) { while ( a < b && ( text[a] == ' ' || text[a] == '\t' ) ) ++a; return a + 1 < b && text[a] == '/' && text[a + 1] == '/'; };
		if ( blank( lineStart, begin ) && ( blank( end, lineEnd ) || commented( end, lineEnd ) ) && lineEnd < text.size() ) { begin = lineStart; end = lineEnd + 1; }
		else if ( before != uf::stl::string::npos ) { begin = before; before = uf::stl::string::npos; } // (on one line: from the comma)
		else while ( end < lineEnd && ( text[end] == ' ' || text[end] == '\t' ) ) ++end; // (on one line: the space after its comma too)
		text.erase( begin, end - begin );
		if ( before != uf::stl::string::npos ) text.erase( before, 1 );
	}
	// the array at a path (an object's keys): its values where they are
	bool arrayAt( const uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, Span& out ) {
		size_t start = 0;
		if ( !::valueAt( text, path, start ) ) return false;
		Scanner scanner{ text, start };
		out = {};
		return ::array( scanner, out );
	}
}
bool uf::editor::erase( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const std::function<bool( const ext::json::Value& )>& which ) {
	size_t start = 0;
	if ( !::valueAt( text, path, start ) ) return false;
	Scanner scanner{ text, start };
	Span items;
	if ( !::array( scanner, items ) ) return false;
	for ( size_t k = 0; k < items.items.size(); ++k ) {
		const auto [ from, to ] = items.items[k];
		ext::json::Value value;
		ext::json::decode( value, text.substr( from, to - from ) );
		if ( !which( value ) ) continue;
		::cut( text, items, k );
		return true;
	}
	return false;
}
bool uf::editor::erase( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path ) {
	if ( path.empty() ) return false;
	size_t start = 0;
	if ( !::valueAt( text, { path.begin(), path.end() - 1 }, start ) ) return false;
	Scanner scanner{ text, start };
	Members object;
	if ( !scanner.object( object ) ) return false;
	for ( size_t k = 0; k < object.members.size(); ++k ) if ( object.members[k].key == path.back() ) { ::cut( text, ::spanOf( object ), k ); return true; }
	return false;
}

bool uf::editor::patch( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value ) {
	if ( path.empty() ) return false;
	size_t at = 0;
	for ( size_t depth = 0; depth < path.size(); ++depth ) {
		Scanner scanner{ text, at };
		Members object;
		if ( !scanner.object( object ) ) return false;
		const Member* found = NULL;
		for ( const auto& member : object.members ) if ( member.key == path[depth] ) found = &member;
		if ( !found ) {
			::insert( text, object, ::quoted( path[depth] ) + ": " + ::nest( path, depth + 1, value ) );
			return true;
		}
		const bool last = depth + 1 == path.size();
		if ( last || text[found->valueStart] != '{' ) {
			text.replace( found->valueStart, found->valueEnd - found->valueStart, last ? value : ::nest( path, depth + 1, value ) );
			return true;
		}
		at = found->valueStart;
	}
	return false;
}

namespace {
	// the same value; a number as a float where either is one (a file's 0.3, the float written of it)
	bool same( const ext::json::Value& a, const ext::json::Value& b ) {
		if ( a.is_number() && b.is_number() && ( a.is_number_float() || b.is_number_float() ) ) return (float) a.as<double>( 0 ) == (float) b.as<double>( 0 );
		if ( a.is_object() && b.is_object() ) {
			if ( a.size() != b.size() ) return false;
			bool all = true;
			ext::json::forEach( a, [&]( const uf::stl::string& key, const ext::json::Value& member, bool& stop ) { stop = !( all = b.contains( key ) && ::same( member, b[key] ) ); } );
			return all;
		}
		if ( a.is_array() && b.is_array() ) {
			if ( a.size() != b.size() ) return false;
			for ( size_t i = 0; i < a.size(); ++i ) if ( !::same( a[i], b[i] ) ) return false;
			return true;
		}
		return (const ext::json::base_value&) a == (const ext::json::base_value&) b;
	}
	// an array's values made to be `after`'s from `before`'s where the text writes them value for value: what the two have in common, in order, kept; between
	// it, what differs changed where it is, one for one, and the rest taken out or added there (its comments kept with what is kept and changed); false, nothing
	// done: the text is not `before`'s, or nothing of it is kept
	bool items( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& before, const ext::json::Value& after ) {
		const size_t n = before.size(), m = after.size();
		Span span;
		if ( n * m > ( 1u << 20 ) || !::arrayAt( text, path, span ) || span.items.size() != n ) return false;
		for ( size_t k = 0; k < n; ++k ) {
			ext::json::Value item;
			ext::json::decode( item, text.substr( span.items[k].first, span.items[k].second - span.items[k].first ) );
			if ( !::same( item, before[k] ) ) return false;
		}
		// (the longest run of what both have, in order)
		uf::stl::vector<uint32_t> common( ( n + 1 ) * ( m + 1 ), 0 );
		const auto at = [&]( size_t i, size_t j ) -> uint32_t& { return common[i * ( m + 1 ) + j]; };
		for ( size_t i = n; i-- > 0; ) for ( size_t j = m; j-- > 0; ) at( i, j ) = ::same( before[i], after[j] ) ? at( i + 1, j + 1 ) + 1 : std::max( at( i + 1, j ), at( i, j + 1 ) );
		if ( n && !at( 0, 0 ) ) return false;
		// (between what is kept: `before`'s [from, to) is `after`'s [into, until))
		struct Gap { size_t from, to, into, until; };
		uf::stl::vector<Gap> gaps;
		for ( size_t i = 0, j = 0; i < n || j < m; ) {
			Gap gap{ i, i, j, j };
			while ( ( i < n || j < m ) && !( i < n && j < m && ::same( before[i], after[j] ) && at( i, j ) == at( i + 1, j + 1 ) + 1 ) ) {
				if ( j >= m || ( i < n && at( i + 1, j ) >= at( i, j + 1 ) ) ) ++i; else ++j;
			}
			gap.to = i; gap.until = j;
			if ( gap.to > gap.from || gap.until > gap.into ) gaps.emplace_back( gap );
			if ( i < n && j < m ) { ++i; ++j; }
		}
		auto edited = text;
		const bool multiline = n && edited.find( '\n', span.open ) < span.items.front().first;
		const uf::stl::string newline = edited.find( "\r\n" ) != uf::stl::string::npos ? "\r\n" : "\n";
		// (the last first: what is before it stays where it is)
		for ( size_t g = gaps.size(); g-- > 0; ) {
			const auto& gap = gaps[g];
			const size_t changed = std::min( gap.to - gap.from, gap.until - gap.into );
			if ( gap.until - gap.into > changed ) {
				if ( gap.to == n ) for ( size_t j = gap.into + changed; j < gap.until; ++j ) {
					Span now;
					if ( !::arrayAt( edited, path, now ) ) return false;
					::insert( edited, now, uf::editor::dump( after[j] ) );
				} else {
					// (before what follows, in its layout)
					const size_t next = span.items[gap.to].first;
					const size_t line = edited.rfind( '\n', next ) == uf::stl::string::npos ? 0 : edited.rfind( '\n', next ) + 1;
					uf::stl::string added;
					for ( size_t j = gap.into + changed; j < gap.until; ++j ) added += uf::editor::dump( after[j] ) + "," + ( multiline ? newline + edited.substr( line, next - line ) : uf::stl::string( " " ) );
					edited.insert( next, added );
				}
			}
			for ( size_t i = gap.to; i-- > gap.from + changed; ) ::cut( edited, span, i );
			for ( size_t t = changed; t-- > 0; ) edited.replace( span.items[gap.from + t].first, span.items[gap.from + t].second - span.items[gap.from + t].first, uf::editor::dump( after[gap.into + t] ) );
		}
		text = std::move( edited );
		return true;
	}
	// a member added to the object at `path` (its key last) as it is written there: an object of objects (entries by their IDs) over lines, each on one of its own,
	// where that object is laid out over lines; else on one line
	uf::stl::string added( const uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value ) {
		bool entries = value.is_object() && !value.empty();
		if ( entries ) ext::json::forEach( value, [&]( const uf::stl::string&, const ext::json::Value& member, bool& stop ) { stop = !( entries = member.is_object() ); } );
		size_t start = 0;
		Members object;
		if ( !entries || !::valueAt( text, { path.begin(), path.end() - 1 }, start ) ) return uf::editor::dump( value );
		Scanner scanner{ text, start };
		if ( !scanner.object( object ) || object.members.empty() || text.find( '\n', object.open ) > object.members.front().keyStart ) return uf::editor::dump( value );
		const auto indentAt = [&]( size_t at ) { const size_t line = text.rfind( '\n', at ) == uf::stl::string::npos ? 0 : text.rfind( '\n', at ) + 1; size_t end = line; while ( end < at && ( text[end] == ' ' || text[end] == '\t' ) ) ++end; return text.substr( line, end - line ); };
		const auto indent = indentAt( object.members.front().keyStart ), outer = indentAt( object.open );
		const auto step = indent.size() > outer.size() && indent.starts_with( outer ) ? indent.substr( outer.size() ) : uf::stl::string( "\t" );
		const uf::stl::string newline = text.find( "\r\n" ) != uf::stl::string::npos ? "\r\n" : "\n";
		uf::stl::string out = "{";
		bool first = true;
		ext::json::forEach( value, [&]( const uf::stl::string& key, const ext::json::Value& member ) { out += ( first ? "" : "," ) + newline + indent + step + ::quoted( key ) + ": " + uf::editor::dump( member ); first = false; } );
		return out + newline + indent + "}";
	}
	// the edits from `before` to `after` at `path`: members gone, then each member changed or added in `after`'s order
	bool changes( uf::stl::string& text, uf::stl::vector<uf::stl::string>& path, const ext::json::Value& before, const ext::json::Value& after ) {
		if ( ::same( before, after ) ) return true;
		if ( !before.is_object() || !after.is_object() ) {
			if ( !path.empty() && before.is_array() && after.is_array() && ::items( text, path, before, after ) ) return true;
			if ( !path.empty() ) return uf::editor::patch( text, path, uf::editor::dump( after ) );
			// (the whole document: its value, what is around it kept)
			Scanner scanner{ text, 0 };
			scanner.skip();
			const size_t start = scanner.i;
			if ( !scanner.value() ) return false;
			text.replace( start, scanner.i - start, uf::editor::dump( after ) );
			return true;
		}
		bool done = true;
		ext::json::forEach( before, [&]( const uf::stl::string& key, const ext::json::Value&, bool& stop ) {
			if ( after.contains( key ) ) return;
			path.emplace_back( key );
			stop = !( done = uf::editor::erase( text, path ) );
			path.pop_back();
		} );
		if ( done ) ext::json::forEach( after, [&]( const uf::stl::string& key, const ext::json::Value& member, bool& stop ) {
			path.emplace_back( key );
			stop = !( done = before.contains( key ) ? ::changes( text, path, before[key], member ) : uf::editor::patch( text, path, ::added( text, path, member ) ) );
			path.pop_back();
		} );
		return done;
	}
}
bool uf::editor::patchChanges( uf::stl::string& text, const ext::json::Value& before, const ext::json::Value& after ) {
	uf::stl::string patched = text;
	uf::stl::vector<uf::stl::string> path;
	if ( !::changes( patched, path, before, after ) ) return false;
	text = std::move( patched );
	return true;
}

uf::stl::string uf::editor::dump( const ext::json::Value& value ) {
	if ( ext::json::isObject( value ) ) {
		uf::stl::string out;
		ext::json::forEach( value, [&]( const uf::stl::string& key, const ext::json::Value& member ) { out += ( out.empty() ? "" : ", " ) + ::quoted( key ) + ": " + uf::editor::dump( member ); } );
		return out.empty() ? "{}" : "{ " + out + " }";
	}
	if ( ext::json::isArray( value ) ) {
		uf::stl::string out;
		ext::json::forEach( value, [&]( const ext::json::Value& member ) { out += ( out.empty() ? "" : ", " ) + uf::editor::dump( member ); } );
		return out.empty() ? "[]" : "[ " + out + " ]";
	}
	// what a float says, not the double it was widened to (0.3, not 0.30000001192092896)
	if ( value.is<float>( true ) ) return FMT_FORMAT( "{}", value.as<float>() );
	return value.dump();
}
