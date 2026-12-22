#pragma once

#include <limen/config.h>
#include <limen/spec/time/time.h>
#include <cmath>

namespace pod {
	template<typename T = spec::time::time_t>
	class /*LIMEN_API*/ Time {
	public:
		typedef T time_t;
		typedef spec::time::exp_t exp_t;
	protected:
		pod::Time<T>::time_t m_time;
		pod::Time<T>::exp_t m_exp;
	public:
		static const pod::Time<T>::exp_t seconds = 0;
		static const pod::Time<T>::exp_t milliseconds = -3;
		static const pod::Time<T>::exp_t microseconds = -6;
		static const pod::Time<T>::exp_t nanoseconds = -9;

		Time(pod::Time<T>::time_t t = 0, pod::Time<T>::exp_t b = spec::time::unit );

		void set(pod::Time<T>::time_t t);
		void set(pod::Time<T>::time_t t, pod::Time<T>::exp_t b);
		inline void fromSeconds(pod::Time<T>::time_t t);
		inline void fromMilliseconds(pod::Time<T>::time_t t);
		inline void fromMicroseconds(pod::Time<T>::time_t t);
		inline void fromNanoseconds(pod::Time<T>::time_t t);

		pod::Time<T>::time_t get() const;
		pod::Time<T>::exp_t getBase() const;

		pod::Time<T>::time_t asBase(pod::Time<T>::exp_t base = spec::time::unit ) const;
		inline pod::Time<T>::time_t asSeconds() const;
		inline pod::Time<T>::time_t asMilliseconds() const;
		inline pod::Time<T>::time_t asMicroseconds() const;
		inline pod::Time<T>::time_t asNanoseconds() const;
		float asFloat() const;
		double asDouble() const;

		pod::Time<T>& operator=( const pod::Time<T>::time_t& t );
		operator float() const;
		operator double() const;
		bool operator>( const pod::Time<T>::time_t& t ) const;
		bool operator>=( const pod::Time<T>::time_t& t ) const;
		bool operator<( const pod::Time<T>::time_t& t ) const;
		bool operator<=( const pod::Time<T>::time_t& t ) const;
		bool operator==( const pod::Time<T>::time_t& t ) const;
		bool operator>( const pod::Time<T>& t ) const;
		bool operator>=( const pod::Time<T>& t ) const;
		bool operator<( const pod::Time<T>& t ) const;
		bool operator<=( const pod::Time<T>& t ) const;
		bool operator==( const pod::Time<T>& t ) const;
		pod::Time<T> operator-( const pod::Time<T>& t ) const;
		pod::Time<T> operator+( const pod::Time<T>& t ) const;
	};
	template<typename T = spec::time::time_t>
	class /*LIMEN_API*/ Timer {
	public:
		typedef T time_t;
		typedef spec::time::exp_t exp_t;
	protected:
		bool m_running;
		pod::Time<T> m_begin;
		pod::Time<T> m_end;
	public:
		Timer(bool running = true, pod::Timer<T>::exp_t b = spec::time::unit);

		void start( pod::Time<T> = 0 );
		void stop();
		void reset();
		void update();
		bool running() const;
	
		pod::Time<T>& getStarting();
		pod::Time<T>& getEnding();
	
		pod::Time<T> elapsed();
		pod::Time<T> elapsed() const;
		const pod::Time<T>& getStarting() const;
		const pod::Time<T>& getEnding() const;
	};
}

namespace limen {
	namespace time {
		extern LIMEN_API size_t frame;
		
		extern LIMEN_API pod::Timer<> clock;
		extern LIMEN_API double current;
		extern LIMEN_API double previous;
		extern LIMEN_API float delta;
		extern LIMEN_API float clamp;

		// the simulation's (physics, animation, gameplay timers; limen::physics::time): the frame's while it runs, still while paused, a fixed step per step asked for
		namespace simulation {
			extern LIMEN_API double current;
			extern LIMEN_API double previous;
			extern LIMEN_API float delta;
			extern LIMEN_API bool paused;
			extern LIMEN_API uint32_t steps;
		}
	}
}

#include "time.inl"
#include "timer.inl"