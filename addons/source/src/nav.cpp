#if LIMEN_USE_VALVE
#include <limen/ext/valve/nav.h>
#include <limen/ext/valve/common.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cstring>

namespace {
	pod::Vector3f vector( limen::stl::reader& in ) { pod::Vector3f v; v.x = in.f32(); v.y = in.f32(); v.z = in.f32(); return v; }
	struct Ladder { uint32_t id = 0; pod::Vector3f top, bottom; uint32_t topForward = 0, topLeft = 0, topRight = 0, topBehind = 0, bottomArea = 0; };

	// hl2 node graph, `maps/graphs/<map>.ain` version 37: per node origin, yaw, 10 hull offset heights, a kind byte plus 4, and links with each hull's move
	// only ground nodes are kept, each a small area at its height, with the links between them a human walks or jumps (its hull the first,
	// HULL_HUMAN: Source's walkers, citizens, the Combine, zombies; a link only a headcrab's takes goes under a rail), so the funnel keeps paths
	// off corners
	bool loadAin( limen::stl::reader& in, limen::nav::Mesh& mesh, limen::stl::string& error, float scale ) {
		auto fail = [&]( const char* why ) { error = why; return false; };
		const uint32_t version = in.u32();
		if ( version != 37 ) return fail( "not a navigation mesh, nor a node graph of a version that is read (37)" );
		in.u32(); // the map's version
		const uint32_t count = in.u32();
		if ( !in.ok() || count > 100000 ) return fail( "the count of nodes is not one" );
		constexpr uint8_t GROUND = 2;
		constexpr float half = 0.4f;
		mesh = limen::nav::Mesh();
		limen::stl::vector<int32_t> areas( count, -1 );
		for ( uint32_t i = 0; i < count && in.ok(); ++i ) {
			const pod::Vector3f at = impl::convertPos( vector( in ), scale );
			in.f32(); in.skip( 10 * sizeof( float ) );
			const uint8_t type = in.u8(); in.skip( 4 );
			if ( !in.ok() || type != GROUND ) continue;
			limen::nav::Area area;
			area.key = i;
			area.x0 = at.x - half; area.x1 = at.x + half; area.z0 = at.z - half; area.z1 = at.z + half;
			for ( float& y : area.y ) y = at.y;
			areas[i] = (int32_t) mesh.add( area );
		}
		if ( !in.ok() ) return fail( "the file ends in the middle of a node" );
		const uint32_t links = in.u32();
		if ( !in.ok() || links > 1000000 ) return fail( "the count of links is not one" );
		for ( uint32_t i = 0; i < links && in.ok(); ++i ) {
			const uint16_t from = in.u16(), to = in.u16();
			constexpr uint8_t WALKS = 0x01 | 0x02; // (bits_CAP_MOVE_GROUND, bits_CAP_MOVE_JUMP)
			uint8_t moves = 0; for ( int hull = 0; hull < 10; ++hull ) { const uint8_t move = in.u8(); if ( hull == 0 ) moves = move & WALKS; }
			if ( !in.ok() ) break;
			if ( !moves || from >= count || to >= count || from == to || areas[from] < 0 || areas[to] < 0 ) continue;
			mesh.link( (uint32_t) areas[from], (uint32_t) areas[to], true );
		}
		if ( !in.ok() ) return fail( "the file ends in the middle of a link" );
		mesh.finish();
		return true;
	}
}

bool ext::valve::loadNav( const limen::stl::vector<uint8_t>& data, limen::nav::Mesh& mesh, limen::stl::string& error, float scale ) {
	limen::stl::reader in( data.data(), data.size() );
	auto fail = [&]( const char* why ) { error = why; return false; };
	const uint32_t magic = in.u32();
	if ( magic != 0xFEEDFACE ) {
		limen::stl::reader again( data.data(), data.size() );
		return loadAin( again, mesh, error, scale );
	}
	const uint32_t version = in.u32();
	if ( version < 5 || version > 16 ) return fail( "a version of navigation mesh that is not read (5 to 16)" );
	if ( version >= 10 ) in.u32();
	in.u32();
	if ( version >= 14 ) in.u8(); // analyzed
	mesh = limen::nav::Mesh();
	const uint16_t places = in.u16();
	for ( uint16_t i = 0; i < places && in.ok(); ++i ) {
		const uint16_t length = in.u16();
		limen::stl::string place( length, '\0' );
		if ( !in.bytes( place.data(), length ) ) return fail( "a place that is past the end of the file" );
		if ( length > 0 ) place.pop_back(); // the length counts its terminator
		mesh.places.emplace_back( std::move( place ) );
	}
	if ( version >= 12 ) in.u8(); // has unnamed areas
	const uint32_t count = in.u32();
	if ( !in.ok() || count > 1000000 ) return fail( "the count of areas is not one" );

	struct Connections { limen::stl::vector<uint32_t> to; };
	limen::stl::vector<Connections> connections( count );
	for ( uint32_t i = 0; i < count && in.ok(); ++i ) {
		limen::nav::Area area;
		area.key = in.u32();
		area.flags = version <= 8 ? in.u8() : ( version < 13 ? in.u16() : in.u32() );
		const pod::Vector3f nw = vector( in ), se = vector( in );
		const float neZ = in.f32(), swZ = in.f32();
		const pod::Vector3f corners[4] = {
			impl::convertPos( nw, scale ),
			impl::convertPos( pod::Vector3f{ se.x, nw.y, neZ }, scale ),
			impl::convertPos( se, scale ),
			impl::convertPos( pod::Vector3f{ nw.x, se.y, swZ }, scale ),
		};
		area.x0 = std::min( std::min( corners[0].x, corners[1].x ), std::min( corners[2].x, corners[3].x ) ); area.x1 = std::max( std::max( corners[0].x, corners[1].x ), std::max( corners[2].x, corners[3].x ) );
		area.z0 = std::min( std::min( corners[0].z, corners[1].z ), std::min( corners[2].z, corners[3].z ) ); area.z1 = std::max( std::max( corners[0].z, corners[1].z ), std::max( corners[2].z, corners[3].z ) );
		const float xm = ( area.x0 + area.x1 ) * 0.5f, zm = ( area.z0 + area.z1 ) * 0.5f;
		for ( auto& corner : corners ) area.y[( corner.z > zm ? 2 : 0 ) + ( corner.x > xm ? 1 : 0 )] = corner.y;
		for ( int d = 0; d < 4 && in.ok(); ++d ) {
			const uint32_t n = in.u32();
			if ( !in.ok() || n > 4096 ) return fail( "a count of connections that is not one" );
			for ( uint32_t k = 0; k < n; ++k ) connections[i].to.emplace_back( in.u32() );
		}
		const uint8_t spots = in.u8(); // hiding spots: an id, a place and flags
		for ( uint8_t k = 0; k < spots; ++k ) { in.u32(); vector( in ); in.u8(); }
		if ( version < 15 ) { const uint8_t approach = in.u8(); for ( uint8_t k = 0; k < approach; ++k ) { in.u32(); in.u32(); in.u8(); in.u32(); in.u8(); } }
		if ( version >= 3 ) {
			const uint32_t encounters = in.u32();
			if ( !in.ok() || encounters > 65536 ) return fail( "a count of encounter paths that is not one" );
			for ( uint32_t k = 0; k < encounters && in.ok(); ++k ) { in.u32(); in.u8(); in.u32(); in.u8(); const uint8_t n = in.u8(); for ( uint8_t s = 0; s < n; ++s ) { in.u32(); in.u8(); } }
		}
		const uint16_t place = in.u16(); // 1 based: 0 is none
		area.place = place > 0 && place <= mesh.places.size() ? (int32_t) place - 1 : -1;
		for ( int d = 0; d < 2 && version >= 7 && in.ok(); ++d ) { const uint32_t n = in.u32(); if ( n > 4096 ) return fail( "a count of ladders that is not one" ); in.skip( 4 * size_t( n ) ); }
		if ( version >= 8 ) { in.f32(); in.f32(); }
		if ( version >= 11 ) for ( int k = 0; k < 4; ++k ) in.f32();
		if ( version >= 16 ) { const uint32_t n = in.u32(); if ( n > 1000000 ) return fail( "a count of visible areas that is not one" ); in.skip( 5 * size_t( n ) ); in.u32(); }
		mesh.add( area );
	}
	if ( !in.ok() ) return fail( "the file ends in the middle of an area" );
	for ( uint32_t i = 0; i < count; ++i ) for ( uint32_t id : connections[i].to ) { const int32_t to = mesh.index( id ); if ( 0 <= to ) mesh.link( i, (uint32_t) to, false ); }

	// the ladders: a way between the area at its foot and each that it comes out at the top
	if ( version >= 6 ) {
		const uint32_t n = in.u32();
		if ( !in.ok() || n > 65536 ) return fail( "a count of ladders that is not one" );
		for ( uint32_t i = 0; i < n && in.ok(); ++i ) {
			Ladder ladder;
			ladder.id = in.u32(); in.f32(); ladder.top = vector( in ); ladder.bottom = vector( in ); in.f32(); in.u32();
			ladder.topForward = in.u32(); ladder.topLeft = in.u32(); ladder.topRight = in.u32(); ladder.topBehind = in.u32(); ladder.bottomArea = in.u32();
			if ( !in.ok() ) break;
			const int32_t bottom = mesh.index( ladder.bottomArea );
			const pod::Vector3f on = impl::convertPos( ladder.bottom, scale ), off = impl::convertPos( ladder.top, scale );
			if ( bottom < 0 ) continue;
			for ( uint32_t id : { ladder.topForward, ladder.topLeft, ladder.topRight, ladder.topBehind } ) {
				const int32_t top = id ? mesh.index( id ) : -1;
				if ( 0 <= top ) mesh.ladder( (uint32_t) bottom, (uint32_t) top, on, off );
			}
		}
	}
	if ( !in.ok() ) return fail( "the file ends in the middle of a ladder" );
	mesh.finish();
	return true;
}
// the engine's nav behavior reads a Source map's .nav through this
static limen::init::Registration navReader( []{ limen::nav::registerReader( "nav", []( const limen::stl::vector<uint8_t>& bytes, limen::nav::Mesh& mesh, limen::stl::string& error ) { return ext::valve::loadNav( bytes, mesh, error ); } ); }, []{ limen::nav::unregisterReader( "nav" ); } );
#endif
