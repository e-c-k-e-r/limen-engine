#include "common.h"
#include <limen/utils/io/file.h>
#include <limen/ext/json/json.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/string/ext.h>

namespace {
	// the skins read, by name; "default" is these defaults until data/skins/default.json is read over them
	limen::stl::unordered_map<limen::stl::string, limen::gui::Skin> skins;
	limen::stl::unordered_set<limen::stl::string> unreadable; // (told once, not read again each frame)
	limen::stl::string current = "default";

	// a skin's colours may be 0 to 1 or 0 to 255 (a scheme's)
	pod::Vector4f colour( const ext::json::Value& v, const pod::Vector4f& fallback ) {
		auto c = limen::gui::values::colour( v, fallback );
		if ( c.x > 1.0f || c.y > 1.0f || c.z > 1.0f || c.w > 1.0f ) c = c / 255.0f;
		return c;
	}
	// a font, or the first of a list that is in data/fonts
	void font( const ext::json::Value& v, limen::stl::string& file, int& face ) {
		limen::stl::vector<limen::stl::string> wanted;
		if ( v.is_string() ) wanted.emplace_back( v.as<limen::stl::string>() );
		else if ( v.is_array() ) { for ( size_t i = 0; i < v.size(); ++i ) if ( v[i].is_string() ) wanted.emplace_back( v[i].as<limen::stl::string>() ); }
		else return;
		for ( const auto& name : wanted ) {
			const int found = limen::gui::font( name );
			if ( found >= 0 ) { file = name; face = found; return; }
		}
		LIMEN_MSG_WARNING( "gui: no font of {} in fonts/, the skin keeps {}", ext::json::encode( v ), file );
	}
	bool load( const limen::stl::string& name, int depth = 0 );
	limen::gui::Skin parse( const ext::json::Value& json, const limen::gui::Skin& given, int depth ) {
		auto base = given;
		if ( json.contains( "base" ) && json["base"].is_string() && depth < 8 ) {
			const auto from = json["base"].as<limen::stl::string>();
			if ( !::skins.count( from ) ) ::load( from, depth + 1 );
			if ( ::skins.count( from ) ) base = ::skins[from];
		}
		auto skin = limen::gui::parseSkin( json, base );
		// another program's scheme over the file's values (the file alone is the skin without it)
		if ( json.contains( "scheme" ) && json["scheme"].is_string() ) {
			const auto path = json["scheme"].as<limen::stl::string>();
			const auto scheme = limen::gui::readScheme( path );
			if ( scheme.is_object() ) skin = limen::gui::parseSkin( scheme, skin );
			else LIMEN_MSG_DEBUG( "gui: no scheme at {}: the skin is its own", path );
		}
		return skin;
	}
	// data/skins/<name>.json, over the defaults (or its base)
	bool load( const limen::stl::string& name, int depth ) {
		const auto filename = limen::io::root + "/skins/" + name + ".json";
		if ( !limen::io::exists( filename ) ) {
			if ( name == "default" ) { ::skins[name] = limen::gui::Skin{}; return true; }
			if ( !::unreadable.count( name ) ) { ::unreadable.insert( name ); LIMEN_MSG_WARNING( "gui: no skin at {}", filename ); }
			return false;
		}
		ext::json::Value json;
		if ( !ext::json::read( filename, json ) ) { ::unreadable.insert( name ); return false; }
		auto skin = ::parse( json, limen::gui::Skin{}, depth );
		skin.name = name;
		::skins[name] = skin;
		::unreadable.erase( name );
		return true;
	}
}

limen::gui::Skin limen::gui::parseSkin( const ext::json::Value& json, const Skin& base ) {
	Skin s = base;
	if ( !json.is_object() ) return s;
	if ( json.contains( "name" ) ) s.name = json["name"].as<limen::stl::string>( s.name );
	if ( json.contains( "style" ) ) s.bevel = json["style"].as<limen::stl::string>( "" ) == "bevel";
	if ( json.contains( "colors" ) && json["colors"].is_object() ) {
		const auto& c = json["colors"];
		const std::pair<const char*, pod::Vector4f*> named[] = {
			{ "ground", &s.ground }, { "title", &s.title }, { "accent", &s.accent }, { "text", &s.text }, { "dim", &s.dim }, { "lit", &s.lit },
			{ "button", &s.button }, { "hover", &s.hover }, { "press", &s.press }, { "field", &s.field }, { "selection", &s.selection }, { "chosen", &s.chosen },
			{ "light", &s.light }, { "shade", &s.shade },
		};
		for ( const auto& [ key, value ] : named ) if ( c.contains( key ) ) *value = ::colour( c[key], *value );
		for ( const auto& [ key, value ] : c.items() ) {
			bool known = false;
			for ( const auto& n : named ) known = known || key == n.first;
			if ( !known ) LIMEN_MSG_WARNING( "gui: a skin has no colour `{}`", key );
		}
	}
	// parts drawn from images: their files beside the skin (./), anywhere by a scheme (data://entities/...), or in materials/ (/)
	if ( json.contains( "images" ) && json["images"].is_object() ) for ( const auto& [ name, j ] : json["images"].items() ) {
		if ( !j.is_object() || !j.contains( "image" ) ) continue;
		Skin::Part part;
		part.image = limen::io::locate( j["image"].as<limen::stl::string>( "" ), "data://skins/" ); // (the file named: what the renderer reads of it is chosen as it is drawn)
		if ( j.contains( "uv" ) ) part.uv = limen::gui::values::edges( j["uv"], part.uv );
		if ( j.contains( "border" ) ) part.border = limen::gui::values::edges( j["border"], part.border );
		if ( j.contains( "scale" ) && j["scale"].is_number() ) part.scale = j["scale"].get<float>();
		s.images[name] = part;
	}
	if ( json.contains( "sounds" ) && json["sounds"].is_object() ) {
		const auto& j = json["sounds"];
		if ( j.contains( "move" ) ) s.sounds.move = j["move"].as<limen::stl::string>( s.sounds.move );
		if ( j.contains( "use" ) ) s.sounds.use = j["use"].as<limen::stl::string>( s.sounds.use );
	}
	if ( json.contains( "font" ) ) ::font( json["font"], s.font, s.face );
	if ( json.contains( "mono" ) ) ::font( json["mono"], s.mono, s.monoFace );
	if ( s.face < 0 ) s.face = limen::gui::font( s.font );
	if ( s.monoFace < 0 ) s.monoFace = limen::gui::font( s.mono );
	const auto number = []( const ext::json::Value& j, const char* key, float& out ) { if ( j.contains( key ) && j[key].is_number() ) out = j[key].get<float>(); };
	number( json, "size", s.size );
	number( json, "pad", s.pad );
	number( json, "edge", s.edge );
	number( json, "bar", s.bar );
	if ( json.contains( "round" ) && json["round"].is_number() ) s.round = s.roundControl = json["round"].get<float>();
	else if ( json.contains( "round" ) && json["round"].is_object() ) { number( json["round"], "panel", s.round ); number( json["round"], "control", s.roundControl ); }
	return s;
}

const limen::gui::Skin::Part* limen::gui::Skin::image( const limen::stl::string& part ) const {
	if ( images.empty() ) return NULL;
	auto it = images.find( part );
	return it == images.end() || it->second.image.empty() ? NULL : &it->second;
}
const limen::gui::Skin& limen::gui::skin() { return limen::gui::skin( ::current ); }
const limen::gui::Skin& limen::gui::skin( const limen::stl::string& name ) {
	const auto& wanted = name.empty() ? ::current : name;
	auto it = ::skins.find( wanted );
	if ( it != ::skins.end() ) return it->second;
	if ( !::unreadable.count( wanted ) && ::load( wanted ) ) return ::skins[wanted];
	if ( wanted != ::current ) return limen::gui::skin();
	if ( !::skins.count( "default" ) ) ::load( "default" );
	return ::skins["default"];
}
bool limen::gui::useSkin( const limen::stl::string& name ) {
	::unreadable.erase( name );
	if ( !::load( name ) ) return false;
	::current = name;
	return true;
}
limen::stl::vector<limen::stl::string> limen::gui::skins() {
	limen::stl::vector<limen::stl::string> names;
	for ( const auto& [ name, _ ] : ::skins ) names.emplace_back( name );
	std::sort( names.begin(), names.end() );
	return names;
}
const limen::gui::Skin& limen::gui::skinOf( const Panel& panel ) {
	for ( const Panel* p = &panel; p; p = p->parent ) if ( !p->skin.empty() ) return limen::gui::skin( p->skin );
	return limen::gui::skin();
}

// drawing
void limen::gui::paint::fill( const pod::Vector4f& box, const pod::Vector4f& colour, float radius ) {
	if ( radius > 0.0f ) limen::gui::rounded( box, colour, radius );
	else limen::gui::rect( box, colour );
}
void limen::gui::paint::frame( const pod::Vector4f& box, const pod::Vector4f& c, float e, float radius ) {
	if ( radius > 0.0f ) { limen::gui::rounded( box, c, radius, e ); return; }
	limen::gui::rect( { box.x, box.y, box.z, e }, c );
	limen::gui::rect( { box.x, box.y + box.w - e, box.z, e }, c );
	limen::gui::rect( { box.x, box.y + e, e, box.w - e * 2 }, c );
	limen::gui::rect( { box.x + box.z - e, box.y + e, e, box.w - e * 2 }, c );
}
void limen::gui::paint::bevel( const Skin& skin, const pod::Vector4f& box, float scale, bool sunken, const pod::Vector4f& tint, float alpha ) {
	const float e = std::max( 1.0f, skin.edge * scale );
	const auto top = limen::gui::values::tinted( sunken ? skin.shade : skin.light, tint, alpha ), bottom = limen::gui::values::tinted( sunken ? skin.light : skin.shade, tint, alpha );
	limen::gui::rect( { box.x, box.y, box.z - e, e }, top );
	limen::gui::rect( { box.x, box.y + e, e, box.w - e * 2 }, top );
	limen::gui::rect( { box.x, box.y + box.w - e, box.z, e }, bottom );
	limen::gui::rect( { box.x + box.z - e, box.y, e, box.w - e }, bottom );
}
void limen::gui::paint::slices( const pod::Vector4f& b, const pod::Vector4f& e, const pod::Vector4f& uv, const pod::Vector4f& eu, pod::Vector4f boxes[9], pod::Vector4f uvs[9] ) {
	// (edges wider than the box are narrowed, in their measure)
	const float across = e.x + e.z > b.z && e.x + e.z > 0.0f ? b.z / ( e.x + e.z ) : 1.0f, down = e.y + e.w > b.w && e.y + e.w > 0.0f ? b.w / ( e.y + e.w ) : 1.0f;
	const float xs[4] = { b.x, b.x + e.x * across, b.x + b.z - e.z * across, b.x + b.z };
	const float ys[4] = { b.y, b.y + e.y * down, b.y + b.w - e.w * down, b.y + b.w };
	const float us[4] = { uv.x, uv.x + eu.x, uv.z - eu.z, uv.z };
	const float vs[4] = { uv.y, uv.y + eu.y, uv.w - eu.w, uv.w };
	for ( int j = 0; j < 3; ++j ) for ( int i = 0; i < 3; ++i ) {
		boxes[j * 3 + i] = { xs[i], ys[j], xs[i + 1] - xs[i], ys[j + 1] - ys[j] };
		uvs[j * 3 + i] = { us[i], vs[j], us[i + 1], vs[j + 1] };
	}
}
bool limen::gui::paint::part( const Skin& skin, const limen::stl::string& name, const pod::Vector4f& box, float scale, const pod::Vector4f& tint, float alpha ) {
	const auto* p = skin.image( name );
	if ( !p ) return false;
	const auto size = limen::gui::imageSize( p->image );
	if ( size.x <= 0.0f || size.y <= 0.0f ) return false;
	pod::Vector4f uv = p->uv;
	if ( uv.x > 1.0f || uv.y > 1.0f || uv.z > 1.0f || uv.w > 1.0f ) uv = { uv.x / size.x, uv.y / size.y, uv.z / size.x, uv.w / size.y }; // (its pixels)
	const pod::Vector4f eu = { p->border.x / size.x, p->border.y / size.y, p->border.z / size.x, p->border.w / size.y };
	pod::Vector4f boxes[9], uvs[9];
	slices( box, p->border * ( p->scale * scale ), uv, eu, boxes, uvs );
	const auto colour = limen::gui::values::tinted( { 1, 1, 1, 1 }, tint, alpha );
	for ( int i = 0; i < 9; ++i ) if ( boxes[i].z > 0.0f && boxes[i].w > 0.0f ) limen::gui::image( boxes[i], p->image, uvs[i], colour );
	return true;
}
void limen::gui::paint::control( const Skin& skin, const pod::Vector4f& box, float scale, bool hovered, bool pressed, bool enabled, const pod::Vector4f& tint, float alpha ) {
	const char* state = !enabled ? "button.disabled" : pressed && hovered ? "button.press" : hovered ? "button.hover" : "button";
	if ( part( skin, state, box, scale, tint, alpha ) || part( skin, "button", box, scale, tint, alpha ) ) return;
	const auto& g = !enabled ? skin.button : pressed && hovered ? skin.press : hovered ? skin.hover : skin.button;
	fill( box, limen::gui::values::tinted( g, tint, alpha ), skin.roundControl * scale );
	if ( skin.bevel ) bevel( skin, box, scale, pressed && hovered, tint, alpha );
}
void limen::gui::paint::well( const Skin& skin, const pod::Vector4f& box, float scale, const pod::Vector4f& tint, float alpha, bool edged ) {
	if ( part( skin, "field", box, scale, tint, alpha ) ) return;
	fill( box, limen::gui::values::tinted( skin.field, tint, alpha ), skin.roundControl * scale );
	if ( skin.bevel ) bevel( skin, box, scale, true, tint, alpha );
	else if ( edged ) frame( box, limen::gui::values::tinted( skin.hover, tint, alpha ), std::max( 1.0f, scale ), skin.roundControl * scale );
}
void limen::gui::paint::cross( const pod::Vector4f& b, float width, const pod::Vector4f& c ) {
	limen::gui::line( { b.x, b.y }, { b.x + b.z, b.y + b.w }, width, c );
	limen::gui::line( { b.x + b.z, b.y }, { b.x, b.y + b.w }, width, c );
}
void limen::gui::paint::check( const pod::Vector4f& b, float width, const pod::Vector4f& c ) {
	const pod::Vector2f a = { b.x, b.y + b.w * 0.55f }, m = { b.x + b.z * 0.38f, b.y + b.w * 0.9f }, z = { b.x + b.z, b.y + b.w * 0.1f };
	limen::gui::line( a, m, width, c );
	limen::gui::line( m, z, width, c );
}

namespace {
	// readers of other programs' schemes, by lowercased extension
	limen::stl::unordered_map<limen::stl::string, limen::gui::SchemeReader>& schemeReaders() { static limen::stl::unordered_map<limen::stl::string, limen::gui::SchemeReader> map; return map; }
}
void limen::gui::registerScheme( const limen::stl::string& extension, SchemeReader reader ) { ::schemeReaders()[limen::string::lowercase( extension )] = reader; }
bool limen::gui::unregisterScheme( const limen::stl::string& extension ) { return ::schemeReaders().erase( limen::string::lowercase( extension ) ) > 0; }
ext::json::Value limen::gui::readScheme( const limen::stl::string& path ) {
	const auto found = ::schemeReaders().find( limen::string::lowercase( limen::io::extension( path ) ) );
	return found != ::schemeReaders().end() ? found->second( path ) : ext::json::Value();
}
