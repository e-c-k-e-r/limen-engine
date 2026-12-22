#pragma once

#include <limen/config.h>

#if LIMEN_USE_VOLTA

#include <limen/utils/memory/string.h>
#include <limen/utils/audio/audio.h>
#include <functional>

namespace ext {
	namespace volta {
		// what a chat reply came to: its text, its first tool call, and why it ended
		struct LIMEN_API Result {
			bool ok = false;
			limen::stl::string content, reasoning, tool, arguments, finish, error;
			int promptTokens = 0, cachedTokens = 0, completionTokens = 0;
			double ttft = 0.0, rate = 0.0;
		};

		// config is a volta_server launch config as json; loads on a thread of its own (models take a while)
		void LIMEN_API initialize( const limen::stl::string& config );
		bool LIMEN_API ready();
		limen::stl::string LIMEN_API status();
		// an OpenAI chat-completions body; done is called on volta's thread
		uint64_t LIMEN_API chat( const limen::stl::string& body, const std::function<void( const Result& )>& done );
		void LIMEN_API cancel( uint64_t id );
		// a /v1/audio/speech body; done is called on volta's speech thread
		// speaker: its first line is sampled by a seed of the name and kept as its voice, which later lines use
		bool LIMEN_API speak( const limen::stl::string& body, const std::function<void( bool ok, const pod::PCM& pcm, const limen::stl::string& error )>& done, const limen::stl::string& speaker = "" );
		// the agents' planner, chosen by the model (null until ready)
		void LIMEN_API plan( bool enabled );
		void LIMEN_API terminate();
	}
}

#endif
