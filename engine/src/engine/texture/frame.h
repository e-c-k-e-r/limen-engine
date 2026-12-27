#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// the frame its textures' animations show, told by I/O: set, one on, or run from one frame to another over a while, once or round (Source's
// env_texturetoggle and material_modify_control's $frame). Ticks only while it runs
namespace limen {
	namespace TextureFrameBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<limen::stl::string> textures; // their keys
			bool wrap = false; // one on from the last is the first, else the last
			// runtime: the frame shown (-1: their own), a run from one to another from `start` over `seconds`, in whole frames when stepped
			struct { float frame = -1.0f, from = 0.0f, to = 0.0f; double start = 0.0; float seconds = 0.0f; bool running = false, loop = false, stepped = false; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// its textures shown at a frame now (a run stops)
		void LIMEN_API show( limen::Object&, float frame );
		// the frame its run shows `at` seconds; its frame when not running
		float LIMEN_API frameAt( const State&, double at );
	}
}
