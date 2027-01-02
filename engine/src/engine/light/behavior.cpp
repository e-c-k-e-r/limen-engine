#include <limen/engine/light/behavior.h>
#include <limen/engine/description/description.h>
#include "../scene/ext_behavior.h"
#include <cmath>
#include <limits>

#include <limen/utils/renderer/renderer.h>

#include <limen/utils/math/matrix.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>

namespace {
	struct {
		size_t current = 0;
		limen::stl::vector<limen::Object*> lights;
	} roundRobin;
	// box projection like the engine's others: depth 0-1, y up
	pod::Matrix4f orthographicBox( float half, float depth ) {
		pod::Matrix4f m = limen::matrix::identity();
		m(0,0) = 1.0f / half;
		m(1,1) = 1.0f / half;
		if ( limen::matrix::reverseInfiniteProjection ) {
			m(2,2) = -1.0f / depth;
			m(2,3) = 1.0f;
		} else {
			m(2,2) = 1.0f / depth;
		}
		return m;
	}
	// sun cascades: a box about the eye as wide as the reach, snapped to shadow map texels so shadows don't crawl; or, given `world`, each fitting that box
	void updateCascades( const limen::stl::vector<float>& cascades, pod::Camera& camera, const pod::Transform<>& lightTransform, size_t resolution, const pod::AABB* world ) {
		auto& scene = limen::scene::current();
		const pod::Vector3f eye = limen::transform::flatten( scene.getCamera( scene.getController() ).transform ).position;
		const pod::Quaternion<> orientation = limen::transform::flatten( lightTransform ).orientation;
		const pod::Vector3f forward = limen::vector::normalize( limen::quaternion::rotate( orientation, pod::Vector3f{ 0, 0, 1 } ) );
		const pod::Vector3f right = limen::vector::normalize( limen::quaternion::rotate( orientation, pod::Vector3f{ 1, 0, 0 } ) );
		const pod::Vector3f up = limen::vector::normalize( limen::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );
		if ( world ) {
			// its corners in light space: a square as wide as the wider side, from before the nearest to past the furthest
			pod::Vector3f lo = { INFINITY, INFINITY, INFINITY }, hi = { -INFINITY, -INFINITY, -INFINITY };
			for ( int i = 0; i < 8; ++i ) {
				const pod::Vector3f corner = { i & 1 ? world->max.x : world->min.x, i & 2 ? world->max.y : world->min.y, i & 4 ? world->max.z : world->min.z };
				const pod::Vector3f at = { limen::vector::dot( corner, right ), limen::vector::dot( corner, up ), limen::vector::dot( corner, forward ) };
				lo = limen::vector::min( lo, at ); hi = limen::vector::max( hi, at );
			}
			const float half = std::max( hi.x - lo.x, hi.y - lo.y ) * 0.5f * 1.02f + 0.01f;
			const float margin = 1.0f;
			pod::Transform<> view = {};
			view.position = right * ( ( lo.x + hi.x ) * 0.5f ) + up * ( ( lo.y + hi.y ) * 0.5f ) + forward * ( lo.z - margin );
			view.orientation = orientation;
			for ( size_t i = 0; i < cascades.size() && i < limen::camera::maxViews; ++i ) {
				limen::camera::view( camera, limen::matrix::inverse( limen::transform::model( view, false ) ), i );
				limen::camera::projection( camera, orthographicBox( half, hi.z - lo.z + 2.0f * margin ), i );
			}
			return;
		}

		for ( size_t i = 0; i < cascades.size() && i < limen::camera::maxViews; ++i ) {
			const float half = cascades[i] * 1.02f;
			const float texel = 2.0f * half / std::max<size_t>( resolution, 1 );
			const float margin = std::max( cascades[i] * 2.0f, 80.0f );
			float x = std::floor( limen::vector::dot( eye, right ) / texel ) * texel;
			float y = std::floor( limen::vector::dot( eye, up ) / texel ) * texel;
			const float z = limen::vector::dot( eye, forward );

			pod::Transform<> view = {};
			view.position = right * x + up * y + forward * z - forward * ( margin + half );
			view.orientation = orientation;
			limen::camera::view( camera, limen::matrix::inverse( limen::transform::model( view, false ) ), i );
			limen::camera::projection( camera, orthographicBox( half, margin + 2.0f * half ), i );
		}
	}

	const pod::Quaternion<> rotations[6] = {
		limen::quaternion::axisAngle( { 0, 1, 0 }, 1 * 1.57079633f ), // right
		limen::quaternion::axisAngle( { 0, 1, 0 }, 3 * 1.57079633f ), // left
		limen::quaternion::axisAngle( { 1, 0, 0 }, 3 * 1.57079633f ), // down
		limen::quaternion::axisAngle( { 1, 0, 0 }, 1 * 1.57079633f ), // up
		limen::quaternion::axisAngle( { 0, 1, 0 }, 0 * 1.57079633f ), // front
		limen::quaternion::axisAngle( { 0, 1, 0 }, 2 * 1.57079633f ), // back
	};
}

std::atomic<size_t> limen::LightBehavior::revision{ 0 };
limen::stl::vector<size_t> limen::LightBehavior::chooseRedraws( const limen::stl::vector<ShadowCandidate>& candidates, size_t budget, uint64_t now, uint64_t starve ) {
	limen::stl::vector<const ShadowCandidate*> wanted;
	for ( auto& candidate : candidates ) if ( candidate.never || candidate.dirty ) wanted.emplace_back( &candidate );
	// never drawn first, then starved longest first, the rest nearest first
	const auto starved = [&]( const ShadowCandidate* c ) { return !c->never && c->drawn + starve <= now; };
	std::stable_sort( wanted.begin(), wanted.end(), [&]( const ShadowCandidate* l, const ShadowCandidate* r ) {
		if ( l->never != r->never ) return l->never;
		const bool sl = starved( l ), sr = starved( r );
		if ( sl != sr ) return sl;
		return sl && l->drawn < r->drawn;
	} );
	limen::stl::vector<size_t> out;
	for ( auto* candidate : wanted ) {
		if ( out.size() >= budget ) break;
		out.emplace_back( candidate->index );
	}
	return out;
}
// a static sun during a bake: the box its map covers, the scene's shadow.world; else an empty box, min over max
pod::AABB limen::LightBehavior::bakesTheWorld( limen::Entity& self ) {
	constexpr float big = std::numeric_limits<float>::max();
	pod::AABB none{ .min = { big, big, big }, .max = { -big, -big, -big } };
	auto& metadata = self.getComponent<limen::LightBehavior::State>();
	if ( metadata.type != DIRECTIONAL ) return none;
	auto& scene = limen::scene::current();
	if ( !scene.hasComponent<limen::ExtSceneBehavior::State>() ) return none;
	const auto& world = scene.getComponent<limen::ExtSceneBehavior::State>().shadow.world;
	if ( !world.covers || world.min.x >= world.max.x ) return none; // not known yet
	return { world.min, world.max };
}
// same arithmetic as updateCascades: each cascade's position in whole texels, and along the light in eighths of its width
uint64_t limen::LightBehavior::cascadeKey( const limen::stl::vector<float>& cascades, const pod::Quaternion<>& orientation, const pod::Vector3f& eye, size_t resolution, const pod::AABB* world ) {
	const pod::Vector3f forward = limen::vector::normalize( limen::quaternion::rotate( orientation, pod::Vector3f{ 0, 0, 1 } ) );
	const pod::Vector3f right = limen::vector::normalize( limen::quaternion::rotate( orientation, pod::Vector3f{ 1, 0, 0 } ) );
	const pod::Vector3f up = limen::vector::normalize( limen::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );
	uint64_t key = limen::algo::fnv_constants<uint64_t>::basis;
	const auto mix = [&]( int64_t value ) { key = limen::algo::fnv1a<uint64_t>( value, key ); };
	if ( world ) {
		// the box to a centimetre, and the light's facing
		for ( const float value : { world->min.x, world->min.y, world->min.z, world->max.x, world->max.y, world->max.z } ) mix( int64_t( std::floor( value * 100.0f ) ) );
		for ( const float value : { forward.x, forward.y, forward.z, up.x, up.y, up.z } ) mix( int64_t( std::floor( value * 65536.0f ) ) );
		return key;
	}
	for ( size_t i = 0; i < cascades.size() && i < limen::camera::maxViews; ++i ) {
		const float half = cascades[i] * 1.02f;
		const float texel = 2.0f * half / std::max<size_t>( resolution, 1 );
		mix( int64_t( std::floor( limen::vector::dot( eye, right ) / texel ) ) );
		mix( int64_t( std::floor( limen::vector::dot( eye, up ) / texel ) ) );
		mix( int64_t( std::floor( limen::vector::dot( eye, forward ) / ( half * 0.125f ) ) ) );
	}
	return key;
}
LIMEN_BEHAVIOR_REGISTER_CPP(limen::LightBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::LightBehavior, ticks = true, renders = false, thread = limen::thread::asyncThreadName)
#define this (&self)
// views of the shadow map: a sun's cascades about the eye, a point's six faces
void limen::LightBehavior::updateViews( limen::Entity& self ) {
	auto& metadata = this->getComponent<limen::LightBehavior::State>();
	if ( !metadata.map.enabled || metadata.renderer.external ) return;
	auto& camera = this->getComponent<pod::Camera>();
	camera.views = 6;
	// a sun
	if ( metadata.cast && std::abs(metadata.type) == DIRECTIONAL ) {
		camera.views = metadata.cascades.size();
		const pod::AABB world = limen::LightBehavior::bakesTheWorld( self );
		::updateCascades( metadata.cascades, camera, this->getComponent<pod::Transform<>>(), metadata.map.size.x, world.min.x <= world.max.x ? &world : NULL );
	// omni light
	} else if ( metadata.cast && std::abs(metadata.type) == POINT ) {
		auto transform = camera.transform;
		for ( size_t i = 0; i < 6; ++i ) {
			transform.orientation = ::rotations[i];
			auto model = limen::transform::model( transform, false );
			limen::camera::view( camera, limen::matrix::inverse( model ), i );
		}
	}
}
bool limen::LightBehavior::scheduled( limen::Entity& self ) {
	auto& metadata = this->getComponent<limen::LightBehavior::State>();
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
	if ( due ) limen::LightBehavior::updateViews( self ); // skipped if we're handling the camera view matrix position ourselves
	return due;
}
namespace {
	// its shadow map, see limen::renderer::Shadow, when it casts and the renderer rasterizes shadows; a ray traced renderer has its own
	// decided at start and again on a renderer swap or restart
	void shadowMap( limen::Object& self ) {
		auto& metadata = this->getComponent<limen::LightBehavior::State>();
		auto& transform = this->getComponent<pod::Transform<>>();
		auto& camera = this->getComponent<pod::Camera>();
		// none while the scene casts none; its own `shadows` is left as set
		auto& scene = limen::scene::current();
		metadata.cast = metadata.shadows && !( scene.hasComponent<limen::ExtSceneBehavior::State>() && !scene.getComponent<limen::ExtSceneBehavior::State>().shadow.enabled );
		if ( !metadata.cast || !limen::renderer::caps().shadows || limen::renderer::traces() ) {
			metadata.map.enabled = false;
			::roundRobin.lights.erase( std::remove( ::roundRobin.lights.begin(), ::roundRobin.lights.end(), this ), ::roundRobin.lights.end() );
			::roundRobin.current = 0;
			return;
		}
		if ( metadata.map.enabled ) return;
		auto& cameraTransform = camera.transform;
		cameraTransform.reference = &transform;
		camera.stereoscopic = false;
		
		if ( std::find( ::roundRobin.lights.begin(), ::roundRobin.lights.end(), this ) == ::roundRobin.lights.end() ) ::roundRobin.lights.emplace_back(this);

		// drawn from the light's camera: a point's six 90 degree faces, a sun's map per cascade, moved with the eye by updateCascades, a spot's one of its fov
		const bool directional = metadata.type == limen::LightBehavior::DIRECTIONAL, point = metadata.type == limen::LightBehavior::POINT;
		size_t views = 1;
		if ( point ) views = 6;
		else if ( directional ) views = std::clamp<size_t>( metadata.cascades.size(), 1, limen::camera::maxViews );

		const float fov = ( point ? 90.0f : metadata.fov ) * (3.14159265358f / 180.0f);
		const pod::Vector2ui size = metadata.resolution.x && metadata.resolution.y ? metadata.resolution : pod::Vector2ui{ limen::renderer::settings::width, limen::renderer::settings::height };
		if ( directional ) {
			camera.views = views;
			for ( size_t i = 0; i < views; ++i ) limen::camera::projection( camera, ::orthographicBox( 10.0f, 100.0f ), i );
		} else {
			limen::camera::projection( camera, limen::matrix::perspective( fov, (float) size.x / (float) size.y, metadata.planes.x, metadata.planes.y ) );
			limen::camera::update( camera );
		}

		metadata.map.enabled = true;
		metadata.map.views = views;
		metadata.map.size = size;
	}
	// a property change: its reach, its shadow map
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::LightBehavior::State>();
		if ( property.changes & limen::LightBehavior::REACH ) { limen::LightBehavior::reached( metadata ); ++limen::LightBehavior::revision; }
		if ( !( property.changes & limen::LightBehavior::MAP ) ) return;
		metadata.map.enabled = false;
		::shadowMap( self );
		metadata.drawn.dirty = true;
		++limen::LightBehavior::revision;
	}
}
void limen::LightBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::LightBehavior::State>();
	++limen::LightBehavior::revision;
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& camera = this->getComponent<pod::Camera>();
	auto& scene = limen::scene::current();

	// a restart drops its map with the renderer; the next one redraws it
	this->addHook( "renderer:Lost", [&](){ metadata.drawn = {}; metadata.renderer.rendered = false; });
	this->addHook( "renderer:Gained", [&](){ ::shadowMap( self ); }); // the new renderer may differ in drawing shadows
	// one turn of the round robin a frame, bound once for the scene
	static size_t roundRobinScene = 0;
	if ( roundRobinScene != scene.uid() ) {
		roundRobinScene = scene.uid();
		scene.addHook("game:Frame.Start", [&](){
			if ( ++::roundRobin.current >= ::roundRobin.lights.size() ) ::roundRobin.current = 0;
		});
	}

	limen::description::load( self, metadata );

	limen::LightBehavior::reached( metadata );
	if ( metadata.type == POINT ) transform.orientation = limen::quaternion::identity(); // a point light faces every way
	::shadowMap( self );
}
void limen::LightBehavior::tick( limen::Object& self ) {
	// no per-frame work: the scene schedules its shadow map, limen::LightBehavior::scheduled; asleep until woken
	this->sleepAt( limen::scene::SLEEP_LIGHT, this->wakeToken() );
}
static limen::init::Registration LightBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::LightBehavior::tick, limen::scene::SLEEP_LIGHT ); } );
void limen::LightBehavior::render( limen::Object& self ){}
void limen::LightBehavior::destroy( limen::Object& self ){

	::roundRobin.lights.erase(std::remove(::roundRobin.lights.begin(), ::roundRobin.lights.end(), this), ::roundRobin.lights.end());
	::roundRobin.current = 0;
	++limen::LightBehavior::revision;
}
float limen::LightBehavior::openingGlow( float depth, float width, float albedo ) {
	if ( !( depth > 0.0f ) || !( width > 0.0f ) || !( albedo > 0.0f ) ) return 0.0f;
	// the cross section: the light along the top (x 0..width at y depth, facing down), the sides x 0 and x width from the top down to the mouth at y 0
	constexpr int STRIPS = 16;
	struct Segment { pod::Vector2f a, b; };
	Segment sides[2 * STRIPS];
	for ( int k = 0; k < STRIPS; ++k ) {
		const float y0 = depth * ( 1.0f - float( k ) / STRIPS ), y1 = depth * ( 1.0f - float( k + 1 ) / STRIPS );
		sides[k] = { { 0.0f, y0 }, { 0.0f, y1 } };
		sides[STRIPS + k] = { { width, y0 }, { width, y1 } };
	}
	const Segment light = { { 0.0f, depth }, { width, depth } }, mouth = { { 0.0f, 0.0f }, { width, 0.0f } };
	const auto distance = []( const pod::Vector2f& p, const pod::Vector2f& q ) { return std::sqrt( ( p.x - q.x ) * ( p.x - q.x ) + ( p.y - q.y ) * ( p.y - q.y ) ); };
	// (what of i reaches j, by crossed strings)
	const auto view = [&]( const Segment& i, const Segment& j ) { return std::abs( distance( i.a, j.b ) + distance( i.b, j.a ) - distance( i.a, j.a ) - distance( i.b, j.b ) ) / ( 2.0f * distance( i.a, i.b ) ); };
	const float length = depth / STRIPS, rho = std::min( albedo, 0.99f );
	float fromLight[2 * STRIPS], toMouth[2 * STRIPS], between[2 * STRIPS][2 * STRIPS], sent[2 * STRIPS];
	for ( int i = 0; i < 2 * STRIPS; ++i ) {
		fromLight[i] = view( light, sides[i] ) * width; // (the light's flux, a unit a length of it, onto it)
		toMouth[i] = view( sides[i], mouth );
		for ( int j = 0; j < 2 * STRIPS; ++j ) between[i][j] = ( i < STRIPS ) == ( j < STRIPS ) ? 0.0f : view( sides[i], sides[j] );
		sent[i] = 0.0f;
	}
	// (what each sends, a length of it: what comes to it from the light and the other sides, times its albedo, until it settles)
	for ( int pass = 0; pass < 200; ++pass ) {
		for ( int i = 0; i < 2 * STRIPS; ++i ) {
			float comes = fromLight[i];
			for ( int j = 0; j < 2 * STRIPS; ++j ) comes += sent[j] * length * between[j][i];
			sent[i] = rho * comes / length;
		}
	}
	float out = 0.0f;
	for ( int i = 0; i < 2 * STRIPS; ++i ) out += sent[i] * length * toMouth[i];
	return out / width;
}
float limen::LightBehavior::wallGlow( float width, float length, float height, float albedo ) {
	if ( !( width > 0.0f ) || !( length > 0.0f ) || !( height > 0.0f ) || !( albedo > 0.0f ) ) return 0.0f;
	// the light in z 0 facing +z, x along the edge (-length/2 .. length/2), y 0 .. width from it; the wall in y 0 facing +y, z 0 .. height out
	const pod::Vector3f corners[4] = { { -0.5f * length, 0.0f, 0.0f }, { 0.5f * length, 0.0f, 0.0f }, { 0.5f * length, width, 0.0f }, { -0.5f * length, width, 0.0f } };
	constexpr int ALONG = 16, OUT = 32;
	double sum = 0.0;
	for ( int i = 0; i < ALONG; ++i ) for ( int k = 0; k < OUT; ++k ) {
		const pod::Vector3f at = { ( ( i + 0.5f ) / ALONG - 0.5f ) * length, 0.0f, ( k + 0.5f ) / OUT * height };
		// (Lambert's: the form factor of a polygon from a point, the angle each edge spans times the cosine of the plane it makes with the point's
		// normal, over 2 pi)
		pod::Vector3f total = { 0, 0, 0 };
		for ( int c = 0; c < 4; ++c ) {
			const pod::Vector3f a = limen::vector::normalize( corners[c] - at ), b = limen::vector::normalize( corners[( c + 1 ) % 4] - at );
			const pod::Vector3f n = limen::vector::cross( a, b );
			const float s = limen::vector::norm( n );
			if ( !( s > 1.0e-7f ) ) continue;
			total = total + n * ( std::acos( std::clamp( limen::vector::dot( a, b ), -1.0f, 1.0f ) ) / s );
		}
		sum += std::abs( total.y ) / ( 2.0 * 3.14159265358979 );
	}
	return float( std::min( albedo, 0.99f ) * sum / ( ALONG * OUT ) );
}
const limen::property::Table& limen::LightBehavior::State::properties() {
	using Self = limen::LightBehavior::State;
	static const auto table = limen::property::table<Self>( "light", {
		LIMEN_PROPERTY( type, "light.type", "type" ).named( { { "point", POINT }, { "spot", SPOT }, { "directional", DIRECTIONAL }, { "sun", DIRECTIONAL }, { "area", AREA } } ).effects( MAP ),
		LIMEN_PROPERTY( color, "light.color", "colour" ),
		LIMEN_PROPERTY( power, "light.power", "brightness" ).min( 0 ),
		LIMEN_PROPERTY( level, "light.level", "current power scale; 0 = off, 1 = full" ).min( 0 ).derive(),
		LIMEN_PROPERTY( range, "light.range", "reach; 0 = from its planes" ).min( 0 ).effects( REACH ),
		LIMEN_PROPERTY( planes, "light.radius", "shadow depth planes, reversed: [near, 0] reaches forever, [far, near] ends at far" ).effects( MAP | REACH ),
		LIMEN_PROPERTY( attenuation, "light.attenuation", "falloff: constant, linear, quadratic; all 0 = engine's" ),
		LIMEN_PROPERTY( fov, "light.fov", "spot shadow FOV, degrees" ).range( 1, 179 ).effects( MAP ),
		LIMEN_PROPERTY( coneOuter, "light.cone.outer", "spot outer cone, degrees from axis" ).range( 0, 180 ),
		LIMEN_PROPERTY( coneInner, "light.cone.inner", "spot inner cone (full light), degrees" ).range( 0, 180 ),
		LIMEN_PROPERTY( coneExponent, "light.cone.exponent", "spot falloff between cones" ).min( 0 ),
		LIMEN_PROPERTY( coneCosine, "light.cone.cosine", "spot light goes as the cosine of its angle from its axis as well (Source's)" ),
		LIMEN_PROPERTY( spread, "light.spread", "sun angular size, degrees (softer shadows)" ).range( 0, 45 ),
		LIMEN_PROPERTY( size, "light.size", "area light width and height, metres" ).min( 0 ).effects( REACH ),
		LIMEN_PROPERTY( recess, "light.opening.depth", "area light's depth in an opening of its own shape, metres" ).min( 0 ).effects( REACH ),
		LIMEN_PROPERTY( recessAlbedo, "light.opening.albedo", "how much the sides of the opening an area light is in send back" ).range( 0, 0.99 ).effects( REACH ),
		LIMEN_PROPERTY( wallEdge, "light.wall.edge", "the edge of an area light a wall is beside, reaching out in front of it" ).named( { { "none", NO_EDGE }, { "top", TOP_EDGE }, { "bottom", BOTTOM_EDGE }, { "right", RIGHT_EDGE }, { "left", LEFT_EDGE } } ).effects( REACH ),
		LIMEN_PROPERTY( wallAlbedo, "light.wall.albedo", "how much the wall beside an area light sends back" ).range( 0, 0.99 ).effects( REACH ),
		LIMEN_PROPERTY( shadows, "light.shadows", "casts shadows" ).effects( MAP ),
		LIMEN_PROPERTY( cascades, "light.cascades", "sun shadow cascades, metres from the eye" ).effects( MAP ),
		LIMEN_PROPERTY( resolution, "light.resolution", "shadow map size; 0 = renderer's" ).effects( MAP ),
		LIMEN_PROPERTY( bias, "light.bias.shader", "shader shadow bias" ),
		LIMEN_PROPERTY( map.constant, "light.bias.constant", "depth bias" ).effects( MAP ),
		LIMEN_PROPERTY( map.slope, "light.bias.slope", "slope depth bias" ).effects( MAP ),
		LIMEN_PROPERTY( map.clamp, "light.bias.clamp", "depth bias clamp" ).effects( MAP ),
		LIMEN_PROPERTY( dynamic, "light.dynamic", "moves; not baked" ),
		LIMEN_PROPERTY( global, "light.global", "lights everything, wherever it is" ),
		LIMEN_PROPERTY( renderer.mode, "system.renderer.mode", "when the shadow map is drawn" ).among( { "in-range", "round robin", "once", "occlusion" } ).effects( MAP ),
		LIMEN_PROPERTY( renderer.external, "light.external update", "shadow cameras moved externally" ),
	} );
	return table;
}
namespace {
	// older files: a number resolution is a square map; a fov without a cone sets outer to half the fov, inner to 3/4 of outer
	// a file without a fov keeps its prefab's cone
	void upgrade( ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "light" ) || !json["light"].is_object() ) return;
		auto& light = json["light"];
		if ( light.contains( "resolution" ) && light["resolution"].is_number() ) {
			const auto r = light["resolution"].as<uint32_t>();
			light["resolution"] = ext::json::Value();
			light["resolution"].emplace_back( r );
			light["resolution"].emplace_back( r );
		}
		if ( light.contains( "bias" ) && !light["bias"].is_object() ) light.erase( "bias" ); // an importer's plain number, not the bias block
		const bool fov = light.contains( "fov" ) && light["fov"].is_number();
		const bool cone = light.contains( "cone" ) && light["cone"].is_object();
		if ( fov && ( !cone || !light["cone"].contains( "outer" ) ) ) light["cone"]["outer"] = light["fov"].as<float>( 90.0f ) * 0.5f;
		if ( light.contains( "cone" ) && light["cone"].is_object() && light["cone"].contains( "outer" ) && !light["cone"].contains( "inner" ) ) light["cone"]["inner"] = light["cone"]["outer"].as<float>() * 0.75f;
	}
	static limen::init::Registration lightProperties( []{ limen::property::bind<limen::LightBehavior::State>( ::changed, ::upgrade ); } );
}
#undef this

// yikes
#include <limen/ext/lua/component.h>
// bound by the Lua C API, native.h, as Sol had it; nothing else hands this type to Lua
// Sol named all four behaviors' metadata "State", each global overwriting the last, so there is no global, only the component
LIMEN_LUA_NATIVE( limen::LightBehavior, State )
LIMEN_LUA_REGISTER_COMPONENT(limen::LightBehavior::State)
namespace {
	static limen::init::Registration nativeLightBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<limen::LightBehavior::State>( ext::lua::state.lua_state(), "LightBehavior::State" )
				.field<&limen::LightBehavior::State::color>( "color" )
				.field<&limen::LightBehavior::State::power>( "power" )
				.field<&limen::LightBehavior::State::level>( "level" )
				.field<&limen::LightBehavior::State::bias>( "bias" )
				.field<&limen::LightBehavior::State::shadows>( "shadows" )
				.field<&limen::LightBehavior::State::type>( "type" )
				.field<&limen::LightBehavior::State::coneOuter>( "coneOuter" )
				.field<&limen::LightBehavior::State::coneInner>( "coneInner" )
				.field<&limen::LightBehavior::State::coneExponent>( "coneExponent" )
				.field<&limen::LightBehavior::State::global>( "global" )
				.field<&limen::LightBehavior::State::dynamic>( "dynamic" )
				.field<&limen::LightBehavior::State::fov>( "fov" )
				.field<&limen::LightBehavior::State::spread>( "spread" )
				.field<&limen::LightBehavior::State::radius>( "radius" )
				.done();
		} );
	} );
}
