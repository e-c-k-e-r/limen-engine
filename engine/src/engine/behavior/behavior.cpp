#include <limen/engine/behavior/behavior.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/thread/thread.h>

#define LIMEN_GRAPH_PRINT_TRACE 0

limen::Behaviors::container_t& limen::Behaviors::getBehaviors() { return m_behaviors; }
const limen::Behaviors::container_t& limen::Behaviors::getBehaviors() const { return m_behaviors; }
bool limen::Behaviors::hasBehavior( const pod::Behavior& target ) {
	auto& type = target.type;
	for ( auto& behavior : m_behaviors ) if ( behavior.type == type ) return true;
	return false;
}
void limen::Behaviors::addBehavior( const pod::Behavior& behavior, bool first ) {
	if ( hasBehavior( behavior ) ) return;
	if ( first ) m_behaviors.insert( m_behaviors.begin(), behavior );
	else m_behaviors.emplace_back(behavior);
	generateGraph();
}
void limen::Behaviors::removeBehavior( const pod::Behavior& behavior ) {
	auto& type = behavior.type;
	auto it = std::find_if( m_behaviors.begin(), m_behaviors.end(), [&]( const pod::Behavior& b ) { return b.type == type; } ); // was `type == behavior.type`: always true, so it dropped the first behavior and the requested one stayed bound
	if ( it == m_behaviors.end() ) return;
	m_behaviors.erase(it);
	generateGraph();
}
limen::Behaviors::Graph& limen::Behaviors::getGraph() {
//	if ( m_graph.initialize.size() != m_behaviors.size() ) generateGraph(); // should never actually happen, so no need to actually check
	return m_graph;
}
const limen::Behaviors::Graph& limen::Behaviors::getGraph() const { return m_graph; }
void limen::Behaviors::generateGraph() {
	m_graph.initialize.clear();
	m_graph.tick.serial.clear();
	m_graph.tick.parallel.clear();
	m_graph.render.clear();
	m_graph.destroy.clear();

	m_graph.initialize.reserve( m_behaviors.size() );
	m_graph.tick.serial.reserve( m_behaviors.size() );
	m_graph.tick.parallel.reserve( m_behaviors.size() );
	m_graph.render.reserve( m_behaviors.size() );
	m_graph.destroy.reserve( m_behaviors.size() );

	const bool forwardIteration = true;
	limen::Object* self = (limen::Object*) this;
	for ( auto& behavior : m_behaviors ) {
		m_graph.initialize.emplace_back(behavior.initialize);
		if ( behavior.traits.ticks ) {
			auto& f = behavior.tick;
			if ( behavior.traits.thread != "" ) m_graph.tick.parallel.emplace_back(f); // to-do: tie to thread
			else m_graph.tick.serial.emplace_back(f);
		}
		if ( behavior.traits.renders ) m_graph.render.emplace_back(behavior.render);
		m_graph.destroy.emplace_back(behavior.destroy);
	}

	// reverse order ticking (LIFO order iteration)
	if ( !forwardIteration ) {
		std::reverse( m_graph.initialize.begin(), m_graph.initialize.end() );
		std::reverse( m_graph.tick.serial.begin(), m_graph.tick.serial.end() );
		std::reverse( m_graph.tick.parallel.begin(), m_graph.tick.parallel.end() );
		std::reverse( m_graph.render.begin(), m_graph.render.end() );
		std::reverse( m_graph.destroy.begin(), m_graph.destroy.end() );
	}

	limen::scene::invalidateGraphs();
}

#define LIMEN_BEHAVIOR_POLYFILL LIMEN_BEHAVIOR_POLYFILL_GRAPH
#define LIMEN_BEHAVIOR_POLYFILL_SAFE(f)\
	const bool forwardIteration = true;\
	if ( forwardIteration ) for ( auto& behavior : m_behaviors ) behavior.f(self);\
	else for ( auto it = m_behaviors.rbegin(); it != m_behaviors.rend(); ++it ) it->f(self);

#define LIMEN_BEHAVIOR_POLYFILL_FAST(f) for ( auto& behavior : m_behaviors ) behavior.f(self);
#define LIMEN_BEHAVIOR_POLYFILL_GRAPH(f) for ( auto& fun : m_graph.f ) fun(self);

void limen::Behaviors::initialize() {
	limen::Object& self = *((limen::Object*) this);
//	if ( !self.isValid() ) return;
	LIMEN_BEHAVIOR_POLYFILL(initialize)
}
void limen::Behaviors::tick() {
	limen::Object& self = *((limen::Object*) this);
	if ( !self.isValid() ) return;
//	if ( !m_graph.tickMT.empty() ) limen::thread::queue(m_graph.tickMT);
	if ( m_graph.tick.serial.empty() && m_graph.tick.parallel.empty() ) return;
#if LIMEN_GRAPH_PRINT_TRACE
	LIMEN_TIMER_MULTITRACE_START("Starting tick: {}", limen::string::toString( self ));
	for ( auto& behavior : m_behaviors ) {
		if ( behavior.traits.ticks ) {
			auto& fun = behavior.tick;
			LIMEN_MSG_DEBUG_IN(Engine, "{}: {}", limen::string::toString(self), behavior.type.name().str() );
			fun(self);
		}
	}
	LIMEN_TIMER_MULTITRACE_END("Finished tick: {}", limen::string::toString( self ))
#else
	LIMEN_BEHAVIOR_POLYFILL(tick.serial)
	LIMEN_BEHAVIOR_POLYFILL(tick.parallel)
#endif
}
void limen::Behaviors::render() {
	limen::Object& self = *((limen::Object*) this);
	if ( !self.isValid() ) return;
	if ( m_graph.render.empty() ) return;
#if LIMEN_GRAPH_PRINT_TRACE
	LIMEN_TIMER_MULTITRACE_START("Starting render: {}", limen::string::toString( self ));
	for ( auto& fun : m_graph.render ) {
		fun(self);
		LIMEN_TIMER_MULTITRACE("");
	}
	LIMEN_TIMER_MULTITRACE_END("Finished render: {}", limen::string::toString( self ))
#else
	LIMEN_BEHAVIOR_POLYFILL(render)
#endif
}
void limen::Behaviors::destroy() {
	limen::Object& self = *((limen::Object*) this);
	// its hooks first (where ObjectBehavior's destroy took them), uid or not: one never initialized may have bound some, and its handlers outlived it
	self.unhook();
	if ( !self.isValid() ) return;
	LIMEN_BEHAVIOR_POLYFILL(destroy)
	self.unsetUid(); // after all of them: the first (ObjectBehavior's) did it, and the rest saw uid 0
	m_behaviors.clear();
	m_graph.initialize.clear();
	m_graph.tick.serial.clear();
	m_graph.tick.parallel.clear();
	m_graph.render.clear();
	m_graph.destroy.clear();
}