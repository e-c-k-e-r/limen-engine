// the scenes' settings: engine.scenes, .rt and .gi as blocks of uf::settings
#include <uf/engine/scene/settings.h>
#include <uf/engine/settings/settings.h>
#include <uf/utils/singletons/pre_main.h>

UF_API uf::scene::Settings uf::scene::settings;

namespace {
	ext::json::Value json( const char* text ) { ext::json::Value value; ext::json::decode( value, uf::stl::string( text ) ); return value; }
}

const uf::property::Table& uf::scene::Settings::properties() {
	using Self = uf::scene::Settings;
	static const auto table = uf::property::table<Self>( "scenes", {
		UF_PROPERTY( sky, "sky", "a scene's sky box is drawn" ),
		UF_PROPERTY( max.textures2D, "textures.max.2D", "the most 2D images the shaders' arrays hold (the device may hold fewer: as the renderer starts)" ).min( 1 ),
		UF_PROPERTY( max.texturesCube, "textures.max.cube", "the most cube maps the shaders' arrays hold" ).min( 1 ),
		UF_PROPERTY( max.textures3D, "textures.max.3D", "the most 3D images the shaders' arrays hold" ).min( 1 ),
	} );
	return table;
}
const uf::property::Table& uf::scene::Settings::rtProperties() {
	using Self = uf::scene::Settings;
	using uf::settings::MENU;
	static const auto table = uf::property::table<Self>( "rt", {
		UF_PROPERTY( rt.maxDistance, "maxDistance", "how far a ray goes" ),
		UF_PROPERTY( rt.lightClearance, "lightClearance", "how far from a light a ray starts" ),
		UF_PROPERTY( rt.tail, "tail", "the chance a path goes on from its last place, what it finds made up for by it" ).range( 0, 1 ),
		UF_PROPERTY( rt.extrapolate, "extrapolate", "how much of the ratio of the last places a place beyond them gives (0: a path stops at its last place)" ).min( 0 ),
		UF_PROPERTY( rt.field, "field", "how much of the grid's light a place the paths lit has" ).range( 0, 1 ),
		UF_PROPERTY( rt.lagFrom, "lagFrom", "how far a tile's light is from what it kept (by its noise) before it keeps fewer frames" ),
		UF_PROPERTY( rt.lagOver, "lagOver", "and by how much more it keeps `lagKeeps`" ),
		UF_PROPERTY( rt.lagKeeps, "lagKeeps", "the frames a tile keeps where its light is wholly different" ),
		UF_PROPERTY( rt.lightShare, "lightShare", "a surface's lights that give less than this share are one, chosen by chance (0: each has a shadow ray)" ).range( 0, 1 ),
		UF_PROPERTY( rt.tailGrid, "tailGrid", "how much of the tail is the grid's light where the cascades have it" ).range( 0, 1 ),
		UF_PROPERTY( rt.calibrate, "calibrate", "one tile in this many goes a place deeper to measure the ratio's fall (0: none)" ),
		UF_PROPERTY( rt.split, "split", "a smooth surface's diffuse and reflected light kept apart" ),
		UF_PROPERTY( rt.sparse, "sparse", "paths made for one pixel in this many across and down (1: each, in the shading; 4 at most)" ).range( 1, 4 ),
		UF_PROPERTY( rt.checker, "checker", "a tile is traced one frame in this many (0, 1: each frame)" ),
		UF_PROPERTY( rt.fireflies, "fireflies", "how far over what a place has had a sample may be (0: any)" ).min( 0 ),
		UF_PROPERTY( rt.skyLight, "skyLight", "how much the sky lights" ),
		UF_PROPERTY( rt.samples, "samples", "paths a pixel a frame" ),
		UF_PROPERTY( rt.paths, "paths", "where rays are traced: the places a path of the bounced light goes (0: none, the grid's light)" ).among( ::json( "[0,1,2,3,4]" ) ).effects( MENU ),
		UF_PROPERTY( rt.temporal, "temporal", "the frames of the paths' light kept (31 at most; 0: none, the renderer keeps no history)" ),
		UF_PROPERTY( rt.bakedGI, "bakedGI", "the baked GI lights the paths" ),
		UF_PROPERTY( rt.accumulate, "accumulate", "frames are accumulated (a reference)" ),
		UF_PROPERTY( rt.accumulateLimit, "accumulateLimit", "frames accumulated at most (0: no limit)" ),
		UF_PROPERTY( rt.rebuild, "rebuild", "the acceleration structure is made again (once)" ),
		UF_PROPERTY( rt.filter, "filter", "the a-trous filter's passes over the paths' light (3 at most)" ).range( 0, 3 ),
		UF_PROPERTY( rt.emitters, "emitters", "what glows is sampled as a light" ),
	} );
	return table;
}
const uf::property::Table& uf::scene::Settings::giProperties() {
	using Self = uf::scene::Settings;
	using uf::settings::MENU;
	using uf::settings::RENDERER_AGAIN;
	static const auto table = uf::property::table<Self>( "gi", {
		UF_PROPERTY( gi.enabled, "static", "light that bounces (global illumination)" ).among( ::json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		UF_PROPERTY( gi.cascades, "cascades", "the bounced light's detail about the eye (radiance cascades)" ).among( ::json( "[true,false]" ) ).effects( RENDERER_AGAIN | MENU ),
		UF_PROPERTY( gi.screen, "screen", "the bounced light made for one pixel in this many across (1: each)" ).among( ::json( "[1,2,4]" ) ).effects( RENDERER_AGAIN | MENU ),
		UF_PROPERTY( gi.reach, "reach", "the box about the eye that is voxelized, metres (0: all of it)" ).min( 0 ),
		UF_PROPERTY( gi.voxel, "voxel", "a voxel's size, metres (as the grid is made)" ).min( 0.01 ),
		UF_PROPERTY( gi.band, "band", "the voxels about a surface, of the field (as the grid is made)" ),
		UF_PROPERTY( gi.spacing, "cascade.spacing", "the cascades' first probes' spacing, metres" ).min( 0.05 ),
		UF_PROPERTY( gi.feedback, "feedback", "what a surface is lit by put back in the field each frame (the bounce)" ).range( 0, 1 ),
		UF_PROPERTY( gi.distance, "distance", "the voxels farther than this from the eye are lit a quarter as often, metres (0: none)" ).min( 0 ),
		UF_PROPERTY( gi.spread, "spread", "the frames in which the surface's radiance is all made again" ).range( 1, 64 ),
		UF_PROPERTY( gi.lightmapped, "lightmapped", "how much of a lightmapped surface's light is its lightmap's" ).range( 0, 1 ),
		UF_PROPERTY( gi.lightmasks, "lightmasks", "which still lights each voxel sees is made once (rays through the field)" ),
		UF_PROPERTY( gi.freeze, "freeze", "what moves is not made again while nothing drawn moves and the eye stays in its cell" ),
		UF_PROPERTY( gi.idle, "idle", "the frames after which a field nothing changed is made again a sixteenth as often (0: never)" ),
		UF_PROPERTY( gi.dynamic, "dynamic", "what moves has a volume of its own" ),
		UF_PROPERTY( gi.debug.proxies, "debug.proxies", "the shapes of what moves are drawn into the field" ),
		UF_PROPERTY( gi.debug.compileDelay, "debug.compile delay", "a slow compile of the GI's shaders, ms (to see the frame before the swap)" ),
		UF_PROPERTY( gi.debug.glossy, "debug.glossy", "rules making materials glossy: { match, roughness, metallic }" ),
	} );
	return table;
}
const uf::property::Table& uf::scene::Settings::Gi::Glossy::properties() {
	using Self = uf::scene::Settings::Gi::Glossy;
	static const auto table = uf::property::table<Self>( "glossy", {
		UF_PROPERTY( match, "match", "part of a material's name" ),
		UF_PROPERTY( roughness, "roughness", "roughness" ),
		UF_PROPERTY( metallic, "metallic", "metallic" ),
	} );
	return table;
}

namespace {
	static uf::StaticInitialization settingsBlocks( []{
		auto& settings = uf::scene::settings;
		uf::settings::add( { "engine.scenes", &uf::scene::Settings::properties(), &settings, "", {} } );
		uf::settings::add( { "engine.scenes.rt", &uf::scene::Settings::rtProperties(), &settings, "vulkan", {} } );
		uf::settings::add( { "engine.scenes.gi", &uf::scene::Settings::giProperties(), &settings, "vulkan", {} } );
	} );
}
