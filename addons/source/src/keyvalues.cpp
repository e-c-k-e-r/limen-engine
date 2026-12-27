#if LIMEN_USE_VALVE
#include <limen/ext/valve/keyvalues.h>
#include <cctype>
#include <cstring>

namespace {
	bool equalsAnyCase( const limen::stl::string& a, const limen::stl::string& b ) {
		if ( a.size() != b.size() ) return false;
		for ( size_t i = 0; i < a.size(); ++i ) if ( std::tolower( (unsigned char) a[i] ) != std::tolower( (unsigned char) b[i] ) ) return false;
		return true;
	}

	enum class Token { END, OPEN, CLOSE, STRING, CONDITION };

	struct Reader {
		const char* at;
		const char* end;
		const ext::valve::KeyValuesOptions& options;
		bool whole = true; // false once something was not right

		// next token: string, brace, condition text, or end (text end or NUL)
		Token next( limen::stl::string& text ) {
			text.clear();
			while ( at < end && *at ) {
				if ( std::isspace( (unsigned char) *at ) ) { ++at; continue; }
				if ( at[0] == '/' && at + 1 < end && at[1] == '/' ) { while ( at < end && *at && *at != '\n' ) ++at; continue; }
				break;
			}
			if ( at >= end || !*at ) return Token::END;

			if ( *at == '{' ) { ++at; return Token::OPEN; }
			if ( *at == '}' ) { ++at; return Token::CLOSE; }
			if ( *at == '"' ) {
				++at;
				while ( at < end && *at && *at != '"' ) {
					if ( options.escapes && *at == '\\' && at + 1 < end ) {
						switch ( at[1] ) {
							case 'n': text += '\n'; at += 2; continue;
							case 't': text += '\t'; at += 2; continue;
							case '\\': text += '\\'; at += 2; continue;
							case '"': text += '"'; at += 2; continue;
							default: break; // not one that is known: it is what it is
						}
					}
					text += *at++;
				}
				if ( at < end && *at == '"' ) ++at;
				else whole = false; // never closed
				return Token::STRING;
			}
			if ( *at == '[' ) {
				const char* close = at + 1;
				while ( close < end && *close && *close != ']' && *close != '\n' ) ++close;
				if ( close < end && *close == ']' ) {
					const char* inner = at + 1;
					while ( inner < close && ( std::isspace( (unsigned char) *inner ) || *inner == '!' ) ) ++inner;
					bool condition = inner < close && *inner == '$';
					if ( condition ) text.assign( at + 1, close ); else text.assign( at, close + 1 );
					at = close + 1;
					return condition ? Token::CONDITION : Token::STRING;
				}
			}
			const char* start = at;
			while ( at < end && *at && !std::isspace( (unsigned char) *at ) && *at != '"' && *at != '{' && *at != '}' ) ++at;
			if ( at == start ) ++at;
			text.assign( start, at );
			return Token::STRING;
		}
	};

	// `$A`, `!$A`, `&&`, `||` over defined names, true for nothing not understood
	struct Condition {
		const limen::stl::string& text;
		const ext::valve::KeyValuesOptions& options;
		size_t at = 0;

		void skip() { while ( at < text.size() && std::isspace( (unsigned char) text[at] ) ) ++at; }
		bool match( const char* what ) {
			skip();
			size_t length = std::strlen( what );
			if ( text.compare( at, length, what ) != 0 ) return false;
			at += length;
			return true;
		}
		bool unary() {
			skip();
			if ( match( "!" ) ) return !unary();
			if ( !match( "$" ) ) { ok = false; at = text.size(); return false; }
			size_t start = at;
			while ( at < text.size() && ( std::isalnum( (unsigned char) text[at] ) || text[at] == '_' ) ) ++at;
			limen::stl::string name = text.substr( start, at - start );
			for ( auto& define : options.defines ) if ( equalsAnyCase( define, name ) ) return true;
			return false;
		}
		bool both() { bool value = unary(); while ( match( "&&" ) ) value = unary() && value; return value; }
		bool either() { bool value = both(); while ( match( "||" ) ) value = both() || value; return value; }
		bool ok = true;
		bool evaluate() { bool value = either(); skip(); return ok && at >= text.size() && value; }
	};

	bool read( Reader& reader, ext::valve::KeyValues& into, size_t depth ) {
		using ext::valve::KeyValues;
		if ( depth > 64 ) { reader.whole = false; return false; }

		limen::stl::string text;
		while ( true ) {
			Token token = reader.next( text );
			if ( token == Token::END ) return depth == 0; // a block that is not closed
			if ( token == Token::CLOSE ) {
				if ( depth == 0 ) { reader.whole = false; continue; } // a brace that closes nothing
				return true;
			}
			if ( token == Token::CONDITION ) { reader.whole = false; continue; }

			KeyValues entry;
			bool accepted = true;
			Token value = token;
			if ( token == Token::STRING ) {
				entry.key = text;
				value = reader.next( text );
				if ( value == Token::CONDITION ) {
					accepted = Condition{ text, reader.options }.evaluate();
					value = reader.next( text );
				}
			} // else a block with no key

			if ( value == Token::OPEN ) {
				entry.block = true;
				bool closed = read( reader, entry, depth + 1 );
				if ( !closed ) { reader.whole = false; into.children.emplace_back( std::move( entry ) ); return false; }
			} else if ( value == Token::STRING ) {
				entry.value = text;
			} else {
				reader.whole = false;
				if ( value == Token::CLOSE ) { if ( depth == 0 ) continue; return true; }
				return false;
			}

			Reader peek = reader;
			if ( peek.next( text ) == Token::CONDITION ) {
				accepted = Condition{ text, reader.options }.evaluate() && accepted;
				reader.at = peek.at;
			}
			if ( accepted ) into.children.emplace_back( std::move( entry ) );
		}
	}
}

const ext::valve::KeyValues* ext::valve::KeyValues::find( const limen::stl::string& name ) const {
	for ( auto& child : children ) if ( equalsAnyCase( child.key, name ) ) return &child;
	return NULL;
}

limen::stl::string ext::valve::KeyValues::get( const limen::stl::string& name, const limen::stl::string& fallback ) const {
	for ( auto it = children.rbegin(); it != children.rend(); ++it ) if ( !it->block && equalsAnyCase( it->key, name ) ) return it->value;
	return fallback;
}

bool ext::valve::parseKeyValues( ext::valve::KeyValues& root, const limen::stl::string& text, const ext::valve::KeyValuesOptions& options ) {
	root = ext::valve::KeyValues{};
	root.block = true;
	Reader reader{ text.data(), text.data() + text.size(), options };
	bool closed = read( reader, root, 0 );
	return closed && reader.whole;
}
limen::stl::string ext::valve::utf8Of( const limen::stl::vector<uint8_t>& bytes ) {
	limen::stl::string out;
	size_t at = bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE ? 2 : 0;
	for ( ; at + 1 < bytes.size(); at += 2 ) {
		uint32_t c = bytes[at] | ( bytes[at + 1] << 8 );
		if ( 0xD800 <= c && c < 0xDC00 && at + 3 < bytes.size() ) { c = 0x10000 + ( ( c - 0xD800 ) << 10 ) + ( ( bytes[at + 2] | ( bytes[at + 3] << 8 ) ) - 0xDC00 ); at += 2; }
		if ( c < 0x80 ) out += (char) c;
		else if ( c < 0x800 ) { out += (char) ( 0xC0 | ( c >> 6 ) ); out += (char) ( 0x80 | ( c & 0x3F ) ); }
		else if ( c < 0x10000 ) { out += (char) ( 0xE0 | ( c >> 12 ) ); out += (char) ( 0x80 | ( ( c >> 6 ) & 0x3F ) ); out += (char) ( 0x80 | ( c & 0x3F ) ); }
		else { out += (char) ( 0xF0 | ( c >> 18 ) ); out += (char) ( 0x80 | ( ( c >> 12 ) & 0x3F ) ); out += (char) ( 0x80 | ( ( c >> 6 ) & 0x3F ) ); out += (char) ( 0x80 | ( c & 0x3F ) ); }
	}
	return out;
}
#endif
