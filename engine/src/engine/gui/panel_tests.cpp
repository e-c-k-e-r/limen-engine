#include <limen/engine/gui/panel.h>
#include <limen/utils/tests/tests.h>

namespace {
	void drawnAsLaid( limen::gui::Panel& p ) { p.drawn = p.box; for ( auto* c : p.children ) drawnAsLaid( *c ); }
	limen::gui::Panel* sized( limen::gui::Panel* parent, limen::gui::Dock dock, const pod::Vector2f& size, const pod::Vector4f& margin = {} ) {
		auto* p = parent->add( limen::gui::make( "panel" ) );
		p->dock = dock; p->size = size; p->margin = margin;
		return p;
	}
	bool near( const pod::Vector4f& a, const pod::Vector4f& b ) { return std::fabs( a.x - b.x ) < 1e-3f && std::fabs( a.y - b.y ) < 1e-3f && std::fabs( a.z - b.z ) < 1e-3f && std::fabs( a.w - b.w ) < 1e-3f; }
}

// docked panels take the edges of what their parent has left, in order, and one that fills takes the rest (`test GuiPanel`)
TEST(GuiPanel_DocksTakeTheEdgesInOrderAndFillTakesTheRest, {
	auto* root = limen::gui::make( "panel" );
	root->padding = { 10, 10, 10, 10 };
	auto* top = sized( root, limen::gui::Dock::TOP, { 0, 40 }, { 0, 0, 0, 5 } );
	auto* fill = sized( root, limen::gui::Dock::FILL, {} );
	auto* left = sized( root, limen::gui::Dock::LEFT, { 100, 0 } );
	auto* bottom = sized( root, limen::gui::Dock::BOTTOM, { 0, 30 } );
	limen::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_TRUE( near( root->box, { 0, 0, 800, 600 } ) ); // (saying nothing of its size, all of what it is in)
	EXPECT_TRUE( near( top->box, { 10, 10, 780, 40 } ) );
	EXPECT_TRUE( near( left->box, { 10, 55, 100, 535 } ) );
	EXPECT_TRUE( near( bottom->box, { 110, 560, 680, 30 } ) );
	EXPECT_TRUE( near( fill->box, { 110, 55, 680, 505 } ) ); // (what fills is laid out after the edges, wherever it is in the list)
	delete root;
})

// a panel's pivot is put at its anchor in the parent's inside, then moved by its position; a part of a size is of that inside
TEST(GuiPanel_ItsPivotGoesToItsAnchor, {
	auto* root = limen::gui::make( "panel" );
	auto* middle = root->add( limen::gui::make( "panel" ) );
	middle->anchor = middle->pivot = { 0.5f, 0.5f }; middle->size = { 200, 100 }; middle->position = { 10, -20 };
	auto* corner = root->add( limen::gui::make( "panel" ) );
	corner->anchor = corner->pivot = { 1, 1 }; corner->part = { 0.5f, 0.25f };
	limen::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_TRUE( near( middle->box, { 310, 230, 200, 100 } ) );
	EXPECT_TRUE( near( corner->box, { 400, 450, 400, 150 } ) );
	delete root;
})

// a panel that fits what it holds is as tall as its docked children, their margins and its padding
TEST(GuiPanel_FitTakesItsChildren, {
	auto* root = limen::gui::make( "panel" );
	auto* card = root->add( limen::gui::make( "panel" ) );
	card->size = { 300, 0 }; card->fit = true; card->padding = { 10, 10, 10, 10 };
	sized( card, limen::gui::Dock::TOP, { 0, 20 }, { 0, 0, 0, 5 } );
	sized( card, limen::gui::Dock::TOP, { 0, 20 }, { 0, 0, 0, 5 } );
	limen::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_NEAR( card->box.z, 300.0f, 1e-3f );
	EXPECT_NEAR( card->box.w, 70.0f, 1e-3f );
	delete root;
})

// the mouse goes to the front-most panel under it that takes it; a bare container lets it through to what is under it
TEST(GuiPanel_TheMouseGoesToTheFrontMostThatTakesIt, {
	auto* root = limen::gui::make( "panel" );
	auto* back = root->add( limen::gui::make( "panel" ) ); back->size = { 200, 200 }; back->ground = { 0, 0, 0, 1 };
	auto* front = root->add( limen::gui::make( "button" ) ); front->size = { 100, 100 }; front->position = { 150, 150 };
	limen::gui::layout( *root, { 0, 0, 800, 600 } );
	drawnAsLaid( *root );
	EXPECT_TRUE( root->at( { 175, 175 } ) == front );
	EXPECT_TRUE( root->at( { 50, 50 } ) == back );
	EXPECT_TRUE( root->at( { 500, 500 } ) == NULL );
	front->visible = false;
	EXPECT_TRUE( root->at( { 175, 175 } ) == back );
	delete root;
})

// a definition makes its tree, a panel of it is found by name, and what is set is what is got
TEST(GuiPanel_ADefinitionMakesItsTree, {
	ext::json::Value definition;
	ext::json::decode( definition, limen::stl::string( R"({ "name": "root", "children": [ { "kind": "panel", "name": "bar", "dock": "top", "children": [ { "kind": "button", "name": "go", "text": "Go", "size": [ "50%", 30 ] } ] } ] })" ) );
	auto* root = limen::gui::make( definition );
	EXPECT_TRUE( root != NULL );
	auto* go = root->find( "go" );
	EXPECT_TRUE( go != NULL && go->kind == "button" );
	EXPECT_EQ( go->get( "text" ).as<limen::stl::string>(), limen::stl::string( "Go" ) );
	EXPECT_EQ( go->get( "size" )[0].as<limen::stl::string>(), limen::stl::string( "50%" ) );
	EXPECT_NEAR( go->get( "size" )[1].as<float>(), 30.0f, 1e-6f );
	EXPECT_TRUE( go->set( "alpha", ext::json::Value( 0.5 ) ) );
	EXPECT_NEAR( go->get( "alpha" ).as<float>(), 0.5f, 1e-6f );
	EXPECT_FALSE( go->set( "nonsense", ext::json::Value( 1 ) ) );
	EXPECT_TRUE( limen::gui::find( go->id ) == go );
	const uint32_t id = go->id;
	delete root;
	EXPECT_TRUE( limen::gui::find( id ) == NULL ); // (a script's handle to it is now nothing)
})

// an event no one took goes to the parent: a click on what is in a button is the button's
TEST(GuiPanel_AnEventNoOneTookGoesToTheParent, {
	auto* button = limen::gui::make( "button" );
	auto* inside = button->add( limen::gui::make( "image" ) );
	int clicks = 0, entered = 0;
	button->on( "click", [&]( limen::gui::Panel& p, const limen::gui::Event& ) { if ( &p == button ) ++clicks; } );
	button->on( "enter", [&]( limen::gui::Panel&, const limen::gui::Event& ) { ++entered; } );
	EXPECT_TRUE( inside->fire( limen::gui::Event{ "click" } ) );
	EXPECT_FALSE( inside->fire( limen::gui::Event{ "enter" } ) ); // (entering is each panel's own)
	EXPECT_EQ( clicks, 1 );
	EXPECT_EQ( entered, 0 );
	delete button;
})
