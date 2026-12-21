#pragma once

// a graph's entity records in a file, the body of a save; checksummed so another map's or a truncated file is refused

#include <uf/engine/record/record.h>

namespace uf {
	namespace record {
		struct Entry {
			uf::stl::string id; // node ID in its graph, uf::graph::idOf; empty in older files, matched by node index and name
			int32_t node = -1;
			uf::stl::string name;
			uf::stl::vector<uint8_t> bytes; // from `capture`
		};

		// `graph`: the URI the entry IDs belong to; older files used the graph's name, `formerly`
		uf::stl::vector<uint8_t> UF_API archive( const uf::stl::string& graph, const uf::stl::vector<Entry>& entries );
		bool UF_API unarchive( const uf::stl::vector<uint8_t>& data, const uf::stl::string& graph, uf::stl::vector<Entry>& out, uf::stl::string* why = NULL, const uf::stl::string& formerly = "" );
	}
}
