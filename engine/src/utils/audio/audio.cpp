#include <limen/utils/audio/audio.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/math/physics.h>

#if LIMEN_USE_OPENAL
	#include <limen/ext/openal/openal.h>
	#if __has_include(<AL/alext.h>)
		#include <AL/alext.h>
	#endif
	#if __has_include(<AL/efx.h>)
		#include <AL/efx.h>
	#endif
#endif
#if LIMEN_USE_AICA
	#include <limen/ext/aica/aica.h>
#endif

#include <limen/ext/audio/vorbis.h>
#include <limen/ext/audio/wav.h>
#include <limen/ext/audio/mp3.h>
#include <limen/ext/audio/pcm.h>
#include <limen/ext/audio/adp.h>

#include <utility>

limen::audio::Clip::~Clip() { limen::audio::destroy( *this ); }
limen::audio::Clip::Clip( limen::audio::Clip&& other ) noexcept
	: filename( std::move( other.filename ) ), extension( std::move( other.extension ) ), alBuffer( std::move( other.alBuffer ) ), info( other.info ), streamed( other.streamed ), stream( other.stream ) {
	other.alBuffer = ext::al::Buffer{};
	other.info = {};
	other.streamed = false;
	other.stream.buffer = NULL;
}
limen::audio::Clip& limen::audio::Clip::operator=( limen::audio::Clip&& other ) noexcept {
	if ( this == &other ) return *this;
	limen::audio::destroy( *this );
	filename = std::move( other.filename );
	extension = std::move( other.extension );
	alBuffer = std::move( other.alBuffer );
	info = other.info;
	streamed = other.streamed;
	stream = other.stream;
	other.alBuffer = ext::al::Buffer{};
	other.info = {};
	other.streamed = false;
	other.stream.buffer = NULL;
	return *this;
}

limen::audio::Source::~Source() { limen::audio::destroy( *this ); }
limen::audio::Source::Source( limen::audio::Source&& other ) noexcept
	: alSource( other.alSource ),
	  alFilter( other.alFilter ),
	  streamBuffers( std::move( other.streamBuffers ) ), clip( other.clip ), transform( other.transform ),
	  info{ other.info.timer, other.info.elapsed, std::move( other.info.pending ) }, settings( other.settings ), level( std::move( other.level ) ), streamState( other.streamState ) {
	other.alSource = ext::al::Source{};
	other.alFilter = ext::al::Filter{};
	other.streamBuffers = ext::al::Buffer{};
	other.clip = nullptr;
	other.info.timer.stop();
	other.info.timer.reset();
	other.info.elapsed = 0;
	other.info.pending.clear();
	other.streamState.context = nullptr;
	other.streamState.handle = nullptr;
	other.streamState.consumed = 0;
	other.streamState.bitStream = 0;
}
limen::audio::Source& limen::audio::Source::operator=( limen::audio::Source&& other ) noexcept {
	if ( this == &other ) return *this;
	limen::audio::destroy( *this );
	alSource = other.alSource;
	alFilter = other.alFilter;
	streamBuffers = std::move( other.streamBuffers );
	clip = other.clip;
	transform = other.transform;
	info.timer = other.info.timer;
	info.elapsed = other.info.elapsed;
	info.pending = std::move( other.info.pending );
	settings = other.settings;
	level = std::move( other.level );
	streamState = other.streamState;
	other.alSource = ext::al::Source{};
	other.alFilter = ext::al::Filter{};
	other.streamBuffers = ext::al::Buffer{};
	other.clip = nullptr;
	other.info.timer.stop();
	other.info.timer.reset();
	other.info.elapsed = 0;
	other.info.pending.clear();
	other.streamState.context = nullptr;
	other.streamState.handle = nullptr;
	other.streamState.consumed = 0;
	other.streamState.bitStream = 0;
	return *this;
}

bool limen::audio::muted = false;

namespace {
	ext::al::Filter occlusionFilter;
	pod::Transform<> listener;
}

bool limen::audio::asyncUpdate = false;
bool limen::audio::streamsByDefault = true;
uint8_t limen::audio::buffers = 4;
size_t limen::audio::bufferSize = 1024 * 16;

#if LIMEN_AUDIO_MAPPED_VOLUMES
	limen::stl::unordered_map<limen::stl::string, float> limen::audio::volumes;
#else
	float limen::audio::volumes::bgm = 1.0f;
	float limen::audio::volumes::sfx = 1.0f;
	float limen::audio::volumes::voice = 1.0f;
#endif

float limen::audio::volumeOf( const limen::stl::string& mix ) {
#if LIMEN_AUDIO_MAPPED_VOLUMES
	const auto found = limen::audio::volumes.find( mix );
	return found != limen::audio::volumes.end() ? found->second : 1.0f;
#else
	if ( mix == "bgm" ) return limen::audio::volumes::bgm;
	if ( mix == "sfx" ) return limen::audio::volumes::sfx;
	if ( mix == "voice" ) return limen::audio::volumes::voice;
	return 1.0f;
#endif
}
void limen::audio::level( limen::audio::Source& source, const limen::stl::string& mix, float share ) {
	source.level.mix = mix;
	source.level.share = share;
	limen::audio::gain( source, ( mix.empty() ? 1.0f : limen::audio::volumeOf( mix ) ) * share );
}
void limen::audio::initialize( limen::audio::Clip& clip, uint8_t buffers ) {
	clip.alBuffer.initialize( buffers );
}
void limen::audio::initialize( limen::audio::Source& source ) {
	source.alSource.initialize();
	source.alSource.set( AL_PITCH, 1.0f );
	source.alSource.set( AL_GAIN, 1.0f );
	limen::audio::rolloff( source, 1.0f ); // (the reverb's send falls off with it)
	limen::audio::spatial( source, source.settings.spatial ); // (OpenAL's own default is a place, the world's origin, which nothing moves)

#if LIMEN_USE_AICA
	source.settings.buffers = 1;
#endif
	source.alFilter.initialize();
}

bool limen::audio::load( limen::audio::Clip& clip, const limen::stl::string& filename ) {
	if ( limen::audio::muted ) return false;

	limen::audio::destroy( clip );
	clip.filename = limen::io::resolveURI( filename );
	clip.extension = limen::io::extension( clip.filename );

	if ( !clip.streamed ) limen::audio::initialize( clip, 1 );

	LIMEN_AUDIO_DISPATCH( clip.extension, ogg, load, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, wav, load, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, mp3, load, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, adp, load, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, pcm, load, clip );

	return true;
}

bool limen::audio::load( limen::audio::Clip& clip, const pod::PCM& pcm ) {
	if ( limen::audio::muted ) return false;
#if LIMEN_USE_PCM
	limen::audio::destroy( clip );
	clip.filename = "";
	clip.extension = "pcm";
	if ( !clip.streamed ) limen::audio::initialize( clip, 1 );
	ext::pcm::load( clip, pcm );
	return true;
#else
	return false;
#endif
}

void limen::audio::bind( limen::audio::Source& source, limen::audio::Clip* clip ) {
	source.info.elapsed = 0.0f;
	source.info.timer.stop();
	source.info.timer.reset();

	source.clip = clip;
	if ( !clip ) return;
	// muted: clips never load (no AL buffers exist), so there is nothing to attach or open
	if ( limen::audio::muted ) return;
	// what it held let go first: a paused source (its listener gone far off) refuses a buffer, and played it would resume its old clip
	if ( source.alSource.getIndex() ) { source.alSource.stop(); source.alSource.set( AL_BUFFER, (ALint) 0 ); }

	if ( !clip->streamed ) {
		source.alSource.set( AL_BUFFER, (ALint)clip->alBuffer.getIndex(0) );
	} else {
		source.streamState.consumed = 0;

		LIMEN_AUDIO_DISPATCH( clip->extension, ogg, open, source );
		LIMEN_AUDIO_DISPATCH( clip->extension, wav, open, source );
		LIMEN_AUDIO_DISPATCH( clip->extension, mp3, open, source );
		LIMEN_AUDIO_DISPATCH( clip->extension, adp, open, source );
		LIMEN_AUDIO_DISPATCH( clip->extension, pcm, open, source );
	}
}

void limen::audio::queue( limen::audio::Source& source, const limen::stl::string& filename ) {
	source.info.pending.emplace_back( filename );
}

void limen::audio::play( limen::audio::Source& source ) {
	if ( !source.alSource.playing() ) {
		source.info.elapsed += source.info.timer.elapsed().asDouble();
		source.info.timer.start();
	}
	source.alSource.play();
}

void limen::audio::stop( limen::audio::Source& source ) {
	source.alSource.stop();
	source.info.timer.stop();
	if ( source.clip && source.clip->streamed ) {
		// to-do: reset stream cursor
	}
}

void limen::audio::pause( limen::audio::Source& source ) {
	source.alSource.pause();
	source.info.timer.stop();
}

bool limen::audio::paused( const limen::audio::Source& source ) {
	int state = 0;
	source.alSource.get( AL_SOURCE_STATE, state );
	return state == AL_PAUSED;
}

void limen::audio::update( limen::audio::Source& source ) {
	if ( limen::audio::muted ) return;
	if ( !source.clip || !source.clip->streamed ) return;

	auto update = [&]{
		LIMEN_AUDIO_DISPATCH( source.clip->extension, ogg, update, source );
		LIMEN_AUDIO_DISPATCH( source.clip->extension, wav, update, source );
		LIMEN_AUDIO_DISPATCH( source.clip->extension, mp3, update, source );
		LIMEN_AUDIO_DISPATCH( source.clip->extension, adp, update, source );
		LIMEN_AUDIO_DISPATCH( source.clip->extension, pcm, update, source );
	};

	if ( limen::audio::asyncUpdate ) limen::thread::queue( limen::thread::fetchWorker(), update );
	else update();
}

void limen::audio::update( limen::audio::Source& source, const pod::Vector3f& position, const pod::Quaternion<>& orientation ) {
	if ( source.settings.spatial ) {
		limen::audio::position( source, position );
		limen::audio::orientation( source, orientation );
	}
	limen::audio::update( source );
}

void limen::audio::destroy( limen::audio::Source& source ) {
	// no live source: nothing to stop or detach; still let go of any stream state
	if ( source.alSource.getIndex() ) {
		limen::audio::stop( source );
		source.alSource.set( AL_BUFFER, 0 );

		if ( !limen::audio::muted && source.clip && source.clip->streamed ) {
			LIMEN_AUDIO_DISPATCH( source.clip->extension, ogg, close, source );
			LIMEN_AUDIO_DISPATCH( source.clip->extension, wav, close, source );
			LIMEN_AUDIO_DISPATCH( source.clip->extension, mp3, close, source );
			LIMEN_AUDIO_DISPATCH( source.clip->extension, adp, close, source );
			LIMEN_AUDIO_DISPATCH( source.clip->extension, pcm, close, source );
		}

		source.alSource.destroy();
	}
	source.clip = nullptr;
	source.streamBuffers.destroy();
	source.streamState.context = nullptr;
	source.streamState.handle = nullptr;
	source.streamState.consumed = 0;
	source.streamState.bitStream = 0;
	source.alFilter.destroy();
}

bool limen::audio::decode( const limen::stl::string& filename, pod::PCM& pcm ) {
	bool success = false;
	auto extension = limen::io::extension( filename );
	LIMEN_AUDIO_DISPATCH_SET( extension, adp, success, decode, filename, pcm );
	LIMEN_AUDIO_DISPATCH_SET( extension, ogg, success, decode, filename, pcm );
	LIMEN_AUDIO_DISPATCH_SET( extension, wav, success, decode, filename, pcm );
	LIMEN_AUDIO_DISPATCH_SET( extension, mp3, success, decode, filename, pcm );
	return success;
}

limen::stl::vector<uint8_t> limen::audio::encode( const limen::stl::string& extension, pod::PCM& pcm ) {
	limen::stl::vector<uint8_t> buffer;
#if LIMEN_USE_AUDIO_ENCODER
	LIMEN_AUDIO_DISPATCH_SET( extension, adp, buffer, encode, pcm );
	LIMEN_AUDIO_DISPATCH_SET( extension, ogg, buffer, encode, pcm );
	LIMEN_AUDIO_DISPATCH_SET( extension, wav, buffer, encode, pcm );
#endif
	return buffer;
}

void limen::audio::destroy( limen::audio::Clip& clip ) {
	clip.alBuffer.destroy();
	LIMEN_AUDIO_DISPATCH( clip.extension, ogg, close, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, wav, close, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, adp, close, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, pcm, close, clip );
}

void limen::audio::listener( const pod::Transform<>& transform ) {
	if ( limen::audio::muted ) return;
	::listener = transform;
	auto axes = limen::transform::axes( transform );
	axes.forward *= -1;
	float o[6] = { axes.forward.x, axes.forward.y, axes.forward.z, axes.up.x, axes.up.y, axes.up.z };
	
	ext::al::Listener::set( AL_POSITION, transform.position.x, transform.position.y, transform.position.z );
	ext::al::Listener::set( AL_VELOCITY, 0.0f, 0.0f, 0.0f );
	ext::al::Listener::set( AL_ORIENTATION, &o[0] );
}

void limen::audio::loop( limen::audio::Source& source, bool state ) {
	source.settings.loop = state;
	if ( source.clip && !source.clip->streamed ) {
		source.alSource.set( AL_LOOPING, state ? AL_TRUE : AL_FALSE );
	}
}

void limen::audio::position( limen::audio::Source& source, const pod::Vector3f& v ) {
	source.transform.position = v;
	source.alSource.set( AL_POSITION, v[0], v[1], v[2] );
}

void limen::audio::orientation( limen::audio::Source& source, const pod::Quaternion<>& q ) {
	source.transform.orientation = q;
}

float limen::audio::time( limen::audio::Source& source ) {
	return source.info.elapsed + source.info.timer.elapsed().asDouble();
}
float limen::audio::time( const limen::audio::Source& source ) {
	return source.info.elapsed + source.info.timer.elapsed().asDouble();
}
void limen::audio::time( limen::audio::Source& source, float v ) {
	source.alSource.set( AL_SEC_OFFSET, v ); 
}
float limen::audio::pitch( const limen::audio::Source& source ) {
	float v;
	source.alSource.get( AL_PITCH, v );
	return v;
}
void limen::audio::pitch( limen::audio::Source& source, float v ) {
	source.alSource.set( AL_PITCH, v );
}
float limen::audio::gain( const limen::audio::Source& source ) {
	float v;
	source.alSource.get( AL_GAIN, v );
	return v;
}
void limen::audio::gain( limen::audio::Source& source, float v ) {
	source.alSource.set( AL_GAIN, v );
}
float limen::audio::rolloff( const limen::audio::Source& source ) {
	float v;
	source.alSource.get( AL_ROLLOFF_FACTOR, v );
	return v;
}
// what it sends to its emitter's reverb falls off as it does (EFX's room rolloff is none by default: the reverb of a sound far off as loud as near)
void limen::audio::rolloff( limen::audio::Source& source, float v ) {
	source.alSource.set( AL_ROLLOFF_FACTOR, v );
#if defined(AL_ROOM_ROLLOFF_FACTOR)
	source.alSource.set( AL_ROOM_ROLLOFF_FACTOR, v );
#endif
}
float limen::audio::maxDistance( const limen::audio::Source& source ) {
	float v;
	source.alSource.get( AL_MAX_DISTANCE, v );
	return v;
}
void limen::audio::maxDistance( limen::audio::Source& source, float v ) {
	source.alSource.set( AL_MAX_DISTANCE, v );
}

float limen::audio::referenceDistance( const limen::audio::Source& source ) {
	float v;
	source.alSource.get( AL_REFERENCE_DISTANCE, v );
	return v;
}
void limen::audio::referenceDistance( limen::audio::Source& source, float v ) {
	source.alSource.set( AL_REFERENCE_DISTANCE, v );
}

namespace {
	// a wave of more than one channel heard where it is and less as it is further, as a mono one is (OpenAL Soft plays one as it is, everywhere
	// alike, unless told; Source attenuates its stereo waves as its mono ones); not spatial: as it is
	void spatialize( limen::audio::Source& source, bool on ) {
	#if LIMEN_USE_OPENAL && defined(AL_SOURCE_SPATIALIZE_SOFT)
		static int8_t supported = -1;
		if ( supported < 0 && alcGetCurrentContext() ) supported = alIsExtensionPresent( "AL_SOFT_source_spatialize" ) == AL_TRUE;
		if ( supported > 0 ) source.alSource.set( AL_SOURCE_SPATIALIZE_SOFT, (ALint) ( on ? AL_TRUE : AL_AUTO_SOFT ) );
	#endif
	}
}
void limen::audio::spatial( limen::audio::Source& source, bool s ) {
	if ( (source.settings.spatial = s) ) {
		source.alSource.set( AL_SOURCE_RELATIVE, AL_FALSE );
	} else {
		source.alSource.set( AL_SOURCE_RELATIVE, AL_TRUE );
		source.alSource.set( AL_POSITION, 0.0f, 0.0f, 0.0f );
	}
	::spatialize( source, s );
}

//
float limen::audio::distance( const pod::Vector3f& position ) {
	return limen::vector::distance( ::listener.position, position );
}

float limen::audio::occlusion( const pod::Vector3f& position ) {
	return limen::physics::occlusion( ::listener.position, position );
}

// heard through what is between it and the listener: a low-pass, its highs cut by `factor`, the whole a little quieter; none at 0.99 or more. Its own
// gain is left as it is (the Dreamcast's AICA takes the filter's gains as a volume over it: aica.cpp)
void limen::audio::occlude( limen::audio::Source& source, float factor ) {
	if ( factor >= 0.99f ) {
		source.alSource.set( AL_DIRECT_FILTER, (ALint) AL_FILTER_NULL );
		return;
	}
	source.alFilter.set( AL_LOWPASS_GAINHF, factor );
	source.alFilter.set( AL_LOWPASS_GAIN, 0.8f );
	source.alSource.set( AL_DIRECT_FILTER, (ALint) source.alFilter.getIndex() );
}

void limen::audio::acoustics( const pod::Vector3f& position, const pod::Quaternion<>& orientation, float& energy, float& distance, int& bounces ) {
#if !LIMEN_ENV_DREAMCAST
	static limen::stl::vector<pod::Vector3f> sphere = limen::math::fibonacciSphere( 32 );
	for ( const auto& dir : sphere ) {
		auto bounce = limen::physics::acousticReflection( position, dir, ::listener.position, 50.0f );
		if ( bounce.valid ) {
			energy += bounce.retainedEnergy;
			distance += bounce.totalDistance;
			bounces++;
		}
	}
#endif
}