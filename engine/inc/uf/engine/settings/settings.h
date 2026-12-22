#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/engine/property/property.h>
#include <functional>

namespace uf {
	// the settings: realms laid over each other into uf::config: what ships (configs/*.json; a Dreamcast disc's own replace the files of their names), the user's (configs/user.cfg), then the launch's (`--name=value`, never kept)
	// a setting's name is its path in uf::config ("engine.audio.volumes.sfx"). What is read while running is a block's struct: its property table read from uf::config under its prefix as it is loaded,
	// and again as a set, reset or load changes it; a setting is a property of a block (a declared one of its own, a JSON value), its changes bits how a change takes and whether a menu shows it
	namespace settings {
		enum class Apply : uint8_t {
			LIVE,     // at once (its hook)
			VIEW,     // the render modes are rebuilt
			RENDERER, // the renderer is restarted (uf::renderer::restart)
			LAUNCH,   // at the next launch
		};
		// a block's property's changes: how a change of it takes (none: at once) and that a menu shows it (declared)
		enum Changes : uint32_t { VIEW_AGAIN = 1, RENDERER_AGAIN = 2, NEXT_LAUNCH = 4, MENU = 8 };
		Apply UF_API applyOf( uint32_t changes );
		uint32_t UF_API changesOf( Apply );

		// a setting: from its property (find, declared), or what a declared one of its own is declared with (declare)
		struct UF_API Setting {
			uf::stl::string name;
			uf::stl::string description;
			Apply apply = Apply::LIVE;
			ext::json::Value values; // what it may be: [ ... ] one of them, { "min", "max" } a number between, null anything
			uf::stl::string backend; // a backend's own (engine.ext.<backend>): RENDERER restarts only when that one draws
			bool menu = true; // a menu shows it (declared)
		};

		// a change told: `settings:<name>` and `settings:Changed`'s payload, the setting by name; what it is now is the setting's (get), or its block's struct's
		struct UF_API Changed {
			uf::stl::string name;
			static const uf::property::Table& properties();
		};

		// a struct of settings: its table's properties are the settings under its prefix ("engine.scenes.gi": its `static` is engine.scenes.gi.static)
		struct UF_API Block {
			uf::stl::string prefix;
			const uf::property::Table* table = nullptr;
			void* object = nullptr;
			uf::stl::string backend; // a backend's own (as a Setting's)
			std::function<void(const uf::property::Property&)> changed; // what a change of one of them makes (a set's, a reset's, a load's after its first)
		};
		// read from uf::config now once it is loaded, and again as its values change; let go by its object
		void UF_API add( const Block& );
		template<uf::property::Described C> void add( const uf::stl::string& prefix, C& object, const uf::stl::string& backend = "", const std::function<void(const uf::property::Property&)>& changed = {} ) { add( Block{ prefix, &C::properties(), &object, backend, changed } ); }
		void UF_API remove( const void* object );
		uf::stl::vector<const Block*> UF_API blocks();
		// the blocks under or over a name ("": all) read again from uf::config (one written to while running other than by set); `tell`: what changed is told (its block's, its hook)
		void UF_API refresh( const uf::stl::string& name = "", bool tell = true );

		extern UF_API uf::stl::string directory; // data://configs/
		extern UF_API uf::stl::string user; // data://configs/user.cfg ("": not kept)

		// objects are merged key by key, the rest replaced
		void UF_API overlay( ext::json::Value& into, const ext::json::Value& from );
		// what ships: configs/*.json in name order, each a part of the one tree (rooted as uf::config is)
		uf::Serializer UF_API shipped( const uf::stl::string& directory = uf::settings::directory );
		// what ships, then the user's file (`users`: its settings by name), then the launch's `--name=value`
		uf::Serializer UF_API layered( const uf::stl::string& directory, const uf::stl::string& user, const uf::stl::vector<uf::stl::string>& arguments, uf::stl::map<uf::stl::string, ext::json::Value>* users = NULL );
		// uf::config, as they are laid (uf::arguments the launch's); the blocks read from it
		void UF_API load();
		// the user's, as `name value` lines
		bool UF_API save();

		// a setting of its own (no block has it): a block of one JSON value. One a block has is its property (its description, values and apply are the property's)
		// `changed` is bound to its hook (`settings:<name>`, a Changed), and let go when it is declared again or undeclared
		void UF_API declare( const Setting&, const std::function<void(uf::settings::Changed&)>& changed = {} );
		void UF_API undeclare( const uf::stl::string& name );
		// a block's property's (NULL: none has it); the ones a menu shows
		const Setting* UF_API find( const uf::stl::string& name );
		uf::stl::vector<const Setting*> UF_API declared();

		// what it is now (a block's property: its struct's), and without the user's (null: none; a block's property not shipped: its default)
		ext::json::Value UF_API get( const uf::stl::string& name );
		ext::json::Value UF_API fallback( const uf::stl::string& name );
		// "" or why not: written into uf::config, kept as the user's (saved) if `keep`, the blocks it is in read again, per their properties' apply (the view rebuilt or the renderer restarted),
		// what changed told: its block's, its hook (`settings:<name>`, a Changed; then `settings:Changed`)
		uf::stl::string UF_API set( const uf::stl::string& name, const ext::json::Value& value, bool keep = true );
		void UF_API reset( const uf::stl::string& name );
		bool UF_API changed( const uf::stl::string& name ); // the user's

		// a line of user.cfg: `name value`, the name quoted if it has a space, the value JSON or else a word
		bool UF_API parse( const uf::stl::string& line, uf::stl::string& name, ext::json::Value& value );
		uf::stl::string UF_API line( const uf::stl::string& name, const ext::json::Value& value );
	}
}
