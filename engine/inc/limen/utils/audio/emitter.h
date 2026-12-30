#pragma once

namespace limen {
	class LIMEN_API AudioEmitter {
	public:
		typedef limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::audio::Source>> container_t;
	protected:
		container_t m_container;
		
		ext::al::Effect m_effect;
		ext::al::EffectSlot m_effectSlot;
		bool m_efxInitialized = false;
		pod::Timer<> m_acousticTimer = {true};
	public:
		AudioEmitter() = default;
		AudioEmitter( const AudioEmitter& ) = delete;
		AudioEmitter& operator=( const AudioEmitter& ) = delete;
		AudioEmitter( AudioEmitter&& ) noexcept;
		AudioEmitter& operator=( AudioEmitter&& ) noexcept;
		~AudioEmitter();

		bool has( const limen::stl::string& key ) const;
		bool empty() const;

		limen::audio::Source& emit( const limen::stl::string& key, limen::audio::Clip* clip, bool unique = false );

		limen::audio::Source& get( const limen::stl::string& key );
		const limen::audio::Source& get( const limen::stl::string& key ) const;

		container_t& get();
		const container_t& get() const;

		void update();
		void update( const pod::Vector3f& position, const pod::Quaternion<>& orientation );
		void updateAcoustics( const pod::Vector3f& position, const pod::Quaternion<>& orientation );
		void releaseAcoustics(); // its reverb's effect slot given back (OpenAL has 64): while nothing of it plays spatially
		void cleanup( bool purge = false );
	};

	using MappedAudioEmitter 	= AudioEmitter;
	using SoundEmitter	   		= AudioEmitter;
	using MappedSoundEmitter 	= AudioEmitter;
}