#pragma once

#include <limen/config.h>
#include <limen/utils/math/shapes.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/mesh/clip.h>
#include <limen/engine/graph/graph.h>
#include <limits>

namespace limen {
	namespace meshgrid {
		struct Node {
			struct {
				pod::Vector3f min = {};
				pod::Vector3f max = {};
			} extents;
			struct {
				pod::Vector3f min = {  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max() };
				pod::Vector3f max = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
			} effectiveExtents;

			pod::Vector3ui id = {};
			limen::stl::unordered_map<size_t, limen::Meshlet_T<>> meshlets;
		};
		struct Grid {
			pod::Vector3ui divisions = {1,1,1};
			int indices = 0;

			struct {
				pod::Vector3f min = {  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max() };
				pod::Vector3f max = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
				
				pod::Vector3f center = {};
				pod::Vector3f corner = {};
				
				pod::Vector3f size = {};
				pod::Vector3f piece = {};
			} extents;

		//	limen::stl::vector<Node> nodes;
			limen::stl::unordered_map<pod::Vector3ui, Node> nodes;
		};

		void LIMEN_API print( const Grid& );
		void LIMEN_API cleanup( Grid& );

		void LIMEN_API calculate( limen::meshgrid::Grid&, float = std::numeric_limits<float>::epsilon() );
		void LIMEN_API calculate( limen::meshgrid::Grid&, int, float = std::numeric_limits<float>::epsilon() );
		void LIMEN_API calculate( limen::meshgrid::Grid&, const pod::Vector3ui&, float = std::numeric_limits<float>::epsilon() );

		void LIMEN_API partition( limen::meshgrid::Grid&, const void*, size_t, const void*, size_t, const pod::Primitive& );
		void LIMEN_API partition( limen::meshgrid::Grid&, limen::Mesh&, const pod::Primitive& );
		
		template<typename T, typename U = uint32_t>
		void LIMEN_API partition( limen::meshgrid::Grid& grid, const limen::stl::vector<T>& vertices, const limen::stl::vector<U>& indices, const pod::Primitive& primitive ) {
			auto vertexDescriptor = T::descriptor.front();

			for ( auto& descriptor : T::descriptor ) if ( descriptor.name == "position" ) { vertexDescriptor = descriptor; break; }
			LIMEN_ASSERT( vertexDescriptor.name == "position" );

			return partition( grid, 
				vertices.data(), sizeof(T),
				indices.data(), sizeof(U),
				primitive
			);
		}

		template<typename T, typename U = uint32_t>
		limen::stl::vector<limen::Meshlet_T<T,U>> LIMEN_API partition(
			limen::meshgrid::Grid& grid,
			const limen::stl::vector<limen::Meshlet_T<T,U>>& meshlets,
			float eps = std::numeric_limits<float>::epsilon(),
			bool clip = false,
			bool cleanup = false
		) {
			size_t atlasID = 0;

			limen::stl::vector<limen::Meshlet_T<T,U>> partitioned;
			for ( auto& meshlet : meshlets ) {
				grid.extents.min = limen::vector::min( grid.extents.min, meshlet.primitive.instance.bounds.min );
				grid.extents.max = limen::vector::max( grid.extents.max, meshlet.primitive.instance.bounds.max );
			}

			limen::meshgrid::calculate( grid, eps );

			for ( auto& meshlet : meshlets ) {
				limen::meshgrid::partition<T,U>( grid, meshlet.vertices, meshlet.indices, meshlet.primitive );
			}
			if ( cleanup ) {
				limen::meshgrid::cleanup( grid );
			}

			for ( auto& [ _, node ] : grid.nodes ) {
				++atlasID;
				for ( auto& [ __, mlet ] : node.meshlets ) {
					if ( mlet.indices.empty() ) continue;

					auto& meshlet = meshlets[mlet.primitive.instance.primitiveID];
					
					size_t primitiveID = partitioned.size();
					auto& slice = partitioned.emplace_back();

					limen::stl::unordered_map<U, U> indexMap;
					for ( U globalID : mlet.indices ) {
						if ( indexMap.find(globalID) == indexMap.end() ) {
							indexMap[globalID] = (U)(slice.vertices.size());
							slice.vertices.emplace_back(meshlet.vertices[globalID]);
						}
						slice.indices.emplace_back( indexMap[globalID] );
					}

					if ( clip ) {
						node.effectiveExtents.min = node.extents.min;
						node.effectiveExtents.max = node.extents.max;
						limen::shapes::clip<T,U>( slice.vertices, slice.indices, pod::AABB{ node.extents.min, node.extents.max } );
						// blender outputs poopy tangents that don't get fixed here
						// better to recalculate them before slicing anyways
						// limen::mesh::tangents<T,U>( slice.vertices, slice.indices );
					}

					slice.primitive.instance = meshlet.primitive.instance;
					slice.primitive.instance.materialID = meshlet.primitive.instance.materialID;
					slice.primitive.instance.primitiveID = primitiveID;
					slice.primitive.instance.meshID = meshlet.primitive.instance.meshID;
					slice.primitive.instance.objectID = 0;
					slice.primitive.instance.auxID = atlasID;
					slice.primitive.instance.bounds.min = node.effectiveExtents.min;
					slice.primitive.instance.bounds.max = node.effectiveExtents.max;
					slice.primitive.instance.bounds.center = (node.effectiveExtents.max + node.effectiveExtents.min) * 0.5f;
					slice.primitive.instance.bounds.extent = (node.effectiveExtents.max - node.effectiveExtents.min) * 0.5f;

					slice.primitive.drawCommand.indices = slice.indices.size();
					slice.primitive.drawCommand.instances = 1;
					slice.primitive.drawCommand.indexID = 0;
					slice.primitive.drawCommand.vertexID = 0;
					slice.primitive.drawCommand.instanceID = 0;
					slice.primitive.drawCommand.auxID = atlasID; // meshlet.primitive.instance.meshID;
					slice.primitive.drawCommand.vertices = slice.vertices.size();
				}
			}

			return partitioned;
		}
	}
}