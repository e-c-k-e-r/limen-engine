#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/particles/particles.h>
#include <limen/utils/renderer/backend.h>
#include <functional>

namespace limen { namespace record { class Writer; class Reader; } }

// particles (limen::particles): emitters send them out from where they are (their transforms), attractors pull them. The CPU's are drawn as world sprites,
// each turned to the eye that sees it (limen::effect's)
namespace limen {
	namespace ParticleEmitterBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool emitting = true;
			limen::stl::string effect; // an importer's effect (limen::particles::effect: Source's particle systems): its first part its own, the rest its children
			uint32_t burst = 0; // sent out at once as it starts (Start sends out as many again)
			float duration = 0.0f; // (s) how long it sends them out once started; 0: until stopped
			pod::ParticleSettings settings;
			// its picture: a sheet of columns by rows of frames in `region` of it (a VTF's frames each its own), its frames a second round and round (0: over
			// a particle's life; less: each its own frame at random, held: Source's Sequence Random over a sheet of single frames)
			limen::stl::string image = "effect://disk";
			uint32_t columns = 1, rows = 1;
			float fps = 0.0f;
			pod::Vector4f region = { 0, 0, 1, 1 }; // left, top, right, bottom
			uint8_t blend = 1; // limen::renderer::WorldSprite::Blend: over what is behind by its alpha, added (light, fire), darkening

			// runtime state, not properties: its share of a particle owed, those to send out at once, where it was (its velocity), how many it has sent out
			// (a backend's that moves them)
			struct { float owed = 0, emitted = 0; uint32_t bursts = 0; pod::Vector3f last = {}; bool placed = false; uint64_t spawned = 0; bool parted = false; limen::stl::vector<size_t> parts; } run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// what pulls particles of its layers (pod::ParticleAttractor) where it is; Enable, Disable, Toggle
	namespace ParticleAttractorBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool active = true;
			pod::ParticleAttractor attractor; // (its model is its transform's)

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}

	namespace particles {
		// an importer's effect, by its name: its parts, each an emitter (an entity's: limen::ParticleEmitterBehavior's `particles.effect`)
		struct LIMEN_API Part {
			pod::ParticleSettings settings;
			limen::stl::string image;
			uint32_t burst = 0, columns = 1, rows = 1;
			float duration = 0.0f, fps = 0.0f;
			pod::Vector4f region = { 0, 0, 1, 1 };
			uint8_t blend = 1;
		};
		using Effects = std::function<bool( const limen::stl::string& name, limen::stl::vector<Part>& out )>;
		void LIMEN_API effects( const limen::stl::string& key, Effects ); // a source of them under a key (none: taken away); asked in the order given
		bool LIMEN_API effect( const limen::stl::string& name, limen::stl::vector<Part>& out );

		void LIMEN_API update( float dt ); // each frame: each emitter's new ones sent out, all of them moved
		void LIMEN_API sprites( limen::stl::vector<limen::renderer::WorldSprite>& out ); // what they show this frame, as world sprites
		void LIMEN_API burst( limen::Object& emitter, uint32_t count ); // as many sent out at once
		size_t LIMEN_API count(); // alive
		// an effect played once where `at` is, turned so, in the current scene, gone after `seconds` (Source's DispatchParticleEffect); NULL: no such effect.
		// `follow`: where it is each frame (a portal gun's shot in flight: PATTACH_ABSORIGIN_FOLLOW), false once it is there, and it sends out no more
		limen::Object* LIMEN_API play( const limen::stl::string& effect, const pod::Vector3f& at, const pod::Quaternion<>& orientation = { 0, 0, 0, 1 }, float seconds = 3.0f, std::function<bool( pod::Vector3f& )> follow = {} );
	}
}
