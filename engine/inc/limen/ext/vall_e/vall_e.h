#pragma once

#include <limen/config.h>

#if LIMEN_USE_VALL_E

#include <vall_e.cpp/vall_e.h>
#include <limen/utils/audio/audio.h>

namespace ext {
	namespace vall_e {
		void LIMEN_API initialize( const std::string& model_path = "", const std::string& encodec_path = "" );
		pod::PCM LIMEN_API generate( const std::string& text, const std::string& prom, const std::string& lang = "en" );
		void LIMEN_API terminate();
	}
}

#endif