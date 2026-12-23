#include "main.h"
#include "client/headless.h"

#include <limen/utils/io/fmt.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/time/time.h>
#include <limen/utils/window/payloads.h>

#include <limen/utils/memory/pool.h>
#include <limen/utils/init/init.h>
#include <limen/spec/renderer/universal.h>


#include <filesystem>
#include <signal.h>
#include <cstdlib>
#if LIMEN_ENV_LINUX
#include <execinfo.h>
#include <unistd.h>
#endif
#if !LIMEN_ENV_DREAMCAST
#include <thread>
#include <chrono>
#endif

namespace {
	bool killing = true;
	volatile sig_atomic_t signalExit = 0;
	namespace handlers {

		void term( int sig ) {
			signalExit = 1;
		}

		void exit() {
		#if LIMEN_ENV_DREAMCAST
			arch_stk_trace(1);
		#endif

			limen::vfs::mkdir( "user://logs" );
			if ( FILE* output = fopen( limen::vfs::resolveBase( "user://logs/crash.txt" ).c_str(), "w" ) ) { // (on disk, not through the VFS)
				for ( const auto& str : limen::io::logHistory() ) { fputs( str.c_str(), output ); fputc( '\n', output ); }
				fclose( output );
			}
			
			if ( client::terminated ) return;
			LIMEN_MSG_INFO("Termination via std::atexit()!");
			
			client::ready = false;
			//ext::ready = false;
			limen::ready = false;
			
			client::terminated = true;
			
			ext::terminate();
			limen::terminate();
			client::terminate();
		}

		// print the faulting thread's stack to stderr, pipe through c++filt
		void backtrace() {
		#if LIMEN_ENV_LINUX
			void* frames[64];
			int count = ::backtrace( frames, 64 );
			::backtrace_symbols_fd( frames, count, STDERR_FILENO );
		#endif
		}

		void abrt( int sig ) {
			LIMEN_MSG_ERROR("Abort detected");
			backtrace();
		#if LIMEN_ENV_DREAMCAST
			arch_stk_trace(1);
			exit();
		#else
			if ( ::killing ) {
				std::_Exit(0);
			} else if ( !client::terminated ) {
				::killing = true;
				exit();
			}
		#endif
		}

		void segv( int sig ) {
			LIMEN_MSG_ERROR("Segfault detected");
			backtrace();
		#if LIMEN_ENV_DREAMCAST
			arch_stk_trace(1);
			exit();
		#else
			if ( ::killing ) {
				std::_Exit(0);
			} else if ( !client::terminated ) {
				::killing = true;
				exit();
			}
		#endif
		}
	}
}

int main(int argc, char** argv){
	for ( size_t i = 0; i < argc; ++i ) {
		char* c_str = argv[i];
		std::string string(argv[i]);
		limen::arguments.emplace_back(string);
	}

	for ( int i = 1; i < argc; ++i ) if ( std::string( argv[i] ) == "--headless" ) limen::headless = true;
	if ( const char* env = getenv( "LIMEN_RENDERER" ) ) limen::rendererRequested = env;
	for ( int i = 1; i + 1 < argc; ++i ) if ( std::string( argv[i] ) == "--renderer" ) limen::rendererRequested = argv[i + 1];
	if ( const char* env = getenv( "LIMEN_HEADLESS" ) ) if ( env[0] == '1' ) limen::headless = true;
	for ( int i = 1; i < argc; ++i ) if ( std::string( argv[i] ) == "--io-socket" ) {
		limen::socketRequested = true;
		if ( i + 1 < argc && std::string( argv[i+1] ) != "--headless" && argv[i+1][0] != '-' ) limen::socketPath = argv[++i];
		else limen::socketPath = "engine.sock";
		break;
	}
	std::atexit(::handlers::exit);
	signal(SIGABRT, ::handlers::abrt);
	signal(SIGSEGV, ::handlers::segv);
	signal(SIGINT, ::handlers::term);
	signal(SIGTERM, ::handlers::term);

	limen::init::run();
	client::initialize();
	ext::load();
	limen::initialize();
	ext::initialize();

	// For Multithreaded initialization
	while ( !client::ready || !limen::ready ) {
		static pod::Timer<long long> timer(false);
		static double next = 1;
		if ( !timer.running() ) timer.start();

		if ( timer.elapsed().asDouble() >= next ) {
		//	LIMEN_MSG_INFO("Waiting for " << ( client::ready ? "client" : "extension / engine" ) << " to initialize... Retrying in " << next << " seconds.");
			LIMEN_MSG_INFO("Waiting for {} to initialize; retrying in {} seconds", ( client::ready ? "client" : "extension / engine" ), next);
			next *= 2;
		}
	}

	while ( client::ready && limen::ready && !signalExit ) {
		if ( limen::paused && limen::stepBudget == 0 ) {
			client::tick();
		#if !LIMEN_ENV_DREAMCAST
			std::this_thread::sleep_for( std::chrono::milliseconds( 2 ) );
		#endif
			continue;
		}
		if ( limen::paused ) --limen::stepBudget;
		++limen::time::frame;
		
	#if LIMEN_EXCEPTIONS
		try {	
	#endif
			if ( limen::renderer::settings::experimental::dedicatedThread /*&& !limen::renderer::states::rebuild*/ ) {
			//	auto& thread = limen::thread::fetchWorker();
				auto& thread = limen::thread::get("Render");
				limen::thread::queue(thread, [&]{
					ext::render();
					limen::render();
					client::render();
				});
				
				client::tick();
				ext::tick();
				limen::tick();

				limen::thread::wait( thread );
			} else {
				client::tick();
				limen::tick();
				ext::tick();

				ext::render();
				limen::render();
				client::render();
			}
	#if LIMEN_EXCEPTIONS
		} catch ( std::runtime_error& e ) {
			LIMEN_MSG_ERROR("RUNTIME ERROR: {}", e.what());
			abort();
		} catch ( std::exception& e ) {
			LIMEN_MSG_ERROR("EXCEPTION ERROR: {}", e.what());
			abort();
		} catch ( bool handled ) {
			if (!handled) {
				LIMEN_MSG_ERROR("UNHANDLED ERROR: {}", "???");
				abort();
			}
		} catch ( ... ) {
			LIMEN_MSG_ERROR("UNKNOWN ERROR: {}", "???");
			abort();
		}
	#endif
	}
	client::headless::terminate();
	if ( !client::terminated ) {
		client::terminated = true;
		LIMEN_MSG_INFO("Natural termination!");
		ext::terminate();
		limen::terminate();
		client::terminate();
	}
	return 0;
}
