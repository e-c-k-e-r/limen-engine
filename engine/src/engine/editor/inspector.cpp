#include "common.h"

#if LIMEN_USE_IMGUI
// the Scene page: the outline and the inspector
namespace limen::editor::internal {
	OutlineState outlineFor;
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
	limen::stl::vector<Bound> inspectorRows;
	struct { size_t uid = 0, shape = 0; bool transform = false; } inspectorFor;
	limen::stl::unordered_set<limen::stl::string> openPaths;
	limen::stl::unordered_set<limen::stl::string> closedTables; // closed table sections; open by default
	pod::Vector3f degrees = {};
	// hash of what an entity's property rows are built from: its properties (`shown`: those of a tab) and the structure of its lists and objects, typed
	size_t rowsShape( limen::Object& entity, const std::function<bool( const limen::property::Property& )>& shown ) {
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
		if ( numbers ) for ( const auto& member : value ) numbers = numbers && member.is<double>( true );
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
		if ( ext::json::isObject( value ) ) for ( const auto& [ key, member ] : value.items() ) one( key, member );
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
		for ( const auto& member : value ) numbers = numbers && ( member.is<double>( true ) || ext::json::isNull( member ) );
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
	void propertyRow( limen::gui::Panel& into, const limen::property::Table& table, const void* object, const limen::property::Property& property, size_t owner, limen::stl::vector<Bound>* rows, const InheritedTable* read ) {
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
			remove->on( "click", [change, i]( limen::gui::Panel&, const limen::gui::Event& ) { change( [&]( ext::json::Value& list ) { if ( i < list.size() ) list.erase( i ); } ); } );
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
		// a mapped object is the map's: its own few settings, duplicated and deleted in the map, no entity tables (what it is made of is the map's)
		const uint32_t mapped = ::mappedId( entity );
		if ( !mapped ) {
			const auto file = ::sourceOf( entity );
			auto* about = ::addPanel( *body, R"({ "kind": "label", "dock": "top", "wrap": true, "textColor": [ 0.55, 0.57, 0.62, 1 ] })" );
			( (limen::gui::Label*) about )->text = FMT_FORMAT( "uid {}\n{}", entity.uid(), file.empty() ? limen::stl::string( "(no file of its own)" ) : file );
		}
		auto* buttons = ::addPanel( *body, R"({ "dock": "top", "height": 32, "margin": [ 0, 4, 0, 8 ], "children": [
			{ "kind": "button", "name": "revert", "text": "Revert", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "Undo its changes" },
			{ "kind": "button", "name": "duplicate", "text": "Duplicate", "dock": "left", "margin": [ 0, 0, 4, 0 ], "tooltip": "Ctrl+D" },
			{ "kind": "button", "name": "delete", "text": "Delete", "dock": "left", "tooltip": "Delete" }
		] })" );
		buttons->find( "revert" )->visible = !mapped;
		buttons->find( "revert" )->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { if ( auto* e = ::selection() ) ::revertChange( *e ); } );
		buttons->find( "duplicate" )->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { if ( auto* e = ::selection() ) ::saveStatus = ::mappedId( *e ) ? ::mapDuplicate( ::mappedId( *e ) ) : ::duplicate( *e ); } );
		buttons->find( "delete" )->on( "click", []( limen::gui::Panel&, const limen::gui::Event& ) { if ( auto* e = ::selection() ) ::saveStatus = ::mappedId( *e ) ? ::mapDelete( ::mappedId( *e ) ) : ::discard( *e ); } );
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
		if ( mapped ) {
			auto* section = ::addPanel( *body, R"({ "kind": "section", "name": "mapped", "title": "Map object", "padding": [ 4, 4, 0, 4 ], "margin": [ 0, 0, 0, 4 ], "children": [
				{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Name", "dock": "left", "width": "28%" }, { "kind": "entry", "name": "mapped.name", "dock": "fill" } ] },
				{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Collision", "dock": "left", "width": "28%" }, { "kind": "dropdown", "name": "mapped.collision", "items": [ "None", "Mesh", "Hull" ], "dock": "fill", "tooltip": "Mesh: still, Hull: can move" } ] },
				{ "dock": "top", "height": 30, "margin": [ 0, 0, 0, 3 ], "children": [ { "kind": "label", "text": "Region", "dock": "left", "width": "28%" }, { "kind": "entry", "name": "mapped.region", "hint": "none", "dock": "fill" } ] },
				{ "dock": "top", "fit": true, "children": [ { "kind": "label", "text": "Colour", "dock": "left", "width": "28%" }, { "kind": "colour", "name": "mapped.color", "dock": "fill" } ] }
			] })" );
			section->find( "mapped.color" )->set( "alpha", ext::json::Value( true ) );
			const auto edit = []( const std::function<void( pod::Geom::Object& )>& change, const char* merge = NULL ) {
				auto* e = ::selection();
				const uint32_t id = e ? ::mappedId( *e ) : 0;
				if ( !id ) return;
				::saveStatus = ::mapEdit( [&]() -> limen::stl::string {
					for ( auto& o : ::mapper.geom.objects ) if ( o.id == id ) { change( o ); return ""; }
					return FMT_FORMAT( "error: the map has no object {}", id );
				}, merge );
			};
			section->find( "mapped.name" )->on( "submit", [edit]( limen::gui::Panel&, const limen::gui::Event& e ) { const auto text = e.value.as<limen::stl::string>( "" ); if ( !text.empty() ) edit( [&]( pod::Geom::Object& o ) { o.name = text; } ); } );
			section->find( "mapped.region" )->on( "submit", [edit]( limen::gui::Panel&, const limen::gui::Event& e ) { const auto text = e.value.as<limen::stl::string>( "" ); edit( [&]( pod::Geom::Object& o ) { o.region = text; } ); } );
			section->find( "mapped.collision" )->on( "change", [edit]( limen::gui::Panel&, const limen::gui::Event& e ) { const int i = e.value.as<int>( -1 ); if ( i >= 0 && i <= 2 ) edit( [&]( pod::Geom::Object& o ) { o.collision = (uint8_t) i; } ); } );
			section->find( "mapped.color" )->on( "change", [edit]( limen::gui::Panel&, const limen::gui::Event& e ) { const auto c = limen::vector::decode( e.value, pod::Vector4f{ 1, 1, 1, 1 } ); edit( [&]( pod::Geom::Object& o ) { o.color = c; }, "mapped.color" ); } );
			return;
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
		if ( const auto id = ::mappedId( entity ) ) if ( const auto* object = limen::geom::find( ::mapper.geom, id ) ) {
			if ( auto* p = ::widget( "mapped.name" ); p && !::editing( p ) ) p->set( "text", ext::json::Value( object->name ) );
			if ( auto* p = ::widget( "mapped.region" ); p && !::editing( p ) ) p->set( "text", ext::json::Value( object->region ) );
			if ( auto* p = ::widget<limen::gui::Dropdown>( "mapped.collision" ) ) p->chosen = object->collision;
			if ( auto* p = ::widget( "mapped.color" ); p && !::editing( p ) ) p->set( "value", limen::vector::encode( object->color ) );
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
}
#endif
