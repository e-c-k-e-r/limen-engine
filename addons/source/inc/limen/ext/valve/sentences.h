#pragma once
#if LIMEN_USE_VALVE
#include <limen/config.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>

namespace ext {
	namespace valve {
		// Half-Life 2's sentences (scripts/sentences.txt): those of a group (METROPOLICE_IDLE: METROPOLICE_IDLE0, METROPOLICE_IDLE1...), each
		// with how long it lasts ({Len}); none: empty
		struct Sentence { limen::stl::string name; float length = 0.0f; };
		limen::stl::vector<Sentence> sentencesOf( const limen::stl::string& group );
		// valve-sentence://<name>[@<speaker>].wav: a sentence as one wave, its words one after the other as Source's sentence player says them
		// (vox.cpp: a comma's and a period's pause, each word's volume, pitch and start and end; a speaker's own name and number by its seed)
		limen::vfs::Mount mountSentences();
	}
}
#endif
