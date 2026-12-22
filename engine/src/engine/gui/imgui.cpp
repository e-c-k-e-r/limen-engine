// imgui's widgets in a panel (limen::gui::Imgui): a context a panel, laid out in its box, drawn through the Gui's triangles in the panel's place
#include "common.h"
#include <limen/utils/io/inputs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/time/time.h>
#include <limen/utils/memory/unordered_map.h>
#include <cfloat>
#include <memory>

#if LIMEN_USE_IMGUI
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

struct limen::gui::Imgui::State {
	ImGuiContext* context = NULL;
	float scale = 0.0f; // the Gui scale its style's sizes were scaled to
	bool blurred = false; // the keyboard was taken from it: its field let go next frame
};

namespace {
	// images by what ImGui::Image is given (an index from 1, not a pointer)
	limen::stl::vector<limen::stl::string>& textures() { static limen::stl::vector<limen::stl::string> list; return list; }
	ImTextureID textureOf( const limen::stl::string& name ) {
		auto& list = ::textures();
		auto it = std::find( list.begin(), list.end(), name );
		if ( it == list.end() ) it = list.insert( list.end(), name );
		return (ImTextureID) (uintptr_t) ( it - list.begin() + 1 );
	}
	limen::stl::string nameOf( ImTextureID id ) {
		const auto index = (uintptr_t) id;
		const auto& list = ::textures();
		return index >= 1 && index <= list.size() ? list[index - 1] : limen::stl::string( "" );
	}

	// a font at a size, the contexts' to share: its glyphs an image of the Gui's
	struct Atlas { std::unique_ptr<ImFontAtlas> fonts; };
	limen::stl::unordered_map<limen::stl::string, Atlas>& atlases() { static limen::stl::unordered_map<limen::stl::string, Atlas> map; return map; }
	ImFontAtlas* atlasOf( const limen::stl::string& font, float pixels ) {
		const auto key = FMT_FORMAT( "{}@{}", font, (int) pixels );
		auto& atlas = ::atlases()[key];
		if ( atlas.fonts ) return atlas.fonts.get();
		atlas.fonts = std::make_unique<ImFontAtlas>();
		const bool whole = !font.empty() && ( font[0] == '/' || ( font.size() > 1 && font[1] == ':' ) );
		limen::stl::vector<uint8_t> bytes;
		ImFontConfig config;
		config.OversampleH = 2;
		if ( !font.empty() && limen::io::readAsBuffer( bytes, whole ? font : limen::io::root + "/fonts/" + font ) && !bytes.empty() ) {
			void* data = IM_ALLOC( bytes.size() ); // (the atlas frees it)
			memcpy( data, bytes.data(), bytes.size() );
			atlas.fonts->AddFontFromMemoryTTF( data, (int) bytes.size(), pixels, &config );
		} else {
			config.SizePixels = pixels;
			atlas.fonts->AddFontDefault( &config );
		}
		unsigned char* rgba = NULL; int w = 0, h = 0;
		atlas.fonts->GetTexDataAsRGBA32( &rgba, &w, &h );
		const auto name = "imgui://" + key;
		limen::gui::image( name, rgba, { (unsigned) w, (unsigned) h } );
		atlas.fonts->SetTexID( ::textureOf( name ) );
		atlas.fonts->ClearTexData();
		return atlas.fonts.get();
	}

	ImVec4 v4( const pod::Vector4f& c ) { return { c.x, c.y, c.z, c.w }; }
	ImVec4 opaque( const pod::Vector4f& c ) { return { c.x, c.y, c.z, std::max( 0.95f, c.w ) }; }
	// the skin's colours on imgui's parts
	void colour( ImGuiStyle& style, const limen::gui::Skin& skin, float s ) {
		auto* c = style.Colors;
		c[ImGuiCol_Text] = v4( skin.text );
		c[ImGuiCol_TextDisabled] = v4( skin.dim );
		c[ImGuiCol_WindowBg] = c[ImGuiCol_ChildBg] = { 0, 0, 0, 0 }; // (the panel's own ground)
		c[ImGuiCol_PopupBg] = opaque( skin.ground );
		c[ImGuiCol_Border] = v4( skin.light );
		c[ImGuiCol_FrameBg] = v4( skin.field );
		c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] = c[ImGuiCol_TabHovered] = v4( skin.hover );
		c[ImGuiCol_FrameBgActive] = c[ImGuiCol_ButtonActive] = c[ImGuiCol_HeaderActive] = v4( skin.press );
		c[ImGuiCol_Button] = c[ImGuiCol_Tab] = v4( skin.button );
		c[ImGuiCol_Header] = c[ImGuiCol_TabActive] = c[ImGuiCol_TextSelectedBg] = v4( skin.selection );
		c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] = c[ImGuiCol_PlotLines] = c[ImGuiCol_PlotHistogram] = c[ImGuiCol_NavHighlight] = v4( skin.accent );
		c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_MenuBarBg] = v4( skin.title );
		c[ImGuiCol_ScrollbarBg] = { 0, 0, 0, 0 };
		c[ImGuiCol_ScrollbarGrab] = v4( skin.button ); c[ImGuiCol_ScrollbarGrabHovered] = v4( skin.hover ); c[ImGuiCol_ScrollbarGrabActive] = v4( skin.press );
		c[ImGuiCol_Separator] = c[ImGuiCol_TableBorderLight] = c[ImGuiCol_TableBorderStrong] = v4( skin.light );
		style.FrameRounding = style.GrabRounding = style.TabRounding = skin.roundControl * s;
		style.PopupRounding = style.ChildRounding = skin.round * s;
	}

	ImGuiKey keyOf( const limen::stl::string& name ) {
		static const limen::stl::unordered_map<limen::stl::string, ImGuiKey> keys = {
			{ "Enter", ImGuiKey_Enter }, { "BackSpace", ImGuiKey_Backspace }, { "Tab", ImGuiKey_Tab }, { "Escape", ImGuiKey_Escape }, { "Delete", ImGuiKey_Delete }, { "Insert", ImGuiKey_Insert },
			{ "Left", ImGuiKey_LeftArrow }, { "Right", ImGuiKey_RightArrow }, { "Up", ImGuiKey_UpArrow }, { "Down", ImGuiKey_DownArrow },
			{ "Home", ImGuiKey_Home }, { "End", ImGuiKey_End }, { "PageUp", ImGuiKey_PageUp }, { "PageDown", ImGuiKey_PageDown }, { "Space", ImGuiKey_Space }, { "space", ImGuiKey_Space },
		};
		if ( auto it = keys.find( name ); it != keys.end() ) return it->second;
		// letters for the shortcuts (X11 names them in lower case)
		if ( name.size() == 1 && std::isalpha( (unsigned char) name[0] ) ) return (ImGuiKey) ( ImGuiKey_A + ( std::toupper( (unsigned char) name[0] ) - 'A' ) );
		return ImGuiKey_None;
	}

	// the draw lists as the Gui's triangles, moved to the panel's place
	void emit( const ImDrawData& data, const pod::Vector2f& origin, float alpha ) {
		limen::stl::vector<limen::gui::Vertex> vertices;
		limen::stl::vector<uint32_t> indices;
		for ( int n = 0; n < data.CmdListsCount; ++n ) {
			const ImDrawList* list = data.CmdLists[n];
			for ( const auto& cmd : list->CmdBuffer ) {
				if ( cmd.UserCallback || cmd.ElemCount == 0 ) continue;
				vertices.clear(); indices.clear();
				vertices.reserve( cmd.ElemCount ); indices.reserve( cmd.ElemCount );
				for ( unsigned i = 0; i < cmd.ElemCount; ++i ) {
					const auto& v = list->VtxBuffer[cmd.VtxOffset + list->IdxBuffer[cmd.IdxOffset + i]];
					const pod::Vector4f colour = { ( ( v.col >> IM_COL32_R_SHIFT ) & 0xFF ) / 255.0f, ( ( v.col >> IM_COL32_G_SHIFT ) & 0xFF ) / 255.0f, ( ( v.col >> IM_COL32_B_SHIFT ) & 0xFF ) / 255.0f, ( ( v.col >> IM_COL32_A_SHIFT ) & 0xFF ) / 255.0f * alpha };
					vertices.emplace_back( limen::gui::Vertex{ { v.pos.x + origin.x, v.pos.y + origin.y }, { v.uv.x, v.uv.y }, colour } );
					indices.emplace_back( i );
				}
				const pod::Vector4f clip = { cmd.ClipRect.x + origin.x, cmd.ClipRect.y + origin.y, cmd.ClipRect.z - cmd.ClipRect.x, cmd.ClipRect.w - cmd.ClipRect.y };
				limen::gui::triangles( vertices, indices, ::nameOf( cmd.GetTexID() ), clip );
			}
		}
	}
}

void* limen::gui::Imgui::texture( const limen::stl::string& filename ) { return (void*) ::textureOf( filename ); }

namespace { limen::gui::Root* demo = NULL; }
limen::stl::string limen::gui::imguiDemo() {
	if ( ::demo ) { limen::gui::bury( ::demo ); ::demo = NULL; return "imgui's demo closed"; }
	auto* window = new Window;
	window->name = "imgui-demo"; window->title = "imgui"; window->sizable = true;
	window->size = { 900, 640 }; window->anchor = window->pivot = { 0.5f, 0.5f };
	auto* panel = new Imgui;
	panel->name = "imgui"; panel->dock = Dock::FILL;
	panel->content = [placed = false]() mutable {
		ImGui::ShowDemoWindow();
		// (it puts itself at 650, 20 of the screen it thinks it has: at the panel's corner, its size, once)
		if ( !placed ) { ImGui::SetWindowPos( "Dear ImGui Demo", { 0, 0 } ); ImGui::SetWindowSize( "Dear ImGui Demo", ImGui::GetIO().DisplaySize ); placed = true; }
	};
	panel->parent = window; window->children.emplace_back( panel );
	auto* root = new Root;
	root->panel = window; root->modal = true; root->layer = 1 << 16;
	const auto close = [root]( Panel&, const Event& ) { if ( ::demo == root ) ::demo = NULL; limen::gui::bury( root ); };
	window->on( "close", close );
	window->on( "back", close );
	limen::gui::attach( *root );
	::demo = root;
	return "imgui's demo opened";
}

limen::gui::Imgui::~Imgui() {
	if ( !state ) return;
	if ( state->context ) ImGui::DestroyContext( state->context );
	delete state;
	state = NULL;
}
bool limen::gui::Imgui::act( const Event& event ) {
	// (the mouse is imgui's in it: not a scroll of what it is in, nor a drag of it)
	if ( event.type == "wheel" || event.type == "press" || event.type == "drag" || event.type == "release" || event.type == "click" || event.type == "double" ) return true;
	return Panel::act( event );
}
void limen::gui::Imgui::blur() { if ( state ) state->blurred = true; }

void limen::gui::Imgui::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	if ( !content ) return;
	const float s = limen::gui::scale();
	// in the screen's pixels, whole ones (its glyphs where its atlas has them)
	const pod::Vector2f origin = { std::round( box.x * s ), std::round( box.y * s ) };
	const pod::Vector2f size = { std::round( box.z * s ), std::round( box.w * s ) };
	if ( size.x < 1.0f || size.y < 1.0f ) return;
	auto* self = const_cast<Imgui*>( this );
	if ( !state ) state = new State;
	auto* fonts = ::atlasOf( skin.font, std::round( skin.size * s ) );
	if ( !state->context ) state->context = ImGui::CreateContext( fonts );
	ImGuiContext* previous = ImGui::GetCurrentContext();
	ImGui::SetCurrentContext( state->context );
	ImGuiIO& io = ImGui::GetIO();
	if ( !state->scale ) { io.IniFilename = NULL; io.LogFilename = NULL; io.BackendPlatformName = "limen::gui::Imgui"; io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange; }
	io.Fonts = fonts;
	if ( state->scale != s ) {
		ImGui::GetStyle() = ImGuiStyle();
		ImGui::StyleColorsDark();
		ImGui::GetStyle().ScaleAllSizes( s );
		state->scale = s;
	}
	::colour( ImGui::GetStyle(), skin, s );
	io.DisplaySize = { size.x, size.y };
	io.DeltaTime = limen::time::delta > 0 ? (float) limen::time::delta : 1.0f / 60.0f;

	// the mouse: where it is while it is over it or a press on it is held (else nowhere: a press is one outside, its popups close and its field lets go)
	{
		using namespace limen::inputs::kbm::states;
		const bool over = hovered || pressed;
		const auto at = limen::gui::mouse();
		if ( over ) io.AddMousePosEvent( at.x * s - origin.x, at.y * s - origin.y );
		else io.AddMousePosEvent( -FLT_MAX, -FLT_MAX );
		io.AddMouseButtonEvent( ImGuiMouseButton_Left, Mouse1 && ( pressed || !hovered ) ); // (not one that began on something else and came over it)
		io.AddMouseButtonEvent( ImGuiMouseButton_Right, Mouse2 );
		io.AddMouseButtonEvent( ImGuiMouseButton_Middle, Mouse3 );
		if ( hovered && MouseWheel != 0 ) io.AddMouseWheelEvent( 0.0f, MouseWheel / 120.0f ); // (a notch is 120)
	}
	// the keys while it has the keyboard
	if ( limen::gui::keyboard::holder() == this && limen::inputs::focused() == this ) {
		using namespace limen::inputs::kbm::states;
		io.AddKeyEvent( ImGuiKey_ModCtrl, LControl || RControl ); io.AddKeyEvent( ImGuiKey_ModShift, LShift || RShift ); io.AddKeyEvent( ImGuiKey_ModAlt, LAlt || RAlt );
		for ( const auto& event : limen::inputs::events() ) {
			if ( event.type == limen::inputs::Event::TEXT ) { io.AddInputCharactersUTF8( event.text.c_str() ); continue; }
			if ( auto key = ::keyOf( event.text ); key != ImGuiKey_None ) io.AddKeyEvent( key, event.pressed );
		}
	}

	ImGui::NewFrame();
	if ( state->blurred ) { ImGui::ClearActiveID(); state->blurred = false; }
	ImGui::SetNextWindowPos( { 0, 0 } );
	ImGui::SetNextWindowSize( { size.x, size.y } );
	ImGui::Begin( "##panel", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground );
	content();
	ImGui::End();
	ImGui::Render();
	::emit( *ImGui::GetDrawData(), origin, alpha );

	// a field of it typed into has the keyboard, until it is let go
	const bool typing = io.WantTextInput;
	ImGui::SetCurrentContext( previous );
	if ( typing && limen::gui::keyboard::holder() != this ) limen::gui::keyboard::take( *self );
	else if ( !typing && limen::gui::keyboard::holder() == this ) limen::gui::keyboard::give( *self );
}
#else
struct limen::gui::Imgui::State {};
limen::gui::Imgui::~Imgui() { delete state; }
bool limen::gui::Imgui::act( const Event& event ) { return Panel::act( event ); }
void limen::gui::Imgui::blur() {}
void* limen::gui::Imgui::texture( const limen::stl::string& ) { return NULL; }
limen::stl::string limen::gui::imguiDemo() { return "error: no imgui in this build"; }
void limen::gui::Imgui::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const { Panel::draw( skin, box, alpha, scale ); }
#endif
