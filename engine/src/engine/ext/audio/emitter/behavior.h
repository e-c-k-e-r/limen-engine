#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/memory/map.h>

#include <cmath>

namespace ext {
	namespace AudioEmitterBehavior {
		// how loud: a number, or a mix's name (sfx, bgm, voice); neither: unset
		struct Volume { float value = NAN; uf::stl::string mix; };
		// a sound:Emit payload: a file and how it plays, unset fields falling back to the emitter's `audio`; or a waveform from memory
		// (speech: one at a time, a new one cuts the last), no property of its table: a script gives none
		struct Emit {
			uf::stl::string filename;
			Volume volume;
			float pitch = NAN, gain = NAN, rolloffFactor = NAN, maxDistance = NAN, referenceDistance = NAN; // NaN: unset
			int8_t loop = -1, wantsLoop = -1, spatial = -1, unique = -1, streamed = -1; // -1: unset; wantsLoop: loop if the file does
			pod::PCM waveform;
			static const uf::property::Table& properties();
		};
		// a sound:Stop payload: the file whose playback stops
		struct Stop {
			uf::stl::string filename;
			static const uf::property::Table& properties();
		};
		// a sound:PlayTrack or sound:QueueTrack payload, a music track: its file (none: one of its tracks), its channel, read streamed, looped
		// (-1: unless it is an intro); and sound:TrackEnded's, the track that ended
		struct Track {
			uf::stl::string filename;
			int32_t layer = 1;
			bool streamed = true;
			int8_t loop = -1;
			static const uf::property::Table& properties();
		};
		// property change flags
		enum Changes : uint32_t { TRACKS = 1, PLAY = 2 }; // its tracks, what it plays
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			struct BGM {
				pod::Component::userdata_t userdata;
				uf::stl::string filename;

				uf::stl::string intro;
				float epsilon = 0.0001f;
				pod::Vector2f fade = {};
				float prevTime = 0.0f;

				bool active = false;
			};

			uf::stl::string current = ""; // the track it plays

			uf::stl::unordered_map<uf::stl::string, BGM> tracks; // its bgm tracks, and those it was asked to play

			// music: tracks by file, and the one played on start
			struct Track {
				uf::stl::string intro; // played first
				float epsilon = 0.0001f; // seconds before its end that count as over
				pod::Vector2f fade = {}; // seconds in, out; true: its epsilon
				static const uf::property::Table& properties();
			};
			struct {
				uf::stl::map<uf::stl::string, Track> tracks;
				uf::stl::string load;
			} bgm;
			// defaults for what an emit leaves unset; NaN, auto: the source's own
			struct {
				Volume volume; // a number, or a mix: sfx, bgm, voice
				float pitch = NAN, rolloffFactor = NAN, maxDistance = NAN, referenceDistance = NAN;
				uf::property::Toggle loop = uf::property::Toggle::AUTO, spatial = uf::property::Toggle::AUTO; // pcm voices default spatial
				float gain = 1.0f;
				float epsilon = 2.5f; // a track's seconds before its end that count as over
				bool unique = false;
				bool streamed = false;
			} audio;

			static const uf::property::Table& properties();
		);
		// derived state, once its description is read
		void UF_API loaded( Metadata& );
	}
}

template<> struct uf::property::CodecOf<ext::AudioEmitterBehavior::Volume> {
	static Codec make() { Codec c = { Kind::OTHER, "number or mix",
		[]( void* f, const ext::json::Value& j ) {
			auto& v = *(ext::AudioEmitterBehavior::Volume*) f;
			if ( j.is_number() ) { v.value = (float) j.get<double>(); v.mix.clear(); return true; }
			if ( j.is_string() ) { v.mix = j.get<uf::stl::string>(); v.value = NAN; return true; }
			return false;
		},
		[]( const void* f, ext::json::Value& j ) { const auto& v = *(const ext::AudioEmitterBehavior::Volume*) f; if ( !v.mix.empty() ) j = v.mix; else if ( isUnset( v.value ) ) j = ext::json::Value(); else j = v.value; },
		[]( const void* a, const void* b ) { const auto& x = *(const ext::AudioEmitterBehavior::Volume*) a; const auto& y = *(const ext::AudioEmitterBehavior::Volume*) b; return x.mix == y.mix && ( x.value == y.value || ( isUnset( x.value ) && isUnset( y.value ) ) ); },
		&assignWhole<ext::AudioEmitterBehavior::Volume>,
		[]( const void* f, uf::stl::writer& w ) { const auto& v = *(const ext::AudioEmitterBehavior::Volume*) f; bytes::put( w, v.value ); bytes::put( w, v.mix ); },
		[]( void* f, uf::stl::reader& r ) { auto& v = *(ext::AudioEmitterBehavior::Volume*) f; bytes::get( r, v.value ); return bytes::get( r, v.mix ); } };
		c.shape = []( const void* f ) { const auto& v = *(const ext::AudioEmitterBehavior::Volume*) f; return v.mix.empty() ? shape::number( v.value ) : (size_t) shape::STRING; };
		return c; }
};
