#include <limen/engine/light/behavior.h>
#include <limen/engine/light/flash.h>
#include <limen/engine/description/description.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/engine/object/object.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

// a light that fades out and is gone: its level from 1 to 0 over its seconds (as its square: bright, then quickly dim)
namespace limen {
	namespace FlashBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float seconds = 0.1f;
			struct { double since = -1.0; } run;
			static const limen::property::Table& properties();
		);
	}
}
LIMEN_BEHAVIOR_REGISTER_CPP(limen::FlashBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::FlashBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

limen::Object* limen::light::flash( const pod::Vector3f& at, const pod::Vector3f& color, float power, float range, float seconds ) {
	if ( limen::scene::scenes.empty() || power <= 0.0f || seconds <= 0.0f ) return NULL;
	limen::description::Builder made;
	made.name( "Flash" ).behavior( "LightBehavior" ).behavior( "FlashBehavior" ).position( at );
	made.set( "light.type", limen::stl::string( "point" ) ).set( "light.color", color ).set( "light.power", power ).set( "light.range", range );
	made.set( "light.shadows", false ).set( "light.dynamic", true ).set( "flash.seconds", seconds );
	auto& scene = limen::scene::current().as<limen::Object>();
	auto& light = limen::instantiator::instantiate( "Object" ).as<limen::Object>();
	scene.addChild( light );
	light.load( std::make_shared<const limen::description::Description>( made.build() ), {} );
	light.initialize();
	return &light;
}

void limen::FlashBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	m.run.since = limen::time::current;
}
void limen::FlashBehavior::tick( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	const float t = m.seconds > 0.0f ? (float) ( limen::time::current - m.run.since ) / m.seconds : 1.0f;
	if ( t >= 1.0f ) { self.queueDeletion(); return; }
	if ( this->hasComponent<limen::LightBehavior::State>() ) this->getComponent<limen::LightBehavior::State>().level = ( 1.0f - t ) * ( 1.0f - t );
}
void limen::FlashBehavior::render( limen::Object& self ) {}
void limen::FlashBehavior::destroy( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::FlashBehavior::State::properties() {
	using Self = limen::FlashBehavior::State;
	static const auto table = limen::property::table<Self>( "flash", {
		LIMEN_PROPERTY( seconds, "flash.seconds", "seconds it fades out over, then is gone" ).min( 0 ),
	} );
	return table;
}
