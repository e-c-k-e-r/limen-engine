// the file of records, `test Record`
#include <uf/engine/record/archive.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

namespace {
	uf::record::Entry entry( int32_t node, const char* name, size_t size, uint8_t seed ) {
		uf::record::Entry result;
		result.id = FMT_FORMAT( "{}", node ); result.name = name;
		for ( size_t i = 0; i < size; ++i ) result.bytes.push_back( (uint8_t) ( seed + i * 31 ) );
		return result;
	}
	bool same( const uf::stl::vector<uf::record::Entry>& a, const uf::stl::vector<uf::record::Entry>& b ) {
		if ( a.size() != b.size() ) return false;
		for ( size_t i = 0; i < a.size(); ++i ) if ( a[i].id != b[i].id || a[i].name != b[i].name || a[i].bytes != b[i].bytes ) return false;
		return true;
	}
	uf::stl::vector<uf::record::Entry> some() {
		return { entry( 3, "Door", 12, 1 ), entry( 40, "", 0, 0 ), entry( 1000000, "Crate with a long name that is not short", 300, 7 ) };
	}
}

TEST(Record_AFileOfRecordsIsReadBackAsItWasWritten, {
	const auto entries = some();
	const auto data = uf::record::archive( "game://Data/MEDSCI1.MIS", entries );
	uf::stl::vector<uf::record::Entry> back;
	uf::stl::string why;
	EXPECT_TRUE( uf::record::unarchive( data, "game://Data/MEDSCI1.MIS", back, &why ) );
	EXPECT_TRUE( same( entries, back ) );
	uf::stl::vector<uf::record::Entry> none = { entry( 1, "x", 1, 1 ) };
	EXPECT_TRUE( uf::record::unarchive( uf::record::archive( "a", {} ), "a", none, &why ) );
	EXPECT_TRUE( none.empty() );
})

TEST(Record_AFileOfAnotherGraphIsRefusedAndWhatWasThereIsLeft, {
	const auto data = uf::record::archive( "one", some() );
	uf::stl::vector<uf::record::Entry> back = { entry( 9, "kept", 2, 2 ) };
	uf::stl::string why;
	EXPECT_FALSE( uf::record::unarchive( data, "another", back, &why ) );
	EXPECT_FALSE( why.empty() );
	EXPECT_EQ( back.size(), size_t(1) );
	EXPECT_EQ( back[0].name, uf::stl::string( "kept" ) );
})

TEST(Record_AFileThatIsCutShortOrChangedIsRefusedWhereverItIs, {
	const auto data = uf::record::archive( "g", some() );
	uf::stl::vector<uf::record::Entry> back;
	for ( size_t length = 0; length < data.size(); ++length ) {
		uf::stl::vector<uint8_t> cut( data.begin(), data.begin() + length );
		EXPECT_FALSE( uf::record::unarchive( cut, "g", back ) );
	}
	for ( size_t at = 0; at < data.size(); ++at ) {
		auto changed = data;
		changed[at] ^= 0x10;
		EXPECT_FALSE( uf::record::unarchive( changed, "g", back ) );
	}
	EXPECT_TRUE( back.empty() );
	uf::stl::vector<uint8_t> noise( 200 );
	for ( size_t i = 0; i < noise.size(); ++i ) noise[i] = (uint8_t) ( i * 97 + 13 );
	EXPECT_FALSE( uf::record::unarchive( noise, "g", back ) );
	EXPECT_FALSE( uf::record::unarchive( {}, "g", back ) );
})

TEST(Record_AnArchiveThatCountsMoreEntriesThanItHasIsRefusedBeforeItIsGivenMemory, {
	// a whole file with a valid checksum, a count of 2^40 and nothing after it
	uf::record::Writer writer;
	writer.u32( 0x31524655 ); writer.u8( 2 ); writer.string( "g" ); writer.varint( 1ull << 40 );
	const uint32_t hash = uf::algo::fnv1a_bytes<uint32_t>( writer.data().data(), writer.data().size() );
	writer.u32( hash );
	uf::stl::vector<uf::record::Entry> back;
	uf::stl::string why;
	EXPECT_FALSE( uf::record::unarchive( writer.data(), "g", back, &why ) );
	EXPECT_FALSE( why.empty() );
})

TEST(Record_AFileOfTheFirstVersionIsRefused, {
	// whole and checksummed: an entry by node index and name
	uf::record::Writer writer;
	writer.u32( 0x31524655 ); writer.u8( 1 ); writer.string( "g" ); writer.varint( 1 ); writer.varint( 3 ); writer.string( "Door" ); writer.varint( 0 );
	writer.u32( uf::algo::fnv1a_bytes<uint32_t>( writer.data().data(), writer.data().size() ) );
	uf::stl::vector<uf::record::Entry> back;
	uf::stl::string why;
	EXPECT_FALSE( uf::record::unarchive( writer.data(), "g", back, &why ) );
	EXPECT_EQ( why, uf::stl::string( "a version of the format that is not this one's" ) );
})
