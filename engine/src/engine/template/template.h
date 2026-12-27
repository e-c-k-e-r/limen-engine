#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/ext/json/json.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>

namespace limen { namespace record { class Writer; class Reader; } }

// what a template makes: descriptions of entities placed about it, made again by I/O where it is or where a maker is, each a spawn a save keeps;
// the map's own entities it was made from taken out as the scene starts unless kept; names kept, or each making's own when they link to each other;
// each under the one its parent names as it is made, where it is (Source's point_template, SpawnHierarchicalList). A maker makes a template's entities at its own place, sent off at a speed (Source's env_entity_maker)
namespace limen {
	namespace TemplateBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<ext::json::Value> entities; // descriptions, each transform in its own space
			limen::stl::vector<limen::stl::string> parents; // by entity: the name of what it goes under as it is made, one of its own or another; "" none
			limen::stl::vector<limen::stl::string> originals; // the map's entities it was made from, by name: taken out as it starts
			bool keep = false; // the originals stay
			bool names = false; // names as described, else a making's own (name&0001) when they link to each other

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// its entities made placed about `at` (world) as they are about it; what was made
		limen::stl::vector<limen::Object*> LIMEN_API make( limen::Object& self, const pod::Transform<>& at );
	}
	namespace MakerBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string from = ""; // the template, by name
			pod::Vector3f velocity = {}; // what it makes is sent off at, in its own space, m/s
			float spread = 0.0f; // and as far off it at random, 0 to 1

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
