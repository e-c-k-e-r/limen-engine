#pragma once

#include "context.h"

namespace spec {
	namespace unknown {
		class LIMEN_API_VAR Context : public spec::uni::Context {
		public:
			LIMEN_API_CALL Context( uni::Context* shared, const Context::Settings& settings = Settings() ) {}
			LIMEN_API_CALL Context( uni::Context* shared, const Context::Settings& settings, const Context::window_t& window ) {}
			LIMEN_API_CALL Context( uni::Context* shared, const Context::Settings& settings, unsigned int width, unsigned int height ) {}
			~Context() {}

			virtual void LIMEN_API_CALL terminate() {}

			virtual bool LIMEN_API_CALL makeCurrent() { return false; }
			virtual void LIMEN_API_CALL setVerticalSyncEnabled(bool enabled) {}
			virtual void LIMEN_API_CALL display() {}
		protected:
			virtual void LIMEN_API_CALL create( uni::Context* shared ){}
		};
	}
	typedef spec::unknown::Context Context;
}