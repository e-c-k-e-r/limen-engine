#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/ext/json/json.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/asset/asset.h>

#include <mutex>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::AudioEmitterBehavior)
// TICK IS NOW TRUE!
LIMEN_BEHAVIOR_TRAITS_CPP(limen::AudioEmitterBehavior, ticks = true, renders = false, thread = limen::thread::asyncThreadName)
#define this ((limen::Object*) &self)

namespace {
	void tracked( limen::AudioEmitterBehavior::State& );
	struct Spoken { limen::audio::Clip clip; };

	// play an emit; unset fields come from the emitter's `audio`
	void emitted( const limen::AudioEmitterBehavior::State& metadata, limen::SoundEmitter& emitter, limen::AudioEmitterBehavior::Emit emit ) {
		using limen::property::isUnset;
		using limen::property::Toggle;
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

		limen::stl::string filename = emit.filename;
		if ( !limen::asset::has( filename ) ) {
			auto payload = limen::asset::resolveToPayload(filename, "");
			payload.type = limen::asset::Type::AUDIO;
			payload.audio.streamed = 0; // emit.streamed
			filename = limen::asset::load( payload );
		}
		if ( filename.empty() ) return;

		limen::audio::Clip* clip = &limen::asset::get<limen::audio::Clip>( filename );
		// on a channel: the last on it cut (a gun's shot by the next, as Source's CHAN_WEAPON)
		const limen::stl::string key = emit.channel.empty() ? filename : "channel:" + emit.channel;
		if ( !emit.channel.empty() && emitter.has( key ) ) limen::audio::stop( emitter.get( key ) );
		limen::audio::Source& source = emitter.emit( key, clip, emit.unique > 0 || !emit.channel.empty() );

		if ( !isUnset( emit.pitch ) ) limen::audio::pitch( source, emit.pitch );
		if ( !isUnset( emit.rolloffFactor ) ) limen::audio::rolloff( source, emit.rolloffFactor );
		if ( !isUnset( emit.maxDistance ) ) limen::audio::maxDistance( source, emit.maxDistance );
		if ( !isUnset( emit.referenceDistance ) ) limen::audio::referenceDistance( source, emit.referenceDistance );
		if ( emit.spatial >= 0 ) limen::audio::spatial( source, emit.spatial > 0 );
		if ( emit.loop >= 0 ) limen::audio::loop( source, emit.loop > 0 ); // explicitly set it
		else if ( emit.wantsLoop >= 0 ) limen::audio::loop( source, emit.wantsLoop > 0 && clip && clip->info.loop.has ); // requests looping, but only if the audio file has it (for Valve-sourced WAVs)

		// a number its own, else its share of its mix (again as the mix's volume changes)
		const float share = isUnset( emit.gain ) ? 1.0f : emit.gain;
		if ( !isUnset( emit.volume.value ) ) limen::audio::level( source, "", emit.volume.value * share );
		else limen::audio::level( source, emit.volume.mix, share );
		limen::audio::play( source );
	}
}

void limen::AudioEmitterBehavior::emit( limen::Object& self, const Emit& emit ) {
	static const State none{};
	const auto& metadata = self.hasComponent<State>() ? self.getComponent<State>() : none;
	::emitted( metadata, self.getComponent<limen::SoundEmitter>(), emit );
	self.wake(); // (its ObjectBehavior moves its emitter with it)
}
void limen::AudioEmitterBehavior::stop( limen::Object& self, const limen::stl::string& filename ) {
	if ( filename.empty() || !self.hasComponent<limen::SoundEmitter>() ) return;
	// (one on a channel is kept by the channel's name: found by its clip)
	const limen::audio::Clip* clip = limen::asset::has( filename ) ? &limen::asset::get<limen::audio::Clip>( filename ) : nullptr;
	for ( auto& [ key, sources ] : self.getComponent<limen::SoundEmitter>().get() ) {
		const bool its = key == filename;
		for ( auto& source : sources ) if ( its || ( source.clip && ( source.clip == clip || source.clip->filename == filename ) ) ) limen::audio::stop( source );
	}
	self.wake();
}
void limen::AudioEmitterBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::AudioEmitterBehavior::State>();
	auto& emitter = this->getComponent<limen::SoundEmitter>();

	limen::description::load( self, metadata );

	limen::AudioEmitterBehavior::loaded( metadata );

	this->addHook( "sound:Stop.%UID%", [&]( limen::AudioEmitterBehavior::Stop& stop ){ limen::AudioEmitterBehavior::stop( self, stop.filename ); } );

	// a sound by file, or a waveform from memory (speech): one at a time, a new one cuts the last
	this->addHook( "sound:Emit.%UID%", [&]( limen::AudioEmitterBehavior::Emit& emit ){
		this->wake();
		if ( emit.waveform.samples.empty() ) { ::emitted( metadata, emitter, emit ); return; }
		auto& spoken = this->getComponent<Spoken>();
		if ( emitter.has( "pcm" ) ) { auto& last = emitter.get( "pcm" ); limen::audio::stop( last ); last.alSource.set( AL_BUFFER, (ALint) 0 ); }
		if ( !limen::audio::load( spoken.clip, emit.waveform ) ) return;
		limen::audio::Source& source = emitter.emit( "pcm", &spoken.clip, true );
		limen::audio::spatial( source, metadata.audio.spatial != limen::property::Toggle::OFF );
		limen::audio::level( source, "voice", metadata.audio.gain );
		limen::audio::play( source );
	});

	this->addHook( "sound:QueueTrack.%UID%", [&]( limen::AudioEmitterBehavior::Track& queued ){
		this->wake();
		limen::stl::string channelName = FMT_FORMAT("managed_bgm_channel_{}", queued.layer);

		if ( emitter.has( channelName ) ) {
			auto& source = emitter.get(channelName);
			limen::audio::queue( source, queued.filename );
		}
	});

	this->addHook( "sound:PlayTrack.%UID%", [&]( limen::AudioEmitterBehavior::Track& played ){
		this->wake();
		auto filename = played.filename;

		if ( filename == "" && !metadata.tracks.empty() ) {
			filename = limen::stl::random_it( metadata.tracks.begin(), metadata.tracks.end() )->first;
		}

		if ( metadata.tracks.count( filename ) == 0 && filename != "" ) {
			metadata.tracks[filename] = {};
			metadata.tracks[filename].filename = filename;
		}

		auto& track = metadata.tracks[filename];
		if ( track.intro != "" ) filename = track.intro;
		track.epsilon = metadata.audio.epsilon;

		auto pload = this->resolveToPayload( filename );
		pload.audio.layer = played.layer;
		pload.audio.streamed = played.streamed;
		pload.audio.loop = played.loop;

		this->callHook( "asset:QueueLoad.%UID%", pload );
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		this->wake();
		if ( !limen::asset::isExpected( payload, limen::asset::Type::AUDIO ) ) return;
		if ( !limen::asset::has( payload ) ) limen::asset::load( payload );

		if ( metadata.tracks.count(payload.uri) > 0 || metadata.tracks.count(metadata.current) > 0 ) {
			auto& track = metadata.tracks[payload.uri];
			limen::audio::Clip* clip = &limen::asset::get<limen::audio::Clip>( payload.filename );
			limen::stl::string channelName = FMT_FORMAT("managed_bgm_channel_{}", payload.audio.layer);

			if ( emitter.has( channelName ) ) {
				limen::audio::stop( emitter.get( channelName ) );
			}
			limen::audio::Source& source = emitter.emit( channelName, clip, true );

		#if LIMEN_AUDIO_MAPPED_VOLUMES
			auto volume = limen::audio::volumes.count("bgm") > 0 ? limen::audio::volumes.at("bgm") : 1.0f;
		#else
			auto volume = limen::audio::volumes::bgm;
		#endif

			bool shouldLoop = payload.audio.loop >= 0 ? payload.audio.loop > 0 : payload.uri != track.intro;
			limen::audio::gain(source, track.fade.x > 0 ? 0 : volume);
			limen::audio::loop(source, shouldLoop);
			limen::audio::play(source);

			metadata.current = payload.uri;
			track.active = true;
		} else {
			limen::AudioEmitterBehavior::Emit emit; // unset fields come from its `audio`
			emit.filename = payload.filename;
			this->lazyCallHook("sound:Emit.%UID%", emit);
		}
	});

	if ( !metadata.tracks.empty() || metadata.current != "" ) {
		limen::AudioEmitterBehavior::Track track;
		track.filename = metadata.current;
		this->queueHook( "sound:PlayTrack.%UID%", track );
	}
}

void limen::AudioEmitterBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<limen::AudioEmitterBehavior::State>();
	auto& emitter = this->getComponent<limen::SoundEmitter>();

	// (where it is in the world: under a parent, its own transform is from it)
	float distance = limen::audio::distance( limen::transform::flatten( this->getComponent<pod::Transform<>>() ).position );

	bool bgmFound = false;

	for ( auto& [ name, sources ] : emitter.get() ) {
		for ( auto& source : sources ) {
			if ( name.starts_with("managed_bgm_channel") ) {
				bgmFound = true;
			#if LIMEN_AUDIO_MAPPED_VOLUMES
				auto volume = limen::audio::volumes.count("bgm") > 0 ? limen::audio::volumes.at("bgm") : 1.0f;
			#else
				auto volume = limen::audio::volumes::bgm;
			#endif

				if ( source.clip ) {
					float current = limen::audio::time(source);
					float end = source.clip->info.duration;

					bool fileChanged = !source.clip->filename.empty() && source.clip->filename != metadata.current; // a clip without a file was never read, muted: not a change
					// its stream began a queued copy of what ended: its time went back
					bool again = false;
					if ( auto last = metadata.tracks.find( metadata.current ); last != metadata.tracks.end() ) {
						again = !last->second.active && current < last->second.prevTime;
						last->second.prevTime = current;
					}

					// a track it went on into ends as early as one it was asked to play
					if ( fileChanged || again ) {
						metadata.current = source.clip->filename;
						auto [ followed, fresh ] = metadata.tracks.try_emplace( metadata.current );
						if ( fresh ) { followed->second.filename = metadata.current; followed->second.epsilon = metadata.audio.epsilon; }
						followed->second.active = true;
						followed->second.prevTime = current;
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
							limen::audio::gain(source, a);

							bool timeReached = (current + track.epsilon >= end);
							bool stoppedPlaying = (!source.settings.loop && !source.alSource.playing());

							if ( end > 0 && (timeReached || stoppedPlaying) ) {
								track.active = false;
								if ( isIntro ) {
									auto payload = this->resolveToPayload( track.filename );
									this->callHook( "asset:QueueLoad.%UID%", payload );
								} else if ( !source.settings.loop ) {
									limen::AudioEmitterBehavior::Track ended;
									ended.filename = metadata.current;
									this->callHook("sound:TrackEnded.%UID%", ended);
								}
							}
						}
					}
				}
				continue;
			}

			if ( source.settings.spatial ) {
				float maxDist = limen::audio::maxDistance(source);
				if ( distance > maxDist * 1.1f ) {
					if ( source.alSource.playing() ) limen::audio::pause( source );
				} else {
					if ( limen::audio::paused(source) ) limen::audio::play( source );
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
				limen::AudioEmitterBehavior::Track ended;
				ended.filename = metadata.current;
				this->callHook("sound:TrackEnded.%UID%", ended);
			}
		}
	}

	// nothing playing and no track to follow: nothing to do until a handler above wakes it
	bool trackActive = metadata.tracks.count( metadata.current ) > 0 && metadata.tracks[metadata.current].active;
	if ( emitter.empty() && !trackActive ) this->sleepAt( limen::scene::SLEEP_AUDIO, token ); else this->stayAwake( limen::scene::SLEEP_AUDIO );
}

static limen::init::Registration AudioEmitterBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::AudioEmitterBehavior::tick, limen::scene::SLEEP_AUDIO ); } );
void limen::AudioEmitterBehavior::render( limen::Object& self ){}
void limen::AudioEmitterBehavior::destroy( limen::Object& self ){
	if ( !this->hasComponent<Spoken>() ) return;
	auto& emitter = this->getComponent<limen::SoundEmitter>();
	emitter.cleanup( true ); // its pcm source closes before the clip does
	limen::audio::destroy( this->getComponent<Spoken>().clip );
}
#undef this
const limen::property::Table& limen::AudioEmitterBehavior::State::properties() {
	using Self = limen::AudioEmitterBehavior::State;
	static const auto table = limen::property::table<Self>( "audio", {
		LIMEN_PROPERTY( audio.volume, "audio.volume", "volume: a number or a mix (sfx, bgm, voice)" ),
		LIMEN_PROPERTY( audio.gain, "audio.gain", "volume multiplier" ),
		LIMEN_PROPERTY( audio.pitch, "audio.pitch", "pitch; null = source's" ),
		LIMEN_PROPERTY( audio.rolloffFactor, "audio.rolloffFactor", "distance rolloff; null = source's" ),
		LIMEN_PROPERTY( audio.maxDistance, "audio.maxDistance", "max audible distance, metres; null = source's" ),
		LIMEN_PROPERTY( audio.referenceDistance, "audio.referenceDistance", "full-volume distance, metres; null = source's" ),
		LIMEN_PROPERTY( audio.loop, "audio.loop", "loop; null = as emitted" ),
		LIMEN_PROPERTY( audio.spatial, "audio.spatial", "positional; null = source's" ),
		LIMEN_PROPERTY( audio.unique, "audio.unique", "one source per file (restarts, no overlap)" ),
		LIMEN_PROPERTY( audio.streamed, "audio.streamed", "stream (else read whole)" ),
		LIMEN_PROPERTY( audio.epsilon, "audio.epsilon", "end tracks this many seconds early" ).min( 0 ),
		LIMEN_PROPERTY( bgm.tracks, "bgm.tracks", "music by file: intro, epsilon, fade (seconds; true = epsilon)" ).effects( TRACKS ).file( limen::property::Property::KEYS ),
		LIMEN_PROPERTY( bgm.load, "bgm.load", "track to play; none = one of its tracks" ).effects( PLAY ).file(),
	} );
	return table;
}
const limen::property::Table& limen::AudioEmitterBehavior::State::Track::properties() {
	using Self = limen::AudioEmitterBehavior::State::Track;
	static const auto table = limen::property::table<Self>( "track", {
		LIMEN_PROPERTY( intro, "intro", "played first" ).file(),
		LIMEN_PROPERTY( epsilon, "epsilon", "end this many seconds early" ).min( 0 ),
		LIMEN_PROPERTY( fade, "fade", "fade in and out, seconds" ),
	} );
	return table;
}
namespace {
	// its playable tracks from its bgm settings, an intro sharing its track's; playback state of existing ones is kept
	void tracked( limen::AudioEmitterBehavior::State& metadata ) {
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
		for ( auto& [ file, track ] : out["bgm"]["tracks"].items() ) {
			if ( !track.is_object() || !track.contains( "fade" ) ) continue;
			auto& fade = track["fade"];
			const float each = fade.is_boolean() ? ( fade.get<bool>() ? ( track.contains( "epsilon" ) && track["epsilon"].is_number() ? track["epsilon"].get<float>() : 0.0001f ) : 0.0f ) : fade.is_number() ? fade.get<float>() : -1.0f;
			if ( each < 0.0f ) continue;
			fade = ext::json::Value::array( { each, each } );
		}
	}
	// a property change: its tracks, and what it plays: `bgm.load`, else a track when none plays
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::AudioEmitterBehavior::State>();
		if ( property.changes & limen::AudioEmitterBehavior::TRACKS ) ::tracked( metadata );
		const bool loads = ( property.changes & limen::AudioEmitterBehavior::PLAY ) && !metadata.bgm.load.empty();
		const bool any = ( property.changes & limen::AudioEmitterBehavior::TRACKS ) && metadata.current.empty() && !metadata.tracks.empty();
		if ( loads ) metadata.current = metadata.bgm.load;
		if ( !loads && !any ) return;
		limen::AudioEmitterBehavior::Track track;
		track.filename = metadata.current;
		self.queueHook( "sound:PlayTrack.%UID%", track );
		self.wake();
	}
	static limen::init::Registration audioEmitterProperties( []{ limen::property::bind<limen::AudioEmitterBehavior::State>( ::changed, ::upgrade ); } );
}
// its tracks, and the one played on creation
void limen::AudioEmitterBehavior::loaded( limen::AudioEmitterBehavior::State& m ) {
	::tracked( m );
	if ( !m.bgm.load.empty() ) m.current = m.bgm.load;
}

const limen::property::Table& limen::AudioEmitterBehavior::Emit::properties() {
	using Self = limen::AudioEmitterBehavior::Emit;
	static const auto table = limen::property::table<Self>( "emit", {
		LIMEN_PROPERTY( filename, "filename", "file" ),
		LIMEN_PROPERTY( volume, "volume", "volume: a number or a mix (sfx, bgm, voice)" ),
		LIMEN_PROPERTY( pitch, "pitch", "pitch" ),
		LIMEN_PROPERTY( gain, "gain", "volume multiplier" ),
		LIMEN_PROPERTY( rolloffFactor, "rolloffFactor", "distance rolloff" ),
		LIMEN_PROPERTY( maxDistance, "maxDistance", "max audible distance, metres" ),
		LIMEN_PROPERTY( referenceDistance, "referenceDistance", "fade start distance, metres" ),
		LIMEN_PROPERTY( loop, "loop", "loop" ),
		LIMEN_PROPERTY( wantsLoop, "wants loop", "loop if the file says so" ),
		LIMEN_PROPERTY( spatial, "spatial", "positional" ),
		LIMEN_PROPERTY( unique, "unique", "one at a time per file" ),
		LIMEN_PROPERTY( streamed, "streamed", "stream" ),
		LIMEN_PROPERTY( channel, "channel", "a sound on it cuts the last on it; none: they overlap" ),
	} );
	return table;
}
const limen::property::Table& limen::AudioEmitterBehavior::Stop::properties() {
	using Self = limen::AudioEmitterBehavior::Stop;
	static const auto table = limen::property::table<Self>( "stop", {
		LIMEN_PROPERTY( filename, "filename", "the file whose playback stops" ),
	} );
	return table;
}
const limen::property::Table& limen::AudioEmitterBehavior::Track::properties() {
	using Self = limen::AudioEmitterBehavior::Track;
	static const auto table = limen::property::table<Self>( "track", {
		LIMEN_PROPERTY( filename, "filename", "its file; none: one of the emitter's tracks" ),
		LIMEN_PROPERTY( layer, "layer", "its music channel" ),
		LIMEN_PROPERTY( streamed, "streamed", "read as it plays" ),
		LIMEN_PROPERTY( loop, "loop", "looped: 1, 0, or -1 unless it is an intro" ),
	} );
	return table;
}
