#pragma once

#include <limen/engine/object/object.h>
#include <limen/utils/camera/camera.h>

#include <memory>

namespace limen {
	class LIMEN_API Scene : public limen::Object {
	public:
		Scene();

		// what the scene is looked from (the player, a render target's camera, the editor's while editing)
		limen::Entity& getController();
		const limen::Entity& getController() const;
		// who plays (the scene when nobody does), whatever is looking
		limen::Entity& getPlayer();

		// immutable copy-on-write view of the entities, safe to iterate; reverse with std::views::reverse
		class Graph {
		public:
			typedef limen::stl::vector<limen::Entity*> container_t;

			explicit Graph( std::shared_ptr<const container_t> pointer ) : m_pointer( std::move( pointer ) ) {}

			container_t::const_iterator begin() const { return m_pointer->begin(); }
			container_t::const_iterator end() const { return m_pointer->end(); }
			size_t size() const { return m_pointer->size(); }
			bool empty() const { return m_pointer->empty(); }
			limen::Entity* operator[]( size_t i ) const { return (*m_pointer)[i]; }
			const container_t& get() const { return *m_pointer; }
		private:
			std::shared_ptr<const container_t> m_pointer;
		};
		Graph getGraph();
		void invalidateGraph();

		template<typename T> T& getController() {
			return this->getController().as<T>();
		}
		template<typename T> const T& getController() const {
			return this->getController().as<T>();
		}

		pod::Camera& getCamera( limen::Entity& );
		const pod::Camera& getCamera( const limen::Entity& ) const;
	};

	namespace scene {
		extern LIMEN_API limen::stl::vector<limen::Scene*> scenes;
		extern LIMEN_API bool printTaskCalls;

		void LIMEN_API invalidateGraphs();

		// behavior whose tick can sleep on one of the entity's channels (limen::Component::sleepChannels)
		// sleepAt( channel, token ) with the token read at the start, until entity.wake()
		enum SleepChannel : size_t { SLEEP_OBJECT = 0, SLEEP_LUA = 1, SLEEP_AUDIO = 2, SLEEP_LIGHT = 3, SLEEP_GRAPH = 4, SLEEP_NAV = 5, SLEEP_MOVER = 6, SLEEP_NPC = 7 }; // (one a behavior an entity has: two of one channel sleep together)
		void LIMEN_API registerSleeper( void (*tick)( limen::Object& ), size_t channel );
		bool LIMEN_API unregisterSleeper( void (*tick)( limen::Object& ) );

		Scene& LIMEN_API current();
		// `map`: what a template's graph loads, a model (its asset) or a file that names one and says more (an import over the scene's)
		Scene& LIMEN_API load( const limen::stl::string& name, const limen::stl::string& filename = "", const limen::stl::string& map = "" );
		Scene& LIMEN_API load( const limen::stl::string& name, const ext::json::Value& );
		void LIMEN_API unload();

		void LIMEN_API tick();
		void LIMEN_API render();
		void LIMEN_API destroy();
	}
}

#include "behavior.h"