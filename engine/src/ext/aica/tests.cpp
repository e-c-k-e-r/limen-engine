#include <limen/config.h>

#if LIMEN_ENV_DREAMCAST && LIMEN_USE_AICA
#include <limen/ext/aica/aica.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/memory/vector.h>
#include <dc/g2bus.h>
#include <kos/thread.h>
#include <cmath>

// what the AICA's channels are told, read back from its registers: no speaker needed (a stream's channels are KallistiOS's own:
// AICA_StereoPlaysLeftLeftAndRightRight plays each kind for a recording of what comes out)
namespace {
	// a channel's registers as the AICA holds them (0x80 bytes a channel from 0xa0700000): its pan (DIPAN: 0 the middle, 0x1f all left, 0x0f all right,
	// as KallistiOS's calc_aica_pan makes them), its attenuation (TL: 0 the loudest) and its rate's octave (OCT, signed: 0 for 44100 Hz)
	struct Registers { uint32_t pan, attenuation; int octave; };
	Registers registersOf( int channel ) {
		const uint32_t base = 0xa0700000u + (uint32_t) channel * 0x80u;
		const int octave = (int) ( ( g2_read_32( base + 0x18 ) >> 11 ) & 0xfu );
		return { g2_read_32( base + 0x24 ) & 0x1fu, ( g2_read_32( base + 0x28 ) >> 8 ) & 0xffu, octave >= 8 ? octave - 16 : octave };
	}
	// (what is sent is worked through by the AICA's own processor in its own time)
	void settle() { thd_sleep( 80 ); }
	// a tone of `channels` interleaved, the second's frequency `ratio` times the first's
	limen::stl::vector<int16_t> tone( size_t frames, uint32_t rate, float hz, int channels, float ratio = 1.5f ) {
		limen::stl::vector<int16_t> samples( frames * channels );
		for ( size_t i = 0; i < frames; ++i ) for ( int c = 0; c < channels; ++c ) samples[i * channels + c] = (int16_t) ( std::sin( 6.2831853f * hz * ( c ? ratio : 1.0f ) * i / rate ) * 12000.0f );
		return samples;
	}
	// the listener at a place, facing -z with +x to its right
	void listenAt( float x, float y, float z ) {
		ext::al::Listener::set( AL_POSITION, x, y, z );
		const ALfloat orientation[6] = { 0, 0, -1, 0, 1, 0 };
		ext::al::Listener::set( AL_ORIENTATION, orientation );
	}
}

// a sound to the listener's right plays on the right; a relative one at (0, 0, 0) (music, the Gui's) plays in the middle and as loud as it is, however far
// the listener is from the world's middle; a stereo one's left plays left and its right right; its pitch is its rate; occluded, it is quieter over the
// gain it keeps
TEST(AICA_ChannelsAreGivenTheirPanVolumeAndRate, {
	const pod::Vector3f wasAt = ext::al::Listener::getPosition();
	listenAt( 0, 0, 0 );
	const auto mono = tone( 11025, 22050, 440.0f, 1 );
	const auto stereo = tone( 11025, 22050, 440.0f, 2 );
	ext::al::Buffer monoBuffer, stereoBuffer;
	monoBuffer.initialize(); stereoBuffer.initialize();
	monoBuffer.buffer( AL_FORMAT_MONO16, mono.data(), (ALsizei) ( mono.size() * sizeof( int16_t ) ), 22050 );
	stereoBuffer.buffer( AL_FORMAT_STEREO16, stereo.data(), (ALsizei) ( stereo.size() * sizeof( int16_t ) ), 22050 );
	const auto start = []( ext::al::Source& source, const ext::al::Buffer& buffer ) {
		source.initialize();
		source.set( AL_BUFFER, (ALint) buffer.getIndex() );
		source.set( AL_LOOPING, (ALint) 1 );
	};

	ext::al::Source right;
	start( right, monoBuffer );
	right.set( AL_POSITION, 3.0f, 0.0f, 0.0f );
	right.play();
	settle();
	EXPECT_TRUE( right.channel() >= 0 );
	if ( right.channel() >= 0 ) EXPECT_EQ( registersOf( right.channel() ).pan, 0x0fu );

	ext::al::Source relative;
	start( relative, monoBuffer );
	relative.set( AL_SOURCE_RELATIVE, (ALint) 1 );
	relative.set( AL_POSITION, 0.0f, 0.0f, 0.0f );
	listenAt( 100, 0, 0 );
	relative.play();
	settle();
	EXPECT_TRUE( relative.channel() >= 0 );
	if ( relative.channel() >= 0 ) {
		const auto r = registersOf( relative.channel() );
		EXPECT_EQ( r.pan, 0u );
		EXPECT_EQ( r.attenuation, 0u );
		// its pitch twice: an octave up (22050 Hz is the octave below 44100's)
		EXPECT_EQ( r.octave, -1 );
		relative.set( AL_PITCH, 2.0f );
		relative.playing(); // (what changed is sent as it is asked about)
		settle();
		EXPECT_EQ( registersOf( relative.channel() ).octave, 0 );
		// heard through a filter (an occluded one's, limen::audio::occlude): quieter over its own gain, which it keeps: as loud as that again without it
		relative.set( AL_GAIN, 0.5f );
		relative.playing();
		settle();
		const uint32_t own = registersOf( relative.channel() ).attenuation;
		EXPECT_TRUE( own > 0u );
		ext::al::Filter filter;
		filter.initialize();
		filter.set( AL_LOWPASS_GAIN, 0.8f );
		filter.set( AL_LOWPASS_GAINHF, 0.5f );
		relative.set( AL_DIRECT_FILTER, (ALint) filter.getIndex() );
		relative.playing();
		settle();
		EXPECT_TRUE( registersOf( relative.channel() ).attenuation > own );
		relative.set( AL_DIRECT_FILTER, (ALint) AL_FILTER_NULL );
		relative.playing();
		settle();
		EXPECT_EQ( registersOf( relative.channel() ).attenuation, own );
		filter.destroy();
	}
	listenAt( 0, 0, 0 );

	ext::al::Source both;
	start( both, stereoBuffer );
	both.play();
	settle();
	EXPECT_TRUE( both.channel() >= 0 );
	if ( both.channel() >= 0 ) {
		EXPECT_EQ( registersOf( both.channel() ).pan, 0x1fu );
		EXPECT_EQ( registersOf( both.channel() + 1 ).pan, 0x0fu );
	}

	for ( auto* source : { &right, &relative, &both } ) { source->stop(); source->destroy(); }
	monoBuffer.destroy(); stereoBuffer.destroy();
	ext::al::Listener::set( AL_POSITION, wasAt.x, wasAt.y, wasAt.z );
})

// stereo, each way the engine plays it (a sound effect: the whole of it in the AICA's memory; a stream: a fill callback, polled, as its music is), 16-bit
// and ADPCM: its left the lower tone and its right the higher, a second each, a little silence between, each named in the log as it begins, so a
// recording of what comes out shows each side where it belongs (.agents' Flycast capture reads it). Here: each keeps playing. ADPCM's tones need no
// encoder: a step held at its least (127) with code 3 moves 109 a sample, so so many up then so many down is a triangle (25 and 25: 441 Hz, 17: 649 Hz)
TEST(AICA_StereoPlaysLeftLeftAndRightRight, {
	constexpr uint32_t RATE = 22050;
	const auto pcm = tone( RATE, RATE, 440.0f, 2 );
	limen::stl::vector<uint8_t> adpcm( RATE );
	for ( uint32_t n = 0; n < RATE; ++n ) {
		const uint8_t left = ( ( n / 25 ) & 1 ) ? 0xB : 0x3, right = ( ( n / 17 ) & 1 ) ? 0xB : 0x3;
		adpcm[n] = left | (uint8_t) ( right << 4 );
	}
	struct Feed { const uint8_t* bytes = NULL; size_t size = 0, at = 0; };
	const auto fill = []( void* data, uint8_t* out, int bytes ) -> int {
		auto& f = *(Feed*) data;
		for ( int i = 0; i < bytes; ++i, f.at = ( f.at + 1 ) % f.size ) out[i] = f.bytes[f.at];
		return bytes;
	};
	const pod::Vector3f wasAt = ext::al::Listener::getPosition();
	listenAt( 0, 0, 0 );
	// (`raised`: its pitch set to that half way through)
	const auto play = [&]( const char* what, ALenum format, const uint8_t* bytes, size_t size, bool streamed, float raised = 0.0f ) {
		Feed feed{ bytes, size };
		ext::al::Buffer buffer;
		buffer.initialize();
		if ( streamed ) {
			buffer.set( AL_STREAM_FILL_CALLBACK, (ALint*) +fill );
			buffer.set( AL_STREAM_USER_DATA, (ALint*) &feed );
			buffer.buffer( format, NULL, 0, RATE );
		} else buffer.buffer( format, bytes, (ALsizei) size, RATE );
		ext::al::Source source;
		source.initialize();
		source.set( AL_SOURCE_RELATIVE, (ALint) 1 );
		source.set( AL_LOOPING, (ALint) 1 );
		source.set( AL_BUFFER, (ALint) buffer.getIndex() );
		LIMEN_MSG_INFO( "AICA: {} begins: the lower tone left, the higher right", what );
		source.play();
		bool kept = true;
		for ( int i = 0; i < 50; ++i ) {
			if ( i == 25 && raised > 0.0f ) source.set( AL_PITCH, raised );
			if ( streamed ) buffer.poll();
			kept &= source.playing();
			thd_sleep( 20 );
		}
		EXPECT_TRUE( kept );
		source.stop(); source.destroy();
		buffer.destroy();
		thd_sleep( 400 );
	};
	play( "a 16-bit stereo sound effect", AL_FORMAT_STEREO16, (const uint8_t*) pcm.data(), pcm.size() * sizeof( int16_t ), false );
	play( "an ADPCM stereo sound effect", AL_FORMAT_STEREO_ADPCM_SEGA, adpcm.data(), adpcm.size(), false );
	play( "a 16-bit stereo stream", AL_FORMAT_STEREO16, (const uint8_t*) pcm.data(), pcm.size() * sizeof( int16_t ), true );
	play( "an ADPCM stereo stream", AL_FORMAT_STEREO_ADPCM_SEGA, adpcm.data(), adpcm.size(), true );
	// a mono stream, in the middle; a stream's pitch raised as it plays (440 and 660 Hz, then 660 and 990)
	const auto mono = tone( RATE, RATE, 440.0f, 1 );
	play( "a 16-bit mono stream (in the middle)", AL_FORMAT_MONO16, (const uint8_t*) mono.data(), mono.size() * sizeof( int16_t ), true );
	play( "a 16-bit stereo stream raised half again half way", AL_FORMAT_STEREO16, (const uint8_t*) pcm.data(), pcm.size() * sizeof( int16_t ), true, 1.5f );
	ext::al::Listener::set( AL_POSITION, wasAt.x, wasAt.y, wasAt.z );
})

// a sound effect's channels are its own while it plays (KallistiOS's round robin reserves none): many at once each on channels no other has, a
// stereo one's two side by side, a stream playing on through them; paused, it lets go of them, played again it takes some; stopped, all of
// them are free again for as many more
TEST(AICA_SoundsKeepTheirChannels, {
	constexpr uint32_t RATE = 22050;
	const auto mono = tone( 2205, RATE, 440.0f, 1 );
	const auto stereo = tone( 2205, RATE, 440.0f, 2 );
	ext::al::Buffer monoBuffer, stereoBuffer, streamBuffer;
	monoBuffer.initialize(); stereoBuffer.initialize(); streamBuffer.initialize();
	monoBuffer.buffer( AL_FORMAT_MONO16, mono.data(), (ALsizei) ( mono.size() * sizeof( int16_t ) ), RATE );
	stereoBuffer.buffer( AL_FORMAT_STEREO16, stereo.data(), (ALsizei) ( stereo.size() * sizeof( int16_t ) ), RATE );
	struct Feed { uint32_t frame = 0; } feed;
	const auto fill = []( void* data, uint8_t* out, int bytes ) -> int {
		auto& f = *(Feed*) data;
		auto* samples = (int16_t*) out;
		for ( int i = 0; i < bytes / 2; ++i, ++f.frame ) samples[i] = (int16_t) ( std::sin( 6.2831853f * 220.0f * f.frame / 22050.0f ) * 4000.0f );
		return bytes / 2 * 2;
	};
	streamBuffer.set( AL_STREAM_FILL_CALLBACK, (ALint*) +fill );
	streamBuffer.set( AL_STREAM_USER_DATA, (ALint*) &feed );
	streamBuffer.buffer( AL_FORMAT_MONO16, NULL, 0, RATE );
	ext::al::Source stream;
	stream.initialize();
	stream.set( AL_SOURCE_RELATIVE, (ALint) 1 );
	stream.set( AL_BUFFER, (ALint) streamBuffer.getIndex() );
	stream.play();

	constexpr int MONO = 24, STEREO = 4;
	ext::al::Source sources[MONO + STEREO];
	const auto startAll = [&]() {
		for ( int i = 0; i < MONO + STEREO; ++i ) {
			sources[i].initialize();
			sources[i].set( AL_SOURCE_RELATIVE, (ALint) 1 );
			sources[i].set( AL_LOOPING, (ALint) 1 );
			sources[i].set( AL_GAIN, 0.05f );
			sources[i].set( AL_BUFFER, (ALint) ( i < MONO ? monoBuffer : stereoBuffer ).getIndex() );
			sources[i].play();
		}
	};
	const auto distinct = [&]() {
		bool used[64] = {};
		bool fine = true;
		for ( int i = 0; i < MONO + STEREO; ++i ) {
			const int c = sources[i].channel();
			if ( c < 0 || c + ( i >= MONO ? 1 : 0 ) >= 64 ) { fine = false; continue; }
			for ( int k = 0; k <= ( i >= MONO ? 1 : 0 ); ++k ) { fine &= !used[c + k]; used[c + k] = true; }
		}
		return fine;
	};
	startAll();
	EXPECT_TRUE( distinct() );
	bool playing = true;
	for ( int i = 0; i < 25; ++i ) { streamBuffer.poll(); playing &= stream.playing(); thd_sleep( 20 ); }
	EXPECT_TRUE( playing );
	// paused: none; played again: its own again
	sources[0].pause();
	EXPECT_EQ( sources[0].channel(), -1 );
	sources[0].play();
	EXPECT_TRUE( distinct() );
	for ( auto& source : sources ) { source.stop(); source.destroy(); }
	startAll();
	EXPECT_TRUE( distinct() );
	for ( int i = 0; i < 10; ++i ) { streamBuffer.poll(); playing &= stream.playing(); thd_sleep( 20 ); }
	EXPECT_TRUE( playing );
	for ( auto& source : sources ) { source.stop(); source.destroy(); }
	stream.stop(); stream.destroy();
	monoBuffer.destroy(); stereoBuffer.destroy(); streamBuffer.destroy();
})

// a one-shot paused part way goes on from there as it is played again, not from its start (the emitter pauses what is out of range, and plays it
// again as it comes back): its channel begins that far into it (its start address, SA), and it ends that much sooner
TEST(AICA_APausedSoundGoesOnWhereItWas, {
	constexpr uint32_t RATE = 22050;
	const auto mono = tone( RATE, RATE, 440.0f, 1 ); // (a second)
	ext::al::Buffer buffer;
	buffer.initialize();
	buffer.buffer( AL_FORMAT_MONO16, mono.data(), (ALsizei) ( mono.size() * sizeof( int16_t ) ), RATE );
	ext::al::Source source;
	source.initialize();
	source.set( AL_SOURCE_RELATIVE, (ALint) 1 );
	source.set( AL_BUFFER, (ALint) buffer.getIndex() );
	const auto startOf = []( int channel ) { const uint32_t at = 0xa0700000u + (uint32_t) channel * 0x80u; return ( ( g2_read_32( at ) & 0x7fu ) << 16 ) | ( g2_read_32( at + 4 ) & 0xffffu ); };
	source.play();
	settle();
	EXPECT_TRUE( source.channel() >= 0 );
	const uint32_t began = source.channel() >= 0 ? startOf( source.channel() ) : 0;
	thd_sleep( 420 ); // (half a second in all)
	source.pause();
	thd_sleep( 300 );
	source.play();
	settle();
	EXPECT_TRUE( source.channel() >= 0 );
	if ( source.channel() >= 0 ) {
		const uint32_t into = ( startOf( source.channel() ) - began ) / 2; // (samples)
		EXPECT_TRUE( into > RATE / 3 && into < RATE * 2 / 3 );
	}
	// (what is left of it, about half a second)
	thd_sleep( 300 );
	EXPECT_TRUE( source.playing() );
	thd_sleep( 400 );
	EXPECT_FALSE( source.playing() );
	source.stop(); source.destroy();
	buffer.destroy();
})
#endif
