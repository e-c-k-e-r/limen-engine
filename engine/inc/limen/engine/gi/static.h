#pragma once

#include <limen/config.h>
#include <limen/engine/gi/brick.h>
#include <limen/engine/graph/graph.h>

#if !LIMEN_ENV_DREAMCAST
namespace limen { class Scene; }
namespace limen {
	namespace gi {
		// `gi.cache`: what static GI masks are cached under (empty = the graph's name); a generated world's seed
		struct LIMEN_API Cache { limen::stl::string name; static const limen::property::Table& properties(); };
		// the scene's static surfaces as signed distance bricks for its shaders; a scene component under the graph registry lock
		struct LIMEN_API SceneGrid {
			std::shared_ptr<BrickGrid> merged; // the slices merged, as last sent
			std::shared_ptr<StaticWorld> world; // the slices, by what streams together
			bool dirty = false; // sent again on the next stale tick
			// threads the radiance passes take
			struct Pass { uint32_t surface = 0, bricks = 0; uint32_t lattice[4] = {}; } pass;
			uint32_t lightWords = 0;
			bool bounced = true; // the scene's lightmaps hold bounced light (limen::graph::Scenery): else the still world's is added over them in full
			// mask file state: whether still to save or read, tries, ticks since, the lights' epoch the file has; each brick's key
			uint8_t maskState = 0; uint8_t maskTries = 0; uint32_t maskTicks = 0; uint32_t maskEpoch = 0;
			limen::stl::vector<uint64_t> brickKeys;
		};
		constexpr uint32_t GI_HEADER_WORDS = 32;
		constexpr uint32_t GI_ENTRIES_PER_BRICK = 585;
		constexpr uint32_t GI_LATTICE_LEVELS = 4;
		constexpr uint32_t GI_PASSES = 15;
		// debug view indices: voxels 6, lattice 7-10, mover levels 11-14, mover faces 15
		constexpr uint32_t GI_CASCADE_PASSES = 5;
		constexpr uint32_t GI_CASCADE_PROBES = 32;
		constexpr uint32_t GI_PROXY_FACE = 25;
		constexpr uint32_t GI_PROXY_ENTRIES = 32 * 6 * GI_PROXY_FACE;
		constexpr uint32_t GI_CASCADE_PROBE_COUNT = 32768 + 4096 + 512 + 64; // the probes of all the cascades
		constexpr uint32_t GI_CASCADE_ENTRIES = 32768 * 16 + 4096 * 64 + 512 * 256 + 64 * 1024 + GI_CASCADE_PROBE_COUNT + GI_PROXY_ENTRIES;
		// how many passes there are: the cascades are an option
		bool LIMEN_API cascadesOn();
		// which static lights each voxel can see, `engine.scenes.gi.lightmasks`, built a part per frame
		// stale epoch masks are not read, every light reaches
		constexpr uint32_t GI_LIGHT_PASS = 22;
		constexpr uint32_t GI_LIGHT_DONE_PASS = 23;
		// the voxels whose light masks are made in a frame, whatever the grid's size (a voxel of every brick a frame cost ~30 ms a frame for
		// seconds as a large map began: d4's gi_lag); a build takes bricks * 512 / it frames
		constexpr uint32_t GI_LIGHT_BUDGET = 1024;
		inline uint32_t lightMaskFrames( uint32_t bricks ) { return ( bricks * 512u + GI_LIGHT_BUDGET - 1 ) / GI_LIGHT_BUDGET; }
		bool LIMEN_API lightMasksOn();
		// words per mask, 32 lights a word, the buffer is remade bigger when the scene has more lights; before the masks, the words and a ring of
		// the voxels whose masks a surface asked for (lightmasks.slangh), GI_LIGHT_ASK_FRAME of them made a frame
		constexpr uint32_t GI_LIGHT_ASK_RING = 8192;
		constexpr uint32_t GI_LIGHT_ASK_FRAME = 2048;
		constexpr uint32_t GI_LIGHT_MASK_HEADER = 8 + GI_LIGHT_ASK_RING;
		// a voxel's epoch word while it is asked for, never an epoch
		constexpr uint32_t GI_LIGHT_MASK_ASKED = 0xFFFFFFFEu;
		uint32_t LIMEN_API lightWordsMax();
		uint32_t LIMEN_API lightWordsFor( size_t lights );
		void LIMEN_API wantLightWords( size_t lights );
		// words for the masks of `bricks` bricks: as many as the lights need, up to what `limit` bytes hold
		uint32_t LIMEN_API lightWordsToGrow( uint32_t current, uint64_t bricks, uint32_t wanted, uint64_t limit );
		// masks are expensive for the first seconds, saved once built when the grid doesn't follow the eye
		void LIMEN_API maskTick( SceneGrid&, limen::renderer::SceneId );
		bool LIMEN_API growLightMasks( SceneGrid&, limen::renderer::SceneId );
		// what the masks depend on: places, ranges and cones of lights that do not move. never 0
		uint32_t LIMEN_API lightEpoch( const pod::Light* lights, size_t count );
		// a light that keeps moving gets no masks until it stays put for 120 frames
		struct LIMEN_API LightEpochGuard {
			uint32_t epoch = 0, changes = 0, since = 0;
			uint32_t update( uint32_t raw );
		};
		void LIMEN_API setLightEpoch( uint32_t epoch );
		uint32_t LIMEN_API currentLightEpoch(); // through the guard, once a frame
		constexpr uint32_t GI_SCREEN_PASS = 21;
		uint32_t LIMEN_API screenFactor();
		bool LIMEN_API screenOn();
		constexpr uint32_t GI_PASS_WIDTH = 4096;
		// movers voxelized each frame into a volume about the eye; `engine.scenes.gi.dynamic` turns it off
		constexpr uint32_t GI_DYNAMIC_N = 128;
		constexpr uint32_t GI_DYNAMIC_VOXELS = GI_DYNAMIC_N * GI_DYNAMIC_N * GI_DYNAMIC_N;
		constexpr uint32_t GI_DYNAMIC_TRIANGLES = 131072;
		constexpr uint32_t GI_DYNAMIC_INSTANCES = 1024;
		constexpr uint32_t GI_DYNAMIC_BRICKS = 16 * 16 * 16; // of 8 voxels a side, in the volume
		constexpr uint32_t GI_DYNAMIC_POOL = 512;
		constexpr uint32_t GI_DYNAMIC_FIELD_WORDS = GI_DYNAMIC_VOXELS * 4 + GI_DYNAMIC_BRICKS + 16 + GI_DYNAMIC_BRICKS; // (key, distance, normal, triangle)
		constexpr uint32_t GI_DYNAMIC_LEVELS = 7;
		constexpr uint32_t GI_DYNAMIC_RADIANCE = GI_DYNAMIC_VOXELS + ( GI_DYNAMIC_VOXELS >> 3 ) + ( GI_DYNAMIC_VOXELS >> 6 ) + ( GI_DYNAMIC_VOXELS >> 9 ) + ( GI_DYNAMIC_VOXELS >> 12 ) + ( GI_DYNAMIC_VOXELS >> 15 ) + ( GI_DYNAMIC_VOXELS >> 18 );
		bool LIMEN_API dynamicOn();
		extern LIMEN_API bool dynamicActive;
		// triangles of the moving world shared out among threads: the power of two at or over them (the pass reads how many there are, a count that
		// changes as a thing comes or goes does not record the frames again)
		extern LIMEN_API uint32_t dynamicTriangles;
		constexpr uint32_t GI_DYNAMIC_LANES = 16;
		// whether the moving volume is the last frame's, so its build passes can be skipped
		// nothing drawn moved for STILL_FRAMES; `changed` comes after the uniforms so a move shows a frame late
		constexpr uint32_t STILL_FRAMES = 2;
		struct LIMEN_API DynamicStill {
			uint32_t frames = 0;
			bool valid = false;
			pod::Vector3i cell = {};
			bool update( bool changed, const pod::Vector3f& eye, float voxelSize, bool warm );
		};
		// redo the volume when a draw moved, appeared or vanished, until it has been still a while
		void LIMEN_API dynamicTouched();
		// bumps when what is drawn moves; resets `rt.accumulate` of a still view
		uint64_t LIMEN_API dynamicVersion();
		// whether nothing that lights the field changed for IDLE_FRAMES, so passes run at 1/IDLE_SPREAD
		constexpr uint32_t IDLE_FRAMES = 120;
		constexpr uint32_t IDLE_SPREAD = 16;
		struct LIMEN_API FieldIdle {
			uint32_t frames = 0;
			bool update( bool changed, bool warm, uint32_t needed );
		};
		// lights, lightmaps or the like changed what lights the voxels
		void LIMEN_API fieldTouched();
		// order independent hash of the lights, ignoring shadow map slots and matrices; differs => look at the field again
		uint64_t LIMEN_API lightsHash( const pod::Light* lights, size_t count );
		// a hash of the shapes of the bodies, in any order
		uint64_t LIMEN_API proxiesHash( const pod::Vector4f* center, const pod::Vector4f* extent, const pod::Vector4f* rotation, const pod::Vector4f* albedo, uint32_t count );
		// whether the field has settled, decided once a frame by the first to ask
		bool LIMEN_API fieldIdle( uint64_t inputs, bool warm );
		// whether this frame's volume is as the last, decided once a frame by the first to ask
		bool LIMEN_API dynamicFrozen( const pod::Vector3f& eye, bool warm );
		// dynamic instances as the voxelizing pass reads them (count, total triangles, then per instance)
		bool LIMEN_API dynamics( limen::renderer::SceneId, const limen::stl::vector<uint32_t>& instances, const limen::stl::vector<uint32_t>& triangles );
		// grid of the static triangles per slice of the partition, as loaded now
		size_t LIMEN_API meshChanged( limen::Object& root, int32_t meshID = -1, double budgetMs = 0.0 );
		// only triangles within `engine.scenes.gi.reach` of the eye are gridded (0 = no limit)
		// rebuilt for the eye over the frames that follow, `budgetMs` of each
		size_t LIMEN_API follow( limen::Object& root, const pod::Vector3f& eye, double budgetMs = 8.0 );
		// each instance with a static world follows the controller's eye, without `engine.scenes.gi.reach` the grid stays as built
		void LIMEN_API followEye( limen::Scene& scene );
		// `engine.scenes.gi.reach`, metres, 0: the grid is not limited to near the eye
		float LIMEN_API reach();
		// drops a graph's slices by token, or one node's, on release
		size_t LIMEN_API dropSlices( SceneGrid&, uint32_t token, int32_t node = -1 );
		// whether a material's draws are there for light: masked/blended with no albedo texture and alpha under cutoff is not (tool brushes)
		bool LIMEN_API stopsLight( const limen::graph::Resources&, int32_t materialID );
		// uploads the grid to the shaders, true when a buffer was remade
		bool LIMEN_API upload( SceneGrid&, limen::renderer::SceneId );
		// frames after a grid is built (or the GI's pipelines are) in which all its surface radiance is updated each frame, so the field fills:
		// the bounce settles in a few dozen turns, and 300 of them at full rate (and 120 more whenever what moves had another triangle count)
		// were the owner's frames of ~50 ms after a map began (demo d4's gi_lag)
		constexpr uint32_t WARM_FRAMES = 32;
		extern LIMEN_API uint32_t warmFrames;
		// dynamic bodies as shapes: up to `maxCount` nearest to `eye`
		constexpr uint32_t PROXIES = 32;
		uint32_t LIMEN_API gatherProxies( pod::Vector4f* center, pod::Vector4f* extent, pod::Vector4f* rotation, pod::Vector4f* albedo, uint32_t maxCount, const pod::Vector3f& eye );
	}
}
#endif
