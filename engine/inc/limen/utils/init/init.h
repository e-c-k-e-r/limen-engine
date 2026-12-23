#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

#include <cstdint>
#include <functional>

namespace limen {
	namespace init {
		// the order registrations are run at engine initialization; CORE is the old pre-main queue's order
		enum class Phase : uint8_t {
			CORE = 0,
			MOUNTS,
			SETTINGS,
			PROPERTIES,
			TYPES,
			LOADERS,
			COMMANDS,
			LUA,
			TESTS,
			LAST
		};

		struct LIMEN_API Handle {
			uint64_t id = 0;
			bool valid() const { return id != 0; }
			bool operator==( const Handle& other ) const { return id == other.id; }
			bool operator!=( const Handle& other ) const { return id != other.id; }
		};

		// a registration: one callback, or an install/undo pair. Before init::run it is queued for its phase; after, it is installed now.
		// its destructor undoes it: after init::run, by the undo if one was given; before, by dropping the queued callback.
		class LIMEN_API Registration {
		public:
			Registration( std::function<void()> install, Phase phase = Phase::CORE );
			Registration( std::function<void()> install, std::function<void()> undo, Phase phase = Phase::CORE );
			Registration( Registration&& ) noexcept;
			Registration& operator=( Registration&& ) noexcept;
			Registration( const Registration& ) = delete;
			Registration& operator=( const Registration& ) = delete;
			~Registration();
		private:
			uint64_t m_id = 0;
		};

		// a named group of registrations that can be enabled and disabled together; installed before or after init::run
		class LIMEN_API Service {
		public:
			explicit Service( const limen::stl::string& name = "", Phase phase = Phase::CORE );
			Service( Service&& ) noexcept;
			Service& operator=( Service&& ) noexcept;
			Service( const Service& ) = delete;
			Service& operator=( const Service& ) = delete;
			~Service();

			const limen::stl::string& name() const { return m_name; }
			Phase phase() const { return m_phase; }
			void add( std::function<void()> install );
			void add( std::function<void()> install, std::function<void()> undo );
		private:
			friend Handle install( Service&& );
			friend bool enable( Handle );
			friend bool disable( Handle );
			friend bool remove( Handle );
			friend void run();
			struct Entry {
				std::function<void()> install;
				std::function<void()> undo;
				bool installed = false;
			};
			limen::stl::string m_name;
			Phase m_phase;
			limen::stl::vector<Entry> m_entries;
			bool m_enabled = true;
			uint64_t m_order = 0;
		};

		Handle LIMEN_API install( Service&& );
		bool LIMEN_API enable( Handle );
		bool LIMEN_API disable( Handle );
		// removes the service and its registrations; a loaded module's code stays loaded (unloading it is a separate step)
		bool LIMEN_API remove( Handle );
		// runs the queued registrations in phase order, once at engine initialization; entries created after it run at construction
		void LIMEN_API run();

		// the service whose registration is being installed or undone right now (none: the engine's own), so a registry can tell
		// whose entry is whose
		Handle LIMEN_API current();
		// whose the Registrations made from now on are (0: the engine's): a module's static ones are made while it opens
		void LIMEN_API claim( uint64_t owner );
		// how many Registrations made under `owner` are installed with no undo: what closing its module would leave behind
		size_t LIMEN_API permanent( uint64_t owner );
	}
}
