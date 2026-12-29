// the game's motion database (Data/motiondb.bin), see mis_internal.h; not a public header
#if LIMEN_USE_LGS
#include "mis_internal.h"
#include <cctype>

namespace {
	// a list of names: each a '+' and 16 bytes (0-padded), or none
	void names( limen::stl::reader& in, limen::stl::vector<limen::stl::string>& out ) {
		in.u32(); in.u32();
		const int32_t count = (int32_t) in.u32();
		for ( int32_t i = 0; in.ok() && i < count && i < 100000; ++i ) {
			limen::stl::string name;
			if ( in.u8() == '+' ) {
				char raw[16];
				if ( !in.bytes( raw, sizeof(raw) ) ) break;
				name = limen::stl::string( raw, strnlen( raw, sizeof(raw) ) );
				std::transform( name.begin(), name.end(), name.begin(), ::tolower );
			}
			out.emplace_back( std::move( name ) );
		}
	}
}

namespace impl {
	// cMotionDatabase::Load: motion names and a record of each, flags skipped
	bool MotionDatabase::load( const limen::stl::string& filename ) {
		if ( loaded ) return true;
		if ( failed ) return false;
		failed = true;

		limen::stl::vector<uint8_t> buffer;
		if ( !limen::io::exists( filename ) || !limen::io::readAsBuffer( buffer, filename ) || buffer.size() < 276 ) return false;
		const uint32_t inventory = limen::stl::reader( buffer ).u32();
		if ( (size_t) inventory + 4 > buffer.size() ) return false;
		limen::stl::reader entries( buffer.data() + inventory, buffer.size() - inventory );
		size_t start = 0, end = 0;
		for ( uint32_t i = 0, count = entries.u32(); i < count; ++i ) {
			char raw[12];
			if ( !entries.bytes( raw, sizeof(raw) ) ) break;
			const limen::stl::string name( raw, strnlen( raw, sizeof(raw) ) );
			const uint32_t offset = entries.u32(), length = entries.u32();
			if ( !entries.ok() ) break;
			if ( name == "MotDBase" ) { start = (size_t) offset + 24; end = std::min( buffer.size(), start + length ); }
		}
		if ( start == 0 || end <= start ) return false;

		limen::stl::reader c( buffer.data() + start, end - start );
		names( c, motions );
		// how each motion moves (sMotStuff: flags, blend length, end direction, its root's way, its duration)
		for ( uint32_t i = 0, n = c.u32(); c.ok() && i < n && i < 100000; ++i ) {
			Stuff s;
			s.flags = c.u32(); c.u16(); c.u16();
			s.xlat.x = c.f32(); s.xlat.y = c.f32(); s.xlat.z = c.f32();
			s.duration = c.f32();
			stuff.emplace_back( s );
		}
		for ( uint32_t i = 0, n = c.u32(); c.ok() && i < n && i < 100000; ++i ) {
			uint8_t record[112];
			if ( !c.bytes( record, sizeof(record) ) ) break;
			int32_t components, flags; memcpy( &components, &record[96], 4 ); memcpy( &flags, &record[104], 4 );
			c.skip( 12 * (size_t) std::max( 0, components ) + 8 * (size_t) std::max( 0, flags ) );
		}
		limen::stl::vector<limen::stl::string> tagNames;
		names( c, named );
		names( c, tagNames );
		for ( size_t i = 0; i < tagNames.size(); ++i ) if ( !tagNames[i].empty() ) tags[tagNames[i]] = (uint32_t) i;
		c.u32(); // the number of actors
		for ( uint32_t i = 0, n = c.u32(); c.ok() && i < n && i < 100000; ++i ) { const bool mandatory = c.u32() != 0; tagInfo.emplace_back( mandatory, c.f32() ); }

		auto node = [&]( auto&& self, int depth ) -> int32_t {
			const int32_t id = (int32_t) nodes.size();
			nodes.emplace_back();
			const int32_t data = (int32_t) c.u32();
			for ( int32_t i = 0; c.ok() && i < data && i < 100000; ++i ) { const int32_t schema = (int32_t) c.u32(); nodes[id].data.emplace_back( schema, c.f32() ); }
			const int32_t branches = (int32_t) c.u32();
			for ( int32_t i = 0; c.ok() && i < branches && i < 100000 && depth < 256; ++i ) {
				Branch branch;
				branch.type = c.u32(); branch.min = (int32_t) c.u32(); branch.max = (int32_t) c.u32();
				branch.child = self( self, depth + 1 );
				nodes[id].branches.emplace_back( branch );
			}
			return id;
		};
		for ( int32_t i = 0, n = (int32_t) c.u32(); c.ok() && i < n && i < 64; ++i ) roots.emplace_back( node( node, 0 ) );
		for ( uint32_t i = 0, n = c.u32(); c.ok() && i < n && i < 100000; ++i ) {
			const int32_t archetype = (int32_t) c.u32(); // (motschem.cpp: archetype, id, flags, its time's and distance's scales)
			c.u32();
			Scale scale; scale.flags = c.u32(); scale.time = c.f32(); scale.distance = c.f32();
			archetypes.emplace_back( archetype );
			scales.emplace_back( scale );
			limen::stl::vector<uint32_t> list( std::min<uint32_t>( c.u32(), 4096 ) );
			for ( auto& motion : list ) motion = c.u32();
			schemas.emplace_back( std::move( list ) );
		}
		if ( !c.ok() ) { LIMEN_MSG_WARNING("The motion database is not what it was expected to be: {}", filename); return false; }
		loaded = true; failed = false;
		return true;
	}

	bool MotionDatabase::find( int32_t actor, const limen::stl::string& tagList, limen::stl::string& motion, size_t which ) {
		const int32_t found = schema( actor, tagList );
		if ( found < 0 ) return false;
		const auto& list = schemas[found];
		const uint32_t index = list[which < list.size() ? which : 0];
		if ( index >= motions.size() || motions[index].empty() ) return false;
		motion = motions[index];
		return true;
	}
	limen::stl::vector<limen::stl::string> MotionDatabase::motionsOf( int32_t schema ) const {
		limen::stl::vector<limen::stl::string> out;
		if ( schema < 0 || schema >= (int32_t) schemas.size() ) return out;
		for ( const uint32_t index : schemas[schema] ) if ( index < motions.size() && !motions[index].empty() ) out.emplace_back( motions[index] );
		return out;
	}
	float MotionDatabase::slowedOf( int32_t schema, float warp ) const {
		const auto& s = schema >= 0 && schema < (int32_t) scales.size() ? scales[schema] : Scale{};
		return ( ( s.flags & 0x4 ) && s.time > 0.0f ? s.time : 1.0f ) * ( warp > 0.0f ? warp : 1.0f );
	}
	float MotionDatabase::speedOf( int32_t schema, float warp ) const {
		if ( schema < 0 || schema >= (int32_t) schemas.size() ) return 0.0f;
		const auto& s = scales[schema];
		float way = 0.0f, time = 0.0f;
		for ( const uint32_t index : schemas[schema] ) {
			if ( index >= stuff.size() ) continue;
			way += std::sqrt( stuff[index].xlat.x * stuff[index].xlat.x + stuff[index].xlat.y * stuff[index].xlat.y );
			time += stuff[index].duration;
		}
		const size_t count = std::max<size_t>( 1, schemas[schema].size() );
		// (a fixed distance or duration is each motion's; a stretch and a warp scale them)
		if ( s.flags & 0x10 ) way = s.distance * count; else if ( ( s.flags & 0x8 ) && s.distance > 0.0f ) way *= s.distance;
		if ( s.flags & 0x2 ) time = s.time * count; else time *= slowedOf( schema, 1.0f );
		time *= warp > 0.0f ? warp : 1.0f;
		return time > 0.0f ? way / time : 0.0f;
	}
	int32_t MotionDatabase::schema( int32_t actor, const limen::stl::string& tagList ) {
		if ( !load() || actor < 0 || actor >= (int32_t) roots.size() ) return -1;

		struct Tag { uint32_t type; int32_t value; bool required; };
		limen::stl::vector<Tag> query;
		size_t from = 0;
		while ( from <= tagList.size() ) {
			size_t to = tagList.find( ',', from );
			if ( to == limen::stl::string::npos ) to = tagList.size();
			limen::stl::string item = tagList.substr( from, to - from );
			from = to + 1;
			while ( !item.empty() && std::isspace( (unsigned char) item.front() ) ) item.erase( item.begin() );
			while ( !item.empty() && std::isspace( (unsigned char) item.back() ) ) item.pop_back();
			if ( item.empty() ) continue;
			size_t split = 0;
			while ( split < item.size() && !std::isspace( (unsigned char) item[split] ) ) ++split;
			limen::stl::string name = item.substr( 0, split ), rest = item.substr( split );
			while ( !rest.empty() && std::isspace( (unsigned char) rest.front() ) ) rest.erase( rest.begin() );
			std::transform( name.begin(), name.end(), name.begin(), ::tolower );
			auto it = tags.find( name );
			if ( it == tags.end() ) continue;
			// a name alone is 0, a non number is an enumerated value this doesn't know
			if ( !rest.empty() && !std::isdigit( (unsigned char) rest.front() ) && rest.front() != '-' ) continue;
			query.push_back( { it->second, rest.empty() ? 0 : std::atoi( rest.c_str() ), it->second < tagInfo.size() && tagInfo[it->second].first } );
		}
		std::sort( query.begin(), query.end(), []( const Tag& a, const Tag& b ) { return a.type != b.type ? a.type < b.type : a.value < b.value; } );

		limen::stl::vector<std::pair<int32_t, float>> found;
		auto foundAllRequired = [&]( size_t index ) { for ( size_t i = index; i < query.size(); ++i ) if ( query[i].required ) return false; return true; };
		auto walk = [&]( auto&& self, int32_t nodeIndex, size_t index ) -> bool {
			const Node& n = nodes[nodeIndex];
			bool matched = false;
			if ( foundAllRequired( index ) && !n.data.empty() ) { for ( const auto& datum : n.data ) found.emplace_back( datum ); matched = true; }
			if ( index == query.size() ) return matched;
			size_t input = index, branch = 0;
			while ( input < query.size() && branch < n.branches.size() ) {
				const uint32_t type = n.branches[branch].type;
				if ( query[input].type < type ) {
					if ( query[input].required ) return matched;
					++input; continue;
				}
				if ( type < query[input].type ) { ++branch; continue; }
				while ( branch < n.branches.size() && n.branches[branch].type == query[input].type ) {
					if ( n.branches[branch].min <= query[input].value && query[input].value <= n.branches[branch].max ) matched |= self( self, n.branches[branch].child, input + 1 );
					++branch;
				}
			}
			return matched;
		};
		walk( walk, roots[actor], 0 );
		if ( found.empty() ) return -1;

		size_t best = 0;
		for ( size_t i = 1; i < found.size(); ++i ) if ( found[i].second > found[best].second ) best = i;
		const int32_t schema = found[best].first;
		if ( schema < 0 || schema >= (int32_t) schemas.size() || schemas[schema].empty() ) return -1;
		return schema;
	}
}
#endif
