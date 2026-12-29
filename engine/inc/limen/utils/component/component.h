#pragma once

#include <atomic>
#include <mutex>

#include <limen/config.h>
#include <limen/utils/userdata/userdata.h>

#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/vector.h>
#include <typeinfo>


namespace pod {
	struct LIMEN_API Component {
		typedef TYPE_HASH_T id_t;
		typedef limen::stl::unordered_map<pod::Component::id_t, pod::Component> container_t;

		typedef pod::Userdata userdata_t;

		pod::Component::id_t id;
		pod::Component::userdata_t userdata;
	};
}
namespace limen {
	namespace component {
		extern LIMEN_API limen::MemoryPool memoryPool;
		template<typename T> pod::Component::id_t type();
	}

	class LIMEN_API Component {
	protected:
		pod::Component::container_t m_container;
		mutable uint32_t m_revision = 0;
		void componentsChanged() { std::atomic_ref<uint32_t>( m_revision ).fetch_add( 1, std::memory_order_release ); wake(); }
		// what happened to this entity since its behaviors last looked, a token that wakes them
	public:
		static constexpr size_t sleepChannels = 8;
		struct WakeToken;
		class LIMEN_API WakeQueue {
		public:
			void push( const WakeToken* token );
			void take( limen::stl::vector<const WakeToken*>& out ); // out: what was queued since the last call
			void forget( const WakeToken* token );
			void clear();
		protected:
			std::mutex m_mutex;
			limen::stl::vector<const WakeToken*> m_list;
		};
		struct WakeToken {
			std::atomic<uint32_t> value{ 0 };
			uint32_t sleptAt[sleepChannels] = { (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1 };
			// scheduler state: a parked entity is skipped until wake() queues it in `parkedIn`, `slot` is its place
			mutable std::atomic<WakeQueue*> parkedIn{ NULL };
			mutable uint32_t slot = (uint32_t) -1;
			// when the scheduled wake comes, in ms of the engine clock (0: none)
			std::atomic<uint32_t> timer{ 0 };
			uint8_t frozen = 0;
			// seq_cst so wake and the scheduler's park cannot both miss each other
			void wake() {
				value.store( value.load( std::memory_order_relaxed ) + 1, std::memory_order_seq_cst );
				if ( WakeQueue* queue = parkedIn.load( std::memory_order_seq_cst ) ) queue->push( this );
			}
			WakeToken() = default;
			WakeToken( const WakeToken& ) {} // a copy is a new entity's: starts at 0
			WakeToken& operator=( const WakeToken& ) { return *this; }
		};
	protected:
		WakeToken m_wake;
	//	pod::Component::alias_t m_aliases;
	public:
		Component() = default;
		Component( const Component& ) = delete;
		Component& operator=( const Component& ) = delete;
		Component( Component&& ) = delete;
		Component& operator=( Component&& ) = delete;
		// never deleted through a Component*: an Entity is deleted by its own type, and the base stays non-virtual
		~Component();
	/*
		template<typename T> bool hasAlias() const;
		template<typename T, typename U> bool addAlias();
	*/
		template<typename T> pod::Component::id_t getType() const;
		template<typename T> bool hasComponent() const;
		uint32_t componentRevision() const { return std::atomic_ref<uint32_t>( m_revision ).load( std::memory_order_acquire ); }
		void wake() { m_wake.wake(); }
		// wake the entity at `seconds` of the simulation's clock (limen::physics::time::current), instead of staying awake to watch it
		// one wake is kept per entity
		void wakeAt( double seconds );
		static void LIMEN_API wakeDue( double seconds );
		// the behavior on `channel` found nothing to do at `token` until `seconds`
		void sleepUntil( size_t channel, uint32_t token, double seconds ) { sleepAt( channel, token ); wakeAt( seconds ); }
		uint32_t wakeToken() const { return m_wake.value.load( std::memory_order_relaxed ); }
		// freezes the entity or lets it go, none of its behaviors tick, whatever wakes it
		void freeze( bool frozen = true ) { m_wake.frozen = frozen ? 1 : 0; if ( !frozen ) wake(); }
		bool frozen() const { return m_wake.frozen != 0; }
		void sleepAt( size_t channel, uint32_t token ) { m_wake.sleptAt[channel] = token; }
		void stayAwake( size_t channel ) { m_wake.sleptAt[channel] = (uint32_t) -1; }
		bool sleeping( size_t channel ) const { return m_wake.sleptAt[channel] == m_wake.value.load( std::memory_order_relaxed ); }
		const WakeToken* wakeBlock() const { return &m_wake; }

		template<typename T> pod::Component* getRawComponentPointer();
		template<typename T> const pod::Component* getRawComponentPointer() const;

		template<typename T> T* getComponentPointer();
		template<typename T> const T* getComponentPointer() const;

		template<typename T> T& getComponent();
		template<typename T> const T& getComponent() const;

		template<typename T> T& addComponent();
		template<typename T> T& addComponent( const T& data );
		template<typename T> T& addComponent( T&& data );
		template<typename T> void deleteComponent();

		pod::Userdata addComponent( pod::Userdata& userdata );
		pod::Userdata moveComponent( pod::Userdata& userdata );
		
		template<typename T>
		pod::Userdata detachComponent() {
			pod::Component::id_t id = limen::component::type<T>();
			auto userdata = this->m_container[id].userdata;
			this->m_container.erase( id );
			componentsChanged();
			return userdata;
		}

		template<typename T> T& moveComponent( pod::Userdata& userdata ) {
			this->moveComponent( userdata );
			return this->getComponent<T>();
		}

		void destroyComponents();
	};
}

#include "component.inl"