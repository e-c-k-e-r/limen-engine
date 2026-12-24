#include <limen/utils/mesh/mesh.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/utils/mesh/algorithms.h>
#include <cfloat>
#include <mutex>

// Used for per-vertex colors
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_3F2F3F4F,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F4F, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F4F, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F4F, R32G32B32_SFLOAT, normal)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F4F, R32_UINT, color)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_3F2F3F4F, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
		limen::vector::normalize( limen::vector::lerp( p1.normal, p2.normal, t ) ),
		limen::vector::lerp( p1.color, p2.color, t ),
	};
})
// Used for terrain
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_3F2F3F32B,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F32B, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F32B, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F32B, R32G32B32_SFLOAT, normal)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F32B, R32_UINT, color)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_3F2F3F32B, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
		limen::vector::normalize( limen::vector::lerp( p1.normal, p2.normal, t ) ),
		t < 0.5 ? p1.color : p2.color,
		//limen::vector::lerp( p1.color, p2.color, t ),
	};
})
// Used for normal meshses
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_3F2F3F,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F, R32G32B32_SFLOAT, normal)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_3F3F3F, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
		limen::vector::normalize( limen::vector::lerp( p1.normal, p2.normal, t ) ),
	};
})
// (Typically) used for displaying textures
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_3F2F,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F, R32G32_SFLOAT, uv)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_3F2F3F1UI, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
		limen::vector::normalize( limen::vector::lerp( p1.normal, p2.normal, t ) ),
		limen::vector::lerp( p1.id, p2.id, t ),
	};
})
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_2F2F,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_2F2F, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_2F2F, R32G32_SFLOAT, uv)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_3F2F3F, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
		limen::vector::normalize( limen::vector::lerp( p1.normal, p2.normal, t ) ),
	};
})
// used for texture arrays
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_3F3F3F,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F3F3F, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F3F3F, R32G32B32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F3F3F, R32G32B32_SFLOAT, normal)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_3F2F, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
	};
})
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_3F2F3F1UI,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F1UI, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F1UI, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F1UI, R32G32B32_SFLOAT, normal)
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F2F3F1UI, R32_UINT, id)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_2F2F, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
	};
})
// Basic
LIMEN_VERTEX_DESCRIPTOR(pod::Vertex_3F,
	LIMEN_VERTEX_DESCRIPTION(pod::Vertex_3F, R32G32B32_SFLOAT, position)
)
LIMEN_VERTEX_INTERPOLATE(pod::Vertex_3F, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
	};
})

void limen::Mesh::initialize() {}
void limen::Mesh::destroy() {
	_destroy(vertex);
	_destroy(index);
	_destroy(instance);
	_destroy(indirect);

	buffers.clear();
}
limen::Mesh limen::Mesh::copy() const {
	limen::Mesh res;

	res.bind( *this );
	res.insert(*this);
	res.updateDescriptor();

	return res;
}
limen::Mesh& limen::Mesh::copy( const limen::Mesh& src ) {
	if ( src.buffers.empty() ) return *this;

	bind( src );
	insert( src );
	updateDescriptor();

	return *this;
}
limen::Mesh limen::Mesh::alias() const {
	limen::Mesh alias = *this;
	for ( auto& buf : alias.buffers ) buf.clear();
	alias.updateDescriptor();
	return alias;
}
void limen::Mesh::updateDescriptor() {
	bool needsUpdate = (buffer_state.size() != buffers.size());
	bool hasData = false;

	if ( !needsUpdate ) {
		for ( size_t i = 0; i < buffers.size(); ++i ) {
			const auto& buf = buffers[i];
			const auto size = buf.size();

			if ( size > 0 ) hasData = true;

			if ( buffer_state[i].size != size || buffer_state[i].pointer != buf.data() ) {
				needsUpdate = true;
				break;
			}
		}
	}

	if ( !needsUpdate && hasData && buffer_views.empty() ) {
		needsUpdate = true;
	}

	if ( !needsUpdate ) {
		if ( indirect.count > 0 && !buffer_views.empty() ) {
			_updateViewPointers();
		}
		return;
	}

	_updateDescriptor(vertex);
	_updateDescriptor(index);
	_updateDescriptor(instance);
	_updateDescriptor(indirect);

	_updateViews();

	buffer_state.resize(buffers.size());
	for ( size_t i = 0; i < buffers.size(); ++i ) {
		buffer_state[i].pointer = buffers[i].data();
		buffer_state[i].size = buffers[i].size();
	}
}
// what is cached of its layout dropped and rebuilt (its views keep their attributes' descriptors: a change of them is not only of where they are)
void limen::Mesh::relayout() {
	buffer_views.clear();
	buffer_state.clear();
	updateDescriptor();
}
void limen::Mesh::bind( const limen::Mesh& mesh ) {
	vertex.attributes = mesh.vertex.attributes;
	index.attributes = mesh.index.attributes;
	instance.attributes = mesh.instance.attributes;
	indirect.attributes = mesh.indirect.attributes;
	topology = mesh.topology;

	_bind();
}
void limen::Mesh::insert( const limen::Mesh& mesh ) {
	if ( vertex.attributes.empty() && index.attributes.empty() && instance.attributes.empty() && indirect.attributes.empty() ) bind( mesh );
	LIMEN_ASSERT_MSG( topology == mesh.topology, "a mesh of strips and one of triangles are not put together" );
	for ( const auto& mine : vertex.attributes ) for ( const auto& theirs : mesh.vertex.attributes ) {
		if ( mine.descriptor != theirs.descriptor ) continue;
		LIMEN_ASSERT_MSG( mine.descriptor.quantization == theirs.descriptor.quantization, "meshes quantized over other ranges are not put together" );
	}
	
	insertVertices(mesh);
	insertIndices(mesh);
//	insertInstances(mesh);
	insertIndirects(mesh);

	updateDescriptor();
}
void limen::Mesh::generateIndices() {
	// deduce type
	size_t size = sizeof(uint32_t);
	limen::renderer::enums::Type::type_t type{};
	/*if ( vertex.count <= std::numeric_limits<uint8_t>::max() ) { size = sizeof(uint8_t); type = limen::renderer::typeToEnum<uint8_t>(); }
	else*/ if ( vertex.count <= std::numeric_limits<uint16_t>::max() ) { size = sizeof(uint16_t); type = limen::renderer::typeToEnum<uint16_t>(); }
	else if ( vertex.count <= std::numeric_limits<uint32_t>::max() ) { size = sizeof(uint32_t); type = limen::renderer::typeToEnum<uint32_t>(); }

	if ( !index.attributes.empty() ) {
		_destroy( index );
	}
	_bindI( index, size, type );
	_bind();
	
	switch ( size ) {
		case 1: { limen::stl::vector<uint8_t>  indices( vertex.count ); std::iota( indices.begin(), indices.end(), 0 ); insertIndices( indices ); } break;
		case 2: { limen::stl::vector<uint16_t> indices( vertex.count ); std::iota( indices.begin(), indices.end(), 0 ); insertIndices( indices ); } break;
		case 4: { limen::stl::vector<uint32_t> indices( vertex.count ); std::iota( indices.begin(), indices.end(), 0 ); insertIndices( indices ); } break;
	}
}
limen::Mesh limen::Mesh::expand( ) {
	limen::Mesh res = copy();

	res.resizeVertices( index.count );
	res.vertex.count = index.count;

	auto& srcIndex = index.attributes.front();
	auto& dstIndex = res.index.attributes.front();

#define GET_INDEX(T) {\
	index = *(const T*) (static_cast<uint8_t*>(srcIndex.pointer) + idx * srcIndex.stride);\
	*((T*) (static_cast<uint8_t*>(dstIndex.pointer) + idx * dstIndex.stride)) = idx;\
}

	for ( size_t idx = 0; idx < index.count; ++idx ) {
		size_t index = 0;
		switch ( srcIndex.descriptor.size ) {
			case 1: GET_INDEX(uint8_t); break;
			case 2: GET_INDEX(uint16_t); break;
			case 4: GET_INDEX(uint32_t); break;
		}

		for ( size_t _ = 0; _ < vertex.attributes.size(); ++_ ) {
			auto& srcInput = vertex.attributes[_];
			auto& dstInput = res.vertex.attributes[_];

			uint8_t* srcAddr = static_cast<uint8_t*>(srcInput.pointer) + index * srcInput.stride;
			uint8_t* dstAddr = static_cast<uint8_t*>(dstInput.pointer) + idx * dstInput.stride;

			limen::stl::memcpy( dstAddr, srcAddr, srcInput.descriptor.size );
		}
	}

#undef GET_INDEX

	if ( res.indirect.count ) {
		pod::DrawCommand* drawCommands = (pod::DrawCommand*) res.getBuffer(res.indirect).data();
		for ( size_t i = 0, vertexID = 0; i < res.indirect.count; ++i ) {
			auto& drawCommand = drawCommands[i];
			drawCommand.vertexID = vertexID;
			drawCommand.vertices = drawCommand.indices;
			vertexID += drawCommand.indices;
		}
	}

	res.updateDescriptor();

	return res;
}

void limen::Mesh::interleave() {
	if ( vertex.attributes.size() <= 1 || vertex.count == 0 ) return;

	bool alreadyInterleaved = true;
	int32_t firstBuffer = vertex.attributes.front().buffer;
	for ( const auto& attr : vertex.attributes ) {
		if ( attr.buffer != firstBuffer ) {
			alreadyInterleaved = false;
			break;
		}
	}
	if ( alreadyInterleaved ) return;

	size_t interleavedStride = 0;
	for ( const auto& attr : vertex.attributes ) {
		interleavedStride += attr.descriptor.size;
	}

	buffer_t interleavedBuffer( vertex.count * interleavedStride );

	size_t currentOffset = 0;
	for ( auto& attr : vertex.attributes ) {
		const uint8_t* srcBase = buffers[attr.buffer].data() + attr.offset;
		size_t srcStride = attr.stride > 0 ? attr.stride : attr.descriptor.size;

		for ( size_t i = 0; i < vertex.count; ++i ) {
			uint8_t* dst = interleavedBuffer.data() + (i * interleavedStride) + currentOffset;
			const uint8_t* src = srcBase + (i * srcStride);
			limen::stl::memcpy( dst, src, attr.descriptor.size );
		}

		attr.offset = currentOffset;
		attr.stride = interleavedStride;
		currentOffset += attr.descriptor.size;
	}

	limen::stl::vector<int32_t> oldBuffers;
	for ( auto& attr : vertex.attributes ) {
		if ( std::find(oldBuffers.begin(), oldBuffers.end(), attr.buffer) == oldBuffers.end() ) {
			oldBuffers.emplace_back(attr.buffer);
		}
	}
	for ( int32_t bufIdx : oldBuffers ) {
		buffers[bufIdx].clear();
		buffers[bufIdx].shrink_to_fit();
	}

	int32_t newBufferIndex = buffers.size();
	buffers.emplace_back( std::move(interleavedBuffer) );

	for ( auto& attr : vertex.attributes ) {
		attr.buffer = newBufferIndex;
	}

	relayout();
}

const limen::renderer::AttributeDescriptor::Quantization* limen::renderer::AttributeDescriptor::intern( const Quantization& q ) {
	static std::mutex mutex;
	static limen::stl::unordered_map<uint64_t, limen::stl::vector<Quantization*>> kept; // by their bits (never let go: what a descriptor points at is there as long as it is)
	const uint64_t key = limen::algo::fnv1a<uint64_t>( q.offset, limen::algo::fnv1a<uint64_t>( q.scale ) );
	std::lock_guard<std::mutex> lock( mutex );
	auto& same = kept[key];
	for ( const auto* k : same ) if ( k->scale == q.scale && k->offset == q.offset ) return k;
	return same.emplace_back( new Quantization( q ) );
}
namespace {
	// an attribute's buffer set to `bytes`, its own (one it shared is left to the others), read tightly from its start
	void replaceBuffer( limen::Mesh& mesh, limen::Mesh::Attribute& attribute, limen::Mesh::buffer_t&& bytes ) {
		bool shared = false;
		for ( const auto& other : mesh.vertex.attributes ) if ( &other != &attribute && other.buffer == attribute.buffer ) shared = true;
		if ( shared ) {
			attribute.buffer = (int32_t) mesh.buffers.size();
			mesh.buffers.emplace_back();
		}
		mesh.buffers[attribute.buffer] = std::move( bytes );
		attribute.offset = 0;
		attribute.stride = attribute.descriptor.size;
	}
}
void limen::Mesh::quantize( const limen::stl::vector<limen::stl::string>& names ) {
	namespace Type = limen::renderer::enums::Type;
	namespace Format = limen::renderer::enums::Format;
	updateDescriptor();
	for ( auto& attribute : vertex.attributes ) {
		if ( std::find( names.begin(), names.end(), attribute.descriptor.name ) == names.end() ) continue;
		const auto type = attribute.descriptor.type;
		if ( attribute.descriptor.quantized() || !attribute.pointer || vertex.count == 0 ) continue;
		if ( type != Type::FLOAT && type != Type::HALF && type != Type::USHORT && type != Type::BFLOAT ) continue;
		const size_t components = std::min<size_t>( attribute.descriptor.components, 4 );
		if ( components == 0 ) continue;

		// each component's range, its middle and the step that spans it in 16 bits either side
		float lo[4] = { FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX }, hi[4] = { -FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX }, v[4] = {};
		for ( size_t i = 0; i < vertex.count; ++i ) {
			limen::mesh::read( attribute, i, v, components );
			for ( size_t c = 0; c < components; ++c ) { lo[c] = std::min( lo[c], v[c] ); hi[c] = std::max( hi[c], v[c] ); }
		}
		limen::renderer::AttributeDescriptor::Quantization q;
		q.scale = { 1, 1, 1, 1 };
		for ( size_t c = 0; c < components; ++c ) {
			if ( !limen::math::isFinite( lo[c] ) || !limen::math::isFinite( hi[c] ) ) { q.scale[c] = 1; q.offset[c] = 0; continue; }
			q.offset[c] = ( lo[c] + hi[c] ) * 0.5f;
			const float step = ( hi[c] - lo[c] ) * 0.5f / 32767.0f;
			q.scale[c] = step > 0.0f ? step : 1.0f;
		}

		buffer_t bytes( vertex.count * components * sizeof( int16_t ) );
		int16_t* out = (int16_t*) bytes.data();
		for ( size_t i = 0; i < vertex.count; ++i ) {
			limen::mesh::read( attribute, i, v, components );
			for ( size_t c = 0; c < components; ++c ) out[i * components + c] = (int16_t) std::clamp( std::round( ( v[c] - q.offset[c] ) / q.scale[c] ), -32767.0f, 32767.0f );
		}

		attribute.descriptor.type = Type::SHORT;
		attribute.descriptor.components = components;
		attribute.descriptor.size = components * sizeof( int16_t );
		attribute.descriptor.quantization = limen::renderer::AttributeDescriptor::intern( q );
		switch ( components ) {
			case 1: attribute.descriptor.format = Format::R16_SINT; break;
			case 2: attribute.descriptor.format = Format::R16G16_SINT; break;
			case 3: attribute.descriptor.format = Format::R16G16B16_SINT; break;
			default: attribute.descriptor.format = Format::R16G16B16A16_SINT; break;
		}
		::replaceBuffer( *this, attribute, std::move( bytes ) );
	}
	relayout();
}
void limen::Mesh::quantizeSkin() {
	namespace Type = limen::renderer::enums::Type;
	namespace Format = limen::renderer::enums::Format;
	updateDescriptor();
	Attribute* joints = NULL, * weights = NULL;
	for ( auto& attribute : vertex.attributes ) {
		if ( !attribute.pointer ) continue;
		if ( attribute.descriptor.name == "joints" ) joints = &attribute;
		else if ( attribute.descriptor.name == "weights" ) weights = &attribute;
	}
	if ( vertex.count == 0 ) return;
	// weights as bytes over 255, each vertex's summing to 255 (each rounded down, the units left to those with the most left over: each within a unit)
	if ( weights && weights->descriptor.type != Type::UBYTE ) {
		buffer_t bytes( vertex.count * 4 );
		for ( size_t i = 0; i < vertex.count; ++i ) {
			float w[4] = {};
			limen::mesh::read( *weights, i, w, 4 );
			float sum = 0;
			for ( auto& x : w ) { x = std::max( x, 0.0f ); sum += x; }
			uint8_t* to = bytes.data() + i * 4;
			if ( !( sum > 0.0f ) ) { to[0] = to[1] = to[2] = to[3] = 0; continue; }
			float left[4];
			int total = 0;
			for ( int k = 0; k < 4; ++k ) {
				const float exact = w[k] / sum * 255.0f;
				to[k] = (uint8_t) std::clamp( (int) std::floor( exact ), 0, 255 );
				left[k] = exact - to[k];
				total += to[k];
			}
			for ( ; total < 255; ++total ) {
				int most = 0;
				for ( int k = 1; k < 4; ++k ) if ( left[k] > left[most] ) most = k;
				++to[most];
				left[most] = -1.0f;
			}
		}
		weights->descriptor.type = Type::UBYTE;
		weights->descriptor.components = 4;
		weights->descriptor.size = 4;
		weights->descriptor.format = Format::R8G8B8A8_UNORM;
		weights->descriptor.quantization = NULL;
		::replaceBuffer( *this, *weights, std::move( bytes ) );
	}
	// joints as bytes, when none is past 255
	if ( joints && joints->descriptor.type != Type::UBYTE ) {
		buffer_t bytes( vertex.count * 4 );
		bool fits = true;
		for ( size_t i = 0; i < vertex.count && fits; ++i ) {
			uint32_t j[4] = {};
			limen::mesh::readIntegers( *joints, i, j, 4 );
			for ( int k = 0; k < 4; ++k ) {
				if ( j[k] > 255 ) { fits = false; break; }
				bytes[i * 4 + k] = (uint8_t) j[k];
			}
		}
		if ( fits ) {
			joints->descriptor.type = Type::UBYTE;
			joints->descriptor.components = 4;
			joints->descriptor.size = 4;
			joints->descriptor.format = Format::R8G8B8A8_UINT;
			joints->descriptor.quantization = NULL;
			::replaceBuffer( *this, *joints, std::move( bytes ) );
		}
	}
	relayout();
}
void limen::Mesh::octahedral( const limen::stl::string& name ) {
	namespace Type = limen::renderer::enums::Type;
	namespace Format = limen::renderer::enums::Format;
	updateDescriptor();
	for ( auto& attribute : vertex.attributes ) {
		if ( attribute.descriptor.name != name || !attribute.pointer || vertex.count == 0 ) continue;
		if ( attribute.descriptor.encoding != limen::renderer::AttributeDescriptor::Encoding::PLAIN || attribute.descriptor.components < 3 ) continue;
		buffer_t bytes( vertex.count * 2 );
		int8_t* out = (int8_t*) bytes.data();
		for ( size_t i = 0; i < vertex.count; ++i ) {
			float v[3] = {};
			limen::mesh::read( attribute, i, v, 3 );
			// onto the octahedron |x| + |y| + |z| = 1, its lower half folded over its upper
			const float l1 = std::fabs( v[0] ) + std::fabs( v[1] ) + std::fabs( v[2] );
			float x = l1 > 0.0f ? v[0] / l1 : 0.0f, y = l1 > 0.0f ? v[1] / l1 : 0.0f;
			if ( v[2] < 0.0f ) {
				const float fx = ( 1.0f - std::fabs( y ) ) * ( x >= 0.0f ? 1.0f : -1.0f ), fy = ( 1.0f - std::fabs( x ) ) * ( y >= 0.0f ? 1.0f : -1.0f );
				x = fx; y = fy;
			}
			out[i * 2 + 0] = (int8_t) std::clamp( std::round( x * 127.0f ), -127.0f, 127.0f );
			out[i * 2 + 1] = (int8_t) std::clamp( std::round( y * 127.0f ), -127.0f, 127.0f );
		}
		attribute.descriptor.type = Type::BYTE;
		attribute.descriptor.components = 2;
		attribute.descriptor.size = 2;
		attribute.descriptor.format = Format::R8G8_SNORM;
		attribute.descriptor.quantization = NULL;
		attribute.descriptor.encoding = limen::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL;
		::replaceBuffer( *this, attribute, std::move( bytes ) );
	}
	relayout();
}
void limen::Mesh::narrowIndices() {
	namespace Type = limen::renderer::enums::Type;
	namespace Format = limen::renderer::enums::Format;
	updateDescriptor();
	if ( index.attributes.size() != 1 || index.count == 0 ) return;
	auto& attribute = index.attributes.front();
	if ( attribute.descriptor.size != sizeof( uint32_t ) || !attribute.pointer ) return;
	const uint32_t* from = (const uint32_t*) attribute.pointer;
	const bool strips = topology == limen::mesh::Topology::STRIP;
	for ( size_t i = 0; i < index.count; ++i ) {
		if ( strips && from[i] == 0xFFFFFFFFu ) continue;
		if ( from[i] >= 0xFFFFu ) return; // (all ones is an end of strips)
	}
	buffer_t bytes( index.count * sizeof( uint16_t ) );
	uint16_t* to = (uint16_t*) bytes.data();
	for ( size_t i = 0; i < index.count; ++i ) to[i] = from[i] == 0xFFFFFFFFu ? (uint16_t) 0xFFFFu : (uint16_t) from[i];
	buffers[attribute.buffer] = std::move( bytes );
	attribute.offset = 0;
	attribute.stride = sizeof( uint16_t );
	attribute.descriptor.size = sizeof( uint16_t );
	attribute.descriptor.type = Type::USHORT;
	attribute.descriptor.format = Format::R16_UINT;
	index.size = sizeof( uint16_t );
	relayout();
}
void limen::Mesh::minify( const Minify& options ) {
	limen::stl::vector<limen::stl::string> kept = { "position", "uv", "st", "color", "joints", "weights" }; // (what draws it: its vertices' colours, a skin's joints too)
	if ( options.normals ) kept.emplace_back( "normal" );
	prune( kept );
	quantize( { "position", "uv", "st" } );
	if ( options.normals ) octahedral( "normal" );
	quantizeSkin();
	narrowIndices();
	interleave();
}

void limen::Mesh::prune( const limen::stl::vector<limen::stl::string>& keep ) {
	limen::stl::vector<size_t> deadAttributes;
	limen::stl::vector<int32_t> deadBuffers;

	for ( size_t i = 0; i < vertex.attributes.size(); ++i ) {
		auto& attribute = vertex.attributes[i];
		if ( std::find( keep.begin(), keep.end(), attribute.descriptor.name ) != keep.end() ) continue;

		deadAttributes.emplace_back(i);
		deadBuffers.emplace_back(attribute.buffer);
	}

	std::sort(deadAttributes.rbegin(), deadAttributes.rend());
	std::sort(deadBuffers.rbegin(), deadBuffers.rend());

	for ( auto idx : deadAttributes ) {
		vertex.attributes.erase(vertex.attributes.begin() + idx);
	}

	for ( auto bufID : deadBuffers ) {
		buffers.erase(buffers.begin() + bufID);
	}

	// 
	auto remap_input = [&](limen::Mesh::Input& input) {
		for (auto& attr : input.attributes) {
			int32_t shift = 0;
			for (int32_t db : deadBuffers) {
				if (attr.buffer > db) shift++;
			}
			attr.buffer -= shift;
		}
	};

	remap_input(vertex);
	remap_input(index);
	remap_input(instance);
	remap_input(indirect);

	relayout();
}

void limen::Mesh::clearAttribute( limen::Mesh::Input& input, const limen::Mesh::Attribute& attribute ) {
	for ( size_t i = 0; i < input.attributes.size(); ++i ) if ( input.attributes[i].descriptor == attribute.descriptor ) return clearAttribute( input, i );
}
void limen::Mesh::clearAttribute( limen::Mesh::Input& input, size_t i ) {
	auto attribute = input.attributes[i];
	buffers[attribute.buffer].clear();
}
void limen::Mesh::clear() {
	for ( size_t i = 0; i < vertex.attributes.size(); ++i ) clearAttribute( vertex, i );
	for ( size_t i = 0; i < index.attributes.size(); ++i ) clearAttribute( index, i );
	for ( size_t i = 0; i < instance.attributes.size(); ++i ) clearAttribute( instance, i );
	for ( size_t i = 0; i < indirect.attributes.size(); ++i ) clearAttribute( indirect, i );

	vertex.count = 0;
	index.count = 0;
	instance.count = 0;
	indirect.count = 0;
}

void limen::Mesh::generateIndirect() {
	if ( index.count == 0 ) generateIndices();

	limen::stl::vector<pod::DrawCommand> commands;
	for ( auto& attribute : index.attributes ) {
		auto& buffer = getBuffer(index, attribute);
		commands.emplace_back(pod::DrawCommand{
			.indices = buffer.size() / attribute.descriptor.size,
			.instances = instance.count == 0 && instance.attributes.empty() ? 1 : instance.count,
			.indexID = 0,
			.vertexID = 0,
			.instanceID = 0,
		//	.total = 0,
		//	.objectID = 0,
			.vertices = vertex.count,
		});
	}

	_destroy( indirect );
	bindIndirect<pod::DrawCommand>();
	_bind();
	insertIndirects( commands );
}
limen::Mesh::buffer_t& limen::Mesh::getBuffer( const limen::Mesh::Input& input, size_t i ) {
	return getBuffer( input, input.attributes[i] );
}
limen::Mesh::buffer_t& limen::Mesh::getBuffer( const limen::Mesh::Input& input, const limen::Mesh::Attribute& attribute ) {
	return buffers[attribute.buffer];
}
const limen::Mesh::buffer_t& limen::Mesh::getBuffer( const limen::Mesh::Input& input, size_t i ) const {
	return getBuffer( input, input.attributes[i] );
}
const limen::Mesh::buffer_t& limen::Mesh::getBuffer( const limen::Mesh::Input& input, const limen::Mesh::Attribute& attribute ) const {
	return buffers[attribute.buffer];
}

limen::Mesh::View limen::Mesh::makeView( const limen::stl::vector<limen::stl::string>& wanted, size_t lod ) const {
	limen::Mesh::View view;
	view.topology = topology;
	view.vertex = vertex;
	view.index  = index;

	if ( !wanted.empty() ) {
		view.attributes.reserve(wanted.size() + 1);
		for (auto& attr : vertex.attributes) {
			for (const auto& w : wanted) {
				if (attr.descriptor.name == w) {
					view.attributes.emplace_back( AttributeView{ attr } );
					break;
				}
			}
		}
	} else {
		view.attributes.reserve(vertex.attributes.size() + 1);
		for ( auto& attr : vertex.attributes ) {
			view.attributes.emplace_back( AttributeView{ attr } );
		}
	}

	if ( !index.attributes.empty() ) {
		Attribute indexAttr = index.attributes[lod];
		indexAttr.descriptor.name = "index";
		view.attributes.emplace_back( AttributeView{ indexAttr } );
	}

	return view;
}
limen::Mesh::View limen::Mesh::makeView( size_t i, const limen::stl::vector<limen::stl::string>& wanted, size_t lod ) const {
	limen::Mesh::View view;
	view.topology = topology;
	view.vertex = remapVertexInput(i, lod);
	view.index  = remapIndexInput(i, lod);
	view.indirectIndex = i;

	if ( !wanted.empty() ) {
		view.attributes.reserve(wanted.size() + 1);
		for (auto& attr : vertex.attributes) {
			for (const auto& w : wanted) {
				if (attr.descriptor.name == w) {
					view.attributes.emplace_back( AttributeView{ attr } );
					break;
				}
			}
		}
	} else {
		view.attributes.reserve(vertex.attributes.size() + 1);
		for ( auto& attr : vertex.attributes ) {
			view.attributes.emplace_back( AttributeView{ attr } );
		}
	}

	if ( !index.attributes.empty() ) {
		Attribute indexAttr = index.attributes[lod];
		indexAttr.descriptor.name = "index";
		view.attributes.emplace_back( AttributeView{ indexAttr } );
	}

	return view;
}
limen::stl::vector<limen::Mesh::View> limen::Mesh::makeViews( const limen::stl::vector<limen::stl::string>& wanted, size_t lod ) const {
	limen::stl::vector<limen::Mesh::View> views;

	if ( indirect.count > 0 ) {
		for ( auto i = 0; i < indirect.count; i++ ) {
			auto view = makeView( i, wanted, lod );
			//if ( view.index.count == 0 && view.vertex.count == 0 ) continue;
			views.emplace_back( view );
		}
	} else {
		auto view = makeView(wanted, lod);
		views.emplace_back( view );
	}

	return views;
}

limen::Mesh::Input limen::Mesh::remapInput( const limen::Mesh::Input& input, size_t i, size_t lod ) const {
	limen::Mesh::Input res = input;
	LIMEN_ASSERT( &input == &vertex || &input == &index );
	LIMEN_ASSERT( i < indirect.count );
	
	const auto& drawCommand = ((const pod::DrawCommand*) getBuffer(indirect, lod).data())[i];
	res.first = &input == &vertex ? drawCommand.vertexID : drawCommand.indexID;
	res.count = &input == &vertex ? drawCommand.vertices : drawCommand.indices;	

	return res;
}
limen::Mesh::Input limen::Mesh::remapVertexInput( size_t i, size_t lod ) const {
	limen::Mesh::Input res = vertex;
	LIMEN_ASSERT( i < indirect.count );

	const auto& drawCommand = ((const pod::DrawCommand*) getBuffer(indirect, lod).data())[i];
	res.first = drawCommand.vertexID;
	res.count = drawCommand.vertices;

	return res;
}
limen::Mesh::Input limen::Mesh::remapIndexInput( size_t i, size_t lod ) const {
	limen::Mesh::Input res = index;
	LIMEN_ASSERT( i < indirect.count );

	const auto& drawCommand = ((const pod::DrawCommand*) getBuffer(indirect, lod).data())[i];
	res.first = drawCommand.indexID;
	res.count = drawCommand.indices;

	return res;
}
//
void limen::Mesh::_destroy( limen::Mesh::Input& input ) {
	for ( auto& attribute : input.attributes ) {
		attribute.length = 0;
		attribute.pointer = NULL;
		attribute.buffer = 0;
	}
	input.attributes.clear();
}
void limen::Mesh::_bind() {
	int32_t buffer = 0;

	auto parse_input = [&](limen::Mesh::Input& input) {
		for ( auto& attribute : input.attributes ) {
			attribute.buffer = buffer++;
			attribute.pointer = NULL;
		}
	};

	parse_input(vertex);
	parse_input(index);
	parse_input(instance);
	parse_input(indirect);

	buffers.resize( buffer );
	updateDescriptor();
}
void limen::Mesh::_updateDescriptor( limen::Mesh::Input& input ) {
	input.size = 0;

	size_t maxCount = 0;
	for ( auto& attribute : input.attributes ) {
		if ( attribute.buffer >= 0 && attribute.buffer < buffers.size() && !buffers[attribute.buffer].empty() ) {
			auto& buffer = buffers[attribute.buffer];
			attribute.length = buffer.size();
			attribute.pointer = buffer.data() + attribute.offset;
		} else {
			attribute.length = 0;
			attribute.pointer = NULL;
		}

		if ( &input == &index || &input == &indirect ) {
			input.size = attribute.descriptor.size;
		} else {
			input.size += attribute.descriptor.size;
		}

		if ( attribute.stride == 0 ) {
			attribute.stride = attribute.descriptor.size;
		}

		if ( attribute.stride > 0 && attribute.length > attribute.offset ) {
			size_t availableBytes = attribute.length - attribute.offset;
			size_t calculatedCount = availableBytes / attribute.stride;
			if ( calculatedCount > maxCount ) {
				maxCount = calculatedCount;
			}
		}
	}

	if ( input.count == 0 ) {
		input.count = maxCount;
	}
}
void limen::Mesh::_updateViews() {
	bool hasData = false;
	for ( const auto& buf : buffers ) {
		if ( !buf.empty() ) {
			hasData = true;
			break;
		}
	}
	if ( !hasData ) {
		buffer_views.clear();
		return;
	}

	size_t targetSize = (indirect.count > 0) ? indirect.count : 1;

	if ( buffer_views.size() != targetSize ) {
		buffer_views = makeViews();
	} else {
		_updateViewPointers();
	}
}
void limen::Mesh::_updateViewPointers() {
	if ( indirect.count > 0 ) {
		const pod::DrawCommand* drawCommands = reinterpret_cast<const pod::DrawCommand*>(getBuffer(indirect, 0).data());

		for ( size_t i = 0; i < buffer_views.size(); ++i ) {
			auto& view = buffer_views[i];
			const auto& drawCommand = drawCommands[i];

			view.vertex.first = drawCommand.vertexID;
			view.vertex.count = drawCommand.vertices;

			view.index.first = drawCommand.indexID;
			view.index.count = drawCommand.indices;
			view.topology = topology;

			for ( auto& attr : view.vertex.attributes ) {
				if ( attr.buffer >= 0 && attr.buffer < buffers.size() && !buffers[attr.buffer].empty() ) {
					attr.pointer = buffers[attr.buffer].data() + attr.offset;
					attr.length = buffers[attr.buffer].size();
				} else {
					attr.pointer = nullptr;
					attr.length = 0;
				}
			}

			for ( auto& attr : view.index.attributes ) {
				if ( attr.buffer >= 0 && attr.buffer < buffers.size() && !buffers[attr.buffer].empty() ) {
					attr.pointer = buffers[attr.buffer].data() + attr.offset;
					attr.length = buffers[attr.buffer].size();
				} else {
					attr.pointer = nullptr;
					attr.length = 0;
				}
			}

			for ( auto& attrView : view.attributes ) {
				auto& attr = attrView.attribute;
				if ( attr.buffer >= 0 && attr.buffer < buffers.size() && !buffers[attr.buffer].empty() ) {
					attr.pointer = buffers[attr.buffer].data() + attr.offset;
					attr.length = buffers[attr.buffer].size();
				} else {
					attr.pointer = nullptr;
					attr.length = 0;
				}
			}
		}
	} else {
		if ( !buffer_views.empty() ) {
			auto& view = buffer_views.front();

			view.vertex.count  = vertex.count;
			view.vertex.first  = vertex.first;
			view.vertex.size   = vertex.size;
			view.vertex.offset = vertex.offset;

			view.index.count  = index.count;
			view.index.first  = index.first;
			view.index.size   = index.size;
			view.index.offset = index.offset;

			for ( auto& attr : view.vertex.attributes ) {
				if ( attr.buffer >= 0 && attr.buffer < buffers.size() && !buffers[attr.buffer].empty() ) {
					attr.pointer = buffers[attr.buffer].data() + attr.offset;
					attr.length = buffers[attr.buffer].size();
				}
			}
			for ( auto& attr : view.index.attributes ) {
				if ( attr.buffer >= 0 && attr.buffer < buffers.size() && !buffers[attr.buffer].empty() ) {
					attr.pointer = buffers[attr.buffer].data() + attr.offset;
					attr.length = buffers[attr.buffer].size();
				}
			}
			for ( auto& attrView : view.attributes ) {
				auto& attr = attrView.attribute;
				if ( attr.buffer >= 0 && attr.buffer < buffers.size() && !buffers[attr.buffer].empty() ) {
					attr.pointer = buffers[attr.buffer].data() + attr.offset;
					attr.length = buffers[attr.buffer].size();
				}
			}
		}
	}
}
limen::Mesh::Attribute limen::Mesh::_remapAttribute( const limen::Mesh::Input& input, const limen::Mesh::Attribute& attribute, size_t i ) const {
	LIMEN_ASSERT( i < indirect.count );
	LIMEN_ASSERT( &input == &vertex || &input == &index );
	LIMEN_MSG_WARNING( "deprecated, please use remapInput" );

	limen::Mesh::Attribute res = attribute;

	auto& drawCommand = ((const pod::DrawCommand*) getBuffer(indirect).data())[i];
	if ( &input == &vertex ) {
		res.pointer = static_cast<uint8_t*>(res.pointer) + drawCommand.vertexID * res.stride;
		res.length = drawCommand.vertices * res.stride;
	} else if ( &input == &index ) {
		res.pointer = static_cast<uint8_t*>(res.pointer) + drawCommand.indexID * res.stride;
		res.length = drawCommand.indices * res.stride;
	}
	return res;
}
void limen::Mesh::_insertVs( limen::Mesh::Input& dstInput, const limen::Mesh& mesh, const limen::Mesh::Input& srcInput ) {
	_reserveVs( dstInput, dstInput.count += srcInput.count );

	if ( _hasV( dstInput, srcInput ) ) {
		for ( auto i = 0; i < dstInput.attributes.size(); ++i ) {
			auto& src = mesh.buffers[srcInput.attributes[i].buffer];
			auto& dst = buffers[dstInput.attributes[i].buffer];
			dst.insert( dst.end(), src.begin(), src.end() );
		}
	} else {
		for ( auto& dstAttribute : dstInput.attributes ) {
			for ( auto& srcAttribute : srcInput.attributes ) {
				if ( srcAttribute.descriptor != dstAttribute.descriptor ) continue;

				auto& src = mesh.buffers[srcAttribute.buffer];
				auto& dst = buffers[dstAttribute.buffer];
				dst.insert( dst.end(), src.begin(), src.end() );
				break;
			}
		}
	}

	_updateDescriptor( dstInput );
}
void limen::Mesh::_insertIs( limen::Mesh::Input& dstInput, const limen::Mesh& mesh, const limen::Mesh::Input& srcInput ) {
	_reserveIs( dstInput, dstInput.count += srcInput.count );

	for ( auto i = 0; i < dstInput.attributes.size(); ++i ) {
		auto& src = mesh.getBuffer( srcInput, i );
		auto& dst = getBuffer( dstInput, i );

		dst.insert( dst.end(), src.begin(), src.end() );
	}
	_updateDescriptor( dstInput );
}
// Vertices
bool limen::Mesh::_hasV( const limen::Mesh::Input& input, const limen::stl::vector<limen::renderer::AttributeDescriptor>& descriptors ) const {
	if ( input.attributes.size() != descriptors.size() ) return false;
	for ( auto i = 0; i < input.attributes.size(); ++i ) if ( input.attributes[i].descriptor != descriptors[i] ) return false;
	return true;
}
bool limen::Mesh::_hasV( const limen::Mesh::Input& input, const limen::Mesh::Input& srcInput ) const {
	if ( input.attributes.size() != srcInput.attributes.size() || input.size != srcInput.size ) return false;
	for ( auto i = 0; i < input.attributes.size(); ++i ) if ( input.attributes[i].descriptor != srcInput.attributes[i].descriptor ) return false;
	return true;
}
void limen::Mesh::_bindV( limen::Mesh::Input& input, const limen::stl::vector<limen::renderer::AttributeDescriptor>& descriptors ) {
	input.attributes.resize( descriptors.size() );
	for ( auto i = 0; i < descriptors.size(); ++i ) {
		auto& attribute = input.attributes[i];
		attribute.descriptor = descriptors[i];
		input.size += attribute.descriptor.size;
	}
}
void limen::Mesh::_reserveVs( limen::Mesh::Input& input, size_t count ) {
	for ( auto& attribute : input.attributes ) {
		buffers[attribute.buffer].reserve( count * attribute.descriptor.size );
		attribute.length = buffers[attribute.buffer].size();
		attribute.pointer = (uint8_t*) (buffers[attribute.buffer].data());
	}
}
void limen::Mesh::_resizeVs( limen::Mesh::Input& input, size_t count ) {
	for ( auto& attribute : input.attributes ) {
		buffers[attribute.buffer].resize( count * attribute.descriptor.size );
		attribute.length = buffers[attribute.buffer].size();
		attribute.pointer = (uint8_t*) (buffers[attribute.buffer].data());
	}
}
void limen::Mesh::_insertV( limen::Mesh::Input& input, const void* data ) {
	_reserveVs( input, ++input.count );
	const uint8_t* pointer = (const uint8_t*) data;

	for ( auto& attribute : input.attributes ) {
		buffers[attribute.buffer].insert(
			buffers[attribute.buffer].end(),
			pointer + attribute.descriptor.offset,
			pointer + attribute.descriptor.offset + attribute.descriptor.size
		);
	}
}
void limen::Mesh::_insertVs( limen::Mesh::Input& input, const void* data, size_t size ) {
	size_t count = input.count;
	input.count += size;

	_resizeVs( input, input.count );

	const uint8_t* pointer = static_cast<const uint8_t*>(data);
	for ( auto& attribute : input.attributes ) {
		uint8_t* dstBase = buffers[attribute.buffer].data() + (count * attribute.descriptor.size);

		size_t srcOffset = attribute.descriptor.offset;
		size_t attrSize = attribute.descriptor.size;

		for ( size_t i = 0; i < size; ++i ) {
			const uint8_t* srcAddr = pointer + (i * input.size) + srcOffset;
			uint8_t* dstAddr = dstBase + (i * attrSize);

			limen::stl::memcpy( dstAddr, srcAddr, attrSize );
		}
	}
}
// Indices
void limen::Mesh::_bindI( limen::Mesh::Input& input, size_t size, limen::renderer::enums::Type::type_t type, size_t count ) {
	input.attributes.resize( count );
	input.size = size;
	for ( auto i = 0; i < count; ++i ) {
		auto& attribute = input.attributes[i];
		attribute.descriptor.offset = 0;
		attribute.descriptor.size = size;
		attribute.descriptor.components = 1;
		attribute.descriptor.type = type;
	}
}
void limen::Mesh::_reserveIs( limen::Mesh::Input& input, size_t count, size_t i ) {
	auto& attribute = input.attributes[i];
	buffers[attribute.buffer].reserve( count * attribute.descriptor.size );
	attribute.length = buffers[attribute.buffer].size();
	attribute.pointer = (uint8_t*) (buffers[attribute.buffer].data());
}
void limen::Mesh::_resizeIs( limen::Mesh::Input& input, size_t count, size_t i ) {
	auto& attribute = input.attributes[i];
	buffers[attribute.buffer].resize( count * attribute.descriptor.size );
	attribute.length = buffers[attribute.buffer].size();
	attribute.pointer = (uint8_t*) (buffers[attribute.buffer].data());
}
void limen::Mesh::_insertI( limen::Mesh::Input& input, const void* data, size_t i ) {			
	auto& attribute = input.attributes[i];
	_reserveIs( input, ++input.count );
	const uint8_t* pointer = (const uint8_t*) data;
	
	buffers[attribute.buffer].insert( buffers[attribute.buffer].end(), pointer, pointer + attribute.descriptor.size );
}
void limen::Mesh::_insertIs( limen::Mesh::Input& input, const void* data, size_t size, size_t i ) {
	auto& attribute = input.attributes[i];
	_reserveIs( input, input.count += size );
	const uint8_t* pointer = (const uint8_t*) data;
	for ( const uint8_t* p = pointer; p < pointer + size * attribute.descriptor.size; p += attribute.descriptor.size )
		buffers[attribute.buffer].insert( buffers[attribute.buffer].end(), p + attribute.descriptor.offset, p + attribute.descriptor.offset + attribute.descriptor.size );
}

////
void limen::mesh::setIndex( void* pointer, size_t stride, size_t index, size_t value ) {
	switch ( stride ) {
		case 1: ((uint8_t*)  pointer)[index] = static_cast<uint8_t>(value);  break;
		case 2: ((uint16_t*) pointer)[index] = static_cast<uint16_t>(value); break;
		case 4: ((uint32_t*) pointer)[index] = static_cast<uint32_t>(value); break;
		default: {
			LIMEN_EXCEPTION("invalid stride type: {}", stride);
		} break;
	}
}
size_t limen::mesh::fetchIndex( const void* pointer, size_t stride, size_t index ) { 
	#define CAST_INDEX(T) case sizeof(T): return ((T*) pointer)[index];
	switch ( stride ) {
		CAST_INDEX(uint8_t);
		CAST_INDEX(uint16_t);
		CAST_INDEX(uint32_t);
		default: {
			LIMEN_EXCEPTION("invalid stride type: {}", stride);
		} break;
	}
}
pod::Vector3f limen::mesh::fetchVertex( const limen::Mesh::View& view, const limen::Mesh::AttributeView& positions, size_t index ) {
	return limen::mesh::fetchVertexAttribute<pod::Vector3f>( view, positions, index );
}

size_t limen::mesh::triangleSlots( const limen::Mesh::View& view ) {
	if ( view.topology == limen::mesh::Topology::STRIP ) return view.index.count > 2 ? view.index.count - 2 : 0;
	return view.index.count / 3;
}
bool limen::mesh::isTriangle( const limen::Mesh::View& view, const limen::Mesh::AttributeView& indices, size_t triID ) {
	if ( view.topology != limen::mesh::Topology::STRIP ) return true;
	const size_t restart = limen::mesh::restartOf( indices.stride() );
	const size_t a = limen::mesh::fetchIndex( view, indices, triID ), b = limen::mesh::fetchIndex( view, indices, triID + 1 ), c = limen::mesh::fetchIndex( view, indices, triID + 2 );
	return a != restart && b != restart && c != restart && a != b && b != c && a != c; // (two corners the same: a strip turned on itself, nothing)
}
bool limen::mesh::isTriangle( const limen::Mesh& mesh, size_t triID ) {
	const auto* view = limen::mesh::fetchView( mesh, triID );
	return view && limen::mesh::isTriangle( *view, (*view)["index"], triID );
}
pod::Triangle limen::mesh::fetchTriangle( const limen::Mesh::View& view, const limen::Mesh::AttributeView& indices, const limen::Mesh::AttributeView& positions, size_t triID ) {
	pod::Triangle tri;
	if ( view.topology == limen::mesh::Topology::STRIP ) {
		// (every other one turned, so all wind as the first: a strip starts at an even place)
		const bool odd = triID & 1;
		tri.points[0] = limen::mesh::fetchVertex( view, positions, limen::mesh::fetchIndex( view, indices, triID + ( odd ? 1 : 0 ) ) );
		tri.points[1] = limen::mesh::fetchVertex( view, positions, limen::mesh::fetchIndex( view, indices, triID + ( odd ? 0 : 1 ) ) );
		tri.points[2] = limen::mesh::fetchVertex( view, positions, limen::mesh::fetchIndex( view, indices, triID + 2 ) );
		return tri;
	}
	auto index = triID * 3;
	FOR_EACH(3, {
		tri.points[i] = limen::mesh::fetchVertex( view, positions, limen::mesh::fetchIndex( view, indices, index + i ) );
	});
	return tri;
}

pod::TriangleWithNormal limen::mesh::fetchTriangle( const limen::Mesh& mesh, size_t triID ) {
	const auto* view = limen::mesh::fetchView( mesh, triID );
	if ( !view ) return {}; // (past the last: a degenerate one)
	
	pod::TriangleWithNormal tri = { limen::mesh::fetchTriangle( *view, triID ) };
	tri.normal = limen::vector::normalize(limen::vector::cross(tri.points[1] - tri.points[0], tri.points[2] - tri.points[0]));

	return tri;
}

pod::TriangleWithNormal limen::mesh::fetchTriangle( const limen::Mesh& mesh, size_t viewID, size_t triID ) {
	LIMEN_ASSERT( viewID < mesh.buffer_views.size() ); // // to-do: return a degenerate triangle instead
	pod::TriangleWithNormal tri = { limen::mesh::fetchTriangle( mesh.buffer_views[viewID], triID ) };
	tri.normal = limen::vector::normalize(limen::vector::cross(tri.points[1] - tri.points[0], tri.points[2] - tri.points[0]));

	return tri;
}

void limen::mesh::normalsOf( const limen::Mesh& mesh, limen::stl::vector<pod::Vector3f>& normals ) {
	normals.assign( mesh.vertex.count, pod::Vector3f{} );
	for ( const auto& view : mesh.buffer_views ) {
		if ( !view.has( "position" ) || !view.has( "index" ) ) continue;
		const auto& positions = view["position"];
		const auto& indices = view["index"];
		const bool strip = view.topology == limen::mesh::Topology::STRIP;
		const size_t slots = limen::mesh::triangleSlots( view );
		for ( size_t t = 0; t < slots; ++t ) {
			if ( !limen::mesh::isTriangle( view, indices, t ) ) continue;
			const size_t first = strip ? t : t * 3, odd = strip ? ( t & 1 ) : 0; // (a strip's every other one turned, as fetchTriangle's)
			const size_t at[3] = { limen::mesh::fetchIndex( view, indices, first + odd ), limen::mesh::fetchIndex( view, indices, first + 1 - odd ), limen::mesh::fetchIndex( view, indices, first + 2 ) };
			const pod::Vector3f a = limen::mesh::fetchVertex( view, positions, at[0] );
			const pod::Vector3f n = limen::vector::cross( limen::mesh::fetchVertex( view, positions, at[1] ) - a, limen::mesh::fetchVertex( view, positions, at[2] ) - a ); // (twice its area long)
			for ( size_t k = 0; k < 3; ++k ) if ( view.vertex.first + at[k] < normals.size() ) normals[view.vertex.first + at[k]] += n;
		}
	}
	for ( auto& n : normals ) {
		const float length = limen::vector::dot( n, n );
		n = length > 1.0e-24f ? n * ( 1.0f / std::sqrt( length ) ) : pod::Vector3f{ 0, 1, 0 };
	}
}

const limen::Mesh::View* limen::mesh::fetchView( const limen::Mesh& mesh, size_t& triID ) {
	const auto& views = mesh.buffer_views;
	if ( views.empty() ) return nullptr; // (no views: none, as past the last)

	// find which view contains this triangle index.
	size_t triBase = 0;
	const limen::Mesh::View* view = nullptr;
	for ( auto& v : views ) {
		auto trisInView = limen::mesh::triangleSlots( v );
		if (triID < triBase + trisInView) {
			view = &v;
			triID -= triBase; // local triangle index inside this view
			break;
		}
		triBase += trisInView;
	}

	return view;
}
// (a view of no draw, or a triangle past the last: an empty draw)
const pod::DrawCommand& limen::mesh::fetchDrawCommand( const limen::Mesh& mesh, const limen::Mesh::View& view ) {
	static const pod::DrawCommand none{};
	if ( view.indirectIndex < 0 || (size_t) view.indirectIndex >= mesh.indirect.count || mesh.indirect.attributes.empty() ) return none;
	const auto buffer = mesh.indirect.attributes[0].buffer;
	if ( buffer < 0 || (size_t) buffer >= mesh.buffers.size() || mesh.buffers[buffer].size() < ( (size_t) view.indirectIndex + 1 ) * sizeof(pod::DrawCommand) ) return none;
	return ((const pod::DrawCommand*) mesh.getBuffer(mesh.indirect).data())[view.indirectIndex];
}
const pod::DrawCommand& limen::mesh::fetchDrawCommand( const limen::Mesh& mesh, size_t triID ) {
	static const pod::DrawCommand none{};
	const auto* view = limen::mesh::fetchView( mesh, triID );
	return view ? limen::mesh::fetchDrawCommand( mesh, *view ) : none;
}