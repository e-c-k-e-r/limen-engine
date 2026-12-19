#pragma once

#include <uf/config.h>
#include <uf/utils/mesh/polymesh.h>
#include <uf/utils/math/transform.h>
#include <uf/engine/graph/graph.h>

namespace pod {
	// what the mapper makes (a .geom): objects of polygon meshes, each a node of the graph it is read as, by an ID the mapper gave it
	struct UF_API Geom {
		enum Collision : uint8_t { NONE = 0, MESH = 1, HULL = 2 }; // its body: none, its triangles (still), its hull (one that moves)
		struct Object {
			uint32_t id = 0; // (its node's ID: what its edits and records are kept by)
			uf::stl::string name;
			pod::Transform<> transform;
			uint8_t collision = MESH;
			uf::stl::string region; // (what streaming and culling are to take it as part of: "" none said)
			pod::Vector4f color = { 1, 1, 1, 1 }; // (what its draws are multiplied by: its node's `color`, its object's colour; a dev material is monochrome for it)
			pod::PolyMesh mesh; // its materials' names are material assets' paths (uf::graph::readMaterial), from the file's folder
		};
		uf::stl::vector<Object> objects;
		uint32_t next = 1; // the ID the next object is given
	};
}

namespace uf {
	namespace geom {
		uint32_t UF_API add( pod::Geom& geom, pod::Geom::Object&& object ); // given the next ID; returns it
		pod::Geom::Object* UF_API find( pod::Geom& geom, uint32_t id );

		// its bytes (what is written), and JSON to edit by hand (the same): either is read from a .geom
		void UF_API toStream( const pod::Geom& geom, uf::stl::writer& writer );
		bool UF_API fromStream( uf::stl::reader& reader, pod::Geom& geom );
		ext::json::Value UF_API encode( const pod::Geom& geom );
		bool UF_API decode( const ext::json::Value& json, pod::Geom& geom );
		bool UF_API read( const uf::stl::string& filename, pod::Geom& geom );
		bool UF_API write( const uf::stl::string& filename, const pod::Geom& geom, bool json = false );
		// what the mapper has of one, unsaved: read in place of its file (`read`, so `load`) until it is let go (NULL); drawn without its lightmaps (they are
		// of what was saved)
		void UF_API hold( const uf::stl::string& filename, const pod::Geom* geom );
		bool UF_API held( const uf::stl::string& filename );

		// read as a graph: a node each object (its ID the object's, its body as it says), drawn as its faces are cut, its materials read from their paths
		// (one that cannot be, or none, the default's), all of its meshes laid out for its lightmaps unless its description says none (`exporter.unwrap`)
		void UF_API load( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata );
	}
}
