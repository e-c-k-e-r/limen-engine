// a graph's limen::property tables, each read by its consumer: the importer's at read, the instance's on its root; and their changes for export
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/description/description.h>
#include "../baking/behavior.h"

#include <algorithm>

namespace {
	// a toggle's values
	const ext::json::Value& toggles() {
		static const ext::json::Value values = []{ ext::json::Value v; v.emplace_back( false ); v.emplace_back( true ); v.emplace_back( "auto" ); return v; }();
		return values;
	}
}

const limen::property::Table& limen::graph::DrawDefaults::properties() {
	using Self = limen::graph::DrawDefaults;
	using Cull = limen::renderer::Cull;
	static const auto table = limen::property::table<Self>( "draw defaults", {
		LIMEN_PROPERTY( frontFace, "graph.renderer.front face", "front face winding; auto = as its model's faces wind (renderer.invert)" ).named( { { "auto", AUTO }, { "cw", CW }, { "ccw", CCW } } ).effects( REDRAW ),
		LIMEN_PROPERTY( cull, "graph.renderer.cull mode", "culled faces; none if a material culls none" ).named( { { "back", (int64_t) Cull::BACK }, { "front", (int64_t) Cull::FRONT }, { "none", (int64_t) Cull::NONE }, { "both", (int64_t) Cull::BOTH } } ).effects( REDRAW ),
		LIMEN_PROPERTY( skinned, "graph.renderer.skinned", "skinned (animated)" ).effects( REDRAW | SKIN | WAKE ),
		LIMEN_PROPERTY( separate, "graph.renderer.separate", "draw each mesh alone, not instanced" ).effects( REDRAW ),
		LIMEN_PROPERTY( render, "graph.renderer.render", "draw its meshes" ).effects( REDRAW ),
		LIMEN_PROPERTY( shaders.vertex, "graph.shaders.vertex", "vertex shader (skinned./instanced. prefixed)" ).effects( REDRAW ).file(),
		LIMEN_PROPERTY( shaders.geometry, "graph.shaders.geometry", "geometry shader; none = off" ).effects( REDRAW ).file(),
		LIMEN_PROPERTY( shaders.fragment, "graph.shaders.fragment", "fragment shader; none = deferred's (forward's if blended)" ).effects( REDRAW ).file(),
		LIMEN_PROPERTY( shaders.depth, "graph.shaders.depth.fragment", "shadow map fragment shader" ).effects( REDRAW ).file(),
		LIMEN_PROPERTY( shaders.culling, "graph.shaders.culling.compute", "culling shader; none = renderer's" ).effects( REDRAW ).file(),
		LIMEN_PROPERTY( shaders.skinning, "graph.shaders.skinning.compute", "skinning shader for ray tracing" ).effects( REDRAW ).file(),
		LIMEN_PROPERTY( ambientFollow, "graph.ambient.follow", "meshes lit by where they move" ).effects( FOLLOW ),
		LIMEN_PROPERTY( drawArmature, "graph.debug.draw.armature", "draw bones" ).effects( WAKE ),
	} );
	return table;
}
const limen::property::Table& limen::graph::LightDefaults::properties() {
	using Self = limen::graph::LightDefaults;
	static const auto table = limen::property::table<Self>( "light defaults", {
		LIMEN_PROPERTY( scale, "graph.lights.scale", "imported light brightness scale" ).min( 0 ),
		LIMEN_PROPERTY( shadows, "graph.lights.shadows", "imported lights cast shadows" ),
		LIMEN_PROPERTY( bias, "graph.lights.bias", "imported lights' shadow bias; unset = own" ),
		LIMEN_PROPERTY( sun.scale, "graph.lights.sun.scale", "sun brightness" ).min( 0 ),
		LIMEN_PROPERTY( sun.shadows, "graph.lights.sun.shadows", "sun casts shadows" ),
		LIMEN_PROPERTY( sun.resolution, "graph.lights.sun.resolution", "sun shadow map size" ),
		LIMEN_PROPERTY( sun.cascades, "graph.lights.sun.cascades", "sun shadow cascades, metres; none = light's" ),
		LIMEN_PROPERTY( still, "graph.debug.static", "lights ignore the graph" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::PlayerSpawn::properties() {
	using Self = limen::graph::PlayerSpawn;
	static const auto table = limen::property::table<Self>( "player spawn", {
		LIMEN_PROPERTY( player, "graph.player", "player file at info_player_start; none = player.json or stock" ).file(),
	} );
	return table;
}

limen::stl::vector<const limen::description::Description*> limen::graph::layersOf( const limen::graph::ImportContext& import ) {
	limen::stl::vector<const limen::description::Description*> out;
	if ( const auto& imported = import.model->imported ) out.emplace_back( imported.get() );
	for ( const auto& layer : import.layers ) if ( layer ) out.emplace_back( layer.get() );
	return out;
}
limen::stl::vector<const limen::description::Description*> limen::graph::layersOf( const limen::Object& root ) {
	limen::stl::vector<const limen::description::Description*> out;
	if ( const auto& imported = limen::graph::modelOf( root ).imported ) out.emplace_back( imported.get() );
	if ( const auto* origin = limen::description::originOf( root ) ) for ( const auto* layer : origin->layers() ) if ( layer ) out.emplace_back( layer );
	return out;
}
const limen::property::Table& limen::graph::importerTable() { static const auto table = limen::property::prefixed( limen::graph::Importer::properties(), "graph", "importer" ); return table; }
const limen::property::Table& limen::graph::exporterTable() { static const auto table = limen::property::prefixed( limen::graph::Exporter::ofExport(), "graph", "exporter" ); return table; }

const limen::graph::DrawDefaults& limen::graph::drawDefaultsOf( const limen::Object& root ) {
	static const limen::graph::DrawDefaults none;
	const auto* defaults = root.getComponentPointer<limen::graph::DrawDefaults>();
	return defaults ? *defaults : none;
}
const limen::graph::Streaming& limen::graph::streamsOf( const limen::Object& root ) {
	static const limen::graph::Streaming none;
	const auto* streams = root.getComponentPointer<limen::graph::Streaming>();
	return streams ? *streams : none;
}

limen::stl::vector<std::shared_ptr<const limen::description::Description>> limen::graph::descriptionOf( limen::Object& entity ) {
	limen::stl::vector<std::shared_ptr<const limen::description::Description>> out;
	if ( const auto* origin = limen::description::originOf( entity ) ) out = origin->shared();
	if ( limen::graph::instanceOf( entity ) ) {
		const auto layers = limen::graph::layersOf( entity );
		limen::description::Builder changed;
		// each table where it differs from its layers, derived fields excepted
		const auto diff = [&]( const limen::property::Table& table, const auto& now ) {
			std::remove_cvref_t<decltype( now )> layered;
			limen::description::load( layers, table, &layered );
			for ( const auto& property : table.properties ) if ( !property.derived && !property.codec->equal( property.in( &now ), property.in( &layered ) ) ) changed.set( property.name, *property.codec, property.in( &now ) );
		};
		if ( entity.hasComponent<limen::graph::Importer>() ) diff( limen::graph::importerTable(), entity.getComponent<limen::graph::Importer>() );
		if ( entity.hasComponent<limen::graph::DrawDefaults>() ) diff( limen::graph::DrawDefaults::properties(), entity.getComponent<limen::graph::DrawDefaults>() );
		if ( entity.hasComponent<limen::BakingBehavior::State>() ) diff( limen::BakingBehavior::State::ofGraph(), entity.getComponent<limen::BakingBehavior::State>() );
		if ( const auto* animator = limen::animator::of( entity ) ) diff( limen::Animator::Rigging::properties(), animator->rigging );
		out.emplace_back( std::make_shared<const limen::description::Description>( changed.build() ) );
	}
	return out;
}
limen::stl::vector<std::shared_ptr<const limen::description::Description>> limen::graph::descriptionOf( const limen::stl::string& file ) {
	limen::stl::vector<std::shared_ptr<const limen::description::Description>> out;
	const auto* described = limen::description::load( file );
	if ( !described ) return out;
	auto chain = described->chain();
	std::reverse( chain.begin(), chain.end() );
	for ( const auto* layer : chain ) out.emplace_back( std::shared_ptr<const limen::description::Description>(), layer ); // owned by the cache, never freed
	return out;
}

const limen::property::Table& limen::graph::Exporter::properties() {
	using Self = limen::graph::Exporter;
	static const auto table = limen::property::table<Self>( "exporter", {
		LIMEN_PROPERTY( pack, "exporter.pack", "one .pack file (off: a folder)" ),
		LIMEN_PROPERTY( everything, "exporter.everything", "pack everything (off: shared assets go to data/)" ),
		LIMEN_PROPERTY( shared, "exporter.shared", "where shared assets go" ),
		LIMEN_PROPERTY( target, "exporter.target", "platform variants: both, PC, Dreamcast" ).among( { "both", "pc", "dreamcast" } ),
		LIMEN_PROPERTY( compression, "exporter.compression", "compression; auto = engine's, none = off" ),
		LIMEN_PROPERTY( strips, "exporter.strips", "also write strips (PVR)" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Exporter::ofExport() {
	using Self = limen::graph::Exporter;
	static const auto table = []{
		auto t = properties();
		t.name = "exporter";
		for ( auto&& property : {
			LIMEN_PROPERTY( enabled, "exporter.enabled", "export after import" ),
			LIMEN_PROPERTY( path, "exporter.path", "export path; none = beside source" ),
			LIMEN_PROPERTY( into, "exporter.into", "folder inside the pack being made" ),
		} ) t.properties.emplace_back( property );
		return t;
	}();
	return table;
}
const limen::property::Table& limen::graph::Importer::properties() {
	using Self = limen::graph::Importer;
	using Filter = limen::renderer::TextureFilter;
	static const auto table = limen::property::table<Self>( "importer", {
		LIMEN_PROPERTY( unwrap, "exporter.unwrap", "lightmap unwrap; meshes = per meshes.<id>.unwrap" ).named( { { "none", NONE }, { "all", ALL }, { "meshes", MESHES }, { "tagged", MESHES } } ),
		LIMEN_PROPERTY( optimize.enabled, "exporter.optimize.enabled", "optimize meshes (meshopt; meshes.<id>.optimize overrides)" ).was( "exporter.optimize" ),
		LIMEN_PROPERTY( optimize.level, "exporter.optimize.level", "optimization level" ),
		LIMEN_PROPERTY( optimize.simplify, "exporter.optimize.simplify", "triangles kept when simplified; 1 = all" ).range( 0, 1 ),
		LIMEN_PROPERTY( optimize.print, "exporter.optimize.print", "print results" ),
		LIMEN_PROPERTY( optimize.indicesOnly, "exporter.optimize.indicesOnly", "optimize indices only" ),
		LIMEN_PROPERTY( optimize.lods, "exporter.optimize.lods", "make LODs" ),
		LIMEN_PROPERTY( unwrapper, "baking.unwrapper", "xatlas if built, else the engine's" ),
		LIMEN_PROPERTY( page, "baking.resolution", "lightmap page size, texels; 0 = 2048 (xatlas: its own); its baker's" ),
		LIMEN_PROPERTY( unwrapping.padding, "baking.unwrap.padding", "chart padding, texels (engine's unwrapper)" ),
		LIMEN_PROPERTY( unwrapping.texelsPerUnit, "baking.unwrap.texelsPerUnit", "texels per unit; 0 = fill the page" ),
		LIMEN_PROPERTY( unwrapping.angle, "baking.unwrap.angle", "chart crease angle, degrees" ),
		LIMEN_PROPERTY( xatlas.useInputMeshUvs, "baking.settings.useInputMeshUvs", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.maxIterations, "baking.settings.maxIterations", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.maxChartSize, "baking.settings.maxChartSize", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.padding, "baking.settings.padding", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.texelsPerUnit, "baking.settings.texelsPerUnit", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.bilinear, "baking.settings.bilinear", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.blockAlign, "baking.settings.blockAlign", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.bruteForce, "baking.settings.bruteForce", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.createImage, "baking.settings.createImage", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.rotateChartsToAxis, "baking.settings.rotateChartsToAxis", "xatlas's" ),
		LIMEN_PROPERTY( xatlas.rotateCharts, "baking.settings.rotateCharts", "xatlas's" ),
		LIMEN_PROPERTY( sanitizer.windingOrder, "sanitizer.winding order", "make face winding consistent (glTF)" ),
		LIMEN_PROPERTY( sanitizer.normals, "sanitizer.normals", "rebuild normals (glTF)" ),
		LIMEN_PROPERTY( sanitizer.tangents, "sanitizer.tangents", "rebuild tangents (glTF)" ),
		LIMEN_PROPERTY( grid.size, "grid.size", "cells along x, y, z (each a lightmap, draw, region); 0 = off" ),
		LIMEN_PROPERTY( grid.epsilon, "grid.epsilon", "grid cut snap distance" ),
		LIMEN_PROPERTY( grid.print, "grid.print", "print the grid cut" ),
		LIMEN_PROPERTY( grid.clip, "grid.clip", "clip triangles to cells" ),
		LIMEN_PROPERTY( grid.cleanup, "grid.cleanup", "remove what the cut leaves empty" ),
		LIMEN_PROPERTY( print.images, "debug.print.images", "print images (glTF)" ),
		LIMEN_PROPERTY( print.textures, "debug.print.textures", "print textures" ),
		LIMEN_PROPERTY( print.materials, "debug.print.materials", "print materials" ),
		LIMEN_PROPERTY( print.meshes, "debug.print.meshes", "print meshes" ),
		LIMEN_PROPERTY( print.skins, "debug.print.skins", "print skins" ),
		LIMEN_PROPERTY( print.animations, "debug.print.animations", "print animations" ),
		LIMEN_PROPERTY( print.lights, "debug.print.lights", "print lights" ),
		LIMEN_PROPERTY( print.tree, "debug.print.tree", "print node tree on load" ),
		LIMEN_PROPERTY( parented, "debug.parent node transforms", "apply parent node transforms to meshes" ),
		LIMEN_PROPERTY( simple, "debug.simple", "only the world keeps its mesh" ),
		LIMEN_PROPERTY( key, "key", "storage name prefix" ),
		LIMEN_PROPERTY( ownStore, "storage.own", "keeps its own storage (not the scene's)" ),
		LIMEN_PROPERTY( invert, "renderer.invert", "clockwise faces, x flipped (glTF); drawn so when front face is auto" ),
		LIMEN_PROPERTY( flipTextures, "renderer.flip textures", "flip images on import" ),
		LIMEN_PROPERTY( atlas, "renderer.atlas", "atlas images on import" ),
		LIMEN_PROPERTY( alphaMode, "renderer.alpha mode", "blending override (opaque, blend, mask)" ),
		LIMEN_PROPERTY( filter, "renderer.filter", "image filter over each image's own; none = its own, else linear" ).named( { { "linear", (int64_t) Filter::LINEAR }, { "nearest", (int64_t) Filter::NEAREST }, { "none", 0xFF } } ),
		LIMEN_PROPERTY( strips, "renderer.strips", "read saved meshes as strips where drawn so" ),
		LIMEN_PROPERTY( minified, "renderer.minified", "read saved meshes minified where drawn so" ),
		LIMEN_PROPERTY( minifyNormals, "minify.normals", "minified meshes keep normals" ),
		LIMEN_PROPERTY( lightmap, "lights.lightmap", "draw baked lightmaps; auto = unless stale" ).among( ::toggles() ),
		LIMEN_PROPERTY( stream.enabled, "stream.enabled", "stream nearby meshes and images; auto = renderer's" ).among( ::toggles() ),
		LIMEN_PROPERTY( stream.textures, "stream.textures", "stream images" ),
		LIMEN_PROPERTY( stream.texturesPerReload, "stream.textures per reload", "images read per reload; 0 = all" ).min( 0 ),
		LIMEN_PROPERTY( stream.detail, "stream.detail", "read far-only images at half size" ),
		LIMEN_PROPERTY( stream.detailPerReload, "stream.detail per reload", "images resized per reload" ).min( 0 ),
		LIMEN_PROPERTY( stream.animations, "stream.animations", "stream animations as played" ),
		LIMEN_PROPERTY( stream.radius, "stream.radius", "stream radius, metres; 0 = off" ).min( 0 ),
		LIMEN_PROPERTY( stream.every, "stream.every", "stream check interval, seconds" ).min( 0 ),
		LIMEN_PROPERTY( parts.materials, "materials", "material overrides by place" ),
		LIMEN_PROPERTY( parts.meshes, "meshes", "mesh overrides by place (unwrap, optimize, lightmap scale, grid)" ),
		LIMEN_PROPERTY( parts.images, "images", "image overrides by place (filter)" ),
		LIMEN_PROPERTY( valve.lod, "valve.lod", "model LOD" ),
		LIMEN_PROPERTY( valve.scale, "valve.scale", "model scale; unset = the game's" ),
		LIMEN_PROPERTY( valve.body, "valve.body", "model body group" ),
		LIMEN_PROPERTY( valve.skin, "valve.skin", "model skin" ),
		LIMEN_PROPERTY( valve.animations, "valve.animations", "sequences as animations: true = all, or names" ),
		LIMEN_PROPERTY( valve.sequences, "valve.sequences", "sequences used as animations (ragdoll's too)" ),
		LIMEN_PROPERTY( valve.chunkTriangles, "valve.chunks.triangles", "max triangles per world chunk" ),
		LIMEN_PROPERTY( valve.chunkMetres, "valve.chunks.metres", "max world chunk size, metres" ),
		LIMEN_PROPERTY( dark.idle, "dark.creatures.idle", "creatures stand in their idle pose" ),
	} );
	return table;
}
