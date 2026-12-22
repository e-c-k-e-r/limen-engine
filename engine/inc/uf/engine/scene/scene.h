#pragma once

#include <uf/engine/object/object.h>
#include <uf/utils/camera/camera.h>

#include <memory>

namespace uf {
	class UF_API Scene : public uf::Object {
	public:
		Scene();

		// what the scene is looked from (the player, a render target's camera, the editor's while editing)
		uf::Entity& getController();
		const uf::Entity& getController() const;
		// who plays (the scene when nobody does), whatever is looking
		uf::Entity& getPlayer();

		// immutable copy-on-write view of the entities, safe to iterate; reverse with std::views::reverse
		class Graph {
		public:
			typedef uf::stl::vector<uf::Entity*> container_t;

			explicit Graph( std::shared_ptr<const container_t> pointer ) : m_pointer( std::move( pointer ) ) {}

			container_t::const_iterator begin() const { return m_pointer->begin(); }
			container_t::const_iterator end() const { return m_pointer->end(); }
			size_t size() const { return m_pointer->size(); }
			bool empty() const { return m_pointer->empty(); }
			uf::Entity* operator[]( size_t i ) const { return (*m_pointer)[i]; }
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

		uf::Camera& getCamera( uf::Entity& );
		const uf::Camera& getCamera( const uf::Entity& ) const;
	};

	namespace scene {
		extern UF_API uf::stl::vector<uf::Scene*> scenes;
		extern UF_API bool printTaskCalls;

		void UF_API invalidateGraphs();

		// behavior whose tick can sleep on one of the entity's channels (uf::Component::sleepChannels)
		// sleepAt( channel, token ) with the token read at the start, until entity.wake()
		enum SleepChannel : size_t { SLEEP_OBJECT = 0, SLEEP_LUA = 1, SLEEP_AUDIO = 2, SLEEP_LIGHT = 3, SLEEP_GRAPH = 4, SLEEP_NAV = 5, SLEEP_MOVER = 6 }; // (one a behavior an entity has: two of one channel sleep together)
		void UF_API registerSleeper( void (*tick)( uf::Object& ), size_t channel );

		Scene& UF_API getCurrentScene();
		// `map`: what a template's graph loads, a model (its asset) or a file that names one and says more (an import over the scene's)
		Scene& UF_API loadScene( const uf::stl::string& name, const uf::stl::string& filename = "", const uf::stl::string& map = "" );
		Scene& UF_API loadScene( const uf::stl::string& name, const uf::Serializer& );
		void UF_API unloadScene();

		void UF_API tick();
		void UF_API render();
		void UF_API destroy();
	}
}

#include "behavior.h"