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
		UF_PROPERTY( animations.said.animation, "animations.animation", "animation played" ).effects( ANIMATE ),
		UF_PROPERTY( animations.said.speed, "animations.speed", "playback speed" ).effects( ANIMATE ),
		UF_PROPERTY( ik, "ik", "IK chains: name, joints, pole, sole, limits" ).effects( RIG ),
		UF_PROPERTY( springs, "springs", "spring bones: bone, axes, length, gravity, yaw, pitch, along, limits, base, colliders" ).effects( RIG ),
		UF_PROPERTY( springChains, "springChains", "spring chains: name, bones, stiffness, drag, gravity, radius, colliders" ).effects( RIG ),
		UF_PROPERTY( colliders, "colliders", "spring colliders: name, node, shape (sphere, capsule), offset, tail, radius, inside" ).effects( RIG ),
		UF_PROPERTY( rules, "rig.rules", "foot contacts by animation: chain, type, start, peak, tail, end" ).effects( RIG ),
		UF_PROPERTY( ground, "rig.ground", "feet on uneven ground: feet, probe, margin, rate, floor, align, lock, body" ).effects( RIG ),
		UF_PROPERTY( ragdoll, "ragdoll", "ragdoll: bodies, constraints, hulls, animation, time, selfCollide, collide" ),
		UF_PROPERTY( physics, "physics", "default physics of skinned meshes (ragdoll)" ),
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
		UF_PROPERTY( stream.said.enabled, "stream.enabled", "stream nearby meshes and images; auto = renderer's" ).among( ::toggles() ),
		UF_PROPERTY( stream.said.textures, "stream.textures", "stream images" ),
		UF_PROPERTY( stream.said.texturesPerReload, "stream.textures per reload", "images read per reload; 0 = all" ).min( 0 ),
		UF_PROPERTY( stream.said.detail, "stream.detail", "read far-only images at half size" ),
		UF_PROPERTY( stream.said.detailPerReload, "stream.detail per reload", "images resized per reload" ).min( 0 ),
		UF_PROPERTY( stream.said.animations, "stream.animations", "stream animations as played" ),
		UF_PROPERTY( stream.said.radius, "stream.radius", "stream radius, metres; 0 = off" ).min( 0 ),
		UF_PROPERTY( stream.said.every, "stream.every", "stream check interval, seconds" ).min( 0 ),
	} );
	return table;
}

void uf::graph::loadSettings( pod::Graph& graph ) {
	auto& settings = graph.settings;
	const auto& table = pod::Graph::Settings::properties();
	for ( const auto& property : table.properties ) uf::property::set( table, &settings, property.name, ext::json::null() ); // (what it does not say: its default)
	uf::property::load( table, &settings, graph.metadata );
	// (a grid of one number: as many cells along each)
	if ( graph.metadata.contains( "grid" ) && ext::json::isObject( graph.metadata["grid"] ) && graph.metadata["grid"].contains( "size" ) && graph.metadata["grid"]["size"].is<size_t>() ) {
		const uint32_t d = graph.metadata["grid"]["size"].as<uint32_t>( 0 );
		settings.grid.size = { d, d, d };
	}
	settings.root = graph.metadata.contains( "root" ) && graph.metadata["root"].is<uf::stl::string>() ? graph.metadata["root"].as<uf::stl::string>() : uf::stl::string();
	settings.placed = graph.metadata.contains( "placed" ) && graph.metadata["placed"].is<uf::stl::string>() ? graph.metadata["placed"].as<uf::stl::string>() : uf::stl::string();
	settings.baking.active = false; // (until it is processed: what it has may say otherwise, uf::graph::process)
	settings.lights.lightmapped = false;
	graph.rig.stale = true;
}
void uf::graph::saveSettings( const pod::Graph& graph, ext::json::Value& into, const ext::json::Value& from ) {
	const auto& table = pod::Graph::Settings::properties();
	pod::Graph::Settings said;
	uf::property::load( table, &said, from );
	uf::property::saveChanges( table, &graph.settings, &said, into );
}
ext::json::Value uf::graph::descriptionOf( uf::Object& entity ) {
	ext::json::Value out = ext::json::object();
	if ( const auto* made = uf::description::madeOf( entity ) ) out = uf::description::under( made->layers(), "graph" );
	if ( entity.hasComponent<pod::Graph>() ) {
		const auto& graph = entity.getComponent<pod::Graph>();
		uf::graph::saveSettings( graph, out, graph.metadata );
		if ( graph.made.nav.baked && !graph.made.nav.mesh.empty() ) out["nav"]["mesh"] = graph.made.nav.mesh; // (what its import does not make: kept by its export)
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
uf::graph::Exporter uf::graph::exporterOf( const ext::json::Value& description ) {
	uf::graph::Exporter exporter;
	if ( !ext::json::isObject( description ) || !description.contains( "exporter" ) || !ext::json::isObject( description["exporter"] ) ) return exporter;
	const auto& said = description["exporter"];
	if ( said.contains( "compression" ) && said["compression"].is<bool>() ) {
		ext::json::Value upgraded; upgraded["exporter"] = said; // (a compression of true or false: the engine's, or none)
		upgraded["exporter"]["compression"] = said["compression"].as<bool>() ? "auto" : "none";
		uf::property::load( uf::graph::Exporter::ofGraph(), &exporter, upgraded );
	} else uf::property::load( uf::graph::Exporter::ofGraph(), &exporter, description );
	if ( said.contains( "given" ) ) exporter.given = said["given"];
	return exporter;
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
		UF_PROPERTY( parts.materials, "materials", "material overrides by ID" ),
		UF_PROPERTY( parts.meshes, "meshes", "mesh overrides by ID (unwrap, optimize, lightmap scale, grid)" ),
		UF_PROPERTY( parts.images, "images", "image overrides by ID (filter)" ),
		UF_PROPERTY( parts.tags, "tags", "legacy, by name; read as deltas by ID" ),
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
pod::Graph::Importer uf::graph::importerOf( const ext::json::Value& description ) {
	pod::Graph::Importer importer;
	if ( !ext::json::isObject( description ) ) return importer;
	uf::property::load( pod::Graph::Importer::properties(), &importer, description );
	// what may be said more than one way, as the table holds it: an `exporter.optimize` of how (an object) is on; a page's size as the baker's [ width, height ];
	// `valve.animations` as a name or a list of them (its sequences)
	static const ext::json::Value none;
	const auto at = []( const ext::json::Value& json, const char* key ) -> const ext::json::Value& { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : none; };
	const auto& optimize = at( at( description, "exporter" ), "optimize" );
	if ( ext::json::isObject( optimize ) && !optimize.contains( "enabled" ) ) importer.optimize.enabled = true;
	if ( const auto& resolution = at( at( description, "baking" ), "resolution" ); ext::json::isArray( resolution ) && !resolution.empty() ) importer.page = resolution[0].as<uint32_t>( 0 );
	const auto& animations = at( at( description, "valve" ), "animations" );
	if ( animations.is<uf::stl::string>() ) importer.valve.sequences = { animations.as<uf::stl::string>() };
	else if ( ext::json::isArray( animations ) ) ext::json::forEach( animations, [&]( const ext::json::Value& name ) { if ( name.is<uf::stl::string>() ) importer.valve.sequences.emplace_back( name.as<uf::stl::string>() ); } );
	return importer;
}
