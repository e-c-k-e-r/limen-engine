#include "common.h"
#include <limen/utils/time/time.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/io/controller.h>
#include <limen/utils/window/window.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/hook/hook.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/sound/sound.h>

#include <mutex>

namespace {
	namespace v = limen::gui::values;
	uint32_t lastId = 0;
	limen::stl::unordered_map<uint32_t, limen::gui::Panel*> byId;
	std::mutex rootsMutex;
	limen::stl::vector<limen::gui::Root*> attached;
	uint64_t frameNo = 0, typingSince = 0;

	// its measure at a width, once a layout (its contents and settings do not change while it is laid out; outside one, measured each time)
	uint64_t pass = 0; // the layout's, 0: none
	uint64_t passes = 0;
	pod::Vector2f measured( const limen::gui::Panel& p, float width ) {
		if ( !::pass ) return p.measure( width );
		for ( auto& m : p.measuredNow ) if ( m.frame == ::pass && m.width == width ) return m.out;
		auto& m = p.measuredNow[0].frame != ::pass ? p.measuredNow[0] : p.measuredNow[1].frame != ::pass ? p.measuredNow[1] : p.measuredNow[0];
		m.out = p.measure( width ); m.frame = ::pass; m.width = width;
		return m.out;
	}

	// the size a panel takes in a box it is put in where it sets none: what its contents need (`fit`), or all of it. A window no bigger than the
	// box: a dialog's pixels are more than the Dreamcast's 640x480
	pod::Vector2f sizeIn( const limen::gui::Panel& p, const pod::Vector2f& inside ) {
		const bool sizedW = p.size.x != 0.0f || p.part.x != 0.0f, sizedH = p.size.y != 0.0f || p.part.y != 0.0f;
		pod::Vector2f s = { p.size.x + p.part.x * inside.x, p.size.y + p.part.y * inside.y };
		const float padW = p.padding.x + p.padding.z, padH = p.padding.y + p.padding.w;
		if ( p.aspect > 0.0f && sizedW != sizedH ) s = sizedW ? pod::Vector2f{ s.x, s.x / p.aspect } : pod::Vector2f{ s.y * p.aspect, s.y };
		else {
			if ( !sizedW ) s.x = p.fit ? ::measured( p, 0.0f ).x + padW : inside.x;
			if ( !sizedH ) s.y = p.fit ? ::measured( p, std::max( 0.0f, s.x - padW ) ).y + padH : inside.y;
		}
		if ( p.kind == "window" ) s = { std::min( s.x, inside.x ), std::min( s.y, inside.y ) };
		return s;
	}
	// along an edge, the size across it is given: the other is the panel's, or what it holds needs
	float heightAt( const limen::gui::Panel& p, float width, float insideH ) {
		if ( p.size.y != 0.0f || p.part.y != 0.0f ) return p.size.y + p.part.y * insideH;
		if ( p.aspect > 0.0f ) return width / p.aspect;
		return ::measured( p, std::max( 0.0f, width - p.padding.x - p.padding.z ) ).y + p.padding.y + p.padding.w;
	}
	float widthAt( const limen::gui::Panel& p, float insideW, float height = 0.0f ) {
		if ( p.size.x != 0.0f || p.part.x != 0.0f ) return p.size.x + p.part.x * insideW;
		if ( p.aspect > 0.0f && height > 0.0f ) return height * p.aspect;
		return ::measured( p, 0.0f ).x + p.padding.x + p.padding.z;
	}
	void place( limen::gui::Panel& p, const pod::Vector4f& box ) {
		p.box = box;
		p.arrange();
		const auto& skin = limen::gui::skinOf( p );
		pod::Vector4f inside = p.inner( skin, box );
		// (taller or wider than it, its children are laid out in all they need, moved by how far it is scrolled, beside and under bars)
		if ( p.scroll || p.scrollX ) {
			bool down = false, across = false;
			for ( int pass = 0; pass < 2; ++pass ) { // (a bar takes room the other may then need)
				const float w = inside.z - ( down ? skin.bar : 0.0f ), h = inside.w - ( across ? skin.bar : 0.0f );
				if ( p.scrollX ) { p.contentX = p.measureChildren( 0.0f ).x; across = p.contentX > w + 0.5f; }
				if ( p.scroll ) { p.content = p.measureChildren( std::max( w, p.scrollX ? p.contentX : 0.0f ) ).y; down = p.content > h + 0.5f; }
			}
			if ( down ) inside.z = std::max( 0.0f, inside.z - skin.bar );
			if ( across ) inside.w = std::max( 0.0f, inside.w - skin.bar );
			if ( p.scroll ) p.content = p.measureChildren( std::max( inside.z, p.scrollX ? p.contentX : 0.0f ) ).y;
			p.scrolled = p.scroll ? std::clamp( p.scrolled, 0.0f, std::max( 0.0f, p.content - inside.w ) ) : 0.0f;
			p.scrolledX = p.scrollX ? std::clamp( p.scrolledX, 0.0f, std::max( 0.0f, p.contentX - inside.z ) ) : 0.0f;
		}
		p.view = inside;
		if ( p.scroll || p.scrollX ) inside = { inside.x - p.scrolledX, inside.y - p.scrolled, p.scrollX ? std::max( inside.z, p.contentX ) : inside.z, p.scroll ? std::max( inside.w, p.content ) : inside.w };
		pod::Vector4f rest = inside;
		float x = inside.x, y = inside.y, row = 0.0f; // a flow's
		limen::stl::vector<limen::gui::Panel*> fills;
		for ( auto* c : p.children ) {
			if ( !c->visible ) continue;
			const auto& m = c->margin;
			const float mw = m.x + m.z, mh = m.y + m.w;
			if ( p.flow && c->dock == limen::gui::Dock::NONE ) {
				const auto s = sizeIn( *c, { inside.z, inside.w } );
				if ( x > inside.x && x + s.x + mw > inside.x + inside.z ) { x = inside.x; y += row + p.spacing; row = 0.0f; }
				place( *c, { x + m.x, y + m.y, s.x, s.y } );
				x += s.x + mw + p.spacing; row = std::max( row, s.y + mh );
				continue;
			}
			switch ( c->dock ) {
				case limen::gui::Dock::NONE: {
					const auto s = sizeIn( *c, { inside.z, inside.w } );
					place( *c, { inside.x + c->anchor.x * inside.z + c->position.x - c->pivot.x * s.x, inside.y + c->anchor.y * inside.w + c->position.y - c->pivot.y * s.y, s.x, s.y } );
				} break;
				case limen::gui::Dock::TOP:
				case limen::gui::Dock::BOTTOM: {
					const float w = std::max( 0.0f, rest.z - mw ), h = heightAt( *c, w, inside.w );
					const float at = c->dock == limen::gui::Dock::TOP ? rest.y + m.y : rest.y + rest.w - m.w - h;
					// (scrolled out of its view: where it is, not what is in it; it is not drawn or found by the mouse, a tree of thousands of rows)
					if ( p.scroll && ( at + h < p.view.y - h || at > p.view.y + p.view.w + h ) ) c->box = { rest.x + m.x, at, w, h };
					else place( *c, { rest.x + m.x, at, w, h } );
					if ( c->dock == limen::gui::Dock::TOP ) rest.y += h + mh;
					rest.w = std::max( 0.0f, rest.w - h - mh );
				} break;
				case limen::gui::Dock::LEFT:
				case limen::gui::Dock::RIGHT: {
					const float h = std::max( 0.0f, rest.w - mh ), w = widthAt( *c, inside.z, h );
					const float at = c->dock == limen::gui::Dock::LEFT ? rest.x + m.x : rest.x + rest.z - m.z - w;
					place( *c, { at, rest.y + m.y, w, h } );
					if ( c->dock == limen::gui::Dock::LEFT ) rest.x += w + mw;
					rest.z = std::max( 0.0f, rest.z - w - mw );
				} break;
				case limen::gui::Dock::FILL: fills.emplace_back( c ); break;
			}
		}
		// (what fills takes what the edges left)
		for ( auto* c : fills ) {
			const auto& m = c->margin;
			place( *c, { rest.x + m.x, rest.y + m.y, std::max( 0.0f, rest.z - m.x - m.z ), std::max( 0.0f, rest.w - m.y - m.w ) } );
		}
	}

	// drawing, with what is scaled about a pivot (a point maps to point * s + o), what is cut, and the skin
	struct Pen { float s = 1.0f; pod::Vector2f o = {}; float alpha = 1.0f; pod::Vector4f clip = { 0, 0, -1, -1 }; const limen::gui::Skin* skin = NULL; };
	bool cursorShown = true;
	void forget( limen::gui::Panel& p ) { if ( p.drawn.z == 0.0f && p.drawn.w == 0.0f ) return; p.drawn = {}; for ( auto* c : p.children ) forget( *c ); }
	void draw( limen::gui::Panel& p, Pen pen ) {
		if ( !p.visible || ( p.control && ::cursorShown ) ) { for ( auto* c : p.children ) ::forget( *c ); p.drawn = {}; return; }
		if ( p.scale != 1.0f ) {
			const pod::Vector2f c = { p.box.x + p.pivot.x * p.box.z, p.box.y + p.pivot.y * p.box.w }; // (the pen's space)
			pen.o = pen.o + c * pen.s * ( 1.0f - p.scale ); // c' = c * s + o stays where it is
			pen.s *= p.scale;
		}
		pen.alpha *= p.alpha;
		if ( !pen.skin || !p.skin.empty() ) pen.skin = &limen::gui::skinOf( p );
		p.drawn = { p.box.x * pen.s + pen.o.x, p.box.y * pen.s + pen.o.y, p.box.z * pen.s, p.box.w * pen.s };
		if ( pen.alpha <= 0.0f ) { for ( auto* c : p.children ) ::forget( *c ); p.drawn.z = p.drawn.w = 0.0f; return; }
		v::clip( pen.clip );
		p.draw( *pen.skin, p.drawn, pen.alpha, pen.s );
		const auto outer = pen.clip;
		if ( p.clip || p.scroll ) pen.clip = v::intersect( pen.clip, p.scroll ? p.toDrawn( p.view ) : p.drawn );
		for ( auto* c : p.children ) {
			// (what is outside what it is cut to is not drawn, nor found by the mouse where it was)
			if ( pen.clip.z >= 0.0f ) {
				const pod::Vector4f d = { c->box.x * pen.s + pen.o.x, c->box.y * pen.s + pen.o.y, c->box.z * pen.s, c->box.w * pen.s };
				if ( d.x > pen.clip.x + pen.clip.z || d.x + d.z < pen.clip.x || d.y > pen.clip.y + pen.clip.w || d.y + d.w < pen.clip.y ) { ::forget( *c ); continue; }
			}
			v::clip( pen.clip ); ::draw( *c, pen );
		}
		v::clip( outer );
		p.drawOver( *pen.skin, p.drawn, pen.alpha, pen.s );
		limen::gui::unclip();
	}
	void collect( limen::gui::Panel& p, limen::stl::vector<limen::gui::Panel*>& out ) {
		if ( !p.visible ) return;
		if ( p.focusable() ) out.emplace_back( &p );
		for ( auto* c : p.children ) collect( *c, out );
	}

	// animations of a panel's properties
	struct Tween {
		uint32_t id = 0;
		limen::stl::string key;
		limen::stl::vector<float> from, to;
		bool number = false; // the value is one, not an array
		float t = 0.0f, seconds = 0.0f;
		bool smooth = true;
		std::function<void()> done;
	};
	limen::stl::vector<Tween> tweens;
	void numbers( const ext::json::Value& v, limen::stl::vector<float>& out ) {
		if ( v.is_number() ) out.emplace_back( v.get<float>() );
		else if ( v.is_boolean() ) out.emplace_back( v.get<bool>() ? 1.0f : 0.0f );
		else if ( v.is_array() ) for ( size_t i = 0; i < v.size(); ++i ) numbers( v[i], out );
	}
	void stepTweens( float dt ) {
		limen::stl::vector<std::function<void()>> finished;
		for ( size_t i = 0; i < ::tweens.size(); ) {
			auto& tween = ::tweens[i];
			auto* panel = limen::gui::find( tween.id );
			if ( !panel ) { ::tweens.erase( ::tweens.begin() + i ); continue; }
			tween.t += dt;
			float f = tween.seconds > 0.0f ? std::min( 1.0f, tween.t / tween.seconds ) : 1.0f;
			if ( tween.smooth ) f = f * f * ( 3.0f - 2.0f * f );
			ext::json::Value value;
			if ( tween.number ) value = tween.from[0] + ( tween.to[0] - tween.from[0] ) * f;
			else for ( size_t k = 0; k < tween.to.size(); ++k ) value.emplace_back( tween.from[k] + ( tween.to[k] - tween.from[k] ) * f );
			panel->set( tween.key, value );
			if ( tween.t >= tween.seconds ) {
				if ( tween.done ) finished.emplace_back( tween.done );
				::tweens.erase( ::tweens.begin() + i );
				continue;
			}
			++i;
		}
		for ( auto& done : finished ) done();
	}

	// the mouse: where it is in Gui pixels, and whether the Gui may have it
	bool listening = false;
	uint32_t hoveredId = 0, pressedId = 0, grippedId = 0, clickedId = 0;
	int gripped = 0; // what of it: 1 its bar down, 2 its bar across, 3 its edge
	double hoveredSince = 0.0, clickedAt = 0.0;
	bool wasDown = false, wasRight = false;
	limen::gui::Root* context = NULL; // the context menu that is open
	pod::Vector2f mouseAt = {};
	// a key's (or a pad button's) state as the keys go: down last frame, and when it goes again held; a key held since before it was seen (the one that
	// opened a menu, held on) never does
	struct Key { bool was = false; double repeatAt = -1.0; };
	limen::stl::unordered_map<limen::stl::string, Key> padWas;
	bool hoveringNow = false;
	// the keyboard's field
	uint32_t typingId = 0;
	limen::gui::Root* rootOf( limen::gui::Panel* panel ) {
		while ( panel && panel->parent ) panel = panel->parent;
		for ( auto* root : ::attached ) if ( root->panel == panel ) return root;
		return NULL;
	}
	// the control a panel the mouse is on is: it, or a row's list
	limen::gui::Panel* controlOf( limen::gui::Panel* p ) {
		if ( p && p->focusable() ) return p;
		if ( p && p->kind == "row" && p->parent && p->parent->focusable() ) return p->parent;
		return NULL;
	}
	// its skin's sound, as the keys or the mouse come to a control (move) or it is used (use): a menu's (a modal root's); a root that `clicks`, used only
	void sound( limen::gui::Panel* p, bool use ) {
		if ( !p ) return;
		const auto* root = ::rootOf( p );
		if ( !root || !( root->modal || ( use && root->clicks ) ) ) return;
		const auto& skin = limen::gui::skinOf( *p );
		const auto& ref = use ? skin.sounds.use : skin.sounds.move;
		if ( ref.empty() ) return;
		limen::sound::Play how; how.spatial = false;
		limen::sound::play( limen::scene::current(), ref, how );
	}
	// a scroll bar's track and grip (laid out): down, at its side; across, under it
	struct Bar { pod::Vector4f track = {}, grip = {}; float over = 0.0f; };
	Bar barOf( const limen::gui::Panel& p, bool across = false ) {
		Bar b;
		const float content = across ? p.contentX : p.content, seen = across ? p.view.z : p.view.w;
		b.over = content - seen;
		if ( !( across ? p.scrollX : p.scroll ) || b.over <= 0.5f ) { b.over = 0.0f; return b; }
		const float w = limen::gui::skinOf( p ).bar, at = across ? p.scrolledX : p.scrolled;
		const float length = std::min( seen, std::max( w * 2.0f, seen * seen / content ) );
		if ( across ) { b.track = { p.view.x, p.view.y + p.view.w, p.view.z, w }; b.grip = { b.track.x + ( seen - length ) * at / b.over, b.track.y, length, w }; }
		else { b.track = { p.view.x + p.view.z, p.view.y, w, p.view.w }; b.grip = { b.track.x, b.track.y + ( seen - length ) * at / b.over, w, length }; }
		return b;
	}
	// a resizable docked panel's edge toward what is left of its parent (laid out)
	pod::Vector4f edgeOf( const limen::gui::Panel& p ) {
		if ( !p.resizable ) return {};
		const float t = 6.0f;
		const auto& b = p.box;
		switch ( p.dock ) {
			case limen::gui::Dock::LEFT: return { b.x + b.z - t, b.y, t, b.w };
			case limen::gui::Dock::RIGHT: return { b.x, b.y, t, b.w };
			case limen::gui::Dock::TOP: return { b.x, b.y + b.w - t, b.z, t };
			case limen::gui::Dock::BOTTOM: return { b.x, b.y, b.z, t };
			default: return {};
		}
	}
}

namespace {
	limen::stl::vector<limen::gui::Root*> buried;
}
bool limen::gui::buried( const Root* root ) { return std::find( ::buried.begin(), ::buried.end(), root ) != ::buried.end(); }
void limen::gui::bury( Root* root ) {
	if ( !root || limen::gui::buried( root ) ) return;
	limen::gui::detach( *root );
	root->dismiss = {};
	::buried.emplace_back( root );
}
void limen::gui::keyboard::take( Panel& panel ) {
	if ( auto* was = holder(); was && was != &panel ) give( *was );
	limen::inputs::focus( &panel, false );
	::typingId = panel.id;
	::typingSince = ::frameNo;
}
void limen::gui::keyboard::give( Panel& panel ) {
	if ( ::typingId != panel.id ) return;
	limen::inputs::release( &panel );
	::typingId = 0;
	panel.blur();
}
limen::gui::Panel* limen::gui::keyboard::holder() { return limen::gui::find( ::typingId ); }

limen::gui::Panel::~Panel() {
	limen::gui::keyboard::give( *this );
	::byId.erase( id );
	for ( auto* child : children ) { child->parent = NULL; delete child; }
	children.clear();
}

bool limen::gui::Panel::takes() const {
	if ( !mouse || !visible ) return false;
	return focusable() || scroll || scrollX || resizable || ground.w != 0.0f || ( menu.is_array() && !menu.empty() ) || !handlers.empty() || ( events.is_object() && !events.empty() );
}
bool limen::gui::Panel::grabs( const pod::Vector2f& point ) const {
	const auto edge = ::edgeOf( *this );
	if ( edge.z > 0.0f && v::within( point, toDrawn( edge ) ) ) return true;
	for ( const bool across : { false, true } ) { const auto bar = ::barOf( *this, across ); if ( bar.over > 0.0f && v::within( point, toDrawn( bar.track ) ) ) return true; }
	return false;
}
pod::Vector4f limen::gui::Panel::toDrawn( const pod::Vector4f& laid ) const {
	const float s = box.z > 0.0f ? drawn.z / box.z : box.w > 0.0f ? drawn.w / box.w : 1.0f;
	return { drawn.x + ( laid.x - box.x ) * s, drawn.y + ( laid.y - box.y ) * s, laid.z * s, laid.w * s };
}
pod::Vector4f limen::gui::Panel::inner( const Skin&, const pod::Vector4f& b ) const {
	return { b.x + padding.x, b.y + padding.y, std::max( 0.0f, b.z - padding.x - padding.z ), std::max( 0.0f, b.w - padding.y - padding.w ) };
}

pod::Vector2f limen::gui::Panel::measure( float width ) const { return measureChildren( width ); }
pod::Vector2f limen::gui::Panel::measureChildren( float width ) const {
	float stackW = 0.0f, stackH = 0.0f, maxW = 0.0f, maxH = 0.0f;
	float x = 0.0f, y = 0.0f, row = 0.0f, flowW = 0.0f; // a flow's
	for ( const auto* c : children ) {
		if ( !c->visible ) continue;
		const float mw = c->margin.x + c->margin.z, mh = c->margin.y + c->margin.w;
		if ( flow && c->dock == Dock::NONE ) {
			const auto s = sizeIn( *c, { width, 0.0f } );
			if ( x > 0.0f && width > 0.0f && x + s.x + mw > width ) { x = 0.0f; y += row + spacing; row = 0.0f; }
			x += s.x + mw; flowW = std::max( flowW, x ); x += spacing;
			row = std::max( row, s.y + mh );
			continue;
		}
		switch ( c->dock ) {
			case Dock::TOP: case Dock::BOTTOM: {
				const float w = width > 0.0f ? width - mw : widthAt( *c, 0.0f );
				stackH += heightAt( *c, w, 0.0f ) + mh; maxW = std::max( maxW, w + mw );
			} break;
			case Dock::LEFT: case Dock::RIGHT: { const float w = widthAt( *c, width ); stackW += w + mw; maxH = std::max( maxH, heightAt( *c, w, 0.0f ) + mh ); } break; // (a part of the width: of the width given)
			// (one that fills: at the width left to it, what is beside it before it taken; a colour stacks when that is narrow, wrapped text is as tall as it wraps)
			case Dock::FILL: { const float w = width > 0.0f ? std::max( 0.0f, width - stackW - mw ) : widthAt( *c, 0.0f ); maxW = std::max( maxW, stackW + w + mw ); maxH = std::max( maxH, heightAt( *c, w, 0.0f ) + mh ); } break;
			default: { const auto s = sizeIn( *c, { 0.0f, 0.0f } ); maxW = std::max( maxW, c->position.x + s.x + mw ); maxH = std::max( maxH, c->position.y + s.y + mh ); } break;
		}
	}
	if ( flow ) { maxW = std::max( maxW, flowW ); maxH = std::max( maxH, y + row ); }
	return { std::max( maxW, stackW ), std::max( maxH, stackH ) };
}

void limen::gui::Panel::draw( const Skin& skin, const pod::Vector4f& b, float alpha, float scale ) const {
	const bool skinned = ground.w < 0.0f;
	const float radius = ( round >= 0.0f ? round : skinned ? skin.round : 0.0f ) * scale;
	const auto g = skinned ? skin.ground : ground;
	const bool imaged = skinned && ( ( kind == "window" && limen::gui::paint::part( skin, "window", b, scale, color, alpha ) ) || limen::gui::paint::part( skin, "panel", b, scale, color, alpha ) );
	if ( g.w > 0.0f && !imaged ) limen::gui::paint::fill( b, v::tinted( g, color, alpha ), radius );
	if ( border.w < 0.0f && skin.bevel ) limen::gui::paint::bevel( skin, b, scale, false, color, alpha );
	else if ( border.w != 0.0f ) limen::gui::paint::frame( b, v::tinted( border.w < 0.0f ? skin.accent : border, color, alpha ), skin.edge * scale, radius );
}
void limen::gui::Panel::drawOver( const Skin& skin, const pod::Vector4f&, float alpha, float scale ) const {
	for ( const bool across : { false, true } ) {
		const auto bar = ::barOf( *this, across );
		if ( bar.over <= 0.0f ) continue;
		const bool mine = ::grippedId == id && ::gripped == ( across ? 2 : 1 );
		limen::gui::paint::well( skin, toDrawn( bar.track ), scale, color, alpha * 0.6f, false );
		const bool lit = mine || ( hovered && v::within( ::mouseAt, toDrawn( bar.grip ) ) );
		if ( !limen::gui::paint::part( skin, "grip", toDrawn( bar.grip ), scale, color, alpha ) ) limen::gui::paint::control( skin, toDrawn( bar.grip ), scale, lit, mine, true, color, alpha );
	}
	// a resizable edge, lit while the mouse is on it or drags it
	const auto edge = ::edgeOf( *this );
	if ( edge.z > 0.0f && ( ( ::grippedId == id && ::gripped == 3 ) || ( hovered && v::within( ::mouseAt, toDrawn( edge ) ) ) ) ) {
		auto at = toDrawn( edge );
		const float e = std::max( 1.0f, skin.edge * scale );
		if ( dock == Dock::LEFT || dock == Dock::RIGHT ) at = { dock == Dock::LEFT ? at.x + at.z - e : at.x, at.y, e, at.w };
		else at = { at.x, dock == Dock::TOP ? at.y + at.w - e : at.y, at.z, e };
		limen::gui::rect( at, v::tinted( skin.bevel ? skin.light : skin.accent, color, alpha ) );
	}
}
bool limen::gui::Panel::act( const Event& e ) {
	const Bar bars[2] = { ::barOf( *this ), ::barOf( *this, true ) };
	const auto edge = ::edgeOf( *this );
	const float s = box.z > 0.0f ? drawn.z / box.z : box.w > 0.0f ? drawn.w / box.w : 1.0f;
	if ( e.type == "press" ) {
		if ( edge.z > 0.0f && v::within( e.mouse, toDrawn( edge ) ) ) { ::grippedId = id; ::gripped = 3; return true; }
		for ( int i = 0; i < 2; ++i ) {
			if ( bars[i].over <= 0.0f || !v::within( e.mouse, toDrawn( bars[i].track ) ) ) continue;
			const auto grip = toDrawn( bars[i].grip );
			if ( v::within( e.mouse, grip ) ) { ::grippedId = id; ::gripped = i + 1; }
			else if ( i == 0 ) scrolled = std::clamp( scrolled + ( e.mouse.y < grip.y ? -view.w : view.w ), 0.0f, bars[0].over ); // a page
			else scrolledX = std::clamp( scrolledX + ( e.mouse.x < grip.x ? -view.z : view.z ), 0.0f, bars[1].over );
			return true;
		}
		return false;
	}
	if ( e.type == "drag" && ::grippedId == id ) {
		const pod::Vector2f d = e.delta / s;
		if ( ::gripped == 3 ) {
			// its size by the edge, in pixels from now on
			const float least = limits.x > 0.0f ? limits.x : 24.0f, most = limits.y > 0.0f ? limits.y : 1.0e6f;
			if ( dock == Dock::LEFT || dock == Dock::RIGHT ) { size.x = std::clamp( box.z + ( dock == Dock::LEFT ? d.x : -d.x ), least, most ); part.x = 0.0f; }
			else { size.y = std::clamp( box.w + ( dock == Dock::TOP ? d.y : -d.y ), least, most ); part.y = 0.0f; }
		} else if ( ::gripped == 1 ) scrolled = std::clamp( scrolled + d.y * bars[0].over / std::max( 1.0f, view.w - bars[0].grip.w ), 0.0f, bars[0].over );
		else if ( ::gripped == 2 ) scrolledX = std::clamp( scrolledX + d.x * bars[1].over / std::max( 1.0f, view.z - bars[1].grip.z ), 0.0f, bars[1].over );
		return true;
	}
	if ( e.type == "release" && ::grippedId == id ) { ::grippedId = 0; ::gripped = 0; return true; }
	if ( e.type == "wheel" && ( bars[0].over > 0.0f || bars[1].over > 0.0f ) ) {
		// (Shift, or nothing to scroll down: across)
		const bool across = bars[1].over > 0.0f && ( bars[0].over <= 0.0f || limen::inputs::kbm::states::LShift || limen::inputs::kbm::states::RShift );
		const float step = e.wheel * limen::gui::lineHeight( { .size = limen::gui::skinOf( *this ).size } ) * 3.0f;
		if ( across ) scrolledX = std::clamp( scrolledX - step, 0.0f, bars[1].over );
		else scrolled = std::clamp( scrolled - step, 0.0f, bars[0].over );
		return true; // (at its ends too: what it is in does not scroll instead)
	}
	return false;
}

bool limen::gui::Panel::set( const limen::stl::string& key, const ext::json::Value& j ) {
	if ( key == "name" ) name = j.as<limen::stl::string>( name );
	else if ( key == "position" ) position = v::pair( j, position );
	else if ( key == "x" ) position.x = j.as<float>( position.x );
	else if ( key == "y" ) position.y = j.as<float>( position.y );
	else if ( key == "anchor" ) anchor = v::point( j, anchor );
	else if ( key == "pivot" ) pivot = v::point( j, pivot );
	else if ( key == "align" ) anchor = pivot = v::point( j, anchor );
	else if ( key == "size" ) {
		if ( j.is_array() && j.size() >= 2 ) { v::sized( j[0], size.x, part.x ); v::sized( j[1], size.y, part.y ); }
		else { v::sized( j, size.x, part.x ); size.y = size.x; part.y = part.x; }
	}
	else if ( key == "width" ) v::sized( j, size.x, part.x );
	else if ( key == "height" ) v::sized( j, size.y, part.y );
	else if ( key == "fit" ) fit = j.as<bool>( fit );
	else if ( key == "aspect" ) aspect = j.as<float>( aspect );
	else if ( key == "dock" ) {
		const auto d = j.as<limen::stl::string>( "" );
		dock = d == "top" ? Dock::TOP : d == "bottom" ? Dock::BOTTOM : d == "left" ? Dock::LEFT : d == "right" ? Dock::RIGHT : d == "fill" ? Dock::FILL : Dock::NONE;
	}
	else if ( key == "margin" ) margin = v::edges( j, margin );
	else if ( key == "padding" ) padding = v::edges( j, padding );
	else if ( key == "flow" ) flow = j.as<bool>( flow );
	else if ( key == "spacing" ) spacing = j.as<float>( spacing );
	else if ( key == "scroll" ) {
		const auto how = j.is_string() ? j.as<limen::stl::string>( "" ) : limen::stl::string( j.as<bool>( false ) ? "y" : "" );
		scroll = how == "y" || how == "both"; scrollX = how == "x" || how == "both";
	}
	else if ( key == "scrolledX" ) scrolledX = j.as<float>( scrolledX );
	else if ( key == "resizable" ) {
		resizable = j.is_array() || j.as<bool>( false );
		if ( j.is_array() ) limits = v::pair( j, limits );
	}
	else if ( key == "menu" ) menu = j;
	else if ( key == "scrolled" ) scrolled = j.as<float>( scrolled );
	else if ( key == "visible" ) visible = j.as<bool>( visible );
	else if ( key == "enabled" ) enabled = j.as<bool>( enabled );
	else if ( key == "mouse" ) mouse = j.as<bool>( mouse );
	else if ( key == "control" ) control = j.as<bool>( control );
	else if ( key == "clip" ) clip = j.as<bool>( clip );
	else if ( key == "alpha" ) alpha = j.as<float>( alpha );
	else if ( key == "scale" ) scale = j.as<float>( scale );
	else if ( key == "color" ) color = v::colour( j, color );
	else if ( key == "ground" ) ground = j.is_boolean() ? ( j.get<bool>() ? pod::Vector4f{ 0, 0, 0, -1 } : pod::Vector4f{} ) : v::colour( j, ground );
	else if ( key == "border" ) border = j.is_boolean() ? ( j.get<bool>() ? pod::Vector4f{ 0, 0, 0, -1 } : pod::Vector4f{} ) : v::colour( j, border );
	else if ( key == "round" ) round = j.as<float>( round );
	else if ( key == "skin" ) skin = j.as<limen::stl::string>( skin );
	else if ( key == "title" ) title = j.as<limen::stl::string>( title );
	else if ( key == "tooltip" ) tooltip = j.as<limen::stl::string>( tooltip );
	else if ( key == "on" ) events = j;
	else return false;
	return true;
}
ext::json::Value limen::gui::Panel::get( const limen::stl::string& key ) const {
	ext::json::Value j;
	if ( key == "kind" ) j = kind;
	else if ( key == "name" ) j = name;
	else if ( key == "position" ) j = v::json( { position.x, position.y } );
	else if ( key == "x" ) j = position.x;
	else if ( key == "y" ) j = position.y;
	else if ( key == "anchor" ) j = v::json( { anchor.x, anchor.y } );
	else if ( key == "pivot" ) j = v::json( { pivot.x, pivot.y } );
	else if ( key == "size" ) { j.emplace_back( v::sizeJson( size.x, part.x ) ); j.emplace_back( v::sizeJson( size.y, part.y ) ); }
	else if ( key == "width" ) j = v::sizeJson( size.x, part.x );
	else if ( key == "height" ) j = v::sizeJson( size.y, part.y );
	else if ( key == "fit" ) j = fit;
	else if ( key == "aspect" ) j = aspect;
	else if ( key == "dock" ) j = dock == Dock::TOP ? "top" : dock == Dock::BOTTOM ? "bottom" : dock == Dock::LEFT ? "left" : dock == Dock::RIGHT ? "right" : dock == Dock::FILL ? "fill" : "none";
	else if ( key == "margin" ) j = v::json( { margin.x, margin.y, margin.z, margin.w } );
	else if ( key == "padding" ) j = v::json( { padding.x, padding.y, padding.z, padding.w } );
	else if ( key == "flow" ) j = flow;
	else if ( key == "spacing" ) j = spacing;
	else if ( key == "scroll" ) j = scroll && scrollX ? "both" : scrollX ? "x" : scroll ? "y" : "";
	else if ( key == "scrolledX" ) j = scrolledX;
	else if ( key == "contentX" ) j = contentX;
	else if ( key == "resizable" ) j = resizable;
	else if ( key == "menu" ) j = menu;
	else if ( key == "scrolled" ) j = scrolled;
	else if ( key == "content" ) j = content;
	else if ( key == "visible" ) j = visible;
	else if ( key == "enabled" ) j = enabled;
	else if ( key == "mouse" ) j = mouse;
	else if ( key == "control" ) j = control;
	else if ( key == "clip" ) j = clip;
	else if ( key == "alpha" ) j = alpha;
	else if ( key == "scale" ) j = scale;
	else if ( key == "color" ) j = v::json( { color.x, color.y, color.z, color.w } );
	else if ( key == "ground" ) j = v::json( { ground.x, ground.y, ground.z, ground.w } );
	else if ( key == "border" ) j = v::json( { border.x, border.y, border.z, border.w } );
	else if ( key == "round" ) j = round;
	else if ( key == "skin" ) j = skin;
	else if ( key == "title" ) j = title;
	else if ( key == "tooltip" ) j = tooltip;
	else if ( key == "box" ) j = v::json( { box.x, box.y, box.z, box.w } );
	else if ( key == "view" ) j = v::json( { view.x, view.y, view.z, view.w } );
	else if ( key == "hovered" ) j = hovered;
	else if ( key == "pressed" ) j = pressed;
	else if ( key == "selected" ) j = selected;
	else if ( key == "on" ) j = events;
	return j;
}

limen::gui::Panel* limen::gui::Panel::add( Panel* child ) {
	if ( !child ) return NULL;
	if ( child->parent ) { auto& siblings = child->parent->children; siblings.erase( std::remove( siblings.begin(), siblings.end(), child ), siblings.end() ); }
	child->parent = this;
	children.emplace_back( child );
	return child;
}
void limen::gui::Panel::remove( Panel* child ) {
	auto it = std::find( children.begin(), children.end(), child );
	if ( it == children.end() ) return;
	children.erase( it );
	child->parent = NULL;
	delete child;
}
void limen::gui::Panel::clear() {
	auto list = std::move( children );
	children.clear();
	for ( auto* child : list ) { child->parent = NULL; delete child; }
}
limen::gui::Panel* limen::gui::Panel::find( const limen::stl::string& wanted ) {
	if ( name == wanted ) return this;
	for ( auto* c : children ) if ( auto* found = c->find( wanted ) ) return found;
	return NULL;
}
limen::gui::Panel* limen::gui::Panel::at( const pod::Vector2f& p ) {
	if ( !visible ) return NULL;
	const bool inside = v::within( p, drawn );
	if ( ( clip || scroll ) && !inside ) return NULL;
	if ( inside && grabs( p ) ) return this;
	if ( !scroll || v::within( p, toDrawn( view ) ) ) for ( auto it = children.rbegin(); it != children.rend(); ++it ) if ( auto* found = ( *it )->at( p ) ) return found;
	return inside && takes() ? this : NULL;
}
void limen::gui::Panel::on( const limen::stl::string& type, const handler_t& handler ) { handlers[type].emplace_back( handler ); }
bool limen::gui::Panel::fire( const Event& event ) {
	const uint32_t self = id;
	bool handled = act( event );
	if ( !limen::gui::find( self ) ) return true;
	if ( auto it = handlers.find( event.type ); it != handlers.end() && !it->second.empty() ) {
		const auto copies = it->second; // (a handler may add or take handlers, or the panel)
		for ( const auto& handler : copies ) { handler( *this, event ); if ( !limen::gui::find( self ) ) return true; }
		handled = true;
	}
	if ( events.is_object() && events.contains( event.type ) ) {
		auto* root = ::rootOf( this );
		const auto& hooks = events[event.type];
		if ( root && root->hook ) {
			if ( hooks.is_array() ) for ( size_t i = 0; i < hooks.size(); ++i ) root->hook( *this, event, hooks[i] );
			else root->hook( *this, event, hooks );
		}
		handled = true;
	}
	// (what no one took goes to the parent: a click on a button's label is the button's; not what is of the panel alone)
	static const limen::stl::string own[] = { "enter", "leave", "drag", "step", "move", "close" };
	if ( !handled && parent && std::find( std::begin( own ), std::end( own ), event.type ) == std::end( own ) ) return parent->fire( event );
	return handled;
}

limen::gui::Panel::Panel() {
	id = ++::lastId;
	::byId[id] = this;
}
limen::gui::Panel* limen::gui::find( uint32_t id ) {
	if ( !id ) return NULL;
	auto it = ::byId.find( id );
	return it == ::byId.end() ? NULL : it->second;
}

void limen::gui::layout( Panel& panel, const pod::Vector4f& inside ) {
	const uint64_t outer = ::pass; // (one laid out from within another's: its own pass)
	::pass = ++::passes;
	struct Done { uint64_t was; ~Done() { ::pass = was; } } done{ outer };
	const auto s = ::sizeIn( panel, { inside.z, inside.w } );
	::place( panel, { inside.x + panel.anchor.x * inside.z + panel.position.x - panel.pivot.x * s.x, inside.y + panel.anchor.y * inside.w + panel.position.y - panel.pivot.y * s.y, s.x, s.y } );
}

limen::gui::Root::~Root() { limen::gui::detach( *this ); }
void limen::gui::attach( Root& root ) {
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	if ( std::find( ::attached.begin(), ::attached.end(), &root ) == ::attached.end() ) ::attached.emplace_back( &root );
}
void limen::gui::detach( Root& root ) {
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	::attached.erase( std::remove( ::attached.begin(), ::attached.end(), &root ), ::attached.end() );
}
limen::stl::vector<limen::gui::Root*> limen::gui::roots() {
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	auto list = ::attached;
	std::stable_sort( list.begin(), list.end(), []( const Root* a, const Root* b ) { return a->layer < b->layer; } );
	return list;
}
bool limen::gui::hovering() { return ::hoveringNow; }
bool limen::gui::active() { return limen::gui::find( ::pressedId ) != NULL || limen::gui::keyboard::holder() != NULL; }
pod::Vector2i limen::gui::wrapMouse( int margin ) {
	auto* window = limen::Window::get();
	if ( !window ) return {};
	const auto at = window->getMousePosition();
	const auto size = window->getSize();
	// (X11's are unsigned: left of the window is a long way right)
	const int x = (int) (int32_t) at.x, y = (int) (int32_t) at.y, w = (int) size.x, h = (int) size.y;
	if ( w <= margin * 4 || h <= margin * 4 ) return {};
	pod::Vector2i to = { x, y };
	if ( x < margin ) to.x = w - margin - 1; else if ( x > w - margin - 1 ) to.x = margin;
	if ( y < margin ) to.y = h - margin - 1; else if ( y > h - margin - 1 ) to.y = margin;
	if ( to.x == x && to.y == y ) return {};
	auto moved = at;
	moved.x = to.x; moved.y = to.y;
	window->setMousePosition( moved );
	return { to.x - x, to.y - y };
}
bool limen::gui::modal() {
	// (the player's input asks from its own thread: a root is detached under the lock before its panel is deleted)
	std::lock_guard<std::mutex> lock( ::rootsMutex );
	for ( const auto* root : ::attached ) if ( root->modal && root->panel && root->panel->visible ) return true;
	return false;
}
pod::Vector2f limen::gui::mouse() { return ::mouseAt; }
namespace {
	void describe( const limen::gui::Panel& p, int depth, limen::stl::string& out ) {
		const auto text = p.get( "text" );
		const auto shown = text.is_string() && !text.as<limen::stl::string>( "" ).empty() ? text.as<limen::stl::string>( "" ) : p.title; // (its text, or its title: a section's, a page's)
		const auto caption = !shown.empty() ? FMT_FORMAT( " \"{}\"", shown.substr( 0, 32 ) ) : !p.tooltip.empty() ? FMT_FORMAT( " tip \"{}\"", p.tooltip.substr( 0, 64 ) ) : limen::stl::string(); // (or its tooltip: an icon's)
		out += FMT_FORMAT( "\n{}{} {} [{:.0f} {:.0f} {:.0f} {:.0f}]{}{}{}{}{}{}", limen::stl::string( depth * 2, ' ' ), p.kind, p.name.empty() ? "-" : p.name, p.box.x, p.box.y, p.box.z, p.box.w, p.visible ? "" : " hidden", p.hovered ? " hovered" : "", p.selected ? " selected" : "", p.pressed ? " pressed" : "", limen::gui::keyboard::holder() == &p ? " typing" : "", caption );
		for ( const auto* c : p.children ) describe( *c, depth + 1, out );
	}
}
limen::stl::string limen::gui::describe() {
	limen::stl::string out = ::cursorShown ? "cursor out" : "cursor hidden";
	for ( const auto* root : limen::gui::roots() ) {
		out += FMT_FORMAT( "\nroot layer {}{}", root->layer, root->modal ? " modal" : "" );
		if ( root->panel ) ::describe( *root->panel, 1, out );
	}
	return out;
}

void limen::gui::animate( Panel& panel, const ext::json::Value& to, float seconds, const limen::stl::string& ease, const std::function<void()>& done ) {
	bool any = false;
	if ( to.is_object() ) for ( const auto& [ key, target ] : to.items() ) {
		::tweens.erase( std::remove_if( ::tweens.begin(), ::tweens.end(), [&]( const Tween& t ) { return t.id == panel.id && t.key == key; } ), ::tweens.end() );
		Tween tween;
		tween.id = panel.id; tween.key = key; tween.seconds = std::max( 0.0f, seconds ); tween.smooth = ease != "linear"; tween.number = target.is_number();
		::numbers( panel.get( key ), tween.from );
		::numbers( target, tween.to );
		if ( tween.from.size() != tween.to.size() || tween.to.empty() ) { panel.set( key, target ); continue; } // (what can't be eased is set)
		::tweens.emplace_back( tween );
		any = true;
	}
	if ( !done ) return;
	if ( any ) ::tweens.back().done = done; else done();
}

void limen::gui::panels() {
	if ( !::listening ) {
		::listening = true;
		limen::hook::add( "window:Mouse.CursorVisibility", []( pod::payloads::windowMouseCursorVisibility& payload ){ ::cursorShown = payload.mouse.visible; } );
	}
	++::frameNo;
	for ( auto* root : ::buried ) { delete root->panel; delete root; }
	::buried.clear();
	::stepTweens( limen::time::delta );
	auto list = limen::gui::roots();
	const auto screen = limen::gui::screen();

	// the mouse, to the front-most panel under it (laid out the frame before)
	pod::Vector2f mouse = {};
	bool open = ::cursorShown;
	if ( auto* window = limen::Window::get() ) {
		const auto at = window->getMousePosition();
		const auto size = window->getSize();
		mouse = { (float) at.x * screen.x / std::max( 1.0f, (float) size.x ), (float) at.y * screen.y / std::max( 1.0f, (float) size.y ) }; // (the Dreamcast's are longs)
	} else open = false;
	const pod::Vector2f moved = mouse - ::mouseAt;
	::mouseAt = mouse;
	Panel* over = NULL;
	Root* overRoot = NULL;
	if ( open ) for ( auto it = list.rbegin(); it != list.rend() && !over; ++it ) if ( ( *it )->panel && ( over = ( *it )->panel->at( mouse ) ) ) overRoot = *it;
	::hoveringNow = over != NULL;
	auto* was = limen::gui::find( ::hoveredId );
	if ( was != over ) {
		::hoveredId = over ? over->id : 0;
		::hoveredSince = limen::time::current;
		if ( was ) { was->hovered = false; was->fire( Event{ "leave", mouse } ); }
		if ( over ) { over->hovered = true; over->fire( Event{ "enter", mouse } ); }
		over = limen::gui::find( ::hoveredId ); // (a handler may have taken it)
		// what the mouse comes to is what the keys have (what it is in: a list's row is its list), until they choose another; a control come to
		// itself makes its sound
		if ( auto* to = ::controlOf( over ); to && overRoot && to->usable() && to->id != overRoot->selected ) ::sound( to, false );
		for ( auto* p = over; p && overRoot; p = p->parent ) if ( p->focusable() ) { overRoot->selected = p->id; break; }
	}
	const bool down = open && limen::inputs::kbm::states::Mouse1, right = open && limen::inputs::kbm::states::Mouse2;
	if ( ( down && !::wasDown ) || ( right && !::wasRight ) ) {
		// (a click elsewhere takes the keyboard from a field, and closes a popup)
		if ( auto* typing = limen::gui::keyboard::holder(); typing && typing != over ) limen::gui::keyboard::give( *typing );
		bool dismissed = false;
		for ( auto* root : list ) {
			if ( !root->dismiss || root == overRoot ) continue;
			bool owners = false; // (a press on what opened it is that one's: it closes it itself)
			for ( auto* p = over; p && !owners; p = p->parent ) owners = p->id == root->owner;
			if ( owners ) continue;
			auto dismiss = root->dismiss; dismiss(); dismissed = true;
		}
		if ( dismissed ) list = limen::gui::roots();
	}
	if ( down && !::wasDown && over && over->usable() ) { ::pressedId = over->id; over->pressed = true; over->fire( Event{ "press", mouse } ); }
	// a right click: what is under it told (a row chosen), then the menu of it (or of what it is in)
	if ( right && !::wasRight && over && over->usable() ) {
		const uint32_t oid = over->id;
		over->fire( Event{ "context", mouse } );
		over = limen::gui::find( oid );
		for ( auto* p = over; p; p = p->parent ) {
			if ( !p->menu.is_array() || p->menu.empty() || !p->usable() ) continue;
			if ( auto* was = ::context ) { ::context = NULL; limen::gui::bury( was ); }
			const uint32_t pid = p->id;
			const auto items = p->menu;
			::context = limen::gui::popup( *p, items, { mouse.x, mouse.y, 0.0f, 0.0f }, -1, [pid, items]( int index ) {
				::context = NULL;
				auto* panel = limen::gui::find( pid );
				if ( !panel || index < 0 || index >= (int) items.size() ) return;
				Event e{ "menu" };
				e.value = items[index].is_object() ? ( items[index].contains( "value" ) ? items[index]["value"] : items[index]["text"] ) : items[index];
				panel->fire( e );
			} );
			break;
		}
	}
	::wasRight = right;
	if ( down && ::wasDown && ( moved.x != 0.0f || moved.y != 0.0f ) ) if ( auto* pressed = limen::gui::find( ::pressedId ) ) pressed->fire( Event{ "drag", mouse, 0.0f, moved } );
	// a drag that goes on past the window's edges (a number's): the mouse goes on from the other, and the jump is not a move the next frame
	if ( down && ::wasDown ) if ( auto* pressed = limen::gui::find( ::pressedId ); pressed && pressed->wraps() ) {
		const auto jump = limen::gui::wrapMouse();
		if ( jump.x || jump.y ) if ( auto* window = limen::Window::get() ) {
			const auto size = window->getSize();
			::mouseAt = ::mouseAt + pod::Vector2f{ (float) jump.x * screen.x / std::max( 1.0f, (float) size.x ), (float) jump.y * screen.y / std::max( 1.0f, (float) size.y ) };
		}
	}
	if ( !down && ::wasDown ) {
		if ( auto* pressed = limen::gui::find( ::pressedId ) ) {
			const uint32_t pid = pressed->id;
			pressed->pressed = false;
			pressed->fire( Event{ "release", mouse } );
			if ( ( pressed = limen::gui::find( pid ) ) && pressed == limen::gui::find( ::hoveredId ) && pressed->usable() ) {
				const bool twice = ::clickedId == pid && limen::time::current - ::clickedAt < 0.4;
				::sound( ::controlOf( pressed ), true );
				pressed->fire( Event{ "click", mouse } );
				if ( twice && ( pressed = limen::gui::find( pid ) ) ) { pressed->fire( Event{ "double", mouse } ); ::clickedId = 0; }
				else { ::clickedId = pid; ::clickedAt = limen::time::current; }
			}
		}
		::pressedId = 0;
		::grippedId = 0; ::gripped = 0;
	}
	::wasDown = down;
	over = limen::gui::find( ::hoveredId );
	limen::inputs::wheelOver = over && open; // (its, not the binds': a scrolled menu does not change what is in hand)
	if ( over && open && limen::inputs::kbm::states::MouseWheel != 0.0f ) over->fire( Event{ "wheel", mouse, limen::inputs::kbm::states::MouseWheel / 120.0f } );

	// the keys (and a pad's), for the front-most modal root: Up and Down choose, Left and Right step, Enter uses, Escape goes back
	// (seen every frame, a Gui or not: a key held as one opens, Escape for the pause menu, is not a press to it; nor one held as a field lets the keyboard go)
	using namespace limen::inputs;
	const bool held = limen::inputs::focused() != NULL;
	Root* modal = NULL;
	for ( auto it = list.rbegin(); it != list.rend() && !modal; ++it ) if ( ( *it )->modal && ( *it )->panel && ( *it )->panel->visible && ( *it )->panel->alpha > 0.0f ) modal = *it;
	// (one pressed with no menu up goes no further held: Tab held on as it opens the inventory is no Tab to it)
	const auto edge = [held, modal]( const char* name, bool now, bool repeats ) {
		auto& key = ::padWas[name];
		if ( held ) { key.was = true; key.repeatAt = -1.0; return false; }
		const bool first = now && !key.was;
		key.was = now;
		if ( !now ) { key.repeatAt = -1.0; return false; }
		if ( first ) { key.repeatAt = modal ? limen::time::current + 0.4 : -1.0; return true; }
		if ( repeats && key.repeatAt >= 0.0 && limen::time::current >= key.repeatAt ) { key.repeatAt = limen::time::current + 0.12; return true; }
		return false;
	};
	// a pad's by where they are: the D-pad, south uses (A on the Dreamcast's and Xbox's), east goes back, and so does Start, as Escape does: what opens
	// the pause menu closes it
	const auto pad = []( uint32_t buttons ) { return limen::controller::down( limen::controller::PAD, buttons ); };
	namespace button = limen::controller::button;
	int step = 0, side = 0;
	const bool tabbed = edge( "tab", kbm::states::Tab, true ), shifted = kbm::states::LShift || kbm::states::RShift, ctrl = kbm::states::LControl || kbm::states::RControl;
	const bool tab = tabbed && !ctrl;
	// a page along, around: Ctrl+Tab and Ctrl+Shift+Tab (a Win32 property sheet's), a pad's shoulders, or its triggers (the Dreamcast's has no shoulders)
	const auto trigger = []( const char* name ) {
		const auto* control = limen::controller::find( limen::controller::PAD, name );
		if ( control ) for ( const auto& device : limen::controller::list() ) if ( device.connected && device.kind == limen::controller::PAD && limen::controller::down( device, *control ) ) return true;
		return false;
	};
	int page = tabbed && ctrl ? ( shifted ? -1 : 1 ) : 0;
	if ( edge( "page back", pad( button::LEFT_SHOULDER ) || trigger( "left_trigger" ), true ) ) page = -1;
	if ( edge( "page on", pad( button::RIGHT_SHOULDER ) || trigger( "right_trigger" ), true ) ) page = 1;
	if ( edge( "up", kbm::states::Up || pad( button::UP ), true ) ) step = -1;
	if ( edge( "down", kbm::states::Down || pad( button::DOWN ), true ) ) step = 1;
	if ( edge( "left", kbm::states::Left || pad( button::LEFT ), true ) ) side = -1;
	if ( edge( "right", kbm::states::Right || pad( button::RIGHT ), true ) ) side = 1;
	const bool use = edge( "use", kbm::states::Enter || pad( button::SOUTH ), false );
	const bool back = edge( "back", kbm::states::Escape || pad( button::EAST | button::START ), false );
	if ( modal && !held ) {
		limen::stl::vector<Panel*> items;
		::collect( *modal->panel, items );
		auto* chosen = limen::gui::find( modal->selected );
		auto at = std::find( items.begin(), items.end(), chosen );
		if ( at == items.end() ) chosen = NULL;
		// Up and Down go to what is chosen first (a list's rows); not taken (at its ends), to the next; Tab always does
		const auto keyed = []( const char* type, float wheel = 0.0f ) { Event e{ type, {}, wheel }; e.keys = true; return e; };
		int move = 0;
		if ( step != 0 && !( chosen && chosen->usable() && chosen->fire( keyed( "move", (float) step ) ) ) ) move = step;
		if ( tab ) move = shifted ? -1 : 1;
		if ( move != 0 && !items.empty() ) {
			chosen = limen::gui::find( modal->selected );
			at = std::find( items.begin(), items.end(), chosen );
			const int n = (int) items.size();
			const int index = at != items.end() ? (int) ( at - items.begin() ) : ( move > 0 ? -1 : n );
			chosen = items[( ( index + move ) % n + n ) % n];
			modal->selected = chosen->id;
			::sound( chosen, false );
			chosen->fire( keyed( "select" ) );
		}
		// a page along: of the tabs what is chosen is in (or is), else the root's first; what was chosen on the page left, the tabs are
		if ( page != 0 ) {
			Tabs* tabs = NULL;
			for ( auto* p = limen::gui::find( modal->selected ); p && !tabs; p = p->parent ) if ( p->kind == "tabs" ) tabs = (Tabs*) p;
			for ( auto* item : items ) if ( !tabs && item->kind == "tabs" ) tabs = (Tabs*) item;
			if ( tabs && tabs->children.size() > 1 ) {
				const int n = (int) tabs->children.size();
				tabs->show( ( ( tabs->active + page ) % n + n ) % n );
				bool hidden = false;
				for ( auto* p = limen::gui::find( modal->selected ); p && p != tabs; p = p->parent ) hidden = hidden || !p->visible;
				if ( hidden || !limen::gui::find( modal->selected ) ) modal->selected = tabs->id;
				::sound( tabs, false );
			}
		}
		chosen = limen::gui::find( modal->selected );
		if ( side != 0 && chosen && chosen->usable() && chosen->fire( keyed( "step", (float) side ) ) && chosen->kind == "tabs" ) ::sound( chosen, false );
		if ( use && chosen && chosen->usable() ) { ::sound( chosen, true ); chosen->fire( keyed( "click" ) ); }
		if ( back && modal->panel ) modal->panel->fire( keyed( "back" ) );
	}

	// what is typed, to the field that has the keyboard (not what came the frame it took it: the Enter that did)
	if ( auto* typing = limen::gui::keyboard::holder() ) {
		if ( limen::inputs::focused() != typing ) ::typingId = 0; // (something else took it: the console)
		else if ( typing->typed() && ::typingSince != ::frameNo ) {
			const uint32_t tid = typing->id;
			const auto& events = limen::inputs::events();
			bool toggle = false; // (the console's key types its character too)
			for ( const auto& e : events ) toggle = toggle || ( e.type == limen::inputs::Event::KEY && e.pressed && e.text == "Tilde" );
			for ( const auto& e : events ) {
				auto* entry = (Entry*) limen::gui::find( tid );
				if ( !entry || !entry->typing() ) break;
				if ( e.type == limen::inputs::Event::TEXT ) { if ( !( toggle && ( e.text == "`" || e.text == "~" ) ) ) entry->insert( e.text ); }
				else if ( e.pressed ) entry->key( e.text, e.ctrl );
			}
		}
	}

	// laid out and drawn, each root over the screen
	for ( auto* root : limen::gui::roots() ) {
		if ( !root->panel ) continue;
		limen::stl::vector<Panel*> items;
		::collect( *root->panel, items );
		for ( auto* item : items ) { item->keyed = root == modal; item->selected = item->keyed && item->id == root->selected; }
		limen::gui::layout( *root->panel, { 0, 0, screen.x, screen.y } );
		::draw( *root->panel, Pen{} );
	}

	// the tooltip of what the mouse rests on, over all of it
	over = limen::gui::find( ::hoveredId );
	if ( over && !over->tooltip.empty() && limen::time::current - ::hoveredSince > 0.5 && !::pressedId ) {
		const auto& skin = limen::gui::skinOf( *over );
		limen::gui::Style style = { .size = skin.size * 0.85f, .color = skin.text, .font = skin.face };
		const auto size = limen::gui::measure( over->tooltip, style );
		const float pad = skin.pad * 0.75f;
		pod::Vector4f b = { mouse.x + 14.0f, mouse.y + 20.0f, size.x + pad * 2.0f, size.y + pad };
		b.x = std::min( b.x, screen.x - b.z ); b.y = b.y + b.w > screen.y ? mouse.y - b.w - 4.0f : b.y;
		limen::gui::paint::fill( b, { skin.ground.x, skin.ground.y, skin.ground.z, std::max( 0.95f, skin.ground.w ) }, skin.roundControl );
		if ( skin.bevel ) limen::gui::paint::bevel( skin, b, 1.0f, false, { 1, 1, 1, 1 }, 1.0f );
		else limen::gui::rect( { b.x, b.y, skin.edge, b.w }, skin.accent );
		limen::gui::text( { b.x + pad, b.y + pad * 0.5f }, over->tooltip, style );
	}
}
