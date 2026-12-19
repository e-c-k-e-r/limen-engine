#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/engine/property/property.h>

namespace uf {
	namespace graph {
		// how a graph is written as its export (uf::graph::save): its description's `exporter`, read as its import starts; a scene's (the editor's Export tab)
		// is the same, put over a graph's as the editor exports it (uf::graph::exportFrom)
		struct UF_API Exporter {
			bool enabled = false; // it is exported as its import ends
			uf::stl::string path = ""; // where (none: beside its source; a game's archives are not written to)
			uf::stl::string into = ""; // a folder in a pack being made (a scene's one file)
			ext::json::Value given; // (what its load was given: what its export leaves to what loads it, uf::graph::load)

			bool pack = false; // as one file, <name>.pack beside it
			bool everything = true; // all it uses in it; else its materials, sounds and models written under `shared` and referred to
			uf::stl::string shared = "data://"; // (materials/, sounds/, models/ under it)
			uf::stl::string target = "both"; // whose variants it has: both, the PC's (no Dreamcast images or sounds), the Dreamcast's (its images only as those)
			uf::stl::string encoding = "auto";
			uf::stl::string compression = "auto"; // ("none": none)
			bool pretty = false;
			bool quantize = false;
			uint8_t precision = 0;
			bool combined = false; // its buffers in one file
			bool strips = true; // a mesh's draws as strips too (what the PVR draws)

			static const uf::property::Table& properties(); // (by its description's keys: `exporter.pack`)
			static const uf::property::Table& ofGraph(); // a graph's: these, whether it is exported as its import ends, where, into what
		};
		// what a description says of how its graph is written (`exporter`; a compression of true or false is "auto" or "none")
		Exporter UF_API exporterOf( const ext::json::Value& description );
	}
}
