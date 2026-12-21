#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/engine/property/property.h>

namespace uf {
	namespace graph {
		// a graph's export settings for uf::graph::save, the description's `exporter`, read as its import starts
		// the editor's Export tab applies a scene's over a graph's: uf::graph::exportFrom
		struct UF_API Exporter {
			bool enabled = false; // exported as its import ends
			uf::stl::string path = ""; // empty: beside its source; game archives are never written to
			uf::stl::string into = ""; // a folder in a pack being built, a scene's one file

			bool pack = false; // one file, <name>.pack beside it
			bool everything = true; // else materials, sounds and models are written under `shared` and referenced
			uf::stl::string shared = "data://"; // holds materials/, sounds/, models/
			uf::stl::string target = "both"; // both, pc: no Dreamcast images or sounds, dreamcast: its images only
			uf::stl::string encoding = "auto";
			uf::stl::string compression = "auto";
			bool pretty = false;
			bool quantize = false;
			uint8_t precision = 0;
			bool combined = false; // buffers in one file
			bool strips = true; // draws as strips too, for the PVR

			static const uf::property::Table& properties(); // keyed `exporter.*`
			static const uf::property::Table& ofGraph(); // these plus enabled, path, into
		};
	}
}
