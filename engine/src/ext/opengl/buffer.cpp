#if LIMEN_USE_OPENGL

#define VMA_IMPLEMENTATION

#include <limen/ext/opengl/buffer.h>
#include <limen/ext/opengl/opengl.h>
#include <limen/ext/opengl/device.h>
#include <limen/utils/memory/memcpy.h>

ext::opengl::Buffer ext::opengl::Buffer::alias() const {
	ext::opengl::Buffer buffer;
	buffer.aliasBuffer(*this);
	return buffer;
}
void ext::opengl::Buffer::aliasBuffer( const ext::opengl::Buffer& buffer ) {
	this->aliased = true;
	this->device = NULL;
	this->buffer = buffer.buffer;
	this->descriptor = buffer.descriptor;
	this->size = buffer.size;
	this->alignment = buffer.alignment;
	this->usage = buffer.usage;
	this->allocationInfo = buffer.allocationInfo;
}

void* ext::opengl::Buffer::map( GLsizeiptr size, GLsizeiptr offset ) {
	return NULL;
}
void ext::opengl::Buffer::unmap() {
}
void* ext::opengl::Buffer::map( GLsizeiptr size, GLsizeiptr offset ) const {
	return NULL;
}
void ext::opengl::Buffer::unmap() const {
}

bool ext::opengl::Buffer::bind( GLsizeiptr offset ) {
	return false;
}

void ext::opengl::Buffer::setupDescriptor( GLsizeiptr size, GLsizeiptr offset ) {
	descriptor.buffer = buffer;
	descriptor.offset = offset;
	descriptor.range = size;
}
void ext::opengl::Buffer::initialize( const void* data, GLsizeiptr length, GLenum usage, bool alias ) {
	this->allocate( Buffer::CreateInfo{ 
		.flags = 0,
		.size = length,
		.usage = usage,
		.aliased = alias,
	} );
	if ( !alias ) this->update( data, length );
}
bool ext::opengl::Buffer::update( const void* data, GLsizeiptr length ) const {
	if ( !buffer || !data ) return false;
	if ( length > allocationInfo.size ) {
		LIMEN_MSG_WARNING("Buffer update of {} exceeds buffer size of {}", length, allocationInfo.size);

		auto savedUsage = usage;
		Buffer& self = const_cast<Buffer&>(*this);
		self.destroy(true);
		self.initialize(data, length, savedUsage);

		return true;
	}
#if !LIMEN_USE_OPENGL_FIXED_FUNCTION
// GPU-bound buffer
	GLenum usage;
	if ( usage & enums::Buffer::STREAM ) {
		if ( usage & enums::Buffer::DRAW ) usage = GL_STREAM_DRAW;
		if ( usage & enums::Buffer::READ ) usage = GL_STREAM_READ;
		if ( usage & enums::Buffer::COPY ) usage = GL_STREAM_COPY;
	}
	if ( usage & enums::Buffer::STATIC ) {
		if ( usage & enums::Buffer::DRAW ) usage = GL_STATIC_DRAW;
		if ( usage & enums::Buffer::READ ) usage = GL_STATIC_READ;
		if ( usage & enums::Buffer::COPY ) usage = GL_STATIC_COPY;
	}
	if ( usage & enums::Buffer::DYNAMIC ) {
		if ( usage & enums::Buffer::DRAW ) usage = GL_DYNAMIC_DRAW;
		if ( usage & enums::Buffer::READ ) usage = GL_DYNAMIC_READ;
		if ( usage & enums::Buffer::COPY ) usage = GL_DYNAMIC_COPY;
	}
	GL_ERROR_CHECK(glBindBuffer(GL_COPY_WRITE_BUFFER, buffer));
	GL_ERROR_CHECK(glBufferData(GL_COPY_WRITE_BUFFER, length, data, usage));
	GL_ERROR_CHECK(glBindBuffer(GL_COPY_WRITE_BUFFER, 0));
#else
// CPU-bound buffer
	void* pointer = device->getBuffer( buffer );
	if ( pointer && pointer != data ) limen::stl::memcpy( pointer, data, length );
#endif
	return false;
}

bool ext::opengl::Buffer::updateRanges( const void* data, GLsizeiptr length, const limen::stl::vector<std::pair<size_t, size_t>>& spans ) const {
#if LIMEN_USE_OPENGL_FIXED_FUNCTION
	if ( buffer && data && length <= allocationInfo.size ) {
		void* pointer = device->getBuffer( buffer );
		if ( pointer && pointer != data ) {
			for ( const auto& [ offset, size ] : spans ) {
				if ( offset >= static_cast<size_t>( length ) ) continue;
				limen::stl::memcpy( static_cast<char*>( pointer ) + offset, static_cast<const char*>( data ) + offset, std::min<size_t>( size, length - offset ) );
			}
		}
		return false;
	}
#endif
	// a GPU buffer is reallocated with all of it: its store is as large as the last data, not the allocation
	return update( data, length );
}

bool ext::opengl::Buffer::flush( GLsizeiptr size, GLsizeiptr offset ) {
	return 0;
}
bool ext::opengl::Buffer::invalidate( GLsizeiptr size, GLsizeiptr offset ) {
	return 0;
}

void ext::opengl::Buffer::allocate( const CreateInfo& bufferCreateInfo ) {
	this->destroy();
	if ( !device ) device = &ext::opengl::device;

	this->buffer = device->createBuffer( bufferCreateInfo.usage, bufferCreateInfo.size, NULL, bufferCreateInfo.aliased );
	this->usage = bufferCreateInfo.usage;

	this->size = bufferCreateInfo.size;
	this->allocationInfo.size = bufferCreateInfo.size;
	this->allocationInfo.offset = 0;

	setupDescriptor( bufferCreateInfo.size, 0 );
}

// RAII
ext::opengl::Buffer::~Buffer() {
//	this->destroy();
}
void ext::opengl::Buffer::initialize( Device& device ) {
	this->device = &device;
}
void ext::opengl::Buffer::destroy( bool defer ) {
	if ( !device || aliased ) return;

	if ( defer ) {
		ext::opengl::mutex.lock();
		device->transient.buffers.emplace_back(*this);
		ext::opengl::mutex.unlock();
	} else if ( buffer ) {
		device->destroyBuffer( buffer );
	}
	device = NULL;
	buffer = NULL;
}

//
// Buffers
void ext::opengl::Buffers::initialize( Device& device ) {
	this->device = &device;
}

void ext::opengl::Buffers::destroy( bool defer ) {
	for ( auto& buffer : buffers ) buffer.destroy(defer);
	buffers.clear();
}

size_t ext::opengl::Buffers::initializeBuffer( const void* data, GLsizeiptr length, GLenum usage, bool alias ) {
	size_t index = buffers.size();
	auto& buffer = buffers.emplace_back();
	
	buffer.initialize( *device );
	buffer.initialize( data, length, usage, alias );

	return index;
}
bool ext::opengl::Buffers::updateBuffer( const void* data, GLsizeiptr length, const Buffer& buffer, bool alias ) const {
	return buffer.update( data, length );
}
#endif