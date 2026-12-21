#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>

#include <cmath>
#include <memory>

namespace uf { namespace description { struct Description; } }

namespace uf { class Entity; }

// a sound as a class says it (a SoundRef): a file (`valve://sound/doors/x.wav`, `/sounds/x.ogg`), or `scheme:what` that is resolved as it is played: a
// game's module's (Source's `script:Doors.Move1`, one of its sound scripts), or the schemas its graph's importer made (`schema:cardfail` by name,
// `tags:Event Activate, ...` the one whose tags the query says best: Dark's)
namespace uf {
	namespace sound {
		struct UF_API Resolved {
			uf::stl::string name; // what it resolved to (a schema's or a script's name, else its file)
			uf::stl::vector<uf::stl::string> waves; // one of them is played
			pod::Vector2f volume = { 1, 1 }, pitch = { 1, 1 }; // (each a range: a pick between)
			float radius = NAN; // how far it is heard, metres (NaN: as its emitter says)
			int8_t loop = -1; // whether it loops as it says (a schema's play once: 0; -1: as its file does)
		};
		// what a scheme names, for an entity (its file's place, its graph's): false when it names nothing
		using Resolver = bool (*)( const uf::stl::string& said, uf::Entity* at, Resolved& );
		void UF_API resolver( const uf::stl::string& scheme, Resolver );
		bool UF_API resolve( const uf::stl::string& ref, uf::Entity* at, Resolved& );

		struct Play {
			bool loop = false;
			bool spatial = true;
			bool unique = false; // (one of its file at a time)
			bool fileLoops = false; // it loops where its file says it does (a wave's loop points), not as `loop` says
			float volume = 1.0f, pitch = 1.0f; // times what it resolved to
			float radius = NAN; // how far it is heard, metres (NaN: as it resolved, else as its emitter says)
		};
		// one of its waves played by the entity's emitter (sound:Emit): its file ("": none)
		uf::stl::string UF_API play( uf::Entity&, const Resolved&, const Play& = {} );
		uf::stl::string UF_API play( uf::Entity&, const uf::stl::string& ref, const Play& = {} );
		// what plays of a file stopped (sound:Stop)
		void UF_API stop( uf::Entity&, const uf::stl::string& filename );
		// what plays of a file made as loud (a factor of the sounds' mix) and as high as said
		void UF_API adjust( uf::Entity&, const uf::stl::string& filename, float volume, float pitch );

		// a sound found by name or tags (Dark schemas: `schema:`, `tags:`); tags lowercased key/value ("" = any); volume, radius (metres), once or looped
		struct UF_API Schema {
			uf::stl::string name;
			uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> tags;
			uf::stl::vector<uf::stl::string> waves;
			float volume = 1, radius = 0;
			bool once = false;
			static const uf::property::Table& properties();
		};
		// a surface's sound for an event: one of `waves`, volume and pitch picked between their two
		struct UF_API SurfaceSound { uf::stl::vector<uf::stl::string> waves; pod::Vector2f volume = { 1, 1 }, pitch = { 1, 1 }; static const uf::property::Table& properties(); };
		typedef uf::stl::unordered_map<uf::stl::string, uf::stl::unordered_map<uf::stl::string, SurfaceSound>> SurfaceSounds; // by surface, by event
		// what a scene's graphs say of their surfaces (a component of the scene, under its graphs' registry lock): each material's surface by its key (an
		// importer's, exported beside the materials), given back with its material's last holder; the sounds by surface and event, each the first graph's to
		// say it as its instance is made (uf::graph::soundOf), given back with that graph (by its token)
		struct UF_API Surfaces {
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> byMaterial;
			SurfaceSounds sounds;
			uf::stl::unordered_map<uf::stl::string, uint32_t> soundsOf; // the graph that said each, by `<surface>/<event>`
			// what a graph said given back; how many
			size_t giveBack( uint32_t token ) {
				size_t given = 0;
				for ( auto it = soundsOf.begin(); it != soundsOf.end(); ) {
					if ( it->second != token ) { ++it; continue; }
					const auto slash = it->first.rfind( '/' );
					const auto surface = it->first.substr( 0, slash );
					if ( auto events = sounds.find( surface ); events != sounds.end() ) {
						given += events->second.erase( it->first.substr( slash + 1 ) );
						if ( events->second.empty() ) sounds.erase( events );
					}
					it = soundsOf.erase( it );
				}
				return given;
			}
		};
		// a graph's `sound.schemas` and `sound.surfaces`
		struct UF_API GraphSounds {
			uf::stl::vector<Schema> schemas;
			SurfaceSounds surfaces;
			static const uf::property::Table& properties();
		};
		// a graph entity's schemas, cached per import
		struct UF_API Schemas {
			std::shared_ptr<const uf::description::Description> from;
			uf::stl::vector<Schema> list;
		};
		// `key value, key, ...` as tags, lowercased
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> UF_API tagsOf( const uf::stl::string& );
	}
}
