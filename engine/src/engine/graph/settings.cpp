// a graph's uf::property tables, each read by its consumer: the importer's at read, the instance's on its root; and their changes for export
#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/description/description.h>
#include "../ext/baking/behavior.h"

#include <algorithm>

namespace {
	// a toggle's values
	const ext::json::Value& toggles() {
		static const ext::json::Value values = []{ ext::json::Value v; v.emplace_back( false ); v.emplace_back( true ); v.emplace_back( "auto" ); return v; }();
		return values;
	}
}

const uf::property::Table& uf::graph::DrawDefaults::properties() {
	using Self = uf::graph::DrawDefaults;
	using Cull = uf::renderer::Cull;
	static const auto table = uf::property::table<Self>( "draw defaults", {
		UF_PROPERTY( frontFace, "graph.renderer.front face", "front face winding; auto = as its model's faces wind (renderer.invert)" ).named( { { "auto", AUTO }, { "cw", CW }, { "ccw", CCW } } ).effects( REDRAW ),
		UF_PROPERTY( cull, "graph.renderer.cull mode", "culled faces; none if a material culls none" ).named( { { "back", (int64_t) Cull::BACK }, { "front", (int64_t) Cull::FRONT }, { "none", (int64_t) Cull::NONE }, { "both", (int64_t) Cull::BOTH } } ).effects( REDRAW ),
		UF_PROPERTY( skinned, "graph.renderer.skinned", "skinned (animated)" ).effects( REDRAW | SKIN | WAKE ),
		UF_PROPERTY( separate, "graph.renderer.separate", "draw each mesh alone, not instanced" ).effects( REDRAW ),
		UF_PROPERTY( render, "graph.renderer.render", "draw its meshes" ).effects( REDRAW ),
		UF_PROPERTY( shaders.vertex, "graph.shaders.vertex", "vertex shader (skinned./instanced. prefixed)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.geometry, "graph.shaders.geometry", "geometry shader; none = off" ).effects( REDRAW ),
		UF_PROPERTY( shaders.fragment, "graph.shaders.fragment", "fragment shader; none = deferred's (forward's if blended)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.depth, "graph.shaders.depth.fragment", "shadow map fragment shader" ).was( "graph.shaders.depth.fragmment" ).effects( REDRAW ),
		UF_PROPERTY( shaders.culling, "graph.shaders.culling.compute", "culling shader; none = renderer's" ).effects( REDRAW ),
		UF_PROPERTY( shaders.skinning, "graph.shaders.skinning.compute", "skinning shader for ray tracing" ).effects( REDRAW ),
		UF_PROPERTY( ambientFollow, "graph.ambient.follow", "meshes lit by where they move" ),
		UF_PROPERTY( drawArmature, "graph.debug.draw.armature", "draw bones" ).effects( WAKE ),
	} );
	return table;
}
const uf::property::Table& uf::graph::LightDefaults::properties() {
	using Self = uf::graph::LightDefaults;
	static const auto table = uf::property::table<Self>( "light defaults", {
		UF_PROPERTY( scale, "graph.lights.scale", "imported light brightness scale" ).min( 0 ),
		UF_PROPERTY( shadows, "graph.lights.shadows", "imported lights cast shadows" ),
		UF_PROPERTY( bias, "graph.lights.bias", "imported lights' shadow bias; unset = own" ),
		UF_PROPERTY( sun.scale, "graph.lights.sun.scale", "sun brightness" ).min( 0 ),
		UF_PROPERTY( sun.shadows, "graph.lights.sun.shadows", "sun casts shadows" ),
		UF_PROPERTY( sun.resolution, "graph.lights.sun.resolution", "sun shadow map size" ),
		UF_PROPERTY( sun.cascades, "graph.lights.sun.cascades", "sun shadow cascades, metres; none = light's" ),
		UF_PROPERTY( still, "graph.debug.static", "lights ignore the graph" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::PlayerSpawn::properties() {
	using Self = uf::graph::PlayerSpawn;
	static const auto table = uf::property::table<Self>( "player spawn", {
		UF_PROPERTY( player, "graph.player", "player file at info_player_start; none = player.json or stock" ),
	} );
	return table;
}

uf::stl::vector<const uf::description::Description*> uf::graph::layersOf( const uf::graph::ImportContext& import ) {
	uf::stl::vector<const uf::description::Description*> out;
	if ( const auto& imported = import.model->imported ) out.emplace_back( imported.get() );
	for ( const auto& layer : import.layers ) if ( layer ) out.emplace_back( layer.get() );
	return out;
}
uf::stl::vector<const uf::description::Description*> uf::graph::layersOf( const uf::Object& root ) {
	uf::stl::vector<const uf::description::Description*> out;
	if ( const auto& imported = uf::graph::modelOf( root ).imported ) out.emplace_back( imported.get() );
	if ( const auto* origin = uf::description::originOf( root ) ) for ( const auto* layer : origin->layers() ) if ( layer ) out.emplace_back( layer );
	return out;
}
const uf::property::Table& uf::graph::importerTable() { static const auto table = uf::property::prefixed( uf::graph::Importer::properties(), "graph", "importer" ); return table; }
const uf::property::Table& uf::graph::exporterTable() { static const auto table = uf::property::prefixed( uf::graph::Exporter::ofGraph(), "graph", "exporter" ); return table; }

const uf::graph::DrawDefaults& uf::graph::drawDefaultsOf( const uf::Object& root ) {
	static const uf::graph::DrawDefaults none;
	const auto* defaults = root.getComponentPointer<uf::graph::DrawDefaults>();
	return defaults ? *defaults : none;
}
const uf::graph::Streaming& uf::graph::streamsOf( const uf::Object& root ) {
	static const uf::graph::Streaming none;
	const auto* streams = root.getComponentPointer<uf::graph::Streaming>();
	return streams ? *streams : none;
}

uf::stl::vector<std::shared_ptr<const uf::description::Description>> uf::graph::descriptionOf( uf::Object& entity ) {
	uf::stl::vector<std::shared_ptr<const uf::description::Description>> out;
	if ( const auto* origin = uf::description::originOf( entity ) ) out = origin->shared();
	if ( uf::graph::instanceOf( entity ) ) {
		const auto layers = uf::graph::layersOf( entity );
		uf::description::Builder changed;
		// each table where it differs from its layers, derived fields excepted
		const auto diff = [&]( const uf::property::Table& table, const auto& now ) {
			std::remove_cvref_t<decltype( now )> layered;
			uf::description::load( layers, table, &layered );
			for ( const auto& property : table.properties ) if ( !property.derived && !property.codec->equal( property.in( &now ), property.in( &layered ) ) ) changed.set( property.name, *property.codec, property.in( &now ) );
		};
		if ( entity.hasComponent<uf::graph::Importer>() ) diff( uf::graph::importerTable(), entity.getComponent<uf::graph::Importer>() );
		if ( entity.hasComponent<uf::graph::DrawDefaults>() ) diff( uf::graph::DrawDefaults::properties(), entity.getComponent<uf::graph::DrawDefaults>() );
		if ( entity.hasComponent<uf::graph::LightDefaults>() ) diff( uf::graph::LightDefaults::properties(), entity.getComponent<uf::graph::LightDefaults>() );
		if ( entity.hasComponent<ext::BakingBehavior::Metadata>() ) diff( ext::BakingBehavior::Metadata::ofGraph(), entity.getComponent<ext::BakingBehavior::Metadata>() );
		if ( const auto* animator = uf::animator::of( entity ) ) diff( uf::Animator::Rigging::properties(), animator->rigging );
		out.emplace_back( std::make_shared<const uf::description::Description>( changed.build() ) );
	}
	return out;
}
uf::stl::vector<std::shared_ptr<const uf::description::Description>> uf::graph::descriptionOf( const uf::stl::string& file ) {
	uf::stl::vector<std::shared_ptr<const uf::description::Description>> out;
	const auto* described = uf::description::load( file );
	if ( !described ) return out;
	auto chain = described->chain();
	std::reverse( chain.begin(), chain.end() );
	for ( const auto* layer : chain ) out.emplace_back( std::shared_ptr<const uf::description::Description>(), layer ); // owned by the cache, never freed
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
const uf::property::Table& uf::graph::Importer::properties() {
	using Self = uf::graph::Importer;
	using Filter = uf::renderer::TextureFilter;
	static const auto table = uf::property::table<Self>( "importer", {
		UF_PROPERTY( unwrap, "exporter.unwrap", "lightmap unwrap; meshes = per meshes.<id>.unwrap" ).named( { { "none", NONE }, { "all", ALL }, { "meshes", MESHES }, { "tagged", MESHES } } ),
		UF_PROPERTY( optimize.enabled, "exporter.optimize.enabled", "optimize meshes (meshopt; meshes.<id>.optimize overrides)" ).was( "exporter.optimize" ),
		UF_PROPERTY( optimize.level, "exporter.optimize.level", "optimization level" ),
		UF_PROPERTY( optimize.simplify, "exporter.optimize.simplify", "triangles kept when simplified; 1 = all" ).range( 0, 1 ),
		UF_PROPERTY( optimize.print, "exporter.optimize.print", "print results" ),
		UF_PROPERTY( optimize.indicesOnly, "exporter.optimize.indicesOnly", "optimize indices only" ),
		UF_PROPERTY( optimize.lods, "exporter.optimize.lods", "make LODs" ),
		UF_PROPERTY( unwrapper, "baking.unwrapper", "xatlas if built, else the engine's" ),
		UF_PROPERTY( page, "baking.resolution", "lightmap page size, texels; 0 = 2048 (xatlas: its own); its baker's" ),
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
		UF_PROPERTY( grid.size, "grid.size", "cells along x, y, z (each a lightmap, draw, region); 0 = off" ),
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
		UF_PROPERTY( print.stats, "debug.print.stats", "print stats on load" ),
		UF_PROPERTY( print.tree, "debug.print.tree", "print node tree on load" ),
		UF_PROPERTY( parented, "debug.parent node transforms", "apply parent node transforms to meshes" ),
		UF_PROPERTY( simple, "debug.simple", "only the world keeps its mesh" ),
		UF_PROPERTY( key, "key", "storage name prefix" ),
		UF_PROPERTY( ownStore, "storage.own", "keeps its own storage (not the scene's)" ),
		UF_PROPERTY( invert, "renderer.invert", "clockwise faces, x flipped (glTF); drawn so when front face is auto" ),
		UF_PROPERTY( flipTextures, "renderer.flip textures", "flip images on import" ),
		UF_PROPERTY( atlas, "renderer.atlas", "atlas images on import" ),
		UF_PROPERTY( alphaMode, "renderer.alpha mode", "blending override (opaque, blend, mask)" ),
		UF_PROPERTY( filter, "renderer.filter", "default image filter" ).named( { { "linear", (int64_t) Filter::LINEAR }, { "nearest", (int64_t) Filter::NEAREST } } ),
		UF_PROPERTY( strips, "renderer.strips", "read saved meshes as strips where drawn so" ),
		UF_PROPERTY( minified, "renderer.minified", "read saved meshes minified where drawn so" ),
		UF_PROPERTY( minifyNormals, "minify.normals", "minified meshes keep normals" ),
		UF_PROPERTY( lightmap, "lights.lightmap", "draw baked lightmaps; auto = unless stale" ).among( ::toggles() ),
		UF_PROPERTY( stream.enabled, "stream.enabled", "stream nearby meshes and images; auto = renderer's" ).among( ::toggles() ),
		UF_PROPERTY( stream.textures, "stream.textures", "stream images" ),
		UF_PROPERTY( stream.texturesPerReload, "stream.textures per reload", "images read per reload; 0 = all" ).min( 0 ),
		UF_PROPERTY( stream.detail, "stream.detail", "read far-only images at half size" ),
		UF_PROPERTY( stream.detailPerReload, "stream.detail per reload", "images resized per reload" ).min( 0 ),
		UF_PROPERTY( stream.animations, "stream.animations", "stream animations as played" ),
		UF_PROPERTY( stream.radius, "stream.radius", "stream radius, metres; 0 = off" ).min( 0 ),
		UF_PROPERTY( stream.every, "stream.every", "stream check interval, seconds" ).min( 0 ),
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
