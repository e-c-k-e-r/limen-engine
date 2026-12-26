#include "common.h"

#if LIMEN_USE_IMGUI
// the World page (Bake, Stream) and Settings
namespace limen::editor::internal {
	Baking baking;
	void tableRows( Rows& rows, const char* container, const limen::stl::string& prefix, const limen::stl::vector<limen::stl::string>& only ) {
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
	// light probes, for moving things, for the Bake section's model and models in its folder, from their current lightmaps; a bake makes them too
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

	// what the mapper paints faces with: a material pack or folder, or an image, sorted
	limen::stl::vector<limen::stl::string> materialAssets() {
		limen::stl::vector<limen::stl::string> all;
		for ( const auto& file : limen::vfs::list( "tex://", "", true ) ) {
			const auto extension = limen::string::lowercase( limen::io::extension( file, -1 ) );
			if ( limen::io::filename( file ) == "material.bin" ) { auto folder = limen::io::directory( file ); while ( folder.ends_with( "/" ) ) folder.pop_back(); all.emplace_back( "tex://" + folder ); }
			else if ( extension == LIMEN_PACK_EXTENSION || ( ( extension == "png" || extension == "jpg" || extension == "tga" ) && !file.ends_with( ".dtex.png" ) ) ) all.emplace_back( "tex://" + file );
		}
		std::sort( all.begin(), all.end() );
		all.erase( std::unique( all.begin(), all.end() ), all.end() );
		return all;
	}
	// a material as a person names it: its path under its mount, without the pack's or image's extension
	limen::stl::string materialName( const limen::stl::string& uri ) {
		auto name = uri.find( "://" ) == limen::stl::string::npos ? uri : uri.substr( uri.find( "://" ) + 3 );
		if ( name.starts_with( "./" ) ) name = name.substr( 2 );
		const auto dot = name.rfind( '.' );
		if ( dot != limen::stl::string::npos && name.find( '/', dot ) == limen::stl::string::npos ) name = name.substr( 0, dot );
		return name;
	}
	// Stream (the World tab): the scene's streaming settings (`regions.*`, limen::WorldRegionBehavior's table, which every scene has; saved like any change), and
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
			if ( !ext::json::Value::accept( text, true ) ) { ::settingsTab.result = "error: " + name + " is JSON"; return; }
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
}
#endif
