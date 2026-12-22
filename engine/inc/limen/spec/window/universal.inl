template<typename T>
void spec::uni::Window::pushEvent( const limen::hook::name_t& name, const T& payload ) {
	auto& event = this->m_events.emplace();
	event.name = name;
	event.payload = limen::hook::payload( payload );
}