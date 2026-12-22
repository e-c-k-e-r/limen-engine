#pragma once

#include <uf/utils/resolvable/resolvable.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/string/ext.h>
#include <functional>
#include <memory>

namespace uf {
	class UF_API Entity;
	namespace description { struct Description; }
	namespace property { struct Table; }

	namespace asset {
		enum Type {
			UNKNOWN,
			IMAGE,
			AUDIO,
			LUA,
			JSON,
			GRAPH,
		};

		struct UF_API Payload {
			uf::asset::Type type = {};
			uf::stl::string filename = "";
			uf::stl::string mime = "";
			uf::stl::string hash = "";
			uf::stl::string uri = "";
			uf::stl::string selector = ""; // what of the file it is (`uri#selector`: a part an importer reads alone), "": all of it

			bool initialize = true;
			bool async = true;
			bool asComponent = false;
			bool fromFile = false; // a child file its entity's description lists: what it makes is identified by that file

			// a sound's: streamed rather than read whole, looped (-1: as its clip, or its track, says), its music channel
			struct { int8_t streamed = -1, loop = -1; int32_t layer = 1; } audio;
			// what loads it: its description layers (a graph's: uf::graph::ImportContext::layers), its files' folder, the URI its parent named it by
			uf::stl::vector<std::shared_ptr<const uf::description::Description>> layers;
			uf::stl::string root, parentUri;
			// a graph's: whether the scene it is asked for in draws lightmaps, `light.lightmaps`, read on the main thread: the loader reads no scene
			bool sceneLightmaps = true;
			// what the loader built off the scene for its object, handed to the main thread and taken on asset:Load,
			// e.g. a model's uf::graph::Staged instance; null when the result belongs to the map or is the object's component
			std::shared_ptr<void> product;

			pod::Resolvable<uf::Entity> object;

			// what scripts and the console see of it: what it is, where from, and for what entity; not what loads it nor what it made
			static const uf::property::Table& properties();
		};
	}
}