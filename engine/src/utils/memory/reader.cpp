#include <limen/utils/memory/reader.h>

#include <algorithm>

limen::stl::reader::reader( const uint8_t* data, size_t length, bool zeroCopy, bool aligned ) : m_data(data), m_offset(0), m_endOffset((uint32_t) length), m_zeroCopy( zeroCopy ), m_aligned( aligned ) {

}
limen::stl::reader::reader( const limen::stl::vector<uint8_t>& buffer ) : reader( buffer.data(), buffer.size() ) {

}
// (never past the buffer's end, whatever `length` asks for)
limen::stl::reader::reader( const limen::stl::vector<uint8_t>& buffer, uint32_t offset, uint32_t length, bool zeroCopy, bool aligned ) : m_data(buffer.data()), m_offset(offset), m_endOffset((uint32_t) std::min<size_t>( (size_t) offset + length, buffer.size() )), m_zeroCopy( zeroCopy ), m_aligned( aligned ) {

}

template<>
const char* limen::stl::reader::read<char>( size_t readSize ) {
	if ( m_offset + readSize > m_endOffset ) { m_failed = true; return nullptr; }

	const char* ptr = (const char*)(m_data + m_offset);
	m_offset += readSize;
	return ptr;
}

uint64_t limen::stl::reader::varint() {
	uint64_t value = 0;
	for ( int shift = 0; shift < 70; shift += 7 ) {
		if ( !take( 1 ) ) return 0;
		const uint8_t byte = m_data[m_offset++];
		if ( shift < 64 ) value |= (uint64_t) ( byte & 0x7F ) << shift;
		if ( !( byte & 0x80 ) ) return value;
	}
	m_failed = true;
	return 0;
}
int64_t limen::stl::reader::zigzag() { const uint64_t value = varint(); return (int64_t) ( value >> 1 ) ^ -(int64_t) ( value & 1 ); }
limen::stl::string limen::stl::reader::string() {
	const uint64_t length = varint();
	if ( !take( (size_t) length ) ) return {};
	limen::stl::string value( (const char*) m_data + m_offset, (size_t) length );
	m_offset += length;
	return value;
}
bool limen::stl::reader::bytes( void* data, size_t length ) {
	if ( !take( length ) ) return false;
	std::memcpy( data, m_data + m_offset, length );
	m_offset += length;
	return true;
}
limen::stl::reader limen::stl::reader::window( size_t length ) {
	if ( !take( length ) ) return reader();
	reader inside( m_data + m_offset, length, m_zeroCopy, m_aligned );
	m_offset += length;
	return inside;
}
