#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/utils/serialize/serializer.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/math/transform.h>
#include <uf/engine/asset/asset.h>

#include <mutex>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>
#include <uf/ext/lua/payload.h>

UF_BEHAVIOR_REGISTER_CPP(ext::AudioEmitterBehavior)
// TICK IS NOW TRUE!
UF_BEHAVIOR_TRAITS_CPP(ext::AudioEmitterBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this ((uf::Object*) &self)

namespace {
	void tracked( ext::AudioEmitterBehavior::Metadata& );
	struct Spoken { pod::AudioClip clip; };
	// hooks dispatch by payload size: an Emit must differ from JSON and from a waveform
	static_assert( sizeof( ext::AudioEmitterBehavior::Emit ) != sizeof( ext::json::Value ) && sizeof( ext::AudioEmitterBehavior::Emit ) != sizeof( pod::PCM ) );

	// play an emit; unset fields come from the emitter's `audio`
	void emitted( ext::AudioEmitterBehavior::Metadata& metadata, uf::SoundEmitter& emitter, ext::AudioEmitterBehavior::Emit emit ) {
		using uf::property::isUnset;
		using uf::property::Toggle;
		const auto& audio = metadata.audio;
		const auto number = []( float& into, float from ) { if ( isUnset( into ) ) into = from; };
		const auto toggle = []( int8_t& into, Toggle from ) { if ( into < 0 && from != Toggle::AUTO ) into = from == Toggle::ON; };
		if ( isUnset( emit.volume.value ) && emit.volume.mix.empty() ) emit.volume = audio.volume;
		number( emit.pitch, audio.pitch );
		if ( isUnset( emit.gain ) ) emit.gain = audio.gain;
		number( emit.rolloffFactor, audio.rolloffFactor );
		number( emit.maxDistance, audio.maxDistance );
		number( emit.referenceDistance, audio.referenceDistance );
		toggle( emit.loop, audio.loop );
		toggle( emit.spatial, audio.spatial );
		if ( emit.unique < 0 ) emit.unique = audio.unique;
		if ( emit.streamed < 0 ) emit.streamed = audio.streamed;

		uf::stl::string filename = emit.filename;
		if ( !uf::asset::has( filename ) ) {
			auto payload = uf::asset::resolveToPayload(filename, "");
			payload.type = uf::asset::Type::AUDIO;
			payload.metadata["streamed"] = false; // emit.streamed
			filename = uf::asset::load( payload );
		}
		if ( filename.empty() ) return;

		pod::AudioClip* clip = &uf::asset::get<pod::AudioClip>( filename );
		pod::AudioSource& source = emitter.emit( filename, clip, emit.unique > 0 );

		if ( !isUnset( emit.pitch ) ) uf::audio::pitch( source, emit.pitch );
		if ( !isUnset( emit.rolloffFactor ) ) uf::audio::rolloff( source, emit.rolloffFactor );
		if ( !isUnset( emit.maxDistance ) ) uf::audio::maxDistance( source, emit.maxDistance );
		if ( !isUnset( emit.referenceDistance ) ) uf::audio::referenceDistance( source, emit.referenceDistance );
		if ( emit.spatial >= 0 ) uf::audio::spatial( source, emit.spatial > 0 );
		if ( emit.loop >= 0 ) uf::audio::loop( source, emit.loop > 0 ); // explicitly set it
		else if ( emit.wantsLoop >= 0 ) uf::audio::loop( source, emit.wantsLoop > 0 && clip && clip->info.loop.has ); // requests looping, but only if the audio file has it (for Valve-sourced WAVs)

		float volume = 1.0f;
		if ( !isUnset( emit.volume.value ) ) volume = emit.volume.value;
		else if ( !emit.volume.mix.empty() ) {
			const auto& key = emit.volume.mix;
		#if UF_AUDIO_MAPPED_VOLUMES
			if ( uf::audio::volumes.count(key) > 0 ) volume = uf::audio::volumes.at(key);
		#else
			if ( key == "bgm" ) volume = uf::audio::volumes::bgm;
			else if ( key == "sfx" ) volume = uf::audio::volumes::sfx;
			else if ( key == "voice" ) volume = uf::audio::volumes::voice;
		#endif
		}
		uf::audio::gain( source, volume * ( isUnset( emit.gain ) ? 1.0f : emit.gain ) );
		uf::audio::play( source );
	}
}

void ext::AudioEmitterBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::AudioEmitterBehavior::Metadata>();
	auto& emitter = this->getComponent<uf::SoundEmitter>();

	uf::description::load( self, metadata );

	metadata.loaded();

	this->addHook( "sound:Stop.%UID%", [&]( ext::AudioEmitterBehavior::Stop& stop ){
		this->wake();
		auto& pools = emitter.get();
		if ( pools.count( stop.filename ) > 0 ) {
			for ( auto& source : pools[stop.filename] ) uf::audio::stop( source );
		}
	});

	// a waveform from memory (speech): one at a time, a new one cuts the last
	this->addHook( "sound:Emit.%UID%", [&]( pod::PCM& waveform ){
		this->wake();
		auto& spoken = this->getComponent<Spoken>();
		if ( emitter.has( "pcm" ) ) { auto& last = emitter.get( "pcm" ); uf::audio::stop( last ); last.alSource.set( AL_BUFFER, (ALint) 0 ); }
		if ( !uf::audio::load( spoken.clip, waveform ) ) return;
		pod::AudioSource& source = emitter.emit( "pcm", &spoken.clip, true );
		uf::audio::spatial( source, metadata.audio.spatial != uf::property::Toggle::OFF );
	#if UF_AUDIO_MAPPED_VOLUMES
		const float volume = uf::audio::volumes.count( "voice" ) > 0 ? uf::audio::volumes.at( "voice" ) : 1.0f;
	#else
		const float volume = uf::audio::volumes::voice;
	#endif
		uf::audio::gain( source, volume * metadata.audio.gain );
		uf::audio::play( source );
	});

	// a sound by file: from a script as an Emit, ext/lua/payload.h, or as JSON
	this->addHook( "sound:Emit.%UID%", [&]( ext::AudioEmitterBehavior::Emit& emit ){
		this->wake();
		::emitted( metadata, emitter, emit );
	});
	this->addHook( "sound:Emit.%UID%", [&]( ext::json::Value& json ){
		this->wake();
		ext::AudioEmitterBehavior::Emit emit;
		uf::property::load( ext::AudioEmitterBehavior::Emit::properties(), &emit, json );
		::emitted( metadata, emitter, emit );
	});

	this->addHook( "sound:QueueTrack.%UID%", [&](ext::json::Value& payload){
		this->wake();
		uf::stl::string filename = payload["filename"].as<uf::stl::string>();
		int layer = payload["layer"].as<int>(1);
		uf::stl::string channelName = FMT_FORMAT("managed_bgm_channel_{}", layer);

		if ( emitter.has( channelName ) ) {
			auto& source = emitter.get(channelName);
			uf::audio::queue( source, filename );
		}
	});

	this->addHook( "sound:PlayTrack.%UID%", [&](ext::json::Value& payload){
		this->wake();
		auto filename = payload["filename"].as<uf::stl::string>();

		if ( filename == "" && !metadata.tracks.empty() ) {
			filename = uf::stl::random_it( metadata.tracks.begin(), metadata.tracks.end() )->first;
		}

		if ( metadata.tracks.count( filename ) == 0 && filename != "" ) {
			metadata.tracks[filename] = {};
			metadata.tracks[filename].filename = filename;
		}

		auto& track = metadata.tracks[filename];
		if ( track.intro != "" ) filename = track.intro;
		track.epsilon = metadata.audio.epsilon;

		auto pload = this->resolveToPayload( filename );
		pload.metadata["layer"] = payload["layer"];
		pload.metadata["streamed"] = payload["streamed"].as<bool>(true);

		if ( payload["loop"].is<bool>() ) pload.metadata["loop"] = payload["loop"];
		if ( payload["notify"].is<bool>() ) pload.metadata["notify"] = payload["notify"];

		this->callHook( "asset:QueueLoad.%UID%", pload );
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		this->wake();
		if ( !uf::asset::isExpected( payload, uf::asset::Type::AUDIO ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );

		if ( metadata.tracks.count(payload.uri) > 0 || metadata.tracks.count(metadata.current) > 0 ) {
			auto& track = metadata.tracks[payload.uri];
			pod::AudioClip* clip = &uf::asset::get<pod::AudioClip>( payload.filename );
			int layer = payload.metadata["layer"].as<int>(1);
			uf::stl::string channelName = FMT_FORMAT("managed_bgm_channel_{}", layer);

			if ( emitter.has( channelName ) ) {
				uf::audio::stop( emitter.get( channelName ) );
			}
			pod::AudioSource& source = emitter.emit( channelName, clip, true );

		#if UF_AUDIO_MAPPED_VOLUMES
			auto volume = uf::audio::volumes.count("bgm") > 0 ? uf::audio::volumes.at("bgm") : 1.0f;
		#else
			auto volume = uf::audio::volumes::bgm;
		#endif

			bool shouldLoop = payload.metadata["loop"].as<bool>(payload.uri != track.intro);
			uf::audio::gain(source, track.fade.x > 0 ? 0 : volume);
			uf::audio::loop(source, shouldLoop);
			uf::audio::play(source);

			metadata.current = payload.uri;
			track.active = true;
		} else {
			ext::json::Value json; // unset fields come from its `audio`
			json["filename"] = payload.filename;
			this->lazyCallHook("sound:Emit.%UID%", json);
		}
	});

	if ( !metadata.tracks.empty() || metadata.current != "" ) {
		ext::json::Value payload;
		payload["filename"] = metadata.current;
		this->queueHook( "sound:PlayTrack.%UID%", payload );
	}
}

void ext::AudioEmitterBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<ext::AudioEmitterBehavior::Metadata>();
	auto& emitter = this->getComponent<uf::SoundEmitter>();


	auto& transform = this->getComponent<pod::Transform<>>();
	float distance = uf::audio::distance( transform.position );

	bool bgmFound = false;

	for ( auto& [ name, sources ] : emitter.get() ) {
		for ( auto& source : sources ) {
			if ( name.starts_with("managed_bgm_channel") ) {
				bgmFound = true;
			#if UF_AUDIO_MAPPED_VOLUMES
				auto volume = uf::audio::volumes.count("bgm") > 0 ? uf::audio::volumes.at("bgm") : 1.0f;
			#else
				auto volume = uf::audio::volumes::bgm;
			#endif

				if ( source.clip ) {
					float current = uf::audio::time(source);
					float end = source.clip->info.duration;

					bool fileChanged = !source.clip->filename.empty() && source.clip->filename != metadata.current; // a clip without a file was never read, muted: not a change
					bool timerWrapped = (metadata.tracks.count(metadata.current) && !metadata.tracks[metadata.current].active && current < 1.0f);

					if ( fileChanged || timerWrapped ) {
						metadata.current = source.clip->filename;
						metadata.tracks[metadata.current].active = true;
					}

					if ( metadata.tracks.count( metadata.current ) > 0 ) {
						auto& track = metadata.tracks[metadata.current];

						if ( track.active ) {
							bool isIntro = metadata.current == track.intro;

							float a = volume;
							if ( track.fade.x > 0.0f && current < track.fade.x ) {
								a *= current / track.fade.x;
							} else if ( track.fade.y > 0.0f && !source.settings.loop && end - current < track.fade.y ) {
								a *= 1.0f - (end - current) / track.fade.y;
							}
							uf::audio::gain(source, a);

							bool timeReached = (current + track.epsilon >= end);
							bool stoppedPlaying = (!source.settings.loop && !source.alSource.playing());

							if ( end > 0 && (timeReached || stoppedPlaying) ) {
								track.active = false;
								if ( isIntro ) {
									auto payload = this->resolveToPayload( track.filename );
									this->callHook( "asset:QueueLoad.%UID%", payload );
								} else if ( !source.settings.loop ) {
									ext::json::Value msg;
									msg["filename"] = metadata.current;
									this->callHook("sound:TrackEnded.%UID%", msg);
								}
							}
						}
					}
				}
				continue;
			}

			if ( source.settings.spatial ) {
				float maxDist = uf::audio::maxDistance(source);
				if ( distance > maxDist * 1.1f ) {
					if ( source.alSource.playing() ) uf::audio::pause( source );
				} else {
					if ( uf::audio::paused(source) ) uf::audio::play( source );
				}
			}
		}
	}

	if ( metadata.tracks.count( metadata.current ) > 0 ) {
		auto& track = metadata.tracks[metadata.current];
		if ( track.active && !bgmFound ) {
			track.active = false;

			bool isIntro = metadata.current == track.intro;
			if ( isIntro ) {
				auto payload = this->resolveToPayload( track.filename );
				this->callHook( "asset:QueueLoad.%UID%", payload );
			} else {
				ext::json::Value msg;
				msg["filename"] = metadata.current;
				this->callHook("sound:TrackEnded.%UID%", msg);
			}
		}
	}

	// nothing playing and no track to follow: nothing to do until a handler above wakes it
	bool trackActive = metadata.tracks.count( metadata.current ) > 0 && metadata.tracks[metadata.current].active;
	if ( emitter.empty() && !trackActive ) this->sleepAt( uf::scene::SLEEP_AUDIO, token ); else this->stayAwake( uf::scene::SLEEP_AUDIO );
}

static uf::StaticInitialization AudioEmitterBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::AudioEmitterBehavior::tick, uf::scene::SLEEP_AUDIO ); } );
void ext::AudioEmitterBehavior::render( uf::Object& self ){}
void ext::AudioEmitterBehavior::destroy( uf::Object& self ){
	if ( !this->hasComponent<Spoken>() ) return;
	auto& emitter = this->getComponent<uf::SoundEmitter>();
	if ( emitter.has( "pcm" ) ) { auto& last = emitter.get( "pcm" ); uf::audio::stop( last ); last.alSource.set( AL_BUFFER, (ALint) 0 ); }
	uf::audio::destroy( this->getComponent<Spoken>().clip );
}
#undef this
const uf::property::Table& ext::AudioEmitterBehavior::Metadata::properties() {
	using Self = ext::AudioEmitterBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "audio", {
		UF_PROPERTY( audio.volume, "audio.volume", "volume: a number or a mix (sfx, bgm, voice)" ),
		UF_PROPERTY( audio.gain, "audio.gain", "volume multiplier" ),
		UF_PROPERTY( audio.pitch, "audio.pitch", "pitch; null = source's" ),
		UF_PROPERTY( audio.rolloffFactor, "audio.rolloffFactor", "distance rolloff; null = source's" ),
		UF_PROPERTY( audio.maxDistance, "audio.maxDistance", "max audible distance, metres; null = source's" ),
		UF_PROPERTY( audio.referenceDistance, "audio.referenceDistance", "full-volume distance, metres; null = source's" ),
		UF_PROPERTY( audio.loop, "audio.loop", "loop; null = as emitted" ),
		UF_PROPERTY( audio.spatial, "audio.spatial", "positional; null = source's" ),
		UF_PROPERTY( audio.unique, "audio.unique", "one source per file (restarts, no overlap)" ),
		UF_PROPERTY( audio.streamed, "audio.streamed", "stream (else read whole)" ),
		UF_PROPERTY( audio.epsilon, "audio.epsilon", "end tracks this many seconds early" ).min( 0 ),
		UF_PROPERTY( bgm.tracks, "bgm.tracks", "music by file: intro, epsilon, fade (seconds; true = epsilon)" ).effects( TRACKS ).file( uf::property::Property::KEYS ),
		UF_PROPERTY( bgm.load, "bgm.load", "track to play; none = one of its tracks" ).effects( PLAY ).file(),
	} );
	return table;
}
const uf::property::Table& ext::AudioEmitterBehavior::Metadata::Track::properties() {
	using Self = ext::AudioEmitterBehavior::Metadata::Track;
	static const auto table = uf::property::table<Self>( "track", {
		UF_PROPERTY( intro, "intro", "played first" ).file(),
		UF_PROPERTY( epsilon, "epsilon", "end this many seconds early" ).min( 0 ),
		UF_PROPERTY( fade, "fade", "fade in and out, seconds" ),
	} );
	return table;
}
namespace {
	// its playable tracks from its bgm settings, an intro sharing its track's; playback state of existing ones is kept
	void tracked( ext::AudioEmitterBehavior::Metadata& metadata ) {
		for ( const auto& [ file, settings ] : metadata.bgm.tracks ) {
			auto& track = metadata.tracks[file];
			track.filename = file;
			track.intro = settings.intro;
			track.epsilon = settings.epsilon;
			track.fade = settings.fade;
			if ( track.intro != "" ) metadata.tracks[track.intro] = track;
		}
	}
	// older files: a fade of true is its epsilon both ways, one number is both ways; other files are read as they are
	bool older( const ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "bgm" ) || !json["bgm"].is_object() || !json["bgm"].contains( "tracks" ) || !json["bgm"]["tracks"].is_object() ) return false;
		for ( const auto& [ file, track ] : json["bgm"]["tracks"].items() ) if ( track.is_object() && track.contains( "fade" ) && ( track["fade"].is_boolean() || track["fade"].is_number() ) ) return true;
		return false;
	}
	void upgrade( ext::json::Value& out ) {
		if ( !::older( out ) ) return;
		for ( auto& [ file, track ] : ( (ext::json::base_value&) out["bgm"]["tracks"] ).items() ) {
			if ( !track.is_object() || !track.contains( "fade" ) ) continue;
			auto& fade = track["fade"];
			const float each = fade.is_boolean() ? ( fade.get<bool>() ? ( track.contains( "epsilon" ) && track["epsilon"].is_number() ? track["epsilon"].get<float>() : 0.0001f ) : 0.0f ) : fade.is_number() ? fade.get<float>() : -1.0f;
			if ( each < 0.0f ) continue;
			fade = ext::json::base_value::array( { each, each } );
		}
	}
	// a property change: its tracks, and what it plays: `bgm.load`, else a track when none plays
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::AudioEmitterBehavior::Metadata>();
		if ( property.changes & ext::AudioEmitterBehavior::TRACKS ) ::tracked( metadata );
		const bool loads = ( property.changes & ext::AudioEmitterBehavior::PLAY ) && !metadata.bgm.load.empty();
		const bool any = ( property.changes & ext::AudioEmitterBehavior::TRACKS ) && metadata.current.empty() && !metadata.tracks.empty();
		if ( loads ) metadata.current = metadata.bgm.load;
		if ( !loads && !any ) return;
		ext::json::Value payload;
		payload["filename"] = metadata.current;
		self.queueHook( "sound:PlayTrack.%UID%", payload );
		self.wake();
	}
	static uf::StaticInitialization audioEmitterProperties( []{ uf::property::bind<ext::AudioEmitterBehavior::Metadata>( ::changed, ::upgrade ); } );
}
// its tracks, and the one played on creation
void ext::AudioEmitterBehavior::Metadata::loaded() {
	::tracked( *this );
	if ( !bgm.load.empty() ) current = bgm.load;
}

const uf::property::Table& ext::AudioEmitterBehavior::Emit::properties() {
	using Self = ext::AudioEmitterBehavior::Emit;
	static const auto table = uf::property::table<Self>( "emit", {
		UF_PROPERTY( filename, "filename", "file" ),
		UF_PROPERTY( volume, "volume", "volume: a number or a mix (sfx, bgm, voice)" ),
		UF_PROPERTY( pitch, "pitch", "pitch" ),
		UF_PROPERTY( gain, "gain", "volume multiplier" ),
		UF_PROPERTY( rolloffFactor, "rolloffFactor", "distance rolloff" ),
		UF_PROPERTY( maxDistance, "maxDistance", "max audible distance, metres" ),
		UF_PROPERTY( referenceDistance, "referenceDistance", "fade start distance, metres" ),
		UF_PROPERTY( loop, "loop", "loop" ),
		UF_PROPERTY( wantsLoop, "wants loop", "loop if the file says so" ),
		UF_PROPERTY( spatial, "spatial", "positional" ),
		UF_PROPERTY( unique, "unique", "one at a time per file" ),
		UF_PROPERTY( streamed, "streamed", "stream" ),
	} );
	return table;
}
const uf::property::Table& ext::AudioEmitterBehavior::Stop::properties() {
	using Self = ext::AudioEmitterBehavior::Stop;
	static const auto table = uf::property::table<Self>( "stop", {
		UF_PROPERTY( filename, "filename", "the file whose playback stops" ),
	} );
	return table;
}
#if UF_USE_LUA
static uf::StaticInitialization emitPayload( []{
	ext::lua::payload<ext::AudioEmitterBehavior::Emit>( "sound:Emit" );
	ext::lua::payload<ext::AudioEmitterBehavior::Stop>( "sound:Stop" );
} );
#endif
