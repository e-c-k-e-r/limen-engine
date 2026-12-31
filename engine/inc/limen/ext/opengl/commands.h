#pragma once

#include <mutex>

#include <limen/ext/opengl/ogl.h>

#include <limen/ext/opengl/uniform.h>
#include <limen/ext/opengl/buffer.h>
#include <limen/ext/opengl/texture.h>

#include <limen/utils/thread/thread.h>
#include <limen/utils/thread/perthread.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/ext/opengl/graphicdescriptor.h>

#define LIMEN_COMMAND_BUFFER_USERDATA 1

namespace ext {
	namespace opengl {
		struct Device;
		struct Graphic;
		
		struct LIMEN_API CommandBuffer {
		public:
			struct LIMEN_API Info {
				ext::opengl::enums::Command::type_t type = 0;
				Info* next = NULL;
			};
			struct LIMEN_API InfoClear : public Info {
			//	ext::opengl::enums::Command::type_t type = 0;
				pod::Vector4f color = {};
				float depth = 0;
				uint32_t bits = 0;
			};
			struct LIMEN_API InfoViewport : public Info {
			//	ext::opengl::enums::Command::type_t type = 0;
				pod::Vector2ui corner = {};
				pod::Vector2ui size = {};
			};
			struct LIMEN_API InfoVariant : public Info {
			//	ext::opengl::enums::Command::type_t type = 0;
				typedef std::function<void()> function_t;
				function_t lambda;
			};
			struct LIMEN_API InfoDraw : public Info {
				GraphicDescriptor descriptor = {};

				struct {
					limen::Mesh::Attribute index = {};
					limen::Mesh::Attribute position = {};
					limen::Mesh::Attribute uv = {};
					limen::Mesh::Attribute st = {};
					limen::Mesh::Attribute normal = {};
					limen::Mesh::Attribute color = {};
					limen::Mesh::Attribute instance = {};
					limen::Mesh::Attribute indirect = {};
				} attributes;
				
				struct Matrices {
					const pod::Matrix4f* model = NULL;
					const pod::Matrix4f* view = NULL;
					const pod::Matrix4f* projection = NULL;
				} matrices;
				
				struct {
					ext::opengl::Texture::Descriptor primary = {};
					ext::opengl::Texture::Descriptor secondary = {};
					bool over = false; // the secondary over the first by its alpha (an eye's iris at its st, clamped), not times it (a lightmap)
				} textures;

				struct {
					int8_t modeAlpha{};
					float alphaCutoff = 0.001f;
				} blend;

				struct {
					bool enabled = false;
					pod::Vector4f value = { 1, 1, 1, 1 };
					const pod::Vector4f* pointer = NULL;
					// an instance's: its object's colour times its material's as they are when it is drawn (a pulse, a fade: nothing recorded
					// again), times its detail's tint; at alpha 0 it is not drawn (`enabled`: the colour is applied where it is not white)
					const pod::Vector4f* object = NULL;
					const pod::Vector4f* material = NULL;
					pod::Vector3f tint = { 1, 1, 1 };
				} color;
			};

			#if LIMEN_COMMAND_BUFFER_USERDATA
				typedef limen::Userdata userdata_t;
			#else
				typedef Info* userdata_t;
			#endif
			typedef std::function<void()> function_t;
			static size_t preallocate;

			Device* device = NULL;
			size_t state = 0;
			limen::stl::vector<CommandBuffer::userdata_t> infos;
			std::mutex* mutex = NULL; // (created by initialize when null)
			
			void initialize( Device& device );
			void destroy();

			void record( const CommandBuffer::Info& );
			void record( const CommandBuffer::InfoVariant::function_t& );
			void record( const CommandBuffer& );

			void submit();
			void flush();
			void start();
			void end();
			size_t size() const;
			static void forgetState(); // a context created (a restart's): the GL state the commands keep track of is as it was at the start, not the last context's
			// the fog the draws after it are seen through, linear by their distance from the eye: from, to (metres), the most of it (0: none), its colour;
			// an additive draw fogs to black (it fades out)
			static void fog( const pod::Vector3f& distance, const pod::Vector3f& color );
		protected:
			pod::Matrix4f bindUniform( const Buffer::Descriptor& descriptor );
			void drawIndexed( const InfoDraw& );
		//	void draw( const InfoDraw&, const Info&, const limen::stl::vector<InfoTexture*>& = {} );
		//	void drawIndexed( const InfoDraw&, const Info&, const Info&, const limen::stl::vector<InfoTexture*>& = {} );
		};
	}
}