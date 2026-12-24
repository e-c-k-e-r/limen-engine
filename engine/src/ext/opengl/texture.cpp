#if LIMEN_USE_OPENGL

#include <limen/ext/opengl/texture.h>
#include <limen/ext/opengl/initializers.h>
#include <limen/utils/image/image.h>
#include <limen/ext/opengl/opengl.h>

#include <cmath>
#include <algorithm>

ext::opengl::Texture2D ext::opengl::Texture2D::empty;

#if LIMEN_USE_OPENGL_GLDC
namespace {
	// GLdc's own enum for a PVR layout (a .dtex's), 0 for any other format
	GLenum nativeOf( ext::opengl::enums::Format::type_t format ) {
		namespace Format = ext::opengl::enums::Format;
		switch ( format ) {
			case Format::PVR_ARGB1555_TWID: return GL_ARGB1555_TWID_KOS;
			case Format::PVR_RGB565_TWID: return GL_RGB565_TWID_KOS;
			case Format::PVR_ARGB4444_TWID: return GL_ARGB4444_TWID_KOS;
			case Format::PVR_ARGB1555_VQ_TWID: return GL_COMPRESSED_ARGB_1555_VQ_TWID_KOS;
			case Format::PVR_RGB565_VQ_TWID: return GL_COMPRESSED_RGB_565_VQ_TWID_KOS;
			case Format::PVR_ARGB4444_VQ_TWID: return GL_COMPRESSED_ARGB_4444_VQ_TWID_KOS;
			case Format::PVR_ARGB1555_VQ_MIPMAP_TWID: return GL_COMPRESSED_ARGB_1555_VQ_MIPMAP_TWID_KOS;
			case Format::PVR_RGB565_VQ_MIPMAP_TWID: return GL_COMPRESSED_RGB_565_VQ_MIPMAP_TWID_KOS;
			case Format::PVR_ARGB4444_VQ_MIPMAP_TWID: return GL_COMPRESSED_ARGB_4444_VQ_MIPMAP_TWID_KOS;
			case Format::PVR_ARGB1555_VQ: return GL_COMPRESSED_ARGB_1555_VQ_KOS;
			case Format::PVR_RGB565_VQ: return GL_COMPRESSED_RGB_565_VQ_KOS;
			case Format::PVR_ARGB4444_VQ: return GL_COMPRESSED_ARGB_4444_VQ_KOS;
			case Format::PVR_ARGB1555_VQ_MIPMAP: return GL_COMPRESSED_ARGB_1555_VQ_MIPMAP_KOS;
			case Format::PVR_RGB565_VQ_MIPMAP: return GL_COMPRESSED_RGB_565_VQ_MIPMAP_KOS;
			case Format::PVR_ARGB4444_VQ_MIPMAP: return GL_COMPRESSED_ARGB_4444_VQ_MIPMAP_KOS;
		}
		return 0;
	}
}
#endif

void ext::opengl::Sampler::initialize( Device& device ) {
}
void ext::opengl::Sampler::destroy() {
}

void ext::opengl::Texture::initialize( Device& device, size_t width, size_t height, size_t depth, size_t layers ) {
	this->device = &device;
	this->width = width;
	this->height = height;
	this->depth = depth;
	this->layers = layers;
	// implicitly set type
	if ( width > 1 && height > 1 && depth > 1 ) {
		this->type = enums::Image::TYPE_3D;
	} else if ( (width == 1 && height > 1 && depth > 1) || (width > 1 && height == 1 && depth > 1) || (width > 1 && height > 1 && depth == 1) ) {
		this->type = enums::Image::TYPE_2D;
	} else if ( (width > 1 && height == 1 && depth == 1) || (width == 1 && height > 1 && depth == 1) || (width == 1 && height == 1 && depth > 1) ) {
		this->type = enums::Image::TYPE_1D;
	}
	if ( layers > 1 ) {
		if ( viewType == enums::Image::VIEW_TYPE_1D ) viewType = enums::Image::VIEW_TYPE_1D_ARRAY;
		if ( viewType == enums::Image::VIEW_TYPE_2D ) viewType = enums::Image::VIEW_TYPE_2D_ARRAY;
		if ( viewType == enums::Image::VIEW_TYPE_CUBE ) viewType = enums::Image::VIEW_TYPE_CUBE_ARRAY;
	}
	// de-alias
	if ( this->aliased ) {
		this->aliased = false;
		this->image = 0;
	}
}
void ext::opengl::Texture::initialize( Device& device, enums::Image::viewType_t viewType, size_t width, size_t height, size_t depth, size_t layers ) {
	this->initialize( device, width, height, depth, layers );
	this->viewType = viewType;
	switch ( viewType ) {
		case enums::Image::VIEW_TYPE_1D:
		case enums::Image::VIEW_TYPE_1D_ARRAY:
			type = enums::Image::TYPE_1D;
		break;
		case enums::Image::VIEW_TYPE_2D:
		case enums::Image::VIEW_TYPE_CUBE:
		case enums::Image::VIEW_TYPE_2D_ARRAY:
		case enums::Image::VIEW_TYPE_CUBE_ARRAY: 
			type = enums::Image::TYPE_2D;
		break;
		case enums::Image::VIEW_TYPE_3D:
			type = enums::Image::TYPE_3D;
		break;
	}
}
void ext::opengl::Texture::updateDescriptors() {
	descriptor.image = image;
	descriptor.viewType = viewType;
	descriptor.format = format;
	descriptor.width = width;
	descriptor.height = height;
	descriptor.depth = depth;
	descriptor.layers = layers;
}
bool ext::opengl::Texture::generated() const {
	return image != GL_NULL_HANDLE;
}
void ext::opengl::Texture::destroy( bool defer ) {
//	if ( !device ) return;
	if ( aliased ) return;

	if ( generated() ) {
		GL_MUTEX_LOCK();
		GL_ERROR_CHECK(glDeleteTextures(1, &image));
		GL_MUTEX_UNLOCK();
	}
	image = GL_NULL_HANDLE;
}
void ext::opengl::Texture::loadFromFile(
	const limen::stl::string& filename, 
	enums::Format::type_t format
) {
	return loadFromFile( filename, ext::opengl::device, format );
}
void ext::opengl::Texture::loadFromImage(
	const pod::Image& image,
	enums::Format::type_t format
) {
	return loadFromImage( image, ext::opengl::device, format );
}
void ext::opengl::Texture::loadFromFile(
	const limen::stl::string& filename, 
	Device& device,
	enums::Format::type_t format
) {
	pod::Image image;
	limen::image::open( image, filename );
	return loadFromImage( image, device, format );
}
void ext::opengl::Texture::loadFromImage(
	const pod::Image& image,
	Device& device,
	enums::Format::type_t format
) {
	switch ( format ) {
		case enums::Format::R8_SRGB:
		case enums::Format::R8G8_SRGB:
		case enums::Format::R8G8B8_SRGB:
		case enums::Format::R8G8B8A8_SRGB:
			srgb = true;
		break;
	}

	// half floats (an HDR image: a Source map's cube maps) as bytes, held to 0-1
	if ( ( image.format == 0 || image.format == limen::renderer::enums::Format::R16G16B16A16_SFLOAT ) && image.channels == 4 && image.bpp == 64 && image.pixels.size() >= (size_t) image.size.x * image.size.y * 8 ) {
		pod::Image bytes;
		pod::Image::container_t out( (size_t) image.size.x * image.size.y * 4 );
		const uint16_t* half = (const uint16_t*) image.pixels.data();
		for ( size_t i = 0; i < out.size(); ++i ) {
			const uint32_t exponent = ( half[i] >> 10 ) & 0x1F, mantissa = half[i] & 0x3FF, sign = half[i] >> 15;
			const float value = sign || exponent == 0 ? 0.0f : exponent == 31 ? 1.0f : std::ldexp( 1.0f + float( mantissa ) / 1024.0f, int( exponent ) - 15 );
			out[i] = (uint8_t) ( std::min( value, 1.0f ) * 255.0f + 0.5f );
		}
		limen::image::load( bytes, out, image.size, 8, 4 );
		bytes.filename = image.filename;
		return loadFromImage( bytes, device, format );
	}
#if LIMEN_USE_OPENGL_GLDC
	internalFormat = ::nativeOf( image.format );
#endif
	// an image of a layout GL takes no format of (an HDR one's floats): a 1x1 in its place, said
	bool unsupported = false;
	if ( image.format == 0 ) {
		switch ( image.channels ) {
			// R
			case 1:
				switch ( image.bpp ) {
					case 8:
						format = srgb ? enums::Format::R8_SRGB : enums::Format::R8_UNORM;
					break;
					default:
					unsupported = true;
					break;
				}
			break;
			// RB
			case 2:
				switch ( image.bpp ) {
					case 16:
						format = srgb ? enums::Format::R8G8_SRGB : enums::Format::R8G8_UNORM;
					break;
					default:
					unsupported = true;
					break;
				}
			break;
			// RGB
			case 3:
				switch ( image.bpp ) {
					case 24:
						format = srgb ? enums::Format::R8G8B8_SRGB : enums::Format::R8G8B8_UNORM;
					break;
					default:
					unsupported = true;
					break;
				}
			break;
			// RGBA
			case 4:
				switch ( image.bpp ) {
					case 16:
						format = enums::Format::R4G4B4A4_UNORM_PACK16;
					break;
					case 32:
						format = srgb ? enums::Format::R8G8B8A8_SRGB : enums::Format::R8G8B8A8_UNORM;
					break;
					default:
					unsupported = true;
					break;
				}
			break;
			default:
			unsupported = true;
			break;
		}
	}

	if ( unsupported ) {
		LIMEN_MSG_ERROR( "OpenGL: {}: an image of {} channels at {} bits a pixel has no format: a 1x1 in its place", image.filename, image.channels, image.bpp );
		static const uint8_t placeholder[4] = { 255, 0, 255, 255 };
		this->fromBuffers( (void*) placeholder, sizeof( placeholder ), enums::Format::R8G8B8A8_UNORM, 1, 1, 1, 1, device );
		return;
	}
	this->fromBuffers( 
		(void*) image.pixels.data(),
		image.pixels.size(),
		format,
		image.size.x,
		image.size.y,
		1,
		1,
		device
	);
}

void ext::opengl::Texture::fromBuffers(
	void* buffer,
	size_t bufferSize,
	enums::Format::type_t format,
	uint32_t texWidth,
	uint32_t texHeight,
	uint32_t texDepth,
	uint32_t layers
) {
	return this->fromBuffers( buffer, bufferSize, format, texWidth, texHeight, texDepth, layers, ext::opengl::device );
}


void ext::opengl::Texture::fromBuffers(
	void* data,
	size_t bufferSize,
	enums::Format::type_t format,
	uint32_t texWidth,
	uint32_t texHeight,
	uint32_t texDepth,
	uint32_t layers,
	Device& device
) {
	this->initialize(device, viewType, texWidth, texHeight, texDepth, layers);
	this->format = format;

	this->mips = 1;

	if ( this->mips > 1 ) {
		switch ( sampler.descriptor.filter.min ) {
			case GL_LINEAR: sampler.descriptor.filter.min = GL_LINEAR_MIPMAP_LINEAR; break;
			case GL_NEAREST: sampler.descriptor.filter.min = GL_NEAREST_MIPMAP_NEAREST; break;
		}
	}

	// Create sampler
	sampler.descriptor.mip.min = 0;
	sampler.descriptor.mip.max = static_cast<float>(this->mips);
	sampler.initialize( device );
	
	device.activateContext();
	GL_MUTEX_LOCK();
	GL_ERROR_CHECK(glGenTextures(1, &image));
#if LIMEN_USE_OPENGL_FIXED_FUNCTION
	// fixed function has 2D textures only (the other view types are no GL targets): a cube (an envmap) is named, so it reads as created, and never filled
	if ( viewType != enums::Image::VIEW_TYPE_2D ) {
		GL_MUTEX_UNLOCK();
		this->updateDescriptors();
		return;
	}
#endif
	GL_ERROR_CHECK(glBindTexture(viewType, image));
	GL_ERROR_CHECK(glTexParameteri(viewType, GL_TEXTURE_MIN_FILTER, sampler.descriptor.filter.min));
	GL_ERROR_CHECK(glTexParameteri(viewType, GL_TEXTURE_MAG_FILTER, sampler.descriptor.filter.mag));
	GL_ERROR_CHECK(glBindTexture(viewType, 0));
	GL_MUTEX_UNLOCK();
	
	if ( data ) {
		this->update( data, bufferSize, 0 );
	}
	this->updateDescriptors();
}

void ext::opengl::Texture::asRenderTarget( Device& device, uint32_t width, uint32_t height, enums::Format::type_t format ) {
}
ext::opengl::Texture ext::opengl::Texture::alias() const {
	ext::opengl::Texture texture;
	texture.aliasTexture(*this);
	return texture;
}
void ext::opengl::Texture::aliasTexture( const Texture& texture ) {
	aliased = true;
	image = texture.image;
	type = texture.type;
	viewType = texture.viewType;
	format = texture.format;
	sampler = texture.sampler;
	width = texture.width;
	height = texture.height;
	depth = texture.depth;
	layers = texture.layers;
	
	this->updateDescriptors();
}
void ext::opengl::Texture::aliasAttachment( const RenderTarget::Attachment& attachment, bool createSampler ) {
}

void ext::opengl::Texture::update( pod::Image& image, uint32_t layer ) {
	return this->update( (void*) image.pixels.data(), image.pixels.size(), layer );
}
void ext::opengl::Texture::update( void* data, size_t bufferSize, uint32_t layer ) {
#if LIMEN_USE_OPENGL_FIXED_FUNCTION
	if ( viewType != enums::Image::VIEW_TYPE_2D ) return;
#endif
#if LIMEN_ENV_DREAMCAST || LIMEN_USE_OPENGL_GLDC
	if ( internalFormat > 0 ) {
		bool compressed = false;
		switch ( internalFormat ) {
			case GL_COMPRESSED_RGB_565_VQ_MIPMAP_TWID_KOS:
			case GL_COMPRESSED_RGB_565_VQ_TWID_KOS:
			case GL_COMPRESSED_ARGB_1555_VQ_MIPMAP_TWID_KOS:
			case GL_COMPRESSED_ARGB_1555_VQ_TWID_KOS:
			case GL_COMPRESSED_ARGB_4444_VQ_MIPMAP_TWID_KOS:
			case GL_COMPRESSED_ARGB_4444_VQ_TWID_KOS:
			case GL_COMPRESSED_RGB_565_VQ_MIPMAP_KOS:
			case GL_COMPRESSED_RGB_565_VQ_KOS:
			case GL_COMPRESSED_ARGB_1555_VQ_MIPMAP_KOS:
			case GL_COMPRESSED_ARGB_1555_VQ_KOS:
			case GL_COMPRESSED_ARGB_4444_VQ_MIPMAP_KOS:
			case GL_COMPRESSED_ARGB_4444_VQ_KOS:
				compressed = true;
			break;
		}
	GL_MUTEX_LOCK();
		GL_ERROR_CHECK(glBindTexture(viewType, image));
		if ( compressed ) {
			GL_ERROR_CHECK(glCompressedTexImage2DARB( viewType, 0, internalFormat, width, height, 0, bufferSize, data));
		} else {
			GLenum format = GL_RGBA;
			GLenum type = GL_UNSIGNED_BYTE;
			switch ( internalFormat ) {
				case GL_ARGB1555_TWID_KOS: {
					format = GL_BGRA;
					type   = GL_UNSIGNED_SHORT_1_5_5_5_REV_TWID_KOS;
				} break;
				case GL_RGB565_TWID_KOS: {
					format = GL_RGB;
					type   = GL_UNSIGNED_SHORT_5_6_5_TWID_KOS;
				} break;
				case GL_ARGB4444_TWID_KOS: {
					format = GL_BGRA;
					type   = GL_UNSIGNED_SHORT_4_4_4_4_REV_TWID_KOS;
				} break;
			}

			GL_ERROR_CHECK(glTexImage2D( viewType, 0, internalFormat, width, height, 0, format, type, data));
		}
		if ( this->mips > 1 ) GL_ERROR_CHECK(glGenerateMipmap(GL_TEXTURE_2D));
		GL_ERROR_CHECK(glBindTexture(viewType, 0));
	GL_MUTEX_UNLOCK();
		return;
	}
#endif
	GLenum format = GL_RGBA;
	GLenum type = GL_UNSIGNED_BYTE;
	GLenum internalFormat = GL_RGBA8;
	switch ( this->format ) {
		case enums::Format::R8_UNORM:
		case enums::Format::R8_SRGB:
			format = GL_LUMINANCE;
		#if LIMEN_ENV_DREAMCAST
			internalFormat = format;
		#else
			internalFormat = GL_R8;
		#endif
		break;
		case enums::Format::R8G8_UNORM:
		case enums::Format::R8G8_SRGB:
			format = GL_LUMINANCE_ALPHA;
		#if LIMEN_ENV_DREAMCAST
			internalFormat = format;
		#else
			internalFormat = GL_RG8;
		#endif
		break;
		case enums::Format::R8G8B8_UNORM:
		case enums::Format::R8G8B8_SRGB:
			format = GL_RGB;
			internalFormat = GL_RGB8;
		break;
		case enums::Format::R4G4B4A4_UNORM_PACK16:
	//	case enums::Format::R4G4B4A4_UNORM_PSRGB:
			format = GL_RGBA;
			type = GL_UNSIGNED_SHORT_4_4_4_4;
		break;
		case enums::Format::R8G8B8A8_UNORM:
		case enums::Format::R8G8B8A8_SRGB:
			format = GL_RGBA;
			internalFormat = GL_RGBA8;
		break;

			// to-do: convert
		case enums::Format::R8G8B8A8_RGBE:
			format = GL_RGBA;
			internalFormat = GL_RGBA;
		break;
	}
	GL_MUTEX_LOCK();
	GL_ERROR_CHECK(glBindTexture(viewType, image));
	switch ( viewType ) {
		case enums::Image::VIEW_TYPE_2D: { GL_ERROR_CHECK(glTexImage2D(viewType, 0, internalFormat, width, height, 0, format, type, data)); } break;
	#if !LIMEN_USE_OPENGL_FIXED_FUNCTION
		case enums::Image::VIEW_TYPE_3D: { GL_ERROR_CHECK(glTexImage3D(viewType, 0, internalFormat, width, height, depth, 0, format, type, data)); } break;
	#endif
	}
	if ( this->mips > 1 ) GL_ERROR_CHECK(glGenerateMipmap(GL_TEXTURE_2D));
	GL_ERROR_CHECK(glBindTexture(viewType, 0));
	GL_MUTEX_UNLOCK();
}

void ext::opengl::Texture::generateMipmaps( uint32_t layer ) {
}

ext::opengl::Texture2D::Texture2D() {
	type = enums::Image::TYPE_2D;
	viewType = enums::Image::VIEW_TYPE_2D;
}
ext::opengl::Texture3D::Texture3D() {
	type = enums::Image::TYPE_3D;
	viewType = enums::Image::VIEW_TYPE_3D;
}
ext::opengl::TextureCube::TextureCube() {
	type = enums::Image::TYPE_2D;
	viewType = enums::Image::VIEW_TYPE_CUBE;
}

ext::opengl::Texture2D ext::opengl::Texture2D::alias() const {
	ext::opengl::Texture2D texture;
	texture.aliasTexture(*this);
	return texture;
}
ext::opengl::Texture3D ext::opengl::Texture3D::alias() const {
	ext::opengl::Texture3D texture;
	texture.aliasTexture(*this);
	return texture;
}
ext::opengl::TextureCube ext::opengl::TextureCube::alias() const {
	ext::opengl::TextureCube texture;
	texture.aliasTexture(*this);
	return texture;
}

#endif