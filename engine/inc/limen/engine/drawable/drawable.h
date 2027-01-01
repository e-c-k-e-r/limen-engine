#pragma once

// an entity drawn with a mesh: its object in the renderer's scene, put where the entity is each tick
#include <limen/engine/object/object.h>
#include <limen/engine/property/property.h>
#include <limen/utils/renderer/scene.h>

#include <memory>
#include <mutex>

namespace pod {
	struct AmbientProbes;
	struct ReflectionProbes;

	struct LIMEN_API Drawable {
		limen::renderer::ObjectId object = 0;
		limen::renderer::MeshId mesh = 0;
		limen::stl::string key; // its mesh's key in the graph resources
		limen::stl::string with; // another of its model's meshes drawn in its node's place, limen::graph::drawWith; empty: its node's
		uint32_t joints = 0;
		bool still = false, drawn = false;
		bool wanted = false; // shown once its mesh is back: limen::graph::setHidden while its mesh was given up
		// overrides of the graph's: sky room and its fog (from the sky eye; colour 0-1, metres), static GI, faces, cull, fragment shader, colour,
		// ambient cube (+x -x +y -y +z -z; empty = probes)
		struct Overrides {
			bool sky = false, still = false;
			bool shadowless = false; // casts no shadow (Source's STATIC_PROP_NO_SHADOW, `disableshadows`: a lamp's fixture about its bulb)
			bool follows = false; // its ambient follows it as it moves, whatever it is (Source lights a model by where it is: an elevator's cabin a train carries)
			struct { bool enabled = false; pod::Vector3f color = {}; float start = 0, end = 0; } fog;
			uint8_t face = 0xFF; // limen::graph::DrawDefaults::FrontFace; 0xFF: its graph's
			uint8_t cull = 0xFF; // limen::renderer::Cull; 0xFF: its graph's
			pod::Vector4f color = { 1, 1, 1, 1 };
			limen::stl::vector<pod::Vector3f> ambient;
		#if !LIMEN_ENV_DREAMCAST
			limen::stl::string fragment;
			// its vertices' baked light, RGBE (limen::quant::encodeRGBE) a key its mesh's st's x names (VRAD's per-vertex lighting of a static prop):
			// lit by it as a lightmapped surface is (limen::renderer::setVertexLight)
			limen::stl::vector<uint32_t> vertexLight;
		#endif
			static const limen::property::Table& properties();
			// its overrides of its graph's draw defaults (`graph.renderer.front face`, `cull mode`, `graph.shaders.fragment`); on an entity that loads a
			// model of its own (limen::drawable::loadsModel) those names are that model's limen::graph::DrawDefaults
			static const limen::property::Table& ofDefaults();
		} overrides;
	};

}

namespace limen {
	namespace drawable {
		// a scene's drawn entities (a component of the scene)
		class LIMEN_API Drawables {
		public:
			struct Item {
				limen::Entity* entity = NULL; // NULL: gone, dropped next tick
				limen::renderer::SceneId scene = 0;
				limen::renderer::ObjectId object = 0;
				pod::Instance::Object value; // as last given
				uint32_t revision = (uint32_t) -1;
				pod::Transform<>* transform = NULL;
				pod::Transform<> flat;
				bool flatValid = false, prevStale = false, dirty = false;
				bool follows = false; // given its place's ambient light as it moves
				pod::Vector3f ambientAt = {};
				bool ambientValid = false;
				uint32_t ambientRevision = ~0u; // (the probes' revision it took its light of: probes that came later, as a map's after what stands still in it, are taken)
				// the ambient it is drawn with, eased toward the one where it is (Source's r_lightinterp), and whether it is still on its way
				pod::Vector3f ambientNow[6] = {}, ambientTo[6] = {};
				bool ambientEasing = false;
				// the reflection probe it takes, where it was when it took it, and of which of the probes' revisions
				int32_t probe = -1;
				pod::Vector3f probeAt = {};
				uint32_t probeRevision = 0;
				bool probeValid = false, probeDirty = false;
				bool hidden = false; // survives a renderer restart
			};
			limen::stl::vector<Item> items;
			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		};
		// the current scene's
		Drawables& LIMEN_API current();
		// whether the entity loads a model of its own
		bool LIMEN_API loadsModel( limen::Entity& entity );
		// an entity's object of a mesh in a scene, starting as `value`; follows: lit by where it is as it moves
		limen::renderer::ObjectId LIMEN_API add( limen::Object& entity, limen::renderer::SceneId scene, limen::renderer::MeshId mesh, const pod::Instance::Object& value, bool follows );
		// its object given back; the tick reads it no longer
		void LIMEN_API remove( limen::Object& entity );
		void LIMEN_API remove( limen::renderer::ObjectId object );
		// whether an object is lit by where it is as it moves
		void LIMEN_API follow( limen::renderer::ObjectId object, bool follows );
		// its draws' colour (its overrides' `color`, what a new object of it starts with), its object's from the next tick
		void LIMEN_API color( limen::Object& entity, const pod::Vector4f& color );
		// a renderer scene that goes: its objects' entities read no longer
		void LIMEN_API forget( limen::renderer::SceneId scene );
		// each object put where its entity is: moved ones given to the renderer (probes: the light of their place, for those that follow it;
		// reflections: the nearest reflection probe, as it moves)
		void LIMEN_API tick( const pod::AmbientProbes* probes, const pod::ReflectionProbes* reflections = NULL );
		// renderer restart: lost forgets objects but keeps their hidden state, gained re-adds them to `scene` as they were
		void LIMEN_API lost();
		void LIMEN_API gained( limen::renderer::SceneId scene );
	}
}
