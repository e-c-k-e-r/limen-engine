#include <limen/utils/audio/audio.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/tests/tests.h>
#include <cmath>
#include <filesystem>
#include <type_traits>
#include <utility>

TEST(Audio_HandlesAreMoveOnly, {
	static_assert( !std::is_copy_constructible_v<limen::audio::Clip> );
	static_assert( !std::is_copy_constructible_v<limen::audio::Source> );
	static_assert( std::is_move_constructible_v<limen::audio::Clip> );
	static_assert( std::is_move_constructible_v<limen::audio::Source> );
	limen::audio::Clip clip;
	clip.filename = "moved";
	limen::audio::Clip moved = std::move( clip );
	EXPECT_EQ( moved.filename, limen::stl::string( "moved" ) );
	EXPECT_TRUE( clip.filename.empty() );
	limen::audio::Source source;
	limen::audio::Source movedSource = std::move( source );
	EXPECT_TRUE( movedSource.clip == NULL );
})

#if LIMEN_USE_ADP && LIMEN_USE_ADP_ENCODER
// a sound's loop goes into what the Dreamcast reads of it (.adp) and comes back out, begun where a byte does; one without a loop has none
TEST_WHEN(Audio_ALoopIsKeptThroughADPCM, limen::unit_test::writable(), {
	const limen::stl::string folder = "user://tmp/audio_test/";
	EXPECT_TRUE( limen::vfs::mkdir( folder ) );
	pod::PCM pcm;
	pcm.sampleRate = 22050; pcm.channels = 1;
	pcm.samples.resize( 4000 );
	for ( size_t i = 0; i < pcm.samples.size(); ++i ) pcm.samples[i] = (int16_t) ( std::sin( i * 0.05f ) * 8000.0f );
	pcm.loop.has = true; pcm.loop.start = 1001; pcm.loop.end = 3900;
	auto encoded = limen::audio::encode( "adp", pcm );
	EXPECT_TRUE( !encoded.empty() );
	EXPECT_TRUE( limen::io::write( folder + "looped.adp", encoded.data(), encoded.size() ) == encoded.size() );
	pod::PCM back;
	EXPECT_TRUE( limen::audio::decode( folder + "looped.adp", back ) );
	EXPECT_TRUE( back.loop.has );
	EXPECT_EQ( back.loop.start, (uint32_t) 1000 ); // (where a byte begins: two samples a byte)
	EXPECT_EQ( back.loop.end, (uint32_t) 3900 );
	EXPECT_EQ( back.samples.size(), pcm.samples.size() ); // (the loop is not read as sound)
	pcm.loop.has = false;
	auto plain = limen::audio::encode( "adp", pcm );
	EXPECT_TRUE( limen::io::write( folder + "plain.adp", plain.data(), plain.size() ) == plain.size() );
	pod::PCM none;
	EXPECT_TRUE( limen::audio::decode( folder + "plain.adp", none ) );
	EXPECT_FALSE( none.loop.has );
	std::filesystem::remove_all( limen::vfs::resolveBase( folder ).c_str() );
})
#endif

#if LIMEN_USE_PCM && LIMEN_USE_OPENAL
// a paused source (its listener gone far off) given a new clip plays the new one, not its old one resumed (a hybrid's next line, SS2);
// a live device only (LIMEN_HEADLESS_AUDIO=1 ALSOFT_DRIVERS=null)
TEST_WHEN(Audio_APausedSourceTakesANewClip, !limen::audio::muted && AL_ACTIVE(), {
	pod::PCM pcm;
	pcm.sampleRate = 22050; pcm.channels = 1;
	pcm.samples.resize( 22050 );
	for ( size_t i = 0; i < pcm.samples.size(); ++i ) pcm.samples[i] = (int16_t) ( std::sin( i * 0.05f ) * 8000.0f );
	limen::audio::Clip first, second;
	first.streamed = second.streamed = false;
	EXPECT_TRUE( limen::audio::load( first, pcm ) );
	EXPECT_TRUE( limen::audio::load( second, pcm ) );
	limen::audio::Source source;
	limen::audio::initialize( source );
	limen::audio::bind( source, &first );
	limen::audio::play( source );
	limen::audio::pause( source );
	EXPECT_TRUE( limen::audio::paused( source ) );
	alGetError();
	limen::audio::bind( source, &second );
	EXPECT_EQ( alGetError(), (ALenum) AL_NO_ERROR );
	ALint buffer = 0;
	source.alSource.get( AL_BUFFER, buffer );
	EXPECT_EQ( buffer, (ALint) second.alBuffer.getIndex( 0 ) );
	limen::audio::play( source );
	EXPECT_TRUE( source.alSource.playing() );
	limen::audio::destroy( source );
})
#endif
