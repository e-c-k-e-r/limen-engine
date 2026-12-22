#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/engine/property/property.h>
#include <functional>

namespace limen {
	// the settings: realms laid over each other into limen::config: what ships (configs/*.json; a Dreamcast disc's own replace the files of their names), the user's (configs/user.cfg), then the launch's (`--name=value`, never kept)
	// a setting's name is its path in limen::config ("engine.audio.volumes.sfx"). What is read while running is a block's struct: its property table read from limen::config under its prefix as it is loaded,
	// and again as a set, reset or load changes it; a setting is a property of a block (a declared one of its own, a JSON value), its changes bits how a change takes and whether a menu shows it
	namespace settings {
		enum class Apply : uint8_t {
			LIVE,     // at once (its hook)
			VIEW,     // the render modes are rebuilt
			RENDERER, // the renderer is restarted (limen::renderer::restart)
			LAUNCH,   // at the next launch
		};
		// a block's property's changes: how a change of it takes (none: at once) and that a menu shows it (declared)
		enum Changes : uint32_t { VIEW_AGAIN = 1, RENDERER_AGAIN = 2, NEXT_LAUNCH = 4, MENU = 8 };
		Apply LIMEN_API applyOf( uint32_t changes );
		uint32_t LIMEN_API changesOf( Apply );

		// a setting: from its property (find, declared), or what a declared one of its own is declared with (declare)
		struct LIMEN_API Setting {
			limen::stl::string name;
			limen::stl::string description;
			Apply apply = Apply::LIVE;
			ext::json::Value values; // what it may be: [ ... ] one of them, { "min", "max" } a number between, null anything
			limen::stl::string backend; // a backend's own (engine.ext.<backend>): RENDERER restarts only when that one draws
			bool menu = true; // a menu shows it (declared)
		};

		// a change told: `settings:<name>` and `settings:Changed`'s payload, the setting by name; what it is now is the setting's (get), or its block's struct's
		struct LIMEN_API Changed {
			limen::stl::string name;
			static const limen::property::Table& properties();
		};

		// a struct of settings: its table's properties are the settings under its prefix ("engine.scenes.gi": its `static` is engine.scenes.gi.static)
		struct LIMEN_API Block {
			limen::stl::string prefix;
			const limen::property::Table* table = nullptr;
			void* object = nullptr;
			limen::stl::string backend; // a backend's own (as a Setting's)
			std::function<void(const limen::property::Property&)> changed; // what a change of one of them makes (a set's, a reset's, a load's after its first)
		};
		// read from limen::config now once it is loaded, and again as its values change; let go by its object
		void LIMEN_API add( const Block& );
		template<limen::property::Described C> void add( const limen::stl::string& prefix, C& object, const limen::stl::string& backend = "", const std::function<void(const limen::property::Property&)>& changed = {} ) { add( Block{ prefix, &C::properties(), &object, backend, changed } ); }
		void LIMEN_API remove( const void* object );
		limen::stl::vector<const Block*> LIMEN_API blocks();
		// the blocks under or over a name ("": all) read again from limen::config (one written to while running other than by set); `tell`: what changed is told (its block's, its hook)
		void LIMEN_API refresh( const limen::stl::string& name = "", bool tell = true );

		extern LIMEN_API limen::stl::string directory; // data://configs/
		extern LIMEN_API limen::stl::string user; // data://configs/user.cfg ("": not kept)

		// objects are merged key by key, the rest replaced
		void LIMEN_API overlay( ext::json::Value& into, const ext::json::Value& from );
		// what ships: configs/*.json in name order, each a part of the one tree (rooted as limen::config is)
		limen::Serializer LIMEN_API shipped( const limen::stl::string& directory = limen::settings::directory );
		// what ships, then the user's file (`users`: its settings by name), then the launch's `--name=value`
		limen::Serializer LIMEN_API layered( const limen::stl::string& directory, const limen::stl::string& user, const limen::stl::vector<limen::stl::string>& arguments, limen::stl::map<limen::stl::string, ext::json::Value>* users = NULL );
		// limen::config, as they are laid (limen::arguments the launch's); the blocks read from it
		void LIMEN_API load();
		// the user's, as `name value` lines
		bool LIMEN_API save();

		// a setting of its own (no block has it): a block of one JSON value. One a block has is its property (its description, values and apply are the property's)
		// `changed` is bound to its hook (`settings:<name>`, a Changed), and let go when it is declared again or undeclared
		void LIMEN_API declare( const Setting&, const std::function<void(limen::settings::Changed&)>& changed = {} );
		void LIMEN_API undeclare( const limen::stl::string& name );
		// a block's property's (NULL: none has it); the ones a menu shows
		const Setting* LIMEN_API find( const limen::stl::string& name );
		limen::stl::vector<const Setting*> LIMEN_API declared();

		// what it is now (a block's property: its struct's), and without the user's (null: none; a block's property not shipped: its default)
		ext::json::Value LIMEN_API get( const limen::stl::string& name );
		ext::json::Value LIMEN_API fallback( const limen::stl::string& name );
		// "" or why not: written into limen::config, kept as the user's (saved) if `keep`, the blocks it is in read again, per their properties' apply (the view rebuilt or the renderer restarted),
		// what changed told: its block's, its hook (`settings:<name>`, a Changed; then `settings:Changed`)
		limen::stl::string LIMEN_API set( const limen::stl::string& name, const ext::json::Value& value, bool keep = true );
		void LIMEN_API reset( const limen::stl::string& name );
		bool LIMEN_API changed( const limen::stl::string& name ); // the user's

		// a line of user.cfg: `name value`, the name quoted if it has a space, the value JSON or else a word
		bool LIMEN_API parse( const limen::stl::string& line, limen::stl::string& name, ext::json::Value& value );
		limen::stl::string LIMEN_API line( const limen::stl::string& name, const ext::json::Value& value );
	}
}
