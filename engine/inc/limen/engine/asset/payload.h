#pragma once

#include <limen/utils/resolvable/resolvable.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/string/ext.h>
#include <functional>
#include <memory>

namespace limen {
	class LIMEN_API Entity;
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

		struct LIMEN_API Payload {
			limen::asset::Type type = {};
			limen::stl::string filename = "";
			limen::stl::string mime = "";
			limen::stl::string hash = "";
			limen::stl::string uri = "";
			limen::stl::string selector = ""; // what of the file it is (`uri#selector`: a part an importer reads alone), "": all of it

			bool initialize = true;
			bool async = true;
			bool asComponent = false;
			bool fromFile = false; // a child file its entity's description lists: what it makes is identified by that file

			// a sound's: streamed rather than read whole, looped (-1: as its clip, or its track, says), its music channel
			struct { int8_t streamed = -1, loop = -1; int32_t layer = 1; } audio;
			// what loads it: its description layers (a graph's: limen::graph::ImportContext::layers), its files' folder, the URI its parent named it by
			limen::stl::vector<std::shared_ptr<const limen::description::Description>> layers;
			limen::stl::string root, parentUri;
			// a graph's: whether the scene it is asked for in draws lightmaps, `light.lightmaps`, read on the main thread: the loader reads no scene
			bool sceneLightmaps = true;
			// what the loader built off the scene for its object, handed to the main thread and taken on asset:Load,
			// e.g. a model's limen::graph::Staged instance; null when the result belongs to the map or is the object's component
			std::shared_ptr<void> product;

			pod::Resolvable<limen::Entity> object;

			// what scripts and the console see of it: what it is, where from, and for what entity; not what loads it nor what it made
			static const limen::property::Table& properties();
		};
	}
}