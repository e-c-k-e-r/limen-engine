#include <limen/utils/audio/audio.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/math/physics.h>

#if LIMEN_USE_OPENAL
	#include <limen/ext/openal/openal.h>
#endif
#if LIMEN_USE_AICA
	#include <limen/ext/aica/aica.h>
#endif

#include <limen/ext/audio/vorbis.h>
#include <limen/ext/audio/wav.h>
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
#if !LIMEN_ENV_DREAMCAST
	  alFilter( other.alFilter ),
#endif
	  streamBuffers( std::move( other.streamBuffers ) ), clip( other.clip ), transform( other.transform ),
	  info{ other.info.timer, other.info.elapsed, std::move( other.info.pending ) }, settings( other.settings ), streamState( other.streamState ) {
	other.alSource = ext::al::Source{};
#if !LIMEN_ENV_DREAMCAST
	other.alFilter = ext::al::Filter{};
#endif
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
#if !LIMEN_ENV_DREAMCAST
	alFilter = other.alFilter;
#endif
	streamBuffers = std::move( other.streamBuffers );
	clip = other.clip;
	transform = other.transform;
	info.timer = other.info.timer;
	info.elapsed = other.info.elapsed;
	info.pending = std::move( other.info.pending );
	settings = other.settings;
	streamState = other.streamState;
	other.alSource = ext::al::Source{};
#if !LIMEN_ENV_DREAMCAST
	other.alFilter = ext::al::Filter{};
#endif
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

void limen::audio::initialize( limen::audio::Clip& clip, uint8_t buffers ) {
	clip.alBuffer.initialize( buffers );
}
void limen::audio::initialize( limen::audio::Source& source ) {
	source.alSource.initialize();
	source.alSource.set( AL_PITCH, 1.0f );
	source.alSource.set( AL_GAIN, 1.0f );

#if LIMEN_USE_AICA
	source.settings.buffers = 1;
#endif
#if !LIMEN_ENV_DREAMCAST
	source.alFilter.initialize();
#endif
}

bool limen::audio::load( limen::audio::Clip& clip, const limen::stl::string& filename ) {
	if ( limen::audio::muted ) return false;

	limen::audio::destroy( clip );
	clip.filename = limen::io::resolveURI( filename );
	clip.extension = limen::io::extension( clip.filename );

	if ( !clip.streamed ) limen::audio::initialize( clip, 1 );

	LIMEN_AUDIO_DISPATCH( clip.extension, ogg, load, clip );
	LIMEN_AUDIO_DISPATCH( clip.extension, wav, load, clip );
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

	if ( !clip->streamed ) {
		source.alSource.set( AL_BUFFER, (ALint)clip->alBuffer.getIndex(0) );
	} else {
		source.streamState.consumed = 0;

		LIMEN_AUDIO_DISPATCH( clip->extension, ogg, open, source );
		LIMEN_AUDIO_DISPATCH( clip->extension, wav, open, source );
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
#if !LIMEN_ENV_DREAMCAST
	source.alFilter.destroy();
#endif
}

bool limen::audio::decode( const limen::stl::string& filename, pod::PCM& pcm ) {
	bool success = false;
	auto extension = limen::io::extension( filename );
	LIMEN_AUDIO_DISPATCH_SET( extension, adp, success, decode, filename, pcm );
	LIMEN_AUDIO_DISPATCH_SET( extension, ogg, success, decode, filename, pcm );
	LIMEN_AUDIO_DISPATCH_SET( extension, wav, success, decode, filename, pcm );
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
void limen::audio::rolloff( limen::audio::Source& source, float v ) {
	source.alSource.set( AL_ROLLOFF_FACTOR, v );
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

void limen::audio::spatial( limen::audio::Source& source, bool s ) {
	if ( (source.settings.spatial = s) ) {
		source.alSource.set( AL_SOURCE_RELATIVE, AL_FALSE );
	} else {
		source.alSource.set( AL_SOURCE_RELATIVE, AL_TRUE );
		source.alSource.set( AL_POSITION, 0.0f, 0.0f, 0.0f );
	}
}

//
float limen::audio::distance( const pod::Vector3f& position ) {
	return limen::vector::distance( ::listener.position, position );
}

float limen::audio::occlusion( const pod::Vector3f& position ) {
	return limen::physics::occlusion( ::listener.position, position );
}

void limen::audio::occlude( limen::audio::Source& source, float factor ) {
#if LIMEN_ENV_DREAMCAST
	limen::audio::gain( source, factor );
#else
	if ( factor >= 0.99f ) {
		source.alSource.set( AL_DIRECT_FILTER, AL_FILTER_NULL );
	} else {
		ALuint filterId = source.alFilter.getIndex();

		AL_CHECK_RESULT(alFilterf( filterId, AL_LOWPASS_GAINHF, factor ));
		AL_CHECK_RESULT(alFilterf( filterId, AL_LOWPASS_GAIN, 0.8f ));

		source.alSource.set( AL_DIRECT_FILTER, (ALint)filterId );
	}
#endif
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