#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/opengl.h>
#include <limen/ext/opengl/commands.h>
#include <limen/ext/opengl/graphic.h>

#include <limen/utils/memory/vector.h>
#include <bitset>

#include <limen/utils/mesh/mesh.h>

namespace {
	inline bool isReverseZProjection( const pod::Matrix4f& proj ) {
		return proj(2,2) <= 0.0f && proj(2,3) > 0.0f;
	}

	void patch_commands( limen::stl::vector<ext::opengl::CommandBuffer::userdata_t>& infos ) {
		// modify state as necessary
		bool isReverseZ = false;
		for ( auto& info : infos ) {
		#if LIMEN_COMMAND_BUFFER_USERDATA
			auto* header = (ext::opengl::CommandBuffer::Info*) (void*) info;
		#else
			auto* header = (ext::opengl::CommandBuffer::Info*) info;
		#endif
			if ( header->type != ext::opengl::enums::Command::DRAW ) continue;
			auto* drawInfo = (ext::opengl::CommandBuffer::InfoDraw*) header;
			if ( !drawInfo->matrices.projection || !isReverseZProjection( *drawInfo->matrices.projection ) ) continue;
			isReverseZ = true;
			break;
		}

		if ( isReverseZ ) {
			for ( auto& info : infos ) {
			#if LIMEN_COMMAND_BUFFER_USERDATA
				auto* header = (ext::opengl::CommandBuffer::Info*) (void*) info;
			#else
				auto* header = (ext::opengl::CommandBuffer::Info*) info;
			#endif
				if ( header->type == ext::opengl::enums::Command::CLEAR ) {
					auto* info = (ext::opengl::CommandBuffer::InfoClear*) header;
					info->depth = 0.0f;
				} else if ( header->type == ext::opengl::enums::Command::DRAW ) {
					auto* info = (ext::opengl::CommandBuffer::InfoDraw*) header;

					info->descriptor.depth.min = info->descriptor.aux == 2 ? 0.99f : 0.0f; // (a view model's band, nearest of all)
					info->descriptor.depth.max = 1.0f;

					GLenum op = info->descriptor.depth.operation;
					if ( op == GL_LESS ) {
						info->descriptor.depth.operation = GL_GREATER;
					} else if ( op == GL_LEQUAL ) {
						info->descriptor.depth.operation = GL_GEQUAL;
					}
				}
			}
		}
	}

	bool matrix_equals( const pod::Matrix4f* a, const pod::Matrix4f* b ) {
		if ( !a || !b ) return false;
		return limen::matrix::equals( *a, *b );
	}
	struct State {
		bool initialized = false;
		bool invalidated = true;

		// matricies
		const pod::Matrix4f* lastProjPtr = nullptr;
		const pod::Matrix4f* lastViewPtr = nullptr;
		const pod::Matrix4f* lastModelPtr = nullptr;

		pod::Matrix4f projection = limen::matrix::identity();
		pod::Matrix4f modelView = limen::matrix::identity();
		pod::Matrix4f ndc = limen::matrix::identity();

		bool modelViewDirty = true;
		bool projectionDirty = true;

		// blending
		bool blendEnabled = false;
		bool alphaTestEnabled = false;
		float alphaCutoff = -1.0f;
		
		pod::Vector4f color = {1,1,1,1};
		float lineWidth = 1.0f;

		// fog (CommandBuffer::fog): its colour, and whether the one set is black (an additive draw's; -1: neither yet)
		bool fogEnabled = false;
		pod::Vector4f fogColor = {0,0,0,1};
		int fogBlack = -1;

		// culling
		bool cullEnabled = false;
		GLenum cullFace = GL_BACK;
		GLenum frontFace = GL_CCW;

		// depth
		bool depthTestEnabled = false;
		bool depthWriteEnabled = true;
		float depthMin = 0.0f;
		float depthMax = 1.0f;
		GLenum depthOp = GL_LEQUAL;

		// textures
		GLuint boundTexture0 = 0;
		GLuint boundTexture1 = 0;
		bool tex0Enabled = false;
		bool tex1Enabled = false;
		GLenum tex0Target = GL_TEXTURE_2D;
		GLenum tex1Target = GL_TEXTURE_2D;

		// client states
		bool normalArrayEnabled = false;
		bool colorArrayEnabled = false;
		bool texCoord0ArrayEnabled = false;
		bool texCoord1ArrayEnabled = false;

		void invalidate() {
			initialized = false;

			lastProjPtr = nullptr;
			lastViewPtr = nullptr;
			lastModelPtr = nullptr;
			modelViewDirty = true;
			projectionDirty = true;

			blendEnabled = false;
			alphaTestEnabled = false;
			alphaCutoff = -1.0f;

			color = {-1,-1,-1,-1};
			lineWidth = 1.0f;
			fogBlack = -1;

			cullEnabled = false;
			cullFace = GL_BACK;
			frontFace = GL_CCW;

			depthTestEnabled = false;
			depthWriteEnabled = true;

			boundTexture0 = 0;
			boundTexture1 = 0;
			tex0Enabled = false;
			tex1Enabled = false;
			tex0Target = GL_TEXTURE_2D;
			tex1Target = GL_TEXTURE_2D;

			normalArrayEnabled = false;
			colorArrayEnabled = false;
			texCoord0ArrayEnabled = false;
			texCoord1ArrayEnabled = false;

			GL_ERROR_CHECK(glDisable(GL_BLEND));
			GL_ERROR_CHECK(glDisable(GL_ALPHA_TEST));
			GL_ERROR_CHECK(glDisable(GL_CULL_FACE));
			GL_ERROR_CHECK(glDisable(GL_DEPTH_TEST));
			GL_ERROR_CHECK(glDepthMask(GL_TRUE));

			GL_ERROR_CHECK(glActiveTexture(GL_TEXTURE0));
			GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE0));
			GL_ERROR_CHECK(glDisable(GL_TEXTURE_2D));
			GL_ERROR_CHECK(glBindTexture(GL_TEXTURE_2D, 0));
			GL_ERROR_CHECK(glDisableClientState(GL_TEXTURE_COORD_ARRAY));

			GL_ERROR_CHECK(glActiveTexture(GL_TEXTURE1));
			GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE1));
			GL_ERROR_CHECK(glDisable(GL_TEXTURE_2D));
			GL_ERROR_CHECK(glBindTexture(GL_TEXTURE_2D, 0));
			GL_ERROR_CHECK(glDisableClientState(GL_TEXTURE_COORD_ARRAY));

			GL_ERROR_CHECK(glDisableClientState(GL_NORMAL_ARRAY));
			GL_ERROR_CHECK(glDisableClientState(GL_COLOR_ARRAY));
			GL_ERROR_CHECK(glDisableClientState(GL_VERTEX_ARRAY));
		}

		void update( const ext::opengl::CommandBuffer::InfoDraw::Matrices& matrices ) {
			pod::Matrix4f inProj = matrices.projection ? *matrices.projection : limen::matrix::identity();
			pod::Matrix4f inView = matrices.view ? *matrices.view : limen::matrix::identity();
			pod::Matrix4f inModel = matrices.model ? *matrices.model : limen::matrix::identity();

			bool projectionChanged = !limen::matrix::equals(projection, inProj);

			pod::Matrix4f inModelView = inView * inModel;
			bool modelViewChanged = !limen::matrix::equals(modelView, inModelView);

			if ( projectionChanged || modelViewChanged ) {
				if ( projectionChanged ) {
					projectionDirty = true;
					projection = inProj;
				}

				if ( modelViewChanged ) {
					modelViewDirty = true;
					modelView = inModelView;
				}

				ndc = projection * modelView;
			}
		}
	} shadowState;

	bool inside( const pod::Instance& instance, const pod::Matrix4f& mat ) {
		#pragma unroll
		for ( auto p = 0; p < 6; ++p ) {
			int i = p / 2;
			int j = p % 2;
			int s = 1 - (j * 2);

			pod::Vector3f normal = {
				mat(3,0) + s * mat(i,0),
				mat(3,1) + s * mat(i,1),
				mat(3,2) + s * mat(i,2)
			};
			float w = mat(3,3) + s * mat(i,3);
			float r = limen::vector::dot( instance.bounds.extent, limen::vector::abs( normal ) );
			float d = limen::vector::dot( instance.bounds.center, normal ) + w;
			if ( d < -r ) return false;
		}

		return true;
	}

	// an attribute as the floats it stands for (limen::mesh::read: halves, the engine's 16-bit quantizations)
	void remapAttribute( uint8_t*& ptr, size_t& stride, GLenum& type, limen::stl::vector<float>& remapBuffer, const limen::renderer::AttributeDescriptor& descriptor, size_t vertexCount ) {
		const size_t compCount = descriptor.encoding == limen::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL ? 3 : descriptor.components;
		remapBuffer.assign( vertexCount * compCount, 0.0f );
		size_t inStride = stride > 0 ? stride : descriptor.size;
		for ( size_t v = 0; v < vertexCount; ++v ) limen::mesh::read( descriptor, ptr + v * inStride, remapBuffer.data() + v * compCount, compCount );
		ptr = (uint8_t*) remapBuffer.data();
		type = GL_FLOAT;
		stride = 0;
	};
}
size_t ext::opengl::CommandBuffer::preallocate = 8;
void ext::opengl::CommandBuffer::initialize( Device& device ) {
	this->device = &device;
	if ( !this->mutex ) this->mutex = new std::mutex;
	infos.reserve(CommandBuffer::preallocate);
}
void ext::opengl::CommandBuffer::destroy() {
	this->flush();
	
	if ( this->mutex ) delete this->mutex;
	this->mutex = NULL;
}
void ext::opengl::CommandBuffer::start() {
	if ( state == 1 ) return;
	flush();
	state = 1;
	mutex->lock();
}
void ext::opengl::CommandBuffer::end() {
	if ( state != 1 ) return;

	//::patch_commands( infos );

	state = 2;
	mutex->unlock();
}
void ext::opengl::CommandBuffer::record( const CommandBuffer::Info& header ) {
	if ( state != 1 ) return;
	switch ( header.type ) {
		case ext::opengl::enums::Command::CLEAR: {
			InfoClear* info = (InfoClear*) &header;
		#if LIMEN_COMMAND_BUFFER_USERDATA
			auto& userdata = infos.emplace_back();
			userdata.create<InfoClear>( *info );
			info = &userdata.get<InfoClear>();
		#else
			info = new InfoClear(*info);
			infos.emplace_back(info);
		#endif
			info->type = enums::Command::CLEAR;
			info->next = NULL;
		} break;
		case ext::opengl::enums::Command::VIEWPORT: {
			InfoViewport* info = (InfoViewport*) &header;
			if ( info->size.x == 0 ) info->size.x = ext::opengl::settings::width;
			if ( info->size.y == 0 ) info->size.y = ext::opengl::settings::height;
		#if LIMEN_COMMAND_BUFFER_USERDATA
			auto& userdata = infos.emplace_back();
			userdata.create<InfoViewport>( *info );
			info = &userdata.get<InfoViewport>();
		#else
			info = new InfoViewport(*info);
			infos.emplace_back(info);
		#endif
			info->type = enums::Command::VIEWPORT;
			info->next = NULL;
		} break;
		case ext::opengl::enums::Command::VARIANT: {
			InfoVariant* info = (InfoVariant*) &header;
		#if LIMEN_COMMAND_BUFFER_USERDATA
			auto& userdata = infos.emplace_back();
			userdata.create<InfoVariant>( *info );
			info = &userdata.get<InfoVariant>();
		#else
			info = new InfoVariant(*info);
			infos.emplace_back(info);
		#endif
			info->type = enums::Command::VARIANT;
			info->next = NULL;
		} break;
		case ext::opengl::enums::Command::DRAW: {
			InfoDraw* info = (InfoDraw*) &header;
		#if LIMEN_COMMAND_BUFFER_USERDATA
			auto& userdata = infos.emplace_back();
			userdata.create<InfoDraw>( *info );
			info = &userdata.get<InfoDraw>();
		#else
			info = new InfoDraw(*info);
			infos.emplace_back(info);
		#endif
			info->type = enums::Command::DRAW;
			info->next = NULL;
		} break;
		default: {
		} break;
	}
}
void ext::opengl::CommandBuffer::record( const InfoVariant::function_t& lambda ) {
	InfoVariant lambdaCommandInfo = {};
	lambdaCommandInfo.type = ext::opengl::enums::Command::VARIANT;
	lambdaCommandInfo.lambda = lambda;
	record(lambdaCommandInfo);
}
void ext::opengl::CommandBuffer::record( const CommandBuffer& commandBuffer ) {
	infos.insert( infos.end(), commandBuffer.infos.begin(), commandBuffer.infos.end() );
}
void ext::opengl::CommandBuffer::forgetState() { ::shadowState = {}; }
void ext::opengl::CommandBuffer::fog( const pod::Vector3f& distance, const pod::Vector3f& color ) {
	const bool on = distance.z > 0.0f && distance.y > distance.x;
	if ( on ) {
		// GL's reaches all of its colour at its end: the most of it is met at the end by a ramp that goes on past it (as far as the most is short of all)
		GL_ERROR_CHECK(glFogi(GL_FOG_MODE, GL_LINEAR));
		GL_ERROR_CHECK(glFogf(GL_FOG_START, distance.x));
		GL_ERROR_CHECK(glFogf(GL_FOG_END, distance.x + ( distance.y - distance.x ) / std::min( 1.0f, distance.z )));
		::shadowState.fogColor = { color.x, color.y, color.z, 1.0f };
		::shadowState.fogBlack = -1;
	}
	if ( on != ::shadowState.fogEnabled ) {
		if ( on ) { GL_ERROR_CHECK(glEnable(GL_FOG)); }
		else { GL_ERROR_CHECK(glDisable(GL_FOG)); }
		::shadowState.fogEnabled = on;
	}
}
void ext::opengl::CommandBuffer::submit() {
	if ( infos.empty() ) return;
	mutex->lock();

	//::shadowState.invalidate();
	// a texture created or deleted since (by its own binds, then 0) leaves GL's binding not what was last bound here: not known, bound again by the next draw
	::shadowState.boundTexture0 = ::shadowState.boundTexture1 = ~(GLuint) 0;
	::patch_commands( infos );

	for ( auto& info : infos ) {
	#if LIMEN_COMMAND_BUFFER_USERDATA
		CommandBuffer::Info* header = (CommandBuffer::Info*) (void*) info;
	#else
		CommandBuffer::Info* header = (CommandBuffer::Info*) info;
	#endif
		switch ( header->type ) {
			case ext::opengl::enums::Command::CLEAR: {
				InfoClear* info = (InfoClear*) header;
				if ( !::shadowState.depthWriteEnabled ) {
					GL_ERROR_CHECK(glDepthMask(GL_TRUE));
					::shadowState.depthWriteEnabled = true;
				}
				GL_ERROR_CHECK(glClearColor(info->color[0], info->color[1], info->color[2], info->color[3]));
				GL_ERROR_CHECK(glClearDepth(info->depth));
				GL_ERROR_CHECK(glClear(info->bits));
				GL_ERROR_CHECK(glLightModelfv(GL_LIGHT_MODEL_AMBIENT, &info->color[0]));
			} break;
			case ext::opengl::enums::Command::VIEWPORT: {
				InfoViewport* info = (InfoViewport*) header;
				GL_ERROR_CHECK(glViewport(info->corner[0], info->corner[1], info->size[0], info->size[1]));

			} break;
			case ext::opengl::enums::Command::VARIANT: {
				InfoVariant* info = (InfoVariant*) header;
				if ( info->lambda ) info->lambda();
			} break;
			case ext::opengl::enums::Command::DRAW: {
				InfoDraw* info = (InfoDraw*) header;
				::shadowState.update( info->matrices );

				if ( ext::opengl::settings::pipelines::culling && info->attributes.instance.pointer && info->attributes.instance.length == sizeof(pod::Instance) ) {
					const pod::Instance& instance = *(pod::Instance*) info->attributes.instance.pointer;
					// (its bounds are its mesh's at rest: a skinned one's posed vertices may be anywhere, Breen's head seated outside his rest pose's box)
					if ( instance.jointID < 0 && !::inside( instance, ::shadowState.ndc ) ) continue;
				}

				drawIndexed( *info );
			} break;
			default: {
			} break;
		}
	}

	state = 3;
	mutex->unlock();
}
void ext::opengl::CommandBuffer::flush() {
	mutex->lock();
	#if !LIMEN_COMMAND_BUFFER_USERDATA
	for ( auto& info : infos ) {
		CommandBuffer::Info* header = (CommandBuffer::Info*) info;
		switch ( header->type ) {
			case ext::opengl::enums::Command::CLEAR: {
				InfoClear* info = (InfoClear*) header;
				delete info;
			} break;
			case ext::opengl::enums::Command::VIEWPORT: {
				InfoViewport* info = (InfoViewport*) header;
				delete info;
			} break;
			case ext::opengl::enums::Command::VARIANT: {
				InfoVariant* info = (InfoVariant*) header;
				delete info;
			} break;
			case ext::opengl::enums::Command::DRAW: {
				InfoDraw* info = (InfoDraw*) header;
				delete info;
			} break;
			default: {
			} break;
		}
	}
	#endif
	infos.clear();
	state = 0;
	mutex->unlock();
}
size_t ext::opengl::CommandBuffer::size() const {
	return infos.size();
}

pod::Matrix4f ext::opengl::CommandBuffer::bindUniform( const ext::opengl::Buffer::Descriptor& descriptor ) {
	return limen::matrix::identity();
}

void ext::opengl::CommandBuffer::drawIndexed( const ext::opengl::CommandBuffer::InfoDraw& drawInfo ) {
	// an instance's colour as it is now (its object's times its material's, its detail's tint): at alpha 0 it is not drawn
	pod::Vector4f live = drawInfo.color.value;
	bool colored = drawInfo.color.enabled;
	if ( drawInfo.color.object && drawInfo.color.material ) {
		live = *drawInfo.color.object * *drawInfo.color.material;
		if ( live.w == 0.0f ) return;
		for ( int c = 0; c < 3; ++c ) live[c] *= drawInfo.color.tint[c];
		colored = drawInfo.color.enabled && live != pod::Vector4f{ 1.0f, 1.0f, 1.0f, 1.0f };
	}
	if ( ::shadowState.modelViewDirty ) {
		GL_ERROR_CHECK(glMatrixMode(GL_MODELVIEW));
		GL_ERROR_CHECK(glLoadMatrixf( &::shadowState.modelView[0] ));
		::shadowState.modelViewDirty = false;
	}

	if ( ::shadowState.projectionDirty ) {
		GL_ERROR_CHECK(glMatrixMode(GL_PROJECTION));
		GL_ERROR_CHECK(glLoadMatrixf( &::shadowState.projection[0] ));
		::shadowState.projectionDirty = false;
	}

	// as the shaders do: a mask (2) is cut at its cutoff and drawn opaque, a blend (1) is blended and only what is clear is cut, emissive (3) is opaque,
	// an additive one (4) is added to what is behind it by its alpha
	const int32_t alphaMode = drawInfo.blend.modeAlpha;
	const bool additive = alphaMode == 4;
	const bool needsBlend = alphaMode == 1 || additive;
	const bool needsTest = alphaMode == 1 || alphaMode == 2 || additive;
	const float alphaCutoff = alphaMode == 2 ? std::abs( drawInfo.blend.alphaCutoff ) : 0.0001f;

	if ( needsTest ) {
		if ( !::shadowState.alphaTestEnabled ) {
			GL_ERROR_CHECK(glEnable(GL_ALPHA_TEST));
			::shadowState.alphaTestEnabled = true;
		}
		if ( ::shadowState.alphaCutoff != alphaCutoff ) {
			GL_ERROR_CHECK(glAlphaFunc(GL_GREATER, alphaCutoff));
			::shadowState.alphaCutoff = alphaCutoff;
		}
	} else if ( ::shadowState.alphaTestEnabled ) {
		GL_ERROR_CHECK(glDisable(GL_ALPHA_TEST));
		::shadowState.alphaTestEnabled = false;
	}

	if ( needsBlend ) {
		if ( !::shadowState.blendEnabled ) {
			GL_ERROR_CHECK(glEnable(GL_BLEND));
			::shadowState.blendEnabled = true;
		}
		GL_ERROR_CHECK(glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA));
	} else if ( ::shadowState.blendEnabled ) {
		GL_ERROR_CHECK(glDisable(GL_BLEND));
		::shadowState.blendEnabled = false;
	}

	if ( ::shadowState.fogEnabled && (int) additive != ::shadowState.fogBlack ) {
		const pod::Vector4f black = { 0, 0, 0, 1 };
		GL_ERROR_CHECK(glFogfv(GL_FOG_COLOR, additive ? &black[0] : &::shadowState.fogColor[0]));
		::shadowState.fogBlack = additive;
	}

	if ( drawInfo.descriptor.cullMode != GL_NONE ) {
		if ( !::shadowState.cullEnabled ) {
			GL_ERROR_CHECK(glEnable(GL_CULL_FACE));
			::shadowState.cullEnabled = true;
		}
		if ( ::shadowState.frontFace != drawInfo.descriptor.frontFace ) {
			GL_ERROR_CHECK(glFrontFace(drawInfo.descriptor.frontFace));
			::shadowState.frontFace = drawInfo.descriptor.frontFace;
		}
		if ( ::shadowState.cullFace != drawInfo.descriptor.cullMode ) {
			GL_ERROR_CHECK(glCullFace(drawInfo.descriptor.cullMode));
			::shadowState.cullFace = drawInfo.descriptor.cullMode;
		}
	} else {
		if ( ::shadowState.cullEnabled ) {
			GL_ERROR_CHECK(glDisable(GL_CULL_FACE));
			::shadowState.cullEnabled = false;
		}
	}

	if ( drawInfo.descriptor.depth.test ) {
		if ( drawInfo.descriptor.depth.min != ::shadowState.depthMin || drawInfo.descriptor.depth.max != ::shadowState.depthMax ) {
			GL_ERROR_CHECK(glDepthRange(drawInfo.descriptor.depth.min, drawInfo.descriptor.depth.max));
			::shadowState.depthMin = drawInfo.descriptor.depth.min;
			::shadowState.depthMax = drawInfo.descriptor.depth.max;
		}

		if ( drawInfo.descriptor.depth.test && drawInfo.descriptor.depth.operation != ::shadowState.depthOp ) {
			GL_ERROR_CHECK(glDepthFunc(drawInfo.descriptor.depth.operation));
			::shadowState.depthOp = drawInfo.descriptor.depth.operation;
		}
	}

	if ( drawInfo.descriptor.depth.test != ::shadowState.depthTestEnabled ) {
		if ( drawInfo.descriptor.depth.test ) {
			GL_ERROR_CHECK(glEnable(GL_DEPTH_TEST));
		} else {
			GL_ERROR_CHECK(glDisable(GL_DEPTH_TEST));
		}
		::shadowState.depthTestEnabled = drawInfo.descriptor.depth.test;
	}

	if ( drawInfo.descriptor.depth.write != ::shadowState.depthWriteEnabled ) {
		GL_ERROR_CHECK(glDepthMask(drawInfo.descriptor.depth.write ? GL_TRUE : GL_FALSE));
		::shadowState.depthWriteEnabled = drawInfo.descriptor.depth.write;
	}
	pod::Vector4f color = {1,1,1,1};
	if ( colored ) {
		color = drawInfo.color.pointer ? *drawInfo.color.pointer : live;
		color = limen::vector::clamp( color, pod::Vector4f{0,0,0,0}, pod::Vector4f{1, 1, 1, 1}  );
	}
	if ( color != ::shadowState.color ) {
		GL_ERROR_CHECK(glColor4f( color[0], color[1], color[2], color[3] ));
		::shadowState.color = color;
	}
	
	GLenum vertexType = GL_FLOAT;
	switch ( drawInfo.attributes.position.descriptor.type ) {
		case limen::renderer::enums::Type::SHORT: vertexType = GL_SHORT; break;
	#if GL_QUANTIZED_SHORT
		case limen::renderer::enums::Type::USHORT: vertexType = GL_QUANTIZED_SHORT; break;
	#else
		case limen::renderer::enums::Type::USHORT: vertexType = GL_UNSIGNED_SHORT; break;
	#endif

	#if GL_HALF_FLOAT
		case limen::renderer::enums::Type::HALF: vertexType = GL_HALF_FLOAT; break;
	#endif
	//	case limen::renderer::enums::Type::BFLOAT: vertexType = GL_HALF_FLOAT; break; // 
		case limen::renderer::enums::Type::FLOAT: vertexType = GL_FLOAT; break;
	}

	GLenum normalType = GL_FLOAT;
	switch ( drawInfo.attributes.normal.descriptor.type ) {
		case limen::renderer::enums::Type::SHORT: normalType = GL_SHORT; break;
	#if GL_QUANTIZED_SHORT
		case limen::renderer::enums::Type::USHORT: normalType = GL_QUANTIZED_SHORT; break;
	#else
		case limen::renderer::enums::Type::USHORT: normalType = GL_UNSIGNED_SHORT; break;
	#endif
	#if GL_HALF_FLOAT
		case limen::renderer::enums::Type::HALF: normalType = GL_HALF_FLOAT; break;
	#endif
	//	case limen::renderer::enums::Type::BFLOAT: normalType = GL_HALF_FLOAT; break; // 
		case limen::renderer::enums::Type::FLOAT: normalType = GL_FLOAT; break;
	}

	GLenum uvType = GL_FLOAT;
	switch ( drawInfo.attributes.uv.descriptor.type ) {
		case limen::renderer::enums::Type::SHORT: uvType = GL_SHORT; break;
	#if GL_QUANTIZED_SHORT
		case limen::renderer::enums::Type::USHORT: uvType = GL_QUANTIZED_SHORT; break;
	#else
		case limen::renderer::enums::Type::USHORT: uvType = GL_UNSIGNED_SHORT; break;
	#endif

	#if GL_HALF_FLOAT
		case limen::renderer::enums::Type::HALF: uvType = GL_HALF_FLOAT; break;
	#endif
	//	case limen::renderer::enums::Type::BFLOAT: uvType = GL_HALF_FLOAT; break; // 
		case limen::renderer::enums::Type::FLOAT: uvType = GL_FLOAT; break;
	}

	GLenum stType = GL_FLOAT;
	switch ( drawInfo.attributes.st.descriptor.type ) {
		case limen::renderer::enums::Type::SHORT: stType = GL_SHORT; break;
	#if GL_QUANTIZED_SHORT
		case limen::renderer::enums::Type::USHORT: stType = GL_QUANTIZED_SHORT; break;
	#else
		case limen::renderer::enums::Type::USHORT: stType = GL_UNSIGNED_SHORT; break;
	#endif
	#if GL_HALF_FLOAT
		case limen::renderer::enums::Type::HALF: stType = GL_HALF_FLOAT; break;
	#endif
	//	case limen::renderer::enums::Type::BFLOAT: stType = GL_HALF_FLOAT; break; // 
		case limen::renderer::enums::Type::FLOAT: stType = GL_FLOAT; break;
	}

	GLenum indicesType = GL_UNSIGNED_INT;
	switch ( drawInfo.attributes.index.stride ) {
		case sizeof(uint32_t): indicesType = GL_UNSIGNED_INT; break;
		case sizeof(uint16_t): indicesType = GL_UNSIGNED_SHORT; break;
		case sizeof(uint8_t): indicesType = GL_UNSIGNED_BYTE; break;
	}
	
	// defined in case attributes need to be filled / converted on the fly
	uint8_t* normalPtr = drawInfo.attributes.normal.pointer ? (static_cast<uint8_t*>(drawInfo.attributes.normal.pointer) + drawInfo.attributes.normal.stride * drawInfo.descriptor.inputs.vertex.first) : NULL;
	uint8_t* colorPtr = drawInfo.attributes.color.pointer ? (static_cast<uint8_t*>(drawInfo.attributes.color.pointer) + drawInfo.attributes.color.stride * drawInfo.descriptor.inputs.vertex.first) : NULL;
	uint8_t* uvPtr = drawInfo.attributes.uv.pointer ? (static_cast<uint8_t*>(drawInfo.attributes.uv.pointer) + drawInfo.attributes.uv.stride * drawInfo.descriptor.inputs.vertex.first) : NULL;
	uint8_t* stPtr = drawInfo.attributes.st.pointer ? (static_cast<uint8_t*>(drawInfo.attributes.st.pointer) + drawInfo.attributes.st.stride * drawInfo.descriptor.inputs.vertex.first) : NULL;
	uint8_t* vertexPtr = drawInfo.attributes.position.pointer ? (static_cast<uint8_t*>(drawInfo.attributes.position.pointer) + drawInfo.attributes.position.stride * drawInfo.descriptor.inputs.vertex.first) : NULL;
	uint8_t* indicesPtr = drawInfo.attributes.index.pointer ? (static_cast<uint8_t*>(drawInfo.attributes.index.pointer) + drawInfo.attributes.index.stride * drawInfo.descriptor.inputs.index.first) : NULL;

	auto vertexStride = drawInfo.attributes.position.stride;
	auto normalStride = drawInfo.attributes.normal.stride;
	auto uvStride = drawInfo.attributes.uv.stride;
	auto stStride = drawInfo.attributes.st.stride;

	STATIC_THREAD_LOCAL(limen::stl::vector<float>, vertexBufferRemap);
	STATIC_THREAD_LOCAL(limen::stl::vector<float>, normalBufferRemap);
	STATIC_THREAD_LOCAL(limen::stl::vector<float>, uvBufferRemap);
	STATIC_THREAD_LOCAL(limen::stl::vector<float>, stBufferRemap);

	// my copy of GLdc is already patched to handle these without needing a preprocessed buffer (not a quantized attribute's scale and offset)
	auto remapped = []( const limen::renderer::AttributeDescriptor& descriptor, GLenum type ) {
		const bool encoded = descriptor.quantized() || descriptor.encoding != limen::renderer::AttributeDescriptor::Encoding::PLAIN;
	#if LIMEN_ENV_DREAMCAST
		return encoded;
	#else
		return type != GL_FLOAT || encoded;
	#endif
	};
	if ( vertexPtr && remapped( drawInfo.attributes.position.descriptor, vertexType ) ) ::remapAttribute( vertexPtr, vertexStride, vertexType, vertexBufferRemap, drawInfo.attributes.position.descriptor, drawInfo.descriptor.inputs.vertex.count );
	if ( normalPtr && remapped( drawInfo.attributes.normal.descriptor, normalType ) ) ::remapAttribute( normalPtr, normalStride, normalType, normalBufferRemap, drawInfo.attributes.normal.descriptor, drawInfo.descriptor.inputs.vertex.count );
	if ( uvPtr && remapped( drawInfo.attributes.uv.descriptor, uvType ) ) ::remapAttribute( uvPtr, uvStride, uvType, uvBufferRemap, drawInfo.attributes.uv.descriptor, drawInfo.descriptor.inputs.vertex.count );
	if ( stPtr && remapped( drawInfo.attributes.st.descriptor, stType ) ) ::remapAttribute( stPtr, stStride, stType, stBufferRemap, drawInfo.attributes.st.descriptor, drawInfo.descriptor.inputs.vertex.count );

	if ( drawInfo.attributes.normal.pointer ) {
		if ( !::shadowState.normalArrayEnabled ) {
			GL_ERROR_CHECK(glEnableClientState(GL_NORMAL_ARRAY));
			::shadowState.normalArrayEnabled = true;
		}
		GL_ERROR_CHECK(glNormalPointer(normalType, normalStride, normalPtr));
	} else if ( ::shadowState.normalArrayEnabled ) {
		GL_ERROR_CHECK(glDisableClientState(GL_NORMAL_ARRAY));
		::shadowState.normalArrayEnabled = false;
	}

	if ( drawInfo.attributes.color.pointer && !colored ) {
		if ( !::shadowState.colorArrayEnabled ) {
			GL_ERROR_CHECK(glEnableClientState(GL_COLOR_ARRAY));
			::shadowState.colorArrayEnabled = true;
		}
		GLenum colorType = GL_FLOAT;
		if ( drawInfo.attributes.color.descriptor.type == limen::renderer::enums::Type::UBYTE || drawInfo.attributes.color.descriptor.size == sizeof(uint8_t)) {
			colorType = GL_UNSIGNED_BYTE;
		}
		GL_ERROR_CHECK(glColorPointer(drawInfo.attributes.color.descriptor.components, colorType, drawInfo.attributes.color.stride, colorPtr));
	} else if ( ::shadowState.colorArrayEnabled ) {
		GL_ERROR_CHECK(glDisableClientState(GL_COLOR_ARRAY));
		::shadowState.colorArrayEnabled = false;
	}

	// a lightmap with no texture under it (a material of a colour only) is the first unit's, by its st, modulating the colour
	const bool lightmapOnly = !drawInfo.textures.primary.image && drawInfo.textures.secondary.image && drawInfo.attributes.st.pointer;
	const auto& texture0 = lightmapOnly ? drawInfo.textures.secondary : drawInfo.textures.primary;
	if ( texture0.image && ( lightmapOnly || drawInfo.attributes.uv.pointer ) ) {
		GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE0));
		GL_ERROR_CHECK(glActiveTexture(GL_TEXTURE0));

		if ( !::shadowState.tex0Enabled || ::shadowState.tex0Target != texture0.viewType ) {
			if ( ::shadowState.tex0Enabled ) {
				GL_ERROR_CHECK(glDisable(::shadowState.tex0Target));
			}
			GL_ERROR_CHECK(glEnable(texture0.viewType));
			::shadowState.tex0Enabled = true;
			::shadowState.tex0Target = texture0.viewType;
		}

		if ( !::shadowState.texCoord0ArrayEnabled ) {
			GL_ERROR_CHECK(glEnableClientState(GL_TEXTURE_COORD_ARRAY));
			::shadowState.texCoord0ArrayEnabled = true;
		}
		if ( ::shadowState.boundTexture0 != texture0.image ) {
			GL_ERROR_CHECK(glBindTexture(texture0.viewType, texture0.image));
			::shadowState.boundTexture0 = texture0.image;
		}

		GLenum texEnv = (lightmapOnly || drawInfo.attributes.color.pointer || colored) ? GL_MODULATE : GL_REPLACE;
		if ( lightmapOnly ) { GL_ERROR_CHECK(glTexCoordPointer(2, stType, stStride, stPtr)); }
		else { GL_ERROR_CHECK(glTexCoordPointer(2, uvType, uvStride, uvPtr)); }
		GL_ERROR_CHECK(glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, texEnv));
	} else {
		if ( ::shadowState.tex0Enabled ) {
			GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE0));
			GL_ERROR_CHECK(glActiveTexture(GL_TEXTURE0));
			GL_ERROR_CHECK(glDisable(::shadowState.tex0Target));
			::shadowState.tex0Enabled = false;
		}
		if ( ::shadowState.texCoord0ArrayEnabled ) {
			GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE0));
			GL_ERROR_CHECK(glDisableClientState(GL_TEXTURE_COORD_ARRAY));
			::shadowState.texCoord0ArrayEnabled = false;
		}
	}

	if ( drawInfo.textures.primary.image && drawInfo.textures.secondary.image && drawInfo.attributes.st.pointer ) {
		GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE1));
		GL_ERROR_CHECK(glActiveTexture(GL_TEXTURE1));

		if ( !::shadowState.tex1Enabled || ::shadowState.tex1Target != drawInfo.textures.secondary.viewType ) {
			if ( ::shadowState.tex1Enabled ) {
				GL_ERROR_CHECK(glDisable(::shadowState.tex1Target));
			}
			GL_ERROR_CHECK(glEnable(drawInfo.textures.secondary.viewType));
			::shadowState.tex1Enabled = true;
			::shadowState.tex1Target = drawInfo.textures.secondary.viewType;
		}

		if ( !::shadowState.texCoord1ArrayEnabled ) {
			GL_ERROR_CHECK(glEnableClientState(GL_TEXTURE_COORD_ARRAY));
			::shadowState.texCoord1ArrayEnabled = true;
		}
		if ( ::shadowState.boundTexture1 != drawInfo.textures.secondary.image ) {
			GL_ERROR_CHECK(glBindTexture(drawInfo.textures.secondary.viewType, drawInfo.textures.secondary.image));
			::shadowState.boundTexture1 = drawInfo.textures.secondary.image;
		}

		GL_ERROR_CHECK(glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, drawInfo.textures.over ? GL_DECAL : GL_MODULATE));
		// (one laid over: none of it past its edges, an iris on its eyeball's sides)
		if ( drawInfo.textures.over ) {
			GL_ERROR_CHECK(glTexParameteri(drawInfo.textures.secondary.viewType, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE));
			GL_ERROR_CHECK(glTexParameteri(drawInfo.textures.secondary.viewType, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE));
		}
		GL_ERROR_CHECK(glTexCoordPointer(2, stType, stStride, stPtr));
	} else {
		if ( ::shadowState.tex1Enabled ) {
			GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE1));
			GL_ERROR_CHECK(glActiveTexture(GL_TEXTURE1));
			GL_ERROR_CHECK(glDisable(::shadowState.tex1Target));
			::shadowState.tex1Enabled = false;
		}
		if ( ::shadowState.texCoord1ArrayEnabled ) {
			GL_ERROR_CHECK(glClientActiveTexture(GL_TEXTURE1));
			GL_ERROR_CHECK(glDisableClientState(GL_TEXTURE_COORD_ARRAY));
			::shadowState.texCoord1ArrayEnabled = false;
		}
	}

	{
		GL_ERROR_CHECK(glEnableClientState(GL_VERTEX_ARRAY));
		GL_ERROR_CHECK(glVertexPointer(3, vertexType, vertexStride, vertexPtr));
	}

	GLenum mode = GL_TRIANGLES;
	float lineWidth = 1.0f;
	
	if ( drawInfo.descriptor.fill == ext::opengl::enums::PolygonMode::LINE ) {
		mode = GL_LINES;
		lineWidth = drawInfo.descriptor.lineWidth;
	}

	if ( ::shadowState.lineWidth != lineWidth ) {
		GL_ERROR_CHECK(glLineWidth(lineWidth));
		::shadowState.lineWidth = lineWidth;
	}

	if ( drawInfo.descriptor.inputs.index.count ) {
		GL_ERROR_CHECK(glDrawElements(mode, drawInfo.descriptor.inputs.index.count, indicesType, indicesPtr));
	} else {
		GL_ERROR_CHECK(glDrawArrays(mode, drawInfo.descriptor.inputs.vertex.first, drawInfo.descriptor.inputs.vertex.count));
	}

	GL_ERROR_CHECK(glDisableClientState(GL_VERTEX_ARRAY));
}
#endif