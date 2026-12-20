// a graph's settings: its description's keys as properties (uf::property), read as it is loaded, written back into what an export reads it again with
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>

namespace {
	// what a toggle may be
	const ext::json::Value& toggles() {
		static const ext::json::Value values = []{ ext::json::Value v; v.emplace_back( false ); v.emplace_back( true ); v.emplace_back( "auto" ); return v; }();
		return values;
	}
}

const uf::property::Table& pod::Graph::Settings::properties() {
	using Self = pod::Graph::Settings;
	using Cull = uf::renderer::Cull;
	using Filter = uf::renderer::TextureFilter;
	static const auto table = uf::property::table<Self>( "graph", {
		UF_PROPERTY( renderer.invert, "renderer.invert", "clockwise faces (when front face is auto)" ).effects( REDRAW ),
		UF_PROPERTY( renderer.frontFace, "renderer.front face", "front face winding; auto = invert's" ).named( { { "auto", AUTO }, { "cw", CW }, { "ccw", CCW } } ).effects( REDRAW ),
		UF_PROPERTY( renderer.cull, "renderer.cull mode", "culled faces; none if a material culls none" ).named( { { "back", (int64_t) Cull::BACK }, { "front", (int64_t) Cull::FRONT }, { "none", (int64_t) Cull::NONE }, { "both", (int64_t) Cull::BOTH } } ).effects( REDRAW ),
		UF_PROPERTY( renderer.skinned, "renderer.skinned", "skinned (animated)" ).effects( REDRAW | SKIN | WAKE ),
		UF_PROPERTY( renderer.separate, "renderer.separate", "draw each mesh alone, not instanced" ).effects( REDRAW ),
		UF_PROPERTY( renderer.render, "renderer.render", "draw its meshes" ).effects( REDRAW ),
		UF_PROPERTY( renderer.sharedSkins, "renderer.shared skins", "skinned meshes share one skin's joints" ).effects( REDRAW ),
		UF_PROPERTY( renderer.filter, "renderer.filter", "default image filter" ).named( { { "linear", (int64_t) Filter::LINEAR }, { "nearest", (int64_t) Filter::NEAREST } } ),
		UF_PROPERTY( renderer.strips, "renderer.strips", "read saved meshes as strips where drawn so" ),
		UF_PROPERTY( renderer.minified, "renderer.minified", "read saved meshes minified where drawn so" ),
		UF_PROPERTY( renderer.minifyNormals, "minify.normals", "minified meshes keep normals" ),
		UF_PROPERTY( renderer.flipTextures, "renderer.flip textures", "flip images on import" ),
		UF_PROPERTY( renderer.atlas, "renderer.atlas", "atlas images on import" ),
		UF_PROPERTY( renderer.alphaMode, "renderer.alpha mode", "blending override (opaque, blend, mask)" ),
		UF_PROPERTY( shaders.vertex, "shaders.vertex", "vertex shader (skinned./instanced. prefixed)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.geometry, "shaders.geometry", "geometry shader; none = off" ).effects( REDRAW ),
		UF_PROPERTY( shaders.fragment, "shaders.fragment", "fragment shader; none = deferred's (forward's if blended)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.depth, "shaders.depth.fragment", "shadow map fragment shader" ).was( "shaders.depth.fragmment" ).effects( REDRAW ),
		UF_PROPERTY( shaders.culling, "shaders.culling.compute", "culling shader; none = renderer's" ).effects( REDRAW ),
		UF_PROPERTY( shaders.skinning, "shaders.skinning.compute", "skinning shader for ray tracing" ).effects( REDRAW ),
		UF_PROPERTY( animations.configured.animation, "animations.animation", "animation played" ).effects( ANIMATE ),
		UF_PROPERTY( animations.configured.speed, "animations.speed", "playback speed" ).effects( ANIMATE ),
		UF_PROPERTY( ik, "ik", "IK chains: name, joints, pole, sole, limits" ).effects( RIG ),
		UF_PROPERTY( springs, "springs", "spring bones: bone, axes, length, gravity, yaw, pitch, along, limits, base, colliders" ).effects( RIG ),
		UF_PROPERTY( springChains, "springChains", "spring chains: name, bones, stiffness, drag, gravity, radius, colliders" ).effects( RIG ),
		UF_PROPERTY( colliders, "colliders", "spring colliders: name, node, shape (sphere, capsule), offset, tail, radius, inside" ).effects( RIG ),
		UF_PROPERTY( rules, "rig.rules", "foot contacts by animation: chain, type, start, peak, tail, end" ).effects( RIG ),
		UF_PROPERTY( ground.feet, "rig.ground.feet", "IK chains on the ground" ).effects( RIG ),
		UF_PROPERTY( ground.probe, "rig.ground.probe", "ground probe height, metres" ).effects( RIG ),
		UF_PROPERTY( ground.margin, "rig.ground.margin", "ground margin, metres" ).effects( RIG ),
		UF_PROPERTY( ground.rate, "rig.ground.rate", "ground follow rate" ).effects( RIG ),
		UF_PROPERTY( ground.floor, "rig.ground.floor", "floor height" ).effects( RIG ),
		UF_PROPERTY( ground.align, "rig.ground.align", "feet align to the ground" ).effects( RIG ),
		UF_PROPERTY( ground.lock, "rig.ground.lock", "feet lock where they land" ).effects( RIG ),
		UF_PROPERTY( ground.body, "rig.ground.body", "body moved with the feet; none = theirs" ).effects( RIG ),
		UF_PROPERTY( ragdoll.bodies, "ragdoll.bodies", "ragdoll bodies by joint: mass, damping, surface, hull" ),
		UF_PROPERTY( ragdoll.constraints, "ragdoll.constraints", "ragdoll joint limits by child" ),
		UF_PROPERTY( ragdoll.hulls, "ragdoll.hulls", "ragdoll bodies of their hulls" ),
		UF_PROPERTY( ragdoll.animation, "ragdoll.animation", "animation a ragdoll starts in" ),
		UF_PROPERTY( ragdoll.time, "ragdoll.time", "its time, seconds" ),
		UF_PROPERTY( ragdoll.pose, "ragdoll.pose", "pose over it, degrees by joint" ),
		UF_PROPERTY( ragdoll.selfCollide, "ragdoll.selfCollide", "bodies that collide: all, none, pairs" ),
		UF_PROPERTY( ragdoll.collide, "ragdoll.collide", "colliding pairs" ),
		UF_PROPERTY( physics.ragdoll, "physics.ragdoll", "skinned meshes are ragdolls" ),
		UF_PROPERTY( debug.drawArmature, "debug.draw.armature", "draw bones" ).effects( WAKE ),
		UF_PROPERTY( debug.simple, "debug.simple", "only the world keeps its mesh" ),
		UF_PROPERTY( debug.still, "debug.static", "lights ignore the graph" ),
		UF_PROPERTY( debug.stats, "debug.print.stats", "print stats on load" ),
		UF_PROPERTY( debug.tree, "debug.print.tree", "print node tree on load" ),
		UF_PROPERTY( lights.lightmap, "lights.lightmap", "draw baked lightmaps; auto = unless stale" ).among( ::toggles() ),
		UF_PROPERTY( lights.scale, "lights.scale", "imported light brightness scale" ).min( 0 ),
		UF_PROPERTY( lights.shadows, "lights.shadows", "imported lights cast shadows" ),
		UF_PROPERTY( lights.bias, "lights.bias", "imported lights' shadow bias; unset = own" ),
		UF_PROPERTY( lights.sun.scale, "lights.sun.scale", "sun brightness" ).min( 0 ),
		UF_PROPERTY( lights.sun.shadows, "lights.sun.shadows", "sun casts shadows" ),
		UF_PROPERTY( lights.sun.resolution, "lights.sun.resolution", "sun shadow map size" ),
		UF_PROPERTY( lights.sun.cascades, "lights.sun.cascades", "sun shadow cascades, metres; none = light's" ),
		UF_PROPERTY( baking.enabled, "baking.enabled", "bake it (unless lightmaps were loaded)" ).effects( BAKE ),
		UF_PROPERTY( ambientFollow, "ambient.follow", "meshes lit by where they move" ),
		UF_PROPERTY( grid.size, "grid.size", "cells along x, y, z (each a lightmap, draw, region); 0 = off" ),
		UF_PROPERTY( key, "key", "storage name prefix" ),
		UF_PROPERTY( player, "player", "player file at info_player_start; none = player.json or stock" ),
		UF_PROPERTY( ownStorage, "storage.own", "keeps its own storage (not the scene's)" ),
		UF_PROPERTY( stream.configured.enabled, "stream.enabled", "stream nearby meshes and images; auto = renderer's" ).among( ::toggles() ),
		UF_PROPERTY( stream.configured.textures, "stream.textures", "stream images" ),
		UF_PROPERTY( stream.configured.texturesPerReload, "stream.textures per reload", "images read per reload; 0 = all" ).min( 0 ),
		UF_PROPERTY( stream.configured.detail, "stream.detail", "read far-only images at half size" ),
		UF_PROPERTY( stream.configured.detailPerReload, "stream.detail per reload", "images resized per reload" ).min( 0 ),
		UF_PROPERTY( stream.configured.animations, "stream.animations", "stream animations as played" ),
		UF_PROPERTY( stream.configured.radius, "stream.radius", "stream radius, metres; 0 = off" ).min( 0 ),
		UF_PROPERTY( stream.configured.every, "stream.every", "stream check interval, seconds" ).min( 0 ),
	} );
	return table;
}

uf::stl::vector<const uf::description::Description*> uf::graph::layersOf( const pod::Graph& graph ) {
	uf::stl::vector<const uf::description::Description*> out;
	if ( graph.imported ) out.emplace_back( graph.imported.get() );
	for ( const auto& layer : graph.layers ) if ( layer ) out.emplace_back( layer.get() );
	return out;
}
const uf::property::Table& uf::graph::settingsTable() { static const auto table = uf::property::prefixed( pod::Graph::Settings::properties(), "graph", "graph" ); return table; }
const uf::property::Table& uf::graph::importerTable() { static const auto table = uf::property::prefixed( pod::Graph::Importer::properties(), "graph", "importer" ); return table; }
const uf::property::Table& uf::graph::exporterTable() { static const auto table = uf::property::prefixed( uf::graph::Exporter::ofGraph(), "graph", "exporter" ); return table; }

void uf::graph::loadSettings( pod::Graph& graph ) {
	auto& settings = graph.settings;
	const auto& table = pod::Graph::Settings::properties();
	uf::property::copy( table, &settings, table.defaults ); // (what it does not say: its default)
	uf::description::load( uf::graph::layersOf( graph ), uf::graph::settingsTable(), &settings );
	settings.baking.active = false; // (until it is processed: what it has may say otherwise, uf::graph::process)
	settings.lights.lightmapped = false;
	graph.rig.stale = true;
}
void uf::graph::saveSettings( const pod::Graph& graph, ext::json::Value& into ) {
	const auto& table = pod::Graph::Settings::properties();
	pod::Graph::Settings said;
	uf::description::load( uf::graph::layersOf( graph ), uf::graph::settingsTable(), &said );
	uf::property::saveChanges( table, &graph.settings, &said, into );
}
uf::stl::vector<std::shared_ptr<const uf::description::Description>> uf::graph::descriptionOf( uf::Object& entity ) {
	uf::stl::vector<std::shared_ptr<const uf::description::Description>> out;
	if ( const auto* made = uf::description::originOf( entity ) ) out = made->shared();
	if ( entity.hasComponent<pod::Graph>() ) {
		const auto& graph = entity.getComponent<pod::Graph>();
		const auto& table = uf::graph::settingsTable();
		pod::Graph::Settings said;
		uf::description::load( uf::graph::layersOf( graph ), table, &said );
		uf::description::Builder changed;
		for ( const auto& property : table.properties ) if ( !property.codec->equal( property.in( &graph.settings ), property.in( &said ) ) ) changed.set( property.name, *property.codec, property.in( &graph.settings ) );
		out.emplace_back( std::make_shared<const uf::description::Description>( changed.build() ) );
	}
	return out;
}

const uf::property::Table& uf::graph::Exporter::properties() {
	using Self = uf::graph::Exporter;
	static const auto table = uf::property::table<Self>( "exporter", {
		UF_PROPERTY( pack, "exporter.pack", "one .pack file (off: a folder)" ),
		UF_PROPERTY( everything, "exporter.everything", "pack everything (off: shared assets go to data/)" ),
		UF_PROPERTY( shared, "exporter.shared", "where shared assets go" ),
		UF_PROPERTY( target, "exporter.target", "platform variants: both, PC, Dreamcast" ).among( { "both", "pc", "dreamcast" } ),
		UF_PROPERTY( encoding, "exporter.encoding", "JSON encoding (bson, cbor, msgpack...); auto = engine's" ),
		UF_PROPERTY( compression, "exporter.compression", "compression; auto = engine's, none = off" ),
		UF_PROPERTY( pretty, "exporter.pretty", "indent JSON" ),
		UF_PROPERTY( quantize, "exporter.quantize", "quantize numbers" ),
		UF_PROPERTY( precision, "exporter.precision", "decimal places; 0 = all" ),
		UF_PROPERTY( combined, "exporter.combined", "buffers in one file" ),
		UF_PROPERTY( strips, "exporter.strips", "also write strips (PVR)" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Exporter::ofGraph() {
	using Self = uf::graph::Exporter;
	static const auto table = []{
		auto t = properties();
		t.name = "exporter";
		for ( auto&& property : {
			UF_PROPERTY( enabled, "exporter.enabled", "export after import" ),
			UF_PROPERTY( path, "exporter.path", "export path; none = beside source" ),
			UF_PROPERTY( into, "exporter.into", "folder inside the pack being made" ),
		} ) t.properties.emplace_back( property );
		return t;
	}();
	return table;
}
const uf::property::Table& pod::Graph::Importer::properties() {
	using Self = pod::Graph::Importer;
	static const auto table = uf::property::table<Self>( "importer", {
		UF_PROPERTY( unwrap, "exporter.unwrap", "lightmap unwrap; meshes = per meshes.<id>.unwrap" ).named( { { "none", NONE }, { "all", ALL }, { "meshes", MESHES }, { "tagged", MESHES } } ),
		UF_PROPERTY( optimize.enabled, "exporter.optimize.enabled", "optimize meshes (meshopt; meshes.<id>.optimize overrides)" ).was( "exporter.optimize" ),
		UF_PROPERTY( optimize.level, "exporter.optimize.level", "optimization level" ),
		UF_PROPERTY( optimize.simplify, "exporter.optimize.simplify", "triangles kept when simplified; 1 = all" ).range( 0, 1 ),
		UF_PROPERTY( optimize.print, "exporter.optimize.print", "print results" ),
		UF_PROPERTY( optimize.indicesOnly, "exporter.optimize.indicesOnly", "optimize indices only" ),
		UF_PROPERTY( optimize.lods, "exporter.optimize.lods", "make LODs" ),
		UF_PROPERTY( unwrapper, "baking.unwrapper", "xatlas if built, else the engine's" ),
		UF_PROPERTY( page, "baking.resolution", "lightmap page size, texels; 0 = 2048 (xatlas: its own)" ),
		UF_PROPERTY( unwrapping.padding, "baking.unwrap.padding", "chart padding, texels (engine's unwrapper)" ),
		UF_PROPERTY( unwrapping.texelsPerUnit, "baking.unwrap.texelsPerUnit", "texels per unit; 0 = fill the page" ),
		UF_PROPERTY( unwrapping.angle, "baking.unwrap.angle", "chart crease angle, degrees" ),
		UF_PROPERTY( xatlas.useInputMeshUvs, "baking.settings.useInputMeshUvs", "xatlas's" ),
		UF_PROPERTY( xatlas.maxIterations, "baking.settings.maxIterations", "xatlas's" ),
		UF_PROPERTY( xatlas.maxChartSize, "baking.settings.maxChartSize", "xatlas's" ),
		UF_PROPERTY( xatlas.padding, "baking.settings.padding", "xatlas's" ),
		UF_PROPERTY( xatlas.texelsPerUnit, "baking.settings.texelsPerUnit", "xatlas's" ),
		UF_PROPERTY( xatlas.bilinear, "baking.settings.bilinear", "xatlas's" ),
		UF_PROPERTY( xatlas.blockAlign, "baking.settings.blockAlign", "xatlas's" ),
		UF_PROPERTY( xatlas.bruteForce, "baking.settings.bruteForce", "xatlas's" ),
		UF_PROPERTY( xatlas.createImage, "baking.settings.createImage", "xatlas's" ),
		UF_PROPERTY( xatlas.rotateChartsToAxis, "baking.settings.rotateChartsToAxis", "xatlas's" ),
		UF_PROPERTY( xatlas.rotateCharts, "baking.settings.rotateCharts", "xatlas's" ),
		UF_PROPERTY( sanitizer.windingOrder, "sanitizer.winding order", "make face winding consistent (glTF)" ),
		UF_PROPERTY( sanitizer.normals, "sanitizer.normals", "rebuild normals (glTF)" ),
		UF_PROPERTY( sanitizer.tangents, "sanitizer.tangents", "rebuild tangents (glTF)" ),
		UF_PROPERTY( grid.epsilon, "grid.epsilon", "grid cut snap distance" ),
		UF_PROPERTY( grid.print, "grid.print", "print the grid cut" ),
		UF_PROPERTY( grid.clip, "grid.clip", "clip triangles to cells" ),
		UF_PROPERTY( grid.cleanup, "grid.cleanup", "remove what the cut leaves empty" ),
		UF_PROPERTY( print.images, "debug.print.images", "print images (glTF)" ),
		UF_PROPERTY( print.samplers, "debug.print.samplers", "print samplers" ),
		UF_PROPERTY( print.textures, "debug.print.textures", "print textures" ),
		UF_PROPERTY( print.materials, "debug.print.materials", "print materials" ),
		UF_PROPERTY( print.meshes, "debug.print.meshes", "print meshes" ),
		UF_PROPERTY( print.skins, "debug.print.skins", "print skins" ),
		UF_PROPERTY( print.animations, "debug.print.animations", "print animations" ),
		UF_PROPERTY( print.lights, "debug.print.lights", "print lights" ),
		UF_PROPERTY( parented, "debug.parent node transforms", "apply parent node transforms to meshes" ),
		UF_PROPERTY( parts.materials, "materials", "material overrides by place" ),
		UF_PROPERTY( parts.meshes, "meshes", "mesh overrides by place (unwrap, optimize, lightmap scale, grid)" ),
		UF_PROPERTY( parts.images, "images", "image overrides by place (filter)" ),
		UF_PROPERTY( valve.lod, "valve.lod", "model LOD" ),
		UF_PROPERTY( valve.scale, "valve.scale", "model scale; unset = the game's" ),
		UF_PROPERTY( valve.body, "valve.body", "model body group" ),
		UF_PROPERTY( valve.skin, "valve.skin", "model skin" ),
		UF_PROPERTY( valve.animations, "valve.animations", "sequences as animations: true = all, or names" ),
		UF_PROPERTY( valve.sequences, "valve.sequences", "sequences used as animations (ragdoll's too)" ),
		UF_PROPERTY( valve.chunkTriangles, "valve.chunks.triangles", "max triangles per world chunk" ),
		UF_PROPERTY( valve.chunkMetres, "valve.chunks.metres", "max world chunk size, metres" ),
		UF_PROPERTY( dark.idle, "dark.creatures.idle", "creatures stand in their idle pose" ),
	} );
	return table;
}
