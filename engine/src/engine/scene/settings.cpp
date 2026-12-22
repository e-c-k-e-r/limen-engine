// the scenes' settings: engine.scenes, .rt and .gi as blocks of limen::settings
#include <limen/engine/scene/settings.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/singletons/pre_main.h>

LIMEN_API limen::scene::Settings limen::scene::settings;

namespace {
	ext::json::Value json( const char* text ) { ext::json::Value value; ext::json::decode( value, limen::stl::string( text ) ); return value; }
}

const limen::property::Table& limen::scene::Settings::properties() {
	using Self = limen::scene::Settings;
	static const auto table = limen::property::table<Self>( "scenes", {
		LIMEN_PROPERTY( sky, "sky", "a scene's sky box is drawn" ),
		LIMEN_PROPERTY( max.textures2D, "textures.max.2D", "the most 2D images the shaders' arrays hold (the device may hold fewer: as the renderer starts)" ).min( 1 ),
		LIMEN_PROPERTY( max.texturesCube, "textures.max.cube", "the most cube maps the shaders' arrays hold" ).min( 1 ),
		LIMEN_PROPERTY( max.textures3D, "textures.max.3D", "the most 3D images the shaders' arrays hold" ).min( 1 ),
	} );
	return table;
}
const limen::property::Table& limen::scene::Settings::rtProperties() {
	using Self = limen::scene::Settings;
	using limen::settings::MENU;
	static const auto table = limen::property::table<Self>( "rt", {
		LIMEN_PROPERTY( rt.maxDistance, "maxDistance", "how far a ray goes" ),
		LIMEN_PROPERTY( rt.lightClearance, "lightClearance", "how far from a light a ray starts" ),
		LIMEN_PROPERTY( rt.tail, "tail", "the chance a path goes on from its last place, what it finds made up for by it" ).range( 0, 1 ),
		LIMEN_PROPERTY( rt.extrapolate, "extrapolate", "how much of the ratio of the last places a place beyond them gives (0: a path stops at its last place)" ).min( 0 ),
		LIMEN_PROPERTY( rt.field, "field", "how much of the grid's light a place the paths lit has" ).range( 0, 1 ),
		LIMEN_PROPERTY( rt.lagFrom, "lagFrom", "how far a tile's light is from what it kept (by its noise) before it keeps fewer frames" ),
		LIMEN_PROPERTY( rt.lagOver, "lagOver", "and by how much more it keeps `lagKeeps`" ),
		LIMEN_PROPERTY( rt.lagKeeps, "lagKeeps", "the frames a tile keeps where its light is wholly different" ),
		LIMEN_PROPERTY( rt.lightShare, "lightShare", "a surface's lights that give less than this share are one, chosen by chance (0: each has a shadow ray)" ).range( 0, 1 ),
		LIMEN_PROPERTY( rt.tailGrid, "tailGrid", "how much of the tail is the grid's light where the cascades have it" ).range( 0, 1 ),
		LIMEN_PROPERTY( rt.calibrate, "calibrate", "one tile in this many goes a place deeper to measure the ratio's fall (0: none)" ),
		LIMEN_PROPERTY( rt.split, "split", "a smooth surface's diffuse and reflected light kept apart" ),
		LIMEN_PROPERTY( rt.sparse, "sparse", "paths made for one pixel in this many across and down (1: each, in the shading; 4 at most)" ).range( 1, 4 ),
		LIMEN_PROPERTY( rt.checker, "checker", "a tile is traced one frame in this many (0, 1: each frame)" ),
		LIMEN_PROPERTY( rt.fireflies, "fireflies", "how far over what a place has had a sample may be (0: any)" ).min( 0 ),
		LIMEN_PROPERTY( rt.skyLight, "skyLight", "how much the sky lights" ),
		LIMEN_PROPERTY( rt.samples, "samples", "paths a pixel a frame" ),
		LIMEN_PROPERTY( rt.paths, "paths", "where rays are traced: the places a path of the bounced light goes (0: none, the grid's light)" ).among( ::json( "[0,1,2,3,4]" ) ).effects( MENU ),
		LIMEN_PROPERTY( rt.temporal, "temporal", "the frames of the paths' light kept (31 at most; 0: none, the renderer keeps no history)" ),
		LIMEN_PROPERTY( rt.bakedGI, "bakedGI", "the baked GI lights the paths" ),
		LIMEN_PROPERTY( rt.accumulate, "accumulate", "frames are accumulated (a reference)" ),
		LIMEN_PROPERTY( rt.accumulateLimit, "accumulateLimit", "frames accumulated at most (0: no limit)" ),
		LIMEN_PROPERTY( rt.rebuild, "rebuild", "the acceleration structure is made again (once)" ),
		LIMEN_PROPERTY( rt.filter, "filter", "the a-trous filter's passes over the paths' light (3 at most)" ).range( 0, 3 ),
		LIMEN_PROPERTY( rt.emitters, "emitters", "what glows is sampled as a light" ),
	} );
	return table;
}
const limen::property::Table& limen::scene::Settings::giProperties() {
	using Self = limen::scene::Settings;
	using limen::settings::MENU;
	using limen::settings::RENDERER_AGAIN;
	static const auto table = limen::property::table<Self>( "gi", {
		LIMEN_PROPERTY( gi.enabled, "static", "light that bounces (global illumination)" ).among( ::json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( gi.cascades, "cascades", "the bounced light's detail about the eye (radiance cascades)" ).among( ::json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( gi.screen, "screen", "the bounced light made for one pixel in this many across (1: each)" ).among( ::json( "[1,2,4]" ) ).effects( RENDERER_AGAIN | MENU ),
		LIMEN_PROPERTY( gi.reach, "reach", "the box about the eye that is voxelized, metres (0: all of it)" ).min( 0 ),
		LIMEN_PROPERTY( gi.voxel, "voxel", "a voxel's size, metres (as the grid is made)" ).min( 0.01 ),
		LIMEN_PROPERTY( gi.band, "band", "the voxels about a surface, of the field (as the grid is made)" ),
		LIMEN_PROPERTY( gi.spacing, "cascade.spacing", "the cascades' first probes' spacing, metres" ).min( 0.05 ),
		LIMEN_PROPERTY( gi.feedback, "feedback", "what a surface is lit by put back in the field each frame (the bounce)" ).range( 0, 1 ),
		LIMEN_PROPERTY( gi.distance, "distance", "the voxels farther than this from the eye are lit a quarter as often, metres (0: none)" ).min( 0 ),
		LIMEN_PROPERTY( gi.spread, "spread", "the frames in which the surface's radiance is all made again" ).range( 1, 64 ),
		LIMEN_PROPERTY( gi.lightmapped, "lightmapped", "how much of a lightmapped surface's light is its lightmap's" ).range( 0, 1 ),
		LIMEN_PROPERTY( gi.lightmasks, "lightmasks", "which still lights each voxel sees is made once (rays through the field)" ),
		LIMEN_PROPERTY( gi.freeze, "freeze", "what moves is not made again while nothing drawn moves and the eye stays in its cell" ),
		LIMEN_PROPERTY( gi.idle, "idle", "the frames after which a field nothing changed is made again a sixteenth as often (0: never)" ),
		LIMEN_PROPERTY( gi.dynamic, "dynamic", "what moves has a volume of its own" ),
		LIMEN_PROPERTY( gi.debug.proxies, "debug.proxies", "the shapes of what moves are drawn into the field" ),
		LIMEN_PROPERTY( gi.debug.compileDelay, "debug.compile delay", "a slow compile of the GI's shaders, ms (to see the frame before the swap)" ),
		LIMEN_PROPERTY( gi.debug.glossy, "debug.glossy", "rules making materials glossy: { match, roughness, metallic }" ),
	} );
	return table;
}
const limen::property::Table& limen::scene::Settings::Gi::Glossy::properties() {
	using Self = limen::scene::Settings::Gi::Glossy;
	static const auto table = limen::property::table<Self>( "glossy", {
		LIMEN_PROPERTY( match, "match", "part of a material's name" ),
		LIMEN_PROPERTY( roughness, "roughness", "roughness" ),
		LIMEN_PROPERTY( metallic, "metallic", "metallic" ),
	} );
	return table;
}

namespace {
	static limen::StaticInitialization settingsBlocks( []{
		auto& settings = limen::scene::settings;
		limen::settings::add( { "engine.scenes", &limen::scene::Settings::properties(), &settings, "", {} } );
		limen::settings::add( { "engine.scenes.rt", &limen::scene::Settings::rtProperties(), &settings, "vulkan", {} } );
		limen::settings::add( { "engine.scenes.gi", &limen::scene::Settings::giProperties(), &settings, "vulkan", {} } );
	} );
}
