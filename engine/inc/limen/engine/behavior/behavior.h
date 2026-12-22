#pragma once

#include <limen/utils/component/component.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/memory/vector.h>

#include <functional>
#include <typeindex>

namespace limen {
	class LIMEN_API Entity;
	typedef limen::Entity Object;
}

namespace pod {
	struct LIMEN_API Behavior {
		typedef TYPE_INDEX_T type_t;

		struct Traits {
			bool ticks = true;
			bool renders = true;
			limen::stl::string thread = "";
		};
		
		struct State {
			// intentionally left blank
		};

		type_t type = TYPE(void);
		Traits traits{};

	//	typedef std::function<void(limen::Object&)> function_t;
		typedef void(*function_t)(limen::Object&);
		function_t initialize = NULL;
		function_t tick = NULL;
		function_t render = NULL;
		function_t destroy = NULL;
	};
}

namespace limen {
	class LIMEN_API Behaviors : public limen::Component {
	protected:
		typedef limen::stl::vector<pod::Behavior> container_t;

		container_t m_behaviors;
		struct Graph {
			typedef pod::Behavior::function_t value_t;

			limen::stl::vector<value_t> initialize;
			limen::stl::vector<value_t> render;
			limen::stl::vector<value_t> destroy;
			struct {
				limen::stl::vector<value_t> serial;
				limen::stl::vector<value_t> parallel;
			} tick;
		} m_graph;
	public:
		void initialize();
		void tick();
		void render();
		void destroy();

		container_t& getBehaviors();
		const container_t& getBehaviors() const;

		Graph& getGraph();
		const Graph& getGraph() const;

		bool hasBehavior( const pod::Behavior& );
		void addBehavior( const pod::Behavior&, bool first = false ); // first: before the ones it has
		void removeBehavior( const pod::Behavior& );
		
		void generateGraph();
	};
}

#include "macros.inl"