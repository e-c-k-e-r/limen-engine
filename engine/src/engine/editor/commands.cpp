#include "common.h"

#if LIMEN_USE_IMGUI
// the `editor` console command, which the tests drive the editor through
namespace limen::editor::internal {
	// `editor mesh ...`: the mapper's keys and tools as console verbs
	limen::stl::string meshVerb( const limen::stl::vector<limen::stl::string>& a ) {
		const auto sub = a.size() > 1 ? a[1] : limen::stl::string( "" );
		const auto number = [&]( size_t i, float fallback ) { return i < a.size() ? (float) std::atof( a[i].c_str() ) : fallback; };
		const auto id = [&]( size_t i ) -> uint32_t { return i < a.size() ? (uint32_t) std::strtoul( a[i].c_str(), NULL, 10 ) : 0; };
		if ( sub.empty() || sub == "status" ) { ::findMap(); return ::mapStatus(); }
		if ( sub == "on" || sub == "off" ) { ::mapMode( sub == "on" ); return ::mapStatus(); }
		if ( sub == "step" ) { if ( a.size() > 2 ) ::mapper.step = std::clamp( number( 2, 0.5f ), 1.0f / 64.0f, 64.0f ); return ::mapStatus(); }
		if ( sub == "material" ) { ::mapper.material = a.size() > 2 ? a[2] : limen::stl::string( "" ); return ::mapStatus(); }
		// a colour r g b [a] from argument `from`, each 0 to 1, alpha 1 if omitted
		const auto colourAt = [&]( size_t from ) { return pod::Vector4f{ number( from, 1 ), number( from + 1, 1 ), number( from + 2, 1 ), number( from + 3, 1 ) }; };
		if ( sub == "tint" ) {
			if ( a.size() < 5 ) return "invalid invocation: editor mesh tint <r> <g> <b> [a]";
			::mapper.color = colourAt( 2 );
			return ::mapStatus();
		}
		// an object's colour, or all objects', multiplied into its draws
		if ( sub == "color" ) {
			if ( a.size() < 6 ) return "invalid invocation: editor mesh color <id|all> <r> <g> <b> [a]";
			const bool all = a[2] == "all";
			const uint32_t which = all ? 0 : id( 2 );
			const auto colour = colourAt( 3 );
			return ( ::saveStatus = ::mapEdit( [&]() -> limen::stl::string {
				size_t coloured = 0;
				for ( auto& o : ::mapper.geom.objects ) if ( all || o.id == which ) { o.color = colour; ++coloured; }
				if ( !coloured ) return FMT_FORMAT( "error: the map has no object {}", a[2] );
				return FMT_FORMAT( "{} object{} coloured {:.3g},{:.3g},{:.3g},{:.3g}", coloured, coloured == 1 ? "" : "s", colour.x, colour.y, colour.z, colour.w );
			} ) );
		}
		if ( sub == "new" ) { limen::stl::string why; return ::ensureMap( why ) ? ::mapStatus() : "error: " + why; }
		if ( sub == "block" ) { ::mapMode( true ); ::mapper.block.phase = 1; return ::mapStatus(); }
		// an outline shape on the floor at y, of the height, through x z pairs
		if ( sub == "polygon" || sub == "walls" ) {
			const bool walls = sub == "walls";
			const size_t from = walls ? 3 : 2;
			const bool closed = !walls || ( a.size() > 2 && a[2] == "closed" );
			if ( a.size() < from + 2 || ( a.size() - from - 2 ) % 2 ) return walls ? "invalid invocation: editor mesh walls open|closed <y> <height> <x> <z> ..." : "invalid invocation: editor mesh polygon <y> <height> <x> <z> ...";
			limen::stl::vector<pod::Vector3f> points;
			for ( size_t i = from + 2; i + 1 < a.size(); i += 2 ) points.push_back( { number( i, 0 ), number( from, 0 ), number( i + 1, 0 ) } );
			return ( ::saveStatus = ::mapOutline( points, walls, closed, number( from + 1, 2 ), 1 ) );
		}
		if ( sub == "box" || sub == "room" ) {
			if ( a.size() < 8 ) return FMT_FORMAT( "invalid invocation: editor mesh {} <x0> <y0> <z0> <x1> <y1> <z1>", sub );
			const pod::Vector3f p = { number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) }, q = { number( 5, 0 ), number( 6, 0 ), number( 7, 0 ) };
			return ( ::saveStatus = ::mapBlock( limen::vector::min( p, q ), limen::vector::max( p, q ), sub == "room" ) );
		}
		if ( sub == "move" ) {
			if ( a.size() < 6 ) return "invalid invocation: editor mesh move <id> <x> <y> <z>";
			const uint32_t which = id( 2 );
			return ::mapEdit( [&]() -> limen::stl::string {
				auto* object = limen::geom::find( ::mapper.geom, which );
				if ( !object ) return FMT_FORMAT( "error: the map has no object {}", which );
				object->transform.position = { number( 3, 0 ), number( 4, 0 ), number( 5, 0 ) };
				return FMT_FORMAT( "{} moved", which );
			} );
		}
		if ( sub == "flip" ) {
			const uint32_t which = id( 2 );
			return ::mapEdit( [&]() -> limen::stl::string {
				auto* object = limen::geom::find( ::mapper.geom, which );
				if ( !object ) return FMT_FORMAT( "error: the map has no object {}", which );
				limen::polymesh::flip( object->mesh );
				return FMT_FORMAT( "{} turned inside out", which );
			} );
		}
		if ( sub == "paint" ) {
			if ( a.size() < 4 ) return "invalid invocation: editor mesh paint <id> <face|all> [material]";
			return ( ::saveStatus = ::mapPaint( id( 2 ), a[3] == "all" ? limen::stl::vector<int32_t>{} : limen::stl::vector<int32_t>{ std::atoi( a[3].c_str() ) }, a.size() > 4 ? a[4] : ::mapper.material ) );
		}
		// the player start (the map's info_player_start, a faceless object a graph spawns the player at), at the pivot or the given point
		if ( sub == "start" ) {
			const pod::Vector3f at = a.size() > 4 ? pod::Vector3f{ number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) } : ::orbit.pivot;
			return ( ::saveStatus = ::mapEdit( [&]() -> limen::stl::string {
				for ( auto& o : ::mapper.geom.objects ) if ( o.name == "info_player_start" ) { o.transform.position = at; return FMT_FORMAT( "the player starts at {:.4g},{:.4g},{:.4g}", at.x, at.y, at.z ); }
				pod::Geom::Object start;
				start.name = "info_player_start";
				start.collision = pod::Geom::NONE;
				start.transform.position = at;
				const auto mapped = limen::geom::add( ::mapper.geom, std::move( start ) );
				return FMT_FORMAT( "the player starts at {:.4g},{:.4g},{:.4g} ({})", at.x, at.y, at.z, mapped );
			} ) );
		}
		// elements: picking, selecting, operating
		const auto elementOf = []( const limen::stl::string& word ) { return word == "vertex" ? 1 : word == "edge" ? 2 : word == "face" ? 3 : word == "object" ? 0 : -1; };
		if ( sub == "element" ) {
			const int element = a.size() > 2 ? elementOf( a[2] ) : -1;
			if ( element < 0 ) return "invalid invocation: editor mesh element vertex|edge|face|object";
			::mapMode( true );
			::mapElement( element );
			return ::mapStatus();
		}
		if ( sub == "select" ) {
			const int element = a.size() > 3 ? elementOf( a[3] ) : -1;
			if ( element <= 0 ) return "invalid invocation: editor mesh select <id> vertex|edge|face [index ...]";
			::mapMode( true );
			::mapElement( element );
			::mapper.picked = id( 2 );
			::mapper.chosen.clear();
			for ( size_t i = 4; i < a.size(); ++i ) ::mapper.chosen.emplace_back( std::atoi( a[i].c_str() ) );
			::keepChosen();
			return ::mapStatus();
		}
		if ( sub == "extrude" || sub == "nudge" ) {
			if ( a.size() < 5 ) return FMT_FORMAT( "invalid invocation: editor mesh {} <x> <y> <z>", sub );
			return ( ::saveStatus = ::mapShapeOp( sub, { number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) } ) );
		}
		if ( sub == "split" ) return ( ::saveStatus = ::mapShapeOp( sub, {}, number( 2, 0.5f ) ) );
		if ( sub == "push" || sub == "inset" || sub == "bevel" || sub == "thicken" ) return ( ::saveStatus = ::mapShapeOp( sub, {}, number( 2, ::mapper.amount ) ) );
		if ( sub == "bridge" ) return ( ::saveStatus = ::mapShapeOp( sub ) );
		// converts a model, the selection or one by uid, to a mapped object
		if ( sub == "convert" ) {
			auto* entity = a.size() > 2 ? ::inScene( (size_t) std::strtoull( a[2].c_str(), NULL, 10 ) ) : ::selection();
			if ( !entity ) return "invalid invocation: editor mesh convert [uid] (a model, or the selection)";
			return ( ::saveStatus = ::mapConvert( *entity ) );
		}
		if ( sub == "boolean" ) {
			const int op = a.size() > 2 ? ( a[2] == "union" ? 0 : a[2] == "subtract" ? 1 : a[2] == "intersect" ? 2 : -1 ) : -1;
			if ( op < 0 || a.size() < 5 ) return "invalid invocation: editor mesh boolean union|subtract|intersect <id> <other id>";
			return ( ::saveStatus = ::mapBoolean( id( 3 ), id( 4 ), op ) );
		}
		if ( sub == "slice" ) return ( ::saveStatus = ::mapShapeOp( sub, { number( 2, (float) ::mapper.slices[0] ), number( 3, (float) ::mapper.slices[1] ), 0 } ) );
		// selected faces' textures: fit|left|right|top|bottom|center|world|face|wrap, turn <degrees>, scale <u> <v>, offset <u> <v>; lock on|off
		if ( sub == "texture" ) {
			const limen::stl::string how = a.size() > 2 ? a[2] : "";
			if ( how.empty() ) return "invalid invocation: editor mesh texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>";
			return ( ::saveStatus = ::mapShapeOp( "texture." + how, { number( 3, 0 ), number( 4, 0 ), 0 }, number( 3, 15 ) ) );
		}
		// the blend brush: on|off, weight|radius|strength <value>; `dab` paints at a world point as one change; `blend` paints the selection outright
		if ( sub == "brush" ) {
			auto& brush = ::mapper.brush;
			const limen::stl::string what = a.size() > 2 ? a[2] : "";
			if ( what == "on" || what == "off" ) { ::mapMode( true ); brush.on = what == "on"; }
			else if ( what == "weight" ) brush.weight = std::clamp( number( 3, brush.weight ), 0.0f, 1.0f );
			else if ( what == "radius" ) brush.radius = std::max( 0.01f, number( 3, brush.radius ) );
			else if ( what == "strength" ) brush.strength = std::clamp( number( 3, brush.strength ), 0.0f, 1.0f );
			else if ( !what.empty() ) return "invalid invocation: editor mesh brush [on|off|weight <0-1>|radius <m>|strength <0-1>]";
			return FMT_FORMAT( "brush {} weight={:.3g} radius={:.3g} strength={:.3g}", brush.on ? "on" : "off", brush.weight, brush.radius, brush.strength );
		}
		if ( sub == "dab" ) {
			if ( a.size() < 5 ) return "invalid invocation: editor mesh dab <x> <y> <z> [weight]";
			auto& brush = ::mapper.brush;
			limen::stl::string why;
			if ( !::ensureMap( why ) ) return "error: " + why;
			::commit();
			::mapper.before = ::bytesOf( ::mapper.geom );
			brush.at = { number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) };
			::brushDab( a.size() > 5 ? std::clamp( number( 5, 1 ), 0.0f, 1.0f ) : brush.weight );
			::endBrushStroke();
			return ::saveStatus;
		}
		if ( sub == "blend" ) return ( ::saveStatus = ::mapShapeOp( sub, {}, number( 2, ::mapper.brush.weight ) ) );
		if ( sub == "lock" ) { if ( a.size() > 2 ) ::mapper.lock = a[2] == "on"; return FMT_FORMAT( "textures {}", ::mapper.lock ? "locked to their faces" : "the world's as faces move" ); }
		if ( sub == "amount" ) { if ( a.size() > 2 ) ::mapper.amount = std::max( 0.0f, number( 2, 0.25f ) ); return ::mapStatus(); }
		const auto axisOf = []( const limen::stl::string& word ) { return word == "x" ? 0 : word == "y" ? 1 : word == "z" ? 2 : -1; };
		if ( sub == "cut" || ( sub == "mirror" && a.size() == 3 ) ) {
			const int axis = a.size() > 2 ? axisOf( a[2] ) : -1;
			if ( axis < 0 ) return FMT_FORMAT( "invalid invocation: editor mesh {} x|y|z", sub );
			return ( ::saveStatus = sub == "cut" ? ::mapCut( axis ) : ::mapMirror( axis ) );
		}
		if ( sub == "clip" || sub == "mirror" || sub == "symmetry" ) {
			if ( a.size() < 8 ) return FMT_FORMAT( "invalid invocation: editor mesh {} <x> <y> <z> <nx> <ny> <nz> [keep]", sub );
			return ( ::saveStatus = ::mapObjectOp( sub, { number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) }, { number( 5, 0 ), number( 6, 0 ), number( 7, 1 ) }, a.size() > 8 ? std::atoi( a[8].c_str() ) : ( sub == "clip" ? -1 : 1 ) ) );
		}
		if ( sub == "merge" || sub == "collapse" || sub == "connect" || sub == "dissolve" || sub == "remove" || sub == "loop" || sub == "ring" || sub == "grow" || sub == "shrink" || sub == "combine" ) return ( ::saveStatus = ::mapShapeOp( sub ) );
		if ( sub == "duplicate" ) return ( ::saveStatus = ::mapDuplicate( id( 2 ) ) );
		if ( sub == "delete" ) return ( ::saveStatus = ::mapDelete( id( 2 ) ) );
		if ( sub == "list" ) {
			::findMap();
			limen::stl::string out = ::mapStatus();
			for ( const auto& o : ::mapper.geom.objects ) {
				int32_t v, e, f;
				limen::polymesh::count( o.mesh, v, e, f );
				out += FMT_FORMAT( "\n{} {} at {:.4g},{:.4g},{:.4g}: {} vertices, {} edges, {} faces, {}, colour {:.3g},{:.3g},{:.3g},{:.3g}", o.id, o.name, o.transform.position.x, o.transform.position.y, o.transform.position.z, v, e, f, o.collision == pod::Geom::NONE ? "no body" : o.collision == pod::Geom::HULL ? "a hull" : "still", o.color.x, o.color.y, o.color.z, o.color.w );

			}
			return out;
		}
		return "invalid invocation: editor mesh [status|on|off|new|step <m>|material <path>|tint <r> <g> <b> [a]|block|box|room <x0> <y0> <z0> <x1> <y1> <z1>|move <id> <x> <y> <z>|paint <id> <face|all> [material]|color <id|all> <r> <g> <b> [a]|flip|duplicate|delete <id>|start [x y z]|list|element vertex|edge|face|object|select <id> vertex|edge|face [index ...]|extrude|nudge <x> <y> <z>|split [t]|merge|collapse|connect|dissolve|remove|loop|ring|grow|shrink|combine|push|inset|bevel|thicken [m]|bridge|slice [u] [v]|amount <m>|cut x|y|z|mirror x|y|z|clip|mirror|symmetry <x> <y> <z> <nx> <ny> <nz> [keep]|polygon <y> <height> <x> <z> ...|walls open|closed <y> <height> <x> <z> ...|boolean union|subtract|intersect <id> <other id>|convert [uid]|texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>|lock on|off|brush [on|off|weight|radius|strength <value>]|dab <x> <y> <z> [weight]|blend <weight>]";
	}

	// editor <verb> ...: what the help lists; the editor's status after it
	limen::stl::string command( const limen::stl::vector<limen::stl::string>& arguments ) {
	const limen::stl::string verb = arguments.empty() ? "" : arguments[0];
	if ( verb == "on" || verb == "off" || verb == "toggle" ) limen::editor::open( verb == "toggle" ? !limen::editor::editing() : verb == "on" );
	else if ( !verb.empty() && !limen::editor::editing() ) return "error: not editing (editor on)";
	else if ( verb == "play" ) { limen::physics::time::paused = false; limen::physics::time::steps = 0; }
	else if ( verb == "pause" ) limen::physics::time::paused = true;
	else if ( verb == "step" ) { limen::physics::time::paused = true; limen::physics::time::steps += arguments.size() > 1 ? std::max( 1, std::atoi( arguments[1].c_str() ) ) : 1; }
	else if ( verb == "view" ) {
		const limen::stl::string side = arguments.size() > 1 ? arguments[1] : "";
		if ( side == "ortho" || side == "perspective" || side == "toggle" ) ::lens.ortho = side == "toggle" ? !::lens.ortho : side == "ortho";
		else if ( side.empty() || !::lookAlong( side ) ) return "invalid invocation: editor view front|back|left|right|top|bottom|ortho|perspective|toggle";
	}
	else if ( verb == "orbit" && arguments.size() >= 3 ) { ::orbit.yaw += (float) std::atof( arguments[1].c_str() ) * PI / 180.0f; ::orbit.pitch = std::clamp( ::orbit.pitch + (float) std::atof( arguments[2].c_str() ) * PI / 180.0f, -PITCH, PITCH ); }
	else if ( verb == "zoom" && arguments.size() >= 2 ) ::orbit.distance *= (float) std::atof( arguments[1].c_str() );
	else if ( verb == "select" && arguments.size() >= 2 ) {
		::choose( ::inScene( std::atoi( arguments[1].c_str() ) ) ); // the scene too: its tables are the World tab's Bake and Export
	}
	else if ( verb == "frame" ) ::frame();
	// the gizmo handles in window pixels, for dragging: each arm at 0.6 and its tip, each ring at 45 and 90 degrees
	else if ( verb == "handles" ) {
		// in an element mode, the map's chosen elements
		auto* chosen = ::selection();
		pod::Transform<> world;
		const bool elements = ::mapper.on && ::mapper.element;
		if ( elements ? !::elementPivot( world ) : !chosen || !chosen->hasComponent<pod::Transform<>>() ) return "error: nothing to handle";
		if ( !elements ) world = ::worldOf( *chosen );
		const auto view = ::view();
		const float arm = ::gizmo.length * view.pixel( world.position );
		const bool own = ::gizmo.mode == limen::gizmo::Mode::SIZE || ::gizmo.space == limen::gizmo::Space::LOCAL;
		auto axis = [&]( int i ) { const pod::Vector3f e[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }; return own ? limen::quaternion::rotate( world.orientation, e[i] ) : e[i]; };
		limen::stl::string out;
		const char* names[3] = { "x", "y", "z" };
		for ( int i = 0; i < 3; ++i ) {
			pod::Vector3f a, b;
			if ( ::gizmo.mode == limen::gizmo::Mode::TURN ) {
				const auto u = axis( ( i + 1 ) % 3 ), v = axis( ( i + 2 ) % 3 );
				a = world.position + ( u + v ) * ( arm * 0.70710678f ); b = world.position + v * arm;
			} else { a = world.position + axis( i ) * ( arm * 0.6f ); b = world.position + axis( i ) * arm; }
			const auto pa = view.project( a ), pb = view.project( b );
			out += FMT_FORMAT( "{}{} {} {} {} {}", out.empty() ? "" : " ", names[i], (int) pa.x, (int) pa.y, (int) pb.x, (int) pb.y );
		}
		return out;
	}
	else if ( verb == "gizmo" && arguments.size() >= 2 ) {
		const auto& what = arguments[1];
		if ( what == "move" ) ::gizmo.mode = limen::gizmo::Mode::MOVE;
		else if ( what == "rotate" ) ::gizmo.mode = limen::gizmo::Mode::TURN;
		else if ( what == "scale" ) ::gizmo.mode = limen::gizmo::Mode::SIZE;
		else if ( what == "world" || what == "local" ) ::gizmo.space = what == "world" ? limen::gizmo::Space::WORLD : limen::gizmo::Space::LOCAL;
		else return "invalid invocation: editor gizmo move|rotate|scale|world|local";
	}
	else if ( verb == "selection" ) { if ( arguments.size() < 2 || !limen::settings::set( "engine.editor.selection", ext::json::Value( arguments[1] ), false ).empty() ) return "invalid invocation: editor selection shape|outline|both"; }
	else if ( verb == "save" ) return ( ::saveStatus = ::save() );
	else if ( verb == "stream" && arguments.size() >= 3 ) {
		// the World tab's Stream settings, the scene's `regions.<key>`: a value as JSON, else as text
		auto& scene = limen::scene::current();
		ext::json::Value value;
		if ( ext::json::Value::accept( arguments[2] ) ) ext::json::decode( value, arguments[2] ); else value = arguments[2];
		if ( !::set( scene, { "metadata", "regions", arguments[1] }, value ) ) return "error: the scene has no regions." + arguments[1];
		return limen::editor::dump( ::get( scene, { "metadata", "regions", arguments[1] } ) );
	}
	else if ( verb == "bake" ) return ( ::baking.result = ::bake() );
	else if ( verb == "reload" ) return ( ::baking.result = ::reloadScene() );
	else if ( verb == "probes" ) return ( ::baking.result = ::probes() );
	else if ( verb == "grid" && arguments.size() >= 4 ) {
		auto* owner = ::bakeTarget();
		if ( !owner ) return "error: no model to cut";
		for ( size_t axis = 0; axis < 3; ++axis ) ::setGrid( axis, (uint32_t) std::max( 1, std::atoi( arguments[1 + axis].c_str() ) ) );
		const auto grid = ::gridOf( *owner );
		return FMT_FORMAT( "{}: a grid of {} x {} x {}, cut again on the next frame", owner->name(), grid.x, grid.y, grid.z );
	}
	else if ( verb == "mesh" ) return ::meshVerb( arguments );
	// the material editor: `material` (status), `material open <path>`, `material new <pack> [key=value ...]`, `material set key=value ...`, `material write [path]`
	else if ( verb == "material" ) {
		const auto sub = arguments.size() > 1 ? arguments[1] : limen::stl::string( "" );
		if ( sub.empty() ) return ::materialAssetStatus();
		if ( sub == "open" && arguments.size() > 2 ) return ::openMaterialAsset( arguments[2] );
		if ( sub == "new" && arguments.size() > 2 ) return ( ::saveStatus = ::newMaterialAsset( arguments[2], limen::stl::vector<limen::stl::string>( arguments.begin() + 3, arguments.end() ) ) );
		if ( sub == "set" && arguments.size() > 2 ) {
			limen::stl::string result;
			for ( size_t i = 2; i < arguments.size(); ++i ) {
				const auto at = arguments[i].find( '=' );
				if ( at == limen::stl::string::npos ) return FMT_FORMAT( "error: {} is not key=value", arguments[i] );
				result = ::setMaterialAsset( arguments[i].substr( 0, at ), arguments[i].substr( at + 1 ) );
				if ( result.starts_with( "error" ) ) return result;
			}
			return result;
		}
		if ( sub == "write" ) return ( ::saveStatus = ::writeMaterialAsset( arguments.size() > 2 ? arguments[2] : limen::stl::string( "" ) ) );
		return "invalid invocation: editor material [open <path> | new <pack> [map.<slot>=<image>] [size=<m>[,<v>]] [<field>=<value>] ... | set <key>=<value> ... | write [path]]";
	}
	else if ( verb == "export" ) return ( ::exportResult = arguments.size() > 1 && arguments[1] == "base" ? ::convertBase() : arguments.size() > 1 && arguments[1] == "prefab" ? ( arguments.size() > 2 ? ::exportPrefab( arguments[2] ) : ::exportPrefab() ) : ::exportScene() );
	else if ( verb == "add" && arguments.size() >= 2 ) {
		// a file (limen::editor::add): a model, or a description
		limen::stl::string file;
		for ( size_t i = 1; i < arguments.size(); ++i ) file += ( file.empty() ? "" : " " ) + arguments[i];
		return limen::editor::add( file, false );
	}
	else if ( verb == "duplicate" || verb == "delete" ) {
		auto* chosen = ::selection();
		if ( !chosen ) return "error: nothing selected";
		return ( ::saveStatus = verb == "duplicate" ? ::duplicate( *chosen ) : ::discard( *chosen ) );
	}
	else if ( verb == "undo" || verb == "redo" ) ::step( verb == "undo" );
	else if ( verb == "get" || verb == "set" || verb == "revert" || verb == "reset" ) {
		auto* chosen = ::selection();
		if ( !chosen ) return "error: nothing selected";
		if ( verb == "revert" ) { ::revertChange( *chosen ); return "reverted"; }
		// a property back to its inherited value, its key removed where it is written, like its row's Reset to default
		if ( verb == "reset" ) {
			if ( arguments.size() < 2 ) return "invalid invocation: editor reset <path> (a property's: metadata/light/power)";
			auto path = ::pathOf( arguments[1] );
			if ( path.size() < 2 || path[0] != "metadata" ) return "error: reset a property (metadata/<its name>)";
			path.erase( path.begin() );
			const auto [ name, depth ] = ::declaredOf( *chosen, path );
			const auto bound = depth == path.size() ? limen::property::find( *chosen, name ) : limen::property::Bound{};
			if ( !bound.binding || !bound.property ) return "error: " + arguments[1] + " is not a property of it";
			::resetTo( *chosen, path, name );
			::commit();
			return limen::editor::dump( ::get( *chosen, ::pathOf( arguments[1] ) ) );
		}
		if ( arguments.size() < 2 ) return "invalid invocation: editor get <path> | editor set <path> <json> (path: transform/position, metadata/light/power, ...)";
		const auto path = ::pathOf( arguments[1] );
		if ( verb == "get" ) return limen::editor::dump( ::get( *chosen, path ) );
		limen::stl::string text;
		for ( size_t i = 2; i < arguments.size(); ++i ) text += ( i > 2 ? " " : "" ) + arguments[i];
		if ( !ext::json::Value::accept( text ) ) return "error: not JSON: " + text;
		ext::json::Value value;
		ext::json::decode( value, text );
		if ( !::set( *chosen, path, value ) ) return "error: cannot set " + arguments[1];
		return limen::editor::dump( ::get( *chosen, path ) );
	}
	else if ( verb == "pivot" && arguments.size() >= 4 ) ::orbit.pivot = { (float) std::atof( arguments[1].c_str() ), (float) std::atof( arguments[2].c_str() ), (float) std::atof( arguments[3].c_str() ) };
	else if ( verb == "pick" && arguments.size() >= 3 ) ::choose( ::pick( { std::atoi( arguments[1].c_str() ), std::atoi( arguments[2].c_str() ) } ) );
	// an entity's window position under the camera's matrices, for clicking it
	else if ( verb == "project" && arguments.size() >= 2 ) {
		// an entity, or a point x y z
		pod::Vector3f position;
		if ( arguments.size() >= 4 ) position = { (float) std::atof( arguments[1].c_str() ), (float) std::atof( arguments[2].c_str() ), (float) std::atof( arguments[3].c_str() ) };
		else {
			auto* entity = limen::scene::current().findByUid( std::atoi( arguments[1].c_str() ) );
			if ( !entity || !entity->hasComponent<pod::Transform<>>() ) return "error: no such entity";
			position = limen::transform::flatten( entity->getComponent<pod::Transform<>>() ).position;
			if ( entity->hasComponent<pod::PhysicsBody>() ) { const auto bounds = impl::computeAABB( entity->getComponent<pod::PhysicsBody>() ); position = ( bounds.min + bounds.max ) * 0.5f; }
		}
		auto& camera = ::cameraEntity->getComponent<pod::Camera>();
		auto clip = limen::matrix::multiply( limen::matrix::multiply( limen::camera::projection( camera ), limen::camera::view( camera ) ), pod::Vector4f{ position.x, position.y, position.z, 1.0f }, true );
		clip.y = -clip.y; // clip space y is up, window pixels go down
		const auto size = ::viewport();
		return FMT_FORMAT( "at {} {} ndc {:.3f} {:.3f} depth {:.4f}", (int) ( ( clip.x + 1.0f ) * 0.5f * size.x ), (int) ( ( clip.y + 1.0f ) * 0.5f * size.y ), clip.x, clip.y, clip.z );
	}
	else if ( !verb.empty() ) return "invalid invocation: editor [on|off|toggle] | material ... | mesh ... | play | pause | step [n] | view <side> | orbit <yaw> <pitch> | zoom <factor> | select <uid> | pick <x> <y> | project <uid>|<x> <y> <z> | frame | pivot <x> <y> <z> | get <path> | set <path> <json> | revert | save | undo | redo | gizmo move|rotate|scale|world|local | selection shape|outline|both";
	if ( limen::editor::editing() ) ::place();
	return ::status();
	}
}
#endif
