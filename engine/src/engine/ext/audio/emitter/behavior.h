#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>
#include <uf/utils/memory/map.h>

#include <cmath>

namespace ext {
	namespace AudioEmitterBehavior {
		// how loud: a number, or a mix's name (sfx, bgm, voice); neither: not said
		struct Volume { float value = NAN; uf::stl::string mix; };
		// what a sound:Emit says (a script's table, through its properties; a JSON's): a file, and how it plays; what it does not say, its emitter's `audio` says
		struct Emit {
			uf::stl::string filename;
			Volume volume;
			float pitch = NAN, gain = NAN, rolloffFactor = NAN, maxDistance = NAN, referenceDistance = NAN; // (NaN: not said)
			int8_t loop = -1, wantsLoop = -1, spatial = -1, unique = -1, streamed = -1; // (-1: not said; wantsLoop: as its file loops, when it says it does)
			static const uf::property::Table& properties();
		};
		// what a change of a property makes again (uf::property)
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
			
			uf::stl::unordered_map<uf::stl::string, BGM> tracks; // (what its bgm's tracks say, and what it was asked to play)

			// its music: the tracks it may play, by file, and the one it plays as it is made
			struct Track {
				uf::stl::string intro; // played first
				float epsilon = 0.0001f; // it is over this many seconds before its end
				pod::Vector2f fade = {}; // seconds it fades in, and out (true: its epsilon)
				static const uf::property::Table& properties();
			};
			struct {
				uf::stl::map<uf::stl::string, Track> tracks;
				uf::stl::string load;
			} bgm;
			// defaults for what an emit doesn't say (NaN / auto: the source's own)
			struct {
				Volume volume; // a number, or a mix: sfx, bgm, voice
				float pitch = NAN, rolloffFactor = NAN, maxDistance = NAN, referenceDistance = NAN;
				uf::property::Toggle loop = uf::property::Toggle::AUTO, spatial = uf::property::Toggle::AUTO; // pcm voices default spatial
				float gain = 1.0f;
				float epsilon = 2.5f; // a track's: it is over this many seconds before its end
				bool unique = false;
				bool streamed = false;
			} audio;

			void loaded(); // what its values make of it once they are read (its description's, as it is made)
			static const uf::property::Table& properties();
		);
	}
}

template<> struct uf::property::CodecOf<ext::AudioEmitterBehavior::Volume> {
	static Codec make() { return { Kind::OTHER, "number or mix",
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
		[]( void* f, uf::stl::reader& r ) { auto& v = *(ext::AudioEmitterBehavior::Volume*) f; bytes::get( r, v.value ); return bytes::get( r, v.mix ); } }; }
};
