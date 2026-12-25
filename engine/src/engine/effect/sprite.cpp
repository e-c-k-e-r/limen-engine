#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/description/description.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/io/io.h>
#include <limen/utils/renderer/backend.h>
#include <limen/utils/init/init.h>

// a picture on an entity where it is, turned to the eye (Source's env_sprite: a lamp's glow; an energy ball's), while it is shown
namespace limen {
	namespace SpriteBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string image;
			float size = 0.0f; // metres across; 0 its picture's width times texel
			float texel = 0.0254f; // metres a texel (Source's scale 1: a unit)
			pod::Vector4f color = { 1, 1, 1, 1 };
			float fps = 10.0f;
			uint8_t blend = limen::renderer::WorldSprite::ADDITIVE;
			bool depth = true;
			bool glow = false; // over what is in front of it while its middle is seen (Source's glows)
			bool on = true;
			pod::Vector3f offset = {}; // from its place
			struct { limen::stl::string image; float seconds = 0.0f, width = 0.0f; } trail; // its path behind it, a streak (Source's SpriteTrail)
			static const limen::property::Table& properties();
		);
	}
}
LIMEN_BEHAVIOR_REGISTER_CPP(limen::SpriteBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::SpriteBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::SpriteBehavior::State;
	using Kind = limen::io::Kind;

	// what it shows given to the effects, or taken from them
	void apply( limen::Object& self ) {
		if ( !self.hasComponent<State>() ) return;
		const auto& m = self.getComponent<State>();
		if ( !m.on || m.image.empty() ) { limen::effect::release( self.uid() ); return; }
		limen::effect::Sprite sprite;
		sprite.image = m.image; sprite.at = m.offset; sprite.size = m.size; sprite.texel = m.texel; sprite.color = m.color;
		sprite.fps = m.fps; sprite.blend = m.blend; sprite.depth = m.depth; sprite.glow = m.glow;
		sprite.trail.image = m.trail.image; sprite.trail.seconds = m.trail.seconds; sprite.trail.width = m.trail.width;
		limen::effect::hold( self.uid(), sprite );
	}
	void show( limen::Object& self, bool on ) {
		self.getComponent<State>().on = on;
		apply( self );
	}

	void changed( limen::Entity& entity, const limen::property::Property& ) { apply( entity.as<limen::Object>() ); }
	static limen::init::Registration spriteProperties( []{ limen::property::bind<limen::SpriteBehavior::State>( ::changed ); } );
}

void limen::SpriteBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "ShowSprite", Kind::NONE, "it is shown", []( limen::Entity& e, const limen::io::Message& ) { ::show( e.as<limen::Object>(), true ); } } );
	limen::io::declare( self, limen::io::Input{ "HideSprite", Kind::NONE, "it is hidden", []( limen::Entity& e, const limen::io::Message& ) { ::show( e.as<limen::Object>(), false ); } } );
	limen::io::declare( self, limen::io::Input{ "ToggleSprite", Kind::NONE, "hidden if shown, else shown", []( limen::Entity& e, const limen::io::Message& ) { ::show( e.as<limen::Object>(), !e.getComponent<State>().on ); } } );
	::apply( self );
}
void limen::SpriteBehavior::tick( limen::Object& self ) {}
void limen::SpriteBehavior::render( limen::Object& self ) {}
void limen::SpriteBehavior::destroy( limen::Object& self ) { limen::effect::release( self.uid() ); }
#undef this

const limen::property::Table& limen::SpriteBehavior::State::properties() {
	using Self = limen::SpriteBehavior::State;
	static const auto table = limen::property::table<Self>( "sprite", {
		LIMEN_PROPERTY( image, "sprite.image", "its picture, a file (a Source sprite's VTF frames its animation)" ).file(),
		LIMEN_PROPERTY( size, "sprite.size", "metres across; 0 its picture's width times its texel" ).min( 0 ),
		LIMEN_PROPERTY( texel, "sprite.texel", "metres a texel of its picture is, when it has no size (Source's scale: 0.0254 a unit)" ).min( 0 ),
		LIMEN_PROPERTY( color, "sprite.color", "its colour and alpha" ),
		LIMEN_PROPERTY( fps, "sprite.fps", "its frames a second, round and round; 0 its first" ).min( 0 ),
		LIMEN_PROPERTY( blend, "sprite.blend", "0 over what is behind by its alpha, 1 added to it (a glow), 2 darkening it" ).min( 0 ).max( 2 ),
		LIMEN_PROPERTY( depth, "sprite.depth", "hidden behind what is in front of it" ),
		LIMEN_PROPERTY( glow, "sprite.glow", "drawn over what is in front of it while its middle is seen from the eye, fading in and out (a lamp's glow)" ),
		LIMEN_PROPERTY( on, "sprite.on", "it is shown (ShowSprite, HideSprite, ToggleSprite)" ),
		LIMEN_PROPERTY( offset, "sprite.offset", "where it is from its entity's place, metres" ),
		LIMEN_PROPERTY( trail.image, "sprite.trail.image", "its path behind it, a streak of this picture; none none" ).file(),
		LIMEN_PROPERTY( trail.seconds, "sprite.trail.seconds", "how much of its path, seconds of it" ).min( 0 ),
		LIMEN_PROPERTY( trail.width, "sprite.trail.width", "its trail's width, metres" ).min( 0 ),
	} );
	return table;
}
