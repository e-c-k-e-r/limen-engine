#pragma once

#include <uf/config.h>
#include <uf/engine/gi/brick.h>
#include <uf/engine/graph/graph.h>

#if !UF_ENV_DREAMCAST
namespace uf { class Scene; }
namespace uf {
	namespace gi {
		// `gi.cache`: what static GI masks are cached under (empty = the graph's name); a generated world's seed
		struct UF_API Cache { uf::stl::string name; static const uf::property::Table& properties(); };
		// the scene's static surfaces as signed distance bricks, as its shaders are given them (a component of the scene, under its graphs' registry lock)
		struct UF_API SceneGrid {
			std::shared_ptr<BrickGrid> merged; // (the slices' merged, as it was sent)
			std::shared_ptr<StaticWorld> world; // the slices, by what streams together
			bool dirty = false; // sent again on the next stale tick
			// threads the radiance passes take
			struct Pass { uint32_t surface = 0, bricks = 0; uint32_t lattice[4] = {}; } pass;
			uint32_t lightWords = 0;
			// mask file state: whether still to save or read, tries, ticks since; each brick's key
			uint8_t maskState = 0; uint8_t maskTries = 0; uint32_t maskTicks = 0;
			uf::stl::vector<uint64_t> brickKeys;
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
		bool UF_API cascadesOn();
		// which static lights each voxel can see (`engine.scenes.gi.lightmasks`), made a part a frame
		// stale epoch masks are not read, every light reaches
		constexpr uint32_t GI_LIGHT_PASS = 22;
		constexpr uint32_t GI_LIGHT_DONE_PASS = 23;
		constexpr uint32_t GI_LIGHT_SPREAD = 256;
		bool UF_API lightMasksOn();
		// words per mask, 32 lights a word, the buffer is remade bigger when the scene has more lights
		constexpr uint32_t GI_LIGHT_MASK_HEADER = 1;
		uint32_t UF_API lightWordsMax();
		uint32_t UF_API lightWordsFor( size_t lights );
		void UF_API wantLightWords( size_t lights );
		// words for the masks of `bricks` bricks: as many as the lights need, up to what `limit` bytes hold
		uint32_t UF_API lightWordsToGrow( uint32_t current, uint64_t bricks, uint32_t wanted, uint64_t limit );
		// masks are expensive for the first seconds, saved once made when the grid doesn't follow the eye
		void UF_API maskTick( SceneGrid&, uf::renderer::SceneId );
		bool UF_API growLightMasks( SceneGrid&, uf::renderer::SceneId );
		// what the masks depend on: places, ranges and cones of lights that do not move. never 0
		uint32_t UF_API lightEpoch( const pod::Light* lights, size_t count );
		// a light that keeps moving gets no masks until it stays put for 120 frames
		struct UF_API LightEpochGuard {
			uint32_t epoch = 0, changes = 0, since = 0;
			uint32_t update( uint32_t raw );
		};
		void UF_API setLightEpoch( uint32_t epoch );
		uint32_t UF_API currentLightEpoch(); // through the guard, once a frame
		constexpr uint32_t GI_SCREEN_PASS = 21;
		uint32_t UF_API screenFactor();
		bool UF_API screenOn();
		constexpr uint32_t GI_PASS_WIDTH = 4096;
		// movers voxelized each frame into a volume about the eye; `engine.scenes.gi.dynamic` turns it off
		constexpr uint32_t GI_DYNAMIC_N = 128;
		constexpr uint32_t GI_DYNAMIC_VOXELS = GI_DYNAMIC_N * GI_DYNAMIC_N * GI_DYNAMIC_N;
		constexpr uint32_t GI_DYNAMIC_TRIANGLES = 131072;
		constexpr uint32_t GI_DYNAMIC_INSTANCES = 1024;
		constexpr uint32_t GI_DYNAMIC_BRICKS = 16 * 16 * 16; // of 8 voxels a side, in the volume
		constexpr uint32_t GI_DYNAMIC_POOL = 512;
		constexpr uint32_t GI_DYNAMIC_FIELD_WORDS = GI_DYNAMIC_VOXELS * 3 + GI_DYNAMIC_BRICKS + 16 + GI_DYNAMIC_BRICKS;
		constexpr uint32_t GI_DYNAMIC_LEVELS = 7;
		constexpr uint32_t GI_DYNAMIC_RADIANCE = GI_DYNAMIC_VOXELS + ( GI_DYNAMIC_VOXELS >> 3 ) + ( GI_DYNAMIC_VOXELS >> 6 ) + ( GI_DYNAMIC_VOXELS >> 9 ) + ( GI_DYNAMIC_VOXELS >> 12 ) + ( GI_DYNAMIC_VOXELS >> 15 ) + ( GI_DYNAMIC_VOXELS >> 18 );
		bool UF_API dynamicOn();
		extern UF_API bool dynamicActive;
		// triangles of the moving world, shared out among threads
		extern UF_API uint32_t dynamicTriangles;
		constexpr uint32_t GI_DYNAMIC_LANES = 16;
		// whether the moving volume is what the last frame made, so its build passes can be skipped
		// nothing drawn moved for STILL_FRAMES; `changed` comes after the uniforms so a move shows a frame late
		constexpr uint32_t STILL_FRAMES = 2;
		struct UF_API DynamicStill {
			uint32_t frames = 0;
			bool valid = false;
			pod::Vector3i cell = {};
			bool update( bool changed, const pod::Vector3f& eye, float voxelSize, bool warm );
		};
		// redo the volume when a draw moved, came or went, until it has been still a while
		void UF_API dynamicTouched();
		// bumps when what is drawn moves, for what is kept of a still view (`rt.accumulate`)
		uint64_t UF_API dynamicVersion();
		// whether nothing that lights the field changed for IDLE_FRAMES, so passes run at 1/IDLE_SPREAD
		constexpr uint32_t IDLE_FRAMES = 120;
		constexpr uint32_t IDLE_SPREAD = 16;
		struct UF_API FieldIdle {
			uint32_t frames = 0;
			bool update( bool changed, bool warm, uint32_t needed );
		};
		// lights, lightmaps or the like changed what lights the voxels
		void UF_API fieldTouched();
		// order independent hash of the lights, ignoring shadow map slots and matrices; differs => look at the field again
		uint64_t UF_API lightsHash( const pod::Light* lights, size_t count );
		// a hash of the shapes of the bodies, in any order
		uint64_t UF_API proxiesHash( const pod::Vector4f* center, const pod::Vector4f* extent, const pod::Vector4f* rotation, const pod::Vector4f* albedo, uint32_t count );
		// whether the field has settled, decided once a frame by the first to ask
		bool UF_API fieldIdle( uint64_t inputs, bool warm );
		// whether this frame's volume is as the last, decided once a frame by the first to ask
		bool UF_API dynamicFrozen( const pod::Vector3f& eye, bool warm );
		// dynamic instances as the voxelizing pass reads them (count, total triangles, then per instance)
		bool UF_API dynamics( uf::renderer::SceneId, const uf::stl::vector<uint32_t>& instances, const uf::stl::vector<uint32_t>& triangles );
		// grid of the static triangles per slice of the partition, as loaded now
		size_t UF_API meshChanged( uf::Object& root, int32_t meshID = -1, double budgetMs = 0.0 );
		// only triangles within `engine.scenes.gi.reach` of the eye are gridded (0 = no limit)
		// rebuilt for the eye over the frames that follow, `budgetMs` of each
		size_t UF_API follow( uf::Object& root, const pod::Vector3f& eye, double budgetMs = 8.0 );
		// each of a scene's instances with a static world follows its controller's eye (`engine.scenes.gi.reach`; none: the grid stays as it was made)
		void UF_API followEye( uf::Scene& scene );
		// `engine.scenes.gi.reach`, in metres (0: the grid is not limited to what is near the eye)
		float UF_API reach();
		// slices a graph made (by token) or one node's, taken out of the grid on release
		size_t UF_API dropSlices( SceneGrid&, uint32_t token, int32_t node = -1 );
		// whether a material's draws are there for light: masked/blended with no albedo texture and alpha under cutoff is not (tool brushes)
		bool UF_API stopsLight( const uf::graph::Resources&, int32_t materialID );
		// uploads the grid to the shaders, true when a buffer was remade
		bool UF_API upload( SceneGrid&, uf::renderer::SceneId );
		// frames left after a grid is made in which all its surface radiance is made each frame, so the field fills
		extern UF_API uint32_t warmFrames;
		// dynamic bodies as shapes: up to `maxCount` nearest to `eye`
		constexpr uint32_t PROXIES = 32;
		uint32_t UF_API gatherProxies( pod::Vector4f* center, pod::Vector4f* extent, pod::Vector4f* rotation, pod::Vector4f* albedo, uint32_t maxCount, const pod::Vector3f& eye );
	}
}
#endif
