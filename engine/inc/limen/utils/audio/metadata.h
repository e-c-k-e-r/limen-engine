#pragma once

#include <fstream>
#include <limen/utils/math/transform.h>

#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#include <limen/ext/openal/source.h>
#include <limen/ext/openal/buffer.h>
#include <limen/utils/time/time.h>

#define LIMEN_AUDIO_CALL_1(str, fmt, fun, ...) if ( (str) == #fmt ) ext::fmt::fun(__VA_ARGS__);
#define LIMEN_AUDIO_CALL_0(str, fmt, fun, ...)

#define LIMEN_AUDIO_DISPATCH_EVAL(use_val, str, fmt, fun, ...) \
	TOKEN_PASTE(LIMEN_AUDIO_CALL_, use_val)(str, fmt, fun, __VA_ARGS__)

#define LIMEN_AUDIO_DISPATCH(str, fmt, fun, ...) \
	LIMEN_AUDIO_DISPATCH_EVAL(TOKEN_PASTE(LIMEN_USE_, fmt), str, fmt, fun, __VA_ARGS__)


#define LIMEN_AUDIO_CALL_SET_1(str, fmt, val, fun, ...) if ( (str) == #fmt ) val = ext::fmt::fun(__VA_ARGS__);
#define LIMEN_AUDIO_CALL_SET_0(str, fmt, val, fun, ...)

#define LIMEN_AUDIO_DISPATCH_SET_EVAL(use_val, str, fmt, val, fun, ...) \
    TOKEN_PASTE(LIMEN_AUDIO_CALL_SET_, use_val)(str, fmt, val, fun, __VA_ARGS__)

#define LIMEN_AUDIO_DISPATCH_SET(str, fmt, val, fun, ...) \
    LIMEN_AUDIO_DISPATCH_SET_EVAL(TOKEN_PASTE(LIMEN_USE_, fmt), str, fmt, val, fun, __VA_ARGS__)

// shoved here because dependencies
namespace pod {
	// this technically could either be a template or have the samples buffer be uint8_t and store the bit depth / an enum for the format but I only really care about supporting 16-bit PCMs
	struct LIMEN_API PCM {
		limen::stl::vector<int16_t> samples;
		uint16_t sampleRate = 24000;
		uint16_t channels = 1;
		// where it loops, in frames (its file's: a sampler chunk's or cue point's, a vorbis comment's), kept through a conversion
		struct { bool has = false; uint32_t start = 0, end = 0; } loop;
	};
}

namespace limen {
	namespace audio {
		// a loaded sound: owns its buffer; copy deleted, move transfers it; destroying twice is safe
		class LIMEN_API Clip {
		public:
			limen::stl::string filename = "";
			limen::stl::string extension = "";

			ext::al::Buffer alBuffer;

			struct {
				uint8_t channels = 0;
				uint8_t bitDepth = 0;
				uint32_t frequency = 0;
				size_t size = 0;
				uint32_t format = 0;
				float duration = 0;

				struct {
					bool has = false;
					uint32_t start = 0;
					uint32_t end = 0;
				} loop;
			} info;

			bool streamed = false;

			struct {
				void* buffer = NULL;
			} stream;

			Clip() = default;
			Clip( const Clip& ) = delete;
			Clip& operator=( const Clip& ) = delete;
			Clip( Clip&& ) noexcept;
			Clip& operator=( Clip&& ) noexcept;
			~Clip();
		};

		// a playing source: owns its OpenAL/AICA handles; copy deleted, move transfers them; destroying twice is safe
		class LIMEN_API Source {
		public:
			ext::al::Source alSource;
			ext::al::Filter alFilter; // (what it is heard through, occluded)
			ext::al::Buffer streamBuffers;

			limen::audio::Clip* clip = NULL;
			pod::Transform<> transform;

			struct {
				pod::Timer<> timer;
				float elapsed = 0;
				limen::stl::vector<limen::stl::string> pending;
			} info;

			struct {
				bool loop = false;
				bool spatial = false;
				uint8_t buffers = 4;
				uint8_t loopMode = 0;
			} settings;
			// the mix it is heard in (sfx, bgm, voice; "": none, its gain its own) and its share of it: its gain is the mix's volume times that,
			// again as the volume changes (limen::audio::level)
			struct { limen::stl::string mix; float share = 1.0f; } level;

			struct {
				void* context = NULL;
				void* handle = NULL;
				size_t consumed = 0;
				int bitStream = 0;
			} streamState;

			Source() = default;
			Source( const Source& ) = delete;
			Source& operator=( const Source& ) = delete;
			Source( Source&& ) noexcept;
			Source& operator=( Source&& ) noexcept;
			~Source();
		};
	}
}
