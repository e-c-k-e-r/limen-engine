#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/graph/graph.h>
#include <limen/engine/procgen/sky.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/io/console.h>
#include <limen/utils/singletons/pre_main.h>
#include <limen/engine/property/entity.h>
#include "../nav/agent/behavior.h"
#include "../light/behavior.h"
#include "../scene/ext_behavior.h"

#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::DaySkyBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::DaySkyBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	constexpr uint32_t SIZE = limen::procgen::SKY_SIZE;

	// the sky as of an hour: the cube map, the sun, the ambient light
	bool apply( limen::Object& self, limen::DaySkyBehavior::State& metadata, float hour ) {
		const auto sky = limen::procgen::skyAt( hour );
		metadata.hour = hour;
		bool complete = true;

		// the cube map, a region write per layer
		if ( limen::renderer::caps().regions && limen::graph::instanceOf( std::as_const( self ) ) ) {
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( self );
			limen::stl::string key; { std::lock_guard<std::mutex> lock( *resources.mutex ); key = limen::graph::ofHolder<limen::graph::Scenery>( self ).sky; } // the scene's sky
			if ( !key.empty() && resources.images.map.count( key ) && resources.images.map[key].texture ) {
				limen::stl::vector<uint8_t> pixels;
				limen::procgen::paintSky( SIZE, sky, pixels );
				auto& cpuPixels = resources.images.map[key].data.pixels; // a reupload's source
				if ( cpuPixels.size() == pixels.size() ) cpuPixels.assign( pixels.begin(), pixels.end() );
				const size_t layer = (size_t) SIZE * SIZE * 4;
				pod::Image face;
				for ( uint32_t i = 0; i < 6; ++i ) {
					limen::image::load( face, pod::Image::container_t( pixels.begin() + layer * i, pixels.begin() + layer * ( i + 1 ) ), { SIZE, SIZE }, 8, 4 );
					limen::renderer::updateTextureRegion( resources.images.map[key].texture, face, { 0, 0, SIZE, SIZE }, i );
				}
			} else complete = false;
		}

		// the sun, or the moon when brighter; the light points away from it
		if ( auto* sun = limen::scene::current().findByName( metadata.settings.sun ); sun && sun->hasComponent<limen::LightBehavior::State>() ) {
			const bool moon = sky.moonPower > sky.sunPower;
			const auto& from = moon ? sky.moon : sky.sun;
			const pod::Vector3f forward = { -from.x, -from.y, -from.z };
			auto& transform = sun->getComponent<pod::Transform<>>();
			const pod::Vector3f axis = { -forward.y, forward.x, 0.0f }; // z x forward
			const float length = std::sqrt( axis.x * axis.x + axis.y * axis.y );
			transform.orientation = length < 0.0001f ? limen::quaternion::identity() : limen::quaternion::axisAngle( pod::Vector3f{ axis.x / length, axis.y / length, 0.0f }, std::acos( std::clamp( forward.z, -1.0f, 1.0f ) ) );
			auto& light = sun->getComponent<limen::LightBehavior::State>();
			light.color = moon ? sky.moonColour : sky.sunColour;
			light.power = moon ? sky.moonPower : sky.sunPower;
			++limen::LightBehavior::revision;
		} else complete = false;

		if ( metadata.settings.ambient ) limen::scene::current().getComponent<limen::ExtSceneBehavior::State>().light.ambient = sky.ambient;
		return complete;
	}
}

void limen::DaySkyBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::DaySkyBehavior::State>();
	limen::description::load( self, metadata );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		limen::console::registerCommand( "sky", "The town's sky: `sky` (the hour it is made for), `sky fine|coarse` (a step of the fine one's or the coarse one's: the sky and the light are made again that often)", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			for ( auto* entity : limen::scene::current().getGraph() ) {
				if ( !entity->hasComponent<limen::DaySkyBehavior::State>() ) continue;
				auto& metadata = entity->getComponent<limen::DaySkyBehavior::State>();
				if ( !arguments.empty() && ( arguments[0] == "fine" || arguments[0] == "coarse" ) ) { metadata.settings.fine = arguments[0] == "fine"; metadata.stepped = -1; }
				return FMT_FORMAT( "sky of the hour {:.2f}, {} (a step of {} hours)", metadata.hour, metadata.settings.fine ? "fine" : "coarse", metadata.settings.fine ? metadata.settings.fineStep : metadata.settings.step );
			}
			return "no sky behavior in the scene";
		});
	}
}
void limen::DaySkyBehavior::tick( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::DaySkyBehavior::State>();
	const float step = std::max( metadata.settings.fine ? metadata.settings.fineStep : metadata.settings.step, 0.001f );
	const float hour = limen::NavAgentBehavior::hour();
	const int64_t stepped = (int64_t) std::floor( hour / step );
	if ( stepped == metadata.stepped ) return;
	metadata.stepped = stepped;
	if ( !apply( self, metadata, stepped * step ) ) metadata.stepped = -1; // and again next tick
}
void limen::DaySkyBehavior::render( limen::Object& self ){}
void limen::DaySkyBehavior::destroy( limen::Object& self ){}
#undef this
const limen::property::Table& limen::DaySkyBehavior::State::properties() {
	using Self = limen::DaySkyBehavior::State;
	static const auto table = limen::property::table<Self>( "day", {
		LIMEN_PROPERTY( settings.sun, "day.sun", "sun light's name" ),
		LIMEN_PROPERTY( settings.step, "day.step", "hours between sky updates" ).min( 0.001 ),
		LIMEN_PROPERTY( settings.fineStep, "day.fineStep", "hours between updates when fine" ).min( 0.001 ),
		LIMEN_PROPERTY( settings.fine, "day.fine", "use the fine step" ),
		LIMEN_PROPERTY( settings.ambient, "day.ambient", "scene ambient from the sky" ),
	} );
	return table;
}
namespace {
	// a property change repaints its sky now
	void changed( limen::Entity& self, const limen::property::Property& ) { self.getComponent<limen::DaySkyBehavior::State>().stepped = -1; }
	static limen::StaticInitialization daySkyProperties( []{ limen::property::bind<limen::DaySkyBehavior::State>( ::changed ); } );
}
