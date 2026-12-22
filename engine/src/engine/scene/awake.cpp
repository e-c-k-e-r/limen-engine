#include <limen/engine/scene/awake.h>

void limen::scene::Awake::reset( const limen::stl::vector<const token_t*>& tokens ) {
	m_tokens = tokens;
	m_list.resize( m_tokens.size() );
	for ( size_t i = 0; i < m_tokens.size(); ++i ) {
		m_tokens[i]->slot = (uint32_t) i;
		m_tokens[i]->parkedIn.store( NULL, std::memory_order_seq_cst );
		m_list[i] = (uint32_t) i;
	}
	m_queue.clear();
}
void limen::scene::Awake::drain() {
	m_queue.take( m_woken );
	if ( m_woken.empty() ) return;
	m_added.clear();
	for ( auto* token : m_woken ) {
		const uint32_t slot = token->slot;
		if ( slot >= m_tokens.size() || m_tokens[slot] != token ) continue;
		if ( token->parkedIn.load( std::memory_order_relaxed ) != &m_queue ) continue; // woken twice since the last call
		token->parkedIn.store( NULL, std::memory_order_seq_cst );
		m_added.emplace_back( slot );
	}
	if ( m_added.empty() ) return;
	std::sort( m_added.begin(), m_added.end() );
	m_merged.resize( m_list.size() + m_added.size() );
	std::merge( m_list.begin(), m_list.end(), m_added.begin(), m_added.end(), m_merged.begin() );
	m_list.swap( m_merged );
}
