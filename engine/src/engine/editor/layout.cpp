#include "common.h"

#if LIMEN_USE_IMGUI
// the panels' layout, the top bar, the Map toolbar and tab, and wiring the widgets
namespace limen::editor::internal {
	limen::stl::unordered_map<limen::stl::string, uint32_t> widgetIds;
	ext::json::Value parsed( const limen::stl::string& text ) { ext::json::Value j; ext::json::decode( j, text ); return j; }
	limen::gui::Panel* addPanel( limen::gui::Panel& into, const limen::stl::string& definition ) { return into.add( limen::gui::make( ::parsed( definition ) ) ); }
	void mix( size_t& seed, size_t value ) { seed ^= value + 0x9e3779b9 + ( seed << 6 ) + ( seed >> 2 ); }
	// the editor's panels (limen::gui): a top bar, the outline on the left, the inspector on the right; the world gets the mouse elsewhere
	// to-do: probably read the layout from disk
	const char* LAYOUT = R"layout({ "name": "editor", "mouse": false, "children": [
		{ "name": "bar", "dock": "top", "ground": true, "padding": [ 8, 4, 8, 4 ], "children": [
			{ "kind": "label", "name": "scene", "dock": "left", "margin": [ 0, 0, 24, 0 ] },
			{ "kind": "button", "name": "mode.entities", "text": "Entities", "dock": "left", "tooltip": "(M) Place and change entities" },
			{ "kind": "button", "name": "mode.map", "text": "Build", "dock": "left", "margin": [ 0, 0, 24, 0 ], "tooltip": "(M) Build the map" },
			{ "kind": "button", "name": "move", "text": "Move", "dock": "left", "tooltip": "(W) Handles that move" },
			{ "kind": "button", "name": "rotate", "text": "Rotate", "dock": "left", "tooltip": "(E) Handles that turn" },
			{ "kind": "button", "name": "scale", "text": "Scale", "dock": "left", "tooltip": "(R) Handles that scale" },
			{ "kind": "button", "name": "space", "text": "World", "dock": "left", "margin": [ 4, 0, 24, 0 ], "tooltip": "Handles along the world's axes or the selection's" },
			{ "kind": "label", "name": "clock", "dock": "right", "width": 132 },
			{ "kind": "button", "name": "step", "text": "Step", "dock": "right", "margin": [ 0, 0, 8, 0 ], "tooltip": "One step of the paused simulation" },
			{ "kind": "button", "name": "play", "text": "Pause", "dock": "right", "tooltip": "Run or pause the simulation" },
			{ "kind": "button", "name": "save", "text": "Save", "dock": "right", "margin": [ 0, 0, 24, 0 ], "tooltip": "(Ctrl+S) Save" },
			{ "kind": "button", "name": "redo", "text": "Redo", "dock": "right", "margin": [ 0, 0, 4, 0 ], "tooltip": "(Ctrl+Y) Redo" },
			{ "kind": "button", "name": "undo", "text": "Undo", "dock": "right", "tooltip": "(Ctrl+Z) Undo" }
		] },
		{ "name": "outline", "dock": "left", "width": 300, "resizable": [ 160, 0 ], "ground": true, "padding": 6, "children": [
			{ "kind": "tabs", "name": "sidebar", "dock": "fill", "children": [
				{ "name": "scenePage", "title": "Scene", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "entry", "name": "filter", "hint": "filter", "dock": "top", "margin": [ 0, 0, 0, 6 ] },
					{ "kind": "tree", "name": "entities", "dock": "fill", "scroll": "both", "menu": [ "Duplicate", "Delete", "Frame", "Save as prefab" ] },
					{ "kind": "list", "name": "found", "dock": "fill", "visible": false }
				] },
				{ "name": "worldPage", "title": "World", "padding": [ 0, 6, 0, 0 ], "scroll": true, "children": [
					{ "kind": "section", "title": "Bake", "open": true, "dock": "top", "fit": true, "padding": [ 4, 4, 0, 8 ], "children": [
						{ "dock": "top", "fit": true, "children": [
							{ "kind": "label", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 8 ], "textColor": [ 0.55, 0.57, 0.62, 1 ], "text": "Scene lightmap (needs `exporter.unwrap`)" },
							{ "name": "bake.settings", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ] },
							{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Grid (cells)", "dock": "left", "width": "45%" }, { "kind": "number", "name": "bake.grid.x", "integer": true, "speed": 1, "min": 1, "max": 64, "dock": "left", "width": "18%", "tooltip": "Cells along x, a lightmap each" }, { "kind": "number", "name": "bake.grid.y", "integer": true, "speed": 1, "min": 1, "max": 64, "dock": "left", "width": "18%", "tooltip": "Cells along y" }, { "kind": "number", "name": "bake.grid.z", "integer": true, "speed": 1, "min": 1, "max": 64, "dock": "fill", "tooltip": "Cells along z" } ] },
							{ "kind": "label", "name": "bake.target", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 6 ] },
							{ "kind": "button", "name": "bake.go", "text": "Bake", "dock": "top", "height": 32, "margin": [ 0, 0, 0, 8 ] },
							{ "kind": "label", "name": "bake.result", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 6 ] },
							{ "kind": "button", "name": "bake.reload", "text": "Reload Scene", "dock": "top", "height": 30, "visible": false }
						] }
					] },
					{ "kind": "section", "title": "Export", "open": true, "dock": "top", "fit": true, "padding": [ 4, 4, 0, 8 ], "children": [
						{ "dock": "top", "fit": true, "children": [
							{ "name": "export.settings", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ] },
							{ "kind": "button", "name": "export.go", "text": "Export", "dock": "top", "height": 32, "margin": [ 0, 0, 0, 8 ] },
							{ "kind": "label", "name": "export.result", "dock": "top", "wrap": true }
						] }
					] },
					{ "kind": "section", "title": "Stream", "open": true, "dock": "top", "fit": true, "padding": [ 4, 4, 0, 8 ], "children": [
						{ "dock": "top", "fit": true, "children": [
							{ "name": "stream.settings", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ] },
							{ "kind": "label", "name": "stream.status", "dock": "top", "wrap": true }
						] }
					] }
				] },
				{ "name": "buildPage", "title": "Build", "padding": [ 0, 6, 0, 0 ], "scroll": true, "children": [
					{ "name": "map.head", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ], "children": [
						{ "dock": "top", "height": 30, "children": [
							{ "kind": "button", "name": "map.select", "text": "Select", "dock": "left", "width": "33%", "tooltip": "(Esc) A click picks" },
							{ "kind": "button", "name": "map.block", "text": "Block", "dock": "left", "width": "33%", "tooltip": "(B) Drag its base, then its height" },
							{ "kind": "button", "name": "map.polygon", "text": "Polygon", "dock": "fill", "tooltip": "(P) Click its corners, then its height" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 6 ], "children": [
							{ "kind": "button", "name": "map.walls", "text": "Walls", "dock": "left", "width": "33%", "tooltip": "(Shift+P) Click along them, then their height" },
							{ "kind": "button", "name": "map.cut", "text": "Cut", "dock": "left", "width": "33%", "tooltip": "(X) Click cuts, Shift+click cuts away the far side, Ctrl+click mirrors the near side; Tab turns it" },
							{ "kind": "button", "name": "map.brush", "text": "Blend", "dock": "fill", "tooltip": "(V) Paint toward the material's blend textures" } ] },
						{ "dock": "top", "height": 30, "children": [
							{ "kind": "label", "text": "Grid", "dock": "left", "width": "17%" },
							{ "kind": "number", "name": "map.step", "min": 0.015625, "max": 64, "speed": 0.01, "dock": "left", "width": "33%", "tooltip": "([ ]) Its step (m)" },
							{ "kind": "label", "text": "Height", "dock": "left", "width": "20%", "margin": [ 8, 0, 0, 0 ] },
							{ "kind": "number", "name": "map.height", "speed": 0.05, "dock": "fill", "tooltip": "(PgUp PgDn) The ground the tools draw on (m)" } ] }
					] },
					{ "name": "map.materials", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ], "children": [
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 4 ], "children": [
							{ "kind": "label", "text": "Material", "dock": "left", "width": "30%", "textColor": [ 0.55, 0.57, 0.62, 1 ] },
							{ "kind": "entry", "name": "map.material.filter", "hint": "filter", "dock": "fill" } ] },
						{ "name": "map.material.grid", "dock": "top", "height": 190, "scroll": true }
					] },
					{ "name": "map.brushOps", "dock": "top", "fit": true, "visible": false, "margin": [ 0, 12, 0, 0 ], "children": [
						{ "kind": "label", "text": "Blend", "dock": "top", "margin": [ 0, 0, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Toward", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.brush.weight", "min": 0, "max": 1, "speed": 0.01, "dock": "fill", "tooltip": "0 the textures, 1 the blend's" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Radius (m)", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.brush.radius", "min": 0.01, "max": 64, "speed": 0.01, "dock": "fill" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Strength", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.brush.strength", "min": 0, "max": 1, "speed": 0.01, "dock": "fill" } ] },
						{ "kind": "button", "name": "map.blend", "text": "Set the chosen", "dock": "top", "height": 30, "tooltip": "Paint the chosen toward Toward" }
					] }
				] },
				{ "name": "settingsPage", "title": "Settings", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "entry", "name": "settings.filter", "hint": "filter", "dock": "top", "margin": [ 0, 0, 0, 6 ] },
					{ "kind": "label", "name": "settings.result", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 6 ] },
					{ "name": "settings.list", "dock": "fill", "scroll": true, "padding": [ 0, 0, 4, 0 ] }
				] }
			] }
		] },
		{ "name": "inspector", "dock": "right", "width": 345, "resizable": [ 200, 0 ], "ground": true, "padding": 6, "children": [
			{ "kind": "tabs", "name": "inspect", "dock": "fill", "children": [
				{ "name": "editPage", "title": "Edit", "padding": [ 0, 6, 0, 0 ], "scroll": true, "children": [
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 10 ], "children": [
						{ "kind": "button", "name": "map.vertex", "text": "Vertex", "dock": "left", "width": "25%", "tooltip": "(1) Pick vertices" },
						{ "kind": "button", "name": "map.edge", "text": "Edge", "dock": "left", "width": "25%", "tooltip": "(2) Pick edges" },
						{ "kind": "button", "name": "map.face", "text": "Face", "dock": "left", "width": "25%", "tooltip": "(3) Pick faces" },
						{ "kind": "button", "name": "map.object", "text": "Object", "dock": "fill", "tooltip": "(4) Pick objects" } ] },
					{ "name": "map.objectOps", "dock": "top", "fit": true, "children": [
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 10 ], "children": [
							{ "kind": "button", "name": "map.union", "text": "Union", "dock": "left", "width": "33%", "tooltip": "The blue and orange objects as one" },
							{ "kind": "button", "name": "map.subtract", "text": "Subtract", "dock": "left", "width": "33%", "tooltip": "The blue object less the orange" },
							{ "kind": "button", "name": "map.intersect", "text": "Intersect", "dock": "fill", "tooltip": "Where the blue and orange objects overlap" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.flip", "text": "Flip", "dock": "left", "width": "33%", "tooltip": "Its faces turned inside out" },
							{ "kind": "button", "name": "map.convert", "text": "To mesh", "dock": "fill", "tooltip": "The selected model made part of the map" } ] }
					] },
					{ "name": "map.vertexOps", "dock": "top", "fit": true, "visible": false, "children": [
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.v.merge", "text": "Merge", "dock": "left", "width": "33%", "tooltip": "(Ctrl+M) Merge them into one" },
							{ "kind": "button", "name": "map.v.connect", "text": "Connect", "dock": "left", "width": "33%", "tooltip": "(C) Join two across their face" },
							{ "kind": "button", "name": "map.v.remove", "text": "Remove", "dock": "fill", "tooltip": "(Delete) Take them out" } ] }
					] },
					{ "name": "map.edgeOps", "dock": "top", "fit": true, "visible": false, "children": [
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 6 ], "children": [ { "kind": "label", "text": "Width (m)", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.e.amount", "min": 0, "max": 64, "speed": 0.01, "dock": "fill" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.bevel", "text": "Bevel", "dock": "left", "width": "33%", "tooltip": "(Ctrl+B) Bevel by the width" },
							{ "kind": "button", "name": "map.split", "text": "Split", "dock": "left", "width": "33%", "tooltip": "Split each at its middle" },
							{ "kind": "button", "name": "map.e.connect", "text": "Connect", "dock": "fill", "tooltip": "(C) Join their middles across their faces" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.e.merge", "text": "Collapse", "dock": "left", "width": "33%", "tooltip": "(Ctrl+M) Collapse each into a vertex" },
							{ "kind": "button", "name": "map.dissolve", "text": "Dissolve", "dock": "left", "width": "33%", "tooltip": "Join the faces either side" },
							{ "kind": "button", "name": "map.e.remove", "text": "Remove", "dock": "fill", "tooltip": "(Delete) Take them out" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.loop", "text": "Loop", "dock": "left", "width": "33%", "tooltip": "(L) Pick its loop" },
							{ "kind": "button", "name": "map.ring", "text": "Ring", "dock": "left", "width": "33%", "tooltip": "(K) Pick its ring" } ] }
					] },
					{ "name": "map.faceOps", "dock": "top", "fit": true, "visible": false, "children": [
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 6 ], "children": [ { "kind": "label", "text": "Distance (m)", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.amount", "min": 0, "max": 64, "speed": 0.01, "dock": "fill" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.push", "text": "Extrude", "dock": "left", "width": "33%", "tooltip": "(Shift+drag) Extrude by the distance" },
							{ "kind": "button", "name": "map.inset", "text": "Inset", "dock": "left", "width": "33%", "tooltip": "(I) Inset by the distance" },
							{ "kind": "button", "name": "map.thicken", "text": "Thicken", "dock": "fill", "tooltip": "A solid as thick as the distance" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.bridge", "text": "Bridge", "dock": "left", "width": "33%", "tooltip": "Join two faces by a tunnel" },
							{ "kind": "button", "name": "map.combine", "text": "Combine", "dock": "left", "width": "33%", "tooltip": "Join them into one face" },
							{ "kind": "button", "name": "map.remove", "text": "Remove", "dock": "fill", "tooltip": "(Delete) Take them out" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.grow", "text": "Grow", "dock": "left", "width": "33%", "tooltip": "(=) Their neighbours too" },
							{ "kind": "button", "name": "map.shrink", "text": "Shrink", "dock": "left", "width": "33%", "tooltip": "(-) Less the outermost" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 12 ], "children": [
							{ "kind": "button", "name": "map.slice", "text": "Slice", "dock": "left", "width": "33%", "tooltip": "Cut each into a grid of faces" },
							{ "kind": "number", "name": "map.slices.u", "integer": true, "min": 1, "max": 64, "speed": 1, "dock": "left", "width": "33%", "tooltip": "Pieces along" },
							{ "kind": "number", "name": "map.slices.v", "integer": true, "min": 1, "max": 64, "speed": 1, "dock": "fill", "tooltip": "Pieces across" } ] },
						{ "kind": "label", "text": "Texture", "dock": "top", "margin": [ 0, 0, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Scale", "dock": "left", "width": "30%" }, { "kind": "number", "name": "map.texture.scale.u", "label": "U", "speed": 0.01, "dock": "left", "width": "35%", "tooltip": "Metres a repeat" }, { "kind": "number", "name": "map.texture.scale.v", "label": "V", "speed": 0.01, "dock": "fill", "tooltip": "Metres a repeat" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Offset", "dock": "left", "width": "30%" }, { "kind": "number", "name": "map.texture.offset.u", "label": "U", "speed": 0.01, "dock": "left", "width": "35%" }, { "kind": "number", "name": "map.texture.offset.v", "label": "V", "speed": 0.01, "dock": "fill" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.texture.fit", "text": "Fit", "dock": "left", "width": "33%" },
							{ "kind": "button", "name": "map.texture.left", "text": "Left", "dock": "left", "width": "33%" },
							{ "kind": "button", "name": "map.texture.right", "text": "Right", "dock": "fill" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.texture.top", "text": "Top", "dock": "left", "width": "33%" },
							{ "kind": "button", "name": "map.texture.bottom", "text": "Bottom", "dock": "left", "width": "33%" },
							{ "kind": "button", "name": "map.texture.center", "text": "Center", "dock": "fill" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.texture.world", "text": "World", "dock": "left", "width": "33%", "tooltip": "Aligned to the world" },
							{ "kind": "button", "name": "map.texture.face", "text": "Face", "dock": "left", "width": "33%", "tooltip": "Aligned to the face" },
							{ "kind": "button", "name": "map.texture.wrap", "text": "Wrap", "dock": "fill", "tooltip": "Carried on from the first face" } ] },
						{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
							{ "kind": "button", "name": "map.texture.left15", "text": "Turn -15", "dock": "left", "width": "33%" },
							{ "kind": "button", "name": "map.texture.right15", "text": "Turn +15", "dock": "left", "width": "33%" },
							{ "kind": "checkbox", "name": "map.lock", "text": "Lock", "dock": "fill", "tooltip": "Textures follow faces that move" } ] }
					] }
				] },
				{ "name": "entityPage", "title": "Entity", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "label", "name": "nothing", "text": "Nothing selected", "wrap": true, "dock": "top" },
					{ "name": "chosen", "dock": "fill", "scroll": true, "padding": [ 0, 0, 4, 0 ] }
				] },
				{ "name": "materialsPage", "title": "Materials", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "label", "name": "materials.none", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "text": "Nothing selected" },
					{ "name": "materials.list", "dock": "fill", "scroll": true, "padding": [ 0, 0, 4, 0 ] }
				] }
			] }
		] },
		{ "kind": "window", "name": "context", "visible": false, "align": "right", "position": [ -16, 0 ], "size": [ 360, "80%" ], "sizable": true, "padding": 6, "children": [] }
	] })layout"; // custom delimiter: the text contains `)"`

	void syncBar() {
		auto& paused = limen::physics::time::paused;
		const auto text = []( const char* name, const limen::stl::string& to ) { if ( auto* p = ::widget<limen::gui::Label>( name ) ) p->text = to; };
		text( "scene", ::sceneName() );
		text( "play", paused ? "Play" : "Pause" );
		text( "clock", FMT_FORMAT( "{}  {:.2f} s", paused ? "paused" : "running", limen::physics::time::current ) );
		const size_t unsaved = ::toSave();
		text( "save", !unsaved ? limen::stl::string( "Save" ) : FMT_FORMAT( "Save ({})", unsaved ) );
		// only what went wrong is said, as a notice: what an action did shows in the world and the panels
		if ( ::saveStatus.starts_with( "error: " ) ) limen::gui::notice( ::saveStatus.substr( 7 ), limen::gui::Notice::FAIL );
		::saveStatus.clear();
		text( "space", ::gizmo.space == limen::gizmo::Space::WORLD ? "World" : "Local" );
		const auto enable = []( const char* name, bool on ) { if ( auto* p = ::widget( name ) ) p->enabled = on; };
		enable( "step", paused );
		enable( "save", unsaved > 0 );
		enable( "undo", !::undos.empty() || ::open );
		enable( "redo", !::redos.empty() );
		// the active gizmo mode and editor mode
		const auto press = limen::gui::skin().press;
		const std::pair<const char*, limen::gizmo::Mode> modes[] = { { "move", limen::gizmo::Mode::MOVE }, { "rotate", limen::gizmo::Mode::TURN }, { "scale", limen::gizmo::Mode::SIZE } };
		for ( const auto& [ name, mode ] : modes ) if ( auto* p = ::widget( name ) ) p->ground = ::gizmo.mode == mode ? press : pod::Vector4f{};
		if ( auto* p = ::widget( "mode.entities" ) ) p->ground = !::mapper.on ? press : pod::Vector4f{};
		if ( auto* p = ::widget( "mode.map" ) ) p->ground = ::mapper.on ? press : pod::Vector4f{};
		// each mode its own pages: the Scene and World tabs, or Build on the left and Edit on the right
		const auto page = []( const char* name, bool on ) { if ( auto* p = ::widget( name ) ) p->enabled = on; };
		page( "scenePage", !::mapper.on ); page( "worldPage", !::mapper.on ); page( "buildPage", ::mapper.on ); page( "editPage", ::mapper.on );
		for ( const auto& [ tabs, to ] : { std::pair<const char*, const char*>{ "sidebar", ::pageToShow }, { "inspect", ::inspectToShow } } ) if ( auto* t = to ? ::widget<limen::gui::Tabs>( tabs ) : NULL ) {
			for ( auto* p : t->children ) if ( p->name == to ) p->enabled = true; // (before the line above runs again)
			for ( size_t i = 0; i < t->children.size(); ++i ) if ( t->children[i]->name == to ) t->show( (int) i );
		}
		::pageToShow = ::inspectToShow = NULL;
	}
	// Save (the button, Ctrl+S): said only when something is left unsaved
	void saveFromBar() {
		const auto report = ::save();
		if ( ::toSave() ) ::saveStatus = "error: " + report;
		// side panels are at most half the window
		const float half = limen::gui::screen().x * 0.5f;
		if ( auto* p = ::widget( "outline" ) ) p->limits.y = half;
		if ( auto* p = ::widget( "inspector" ) ) p->limits.y = half;
	}

	void buildGui() {
		::gui = new limen::gui::Root;
		::gui->clicks = true; // a control used clicks; coming to one is silent, the editor being dense with them
		::gui->panel = limen::gui::make( ::parsed( ::LAYOUT ) );
		const auto on = []( const char* name, const std::function<void()>& what ) { if ( auto* p = ::widget( name ) ) p->on( "click", [what]( limen::gui::Panel&, const limen::gui::Event& ) { what(); } ); };
		on( "play", []{ limen::physics::time::paused = !limen::physics::time::paused; limen::physics::time::steps = 0; } );
		on( "step", []{ ++limen::physics::time::steps; } );
		on( "save", []{ ::saveFromBar(); } );
		on( "undo", []{ ::step( true ); } );
		on( "redo", []{ ::step( false ); } );
		on( "move", []{ ::gizmo.mode = limen::gizmo::Mode::MOVE; } );
		on( "rotate", []{ ::gizmo.mode = limen::gizmo::Mode::TURN; } );
		on( "scale", []{ ::gizmo.mode = limen::gizmo::Mode::SIZE; } );
		on( "space", []{ ::gizmo.space = ::gizmo.space == limen::gizmo::Space::WORLD ? limen::gizmo::Space::LOCAL : limen::gizmo::Space::WORLD; } );
		const auto chooseUid = []( size_t uid ) {
			auto* e = ::inScene( uid );
			::outlineFor.chosen = uid; // chosen here: syncOutline needn't choose it again
			::choose( e ? (limen::Object*) e : NULL );
		};
		if ( auto* p = ::widget( "entities" ) ) {
			p->on( "change", [chooseUid]( limen::gui::Panel&, const limen::gui::Event& e ) { chooseUid( e.value.as<size_t>( 0 ) ); } );
			p->on( "use", []( limen::gui::Panel&, const limen::gui::Event& ) { ::frame(); } ); // double-click frames it
			p->on( "menu", []( limen::gui::Panel&, const limen::gui::Event& e ) {
				auto* chosen = ::selection();
				const auto what = e.value.as<limen::stl::string>( "" );
				if ( !chosen ) return;
				if ( what == "Duplicate" ) ::saveStatus = ::duplicate( *chosen );
				else if ( what == "Delete" ) ::saveStatus = ::discard( *chosen );
				else if ( what == "Frame" ) ::frame();
				else if ( what == "Save as prefab" ) { ::exportPending = 2; ::exportResult = ""; }
			} );
		}
		if ( auto* p = ::widget( "found" ) ) p->on( "change", [chooseUid]( limen::gui::Panel& list, const limen::gui::Event& ) { chooseUid( list.get( "value" ).as<size_t>( 0 ) ); } );
		// Build mode: the bar's switch, the Build tab's tools, grid and materials, and the Edit tab's elements and their operations
		on( "mode.entities", []{ ::mapMode( false ); } );
		on( "mode.map", []{ ::mapMode( true ); } );
		on( "map.vertex", []{ ::mapElement( 1 ); } );
		on( "map.edge", []{ ::mapElement( 2 ); } );
		on( "map.face", []{ ::mapElement( 3 ); } );
		on( "map.object", []{ ::mapElement( 0 ); } );
		on( "map.select", []{ ::mapTool( 0 ); } );
		on( "map.block", []{ ::mapTool( 1 ); } );
		on( "map.polygon", []{ ::mapTool( 2 ); } );
		on( "map.walls", []{ ::mapTool( 3 ); } );
		on( "map.brush", []{ ::mapTool( ::mapper.brush.on ? 0 : 4 ); } );
		on( "map.cut", []{ ::mapTool( ::mapper.cut.on ? 0 : 5 ); } );
		if ( auto* p = ::widget( "map.step" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.step = std::clamp( e.value.as<float>( ::mapper.step ), 1.0f / 64.0f, 64.0f ); } );
		if ( auto* p = ::widget( "map.height" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.height = e.value.as<float>( ::mapper.height ); } );
		for ( const char* name : { "map.amount", "map.e.amount" } ) if ( auto* p = ::widget( name ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.amount = std::max( 0.0f, e.value.as<float>( ::mapper.amount ) ); } );
		if ( auto* p = ::widget( "map.slices.u" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.slices[0] = std::max( 1u, e.value.as<uint32_t>( 2 ) ); } );
		if ( auto* p = ::widget( "map.slices.v" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.slices[1] = std::max( 1u, e.value.as<uint32_t>( 2 ) ); } );
		for ( const char* op : { "push", "inset", "thicken", "bevel" } ) on( FMT_FORMAT( "map.{}", op ).c_str(), [op]{ ::saveStatus = ::mapShapeOp( op, {}, ::mapper.amount ); } );
		for ( const char* op : { "bridge", "grow", "shrink", "remove", "dissolve", "loop", "ring", "combine" } ) on( FMT_FORMAT( "map.{}", op ).c_str(), [op]{ ::saveStatus = ::mapShapeOp( op ); } );
		for ( const char* element : { "v", "e" } ) for ( const char* op : { "merge", "connect", "remove" } ) on( FMT_FORMAT( "map.{}.{}", element, op ).c_str(), [op]{ ::saveStatus = ::mapShapeOp( op ); } );
		on( "map.slice", []{ ::saveStatus = ::mapShapeOp( "slice", { (float) ::mapper.slices[0], (float) ::mapper.slices[1], 0 } ); } );
		on( "map.split", []{ ::saveStatus = ::mapShapeOp( "split", {}, 0.5f ); } );
		for ( int op = 0; op < 3; ++op ) on( op == 0 ? "map.union" : op == 1 ? "map.subtract" : "map.intersect", [op]{ ::saveStatus = ::mapBoolean( ::mapper.previous, ::mapper.current, op ); } );
		for ( const char* how : { "fit", "left", "right", "top", "bottom", "center", "world", "face", "wrap" } ) on( FMT_FORMAT( "map.texture.{}", how ).c_str(), [how]{ ::saveStatus = ::mapShapeOp( FMT_FORMAT( "texture.{}", how ) ); } );
		on( "map.texture.left15", []{ ::saveStatus = ::mapShapeOp( "texture.turn", {}, -15.0f ); } );
		on( "map.texture.right15", []{ ::saveStatus = ::mapShapeOp( "texture.turn", {}, 15.0f ); } );
		for ( const char* field : { "scale.u", "scale.v", "offset.u", "offset.v" } ) if ( auto* p = ::widget( FMT_FORMAT( "map.texture.{}", field ).c_str() ) ) p->on( "change", [field]( limen::gui::Panel&, const limen::gui::Event& e ) {
			static const limen::stl::string merges[] = { "texture.scale.u", "texture.scale.v", "texture.offset.u", "texture.offset.v" };
			const auto name = FMT_FORMAT( "texture.{}", field );
			const auto* merge = std::find( std::begin( merges ), std::end( merges ), name );
			::saveStatus = ::mapShapeOp( name, {}, e.value.as<float>( 0 ), merge->c_str() );
		} );
		if ( auto* p = ::widget( "map.lock" ) ) p->on( "change", []( limen::gui::Panel& box, const limen::gui::Event& ) { ::mapper.lock = ( (limen::gui::Checkbox&) box ).checked; } );
		on( "map.blend", []{ ::saveStatus = ::mapShapeOp( "blend", {}, ::mapper.brush.weight ); } );
		if ( auto* p = ::widget( "map.brush.weight" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.brush.weight = std::clamp( e.value.as<float>( 1 ), 0.0f, 1.0f ); } );
		if ( auto* p = ::widget( "map.brush.radius" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.brush.radius = std::max( 0.01f, e.value.as<float>( 1 ) ); } );
		if ( auto* p = ::widget( "map.brush.strength" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.brush.strength = std::clamp( e.value.as<float>( 0.2f ), 0.0f, 1.0f ); } );
		on( "map.convert", []{ if ( auto* selected = ::selection() ) ::saveStatus = ::mapConvert( *selected ); } );
		on( "map.flip", []{ if ( const auto id = ::mapTarget() ) ::saveStatus = ::meshVerb( { "mesh", "flip", std::to_string( id ) } ); } );
		on( "export.go", []{ ::exportPending = 1; } );
		on( "bake.go", []{ ::baking.result = ::bake(); } );
		for ( size_t axis = 0; axis < 3; ++axis ) if ( auto* p = ::widget( FMT_FORMAT( "bake.grid.{}", "xyz"[axis] ).c_str() ) ) p->on( "change", [axis]( limen::gui::Panel&, const limen::gui::Event& e ) { ::setGrid( axis, e.value.as<uint32_t>( 1 ) ); } );
		on( "bake.reload", []{ ::baking.result = ::reloadScene(); } );
	}
	// the Build tab's materials: a tile each of the material assets its filter matches, a thumbnail of its albedo once made (a few a frame: each decodes
	// an image). A click makes it the material new objects are made of, and paints the chosen: the faces picked, else the mapped object selected; a double
	// click opens it in the material editor
	struct { limen::stl::string filter; bool built = false; limen::stl::vector<std::pair<limen::stl::string, uint32_t>> tiles; } materialTiles;
	limen::stl::unordered_map<limen::stl::string, bool> thumbnails; // material asset -> whether it has one
	bool makeThumbnail( const limen::stl::string& uri ) {
		pod::Material material;
		limen::stl::vector<limen::graph::MaterialSlot> slots;
		if ( !limen::graph::readMaterial( uri, material, slots ) ) return false;
		const auto albedo = std::find_if( slots.begin(), slots.end(), []( const limen::graph::MaterialSlot& s ) { return s.slot == "albedo"; } );
		pod::Image image;
		if ( albedo == slots.end() || !limen::image::open( image, limen::io::resolveURI( albedo->filename ), false ) ) return false;
		const size_t channels = image.channels;
		if ( !channels || image.bpp != channels * 8 || !image.size.x || !image.size.y || image.pixels.size() < (size_t) image.size.x * image.size.y * channels ) return false;
		constexpr uint32_t SIDE = 64;
		limen::stl::vector<uint8_t> rgba( SIDE * SIDE * 4, 255 );
		for ( uint32_t y = 0; y < SIDE; ++y ) for ( uint32_t x = 0; x < SIDE; ++x ) {
			const size_t from = ( (size_t) ( y * image.size.y / SIDE ) * image.size.x + x * image.size.x / SIDE ) * channels;
			for ( size_t k = 0; k < 3; ++k ) rgba[( y * SIDE + x ) * 4 + k] = image.pixels[from + ( channels >= 3 ? k : 0 )];
		}
		limen::gui::image( "thumbnail:" + uri, rgba.data(), { SIDE, SIDE } );
		return true;
	}
	void pickMaterial( const limen::stl::string& uri ) {
		::mapper.material = uri;
		if ( ::mapper.element == 3 && !::mapper.chosen.empty() ) ::saveStatus = ::mapPaint( ::mapper.picked, ::mapper.chosen, uri );
		else if ( ::mapper.element == 0 ) if ( auto* chosen = ::selection() ) if ( const auto id = ::mappedId( *chosen ) ) ::saveStatus = ::mapPaint( id, {}, uri );
	}
	void syncMaterialTiles() {
		auto* grid = ::widget( "map.material.grid" );
		auto* materials = ::widget( "map.materials" );
		if ( !grid || !materials || !materials->visible ) return;
		const auto* entry = ::widget<limen::gui::Entry>( "map.material.filter" );
		const auto filter = limen::string::lowercase( entry ? entry->text : limen::stl::string() );
		auto& state = ::materialTiles;
		if ( !state.built || state.filter != filter ) {
			state.built = true;
			state.filter = filter;
			state.tiles.clear();
			grid->clear();
			limen::gui::Panel* row = NULL;
			for ( const auto& uri : ::materialAssets() ) {
				const auto name = ::materialName( uri );
				if ( !filter.empty() && limen::string::lowercase( name ).find( filter ) == limen::stl::string::npos ) continue;
				if ( state.tiles.size() % 4 == 0 ) row = ::addPanel( *grid, R"({ "dock": "top", "height": 64, "margin": [ 0, 0, 0, 2 ] })" );
				auto* tile = ::addPanel( *row, state.tiles.size() % 4 == 3 ? R"({ "kind": "button", "dock": "fill" })" : R"({ "kind": "button", "dock": "left", "width": "25%" })" );
				tile->tooltip = name;
				tile->on( "click", [uri]( limen::gui::Panel&, const limen::gui::Event& ) { ::pickMaterial( uri ); } );
				tile->on( "double", [uri]( limen::gui::Panel&, const limen::gui::Event& ) { ::openMaterialAsset( uri ); ::inspectToShow = "materialsPage"; } ); // into the material editor
				state.tiles.emplace_back( uri, tile->id );
			}
		}
		// thumbnails a few a frame; the name until then; the material in use lit
		size_t made = 0;
		const auto press = limen::gui::skin().press;
		for ( const auto& [ uri, id ] : state.tiles ) {
			auto* tile = (limen::gui::Button*) limen::gui::find( id );
			if ( !tile ) continue;
			auto known = ::thumbnails.find( uri );
			if ( known == ::thumbnails.end() && made < 2 ) { known = ::thumbnails.emplace( uri, ::makeThumbnail( uri ) ).first; ++made; }
			const bool pictured = known != ::thumbnails.end() && known->second;
			tile->icon = pictured ? "thumbnail:" + uri : limen::stl::string();
			tile->text = pictured ? limen::stl::string() : limen::io::filename( ::materialName( uri ) );
			tile->ground = uri == ::mapper.material ? press : pod::Vector4f{};
		}
	}
	// Build mode's tabs: the tool in use, the grid, the materials (Build); the element picked and its operations, those the choice does not allow
	// greyed (Edit)
	void syncMap() {
		const auto press = limen::gui::skin().press;
		const auto lit = []( const char* name, bool on, const pod::Vector4f& press ) { if ( auto* p = ::widget( name ) ) p->ground = on ? press : pod::Vector4f{}; };
		const char* elements[] = { "map.object", "map.vertex", "map.edge", "map.face" };
		for ( int i = 0; i < 4; ++i ) lit( elements[i], ::mapper.element == i, press );
		const char* tools[] = { "map.select", "map.block", "map.polygon", "map.walls", "map.brush", "map.cut" };
		for ( int i = 0; i < 6; ++i ) lit( tools[i], ::mapToolOf() == i, press );
		const auto show = []( const char* name, double value ) { if ( auto* p = ::widget<limen::gui::Number>( name ) ) if ( !p->held && !p->typing() && p->value != value ) p->to( value, false ); };
		show( "map.step", ::mapper.step ); show( "map.height", ::mapper.height ); show( "map.amount", ::mapper.amount ); show( "map.e.amount", ::mapper.amount ); show( "map.slices.u", ::mapper.slices[0] ); show( "map.slices.v", ::mapper.slices[1] );
		const int element = ::mapper.on ? ::mapper.element : -1;
		const char* groups[] = { "map.objectOps", "map.vertexOps", "map.edgeOps", "map.faceOps" };
		for ( int i = 0; i < 4; ++i ) if ( auto* p = ::widget( groups[i] ) ) p->visible = element == i;
		if ( auto* p = ::widget( "map.brushOps" ) ) p->visible = ::mapper.on && ::mapper.brush.on;
		if ( auto* p = ::widget( "map.materials" ) ) p->visible = element == 0 || element == 3; // what new objects are made of, and what the chosen are painted with
		::syncMaterialTiles();
		const size_t chosen = ::mapper.on && ::mapper.element ? ::mapper.chosen.size() : 0;
		const auto enable = []( const char* name, bool on ) { if ( auto* p = ::widget( name ) ) p->enabled = on; };
		const bool faces = element == 3 && chosen;
		for ( const char* name : { "map.push", "map.inset", "map.thicken", "map.slice", "map.grow", "map.shrink", "map.remove" } ) enable( name, faces );
		enable( "map.combine", faces && chosen >= 2 );
		enable( "map.bridge", faces && chosen == 2 );
		for ( const char* name : { "map.texture.scale.u", "map.texture.scale.v", "map.texture.offset.u", "map.texture.offset.v", "map.texture.fit", "map.texture.left", "map.texture.right", "map.texture.top", "map.texture.bottom", "map.texture.center", "map.texture.world", "map.texture.face", "map.texture.left15", "map.texture.right15" } ) enable( name, faces );
		enable( "map.texture.wrap", faces && chosen >= 2 );
		if ( auto* p = ::widget<limen::gui::Checkbox>( "map.lock" ) ) p->checked = ::mapper.lock;
		if ( faces ) if ( const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked ) ) {
			const int32_t f = ::mapper.chosen.front();
			if ( f >= 0 && (size_t) f < object->mesh.faces.size() ) {
				const auto& m = object->mesh.faces[f].mapping;
				show( "map.texture.scale.u", m.scale.x ); show( "map.texture.scale.v", m.scale.y ); show( "map.texture.offset.u", m.offset.x ); show( "map.texture.offset.v", m.offset.y );
			}
		}
		enable( "map.v.merge", element == 1 && chosen >= 2 ); enable( "map.v.connect", element == 1 && chosen >= 2 ); enable( "map.v.remove", element == 1 && chosen );
		for ( const char* name : { "map.bevel", "map.split", "map.dissolve", "map.loop", "map.ring", "map.e.merge", "map.e.connect", "map.e.remove" } ) enable( name, element == 2 && chosen );
		enable( "map.blend", ( element == 1 || element == 3 ) && chosen );
		show( "map.brush.weight", ::mapper.brush.weight ); show( "map.brush.radius", ::mapper.brush.radius ); show( "map.brush.strength", ::mapper.brush.strength );
		const bool object = ::mapTarget() != 0;
		enable( "map.flip", object );
		for ( const char* name : { "map.union", "map.subtract", "map.intersect" } ) enable( name, ::booleanPair() );
		{
			limen::Object* owner = NULL; int32_t index = -1;
			auto* selected = ::selection();
			enable( "map.convert", selected && !::mappedId( *selected ) && ( limen::graph::instanceOf( *selected ) || ( ::nodeOf( *selected, owner, index ) && owner && limen::graph::instanceOf( *owner ) ) ) );
		}
	}
	void syncGui() {
		if ( !::gui ) ::buildGui();
		::syncMap();
		::syncBar();
		::syncOutline();
		::syncInspector();
		::syncExport();
		::syncStream();
		::syncMaterials();
		::syncBake();
		::syncSettings();
		::rebuild();
	}
}
#endif
