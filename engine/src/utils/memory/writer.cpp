#include <limen/utils/memory/writer.h>

#include <cmath>

limen::stl::writer::writer( bool aligned ) : m_aligned(aligned) {

}

limen::stl::writer::writer( limen::stl::vector<uint8_t>& buffer, uint32_t offset, bool aligned ) : m_buffer(&buffer), m_offset(offset), m_aligned(aligned) {

}

limen::stl::writer::writer( limen::stl::vector<uint8_t>& buffer, bool aligned ) : m_buffer(&buffer), m_offset(0), m_aligned(aligned) {

}

limen::stl::writer::writer( const writer& other ) : m_owned( other.m_owned ), m_buffer( other.m_buffer == &other.m_owned ? &m_owned : other.m_buffer ), m_offset( other.m_offset ), m_aligned( other.m_aligned ) {

}
limen::stl::writer::writer( writer&& other ) : m_owned( std::move( other.m_owned ) ), m_buffer( other.m_buffer == &other.m_owned ? &m_owned : other.m_buffer ), m_offset( other.m_offset ), m_aligned( other.m_aligned ) {

}
limen::stl::writer& limen::stl::writer::operator=( const writer& other ) {
	if ( this == &other ) return *this;
	m_owned = other.m_owned;
	m_buffer = other.m_buffer == &other.m_owned ? &m_owned : other.m_buffer;
	m_offset = other.m_offset;
	m_aligned = other.m_aligned;
	return *this;
}
limen::stl::writer& limen::stl::writer::operator=( writer&& other ) {
	if ( this == &other ) return *this;
	const bool owned = other.m_buffer == &other.m_owned;
	m_owned = std::move( other.m_owned );
	m_buffer = owned ? &m_owned : other.m_buffer;
	m_offset = other.m_offset;
	m_aligned = other.m_aligned;
	return *this;
}

void limen::stl::writer::varint( uint64_t value ) {
	while ( value >= 0x80 ) { u8( (uint8_t) ( value | 0x80 ) ); value >>= 7; }
	u8( (uint8_t) value );
}
void limen::stl::writer::zigzag( int64_t value ) { varint( ( (uint64_t) value << 1 ) ^ (uint64_t) ( value >> 63 ) ); }
void limen::stl::writer::string( const limen::stl::string& value ) { varint( value.size() ); bytes( value.data(), value.size() ); }
void limen::stl::writer::bytes( const void* data, size_t length ) {
	if ( !length ) return;
	ensure_space( length );
	std::memcpy( m_buffer->data() + m_offset, data, length );
	m_offset += length;
}
void limen::stl::writer::quantized( float value, float step ) { zigzag( (int64_t) std::llround( value / step ) ); }
