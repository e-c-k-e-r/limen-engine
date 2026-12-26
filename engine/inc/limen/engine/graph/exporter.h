#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/ext/json/json.h>
#include <limen/engine/property/property.h>

namespace limen {
	namespace graph {
		// a graph's export settings for limen::graph::save, the description's `exporter`, read as its import starts
		// the editor's Export tab applies a scene's over a graph's: limen::graph::exportFrom
		struct LIMEN_API Exporter {
			bool enabled = false; // exported as its import ends
			limen::stl::string path = ""; // empty: beside its source; game archives are never written to
			limen::stl::string into = ""; // a folder in a pack being built, a scene's one file

			bool pack = false; // one file, <name>.pack beside it
			bool everything = true; // else materials, sounds and models are written under `shared` and referenced
			limen::stl::string shared = "data://"; // holds materials/, sounds/, models/
			limen::stl::string target = "both"; // both, pc: no Dreamcast images or sounds, dreamcast: its images only
			limen::stl::string compression = "auto";
			bool strips = true; // draws as strips too, for the PVR
			limen::stl::string addons = "pack"; // what an add-on serves (Source's items, Dark's objects, a game's files): pack, in it; require, left to it; common, in its common pack (limen::pack::commonOf)

			static const limen::property::Table& properties(); // keyed `exporter.*`
			static const limen::property::Table& ofExport(); // these plus enabled, path, into
		};
	}
}
