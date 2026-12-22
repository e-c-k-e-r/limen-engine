#include <limen/engine/record/archive.h>

namespace {
	constexpr uint32_t MAGIC = 0x31524655; // "UFR1"
	constexpr uint8_t VERSION = 2; // 1, entries by node index and name, is refused

	uint32_t checksum( const uint8_t* data, size_t length ) {
		return limen::algo::fnv1a_bytes<uint32_t>( data, length );
	}
	bool refuse( limen::stl::string* why, const char* what ) {
		if ( why ) *why = what;
		return false;
	}
}

limen::stl::vector<uint8_t> limen::record::archive( const limen::stl::string& scope, const limen::stl::vector<Entry>& entries ) {
	Writer writer;
	writer.u32( MAGIC );
	writer.u8( VERSION );
	writer.string( scope );
	writer.varint( entries.size() );
	for ( auto& entry : entries ) {
		writer.string( entry.id );
		writer.string( entry.name );
		writer.varint( entry.bytes.size() );
		writer.bytes( entry.bytes.data(), entry.bytes.size() );
	}
	writer.u32( checksum( writer.data().data(), writer.size() ) );
	return writer.data();
}

bool limen::record::unarchive( const limen::stl::vector<uint8_t>& data, const limen::stl::string& scope, limen::stl::vector<Entry>& out, limen::stl::string* why ) {
	if ( data.size() < 4 + 1 + 1 + 1 + 4 ) return refuse( why, "too short to be a file of records" );
	{
		Reader tail( data.data() + data.size() - 4, 4 );
		if ( tail.u32() != checksum( data.data(), data.size() - 4 ) ) return refuse( why, "its checksum is not what it says: cut short or changed" );
	}
	Reader reader( data.data(), data.size() - 4 );
	if ( reader.u32() != MAGIC ) return refuse( why, "not a file of records" );
	if ( reader.u8() != VERSION ) return refuse( why, "a version of the format that is not this one's" );
	if ( reader.string() != scope ) return refuse( why, "of another graph" );
	const uint64_t count = reader.varint();
	if ( !reader.ok() || count > reader.remaining() ) return refuse( why, "says more entries than it has" ); // an entry is more than a byte
	limen::stl::vector<Entry> read;
	read.reserve( (size_t) count );
	for ( uint64_t i = 0; i < count; ++i ) {
		Entry entry;
		entry.id = reader.string();
		entry.name = reader.string();
		const uint64_t size = reader.varint();
		if ( !reader.ok() || size > reader.remaining() ) return refuse( why, "an entry is longer than the file" );
		entry.bytes.resize( (size_t) size );
		if ( size > 0 && !reader.bytes( entry.bytes.data(), entry.bytes.size() ) ) return refuse( why, "an entry is longer than the file" );
		read.emplace_back( std::move( entry ) );
	}
	if ( !reader.ok() || reader.remaining() != 0 ) return refuse( why, "has more in it than its entries say" );
	out = std::move( read );
	return true;
}
