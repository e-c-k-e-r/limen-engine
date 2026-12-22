#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/property/property.h>

#include <cmath>
#include <memory>

namespace uf { namespace description { struct Description; } }

namespace uf { class Entity; }

// a sound ref: a file (`valve://sound/doors/x.wav`, `/sounds/x.ogg`) or `scheme:what` resolved as it plays,
// e.g. a Source sound script `script:Doors.Move1`, a Dark schema `schema:cardfail` or the best match of `tags:Event Activate, ...`
namespace uf {
	namespace sound {
		struct UF_API Resolved {
			uf::stl::string name; // schema or script name, else the file
			uf::stl::vector<uf::stl::string> waves; // one of them is played
			pod::Vector2f volume = { 1, 1 }, pitch = { 1, 1 }; // ranges, picked between
			float radius = NAN; // metres, nan: the emitter's
			int8_t loop = -1; // 0: play once, -1: as the file does
		};
		// resolves a scheme's ref for an entity; false when it names nothing
		using Resolver = bool (*)( const uf::stl::string& ref, uf::Entity* at, Resolved& );
		void UF_API resolver( const uf::stl::string& scheme, Resolver );
		bool UF_API resolve( const uf::stl::string& ref, uf::Entity* at, Resolved& );

		struct Play {
			bool loop = false;
			bool spatial = true;
			bool unique = false; // one instance of its file at a time
			bool fileLoops = false; // loops on the wave's own loop points, not by `loop`
			float volume = 1.0f, pitch = 1.0f; // times the resolved ones
			float radius = NAN; // metres, nan: the resolved one, else the emitter's
		};
		// plays one of its waves on the entity's emitter (sound:Emit); returns the file, "" if none
		uf::stl::string UF_API play( uf::Entity&, const Resolved&, const Play& = {} );
		uf::stl::string UF_API play( uf::Entity&, const uf::stl::string& ref, const Play& = {} );
		// stops a file's playback (sound:Stop)
		void UF_API stop( uf::Entity&, const uf::stl::string& filename );
		// sets a playing file's volume (a factor of the mix) and pitch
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
		// a scene component under the graph registry lock: each material key's surface, released with the material's last holder,
		// and surface sounds by event, the first graph to declare one gives it; held by every graph that declares it, gone with the last
		struct UF_API Surfaces {
			uf::stl::unordered_map<uf::stl::string, uf::stl::string> byMaterial;
			SurfaceSounds sounds;
			uf::stl::unordered_map<uf::stl::string, uf::stl::unordered_set<uint32_t>> soundsOf; // holding graph tokens by `<surface>/<event>`
			// drops a graph's hold on its sounds; how many went with it
			size_t giveBack( uint32_t token ) {
				size_t given = 0;
				for ( auto it = soundsOf.begin(); it != soundsOf.end(); ) {
					if ( !it->second.erase( token ) || !it->second.empty() ) { ++it; continue; }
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
		// a material's surface by its registry place, "default" when its graph sets none; the current scene's
		uf::stl::string UF_API surfaceOf( int32_t materialID );
		// one of a surface's waves for an event, not the one picked last, with volume and pitch in its ranges: stepleft, stepright, impactsoft,
		// impacthard, scrapesmooth, scraperough, bulletimpact, rolling, break, strain; falls back to the default surface, then snd://surfaces.json
		// filename "" when none has one; the current scene's
		struct UF_API Wave {
			uf::stl::string filename; float volume = 1.0f, pitch = 1.0f;
			static const uf::property::Table& properties();
		};
		Wave UF_API waveOf( int32_t materialID, const uf::stl::string& event );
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
