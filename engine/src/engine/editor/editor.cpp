#include <uf/engine/description/description.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/editor/editor.h>
#include <uf/engine/property/property.h>
#include <uf/engine/io/io.h>
#include <uf/engine/settings/settings.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/time/time.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/io/console.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/window/window.h>
#include <uf/utils/debug/draw.h>
#include <uf/engine/gui/gui.h>
#include <uf/engine/gizmo/gizmo.h>
#include <uf/engine/gui/panel.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/draw.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/asset/pack.h>
#include <uf/engine/graph/residency.h>
#include <uf/utils/mesh/algorithms.h>
#include <cfloat>
#include <climits>
#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/behavior.h>
#include <uf/engine/ext.h>
#include <uf/engine/scene/view.h>
#include <uf/engine/mapper/geom.h>
#include "../ext/baking/behavior.h"

#include <atomic>
#include <cmath>
#include <ctime>


bool uf::editor::enabled = false;

pod::Transform<> uf::editor::transformOf( const Orbit& orbit ) {
	pod::Transform<> transform;
	transform.orientation = uf::quaternion::multiply( uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, orbit.yaw ), uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, orbit.pitch ) );
	transform.position = orbit.pivot - uf::quaternion::rotate( transform.orientation, pod::Vector3f{ 0, 0, 1 } ) * orbit.distance;
	return transform;
}
uf::editor::Orbit uf::editor::orbitOf( const pod::Vector3f& eye, const pod::Vector3f& forward, float distance ) {
	const auto f = uf::vector::normalize( forward );
	Orbit orbit;
	orbit.yaw = std::atan2( f.x, f.z );
	orbit.pitch = std::asin( std::clamp( -f.y, -1.0f, 1.0f ) );
	orbit.distance = distance;
	orbit.pivot = eye + f * distance;
	return orbit;
}

pod::Vector3f uf::editor::eulerOf( const pod::Quaternion<>& orientation ) {
	pod::Transform<> transform;
	transform.orientation = orientation;
	const auto axes = uf::transform::axes( transform );
	return { std::asin( std::clamp( -axes.forward.y, -1.0f, 1.0f ) ), std::atan2( axes.forward.x, axes.forward.z ), std::atan2( axes.right.y, axes.up.y ) };
}
pod::Quaternion<> uf::editor::orientationOf( const pod::Vector3f& euler ) {
	const auto yaw = uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, euler.y );
	const auto pitch = uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, euler.x );
	const auto roll = uf::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, euler.z );
	return uf::quaternion::multiply( uf::quaternion::multiply( yaw, pitch ), roll );
}

#if UF_USE_IMGUI
namespace {
	constexpr float PI = 3.14159265358979f;
	constexpr float PITCH = PI * 0.5f - 0.001f; // (straight up or down has no right)

	uf::Object* entity = NULL; // the camera's, made once
	std::atomic<uf::Object*> looking{ NULL }; // it, while editing
	uf::editor::Orbit orbit;
	struct { float fov = 90.0f * PI / 180.0f; pod::Vector2f clip = { 0.1f, 0.0f }; bool ortho = false; } lens; // the player's: a far of 0 is the reverse infinite projection the renderer's depth test expects; ortho: an orthographic view (Numpad 5), as high as the fov sees at the pivot
	float reach() { return ::lens.clip.y > 0.0f ? ::lens.clip.y : 4096.0f; } // as far as a pick or a zoom goes

	enum class Drag { NONE, ORBIT, PAN, ZOOM } drag = Drag::NONE;
	uf::gizmo::Gizmo gizmo;
	pod::Vector2i mouseAt = {};
	bool mouseSeen = false;
	pod::Vector2i warped = {}; // how far the mouse has been wrapped round the window's edges in a drag of the handles: the handles follow where it would be
	uf::stl::unordered_map<const void*, bool> held; // keys as they were, for a press

	bool pressed( const uf::inputs::state_t& key ) {
		bool& was = ::held[&key];
		const bool now = key && !was;
		was = key;
		return now;
	}

	// the camera where the orbit says, with the lens over the render target
	void place() {
		auto& camera = ::entity->getComponent<uf::Camera>();
		auto& transform = ::entity->getComponent<pod::Transform<>>();
		const auto placed = uf::editor::transformOf( ::orbit );
		transform.position = placed.position;
		transform.orientation = placed.orientation;
		transform.reference = NULL;
		camera.setTransform( transform );
		const float aspect = uf::renderer::settings::height > 0 ? (float) uf::renderer::settings::width / (float) uf::renderer::settings::height : 16.0f / 9.0f;
		if ( ::lens.ortho ) {
			// (as high as the perspective one sees at the pivot; as far behind the eye as in front of it, half the reach each way)
			const float high = ::orbit.distance * std::tan( ::lens.fov * 0.5f ), deep = ::reach() * 0.5f;
			camera.setProjection( uf::matrix::orthographic( -high * aspect, high * aspect, -high, high, -deep, deep ) );
		} else camera.setProjection( uf::matrix::perspective( ::lens.fov, aspect, ::lens.clip.x, ::lens.clip.y ) );
		camera.update();
	}
	// looks along `forward` at the same pivot
	void view( const pod::Vector3f& forward ) {
		::orbit = uf::editor::orbitOf( ::orbit.pivot - uf::vector::normalize( forward ) * ::orbit.distance, forward, ::orbit.distance );
	}
	bool view( const uf::stl::string& name ) {
		static const uf::stl::unordered_map<uf::stl::string, pod::Vector3f> views = {
			{ "front", { 0, 0, -1 } }, { "back", { 0, 0, 1 } }, { "right", { -1, 0, 0 } }, { "left", { 1, 0, 0 } }, { "top", { 0, -1, 0 } }, { "bottom", { 0, 1, 0 } },
		};
		auto it = views.find( name );
		if ( it == views.end() ) return false;
		::view( it->second );
		return true;
	}

	uf::Object* pick( const pod::Vector2i& at );
	void choose( uf::Object* entity );
	void frame();
	uf::Object* selection();
	pod::Vector3f placeOf( uf::Object& entity );
	uf::gizmo::View view();
	void handle( const pod::Vector2i& at, bool panel, bool snapping );
	struct State;
	void step( bool back );
	// a path under an entity's metadata as a property's name (uf::property): its keys between dots
	uf::stl::string dotted( const uf::stl::vector<uf::stl::string>& path ) { uf::stl::string out; for ( const auto& k : path ) out += ( out.empty() ? "" : "." ) + k; return out; }
	ext::json::Value get( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path );
	struct Change;
	void restructure( Change& change, bool back );
	uf::stl::string duplicate( uf::Object& entity );
	uf::stl::string discard( uf::Object& entity );
	void rewritten( uf::Object& entity, const uf::stl::vector<uf::stl::string>& where, const ext::json::Value& value );
	ext::json::Value* memberAt( ext::json::Value& root, const uf::stl::vector<uf::stl::string>& path );
	void addMenu( uf::gui::Panel& owner, const pod::Vector4f& under );
	uf::stl::string saveStatus; // what the last save (or add, duplicate, take out) said
	uf::gui::Root* gui = NULL; // the editor's panels
	// the mapper's: Mapping mode (M), the scene's map (a .geom one of its entities loads) as it is edited, its grid, the Block tool's box as it is made
	struct Mapper {
		bool on = false;
		uf::stl::string file; // (the map's: "" none found yet)
		size_t uid = 0; // what loads it
		pod::Geom geom; // as it is now
		uf::stl::vector<uint8_t> saved; // its bytes as its file has them
		bool unsaved = false;
		float step = 0.5f; // the grid, metres (a power of two)
		uf::stl::string material; // what a face is painted with (Shift+click)
		pod::Vector4f color = { 1, 1, 1, 1 }; // what a block is made in (its object's colour: a dev material's is its own)
		uint32_t choosing = 0; int32_t waited = 0; // an object to select as it is made again
		bool moving = false; uf::stl::vector<uint8_t> before; // an object's handles dragged: the map as it was
		struct { int phase = 0; pod::Vector3f from = {}, to = {}; float height = 2.0f; int axis = 1; } block; // (1: ready, 2: its base dragged out, 3: its height; axis: what its base is across, y but in an orthographic view from a side: its side drawn there, as deep as its last height)
		// the Polygon and Walls tools (P, Shift+P): 1 its points (a press each on the grid; one on the first, or Enter, done), 2 its height (a press makes it)
		struct { int phase = 0; bool walls = false, closed = true; uf::stl::vector<pod::Vector3f> points; pod::Vector3f at = {}; float height = 2.0f; int axis = 1; } outline; // (axis: what its points' plane is across, as the Block tool's)
		// what a click picks: 0 objects, 1 vertices, 2 edges, 3 faces (4, 1, 2, 3); what is chosen of one object's, the one under the mouse
		int element = 0;
		float amount = 0.25f; // how far Extrude, Inset, Bevel and Thicken go (metres)
		bool lock = true; // textures go with the faces the handles move or turn (Hammer's texture lock)
		// the blend brush (V): the vertices of what is mapped near where the mouse is on it painted toward `weight` as it is dragged (Ctrl: toward none),
		// `strength` of the way a frame at its middle, less to none at `radius` metres off; one change a stroke
		struct { bool on = false, stroking = false, hit = false; float weight = 1.0f, radius = 1.0f, strength = 0.2f; pod::Vector3f at = {}, normal = {}; } brush;
		uint32_t slices[2] = { 2, 2 }; // what Slice cuts a face into
		uint32_t picked = 0;
		uint32_t previous = 0, current = 0; // the mapped objects selected last and before it (a boolean's two)
		uf::stl::vector<int32_t> chosen;
		uint32_t hovered = 0; int32_t hover = -1;
		// the chosen elements' handles dragged: their vertices where they were (in their object), the map as it was (an extrude moved nowhere is undone)
		struct { bool on = false, extruded = false; uf::stl::vector<int32_t> vertices, walls; uf::stl::vector<pod::Vector3f> from; pod::Transform<> start; pod::Geom was; uf::stl::vector<std::pair<int32_t, pod::PolyMesh::Mapping>> locked; } shaping;
	} mapper;
	uf::Object* findMap();
	uint32_t mappedId( uf::Object& entity );
	void mapMoved( uf::Object& entity );
	bool mapHandle( const pod::Vector2i& mouse, bool panel, bool press );
	uf::stl::string mapDelete( uint32_t id );
	uf::stl::string mapDuplicate( uint32_t id );
	void mapTo( const uf::stl::string& file, const uf::stl::vector<uint8_t>& bytes );
	void mapMode( bool on );
	bool mapShape( const pod::Vector2i& mouse, bool panel, bool press, bool snapping );
	uf::stl::string mapShapeOp( const uf::stl::string& op, const pod::Vector3f& offset = {}, float t = 0.5f, const char* merge = NULL );
	uf::stl::string mapObjectOp( const uf::stl::string& op, const pod::Vector3f& point, const pod::Vector3f& normal, int keep );
	bool elementPivot( pod::Transform<>& pivot );
	void mapElement( int element );
	void drawElements();
	bool mapBrush( const pod::Vector2i& mouse, bool panel, bool press, bool ctrl );
	void brushed();
	void brushDab( float target );
	void drawBrush();
	void commit();
	void begin( uf::Object& entity, const State* was = NULL );
	void moving();

	// Blender's: the middle button turns about the pivot, with Shift pans, with Ctrl zooms, as the wheel does; the numpad's 1, 3 and 7 look from the front, the right and the top (with Ctrl the other side), 2 4 6 8 turn by 15 degrees
	void control() {
		auto* window = uf::Window::get();
		if ( !window ) return;
		const auto at = window->getMousePosition();
		const pod::Vector2i moved = ::mouseSeen ? pod::Vector2i{ at.x - ::mouseAt.x, at.y - ::mouseAt.y } : pod::Vector2i{};
		::mouseAt = at;
		::mouseSeen = true;

		using namespace uf::inputs::kbm::states;
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		const bool panel = uf::gui::hovering(); // (a drag that started on the world goes on over a panel)
		if ( !Mouse3 ) ::drag = Drag::NONE;
		else if ( ::drag != Drag::NONE || !panel ) ::drag = shift ? Drag::PAN : ctrl ? Drag::ZOOM : Drag::ORBIT; // (what is held now: Shift pressed during a turn pans)

		const float height = (float) std::max( 1, window->getSize().y );
		switch ( ::drag ) {
			case Drag::ORBIT:
				::orbit.yaw -= moved.x * 0.006f;
				::orbit.pitch = std::clamp( ::orbit.pitch + moved.y * 0.006f, -PITCH, PITCH );
			break;
			case Drag::PAN: {
				// the pivot follows the mouse: a pixel is as far at the pivot's distance as the lens makes it
				const auto axes = uf::transform::axes( uf::editor::transformOf( ::orbit ) );
				const float perPixel = 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ) / height;
				::orbit.pivot += ( axes.right * (float) -moved.x + axes.up * (float) moved.y ) * perPixel;
			} break;
			case Drag::ZOOM: ::orbit.distance *= std::exp( moved.y * 0.01f ); break;
			default: break;
		}
		// (Blender's: a drag goes on past the window's edges, the mouse round to the other; the jump is not a move)
		if ( ::drag != Drag::NONE ) { const auto jump = uf::gui::wrapMouse(); ::mouseAt = { ::mouseAt.x + jump.x, ::mouseAt.y + jump.y }; }
		if ( MouseWheel != 0 && !panel ) ::orbit.distance *= std::pow( 0.85f, MouseWheel / 120.0f );
		::orbit.distance = std::clamp( ::orbit.distance, 0.05f, ::reach() * 0.5f );

		// a press on the selection's handles drags them, else a left click on the world picks what is under it (nothing: none); W, E and R move, turn and size
		::handle( at, panel, ctrl );
		if ( !uf::inputs::focused() ) {
			if ( ::pressed( Z ) && ctrl ) ::step( !shift );
			if ( ::pressed( Y ) && ctrl ) ::step( false );
			if ( ::pressed( W ) ) ::gizmo.mode = uf::gizmo::Mode::MOVE;
			if ( ::pressed( E ) ) ::gizmo.mode = uf::gizmo::Mode::TURN;
			if ( ::pressed( R ) ) ::gizmo.mode = uf::gizmo::Mode::SIZE;
			// Blender's Shift+A adds (a menu at the mouse), Ctrl+D duplicates, Delete takes out
			if ( ::pressed( A ) && shift && ::gui && ::gui->panel ) { const auto mouse = uf::gui::mouse(); ::addMenu( *::gui->panel, { mouse.x, mouse.y, 0, 0 } ); }
			// (a mapped object is the map's: duplicated and taken out of it)
			if ( ::pressed( D ) && ctrl ) if ( auto* chosen = ::selection() ) ::saveStatus = ::mappedId( *chosen ) ? ::mapDuplicate( ::mappedId( *chosen ) ) : ::duplicate( *chosen );
			// (in an element mode: what is chosen of an object, a face taken out, an edge dissolved, a vertex taken out with its faces)
			const bool shaping = ::mapper.on && ::mapper.element;
			if ( ::pressed( Delete ) ) {
				if ( shaping ) ::saveStatus = ::mapShapeOp( "remove" );
				else if ( auto* chosen = ::selection() ) ::saveStatus = ::mappedId( *chosen ) ? ::mapDelete( ::mappedId( *chosen ) ) : ::discard( *chosen );
			}
			// the mapper's: M is Mapping mode; in it B readies the Block tool, [ and ] halve and double the grid, Escape (or the right button) lets go of the tool
			// (and of what is chosen); 1, 2 and 3 pick vertices, edges and faces, 4 objects; of what is chosen, Ctrl+M merges (an edge: its ends), C connects
			// (two vertices by an edge; edges by one through their middles), L and K choose an edge's loop and ring, = and - grow and shrink faces chosen, I insets
			// faces and Ctrl+B bevels edges (by the Map tab's amount)
			const bool m = ::pressed( M );
			if ( m && !ctrl ) ::mapMode( !::mapper.on );
			if ( ::mapper.on ) {
				const bool b = ::pressed( B );
				if ( b && !ctrl ) ::mapper.block.phase = ::mapper.block.phase ? 0 : 1;
				if ( b && ctrl && shaping ) ::saveStatus = ::mapShapeOp( "bevel", {}, ::mapper.amount );
				if ( ::pressed( I ) && shaping ) ::saveStatus = ::mapShapeOp( "inset", {}, ::mapper.amount );
				if ( ::pressed( V ) ) { ::mapper.brush.on = !::mapper.brush.on; ::saveStatus = ::mapper.brush.on ? "Blend brush: drag over what is mapped to paint toward its blend textures (Ctrl: back)" : "Blend brush off"; }
				// (the Polygon and Walls tools: P and Shift+P; Enter ends their points, Backspace takes the last back)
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
		if ( ::pressed( Numpad1 ) ) ::view( ctrl ? "back" : "front" );
		if ( ::pressed( Numpad3 ) ) ::view( ctrl ? "left" : "right" );
		if ( ::pressed( Numpad7 ) ) ::view( ctrl ? "bottom" : "top" );
		if ( ::pressed( Numpad5 ) ) ::lens.ortho = !::lens.ortho; // (orthographic and back, as Blender's)
		if ( ::pressed( Numpad4 ) ) ::orbit.yaw += PI / 12.0f;
		if ( ::pressed( Numpad6 ) ) ::orbit.yaw -= PI / 12.0f;
		if ( ::pressed( Numpad8 ) ) ::orbit.pitch = std::clamp( ::orbit.pitch - PI / 12.0f, -PITCH, PITCH );
		if ( ::pressed( Numpad2 ) ) ::orbit.pitch = std::clamp( ::orbit.pitch + PI / 12.0f, -PITCH, PITCH );
	}

	uf::stl::string sceneName() {
		if ( uf::scene::scenes.empty() ) return "";
		auto& scene = uf::scene::getCurrentScene();
		return scene.hasComponent<uf::SceneBehavior::Metadata>() ? scene.getComponent<uf::SceneBehavior::Metadata>().name : uf::stl::string( "" );
	}

	// the floor's grid (y = 0) about the point under the eye, a power of ten apart that suits how high the eye is over it (so it is near at any height, and does not reach the horizon from near the ground), every tenth line brighter, and the world's axes through the origin: x red, y green, z blue
	void grid() {
		const auto placed = uf::editor::transformOf( ::orbit );
		const auto eye = placed.position;
		const auto forward = uf::transform::axes( placed ).forward;
		// (an orthographic view from a side: the grid in its plane through the pivot; else the floor's)
		const int k = ::lens.ortho && std::fabs( forward.y ) < 0.7f ? ( std::fabs( forward.x ) > std::fabs( forward.z ) ? 0 : 2 ) : 1;
		const int a = k == 0 ? 2 : 0, b = k == 1 ? 2 : 1;
		const float seen = ::lens.ortho ? 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ) : std::max( std::fabs( eye.y ), 1.0f );
		const float spacing = ::mapper.on ? ::mapper.step : std::pow( 10.0f, std::floor( std::log10( ::lens.ortho ? std::max( seen * 0.25f, 1.0e-3f ) : seen ) ) ); // (Mapping mode: its grid's)
		const float every = ::mapper.on ? 8.0f : 10.0f; // (a brighter line: a power of two's in Mapping mode)
		const int cells = 40;
		const float extent = spacing * cells;
		const float plane = k == 1 ? -std::max( 0.005f, seen * 0.002f ) : ::orbit.pivot[k]; // (the floor's under a floor at 0, which hides it as Blender's does: a line's depth does not follow a surface it grazes, so not too near)
		pod::Vector3f centre = {};
		centre[a] = std::round( eye[a] / spacing ) * spacing; centre[b] = std::round( eye[b] / spacing ) * spacing; centre[k] = plane;
		const auto at = [&]( float u, float v ) { pod::Vector3f p = {}; p[k] = plane; p[a] = u; p[b] = v; return p; };
		const pod::Vector4f minor = { 0.28f, 0.28f, 0.3f, 1 }, major = { 0.45f, 0.45f, 0.48f, 1 };
		for ( int i = -cells; i <= cells; ++i ) {
			const float u = centre[a] + i * spacing, v = centre[b] + i * spacing;
			const bool uMajor = std::fmod( std::round( u / spacing ), every ) == 0, vMajor = std::fmod( std::round( v / spacing ), every ) == 0;
			if ( std::fabs( u ) > spacing * 0.5f ) uf::debug::drawLine( at( u, centre[b] - extent ), at( u, centre[b] + extent ), uMajor ? major : minor );
			if ( std::fabs( v ) > spacing * 0.5f ) uf::debug::drawLine( at( centre[a] - extent, v ), at( centre[a] + extent, v ), vMajor ? major : minor );
		}
		// the world's axes through the origin: x red, y green, z blue
		const pod::Vector4f axes[3] = { { 0.85f, 0.2f, 0.2f, 1 }, { 0.3f, 0.8f, 0.3f, 1 }, { 0.2f, 0.4f, 0.9f, 1 } };
		uf::debug::drawLine( at( centre[a] - extent, 0 ), at( centre[a] + extent, 0 ), axes[a] );
		uf::debug::drawLine( at( 0, centre[b] - extent ), at( 0, centre[b] + extent ), axes[b] );
		if ( k == 1 ) uf::debug::drawLine( { 0, 0, 0 }, { 0, spacing * 5, 0 }, axes[1] );
	}

	// what is picked: kept by uid, it may be gone
	uf::Object* selected = NULL;
	size_t selectedUid = 0;
	uf::Object* selection() { return uf::Entity::alive( ::selected, ::selectedUid ) ? ::selected : NULL; }
	void choose( uf::Object* entity ) {
		::selected = entity;
		::selectedUid = entity ? entity->getUid() : 0;
	}

	pod::Vector2f viewport() {
		auto* window = uf::Window::get();
		const auto size = window ? window->getSize() : pod::Vector2i{ (int) uf::renderer::settings::width, (int) uf::renderer::settings::height };
		return { (float) std::max( 1, size.x ), (float) std::max( 1, size.y ) };
	}
	float aspect() { return uf::renderer::settings::height > 0 ? (float) uf::renderer::settings::width / (float) uf::renderer::settings::height : 16.0f / 9.0f; }
	// the camera as the handles see it, in the window's pixels
	uf::gizmo::View view() {
		uf::gizmo::View view;
		view.eye = uf::editor::transformOf( ::orbit );
		view.fov = ::lens.fov;
		view.aspect = ::aspect();
		view.size = ::viewport();
		if ( ::lens.ortho ) { view.height = 2.0f * ::orbit.distance * std::tan( ::lens.fov * 0.5f ); view.behind = ::reach() * 0.5f; }
		return view;
	}
	pod::Ray rayAt( const pod::Vector2i& at ) { return ::view().ray( { at.x + 0.5f, at.y + 0.5f } ); }
	pod::Vector3f onScreen( const pod::Vector3f& point ) { return ::view().project( point ); }
	// what can be picked by where it is, having no body to hit: what the scene has that is not the Gui, the camera or the scene
	// the joints of the scene's skeletons (shown as bones when one is selected, not as marks), as of this frame
	uf::stl::unordered_set<const uf::Entity*> joints;
	void findJoints() {
		::joints.clear();
		auto& scene = uf::scene::getCurrentScene();
		for ( auto* entity : scene.getGraph() ) {
			if ( !uf::graph::instanceOf( *entity ) ) continue;
			const auto& model = uf::graph::modelOf( *entity );
			if ( model.skins.empty() ) continue;
			auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *entity );
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) if ( auto* joint = index < (int32_t) model.nodes.size() ? uf::graph::entityOf( *entity, index ) : NULL ) ::joints.insert( joint );
		}
	}
	template<typename F> void bodiless( F each ) {
		auto& scene = uf::scene::getCurrentScene();
		for ( auto* entity : scene.getGraph() ) {
			auto* object = (uf::Object*) entity;
			if ( object == &scene || object == ::entity || object->hasComponent<pod::PhysicsBody>() || !object->hasComponent<pod::Transform<>>() || object->hasComponent<uf::gui::Root>() || ::joints.count( object ) ) continue;
			each( *object, uf::transform::flatten( object->getComponent<pod::Transform<>>() ).position );
		}
	}
	// what a click can hit of the bodies: what is drawn, not a trigger's volume (a map's buy zones and triggers are boxes round what is in them)
	constexpr uint32_t CLICKED = pod::Collider::CATEGORY_ALL & ~pod::Collider::CATEGORY_TRIGGER;
	// the body the ray hits, or a bodiless thing within a few pixels of the mouse that is nearer
	uf::Object* pick( const pod::Vector2i& at ) {
		auto& scene = uf::scene::getCurrentScene();
		const auto ray = ::rayAt( at );
		const auto view = ::view();
		uf::Object* picked = NULL;
		float nearest = FLT_MAX;
		if ( scene.hasComponent<pod::World>() ) {
			auto hit = uf::physics::rayCast( ray, uf::physics::getWorld(), ::reach(), ::CLICKED );
			// (one the eye is in is not seen: the player's, round where the editor opens)
			if ( hit.hit && hit.contact.penetration <= 0.0f ) hit = uf::physics::rayCast( ray, uf::physics::getWorld(), hit.body, ::reach(), ::CLICKED );
			if ( hit.hit && hit.body && hit.body->object ) { picked = hit.body->object; nearest = hit.contact.penetration; }
		}
		float closest = 12.0f; // pixels
		::bodiless( [&]( uf::Object& object, const pod::Vector3f& position ) {
			const auto screen = ::onScreen( position );
			if ( screen.z <= ::lens.clip.x ) return;
			const float off = std::hypot( screen.x - at.x, screen.y - at.y );
			const float away = uf::vector::norm( position - ray.origin );
			// (its mark is a cross 5 pixels each way, see marks(): one on or a little in what the ray hits, a spawn on the floor, shows its arms)
			if ( off < closest && away < nearest + 5.0f * view.pixel( position ) ) { closest = off; picked = &object; nearest = away; }
		});
		// a skinned model by its bones: it has no body to hit, its skin is where its joints put it
		float boned = 10.0f * uf::gui::scale();
		const pod::Vector2f mouse = { at.x + 0.5f, at.y + 0.5f };
		for ( auto* owner : scene.getGraph() ) {
			if ( !uf::graph::instanceOf( *owner ) ) continue;
			const auto& model = uf::graph::modelOf( *owner );
			if ( model.skins.empty() ) continue;
			auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *owner );
			for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) {
				if ( index < 0 || index >= (int32_t) model.nodes.size() ) continue;
				const auto& node = model.nodes[index];
				auto* joint = uf::graph::entityOf( *owner, index );
				auto* above = node.parent < (int32_t) model.nodes.size() ? uf::graph::entityOf( *owner, node.parent ) : NULL;
				if ( !joint || !above ) continue;
				const auto head = ::placeOf( *above ), tail = ::placeOf( *joint );
				const auto a = view.project( head ), b = view.project( tail );
				if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
				const pod::Vector2f ab = { b.x - a.x, b.y - a.y };
				const float span = ab.x * ab.x + ab.y * ab.y;
				const float t = span > 1.0e-6f ? std::clamp( ( ( mouse.x - a.x ) * ab.x + ( mouse.y - a.y ) * ab.y ) / span, 0.0f, 1.0f ) : 0.0f;
				const float off = std::hypot( a.x + ab.x * t - mouse.x, a.y + ab.y * t - mouse.y );
				const float away = uf::vector::norm( head + ( tail - head ) * t - ray.origin );
				if ( off < boned && away < nearest ) { boned = off; picked = (uf::Object*) owner; nearest = away; }
			}
		}
		return picked;
	}
	// the skeleton of what is selected (a skinned model, one of its meshes or bones): each joint with the joint it hangs from
	struct Bone { uf::Object* joint = NULL; uf::Object* parent = NULL; };
	uf::stl::vector<Bone> skeleton;
	uf::Object* hoveredJoint = NULL;
	void findSkeleton() {
		::skeleton.clear();
		auto* chosen = ::selection();
		if ( !chosen ) return;
		uf::Object* root = NULL;
		if ( uf::graph::instanceOf( *chosen ) ) root = chosen; else uf::graph::nodeOf( *chosen, &root );
		if ( !root || uf::graph::modelOf( *root ).skins.empty() ) return;
		const auto& model = uf::graph::modelOf( *root );
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *root );
		uf::stl::unordered_set<int32_t> in;
		for ( const auto& name : model.skins ) for ( auto index : resources.skins[name].joints ) in.insert( index );
		for ( auto index : in ) {
			auto* joint = index < (int32_t) model.nodes.size() ? uf::graph::entityOf( *root, index ) : NULL;
			if ( !joint ) continue;
			const auto& node = model.nodes[index];
			Bone bone; bone.joint = joint;
			if ( in.count( node.parent ) ) bone.parent = uf::graph::entityOf( *root, node.parent );
			::skeleton.emplace_back( bone );
		}
	}
	pod::Vector3f placeOf( uf::Object& entity ) { return uf::transform::flatten( entity.getComponent<pod::Transform<>>() ).position; }
	// the joint whose dot the mouse is on
	uf::Object* jointAt( const pod::Vector2f& at ) {
		const auto view = ::view();
		uf::Object* nearest = NULL;
		float best = 8.0f * uf::gui::scale();
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::placeOf( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float d = std::hypot( p.x - at.x, p.y - at.y );
			if ( d < best ) { best = d; nearest = bone.joint; }
		}
		return nearest;
	}
	// over everything (a bone inside a body is seen): a diamond from a joint to each it holds, a dot at each joint; the selected one's orange, the hovered yellow
	void drawSkeleton() {
		if ( ::skeleton.empty() ) return;
		const auto view = ::view();
		const float toGui = (float) uf::renderer::settings::width / ::viewport().x / uf::gui::scale();
		auto* chosen = ::selection();
		const pod::Vector4f plain = { 0.6f, 0.7f, 0.9f, 0.85f }, picked = { 1.0f, 0.55f, 0.1f, 1.0f }, lit = { 1.0f, 0.85f, 0.2f, 1.0f };
		auto colourOf = [&]( const uf::Object* joint ) { return joint == chosen ? picked : joint == ::hoveredJoint ? lit : plain; };
		for ( auto& bone : ::skeleton ) {
			if ( !bone.parent ) continue;
			const auto a = view.project( ::placeOf( *bone.parent ) ), b = view.project( ::placeOf( *bone.joint ) );
			if ( a.z <= 0.0f || b.z <= 0.0f ) continue;
			const pod::Vector2f head = { a.x * toGui, a.y * toGui }, tail = { b.x * toGui, b.y * toGui };
			const pod::Vector2f along = tail - head;
			const float length = std::sqrt( along.x * along.x + along.y * along.y );
			if ( length < 1.0f ) continue;
			const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( std::clamp( length * 0.12f, 1.5f, 7.0f ) / length );
			const pod::Vector2f waist = head + along * 0.15f;
			auto colour = colourOf( bone.parent ); // (a bone is its head joint's)
			auto fill = colour; fill.w = 0.25f;
			uf::gui::quad( head, waist + side, tail, waist - side, fill );
			uf::gui::line( head, waist + side, 1.5f, colour ); uf::gui::line( waist + side, tail, 1.5f, colour );
			uf::gui::line( tail, waist - side, 1.5f, colour ); uf::gui::line( waist - side, head, 1.5f, colour );
		}
		for ( auto& bone : ::skeleton ) {
			const auto p = view.project( ::placeOf( *bone.joint ) );
			if ( p.z <= 0.0f ) continue;
			const float r = bone.joint == chosen || bone.joint == ::hoveredJoint ? 4.0f : 3.0f;
			uf::gui::rect( { p.x * toGui - r, p.y * toGui - r, r * 2.0f, r * 2.0f }, colourOf( bone.joint ) );
		}
	}

	// the selection's transform in the world, and back to its own (under its parent)
	pod::Transform<> worldOf( uf::Object& entity ) { return uf::transform::flatten( entity.getComponent<pod::Transform<>>() ); }
	void put( uf::Object& entity, const pod::Transform<>& world ) {
		auto& local = entity.getComponent<pod::Transform<>>();
		if ( !local.reference ) { local.position = world.position; local.orientation = world.orientation; local.scale = world.scale; return; }
		const auto parent = uf::transform::flatten( *local.reference );
		const auto inverse = uf::quaternion::inverse( parent.orientation );
		local.position = uf::quaternion::rotate( inverse, world.position - parent.position ) / parent.scale;
		local.orientation = uf::quaternion::normalize( uf::quaternion::multiply( inverse, world.orientation ) );
		local.scale = world.scale / parent.scale;
	}
	struct Edits;
	Edits& edited( uf::Object& entity );
	void moved( uf::Object& entity, const pod::Transform<>& before );
	void handle( const pod::Vector2i& mouse, bool panel, bool snapping ) {
		using namespace uf::inputs::kbm::states;
		auto* chosen = ::selection();
		const bool movable = chosen && chosen->hasComponent<pod::Transform<>>();
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		const bool press = ::pressed( Mouse1 );
		if ( ::mapShape( mouse, panel, press, snapping ) ) return; // (Mapping mode's elements: what is chosen of them, their handles)
		if ( ::gizmo.active != uf::gizmo::NONE ) {
			if ( !Mouse1 || !movable ) { uf::gizmo::end( ::gizmo ); if ( ::mapper.moving && chosen ) ::mapMoved( *chosen ); else ::commit(); ::mapper.moving = false; ::warped = {}; return; }
			const auto before = chosen->getComponent<pod::Transform<>>();
			// (where the mouse would be, had the window no edges: it is wrapped round them)
			// (a mapped object in Mapping mode snaps to its grid unless Ctrl is held, as Hammer's: the other way round from the rest)
			const bool gridded = ::mapper.moving && ::mapper.on;
			::gizmo.snaps[0] = gridded ? ::mapper.step : 0.25f;
			::put( *chosen, uf::gizmo::drag( ::gizmo, view, { at.x + ::warped.x, at.y + ::warped.y }, gridded ? !snapping : snapping ) );
			if ( !::mapper.moving ) ::moved( *chosen, before ); // (a mapped object's place is the map's: written into it as the drag ends)
			const auto jump = uf::gui::wrapMouse();
			::warped = { ::warped.x - jump.x, ::warped.y - jump.y };
			return;
		}
		if ( ::mapHandle( mouse, panel, press ) ) return; // (the mapper's tools: what they take is not a pick)
		if ( movable && !panel ) uf::gizmo::hover( ::gizmo, view, ::worldOf( *chosen ), at ); else ::gizmo.hovered = uf::gizmo::NONE;
		::hoveredJoint = panel || ::gizmo.hovered != uf::gizmo::NONE ? NULL : ::jointAt( at );
		if ( !press || panel ) return;
		if ( movable && uf::gizmo::begin( ::gizmo, view, ::worldOf( *chosen ), at ) ) {
			::warped = {};
			if ( ::mappedId( *chosen ) ) { ::commit(); ::mapper.moving = true; uf::stl::writer w; uf::geom::toStream( ::mapper.geom, w ); ::mapper.before = w.data(); }
			else { ::begin( *chosen ); ::moving(); }
			return;
		}
		if ( ::hoveredJoint ) { ::choose( ::hoveredJoint ); return; }
		::choose( ::pick( mouse ) );
	}

	// the selection in the middle of the view, near enough to fill some of it
	void frame() {
		auto* chosen = ::selection();
		if ( !chosen ) return;
		if ( chosen->hasComponent<pod::PhysicsBody>() ) {
			const auto bounds = impl::computeAABB( chosen->getComponent<pod::PhysicsBody>() );
			::orbit.pivot = ( bounds.min + bounds.max ) * 0.5f;
			::orbit.distance = std::clamp( uf::vector::norm( bounds.max - bounds.min ) * 1.5f, 1.0f, ::reach() * 0.25f );
		} else if ( chosen->hasComponent<pod::Transform<>>() ) {
			::orbit.pivot = uf::transform::flatten( chosen->getComponent<pod::Transform<>>() ).position;
			::orbit.distance = 4.0f;
		}
	}
	void box( const pod::AABB& bounds, const pod::Vector4f& colour ) {
		const auto& a = bounds.min; const auto& b = bounds.max;
		const pod::Vector3f c[8] = { { a.x, a.y, a.z }, { b.x, a.y, a.z }, { b.x, b.y, a.z }, { a.x, b.y, a.z }, { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z } };
		const int edges[12][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) uf::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	// a cross the same size on screen wherever it is
	// a cross `size` long in the world
	void crossOf( const pod::Vector3f& at, float size, const pod::Vector4f& colour ) {
		uf::debug::drawLine( at - pod::Vector3f{ size, 0, 0 }, at + pod::Vector3f{ size, 0, 0 }, colour );
		uf::debug::drawLine( at - pod::Vector3f{ 0, size, 0 }, at + pod::Vector3f{ 0, size, 0 }, colour );
		uf::debug::drawLine( at - pod::Vector3f{ 0, 0, size }, at + pod::Vector3f{ 0, 0, size }, colour );
	}
	void cross( const pod::Vector3f& at, float pixels, const pod::Vector4f& colour ) {
		const auto eye = uf::editor::transformOf( ::orbit ).position;
		::crossOf( at, pixels * 2.0f * std::tan( ::lens.fov * 0.5f ) * uf::vector::norm( at - eye ) / ::viewport().y, colour );
	}
	// a box in a transform's space: its corners turned, scaled and put where it is
	void turnedBox( const pod::AABB& local, const pod::Transform<>& t, const pod::Vector4f& colour ) {
		pod::Vector3f c[8];
		for ( int i = 0; i < 8; ++i ) {
			const pod::Vector3f corner = { i & 1 ? local.max.x : local.min.x, i & 2 ? local.max.y : local.min.y, i & 4 ? local.max.z : local.min.z };
			c[i] = t.position + uf::quaternion::rotate( t.orientation, corner * t.scale );
		}
		const int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for ( auto& e : edges ) uf::debug::drawLine( c[e[0]], c[e[1]], colour );
	}
	void circle( const pod::Vector3f& centre, const pod::Vector3f& u, const pod::Vector3f& v, float radius, const pod::Vector4f& colour ) {
		const int count = 32;
		for ( int k = 0; k < count; ++k ) {
			const float a = 2.0f * PI * k / count, b = 2.0f * PI * ( k + 1 ) / count;
			uf::debug::drawLine( centre + ( u * std::cos( a ) + v * std::sin( a ) ) * radius, centre + ( u * std::cos( b ) + v * std::sin( b ) ) * radius, colour );
		}
	}
	// a little out from what it is drawn about, or its surfaces hide it (lines on a face fight it for depth)
	pod::AABB grown( const pod::AABB& box ) {
		const pod::Vector3f out = uf::vector::max( ( box.max - box.min ) * 0.02f, pod::Vector3f{ 0.005f, 0.005f, 0.005f } );
		return { box.min - out, box.max + out };
	}
	float grown( float radius ) { return radius * 1.02f + 0.005f; }
	// a body as the physics has it: its shape turned as it is (a mesh's or a hull's by the box of it: its triangles could be a whole map)
	void shape( const pod::PhysicsBody& body, const pod::Vector4f& colour ) {
		for ( const pod::PhysicsBody* part = &body; part; part = part->next ) {
			const auto t = impl::getTransform( *part );
			const auto& collider = part->collider;
			const auto x = uf::quaternion::rotate( t.orientation, pod::Vector3f{ 1, 0, 0 } ), y = uf::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 1, 0 } ), z = uf::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 0, 1 } );
			switch ( collider.type ) {
				case pod::ShapeType::OBB: ::turnedBox( ::grown( pod::AABB{ collider.obb.center - collider.obb.extent, collider.obb.center + collider.obb.extent } ), t, colour ); break;
				case pod::ShapeType::SPHERE: {
					const float r = ::grown( collider.sphere.radius );
					::circle( t.position, x, y, r, colour ); ::circle( t.position, x, z, r, colour ); ::circle( t.position, y, z, r, colour );
				} break;
				case pod::ShapeType::CAPSULE: {
					const auto up = uf::quaternion::rotate( t.orientation, collider.capsule.up );
					const float length = uf::vector::norm( up ), r = ::grown( collider.capsule.radius );
					const auto along = length > 1.0e-6f ? up * ( 1.0f / length ) : y;
					const auto across = std::fabs( uf::vector::dot( along, x ) ) < 0.9f ? uf::vector::normalize( uf::vector::cross( along, x ) ) : uf::vector::normalize( uf::vector::cross( along, z ) );
					const auto other = uf::vector::cross( along, across );
					for ( float end : { 1.0f, -1.0f } ) { ::circle( t.position + up * end, across, other, r, colour ); ::circle( t.position + up * end, along, across, r, colour ); ::circle( t.position + up * end, along, other, r, colour ); }
					for ( const auto& side : { across, other } ) for ( float s : { 1.0f, -1.0f } ) uf::debug::drawLine( t.position + up + side * ( r * s ), t.position - up + side * ( r * s ), colour );
				} break;
				case pod::ShapeType::MESH:
				case pod::ShapeType::CONVEX_HULL:
					if ( collider.mesh.bvh ) { ::turnedBox( ::grown( collider.mesh.bvh->rootBounds ), t, colour ); break; }
					[[fallthrough]];
				default: ::box( ::grown( impl::computeAABB( *part ) ), colour ); break;
			}
		}
	}
	// a node's mesh by its own box (the primitives', in its space), turned as its entity is
	bool meshBox( uf::Object& root, const pod::Node& node, const pod::Vector4f& colour ) {
		const auto& model = uf::graph::modelOf( root );
		auto* entity = uf::graph::entityOf( root, (int32_t) ( &node - model.nodes.data() ) );
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.primitives.size() || !entity ) return false;
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( root );
		auto it = resources.primitives.map.find( model.primitives[node.mesh] );
		if ( it == resources.primitives.map.end() || it->second.empty() ) return false;
		pod::AABB bounds = { it->second.front().instance.bounds.min, it->second.front().instance.bounds.max };
		for ( const auto& primitive : it->second ) { bounds.min = uf::vector::min( bounds.min, primitive.instance.bounds.min ); bounds.max = uf::vector::max( bounds.max, primitive.instance.bounds.max ); }
		::turnedBox( ::grown( bounds ), uf::transform::flatten( entity->getComponent<pod::Transform<>>() ), colour );
		return true;
	}
	// what is selected, as it is: its body's shape, or its mesh's box (a model's: each of its meshes'), or a mark where it is
	void volume( uf::Object& entity, const pod::Vector4f& colour ) {
		if ( entity.hasComponent<pod::PhysicsBody>() ) { ::shape( entity.getComponent<pod::PhysicsBody>(), colour ); return; }
		// a skinned model (or a mesh of one) by its skeleton as it is posed: its meshes' boxes are of the pose they were bound in
		if ( !::skeleton.empty() && !::joints.count( &entity ) ) {
			pod::AABB around = { ::placeOf( *::skeleton.front().joint ), ::placeOf( *::skeleton.front().joint ) };
			for ( auto& bone : ::skeleton ) { const auto p = ::placeOf( *bone.joint ); around.min = uf::vector::min( around.min, p ); around.max = uf::vector::max( around.max, p ); }
			const float pad = uf::vector::norm( around.max - around.min ) * 0.15f; // (the top joint is the neck, the head is past it)
			::box( { around.min - pod::Vector3f{ pad, pad, pad }, around.max + pod::Vector3f{ pad, pad, pad } }, colour );
			return;
		}
		uf::Object* root = NULL;
		if ( auto* node = uf::graph::nodeOf( entity, &root ); node && root && ::meshBox( *root, *node, colour ) ) return;
		if ( uf::graph::instanceOf( entity ) ) {
			bool any = false;
			for ( const auto& node : uf::graph::modelOf( entity ).nodes ) any = ::meshBox( entity, node, colour ) || any;
			if ( any ) return;
		}
		if ( entity.hasComponent<pod::Transform<>>() ) ::cross( uf::transform::flatten( entity.getComponent<pod::Transform<>>() ).position, 10.0f, colour );
	}
	// the joints of what is selected (as the physics draws them) and the bodies at their other ends
	void constraintsOf( uf::Object& entity ) {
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

	// how what is selected is shown (`engine.editor.selection`): its shape (`volume`), a line round its pixels (the renderer's `outline` post pass), or both
	enum class Look : uint8_t { SHAPE, OUTLINE, BOTH } look = Look::OUTLINE;
	// engine.editor as it is read (a block of uf::settings): what can be added, how what is selected is shown as it is opened
	struct EditorSettings {
		ext::json::Value add;
		uf::stl::string selection = "outline";
		static const uf::property::Table& properties() {
			using Self = EditorSettings;
			static const auto table = uf::property::table<Self>( "editor", {
				UF_PROPERTY( add, "add", "Add menu items: name and file, or definition" ),
				UF_PROPERTY( selection, "selection", "selection display: shape, outline, or both" ).among( { "shape", "outline", "both" } ),
			} );
			return table;
		}
	} editorSettings;
	static uf::StaticInitialization editorBlock( []{ uf::settings::add( "engine.editor", ::editorSettings ); } );
	const char* nameOf( Look look ) { return look == Look::SHAPE ? "shape" : look == Look::OUTLINE ? "outline" : "both"; }
	bool lookOf( const uf::stl::string& name ) {
		for ( auto l : { Look::SHAPE, Look::OUTLINE, Look::BOTH } ) if ( name == ::nameOf( l ) ) { ::look = l; return true; }
		return false;
	}
	// the objects that draw an entity and what is under it, as many as the pass takes
	void objectsOf( uf::Object& entity, uf::stl::vector<uf::renderer::ObjectId>& objects, size_t depth = 0 ) {
		const auto add = [&]( const uf::Object& root, const pod::Node& node ) {
			const auto object = uf::graph::objectOf( root, (int32_t) ( &node - uf::graph::modelOf( root ).nodes.data() ) );
			if ( node.mesh < 0 || !object || objects.size() >= 64 ) return;
			if ( std::find( objects.begin(), objects.end(), object ) == objects.end() ) objects.emplace_back( object );
		};
		uf::Object* root = NULL;
		if ( const auto* node = uf::graph::nodeOf( entity, &root ) ) add( *root, *node );
		else if ( uf::graph::instanceOf( entity ) ) { for ( const auto& node : uf::graph::modelOf( entity ).nodes ) add( entity, node ); }
		if ( depth < 8 ) for ( auto* child : entity.getChildren() ) ::objectsOf( *(uf::Object*) child, objects, depth + 1 );
	}
	size_t outlined = 0;
	// the line round what is selected, if it is drawn with objects and the renderer has the pass; how many objects it is round
	size_t outline( uf::Object* chosen ) {
		auto& scene = uf::scene::getCurrentScene();
		if ( !scene.hasComponent<pod::SceneView>() ) return 0;
		uf::stl::vector<uf::renderer::ObjectId> objects;
		if ( chosen && ::look != Look::SHAPE ) ::objectsOf( *chosen, objects );
		uf::renderer::PostParams values;
		if ( !objects.empty() ) {
			values["scale"] = { uf::gui::scale() };
			// drawn before tonemap and gamma, so its colour is undone through them
			float exposure = 1.0f, gamma = 1.0f;
			uf::property::get( scene, "light.exposure", exposure );
			uf::property::get( scene, "light.gamma", gamma );
			values["exposure"] = { exposure };
			values["gamma"] = { gamma };
		}
		// (a renderer whose view has no such pass draws no line: the shape is drawn instead)
		if ( !uf::renderer::outlineObjects( scene.getComponent<pod::SceneView>().id, objects, values ) ) return 0;
		return objects.size();
	}

	// the bodiless things' marks, and what is selected: its shape (a body's, its meshes' boxes, a bigger mark) unless a line is round it
	void marks() {
		const pod::Vector4f orange = { 1.0f, 0.55f, 0.1f, 1 };
		auto* chosen = ::selection();
		// (the eye's once, not a mark's; one off the screen or behind it is not drawn: a scene of thousands)
		const auto view = ::view();
		::bodiless( [&]( uf::Object& object, const pod::Vector3f& position ) {
			if ( &object == chosen ) return;
			const auto at = view.project( position );
			if ( at.z <= 0.0f || at.x < -8.0f || at.y < -8.0f || at.x > view.size.x + 8.0f || at.y > view.size.y + 8.0f ) return;
			::crossOf( position, 5.0f * view.pixel( position ), { 0.6f, 0.6f, 0.65f, 1 } );
		});
		::outlined = ::outline( chosen );
		if ( !chosen ) return;
		if ( ::look != Look::OUTLINE || ::outlined == 0 ) ::volume( *chosen, orange );
		::constraintsOf( *chosen );
	}

	// what is changed: by its persistent ID (uf::description::idOf: what its file says it as; a graph's node's, found again with its region away and back, or its
	// graph read again with its nodes in another order), else (one the game or a script made: none) by its uid, changed here and never saved; a graph's node of no
	// ID of its own (one saying an ID another said first) by its root's uid and its place there, while that is here (taken out and put back by it)
	struct Key {
		uf::stl::string id;
		size_t uid = 0; // (none of its own)
		int32_t node = -1;
		bool operator==( const Key& other ) const { return id == other.id && uid == other.uid && node == other.node; }
		bool operator!=( const Key& other ) const { return !( *this == other ); }
		size_t hash() const { size_t seed = 0; uf::hash( seed, id, uid, node ); return seed; }
	};
	bool nodeOf( uf::Object& entity, uf::Object*& owner, int32_t& index );
	uf::Object* byUid( size_t uid );
	uf::stl::unordered_map<uf::stl::string, size_t> found; // (an ID's entity as it was last found, by its uid: looked at first)
	Key keyOf( uf::Object& entity ) {
		auto id = uf::description::idOf( entity );
		if ( id.empty() ) {
			uf::Object* root = NULL; int32_t index = -1;
			if ( ::nodeOf( entity, root, index ) ) return { "", root->getUid(), index };
			return { "", entity.getUid() };
		}
		::found[id] = entity.getUid();
		return { std::move( id ) };
	}
	bool under( uf::Entity& root, const uf::Entity* entity ) {
		for ( auto* child : root.getChildren() ) if ( child == entity || ::under( *child, entity ) ) return true;
		return false;
	}
	// where what is changed is now: its entity (none: away with its region, or taken out); one of a graph's nodes, the root that is no node's, its nodes' IDs from
	// there (one of a graph a node holds: that node's, then its own) and, while each on the way is here, the root of the instance it is of and its place there
	struct Place {
		uf::Object* entity = NULL;
		uf::Object* top = NULL;
		uf::stl::vector<uf::stl::string> nodes;
		uf::Object* root = NULL;
		int32_t index = -1;
		bool isNode() const { return top != NULL; }
	};
	// what the IDs of a root's nodes are under (uf::description::idOf): its own ID, or, one a file places whole, its graph's file; "" none
	uf::stl::string nodesUnder( uf::Object& root ) {
		const auto id = uf::description::idOf( root );
		if ( id.empty() ) return "";
		return id.find( '#' ) == uf::stl::string::npos ? uf::graph::fileOf( root ) + "#" : id + "/";
	}
	Place placeOf( const Key& key ) {
		Place place;
		auto& scene = uf::scene::getCurrentScene();
		uf::Object* entity = NULL;
		if ( key.id.empty() && key.node >= 0 ) {
			// (a node of no ID: by its place in its root's instance, while that is here; changed as what has no ID is, its entity's own)
			auto* root = ::byUid( key.uid );
			if ( !root || !uf::graph::instanceOf( *root ) || key.node >= (int32_t) uf::graph::modelOf( *root ).nodes.size() ) return place;
			place.root = root;
			place.index = key.node;
			if ( auto* e = uf::graph::entityOf( *root, key.node ); e && ::under( *root, e ) ) place.entity = e;
			return place;
		}
		if ( key.id.empty() ) entity = ::byUid( key.uid );
		else if ( const auto it = ::found.find( key.id ); it != ::found.end() ) if ( auto* e = ::byUid( it->second ); e && uf::description::idOf( *e ) == key.id ) entity = e;
		if ( !entity && !key.id.empty() ) {
			// a node, here or away: under the nodes of a root that is no node's; else one of a file's entities (each one's ID found on the way kept: looked at first)
			scene.process( [&]( uf::Entity* e ) {
				auto& object = e->as<uf::Object>();
				if ( place.top || !uf::graph::instanceOf( object ) || uf::graph::nodeOf( object ) ) return;
				const auto under = ::nodesUnder( object );
				if ( under.empty() || !key.id.starts_with( under ) ) return;
				auto nodes = uf::string::split( key.id.substr( under.size() ), "/" );
				if ( nodes.empty() || uf::graph::nodeOf( uf::graph::modelOf( object ), nodes.front() ) < 0 ) return;
				place.top = &object;
				place.nodes = std::move( nodes );
			});
			uf::stl::unordered_set<uf::stl::string> seen; // (one of an ID said twice, a file listed twice: the first)
			if ( !place.top ) scene.process( [&]( uf::Entity* e ) {
				auto id = uf::description::idOf( *e );
				if ( id.empty() || !seen.insert( id ).second ) return;
				if ( id == key.id ) entity = &e->as<uf::Object>();
				::found[std::move( id )] = e->getUid();
			});
		}
		if ( entity ) {
			// (a node: up its roots to the one that is no node's)
			uf::Object* root = NULL; int32_t index = -1;
			for ( uf::Object* at = entity; ::nodeOf( *at, root, index ); at = root ) {
				if ( !place.top ) { place.root = root; place.index = index; }
				place.nodes.insert( place.nodes.begin(), uf::graph::idOf( uf::graph::modelOf( *root ), index ) );
				place.top = root;
			}
			// (one the game took out is still its node's: only one under its root is there)
			place.entity = !place.root || ::under( *place.root, entity ) ? entity : NULL;
			if ( place.entity && !key.id.empty() ) ::found[key.id] = entity->getUid();
			return place;
		}
		// (down its nodes by their IDs while each on the way is here: the last's root and place, and its entity)
		uf::Object* at = place.top;
		for ( size_t n = 0; at && uf::graph::instanceOf( *at ) && n < place.nodes.size(); ++n ) {
			const auto index = uf::graph::nodeOf( uf::graph::modelOf( *at ), place.nodes[n] );
			if ( index < 0 ) break;
			if ( n + 1 == place.nodes.size() ) { place.root = at; place.index = index; break; }
			at = uf::graph::entityOf( *at, index );
		}
		if ( auto* e = place.root ? uf::graph::entityOf( *place.root, place.index ) : NULL; e && ::under( *place.root, e ) ) {
			place.entity = e;
			::found[key.id] = e->getUid();
		}
		return place;
	}
	// what is changed now: the entity, or the node's (NULL while its region is away)
	uf::Object* entityOf( const Key& key ) { return ::placeOf( key ).entity; }
	// a node's delta in its instance: the editor's (made over what the rest say), else what its root's layers say of it, as one: where they place it by an offset
	// from where it is put under them, placed outright there (the editor's, over the rest, puts it there again, not that far further)
	std::shared_ptr<const uf::description::Description> deltaIn( const uf::Object& root, int32_t index ) {
		using Description = uf::description::Description;
		const auto& model = uf::graph::modelOf( root );
		if ( index < 0 || index >= (int32_t) model.nodes.size() ) return NULL;
		if ( const auto* deltas = root.getComponentPointer<uf::graph::Deltas>() ) if ( const auto found = deltas->nodes.find( uf::graph::idOf( model, index ) ); found != deltas->nodes.end() && found->second ) return found->second;
		const auto layers = uf::graph::deltasOf( root, index );
		if ( layers.empty() ) return NULL;
		if ( layers.size() == 1 && !( layers.front()->transformSet & Description::OFFSET ) ) return layers.front();
		auto merged = std::make_shared<Description>( *layers.front() );
		for ( size_t i = 1; i < layers.size(); ++i ) uf::description::overlay( *merged, *layers[i] );
		if ( merged->transformSet & Description::OFFSET ) {
			uf::stl::vector<const Description*> all;
			if ( const auto& node = model.nodes[index].description ) { all = node->chain(); std::reverse( all.begin(), all.end() ); }
			for ( const auto& layer : layers ) all.emplace_back( layer.get() );
			const auto at = uf::description::placed( all );
			merged->transform.position = at.position;
			merged->transform.orientation = at.orientation;
			merged->transformSet = (uint8_t) ( ( merged->transformSet & ~Description::OFFSET ) | Description::POSITION | Description::ORIENTATION );
		}
		return merged;
	}
	// a node's delta: what it is made with over what its importer made (what its file says, under what the editor says); what is changed of it is a delta
	// made over it, the editor's, which it is made with again (and saved from). One of an instance a node holds is in that node's, among its `deltas`
	std::shared_ptr<const uf::description::Description> deltaOf( const Place& place ) {
		if ( place.root ) return ::deltaIn( *place.root, place.index );
		// (a node of an instance of a node that is away: what the top root's delta of that node says of it)
		if ( !place.top || place.nodes.size() < 2 ) return NULL;
		const auto outer = ::deltaIn( *place.top, uf::graph::nodeOf( uf::graph::modelOf( *place.top ), place.nodes.front() ) );
		const uf::description::Description* at = outer.get();
		for ( size_t n = 1; at && n < place.nodes.size(); ++n ) at = at->delta( uf::description::Id::of( place.nodes[n] ) );
		return at ? std::shared_ptr<const uf::description::Description>( outer, at ) : NULL; // (held by its outer's)
	}
	std::shared_ptr<const uf::description::Description> deltaOf( const Key& key ) { return ::deltaOf( ::placeOf( key ) ); }
	// whether two deltas say the same, by their bytes (none is none)
	bool same( const std::shared_ptr<const uf::description::Description>& a, const std::shared_ptr<const uf::description::Description>& b ) {
		if ( a == b ) return true;
		if ( !a || !b ) return false;
		return uf::description::toStream( *a ) == uf::description::toStream( *b );
	}
	// a node's delta, as it is now (or as it was: none, none of it)
	uf::description::Description deltaCopy( const Key& key ) { const auto delta = ::deltaOf( key ); return delta ? *delta : uf::description::Description{}; }
	void described( const Key& key, std::shared_ptr<const uf::description::Description> delta ) {
		if ( key.id.empty() ) return; // (none of its own to keep it by)
		const auto place = ::placeOf( key );
		if ( !place.isNode() ) return;
		const auto& nodes = place.nodes;
		const auto id = uf::description::Id::of( nodes.back() );
		if ( delta && delta->id != id ) { auto own = *delta; own.id = id; delta = std::make_shared<const uf::description::Description>( std::move( own ) ); }
		if ( place.root ) {
			auto& deltas = place.root->getComponent<uf::graph::Deltas>().nodes;
			if ( delta ) deltas[nodes.back()] = delta;
			else deltas.erase( nodes.back() );
		}
		// (kept where its instance is made from as its node is made again: among the deltas of the top root's delta of that node)
		if ( nodes.size() < 2 ) return;
		const auto was = ::deltaIn( *place.top, uf::graph::nodeOf( uf::graph::modelOf( *place.top ), nodes.front() ) );
		if ( !was && !delta ) return;
		auto said = was ? *was : uf::description::Description{};
		said.id = uf::description::Id::of( nodes.front() );
		// (down the deltas on the way to it, each made where there is none)
		const auto byId = []( const uf::description::Description& a, const uf::description::Description& b ) { return a.id < b.id; };
		auto* at = &said;
		for ( size_t n = 1; n < nodes.size(); ++n ) {
			const auto on = uf::description::Id::of( nodes[n] );
			auto it = std::find_if( at->deltas.begin(), at->deltas.end(), [&]( const uf::description::Description& d ) { return d.id == on; } );
			const bool last = n + 1 == nodes.size();
			if ( it == at->deltas.end() ) {
				if ( !delta ) return; // (nothing of it there to take out)
				uf::description::Description made;
				made.id = on;
				it = at->deltas.insert( std::upper_bound( at->deltas.begin(), at->deltas.end(), made, byId ), std::move( made ) );
			}
			if ( !last ) { at = &*it; continue; }
			if ( delta ) *it = *delta;
			else at->deltas.erase( it );
		}
		place.top->getComponent<uf::graph::Deltas>().nodes[nodes.front()] = std::make_shared<const uf::description::Description>( std::move( said ) );
	}

	// where what is changed is written: a file, and its place there by IDs (one of its entities: theirs on the way to it, its `entities`; a graph's node: where
	// the entity of its graph's root that is no node's is said, then its nodes' on the way to it, their deltas; neither: the file whole, an entity's own), or nowhere
	struct Target {
		uf::stl::string file;
		uf::stl::vector<uf::stl::string> at; // (its file's entities')
		uf::stl::vector<uf::stl::string> nodes; // (a node's)
		uf::stl::string name; // (a node's)
		uf::stl::string why; // why there is none
		bool node() const { return !nodes.empty(); }
	};
	Target targetOf( const Key& key, uf::Object* entity );
	// one of a file's entities by its ID (file#7; one of an instance's prefab's, file#7/1): the file, and its entities' IDs on the way to it
	bool entryOf( const uf::stl::string& id, uf::stl::string& file, uf::stl::vector<uf::stl::string>& at ) {
		const auto hash = id.find( '#' );
		if ( hash == uf::stl::string::npos ) return false;
		file = id.substr( 0, hash );
		at = uf::string::split( id.substr( hash + 1 ), "/" );
		return !file.empty() && !at.empty();
	}
	// what was changed: as it was loaded (to revert to), and what of it (to save): its transform, each property changed (uf::property, by its name) as its codec
	// packs it, a node's delta
	struct Edits {
		pod::Transform<> transform;
		bool moved = false;
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::vector<uint8_t>>> loaded;
		uf::stl::vector<uf::stl::string> reset; // (back to what is under it: its key taken out of what it is written into, not set)
		std::shared_ptr<const uf::description::Description> delta;
		bool resets( const uf::stl::string& name ) const { return std::find( reset.begin(), reset.end(), name ) != reset.end(); }
		// what of its properties is written as it is: each changed, but what is reset
		uf::stl::vector<uf::stl::string> sets() const { uf::stl::vector<uf::stl::string> out; for ( const auto& p : loaded ) if ( !resets( p.first ) ) out.emplace_back( p.first ); return out; }
	};
	uf::stl::unordered_map<Key, Edits> edits;
	Edits& edited( const Key& key, uf::Object* entity ) {
		auto it = ::edits.find( key );
		if ( it != ::edits.end() ) return it->second;
		auto& made = ::edits[key];
		if ( entity && entity->hasComponent<pod::Transform<>>() ) made.transform = entity->getComponent<pod::Transform<>>();
		made.delta = ::deltaOf( key );
		return made;
	}
	Edits& edited( uf::Object& entity ) { return ::edited( ::keyOf( entity ), &entity ); }
	// properties of an entity said in a description as what holds them has them (`said`: else taken out of it)
	void carried( uf::description::Description& into, uf::Object& entity, const uf::stl::vector<uf::stl::string>& names, bool said = true );
	// what was changed of a node, put into its delta from what holds it now: a property (whole), and where it was moved to
	void describe( uf::Object& entity, const Key& key, const uf::stl::string& name );
	void describeTransform( uf::Object& entity, const Key& key, const Edits& made );
	// a property as it was before its first change
	void kept( Edits& made, const uf::stl::string& name, const uf::stl::vector<uint8_t>& was ) {
		for ( const auto& p : made.loaded ) if ( p.first == name ) return;
		made.loaded.emplace_back( name, was );
	}
	void moved( uf::Object& entity, const pod::Transform<>& before ) {
		const auto& now = entity.getComponent<pod::Transform<>>();
		if ( now.position == before.position && now.orientation == before.orientation && now.scale == before.scale ) return;
		const auto key = ::keyOf( entity );
		const bool first = !::edits.count( key );
		auto& made = ::edited( key, &entity );
		if ( first ) made.transform = before;
		made.moved = true;
		::describeTransform( entity, key, made );
	}
	void revert( uf::Object& entity ) {
		const auto key = ::keyOf( entity );
		auto it = ::edits.find( key );
		if ( it == ::edits.end() ) return;
		::described( key, it->second.delta ); // (a node's: its delta as it was)
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			auto* reference = transform.reference;
			transform = it->second.transform;
			transform.reference = reference;
		}
		for ( const auto& [ name, was ] : it->second.loaded ) uf::property::unpack( entity, name, was );
		uf::graph::letGo( entity ); // (a bone that was put somewhere goes back to its animation)
		::edits.erase( it );
	}

	// the history (Ctrl+Z, Ctrl+Y): a change is an entity as it was before and after one thing done to it (a drag of a handle, a field from its first edit until none is being edited, a console set, a revert):
	// its transform and each property changed (uf::property: set again on what holds it)
	struct State {
		pod::Transform<> transform;
		bool held = false; // a bone held where it was put
	};
	// an entity added or taken out: what it is made again from (one of a file's entities: its description and what is over it; a file of its own, as the file
	// that lists it lists it; a graph's node: its delta as it was), under what, and where a file says it (what a save writes it into or takes it out of)
	struct Recipe {
		std::shared_ptr<const uf::description::Description> description; uf::stl::vector<const uf::description::Description*> over;
		uf::stl::string scope; // (what its ID is in: an added one's, the file it is to be written into)
		uf::description::Child child;
		std::shared_ptr<const uf::description::Description> delta; bool node = false;
		Key parent;
		Target target;
		bool stated = false; State state; // as it was
	};
	// a property before and after (by its name, as its codec packs it), and whether it was and is back to what is under it (its key taken out as it is saved):
	// what an undo or a redo sets
	struct Swap { uf::stl::string name; uf::stl::vector<uint8_t> before, after; bool resetBefore = false, resetAfter = false; };
	struct Change {
		enum Kind : uint8_t { CHANGED, ADDED, REMOVED, MAPPED } kind = CHANGED;
		Key key;
		State before, after;
		uf::stl::vector<Swap> properties;
		struct { std::shared_ptr<const uf::description::Description> before, after; } described; // a node's delta (what it is made again with)
		bool moved = false;
		Recipe recipe; // an added or a removed one's
		struct { uf::stl::string file; uf::stl::vector<uint8_t> before, after; } mapped; // the map's bytes (the mapper's; the map's add: the file it wrote)
	};
	// what a save writes of what is there, by ID: what the files are to say is (one added, or one taken out after a save put back: what it is made from and
	// where it is written), and is not (one taken out: where it is said)
	uf::stl::unordered_map<uf::stl::string, Recipe> added, removed;
	// how many things a save would write
	size_t toSave() { return ::edits.size() + ::added.size() + ::removed.size() + ( ::mapper.unsaved ? 1 : 0 ); }
	uf::stl::vector<Change> undos, redos;
	Change pending;
	bool open = false;
	State stateOf( uf::Object& entity ) {
		State state;
		if ( entity.hasComponent<pod::Transform<>>() ) state.transform = entity.getComponent<pod::Transform<>>();
		state.held = uf::graph::holding( entity );
		return state;
	}
	bool same( const State& a, const State& b ) {
		return a.transform.position == b.transform.position && a.transform.orientation == b.transform.orientation && a.transform.scale == b.transform.scale && a.held == b.held;
	}
	void restore( uf::Object& entity, const State& state ) {
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			transform.position = state.transform.position; transform.orientation = state.transform.orientation; transform.scale = state.transform.scale;
		}
		if ( !state.held ) uf::graph::letGo( entity );
	}
	// back to what was loaded: its transform and each property changed
	bool loaded( uf::Object& entity, const Edits& made ) {
		const auto now = ::stateOf( entity );
		if ( now.held || !( now.transform.position == made.transform.position && now.transform.orientation == made.transform.orientation && now.transform.scale == made.transform.scale ) ) return false;
		uf::stl::vector<uint8_t> is;
		for ( const auto& [ name, was ] : made.loaded ) if ( !uf::property::pack( entity, name, is ) || is != was ) return false;
		return true;
	}
	void commit() {
		if ( !::open ) return;
		::open = false;
		const auto place = ::placeOf( ::pending.key );
		auto* entity = place.entity; // (the scene too: a graph it has is changed as its)
		const bool node = place.isNode();
		if ( node ) ::pending.described.after = ::deltaOf( place );
		auto& properties = ::pending.properties;
		if ( entity ) {
			::pending.after = ::stateOf( *entity );
			const auto it = ::edits.find( ::pending.key );
			for ( auto& s : properties ) {
				uf::property::pack( *entity, s.name, s.after );
				s.resetAfter = it != ::edits.end() && it->second.resets( s.name );
			}
		} else if ( node ) {
			// (its region went away while it was changed: what its delta says is what is undone)
			::pending.after = ::pending.before;
			properties.clear();
		} else return;
		properties.erase( std::remove_if( properties.begin(), properties.end(), []( const Swap& s ) { return s.before == s.after && s.resetBefore == s.resetAfter; } ), properties.end() ); // (back to what it was)
		if ( ::same( ::pending.before, ::pending.after ) && properties.empty() && ::same( ::pending.described.before, ::pending.described.after ) ) return;
		::undos.emplace_back( std::move( ::pending ) );
		if ( ::undos.size() > 256 ) ::undos.erase( ::undos.begin() );
		::redos.clear();
	}
	// what the entity is (or was, given) as something is begun to be done to it
	void begin( uf::Object& entity, const State* was ) {
		const auto key = ::keyOf( entity );
		if ( ::open && ::pending.key == key ) return;
		::commit();
		::pending = {};
		::pending.key = key;
		::pending.before = was ? *was : ::stateOf( entity );
		::pending.described.before = ::deltaOf( key );
		::open = true;
	}
	// in the change begun: its transform is changed
	void moving() { ::pending.moved = true; }
	// a property about to be set (`before`: as it is): as it was in the change begun (at its first change in it) and in its edits (at its first since it was
	// loaded), to be saved as it is set (not reset)
	void touchedProperty( uf::Object& entity, const uf::stl::string& name, const uf::stl::vector<uint8_t>& before ) {
		auto& made = ::edited( entity );
		if ( std::none_of( ::pending.properties.begin(), ::pending.properties.end(), [&]( const Swap& s ) { return s.name == name; } ) ) ::pending.properties.push_back( { name, before, {}, made.resets( name ) } );
		::kept( made, name, before );
		made.reset.erase( std::remove( made.reset.begin(), made.reset.end(), name ), made.reset.end() );
	}
	// back a change, or on again; what is changed then is unsaved, unless it is back to what was loaded. A node whose region is away has its delta
	// changed, which it is made with as it comes back
	void step( bool back ) {
		::commit();
		auto& from = back ? ::undos : ::redos;
		auto& to = back ? ::redos : ::undos;
		if ( from.empty() ) return;
		auto change = std::move( from.back() );
		from.pop_back();
		if ( change.kind == Change::MAPPED ) { ::mapTo( change.mapped.file, back ? change.mapped.before : change.mapped.after ); to.emplace_back( std::move( change ) ); return; }
		if ( change.kind != Change::CHANGED ) { ::restructure( change, back ); to.emplace_back( std::move( change ) ); return; }
		const auto place = ::placeOf( change.key );
		const bool node = place.isNode();
		auto* entity = place.entity;
		if ( !entity && !node ) return; // (gone)
		const bool first = !::edits.count( change.key );
		auto& made = ::edited( change.key, entity );
		const auto& now = back ? change.after : change.before; // (what one that is away is, as this finds it)
		if ( first && !entity ) made.transform = now.transform;
		made.moved = made.moved || change.moved;
		uf::stl::vector<uint8_t> is;
		for ( const auto& s : change.properties ) {
			// (as it was loaded, of what this changes: as it is now, where nothing was changed yet; written as it is set, its key taken out as it is reset)
			::kept( made, s.name, entity && uf::property::pack( *entity, s.name, is ) ? is : back ? s.after : s.before );
			made.reset.erase( std::remove( made.reset.begin(), made.reset.end(), s.name ), made.reset.end() );
			if ( back ? s.resetBefore : s.resetAfter ) made.reset.emplace_back( s.name );
		}
		if ( node ) ::described( change.key, back ? change.described.before : change.described.after );
		if ( entity ) {
			::restore( *entity, back ? change.before : change.after );
			for ( const auto& s : change.properties ) uf::property::unpack( *entity, s.name, back ? s.before : s.after );
		}
		if ( node ? ::same( ::deltaOf( change.key ), made.delta ) : ::loaded( *entity, made ) ) ::edits.erase( change.key );
		to.emplace_back( std::move( change ) );
	}
	// a revert is a change too
	void reverted( uf::Object& entity ) {
		auto it = ::edits.find( ::keyOf( entity ) );
		if ( it == ::edits.end() ) return;
		::begin( entity );
		uf::stl::vector<uint8_t> now;
		for ( const auto& [ name, was ] : it->second.loaded ) if ( uf::property::pack( entity, name, now ) ) ::pending.properties.push_back( { name, now, {}, it->second.resets( name ) } );
		::pending.moved = it->second.moved;
		::revert( entity );
		::commit();
	}


	// adding, duplicating and taking out: done in the scene now, written into the files when saved, undone as the rest is
	uf::stl::string sceneFile() { auto& scene = uf::scene::getCurrentScene(); return scene.hasComponent<uf::ObjectBehavior::Metadata>() ? scene.getComponent<uf::ObjectBehavior::Metadata>().system.filename : uf::stl::string(); }
	uf::stl::string directoryOf( const uf::stl::string& file ) { const auto at = file.find_last_of( '/' ); return at == uf::stl::string::npos ? uf::stl::string() : file.substr( 0, at + 1 ); }
	uf::stl::string stemOf( const uf::stl::string& file ) {
		auto name = file.substr( file.find_last_of( '/' ) == uf::stl::string::npos ? 0 : file.find_last_of( '/' ) + 1 );
		if ( const auto dot = name.find_last_of( '.' ); dot != uf::stl::string::npos ) name = name.substr( 0, dot );
		// (a copy of a copy is the original's next: light_2's is light_3)
		if ( const auto under = name.find_last_of( '_' ); under != uf::stl::string::npos && under + 1 < name.size() && name.find_first_not_of( "0123456789", under + 1 ) == uf::stl::string::npos ) name = name.substr( 0, under );
		return name.empty() ? uf::stl::string( "entity" ) : name;
	}
	// a file in a folder that is not there (light_2.json, light_3.json, ...)
	uf::stl::string unused( const uf::stl::string& dir, const uf::stl::string& stem ) {
		for ( int n = 2; n < 100000; ++n ) if ( const auto file = FMT_FORMAT( "{}{}_{}.json", dir, stem, n ); !uf::vfs::exists( file ) ) return file;
		return "";
	}
	void filed( uf::Object& entity, const uf::stl::string& file ) {
		auto& system = entity.getComponent<uf::ObjectBehavior::Metadata>().system;
		system.filename = file;
		system.root = uf::io::directory( file );
	}
	// a graph's node that is an entity: its graph's entity and its index
	bool nodeOf( uf::Object& entity, uf::Object*& owner, int32_t& index ) {
		const auto* node = uf::graph::nodeOf( entity, &owner );
		if ( !node ) return false;
		index = (int32_t) ( node - uf::graph::modelOf( *owner ).nodes.data() );
		return true;
	}
	// a file's JSON as its text says it (a pack's description: as its JSON), what an export walks
	ext::json::Value fileJson( const uf::stl::string& file ) {
		if ( uf::vfs::format( file ) == "native" ) { const auto* d = uf::description::load( file ); return d ? uf::description::toJson( *d ) : ext::json::Value(); }
		uf::stl::vector<uint8_t> bytes;
		ext::json::Value j;
		if ( uf::vfs::read( file, bytes ) ) ext::json::decode( j, uf::stl::string( bytes.begin(), bytes.end() ) );
		return j;
	}
	// the file whose assets list an entity's file (what it is under's, up to the scene's), and how it lists it
	uf::stl::string listingOf( uf::Object& entity, uf::description::Child* as = NULL ) {
		const auto& file = entity.getComponent<uf::ObjectBehavior::Metadata>().system.filename;
		if ( file.empty() ) return "";
		for ( uf::Entity* at = entity.hasParent() ? &entity.getParent() : NULL; at; at = at->hasParent() ? &at->getParent() : NULL ) {
			if ( !at->hasComponent<uf::ObjectBehavior::Metadata>() ) continue;
			const auto listing = at->getComponent<uf::ObjectBehavior::Metadata>().system.filename;
			const auto* said = listing.empty() ? NULL : uf::description::load( listing );
			if ( !said ) continue;
			for ( const auto& child : said->children ) if ( child.file == file ) { if ( as ) *as = child; return listing; }
		}
		return "";
	}
	// an entity by its uid, the scene's own too (a graph's entity can be the scene)
	uf::Object* byUid( size_t uid ) {
		auto& scene = uf::scene::getCurrentScene();
		if ( !uid ) return NULL;
		return uid == scene.getUid() ? (uf::Object*) &scene : (uf::Object*) scene.findByUid( uid );
	}
	// the highest ID given in a file to an entity of it: what it says (`next id`, its entities') and what was added to it since (to be written, done or
	// undone: an undone one's stays given, as a deleted one's does once it is saved); its next is past it
	uint32_t givenIn( const uf::stl::string& file ) {
		uint32_t given = 0;
		if ( const auto* d = file.empty() ? NULL : uf::description::load( file ) ) {
			if ( d->nextId ) given = d->nextId - 1;
			for ( const auto& entity : d->entities ) if ( entity.id.kind == uf::description::Id::SOURCE ) given = std::max( given, entity.id.value );
		}
		const auto mine = [&]( const uf::stl::string& id, const Recipe& r ) {
			if ( r.scope != file || id.empty() ) return;
			const auto said = uf::description::Id::of( uf::description::split( id ).second );
			if ( said.kind == uf::description::Id::SOURCE ) given = std::max( given, said.value );
		};
		for ( const auto& [ id, r ] : ::added ) mine( id, r );
		for ( const auto* list : { &::undos, &::redos } ) for ( const auto& c : *list ) if ( c.kind == Change::ADDED || c.kind == Change::REMOVED ) mine( c.key.id, c.recipe );
		return given;
	}
	uint32_t nextIdOf( const uf::stl::string& file ) { return ::givenIn( file ) + 1; }
	// one of a file's entities made under another, as its file makes it (its own description, what is over it), its ID that file's (`scope`: one added, the file it is to be written into)
	uf::Object& makeInline( uf::Object& parent, std::shared_ptr<const uf::description::Description> description, const uf::stl::vector<const uf::description::Description*>& over, const uf::stl::string& scope ) {
		const auto type = description->typed();
		auto& entity = uf::instantiator::instantiate( type.empty() ? "Object" : type ).as<uf::Object>();
		parent.addChild( entity );
		uf::description::Placement placement;
		placement.root = parent.getComponent<uf::ObjectBehavior::Metadata>().system.root;
		for ( const auto* layer : over ) placement.over.emplace_back( std::shared_ptr<const uf::description::Description>( std::shared_ptr<const uf::description::Description>(), layer ) );
		entity.load( std::move( description ), std::move( placement ) );
		auto& made = entity.getComponent<uf::description::Origin>();
		made.fromFile = true;
		made.scope = scope;
		entity.initialize();
		return entity;
	}
	// an entity made from what it was made from (its node, its description, its file); NULL when it can't be
	uf::Object* remake( const Key& key, const Recipe& r ) {
		auto& scene = uf::scene::getCurrentScene();
		uf::Object* entity = NULL;
		if ( r.node ) {
			const auto place = ::placeOf( key );
			if ( !place.root ) return NULL;
			auto& root = *place.root;
			::described( key, r.delta ); // (its delta as it was: no longer left out)
			if ( !uf::graph::entityOf( root, place.index ) ) if ( auto* instance = uf::graph::instanceOf( root ) ) instance->despawned.insert( uf::graph::keyOf( *instance->model, place.index ) ); // (left out as its region came back: not there either)
			uf::graph::spawn( root, place.index );
			entity = uf::graph::entityOf( root, place.index );
		} else {
			auto* parent = ::entityOf( r.parent );
			if ( !parent ) parent = &scene;
			if ( r.description ) entity = &::makeInline( *parent, r.description, r.over, r.scope );
			else if ( !r.child.file.empty() ) {
				// (as the file that lists it makes it)
				entity = &parent->loadChild( r.child.file, false );
				entity->getComponent<uf::description::Origin>().fromFile = !r.target.file.empty();
				entity->initialize();
			}
		}
		if ( entity && r.stated ) ::restore( *entity, r.state );
		if ( entity ) if ( const auto id = uf::description::idOf( *entity ); !id.empty() ) uf::record::unmark( scene, id ); // (here again)
		return entity;
	}
	// an entity taken out of the scene (a graph's node despawned)
	void takeOut( uf::Object& entity, const Key& key, const Recipe& r ) {
		if ( ::selection() == &entity ) ::choose( NULL );
		if ( r.node ) {
			if ( const auto place = ::placeOf( key ); place.root ) {
				// (left out by its delta: not made again as its region comes back)
				auto delta = r.delta ? *r.delta : uf::description::Description{};
				delta.flags |= uf::description::Description::IGNORE_SET | uf::description::Description::IGNORE;
				::described( key, std::make_shared<const uf::description::Description>( std::move( delta ) ) );
				uf::graph::despawn( *place.root, place.index );
				return;
			}
		}
		const auto id = uf::description::idOf( entity );
		entity.queueDeletion();
		if ( !id.empty() ) uf::record::unmark( uf::scene::getCurrentScene(), id ); // (the editor's: saved as its file says, not as one the game took out)
	}
	void remember( Change&& change ) {
		::undos.emplace_back( std::move( change ) );
		if ( ::undos.size() > 256 ) ::undos.erase( ::undos.begin() );
		::redos.clear();
	}
	// one added as one of the scene file's entities (its next ID), under what it says it is under (none: the scene)
	uf::Object* add( uf::description::Description description, uf::Object* under = NULL ) {
		auto& scene = uf::scene::getCurrentScene();
		::commit();
		Recipe r;
		r.scope = ::sceneFile();
		description.id = { uf::description::Id::SOURCE, ::nextIdOf( r.scope ) };
		r.target.file = r.scope;
		r.target.at = { description.id.text() };
		r.description = std::make_shared<const uf::description::Description>( std::move( description ) );
		r.parent = ::keyOf( under ? *under : scene.as<uf::Object>() );
		auto* entity = ::remake( {}, r );
		if ( !entity ) return NULL;
		Change change; change.kind = Change::ADDED; change.key = ::keyOf( *entity ); change.recipe = r;
		if ( !change.key.id.empty() ) ::added[change.key.id] = r;
		::remember( std::move( change ) );
		::choose( entity );
		return entity;
	}
	// one of engine.editor.add's (a file imported, or a definition: as a file says it), at the pivot
	uf::stl::string addTemplate( const ext::json::Value& item ) {
		ext::json::Value definition;
		if ( item.contains( "file" ) ) definition["import"] = item["file"];
		else if ( item.contains( "definition" ) ) definition = item["definition"];
		else return "error: an add has a file or a definition";
		auto description = uf::description::fromJson( definition, "", uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.root );
		description.transform = {};
		description.transform.position = ::orbit.pivot;
		description.transformSet = uf::description::Description::POSITION | uf::description::Description::ORIENTATION | uf::description::Description::SCALE;
		auto* entity = ::add( std::move( description ) );
		return entity ? FMT_FORMAT( "added {} ({})", entity->getName(), entity->getUid() ) : uf::stl::string( "error: it could not be made" );
	}
	// a duplicate beside an entity, under what it is under, as one of the scene file's entities: what it is said as (one of a file's entities, an added one too:
	// its description there; one of a file of its own: an import of it), what was changed of it over that
	uf::stl::string duplicate( uf::Object& entity ) {
		uf::Object* owner = NULL; int32_t index = -1;
		if ( ::nodeOf( entity, owner, index ) ) return FMT_FORMAT( "{} is not duplicated: it is a node of its graph", entity.getName() );
		const auto key = ::keyOf( entity );
		const auto* origin = uf::description::originOf( entity );
		uf::description::Description copy;
		uf::stl::string file;
		uf::stl::vector<uf::stl::string> at;
		if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, file, at ) ) {
			if ( at.size() != 1 ) return FMT_FORMAT( "{} is not duplicated: it is of its instance's prefab (duplicate the instance)", entity.getName() );
			copy = *origin->description;
		} else {
			const auto from = entity.getComponent<uf::ObjectBehavior::Metadata>().system.filename;
			const auto* said = from.empty() ? NULL : uf::description::load( from );
			if ( !said ) return FMT_FORMAT( "{} is not duplicated: it has no file (made by the game)", entity.getName() );
			copy.prefabs = { said };
		}
		// (what was changed of it, as what holds it has it: a script's too)
		if ( auto it = ::edits.find( key ); it != ::edits.end() ) { ::carried( copy, entity, it->second.sets() ); ::carried( copy, entity, it->second.reset, false ); }
		// beside it: across the view by its width
		pod::Transform<> transform = entity.hasComponent<pod::Transform<>>() ? entity.getComponent<pod::Transform<>>() : pod::Transform<>{};
		float width = 1.0f;
		if ( entity.hasComponent<pod::PhysicsBody>() ) { const auto bounds = impl::computeAABB( entity.getComponent<pod::PhysicsBody>() ); width = std::max( 0.25f, uf::vector::norm( bounds.max - bounds.min ) * 0.75f ); }
		transform.position += uf::transform::axes( uf::editor::transformOf( ::orbit ) ).right * width;
		copy.transform.position = transform.position;
		copy.transform.orientation = transform.orientation;
		copy.transform.scale = transform.scale;
		copy.transformSet = uf::description::Description::POSITION | uf::description::Description::ORIENTATION | uf::description::Description::SCALE;
		copy.anchor = "";
		// (under what it is under: one of the scene file's entities, its parent's ID)
		copy.parent = {};
		auto* under = entity.hasParent() ? &entity.getParent().as<uf::Object>() : NULL;
		if ( under ) {
			if ( !uf::graph::nodeOf( *under ) && ::entryOf( ::keyOf( *under ).id, file, at ) && at.size() == 1 && file == ::sceneFile() ) copy.parent = uf::description::Id::of( at.front() );
			else if ( (uf::Entity*) under != (uf::Entity*) &uf::scene::getCurrentScene() ) under = NULL; // (not one of its entities: the scene's)
		}
		auto* made = ::add( std::move( copy ), under );
		return made ? FMT_FORMAT( "duplicated {} ({})", made->getName(), made->getUid() ) : uf::stl::string( "error: it could not be made" );
	}
	// what a description says at a target: one of its entities, a graph's node's delta (none: NULL; `make`: one of its ID made where there is none, but one of the
	// file's own entities, which only an add makes)
	uf::description::Description* entryIn( uf::description::Description& file, const Target& t, bool make ) {
		using Description = uf::description::Description;
		auto* at = &file;
		const auto step = [&]( uf::stl::vector<Description>& list, const uf::stl::string& id ) -> Description* {
			const auto key = uf::description::Id::of( id );
			if ( const auto it = std::find_if( list.begin(), list.end(), [&]( const Description& d ) { return d.id == key; } ); it != list.end() ) return &*it;
			if ( !make || !key.valid() || &list == &file.entities ) return NULL;
			Description made;
			made.id = key;
			return &*list.insert( std::upper_bound( list.begin(), list.end(), made, []( const Description& a, const Description& b ) { return a.id < b.id; } ), std::move( made ) );
		};
		for ( const auto& id : t.at ) if ( !( at = step( at->entities, id ) ) ) return NULL;
		for ( const auto& id : t.nodes ) if ( !( at = step( at->deltas, id ) ) ) return NULL;
		return at;
	}
	// what a file says at a target, as it was saved (its description)
	const uf::description::Description* entryAt( const Target& t ) {
		const auto* at = t.file.empty() ? NULL : uf::description::load( t.file );
		for ( const auto& id : t.at ) {
			if ( !at ) return NULL;
			const auto key = uf::description::Id::of( id );
			const auto it = std::find_if( at->entities.begin(), at->entities.end(), [&]( const uf::description::Description& e ) { return e.id == key; } );
			at = it == at->entities.end() ? NULL : &*it;
		}
		for ( const auto& id : t.nodes ) if ( at ) at = at->delta( uf::description::Id::of( id ) );
		return at;
	}
	// whether the files say it is there now, as they were saved: a graph's node or one of an instance's prefab's unless it is left out, one of a file's own by
	// its entry, a file by its listing's assets
	bool inFiles( const Recipe& r ) {
		using Description = uf::description::Description;
		const auto& t = r.target;
		if ( !r.node ) {
			const auto* file = t.file.empty() ? NULL : uf::description::load( t.file );
			if ( !file ) return false;
			if ( !r.description ) return std::any_of( file->children.begin(), file->children.end(), [&]( const uf::description::Child& c ) { return c.file == r.child.file; } );
		}
		const auto* entry = ::entryAt( t );
		if ( !entry && !r.node && t.at.size() < 2 ) return false; // (its own entry taken out; a prefab's is said by its prefab)
		return !( entry && ( entry->flags & Description::IGNORE_SET ) && ( entry->flags & Description::IGNORE ) );
	}
	// an entity taken out (made again by an undo)
	uf::stl::string discard( uf::Object& entity ) {
		auto& scene = uf::scene::getCurrentScene();
		if ( &entity == &scene || &entity == ::entity || &entity == &scene.getPlayer() ) return FMT_FORMAT( "{} is not taken out", entity.getName() );
		::commit();
		const auto key = ::keyOf( entity );
		const auto name = entity.getName();
		Recipe r;
		if ( const auto it = key.id.empty() ? ::added.end() : ::added.find( key.id ); it != ::added.end() && !it->second.scope.empty() ) r = it->second; // (added and not saved: made again as it was added)
		else {
			uf::Object* owner = NULL; int32_t index = -1;
			const auto* of = uf::description::originOf( entity );
			uf::stl::string file;
			uf::stl::vector<uf::stl::string> at;
			if ( ::nodeOf( entity, owner, index ) ) {
				r.node = true;
				r.delta = ::deltaOf( key );
				r.target = ::targetOf( key, &entity );
			} else if ( of && of->description && of->description->source.empty() && ::entryOf( key.id, file, at ) ) {
				// one of a file's entities: what it is made of (one added and saved has it as its own), and its entry there
				r.description = std::shared_ptr<const uf::description::Description>( std::shared_ptr<const uf::description::Description>(), of->description );
				for ( const auto& own : of->own ) if ( own.get() == of->description ) r.description = own;
				r.over = of->over;
				r.scope = of->scope;
				r.target.file = file;
				r.target.at = at;
			} else {
				// a file of its own, as the file whose assets name it lists it
				r.child.file = entity.getComponent<uf::ObjectBehavior::Metadata>().system.filename;
				r.target.file = ::listingOf( entity, &r.child );
			}
		}
		r.parent = entity.hasParent() ? ::keyOf( entity.getParent().as<uf::Object>() ) : Key{};
		r.state = ::stateOf( entity ); r.stated = true;
		const bool again = r.node || r.description || !r.child.file.empty(); // (what has none of these can't be made again: made by the game)
		const bool inFile = !key.id.empty() && ::inFiles( r );
		::takeOut( entity, key, r );
		if ( !key.id.empty() ) {
			::added.erase( key.id );
			::removed.erase( key.id );
			if ( inFile ) ::removed[key.id] = r;
		}
		if ( !again ) return FMT_FORMAT( "took out {} (it can't be undone: made by the game)", name );
		Change change; change.kind = Change::REMOVED; change.key = key; change.recipe = r;
		::remember( std::move( change ) );
		return FMT_FORMAT( "took out {}", name );
	}
	// what an add or a take out is undone or done again by: written into its file or taken out of it by the next save as its file says it now
	void restructure( Change& change, bool back ) {
		const bool making = ( change.kind == Change::ADDED ) != back; // (an add done again, or a take out undone)
		const auto& wrote = change.mapped; // (the file an add wrote: written again with it, taken off with it while it is still as written)
		const auto id = change.key.id;
		if ( making ) {
			if ( !wrote.file.empty() && !uf::vfs::exists( wrote.file ) ) uf::vfs::write( wrote.file, wrote.after.data(), wrote.after.size() );
			auto* entity = ::remake( change.key, change.recipe );
			if ( !entity ) return;
			// (what is to be written: the add again, or the take out no more; one of no ID is another uid)
			if ( id.empty() ) change.key = ::keyOf( *entity );
			else {
				::removed.erase( id );
				if ( !::inFiles( change.recipe ) ) ::added[id] = change.recipe;
			}
			::choose( entity );
		} else {
			auto* entity = ::entityOf( change.key );
			if ( !entity ) return;
			change.recipe.state = ::stateOf( *entity ); change.recipe.stated = true;
			if ( !id.empty() ) {
				::added.erase( id );
				if ( ::inFiles( change.recipe ) ) ::removed[id] = change.recipe;
			}
			::takeOut( *entity, change.key, change.recipe );
			uf::stl::vector<uint8_t> bytes;
			if ( !wrote.file.empty() && uf::vfs::read( wrote.file, bytes ) && bytes == wrote.after ) uf::vfs::remove( wrote.file );
		}
	}

	// the mapper: the scene's map is a .geom one of its entities loads (made beside the scene's file as the first thing is mapped); what is mapped is changed in
	// the map the mapper holds (uf::geom::hold: read in place of its file until it is saved, so its entity made again draws it), each change remembered by the
	// map's bytes before and after; a mapped object is its node in the map's graph, by its ID
	uf::stl::vector<uint8_t> bytesOf( const pod::Geom& geom ) { uf::stl::writer w; uf::geom::toStream( geom, w ); return w.data(); }
	uf::Object* findMap() {
		if ( auto* entity = ::byUid( ::mapper.uid ) ) return entity;
		::mapper.uid = 0;
		uf::Object* found = NULL;
		uf::stl::string file;
		uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) {
			if ( found || !e ) return;
			auto& object = e->as<uf::Object>();
			for ( const auto& source : uf::graph::sourcesOf( object ) ) if ( uf::string::lowercase( uf::io::extension( source, -1 ) ) == "geom" ) { found = &object; file = source; return; }
		} );
		if ( !found ) return NULL;
		::mapper.uid = found->getUid();
		if ( ::mapper.file.empty() || uf::vfs::layoutOf( file ) != uf::vfs::layoutOf( ::mapper.file ) ) {
			// (another map: as its file has it)
			if ( !::mapper.file.empty() ) uf::geom::hold( ::mapper.file, NULL );
			::mapper.file = file;
			uf::geom::hold( file, NULL );
			::mapper.geom = {};
			uf::geom::read( file, ::mapper.geom );
			::mapper.saved = ::bytesOf( ::mapper.geom );
			::mapper.unsaved = false;
		}
		return found;
	}
	// the scene's map, made when it has none: map.geom beside the scene's file (one there that nothing loads is read), and one of the scene file's
	// entities that loads it (an add: undone as one)
	bool ensureMap( uf::stl::string& why ) {
		if ( ::findMap() ) return true;
		// (in the folder its entities' files are from, which its asset is read from)
		const auto& root = uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.root;
		auto folder = root.empty() ? ::directoryOf( ::sceneFile() ) : root;
		if ( folder.empty() ) { why = "the scene has no folder to put a map in"; return false; }
		if ( folder.back() != '/' ) folder += '/';
		const auto file = folder + "map.geom";
		pod::Geom geom;
		uf::geom::hold( file, NULL );
		const bool there = uf::vfs::exists( file );
		if ( there ) { if ( !uf::geom::read( file, geom ) ) { why = FMT_FORMAT( "{} is there and is not a map", file ); return false; } }
		else if ( !uf::geom::write( file, geom ) ) { why = FMT_FORMAT( "{} could not be written", file ); return false; } // (there for its entity to load)
		uf::description::Builder map;
		map.name( "map" ).prefab( uf::io::resolveURI( "/model.json" ) ).asset( uf::io::resolveURI( "./map.geom", folder ) );
		map.set( "graph.exporter.enabled", false ).set( "graph.baking.enabled", false ); // (baked when the Bake tab says, as a model added is)
		for ( const auto& message : map.report().messages ) UF_MSG_WARNING( "the map's entity: {}", message );
		auto* entity = ::add( map.build() );
		if ( !entity ) { if ( !there ) uf::vfs::remove( file ); why = "its entity could not be made"; return false; }
		if ( !there ) { auto& added = ::undos.back(); added.mapped.file = file; added.mapped.after = ::bytesOf( geom ); }
		const auto sources = uf::graph::sourcesOf( *entity );
		::mapper.file = sources.empty() ? file : sources.front(); // (as its description says it: what it is read again by)
		::mapper.uid = entity->getUid();
		::mapper.geom = std::move( geom );
		::mapper.saved = ::bytesOf( ::mapper.geom );
		::mapper.unsaved = false;
		return true;
	}
	// the map read again by what loads it (the map the mapper holds, or its file): its graph made again in place (what loads it may be the scene)
	void remakeMap() {
		uf::geom::hold( ::mapper.file, ::mapper.unsaved ? &::mapper.geom : NULL );
		// (a mapped object selected is selected again: its node's entity is another)
		if ( auto* chosen = ::selection(); chosen && !::mapper.choosing ) if ( const auto id = ::mappedId( *chosen ) ) { ::mapper.choosing = id; ::mapper.waited = 0; }
		if ( auto* entity = ::byUid( ::mapper.uid ) ) uf::description::reloadAsset( *entity, ::mapper.file );
	}
	// a change to the map, done to it as it is now: remembered by its bytes before and after (one of a run of the same `merge`, a field dragged, folded into the
	// run's), and the map made again
	uf::stl::string mapMerging; // (the run the last change remembered is of)
	uf::stl::string mapEdit( const std::function<uf::stl::string()>& change, const char* merge = NULL ) {
		uf::stl::string why;
		if ( !::ensureMap( why ) ) return "error: " + why;
		::commit();
		const auto before = ::bytesOf( ::mapper.geom );
		const auto said = change();
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == before ) return said;
		if ( merge && ::mapMerging == merge && ::redos.empty() && !::undos.empty() && ::undos.back().kind == Change::MAPPED && ::undos.back().mapped.after == before ) ::undos.back().mapped.after = after;
		else {
			Change change_;
			change_.kind = Change::MAPPED;
			change_.mapped = { ::mapper.file, before, after };
			::remember( std::move( change_ ) );
			::mapMerging = merge ? merge : "";
		}
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		return said;
	}
	// an undo or a redo of one: the map as its bytes say
	void mapTo( const uf::stl::string& file, const uf::stl::vector<uint8_t>& bytes ) {
		if ( !::findMap() || uf::vfs::layoutOf( file ) != uf::vfs::layoutOf( ::mapper.file ) ) return;
		pod::Geom geom;
		uf::stl::reader r( bytes.data(), bytes.size() );
		if ( !uf::geom::fromStream( r, geom ) ) return;
		::mapper.geom = std::move( geom );
		::mapper.unsaved = bytes != ::mapper.saved;
		::mapper.chosen.clear(); // (its elements as its bytes have them: renumbered)
		::remakeMap();
	}
	// a node of the map: its object's ID (0: not one)
	uint32_t mappedId( uf::Object& entity ) {
		uf::Object* owner = NULL; int32_t index = -1;
		if ( !::nodeOf( entity, owner, index ) || !owner ) return 0;
		auto* map = ::findMap();
		if ( owner != map || !uf::graph::instanceOf( *owner ) ) return 0;
		const auto id = uf::graph::idOf( uf::graph::modelOf( *owner ), index );
		const uint32_t said = (uint32_t) std::strtoul( id.c_str(), NULL, 10 );
		return uf::geom::find( ::mapper.geom, said ) ? said : 0;
	}
	// a mapped object's handles let go: where it is now (under the map's entity) is what the map says of it (not a delta of its node)
	void mapMoved( uf::Object& entity ) {
		::mapper.moving = false;
		auto* object = uf::geom::find( ::mapper.geom, ::mappedId( entity ) );
		if ( !object ) return;
		const auto& t = entity.getComponent<pod::Transform<>>();
		object->transform.position = t.position;
		object->transform.orientation = t.orientation;
		object->transform.scale = t.scale;
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapped = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		uf::geom::hold( ::mapper.file, ::mapper.unsaved ? &::mapper.geom : NULL ); // (it is where it is drawn: not made again)
	}
	// the face a ray meets first of the map's objects (each where its node is drawn), seen from in front: its object's ID (0: none), the face, how far
	// along the ray, its normal in the world
	uint32_t mapRay( const pod::Ray& ray, int32_t& face, float& t, pod::Vector3f& normal ) {
		auto* map = ::findMap();
		t = INFINITY;
		if ( !map || !uf::graph::instanceOf( *map ) ) return 0;
		const auto& model = uf::graph::modelOf( *map );
		uint32_t best = 0;
		for ( size_t i = 0, count = model.nodes.size(); i < count; ++i ) {
			auto* node = uf::graph::entityOf( *map, (int32_t) i );
			if ( !node ) continue;
			const uint32_t id = (uint32_t) std::strtoul( uf::graph::idOf( model, (int32_t) i ).c_str(), NULL, 10 );
			const auto* object = uf::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *node );
			const auto inverse = uf::quaternion::inverse( world.orientation );
			const pod::Vector3f origin = uf::quaternion::rotate( inverse, ray.origin - world.position ) / world.scale;
			const pod::Vector3f direction = uf::quaternion::rotate( inverse, ray.direction ) / world.scale; // (not unit: a distance along it is one along the ray)
			float at = 0;
			const int32_t f = uf::polymesh::pick( object->mesh, origin, direction, &at );
			if ( f < 0 || at >= t ) continue;
			t = at; best = id; face = f;
			normal = uf::vector::normalize( uf::quaternion::rotate( world.orientation, uf::polymesh::normal( object->mesh, f ) / world.scale ) );
		}
		return best;
	}
	// a material of the map's (as a face of it says it: from the map's folder) as big as it says it is in the world (uf::graph::materialSize)
	pod::Vector2f mapMaterialSize( const uf::stl::string& said ) {
		return said.empty() ? pod::Vector2f{ 1, 1 } : uf::graph::materialSize( uf::io::resolveURI( said, uf::io::directory( ::mapper.file ) ) );
	}
	// a face's texture, its material's size, as the world's where its object is (its offset takes its object's origin, so faces side by side line up)
	void worldAligned( pod::PolyMesh::Mapping& m, const pod::Vector2f& size, const pod::Vector3f& origin ) {
		m.scale = size;
		m.offset = { uf::vector::dot( origin, m.u ) / size.x, uf::vector::dot( origin, m.v ) / size.y };
	}
	// a block of the grid (its origin its base's middle: the handles turn and size it about there), its faces the material's; a room is one inside out
	uf::stl::string mapBlock( const pod::Vector3f& lo, const pod::Vector3f& hi, bool room ) {
		uint32_t made = 0;
		const auto said = ::mapEdit( [&]() -> uf::stl::string {
			if ( !( hi.x > lo.x && hi.y > lo.y && hi.z > lo.z ) ) return "error: a block has a size each way";
			pod::Geom::Object object;
			object.color = ::mapper.color;
			const pod::Vector3f base = { ( lo.x + hi.x ) * 0.5f, lo.y, ( lo.z + hi.z ) * 0.5f };
			object.transform.position = base;
			const int32_t material = ::mapper.material.empty() ? -1 : uf::polymesh::material( object.mesh, ::mapper.material );
			uf::polymesh::box( object.mesh, lo - base, hi - base, material );
			if ( room ) uf::polymesh::flip( object.mesh );
			// (its textures the world's where it is made, as big as its material says; moved, they go with it)
			const auto size = ::mapMaterialSize( ::mapper.material );
			for ( auto& face : object.mesh.faces ) ::worldAligned( face.mapping, size, base );
			made = uf::geom::add( ::mapper.geom, std::move( object ) );
			::mapper.geom.objects.back().name = FMT_FORMAT( "{}{}", room ? "room" : "block", made );
			return FMT_FORMAT( "{} {} mapped, {:.4g} x {:.4g} x {:.4g} m", room ? "room" : "block", made, hi.x - lo.x, hi.y - lo.y, hi.z - lo.z );
		} );
		if ( made ) { ::mapper.choosing = made; ::mapper.waited = 0; }
		return said;
	}
	// a shape of an outline on the grid (its points' y the floor's), `height` up: the polygon's prism, or walls along it (as thick as the amount, the grid's step
	// when that is none), its origin the points' middle
	uf::stl::string mapOutline( const uf::stl::vector<pod::Vector3f>& points, bool walls, bool closed, float height, int axis ) {
		uint32_t made = 0;
		const auto said = ::mapEdit( [&]() -> uf::stl::string {
			if ( points.size() < ( walls ? 2u : 3u ) || height == 0 ) return walls ? "error: walls are along two points or more, of a height" : "error: a polygon is of three points or more, of a height";
			// (made as on the floor, in a frame whose up is across its plane, then turned there: across x or z, a side's in an orthographic view, as deep as the
			// height about the plane)
			const auto toWorld = [&]( const pod::Vector3f& p ) -> pod::Vector3f { return axis == 0 ? pod::Vector3f{ p.y, -p.x, p.z } : axis == 2 ? pod::Vector3f{ p.x, -p.z, p.y } : p; };
			const auto toLocal = [&]( const pod::Vector3f& p ) -> pod::Vector3f { return axis == 0 ? pod::Vector3f{ -p.y, p.x, p.z } : axis == 2 ? pod::Vector3f{ p.x, p.z, -p.y } : p; };
			pod::Vector3f base = {};
			for ( const auto& p : points ) base = base + p * ( 1.0f / points.size() );
			base[axis] = points[0][axis] - ( axis == 1 ? 0.0f : std::fabs( height ) * 0.5f );
			const float rise = axis == 1 ? height : std::fabs( height );
			pod::Geom::Object object;
			object.color = ::mapper.color;
			object.transform.position = base;
			const int32_t material = ::mapper.material.empty() ? -1 : uf::polymesh::material( object.mesh, ::mapper.material );
			uf::stl::vector<pod::Vector3f> local;
			for ( const auto& p : points ) { auto l = toLocal( p - base ); l.y = 0; local.emplace_back( l ); }
			const auto faces = walls ? uf::polymesh::walls( object.mesh, local, closed, ::mapper.amount > 0 ? ::mapper.amount : ::mapper.step, rise, material ) : uf::polymesh::prism( object.mesh, local, { 0, rise, 0 }, material );
			if ( faces.empty() || std::find( faces.begin(), faces.end(), -1 ) != faces.end() ) return walls ? "error: those walls cannot be made (a path that turns back on itself?)" : "error: that polygon cannot be made (one that crosses itself?)";
			if ( axis != 1 ) for ( auto& v : object.mesh.vertices ) v.position = toWorld( v.position );
			const auto size = ::mapMaterialSize( ::mapper.material );
			for ( auto& face : object.mesh.faces ) {
				face.mapping = uf::polymesh::mappingOf( uf::polymesh::normal( object.mesh, (int32_t) ( &face - object.mesh.faces.data() ) ) );
				::worldAligned( face.mapping, size, base );
			}
			made = uf::geom::add( ::mapper.geom, std::move( object ) );
			::mapper.geom.objects.back().name = FMT_FORMAT( "{}{}", walls ? "walls" : "polygon", made );
			return FMT_FORMAT( "{} {} mapped, {} points, {:.4g} m high", walls ? "walls" : "polygon", made, points.size(), std::fabs( height ) );
		} );
		if ( made ) { ::mapper.choosing = made; ::mapper.waited = 0; }
		return said;
	}
	uf::stl::string mapDelete( uint32_t id ) {
		return ::mapEdit( [&]() -> uf::stl::string {
			auto& objects = ::mapper.geom.objects;
			const auto it = std::find_if( objects.begin(), objects.end(), [&]( const pod::Geom::Object& o ) { return o.id == id; } );
			if ( it == objects.end() ) return FMT_FORMAT( "error: the map has no object {}", id );
			const auto name = it->name;
			objects.erase( it );
			return FMT_FORMAT( "took {} ({}) out of the map", name, id );
		} );
	}
	// beside it by a step of the grid, an object of its own
	uf::stl::string mapDuplicate( uint32_t id ) {
		uint32_t made = 0;
		const auto said = ::mapEdit( [&]() -> uf::stl::string {
			const auto* object = uf::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto copy = *object;
			copy.transform.position.x += ::mapper.step;
			made = uf::geom::add( ::mapper.geom, std::move( copy ) );
			auto& added = ::mapper.geom.objects.back();
			added.name = FMT_FORMAT( "{}_{}", added.name.empty() ? uf::stl::string( "geom" ) : added.name, made );
			return FMT_FORMAT( "{} duplicated as {}", id, made );
		} );
		if ( made ) { ::mapper.choosing = made; ::mapper.waited = 0; }
		return said;
	}
	// a face (-1: all of the object's) painted with a material (a path of one: a material's pack or folder, or an image; "": none)
	uf::stl::string mapPaint( uint32_t id, int32_t face, const uf::stl::string& material ) {
		return ::mapEdit( [&]() -> uf::stl::string {
			auto* object = uf::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto& mesh = object->mesh;
			if ( face >= (int32_t) mesh.faces.size() || ( face >= 0 && mesh.faces[face].gone ) ) return FMT_FORMAT( "error: object {} has no face {}", id, face );
			const int32_t index = material.empty() ? -1 : uf::polymesh::material( mesh, material );
			const auto size = ::mapMaterialSize( material );
			size_t painted = 0;
			for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone && ( face < 0 || (int32_t) f == face ) ) {
				mesh.faces[f].material = index;
				::worldAligned( mesh.faces[f].mapping, size, object->transform.position ); // (as big as its material says, the world's)
				++painted;
			}
			return FMT_FORMAT( "{} face{} of {} painted with {}", painted, painted == 1 ? "" : "s", id, material.empty() ? uf::stl::string( "none" ) : material );
		} );
	}
	void mapMode( bool on ) {
		::mapper.on = on;
		if ( !on ) ::mapper.block.phase = 0;
		::findMap();
		::saveStatus = on ? FMT_FORMAT( "Mapping: B a block, 1 2 3 pick vertices, edges, faces (4 objects), Shift+click paints a face ({}), [ ] the grid ({} m)", ::mapper.material.empty() ? uf::stl::string( "no material chosen: the Assets tab's Materials" ) : ::mapper.material, ::mapper.step ) : "Mapping off";
	}
	uf::stl::string mapStatus() {
		const char* tools[] = { "none", "block", "block base", "block height", "polygon", "polygon height", "walls", "walls height" };
		const int tool = ::mapper.outline.phase ? ( ::mapper.outline.walls ? 6 : 4 ) + ::mapper.outline.phase - 1 : std::clamp( ::mapper.block.phase, 0, 3 );
		const auto& c = ::mapper.color;
		const char* elements[] = { "object", "vertex", "edge", "face" };
		uf::stl::string chosen;
		for ( const auto i : ::mapper.chosen ) chosen += ( chosen.empty() ? "" : "," ) + std::to_string( i );
		return FMT_FORMAT( "mapping={} map={} objects={} unsaved={} step={} amount={} material={} tint={:.3g},{:.3g},{:.3g},{:.3g} tool={} element={} picked={} chosen={}", ::mapper.on, ::mapper.file.empty() ? uf::stl::string( "none" ) : ::mapper.file, ::mapper.geom.objects.size(), ::mapper.unsaved, ::mapper.step, ::mapper.amount, ::mapper.material.empty() ? uf::stl::string( "none" ) : ::mapper.material, c.x, c.y, c.z, c.w, tools[tool], elements[std::clamp( ::mapper.element, 0, 3 )], ::mapper.picked, chosen.empty() ? uf::stl::string( "none" ) : chosen );
	}
	// the mapper's mouse: the Block tool (a press on the grid, or on the top of what is mapped, starts its base, a drag makes it, the mouse up and down its
	// height, a press maps it), and a Shift+click paints the face under it with the material (with Ctrl too, its object's every face); true: it took it
	bool mapHandle( const pod::Vector2i& mouse, bool panel, bool press ) {
		using namespace uf::inputs::kbm::states;
		auto& block = ::mapper.block;
		const auto ray = ::rayAt( mouse );
		const float step = ::mapper.step;
		const auto snap = [&]( float v ) { return std::round( v / step ) * step; };
		// (where the ray meets the plane across an axis at `value`, the other two on the grid)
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
			// (on the plane of its first point; the first on the top of what is mapped under the mouse, else the ground; in an orthographic view from a side, the
			// plane across it through the pivot)
			if ( outline.points.empty() ) {
				outline.axis = ::lens.ortho && std::fabs( ray.direction.y ) < 0.7f ? ( std::fabs( ray.direction.x ) > std::fabs( ray.direction.z ) ? 0 : 2 ) : 1;
				int32_t face = -1; float t = 0; pod::Vector3f normal = {};
				const float value = outline.axis != 1 ? snap( ::orbit.pivot[outline.axis] ) : ::mapRay( ray, face, t, normal ) && normal.y > 0.7f ? snap( ( ray.origin + ray.direction * t ).y ) : 0.0f;
				onAxis( outline.axis, value, outline.at );
			} else onAxis( outline.axis, outline.points[0][outline.axis], outline.at );
			if ( !press || panel ) return true;
			const size_t least = outline.walls ? 2 : 3;
			const auto& first = outline.points.empty() ? outline.at : outline.points[0];
			if ( outline.points.size() >= least && uf::vector::norm( outline.at - first ) < step * 0.5f ) { outline.closed = true; outline.phase = 2; return true; }
			if ( outline.points.empty() || uf::vector::norm( outline.at - outline.points.back() ) >= step * 0.5f ) outline.points.emplace_back( outline.at );
			return true;
		}
		if ( outline.phase == 2 && outline.axis != 1 ) {
			// (a side's: made as its points are ended, as deep as the last height)
			::saveStatus = ::mapOutline( outline.points, outline.walls, outline.closed, outline.height, outline.axis );
			outline.points.clear();
			outline.phase = 1;
			return true;
		}
		if ( outline.phase == 2 ) {
			pod::Vector3f middle = { 0, outline.points[0].y, 0 };
			for ( const auto& p : outline.points ) { middle.x += p.x / outline.points.size(); middle.z += p.z / outline.points.size(); }
			const pod::Vector3f up = { 0, 1, 0 }, w = middle - ray.origin;
			const float b = uf::vector::dot( up, ray.direction ), c = uf::vector::dot( ray.direction, ray.direction ), d = uf::vector::dot( up, w ), e = uf::vector::dot( ray.direction, w );
			if ( std::fabs( c - b * b ) > 1.0e-6f ) {
				const float s = ( b * e - c * d ) / ( c - b * b );
				outline.height = snap( s );
				if ( std::fabs( outline.height ) < step ) outline.height = s < 0 ? -step : step;
			}
			if ( !press || panel ) return true;
			::saveStatus = ::mapOutline( outline.points, outline.walls, outline.closed, outline.height, 1 );
			outline.points.clear();
			outline.phase = 1; // (ready for the next)
			return true;
		}
		if ( block.phase == 1 ) {
			if ( !press || panel ) return true;
			// (on the top of what is mapped where the mouse is, else the ground)
			int32_t face = -1; float t = 0; pod::Vector3f normal = {};
			// (an orthographic view from a side: across its axis, through the pivot)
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
				// (a side drawn: as deep as the last height, about the plane it was drawn in)
				const float deep = std::max( std::fabs( block.height ), step ), middle = block.from[block.axis];
				pod::Vector3f lo = uf::vector::min( block.from, block.to ), hi = uf::vector::max( block.from, block.to );
				lo[block.axis] = middle - deep * 0.5f; hi[block.axis] = middle + deep * 0.5f;
				::saveStatus = ::mapBlock( lo, hi, false );
				block.phase = 1;
				return true;
			}
			block.phase = area ? 3 : 1;
			return true;
		}
		if ( block.phase == 3 ) {
			// (its height: where the mouse's ray passes nearest the upright through its base's middle)
			const pod::Vector3f middle = { ( block.from.x + block.to.x ) * 0.5f, block.from.y, ( block.from.z + block.to.z ) * 0.5f };
			const pod::Vector3f up = { 0, 1, 0 }, w = middle - ray.origin;
			const float b = uf::vector::dot( up, ray.direction ), c = uf::vector::dot( ray.direction, ray.direction ), d = uf::vector::dot( up, w ), e = uf::vector::dot( ray.direction, w );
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
			block.phase = 1; // (ready for the next)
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
	// the mapper each frame: the Block tool's box as it is made, and an object just mapped selected as it is made again
	void mapTick() {
		if ( auto* chosen = ::selection() ) if ( const auto id = ::mappedId( *chosen ); id && id != ::mapper.current ) { ::mapper.previous = ::mapper.current; ::mapper.current = id; }
		if ( ::mapper.choosing ) {
			auto* map = ::byUid( ::mapper.uid );
			if ( ++::mapper.waited > 600 ) ::mapper.choosing = 0; // (not made: let go)
			else if ( map && uf::graph::instanceOf( *map ) ) {
				const int32_t index = uf::graph::nodeOf( uf::graph::modelOf( *map ), FMT_FORMAT( "{}", ::mapper.choosing ) );
				if ( auto* made = uf::graph::entityOf( *map, index ) ) { ::choose( made ); ::mapper.choosing = 0; }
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
				uf::debug::drawLine( a, b, colour );
				if ( rise != 0 ) { uf::debug::drawLine( a + pod::Vector3f{ 0, rise, 0 }, b + pod::Vector3f{ 0, rise, 0 }, colour ); }
			}
			for ( const auto& p : points ) { if ( rise != 0 ) uf::debug::drawLine( p, p + pod::Vector3f{ 0, rise, 0 }, colour ); }
			if ( outline.phase == 1 ) {
				if ( n ) uf::debug::drawLine( points.back(), outline.at, colour );
				for ( int i = 0; i < 3; ++i ) if ( i != outline.axis ) { pod::Vector3f arm = {}; arm[i] = ::mapper.step * 0.25f; uf::debug::drawLine( outline.at - arm, outline.at + arm, colour ); }
			} else if ( n ) uf::debug::drawText( FMT_FORMAT( "{:.4g} m", std::fabs( rise ) ), points[0] + pod::Vector3f{ 0, rise, 0 }, colour );
		}
		const auto& block = ::mapper.block;
		if ( !::mapper.on || block.phase < 2 ) return;
		const float y1 = block.phase == 3 ? block.from.y + block.height : block.from.y;
		pod::AABB bounds;
		bounds.min = { std::min( block.from.x, block.to.x ), std::min( block.from.y, y1 ), std::min( block.from.z, block.to.z ) };
		bounds.max = { std::max( block.from.x, block.to.x ), std::max( block.from.y, y1 ), std::max( block.from.z, block.to.z ) };
		const pod::Vector4f colour = { 1.0f, 0.6f, 0.1f, 1 };
		::box( bounds, colour );
		uf::debug::drawText( FMT_FORMAT( "{:.4g} x {:.4g} x {:.4g}", bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y, bounds.max.z - bounds.min.z ), bounds.max, colour );
	}
	// Mapping mode's elements: vertices, edges or faces of one mapped object chosen (1, 2, 3; Ctrl+click adds or takes one away), moved by the handles
	// (faces with Shift held: pulled out first, then moved), and what the keys and verbs do to them
	// a mapped object's place in the world: its node's, as it is drawn (one not made yet: as the map says, under the map's entity)
	pod::Transform<> mappedWorld( uint32_t id ) {
		pod::Transform<> world;
		if ( const auto* object = uf::geom::find( ::mapper.geom, id ) ) world = object->transform;
		auto* map = ::findMap();
		if ( !map || !uf::graph::instanceOf( *map ) ) return world;
		const int32_t index = uf::graph::nodeOf( uf::graph::modelOf( *map ), FMT_FORMAT( "{}", id ) );
		auto* entity = uf::graph::entityOf( *map, index );
		return entity ? ::worldOf( *entity ) : world;
	}
	pod::Vector3f worldAt( const pod::Transform<>& world, const pod::Vector3f& p ) { return world.position + uf::quaternion::rotate( world.orientation, p * world.scale ); }
	pod::Vector3f ownAt( const pod::Transform<>& world, const pod::Vector3f& p ) { return uf::quaternion::rotate( uf::quaternion::inverse( world.orientation ), p - world.position ) / world.scale; }
	// the vertices of what is chosen (an edge's ends, a face's corners), each once
	uf::stl::vector<int32_t> chosenVertices( const pod::PolyMesh& mesh ) {
		uf::stl::vector<int32_t> vertices;
		const auto add = [&]( int32_t v ) { if ( v >= 0 && (size_t) v < mesh.vertices.size() && !mesh.vertices[v].gone && std::find( vertices.begin(), vertices.end(), v ) == vertices.end() ) vertices.emplace_back( v ); };
		for ( const auto i : ::mapper.chosen ) {
			if ( ::mapper.element == 1 ) add( i );
			else if ( ::mapper.element == 2 ) { if ( i >= 0 && (size_t) i < mesh.edges.size() && !mesh.edges[i].gone ) { add( mesh.halves[i * 2 + 1].vertex ); add( mesh.halves[i * 2].vertex ); } }
			else if ( ::mapper.element == 3 ) for ( const auto v : uf::polymesh::verticesOf( mesh, i ) ) add( v );
		}
		return vertices;
	}
	// what is chosen that is no more (taken out, or the map read again) let go
	void keepChosen() {
		const auto* object = uf::geom::find( ::mapper.geom, ::mapper.picked );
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
	// where the handles of what is chosen are: their vertices' middle (turned as their object is, when the handles are its own)
	bool elementPivot( pod::Transform<>& pivot ) {
		::keepChosen();
		const auto* object = uf::geom::find( ::mapper.geom, ::mapper.picked );
		if ( !object || ::mapper.chosen.empty() ) return false;
		const auto vertices = ::chosenVertices( object->mesh );
		if ( vertices.empty() ) return false;
		const auto world = ::mappedWorld( ::mapper.picked );
		pod::Vector3f sum = { 0, 0, 0 };
		for ( const auto v : vertices ) sum = sum + ::worldAt( world, object->mesh.vertices[v].position );
		pivot = {};
		pivot.position = sum * ( 1.0f / vertices.size() );
		if ( ::gizmo.space == uf::gizmo::Space::LOCAL ) pivot.orientation = world.orientation;
		return true;
	}
	void mapElement( int element ) {
		if ( element != ::mapper.element ) ::mapper.chosen.clear();
		::mapper.element = element;
		const char* names[] = { "objects", "vertices", "edges", "faces" };
		::saveStatus = FMT_FORMAT( "Mapping: a click picks {} (1 vertices, 2 edges, 3 faces, 4 objects)", names[std::clamp( element, 0, 3 )] );
	}
	// the element of the map's under the mouse: a face as a ray meets it, a vertex or an edge within a few pixels of it (of those about as near, the nearer
	// one); its object's ID, 0 none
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
		if ( !map || !uf::graph::instanceOf( *map ) ) return 0;
		const auto& model = uf::graph::modelOf( *map );
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		float best = ( ::mapper.element == 1 ? 10.0f : 6.0f ) * uf::gui::scale(), depth = INFINITY;
		uint32_t found = 0;
		const auto consider = [&]( float off, float z, uint32_t id, int32_t i ) {
			if ( !( off < best - 1.0f || ( off < best + 1.0f && z < depth ) ) ) return;
			best = std::min( best, off ); depth = z; found = id; index = i;
		};
		for ( size_t n = 0, count = model.nodes.size(); n < count; ++n ) {
			auto* entity = uf::graph::entityOf( *map, (int32_t) n );
			if ( !entity ) continue;
			const uint32_t id = (uint32_t) std::strtoul( uf::graph::idOf( model, (int32_t) n ).c_str(), NULL, 10 );
			const auto* object = uf::geom::find( ::mapper.geom, id );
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
		return found;
	}
	// a click on an element: it is what is chosen (with Ctrl: added, or taken away if it was), its object selected (what the panels show)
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
		if ( auto* map = ::findMap(); map && uf::graph::instanceOf( *map ) ) {
			const int32_t node = uf::graph::nodeOf( uf::graph::modelOf( *map ), FMT_FORMAT( "{}", id ) );
			if ( auto* entity = uf::graph::entityOf( *map, node ) ) ::choose( entity );
		}
	}
	// faces' textures the world's for the way each faces now, as big as they were (walls pulled out: made facing no way, by nothing)
	void alignFaces( pod::Geom::Object& object, const uf::stl::vector<int32_t>& faces ) {
		for ( const auto f : faces ) {
			if ( f < 0 || (size_t) f >= object.mesh.faces.size() || object.mesh.faces[f].gone ) continue;
			auto& mapping = object.mesh.faces[f].mapping;
			const auto size = mapping.scale;
			mapping = uf::polymesh::mappingOf( uf::polymesh::normal( object.mesh, f ) );
			::worldAligned( mapping, size, object.transform.position );
		}
	}
	// the handles pressed: the chosen faces pulled out first (by nothing: the drag moves them), the vertices that move and where they are
	void shapeBegin( const pod::Transform<>& pivot, bool extrude ) {
		::commit();
		auto& shaping = ::mapper.shaping;
		shaping.was = ::mapper.geom;
		::mapper.before = ::bytesOf( ::mapper.geom );
		auto* object = uf::geom::find( ::mapper.geom, ::mapper.picked );
		shaping.walls.clear();
		shaping.extruded = extrude && object && ::mapper.element == 3 && uf::polymesh::extrude( object->mesh, ::mapper.chosen, { 0, 0, 0 }, &shaping.walls );
		shaping.vertices = object ? ::chosenVertices( object->mesh ) : uf::stl::vector<int32_t>{};
		shaping.from.clear();
		for ( const auto v : shaping.vertices ) shaping.from.emplace_back( object->mesh.vertices[v].position );
		// (the faces all of whose corners move: their textures go with them, with the lock)
		shaping.locked.clear();
		if ( object ) for ( size_t f = 0; f < object->mesh.faces.size(); ++f ) if ( !object->mesh.faces[f].gone ) {
			const auto corners = uf::polymesh::verticesOf( object->mesh, (int32_t) f );
			if ( std::all_of( corners.begin(), corners.end(), [&]( int32_t v ) { return std::find( shaping.vertices.begin(), shaping.vertices.end(), v ) != shaping.vertices.end(); } ) ) shaping.locked.emplace_back( (int32_t) f, object->mesh.faces[f].mapping );
		}
		shaping.start = pivot;
		shaping.on = true;
		::warped = {};
	}
	// the handles dragged: the vertices where the handles' move, turn or size puts them about where they were pressed (the map's wireframe shows them; the
	// map is made again as they are let go)
	void shapeTo( const pod::Transform<>& to ) {
		auto& shaping = ::mapper.shaping;
		auto* object = uf::geom::find( ::mapper.geom, ::mapper.picked );
		if ( !object ) return;
		const auto world = ::mappedWorld( ::mapper.picked );
		const auto inverse = uf::quaternion::inverse( shaping.start.orientation );
		for ( size_t i = 0; i < shaping.vertices.size(); ++i ) {
			const auto own = uf::quaternion::rotate( inverse, ::worldAt( world, shaping.from[i] ) - shaping.start.position ) * ( to.scale / shaping.start.scale );
			object->mesh.vertices[shaping.vertices[i]].position = ::ownAt( world, to.position + uf::quaternion::rotate( to.orientation, own ) );
		}
		// (with the lock, a moved or turned face's texture as it was on it: its axes turned as it was, its offset taking where it went; one sized keeps its own)
		if ( !::mapper.lock || shaping.vertices.empty() || ::gizmo.mode == uf::gizmo::Mode::SIZE ) return;
		const auto turned = uf::quaternion::multiply( uf::quaternion::inverse( world.orientation ), uf::quaternion::multiply( uf::quaternion::multiply( to.orientation, inverse ), world.orientation ) );
		const auto moved = object->mesh.vertices[shaping.vertices[0]].position - uf::quaternion::rotate( turned, shaping.from[0] );
		for ( const auto& [ f, was ] : shaping.locked ) {
			auto& m = object->mesh.faces[f].mapping;
			m = was;
			m.u = uf::quaternion::rotate( turned, was.u );
			m.v = uf::quaternion::rotate( turned, was.v );
			m.offset = { was.offset.x - uf::vector::dot( moved, m.u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f ), was.offset.y - uf::vector::dot( moved, m.v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f ) };
		}
	}
	// let go: one change (with its pull, if any), the map made again; nothing moved, nothing done (faces pulled out by nothing are not left)
	void shaped() {
		auto& shaping = ::mapper.shaping;
		shaping.on = false;
		bool moved = false;
		if ( const auto* object = uf::geom::find( ::mapper.geom, ::mapper.picked ) ) for ( size_t i = 0; i < shaping.vertices.size(); ++i ) moved |= !( object->mesh.vertices[shaping.vertices[i]].position == shaping.from[i] );
		if ( !moved ) { ::mapper.geom = std::move( shaping.was ); shaping.was = {}; return; }
		shaping.was = {};
		if ( auto* object = uf::geom::find( ::mapper.geom, ::mapper.picked ); object && shaping.extruded ) ::alignFaces( *object, shaping.walls );
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapped = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		::saveStatus = shaping.extruded ? FMT_FORMAT( "{} face{} pulled out", ::mapper.chosen.size(), ::mapper.chosen.size() == 1 ? "" : "s" ) : FMT_FORMAT( "{} vert{} moved", shaping.vertices.size(), shaping.vertices.size() == 1 ? "ex" : "ices" );
	}
	// a dab of the blend brush where it is: what is mapped within its radius toward `target`
	void brushDab( float target ) {
		const auto& brush = ::mapper.brush;
		for ( auto& object : ::mapper.geom.objects ) {
			const auto world = ::mappedWorld( object.id );
			for ( auto& v : object.mesh.vertices ) if ( !v.gone && v.edge >= 0 ) {
				const float off = uf::vector::norm( ::worldAt( world, v.position ) - brush.at );
				if ( off >= brush.radius ) continue;
				v.paint += ( target - v.paint ) * std::min( 1.0f, brush.strength * ( 1.0f - off / brush.radius ) );
			}
		}
	}
	// a stroke let go: one change, the map made again (the paint is drawn as its vertices' alpha)
	void brushed() {
		::mapper.brush.stroking = false;
		const auto after = ::bytesOf( ::mapper.geom );
		if ( after == ::mapper.before ) return;
		Change change;
		change.kind = Change::MAPPED;
		change.mapped = { ::mapper.file, ::mapper.before, after };
		::remember( std::move( change ) );
		::mapper.unsaved = after != ::mapper.saved;
		::remakeMap();
		::saveStatus = "painted";
	}
	// the mouse with the blend brush: where it is on what is mapped; a press there starts a stroke, a dab each frame it is held
	bool mapBrush( const pod::Vector2i& mouse, bool panel, bool press, bool ctrl ) {
		using namespace uf::inputs::kbm::states;
		auto& brush = ::mapper.brush;
		int32_t face = -1; float t = 0; pod::Vector3f normal = {};
		const auto ray = ::rayAt( mouse );
		brush.hit = !panel && ::mapRay( ray, face, t, normal ) != 0;
		if ( brush.hit ) { brush.at = ray.origin + ray.direction * t; brush.normal = normal; }
		if ( brush.stroking && !Mouse1 ) { ::brushed(); return true; }
		if ( press && brush.hit && !brush.stroking ) { ::commit(); ::mapper.before = ::bytesOf( ::mapper.geom ); brush.stroking = true; }
		if ( brush.stroking && brush.hit ) ::brushDab( ctrl ? 0.0f : brush.weight );
		return true;
	}
	// the blend brush: a ring where it is, and the paint of the vertices about it, dark to orange
	void drawBrush() {
		const auto& brush = ::mapper.brush;
		if ( !::mapper.on || !brush.on ) return;
		const pod::Vector4f ring = brush.stroking ? pod::Vector4f{ 1.0f, 0.6f, 0.1f, 1 } : pod::Vector4f{ 0.9f, 0.9f, 0.95f, 1 };
		if ( brush.hit ) {
			const pod::Vector3f n = uf::vector::normalize( brush.normal ), side = uf::vector::normalize( uf::vector::cross( n, std::fabs( n.y ) < 0.9f ? pod::Vector3f{ 0, 1, 0 } : pod::Vector3f{ 1, 0, 0 } ) ), up = uf::vector::cross( n, side );
			for ( int i = 0; i < 32; ++i ) {
				const float a = 6.2831853f * i / 32, b = 6.2831853f * ( i + 1 ) / 32;
				uf::debug::drawLine( brush.at + ( side * std::cos( a ) + up * std::sin( a ) ) * brush.radius + n * 0.01f, brush.at + ( side * std::cos( b ) + up * std::sin( b ) ) * brush.radius + n * 0.01f, ring );
			}
		}
		const auto view = ::view();
		const float toGui = (float) uf::renderer::settings::width / ::viewport().x / uf::gui::scale();
		for ( const auto& object : ::mapper.geom.objects ) {
			const auto world = ::mappedWorld( object.id );
			for ( const auto& v : object.mesh.vertices ) if ( !v.gone && v.edge >= 0 ) {
				const auto p = ::worldAt( world, v.position );
				if ( brush.hit && uf::vector::norm( p - brush.at ) > brush.radius * 3.0f ) continue;
				const auto q = view.project( p );
				if ( q.z <= 0 ) continue;
				const float r = 3.0f;
				uf::gui::rect( { q.x * toGui - r, q.y * toGui - r, r * 2, r * 2 }, pod::Vector4f( { 0.15f + 0.85f * v.paint, 0.15f + 0.45f * v.paint, 0.15f, 1.0f } ) );
			}
		}
	}
	// the mouse in an element mode: the handles of what is chosen, else a click picks (Shift+click paints a face, as with objects); true: it took it
	bool mapShape( const pod::Vector2i& mouse, bool panel, bool press, bool snapping ) {
		using namespace uf::inputs::kbm::states;
		if ( ::mapper.on && ::mapper.brush.on && !::mapper.block.phase && !::mapper.outline.phase ) return ::mapBrush( mouse, panel, press, snapping );
		if ( ::mapper.brush.stroking ) ::brushed();
		auto& shaping = ::mapper.shaping;
		if ( !::mapper.on || !::mapper.element || ::mapper.block.phase || ::mapper.outline.phase ) {
			if ( shaping.on ) { uf::gizmo::end( ::gizmo ); ::shaped(); }
			::mapper.hovered = 0;
			return false;
		}
		const auto view = ::view();
		const pod::Vector2f at = { mouse.x + 0.5f, mouse.y + 0.5f };
		if ( shaping.on ) {
			if ( !Mouse1 || ::gizmo.active == uf::gizmo::NONE ) { uf::gizmo::end( ::gizmo ); ::shaped(); ::warped = {}; return true; }
			::gizmo.snaps[0] = ::mapper.step; // (to the map's grid unless Ctrl is held, as an object's)
			::shapeTo( uf::gizmo::drag( ::gizmo, view, { at.x + ::warped.x, at.y + ::warped.y }, !snapping ) );
			const auto jump = uf::gui::wrapMouse();
			::warped = { ::warped.x - jump.x, ::warped.y - jump.y };
			return true;
		}
		if ( ::gizmo.active != uf::gizmo::NONE ) return false; // (an object's handles, held as the mode changed)
		pod::Transform<> pivot;
		const bool handles = !panel && ::elementPivot( pivot );
		if ( handles ) uf::gizmo::hover( ::gizmo, view, pivot, at ); else ::gizmo.hovered = uf::gizmo::NONE;
		::mapper.hovered = panel || ::gizmo.hovered != uf::gizmo::NONE ? 0 : ::elementAt( mouse, ::mapper.hover );
		if ( !press || panel ) return true;
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		if ( handles && uf::gizmo::begin( ::gizmo, view, pivot, at ) ) { ::shapeBegin( pivot, shift ); return true; }
		if ( shift ) {
			int32_t face = -1; float t = 0; pod::Vector3f normal = {};
			if ( const uint32_t id = ::mapRay( ::rayAt( mouse ), face, t, normal ) ) ::saveStatus = ::mapPaint( id, ctrl ? -1 : face, ::mapper.material );
			return true;
		}
		::pickElement( mouse, ctrl );
		return true;
	}
	// in an element mode: the map's edges (the picked object's brighter), and over everything the picked object's vertices (vertices' mode), what is chosen
	// and what the mouse is on
	void drawElements() {
		if ( !::mapper.on || !::mapper.element ) return;
		auto* map = ::findMap();
		if ( !map || !uf::graph::instanceOf( *map ) ) return;
		::keepChosen();
		const auto& model = uf::graph::modelOf( *map );
		const auto view = ::view();
		const float toGui = (float) uf::renderer::settings::width / ::viewport().x / uf::gui::scale();
		const pod::Vector4f wire = { 0.5f, 0.55f, 0.65f, 1 }, bright = { 0.85f, 0.9f, 1.0f, 1 }, picked = { 1.0f, 0.55f, 0.1f, 1 }, lit = { 1.0f, 0.85f, 0.2f, 1 };
		const auto screen = [&]( const pod::Vector3f& p, pod::Vector2f& out ) { const auto q = view.project( p ); out = { q.x * toGui, q.y * toGui }; return q.z > 0; };
		const auto mark = [&]( const pod::Vector3f& p, float r, const pod::Vector4f& colour ) { pod::Vector2f s; if ( screen( p, s ) ) uf::gui::rect( { s.x - r, s.y - r, r * 2, r * 2 }, colour ); };
		const auto line = [&]( const pod::Vector3f& a, const pod::Vector3f& b, float width, const pod::Vector4f& colour ) { pod::Vector2f s, t; if ( screen( a, s ) && screen( b, t ) ) uf::gui::line( s, t, width, colour ); };
		for ( size_t n = 0, count = model.nodes.size(); n < count; ++n ) {
			auto* entity = uf::graph::entityOf( *map, (int32_t) n );
			if ( !entity ) continue;
			const uint32_t id = (uint32_t) std::strtoul( uf::graph::idOf( model, (int32_t) n ).c_str(), NULL, 10 );
			const auto* object = uf::geom::find( ::mapper.geom, id );
			if ( !object ) continue;
			const auto world = ::worldOf( *entity );
			const auto& mesh = object->mesh;
			const auto at = [&]( int32_t v ) { return ::worldAt( world, mesh.vertices[v].position ); };
			const bool mine = id == ::mapper.picked;
			for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) uf::debug::drawLine( at( mesh.halves[e * 2 + 1].vertex ), at( mesh.halves[e * 2].vertex ), mine ? bright : wire );
			if ( ::mapper.element == 1 && ( mine || id == ::mapper.hovered ) ) for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone && mesh.vertices[v].edge >= 0 ) mark( at( (int32_t) v ), 2.0f, mine ? bright : wire ); // (the picked object's, the one under the mouse)
			const auto element = [&]( int32_t i, const pod::Vector4f& colour, float size ) {
				if ( i < 0 ) return;
				if ( ::mapper.element == 1 ) { if ( (size_t) i < mesh.vertices.size() && !mesh.vertices[i].gone ) mark( at( i ), size + 1.5f, colour ); }
				else if ( ::mapper.element == 2 ) { if ( (size_t) i < mesh.edges.size() && !mesh.edges[i].gone ) line( at( mesh.halves[i * 2 + 1].vertex ), at( mesh.halves[i * 2].vertex ), size, colour ); }
				else {
					const auto corners = uf::polymesh::verticesOf( mesh, i );
					for ( size_t k = 0; k < corners.size(); ++k ) line( at( corners[k] ), at( corners[( k + 1 ) % corners.size()] ), size, colour );
					if ( !corners.empty() ) mark( ::worldAt( world, uf::polymesh::center( mesh, i ) ), size, colour );
				}
			};
			if ( id == ::mapper.hovered ) element( ::mapper.hover, lit, 1.5f );
			if ( mine ) for ( const auto i : ::mapper.chosen ) element( i, picked, 2.5f );
		}
	}
	// what is done to what is chosen: a choice made of it (loop, ring: edges'; grow, shrink: faces'), or a change to the map (extrude and nudge by a way in the
	// world; merge, collapse; split at t along; connect; dissolve; remove)
	uf::stl::string mapShapeOp( const uf::stl::string& op, const pod::Vector3f& offset, float t, const char* merge ) {
		::keepChosen();
		const int element = ::mapper.element;
		const char* names[] = { "objects", "vertices", "edges", "faces" };
		const auto wants = [&]( int which ) { return FMT_FORMAT( "error: {} is of {} (picking {} now: 1, 2 and 3 pick vertices, edges and faces)", op, names[which], names[std::clamp( element, 0, 3 )] ); };
		auto& chosen = ::mapper.chosen;
		const uint32_t id = ::mapper.picked;
		if ( !uf::geom::find( ::mapper.geom, id ) || chosen.empty() ) return "error: nothing of the map is chosen (Mapping mode: 1, 2 or 3, then a click)";
		if ( op == "loop" || op == "ring" ) {
			if ( element != 2 ) return wants( 2 );
			const auto& mesh = uf::geom::find( ::mapper.geom, id )->mesh;
			uf::stl::vector<int32_t> out;
			for ( const auto e : chosen ) for ( const auto f : op == "loop" ? uf::polymesh::loop( mesh, e ) : uf::polymesh::ring( mesh, e ) ) if ( std::find( out.begin(), out.end(), f ) == out.end() ) out.emplace_back( f );
			chosen = out;
			return FMT_FORMAT( "{} edges chosen (the {})", chosen.size(), op );
		}
		if ( op == "grow" || op == "shrink" ) {
			if ( element != 3 ) return wants( 3 );
			const auto& mesh = uf::geom::find( ::mapper.geom, id )->mesh;
			chosen = op == "grow" ? uf::polymesh::grow( mesh, chosen ) : uf::polymesh::shrink( mesh, chosen );
			return FMT_FORMAT( "{} faces chosen", chosen.size() );
		}
		return ::mapEdit( [&]() -> uf::stl::string {
			auto* object = uf::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto& mesh = object->mesh;
			const auto world = ::mappedWorld( id );
			const auto own = [&]( const pod::Vector3f& way ) { return uf::quaternion::rotate( uf::quaternion::inverse( world.orientation ), way ) / world.scale; };
			if ( op == "extrude" ) {
				if ( element != 3 ) return wants( 3 );
				uf::stl::vector<int32_t> walls;
				if ( !uf::polymesh::extrude( mesh, chosen, own( offset ), &walls ) ) return "error: those faces cannot be pulled out";
				::alignFaces( *object, walls );
				return FMT_FORMAT( "{} face{} pulled out, {} walls", chosen.size(), chosen.size() == 1 ? "" : "s", walls.size() );
			}
			// (by the amount: along the faces' normals, into them, edges cut off, a surface made solid)
			if ( op == "push" || op == "inset" || op == "thicken" || op == "bridge" || op == "slice" ) {
				if ( element != 3 ) return wants( 3 );
				uf::stl::vector<int32_t> made;
				if ( op == "push" ) {
					pod::Vector3f way = { 0, 0, 0 };
					for ( const auto f : chosen ) way = way + uf::polymesh::normal( mesh, f );
					if ( uf::vector::dot( way, way ) <= 0 ) return "error: those faces face no way together";
					if ( !uf::polymesh::extrude( mesh, chosen, uf::vector::normalize( way ) * t, &made ) ) return "error: those faces cannot be pulled out";
					::alignFaces( *object, made );
					return FMT_FORMAT( "{} face{} pulled out {:.4g} m", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "inset" ) {
					if ( !uf::polymesh::inset( mesh, chosen, t, &made ) ) return "error: those faces cannot be inset that far";
					return FMT_FORMAT( "{} face{} inset {:.4g} m", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "thicken" ) {
					if ( !uf::polymesh::thicken( mesh, chosen, t, &made ) ) return "error: those faces are not of an open surface (each edge round them open)";
					::alignFaces( *object, made );
					return FMT_FORMAT( "{} face{} made {:.4g} m thick", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "bridge" ) {
					if ( chosen.size() != 2 || !uf::polymesh::bridge( mesh, chosen[0], chosen[1], &made ) ) return "error: a bridge is between two faces of as many corners, none shared";
					::alignFaces( *object, made );
					chosen = made;
					return FMT_FORMAT( "bridged by {} faces", made.size() );
				}
				const uint32_t u = (uint32_t) std::max( 1.0f, offset.x ), v = (uint32_t) std::max( 1.0f, offset.y );
				if ( !uf::polymesh::quadSlice( mesh, chosen, u, v, &made ) ) return "error: only four-sided faces are sliced";
				chosen = made;
				return FMT_FORMAT( "sliced {} by {} into {} faces", u, v, made.size() );
			}
			if ( op == "combine" ) {
				if ( element != 3 ) return wants( 3 );
				size_t joined = 0;
				for ( bool again = true; again; ) {
					again = false;
					for ( size_t i = 0; i < chosen.size() && !again; ++i ) for ( size_t j = i + 1; j < chosen.size() && !again; ++j ) {
						if ( mesh.faces[chosen[i]].gone || mesh.faces[chosen[j]].gone || !uf::polymesh::combine( mesh, chosen[i], chosen[j] ) ) continue;
						++joined; again = true;
					}
				}
				chosen.erase( std::remove_if( chosen.begin(), chosen.end(), [&]( int32_t f ) { return mesh.faces[f].gone; } ), chosen.end() );
				return joined ? FMT_FORMAT( "{} face{} combined into {}", joined + chosen.size(), joined + chosen.size() == 1 ? "" : "s", chosen.size() ) : "error: none of those faces share a run of edges";
			}
			if ( op == "bevel" ) {
				if ( element != 2 ) return wants( 2 );
				uf::stl::vector<int32_t> made;
				if ( !uf::polymesh::bevel( mesh, chosen, t, &made ) ) return "error: those edges cannot be cut off (each end of three edges, of one chosen edge, and longer than it is wide)";
				::alignFaces( *object, made );
				::mapper.element = 3;
				chosen = made;
				return FMT_FORMAT( "{} edge{} bevelled {:.4g} m", made.size(), made.size() == 1 ? "" : "s", t );
			}
			// (the chosen faces' textures)
			if ( op.starts_with( "texture." ) ) {
				if ( element != 3 ) return wants( 3 );
				const auto how = op.substr( 8 );
				const int justified = how == "fit" ? uf::polymesh::FIT : how == "left" ? uf::polymesh::LEFT : how == "right" ? uf::polymesh::RIGHT : how == "top" ? uf::polymesh::TOP : how == "bottom" ? uf::polymesh::BOTTOM : how == "center" ? uf::polymesh::CENTER : -1;
				if ( how == "wrap" ) {
					// (from the first on, each the texture of one before it that it shares an edge with)
					uf::stl::vector<int32_t> done = { chosen.front() };
					for ( bool more = true; more; ) {
						more = false;
						for ( const auto f : chosen ) if ( std::find( done.begin(), done.end(), f ) == done.end() ) for ( const auto from : done ) if ( uf::polymesh::wrap( mesh, from, f ) ) { done.emplace_back( f ); more = true; break; }
					}
					return FMT_FORMAT( "{} face{} wrapped from {}", done.size() - 1, done.size() == 2 ? "" : "s", chosen.front() );
				}
				for ( const auto f : chosen ) {
					auto& m = mesh.faces[f].mapping;
					if ( justified >= 0 ) uf::polymesh::justify( mesh, f, justified );
					else if ( how == "face" ) uf::polymesh::alignToFace( mesh, f );
					else if ( how == "world" ) ::alignFaces( *object, { f } );
					else if ( how == "turn" ) uf::polymesh::turn( m, uf::polymesh::normal( mesh, f ), t );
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
			// (the chosen vertices, or the chosen faces' corners, painted so far toward their blend textures)
			if ( op == "blend" ) {
				if ( element != 1 && element != 3 ) return wants( 1 );
				const auto vertices = ::chosenVertices( mesh );
				for ( const auto v : vertices ) mesh.vertices[v].paint = std::clamp( t, 0.0f, 1.0f );
				return FMT_FORMAT( "{} vert{} painted {:.3g}", vertices.size(), vertices.size() == 1 ? "ex" : "ices", std::clamp( t, 0.0f, 1.0f ) );
			}
			if ( op == "nudge" ) {
				const auto vertices = ::chosenVertices( mesh );
				const auto way = own( offset );
				for ( const auto v : vertices ) mesh.vertices[v].position = mesh.vertices[v].position + way;
				// (with the lock, a face all of whose corners moved keeps its texture on it)
				if ( ::mapper.lock ) for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
					const auto corners = uf::polymesh::verticesOf( mesh, (int32_t) f );
					if ( !std::all_of( corners.begin(), corners.end(), [&]( int32_t v ) { return std::find( vertices.begin(), vertices.end(), v ) != vertices.end(); } ) ) continue;
					auto& m = mesh.faces[f].mapping;
					m.offset = { m.offset.x - uf::vector::dot( way, m.u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f ), m.offset.y - uf::vector::dot( way, m.v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f ) };
				}
				return FMT_FORMAT( "{} vert{} moved", vertices.size(), vertices.size() == 1 ? "ex" : "ices" );
			}
			if ( op == "remove" ) {
				size_t done = 0;
				for ( const auto i : chosen ) {
					if ( element == 1 && !mesh.vertices[i].gone ) { uf::polymesh::removeVertex( mesh, i ); ++done; }
					else if ( element == 2 ) done += uf::polymesh::dissolve( mesh, i ) ? 1 : 0;
					else if ( element == 3 && !mesh.faces[i].gone ) { uf::polymesh::removeFace( mesh, i ); ++done; }
				}
				chosen.clear();
				return done ? FMT_FORMAT( "{} of the {} taken out", done, names[element] ) : FMT_FORMAT( "error: none of those {} could be taken out", names[element] );
			}
			if ( op == "merge" || op == "collapse" ) {
				if ( element == 1 ) {
					const int32_t one = uf::polymesh::merge( mesh, chosen );
					if ( one < 0 ) return "error: those vertices cannot be made one (a face would go round one twice)";
					chosen = { one };
					return FMT_FORMAT( "vertices made one ({})", one );
				}
				if ( element != 2 ) return wants( 2 );
				uf::stl::vector<int32_t> ones;
				for ( const auto e : chosen ) if ( const int32_t one = uf::polymesh::collapse( mesh, e ); one >= 0 ) ones.emplace_back( one );
				if ( ones.empty() ) return "error: those edges cannot be collapsed";
				::mapper.element = 1;
				chosen = ones;
				return FMT_FORMAT( "{} edge{} collapsed", ones.size(), ones.size() == 1 ? "" : "s" );
			}
			if ( op == "split" ) {
				if ( element != 2 ) return wants( 2 );
				uf::stl::vector<int32_t> made;
				for ( const auto e : chosen ) if ( const int32_t v = uf::polymesh::split( mesh, e, t ); v >= 0 ) made.emplace_back( v );
				if ( made.empty() ) return "error: those edges cannot be cut there";
				::mapper.element = 1;
				chosen = made;
				return FMT_FORMAT( "{} edge{} cut", made.size(), made.size() == 1 ? "" : "s" );
			}
			if ( op == "connect" ) {
				// (vertices: each two a face has; edges: cut through their middles, as a ring chosen is cut round)
				if ( element != 1 && element != 2 ) return wants( 1 );
				const auto was = mesh;
				uf::stl::vector<int32_t> ends = chosen, edges;
				if ( element == 2 ) { ends.clear(); for ( const auto e : chosen ) if ( const int32_t v = uf::polymesh::split( mesh, e, 0.5f ); v >= 0 ) ends.emplace_back( v ); }
				for ( size_t i = 0; i < ends.size(); ++i ) for ( size_t j = i + 1; j < ends.size(); ++j ) if ( uf::polymesh::connect( mesh, ends[i], ends[j] ) ) {
					const int32_t half = uf::polymesh::find( mesh, ends[i], ends[j] );
					if ( half >= 0 ) edges.emplace_back( uf::polymesh::edgeOf( half ) );
				}
				if ( edges.empty() ) { mesh = was; return "error: no two of those have a face to cut between them"; }
				::mapper.element = 2;
				chosen = edges;
				return FMT_FORMAT( "{} edge{} made", edges.size(), edges.size() == 1 ? "" : "s" );
			}
			if ( op == "dissolve" ) {
				if ( element != 2 ) return wants( 2 );
				size_t done = 0;
				for ( const auto e : chosen ) done += uf::polymesh::dissolve( mesh, e ) ? 1 : 0;
				chosen.clear();
				return done ? FMT_FORMAT( "{} edge{} dissolved", done, done == 1 ? "" : "s" ) : "error: none of those edges is between two faces";
			}
			return FMT_FORMAT( "error: {} is not done to elements", op );
		}, merge );
	}
	// a model made a mapped object (Convert to Mesh): its triangles where its nodes are drawn now, each mapped as its UVs say (uf::polymesh::fromTriangles), at
	// the model's place; its materials assets of their own: one that is one already as it is, a model's own written beside the map (materials/<model>/<it>.pack,
	// its images as they are held now); a node chosen is its model's
	uf::stl::string mapConvert( uf::Object& chosen ) {
		uf::Object* model = &chosen;
		int32_t node = -1;
		if ( !uf::graph::instanceOf( chosen ) && !( ::nodeOf( chosen, model, node ) && model && uf::graph::instanceOf( *model ) ) ) return FMT_FORMAT( "error: {} is no model (nothing of it is drawn as a graph's)", chosen.getName() );
		uint32_t made = 0;
		size_t skipped = 0, triangles = 0, unseen = 0;
		const auto said = ::mapEdit( [&]() -> uf::stl::string {
			auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *model );
			const auto slots = uf::graph::textureSlots( resources );
			const auto origin = ::worldOf( *model ).position;
			const auto folder = ::directoryOf( ::mapper.file );
			const auto uri = uf::graph::fileOf( *model );
			auto stem = uf::io::basename( uri.empty() ? model->getName() : uri );
			for ( auto& c : stem ) if ( !std::isalnum( (unsigned char) c ) && c != '_' && c != '-' ) c = '_';
			pod::Geom::Object object;
			object.name = FMT_FORMAT( "{}_mesh", stem );
			object.transform.position = origin;
			// (a material by its key: an asset's path as it is, else written as one, its slots' images those it is drawn with)
			uf::stl::unordered_map<uf::stl::string, int32_t> materials;
			const auto materialOf = [&]( int32_t place ) -> int32_t {
				if ( place < 0 || place >= (int32_t) resources.materials.keys.size() ) return -1;
				const auto& key = resources.materials.keys[place];
				if ( auto it = materials.find( key ); it != materials.end() ) return it->second;
				uf::stl::string path = key;
				if ( key.find( "://" ) == uf::stl::string::npos ) {
					auto name = key;
					for ( auto& c : name ) if ( !std::isalnum( (unsigned char) c ) && c != '_' && c != '-' ) c = '_';
					path = FMT_FORMAT( "./materials/{}/{}.pack", stem, name );
					const auto& material = resources.materials.map[key];
					uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>> images;
					for ( const auto& texture : uf::graph::materialTextures() ) {
						const int32_t index = material.*texture.index;
						if ( index < 0 ) continue;
						const auto image = resources.images.map.find( uf::graph::imageOf( resources, slots, index, false ) );
						if ( image != resources.images.map.end() && !image->second.data.getPixels().empty() ) images.emplace_back( texture.name, &image->second.data );
						else ++unseen;
					}
					const auto file = uf::io::resolveURI( path, folder );
					uf::io::mkdir( uf::io::directory( file ) );
					if ( !uf::graph::writeMaterial( file, material, images ) ) path.clear();
				}
				const int32_t index = path.empty() ? -1 : uf::polymesh::material( object.mesh, path );
				materials[key] = index;
				return index;
			};
			uf::stl::vector<pod::Vector3f> positions;
			uf::stl::vector<pod::Vector2f> uvs;
			uf::stl::vector<int32_t> faced;
			const auto& graphModel = uf::graph::modelOf( *model );
			for ( size_t n = 0; n < graphModel.nodes.size(); ++n ) {
				const auto& at = graphModel.nodes[n];
				auto* entity = uf::graph::entityOf( *model, (int32_t) n );
				if ( at.mesh < 0 || at.mesh >= (int32_t) graphModel.meshes.size() || !entity ) continue;
				const pod::Matrix4f world = uf::transform::model( ::worldOf( *entity ) );
				const auto& name = graphModel.meshes[at.mesh];
				auto& mesh = resources.meshes[name];
				const auto& primitives = resources.primitives[name];
				mesh.updateDescriptor();
				for ( size_t v = 0; v < mesh.buffer_views.size(); ++v ) {
					const auto& view = mesh.buffer_views[v];
					if ( !view.has( "position" ) || !view["position"].valid() ) continue;
					const auto& place = view["position"];
					const bool textured = view.has( "uv" ) && view["uv"].valid();
					const bool indexed = view.has( "index" ) && view["index"].valid() && view.index.count;
					const int32_t material = v < primitives.size() ? materialOf( (int32_t) primitives[v].instance.materialID ) : -1;
					const bool strip = view.topology == uf::mesh::Topology::STRIP;
					const size_t slotsOf = indexed ? ( strip ? uf::mesh::triangleSlots( view ) : view.index.count / 3 ) : view.vertex.count / 3;
					for ( size_t t = 0; t < slotsOf; ++t ) {
						size_t corner[3];
						if ( strip ) {
							if ( !uf::mesh::isTriangle( view, view["index"], t ) ) continue;
							for ( int k = 0; k < 3; ++k ) corner[k] = uf::mesh::fetchIndex( view, view["index"], t + k );
							if ( t % 2 ) std::swap( corner[1], corner[2] ); // (a strip's every other one turned)
						} else for ( int k = 0; k < 3; ++k ) corner[k] = indexed ? uf::mesh::fetchIndex( view, view["index"], t * 3 + k ) : t * 3 + k;
						for ( int k = 0; k < 3; ++k ) {
							positions.emplace_back( uf::matrix::multiply( world, uf::mesh::fetchVertex( view, place, corner[k] ) ) - origin );
							uvs.emplace_back( textured ? uf::mesh::fetchVertexAttribute<pod::Vector2f>( view, view["uv"], corner[k] ) : pod::Vector2f{ 0, 0 } );
						}
						faced.emplace_back( material );
					}
				}
			}
			triangles = faced.size();
			if ( !triangles ) return FMT_FORMAT( "error: {} draws no triangles here (streamed out, or none of its own)", model->getName() );
			skipped = uf::polymesh::fromTriangles( object.mesh, positions, uvs, faced );
			made = uf::geom::add( ::mapper.geom, std::move( object ) );
			return "";
		} );
		if ( said.starts_with( "error" ) ) return said;
		if ( made ) { ::mapper.choosing = made; ::mapper.waited = 0; }
		const auto* object = uf::geom::find( ::mapper.geom, made );
		int32_t v = 0, e = 0, f = 0;
		if ( object ) uf::polymesh::count( object->mesh, v, e, f );
		return FMT_FORMAT( "{} made object {}: {} triangles into {} faces{}{}", model->getName(), made, triangles, f, skipped ? FMT_FORMAT( ", {} left out (no area, or an edge of three)", skipped ) : uf::stl::string(), unseen ? FMT_FORMAT( ", {} of its textures not held here (written without them)", unseen ) : uf::stl::string() );
	}
	// what is done to a mapped object whole (what is chosen of it, or it selected): cut by a plane in the world (keep: 1 or -1 a side kept and closed, 0 both),
	// mirrored through one (keep: joined to its image; 0 in place)
	// one mapped object made with another (union, less it, or what both are of: uf::polymesh::boolean), the other taken into it (out of the map)
	uf::stl::string mapBoolean( uint32_t a, uint32_t b, int op ) {
		const char* names[] = { "made one with", "less", "kept where it meets" };
		if ( op < 0 || op > 2 ) return "error: a boolean is a union, a subtract or an intersect";
		const auto said = ::mapEdit( [&]() -> uf::stl::string {
			auto* one = uf::geom::find( ::mapper.geom, a );
			const auto* two = uf::geom::find( ::mapper.geom, b );
			if ( !one || !two || a == b ) return FMT_FORMAT( "error: a boolean is of two of the map's objects ({} and {})", a, b );
			// (the other in its space: where its vertices are in the world, its textures where they are)
			const auto wa = ::mappedWorld( a ), wb = ::mappedWorld( b );
			auto other = two->mesh;
			for ( auto& v : other.vertices ) if ( !v.gone ) v.position = ::ownAt( wa, ::worldAt( wb, v.position ) );
			const auto back = uf::quaternion::inverse( wa.orientation );
			for ( auto& face : other.faces ) if ( !face.gone ) {
				auto& m = face.mapping;
				const auto u = uf::quaternion::rotate( wb.orientation, m.u ), v = uf::quaternion::rotate( wb.orientation, m.v );
				m.offset.x += uf::vector::dot( wa.position - wb.position, u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f );
				m.offset.y += uf::vector::dot( wa.position - wb.position, v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f );
				m.u = uf::quaternion::rotate( back, u ); m.v = uf::quaternion::rotate( back, v );
			}
			if ( !uf::polymesh::boolean( one->mesh, other, op ) ) return "error: those cannot be made one (their pieces would not join)";
			auto& objects = ::mapper.geom.objects;
			objects.erase( std::remove_if( objects.begin(), objects.end(), [&]( const pod::Geom::Object& o ) { return o.id == b; } ), objects.end() );
			if ( ::mapper.picked == a || ::mapper.picked == b ) ::mapper.chosen.clear();
			return FMT_FORMAT( "{} {} {} (taken into it)", a, names[op], b );
		} );
		if ( !said.starts_with( "error" ) ) { ::mapper.current = a; ::mapper.previous = 0; ::mapper.choosing = a; ::mapper.waited = 0; }
		return said;
	}
	uint32_t mapTarget() {
		if ( ::mapper.on && ::mapper.element && uf::geom::find( ::mapper.geom, ::mapper.picked ) ) return ::mapper.picked;
		auto* chosen = ::selection();
		return chosen ? ::mappedId( *chosen ) : 0;
	}
	uf::stl::string mapObjectOp( const uf::stl::string& op, const pod::Vector3f& point, const pod::Vector3f& normal, int keep ) {
		const uint32_t id = ::mapTarget();
		if ( !id ) return "error: no mapped object is chosen";
		return ::mapEdit( [&]() -> uf::stl::string {
			auto* object = uf::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			const auto world = ::mappedWorld( id );
			// (the plane in its own space: a normal goes by the inverse scale)
			const auto at = ::ownAt( world, point );
			const auto way = uf::quaternion::rotate( uf::quaternion::inverse( world.orientation ), normal ) * world.scale;
			if ( op == "clip" ) {
				if ( !uf::polymesh::clip( object->mesh, at, way, keep ) ) return "error: it cannot be cut there";
				return keep ? FMT_FORMAT( "{} clipped", id ) : FMT_FORMAT( "{} cut", id );
			}
			if ( op == "mirror" ) {
				if ( !uf::polymesh::mirror( object->mesh, at, way, keep != 0 ) ) return "error: it cannot be mirrored there (clip it to one side first)";
				if ( id == ::mapper.picked ) ::mapper.chosen.clear();
				return FMT_FORMAT( "{} mirrored", id );
			}
			return FMT_FORMAT( "error: {} is not done to objects", op );
		} );
	}
	// a mapped object cut across an axis through the middle of what is chosen of it (or its origin)
	uf::stl::string mapCut( int axis ) {
		const uint32_t id = ::mapTarget();
		pod::Transform<> pivot;
		const pod::Vector3f point = id == ::mapper.picked && ::elementPivot( pivot ) ? pivot.position : ::mappedWorld( id ).position;
		pod::Vector3f normal = { 0, 0, 0 };
		normal[axis] = 1;
		return ::mapObjectOp( "clip", point, normal, 0 );
	}
	uf::stl::string mapMirror( int axis ) {
		pod::Vector3f normal = { 0, 0, 0 };
		normal[axis] = 1;
		return ::mapObjectOp( "mirror", ::mappedWorld( ::mapTarget() ).position, normal, 1 );
	}
	// `editor mesh ...`: what the mapper's keys and tools do, as verbs
	uf::stl::string meshVerb( const uf::stl::vector<uf::stl::string>& a ) {
		const auto sub = a.size() > 1 ? a[1] : uf::stl::string( "" );
		const auto number = [&]( size_t i, float fallback ) { return i < a.size() ? (float) std::atof( a[i].c_str() ) : fallback; };
		const auto id = [&]( size_t i ) -> uint32_t { return i < a.size() ? (uint32_t) std::strtoul( a[i].c_str(), NULL, 10 ) : 0; };
		if ( sub.empty() || sub == "status" ) { ::findMap(); return ::mapStatus(); }
		if ( sub == "on" || sub == "off" ) { ::mapMode( sub == "on" ); return ::mapStatus(); }
		if ( sub == "step" ) { if ( a.size() > 2 ) ::mapper.step = std::clamp( number( 2, 0.5f ), 1.0f / 64.0f, 64.0f ); return ::mapStatus(); }
		if ( sub == "material" ) { ::mapper.material = a.size() > 2 ? a[2] : uf::stl::string( "" ); return ::mapStatus(); }
		// a colour: r g b [a] from `from` on (0 to 1 each; alpha 1 unsaid)
		const auto colourAt = [&]( size_t from ) { return pod::Vector4f{ number( from, 1 ), number( from + 1, 1 ), number( from + 2, 1 ), number( from + 3, 1 ) }; };
		if ( sub == "tint" ) {
			if ( a.size() < 5 ) return "invalid invocation: editor mesh tint <r> <g> <b> [a]";
			::mapper.color = colourAt( 2 );
			return ::mapStatus();
		}
		// an object's colour (or every object's), what its draws are multiplied by
		if ( sub == "color" ) {
			if ( a.size() < 6 ) return "invalid invocation: editor mesh color <id|all> <r> <g> <b> [a]";
			const bool all = a[2] == "all";
			const uint32_t which = all ? 0 : id( 2 );
			const auto colour = colourAt( 3 );
			return ( ::saveStatus = ::mapEdit( [&]() -> uf::stl::string {
				size_t coloured = 0;
				for ( auto& o : ::mapper.geom.objects ) if ( all || o.id == which ) { o.color = colour; ++coloured; }
				if ( !coloured ) return FMT_FORMAT( "error: the map has no object {}", a[2] );
				return FMT_FORMAT( "{} object{} coloured {:.3g},{:.3g},{:.3g},{:.3g}", coloured, coloured == 1 ? "" : "s", colour.x, colour.y, colour.z, colour.w );
			} ) );
		}
		if ( sub == "new" ) { uf::stl::string why; return ::ensureMap( why ) ? ::mapStatus() : "error: " + why; }
		if ( sub == "block" ) { ::mapMode( true ); ::mapper.block.phase = 1; return ::mapStatus(); }
		// (an outline's shape: on the floor at y, of the height, through x z pairs)
		if ( sub == "polygon" || sub == "walls" ) {
			const bool walls = sub == "walls";
			const size_t from = walls ? 3 : 2;
			const bool closed = !walls || ( a.size() > 2 && a[2] == "closed" );
			if ( a.size() < from + 2 || ( a.size() - from - 2 ) % 2 ) return walls ? "invalid invocation: editor mesh walls open|closed <y> <height> <x> <z> ..." : "invalid invocation: editor mesh polygon <y> <height> <x> <z> ...";
			uf::stl::vector<pod::Vector3f> points;
			for ( size_t i = from + 2; i + 1 < a.size(); i += 2 ) points.push_back( { number( i, 0 ), number( from, 0 ), number( i + 1, 0 ) } );
			return ( ::saveStatus = ::mapOutline( points, walls, closed, number( from + 1, 2 ), 1 ) );
		}
		if ( sub == "box" || sub == "room" ) {
			if ( a.size() < 8 ) return FMT_FORMAT( "invalid invocation: editor mesh {} <x0> <y0> <z0> <x1> <y1> <z1>", sub );
			const pod::Vector3f p = { number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) }, q = { number( 5, 0 ), number( 6, 0 ), number( 7, 0 ) };
			return ( ::saveStatus = ::mapBlock( uf::vector::min( p, q ), uf::vector::max( p, q ), sub == "room" ) );
		}
		if ( sub == "move" ) {
			if ( a.size() < 6 ) return "invalid invocation: editor mesh move <id> <x> <y> <z>";
			const uint32_t which = id( 2 );
			return ::mapEdit( [&]() -> uf::stl::string {
				auto* object = uf::geom::find( ::mapper.geom, which );
				if ( !object ) return FMT_FORMAT( "error: the map has no object {}", which );
				object->transform.position = { number( 3, 0 ), number( 4, 0 ), number( 5, 0 ) };
				return FMT_FORMAT( "{} moved", which );
			} );
		}
		if ( sub == "flip" ) {
			const uint32_t which = id( 2 );
			return ::mapEdit( [&]() -> uf::stl::string {
				auto* object = uf::geom::find( ::mapper.geom, which );
				if ( !object ) return FMT_FORMAT( "error: the map has no object {}", which );
				uf::polymesh::flip( object->mesh );
				return FMT_FORMAT( "{} turned inside out", which );
			} );
		}
		if ( sub == "paint" ) {
			if ( a.size() < 4 ) return "invalid invocation: editor mesh paint <id> <face|all> [material]";
			return ( ::saveStatus = ::mapPaint( id( 2 ), a[3] == "all" ? -1 : std::atoi( a[3].c_str() ), a.size() > 4 ? a[4] : ::mapper.material ) );
		}
		// where the player starts (the map's info_player_start: an object of no faces, where a graph puts the player), at the pivot or where it is said
		if ( sub == "start" ) {
			const pod::Vector3f at = a.size() > 4 ? pod::Vector3f{ number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) } : ::orbit.pivot;
			return ( ::saveStatus = ::mapEdit( [&]() -> uf::stl::string {
				for ( auto& o : ::mapper.geom.objects ) if ( o.name == "info_player_start" ) { o.transform.position = at; return FMT_FORMAT( "the player starts at {:.4g},{:.4g},{:.4g}", at.x, at.y, at.z ); }
				pod::Geom::Object start;
				start.name = "info_player_start";
				start.collision = pod::Geom::NONE;
				start.transform.position = at;
				const auto made = uf::geom::add( ::mapper.geom, std::move( start ) );
				return FMT_FORMAT( "the player starts at {:.4g},{:.4g},{:.4g} ({})", at.x, at.y, at.z, made );
			} ) );
		}
		// (elements: what a click picks, what is chosen, what is done to it)
		const auto elementOf = []( const uf::stl::string& word ) { return word == "vertex" ? 1 : word == "edge" ? 2 : word == "face" ? 3 : word == "object" ? 0 : -1; };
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
		// (a model, the selection or one by uid, made a mapped object)
		if ( sub == "convert" ) {
			auto* entity = a.size() > 2 ? ::byUid( (size_t) std::strtoull( a[2].c_str(), NULL, 10 ) ) : ::selection();
			if ( !entity ) return "invalid invocation: editor mesh convert [uid] (a model, or the selection)";
			return ( ::saveStatus = ::mapConvert( *entity ) );
		}
		if ( sub == "boolean" ) {
			const int op = a.size() > 2 ? ( a[2] == "union" ? 0 : a[2] == "subtract" ? 1 : a[2] == "intersect" ? 2 : -1 ) : -1;
			if ( op < 0 || a.size() < 5 ) return "invalid invocation: editor mesh boolean union|subtract|intersect <id> <other id>";
			return ( ::saveStatus = ::mapBoolean( id( 3 ), id( 4 ), op ) );
		}
		if ( sub == "slice" ) return ( ::saveStatus = ::mapShapeOp( sub, { number( 2, (float) ::mapper.slices[0] ), number( 3, (float) ::mapper.slices[1] ), 0 } ) );
		// (the chosen faces' textures: fit|left|right|top|bottom|center|world|face|wrap, turn <degrees>, scale <u> <v>, offset <u> <v>; lock on|off)
		if ( sub == "texture" ) {
			const uf::stl::string how = a.size() > 2 ? a[2] : "";
			if ( how.empty() ) return "invalid invocation: editor mesh texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>";
			return ( ::saveStatus = ::mapShapeOp( "texture." + how, { number( 3, 0 ), number( 4, 0 ), 0 }, number( 3, 15 ) ) );
		}
		// (the blend brush: on|off, weight|radius|strength <value>; a dab of it at a point in the world, one change; the chosen painted outright)
		if ( sub == "brush" ) {
			auto& brush = ::mapper.brush;
			const uf::stl::string what = a.size() > 2 ? a[2] : "";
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
			uf::stl::string why;
			if ( !::ensureMap( why ) ) return "error: " + why;
			::commit();
			::mapper.before = ::bytesOf( ::mapper.geom );
			brush.at = { number( 2, 0 ), number( 3, 0 ), number( 4, 0 ) };
			::brushDab( a.size() > 5 ? std::clamp( number( 5, 1 ), 0.0f, 1.0f ) : brush.weight );
			::brushed();
			return ::saveStatus;
		}
		if ( sub == "blend" ) return ( ::saveStatus = ::mapShapeOp( sub, {}, number( 2, ::mapper.brush.weight ) ) );
		if ( sub == "lock" ) { if ( a.size() > 2 ) ::mapper.lock = a[2] == "on"; return FMT_FORMAT( "textures {}", ::mapper.lock ? "locked to their faces" : "the world's as faces move" ); }
		if ( sub == "amount" ) { if ( a.size() > 2 ) ::mapper.amount = std::max( 0.0f, number( 2, 0.25f ) ); return ::mapStatus(); }
		const auto axisOf = []( const uf::stl::string& word ) { return word == "x" ? 0 : word == "y" ? 1 : word == "z" ? 2 : -1; };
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
			uf::stl::string out = ::mapStatus();
			for ( const auto& o : ::mapper.geom.objects ) {
				int32_t v, e, f;
				uf::polymesh::count( o.mesh, v, e, f );
				out += FMT_FORMAT( "\n{} {} at {:.4g},{:.4g},{:.4g}: {} vertices, {} edges, {} faces, {}, colour {:.3g},{:.3g},{:.3g},{:.3g}", o.id, o.name, o.transform.position.x, o.transform.position.y, o.transform.position.z, v, e, f, o.collision == pod::Geom::NONE ? "no body" : o.collision == pod::Geom::HULL ? "a hull" : "still", o.color.x, o.color.y, o.color.z, o.color.w );

			}
			return out;
		}
		return "invalid invocation: editor mesh [status|on|off|new|step <m>|material <path>|tint <r> <g> <b> [a]|block|box|room <x0> <y0> <z0> <x1> <y1> <z1>|move <id> <x> <y> <z>|paint <id> <face|all> [material]|color <id|all> <r> <g> <b> [a]|flip|duplicate|delete <id>|start [x y z]|list|element vertex|edge|face|object|select <id> vertex|edge|face [index ...]|extrude|nudge <x> <y> <z>|split [t]|merge|collapse|connect|dissolve|remove|loop|ring|grow|shrink|combine|push|inset|bevel|thicken [m]|bridge|slice [u] [v]|amount <m>|cut x|y|z|mirror x|y|z|clip|mirror <x> <y> <z> <nx> <ny> <nz> [keep]|polygon <y> <height> <x> <z> ...|walls open|closed <y> <height> <x> <z> ...|boolean union|subtract|intersect <id> <other id>|convert [uid]|texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>|lock on|off|brush [on|off|weight|radius|strength <value>]|dab <x> <y> <z> [weight]|blend <weight>]";
	}

	// a value by its path as a file writes it (transform/position, metadata/light/power): what the console's `editor get` and `editor set` take
	uf::stl::vector<uf::stl::string> pathOf( const uf::stl::string& text ) {
		uf::stl::vector<uf::stl::string> path;
		for ( auto& part : uf::string::split( text, "/" ) ) if ( !part.empty() ) path.emplace_back( part );
		return path;
	}
	ext::json::Value* memberAt( ext::json::Value& root, const uf::stl::vector<uf::stl::string>& path ) {
		ext::json::Value* at = &root;
		for ( const auto& key : path ) {
			if ( ext::json::isArray( *at ) ) { const size_t i = std::strtoul( key.c_str(), NULL, 10 ); if ( i >= at->size() ) return NULL; at = &(*at)[i]; }
			else if ( ext::json::isObject( *at ) && at->contains( key ) ) at = &(*at)[key];
			else return NULL;
		}
		return at;
	}
	// the same, made where it is not of what is an object (or nothing yet): a list's member is not made
	ext::json::Value* madeAt( ext::json::Value& root, const uf::stl::vector<uf::stl::string>& path ) {
		ext::json::Value* at = &root;
		for ( const auto& key : path ) {
			if ( ext::json::isArray( *at ) ) { const size_t i = std::strtoul( key.c_str(), NULL, 10 ); if ( i >= at->size() ) return NULL; at = &(*at)[i]; }
			else if ( ext::json::isObject( *at ) || ext::json::isNull( *at ) ) at = &(*at)[key];
			else return NULL;
		}
		return at;
	}
	// the property (uf::property) a path of its metadata is, or is in (a list's element, an object's member): its name and how many of the path's keys it is (0: none)
	std::pair<uf::stl::string, size_t> declaredOf( uf::Object& entity, const uf::stl::vector<uf::stl::string>& where ) {
		for ( size_t n = where.size(); n > 0; --n ) if ( auto name = ::dotted( { where.begin(), where.begin() + n } ); uf::property::find( entity, name ).binding ) return { name, n };
		return { "", 0 };
	}
	// a value set at a path that is a property or in one: the whole of it set on what holds it, as it was kept for the change begun and for revert, its path to be
	// saved; "" or why not
	uf::stl::string setDeclared( uf::Object& entity, const uf::stl::string& name, size_t depth, const uf::stl::vector<uf::stl::string>& where, const ext::json::Value& value ) {
		ext::json::Value whole = value;
		if ( depth < where.size() ) {
			whole = uf::property::get( entity, name );
			auto* at = ::memberAt( whole, { where.begin() + depth, where.end() } );
			if ( !at ) at = ::madeAt( whole, { where.begin() + depth, where.end() } ); // (a key of what is kept by name: made, as a file says it once it is saved)
			if ( !at ) return FMT_FORMAT( "{} has no {}", name, ::dotted( { where.begin() + depth, where.end() } ) );
			if ( at->is<int64_t>( true ) && value.is<double>( true ) ) *at = (int64_t) std::llround( value.as<double>( 0.0 ) ); else *at = value; // (a number stays the kind of number it was)
		}
		uf::stl::vector<uint8_t> was;
		uf::property::pack( entity, name, was );
		const auto why = uf::property::set( entity, name, whole );
		if ( !why.empty() ) return why;
		::touchedProperty( entity, name, was );
		::describe( entity, ::keyOf( entity ), name );
		return "";
	}
	// what is under what is written of an entity, farthest first: a node's, what its importer and prefabs say; else what its file imports says
	uf::stl::vector<const uf::description::Description*> layersUnder( uf::Object& entity ) {
		uf::stl::vector<const uf::description::Description*> layers;
		if ( const auto* made = uf::description::originOf( entity ); made && made->description ) {
			auto chain = made->description->chain(); // (nearest first)
			if ( !uf::graph::nodeOf( entity ) && !chain.empty() ) chain.erase( chain.begin() ); // (what is written of it is its own: what it imports is under it)
			layers.assign( chain.rbegin(), chain.rend() );
		}
		return layers;
	}
	// one of a table's structs as what is under what is written of an entity says it, over its defaults (none: a script's table, which no description says)
	struct Under {
		const uf::property::Table& table;
		const std::align_val_t align;
		void* at = NULL;
		Under( uf::Object& entity, const uf::property::Table& table ) : table( table ), align( std::align_val_t( std::max<size_t>( table.align, alignof( std::max_align_t ) ) ) ) {
			if ( !table.construct ) return;
			at = ::operator new( table.size, align );
			table.construct( at );
			uf::description::load( ::layersUnder( entity ), table, at );
		}
		~Under() { if ( at ) { table.destroy( at ); ::operator delete( at, align ); } }
		Under( const Under& ) = delete;
		Under& operator=( const Under& ) = delete;
	};
	// what a property is under what is written of it (what none says: its table's default), as its codec packs it and as JSON: what a reset sets it to (false: a
	// script's). `under`: its table's, read already (an inspector's rows, a table's each)
	bool inheritedOf( uf::Object& entity, const uf::stl::string& name, uf::stl::vector<uint8_t>& out, ext::json::Value* json = NULL, const Under* under = NULL ) {
		const auto bound = uf::property::find( entity, name );
		if ( !bound.binding || !bound.property || !bound.binding->table->construct ) return false;
		std::optional<Under> own;
		if ( !under || &under->table != bound.binding->table ) under = &own.emplace( entity, *bound.binding->table );
		out.clear();
		uf::stl::writer w( out );
		bound.property->codec->pack( bound.property->in( under->at ), w );
		if ( json ) *json = uf::property::write( *bound.property, under->at );
		return true;
	}
	// a property back to what is under what is written of it (inheritedOf), in the change begun: set so, and its key taken out of what it is written into (its
	// delta, its file), not set to that
	void resetTo( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& name ) {
		const auto key = ::keyOf( entity );
		const bool node = uf::graph::nodeOf( entity ) != NULL;
		uf::stl::vector<uint8_t> under, was;
		if ( ::inheritedOf( entity, name, under ) ) {
			::begin( entity );
			uf::property::pack( entity, name, was );
			if ( !uf::property::unpack( entity, name, under ).empty() ) return;
			::touchedProperty( entity, name, was );
			::describe( entity, key, name );
		} else if ( const auto bound = uf::property::find( entity, name ); bound.binding ) ::rewritten( entity, path, uf::property::fallback( *bound.binding->table, *bound.property ) ); // (a script's: its default)
		auto& edit = ::edited( key, &entity );
		if ( node ) {
			// (its delta without it: saved as it is now)
			auto delta = ::deltaCopy( key );
			if ( const auto* p = uf::description::path( name ) ) uf::description::erase( delta.values, p->hash );
			::described( key, std::make_shared<const uf::description::Description>( std::move( delta ) ) );
			return;
		}
		if ( !edit.resets( name ) ) edit.reset.emplace_back( name );
	}
	ext::json::Value get( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			if ( path[1] == "position" ) return uf::vector::encode( transform.position );
			if ( path[1] == "scale" ) return uf::vector::encode( transform.scale );
			if ( path[1] == "orientation" ) return uf::vector::encode( transform.orientation );
			if ( path[1] == "rotation" ) return uf::vector::encode( uf::editor::eulerOf( transform.orientation ) * ( 180.0f / PI ) );
		}
		// a property, or a member of one: as what holds it has it
		if ( path.size() > 1 && path[0] == "metadata" ) {
			const uf::stl::vector<uf::stl::string> where( path.begin() + 1, path.end() );
			if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) {
				auto value = uf::property::get( entity, name );
				if ( depth == where.size() ) return value;
				const auto* at = ::memberAt( value, { where.begin() + depth, where.end() } );
				return at ? *at : ext::json::null();
			}
			// a group of properties (metadata/light, metadata/mover/sounds): each under it, as a file says them
			ext::json::Value group;
			for ( const auto& b : uf::property::of( entity ) ) for ( const auto& property : b.binding->table->properties ) {
				if ( property.path.size() <= where.size() || !std::equal( where.begin(), where.end(), property.path.begin() ) ) continue;
				if ( auto* at = ::madeAt( group, { property.path.begin() + where.size(), property.path.end() } ) ) *at = uf::property::write( property, b.object );
			}
			if ( !ext::json::isNull( group ) ) return group;
		}
		return ext::json::null(); // (what no table declares is nothing it has)
	}
	bool assign( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value );
	bool set( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value ) {
		::begin( entity );
		const bool done = ::assign( entity, path, value );
		if ( done && path[0] == "transform" ) ::moving();
		::commit();
		return done;
	}
	// (in the change begun)
	bool assign( uf::Object& entity, const uf::stl::vector<uf::stl::string>& path, const ext::json::Value& value ) {
		if ( path.size() == 2 && path[0] == "transform" && entity.hasComponent<pod::Transform<>>() ) {
			auto& transform = entity.getComponent<pod::Transform<>>();
			const auto key = ::keyOf( entity );
			const bool first = !::edits.count( key );
			const auto before = transform;
			if ( path[1] == "position" ) transform.position = uf::vector::decode( value, transform.position );
			else if ( path[1] == "scale" ) transform.scale = uf::vector::decode( value, transform.scale );
			else if ( path[1] == "orientation" ) transform.orientation = uf::vector::decode( value, transform.orientation );
			else if ( path[1] == "rotation" ) transform.orientation = uf::editor::orientationOf( uf::vector::decode( value, pod::Vector3f{} ) * ( PI / 180.0f ) );
			else return false;
			auto& made = ::edited( key, &entity );
			if ( first ) made.transform = before;
			made.moved = true;
			::describeTransform( entity, key, made );
			return true;
		}
		if ( path.size() < 2 || path[0] != "metadata" ) return false;
		const uf::stl::vector<uf::stl::string> where( path.begin() + 1, path.end() );
		// a property of one of its behaviors (uf::property), or a member of one: set on what holds it, which makes again what it is made into
		if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) return ::setDeclared( entity, name, depth, where, value ).empty();
		return false; // (what no table declares is nothing it has)
	}

	void describe( uf::Object& entity, const Key& key, const uf::stl::string& name ) {
		if ( key.id.empty() || !uf::graph::nodeOf( entity ) ) return; // (a node kept by its ID)
		const auto* path = uf::description::path( name );
		const auto bound = uf::property::find( entity, name );
		if ( !path || !bound.property ) return; // (a script's: no description says it)
		auto delta = ::deltaCopy( key );
		uf::description::put( delta.values, *path, bound.property->in( bound.object ) );
		::described( key, std::make_shared<const uf::description::Description>( std::move( delta ) ) );
	}
	// (over what its delta said of it: its turn and size where they are not what they were; one placed by an offset from its importer's is placed outright)
	void describeTransform( uf::Object& entity, const Key& key, const Edits& made ) {
		using Description = uf::description::Description;
		if ( key.id.empty() || !uf::graph::nodeOf( entity ) || !entity.hasComponent<pod::Transform<>>() ) return; // (a node kept by its ID)
		const auto& transform = entity.getComponent<pod::Transform<>>();
		auto delta = ::deltaCopy( key );
		uint8_t sets = made.delta ? made.delta->transformSet : 0;
		delta.transform = made.delta ? made.delta->transform : pod::Transform<>{};
		delta.anchor = made.delta ? made.delta->anchor : uf::stl::string();
		const bool outright = sets & Description::OFFSET;
		sets &= ~Description::OFFSET;
		delta.transform.position = transform.position;
		sets |= Description::POSITION;
		if ( outright || transform.orientation != made.transform.orientation ) { delta.transform.orientation = transform.orientation; sets |= Description::ORIENTATION; }
		if ( outright || transform.scale != made.transform.scale ) { delta.transform.scale = transform.scale; sets |= Description::SCALE; }
		delta.transformSet = sets;
		::described( key, std::make_shared<const Description>( std::move( delta ) ) );
	}
	Target targetOf( const Key& key, uf::Object* entity ) {
		Target target;
		if ( key.id.empty() ) { target.why = "it has no ID (made by the game or a script: changed here, not saved)"; return target; }
		const auto place = ::placeOf( key );
		if ( !place.isNode() ) {
			// one of a file's entities: under its entry there; else its own file
			if ( ::entryOf( key.id, target.file, target.at ) ) return target;
			const auto& own = entity && entity->hasComponent<uf::ObjectBehavior::Metadata>() ? entity->getComponent<uf::ObjectBehavior::Metadata>().system.filename : uf::stl::string( "" );
			target.file = own.empty() ? key.id : own;
			return target;
		}
		target.name = place.root ? uf::graph::nameOf( uf::graph::modelOf( *place.root ), place.index ) : place.nodes.back();
		// (where its graph's root is said: one of a file's entities, or a file whole)
		const auto top = uf::description::idOf( *place.top );
		if ( top.empty() ) { target.why = "its graph has no file"; return target; }
		if ( !::entryOf( top, target.file, target.at ) ) target.file = top;
		target.nodes = place.nodes;
		return target;
	}
	// (each as its codec packs it where a description keeps it so, a table of a struct's; else, a script's, among what nothing claims, as its JSON)
	void carried( uf::description::Description& into, uf::Object& entity, const uf::stl::vector<uf::stl::string>& names, bool said ) {
		ext::json::Value pending;
		bool scripts = false;
		for ( const auto& name : names ) {
			const auto bound = uf::property::find( entity, name );
			if ( const auto* path = uf::description::path( name ) ) {
				if ( !said ) uf::description::erase( into.values, path->hash );
				else if ( bound.property ) uf::description::put( into.values, *path, bound.property->in( bound.object ) );
				continue;
			}
			if ( !bound.property ) continue;
			if ( !scripts ) {
				scripts = true;
				uf::stl::reader r( into.pending.data(), into.pending.size() );
				if ( !into.pending.empty() ) uf::property::bytes::get( r, pending );
				if ( !ext::json::isObject( pending ) ) pending = ext::json::object();
			}
			if ( !said ) { uf::property::erase( pending, bound.property->name ); continue; }
			ext::json::Value* at = &pending;
			for ( const auto& key : bound.property->path ) { if ( !ext::json::isObject( *at ) ) *at = ext::json::object(); at = &(*at)[key]; }
			*at = uf::property::write( *bound.property, bound.object );
		}
		if ( !scripts ) return;
		into.pending.clear();
		if ( pending.empty() ) return;
		uf::stl::writer w( into.pending );
		uf::property::bytes::put( w, pending );
	}
	// what was changed of an entity, said in what it is written in (its file's entry of it, or its file's own): where it was moved to (each part that is not what
	// it was; all of it, placed outright, where that says it as an offset from what is under it), each property set, each reset taken out
	void written( uf::description::Description& into, uf::Object& entity, const Edits& edit ) {
		using Description = uf::description::Description;
		if ( edit.moved && entity.hasComponent<pod::Transform<>>() ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			const bool moved = transform.position != edit.transform.position, turned = transform.orientation != edit.transform.orientation, sized = transform.scale != edit.transform.scale;
			const bool outright = ( moved || turned || sized ) && ( into.transformSet & Description::OFFSET );
			if ( outright ) into.transformSet &= (uint8_t) ~Description::OFFSET;
			if ( outright || moved ) { into.transform.position = transform.position; into.transformSet |= Description::POSITION; }
			if ( outright || turned ) { into.transform.orientation = transform.orientation; into.transformSet |= Description::ORIENTATION; }
			if ( outright || sized ) { into.transform.scale = transform.scale; into.transformSet |= Description::SCALE; }
		}
		::carried( into, entity, edit.sets() );
		::carried( into, entity, edit.reset, false );
	}
	// a node's delta as it is now over what it was as it was first changed, said in what its file says of it: each value that is not what it was (as it is now, or
	// taken out), each part of where it is that is not (all it says of where it is, where that says it as an offset), its flags, and the deltas of what it holds
	void writeDelta( uf::description::Description& into, const uf::description::Description* was, const uf::description::Description* now ) {
		using Description = uf::description::Description;
		static const Description none;
		const auto& a = was ? *was : none;
		const auto& b = now ? *now : none;
		uf::description::Value other;
		for ( const auto& value : uf::description::valuesOf( b.values ) ) {
			if ( uf::description::find( a.values, value.hash, other ) && other.mask == value.mask && other.size == value.size && std::equal( value.data, value.data + value.size, other.data ) ) continue;
			uf::description::put( into.values, value );
		}
		for ( const auto& value : uf::description::valuesOf( a.values ) ) if ( !uf::description::find( b.values, value.hash, other ) ) uf::description::erase( into.values, value.hash );
		if ( a.pending != b.pending ) into.pending = b.pending;
		constexpr uint8_t PARTS = Description::POSITION | Description::ORIENTATION | Description::SCALE, FLAGS = Description::REFERENCE | Description::OFFSET | Description::REORIENT;
		const uint8_t both = a.transformSet & b.transformSet;
		uint8_t parts = ( a.transformSet ^ b.transformSet ) & PARTS;
		if ( ( both & Description::POSITION ) && a.transform.position != b.transform.position ) parts |= Description::POSITION;
		if ( ( both & Description::ORIENTATION ) && a.transform.orientation != b.transform.orientation ) parts |= Description::ORIENTATION;
		if ( ( both & Description::SCALE ) && a.transform.scale != b.transform.scale ) parts |= Description::SCALE;
		const bool flags = ( a.transformSet & FLAGS ) != ( b.transformSet & FLAGS );
		if ( parts && ( into.transformSet & Description::OFFSET ) && !( b.transformSet & Description::OFFSET ) ) parts |= b.transformSet & PARTS; // (an offset there: placed outright)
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
			if ( before && uf::description::toStream( *before ) == uf::description::toStream( delta ) ) continue;
			auto it = std::find_if( into.deltas.begin(), into.deltas.end(), [&]( const Description& d ) { return d.id == delta.id; } );
			if ( it == into.deltas.end() ) { Description made; made.id = delta.id; it = into.deltas.insert( std::upper_bound( into.deltas.begin(), into.deltas.end(), made, byId ), std::move( made ) ); }
			::writeDelta( *it, before, &delta );
		}
		for ( const auto& delta : a.deltas ) if ( !b.delta( delta.id ) ) std::erase_if( into.deltas, [&]( const Description& d ) { return d.id == delta.id; } );
	}
	bool saysNothing( const uf::description::Description& d ) {
		return d.name.empty() && d.type.empty() && d.source.empty() && !d.parent.valid() && d.prefabs.empty() && d.behaviors.empty() && d.values.empty() && !d.transformSet && d.anchor.empty() && !d.flags
			&& d.assets.empty() && d.children.empty() && d.deltas.empty() && d.entities.empty() && d.pending.empty() && !d.nextId;
	}
	// what says nothing on the way to a target, from it up (made to leave it out, put back since), taken out of a description: not its file's own entities
	void pruned( uf::description::Description& d, const Target& t, size_t n = 0 ) {
		if ( n >= t.at.size() + t.nodes.size() ) return;
		const bool entity = n < t.at.size();
		auto& list = entity ? d.entities : d.deltas;
		const auto key = uf::description::Id::of( entity ? t.at[n] : t.nodes[n - t.at.size()] );
		const auto it = std::find_if( list.begin(), list.end(), [&]( const uf::description::Description& e ) { return e.id == key; } );
		if ( it == list.end() ) return;
		::pruned( *it, t, n + 1 );
		if ( !( entity && n == 0 ) && ::saysNothing( *it ) ) list.erase( it );
	}
	// what a description file says of itself, not of its entity's properties (what else is at its root is its system's): uf::description's
	const char* const FIELDS[] = { "name", "type", "behaviors", "assets", "import", "imports", "include", "includes", "metadata", "system", "source", "root", "ignore", "static", "id", "parent", "entities", "next id", "transform" };
	// a description's JSON (toJson's) laid out as a file's text says the same (`text`: what that says, parsed; `folder`: what the file names things from): its
	// imports and assets as it writes them, in its order; its system's keys in its `system` block where its root does not say them; a turn as an axis and an angle
	// where it says one so; what it does not say, named from the folder where it is under it (./x). Its entities and its nodes' deltas each as the text's of its ID.
	// False: its metadata is a file of its own there (what is said of it can't be written)
	bool shaped( ext::json::Value& json, const ext::json::Value& text, const uf::stl::string& folder ) {
		static const ext::json::Value none;
		const auto member = []( const ext::json::Value& j, const char* key ) -> const ext::json::Value& { return ext::json::isObject( j ) && j.contains( key ) ? j[key] : none; };
		const auto without = []( ext::json::Value& j, const char* key ) { if ( ext::json::isObject( j ) && j.contains( key ) ) ( (ext::json::base_value&) j ).erase( key ); };
		if ( !ext::json::isObject( json ) ) return true;
		if ( member( text, "metadata" ).is<uf::stl::string>() ) return false;
		const auto from = [&]( const uf::stl::string& uri ) { return !folder.empty() && uri.size() > folder.size() && uri.starts_with( folder ) ? "./" + uri.substr( folder.size() ) : uri; };
		// (its imports, as the file reads them: a pack by its root)
		{
			const auto imported = [&]( const ext::json::Value& name ) {
				auto uri = uf::io::resolveURI( name.as<uf::stl::string>( "" ), folder );
				if ( uf::string::lowercase( uf::io::extension( uri, -1 ) ) == "pack" ) if ( const auto root = uf::pack::rootOf( uri ); !root.empty() ) uri = root;
				return uri;
			};
			uf::stl::vector<uf::stl::string> written, is;
			for ( const char* key : { "import", "include" } ) if ( member( text, key ).is<uf::stl::string>() ) written.emplace_back( imported( text[key] ) );
			for ( const char* key : { "imports", "includes" } ) ext::json::forEach( member( text, key ), [&]( const ext::json::Value& name ) { if ( name.is<uf::stl::string>() ) written.emplace_back( imported( name ) ); } );
			ext::json::forEach( member( json, "imports" ), [&]( const ext::json::Value& name ) { is.emplace_back( name.as<uf::stl::string>( "" ) ); } );
			if ( is == written ) {
				without( json, "imports" );
				for ( const char* key : { "import", "include", "imports", "includes" } ) if ( !ext::json::isNull( member( text, key ) ) ) json[key] = text[key];
			} else if ( json.contains( "imports" ) ) ext::json::forEach( json["imports"], [&]( ext::json::Value& name ) { name = from( name.as<uf::stl::string>( "" ) ); } );
		}
		// (its assets: each it writes by its name as it writes it, where it writes it; one it does not, after what it is after)
		if ( ext::json::isArray( member( json, "assets" ) ) ) {
			const auto mine = json["assets"];
			uf::stl::vector<ext::json::Value> items( mine.size() );
			uf::stl::vector<int64_t> where( mine.size(), -1 );
			int64_t index = 0;
			ext::json::forEach( member( text, "assets" ), [&]( const ext::json::Value& item ) {
				const auto& name = ext::json::isObject( item ) ? member( item, "filename" ) : item;
				const int64_t at = index++;
				if ( !name.is<uf::stl::string>() ) return;
				const auto uri = uf::io::resolveURI( name.as<uf::stl::string>(), folder );
				for ( size_t i = 0; i < mine.size(); ++i ) {
					if ( where[i] >= 0 || member( mine[i], "filename" ).as<uf::stl::string>( "" ) != uri ) continue;
					auto said = mine[i];
					said["filename"] = name;
					const bool alone = !ext::json::isObject( item ) && said.size() == 1;
					items[i] = alone || uf::editor::dump( said ) == uf::editor::dump( item ) ? item : said;
					where[i] = at;
					break;
				}
			});
			uf::stl::vector<std::tuple<int64_t, int, size_t>> order; // (where the text has it, or has what it is after; then its own place)
			int64_t after = -1;
			for ( size_t i = 0; i < mine.size(); ++i ) {
				if ( where[i] >= 0 ) { order.emplace_back( after = where[i], 0, i ); continue; }
				items[i] = mine[i];
				items[i]["filename"] = from( member( mine[i], "filename" ).as<uf::stl::string>( "" ) );
				order.emplace_back( after, 1, i );
			}
			std::sort( order.begin(), order.end() );
			ext::json::Value out = ext::json::array();
			for ( const auto& [ at, added, i ] : order ) out.emplace_back( items[i] );
			json["assets"] = out;
		}
		// (its system's keys)
		uf::stl::vector<uf::stl::string> system;
		ext::json::forEach( std::as_const( json ), [&]( const uf::stl::string& key, const ext::json::Value& ) {
			if ( std::none_of( std::begin( ::FIELDS ), std::end( ::FIELDS ), [&]( const char* field ) { return key == field; } ) && ext::json::isNull( member( text, key.c_str() ) ) ) system.emplace_back( key );
		});
		for ( const auto& key : system ) { json["system"][key] = json[key]; without( json, key.c_str() ); }
		// (a turn)
		if ( ext::json::isObject( member( member( text, "transform" ), "rotation" ) ) && !ext::json::isNull( member( member( json, "transform" ), "orientation" ) ) ) {
			auto& transform = json["transform"];
			const auto q = uf::vector::decode( transform["orientation"], pod::Quaternion<>{} );
			const float angle = 2.0f * std::acos( std::clamp( (float) q.w, -1.0f, 1.0f ) );
			const float s = std::sqrt( std::max( 0.0f, 1.0f - (float) ( q.w * q.w ) ) );
			ext::json::Value rotation;
			rotation["axis"] = uf::vector::encode( s > 1.0e-5f ? pod::Vector3f{ q.x / s, q.y / s, q.z / s } : pod::Vector3f{ 0, 1, 0 } );
			rotation["angle"] = angle;
			transform["rotation"] = rotation;
			without( transform, "orientation" );
		}
		bool ok = true;
		if ( ext::json::isObject( member( json, "entities" ) ) ) ext::json::forEach( json["entities"], [&]( const uf::stl::string& key, ext::json::Value& entity ) { ok = ::shaped( entity, member( member( text, "entities" ), key.c_str() ), folder ) && ok; } );
		const auto& nodes = member( member( member( text, "metadata" ), "graph" ), "nodes" );
		if ( ext::json::isObject( member( member( member( json, "metadata" ), "graph" ), "nodes" ) ) ) ext::json::forEach( json["metadata"]["graph"]["nodes"], [&]( const uf::stl::string& key, ext::json::Value& node ) { ok = ::shaped( node, member( nodes, key.c_str() ), folder ) && ok; } );
		return ok;
	}
	// the scene's pack, when it was loaded from one: what is saved of its files is written into it; "" when it was not
	uf::stl::string packOf() {
		auto& scene = uf::scene::getCurrentScene();
		return scene.hasComponent<uf::SceneBehavior::Metadata>() ? scene.getComponent<uf::SceneBehavior::Metadata>().mount.pack : uf::stl::string();
	}
	// a file's path in the scene's pack ("" when it is not in one)
	uf::stl::string inPack( const uf::stl::string& file ) {
		const auto pack = ::packOf();
		return !pack.empty() && file.starts_with( pack + "/" ) ? file.substr( pack.size() + 1 ) : uf::stl::string();
	}
	bool writable( const uf::stl::string& file ) { return !::inPack( file ).empty() || uf::vfs::isPhysical( file ); }
	// a file as a save writes it: its description as it says it (the cache's; one the save makes, what it is made with) and as it is to say, its text (a JSON's),
	// and what is saved once it is written (edits by their keys, adds and take outs by their IDs) and said of it
	struct Written {
		uf::description::Description before, after;
		uf::stl::string text;
		bool made = false, changed = false;
		uf::stl::vector<Key> keys;
		uf::stl::vector<uf::stl::string> added, removed, lines;
	};
	// what was changed, written into the files where they say it: each file's description copied from the cache, what was changed said in it typed (properties as
	// what holds them has them, a node's delta, entries added and taken out, what leaves one out), and written as its bytes or, a JSON's, patched into its text by
	// what its JSON is now over what it was (its comments and layout kept); what could not be, said. Given `into`, nothing is written or taken as saved: the files
	// as they would be are put there (an export of the scene)
	uf::stl::string save( uf::stl::unordered_map<uf::stl::string, uf::stl::string>* into = NULL ) {
		using Description = uf::description::Description;
		uf::stl::unordered_map<uf::stl::string, Written> files;
		uf::stl::vector<uf::stl::string> said;
		uf::stl::vector<Key> saved;
		auto& scene = uf::scene::getCurrentScene();
		// (a file as it says it now: none where it can't be written or is not a description)
		const auto fileOf = [&]( const uf::stl::string& file ) -> Written* {
			if ( const auto it = files.find( file ); it != files.end() ) return &it->second;
			const auto* now = ::writable( file ) ? uf::description::load( file ) : NULL;
			if ( !now ) return NULL;
			auto& w = files[file];
			w.before = *now;
			w.after = *now;
			return &w;
		};
		const auto whyNot = []( const Target& t ) { return t.file.empty() ? ( t.why.empty() ? uf::stl::string( "nothing lists it" ) : t.why ) : t.file + ( ::writable( t.file ) ? " is not a description" : " can't be written" ); };
		// what was taken out, by its ID: one of a file's own, its entry taken out (a file, its listing's); else (a graph's node, one of an instance's prefab's
		// entities) what says it leaving it out
		uf::stl::vector<uf::stl::string> dropped; // (a file nothing lists: gone here, and no file says it)
		for ( const auto& [ id, r ] : ::removed ) {
			const auto& t = r.target;
			const auto name = r.node ? t.name : r.description ? id : r.child.file;
			auto* w = t.file.empty() ? NULL : fileOf( t.file );
			bool ok = w != NULL;
			if ( ok && !r.node && !r.description ) ok = std::erase_if( w->after.children, [&]( const uf::description::Child& c ) { return c.file == r.child.file; } ) > 0;
			else if ( ok && !r.node && t.at.size() == 1 ) ok = std::erase_if( w->after.entities, [&]( const Description& e ) { return e.id == uf::description::Id::of( t.at.front() ); } ) > 0;
			else if ( ok ) { auto* entry = ::entryIn( w->after, t, true ); ok = entry != NULL; if ( entry ) entry->flags |= Description::IGNORE_SET | Description::IGNORE; }
			if ( !ok ) {
				said.emplace_back( FMT_FORMAT( "{}: its taking out not saved, {}", name, w ? t.file + " does not say it" : whyNot( t ) ) );
				if ( !r.node && !r.description ) dropped.emplace_back( id );
				continue;
			}
			w->removed.emplace_back( id );
			w->lines.emplace_back( FMT_FORMAT( "took {} out of {}", name, t.file ) );
		}
		// what was added, by its ID: one of a file's entities, its entry made of what it is made from where it is now (what was changed of it said over it below),
		// the file's next ID past it; one taken out after a save and put back: what leaves it out saying so no more (what that made on the way to it, saying
		// nothing else, taken out too), a file listed again
		for ( const auto& [ id, r ] : ::added ) {
			const auto& t = r.target;
			auto* entity = r.node ? NULL : ::entityOf( { id } );
			const auto name = r.node ? t.name : entity ? entity->getName() : r.description ? id : r.child.file;
			const bool own = r.description && !r.node && t.at.size() == 1;
			auto* w = t.file.empty() ? NULL : fileOf( t.file );
			if ( !w ) { said.emplace_back( FMT_FORMAT( "{}: {} not saved, {}", name, own ? "its add" : "putting it back", whyNot( t ) ) ); continue; }
			const bool entry = own && !::entryIn( w->after, t, false );
			if ( entry ) {
				auto description = *r.description;
				description.id = uf::description::Id::of( t.at.front() );
				if ( entity && entity->hasComponent<pod::Transform<>>() ) {
					const auto& transform = entity->getComponent<pod::Transform<>>();
					description.transform.position = transform.position;
					description.transform.orientation = transform.orientation;
					description.transform.scale = transform.scale;
					description.transformSet = (uint8_t) ( ( description.transformSet & ~Description::OFFSET ) | Description::POSITION | Description::ORIENTATION | Description::SCALE );
				}
				auto& entities = w->after.entities;
				entities.insert( std::upper_bound( entities.begin(), entities.end(), description, []( const Description& a, const Description& b ) { return a.id < b.id; } ), std::move( description ) );
				w->after.nextId = std::max( w->after.nextId, ::givenIn( t.file ) + 1 );
			} else if ( r.node || r.description ) {
				if ( auto* left = ::entryIn( w->after, t, false ) ) { left->flags &= (uint8_t) ~( Description::IGNORE_SET | Description::IGNORE ); ::pruned( w->after, t ); }
			} else if ( std::none_of( w->after.children.begin(), w->after.children.end(), [&]( const uf::description::Child& c ) { return c.file == r.child.file; } ) ) w->after.children.emplace_back( r.child );
			w->added.emplace_back( id );
			w->lines.emplace_back( entry ? FMT_FORMAT( "added {} to {} as {}", name, t.file, t.at.front() ) : FMT_FORMAT( "put {} back in {}", name, t.file ) );
		}
		// the scene's own files: what is in its folder
		const auto sceneFile = scene.hasComponent<uf::ObjectBehavior::Metadata>() ? scene.getComponent<uf::ObjectBehavior::Metadata>().system.filename : uf::stl::string( "" );
		const auto sceneFolder = ::directoryOf( sceneFile );
		const auto inScene = [&]( const uf::stl::string& file ) {
			if ( sceneFolder.empty() ) return true; // (nowhere else to put it)
			return uf::io::normalize( uf::vfs::resolveBase( file ) ).starts_with( uf::io::normalize( uf::vfs::resolveBase( sceneFolder ) ) );
		};
		for ( auto& [ key, edit ] : ::edits ) {
			// (a node's is saved from its delta: whether its region is here or away)
			const auto place = ::placeOf( key );
			auto* entity = place.isNode() ? NULL : place.entity;
			if ( !place.isNode() && !entity ) { saved.emplace_back( key ); continue; } // (gone)
			auto target = ::targetOf( key, entity );
			const auto name = entity ? entity->getName() : target.name;
			if ( target.file.empty() ) { said.emplace_back( FMT_FORMAT( "{}: not saved, {}", name, target.why ) ); continue; }
			// a template's (entities/player.json, which other scenes have too): what was changed of it goes into a file of the scene's own that imports it
			// (its name, or another when that is something else's), which the scene lists instead; the world spawns the scene's own player.json
			if ( entity && !inScene( target.file ) ) {
				const auto from = target.file;
				const auto importsIt = [&]( const uf::stl::string& file ) {
					const auto* d = uf::description::load( file );
					return d && std::any_of( d->prefabs.begin(), d->prefabs.end(), [&]( const uf::description::Description* prefab ) { return prefab && prefab->source == from; } );
				};
				// (only where the scene can stand in for it: listed by its files, or its player, which its world spawns from its own player.json; what a script
				// or a graph made from a template is made from it again)
				uf::description::Child listedAs;
				const auto listing = ::listingOf( *entity, &listedAs );
				const bool player = (uf::Entity*) entity == &scene.getPlayer();
				if ( !player && ( listing.empty() || !inScene( listing ) ) ) {
					said.emplace_back( FMT_FORMAT( "{}: not saved, it is made from {} by {}", entity->getName(), from, listing.empty() ? uf::stl::string( "a script or a graph" ) : listing + " (not the scene's)" ) );
					continue;
				}
				uf::stl::string own = sceneFolder + uf::io::filename( from );
				if ( !files.count( own ) && uf::vfs::exists( own ) && !importsIt( own ) ) own = ::unused( sceneFolder, ::stemOf( from ) );
				if ( own.empty() ) { said.emplace_back( FMT_FORMAT( "{}: not saved, no name for it in {}", entity->getName(), sceneFolder ) ); continue; }
				if ( !files.count( own ) && !uf::vfs::exists( own ) ) {
					// (made, importing what it is made from)
					auto& made = files[own];
					ext::json::Value quoted, json; quoted = from;
					made.text = "{\n\t\"import\": " + uf::editor::dump( quoted ) + "\n}\n";
					made.made = true;
					made.before = uf::description::fromJson( ext::json::decode( json, made.text ), own );
					made.after = made.before;
					made.lines.emplace_back( FMT_FORMAT( "made {}, {} with what was changed of it", own, from ) );
				}
				// (the listing lists it in its place)
				if ( auto* listed = !listing.empty() && inScene( listing ) ? fileOf( listing ) : NULL ) {
					auto& children = listed->after.children;
					if ( const auto it = std::find_if( children.begin(), children.end(), [&]( const uf::description::Child& c ) { return c.file == from; } ); it != children.end() ) {
						it->file = own;
						listed->lines.emplace_back( FMT_FORMAT( "{} lists {} instead of {}", listing, own, from ) );
					}
				}
				if ( !into ) entity->getComponent<uf::ObjectBehavior::Metadata>().system.filename = own; // (its root kept: what it says is read from where it was)
				target.file = own;
				target.at.clear();
			}
			auto* w = fileOf( target.file );
			if ( !w ) { said.emplace_back( FMT_FORMAT( "{}: not saved, {}", name, whyNot( target ) ) ); continue; }
			auto* entry = ::entryIn( w->after, target, true );
			if ( !entry ) { said.emplace_back( FMT_FORMAT( "{}: not saved, {} does not say it", name, target.file ) ); continue; }
			if ( entity ) ::written( *entry, *entity, edit );
			else { const auto now = ::deltaOf( key ); ::writeDelta( *entry, edit.delta.get(), now.get() ); } // (a node's, as its delta says it: whether its region is here or away)
			w->keys.emplace_back( key );
		}
		// each file as it is to say (one that says what it said, left as it is): a JSON's text patched by what its JSON is now over what it was, laid out as it is
		// written; a pack's description, its bytes
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> wrong; // (by file: why it is not written)
		for ( auto& [ file, w ] : files ) {
			w.changed = w.made || uf::description::toStream( w.after ) != uf::description::toStream( w.before );
			if ( !w.changed || uf::vfs::format( file ) == "native" ) continue;
			if ( !w.made ) {
				uf::stl::vector<uint8_t> bytes;
				if ( !uf::vfs::read( file, bytes ) ) { wrong[file] = "it cannot be read"; continue; }
				w.text.assign( bytes.begin(), bytes.end() );
			}
			ext::json::Value text;
			ext::json::decode( text, w.text );
			const auto folder = uf::io::directory( file );
			auto before = uf::description::toJson( w.before ), after = uf::description::toJson( w.after );
			if ( !::shaped( before, text, folder ) || !::shaped( after, text, folder ) ) wrong[file] = "its metadata is a file of its own";
			else if ( !uf::editor::patchChanges( w.text, before, after ) ) wrong[file] = "it is not what was expected";
		}
		for ( const auto& [ file, w ] : files ) {
			if ( const auto it = wrong.find( file ); it != wrong.end() ) said.emplace_back( FMT_FORMAT( "{}: not saved, {}", file, it->second ) );
			else said.insert( said.end(), w.lines.begin(), w.lines.end() );
		}
		// the map as the mapper has it (its bytes)
		// (the map's file, while the map is the scene's; one an add wrote that is undone, taken off)
		const bool mapped = ::findMap() != NULL;
		const bool mapping = mapped && ::mapper.unsaved && !::mapper.file.empty();
		uf::stl::vector<const Change*> unmapped;
		if ( !mapped ) for ( const auto& change : ::redos ) if ( change.kind == Change::ADDED && !change.mapped.file.empty() && uf::vfs::exists( change.mapped.file ) ) unmapped.emplace_back( &change );
		uf::stl::vector<uint8_t> map;
		if ( mapping ) {
			map = ::bytesOf( ::mapper.geom );
			if ( !::writable( ::mapper.file ) ) said.emplace_back( FMT_FORMAT( "{}: not saved, it can't be written", ::mapper.file ) );
		}
		const bool mapWrites = mapping && ::writable( ::mapper.file );
		if ( into ) {
			for ( const auto& [ file, w ] : files ) if ( w.changed && !wrong.count( file ) ) ( *into )[file] = uf::vfs::format( file ) == "native" ? uf::editor::dump( uf::description::toJson( w.after ) ) : w.text;
			if ( mapWrites ) ( *into )[::mapper.file] = uf::stl::string( map.begin(), map.end() );
			uf::stl::string out;
			for ( auto& line : said ) out += ( out.empty() ? "" : "\n" ) + line;
			return out;
		}
		const auto pack = ::packOf();
		bool mapWritten = false;
		uf::stl::unordered_map<uf::stl::string, uf::pack::Put> packed; // (by its path in the scene's pack; a description as its bytes)
		uf::stl::unordered_set<uf::stl::string> done, inPacked; // (files written, or that say what they are to already; of them, the pack's)
		const auto write = [&]( const uf::stl::string& file, uf::stl::vector<uint8_t>&& bytes, uf::pack::Format format ) {
			if ( const auto in = ::inPack( file ); !in.empty() ) { packed[in] = { std::move( bytes ), format == uf::pack::Format::NATIVE ? format : uf::pack::nameOf( in ).format }; inPacked.insert( file ); return false; }
			if ( uf::vfs::write( file, bytes.data(), bytes.size() ) != bytes.size() ) { said.emplace_back( FMT_FORMAT( "{} could not be written", file ) ); return false; }
			said.emplace_back( FMT_FORMAT( "wrote {}", file ) );
			return true;
		};
		for ( auto& [ file, w ] : files ) {
			if ( wrong.count( file ) ) continue;
			const bool native = uf::vfs::format( file ) == "native";
			if ( !w.changed || write( file, native ? uf::description::toStream( w.after ) : uf::stl::vector<uint8_t>( w.text.begin(), w.text.end() ), native ? uf::pack::Format::NATIVE : uf::pack::Format::JSON ) ) done.insert( file );
		}
		if ( mapWrites ) mapWritten = write( ::mapper.file, uf::stl::vector<uint8_t>( map ), uf::pack::Format::JSON );
		if ( !packed.empty() ) {
			if ( !uf::pack::update( pack, packed ) ) said.emplace_back( FMT_FORMAT( "{} could not be written", pack ) );
			else {
				for ( auto& [ file, put ] : packed ) said.emplace_back( FMT_FORMAT( "wrote {} into {}", file, pack ) );
				done.insert( inPacked.begin(), inPacked.end() );
				mapWritten = mapWritten || ( mapWrites && !::inPack( ::mapper.file ).empty() );
			}
		}
		if ( mapWritten ) { ::mapper.saved = std::move( map ); ::mapper.unsaved = false; uf::geom::hold( ::mapper.file, NULL ); } // (its file is what it is now)
		for ( const auto* change : unmapped ) {
			if ( !uf::vfs::remove( change->mapped.file ) ) { said.emplace_back( FMT_FORMAT( "{} could not be taken off", change->mapped.file ) ); continue; }
			said.emplace_back( FMT_FORMAT( "took off {}", change->mapped.file ) );
			if ( change->mapped.file == ::mapper.file ) { ::mapper.saved = change->mapped.after; ::mapper.unsaved = ::bytesOf( ::mapper.geom ) != ::mapper.saved; } // (what its add writes again, done again)
		}
		// (what a file written says is saved; what it was read as is read again as it is now, written within the second it was read in too)
		for ( const auto& [ file, w ] : files ) {
			if ( !done.count( file ) ) continue;
			saved.insert( saved.end(), w.keys.begin(), w.keys.end() );
			for ( const auto& id : w.added ) ::added.erase( id );
			for ( const auto& id : w.removed ) ::removed.erase( id );
			if ( w.changed ) uf::description::forget( file );
		}
		for ( const auto& id : dropped ) ::removed.erase( id );
		for ( const auto& key : saved ) ::edits.erase( key );
		uf::stl::string out;
		for ( auto& line : said ) out += ( out.empty() ? "" : "\n" ) + line;
		return out.empty() ? "nothing to save" : out;
	}
	// the editor's panels (uf::gui): a bar along the top, the scene's entities at the left, the selection at the right, over the world (which has the mouse where they are not)
	// a panel by its name (remembered: the scene's tree can be thousands of them to look through)
	uf::stl::unordered_map<uf::stl::string, uint32_t> named;
	template<typename T = uf::gui::Panel> T* widget( const char* name ) {
		if ( !::gui || !::gui->panel ) return NULL;
		if ( auto it = ::named.find( name ); it != ::named.end() ) if ( auto* p = uf::gui::find( it->second ); p && p->name == name ) return (T*) p;
		auto* p = ::gui->panel->find( name );
		if ( p ) ::named[name] = p->id;
		return (T*) p;
	}
	ext::json::Value parsed( const uf::stl::string& text ) { ext::json::Value j; ext::json::decode( j, text ); return j; }
	uf::gui::Panel* made( uf::gui::Panel& into, const uf::stl::string& definition ) { return into.add( uf::gui::make( ::parsed( definition ) ) ); }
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
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "World", "dock": "left", "width": "45%" }, { "kind": "dropdown", "name": "stream.world", "items": [ "auto", "on", "off" ], "dock": "fill", "tooltip": "Region streaming; auto = on for Dreamcast, GL" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Policy", "dock": "left", "width": "45%" }, { "kind": "dropdown", "name": "stream.policy", "items": [ "auto", "distance", "path", "view", "pvs" ], "dock": "fill", "tooltip": "Kept around the viewer; auto = pvs, else portals, else distance" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Reach", "dock": "left", "width": "45%" }, { "kind": "number", "name": "stream.load", "speed": 1, "min": -1, "max": 1000, "dock": "fill", "tooltip": "Metres or portals; -1 = policy's" } ] },
					{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 10 ], "children": [ { "kind": "label", "text": "Entities", "dock": "left", "width": "45%" }, { "kind": "checkbox", "name": "stream.despawn", "dock": "left", "tooltip": "Despawn far ones, respawn when near" } ] },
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
	] })layout"; // (a delimiter of its own: text in it ends in `)"`)

	// the scene's entities by parent (from the graph's snapshot: what is ticked and drawn), or those of a name; made again when they change, what was open kept open
	struct { size_t signature = 0, chosen = 0, reveal = 0; uf::stl::string filter; bool made = false; } listed;
	uf::stl::unordered_set<size_t> opened;
	uf::gui::Node* nodeOf( uf::gui::Panel& p, size_t uid ) {
		for ( auto* c : p.children ) if ( c->kind == "node" ) {
			auto* n = (uf::gui::Node*) c;
			if ( n->value.as<size_t>( 0 ) == uid ) return n;
			if ( auto* found = ::nodeOf( *n, uid ) ) return found;
		}
		return NULL;
	}
	void syncOutline() {
		auto* entities = ::widget<uf::gui::Tree>( "entities" );
		auto* found = ::widget<uf::gui::List>( "found" );
		auto* filter = ::widget<uf::gui::Entry>( "filter" );
		if ( !entities || !found || !filter ) return;
		auto& scene = uf::scene::getCurrentScene();
		auto graph = scene.getGraph();
		size_t signature = graph.size();
		for ( auto* e : graph ) { ::mix( signature, e->getUid() ); ::mix( signature, e->hasParent() ? e->getParent().getUid() : 0 ); ::mix( signature, std::hash<uf::stl::string>{}( e->getName() ) ); }
		const bool filtering = !filter->text.empty();
		entities->visible = !filtering;
		found->visible = filtering;
		if ( !::listed.made || signature != ::listed.signature || filter->text != ::listed.filter ) {
			::listed.made = true; ::listed.signature = signature; ::listed.filter = filter->text; ::listed.chosen = 0;
			if ( filtering ) {
				const auto needle = uf::string::lowercase( filter->text );
				ext::json::Value items;
				size_t count = 0;
				for ( auto* e : graph ) {
					if ( e == &scene || e == ::entity || uf::string::lowercase( e->getName() ).find( needle ) == uf::stl::string::npos ) continue;
					if ( ++count > 500 ) break; // (what is named so, in a list: enough to choose from)
					ext::json::Value item; item["text"] = e->getName(); item["value"] = e->getUid();
					items.emplace_back( item );
				}
				found->set( "items", items );
			} else {
				std::function<void( uf::gui::Panel& )> remember = [&]( uf::gui::Panel& p ) {
					for ( auto* c : p.children ) if ( c->kind == "node" ) { auto* n = (uf::gui::Node*) c; const size_t uid = n->value.as<size_t>( 0 ); if ( n->open ) ::opened.insert( uid ); else ::opened.erase( uid ); remember( *n ); }
				};
				remember( *entities );
				uf::stl::unordered_map<const uf::Entity*, uf::stl::vector<uf::Entity*>> children;
				for ( auto* e : graph ) if ( e != &scene && e != ::entity ) children[e->hasParent() ? &e->getParent() : NULL].emplace_back( e );
				std::function<ext::json::Value( uf::Entity& )> item = [&]( uf::Entity& e ) {
					ext::json::Value j; j["text"] = e.getName(); j["value"] = e.getUid(); j["open"] = ::opened.count( e.getUid() ) > 0;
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
		// what is selected (in the world, or here) chosen in it: the way to it opened, and in sight once it is laid out
		auto* chosen = ::selection();
		const size_t uid = chosen ? chosen->getUid() : 0;
		if ( uid != ::listed.chosen ) {
			::listed.chosen = uid;
			if ( filtering ) {
				const auto rows = found->rows();
				int at = -1;
				for ( size_t i = 0; i < rows.size(); ++i ) if ( ( (uf::gui::Row*) rows[i] )->value.as<size_t>( 0 ) == uid ) at = (int) i;
				found->choose( at, false );
				::listed.reveal = uid;
			} else {
				auto* node = ::nodeOf( *entities, uid );
				for ( auto* p = node ? node->parent : NULL; p && p->kind == "node"; p = p->parent ) { ( (uf::gui::Node*) p )->open = true; p->arrange(); ::opened.insert( ( (uf::gui::Node*) p )->value.as<size_t>( 0 ) ); }
				entities->choose( node, false );
				::listed.reveal = node ? uid : 0;
			}
		} else if ( ::listed.reveal && ::listed.reveal == uid ) {
			if ( filtering ) { if ( found->chosen >= 0 ) found->reveal( found->chosen ); ::listed.reveal = 0; }
			else if ( auto* node = ::nodeOf( *entities, uid ); node && node->box.w > 0.0f ) {
				entities->reveal( node );
				entities->scrolledX = std::max( 0.0f, entities->scrolledX + node->box.x - entities->view.x - 24.0f ); // (its name in sight across)
				::listed.reveal = 0;
			}
		}
	}

	// the selection: its name, file, transform, its behaviors' properties (a section a table) and what else its metadata says, to change
	// a field and where it is in its metadata (`declared`: how many of the path's keys are a property's, 0: in its JSON); a property's row: its name and its reset
	// (`inherited`: what a reset gives it, as its codec packs it, where its layers say it: inheritedOf; else at its table's default)
	struct Bound { uint32_t id = 0; uf::stl::vector<uf::stl::string> path; size_t declared = 0; uint32_t label = 0, reset = 0; bool inherits = false; uf::stl::vector<uint8_t> inherited; };
	uf::stl::vector<Bound> bound;
	struct { size_t uid = 0, shape = 0; bool transform = false; } inspected;
	uf::stl::unordered_set<uf::stl::string> openPaths; // its metadata's sections that are open
	uf::stl::unordered_set<uf::stl::string> closedTables; // its tables' sections that are closed (open until they are)
	pod::Vector3f degrees = {}; // held while they are dragged (going back from the rotation jumps about at a right angle)
	// a value's kind, an object's keys and an array's length, all the way down (what its rows are made from); what `declared` names left out
	size_t shapeOf( const ext::json::Value& value, bool top = true, const uf::stl::unordered_set<uf::stl::string>* declared = NULL, const uf::stl::string& at = "" ) {
		size_t seed = ext::json::isObject( value ) ? 1 : ext::json::isArray( value ) ? 2 : value.is<bool>() ? 3 : value.is<int64_t>( true ) ? 4 : value.is<double>( true ) ? 5 : value.is<uf::stl::string>() ? 6 : 7;
		if ( ext::json::isObject( value ) ) ext::json::forEach( value, [&]( const uf::stl::string& key, const ext::json::Value& member ) {
			if ( top && key == "system" ) return;
			const auto here = declared ? ( at.empty() ? key : at + "." + key ) : uf::stl::string();
			if ( declared && declared->count( here ) ) return;
			::mix( seed, std::hash<uf::stl::string>{}( key ) ); ::mix( seed, ::shapeOf( member, false, declared, here ) );
		} );
		else if ( ext::json::isArray( value ) ) { ::mix( seed, value.size() ); for ( size_t i = 0; i < std::min<size_t>( value.size(), 64 ); ++i ) ::mix( seed, ::shapeOf( value[i], false ) ); }
		return seed;
	}
	// what its inspector is made from: its tables (their lists' and objects' members too), and what of its metadata they do not declare
	size_t inspectedShape( uf::Object& entity ) {
		size_t seed = 0;
		uf::stl::unordered_set<uf::stl::string> declared;
		for ( const auto& b : uf::property::of( entity ) ) {
			::mix( seed, (size_t) b.binding->table );
			for ( const auto& property : b.binding->table->properties ) {
				declared.insert( property.name );
				if ( property.codec->kind == uf::property::Kind::LIST || property.codec->kind == uf::property::Kind::OTHER ) ::mix( seed, ::shapeOf( uf::property::get( *b.binding->table, b.object, property.name ), false ) );
			}
		}
		if ( entity.hasComponent<uf::io::Links>() ) ::mix( seed, uf::io::incoming( entity ).size() ); // (what links to it, listed)
		return seed;
	}
	// what was written to its transform: an edit begun (or gone on with), and made
	void transformed( uf::Object& entity, const pod::Transform<>& before ) {
		const auto& transform = entity.getComponent<pod::Transform<>>();
		if ( before.position == transform.position && before.scale == transform.scale && before.orientation == transform.orientation ) return;
		const auto key = ::keyOf( entity );
		if ( !::open || ::pending.key != key ) { auto was = ::stateOf( entity ); was.transform = before; ::begin( entity, &was ); }
		::moving();
		const bool first = !::edits.count( key );
		auto& made = ::edited( key, &entity );
		if ( first ) made.transform = before;
		made.moved = true;
		::describeTransform( entity, key, made );
	}
	// what was written to its metadata at a path, in an edit begun (or gone on with): a property of one of its behaviors, or a member of one, set on what holds it
	void rewritten( uf::Object& entity, const uf::stl::vector<uf::stl::string>& where, const ext::json::Value& value ) {
		const auto key = ::keyOf( entity );
		const bool starting = !::open || ::pending.key != key;
		if ( const auto [ name, depth ] = ::declaredOf( entity, where ); depth ) {
			if ( starting ) ::begin( entity );
			::setDeclared( entity, name, depth, where, value );
		}
	}
	uf::stl::string joined( const uf::stl::vector<uf::stl::string>& path ) { uf::stl::string out; for ( const auto& k : path ) out += "/" + k; return out; }
	// a value's widget, beside its key: a box to check, a number, a line of text, numbers side by side, a colour (`declared`: as Bound's)
	void field( uf::gui::Panel& into, const uf::stl::string& key, const ext::json::Value& value, const uf::stl::vector<uf::stl::string>& path, size_t declared = 0 ) {
		auto* row = ::made( into, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
		auto* label = ::made( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
		label->set( "text", ::parsed( "\"\"" ) ); ( (uf::gui::Label*) label )->text = key;
		uf::gui::Panel* widget = NULL;
		const auto lower = uf::string::lowercase( key );
		const bool colour = lower.find( "color" ) != uf::stl::string::npos || lower.find( "colour" ) != uf::stl::string::npos;
		bool numbers = ext::json::isArray( value ) && 2 <= value.size() && value.size() <= 4;
		if ( numbers ) ext::json::forEach( value, [&]( const ext::json::Value& member ) { numbers = numbers && member.is<double>( true ); } );
		if ( value.is<bool>() ) widget = ::made( *row, R"({ "kind": "checkbox", "dock": "left" })" );
		else if ( value.is<int64_t>( true ) ) widget = ::made( *row, R"({ "kind": "number", "integer": true, "speed": 0.25, "dock": "fill" })" );
		else if ( value.is<double>( true ) ) { widget = ::made( *row, R"({ "kind": "number", "dock": "fill" })" ); ( (uf::gui::Number*) widget )->speed = std::max( 0.001f, std::fabs( value.as<float>( 0.0f ) ) * 0.01f ); }
		else if ( value.is<uf::stl::string>() ) widget = ::made( *row, R"({ "kind": "entry", "dock": "fill" })" );
		else if ( numbers && colour ) { widget = ::made( *row, R"({ "kind": "colour", "hdr": true, "dock": "fill" })" ); widget->set( "alpha", ::parsed( value.size() == 4 ? "true" : "false" ) ); row->size.y = 0.0f; row->fit = true; } // (as tall as it is: its components go under its swatch when narrow)
		else if ( numbers ) widget = ::made( *row, R"({ "kind": "vector", "speed": 0.01, "dock": "fill" })" );
		else { into.remove( row ); return; }
		widget->set( value.is<bool>() ? "checked" : value.is<uf::stl::string>() ? "text" : "value", value );
		widget->on( "change", [path]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( auto* entity = ::selection() ) ::rewritten( *entity, path, e.value ); } );
		::bound.push_back( { widget->id, path, declared } );
	}
	// the metadata's members: objects and arrays as sections (closed, until opened), the rest as fields; what `declared` names is left out (its table's row has it),
	// and a section that leaves empty (`depth`: the keys of the path that are a property's, whose members these are)
	void members( uf::gui::Panel& into, const ext::json::Value& value, uf::stl::vector<uf::stl::string>& path, const uf::stl::unordered_set<uf::stl::string>* declared = NULL, size_t depth = 0 ) {
		const auto one = [&]( const uf::stl::string& key, const ext::json::Value& member ) {
			path.emplace_back( key );
			if ( declared && declared->count( ::dotted( path ) ) ) { path.pop_back(); return; }
			const bool branch = ext::json::isObject( member ) || ( ext::json::isArray( member ) && !( 2 <= member.size() && member.size() <= 4 && member[0].is<double>( true ) ) );
			if ( branch ) {
				const auto at = ::joined( path );
				auto* section = (uf::gui::Section*) ::made( into, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ] })" );
				section->title = key + ( ext::json::isArray( member ) ? FMT_FORMAT( " [{}]", member.size() ) : uf::stl::string() );
				section->open = ::openPaths.count( at ) > 0;
				section->on( "change", [at]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
				::members( *section, member, path, declared, depth );
				if ( section->children.empty() && !member.empty() ) into.remove( section ); else section->arrange();
			} else if ( !ext::json::isNull( member ) ) ::field( into, key, member, path, depth ); // (null: what a behavior wrote nothing to)
			path.pop_back();
		};
		if ( ext::json::isObject( value ) ) ext::json::forEach( value, [&]( const uf::stl::string& key, const ext::json::Value& member ) { if ( path.empty() && key == "system" ) return; one( key, member ); } );
		else if ( ext::json::isArray( value ) ) {
			const size_t shown = std::min<size_t>( value.size(), 64 );
			for ( size_t i = 0; i < shown; ++i ) one( std::to_string( i ), value[i] );
			if ( shown < value.size() ) ::made( into, FMT_FORMAT( R"({{ "kind": "label", "dock": "top", "text": "{} more", "textColor": [ 0.55, 0.57, 0.62, 1 ] }})", value.size() - shown ) );
		}
	}
	// a widget shows a value (a dropdown by the item that is it, else its JSON as a hint)
	void display( uf::gui::Panel& p, const ext::json::Value& value ) {
		if ( p.kind == "checkbox" ) ( (uf::gui::Checkbox&) p ).checked = value.as<bool>( false );
		else if ( p.kind == "entry" ) ( (uf::gui::Entry&) p ).text = value.as<uf::stl::string>( "" );
		else if ( p.kind == "label" ) ( (uf::gui::Label&) p ).text = uf::editor::dump( value );
		else if ( p.kind == "dropdown" ) {
			auto& dropdown = (uf::gui::Dropdown&) p;
			int at = -1;
			for ( size_t i = 0; i < dropdown.items.size() && at < 0; ++i ) if ( dropdown.items[i] == value ) at = (int) i;
			dropdown.choose( at, false );
			dropdown.hint = at < 0 ? uf::editor::dump( value ) : uf::stl::string();
		}
		else p.set( "value", value );
	}
	// a property's name in its table's section: past the table's ("light.power" in "light": power)
	uf::stl::string labelOf( const uf::property::Table& table, const uf::property::Property& property ) {
		const auto prefix = table.name + ".";
		return property.name.size() > prefix.size() && property.name.compare( 0, prefix.size(), prefix ) == 0 ? property.name.substr( prefix.size() ) : property.name;
	}
	// numbers side by side: two to four (a null one not said: a body's gravity that is the world's)
	bool numbersOf( const ext::json::Value& value ) {
		if ( !ext::json::isArray( value ) || value.size() < 2 || value.size() > 4 ) return false;
		bool numbers = true;
		ext::json::forEach( value, [&]( const ext::json::Value& member ) { numbers = numbers && ( member.is<double>( true ) || ext::json::isNull( member ) ); } );
		return numbers;
	}
	// what a property may be, to choose from: its values, a named one's names (the first of each number's: a sun is a directional light)
	ext::json::Value choicesOf( const uf::property::Property& property ) {
		if ( property.names.empty() ) return property.values;
		ext::json::Value items;
		uf::stl::vector<int64_t> seen;
		for ( const auto& n : property.names ) if ( std::find( seen.begin(), seen.end(), n.value ) == seen.end() ) { seen.emplace_back( n.value ); items.emplace_back( uf::stl::string( n.name ) ); }
		return items;
	}
	// its description by the mouse, its parts' too (a vector's numbers)
	void tipped( uf::gui::Panel& p, const uf::stl::string& tip ) { p.tooltip = tip; for ( auto* c : p.children ) ::tipped( *c, tip ); }
	// what a row is of: an entity by its uid, else the selection
	uf::Object* ownerOf( size_t uid ) { return uid ? ::byUid( uid ) : ::selection(); }
	// a vector not said (a script's with no default: null) shown as its numbers at 0, to be said
	ext::json::Value shownOf( const uf::property::Property& property, const ext::json::Value& value ) {
		const char* type = property.codec->type;
		if ( property.codec->kind != uf::property::Kind::VECTOR || !ext::json::isNull( value ) || std::strncmp( type, "vec", 3 ) || type[3] < '2' || type[3] > '4' ) return value;
		ext::json::Value zeros = ext::json::array();
		for ( int i = 0; i < type[3] - '0'; ++i ) zeros.emplace_back( 0.0 );
		return zeros;
	}
	// a property's control in its row, as what it is and may be: a choice of its values, a box to check, a number (a slider between two), a line of text, a colour,
	// numbers side by side, else what it is (not to change here); `event`: what it is changed by
	uf::gui::Panel* controlOf( uf::gui::Panel& row, const uf::property::Property& property, const ext::json::Value& value, const char*& event ) {
		using Kind = uf::property::Kind;
		const auto kind = property.codec->kind;
		const bool described = kind == Kind::LIST || kind == Kind::OTHER;
		const bool numbers = ::numbersOf( value );
		const auto lower = uf::string::lowercase( property.name );
		const bool colour = numbers && value.size() >= 3 && ( lower.find( "color" ) != uf::stl::string::npos || lower.find( "colour" ) != uf::stl::string::npos );
		const auto& values = property.values;
		const bool integer = kind == Kind::INT || kind == Kind::UINT || ( described && value.is<int64_t>( true ) );
		uf::gui::Panel* widget = NULL;
		event = "change";
		if ( ext::json::isArray( values ) ) {
			widget = ::made( row, R"({ "kind": "dropdown", "dock": "fill" })" );
			widget->set( "items", ::choicesOf( property ) );
		} else if ( kind == Kind::BOOL || ( described && value.is<bool>() ) ) widget = ::made( row, R"({ "kind": "checkbox", "dock": "left" })" );
		else if ( kind == Kind::INT || kind == Kind::UINT || kind == Kind::FLOAT || ( described && value.is<double>( true ) ) ) {
			const bool least = ext::json::isObject( values ) && values.contains( "min" ), most = ext::json::isObject( values ) && values.contains( "max" );
			const double low = least ? values["min"].as<double>( 0.0 ) : kind == Kind::UINT ? 0.0 : -DBL_MAX, high = most ? values["max"].as<double>( 0.0 ) : DBL_MAX;
			if ( least && most ) {
				// (between two: a slider, to as many places as its span needs)
				widget = ::made( row, R"({ "kind": "slider", "dock": "fill" })" );
				auto* slider = (uf::gui::Slider*) widget;
				slider->min = (float) low; slider->max = (float) high;
				slider->decimals = integer ? 0 : high - low <= 2.0 ? 3 : high - low <= 20.0 ? 2 : 1;
			} else {
				widget = ::made( row, R"({ "kind": "number", "dock": "fill" })" );
				auto* number = (uf::gui::Number*) widget;
				number->integer = integer;
				number->speed = integer ? 0.25f : std::max( 0.01f, std::fabs( value.as<float>( 0.0f ) ) * 0.01f );
				if ( least || most || kind == Kind::UINT ) { number->min = low; number->max = high; }
			}
		}
		else if ( kind == Kind::STRING || ( described && value.is<uf::stl::string>() ) ) { widget = ::made( row, R"({ "kind": "entry", "dock": "fill" })" ); event = "submit"; }
		else if ( numbers && colour ) { widget = ::made( row, R"({ "kind": "colour", "hdr": true, "dock": "fill" })" ); widget->set( "alpha", ::parsed( value.size() == 4 ? "true" : "false" ) ); row.size.y = 0.0f; row.fit = true; } // (as tall as it is)
		else if ( numbers ) widget = ::made( row, R"({ "kind": "vector", "speed": 0.01, "dock": "fill" })" );
		else widget = ::made( row, R"({ "kind": "label", "dock": "fill", "clip": true })" ); // (what it is, not to change here)
		return widget;
	}
	// a property's row (uf::property): its name (dim at its default, its description by the mouse, Reset to default in its menu) with a reset beside it when it is
	// not its default, and what it is set with: a box to check, a number (a slider between two), a choice of its values, a line of text (Enter sets it), numbers side by
	// side, a colour. A list or an object (but numbers side by side) is a section of its members, as the metadata's are. Each set as the metadata's fields are (rewritten)
	// (`owner`: whose it is, by its uid, else the selection's; `rows`: where it is kept to be shown as it is, by syncRows; `read`: its table under what is written
	// of it, read already)
	void propertyRow( uf::gui::Panel& into, const uf::property::Table& table, const void* object, const uf::property::Property& property, size_t owner = 0, uf::stl::vector<Bound>* rows = &::bound, const Under* read = NULL ) {
		using Kind = uf::property::Kind;
		const auto value = ::shownOf( property, uf::property::get( table, object, property.name ) );
		const auto label = ::labelOf( table, property );
		const auto tip = FMT_FORMAT( "{}{}{}: {}", property.description, property.description.empty() ? "" : " - ", property.name, property.codec->type );
		const auto path = property.path;
		uf::stl::vector<uint8_t> inherited;
		ext::json::Value under;
		auto* holder = ::ownerOf( owner );
		const bool inherits = holder && ::inheritedOf( *holder, property.name, inherited, &under, read );
		if ( !inherits ) under = uf::property::fallback( table, property );
		const auto reset = [path, owner, name = property.name]{ if ( auto* e = ::ownerOf( owner ) ) ::resetTo( *e, path, name ); };
		const auto back = "Back to its default: " + uf::editor::dump( under );
		const auto kind = property.codec->kind;
		const bool described = kind == Kind::LIST || kind == Kind::OTHER; // (what it is set with is what it holds)
		const bool numbers = ::numbersOf( value );
		if ( described && !numbers && ( ext::json::isObject( value ) || ext::json::isArray( value ) || ext::json::isNull( value ) ) ) {
			auto* section = (uf::gui::Section*) ::made( into, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ], "menu": [ "Reset to default" ] })" );
			section->title = label + ( ext::json::isArray( value ) ? FMT_FORMAT( " [{}]", value.size() ) : uf::stl::string() );
			section->tooltip = tip;
			const auto at = ::joined( path );
			section->open = ::openPaths.count( at ) > 0;
			section->on( "change", [at]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
			section->on( "menu", [reset]( uf::gui::Panel&, const uf::gui::Event& ) { reset(); } );
			auto* line = ::made( *section, R"({ "dock": "top", "fit": true })" ); // (none tall when its reset is hidden)
			auto* button = ::made( *line, R"({ "kind": "button", "text": "Reset to default", "dock": "left", "margin": [ 0, 0, 0, 3 ] })" );
			button->name = "reset:" + property.name;
			button->tooltip = back;
			button->on( "click", [reset]( uf::gui::Panel&, const uf::gui::Event& ) { reset(); } );
			auto walk = path;
			::members( *section, value, walk, NULL, path.size() );
			section->arrange();
			rows->push_back( { 0, path, path.size(), section->id, button->id, inherits, inherited } );
			return;
		}
		auto* row = ::made( into, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "menu": [ "Reset to default" ] })" );
		row->tooltip = tip;
		row->on( "menu", [reset]( uf::gui::Panel&, const uf::gui::Event& ) { reset(); } );
		auto* column = ::made( *row, R"({ "dock": "left", "width": "38%" })" );
		auto* button = ::made( *column, R"({ "kind": "button", "text": "x", "dock": "right", "width": 22, "margin": [ 2, 3, 4, 3 ] })" );
		button->name = "reset:" + property.name;
		button->tooltip = back;
		button->on( "click", [reset]( uf::gui::Panel&, const uf::gui::Event& ) { reset(); } );
		auto* name = (uf::gui::Label*) ::made( *column, R"({ "kind": "label", "dock": "fill", "clip": true })" );
		name->text = label;
		const char* event = "change";
		auto* widget = ::controlOf( *row, property, value, event );
		widget->name = "property:" + property.name;
		::display( *widget, value );
		::tipped( *widget, tip );
		if ( widget->kind == "dropdown" ) widget->on( "change", [path, owner]( uf::gui::Panel& p, const uf::gui::Event& e ) {
			auto& items = ( (uf::gui::Dropdown&) p ).items;
			const int i = e.value.as<int>( -1 );
			if ( auto* entity = ::ownerOf( owner ); entity && i >= 0 && i < (int) items.size() ) ::rewritten( *entity, path, items[i] );
		} );
		else if ( widget->kind != "label" ) widget->on( event, [path, owner]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( auto* entity = ::ownerOf( owner ) ) ::rewritten( *entity, path, e.value ); } );
		rows->push_back( { widget->id, path, path.size(), name->id, button->id, inherits, inherited } );
	}
	// its I/O (uf::io): its name, its links (each a section: along what, to what, what it delivers, after how long, how often; one added, one taken out), and
	// what links to it (not changed here). What a link is along is one of its class's outputs, what it delivers one of its target's inputs, where they are
	// known (free text where they are not); each change a set of its links property, undone and saved as any
	ext::json::Value itemsOf( const uf::stl::vector<uf::stl::string>& names, const uf::stl::string& current ) {
		ext::json::Value items = ext::json::array();
		uf::stl::vector<uf::stl::string> seen;
		const auto put = [&]( const uf::stl::string& name ) { if ( std::find( seen.begin(), seen.end(), name ) == seen.end() ) { seen.emplace_back( name ); items.emplace_back( name ); } };
		if ( !current.empty() ) put( current );
		for ( const auto& name : names ) put( name );
		return items;
	}
	void ioSection( uf::gui::Panel& body, uf::Object& entity, const uf::property::Bound& b ) {
		const auto& table = *b.binding->table;
		const auto& links = *(const uf::io::Links*) b.object;
		const size_t owner = entity.getUid();
		auto* section = (uf::gui::Section*) ::made( body, R"({ "kind": "section", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ] })" );
		section->name = "properties:io";
		section->title = "I/O";
		section->open = !::closedTables.count( table.name );
		const auto key = table.name;
		section->on( "change", [key]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( e.value.as<bool>( true ) ) ::closedTables.erase( key ); else ::closedTables.insert( key ); } );
		::propertyRow( *section, table, b.object, *table.find( "io.name" ) );
		// a change of one of its links: of what its property is now, set whole
		const auto change = [owner]( const std::function<void( ext::json::Value& )>& edit ) {
			auto* e = ::ownerOf( owner );
			if ( !e ) return;
			auto said = uf::property::get( *e, "io.links" );
			if ( !ext::json::isArray( said ) ) said = ext::json::array();
			edit( said );
			::rewritten( *e, { "io", "links" }, said );
		};
		uf::stl::vector<uf::stl::string> outputs;
		for ( const auto& output : links.outputs ) outputs.emplace_back( output.name );
		for ( const auto& output : uf::io::engineOutputs() ) outputs.emplace_back( output.name );
		auto* state = uf::io::stateOf( entity );
		for ( size_t i = 0; i < links.links.size(); ++i ) {
			const auto& link = links.links[i];
			auto* one = (uf::gui::Section*) ::made( *section, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ] })" );
			one->title = FMT_FORMAT( "{} -> {}{}", link.relation, link.target, link.input.empty() ? uf::stl::string() : ":" + link.input );
			const auto at = FMT_FORMAT( "/io/links/{}", i );
			one->open = ::openPaths.count( at ) > 0;
			one->on( "change", [at]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
			// what its target takes: the inputs of what it names now, and every entity's
			uf::stl::vector<uf::stl::string> inputs;
			if ( state ) for ( auto* target : uf::io::targets( *state, link.target, &entity ) ) if ( target->hasComponent<uf::io::Links>() ) for ( const auto& input : target->getComponent<uf::io::Links>().inputs ) inputs.emplace_back( input.name );
			const bool knownInputs = !inputs.empty();
			for ( const auto& input : uf::io::engineInputs() ) inputs.emplace_back( input.name );
			// a field: its label, and a choice (`items`), a line of text, or a number; set into the link's JSON at `member` (under its data: `data`)
			const auto field = [&]( const char* label, const char* member, bool data, const ext::json::Value& value, const ext::json::Value* items, int number, const char* tip ) {
				auto* row = ::made( *one, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
				row->tooltip = tip;
				( (uf::gui::Label*) ::made( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" ) )->text = label;
				uf::gui::Panel* widget = NULL;
				const char* event = "change";
				if ( items ) { widget = ::made( *row, R"({ "kind": "dropdown", "dock": "fill" })" ); widget->set( "items", *items ); }
				else if ( number ) {
					widget = ::made( *row, R"({ "kind": "number", "dock": "fill" })" );
					auto* n = (uf::gui::Number*) widget;
					n->integer = number == 2; n->speed = number == 2 ? 0.25f : 0.05f; n->min = number == 2 ? -1.0 : 0.0; n->max = DBL_MAX;
				} else { widget = ::made( *row, R"({ "kind": "entry", "dock": "fill" })" ); event = "submit"; }
				widget->name = FMT_FORMAT( "io:{}:{}", i, member );
				::tipped( *widget, tip );
				::display( *widget, value );
				const uf::stl::string name = member;
				widget->on( event, [change, i, name, data]( uf::gui::Panel& p, const uf::gui::Event& e ) {
					ext::json::Value value = e.value;
					if ( p.kind == "dropdown" ) {
						const auto& items = ( (uf::gui::Dropdown&) p ).items;
						const int at = e.value.as<int>( -1 );
						if ( at < 0 || at >= (int) items.size() ) return;
						value = items[at];
					}
					change( [&]( ext::json::Value& said ) {
						if ( i >= said.size() ) return;
						auto& at = said[i];
						if ( data ) at["data"][name] = value; else at[name] = value;
					} );
				} );
				uf::stl::vector<uf::stl::string> path = { "io", "links", std::to_string( i ) };
				if ( data ) path.emplace_back( "data" );
				path.emplace_back( member );
				::bound.push_back( { widget->id, path, 2 } );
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
			auto* remove = ::made( *one, R"({ "kind": "button", "text": "Remove", "dock": "top", "margin": [ 0, 0, 0, 3 ] })" );
			remove->on( "click", [change, i]( uf::gui::Panel&, const uf::gui::Event& ) { change( [&]( ext::json::Value& said ) { if ( i < said.size() ) ( (ext::json::base_value&) said ).erase( i ); } ); } );
			one->arrange();
		}
		auto* add = ::made( *section, R"({ "kind": "button", "text": "Add link", "dock": "top", "margin": [ 0, 0, 0, 3 ] })" );
		const auto first = links.outputs.empty() ? uf::stl::string( "OnTrigger" ) : links.outputs.front().name;
		const size_t count = links.links.size();
		add->on( "click", [change, first, count]( uf::gui::Panel&, const uf::gui::Event& ) {
			::openPaths.insert( FMT_FORMAT( "/io/links/{}", count ) );
			change( [&]( ext::json::Value& said ) { ext::json::Value made; made["relation"] = first; made["target"] = ""; said.emplace_back( made ); } );
		} );
		// what links to it (its links' own: to be changed there)
		const auto from = uf::io::incoming( entity );
		auto* linked = (uf::gui::Section*) ::made( *section, R"({ "kind": "section", "padding": [ 12, 3, 0, 3 ], "margin": [ 0, 0, 0, 3 ] })" );
		linked->title = FMT_FORMAT( "Linked from [{}]", from.size() );
		linked->open = ::openPaths.count( "/io/incoming" ) > 0;
		linked->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( "/io/incoming" ); else ::openPaths.erase( "/io/incoming" ); } );
		for ( const auto& in : from ) {
			auto* line = (uf::gui::Label*) ::made( *linked, R"({ "kind": "label", "dock": "top", "clip": true, "margin": [ 0, 0, 0, 2 ] })" );
			const auto who = in.source ? ( in.source->hasComponent<uf::io::Links>() && !in.source->getComponent<uf::io::Links>().name.empty() ? in.source->getComponent<uf::io::Links>().name : in.source->getName() ) : in.from + " (not here)";
			line->text = FMT_FORMAT( "{}: {}{}{}", who, in.link->relation, in.link->input.empty() ? uf::stl::string() : " -> " + in.link->input, in.link->parameter.empty() ? uf::stl::string() : " (" + in.link->parameter + ")" );
			line->tooltip = FMT_FORMAT( "{} names it {}", in.from.empty() ? who : in.from, in.link->target );
		}
		linked->arrange();
		section->arrange();
	}
	void buildInspector( uf::Object& entity ) {
		auto* body = ::widget( "chosen" );
		if ( !body ) return;
		body->clear();
		body->scrolled = 0.0f;
		::bound.clear();
		auto* name = ::made( *body, R"({ "kind": "label", "name": "name", "dock": "top" })" );
		( (uf::gui::Label*) name )->text = entity.getName();
		const uf::stl::string file = entity.hasComponent<uf::ObjectBehavior::Metadata>() ? entity.getComponent<uf::ObjectBehavior::Metadata>().system.filename : "";
		auto* about = ::made( *body, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ] })" );
		( (uf::gui::Label*) about )->text = FMT_FORMAT( "uid {}\n{}", entity.getUid(), file.empty() ? uf::stl::string( "(no file of its own)" ) : file );
		auto* buttons = ::made( *body, R"({ "dock": "top", "height": 32, "margin": [ 0, 4, 0, 8 ], "children": [
			{ "kind": "button", "name": "revert", "text": "Revert", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "Undo its changes" },
			{ "kind": "button", "name": "duplicate", "text": "Duplicate", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "Ctrl+D" },
			{ "kind": "button", "name": "delete", "text": "Delete", "dock": "left", "tooltip": "Delete" }
		] })" );
		buttons->find( "revert" )->on( "click", []( uf::gui::Panel&, const uf::gui::Event& ) { if ( auto* e = ::selection() ) ::reverted( *e ); } );
		buttons->find( "duplicate" )->on( "click", []( uf::gui::Panel&, const uf::gui::Event& ) { if ( auto* e = ::selection() ) ::saveStatus = ::duplicate( *e ); } );
		buttons->find( "delete" )->on( "click", []( uf::gui::Panel&, const uf::gui::Event& ) { if ( auto* e = ::selection() ) ::saveStatus = ::discard( *e ); } );
		if ( entity.hasComponent<pod::Transform<>>() ) {
			auto* section = ::made( *body, R"({ "kind": "section", "name": "transform", "title": "Transform", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ], "children": [
				{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Position", "dock": "left", "width": "28%" }, { "kind": "vector", "name": "transform.position", "speed": 0.01, "decimals": 3, "dock": "fill" } ] },
				{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Rotation", "dock": "left", "width": "28%" }, { "kind": "vector", "name": "transform.rotation", "speed": 0.25, "decimals": 2, "dock": "fill" } ] },
				{ "dock": "top", "height": 30, "children": [ { "kind": "label", "text": "Scale", "dock": "left", "width": "28%" }, { "kind": "vector", "name": "transform.scale", "speed": 0.01, "decimals": 3, "dock": "fill" } ] }
			] })" );
			const auto apply = []( const char* which, const ext::json::Value& v ) {
				auto* e = ::selection();
				if ( !e || !e->hasComponent<pod::Transform<>>() || !v.is_array() || v.size() < 3 ) return;
				auto& transform = e->getComponent<pod::Transform<>>();
				const auto before = transform;
				const pod::Vector3f to = uf::vector::decode( v, pod::Vector3f{} );
				if ( !std::strcmp( which, "position" ) ) transform.position = to;
				else if ( !std::strcmp( which, "scale" ) ) transform.scale = to;
				else { ::degrees = to; transform.orientation = uf::editor::orientationOf( to * ( PI / 180.0f ) ); }
				::transformed( *e, before );
			};
			for ( const char* which : { "position", "rotation", "scale" } ) section->find( FMT_FORMAT( "transform.{}", which ) )->on( "change", [apply, which]( uf::gui::Panel&, const uf::gui::Event& e ) { apply( which, e.value ); } );
		}
		// its behaviors' properties (uf::property): a section a table, its own behaviors' first, then the object's (every entity's)
		auto tables = uf::property::of( entity );
		std::stable_partition( tables.begin(), tables.end(), []( const uf::property::Bound& b ) { return b.binding->table != &uf::ObjectBehavior::Metadata::properties(); } );
		uf::stl::unordered_set<uf::stl::string> declared;
		for ( const auto& b : tables ) {
			const auto& table = *b.binding->table;
			if ( &table == &uf::io::Links::properties() ) { for ( const auto& property : table.properties ) declared.insert( property.name ); ::ioSection( *body, entity, b ); continue; }
			auto* section = (uf::gui::Section*) ::made( *body, R"({ "kind": "section", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ] })" );
			section->name = "properties:" + table.name;
			section->title = table.name;
			section->open = !::closedTables.count( table.name );
			const auto key = table.name;
			section->on( "change", [key]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( e.value.as<bool>( true ) ) ::closedTables.erase( key ); else ::closedTables.insert( key ); } );
			const Under read( entity, table );
			for ( const auto& property : table.properties ) { declared.insert( property.name ); ::propertyRow( *section, table, b.object, property, 0, &::bound, &read ); }
			section->arrange();
		}
	}
	// a field let go of: what is shown is what it is (a field held or typed into keeps what it has)
	bool editing( const uf::gui::Panel* p ) {
		if ( !p ) return false;
		if ( p->kind == "number" ) return ( (const uf::gui::Number*) p )->held || ( (const uf::gui::Number*) p )->typing();
		if ( p->kind == "entry" ) return ( (const uf::gui::Entry*) p )->typing();
		if ( p->kind == "slider" ) return ( (const uf::gui::Slider*) p )->sliding;
		if ( p->kind == "dropdown" ) return ( (const uf::gui::Dropdown*) p )->popup != NULL;
		for ( auto* c : p->children ) if ( ::editing( c ) ) return true;
		return p->kind == "colour" && ( (const uf::gui::Colour*) p )->popup && uf::gui::active();
	}
	void syncRows( uf::Object& entity, const uf::stl::vector<Bound>& rows );
	void syncInspector() {
		auto* nothing = ::widget( "nothing" );
		auto* body = ::widget( "chosen" );
		if ( !nothing || !body ) return;
		auto* chosen = ::selection();
		nothing->visible = !chosen;
		body->visible = chosen != NULL;
		if ( !chosen ) { if ( ::inspected.uid ) { body->clear(); ::bound.clear(); ::inspected.uid = 0; } return; }
		auto& entity = *chosen;
		const bool hasTransform = entity.hasComponent<pod::Transform<>>();
		const size_t shape = ::inspectedShape( entity );
		if ( ::inspected.uid != entity.getUid() || ::inspected.shape != shape || ::inspected.transform != hasTransform ) {
			if ( !uf::gui::active() || ::inspected.uid != entity.getUid() ) {
				const bool again = ::inspected.uid == entity.getUid();
				const float scrolled = body->scrolled;
				::inspected = { entity.getUid(), shape, hasTransform };
				::buildInspector( entity );
				if ( again ) body->scrolled = scrolled; // (made again for what changed of it: where it was scrolled to kept)
			}
		}
		if ( auto* revert = ::widget( "revert" ) ) revert->enabled = ::edits.count( ::keyOf( entity ) ) > 0;
		if ( hasTransform ) {
			const auto& transform = entity.getComponent<pod::Transform<>>();
			const auto vec = []( const pod::Vector3f& v ) { ext::json::Value j; j.emplace_back( v.x ); j.emplace_back( v.y ); j.emplace_back( v.z ); return j; };
			if ( auto* p = ::widget( "transform.position" ) ) p->set( "value", vec( transform.position ) );
			if ( auto* p = ::widget( "transform.scale" ) ) p->set( "value", vec( transform.scale ) );
			if ( auto* p = ::widget( "transform.rotation" ) ) {
				if ( !::editing( p ) ) ::degrees = uf::editor::eulerOf( transform.orientation ) * ( 180.0f / PI );
				p->set( "value", vec( ::degrees ) );
			}
		}
		::syncRows( entity, ::bound );
		// a field let go is the end of what was done
		if ( ::open && !uf::gui::active() && ::gizmo.active == uf::gizmo::NONE ) ::commit();
	}
	// its fields as what holds them has them (a property's, a member of one's) or its metadata says; a property's name dim at its default, its reset shown when it is not
	void syncRows( uf::Object& entity, const uf::stl::vector<Bound>& rows ) {
		uf::stl::vector<uint8_t> is;
		for ( const auto& b : rows ) {
			if ( b.label || b.reset ) {
				// (at what a reset gives it)
				const auto name = ::dotted( b.path );
				const auto found = uf::property::find( entity, name );
				const bool fallen = found.binding && ( b.inherits ? uf::property::pack( entity, name, is ) && is == b.inherited : uf::property::isDefault( *found.binding->table, found.object, *found.property ) );
				if ( auto* p = b.label ? uf::gui::find( b.label ) : NULL ) {
					if ( p->kind == "section" ) p->color = fallen ? pod::Vector4f{ 0.65f, 0.66f, 0.7f, 1.0f } : pod::Vector4f{ 1, 1, 1, 1 }; // (its title as dim as a name)
					else ( (uf::gui::Label*) p )->style.color = fallen ? uf::gui::skinOf( *p ).dim : pod::Vector4f{};
				}
				if ( auto* p = b.reset ? uf::gui::find( b.reset ) : NULL ) p->visible = !fallen;
			}
			auto* p = b.id ? uf::gui::find( b.id ) : NULL;
			if ( !p || ::editing( p ) ) continue;
			ext::json::Value value;
			if ( b.declared ) {
				const auto name = ::dotted( { b.path.begin(), b.path.begin() + b.declared } );
				value = uf::property::get( entity, name );
				if ( ext::json::isNull( value ) ) if ( const auto found = uf::property::find( entity, name ); found.property ) value = ::shownOf( *found.property, value );
				if ( b.declared < b.path.size() ) {
					const auto* at = ::memberAt( value, { b.path.begin() + b.declared, b.path.end() } );
					if ( !at ) continue;
					const ext::json::Value member = *at;
					value = member;
				}
			} else {
				continue; // (what no table declares is nothing it has)
			}
			::display( *p, value );
		}
	}

	void syncBar() {
		auto& paused = uf::physics::time::paused;
		const auto text = []( const char* name, const uf::stl::string& to ) { if ( auto* p = ::widget<uf::gui::Label>( name ) ) p->text = to; };
		text( "scene", ::mapper.on ? ::sceneName() + "  (Mapping)" : ::sceneName() );
		text( "play", paused ? "Play" : "Pause" );
		text( "clock", FMT_FORMAT( "{}  {:.2f} s", paused ? "paused" : "running", uf::physics::time::current ) );
		const size_t unsaved = ::toSave();
		text( "save", !unsaved ? uf::stl::string( "Save" ) : FMT_FORMAT( "Save ({})", unsaved ) );
		const auto first = ::saveStatus.substr( 0, ::saveStatus.find( '\n' ) );
		text( "saved", first + ( first.size() < ::saveStatus.size() ? " (...)" : "" ) );
		if ( auto* p = ::widget( "saved" ) ) p->tooltip = ::saveStatus;
		text( "space", ::gizmo.space == uf::gizmo::Space::WORLD ? "World" : "Local" );
		text( "look", FMT_FORMAT( "Selection: {}", ::nameOf( ::look ) ) );
		const auto enable = []( const char* name, bool on ) { if ( auto* p = ::widget( name ) ) p->enabled = on; };
		enable( "step", paused );
		enable( "save", unsaved > 0 );
		enable( "undo", !::undos.empty() || ::open );
		enable( "redo", !::redos.empty() );
		// the handles' mode that is on, lit
		const std::pair<const char*, uf::gizmo::Mode> modes[] = { { "move", uf::gizmo::Mode::MOVE }, { "rotate", uf::gizmo::Mode::TURN }, { "scale", uf::gizmo::Mode::SIZE } };
		for ( const auto& [ name, mode ] : modes ) if ( auto* p = ::widget( name ) ) p->ground = ::gizmo.mode == mode ? uf::gui::skin().press : pod::Vector4f{};
		// (the panels' most: half the window)
		const float half = uf::gui::screen().x * 0.5f;
		if ( auto* p = ::widget( "outline" ) ) p->limits.y = half;
		if ( auto* p = ::widget( "inspector" ) ) p->limits.y = half;
	}

	// engine.editor.add's names, in a popup under a box: the one picked added at the pivot
	void addMenu( uf::gui::Panel& owner, const pod::Vector4f& under ) {
		const auto list = ::editorSettings.add;
		ext::json::Value items;
		if ( ext::json::isArray( list ) ) ext::json::forEach( list, [&]( const ext::json::Value& item ) { items.emplace_back( item["name"].as<uf::stl::string>( "?" ) ); } );
		if ( items.empty() ) { ::saveStatus = "nothing to add: engine.editor.add lists none"; return; }
		uf::gui::popup( owner, items, under, -1, [list]( int i ) { if ( i >= 0 && i < (int) list.size() ) ::saveStatus = ::addTemplate( list[i] ); } );
	}
	// the Materials tab: what the selection is drawn with (a model's: all of its; a node's: its mesh's), each to change, as it is drawn now
	// a model's own material is saved as its graph's delta of it (`materials.<its index in the graph>`, which its graph puts over it as it is made); one
	// that is an asset of its own (apart: shared by any model that uses it) is written into its pack by its button, a delta of one model would be all of theirs
	struct MaterialField { const char* tag; const char* title; int kind; size_t offset; }; // kind: 0 a number, 1 a colour, 2 an emissive colour, 3 the alpha mode, 4 a mask's source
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
	// (a mask's source, as its dropdown lists them: by number, pod::Material::Mask)
	const char* const MASK_ITEMS = R"({ "kind": "dropdown", "dock": "fill", "items": [ "everywhere", "mask red", "mask green", "mask blue", "mask alpha", "albedo alpha", "normal alpha" ], "tooltip": "Everywhere, or by a mask, albedo or normal channel" })";
	struct { size_t uid = 0; size_t revision = 0; size_t asset = 0; } materialsShown;
	uf::stl::unordered_set<uf::stl::string> materialsUnsaved; // apart, changed and not written into their packs
	// a model's own material as it was before the tab changed it, by its key (and its model's uid): what its delta is put over again as the history
	// moves (an undo takes a delta back, what it was drawn with is put back with it)
	uf::stl::unordered_map<uf::stl::string, std::pair<size_t, pod::Material>> materialOriginals;
	// the entity whose graph it is (itself, or the model it is a node of), and the materials' keys
	uf::Object* materialsOf( uf::Object& entity, uf::stl::vector<uf::stl::string>& keys ) {
		keys.clear();
		if ( uf::graph::instanceOf( entity ) ) {
			for ( const auto& key : uf::graph::modelOf( entity ).materials ) if ( std::find( keys.begin(), keys.end(), key ) == keys.end() ) keys.emplace_back( key );
			return &entity;
		}
		uf::Object* owner = NULL;
		int32_t index = -1;
		if ( !::nodeOf( entity, owner, index ) || !owner ) return NULL;
		const auto& model = uf::graph::modelOf( *owner );
		const auto& node = model.nodes[index];
		if ( node.mesh < 0 || node.mesh >= (int32_t) model.primitives.size() ) return owner;
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *owner );
		auto it = resources.primitives.map.find( model.primitives[node.mesh] );
		if ( it == resources.primitives.map.end() ) return owner;
		for ( const auto& primitive : it->second ) {
			const auto id = primitive.instance.materialID;
			if ( id < 0 || id >= (int32_t) resources.materials.keys.size() ) continue;
			const auto& key = resources.materials.keys[id];
			if ( std::find( keys.begin(), keys.end(), key ) == keys.end() ) keys.emplace_back( key );
		}
		return owner;
	}
	// where a model's own material's delta is in its entity's metadata (its index in its graph's list), empty when it is not its graph's
	uf::stl::vector<uf::stl::string> materialPath( uf::Object& owner, const uf::stl::string& key ) {
		const auto& materials = uf::graph::modelOf( owner ).materials;
		const auto found = std::find( materials.begin(), materials.end(), key );
		if ( found == materials.end() ) return {};
		return { "metadata", "graph", "materials", FMT_FORMAT( "{}", found - materials.begin() ) };
	}
	void materialChanged( size_t ownerUid, const uf::stl::string& key, const MaterialField& field, const ext::json::Value& value ) {
		auto* owner = ::byUid( ownerUid );
		if ( !owner || !uf::graph::instanceOf( *owner ) ) return;
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *owner );
		auto it = resources.materials.map.find( key );
		if ( it == resources.materials.map.end() ) return;
		if ( key.find( "://" ) == uf::stl::string::npos && !::materialOriginals.count( key ) ) ::materialOriginals[key] = { ownerUid, it->second };
		auto* bytes = (uint8_t*) &it->second + field.offset;
		ext::json::Value saved = value;
		if ( field.kind == 0 ) *(float*) bytes = value.as<float>( *(float*) bytes );
		else if ( field.kind == 3 ) { *(int32_t*) bytes = value.as<int32_t>( 0 ) - 1; saved = *(int32_t*) bytes; } // (the list's first is "default": -1)
		else if ( field.kind == 4 ) { *(int32_t*) bytes = std::clamp( value.as<int32_t>( 0 ), 0, 6 ); saved = uf::stl::string( uf::graph::maskName( *(int32_t*) bytes ) ); }
		else { auto& colour = *(pod::Vector4f*) bytes; colour = uf::vector::decode( value, colour ); }
		uf::graph::touch( uf::graph::ofHolder<uf::graph::Drawn>( *owner ) ); // (sent again with the next frame's)
		if ( key.find( "://" ) != uf::stl::string::npos ) { ::materialsUnsaved.insert( key ); return; }
		auto path = ::materialPath( *owner, key );
		if ( path.empty() ) return; // (drawn with, not its graph's: not saved)
		// one change for as long as it is being changed (a drag), as the inspector's fields are: made when it is let go (syncInspector)
		path.emplace_back( field.tag );
		if ( !::open || ::pending.key != ::keyOf( *owner ) ) ::begin( *owner, NULL );
		::assign( *owner, path, saved );
	}
	void reapplyMaterials() {
		for ( const auto& [ key, held ] : ::materialOriginals ) {
			auto* owner = ::byUid( held.first );
			if ( !owner || !uf::graph::instanceOf( *owner ) ) continue;
			auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *owner );
			auto it = resources.materials.map.find( key );
			if ( it == resources.materials.map.end() ) continue;
			pod::Material material = held.second;
			const auto path = ::materialPath( *owner, key );
			const auto said = path.empty() ? ext::json::Value() : ::get( *owner, path );
			const auto* delta = &said;
			if ( delta && ext::json::isObject( *delta ) ) for ( const auto& field : ::MATERIAL_FIELDS ) {
				if ( !delta->contains( field.tag ) ) continue;
				const auto& value = (*delta)[field.tag];
				auto* bytes = (uint8_t*) &material + field.offset;
				if ( field.kind == 0 ) *(float*) bytes = value.as<float>( *(float*) bytes );
				else if ( field.kind == 3 ) *(int32_t*) bytes = value.as<int32_t>( *(int32_t*) bytes );
				else *(pod::Vector4f*) bytes = uf::vector::decode( value, *(pod::Vector4f*) bytes );
			}
			if ( std::memcmp( &material, &it->second, sizeof(pod::Material) ) == 0 ) continue;
			it->second = material;
			uf::graph::touch( uf::graph::ofHolder<uf::graph::Drawn>( *owner ) );
		}
	}
	// the material editor's material of its own (the Materials tab's first section, `editor material`): a material asset (a pack or a folder), or a bare image to
	// make one of, as it is being made: its slots' images, its fields, how big its textures are in the world (pack.json `size`); written when it is said to be
	struct {
		uf::stl::string path; // (what it was read from: a bare image's material is written beside it, <stem>.pack)
		pod::Material material;
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>> slots; // (a slot's image: a file, or one in a pack)
		pod::Vector2f size = { 1, 1 };
		bool unsaved = false, image = false;
	} materialAsset;
	size_t materialAssetRevision = 0; // (what the Materials tab was made of: made again when it changes)
	bool isImageFile( const uf::stl::string& path ) {
		const auto extension = uf::string::lowercase( uf::io::extension( path, -1 ) );
		return extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga";
	}
	uf::stl::string materialAssetSaid() {
		const auto& a = ::materialAsset;
		if ( a.path.empty() ) return "no material open (editor material open <path>, or one chosen in the Assets tab's Materials)";
		const auto& m = a.material;
		uf::stl::string out = FMT_FORMAT( "{}{}{}: size {:.4g},{:.4g} m", a.path, a.image ? " (an image: written as a material beside it)" : "", a.unsaved ? " (unsaved)" : "", a.size.x, a.size.y );
		for ( const auto& [ slot, file ] : a.slots ) out += FMT_FORMAT( "\n  map.{} = {}", slot, file );
		out += FMT_FORMAT( "\n  base = {:.3g},{:.3g},{:.3g},{:.3g}, emissive = {:.3g},{:.3g},{:.3g}, fMetallic = {:.3g}, fRoughness = {:.3g}, modeAlpha = {}, mTint = {}, mReflection = {}, mGlow = {}", m.colorBase.x, m.colorBase.y, m.colorBase.z, m.colorBase.w, m.colorEmissive.x, m.colorEmissive.y, m.colorEmissive.z, m.factorMetallic, m.factorRoughness, m.modeAlpha, uf::graph::maskName( m.maskTint ), uf::graph::maskName( m.maskReflection ), uf::graph::maskName( m.maskGlow ) );
		return out;
	}
	uf::stl::string openMaterialAsset( const uf::stl::string& path ) {
		auto& a = ::materialAsset;
		a = {};
		++::materialAssetRevision;
		uf::stl::vector<uf::graph::MaterialSlot> found;
		if ( !uf::graph::readMaterial( path, a.material, found ) ) return FMT_FORMAT( "error: {} is not a material (a pack or a folder of one, or an image)", path );
		a.path = path;
		for ( const auto& slot : found ) a.slots.emplace_back( slot.slot, slot.filename );
		a.size = uf::graph::materialSize( path );
		a.image = ::isImageFile( path );
		return ::materialAssetSaid();
	}
	// what one says of it: `map.<slot>=<image>` (none: no image), `size=<m>` or `<u>,<v>`, a field by its tag (the Materials tab's: base=r,g,b[,a], fRoughness=0.5, ...;
	// modeAlpha as its name: default, opaque, blend, mask, emissive, additive)
	uf::stl::string setMaterialAsset( const uf::stl::string& key, const uf::stl::string& value ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return "error: " + ::materialAssetSaid();
		uf::stl::vector<float> numbers;
		for ( const auto& part : uf::string::split( value, "," ) ) numbers.emplace_back( (float) std::atof( part.c_str() ) );
		if ( key.starts_with( "map." ) ) {
			const auto slot = key.substr( 4 );
			const auto& textures = uf::graph::materialTextures();
			if ( std::find_if( textures.begin(), textures.end(), [&]( const auto& t ) { return slot == t.name; } ) == textures.end() ) return FMT_FORMAT( "error: no slot {} (albedo, normal, emissive, occlusion, metallicRoughness, transmission, mask, blendAlbedo, blendNormal)", slot );
			if ( !value.empty() && value != "none" && !uf::vfs::exists( value ) ) return FMT_FORMAT( "error: {} is not there", value );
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
				int32_t from = uf::graph::maskFrom( value );
				if ( from < 0 && !numbers.empty() && value.find_first_not_of( "0123456789" ) == uf::stl::string::npos ) from = (int32_t) numbers[0];
				if ( from < 0 || from > 6 ) return FMT_FORMAT( "error: {} is where a mask is read from: none, mask.r, mask.g, mask.b, mask.a, albedo.a, normal.a", key );
				*(int32_t*) bytes = from;
			} else {
				auto& colour = *(pod::Vector4f*) bytes;
				for ( size_t i = 0; i < numbers.size() && i < 4; ++i ) colour[i] = numbers[i];
			}
		}
		a.unsaved = true;
		++::materialAssetRevision;
		return ::materialAssetSaid();
	}
	// written: to `to`, else where it was read from (a bare image's beside it, <stem>.pack), its slots' images read now (one in the pack written over too); then read
	// back from there
	uf::stl::string writeMaterialAsset( uf::stl::string to = "" ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return "error: " + ::materialAssetSaid();
		if ( to.empty() ) to = a.image ? uf::io::directory( a.path ) + ( uf::io::directory( a.path ).ends_with( "/" ) ? "" : "/" ) + uf::io::basename( a.path ) + ".pack" : a.path;
		uf::stl::vector<uf::Image> images;
		images.reserve( a.slots.size() );
		uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>> slots;
		for ( const auto& [ slot, file ] : a.slots ) {
			uf::stl::vector<uint8_t> bytes;
			auto& image = images.emplace_back();
			if ( !uf::vfs::read( file, bytes ) || !image.open( bytes, uf::io::extension( file, -1 ), false ) ) return FMT_FORMAT( "error: {} (its {}) could not be read", file, slot );
			slots.emplace_back( slot, &image );
		}
		if ( !uf::graph::writeMaterial( to, a.material, slots, a.size ) ) return FMT_FORMAT( "error: {} could not be written", to );
		::openMaterialAsset( to );
		return FMT_FORMAT( "wrote {}", to );
	}
	// a material asset made new: white and rough, what is said of it, written
	uf::stl::string newMaterialAsset( const uf::stl::string& to, const uf::stl::vector<uf::stl::string>& said ) {
		auto& a = ::materialAsset;
		a = {};
		++::materialAssetRevision;
		a.path = to;
		a.material.colorBase = { 1, 1, 1, 1 };
		a.material.factorRoughness = 0.9f;
		for ( const auto& line : said ) {
			const auto at = line.find( '=' );
			if ( at == uf::stl::string::npos ) return FMT_FORMAT( "error: {} is not key=value", line );
			const auto result = ::setMaterialAsset( line.substr( 0, at ), line.substr( at + 1 ) );
			if ( result.starts_with( "error" ) ) return result;
		}
		return ::writeMaterialAsset( to );
	}
	// its section at the Materials tab's top: its slots (each the image chosen in the Assets tab's Materials, or none), how big, its fields, and Write
	void materialAssetSection( uf::gui::Panel& list ) {
		auto& a = ::materialAsset;
		if ( a.path.empty() ) return;
		auto* section = (uf::gui::Section*) ::made( list, R"({ "kind": "section", "padding": [ 8, 3, 0, 3 ], "margin": [ 0, 0, 0, 8 ] })" );
		section->title = FMT_FORMAT( "Material: {}{}", uf::io::filename( a.path ), a.unsaved ? " *" : "" );
		auto* about = ::made( *section, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "margin": [ 0, 0, 0, 4 ] })" );
		( (uf::gui::Label*) about )->text = a.image ? FMT_FORMAT( "{}\nan image: written as a material beside it", a.path ) : a.path;
		const auto chosenImage = []() -> uf::stl::string {
			auto* list = ::widget( "assets.list" );
			const auto uri = list ? list->get( "value" ).as<uf::stl::string>( "" ) : uf::stl::string( "" );
			return ::isImageFile( uri ) ? uri : uf::stl::string( "" );
		};
		for ( const auto& texture : uf::graph::materialTextures() ) {
			const char* slot = texture.name;
			auto* row = ::made( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::made( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
			( (uf::gui::Label*) label )->text = slot;
			uf::stl::string file;
			for ( const auto& [ s, f ] : a.slots ) if ( s == slot ) file = f;
			auto* clear = ::made( *row, R"({ "kind": "button", "text": "x", "dock": "right", "width": 26, "tooltip": "No image" })" );
			const uf::stl::string name = slot;
			clear->on( "click", [name]( uf::gui::Panel&, const uf::gui::Event& ) { ::saveStatus = ::setMaterialAsset( "map." + name, "none" ); } );
			auto* use = ::made( *row, R"({ "kind": "button", "dock": "fill", "clip": true, "tooltip": "Use the image chosen in Assets > Materials" })" );
			( (uf::gui::Button*) use )->text = file.empty() ? uf::stl::string( "(none)" ) : uf::io::filename( file );
			use->on( "click", [name, chosenImage]( uf::gui::Panel&, const uf::gui::Event& ) {
				const auto image = chosenImage();
				::saveStatus = image.empty() ? "choose an image in the Assets tab's Materials first" : ::setMaterialAsset( "map." + name, image );
			} );
		}
		{
			auto* row = ::made( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::made( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true, "tooltip": "Metres per texture repeat, u and v" })" );
			( (uf::gui::Label*) label )->text = "Size (m)";
			for ( int axis = 1; axis >= 0; --axis ) {
				auto* number = ::made( *row, axis ? R"({ "kind": "number", "dock": "right", "width": "30%", "speed": 0.01, "decimals": 3 })" : R"({ "kind": "number", "dock": "fill", "speed": 0.01, "decimals": 3 })" );
				ext::json::Value v; v = a.size[axis]; number->set( "value", v );
				number->on( "change", [axis]( uf::gui::Panel&, const uf::gui::Event& e ) {
					auto size = ::materialAsset.size;
					size[axis] = e.value.as<float>( size[axis] );
					if ( size[axis] > 0 ) ::setMaterialAsset( "size", FMT_FORMAT( "{},{}", size.x, size.y ) );
				} );
			}
		}
		for ( const auto& field : ::MATERIAL_FIELDS ) {
			auto* row = ::made( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
			auto* label = ::made( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
			( (uf::gui::Label*) label )->text = field.title;
			const auto* bytes = (const uint8_t*) &a.material + field.offset;
			uf::gui::Panel* widget = NULL;
			if ( field.kind == 0 ) {
				widget = ::made( *row, R"({ "kind": "number", "dock": "fill", "speed": 0.005, "decimals": 3 })" );
				ext::json::Value v; v = *(const float*) bytes; widget->set( "value", v );
			} else if ( field.kind == 3 ) {
				widget = ::made( *row, R"({ "kind": "dropdown", "dock": "fill", "items": [ "default", "opaque", "blend", "mask", "emissive", "additive" ] })" );
				( (uf::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes + 1, 0, 5 ), false );
			} else if ( field.kind == 4 ) {
				widget = ::made( *row, ::MASK_ITEMS );
				( (uf::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes, 0, 6 ), false );
			} else {
				widget = ::made( *row, field.kind == 2 ? R"({ "kind": "colour", "hdr": true, "alpha": false, "dock": "fill" })" : R"({ "kind": "colour", "alpha": true, "dock": "fill" })" );
				widget->set( "value", uf::vector::encode( *(const pod::Vector4f*) bytes ) );
				row->size.y = 0.0f; row->fit = true;
			}
			const MaterialField* f = &field;
			widget->on( "change", [f]( uf::gui::Panel&, const uf::gui::Event& e ) {
				auto* bytes = (uint8_t*) &::materialAsset.material + f->offset;
				if ( f->kind == 0 ) *(float*) bytes = e.value.as<float>( *(float*) bytes );
				else if ( f->kind == 3 ) *(int32_t*) bytes = e.value.as<int32_t>( 0 ) - 1; // (the list's first is "default": -1)
				else if ( f->kind == 4 ) *(int32_t*) bytes = std::clamp( e.value.as<int32_t>( 0 ), 0, 6 );
				else { auto& colour = *(pod::Vector4f*) bytes; colour = uf::vector::decode( e.value, colour ); }
				::materialAsset.unsaved = true; // (not made again for it: the field is where it is being changed)
			} );
		}
		auto* write = ::made( *section, R"({ "kind": "button", "dock": "top", "height": 30, "margin": [ 0, 4, 0, 4 ] })" );
		( (uf::gui::Button*) write )->text = a.image ? "Make a material of it" : "Write";
		write->on( "click", []( uf::gui::Panel&, const uf::gui::Event& ) { ::saveStatus = ::writeMaterialAsset(); } );
		section->arrange();
	}
	void buildMaterials( uf::Object* entity ) {
		auto* list = ::widget( "materials.list" );
		auto* none = ::widget( "materials.none" );
		if ( !list || !none ) return;
		const float scrolled = list->scrolled;
		list->clear();
		list->scrolled = entity && entity->getUid() == ::materialsShown.uid ? scrolled : 0.0f; // (made again for the same: where it was scrolled to)
		::materialAssetSection( *list ); // (the material of its own being made, first)
		uf::stl::vector<uf::stl::string> keys;
		auto* owner = entity ? ::materialsOf( *entity, keys ) : NULL;
		none->visible = ( !owner || keys.empty() ) && ::materialAsset.path.empty();
		if ( !owner ) return;
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *owner );
		const size_t ownerUid = owner->getUid();
		for ( const auto& key : keys ) {
			auto it = resources.materials.map.find( key );
			if ( it == resources.materials.map.end() ) continue;
			const auto& material = it->second;
			const bool apart = key.find( "://" ) != uf::stl::string::npos;
			const size_t place = resources.materials.indices.count( key ) ? resources.materials.indices.at( key ) : 0;
			const uint32_t shared = place < resources.materials.shares.size() ? resources.materials.shares[place] : 0;
			auto* section = (uf::gui::Section*) ::made( *list, R"({ "kind": "section", "padding": [ 8, 3, 0, 3 ], "margin": [ 0, 0, 0, 4 ] })" );
			section->title = key.substr( key.find_last_of( ":/" ) == uf::stl::string::npos ? 0 : key.find_last_of( ":/" ) + 1 );
			auto* about = ::made( *section, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ], "margin": [ 0, 0, 0, 4 ] })" );
			uf::stl::string slots;
			for ( const auto& field : uf::graph::materialTextures() ) if ( material.*field.index >= 0 ) slots += ( slots.empty() ? "" : ", " ) + uf::stl::string( field.name );
			( (uf::gui::Label*) about )->text = FMT_FORMAT( "{}\n{}{}", key, slots.empty() ? uf::stl::string( "no textures" ) : "textures: " + slots, apart ? FMT_FORMAT( "\nan asset of its own{}", shared > 1 ? FMT_FORMAT( ", {} models use it", shared ) : uf::stl::string() ) : uf::stl::string() );
			for ( const auto& field : ::MATERIAL_FIELDS ) {
				auto* row = ::made( *section, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ] })" );
				auto* label = ::made( *row, R"({ "kind": "label", "dock": "left", "width": "38%", "clip": true })" );
				( (uf::gui::Label*) label )->text = field.title;
				const auto* bytes = (const uint8_t*) &material + field.offset;
				uf::gui::Panel* widget = NULL;
				if ( field.kind == 0 ) {
					widget = ::made( *row, R"({ "kind": "number", "dock": "fill", "speed": 0.005, "decimals": 3 })" );
					ext::json::Value v; v = *(const float*) bytes; widget->set( "value", v );
				} else if ( field.kind == 3 ) {
					widget = ::made( *row, R"({ "kind": "dropdown", "dock": "fill", "items": [ "default", "opaque", "blend", "mask", "emissive", "additive" ] })" );
					( (uf::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes + 1, 0, 5 ), false );
				} else if ( field.kind == 4 ) {
					widget = ::made( *row, ::MASK_ITEMS );
					( (uf::gui::Dropdown*) widget )->choose( std::clamp( *(const int32_t*) bytes, 0, 6 ), false );
				} else {
					widget = ::made( *row, field.kind == 2 ? R"({ "kind": "colour", "hdr": true, "alpha": false, "dock": "fill" })" : R"({ "kind": "colour", "alpha": true, "dock": "fill" })" );
					widget->set( "value", uf::vector::encode( *(const pod::Vector4f*) bytes ) );
					row->size.y = 0.0f; row->fit = true;
				}
				widget->on( "change", [ownerUid, key, &field]( uf::gui::Panel&, const uf::gui::Event& e ) { ::materialChanged( ownerUid, key, field, e.value ); } );
			}
			if ( apart ) {
				auto* write = ::made( *section, R"({ "kind": "button", "text": "Write to pack", "dock": "top", "height": 30, "margin": [ 0, 4, 0, 4 ], "tooltip": "Applies to every model using it" })" );
				write->on( "click", [ownerUid, key]( uf::gui::Panel&, const uf::gui::Event& ) {
					auto* owner = ::byUid( ownerUid );
					if ( !owner || !uf::graph::instanceOf( *owner ) ) return;
					auto& resources = uf::graph::ofHolder<uf::graph::Resources>( *owner );
					auto it = resources.materials.map.find( key );
					if ( it == resources.materials.map.end() ) return;
					const bool written = uf::graph::rewriteMaterial( key, it->second );
					::saveStatus = written ? FMT_FORMAT( "wrote {}", key ) : FMT_FORMAT( "{} could not be written", key );
					if ( written ) ::materialsUnsaved.erase( key );
				} );
			}
			section->arrange();
		}
	}
	void syncMaterials() {
		auto* chosen = ::selection();
		const size_t uid = chosen ? chosen->getUid() : 0;
		if ( uid == ::materialsShown.uid && ::materialsShown.revision == ::edits.size() + ::undos.size() && ::materialsShown.asset == ::materialAssetRevision ) return;
		if ( uf::gui::active() && uid == ::materialsShown.uid ) return; // (a field being changed: not made again under it)
		::reapplyMaterials();
		::buildMaterials( chosen ); // (with the uid it had: kept where it was scrolled to when it is the same)
		::materialsShown = { uid, ::edits.size() + ::undos.size(), ::materialAssetRevision };
	}

	// the Bake tab: a model's lightmaps baked (the selection's, else the scene's own, else its first) with the scene's settings (its `bake.*` properties,
	// rows of its table, saved into its file as any change is), as it is drawn now: by a baker of its own (ext::BakingBehavior), its drawing made again to
	// draw into the bake if it was not; done when its lightmaps are written, then the scene loaded again to use them
	struct { size_t baker = 0, layers = 0; uf::stl::string dir, output, result; size_t started = 0; bool reload = false; size_t owner = 0; bool restore = false, was = false; } baking;
	// a tab's rows of the scene's table: the properties of one of its tables whose names begin so, made again for another scene
	struct Rows { size_t uid = 0; uf::stl::vector<Bound> rows; };
	void tableRows( Rows& rows, const char* container, const uf::stl::string& prefix, const uf::stl::vector<uf::stl::string>& only = {} ) {
		auto* into = ::widget( container );
		if ( !into ) return;
		auto& scene = uf::scene::getCurrentScene();
		if ( rows.uid != scene.getUid() ) {
			rows.uid = scene.getUid();
			rows.rows.clear();
			into->clear();
			for ( const auto& b : uf::property::of( scene ) ) for ( const auto& property : b.binding->table->properties ) {
				if ( property.name.compare( 0, prefix.size(), prefix ) != 0 ) continue;
				if ( !only.empty() && std::find( only.begin(), only.end(), property.name ) == only.end() ) continue;
				::propertyRow( *into, *b.binding->table, b.object, property, scene.getUid(), &rows.rows );
			}
			into->arrange();
		}
		::syncRows( scene, rows.rows );
		if ( ::open && !uf::gui::active() && ::gizmo.active == uf::gizmo::NONE ) ::commit(); // (a field let go is the end of what was done)
	}
	Rows bakeRows, exportRows;
	uf::Object* bakeTarget() {
		uf::stl::vector<uf::stl::string> keys;
		if ( auto* chosen = ::selection() ) if ( auto* owner = ::materialsOf( *chosen, keys ) ) return owner;
		// (the map's root: the scene, else the first that roots an instance that is not the player)
		auto& scene = uf::scene::getCurrentScene();
		if ( uf::graph::instanceOf( scene ) ) return &scene;
		uf::Object* first = NULL;
		auto* player = &scene.getPlayer();
		scene.process( [&]( uf::Entity* e ) { if ( !first && e != player && uf::graph::instanceOf( *e ) ) first = &e->as<uf::Object>(); } );
		return first;
	}
	uf::stl::string bake() {
		if ( !uf::renderer::caps().bake ) return "this renderer can't bake (Vulkan can)";
		auto* owner = ::bakeTarget();
		if ( !owner ) return "nothing to bake: no model in the scene";
		const auto& model = uf::graph::modelOf( *owner );
		const auto file = uf::graph::fileOf( *owner ); // (what its bake is written beside)
		if ( !uf::vfs::isPhysical( file ) ) return FMT_FORMAT( "{}: not baked, nothing can be written beside it (it is in an archive or a pack)", file );
		const size_t layers = model.lightmaps.pages;
		if ( !layers ) return FMT_FORMAT( "{}: not baked, it has no lightmap's UVs (its exporter.unwrap)", file );
		// (drawn into the bake only if what draws it was made to, as its baker says: a graph whose lightmaps were read was made not to; as it said once the
		// bake is done)
		const auto* ownBaker = owner->hasComponent<ext::BakingBehavior::Metadata>() ? &owner->getComponent<ext::BakingBehavior::Metadata>() : NULL;
		if ( ownBaker && !ownBaker->active ) {
			::baking.was = ownBaker->enabled;
			uf::property::set( *owner, "graph.baking.enabled", ext::json::Value( true ) );
			::baking.owner = owner->getUid();
			::baking.restore = true;
		}
		auto& scene = uf::scene::getCurrentScene();
		uf::Serializer definition;
		definition["name"] = "Baker";
		definition["type"] = "Object";
		definition["behaviors"].emplace_back( "BakingBehavior" );
		auto& b = definition["metadata"]["baking"];
		b["resolution"] = uf::property::get( scene, "bake.resolution" );
		b["samples"] = uf::property::get( scene, "bake.samples" );
		b["bounces"] = uf::property::get( scene, "bake.bounces" );
		b["shadows"] = uf::property::get( scene, "bake.lights" );
		b["layers"] = layers;
		const auto output = uf::graph::lightmapsOf( *owner ); // (where it reads them back from)
		b["root"] = uf::io::directory( file );
		b["output"] = output;
		b["trigger"]["mode"] = "rendered";
		b["trigger"]["quits"] = false;
		auto& baker = uf::scene::getCurrentScene().loadChild( definition, true );
		::baking.baker = baker.getUid();
		::baking.layers = layers;
		::baking.dir = uf::io::directory( file );
		::baking.output = uf::io::resolveURI( output, ::baking.dir );
		::baking.started = (size_t) std::time( nullptr );
		::baking.reload = false;
		return FMT_FORMAT( "baking {} lightmaps of {} into {}...", layers, owner->getName(), ::baking.dir );
	}
	// the probes of the light about places (for what moves) of the Bake tab's model and those beside it, from their lightmaps as they are (a bake
	// makes them with the lightmaps)
	uf::stl::string probes() {
		auto* owner = ::bakeTarget();
		if ( !owner ) return "nothing to make them of: no model in the scene";
		const auto directory = uf::io::directory( uf::graph::fileOf( *owner ) );
		if ( !uf::vfs::isPhysical( uf::graph::fileOf( *owner ) ) ) return FMT_FORMAT( "{}: nothing can be written beside it (it is in an archive or a pack)", directory );
		uf::stl::vector<uf::stl::string> said;
		uf::scene::getCurrentScene().process( [&]( uf::Entity* entity ) {
			if ( !uf::graph::instanceOf( *entity ) ) return;
			const auto uri = uf::graph::fileOf( *entity );
			if ( uf::io::directory( uri ) != directory ) return;
			const size_t made = uf::graph::bakeAmbient( *entity );
			said.emplace_back( FMT_FORMAT( "{}: {}", uf::io::filename( uri ), made ? FMT_FORMAT( "{} probes into {}", made, uf::io::filename( uf::graph::probesOf( uri ) ) ) : uf::stl::string( "none (no lightmaps baked, or none of its surfaces is lightmapped)" ) ) );
		});
		return uf::string::join( said, "; " );
	}
	// the grid a model is cut into as it is read (`graph.grid.size`: cells along x, y and z, each a lightmap and a draw of its own; its importer's, glTF and
	// shapes: Source and Dark maps are cut where the map is), [1, 1, 1] when it says none; it is read again for it to take (Reload Scene)
	pod::Vector3ui gridOf( uf::Object& owner ) {
		const auto said = owner.hasComponent<uf::graph::Importer>() ? owner.getComponent<uf::graph::Importer>().grid.size : pod::Vector3ui{ 0, 0, 0 };
		return uf::vector::max( said, pod::Vector3ui{ 1, 1, 1 } );
	}
	bool gridChanged = false;
	void setGrid( size_t axis, uint32_t cells ) {
		auto* owner = ::bakeTarget();
		if ( !owner ) return;
		auto size = ::gridOf( *owner );
		size[axis] = std::max<uint32_t>( 1, cells );
		::gridChanged = ::set( *owner, { "metadata", "graph", "grid", "size" }, uf::vector::encode( size ) ) || ::gridChanged;
	}
	void syncBake() {
		::tableRows( ::bakeRows, "bake.settings", "bake." );
		const auto show = []( const char* name, const ext::json::Value& value ) { if ( auto* p = ::widget<uf::gui::Number>( name ) ) if ( !p->held && !p->typing() ) p->set( "value", value ); };
		if ( auto* owner = ::bakeTarget() ) {
			const auto grid = ::gridOf( *owner );
			ext::json::Value v;
			v = grid.x; show( "bake.grid.x", v ); v = grid.y; show( "bake.grid.y", v ); v = grid.z; show( "bake.grid.z", v );
		}
		if ( ::baking.baker ) {
			// (the files' times as they are: uf::io::mtime remembers the last it was asked)
			bool written = true;
			for ( size_t i = 0; i < ::baking.layers && written; ++i ) written = uf::vfs::mtime( uf::io::resolveURI( uf::string::replace( ::baking.output, "%i", FMT_FORMAT( "{}", i ) ) ) ) >= ::baking.started;
			auto* baker = ::byUid( ::baking.baker );
			if ( written || !baker ) {
				if ( baker ) baker->queueDeletion();
				::baking.result = written ? FMT_FORMAT( "baked {} lightmaps into {}: load the scene again to use them", ::baking.layers, ::baking.dir ) : uf::stl::string( "the bake was stopped (the scene went)" );
				::baking.reload = written;
				::baking.baker = 0;
				if ( auto* owner = ::baking.restore ? ::byUid( ::baking.owner ) : NULL ) uf::property::set( *owner, "graph.baking.enabled", ext::json::Value( ::baking.was ) );
				::baking.restore = false;
			}
		}
		const bool busy = ::baking.baker != 0;
		if ( auto* p = ::widget<uf::gui::Label>( "bake.target" ) ) {
			auto* owner = ::bakeTarget();
			p->text = owner ? FMT_FORMAT( "Bakes {} ({}){}", owner->getName(), uf::graph::fileOf( *owner ), ::gridChanged ? ": its grid is read when the scene is loaded again" : "" ) : uf::stl::string( "Nothing in the scene to bake" );
		}
		if ( auto* p = ::widget<uf::gui::Label>( "bake.result" ) ) p->text = ::baking.result;
		if ( auto* p = ::widget( "bake.go" ) ) p->enabled = !busy;
		if ( auto* p = ::widget( "bake.reload" ) ) p->visible = ::baking.reload || ::gridChanged;
	}

	// the Assets tab: what is mounted (data/, addons, packs) to add at the pivot as the bar's Add does: prefabs (entities/, imported), models (models/: glTF,
	// packs, loose exports, each as a model), the games' models (as the spawn menu's: held, a box fitted to it of its own mass)
	struct { int kind = -1; uf::stl::string filter; uf::stl::vector<uf::stl::string> all; } assets;
	void listAssets( int kind ) {
		auto& all = ::assets.all;
		all.clear();
		if ( kind == 0 ) {
			for ( const auto& file : uf::vfs::list( "ent://", ".json", true ) ) if ( !file.starts_with( "gui/" ) && !file.starts_with( "test/" ) ) all.emplace_back( "/" + file );
			for ( const auto& file : uf::vfs::list( "ent://", ".pack", true ) ) all.emplace_back( "ent://" + file ); // (exported prefabs)
		} else if ( kind == 1 ) {
			for ( const auto& file : uf::vfs::list( "mdl://", "", true ) ) {
				const auto extension = uf::string::lowercase( uf::io::extension( file, -1 ) );
				if ( extension == "glb" || extension == "gltf" || extension == "pack" || file.ends_with( "/graph.json" ) ) all.emplace_back( "mdl://" + file );
			}
		} else if ( kind == 2 ) {
			for ( const auto& file : uf::vfs::list( "valve://models/", "mdl", true ) ) all.emplace_back( "valve://" + file );
		} else if ( kind == 3 ) {
			// (what the mapper paints faces with: a material's pack or folder, or an image)
			for ( const auto& file : uf::vfs::list( "tex://", "", true ) ) {
				const auto extension = uf::string::lowercase( uf::io::extension( file, -1 ) );
				if ( uf::io::filename( file ) == "material.bin" ) { auto folder = uf::io::directory( file ); while ( folder.ends_with( "/" ) ) folder.pop_back(); all.emplace_back( "tex://" + folder ); }
				else if ( extension == "pack" || ( ( extension == "png" || extension == "jpg" || extension == "tga" ) && !file.ends_with( ".dtex.png" ) ) ) all.emplace_back( "tex://" + file );
			}
		}
		std::sort( all.begin(), all.end() );
		all.erase( std::unique( all.begin(), all.end() ), all.end() );
	}
	uf::stl::string addModel( const uf::stl::string& uri, bool mounted );
	uf::stl::string addAsset( const uf::stl::string& uri ) {
		if ( ::assets.kind == 3 ) { // (a material: what the mapper paints with)
			::mapper.material = uri;
			if ( !::mapper.on ) ::mapMode( true );
			return FMT_FORMAT( "painting with {}: Shift+click a mapped face (with Ctrl, its object's every face)", uri );
		}
		if ( ::assets.kind == 0 ) { ext::json::Value item; item["file"] = uri; return ::addTemplate( item ); }
		return ::addModel( uri, ::assets.kind == 2 );
	}
	// a model's file added as an entity of its own that loads it (`/model.json`'s; mounted: one held by the player, its key the file's, a box's body)
	uf::stl::string addModel( const uf::stl::string& uri, bool mounted ) {
		ext::json::Value item;
		auto stem = uf::io::basename( uri.ends_with( "/graph.json" ) ? uf::io::directory( uri ) : uri );
		auto& definition = item["definition"];
		definition["type"] = "Object";
		definition["name"] = stem;
		definition["import"] = "/model.json";
		definition["assets"].emplace_back( uri );
		auto& graph = definition["metadata"]["graph"];
		graph["exporter"]["enabled"] = false;
		graph["exporter"]["unwrap"] = false;
		graph["exporter"]["optimize"] = false;
		graph["baking"]["enabled"] = false;
		if ( mounted ) {
			graph["key"] = uri;
			definition["metadata"]["holdable"] = true;
			auto& physics = definition["metadata"]["physics"];
			physics["type"] = "bounding box";
			physics["mass"] = 25;
			physics["model mass"] = true;
		}
		item["name"] = stem;
		return ::addTemplate( item );
	}
	void syncAssets() {
		auto* list = ::widget<uf::gui::List>( "assets.list" );
		auto* kindOf = ::widget<uf::gui::Dropdown>( "assets.kind" );
		auto* filter = ::widget<uf::gui::Entry>( "assets.filter" );
		auto* page = ::widget( "assetsPage" );
		if ( !list || !kindOf || !filter || !page || !page->visible ) return; // (made when it is seen: the games' models are thousands)
		if ( kindOf->chosen < 0 ) kindOf->choose( 0, false );
		const int kind = kindOf->chosen;
		if ( kind == ::assets.kind && filter->text == ::assets.filter ) return;
		if ( kind != ::assets.kind ) ::listAssets( kind );
		::assets.kind = kind;
		::assets.filter = filter->text;
		const auto needle = uf::string::lowercase( filter->text );
		ext::json::Value items = ext::json::array();
		size_t count = 0;
		for ( const auto& uri : ::assets.all ) {
			if ( !needle.empty() && uf::string::lowercase( uri ).find( needle ) == uf::stl::string::npos ) continue;
			if ( ++count > 1000 ) break; // (enough to choose from: the filter finds the rest)
			ext::json::Value row; row["text"] = uri.substr( uri.find( "://" ) == uf::stl::string::npos ? 0 : uri.find( "://" ) + 3 ); row["value"] = uri;
			items.emplace_back( row );
		}
		list->set( "items", items );
	}

	// the Export tab: the scene's exporter settings (its metadata's `exporter`, saved into its file as any change is), every model it loads exported with them

	// the Stream tab: what of the scene's world is kept (its metadata's `regions`, saved into its file as any change is: ext::WorldRegionBehavior, which every
	// scene has), and what is kept now
	const char* STREAM_WORLD[] = { "auto", "on", "off" };
	const char* STREAM_POLICIES[] = { "auto", "distance", "path", "view", "pvs" };
	ext::json::Value streamSettings() {
		ext::json::Value settings = ::parsed( R"({ "stream": "auto", "policy": "auto", "load": -1, "despawn": false })" );
		auto& scene = uf::scene::getCurrentScene();
		for ( const char* key : { "stream", "policy", "load", "despawn" } ) { // (its properties: a scene without them, these)
			const auto value = uf::property::get( scene, uf::stl::string( "regions." ) + key );
			if ( !ext::json::isNull( value ) ) settings[key] = value;
		}
		return settings;
	}
	void setStream( const uf::stl::string& key, const ext::json::Value& value ) {
		::set( uf::scene::getCurrentScene(), { "metadata", "regions", key }, value );
	}
	// (`stream` as the scene says it: "auto", or on and off)
	ext::json::Value streamValue( const uf::stl::string& said ) { ext::json::Value v; if ( said == "auto" ) v = "auto"; else v = said == "on"; return v; }
	struct { double at = 0; uf::stl::string text; } streamStatus;
	void syncStream() {
		const auto settings = ::streamSettings();
		const auto indexOf = []( const char* const* items, size_t count, const uf::stl::string& value ) { for ( size_t i = 0; i < count; ++i ) if ( value == items[i] ) return (int) i; return 0; };
		const auto& stream = settings["stream"];
		const uf::stl::string world = stream.is<uf::stl::string>() ? stream.as<uf::stl::string>( "auto" ) : stream.as<bool>( false ) ? "on" : "off";
		if ( auto* p = ::widget<uf::gui::Dropdown>( "stream.world" ) ) if ( !p->popup ) p->choose( indexOf( ::STREAM_WORLD, 3, world ), false );
		if ( auto* p = ::widget<uf::gui::Dropdown>( "stream.policy" ) ) if ( !p->popup ) p->choose( indexOf( ::STREAM_POLICIES, 5, settings["policy"].as<uf::stl::string>( "auto" ) ), false );
		if ( auto* p = ::widget<uf::gui::Number>( "stream.load" ) ) if ( !p->held && !p->typing() ) p->set( "value", settings["load"] );
		if ( auto* p = ::widget<uf::gui::Checkbox>( "stream.despawn" ) ) p->checked = settings["despawn"].as<bool>( false );
		// (what is kept now, as the console's `regions` says it: once a second, only while it is seen)
		auto* page = ::widget( "streamPage" );
		if ( page && page->visible && uf::time::current - ::streamStatus.at > 1.0 ) {
			::streamStatus.at = uf::time::current;
			auto said = uf::console::execute( "regions" );
			const auto line = said.find( '\n' );
			::streamStatus.text = uf::string::replace( said.substr( 0, line ), " ", "\n" );
		}
		if ( auto* p = ::widget<uf::gui::Label>( "stream.status" ) ) p->text = ::streamStatus.text;
	}
	uf::stl::string exportResult;
	int exportPending = 0; // 1: the scene, 2: the selection as a prefab
	// what data/ has that no scene names (a script's sounds, a menu's images), as the Dreamcast reads it: into cache://, which a disc is staged with
	uf::stl::string convertBase() {
		const size_t sounds = uf::asset::convertAll( "snd://" ), images = uf::asset::convertAll( "tex://" );
		const size_t descriptions = uf::description::convertAll( "ent://" ) + uf::description::convertAll( "scene://" );
		return FMT_FORMAT( "{} sounds, {} images and {} descriptions of data/ as the Dreamcast reads them (in cache://, for the disc)", sounds, images, descriptions );
	}
	// how the scene's models are exported (its `exporter.*` properties: the Export tab's rows), what of them is not as a graph's are made, to put over each one's
	// how a graph is exported, as `with` says it (the scene's exporter's keys)
	uf::graph::Exporter exporterOf( const ext::json::Value& with ) {
		uf::graph::Exporter exporter;
		ext::json::Value said;
		said["exporter"] = with;
		uf::property::load( uf::graph::Exporter::ofGraph(), &exporter, said );
		return exporter;
	}
	ext::json::Value exportSettings() {
		ext::json::Value said;
		const auto bound = uf::property::find( uf::scene::getCurrentScene(), "exporter.pack" );
		if ( bound.binding ) uf::property::save( *bound.binding->table, bound.object, said );
		return said.contains( "exporter" ) ? said["exporter"] : ext::json::object();
	}
	// the scene as its export, where uf::asset::exportOf puts its map's (a scene with none: scene://<name>.pack): the map's graph at its root, and the
	// scene's own files it reads (with what was changed of them) as its folder lays them out, the map named as that graph; not the player (a scene spawns it)
	uf::stl::string exportScene() {
		auto& scene = uf::scene::getCurrentScene();
		const auto exporter = ::exportSettings();
		const auto flag = [&]( const char* key, bool otherwise ) { return exporter.contains( key ) ? exporter[key].as<bool>( otherwise ) : otherwise; };
		const bool packed = flag( "pack", false ), everything = flag( "everything", true );
		const auto sceneFile = scene.hasComponent<uf::ObjectBehavior::Metadata>() ? scene.getComponent<uf::ObjectBehavior::Metadata>().system.filename : uf::stl::string( "" );
		const auto folder = ::directoryOf( sceneFile );
		if ( folder.empty() ) return "not exported: the scene has no file";
		// its map: the instance it roots, else the first it loads
		uf::Object* map = uf::graph::instanceOf( scene ) ? &scene : NULL;
		if ( !map ) scene.process( [&]( uf::Entity* e ) { if ( !map && e != &scene.getPlayer() && uf::graph::instanceOf( *e ) ) map = &e->as<uf::Object>(); } );
		uf::stl::string source;
		if ( map ) {
			auto list = uf::graph::sourcesOf( *map );
			if ( list.empty() ) list = uf::graph::exportsOf( *map );
			if ( !list.empty() ) source = list.front();
		}
		uf::stl::string name = scene.hasComponent<uf::SceneBehavior::Metadata>() ? scene.getComponent<uf::SceneBehavior::Metadata>().name : uf::stl::string( "" );
		if ( uf::string::lowercase( name ).ends_with( ".pack" ) ) name.resize( name.size() - 5 );
		if ( source.empty() && !packed ) return "not exported: a scene with no map is its own folder (Save writes it)";
		if ( source.empty() && name.empty() ) return "not exported: the scene has no name";
		const auto file = source.empty() ? uf::io::normalize( "scene://" + uf::string::lowercase( name ) + ".pack" ) : uf::asset::exportOf( source, packed );
		const auto out = packed ? uf::stl::string() : ::directoryOf( file );

		static size_t made = 0;
		const auto uri = FMT_FORMAT( "scene{}://", made++ );
		auto collector = std::make_shared<uf::pack::Collector>();
		const auto collecting = packed ? uf::vfs::mount( uf::pack::collect( uri, collector ) ).hash : 0;
		const auto into = packed ? uri : out;
		uf::stl::vector<uf::stl::string> said;
		const auto put = [&]( const uf::stl::string& path, const void* data, size_t size, uf::pack::Format format ) {
			if ( !packed ) return uf::io::write( out + path, data, size ) == size;
			const bool metadata = format == uf::pack::Format::JSON || format == uf::pack::Format::MSGPACK;
			std::lock_guard<std::mutex> lock( collector->mutex );
			return collector->writer.put( path, data, size, format, metadata ? uf::pack::Compression::LZ4 : uf::pack::Compression::NONE, "", path.ends_with( ".bin" ) ? uf::pack::flags::RANGED : 0 );
		};

		// the map: exported from its source where it is read here, else its export as it is
		if ( !source.empty() ) {
			const auto extension = uf::string::lowercase( uf::io::extension( source, -1 ) );
			const bool exported = extension == "pack" || uf::io::filename( source ).starts_with( "graph." );
			const auto* loader = uf::asset::loaderOf( source );
			if ( !exported && loader && uf::vfs::priorityOf( source ) != INT_MIN ) {
				ext::json::Value with = exporter;
				with["pack"] = false;
				if ( packed ) with["into"] = into; else with["path"] = uf::asset::exportOf( source, true );
				if ( uf::graph::exportFrom( source, uf::graph::descriptionOf( *map ), ::exporterOf( with ) ).empty() ) said.emplace_back( FMT_FORMAT( "{}: not exported", source ) );
				// (its lightmaps, beside its source)
				const auto at = uf::io::directory( source );
				uf::stl::string prefix, relative;
				uf::io::splitUri( at, prefix, relative );
				if ( !uf::vfs::layoutOf( source ).empty() ) for ( const auto& f : uf::vfs::list( at, "", false ) ) {
					const auto lightmap = uf::io::filename( f );
					if ( !lightmap.starts_with( "lightmap." ) ) continue;
					uf::stl::vector<uint8_t> bytes;
					if ( uf::vfs::read( prefix + f, bytes ) ) put( lightmap, bytes.data(), bytes.size(), uf::pack::nameOf( lightmap ).format );
				}
			} else if ( uf::asset::exportOf( source, packed ) != file || packed ) {
				// (an export of it read now: its files, from its folder or its pack)
				if ( extension == "pack" ) {
					const auto reader = uf::pack::containerOf( source );
					uf::stl::vector<uint8_t> bytes;
					if ( reader ) for ( const auto& entry : reader->entries() ) {
						if ( entry.path == "pack.json" || !reader->read( entry, bytes ) ) continue;
						if ( packed ) {
							// (what is JSON in it, a description or its graph's: its bytes)
							auto format = entry.format;
							if ( format == uf::pack::Format::JSON || format == uf::pack::Format::MSGPACK ) {
								ext::json::Value json;
								ext::json::DecodingSettings settings;
								settings.encoding = format == uf::pack::Format::MSGPACK ? "msgpack" : "json";
								ext::json::decode( json, bytes, settings );
								uf::stl::vector<uint8_t> native;
								if ( uf::pack::packJson( entry.path, json, source + "/" + entry.path, native ) ) { bytes = std::move( native ); format = uf::pack::Format::NATIVE; }
							}
							std::lock_guard<std::mutex> lock( collector->mutex );
							collector->writer.put( entry.path, bytes.data(), bytes.size(), format, entry.compression == uf::pack::Compression::NONE || format == uf::pack::Format::NATIVE ? uf::pack::Compression::NONE : uf::pack::Compression::LZ4, entry.variant, entry.flags );
						} else put( uf::pack::looseOf( entry.path, entry.variant ), bytes.data(), bytes.size(), entry.format );
					}
					else said.emplace_back( FMT_FORMAT( "{}: could not be read", source ) );
				} else if ( packed ) {
					std::lock_guard<std::mutex> lock( collector->mutex );
					collector->writer.addFolder( ::directoryOf( source ) );
				} else {
					const auto from = ::directoryOf( source );
					uf::stl::string prefix, relative;
					uf::io::splitUri( from, prefix, relative );
					for ( const auto& f : uf::vfs::list( from, "", true ) ) {
						uf::stl::vector<uint8_t> bytes;
						if ( uf::vfs::read( prefix + f, bytes ) ) uf::io::write( out + ( prefix + f ).substr( from.size() ), bytes.data(), bytes.size() );
					}
				}
			}
		}

		// what it reads: its own files (its folder's: its file, the player it spawns, what they name), its own models (exported beside where they are in
		// it), and what else they, its entities' descriptions and its models' nodes name. A description in a pack is its bytes; in a folder its JSON
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> changed;
		const auto unsaved = ::save( &changed );
		for ( const auto& line : uf::string::split( unsaved, "\n" ) ) if ( line.find( "not saved" ) != uf::stl::string::npos ) said.emplace_back( line );
		const auto inFolder = [&]( const uf::stl::string& f ) { return uf::io::normalize( f ).starts_with( uf::io::normalize( folder ) ); };
		const auto mapSource = uf::io::normalize( source );
		uf::stl::vector<uf::stl::string> files{ sceneFile }, ownModels, uses;
		uf::stl::unordered_set<uf::stl::string> described{ sceneFile };
		if ( uf::vfs::exists( folder + "player.json" ) ) { files.emplace_back( folder + "player.json" ); described.insert( folder + "player.json" ); }
		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>>> renamed; // a file's: as it says it, as it is now
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> namedBy; // an asset: the first of its files that loads it (its description, where nothing of it is spawned)
		const auto reference = [&]( const uf::stl::string& written, const uf::stl::string& root, const uf::stl::string& from, bool description ) {
			if ( written.empty() || written.size() > 512 ) return;
			if ( written.find( "://" ) == uf::stl::string::npos && !written.starts_with( "/" ) && !written.starts_with( "./" ) && !written.starts_with( "../" ) ) return;
			const auto at = uf::io::normalize( uf::io::resolveURI( written, root ) );
			if ( !source.empty() && at == mapSource ) {
				if ( !from.empty() && inFolder( from ) ) {
					uf::stl::string up;
					for ( size_t n = std::count( from.begin() + folder.size(), from.end(), '/' ); n > 0; --n ) up += "../";
					renamed[from].emplace_back( written, ( up.empty() ? "./" : up ) + "graph.json" );
				}
				return;
			}
			if ( !::inPack( at ).empty() || ( !packed && at.starts_with( ::directoryOf( file ) ) ) || !uf::vfs::exists( at ) ) return;
			const auto* loader = uf::asset::loaderOf( at );
			const bool model = loader && loader->type == uf::asset::Type::GRAPH && !uf::io::filename( at ).starts_with( "graph." ) && uf::string::lowercase( uf::io::extension( at, -1 ) ) != "pack";
			auto& list = !inFolder( at ) ? uses : model ? ownModels : files;
			if ( std::find( list.begin(), list.end(), at ) == list.end() ) list.emplace_back( at );
			if ( description && !model ) described.insert( at );
		};
		const std::function<void( const ext::json::Value&, const uf::stl::string& )> strings = [&]( const ext::json::Value& v, const uf::stl::string& root ) {
			if ( v.is_string() ) reference( v.as<uf::stl::string>(), root, "", false );
			else if ( v.is_array() || v.is_object() ) ext::json::forEach( v, [&]( const ext::json::Value& item ) { strings( item, root ); } );
		};
		const std::function<void( const ext::json::Value&, const uf::stl::string&, const uf::stl::string& )> walk = [&]( const ext::json::Value& json, const uf::stl::string& root, const uf::stl::string& from ) {
			if ( !ext::json::isObject( json ) ) return strings( json, root );
			ext::json::forEach( json, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
				if ( key == "import" || key == "include" ) { if ( value.is_string() ) reference( value.as<uf::stl::string>(), root, from, true ); }
				else if ( key == "imports" || key == "includes" ) ext::json::forEach( value, [&]( const ext::json::Value& v ) { if ( v.is_string() ) reference( v.as<uf::stl::string>(), root, from, true ); } );
				else if ( key == "assets" ) ext::json::forEach( value, [&]( const ext::json::Value& item ) {
					const auto& said = ext::json::isObject( item ) && item.contains( "filename" ) ? item["filename"] : item;
					if ( !said.is_string() ) return;
					reference( said.as<uf::stl::string>(), root, from, uf::string::lowercase( uf::io::extension( said.as<uf::stl::string>(), -1 ) ) == "json" );
					if ( !from.empty() ) namedBy.emplace( uf::io::normalize( uf::io::resolveURI( said.as<uf::stl::string>(), root ) ), from );
				});
				else if ( key == "entities" && ext::json::isObject( value ) ) ext::json::forEach( value, [&]( const ext::json::Value& e ) { walk( e, root, from ); } );
				else strings( value, root );
			});
		};
		const auto jsonOf = [&]( const uf::stl::string& f ) {
			ext::json::Value json;
			if ( auto it = changed.find( f ); it != changed.end() ) ext::json::decode( json, it->second ); else json = ::fileJson( f );
			return json;
		};
		scene.process( [&]( uf::Entity* e ) {
			if ( const auto* made = uf::description::originOf( *e ) ) for ( const auto* layer : made->layers() ) if ( layer ) {
				if ( !layer->source.empty() ) reference( layer->source, "", "", true );
				walk( uf::description::toJson( *layer ), layer->source.empty() ? uf::stl::string() : uf::io::directory( layer->source ), "" );
			}
			if ( !uf::graph::instanceOf( *e ) ) return;
			for ( const auto& node : uf::graph::modelOf( *e ).nodes ) {
				if ( node.description ) walk( uf::description::toJson( *node.description ), "", "" );
			}
		});
		// (what a description it reads names in turn)
		uf::stl::unordered_set<uf::stl::string> walked;
		for ( bool more = true; more; ) {
			more = false;
			for ( const auto* list : { &files, &uses } ) for ( size_t i = 0; i < list->size(); ++i ) {
				const auto f = ( *list )[i];
				const bool json = uf::string::lowercase( uf::io::extension( f, -1 ) ) == "json" && !uf::io::filename( f ).starts_with( "graph." );
				if ( !json || !walked.insert( f ).second ) continue;
				walk( jsonOf( f ), uf::io::directory( f ), f );
				more = true;
			}
		}
		// a description as it goes into it (its bytes in a pack), a file as it is
		const auto write = [&]( const uf::stl::string& f, const uf::stl::string& path, uf::stl::string text ) {
			for ( const auto& [ written, now ] : renamed[f] ) text = uf::string::replace( text, "\"" + written + "\"", "\"" + now + "\"" );
			const bool json = uf::pack::nameOf( path ).format == uf::pack::Format::JSON;
			if ( !packed || !json ) return put( path, text.data(), text.size(), uf::pack::nameOf( path ).format );
			ext::json::Value said;
			ext::json::decode( said, text );
			// (one named as other than a description, its bytes where all of it reads as one: else a file of JSON a script reads)
			uf::description::Report report;
			const bool description = described.count( f ) || ( ext::json::isObject( said ) && !said.empty() && [&]{ uf::description::fromJson( said, f, "", &report ); return report.unclaimed.empty() && report.messages.empty(); }() );
			if ( !description ) return put( path, text.data(), text.size(), uf::pack::Format::JSON );
			const auto bytes = uf::description::streamOf( said, f );
			std::lock_guard<std::mutex> lock( collector->mutex );
			return collector->writer.put( path, bytes.data(), bytes.size(), uf::pack::Format::NATIVE );
		};
		const auto textOf = [&]( const uf::stl::string& f, uf::stl::string& text ) {
			if ( auto it = changed.find( f ); it != changed.end() ) { text = it->second; return true; }
			uf::stl::vector<uint8_t> bytes;
			if ( !uf::vfs::read( f, bytes ) ) { said.emplace_back( FMT_FORMAT( "{} could not be read", f ) ); return false; }
			text.assign( bytes.begin(), bytes.end() );
			return true;
		};
		size_t count = 0, models = 0, others = 0;
		for ( const auto& f : files ) if ( uf::stl::string text; textOf( f, text ) && write( f, f.substr( folder.size() ), text ) ) ++count;
		const auto descriptionOf = [&]( const uf::stl::string& uri ) {
			uf::stl::vector<std::shared_ptr<const uf::description::Description>> out;
			bool found = false;
			scene.process( [&]( uf::Entity* e ) {
				if ( found || !uf::graph::instanceOf( *e ) ) return;
				const auto sources = uf::graph::sourcesOf( e->as<uf::Object>() );
				if ( std::find( sources.begin(), sources.end(), uri ) != sources.end() ) { out = uf::graph::descriptionOf( e->as<uf::Object>() ); found = true; }
			});
			// (none spawned yet, a delayed asset's, or away with its region: what the file that loads it says, not the template's defaults)
			if ( !found ) if ( const auto file = namedBy.find( uri ); file != namedBy.end() ) out = uf::graph::descriptionOf( file->second );
			return out;
		};
		for ( const auto& at : ownModels ) {
			ext::json::Value with = exporter;
			with["pack"] = false;
			const auto relative = at.substr( folder.size() );
			if ( packed ) with["into"] = into + ::directoryOf( uf::asset::exportLayoutOf( "data://" + relative, false ) );
			else with["path"] = out + uf::asset::exportLayoutOf( "data://" + relative, true );
			if ( uf::graph::exportFrom( at, descriptionOf( at ), ::exporterOf( with ) ).empty() ) said.emplace_back( FMT_FORMAT( "{}: not exported", at ) ); else ++models;
		}
		// what else: with everything packed, in it as data/ lays out its export (a model exported, a file as it is); else one from a game's archives
		// written there in data/ (one in data/ is there already)
		for ( const auto& at : uses ) {
			const bool mounted = uf::vfs::layoutOf( at ).empty();
			if ( !everything && !mounted ) continue;
			const auto* loader = uf::asset::loaderOf( at );
			if ( loader && loader->type == uf::asset::Type::GRAPH ) {
				ext::json::Value with = exporter;
				with["pack"] = everything ? false : packed;
				if ( everything && packed ) with["into"] = into + ::directoryOf( uf::asset::exportLayoutOf( at, false ) );
				else with["path"] = everything ? out + uf::asset::exportLayoutOf( at, true ) : uf::asset::exportOf( at, true );
				const auto to = uf::graph::exportFrom( at, descriptionOf( at ), ::exporterOf( with ) );
				if ( to.empty() ) said.emplace_back( FMT_FORMAT( "{}: not exported", at ) );
				else { ++models; if ( !everything ) said.emplace_back( "  " + to ); }
				continue;
			}
			uf::stl::string text;
			if ( !textOf( at, text ) ) continue;
			if ( everything ) write( at, uf::asset::exportLayoutOf( at ), text );
			else {
				uf::io::write( uf::asset::exportOf( at ), text.data(), text.size() );
				said.emplace_back( "  " + uf::asset::exportOf( at ) );
			}
			++others;
		}

		uf::pack::Manifest manifest;
		manifest.name = name;
		manifest.kind = "scene";
		manifest.scene = files.front().substr( folder.size() );
		if ( !source.empty() ) manifest.root = "graph.json";
		if ( packed ) {
			const auto bytes = uf::pack::bytesOf( manifest );
			put( "pack.json", bytes.data(), bytes.size(), uf::pack::Format::NATIVE );
			uf::vfs::unmount( collecting );
			if ( !uf::pack::replace( file, collector->writer ) ) said.insert( said.begin(), FMT_FORMAT( "{} could not be written", file ) );
		} else {
			const auto text = uf::pack::jsonOf( manifest );
			put( "pack.json", text.data(), text.size(), uf::pack::Format::JSON );
		}
		said.insert( said.begin(), FMT_FORMAT( "{}: {} scene files{}, {} models, {} other files{}", file, count, source.empty() ? "" : ", its map", models, others, everything ? "" : " written to data/" ) );
		uf::stl::string result;
		for ( const auto& line : said ) result += ( result.empty() ? "" : "\n" ) + line;
		return result;
	}
	// the selection as a prefab of its own, entities/prefabs/<name>.pack (added as any prefab is: the Assets tab, `editor add`): its description as it is now
	// (its file's entry, an added one's, or its file's, with what was changed of it, and what is under it in its file), not where it is (what it names is said
	// where it is: a description's names are whole); and the models it loads exported as the Export tab does (each a file of its own, beside its source: the
	// prefab names them, it does not hold them)
	uf::stl::string exportPrefab( uf::stl::string folder = "ent://prefabs/" ) {
		if ( !folder.empty() && folder.back() != '/' ) folder += '/';
		auto* chosen = ::selection();
		auto& scene = uf::scene::getCurrentScene();
		if ( !chosen || chosen == &scene || chosen == ::entity || chosen == &scene.getPlayer() ) return "nothing to export: select what is to be a prefab";
		uf::Object* owner = NULL; int32_t index = -1;
		if ( ::nodeOf( *chosen, owner, index ) ) return FMT_FORMAT( "{} is not exported: it is a node of its graph", chosen->getName() );
		const auto key = ::keyOf( *chosen );
		const auto* origin = uf::description::originOf( *chosen );
		uf::description::Description prefab;
		uf::stl::string from, inFile;
		uf::stl::vector<uf::stl::string> at;
		if ( origin && origin->description && origin->description->source.empty() && ::entryOf( key.id, inFile, at ) ) {
			// one of a file's entities (an added one's too): its entry, and what is under it in its file as the prefab's own entities (those right under it
			// under the prefab)
			if ( at.size() != 1 ) return FMT_FORMAT( "{} is not exported: it is of its instance's prefab (export the instance)", chosen->getName() );
			prefab = *origin->description;
			prefab.parent = {};
			if ( const auto* file = uf::description::load( inFile ) ) {
				uf::stl::vector<uf::description::Id> under = { origin->description->id };
				for ( size_t n = 0; n < under.size(); ++n ) for ( const auto& e : file->entities ) {
					if ( e.parent != under[n] ) continue;
					auto& copy = prefab.entities.emplace_back( e );
					if ( n == 0 ) copy.parent = {};
					under.emplace_back( e.id );
				}
				std::stable_sort( prefab.entities.begin(), prefab.entities.end(), []( const uf::description::Description& a, const uf::description::Description& b ) { return a.id < b.id; } );
			}
			if ( origin->scope.empty() ) from = inFile;
		} else {
			from = chosen->getComponent<uf::ObjectBehavior::Metadata>().system.filename;
			const auto* said = from.empty() ? NULL : uf::description::load( from );
			if ( !said ) return FMT_FORMAT( "{} is not exported: it has no file (made by the game)", chosen->getName() );
			prefab = *said;
		}
		prefab.id = {};
		// (what was changed of it, as what holds it has it: a script's too)
		if ( auto it = ::edits.find( key ); it != ::edits.end() ) { ::carried( prefab, *chosen, it->second.sets() ); ::carried( prefab, *chosen, it->second.reset, false ); }
		prefab.transformSet = 0; // (where it is: where it is added)
		prefab.anchor = "";
		// its models, each a file of its own
		const auto exporter = ::exportSettings();
		const auto graph = uf::graph::descriptionOf( *chosen );
		uf::stl::vector<uf::stl::string> models;
		if ( uf::graph::instanceOf( *chosen ) ) for ( const auto& source : uf::graph::sourcesOf( *chosen ) ) {
			const auto to = uf::graph::exportFrom( source, graph, ::exporterOf( exporter ) );
			models.emplace_back( to.empty() ? FMT_FORMAT( "{} (not exported)", source ) : to );
		}
		// the prefab: one file, what loading it loads its root
		auto stem = ::stemOf( from.empty() ? chosen->getName() : from );
		const auto name = !prefab.name.empty() ? prefab.name : chosen->getName();
		if ( !name.empty() ) { stem = name; for ( auto& c : stem ) c = std::isalnum( (unsigned char) c ) || c == '-' ? (char) std::tolower( (unsigned char) c ) : '_'; }
		uf::pack::Writer writer;
		const auto file = folder + stem + ".pack";
		prefab.source = file + "/" + stem + ".json"; // (what is under it said from there)
		writer.add( stem + ".json", uf::description::toStream( prefab ), uf::pack::Format::NATIVE, uf::pack::Compression::NONE, "", uf::pack::flags::PREFAB );
		uf::pack::Manifest manifest;
		manifest.name = name;
		manifest.kind = "prefab";
		manifest.root = stem + ".json";
		writer.add( "pack.json", uf::pack::bytesOf( manifest ), uf::pack::Format::NATIVE );
		uf::io::mkdir( folder );
		if ( !writer.write( file ) ) return FMT_FORMAT( "{} could not be written", file );
		uf::stl::string out = FMT_FORMAT( "{} exported as {} (add it from the Assets tab, or `editor add {}`)", chosen->getName(), file, file );
		for ( const auto& m : models ) out += "\n  " + m;
		return out;
	}
	void syncExport() {
		::tableRows( ::exportRows, "export.settings", "exporter.", { "exporter.pack", "exporter.everything" } );
		if ( auto* p = ::widget<uf::gui::Label>( "export.result" ) ) p->text = ::exportResult;
		if ( auto* p = ::widget( "export.go" ) ) p->enabled = !::exportPending;
		// (done a frame after it is asked for: "exporting..." is drawn first)
		if ( ::exportPending ) {
			if ( ::exportResult == "exporting..." ) { ::exportResult = ::exportPending == 2 ? ::exportPrefab() : ::exportScene(); ::exportPending = 0; }
			else ::exportResult = "exporting...";
		}
	}

	// the Settings tab: the settings' blocks (uf::settings), a section a block and a row a property (as the inspector's), each set as `set` does: kept as the user's
	// (user.cfg), taken as its apply says (at once, the view or the renderer made again, at the next launch); what was changed is set once it is let go
	struct SettingRow { uint32_t id = 0, label = 0, reset = 0; uf::stl::string name; bool json = false; };
	struct { uf::stl::vector<SettingRow> rows; size_t signature = 0; uf::stl::string filter, result; uf::stl::map<uf::stl::string, ext::json::Value> pending; } settingsShown;
	uf::stl::string takesOf( uf::settings::Apply apply ) {
		switch ( apply ) {
			case uf::settings::Apply::VIEW: return "the view is made again";
			case uf::settings::Apply::RENDERER: return "the renderer is made again";
			case uf::settings::Apply::LAUNCH: return "it takes at the next launch";
			default: return "";
		}
	}
	void setSetting( const uf::stl::string& name, const ext::json::Value& value ) {
		const auto why = uf::settings::set( name, value );
		const auto* setting = uf::settings::find( name );
		const auto takes = setting ? ::takesOf( setting->apply ) : uf::stl::string();
		::settingsShown.result = !why.empty() ? "error: " + why : FMT_FORMAT( "{} = {}{}", name, uf::editor::dump( uf::settings::get( name ) ), takes.empty() ? "" : ": " + takes );
	}
	void settingRow( uf::gui::Panel& into, const uf::settings::Block& block, const uf::property::Property& property ) {
		using Kind = uf::property::Kind;
		const auto name = block.prefix.empty() ? property.name : block.prefix + "." + property.name;
		const auto value = uf::settings::get( name );
		const auto takes = ::takesOf( uf::settings::applyOf( property.changes ) );
		const auto tip = FMT_FORMAT( "{}{}{}: {}{}", property.description, property.description.empty() ? "" : " - ", name, property.codec->type, takes.empty() ? "" : " (" + takes + ")" );
		const auto reset = [name]{ uf::settings::reset( name ); ::settingsShown.result = FMT_FORMAT( "{} = {}: what ships", name, uf::editor::dump( uf::settings::get( name ) ) ); };
		auto* row = ::made( into, R"({ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "menu": [ "Reset to default" ] })" );
		row->tooltip = tip;
		row->on( "menu", [reset]( uf::gui::Panel&, const uf::gui::Event& ) { reset(); } );
		auto* column = ::made( *row, R"({ "dock": "left", "width": "45%" })" );
		auto* button = ::made( *column, R"({ "kind": "button", "text": "x", "dock": "right", "width": 22, "margin": [ 2, 3, 4, 3 ] })" );
		button->tooltip = "Back to what ships: " + uf::editor::dump( uf::settings::fallback( name ) );
		button->on( "click", [reset]( uf::gui::Panel&, const uf::gui::Event& ) { reset(); } );
		auto* label = (uf::gui::Label*) ::made( *column, R"({ "kind": "label", "dock": "fill", "clip": true })" );
		label->text = property.name;
		// (a list or an object, but numbers side by side: its JSON, set as Enter is pressed)
		const auto kind = property.codec->kind;
		const bool json = ( kind == Kind::LIST || kind == Kind::OTHER ) && !::numbersOf( value ) && ( ext::json::isObject( value ) || ext::json::isArray( value ) || ext::json::isNull( value ) ) && !ext::json::isArray( property.values );
		const char* event = "submit";
		auto* widget = json ? ::made( *row, R"({ "kind": "entry", "dock": "fill" })" ) : ::controlOf( *row, property, value, event );
		widget->name = "setting:" + name;
		if ( json ) ( (uf::gui::Entry*) widget )->text = ext::json::encode( value ); else ::display( *widget, value );
		::tipped( *widget, tip );
		if ( json ) widget->on( "submit", [name]( uf::gui::Panel& p, const uf::gui::Event& ) {
			ext::json::Value value;
			const auto text = ( (uf::gui::Entry&) p ).text;
			if ( !nlohmann::json::accept( text, true ) ) { ::settingsShown.result = "error: " + name + " is JSON"; return; }
			::setSetting( name, ext::json::decode( value, text ) );
		} );
		else if ( widget->kind == "dropdown" ) widget->on( "change", [name]( uf::gui::Panel& p, const uf::gui::Event& e ) {
			auto& items = ( (uf::gui::Dropdown&) p ).items;
			const int i = e.value.as<int>( -1 );
			if ( i >= 0 && i < (int) items.size() ) ::settingsShown.pending[name] = items[i];
		} );
		else if ( widget->kind != "label" ) widget->on( event, [name, kind]( uf::gui::Panel&, const uf::gui::Event& e ) {
			// (a JSON one's text is read as a line of user.cfg's is: JSON, else a word)
			uf::stl::string key; ext::json::Value value;
			if ( !( kind == Kind::OTHER && e.value.is<uf::stl::string>() && uf::settings::parse( "_ " + e.value.as<uf::stl::string>(), key, value ) ) ) value = e.value;
			::settingsShown.pending[name] = value;
		} );
		::settingsShown.rows.push_back( { widget->id, label->id, button->id, name, json } );
	}
	void syncSettings() {
		auto* list = ::widget( "settings.list" );
		auto* page = ::widget( "settingsPage" );
		auto* filter = ::widget<uf::gui::Entry>( "settings.filter" );
		if ( !list || !page || !filter || !page->visible ) return;
		auto& shown = ::settingsShown;
		// what was changed, once it is let go (a number dragged is set as it is dropped)
		if ( !::editing( list ) && !shown.pending.empty() ) {
			const auto pending = std::move( shown.pending );
			shown.pending.clear();
			for ( const auto& [ name, value ] : pending ) ::setSetting( name, value );
		}
		const auto blocks = uf::settings::blocks();
		size_t signature = std::hash<uf::stl::string>{}( filter->text );
		for ( const auto* block : blocks ) { ::mix( signature, (size_t) block->table ); ::mix( signature, (size_t) block->object ); }
		if ( signature != shown.signature && !::editing( list ) ) {
			shown.signature = signature;
			shown.rows.clear();
			list->clear();
			// a section a prefix (the blocks under it: a declared one is a block of its own), the menu's first in it
			uf::stl::map<uf::stl::string, uf::stl::vector<std::pair<const uf::settings::Block*, const uf::property::Property*>>> sections;
			for ( const auto* block : blocks ) for ( const auto& property : block->table->properties ) {
				const auto name = block->prefix.empty() ? property.name : block->prefix + "." + property.name;
				if ( filter->text.empty() || name.find( filter->text ) != uf::stl::string::npos ) sections[block->prefix].emplace_back( block, &property );
			}
			for ( auto& [ prefix, properties ] : sections ) {
				std::stable_partition( properties.begin(), properties.end(), []( const auto& p ) { return ( p.second->changes & uf::settings::MENU ) != 0; } );
				auto* section = (uf::gui::Section*) ::made( *list, R"({ "kind": "section", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ] })" );
				section->title = prefix.empty() ? uf::stl::string( "(settings)" ) : prefix;
				const auto& backend = properties.front().first->backend;
				section->tooltip = backend.empty() ? uf::stl::string() : FMT_FORMAT( "{}'s own: a change that makes the renderer again does so only while it draws", backend );
				const auto at = "settings:" + section->title;
				section->open = !filter->text.empty() || ::openPaths.count( at ) > 0;
				section->on( "change", [at]( uf::gui::Panel&, const uf::gui::Event& e ) { if ( e.value.as<bool>( false ) ) ::openPaths.insert( at ); else ::openPaths.erase( at ); } );
				for ( const auto& [ block, property ] : properties ) ::settingRow( *section, *block, *property );
				section->arrange();
			}
			list->arrange();
		}
		if ( auto* p = ::widget<uf::gui::Label>( "settings.result" ) ) p->text = shown.result;
		for ( const auto& row : shown.rows ) {
			const auto value = uf::settings::get( row.name );
			const bool fallen = value == uf::settings::fallback( row.name ) && !uf::settings::changed( row.name );
			if ( auto* p = uf::gui::find( row.label ) ) ( (uf::gui::Label*) p )->style.color = fallen ? uf::gui::skinOf( *p ).dim : pod::Vector4f{};
			if ( auto* p = uf::gui::find( row.reset ) ) p->visible = !fallen;
			auto* p = uf::gui::find( row.id );
			if ( !p || ::editing( p ) || shown.pending.count( row.name ) ) continue;
			if ( row.json ) ( (uf::gui::Entry*) p )->text = ext::json::encode( value );
			else ::display( *p, value );
		}
	}

	void buildGui() {
		::gui = new uf::gui::Root;
		::gui->panel = uf::gui::make( ::parsed( ::LAYOUT ) );
		const auto on = []( const char* name, const std::function<void()>& what ) { if ( auto* p = ::widget( name ) ) p->on( "click", [what]( uf::gui::Panel&, const uf::gui::Event& ) { what(); } ); };
		on( "play", []{ uf::physics::time::paused = !uf::physics::time::paused; uf::physics::time::steps = 0; } );
		on( "step", []{ ++uf::physics::time::steps; } );
		on( "save", []{ ::saveStatus = ::save(); } );
		on( "undo", []{ ::step( true ); } );
		on( "redo", []{ ::step( false ); } );
		on( "move", []{ ::gizmo.mode = uf::gizmo::Mode::MOVE; } );
		on( "rotate", []{ ::gizmo.mode = uf::gizmo::Mode::TURN; } );
		on( "scale", []{ ::gizmo.mode = uf::gizmo::Mode::SIZE; } );
		on( "space", []{ ::gizmo.space = ::gizmo.space == uf::gizmo::Space::WORLD ? uf::gizmo::Space::LOCAL : uf::gizmo::Space::WORLD; } );
		on( "look", []{ ::look = ::look == Look::SHAPE ? Look::OUTLINE : ::look == Look::OUTLINE ? Look::BOTH : Look::SHAPE; } );
		on( "add", []{ if ( auto* p = ::widget( "add" ) ) ::addMenu( *p, p->drawn ); } );
		const auto chooseUid = []( size_t uid ) {
			auto* e = uid ? uf::scene::getCurrentScene().findByUid( uid ) : NULL;
			::listed.chosen = uid; // (chosen here: not chosen again)
			::choose( e ? (uf::Object*) e : NULL );
		};
		if ( auto* p = ::widget( "entities" ) ) {
			p->on( "change", [chooseUid]( uf::gui::Panel&, const uf::gui::Event& e ) { chooseUid( e.value.as<size_t>( 0 ) ); } );
			p->on( "use", []( uf::gui::Panel&, const uf::gui::Event& ) { ::frame(); } ); // (twice: in sight)
			p->on( "menu", []( uf::gui::Panel&, const uf::gui::Event& e ) {
				auto* chosen = ::selection();
				const auto what = e.value.as<uf::stl::string>( "" );
				if ( !chosen ) return;
				if ( what == "Duplicate" ) ::saveStatus = ::duplicate( *chosen );
				else if ( what == "Delete" ) ::saveStatus = ::discard( *chosen );
				else if ( what == "Frame" ) ::frame();
				else if ( what == "Save as prefab" ) { ::exportPending = 2; ::exportResult = ""; }
			} );
		}
		if ( auto* p = ::widget( "found" ) ) p->on( "change", [chooseUid]( uf::gui::Panel& list, const uf::gui::Event& ) { chooseUid( list.get( "value" ).as<size_t>( 0 ) ); } );
		// (the Map tab's)
		on( "map.on", []{ ::mapMode( !::mapper.on ); } );
		on( "map.object", []{ ::mapMode( true ); ::mapElement( 0 ); } );
		on( "map.vertex", []{ ::mapMode( true ); ::mapElement( 1 ); } );
		on( "map.edge", []{ ::mapMode( true ); ::mapElement( 2 ); } );
		on( "map.face", []{ ::mapMode( true ); ::mapElement( 3 ); } );
		if ( auto* p = ::widget( "map.step" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::mapper.step = std::clamp( e.value.as<float>( ::mapper.step ), 1.0f / 64.0f, 64.0f ); } );
		if ( auto* p = ::widget( "map.amount" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::mapper.amount = std::max( 0.0f, e.value.as<float>( ::mapper.amount ) ); } );
		if ( auto* p = ::widget( "map.slices.u" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::mapper.slices[0] = std::max( 1u, e.value.as<uint32_t>( 2 ) ); } );
		if ( auto* p = ::widget( "map.slices.v" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::mapper.slices[1] = std::max( 1u, e.value.as<uint32_t>( 2 ) ); } );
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
		for ( const char* field : { "scale.u", "scale.v", "offset.u", "offset.v" } ) if ( auto* p = ::widget( FMT_FORMAT( "map.texture.{}", field ).c_str() ) ) p->on( "change", [field]( uf::gui::Panel&, const uf::gui::Event& e ) {
			static const uf::stl::string merges[] = { "texture.scale.u", "texture.scale.v", "texture.offset.u", "texture.offset.v" };
			const auto name = FMT_FORMAT( "texture.{}", field );
			const auto* merge = std::find( std::begin( merges ), std::end( merges ), name );
			::saveStatus = ::mapShapeOp( name, {}, e.value.as<float>( 0 ), merge->c_str() );
		} );
		if ( auto* p = ::widget( "map.lock" ) ) p->on( "change", []( uf::gui::Panel& box, const uf::gui::Event& ) { ::mapper.lock = ( (uf::gui::Checkbox&) box ).checked; } );
		on( "map.brush", []{ ::mapMode( true ); ::mapper.brush.on = !::mapper.brush.on; } );
		on( "map.blend", []{ ::saveStatus = ::mapShapeOp( "blend", {}, ::mapper.brush.weight ); } );
		if ( auto* p = ::widget( "map.brush.weight" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::mapper.brush.weight = std::clamp( e.value.as<float>( 1 ), 0.0f, 1.0f ); } );
		if ( auto* p = ::widget( "map.brush.radius" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::mapper.brush.radius = std::max( 0.01f, e.value.as<float>( 1 ) ); } );
		if ( auto* p = ::widget( "map.brush.strength" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::mapper.brush.strength = std::clamp( e.value.as<float>( 0.2f ), 0.0f, 1.0f ); } );
		on( "map.convert", []{ if ( auto* selected = ::selection() ) ::saveStatus = ::mapConvert( *selected ); } );
		on( "map.flip", []{ if ( const auto id = ::mapTarget() ) ::saveStatus = ::meshVerb( { "mesh", "flip", std::to_string( id ) } ); } );
		on( "export.go", []{ ::exportPending = 1; } );
		if ( auto* p = ::widget( "stream.world" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { const int i = e.value.as<int>( 0 ); if ( 0 <= i && i < 3 ) ::setStream( "stream", ::streamValue( ::STREAM_WORLD[i] ) ); } );
		if ( auto* p = ::widget( "stream.policy" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { const int i = e.value.as<int>( 0 ); if ( 0 <= i && i < 5 ) { ext::json::Value v; v = uf::stl::string( ::STREAM_POLICIES[i] ); ::setStream( "policy", v ); } } );
		if ( auto* p = ::widget( "stream.load" ) ) p->on( "change", []( uf::gui::Panel&, const uf::gui::Event& e ) { ::setStream( "load", e.value ); } );
		if ( auto* p = ::widget( "stream.despawn" ) ) p->on( "change", []( uf::gui::Panel& box, const uf::gui::Event& ) { ext::json::Value v; v = ( (uf::gui::Checkbox&) box ).checked; ::setStream( "despawn", v ); } );
		on( "bake.go", []{ ::baking.result = ::bake(); } );
		for ( size_t axis = 0; axis < 3; ++axis ) if ( auto* p = ::widget( FMT_FORMAT( "bake.grid.{}", "xyz"[axis] ).c_str() ) ) p->on( "change", [axis]( uf::gui::Panel&, const uf::gui::Event& e ) { ::setGrid( axis, e.value.as<uint32_t>( 1 ) ); } );
		const auto addChosen = []{ if ( auto* list = ::widget( "assets.list" ) ) { const auto uri = list->get( "value" ).as<uf::stl::string>( "" ); if ( !uri.empty() ) ::saveStatus = ::addAsset( uri ); } };
		on( "assets.add", addChosen );
		if ( auto* p = ::widget( "assets.list" ) ) p->on( "use", [addChosen]( uf::gui::Panel&, const uf::gui::Event& ) { addChosen(); } );
		// (a material chosen in the Materials is the material editor's: the Materials tab's first section)
		if ( auto* p = ::widget( "assets.list" ) ) p->on( "change", []( uf::gui::Panel& list, const uf::gui::Event& ) {
			if ( ::assets.kind != 3 ) return;
			const auto uri = list.get( "value" ).as<uf::stl::string>( "" );
			if ( !uri.empty() ) ::openMaterialAsset( uri );
		} );
		on( "bake.reload", []{
			ext::json::Value payload;
			payload["scene"] = ::sceneName();
			::baking.reload = false;
			::gridChanged = false;
			::baking.result.clear();
			uf::hooks.call( "game:Scene.Load", payload );
		} );
	}
	// the Map tab: Mapping mode, what a click picks, the grid, the amount, and what can be done to what is chosen
	void syncMap() {
		const auto press = uf::gui::skin().press;
		if ( auto* p = ::widget( "map.on" ) ) { p->ground = ::mapper.on ? press : pod::Vector4f{}; p->set( "text", ext::json::Value( ::mapper.on ? "Mapping (on)" : "Mapping (off)" ) ); }
		const char* modes[] = { "map.object", "map.vertex", "map.edge", "map.face" };
		for ( int i = 0; i < 4; ++i ) if ( auto* p = ::widget( modes[i] ) ) p->ground = ::mapper.on && ::mapper.element == i ? press : pod::Vector4f{};
		const auto show = []( const char* name, double value ) { if ( auto* p = ::widget<uf::gui::Number>( name ) ) if ( !p->held && !p->typing() && p->value != value ) p->to( value, false ); };
		show( "map.step", ::mapper.step ); show( "map.amount", ::mapper.amount ); show( "map.slices.u", ::mapper.slices[0] ); show( "map.slices.v", ::mapper.slices[1] );
		const int element = ::mapper.on ? ::mapper.element : -1;
		const size_t chosen = ::mapper.on && ::mapper.element ? ::mapper.chosen.size() : 0;
		const auto enable = []( const char* name, bool on ) { if ( auto* p = ::widget( name ) ) p->enabled = on; };
		for ( const char* name : { "map.push", "map.inset", "map.thicken", "map.slice", "map.grow", "map.shrink" } ) enable( name, element == 3 && chosen );
		enable( "map.combine", element == 3 && chosen >= 2 );
		const bool faces = element == 3 && chosen;
		for ( const char* name : { "map.texture.scale.u", "map.texture.scale.v", "map.texture.offset.u", "map.texture.offset.v", "map.texture.fit", "map.texture.left", "map.texture.right", "map.texture.top", "map.texture.bottom", "map.texture.center", "map.texture.world", "map.texture.face", "map.texture.left15", "map.texture.right15" } ) enable( name, faces );
		enable( "map.texture.wrap", faces && chosen >= 2 );
		if ( auto* p = ::widget<uf::gui::Checkbox>( "map.lock" ) ) p->checked = ::mapper.lock;
		if ( auto* p = ::widget( "map.brush" ) ) p->ground = ::mapper.on && ::mapper.brush.on ? press : pod::Vector4f{};
		enable( "map.blend", ( element == 1 || element == 3 ) && chosen );
		show( "map.brush.weight", ::mapper.brush.weight ); show( "map.brush.radius", ::mapper.brush.radius ); show( "map.brush.strength", ::mapper.brush.strength );
		if ( faces ) if ( const auto* object = uf::geom::find( ::mapper.geom, ::mapper.picked ) ) {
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
		const bool two = ::mapper.previous && ::mapper.current && ::mapper.previous != ::mapper.current && uf::geom::find( ::mapper.geom, ::mapper.previous ) && uf::geom::find( ::mapper.geom, ::mapper.current );
		for ( const char* name : { "map.union", "map.subtract", "map.intersect" } ) enable( name, two );
		{
			uf::Object* owner = NULL; int32_t index = -1;
			auto* selected = ::selection();
			enable( "map.convert", selected && ( uf::graph::instanceOf( *selected ) || ( ::nodeOf( *selected, owner, index ) && owner && uf::graph::instanceOf( *owner ) ) ) );
		}
		if ( auto* p = ::widget<uf::gui::Label>( "map.status" ) ) {
			const char* names[] = { "objects", "vertices", "edges", "faces" };
			p->text = ::mapper.on ? FMT_FORMAT( "Picking {}; {} chosen of object {}", names[std::clamp( ::mapper.element, 0, 3 )], chosen, chosen ? ::mapper.picked : 0 ) : uf::stl::string( "Mapping is off (M)" );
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
	}

	uf::stl::string status() {
		const auto eye = uf::editor::transformOf( ::orbit ).position;
		auto* chosen = ::selection();
		return FMT_FORMAT( "editing={} paused={} steps={} sim={:.3f} eye={:.2f},{:.2f},{:.2f} pivot={:.2f},{:.2f},{:.2f} yaw={:.1f} pitch={:.1f} distance={:.2f} unsaved={} undo={} redo={} gizmo={}{} hovered={} held={} look={} outlined={} selected={}:{}", uf::editor::editing(), uf::physics::time::paused, uf::physics::time::steps, uf::physics::time::current,
			eye.x, eye.y, eye.z, ::orbit.pivot.x, ::orbit.pivot.y, ::orbit.pivot.z, ::orbit.yaw * 180.0f / PI, ::orbit.pitch * 180.0f / PI, ::orbit.distance, ::toSave(), ::undos.size(), ::redos.size(), ::gizmo.mode == uf::gizmo::Mode::MOVE ? "move" : ::gizmo.mode == uf::gizmo::Mode::TURN ? "rotate" : "scale", ::gizmo.space == uf::gizmo::Space::WORLD ? "" : ",local", ::gizmo.hovered, chosen && uf::graph::holding( *chosen ), ::nameOf( ::look ), ::outlined, chosen ? chosen->getUid() : 0, chosen ? chosen->getName() : uf::stl::string( "" ) );
	}
	// a scene loaded: what was kept of the one before let go (what was changed, added and taken out, its history, the entities found by ID, the map as it was
	// being mapped), not to be done to the new one's entities of the same IDs; how the mapper maps kept
	void forgetScene() {
		::open = false;
		::pending = {};
		::edits.clear();
		::added.clear();
		::removed.clear();
		::undos.clear();
		::redos.clear();
		::found.clear();
		if ( !::mapper.file.empty() ) uf::geom::hold( ::mapper.file, NULL );
		Mapper fresh;
		fresh.on = ::mapper.on; fresh.step = ::mapper.step; fresh.material = ::mapper.material; fresh.color = ::mapper.color; fresh.element = ::mapper.element; fresh.amount = ::mapper.amount; fresh.lock = ::mapper.lock;
		fresh.brush.on = ::mapper.brush.on; fresh.brush.weight = ::mapper.brush.weight; fresh.brush.radius = ::mapper.brush.radius; fresh.brush.strength = ::mapper.brush.strength;
		std::copy( std::begin( ::mapper.slices ), std::end( ::mapper.slices ), std::begin( fresh.slices ) );
		::mapper = std::move( fresh );
	}
}

bool uf::editor::editing() { return ::looking.load() != NULL; }
uf::Object* uf::editor::camera() { return ::looking.load(); }

void uf::editor::open( bool on ) {
	if ( on == editing() ) return;
	if ( !on ) {
		::looking = NULL;
		::outlined = ::outline( NULL );
		uf::physics::time::paused = false;
		uf::physics::time::steps = 0;
		if ( ::gui ) uf::gui::detach( *::gui );
		return;
	}
	if ( uf::scene::scenes.empty() ) return;
	auto& scene = uf::scene::getCurrentScene();
	if ( !::entity ) {
		::entity = new uf::Object;
		::entity->setName( "Editor" );
		::entity->setUid();
	}
	// from where the player looks, at what it looks at
	auto& player = scene.getPlayer();
	pod::Transform<> eye = {};
	if ( player.hasComponent<uf::Camera>() ) eye = uf::transform::flatten( player.getComponent<uf::Camera>().getTransform() );
	else if ( player.hasComponent<pod::Transform<>>() ) eye = uf::transform::flatten( player.getComponent<pod::Transform<>>() );
	if ( uf::property::find( player, "camera.settings.fov" ).binding ) {
		::lens.fov = uf::property::get( player, "camera.settings.fov" ).as<float>( ::lens.fov * 180.0f / PI ) * PI / 180.0f;
		::lens.clip = uf::vector::decode( uf::property::get( player, "camera.settings.clip" ), ::lens.clip );
	}
	const auto forward = uf::transform::axes( eye ).forward;
	float distance = 5.0f;
	if ( scene.hasComponent<pod::World>() ) {
		const pod::PhysicsBody* self = player.hasComponent<pod::PhysicsBody>() ? &player.getComponent<pod::PhysicsBody>() : NULL; // (the eye is in it)
		const auto hit = uf::physics::rayCast( pod::Ray{ eye.position, forward }, uf::physics::getWorld(), self, 64.0f, ::CLICKED ); // (on what it sees)
		if ( hit.hit ) distance = std::clamp( hit.contact.penetration, 1.0f, 64.0f );
	}
	::orbit = uf::editor::orbitOf( eye.position, forward, distance );
	::place();
	::drag = Drag::NONE;
	::mouseSeen = false;
	::looking = ::entity;
	uf::physics::time::paused = true;
	uf::physics::time::steps = 0;
	::syncGui();
	uf::gui::attach( *::gui );
}

void uf::editor::initialize() {
	::lookOf( ::editorSettings.selection );
	// a scene loaded: what was kept of the one before let go; while it is paused, it runs (what it loads after a delay waits on the clock: the player's model)
	uf::hooks.addHook( "game:Scene.Load", []( ext::json::Value& ){
		::forgetScene();
		if ( uf::editor::editing() ) { uf::physics::time::paused = false; uf::physics::time::steps = 0; }
	} );
	uf::console::registerCommand( "editor", "Scene editor (F1): editor [on|off|toggle] | play | pause | step [n] | view front|back|left|right|top|bottom | orbit <yaw> <pitch> (degrees) | zoom <factor> | select <uid> | pick <x> <y> (pixels) | project <uid>|<x> <y> <z> | frame | pivot <x> <y> <z> | get <path> | set <path> <json> | reset <path> (to inherited) | revert | save | export | export base (Dreamcast data/) | export prefab [folder] | material [open <path>|new <pack> [map.<slot>=<image>] [size=<m>] [<field>=<value>]|set <key>=<value> ...|write [path]] | mesh [status|on|off|new|block|box|room <x0> <y0> <z0> <x1> <y1> <z1>|move <id> <x> <y> <z>|paint <id> <face|all> [material]|color <id|all> <r> <g> <b> [a]|flip|duplicate|delete <id>|start [x y z]|list|step <m>|material <path>|tint <r> <g> <b> [a]|element vertex|edge|face|object|select <id> vertex|edge|face [index ...]|extrude|nudge <x> <y> <z>|split [t]|merge|collapse|connect|dissolve|remove|loop|ring|grow|shrink|combine|push|inset|bevel|thicken [m]|bridge|slice [u] [v]|amount <m>|cut x|y|z|mirror x|y|z|clip|mirror <x> <y> <z> <nx> <ny> <nz> [keep]|polygon <y> <height> <x> <z> ...|walls open|closed <y> <height> <x> <z> ...|boolean union|subtract|intersect <id> <other id>|convert [uid]|texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>|lock on|off|brush [on|off|weight|radius|strength <value>]|dab <x> <y> <z> [weight]|blend <weight>] (mapper) | bake (lightmaps, probes) | probes (from lightmaps) | grid <x> <y> <z> (bake cells) | stream world auto|on|off, policy <name>, load <metres>, despawn on|off | undo | redo | add <name|file> (at the pivot) | duplicate | delete | gizmo move|rotate|scale|world|local | selection shape|outline|both", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
		const uf::stl::string verb = arguments.empty() ? "" : arguments[0];
		if ( verb == "on" || verb == "off" || verb == "toggle" ) uf::editor::open( verb == "toggle" ? !uf::editor::editing() : verb == "on" );
		else if ( !verb.empty() && !uf::editor::editing() ) return "error: not editing (editor on)";
		else if ( verb == "play" ) { uf::physics::time::paused = false; uf::physics::time::steps = 0; }
		else if ( verb == "pause" ) uf::physics::time::paused = true;
		else if ( verb == "step" ) { uf::physics::time::paused = true; uf::physics::time::steps += arguments.size() > 1 ? std::max( 1, std::atoi( arguments[1].c_str() ) ) : 1; }
		else if ( verb == "view" ) {
			const uf::stl::string side = arguments.size() > 1 ? arguments[1] : "";
			if ( side == "ortho" || side == "perspective" || side == "toggle" ) ::lens.ortho = side == "toggle" ? !::lens.ortho : side == "ortho";
			else if ( side.empty() || !::view( side ) ) return "invalid invocation: editor view front|back|left|right|top|bottom|ortho|perspective|toggle";
		}
		else if ( verb == "orbit" && arguments.size() >= 3 ) { ::orbit.yaw += (float) std::atof( arguments[1].c_str() ) * PI / 180.0f; ::orbit.pitch = std::clamp( ::orbit.pitch + (float) std::atof( arguments[2].c_str() ) * PI / 180.0f, -PITCH, PITCH ); }
		else if ( verb == "zoom" && arguments.size() >= 2 ) ::orbit.distance *= (float) std::atof( arguments[1].c_str() );
		else if ( verb == "select" && arguments.size() >= 2 ) {
			::choose( ::byUid( std::atoi( arguments[1].c_str() ) ) ); // (the scene too: its tables are the Bake and Export tabs')
		}
		else if ( verb == "frame" ) ::frame();
		// where the selection's handles are in the window (to drag them): an arm's point at 0.6 of it and its tip, a ring's points at 45 and 90 degrees
		else if ( verb == "handles" ) {
			// (in an element mode: what is chosen of the map's)
			auto* chosen = ::selection();
			pod::Transform<> world;
			const bool elements = ::mapper.on && ::mapper.element;
			if ( elements ? !::elementPivot( world ) : !chosen || !chosen->hasComponent<pod::Transform<>>() ) return "error: nothing to handle";
			if ( !elements ) world = ::worldOf( *chosen );
			const auto view = ::view();
			const float arm = ::gizmo.length * view.pixel( world.position );
			const bool own = ::gizmo.mode == uf::gizmo::Mode::SIZE || ::gizmo.space == uf::gizmo::Space::LOCAL;
			auto axis = [&]( int i ) { const pod::Vector3f e[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }; return own ? uf::quaternion::rotate( world.orientation, e[i] ) : e[i]; };
			uf::stl::string out;
			const char* names[3] = { "x", "y", "z" };
			for ( int i = 0; i < 3; ++i ) {
				pod::Vector3f a, b;
				if ( ::gizmo.mode == uf::gizmo::Mode::TURN ) {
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
			if ( what == "move" ) ::gizmo.mode = uf::gizmo::Mode::MOVE;
			else if ( what == "rotate" ) ::gizmo.mode = uf::gizmo::Mode::TURN;
			else if ( what == "scale" ) ::gizmo.mode = uf::gizmo::Mode::SIZE;
			else if ( what == "world" || what == "local" ) ::gizmo.space = what == "world" ? uf::gizmo::Space::WORLD : uf::gizmo::Space::LOCAL;
			else return "invalid invocation: editor gizmo move|rotate|scale|world|local";
		}
		else if ( verb == "selection" ) { if ( arguments.size() < 2 || !::lookOf( arguments[1] ) ) return "invalid invocation: editor selection shape|outline|both"; }
		else if ( verb == "save" ) return ( ::saveStatus = ::save() );
		else if ( verb == "stream" && arguments.size() >= 3 ) {
			// (what the Stream tab sets: world auto|on|off, policy <name>, load <metres>, despawn on|off)
			const auto& key = arguments[1];
			ext::json::Value v;
			if ( key == "world" ) ::setStream( "stream", ::streamValue( arguments[2] ) );
			else if ( key == "policy" ) { v = arguments[2]; ::setStream( "policy", v ); }
			else if ( key == "load" ) { v = (float) std::atof( arguments[2].c_str() ); ::setStream( "load", v ); }
			else if ( key == "despawn" ) { v = arguments[2] == "on"; ::setStream( "despawn", v ); }
			else return "invalid invocation: editor stream world auto|on|off | policy <name> | load <metres> | despawn on|off";
			return uf::editor::dump( ::streamSettings() );
		}
		else if ( verb == "bake" ) return ( ::baking.result = ::bake() );
		else if ( verb == "probes" ) return ( ::baking.result = ::probes() );
		else if ( verb == "grid" && arguments.size() >= 4 ) {
			auto* owner = ::bakeTarget();
			if ( !owner ) return "error: no model to cut";
			for ( size_t axis = 0; axis < 3; ++axis ) ::setGrid( axis, (uint32_t) std::max( 1, std::atoi( arguments[1 + axis].c_str() ) ) );
			const auto grid = ::gridOf( *owner );
			return FMT_FORMAT( "{}: a grid of {} x {} x {}, read when the scene is loaded again", owner->getName(), grid.x, grid.y, grid.z );
		}
		else if ( verb == "mesh" ) return ::meshVerb( arguments );
		// the material editor's: `material` (what is open), `material open <path>`, `material new <pack> [key=value ...]`, `material set key=value ...`, `material write [path]`
		else if ( verb == "material" ) {
			const auto sub = arguments.size() > 1 ? arguments[1] : uf::stl::string( "" );
			if ( sub.empty() ) return ::materialAssetSaid();
			if ( sub == "open" && arguments.size() > 2 ) return ::openMaterialAsset( arguments[2] );
			if ( sub == "new" && arguments.size() > 2 ) return ( ::saveStatus = ::newMaterialAsset( arguments[2], uf::stl::vector<uf::stl::string>( arguments.begin() + 3, arguments.end() ) ) );
			if ( sub == "set" && arguments.size() > 2 ) {
				uf::stl::string said;
				for ( size_t i = 2; i < arguments.size(); ++i ) {
					const auto at = arguments[i].find( '=' );
					if ( at == uf::stl::string::npos ) return FMT_FORMAT( "error: {} is not key=value", arguments[i] );
					said = ::setMaterialAsset( arguments[i].substr( 0, at ), arguments[i].substr( at + 1 ) );
					if ( said.starts_with( "error" ) ) return said;
				}
				return said;
			}
			if ( sub == "write" ) return ( ::saveStatus = ::writeMaterialAsset( arguments.size() > 2 ? arguments[2] : uf::stl::string( "" ) ) );
			return "invalid invocation: editor material [open <path> | new <pack> [map.<slot>=<image>] [size=<m>[,<v>]] [<field>=<value>] ... | set <key>=<value> ... | write [path]]";
		}
		else if ( verb == "export" ) return ( ::exportResult = arguments.size() > 1 && arguments[1] == "base" ? ::convertBase() : arguments.size() > 1 && arguments[1] == "prefab" ? ( arguments.size() > 2 ? ::exportPrefab( arguments[2] ) : ::exportPrefab() ) : ::exportScene() );
		else if ( verb == "add" && arguments.size() >= 2 ) {
			// one of engine.editor.add's by its name, or a file
			const auto list = ::editorSettings.add;
			uf::stl::string name;
			for ( size_t i = 1; i < arguments.size(); ++i ) name += ( name.empty() ? "" : " " ) + arguments[i];
			ext::json::Value item;
			if ( ext::json::isArray( list ) ) ext::json::forEach( list, [&]( const ext::json::Value& entry ) { if ( entry["name"].as<uf::stl::string>( "" ) == name ) item = entry; } );
			// (a model's file added as the Assets tab adds one: not a description)
			if ( ext::json::isNull( item ) ) {
				if ( const auto* loader = uf::asset::loaderOf( name ); loader && loader->type == uf::asset::Type::GRAPH ) return ( ::saveStatus = ::addModel( name, false ) );
				item["file"] = name;
			}
			return ( ::saveStatus = ::addTemplate( item ) );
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
			if ( verb == "revert" ) { ::reverted( *chosen ); return "reverted"; }
			// a property back to what is under it (its key taken out of what it is written into): as its row's Reset to default
			if ( verb == "reset" ) {
				if ( arguments.size() < 2 ) return "invalid invocation: editor reset <path> (a property's: metadata/light/power)";
				auto path = ::pathOf( arguments[1] );
				if ( path.size() < 2 || path[0] != "metadata" ) return "error: reset a property (metadata/<its name>)";
				path.erase( path.begin() );
				const auto [ name, depth ] = ::declaredOf( *chosen, path );
				const auto bound = depth == path.size() ? uf::property::find( *chosen, name ) : uf::property::Bound{};
				if ( !bound.binding || !bound.property ) return "error: " + arguments[1] + " is not a property of it";
				::resetTo( *chosen, path, name );
				::commit();
				return uf::editor::dump( ::get( *chosen, ::pathOf( arguments[1] ) ) );
			}
			if ( arguments.size() < 2 ) return "invalid invocation: editor get <path> | editor set <path> <json> (path: transform/position, metadata/light/power, ...)";
			const auto path = ::pathOf( arguments[1] );
			if ( verb == "get" ) return uf::editor::dump( ::get( *chosen, path ) );
			uf::stl::string text;
			for ( size_t i = 2; i < arguments.size(); ++i ) text += ( i > 2 ? " " : "" ) + arguments[i];
			if ( !ext::json::Value::accept( text ) ) return "error: not JSON: " + text;
			ext::json::Value value;
			ext::json::decode( value, text );
			if ( !::set( *chosen, path, value ) ) return "error: cannot set " + arguments[1];
			return uf::editor::dump( ::get( *chosen, path ) );
		}
		else if ( verb == "pivot" && arguments.size() >= 4 ) ::orbit.pivot = { (float) std::atof( arguments[1].c_str() ), (float) std::atof( arguments[2].c_str() ), (float) std::atof( arguments[3].c_str() ) };
		else if ( verb == "pick" && arguments.size() >= 3 ) ::choose( ::pick( { std::atoi( arguments[1].c_str() ), std::atoi( arguments[2].c_str() ) } ) );
		// where the camera's matrices put an entity in the window (to click it)
		else if ( verb == "project" && arguments.size() >= 2 ) {
			// (an entity, or a point: x y z)
			pod::Vector3f position;
			if ( arguments.size() >= 4 ) position = { (float) std::atof( arguments[1].c_str() ), (float) std::atof( arguments[2].c_str() ), (float) std::atof( arguments[3].c_str() ) };
			else {
				auto* entity = uf::scene::getCurrentScene().findByUid( std::atoi( arguments[1].c_str() ) );
				if ( !entity || !entity->hasComponent<pod::Transform<>>() ) return "error: no such entity";
				position = uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position;
				if ( entity->hasComponent<pod::PhysicsBody>() ) { const auto bounds = impl::computeAABB( entity->getComponent<pod::PhysicsBody>() ); position = ( bounds.min + bounds.max ) * 0.5f; }
			}
			auto& camera = ::entity->getComponent<uf::Camera>();
			auto clip = uf::matrix::multiply( uf::matrix::multiply( camera.getProjection(), camera.getView() ), pod::Vector4f{ position.x, position.y, position.z, 1.0f }, true );
			clip.y = -clip.y; // (the engine's clip space has y up, the window's pixels go down)
			const auto size = ::viewport();
			return FMT_FORMAT( "at {} {} ndc {:.3f} {:.3f} depth {:.4f}", (int) ( ( clip.x + 1.0f ) * 0.5f * size.x ), (int) ( ( clip.y + 1.0f ) * 0.5f * size.y ), clip.x, clip.y, clip.z );
		}
		else if ( !verb.empty() ) return "invalid invocation: editor [on|off|toggle] | material ... | mesh ... | play | pause | step [n] | view <side> | orbit <yaw> <pitch> | zoom <factor> | select <uid> | pick <x> <y> | project <uid>|<x> <y> <z> | frame | pivot <x> <y> <z> | get <path> | set <path> <json> | revert | save | undo | redo | gizmo move|rotate|scale|world|local | selection shape|outline|both";
		if ( uf::editor::editing() ) ::place();
		return ::status();
	});
}
void uf::editor::tick() {
	if ( ::pressed( uf::inputs::kbm::states::F1 ) && uf::editor::enabled ) uf::editor::open( !uf::editor::editing() );
	if ( !uf::editor::editing() ) return;
	if ( uf::scene::scenes.empty() ) return;
	::findJoints();
	::findSkeleton();
	::control();
	::place();
	::grid();
	::marks();
	::mapTick();
	::drawSkeleton();
	::syncGui();
	// the handles over the selection (in an element mode, over what is chosen of it), in the Gui's pixels
	const float toGui = (float) uf::renderer::settings::width / ::viewport().x / uf::gui::scale();
	pod::Transform<> pivot;
	if ( ::mapper.on && ::mapper.element ) { if ( ::elementPivot( pivot ) ) uf::gizmo::draw( ::gizmo, ::view(), pivot, toGui ); }
	else if ( auto* chosen = ::selection(); chosen && chosen->hasComponent<pod::Transform<>>() ) uf::gizmo::draw( ::gizmo, ::view(), ::worldOf( *chosen ), toGui );
}
void uf::editor::terminate() {
	uf::editor::open( false );
	delete ::entity;
	::entity = NULL;
	if ( ::gui ) { uf::gui::detach( *::gui ); delete ::gui->panel; ::gui->panel = NULL; delete ::gui; ::gui = NULL; }
}
#else
bool uf::editor::editing() { return false; }
uf::Object* uf::editor::camera() { return NULL; }
void uf::editor::open( bool ) {}
void uf::editor::initialize() {}
void uf::editor::tick() {}
void uf::editor::terminate() {}
#endif
