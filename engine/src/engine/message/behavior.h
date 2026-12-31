#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>

namespace limen { namespace record { class Writer; class Reader; } }

// a line of text for the player: Source's game_text, env_message, Dark's TrapMessage
// no HUD line yet: showing fires OnShowMessage with its text and nothing draws it
namespace limen {
	namespace TextMessageBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string text;
			float time = 5.0f; // seconds shown
			pod::Vector3f colour = { 1, 1, 1 };
			bool use = false; // a use shows it

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// fires OnShowMessage with its text and activator
		void show( limen::Object&, size_t activator = 0 );
	}

	// a recorded message for the player, System Shock 2's e-mails and audio logs: heard from the player, its title and text a caption while it plays;
	// played once by its id (the scene's quest bit `log:<id>`, kept with its saves): by Play (Dark's TurnOn), by the player coming into its body
	// (`enter`: a room's), by a use (`use`; `take`: and it is gone, a log disc)
	namespace LogBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string id; // none: each time
			limen::stl::string title, text;
			limen::stl::string group; // what it is kept under in the log book (System Shock 2's deck)
			limen::stl::string sound; // a reference limen::sound plays
			float seconds = 0.0f; // its caption's time; 0: by its words
			bool enter = false, use = false, take = false;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// played to the player, unless its id was; fires OnPlay. False: it was
		bool LIMEN_API play( limen::Object&, size_t activator = 0 );
		bool LIMEN_API played( limen::Object& );
	}

	// the player's log book: the logs played to it (LogBehavior's with an id), in the order they came, kept with its record (saves, level changes);
	// read again from its panel (gui/logs)
	namespace LogBookBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		struct LIMEN_API Entry {
			limen::stl::string id, group, title, text, sound;
			float seconds = 0.0f;
			double at = 0.0; // the game's time it came
		};
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<Entry> entries;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// a log into its book, once by its id; false: had it, or none to keep it in
		bool LIMEN_API add( limen::Object& holder, const limen::LogBehavior::State& log );
		// an entry heard again (its sound alone: its words are its reader's to show), whatever was playing before; false: none such
		bool LIMEN_API replay( limen::Object& holder, size_t index );
	}
}
