#pragma once

#include <limen/config.h>
#include <limen/utils/string/string.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <mutex>

//#define LIMEN_INPUT_USE_ENUM_MOUSE 1

namespace limen {
	namespace console {
		struct Command {
			typedef std::function<limen::stl::string( const limen::stl::string& )> function_t;

			limen::stl::string description;
			function_t callback;
		};
		extern LIMEN_API limen::stl::unordered_map<limen::stl::string, limen::console::Command> commands;
		extern LIMEN_API limen::stl::vector<limen::stl::string> log;
		LIMEN_API std::mutex& logMutex(); // (what is written to `log` is written under it: workers log too, and what reads it, the window of the console, holds it while it does)
		extern LIMEN_API limen::stl::vector<limen::stl::string> history;

		void LIMEN_API initialize();
		// headless command session: drains the stdin/socket queues; call every frame while limen::headless
		void LIMEN_API pump();
		void LIMEN_API terminate(); // stops the command socket (unlink included) and the stdin reader; idempotent

		void LIMEN_API clear();
		void LIMEN_API print( const limen::stl::string& );

		limen::stl::string LIMEN_API execute( const limen::stl::string& );
		limen::stl::string LIMEN_API execute( const limen::stl::string&, const limen::stl::string& );

		// callback( ["arg1", "arg2"] )
		void LIMEN_API registerCommand( const limen::stl::string&, const limen::stl::string&, const std::function<limen::stl::string( const limen::stl::vector<limen::stl::string>& )>& );
		// callback( "arg1 arg2" )
		void LIMEN_API registerCommand( const limen::stl::string&, const limen::stl::string&, const std::function<limen::stl::string(const limen::stl::string&)>& );
		// callback()
		void LIMEN_API registerCommand( const limen::stl::string&, const limen::stl::string&, const std::function<limen::stl::string()>& );
		bool LIMEN_API unregisterCommand( const limen::stl::string& );
	}
}
