#pragma once

#include <limen/config.h>
#include <limen/utils/component/component.h>
#include <limen/utils/memory/vector.h>

#include <algorithm>

namespace limen {
	namespace scene {
		// entities that may have a tick, parked here when all their behaviors sleep (cache miss on SH4)
		class LIMEN_API Awake {
		public:
			typedef limen::Component::WakeToken token_t;
		protected:
			limen::stl::vector<const token_t*> m_tokens;
			limen::stl::vector<uint32_t> m_list;
			limen::stl::vector<uint32_t> m_added; // scratch
			limen::stl::vector<uint32_t> m_merged;
			limen::stl::vector<const token_t*> m_woken;
			limen::Component::WakeQueue m_queue;
		public:
			void reset( const limen::stl::vector<const token_t*>& tokens );
			// puts back the entries that were woken since the last call
			void drain();
			// takes off the list and parks the entries for which `asleep( entry )` is true
			template<typename F> void park( F&& asleep ) {
				size_t keep = 0;
				for ( size_t n = 0; n < m_list.size(); ++n ) {
					const uint32_t entry = m_list[n];
					if ( asleep( entry ) ) {
						const token_t* token = m_tokens[entry];
						token->parkedIn.store( &m_queue, std::memory_order_seq_cst );
						// wake() between the check and the store missed `parkedIn`, look again
						if ( asleep( entry ) ) continue;
						token->parkedIn.store( NULL, std::memory_order_seq_cst );
					}
					m_list[keep++] = entry;
				}
				m_list.resize( keep );
			}
			const limen::stl::vector<uint32_t>& entries() const { return m_list; }
			size_t size() const { return m_tokens.size(); }
		};
	}
}
