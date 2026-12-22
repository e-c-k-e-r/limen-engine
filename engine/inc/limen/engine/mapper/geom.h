#pragma once

#include <limen/config.h>
#include <limen/utils/mesh/polymesh.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/graph/graph.h>

namespace pod {
	// the mapper's .geom: objects of polygon meshes, each read as a graph node with the ID the mapper gave it
	struct LIMEN_API Geom {
		enum Collision : uint8_t { NONE = 0, MESH = 1, HULL = 2 }; // its body: none, static triangles, a moving hull
		struct Object {
			uint32_t id = 0; // its node's ID, which edits and records key on
			limen::stl::string name;
			pod::Transform<> transform;
			uint8_t collision = MESH;
			limen::stl::string region; // the streaming and culling region it belongs to, "" for none
			pod::Vector4f color = { 1, 1, 1, 1 }; // multiplies its draws as its node's `color`; dev materials are monochrome for it
			pod::PolyMesh mesh; // material names are material asset paths from the file's folder, limen::graph::readMaterial
		};
		limen::stl::vector<Object> objects;
		uint32_t next = 1; // the ID the next object is given
	};
}

namespace limen {
	namespace geom {
		uint32_t LIMEN_API add( pod::Geom& geom, pod::Geom::Object&& object ); // given the next ID; returns it
		pod::Geom::Object* LIMEN_API find( pod::Geom& geom, uint32_t id );

		// binary for writing, JSON with the same content for hand edits; a .geom reads as either
		void LIMEN_API toStream( const pod::Geom& geom, limen::stl::writer& writer );
		bool LIMEN_API fromStream( limen::stl::reader& reader, pod::Geom& geom );
		ext::json::Value LIMEN_API encode( const pod::Geom& geom );
		bool LIMEN_API decode( const ext::json::Value& json, pod::Geom& geom );
		bool LIMEN_API read( const limen::stl::string& filename, pod::Geom& geom );
		bool LIMEN_API write( const limen::stl::string& filename, const pod::Geom& geom, bool json = false );
		// the mapper's unsaved copy, read in place of the file by `read` and `load` until released with NULL;
		// drawn without lightmaps, which belong to the saved file
		void LIMEN_API hold( const limen::stl::string& filename, const pod::Geom* geom );
		bool LIMEN_API held( const limen::stl::string& filename );

		// read as a graph: a node per object with its ID and body, drawn as its faces are cut, materials read from their paths or the default,
		// every mesh unwrapped for lightmaps unless `exporter.unwrap` is none
		void LIMEN_API load( limen::graph::ImportContext& import, const limen::stl::string& filename );
	}
}
