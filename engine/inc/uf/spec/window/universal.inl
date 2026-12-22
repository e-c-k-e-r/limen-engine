template<typename T>
void spec::uni::Window::pushEvent( const uf::hook::name_t& name, const T& payload ) {
	auto& event = this->m_events.emplace();
	event.name = name;
	event.payload = uf::hook::payload( payload );
}