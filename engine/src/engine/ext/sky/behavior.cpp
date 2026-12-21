#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/graph/graph.h>
#include <uf/engine/procgen/sky.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/io/console.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>
#include "../nav/agent/behavior.h"
#include "../light/behavior.h"
#include "../scene/behavior.h"

#include <cmath>

UF_BEHAVIOR_REGISTER_CPP(ext::DaySkyBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::DaySkyBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	constexpr uint32_t SIZE = uf::procgen::SKY_SIZE;

	// the sky as of an hour: the cube map, the sun, the ambient light
	bool apply( uf::Object& self, ext::DaySkyBehavior::Metadata& metadata, float hour ) {
		const auto sky = uf::procgen::skyAt( hour );
		metadata.hour = hour;
		bool complete = true;

		// the cube map: each layer is a write of its own
		if ( uf::renderer::caps().regions && this->hasComponent<pod::Graph>() ) {
			auto& graph = this->getComponent<pod::Graph>();
			auto& resources = uf::graph::ofGraph<uf::graph::Resources>( graph );
			uf::stl::string key; { std::lock_guard<std::mutex> lock( *resources.mutex ); key = uf::graph::ofGraph<uf::graph::Scenery>( graph ).sky; } // (the scene's sky)
			if ( !key.empty() && resources.images.map.count( key ) && resources.images.map[key].texture ) {
				uf::stl::vector<uint8_t> pixels;
				uf::procgen::paintSky( SIZE, sky, pixels );
				auto& kept = resources.images.map[key].data.getPixels(); // (what an upload again is made from)
				if ( kept.size() == pixels.size() ) kept.assign( pixels.begin(), pixels.end() );
				const size_t layer = (size_t) SIZE * SIZE * 4;
				uf::Image face;
				for ( uint32_t i = 0; i < 6; ++i ) {
					face.loadFromBuffer( pod::Image::container_t( pixels.begin() + layer * i, pixels.begin() + layer * ( i + 1 ) ), { SIZE, SIZE }, 8, 4 );
					uf::renderer::updateTextureRegion( resources.images.map[key].texture, face, { 0, 0, SIZE, SIZE }, i );
				}
			} else complete = false;
		}

		// the sun (the moon when the sun has no light): the light travels from it
		if ( auto* sun = uf::scene::getCurrentScene().findByName( metadata.settings.sun ); sun && sun->hasComponent<ext::LightBehavior::Metadata>() ) {
			const bool moon = sky.moonPower > sky.sunPower;
			const auto& from = moon ? sky.moon : sky.sun;
			const pod::Vector3f forward = { -from.x, -from.y, -from.z };
			auto& transform = sun->getComponent<pod::Transform<>>();
			const pod::Vector3f axis = { -forward.y, forward.x, 0.0f }; // z x forward
			const float length = std::sqrt( axis.x * axis.x + axis.y * axis.y );
			transform.orientation = length < 0.0001f ? uf::quaternion::identity() : uf::quaternion::axisAngle( pod::Vector3f{ axis.x / length, axis.y / length, 0.0f }, std::acos( std::clamp( forward.z, -1.0f, 1.0f ) ) );
			auto& light = sun->getComponent<ext::LightBehavior::Metadata>();
			light.color = moon ? sky.moonColour : sky.sunColour;
			light.power = moon ? sky.moonPower : sky.sunPower;
			++ext::LightBehavior::revision;
		} else complete = false;

		if ( metadata.settings.ambient ) uf::scene::getCurrentScene().getComponent<ext::ExtSceneBehavior::Metadata>().light.ambient = sky.ambient;
		return complete;
	}
}

void ext::DaySkyBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::DaySkyBehavior::Metadata>();
	uf::description::load( self, metadata );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		uf::console::registerCommand( "sky", "The town's sky: `sky` (the hour it is made for), `sky fine|coarse` (a step of the fine one's or the coarse one's: the sky and the light are made again that often)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
			for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
				if ( !entity->hasComponent<ext::DaySkyBehavior::Metadata>() ) continue;
				auto& metadata = entity->getComponent<ext::DaySkyBehavior::Metadata>();
				if ( !arguments.empty() && ( arguments[0] == "fine" || arguments[0] == "coarse" ) ) { metadata.settings.fine = arguments[0] == "fine"; metadata.stepped = -1; }
				return FMT_FORMAT( "sky of the hour {:.2f}, {} (a step of {} hours)", metadata.hour, metadata.settings.fine ? "fine" : "coarse", metadata.settings.fine ? metadata.settings.fineStep : metadata.settings.step );
			}
			return "no sky behavior in the scene";
		});
	}
}
void ext::DaySkyBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::DaySkyBehavior::Metadata>();
	const float step = std::max( metadata.settings.fine ? metadata.settings.fineStep : metadata.settings.step, 0.001f );
	const float hour = ext::NavAgentBehavior::hour();
	const int64_t stepped = (int64_t) std::floor( hour / step );
	if ( stepped == metadata.stepped ) return;
	metadata.stepped = stepped;
	if ( !apply( self, metadata, stepped * step ) ) metadata.stepped = -1; // and again next tick
}
void ext::DaySkyBehavior::render( uf::Object& self ){}
void ext::DaySkyBehavior::destroy( uf::Object& self ){}
#undef this
const uf::property::Table& ext::DaySkyBehavior::Metadata::properties() {
	using Self = ext::DaySkyBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "day", {
		UF_PROPERTY( settings.sun, "day.sun", "sun light's name" ),
		UF_PROPERTY( settings.step, "day.step", "hours between sky updates" ).min( 0.001 ),
		UF_PROPERTY( settings.fineStep, "day.fineStep", "hours between updates when fine" ).min( 0.001 ),
		UF_PROPERTY( settings.fine, "day.fine", "use the fine step" ),
		UF_PROPERTY( settings.ambient, "day.ambient", "scene ambient from the sky" ),
	} );
	return table;
}
namespace {
	// what a change of one of its properties makes again: its sky, now
	void changed( uf::Entity& self, const uf::property::Property& ) { self.getComponent<ext::DaySkyBehavior::Metadata>().stepped = -1; }
	static uf::StaticInitialization daySkyProperties( []{ uf::property::bind<ext::DaySkyBehavior::Metadata>( ::changed ); } );
}
