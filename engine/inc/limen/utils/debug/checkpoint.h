#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

namespace pod {
	struct LIMEN_API Checkpoint {
		enum Type {
			GENERIC = 0,
			BEGIN,
			END,
		};

		pod::Checkpoint::Type type = Type::GENERIC;
		limen::stl::string name = "";
		limen::stl::string info = "";
		pod::Checkpoint* previous = NULL;
	};
}

namespace limen {
	namespace checkpoint {
		pod::Checkpoint* LIMEN_API allocate( const pod::Checkpoint& );
		pod::Checkpoint* LIMEN_API allocate( pod::Checkpoint::Type, const limen::stl::string&, const limen::stl::string&, pod::Checkpoint* = NULL );
		void LIMEN_API deallocate( pod::Checkpoint& );
		void LIMEN_API deallocate( pod::Checkpoint* );
		limen::stl::string LIMEN_API traverse( pod::Checkpoint& );
		limen::stl::string LIMEN_API traverse( pod::Checkpoint* );
	}
}

#define LIMEN_CHECKPOINT_INFO(...) FMT_FORMAT("{}:{}@{}", __FILE__, __FUNCTION__, __LINE__)
#define LIMEN_CHECKPOINT_MARK(COMMAND_BUFFER, TYPE, NAME, ...) markCommandBuffer( COMMAND_BUFFER, TYPE, NAME, LIMEN_CHECKPOINT_INFO() );