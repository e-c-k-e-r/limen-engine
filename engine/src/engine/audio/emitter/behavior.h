#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/memory/map.h>

#include <cmath>

namespace limen {
	namespace AudioEmitterBehavior {
		// how loud: a number, or a mix's name (sfx, bgm, voice); neither: unset
		struct Volume { float value = NAN; limen::stl::string mix; };
		// a sound:Emit payload: a file and how it plays, unset fields falling back to the emitter's `audio`; or a waveform from memory
		// (speech: one at a time, a new one cuts the last), no property of its table: a script gives none
		struct Emit {
			limen::stl::string filename;
			Volume volume;
			float pitch = NAN, gain = NAN, rolloffFactor = NAN, maxDistance = NAN, referenceDistance = NAN; // NaN: unset
			int8_t loop = -1, wantsLoop = -1, spatial = -1, unique = -1, streamed = -1; // -1: unset; wantsLoop: loop if the file does
			limen::stl::string channel; // a sound on it cuts the emitter's last on it (a gun's shots); "": they play over each other
			pod::PCM waveform;
			static const limen::property::Table& properties();
		};
		// a sound:Stop payload: the file whose playback stops
		struct Stop {
			limen::stl::string filename;
			static const limen::property::Table& properties();
		};
		// a sound:PlayTrack or sound:QueueTrack payload, a music track: its file (none: one of its tracks), its channel, read streamed, looped
		// (-1: unless it is an intro); and sound:TrackEnded's, the track that ended
		struct Track {
			limen::stl::string filename;
			int32_t layer = 1;
			bool streamed = true;
			int8_t loop = -1;
			static const limen::property::Table& properties();
		};
		// property change flags
		enum Changes : uint32_t { TRACKS = 1, PLAY = 2 }; // its tracks, what it plays
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct BGM {
				pod::Component::userdata_t userdata;
				limen::stl::string filename;

				limen::stl::string intro;
				float epsilon = 0.0001f;
				pod::Vector2f fade = {};
				float prevTime = 0.0f; // its time at the last tick: back means its stream began it again

				bool active = false;
			};

			limen::stl::string current = ""; // the track it plays

			limen::stl::unordered_map<limen::stl::string, BGM> tracks; // its bgm tracks, and those it was asked to play

			// music: tracks by file, and the one played on start
			struct Track {
				limen::stl::string intro; // played first
				float epsilon = 0.0001f; // seconds before its end that count as over
				pod::Vector2f fade = {}; // seconds in, out; true: its epsilon
				static const limen::property::Table& properties();
			};
			struct {
				limen::stl::map<limen::stl::string, Track> tracks;
				limen::stl::string load;
			} bgm;
			// defaults for what an emit leaves unset; NaN, auto: the source's own
			struct {
				Volume volume; // a number, or a mix: sfx, bgm, voice
				float pitch = NAN, rolloffFactor = NAN, maxDistance = NAN, referenceDistance = NAN;
				limen::property::Toggle loop = limen::property::Toggle::AUTO, spatial = limen::property::Toggle::AUTO; // pcm voices default spatial
				float gain = 1.0f;
				float epsilon = 2.5f; // a track's seconds before its end that count as over
				bool unique = false;
				bool streamed = false;
			} audio;

			static const limen::property::Table& properties();
		);
		// derived state, once its description is read
		void LIMEN_API loaded( State& );
		// plays an emit on an entity's emitter as its sound:Emit does, unset fields from its `audio`: what has no AudioEmitterBehavior (a model's
		// clip's sound, a script's) plays on its emitter component as it is, which its ObjectBehavior moves with it
		void LIMEN_API emit( limen::Object&, const Emit& );
		// stops what plays of a file on an entity's emitter as its sound:Stop does, on its own and on a channel it took (what has no
		// AudioEmitterBehavior too: an elevator door's clip's sound stopped by the clip)
		void LIMEN_API stop( limen::Object&, const limen::stl::string& filename );
	}
}

template<> struct limen::property::CodecOf<limen::AudioEmitterBehavior::Volume> {
	static Codec make() { Codec c = { Kind::OTHER, "number or mix",
		[]( const Codec&, void* f, const ext::json::Value& j ) {
			auto& v = *(limen::AudioEmitterBehavior::Volume*) f;
			if ( j.is_number() ) { v.value = (float) j.get<double>(); v.mix.clear(); return true; }
			if ( j.is_string() ) { v.mix = j.get<limen::stl::string>(); v.value = NAN; return true; }
			return false;
		},
		[]( const Codec&, const void* f, ext::json::Value& j ) { const auto& v = *(const limen::AudioEmitterBehavior::Volume*) f; if ( !v.mix.empty() ) j = v.mix; else if ( isUnset( v.value ) ) j = ext::json::Value(); else j = v.value; },
		[]( const Codec&, const void* a, const void* b ) { const auto& x = *(const limen::AudioEmitterBehavior::Volume*) a; const auto& y = *(const limen::AudioEmitterBehavior::Volume*) b; return x.mix == y.mix && ( x.value == y.value || ( isUnset( x.value ) && isUnset( y.value ) ) ); },
		&assignWhole<limen::AudioEmitterBehavior::Volume>,
		[]( const Codec&, const void* f, limen::stl::writer& w ) { const auto& v = *(const limen::AudioEmitterBehavior::Volume*) f; bytes::put( w, v.value ); bytes::put( w, v.mix ); },
		[]( const Codec&, void* f, limen::stl::reader& r ) { auto& v = *(limen::AudioEmitterBehavior::Volume*) f; bytes::get( r, v.value ); return bytes::get( r, v.mix ); } };
		c.shapes = []( const Codec&, const void* f ) { const auto& v = *(const limen::AudioEmitterBehavior::Volume*) f; return v.mix.empty() ? shape::number( v.value ) : (size_t) shape::STRING; };
		return c; }
};
