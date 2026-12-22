#include <uf/engine/gui/panel.h>
#include "common.h"
#include <uf/utils/tests/tests.h>

namespace {
	bool near( const pod::Vector4f& a, const pod::Vector4f& b ) { return std::fabs( a.x - b.x ) < 1e-3f && std::fabs( a.y - b.y ) < 1e-3f && std::fabs( a.z - b.z ) < 1e-3f && std::fabs( a.w - b.w ) < 1e-3f; }
	ext::json::Value parsed( const char* text ) { ext::json::Value j; ext::json::decode( j, uf::stl::string( text ) ); return j; }
	uf::gui::Panel* block( uf::gui::Panel* parent, const pod::Vector2f& size, uf::gui::Dock dock = uf::gui::Dock::NONE ) {
		auto* p = parent->add( uf::gui::make( "panel" ) );
		p->size = size; p->dock = dock;
		return p;
	}
}

// a skin lists what differs from its base: colours 0 to 1 or 0 to 255, both corners by one number, a bevel by its style (`test GuiSkin`)
TEST(GuiSkin_ASkinIsReadOverItsBase, {
	uf::gui::Skin base;
	base.ground = { 0.1f, 0.2f, 0.3f, 0.4f };
	const auto s = uf::gui::parseSkin( ::parsed( R"({ "style": "bevel", "round": 4, "size": 20, "colors": { "accent": [ 255, 0, 0, 255 ], "text": [ 0.5, 0.5, 0.5 ] } })" ), base );
	EXPECT_TRUE( s.bevel );
	EXPECT_NEAR( s.round, 4.0f, 1e-6f );
	EXPECT_NEAR( s.roundControl, 4.0f, 1e-6f );
	EXPECT_NEAR( s.size, 20.0f, 1e-6f );
	EXPECT_TRUE( near( s.accent, { 1, 0, 0, 1 } ) );
	EXPECT_TRUE( near( s.text, { 0.5f, 0.5f, 0.5f, 1 } ) );
	EXPECT_TRUE( near( s.ground, base.ground ) ); // (what it does not say is its base's)
	const auto t = uf::gui::parseSkin( ::parsed( R"({ "round": { "panel": 6, "control": 0 } })" ), s );
	EXPECT_NEAR( t.round, 6.0f, 1e-6f );
	EXPECT_NEAR( t.roundControl, 0.0f, 1e-6f );
	EXPECT_TRUE( t.bevel );
})

// a panel's skin is its own, or its parent's, up to the default
TEST(GuiSkin_APanelTakesItsParentsSkin, {
	auto* root = uf::gui::make( "panel" );
	auto* middle = root->add( uf::gui::make( "panel" ) );
	auto* leaf = middle->add( uf::gui::make( "button" ) );
	EXPECT_TRUE( &uf::gui::skinOf( *leaf ) == &uf::gui::skin() );
	root->skin = "source";
	EXPECT_TRUE( &uf::gui::skinOf( *leaf ) == &uf::gui::skin( "source" ) );
	middle->skin = "default";
	EXPECT_TRUE( &uf::gui::skinOf( *leaf ) == &uf::gui::skin( "default" ) );
	delete root;
})

// children taller than a scrolled panel are laid out in all they need, moved up by how far it is scrolled (no further than their end), beside its bar
TEST(GuiPanel_AScrolledPanelMovesItsChildrenUp, {
	auto* root = uf::gui::make( "panel" );
	auto* list = root->add( uf::gui::make( "panel" ) );
	list->size = { 200, 100 }; list->scroll = true;
	uf::stl::vector<uf::gui::Panel*> rows;
	for ( int i = 0; i < 5; ++i ) rows.emplace_back( block( list, { 0, 40 }, uf::gui::Dock::TOP ) );
	list->scrolled = 50;
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	const float bar = uf::gui::skinOf( *list ).bar;
	EXPECT_NEAR( list->content, 200.0f, 1e-3f );
	EXPECT_TRUE( near( rows[0]->box, { 0, -50, 200 - bar, 40 } ) );
	EXPECT_TRUE( near( rows[2]->box, { 0, 30, 200 - bar, 40 } ) );
	list->scrolled = 1000;
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_NEAR( list->scrolled, 100.0f, 1e-3f );
	// (short enough, no bar and no scroll)
	for ( int i = 0; i < 3; ++i ) list->remove( list->children.back() );
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_NEAR( list->scrolled, 0.0f, 1e-3f );
	EXPECT_NEAR( rows[0]->box.z, 200.0f, 1e-3f );
	delete root;
})

// a flow lays its children out left to right, the next row under the tallest of the last when the width is used
TEST(GuiPanel_AFlowWrapsAtItsWidth, {
	auto* root = uf::gui::make( "panel" );
	auto* icons = root->add( uf::gui::make( "panel" ) );
	icons->size = { 100, 0 }; icons->fit = true; icons->flow = true; icons->spacing = 10;
	auto* a = block( icons, { 40, 20 } );
	auto* b = block( icons, { 40, 30 } );
	auto* c = block( icons, { 40, 20 } );
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_TRUE( near( a->box, { 0, 0, 40, 20 } ) );
	EXPECT_TRUE( near( b->box, { 50, 0, 40, 30 } ) );
	EXPECT_TRUE( near( c->box, { 0, 40, 40, 20 } ) );
	EXPECT_NEAR( icons->box.w, 60.0f, 1e-3f ); // (it fits its rows)
	delete root;
})

// a click checks a box (and unchecks it), and it tells what it is now
TEST(GuiWidgets_ACheckboxIsCheckedByAClick, {
	auto* box = (uf::gui::Checkbox*) uf::gui::make( "checkbox" );
	uf::stl::vector<bool> told;
	box->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { told.emplace_back( e.value.as<bool>( false ) ); } );
	box->fire( uf::gui::Event{ "click" } );
	box->fire( uf::gui::Event{ "click" } );
	EXPECT_FALSE( box->checked );
	EXPECT_EQ( told.size(), (size_t) 2 );
	EXPECT_TRUE( told[0] && !told[1] );
	box->enabled = false;
	box->fire( uf::gui::Event{ "click" } );
	EXPECT_FALSE( box->checked );
	delete box;
})

// a slider's value is kept between its ends and rounded to its decimals; only a value that is another is a change; a step is a twentieth of it
TEST(GuiWidgets_ASlidersValueIsClampedAndRounded, {
	auto* slider = (uf::gui::Slider*) uf::gui::make( "slider" );
	slider->min = 0; slider->max = 5; slider->decimals = 1;
	int changes = 0;
	slider->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& ) { ++changes; } );
	slider->to( 1.234f );
	EXPECT_NEAR( slider->value, 1.2f, 1e-5f );
	slider->to( 1.24f );
	slider->to( 9.0f );
	EXPECT_NEAR( slider->value, 5.0f, 1e-5f );
	EXPECT_EQ( changes, 2 );
	slider->fire( uf::gui::Event{ "step", {}, -1.0f } );
	EXPECT_NEAR( slider->value, 4.7f, 1e-5f ); // (5 / 20, to a decimal)
	delete slider;
})

// a field is typed into at its caret, a key at a time; a numeric one keeps what a number has; Enter submits it and lets the keyboard go
TEST(GuiWidgets_AnEntryIsTypedIntoAtItsCaret, {
	auto* entry = (uf::gui::Entry*) uf::gui::make( "entry" );
	uf::stl::string submitted;
	entry->on( "submit", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { submitted = e.value.as<uf::stl::string>( "" ); } );
	entry->insert( "abc" );
	entry->key( "Left", false );
	entry->insert( "X" );
	EXPECT_EQ( entry->text, uf::stl::string( "abXc" ) );
	entry->key( "BackSpace", false );
	entry->key( "Home", false );
	entry->key( "Delete", false );
	EXPECT_EQ( entry->text, uf::stl::string( "bc" ) );
	entry->key( "Enter", false );
	EXPECT_EQ( submitted, uf::stl::string( "bc" ) );
	entry->numeric = true; entry->text.clear(); entry->caret = 0;
	entry->insert( "-1a2.5e" );
	EXPECT_EQ( entry->text, uf::stl::string( "-12.5" ) );
	delete entry;
})

// a list's items are its rows; a click on one chooses it, the list tells which, and gives what it stands for
TEST(GuiWidgets_AListsItemsAreRowsToChoose, {
	auto* list = (uf::gui::List*) uf::gui::make( ::parsed( R"({ "kind": "list", "items": [ "a", "b", { "text": "c", "value": 3 } ] })" ) );
	EXPECT_EQ( list->children.size(), (size_t) 3 );
	int told = -1;
	list->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { told = e.value.as<int>( -1 ); } );
	list->children[2]->fire( uf::gui::Event{ "click" } );
	EXPECT_EQ( list->chosen, 2 );
	EXPECT_EQ( told, 2 );
	EXPECT_EQ( list->get( "text" ).as<uf::stl::string>( "" ), uf::stl::string( "c" ) );
	EXPECT_EQ( list->get( "value" ).as<int>( 0 ), 3 );
	delete list;
})

// an item's own keys are its row's: an icon before its text, and the row as tall as it is given; one with an icon is two lines tall at the least
TEST(GuiWidgets_AListsItemsGiveTheirRowsAnIconAndAHeight, {
	auto* list = (uf::gui::List*) uf::gui::make( ::parsed( R"({ "kind": "list", "items": [ { "text": "saved", "icon": "user://saves/x.pack/icon.png", "height": 56, "value": 1 }, { "text": "plain" }, { "text": "pictured", "icon": "a.png" } ] })" ) );
	EXPECT_EQ( list->children.size(), (size_t) 3 );
	if ( list->children.size() == 3 ) {
		const auto* saved = (const uf::gui::Row*) list->children[0];
		EXPECT_EQ( saved->icon, uf::stl::string( "user://saves/x.pack/icon.png" ) );
		EXPECT_EQ( saved->get( "icon" ).as<uf::stl::string>( "" ), saved->icon );
		EXPECT_NEAR( saved->size.y, 56.0f, 1e-3f );
		EXPECT_EQ( saved->value.as<int>( 0 ), 1 );
		EXPECT_TRUE( ( (const uf::gui::Row*) list->children[1] )->icon.empty() );
		EXPECT_GT( list->children[2]->measure( 300.0f ).y, list->children[1]->measure( 300.0f ).y );
	}
	delete list;
})

// a row chosen before the list is laid out (a menu's first choice) is scrolled into view once it is
TEST(GuiWidgets_ARowChosenBeforeTheListIsLaidOutIsShownOnceItIs, {
	ext::json::Value items;
	for ( int i = 0; i < 40; ++i ) items.emplace_back( FMT_FORMAT( "row {}", i ) );
	auto* list = (uf::gui::List*) uf::gui::make( ::parsed( R"({ "kind": "list", "size": [ 200, 120 ] })" ) );
	list->set( "items", items );
	list->set( "chosen", ext::json::Value( 30 ) );
	EXPECT_TRUE( list->revealing );
	for ( int pass = 0; pass < 3; ++pass ) uf::gui::layout( *list, { 0, 0, 800, 600 } );
	EXPECT_FALSE( list->revealing );
	EXPECT_GT( list->scrolled, 0.0f );
	const auto* row = list->rows()[30];
	EXPECT_TRUE( row->box.y >= list->view.y - 0.5f && row->box.y + row->box.w <= list->view.y + list->view.w + 0.5f );
	delete list;
})

// tabs show the page that is chosen; a window's children are under its title bar, and its close hides it unless something takes the close
TEST(GuiWidgets_TabsShowOnePageAndAWindowCloses, {
	auto* tabs = (uf::gui::Tabs*) uf::gui::make( ::parsed( R"({ "kind": "tabs", "active": 1, "children": [ { "title": "A" }, { "title": "B" }, { "title": "C" } ] })" ) );
	uf::gui::layout( *tabs, { 0, 0, 400, 300 } );
	EXPECT_TRUE( !tabs->children[0]->visible && tabs->children[1]->visible && !tabs->children[2]->visible );
	EXPECT_NEAR( tabs->children[1]->box.y, tabs->strip( uf::gui::skinOf( *tabs ) ), 1e-3f );
	delete tabs;

	auto* window = (uf::gui::Window*) uf::gui::make( ::parsed( R"({ "kind": "window", "size": [ 300, 200 ], "children": [ { "dock": "fill" } ] })" ) );
	uf::gui::layout( *window, { 0, 0, 800, 600 } );
	EXPECT_NEAR( window->children[0]->box.y, window->bar( uf::gui::skinOf( *window ) ), 1e-3f );
	window->fire( uf::gui::Event{ "back" } );
	EXPECT_FALSE( window->visible );
	window->visible = true;
	window->on( "close", []( uf::gui::Panel&, const uf::gui::Event& ) {} );
	window->fire( uf::gui::Event{ "back" } );
	EXPECT_TRUE( window->visible );
	delete window;
})

// Up and Down move along a list's rows, and at its ends are not taken (the keys go on to the next); Enter uses the row
TEST(GuiWidgets_AListIsMovedAlongByTheKeys, {
	auto* list = (uf::gui::List*) uf::gui::make( ::parsed( R"({ "kind": "list", "items": [ "a", "b", "c" ] })" ) );
	uf::gui::Event down{ "move", {}, 1.0f }, up{ "move", {}, -1.0f };
	down.keys = up.keys = true;
	EXPECT_TRUE( list->fire( down ) );
	EXPECT_EQ( list->chosen, 0 );
	list->fire( down ); list->fire( down );
	EXPECT_EQ( list->chosen, 2 );
	EXPECT_FALSE( list->fire( down ) );
	EXPECT_EQ( list->chosen, 2 );
	int used = -1;
	list->on( "use", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { used = e.value.as<int>( -1 ); } );
	uf::gui::Event enter{ "click" }; enter.keys = true;
	list->fire( enter );
	EXPECT_EQ( used, 2 );
	list->fire( up );
	EXPECT_EQ( list->chosen, 1 );
	delete list;
})

// a list's columns share what is left of its width; sorted by one, its rows are in that order (numbers as numbers), the chosen one still chosen
TEST(GuiWidgets_AListsColumnsSortItsRows, {
	auto* list = (uf::gui::List*) uf::gui::make( ::parsed( R"({ "kind": "list", "columns": [ { "title": "Name", "width": 100 }, "Mass", { "title": "Note", "width": "25%" } ], "items": [ [ "crate", "10" ], [ "ball", "9" ], { "cells": [ "anvil", "100" ], "value": 7 } ], "chosen": 2 })" ) );
	const auto sp = list->spans( 400 );
	EXPECT_EQ( sp.size(), (size_t) 3 );
	EXPECT_NEAR( sp[1].x, 100.0f, 1e-3f ); EXPECT_NEAR( sp[1].y, 200.0f, 1e-3f ); EXPECT_NEAR( sp[2].y, 100.0f, 1e-3f );
	list->sort( 1, false );
	const auto rows = list->rows();
	EXPECT_EQ( ( (uf::gui::Row*) rows[0] )->text, uf::stl::string( "ball" ) );
	EXPECT_EQ( ( (uf::gui::Row*) rows[2] )->text, uf::stl::string( "anvil" ) );
	EXPECT_EQ( list->chosen, 2 );
	EXPECT_EQ( list->get( "value" ).as<int>( 0 ), 7 );
	list->sort( 0, true );
	EXPECT_EQ( ( (uf::gui::Row*) list->rows()[0] )->text, uf::stl::string( "crate" ) );
	EXPECT_EQ( list->get( "text" ).as<uf::stl::string>( "" ), uf::stl::string( "anvil" ) );
	delete list;
})

// a tree shows the nodes of those that are open; the keys go down what is shown, Right opens a node, Left goes back to what it is in
TEST(GuiWidgets_ATreeIsWalkedByTheKeys, {
	auto* tree = (uf::gui::Tree*) uf::gui::make( ::parsed( R"({ "kind": "tree", "items": [ { "text": "world", "open": true, "children": [ "crate", { "text": "room", "children": [ "lamp" ] } ] }, "sky" ] })" ) );
	EXPECT_EQ( tree->shown().size(), (size_t) 4 ); // world, crate, room, sky
	uf::gui::Event down{ "move", {}, 1.0f }, right{ "step", {}, 1.0f }, left{ "step", {}, -1.0f };
	down.keys = right.keys = left.keys = true;
	for ( int i = 0; i < 3; ++i ) tree->fire( down );
	EXPECT_EQ( tree->get( "path" ).as<uf::stl::string>( "" ), uf::stl::string( "world/room" ) );
	tree->fire( right );
	EXPECT_EQ( tree->shown().size(), (size_t) 5 );
	tree->fire( right );
	EXPECT_EQ( tree->get( "path" ).as<uf::stl::string>( "" ), uf::stl::string( "world/room/lamp" ) );
	tree->fire( left );
	EXPECT_EQ( tree->get( "text" ).as<uf::stl::string>( "" ), uf::stl::string( "room" ) );
	tree->fire( left );
	EXPECT_EQ( tree->shown().size(), (size_t) 4 );
	delete tree;
})

// a dropdown's list opens over everything; a row clicked in it is chosen and closes it, the keys only move along it
TEST(GuiWidgets_ADropdownChoosesFromItsPopup, {
	auto* dropdown = (uf::gui::Dropdown*) uf::gui::make( ::parsed( R"({ "kind": "dropdown", "items": [ "low", "medium", { "text": "high", "value": 3 } ] })" ) );
	int told = -1;
	dropdown->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { told = e.value.as<int>( -1 ); } );
	dropdown->fire( uf::gui::Event{ "click" } );
	EXPECT_TRUE( dropdown->popup != NULL );
	auto* list = (uf::gui::List*) dropdown->popup->panel;
	uf::gui::Event down{ "move", {}, 1.0f }; down.keys = true;
	list->fire( down );
	EXPECT_TRUE( dropdown->popup != NULL && dropdown->chosen == -1 );
	list->rows()[2]->fire( uf::gui::Event{ "click" } );
	EXPECT_TRUE( dropdown->popup == NULL );
	EXPECT_EQ( told, 2 );
	EXPECT_EQ( dropdown->get( "value" ).as<int>( 0 ), 3 );
	EXPECT_EQ( dropdown->get( "text" ).as<uf::stl::string>( "" ), uf::stl::string( "high" ) );
	delete dropdown;
})

// a skin's part from an image is cut in nine: its corners as they are, its edges and middle stretched (edges wider than the box narrowed)
TEST(GuiSkin_AnImagePartIsCutInNine, {
	const auto s = uf::gui::parseSkin( ::parsed( R"({ "images": { "button": { "image": "/materials/icon.png", "uv": [ 0, 0, 64, 32 ], "border": 8, "scale": 2 } } })" ) );
	const auto* part = s.image( "button" );
	EXPECT_TRUE( part != NULL && s.image( "window" ) == NULL );
	EXPECT_TRUE( near( part->border, { 8, 8, 8, 8 } ) );
	pod::Vector4f boxes[9], uvs[9];
	uf::gui::paint::slices( { 0, 0, 100, 40 }, { 16, 16, 16, 16 }, { 0, 0, 1, 0.5f }, { 0.125f, 0.25f, 0.125f, 0.25f }, boxes, uvs );
	EXPECT_TRUE( near( boxes[0], { 0, 0, 16, 16 } ) );
	EXPECT_TRUE( near( boxes[4], { 16, 16, 68, 8 } ) );
	EXPECT_TRUE( near( boxes[8], { 84, 24, 16, 16 } ) );
	EXPECT_TRUE( near( uvs[4], { 0.125f, 0.25f, 0.875f, 0.25f } ) );
	uf::gui::paint::slices( { 0, 0, 20, 40 }, { 16, 16, 16, 16 }, { 0, 0, 1, 1 }, { 0.25f, 0.25f, 0.25f, 0.25f }, boxes, uvs );
	EXPECT_TRUE( near( boxes[0], { 0, 0, 10, 16 } ) ); // (16 + 16 across a box of 20: 10 each)
})

namespace {
	void drawnAsLaidOut( uf::gui::Panel& p ) { p.drawn = p.box; for ( auto* c : p.children ) drawnAsLaidOut( *c ); }
}

// a number is dragged by its speed (past a few pixels: a click is not a drag), clamped and rounded; clicked, it is typed into, Enter keeps what was typed, Escape lets it go
TEST(GuiFields_ANumberIsDraggedOrTyped, {
	auto* number = (uf::gui::Number*) uf::gui::make( ::parsed( R"({ "kind": "number", "value": 1, "speed": 0.5, "min": 0, "max": 20 })" ) );
	int told = 0;
	number->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& ) { ++told; } );
	number->fire( uf::gui::Event{ "press" } );
	number->fire( uf::gui::Event{ "drag", {}, 0.0f, { 10, 0 } } );
	EXPECT_NEAR( number->value, 6.0, 1e-9 );
	number->fire( uf::gui::Event{ "drag", {}, 0.0f, { 100, 0 } } );
	EXPECT_NEAR( number->value, 20.0, 1e-9 );
	number->fire( uf::gui::Event{ "release" } );
	EXPECT_FALSE( number->typing() );
	EXPECT_EQ( told, 2 );
	// a click: typed into
	number->fire( uf::gui::Event{ "press" } );
	number->fire( uf::gui::Event{ "release" } );
	EXPECT_TRUE( number->typing() );
	number->text.clear(); number->caret = 0;
	number->insert( "12.5" );
	number->key( "Enter", false );
	EXPECT_NEAR( number->value, 12.5, 1e-9 );
	number->fire( uf::gui::Event{ "press" } ); number->fire( uf::gui::Event{ "release" } );
	number->insert( "999" );
	number->key( "Escape", false );
	EXPECT_NEAR( number->value, 12.5, 1e-9 );
	number->integer = true; number->to( 3.6 );
	EXPECT_NEAR( number->value, 4.0, 1e-9 );
	delete number;
})

// a vector's numbers are its value's; one of them changed is the vector changed, all of it told
TEST(GuiFields_AVectorTellsAllOfIt, {
	auto* vector = (uf::gui::Vector*) uf::gui::make( ::parsed( R"({ "kind": "vector", "value": [ 1, 2, 3 ], "speed": 1 })" ) );
	EXPECT_EQ( vector->numbers().size(), (size_t) 3 );
	ext::json::Value told;
	vector->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { told = e.value; } );
	vector->numbers()[1]->to( 5.0 );
	EXPECT_TRUE( told.is_array() && told.size() == 3 );
	EXPECT_NEAR( told[1].as<float>( 0 ), 5.0f, 1e-6f );
	EXPECT_NEAR( vector->numbers()[0]->speed, 1.0f, 1e-6f );
	delete vector;
})

// a section's children are shown while it is open; closed it is as tall as its header, and a click on it opens it again
TEST(GuiFields_ASectionOpensAndCloses, {
	auto* root = uf::gui::make( "panel" );
	auto* section = (uf::gui::Section*) root->add( uf::gui::make( ::parsed( R"({ "kind": "section", "title": "Transform", "padding": 4, "children": [ { "dock": "top", "height": 50 } ] })" ) ) );
	uf::gui::layout( *root, { 0, 0, 400, 400 } );
	const float header = section->header( uf::gui::skinOf( *section ) );
	EXPECT_NEAR( section->box.w, header + 50.0f + 8.0f, 1e-3f );
	section->set( "open", ext::json::Value( false ) );
	uf::gui::layout( *root, { 0, 0, 400, 400 } );
	EXPECT_FALSE( section->children[0]->visible );
	EXPECT_NEAR( section->box.w, header, 1e-3f );
	uf::gui::Event enter{ "click" }; enter.keys = true;
	section->fire( enter );
	EXPECT_TRUE( section->open && section->children[0]->visible );
	delete root;
})

// what is wider than a panel that scrolls across is laid out as wide as it is, moved left by how far it is scrolled; a docked panel's edge sizes it, between its limits
TEST(GuiFields_ScrolledAcrossAndSizedByAnEdge, {
	auto* root = uf::gui::make( "panel" );
	auto* side = root->add( uf::gui::make( ::parsed( R"({ "dock": "left", "width": 100, "resizable": [ 50, 200 ], "scroll": "x" })" ) ) );
	auto* wide = side->add( uf::gui::make( ::parsed( R"({ "dock": "top", "width": 300, "height": 20 })" ) ) );
	side->scrolledX = 1000;
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_NEAR( side->contentX, 300.0f, 1e-3f );
	EXPECT_NEAR( wide->box.z, 300.0f, 1e-3f );
	EXPECT_NEAR( side->scrolledX, 200.0f, 1e-3f );
	EXPECT_NEAR( wide->box.x, -200.0f, 1e-3f );
	::drawnAsLaidOut( *root );
	side->fire( uf::gui::Event{ "press", { 97, 300 } } );
	side->fire( uf::gui::Event{ "drag", { 127, 300 }, 0.0f, { 30, 0 } } );
	EXPECT_NEAR( side->size.x, 130.0f, 1e-3f );
	uf::gui::layout( *root, { 0, 0, 800, 600 } ); ::drawnAsLaidOut( *root );
	side->fire( uf::gui::Event{ "drag", { 400, 300 }, 0.0f, { 300, 0 } } );
	EXPECT_NEAR( side->size.x, 200.0f, 1e-3f );
	side->fire( uf::gui::Event{ "release" } );
	delete root;
})

// a popup list tells what was picked, once, and is gone
TEST(GuiFields_APopupTellsWhatWasPicked, {
	auto* owner = uf::gui::make( "button" );
	int picked = -2, calls = 0;
	auto* root = uf::gui::popup( *owner, ::parsed( R"([ "Duplicate", "Delete" ])" ), { 10, 10, 0, 0 }, -1, [&]( int i ) { picked = i; ++calls; } );
	EXPECT_TRUE( root != NULL );
	auto* list = (uf::gui::List*) root->panel;
	list->rows()[1]->fire( uf::gui::Event{ "click" } );
	EXPECT_EQ( picked, 1 );
	list->fire( uf::gui::Event{ "back" } ); // (closed already: not told again)
	EXPECT_EQ( calls, 1 );
	delete owner;
})
