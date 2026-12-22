#include "common.h"
#include <limen/utils/io/inputs.h>
#include <limen/utils/string/ext.h>

#include <cstdlib>

// what an inspector edits: numbers dragged or typed, numbers side by side, colours, sections that open and close
namespace {
	namespace v = limen::gui::values;
	namespace paint = limen::gui::paint;
	using limen::gui::widgets::scaleOf;
	using limen::gui::widgets::tell;
	using limen::gui::widgets::words;
	ext::json::Value boolean( bool b ) { ext::json::Value j; j = b; return j; }
	ext::json::Value number( double n ) { ext::json::Value j; j = n; return j; }
	pod::Vector4f clamped( const pod::Vector4f& c ) { return { std::clamp( c.x, 0.0f, 1.0f ), std::clamp( c.y, 0.0f, 1.0f ), std::clamp( c.z, 0.0f, 1.0f ), std::clamp( c.w, 0.0f, 1.0f ) }; }
	// hue, saturation, value (0 to 1) and back
	pod::Vector3f toHsv( const pod::Vector3f& c ) {
		const float most = std::max( { c.x, c.y, c.z } ), least = std::min( { c.x, c.y, c.z } ), d = most - least;
		float h = 0.0f;
		if ( d > 1.0e-6f ) {
			if ( most == c.x ) h = std::fmod( ( c.y - c.z ) / d + 6.0f, 6.0f );
			else if ( most == c.y ) h = ( c.z - c.x ) / d + 2.0f;
			else h = ( c.x - c.y ) / d + 4.0f;
			h /= 6.0f;
		}
		return { h, most > 1.0e-6f ? d / most : 0.0f, most };
	}
	pod::Vector3f fromHsv( float h, float s, float val ) {
		h = std::fmod( std::fmod( h, 1.0f ) + 1.0f, 1.0f ) * 6.0f;
		const int i = (int) h;
		const float f = h - (float) i, p = val * ( 1.0f - s ), q = val * ( 1.0f - s * f ), t = val * ( 1.0f - s * ( 1.0f - f ) );
		switch ( i % 6 ) {
			case 0: return { val, t, p };
			case 1: return { q, val, p };
			case 2: return { p, val, t };
			case 3: return { p, q, val };
			case 4: return { t, p, val };
			default: return { val, p, q };
		}
	}
	// a checkerboard (what is seen through a colour that is not whole)
	void checker( const pod::Vector4f& box, float cell, float alpha ) {
		const pod::Vector4f light = { 0.8f, 0.8f, 0.8f, alpha }, dark = { 0.5f, 0.5f, 0.5f, alpha };
		limen::gui::rect( box, light );
		const auto outer = limen::gui::clipping();
		v::clip( v::intersect( outer, box ) );
		for ( float y = 0, j = 0; y < box.w; y += cell, ++j ) for ( float x = ( (int) j % 2 ) * cell; x < box.z; x += cell * 2.0f ) limen::gui::rect( { box.x + x, box.y + y, cell, cell }, dark );
		v::clip( outer );
	}
	bool modified( bool shift ) { return shift ? ( limen::inputs::kbm::states::LShift || limen::inputs::kbm::states::RShift ) : ( limen::inputs::kbm::states::LControl || limen::inputs::kbm::states::RControl ); }
}

// a number
limen::stl::string limen::gui::Number::shown() const {
	if ( integer ) return FMT_FORMAT( "{}", (long long) std::llround( value ) );
	if ( decimals >= 0 ) return FMT_FORMAT( "{:.{}f}", value, decimals );
	auto s = FMT_FORMAT( "{:.4g}", value );
	return s == "-0" ? limen::stl::string( "0" ) : s;
}
void limen::gui::Number::to( double wanted, bool told ) {
	if ( min < max ) wanted = std::clamp( wanted, min, max );
	if ( integer ) wanted = std::round( wanted );
	else if ( decimals >= 0 ) { const double unit = std::pow( 10.0, decimals ); wanted = std::round( wanted * unit ) / unit; }
	if ( wanted == value ) return;
	value = wanted;
	if ( !told ) return;
	ext::json::Value j;
	if ( integer ) j = (int64_t) std::llround( value ); else j = value;
	tell( *this, "change", j );
}
void limen::gui::Number::commit() {
	char* end = NULL;
	const double typed = std::strtod( text.c_str(), &end );
	if ( end != text.c_str() ) to( typed );
	text = shown();
}
void limen::gui::Number::blur() { commit(); }
void limen::gui::Number::key( const limen::stl::string& name, bool ctrl ) {
	// (Escape: what was typed is let go, the number as it was)
	if ( limen::string::lowercase( name ) == "escape" ) { text = shown(); focus( false ); return; }
	Entry::key( name, ctrl );
}
pod::Vector2f limen::gui::Number::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	return { width > 0.0f ? width : 80.0f, limen::gui::lineHeight( styled( skin ) ) + skin.pad * 0.75f };
}
void limen::gui::Number::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	if ( typing() ) { Entry::draw( skin, box, alpha, scale ); return; }
	const bool lit = usable() && ( hovered || selected || held );
	paint::well( skin, box, scale, color, alpha );
	if ( lit && !skin.bevel ) paint::frame( box, v::tinted( held ? skin.accent : skin.hover, color, alpha ), std::max( 1.0f, scale ), skin.roundControl * scale );
	float left = 0.0f;
	if ( !label.empty() ) {
		const auto tint = labelColor.w > 0.0f ? labelColor : skin.dim;
		left = ( limen::gui::measure( label, { .size = skin.size, .font = skin.face } ).x + skin.pad ) * scale;
		words( skin, { box.x, box.y, left, box.w }, label, 0.5f, scale, v::tinted( tint, color, alpha ) );
	}
	words( skin, { box.x + left, box.y, box.z - left, box.w }, shown(), 0.5f, scale, v::tinted( usable() ? ( style.color.w > 0.0f ? style.color : skin.text ) : skin.dim, color, alpha ), 0.0f, style.mono );
}
bool limen::gui::Number::act( const Event& e ) {
	if ( !usable() ) return false;
	if ( typing() ) return Entry::act( e );
	if ( e.type == "press" ) { held = true; moved = 0.0f; return true; }
	if ( e.type == "drag" && held ) {
		// (past a few pixels it is a drag, not a click; Shift a tenth as fast, Ctrl ten times)
		moved += std::fabs( e.delta.x ) + std::fabs( e.delta.y );
		if ( moved > 3.0f ) to( value + (double) e.delta.x * speed * ( ::modified( true ) ? 0.1 : 1.0 ) * ( ::modified( false ) ? 10.0 : 1.0 ) );
		return true;
	}
	if ( e.type == "release" && held ) {
		held = false;
		if ( moved <= 3.0f ) { text = shown(); focus( true ); caret = text.size(); } // (a click: typed into)
		return true;
	}
	if ( e.type == "click" ) { if ( e.keys ) { text = shown(); focus( true ); caret = text.size(); } return true; }
	if ( e.type == "step" ) { to( value + (double) e.wheel * speed * 10.0 ); return true; }
	return false;
}
bool limen::gui::Number::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "value" ) { value = j.as<double>( value ); if ( !typing() ) text = shown(); }
	else if ( key == "min" ) min = j.as<double>( min );
	else if ( key == "max" ) max = j.as<double>( max );
	else if ( key == "speed" ) speed = j.as<float>( speed );
	else if ( key == "decimals" ) decimals = j.as<int>( decimals );
	else if ( key == "integer" ) integer = j.as<bool>( integer );
	else if ( key == "label" ) label = j.as<limen::stl::string>( label );
	else if ( key == "labelColor" ) labelColor = v::colour( j, labelColor );
	else return Entry::set( key, j );
	return true;
}
ext::json::Value limen::gui::Number::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "value" ) { if ( integer ) j = (int64_t) std::llround( value ); else j = value; }
	else if ( key == "min" ) j = min;
	else if ( key == "max" ) j = max;
	else if ( key == "speed" ) j = speed;
	else if ( key == "decimals" ) j = decimals;
	else if ( key == "integer" ) j = integer;
	else if ( key == "label" ) j = label;
	else if ( key == "text" ) j = typing() ? text : shown();
	else return Entry::get( key );
	return j;
}

// numbers side by side
limen::stl::vector<limen::gui::Number*> limen::gui::Vector::numbers() const {
	limen::stl::vector<Number*> out;
	for ( auto* c : children ) if ( c->kind == "number" ) out.emplace_back( (Number*) c );
	return out;
}
void limen::gui::Vector::resize( size_t count ) {
	auto list = numbers();
	while ( list.size() > count ) { remove( list.back() ); list.pop_back(); }
	static const char* names[] = { "X", "Y", "Z", "W" };
	static const pod::Vector4f tints[] = { { 0.9f, 0.4f, 0.4f, 1 }, { 0.5f, 0.8f, 0.4f, 1 }, { 0.4f, 0.6f, 0.95f, 1 }, { 0.7f, 0.7f, 0.7f, 1 } };
	const uint32_t self = id;
	while ( list.size() < count ) {
		auto* n = new Number;
		const size_t i = list.size();
		if ( i < 4 ) { n->label = names[i]; n->labelColor = tints[i]; }
		if ( settings.is_object() ) for ( const auto& [ key, value ] : settings.items() ) n->set( key, (const ext::json::Value&) value );
		// (a number changed is the vector changed: all of it told)
		n->on( "change", [self]( Panel&, const Event& e ) { if ( auto* p = limen::gui::find( self ) ) tell( *p, "change", p->get( "value" ), e.keys ); } );
		add( n );
		list.emplace_back( n );
	}
}
void limen::gui::Vector::arrange() {
	const auto list = numbers();
	const float n = (float) list.size(), gap = 4.0f;
	for ( size_t i = 0; i < list.size(); ++i ) {
		auto* c = list[i];
		c->dock = Dock::LEFT;
		c->part = { 1.0f / n, 0.0f };
		c->size = { -gap * ( n - 1.0f ) / n, 0.0f };
		c->margin = { 0, 0, i + 1 < list.size() ? gap : 0.0f, 0 };
	}
}
pod::Vector2f limen::gui::Vector::measure( float width ) const {
	const auto list = numbers();
	const float h = list.empty() ? 0.0f : list[0]->measure( 0.0f ).y;
	return { width > 0.0f ? width : (float) list.size() * 84.0f, h };
}
bool limen::gui::Vector::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "value" ) {
		if ( !j.is_array() ) return false;
		resize( j.size() );
		const auto list = numbers();
		for ( size_t i = 0; i < list.size(); ++i ) if ( !list[i]->typing() && !list[i]->held ) { list[i]->to( j[i].as<double>( 0.0 ), false ); list[i]->text = list[i]->shown(); }
	}
	else if ( key == "labels" && j.is_array() ) { const auto list = numbers(); for ( size_t i = 0; i < list.size() && i < j.size(); ++i ) list[i]->label = j[i].as<limen::stl::string>( "" ); }
	else if ( key == "speed" || key == "decimals" || key == "min" || key == "max" || key == "integer" ) {
		settings[key] = j;
		for ( auto* n : numbers() ) n->set( key, j );
	}
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Vector::get( const limen::stl::string& key ) const {
	if ( key == "value" ) { ext::json::Value j; for ( auto* n : numbers() ) j.emplace_back( n->get( "value" ) ); return j; }
	if ( settings.is_object() && settings.contains( key ) ) return settings[key];
	return Panel::get( key );
}

// a colour: its swatch, then its components
namespace {
	limen::gui::Vector* componentsOf( const limen::gui::Colour& c ) { for ( auto* p : c.children ) if ( p->kind == "vector" ) return (limen::gui::Vector*) p; return NULL; }
	void build( limen::gui::Colour& c ) {
		auto* vector = componentsOf( c );
		if ( !vector ) {
			vector = new limen::gui::Vector;
			vector->dock = limen::gui::Dock::FILL;
			const uint32_t self = c.id;
			vector->on( "change", [self]( limen::gui::Panel& p, const limen::gui::Event& e ) {
				auto* colour = (limen::gui::Colour*) limen::gui::find( self );
				if ( !colour ) return;
				const auto j = p.get( "value" );
				pod::Vector4f now = colour->value;
				for ( size_t i = 0; i < j.size() && i < 4; ++i ) now[i] = j[i].as<float>( now[i] );
				colour->value = now;
				ext::json::Value told; for ( size_t i = 0; i < ( colour->alpha ? 4 : 3 ); ++i ) told.emplace_back( now[i] );
				tell( *colour, "change", told, e.keys );
			} );
			c.add( vector );
		}
		vector->set( "speed", ::number( 0.005 ) );
		vector->set( "decimals", ::number( 2 ) );
		vector->set( "min", ::number( 0.0 ) );
		vector->set( "max", ::number( c.hdr ? 1000.0 : 1.0 ) );
		ext::json::Value values; for ( size_t i = 0; i < ( c.alpha ? 4 : 3 ); ++i ) values.emplace_back( c.value[i] );
		vector->set( "value", values );
		ext::json::Value labels; for ( const char* l : { "R", "G", "B", "A" } ) labels.emplace_back( l );
		vector->set( "labels", labels );
	}
}
limen::gui::Colour::~Colour() { close(); }
void limen::gui::Colour::to( const pod::Vector4f& wanted, bool told ) {
	value = wanted;
	::build( *this );
	if ( !told ) return;
	ext::json::Value j; for ( size_t i = 0; i < ( alpha ? 4 : 3 ); ++i ) j.emplace_back( value[i] );
	tell( *this, "change", j );
}
namespace {
	float rowOf( const limen::gui::Skin& skin ) { return limen::gui::lineHeight( { .size = skin.size } ) + skin.pad * 0.75f; }
	constexpr float GAP = 4.0f;
	// too narrow for its components beside its swatch (each as wide as a number reads): the swatch over them, as wide as they are
	bool stacked( const limen::gui::Colour& c, const limen::gui::Skin& skin, float width ) {
		const float h = rowOf( skin );
		return width > 0.0f && width - ( std::round( h * 1.6f ) + 6.0f ) < ( c.alpha ? 4.0f : 3.0f ) * h * 2.4f;
	}
}
pod::Vector4f limen::gui::Colour::swatch( const Skin& skin, const pod::Vector4f& box, float scale ) const {
	if ( ::stacked( *this, skin, box.z / std::max( scale, 1.0e-3f ) ) ) return { box.x, box.y, box.z, std::round( ::rowOf( skin ) * scale ) };
	return { box.x, box.y, std::round( box.w * 1.6f ), box.w };
}
pod::Vector2f limen::gui::Colour::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const float h = ::rowOf( skin );
	if ( ::stacked( *this, skin, width ) ) return { width, h * 2.0f + ::GAP };
	return { width > 0.0f ? width : h * 1.6f + 6.0f + ( alpha ? 4.0f : 3.0f ) * 70.0f, h };
}
pod::Vector4f limen::gui::Colour::inner( const Skin& skin, const pod::Vector4f& b ) const {
	if ( ::stacked( *this, skin, b.z ) ) { const float h = ::rowOf( skin ) + ::GAP; return { b.x, b.y + h, b.z, std::max( 0.0f, b.w - h ) }; }
	const float w = std::round( b.w * 1.6f ) + 6.0f;
	return { b.x + w, b.y, std::max( 0.0f, b.z - w ), b.w };
}
void limen::gui::Colour::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	const auto s = swatch( skin, box, scale );
	if ( this->alpha ) ::checker( s, std::max( 3.0f, s.w * 0.25f ), alpha );
	// (what is past 1, shown as the most it can be)
	auto shown = ::clamped( value );
	if ( !this->alpha ) shown.w = 1.0f;
	limen::gui::rect( s, v::tinted( shown, color, alpha ) );
	const bool lit = usable() && ( hovered || popup );
	if ( skin.bevel ) paint::bevel( skin, s, scale, true, color, alpha );
	else paint::frame( s, v::tinted( lit ? skin.accent : skin.hover, color, alpha ), std::max( 1.0f, scale ), 0.0f );
}
bool limen::gui::Colour::act( const Event& e ) {
	if ( !usable() ) return false;
	if ( e.type == "click" && ( e.keys || v::within( e.mouse, swatch( limen::gui::skinOf( *this ), drawn, scaleOf( *this ) ) ) ) ) { if ( popup ) close(); else open(); return true; }
	return false;
}
void limen::gui::Colour::close() {
	if ( !popup ) return;
	limen::gui::bury( popup );
	popup = NULL;
}
void limen::gui::Colour::open() {
	if ( popup ) return;
	const auto& skin = limen::gui::skinOf( *this );
	auto* picker = new Picker;
	picker->owner = id;
	picker->skin = skin.name;
	picker->ground = { skin.ground.x, skin.ground.y, skin.ground.z, std::max( 0.97f, skin.ground.w ) };
	picker->border = { 0, 0, 0, -1 };
	const auto c = this->value;
	const float most = std::max( { 1.0f, c.x, c.y, c.z } );
	picker->hue = ::toHsv( { c.x / most, c.y / most, c.z / most } ).x;
	const auto size = picker->measure( 0.0f );
	const auto screen = limen::gui::screen();
	const auto s = swatch( skin, drawn, scaleOf( *this ) );
	picker->position = { std::min( s.x, screen.x - size.x ), s.y + s.w + size.y > screen.y && s.y - size.y >= 0.0f ? s.y - size.y : s.y + s.w };
	picker->size = size;
	popup = new Root;
	popup->panel = picker;
	popup->layer = 1 << 20;
	popup->modal = true;
	popup->owner = id;
	const uint32_t self = id;
	popup->dismiss = [self]{ if ( auto* c = (Colour*) limen::gui::find( self ) ) c->close(); };
	picker->on( "back", [self]( Panel&, const Event& ) { if ( auto* c = (Colour*) limen::gui::find( self ) ) c->close(); } );
	limen::gui::attach( *popup );
}
bool limen::gui::Colour::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "value" ) { if ( j.is_array() && j.size() >= 3 ) to( limen::vector::decode( j, pod::Vector4f{ 0, 0, 0, value.w } ), false ); }
	else if ( key == "alpha" ) { alpha = j.as<bool>( alpha ); ::build( *this ); }
	else if ( key == "hdr" ) { hdr = j.as<bool>( hdr ); ::build( *this ); }
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Colour::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "value" ) { for ( size_t i = 0; i < ( alpha ? 4 : 3 ); ++i ) j.emplace_back( value[i] ); }
	else if ( key == "alpha" ) j = alpha;
	else if ( key == "hdr" ) j = hdr;
	else if ( key == "open" ) j = popup != NULL;
	else return Panel::get( key );
	return j;
}

// a colour's picker
void limen::gui::Picker::parts( const Skin& skin, const pod::Vector4f& b, float scale, pod::Vector4f& square, pod::Vector4f& hues, pod::Vector4f& alphas ) const {
	const float pad = skin.pad * scale, bar = std::round( skin.size * scale );
	const float side = b.w - pad * 2.0f;
	square = { b.x + pad, b.y + pad, side, side };
	hues = { square.x + side + pad, square.y, bar, side };
	const auto* c = (const Colour*) limen::gui::find( owner );
	alphas = c && c->alpha ? pod::Vector4f{ hues.x + bar + pad, square.y, bar, side } : pod::Vector4f{};
}
pod::Vector2f limen::gui::Picker::measure( float ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const auto* c = (const Colour*) limen::gui::find( owner );
	const float side = skin.size * 9.0f, bar = skin.size;
	return { skin.pad * 3.0f + side + bar + ( c && c->alpha ? skin.pad + bar : 0.0f ), side + skin.pad * 2.0f };
}
void limen::gui::Picker::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	const auto* c = (const Colour*) limen::gui::find( owner );
	if ( !c ) return;
	pod::Vector4f square, hues, alphas;
	parts( skin, box, scale, square, hues, alphas );
	const float most = std::max( { 1.0f, c->value.x, c->value.y, c->value.z } );
	const auto hsv = ::toHsv( { c->value.x / most, c->value.y / most, c->value.z / most } );
	const float h = hsv.y > 0.0f && hsv.z > 0.0f ? hsv.x : hue;
	const auto pure = ::fromHsv( h, 1.0f, 1.0f );
	// saturation across, value down: a grid of small gradients (a quad's two triangles are not a square's blend)
	const int n = 8;
	for ( int j = 0; j < n; ++j ) for ( int i = 0; i < n; ++i ) {
		const auto at = [&]( int x, int y ) { const float s = (float) x / n, val = 1.0f - (float) y / n; const auto rgb = ::fromHsv( h, s, val ); return pod::Vector4f{ rgb.x, rgb.y, rgb.z, alpha }; };
		const pod::Vector4f corners[4] = { at( i, j ), at( i + 1, j ), at( i + 1, j + 1 ), at( i, j + 1 ) };
		limen::gui::gradient( { square.x + square.z * i / n, square.y + square.w * j / n, square.z / n + 0.5f, square.w / n + 0.5f }, corners );
	}
	// the hues, top to bottom
	for ( int i = 0; i < 6; ++i ) {
		const auto a = ::fromHsv( (float) i / 6.0f, 1, 1 ), b = ::fromHsv( (float) ( i + 1 ) / 6.0f, 1, 1 );
		const pod::Vector4f corners[4] = { { a.x, a.y, a.z, alpha }, { a.x, a.y, a.z, alpha }, { b.x, b.y, b.z, alpha }, { b.x, b.y, b.z, alpha } };
		limen::gui::gradient( { hues.x, hues.y + hues.w * i / 6.0f, hues.z, hues.w / 6.0f + 0.5f }, corners );
	}
	// its alpha: whole at the top, none at the bottom
	if ( alphas.z > 0.0f ) {
		::checker( alphas, alphas.z * 0.5f, alpha );
		const auto k = ::clamped( c->value );
		const pod::Vector4f corners[4] = { { k.x, k.y, k.z, alpha }, { k.x, k.y, k.z, alpha }, { k.x, k.y, k.z, 0 }, { k.x, k.y, k.z, 0 } };
		limen::gui::gradient( alphas, corners );
	}
	// where it is on each
	const float r = std::round( skin.size * 0.35f * scale ), e = std::max( 1.5f, 1.5f * scale );
	const pod::Vector2f dot = { square.x + square.z * hsv.y, square.y + square.w * ( 1.0f - hsv.z ) };
	limen::gui::rounded( { dot.x - r - e, dot.y - r - e, ( r + e ) * 2, ( r + e ) * 2 }, { 0, 0, 0, alpha }, r + e, e );
	limen::gui::rounded( { dot.x - r, dot.y - r, r * 2, r * 2 }, { 1, 1, 1, alpha }, r, e );
	const auto mark = [&]( const pod::Vector4f& bar, float f ) { const float y = bar.y + bar.w * f; limen::gui::rect( { bar.x - 2 * scale, y - e, bar.z + 4 * scale, e * 2 }, { 1, 1, 1, alpha } ); limen::gui::rect( { bar.x - 2 * scale, y - e - 1, bar.z + 4 * scale, 1 }, { 0, 0, 0, alpha } ); };
	mark( hues, h );
	if ( alphas.z > 0.0f ) mark( alphas, 1.0f - std::clamp( c->value.w, 0.0f, 1.0f ) );
}
bool limen::gui::Picker::act( const Event& e ) {
	auto* c = (Colour*) limen::gui::find( owner );
	if ( !c ) return false;
	pod::Vector4f square, hues, alphas;
	parts( limen::gui::skinOf( *this ), drawn, scaleOf( *this ), square, hues, alphas );
	if ( e.type == "press" ) grabbed = v::within( e.mouse, square ) ? 1 : v::within( e.mouse, hues ) ? 2 : alphas.z > 0.0f && v::within( e.mouse, alphas ) ? 3 : 0;
	if ( e.type == "release" ) { grabbed = 0; return true; }
	if ( ( e.type != "press" && e.type != "drag" ) || !grabbed ) return e.type == "press";
	// (an HDR colour keeps how bright it is past 1: what is picked is its colour)
	const float most = std::max( { 1.0f, c->value.x, c->value.y, c->value.z } );
	auto hsv = ::toHsv( { c->value.x / most, c->value.y / most, c->value.z / most } );
	if ( !( hsv.y > 0.0f && hsv.z > 0.0f ) ) hsv.x = hue;
	auto value = c->value;
	if ( grabbed == 1 ) { hsv.y = std::clamp( ( e.mouse.x - square.x ) / square.z, 0.0f, 1.0f ); hsv.z = std::clamp( 1.0f - ( e.mouse.y - square.y ) / square.w, 0.0f, 1.0f ); }
	if ( grabbed == 2 ) hsv.x = hue = std::clamp( ( e.mouse.y - hues.y ) / hues.w, 0.0f, 0.9999f );
	if ( grabbed == 3 ) value.w = std::clamp( 1.0f - ( e.mouse.y - alphas.y ) / alphas.w, 0.0f, 1.0f );
	if ( grabbed != 3 ) { const auto rgb = ::fromHsv( hsv.x, hsv.y, hsv.z ) * most; value = { rgb.x, rgb.y, rgb.z, value.w }; }
	c->to( value );
	return true;
}

// a section
float limen::gui::Section::header( const Skin& skin ) const { return std::round( limen::gui::lineHeight( { .size = skin.size } ) + skin.pad * 0.75f ); }
pod::Vector2f limen::gui::Section::measure( float width ) const {
	const auto& skin = limen::gui::skinOf( *this );
	const float h = header( skin );
	const float titled = limen::gui::measure( title, { .size = skin.size, .font = skin.face } ).x + skin.pad * 3.0f + skin.size;
	if ( !open ) return { titled, h - padding.y - padding.w }; // (its padding is what it holds's: closed, none)
	const auto c = measureChildren( width > 0.0f ? std::max( 0.0f, width - padding.x - padding.z ) : 0.0f );
	return { std::max( titled, c.x ), h + c.y };
}
pod::Vector4f limen::gui::Section::inner( const Skin& skin, const pod::Vector4f& b ) const {
	const float h = header( skin );
	return { b.x + padding.x, b.y + h + padding.y, std::max( 0.0f, b.z - padding.x - padding.z ), std::max( 0.0f, b.w - h - padding.y - padding.w ) };
}
void limen::gui::Section::arrange() { for ( auto* c : children ) c->visible = open; }
void limen::gui::Section::draw( const Skin& skin, const pod::Vector4f& box, float alpha, float scale ) const {
	Panel::draw( skin, box, alpha, scale );
	const pod::Vector4f bar = { box.x, box.y, box.z, header( skin ) * scale };
	const bool over = usable() && hovered && v::within( limen::gui::mouse(), bar ), lit = over || ( usable() && selected );
	paint::control( skin, bar, scale, lit, pressed && over, usable(), color, alpha );
	if ( lit && !skin.bevel ) limen::gui::rect( { bar.x, bar.y, skin.edge * scale, bar.w }, v::tinted( skin.accent, color, alpha ) );
	const float a = std::round( skin.size * 0.4f * scale );
	limen::gui::widgets::arrow( { bar.x + skin.pad * scale, bar.y + ( bar.w - a ) * 0.5f, a, a }, open, v::tinted( usable() ? skin.text : skin.dim, color, alpha ) );
	words( skin, { bar.x + skin.pad * scale + a, bar.y, bar.z - skin.pad * scale - a, bar.w }, title, 0.0f, scale, v::tinted( usable() ? ( skin.bevel && lit ? skin.lit : skin.text ) : skin.dim, color, alpha ), skin.pad * 0.75f );
}
bool limen::gui::Section::act( const Event& e ) {
	if ( !usable() ) return false;
	const auto toggle = [&]( bool to ) { if ( open == to ) return; open = to; arrange(); tell( *this, "change", ::boolean( open ), e.keys ); };
	const pod::Vector4f bar = { drawn.x, drawn.y, drawn.z, header( limen::gui::skinOf( *this ) ) * scaleOf( *this ) };
	if ( e.type == "click" && ( e.keys || v::within( e.mouse, bar ) ) ) { toggle( !open ); return true; }
	if ( e.type == "step" ) { toggle( e.wheel > 0.0f ); return true; }
	return false;
}
bool limen::gui::Section::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "open" ) { open = j.as<bool>( open ); arrange(); }
	else return Panel::set( key, j );
	return true;
}
ext::json::Value limen::gui::Section::get( const limen::stl::string& key ) const {
	if ( key == "open" ) return ::boolean( open );
	return Panel::get( key );
}
