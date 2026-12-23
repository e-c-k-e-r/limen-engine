// The engine's binary stream (`test Stream`): what limen::stl::writer writes, byte for byte, and limen::stl::reader reads back
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>
#include <limen/utils/tests/tests.h>

namespace {
	bool bytesAre( const limen::stl::vector<uint8_t>& got, const limen::stl::vector<uint8_t>& want ) { return got == want; }
}

TEST(Stream_ValuesAreWrittenAsTheirLittleEndianBytesAndVarintsSevenBitsAByte, {
	limen::stl::writer writer;
	writer.u32( 0x01020304 );
	writer.u16( 0xBEEF );
	writer.varint( 300 );
	writer.zigzag( -1 );
	writer.zigzag( 1 );
	writer.string( "ab" );
	writer.f32( 1.0f );
	EXPECT_TRUE( bytesAre( writer.data(), { 0x04, 0x03, 0x02, 0x01, 0xEF, 0xBE, 0xAC, 0x02, 0x01, 0x02, 0x02, 'a', 'b', 0x00, 0x00, 0x80, 0x3F } ) );

	limen::stl::reader reader( writer.data() );
	EXPECT_EQ( reader.u32(), 0x01020304u );
	EXPECT_EQ( reader.u16(), (uint16_t) 0xBEEF );
	EXPECT_EQ( reader.varint(), (uint64_t) 300 );
	EXPECT_EQ( reader.zigzag(), (int64_t) -1 );
	EXPECT_EQ( reader.zigzag(), (int64_t) 1 );
	EXPECT_TRUE( reader.string() == "ab" );
	EXPECT_EQ( reader.f32(), 1.0f );
	EXPECT_TRUE( reader.eof() && reader.ok() );
})

TEST(Stream_AnAlignedWriterPadsWithZerosAndAnAlignedReaderSkipsThem, {
	limen::stl::writer aligned( true );
	aligned.u8( 0xAA );
	aligned.u32( 0xDEADBEEF );
	aligned.u8( 0xBB );
	aligned.u16( 0x1234 );
	EXPECT_TRUE( bytesAre( aligned.data(), { 0xAA, 0, 0, 0, 0xEF, 0xBE, 0xAD, 0xDE, 0xBB, 0, 0x34, 0x12 } ) );

	limen::stl::reader reader( aligned.data().data(), aligned.size(), true, true );
	EXPECT_EQ( reader.u8(), (uint8_t) 0xAA );
	EXPECT_EQ( reader.u32(), 0xDEADBEEFu );
	EXPECT_EQ( *reader.read<uint8_t>(), (uint8_t) 0xBB );
	EXPECT_EQ( *reader.read<uint16_t>(), (uint16_t) 0x1234 );
	EXPECT_TRUE( reader.eof() && reader.ok() );

	// unaligned, as records are: nothing between
	limen::stl::writer packed;
	packed.u8( 0xAA );
	packed.u32( 0xDEADBEEF );
	EXPECT_EQ( packed.size(), (size_t) 5 );
	// pad: aligned or not, to what is asked
	packed.pad( 32 );
	EXPECT_EQ( packed.offset(), 32u );
	EXPECT_EQ( packed.size(), (size_t) 32 );
})

TEST(Stream_AWriterOwnsItsBufferAndACopyOwnsACopy, {
	limen::stl::writer writer;
	writer.u32( 5 );
	limen::stl::writer copy = writer;
	copy.u8( 1 );
	EXPECT_EQ( writer.size(), (size_t) 4 );
	EXPECT_EQ( copy.size(), (size_t) 5 );

	limen::stl::writer moved = std::move( copy );
	moved.u8( 2 );
	EXPECT_EQ( moved.size(), (size_t) 6 );

	// an array by a pointer that is not const: its elements, not the pointer
	uint16_t values[3] = { 1, 2, 3 };
	uint16_t* pointer = values;
	limen::stl::writer array;
	array.write( pointer, 3 );
	EXPECT_TRUE( bytesAre( array.data(), { 1, 0, 2, 0, 3, 0 } ) );

	// one given a buffer writes into it, at its offset
	limen::stl::vector<uint8_t> buffer( 2, 0xFF );
	limen::stl::writer into( buffer, (uint32_t) 2 ); // (uint32_t: unsigned long on the SH4, where 2u is as near a bool)
	into.u16( 0x0102 );
	EXPECT_TRUE( bytesAre( buffer, { 0xFF, 0xFF, 0x02, 0x01 } ) );
	limen::stl::writer alias = into;
	alias.u8( 3 );
	EXPECT_EQ( buffer.size(), (size_t) 5 );
})

TEST(Stream_AReaderPastItsEndReadsZerosIsNotOkAndAWindowIsReadFromItsOwnStart, {
	limen::stl::writer writer;
	writer.u8( 7 );
	writer.u32( 0x11223344 );
	writer.u8( 9 );

	limen::stl::reader reader( writer.data() );
	EXPECT_EQ( reader.u8(), (uint8_t) 7 );
	auto window = reader.window( 4 );
	EXPECT_EQ( window.offset(), 0u );
	EXPECT_EQ( window.u32(), 0x11223344u );
	EXPECT_EQ( window.u8(), (uint8_t) 0 ); // (its own end)
	EXPECT_FALSE( window.ok() );
	EXPECT_EQ( reader.u8(), (uint8_t) 9 );
	EXPECT_TRUE( reader.ok() );
	EXPECT_EQ( reader.u32(), 0u );
	EXPECT_FALSE( reader.ok() );
	EXPECT_EQ( reader.remaining(), 0u );

	// a length past the buffer's end is cut to it
	limen::stl::vector<uint8_t> buffer = { 1, 2, 3, 4, 5, 6 };
	limen::stl::reader cut( buffer, 4, 1000 );
	EXPECT_EQ( cut.remaining(), 2u );
	EXPECT_TRUE( cut.read<uint32_t>() == nullptr );
	EXPECT_FALSE( cut.ok() );
})
