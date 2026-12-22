#pragma once

// a graph's entity records in a file, the body of a save; checksummed so another map's or a truncated file is refused

#include <limen/engine/record/record.h>

namespace limen {
	namespace record {
		struct Entry {
			limen::stl::string id; // node ID in its graph, limen::graph::idOf; a placed entity's or a root's whole ID
			limen::stl::string name;
			limen::stl::vector<uint8_t> bytes; // from `capture`
		};

		// `scope`: the URI the entry IDs belong to
		limen::stl::vector<uint8_t> LIMEN_API archive( const limen::stl::string& scope, const limen::stl::vector<Entry>& entries );
		bool LIMEN_API unarchive( const limen::stl::vector<uint8_t>& data, const limen::stl::string& scope, limen::stl::vector<Entry>& out, limen::stl::string* why = NULL );
	}
}
