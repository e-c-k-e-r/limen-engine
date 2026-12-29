#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/drawable/drawable.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/io/io.h>
#include <limen/engine/sound/sound.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/renderer/scene.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::VisibilityBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::VisibilityBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using State = limen::VisibilityBehavior::State;
	using Kind = limen::io::Kind;
	constexpr float STEP = 1.0f / 30.0f; // seconds between its steps as it fades

	double now( limen::Object& self ) { auto* state = limen::io::stateOf( self ); return state ? state->now() : limen::time::simulation::current; }
	// each entity of it that draws: those of a model of its own, else its node's and those under it (a node of a bigger graph), else itself
	template<typename F> void eachDrawn( limen::Object& self, F&& each ) {
		if ( limen::graph::instanceOf( std::as_const( self ) ) ) {
			const auto& model = limen::graph::modelOf( self );
			for ( int32_t i = 0; i < (int32_t) model.nodes.size(); ++i ) if ( auto* entity = limen::graph::entityOf( self, i ) ) each( &self, &model.nodes[i], *entity );
			return;
		}
		limen::Object* root = nullptr;
		if ( const auto* node = limen::graph::nodeOf( self, &root ); node && root ) {
			const auto& model = limen::graph::modelOf( *root );
			limen::stl::vector<int32_t> open{ (int32_t) ( node - model.nodes.data() ) };
			while ( !open.empty() ) {
				const int32_t i = open.back(); open.pop_back();
				if ( i < 0 || i >= (int32_t) model.nodes.size() ) continue;
				if ( auto* entity = limen::graph::entityOf( *root, i ) ) each( root, &model.nodes[i], *entity );
				for ( const int32_t child : model.nodes[i].children ) open.emplace_back( child );
			}
			return;
		}
		each( nullptr, nullptr, self );
	}
	// seen as opaque as it is now, not drawn at none
	void apply( limen::Object& self, State& m ) {
		const float at = std::clamp( m.run.at, 0.0f, 1.0f );
		::eachDrawn( self, [&]( limen::Object* root, const pod::Node* node, limen::Object& entity ) {
			if ( !entity.hasComponent<pod::Drawable>() ) return;
			auto color = entity.getComponent<pod::Drawable>().overrides.color;
			if ( color.w != at ) { color.w = at; limen::drawable::color( entity, color ); }
			const auto object = entity.getComponent<pod::Drawable>().object;
			if ( root && node ) { if ( node->mesh >= 0 ) limen::graph::setHidden( *root, *node, at <= 0.0f ); }
			else if ( object && limen::renderer::isHidden( object ) != ( at <= 0.0f ) ) limen::renderer::setHidden( object, at <= 0.0f );
		} );
	}
	void schedule( limen::Object& self, State& m ) {
		limen::io::Message step;
		step.input = "Step";
		step.parameter = limen::io::Parameter::of( (int32_t) m.run.generation );
		step.caller = self.uid();
		limen::io::input( self, step, STEP );
	}
	void stopLoop( limen::Object& self, State& m ) {
		if ( m.run.looping.empty() ) return;
		limen::sound::stop( self, m.run.looping );
		m.run.looping.clear();
	}
	void startLoop( limen::Object& self, State& m ) {
		::stopLoop( self, m );
		limen::sound::Resolved resolved;
		if ( !m.loop.empty() && limen::sound::resolve( m.loop, &self, resolved ) ) m.run.looping = limen::sound::play( self, resolved, { .loop = true, .unique = true } );
	}
	// as far as its time since the last step lets it, then its next, or where it ends: OnFadedIn, OnFadedOut
	void advance( limen::Object& self, State& m ) {
		const double at = ::now( self );
		const float dt = (float) std::max( 0.0, at - m.run.last );
		m.run.last = at;
		const float most = m.run.speed * dt;
		m.run.at += std::clamp( m.run.to - m.run.at, -most, most );
		::apply( self, m );
		if ( m.run.at != m.run.to ) { ::schedule( self, m ); return; }
		++m.run.generation;
		limen::io::fire( self, m.run.to > 0.0f ? "OnFadedIn" : "OnFadedOut", {}, self.uid() );
	}

	void changed( limen::Entity& entity, const limen::property::Property& property ) {
		auto& self = entity.as<limen::Object>();
		auto& m = self.getComponent<State>();
		// (its alpha changed while it is seen: it is seen so at once)
		if ( property.name == "visibility.alpha" && m.run.at > 0.0f && m.run.at == m.run.to ) { m.run.at = m.run.to = std::clamp( m.alpha, 0.0f, 1.0f ); ::apply( self, m ); }
	}
	static limen::init::Registration visibilityProperties( []{ limen::property::bind<limen::VisibilityBehavior::State>( ::changed ); } );
}

void limen::VisibilityBehavior::fade( limen::Object& self, bool in, float seconds ) {
	auto& m = this->getComponent<State>();
	const float to = in ? std::clamp( m.alpha, 0.0f, 1.0f ) : 0.0f;
	if ( m.run.at < 0.0f ) m.run.at = m.shown ? to : 0.0f;
	// (coming in from unseen it says its sound and starts its loop; going it stops its loop at once, as the game's apparitions do)
	if ( in && m.run.at <= 0.0f ) {
		if ( !m.sound.empty() ) limen::sound::play( self, m.sound );
		::startLoop( self, m );
	}
	if ( !in ) ::stopLoop( self, m );
	++m.run.generation;
	m.run.to = to;
	m.run.speed = seconds > 0.0f ? std::max( 1.0e-3f, std::fabs( to - m.run.at ) / seconds ) : std::max( 1.0e-3f, m.rate );
	m.run.last = ::now( self );
	if ( m.run.at == to ) { ::apply( self, m ); limen::io::fire( self, in ? "OnFadedIn" : "OnFadedOut", {}, self.uid() ); return; }
	::schedule( self, m );
}
float limen::VisibilityBehavior::alphaOf( limen::Object& self ) {
	if ( !self.hasComponent<State>() ) return 1.0f;
	const auto& m = this->getComponent<State>();
	return m.run.at < 0.0f ? ( m.shown ? m.alpha : 0.0f ) : m.run.at;
}

void limen::VisibilityBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );

	const auto meta = []( limen::Entity& e ) -> State& { return e.getComponent<State>(); };
	limen::io::declare( self, limen::io::Input{ "FadeIn", Kind::FLOAT, "it fades into sight (over these seconds; none: at its rate)", []( limen::Entity& e, const limen::io::Message& msg ) { fade( e.as<limen::Object>(), true, msg.parameter.number ); } } );
	limen::io::declare( self, limen::io::Input{ "FadeOut", Kind::FLOAT, "it fades from sight (over these seconds; none: at its rate)", []( limen::Entity& e, const limen::io::Message& msg ) { fade( e.as<limen::Object>(), false, msg.parameter.number ); } } );
	limen::io::declare( self, limen::io::Input{ "Step", Kind::INT, "(its next step)", [=]( limen::Entity& e, const limen::io::Message& msg ) {
		auto& m = meta( e );
		if ( msg.caller != e.uid() || msg.parameter.kind != Kind::INT || (uint32_t) msg.parameter.integer != m.run.generation ) return; // stale, or not its own
		::advance( e.as<limen::Object>(), m );
	} } );
	limen::io::declare( self, limen::io::Output{ "OnFadedIn", Kind::NONE, "it has faded into sight" } );
	limen::io::declare( self, limen::io::Output{ "OnFadedOut", Kind::NONE, "it has faded from sight" } );
	// (as it starts: seen or not as it says, unless its record set it; its draws are there by then)
	limen::io::atStart( self, []( limen::Entity& e ) {
		auto& self = e.as<limen::Object>();
		auto& m = self.getComponent<State>();
		if ( m.run.at < 0.0f ) m.run.at = m.run.to = m.shown ? std::clamp( m.alpha, 0.0f, 1.0f ) : 0.0f;
		::apply( self, m );
		if ( m.run.at > 0.0f && m.run.looping.empty() && !m.loop.empty() ) ::startLoop( self, m );
	} );
}
void limen::VisibilityBehavior::tick( limen::Object& self ) {}
void limen::VisibilityBehavior::render( limen::Object& self ) {}
void limen::VisibilityBehavior::destroy( limen::Object& self ) { ::stopLoop( self, this->getComponent<State>() ); }
#undef this

const limen::property::Table& limen::VisibilityBehavior::State::properties() {
	using Self = limen::VisibilityBehavior::State;
	static const auto table = limen::property::table<Self>( "visibility", {
		LIMEN_PROPERTY( alpha, "visibility.alpha", "how opaque it is seen, 0 to 1" ).min( 0 ).max( 1 ),
		LIMEN_PROPERTY( rate, "visibility.rate", "how much of its alpha a second it fades by" ).min( 0 ),
		LIMEN_PROPERTY( shown, "visibility.shown", "seen from its start" ),
		LIMEN_PROPERTY( sound, "visibility.sound", "said as it fades in" ).file(),
		LIMEN_PROPERTY( loop, "visibility.loop", "looped from its fading in until it fades out" ).file(),
	} );
	return table;
}
// where it is and where it fades to
void limen::VisibilityBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {
	if ( run.at < 0.0f ) return;
	writer.u8( 1 );
	writer.f32( run.at ); writer.f32( run.to ); writer.f32( run.speed );
}
void limen::VisibilityBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {
	if ( reader.u8() != 1 ) return;
	const float at = reader.f32(), to = reader.f32(), speed = reader.f32();
	if ( !reader.ok() ) return;
	++run.generation;
	run.at = std::clamp( at, 0.0f, 1.0f ); run.to = std::clamp( to, 0.0f, 1.0f ); run.speed = std::max( 1.0e-3f, speed );
	run.last = ::now( self );
	::apply( self, *this );
	if ( run.to > 0.0f ) ::startLoop( self, *this ); else ::stopLoop( self, *this );
	if ( run.at != run.to ) ::schedule( self, *this );
}
