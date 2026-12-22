#include <limen/engine/description/description.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/editor/editor.h>
#include <limen/engine/property/property.h>
#include <limen/engine/property/declared.h>
#include <limen/engine/io/io.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/singletons/pre_main.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/camera/camera.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/time/time.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/window/window.h>
#include <limen/utils/debug/draw.h>
#include <limen/engine/gui/gui.h>
#include <limen/engine/gizmo/gizmo.h>
#include <limen/engine/gui/panel.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/draw.h>
#include <limen/utils/io/vfs.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/graph/residency.h>
#include <limen/utils/mesh/algorithms.h>
#include <cfloat>
#include <climits>
#include <limen/engine/asset/asset.h>
#include <limen/engine/scene/behavior.h>
#include <limen/engine/ext.h>
#include <limen/engine/scene/view.h>
#include <limen/engine/mapper/geom.h>
#include "../baking/behavior.h"

#include <atomic>
#include <cmath>
#include <ctime>


pod::Transform<> limen::editor::transformOf( const Orbit& orbit ) {
	pod::Transform<> transform;
	transform.orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, orbit.yaw ), limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, orbit.pitch ) );
	transform.position = orbit.pivot - limen::quaternion::rotate( transform.orientation, pod::Vector3f{ 0, 0, 1 } ) * orbit.distance;
	return transform;
}
limen::editor::Orbit limen::editor::orbitOf( const pod::Vector3f& eye, const pod::Vector3f& forward, float distance ) {
	const auto f = limen::vector::normalize( forward );
	Orbit orbit;
	orbit.yaw = std::atan2( f.x, f.z );
	orbit.pitch = std::asin( std::clamp( -f.y, -1.0f, 1.0f ) );
	orbit.distance = distance;
	orbit.pivot = eye + f * distance;
	return orbit;
}

pod::Vector3f limen::editor::eulerOf( const pod::Quaternion<>& orientation ) {
	pod::Transform<> transform;
	transform.orientation = orientation;
	const auto axes = limen::transform::axes( transform );
	return { std::asin( std::clamp( -axes.forward.y, -1.0f, 1.0f ) ), std::atan2( axes.forward.x, axes.forward.z ), std::atan2( axes.right.y, axes.up.y ) };
}
pod::Quaternion<> limen::editor::orientationOf( const pod::Vector3f& euler ) {
	const auto yaw = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, euler.y );
	const auto pitch = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, euler.x );
	const auto roll = limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, euler.z );
	return limen::quaternion::multiply( limen::quaternion::multiply( yaw, pitch ), roll );
}

#if LIMEN_USE_IMGUI
namespace {
	constexpr float PI = 3.14159265358979f;
	constexpr float PITCH = PI * 0.5f - 0.001f; // straight up or down has no right vector

	limen::Object* cameraEntity = NULL; // the editor's camera, created once
	std::atomic<limen::Object*> looking{ NULL }; // the camera while editing
	limen::editor::Orbit orbit;
	struct { float fov = 90.0f * PI / 180.0f; pod::Vector2f clip = { 0.1f, 0.0f }; bool ortho = false; } lens; // from the player; far 0 is the reverse infinite projection the depth test expects; ortho is Numpad 5
	float reach() { return ::lens.clip.y > 0.0f ? ::lens.clip.y : 4096.0f; } // how far a pick or a zoom goes

	enum class Drag { NONE, ORBIT, PAN, ZOOM } drag = Drag::NONE;
	limen::gizmo::Gizmo gizmo;
	pod::Vector2i mouseAt = {};
	bool mouseSeen = false;
	pod::Vector2i warped = {}; // mouse wrap around the window edges while dragging handles; the handles follow the unwrapped position
	limen::stl::unordered_map<const void*, bool> held; // key states last frame, for presses

	bool pressed( const limen::inputs::state_t& key ) {
		bool& previous = ::held[&key];
		const bool press = key && !previous;
		previous = key;
		return press;
	}

	// sets the camera from the orbit and the lens
	void place() {
		auto& camera = ::cameraEntity->getComponent<pod::Camera>();
		auto& transform = ::cameraEntity->getComponent<pod::Transform<>>();
		const auto placed = limen::editor::transformOf( ::orbit );
		transform.position = placed.position;
		transform.orientation = placed.orientation;
		transform.reference = NULL;
		camera.transform = transform;
		const float aspect = limen::renderer::settings::height > 0 ? (float) limen::renderer::settings::width / (float) limen::renderer::settings::height : 16.0f / 9.0f;
		if ( ::lens.ortho ) {
			// as tall as the perspective view at the pivot; half the reach on each side of the eye
			const float high = ::orbit.distance * std::tan( ::lens.fov * 0.5f ), deep = ::reach() * 0.5f;
			limen::camera::projection( camera, limen::matrix::orthographic( -high * aspect, high * aspect, -high, high, -deep, deep ) );
		} else limen::camera::projection( camera, limen::matrix::perspective( ::lens.fov, aspect, ::lens.clip.x, ::lens.clip.y ) );
		limen::camera::update( camera );
	}
	// looks along `forward` at the same pivot
	void lookAlong( const pod::Vector3f& forward ) {
		::orbit = limen::editor::orbitOf( ::orbit.pivot - limen::vector::normalize( forward ) * ::orbit.distance, forward, ::orbit.distance );
	}
	bool lookAlong( const limen::stl::string& name ) {
		static const limen::stl::unordered_map<limen::stl::string, pod::Vector3f> views = {
			{ "front", { 0, 0, -1 } }, { "back", { 0, 0, 1 } }, { "right", { -1, 0, 0 } }, { "left", { 1, 0, 0 } }, { "top", { 0, -1, 0 } }, { "bottom", { 0, 1, 0 } },
		};
		auto it = views.find( name );
		if ( it == views.end() ) return false;
		::lookAlong( it->second );
		return true;
	}

	limen::Object* pick( const pod::Vector2i& at );
	void choose( limen::Object* entity );
	void frame();
	limen::Object* selection();
	pod::Vector3f worldPosition( limen::Object& entity );
	limen::gizmo::View view();
	void handlePointer( const pod::Vector2i& at, bool panel, bool snapping );
	struct State;
	void step( bool back );
	// a metadata path as a dotted property name
	limen::stl::string dotted( const limen::stl::vector<limen::stl::string>& path ) { limen::stl::string out; for ( const auto& k : path ) out += ( out.empty() ? "" : "." ) + k; return out; }
	ext::json::Value get( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path );
	struct Change;
	void restructure( Change& change, bool back );
	limen::stl::string duplicate( limen::Object& entity );
	limen::stl::string discard( limen::Object& entity );
	void setPath( limen::Object& entity, const limen::stl::vector<limen::stl::string>& where, const ext::json::Value& value );
	ext::json::Value* memberAt( ext::json::Value& root, const limen::stl::vector<limen::stl::string>& path );
	void addMenu( limen::gui::Panel& owner, const pod::Vector4f& under );
	limen::stl::string saveStatus; // result of the last save, add, duplicate or delete
	limen::gui::Root* gui = NULL; // the editor's panels
	// Mapping mode (M): the scene's .geom map being edited, its grid and the tools' state
	struct Mapper {
		bool on = false;
		limen::stl::string file; // empty until a map is found
		size_t uid = 0; // the entity loading it
		pod::Geom geom; // current map
		limen::stl::vector<uint8_t> saved; // bytes as saved
		bool unsaved = false;
		float step = 0.5f; // grid step, metres, a power of two
		limen::stl::string material; // Shift+click paint
		pod::Vector4f color = { 1, 1, 1, 1 }; // new block colour; dev materials keep their own
		uint32_t choosing = 0; int32_t waited = 0; // object to select once rebuilt
		bool moving = false; limen::stl::vector<uint8_t> before; // object handle drag and the map before it
		struct { int phase = 0; pod::Vector3f from = {}, to = {}; float height = 2.0f; int axis = 1; } block; // phase 1 ready, 2 base, 3 height; axis is the base's normal, y except in a side ortho view
		// Polygon and Walls tools (P, Shift+P): phase 1 points, closed on the first or with Enter; phase 2 height
		struct { int phase = 0; bool walls = false, closed = true; limen::stl::vector<pod::Vector3f> points; pod::Vector3f at = {}; float height = 2.0f; int axis = 1; } outline; // axis as the Block tool's
		// a click picks 0 objects, 1 vertices, 2 edges, 3 faces (keys 4, 1, 2, 3)
		int element = 0;
		float amount = 0.25f; // Extrude, Inset, Bevel and Thicken distance, metres
		bool lock = true; // texture lock: textures follow moved faces, as Hammer's
		// blend brush (V): paints vertex weights toward `weight` (Ctrl: toward 0), `strength` per frame at the centre fading to 0 at `radius` metres; one undo per stroke
		struct { bool on = false, stroking = false, hit = false; float weight = 1.0f, radius = 1.0f, strength = 0.2f; pod::Vector3f at = {}, normal = {}; } brush;
		uint32_t slices[2] = { 2, 2 }; // Slice grid
		uint32_t picked = 0;
		uint32_t previous = 0, current = 0; // last two selected objects, a boolean's operands
		limen::stl::vector<int32_t> chosen;
		uint32_t hovered = 0; int32_t hover = -1;
		// element handle drag: vertices at the start in object space and the map before; an extrude not moved is undone
		struct { bool on = false, extruded = false; limen::stl::vector<int32_t> vertices, walls; limen::stl::vector<pod::Vector3f> from; pod::Transform<> start; pod::Geom before; limen::stl::vector<std::pair<int32_t, pod::PolyMesh::Mapping>> locked; } shaping;
	} mapper;
	limen::Object* findMap();
	uint32_t mappedId( limen::Object& entity );
	void commitMapMove( limen::Object& entity );
	bool mapHandle( const pod::Vector2i& mouse, bool panel, bool press );
	limen::stl::string mapDelete( uint32_t id );
	limen::stl::string mapDuplicate( uint32_t id );
	void mapTo( const limen::stl::string& file, const limen::stl::vector<uint8_t>& bytes );
	void mapMode( bool on );
	bool mapShape( const pod::Vector2i& mouse, bool panel, bool press, bool snapping );
	limen::stl::string mapShapeOp( const limen::stl::string& op, const pod::Vector3f& offset = {}, float t = 0.5f, const char* merge = NULL );
	limen::stl::string mapObjectOp( const limen::stl::string& op, const pod::Vector3f& point, const pod::Vector3f& normal, int keep );
	bool elementPivot( pod::Transform<>& pivot );
	void mapElement( int element );
	void drawElements();
	bool mapBrush( const pod::Vector2i& mouse, bool panel, bool press, bool ctrl );
	void endBrushStroke();
	void brushDab( float target );
	void drawBrush();
	void commit();
	void begin( limen::Object& entity, const State* before = NULL );
	void markMoving();

	// Blender's controls: middle drag orbits, Shift pans, Ctrl or the wheel zooms; numpad 1, 3, 7 front, right, top (Ctrl: opposite), 2 4 6 8 turn 15 degrees
	void control() {
		auto* window = limen::Window::get();
		if ( !window ) return;
		const auto at = window->getMousePosition();
		const pod::Vector2i moved = ::mouseSeen ? pod::Vector2i{ at.x - ::mouseAt.x, at.y - ::mouseAt.y } : pod::Vector2i{};
		::mouseAt = at;
		::mouseSeen = true;

		using namespace limen::inputs::kbm::states;
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		const bool panel = limen::gui::hovering(); // a drag started on the world continues over a panel
		if ( !Mouse3 ) ::drag = Drag::NONE;
		else if ( ::drag != Drag::NONE || !panel ) ::drag = shift ? Drag::PAN : ctrl ? Drag::ZOOM : Drag::ORBIT; // by what is held now: Shift during an orbit pans

		const float height = (float) std::max( 1, window->getSize().y );
		switch ( ::drag ) {
			case Drag::ORBIT:
				::orbit.yaw -= moved.x * 0.006f;
				::orbit.pitch = std::clamp( ::orbit.pitch + moved.y * 0.006f, -PITCH, PITCH );
			break;
			case Drag::PAN: {
				// the pivot follows the mouse: one pixel's size at the pivot's distance
				const auto axes = limen::transform::axes( limen::editor::transformOf( ::orbit ) );
				const float perPixel = 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ) / height;
				::orbit.pivot += ( axes.right * (float) -moved.x + axes.up * (float) moved.y ) * perPixel;
			} break;
			case Drag::ZOOM: ::orbit.distance *= std::exp( moved.y * 0.01f ); break;
			default: break;
		}
		// as Blender's, a drag wraps the mouse round the window's edges; the jump is not a move
		if ( ::drag != Drag::NONE ) { const auto jump = limen::gui::wrapMouse(); ::mouseAt = { ::mouseAt.x + jump.x, ::mouseAt.y + jump.y }; }
		if ( MouseWheel != 0 && !panel ) ::orbit.distance *= std::pow( 0.85f, MouseWheel / 120.0f );
		::orbit.distance = std::clamp( ::orbit.distance, 0.05f, ::reach() * 0.5f );

		// a press on the handles drags them, else a left click picks what is under the mouse; W, E and R move, turn and scale
		::handlePointer( at, panel, ctrl );
		if ( !limen::inputs::focused() ) {
			if ( ::pressed( Z ) && ctrl ) ::step( !shift );
			if ( ::pressed( Y ) && ctrl ) ::step( false );
			if ( ::pressed( W ) ) ::gizmo.mode = limen::gizmo::Mode::MOVE;
			if ( ::pressed( E ) ) ::gizmo.mode = limen::gizmo::Mode::TURN;
			if ( ::pressed( R ) ) ::gizmo.mode = limen::gizmo::Mode::SIZE;
			// as Blender's, Shift+A adds from a menu at the mouse, Ctrl+D duplicates, Delete deletes
			if ( ::pressed( A ) && shift && ::gui && ::gui->panel ) { const auto mouse = limen::gui::mouse(); ::addMenu( *::gui->panel, { mouse.x, mouse.y, 0, 0 } ); }
			// a mapped object is the map's: duplicated and deleted in it
			if ( ::pressed( D ) && ctrl ) if ( auto* chosen = ::selection() ) ::saveStatus = ::mappedId( *chosen ) ? ::mapDuplicate( ::mappedId( *chosen ) ) : ::duplicate( *chosen );
			// in an element mode Delete removes faces, dissolves edges, removes vertices with their faces
			const bool shaping = ::mapper.on && ::mapper.element;
			if ( ::pressed( Delete ) ) {
				if ( shaping ) ::saveStatus = ::mapShapeOp( "remove" );
				else if ( auto* chosen = ::selection() ) ::saveStatus = ::mappedId( *chosen ) ? ::mapDelete( ::mappedId( *chosen ) ) : ::discard( *chosen );
			}
			// M toggles Mapping mode; in it B is the Block tool, [ and ] halve and double the grid, Escape or the right button drops the tool and the selection;
			// 1, 2, 3 pick vertices, edges, faces, 4 objects; Ctrl+M merges, C connects, L and K select loop and ring, = and - grow and shrink, I insets,
			// Ctrl+B bevels by the Map tab's amount
			const bool m = ::pressed( M );
			if ( m && !ctrl ) ::mapMode( !::mapper.on );
			if ( ::mapper.on ) {
				const bool b = ::pressed( B );
				if ( b && !ctrl ) ::mapper.block.phase = ::mapper.block.phase ? 0 : 1;
				if ( b && ctrl && shaping ) ::saveStatus = ::mapShapeOp( "bevel", {}, ::mapper.amount );
				if ( ::pressed( I ) && shaping ) ::saveStatus = ::mapShapeOp( "inset", {}, ::mapper.amount );
				if ( ::pressed( V ) ) { ::mapper.brush.on = !::mapper.brush.on; ::saveStatus = ::mapper.brush.on ? "Blend brush: drag over what is mapped to paint toward its blend textures (Ctrl: back)" : "Blend brush off"; }
				// Polygon and Walls tools: P and Shift+P; Enter ends the points, Backspace removes the last
				auto& outline = ::mapper.outline;
				if ( ::pressed( P ) ) { const bool walls = shift; outline = {}; outline.walls = walls; outline.closed = !walls; outline.phase = 1; ::mapper.block.phase = 0; ::saveStatus = walls ? "Walls: a press each point, Enter (or the first point) to end, then the height" : "Polygon: a press each point, the first again (or Enter) to close, then the height"; }
				if ( ::pressed( Enter ) && outline.phase == 1 && outline.points.size() >= ( outline.walls ? 2u : 3u ) ) { if ( outline.walls ) outline.closed = false; outline.phase = 2; }
				if ( ::pressed( BackSpace ) && outline.phase == 1 && !outline.points.empty() ) outline.points.pop_back();
				if ( ::pressed( LBracket ) ) ::mapper.step = std::max( 1.0f / 64.0f, ::mapper.step * 0.5f );
				if ( ::pressed( RBracket ) ) ::mapper.step = std::min( 64.0f, ::mapper.step * 2.0f );
				const bool escape = ::pressed( Escape ), right = ::pressed( Mouse2 );
				if ( escape && !::mapper.block.phase && !::mapper.outline.phase ) ::mapper.chosen.clear();
				if ( right || escape ) { ::mapper.block.phase = 0; ::mapper.outline.phase = 0; ::mapper.outline.points.clear(); }
				if ( ::pressed( Num1 ) ) ::mapElement( 1 );
				if ( ::pressed( Num2 ) ) ::mapElement( 2 );
				if ( ::pressed( Num3 ) ) ::mapElement( 3 );
				if ( ::pressed( Num4 ) ) ::mapElement( 0 );
				if ( m && ctrl && shaping ) ::saveStatus = ::mapShapeOp( "merge" );
				if ( ::pressed( C ) && shaping ) ::saveStatus = ::mapShapeOp( "connect" );
				if ( ::pressed( L ) && shaping ) ::saveStatus = ::mapShapeOp( "loop" );
				if ( ::pressed( K ) && shaping ) ::saveStatus = ::mapShapeOp( "ring" );
				if ( ::pressed( Equal ) && shaping ) ::saveStatus = ::mapShapeOp( "grow" );
				if ( ::pressed( Dash ) && shaping ) ::saveStatus = ::mapShapeOp( "shrink" );
			}
		}

		if ( ::pressed( F ) ) ::frame();
		if ( ::pressed( Numpad1 ) ) ::lookAlong( ctrl ? "back" : "front" );
		if ( ::pressed( Numpad3 ) ) ::lookAlong( ctrl ? "left" : "right" );
		if ( ::pressed( Numpad7 ) ) ::lookAlong( ctrl ? "bottom" : "top" );
		if ( ::pressed( Numpad5 ) ) ::lens.ortho = !::lens.ortho; // orthographic toggle, as Blender's
		if ( ::pressed( Numpad4 ) ) ::orbit.yaw += PI / 12.0f;
		if ( ::pressed( Numpad6 ) ) ::orbit.yaw -= PI / 12.0f;
		if ( ::pressed( Numpad8 ) ) ::orbit.pitch = std::clamp( ::orbit.pitch - PI / 12.0f, -PITCH, PITCH );
		if ( ::pressed( Numpad2 ) ) ::orbit.pitch = std::clamp( ::orbit.pitch + PI / 12.0f, -PITCH, PITCH );
	}

	limen::stl::string sceneName() {
		if ( limen::scene::scenes.empty() ) return "";
		auto& scene = limen::scene::current();
		return scene.hasComponent<limen::SceneBehavior::State>() ? scene.getComponent<limen::SceneBehavior::State>().name : limen::stl::string( "" );
	}

	// the floor grid (y = 0) around the point under the eye, a power of ten apart suited to the eye's height, every tenth line brighter, and the world axes
	void grid() {
		const auto placed = limen::editor::transformOf( ::orbit );
		const auto eye = placed.position;
		const auto forward = limen::transform::axes( placed ).forward;
		// a side orthographic view draws the grid in its plane through the pivot
		const int k = ::lens.ortho && std::fabs( forward.y ) < 0.7f ? ( std::fabs( forward.x ) > std::fabs( forward.z ) ? 0 : 2 ) : 1;
		const int a = k == 0 ? 2 : 0, b = k == 1 ? 2 : 1;
		const float span = ::lens.ortho ? 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ) : std::max( std::fabs( eye.y ), 1.0f );
		const float spacing = ::mapper.on ? ::mapper.step : std::pow( 10.0f, std::floor( std::log10( ::lens.ortho ? std::max( span * 0.25f, 1.0e-3f ) : span ) ) ); // Mapping mode uses its own grid
		const float every = ::mapper.on ? 8.0f : 10.0f; // brighter line period; a power of two in Mapping mode
		const int cells = 40;
		const float extent = spacing * cells;
		const float plane = k == 1 ? -std::max( 0.005f, span * 0.002f ) : ::orbit.pivot[k]; // just under a floor at 0, which hides it as Blender's does; too near and the lines z-fight
		pod::Vector3f centre = {};
		centre[a] = std::round( eye[a] / spacing ) * spacing; centre[b] = std::round( eye[b] / spacing ) * spacing; centre[k] = plane;
		const auto at = [&]( float u, float v ) { pod::Vector3f p = {}; p[k] = plane; p[a] = u; p[b] = v; return p; };
		const pod::Vector4f minor = { 0.28f, 0.28f, 0.3f, 1 }, major = { 0.45f, 0.45f, 0.48f, 1 };
		for ( int i = -cells; i <= cells; ++i ) {
			const float u = centre[a] + i * spacing, v = centre[b] + i * spacing;
			const bool uMajor = std::fmod( std::round( u / spacing ), every ) == 0, vMajor = std::fmod( std::round( v / spacing ), every ) == 0;
			if ( std::fabs( u ) > spacing * 0.5f ) limen::debug::drawLine( at( u, centre[b] - extent ), at( u, centre[b] + extent ), uMajor ? major : minor );
			if ( std::fabs( v ) > spacing * 0.5f ) limen::debug::drawLine( at( centre[a] - extent, v ), at( centre[a] + extent, v ), vMajor ? major : minor );
		}
		// world axes through the origin: x red, y green, z blue
		const pod::Vector4f axes[3] = { { 0.85f, 0.2f, 0.2f, 1 }, { 0.3f, 0.8f, 0.3f, 1 }, { 0.2f, 0.4f, 0.9f, 1 } };
		limen::debug::drawLine( at( centre[a] - extent, 0 ), at( centre[a] + extent, 0 ), axes[a] );
		limen::debug::drawLine( at( 0, centre[b] - extent ), at( 0, centre[b] + extent ), axes[b] );
		if ( k == 1 ) limen::debug::drawLine( { 0, 0, 0 }, { 0, spacing * 5, 0 }, axes[1] );
	}

	// an entity by uid while it is in the current scene, the scene itself too: NULL once gone, or while detached with its region
	limen::Object* inScene( size_t uid ) {
		auto* entity = uid && !limen::scene::scenes.empty() ? limen::Entity::find( uid ) : NULL;
		const auto* scene = entity ? &limen::scene::current() : NULL;
		for ( const limen::Entity* at = entity; at; at = at->hasParent() ? &at->getParent() : NULL ) if ( at == scene ) return (limen::Object*) entity;
		return NULL;
	}
	// a node entity's instance root and node index
	bool nodeOf( limen::Object& entity, limen::Object*& owner, int32_t& index ) {
		const auto* part = std::as_const( entity ).getComponentPointer<limen::graph::Part>();
		const int32_t at = part && part->root ? limen::graph::nodeIn( *part->root, entity ) : -1;
		if ( at < 0 ) return false;
		owner = part->root;
		index = at;
		return true;
	}
	// the selection, by uid: none while it is gone or away
	size_t selectedUid = 0;
	limen::Object* selection() { return ::inScene( ::selectedUid ); }
	void choose( limen::Object* entity ) { ::selectedUid = entity ? entity->uid() : 0; }

	pod::Vector2f viewport() {
		auto* window = limen::Window::get();
		const auto size = window ? window->getSize() : pod::Vector2i{ (int) limen::renderer::settings::width, (int) limen::renderer::settings::height };
		return { (float) std::max( 1, size.x ), (float) std::max( 1, size.y ) };
	}
	float aspect() { return limen::renderer::settings::height > 0 ? (float) limen::renderer::settings::width / (float) limen::renderer::settings::height : 16.0f / 9.0f; }
	// the camera for the handles, in window pixels
	limen::gizmo::View view() {
		limen::gizmo::View view;
		view.eye = limen::editor::transformOf( ::orbit );
		view.fov = ::lens.fov;
		view.aspect = ::aspect();
		view.size = ::viewport();
		if ( ::lens.ortho ) { view.height = 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ); view.behind = ::reach() * 0.5f; }
		return view;
	}
	pod::Ray rayAt( const pod::Vector2i& at ) { return ::view().ray( { at.x + 0.5f, at.y + 0.5f } ); }
	pod::Vector3f onScreen( const pod::Vector3f& point ) { return ::view().project( point ); }
	// joints of the scene's skeletons this frame: drawn as bones when one is selected, not as marks
	limen::stl::unordered_set<const limen::Entity*> joints;
	void findJoints() {
		::joints.clear();
		auto& scene = limen::scene::current();
		for ( auto* entity : scene.getGraph() ) {
			if ( !limen::graph::instanceOf( *entity ) ) continue;
			const auto& model = limen::graph::modelOf( *entity );
			if ( model.skins.empty() ) continue;
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *entity );
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) if ( auto* joint = index < (int32_t) model.nodes.size() ? limen::graph::entityOf( *entity, index ) : NULL ) ::joints.insert( joint );
		}
	}
	template<typename F> void bodiless( F each ) {
		auto& scene = limen::scene::current();
		for ( auto* entity : scene.getGraph() ) {
			auto* object = (limen::Object*) entity;
			if ( object == &scene || object == ::cameraEntity || object->hasComponent<pod::PhysicsBody>() || !object->hasComponent<pod::Transform<>>() || object->hasComponent<limen::gui::Root>() || ::joints.count( object ) ) continue;
			each( *object, limen::transform::flatten( object->getComponent<pod::Transform<>>() ).position );
		}
	}
	// bodies a click can hit: not trigger volumes, which are boxes around what is in them
	constexpr uint32_t CLICKED = pod::Collider::CATEGORY_ALL & ~pod::Collider::CATEGORY_TRIGGER;
	// the body the ray hits, or a nearer bodiless entity within a few pixels of the mouse
	limen::Object* pick( const pod::Vector2i& at ) {
		auto& scene = limen::scene::current();
		const auto ray = ::rayAt( at );
		const auto view = ::view();
		limen::Object* picked = NULL;
		float nearest = FLT_MAX;
		if ( scene.hasComponent<limen::physics::World>() ) {
			auto hit = limen::physics::rayCast( ray, limen::physics::getWorld(), ::reach(), ::CLICKED );
			// skip a body the eye is inside, like the player's where the editor opens
			if ( hit.hit && hit.contact.penetration <= 0.0f ) hit = limen::physics::rayCast( ray, limen::physics::getWorld(), hit.body, ::reach(), ::CLICKED );
			if ( hit.hit && hit.body && hit.body->object ) { picked = hit.body->object; nearest = hit.contact.penetration; }
		}
		float closest = 12.0f; // pixels
		::bodiless( [&]( limen::Object& object, const pod::Vector3f& position ) {
			const auto screen = ::onScreen( position );
			if ( screen.z <= ::lens.clip.x ) return;
			const float off = std::hypot( screen.x - at.x, screen.y - at.y );
			const float away = limen::vector::norm( position - ray.origin );
			// marks are 5 pixel crosses (marks()): one on or just inside what the ray hits, a spawn on the floor, still counts
			if ( off < closest && away < nearest + 5.0f * view.pixel( position ) ) { closest = off; picked = &object; nearest = away; }
		});
		// a skinned model by its bones: it has no body to hit
		float boned = 10.0f * limen::gui::scale();
		const pod::Vector2f mouse = { at.x + 0.5f, at.y + 0.5f };
		for ( auto* owner : scene.getGraph() ) {
			if ( !limen::graph::instanceOf( *owner ) ) continue;
			const auto& model = limen::graph::modelOf( *owner );
			if ( model.skins.empty() ) continue;
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
			auto& root = *(limen::Object*) owner;
			// a node with an entity, or a bone the Animator poses without one, where it is now
			const auto shown = [&]( int32_t index ) { return 0 <= index && index < (int32_t) model.nodes.size() && ( limen::graph::entityOf( root, index ) || ( index < (int32_t) model.bones.size() && model.bones[index] ) ); };
			const auto placed = [&]( int32_t index ) { return limen::matrix::multiply<float>( limen::animator::worldOf( root, index ), pod::Vector3f{ 0, 0, 0 }, 1.0f ); };
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) {
				if ( index < 0 || index >= (int32_t) model.nodes.size() ) continue;
				const auto& node = model.nodes[index];
				if ( !shown( index ) || !shown( node.parent ) ) continue;
				const auto head = placed( node.parent ), tail = placed( index );
				const auto a = view.project( head ), b = view.project( tail );
				if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
				const pod::Vector2f ab = { b.x - a.x, b.y - a.y };
				const float span = ab.x * ab.x + ab.y * ab.y;
				const float t = span > 1.0e-6f ? std::clamp( ( ( mouse.x - a.x ) * ab.x + ( mouse.y - a.y ) * ab.y ) / span, 0.0f, 1.0f ) : 0.0f;
				const float off = std::hypot( a.x + ab.x * t - mouse.x, a.y + ab.y * t - mouse.y );
				const float away = limen::vector::norm( head + ( tail - head ) * t - ray.origin );
				if ( off < boned && away < nearest ) { boned = off; picked = (limen::Object*) owner; nearest = away; }
			}
		}
		return picked;
	}
	// the selected skinned model's skeleton (selected by the model, a mesh or a bone): each joint and its parent joint
	struct Bone { limen::Object* joint = NULL; limen::Object* parent = NULL; };
	limen::stl::vector<Bone> skeleton;
	limen::Object* hoveredJoint = NULL;
	// the selected skinned model's bones have entities while it is selected: the editor's handles on them, limen::animator::attach
	size_t handledUid = 0;
	void handleBones( limen::Object* root ) {
		auto* held = ::inScene( ::handledUid );
		if ( held == root ) return;
		const auto each = []( limen::Object& owner, auto f ) {
			const auto& model = limen::graph::modelOf( owner );
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( owner );
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) f( index );
		};
		if ( held ) each( *held, [&]( int32_t index ) { limen::animator::detach( *held, index, limen::animator::EDITOR ); } );
		::handledUid = root ? root->uid() : 0;
		if ( root ) each( *root, [&]( int32_t index ) { limen::animator::attach( *root, index, limen::animator::EDITOR ); } );
	}
	void findSkeleton() {
		::skeleton.clear();
		auto* chosen = ::selection();
		limen::Object* root = NULL;
		if ( chosen ) { if ( limen::graph::instanceOf( *chosen ) ) root = chosen; else limen::graph::nodeOf( *chosen, &root ); }
		if ( root && limen::graph::modelOf( *root ).skins.empty() ) root = NULL;
		::handleBones( root );
		if ( !root ) return;
		const auto& model = limen::graph::modelOf( *root );
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *root );
		limen::stl::unordered_set<int32_t> in;
		for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) in.insert( index );
		for ( auto index : in ) {
			auto* joint = index < (int32_t) model.nodes.size() ? limen::graph::entityOf( *root, index ) : NULL;
			if ( !joint ) continue;
			const auto& node = model.nodes[index];
			Bone bone; bone.joint = joint;
			if ( in.count( node.parent ) ) bone.parent = limen::graph::entityOf( *root, node.parent );
			::skeleton.emplace_back( bone );
		}
	}
	pod::Vector3f worldPosition( limen::Object& entity ) { return limen::transform::flatten( entity.getComponent<pod::Transform<>>() ).position; }
	// the joint whose dot the mouse is on
	limen::Object* jointAt( const pod::Vector2f& at ) {
		const auto view = ::view();
		limen::Object* nearest = NULL;
		float best = 8.0f * limen::gui::scale();
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::worldPosition( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float d = std::hypot( p.x - at.x, p.y - at.y );
			if ( d < best ) { best = d; nearest = bone.joint; }
		}
		return nearest;
	}
	// drawn over everything so bones inside bodies show: a diamond per bone, a dot per joint; selected orange, hovered yellow
	void drawSkeleton() {
		if ( ::skeleton.empty() ) return;
		const auto view = ::view();
		const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
		auto* chosen = ::selection();
		const pod::Vector4f plain = { 0.6f, 0.7f, 0.9f, 0.85f }, picked = { 1.0f, 0.55f, 0.1f, 1.0f }, lit = { 1.0f, 0.85f, 0.2f, 1.0f };
		auto colourOf = [&]( const limen::Object* joint ) { return joint == chosen ? picked : joint == ::hoveredJoint ? lit : plain; };
		for ( auto& bone : ::skeleton ) {
			if ( !bone.parent ) continue;
			const auto a = view.project( ::worldPosition( *bone.parent ) ), b = view.project( ::worldPosition( *bone.joint ) );
			if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
			const pod::Vector2f head = { a.x * toGui, a.y * toGui }, tail = { b.x * toGui, b.y * toGui };
			const pod::Vector2f along = tail - head;
			const float length = std::sqrt( along.x * along.x + along.y * along.y );
			if ( length < 1.0f ) continue;
			const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( std::clamp( length * 0.12f, 1.5f, 7.0f ) / length );
			const pod::Vector2f waist = head + along * 0.15f;
			auto colour = colourOf( bone.parent ); // a bone takes its head joint's colour
			auto fill = colour; fill.w = 0.25f;
			limen::gui::quad( head, waist + side, tail, waist - side, fill );
			limen::gui::line( head, waist + side, 1.5f, colour ); limen::gui::line( waist + side, tail, 1.5f, colour );
			limen::gui::line( tail, waist - side, 1.5f, colour ); limen::gui::line( waist - side, head, 1.5f, colour );
		}
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::worldPosition( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float r = bone.joint == chosen || bone.joint == ::hoveredJoint ? 4.0f : 3.0f;
			limen::gui::rect( { p.x * toGui - r, p.y * toGui - r, r * 2.0f, r * 2.0f }, colourOf( bone.joint ) );
		}
	}

	// world transform, and a world transform back to the local one under its parent
	pod::Transform<> worldOf( limen::Object& entity ) { return limen::transform::flatten( entity.getComponent<pod::Transform<>>() ); }
	void put( limen::Object& entity, const pod::Transform<>& world ) {
		auto& local = entity.getComponent<pod::Transform<>>();
		if ( !local.reference ) { local.position = world.position; local.orientation = world.orientation; local.scale = world.scale; return; }
		const auto parent = limen::transform::flatten( *local.reference );
		const auto inverse = limen::quaternion::inverse( parent.orientation );
		local.position = limen::quaternion::rotate( inverse, world.position - parent.position ) / parent.scale;
		local.orientation = limen::quaternion::normalize( limen::quaternion::multiply( inverse, world.orientation ) );
		local.scale = world.scale / parent.scale;
	}
	struct Edits;
	Edits& editsOf( limen::Object& entity );
	void recordMove( limen::Object& entity, const pod::Transform<>& before );
	void handlePointer( const pod::Vector2i& mouse, bool panel, bool snapping ) {
		using namespace limen::inputs::kbm::states;
		auto* chosen = ::selection();
		const bool movable = chosen && chosen->hasComponent<pod::Transform<>>();
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		const bool press = ::pressed( Mouse1 );
		if ( ::mapShape( mouse, panel, press, snapping ) ) return; // Mapping mode's element handles
		if ( ::gizmo.active != limen::gizmo::NONE ) {
			if ( !Mouse1 || !movable ) { limen::gizmo::end( ::gizmo ); if ( ::mapper.moving && chosen ) ::commitMapMove( *chosen ); else ::commit(); ::mapper.moving = false; ::warped = {}; return; }
			const auto before = chosen->getComponent<pod::Transform<>>();
			// the mouse as if unwrapped; a mapped object snaps to the map grid unless Ctrl is held, as Hammer's, the reverse of the rest
			const bool gridded = ::mapper.moving && ::mapper.on;
			::gizmo.snaps[0] = gridded ? ::mapper.step : 0.25f;
			::put( *chosen, limen::gizmo::drag( ::gizmo, view, { at.x + ::warped.x, at.y + ::warped.y }, gridded ? !snapping : snapping ) );
			if ( !::mapper.moving ) ::recordMove( *chosen, before ); // a mapped object's place is written into the map when the drag ends
			const auto jump = limen::gui::wrapMouse();
			::warped = { ::warped.x - jump.x, ::warped.y - jump.y };
			return;
		}
		if ( ::mapHandle( mouse, panel, press ) ) return; // a click a mapper tool takes is not a pick
		if ( movable && !panel ) limen::gizmo::hover( ::gizmo, view, ::worldOf( *chosen ), at ); else ::gizmo.hovered = limen::gizmo::NONE;
		::hoveredJoint = panel || ::gizmo.hovered != limen::gizmo::NONE ? NULL : ::jointAt( at );
		if ( !press || panel ) return;
		if ( movable && limen::gizmo::begin( ::gizmo, view, ::worldOf( *chosen ), at ) ) {
			::warped = {};
			if ( ::mappedId( *chosen ) ) { ::commit(); ::mapper.moving = true; limen::stl::writer w; limen::geom::toStream( ::mapper.geom, w ); ::mapper.before = w.data(); }
			else { ::begin( *chosen ); ::markMoving(); }
			return;
		}
		if ( ::hoveredJoint ) { ::choose( ::hoveredJoint ); return; }
		::choose( ::pick( mouse ) );
	}

	// centres the view on the selection, close enough to fill part of it
	void frame() {
		auto* chosen = ::selection();
		if ( !chosen ) return;
		if ( chosen->hasComponent<pod::PhysicsBody>() ) {
			const auto bounds = impl::computeAABB( chosen->getComponent<pod::PhysicsBody>() );
			::orbit.pivot = ( bounds.min + bounds.max ) * 0.5f;
			::orbit.distance = std::clamp( limen::vector::norm( bounds.max - bounds.min ) * 1.5f, 1.0f, ::reach() * 0.25f );
		} else if ( chosen->hasComponent<pod::Transform<>>() ) {
			::orbit.pivot = limen::transform::flatten( chosen->getComponent<pod::Transform<>>() ).position;
			::orbit.distance = 4.0f;
		}
	}
	void box( const pod::AABB& bounds, const pod::Vector4f& colour ) {
		const auto& a = bounds.min; const auto& b = bounds.max;
		const pod::Vector3f c[8] = { { a.x, a.y, a.z }, { b.x, a.y, a.z }, { b.x, b.y, a.z }, { a.x, b.y, a.z }, { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z } };
		const int edges[12][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) limen::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	// a cross `size` long in the world
	void crossOf( const pod::Vector3f& at, float size, const pod::Vector4f& colour ) {
		limen::debug::drawLine( at - pod::Vector3f{ size, 0, 0 }, at + pod::Vector3f{ size, 0, 0 }, colour );
		limen::debug::drawLine( at - pod::Vector3f{ 0, size, 0 }, at + pod::Vector3f{ 0, size, 0 }, colour );
		limen::debug::drawLine( at - pod::Vector3f{ 0, 0, size }, at + pod::Vector3f{ 0, 0, size }, colour );
	}
	// a cross the same size on screen wherever it is
	void cross( const pod::Vector3f& at, float pixels, const pod::Vector4f& colour ) {
		const auto eye = limen::editor::transformOf( ::orbit ).position;
		::crossOf( at, pixels * 2.0f * std::tan( ::lens.fov * 0.5f ) * limen::vector::norm( at - eye ) / ::viewport().y, colour );
	}
	// a box in a transform's space
	void turnedBox( const pod::AABB& local, const pod::Transform<>& t, const pod::Vector4f& colour ) {
		pod::Vector3f c[8];
		for ( int i = 0; i < 8; ++i ) {
			const pod::Vector3f corner = { i & 1 ? local.max.x : local.min.x, i & 2 ? local.max.y : local.min.y, i & 4 ? local.max.z : local.min.z };
			c[i] = t.position + limen::quaternion::rotate( t.orientation, corner * t.scale );
		}
		const int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) limen::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	void circle( const pod::Vector3f& centre, const pod::Vector3f& u, const pod::Vector3f& v, float radius, const pod::Vector4f& colour ) {
		const int count = 32;
		for ( int k = 0; k < count; ++k ) {
			const float a = 2.0f * PI * k / count, b = 2.0f * PI * ( k + 1 ) / count;
			limen::debug::drawLine( centre + ( u * std::cos( a ) + v * std::sin( a ) ) * radius, centre + ( u * std::cos( b ) + v * std::sin( b ) ) * radius, colour );
		}
	}
	// padded out a little, or lines on its faces z-fight them
	pod::AABB padded( const pod::AABB& box ) {
		const pod::Vector3f out = limen::vector::max( ( box.max - box.min ) * 0.02f, pod::Vector3f{ 0.005f, 0.005f, 0.005f } );
		return { box.min - out, box.max + out };
	}
	float padded( float radius ) { return radius * 1.02f + 0.005f; }
	// a body's physics shape; a mesh or hull by its box, since its triangles could be a whole map
	void shape( const pod::PhysicsBody& body, const pod::Vector4f& colour ) {
		for ( const pod::PhysicsBody* part = &body; part; part = part->next ) {
			const auto t = impl::getTransform( *part );
			const auto& collider = part->collider;
			const auto x = limen::quaternion::rotate( t.orientation, pod::Vector3f{ 1, 0, 0 } ), y = limen::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 1, 0 } ), z = limen::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 0, 1 } );
			switch ( collider.type ) {
				case pod::ShapeType::OBB: ::turnedBox( ::padded( pod::AABB{ collider.obb.center - collider.obb.extent, collider.obb.center + collider.obb.extent } ), t, colour ); break;
				case pod::ShapeType::SPHERE: {
					const float r = ::padded( impl::radiusOf( *part ) );
					::circle( t.position, x, y, r, colour ); ::circle( t.position, x, z, r, colour ); ::circle( t.position, y, z, r, colour );
				} break;
				case pod::ShapeType::CAPSULE: {
					const auto up = limen::quaternion::rotate( t.orientation, collider.capsule.up * t.scale );
					const float length = limen::vector::norm( up ), r = ::padded( impl::radiusOf( *part ) );
					const auto along = length > 1.0e-6f ? up * ( 1.0f / length ) : y;
					const auto across = std::fabs( limen::vector::dot( along, x ) ) < 0.9f ? limen::vector::normalize( limen::vector::cross( along, x ) ) : limen::vector::normalize( limen::vector::cross( along, z ) );
					const auto other = limen::vector::cross( along, across );
					for ( float end : { 1.0f, -1.0f } ) { ::circle( t.position + up * end, across, other, r, colour ); ::circle( t.position + up * end, along, across, r, colour ); ::circle( t.position + up * end, along, other, r, colour ); }
					for ( const auto& side : { across, other } ) for ( float s : { 1.0f, -1.0f } ) limen::debug::drawLine( t.position + up + side * ( r * s ), t.position - up + side * ( r * s ), colour );
				} break;
				case pod::ShapeType::MESH:
				case pod::ShapeType::CONVEX_HULL:
					if ( collider.mesh.bvh ) { ::turnedBox( ::padded( collider.mesh.bvh->rootBounds ), t, colour ); break; }
					[[fallthrough]];
				default: ::box( ::padded( impl::computeAABB( *part ) ), colour ); break;
			}
		}
	}
	// a node's mesh by its primitives' local box
	bool meshBox( limen::Object& root, int32_t index, const pod::Vector4f& colour ) {
		const auto& model = limen::graph::modelOf( root );
		const auto& node = model.nodes[index];
		auto* entity = limen::graph::entityOf( root, index );
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() || !entity ) return false;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
		auto it = resources.primitives.map.find( model.meshes[node.mesh] );
		if ( it == resources.primitives.map.end() || it->second.empty() ) return false;
		pod::AABB bounds = { it->second.front().instance.bounds.min, it->second.front().instance.bounds.max };
		for ( const auto& primitive : it->second ) { bounds.min = limen::vector::min( bounds.min, primitive.instance.bounds.min ); bounds.max = limen::vector::max( bounds.max, primitive.instance.bounds.max ); }
		::turnedBox( ::padded( bounds ), limen::transform::flatten( entity->getComponent<pod::Transform<>>() ), colour );
		return true;
	}
	// the selection's body shape, else its meshes' boxes, else a mark
	void volume( limen::Object& entity, const pod::Vector4f& colour ) {
		if ( entity.hasComponent<pod::PhysicsBody>() ) { ::shape( entity.getComponent<pod::PhysicsBody>(), colour ); return; }
		// a skinned model by its posed skeleton: its mesh boxes are of the bind pose
		if ( !::skeleton.empty() && !::joints.count( &entity ) ) {
			pod::AABB around = { ::worldPosition( *::skeleton.front().joint ), ::worldPosition( *::skeleton.front().joint ) };
			for ( auto& bone : ::skeleton ) { const auto p = ::worldPosition( *bone.joint ); around.min = limen::vector::min( around.min, p ); around.max = limen::vector::max( around.max, p ); }
			const float pad = limen::vector::norm( around.max - around.min ) * 0.15f; // the top joint is the neck, the head is past it
			::box( { around.min - pod::Vector3f{ pad, pad, pad }, around.max + pod::Vector3f{ pad, pad, pad } }, colour );
			return;
		}
		limen::Object* root = NULL; int32_t index = -1;
		if ( ::nodeOf( entity, root, index ) && ::meshBox( *root, index, colour ) ) return;
		if ( limen::graph::instanceOf( entity ) ) {
			bool any = false;
			for ( int32_t i = 0; i < (int32_t) limen::graph::modelOf( entity ).nodes.size(); ++i ) any = ::meshBox( entity, i, colour ) || any;
			if ( any ) return;
		}
		if ( entity.hasComponent<pod::Transform<>>() ) ::cross( limen::transform::flatten( entity.getComponent<pod::Transform<>>() ).position, 10.0f, colour );
	}
	// the selection's physics joints and the bodies at their other ends
	void constraintsOf( limen::Object& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return;
		const auto& body = entity.getComponent<pod::PhysicsBody>();
		if ( !body.world ) return;
		for ( const auto* constraint : body.world->constraints ) {
			if ( constraint->a != &body && constraint->b != &body ) continue;
			impl::drawConstraint( *constraint, true );
			const auto* other = constraint->a == &body ? constraint->b : constraint->a;
			if ( other ) ::shape( *other, { 1.0f, 0.55f, 0.1f, 0.4f } );
		}
	}

	// selection display (`engine.editor.selection`): its shape, an outline (the renderer's `outline` post pass), or both
	enum class Look : int32_t { SHAPE, OUTLINE, BOTH };
	const char* const LOOK_NAMES[] = { "shape", "outline", "both" };
	// engine.editor settings: whether F1 opens the editor, the Add menu's items (a name and the file an add imports), the selection display
	struct EditorSettings {
		struct Add {
			limen::stl::string name, file;
			static const limen::property::Table& properties() {
				using Self = Add;
				static const auto table = limen::property::table<Self>( "add", { LIMEN_PROPERTY( name, "name", "as the menu lists it" ), LIMEN_PROPERTY( file, "file", "what an add imports" ) } );
				return table;
			}
		};
		bool enabled = false;
		limen::stl::vector<Add> add;
		Look selection = Look::OUTLINE;
		static const limen::property::Table& properties() {
			using Self = EditorSettings;
			static const auto table = limen::property::table<Self>( "editor", {
				LIMEN_PROPERTY( enabled, "enabled", "F1 opens the editor" ),
				LIMEN_PROPERTY( add, "add", "Add menu items: a name and a file" ),
				LIMEN_PROPERTY( selection, "selection", "selection display: shape, outline, or both" ).named( { { "shape", (int64_t) Look::SHAPE }, { "outline", (int64_t) Look::OUTLINE }, { "both", (int64_t) Look::BOTH } } ),
			} );
			return table;
		}
	} editorSettings;
	static limen::StaticInitialization editorBlock( []{ limen::settings::add( "engine.editor", ::editorSettings ); } );
	// render objects of an entity and its children, up to what the pass takes
	void objectsOf( limen::Object& entity, limen::stl::vector<limen::renderer::ObjectId>& objects, size_t depth = 0 ) {
		const auto add = [&]( const limen::Object& root, int32_t index ) {
			const auto object = limen::graph::objectOf( root, index );
			if ( limen::graph::modelOf( root ).nodes[index].mesh < 0 || !object || objects.size() >= 64 ) return;
			if ( std::find( objects.begin(), objects.end(), object ) == objects.end() ) objects.emplace_back( object );
		};
		limen::Object* root = NULL; int32_t index = -1;
		if ( ::nodeOf( entity, root, index ) ) add( *root, index );
		else if ( limen::graph::instanceOf( entity ) ) { for ( int32_t i = 0; i < (int32_t) limen::graph::modelOf( entity ).nodes.size(); ++i ) add( entity, i ); }
		if ( depth < 8 ) for ( auto* child : entity.getChildren() ) ::objectsOf( *(limen::Object*) child, objects, depth + 1 );
	}
	size_t outlineCount = 0;
	// outlines the selection's render objects if the renderer has the pass; returns how many
	size_t outline( limen::Object* chosen ) {
		auto& scene = limen::scene::current();
		if ( !scene.hasComponent<pod::SceneView>() ) return 0;
		limen::stl::vector<limen::renderer::ObjectId> objects;
		if ( chosen && ::editorSettings.selection != Look::SHAPE ) ::objectsOf( *chosen, objects );
		limen::renderer::PostParams values;
		if ( !objects.empty() ) {
			values["scale"] = { limen::gui::scale() };
			// drawn before tonemap and gamma, so its colour is undone through them
			float exposure = 1.0f, gamma = 1.0f;
			limen::property::get( scene, "light.exposure", exposure );
			limen::property::get( scene, "light.gamma", gamma );
			values["exposure"] = { exposure };
			values["gamma"] = { gamma };
		}
		// without the pass the shape is drawn instead
		if ( !limen::renderer::outlineObjects( scene.getComponent<pod::SceneView>().id, objects, values ) ) return 0;
		return objects.size();
	}

	// marks for bodiless entities, and the selection's shape unless it is outlined
	void marks() {
		const pod::Vector4f orange = { 1.0f, 0.55f, 0.1f, 1 };
		auto* chosen = ::selection();
		// one view for all; marks off screen are skipped, scenes have thousands
		const auto view = ::view();
		::bodiless( [&]( limen::Object& object, const pod::Vector3f& position ) {
			if ( &object == chosen ) return;
			const auto at = view.project( position );
			if ( at.z <= 0.0f || at.x < -8.0f || at.y < -8.0f || at.x > view.size.x + 8.0f || at.y > view.size.y + 8.0f ) return;
			::crossOf( position, 5.0f * view.pixel( position ), { 0.6f, 0.6f, 0.65f, 1 } );
		});
		::outlineCount = ::outline( chosen );
		if ( !chosen ) return;
		if ( ::editorSettings.selection != Look::OUTLINE || ::outlineCount == 0 ) ::volume( *chosen, orange );
		::constraintsOf( *chosen );
	}

	// identity of what is changed: its persistent ID (limen::description::idOf), stable across region respawns and node reorders; else, for what the game or a
	// script made (a spawn too: its ID is a save's, never a file's), its uid (edited live, never saved); a node without an ID of its own (a repeated ID) by
	// its root's uid and node index while the root exists
	struct Key {
		limen::stl::string id;
		size_t uid = 0; // no ID: the entity's, or the root's for a node
		int32_t node = -1;
		bool operator==( const Key& other ) const { return id == other.id && uid == other.uid && node == other.node; }
		bool operator!=( const Key& other ) const { return !( *this == other ); }
		size_t hash() const { size_t seed = 0; limen::hash( seed, id, uid, node ); return seed; }
	};
	limen::stl::unordered_map<limen::stl::string, size_t> uidById; // last entity seen for an ID, looked at first
	Key keyOf( limen::Object& entity ) {
		auto id = limen::description::spawned( entity ) ? limen::stl::string() : limen::description::idOf( entity );
		if ( id.empty() ) {
			limen::Object* root = NULL; int32_t index = -1;
			if ( ::nodeOf( entity, root, index ) ) return { "", root->uid(), index };
			return { "", entity.uid() };
		}
		::uidById[id] = entity.uid();
		return { std::move( id ) };
	}
	bool under( limen::Entity& root, const limen::Entity* entity ) {
		for ( auto* child : root.getChildren() ) if ( child == entity || ::under( *child, entity ) ) return true;
		return false;
	}
	// where a key is now: its entity (none while its region is away or once deleted); for a node, the topmost root, the node IDs down from it (nested
	// instances: the outer node's, then its own), and while they exist its own instance root and node index
	struct Place {
		limen::Object* entity = NULL;
		limen::Object* top = NULL;
		limen::stl::vector<limen::stl::string> nodes;
		limen::Object* root = NULL;
		int32_t index = -1;
		bool isNode() const { return top != NULL; }
	};
	// the prefix of a root's node IDs, its own ID's (limen::description::join); "" if none
	limen::stl::string nodesUnder( limen::Object& root ) {
		const auto id = limen::description::idOf( root );
		if ( id.empty() ) return "";
		return id + ( id.find( '#' ) == limen::stl::string::npos ? "#" : "/" );
	}
	Place placeOf( const Key& key ) {
		Place place;
		auto& scene = limen::scene::current();
		limen::Object* entity = NULL;
		if ( key.id.empty() && key.node >= 0 ) {
			// a node without an ID: by root and index, edited live like other ID-less entities
			auto* root = ::inScene( key.uid );
			if ( !root || !limen::graph::instanceOf( *root ) || key.node >= (int32_t) limen::graph::modelOf( *root ).nodes.size() ) return place;
			place.root = root;
			place.index = key.node;
			if ( auto* e = limen::graph::entityOf( *root, key.node ); e && ::under( *root, e ) ) place.entity = e;
			return place;
		}
		if ( key.id.empty() ) entity = ::inScene( key.uid );
		else if ( const auto it = ::uidById.find( key.id ); it != ::uidById.end() ) if ( auto* e = ::inScene( it->second ); e && limen::description::idOf( *e ) == key.id ) entity = e;
		if ( !entity && !key.id.empty() ) {
			// a node, present or away, under a topmost root; else a file's entity, caching every ID seen on the way
			scene.process( [&]( limen::Entity* e ) {
				auto& object = e->as<limen::Object>();
				if ( place.top || !limen::graph::instanceOf( object ) || limen::graph::nodeOf( object ) ) return;
				const auto under = ::nodesUnder( object );
				if ( under.empty() || !key.id.starts_with( under ) ) return;
				auto nodes = limen::string::split( key.id.substr( under.size() ), "/" );
				if ( nodes.empty() || limen::graph::nodeOf( limen::graph::modelOf( object ), nodes.front() ) < 0 ) return;
				place.top = &object;
				place.nodes = std::move( nodes );
			});
			limen::stl::unordered_set<limen::stl::string> seen; // an ID used twice, a file listed twice: the first wins
			if ( !place.top ) scene.process( [&]( limen::Entity* e ) {
				auto id = limen::description::idOf( *e );
				if ( id.empty() || !seen.insert( id ).second ) return;
				if ( id == key.id ) entity = &e->as<limen::Object>();
				::uidById[std::move( id )] = e->uid();
			});
		}
		if ( entity ) {
			// a node: up through its roots to the topmost
			limen::Object* root = NULL; int32_t index = -1;
			for ( limen::Object* at = entity; ::nodeOf( *at, root, index ); at = root ) {
				if ( !place.top ) { place.root = root; place.index = index; }
				place.nodes.insert( place.nodes.begin(), limen::graph::idOf( limen::graph::modelOf( *root ), index ) );
				place.top = root;
			}
			// a node the game deleted is still mapped to its node; only one under its root counts
			place.entity = !place.root || ::under( *place.root, entity ) ? entity : NULL;
			if ( place.entity && !key.id.empty() ) ::uidById[key.id] = entity->uid();
			return place;
		}
		// down the node IDs while each instance exists: the last one's root, index and entity
		limen::Object* at = place.top;
		for ( size_t n = 0; at && limen::graph::instanceOf( *at ) && n < place.nodes.size(); ++n ) {
			const auto index = limen::graph::nodeOf( limen::graph::modelOf( *at ), place.nodes[n] );
			if ( index < 0 ) break;
			if ( n + 1 == place.nodes.size() ) { place.root = at; place.index = index; break; }
			at = limen::graph::entityOf( *at, index );
		}
		if ( auto* e = place.root ? limen::graph::entityOf( *place.root, place.index ) : NULL; e && ::under( *place.root, e ) ) {
			place.entity = e;
			::uidById[key.id] = e->uid();
		}
		return place;
	}
	// the key's entity now, NULL while its region is away; a bone without one is made for the edit, a handle
	limen::Object* entityOf( const Key& key ) {
		const auto place = ::placeOf( key );
		if ( !place.entity && place.root && place.index >= 0 && !limen::graph::entityOf( *place.root, place.index ) ) return limen::animator::attach( *place.root, place.index, limen::animator::EDITOR );
		return place.entity;
	}
	// a root's layer of the editor's node deltas (EDITS), in its Origin and carried by a reload of its graph; null if it has none
	std::shared_ptr<const limen::description::Description> editLayerOf( const limen::Object& root ) {
		if ( const auto* origin = limen::description::originOf( root ) ) for ( const auto& layer : origin->own ) if ( layer && ( layer->flags & limen::description::Description::EDITS ) ) return layer;
		return NULL;
	}
	// a node's delta in a layer, held by the layer; null if it has none
	std::shared_ptr<const limen::description::Description> nodeDeltaOf( const std::shared_ptr<const limen::description::Description>& layer, const limen::description::Id& id ) {
		const auto* delta = layer ? layer->delta( id ) : nullptr;
		return delta ? std::shared_ptr<const limen::description::Description>( layer, delta ) : NULL;
	}
	// a node's deltas along its root's layers, the editor's layer left out: as loaded
	limen::stl::vector<std::shared_ptr<const limen::description::Description>> loadedDeltasOf( const limen::Object& root, int32_t index ) {
		limen::stl::vector<std::shared_ptr<const limen::description::Description>> out;
		const auto& node = limen::graph::modelOf( root ).nodes[index].description;
		const auto* origin = limen::description::originOf( root );
		if ( !node || !node->id.valid() || !origin ) return out;
		for ( const auto& layer : origin->shared() ) if ( layer && !( layer->flags & limen::description::Description::EDITS ) ) if ( const auto* delta = layer->delta( node->id ) ) {
			if ( delta->flags & limen::description::Description::WHOLE ) out.clear(); // an outer node's editor delta
			out.emplace_back( layer, delta );
		}
		return out;
	}
	// a node's deltas merged into one; an offset there is made absolute, since the editor's delta stands for them and is saved as their difference
	std::shared_ptr<const limen::description::Description> mergedOf( const limen::Object& root, int32_t index, const limen::stl::vector<std::shared_ptr<const limen::description::Description>>& layers ) {
		using Description = limen::description::Description;
		const auto& model = limen::graph::modelOf( root );
		if ( layers.empty() ) return NULL;
		if ( layers.size() == 1 && !( layers.front()->transformSet & Description::OFFSET ) ) return layers.front();
		auto merged = std::make_shared<Description>( *layers.front() );
		for ( size_t i = 1; i < layers.size(); ++i ) limen::description::overlay( *merged, *layers[i] );
		if ( merged->transformSet & Description::OFFSET ) {
			limen::stl::vector<const Description*> all;
			if ( const auto& node = model.nodes[index].description ) { all = node->chain(); std::reverse( all.begin(), all.end() ); }
			for ( const auto& layer : layers ) all.emplace_back( layer.get() );
			const auto at = limen::description::placed( all );
			merged->transform.position = at.position;
			merged->transform.orientation = at.orientation;
			merged->transformSet = (uint8_t) ( ( merged->transformSet & ~Description::OFFSET ) | Description::POSITION | Description::ORIENTATION );
		}
		return merged;
	}
	// a node's delta: the editor's (WHOLE: the layers' merged, then edited), else its root's layers merged
	std::shared_ptr<const limen::description::Description> deltaIn( const limen::Object& root, int32_t index ) {
		const auto& model = limen::graph::modelOf( root );
		if ( index < 0 || index >= (int32_t) model.nodes.size() ) return NULL;
		if ( const auto& node = model.nodes[index].description ) if ( auto own = ::nodeDeltaOf( ::editLayerOf( root ), node->id ) ) return own;
		return ::mergedOf( root, index, ::loadedDeltasOf( root, index ) );
	}
	// a node's delta over its importer's: what it is respawned with and saved from; a nested instance's node delta lives in the outer node's `deltas`
	std::shared_ptr<const limen::description::Description> deltaOf( const Place& place ) {
		if ( place.root ) return ::deltaIn( *place.root, place.index );
		// a nested node whose outer node is away: read from the top root's delta of that node
		if ( !place.top || place.nodes.size() < 2 ) return NULL;
		const auto outer = ::deltaIn( *place.top, limen::graph::nodeOf( limen::graph::modelOf( *place.top ), place.nodes.front() ) );
		const limen::description::Description* at = outer.get();
		for ( size_t n = 1; at && n < place.nodes.size(); ++n ) at = at->delta( limen::description::Id::of( place.nodes[n] ) );
		return at ? std::shared_ptr<const limen::description::Description>( outer, at ) : NULL; // kept alive by the outer delta
	}
	std::shared_ptr<const limen::description::Description> deltaOf( const Key& key ) { return ::deltaOf( ::placeOf( key ) ); }
	// a delta's bytes without the editor's WHOLE marks, its nested deltas' included: the editor's copy of a delta is that delta
	void unmark( limen::description::Description& d ) { d.flags &= (uint8_t) ~limen::description::Description::WHOLE; for ( auto& nested : d.deltas ) ::unmark( nested ); }
	limen::stl::vector<uint8_t> deltaBytesOf( const limen::description::Description& d ) { auto copy = d; ::unmark( copy ); return limen::description::toStream( copy ); }
	// whether two deltas are equal by their bytes
	bool same( const std::shared_ptr<const limen::description::Description>& a, const std::shared_ptr<const limen::description::Description>& b ) {
		if ( a == b ) return true;
		if ( !a || !b ) return false;
		return ::deltaBytesOf( *a ) == ::deltaBytesOf( *b );
	}
	// a copy of a node's delta, empty if it has none
	limen::description::Description deltaCopy( const Key& key ) { const auto delta = ::deltaOf( key ); return delta ? *delta : limen::description::Description{}; }
	// replaces an entity's layer flagged `flag` (its editor layer, or the editor's delta of it) with `next`: appended if it has none, removed by a null one
	void relayer( limen::Object& entity, uint8_t flag, const std::shared_ptr<const limen::description::Description>& next ) {
		auto* origin = limen::description::originOf( entity );
		if ( !origin ) return;
		const auto over = std::find_if( origin->over.begin(), origin->over.end(), [&]( const limen::description::Description* d ) { return d && ( d->flags & flag ); } );
		const auto* previous = over != origin->over.end() ? *over : nullptr;
		if ( previous == next.get() ) return;
		if ( previous ) { if ( next ) *over = next.get(); else origin->over.erase( over ); }
		else if ( next ) origin->over.emplace_back( next.get() );
		const auto own = std::find_if( origin->own.begin(), origin->own.end(), [&]( const std::shared_ptr<const limen::description::Description>& d ) { return previous && d.get() == previous; } );
		if ( own != origin->own.end() ) { if ( next ) *own = next; else origin->own.erase( own ); }
		else if ( next ) origin->own.emplace_back( next );
	}
	// sets a node's delta in its root's editor layer, a null one removes it: the layer is copied and swapped in; the node's delta as the layer holds it
	std::shared_ptr<const limen::description::Description> putEdit( limen::Object& root, const limen::description::Id& id, const limen::description::Description* delta ) {
		using Description = limen::description::Description;
		const auto previous = ::editLayerOf( root );
		Description layer = previous ? *previous : Description{};
		layer.flags |= Description::EDITS;
		auto& deltas = layer.deltas;
		const auto it = std::lower_bound( deltas.begin(), deltas.end(), id, []( const Description& d, const limen::description::Id& i ) { return d.id < i; } );
		const bool there = it != deltas.end() && it->id == id;
		if ( delta ) { if ( there ) *it = *delta; else deltas.insert( it, *delta ); }
		else if ( there ) deltas.erase( it );
		else return NULL; // none to remove
		const auto next = deltas.empty() ? NULL : std::make_shared<const Description>( std::move( layer ) );
		::relayer( root, Description::EDITS, next );
		return ::nodeDeltaOf( next, id );
	}
	// sets a node's editor delta, NULL to remove it
	void setDelta( const Key& key, std::shared_ptr<const limen::description::Description> delta ) {
		using Description = limen::description::Description;
		if ( key.id.empty() ) return; // no ID to keep it by
		const auto place = ::placeOf( key );
		if ( !place.isNode() ) return;
		const auto& nodes = place.nodes;
		const auto id = limen::description::Id::of( nodes.back() );
		if ( delta && ( delta->id != id || !( delta->flags & Description::WHOLE ) ) ) { auto own = *delta; own.id = id; own.flags |= Description::WHOLE; delta = std::make_shared<const Description>( std::move( own ) ); }
		// back to as loaded: the editor's layer lets go of it
		if ( delta && place.root ) {
			auto loaded = ::mergedOf( *place.root, place.index, ::loadedDeltasOf( *place.root, place.index ) );
			if ( !loaded ) { auto none = std::make_shared<Description>(); none->id = id; loaded = none; }
			if ( ::same( delta, loaded ) ) delta = NULL;
		}
		if ( place.root ) {
			const auto held = ::putEdit( *place.root, id, delta.get() );
			// the entity, in the scene or detached, layered as it would be respawned: region records are taken against its layers
			if ( auto* entity = limen::graph::entityOf( *place.root, place.index ) ) ::relayer( *entity, Description::WHOLE, held );
		}
		// a nested node's delta also goes into the top root's delta of the outer node, which it is respawned from
		if ( nodes.size() < 2 ) return;
		const auto outer = ::deltaIn( *place.top, limen::graph::nodeOf( limen::graph::modelOf( *place.top ), nodes.front() ) );
		if ( !outer && !delta ) return;
		auto outerDelta = outer ? *outer : limen::description::Description{};
		outerDelta.id = limen::description::Id::of( nodes.front() );
		outerDelta.flags |= Description::WHOLE;
		// down the nested deltas, making missing ones
		const auto byId = []( const limen::description::Description& a, const limen::description::Description& b ) { return a.id < b.id; };
		auto* at = &outerDelta;
		for ( size_t n = 1; n < nodes.size(); ++n ) {
			const auto on = limen::description::Id::of( nodes[n] );
			auto it = std::find_if( at->deltas.begin(), at->deltas.end(), [&]( const limen::description::Description& d ) { return d.id == on; } );
			const bool last = n + 1 == nodes.size();
			if ( it == at->deltas.end() ) {
				if ( !delta ) return; // nothing there to remove
				limen::description::Description entry;
				entry.id = on;
				it = at->deltas.insert( std::upper_bound( at->deltas.begin(), at->deltas.end(), entry, byId ), std::move( entry ) );
			}
			if ( !last ) { at = &*it; continue; }
			if ( delta ) *it = *delta;
			else at->deltas.erase( it );
		}
		auto next = ::putEdit( *place.top, outerDelta.id, &outerDelta );
		// the outer node's entity and the nested ones down to this node's, layered from it as they would be made now (a remade outer node has it as a layer);
		// this node's own entity, while its root exists, from that root's editor layer above
		limen::Object* root = place.top;
		for ( size_t n = 0; root && n < nodes.size(); ++n ) {
			if ( n + 1 == nodes.size() && place.root ) break;
			auto* entity = limen::graph::entityOf( *root, limen::graph::nodeOf( limen::graph::modelOf( *root ), nodes[n] ) );
			if ( !entity ) break;
			::relayer( *entity, Description::WHOLE, next );
			if ( n + 1 == nodes.size() || !limen::graph::instanceOf( *entity ) ) break;
			next = ::nodeDeltaOf( next, limen::description::Id::of( nodes[n + 1] ) );
			root = entity;
		}
	}

	// where a change is written: a file and the IDs down to its entry (a file's entities; for a node, where its topmost root is said, then the node deltas);
	// no IDs means the file as a whole
	struct Target {
		limen::stl::string file;
		limen::stl::vector<limen::stl::string> at; // entity IDs in the file
		limen::stl::vector<limen::stl::string> nodes; // node IDs, for a node
		limen::stl::string name; // a node's
		limen::stl::string why; // why there is no file
		bool node() const { return !nodes.empty(); }
	};
	Target targetOf( const Key& key, limen::Object* entity );
	// the file an entity is made from, its description's source; "" for one with none (an inline entity, a node, one made in code)
	limen::stl::string sourceOf( const limen::Object& entity ) {
		const auto* origin = limen::description::originOf( entity );
		return origin && origin->description ? origin->description->source : limen::stl::string();
	}
	// a file entity's ID (file#7, or file#7/1 inside an instance's prefab) split into the file and the entity IDs down to it
	bool entryOf( const limen::stl::string& id, limen::stl::string& file, limen::stl::vector<limen::stl::string>& at ) {
		const auto hash = id.find( '#' );
		if ( hash == limen::stl::string::npos ) return false;
		file = id.substr( 0, hash );
		at = limen::string::split( id.substr( hash + 1 ), "/" );
		return !file.empty() && !at.empty();
	}
	// an entity's edits: its transform and changed properties as loaded (for revert), which properties were set or reset (for save), a node's delta as loaded
	struct Edits {
		pod::Transform<> transform;
		bool moved = false;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::vector<uint8_t>>> loaded; // codec bytes by property name
		limen::stl::vector<limen::stl::string> reset; // back to what is under it: the key is removed on save, not set
		std::shared_ptr<const limen::description::Description> delta;
		bool resets( const limen::stl::string& name ) const { return std::find( reset.begin(), reset.end(), name ) != reset.end(); }
		// properties written on save: those changed and not reset
		limen::stl::vector<limen::stl::string> sets() const { limen::stl::vector<limen::stl::string> out; for ( const auto& p : loaded ) if ( !resets( p.first ) ) out.emplace_back( p.first ); return out; }
	};
	limen::stl::unordered_map<Key, Edits> edits;
	Edits& editsOf( const Key& key, limen::Object* entity ) {
		auto it = ::edits.find( key );
		if ( it != ::edits.end() ) return it->second;
		auto& edit = ::edits[key];
		if ( entity && entity->hasComponent<pod::Transform<>>() ) edit.transform = entity->getComponent<pod::Transform<>>();
		edit.delta = ::deltaOf( key );
		return edit;
	}
	Edits& editsOf( limen::Object& entity ) { return ::editsOf( ::keyOf( entity ), &entity ); }
	// roots whose import table an edit changed (a material delta, a grid, a filter): made again from their model, as they now say, once nothing is held
	limen::stl::unordered_set<size_t> rebuilds;
	size_t rebuilt = 0; // how many were, for what lists their parts
	void queueRebuild( limen::Object& entity, const limen::stl::string& name ) {
		const auto bound = limen::property::find( entity, name );
		if ( bound.binding && bound.binding->table == &limen::graph::importerTable() && limen::graph::instanceOf( entity ) ) ::rebuilds.insert( entity.uid() );
	}
	// puts an entity's current property values into a description, or removes them with `include` false
	void putProperties( limen::description::Description& into, limen::Object& entity, const limen::stl::vector<limen::stl::string>& names, bool include = true );
	// puts a root's node edits into a description of it, as a save writes them
	void putNodeEdits( limen::description::Description& into, limen::Object& root );
	// writes a node's changed property or transform into its delta
	void describe( limen::Object& entity, const Key& key, const limen::stl::string& name );
	void describeTransform( limen::Object& entity, const Key& key, const Edits& edit );
	// a property's value before its first change
	void keepLoaded( Edits& edit, const limen::stl::string& name, const limen::stl::vector<uint8_t>& before ) {
		for ( const auto& p : edit.loaded ) if ( p.first == name ) return;
		edit.loaded.emplace_back( name, before );
	}
	void recordMove( limen::Object& entity, const pod::Transform<>& before ) {
		const auto& current = entity.getComponent<pod::Transform<>>();
		if ( current.position == before.position && current.orientation == before.orientation && current.scale == before.scale ) return;
		const auto key = ::keyOf( entity );
		const bool first = !::edits.count( key );
		auto& edit = ::editsOf( key, &entity );
		if ( first ) edit.transform = before;
		edit.moved = true;
		::describeTransform( entity, key, edit );
	}
	void revert( limen::Object& entity ) {
		const auto key = ::keyOf( entity );
		auto it = ::edits.find( key );
		if ( it == ::edits.end() ) return;
		::setDelta( key, it->second.delta ); // a node's delta as loaded
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			auto* reference = transform.reference;
			transform = it->second.transform;
			transform.reference = reference;
		}
		for ( const auto& [ name, loaded ] : it->second.loaded ) { limen::property::unpack( entity, name, loaded ); ::queueRebuild( entity, name ); }
		limen::animator::letGo( entity ); // a posed bone returns to its animation
		::edits.erase( it );
	}

	// history (Ctrl+Z, Ctrl+Y): an entity's state before and after one action (a handle drag, a field edit, a console set, a revert)
	struct State {
		pod::Transform<> transform;
		bool held = false; // a bone held where it was posed
	};
	// how to remake an added or deleted entity: a file entity's description and the layers over it, a child file as its listing lists it, or a node's delta;
	// its parent, and where a save writes or removes it
	struct Recipe {
		std::shared_ptr<const limen::description::Description> description; limen::stl::vector<const limen::description::Description*> over;
		limen::stl::string scope; // what its ID is in: an added entity's file
		limen::description::Child child;
		std::shared_ptr<const limen::description::Description> delta; bool node = false;
		Key parent;
		Target target;
		bool hasState = false; State state; // as it was
		struct Descendant;
		limen::stl::vector<Descendant> descendants; // a file's or an add's, parents first, taken out and made again with it
	};
	struct Recipe::Descendant { limen::stl::string id; Recipe recipe; };
	// a property's codec bytes before and after, and whether it was reset (removed on save): what an undo or a redo sets
	struct Swap { limen::stl::string name; limen::stl::vector<uint8_t> before, after; bool resetBefore = false, resetAfter = false; };
	// an undo or redo of a node detached with its region (alive, out of the scene, not respawned from its delta), applied once it is back
	struct OnReturn {
		size_t root = 0; int32_t index = -1;
		bool moved = false; State state;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::vector<uint8_t>>> properties;
	};
	limen::stl::unordered_map<Key, OnReturn> onReturn;
	struct Change {
		enum Kind : uint8_t { CHANGED, ADDED, REMOVED, MAPPED } kind = CHANGED;
		Key key;
		State before, after;
		limen::stl::vector<Swap> properties;
		struct { std::shared_ptr<const limen::description::Description> before, after; } delta; // a node's delta, what it is respawned with
		bool moved = false;
		Recipe recipe; // an add's or a delete's
		struct { limen::stl::string file; limen::stl::vector<uint8_t> before, after; } mapBytes; // the map's bytes; a map add's file
	};
	// by ID, what a save must write: entities to add (or restore after a saved delete) and entities to remove
	limen::stl::unordered_map<limen::stl::string, Recipe> added, removed;
	// how many things a save would write: an edit of what has no ID (made by the game or a script) is never written
	size_t toSave() { return (size_t) std::count_if( ::edits.begin(), ::edits.end(), []( const auto& e ) { return !e.first.id.empty(); } ) + ::added.size() + ::removed.size() + ( ::mapper.unsaved ? 1 : 0 ); }
	limen::stl::vector<Change> undos, redos;
	Change pending;
	bool open = false;
	State stateOf( limen::Object& entity ) {
		State state;
		if ( entity.hasComponent<pod::Transform<>>() ) state.transform = entity.getComponent<pod::Transform<>>();
		state.held = limen::animator::holding( entity );
		return state;
	}
	bool same( const State& a, const State& b ) {
		return a.transform.position == b.transform.position && a.transform.orientation == b.transform.orientation && a.transform.scale == b.transform.scale && a.held == b.held;
	}
	void restore( limen::Object& entity, const State& state ) {
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			transform.position = state.transform.position; transform.orientation = state.transform.orientation; transform.scale = state.transform.scale;
		}
		if ( !state.held ) limen::animator::letGo( entity );
	}
	// whether its transform and changed properties are back to as loaded
	bool isAsLoaded( limen::Object& entity, const Edits& edit ) {
		const auto state = ::stateOf( entity );
		if ( state.held || !( state.transform.position == edit.transform.position && state.transform.orientation == edit.transform.orientation && state.transform.scale == edit.transform.scale ) ) return false;
		limen::stl::vector<uint8_t> bytes;
		for ( const auto& [ name, loaded ] : edit.loaded ) if ( !limen::property::pack( entity, name, bytes ) || bytes != loaded ) return false;
		return true;
	}
	// whether a save would write nothing of an edit: a node's delta as loaded; an entity as loaded, with no reset of a key its file has
	bool savesNothing( const Key& key, limen::Object* entity, const Edits& edit );
	// ends the change in progress, recording it if anything differs
	void commit() {
		if ( !::open ) return;
		::open = false;
		const auto place = ::placeOf( ::pending.key );
		auto* entity = place.entity; // may be the scene, which can hold a graph
		const bool node = place.isNode();
		if ( node ) ::pending.delta.after = ::deltaOf( place );
		auto& properties = ::pending.properties;
		if ( entity ) {
			::pending.after = ::stateOf( *entity );
			const auto it = ::edits.find( ::pending.key );
			for ( auto& s : properties ) {
				limen::property::pack( *entity, s.name, s.after );
				s.resetAfter = it != ::edits.end() && it->second.resets( s.name );
			}
		} else if ( node ) {
			// its region went away mid-change: only its delta is undone
			::pending.after = ::pending.before;
			properties.clear();
		} else return;
		properties.erase( std::remove_if( properties.begin(), properties.end(), []( const Swap& s ) { return s.before == s.after && s.resetBefore == s.resetAfter; } ), properties.end() ); // unchanged ones
		if ( ::same( ::pending.before, ::pending.after ) && properties.empty() && ::same( ::pending.delta.before, ::pending.delta.after ) ) return;
		::undos.emplace_back( std::move( ::pending ) );
		if ( ::undos.size() > 256 ) ::undos.erase( ::undos.begin() );
		::redos.clear();
	}
	// starts a change of an entity, from its state now or `before`
	void begin( limen::Object& entity, const State* before ) {
		const auto key = ::keyOf( entity );
		if ( ::open && ::pending.key == key ) return;
		::commit();
		::pending = {};
		::pending.key = key;
		::pending.before = before ? *before : ::stateOf( entity );
		::pending.delta.before = ::deltaOf( key );
		::open = true;
	}
	// the change in progress moves its entity
	void markMoving() { ::pending.moved = true; }
	// records a property's value (`before`) as it is about to be set: in the change in progress on its first set there, in the edits on its first since load
	void touchProperty( limen::Object& entity, const limen::stl::string& name, const limen::stl::vector<uint8_t>& before ) {
		auto& edit = ::editsOf( entity );
		if ( std::none_of( ::pending.properties.begin(), ::pending.properties.end(), [&]( const Swap& s ) { return s.name == name; } ) ) ::pending.properties.push_back( { name, before, {}, edit.resets( name ) } );
		::keepLoaded( edit, name, before );
		edit.reset.erase( std::remove( edit.reset.begin(), edit.reset.end(), name ), edit.reset.end() );
		::queueRebuild( entity, name );
	}
	// undo or redo; the entity stays unsaved unless back to as loaded. A node whose region is away gets its delta changed, which it respawns with
	void step( bool back ) {
		::commit();
		auto& from = back ? ::undos : ::redos;
		auto& to = back ? ::redos : ::undos;
		if ( from.empty() ) return;
		auto change = std::move( from.back() );
		from.pop_back();
		if ( change.kind == Change::MAPPED ) { ::mapTo( change.mapBytes.file, back ? change.mapBytes.before : change.mapBytes.after ); to.emplace_back( std::move( change ) ); return; }
		if ( change.kind != Change::CHANGED ) { ::restructure( change, back ); to.emplace_back( std::move( change ) ); return; }
		const auto place = ::placeOf( change.key );
		const bool node = place.isNode();
		auto* entity = place.entity;
		if ( !entity && !node ) return; // deleted
		const bool first = !::edits.count( change.key );
		auto& edit = ::editsOf( change.key, entity );
		const auto& state = back ? change.after : change.before; // an away node's state as of this change
		if ( first && !entity ) edit.transform = state.transform;
		edit.moved = edit.moved || change.moved;
		limen::stl::vector<uint8_t> bytes;
		for ( const auto& s : change.properties ) {
			// the loaded value is the current one where nothing changed it yet; set values are written on save, reset ones removed
			::keepLoaded( edit, s.name, entity && limen::property::pack( *entity, s.name, bytes ) ? bytes : back ? s.after : s.before );
			edit.reset.erase( std::remove( edit.reset.begin(), edit.reset.end(), s.name ), edit.reset.end() );
			if ( back ? s.resetBefore : s.resetAfter ) edit.reset.emplace_back( s.name );
		}
		if ( node ) ::setDelta( change.key, back ? change.delta.before : change.delta.after );
		if ( entity ) {
			::restore( *entity, back ? change.before : change.after );
			for ( const auto& s : change.properties ) { limen::property::unpack( *entity, s.name, back ? s.before : s.after ); ::queueRebuild( *entity, s.name ); }
		} else if ( place.root && limen::graph::entityOf( *place.root, place.index ) && limen::graph::despawned( *place.root, place.index ) ) {
			auto& queued = ::onReturn[change.key];
			queued.root = place.root->uid();
			queued.index = place.index;
			if ( change.moved ) { queued.moved = true; queued.state = back ? change.before : change.after; }
			for ( const auto& s : change.properties ) {
				const auto& value = back ? s.before : s.after;
				const auto it = std::find_if( queued.properties.begin(), queued.properties.end(), [&]( const auto& p ) { return p.first == s.name; } );
				if ( it != queued.properties.end() ) it->second = value; else queued.properties.emplace_back( s.name, value );
			}
		}
		if ( ::savesNothing( change.key, entity, edit ) ) ::edits.erase( change.key );
		to.emplace_back( std::move( change ) );
	}
	// applies a detached node's queued undo or redo once its region put it back; one respawned meanwhile already has it from its delta
	void putBack() {
		for ( auto it = ::onReturn.begin(); it != ::onReturn.end(); ) {
			auto* root = ::inScene( it->second.root );
			auto* entity = root ? limen::graph::entityOf( *root, it->second.index ) : NULL;
			if ( entity && limen::graph::despawned( *root, it->second.index ) ) { ++it; continue; }
			if ( entity && ::under( *root, entity ) ) {
				if ( it->second.moved ) ::restore( *entity, it->second.state );
				for ( const auto& [ name, bytes ] : it->second.properties ) limen::property::unpack( *entity, name, bytes );
			}
			it = ::onReturn.erase( it );
		}
	}
	// a revert as an undoable change
	void revertChange( limen::Object& entity ) {
		auto it = ::edits.find( ::keyOf( entity ) );
		if ( it == ::edits.end() ) return;
		::begin( entity );
		limen::stl::vector<uint8_t> current;
		for ( const auto& [ name, loaded ] : it->second.loaded ) if ( limen::property::pack( entity, name, current ) ) ::pending.properties.push_back( { name, current, {}, it->second.resets( name ) } );
		::pending.moved = it->second.moved;
		::revert( entity );
		::commit();
	}


	// add, duplicate and delete: applied to the scene now, written to files on save, undoable
	limen::stl::string sceneFile() { auto& scene = limen::scene::current(); return scene.hasComponent<limen::ObjectBehavior::State>() ? scene.getComponent<limen::ObjectBehavior::State>().system.filename : limen::stl::string(); }
	limen::stl::string directoryOf( const limen::stl::string& file ) { const auto at = file.find_last_of( '/' ); return at == limen::stl::string::npos ? limen::stl::string() : file.substr( 0, at + 1 ); }
	limen::stl::string stemOf( const limen::stl::string& file ) {
		auto name = file.substr( file.find_last_of( '/' ) == limen::stl::string::npos ? 0 : file.find_last_of( '/' ) + 1 );
		if ( const auto dot = name.find_last_of( '.' ); dot != limen::stl::string::npos ) name = name.substr( 0, dot );
		// a copy of a copy numbers from the original: light_2's copy is light_3
		if ( const auto under = name.find_last_of( '_' ); under != limen::stl::string::npos && under + 1 < name.size() && name.find_first_not_of( "0123456789", under + 1 ) == limen::stl::string::npos ) name = name.substr( 0, under );
		return name.empty() ? limen::stl::string( "entity" ) : name;
	}
	// the first free stem_N.json in a folder, from 2
	limen::stl::string unusedFile( const limen::stl::string& dir, const limen::stl::string& stem ) {
		for ( int n = 2; n < 100000; ++n ) if ( const auto file = FMT_FORMAT( "{}{}_{}.json", dir, stem, n ); !limen::vfs::exists( file ) ) return file;
		return "";
	}
	// the ancestor file whose assets list an entity's file, up to the scene's, and its entry there
	limen::stl::string listingOf( limen::Object& entity, limen::description::Child* as = NULL ) {
		const auto file = ::sourceOf( entity );
		if ( file.empty() ) return "";
		for ( limen::Entity* at = entity.hasParent() ? &entity.getParent() : NULL; at; at = at->hasParent() ? &at->getParent() : NULL ) {
			const auto listing = at == (limen::Entity*) &limen::scene::current() ? ::sceneFile() : ::sourceOf( at->as<limen::Object>() ); // the scene's: where the editor saves it
			const auto* description = listing.empty() ? NULL : limen::description::load( listing );
			if ( !description ) continue;
			for ( const auto& child : description->children ) if ( child.file == file ) { if ( as ) *as = child; return listing; }
		}
		return "";
	}
	// the highest entity ID used in a file: its `next id` and entities, plus IDs added since, saved or not; an undone add's ID stays used, as a saved
	// delete's does
	uint32_t highestIdIn( const limen::stl::string& file ) {
		uint32_t highest = 0;
		if ( const auto* d = file.empty() ? NULL : limen::description::load( file ) ) {
			if ( d->nextId ) highest = d->nextId - 1;
			for ( const auto& entity : d->entities ) if ( entity.id.kind == limen::description::Id::SOURCE ) highest = std::max( highest, entity.id.value );
		}
		const auto count = [&]( const limen::stl::string& id, const Recipe& r ) {
			if ( r.scope != file || id.empty() ) return;
			const auto entityId = limen::description::Id::of( limen::description::split( id ).second );
			if ( entityId.kind == limen::description::Id::SOURCE ) highest = std::max( highest, entityId.value );
		};
		for ( const auto& [ id, r ] : ::added ) count( id, r );
		for ( const auto* list : { &::undos, &::redos } ) for ( const auto& c : *list ) if ( c.kind == Change::ADDED || c.kind == Change::REMOVED ) count( c.key.id, c.recipe );
		return highest;
	}
	uint32_t nextIdOf( const limen::stl::string& file ) { return ::highestIdIn( file ) + 1; }
	// makes a file entity under a parent as its file would; `scope` is its ID's file, an added entity's file to be written
	limen::Object& makeInline( limen::Object& parent, std::shared_ptr<const limen::description::Description> description, const limen::stl::vector<const limen::description::Description*>& over, const limen::stl::string& scope ) {
		const auto type = description->typed();
		auto& entity = limen::instantiator::instantiate( type.empty() ? "Object" : type ).as<limen::Object>();
		parent.addChild( entity );
		limen::description::Placement placement;
		placement.root = parent.getComponent<limen::ObjectBehavior::State>().system.root;
		for ( const auto* layer : over ) placement.over.emplace_back( std::shared_ptr<const limen::description::Description>( std::shared_ptr<const limen::description::Description>(), layer ) );
		entity.load( std::move( description ), std::move( placement ) );
		auto& origin = entity.getComponent<limen::description::Origin>();
		origin.fromFile = true;
		origin.scope = scope;
		entity.initialize();
		return entity;
	}
	// remakes an entity from its recipe: its node, description or file; NULL if it can't
	limen::Object* remake( const Key& key, const Recipe& r ) {
		auto& scene = limen::scene::current();
		limen::Object* entity = NULL;
		if ( r.node ) {
			const auto place = ::placeOf( key );
			if ( !place.root ) return NULL;
			auto& root = *place.root;
			::setDelta( key, r.delta ); // its delta as it was, no longer ignored
			if ( !limen::graph::entityOf( root, place.index ) ) limen::graph::spawnUnmade( root, place.index ); // left out as its region came back
			else limen::graph::spawn( root, place.index );
			entity = limen::graph::entityOf( root, place.index );
		} else {
			auto* parent = ::placeOf( r.parent ).entity; // a file entity's: never a bone (only nodes are anchored to one)
			if ( !parent ) parent = &scene;
			if ( r.description ) entity = &::makeInline( *parent, r.description, r.over, r.scope );
			else if ( !r.child.file.empty() ) {
				// as its listing makes it
				entity = &parent->loadChild( r.child.file, false );
				entity->getComponent<limen::description::Origin>().fromFile = !r.target.file.empty();
				entity->initialize();
			}
		}
		if ( entity && r.hasState ) ::restore( *entity, r.state );
		if ( entity ) if ( const auto id = limen::description::idOf( *entity ); !id.empty() ) limen::record::unmark( scene, id ); // back again
		return entity;
	}
	// removes an entity from the scene; a node is despawned and ignored by its delta
	void takeOut( limen::Object* entity, const Key& key, const Recipe& r ) {
		if ( entity && ::selection() == entity ) ::choose( NULL );
		if ( r.node ) {
			if ( const auto place = ::placeOf( key ); place.root ) {
				// ignored by its delta, so not respawned with its region
				auto delta = r.delta ? *r.delta : limen::description::Description{};
				delta.flags |= limen::description::Description::IGNORE_SET | limen::description::Description::IGNORE;
				::setDelta( key, std::make_shared<const limen::description::Description>( std::move( delta ) ) );
				limen::graph::despawn( *place.root, place.index );
				return;
			}
		}
		if ( !entity ) return;
		const auto id = limen::description::idOf( *entity );
		entity->queueDeletion();
		if ( !id.empty() ) limen::record::unmark( limen::scene::current(), id ); // the editor's delete is saved to its file, not recorded as the game's
	}
	void remember( Change&& change ) {
		::undos.emplace_back( std::move( change ) );
		if ( ::undos.size() > 256 ) ::undos.erase( ::undos.begin() );
		::redos.clear();
	}
	// the editor's state of an entity under its new ID, the IDs under it (its inline entities', its nodes') too: history, edits, adds and removes, lookups
	void rekey( const limen::stl::string& from, const limen::stl::string& to ) {
		if ( from.empty() || to.empty() || from == to ) return;
		const auto moved = [&]( const limen::stl::string& id ) {
			if ( id == from ) return to;
			if ( id.size() > from.size() && id.starts_with( from ) && ( id[from.size()] == '#' || id[from.size()] == '/' ) ) return to + id.substr( from.size() );
			return id;
		};
		const auto rekeyed = [&]( Key& key ) { key.id = moved( key.id ); };
		for ( auto* list : { &::undos, &::redos } ) for ( auto& change : *list ) { rekeyed( change.key ); rekeyed( change.recipe.parent ); }
		rekeyed( ::pending.key );
		const auto byKey = [&]( auto& map ) {
			std::remove_reference_t<decltype( map )> out;
			for ( auto& [ key, value ] : map ) { auto now = key; rekeyed( now ); out.emplace( std::move( now ), std::move( value ) ); }
			map = std::move( out );
		};
		byKey( ::edits );
		byKey( ::onReturn );
		const auto byId = [&]( auto& map ) {
			std::remove_reference_t<decltype( map )> out;
			for ( auto& [ id, value ] : map ) out.emplace( moved( id ), std::move( value ) );
			map = std::move( out );
		};
		byId( ::added );
		byId( ::removed );
		byId( ::uidById );
	}
	// adds an entity to the scene file with its next ID, under `under` (default the scene)
	limen::Object* add( limen::description::Description description, limen::Object* under = NULL ) {
		auto& scene = limen::scene::current();
		::commit();
		Recipe r;
		r.scope = ::sceneFile();
		description.id = { limen::description::Id::SOURCE, ::nextIdOf( r.scope ) };
		r.target.file = r.scope;
		r.target.at = { description.id.text() };
		r.description = std::make_shared<const limen::description::Description>( std::move( description ) );
		r.parent = ::keyOf( under ? *under : scene.as<limen::Object>() );
		auto* entity = ::remake( {}, r );
		if ( !entity ) return NULL;
		Change change; change.kind = Change::ADDED; change.key = ::keyOf( *entity ); change.recipe = r;
		if ( !change.key.id.empty() ) ::added[change.key.id] = r;
		::remember( std::move( change ) );
		::choose( entity );
		return entity;
	}
	// adds an engine.editor.add item (a file to import, or a definition) at the pivot
	limen::stl::string addTemplate( const limen::stl::string& file ) {
		if ( file.empty() ) return "error: an add names a file";
		limen::description::Builder added;
		added.prefab( limen::io::resolveURI( file, limen::scene::current().getComponent<limen::ObjectBehavior::State>().system.root ) );
		added.position( ::orbit.pivot ).orientation( { 0, 0, 0, 1 } ).scale( { 1, 1, 1 } );
		for ( const auto& message : added.report().messages ) LIMEN_MSG_WARNING( "the add of {}: {}", file, message );
		auto* entity = ::add( added.build() );
		return entity ? FMT_FORMAT( "added {} ({})", entity->name(), entity->uid() ) : limen::stl::string( "error: it could not be made" );
	}
	// a copy beside an entity, under its parent, as a scene file entity: its file entry's description (a whole file: an import of it) plus its edits
	limen::stl::string duplicate( limen::Object& entity ) {
		limen::Object* owner = NULL; int32_t index = -1;
		if ( ::nodeOf( entity, owner, index ) ) return FMT_FORMAT( "{} is not duplicated: it is a node of its graph", entity.name() );
		const auto key = ::keyOf( entity );
		const auto* origin = limen::description::originOf( entity );
		limen::description::Description copy;
		limen::stl::string file;
		limen::stl::vector<limen::stl::string> at;
		if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, file, at ) ) {
			if ( at.size() != 1 ) return FMT_FORMAT( "{} is not duplicated: it is of its instance's prefab (duplicate the instance)", entity.name() );
			copy = *origin->description;
		} else {
			const auto from = ::sourceOf( entity );
			const auto* fileDescription = from.empty() ? NULL : limen::description::load( from );
			if ( !fileDescription ) return FMT_FORMAT( "{} is not duplicated: it has no file (made by the game)", entity.name() );
			copy.prefabs = { fileDescription };
		}
		// its edits, script properties and its nodes' included
		if ( auto it = ::edits.find( key ); it != ::edits.end() ) { ::putProperties( copy, entity, it->second.sets() ); ::putProperties( copy, entity, it->second.reset, false ); }
		::putNodeEdits( copy, entity );
		// under the same parent: a scene file entity by its ID, else the scene
		copy.parent = {};
		auto* under = entity.hasParent() ? &entity.getParent().as<limen::Object>() : NULL;
		if ( under ) {
			if ( !limen::graph::nodeOf( *under ) && ::entryOf( ::keyOf( *under ).id, file, at ) && at.size() == 1 && file == ::sceneFile() ) copy.parent = limen::description::Id::of( at.front() );
			else if ( (limen::Entity*) under != (limen::Entity*) &limen::scene::current() ) under = NULL; // not a scene file entity: the scene
		}
		// offset across the view by its width; placed under its parent's transform as the original is, or at its world place under another
		pod::Transform<> transform = entity.hasComponent<pod::Transform<>>() ? entity.getComponent<pod::Transform<>>() : pod::Transform<>{};
		const bool referenced = transform.reference && under;
		if ( !referenced ) transform = limen::transform::flatten( transform );
		float width = 1.0f;
		if ( entity.hasComponent<pod::PhysicsBody>() ) { const auto bounds = impl::computeAABB( entity.getComponent<pod::PhysicsBody>() ); width = std::max( 0.25f, limen::vector::norm( bounds.max - bounds.min ) * 0.75f ); }
		transform.position += limen::transform::axes( limen::editor::transformOf( ::orbit ) ).right * width;
		copy.transform.position = transform.position;
		copy.transform.orientation = transform.orientation;
		copy.transform.scale = transform.scale;
		copy.transformSet = limen::description::Description::POSITION | limen::description::Description::ORIENTATION | limen::description::Description::SCALE | ( referenced ? limen::description::Description::REFERENCE : 0 );
		copy.anchor = "";
		auto* added = ::add( std::move( copy ), under );
		return added ? FMT_FORMAT( "duplicated {} ({})", added->name(), added->uid() ) : limen::stl::string( "error: it could not be made" );
	}
	// a description's entry at a target: a file entity or a node delta; NULL if missing, unless `make` creates it (never one of the file's own
	// entities, which only an add makes)
	limen::description::Description* entryIn( limen::description::Description& file, const Target& t, bool make ) {
		using Description = limen::description::Description;
		auto* at = &file;
		const auto step = [&]( limen::stl::vector<Description>& list, const limen::stl::string& id ) -> Description* {
			const auto key = limen::description::Id::of( id );
			if ( const auto it = std::find_if( list.begin(), list.end(), [&]( const Description& d ) { return d.id == key; } ); it != list.end() ) return &*it;
			if ( !make || !key.valid() || &list == &file.entities ) return NULL;
			Description entry;
			entry.id = key;
			return &*list.insert( std::upper_bound( list.begin(), list.end(), entry, []( const Description& a, const Description& b ) { return a.id < b.id; } ), std::move( entry ) );
		};
		for ( const auto& id : t.at ) if ( !( at = step( at->entities, id ) ) ) return NULL;
		for ( const auto& id : t.nodes ) if ( !( at = step( at->deltas, id ) ) ) return NULL;
		return at;
	}
	// a target's entry in its file as saved
	const limen::description::Description* entryAt( const Target& t ) {
		const auto* at = t.file.empty() ? NULL : limen::description::load( t.file );
		for ( const auto& id : t.at ) {
			if ( !at ) return NULL;
			const auto key = limen::description::Id::of( id );
			const auto it = std::find_if( at->entities.begin(), at->entities.end(), [&]( const limen::description::Description& e ) { return e.id == key; } );
			at = it == at->entities.end() ? NULL : &*it;
		}
		for ( const auto& id : t.nodes ) if ( at ) at = at->delta( limen::description::Id::of( id ) );
		return at;
	}
	// whether a description gives a property: a struct table's value, or a script's key
	bool says( const limen::description::Description& d, const limen::stl::string& name ) {
		if ( const auto* path = limen::description::path( name ) ) { limen::description::Value value; return limen::description::find( d.values, path->hash, value ); }
		if ( d.pending.empty() ) return false;
		ext::json::Value keys;
		limen::stl::reader r( d.pending.data(), d.pending.size() );
		limen::property::bytes::get( r, keys );
		return ::memberAt( keys, limen::string::split( name, "." ) ) != NULL;
	}
	bool savesNothing( const Key& key, limen::Object* entity, const Edits& edit ) {
		if ( ::placeOf( key ).isNode() ) return ::same( ::deltaOf( key ), edit.delta );
		if ( !entity || !::isAsLoaded( *entity, edit ) ) return false;
		if ( edit.reset.empty() ) return true;
		const auto* entry = ::entryAt( ::targetOf( key, entity ) );
		return !entry || std::none_of( edit.reset.begin(), edit.reset.end(), [&]( const limen::stl::string& name ) { return ::says( *entry, name ); } );
	}
	// whether the saved files have it: a node or prefab entity unless ignored, a file entity by its entry, a child file by its listing's assets
	bool inFiles( const Recipe& r ) {
		using Description = limen::description::Description;
		const auto& t = r.target;
		if ( !r.node ) {
			const auto* file = t.file.empty() ? NULL : limen::description::load( t.file );
			if ( !file ) return false;
			if ( !r.description ) return std::any_of( file->children.begin(), file->children.end(), [&]( const limen::description::Child& c ) { return c.file == r.child.file; } );
		}
		const auto* entry = ::entryAt( t );
		if ( !entry && !r.node && t.at.size() < 2 ) return false; // its own entry is gone; a prefab entity exists through its prefab
		return !( entry && ( entry->flags & Description::IGNORE_SET ) && ( entry->flags & Description::IGNORE ) );
	}
	// deletes an entity, undoably
	// how an entity is made again: an unsaved add's recipe, a node's delta, a file entity's description and entry, or a child file as its listing lists it
	Recipe recipeOf( limen::Object& entity, const Key& key ) {
		Recipe r;
		if ( const auto it = key.id.empty() ? ::added.end() : ::added.find( key.id ); it != ::added.end() && !it->second.scope.empty() ) r = it->second; // an unsaved add: remade as added
		else {
			limen::Object* owner = NULL; int32_t index = -1;
			const auto* origin = limen::description::originOf( entity );
			limen::stl::string file;
			limen::stl::vector<limen::stl::string> at;
			if ( ::nodeOf( entity, owner, index ) ) {
				r.node = true;
				r.delta = ::deltaOf( key );
				r.target = ::targetOf( key, &entity );
			} else if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, file, at ) ) {
				// a file entity: its description (a saved add owns it) and its entry
				r.description = std::shared_ptr<const limen::description::Description>( std::shared_ptr<const limen::description::Description>(), origin->description );
				for ( const auto& own : origin->own ) if ( own.get() == origin->description ) r.description = own;
				r.over = origin->over;
				r.scope = origin->scope;
				r.target.file = file;
				r.target.at = at;
			} else {
				// a child file, as its listing lists it
				r.child.file = ::sourceOf( entity );
				r.target.file = ::listingOf( entity, &r.child );
			}
		}
		r.parent = entity.hasParent() ? ::keyOf( entity.getParent().as<limen::Object>() ) : Key{};
		r.state = ::stateOf( entity ); r.hasState = true;
		return r;
	}
	// what a save writes of a taken out entity and its descendants: no adds of them, a removal of those its files say
	void takenOut( const limen::stl::string& id, const Recipe& r ) {
		::added.erase( id );
		::removed.erase( id );
		if ( ::inFiles( r ) ) ::removed[id] = r;
		for ( const auto& [ at, recipe ] : r.descendants ) ::takenOut( at, recipe );
	}
	// deletes an entity, undoably, with its descendants a file or an add made (taken out with it, made again with it)
	limen::stl::string discard( limen::Object& entity ) {
		auto& scene = limen::scene::current();
		if ( &entity == &scene || &entity == ::cameraEntity || &entity == &scene.getPlayer() ) return FMT_FORMAT( "{} is not taken out", entity.name() );
		::commit();
		const auto key = ::keyOf( entity );
		const auto name = entity.name();
		auto r = ::recipeOf( entity, key );
		if ( !r.node ) {
			const std::function<void( limen::Object&, Recipe& )> gather = [&]( limen::Object& at, Recipe& into ) {
				for ( auto* child : at.getChildren() ) {
					auto& descendant = child->as<limen::Object>();
					const auto descendantKey = ::keyOf( descendant );
					if ( descendantKey.id.empty() || limen::graph::nodeOf( descendant ) ) continue; // made by the game, or its model's
					auto recipe = ::recipeOf( descendant, descendantKey );
					if ( !recipe.description && recipe.child.file.empty() ) continue;
					auto& entry = into.descendants.emplace_back();
					entry.id = descendantKey.id;
					entry.recipe = std::move( recipe );
					gather( descendant, entry.recipe );
				}
			};
			gather( entity, r );
		}
		const bool again = r.node || r.description || !r.child.file.empty(); // none of these: made by the game, can't be remade
		::takeOut( &entity, key, r );
		if ( !key.id.empty() ) ::takenOut( key.id, r );
		if ( !again ) return FMT_FORMAT( "took out {} (it can't be undone: made by the game)", name );
		Change change; change.kind = Change::REMOVED; change.key = key; change.recipe = r;
		::remember( std::move( change ) );
		return FMT_FORMAT( "took out {}", name );
	}
	// undoes or redoes an add or a delete; the next save writes it against what the files say then
	void restructure( Change& change, bool back ) {
		const bool making = ( change.kind == Change::ADDED ) != back; // an add redone or a delete undone
		const auto& addedMap = change.mapBytes; // the file an add wrote: written again with it, taken off by the save after its undo
		const auto id = change.key.id;
		if ( making ) {
			if ( !addedMap.file.empty() && !limen::vfs::exists( addedMap.file ) ) limen::vfs::write( addedMap.file, addedMap.after.data(), addedMap.after.size() );
			auto* entity = ::remake( change.key, change.recipe );
			if ( !entity ) return;
			// to write: the add again, or no delete; an ID-less entity has a new uid
			const std::function<void( const limen::stl::string&, const Recipe& )> madeAgain = [&]( const limen::stl::string& at, const Recipe& r ) {
				::removed.erase( at );
				if ( !::inFiles( r ) ) ::added[at] = r;
			};
			if ( id.empty() ) change.key = ::keyOf( *entity );
			else madeAgain( id, change.recipe );
			// its descendants, under it (parents first)
			const std::function<void( const Recipe& )> descendants = [&]( const Recipe& r ) {
				for ( const auto& [ at, recipe ] : r.descendants ) {
					if ( !::remake( { at }, recipe ) ) continue;
					madeAgain( at, recipe );
					descendants( recipe );
				}
			};
			descendants( change.recipe );
			::choose( entity );
		} else {
			// a node not made now (a bone no one holds) is ignored by its delta, not made to be taken out
			auto* entity = ::placeOf( change.key ).entity;
			if ( !entity && !change.recipe.node ) return;
			if ( entity ) { change.recipe.state = ::stateOf( *entity ); change.recipe.hasState = true; }
			if ( !id.empty() ) ::takenOut( id, change.recipe );
			::takeOut( entity, change.key, change.recipe ); // its descendants with it; a map file it wrote is taken off by the next save (`unmapped`)
		}
	}

	// the mapper: the scene's map is a .geom one of its entities loads, created beside the scene file on the first map edit; edits change the held map, which
	// limen::geom::hold serves in place of its file until saved so a rebuilt entity draws it; each is undoable by the map's bytes before and after
	// a mapped object is its node in the map's graph, by its ID
	limen::stl::vector<uint8_t> bytesOf( const pod::Geom& geom ) { limen::stl::writer w; limen::geom::toStream( geom, w ); return w.data(); }
	limen::Object* findMap() {
		if ( auto* entity = ::inScene( ::mapper.uid ) ) return entity;
		::mapper.uid = 0;
		limen::Object* mapEntity = NULL;
		limen::stl::string file;
		limen::scene::current().process( [&]( limen::Entity* e ) {
			if ( mapEntity || !e ) return;
			auto& object = e->as<limen::Object>();
			for ( const auto& source : limen::graph::sourcesOf( object ) ) if ( limen::string::lowercase( limen::io::extension( source, -1 ) ) == "geom" ) { mapEntity = &object; file = source; return; }
		} );
		if ( !mapEntity ) return NULL;
		::mapper.uid = mapEntity->uid();
		if ( ::mapper.file.empty() || limen::vfs::layoutOf( file ) != limen::vfs::layoutOf( ::mapper.file ) ) {
			// a different map: read from its file
			if ( !::mapper.file.empty() ) limen::geom::hold( ::mapper.file, NULL );
			::mapper.file = file;
			limen::geom::hold( file, NULL );
			::mapper.geom = {};
			limen::geom::read( file, ::mapper.geom );
			::mapper.saved = ::bytesOf( ::mapper.geom );
			::mapper.unsaved = false;
		}
		return mapEntity;
	}
	// the scene's map, created if missing: map.geom beside the scene file (an existing unloaded one is read) and a scene file entity loading it, added undoably
	bool ensureMap( limen::stl::string& why ) {
		if ( ::findMap() ) return true;
		// in the scene's entity file folder, which its asset is read from
		const auto& root = limen::scene::current().getComponent<limen::ObjectBehavior::State>().system.root;
		auto folder = root.empty() ? ::directoryOf( ::sceneFile() ) : root;
		if ( folder.empty() ) { why = "the scene has no folder to put a map in"; return false; }
		if ( folder.back() != '/' ) folder += '/';
		const auto file = folder + "map.geom";
		pod::Geom geom;
		limen::geom::hold( file, NULL );
		const bool there = limen::vfs::exists( file );
		if ( there ) { if ( !limen::geom::read( file, geom ) ) { why = FMT_FORMAT( "{} is there and is not a map", file ); return false; } }
		else if ( !limen::geom::write( file, geom ) ) { why = FMT_FORMAT( "{} could not be written", file ); return false; } // for its entity to load
		limen::description::Builder map;
		map.name( "map" ).prefab( limen::io::resolveURI( "/model.json" ) ).asset( limen::io::resolveURI( "./map.geom", folder ) );
		map.set( "graph.exporter.enabled", false ).set( "graph.baking.enabled", false ); // baked from the Bake tab, as an added model is
		for ( const auto& message : map.report().messages ) LIMEN_MSG_WARNING( "the map's entity: {}", message );
		auto* entity = ::add( map.build() );
		if ( !entity ) { if ( !there ) limen::vfs::remove( file ); why = "its entity could not be made"; return false; }
		if ( !there ) { auto& added = ::undos.back(); added.mapBytes.file = file; added.mapBytes.after = ::bytesOf( geom ); }
		const auto sources = limen::graph::sourcesOf( *entity );
		::mapper.file = sources.empty() ? file : sources.front(); // as its description names it, for reloads
		::mapper.uid = entity->uid();
		::mapper.geom = std::move( geom );
		::mapper.saved = ::bytesOf( ::mapper.geom );
		::mapper.unsaved = false;
		return true;
	}
	// reloads the map's graph in place from the held map or its file; its entity may be the scene
	void remakeMap() {
		limen::geom::hold( ::mapper.file, ::mapper.unsaved ? &::mapper.geom : NULL );
		// reselect a selected mapped object, whose node gets a new entity
		if ( auto* chosen = ::selection(); chosen && !::mapper.choosing ) if ( const auto id = ::mappedId( *chosen ) ) { ::mapper.choosing = id; ::mapper.waited = 0; }
		::rebuilds.erase( ::mapper.uid ); // made again here, as it says now
		if ( auto* entity = ::inScene( ::mapper.uid ) ) limen::description::reloadAsset( *entity, ::mapper.file );
	}
	// the model asset a root loads, as its description names it; "" if none
	limen::stl::string graphAssetOf( limen::Object& root ) {
		const auto* origin = limen::description::originOf( root );
		if ( origin && origin->description ) for ( const auto* link : origin->description->chain() ) for ( const auto& asset : link->assets ) if ( (limen::asset::Type) asset.type == limen::asset::Type::GRAPH ) return asset.uri;
		return "";
	}
	// the roots an import table edit changed, each made again from its model with its layers and tables as they are, once nothing is held; a node selected
	// in one is selected again by its key
	void rebuild() {
		if ( ::rebuilds.empty() || ::open || limen::gui::active() || ::gizmo.active != limen::gizmo::NONE ) return;
		auto* chosen = ::selection();
		const auto key = chosen ? ::keyOf( *chosen ) : Key{};
		for ( const auto uid : std::exchange( ::rebuilds, {} ) ) {
			auto* root = ::inScene( uid );
			const auto uri = root && limen::graph::instanceOf( *root ) ? ::graphAssetOf( *root ) : limen::stl::string();
			if ( uri.empty() ) continue;
			if ( uid == ::handledUid ) ::handledUid = 0; // its joints go with its animator: the next frame asks for the new ones
			if ( uid == ::mapper.uid ) ::remakeMap(); // from its held map
			else limen::description::reloadAsset( *root, uri );
			++::rebuilt;
		}
		if ( chosen && !::selection() && !key.id.empty() ) ::choose( ::entityOf( key ) );
	}
	// applies a map edit, undoable by its bytes before and after; edits in a run of the same `merge` (a dragged field) fold into one; then reloads the map
	limen::stl::string mapMerging; // the run the last edit belongs to
	limen::stl::string mapEdit( const std::function<limen::stl::string()>& change, const char* merge = NULL ) {
		limen::stl::string why;
		if ( !::ensureMap( why ) ) return "error: " + why;
		::commit();
		const auto before = ::bytesOf( ::mapper.geom );
		const auto result = change();
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == before ) return result;
		if ( merge && ::mapMerging == merge && ::redos.empty() && !::undos.empty() && ::undos.back().kind == Change::MAPPED && ::undos.back().mapBytes.after == before ) ::undos.back().mapBytes.after = after;
		else {
			Change change_;
			change_.kind = Change::MAPPED;
			change_.mapBytes = { ::mapper.file, before, after };
			::remember( std::move( change_ ) );
			::mapMerging = merge ? merge : "";
		}
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		return result;
	}
	// an undo or redo of a map edit: the map from its bytes
	void mapTo( const limen::stl::string& file, const limen::stl::vector<uint8_t>& bytes ) {
		if ( !::findMap() || limen::vfs::layoutOf( file ) != limen::vfs::layoutOf( ::mapper.file ) ) return;
		pod::Geom geom;
		limen::stl::reader r( bytes.data(), bytes.size() );
		if ( !limen::geom::fromStream( r, geom ) ) return;
		::mapper.geom = std::move( geom );
		::mapper.unsaved = bytes != ::mapper.saved;
		::mapper.chosen.clear(); // element indices may be renumbered
		::remakeMap();
	}
	// a map node's object ID, 0 if not one
	uint32_t mappedId( limen::Object& entity ) {
		limen::Object* owner = NULL; int32_t index = -1;
		if ( !::nodeOf( entity, owner, index ) || !owner ) return 0;
		auto* map = ::findMap();
		if ( owner != map || !limen::graph::instanceOf( *owner ) ) return 0;
		const auto id = limen::graph::idOf( limen::graph::modelOf( *owner ), index );
		const uint32_t objectId = (uint32_t) std::strtoul( id.c_str(), NULL, 10 );
		return limen::geom::find( ::mapper.geom, objectId ) ? objectId : 0;
	}
	// a mapped object's handle drag ended: its transform under the map's entity goes into the map, not into a node delta
	void commitMapMove( limen::Object& entity ) {
		::mapper.moving = false;
		auto* object = limen::geom::find( ::mapper.geom, ::mappedId( entity ) );
		if ( !object ) return;
		const auto& t = entity.getComponent<pod::Transform<>>();
		object->transform.position = t.position;
		object->transform.orientation = t.orientation;
		object->transform.scale = t.scale;
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapBytes = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		limen::geom::hold( ::mapper.file, ::mapper.unsaved ? &::mapper.geom : NULL ); // already drawn there: no reload
	}
	// the first front-facing map face a ray hits, where its node is drawn: object ID (0 none), face, distance along the ray, world normal
	uint32_t mapRay( const pod::Ray& ray, int32_t& face, float& t, pod::Vector3f& normal ) {
		auto* map = ::findMap();
		t = INFINITY;
		if ( !map || !limen::graph::instanceOf( *map ) ) return 0;
		const auto& model = limen::graph::modelOf( *map );
		uint32_t best = 0;
		for ( size_t i = 0, count = model.nodes.size(); i < count; ++i ) {
			auto* node = limen::graph::entityOf( *map, (int32_t) i );
			if ( !node ) continue;
			const uint32_t id = (uint32_t) std::strtoul( limen::graph::idOf( model, (int32_t) i ).c_str(), NULL, 10 );
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *node );
			const auto inverse = limen::quaternion::inverse( world.orientation );
			const pod::Vector3f origin = limen::quaternion::rotate( inverse, ray.origin - world.position ) / world.scale;
			const pod::Vector3f direction = limen::quaternion::rotate( inverse, ray.direction ) / world.scale; // not normalized, so distances along it are the ray's
			float at = 0;
			const int32_t f = limen::polymesh::pick( object->mesh, origin, direction, &at );
			if ( f < 0 || at >= t ) continue;
			t = at; best = id; face = f;
			normal = limen::vector::normalize( limen::quaternion::rotate( world.orientation, limen::polymesh::normal( object->mesh, f ) / world.scale ) );
		}
		return best;
	}
	// a map material's world size (limen::graph::materialSize); faces name materials from the map's folder
	pod::Vector2f mapMaterialSize( const limen::stl::string& material ) {
		return material.empty() ? pod::Vector2f{ 1, 1 } : limen::graph::materialSize( limen::io::resolveURI( material, limen::io::directory( ::mapper.file ) ) );
	}
	// world-aligned texture mapping at the material's size; the offset includes the object's origin so adjacent faces line up
	void alignToWorld( pod::PolyMesh::Mapping& m, const pod::Vector2f& size, const pod::Vector3f& origin ) {
		m.scale = size;
		m.offset = { limen::vector::dot( origin, m.u ) / size.x, limen::vector::dot( origin, m.v ) / size.y };
	}
	// a grid block with its origin at its base's centre, where the handles turn and scale it, faces in the paint material; a room is a block inside out
	limen::stl::string mapBlock( const pod::Vector3f& lo, const pod::Vector3f& hi, bool room ) {
		uint32_t mapped = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			if ( !( hi.x > lo.x && hi.y > lo.y && hi.z > lo.z ) ) return "error: a block has a size each way";
			pod::Geom::Object object;
			object.color = ::mapper.color;
			const pod::Vector3f base = { ( lo.x + hi.x ) * 0.5f, lo.y, ( lo.z + hi.z ) * 0.5f };
			object.transform.position = base;
			const int32_t material = ::mapper.material.empty() ? -1 : limen::polymesh::material( object.mesh, ::mapper.material );
			limen::polymesh::box( object.mesh, lo - base, hi - base, material );
			if ( room ) limen::polymesh::flip( object.mesh );
			// textures world-aligned where it is made, at the material's size; they move with it
			const auto size = ::mapMaterialSize( ::mapper.material );
			for ( auto& face : object.mesh.faces ) ::alignToWorld( face.mapping, size, base );
			mapped = limen::geom::add( ::mapper.geom, std::move( object ) );
			::mapper.geom.objects.back().name = FMT_FORMAT( "{}{}", room ? "room" : "block", mapped );
			return FMT_FORMAT( "{} {} mapped, {:.4g} x {:.4g} x {:.4g} m", room ? "room" : "block", mapped, hi.x - lo.x, hi.y - lo.y, hi.z - lo.z );
		} );
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		return result;
	}
	// a prism of an outline on the grid, `height` up, or walls along it (as thick as the amount, else the grid step), its origin the points' centre
	limen::stl::string mapOutline( const limen::stl::vector<pod::Vector3f>& points, bool walls, bool closed, float height, int axis ) {
		uint32_t mapped = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			if ( points.size() < ( walls ? 2u : 3u ) || height == 0 ) return walls ? "error: walls are along two points or more, of a height" : "error: a polygon is of three points or more, of a height";
			// built flat in a frame whose up is the plane's normal, then turned into place; in a side ortho view it extends half the height each side of the
			// plane
			const auto toWorld = [&]( const pod::Vector3f& p ) -> pod::Vector3f { return axis == 0 ? pod::Vector3f{ p.y, -p.x, p.z } : axis == 2 ? pod::Vector3f{ p.x, -p.z, p.y } : p; };
			const auto toLocal = [&]( const pod::Vector3f& p ) -> pod::Vector3f { return axis == 0 ? pod::Vector3f{ -p.y, p.x, p.z } : axis == 2 ? pod::Vector3f{ p.x, p.z, -p.y } : p; };
			pod::Vector3f base = {};
			for ( const auto& p : points ) base = base + p * ( 1.0f / points.size() );
			base[axis] = points[0][axis] - ( axis == 1 ? 0.0f : std::fabs( height ) * 0.5f );
			const float rise = axis == 1 ? height : std::fabs( height );
			pod::Geom::Object object;
			object.color = ::mapper.color;
			object.transform.position = base;
			const int32_t material = ::mapper.material.empty() ? -1 : limen::polymesh::material( object.mesh, ::mapper.material );
			limen::stl::vector<pod::Vector3f> local;
			for ( const auto& p : points ) { auto l = toLocal( p - base ); l.y = 0; local.emplace_back( l ); }
			const auto faces = walls ? limen::polymesh::walls( object.mesh, local, closed, ::mapper.amount > 0 ? ::mapper.amount : ::mapper.step, rise, material ) : limen::polymesh::prism( object.mesh, local, { 0, rise, 0 }, material );
			if ( faces.empty() || std::find( faces.begin(), faces.end(), -1 ) != faces.end() ) return walls ? "error: those walls cannot be made (a path that turns back on itself?)" : "error: that polygon cannot be made (one that crosses itself?)";
			if ( axis != 1 ) for ( auto& v : object.mesh.vertices ) v.position = toWorld( v.position );
			const auto size = ::mapMaterialSize( ::mapper.material );
			for ( auto& face : object.mesh.faces ) {
				face.mapping = limen::polymesh::mappingOf( limen::polymesh::normal( object.mesh, (int32_t) ( &face - object.mesh.faces.data() ) ) );
				::alignToWorld( face.mapping, size, base );
			}
			mapped = limen::geom::add( ::mapper.geom, std::move( object ) );
			::mapper.geom.objects.back().name = FMT_FORMAT( "{}{}", walls ? "walls" : "polygon", mapped );
			return FMT_FORMAT( "{} {} mapped, {} points, {:.4g} m high", walls ? "walls" : "polygon", mapped, points.size(), std::fabs( height ) );
		} );
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		return result;
	}
	limen::stl::string mapDelete( uint32_t id ) {
		return ::mapEdit( [&]() -> limen::stl::string {
			auto& objects = ::mapper.geom.objects;
			const auto it = std::find_if( objects.begin(), objects.end(), [&]( const pod::Geom::Object& o ) { return o.id == id; } );
			if ( it == objects.end() ) return FMT_FORMAT( "error: the map has no object {}", id );
			const auto name = it->name;
			objects.erase( it );
			return FMT_FORMAT( "took {} ({}) out of the map", name, id );
		} );
	}
	// a copy of a mapped object one grid step over
	limen::stl::string mapDuplicate( uint32_t id ) {
		uint32_t mapped = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto copy = *object;
			copy.transform.position.x += ::mapper.step;
			mapped = limen::geom::add( ::mapper.geom, std::move( copy ) );
			auto& added = ::mapper.geom.objects.back();
			added.name = FMT_FORMAT( "{}_{}", added.name.empty() ? limen::stl::string( "geom" ) : added.name, mapped );
			return FMT_FORMAT( "{} duplicated as {}", id, mapped );
		} );
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		return result;
	}
	// paints a face (-1: all of the object's) with a material: a material pack or folder, or an image; "" for none
	limen::stl::string mapPaint( uint32_t id, int32_t face, const limen::stl::string& material ) {
		return ::mapEdit( [&]() -> limen::stl::string {
			auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto& mesh = object->mesh;
			if ( face >= (int32_t) mesh.faces.size() || ( face >= 0 && mesh.faces[face].gone ) ) return FMT_FORMAT( "error: object {} has no face {}", id, face );
			const int32_t index = material.empty() ? -1 : limen::polymesh::material( mesh, material );
			const auto size = ::mapMaterialSize( material );
			size_t painted = 0;
			for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone && ( face < 0 || (int32_t) f == face ) ) {
				mesh.faces[f].material = index;
				::alignToWorld( mesh.faces[f].mapping, size, object->transform.position ); // world-aligned at the material's size
				++painted;
			}
			return FMT_FORMAT( "{} face{} of {} painted with {}", painted, painted == 1 ? "" : "s", id, material.empty() ? limen::stl::string( "none" ) : material );
		} );
	}
	void mapMode( bool on ) {
		::mapper.on = on;
		if ( !on ) ::mapper.block.phase = 0;
		::findMap();
		::saveStatus = on ? FMT_FORMAT( "Mapping: B a block, 1 2 3 pick vertices, edges, faces (4 objects), Shift+click paints a face ({}), [ ] the grid ({} m)", ::mapper.material.empty() ? limen::stl::string( "no material chosen: the Assets tab's Materials" ) : ::mapper.material, ::mapper.step ) : "Mapping off";
	}
	limen::stl::string mapStatus() {
		const char* tools[] = { "none", "block", "block base", "block height", "polygon", "polygon height", "walls", "walls height" };
		const int tool = ::mapper.outline.phase ? ( ::mapper.outline.walls ? 6 : 4 ) + ::mapper.outline.phase - 1 : std::clamp( ::mapper.block.phase, 0, 3 );
		const auto& c = ::mapper.color;
		const char* elements[] = { "object", "vertex", "edge", "face" };
		limen::stl::string chosen;
		for ( const auto i : ::mapper.chosen ) chosen += ( chosen.empty() ? "" : "," ) + std::to_string( i );
		return FMT_FORMAT( "mapping={} map={} objects={} unsaved={} step={} amount={} material={} tint={:.3g},{:.3g},{:.3g},{:.3g} tool={} element={} picked={} chosen={}", ::mapper.on, ::mapper.file.empty() ? limen::stl::string( "none" ) : ::mapper.file, ::mapper.geom.objects.size(), ::mapper.unsaved, ::mapper.step, ::mapper.amount, ::mapper.material.empty() ? limen::stl::string( "none" ) : ::mapper.material, c.x, c.y, c.z, c.w, tools[tool], elements[std::clamp( ::mapper.element, 0, 3 )], ::mapper.picked, chosen.empty() ? limen::stl::string( "none" ) : chosen );
	}
	// the mapper's mouse: the Block tool (a press on the grid or a mapped top starts the base, a drag sizes it, the mouse sets the height, a press maps it)
	// and Shift+click painting the face under the mouse (with Ctrl, all its object's faces); true if it took the click
	bool mapHandle( const pod::Vector2i& mouse, bool panel, bool press ) {
		using namespace limen::inputs::kbm::states;
		auto& block = ::mapper.block;
		const auto ray = ::rayAt( mouse );
		const float step = ::mapper.step;
		const auto snap = [&]( float v ) { return std::round( v / step ) * step; };
		// where the ray meets the plane `axis` = `value`, snapped to the grid on the other two
		const auto onAxis = [&]( int axis, float value, pod::Vector3f& at ) {
			if ( std::fabs( ray.direction[axis] ) < 1.0e-6f ) return false;
			const float t = ( value - ray.origin[axis] ) / ray.direction[axis];
			if ( t <= 0 ) return false;
			at = ray.origin + ray.direction * t;
			for ( int i = 0; i < 3; ++i ) at[i] = i == axis ? value : snap( at[i] );
			return true;
		};
		const auto onPlane = [&]( float y, pod::Vector3f& at ) { return onAxis( 1, y, at ); };
		if ( !::mapper.on ) { block.phase = 0; ::mapper.outline.phase = 0; }
		auto& outline = ::mapper.outline;
		if ( outline.phase == 1 ) {
			// on the first point's plane; the first point on a mapped top under the mouse, else the ground; in a side ortho view, the plane through the pivot
			if ( outline.points.empty() ) {
				outline.axis = ::lens.ortho && std::fabs( ray.direction.y ) < 0.7f ? ( std::fabs( ray.direction.x ) > std::fabs( ray.direction.z ) ? 0 : 2 ) : 1;
				int32_t face = -1; float t = 0; pod::Vector3f normal = {};
				const float value = outline.axis != 1 ? snap( ::orbit.pivot[outline.axis] ) : ::mapRay( ray, face, t, normal ) && normal.y > 0.7f ? snap( ( ray.origin + ray.direction * t ).y ) : 0.0f;
				onAxis( outline.axis, value, outline.at );
			} else onAxis( outline.axis, outline.points[0][outline.axis], outline.at );
			if ( !press || panel ) return true;
			const size_t least = outline.walls ? 2 : 3;
			const auto& first = outline.points.empty() ? outline.at : outline.points[0];
			if ( outline.points.size() >= least && limen::vector::norm( outline.at - first ) < step * 0.5f ) { outline.closed = true; outline.phase = 2; return true; }
			if ( outline.points.empty() || limen::vector::norm( outline.at - outline.points.back() ) >= step * 0.5f ) outline.points.emplace_back( outline.at );
			return true;
		}
		if ( outline.phase == 2 && outline.axis != 1 ) {
			// side views map on ending the points, as deep as the last height
			::saveStatus = ::mapOutline( outline.points, outline.walls, outline.closed, outline.height, outline.axis );
			outline.points.clear();
			outline.phase = 1;
			return true;
		}
		if ( outline.phase == 2 ) {
			pod::Vector3f middle = { 0, outline.points[0].y, 0 };
			for ( const auto& p : outline.points ) { middle.x += p.x / outline.points.size(); middle.z += p.z / outline.points.size(); }
			const pod::Vector3f up = { 0, 1, 0 }, w = middle - ray.origin;
			const float b = limen::vector::dot( up, ray.direction ), c = limen::vector::dot( ray.direction, ray.direction ), d = limen::vector::dot( up, w ), e = limen::vector::dot( ray.direction, w );
			if ( std::fabs( c - b * b ) > 1.0e-6f ) {
				const float s = ( b * e - c * d ) / ( c - b * b );
				outline.height = snap( s );
				if ( std::fabs( outline.height ) < step ) outline.height = s < 0 ? -step : step;
			}
			if ( !press || panel ) return true;
			::saveStatus = ::mapOutline( outline.points, outline.walls, outline.closed, outline.height, 1 );
			outline.points.clear();
			outline.phase = 1; // ready for the next
			return true;
		}
		if ( block.phase == 1 ) {
			if ( !press || panel ) return true;
			// on a mapped top under the mouse, else the ground
			int32_t face = -1; float t = 0; pod::Vector3f normal = {};
			// in a side ortho view, on the plane through the pivot
			block.axis = ::lens.ortho && std::fabs( ray.direction.y ) < 0.7f ? ( std::fabs( ray.direction.x ) > std::fabs( ray.direction.z ) ? 0 : 2 ) : 1;
			const float value = block.axis != 1 ? snap( ::orbit.pivot[block.axis] ) : ::mapRay( ray, face, t, normal ) && normal.y > 0.7f ? snap( ( ray.origin + ray.direction * t ).y ) : 0.0f;
			if ( !onAxis( block.axis, value, block.from ) ) return true;
			block.to = block.from;
			block.phase = 2;
			return true;
		}
		if ( block.phase == 2 ) {
			pod::Vector3f at;
			if ( onAxis( block.axis, block.from[block.axis], at ) ) block.to = at;
			if ( Mouse1 ) return true;
			bool area = true;
			for ( int i = 0; i < 3; ++i ) if ( i != block.axis && std::fabs( block.to[i] - block.from[i] ) < step * 0.5f ) area = false;
			if ( area && block.axis != 1 ) {
				// drawn from a side: as deep as the last height, centred on its plane
				const float deep = std::max( std::fabs( block.height ), step ), middle = block.from[block.axis];
				pod::Vector3f lo = limen::vector::min( block.from, block.to ), hi = limen::vector::max( block.from, block.to );
				lo[block.axis] = middle - deep * 0.5f; hi[block.axis] = middle + deep * 0.5f;
				::saveStatus = ::mapBlock( lo, hi, false );
				block.phase = 1;
				return true;
			}
			block.phase = area ? 3 : 1;
			return true;
		}
		if ( block.phase == 3 ) {
			// height: where the mouse ray passes nearest the vertical through the base's centre
			const pod::Vector3f middle = { ( block.from.x + block.to.x ) * 0.5f, block.from.y, ( block.from.z + block.to.z ) * 0.5f };
			const pod::Vector3f up = { 0, 1, 0 }, w = middle - ray.origin;
			const float b = limen::vector::dot( up, ray.direction ), c = limen::vector::dot( ray.direction, ray.direction ), d = limen::vector::dot( up, w ), e = limen::vector::dot( ray.direction, w );
			if ( std::fabs( c - b * b ) > 1.0e-6f ) {
				const float s = ( b * e - c * d ) / ( c - b * b );
				block.height = snap( s );
				if ( std::fabs( block.height ) < step ) block.height = s < 0 ? -step : step;
			}
			if ( !press || panel ) return true;
			const float y0 = block.from.y, y1 = block.from.y + block.height;
			const pod::Vector3f lo = { std::min( block.from.x, block.to.x ), std::min( y0, y1 ), std::min( block.from.z, block.to.z ) };
			const pod::Vector3f hi = { std::max( block.from.x, block.to.x ), std::max( y0, y1 ), std::max( block.from.z, block.to.z ) };
			::saveStatus = ::mapBlock( lo, hi, false );
			block.phase = 1; // ready for the next
			return true;
		}
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		if ( !::mapper.on || !press || panel || !shift ) return false;
		int32_t face = -1; float t = 0; pod::Vector3f normal = {};
		const uint32_t id = ::mapRay( ray, face, t, normal );
		if ( !id ) return true;
		::saveStatus = ::mapPaint( id, ctrl ? -1 : face, ::mapper.material );
		return true;
	}
	// the mapper each frame: the tools' previews, and selecting a just-mapped object once its entity is rebuilt
	void mapTick() {
		if ( auto* chosen = ::selection() ) if ( const auto id = ::mappedId( *chosen ); id && id != ::mapper.current ) { ::mapper.previous = ::mapper.current; ::mapper.current = id; }
		if ( ::mapper.choosing ) {
			auto* map = ::inScene( ::mapper.uid );
			if ( ++::mapper.waited > 600 ) ::mapper.choosing = 0; // never rebuilt: give up
			else if ( map && limen::graph::instanceOf( *map ) ) {
				const int32_t index = limen::graph::nodeOf( limen::graph::modelOf( *map ), FMT_FORMAT( "{}", ::mapper.choosing ) );
				if ( auto* rebuilt = limen::graph::entityOf( *map, index ) ) { ::choose( rebuilt ); ::mapper.choosing = 0; }
			}
		}
		::drawElements();
		::drawBrush();
		if ( const auto& outline = ::mapper.outline; ::mapper.on && outline.phase ) {
			const pod::Vector4f colour = { 1.0f, 0.6f, 0.1f, 1 };
			const auto& points = outline.points;
			const float rise = outline.phase == 2 ? outline.height : 0.0f;
			const size_t n = points.size();
			for ( size_t i = 0; i + 1 < n || ( outline.phase == 2 && outline.closed && i < n && n > 2 ); ++i ) {
				const auto& a = points[i];
				const auto& b = points[( i + 1 ) % n];
				limen::debug::drawLine( a, b, colour );
				if ( rise != 0 ) { limen::debug::drawLine( a + pod::Vector3f{ 0, rise, 0 }, b + pod::Vector3f{ 0, rise, 0 }, colour ); }
			}
			for ( const auto& p : points ) { if ( rise != 0 ) limen::debug::drawLine( p, p + pod::Vector3f{ 0, rise, 0 }, colour ); }
			if ( outline.phase == 1 ) {
				if ( n ) limen::debug::drawLine( points.back(), outline.at, colour );
				for ( int i = 0; i < 3; ++i ) if ( i != outline.axis ) { pod::Vector3f arm = {}; arm[i] = ::mapper.step * 0.25f; limen::debug::drawLine( outline.at - arm, outline.at + arm, colour ); }
			} else if ( n ) limen::debug::drawText( FMT_FORMAT( "{:.4g} m", std::fabs( rise ) ), points[0] + pod::Vector3f{ 0, rise, 0 }, colour );
		}
		const auto& block = ::mapper.block;
		if ( !::mapper.on || block.phase < 2 ) return;
		const float y1 = block.phase == 3 ? block.from.y + block.height : block.from.y;
		pod::AABB bounds;
		bounds.min = { std::min( block.from.x, block.to.x ), std::min( block.from.y, y1 ), std::min( block.from.z, block.to.z ) };
		bounds.max = { std::max( block.from.x, block.to.x ), std::max( block.from.y, y1 ), std::max( block.from.z, block.to.z ) };
		const pod::Vector4f colour = { 1.0f, 0.6f, 0.1f, 1 };
		::box( bounds, colour );
		limen::debug::drawText( FMT_FORMAT( "{:.4g} x {:.4g} x {:.4g}", bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y, bounds.max.z - bounds.min.z ), bounds.max, colour );
	}
	// Mapping mode's elements: vertices, edges or faces of one mapped object (1, 2, 3; Ctrl+click toggles one), moved by the handles (Shift extrudes faces first)
	// a mapped object's world transform: its node's as drawn, else the map's under the map entity
	pod::Transform<> worldOfMapped( uint32_t id ) {
		pod::Transform<> world;
		if ( const auto* object = limen::geom::find( ::mapper.geom, id ) ) world = object->transform;
		auto* map = ::findMap();
		if ( !map || !limen::graph::instanceOf( *map ) ) return world;
		const int32_t index = limen::graph::nodeOf( limen::graph::modelOf( *map ), FMT_FORMAT( "{}", id ) );
		auto* entity = limen::graph::entityOf( *map, index );
		return entity ? ::worldOf( *entity ) : world;
	}
	pod::Vector3f worldAt( const pod::Transform<>& world, const pod::Vector3f& p ) { return world.position + limen::quaternion::rotate( world.orientation, p * world.scale ); }
	pod::Vector3f localAt( const pod::Transform<>& world, const pod::Vector3f& p ) { return limen::quaternion::rotate( limen::quaternion::inverse( world.orientation ), p - world.position ) / world.scale; }
	// the selected elements' vertices (edge ends, face corners), each once
	limen::stl::vector<int32_t> chosenVertices( const pod::PolyMesh& mesh ) {
		limen::stl::vector<int32_t> vertices;
		const auto add = [&]( int32_t v ) { if ( v >= 0 && (size_t) v < mesh.vertices.size() && !mesh.vertices[v].gone && std::find( vertices.begin(), vertices.end(), v ) == vertices.end() ) vertices.emplace_back( v ); };
		for ( const auto i : ::mapper.chosen ) {
			if ( ::mapper.element == 1 ) add( i );
			else if ( ::mapper.element == 2 ) { if ( i >= 0 && (size_t) i < mesh.edges.size() && !mesh.edges[i].gone ) { add( mesh.halves[i * 2 + 1].vertex ); add( mesh.halves[i * 2].vertex ); } }
			else if ( ::mapper.element == 3 ) for ( const auto v : limen::polymesh::verticesOf( mesh, i ) ) add( v );
		}
		return vertices;
	}
	// drops selected elements that no longer exist (deleted, or the map reloaded)
	void keepChosen() {
		const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		auto& chosen = ::mapper.chosen;
		if ( !object || !::mapper.element ) { chosen.clear(); return; }
		const auto& mesh = object->mesh;
		chosen.erase( std::remove_if( chosen.begin(), chosen.end(), [&]( int32_t i ) {
			if ( i < 0 ) return true;
			if ( ::mapper.element == 1 ) return (size_t) i >= mesh.vertices.size() || mesh.vertices[i].gone;
			if ( ::mapper.element == 2 ) return (size_t) i >= mesh.edges.size() || mesh.edges[i].gone;
			return (size_t) i >= mesh.faces.size() || mesh.faces[i].gone;
		} ), chosen.end() );
	}
	// the selected elements' handle pivot: their vertices' centre, turned with the object in local space
	bool elementPivot( pod::Transform<>& pivot ) {
		::keepChosen();
		const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		if ( !object || ::mapper.chosen.empty() ) return false;
		const auto vertices = ::chosenVertices( object->mesh );
		if ( vertices.empty() ) return false;
		const auto world = ::worldOfMapped( ::mapper.picked );
		pod::Vector3f sum = { 0, 0, 0 };
		for ( const auto v : vertices ) sum = sum + ::worldAt( world, object->mesh.vertices[v].position );
		pivot = {};
		pivot.position = sum * ( 1.0f / vertices.size() );
		if ( ::gizmo.space == limen::gizmo::Space::LOCAL ) pivot.orientation = world.orientation;
		return true;
	}
	void mapElement( int element ) {
		if ( element != ::mapper.element ) ::mapper.chosen.clear();
		::mapper.element = element;
		const char* names[] = { "objects", "vertices", "edges", "faces" };
		::saveStatus = FMT_FORMAT( "Mapping: a click picks {} (1 vertices, 2 edges, 3 faces, 4 objects)", names[std::clamp( element, 0, 3 )] );
	}
	// the map element under the mouse: a face by ray, a vertex or edge within a few pixels (the nearer in depth among near ties); its object's ID, 0 if none
	uint32_t elementAt( const pod::Vector2i& mouse, int32_t& index ) {
		index = -1;
		const auto ray = ::rayAt( mouse );
		if ( ::mapper.element == 3 ) {
			float t = 0; pod::Vector3f normal = {}; int32_t face = -1;
			const auto id = ::mapRay( ray, face, t, normal );
			if ( id ) index = face;
			return id;
		}
		auto* map = ::findMap();
		if ( !map || !limen::graph::instanceOf( *map ) ) return 0;
		const auto& model = limen::graph::modelOf( *map );
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		float best = ( ::mapper.element == 1 ? 10.0f : 6.0f ) * limen::gui::scale(), depth = INFINITY;
		uint32_t hit = 0;
		const auto consider = [&]( float off, float z, uint32_t id, int32_t i ) {
			if ( !( off < best - 1.0f || ( off < best + 1.0f && z < depth ) ) ) return;
			best = std::min( best, off ); depth = z; hit = id; index = i;
		};
		for ( size_t n = 0, count = model.nodes.size(); n < count; ++n ) {
			auto* entity = limen::graph::entityOf( *map, (int32_t) n );
			if ( !entity ) continue;
			const uint32_t id = (uint32_t) std::strtoul( limen::graph::idOf( model, (int32_t) n ).c_str(), NULL, 10 );
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *entity );
			const auto& mesh = object->mesh;
			if ( ::mapper.element == 1 ) {
				for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) {
					const auto p = view.project( ::worldAt( world, mesh.vertices[v].position ) );
					if ( p.z > 0 ) consider( std::hypot( p.x - at.x, p.y - at.y ), p.z, id, (int32_t) v );
				}
				continue;
			}
			for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) {
				const auto a = view.project( ::worldAt( world, mesh.vertices[mesh.halves[e * 2 + 1].vertex].position ) );
				const auto b = view.project( ::worldAt( world, mesh.vertices[mesh.halves[e * 2].vertex].position ) );
				if ( a.z <= 0 || b.z <= 0 ) continue;
				const pod::Vector2f ab = { b.x - a.x, b.y - a.y };
				const float span = ab.x * ab.x + ab.y * ab.y;
				const float t = span > 1.0e-6f ? std::clamp( ( ( at.x - a.x ) * ab.x + ( at.y - a.y ) * ab.y ) / span, 0.0f, 1.0f ) : 0.0f;
				consider( std::hypot( a.x + ab.x * t - at.x, a.y + ab.y * t - at.y ), a.z + ( b.z - a.z ) * t, id, (int32_t) e );
			}
		}
		return hit;
	}
	// a click on an element selects it (Ctrl toggles it), and selects its object for the panels
	void pickElement( const pod::Vector2i& mouse, bool add ) {
		int32_t index = -1;
		const uint32_t id = ::elementAt( mouse, index );
		auto& chosen = ::mapper.chosen;
		if ( !id ) { if ( !add ) chosen.clear(); return; }
		if ( id != ::mapper.picked ) { ::mapper.picked = id; chosen.clear(); }
		const auto it = std::find( chosen.begin(), chosen.end(), index );
		if ( !add ) chosen = { index };
		else if ( it != chosen.end() ) chosen.erase( it );
		else chosen.emplace_back( index );
		if ( auto* map = ::findMap(); map && limen::graph::instanceOf( *map ) ) {
			const int32_t node = limen::graph::nodeOf( limen::graph::modelOf( *map ), FMT_FORMAT( "{}", id ) );
			if ( auto* entity = limen::graph::entityOf( *map, node ) ) ::choose( entity );
		}
	}
	// re-aligns faces' textures to the world for their current facing, keeping their size; extruded walls are made with no facing
	void alignFaces( pod::Geom::Object& object, const limen::stl::vector<int32_t>& faces ) {
		for ( const auto f : faces ) {
			if ( f < 0 || (size_t) f >= object.mesh.faces.size() || object.mesh.faces[f].gone ) continue;
			auto& mapping = object.mesh.faces[f].mapping;
			const auto size = mapping.scale;
			mapping = limen::polymesh::mappingOf( limen::polymesh::normal( object.mesh, f ) );
			::alignToWorld( mapping, size, object.transform.position );
		}
	}
	// element handles pressed: extrudes selected faces by zero first (the drag moves them), records the moving vertices and their positions
	void shapeBegin( const pod::Transform<>& pivot, bool extrude ) {
		::commit();
		auto& shaping = ::mapper.shaping;
		shaping.before = ::mapper.geom;
		::mapper.before = ::bytesOf( ::mapper.geom );
		auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		shaping.walls.clear();
		shaping.extruded = extrude && object && ::mapper.element == 3 && limen::polymesh::extrude( object->mesh, ::mapper.chosen, { 0, 0, 0 }, &shaping.walls );
		shaping.vertices = object ? ::chosenVertices( object->mesh ) : limen::stl::vector<int32_t>{};
		shaping.from.clear();
		for ( const auto v : shaping.vertices ) shaping.from.emplace_back( object->mesh.vertices[v].position );
		// faces whose corners all move: their textures follow with the lock
		shaping.locked.clear();
		if ( object ) for ( size_t f = 0; f < object->mesh.faces.size(); ++f ) if ( !object->mesh.faces[f].gone ) {
			const auto corners = limen::polymesh::verticesOf( object->mesh, (int32_t) f );
			if ( std::all_of( corners.begin(), corners.end(), [&]( int32_t v ) { return std::find( shaping.vertices.begin(), shaping.vertices.end(), v ) != shaping.vertices.end(); } ) ) shaping.locked.emplace_back( (int32_t) f, object->mesh.faces[f].mapping );
		}
		shaping.start = pivot;
		shaping.on = true;
		::warped = {};
	}
	// element handles dragged: moves, turns or scales the vertices about the press pivot; the map is rebuilt on release, the wireframe shows them meanwhile
	void shapeTo( const pod::Transform<>& to ) {
		auto& shaping = ::mapper.shaping;
		auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked );
		if ( !object ) return;
		const auto world = ::worldOfMapped( ::mapper.picked );
		const auto inverse = limen::quaternion::inverse( shaping.start.orientation );
		for ( size_t i = 0; i < shaping.vertices.size(); ++i ) {
			const auto relative = limen::quaternion::rotate( inverse, ::worldAt( world, shaping.from[i] ) - shaping.start.position ) * ( to.scale / shaping.start.scale );
			object->mesh.vertices[shaping.vertices[i]].position = ::localAt( world, to.position + limen::quaternion::rotate( to.orientation, relative ) );
		}
		// texture lock: a moved or turned face keeps its texture, axes turned and offset shifted with it; scaling keeps its own
		if ( !::mapper.lock || shaping.vertices.empty() || ::gizmo.mode == limen::gizmo::Mode::SIZE ) return;
		const auto turned = limen::quaternion::multiply( limen::quaternion::inverse( world.orientation ), limen::quaternion::multiply( limen::quaternion::multiply( to.orientation, inverse ), world.orientation ) );
		const auto moved = object->mesh.vertices[shaping.vertices[0]].position - limen::quaternion::rotate( turned, shaping.from[0] );
		for ( const auto& [ f, start ] : shaping.locked ) {
			auto& m = object->mesh.faces[f].mapping;
			m = start;
			m.u = limen::quaternion::rotate( turned, start.u );
			m.v = limen::quaternion::rotate( turned, start.v );
			m.offset = { start.offset.x - limen::vector::dot( moved, m.u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f ), start.offset.y - limen::vector::dot( moved, m.v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f ) };
		}
	}
	// element handles released: one undoable change including any extrude, then a rebuild; unmoved, it is all undone (no zero-length extrude is left)
	void endShaping() {
		auto& shaping = ::mapper.shaping;
		shaping.on = false;
		bool moved = false;
		if ( const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked ) ) for ( size_t i = 0; i < shaping.vertices.size(); ++i ) moved |= !( object->mesh.vertices[shaping.vertices[i]].position == shaping.from[i] );
		if ( !moved ) { ::mapper.geom = std::move( shaping.before ); shaping.before = {}; return; }
		shaping.before = {};
		if ( auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked ); object && shaping.extruded ) ::alignFaces( *object, shaping.walls );
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapBytes = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		::saveStatus = shaping.extruded ? FMT_FORMAT( "{} face{} pulled out", ::mapper.chosen.size(), ::mapper.chosen.size() == 1 ? "" : "s" ) : FMT_FORMAT( "{} vert{} moved", shaping.vertices.size(), shaping.vertices.size() == 1 ? "ex" : "ices" );
	}
	// one blend brush dab: vertex paint within its radius toward `target`
	void brushDab( float target ) {
		const auto& brush = ::mapper.brush;
		for ( auto& object : ::mapper.geom.objects ) {
			const auto world = ::worldOfMapped( object.id );
			for ( auto& v : object.mesh.vertices ) if ( !v.gone && v.edge >= 0 ) {
				const float off = limen::vector::norm( ::worldAt( world, v.position ) - brush.at );
				if ( off >= brush.radius ) continue;
				v.paint += ( target - v.paint ) * std::min( 1.0f, brush.strength * ( 1.0f - off / brush.radius ) );
			}
		}
	}
	// a stroke released: one undoable change, then a rebuild; the paint draws as vertex alpha
	void endBrushStroke() {
		::mapper.brush.stroking = false;
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapBytes = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		::saveStatus = "painted";
	}
	// the blend brush's mouse: a press on the map starts a stroke, a dab each frame while held
	bool mapBrush( const pod::Vector2i& mouse, bool panel, bool press, bool ctrl ) {
		using namespace limen::inputs::kbm::states;
		auto& brush = ::mapper.brush;
		int32_t face = -1; float t = 0; pod::Vector3f normal = {};
		const auto ray = ::rayAt( mouse );
		brush.hit = !panel && ::mapRay( ray, face, t, normal ) != 0;
		if ( brush.hit ) { brush.at = ray.origin + ray.direction * t; brush.normal = normal; }
		if ( brush.stroking && !Mouse1 ) { ::endBrushStroke(); return true; }
		if ( press && brush.hit && !brush.stroking ) { ::commit(); ::mapper.before = ::bytesOf( ::mapper.geom ); brush.stroking = true; }
		if ( brush.stroking && brush.hit ) ::brushDab( ctrl ? 0.0f : brush.weight );
		return true;
	}
	// the blend brush ring and nearby vertex paint, dark to orange
	void drawBrush() {
		const auto& brush = ::mapper.brush;
		if ( !::mapper.on || !brush.on ) return;
		const pod::Vector4f ring = brush.stroking ? pod::Vector4f{ 1.0f, 0.6f, 0.1f, 1 } : pod::Vector4f{ 0.9f, 0.9f, 0.95f, 1 };
		if ( brush.hit ) {
			const pod::Vector3f n = limen::vector::normalize( brush.normal ), side = limen::vector::normalize( limen::vector::cross( n, std::fabs( n.y ) < 0.9f ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 1, 0, 0 } ) ), up = limen::vector::cross( n, side );
			for ( int i = 0; i < 32; ++i ) {
				const float a = 6.2831853f * i / 32, b = 6.2831853f * ( i + 1 ) / 32;
				limen::debug::drawLine( brush.at + ( side * std::cos( a ) + up * std::sin( a ) ) * brush.radius + n * 0.01f, brush.at + ( side * std::cos( b ) + up * std::sin( b ) ) * brush.radius + n * 0.01f, ring );
			}
		}
		const auto view = ::view();
		const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
		for ( const auto& object : ::mapper.geom.objects ) {
			const auto world = ::worldOfMapped( object.id );
			for ( const auto& v : object.mesh.vertices ) if ( !v.gone && v.edge >= 0 ) {
				const auto p = ::worldAt( world, v.position );
				if ( brush.hit && limen::vector::norm( p - brush.at ) > brush.radius * 3.0f ) continue;
				const auto q = view.project( p );
				if ( q.z <= 0 ) continue;
				const float r = 3.0f;
				limen::gui::rect( { q.x * toGui - r, q.y * toGui - r, r * 2, r * 2 }, pod::Vector4f( { 0.15f + 0.85f * v.paint, 0.15f + 0.45f * v.paint, 0.15f, 1.0f } ) );
			}
		}
	}
	// the mouse in an element mode: the selection's handles, else a click picks (Shift+click paints, as with objects); true if it took the click
	bool mapShape( const pod::Vector2i& mouse, bool panel, bool press, bool snapping ) {
		using namespace limen::inputs::kbm::states;
		if ( ::mapper.on && ::mapper.brush.on && !::mapper.block.phase && !::mapper.outline.phase ) return ::mapBrush( mouse, panel, press, snapping );
		if ( ::mapper.brush.stroking ) ::endBrushStroke();
		auto& shaping = ::mapper.shaping;
		if ( !::mapper.on || !::mapper.element || ::mapper.block.phase || ::mapper.outline.phase ) {
			if ( shaping.on ) { limen::gizmo::end( ::gizmo ); ::endShaping(); }
			::mapper.hovered = 0;
			return false;
		}
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		if ( shaping.on ) {
			if ( !Mouse1 || ::gizmo.active == limen::gizmo::NONE ) { limen::gizmo::end( ::gizmo ); ::endShaping(); ::warped = {}; return true; }
			::gizmo.snaps[0] = ::mapper.step; // the map grid unless Ctrl is held, as for objects
			::shapeTo( limen::gizmo::drag( ::gizmo, view, { at.x + ::warped.x, at.y + ::warped.y }, !snapping ) );
			const auto jump = limen::gui::wrapMouse();
			::warped = { ::warped.x - jump.x, ::warped.y - jump.y };
			return true;
		}
		if ( ::gizmo.active != limen::gizmo::NONE ) return false; // object handles held across a mode change
		pod::Transform<> pivot;
		const bool handles = !panel && ::elementPivot( pivot );
		if ( handles ) limen::gizmo::hover( ::gizmo, view, pivot, at ); else ::gizmo.hovered = limen::gizmo::NONE;
		::mapper.hovered = panel || ::gizmo.hovered != limen::gizmo::NONE ? 0 : ::elementAt( mouse, ::mapper.hover );
		if ( !press || panel ) return true;
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		if ( handles && limen::gizmo::begin( ::gizmo, view, pivot, at ) ) { ::shapeBegin( pivot, shift ); return true; }
		if ( shift ) {
			int32_t face = -1; float t = 0; pod::Vector3f normal = {};
			if ( const uint32_t id = ::mapRay( ::rayAt( mouse ), face, t, normal ) ) ::saveStatus = ::mapPaint( id, ctrl ? -1 : face, ::mapper.material );
			return true;
		}
		::pickElement( mouse, ctrl );
		return true;
	}
	// element modes: the map's edges, the picked object's brighter, and over everything its vertices (vertex mode), the selection and the hovered one
	void drawElements() {
		if ( !::mapper.on || !::mapper.element ) return;
		auto* map = ::findMap();
		if ( !map || !limen::graph::instanceOf( *map ) ) return;
		::keepChosen();
		const auto& model = limen::graph::modelOf( *map );
		const auto view = ::view();
		const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
		const pod::Vector4f wire = { 0.5f, 0.55f, 0.65f, 1 }, bright = { 0.85f, 0.9f, 1.0f, 1 }, picked = { 1.0f, 0.55f, 0.1f, 1 }, lit = { 1.0f, 0.85f, 0.2f, 1 };
		const auto screen = [&]( const pod::Vector3f& p, pod::Vector2f& out ) { const auto q = view.project( p ); out = { q.x * toGui, q.y * toGui }; return q.z > 0; };
		const auto mark = [&]( const pod::Vector3f& p, float r, const pod::Vector4f& colour ) { pod::Vector2f s; if ( screen( p, s ) ) limen::gui::rect( { s.x - r, s.y - r, r * 2, r * 2 }, colour ); };
		const auto line = [&]( const pod::Vector3f& a, const pod::Vector3f& b, float width, const pod::Vector4f& colour ) { pod::Vector2f s, t; if ( screen( a, s ) && screen( b, t ) ) limen::gui::line( s, t, width, colour ); };
		for ( size_t n = 0, count = model.nodes.size(); n < count; ++n ) {
			auto* entity = limen::graph::entityOf( *map, (int32_t) n );
			if ( !entity ) continue;
			const uint32_t id = (uint32_t) std::strtoul( limen::graph::idOf( model, (int32_t) n ).c_str(), NULL, 10 );
			const auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *entity );
			const auto& mesh = object->mesh;
			const auto at = [&]( int32_t v ) { return ::worldAt( world, mesh.vertices[v].position ); };
			const bool mine = id == ::mapper.picked;
			for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) limen::debug::drawLine( at( mesh.halves[e * 2 + 1].vertex ), at( mesh.halves[e * 2].vertex ), mine ? bright : wire );
			if ( ::mapper.element == 1 && ( mine || id == ::mapper.hovered ) ) for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone && mesh.vertices[v].edge >= 0 ) mark( at( (int32_t) v ), 2.0f, mine ? bright : wire ); // the picked object's, and the hovered one's
			const auto element = [&]( int32_t i, const pod::Vector4f& colour, float size ) {
				if ( i < 0 ) return;
				if ( ::mapper.element == 1 ) { if ( (size_t) i < mesh.vertices.size() && !mesh.vertices[i].gone ) mark( at( i ), size + 1.5f, colour ); }
				else if ( ::mapper.element == 2 ) { if ( (size_t) i < mesh.edges.size() && !mesh.edges[i].gone ) line( at( mesh.halves[i * 2 + 1].vertex ), at( mesh.halves[i * 2].vertex ), size, colour ); }
				else {
					const auto corners = limen::polymesh::verticesOf( mesh, i );
					for ( size_t k = 0; k < corners.size(); ++k ) line( at( corners[k] ), at( corners[( k + 1 ) % corners.size()] ), size, colour );
					if ( !corners.empty() ) mark( ::worldAt( world, limen::polymesh::center( mesh, i ) ), size, colour );
				}
			};
			if ( id == ::mapper.hovered ) element( ::mapper.hover, lit, 1.5f );
			if ( mine ) for ( const auto i : ::mapper.chosen ) element( i, picked, 2.5f );
		}
	}
	// an operation on the selected elements: a selection change (loop, ring on edges; grow, shrink on faces) or a map edit (extrude and nudge by a world
	// offset; merge, collapse; split at t; connect; dissolve; remove)
	limen::stl::string mapShapeOp( const limen::stl::string& op, const pod::Vector3f& offset, float t, const char* merge ) {
		::keepChosen();
		const int element = ::mapper.element;
		const char* names[] = { "objects", "vertices", "edges", "faces" };
		const auto wants = [&]( int which ) { return FMT_FORMAT( "error: {} is of {} (picking {} now: 1, 2 and 3 pick vertices, edges and faces)", op, names[which], names[std::clamp( element, 0, 3 )] ); };
		auto& chosen = ::mapper.chosen;
		const uint32_t id = ::mapper.picked;
		if ( !limen::geom::find( ::mapper.geom, id ) || chosen.empty() ) return "error: nothing of the map is chosen (Mapping mode: 1, 2 or 3, then a click)";
		if ( op == "loop" || op == "ring" ) {
			if ( element != 2 ) return wants( 2 );
			const auto& mesh = limen::geom::find( ::mapper.geom, id )->mesh;
			limen::stl::vector<int32_t> out;
			for ( const auto e : chosen ) for ( const auto f : op == "loop" ? limen::polymesh::loop( mesh, e ) : limen::polymesh::ring( mesh, e ) ) if ( std::find( out.begin(), out.end(), f ) == out.end() ) out.emplace_back( f );
			chosen = out;
			return FMT_FORMAT( "{} edges chosen (the {})", chosen.size(), op );
		}
		if ( op == "grow" || op == "shrink" ) {
			if ( element != 3 ) return wants( 3 );
			const auto& mesh = limen::geom::find( ::mapper.geom, id )->mesh;
			chosen = op == "grow" ? limen::polymesh::grow( mesh, chosen ) : limen::polymesh::shrink( mesh, chosen );
			return FMT_FORMAT( "{} faces chosen", chosen.size() );
		}
		return ::mapEdit( [&]() -> limen::stl::string {
			auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto& mesh = object->mesh;
			const auto world = ::worldOfMapped( id );
			const auto toLocal = [&]( const pod::Vector3f& way ) { return limen::quaternion::rotate( limen::quaternion::inverse( world.orientation ), way ) / world.scale; };
			if ( op == "extrude" ) {
				if ( element != 3 ) return wants( 3 );
				limen::stl::vector<int32_t> walls;
				if ( !limen::polymesh::extrude( mesh, chosen, toLocal( offset ), &walls ) ) return "error: those faces cannot be pulled out";
				::alignFaces( *object, walls );
				return FMT_FORMAT( "{} face{} pulled out, {} walls", chosen.size(), chosen.size() == 1 ? "" : "s", walls.size() );
			}
			// by the amount: along the faces' normals, into them, edges cut off, a surface made solid
			if ( op == "push" || op == "inset" || op == "thicken" || op == "bridge" || op == "slice" ) {
				if ( element != 3 ) return wants( 3 );
				limen::stl::vector<int32_t> created;
				if ( op == "push" ) {
					pod::Vector3f way = { 0, 0, 0 };
					for ( const auto f : chosen ) way = way + limen::polymesh::normal( mesh, f );
					if ( limen::vector::dot( way, way ) <= 0 ) return "error: those faces face no way together";
					if ( !limen::polymesh::extrude( mesh, chosen, limen::vector::normalize( way ) * t, &created ) ) return "error: those faces cannot be pulled out";
					::alignFaces( *object, created );
					return FMT_FORMAT( "{} face{} pulled out {:.4g} m", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "inset" ) {
					if ( !limen::polymesh::inset( mesh, chosen, t, &created ) ) return "error: those faces cannot be inset that far";
					return FMT_FORMAT( "{} face{} inset {:.4g} m", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "thicken" ) {
					if ( !limen::polymesh::thicken( mesh, chosen, t, &created ) ) return "error: those faces are not of an open surface (each edge round them open)";
					::alignFaces( *object, created );
					return FMT_FORMAT( "{} face{} made {:.4g} m thick", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "bridge" ) {
					if ( chosen.size() != 2 || !limen::polymesh::bridge( mesh, chosen[0], chosen[1], &created ) ) return "error: a bridge is between two faces of as many corners, none shared";
					::alignFaces( *object, created );
					chosen = created;
					return FMT_FORMAT( "bridged by {} faces", created.size() );
				}
				const uint32_t u = (uint32_t) std::max( 1.0f, offset.x ), v = (uint32_t) std::max( 1.0f, offset.y );
				if ( !limen::polymesh::quadSlice( mesh, chosen, u, v, &created ) ) return "error: only four-sided faces are sliced";
				chosen = created;
				return FMT_FORMAT( "sliced {} by {} into {} faces", u, v, created.size() );
			}
			if ( op == "combine" ) {
				if ( element != 3 ) return wants( 3 );
				size_t joined = 0;
				for ( bool again = true; again; ) {
					again = false;
					for ( size_t i = 0; i < chosen.size() && !again; ++i ) for ( size_t j = i + 1; j < chosen.size() && !again; ++j ) {
						if ( mesh.faces[chosen[i]].gone || mesh.faces[chosen[j]].gone || !limen::polymesh::combine( mesh, chosen[i], chosen[j] ) ) continue;
						++joined; again = true;
					}
				}
				chosen.erase( std::remove_if( chosen.begin(), chosen.end(), [&]( int32_t f ) { return mesh.faces[f].gone; } ), chosen.end() );
				return joined ? FMT_FORMAT( "{} face{} combined into {}", joined + chosen.size(), joined + chosen.size() == 1 ? "" : "s", chosen.size() ) : "error: none of those faces share a run of edges";
			}
			if ( op == "bevel" ) {
				if ( element != 2 ) return wants( 2 );
				limen::stl::vector<int32_t> created;
				if ( !limen::polymesh::bevel( mesh, chosen, t, &created ) ) return "error: those edges cannot be cut off (each end of three edges, of one chosen edge, and longer than it is wide)";
				::alignFaces( *object, created );
				::mapper.element = 3;
				chosen = created;
				return FMT_FORMAT( "{} edge{} bevelled {:.4g} m", created.size(), created.size() == 1 ? "" : "s", t );
			}
			// the selected faces' textures
			if ( op.starts_with( "texture." ) ) {
				if ( element != 3 ) return wants( 3 );
				const auto how = op.substr( 8 );
				const int justified = how == "fit" ? limen::polymesh::FIT : how == "left" ? limen::polymesh::LEFT : how == "right" ? limen::polymesh::RIGHT : how == "top" ? limen::polymesh::TOP : how == "bottom" ? limen::polymesh::BOTTOM : how == "center" ? limen::polymesh::CENTER : -1;
				if ( how == "wrap" ) {
					// from the first, each continues the texture of an already wrapped face it shares an edge with
					limen::stl::vector<int32_t> wrapped = { chosen.front() };
					for ( bool more = true; more; ) {
						more = false;
						for ( const auto f : chosen ) if ( std::find( wrapped.begin(), wrapped.end(), f ) == wrapped.end() ) for ( const auto from : wrapped ) if ( limen::polymesh::wrap( mesh, from, f ) ) { wrapped.emplace_back( f ); more = true; break; }
					}
					return FMT_FORMAT( "{} face{} wrapped from {}", wrapped.size() - 1, wrapped.size() == 2 ? "" : "s", chosen.front() );
				}
				for ( const auto f : chosen ) {
					auto& m = mesh.faces[f].mapping;
					if ( justified >= 0 ) limen::polymesh::justify( mesh, f, justified );
					else if ( how == "face" ) limen::polymesh::alignToFace( mesh, f );
					else if ( how == "world" ) ::alignFaces( *object, { f } );
					else if ( how == "turn" ) limen::polymesh::turn( m, limen::polymesh::normal( mesh, f ), t );
					else if ( how == "scale" ) m.scale = { offset.x != 0 ? offset.x : m.scale.x, offset.y != 0 ? offset.y : m.scale.y };
					else if ( how == "offset" ) m.offset = { offset.x, offset.y };
					else if ( how == "scale.u" ) m.scale.x = t != 0 ? t : m.scale.x;
					else if ( how == "scale.v" ) m.scale.y = t != 0 ? t : m.scale.y;
					else if ( how == "offset.u" ) m.offset.x = t;
					else if ( how == "offset.v" ) m.offset.y = t;
					else return FMT_FORMAT( "error: no texture {}", how );
				}
				return FMT_FORMAT( "{} of {} face{}: {}", chosen.size() == 1 ? "texture" : "textures", chosen.size(), chosen.size() == 1 ? "" : "s", how );
			}
			// the selected vertices, or faces' corners, painted this far toward their blend textures
			if ( op == "blend" ) {
				if ( element != 1 && element != 3 ) return wants( 1 );
				const auto vertices = ::chosenVertices( mesh );
				for ( const auto v : vertices ) mesh.vertices[v].paint = std::clamp( t, 0.0f, 1.0f );
				return FMT_FORMAT( "{} vert{} painted {:.3g}", vertices.size(), vertices.size() == 1 ? "ex" : "ices", std::clamp( t, 0.0f, 1.0f ) );
			}
			if ( op == "nudge" ) {
				const auto vertices = ::chosenVertices( mesh );
				const auto way = toLocal( offset );
				for ( const auto v : vertices ) mesh.vertices[v].position = mesh.vertices[v].position + way;
				// texture lock: a face whose corners all moved keeps its texture
				if ( ::mapper.lock ) for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
					const auto corners = limen::polymesh::verticesOf( mesh, (int32_t) f );
					if ( !std::all_of( corners.begin(), corners.end(), [&]( int32_t v ) { return std::find( vertices.begin(), vertices.end(), v ) != vertices.end(); } ) ) continue;
					auto& m = mesh.faces[f].mapping;
					m.offset = { m.offset.x - limen::vector::dot( way, m.u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f ), m.offset.y - limen::vector::dot( way, m.v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f ) };
				}
				return FMT_FORMAT( "{} vert{} moved", vertices.size(), vertices.size() == 1 ? "ex" : "ices" );
			}
			if ( op == "remove" ) {
				size_t count = 0;
				for ( const auto i : chosen ) {
					if ( element == 1 && !mesh.vertices[i].gone ) { limen::polymesh::removeVertex( mesh, i ); ++count; }
					else if ( element == 2 ) count += limen::polymesh::dissolve( mesh, i ) ? 1 : 0;
					else if ( element == 3 && !mesh.faces[i].gone ) { limen::polymesh::removeFace( mesh, i ); ++count; }
				}
				chosen.clear();
				return count ? FMT_FORMAT( "{} of the {} taken out", count, names[element] ) : FMT_FORMAT( "error: none of those {} could be taken out", names[element] );
			}
			if ( op == "merge" || op == "collapse" ) {
				if ( element == 1 ) {
					const int32_t one = limen::polymesh::merge( mesh, chosen );
					if ( one < 0 ) return "error: those vertices cannot be made one (a face would go round one twice)";
					chosen = { one };
					return FMT_FORMAT( "vertices made one ({})", one );
				}
				if ( element != 2 ) return wants( 2 );
				limen::stl::vector<int32_t> ones;
				for ( const auto e : chosen ) if ( const int32_t one = limen::polymesh::collapse( mesh, e ); one >= 0 ) ones.emplace_back( one );
				if ( ones.empty() ) return "error: those edges cannot be collapsed";
				::mapper.element = 1;
				chosen = ones;
				return FMT_FORMAT( "{} edge{} collapsed", ones.size(), ones.size() == 1 ? "" : "s" );
			}
			if ( op == "split" ) {
				if ( element != 2 ) return wants( 2 );
				limen::stl::vector<int32_t> created;
				for ( const auto e : chosen ) if ( const int32_t v = limen::polymesh::split( mesh, e, t ); v >= 0 ) created.emplace_back( v );
				if ( created.empty() ) return "error: those edges cannot be cut there";
				::mapper.element = 1;
				chosen = created;
				return FMT_FORMAT( "{} edge{} cut", created.size(), created.size() == 1 ? "" : "s" );
			}
			if ( op == "connect" ) {
				// vertices: each pair sharing a face; edges: cut through their midpoints, as a selected ring is cut around
				if ( element != 1 && element != 2 ) return wants( 1 );
				const auto before = mesh;
				limen::stl::vector<int32_t> ends = chosen, edges;
				if ( element == 2 ) { ends.clear(); for ( const auto e : chosen ) if ( const int32_t v = limen::polymesh::split( mesh, e, 0.5f ); v >= 0 ) ends.emplace_back( v ); }
				for ( size_t i = 0; i < ends.size(); ++i ) for ( size_t j = i + 1; j < ends.size(); ++j ) if ( limen::polymesh::connect( mesh, ends[i], ends[j] ) ) {
					const int32_t half = limen::polymesh::find( mesh, ends[i], ends[j] );
					if ( half >= 0 ) edges.emplace_back( limen::polymesh::edgeOf( half ) );
				}
				if ( edges.empty() ) { mesh = before; return "error: no two of those have a face to cut between them"; }
				::mapper.element = 2;
				chosen = edges;
				return FMT_FORMAT( "{} edge{} made", edges.size(), edges.size() == 1 ? "" : "s" );
			}
			if ( op == "dissolve" ) {
				if ( element != 2 ) return wants( 2 );
				size_t dissolved = 0;
				for ( const auto e : chosen ) dissolved += limen::polymesh::dissolve( mesh, e ) ? 1 : 0;
				chosen.clear();
				return dissolved ? FMT_FORMAT( "{} edge{} dissolved", dissolved, dissolved == 1 ? "" : "s" ) : "error: none of those edges is between two faces";
			}
			return FMT_FORMAT( "error: {} is not done to elements", op );
		}, merge );
	}
	// Convert to Mesh: a model's triangles as drawn now become a mapped object at the model's place, mapped by their UVs (limen::polymesh::fromTriangles);
	// materials that are assets stay, a model's own are written beside the map (materials/<model>/<name>.pack, with the images held now); a selected node
	// converts its model
	limen::stl::string mapConvert( limen::Object& chosen ) {
		limen::Object* model = &chosen;
		int32_t node = -1;
		if ( !limen::graph::instanceOf( chosen ) && !( ::nodeOf( chosen, model, node ) && model && limen::graph::instanceOf( *model ) ) ) return FMT_FORMAT( "error: {} is no model (nothing of it is drawn as a graph's)", chosen.name() );
		uint32_t mapped = 0;
		size_t skipped = 0, triangles = 0, unseen = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *model );
			std::lock_guard<std::mutex> lock( *resources.mutex ); // loader threads read the registry under it
			const auto slots = limen::graph::textureSlots( resources );
			const auto origin = ::worldOf( *model ).position;
			const auto folder = ::directoryOf( ::mapper.file );
			const auto uri = limen::graph::fileOf( *model );
			auto stem = limen::io::basename( uri.empty() ? model->name() : uri );
			for ( auto& c : stem ) if ( !std::isalnum( (unsigned char) c ) && c != '_' && c != '-' ) c = '_';
			pod::Geom::Object object;
			object.name = FMT_FORMAT( "{}_mesh", stem );
			object.transform.position = origin;
			// a material by key: an asset path as is, else written as an asset with the images it is drawn with
			limen::stl::unordered_map<limen::stl::string, int32_t> materials;
			const auto materialOf = [&]( int32_t place ) -> int32_t {
				if ( place < 0 || place >= (int32_t) resources.materials.keys.size() ) return -1;
				const auto& key = resources.materials.keys[place];
				if ( auto it = materials.find( key ); it != materials.end() ) return it->second;
				limen::stl::string path = key;
				if ( key.find( "://" ) == limen::stl::string::npos ) {
					auto name = key;
					for ( auto& c : name ) if ( !std::isalnum( (unsigned char) c ) && c != '_' && c != '-' ) c = '_';
					path = FMT_FORMAT( "./materials/{}/{}.pack", stem, name );
					const auto found = resources.materials.map.find( key );
					if ( found == resources.materials.map.end() ) return materials[key] = -1;
					const auto& material = found->second;
					limen::stl::vector<std::pair<limen::stl::string, const pod::Image*>> images;
					for ( const auto& texture : limen::graph::materialTextures() ) {
						const int32_t index = material.*texture.index;
						if ( index < 0 ) continue;
						const auto image = resources.images.map.find( limen::graph::imageOf( resources, slots, index, false ) );
						if ( image != resources.images.map.end() && !image->second.data.pixels.empty() ) images.emplace_back( texture.name, &image->second.data );
						else ++unseen;
					}
					const auto file = limen::io::resolveURI( path, folder );
					limen::io::mkdir( limen::io::directory( file ) );
					if ( !limen::graph::writeMaterial( file, material, images ) ) path.clear();
				}
				const int32_t index = path.empty() ? -1 : limen::polymesh::material( object.mesh, path );
				materials[key] = index;
				return index;
			};
			limen::stl::vector<pod::Vector3f> positions;
			limen::stl::vector<pod::Vector2f> uvs;
			limen::stl::vector<int32_t> faced;
			const auto& graphModel = limen::graph::modelOf( *model );
			for ( size_t n = 0; n < graphModel.nodes.size(); ++n ) {
				const auto& at = graphModel.nodes[n];
				auto* entity = limen::graph::entityOf( *model, (int32_t) n );
				if ( at.mesh < 0 || at.mesh >= (int32_t) graphModel.meshes.size() || !entity ) continue;
				const pod::Matrix4f world = limen::transform::model( ::worldOf( *entity ) );
				const auto& name = graphModel.meshes[at.mesh];
				const auto meshFound = resources.meshes.map.find( name );
				const auto primitivesFound = resources.primitives.map.find( name );
				if ( meshFound == resources.meshes.map.end() || primitivesFound == resources.primitives.map.end() ) continue; // streamed out
				auto& mesh = meshFound->second;
				const auto& primitives = primitivesFound->second;
				mesh.updateDescriptor();
				for ( size_t v = 0; v < mesh.buffer_views.size(); ++v ) {
					const auto& view = mesh.buffer_views[v];
					if ( !view.has( "position" ) || !view["position"].valid() ) continue;
					const auto& place = view["position"];
					const bool textured = view.has( "uv" ) && view["uv"].valid();
					const bool indexed = view.has( "index" ) && view["index"].valid() && view.index.count;
					const int32_t material = v < primitives.size() ? materialOf( (int32_t) primitives[v].instance.materialID ) : -1;
					const bool strip = view.topology == limen::mesh::Topology::STRIP;
					const size_t slotsOf = indexed ? ( strip ? limen::mesh::triangleSlots( view ) : view.index.count / 3 ) : view.vertex.count / 3;
					for ( size_t t = 0; t < slotsOf; ++t ) {
						size_t corner[3];
						if ( strip ) {
							if ( !limen::mesh::isTriangle( view, view["index"], t ) ) continue;
							for ( int k = 0; k < 3; ++k ) corner[k] = limen::mesh::fetchIndex( view, view["index"], t + k );
							if ( t % 2 ) std::swap( corner[1], corner[2] ); // a strip alternates winding
						} else for ( int k = 0; k < 3; ++k ) corner[k] = indexed ? limen::mesh::fetchIndex( view, view["index"], t * 3 + k ) : t * 3 + k;
						for ( int k = 0; k < 3; ++k ) {
							positions.emplace_back( limen::matrix::multiply( world, limen::mesh::fetchVertex( view, place, corner[k] ) ) - origin );
							uvs.emplace_back( textured ? limen::mesh::fetchVertexAttribute<pod::Vector2f>( view, view["uv"], corner[k] ) : pod::Vector2f{ 0, 0 } );
						}
						faced.emplace_back( material );
					}
				}
			}
			triangles = faced.size();
			if ( !triangles ) return FMT_FORMAT( "error: {} draws no triangles here (streamed out, or none of its own)", model->name() );
			skipped = limen::polymesh::fromTriangles( object.mesh, positions, uvs, faced );
			mapped = limen::geom::add( ::mapper.geom, std::move( object ) );
			return "";
		} );
		if ( result.starts_with( "error" ) ) return result;
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		const auto* object = limen::geom::find( ::mapper.geom, mapped );
		int32_t v = 0, e = 0, f = 0;
		if ( object ) limen::polymesh::count( object->mesh, v, e, f );
		return FMT_FORMAT( "{} made object {}: {} triangles into {} faces{}{}", model->name(), mapped, triangles, f, skipped ? FMT_FORMAT( ", {} left out (no area, or an edge of three)", skipped ) : limen::stl::string(), unseen ? FMT_FORMAT( ", {} of its textures not held here (written without them)", unseen ) : limen::stl::string() );
	}
	// whole-object operations on a mapped object: cut by a world plane (keep 1 or -1 keeps that side closed, 0 both), mirrored through one (keep: joined to
	// its image, 0 in place)
	// a boolean of two mapped objects (union, subtract, intersect: limen::polymesh::boolean); the second is consumed
	limen::stl::string mapBoolean( uint32_t a, uint32_t b, int op ) {
		const char* names[] = { "made one with", "less", "kept where it meets" };
		if ( op < 0 || op > 2 ) return "error: a boolean is a union, a subtract or an intersect";
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			auto* one = limen::geom::find( ::mapper.geom, a );
			const auto* two = limen::geom::find( ::mapper.geom, b );
			if ( !one || !two || a == b ) return FMT_FORMAT( "error: a boolean is of two of the map's objects ({} and {})", a, b );
			// the second in the first's space, its vertices and textures kept where they are in the world
			const auto wa = ::worldOfMapped( a ), wb = ::worldOfMapped( b );
			auto other = two->mesh;
			for ( auto& v : other.vertices ) if ( !v.gone ) v.position = ::localAt( wa, ::worldAt( wb, v.position ) );
			const auto back = limen::quaternion::inverse( wa.orientation );
			for ( auto& face : other.faces ) if ( !face.gone ) {
				auto& m = face.mapping;
				const auto u = limen::quaternion::rotate( wb.orientation, m.u ), v = limen::quaternion::rotate( wb.orientation, m.v );
				m.offset.x += limen::vector::dot( wa.position - wb.position, u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f );
				m.offset.y += limen::vector::dot( wa.position - wb.position, v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f );
				m.u = limen::quaternion::rotate( back, u ); m.v = limen::quaternion::rotate( back, v );
			}
			if ( !limen::polymesh::boolean( one->mesh, other, op ) ) return "error: those cannot be made one (their pieces would not join)";
			auto& objects = ::mapper.geom.objects;
			objects.erase( std::remove_if( objects.begin(), objects.end(), [&]( const pod::Geom::Object& o ) { return o.id == b; } ), objects.end() );
			if ( ::mapper.picked == a || ::mapper.picked == b ) ::mapper.chosen.clear();
			return FMT_FORMAT( "{} {} {} (taken into it)", a, names[op], b );
		} );
		if ( !result.starts_with( "error" ) ) { ::mapper.current = a; ::mapper.previous = 0; ::mapper.choosing = a; ::mapper.waited = 0; }
		return result;
	}
	uint32_t mapTarget() {
		if ( ::mapper.on && ::mapper.element && limen::geom::find( ::mapper.geom, ::mapper.picked ) ) return ::mapper.picked;
		auto* chosen = ::selection();
		return chosen ? ::mappedId( *chosen ) : 0;
	}
	limen::stl::string mapObjectOp( const limen::stl::string& op, const pod::Vector3f& point, const pod::Vector3f& normal, int keep ) {
		const uint32_t id = ::mapTarget();
		if ( !id ) return "error: no mapped object is chosen";
		return ::mapEdit( [&]() -> limen::stl::string {
			auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			const auto world = ::worldOfMapped( id );
			// the plane in object space: a normal transforms by the inverse scale
			const auto at = ::localAt( world, point );
			const auto way = limen::quaternion::rotate( limen::quaternion::inverse( world.orientation ), normal ) * world.scale;
			if ( op == "clip" ) {
				if ( !limen::polymesh::clip( object->mesh, at, way, keep ) ) return "error: it cannot be cut there";
				return keep ? FMT_FORMAT( "{} clipped", id ) : FMT_FORMAT( "{} cut", id );
			}
			if ( op == "mirror" ) {
				if ( !limen::polymesh::mirror( object->mesh, at, way, keep != 0 ) ) return "error: it cannot be mirrored there (clip it to one side first)";
				if ( id == ::mapper.picked ) ::mapper.chosen.clear();
				return FMT_FORMAT( "{} mirrored", id );
			}
			return FMT_FORMAT( "error: {} is not done to objects", op );
		} );
	}
	// cuts a mapped object along an axis through its selected elements' centre, else its origin
	limen::stl::string mapCut( int axis ) {
		const uint32_t id = ::mapTarget();
		pod::Transform<> pivot;
		const pod::Vector3f point = id == ::mapper.picked && ::elementPivot( pivot ) ? pivot.position : ::worldOfMapped( id ).position;
		pod::Vector3f normal = { 0, 0, 0 };
		normal[axis] = 1;
		return ::mapObjectOp( "clip", point, normal, 0 );
	}
	limen::stl::string mapMirror( int axis ) {
		pod::Vector3f normal = { 0, 0, 0 };
		normal[axis] = 1;
		return ::mapObjectOp( "mirror", ::worldOfMapped( ::mapTarget() ).position, normal, 1 );
	}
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
			return ( ::saveStatus = ::mapPaint( id( 2 ), a[3] == "all" ? -1 : std::atoi( a[3].c_str() ), a.size() > 4 ? a[4] : ::mapper.material ) );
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
		if ( sub == "clip" || sub == "mirror" ) {
			if ( a.size() < 8 ) return FMT_FORMAT( "invalid invocation: editor mesh {} <x> <y> <z> <nx> <ny> <nz> [keep]", sub );
			return ( ::saveStatus = ::mapObjectOp( sub, { number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) }, { number( 5, 0 ), number( 6, 0 ), number( 7, 1 ) }, a.size() > 8 ? std::atoi( a[8].c_str() ) : ( sub == "mirror" ? 1 : -1 ) ) );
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
		return "invalid invocation: editor mesh [status|on|off|new|step <m>|material <path>|tint <r> <g> <b> [a]|block|box|room <x0> <y0> <z0> <x1> <y1> <z1>|move <id> <x> <y> <z>|paint <id> <face|all> [material]|color <id|all> <r> <g> <b> [a]|flip|duplicate|delete <id>|start [x y z]|list|element vertex|edge|face|object|select <id> vertex|edge|face [index ...]|extrude|nudge <x> <y> <z>|split [t]|merge|collapse|connect|dissolve|remove|loop|ring|grow|shrink|combine|push|inset|bevel|thicken [m]|bridge|slice [u] [v]|amount <m>|cut x|y|z|mirror x|y|z|clip|mirror <x> <y> <z> <nx> <ny> <nz> [keep]|polygon <y> <height> <x> <z> ...|walls open|closed <y> <height> <x> <z> ...|boolean union|subtract|intersect <id> <other id>|convert [uid]|texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>|lock on|off|brush [on|off|weight|radius|strength <value>]|dab <x> <y> <z> [weight]|blend <weight>]";
	}

	// a slash path as files nest it (transform/position, metadata/light/power), as `editor get` and `editor set` take it
	limen::stl::vector<limen::stl::string> pathOf( const limen::stl::string& text ) {
		limen::stl::vector<limen::stl::string> path;
		for ( auto& part : limen::string::split( text, "/" ) ) if ( !part.empty() ) path.emplace_back( part );
		return path;
	}
	ext::json::Value* memberAt( ext::json::Value& root, const limen::stl::vector<limen::stl::string>& path ) {
		ext::json::Value* at = &root;
		for ( const auto& key : path ) {
			if ( ext::json::isArray( *at ) ) { const size_t i = std::strtoul( key.c_str(), NULL, 10 ); if ( i >= at->size() ) return NULL; at = &(*at)[i]; }
			else if ( ext::json::isObject( *at ) && at->contains( key ) ) at = &(*at)[key];
			else return NULL;
		}
		return at;
	}
	// the same, creating missing object members (never array elements)
	ext::json::Value* makeAt( ext::json::Value& root, const limen::stl::vector<limen::stl::string>& path ) {
		ext::json::Value* at = &root;
		for ( const auto& key : path ) {
			if ( ext::json::isArray( *at ) ) { const size_t i = std::strtoul( key.c_str(), NULL, 10 ); if ( i >= at->size() ) return NULL; at = &(*at)[i]; }
			else if ( ext::json::isObject( *at ) || ext::json::isNull( *at ) ) at = &(*at)[key];
			else return NULL;
		}
		return at;
	}
	// the property a metadata path is or is inside (a list element, an object member): its name and how many path keys it spans, 0 if none
	std::pair<limen::stl::string, size_t> declaredOf( limen::Object& entity, const limen::stl::vector<limen::stl::string>& where ) {
		for ( size_t n = where.size(); n > 0; --n ) if ( auto name = ::dotted( { where.begin(), where.begin() + n } ); limen::property::find( entity, name ).binding ) return { name, n };
		return { "", 0 };
	}
	// sets a value at a path that is a property or inside one: the whole property is set, recorded for the change in progress and revert, and saved; "" or why not
	limen::stl::string setDeclared( limen::Object& entity, const limen::stl::string& name, size_t depth, const limen::stl::vector<limen::stl::string>& where, const ext::json::Value& value ) {
		ext::json::Value whole = value;
		if ( depth < where.size() ) {
			whole = limen::property::get( entity, name );
			auto* at = ::memberAt( whole, { where.begin() + depth, where.end() } );
			if ( !at ) at = ::makeAt( whole, { where.begin() + depth, where.end() } ); // a map property's new key, as a file would say it
			if ( !at ) return FMT_FORMAT( "{} has no {}", name, ::dotted( { where.begin() + depth, where.end() } ) );
			if ( at->is<int64_t>( true ) && value.is<double>( true ) ) *at = (int64_t) std::llround( value.as<double>( 0.0 ) ); else *at = value; // an integer stays an integer
		}
		limen::stl::vector<uint8_t> before;
		limen::property::pack( entity, name, before );
		const auto why = limen::property::set( entity, name, whole );
		if ( !why.empty() ) return why;
		::touchProperty( entity, name, before );
		::describe( entity, ::keyOf( entity ), name );
		return "";
	}
	// the layers under an entity's own, farthest first: a node's importer description and prefabs, then what its instance puts between them and its deltas
	// (an imported light's layer); else what its file imports
	limen::stl::vector<const limen::description::Description*> layersUnder( limen::Object& entity ) {
		limen::stl::vector<const limen::description::Description*> layers;
		const auto* origin = limen::description::originOf( entity );
		if ( !origin || !origin->description ) return layers;
		limen::Object* root = NULL; int32_t index = -1;
		const bool node = ::nodeOf( entity, root, index );
		auto chain = origin->description->chain(); // nearest first
		if ( !node && !chain.empty() ) chain.erase( chain.begin() ); // its own entry is what an edit writes; its imports are under it
		layers.assign( chain.rbegin(), chain.rend() );
		if ( !node ) return layers;
		const auto deltas = limen::graph::deltasOf( *root, index );
		const auto isDelta = [&]( const limen::description::Description* layer ) { return ( layer->flags & limen::description::Description::WHOLE ) || std::any_of( deltas.begin(), deltas.end(), [&]( const auto& delta ) { return delta.get() == layer; } ); };
		for ( const auto* over : origin->over ) if ( over && !isDelta( over ) ) layers.emplace_back( over );
		return layers;
	}
	// a table's struct as the layers under an entity's own set it over its defaults; none for a script's table, which no description holds
	struct InheritedTable {
		const limen::property::Table& table;
		const std::align_val_t align;
		void* at = NULL;
		InheritedTable( limen::Object& entity, const limen::property::Table& table ) : table( table ), align( std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) ) {
			if ( !table.construct ) return;
			at = ::operator new( table.size, align );
			table.construct( at );
			limen::description::load( ::layersUnder( entity ), table, at );
		}
		~InheritedTable() { if ( at ) { table.destroy( at ); ::operator delete( at, align ); } }
		InheritedTable( const InheritedTable& ) = delete;
		InheritedTable& operator=( const InheritedTable& ) = delete;
	};
	// a property's inherited value (its table default where nothing sets it), as codec bytes and JSON: what a reset sets; false for a script's.
	// `under`: its table already read, as an inspector reads each table once
	bool inheritedOf( limen::Object& entity, const limen::stl::string& name, limen::stl::vector<uint8_t>& out, ext::json::Value* json = NULL, const InheritedTable* under = NULL ) {
		const auto bound = limen::property::find( entity, name );
		if ( !bound.binding || !bound.property || !bound.binding->table->construct ) return false;
		std::optional<InheritedTable> own;
		if ( !under || &under->table != bound.binding->table ) under = &own.emplace( entity, *bound.binding->table );
		out.clear();
		limen::stl::writer w( out );
		bound.property->codec->pack( bound.property->in( under->at ), w );
		if ( json ) *json = limen::property::write( *bound.property, under->at );
		return true;
	}
	// resets a property to its inherited value in the change in progress; its key is removed from its delta or file on save, not set
	void resetTo( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const limen::stl::string& name ) {
		const auto key = ::keyOf( entity );
		const bool node = limen::graph::nodeOf( entity ) != NULL;
		limen::stl::vector<uint8_t> under, before;
		if ( ::inheritedOf( entity, name, under ) ) {
			::begin( entity );
			limen::property::pack( entity, name, before );
			if ( !limen::property::unpack( entity, name, under ).empty() ) return;
			::touchProperty( entity, name, before );
			::describe( entity, key, name );
		} else if ( const auto bound = limen::property::find( entity, name ); bound.binding ) ::setPath( entity, path, limen::property::fallback( *bound.binding->table, *bound.property ) ); // a script's: its default
		auto& edit = ::editsOf( key, &entity );
		if ( node ) {
			// its delta without the key, saved as it is
			auto delta = ::deltaCopy( key );
			if ( const auto* p = limen::description::path( name ) ) limen::description::erase( delta.values, p->hash );
			::setDelta( key, std::make_shared<const limen::description::Description>( std::move( delta ) ) );
		} else if ( !edit.resets( name ) ) edit.reset.emplace_back( name );
		// one that leaves its file nothing to take out is not unsaved
		if ( ::savesNothing( key, &entity, edit ) ) ::edits.erase( key );
	}
	ext::json::Value get( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			if ( path[1] == "position" ) return limen::vector::encode( transform.position );
			if ( path[1] == "scale" ) return limen::vector::encode( transform.scale );
			if ( path[1] == "orientation" ) return limen::vector::encode( transform.orientation );
			if ( path[1] == "rotation" ) return limen::vector::encode( limen::editor::eulerOf( transform.orientation ) * ( 180.0f / PI ) );
		}
		// a property, or a member of one, as the entity holds it
		if ( path.size() > 1 && path[0] == "metadata" ) {
			const limen::stl::vector<limen::stl::string> where( path.begin() + 1, path.end() );
			if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) {
				auto value = limen::property::get( entity, name );
				if ( depth == where.size() ) return value;
				const auto* at = ::memberAt( value, { where.begin() + depth, where.end() } );
				return at ? *at : ext::json::null();
			}
			// a group of properties (metadata/light, metadata/mover/sounds): each member, nested as a file writes them
			ext::json::Value group;
			for ( const auto& b : limen::property::of( entity ) ) for ( const auto& property : b.binding->table->properties ) {
				if ( property.path.size() <= where.size() || !std::equal( where.begin(), where.end(), property.path.begin() ) ) continue;
				if ( auto* at = ::makeAt( group, { property.path.begin() + where.size(), property.path.end() } ) ) *at = limen::property::write( property, b.object );
			}
			if ( !ext::json::isNull( group ) ) return group;
		}
		return ext::json::null(); // undeclared keys don't exist
	}
	bool assign( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const ext::json::Value& value );
	bool set( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const ext::json::Value& value ) {
		::begin( entity );
		const bool done = ::assign( entity, path, value );
		if ( done && path[0] == "transform" ) ::markMoving();
		::commit();
		return done;
	}
	// a transform part by its path's name (rotation in degrees); false for none
	bool setPart( pod::Transform<>& transform, const limen::stl::string& part, const ext::json::Value& value ) {
		if ( part == "position" ) transform.position = limen::vector::decode( value, transform.position );
		else if ( part == "scale" ) transform.scale = limen::vector::decode( value, transform.scale );
		else if ( part == "orientation" ) transform.orientation = limen::vector::decode( value, transform.orientation );
		else if ( part == "rotation" ) transform.orientation = limen::editor::orientationOf( limen::vector::decode( value, pod::Vector3f{} ) * ( PI / 180.0f ) );
		else return false;
		return true;
	}
	// within the change in progress
	bool assign( limen::Object& entity, const limen::stl::vector<limen::stl::string>& path, const ext::json::Value& value ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			// a mapped object's place is its map's: written into it as a handle drag's is, a change of the map's
			if ( ::mappedId( entity ) ) {
				::open = false;
				::mapper.before = ::bytesOf( ::mapper.geom );
				if ( !::setPart( transform, path[1], value ) ) return false;
				::commitMapMove( entity );
				return true;
			}
			const auto key = ::keyOf( entity );
			const bool first = !::edits.count( key );
			const auto before = transform;
			if ( !::setPart( transform, path[1], value ) ) return false;
			auto& edit = ::editsOf( key, &entity );
			if ( first ) edit.transform = before;
			edit.moved = true;
			::describeTransform( entity, key, edit );
			return true;
		}
		if ( path.size() < 2 || path[0] != "metadata" ) return false;
		const limen::stl::vector<limen::stl::string> where( path.begin() + 1, path.end() );
		// a behavior's property, or a member of one; its change handler rebuilds what depends on it
		if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) return ::setDeclared( entity, name, depth, where, value ).empty();
		return false; // undeclared keys don't exist
	}

	void describe( limen::Object& entity, const Key& key, const limen::stl::string& name ) {
		if ( key.id.empty() || !limen::graph::nodeOf( entity ) ) return; // only nodes with an ID keep a delta
		if ( !limen::property::find( entity, name ).property ) return;
		auto delta = ::deltaCopy( key );
		::putProperties( delta, entity, { name } ); // a script's into its unclaimed keys
		::setDelta( key, std::make_shared<const limen::description::Description>( std::move( delta ) ) );
	}
	// the delta's transform as loaded, with the position and any changed turn or scale; an offset delta is made absolute
	void describeTransform( limen::Object& entity, const Key& key, const Edits& edit ) {
		using Description = limen::description::Description;
		if ( key.id.empty() || !limen::graph::nodeOf( entity ) || !entity.hasComponent<pod::Transform<>>() ) return; // only nodes with an ID keep a delta
		const auto& transform = entity.getComponent<pod::Transform<>>();
		auto delta = ::deltaCopy( key );
		uint8_t sets = edit.delta ? edit.delta->transformSet : 0;
		delta.transform = edit.delta ? edit.delta->transform : pod::Transform<>{};
		delta.anchor = edit.delta ? edit.delta->anchor : limen::stl::string();
		const bool outright = sets & Description::OFFSET;
		sets &= ~Description::OFFSET;
		delta.transform.position = transform.position;
		sets |= Description::POSITION;
		if ( outright || transform.orientation != edit.transform.orientation ) { delta.transform.orientation = transform.orientation; sets |= Description::ORIENTATION; }
		if ( outright || transform.scale != edit.transform.scale ) { delta.transform.scale = transform.scale; sets |= Description::SCALE; }
		delta.transformSet = sets;
		::setDelta( key, std::make_shared<const Description>( std::move( delta ) ) );
	}
	Target targetOf( const Key& key, limen::Object* entity ) {
		Target target;
		if ( key.id.empty() ) { target.why = "it has no ID (made by the game or a script: changed here, not saved)"; return target; }
		const auto place = ::placeOf( key );
		if ( !place.isNode() ) {
			// a file entity: its entry; else its own file
			if ( ::entryOf( key.id, target.file, target.at ) ) return target;
			const auto own = entity ? ::sourceOf( *entity ) : limen::stl::string();
			target.file = own.empty() ? key.id : own;
			return target;
		}
		target.name = place.root ? limen::graph::nameOf( limen::graph::modelOf( *place.root ), place.index ) : place.nodes.back();
		// where its topmost root is written: a file entity, or a whole file (its own, whatever its ID: a file under a node is file@node)
		const auto top = limen::description::idOf( *place.top );
		if ( top.empty() ) { target.why = "its graph has no file"; return target; }
		if ( !::entryOf( top, target.file, target.at ) ) target.file = ::sourceOf( *place.top );
		target.nodes = place.nodes;
		return target;
	}
	// struct tables' properties go in as codec bytes; a script's, which only `pending` can hold, as JSON
	void putProperties( limen::description::Description& into, limen::Object& entity, const limen::stl::vector<limen::stl::string>& names, bool include ) {
		ext::json::Value pending;
		bool scripts = false;
		for ( const auto& name : names ) {
			const auto bound = limen::property::find( entity, name );
			if ( const auto* path = limen::description::path( name ) ) {
				if ( !include ) limen::description::erase( into.values, path->hash );
				else if ( bound.property ) limen::description::put( into.values, *path, bound.property->in( bound.object ) );
				continue;
			}
			if ( !bound.property ) continue;
			if ( !scripts ) {
				scripts = true;
				limen::stl::reader r( into.pending.data(), into.pending.size() );
				if ( !into.pending.empty() ) limen::property::bytes::get( r, pending );
				if ( !ext::json::isObject( pending ) ) pending = ext::json::object();
			}
			if ( !include ) { limen::property::erase( pending, bound.property->name ); continue; }
			ext::json::Value* at = &pending;
			for ( const auto& key : bound.property->path ) { if ( !ext::json::isObject( *at ) ) *at = ext::json::object(); at = &(*at)[key]; }
			*at = limen::property::write( *bound.property, bound.object );
		}
		if ( !scripts ) return;
		into.pending.clear();
		if ( pending.empty() ) return;
		limen::stl::writer w( into.pending );
		limen::property::bytes::put( w, pending );
	}
	// an entity's edits into the description it is written in: each changed transform part (all of them, made absolute, over an offset), each set property, each reset removed
	void writeEdits( limen::description::Description& into, limen::Object& entity, const Edits& edit ) {
		using Description = limen::description::Description;
		if ( edit.moved && entity.hasComponent<pod::Transform<>>() ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			const bool moved = transform.position != edit.transform.position, turned = transform.orientation != edit.transform.orientation, sized = transform.scale != edit.transform.scale;
			const bool outright = ( moved || turned || sized ) && ( into.transformSet & Description::OFFSET );
			if ( outright ) into.transformSet &= (uint8_t) ~Description::OFFSET;
			if ( outright || moved ) { into.transform.position = transform.position; into.transformSet |= Description::POSITION; }
			if ( outright || turned ) { into.transform.orientation = transform.orientation; into.transformSet |= Description::ORIENTATION; }
			if ( outright || sized ) { into.transform.scale = transform.scale; into.transformSet |= Description::SCALE; }
		}
		::putProperties( into, entity, edit.sets() );
		::putProperties( into, entity, edit.reset, false );
	}
	// the difference between a node's delta at its first edit and now, into its file's delta: changed or removed values, changed transform parts (all of them over
	// an offset), flags, and child deltas
	void writeDelta( limen::description::Description& into, const limen::description::Description* first, const limen::description::Description* current ) {
		using Description = limen::description::Description;
		static const Description none;
		const auto& a = first ? *first : none;
		const auto& b = current ? *current : none;
		limen::description::Value other;
		for ( const auto& value : limen::description::valuesOf( b.values ) ) {
			if ( limen::description::find( a.values, value.hash, other ) && other.mask == value.mask && other.size == value.size && std::equal( value.data, value.data + value.size, other.data ) ) continue;
			limen::description::put( into.values, value );
		}
		for ( const auto& value : limen::description::valuesOf( a.values ) ) if ( !limen::description::find( b.values, value.hash, other ) ) limen::description::erase( into.values, value.hash );
		// scripts' keys, by key: changed and added ones set, removed ones erased
		if ( a.pending != b.pending ) {
			const auto keysOf = []( const limen::stl::vector<uint8_t>& bytes ) { ext::json::Value keys; if ( !bytes.empty() ) { limen::stl::reader r( bytes.data(), bytes.size() ); limen::property::bytes::get( r, keys ); } return ext::json::isObject( keys ) ? keys : ext::json::Value( ext::json::object() ); };
			const auto before = keysOf( a.pending ), after = keysOf( b.pending );
			auto keys = keysOf( into.pending );
			ext::json::forEach( after, [&]( const limen::stl::string& key, const ext::json::Value& value ) { if ( !before.contains( key ) || before[key] != value ) keys[key] = value; } );
			ext::json::forEach( before, [&]( const limen::stl::string& key, const ext::json::Value& ) { if ( !after.contains( key ) && keys.contains( key ) ) ( (ext::json::base_value&) keys ).erase( key ); } );
			into.pending.clear();
			if ( !keys.empty() ) { limen::stl::writer w( into.pending ); limen::property::bytes::put( w, keys ); }
		}
		constexpr uint8_t PARTS = Description::POSITION | Description::ORIENTATION | Description::SCALE, FLAGS = Description::REFERENCE | Description::OFFSET | Description::REORIENT;
		const uint8_t both = a.transformSet & b.transformSet;
		uint8_t parts = ( a.transformSet ^ b.transformSet ) & PARTS;
		if ( ( both & Description::POSITION ) && a.transform.position != b.transform.position ) parts |= Description::POSITION;
		if ( ( both & Description::ORIENTATION ) && a.transform.orientation != b.transform.orientation ) parts |= Description::ORIENTATION;
		if ( ( both & Description::SCALE ) && a.transform.scale != b.transform.scale ) parts |= Description::SCALE;
		const bool flags = ( a.transformSet & FLAGS ) != ( b.transformSet & FLAGS );
		if ( parts && ( into.transformSet & Description::OFFSET ) && !( b.transformSet & Description::OFFSET ) ) parts |= b.transformSet & PARTS; // the file's offset becomes absolute
		if ( parts || flags ) into.transformSet = (uint8_t) ( ( into.transformSet & ~FLAGS ) | ( b.transformSet & FLAGS ) );
		if ( parts & Description::POSITION ) into.transform.position = b.transform.position;
		if ( parts & Description::ORIENTATION ) into.transform.orientation = b.transform.orientation;
		if ( parts & Description::SCALE ) into.transform.scale = b.transform.scale;
		into.transformSet = (uint8_t) ( ( into.transformSet & ~parts ) | ( b.transformSet & parts ) );
		if ( a.anchor != b.anchor ) into.anchor = b.anchor;
		if ( a.name != b.name ) into.name = b.name;
		for ( const uint8_t bits : { (uint8_t) ( Description::IGNORE_SET | Description::IGNORE ), (uint8_t) ( Description::STATIC_SET | Description::STATIC ) } ) if ( ( a.flags & bits ) != ( b.flags & bits ) ) into.flags = (uint8_t) ( ( into.flags & ~bits ) | ( b.flags & bits ) );
		const auto byId = []( const Description& x, const Description& y ) { return x.id < y.id; };
		for ( const auto& delta : b.deltas ) {
			const auto* before = a.delta( delta.id );
			if ( before && ::deltaBytesOf( *before ) == ::deltaBytesOf( delta ) ) continue;
			auto it = std::find_if( into.deltas.begin(), into.deltas.end(), [&]( const Description& d ) { return d.id == delta.id; } );
			if ( it == into.deltas.end() ) { Description entry; entry.id = delta.id; it = into.deltas.insert( std::upper_bound( into.deltas.begin(), into.deltas.end(), entry, byId ), std::move( entry ) ); }
			::writeDelta( *it, before, &delta );
		}
		for ( const auto& delta : a.deltas ) if ( !b.delta( delta.id ) ) std::erase_if( into.deltas, [&]( const Description& d ) { return d.id == delta.id; } );
	}
	bool isEmpty( const limen::description::Description& d ) {
		return d.name.empty() && d.type.empty() && d.source.empty() && !d.parent.valid() && d.prefabs.empty() && d.behaviors.empty() && d.values.empty() && !d.transformSet && d.anchor.empty() && !d.flags
			&& d.assets.empty() && d.children.empty() && d.deltas.empty() && d.entities.empty() && d.pending.empty() && !d.nextId;
	}
	// removes empty entries on the path to a target, bottom up, such as one emptied by a reset; never the file's top-level entity
	void pruneEmpty( limen::description::Description& d, const Target& t, size_t n = 0 ) {
		if ( n >= t.at.size() + t.nodes.size() ) return;
		const bool entity = n < t.at.size();
		auto& list = entity ? d.entities : d.deltas;
		const auto key = limen::description::Id::of( entity ? t.at[n] : t.nodes[n - t.at.size()] );
		const auto it = std::find_if( list.begin(), list.end(), [&]( const limen::description::Description& e ) { return e.id == key; } );
		if ( it == list.end() ) return;
		::pruneEmpty( *it, t, n + 1 );
		if ( !( entity && n == 0 ) && ::isEmpty( *it ) ) list.erase( it );
	}
	// each edited node under a root (nested ones too): its delta's difference from as loaded, into the description's node deltas by node ID
	void putNodeEdits( limen::description::Description& into, limen::Object& root ) {
		for ( const auto& [ key, edit ] : ::edits ) {
			if ( key.id.empty() ) continue;
			const auto place = ::placeOf( key );
			if ( place.top != &root ) continue;
			Target t;
			t.nodes = place.nodes;
			auto* entry = ::entryIn( into, t, true );
			if ( !entry ) continue;
			const auto now = ::deltaOf( place );
			::writeDelta( *entry, edit.delta.get(), now.get() );
			::pruneEmpty( into, t );
		}
	}
	// lays out toJson's output like the file's parsed `text`, relative to `folder`: imports and assets in the text's order and spelling, system keys in a `system`
	// block unless the text has them at its root, an axis-angle turn where the text uses one, new paths as ./x under the folder; recurses into entities and node deltas
	// false when the metadata is a separate file, which can't be patched
	bool shapeLike( ext::json::Value& json, const ext::json::Value& text, const limen::stl::string& folder ) {
		static const ext::json::Value none;
		const auto member = []( const ext::json::Value& j, const char* key ) -> const ext::json::Value& { return ext::json::isObject( j ) && j.contains( key ) ? j[key] : none; };
		const auto without = []( ext::json::Value& j, const char* key ) { if ( ext::json::isObject( j ) && j.contains( key ) ) ( (ext::json::base_value&) j ).erase( key ); };
		if ( !ext::json::isObject( json ) ) return true;
		if ( member( text, "metadata" ).is<limen::stl::string>() ) return false;
		const auto from = [&]( const limen::stl::string& uri ) { return !folder.empty() && uri.size() > folder.size() && uri.starts_with( folder ) ? "./" + uri.substr( folder.size() ) : uri; };
		// imports, resolved as the loader does: a pack by its root
		{
			const auto imported = [&]( const ext::json::Value& name ) {
				auto uri = limen::io::resolveURI( name.as<limen::stl::string>( "" ), folder );
				if ( limen::string::lowercase( limen::io::extension( uri, -1 ) ) == "pack" ) if ( const auto root = limen::pack::rootOf( uri ); !root.empty() ) uri = root;
				return uri;
			};
			limen::stl::vector<limen::stl::string> textImports, jsonImports;
			for ( const char* key : { "import", "include" } ) if ( member( text, key ).is<limen::stl::string>() ) textImports.emplace_back( imported( text[key] ) );
			for ( const char* key : { "imports", "includes" } ) ext::json::forEach( member( text, key ), [&]( const ext::json::Value& name ) { if ( name.is<limen::stl::string>() ) textImports.emplace_back( imported( name ) ); } );
			ext::json::forEach( member( json, "imports" ), [&]( const ext::json::Value& name ) { jsonImports.emplace_back( name.as<limen::stl::string>( "" ) ); } );
			if ( jsonImports == textImports ) {
				without( json, "imports" );
				for ( const char* key : { "import", "include", "imports", "includes" } ) if ( !ext::json::isNull( member( text, key ) ) ) json[key] = text[key];
			} else if ( json.contains( "imports" ) ) ext::json::forEach( json["imports"], [&]( ext::json::Value& name ) { name = from( name.as<limen::stl::string>( "" ) ); } );
		}
		// assets: those the text has keep its spelling and place; new ones follow their predecessor
		if ( ext::json::isArray( member( json, "assets" ) ) ) {
			const auto mine = json["assets"];
			limen::stl::vector<ext::json::Value> items( mine.size() );
			limen::stl::vector<int64_t> where( mine.size(), -1 );
			int64_t index = 0;
			ext::json::forEach( member( text, "assets" ), [&]( const ext::json::Value& item ) {
				const auto& name = ext::json::isObject( item ) ? member( item, "filename" ) : item;
				const int64_t at = index++;
				if ( !name.is<limen::stl::string>() ) return;
				const auto uri = limen::io::resolveURI( name.as<limen::stl::string>(), folder );
				for ( size_t i = 0; i < mine.size(); ++i ) {
					if ( where[i] >= 0 || member( mine[i], "filename" ).as<limen::stl::string>( "" ) != uri ) continue;
					auto entry = mine[i];
					entry["filename"] = name;
					const bool alone = !ext::json::isObject( item ) && entry.size() == 1;
					items[i] = alone || limen::editor::dump( entry ) == limen::editor::dump( item ) ? item : entry;
					where[i] = at;
					break;
				}
			});
			limen::stl::vector<std::tuple<int64_t, int, size_t>> order; // text index or predecessor's, then new-after-old, then own index
			int64_t after = -1;
			for ( size_t i = 0; i < mine.size(); ++i ) {
				if ( where[i] >= 0 ) { order.emplace_back( after = where[i], 0, i ); continue; }
				items[i] = mine[i];
				items[i]["filename"] = from( member( mine[i], "filename" ).as<limen::stl::string>( "" ) );
				order.emplace_back( after, 1, i );
			}
			std::sort( order.begin(), order.end() );
			ext::json::Value out = ext::json::array();
			for ( const auto& [ at, added, i ] : order ) out.emplace_back( items[i] );
			json["assets"] = out;
		}
		// system keys
		limen::stl::vector<limen::stl::string> system;
		ext::json::forEach( std::as_const( json ), [&]( const limen::stl::string& key, const ext::json::Value& ) {
			if ( !limen::description::isField( key ) && ext::json::isNull( member( text, key.c_str() ) ) ) system.emplace_back( key );
		});
		for ( const auto& key : system ) { json["system"][key] = json[key]; without( json, key.c_str() ); }
		// axis-angle rotation
		if ( ext::json::isObject( member( member( text, "transform" ), "rotation" ) ) && !ext::json::isNull( member( member( json, "transform" ), "orientation" ) ) ) {
			auto& transform = json["transform"];
			const auto q = limen::vector::decode( transform["orientation"], pod::Quaternion<>{} );
			const float angle = 2.0f * std::acos( std::clamp( (float) q.w, -1.0f, 1.0f ) );
			const float s = std::sqrt( std::max( 0.0f, 1.0f - (float) ( q.w * q.w ) ) );
			ext::json::Value rotation;
			rotation["axis"] = limen::vector::encode( s > 1.0e-5f ? pod::Vector3f{ q.x / s, q.y / s, q.z / s } : pod::Vector3f{ 0, 1, 0 } );
			rotation["angle"] = angle;
			transform["rotation"] = rotation;
			without( transform, "orientation" );
		}
		bool ok = true;
		if ( ext::json::isObject( member( json, "entities" ) ) ) ext::json::forEach( json["entities"], [&]( const limen::stl::string& key, ext::json::Value& entity ) { ok = ::shapeLike( entity, member( member( text, "entities" ), key.c_str() ), folder ) && ok; } );
		const auto& nodes = member( member( member( text, "metadata" ), "graph" ), "nodes" );
		if ( ext::json::isObject( member( member( member( json, "metadata" ), "graph" ), "nodes" ) ) ) ext::json::forEach( json["metadata"]["graph"]["nodes"], [&]( const limen::stl::string& key, ext::json::Value& node ) { ok = ::shapeLike( node, member( nodes, key.c_str() ), folder ) && ok; } );
		return ok;
	}
	// the pack the scene was loaded from, which saves write into; "" if none
	limen::stl::string packOf() {
		auto& scene = limen::scene::current();
		return scene.hasComponent<limen::SceneBehavior::State>() ? scene.getComponent<limen::SceneBehavior::State>().mount.pack : limen::stl::string();
	}
	// a file's path inside the scene's pack, read as the pack, as the scene's folder it holds the files of, or as data/ lays out what else it holds (another
	// scene's files it reads); "" if outside it
	limen::stl::string inPack( const limen::stl::string& file ) {
		auto& scene = limen::scene::current();
		if ( !scene.hasComponent<limen::SceneBehavior::State>() ) return "";
		const auto& mount = scene.getComponent<limen::SceneBehavior::State>().mount;
		if ( mount.pack.empty() ) return "";
		if ( file.starts_with( mount.pack + "/" ) ) return file.substr( mount.pack.size() + 1 );
		if ( !mount.folder.empty() && file.starts_with( mount.folder ) ) return file.substr( mount.folder.size() );
		const auto layout = limen::vfs::layoutOf( file );
		const auto reader = layout.empty() ? NULL : limen::pack::containerOf( mount.pack );
		return reader && reader->find( layout ) ? layout : limen::stl::string();
	}
	// what a save writes: the scene's pack, when it is read from one (its home for edits: no file outside it), else a file on disk
	bool writable( const limen::stl::string& file ) { return !::inPack( file ).empty() || ( ::packOf().empty() && limen::vfs::isPhysical( file ) ); }
	// one file in a save: its description before and after, its JSON text, and what counts as saved once it is written: edit keys, added and removed IDs, report lines
	struct FileWrite {
		limen::description::Description before, after;
		limen::stl::string text;
		bool created = false, changed = false;
		limen::stl::vector<Key> keys;
		limen::stl::vector<limen::stl::string> added, removed, lines;
	};
	// a file as a save would write it: its text (the map's bytes), and a description's struct
	struct Unsaved { limen::stl::string text; std::shared_ptr<const limen::description::Description> description; };
	// writes the changes into their files: each file's cached description is copied and edited typed (properties, node deltas, added and removed entries, ignore
	// flags), then written as bytes or, for JSON, patched into its text so comments and layout survive; returns a report, including what couldn't be saved
	// with `into`, nothing is written or marked saved; the would-be files go there instead, for exporting the scene
	limen::stl::string save( limen::stl::unordered_map<limen::stl::string, Unsaved>* into = NULL ) {
		using Description = limen::description::Description;
		limen::stl::unordered_map<limen::stl::string, FileWrite> files;
		limen::stl::vector<limen::stl::string> report;
		limen::stl::vector<Key> saved;
		struct Redirect { size_t uid; limen::stl::string from, to; };
		limen::stl::vector<Redirect> redirected; // template entities whose edits went into a scene-own file: made from that file
		auto& scene = limen::scene::current();
		// NULL when it can't be written or isn't a description
		const auto fileOf = [&]( const limen::stl::string& file ) -> FileWrite* {
			if ( const auto it = files.find( file ); it != files.end() ) return &it->second;
			const auto* now = ::writable( file ) ? limen::description::load( file ) : NULL;
			if ( !now ) return NULL;
			auto& w = files[file];
			w.before = *now;
			w.after = *now;
			return &w;
		};
		const auto whyNot = []( const Target& t ) { return t.file.empty() ? ( t.why.empty() ? limen::stl::string( "nothing lists it" ) : t.why ) : t.file + ( ::writable( t.file ) ? " is not a description" : " can't be written" ); };
		// adds by ID: a new file entity gets an entry from its description at its current place (edits are written over it below) and bumps the file's next ID;
		// one removed after a save and put back loses its ignore flag, with entries left empty pruned; a child file is listed again
		for ( const auto& [ id, r ] : ::added ) {
			const auto& t = r.target;
			auto* entity = r.node ? NULL : ::entityOf( { id } );
			const auto name = r.node ? t.name : entity ? entity->name() : r.description ? id : r.child.file;
			const bool own = r.description && !r.node && t.at.size() == 1;
			auto* w = t.file.empty() ? NULL : fileOf( t.file );
			if ( !w ) { report.emplace_back( FMT_FORMAT( "{}: {} not saved, {}", name, own ? "its add" : "putting it back", whyNot( t ) ) ); continue; }
			const bool entry = own && !::entryIn( w->after, t, false );
			if ( entry ) {
				auto description = *r.description;
				description.id = limen::description::Id::of( t.at.front() );
				if ( entity && entity->hasComponent<pod::Transform<>>() ) {
					const auto& transform = entity->getComponent<pod::Transform<>>();
					description.transform.position = transform.position;
					description.transform.orientation = transform.orientation;
					description.transform.scale = transform.scale;
					description.transformSet = (uint8_t) ( ( description.transformSet & ~Description::OFFSET ) | Description::POSITION | Description::ORIENTATION | Description::SCALE );
				}
				auto& entities = w->after.entities;
				entities.insert( std::upper_bound( entities.begin(), entities.end(), description, []( const Description& a, const Description& b ) { return a.id < b.id; } ), std::move( description ) );
				w->after.nextId = std::max( w->after.nextId, ::highestIdIn( t.file ) + 1 );
			} else if ( r.node || r.description ) {
				if ( auto* left = ::entryIn( w->after, t, false ) ) { left->flags &= (uint8_t) ~( Description::IGNORE_SET | Description::IGNORE ); ::pruneEmpty( w->after, t ); }
			} else if ( std::none_of( w->after.children.begin(), w->after.children.end(), [&]( const limen::description::Child& c ) { return c.file == r.child.file; } ) ) w->after.children.emplace_back( r.child );
			w->added.emplace_back( id );
			w->lines.emplace_back( entry ? FMT_FORMAT( "added {} to {} as {}", name, t.file, t.at.front() ) : FMT_FORMAT( "put {} back in {}", name, t.file ) );
		}
		// removals by ID, after the adds (a node taken out of an entity added since): a file's own entity loses its entry, a child file its listing; a graph
		// node or prefab entity gets the ignore flag
		limen::stl::vector<limen::stl::string> unlisted; // child files no listing has: removed here with nowhere to write it
		for ( const auto& [ id, r ] : ::removed ) {
			const auto& t = r.target;
			const auto name = r.node ? t.name : r.description ? id : r.child.file;
			auto* w = t.file.empty() ? NULL : fileOf( t.file );
			bool ok = w != NULL;
			if ( ok && !r.node && !r.description ) ok = std::erase_if( w->after.children, [&]( const limen::description::Child& c ) { return c.file == r.child.file; } ) > 0;
			else if ( ok && !r.node && t.at.size() == 1 ) ok = std::erase_if( w->after.entities, [&]( const Description& e ) { return e.id == limen::description::Id::of( t.at.front() ); } ) > 0;
			else if ( ok ) { auto* entry = ::entryIn( w->after, t, true ); ok = entry != NULL; if ( entry ) entry->flags |= Description::IGNORE_SET | Description::IGNORE; }
			if ( !ok ) {
				report.emplace_back( FMT_FORMAT( "{}: its taking out not saved, {}", name, w ? t.file + " does not say it" : whyNot( t ) ) );
				if ( !r.node && !r.description ) unlisted.emplace_back( id );
				continue;
			}
			w->removed.emplace_back( id );
			w->lines.emplace_back( FMT_FORMAT( "took {} out of {}", name, t.file ) );
		}
		// the scene's own files are those in its folder
		const auto sceneFile = scene.hasComponent<limen::ObjectBehavior::State>() ? scene.getComponent<limen::ObjectBehavior::State>().system.filename : limen::stl::string( "" );
		const auto sceneFolder = ::directoryOf( sceneFile );
		const auto inScene = [&]( const limen::stl::string& file ) {
			if ( sceneFolder.empty() ) return true; // nowhere else to put it
			return limen::io::normalize( limen::vfs::resolveBase( file ) ).starts_with( limen::io::normalize( limen::vfs::resolveBase( sceneFolder ) ) );
		};
		for ( auto& [ key, edit ] : ::edits ) {
			// a node saves from its delta, whether its region is loaded or not
			const auto place = ::placeOf( key );
			auto* entity = place.isNode() ? NULL : place.entity;
			if ( !place.isNode() && !entity ) { saved.emplace_back( key ); continue; } // gone
			auto target = ::targetOf( key, entity );
			const auto name = entity ? entity->name() : target.name;
			if ( target.file.empty() ) { report.emplace_back( FMT_FORMAT( "{}: not saved, {}", name, target.why ) ); continue; }
			// a shared template (entities/player.json): its edits go into a scene-local file that imports it, under its name unless that is taken, and the
			// scene lists that instead; the world spawns the scene's own player.json
			if ( entity && !inScene( target.file ) ) {
				const auto from = target.file;
				const auto importsIt = [&]( const limen::stl::string& file ) {
					const auto* d = limen::description::load( file );
					return d && std::any_of( d->prefabs.begin(), d->prefabs.end(), [&]( const limen::description::Description* prefab ) { return prefab && prefab->source == from; } );
				};
				// only when the scene can substitute it: listed by a scene file, or the player; a script or graph spawns from the template again regardless
				limen::description::Child listedAs;
				const auto listing = ::listingOf( *entity, &listedAs );
				const bool player = (limen::Entity*) entity == &scene.getPlayer();
				if ( !player && ( listing.empty() || !inScene( listing ) ) ) {
					report.emplace_back( FMT_FORMAT( "{}: not saved, it is made from {} by {}", entity->name(), from, listing.empty() ? limen::stl::string( "a script or a graph" ) : listing + " (not the scene's)" ) );
					continue;
				}
				limen::stl::string own = sceneFolder + limen::io::filename( from );
				if ( !files.count( own ) && limen::vfs::exists( own ) && !importsIt( own ) ) own = ::unusedFile( sceneFolder, ::stemOf( from ) );
				if ( own.empty() ) { report.emplace_back( FMT_FORMAT( "{}: not saved, no name for it in {}", entity->name(), sceneFolder ) ); continue; }
				if ( !files.count( own ) && !limen::vfs::exists( own ) ) {
					// a new file importing the template
					auto& ownFile = files[own];
					ext::json::Value quoted, json; quoted = from;
					ownFile.text = "{\n\t\"import\": " + limen::editor::dump( quoted ) + "\n}\n";
					ownFile.created = true;
					ownFile.before = limen::description::fromJson( ext::json::decode( json, ownFile.text ), own );
					ownFile.after = ownFile.before;
					ownFile.lines.emplace_back( FMT_FORMAT( "made {}, {} with what was changed of it", own, from ) );
				}
				// the listing swaps the template for it
				if ( auto* lister = !listing.empty() && inScene( listing ) ? fileOf( listing ) : NULL ) {
					auto& children = lister->after.children;
					if ( const auto it = std::find_if( children.begin(), children.end(), [&]( const limen::description::Child& c ) { return c.file == from; } ); it != children.end() ) {
						it->file = own;
						lister->lines.emplace_back( FMT_FORMAT( "{} lists {} instead of {}", listing, own, from ) );
					}
				}
				if ( !into ) redirected.push_back( { entity->uid(), key.id, own } ); // made from it once written
				target.file = own;
				target.at.clear();
			}
			auto* w = fileOf( target.file );
			if ( !w ) { report.emplace_back( FMT_FORMAT( "{}: not saved, {}", name, whyNot( target ) ) ); continue; }
			auto* entry = ::entryIn( w->after, target, true );
			if ( !entry ) { report.emplace_back( FMT_FORMAT( "{}: not saved, {} does not say it", name, target.file ) ); continue; }
			if ( entity ) ::writeEdits( *entry, *entity, edit );
			else { const auto now = ::deltaOf( key ); ::writeDelta( *entry, edit.delta.get(), now.get() ); ::pruneEmpty( w->after, target ); } // a node, from its delta, loaded or not
			w->keys.emplace_back( key );
		}
		// unchanged files are skipped; JSON text is patched with the JSON diff, laid out like the file; a native description is written as bytes
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> wrong; // file -> why it is not written
		for ( auto& [ file, w ] : files ) {
			w.changed = w.created || limen::description::toStream( w.after ) != limen::description::toStream( w.before );
			if ( !w.changed || limen::vfs::format( file ) == "native" ) continue;
			if ( !w.created ) {
				limen::stl::vector<uint8_t> bytes;
				if ( !limen::vfs::read( file, bytes ) ) { wrong[file] = "it cannot be read"; continue; }
				w.text.assign( bytes.begin(), bytes.end() );
			}
			ext::json::Value text;
			ext::json::decode( text, w.text );
			const auto folder = limen::io::directory( file );
			auto before = limen::description::toJson( w.before ), after = limen::description::toJson( w.after );
			if ( !::shapeLike( before, text, folder ) || !::shapeLike( after, text, folder ) ) wrong[file] = "its metadata is a file of its own";
			else if ( !limen::editor::patchChanges( w.text, before, after ) ) wrong[file] = "it is not what was expected";
		}
		for ( const auto& [ file, w ] : files ) {
			if ( const auto it = wrong.find( file ); it != wrong.end() ) report.emplace_back( FMT_FORMAT( "{}: not saved, {}", file, it->second ) );
			else report.insert( report.end(), w.lines.begin(), w.lines.end() );
		}
		// the mapper's map as bytes, while the map is in the scene; a map file written by an undone add is deleted
		const bool mapped = ::findMap() != NULL;
		const bool mapping = mapped && ::mapper.unsaved && !::mapper.file.empty();
		limen::stl::vector<const Change*> unmapped;
		if ( !mapped ) for ( const auto& change : ::redos ) if ( change.kind == Change::ADDED && !change.mapBytes.file.empty() && limen::vfs::exists( change.mapBytes.file ) ) unmapped.emplace_back( &change );
		limen::stl::vector<uint8_t> map;
		if ( mapping ) {
			map = ::bytesOf( ::mapper.geom );
			if ( !::writable( ::mapper.file ) ) report.emplace_back( FMT_FORMAT( "{}: not saved, it can't be written", ::mapper.file ) );
		}
		const bool mapWrites = mapping && ::writable( ::mapper.file );
		if ( into ) {
			for ( const auto& [ file, w ] : files ) if ( w.changed && !wrong.count( file ) ) ( *into )[file] = { limen::vfs::format( file ) == "native" ? limen::editor::dump( limen::description::toJson( w.after ) ) : w.text, std::make_shared<const limen::description::Description>( w.after ) };
			if ( mapWrites ) ( *into )[::mapper.file] = { limen::stl::string( map.begin(), map.end() ), NULL };
			limen::stl::string out;
			for ( auto& line : report ) out += ( out.empty() ? "" : "\n" ) + line;
			return out;
		}
		const auto pack = ::packOf();
		bool mapSaved = false;
		limen::stl::unordered_map<limen::stl::string, limen::pack::Put> packed; // by path in the scene's pack; descriptions as bytes
		limen::stl::unordered_set<limen::stl::string> done, inPacked; // files written or already current; the subset in the pack
		const auto write = [&]( const limen::stl::string& file, limen::stl::vector<uint8_t>&& bytes, limen::pack::Format format ) {
			if ( const auto in = ::inPack( file ); !in.empty() ) { packed[in] = { std::move( bytes ), format == limen::pack::Format::NATIVE ? format : limen::pack::nameOf( in ).format }; inPacked.insert( file ); return false; }
			if ( limen::vfs::write( file, bytes.data(), bytes.size() ) != bytes.size() ) { report.emplace_back( FMT_FORMAT( "{} could not be written", file ) ); return false; }
			report.emplace_back( FMT_FORMAT( "wrote {}", file ) );
			return true;
		};
		for ( auto& [ file, w ] : files ) {
			if ( wrong.count( file ) ) continue;
			const bool native = limen::vfs::format( file ) == "native";
			if ( !w.changed || write( file, native ? limen::description::toStream( w.after ) : limen::stl::vector<uint8_t>( w.text.begin(), w.text.end() ), native ? limen::pack::Format::NATIVE : limen::pack::Format::JSON ) ) done.insert( file );
		}
		if ( mapWrites ) mapSaved = write( ::mapper.file, limen::stl::vector<uint8_t>( map ), limen::pack::Format::JSON );
		if ( !packed.empty() ) {
			if ( !limen::pack::update( pack, packed ) ) report.emplace_back( FMT_FORMAT( "{} could not be written", pack ) );
			else {
				for ( auto& [ file, put ] : packed ) report.emplace_back( FMT_FORMAT( "wrote {} into {}", file, pack ) );
				done.insert( inPacked.begin(), inPacked.end() );
				mapSaved = mapSaved || ( mapWrites && !::inPack( ::mapper.file ).empty() );
			}
		}
		if ( mapSaved ) { ::mapper.saved = std::move( map ); ::mapper.unsaved = false; limen::geom::hold( ::mapper.file, NULL ); } // the file is current now
		for ( const auto* change : unmapped ) {
			if ( !limen::vfs::remove( change->mapBytes.file ) ) { report.emplace_back( FMT_FORMAT( "{} could not be taken off", change->mapBytes.file ) ); continue; }
			report.emplace_back( FMT_FORMAT( "took off {}", change->mapBytes.file ) );
			if ( change->mapBytes.file == ::mapper.file ) { ::mapper.saved = change->mapBytes.after; ::mapper.unsaved = ::bytesOf( ::mapper.geom ) != ::mapper.saved; } // a redo of the add writes it again
		}
		// a written file's changes count as saved; its cached description is dropped so it reloads, even when written within the second it was read
		for ( const auto& [ file, w ] : files ) {
			if ( !done.count( file ) ) continue;
			saved.insert( saved.end(), w.keys.begin(), w.keys.end() );
			for ( const auto& id : w.added ) ::added.erase( id );
			for ( const auto& id : w.removed ) ::removed.erase( id );
			if ( w.changed ) limen::description::forget( file );
		}
		for ( const auto& id : unlisted ) ::removed.erase( id );
		for ( const auto& key : saved ) ::edits.erase( key );
		// a redirected entity is its new file's: its description, its ID (the editor's state follows it), what its hot reload reads
		for ( const auto& r : redirected ) {
			auto* entity = done.count( r.to ) ? ::inScene( r.uid ) : NULL;
			const auto* now = entity ? limen::description::load( r.to ) : NULL;
			auto* origin = entity ? limen::description::originOf( *entity ) : NULL;
			if ( !now || !origin ) continue;
			origin->description = now;
			auto& system = entity->getComponent<limen::ObjectBehavior::State>().system;
			system.filename = r.to; // its root unchanged: its relative paths still resolve from the template's folder
			system.hotReload.mtime = limen::vfs::mtime( r.to ); // (limen::io::mtime keeps its last answer)
			::rekey( r.from, limen::description::idOf( *entity ) );
		}
		limen::stl::string out;
		for ( auto& line : report ) out += ( out.empty() ? "" : "\n" ) + line;
		return out.empty() ? "nothing to save" : out;
	}
	// the editor's panels (limen::gui): a top bar, the outline on the left, the inspector on the right; the world gets the mouse elsewhere
	// panel lookup by name is cached: the outline can hold thousands of panels
	limen::stl::unordered_map<limen::stl::string, uint32_t> widgetIds;
	template<typename T = limen::gui::Panel> T* widget( const char* name ) {
		if ( !::gui || !::gui->panel ) return NULL;
		if ( auto it = ::widgetIds.find( name ); it != ::widgetIds.end() ) if ( auto* p = limen::gui::find( it->second ); p && p->name == name ) return (T*) p;
		auto* p = ::gui->panel->find( name );
		if ( p ) ::widgetIds[name] = p->id;
		return (T*) p;
	}
	ext::json::Value parsed( const limen::stl::string& text ) { ext::json::Value j; ext::json::decode( j, text ); return j; }
	limen::gui::Panel* addPanel( limen::gui::Panel& into, const limen::stl::string& definition ) { return into.add( limen::gui::make( ::parsed( definition ) ) ); }
	void mix( size_t& seed, size_t value ) { seed ^= value + 0x9e3779b9 + ( seed << 6 ) + ( seed >> 2 ); }
	// to-do: probably read the layout from disk
	const char* LAYOUT = R"layout({ "name": "editor", "mouse": false, "children": [
		{ "name": "bar", "dock": "top", "ground": true, "padding": [ 8, 4, 8, 4 ], "children": [
			{ "kind": "label", "name": "scene", "dock": "left", "margin": [ 0, 0, 24, 0 ] },
			{ "kind": "button", "name": "play", "text": "Pause", "dock": "left", "margin": [ 0, 0, 4, 0 ] },
			{ "kind": "button", "name": "step", "text": "Step", "dock": "left", "margin": [ 0, 0, 16, 0 ] },
			{ "kind": "label", "name": "clock", "dock": "left", "margin": [ 0, 0, 24, 0 ] },
			{ "kind": "button", "name": "save", "text": "Save", "dock": "left", "margin": [ 0, 0, 8, 0 ] },
			{ "kind": "label", "name": "saved", "dock": "left", "margin": [ 0, 0, 24, 0 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
			{ "kind": "button", "name": "undo", "text": "Undo", "dock": "left", "margin": [ 0, 0, 4, 0 ] },
			{ "kind": "button", "name": "redo", "text": "Redo", "dock": "left", "margin": [ 0, 0, 24, 0 ] },
			{ "kind": "button", "name": "add", "text": "Add", "dock": "left", "margin": [ 0, 0, 24, 0 ], "tooltip": "Shift+A" },
			{ "kind": "button", "name": "move", "text": "Move", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "W" },
			{ "kind": "button", "name": "rotate", "text": "Rotate", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "E" },
			{ "kind": "button", "name": "scale", "text": "Scale", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "R" },
			{ "kind": "button", "name": "space", "text": "World", "dock": "left", "margin": [ 0, 0, 24, 0 ], "tooltip": "Axes space" },
			{ "kind": "button", "name": "look", "dock": "left", "tooltip": "Selection: body, outline, or both" }
		] },
		{ "name": "outline", "dock": "left", "width": 300, "resizable": [ 160, 0 ], "ground": true, "padding": 6, "children": [
			{ "kind": "tabs", "name": "sidebar", "dock": "fill", "children": [
				{ "name": "scenePage", "title": "Scene", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "entry", "name": "filter", "hint": "filter", "dock": "top", "margin": [ 0, 0, 0, 6 ] },
					{ "kind": "tree", "name": "entities", "dock": "fill", "scroll": "both", "menu": [ "Duplicate", "Delete", "Frame", "Save as prefab" ] },
					{ "kind": "list", "name": "found", "dock": "fill", "visible": false }
				] },
				{ "name": "mapPage", "title": "Map", "padding": [ 0, 6, 0, 0 ], "scroll": true, "children": [
					{ "kind": "button", "name": "map.on", "text": "Mapping", "dock": "top", "height": 30, "margin": [ 0, 0, 0, 6 ], "tooltip": "M" },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 6 ], "children": [
						{ "kind": "button", "name": "map.object", "text": "Object", "dock": "left", "width": "25%", "tooltip": "4" },
						{ "kind": "button", "name": "map.vertex", "text": "Vertex", "dock": "left", "width": "25%", "tooltip": "1" },
						{ "kind": "button", "name": "map.edge", "text": "Edge", "dock": "left", "width": "25%", "tooltip": "2" },
						{ "kind": "button", "name": "map.face", "text": "Face", "dock": "fill", "tooltip": "3" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Grid (m)", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.step", "min": 0.015625, "max": 64, "speed": 0.01, "dock": "fill", "tooltip": "[ and ] halve/double" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Amount (m)", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.amount", "min": 0, "max": 64, "speed": 0.01, "dock": "fill", "tooltip": "Extrude, Inset, Bevel, Thicken distance" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 8 ], "children": [ { "kind": "label", "text": "Slices", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.slices.u", "integer": true, "min": 1, "max": 64, "speed": 1, "dock": "left", "width": "27%", "tooltip": "Along the first edge" }, { "kind": "number", "name": "map.slices.v", "integer": true, "min": 1, "max": 64, "speed": 1, "dock": "fill", "tooltip": "Across it" } ] },
					{ "kind": "label", "text": "Faces", "dock": "top", "margin": [ 0, 0, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.push", "text": "Extrude", "dock": "left", "width": "33%", "tooltip": "Along normals by the amount (Shift+drag: by hand)" },
						{ "kind": "button", "name": "map.inset", "text": "Inset", "dock": "left", "width": "33%", "tooltip": "I" },
						{ "kind": "button", "name": "map.thicken", "text": "Thicken", "dock": "fill", "tooltip": "Make an open surface solid" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.bridge", "text": "Bridge", "dock": "left", "width": "33%", "tooltip": "Join two faces" },
						{ "kind": "button", "name": "map.slice", "text": "Slice", "dock": "left", "width": "33%", "tooltip": "Quads into a grid of slices" },
						{ "kind": "button", "name": "map.grow", "text": "Grow", "dock": "fill", "tooltip": "=" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 8 ], "children": [
						{ "kind": "button", "name": "map.shrink", "text": "Shrink", "dock": "left", "width": "33%", "tooltip": "-" },
						{ "kind": "button", "name": "map.combine", "text": "Combine", "dock": "left", "width": "33%", "tooltip": "Merge faces sharing edges" },
						{ "kind": "button", "name": "map.remove", "text": "Remove", "dock": "fill", "tooltip": "Delete" } ] },
					{ "kind": "label", "text": "Edges and vertices", "dock": "top", "margin": [ 0, 0, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.bevel", "text": "Bevel", "dock": "left", "width": "33%", "tooltip": "Ctrl+B" },
						{ "kind": "button", "name": "map.split", "text": "Split", "dock": "left", "width": "33%", "tooltip": "Add a midpoint vertex" },
						{ "kind": "button", "name": "map.connect", "text": "Connect", "dock": "fill", "tooltip": "C: join vertices or edge midpoints" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.merge", "text": "Merge", "dock": "left", "width": "33%", "tooltip": "Ctrl+M: merge vertices or an edge's ends" },
						{ "kind": "button", "name": "map.dissolve", "text": "Dissolve", "dock": "left", "width": "33%", "tooltip": "Merge an edge's two faces" },
						{ "kind": "button", "name": "map.loop", "text": "Loop", "dock": "fill", "tooltip": "L" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 8 ], "children": [
						{ "kind": "button", "name": "map.ring", "text": "Ring", "dock": "left", "width": "33%", "tooltip": "K" } ] },
					{ "kind": "label", "text": "Face texture", "dock": "top", "margin": [ 0, 0, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Scale", "dock": "left", "width": "30%" }, { "kind": "number", "name": "map.texture.scale.u", "label": "U", "speed": 0.01, "dock": "left", "width": "35%", "tooltip": "Metres per repeat" }, { "kind": "number", "name": "map.texture.scale.v", "label": "V", "speed": 0.01, "dock": "fill" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Offset", "dock": "left", "width": "30%" }, { "kind": "number", "name": "map.texture.offset.u", "label": "U", "speed": 0.01, "dock": "left", "width": "35%", "tooltip": "Repeats" }, { "kind": "number", "name": "map.texture.offset.v", "label": "V", "speed": 0.01, "dock": "fill" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.texture.fit", "text": "Fit", "dock": "left", "width": "33%", "tooltip": "Once per face" },
						{ "kind": "button", "name": "map.texture.left", "text": "Left", "dock": "left", "width": "33%" },
						{ "kind": "button", "name": "map.texture.right", "text": "Right", "dock": "fill" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.texture.top", "text": "Top", "dock": "left", "width": "33%" },
						{ "kind": "button", "name": "map.texture.bottom", "text": "Bottom", "dock": "left", "width": "33%" },
						{ "kind": "button", "name": "map.texture.center", "text": "Center", "dock": "fill" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.texture.world", "text": "World", "dock": "left", "width": "33%", "tooltip": "World-aligned" },
						{ "kind": "button", "name": "map.texture.face", "text": "Face", "dock": "left", "width": "33%", "tooltip": "Face-aligned" },
						{ "kind": "button", "name": "map.texture.wrap", "text": "Wrap", "dock": "fill", "tooltip": "From the first chosen across shared edges" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 8 ], "children": [
						{ "kind": "button", "name": "map.texture.left15", "text": "Turn -15", "dock": "left", "width": "33%" },
						{ "kind": "button", "name": "map.texture.right15", "text": "Turn +15", "dock": "left", "width": "33%" },
						{ "kind": "checkbox", "name": "map.lock", "text": "Lock", "dock": "fill", "tooltip": "Textures follow moved faces" } ] },
					{ "kind": "label", "text": "Blend paint", "dock": "top", "margin": [ 0, 0, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.brush", "text": "Brush", "dock": "left", "width": "33%", "tooltip": "V: paint toward blend textures (Ctrl: back)" },
						{ "kind": "button", "name": "map.blend", "text": "Set chosen", "dock": "left", "width": "33%", "tooltip": "Paint chosen vertices the weight" },
						{ "kind": "number", "name": "map.brush.weight", "label": "W", "min": 0, "max": 1, "speed": 0.01, "dock": "fill", "tooltip": "0 = textures, 1 = blend textures" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 8 ], "children": [ { "kind": "label", "text": "Radius, strength", "dock": "left", "width": "45%" }, { "kind": "number", "name": "map.brush.radius", "min": 0.01, "max": 64, "speed": 0.01, "dock": "left", "width": "27%", "tooltip": "Metres" }, { "kind": "number", "name": "map.brush.strength", "min": 0, "max": 1, "speed": 0.01, "dock": "fill", "tooltip": "Per frame, at the centre" } ] },
					{ "kind": "label", "text": "Object", "dock": "top", "margin": [ 0, 0, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.cut.x", "text": "Cut X", "dock": "left", "width": "33%", "tooltip": "Across x, through the selection or origin" },
						{ "kind": "button", "name": "map.cut.y", "text": "Cut Y", "dock": "left", "width": "33%", "tooltip": "Across y" },
						{ "kind": "button", "name": "map.cut.z", "text": "Cut Z", "dock": "fill", "tooltip": "Across z" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.mirror.x", "text": "Mirror X", "dock": "left", "width": "33%", "tooltip": "Joined to its mirror through the origin" },
						{ "kind": "button", "name": "map.mirror.y", "text": "Mirror Y", "dock": "left", "width": "33%" },
						{ "kind": "button", "name": "map.mirror.z", "text": "Mirror Z", "dock": "fill" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.union", "text": "Union", "dock": "left", "width": "33%", "tooltip": "Previous selection plus this" },
						{ "kind": "button", "name": "map.subtract", "text": "Subtract", "dock": "left", "width": "33%", "tooltip": "Previous selection minus this" },
						{ "kind": "button", "name": "map.intersect", "text": "Intersect", "dock": "fill", "tooltip": "Overlap of previous selection and this" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [
						{ "kind": "button", "name": "map.flip", "text": "Flip", "dock": "left", "width": "33%", "tooltip": "Inside out" },
						{ "kind": "button", "name": "map.convert", "text": "To mesh", "dock": "fill", "tooltip": "Model to mapped object (materials beside the map)" } ] },
					{ "kind": "label", "text": "Tools", "dock": "top", "margin": [ 0, 5, 0, 3 ], "textColor": [ 0.55, 0.57, 0.62, 1 ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 8 ], "children": [
						{ "kind": "button", "name": "map.block", "text": "Block", "dock": "left", "width": "33%", "tooltip": "B: drag the base, then the height" },
						{ "kind": "button", "name": "map.polygon", "text": "Polygon", "dock": "left", "width": "33%", "tooltip": "P: points, first again to close, then height" },
						{ "kind": "button", "name": "map.walls", "text": "Walls", "dock": "fill", "tooltip": "Shift+P: points (Enter ends), amount thick, then height" } ] },
					{ "kind": "label", "name": "map.status", "dock": "top", "wrap": true }
				] },
				{ "name": "bakePage", "title": "Bake", "padding": [ 0, 6, 0, 0 ], "scroll": true, "children": [
					{ "kind": "label", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 8 ], "textColor": [ 0.55, 0.57, 0.62, 1 ], "text": "Scene lightmap (needs `exporter.unwrap`)" },
					{ "name": "bake.settings", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Grid (cells)", "dock": "left", "width": "45%" }, { "kind": "number", "name": "bake.grid.x", "integer": true, "speed": 1, "min": 1, "max": 64, "dock": "left", "width": "18%", "tooltip": "Cells along x, a lightmap each" }, { "kind": "number", "name": "bake.grid.y", "integer": true, "speed": 1, "min": 1, "max": 64, "dock": "left", "width": "18%", "tooltip": "Cells along y" }, { "kind": "number", "name": "bake.grid.z", "integer": true, "speed": 1, "min": 1, "max": 64, "dock": "fill", "tooltip": "Cells along z" } ] },
					{ "kind": "label", "name": "bake.target", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 6 ] },
					{ "kind": "button", "name": "bake.go", "text": "Bake", "dock": "top", "height": 32, "margin": [ 0, 0, 0, 8 ] },
					{ "kind": "label", "name": "bake.result", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 6 ] },
					{ "kind": "button", "name": "bake.reload", "text": "Reload Scene", "dock": "top", "height": 30, "visible": false }
				] },
				{ "name": "exportPage", "title": "Export", "padding": [ 0, 6, 0, 0 ], "scroll": true, "children": [
					{ "name": "export.settings", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ] },
					{ "kind": "button", "name": "export.go", "text": "Export", "dock": "top", "height": 32, "margin": [ 0, 0, 0, 8 ] },
					{ "kind": "label", "name": "export.result", "dock": "top", "wrap": true }
				] },
				{ "name": "streamPage", "title": "Stream", "padding": [ 0, 6, 0, 0 ], "scroll": true, "children": [
					{ "name": "stream.settings", "dock": "top", "fit": true, "margin": [ 0, 0, 0, 10 ] },
					{ "kind": "label", "name": "stream.status", "dock": "top", "wrap": true }
				] },
				{ "name": "assetsPage", "title": "Assets", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "dropdown", "name": "assets.kind", "items": [ "Prefabs", "Models", "Mounted", "Materials" ], "dock": "top", "margin": [ 0, 0, 0, 6 ], "tooltip": "Mount locations" },
					{ "kind": "entry", "name": "assets.filter", "hint": "filter", "dock": "top", "margin": [ 0, 0, 0, 6 ] },
					{ "kind": "button", "name": "assets.add", "text": "Add", "dock": "bottom", "height": 32, "margin": [ 0, 6, 0, 0 ], "tooltip": "Spawns at the pivot" },
					{ "kind": "list", "name": "assets.list", "dock": "fill" }
				] }
			] }
		] },
		{ "name": "inspector", "dock": "right", "width": 345, "resizable": [ 200, 0 ], "ground": true, "padding": 6, "children": [
			{ "kind": "tabs", "name": "inspect", "dock": "fill", "children": [
				{ "name": "entityPage", "title": "Entity", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "label", "name": "nothing", "text": "Nothing selected", "wrap": true, "dock": "top" },
					{ "name": "chosen", "dock": "fill", "scroll": true, "padding": [ 0, 0, 4, 0 ] }
				] },
				{ "name": "materialsPage", "title": "Materials", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "label", "name": "materials.none", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "text": "Nothing selected" },
					{ "name": "materials.list", "dock": "fill", "scroll": true, "padding": [ 0, 0, 4, 0 ] }
				] },
				{ "name": "settingsPage", "title": "Settings", "padding": [ 0, 6, 0, 0 ], "children": [
					{ "kind": "entry", "name": "settings.filter", "hint": "filter", "dock": "top", "margin": [ 0, 0, 0, 6 ] },
					{ "kind": "label", "name": "settings.result", "dock": "top", "wrap": true, "margin": [ 0, 0, 0, 6 ] },
					{ "name": "settings.list", "dock": "fill", "scroll": true, "padding": [ 0, 0, 4, 0 ] }
				] }
			] }
		] }
	] })layout"; // custom delimiter: the text contains `)"`

	// the outline: entities by parent from the graph snapshot, or a name-filtered list; rebuilt on change, open nodes kept open
	struct { size_t signature = 0, chosen = 0, reveal = 0; limen::stl::string filter; bool built = false; } outlineFor;
	limen::stl::unordered_set<size_t> opened;
	limen::gui::Node* treeNodeOf( limen::gui::Panel& p, size_t uid ) {
		for ( auto* c : p.children ) if ( c->kind == "node" ) {
			auto* n = (limen::gui::Node*) c;
			if ( n->value.as<size_t>( 0 ) == uid ) return n;
			if ( auto* found = ::treeNodeOf( *n, uid ) ) return found;
		}
		return NULL;
	}
	void syncOutline() {
		auto* entities = ::widget<limen::gui::Tree>( "entities" );
		auto* found = ::widget<limen::gui::List>( "found" );
		auto* filter = ::widget<limen::gui::Entry>( "filter" );
		if ( !entities || !found || !filter ) return;
		auto& scene = limen::scene::current();
		auto graph = scene.getGraph();
		size_t signature = graph.size();
		for ( auto* e : graph ) { ::mix( signature, e->uid() ); ::mix( signature, e->hasParent() ? e->getParent().uid() : 0 ); ::mix( signature, std::hash<limen::stl::string>{}( e->name() ) ); }
		const bool filtering = !filter->text.empty();
		entities->visible = !filtering;
		found->visible = filtering;
		if ( !::outlineFor.built || signature != ::outlineFor.signature || filter->text != ::outlineFor.filter ) {
			::outlineFor.built = true; ::outlineFor.signature = signature; ::outlineFor.filter = filter->text; ::outlineFor.chosen = 0;
			if ( filtering ) {
				const auto needle = limen::string::lowercase( filter->text );
				ext::json::Value items;
				size_t count = 0;
				for ( auto* e : graph ) {
					if ( e == &scene || e == ::cameraEntity || limen::string::lowercase( e->name() ).find( needle ) == limen::stl::string::npos ) continue;
					if ( ++count > 500 ) break; // enough to choose from
					ext::json::Value item; item["text"] = e->name(); item["value"] = e->uid();
					items.emplace_back( item );
				}
				found->set( "items", items );
			} else {
				std::function<void( limen::gui::Panel& )> remember = [&]( limen::gui::Panel& p ) {
					for ( auto* c : p.children ) if ( c->kind == "node" ) { auto* n = (limen::gui::Node*) c; const size_t uid = n->value.as<size_t>( 0 ); if ( n->open ) ::opened.insert( uid ); else ::opened.erase( uid ); remember( *n ); }
				};
				remember( *entities );
				limen::stl::unordered_map<const limen::Entity*, limen::stl::vector<limen::Entity*>> children;
				for ( auto* e : graph ) if ( e != &scene && e != ::cameraEntity ) children[e->hasParent() ? &e->getParent() : NULL].emplace_back( e );
				std::function<ext::json::Value( limen::Entity& )> item = [&]( limen::Entity& e ) {
					ext::json::Value j; j["text"] = e.name(); j["value"] = e.uid(); j["open"] = ::opened.count( e.uid() ) > 0;
					if ( auto it = children.find( &e ); it != children.end() ) for ( auto* c : it->second ) j["children"].emplace_back( item( *c ) );
					return j;
				};
				ext::json::Value items;
				if ( auto it = children.find( &scene ); it != children.end() ) for ( auto* e : it->second ) items.emplace_back( item( *e ) );
				const float down = entities->scrolled, across = entities->scrolledX;
				entities->set( "items", items );
				entities->scrolled = down; entities->scrolledX = across;
			}
		}
		// the selection is chosen here too, its ancestors opened, and scrolled into view once laid out
		auto* chosen = ::selection();
		const size_t uid = chosen ? chosen->uid() : 0;
		if ( uid != ::outlineFor.chosen ) {
			::outlineFor.chosen = uid;
			if ( filtering ) {
				const auto rows = found->rows();
				int at = -1;
				for ( size_t i = 0; i < rows.size(); ++i ) if ( ( (limen::gui::Row*) rows[i] )->value.as<size_t>( 0 ) == uid ) at = (int) i;
				found->choose( at, false );
				::outlineFor.reveal = uid;
			} else {
				auto* node = ::treeNodeOf( *entities, uid );
				for ( auto* p = node ? node->parent : NULL; p && p->kind == "node"; p = p->parent ) { ( (limen::gui::Node*) p )->open = true; p->arrange(); ::opened.insert( ( (limen::gui::Node*) p )->value.as<size_t>( 0 ) ); }
				entities->choose( node, false );
				::outlineFor.reveal = node ? uid : 0;
			}
		} else if ( ::outlineFor.reveal && ::outlineFor.reveal == uid ) {
			if ( filtering ) { if ( found->chosen >= 0 ) found->reveal( found->chosen ); ::outlineFor.reveal = 0; }
			else if ( auto* node = ::treeNodeOf( *entities, uid ); node && node->box.w > 0.0f ) {
				entities->reveal( node );
				entities->scrolledX = std::max( 0.0f, entities->scrolledX + node->box.x - entities->view.x - 24.0f ); // its name in view horizontally
				::outlineFor.reveal = 0;
			}
		}
	}

	// the inspector: the selection's name, file, transform, a section per property table, and the rest of its metadata, editable
	// a row's widget and metadata path; `declared` is how many path keys name a property, 0 for plain JSON; a property row also has its label and reset button
	// `inherited`: the codec bytes a reset restores, from the layers (inheritedOf); without it, the table default
	struct Bound { uint32_t id = 0; limen::stl::vector<limen::stl::string> path; size_t declared = 0; uint32_t label = 0, reset = 0; bool inherits = false; limen::stl::vector<uint8_t> inherited; };
	limen::stl::vector<Bound> inspectorRows;
	struct { size_t uid = 0, shape = 0; bool transform = false; } inspectorFor;
	limen::stl::unordered_set<limen::stl::string> openPaths; // open metadata sections
	limen::stl::unordered_set<limen::stl::string> closedTables; // closed table sections; open by default
	pod::Vector3f degrees = {}; // held while dragged: deriving them back from the rotation flips near right angles
	// hash of what an entity's property rows are built from: its properties (`shown`: those of a tab) and the structure of its lists and objects, typed
	size_t rowsShape( limen::Object& entity, const std::function<bool( const limen::property::Property& )>& shown = {} ) {
		size_t seed = 0;
		for ( const auto& b : limen::property::of( entity ) ) for ( const auto& property : b.binding->table->properties ) {
			if ( shown && !shown( property ) ) continue;
			::mix( seed, (size_t) &property );
			if ( property.codec->kind == limen::property::Kind::LIST || property.codec->kind == limen::property::Kind::OTHER ) ::mix( seed, limen::property::shape::of( *property.codec, property.in( b.object ) ) );
		}
		return seed;
	}
	// hash of what the inspector is built from: the entity's property rows and its incoming links
	size_t inspectorShape( limen::Object& entity ) {
		size_t seed = ::rowsShape( entity );
		if ( entity.hasComponent<limen::io::Links>() ) ::mix( seed, limen::io::incoming( entity ).size() );
		return seed;
	}
	// records a transform the inspector wrote, starting or continuing the change
	void editTransform( limen::Object& entity, const pod::Transform<>& before ) {
		const auto& transform = entity.getComponent<pod::Transform<>>();
		if ( before.position == transform.position && before.scale == transform.scale && before.orientation == transform.orientation ) return;
		// a mapped object's: into its map once the field is let go, as a handle drag's
		if ( ::mappedId( entity ) ) {
			if ( !::mapper.moving ) { ::commit(); ::mapper.moving = true; ::mapper.before = ::bytesOf( ::mapper.geom ); }
			return;
		}
		const auto key = ::keyOf( entity );
		if ( !::open || ::pending.key != key ) { auto start = ::stateOf( entity ); start.transform = before; ::begin( entity, &start ); }
		::markMoving();
		const bool first = !::edits.count( key );
		auto& edit = ::editsOf( key, &entity );
		if ( first ) edit.transform = before;
		edit.moved = true;
		::describeTransform( entity, key, edit );
	}
	// sets a behavior property, or a member of one, at a metadata path, starting or continuing the change
	void setPath( limen::Object& entity, const limen::stl::vector<limen::stl::string>& where, const ext::json::Value& value ) {
		const auto key = ::keyOf( entity );
		const bool starting = !::open || ::pending.key != key;
		if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) {
			if ( starting ) ::begin( entity );
			::setDeclared( entity, name, depth, where, value );
		}
	}
	limen::stl::string joined( const limen::stl::vector<limen::stl::string>& path ) { limen::stl::string out; for ( const auto& k : path ) out += "/" + k; return out; }
	// a row's entity: by uid, else the selection
	limen::Object* ownerOf( size_t uid ) { return uid ? ::inScene( uid ) : ::selection(); }
	// a property member's row: its key, then a checkbox, number, text entry, vector or colour; `declared` as in Bound; it reads and sets its owner's (ownerOf)
	// property and is kept in `rows`
	void field( limen::gui::Panel& into, const limen::stl::string& key, const ext::json::Value& value, const limen::stl::vector<limen::stl::string>& path, size_t declared, size_t owner, limen::stl::vector<Bound>& rows ) {
		auto* row = ::addPanel( into, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
		auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
		label->set( "text", ::parsed( "\"\"" ) ); ( (limen::gui::Label*) label )->text = key;
		limen::gui::Panel* widget = NULL;
		const auto lower = limen::string::lowercase( key );
		const bool colour = lower.find( "color" ) != limen::stl::string::npos || lower.find( "colour" ) != limen::stl::string::npos;
		bool numbers = ext::json::isArray( value ) && 2 <= value.size() && value.size() <= 4;
		if ( numbers ) ext::json::forEach( value, [&]( const ext::json::Value& member ) { numbers = numbers && member.is<double>( true ); } );
		if ( value.is<bool>() ) widget = ::addPanel( *row, R"({ "kind": "checkbox", "dock": "left" })" );
		else if ( value.is<int64_t>( true ) ) widget = ::addPanel( *row, R"({ "kind": "number", "integer": true, "speed": 0.25, "dock": "fill" })" );
		else if ( value.is<double>( true ) ) { widget = ::addPanel( *row, R"({ "kind": "number", "dock": "fill" })" ); ( (limen::gui::Number*) widget )->speed = std::max( 0.001f, std::fabs( value.as<float>( 0.0f ) ) * 0.01f ); }
		else if ( value.is<limen::stl::string>() ) widget = ::addPanel( *row, R"({ "kind": "entry", "dock": "fill" })" );
		else if ( numbers && colour ) { widget = ::addPanel( *row, R"({ "kind": "colour", "hdr": true, "dock": "fill" })" ); widget->set( "alpha", ::parsed( value.size() == 4 ? "true" : "false" ) ); row->size.y = 0.0f; row->fit = true; } // fits its height: components wrap under the swatch when narrow
		else if ( numbers ) widget = ::addPanel( *row, R"({ "kind": "vector", "speed": 0.01, "dock": "fill" })" );
		else { into.remove( row ); return; }
		widget->name = "property:" + ::dotted( path );
		widget->set( value.is<bool>() ? "checked" : value.is<limen::stl::string>() ? "text" : "value", value );
		widget->on( "change", [path, owner]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( auto* entity = ::ownerOf( owner ) ) ::setPath( *entity, path, e.value ); } );
		rows.push_back( { widget->id, path, declared } );
	}
	// a property's members: objects and arrays as sections, closed by default, the rest as fields, as field() keeps them; sections left empty are dropped;
	// `depth` is how many path keys name the property these belong to
	void members( limen::gui::Panel& into, const ext::json::Value& value, limen::stl::vector<limen::stl::string>& path, size_t depth, size_t owner, limen::stl::vector<Bound>& rows ) {
		const auto one = [&]( const limen::stl::string& key, const ext::json::Value& member ) {
			path.emplace_back( key );
			const bool branch = ext::json::isObject( member ) || ( ext::json::isArray( member ) && !( 2 <= member.size() && member.size() <= 4 && member[0].is<double>( true ) ) );
			if ( branch ) {
				const auto at = ::joined( path );
				auto* section = (limen::gui::Section*) ::addPanel( into, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ] })" );
				section->title = key + ( ext::json::isArray( member ) ? FMT_FORMAT( " [{}]", member.size() ) : limen::stl::string() );
				section->open = ::openPaths.count( at ) > 0;
				section->on( "change", [at]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
				::members( *section, member, path, depth, owner, rows );
				if ( section->children.empty() && !member.empty() ) into.remove( section ); else section->arrange();
			} else if ( !ext::json::isNull( member ) ) ::field( into, key, member, path, depth, owner, rows ); // null: never written by a behavior
			path.pop_back();
		};
		if ( ext::json::isObject( value ) ) ext::json::forEach( value, [&]( const limen::stl::string& key, const ext::json::Value& member ) { one( key, member ); } );
		else if ( ext::json::isArray( value ) ) {
			const size_t shown = std::min<size_t>( value.size(), 64 );
			for ( size_t i = 0; i < shown; ++i ) one( std::to_string( i ), value[i] );
			if ( shown < value.size() ) ::addPanel( into, FMT_FORMAT( R"({{ "kind": "label", "dock": "top", "text": "{} more", "textColor": [ 0.55, 0.57, 0.62, 1 ] }})", value.size() - shown ) );
		}
	}
	// shows a value in a widget; a dropdown chooses the matching item, else shows the JSON as a hint
	void display( limen::gui::Panel& p, const ext::json::Value& value ) {
		if ( p.kind == "checkbox" ) ( (limen::gui::Checkbox&) p ).checked = value.as<bool>( false );
		else if ( p.kind == "entry" ) ( (limen::gui::Entry&) p ).text = value.as<limen::stl::string>( "" );
		else if ( p.kind == "label" ) ( (limen::gui::Label&) p ).text = limen::editor::dump( value );
		else if ( p.kind == "dropdown" ) {
			auto& dropdown = (limen::gui::Dropdown&) p;
			int at = -1;
			for ( size_t i = 0; i < dropdown.items.size() && at < 0; ++i ) if ( dropdown.items[i] == value ) at = (int) i;
			dropdown.choose( at, false );
			dropdown.hint = at < 0 ? limen::editor::dump( value ) : limen::stl::string();
		}
		else p.set( "value", value );
	}
	// a property's name without its table's prefix: "light.power" in "light" is power
	limen::stl::string labelOf( const limen::property::Table& table, const limen::property::Property& property ) {
		const auto prefix = table.name + ".";
		return property.name.size() > prefix.size() && property.name.compare( 0, prefix.size(), prefix ) == 0 ? property.name.substr( prefix.size() ) : property.name;
	}
	// two to four numbers; nulls allowed, as for a body's gravity left to the world's
	bool numbersOf( const ext::json::Value& value ) {
		if ( !ext::json::isArray( value ) || value.size() < 2 || value.size() > 4 ) return false;
		bool numbers = true;
		ext::json::forEach( value, [&]( const ext::json::Value& member ) { numbers = numbers && ( member.is<double>( true ) || ext::json::isNull( member ) ); } );
		return numbers;
	}
	// a property's choices: its values, or the first name per value of a named one (a sun is a directional light)
	ext::json::Value choicesOf( const limen::property::Property& property ) {
		if ( property.names.empty() ) return property.values;
		ext::json::Value items;
		limen::stl::vector<int64_t> seen;
		for ( const auto& n : property.names ) if ( std::find( seen.begin(), seen.end(), n.value ) == seen.end() ) { seen.emplace_back( n.value ); items.emplace_back( limen::stl::string( n.name ) ); }
		return items;
	}
	// sets the tooltip on a panel and its parts, such as a vector's numbers
	void tipped( limen::gui::Panel& p, const limen::stl::string& tip ) { p.tooltip = tip; for ( auto* c : p.children ) ::tipped( *c, tip ); }
	// an unset vector, null for a script's with no default, shown as zeros so it can be set
	ext::json::Value displayValueOf( const limen::property::Property& property, const ext::json::Value& value ) {
		const char* type = property.codec->type;
		if ( property.codec->kind != limen::property::Kind::VECTOR || !ext::json::isNull( value ) || std::strncmp( type, "vec", 3 ) || type[3] < '2' || type[3] > '4' ) return value;
		ext::json::Value zeros = ext::json::array();
		for ( int i = 0; i < type[3] - '0'; ++i ) zeros.emplace_back( 0.0 );
		return zeros;
	}
	// a property's control: a dropdown of its values, checkbox, number (a slider when bounded both ways), text entry, colour, vector, else a read-only label
	// `event`: the event that sets it
	limen::gui::Panel* controlOf( limen::gui::Panel& row, const limen::property::Property& property, const ext::json::Value& value, const char*& event ) {
		using Kind = limen::property::Kind;
		const auto kind = property.codec->kind;
		const bool byValue = kind == Kind::LIST || kind == Kind::OTHER;
		const bool numbers = ::numbersOf( value );
		const auto lower = limen::string::lowercase( property.name );
		const bool colour = numbers && value.size() >= 3 && ( lower.find( "color" ) != limen::stl::string::npos || lower.find( "colour" ) != limen::stl::string::npos );
		const auto& values = property.values;
		const bool integer = kind == Kind::INT || kind == Kind::UINT || ( byValue && value.is<int64_t>( true ) );
		limen::gui::Panel* widget = NULL;
		event = "change";
		if ( ext::json::isArray( values ) ) {
			widget = ::addPanel( row, R"({ "kind": "dropdown", "dock": "fill" })" );
			widget->set( "items", ::choicesOf( property ) );
		} else if ( kind == Kind::BOOL || ( byValue && value.is<bool>() ) ) widget = ::addPanel( row, R"({ "kind": "checkbox", "dock": "left" })" );
		else if ( kind == Kind::INT || kind == Kind::UINT || kind == Kind::FLOAT || ( byValue && value.is<double>( true ) ) ) {
			const bool least = ext::json::isObject( values ) && values.contains( "min" ), most = ext::json::isObject( values ) && values.contains( "max" );
			const double low = least ? values["min"].as<double>( 0.0 ) : kind == Kind::UINT ? 0.0 : -DBL_MAX, high = most ? values["max"].as<double>( 0.0 ) : DBL_MAX;
			if ( least && most ) {
				// bounded both ways: a slider, decimals to suit the span
				widget = ::addPanel( row, R"({ "kind": "slider", "dock": "fill" })" );
				auto* slider = (limen::gui::Slider*) widget;
				slider->min = (float) low; slider->max = (float) high;
				slider->decimals = integer ? 0 : high - low <= 2.0 ? 3 : high - low <= 20.0 ? 2 : 1;
			} else {
				widget = ::addPanel( row, R"({ "kind": "number", "dock": "fill" })" );
				auto* number = (limen::gui::Number*) widget;
				number->integer = integer;
				number->speed = integer ? 0.25f : std::max( 0.01f, std::fabs( value.as<float>( 0.0f ) ) * 0.01f );
				if ( least || most || kind == Kind::UINT ) { number->min = low; number->max = high; }
			}
		}
		else if ( kind == Kind::STRING || ( byValue && value.is<limen::stl::string>() ) ) { widget = ::addPanel( row, R"({ "kind": "entry", "dock": "fill" })" ); event = "submit"; }
		else if ( numbers && colour ) { widget = ::addPanel( row, R"({ "kind": "colour", "hdr": true, "dock": "fill" })" ); widget->set( "alpha", ::parsed( value.size() == 4 ? "true" : "false" ) ); row.size.y = 0.0f; row.fit = true; } // fits its height
		else if ( numbers ) widget = ::addPanel( row, R"({ "kind": "vector", "speed": 0.01, "dock": "fill" })" );
		else widget = ::addPanel( row, R"({ "kind": "label", "dock": "fill", "clip": true })" ); // read-only
		return widget;
	}
	// a property's row (limen::property): its label, dim at the default, with the description as tooltip and Reset to default in its menu; a reset button when not at
	// the default; then its control (controlOf; Enter sets text). A list or object other than a vector is a section of members, like plain metadata; all set via setPath
	// `owner`: the entity's uid, else the selection; `rows`: where syncRows finds it; `read`: the table's inherited layers, already read
	void propertyRow( limen::gui::Panel& into, const limen::property::Table& table, const void* object, const limen::property::Property& property, size_t owner = 0, limen::stl::vector<Bound>* rows = &::inspectorRows, const InheritedTable* read = NULL ) {
		using Kind = limen::property::Kind;
		const auto value = ::displayValueOf( property, limen::property::get( table, object, property.name ) );
		const auto label = ::labelOf( table, property );
		const auto tip = FMT_FORMAT( "{}{}{}: {}", property.description, property.description.empty() ? "" : " - ", property.name, property.codec->type );
		const auto path = property.path;
		limen::stl::vector<uint8_t> inherited;
		ext::json::Value under;
		auto* holder = ::ownerOf( owner );
		const bool inherits = holder && ::inheritedOf( *holder, property.name, inherited, &under, read );
		if ( !inherits ) under = limen::property::fallback( table, property );
		const auto reset = [path, owner, name = property.name]{ if ( auto* e = ::ownerOf( owner ) ) ::resetTo( *e, path, name ); };
		const auto back = "Back to its default: " + limen::editor::dump( under );
		const auto kind = property.codec->kind;
		const bool byValue = kind == Kind::LIST || kind == Kind::OTHER; // the control follows the value's JSON type
		const bool numbers = ::numbersOf( value );
		if ( byValue && !numbers && ( ext::json::isObject( value ) || ext::json::isArray( value ) || ext::json::isNull( value ) ) ) {
			auto* section = (limen::gui::Section*) ::addPanel( into, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ], "menu": [ "Reset to default" ] })" );
			section->title = label + ( ext::json::isArray( value ) ? FMT_FORMAT( " [{}]", value.size() ) : limen::stl::string() );
			section->tooltip = tip;
			const auto at = ::joined( path );
			section->open = ::openPaths.count( at ) > 0;
			section->on( "change", [at]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
			section->on( "menu", [reset]( limen::gui::Panel&, const limen::gui::Event& ) { reset(); } );
			auto* line = ::addPanel( *section, R"({ "dock": "top", "fit": true })" ); // zero height when the reset is hidden
			auto* button = ::addPanel( *line, R"({ "kind": "button", "text": "Reset to default", "dock": "left", "margin": [ 0, 0, 0, 3 ] })" );
			button->name = "reset:" + property.name;
			button->tooltip = back;
			button->on( "click", [reset]( limen::gui::Panel&, const limen::gui::Event& ) { reset(); } );
			auto walk = path;
			::members( *section, value, walk, path.size(), owner, *rows );
			section->arrange();
			rows->push_back( { 0, path, path.size(), section->id, button->id, inherits, inherited } );
			return;
		}
		auto* row = ::addPanel( into, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "menu": [ "Reset to default" ] })" );
		row->tooltip = tip;
		row->on( "menu", [reset]( limen::gui::Panel&, const limen::gui::Event& ) { reset(); } );
		auto* column = ::addPanel( *row, R"({ "dock": "left", "width": "38%" })" );
		auto* button = ::addPanel( *column, R"({ "kind": "button", "text": "x", "dock": "right", "width": 22, "margin": [ 2, 3, 4, 3 ] })" );
		button->name = "reset:" + property.name;
		button->tooltip = back;
		button->on( "click", [reset]( limen::gui::Panel&, const limen::gui::Event& ) { reset(); } );
		auto* name = (limen::gui::Label*) ::addPanel( *column, R"({ "kind": "label", "dock": "fill", "clip": true })" );
		name->text = label;
		const char* event = "change";
		auto* widget = ::controlOf( *row, property, value, event );
		widget->name = "property:" + property.name;
		::display( *widget, value );
		::tipped( *widget, tip );
		if ( widget->kind == "dropdown" ) widget->on( "change", [path, owner]( limen::gui::Panel& p, const limen::gui::Event& e ) {
			auto& items = ( (limen::gui::Dropdown&) p ).items;
			const int i = e.value.as<int>( -1 );
			if ( auto* entity = ::ownerOf( owner ); entity && i >= 0 && i < (int) items.size() ) ::setPath( *entity, path, items[i] );
		} );
		else if ( widget->kind != "label" ) widget->on( event, [path, owner]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( auto* entity = ::ownerOf( owner ) ) ::setPath( *entity, path, e.value ); } );
		rows->push_back( { widget->id, path, path.size(), name->id, button->id, inherits, inherited } );
	}
	// the I/O section (limen::io): its name, a section per link (relation, target, input, parameter, delay, times; add and remove), and incoming links, read-only
	// relations are its class's outputs and inputs the target's where known, else free text; each change sets the whole links property, so undo and save apply
	ext::json::Value itemsOf( const limen::stl::vector<limen::stl::string>& names, const limen::stl::string& current ) {
		ext::json::Value items = ext::json::array();
		limen::stl::vector<limen::stl::string> seen;
		const auto put = [&]( const limen::stl::string& name ) { if ( std::find( seen.begin(), seen.end(), name ) == seen.end() ) { seen.emplace_back( name ); items.emplace_back( name ); } };
		if ( !current.empty() ) put( current );
		for ( const auto& name : names ) put( name );
		return items;
	}
	void ioSection( limen::gui::Panel& body, limen::Object& entity, const limen::property::Bound& b ) {
		const auto& table = *b.binding->table;
		const auto& links = *(const limen::io::Links*) b.object;
		const size_t owner = entity.uid();
		auto* section = (limen::gui::Section*) ::addPanel( body, R"({ "kind": "section", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ] })" );
		section->name = "properties:io";
		section->title = "I/O";
		section->open = !::closedTables.count( table.name );
		const auto key = table.name;
		section->on( "change", [key]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( e.value.as<bool>( true ) ) ::closedTables.erase( key ); else ::closedTables.insert( key ); } );
		::propertyRow( *section, table, b.object, *table.find( "io.name" ) );
		// edits the current links property and sets it whole
		const auto change = [owner]( const std::function<void( ext::json::Value& )>& edit ) {
			auto* e = ::ownerOf( owner );
			if ( !e ) return;
			auto list = limen::property::get( *e, "io.links" );
			if ( !ext::json::isArray( list ) ) list = ext::json::array();
			edit( list );
			::setPath( *e, { "io", "links" }, list );
		};
		limen::stl::vector<limen::stl::string> outputs;
		for ( const auto& output : links.outputs ) outputs.emplace_back( output.name );
		for ( const auto& output : limen::io::engineOutputs() ) outputs.emplace_back( output.name );
		auto* state = limen::io::stateOf( entity );
		for ( size_t i = 0; i < links.links.size(); ++i ) {
			const auto& link = links.links[i];
			auto* one = (limen::gui::Section*) ::addPanel( *section, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ] })" );
			one->title = FMT_FORMAT( "{} -> {}{}", link.relation, link.target, link.input.empty() ? limen::stl::string() : ":" + link.input );
			const auto at = FMT_FORMAT( "/io/links/{}", i );
			one->open = ::openPaths.count( at ) > 0;
			one->on( "change", [at]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
			// input choices: the current target's inputs, then the engine's
			limen::stl::vector<limen::stl::string> inputs;
			if ( state ) for ( auto* target : limen::io::targets( *state, link.target, &entity ) ) if ( target->hasComponent<limen::io::Links>() ) for ( const auto& input : target->getComponent<limen::io::Links>().inputs ) inputs.emplace_back( input.name );
			const bool knownInputs = !inputs.empty();
			for ( const auto& input : limen::io::engineInputs() ) inputs.emplace_back( input.name );
			// a link field: label, then a dropdown of `items`, a number, or text; sets `member` of the link's JSON, under `data` when `data`
			const auto field = [&]( const char* label, const char* member, bool data, const ext::json::Value& value, const ext::json::Value* items, int number, const char* tip ) {
				auto* row = ::addPanel( *one, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
				row->tooltip = tip;
				( (limen::gui::Label*) ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" ) )->text = label;
				limen::gui::Panel* widget = NULL;
				const char* event = "change";
				if ( items ) { widget = ::addPanel( *row, R"({ "kind": "dropdown", "dock": "fill" })" ); widget->set( "items", *items ); }
				else if ( number ) {
					widget = ::addPanel( *row, R"({ "kind": "number", "dock": "fill" })" );
					auto* n = (limen::gui::Number*) widget;
					n->integer = number == 2; n->speed = number == 2 ? 0.25f : 0.05f; n->min = number == 2 ? -1.0 : 0.0; n->max = DBL_MAX;
				} else { widget = ::addPanel( *row, R"({ "kind": "entry", "dock": "fill" })" ); event = "submit"; }
				widget->name = FMT_FORMAT( "io:{}:{}", i, member );
				::tipped( *widget, tip );
				::display( *widget, value );
				const limen::stl::string name = member;
				widget->on( event, [change, i, name, data]( limen::gui::Panel& p, const limen::gui::Event& e ) {
					ext::json::Value value = e.value;
					if ( p.kind == "dropdown" ) {
						const auto& items = ( (limen::gui::Dropdown&) p ).items;
						const int at = e.value.as<int>( -1 );
						if ( at < 0 || at >= (int) items.size() ) return;
						value = items[at];
					}
					change( [&]( ext::json::Value& list ) {
						if ( i >= list.size() ) return;
						auto& at = list[i];
						if ( data ) at["data"][name] = value; else at[name] = value;
					} );
				} );
				limen::stl::vector<limen::stl::string> path = { "io", "links", std::to_string( i ) };
				if ( data ) path.emplace_back( "data" );
				path.emplace_back( member );
				::inspectorRows.push_back( { widget->id, path, 2 } );
			};
			ext::json::Value value;
			const auto relations = ::itemsOf( outputs, link.relation );
			value = link.relation; field( "relation", "relation", false, value, links.outputs.empty() ? NULL : &relations, 0, "what it is along: an output of it (OnTrigger), a flavour (SwitchLink)" );
			value = link.target; field( "target", "target", false, value, NULL, 0, "what it goes to: a name (a trailing * any rest), a class, #an ID, !self, !activator, !caller, !player, !picker" );
			const auto takes = ::itemsOf( inputs, link.input );
			value = link.input; field( "input", "input", true, value, knownInputs ? &takes : NULL, 0, "what it delivers: an input of its target (none: the message it is sent)" );
			value = link.parameter; field( "parameter", "parameter", true, value, NULL, 0, "what it says (none: what its output says)" );
			value = link.delay; field( "delay", "delay", true, value, NULL, 1, "seconds it waits" );
			value = link.times; field( "times", "times", true, value, NULL, 2, "how many times it fires (-1: always)" );
			auto* remove = ::addPanel( *one, R"({ "kind": "button", "text": "Remove", "dock": "top", "margin": [ 0, 0, 0, 3 ] })" );
			remove->on( "click", [change, i]( limen::gui::Panel&, const limen::gui::Event& ) { change( [&]( ext::json::Value& list ) { if ( i < list.size() ) ( (ext::json::base_value&) list ).erase( i ); } ); } );
			one->arrange();
		}
		auto* add = ::addPanel( *section, R"({ "kind": "button", "text": "Add link", "dock": "top", "margin": [ 0, 0, 0, 3 ] })" );
		const auto first = links.outputs.empty() ? limen::stl::string( "OnTrigger" ) : links.outputs.front().name;
		const size_t count = links.links.size();
		add->on( "click", [change, first, count]( limen::gui::Panel&, const limen::gui::Event& ) {
			::openPaths.insert( FMT_FORMAT( "/io/links/{}", count ) );
			change( [&]( ext::json::Value& list ) { ext::json::Value link; link["relation"] = first; link["target"] = ""; list.emplace_back( link ); } );
		} );
		// incoming links, edited on their sources
		const auto from = limen::io::incoming( entity );
		auto* linked = (limen::gui::Section*) ::addPanel( *section, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ] })" );
		linked->title = FMT_FORMAT( "Linked from [{}]", from.size() );
		linked->open = ::openPaths.count( "/io/incoming" ) > 0;
		linked->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( "/io/incoming" ); else ::openPaths.erase( "/io/incoming" ); } );
		for ( const auto& in : from ) {
			auto* line = (limen::gui::Label*) ::addPanel( *linked, R"({ "kind": "label", "dock": "top", "clip": true, "margin": [ 0, 0, 0, 2 ] })" );
			const auto who = in.source ? ( in.source->hasComponent<limen::io::Links>() && !in.source->getComponent<limen::io::Links>().name.empty() ? in.source->getComponent<limen::io::Links>().name : in.source->name() ) : in.from + " (not here)";
			line->text = FMT_FORMAT( "{}: {}{}{}", who, in.link->relation, in.link->input.empty() ? limen::stl::string() : " -> " + in.link->input, in.link->parameter.empty() ? limen::stl::string() : " (" + in.link->parameter + ")" );
			line->tooltip = FMT_FORMAT( "{} names it {}", in.from.empty() ? who : in.from, in.link->target );
		}
		linked->arrange();
		section->arrange();
	}
	void buildInspector( limen::Object& entity ) {
		auto* body = ::widget( "chosen" );
		if ( !body ) return;
		body->clear();
		body->scrolled = 0.0f;
		::inspectorRows.clear();
		auto* name = ::addPanel( *body, R"({ "kind": "label", "name": "name", "dock": "top" })" );
		( (limen::gui::Label*) name )->text = entity.name();
		const auto file = ::sourceOf( entity );
		auto* about = ::addPanel( *body, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ] })" );
		( (limen::gui::Label*) about )->text = FMT_FORMAT( "uid {}\n{}", entity.uid(), file.empty() ? limen::stl::string( "(no file of its own)" ) : file );
		auto* buttons = ::addPanel( *body, R"({ "dock": "top", "height": 32, "margin": [ 0, 4, 0, 8 ], "children": [
			{ "kind": "button", "name": "revert", "text": "Revert", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "Undo its changes" },
			{ "kind": "button", "name": "duplicate", "text": "Duplicate", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "Ctrl+D" },
			{ "kind": "button", "name": "delete", "text": "Delete", "dock": "left", "tooltip": "Delete" }
		] })" );
		buttons->find( "revert" )->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { if ( auto* e = ::selection() ) ::revertChange( *e ); } );
		buttons->find( "duplicate" )->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { if ( auto* e = ::selection() ) ::saveStatus = ::duplicate( *e ); } );
		buttons->find( "delete" )->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { if ( auto* e = ::selection() ) ::saveStatus = ::discard( *e ); } );
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto* section = ::addPanel( *body, R"({ "kind": "section", "name": "transform", "title": "Transform", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ], "children": [
				{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Position", "dock": "left", "width": "28%" }, { "kind": "vector", "name": "transform.position", "speed": 0.01, "decimals": 3, "dock": "fill" } ] },
				{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Rotation", "dock": "left", "width": "28%" }, { "kind": "vector", "name": "transform.rotation", "speed": 0.25, "decimals": 2, "dock": "fill" } ] },
				{ "dock": "top", "height": 30, "children": [ { "kind": "label", "text": "Scale", "dock": "left", "width": "28%" }, { "kind": "vector", "name": "transform.scale", "speed": 0.01, "decimals": 3, "dock": "fill" } ] }
			] })" );
			const auto apply = []( const char* which, const ext::json::Value& v ) {
				auto* e = ::selection();
				if ( !e || !e->hasComponent<pod::Transform<>>() || !v.is_array() || v.size() < 3 ) return;
				auto& transform = e->getComponent<pod::Transform<>>();
				const auto before = transform;
				const pod::Vector3f to = limen::vector::decode( v, pod::Vector3f{} );
				if ( !std::strcmp( which, "position" ) ) transform.position = to;
				else if ( !std::strcmp( which, "scale" ) ) transform.scale = to;
				else { ::degrees = to; transform.orientation = limen::editor::orientationOf( to * ( PI / 180.0f ) ); }
				::editTransform( *e, before );
			};
			for ( const char* which : { "position", "rotation", "scale" } ) section->find( FMT_FORMAT( "transform.{}", which ) )->on( "change", [apply, which]( limen::gui::Panel&, const limen::gui::Event& e ) { apply( which, e.value ); } );
		}
		// a section per property table (limen::property): its own behaviors' first, then the object table every entity has
		auto tables = limen::property::of( entity );
		std::stable_partition( tables.begin(), tables.end(), []( const limen::property::Bound& b ) { return b.binding->table != &limen::ObjectBehavior::State::properties(); } );
		limen::stl::unordered_set<limen::stl::string> declared;
		for ( const auto& b : tables ) {
			const auto& table = *b.binding->table;
			if ( &table == &limen::io::Links::properties() ) { for ( const auto& property : table.properties ) declared.insert( property.name ); ::ioSection( *body, entity, b ); continue; }
			auto* section = (limen::gui::Section*) ::addPanel( *body, R"({ "kind": "section", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ] })" );
			section->name = "properties:" + table.name;
			section->title = table.name;
			section->open = !::closedTables.count( table.name );
			const auto key = table.name;
			section->on( "change", [key]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( e.value.as<bool>( true ) ) ::closedTables.erase( key ); else ::closedTables.insert( key ); } );
			const InheritedTable read( entity, table );
			for ( const auto& property : table.properties ) { declared.insert( property.name ); ::propertyRow( *section, table, b.object, property, 0, &::inspectorRows, &read ); }
			section->arrange();
		}
	}
	// a widget being dragged or typed into; syncing must not overwrite it
	bool editing( const limen::gui::Panel* p ) {
		if ( !p ) return false;
		if ( p->kind == "number" ) return ( (const limen::gui::Number*) p )->held || ( (const limen::gui::Number*) p )->typing();
		if ( p->kind == "entry" ) return ( (const limen::gui::Entry*) p )->typing();
		if ( p->kind == "slider" ) return ( (const limen::gui::Slider*) p )->sliding;
		if ( p->kind == "dropdown" ) return ( (const limen::gui::Dropdown*) p )->popup != NULL;
		for ( auto* c : p->children ) if ( ::editing( c ) ) return true;
		return p->kind == "colour" && ( (const limen::gui::Colour*) p )->popup && limen::gui::active();
	}
	void syncRows( limen::Object& entity, const limen::stl::vector<Bound>& rows );
	void syncInspector() {
		auto* nothing = ::widget( "nothing" );
		auto* body = ::widget( "chosen" );
		if ( !nothing || !body ) return;
		auto* chosen = ::selection();
		nothing->visible = !chosen;
		body->visible = chosen != NULL;
		if ( !chosen ) { if ( ::inspectorFor.uid ) { body->clear(); ::inspectorRows.clear(); ::inspectorFor.uid = 0; } return; }
		auto& entity = *chosen;
		const bool hasTransform = entity.hasComponent<pod::Transform<>>();
		const size_t shape = ::inspectorShape( entity );
		if ( ::inspectorFor.uid != entity.uid() || ::inspectorFor.shape != shape || ::inspectorFor.transform != hasTransform ) {
			if ( !limen::gui::active() || ::inspectorFor.uid != entity.uid() ) {
				const bool again = ::inspectorFor.uid == entity.uid();
				const float scrolled = body->scrolled;
				::inspectorFor = { entity.uid(), shape, hasTransform };
				::buildInspector( entity );
				if ( again ) body->scrolled = scrolled; // rebuilt for the same entity: keep the scroll
			}
		}
		if ( auto* revert = ::widget( "revert" ) ) revert->enabled = ::edits.count( ::keyOf( entity ) ) > 0;
		if ( hasTransform ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			const auto vec = []( const pod::Vector3f& v ) { ext::json::Value j; j.emplace_back( v.x ); j.emplace_back( v.y ); j.emplace_back( v.z ); return j; };
			if ( auto* p = ::widget( "transform.position" ) ) p->set( "value", vec( transform.position ) );
			if ( auto* p = ::widget( "transform.scale" ) ) p->set( "value", vec( transform.scale ) );
			if ( auto* p = ::widget( "transform.rotation" ) ) {
				if ( !::editing( p ) ) ::degrees = limen::editor::eulerOf( transform.orientation ) * ( 180.0f / PI );
				p->set( "value", vec( ::degrees ) );
			}
		}
		::syncRows( entity, ::inspectorRows );
		// letting go of a field ends the change; a mapped object's goes into its map
		if ( !limen::gui::active() && ::gizmo.active == limen::gizmo::NONE ) {
			if ( ::mapper.moving ) ::commitMapMove( entity );
			if ( ::open ) ::commit();
		}
	}
	// shows each row's current value from its property, a property member, or metadata; a property's label is dim at its default, its reset shown otherwise
	void syncRows( limen::Object& entity, const limen::stl::vector<Bound>& rows ) {
		limen::stl::vector<uint8_t> bytes;
		limen::stl::unordered_map<limen::stl::string, ext::json::Value> properties; // by name, read once here
		for ( const auto& b : rows ) {
			if ( b.label || b.reset ) {
				// at what a reset restores
				const auto name = ::dotted( b.path );
				const auto found = limen::property::find( entity, name );
				const bool atDefault = found.binding && ( b.inherits ? limen::property::pack( entity, name, bytes ) && bytes == b.inherited : limen::property::isDefault( *found.binding->table, found.object, *found.property ) );
				if ( auto* p = b.label ? limen::gui::find( b.label ) : NULL ) {
					if ( p->kind == "section" ) p->color = atDefault ? pod::Vector4f{ 0.65f, 0.66f, 0.7f, 1.0f } : pod::Vector4f{ 1, 1, 1, 1 }; // title as dim as a label
					else ( (limen::gui::Label*) p )->style.color = atDefault ? limen::gui::skinOf( *p ).dim : pod::Vector4f{};
				}
				if ( auto* p = b.reset ? limen::gui::find( b.reset ) : NULL ) p->visible = !atDefault;
			}
			auto* p = b.id ? limen::gui::find( b.id ) : NULL;
			if ( !p || ::editing( p ) ) continue;
			ext::json::Value value;
			if ( b.declared ) {
				// a property read once a sync, its member rows taking their part of it
				const auto name = ::dotted( { b.path.begin(), b.path.begin() + b.declared } );
				auto read = properties.find( name );
				if ( read == properties.end() ) {
					auto whole = limen::property::get( entity, name );
					if ( ext::json::isNull( whole ) ) if ( const auto found = limen::property::find( entity, name ); found.property ) whole = ::displayValueOf( *found.property, whole );
					read = properties.emplace( name, std::move( whole ) ).first;
				}
				value = read->second;
				if ( b.declared < b.path.size() ) {
					const auto* at = ::memberAt( value, { b.path.begin() + b.declared, b.path.end() } );
					if ( !at ) continue;
					const ext::json::Value member = *at;
					value = member;
				}
			} else {
				continue; // undeclared keys don't exist
			}
			::display( *p, value );
		}
	}

	void syncBar() {
		auto& paused = limen::physics::time::paused;
		const auto text = []( const char* name, const limen::stl::string& to ) { if ( auto* p = ::widget<limen::gui::Label>( name ) ) p->text = to; };
		text( "scene", ::mapper.on ? ::sceneName() + "  (Mapping)" : ::sceneName() );
		text( "play", paused ? "Play" : "Pause" );
		text( "clock", FMT_FORMAT( "{}  {:.2f} s", paused ? "paused" : "running", limen::physics::time::current ) );
		const size_t unsaved = ::toSave();
		text( "save", !unsaved ? limen::stl::string( "Save" ) : FMT_FORMAT( "Save ({})", unsaved ) );
		const auto first = ::saveStatus.substr( 0, ::saveStatus.find( '\n' ) );
		text( "saved", first + ( first.size() < ::saveStatus.size() ? " (...)" : "" ) );
		if ( auto* p = ::widget( "saved" ) ) p->tooltip = ::saveStatus;
		text( "space", ::gizmo.space == limen::gizmo::Space::WORLD ? "World" : "Local" );
		text( "look", FMT_FORMAT( "Selection: {}", ::LOOK_NAMES[(int) ::editorSettings.selection] ) );
		const auto enable = []( const char* name, bool on ) { if ( auto* p = ::widget( name ) ) p->enabled = on; };
		enable( "step", paused );
		enable( "save", unsaved > 0 );
		enable( "undo", !::undos.empty() || ::open );
		enable( "redo", !::redos.empty() );
		// highlight the active gizmo mode
		const std::pair<const char*, limen::gizmo::Mode> modes[] = { { "move", limen::gizmo::Mode::MOVE }, { "rotate", limen::gizmo::Mode::TURN }, { "scale", limen::gizmo::Mode::SIZE } };
		for ( const auto& [ name, mode ] : modes ) if ( auto* p = ::widget( name ) ) p->ground = ::gizmo.mode == mode ? limen::gui::skin().press : pod::Vector4f{};
		// side panels are at most half the window
		const float half = limen::gui::screen().x * 0.5f;
		if ( auto* p = ::widget( "outline" ) ) p->limits.y = half;
		if ( auto* p = ::widget( "inspector" ) ) p->limits.y = half;
	}

	// a popup of engine.editor.add's names below `under`; the pick is added at the pivot
	void addMenu( limen::gui::Panel& owner, const pod::Vector4f& under ) {
		const auto list = ::editorSettings.add;
		ext::json::Value items;
		for ( const auto& item : list ) items.emplace_back( item.name );
		if ( items.empty() ) { ::saveStatus = "nothing to add: engine.editor.add lists none"; return; }
		limen::gui::popup( owner, items, under, -1, [list]( int i ) { if ( i >= 0 && i < (int) list.size() ) ::saveStatus = ::addTemplate( list[i].file ); } );
	}
	// the Materials tab: the selection's materials, all of a model's or a node mesh's, editable live
	// a model's own material saves as a graph delta (`materials.<index>`, applied over it at load); a standalone material asset, shared by every model using it,
	// is written into its pack by its button, since a delta on one model would change them all
	struct MaterialField { const char* tag; const char* title; int kind; size_t offset; }; // kind: 0 number, 1 colour, 2 emissive colour, 3 alpha mode, 4 mask source
	const MaterialField MATERIAL_FIELDS[] = {
		{ "base", "Colour", 1, offsetof( pod::Material, colorBase ) },
		{ "emissive", "Emissive", 2, offsetof( pod::Material, colorEmissive ) },
		{ "fMetallic", "Metallic", 0, offsetof( pod::Material, factorMetallic ) },
		{ "fRoughness", "Roughness", 0, offsetof( pod::Material, factorRoughness ) },
		{ "fOcclusion", "Occlusion", 0, offsetof( pod::Material, factorOcclusion ) },
		{ "modeAlpha", "Alpha", 3, offsetof( pod::Material, modeAlpha ) },
		{ "fAlphaCutoff", "Alpha cutoff", 0, offsetof( pod::Material, factorAlphaCutoff ) },
		{ "fTransmission", "Transmission", 0, offsetof( pod::Material, factorTransmission ) },
		{ "fIor", "IOR", 0, offsetof( pod::Material, factorIor ) },
		{ "fThickness", "Thickness", 0, offsetof( pod::Material, factorThickness ) },
		{ "mBlend", "Blend where", 4, offsetof( pod::Material, maskBlend ) },
		{ "mTint", "Tint where", 4, offsetof( pod::Material, maskTint ) },
		{ "mReflection", "Reflection where", 4, offsetof( pod::Material, maskReflection ) },
		{ "mGlow", "Glow where", 4, offsetof( pod::Material, maskGlow ) },
	};
	// mask sources in pod::Material::Mask order
	const char* const MASK_ITEMS = R"({ "kind": "dropdown", "dock": "fill", "items": [ "everywhere", "mask red", "mask green", "mask blue", "mask alpha", "albedo alpha", "normal alpha" ], "tooltip": "Everywhere, or by a mask, albedo or normal channel" })";
	struct { size_t uid = 0; size_t revision = 0; size_t asset = 0; } materialsFor;
	// the entity owning the graph (itself, or the model it is a node of); fills the material keys
	limen::Object* materialsOf( limen::Object& entity, limen::stl::vector<limen::stl::string>& keys ) {
		keys.clear();
		if ( limen::graph::instanceOf( entity ) ) {
			for ( const auto& key : limen::graph::modelOf( entity ).materials ) if ( std::find( keys.begin(), keys.end(), key ) == keys.end() ) keys.emplace_back( key );
			return &entity;
		}
		limen::Object* owner = NULL;
		int32_t index = -1;
		if ( !::nodeOf( entity, owner, index ) || !owner ) return NULL;
		const auto& model = limen::graph::modelOf( *owner );
		const auto& node = model.nodes[index];
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) return owner;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
		auto it = resources.primitives.map.find( model.meshes[node.mesh] );
		if ( it == resources.primitives.map.end() ) return owner;
		for ( const auto& primitive : it->second ) {
			const auto id = primitive.instance.materialID;
			if ( id < 0 || id >= (int32_t) resources.materials.keys.size() ) continue;
			const auto& key = resources.materials.keys[id];
			if ( std::find( keys.begin(), keys.end(), key ) == keys.end() ) keys.emplace_back( key );
		}
		return owner;
	}
	// a model material's index in its graph, its delta's key in `graph.materials`; -1 if the graph doesn't own it
	int32_t materialIndex( limen::Object& owner, const limen::stl::string& key ) {
		const auto& materials = limen::graph::modelOf( owner ).materials;
		const auto found = std::find( materials.begin(), materials.end(), key );
		return found == materials.end() ? -1 : (int32_t) ( found - materials.begin() );
	}
	// the alpha modes by name, as a material delta says them, in the Alpha dropdown's order after "default"
	const char* const ALPHA_NAMES[] = { "opaque", "blend", "mask", "emissive", "additive" };
	// whether another instance in the scene draws with a material
	bool drawnByOthers( const limen::Object& owner, const limen::stl::string& key ) {
		bool others = false;
		limen::scene::current().process( [&]( limen::Entity* e ) {
			if ( others || e == (const limen::Entity*) &owner || !limen::graph::instanceOf( e->as<limen::Object>() ) ) return;
			const auto& materials = limen::graph::modelOf( e->as<limen::Object>() ).materials;
			others = std::find( materials.begin(), materials.end(), key ) != materials.end();
		} );
		const auto& scene = limen::scene::current();
		if ( !others && (const limen::Entity*) &scene != (const limen::Entity*) &owner && limen::graph::instanceOf( scene ) ) { const auto& materials = limen::graph::modelOf( scene ).materials; others = std::find( materials.begin(), materials.end(), key ) != materials.end(); }
		return others;
	}
	// a model material's field set in its graph's `materials` delta; its instance is made again with it once let go (a material it changed is its own), and
	// one only it draws with shows the change at once
	void materialChanged( size_t ownerUid, const limen::stl::string& key, const MaterialField& field, const ext::json::Value& value ) {
		auto* owner = ::inScene( ownerUid );
		if ( !owner || !limen::graph::instanceOf( *owner ) ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
		auto it = resources.materials.map.find( key );
		if ( it == resources.materials.map.end() ) return;
		// a standalone material asset: changed in place, written into its pack by its button
		if ( key.find( "://" ) != limen::stl::string::npos ) {
			auto* bytes = (uint8_t*) &it->second + field.offset;
			if ( field.kind == 0 ) *(float*) bytes = value.as<float>( *(float*) bytes );
			else if ( field.kind == 3 ) *(int32_t*) bytes = value.as<int32_t>( 0 ) - 1; // item 0 is "default": -1
			else if ( field.kind == 4 ) *(int32_t*) bytes = std::clamp( value.as<int32_t>( 0 ), 0, 6 );
			else { auto& colour = *(pod::Vector4f*) bytes; colour = limen::vector::decode( value, colour ); }
			limen::graph::touch( limen::graph::ofHolder<limen::graph::Drawn>( *owner ) ); // re-uploaded next frame
			return;
		}
		const auto index = ::materialIndex( *owner, key );
		if ( index < 0 ) return; // drawn with but not the graph's own: not saved
		// its delta's field as `graph.materials` says it: a factor, a colour, an alpha mode or a mask source by name
		ext::json::Value deltaValue = value;
		if ( field.kind == 3 ) { const auto item = value.as<int32_t>( 0 ); deltaValue = limen::stl::string( item >= 1 && item <= (int32_t) std::size( ::ALPHA_NAMES ) ? ::ALPHA_NAMES[item - 1] : "" ); } // "default": unset
		else if ( field.kind == 4 ) deltaValue = limen::stl::string( limen::graph::maskName( std::clamp( value.as<int32_t>( 0 ), 0, 6 ) ) );
		// one change per drag, as with inspector fields; syncInspector commits it on release
		if ( !::open || ::pending.key != ::keyOf( *owner ) ) ::begin( *owner, NULL );
		if ( !::assign( *owner, { "metadata", "graph", "materials", FMT_FORMAT( "{}", index ), field.tag }, deltaValue ) || ::drawnByOthers( *owner, key ) ) return;
		const auto* importer = owner->getComponentPointer<limen::graph::Importer>();
		if ( !importer ) return;
		const auto part = importer->parts.materials.find( FMT_FORMAT( "{}", index ) );
		if ( part == importer->parts.materials.end() ) return;
		limen::graph::applyMaterial( it->second, part->second, resources );
		limen::graph::useImages( resources ); // (an image it now draws as a colour, or no longer does, made again at that)
		limen::graph::touch( limen::graph::ofHolder<limen::graph::Drawn>( *owner ) ); // re-uploaded next frame
	}
	// the material asset open in the material editor (the Materials tab's first section, `editor material`): a pack or folder, or a bare image to make one from
	// holds its slot images, fields and world texture size (pack.json `size`) until written
	struct {
		limen::stl::string path; // where it was read from; a bare image's material is written beside it as <stem>.pack
		pod::Material material;
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::string>> slots; // slot -> image file, loose or in a pack
		pod::Vector2f size = { 1, 1 };
		bool unsaved = false, image = false;
	} materialAsset;
	size_t materialAssetRevision = 0; // the Materials tab rebuilds when this changes
	bool isImageFile( const limen::stl::string& path ) {
		const auto extension = limen::string::lowercase( limen::io::extension( path, -1 ) );
		return extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga";
	}
	limen::stl::string materialAssetStatus() {
		const auto& a = ::materialAsset;
		if ( a.path.empty() ) return "no material open (editor material open <path>, or one chosen in the Assets tab's Materials)";
		const auto& m = a.material;
		limen::stl::string out = FMT_FORMAT( "{}{}{}: size {:.4g},{:.4g} m", a.path, a.image ? " (an image: written as a material beside it)" : "", a.unsaved ? " (unsaved)" : "", a.size.x, a.size.y );
		for ( const auto& [ slot, file ] : a.slots ) out += FMT_FORMAT( "\n  map.{} = {}", slot, file );
		out += FMT_FORMAT( "\n  base = {:.3g},{:.3g},{:.3g},{:.3g}, emissive = {:.3g},{:.3g},{:.3g}, fMetallic = {:.3g}, fRoughness = {:.3g}, modeAlpha = {}, mTint = {}, mReflection = {}, mGlow = {}", m.colorBase.x, m.colorBase.y, m.colorBase.z, m.colorBase.w, m.colorEmissive.x, m.colorEmissive.y, m.colorEmissive.z, m.factorMetallic, m.factorRoughness, m.modeAlpha, limen::graph::maskName( m.maskTint ), limen::graph::maskName( m.maskReflection ), limen::graph::maskName( m.maskGlow ) );
		return out;
	}
	limen::stl::string openMaterialAsset( const limen::stl::string& path ) {
		auto& a = ::materialAsset;
		a = {};
		++::materialAssetRevision;
		limen::stl::vector<limen::graph::MaterialSlot> found;
		if ( !limen::graph::readMaterial( path, a.material, found ) ) return FMT_FORMAT( "error: {} is not a material (a pack or a folder of one, or an image)", path );
		a.path = path;
		for ( const auto& slot : found ) a.slots.emplace_back( slot.slot, slot.filename );
		a.size = limen::graph::materialSize( path );
		a.image = ::isImageFile( path );
		return ::materialAssetStatus();
	}
	// sets `map.<slot>=<image>` (none clears it), `size=<m>` or `<u>,<v>`, or a field by its tag (base=r,g,b[,a], fRoughness=0.5, ...;
	// modeAlpha by name: default, opaque, blend, mask, emissive, additive)
	limen::stl::string setMaterialAsset( const limen::stl::string& key, const limen::stl::string& value ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return "error: " + ::materialAssetStatus();
		limen::stl::vector<float> numbers;
		for ( const auto& part : limen::string::split( value, "," ) ) numbers.emplace_back( (float) std::atof( part.c_str() ) );
		if ( key.starts_with( "map." ) ) {
			const auto slot = key.substr( 4 );
			const auto& textures = limen::graph::materialTextures();
			if ( std::find_if( textures.begin(), textures.end(), [&]( const auto& t ) { return slot == t.name; } ) == textures.end() ) return FMT_FORMAT( "error: no slot {} (albedo, normal, emissive, occlusion, metallicRoughness, transmission, mask, blendAlbedo, blendNormal)", slot );
			if ( !value.empty() && value != "none" && !limen::vfs::exists( value ) ) return FMT_FORMAT( "error: {} is not there", value );
			a.slots.erase( std::remove_if( a.slots.begin(), a.slots.end(), [&]( const auto& s ) { return s.first == slot; } ), a.slots.end() );
			if ( !value.empty() && value != "none" ) a.slots.emplace_back( slot, value );
		} else if ( key == "size" ) {
			if ( numbers.empty() || !( numbers[0] > 0 ) || ( numbers.size() > 1 && !( numbers[1] > 0 ) ) ) return "error: a size is metres a repeat, more than 0 (<m> or <u>,<v>)";
			a.size = { numbers[0], numbers.size() > 1 ? numbers[1] : numbers[0] };
		} else {
			const MaterialField* field = NULL;
			for ( const auto& f : ::MATERIAL_FIELDS ) if ( key == f.tag ) field = &f;
			if ( !field ) return FMT_FORMAT( "error: {} is none of a material's (map.<slot>, size, or a field: base, emissive, fMetallic, fRoughness, fOcclusion, modeAlpha, fAlphaCutoff, fTransmission, fIor, fThickness, mBlend, mTint, mReflection, mGlow)", key );
			auto* bytes = (uint8_t*) &a.material + field->offset;
			if ( field->kind == 0 ) { if ( numbers.empty() ) return FMT_FORMAT( "error: {} is a number", key ); *(float*) bytes = numbers[0]; }
			else if ( field->kind == 3 ) {
				const char* modes[] = { "default", "opaque", "blend", "mask", "emissive", "additive" };
				int32_t mode = -2;
				for ( int32_t i = 0; i < 6; ++i ) if ( value == modes[i] ) mode = i - 1;
				if ( mode == -2 && !numbers.empty() ) mode = (int32_t) numbers[0];
				*(int32_t*) bytes = std::clamp( mode, -1, 4 );
			} else if ( field->kind == 4 ) {
				int32_t from = limen::graph::maskFrom( value );
				if ( from < 0 && !numbers.empty() && value.find_first_not_of( "0123456789" ) == limen::stl::string::npos ) from = (int32_t) numbers[0];
				if ( from < 0 || from > 6 ) return FMT_FORMAT( "error: {} is where a mask is read from: none, mask.r, mask.g, mask.b, mask.a, albedo.a, normal.a", key );
				*(int32_t*) bytes = from;
			} else {
				auto& colour = *(pod::Vector4f*) bytes;
				for ( size_t i = 0; i < numbers.size() && i < 4; ++i ) colour[i] = numbers[i];
			}
		}
		a.unsaved = true;
		++::materialAssetRevision;
		return ::materialAssetStatus();
	}
	// writes it to `to`, else where it was read from (a bare image's as <stem>.pack beside it), reading slot images now, even ones in the pack it overwrites;
	// then reopens it from there
	limen::stl::string writeMaterialAsset( limen::stl::string to = "" ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return "error: " + ::materialAssetStatus();
		if ( to.empty() ) to = a.image ? limen::io::directory( a.path ) + ( limen::io::directory( a.path ).ends_with( "/" ) ? "" : "/" ) + limen::io::basename( a.path ) + ".pack" : a.path;
		limen::stl::vector<pod::Image> images;
		images.reserve( a.slots.size() );
		limen::stl::vector<std::pair<limen::stl::string, const pod::Image*>> slots;
		for ( const auto& [ slot, file ] : a.slots ) {
			limen::stl::vector<uint8_t> bytes;
			auto& image = images.emplace_back();
			if ( !limen::vfs::read( file, bytes ) || !limen::image::open( image, bytes, limen::io::extension( file, -1 ), false ) ) return FMT_FORMAT( "error: {} (its {}) could not be read", file, slot );
			slots.emplace_back( slot, &image );
		}
		if ( !limen::graph::writeMaterial( to, a.material, slots, a.size ) ) return FMT_FORMAT( "error: {} could not be written", to );
		::openMaterialAsset( to );
		return FMT_FORMAT( "wrote {}", to );
	}
	// a new material asset: white and rough, with `settings` applied as key=value, then written
	limen::stl::string newMaterialAsset( const limen::stl::string& to, const limen::stl::vector<limen::stl::string>& settings ) {
		auto& a = ::materialAsset;
		a = {};
		++::materialAssetRevision;
		a.path = to;
		a.material.colorBase = { 1, 1, 1, 1 };
		a.material.factorRoughness = 0.9f;
		for ( const auto& line : settings ) {
			const auto at = line.find( '=' );
			if ( at == limen::stl::string::npos ) return FMT_FORMAT( "error: {} is not key=value", line );
			const auto result = ::setMaterialAsset( line.substr( 0, at ), line.substr( at + 1 ) );
			if ( result.starts_with( "error" ) ) return result;
		}
		return ::writeMaterialAsset( to );
	}
	// its section atop the Materials tab: slots (set from the image chosen in the Assets tab's Materials, or cleared), size, fields, and Write
	void materialAssetSection( limen::gui::Panel& list ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return;
		auto* section = (limen::gui::Section*) ::addPanel( list, R"({ "kind": "section", "padding": [ 8, 3, 0, 3 ], "margin": [ 0, 0, 0, 8 ] })" );
		section->title = FMT_FORMAT( "Material: {}{}", limen::io::filename( a.path ), a.unsaved ? " *" : "" );
		auto* about = ::addPanel( *section, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "margin": [ 0, 0, 0, 4 ] })" );
		( (limen::gui::Label*) about )->text = a.image ? FMT_FORMAT( "{}\nan image: written as a material beside it", a.path ) : a.path;
		const auto chosenImage = []() -> limen::stl::string {
			auto* list = ::widget( "assets.list" );
			const auto uri = list ? list->get( "value" ).as<limen::stl::string>( "" ) : limen::stl::string( "" );
			return ::isImageFile( uri ) ? uri : limen::stl::string( "" );
		};
		for ( const auto& texture : limen::graph::materialTextures() ) {
			const char* slot = texture.name;
			auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
			( (limen::gui::Label*) label )->text = slot;
			limen::stl::string file;
			for ( const auto& [ s, f ] : a.slots ) if ( s == slot ) file = f;
			auto* clear = ::addPanel( *row, R"({ "kind": "button", "text": "x", "dock": "right", "width": 26, "tooltip": "No image" })" );
			const limen::stl::string name = slot;
			clear->on( "click", [name]( limen::gui::Panel&, const limen::gui::Event& ) { ::saveStatus = ::setMaterialAsset( "map." + name, "none" ); } );
			auto* use = ::addPanel( *row, R"({ "kind": "button", "dock": "fill", "clip": true, "tooltip": "Use the image chosen in Assets > Materials" })" );
			( (limen::gui::Button*) use )->text = file.empty() ? limen::stl::string( "(none)" ) : limen::io::filename( file );
			use->on( "click", [name, chosenImage]( limen::gui::Panel&, const limen::gui::Event& ) {
				const auto image = chosenImage();
				::saveStatus = image.empty() ? "choose an image in the Assets tab's Materials first" : ::setMaterialAsset( "map." + name, image );
			} );
		}
		{
			auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true, "tooltip": "Metres per texture repeat, u and v" })" );
			( (limen::gui::Label*) label )->text = "Size (m)";
			for ( int axis = 1; axis >= 0; --axis ) {
				auto* number = ::addPanel( *row, axis ? R"({ "kind": "number", "dock": "right", "width": "30%", "speed": 0.01, "decimals": 3 })" : R"({ "kind": "number", "dock": "fill", "speed": 0.01, "decimals": 3 })" );
				ext::json::Value v; v = a.size[axis]; number->set( "value", v );
				number->on( "change", [axis]( limen::gui::Panel&, const limen::gui::Event& e ) {
					auto size = ::materialAsset.size;
					size[axis] = e.value.as<float>( size[axis] );
					if ( size[axis] > 0 ) ::setMaterialAsset( "size", FMT_FORMAT( "{},{}", size.x, size.y ) );
				} );
			}
		}
		for ( const auto& field : ::MATERIAL_FIELDS ) {
			auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
			( (limen::gui::Label*) label )->text = field.title;
			const auto* bytes = (const uint8_t*) &a.material + field.offset;
			limen::gui::Panel* widget = NULL;
			if ( field.kind == 0 ) {
				widget = ::addPanel( *row, R"({ "kind": "number", "dock": "fill", "speed": 0.005, "decimals": 3 })" );
				ext::json::Value v; v = *(const float*) bytes; widget->set( "value", v );
			} else if ( field.kind == 3 ) {
				widget = ::addPanel( *row, R"({ "kind": "dropdown", "dock": "fill", "items": [ "default", "opaque", "blend", "mask", "emissive", "additive" ] })" );
				( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes + 1, 0, 5 ), false );
			} else if ( field.kind == 4 ) {
				widget = ::addPanel( *row, ::MASK_ITEMS );
				( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes, 0, 6 ), false );
			} else {
				widget = ::addPanel( *row, field.kind == 2 ? R"({ "kind": "colour", "hdr": true, "alpha": false, "dock": "fill" })" : R"({ "kind": "colour", "alpha": true, "dock": "fill" })" );
				widget->set( "value", limen::vector::encode( *(const pod::Vector4f*) bytes ) );
				row->size.y = 0.0f; row->fit = true;
			}
			const MaterialField* f = &field;
			widget->on( "change", [f]( limen::gui::Panel&, const limen::gui::Event& e ) {
				auto* bytes = (uint8_t*) &::materialAsset.material + f->offset;
				if ( f->kind == 0 ) *(float*) bytes = e.value.as<float>( *(float*) bytes );
				else if ( f->kind == 3 ) *(int32_t*) bytes = e.value.as<int32_t>( 0 ) - 1; // item 0 is "default": -1
				else if ( f->kind == 4 ) *(int32_t*) bytes = std::clamp( e.value.as<int32_t>( 0 ), 0, 6 );
				else { auto& colour = *(pod::Vector4f*) bytes; colour = limen::vector::decode( e.value, colour ); }
				::materialAsset.unsaved = true; // no revision bump: the field being edited already shows it
			} );
		}
		auto* write = ::addPanel( *section, R"({ "kind": "button", "dock": "top", "height": 30, "margin": [ 0, 4, 0, 4 ] })" );
		( (limen::gui::Button*) write )->text = a.image ? "Make a material of it" : "Write";
		write->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { ::saveStatus = ::writeMaterialAsset(); } );
		section->arrange();
	}
	void buildMaterials( limen::Object* entity ) {
		auto* list = ::widget( "materials.list" );
		auto* none = ::widget( "materials.none" );
		if ( !list || !none ) return;
		const float scrolled = list->scrolled;
		list->clear();
		list->scrolled = entity && entity->uid() == ::materialsFor.uid ? scrolled : 0.0f; // same entity: keep the scroll
		::materialAssetSection( *list ); // the open material asset first
		limen::stl::vector<limen::stl::string> keys;
		auto* owner = entity ? ::materialsOf( *entity, keys ) : NULL;
		none->visible = ( !owner || keys.empty() ) && ::materialAsset.path.empty();
		if ( !owner ) return;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
		const size_t ownerUid = owner->uid();
		for ( const auto& key : keys ) {
			auto it = resources.materials.map.find( key );
			if ( it == resources.materials.map.end() ) continue;
			const auto& material = it->second;
			const bool apart = key.find( "://" ) != limen::stl::string::npos;
			const size_t place = resources.materials.indices.count( key ) ? resources.materials.indices.at( key ) : 0;
			const uint32_t shared = place < resources.materials.shares.size() ? resources.materials.shares[place] : 0;
			auto* section = (limen::gui::Section*) ::addPanel( *list, R"({ "kind": "section", "padding": [ 8, 3, 0, 3 ], "margin": [ 0, 0, 0, 4 ] })" );
			section->title = key.substr( key.find_last_of( ":/" ) == limen::stl::string::npos ? 0 : key.find_last_of( ":/" ) + 1 );
			auto* about = ::addPanel( *section, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "margin": [ 0, 0, 0, 4 ] })" );
			limen::stl::string slots;
			for ( const auto& field : limen::graph::materialTextures() ) if ( material.*field.index >= 0 ) slots += ( slots.empty() ? "" : ", " ) + limen::stl::string( field.name );
			( (limen::gui::Label*) about )->text = FMT_FORMAT( "{}\n{}{}", key, slots.empty() ? limen::stl::string( "no textures" ) : "textures: " + slots, apart ? FMT_FORMAT( "\nan asset of its own{}", shared > 1 ? FMT_FORMAT( ", {} models use it", shared ) : limen::stl::string() ) : limen::stl::string() );
			for ( const auto& field : ::MATERIAL_FIELDS ) {
				auto* row = ::addPanel( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
				auto* label = ::addPanel( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
				( (limen::gui::Label*) label )->text = field.title;
				const auto* bytes = (const uint8_t*) &material + field.offset;
				limen::gui::Panel* widget = NULL;
				if ( field.kind == 0 ) {
					widget = ::addPanel( *row, R"({ "kind": "number", "dock": "fill", "speed": 0.005, "decimals": 3 })" );
					ext::json::Value v; v = *(const float*) bytes; widget->set( "value", v );
				} else if ( field.kind == 3 ) {
					widget = ::addPanel( *row, R"({ "kind": "dropdown", "dock": "fill", "items": [ "default", "opaque", "blend", "mask", "emissive", "additive" ] })" );
					( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes + 1, 0, 5 ), false );
				} else if ( field.kind == 4 ) {
					widget = ::addPanel( *row, ::MASK_ITEMS );
					( (limen::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes, 0, 6 ), false );
				} else {
					widget = ::addPanel( *row, field.kind == 2 ? R"({ "kind": "colour", "hdr": true, "alpha": false, "dock": "fill" })" : R"({ "kind": "colour", "alpha": true, "dock": "fill" })" );
					widget->set( "value", limen::vector::encode( *(const pod::Vector4f*) bytes ) );
					row->size.y = 0.0f; row->fit = true;
				}
				widget->name = FMT_FORMAT( "material:{}:{}", key, field.tag );
				widget->on( "change", [ownerUid, key, &field]( limen::gui::Panel&, const limen::gui::Event& e ) { ::materialChanged( ownerUid, key, field, e.value ); } );
			}
			if ( apart ) {
				auto* write = ::addPanel( *section, R"({ "kind": "button", "text": "Write to pack", "dock": "top", "height": 30, "margin": [ 0, 4, 0, 4 ], "tooltip": "Applies to every model using it" })" );
				write->on( "click", [ownerUid, key]( limen::gui::Panel&, const limen::gui::Event& ) {
					auto* owner = ::inScene( ownerUid );
					if ( !owner || !limen::graph::instanceOf( *owner ) ) return;
					auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *owner );
					auto it = resources.materials.map.find( key );
					if ( it == resources.materials.map.end() ) return;
					const bool ok = limen::graph::rewriteMaterial( key, it->second );
					::saveStatus = ok ? FMT_FORMAT( "wrote {}", key ) : FMT_FORMAT( "{} could not be written", key );
				} );
			}
			section->arrange();
		}
	}
	void syncMaterials() {
		auto* chosen = ::selection();
		const size_t uid = chosen ? chosen->uid() : 0;
		const size_t revision = ::edits.size() + ::undos.size() + ::rebuilt;
		if ( uid == ::materialsFor.uid && ::materialsFor.revision == revision && ::materialsFor.asset == ::materialAssetRevision ) return;
		if ( limen::gui::active() && uid == ::materialsFor.uid ) return; // don't rebuild under a field being edited
		::buildMaterials( chosen ); // before materialsFor updates, so the same uid keeps its scroll
		::materialsFor = { uid, revision, ::materialAssetRevision };
	}

	// the Bake tab: bakes lightmaps for the selection's model, else the scene's own, else its first, using the scene's `bake.*` properties, saved like any change
	// an limen::BakingBehavior baker renders the scene as drawn now, its drawing rebuilt for baking if needed; once the lightmaps are written the scene reloads to use them
	struct { size_t baker = 0, layers = 0; limen::stl::string dir, output, result; size_t started = 0; bool reload = false; size_t owner = 0; bool restore = false, enabledBefore = false; } baking;
	// a tab's rows for the scene's properties starting with a prefix; rebuilt for a new scene, and as the inspector's are when their shape changes
	struct Rows { size_t uid = 0, shape = 0; limen::stl::vector<Bound> rows; };
	void tableRows( Rows& rows, const char* container, const limen::stl::string& prefix, const limen::stl::vector<limen::stl::string>& only = {} ) {
		auto* into = ::widget( container );
		if ( !into ) return;
		auto& scene = limen::scene::current();
		const auto shown = [&]( const limen::property::Property& property ) { return property.name.compare( 0, prefix.size(), prefix ) == 0 && ( only.empty() || std::find( only.begin(), only.end(), property.name ) != only.end() ); };
		const size_t shape = ::rowsShape( scene, shown );
		if ( rows.uid != scene.uid() || ( rows.shape != shape && !limen::gui::active() ) ) {
			rows.uid = scene.uid();
			rows.shape = shape;
			rows.rows.clear();
			into->clear();
			for ( const auto& b : limen::property::of( scene ) ) for ( const auto& property : b.binding->table->properties ) if ( shown( property ) ) ::propertyRow( *into, *b.binding->table, b.object, property, scene.uid(), &rows.rows );
			into->arrange();
		}
		::syncRows( scene, rows.rows );
		if ( ::open && !limen::gui::active() && ::gizmo.active == limen::gizmo::NONE ) ::commit(); // letting go of a field ends the change
	}
	Rows bakeRows, exportRows;
	limen::Object* bakeTarget() {
		limen::stl::vector<limen::stl::string> keys;
		if ( auto* chosen = ::selection() ) if ( auto* owner = ::materialsOf( *chosen, keys ) ) return owner;
		// the scene if it is an instance, else the first instance root that isn't the player
		auto& scene = limen::scene::current();
		if ( limen::graph::instanceOf( scene ) ) return &scene;
		limen::Object* first = NULL;
		auto* player = &scene.getPlayer();
		scene.process( [&]( limen::Entity* e ) { if ( !first && e != player && limen::graph::instanceOf( *e ) ) first = &e->as<limen::Object>(); } );
		return first;
	}
	limen::stl::string bake() {
		if ( ::baking.baker ) return "a bake is running";
		if ( !limen::renderer::caps().bake ) return "this renderer can't bake (Vulkan can)";
		auto* owner = ::bakeTarget();
		if ( !owner ) return "nothing to bake: no model in the scene";
		const auto& model = limen::graph::modelOf( *owner );
		const auto file = limen::graph::fileOf( *owner ); // the bake is written beside it
		if ( !limen::vfs::isPhysical( file ) ) return FMT_FORMAT( "{}: not baked, nothing can be written beside it (it is in an archive or a pack)", file );
		const size_t layers = model.lightmaps.pages;
		if ( !layers ) return FMT_FORMAT( "{}: not baked, it has no lightmap's UVs (its exporter.unwrap)", file );
		// a graph draws into the bake only if its baker is active, and one that read its lightmaps isn't; enable it, restored after the bake
		const auto* ownBaker = owner->hasComponent<limen::BakingBehavior::State>() ? &owner->getComponent<limen::BakingBehavior::State>() : NULL;
		if ( ownBaker && !ownBaker->active ) {
			::baking.enabledBefore = ownBaker->enabled;
			limen::property::set( *owner, "graph.baking.enabled", ext::json::Value( true ) );
			::baking.owner = owner->uid();
			::baking.restore = true;
		}
		auto& scene = limen::scene::current();
		// at the size its pages were laid out at, as its own baker would
		uint32_t samples = 64, bounces = 3, lights = 16;
		limen::property::get( scene, "bake.samples", samples );
		limen::property::get( scene, "bake.bounces", bounces );
		limen::property::get( scene, "bake.lights", lights );
		const auto output = limen::graph::lightmapsOf( *owner ); // where the model reads them back from
		limen::description::Builder made;
		made.name( "Baker" ).behavior( "BakingBehavior" );
		made.set( "baking.resolution", model.lightmaps.page.x ? model.lightmaps.page : pod::Vector2ui{ limen::graph::Importer::PAGE, limen::graph::Importer::PAGE } );
		made.set( "baking.samples", samples ).set( "baking.bounces", bounces ).set( "baking.shadows", (size_t) lights ).set( "baking.layers", (size_t) layers );
		made.set( "baking.root", limen::io::directory( file ) ).set( "baking.output", output ).set( "baking.trigger.mode", limen::stl::string( "rendered" ) ).set( "baking.trigger.quits", false );
		for ( const auto& message : made.report().messages ) LIMEN_MSG_WARNING( "the editor's baker: {}", message );
		auto& baker = limen::instantiator::instantiate( "Object" ).as<limen::Object>();
		scene.addChild( baker );
		baker.load( std::make_shared<const limen::description::Description>( made.build() ), {} );
		baker.initialize();
		::baking.baker = baker.uid();
		::baking.layers = layers;
		::baking.dir = limen::io::directory( file );
		::baking.output = limen::io::resolveURI( output, ::baking.dir );
		::baking.started = (size_t) std::time( nullptr );
		::baking.reload = false;
		return FMT_FORMAT( "baking {} lightmaps of {} into {}...", layers, owner->name(), ::baking.dir );
	}
	// light probes, for moving things, for the Bake tab's model and models in its folder, from their current lightmaps; a bake makes them too
	limen::stl::string probes() {
		auto* owner = ::bakeTarget();
		if ( !owner ) return "nothing to make them of: no model in the scene";
		const auto directory = limen::io::directory( limen::graph::fileOf( *owner ) );
		if ( !limen::vfs::isPhysical( limen::graph::fileOf( *owner ) ) ) return FMT_FORMAT( "{}: nothing can be written beside it (it is in an archive or a pack)", directory );
		limen::stl::vector<limen::stl::string> report;
		limen::scene::current().process( [&]( limen::Entity* entity ) {
			if ( !limen::graph::instanceOf( *entity ) ) return;
			const auto uri = limen::graph::fileOf( *entity );
			if ( limen::io::directory( uri ) != directory ) return;
			const size_t count = limen::graph::bakeAmbient( *entity );
			report.emplace_back( FMT_FORMAT( "{}: {}", limen::io::filename( uri ), count ? FMT_FORMAT( "{} probes into {}", count, limen::io::filename( limen::graph::probesOf( uri ) ) ) : limen::stl::string( "none (no lightmaps baked, or none of its surfaces is lightmapped)" ) ) );
		});
		return limen::string::join( report, "; " );
	}
	// the grid a model is cut into at import (`graph.grid.size`: cells along x, y, z, each its own lightmap and draw; glTF and shapes only, Source and Dark
	// maps cut by the map); [1, 1, 1] if unset; the model is cut again once the field is let go (an import table edit)
	pod::Vector3ui gridOf( limen::Object& owner ) {
		const auto size = owner.hasComponent<limen::graph::Importer>() ? owner.getComponent<limen::graph::Importer>().grid.size : pod::Vector3ui{ 0, 0, 0 };
		return limen::vector::max( size, pod::Vector3ui{ 1, 1, 1 } );
	}
	void setGrid( size_t axis, uint32_t cells ) {
		auto* owner = ::bakeTarget();
		if ( !owner ) return;
		auto size = ::gridOf( *owner );
		size[axis] = std::max<uint32_t>( 1, cells );
		::set( *owner, { "metadata", "graph", "grid", "size" }, limen::vector::encode( size ) );
	}
	void syncBake() {
		::tableRows( ::bakeRows, "bake.settings", "bake." );
		const auto show = []( const char* name, const ext::json::Value& value ) { if ( auto* p = ::widget<limen::gui::Number>( name ) ) if ( !p->held && !p->typing() ) p->set( "value", value ); };
		if ( auto* owner = ::bakeTarget() ) {
			const auto grid = ::gridOf( *owner );
			ext::json::Value v;
			v = grid.x; show( "bake.grid.x", v ); v = grid.y; show( "bake.grid.y", v ); v = grid.z; show( "bake.grid.z", v );
		}
		if ( ::baking.baker ) {
			// limen::vfs::mtime, not limen::io::mtime, which caches the last answer
			bool complete = true;
			for ( size_t i = 0; i < ::baking.layers && complete; ++i ) complete = limen::vfs::mtime( limen::io::resolveURI( limen::string::replace( ::baking.output, "%i", FMT_FORMAT( "{}", i ) ) ) ) >= ::baking.started;
			auto* baker = ::inScene( ::baking.baker );
			if ( complete || !baker ) {
				if ( baker ) baker->queueDeletion();
				::baking.result = complete ? FMT_FORMAT( "baked {} lightmaps into {}: load the scene again to use them", ::baking.layers, ::baking.dir ) : limen::stl::string( "the bake was stopped (the scene went)" );
				::baking.reload = complete;
				::baking.baker = 0;
				if ( auto* owner = ::baking.restore ? ::inScene( ::baking.owner ) : NULL ) {
					limen::property::set( *owner, "graph.baking.enabled", ext::json::Value( ::baking.enabledBefore ) );
					// inactive again, as before the bake: setting `enabled` makes a baker active as it says, whatever its model's lightmaps
					auto* baker = owner->hasComponent<limen::BakingBehavior::State>() ? &owner->getComponent<limen::BakingBehavior::State>() : NULL;
					if ( baker && baker->active ) { baker->active = false; limen::graph::redraw( *owner ); }
				}
				::baking.restore = false;
			}
		}
		const bool busy = ::baking.baker != 0;
		if ( auto* p = ::widget<limen::gui::Label>( "bake.target" ) ) {
			auto* owner = ::bakeTarget();
			p->text = owner ? FMT_FORMAT( "Bakes {} ({})", owner->name(), limen::graph::fileOf( *owner ) ) : limen::stl::string( "Nothing in the scene to bake" );
		}
		if ( auto* p = ::widget<limen::gui::Label>( "bake.result" ) ) p->text = ::baking.result;
		if ( auto* p = ::widget( "bake.go" ) ) p->enabled = !busy;
		if ( auto* p = ::widget( "bake.reload" ) ) p->visible = ::baking.reload;
	}
	// Reload Scene, after a bake: saves, then loads the scene again; refused, its edits kept, while the save leaves any unsaved
	limen::stl::string reloadScene() {
		const auto saved = ::save();
		if ( ::toSave() > 0 ) return "not reloaded, the save left changes unsaved: " + limen::string::replace( saved, "\n", "; " );
		pod::payloads::sceneLoad payload;
		payload.scene = ::sceneName();
		if ( !limen::scene::scenes.empty() && limen::scene::current().hasComponent<limen::SceneBehavior::State>() ) payload.map = limen::scene::current().getComponent<limen::SceneBehavior::State>().map;
		::baking.reload = false;
		::baking.result.clear();
		limen::hook::call( "game:Scene.Load", payload );
		return FMT_FORMAT( "{}; loading {} again", limen::string::replace( saved, "\n", "; " ), ::sceneName() );
	}

	// the Assets tab: mounted content (data/, addons, packs) to add at the pivot like the bar's Add: prefabs (entities/, imported), models (models/: glTF,
	// packs, loose exports), and game models, which spawn as the spawn menu's do: held, with a fitted box body of their own mass
	struct { int kind = -1; limen::stl::string filter; limen::stl::vector<limen::stl::string> all; } assets;
	void listAssets( int kind ) {
		auto& all = ::assets.all;
		all.clear();
		if ( kind == 0 ) {
			for ( const auto& file : limen::vfs::list( "ent://", ".json", true ) ) if ( !file.starts_with( "gui/" ) && !file.starts_with( "test/" ) ) all.emplace_back( "/" + file );
			for ( const auto& file : limen::vfs::list( "ent://", ".pack", true ) ) all.emplace_back( "ent://" + file ); // exported prefabs
		} else if ( kind == 1 ) {
			for ( const auto& file : limen::vfs::list( "mdl://", "", true ) ) {
				const auto extension = limen::string::lowercase( limen::io::extension( file, -1 ) );
				if ( extension == "glb" || extension == "gltf" || extension == "pack" || file.ends_with( "/graph.json" ) ) all.emplace_back( "mdl://" + file );
			}
		} else if ( kind == 2 ) {
			for ( const auto& file : limen::vfs::list( "valve://models/", "mdl", true ) ) all.emplace_back( "valve://" + file );
		} else if ( kind == 3 ) {
			// what the mapper paints faces with: a material pack or folder, or an image
			for ( const auto& file : limen::vfs::list( "tex://", "", true ) ) {
				const auto extension = limen::string::lowercase( limen::io::extension( file, -1 ) );
				if ( limen::io::filename( file ) == "material.bin" ) { auto folder = limen::io::directory( file ); while ( folder.ends_with( "/" ) ) folder.pop_back(); all.emplace_back( "tex://" + folder ); }
				else if ( extension == "pack" || ( ( extension == "png" || extension == "jpg" || extension == "tga" ) && !file.ends_with( ".dtex.png" ) ) ) all.emplace_back( "tex://" + file );
			}
		}
		std::sort( all.begin(), all.end() );
		all.erase( std::unique( all.begin(), all.end() ), all.end() );
	}
	limen::stl::string addModel( const limen::stl::string& uri, bool mounted );
	limen::stl::string addAsset( const limen::stl::string& uri ) {
		if ( ::assets.kind == 3 ) { // a material for the mapper to paint with
			::mapper.material = uri;
			if ( !::mapper.on ) ::mapMode( true );
			return FMT_FORMAT( "painting with {}: Shift+click a mapped face (with Ctrl, its object's every face)", uri );
		}
		if ( ::assets.kind == 0 ) return ::addTemplate( uri );
		return ::addModel( uri, ::assets.kind == 2 );
	}
	// adds an entity that loads a model file, from `/model.json`; `mounted`: a game model, holdable, keyed by its file, with a box body
	limen::stl::string addModel( const limen::stl::string& uri, bool mounted ) {
		limen::description::Builder added;
		added.name( limen::io::basename( uri.ends_with( "/graph.json" ) ? limen::io::directory( uri ) : uri ) ).prefab( limen::io::resolveURI( "/model.json" ) ).asset( uri );
		added.set( "graph.baking.enabled", false ); // baked from the Bake tab, as the map is
		if ( mounted ) {
			added.set( "graph.key", uri ).set( "holdable", true );
			added.set( "physics.type", (uint8_t) limen::ObjectBehavior::OBB ).set( "physics.mass", 25.0f ).set( "physics.model mass", true );
		}
		added.position( ::orbit.pivot ).orientation( { 0, 0, 0, 1 } ).scale( { 1, 1, 1 } );
		for ( const auto& message : added.report().messages ) LIMEN_MSG_WARNING( "the add of {}: {}", uri, message );
		auto* entity = ::add( added.build() );
		return entity ? FMT_FORMAT( "added {} ({})", entity->name(), entity->uid() ) : limen::stl::string( "error: it could not be made" );
	}
	void syncAssets() {
		auto* list = ::widget<limen::gui::List>( "assets.list" );
		auto* kindOf = ::widget<limen::gui::Dropdown>( "assets.kind" );
		auto* filter = ::widget<limen::gui::Entry>( "assets.filter" );
		auto* page = ::widget( "assetsPage" );
		if ( !list || !kindOf || !filter || !page || !page->visible ) return; // built only while visible: game models number thousands
		if ( kindOf->chosen < 0 ) kindOf->choose( 0, false );
		const int kind = kindOf->chosen;
		if ( kind == ::assets.kind && filter->text == ::assets.filter ) return;
		if ( kind != ::assets.kind ) ::listAssets( kind );
		::assets.kind = kind;
		::assets.filter = filter->text;
		const auto needle = limen::string::lowercase( filter->text );
		ext::json::Value items = ext::json::array();
		size_t count = 0;
		for ( const auto& uri : ::assets.all ) {
			if ( !needle.empty() && limen::string::lowercase( uri ).find( needle ) == limen::stl::string::npos ) continue;
			if ( ++count > 1000 ) break; // enough to choose from; the filter finds the rest
			ext::json::Value row; row["text"] = uri.substr( uri.find( "://" ) == limen::stl::string::npos ? 0 : uri.find( "://" ) + 3 ); row["value"] = uri;
			items.emplace_back( row );
		}
		list->set( "items", items );
	}

	// the Export tab: the scene's exporter settings (metadata `exporter`, saved like any change), used for every model it loads

	// the Stream tab: the scene's streaming settings (`regions.*`, limen::WorldRegionBehavior's table, which every scene has; saved like any change), and
	// what is loaded now
	Rows streamRows;
	struct { double at = 0; limen::stl::string text; } streamStatus;
	void syncStream() {
		::tableRows( ::streamRows, "stream.settings", "regions." );
		// what is loaded now, from the console's `regions`; once a second while visible
		auto* page = ::widget( "streamPage" );
		if ( page && page->visible && limen::time::current - ::streamStatus.at > 1.0 ) {
			::streamStatus.at = limen::time::current;
			auto output = limen::console::execute( "regions" );
			const auto line = output.find( '\n' );
			::streamStatus.text = limen::string::replace( output.substr( 0, line ), " ", "\n" );
		}
		if ( auto* p = ::widget<limen::gui::Label>( "stream.status" ) ) p->text = ::streamStatus.text;
	}
	limen::stl::string exportResult;
	int exportPending = 0; // 1: the scene, 2: the selection as a prefab
	// converts data/ content no scene names (a script's sounds, a menu's images) to Dreamcast formats in cache://, which a disc is staged from
	limen::stl::string convertBase() {
		const size_t sounds = limen::asset::convertAll( "snd://" ), images = limen::asset::convertAll( "tex://" );
		const size_t descriptions = limen::description::convertAll( "ent://" ) + limen::description::convertAll( "scene://" );
		return FMT_FORMAT( "{} sounds, {} images and {} descriptions of data/ as the Dreamcast reads them (in cache://, for the disc)", sounds, images, descriptions );
	}
	// the scene's exporter (`exporter.*`, the Export tab's rows), applied over each model's own
	limen::graph::Exporter sceneExporter() {
		const auto bound = limen::property::find( limen::scene::current(), "exporter.pack" );
		return bound.binding && bound.object && bound.binding->table == &limen::graph::Exporter::properties() ? *(const limen::graph::Exporter*) bound.object : limen::graph::Exporter{};
	}
	// a copy written one way: into a pack being built, or a path
	limen::graph::Exporter exporterTo( limen::graph::Exporter exporter, bool pack, const limen::stl::string& into, const limen::stl::string& path ) {
		exporter.pack = pack;
		exporter.into = into;
		exporter.path = into.empty() ? path : limen::stl::string();
		return exporter;
	}
	// the pages a name of %i for the page names (a lightmap's), each in any form of its extension (a .png's .dtex too)
	limen::stl::vector<limen::stl::string> pagesOf( const limen::stl::string& pattern ) {
		limen::stl::vector<limen::stl::string> pages;
		const auto folder = ::directoryOf( pattern );
		const auto number = pattern.find( "%i", folder.size() );
		if ( number == limen::stl::string::npos ) return pages;
		const auto head = pattern.substr( folder.size(), number - folder.size() ), tail = pattern.substr( number + 2 );
		const auto stem = tail.substr( 0, tail.rfind( '.' ) ) + ".";
		limen::stl::string prefix, relative;
		limen::io::splitUri( folder, prefix, relative );
		for ( const auto& f : limen::vfs::list( folder, "", false ) ) {
			const auto name = limen::io::filename( f );
			size_t digits = head.size();
			while ( digits < name.size() && std::isdigit( (unsigned char) name[digits] ) ) ++digits;
			if ( name.starts_with( head ) && digits > head.size() && name.compare( digits, stem.size(), stem ) == 0 ) pages.emplace_back( prefix + f );
		}
		return pages;
	}
	// a description whose assets that load `from` load `to` instead, its inline entities' and node deltas' too
	void referTo( limen::description::Description& d, const limen::stl::string& from, const limen::stl::string& to ) {
		for ( auto& asset : d.assets ) if ( limen::io::normalize( asset.uri ) == from ) asset.uri = to;
		for ( auto& entity : d.entities ) ::referTo( entity, from, to );
		for ( auto& delta : d.deltas ) ::referTo( delta, from, to );
	}
	// exports the scene into its pack, limen::pack::ofScene (its own map's export, else scene://<name>.pack): the scene's own files it reads, with their
	// edits, in its folder's layout, and the map's graph at the root when a file the pack holds loads it, referring to it as that graph; not the player,
	// which the scene spawns
	limen::stl::string exportScene() {
		auto& scene = limen::scene::current();
		const auto exporter = ::sceneExporter();
		const bool packed = exporter.pack, everything = exporter.everything;
		const auto sceneFile = scene.hasComponent<limen::ObjectBehavior::State>() ? scene.getComponent<limen::ObjectBehavior::State>().system.filename : limen::stl::string( "" );
		const auto folder = ::directoryOf( sceneFile );
		if ( folder.empty() ) return "not exported: the scene has no file";
		// its map: the scene's own instance, else the mapper's, else the first it loads
		limen::Object* map = limen::graph::instanceOf( scene ) ? &scene : ::findMap();
		if ( !map ) scene.process( [&]( limen::Entity* e ) { if ( !map && e != &scene.getPlayer() && limen::graph::instanceOf( *e ) ) map = &e->as<limen::Object>(); } );
		limen::stl::string source;
		if ( map ) {
			auto list = limen::graph::sourcesOf( *map );
			if ( list.empty() ) list = limen::graph::exportsOf( *map );
			if ( !list.empty() ) source = list.front();
		}
		limen::stl::string name = scene.hasComponent<limen::SceneBehavior::State>() ? scene.getComponent<limen::SceneBehavior::State>().name : limen::stl::string( "" );
		if ( limen::string::lowercase( name ).ends_with( ".pack" ) ) name.resize( name.size() - 5 );
		if ( source.empty() && !packed ) return "not exported: a scene with no map is its own folder (Save writes it)";
		const auto file = limen::pack::ofScene( name, folder, source, packed, ::packOf() );
		if ( file.empty() ) return "not exported: the scene has no name";
		if ( !packed && ::directoryOf( file ) == folder ) return "not exported: unpacked, a scene whose map is another's is its own folder (Save writes it)";
		const auto out = packed ? limen::stl::string() : ::directoryOf( file );

		static size_t serial = 0;
		const auto uri = FMT_FORMAT( "scene{}://", serial++ );
		auto collector = std::make_shared<limen::pack::Collector>();
		const auto collecting = packed ? limen::vfs::mount( limen::pack::collect( uri, collector ) ).hash : 0;
		const auto into = packed ? uri : out;
		limen::stl::vector<limen::stl::string> lines;
		const auto put = [&]( const limen::stl::string& path, const void* data, size_t size, limen::pack::Format format ) {
			if ( !packed ) return limen::io::write( out + path, data, size ) == size;
			const bool metadata = format == limen::pack::Format::JSON || format == limen::pack::Format::MSGPACK;
			std::lock_guard<std::mutex> lock( collector->mutex );
			return collector->writer.put( path, data, size, format, metadata ? limen::pack::Compression::LZ4 : limen::pack::Compression::NONE, "", path.ends_with( ".bin" ) ? limen::pack::flags::RANGED : 0 );
		};

		// the map into the pack: exported from its source when it is loadable here, else its existing export copied
		const auto embedMap = [&]{
			const auto extension = limen::string::lowercase( limen::io::extension( source, -1 ) );
			const bool exported = extension == "pack" || limen::io::filename( source ).starts_with( "graph." );
			const auto* loader = limen::asset::loaderOf( source );
			if ( !exported && loader && limen::vfs::priorityOf( source ) != INT_MIN ) {
				const auto with = ::exporterTo( exporter, false, packed ? into : limen::stl::string(), limen::asset::exportOf( source, true ) );
				if ( limen::graph::exportFrom( source, limen::graph::descriptionOf( *map ), with ).empty() ) lines.emplace_back( FMT_FORMAT( "{}: not exported", source ) );
				// its lightmaps, beside its source on disk: its own pages, not other models', named as its graph reads them where it is exported to (a
				// default name is its file's: lightmap.<source>.0.png is the pack's lightmap.world.0.png)
				if ( limen::vfs::isPhysical( source ) ) {
					const auto own = limen::io::filename( limen::graph::lightmapsOf( *map ) );
					auto readAs = limen::graph::lightmapsOf( *map, packed ? file + "/graph.json" : out + "graph.json" );
					if ( readAs.starts_with( "./" ) ) readAs.erase( 0, 2 );
					const auto ownHead = own.substr( 0, own.find( "%i" ) ), readHead = readAs.substr( 0, readAs.find( "%i" ) );
					for ( const auto& page : ::pagesOf( limen::io::directory( source ) + own ) ) {
						const auto lightmap = readHead + limen::io::filename( page ).substr( ownHead.size() );
						limen::stl::vector<uint8_t> bytes;
						if ( limen::vfs::read( page, bytes ) ) put( lightmap, bytes.data(), bytes.size(), limen::pack::nameOf( lightmap ).format );
					}
				}
			} else if ( const auto from = ::directoryOf( source ); packed || from != out ) {
				// an existing export: its files, from its folder or pack (the pack a graph in one is read from: the scene's own, loaded from it)
				const auto inPackAt = source.find( ".pack/" );
				const auto packFile = extension == "pack" ? source : inPackAt != limen::stl::string::npos ? source.substr( 0, inPackAt + 5 ) : limen::stl::string();
				if ( !packFile.empty() ) {
					const auto reader = limen::pack::containerOf( packFile );
					limen::stl::vector<uint8_t> bytes;
					if ( reader ) for ( const auto& entry : reader->entries() ) {
						if ( entry.path == "pack.json" || !reader->read( entry, bytes ) ) continue;
						if ( packed ) {
							// JSON entries, descriptions or the graph's, packed as native bytes
							auto format = entry.format;
							if ( format == limen::pack::Format::JSON || format == limen::pack::Format::MSGPACK ) {
								ext::json::Value json;
								ext::json::DecodingSettings settings;
								settings.encoding = format == limen::pack::Format::MSGPACK ? "msgpack" : "json";
								ext::json::decode( json, bytes, settings );
								limen::stl::vector<uint8_t> native;
								if ( limen::pack::encodeJson( entry.path, json, packFile + "/" + entry.path, native ) ) { bytes = std::move( native ); format = limen::pack::Format::NATIVE; }
							}
							std::lock_guard<std::mutex> lock( collector->mutex );
							collector->writer.put( entry.path, bytes.data(), bytes.size(), format, entry.compression == limen::pack::Compression::NONE || format == limen::pack::Format::NATIVE ? limen::pack::Compression::NONE : limen::pack::Compression::LZ4, entry.variant, entry.flags );
						} else put( limen::pack::looseOf( entry.path, entry.variant ), bytes.data(), bytes.size(), entry.format );
					}
					else lines.emplace_back( FMT_FORMAT( "{}: could not be read", packFile ) );
				} else if ( packed ) {
					std::lock_guard<std::mutex> lock( collector->mutex );
					collector->writer.addFolder( from );
				} else {
					limen::stl::string prefix, relative;
					limen::io::splitUri( from, prefix, relative );
					for ( const auto& f : limen::vfs::list( from, "", true ) ) {
						limen::stl::vector<uint8_t> bytes;
						if ( limen::vfs::read( prefix + f, bytes ) ) limen::io::write( out + ( prefix + f ).substr( from.size() ), bytes.data(), bytes.size() );
					}
				}
			}
		};

		// what the scene reads: its own files (in its folder: the scene file, the player it spawns, what they name), its own models (exported beside where
		// they sit in it), and whatever those, entity descriptions and model nodes name: imports, child files, assets, and what their file properties
		// name (limen::property::Property::files); a description goes into a pack as bytes, into a folder as JSON
		limen::stl::unordered_map<limen::stl::string, Unsaved> changed;
		const auto unsaved = ::save( &changed );
		for ( const auto& line : limen::string::split( unsaved, "\n" ) ) if ( line.find( "not saved" ) != limen::stl::string::npos ) lines.emplace_back( line );
		const auto inFolder = [&]( const limen::stl::string& f ) { return limen::io::normalize( f ).starts_with( limen::io::normalize( folder ) ); };
		const auto mapSource = limen::io::normalize( source );
		limen::stl::vector<limen::stl::string> files{ sceneFile }, ownModels, uses;
		limen::stl::unordered_set<limen::stl::string> descriptions{ sceneFile };
		if ( limen::vfs::exists( folder + "player.json" ) ) { files.emplace_back( folder + "player.json" ); descriptions.insert( folder + "player.json" ); }
		limen::stl::unordered_set<limen::stl::string> mapUsers; // the files that load the map, which the export's graph.json stands for in those it holds
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> namedBy; // asset -> first file that loads it, for its description when none of it is spawned
		// a reference, resolved: the map noted, a lightmap's pages each, an entry of another
		// pack its pack, else a file there listed as the scene's own, its own model, or one it uses
		const std::function<void( const limen::stl::string&, const limen::stl::string&, bool )> reference = [&]( const limen::stl::string& uri, const limen::stl::string& from, bool description ) {
			if ( uri.empty() || uri.size() > 512 ) return;
			// the file named, not the form the renderer draws best (a pack holds each form: an image and its Dreamcast variant), else the form there is
			auto at = limen::io::normalize( limen::io::locate( uri ) );
			if ( !limen::vfs::exists( at ) ) at = limen::io::normalize( limen::io::resolveURI( uri ) );
			if ( !source.empty() && at == mapSource ) { if ( !from.empty() ) mapUsers.insert( from ); return; }
			if ( !::inPack( at ).empty() || ( !packed && at.starts_with( ::directoryOf( file ) ) ) ) return;
			if ( at.find( "%i" ) != limen::stl::string::npos ) { for ( const auto& page : ::pagesOf( at ) ) reference( page, from, false ); return; }
			if ( const auto in = at.find( ".pack/" ); in != limen::stl::string::npos ) { at.resize( in + 5 ); description = false; } // an exported prefab's description
			if ( !limen::vfs::exists( at ) ) return;
			const auto* loader = limen::asset::loaderOf( at );
			const bool model = loader && loader->type == limen::asset::Type::GRAPH && !limen::io::filename( at ).starts_with( "graph." ) && limen::string::lowercase( limen::io::extension( at, -1 ) ) != "pack";
			auto& list = !inFolder( at ) ? uses : model ? ownModels : files;
			if ( std::find( list.begin(), list.end(), at ) == list.end() ) list.emplace_back( at );
			if ( description && !model ) descriptions.insert( at );
		};
		// a file a property names, resolved against `root` (a JSON one a description, as an asset's is)
		const auto named = [&]( const limen::stl::string& name, const limen::stl::string& root, const limen::stl::string& from ) {
			const auto uri = name.empty() ? name : limen::io::locate( name, root );
			reference( uri, from, limen::string::lowercase( limen::io::extension( uri, -1 ) ) == "json" );
		};
		// what a description names: its imports and child files, as descriptions, its assets, and its file properties' files resolved against `root`,
		// its file's folder; its node deltas' and inline entities' too
		const std::function<void( const limen::description::Description&, const limen::stl::string&, const limen::stl::string& )> walk = [&]( const limen::description::Description& d, const limen::stl::string& root, const limen::stl::string& from ) {
			for ( const auto* prefab : d.prefabs ) if ( prefab ) reference( prefab->source, from, true );
			for ( const auto& child : d.children ) reference( child.file, from, true );
			for ( const auto& asset : d.assets ) {
				reference( asset.uri, from, false );
				if ( !from.empty() ) namedBy.emplace( limen::io::normalize( asset.uri ), from );
			}
			limen::description::filesOf( d.values, [&]( const limen::stl::string& name ) { named( name, root, from ); } );
			for ( const auto& delta : d.deltas ) walk( delta, root, from );
			for ( const auto& entity : d.entities ) walk( entity, root, from );
		};
		// a file's description as a save would leave it, else as read; NULL for none
		const auto describedOf = [&]( const limen::stl::string& f ) -> const limen::description::Description* {
			if ( const auto it = changed.find( f ); it != changed.end() && it->second.description ) return it->second.description.get();
			return limen::description::load( f );
		};
		scene.process( [&]( limen::Entity* e ) {
			auto& entity = e->as<limen::Object>();
			const auto root = entity.hasComponent<limen::ObjectBehavior::State>() ? entity.getComponent<limen::ObjectBehavior::State>().system.root : limen::stl::string();
			// a layer read from a file is walked as that file, unless the file is in the scene's pack; one of no file (a node's delta, code's) as its
			// entity resolves it
			if ( const auto* origin = limen::description::originOf( entity ) ) for ( const auto* layer : origin->layers() ) if ( layer ) {
				if ( !layer->source.empty() && ::inPack( layer->source ).empty() ) reference( layer->source, "", true );
				else walk( *layer, layer->source.empty() ? root : limen::io::directory( layer->source ), "" );
			}
			// its scripts' file properties, as they hold them (their keys are kept for them as JSON, read through the tables they declare)
			if ( auto* declarations = limen::property::declarationsOf( entity ) ) for ( auto& values : declarations->tables ) if ( values.declared ) {
				for ( const auto& property : values.declared->table.properties ) limen::property::filesIn( property, property.in( values.object() ), [&]( const limen::stl::string& name ) { named( name, root, "" ); } );
			}
			if ( !limen::graph::instanceOf( entity ) ) return;
			for ( const auto& node : limen::graph::modelOf( entity ).nodes ) if ( node.description ) walk( *node.description, root, "" );
		});
		// what the descriptions it reads name in turn
		limen::stl::unordered_set<limen::stl::string> walked;
		for ( bool more = true; more; ) {
			more = false;
			for ( const auto* list : { &files, &uses } ) for ( size_t i = 0; i < list->size(); ++i ) {
				const auto f = ( *list )[i];
				if ( !descriptions.count( f ) || !walked.insert( f ).second ) continue;
				if ( const auto* d = describedOf( f ) ) walk( *d, limen::io::directory( f ), f );
				more = true;
			}
		}
		// the map in the pack when a file it holds loads it (the scene's own, or with `everything` any), or the scene is read from this pack; else, from a
		// mount outside data/, exported to data/ beside where its source is laid out, as other models are; data/'s own is read where it is
		const bool embedded = !source.empty() && ( std::any_of( mapUsers.begin(), mapUsers.end(), [&]( const limen::stl::string& f ) { return everything || inFolder( f ); } ) || !::inPack( source ).empty() || source.starts_with( file + "/" ) );
		if ( embedded ) embedMap();
		else if ( !source.empty() && limen::vfs::layoutOf( source ).empty() ) {
			const auto to = limen::graph::exportFrom( source, limen::graph::descriptionOf( *map ), ::exporterTo( exporter, packed, limen::stl::string(), limen::asset::exportOf( source, true ) ) );
			lines.emplace_back( to.empty() ? FMT_FORMAT( "{}: not exported", source ) : "  " + to );
		}
		// a description goes into a pack as bytes, into a folder as its text, a reference of it to the map made the export's graph.json; anything else as is
		const auto write = [&]( const limen::stl::string& f, const limen::stl::string& path, limen::stl::string text ) {
			const bool json = limen::pack::nameOf( path ).format == limen::pack::Format::JSON;
			if ( !packed || !json ) {
				// its text patched as a save patches it, its layout and comments kept
				if ( const auto* described = json && embedded && mapUsers.count( f ) ? describedOf( f ) : NULL ) {
					auto mapped = *described;
					::referTo( mapped, mapSource, out + "graph.json" ); // the folder's own, wherever the file is in it
					ext::json::Value parsed;
					ext::json::decode( parsed, text );
					auto before = limen::description::toJson( *described ), after = limen::description::toJson( mapped );
					if ( !::shapeLike( before, parsed, limen::io::directory( f ) ) || !::shapeLike( after, parsed, limen::io::directory( f ) ) || !limen::editor::patchChanges( text, before, after ) ) lines.emplace_back( FMT_FORMAT( "{}: its map not referred to as graph.json", f ) );
				}
				return put( path, text.data(), text.size(), limen::pack::nameOf( path ).format );
			}
			// a file not referenced as a description still packs as bytes if all of it parses as one; else it is JSON a script reads
			bool description = descriptions.count( f ) > 0;
			if ( !description ) {
				ext::json::Value document;
				ext::json::decode( document, text );
				limen::description::Report report;
				description = ext::json::isObject( document ) && !document.empty() && [&]{ limen::description::fromJson( document, f, "", &report ); return report.unclaimed.empty() && report.messages.empty(); }();
			}
			const auto* described = description ? describedOf( f ) : NULL;
			if ( !described ) return put( path, text.data(), text.size(), limen::pack::Format::JSON );
			auto mapped = *described;
			if ( embedded && mapUsers.count( f ) ) ::referTo( mapped, mapSource, file + "/graph.json" ); // the pack's own, as the pack is read where the scene's folder is
			const auto bytes = limen::description::toStream( mapped );
			std::lock_guard<std::mutex> lock( collector->mutex );
			return collector->writer.put( path, bytes.data(), bytes.size(), limen::pack::Format::NATIVE );
		};
		const auto textOf = [&]( const limen::stl::string& f, limen::stl::string& text ) {
			if ( auto it = changed.find( f ); it != changed.end() ) { text = it->second.text; return true; }
			limen::stl::vector<uint8_t> bytes;
			if ( !limen::vfs::read( f, bytes ) ) { lines.emplace_back( FMT_FORMAT( "{} could not be read", f ) ); return false; }
			text.assign( bytes.begin(), bytes.end() );
			return true;
		};
		size_t count = 0, models = 0, others = 0;
		for ( const auto& f : files ) if ( limen::stl::string text; textOf( f, text ) && write( f, f.substr( folder.size() ), text ) ) ++count;
		const auto descriptionOf = [&]( const limen::stl::string& uri ) {
			limen::stl::vector<std::shared_ptr<const limen::description::Description>> out;
			bool found = false;
			scene.process( [&]( limen::Entity* e ) {
				if ( found || !limen::graph::instanceOf( *e ) ) return;
				const auto sources = limen::graph::sourcesOf( e->as<limen::Object>() );
				if ( std::find( sources.begin(), sources.end(), uri ) != sources.end() ) { out = limen::graph::descriptionOf( e->as<limen::Object>() ); found = true; }
			});
			// none spawned (a delayed asset, or its region unloaded): the loading file's description, not the template's defaults
			if ( !found ) if ( const auto file = namedBy.find( uri ); file != namedBy.end() ) out = limen::graph::descriptionOf( file->second );
			return out;
		};
		for ( const auto& at : ownModels ) {
			const auto relative = at.substr( folder.size() );
			const auto with = ::exporterTo( exporter, false, packed ? into + ::directoryOf( limen::asset::exportLayoutOf( "data://" + relative, false ) ) : limen::stl::string(), out + limen::asset::exportLayoutOf( "data://" + relative, true ) );
			if ( limen::graph::exportFrom( at, descriptionOf( at ), with ).empty() ) lines.emplace_back( FMT_FORMAT( "{}: not exported", at ) ); else ++models;
		}
		// everything else: with `everything`, in data/'s export layout (models exported, files as is); otherwise game-archive files are written to data/,
		// where data/'s own already are
		for ( const auto& at : uses ) {
			const bool mounted = limen::vfs::layoutOf( at ).empty();
			if ( !everything && !mounted ) continue;
			const auto* loader = limen::asset::loaderOf( at );
			if ( loader && loader->type == limen::asset::Type::GRAPH ) {
				const auto with = ::exporterTo( exporter, everything ? false : packed, everything && packed ? into + ::directoryOf( limen::asset::exportLayoutOf( at, false ) ) : limen::stl::string(), everything ? out + limen::asset::exportLayoutOf( at, true ) : limen::asset::exportOf( at, true ) );
				const auto to = limen::graph::exportFrom( at, descriptionOf( at ), with );
				if ( to.empty() ) lines.emplace_back( FMT_FORMAT( "{}: not exported", at ) );
				else { ++models; if ( !everything ) lines.emplace_back( "  " + to ); }
				continue;
			}
			limen::stl::string text;
			if ( !textOf( at, text ) ) continue;
			if ( everything ) write( at, limen::asset::exportLayoutOf( at ), text );
			else {
				limen::io::write( limen::asset::exportOf( at ), text.data(), text.size() );
				lines.emplace_back( "  " + limen::asset::exportOf( at ) );
			}
			++others;
		}

		limen::pack::Manifest manifest;
		manifest.name = name;
		manifest.scene = files.front(); // its file in its folder, where the pack is read as it is loaded
		if ( embedded ) manifest.root = "graph.json";
		if ( packed ) {
			const auto bytes = limen::pack::bytesOf( manifest );
			put( "pack.json", bytes.data(), bytes.size(), limen::pack::Format::NATIVE );
			limen::vfs::unmount( collecting );
			if ( !limen::pack::replace( file, collector->writer ) ) lines.insert( lines.begin(), FMT_FORMAT( "{} could not be written", file ) );
		} else {
			const auto text = limen::pack::jsonOf( manifest );
			put( "pack.json", text.data(), text.size(), limen::pack::Format::JSON );
		}
		lines.insert( lines.begin(), FMT_FORMAT( "{}: {} scene files{}, {} models, {} other files{}", file, count, embedded ? ", its map" : "", models, others, everything ? "" : " written to data/" ) );
		limen::stl::string result;
		for ( const auto& line : lines ) result += ( result.empty() ? "" : "\n" ) + line;
		return result;
	}
	// exports the selection as a prefab, entities/prefabs/<name>.pack, added like any prefab (the Assets tab, `editor add`): its current description (its
	// file entry, an added one's, or its file's, with its edits and its children in that file), without its placement; references stay valid since a
	// description's names are absolute; its models are exported as the Export tab does, each its own file beside its source, referenced, not embedded
	limen::stl::string exportPrefab( limen::stl::string folder = "ent://prefabs/" ) {
		if ( !folder.empty() && folder.back() != '/' ) folder += '/';
		auto* chosen = ::selection();
		auto& scene = limen::scene::current();
		if ( !chosen || chosen == &scene || chosen == ::cameraEntity || chosen == &scene.getPlayer() ) return "nothing to export: select what is to be a prefab";
		limen::Object* owner = NULL; int32_t index = -1;
		if ( ::nodeOf( *chosen, owner, index ) ) return FMT_FORMAT( "{} is not exported: it is a node of its graph", chosen->name() );
		const auto key = ::keyOf( *chosen );
		const auto* origin = limen::description::originOf( *chosen );
		limen::description::Description prefab;
		limen::stl::string from, inFile;
		limen::stl::vector<limen::stl::string> at;
		if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, inFile, at ) ) {
			// a file entity, added ones too: its entry, with its descendants in that file as the prefab's entities, direct children parented to the prefab
			if ( at.size() != 1 ) return FMT_FORMAT( "{} is not exported: it is of its instance's prefab (export the instance)", chosen->name() );
			prefab = *origin->description;
			prefab.parent = {};
			if ( const auto* file = limen::description::load( inFile ) ) {
				limen::stl::vector<limen::description::Id> under = { origin->description->id };
				for ( size_t n = 0; n < under.size(); ++n ) for ( const auto& e : file->entities ) {
					if ( e.parent != under[n] ) continue;
					auto& copy = prefab.entities.emplace_back( e );
					if ( n == 0 ) copy.parent = {};
					under.emplace_back( e.id );
				}
				std::stable_sort( prefab.entities.begin(), prefab.entities.end(), []( const limen::description::Description& a, const limen::description::Description& b ) { return a.id < b.id; } );
			}
			if ( origin->scope.empty() ) from = inFile;
		} else {
			from = ::sourceOf( *chosen );
			const auto* fileDescription = from.empty() ? NULL : limen::description::load( from );
			if ( !fileDescription ) return FMT_FORMAT( "{} is not exported: it has no file (made by the game)", chosen->name() );
			prefab = *fileDescription;
		}
		prefab.id = {};
		// its edits, from the live values, scripts' and its nodes' included
		if ( auto it = ::edits.find( key ); it != ::edits.end() ) { ::putProperties( prefab, *chosen, it->second.sets() ); ::putProperties( prefab, *chosen, it->second.reset, false ); }
		::putNodeEdits( prefab, *chosen );
		prefab.transformSet = 0; // placed where it is added
		prefab.anchor = "";
		// its models, each a file of its own
		const auto exporter = ::sceneExporter();
		const auto graph = limen::graph::descriptionOf( *chosen );
		limen::stl::vector<limen::stl::string> models;
		if ( limen::graph::instanceOf( *chosen ) ) for ( const auto& source : limen::graph::sourcesOf( *chosen ) ) {
			const auto to = limen::graph::exportFrom( source, graph, exporter );
			models.emplace_back( to.empty() ? FMT_FORMAT( "{} (not exported)", source ) : to );
		}
		// the prefab: one pack whose root is the description
		auto stem = ::stemOf( from.empty() ? chosen->name() : from );
		const auto name = !prefab.name.empty() ? prefab.name : chosen->name();
		if ( !name.empty() ) { stem = name; for ( auto& c : stem ) c = std::isalnum( (unsigned char) c ) || c == '-' ? (char) std::tolower( (unsigned char) c ) : '_'; }
		limen::pack::Writer writer;
		const auto file = folder + stem + ".pack";
		prefab.source = file + "/" + stem + ".json"; // its children resolve relative to this
		writer.add( stem + ".json", limen::description::toStream( prefab ), limen::pack::Format::NATIVE, limen::pack::Compression::NONE, "", limen::pack::flags::PREFAB );
		limen::pack::Manifest manifest;
		manifest.name = name;
		manifest.root = stem + ".json";
		writer.add( "pack.json", limen::pack::bytesOf( manifest ), limen::pack::Format::NATIVE );
		limen::io::mkdir( folder );
		if ( !writer.write( file ) ) return FMT_FORMAT( "{} could not be written", file );
		limen::stl::string out = FMT_FORMAT( "{} exported as {} (add it from the Assets tab, or `editor add {}`)", chosen->name(), file, file );
		for ( const auto& m : models ) out += "\n  " + m;
		return out;
	}
	void syncExport() {
		::tableRows( ::exportRows, "export.settings", "exporter.", { "exporter.pack", "exporter.everything" } );
		if ( auto* p = ::widget<limen::gui::Label>( "export.result" ) ) p->text = ::exportResult;
		if ( auto* p = ::widget( "export.go" ) ) p->enabled = !::exportPending;
		// runs a frame after the request so "exporting..." is drawn first
		if ( ::exportPending ) {
			if ( ::exportResult == "exporting..." ) { ::exportResult = ::exportPending == 2 ? ::exportPrefab() : ::exportScene(); ::exportPending = 0; }
			else ::exportResult = "exporting...";
		}
	}

	// the Settings tab: a section per settings block (limen::settings), a row per property like the inspector's; set as `set` does, kept in user.cfg, applied as
	// the setting says (at once, rebuilding the view or renderer, or at next launch); a change is set when its widget is released
	struct SettingRow { uint32_t id = 0, label = 0, reset = 0; limen::stl::string name; bool json = false; };
	struct { limen::stl::vector<SettingRow> rows; size_t signature = 0; limen::stl::string filter, result; limen::stl::map<limen::stl::string, ext::json::Value> pending; } settingsTab;
	limen::stl::string takesOf( limen::settings::Apply apply ) {
		switch ( apply ) {
			case limen::settings::Apply::VIEW: return "the view is made again";
			case limen::settings::Apply::RENDERER: return "the renderer is made again";
			case limen::settings::Apply::LAUNCH: return "it takes at the next launch";
			default: return "";
		}
	}
	void setSetting( const limen::stl::string& name, const ext::json::Value& value ) {
		const auto why = limen::settings::set( name, value );
		const auto* setting = limen::settings::find( name );
		const auto takes = setting ? ::takesOf( setting->apply ) : limen::stl::string();
		::settingsTab.result = !why.empty() ? "error: " + why : FMT_FORMAT( "{} = {}{}", name, limen::editor::dump( limen::settings::get( name ) ), takes.empty() ? "" : ": " + takes );
	}
	void settingRow( limen::gui::Panel& into, const limen::settings::Block& block, const limen::property::Property& property ) {
		using Kind = limen::property::Kind;
		const auto name = block.prefix.empty() ? property.name : block.prefix + "." + property.name;
		const auto value = limen::settings::get( name );
		const auto takes = ::takesOf( limen::settings::applyOf( property.changes ) );
		const auto tip = FMT_FORMAT( "{}{}{}: {}{}", property.description, property.description.empty() ? "" : " - ", name, property.codec->type, takes.empty() ? "" : " (" + takes + ")" );
		const auto reset = [name]{ limen::settings::reset( name ); ::settingsTab.result = FMT_FORMAT( "{} = {}: what ships", name, limen::editor::dump( limen::settings::get( name ) ) ); };
		auto* row = ::addPanel( into, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "menu": [ "Reset to default" ] })" );
		row->tooltip = tip;
		row->on( "menu", [reset]( limen::gui::Panel&, const limen::gui::Event& ) { reset(); } );
		auto* column = ::addPanel( *row, R"({ "dock": "left", "width": "45%" })" );
		auto* button = ::addPanel( *column, R"({ "kind": "button", "text": "x", "dock": "right", "width": 22, "margin": [ 2, 3, 4, 3 ] })" );
		button->tooltip = "Back to what ships: " + limen::editor::dump( limen::settings::fallback( name ) );
		button->on( "click", [reset]( limen::gui::Panel&, const limen::gui::Event& ) { reset(); } );
		auto* label = (limen::gui::Label*) ::addPanel( *column, R"({ "kind": "label", "dock": "fill", "clip": true })" );
		label->text = property.name;
		// a list or object other than a vector: edited as JSON text, set on Enter
		const auto kind = property.codec->kind;
		const bool json = ( kind == Kind::LIST || kind == Kind::OTHER ) && !::numbersOf( value ) && ( ext::json::isObject( value ) || ext::json::isArray( value ) || ext::json::isNull( value ) ) && !ext::json::isArray( property.values );
		const char* event = "submit";
		auto* widget = json ? ::addPanel( *row, R"({ "kind": "entry", "dock": "fill" })" ) : ::controlOf( *row, property, value, event );
		widget->name = "setting:" + name;
		if ( json ) ( (limen::gui::Entry*) widget )->text = ext::json::encode( value ); else ::display( *widget, value );
		::tipped( *widget, tip );
		if ( json ) widget->on( "submit", [name]( limen::gui::Panel& p, const limen::gui::Event& ) {
			ext::json::Value value;
			const auto text = ( (limen::gui::Entry&) p ).text;
			if ( !nlohmann::json::accept( text, true ) ) { ::settingsTab.result = "error: " + name + " is JSON"; return; }
			::setSetting( name, ext::json::decode( value, text ) );
		} );
		else if ( widget->kind == "dropdown" ) widget->on( "change", [name]( limen::gui::Panel& p, const limen::gui::Event& e ) {
			auto& items = ( (limen::gui::Dropdown&) p ).items;
			const int i = e.value.as<int>( -1 );
			if ( i >= 0 && i < (int) items.size() ) ::settingsTab.pending[name] = items[i];
		} );
		else if ( widget->kind != "label" ) widget->on( event, [name, kind]( limen::gui::Panel&, const limen::gui::Event& e ) {
			// an OTHER setting's text parses like a user.cfg line: JSON, else a bare word
			limen::stl::string key; ext::json::Value value;
			if ( !( kind == Kind::OTHER && e.value.is<limen::stl::string>() && limen::settings::parse( "_ " + e.value.as<limen::stl::string>(), key, value ) ) ) value = e.value;
			::settingsTab.pending[name] = value;
		} );
		::settingsTab.rows.push_back( { widget->id, label->id, button->id, name, json } );
	}
	void syncSettings() {
		auto* list = ::widget( "settings.list" );
		auto* page = ::widget( "settingsPage" );
		auto* filter = ::widget<limen::gui::Entry>( "settings.filter" );
		if ( !list || !page || !filter || !page->visible ) return;
		auto& shown = ::settingsTab;
		// pending changes apply on release; a dragged number is set when dropped
		if ( !::editing( list ) && !shown.pending.empty() ) {
			const auto pending = std::move( shown.pending );
			shown.pending.clear();
			for ( const auto& [ name, value ] : pending ) ::setSetting( name, value );
		}
		const auto blocks = limen::settings::blocks();
		size_t signature = std::hash<limen::stl::string>{}( filter->text );
		for ( const auto* block : blocks ) { ::mix( signature, (size_t) block->table ); ::mix( signature, (size_t) block->object ); }
		if ( signature != shown.signature && !::editing( list ) ) {
			shown.signature = signature;
			shown.rows.clear();
			list->clear();
			// a section per prefix, grouping its blocks; menu settings first
			limen::stl::map<limen::stl::string, limen::stl::vector<std::pair<const limen::settings::Block*, const limen::property::Property*>>> sections;
			for ( const auto* block : blocks ) for ( const auto& property : block->table->properties ) {
				const auto name = block->prefix.empty() ? property.name : block->prefix + "." + property.name;
				if ( filter->text.empty() || name.find( filter->text ) != limen::stl::string::npos ) sections[block->prefix].emplace_back( block, &property );
			}
			for ( auto& [ prefix, properties ] : sections ) {
				std::stable_partition( properties.begin(), properties.end(), []( const auto& p ) { return ( p.second->changes & limen::settings::MENU ) != 0; } );
				auto* section = (limen::gui::Section*) ::addPanel( *list, R"({ "kind": "section", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ] })" );
				section->title = prefix.empty() ? limen::stl::string( "(settings)" ) : prefix;
				const auto& backend = properties.front().first->backend;
				section->tooltip = backend.empty() ? limen::stl::string() : FMT_FORMAT( "{}'s own: a change that makes the renderer again does so only while it draws", backend );
				const auto at = "settings:" + section->title;
				section->open = !filter->text.empty() || ::openPaths.count( at ) > 0;
				section->on( "change", [at]( limen::gui::Panel&, const limen::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
				for ( const auto& [ block, property ] : properties ) ::settingRow( *section, *block, *property );
				section->arrange();
			}
			list->arrange();
		}
		if ( auto* p = ::widget<limen::gui::Label>( "settings.result" ) ) p->text = shown.result;
		for ( const auto& row : shown.rows ) {
			const auto value = limen::settings::get( row.name );
			const bool atDefault = value == limen::settings::fallback( row.name ) && !limen::settings::changed( row.name );
			if ( auto* p = limen::gui::find( row.label ) ) ( (limen::gui::Label*) p )->style.color = atDefault ? limen::gui::skinOf( *p ).dim : pod::Vector4f{};
			if ( auto* p = limen::gui::find( row.reset ) ) p->visible = !atDefault;
			auto* p = limen::gui::find( row.id );
			if ( !p || ::editing( p ) || shown.pending.count( row.name ) ) continue;
			if ( row.json ) ( (limen::gui::Entry*) p )->text = ext::json::encode( value );
			else ::display( *p, value );
		}
	}

	void buildGui() {
		::gui = new limen::gui::Root;
		::gui->panel = limen::gui::make( ::parsed( ::LAYOUT ) );
		const auto on = []( const char* name, const std::function<void()>& what ) { if ( auto* p = ::widget( name ) ) p->on( "click", [what]( limen::gui::Panel&, const limen::gui::Event& ) { what(); } ); };
		on( "play", []{ limen::physics::time::paused = !limen::physics::time::paused; limen::physics::time::steps = 0; } );
		on( "step", []{ ++limen::physics::time::steps; } );
		on( "save", []{ ::saveStatus = ::save(); } );
		on( "undo", []{ ::step( true ); } );
		on( "redo", []{ ::step( false ); } );
		on( "move", []{ ::gizmo.mode = limen::gizmo::Mode::MOVE; } );
		on( "rotate", []{ ::gizmo.mode = limen::gizmo::Mode::TURN; } );
		on( "scale", []{ ::gizmo.mode = limen::gizmo::Mode::SIZE; } );
		on( "space", []{ ::gizmo.space = ::gizmo.space == limen::gizmo::Space::WORLD ? limen::gizmo::Space::LOCAL : limen::gizmo::Space::WORLD; } );
		on( "look", []{ limen::settings::set( "engine.editor.selection", ext::json::Value( ::LOOK_NAMES[( (int) ::editorSettings.selection + 1 ) % 3] ), false ); } );
		on( "add", []{ if ( auto* p = ::widget( "add" ) ) ::addMenu( *p, p->drawn ); } );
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
		// the Map tab
		on( "map.on", []{ ::mapMode( !::mapper.on ); } );
		on( "map.object", []{ ::mapMode( true ); ::mapElement( 0 ); } );
		on( "map.vertex", []{ ::mapMode( true ); ::mapElement( 1 ); } );
		on( "map.edge", []{ ::mapMode( true ); ::mapElement( 2 ); } );
		on( "map.face", []{ ::mapMode( true ); ::mapElement( 3 ); } );
		if ( auto* p = ::widget( "map.step" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.step = std::clamp( e.value.as<float>( ::mapper.step ), 1.0f / 64.0f, 64.0f ); } );
		if ( auto* p = ::widget( "map.amount" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.amount = std::max( 0.0f, e.value.as<float>( ::mapper.amount ) ); } );
		if ( auto* p = ::widget( "map.slices.u" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.slices[0] = std::max( 1u, e.value.as<uint32_t>( 2 ) ); } );
		if ( auto* p = ::widget( "map.slices.v" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.slices[1] = std::max( 1u, e.value.as<uint32_t>( 2 ) ); } );
		for ( const char* op : { "push", "inset", "thicken", "bevel" } ) on( FMT_FORMAT( "map.{}", op ).c_str(), [op]{ ::saveStatus = ::mapShapeOp( op, {}, ::mapper.amount ); } );
		for ( const char* op : { "bridge", "grow", "shrink", "remove", "connect", "dissolve", "loop", "ring", "combine" } ) on( FMT_FORMAT( "map.{}", op ).c_str(), [op]{ ::saveStatus = ::mapShapeOp( op ); } );
		on( "map.slice", []{ ::saveStatus = ::mapShapeOp( "slice", { (float) ::mapper.slices[0], (float) ::mapper.slices[1], 0 } ); } );
		on( "map.split", []{ ::saveStatus = ::mapShapeOp( "split", {}, 0.5f ); } );
		on( "map.merge", []{ ::saveStatus = ::mapShapeOp( "merge" ); } );
		for ( int axis = 0; axis < 3; ++axis ) {
			on( FMT_FORMAT( "map.cut.{}", "xyz"[axis] ).c_str(), [axis]{ ::saveStatus = ::mapCut( axis ); } );
			on( FMT_FORMAT( "map.mirror.{}", "xyz"[axis] ).c_str(), [axis]{ ::saveStatus = ::mapMirror( axis ); } );
		}
		on( "map.block", []{ ::mapMode( true ); ::mapper.outline.phase = 0; ::mapper.block.phase = 1; } );
		for ( const bool walls : { false, true } ) on( walls ? "map.walls" : "map.polygon", [walls]{ ::mapMode( true ); ::mapper.block.phase = 0; ::mapper.outline = {}; ::mapper.outline.walls = walls; ::mapper.outline.closed = !walls; ::mapper.outline.phase = 1; } );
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
		on( "map.brush", []{ ::mapMode( true ); ::mapper.brush.on = !::mapper.brush.on; } );
		on( "map.blend", []{ ::saveStatus = ::mapShapeOp( "blend", {}, ::mapper.brush.weight ); } );
		if ( auto* p = ::widget( "map.brush.weight" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.brush.weight = std::clamp( e.value.as<float>( 1 ), 0.0f, 1.0f ); } );
		if ( auto* p = ::widget( "map.brush.radius" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.brush.radius = std::max( 0.01f, e.value.as<float>( 1 ) ); } );
		if ( auto* p = ::widget( "map.brush.strength" ) ) p->on( "change", []( limen::gui::Panel&, const limen::gui::Event& e ) { ::mapper.brush.strength = std::clamp( e.value.as<float>( 0.2f ), 0.0f, 1.0f ); } );
		on( "map.convert", []{ if ( auto* selected = ::selection() ) ::saveStatus = ::mapConvert( *selected ); } );
		on( "map.flip", []{ if ( const auto id = ::mapTarget() ) ::saveStatus = ::meshVerb( { "mesh", "flip", std::to_string( id ) } ); } );
		on( "export.go", []{ ::exportPending = 1; } );
		on( "bake.go", []{ ::baking.result = ::bake(); } );
		for ( size_t axis = 0; axis < 3; ++axis ) if ( auto* p = ::widget( FMT_FORMAT( "bake.grid.{}", "xyz"[axis] ).c_str() ) ) p->on( "change", [axis]( limen::gui::Panel&, const limen::gui::Event& e ) { ::setGrid( axis, e.value.as<uint32_t>( 1 ) ); } );
		const auto addChosen = []{ if ( auto* list = ::widget( "assets.list" ) ) { const auto uri = list->get( "value" ).as<limen::stl::string>( "" ); if ( !uri.empty() ) ::saveStatus = ::addAsset( uri ); } };
		on( "assets.add", addChosen );
		if ( auto* p = ::widget( "assets.list" ) ) p->on( "use", [addChosen]( limen::gui::Panel&, const limen::gui::Event& ) { addChosen(); } );
		// a material chosen under Materials opens in the material editor, the Materials tab's first section
		if ( auto* p = ::widget( "assets.list" ) ) p->on( "change", []( limen::gui::Panel& list, const limen::gui::Event& ) {
			if ( ::assets.kind != 3 ) return;
			const auto uri = list.get( "value" ).as<limen::stl::string>( "" );
			if ( !uri.empty() ) ::openMaterialAsset( uri );
		} );
		on( "bake.reload", []{ ::baking.result = ::reloadScene(); } );
	}
	// the Map tab: Mapping mode, the pick element, grid, amount, and which operations the current choice allows
	void syncMap() {
		const auto press = limen::gui::skin().press;
		if ( auto* p = ::widget( "map.on" ) ) { p->ground = ::mapper.on ? press : pod::Vector4f{}; p->set( "text", ext::json::Value( ::mapper.on ? "Mapping (on)" : "Mapping (off)" ) ); }
		const char* modes[] = { "map.object", "map.vertex", "map.edge", "map.face" };
		for ( int i = 0; i < 4; ++i ) if ( auto* p = ::widget( modes[i] ) ) p->ground = ::mapper.on && ::mapper.element == i ? press : pod::Vector4f{};
		const auto show = []( const char* name, double value ) { if ( auto* p = ::widget<limen::gui::Number>( name ) ) if ( !p->held && !p->typing() && p->value != value ) p->to( value, false ); };
		show( "map.step", ::mapper.step ); show( "map.amount", ::mapper.amount ); show( "map.slices.u", ::mapper.slices[0] ); show( "map.slices.v", ::mapper.slices[1] );
		const int element = ::mapper.on ? ::mapper.element : -1;
		const size_t chosen = ::mapper.on && ::mapper.element ? ::mapper.chosen.size() : 0;
		const auto enable = []( const char* name, bool on ) { if ( auto* p = ::widget( name ) ) p->enabled = on; };
		for ( const char* name : { "map.push", "map.inset", "map.thicken", "map.slice", "map.grow", "map.shrink" } ) enable( name, element == 3 && chosen );
		enable( "map.combine", element == 3 && chosen >= 2 );
		const bool faces = element == 3 && chosen;
		for ( const char* name : { "map.texture.scale.u", "map.texture.scale.v", "map.texture.offset.u", "map.texture.offset.v", "map.texture.fit", "map.texture.left", "map.texture.right", "map.texture.top", "map.texture.bottom", "map.texture.center", "map.texture.world", "map.texture.face", "map.texture.left15", "map.texture.right15" } ) enable( name, faces );
		enable( "map.texture.wrap", faces && chosen >= 2 );
		if ( auto* p = ::widget<limen::gui::Checkbox>( "map.lock" ) ) p->checked = ::mapper.lock;
		if ( auto* p = ::widget( "map.brush" ) ) p->ground = ::mapper.on && ::mapper.brush.on ? press : pod::Vector4f{};
		enable( "map.blend", ( element == 1 || element == 3 ) && chosen );
		show( "map.brush.weight", ::mapper.brush.weight ); show( "map.brush.radius", ::mapper.brush.radius ); show( "map.brush.strength", ::mapper.brush.strength );
		if ( faces ) if ( const auto* object = limen::geom::find( ::mapper.geom, ::mapper.picked ) ) {
			const int32_t f = ::mapper.chosen.front();
			if ( f >= 0 && (size_t) f < object->mesh.faces.size() ) {
				const auto& m = object->mesh.faces[f].mapping;
				show( "map.texture.scale.u", m.scale.x ); show( "map.texture.scale.v", m.scale.y ); show( "map.texture.offset.u", m.offset.x ); show( "map.texture.offset.v", m.offset.y );
			}
		}
		enable( "map.bridge", element == 3 && chosen == 2 );
		enable( "map.remove", element > 0 && chosen );
		for ( const char* name : { "map.bevel", "map.split", "map.dissolve", "map.loop", "map.ring" } ) enable( name, element == 2 && chosen );
		enable( "map.connect", ( element == 1 && chosen >= 2 ) || ( element == 2 && chosen ) );
		enable( "map.merge", ( element == 1 && chosen >= 2 ) || ( element == 2 && chosen ) );
		const bool object = ::mapTarget() != 0;
		for ( const char* name : { "map.cut.x", "map.cut.y", "map.cut.z", "map.mirror.x", "map.mirror.y", "map.mirror.z", "map.flip" } ) enable( name, object );
		const bool two = ::mapper.previous && ::mapper.current && ::mapper.previous != ::mapper.current && limen::geom::find( ::mapper.geom, ::mapper.previous ) && limen::geom::find( ::mapper.geom, ::mapper.current );
		for ( const char* name : { "map.union", "map.subtract", "map.intersect" } ) enable( name, two );
		{
			limen::Object* owner = NULL; int32_t index = -1;
			auto* selected = ::selection();
			enable( "map.convert", selected && ( limen::graph::instanceOf( *selected ) || ( ::nodeOf( *selected, owner, index ) && owner && limen::graph::instanceOf( *owner ) ) ) );
		}
		if ( auto* p = ::widget<limen::gui::Label>( "map.status" ) ) {
			const char* names[] = { "objects", "vertices", "edges", "faces" };
			p->text = ::mapper.on ? FMT_FORMAT( "Picking {}; {} chosen of object {}", names[std::clamp( ::mapper.element, 0, 3 )], chosen, chosen ? ::mapper.picked : 0 ) : limen::stl::string( "Mapping is off (M)" );
			if ( two ) p->text += FMT_FORMAT( "\nA boolean: {} (selected before) with {}", ::mapper.previous, ::mapper.current );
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
		::syncAssets();
		::syncSettings();
		::rebuild();
	}

	limen::stl::string status() {
		const auto eye = limen::editor::transformOf( ::orbit ).position;
		auto* chosen = ::selection();
		return FMT_FORMAT( "editing={} paused={} steps={} sim={:.3f} eye={:.2f},{:.2f},{:.2f} pivot={:.2f},{:.2f},{:.2f} yaw={:.1f} pitch={:.1f} distance={:.2f} unsaved={} undo={} redo={} gizmo={}{} hovered={} held={} look={} outlined={} selected={}:{}", limen::editor::editing(), limen::physics::time::paused, limen::physics::time::steps, limen::physics::time::current,
			eye.x, eye.y, eye.z, ::orbit.pivot.x, ::orbit.pivot.y, ::orbit.pivot.z, ::orbit.yaw * 180.0f / PI, ::orbit.pitch * 180.0f / PI, ::orbit.distance, ::toSave(), ::undos.size(), ::redos.size(), ::gizmo.mode == limen::gizmo::Mode::MOVE ? "move" : ::gizmo.mode == limen::gizmo::Mode::TURN ? "rotate" : "scale", ::gizmo.space == limen::gizmo::Space::WORLD ? "" : ",local", ::gizmo.hovered, chosen && limen::animator::holding( *chosen ), ::LOOK_NAMES[(int) ::editorSettings.selection], ::outlineCount, chosen ? chosen->uid() : 0, chosen ? chosen->name() : limen::stl::string( "" ) );
	}
	// on scene load: drops the previous scene's edits, adds, removals, history, ID lookups and mapped map, so none apply to the new scene's same IDs;
	// keeps the mapper's tool settings
	void forgetScene() {
		::open = false;
		::pending = {};
		::edits.clear();
		::added.clear();
		::removed.clear();
		::undos.clear();
		::redos.clear();
		::uidById.clear();
		::onReturn.clear();
		if ( !::mapper.file.empty() ) limen::geom::hold( ::mapper.file, NULL );
		Mapper fresh;
		fresh.on = ::mapper.on; fresh.step = ::mapper.step; fresh.material = ::mapper.material; fresh.color = ::mapper.color; fresh.element = ::mapper.element; fresh.amount = ::mapper.amount; fresh.lock = ::mapper.lock;
		fresh.brush.on = ::mapper.brush.on; fresh.brush.weight = ::mapper.brush.weight; fresh.brush.radius = ::mapper.brush.radius; fresh.brush.strength = ::mapper.brush.strength;
		std::copy( std::begin( ::mapper.slices ), std::end( ::mapper.slices ), std::begin( fresh.slices ) );
		::mapper = std::move( fresh );
	}
}

bool limen::editor::editing() { return ::looking.load() != NULL; }
limen::Object* limen::editor::camera() { return ::looking.load(); }

void limen::editor::open( bool on ) {
	if ( on == editing() ) return;
	if ( !on ) {
		::looking = NULL;
		::handleBones( NULL ); // the bones go back to being posed without entities
		::outlineCount = ::outline( NULL );
		limen::physics::time::paused = false;
		limen::physics::time::steps = 0;
		if ( ::gui ) limen::gui::detach( *::gui );
		return;
	}
	if ( limen::scene::scenes.empty() ) return;
	auto& scene = limen::scene::current();
	if ( !::cameraEntity ) {
		::cameraEntity = new limen::Object;
		::cameraEntity->setName( "Editor" );
		::cameraEntity->setUid();
	}
	// start at the player's eye, orbiting what it looks at
	auto& player = scene.getPlayer();
	pod::Transform<> eye = {};
	if ( player.hasComponent<pod::Camera>() ) eye = limen::transform::flatten( player.getComponent<pod::Camera>().transform );
	else if ( player.hasComponent<pod::Transform<>>() ) eye = limen::transform::flatten( player.getComponent<pod::Transform<>>() );
	if ( limen::property::find( player, "camera.settings.fov" ).binding ) {
		float degrees = ::lens.fov * 180.0f / PI;
		limen::property::get( player, "camera.settings.fov", degrees );
		::lens.fov = degrees * PI / 180.0f;
		limen::property::get( player, "camera.settings.clip", ::lens.clip );
	}
	const auto forward = limen::transform::axes( eye ).forward;
	float distance = 5.0f;
	if ( scene.hasComponent<limen::physics::World>() ) {
		const pod::PhysicsBody* self = player.hasComponent<pod::PhysicsBody>() ? &player.getComponent<pod::PhysicsBody>() : NULL; // the eye is inside it
		const auto hit = limen::physics::rayCast( pod::Ray{ eye.position, forward }, limen::physics::getWorld(), self, 64.0f, ::CLICKED ); // the pivot lands on what it sees
		if ( hit.hit ) distance = std::clamp( hit.contact.penetration, 1.0f, 64.0f );
	}
	::orbit = limen::editor::orbitOf( eye.position, forward, distance );
	::place();
	::drag = Drag::NONE;
	::mouseSeen = false;
	::looking = ::cameraEntity;
	limen::physics::time::paused = true;
	limen::physics::time::steps = 0;
	::syncGui();
	limen::gui::attach( *::gui );
}

void limen::editor::initialize() {
	// on scene load: forget the old scene, and unpause, since delayed loads such as the player's model wait on the clock
	limen::hook::add( "game:Scene.Load", []( pod::payloads::sceneLoad& ){
		::forgetScene();
		if ( limen::editor::editing() ) { limen::physics::time::paused = false; limen::physics::time::steps = 0; }
	} );
	limen::console::registerCommand( "editor", "Scene editor (F1): editor [on|off|toggle] | play | pause | step [n] | view front|back|left|right|top|bottom | orbit <yaw> <pitch> (degrees) | zoom <factor> | select <uid> | pick <x> <y> (pixels) | project <uid>|<x> <y> <z> | frame | pivot <x> <y> <z> | get <path> | set <path> <json> | reset <path> (to inherited) | revert | save | export | export base (Dreamcast data/) | export prefab [folder] | material [open <path>|new <pack> [map.<slot>=<image>] [size=<m>] [<field>=<value>]|set <key>=<value> ...|write [path]] | mesh [status|on|off|new|block|box|room <x0> <y0> <z0> <x1> <y1> <z1>|move <id> <x> <y> <z>|paint <id> <face|all> [material]|color <id|all> <r> <g> <b> [a]|flip|duplicate|delete <id>|start [x y z]|list|step <m>|material <path>|tint <r> <g> <b> [a]|element vertex|edge|face|object|select <id> vertex|edge|face [index ...]|extrude|nudge <x> <y> <z>|split [t]|merge|collapse|connect|dissolve|remove|loop|ring|grow|shrink|combine|push|inset|bevel|thicken [m]|bridge|slice [u] [v]|amount <m>|cut x|y|z|mirror x|y|z|clip|mirror <x> <y> <z> <nx> <ny> <nz> [keep]|polygon <y> <height> <x> <z> ...|walls open|closed <y> <height> <x> <z> ...|boolean union|subtract|intersect <id> <other id>|convert [uid]|texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>|lock on|off|brush [on|off|weight|radius|strength <value>]|dab <x> <y> <z> [weight]|blend <weight>] (mapper) | bake (lightmaps, probes) | probes (from lightmaps) | grid <x> <y> <z> (bake cells) | reload (saves, then loads the scene again) | stream <regions key> <json> (the scene's regions.*) | undo | redo | add <name|file> (at the pivot) | duplicate | delete | gizmo move|rotate|scale|world|local | selection shape|outline|both", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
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
			::choose( ::inScene( std::atoi( arguments[1].c_str() ) ) ); // the scene too: its tables are the Bake and Export tabs'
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
			// the Stream tab's settings, the scene's `regions.<key>`: a value as JSON, else as text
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
			// an engine.editor.add entry by name, or a file
			limen::stl::string name;
			for ( size_t i = 1; i < arguments.size(); ++i ) name += ( name.empty() ? "" : " " ) + arguments[i];
			for ( const auto& item : ::editorSettings.add ) if ( item.name == name ) return ( ::saveStatus = ::addTemplate( item.file ) );
			// a model file is added as the Assets tab adds one, not as a description
			if ( const auto* loader = limen::asset::loaderOf( name ); loader && loader->type == limen::asset::Type::GRAPH ) return ( ::saveStatus = ::addModel( name, false ) );
			return ( ::saveStatus = ::addTemplate( name ) );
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
	});
}
void limen::editor::tick() {
	if ( !::onReturn.empty() ) ::putBack();
	if ( ::pressed( limen::inputs::kbm::states::F1 ) && ::editorSettings.enabled ) limen::editor::open( !limen::editor::editing() );
	if ( !limen::editor::editing() ) return;
	if ( limen::scene::scenes.empty() ) return;
	::findSkeleton(); // first: it makes the selected model's bone entities, which findJoints keeps from being marks
	::findJoints();
	::control();
	::place();
	::grid();
	::marks();
	::mapTick();
	::drawSkeleton();
	::syncGui();
	// the gizmo over the selection, or over its chosen elements in an element mode, in Gui pixels
	const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
	pod::Transform<> pivot;
	if ( ::mapper.on && ::mapper.element ) { if ( ::elementPivot( pivot ) ) limen::gizmo::draw( ::gizmo, ::view(), pivot, toGui ); }
	else if ( auto* chosen = ::selection(); chosen && chosen->hasComponent<pod::Transform<>>() ) limen::gizmo::draw( ::gizmo, ::view(), ::worldOf( *chosen ), toGui );
}
void limen::editor::terminate() {
	limen::editor::open( false );
	delete ::cameraEntity;
	::cameraEntity = NULL;
	if ( ::gui ) { limen::gui::detach( *::gui ); delete ::gui->panel; ::gui->panel = NULL; delete ::gui; ::gui = NULL; }
}
#else
bool limen::editor::editing() { return false; }
limen::Object* limen::editor::camera() { return NULL; }
void limen::editor::open( bool ) {}
void limen::editor::initialize() {}
void limen::editor::tick() {}
void limen::editor::terminate() {}
#endif
