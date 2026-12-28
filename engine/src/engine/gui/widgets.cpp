#include "common.h"
#include <limen/utils/time/time.h>
#include <limen/utils/string/ext.h>

using limen::gui::widgets::scaleOf;
using limen::gui::widgets::tell;
using limen::gui::widgets::words;
using limen::gui::widgets::contain;

void limen::gui::widgets::words( const Skin& skin, const pod::Vector4f& box, const limen::stl::string& text, float align, float scale, const pod::Vector4f& colour, float pad, bool mono ) {
	if ( text.empty() || colour.w <= 0.0f ) return;
	const limen::gui::Style st = { .size = skin.size * scale, .color = colour, .mono = mono, .font = mono ? skin.monoFace : skin.face };
	const auto s = limen::gui::measure( text, st );
	const float inside = box.z - pad * 2.0f * scale;
	limen::gui::text( { box.x + pad * scale + ( inside - s.x ) * align, box.y + ( box.w - s.y ) * 0.5f }, text, st );
}
void limen::gui::widgets::arrow( const pod::Vector4f& b, bool down, const pod::Vector4f& colour ) {
	const pod::Vector2f c = { b.x + b.z * 0.5f, b.y + b.w * 0.5f };
	const float h = std::min( b.z, b.w ) * 0.5f;
	if ( down ) limen::gui::quad( { c.x - h, c.y - h * 0.5f }, { c.x + h, c.y - h * 0.5f }, { c.x, c.y + h * 0.5f }, { c.x, c.y + h * 0.5f }, colour );
	else limen::gui::quad( { c.x - h * 0.5f, c.y - h }, { c.x + h * 0.5f, c.y }, { c.x - h * 0.5f, c.y + h }, { c.x - h * 0.5f, c.y + h }, colour );
}
void limen::gui::widgets::contain( const pod::Vector4f& box, const limen::stl::string& image, const pod::Vector4f& colour ) {
	const auto natural = limen::gui::imageSize( image );
	if ( natural.x <= 0.0f || natural.y <= 0.0f ) return;
	const float aspect = natural.x / natural.y;
	const pod::Vector2f s = aspect > box.z / std::max( 1.0f, box.w ) ? pod::Vector2f{ box.z, box.z / aspect } : pod::Vector2f{ box.w * aspect, box.w };
	limen::gui::image( { box.x + ( box.z - s.x ) * 0.5f, box.y + ( box.w - s.y ) * 0.5f, s.x, s.y }, image, { 0, 0, 1, 1 }, colour );
}

namespace {
	namespace v = limen::gui::values;
	namespace paint = limen::gui::paint;
	ext::json::Value boolean( bool b ) { ext::json::Value j; j = b; return j; }
	bool isKey( const limen::stl::string& name, const char* wanted ) { return limen::string::lowercase( name ) == limen::string::lowercase( wanted ); }
	size_t back( const limen::stl::string& s, size_t at ) { if ( !at ) return 0; do --at; while ( at > 0 && ( (uint8_t) s[at] & 0xC0 ) == 0x80 ); return at; }
	size_t forward( const limen::stl::string& s, size_t at ) { if ( at >= s.size() ) return s.size(); do ++at; while ( at < s.size() && ( (uint8_t) s[at] & 0xC0 ) == 0x80 ); return at; }
}

// text
limen::gui::Style limen::gui::Label::styled( const Skin& skin ) const {
	auto s = style;
	if ( s.size <= 0.0f ) s.size = skin.size;
	if ( s.color.w <= 0.0f ) s.color = skin.text;
	if ( s.font < 0 ) s.font = s.mono ? skin.monoFace : skin.face;
	return s;
}
limen::stl::vector<limen::stl::string> limen::gui::Label::lines( float width ) const {
	limen::stl::vector<limen::stl::string> out;
	const auto st = styled( limen::gui::skinOf( *this ) );
	size_t start = 0;
	while ( start <= text.size() ) {
		size_t end = text.find( '\n', start );
		if ( end == limen::stl::string::npos ) end = text.size();
		const auto line = text.substr( start, end - start );
		if ( !wrap || width <= 0.0f || limen::gui::measure( line, st ).x <= width ) out.emplace_back( line );
		else {
			// a word at a time, to the width
			limen::stl::string current;
			size_t i = 0;
			while ( i < line.size() ) {
				size_t space = line.find( ' ', i );
				if ( space == limen::stl::string::npos ) space = line.size();
				const auto word = line.substr( i, space - i );
				const auto tried = current.empty() ? word : current + " " + word;
				if ( !current.empty() && limen::gui::measure( tried, st ).x > width ) { out.emplace_back( current ); current = word; }
				else current = tried;
				i = space + 1;
			}
			out.emplace_back( current );
		}
		start = end + 1;
	}
	return out;
}
pod::Vector2f limen::gui::Label::measure( float width ) const {
	const auto st = styled( limen::gui::skinOf( *this ) );
	const float w0 = wrap ? width : 0.0f; // (unwrapped, the width does not matter)
	auto& m = measured;
	if ( m.width == w0 && m.size == st.size && m.font == st.font && m.wrap == wrap && m.mono == st.mono && m.text == text ) return m.out;
	const auto ls = lines( width );
	float w = 0.0f;
	for ( const auto& l : ls ) w = std::max( w, limen::gui::measure( l, st ).x );
	m = { text, w0, st.size, st.font, wrap, st.mono, { w, limen::gui::lineHeight( st ) * (float) std::max<size_t>( 1, ls.size() ) } };
	return m.out;
}
void limen::gui::Label::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	drawText( skin, box, alpha, scale, styled( skin ).color );
}
void limen::gui::Label::drawText( const Skin& skin, const pod::Vector4f& box, float alpha, float scale, const pod::Vector4f& colour ) const {
	auto st = styled( skin );
	st.size *= scale;
	st.color = v::tinted( colour, color, alpha );
	if ( st.color.w <= 0.0f || text.empty() ) return;
	const auto ls = lines( box.z / scale - padding.x - padding.z );
	const float line = limen::gui::lineHeight( st );
	const pod::Vector4f inside = { box.x + padding.x * scale, box.y + padding.y * scale, box.z - ( padding.x + padding.z ) * scale, box.w - ( padding.y + padding.w ) * scale };
	float y = inside.y + std::max( 0.0f, ( inside.w - line * (float) ls.size() ) * 0.5f );
	int left = reveal;
	for ( const auto& l : ls ) {
		if ( left == 0 ) break;
		const auto shown = left > 0 && (size_t) left < l.size() ? l.substr( 0, left ) : l;
		const float x = inside.x + ( inside.z - limen::gui::measure( l, st ).x ) * align; // (where the whole line goes, as it is revealed)
		limen::gui::text( { x, y }, shown, st );
		if ( left > 0 ) left = std::max( 0, left - (int) l.size() - 1 );
		y += line;
	}
}
bool limen::gui::Label::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "text" ) text = j.is_string() ? j.as<limen::stl::string>() : j.is_null() ? "" : ext::json::encode( j );
	else if ( key == "textSize" ) style.size = j.as<float>( style.size );
	else if ( key == "textColor" ) style.color = v::colour( j, style.color );
	else if ( key == "mono" ) style.mono = j.as<bool>( style.mono );
	else if ( key == "font" ) style.font = j.is_string() ? limen::gui::font( j.as<limen::stl::string>() ) : j.as<int>( style.font );
	else if ( key == "outline" ) style.outline = j.is_boolean() ? ( j.get<bool>() ? 1.0f : 0.0f ) : j.as<float>( style.outline );
	else if ( key == "sharp" ) style.sharp = j.as<bool>( style.sharp );
	else if ( key == "textAlign" ) align = j.is_string() ? ( j.as<limen::stl::string>() == "center" ? 0.5f : j.as<limen::stl::string>() == "right" ? 1.0f : 0.0f ) : j.as<float>( align );
	else if ( key == "wrap" ) wrap = j.as<bool>( wrap );
	else if ( key == "reveal" ) reveal = j.as<int>( reveal );
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Label::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "text" ) j = text;
	else if ( key == "textSize" ) j = style.size;
	else if ( key == "textColor" ) j = v::json( { style.color.x, style.color.y, style.color.z, style.color.w } );
	else if ( key == "mono" ) j = style.mono;
	else if ( key == "font" ) j = style.font;
	else if ( key == "outline" ) j = style.outline;
	else if ( key == "sharp" ) j = style.sharp;
	else if ( key == "textAlign" ) j = align;
	else if ( key == "wrap" ) j = wrap;
	else if ( key == "reveal" ) j = reveal;
	else return Panel::get( key );
	return j;
}

// a button: a label with a ground that answers the mouse and the keys
pod::Vector2f limen::gui::Button::measure( float width ) const {
	if ( plain ) return Label::measure( width );
	const auto& skin = limen::gui::skinOf( *this );
	const float line = limen::gui::lineHeight( styled( skin ) );
	if ( text.empty() && !icon.empty() ) return { line * 2.0f, line * 2.0f };
	const float icons = icon.empty() ? 0.0f : line + skin.pad * 0.5f;
	const auto s = Label::measure( width > 0.0f ? width - skin.pad * 2.0f - icons : 0.0f );
	return { s.x + skin.pad * 4.0f + icons, s.y + skin.pad };
}
void limen::gui::Button::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	const bool lit = usable() && ( hovered || selected );
	if ( plain ) {
		Panel::draw( skin, box, alpha, scale );
		if ( lit ) limen::gui::rect( { box.x - ( skin.pad + skin.edge ) * scale, box.y + box.w * 0.2f, skin.edge * scale, box.w * 0.6f }, v::tinted( skin.accent, color, alpha ) );
		drawText( skin, box, alpha, scale, !usable() ? skin.dim : lit ? skin.lit : style.color.w > 0.0f ? style.color : skin.text );
		return;
	}
	if ( ground.w != 0.0f ) Panel::draw( skin, box, alpha, scale );
	else paint::control( skin, box, scale, lit, pressed, usable(), color, alpha );
	if ( lit && !skin.bevel ) {
		// what is lit, flat: an accent's edge at its left (or round it, when its corners are)
		if ( skin.roundControl > 0.0f ) paint::frame( box, v::tinted( skin.accent, color, alpha ), skin.edge * scale, skin.roundControl * scale );
		else limen::gui::rect( { box.x, box.y, skin.edge * scale, box.w }, v::tinted( skin.accent, color, alpha ) );
	}
	if ( selected && skin.bevel ) { const float e = 3.0f * scale; paint::frame( { box.x + e, box.y + e, box.z - e * 2, box.w - e * 2 }, v::tinted( skin.accent, color, alpha * 0.6f ), std::max( 1.0f, scale ), 0.0f ); }
	const auto colour = style.color.w > 0.0f ? style.color : !usable() ? skin.dim : skin.bevel && lit ? skin.lit : skin.text;
	pod::Vector4f textBox = box;
	if ( !icon.empty() ) {
		const auto tint = v::tinted( usable() ? pod::Vector4f{ 1, 1, 1, 1 } : skin.dim, color, alpha );
		if ( text.empty() ) { const float p = skin.pad * scale; ::contain( { box.x + p, box.y + p, box.z - p * 2, box.w - p * 2 }, icon, tint ); }
		else {
			const float line = limen::gui::lineHeight( styled( skin ) ) * scale, p = skin.pad * scale;
			::contain( { box.x + p, box.y + ( box.w - line ) * 0.5f, line, line }, icon, tint );
			textBox = { box.x + line + p * 1.5f, box.y, box.z - line - p * 1.5f, box.w };
		}
	}
	drawText( skin, textBox, alpha, scale, colour );
}
bool limen::gui::Button::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "plain" ) plain = j.as<bool>( plain );
	else if ( key == "icon" ) icon = j.as<limen::stl::string>( icon );
	else return Label::set( key, j );
	return true;
}
ext::json::Value limen::gui::Button::get( const limen::stl::string& key ) const {
	if ( key == "plain" ) return ::boolean( plain );
	if ( key == "icon" ) { ext::json::Value j; j = icon; return j; }
	return Label::get( key );
}

// a box to check
namespace {
	float boxSize( const limen::gui::Label& p, const limen::gui::Skin& skin ) { return std::round( limen::gui::lineHeight( p.styled( skin ) ) * 0.8f ); }
}
pod::Vector2f limen::gui::Checkbox::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const float b = ::boxSize( *this, skin ), gap = skin.pad * 0.75f;
	if ( text.empty() ) return { b, b };
	const auto s = Label::measure( width > 0.0f ? std::max( 1.0f, width - b - gap ) : 0.0f );
	return { b + gap + s.x, std::max( b, s.y ) };
}
void limen::gui::Checkbox::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	const float b = ::boxSize( *this, skin ) * scale, gap = skin.pad * 0.75f * scale;
	const pod::Vector4f square = { box.x, box.y + std::round( ( box.w - b ) * 0.5f ), b, b };
	const bool lit = usable() && ( hovered || selected );
	paint::well( skin, square, scale, color, alpha );
	if ( lit && !skin.bevel ) paint::frame( square, v::tinted( skin.accent, color, alpha ), std::max( 1.0f, scale ), skin.roundControl * scale );
	if ( checked && !paint::part( skin, "check", square, scale, color, alpha ) ) {
		const float inset = b * 0.22f;
		paint::check( { square.x + inset, square.y + inset, b - inset * 2, b - inset * 2 }, std::max( 1.5f, b * 0.14f ), v::tinted( !usable() ? skin.dim : skin.bevel ? skin.lit : skin.accent, color, alpha ) );
	}
	drawText( skin, { square.x + b + gap, box.y, std::max( 0.0f, box.z - b - gap ), box.w }, alpha, scale, style.color.w > 0.0f ? style.color : !usable() ? skin.dim : lit && skin.bevel ? skin.lit : skin.text );
}
bool limen::gui::Checkbox::act( const Event& e ) {
	if ( e.type != "click" || !usable() ) return false;
	checked = !checked;
	tell( *this, "change", ::boolean( checked ) );
	return true;
}
bool limen::gui::Checkbox::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "checked" || key == "value" ) checked = j.as<bool>( checked );
	else return Label::set( key, j );
	return true;
}
ext::json::Value limen::gui::Checkbox::get( const limen::stl::string& key ) const {
	if ( key == "checked" || key == "value" ) return ::boolean( checked );
	return Label::get( key );
}

// a slider: [ its text | its track | its value ]
namespace {
	limen::stl::string shown( float value, int decimals ) { return FMT_FORMAT( "{:.{}f}", value, std::max( 0, decimals ) ); }
	float valueWidth( const limen::gui::Slider& s, const limen::gui::Skin& skin ) {
		const auto st = s.styled( skin );
		return std::max( limen::gui::measure( ::shown( s.min, s.decimals ), st ).x, limen::gui::measure( ::shown( s.max, s.decimals ), st ).x ) + skin.pad;
	}
}
float limen::gui::Slider::step() const {
	const float unit = std::pow( 10.0f, (float) -std::max( 0, decimals ) );
	return std::max( unit, std::round( ( max - min ) / 20.0f / unit ) * unit );
}
void limen::gui::Slider::to( float wanted ) {
	const float unit = std::pow( 10.0f, (float) std::max( 0, decimals ) );
	wanted = std::round( std::clamp( wanted, std::min( min, max ), std::max( min, max ) ) * unit ) / unit;
	if ( wanted == value ) return;
	value = wanted;
	ext::json::Value j; j = value;
	tell( *this, "change", j );
}
pod::Vector4f limen::gui::Slider::track( const Skin& skin, const pod::Vector4f& box, float scale ) const {
	const float left = text.empty() ? 0.0f : box.z * label;
	const float right = ::valueWidth( *this, skin ) * scale;
	return { box.x + left, box.y, std::max( 0.0f, box.z - left - right ), box.w };
}
pod::Vector2f limen::gui::Slider::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const float h = limen::gui::lineHeight( styled( skin ) );
	const float least = ( text.empty() ? 0.0f : Label::measure( 0.0f ).x / std::max( 0.1f, label ) ) + ::valueWidth( *this, skin ) + skin.size * 6.0f;
	return { width > 0.0f ? width : std::max( 240.0f, least ), h };
}
void limen::gui::Slider::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	const auto t = track( skin, box, scale );
	const bool lit = usable() && ( hovered || selected || sliding );
	if ( !text.empty() ) drawText( skin, { box.x, box.y, box.z * label, box.w }, alpha, scale, !usable() ? skin.dim : style.color.w > 0.0f ? style.color : skin.text );
	// the track, filled to the knob (flat), the knob
	const float knobW = std::round( skin.size * 0.55f * scale ), knobH = std::round( std::min( box.w, skin.size * 1.1f * scale ) ), lineH = std::max( 2.0f, std::round( skin.size * 0.25f * scale ) );
	const float span = std::max( 0.0f, t.z - knobW ), f = max != min ? std::clamp( ( value - min ) / ( max - min ), 0.0f, 1.0f ) : 0.0f;
	const float cx = t.x + knobW * 0.5f + span * f, cy = t.y + t.w * 0.5f;
	const pod::Vector4f line = { t.x, std::round( cy - lineH * 0.5f ), t.z, lineH };
	paint::well( skin, line, scale, color, alpha, false );
	if ( !skin.bevel && usable() ) paint::fill( { line.x, line.y, cx - line.x, line.w }, v::tinted( skin.accent, color, alpha * 0.8f ), skin.roundControl * scale );
	const pod::Vector4f knob = { std::round( cx - knobW * 0.5f ), std::round( cy - knobH * 0.5f ), knobW, knobH };
	if ( paint::part( skin, "knob", knob, scale, color, alpha ) ) {}
	else if ( skin.bevel ) { paint::fill( knob, v::tinted( skin.dim, color, alpha ), skin.roundControl * scale ); paint::bevel( skin, knob, scale, false, color, alpha ); }
	else paint::fill( knob, v::tinted( !usable() ? skin.dim : lit ? skin.accent : skin.text, color, alpha ), skin.roundControl * scale );
	// its value
	const float right = ::valueWidth( *this, skin ) * scale;
	words( skin, { box.x + box.z - right, box.y, right, box.w }, ::shown( value, decimals ), 1.0f, scale, v::tinted( !usable() ? skin.dim : skin.text, color, alpha ), 0.0f, style.mono );
}
bool limen::gui::Slider::act( const Event& e ) {
	if ( !usable() ) return false;
	const auto& skin = limen::gui::skinOf( *this );
	const float s = scaleOf( *this );
	const auto t = track( skin, drawn, s );
	const auto at = [&]( float x ) {
		const float knobW = std::round( skin.size * 0.55f * s ), span = std::max( 1.0f, t.z - knobW );
		return min + ( max - min ) * std::clamp( ( x - t.x - knobW * 0.5f ) / span, 0.0f, 1.0f );
	};
	if ( e.type == "press" && v::within( e.mouse, t ) ) { sliding = true; to( at( e.mouse.x ) ); return true; }
	if ( e.type == "drag" && sliding ) { to( at( e.mouse.x ) ); return true; }
	if ( e.type == "release" && sliding ) { sliding = false; return true; }
	if ( e.type == "wheel" || e.type == "step" ) { to( value + step() * ( e.wheel > 0.0f ? 1.0f : -1.0f ) ); return true; }
	return false;
}
bool limen::gui::Slider::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "value" ) value = j.as<float>( value );
	else if ( key == "min" ) min = j.as<float>( min );
	else if ( key == "max" ) max = j.as<float>( max );
	else if ( key == "decimals" ) decimals = j.as<int>( decimals );
	else if ( key == "label" ) label = j.as<float>( label );
	else return Label::set( key, j );
	return true;
}
ext::json::Value limen::gui::Slider::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "value" ) j = value;
	else if ( key == "min" ) j = min;
	else if ( key == "max" ) j = max;
	else if ( key == "decimals" ) j = decimals;
	else if ( key == "label" ) j = label;
	else return Label::get( key );
	return j;
}

// a line typed into
bool limen::gui::Entry::typing() const { return limen::gui::keyboard::holder() == this; }
void limen::gui::Entry::focus( bool on ) {
	if ( on ) { limen::gui::keyboard::take( *this ); caret = std::min( caret, text.size() ); }
	else limen::gui::keyboard::give( *this );
}
void limen::gui::Entry::insert( const limen::stl::string& typed ) {
	limen::stl::string kept;
	for ( char c : typed ) if ( !numeric || ( c >= '0' && c <= '9' ) || c == '.' || c == '-' || c == '+' ) kept += c;
	if ( kept.empty() ) return;
	caret = std::min( caret, text.size() );
	text.insert( caret, kept );
	caret += kept.size();
	edited();
}
void limen::gui::Entry::edited() { ext::json::Value j; j = text; tell( *this, "change", j ); }
void limen::gui::Entry::key( const limen::stl::string& name, bool ctrl ) {
	caret = std::min( caret, text.size() );
	const auto before = text;
	if ( ::isKey( name, "BackSpace" ) ) { if ( caret > 0 ) { const size_t from = ::back( text, caret ); text.erase( from, caret - from ); caret = from; } }
	else if ( ::isKey( name, "Delete" ) ) { if ( caret < text.size() ) text.erase( caret, ::forward( text, caret ) - caret ); }
	else if ( ::isKey( name, "Left" ) ) caret = ::back( text, caret );
	else if ( ::isKey( name, "Right" ) ) caret = ::forward( text, caret );
	else if ( ::isKey( name, "Home" ) ) caret = 0;
	else if ( ::isKey( name, "End" ) ) caret = text.size();
	else if ( ctrl && ::isKey( name, "U" ) ) { text.clear(); caret = 0; }
	else if ( ::isKey( name, "Escape" ) ) focus( false );
	else if ( ::isKey( name, "Enter" ) ) {
		const uint32_t self = id;
		focus( false );
		ext::json::Value j; j = text;
		tell( *this, "submit", j );
		if ( !limen::gui::find( self ) ) return;
	}
	if ( text != before ) edited();
}
pod::Vector2f limen::gui::Entry::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	return { width > 0.0f ? width : 200.0f, limen::gui::lineHeight( styled( skin ) ) + skin.pad * 0.75f };
}
void limen::gui::Entry::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	const bool on = typing(), lit = usable() && ( hovered || selected );
	paint::well( skin, box, scale, color, alpha );
	if ( !skin.bevel && on ) limen::gui::rect( { box.x, box.y + box.w - skin.edge * scale, box.z, skin.edge * scale }, v::tinted( skin.accent, color, alpha ) );
	else if ( !skin.bevel && lit ) paint::frame( box, v::tinted( skin.hover, color, alpha ), std::max( 1.0f, scale ), skin.roundControl * scale );
	if ( on && skin.bevel ) paint::frame( box, v::tinted( skin.accent, color, alpha * 0.6f ), std::max( 1.0f, scale ), 0.0f );
	// its text, moved left as the caret goes past its end
	auto st = styled( skin );
	const float inset = skin.pad * 0.75f * scale;
	const pod::Vector4f inside = { box.x + inset, box.y, std::max( 0.0f, box.z - inset * 2 ), box.w };
	const float caretX = limen::gui::measure( text.substr( 0, std::min( caret, text.size() ) ), st ).x * scale;
	if ( caretX - shift * scale > inside.z ) shift = ( caretX - inside.z ) / scale;
	if ( caretX - shift * scale < 0.0f ) shift = caretX / scale;
	if ( !on ) shift = std::min( shift, std::max( 0.0f, limen::gui::measure( text, st ).x - inside.z / scale ) );
	const auto outer = limen::gui::clipping();
	v::clip( v::intersect( outer, { inside.x - 1, inside.y, inside.z + 2, inside.w } ) );
	st.size *= scale;
	const float y = inside.y + ( inside.w - limen::gui::lineHeight( st ) ) * 0.5f;
	if ( text.empty() && !hint.empty() ) { st.color = v::tinted( skin.dim, color, alpha ); limen::gui::text( { inside.x, y }, hint, st ); }
	else { st.color = v::tinted( !usable() ? skin.dim : style.color.w > 0.0f ? style.color : skin.text, color, alpha ); limen::gui::text( { inside.x - shift * scale, y }, text, st ); }
	if ( on && std::fmod( limen::time::current, 1.0 ) < 0.6 ) limen::gui::rect( { std::round( inside.x + caretX - shift * scale ), y + 2 * scale, std::max( 1.0f, 2.0f * scale ), limen::gui::lineHeight( st ) - 4 * scale }, v::tinted( skin.bevel ? skin.text : skin.accent, color, alpha ) );
	v::clip( outer );
}
bool limen::gui::Entry::act( const Event& e ) {
	if ( !usable() ) return false;
	if ( e.type == "press" ) {
		focus( true );
		// the caret where it was pressed
		const auto& skin = limen::gui::skinOf( *this );
		const float s = scaleOf( *this );
		const float x = ( e.mouse.x - drawn.x - skin.pad * 0.75f * s ) / s + shift;
		const auto st = styled( skin );
		size_t best = 0;
		for ( size_t i = 0; i <= text.size(); i = ::forward( text, i ) ) {
			best = i;
			if ( i >= text.size() ) break;
			const size_t next = ::forward( text, i );
			if ( limen::gui::measure( text.substr( 0, i ), st ).x + limen::gui::measure( text.substr( i, next - i ), st ).x * 0.5f > x ) break;
		}
		caret = best;
		return true;
	}
	if ( e.type == "click" ) { if ( !typing() ) { focus( true ); caret = text.size(); } return true; } // (Enter on it, chosen with the keys)
	return false;
}
bool limen::gui::Entry::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "hint" ) hint = j.as<limen::stl::string>( hint );
	else if ( key == "numeric" ) numeric = j.as<bool>( numeric );
	else if ( key == "caret" ) caret = (size_t) std::max( 0, j.as<int>( (int) caret ) );
	else if ( key == "typing" ) focus( j.as<bool>( false ) );
	else if ( key == "value" ) return Label::set( "text", j );
	else { const bool done = Label::set( key, j ); if ( key == "text" ) caret = text.size(); return done; }
	return true;
}
ext::json::Value limen::gui::Entry::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "hint" ) j = hint;
	else if ( key == "numeric" ) j = numeric;
	else if ( key == "caret" ) j = (int) caret;
	else if ( key == "typing" ) j = typing();
	else if ( key == "value" ) j = text;
	else return Label::get( key );
	return j;
}

// a window
float limen::gui::Window::bar( const Skin& skin ) const { return std::round( limen::gui::lineHeight( { .size = skin.size } ) + skin.pad ); }
pod::Vector4f limen::gui::Window::closer( const Skin& skin, const pod::Vector4f& box, float scale ) const {
	const float h = bar( skin ) * scale, c = std::round( h * 0.6f );
	return { box.x + box.z - ( h + c ) * 0.5f, box.y + ( h - c ) * 0.5f, c, c };
}
pod::Vector2f limen::gui::Window::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const auto s = measureChildren( width );
	const float titled = limen::gui::measure( title, { .size = skin.size, .font = skin.face } ).x + skin.pad * 2.0f + ( closable ? bar( skin ) : 0.0f );
	return { std::max( s.x, titled ), s.y + bar( skin ) };
}
pod::Vector4f limen::gui::Window::inner( const Skin& skin, const pod::Vector4f& b ) const {
	const float h = bar( skin );
	return { b.x + padding.x, b.y + h + padding.y, std::max( 0.0f, b.z - padding.x - padding.z ), std::max( 0.0f, b.w - h - padding.y - padding.w ) };
}
void limen::gui::Window::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	const float h = bar( skin ) * scale, radius = ( round >= 0.0f ? round : skin.round ) * scale;
	const pod::Vector4f strip = { box.x, box.y, box.z, h };
	if ( skin.title.w > 0.0f ) {
		// (round at its top alone: as tall as its corners more, cut to the bar)
		if ( radius > 0.0f ) {
			const auto outer = limen::gui::clipping();
			v::clip( v::intersect( outer, strip ) );
			limen::gui::rounded( { box.x, box.y, box.z, h + radius }, v::tinted( skin.title, color, alpha ), radius );
			v::clip( outer );
		} else limen::gui::rect( strip, v::tinted( skin.title, color, alpha ) );
	}
	if ( !skin.bevel && radius <= 0.0f ) limen::gui::rect( { box.x, box.y, box.z, skin.edge * scale }, v::tinted( skin.accent, color, alpha ) );
	words( skin, closable ? pod::Vector4f{ strip.x, strip.y, strip.z - h, strip.w } : strip, title, 0.0f, scale, v::tinted( skin.bevel ? skin.lit : skin.text, color, alpha ), skin.pad );
	if ( closable ) {
		const auto c = closer( skin, box, scale );
		const bool over = hovered && v::within( limen::gui::mouse(), c );
		if ( skin.bevel ) paint::control( skin, c, scale, over, pressed, true, color, alpha );
		else if ( over ) paint::fill( c, v::tinted( skin.hover, color, alpha ), skin.roundControl * scale );
		const float inset = std::round( c.z * 0.3f );
		paint::cross( { c.x + inset, c.y + inset, c.z - inset * 2, c.w - inset * 2 }, std::max( 1.5f, 1.5f * scale ), v::tinted( over ? ( skin.bevel ? skin.lit : skin.accent ) : skin.text, color, alpha ) );
	}
	if ( sizable ) {
		const float g = skin.pad * 1.5f * scale;
		for ( int i = 1; i <= 3; ++i ) {
			const float d = g * (float) i / 3.0f;
			limen::gui::line( { box.x + box.z - d, box.y + box.w - 2 * scale }, { box.x + box.z - 2 * scale, box.y + box.w - d }, std::max( 1.0f, scale ), v::tinted( skin.dim, color, alpha ) );
		}
	}
}
bool limen::gui::Window::act( const Event& e ) {
	const auto& skin = limen::gui::skinOf( *this );
	const float s = scaleOf( *this );
	const auto close = [&]{ if ( !fire( Event{ "close" } ) ) visible = false; };
	if ( e.type == "press" ) {
		// to the front of its siblings
		if ( parent && parent->children.back() != this ) { auto& siblings = parent->children; siblings.erase( std::remove( siblings.begin(), siblings.end(), this ), siblings.end() ); siblings.emplace_back( this ); }
		const float g = skin.pad * 1.5f * s;
		if ( closable && v::within( e.mouse, closer( skin, drawn, s ) ) ) grabbed = 0;
		else if ( sizable && e.mouse.x >= drawn.x + drawn.z - g && e.mouse.y >= drawn.y + drawn.w - g ) grabbed = 2;
		else if ( draggable && e.mouse.y < drawn.y + bar( skin ) * s ) grabbed = 1;
		return true;
	}
	if ( e.type == "drag" && grabbed ) {
		const pod::Vector2f d = e.delta / s;
		if ( grabbed == 1 ) position = position + d;
		else {
			const float least = bar( skin ) * 2.0f;
			size = { std::max( least * 2.0f, box.z + d.x ), std::max( least, box.w + d.y ) }; part = {};
		}
		return true;
	}
	if ( e.type == "release" ) { grabbed = 0; return true; }
	if ( e.type == "click" && closable && v::within( e.mouse, closer( skin, drawn, s ) ) ) { close(); return true; }
	if ( e.type == "back" && closable ) { close(); return true; }
	return false;
}
bool limen::gui::Window::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "closable" ) closable = j.as<bool>( closable );
	else if ( key == "draggable" ) draggable = j.as<bool>( draggable );
	else if ( key == "sizable" ) sizable = j.as<bool>( sizable );
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Window::get( const limen::stl::string& key ) const {
	if ( key == "closable" ) return ::boolean( closable );
	if ( key == "draggable" ) return ::boolean( draggable );
	if ( key == "sizable" ) return ::boolean( sizable );
	return Panel::get( key );
}

// tabs
float limen::gui::Tabs::strip( const Skin& skin ) const { return std::round( limen::gui::lineHeight( { .size = skin.size } ) + skin.pad ); }
limen::stl::vector<pod::Vector4f> limen::gui::Tabs::tabs( const Skin& skin, const pod::Vector4f& box, float scale ) const {
	limen::stl::vector<pod::Vector4f> out;
	float x = box.x;
	const float h = strip( skin ) * scale;
	const float gap = std::max( 1.0f, 2.0f * scale );
	limen::stl::vector<float> texts;
	float wide = 0.0f, padded = 0.0f;
	for ( const auto* page : children ) {
		if ( !page->enabled ) { texts.push_back( -1.0f ); continue; } // a page not enabled has no tab
		const auto& t = page->title.empty() ? page->name : page->title;
		texts.push_back( limen::gui::measure( t, { .size = skin.size, .font = skin.face } ).x * scale );
		wide += texts.back() + gap;
		padded += skin.pad * 3.0f * scale;
	}
	const size_t shown = (size_t) std::count_if( texts.begin(), texts.end(), []( float w ) { return w >= 0.0f; } );
	// narrower than they would be: the padding gives way first, then all alike
	const float room = box.z - wide, pad = box.z <= 0.0f || room >= padded ? 1.0f : std::max( 0.0f, room / std::max( padded, 1.0f ) );
	const float squeeze = box.z > 0.0f && room < 0.0f ? std::max( 0.1f, ( box.z - gap * shown ) / std::max( wide - gap * shown, 1.0f ) ) : 1.0f;
	for ( const float text : texts ) {
		if ( text < 0.0f ) { out.push_back( { x, box.y, 0.0f, 0.0f } ); continue; }
		const float w = std::round( text * squeeze + skin.pad * 3.0f * scale * pad );
		out.push_back( { x, box.y, w, h } );
		x += w + gap;
	}
	return out;
}
pod::Vector2f limen::gui::Tabs::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const auto s = measureChildren( width );
	float across = 0.0f;
	for ( const auto& t : tabs( skin, {}, 1.0f ) ) across = std::max( across, t.x + t.z );
	return { std::max( s.x, across ), s.y + strip( skin ) };
}
pod::Vector4f limen::gui::Tabs::inner( const Skin& skin, const pod::Vector4f& b ) const {
	const float h = strip( skin );
	return { b.x + padding.x, b.y + h + padding.y, std::max( 0.0f, b.z - padding.x - padding.z ), std::max( 0.0f, b.w - h - padding.y - padding.w ) };
}
void limen::gui::Tabs::arrange() {
	if ( children.empty() ) return;
	active = std::clamp( active, 0, (int) children.size() - 1 );
	// an active page not enabled gives way to the first that is
	if ( !children[active]->enabled ) for ( size_t i = 0; i < children.size(); ++i ) if ( children[i]->enabled ) { active = (int) i; break; }
	for ( size_t i = 0; i < children.size(); ++i ) children[i]->visible = (int) i == active;
}
void limen::gui::Tabs::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	const float h = strip( skin ) * scale;
	const pod::Vector4f sheet = { box.x, box.y + h, box.z, box.w - h };
	if ( ground.w != 0.0f ) Panel::draw( skin, sheet, alpha, scale );
	else paint::fill( sheet, v::tinted( skin.button, color, alpha ), skin.round * scale );
	if ( skin.bevel ) paint::bevel( skin, sheet, scale, false, color, alpha );
	const auto ts = tabs( skin, box, scale );
	const auto mouse = limen::gui::mouse();
	for ( size_t i = 0; i < ts.size(); ++i ) {
		const auto& t = ts[i];
		if ( t.z <= 0.0f ) continue;
		const bool on = (int) i == active, over = hovered && v::within( mouse, t );
		if ( ( on && paint::part( skin, "tab.active", t, scale, color, alpha ) ) || paint::part( skin, "tab", t, scale, color, alpha ) ) {}
		else if ( skin.bevel ) {
			paint::fill( t, v::tinted( on ? skin.button : skin.field, color, alpha ), 0.0f );
			const float e = std::max( 1.0f, skin.edge * scale );
			limen::gui::rect( { t.x, t.y, t.z - e, e }, v::tinted( skin.light, color, alpha ) );
			limen::gui::rect( { t.x, t.y + e, e, t.w - e }, v::tinted( skin.light, color, alpha ) );
			limen::gui::rect( { t.x + t.z - e, t.y, e, t.w }, v::tinted( skin.shade, color, alpha ) );
		} else {
			paint::fill( t, v::tinted( on || over ? skin.hover : skin.button, color, alpha ), 0.0f );
			if ( on ) limen::gui::rect( { t.x, t.y + t.w - skin.edge * scale, t.z, skin.edge * scale }, v::tinted( skin.accent, color, alpha ) );
		}
		words( skin, t, children[i]->title.empty() ? children[i]->name : children[i]->title, 0.5f, scale, v::tinted( on ? ( skin.bevel ? skin.lit : skin.text ) : over ? skin.text : skin.dim, color, alpha ) );
		// where the keys are: a frame inside its active tab, as a chosen button's
		if ( on && selected ) { const float e = 3.0f * scale; paint::frame( { t.x + e, t.y + e, t.z - e * 2, t.w - e * 2 }, v::tinted( skin.accent, color, alpha * 0.6f ), std::max( 1.0f, scale ), 0.0f ); }
	}
}
void limen::gui::Tabs::show( int index ) {
	if ( children.empty() ) return;
	index = std::clamp( index, 0, (int) children.size() - 1 );
	if ( index == active || !children[index]->enabled ) return;
	active = index;
	arrange();
	ext::json::Value j; j = active; tell( *this, "change", j );
}
bool limen::gui::Tabs::act( const Event& e ) {
	// Left and Right on it, the tab beside (as a Win32 tab control's: no further at the ends)
	if ( e.type == "step" ) {
		const int was = active, way = e.wheel > 0.0f ? 1 : -1;
		for ( int i = active + way; i >= 0 && i < (int) children.size(); i += way ) if ( children[i]->enabled ) { show( i ); break; } // over pages without a tab
		return active != was;
	}
	if ( e.type != "press" ) return false;
	const auto ts = tabs( limen::gui::skinOf( *this ), drawn, scaleOf( *this ) );
	for ( size_t i = 0; i < ts.size(); ++i ) if ( v::within( e.mouse, ts[i] ) ) { show( (int) i ); return true; }
	return false;
}
bool limen::gui::Tabs::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "active" || key == "value" ) active = j.as<int>( active );
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Tabs::get( const limen::stl::string& key ) const {
	if ( key == "active" || key == "value" ) { ext::json::Value j; j = active; return j; }
	return Panel::get( key );
}

// how far along
pod::Vector2f limen::gui::Progress::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	return { width > 0.0f ? width : 200.0f, text.empty() ? std::round( skin.size * 0.6f ) : limen::gui::lineHeight( styled( skin ) ) };
}
void limen::gui::Progress::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	paint::well( skin, box, scale, color, alpha );
	const float e = std::max( 1.0f, skin.edge * scale );
	const float f = std::clamp( value, 0.0f, 1.0f );
	if ( f > 0.0f ) paint::fill( { box.x + e, box.y + e, ( box.z - e * 2 ) * f, box.w - e * 2 }, v::tinted( skin.accent, color, alpha ), skin.roundControl * scale );
	drawText( skin, box, alpha, scale, style.color.w > 0.0f ? style.color : skin.text );
}
bool limen::gui::Progress::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "value" ) value = j.as<float>( value );
	else return Label::set( key, j );
	return true;
}
ext::json::Value limen::gui::Progress::get( const limen::stl::string& key ) const {
	if ( key == "value" ) { ext::json::Value j; j = value; return j; }
	return Label::get( key );
}

// an image, in a fill of its box
pod::Vector2f limen::gui::Image::measure( float ) const { return limen::gui::imageSize( image ); }
void limen::gui::Image::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	if ( image.empty() ) return;
	pod::Vector4f to = box, from = uv;
	const auto natural = limen::gui::imageSize( image );
	const pod::Vector2f seen = { natural.x * std::fabs( uv.z - uv.x ), natural.y * std::fabs( uv.w - uv.y ) };
	if ( fill != "stretch" && seen.x > 0.0f && seen.y > 0.0f && box.z > 0.0f && box.w > 0.0f ) {
		const float boxAspect = box.z / box.w, aspect = seen.x / seen.y;
		if ( fill == "contain" ) {
			// all of it, as big as the box lets it be, at its pivot in the box
			const pod::Vector2f s = aspect > boxAspect ? pod::Vector2f{ box.z, box.z / aspect } : pod::Vector2f{ box.w * aspect, box.w };
			to = { box.x + ( box.z - s.x ) * pivot.x, box.y + ( box.w - s.y ) * pivot.y, s.x, s.y };
		} else if ( fill == "cover" ) {
			// all of the box, the image cut about its pivot
			const pod::Vector2f kept = aspect > boxAspect ? pod::Vector2f{ boxAspect / aspect, 1.0f } : pod::Vector2f{ 1.0f, aspect / boxAspect };
			const pod::Vector2f span = { uv.z - uv.x, uv.w - uv.y };
			const pod::Vector2f start = { uv.x + span.x * ( 1.0f - kept.x ) * pivot.x, uv.y + span.y * ( 1.0f - kept.y ) * pivot.y };
			from = { start.x, start.y, start.x + span.x * kept.x, start.y + span.y * kept.y };
		}
	}
	limen::gui::image( to, image, from, v::tinted( { 1, 1, 1, 1 }, color, alpha ), turn, pivot );
}
bool limen::gui::Image::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "image" ) image = j.as<limen::stl::string>( image );
	else if ( key == "uv" ) uv = v::edges( j, uv );
	else if ( key == "fill" ) fill = j.as<limen::stl::string>( fill );
	else if ( key == "turn" ) turn = j.as<float>( turn );
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Image::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "image" ) j = image;
	else if ( key == "uv" ) j = v::json( { uv.x, uv.y, uv.z, uv.w } );
	else if ( key == "fill" ) j = fill;
	else if ( key == "turn" ) j = turn;
	else return Panel::get( key );
	return j;
}

limen::gui::Panel* limen::gui::make( const limen::stl::string& kind ) {
	if ( kind == "panel" ) return new Panel;
	if ( kind == "label" ) return new Label;
	if ( kind == "image" ) return new Image;
	if ( kind == "button" ) return new Button;
	if ( kind == "checkbox" ) return new Checkbox;
	if ( kind == "slider" ) return new Slider;
	if ( kind == "entry" ) return new Entry;
	if ( kind == "window" ) return new Window;
	if ( kind == "tabs" ) return new Tabs;
	if ( kind == "list" ) return new List;
	if ( kind == "row" ) return new Row;
	if ( kind == "tree" ) return new Tree;
	if ( kind == "node" ) return new Node;
	if ( kind == "dropdown" ) return new Dropdown;
	if ( kind == "progress" ) return new Progress;
	if ( kind == "number" ) return new Number;
	if ( kind == "vector" ) return new Vector;
	if ( kind == "colour" || kind == "color" ) return new Colour;
	if ( kind == "picker" ) return new Picker;
	if ( kind == "section" ) return new Section;
	if ( kind == "imgui" ) return new Imgui;
	LIMEN_MSG_WARNING( "gui: no panel of the kind {}", kind );
	return NULL;
}
limen::gui::Panel* limen::gui::make( const ext::json::Value& definition ) {
	if ( !definition.is_object() ) return NULL;
	auto* panel = limen::gui::make( definition.contains( "kind" ) ? definition["kind"].as<limen::stl::string>( "panel" ) : limen::stl::string( "panel" ) );
	if ( !panel ) return NULL;
	for ( const auto& [ key, value ] : definition.items() ) {
		if ( key == "kind" || key == "children" ) continue;
		if ( !panel->set( key, value ) ) LIMEN_MSG_WARNING( "gui: a {} has no `{}`", panel->kind, key );
	}
	if ( definition.contains( "children" ) ) {
		const auto& children = definition["children"];
		for ( size_t i = 0; i < children.size(); ++i ) panel->add( limen::gui::make( children[i] ) );
	}
	return panel;
}
