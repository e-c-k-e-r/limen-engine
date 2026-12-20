#include <uf/engine/behavior/behavior.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/thread/thread.h>

#define UF_GRAPH_PRINT_TRACE 0

uf::Behaviors::container_t& uf::Behaviors::getBehaviors() { return m_behaviors; }
const uf::Behaviors::container_t& uf::Behaviors::getBehaviors() const { return m_behaviors; }
bool uf::Behaviors::hasBehavior( const pod::Behavior& target ) {
	auto& type = target.type;
	for ( auto& behavior : m_behaviors ) if ( behavior.type == type ) return true;
	return false;
}
void uf::Behaviors::addBehavior( const pod::Behavior& behavior, bool first ) {
	if ( hasBehavior( behavior ) ) return;
	if ( first ) m_behaviors.insert( m_behaviors.begin(), behavior );
	else m_behaviors.emplace_back(behavior);
	generateGraph();
}
void uf::Behaviors::removeBehavior( const pod::Behavior& behavior ) {
	auto& type = behavior.type;
	auto it = std::find_if( m_behaviors.begin(), m_behaviors.end(), [&]( const pod::Behavior& b ) { return b.type == type; } ); // was `type == behavior.type`: always true, so it dropped the first behavior and the requested one stayed bound
	if ( it == m_behaviors.end() ) return;
	m_behaviors.erase(it);
	generateGraph();
}
uf::Behaviors::Graph& uf::Behaviors::getGraph() {
//	if ( m_graph.initialize.size() != m_behaviors.size() ) generateGraph(); // should never actually happen, so no need to actually check
	return m_graph;
}
const uf::Behaviors::Graph& uf::Behaviors::getGraph() const { return m_graph; }
void uf::Behaviors::generateGraph() {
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
	uf::Object* self = (uf::Object*) this;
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

	uf::scene::invalidateGraphs();
}

#define UF_BEHAVIOR_POLYFILL UF_BEHAVIOR_POLYFILL_GRAPH
#define UF_BEHAVIOR_POLYFILL_SAFE(f)\
	const bool forwardIteration = true;\
	if ( forwardIteration ) for ( auto& behavior : m_behaviors ) behavior.f(self);\
	else for ( auto it = m_behaviors.rbegin(); it != m_behaviors.rend(); ++it ) it->f(self);

#define UF_BEHAVIOR_POLYFILL_FAST(f) for ( auto& behavior : m_behaviors ) behavior.f(self);
#define UF_BEHAVIOR_POLYFILL_GRAPH(f) for ( auto& fun : m_graph.f ) fun(self);

void uf::Behaviors::initialize() {
	uf::Object& self = *((uf::Object*) this);
//	if ( !self.isValid() ) return;
	UF_BEHAVIOR_POLYFILL(initialize)
}
void uf::Behaviors::tick() {
	uf::Object& self = *((uf::Object*) this);
	if ( !self.isValid() ) return;
//	if ( !m_graph.tickMT.empty() ) uf::thread::queue(m_graph.tickMT);
	if ( m_graph.tick.serial.empty() && m_graph.tick.parallel.empty() ) return;
#if UF_GRAPH_PRINT_TRACE
	UF_TIMER_MULTITRACE_START("Starting tick: {}", uf::string::toString( self ));
	for ( auto& behavior : m_behaviors ) {
		if ( behavior.traits.ticks ) {
			auto& fun = behavior.tick;
			UF_MSG_DEBUG_IN(Engine, "{}: {}", uf::string::toString(self), behavior.type.name().str() );
			fun(self);
		}
	}
	UF_TIMER_MULTITRACE_END("Finished tick: {}", uf::string::toString( self ))
#else
	UF_BEHAVIOR_POLYFILL(tick.serial)
	UF_BEHAVIOR_POLYFILL(tick.parallel)
#endif
}
void uf::Behaviors::render() {
	uf::Object& self = *((uf::Object*) this);
	if ( !self.isValid() ) return;
	if ( m_graph.render.empty() ) return;
#if UF_GRAPH_PRINT_TRACE
	UF_TIMER_MULTITRACE_START("Starting render: {}", uf::string::toString( self ));
	for ( auto& fun : m_graph.render ) {
		fun(self);
		UF_TIMER_MULTITRACE("");
	}
	UF_TIMER_MULTITRACE_END("Finished render: {}", uf::string::toString( self ))
#else
	UF_BEHAVIOR_POLYFILL(render)
#endif
}
void uf::Behaviors::destroy() {
	uf::Object& self = *((uf::Object*) this);
	// its hooks first (where ObjectBehavior's destroy took them), uid or not: one never initialized may have bound some, and its handlers outlived it
	self.unhook();
	if ( !self.isValid() ) return;
	UF_BEHAVIOR_POLYFILL(destroy)
	self.unsetUid(); // after all of them: the first (ObjectBehavior's) did it, and the rest saw uid 0
	m_behaviors.clear();
	m_graph.initialize.clear();
	m_graph.tick.serial.clear();
	m_graph.tick.parallel.clear();
	m_graph.render.clear();
	m_graph.destroy.clear();
}