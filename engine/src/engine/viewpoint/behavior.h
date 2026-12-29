#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/quaternion.h>

namespace limen { namespace record { class Writer; class Reader; } }

// the player sees from it while it is on (Source's point_viewcontrol: a waking body's eyes; a cut scene's camera): the scene's view is its,
// where it is, or fixed to a node of the model it is under (`node`: its parent's, an attachment's bone) at `offset`, turned by `turn`, as that
// node moves; `holds`: the player kept where it is meanwhile. Enable and Disable; the latest on is seen from (limen::viewpoint::current)
namespace limen {
	namespace ViewpointBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool on = false; // seen from, from its start
			bool holds = true; // the player held meanwhile
			limen::stl::string node; // the node of the model it is under it is fixed to; none: where it is
			pod::Vector3f offset = {}; // from that node, in its space
			pod::Quaternion<> turn = { 0, 0, 0, 1 }; // in that node's space

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// seen from, or no longer
		void set( limen::Object&, bool on );
	}
}
