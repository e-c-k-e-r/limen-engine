#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/property/property.h>

#include <cmath>
#include <memory>

namespace limen { namespace description { struct Description; } }

namespace limen { class Entity; }

// a sound ref: a file (`valve://sound/doors/x.wav`, `/sounds/x.ogg`) or `scheme:what` resolved as it plays,
// e.g. a Source sound script `script:Doors.Move1`, a Dark schema `schema:cardfail` or the best match of `tags:Event Activate, ...`
namespace limen {
	namespace sound {
		struct LIMEN_API Resolved {
			limen::stl::string name; // schema or script name, else the file
			limen::stl::vector<limen::stl::string> waves; // one of them is played
			pod::Vector2f volume = { 1, 1 }, pitch = { 1, 1 }; // ranges, picked between
			float radius = NAN; // metres, nan: the emitter's
			float reference = NAN; // metres heard whole, then falling as one over the distance (Source's soundlevel); nan: the emitter's
			limen::stl::string channel; // an entity's sound on a channel cuts its last on it (Source's CHAN_WEAPON); "": they play over each other
			int8_t loop = -1; // 0: play once, -1: as the file does
			bool everywhere = false; // heard everywhere alike: not placed, not panned, nothing in its way (Source's SNDLVL_NONE)
			limen::stl::string mix; // the mix it is heard in (sfx, voice: Source's CHAN_VOICE); "": sfx
		};
		// resolves a scheme's ref for an entity; false when it names nothing
		using Resolver = bool (*)( const limen::stl::string& ref, limen::Entity* at, Resolved& );
		void LIMEN_API resolver( const limen::stl::string& scheme, Resolver ); // (null: none)
		bool LIMEN_API resolve( const limen::stl::string& ref, limen::Entity* at, Resolved& );

		struct Play {
			bool loop = false;
			bool spatial = true;
			bool unique = false; // one instance of its file at a time
			bool fileLoops = false; // loops on the wave's own loop points, not by `loop`
			float volume = 1.0f, pitch = 1.0f; // times the resolved ones
			float radius = NAN; // metres, nan: the resolved one, else the emitter's
			float reference = NAN; // metres heard whole, then falling as one over the distance; nan: the resolved one, else the emitter's
			limen::stl::string mix; // the mix it is heard in (voice: a line said); "": the resolved one's
		};
		// plays one of its waves on the entity's emitter (sound:Emit); returns the file, "" if none
		limen::stl::string LIMEN_API play( limen::Entity&, const Resolved&, const Play& = {} );
		limen::stl::string LIMEN_API play( limen::Entity&, const limen::stl::string& ref, const Play& = {} );
		// stops a file's playback (sound:Stop)
		void LIMEN_API stop( limen::Entity&, const limen::stl::string& filename );
		// sets a playing file's volume (a factor of the mix) and pitch
		void LIMEN_API adjust( limen::Entity&, const limen::stl::string& filename, float volume, float pitch );
		// what plays in a mix (sfx, bgm, voice) heard at its volume as it is now: each scene's emitters', after the volume changes
		void LIMEN_API remix( const limen::stl::string& mix );

		// a sound found by name or tags (Dark schemas: `schema:`, `tags:`); tags lowercased key/value ("" = any); volume, radius (metres), once or looped
		struct LIMEN_API Schema {
			limen::stl::string name;
			limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> tags;
			limen::stl::vector<limen::stl::string> waves;
			float volume = 1, radius = 0;
			bool once = false;
			static const limen::property::Table& properties();
		};
		// the schema of a list a `schema:` name and a `tags:` query (what follows the colon) pick, as resolve does from an entity's graph; none: null
		const Schema* LIMEN_API schemaNamed( const limen::stl::vector<Schema>& list, const limen::stl::string& name );
		const Schema* LIMEN_API schemaTagged( const limen::stl::vector<Schema>& list, const limen::stl::string& query );
		// a surface's sound for an event: one of `waves`, volume and pitch picked between their two
		struct LIMEN_API SurfaceSound { limen::stl::vector<limen::stl::string> waves; pod::Vector2f volume = { 1, 1 }, pitch = { 1, 1 }; static const limen::property::Table& properties(); };
		typedef limen::stl::unordered_map<limen::stl::string, limen::stl::unordered_map<limen::stl::string, SurfaceSound>> SurfaceSounds; // by surface, by event
		// a scene component under the graph registry lock: each material key's surface, released with the material's last holder,
		// and surface sounds by event, the first graph to declare one gives it; held by every graph that declares it, gone with the last
		struct LIMEN_API Surfaces {
			limen::stl::unordered_map<limen::stl::string, limen::stl::string> byMaterial;
			SurfaceSounds sounds;
			limen::stl::unordered_map<limen::stl::string, limen::stl::unordered_set<uint32_t>> soundsOf; // holding graph tokens by `<surface>/<event>`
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
		limen::stl::string LIMEN_API surfaceOf( int32_t materialID );
		// one of a surface's waves for an event, not the one picked last, with volume and pitch in its ranges: stepleft, stepright, impactsoft,
		// impacthard, scrapesmooth, scraperough, bulletimpact, rolling, break, strain; falls back to the default surface, then snd://surfaces.json
		// filename "" when none has one; the current scene's
		struct LIMEN_API Wave {
			limen::stl::string filename; float volume = 1.0f, pitch = 1.0f;
			limen::stl::string mix; // "": sfx
			static const limen::property::Table& properties();
		};
		Wave LIMEN_API waveOf( int32_t materialID, const limen::stl::string& event );
		// played once where `at` is, on no entity (a bullet's impact, an explosion): the current scene's, still there as it ends; the file, "" none
		limen::stl::string LIMEN_API playAt( const pod::Vector3f& at, const Wave&, float radius = NAN );
		// what hears each sound played at a place, on an entity there or at the place (limen::MicrophoneBehavior's); null none
		using Heard = void (*)( const pod::Vector3f& at, const Wave& );
		void LIMEN_API listener( Heard );
		// (a `schema:` or `tags:` one found from `from`'s graph, else the first of `also`'s: a weapon's, what it struck)
		limen::stl::string LIMEN_API playAt( const pod::Vector3f& at, const limen::stl::string& ref, const Play& = {}, limen::Entity* from = NULL, limen::Entity* also = NULL );
		// a graph's `sound.schemas` and `sound.surfaces`
		struct LIMEN_API GraphSounds {
			limen::stl::vector<Schema> schemas;
			SurfaceSounds surfaces;
			static const limen::property::Table& properties();
		};
		// a graph entity's schemas, cached per import
		struct LIMEN_API Schemas {
			std::shared_ptr<const limen::description::Description> from;
			limen::stl::vector<Schema> list;
		};
		// `key value, key, ...` as tags, lowercased
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> LIMEN_API tagsOf( const limen::stl::string& );
	}
}
