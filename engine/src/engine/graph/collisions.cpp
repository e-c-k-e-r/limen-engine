#include <uf/engine/graph/graph.h>
#include <uf/engine/settings/settings.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/object/object.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/ext.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/mesh/mesh.h>

// what bodies of graphs sound like as they hit and slide along what they touch (graph.h)
namespace {
	// engine.audio.collisions (a block of uf::settings): how fast (m/s) a body meets what it hits for a sound (`minimum`), for its hard one, for its loudest, and how
	// often one body sounds at most (s); how fast it slides along it for a scrape, for its rough one, for its loudest
	struct Settings {
		float impactMinimum = 1.0f, impactHard = 4.0f, impactLoudest = 8.0f, impactEvery = 0.1f;
		float scrapeMinimum = 0.5f, scrapeRough = 3.0f, scrapeLoudest = 5.0f;
		static const uf::property::Table& properties() {
			using Self = Settings;
			static const auto table = uf::property::table<Self>( "collisions", {
				UF_PROPERTY( impactMinimum, "impact.minimum", "min impact speed for a sound, m/s" ).min( 0 ),
				UF_PROPERTY( impactHard, "impact.hard", "hard sound speed, m/s" ).min( 0 ),
				UF_PROPERTY( impactLoudest, "impact.loudest", "loudest impact speed, m/s" ).min( 0 ),
				UF_PROPERTY( impactEvery, "impact.every", "min seconds between a body's sounds" ).min( 0 ),
				UF_PROPERTY( scrapeMinimum, "scrape.minimum", "min scrape speed, m/s" ).min( 0 ),
				UF_PROPERTY( scrapeRough, "scrape.rough", "rough scrape speed, m/s" ).min( 0 ),
				UF_PROPERTY( scrapeLoudest, "scrape.loudest", "loudest scrape speed, m/s" ).min( 0 ),
			} );
			return table;
		}
	} settings;
	static uf::StaticInitialization settingsBlock( []{ uf::settings::add( "engine.audio.collisions", ::settings ); } );

	// a body's: the graph and material it sounds as (found once: -1 none), when it last sounded an impact, the scrape it plays
	struct Held {
		pod::Graph* graph = NULL;
		int32_t material = -1;
		double impacted = -1.0;
		bool scraping = false, slid = false;
	};
	struct State {
		const pod::World* world = NULL;
		uint32_t revision = ~0u;
		uf::stl::unordered_map<const pod::PhysicsBody*, Held> held;
	};

	uf::Object* parentOf( uf::Object& object ) { return object.hasParent() ? &object.getParent().as<uf::Object>() : NULL; }

	// the first draw's material of a graph's mesh, -1 for none
	int32_t materialOfMesh( pod::Graph& graph, int32_t mesh ) {
		if ( mesh < 0 || (size_t) mesh >= graph.primitives.size() ) return -1;
		auto& storage = uf::graph::getStorage( graph );
		auto found = storage.primitives.map.find( graph.primitives[mesh] );
		if ( found == storage.primitives.map.end() || found->second.empty() ) return -1;
		return (int32_t) found->second.front().instance.materialID;
	}
	// what a body is of when it is not a mesh: the node of a graph it is (its mesh's material; a node without one, a ragdoll's limb, its graph's first), or a
	// graph's own entity (its model's); none when it is neither (a player under a map's node)
	Held heldOf( const pod::PhysicsBody& body ) {
		Held held;
		if ( !body.object ) return held;
		for ( uf::Object* at = body.object; at; at = ::parentOf( *at ) ) {
			if ( !at->hasComponent<pod::Graph>() ) continue;
			auto& graph = at->getComponent<pod::Graph>();
			const pod::Node* node = NULL;
			for ( const auto& n : graph.nodes ) if ( n.entity == body.object ) { node = &n; break; }
			if ( !node && at != body.object ) return held;
			held.graph = &graph;
			held.material = node ? ::materialOfMesh( graph, node->mesh ) : -1;
			for ( size_t m = 0; held.material < 0 && m < graph.primitives.size(); ++m ) held.material = ::materialOfMesh( graph, (int32_t) m );
			return held;
		}
		return held;
	}
	// a mesh's triangle's material (its draw's), -1 for none
	int32_t materialOfFeature( const pod::PhysicsBody& body, uint32_t feature, pod::Graph& graph ) {
		if ( body.collider.type != pod::ShapeType::MESH || feature == (uint32_t) -1 || !body.collider.mesh.mesh ) return -1;
		const auto& mesh = *body.collider.mesh.mesh;
		const auto [ viewID, triID ] = pod::BVH::unpackID( feature );
		if ( viewID >= mesh.buffer_views.size() || mesh.buffer_views[viewID].indirectIndex < 0 ) return -1;
		const auto& command = uf::mesh::fetchDrawCommand( mesh, mesh.buffer_views[viewID] );
		return (int32_t) uf::graph::getInstance( graph, command.instanceID ).materialID;
	}

	// a sound of the body's entity, at it: one at a time under `key` when it is `unique` (a scrape: looped when its wave says it loops), none when its file is not there
	pod::AudioSource* play( uf::Object& object, const uf::graph::Sound& sound, float loudness, const char* key, bool unique ) {
		if ( sound.filename.empty() ) return NULL;
		uf::stl::string filename = sound.filename;
		if ( !uf::asset::has( filename ) ) {
			auto payload = uf::asset::resolveToPayload( filename, "" );
			payload.type = uf::asset::Type::AUDIO;
			payload.metadata["streamed"] = false;
			filename = uf::asset::load( payload );
			if ( filename.empty() ) return NULL;
		}
		auto* clip = &uf::asset::get<pod::AudioClip>( filename );
		auto& emitter = object.getComponent<uf::AudioEmitter>();
		auto& source = emitter.emit( key ? uf::stl::string( key ) : filename, clip, unique );
		uf::audio::spatial( source, true );
		uf::audio::loop( source, unique && clip->info.loop.has );
		uf::audio::pitch( source, sound.pitch );
		uf::audio::gain( source, sound.volume * loudness );
		if ( !source.alSource.playing() ) {
			uf::audio::play( source );
			UF_MSG_DEBUG_IN( Audio, "{}: {} at {}{}", object.getName(), filename, loudness, source.settings.loop ? " (looped)" : "" );
		}
		object.wake(); // (its emitter follows it, see uf::ObjectBehavior)
		return &source;
	}
	void stopScrape( uf::Object& object ) {
		if ( !object.hasComponent<uf::AudioEmitter>() ) return;
		auto& emitter = object.getComponent<uf::AudioEmitter>();
		if ( !emitter.has( "scrape" ) ) return;
		auto& source = emitter.get( "scrape" );
		uf::audio::loop( source, false ); // (a stopped looping source is kept)
		uf::audio::stop( source );
		object.wake();
		UF_MSG_DEBUG_IN( Audio, "{}: its scrape stops", object.getName() );
	}
}

void uf::graph::soundCollisions( pod::World& world ) {
	const auto& settings = ::settings;
	static State state;
	if ( state.world != &world || state.revision != world.bodiesRevision ) {
		// bodies came or went: what was found of them is found again (a scrape of one that is gone went with its entity)
		uf::stl::unordered_map<const pod::PhysicsBody*, Held> kept;
		if ( state.world == &world ) for ( auto& [ body, held ] : state.held ) {
			if ( !held.scraping || std::find( world.bodies.begin(), world.bodies.end(), body ) == world.bodies.end() ) continue;
			auto& again = kept[body] = ::heldOf( *body );
			again.scraping = true;
		}
		state.held.swap( kept );
		state.world = &world;
		state.revision = world.bodiesRevision;
	}
	const auto& events = uf::physics::getCollisionEvents( world );
	const double now = uf::physics::time::current;
	auto heldOf = [&]( const pod::PhysicsBody* body ) -> Held& {
		auto found = state.held.find( body );
		if ( found != state.held.end() ) return found->second;
		return state.held[body] = ::heldOf( *body );
	};
	for ( auto& [ body, held ] : state.held ) held.slid = false;

	for ( const auto& event : events ) {
		if ( event.state == pod::CollisionState::EXIT || !event.a || !event.b ) continue;
		if ( !event.a->activity.awake && !event.b->activity.awake ) continue; // (a pair at rest, carried: what it touched it touched before)
		const pod::PhysicsBody* bodies[2] = { event.a, event.b };
		const uint32_t features[2] = { event.featureA, event.featureB };
		// how fast they slide along each other where they press on each other
		float sliding = 0.0f;
		if ( event.state == pod::CollisionState::SUSTAIN && event.impulse > 0.0f ) {
			auto at = [&]( const pod::PhysicsBody& b ) { return b.velocity + uf::vector::cross( b.angularVelocity, event.point - b.sim.position ); };
			const pod::Vector3f relative = at( *event.a ) - at( *event.b );
			const pod::Vector3f along = relative - event.normal * uf::vector::dot( relative, event.normal );
			sliding = uf::vector::norm( along );
		}
		const bool impact = event.approach >= settings.impactMinimum, scrape = sliding >= settings.scrapeMinimum;
		if ( !impact && !scrape ) continue;
		for ( int k = 0; k < 2; ++k ) {
			const pod::PhysicsBody& body = *bodies[k];
			// what moves sounds as itself (what is static or carried does not: the map a prop hits is the prop's to sound; a character's steps are its own)
			if ( !body.object || !body.activity.awake || body.inverseMass <= 0.0f || body.activity.kinematic || ( body.collider.category & pod::Collider::CATEGORY_CHARACTER ) ) continue;
			auto& held = heldOf( &body );
			if ( !held.graph ) continue;
			int32_t material = ::materialOfFeature( body, features[k], *held.graph );
			if ( material < 0 ) material = held.material;
			if ( material < 0 ) continue;
			auto& object = *body.object;
			if ( impact && now - held.impacted >= settings.impactEvery ) {
				held.impacted = now;
				const float loudness = std::min( 1.0f, ( event.approach * event.approach ) / ( settings.impactLoudest * settings.impactLoudest ) );
				::play( object, uf::graph::soundOf( *held.graph, material, event.approach >= settings.impactHard ? "impacthard" : "impactsoft" ), loudness, NULL, false );
			}
			if ( scrape ) {
				const float loudness = std::min( 1.0f, sliding / settings.scrapeLoudest );
				held.slid = true;
				if ( held.scraping && object.hasComponent<uf::AudioEmitter>() && object.getComponent<uf::AudioEmitter>().has( "scrape" ) ) {
					auto& source = object.getComponent<uf::AudioEmitter>().get( "scrape" );
					if ( source.alSource.playing() ) { uf::audio::gain( source, loudness ); continue; }
				}
				held.scraping = ::play( object, uf::graph::soundOf( *held.graph, material, sliding >= settings.scrapeRough ? "scraperough" : "scrapesmooth" ), loudness, "scrape", true ) != NULL;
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
