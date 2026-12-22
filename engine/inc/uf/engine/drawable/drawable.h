#pragma once

// an entity drawn with a mesh: its object in the renderer's scene, put where the entity is each tick
#include <uf/engine/object/object.h>
#include <uf/engine/property/property.h>
#include <uf/utils/renderer/scene.h>

#include <memory>
#include <mutex>

namespace pod {
	struct AmbientProbes;

	struct UF_API Drawable {
		uf::renderer::ObjectId object = 0;
		uf::renderer::MeshId mesh = 0;
		uf::stl::string key; // its mesh's key in the graph resources
		uint32_t joints = 0;
		bool still = false, drawn = false;
		bool wanted = false; // shown once its mesh is back: uf::graph::setHidden while its mesh was given up
		// overrides of the graph's: sky room and its fog (from the sky eye; colour 0-1, metres), static GI, faces, cull, fragment shader, colour,
		// ambient cube (+x -x +y -y +z -z; empty = probes)
		struct Overrides {
			bool sky = false, still = false;
			struct { bool enabled = false; pod::Vector3f color = {}; float start = 0, end = 0; } fog;
			uint8_t face = 0xFF; // uf::graph::DrawDefaults::FrontFace; 0xFF: its graph's
			uint8_t cull = 0xFF; // uf::renderer::Cull; 0xFF: its graph's
			pod::Vector4f color = { 1, 1, 1, 1 };
			uf::stl::vector<pod::Vector3f> ambient;
		#if !UF_ENV_DREAMCAST
			uf::stl::string fragment;
		#endif
			static const uf::property::Table& properties();
			// its overrides of its graph's draw defaults (`graph.renderer.front face`, `cull mode`, `graph.shaders.fragment`); on an entity that loads a
			// model of its own (uf::drawable::loadsModel) those names are that model's uf::graph::DrawDefaults
			static const uf::property::Table& ofDefaults();
		} overrides;
	};

}

namespace uf {
	namespace drawable {
		// a scene's drawn entities (a component of the scene)
		class UF_API Drawables {
		public:
			struct Item {
				uf::Entity* entity = NULL; // NULL: gone, dropped next tick
				uf::renderer::SceneId scene = 0;
				uf::renderer::ObjectId object = 0;
				pod::Instance::Object value; // as last given
				uint32_t revision = (uint32_t) -1;
				pod::Transform<>* transform = NULL;
				pod::Transform<> flat;
				bool flatValid = false, prevStale = false, dirty = false;
				bool follows = false; // given its place's ambient light as it moves
				pod::Vector3f ambientAt = {};
				bool ambientValid = false;
				bool hidden = false; // survives a renderer restart
			};
			uf::stl::vector<Item> items;
			std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();
		};
		// the current scene's
		Drawables& UF_API current();
		// whether the entity loads a model of its own
		bool UF_API loadsModel( uf::Entity& entity );
		// an entity's object of a mesh in a scene, starting as `value`; follows: lit by where it is as it moves
		uf::renderer::ObjectId UF_API add( uf::Object& entity, uf::renderer::SceneId scene, uf::renderer::MeshId mesh, const pod::Instance::Object& value, bool follows );
		// its object given back; the tick reads it no longer
		void UF_API remove( uf::Object& entity );
		void UF_API remove( uf::renderer::ObjectId object );
		// whether an object is lit by where it is as it moves
		void UF_API follow( uf::renderer::ObjectId object, bool follows );
		// a renderer scene that goes: its objects' entities read no longer
		void UF_API forget( uf::renderer::SceneId scene );
		// each object put where its entity is: moved ones given to the renderer (probes: the light of their place, for those that follow it)
		void UF_API tick( const pod::AmbientProbes* probes );
		// renderer restart: lost forgets objects but keeps their hidden state, gained re-adds them to `scene` as they were
		void UF_API lost();
		void UF_API gained( uf::renderer::SceneId scene );
	}
}
