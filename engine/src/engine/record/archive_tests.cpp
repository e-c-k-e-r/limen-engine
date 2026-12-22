// the file of records, `test Record`
#include <limen/engine/record/archive.h>
#include <limen/utils/tests/tests.h>
#include <limen/utils/io/fmt.h>

namespace {
	limen::record::Entry entry( int32_t node, const char* name, size_t size, uint8_t seed ) {
		limen::record::Entry result;
		result.id = FMT_FORMAT( "{}", node ); result.name = name;
		for ( size_t i = 0; i < size; ++i ) result.bytes.push_back( (uint8_t) ( seed + i * 31 ) );
		return result;
	}
	bool same( const limen::stl::vector<limen::record::Entry>& a, const limen::stl::vector<limen::record::Entry>& b ) {
		if ( a.size() != b.size() ) return false;
		for ( size_t i = 0; i < a.size(); ++i ) if ( a[i].id != b[i].id || a[i].name != b[i].name || a[i].bytes != b[i].bytes ) return false;
		return true;
	}
	limen::stl::vector<limen::record::Entry> some() {
		return { entry( 3, "Door", 12, 1 ), entry( 40, "", 0, 0 ), entry( 1000000, "Crate with a long name that is not short", 300, 7 ) };
	}
}

TEST(Record_AFileOfRecordsIsReadBackAsItWasWritten, {
	const auto entries = some();
	const auto data = limen::record::archive( "game://Data/MEDSCI1.MIS", entries );
	limen::stl::vector<limen::record::Entry> back;
	limen::stl::string why;
	EXPECT_TRUE( limen::record::unarchive( data, "game://Data/MEDSCI1.MIS", back, &why ) );
	EXPECT_TRUE( same( entries, back ) );
	limen::stl::vector<limen::record::Entry> none = { entry( 1, "x", 1, 1 ) };
	EXPECT_TRUE( limen::record::unarchive( limen::record::archive( "a", {} ), "a", none, &why ) );
	EXPECT_TRUE( none.empty() );
})

TEST(Record_AFileOfAnotherGraphIsRefusedAndWhatWasThereIsLeft, {
	const auto data = limen::record::archive( "one", some() );
	limen::stl::vector<limen::record::Entry> back = { entry( 9, "kept", 2, 2 ) };
	limen::stl::string why;
	EXPECT_FALSE( limen::record::unarchive( data, "another", back, &why ) );
	EXPECT_FALSE( why.empty() );
	EXPECT_EQ( back.size(), size_t(1) );
	EXPECT_EQ( back[0].name, limen::stl::string( "kept" ) );
})

TEST(Record_AFileThatIsCutShortOrChangedIsRefusedWhereverItIs, {
	const auto data = limen::record::archive( "g", some() );
	limen::stl::vector<limen::record::Entry> back;
	for ( size_t length = 0; length < data.size(); ++length ) {
		limen::stl::vector<uint8_t> cut( data.begin(), data.begin() + length );
		EXPECT_FALSE( limen::record::unarchive( cut, "g", back ) );
	}
	for ( size_t at = 0; at < data.size(); ++at ) {
		auto changed = data;
		changed[at] ^= 0x10;
		EXPECT_FALSE( limen::record::unarchive( changed, "g", back ) );
	}
	EXPECT_TRUE( back.empty() );
	limen::stl::vector<uint8_t> noise( 200 );
	for ( size_t i = 0; i < noise.size(); ++i ) noise[i] = (uint8_t) ( i * 97 + 13 );
	EXPECT_FALSE( limen::record::unarchive( noise, "g", back ) );
	EXPECT_FALSE( limen::record::unarchive( {}, "g", back ) );
})

TEST(Record_AnArchiveThatCountsMoreEntriesThanItHasIsRefusedBeforeItIsGivenMemory, {
	// a whole file with a valid checksum, a count of 2^40 and nothing after it
	limen::record::Writer writer;
	writer.u32( 0x31524655 ); writer.u8( 2 ); writer.string( "g" ); writer.varint( 1ull << 40 );
	const uint32_t hash = limen::algo::fnv1a_bytes<uint32_t>( writer.data().data(), writer.data().size() );
	writer.u32( hash );
	limen::stl::vector<limen::record::Entry> back;
	limen::stl::string why;
	EXPECT_FALSE( limen::record::unarchive( writer.data(), "g", back, &why ) );
	EXPECT_FALSE( why.empty() );
})

TEST(Record_AFileOfTheFirstVersionIsRefused, {
	// whole and checksummed: an entry by node index and name
	limen::record::Writer writer;
	writer.u32( 0x31524655 ); writer.u8( 1 ); writer.string( "g" ); writer.varint( 1 ); writer.varint( 3 ); writer.string( "Door" ); writer.varint( 0 );
	writer.u32( limen::algo::fnv1a_bytes<uint32_t>( writer.data().data(), writer.data().size() ) );
	limen::stl::vector<limen::record::Entry> back;
	limen::stl::string why;
	EXPECT_FALSE( limen::record::unarchive( writer.data(), "g", back, &why ) );
	EXPECT_EQ( why, limen::stl::string( "a version of the format that is not this one's" ) );
})
