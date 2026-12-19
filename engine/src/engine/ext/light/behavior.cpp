#include "behavior.h"
#include <uf/engine/description/description.h>
#include "../scene/behavior.h"
#include <cmath>
#include <limits>

#include <uf/utils/renderer/renderer.h>

#include <uf/utils/math/matrix.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

namespace {
	struct {
		size_t current = 0;
		uf::stl::vector<uf::Object*> lights;
	} roundRobin;
	// box projection like the engine's others: depth 0-1, y up
	pod::Matrix4f orthographicBox( float half, float depth ) {
		pod::Matrix4f m = uf::matrix::identity();
		m(0,0) = 1.0f / half;
		m(1,1) = 1.0f / half;
		if ( uf::matrix::reverseInfiniteProjection ) {
			m(2,2) = -1.0f / depth;
			m(2,3) = 1.0f;
		} else {
			m(2,2) = 1.0f / depth;
		}
		return m;
	}
	// sun cascades: a box about the eye as wide as the reach, snapped to shadow map texels so shadows don't crawl; or, given `world`, each the box that holds it
	void updateCascades( const uf::stl::vector<float>& cascades, uf::Camera& camera, const pod::Transform<>& lightTransform, size_t resolution, const pod::AABB* world ) {
		auto& scene = uf::scene::getCurrentScene();
		const pod::Vector3f eye = uf::transform::flatten( scene.getCamera( scene.getController() ).getTransform() ).position;
		const pod::Quaternion<> orientation = uf::transform::flatten( lightTransform ).orientation;
		const pod::Vector3f forward = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 0, 1 } ) );
		const pod::Vector3f right = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 1, 0, 0 } ) );
		const pod::Vector3f up = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );
		if ( world ) {
			// (its corners across, up and along the light: a square as wide as the wider, from in front of the nearest to past the furthest)
			pod::Vector3f lo = { INFINITY, INFINITY, INFINITY }, hi = { -INFINITY, -INFINITY, -INFINITY };
			for ( int i = 0; i < 8; ++i ) {
				const pod::Vector3f corner = { i & 1 ? world->max.x : world->min.x, i & 2 ? world->max.y : world->min.y, i & 4 ? world->max.z : world->min.z };
				const pod::Vector3f at = { uf::vector::dot( corner, right ), uf::vector::dot( corner, up ), uf::vector::dot( corner, forward ) };
				lo = uf::vector::min( lo, at ); hi = uf::vector::max( hi, at );
			}
			const float half = std::max( hi.x - lo.x, hi.y - lo.y ) * 0.5f * 1.02f + 0.01f;
			const float margin = 1.0f;
			pod::Transform<> view = {};
			view.position = right * ( ( lo.x + hi.x ) * 0.5f ) + up * ( ( lo.y + hi.y ) * 0.5f ) + forward * ( lo.z - margin );
			view.orientation = orientation;
			for ( size_t i = 0; i < cascades.size() && i < uf::camera::maxViews; ++i ) {
				camera.setView( uf::matrix::inverse( uf::transform::model( view, false ) ), i );
				camera.setProjection( orthographicBox( half, hi.z - lo.z + 2.0f * margin ), i );
			}
			return;
		}

		for ( size_t i = 0; i < cascades.size() && i < uf::camera::maxViews; ++i ) {
			const float half = cascades[i] * 1.02f;
			const float texel = 2.0f * half / std::max<size_t>( resolution, 1 );
			const float margin = std::max( cascades[i] * 2.0f, 80.0f );
			float x = std::floor( uf::vector::dot( eye, right ) / texel ) * texel;
			float y = std::floor( uf::vector::dot( eye, up ) / texel ) * texel;
			const float z = uf::vector::dot( eye, forward );

			pod::Transform<> view = {};
			view.position = right * x + up * y + forward * z - forward * ( margin + half );
			view.orientation = orientation;
			camera.setView( uf::matrix::inverse( uf::transform::model( view, false ) ), i );
			camera.setProjection( orthographicBox( half, margin + 2.0f * half ), i );
		}
	}

	const pod::Quaternion<> rotations[6] = {
		uf::quaternion::axisAngle( { 0, 1, 0 }, 1 * 1.57079633f ), // right
		uf::quaternion::axisAngle( { 0, 1, 0 }, 3 * 1.57079633f ), // left
		uf::quaternion::axisAngle( { 1, 0, 0 }, 3 * 1.57079633f ), // down
		uf::quaternion::axisAngle( { 1, 0, 0 }, 1 * 1.57079633f ), // up
		uf::quaternion::axisAngle( { 0, 1, 0 }, 0 * 1.57079633f ), // front
		uf::quaternion::axisAngle( { 0, 1, 0 }, 2 * 1.57079633f ), // back
	};
}

std::atomic<size_t> ext::LightBehavior::revision{ 0 };
uf::stl::vector<size_t> ext::LightBehavior::chooseRedraws( const uf::stl::vector<ShadowCandidate>& candidates, size_t budget, uint64_t now, uint64_t starve ) {
	uf::stl::vector<const ShadowCandidate*> wanted;
	for ( auto& candidate : candidates ) if ( candidate.never || candidate.dirty ) wanted.emplace_back( &candidate );
	// never drawn first, then starved longest first, the rest nearest first
	const auto starved = [&]( const ShadowCandidate* c ) { return !c->never && c->drawn + starve <= now; };
	std::stable_sort( wanted.begin(), wanted.end(), [&]( const ShadowCandidate* l, const ShadowCandidate* r ) {
		if ( l->never != r->never ) return l->never;
		const bool sl = starved( l ), sr = starved( r );
		if ( sl != sr ) return sl;
		return sl && l->drawn < r->drawn;
	} );
	uf::stl::vector<size_t> out;
	for ( auto* candidate : wanted ) {
		if ( out.size() >= budget ) break;
		out.emplace_back( candidate->index );
	}
	return out;
}
// a sun that stays, while a bake goes on: the world's box its map is of (the scene's shadow.world); else none (min over max)
pod::AABB ext::LightBehavior::bakesTheWorld( uf::Entity& self ) {
	constexpr float big = std::numeric_limits<float>::max();
	pod::AABB none{ .min = { big, big, big }, .max = { -big, -big, -big } };
	auto& metadata = self.getComponent<ext::LightBehavior::Metadata>();
	if ( metadata.type != 4 ) return none;
	auto& scene = uf::scene::getCurrentScene();
	if ( !scene.hasComponent<ext::ExtSceneBehavior::Metadata>() ) return none;
	const auto& world = scene.getComponent<ext::ExtSceneBehavior::Metadata>().shadow.world;
	if ( !world.covers || world.min.x >= world.max.x ) return none; // (not known yet: no box)
	return { world.min, world.max };
}
// same arithmetic as updateCascades: each cascade's place in whole texels, and along the light in eighths of its width
uint64_t ext::LightBehavior::cascadeKey( const uf::stl::vector<float>& cascades, const pod::Quaternion<>& orientation, const pod::Vector3f& eye, size_t resolution, const pod::AABB* world ) {
	const pod::Vector3f forward = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 0, 1 } ) );
	const pod::Vector3f right = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 1, 0, 0 } ) );
	const pod::Vector3f up = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );
	uint64_t key = uf::algo::fnv_constants<uint64_t>::basis;
	const auto mix = [&]( int64_t value ) { key = uf::algo::fnv1a<uint64_t>( value, key ); };
	if ( world ) {
		// (the box, to a centimetre, and which way the light faces it)
		for ( const float value : { world->min.x, world->min.y, world->min.z, world->max.x, world->max.y, world->max.z } ) mix( int64_t( std::floor( value * 100.0f ) ) );
		for ( const float value : { forward.x, forward.y, forward.z, up.x, up.y, up.z } ) mix( int64_t( std::floor( value * 65536.0f ) ) );
		return key;
	}
	for ( size_t i = 0; i < cascades.size() && i < uf::camera::maxViews; ++i ) {
		const float half = cascades[i] * 1.02f;
		const float texel = 2.0f * half / std::max<size_t>( resolution, 1 );
		mix( int64_t( std::floor( uf::vector::dot( eye, right ) / texel ) ) );
		mix( int64_t( std::floor( uf::vector::dot( eye, up ) / texel ) ) );
		mix( int64_t( std::floor( uf::vector::dot( eye, forward ) / ( half * 0.125f ) ) ) );
	}
	return key;
}
UF_BEHAVIOR_REGISTER_CPP(ext::LightBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::LightBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)
// views of the shadow map: a sun's cascades about the eye, a point's six faces
void ext::LightBehavior::updateViews( uf::Entity& self ) {
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	if ( !metadata.map.enabled || metadata.renderer.external ) return;
	auto& camera = this->getComponent<uf::Camera>();
	auto& pod = camera.data();
	pod.views = 6;
	// a sun
	if ( metadata.cast && std::abs(metadata.type) == 4 ) {
		pod.views = metadata.cascades.size();
		const pod::AABB world = ext::LightBehavior::bakesTheWorld( self );
		::updateCascades( metadata.cascades, camera, this->getComponent<pod::Transform<>>(), metadata.map.size.x, world.min.x <= world.max.x ? &world : NULL );
	// omni light
	} else if ( metadata.cast && std::abs(metadata.type) == 1 ) {
		auto transform = camera.getTransform();
		for ( size_t i = 0; i < 6; ++i ) {
			transform.orientation = ::rotations[i];
			auto model = uf::transform::model( transform, false );
			camera.setView( uf::matrix::inverse( model ), i );
		}
	}
}
bool ext::LightBehavior::scheduled( uf::Entity& self ) {
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	bool due = false;
	// round robin: when it is the light's turn
	if ( metadata.renderer.mode == "round robin" ) {
		due = ::roundRobin.current < ::roundRobin.lights.size() && ::roundRobin.lights[::roundRobin.current] == this;
	// only if the light is used
	} else if ( metadata.renderer.mode == "occlusion" ) {
		due = metadata.renderer.rendered;
	// light baking, but sadly re-bakes every time the command buffer is recorded
	} else if ( metadata.renderer.mode == "once" ) {
		due = !metadata.renderer.rendered;
		metadata.renderer.rendered = true;
	}
	if ( due ) ext::LightBehavior::updateViews( self ); // (skipped if we're handling the camera view matrix position ourselves)
	return due;
}
namespace {
	// its shadow map (the backend's, see uf::renderer::Shadow), when it casts shadows and the renderer draws them (not where its shading traces rays: those are its
	// shadows): decided at its start and again with another renderer (a swap, a restart with another setting)
	void shadowMap( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
		auto& transform = this->getComponent<pod::Transform<>>();
		auto& camera = this->getComponent<uf::Camera>();
		// (none where the scene casts none: what it says of itself kept)
		auto& scene = uf::scene::getCurrentScene();
		metadata.cast = metadata.shadows && !( scene.hasComponent<ext::ExtSceneBehavior::Metadata>() && !scene.getComponent<ext::ExtSceneBehavior::Metadata>().shadow.enabled );
		if ( !metadata.cast || !uf::renderer::caps().shadows || uf::renderer::traces() ) {
			metadata.map.enabled = false;
			::roundRobin.lights.erase( std::remove( ::roundRobin.lights.begin(), ::roundRobin.lights.end(), this ), ::roundRobin.lights.end() );
			::roundRobin.current = 0;
			return;
		}
		if ( metadata.map.enabled ) return;
		auto& cameraTransform = camera.getTransform();
		cameraTransform.reference = &transform;
		camera.setStereoscopic(false);
		
		if ( std::find( ::roundRobin.lights.begin(), ::roundRobin.lights.end(), this ) == ::roundRobin.lights.end() ) ::roundRobin.lights.emplace_back(this);

		// its shadow map is the backend's (uf::renderer::Shadow, which the scene gives it each frame), drawn from the light's camera: a point's six faces of 90 degrees,
		// a sun's map for each cascade (their cameras made as the eye moves: updateCascades), a spot's one of its fov
		const bool directional = metadata.type == 4, point = metadata.type == 1;
		size_t views = 1;
		if ( point ) views = 6;
		else if ( directional ) views = std::clamp<size_t>( metadata.cascades.size(), 1, uf::camera::maxViews );

		const float fov = ( point ? 90.0f : metadata.fov ) * (3.14159265358f / 180.0f);
		const pod::Vector2ui size = metadata.resolution.x && metadata.resolution.y ? metadata.resolution : pod::Vector2ui{ uf::renderer::settings::width, uf::renderer::settings::height };
		if ( directional ) {
			camera.data().views = views;
			for ( size_t i = 0; i < views; ++i ) camera.setProjection( ::orthographicBox( 10.0f, 100.0f ), i );
		} else {
			camera.setProjection( uf::matrix::perspective( fov, (float) size.x / (float) size.y, metadata.planes.x, metadata.planes.y ) );
			camera.update();
		}

		metadata.map.enabled = true;
		metadata.map.views = views;
		metadata.map.size = size;
	}
	// what a change of one of its properties makes again
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::LightBehavior::Metadata>();
		if ( property.changes & ext::LightBehavior::REACH ) { metadata.reached(); ++ext::LightBehavior::revision; }
		if ( !( property.changes & ext::LightBehavior::MAP ) ) return;
		metadata.map.enabled = false;
		::shadowMap( self );
		metadata.drawn.dirty = true;
		++ext::LightBehavior::revision;
	}
}
void ext::LightBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	++ext::LightBehavior::revision;
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& camera = this->getComponent<uf::Camera>();
	auto& scene = uf::scene::getCurrentScene();

	// a restart: its map went with the renderer's casters, drawn again by the next
	this->addHook( "renderer:Lost", [&](){ metadata.drawn = {}; metadata.renderer.rendered = false; });
	this->addHook( "renderer:Gained", [&](){ ::shadowMap( self ); }); // (another one may draw shadows where the last did not, or not)
	// one turn of the round robin a frame, bound once for the scene
	static size_t roundRobinScene = 0;
	if ( roundRobinScene != scene.getUid() ) {
		roundRobinScene = scene.getUid();
		scene.addHook("game:Frame.Start", [&]( ext::json::Value& payload ){
			if ( ++::roundRobin.current >= ::roundRobin.lights.size() ) ::roundRobin.current = 0;
		});
	}

	uf::description::load( self, metadata );

	metadata.reached();
	if ( metadata.type == 1 ) transform.orientation = uf::quaternion::identity(); // (a point light looks every way)
	::shadowMap( self );
}
void ext::LightBehavior::tick( uf::Object& self ) {
	// nothing a frame: its shadow map is drawn when the scene says (ext::LightBehavior::scheduled, and the scene's choice of the ones in range), asleep until woken
	this->sleepAt( uf::scene::SLEEP_LIGHT, this->wakeToken() );
}
static uf::StaticInitialization LightBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::LightBehavior::tick, uf::scene::SLEEP_LIGHT ); } );
void ext::LightBehavior::render( uf::Object& self ){}
void ext::LightBehavior::destroy( uf::Object& self ){

	::roundRobin.lights.erase(std::remove(::roundRobin.lights.begin(), ::roundRobin.lights.end(), this), ::roundRobin.lights.end());
	::roundRobin.current = 0;
	++ext::LightBehavior::revision;
}
const uf::property::Table& ext::LightBehavior::Metadata::properties() {
	using Self = ext::LightBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "light", {
		UF_PROPERTY( type, "light.type", "type" ).named( { { "point", 1 }, { "spot", 2 }, { "directional", 4 }, { "sun", 4 } } ).effects( MAP ),
		UF_PROPERTY( color, "light.color", "colour" ),
		UF_PROPERTY( power, "light.power", "brightness" ).min( 0 ),
		UF_PROPERTY( level, "light.level", "current power scale; 0 = off, 1 = full" ).min( 0 ).derive(),
		UF_PROPERTY( range, "light.range", "reach; 0 = from its planes" ).min( 0 ).effects( REACH ),
		UF_PROPERTY( planes, "light.radius", "shadow near/far planes; far 0 = infinite" ).effects( MAP | REACH ),
		UF_PROPERTY( attenuation, "light.attenuation", "falloff: constant, linear, quadratic; all 0 = engine's" ),
		UF_PROPERTY( fov, "light.fov", "spot shadow FOV, degrees" ).range( 1, 179 ).effects( MAP ),
		UF_PROPERTY( coneOuter, "light.cone.outer", "spot outer cone, degrees from axis" ).range( 0, 180 ),
		UF_PROPERTY( coneInner, "light.cone.inner", "spot inner cone (full light), degrees" ).range( 0, 180 ),
		UF_PROPERTY( coneExponent, "light.cone.exponent", "spot falloff between cones" ).min( 0 ),
		UF_PROPERTY( spread, "light.spread", "sun angular size, degrees (softer shadows)" ).range( 0, 45 ),
		UF_PROPERTY( shadows, "light.shadows", "casts shadows" ).effects( MAP ),
		UF_PROPERTY( cascades, "light.cascades", "sun shadow cascades, metres from the eye" ).effects( MAP ),
		UF_PROPERTY( resolution, "light.resolution", "shadow map size; 0 = renderer's" ).effects( MAP ),
		UF_PROPERTY( bias, "light.bias.shader", "shader shadow bias" ),
		UF_PROPERTY( map.constant, "light.bias.constant", "depth bias" ).effects( MAP ),
		UF_PROPERTY( map.slope, "light.bias.slope", "slope depth bias" ).effects( MAP ),
		UF_PROPERTY( map.clamp, "light.bias.clamp", "depth bias clamp" ).effects( MAP ),
		UF_PROPERTY( dynamic, "light.dynamic", "moves; not baked" ),
		UF_PROPERTY( global, "light.global", "lights everything, wherever it is" ),
		UF_PROPERTY( renderer.mode, "system.renderer.mode", "when the shadow map is drawn" ).among( { "in-range", "round robin", "once", "occlusion" } ).effects( MAP ),
		UF_PROPERTY( renderer.external, "light.external update", "shadow cameras moved externally" ),
	} );
	return table;
}
namespace {
	// what an older file says, as the table reads it: a number for a square map; its cone, where it says its fov and not its cone (half of it, and three
	// quarters of that within). Of what the file says itself: one that says no fov keeps its prefab's cone
	void upgrade( ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "light" ) || !json["light"].is_object() ) return;
		auto& light = json["light"];
		if ( light.contains( "resolution" ) && light["resolution"].is_number() ) {
			const auto r = light["resolution"].as<uint32_t>();
			light["resolution"] = ext::json::Value();
			light["resolution"].emplace_back( r );
			light["resolution"].emplace_back( r );
		}
		if ( light.contains( "bias" ) && !light["bias"].is_object() ) ( (ext::json::base_value&) light ).erase( "bias" ); // (an importer's number: said nothing of these)
		const bool fov = light.contains( "fov" ) && light["fov"].is_number();
		const bool cone = light.contains( "cone" ) && light["cone"].is_object();
		if ( fov && ( !cone || !light["cone"].contains( "outer" ) ) ) light["cone"]["outer"] = light["fov"].as<float>( 90.0f ) * 0.5f;
		if ( light.contains( "cone" ) && light["cone"].is_object() && light["cone"].contains( "outer" ) && !light["cone"].contains( "inner" ) ) light["cone"]["inner"] = light["cone"]["outer"].as<float>() * 0.75f;
	}
	static uf::StaticInitialization lightProperties( []{ uf::property::bind<ext::LightBehavior::Metadata>( ::changed, ::upgrade ); } );
}
#undef this

// yikes
#include <uf/ext/lua/component.h>
// bound by the Lua C API (native.h), as Sol had it (its hooks only here: nothing else hands this type to Lua); Sol named all
// four behaviors' metadata "Metadata", one global over the other, so there is no global, only the component
UF_LUA_NATIVE( ext::LightBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::LightBehavior::Metadata)
namespace {
	static uf::StaticInitialization nativeLightBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::LightBehavior::Metadata>( ext::lua::state.lua_state(), "LightBehavior::Metadata" )
				.field<&ext::LightBehavior::Metadata::color>( "color" )
				.field<&ext::LightBehavior::Metadata::power>( "power" )
				.field<&ext::LightBehavior::Metadata::level>( "level" )
				.field<&ext::LightBehavior::Metadata::bias>( "bias" )
				.field<&ext::LightBehavior::Metadata::shadows>( "shadows" )
				.field<&ext::LightBehavior::Metadata::type>( "type" )
				.field<&ext::LightBehavior::Metadata::coneOuter>( "coneOuter" )
				.field<&ext::LightBehavior::Metadata::coneInner>( "coneInner" )
				.field<&ext::LightBehavior::Metadata::coneExponent>( "coneExponent" )
				.field<&ext::LightBehavior::Metadata::global>( "global" )
				.field<&ext::LightBehavior::Metadata::dynamic>( "dynamic" )
				.field<&ext::LightBehavior::Metadata::fov>( "fov" )
				.field<&ext::LightBehavior::Metadata::spread>( "spread" )
				.field<&ext::LightBehavior::Metadata::radius>( "radius" )
				.done();
		} );
	} );
}
