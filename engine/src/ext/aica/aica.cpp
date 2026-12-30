#include <limen/config.h>

#if LIMEN_ENV_DREAMCAST && LIMEN_USE_AICA
#include <limen/ext/aica/aica.h>
#include <kos.h>
#include <dc/sound/sound.h>
#include <dc/sound/sfxmgr.h>
#include <limen/utils/memory/pool.h>
#include <limen/utils/string/io.h>
#include <limen/utils/audio/audio.h>
#include <math.h>
#include <algorithm>
#include <cfloat>
#include <kos/mutex.h>
#include <dc/cache.h>
#include <dc/spu.h>
#include <dc/sound/aica_comm.h>
#include <arch/timer.h>
#include <dc/g2bus.h>

typedef struct snd_effect {
	uint32_t  locl, locr;
	uint32_t  len;
	uint32_t  rate;
	uint32_t  used;
	uint32_t  fmt;
	uint16_t  stereo;

	LIST_ENTRY(snd_effect)  list;
} snd_effect_t;

#define LIMEN_AICA_THREADED 0

namespace impl {
	typedef int (*fill_callback_t)(void* user_data, uint8_t* buffer, int req_bytes);

	constexpr int STREAM_BUFFER_SIZE = 65536;
	constexpr int DRIVER_BUFFER_SIZE = 65536;
	constexpr size_t MAX_VIRTUAL_SOURCES = 256;
	constexpr size_t MAX_VIRTUAL_BUFFERS = 1024;
	constexpr size_t MAX_QUEUE_SIZE = 16;

	struct Source {
		bool active = false;

		pod::Vector3f position = {0, 0, 0};
		bool relative = false; // (AL_SOURCE_RELATIVE: its position is the listener's, x to the right: (0, 0, 0) is not spatial, as music and the Gui's)
		float gain = 1.0f;
		float pitch = 1.0f;
		// how it fades with distance, as OpenAL's default model (AL_INVERSE_DISTANCE_CLAMPED) and its defaults, as the PC hears it
		float reference_distance = 1.0f, rolloff = 1.0f, max_distance = FLT_MAX;
		bool looping = false;
		int state = AL_STOPPED;
		ALuint buffer_id = 0;

		ALuint filter = 0; // (AL_DIRECT_FILTER: what it is heard through, occluded; 0 none)

		int hw_channel = -1; // (a sound effect's channel, reserved: claimChannels; its right the next, `hw_pair`)
		bool hw_pair = false;
		int sent[4] = { -1, -1, -1, -1 }; // (the volume, pans and frequency its channels were last sent; -1: none since it started)
		// (a sound effect's) when it ends, on KallistiOS's clock (ns), from its length and rate: not the AICA's key-on bit, which snd_is_playing reads and
		// Flycast does not keep while a looping one plays (its channel was let go, and stop() then had none to stop); 0: looping, until it is stopped
		uint64_t until = 0;
		uint32_t from = 0; // (a paused one-shot's: the sample it goes on from as it is played again)

		ALuint queue[MAX_QUEUE_SIZE];
		size_t queue_head = 0;
		size_t queue_tail = 0;
		size_t queue_count = 0;
	};

	struct Buffer {
		bool active = false;
		uint32_t aica_addr = 0;
		snd_stream_hnd_t stream_hnd = SND_STREAM_INVALID;

		snd_effect_t* sfx_effect = nullptr;

		void* user_data = nullptr;
		uint8_t* stream_buffer = nullptr;
		impl::fill_callback_t fill_callback = nullptr;

		ALenum format = 0;
		ALsizei size = 0;
		ALsizei frequency = 0;
		uint32_t loopStart = 0, loopEnd = 0; // (samples: what a looping channel plays again; an end of 0, to its end)
		// (a stream's) where its channels play from in the AICA's memory, as its first fill since it started was given them (kos_stream_direct):
		// how its channels are found again, KallistiOS keeping them to itself (channelsAt)
		uint32_t spuBase[2] = { 0, 0 };
		bool based = false;
	};

	struct Listener {
		pod::Vector3f position = {0, 0, 0};
		pod::Vector3f right = {1, 0, 0};
	} listener;

	struct AicaFormatInfo {
		uint16_t channels = 1;
		uint32_t aica_fmt = 0;
		uint32_t sample_len = 0;
	};

	// what a source's channels are given: their volume, each one's pan (0 left, 128 the middle, 255 right), their sample rate
	struct SpatialParams {
		int vol = 0;
		int left_pan = 128;
		int right_pan = 128;
		int freq = 0;
	};

	// a low-pass a source is heard through (an occluded one's: limen::audio::occlude): KallistiOS's driver sets no channel's filter, so its gains,
	// its highs' too, are taken as a volume over the source's own
	struct Filter {
		bool active = false;
		float gain = 1.0f, gainHF = 1.0f;
	};
	constexpr size_t MAX_VIRTUAL_FILTERS = 256;

	impl::Source sources[impl::MAX_VIRTUAL_SOURCES];
	impl::Buffer buffers[impl::MAX_VIRTUAL_BUFFERS];
	impl::Filter filters[impl::MAX_VIRTUAL_FILTERS];
	std::unordered_map<snd_stream_hnd_t, impl::Buffer*> g_activeStreams;
	mutex_t g_streamMutex = MUTEX_INITIALIZER;

	void* kos_stream_callback( snd_stream_hnd_t hnd, int req_bytes, int* bytes_returned ) {
		auto it = g_activeStreams.find(hnd);
		if ( it == g_activeStreams.end() ) {
			*bytes_returned = 0;
			LIMEN_MSG_DEBUG_IN(Audio, "[AICA] No active stream found: {}", hnd);
			return nullptr;
		}

		impl::Buffer* buf = it->second;
		if ( req_bytes > impl::STREAM_BUFFER_SIZE ) {
			req_bytes = impl::STREAM_BUFFER_SIZE;
		}

		if ( buf->fill_callback && buf->user_data ) {
			*bytes_returned = buf->fill_callback(buf->user_data, buf->stream_buffer, req_bytes);
		} else {
			*bytes_returned = 0;
		}

		if ( *bytes_returned == 0 ) return nullptr;

		return buf->stream_buffer;
	}

	uint32_t getSourceIndex() {
		for ( size_t i = 1; i < impl::MAX_VIRTUAL_SOURCES; ++i ) {
			if ( !impl::sources[i].active ) {
				impl::sources[i] = {
					.active = true,
				};
				LIMEN_MSG_DEBUG_IN(Audio, "Assigning Source index: {}", i);
				return i;
			}
		}
		return 0;
	}

	uint32_t getBufferIndex() {
		for ( size_t i = 1; i < impl::MAX_VIRTUAL_BUFFERS; ++i ) {
			if ( !impl::buffers[i].active ) {
				impl::buffers[i] = {
					.active = true,
				};
				LIMEN_MSG_DEBUG_IN(Audio, "Assigning Buffer index: {}", i);
				return i;
			}
		}
		return 0;
	}

	// a buffer of two channels: OpenAL does not pan one, its left plays left and its right right (only its volume fades with distance)
	bool stereoOf( const impl::Buffer& buffer ) {
		if ( buffer.sfx_effect ) return buffer.sfx_effect->stereo;
		return buffer.format == AL_FORMAT_STEREO16 || buffer.format == AL_FORMAT_STEREO8 || buffer.format == AL_FORMAT_STEREO_ADPCM_SEGA;
	}
	// its sample rate times its pitch, as the AICA plays it (the driver's floor is 172 Hz)
	int frequencyOf( const impl::Source& src, const impl::Buffer& buffer ) {
		const float rate = buffer.sfx_effect ? (float) buffer.sfx_effect->rate : (float) buffer.frequency;
		const float pitch = src.pitch > 0.0f ? src.pitch : 1.0f;
		return (int) std::clamp( rate * pitch, 172.0f, 88200.0f );
	}

	// how far it is and which way: in the world from the listener, or (relative) from the listener already, x its right
	SpatialParams calculateSpatial( const impl::Source& src, const impl::Buffer& buffer ) {
		SpatialParams params;
		params.freq = impl::frequencyOf( src, buffer );
		pod::Vector3f d = src.relative ? src.position : src.position - impl::listener.position;
		const pod::Vector3f right = src.relative ? pod::Vector3f{ 1, 0, 0 } : impl::listener.right;
		if ( !limen::vector::isValid( d ) ) d = { 0, 0, 0 };
		const float dist = limen::vector::norm( d );

		// OpenAL's inverse distance, clamped: no louder than at its reference distance, no quieter than at its most
		float fade = 1.0f;
		const float reference = src.reference_distance, most = std::max( src.max_distance, reference );
		if ( reference > 0.0f && src.rolloff > 0.0f ) {
			const float clamped = std::clamp( dist, reference, most );
			fade = reference / ( reference + src.rolloff * ( clamped - reference ) );
		}
		const impl::Filter* through = 0 < src.filter && src.filter < impl::MAX_VIRTUAL_FILTERS && impl::filters[src.filter].active ? &impl::filters[src.filter] : NULL;
		const float filtered = through ? std::clamp( through->gain * through->gainHF, 0.0f, 1.0f ) : 1.0f;
		params.vol = std::clamp( (int) ( 255.0f * std::clamp( src.gain, 0.0f, 1.0f ) * filtered * fade + 0.5f ), 0, 255 );

		if ( impl::stereoOf( buffer ) ) { params.left_pan = 0; params.right_pan = 255; return params; }
		const float across = dist > 0.001f ? limen::vector::dot( right, d ) / dist : 0.0f;
		params.left_pan = params.right_pan = std::clamp( (int) ( 128.0f + across * 127.5f ), 0, 255 );
		return params;
	}

	bool isPlaying(const impl::Source& src, const impl::Buffer& buffer) {
		if ( buffer.stream_hnd != SND_STREAM_INVALID ) {
			return snd_stream_poll(buffer.stream_hnd) >= 0;
		}
		if ( src.hw_channel != -1 ) {
			return src.until == 0 || timer_ns_gettime64() < src.until;
		}
		return false;
	}
	// how long a sound effect of `samples` lasts at `freq` (ns)
	uint64_t lastingOf( uint32_t samples, int freq ) { return freq > 0 ? (uint64_t) samples * 1000000000ull / (uint64_t) freq : 0; }

	// a sound effect's channels, reserved here (snd_sfx_chn_alloc), not left to snd_sfx_play_ex's round robin, which reserves none: another sound
	// could be given one still playing, a stereo one's right was never looked at, and freeing one not reserved could let go of a stream's. One,
	// or two side by side (a stereo one's left and right: the lowest free ones are taken until two are, the rest let go); -1: none free
	int reserveChannels( bool pair ) {
		if ( !pair ) return snd_sfx_chn_alloc();
		int held[64], count = 0;
		for ( int c = snd_sfx_chn_alloc(); c >= 0 && count < 64; c = snd_sfx_chn_alloc() ) {
			if ( count && held[count - 1] == c - 1 ) {
				for ( int i = 0; i + 1 < count; ++i ) snd_sfx_chn_free( held[i] );
				return c - 1;
			}
			held[count++] = c;
		}
		for ( int i = 0; i < count; ++i ) snd_sfx_chn_free( held[i] );
		return -1;
	}
	void releaseChannels( impl::Source& src ) {
		if ( src.hw_channel < 0 ) return;
		snd_sfx_stop( src.hw_channel );
		snd_sfx_chn_free( src.hw_channel );
		if ( src.hw_pair ) { snd_sfx_stop( src.hw_channel + 1 ); snd_sfx_chn_free( src.hw_channel + 1 ); }
		src.hw_channel = -1;
		src.hw_pair = false;
	}
	// (none free: those of sound effects already over are let go, then it is asked again)
	int claimChannels( bool pair ) {
		const int chn = impl::reserveChannels( pair );
		if ( chn >= 0 ) return chn;
		const uint64_t now = timer_ns_gettime64();
		for ( size_t i = 1; i < impl::MAX_VIRTUAL_SOURCES; ++i ) {
			auto& other = impl::sources[i];
			if ( other.hw_channel >= 0 && other.until && now >= other.until ) { impl::releaseChannels( other ); other.state = AL_STOPPED; }
		}
		return impl::reserveChannels( pair );
	}

	void freeSource(impl::Source& src, impl::Buffer& buffer) {
		src.state = AL_STOPPED;
		if ( buffer.stream_hnd != SND_STREAM_INVALID ) snd_stream_stop(buffer.stream_hnd);
		else impl::releaseChannels( src );
	}

	// the channels playing from a place in the AICA's memory, by their start address (SA: its bits 22-16 in a channel's register 0, 15-0 in
	// register 4, as KallistiOS's driver writes them as it starts one): a stream's (one stopped since may be among them: what it is sent
	// changes nothing it plays). `out` up to 4 of them; how many
	int channelsAt( uint32_t base, int* out ) {
		int found = 0;
		for ( int ch = 0; ch < 64 && found < 4; ++ch ) {
			const uint32_t at = 0xa0700000u + (uint32_t) ch * 0x80u;
			if ( ( ( ( g2_read_32( at ) & 0x7fu ) << 16 ) | ( g2_read_32( at + 4 ) & 0xffffu ) ) == base ) out[found++] = ch;
		}
		return found;
	}

	// a playing channel's volume, pan and sample rate, those of them `what` says (AICA_CH_UPDATE_SET_*)
	void sendAicaCommand( int channel, uint32_t what, int vol, int pan, int freq ) {
		AICA_CMDSTR_CHANNEL(tmp, cmd, chan);
		cmd->cmd = AICA_CMD_CHAN;
		cmd->timestamp = 0;
		cmd->size = AICA_CMDSTR_CHANNEL_SIZE;
		cmd->cmd_id = channel;

		chan->cmd = AICA_CH_CMD_UPDATE | what;
		chan->vol = vol;
		chan->pan = pan;
		chan->freq = freq;

		snd_sh4_to_aica(tmp, cmd->size);
	}

	snd_stream_hnd_t allocateStreamSlot() {
		snd_stream_hnd_t hnd = snd_stream_alloc( impl::kos_stream_callback, impl::DRIVER_BUFFER_SIZE );
		if ( hnd != SND_STREAM_INVALID ) return hnd;

		impl::Source* victim_src = nullptr;
		impl::Buffer* victim_buf = nullptr;

		for ( size_t i = 1; i < impl::MAX_VIRTUAL_SOURCES; ++i ) {
			impl::Source& src = impl::sources[i];
			if ( src.active && src.state == AL_PLAYING && src.buffer_id > 0 ) {
				impl::Buffer& buf = impl::buffers[src.buffer_id];
				if ( buf.stream_hnd != SND_STREAM_INVALID ) {
					victim_src = &src;
					victim_buf = &buf;
					break;
				}
			}
		}

		if ( victim_buf && victim_src ) {
			LIMEN_MSG_DEBUG_IN(Audio, "[AICA] Evicting active stream handle {} to release hardware slot", victim_buf->stream_hnd);
			snd_stream_stop( victim_buf->stream_hnd );

			mutex_lock(&impl::g_streamMutex);
			impl::g_activeStreams.erase(victim_buf->stream_hnd);
			mutex_unlock(&impl::g_streamMutex);

			snd_stream_destroy( victim_buf->stream_hnd );
			victim_buf->stream_hnd = SND_STREAM_INVALID;
			victim_src->state = AL_STOPPED;

			hnd = snd_stream_alloc( impl::kos_stream_callback, impl::DRIVER_BUFFER_SIZE );
		}

		return hnd;
	}

	AicaFormatInfo getAicaFormatInfo(ALenum format, ALsizei size) {
		AicaFormatInfo info;
		info.channels = (format == AL_FORMAT_STEREO8 || format == AL_FORMAT_STEREO16 || format == AL_FORMAT_STEREO_ADPCM_SEGA) ? 2 : 1;

		if (format == AL_FORMAT_MONO_ADPCM_SEGA || format == AL_FORMAT_STEREO_ADPCM_SEGA) {
			info.aica_fmt = AICA_SM_ADPCM;
			info.sample_len = (size * 2) / info.channels;
		} else if (format == AL_FORMAT_MONO8 || format == AL_FORMAT_STEREO8) {
			info.aica_fmt = AICA_SM_8BIT;
			info.sample_len = size / info.channels;
		} else {
			info.aica_fmt = AICA_SM_16BIT;
			info.sample_len = (size / 2) / info.channels;
		}
		return info;
	}

	// a stereo buffer's two channels apart, each as the AICA plays one alone: 16- and 8-bit samples taken in turn; ADPCM's nibbles (a byte's low one its
	// left, its high one its right, as adp.cpp reads and writes them) packed again two to a channel's byte, the first low. KallistiOS's splits are not
	// used: as of 9926b70a its 16-bit one puts the right's samples in the left channel and each two of a channel's the other way round, and its ADPCM
	// one takes the low nibble as the right (heard in Flycast: the sides swapped, the 16-bit one mirrored about half its rate, 21 dB under it).
	// `bytes` of it interleaved in; each channel's bytes out
	size_t splitStereo( ALenum format, const uint8_t* in, size_t bytes, uint8_t* left, uint8_t* right ) {
		if ( format == AL_FORMAT_STEREO16 ) {
			const size_t frames = bytes / 4;
			const int16_t* samples = (const int16_t*) in;
			int16_t* l = (int16_t*) left, * r = (int16_t*) right;
			for ( size_t i = 0; i < frames; ++i ) { l[i] = samples[i * 2]; r[i] = samples[i * 2 + 1]; }
			return frames * 2;
		}
		if ( format == AL_FORMAT_STEREO8 ) {
			const size_t frames = bytes / 2;
			for ( size_t i = 0; i < frames; ++i ) { left[i] = in[i * 2]; right[i] = in[i * 2 + 1]; }
			return frames;
		}
		// (two frames in, a byte of each out)
		const size_t pairs = bytes / 2;
		for ( size_t i = 0; i < pairs; ++i ) {
			const uint8_t a = in[i * 2], b = in[i * 2 + 1];
			left[i] = ( a & 0x0F ) | ( ( b & 0x0F ) << 4 );
			right[i] = ( a >> 4 ) | ( b & 0xF0 );
		}
		return pairs;
	}

	void stereoToSpu( ALenum format, const void* data, ALsizei size, uint32_t locl, uint32_t locr, uint32_t left_size ) {
		uint8_t* left = (uint8_t*) memalign( 32, left_size );
		uint8_t* right = (uint8_t*) memalign( 32, left_size );
		if ( left && right ) {
			std::memset( left, 0, left_size );
			std::memset( right, 0, left_size );
			impl::splitStereo( format, (const uint8_t*) data, (size_t) size, left, right );
			spu_memload( locl, left, left_size );
			spu_memload( locr, right, left_size );
		}
		free( left );
		free( right );
	}

	// a stream's fill (snd_stream_set_callback_direct), each channel into its place in the AICA's memory: a stereo one's split here (splitStereo),
	// a mono one's as it is; the first since it started, where its channels play from (Buffer::spuBase: at its start KallistiOS fills from its
	// beginning)
	size_t kos_stream_direct( snd_stream_hnd_t hnd, uintptr_t left, uintptr_t right, size_t bytes ) {
		static uint8_t* halves[2] = {};
		if ( !halves[0] ) { halves[0] = (uint8_t*) memalign( 32, impl::STREAM_BUFFER_SIZE / 2 ); halves[1] = (uint8_t*) memalign( 32, impl::STREAM_BUFFER_SIZE / 2 ); }
		const auto it = impl::g_activeStreams.find( hnd );
		if ( !halves[0] || !halves[1] || it == impl::g_activeStreams.end() ) return 0;
		auto& buffer = *it->second;
		const uint32_t l = (uint32_t) ( left & ~(uintptr_t) SPU_RAM_UNCACHED_BASE ), r = (uint32_t) ( right & ~(uintptr_t) SPU_RAM_UNCACHED_BASE );
		if ( !buffer.based ) { buffer.spuBase[0] = l; buffer.spuBase[1] = right ? r : 0; buffer.based = true; }
		int got = 0;
		const uint8_t* data = (const uint8_t*) impl::kos_stream_callback( hnd, (int) std::min<size_t>( bytes, impl::STREAM_BUFFER_SIZE ), &got );
		if ( !data || got <= 0 ) return 0;
		if ( !right ) { spu_memload_sq( l, data, (size_t) got ); return (size_t) got; }
		const size_t each = impl::splitStereo( buffer.format, data, (size_t) got, halves[0], halves[1] );
		spu_memload_sq( l, halves[0], each );
		spu_memload_sq( r, halves[1], each );
		return each * 2;
	}

	void destroyBuffer(impl::Buffer& buffer) {
		if ( buffer.sfx_effect ) {
			free(buffer.sfx_effect);
			buffer.sfx_effect = nullptr;
		}
		if ( buffer.aica_addr ) {
			snd_mem_free(buffer.aica_addr);
			buffer.aica_addr = 0;
		}
		if ( buffer.stream_hnd != SND_STREAM_INVALID ) {
			snd_stream_destroy(buffer.stream_hnd);
			buffer.stream_hnd = SND_STREAM_INVALID;
		}
	}

	void setupStreamBuffer(impl::Buffer& buffer) {
		if ( !buffer.stream_buffer ) {
			buffer.stream_buffer = (uint8_t*)(memalign(32, impl::STREAM_BUFFER_SIZE));
		}
		if ( !buffer.stream_buffer ) {
			LIMEN_MSG_ERROR("[AICA] Failed to allocate {} bytes", impl::STREAM_BUFFER_SIZE);
			return;
		}
		buffer.stream_hnd = impl::allocateStreamSlot();
		if ( buffer.stream_hnd == SND_STREAM_INVALID ) {
			LIMEN_MSG_ERROR("[AICA] Failed to allocate streaming slot context");
			return;
		}
		mutex_lock(&impl::g_streamMutex);
		impl::g_activeStreams[buffer.stream_hnd] = &buffer;
		mutex_unlock(&impl::g_streamMutex);
	}

	void loadStaticBuffer(impl::Buffer& buffer, ALuint index, ALenum format, const void* data, ALsizei size, ALsizei frequency) {
		auto info = getAicaFormatInfo(format, size);

		buffer.sfx_effect = (snd_effect_t*)malloc(sizeof(snd_effect_t));
		if ( !buffer.sfx_effect ) {
			LIMEN_MSG_ERROR("[AICA] Out of host memory for static sound descriptor");
			return;
		}
		std::memset(buffer.sfx_effect, 0, sizeof(snd_effect_t));
		buffer.sfx_effect->rate = frequency;
		buffer.sfx_effect->stereo = (info.channels > 1);
		buffer.sfx_effect->fmt = info.aica_fmt;
		buffer.sfx_effect->len = info.sample_len;

		uint32_t alloc_size = size;
		uint32_t left_size = size;
		uint32_t right_offset = 0;

		if ( info.channels > 1 ) {
			uint32_t half_size = size / 2;
			left_size = (half_size + 31) & ~31;
			alloc_size = left_size * 2;
			right_offset = left_size;
		}

		uint32_t aica_addr = snd_mem_malloc(alloc_size);
		if ( !aica_addr ) {
			free(buffer.sfx_effect);
			buffer.sfx_effect = nullptr;
			LIMEN_MSG_ERROR("[AICA] Failed to allocate SPU RAM ({} bytes)", alloc_size);
			return;
		}

		buffer.aica_addr = aica_addr;
		buffer.sfx_effect->locl = aica_addr;
		if ( info.channels > 1 ) {
			buffer.sfx_effect->locr = aica_addr + right_offset;
			stereoToSpu( format, data, size, buffer.sfx_effect->locl, buffer.sfx_effect->locr, left_size );
		} else {
			spu_memload(aica_addr, (void*)data, size);
		}

		LIMEN_MSG_DEBUG_IN(Audio, "[AICA] Static Buffer ID {} allocated {} bytes at SPU addr 0x{:X}", index, alloc_size, aica_addr);
	}

	void update( impl::Source& src, impl::Buffer& buffer ) {
		if ( !isPlaying(src, buffer) ) {
			freeSource(src, buffer);
			return;
		}

		const auto params = calculateSpatial( src, buffer );
		// (only what changed: each command waits on the G2 bus, and this runs whenever the source is asked about)
		const bool volume = params.vol != src.sent[0], panned = params.left_pan != src.sent[1] || params.right_pan != src.sent[2];
		if ( buffer.stream_hnd != SND_STREAM_INVALID ) {
			if ( volume ) snd_stream_volume( buffer.stream_hnd, params.vol );
			if ( panned ) snd_stream_pan( buffer.stream_hnd, params.left_pan, params.right_pan );
			// its rate, as KallistiOS's streams take none once started: sent to its channels, found by where they play from
			if ( params.freq != src.sent[3] && buffer.based ) {
				for ( int side = 0; side < ( impl::stereoOf( buffer ) ? 2 : 1 ); ++side ) {
					int channels[4];
					const int n = impl::channelsAt( buffer.spuBase[side], channels );
					for ( int i = 0; i < n; ++i ) sendAicaCommand( channels[i], AICA_CH_UPDATE_SET_FREQ, params.vol, side ? params.right_pan : params.left_pan, params.freq );
				}
			}
		} else if ( src.hw_channel != -1 ) {
			const uint32_t what = ( volume ? AICA_CH_UPDATE_SET_VOL : 0 ) | ( panned ? AICA_CH_UPDATE_SET_PAN : 0 ) | ( params.freq != src.sent[3] ? AICA_CH_UPDATE_SET_FREQ : 0 );
			// (what is left of it played at its new rate)
			if ( ( what & AICA_CH_UPDATE_SET_FREQ ) && src.until && src.sent[3] > 0 ) {
				const uint64_t now = timer_ns_gettime64();
				if ( src.until > now ) src.until = now + ( src.until - now ) * (uint64_t) src.sent[3] / (uint64_t) params.freq;
			}
			if ( what ) {
				sendAicaCommand( src.hw_channel, what, params.vol, params.left_pan, params.freq );
				if ( src.hw_pair ) sendAicaCommand( src.hw_channel + 1, what, params.vol, params.right_pan, params.freq );
			}
		}
		src.sent[0] = params.vol; src.sent[1] = params.left_pan; src.sent[2] = params.right_pan; src.sent[3] = params.freq;
	}

	void update( impl::Source& src ) {
		if ( !src.active || src.state != AL_PLAYING ) return;
		if ( 0 < src.buffer_id && src.buffer_id < impl::MAX_VIRTUAL_BUFFERS ) {
			update( src, impl::buffers[src.buffer_id] );
		}
	}

	void update( impl::Buffer& buffer, ALuint buffer_id ) {
		for ( size_t i = 1; i < impl::MAX_VIRTUAL_SOURCES; ++i ) {
			impl::Source& src = impl::sources[i];
			if ( src.active && src.buffer_id == buffer_id ) {
				update( src, buffer );
			}
		}
	}

	void update() {
		for ( size_t i = 1; i < impl::MAX_VIRTUAL_SOURCES; ++i ) {
			update( impl::sources[i] );
		}
	}

#if LIMEN_AICA_THREADED
	kthread_t* thread_handle = nullptr;

	void* audio_thread( void* param ) {
		while ( true ) {
			mutex_lock( &impl::g_streamMutex );
			impl::update();
			mutex_unlock( &impl::g_streamMutex );
			thd_sleep(20);
		}
		return NULL;
	}
#endif
}

void ext::al::initialize() {
	snd_init();
	snd_stream_init();
#if LIMEN_AICA_THREADED
	impl::thread_handle = thd_create(0, impl::audio_thread, NULL);
#endif

	LIMEN_MSG_DEBUG_IN(Audio, "Initialized AICA.");
}

void ext::al::destroy() {
	snd_shutdown();
}

limen::stl::string ext::al::getError( ALenum error ) {
	return "AL_NO_ERROR";
}

void ext::al::Listener::set( ALenum name, ALfloat x, ALfloat y, ALfloat z ) {
	if ( name == AL_POSITION ) {
		impl::listener.position = { x, y, z };
	}
}

void ext::al::Listener::set( ALenum name, const ALfloat* values ) {
	if ( name == AL_ORIENTATION ) {
		pod::Vector3f forward{values[0], values[1], values[2]};
		pod::Vector3f up{values[3], values[4], values[5]};

		impl::listener.right = limen::vector::normalize(limen::vector::cross(forward, up));
	}
}

pod::Vector3f ext::al::Listener::getPosition() {
	return impl::listener.position;
}
pod::Vector3f ext::al::Listener::getRight() {
	return impl::listener.right;
}

void ext::al::Source::initialize() {
	if ( this->m_index ) this->destroy();
	this->m_index = impl::getSourceIndex();
}

void ext::al::Source::destroy() {
	if ( 0 < this->m_index && this->m_index < impl::MAX_VIRTUAL_SOURCES ) {
		// (stopped first: its channels let go, not left playing nobody's sound)
		if ( impl::sources[this->m_index].state != AL_STOPPED ) this->stop();
		impl::Source& src = impl::sources[this->m_index];
		impl::releaseChannels( src );
		src.active = false;
	}
	this->m_index = 0;
}

ALuint& ext::al::Source::getIndex() { return this->m_index; }
ALuint ext::al::Source::getIndex() const { return this->m_index; }

void ext::al::Source::set( ALenum name, ALfloat x, ALfloat y, ALfloat z ) {
	if ( !this->m_index ) return;
	impl::Source& src = impl::sources[this->m_index];
	if ( name == AL_POSITION ) {
		src.position = { x, y, z };
	}
}

void ext::al::Source::set( ALenum name, ALfloat x ) {
	if ( !this->m_index ) return;
	impl::Source& src = impl::sources[this->m_index];
	if ( name == AL_GAIN ) src.gain = x;
	else if ( name == AL_MAX_DISTANCE ) src.max_distance = x;
	else if ( name == AL_REFERENCE_DISTANCE ) src.reference_distance = x;
	else if ( name == AL_ROLLOFF_FACTOR ) src.rolloff = x;
	else if ( name == AL_PITCH ) src.pitch = x;
}

void ext::al::Source::set( ALenum name, ALint x ) {
	if ( !this->m_index ) return;
	impl::Source& src = impl::sources[this->m_index];
	if ( name == AL_SOURCE_STATE ) src.state = (int)(x);
	else if ( name == AL_LOOPING ) src.looping = (x != 0);
	else if ( name == AL_BUFFER ) src.buffer_id = x;
	else if ( name == AL_SOURCE_RELATIVE ) src.relative = (x != 0);
	else if ( name == AL_DIRECT_FILTER ) src.filter = (ALuint) x;
}

void ext::al::Source::get( ALenum name, ALfloat& x ) const {
	x = 0.0f;
	if ( !this->m_index ) return;
	const auto& src = impl::sources[this->m_index];
	if ( name == AL_GAIN ) x = src.gain;
	else if ( name == AL_PITCH ) x = src.pitch;
	else if ( name == AL_MAX_DISTANCE ) x = src.max_distance;
	else if ( name == AL_REFERENCE_DISTANCE ) x = src.reference_distance;
	else if ( name == AL_ROLLOFF_FACTOR ) x = src.rolloff;
}

void ext::al::Source::get( ALenum name, ALint& x ) const {
	x = 0;
	if ( !this->m_index ) return;
#if !LIMEN_AICA_THREADED
	impl::update( impl::sources[this->m_index] );
#endif
	if ( name == AL_SOURCE_STATE ) x = impl::sources[this->m_index].state;
	else if ( name == AL_LOOPING ) x = impl::sources[this->m_index].looping ? 1 : 0;
	else if ( name == AL_BUFFER ) x = impl::sources[this->m_index].buffer_id;
	else if ( name == AL_SOURCE_RELATIVE ) x = impl::sources[this->m_index].relative ? 1 : 0;
}

void ext::al::Source::get( ALenum name, ALint* f ) const {
	if ( f ) this->get( name, f[0] );
}

void ext::al::Source::set( ALenum name, ALint x, ALint y, ALint z ) {}

void ext::al::Source::set( const limen::stl::string& string, ALfloat x, ALfloat y, ALfloat z ) {
	if ( string == "POSITION" ) this->set( AL_POSITION, x, y, z );
}
void ext::al::Source::set( const limen::stl::string& string, ALfloat x ) {
	if ( string == "GAIN" ) this->set( AL_GAIN, x );
	if ( string == "MAX_DISTANCE" ) this->set( AL_MAX_DISTANCE, x );
	if ( string == "REFERENCE_DISTANCE" ) this->set( AL_REFERENCE_DISTANCE, x );
	if ( string == "ROLLOFF_FACTOR" ) this->set( AL_ROLLOFF_FACTOR, x );
	if ( string == "PITCH" ) this->set( AL_PITCH, x );
}
void ext::al::Source::set( const limen::stl::string& string, ALint x ) {
	if ( string == "SOURCE_STATE" && this->m_index ) this->set( AL_SOURCE_STATE, x );
	else if ( string == "LOOPING" ) this->set( AL_LOOPING, x );
	else if ( string == "BUFFER" ) this->set( AL_BUFFER, x );
	else if ( string == "SOURCE_RELATIVE" ) this->set( AL_SOURCE_RELATIVE, x );
}

void ext::al::Source::play() {
	if ( !this->m_index ) return;
	impl::Source& src = impl::sources[this->m_index];
	const bool resumed = src.state == AL_PAUSED;
	src.state = AL_PLAYING;

	if ( 0 < src.buffer_id && src.buffer_id < impl::MAX_VIRTUAL_BUFFERS ) {
		impl::Buffer& buffer = impl::buffers[src.buffer_id];
		const auto params = impl::calculateSpatial( src, buffer );

		if ( buffer.aica_addr != 0 && buffer.sfx_effect ) {
			// (playing again starts it over, on channels of its own: a stereo one's two, KallistiOS panning them left and right itself)
			impl::releaseChannels( src );
			const bool pair = buffer.sfx_effect->stereo;
			const int chn = impl::claimChannels( pair );
			if ( chn < 0 ) { src.state = AL_STOPPED; return; } // (none free: it is not heard)
			// a paused one-shot goes on from where it was: KallistiOS reads an effect only as it starts it, so a copy begun that far in
			snd_effect_t later = *buffer.sfx_effect;
			const uint32_t width = later.fmt == AICA_SM_16BIT ? 2 : later.fmt == AICA_SM_8BIT ? 1 : 0;
			const uint32_t from = resumed && width ? src.from : 0;
			if ( from && from < later.len ) { later.locl += from * width; if ( later.stereo ) later.locr += from * width; later.len -= from; }
			src.from = 0;
			sfx_play_data_t play_data = {0};
			play_data.chn = chn;
			play_data.idx = (sfxhnd_t) &later;
			play_data.vol = params.vol;
			play_data.pan = params.left_pan;
			play_data.loop = src.looping ? 1 : 0;
			play_data.loopstart = buffer.loopEnd > buffer.loopStart ? buffer.loopStart : 0;
			play_data.loopend = buffer.loopEnd > buffer.loopStart && buffer.loopEnd <= later.len ? buffer.loopEnd : later.len;
			play_data.freq = params.freq;

			src.hw_channel = snd_sfx_play_ex(&play_data);
			src.hw_pair = pair;
			src.until = src.looping ? 0 : timer_ns_gettime64() + impl::lastingOf( later.len, params.freq );
		} else if ( buffer.stream_hnd != SND_STREAM_INVALID ) {
			const int st = impl::stereoOf( buffer ) ? 1 : 0;

			mutex_lock(&impl::g_streamMutex);
			snd_stream_reinit(buffer.stream_hnd, impl::kos_stream_callback);
			// (filled here, not by KallistiOS: a stereo one split by splitStereo, where its channels play from noted; reinit takes the direct callback away)
			buffer.based = false;
			snd_stream_set_callback_direct( buffer.stream_hnd, impl::kos_stream_direct );

			// (its pitch at the start: a stream keeps the rate it starts at)
			if ( buffer.format == AL_FORMAT_MONO_ADPCM_SEGA || buffer.format == AL_FORMAT_STEREO_ADPCM_SEGA ) {
				snd_stream_start_adpcm(buffer.stream_hnd, params.freq, st);
			} else if ( buffer.format == AL_FORMAT_MONO8 || buffer.format == AL_FORMAT_STEREO8 ) {
				snd_stream_start_pcm8(buffer.stream_hnd, params.freq, st);
			} else {
				snd_stream_start(buffer.stream_hnd, params.freq, st);
			}

			snd_stream_volume(buffer.stream_hnd, params.vol);
			snd_stream_pan(buffer.stream_hnd, params.left_pan, params.right_pan);
			mutex_unlock(&impl::g_streamMutex);
		}
		// (what it started with, as update() sends what changes)
		src.sent[0] = params.vol; src.sent[1] = params.left_pan; src.sent[2] = params.right_pan; src.sent[3] = params.freq;
	}
}

void ext::al::Source::pause() {
	if ( !this->m_index ) return;
	impl::Source& src = impl::sources[this->m_index];
	src.state = AL_PAUSED;

	if ( 0 < src.buffer_id && src.buffer_id < impl::MAX_VIRTUAL_BUFFERS ) {
		impl::Buffer& buffer = impl::buffers[src.buffer_id];

		// a sound effect's channels let go while it waits, and (a 16- or 8-bit one-shot's) where it was kept: play() goes on from there (an ADPCM
		// one's samples are each a step from the one before, and a looping one's loop cannot begin before where it starts: those start over)
		if ( buffer.stream_hnd != SND_STREAM_INVALID ) snd_stream_stop(buffer.stream_hnd);
		else {
			src.from = 0;
			const uint64_t now = timer_ns_gettime64();
			if ( buffer.sfx_effect && src.hw_channel >= 0 && src.until > now && src.sent[3] > 0 && buffer.sfx_effect->fmt != AICA_SM_ADPCM ) {
				const uint64_t left = ( src.until - now ) * (uint64_t) src.sent[3] / 1000000000ull;
				src.from = left < buffer.sfx_effect->len ? buffer.sfx_effect->len - (uint32_t) left : 0;
			}
			impl::releaseChannels( src );
		}
	}
}

void ext::al::Source::stop() {
	if (!this->m_index) return;
	impl::Source& src = impl::sources[this->m_index];
	src.state = AL_STOPPED;

	if ( 0 < src.buffer_id && src.buffer_id < impl::MAX_VIRTUAL_BUFFERS ) {
		impl::Buffer& buffer = impl::buffers[src.buffer_id];

		if ( buffer.stream_hnd != SND_STREAM_INVALID ) snd_stream_stop(buffer.stream_hnd);
		else impl::releaseChannels( src );
	}
	impl::releaseChannels( src ); // (one whose buffer was changed while it played)
}

int ext::al::Source::channel() const {
	return 0 < this->m_index && this->m_index < impl::MAX_VIRTUAL_SOURCES ? impl::sources[this->m_index].hw_channel : -1;
}

bool ext::al::Source::playing() const {
	if ( !this->m_index ) return false;
#if !LIMEN_AICA_THREADED
	impl::update( impl::sources[this->m_index] );
#endif
	return impl::sources[this->m_index].state == AL_PLAYING;
}

void ext::al::Source::queue( ALsizei n, ALuint* indices ) {
	if ( !this->m_index ) return;
	impl::Source& src = impl::sources[this->m_index];
	for ( ALsizei i = 0; i < n; ++i ) {
		if ( src.queue_count < impl::MAX_QUEUE_SIZE ) {
			src.queue[src.queue_tail] = indices[i];
			src.queue_tail = (src.queue_tail + 1) % impl::MAX_QUEUE_SIZE;
			src.queue_count++;
		}
	}
	if ( src.state == AL_STOPPED && src.queue_count > 0 ) {
		src.buffer_id = src.queue[src.queue_head];
	}
}

void ext::al::Source::unqueue( ALsizei n, ALuint* indices ) {
	if ( !this->m_index ) return;
	impl::Source& src = impl::sources[this->m_index];
	for ( ALsizei i = 0; i < n; ++i ) {
		if ( src.queue_count > 0 ) {
			indices[i] = src.queue[src.queue_head];
			src.queue_head = (src.queue_head + 1) % impl::MAX_QUEUE_SIZE;
			src.queue_count--;
		}
	}
}

bool ext::al::Buffer::initialized() const {
	return !this->m_indices.empty();
}

void ext::al::Buffer::initialize( size_t size ) {
	if ( this->initialized() ) this->destroy();
	this->m_indices.resize(size, 0);
	for ( size_t i = 0; i < size; ++i ) {
		this->m_indices[i] = impl::getBufferIndex();
	}
}

void ext::al::Buffer::destroy() {
	if ( this->initialized() ) {
		for ( size_t i = 0; i < this->m_indices.size(); i++ ) {
			ALuint index = this->m_indices[i];
			if ( 0 < index && index < impl::MAX_VIRTUAL_BUFFERS ) {
				impl::Buffer& buffer = impl::buffers[index];

				if ( buffer.sfx_effect ) {
					free(buffer.sfx_effect);
					buffer.sfx_effect = nullptr;
				}

				if ( buffer.aica_addr ) {
					snd_mem_free( buffer.aica_addr );
				} else if ( buffer.stream_hnd != SND_STREAM_INVALID ) {
					mutex_lock(&impl::g_streamMutex);
					impl::g_activeStreams.erase(buffer.stream_hnd);
					mutex_unlock(&impl::g_streamMutex);

					snd_stream_destroy( buffer.stream_hnd );
				}

				if ( buffer.stream_buffer ) {
					free(buffer.stream_buffer);
					buffer.stream_buffer = nullptr;
				}

				buffer.active = false;
				buffer.aica_addr = 0;
				buffer.stream_hnd = SND_STREAM_INVALID;
				buffer.fill_callback = nullptr;
				buffer.user_data = nullptr;
			}
		}
	}
	this->m_indices.clear();
}

ALuint& ext::al::Buffer::getIndex( size_t i ) { return this->m_indices[i]; }
ALuint ext::al::Buffer::getIndex( size_t i ) const { return this->m_indices[i]; }

void ext::al::Buffer::poll( size_t i ) {
#if !LIMEN_AICA_THREADED
	if ( !this->initialized() ) return;
	ALuint index = this->m_indices[i];
	if ( !(0 < index && index < impl::MAX_VIRTUAL_BUFFERS) ) return;
	mutex_lock( &impl::g_streamMutex );
	impl::update( impl::buffers[index], index );
	mutex_unlock( &impl::g_streamMutex );
#endif
}

void ext::al::Buffer::set( ALenum name, ALint value, size_t i ) {
	if ( !this->initialized() ) return;
	ALuint index = this->m_indices[i];
	if ( 0 < index && index < impl::MAX_VIRTUAL_BUFFERS ) {
		impl::Buffer& buffer = impl::buffers[index];

		if ( name == AL_STREAM_HANDLE ) buffer.stream_hnd = (snd_stream_hnd_t)(value);
		// (a pointer given as a value: the SH4's are 32 bits, as pcm.cpp gives its callback)
		else if ( name == AL_STREAM_FILL_CALLBACK ) buffer.fill_callback = (impl::fill_callback_t)(uintptr_t)(value);
		else if ( name == AL_STREAM_USER_DATA ) buffer.user_data = (void*)(uintptr_t)(value);
	}
}

void ext::al::Buffer::get( ALenum name, ALint& value, size_t i ) const {
	if ( !this->initialized() ) return;
	ALuint index = this->m_indices[i];

	if ( 0 < index && index < impl::MAX_VIRTUAL_BUFFERS ) {
		const impl::Buffer& buffer = impl::buffers[index];

		if ( name == AL_STREAM_HANDLE ) value = (ALint)(buffer.stream_hnd);
	}
}

void ext::al::Buffer::set( ALenum name, ALint* iv, size_t i ) {
	if ( !this->initialized() ) this->initialize(1);
	ALuint index = this->m_indices[i];

	if ( 0 < index && index < impl::MAX_VIRTUAL_BUFFERS ) {
		impl::Buffer& buffer = impl::buffers[index];
		if ( name == AL_STREAM_FILL_CALLBACK ) buffer.fill_callback = (impl::fill_callback_t)(iv);
		else if ( name == AL_STREAM_USER_DATA ) buffer.user_data = (void*)(iv);
		else if ( name == 0x2015 /* AL_LOOP_POINTS_SOFT */ ) { buffer.loopStart = (uint32_t) iv[0]; buffer.loopEnd = (uint32_t) iv[1]; }
	}
}

void ext::al::Buffer::buffer( ALenum format, const ALvoid* data, ALsizei size, ALsizei frequency, size_t i ) {
	if ( !this->initialized() ) this->initialize();
	ext::al::Buffer::buffer( this->m_indices[i], format, data, size, frequency );
}
void ext::al::Buffer::buffer( ALuint index, ALenum format, const ALvoid* data, ALsizei size, ALsizei frequency ) {
	impl::Buffer& buffer = impl::buffers[index];

	impl::destroyBuffer(buffer);

	buffer.format = format;
	buffer.frequency = frequency;
	buffer.size = size;
	buffer.loopStart = buffer.loopEnd = 0;

	if ( buffer.fill_callback ) {
		impl::setupStreamBuffer(buffer);
		return;
	}

	if ( data && size ) {
		impl::loadStaticBuffer(buffer, index, format, data, size, frequency);
	} else {
		LIMEN_MSG_WARNING("[AICA] a static sound of no samples: silent"); // (no sfx_effect, as an out-of-memory one has none)
	}
}

// a low-pass (impl::Filter): its gain and its highs' (AL_LOWPASS_GAIN, AL_LOWPASS_GAINHF); its type is a low-pass whatever is asked
void ext::al::Filter::initialize() {
	if ( this->m_index ) this->destroy();
	for ( size_t i = 1; i < impl::MAX_VIRTUAL_FILTERS; ++i ) {
		if ( impl::filters[i].active ) continue;
		impl::filters[i] = { .active = true };
		this->m_index = (ALuint) i;
		return;
	}
}
void ext::al::Filter::destroy() {
	if ( 0 < this->m_index && this->m_index < impl::MAX_VIRTUAL_FILTERS ) impl::filters[this->m_index].active = false;
	this->m_index = 0;
}
ALuint ext::al::Filter::getIndex() const { return this->m_index; }
void ext::al::Filter::set( ALenum name, ALfloat x ) {
	if ( !( 0 < this->m_index && this->m_index < impl::MAX_VIRTUAL_FILTERS ) ) return;
	auto& filter = impl::filters[this->m_index];
	if ( name == AL_LOWPASS_GAIN ) filter.gain = x;
	else if ( name == AL_LOWPASS_GAINHF ) filter.gainHF = x;
}
void ext::al::Filter::set( ALenum name, ALint x ) {}

// stubbed
void ext::al::Effect::initialize() {}
void ext::al::Effect::destroy() {}
ALuint ext::al::Effect::getIndex() const { return 0; }
void ext::al::Effect::set( ALenum name, ALfloat x ) {}
void ext::al::Effect::set( ALenum name, ALint x ) {}

bool ext::al::EffectSlot::initialize() { return false; }
void ext::al::EffectSlot::destroy() {}
ALuint ext::al::EffectSlot::getIndex() const { return 0; }
void ext::al::EffectSlot::set( ALenum name, ALfloat x ) {}
void ext::al::EffectSlot::set( ALenum name, ALint x ) {}

#endif
