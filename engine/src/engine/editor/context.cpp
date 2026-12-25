#include "common.h"

#if LIMEN_USE_IMGUI
// the context menu, out of the editor: while +context (C) is held the mouse is free over the running game, and a click on an entity opens its Entity and
// Materials tabs in a window, which stays (the mouse free) until it is closed. What is changed there is an editor change: undone, and saved, as any
namespace limen::editor::internal {
	ContextMenu context;

	namespace {
		limen::gui::Window* window() { return ::widget<limen::gui::Window>( "context" ); }
		// the tabs in the window, or back in the inspector, the editor's own panels hidden or shown
		void arrange( bool up ) {
			for ( const char* name : { "bar", "outline", "inspector" } ) if ( auto* p = ::widget( name ) ) p->visible = !up;
			auto* tabs = ::widget( "inspect" );
			auto* home = ::widget( up ? "context" : "inspector" );
			if ( tabs && home && tabs->parent != home ) home->add( tabs );
			if ( auto* root = ::gui ? ::gui->panel : NULL ) root->arrange();
		}
		// the editor's view is the player's eye, as it looks: what is clicked is what it sees
		bool lookFromPlayer() {
			if ( limen::scene::scenes.empty() ) return false;
			auto& player = limen::scene::current().getPlayer();
			if ( !player.hasComponent<pod::Camera>() ) return false;
			const auto eye = limen::transform::flatten( player.getComponent<pod::Camera>().transform );
			if ( limen::property::find( player, "camera.settings.fov" ).binding ) {
				float degrees = ::lens.fov * 180.0f / PI;
				limen::property::get( player, "camera.settings.fov", degrees );
				::lens.fov = degrees * PI / 180.0f;
				limen::property::get( player, "camera.settings.clip", ::lens.clip );
			}
			::lens.ortho = false;
			::orbit = limen::editor::orbitOf( eye.position, limen::transform::axes( eye ).forward, ::orbit.distance > 0.0f ? ::orbit.distance : 5.0f );
			return true;
		}
	}

	// the editor opens over it: its layout as it was, nothing chosen, its window shut
	void contextClose() {
		if ( !context.up ) return;
		if ( auto* w = ::gui ? window() : NULL ) w->visible = false;
		arrange( false );
		::choose( NULL );
		context.up = false;
	}
	void contextTick() {
		using namespace limen::inputs::kbm::states;
		auto* shown = ::gui ? window() : NULL;
		const bool held = !limen::inputs::focused() && limen::inputs::action( "context" );
		const bool open = shown && shown->visible;
		const bool up = held || open;
		if ( up != context.up ) {
			if ( up ) {
				::syncGui(); // (made on the first)
				arrange( true );
				limen::gui::attach( *::gui );
			} else {
				arrange( false );
				::choose( NULL );
				limen::gui::detach( *::gui );
			}
			context.up = up;
		}
		const bool click = Mouse1 && !context.clicked;
		context.clicked = Mouse1;
		if ( !up ) return;
		::syncInspector();
		::syncMaterials();
		::rebuild();
		// a click on the world while held: what it meets, its panel in the window
		if ( held && click && !limen::gui::hovering() && ::lookFromPlayer() ) {
			auto* window = limen::Window::get();
			const auto at = window ? window->getMousePosition() : pod::Vector2i{};
			if ( auto* picked = ::pick( at ) ) {
				::choose( picked );
				if ( auto* w = ::window() ) { w->visible = true; w->title = picked->name(); }
			}
		}
		// closed: nothing chosen
		if ( auto* w = ::window(); w && !w->visible && ::selection() ) ::choose( NULL );
	}
}

bool limen::editor::context() { return ::context.up; }
bool limen::editor::inspect( limen::Object* entity ) {
	if ( !entity || limen::editor::editing() || !::editorSettings.enabled ) return false;
	if ( !::gui ) ::syncGui();
	auto* w = ::window();
	if ( !w ) return false;
	::choose( entity );
	w->visible = true;
	w->title = entity->name();
	return true; // (its tick puts the context menu up: the window is open)
}
#else
bool limen::editor::context() { return false; }
bool limen::editor::inspect( limen::Object* ) { return false; }
#endif
