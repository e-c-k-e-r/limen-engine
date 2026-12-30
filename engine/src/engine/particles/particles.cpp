#include <limen/engine/particles/behavior.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/effect/effect.h>
#include <limen/engine/description/description.h>
#include <limen/engine/io/io.h>
#include <limen/engine/record/record.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/property/entity.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/time/time.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/init/init.h>
#include <limen/ext/json/json.h>
#include <mutex>

#include <algorithm>
#include <cmath>

LIMEN_BEHAVIOR_REGISTER_CPP(limen::ParticleEmitterBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ParticleEmitterBehavior, ticks = false, renders = false, thread = "")
LIMEN_BEHAVIOR_REGISTER_CPP(limen::ParticleAttractorBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ParticleAttractorBehavior, ticks = false, renders = false, thread = "")
#define this (&self)

namespace {
	using Emitting = limen::ParticleEmitterBehavior::State;
	using Attracting = limen::ParticleAttractorBehavior::State;
	using Kind = limen::io::Kind;

	limen::stl::vector<limen::Object*> emitters, attractors;
	limen::stl::unordered_map<size_t, limen::particles::Emitter> running; // each emitter's particles, by its uid
	limen::stl::vector<pod::ParticleAttractor> pulling; // the frame's

	pod::Matrix4f modelOf( limen::Object& self ) { return limen::transform::model( limen::transform::flatten( self.getComponent<pod::Transform<>>() ) ); }
	// queued for deletion: out of the game now, though freed (and out of the lists) a frame later (a scene loaded over its own: its emitters'
	// last frame would be sent out into the new one's)
	bool gone( limen::Object& self ) { return self.getComponent<limen::ObjectBehavior::State>().system.markedForDeletion; }

	limen::stl::vector<std::pair<limen::stl::string, limen::particles::Effects>> effectSources;
	std::mutex effectsMutex;
	void apply( Emitting& m, const limen::particles::Part& part ) {
		m.settings = part.settings; m.image = part.image; m.burst = part.burst; m.duration = part.duration;
		m.columns = part.columns; m.rows = part.rows; m.fps = part.fps; m.blend = part.blend; m.region = part.region;
		m.run.bursts = m.emitting ? part.burst : 0;
	}
	// its effect's parts: the first its own, the rest emitters of their own under it (made as it is first moved, not as it is made)
	void parted( limen::Object& self, Emitting& m ) {
		m.run.parted = true;
		if ( m.effect.empty() ) return;
		limen::stl::vector<limen::particles::Part> parts;
		if ( !limen::particles::effect( m.effect, parts ) || parts.empty() ) { LIMEN_MSG_WARNING( "particles: no effect {}", m.effect ); return; }
		::apply( m, parts.front() );
		for ( size_t i = 1; i < parts.size(); ++i ) {
			ext::json::Value json;
			json["name"] = FMT_FORMAT( "{}#{}", m.effect, i );
			json["behaviors"][0] = "ParticleEmitterBehavior";
			auto& child = self.loadChild( json, true );
			child.getComponent<pod::Transform<>>().reference = &self.getComponent<pod::Transform<>>(); // (where it is)
			auto& c = child.getComponent<Emitting>();
			c.emitting = m.emitting;
			c.run.parted = true;
			::apply( c, parts[i] );
			m.run.parts.emplace_back( child.uid() );
		}
	}
	// what an input does to its effect's other parts too
	template<typename F> void eachPart( limen::Entity& e, F&& f ) {
		f( e.getComponent<Emitting>() );
		for ( const size_t uid : e.getComponent<Emitting>().run.parts ) if ( auto* part = limen::Entity::find( uid ); part && part->hasComponent<Emitting>() ) f( part->getComponent<Emitting>() );
	}

	static limen::init::Registration particleProperties( []{ limen::property::bind<Emitting>(); limen::property::bind<Attracting>(); } );
}

void limen::ParticleEmitterBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	m.run.bursts = m.burst;
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Start", Kind::NONE, "sends them out (its burst at once)", []( limen::Entity& e, const limen::io::Message& ) { ::eachPart( e, []( State& m ) { m.emitting = true; m.run.emitted = 0.0f; m.run.bursts += m.burst; } ); } } );
	limen::io::declare( self, limen::io::Input{ "Stop", Kind::NONE, "sends out no more (those out live on)", []( limen::Entity& e, const limen::io::Message& ) { ::eachPart( e, []( State& m ) { m.emitting = false; } ); } } );
	limen::io::declare( self, limen::io::Input{ "Toggle", Kind::NONE, "as it is not", []( limen::Entity& e, const limen::io::Message& ) { const bool on = !e.getComponent<State>().emitting; ::eachPart( e, [on]( State& m ) { m.emitting = on; } ); } } );
	// (Dark's: a particle group TurnOn sends launching, TurnOff not)
	limen::io::declare( self, limen::io::Input{ "TurnOn", Kind::NONE, "as Start", []( limen::Entity& e, const limen::io::Message& ) { ::eachPart( e, []( State& m ) { m.emitting = true; m.run.emitted = 0.0f; m.run.bursts += m.burst; } ); } } );
	limen::io::declare( self, limen::io::Input{ "TurnOff", Kind::NONE, "as Stop", []( limen::Entity& e, const limen::io::Message& ) { ::eachPart( e, []( State& m ) { m.emitting = false; } ); } } );
	limen::io::declare( self, limen::io::Input{ "Burst", Kind::INT, "sends out as many at once", []( limen::Entity& e, const limen::io::Message& msg ) {
		e.getComponent<State>().run.bursts += (uint32_t) std::max( 0.0, (double) msg.parameter.number );
	} } );
	::emitters.emplace_back( &self );
}
void limen::ParticleEmitterBehavior::tick( limen::Object& self ) {}
void limen::ParticleEmitterBehavior::render( limen::Object& self ) {}
void limen::ParticleEmitterBehavior::destroy( limen::Object& self ) {
	::emitters.erase( std::remove( ::emitters.begin(), ::emitters.end(), &self ), ::emitters.end() );
	::running.erase( self.uid() );
}
void limen::ParticleAttractorBehavior::initialize( limen::Object& self ) {
	auto& m = this->getComponent<State>();
	limen::description::load( self, m );
	LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( m );
	limen::io::attach( self );
	limen::io::declare( self, limen::io::Input{ "Enable", Kind::NONE, "it pulls", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().active = true; } } );
	limen::io::declare( self, limen::io::Input{ "Disable", Kind::NONE, "it does not pull", []( limen::Entity& e, const limen::io::Message& ) { e.getComponent<State>().active = false; } } );
	limen::io::declare( self, limen::io::Input{ "Toggle", Kind::NONE, "as it is not", []( limen::Entity& e, const limen::io::Message& ) { auto& m = e.getComponent<State>(); m.active = !m.active; } } );
	::attractors.emplace_back( &self );
}
void limen::ParticleAttractorBehavior::tick( limen::Object& self ) {}
void limen::ParticleAttractorBehavior::render( limen::Object& self ) {}
void limen::ParticleAttractorBehavior::destroy( limen::Object& self ) { ::attractors.erase( std::remove( ::attractors.begin(), ::attractors.end(), &self ), ::attractors.end() ); }
#undef this

namespace {
	// effects played once, by their emitters' uids, until when, and where each goes while it is followed
	struct Played { size_t uid = 0; double until = 0.0; std::function<bool( pod::Vector3f& )> follow; };
	limen::stl::vector<Played> played;
}
limen::Object* limen::particles::play( const limen::stl::string& name, const pod::Vector3f& at, const pod::Quaternion<>& orientation, float seconds, std::function<bool( pod::Vector3f& )> follow ) {
	if ( name.empty() || limen::scene::scenes.empty() ) return nullptr;
	limen::stl::vector<Part> parts;
	if ( !limen::particles::effect( name, parts ) || parts.empty() ) { LIMEN_MSG_WARNING( "particles: no effect {}", name ); return nullptr; }
	ext::json::Value json;
	json["name"] = name;
	json["behaviors"][0] = "ParticleEmitterBehavior";
	auto& made = limen::scene::current().loadChild( json, true ).as<limen::Object>();
	auto& transform = made.getComponent<pod::Transform<>>();
	transform.position = at;
	transform.orientation = orientation;
	made.getComponent<Emitting>().effect = name; // (its parts made as it is first moved)
	::played.emplace_back( Played{ made.uid(), limen::time::simulation::current + seconds, std::move( follow ) } );
	return &made;
}
void limen::particles::update( float dt ) {
	// those played once, gone in their time
	for ( auto it = ::played.begin(); it != ::played.end(); ) {
		auto* e = limen::Entity::find( it->uid );
		if ( e && limen::time::simulation::current < it->until ) {
			// one followed: where it goes now; there, it sends out no more and its own fade out
			if ( it->follow ) {
				auto& at = e->getComponent<pod::Transform<>>().position;
				if ( !it->follow( at ) ) { ::eachPart( *e, []( Emitting& m ) { m.emitting = false; } ); it->follow = {}; }
			}
			++it;
			continue;
		}
		if ( e ) e->queueDeletion();
		it = ::played.erase( it );
	}
	::pulling.clear();
	for ( auto* self : ::attractors ) {
		const auto& m = self->getComponent<Attracting>();
		if ( !m.active || ::gone( *self ) ) continue;
		auto a = m.attractor;
		a.model = ::modelOf( *self );
		::pulling.emplace_back( a );
	}
	// a backend that moves them itself (the GPU's) is told each emitter's frame; else the CPU moves them
	const bool moved = limen::renderer::movesParticles();
	static limen::stl::vector<limen::renderer::ParticleEmitterFrame> frames;
	frames.clear();
	// (an effect's parts made as its emitter is first moved: what is made now is moved from the next frame)
	for ( size_t i = 0; i < ::emitters.size(); ++i ) if ( auto& m = ::emitters[i]->getComponent<Emitting>(); !m.run.parted && !::gone( *::emitters[i] ) ) ::parted( *::emitters[i], m );
	for ( auto* self : ::emitters ) {
		if ( ::gone( *self ) ) { ::running.erase( self->uid() ); continue; }
		auto& m = self->getComponent<Emitting>();
		// (its randoms its own: its seed mixed with which it is)
		pod::ParticleSettings settings = m.settings;
		settings.seed ^= (uint32_t) ( ( (uint64_t) self->uid() * 0x9E3779B97F4A7C15ull ) >> 32 );
		const pod::Matrix4f model = ::modelOf( *self );
		const pod::Vector3f at = { model(0,3), model(1,3), model(2,3) };
		const pod::Vector3f velocity = m.run.placed && dt > 0.0f ? ( at - m.run.last ) / dt : pod::Vector3f{};
		m.run.last = at; m.run.placed = true;
		// its rate's share of the frame (what is left of a particle owed to the next), and what was asked to be sent out at once
		uint32_t count = 0;
		if ( m.emitting && m.duration > 0.0f ) {
			m.run.emitted += dt;
			if ( m.run.emitted > m.duration ) m.emitting = false;
		} else if ( !m.emitting ) m.run.emitted = 0.0f;
		if ( m.emitting && m.settings.rate > 0.0f ) {
			m.run.owed += m.settings.rate * dt;
			count = (uint32_t) m.run.owed;
			m.run.owed -= (float) count;
		} else m.run.owed = 0.0f;
		count += m.run.bursts;
		m.run.bursts = 0;
		count = std::min( count, std::max<uint32_t>( m.settings.cap, 1 ) ); // (more than it holds: only as many as it holds would be seen)
		if ( moved ) {
			// (no picture to draw: nothing drawn, as by the sprites; a refraction's, Source's particle/warp2_warp, has no colour of its own)
			const auto* picture = limen::effect::picture( m.image );
			if ( !picture || picture->frames.empty() ) { ::running.erase( self->uid() ); continue; }
			limen::renderer::ParticleEmitterFrame f;
			f.owner = self->uid(); f.settings = settings; f.model = model; f.velocity = velocity;
			f.spawned = m.run.spawned; f.count = count;
			m.run.spawned += count;
			// its picture: a sheet's (a VTF's frames: its first)
			{
				f.texture = picture->frames.front();
				const bool layered = picture->frames.size() > 1;
				f.columns = layered ? 1 : std::max<uint32_t>( m.columns, 1 ); f.rows = layered ? 1 : std::max<uint32_t>( m.rows, 1 );
				f.region = layered ? pod::Vector4f{ 0, 0, 1, 1 } : m.region;
				f.aspect = picture->aspect * ( ( f.region.z - f.region.x ) / std::max( 1.0e-6f, f.region.w - f.region.y ) ) * (float) f.rows / (float) f.columns;
			}
			f.fps = m.fps;
			f.blend = (limen::renderer::WorldSprite::Blend) m.blend;
			frames.emplace_back( f );
			::running.erase( self->uid() );
			continue;
		}
		auto& emitter = ::running[self->uid()];
		emitter.settings = settings;
		using S = pod::ParticleSettings;
		const bool simulate = settings.simulation == S::SIMULATED || ( settings.simulation == S::AUTO && limen::particles::reached( ::pulling.data(), ::pulling.size(), settings.mask ) );
		emitter.step( dt, count, model, velocity, ::pulling.data(), ::pulling.size(), simulate );
	}
	if ( moved ) limen::renderer::particles( limen::renderer::Particles{ frames, ::pulling, dt } );
}

void limen::particles::sprites( limen::stl::vector<limen::renderer::WorldSprite>& out ) {
	for ( auto* self : ::emitters ) {
		const auto found = ::running.find( self->uid() );
		if ( found == ::running.end() ) continue;
		const auto& m = self->getComponent<Emitting>();
		const auto* picture = limen::effect::picture( m.image );
		if ( !picture || picture->frames.empty() ) continue;
		const auto& s = m.settings;
		// its frames: a VTF's each a texture, else a sheet's cells
		const bool layered = picture->frames.size() > 1;
		const uint32_t columns = std::max<uint32_t>( m.columns, 1 ), rows = std::max<uint32_t>( m.rows, 1 );
		const uint32_t frames = layered ? (uint32_t) picture->frames.size() : columns * rows;
		const pod::Vector4f region = layered ? pod::Vector4f{ 0, 0, 1, 1 } : m.region;
		const float aspect = layered ? picture->aspect : picture->aspect * ( ( region.z - region.x ) / std::max( 1.0e-6f, region.w - region.y ) ) * (float) rows / (float) columns;
		found->second.each( ::modelOf( *self ), [&]( const limen::particles::Emitter::Shown& p ) {
			limen::renderer::WorldSprite w;
			w.blend = (limen::renderer::WorldSprite::Blend) m.blend;
			w.color = s.colorStart + ( s.colorEnd - s.colorStart ) * p.t;
			if ( w.color.w <= 0.0f ) return;
			const uint32_t frame = m.fps < 0.0f ? std::min( frames - 1, (uint32_t) ( limen::particles::random( s.seed, p.index, 31 ) * frames ) )
				: m.fps > 0.0f ? (uint32_t) ( (uint64_t) ( p.age * m.fps ) % frames ) : std::min( frames - 1, (uint32_t) ( p.t * frames ) );
			if ( layered ) w.texture = picture->frames[frame];
			else {
				w.texture = picture->frames[0];
				const float column = (float) ( frame % columns ), row = (float) ( frame / columns );
				const float width = ( region.z - region.x ) / columns, height = ( region.w - region.y ) / rows;
				w.uv = { region.x + column * width, region.y + row * height, region.x + ( column + 1 ) * width, region.y + ( row + 1 ) * height };
			}
			const float half = ( s.size.x + ( s.size.y - s.size.x ) * p.t ) * 0.5f;
			const float across = half * aspect;
			w.at = p.position;
			const float speed = limen::vector::norm( p.velocity );
			if ( s.facing == pod::ParticleSettings::VELOCITY && speed > 1.0e-4f ) {
				// along its way, stretched by how fast it goes
				const float along = half + s.stretch * speed * 0.5f;
				w.facing = limen::renderer::WorldSprite::AXIS;
				w.axis = p.velocity / speed;
				w.corners[0] = { -across, -along, 0 }; w.corners[1] = { -across, along, 0 }; w.corners[2] = { across, along, 0 }; w.corners[3] = { across, -along, 0 };
			} else if ( s.facing == pod::ParticleSettings::LEVEL ) {
				// lying level, facing up, turned about up at random
				const float turn = limen::particles::random( s.seed, p.index, 30 ) * 6.28318530718f;
				const pod::Vector3f x = pod::Vector3f{ std::cos( turn ), 0, std::sin( turn ) } * across, z = pod::Vector3f{ -std::sin( turn ), 0, std::cos( turn ) } * half;
				w.facing = limen::renderer::WorldSprite::FIXED;
				w.corners[0] = p.position - x + z; w.corners[1] = p.position - x - z; w.corners[2] = p.position + x - z; w.corners[3] = p.position + x + z;
			} else {
				w.facing = limen::renderer::WorldSprite::EYE;
				w.corners[0] = { -across, -half, 0 }; w.corners[1] = { -across, half, 0 }; w.corners[2] = { across, half, 0 }; w.corners[3] = { across, -half, 0 };
			}
			out.emplace_back( w );
		} );
	}
}
void limen::particles::effects( const limen::stl::string& key, Effects source ) {
	std::lock_guard<std::mutex> lock( ::effectsMutex );
	auto found = std::find_if( ::effectSources.begin(), ::effectSources.end(), [&]( const auto& s ) { return s.first == key; } );
	if ( !source ) { if ( found != ::effectSources.end() ) ::effectSources.erase( found ); return; }
	if ( found != ::effectSources.end() ) found->second = std::move( source );
	else ::effectSources.emplace_back( key, std::move( source ) );
}
bool limen::particles::effect( const limen::stl::string& name, limen::stl::vector<Part>& out ) {
	std::lock_guard<std::mutex> lock( ::effectsMutex );
	for ( const auto& [ key, source ] : ::effectSources ) if ( source( name, out ) ) return true;
	return false;
}
void limen::particles::burst( limen::Object& emitter, uint32_t count ) {
	if ( emitter.hasComponent<Emitting>() ) emitter.getComponent<Emitting>().run.bursts += count;
}
size_t limen::particles::count() {
	size_t n = 0;
	for ( const auto& [ uid, emitter ] : ::running ) n += emitter.alive();
	return n;
}

const limen::property::Table& limen::ParticleEmitterBehavior::State::properties() {
	using Self = limen::ParticleEmitterBehavior::State;
	using S = pod::ParticleSettings;
	static const auto table = limen::property::table<Self>( "particles", {
		LIMEN_PROPERTY( emitting, "particles.emitting", "it sends them out" ),
		LIMEN_PROPERTY( effect, "particles.effect", "an imported effect it is (Source's particle systems): its first part it, the rest its children" ),
		LIMEN_PROPERTY( burst, "particles.burst", "how many it sends out at once as it starts" ),
		LIMEN_PROPERTY( settings.rate, "particles.rate", "how many a second" ).min( 0 ),
		LIMEN_PROPERTY( settings.cap, "particles.cap", "the most alive at once (past it the oldest go)" ).min( 1 ),
		LIMEN_PROPERTY( settings.lifetime, "particles.lifetime", "how long each lives (s): from, to" ),
		LIMEN_PROPERTY( settings.shape, "particles.shape", "where they start" ).named( { { "point", S::POINT }, { "sphere", S::SPHERE }, { "box", S::BOX }, { "ring", S::RING } } ),
		LIMEN_PROPERTY( settings.extents, "particles.extents", "its shape's size: a sphere's radii (none: x's), a box's half extents, a ring's radii (x, z) and thickness (y)" ),
		LIMEN_PROPERTY( settings.surface, "particles.surface", "they start on its shape's surface, not in it" ),
		LIMEN_PROPERTY( settings.direction, "particles.direction", "the way they go, in its space" ),
		LIMEN_PROPERTY( settings.spread, "particles.spread", "how far from that way (degrees; 180 every way)" ).range( 0, 180 ),
		LIMEN_PROPERTY( settings.speed, "particles.speed", "how fast (m/s): from, to" ),
		LIMEN_PROPERTY( settings.radial, "particles.radial", "how fast away from its shape's middle (m/s): from, to" ),
		LIMEN_PROPERTY( settings.inherit, "particles.inherit", "how much of its own velocity they take" ),
		LIMEN_PROPERTY( duration, "particles.duration", "how long it sends them out once started (s); 0: until stopped" ).min( 0 ),
		LIMEN_PROPERTY( settings.gravity, "particles.gravity", "their gravity in the world (m/s^2)" ),
		LIMEN_PROPERTY( settings.damping, "particles.damping", "how much of their velocity goes a second" ).min( 0 ),
		LIMEN_PROPERTY( settings.size, "particles.size", "how big (m): at their start, at their end" ),
		LIMEN_PROPERTY( settings.colorStart, "particles.colorStart", "their colour at their start" ),
		LIMEN_PROPERTY( settings.colorEnd, "particles.colorEnd", "their colour at their end" ),
		LIMEN_PROPERTY( settings.facing, "particles.facing", "to the eye, along their way, or lying level" ).named( { { "eye", S::EYE }, { "velocity", S::VELOCITY }, { "level", S::LEVEL } } ),
		LIMEN_PROPERTY( settings.stretch, "particles.stretch", "facing their way: how much longer a m/s (m)" ).min( 0 ),
		LIMEN_PROPERTY( settings.local, "particles.local", "they move with it" ),
		LIMEN_PROPERTY( settings.simulation, "particles.simulation", "how the CPU moves them: closed (worked out from their age) where no attractor reaches them, else simulated" ).named( { { "auto", S::AUTO }, { "closed", S::CLOSED }, { "simulated", S::SIMULATED } } ),
		LIMEN_PROPERTY( settings.mask, "particles.mask", "the attractors' layers that pull them" ),
		LIMEN_PROPERTY( settings.seed, "particles.seed", "their randoms' seed" ),
		LIMEN_PROPERTY( image, "particles.image", "their picture" ).file(),
		LIMEN_PROPERTY( columns, "particles.columns", "its sheet's frames across" ).min( 1 ),
		LIMEN_PROPERTY( rows, "particles.rows", "its sheet's frames down" ).min( 1 ),
		LIMEN_PROPERTY( fps, "particles.fps", "its frames a second, round and round; 0: over their life; less: each its own at random" ),
		LIMEN_PROPERTY( region, "particles.region", "the part of its picture its sheet's frames are in: left, top, right, bottom" ),
		LIMEN_PROPERTY( blend, "particles.blend", "over what is behind by their alpha, added to it, or darkening it" ).named( { { "alpha", 0 }, { "additive", 1 }, { "modulate", 2 } } ),
	} );
	return table;
}
void limen::ParticleEmitterBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::ParticleEmitterBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}

const limen::property::Table& limen::ParticleAttractorBehavior::State::properties() {
	using Self = limen::ParticleAttractorBehavior::State;
	using A = pod::ParticleAttractor;
	static const auto table = limen::property::table<Self>( "attractor", {
		LIMEN_PROPERTY( active, "attractor.active", "it pulls" ),
		LIMEN_PROPERTY( attractor.shape, "attractor.shape", "where it pulls" ).named( { { "sphere", A::SPHERE }, { "box", A::BOX } } ),
		LIMEN_PROPERTY( attractor.extents, "attractor.extents", "a sphere's radius (x), a box's half extents (m)" ),
		LIMEN_PROPERTY( attractor.strength, "attractor.strength", "how hard at its middle (m/s^2); less than none pushes" ),
		LIMEN_PROPERTY( attractor.attenuation, "attractor.attenuation", "how it falls off to its edge: (1 - distance)^attenuation" ).min( 0 ),
		LIMEN_PROPERTY( attractor.directionality, "attractor.directionality", "0 to its middle, 1 along its -z" ).range( 0, 1 ),
		LIMEN_PROPERTY( attractor.mask, "attractor.mask", "the particles' layers it pulls" ),
	} );
	return table;
}
void limen::ParticleAttractorBehavior::State::pack( limen::Object& self, limen::record::Writer& writer ) {}
void limen::ParticleAttractorBehavior::State::unpack( limen::Object& self, limen::record::Reader& reader ) {}
