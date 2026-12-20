#pragma once
#if UF_USE_VALVE
#include <uf/config.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/shapes.h>

namespace ext {
	namespace valve {
		// a Source entity as the engine's classes (a Mover, a Button, a Rotator, a Brush, a relay, a Trigger, a Filter, a path's node or follower): their
		// properties, the behaviors that take them and its body, written into its node from its keys (`valve`): Source's units, flags and defaults made the
		// engine's, once. `bounds`: its brush model's (Source's units and axes, about its origin; none: a Mover measures its body), what its body is where it
		// has no faces to be made of (a door of nodraw), and a trigger's always. `touched`: its brush is of tools/toolstrigger (a Trigger, where it is no
		// other class). A door that starts open is put there (its node's pose). False: it is none of them
		bool UF_API describeClass( pod::Graph& graph, pod::Node& node, const pod::AABB* bounds = NULL, bool touched = false );
		// whether a classname is one describeClass makes something of
		bool UF_API describesClass( const uf::stl::string& classname );
		// what else a Source entity is to the engine, past its classes: its name, outputs (links) and ID (io), the body of a prop (moved only by what hits
		// it, how heavy, whether it is held) or of a brush that stands, a dynamic prop that plays a sequence (an animated model of its own) and a hostage (a
		// character), a light's kind, cone and facing (its graph's light), the sky camera (a SkyCamera), what is of the 3D sky, its ambient cube: written
		// into its node (and its graph's light) from its keys, once (run again, it writes the same)
		void UF_API describeEntity( pod::Graph& graph, int32_t index );
		// a brush's material that makes it a Trigger where it is no other class
		constexpr const char* TRIGGER_MATERIAL = "tools/toolstrigger";
	}
}
#endif
