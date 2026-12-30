// Half-Life 2's sentences (scripts/sentences.txt) as waves: what its NPCs say, a sentence's words one after another as Source's sentence player says
// them (engine/audio/private/vox.cpp), served by valve-sentence://<name>[@<speaker>].wav
#include <limen/ext/valve/sentences.h>
#if LIMEN_USE_VALVE
#include <limen/utils/audio/audio.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/memory/unordered_map.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>

namespace {
	std::mutex& guard() { static auto* m = new std::mutex; return *m; }
	// each sentence's text by its name (what follows the name, before its `{`), and its length; read once
	struct Said { limen::stl::string text; float length = 0.0f; };
	const limen::stl::unordered_map<limen::stl::string, Said>& sentences() {
		static limen::stl::unordered_map<limen::stl::string, Said>* all = nullptr;
		if ( all ) return *all;
		all = new limen::stl::unordered_map<limen::stl::string, Said>;
		const auto file = limen::io::readAsString( "valve://scripts/sentences.txt" );
		for ( auto line : limen::string::split( file, "\n" ) ) {
			if ( !line.empty() && line.back() == '\r' ) line.pop_back();
			if ( line.empty() || line.starts_with( "//" ) ) continue;
			const auto space = line.find( ' ' );
			if ( space == limen::stl::string::npos ) continue;
			Said said;
			said.text = line.substr( space + 1 );
			if ( const auto brace = said.text.find( '{' ); brace != limen::stl::string::npos ) {
				if ( const auto len = said.text.find( "Len ", brace ); len != limen::stl::string::npos ) said.length = (float) std::atof( said.text.c_str() + len + 4 );
				said.text.resize( brace );
			}
			( *all )[line.substr( 0, space )] = std::move( said );
		}
		return *all;
	}
	// a word's settings, percent: its volume, pitch, where it starts and ends
	struct Word { limen::stl::string name; float volume = 1.0f, pitch = 1.0f, start = 0.0f, end = 1.0f; };
	void settings( const limen::stl::string& within, Word& word ) {
		for ( const auto& part : limen::string::split( within, " " ) ) {
			if ( part.size() < 2 ) continue;
			const float value = (float) std::atof( part.c_str() + 1 ) / 100.0f;
			switch ( part[0] ) {
				case 'v': word.volume = value; break;
				case 'p': word.pitch = std::max( 0.1f, value ); break;
				case 's': word.start = std::clamp( value, 0.0f, 1.0f ); break;
				case 'e': word.end = std::clamp( value, 0.0f, 1.0f ); break;
				default: break; // (t: its time compressed; not here)
			}
		}
	}
	// a small random by a seed (a speaker's word is its own each time)
	uint32_t mix( uint32_t h, const limen::stl::string& s ) { for ( const char c : s ) h = ( h ^ (uint8_t) c ) * 16777619u; return h; }
	// a virtual word's (V_MYNAMEP: one of the group V_MYNAMEP0, V_MYNAMEP1...): the speaker's own for its name and number, else one at random;
	// "" none (one of the place, its range or heading, a sector, its death's mark: not here)
	limen::stl::string virtualOf( const limen::stl::string& word, uint32_t seed ) {
		if ( word.find( "_MAP__" ) != limen::stl::string::npos ) return "";
		const auto& all = ::sentences();
		size_t count = 0;
		while ( all.count( word + std::to_string( count ) ) ) ++count;
		if ( !count ) return "";
		const auto& text = all.at( word + std::to_string( ::mix( seed, word ) % count ) ).text;
		const auto space = text.find( ' ' );
		return space == limen::stl::string::npos ? text : text.substr( 0, space );
	}
	// a sentence's words in order: its directory (vox/ where it names none), what holds for all its words, each word's own; a comma's and a
	// period's pause as their words (_comma, _period) where they are not its last
	limen::stl::vector<Word> wordsOf( const limen::stl::string& text, uint32_t seed, limen::stl::string& directory ) {
		limen::stl::vector<Word> words;
		Word all;
		directory = "vox/";
		auto tokens = limen::string::split( limen::string::trim( text ), " " );
		tokens.erase( std::remove_if( tokens.begin(), tokens.end(), []( const limen::stl::string& t ) { return t.empty(); } ), tokens.end() );
		for ( size_t i = 0; i < tokens.size(); ++i ) {
			auto token = tokens[i];
			if ( i == 0 ) if ( const auto slash = token.rfind( '/' ); slash != limen::stl::string::npos ) {
				directory = token.substr( 0, slash + 1 );
				token = token.substr( slash + 1 );
				if ( token.starts_with( "(" ) ) { settings( token.substr( 1, token.find( ')' ) - 1 ), all ); continue; }
				if ( token.empty() ) continue;
			}
			char pause = 0;
			if ( !token.empty() && ( token.back() == ',' || token.back() == '.' ) ) { pause = token.back(); token.pop_back(); }
			Word word = all;
			if ( const auto open = token.find( '(' ); open != limen::stl::string::npos ) {
				settings( token.substr( open + 1, token.find( ')', open ) - open - 1 ), word );
				token.resize( open );
			}
			word.name = token.starts_with( "V_" ) ? ::virtualOf( token, seed ) : token;
			if ( !word.name.empty() ) words.emplace_back( word );
			if ( pause && i + 1 < tokens.size() ) { Word gap = all; gap.name = pause == ',' ? "_comma" : "_period"; words.emplace_back( gap ); }
		}
		return words;
	}
	// a sentence's wave: its words decoded, one channel, at the first's rate, each as loud, pitched and cut as it says; empty none
	limen::stl::vector<uint8_t> build( const limen::stl::string& name, uint32_t seed ) {
		const auto& all = ::sentences();
		const auto found = all.find( name );
		if ( found == all.end() ) return {};
		limen::stl::string directory;
		const auto words = ::wordsOf( found->second.text, ::mix( seed, "" ), directory );
		pod::PCM out;
		out.sampleRate = 0;
		for ( const auto& word : words ) {
			pod::PCM pcm;
			if ( !limen::audio::decode( "valve://sound/" + directory + word.name + ".wav", pcm ) || pcm.samples.empty() || !pcm.sampleRate ) continue;
			const size_t channels = std::max<size_t>( 1, pcm.channels ), frames = pcm.samples.size() / channels;
			if ( !out.sampleRate ) out.sampleRate = pcm.sampleRate;
			const auto at = [&]( size_t f ) { int32_t sum = 0; for ( size_t c = 0; c < channels; ++c ) sum += pcm.samples[f * channels + c]; return (float) sum / (float) channels; };
			const double from = frames * word.start, to = std::max( from, frames * (double) word.end ) - 1.0, step = (double) pcm.sampleRate / out.sampleRate * word.pitch;
			for ( double t = from; t < to; t += step ) {
				const size_t f = (size_t) t;
				const float v = ( at( f ) + ( at( f + 1 ) - at( f ) ) * (float) ( t - f ) ) * word.volume;
				out.samples.emplace_back( (int16_t) std::clamp( v, -32768.0f, 32767.0f ) );
			}
		}
		if ( out.samples.empty() ) return {};
		out.channels = 1;
		return limen::audio::encode( "wav", out );
	}
	// the waves built lately, by path (a few dozen kept: what a map's NPCs say); each held as long as one reads it. A .wav alone: the engine asks
	// for an .ogg of the same name first, and none is here
	using Wave = std::shared_ptr<const limen::stl::vector<uint8_t>>;
	Wave waveOf( const limen::stl::string& path ) {
		static limen::stl::unordered_map<limen::stl::string, Wave> built;
		static limen::stl::vector<limen::stl::string> order;
		static const Wave none = std::make_shared<const limen::stl::vector<uint8_t>>();
		if ( !limen::string::lowercase( path ).ends_with( ".wav" ) ) return none;
		std::lock_guard<std::mutex> lock( ::guard() );
		if ( const auto found = built.find( path ); found != built.end() ) return found->second;
		auto name = path;
		while ( !name.empty() && name.front() == '/' ) name.erase( name.begin() );
		name.resize( name.size() - 4 );
		uint32_t seed = 2166136261u;
		if ( const auto at = name.find( '@' ); at != limen::stl::string::npos ) { seed = ::mix( seed, name.substr( at + 1 ) ); name.resize( at ); }
		if ( order.size() >= 64 ) { built.erase( order.front() ); order.erase( order.begin() ); }
		order.emplace_back( path );
		return built[path] = std::make_shared<const limen::stl::vector<uint8_t>>( ::build( name, seed ) );
	}
	bool sentenceExists( pod::Mount&, const limen::stl::string& path ) { return !::waveOf( path )->empty(); }
	bool sentenceRead( pod::Mount&, const limen::stl::string& path, limen::stl::vector<uint8_t>& out ) { out = *::waveOf( path ); return !out.empty(); }
	size_t sentenceSize( pod::Mount&, const limen::stl::string& path ) { return ::waveOf( path )->size(); }
	// (what an opened one reads: a stream of it, the audio's)
	bool sentenceReadRange( pod::Mount&, const limen::stl::string& path, size_t start, size_t length, limen::stl::vector<uint8_t>& out ) {
		const auto wave = ::waveOf( path );
		if ( wave->empty() || start > wave->size() ) return false;
		out.assign( wave->begin() + start, wave->begin() + std::min( wave->size(), start + length ) );
		return true;
	}
	size_t sentenceTime( pod::Mount&, const limen::stl::string& ) { return 0; }
}

limen::stl::vector<ext::valve::Sentence> ext::valve::sentencesOf( const limen::stl::string& group ) {
	limen::stl::vector<ext::valve::Sentence> out;
	std::lock_guard<std::mutex> lock( ::guard() );
	const auto& all = ::sentences();
	for ( size_t i = 0; ; ++i ) {
		const auto found = all.find( group + std::to_string( i ) );
		if ( found == all.end() ) break;
		out.emplace_back( Sentence{ found->first, found->second.length } );
	}
	return out;
}
limen::vfs::Mount ext::valve::mountSentences() {
	pod::Mount mount;
	mount.prefix = "valve-sentence://";
	mount.priority = 10;
	mount.exists = ::sentenceExists;
	mount.read = ::sentenceRead;
	mount.readRange = ::sentenceReadRange;
	mount.size = ::sentenceSize;
	mount.mtime = ::sentenceTime;
	return limen::vfs::mount( mount );
}
#endif
