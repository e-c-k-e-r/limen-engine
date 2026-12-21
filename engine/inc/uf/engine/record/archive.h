#pragma once

// a graph's entity records in a file, the body of a save; checksummed so another map's or a truncated file is refused

#include <uf/engine/record/record.h>

namespace uf {
	namespace record {
		struct Entry {
			uf::stl::string id; // node ID in its graph, uf::graph::idOf; a placed entity's or a root's whole ID
			uf::stl::string name;
			uf::stl::vector<uint8_t> bytes; // from `capture`
		};

		// `scope`: the URI the entry IDs belong to
		uf::stl::vector<uint8_t> UF_API archive( const uf::stl::string& scope, const uf::stl::vector<Entry>& entries );
		bool UF_API unarchive( const uf::stl::vector<uint8_t>& data, const uf::stl::string& scope, uf::stl::vector<Entry>& out, uf::stl::string* why = NULL );
	}
}
