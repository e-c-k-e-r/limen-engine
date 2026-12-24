#include "common.h"
#include <limen/utils/string/ext.h>

#include <cstdlib>

// what is chosen from: a list (its rows, its columns), a tree (its nodes), a dropdown (a list that opens over everything)
namespace {
	namespace v = limen::gui::values;
	namespace paint = limen::gui::paint;
	using limen::gui::widgets::scaleOf;
	using limen::gui::widgets::tell;
	using limen::gui::widgets::words;
	using limen::gui::widgets::contain;
	ext::json::Value number( double n ) { ext::json::Value j; j = n; return j; }
	ext::json::Value string( const limen::stl::string& s ) { ext::json::Value j; j = s; return j; }
	// two cells: as numbers when both are, else as text whatever its case
	int compare( const limen::stl::string& a, const limen::stl::string& b ) {
		char* endA = NULL; char* endB = NULL;
		const double x = std::strtod( a.c_str(), &endA ), y = std::strtod( b.c_str(), &endB );
		if ( !a.empty() && !b.empty() && !*endA && !*endB ) return x < y ? -1 : x > y ? 1 : 0;
		const auto la = limen::string::lowercase( a ), lb = limen::string::lowercase( b );
		return la < lb ? -1 : la > lb ? 1 : 0;
	}
	// what a box is scrolled by to show a part of it (laid out), in its view
	float revealed( const limen::gui::Panel& scroller, float top, float height ) {
		const auto& view = scroller.view;
		if ( top < view.y ) return scroller.scrolled - ( view.y - top );
		if ( top + height > view.y + view.w ) return scroller.scrolled + ( top + height ) - ( view.y + view.w );
		return scroller.scrolled;
	}
	// a list's item as a row: text, [ cells ], or { text | cells, value, and the row's own keys (icon, height, ...) }
	limen::gui::Row* rowOf( const ext::json::Value& item ) {
		auto* row = new limen::gui::Row;
		const auto cells = [&]( const ext::json::Value& list ) { for ( size_t i = 0; i < list.size(); ++i ) row->cells.emplace_back( list[i].is_string() ? list[i].as<limen::stl::string>() : ext::json::encode( list[i] ) ); };
		if ( item.is_object() ) {
			if ( item.contains( "cells" ) && item["cells"].is_array() ) cells( item["cells"] );
			if ( item.contains( "text" ) ) row->text = item["text"].as<limen::stl::string>( "" );
			if ( item.contains( "value" ) ) row->value = item["value"];
			for ( const auto& [ key, value ] : item.items() ) if ( key != "cells" && key != "text" && key != "value" ) row->set( key, value );
		} else if ( item.is_array() ) { cells( item ); row->value = item; }
		else { row->text = item.is_string() ? item.as<limen::stl::string>() : ext::json::encode( item ); row->value = item; }
		if ( row->text.empty() && !row->cells.empty() ) row->text = row->cells[0];
		return row;
	}
}

// a list
limen::stl::vector<limen::gui::Panel*> limen::gui::List::rows() const {
	limen::stl::vector<Panel*> out;
	for ( auto* c : children ) if ( c->kind == "row" ) out.emplace_back( c );
	return out;
}
void limen::gui::List::choose( int index, bool told, bool keys ) {
	index = index < 0 || index >= (int) rows().size() ? -1 : index;
	if ( index == chosen ) return;
	chosen = index;
	if ( told ) tell( *this, "change", ::number( chosen ), keys );
}
void limen::gui::List::reveal( int index ) {
	const auto rs = rows();
	if ( index < 0 || index >= (int) rs.size() ) return;
	scrolled = std::max( 0.0f, ::revealed( *this, rs[index]->box.y, rs[index]->box.w ) );
}
void limen::gui::List::arrange() {
	if ( !revealing ) return;
	const auto rs = rows();
	if ( chosen < 0 || chosen >= (int) rs.size() ) { revealing = false; return; }
	if ( view.w <= 0.0f || rs[chosen]->box.w <= 0.0f ) return; // (not laid out yet: a hidden tab's)
	reveal( chosen );
	revealing = false;
}
void limen::gui::List::sort( int column, bool down ) {
	const auto rs = rows();
	const Panel* was = chosen >= 0 && chosen < (int) rs.size() ? rs[chosen] : NULL;
	sorted = column; descending = down;
	const auto key = [column]( const Panel* p ) -> const limen::stl::string& { const auto* r = (const Row*) p; return column >= 0 && column < (int) r->cells.size() ? r->cells[column] : r->text; };
	std::stable_sort( children.begin(), children.end(), [&]( const Panel* a, const Panel* b ) {
		const bool ra = a->kind == "row", rb = b->kind == "row";
		if ( ra != rb ) return !ra; // (what is not a row stays before them)
		if ( !ra ) return false;
		const int c = ::compare( key( a ), key( b ) );
		return down ? c > 0 : c < 0;
	} );
	chosen = -1;
	const auto now = rows();
	for ( size_t i = 0; i < now.size(); ++i ) if ( now[i] == was ) chosen = (int) i;
}
float limen::gui::List::header( const Skin& skin ) const { return columns.empty() ? 0.0f : std::round( limen::gui::lineHeight( { .size = skin.size } ) + skin.pad * 0.5f ); }
limen::stl::vector<pod::Vector2f> limen::gui::List::spans( float width ) const {
	float fixed = 0.0f; int shared = 0;
	for ( const auto& c : columns ) { if ( c.size > 0.0f ) fixed += c.size; else if ( c.part > 0.0f ) fixed += c.part * width; else ++shared; }
	const float share = shared ? std::max( 0.0f, width - fixed ) / (float) shared : 0.0f;
	limen::stl::vector<pod::Vector2f> out;
	float x = 0.0f;
	for ( const auto& c : columns ) {
		const float w = c.size > 0.0f ? c.size : c.part > 0.0f ? c.part * width : share;
		out.push_back( { x, w } );
		x += w;
	}
	return out;
}
pod::Vector4f limen::gui::List::inner( const Skin& skin, const pod::Vector4f& b ) const {
	const float h = header( skin );
	return { b.x + padding.x, b.y + padding.y + h, std::max( 0.0f, b.z - padding.x - padding.z ), std::max( 0.0f, b.w - padding.y - padding.w - h ) };
}
void limen::gui::List::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	if ( ground.w < 0.0f ) paint::well( skin, box, scale, color, alpha );
	else Panel::draw( skin, box, alpha, scale );
	if ( columns.empty() ) return;
	// its header: a title a column, the one it is sorted by with an arrow
	const float h = header( skin ) * scale;
	const pod::Vector4f strip = { box.x + padding.x * scale, box.y + padding.y * scale, box.z - ( padding.x + padding.z ) * scale, h };
	const auto sp = spans( view.z > 0.0f ? view.z : strip.z / scale );
	const auto mouse = limen::gui::mouse();
	for ( size_t i = 0; i < columns.size(); ++i ) {
		const pod::Vector4f cell = { strip.x + sp[i].x * scale, strip.y, ( i + 1 == columns.size() ? strip.z - sp[i].x * scale : sp[i].y * scale ), h };
		const bool over = hovered && v::within( mouse, cell );
		paint::control( skin, cell, scale, over, false, usable(), color, alpha );
		if ( !skin.bevel && i > 0 ) limen::gui::rect( { cell.x, cell.y + 3 * scale, std::max( 1.0f, scale ), cell.w - 6 * scale }, v::tinted( skin.hover, color, alpha ) );
		const float a = std::round( skin.size * 0.4f * scale );
		const bool marked = (int) i == sorted;
		words( skin, { cell.x, cell.y, cell.z - ( marked ? a + skin.pad * scale : 0.0f ), cell.w }, columns[i].title, 0.0f, scale, v::tinted( (int) i == sorted ? skin.text : skin.dim, color, alpha ), skin.pad * 0.75f );
		if ( marked ) {
			const pod::Vector4f at = { cell.x + cell.z - a - skin.pad * 0.75f * scale, cell.y + ( h - a ) * 0.5f, a, a };
			if ( descending ) limen::gui::widgets::arrow( at, true, v::tinted( skin.text, color, alpha ) );
			else limen::gui::quad( { at.x + a * 0.5f, at.y + a * 0.25f }, { at.x + a, at.y + a * 0.75f }, { at.x, at.y + a * 0.75f }, { at.x, at.y + a * 0.75f }, v::tinted( skin.text, color, alpha ) );
		}
	}
}
bool limen::gui::List::focusable() const { return usable() && visible && !rows().empty(); }
bool limen::gui::List::act( const Event& e ) {
	if ( e.type == "move" && usable() ) {
		const int n = (int) rows().size();
		if ( !n ) return false;
		const int next = chosen < 0 ? ( e.wheel > 0.0f ? 0 : n - 1 ) : chosen + ( e.wheel > 0.0f ? 1 : -1 );
		if ( next < 0 || next >= n ) return false; // (at its ends, the keys go on to the next)
		choose( next, true, e.keys );
		reveal( next );
		return true;
	}
	if ( e.type == "click" && e.keys ) { if ( chosen >= 0 ) tell( *this, "use", ::number( chosen ), true ); return true; }
	if ( e.type == "press" && !columns.empty() ) {
		// a column's title sorts by it (again: the other way)
		const auto& skin = limen::gui::skinOf( *this );
		const float s = scaleOf( *this );
		const pod::Vector4f strip = { drawn.x + padding.x * s, drawn.y + padding.y * s, drawn.z - ( padding.x + padding.z ) * s, header( skin ) * s };
		if ( v::within( e.mouse, strip ) ) {
			const float x = ( e.mouse.x - strip.x ) / s;
			const auto sp = spans( view.z > 0.0f ? view.z : strip.z / s );
			int column = (int) sp.size() - 1;
			for ( size_t i = 0; i < sp.size(); ++i ) if ( x < sp[i].x + sp[i].y ) { column = (int) i; break; }
			sort( column, column == sorted ? !descending : false );
			return true;
		}
	}
	return Panel::act( e );
}
bool limen::gui::List::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "items" ) {
		clear(); // (what is chosen stays chosen: a definition may say it first)
		if ( j.is_array() ) for ( size_t i = 0; i < j.size(); ++i ) add( ::rowOf( j[i] ) );
		if ( sorted >= 0 ) sort( sorted, descending );
	}
	else if ( key == "columns" ) {
		columns.clear();
		if ( j.is_array() ) for ( size_t i = 0; i < j.size(); ++i ) {
			Column c;
			if ( j[i].is_object() ) { c.title = j[i].contains( "title" ) ? j[i]["title"].as<limen::stl::string>( "" ) : ""; if ( j[i].contains( "width" ) ) v::sized( j[i]["width"], c.size, c.part ); }
			else c.title = j[i].as<limen::stl::string>( "" );
			columns.emplace_back( c );
		}
	}
	else if ( key == "sorted" ) { if ( j.is_number() ) sort( j.as<int>( -1 ), descending ); }
	else if ( key == "descending" ) { descending = j.as<bool>( descending ); if ( sorted >= 0 ) sort( sorted, descending ); }
	else if ( key == "chosen" ) { chosen = j.as<int>( chosen ); revealing = true; }
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::List::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	const auto rs = rows();
	const Row* row = chosen >= 0 && chosen < (int) rs.size() ? (const Row*) rs[chosen] : NULL;
	if ( key == "items" ) { for ( const auto* r : rs ) j.emplace_back( ( (const Row*) r )->text ); }
	else if ( key == "columns" ) { for ( const auto& c : columns ) j.emplace_back( c.title ); }
	else if ( key == "sorted" ) j = sorted;
	else if ( key == "descending" ) j = descending;
	else if ( key == "chosen" ) j = chosen;
	else if ( key == "text" ) j = row ? row->text : limen::stl::string();
	else if ( key == "value" ) { if ( row ) j = row->value; }
	else return Panel::get( key );
	return j;
}

// a row
int limen::gui::Row::index() const {
	if ( !parent ) return -1;
	int at = 0;
	for ( const auto* c : parent->children ) { if ( c == this ) return at; at += c->kind == "row"; }
	return -1;
}
pod::Vector2f limen::gui::Row::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	// an icon: as tall as two lines at the least, in a 16:9 box before its text
	const float line = icon.empty() ? 0.0f : limen::gui::lineHeight( styled( skin ) ) * 2.0f;
	const float before = icon.empty() ? 0.0f : line * 16.0f / 9.0f + skin.pad * 0.75f;
	const auto s = Label::measure( width > 0.0f ? std::max( 1.0f, width - skin.pad * 1.5f - before ) : 0.0f );
	return { s.x + skin.pad * 1.5f + before, std::max( s.y, line ) + skin.pad * 0.5f };
}
void limen::gui::Row::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	const List* list = parent && parent->kind == "list" ? (const List*) parent : NULL;
	const bool chosen = list && list->chosen == index();
	// (its list not where the keys are: its chosen row faded, as a Win32 list's that has lost the focus)
	const float shown = chosen && list->keyed && !list->selected ? 0.4f : 1.0f;
	if ( chosen ) { if ( !paint::part( skin, "selection", box, scale, color, alpha * shown ) ) limen::gui::rect( box, v::tinted( skin.selection, color, alpha * shown ) ); }
	else if ( hovered && usable() ) limen::gui::rect( box, v::tinted( skin.hover, color, alpha ) );
	else Panel::draw( skin, box, alpha, scale );
	const auto colour = !usable() ? skin.dim : chosen && shown == 1.0f ? skin.chosen : style.color.w > 0.0f ? style.color : skin.text;
	const float inset = skin.pad * 0.75f * scale;
	// its icon, as tall as it, and its text after it
	float before = 0.0f;
	if ( !icon.empty() ) {
		const float pad = skin.pad * 0.25f * scale, h = std::max( 0.0f, box.w - pad * 2 ), w = h * 16.0f / 9.0f;
		contain( { box.x + inset, box.y + pad, w, h }, icon, v::tinted( usable() ? pod::Vector4f{ 1, 1, 1, 1 } : skin.dim, color, alpha ) );
		before = w + inset;
	}
	if ( !list || list->columns.empty() ) { drawText( skin, { box.x + inset + before, box.y, std::max( 0.0f, box.z - inset * 2 - before ), box.w }, alpha, scale, colour ); return; }
	// a cell a column, each cut to it (the first after its icon)
	const auto sp = list->spans( box.z / scale );
	const auto outer = limen::gui::clipping();
	for ( size_t i = 0; i < sp.size(); ++i ) {
		const auto& cell = i < cells.size() ? cells[i] : i == 0 ? text : limen::stl::string();
		if ( cell.empty() ) continue;
		const float shift = i == 0 ? before : 0.0f;
		const pod::Vector4f at = { box.x + sp[i].x * scale + inset + shift, box.y, std::max( 0.0f, sp[i].y * scale - inset * 2 - shift ), box.w };
		v::clip( v::intersect( outer, at ) );
		words( skin, at, cell, 0.0f, scale, v::tinted( colour, color, alpha ), 0.0f, style.mono );
	}
	v::clip( outer );
}
bool limen::gui::Row::act( const Event& e ) {
	if ( !usable() || !parent || parent->kind != "list" ) return false;
	auto* list = (List*) parent;
	if ( e.type == "click" || e.type == "context" ) { list->choose( index(), true, e.keys ); return true; }
	if ( e.type == "double" ) { tell( *list, "use", ::number( index() ) ); return true; }
	return false;
}
bool limen::gui::Row::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "value" ) value = j;
	else if ( key == "cells" ) { cells.clear(); if ( j.is_array() ) for ( size_t i = 0; i < j.size(); ++i ) cells.emplace_back( j[i].is_string() ? j[i].as<limen::stl::string>() : ext::json::encode( j[i] ) ); if ( !cells.empty() ) text = cells[0]; }
	else if ( key == "icon" ) icon = j.as<limen::stl::string>( icon );
	else return Label::set( key, j );
	return true;
}
ext::json::Value limen::gui::Row::get( const limen::stl::string& key ) const {
	if ( key == "value" ) return value;
	if ( key == "icon" ) { ext::json::Value j; j = icon; return j; }
	if ( key == "cells" ) { ext::json::Value j; for ( const auto& c : cells ) j.emplace_back( c ); return j; }
	return Label::get( key );
}

// a tree
namespace {
	ext::json::Value valueOf( const limen::gui::Node* node ) { if ( !node ) return {}; return node->value.is_null() ? ::string( node->text ) : node->value; }
	void shownIn( const limen::gui::Panel& p, limen::stl::vector<limen::gui::Node*>& out ) {
		for ( auto* c : p.children ) if ( c->kind == "node" ) {
			auto* n = (limen::gui::Node*) c;
			out.emplace_back( n );
			if ( n->open ) shownIn( *n, out );
		}
	}
	// a tree's items as nodes: text, or { text, value, open, children }
	void grow( limen::gui::Panel& into, const ext::json::Value& items ) {
		if ( !items.is_array() ) return;
		for ( size_t i = 0; i < items.size(); ++i ) {
			const auto& item = items[i];
			auto* n = new limen::gui::Node;
			if ( item.is_object() ) {
				if ( item.contains( "text" ) ) n->text = item["text"].as<limen::stl::string>( "" );
				if ( item.contains( "value" ) ) n->value = item["value"];
				if ( item.contains( "open" ) ) n->open = item["open"].as<bool>( false );
				if ( item.contains( "children" ) ) grow( *n, item["children"] );
			} else n->text = item.is_string() ? item.as<limen::stl::string>() : ext::json::encode( item );
			n->arrange();
			into.add( n );
		}
	}
}
limen::gui::Node* limen::gui::Tree::node() const { auto* p = limen::gui::find( chosen ); return p && p->kind == "node" ? (Node*) p : NULL; }
limen::stl::vector<limen::gui::Node*> limen::gui::Tree::shown() const { limen::stl::vector<Node*> out; ::shownIn( *this, out ); return out; }
void limen::gui::Tree::choose( Node* n, bool told, bool keys ) {
	const uint32_t id = n ? n->id : 0;
	if ( id == chosen ) return;
	chosen = id;
	if ( told ) tell( *this, "change", ::valueOf( n ), keys );
}
void limen::gui::Tree::reveal( Node* n ) {
	if ( !n ) return;
	scrolled = std::max( 0.0f, ::revealed( *this, n->box.y, n->line( limen::gui::skinOf( *n ) ) ) );
}
void limen::gui::Tree::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	if ( ground.w < 0.0f ) paint::well( skin, box, scale, color, alpha );
	else Panel::draw( skin, box, alpha, scale );
}
bool limen::gui::Tree::act( const Event& e ) {
	auto* n = node();
	if ( e.type == "move" && usable() ) {
		const auto list = shown();
		if ( list.empty() ) return false;
		const auto at = std::find( list.begin(), list.end(), n );
		const int index = at == list.end() ? ( e.wheel > 0.0f ? -1 : (int) list.size() ) : (int) ( at - list.begin() );
		const int next = index + ( e.wheel > 0.0f ? 1 : -1 );
		if ( next < 0 || next >= (int) list.size() ) return false;
		choose( list[next], true, e.keys ); reveal( list[next] );
		return true;
	}
	if ( e.type == "step" && usable() && n ) {
		// Left closes it, or goes to what it is in; Right opens it, or goes into it
		if ( e.wheel < 0.0f ) {
			if ( n->open && n->branches() ) { n->open = false; n->arrange(); }
			else if ( n->parent && n->parent->kind == "node" ) { choose( (Node*) n->parent, true, true ); reveal( (Node*) n->parent ); }
		} else if ( n->branches() ) {
			if ( !n->open ) { n->open = true; n->arrange(); }
			else for ( auto* c : n->children ) if ( c->kind == "node" ) { choose( (Node*) c, true, true ); reveal( (Node*) c ); break; }
		}
		return true;
	}
	if ( e.type == "click" && e.keys ) {
		if ( n ) { if ( n->branches() ) { n->open = !n->open; n->arrange(); } tell( *this, "use", ::valueOf( n ), true ); }
		return true;
	}
	return Panel::act( e );
}
bool limen::gui::Tree::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "items" ) { clear(); chosen = 0; ::grow( *this, j ); }
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Tree::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	auto* n = node();
	if ( key == "text" ) j = n ? n->text : limen::stl::string();
	else if ( key == "value" ) j = ::valueOf( n );
	else if ( key == "path" ) {
		// its texts from the tree's down
		limen::stl::string path;
		for ( const Panel* p = n; p && p->kind == "node"; p = p->parent ) path = ( (const Node*) p )->text + ( path.empty() ? "" : "/" ) + path;
		j = path;
	}
	else return Panel::get( key );
	return j;
}

// a node: its own row, then its nodes under it (when it is open), further in
limen::gui::Tree* limen::gui::Node::tree() const { for ( auto* p = parent; p; p = p->parent ) if ( p->kind == "tree" ) return (Tree*) p; return NULL; }
bool limen::gui::Node::branches() const { for ( const auto* c : children ) if ( c->kind == "node" ) return true; return false; }
float limen::gui::Node::line( const Skin& skin ) const { return std::round( limen::gui::lineHeight( styled( skin ) ) + skin.pad * 0.5f ); }
pod::Vector2f limen::gui::Node::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const float indent = skin.size;
	pod::Vector2f s = { indent + Label::measure( 0.0f ).x + skin.pad, line( skin ) };
	if ( open ) {
		const auto c = measureChildren( std::max( 0.0f, width - indent ) );
		s = { std::max( s.x, indent + c.x ), s.y + c.y };
	}
	return s;
}
pod::Vector4f limen::gui::Node::inner( const Skin& skin, const pod::Vector4f& b ) const {
	const float l = line( skin ), indent = skin.size;
	return { b.x + indent, b.y + l, std::max( 0.0f, b.z - indent ), std::max( 0.0f, b.w - l ) };
}
void limen::gui::Node::arrange() { for ( auto* c : children ) c->visible = open; }
void limen::gui::Node::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	const float l = line( skin ) * scale, indent = skin.size * scale;
	const pod::Vector4f own = { box.x, box.y, box.z, l };
	const auto* t = tree();
	const bool chosen = t && t->chosen == id, over = hovered && usable() && v::within( limen::gui::mouse(), own );
	if ( chosen ) { if ( !paint::part( skin, "selection", own, scale, color, alpha ) ) limen::gui::rect( own, v::tinted( skin.selection, color, alpha ) ); }
	else if ( over ) limen::gui::rect( own, v::tinted( skin.hover, color, alpha ) );
	if ( branches() ) {
		const float a = std::round( skin.size * 0.4f * scale );
		limen::gui::widgets::arrow( { box.x + ( indent - a ) * 0.5f, box.y + ( l - a ) * 0.5f, a, a }, open, v::tinted( chosen ? skin.chosen : skin.dim, color, alpha ) );
	}
	drawText( skin, { box.x + indent, box.y, std::max( 0.0f, box.z - indent ), l }, alpha, scale, !usable() ? skin.dim : chosen ? skin.chosen : style.color.w > 0.0f ? style.color : skin.text );
}
bool limen::gui::Node::act( const Event& e ) {
	if ( !usable() ) return false;
	auto* t = tree();
	const auto& skin = limen::gui::skinOf( *this );
	const float s = scaleOf( *this );
	const pod::Vector4f arrowBox = { drawn.x, drawn.y, skin.size * s, line( skin ) * s };
	const bool onArrow = branches() && v::within( e.mouse, arrowBox );
	if ( e.type == "press" && onArrow ) { open = !open; arrange(); return true; }
	if ( e.type == "click" || e.type == "context" ) { if ( !onArrow && t ) t->choose( this, true, e.keys ); return true; } // (a right click chooses it: its tree's menu is opened after)
	if ( e.type == "double" ) {
		if ( branches() ) { open = !open; arrange(); }
		if ( t ) tell( *t, "use", ::valueOf( this ) );
		return true;
	}
	return false;
}
bool limen::gui::Node::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "value" ) value = j;
	else if ( key == "open" ) { open = j.as<bool>( open ); arrange(); }
	else return Label::set( key, j );
	return true;
}
ext::json::Value limen::gui::Node::get( const limen::stl::string& key ) const {
	if ( key == "value" ) return value;
	if ( key == "open" ) { ext::json::Value j; j = open; return j; }
	return Label::get( key );
}

// a dropdown: its list opens in a root of its own, over everything, and takes the keys while it is open
limen::gui::Dropdown::~Dropdown() { close(); }
limen::stl::string limen::gui::Dropdown::shown() const {
	if ( !items.is_array() || chosen < 0 || chosen >= (int) items.size() ) return "";
	const auto& item = items[chosen];
	if ( item.is_object() ) return item.contains( "text" ) ? item["text"].as<limen::stl::string>( "" ) : "";
	return item.is_string() ? item.as<limen::stl::string>() : ext::json::encode( item );
}
void limen::gui::Dropdown::choose( int index, bool told ) {
	index = !items.is_array() || index < 0 || index >= (int) items.size() ? -1 : index;
	if ( index == chosen ) return;
	chosen = index;
	if ( told ) tell( *this, "change", ::number( chosen ) );
}
// a popup list: over everything, modal while it is open (the keys move along it, Enter picks, Escape closes); a row clicked picks it, a press outside closes it
limen::gui::Root* limen::gui::popup( Panel& owner, const ext::json::Value& items, const pod::Vector4f& under, int chosen, const std::function<void( int )>& picked ) {
	if ( !items.is_array() || items.empty() ) return NULL;
	const auto& skin = limen::gui::skinOf( owner );
	auto* list = new List;
	list->skin = skin.name;
	// (over what is under it: not seen through, an edge round it)
	list->ground = { skin.ground.x, skin.ground.y, skin.ground.z, std::max( 0.97f, skin.ground.w ) };
	list->border = { 0, 0, 0, -1 };
	list->padding = { 1, 1, 1, 1 };
	list->set( "items", items );
	list->chosen = chosen;
	// under the box (over it, where the screen ends), as wide or as its widest row, eight rows at most
	const limen::gui::Style st = { .size = skin.size, .font = skin.face };
	float widest = 0.0f;
	for ( auto* row : list->rows() ) widest = std::max( widest, limen::gui::measure( ( (Row*) row )->text, st ).x );
	const float rowH = std::round( limen::gui::lineHeight( st ) + skin.pad * 0.5f );
	const float w = std::max( under.z, widest + skin.pad * 3.0f ), h = std::min<float>( (float) items.size(), 8.0f ) * rowH + 2.0f;
	const auto screen = limen::gui::screen();
	const float y = under.y + under.w + h > screen.y && under.y - h >= 0.0f ? under.y - h : under.y + under.w;
	list->position = { std::min( under.x, std::max( 0.0f, screen.x - w ) ), y };
	list->size = { w, h };
	list->scrolled = std::max( 0.0f, ( (float) chosen + 0.5f ) * rowH - h * 0.5f );
	auto* root = new Root;
	root->panel = list;
	root->layer = 1 << 20;
	root->modal = true;
	root->selected = list->id;
	root->owner = owner.id;
	// (each way it closes buries it and tells, once: what it was buried by already is not told again)
	const auto finish = [root, picked]( int index ) { if ( limen::gui::buried( root ) ) return; limen::gui::bury( root ); if ( picked ) picked( index ); };
	list->on( "change", [finish]( Panel& p, const Event& e ) { if ( !e.keys ) finish( ( (List&) p ).chosen ); } ); // (a row clicked; the keys only move along it)
	list->on( "use", [finish]( Panel& p, const Event& ) { finish( ( (List&) p ).chosen ); } );
	list->on( "back", [finish]( Panel&, const Event& ) { finish( -1 ); } );
	root->dismiss = [finish]{ finish( -1 ); };
	limen::gui::attach( *root );
	return root;
}
void limen::gui::Dropdown::close() {
	if ( !popup ) return;
	limen::gui::bury( popup );
	popup = NULL;
}
void limen::gui::Dropdown::open( bool keys ) {
	if ( popup || !usable() || !items.is_array() || items.empty() ) return;
	const uint32_t self = id;
	popup = limen::gui::popup( *this, items, drawn, chosen, [self]( int index ) {
		auto* d = (Dropdown*) limen::gui::find( self );
		if ( !d ) return;
		d->popup = NULL;
		if ( index >= 0 ) d->choose( index );
	} );
	(void) keys;
}
pod::Vector2f limen::gui::Dropdown::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const auto st = styled( skin );
	float widest = limen::gui::measure( hint, st ).x;
	if ( items.is_array() ) for ( size_t i = 0; i < items.size(); ++i ) {
		const auto& item = items[i];
		widest = std::max( widest, limen::gui::measure( item.is_object() ? ( item.contains( "text" ) ? item["text"].as<limen::stl::string>( "" ) : limen::stl::string() ) : item.is_string() ? item.as<limen::stl::string>() : ext::json::encode( item ), st ).x );
	}
	const float h = limen::gui::lineHeight( st ) + skin.pad * 0.75f;
	return { width > 0.0f ? width : widest + skin.pad * 2.0f + h, h };
}
void limen::gui::Dropdown::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	const bool lit = usable() && ( hovered || selected || popup );
	paint::control( skin, box, scale, lit, pressed || popup, usable(), color, alpha );
	if ( lit && !skin.bevel ) limen::gui::rect( { box.x, box.y, skin.edge * scale, box.w }, v::tinted( skin.accent, color, alpha ) );
	const float a = std::round( skin.size * 0.4f * scale ), p = skin.pad * scale;
	const auto text = shown();
	words( skin, { box.x, box.y, box.z - a - p, box.w }, text.empty() ? hint : text, 0.0f, scale, v::tinted( !usable() || text.empty() ? skin.dim : skin.text, color, alpha ), skin.pad * 0.75f, style.mono );
	limen::gui::widgets::arrow( { box.x + box.z - a - p, box.y + ( box.w - a ) * 0.5f, a, a }, true, v::tinted( !usable() ? skin.dim : lit ? ( skin.bevel ? skin.lit : skin.accent ) : skin.text, color, alpha ) );
}
bool limen::gui::Dropdown::act( const Event& e ) {
	if ( !usable() ) return false;
	if ( e.type == "click" ) { if ( popup ) close(); else open( e.keys ); return true; }
	if ( e.type == "step" ) { const int n = items.is_array() ? (int) items.size() : 0; if ( n ) choose( std::clamp( chosen + ( e.wheel > 0.0f ? 1 : -1 ), 0, n - 1 ) ); return true; }
	return false;
}
bool limen::gui::Dropdown::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "items" ) { items = j; close(); }
	else if ( key == "chosen" ) chosen = j.as<int>( chosen );
	else if ( key == "hint" ) hint = j.as<limen::stl::string>( hint );
	else return Label::set( key, j );
	return true;
}
ext::json::Value limen::gui::Dropdown::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "items" ) j = items;
	else if ( key == "chosen" ) j = chosen;
	else if ( key == "hint" ) j = hint;
	else if ( key == "text" ) j = shown();
	else if ( key == "value" ) {
		if ( items.is_array() && chosen >= 0 && chosen < (int) items.size() ) j = items[chosen].is_object() && items[chosen].contains( "value" ) ? items[chosen]["value"] : ::string( shown() );
	}
	else if ( key == "open" ) j = popup != NULL;
	else return Label::get( key );
	return j;
}
