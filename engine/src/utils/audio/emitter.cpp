#include <limen/utils/audio/audio.h>
#include <limen/utils/string/ext.h>

#include <utility>

limen::AudioEmitter::~AudioEmitter() {
	this->cleanup(true);
	this->m_effectSlot.destroy();
	this->m_effect.destroy();
}
limen::AudioEmitter::AudioEmitter( limen::AudioEmitter&& other ) noexcept
	: m_container( std::move( other.m_container ) ), m_effect( other.m_effect ), m_effectSlot( other.m_effectSlot ), m_efxInitialized( other.m_efxInitialized ), m_acousticTimer( other.m_acousticTimer ) {
	other.m_effect = ext::al::Effect{};
	other.m_effectSlot = ext::al::EffectSlot{};
	other.m_efxInitialized = false;
}
limen::AudioEmitter& limen::AudioEmitter::operator=( limen::AudioEmitter&& other ) noexcept {
	if ( this == &other ) return *this;
	this->cleanup( true );
	this->m_effectSlot.destroy();
	this->m_effect.destroy();
	this->m_container = std::move( other.m_container );
	this->m_effect = other.m_effect;
	this->m_effectSlot = other.m_effectSlot;
	this->m_efxInitialized = other.m_efxInitialized;
	this->m_acousticTimer = other.m_acousticTimer;
	other.m_effect = ext::al::Effect{};
	other.m_effectSlot = ext::al::EffectSlot{};
	other.m_efxInitialized = false;
	return *this;
}

limen::audio::Source& limen::AudioEmitter::emit( const limen::stl::string& key, limen::audio::Clip* clip, bool unique ) {
	auto& pool = this->m_container[key];

	if ( unique && !pool.empty() ) {
		limen::audio::Source& source = pool.front();
		if ( !source.alSource.playing() ) limen::audio::bind( source, clip );
		return source;
	}

	for ( auto& source : pool ) {
		if ( !source.alSource.playing() ) {
			limen::audio::bind( source, clip );
			return source;
		}
	}

	limen::audio::Source& source = pool.emplace_back();
	limen::audio::initialize( source );
	limen::audio::bind( source, clip );
	return source;
/*
	if ( unique && !pool.empty() ) {
		limen::audio::Source& source = pool.front();
		limen::audio::stop( source );
		limen::audio::bind( source, clip );

		return source;
	}

	for ( auto& source : pool ) {
		if ( !source.alSource.playing() ) {
			limen::audio::stop( source );
			limen::audio::bind( source, clip );
			return source;
		}
	}

	limen::audio::Source& source = pool.emplace_back();
	limen::audio::initialize( source );
	limen::audio::bind( source, clip );
	return source;
*/
}

bool limen::AudioEmitter::empty() const {
	for ( auto& pair : this->m_container ) if ( !pair.second.empty() ) return false;
	return true;
}
void limen::AudioEmitter::update() {
	for ( auto& pair : this->m_container ) {
		for ( auto& source : pair.second ) {
			bool isPlaying = source.alSource.playing();
			bool hasPending = !source.info.pending.empty();

			ALint queued = 0;
			source.alSource.get(AL_BUFFERS_QUEUED, queued);

			if ( isPlaying || hasPending || queued > 0 ) {
				limen::audio::update( source );
			}
		}
	}
}

void limen::AudioEmitter::update( const pod::Vector3f& position, const pod::Quaternion<>& orientation ) {
	bool spatial = false;
	for ( auto& [ name, sources ] : this->m_container ) {
		for ( auto& source : sources ) {
			if ( source.alSource.playing() && source.settings.spatial ) {
				spatial = true;
				break;
			}
		}
		if ( spatial ) break;
	}

	float occlusionValue = 1.0f;
	if ( spatial ) {
		occlusionValue = limen::audio::occlusion( position );

		if ( this->m_acousticTimer.elapsed().asDouble() >= 0.1 ) {
			this->updateAcoustics( position, orientation );
			this->m_acousticTimer.reset();
		}
	} else this->releaseAcoustics();

	for ( auto& [ name, sources ] : this->m_container ) {
		for ( auto& source : sources ) {
			bool isPlaying = source.alSource.playing();
			bool hasPending = !source.info.pending.empty();

			ALint queued = 0;
			source.alSource.get(AL_BUFFERS_QUEUED, queued);

			if ( !isPlaying && !hasPending && queued == 0 ) continue;

			if ( source.settings.spatial ) {
				limen::audio::position( source, position );
				limen::audio::orientation( source, orientation );
				limen::audio::occlude( source, occlusionValue );

				if ( m_efxInitialized ) {
					source.alSource.set( AL_AUXILIARY_SEND_FILTER, (ALint)m_effectSlot.getIndex(), 0, AL_FILTER_NULL );
				}
			} else {
				if ( m_efxInitialized ) {
					source.alSource.set( AL_AUXILIARY_SEND_FILTER, 0, 0, AL_FILTER_NULL );
				}
			}

			limen::audio::update( source );
		}
	}
}

void limen::AudioEmitter::updateAcoustics( const pod::Vector3f& position, const pod::Quaternion<>& orientation ) {
	
	if ( !m_efxInitialized ) {
		// (none left: OpenAL's limit of them reached, it sounds dry until one is given back)
		if ( !m_effectSlot.initialize() ) return;
		m_effect.initialize();
		m_efxInitialized = true;
	}

	float energy = 0.0f;
	float distance = 0.0f;
	int bounces = 0;

	limen::audio::acoustics( position, orientation, energy, distance, bounces );

	if ( bounces == 0 ) {
		m_effect.set( AL_REVERB_GAIN, 0.0f );
		m_effectSlot.set( AL_EFFECTSLOT_EFFECT, (ALint)m_effect.getIndex() );
		return;
	}

	float avgEnergy = energy / bounces;
	float avgDistance = distance / bounces;
	float decayTime = std::max( 0.1f, std::min( (avgDistance / 15.0f) * avgEnergy, 1.5f ) );
	float gain = avgEnergy * 0.3f;
	float hfRatio = std::max( 0.1f, 1.0f - (avgDistance / 30.0f) );

	m_effect.set( AL_REVERB_DECAY_TIME, decayTime );
	m_effect.set( AL_REVERB_GAIN, gain );
	m_effect.set( AL_REVERB_DECAY_HFRATIO, hfRatio );
	m_effect.set( AL_REVERB_DIFFUSION, 1.0f );
	m_effectSlot.set( AL_EFFECTSLOT_EFFECT, (ALint)m_effect.getIndex() );
}

void limen::AudioEmitter::releaseAcoustics() {
	if ( !m_efxInitialized ) return;
	// (a slot a source still sends to can't be deleted)
	for ( auto& [ name, sources ] : this->m_container ) for ( auto& source : sources ) if ( source.alSource.getIndex() ) source.alSource.set( AL_AUXILIARY_SEND_FILTER, 0, 0, AL_FILTER_NULL );
	m_effectSlot.destroy();
	m_effect.destroy();
	m_efxInitialized = false;
}

void limen::AudioEmitter::cleanup( bool purge ) {
	for ( auto mapIt = this->m_container.begin(); mapIt != this->m_container.end(); ) {
		auto& pool = mapIt->second;

		for ( auto vecIt = pool.begin(); vecIt != pool.end(); ) {
			auto& source = *vecIt;

			ALint state = 0;
			bool active = false;
			if ( source.alSource.getIndex() ) {
				source.alSource.get( AL_SOURCE_STATE, state );
				active = (state == AL_PLAYING || state == AL_PAUSED);
			}

			if ( purge || (!active && !source.settings.loop) ) {
				vecIt = pool.erase(vecIt); // its destructor closes the source
			} else {
				++vecIt;
			}
		}

		if ( pool.empty() ) {
			mapIt = this->m_container.erase(mapIt);
		} else {
			++mapIt;
		}
	}
}

bool limen::AudioEmitter::has( const limen::stl::string& key ) const {
	auto it = this->m_container.find(key);
	return it != this->m_container.end() && !it->second.empty();
}

limen::audio::Source& limen::AudioEmitter::get( const limen::stl::string& key ) {
	return this->m_container[key].front();
}

const limen::audio::Source& limen::AudioEmitter::get( const limen::stl::string& key ) const {
	return this->m_container.at(key).front();
}

limen::AudioEmitter::container_t& limen::AudioEmitter::get() {
	return this->m_container;
}

const limen::AudioEmitter::container_t& limen::AudioEmitter::get() const {
	return this->m_container;
}