#pragma once

#include <limen/ext/opengl/ogl.h>
#include <limen/ext/opengl/buffer.h>
#include <limen/ext/opengl/commands.h>
#include <limen/spec/context/context.h>
#include <limen/utils/window/window.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/thread/perthread.h>

#include <deque>

namespace ext {
	namespace opengl {
		struct LIMEN_API Device {
		public:
			limen::Window* window;
			spec::Context::Settings contextSettings;
			limen::ThreadUnique<spec::Context*> contexts;
			
			CommandBuffer commandBuffer;
			struct HandlePool {
				static size_t pageSize;
				typedef GLuint handle_t;

				enums::Command::type_t type;
				std::deque<handle_t> available;
				limen::stl::vector<handle_t> pool;

				void allocate();
				void allocate(size_t);
				void clear();

				bool used(handle_t);

				size_t alloc( handle_t& );
				void free( handle_t& );

			} textures, buffers;

			struct {
				limen::stl::vector<Buffer> buffers;
				limen::stl::vector<Texture> textures;
			} transient;

			void initialize();
			void destroy();

			GLuint createBuffer( enums::Buffer::type_t usage, GLsizeiptr size, void* data = NULL, bool aliased = false );
			void* getBuffer( GLuint );
			void destroyBuffer( GLuint& );

			size_t createTexture( GLuint& );
			void destroyTexture( GLuint& );

			spec::Context& activateContext();
			spec::Context& activateContext(limen::thread::id_t);
		};
	}
}