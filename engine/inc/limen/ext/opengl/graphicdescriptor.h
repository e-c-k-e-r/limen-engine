#pragma once

#include <limen/ext/opengl/enums.h>
#include <limen/utils/mesh/mesh.h>

// how a graphic is drawn by a render mode: what its pipelines and descriptor sets are keyed by
namespace ext {
	namespace opengl {
		struct LIMEN_API GraphicDescriptor {
			typedef size_t hash_t;
			
			limen::stl::string renderMode = "";
			limen::stl::string pipeline = "";
			hash_t material = {};

			uint32_t renderTarget = 0;
			uint32_t subpass = 0;
			uint32_t aux = 0;
			uint32_t constant = 0xFFFFFFFFu;
			const pod::Matrix4f* view = NULL; // drawn from another eye than its camera's (a view through a portal): that eye's view; none: the camera's
			const pod::Matrix4f* projection = NULL; // and its lens (a camera feed's): none, the camera's
			
			struct {
				size_t width = 1;
				size_t height = 1;
				size_t depth = 1;
				uint32_t point = 0;
			} bind;

			struct {
				limen::Mesh::Input vertex, index, instance, indirect;
				size_t bufferOffset = 0;
			} inputs;

			ext::opengl::enums::PrimitiveTopology::type_t topology = ext::opengl::enums::PrimitiveTopology::TRIANGLE_LIST;
			ext::opengl::enums::PolygonMode::type_t fill = ext::opengl::enums::PolygonMode::FILL;
			ext::opengl::enums::CullMode::type_t cullMode = ext::opengl::enums::CullMode::BACK;
			ext::opengl::enums::Face::type_t frontFace = ext::opengl::enums::Face::CW;
			float lineWidth = 1.0f;

			struct {
				bool test = true;
				bool write = true;
				ext::opengl::enums::Compare::type_t operation = ext::opengl::enums::Compare::GREATER_OR_EQUAL;
				float min = 1.0f;
				float max = 0.0f;
				struct {
					bool enable = false;
					float constant = 0;
					float slope = 0;
					float clamp = 0;
				} bias;
			} depth;

			struct {
				bool enabled = true;
			} blend;
			
			bool invalidated = false;

			hash_t hash() const;
			bool operator==( const GraphicDescriptor& right ) const { return this->hash() == right.hash(); }
			bool operator!=( const GraphicDescriptor& right ) const { return this->hash() != right.hash(); }
		};
	}
}

namespace std {
	template <>
	struct hash<ext::opengl::GraphicDescriptor> {
		size_t operator()(const ext::opengl::GraphicDescriptor& descriptor) const { return descriptor.hash(); }
	};
}
