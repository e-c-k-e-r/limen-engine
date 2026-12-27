#include <limen/engine/graph/graph.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/init/init.h>
#include <limen/engine/object/object.h>
#include <limen/engine/asset/asset.h>
#include <limen/engine/ext.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/mesh/mesh.h>

// impact and scrape sounds of graph bodies, see graph.h
namespace {
	// engine.audio.collisions: speeds in m/s, impactEvery in seconds
	struct Settings {
		float impactMinimum = 1.0f, impactHard = 4.0f, impactLoudest = 8.0f, impactEvery = 0.1f;
		float scrapeMinimum = 0.5f, scrapeRough = 3.0f, scrapeLoudest = 5.0f;
		static const limen::property::Table& properties() {
			using Self = Settings;
			static const auto table = limen::property::table<Self>( "collisions", {
				LIMEN_PROPERTY( impactMinimum, "impact.minimum", "min impact speed for a sound, m/s" ).min( 0 ),
				LIMEN_PROPERTY( impactHard, "impact.hard", "hard sound speed, m/s" ).min( 0 ),
				LIMEN_PROPERTY( impactLoudest, "impact.loudest", "loudest impact speed, m/s" ).min( 0 ),
				LIMEN_PROPERTY( impactEvery, "impact.every", "min seconds between a body's sounds" ).min( 0 ),
				LIMEN_PROPERTY( scrapeMinimum, "scrape.minimum", "min scrape speed, m/s" ).min( 0 ),
				LIMEN_PROPERTY( scrapeRough, "scrape.rough", "rough scrape speed, m/s" ).min( 0 ),
				LIMEN_PROPERTY( scrapeLoudest, "scrape.loudest", "loudest scrape speed, m/s" ).min( 0 ),
			} );
			return table;
		}
	} settings;
	static limen::init::Registration settingsBlock( []{ limen::settings::add( "engine.audio.collisions", ::settings ); } );

	// per body: its instance root and material, -1 none, found once; its last impact time; its scrape
	struct Held {
		limen::Object* root = NULL;
		int32_t material = -1;
		double impacted = -1.0;
		bool scraping = false, slid = false;
	};
	struct State {
		const limen::physics::World* world = NULL;
		uint32_t revision = ~0u;
		limen::stl::unordered_map<const pod::PhysicsBody*, Held> held;
	};

	limen::Object* parentOf( limen::Object& object ) { return object.hasParent() ? &object.getParent().as<limen::Object>() : NULL; }

	// the first draw's material of a graph's mesh, -1 for none
	int32_t materialOfMesh( limen::Object& root, int32_t mesh ) {
		const auto& meshes = limen::graph::modelOf( root ).meshes;
		if ( mesh < 0 || (size_t) mesh >= meshes.size() ) return -1;
		const auto& held = limen::graph::ofHolder<limen::graph::Resources>( root ).primitives.map;
		auto found = held.find( meshes[mesh] );
		if ( found == held.end() || found->second.empty() ) return -1;
		return (int32_t) found->second.front().instance.materialID;
	}
	// a non-mesh body's instance and material: its node's mesh's, else its model's first, as for a ragdoll limb; none if it is no node, like a player under a map
	Held heldOf( const pod::PhysicsBody& body ) {
		Held held;
		if ( !body.object ) return held;
		for ( limen::Object* at = body.object; at; at = ::parentOf( *at ) ) {
			if ( !at->hasComponent<limen::graph::Instance>() ) continue;
			const int32_t index = limen::graph::nodeIn( *at, *body.object );
			const auto& model = limen::graph::modelOf( *at );
			const pod::Node* node = index >= 0 ? &model.nodes[index] : NULL;
			if ( !node && at != body.object ) return held;
			held.root = at;
			held.material = node ? ::materialOfMesh( *at, node->mesh ) : -1;
			for ( size_t m = 0; held.material < 0 && m < model.meshes.size(); ++m ) held.material = ::materialOfMesh( *at, (int32_t) m );
			return held;
		}
		return held;
	}
	// a mesh's triangle's material, -1 for none
	int32_t materialOfFeature( const pod::PhysicsBody& body, uint32_t feature, limen::Object& root ) {
		if ( body.collider.type != pod::ShapeType::MESH || !body.collider.mesh.mesh ) return -1;
		return limen::graph::materialOf( limen::graph::ofHolder<limen::graph::Resources>( root ), *body.collider.mesh.mesh, feature );
	}

	// plays on the body's entity; `unique` keeps one per key, a scrape loops if its wave loops; null if the file is missing
	limen::audio::Source* play( limen::Object& object, const limen::sound::Wave& sound, float loudness, const char* key, bool unique ) {
		if ( sound.filename.empty() ) return NULL;
		limen::stl::string filename = sound.filename;
		if ( !limen::asset::has( filename ) ) {
			auto payload = limen::asset::resolveToPayload( filename, "" );
			payload.type = limen::asset::Type::AUDIO;
			payload.audio.streamed = 0;
			filename = limen::asset::load( payload );
			if ( filename.empty() ) return NULL;
		}
		auto* clip = &limen::asset::get<limen::audio::Clip>( filename );
		auto& emitter = object.getComponent<limen::AudioEmitter>();
		auto& source = emitter.emit( key ? limen::stl::string( key ) : filename, clip, unique );
		limen::audio::spatial( source, true );
		limen::audio::loop( source, unique && clip->info.loop.has );
		limen::audio::pitch( source, sound.pitch );
		limen::audio::level( source, "sfx", sound.volume * loudness );
		if ( !source.alSource.playing() ) {
			limen::audio::play( source );
			LIMEN_MSG_DEBUG_IN( Audio, "{}: {} at {}{}", object.name(), filename, loudness, source.settings.loop ? " (looped)" : "" );
		}
		object.wake(); // limen::ObjectBehavior moves its emitter with it
		return &source;
	}
	void stopScrape( limen::Object& object ) {
		if ( !object.hasComponent<limen::AudioEmitter>() ) return;
		auto& emitter = object.getComponent<limen::AudioEmitter>();
		if ( !emitter.has( "scrape" ) ) return;
		auto& source = emitter.get( "scrape" );
		limen::audio::loop( source, false ); // a stopped source that still loops is kept
		limen::audio::stop( source );
		object.wake();
		LIMEN_MSG_DEBUG_IN( Audio, "{}: its scrape stops", object.name() );
	}
}

int32_t limen::graph::materialAt( const pod::PhysicsBody& body, uint32_t feature ) {
	const auto held = ::heldOf( body );
	if ( !held.root ) return -1;
	const int32_t material = ::materialOfFeature( body, feature, *held.root );
	return material >= 0 ? material : held.material;
}
void limen::graph::soundCollisions( limen::physics::World& world ) {
	const auto& settings = ::settings;
	static State state;
	if ( state.world != &world || state.revision != world.bodiesRevision ) {
		// bodies changed: found again, keeping the scrapes of those still here; a removed body's scrape was removed with its entity
		limen::stl::unordered_map<const pod::PhysicsBody*, Held> scraping;
		if ( state.world == &world ) for ( auto& [ body, held ] : state.held ) {
			if ( !held.scraping || std::find( world.bodies.begin(), world.bodies.end(), body ) == world.bodies.end() ) continue;
			auto& again = scraping[body] = ::heldOf( *body );
			again.scraping = true;
		}
		state.held.swap( scraping );
		state.world = &world;
		state.revision = world.bodiesRevision;
	}
	const auto& events = limen::physics::getCollisionEvents( world );
	const double now = limen::physics::time::current;
	auto heldOf = [&]( const pod::PhysicsBody* body ) -> Held& {
		auto found = state.held.find( body );
		if ( found != state.held.end() ) return found->second;
		return state.held[body] = ::heldOf( *body );
	};
	for ( auto& [ body, held ] : state.held ) held.slid = false;

	for ( const auto& event : events ) {
		if ( event.state == pod::CollisionState::EXIT || !event.a || !event.b ) continue;
		if ( !event.a->activity.awake && !event.b->activity.awake ) continue; // a resting pair touched before
		const pod::PhysicsBody* bodies[2] = { event.a, event.b };
		const uint32_t features[2] = { event.featureA, event.featureB };
		// how fast they slide along each other where they press on each other
		float sliding = 0.0f;
		if ( event.state == pod::CollisionState::SUSTAIN && event.impulse > 0.0f ) {
			auto at = [&]( const pod::PhysicsBody& b ) { return b.velocity + limen::vector::cross( b.angularVelocity, event.point - b.sim.position ); };
			const pod::Vector3f relative = at( *event.a ) - at( *event.b );
			const pod::Vector3f along = relative - event.normal * limen::vector::dot( relative, event.normal );
			sliding = limen::vector::norm( along );
		}
		const bool impact = event.approach >= settings.impactMinimum, scrape = sliding >= settings.scrapeMinimum;
		if ( !impact && !scrape ) continue;
		for ( int k = 0; k < 2; ++k ) {
			const pod::PhysicsBody& body = *bodies[k];
			// only a moving dynamic body sounds: a prop sounds its hit on the map; characters sound their own steps
			if ( !body.object || !body.activity.awake || body.inverseMass <= 0.0f || body.activity.kinematic || ( body.collider.category & pod::Collider::CATEGORY_CHARACTER ) ) continue;
			auto& held = heldOf( &body );
			if ( !held.root ) continue;
			int32_t material = ::materialOfFeature( body, features[k], *held.root );
			if ( material < 0 ) material = held.material;
			if ( material < 0 ) continue;
			auto& object = *body.object;
			if ( impact && now - held.impacted >= settings.impactEvery ) {
				held.impacted = now;
				const float loudness = std::min( 1.0f, ( event.approach * event.approach ) / ( settings.impactLoudest * settings.impactLoudest ) );
				::play( object, limen::sound::waveOf( material, event.approach >= settings.impactHard ? "impacthard" : "impactsoft" ), loudness, NULL, false );
			}
			if ( scrape ) {
				const float loudness = std::min( 1.0f, sliding / settings.scrapeLoudest );
				held.slid = true;
				if ( held.scraping && object.hasComponent<limen::AudioEmitter>() && object.getComponent<limen::AudioEmitter>().has( "scrape" ) ) {
					auto& source = object.getComponent<limen::AudioEmitter>().get( "scrape" );
					if ( source.alSource.playing() ) { limen::audio::level( source, "sfx", loudness ); continue; }
				}
				held.scraping = ::play( object, limen::sound::waveOf( material, sliding >= settings.scrapeRough ? "scraperough" : "scrapesmooth" ), loudness, "scrape", true ) != NULL;
			}
		}
	}
	// what slides no more is quiet
	for ( auto& [ body, held ] : state.held ) {
		if ( !held.scraping || held.slid ) continue;
		held.scraping = false;
		if ( body->object ) ::stopScrape( *body->object );
	}
}
