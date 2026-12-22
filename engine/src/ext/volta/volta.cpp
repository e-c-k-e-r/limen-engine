#if LIMEN_USE_VOLTA
#include <limen/ext/volta/volta.h>
#include <limen/engine/agent/agent.h>
#include <limen/utils/serialize/serializer.h>

#include <volta/volta.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <sstream>
#include <mutex>
#include <thread>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>

namespace {
	std::unique_ptr<::volta::Engine> engine;
	std::thread loader;
	std::atomic<int> state{ 0 }; // 0 off, 1 loading, 2 ready, 3 failed
	std::string failure;

	struct {
		std::string system = "You are {agent}, who lives in a small town. Decide what to do next by calling one of the tools. If you talk, say one short sentence in character.";
		int maxTokens = 128; // a call is ~30 (a sentence to say in it): room for a long one (its thought channel is banned without thinking)
		float temperature = 0.8f;
	} settings;

	// the planner's replies: how many, how many had no call, the most tokens one took (what max_tokens is measured against)
	std::atomic<size_t> planned{ 0 }, unplanned{ 0 };
	std::atomic<int> mostTokens{ 0 };
	// what the agents ask of the model, answered on volta's thread and read on the main one
	class Planner : public limen::agent::Planner {
	public:
		uint64_t submit( const limen::agent::Request& request ) override {
			const uint64_t id = m_next++;
			std::string system = settings.system;
			for ( size_t at; ( at = system.find( "{agent}" ) ) != std::string::npos; ) system.replace( at, 7, request.agent );

			limen::Serializer body = limen::Serializer( limen::stl::string( "{}" ) );
			body["messages"][0]["role"] = "system";
			body["messages"][0]["content"] = system;
			body["messages"][1]["role"] = "user";
			body["messages"][1]["content"] = request.summary;
			body["tools"] = request.tools; // the registry's are Anthropic-shaped, which volta takes as is
			body["tool_choice"] = "required";
			body["enable_thinking"] = false;
			body["max_tokens"] = settings.maxTokens;
			body["temperature"] = settings.temperature;

			const uint64_t chat = ext::volta::chat( body.serialize(), [this, id]( const ext::volta::Result& result ) {
				limen::agent::Reply reply;
				reply.ok = result.ok && !result.tool.empty();
				++::planned; if ( !reply.ok ) ++::unplanned;
				for ( int most = ::mostTokens.load(); result.completionTokens > most && !::mostTokens.compare_exchange_weak( most, result.completionTokens ); );
				reply.action = result.tool;
				if ( reply.ok ) reply.arguments = limen::Serializer( limen::stl::string( result.arguments.empty() ? "{}" : result.arguments ) );
				else reply.error = !result.error.empty() ? result.error : FMT_FORMAT( "no tool call ({}, {} tokens, {} of reasoning): {}", result.finish, result.completionTokens, result.reasoning.size(), ( result.content.empty() ? result.reasoning : result.content ).substr( 0, 160 ) );
				std::lock_guard<std::mutex> lock( m_mutex );
				m_chats.erase( id );
				if ( !m_cancelled.erase( id ) ) m_replies[id] = reply;
			});
			std::lock_guard<std::mutex> lock( m_mutex );
			if ( !chat ) {
				limen::agent::Reply reply;
				reply.error = "volta refused the request";
				m_replies[id] = reply;
			} else if ( !m_replies.count( id ) ) m_chats[id] = chat;
			return id;
		}
		bool poll( uint64_t id, limen::agent::Reply& reply ) override {
			std::lock_guard<std::mutex> lock( m_mutex );
			auto it = m_replies.find( id );
			if ( it == m_replies.end() ) return false;
			reply = it->second;
			m_replies.erase( it );
			return true;
		}
		void cancel( uint64_t id ) override {
			uint64_t chat = 0;
			{
				std::lock_guard<std::mutex> lock( m_mutex );
				auto it = m_chats.find( id );
				if ( it != m_chats.end() ) { chat = it->second; m_chats.erase( it ); m_cancelled.insert( id ); } // its Finish still comes
				m_replies.erase( id );
			}
			if ( chat ) ext::volta::cancel( chat );
		}
	private:
		std::atomic<uint64_t> m_next{ 1 };
		std::mutex m_mutex;
		limen::stl::unordered_map<uint64_t, uint64_t> m_chats;
		limen::stl::unordered_map<uint64_t, limen::agent::Reply> m_replies;
		limen::stl::unordered_set<uint64_t> m_cancelled;
	};
	Planner* planner = NULL;
	bool planning = false;

	std::mutex voicesMutex;
	limen::stl::unordered_set<std::string> voices; // speakers whose voice volta has
	std::atomic<size_t> spoken{ 0 };

	void installPlanner() {
		if ( !planning || state != 2 || !engine || !engine->has_text() ) return;
		if ( !planner ) planner = new Planner;
		limen::agent::setPlanner( planner );
	}
}

void ext::volta::initialize( const limen::stl::string& config ) {
	if ( state != 0 ) return;

	limen::Serializer launch = limen::Serializer( limen::stl::string( "{}" ) );
	limen::Serializer given = limen::Serializer( config );
	if ( given.is<limen::stl::string>() ) { // a path to a launch config, anywhere on disk
		std::ifstream file( given.as<limen::stl::string>() );
		std::stringstream text;
		text << file.rdbuf();
		if ( !file ) { LIMEN_MSG_ERROR( "[volta] can't read {}", given.as<limen::stl::string>() ); }
		else launch = limen::Serializer( limen::stl::string( text.str() ) );
	} else launch = given;
	if ( launch["planner"].is<limen::stl::string>() ) settings.system = launch["planner"].as<limen::stl::string>();
	if ( ext::json::isObject( launch["planner"] ) ) {
		settings.system = launch["planner"]["system"].as<limen::stl::string>( settings.system );
		settings.maxTokens = launch["planner"]["max_tokens"].as<int>( settings.maxTokens );
		settings.temperature = launch["planner"]["temperature"].as<float>( settings.temperature );
	}
	launch.erase( "planner" );
	// volta's arena is all of the free VRAM unless it is told (it has no default: a size too small for the model ends the process)
	if ( !launch["options"]["arena_gib"].is<int>() ) launch["options"]["arena_gib"] = 6;
	if ( !launch["options"]["max_seq"].is<int>() ) launch["options"]["max_seq"] = 8192;
	if ( !launch["options"]["log_level"].is<limen::stl::string>() ) launch["options"]["log_level"] = "warn";

	::volta::set_log_callback( []( ::volta::LogLevel level, const std::string& line ) {
		if ( level == ::volta::LogLevel::Error ) { LIMEN_MSG_ERROR( "[volta] {}", line ); }
		else if ( level == ::volta::LogLevel::Warn ) { LIMEN_MSG_WARNING( "[volta] {}", line ); }
		else LIMEN_MSG_INFO( "[volta] {}", line );
	});

	const std::string text = launch.serialize();
	state = 1;
	loader = std::thread( [text]() {
		std::string error;
		auto loaded = ::volta::Engine::create( text, &error );
		if ( !loaded ) {
			failure = error;
			state = 3;
			LIMEN_MSG_ERROR( "[volta] failed to load: {}", error );
			return;
		}
		engine = std::move( loaded );
		state = 2;
		LIMEN_MSG_INFO( "[volta] ready (text: {}, speech: {})", engine->has_text(), engine->has_speech() );
	});
}
bool ext::volta::ready() {
	if ( state == 2 && planning && limen::agent::planner() != ::planner ) installPlanner();
	return state == 2;
}
limen::stl::string ext::volta::status() {
	switch ( state.load() ) {
		case 0: return "off";
		case 1: return "loading";
		case 2: {
			size_t kept = 0;
			{ std::lock_guard<std::mutex> lock( voicesMutex ); kept = voices.size(); }
			return FMT_FORMAT( "ready (text {}, speech {}, planner {}: {} replies, {} without a call, at most {} of {} tokens; {} lines spoken, {} voices kept)", engine->has_text(), engine->has_speech(), ::planner && limen::agent::planner() == ::planner ? "on" : "off", ::planned.load(), ::unplanned.load(), ::mostTokens.load(), settings.maxTokens, spoken.load(), kept );
		}
		default: return "failed: " + failure;
	}
}
uint64_t ext::volta::chat( const limen::stl::string& body, const std::function<void( const Result& )>& done ) {
	if ( state != 2 || !engine->has_text() ) return 0;
	auto result = std::make_shared<Result>();
	std::string error;
	const uint64_t id = engine->chat( body, [result, done]( const ::volta::ChatEvent& event ) {
		switch ( event.type ) {
			case ::volta::ChatEvent::Type::Content: result->content += event.text; break;
			case ::volta::ChatEvent::Type::Reasoning: result->reasoning += event.text; break;
			case ::volta::ChatEvent::Type::ToolCall:
				if ( result->tool.empty() ) { result->tool = event.tool_name; result->arguments = event.tool_arguments; }
				break;
			case ::volta::ChatEvent::Type::Finish:
				result->finish = event.finish_reason;
				result->ok = event.finish_reason != "cancelled";
				result->promptTokens = event.prompt_tokens;
				result->cachedTokens = event.cached_tokens;
				result->completionTokens = event.completion_tokens;
				result->ttft = event.ttft_ms;
				result->rate = event.decode_tok_s;
				done( *result );
				break;
		}
		return true;
	}, &error );
	if ( !id ) LIMEN_MSG_ERROR( "[volta] chat refused: {}", error );
	return id;
}
void ext::volta::cancel( uint64_t id ) {
	if ( state == 2 ) engine->cancel( id );
}
bool ext::volta::speak( const limen::stl::string& body, const std::function<void( bool, const pod::PCM&, const limen::stl::string& )>& done, const limen::stl::string& speaker ) {
	if ( state != 2 || !engine->has_speech() ) return false;
	limen::Serializer request = limen::Serializer( body );
	bool remember = false;
	if ( !speaker.empty() ) {
		std::lock_guard<std::mutex> lock( voicesMutex );
		if ( voices.count( speaker ) ) request["voice"] = speaker;
		else { request["seed"] = (uint64_t) ( std::hash<std::string>()( speaker ) & 0x7FFFFFFF ); remember = true; }
	}
	engine->speak_async( request.serialize(), [done, speaker, remember]( bool ok, ::volta::Speech& speech, const std::string& error ) {
		if ( ok && remember ) {
			// done runs on the speech thread with nothing held, so the voice can be added here
			bool needed = false;
			{ std::lock_guard<std::mutex> lock( voicesMutex ); needed = !voices.count( speaker ); }
			std::string failed;
			if ( needed && engine->add_voice( speaker, speech.pcm, speech.sample_rate, &failed ) ) { std::lock_guard<std::mutex> lock( voicesMutex ); voices.insert( speaker ); }
			else if ( !failed.empty() ) LIMEN_MSG_WARNING( "[volta] no voice for {}: {}", speaker, failed );
		}
		pod::PCM pcm;
		if ( ok ) {
			++spoken;
			pcm.samples.reserve( speech.pcm.size() );
			for ( float v : speech.pcm ) pcm.samples.emplace_back( (int16_t) std::lround( std::clamp( v, -1.0f, 1.0f ) * 32767.0f ) );
			pcm.sampleRate = speech.sample_rate;
			pcm.channels = 1;
		}
		done( ok, pcm, error );
	});
	return true;
}
void ext::volta::plan( bool enabled ) {
	planning = enabled;
	if ( enabled ) installPlanner();
	else if ( ::planner && limen::agent::planner() == ::planner ) limen::agent::setPlanner( NULL );
}
void ext::volta::terminate() {
	if ( loader.joinable() ) loader.join();
	if ( ::planner && limen::agent::planner() == ::planner ) limen::agent::setPlanner( NULL );
	engine.reset();
	voices.clear();
	delete ::planner;
	::planner = NULL;
	state = 0;
}
#endif
