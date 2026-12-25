#include "common.h"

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
// the editor's state, its camera and keys, the selection, and the engine's entry points
namespace limen::editor::internal {
	limen::Object* cameraEntity = NULL;
	std::atomic<limen::Object*> looking{ NULL }; // the camera while editing
	limen::editor::Orbit orbit;
	Lens lens;
	float reach() { return ::lens.clip.y > 0.0f ? ::lens.clip.y : 4096.0f; } // how far a pick or a zoom goes

	enum class Drag { NONE, ORBIT, PAN, ZOOM } drag = Drag::NONE;
	limen::gizmo::Gizmo gizmo;
	pod::Vector2i mouseAt = {};
	bool mouseSeen = false;
	pod::Vector2i warped = {};
	limen::stl::unordered_map<const void*, bool> held;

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
	// a metadata path as a dotted property name
	limen::stl::string dotted( const limen::stl::vector<limen::stl::string>& path ) { limen::stl::string out; for ( const auto& k : path ) out += ( out.empty() ? "" : "." ) + k; return out; }
	limen::stl::string saveStatus;
	limen::gui::Root* gui = NULL;
	Mapper mapper;
	const char* pageToShow = NULL;
	const char* inspectToShow = NULL;

	// Blender's controls: middle drag orbits, Shift pans, Ctrl or the wheel zooms; numpad 1, 3, 7 front, right, top (Ctrl: opposite), 2 4 6 8 turn 15 degrees.
	// Holding the right button flies, as Unreal's and Unity's: the mouse looks, W A S D move, Q and E go down and up, Shift is faster, the wheel sets
	// the speed; letting go orbits about the point as far ahead as before. A right click that did not fly drops the mapper's tool.
	struct { bool held = false, flew = false; float speed = 4.0f; } fly;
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

		// flying: from a right press on the world until its release
		bool rightClick = false;
		if ( Mouse2 && !::fly.held && !panel && ::drag == Drag::NONE ) { ::fly.held = true; ::fly.flew = false; }
		else if ( !Mouse2 && ::fly.held ) { ::fly.held = false; rightClick = !::fly.flew; }
		const bool typing = limen::inputs::focused();
		if ( ::fly.held ) {
			const pod::Vector3f eye = limen::editor::transformOf( ::orbit ).position;
			if ( moved.x || moved.y ) {
				::fly.flew = true;
				::orbit.yaw -= moved.x * 0.004f;
				::orbit.pitch = std::clamp( ::orbit.pitch + moved.y * 0.004f, -PITCH, PITCH );
			}
			const auto axes = limen::transform::axes( limen::editor::transformOf( ::orbit ) );
			pod::Vector3f go = {};
			if ( !typing ) {
				if ( W ) go += axes.forward;
				if ( S ) go -= axes.forward;
				if ( D ) go += axes.right;
				if ( A ) go -= axes.right;
				if ( E ) go.y += 1.0f;
				if ( Q ) go.y -= 1.0f;
			}
			if ( MouseWheel != 0 ) ::fly.speed = std::clamp( ::fly.speed * std::pow( 1.25f, MouseWheel / 120.0f ), 0.25f, 256.0f );
			pod::Vector3f to = eye;
			if ( limen::vector::dot( go, go ) > 0.0f ) {
				::fly.flew = true;
				to = eye + limen::vector::normalize( go ) * ( ::fly.speed * ( shift ? 4.0f : 1.0f ) * std::min( limen::time::delta, 0.1f ) );
			}
			// the eye stays where it flew; the pivot is as far ahead as it was
			::orbit = limen::editor::orbitOf( to, axes.forward, ::orbit.distance );
			// the keys flown with are not presses for what they do otherwise once the button is let go
			for ( const auto* key : { &W, &A, &S, &D, &Q, &E } ) ::pressed( *key );
		}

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
		// as Blender's, a drag (and a flight) wraps the mouse round the window's edges; the jump is not a move
		if ( ::drag != Drag::NONE || ::fly.held ) { const auto jump = limen::gui::wrapMouse(); ::mouseAt = { ::mouseAt.x + jump.x, ::mouseAt.y + jump.y }; }
		if ( MouseWheel != 0 && !panel && !::fly.held ) ::orbit.distance *= std::pow( 0.85f, MouseWheel / 120.0f );
		::orbit.distance = std::clamp( ::orbit.distance, 0.05f, ::reach() * 0.5f );
		if ( ::fly.held ) return;

		// a press on the handles drags them, else a left click picks what is under the mouse; W, E and R move, turn and scale
		::handlePointer( at, panel, ctrl );
		if ( !typing ) {
			if ( ::pressed( Z ) && ctrl ) ::step( !shift );
			if ( ::pressed( Y ) && ctrl ) ::step( false );
			if ( ::pressed( S ) && ctrl ) ::saveFromBar();
			if ( ::pressed( W ) ) ::gizmo.mode = limen::gizmo::Mode::MOVE;
			if ( ::pressed( E ) ) ::gizmo.mode = limen::gizmo::Mode::TURN;
			if ( ::pressed( R ) ) ::gizmo.mode = limen::gizmo::Mode::SIZE;
			// as Blender's, Ctrl+D duplicates, Delete deletes
			// a mapped object is the map's: duplicated and deleted in it
			if ( ::pressed( D ) && ctrl ) if ( auto* chosen = ::selection() ) ::saveStatus = ::mappedId( *chosen ) ? ::mapDuplicate( ::mappedId( *chosen ) ) : ::duplicate( *chosen );
			// in an element mode Delete removes faces, dissolves edges, removes vertices with their faces
			const bool shaping = ::mapper.on && ::mapper.element;
			if ( ::pressed( Delete ) ) {
				if ( shaping ) ::saveStatus = ::mapShapeOp( "remove" );
				else if ( auto* chosen = ::selection() ) ::saveStatus = ::mappedId( *chosen ) ? ::mapDelete( ::mappedId( *chosen ) ) : ::discard( *chosen );
			}
			// M switches Map mode; in it B, P, Shift+P, X and V are the Block, Polygon, Walls, Cut and blend brush tools (Tab turns Cut's plane), Escape or a
			// right click drops the tool; PageUp and PageDown raise and lower the ground the tools draw on a grid step
			// (Escape with none, the chosen elements), [ and ] halve and double the grid; 1, 2, 3 pick vertices, edges, faces, 4 objects; Ctrl+M merges,
			// C connects, L and K select loop and ring, = and - grow and shrink, I insets, Ctrl+B bevels by the Edit tab's amount
			const bool m = ::pressed( M );
			if ( m && !ctrl ) ::mapMode( !::mapper.on );
			if ( ::mapper.on ) {
				const bool b = ::pressed( B );
				if ( b && !ctrl ) ::mapTool( ::mapToolOf() == 1 ? 0 : 1 );
				if ( b && ctrl && shaping ) ::saveStatus = ::mapShapeOp( "bevel", {}, ::mapper.amount );
				if ( ::pressed( I ) && shaping ) ::saveStatus = ::mapShapeOp( "inset", {}, ::mapper.amount );
				if ( ::pressed( V ) ) ::mapTool( ::mapToolOf() == 4 ? 0 : 4 );
				if ( ::pressed( X ) && !ctrl ) ::mapTool( ::mapToolOf() == 5 ? 0 : 5 );
				if ( ::pressed( Tab ) && ::mapper.cut.on ) ::mapper.cut.axis = ( ::mapper.cut.axis + 1 ) % 3;
				if ( ::pressed( PageUp ) ) ::mapper.height += ::mapper.step;
				if ( ::pressed( PageDown ) ) ::mapper.height -= ::mapper.step;
				// Polygon and Walls: Enter ends the points, Backspace takes the last away
				auto& outline = ::mapper.outline;
				if ( ::pressed( P ) ) ::mapTool( shift ? 3 : 2 );
				if ( ::pressed( Enter ) && outline.phase == 1 && outline.points.size() >= ( outline.walls ? 2u : 3u ) ) { if ( outline.walls ) outline.closed = false; outline.phase = 2; }
				if ( ::pressed( BackSpace ) && outline.phase == 1 && !outline.points.empty() ) outline.points.pop_back();
				if ( ::pressed( LBracket ) ) ::mapper.step = std::max( 1.0f / 64.0f, ::mapper.step * 0.5f );
				if ( ::pressed( RBracket ) ) ::mapper.step = std::min( 64.0f, ::mapper.step * 2.0f );
				const bool escape = ::pressed( Escape );
				if ( escape && !::mapToolOf() ) ::mapper.chosen.clear();
				if ( rightClick || escape ) ::mapTool( 0 );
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
	const char* const LOOK_NAMES[] = { "shape", "outline", "both" };
	EditorSettings editorSettings;
	static limen::init::Registration editorBlock( []{ limen::settings::add( "engine.editor", ::editorSettings ); } );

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
limen::stl::string limen::editor::add( const limen::stl::string& file, bool prop ) {
	if ( !limen::editor::editing() ) return "error: not editing";
	if ( prop ) return ( ::saveStatus = ::addModel( file, true ) );
	if ( const auto* loader = limen::asset::loaderOf( file ); loader && loader->type == limen::asset::Type::GRAPH ) return ( ::saveStatus = ::addModel( file, false ) );
	return ( ::saveStatus = ::addTemplate( file ) );
}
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
		limen::physics::refresh( limen::physics::getWorld() );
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
	limen::console::registerCommand( "editor", "Scene editor (F1): editor [on|off|toggle] | play | pause | step [n] | view front|back|left|right|top|bottom | orbit <yaw> <pitch> (degrees) | zoom <factor> | select <uid> | pick <x> <y> (pixels) | project <uid>|<x> <y> <z> | frame | pivot <x> <y> <z> | get <path> | set <path> <json> | reset <path> (to inherited) | revert | save | export | export base (Dreamcast data/) | export prefab [folder] | material [open <path>|new <pack> [map.<slot>=<image>] [size=<m>] [<field>=<value>]|set <key>=<value> ...|write [path]] | mesh [status|on|off|new|block|box|room <x0> <y0> <z0> <x1> <y1> <z1>|move <id> <x> <y> <z>|paint <id> <face|all> [material]|color <id|all> <r> <g> <b> [a]|flip|duplicate|delete <id>|start [x y z]|list|step <m>|material <path>|tint <r> <g> <b> [a]|element vertex|edge|face|object|select <id> vertex|edge|face [index ...]|extrude|nudge <x> <y> <z>|split [t]|merge|collapse|connect|dissolve|remove|loop|ring|grow|shrink|combine|push|inset|bevel|thicken [m]|bridge|slice [u] [v]|amount <m>|cut x|y|z|mirror x|y|z|clip|mirror|symmetry <x> <y> <z> <nx> <ny> <nz> [keep]|polygon <y> <height> <x> <z> ...|walls open|closed <y> <height> <x> <z> ...|boolean union|subtract|intersect <id> <other id>|convert [uid]|texture fit|left|right|top|bottom|center|world|face|wrap|turn <degrees>|scale <u> <v>|offset <u> <v>|lock on|off|brush [on|off|weight|radius|strength <value>]|dab <x> <y> <z> [weight]|blend <weight>] (mapper) | bake (lightmaps, probes) | probes (from lightmaps) | grid <x> <y> <z> (bake cells) | reload (saves, then loads the scene again) | stream <regions key> <json> (the scene's regions.*) | undo | redo | add <name|file> (at the pivot) | duplicate | delete | gizmo move|rotate|scale|world|local | selection shape|outline|both", ::command );
}
void limen::editor::tick() {
	if ( !::onReturn.empty() ) ::putBack();
	if ( ::pressed( limen::inputs::kbm::states::F1 ) && ::editorSettings.enabled ) {
		::contextClose();
		limen::editor::open( !limen::editor::editing() );
	}
	if ( !limen::editor::editing() ) { if ( ::editorSettings.enabled ) ::contextTick(); return; }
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
	// the gizmo over the chosen elements in an element mode, else over the selection (whatever the mode: a selected entity is always moved), in Gui pixels
	const float toGui = (float) limen::renderer::settings::width / ::viewport().x / limen::gui::scale();
	pod::Transform<> pivot;
	if ( ::mapper.on && ::mapper.element && ::elementPivot( pivot ) ) limen::gizmo::draw( ::gizmo, ::view(), pivot, toGui );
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
limen::stl::string limen::editor::add( const limen::stl::string&, bool ) { return "error: no editor"; }
limen::Object* limen::editor::camera() { return NULL; }
void limen::editor::open( bool ) {}
void limen::editor::initialize() {}
void limen::editor::tick() {}
void limen::editor::terminate() {}
#endif
