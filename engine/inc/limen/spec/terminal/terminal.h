#pragma once

#include <limen/config.h>
#include <limen/spec/universal.h>

namespace spec {
	namespace uni {
		class LIMEN_API Terminal {
		protected:

		public:
			void LIMEN_API_CALL clear();
			void LIMEN_API_CALL setLocale();
			void LIMEN_API_CALL hide();
			void LIMEN_API_CALL show();
			inline void LIMEN_API_CALL setVisible(bool visibility) { visibility ? this->show() : this->hide(); }
		};
	};

	class LIMEN_API Terminal : public spec::uni::Terminal {
	protected:

	public:
		spec::uni::Terminal& LIMEN_API_CALL getUniversal();

		void LIMEN_API_CALL clear();
		void LIMEN_API_CALL setLocale();
		void LIMEN_API_CALL hide();
		void LIMEN_API_CALL show();
		inline void LIMEN_API_CALL setVisible(bool visibility) { visibility ? this->show() : this->hide(); }
	};
	extern LIMEN_API spec::Terminal terminal;
}