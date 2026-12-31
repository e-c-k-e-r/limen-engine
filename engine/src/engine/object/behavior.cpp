#include <limen/engine/asset/asset.h>
#include <limen/engine/description/description.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/time/time.h>
#include <limen/utils/audio/audio.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/camera/camera.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/object/behaviors/graph.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>
#include <limen/engine/io/io.h>

namespace {
	void upgrade( ext::json::Value& );
	const limen::property::Table& bodyTable();
	void applyChanges( limen::Object&, uint32_t changes );
}

LIMEN_BEHAVIOR_ENTITY_CPP_BEGIN(limen::Object)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::ObjectBehavior, ticks = true, renders = false, thread = "") // segfaults @  engine/src/ext/lua/lua.cpp:298 `auto result = state.safe_script_file( s.file, s.env, sol::script_pass_on_error );`
#define this (&self)
void limen::ObjectBehavior::initialize( limen::Object& self ) {
	if ( !this->isValid() ) this->setUid();

	auto& scene = limen::scene::current();
//	auto& assetLoader = scene.getComponent<limen::asset>();
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	auto& transform = this->getComponent<pod::Transform<>>();
	limen::description::load( self, metadata );

	// its description's assets and children to load, its prefabs' too
	{
		size_t assets = 0;
		if ( const auto* origin = limen::description::originOf( self ); origin && origin->description ) for ( const auto* link : origin->description->chain() ) assets += link->assets.size() + link->children.size();
		
		if ( metadata.system.load.ignore ) assets = 0;

		metadata.system.load.progress = 0;
		metadata.system.load.total = assets;

		if ( assets == 0 )  {
			auto& parent = this->getParent().as<limen::Object>();

			pod::payloads::assetLoad payload;
			payload.object = this->resolvable<>();
			parent.lazyCallHook("asset:Parsed.%UID%", payload);
		}
	}

	this->addHook( "object:TransformReferenceController.%UID%", [&](pod::payloads::transformReference& reference){
		auto& transform = this->getComponent<pod::Transform<>>();
		auto& controller = scene.getPlayer();
		if ( reference.target == "camera" ) {
			auto& camera = controller.getComponent<pod::Camera>();
			transform.reference = &camera.transform;
		} else {
			transform.reference = &controller.getComponent<pod::Transform<>>();
		}
	});
	this->addHook( "asset:QueueLoad.%UID%", [&](pod::payloads::assetLoad& payload){
		auto callback = this->formatHookName("asset:FinishedLoad.%UID%");
		payload.object = this->resolvable<>();
		// read again as it is queued: a scene's own map's payload is made before the scene has read its settings
		if ( payload.type == limen::asset::Type::GRAPH ) limen::property::get( limen::scene::current(), "light.lightmaps", payload.sceneLightmaps );
		if ( payload.async ) {
			limen::asset::load( callback, payload );
		} else {
			if ( limen::asset::load( payload ) != "" ) this->queueHook( callback, payload );
			else this->queueHook( "asset:Parsed.%UID%", payload ); // (none: counted, so its load ends)
		}
	});
	// one that did not load: counted as its others are, nothing made of it
	this->addHook( "asset:Failed.%UID%", [&](pod::payloads::assetLoad& payload){ this->queueHook( "asset:Parsed.%UID%", payload ); } );
	this->addHook( "asset:FinishedLoad.%UID%", [&](pod::payloads::assetLoad& payload){
		this->queueHook("asset:Load.%UID%", payload);
		this->queueHook("asset:Parsed.%UID%", payload);
	});	
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !limen::asset::isExpected( payload, limen::asset::Type::JSON ) ) return;

		auto& child = this->loadChild( payload.filename, false );
		if ( payload.fromFile ) child.getComponent<limen::description::Origin>().fromFile = true; // before it starts: its io id depends on it
		if ( payload.initialize ) child.initialize();
	});
	this->addHook( "asset:Parsed.%UID%", [&](pod::payloads::assetLoad& payload){	
		int portion = 1;
		auto& total = metadata.system.load.total;
		metadata.system.load.progress += portion;
		if ( metadata.system.load.progress == metadata.system.load.total ) {
			auto& parent = this->getParent().as<limen::Object>();
			payload.object = this->resolvable<>();
			parent.lazyCallHook("asset:Parsed.%UID%", payload);
		}
	});

	if ( !metadata.transform.trackParent ) metadata.transform.initial = transform;
#if LIMEN_ENV_DREAMCAST
	metadata.system.hotReload.enabled = false;
#endif
	metadata.deserialized = true;
	self.wake();

	limen::ObjectBehavior::media( self );

	// a sizeless box on an entity loading its own model waits for GraphBehavior to fit it
	if ( !limen::ObjectBehavior::fitsItsModel( self ) ) limen::ObjectBehavior::body( self );

	// its name, links and id in its scene's io
	limen::io::attach( self );
}
// the world-space volumes the entity is: buoyant water or a ladder, see pod::Medium
void limen::ObjectBehavior::media( limen::Object& self ) {
	for ( const auto& entry : this->getComponent<limen::ObjectBehavior::State>().medium ) {
		pod::Medium medium;
		medium.kind = entry.kind;
		medium.min = entry.min;
		medium.max = entry.max;
		medium.surface = limen::property::isUnset( entry.surface ) ? entry.max.y : entry.surface;
		medium.density = entry.density;
		medium.drag = entry.drag;
		medium.angularDrag = entry.angularDrag;
		medium.flow = entry.flow;
		medium.fog = entry.fog;
		medium.fogEnd = entry.fogEnd;
		medium.normal = entry.normal;
		for ( const auto& at : entry.dismounts ) if ( medium.dismountCount < pod::Medium::DISMOUNTS ) medium.dismounts[medium.dismountCount++] = at;
		limen::physics::addMedium( *this, medium );
	}
}
// rebuilds its body from the current `physics`: shapes through body(); a graph node's mesh or hull through its graph, which reads physicsOf,
// its node keeping the mesh meanwhile
void limen::ObjectBehavior::rebody( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	limen::Object* root = NULL;
	auto* node = limen::graph::nodeOf( self, &root );
	if ( metadata.physics.type == NONE ) {
		limen::physics::destroy( self );
		return;
	}
	if ( limen::ObjectBehavior::ofItsMesh( metadata.physics ) ) {
		// of its own model's: its shapeless body, then its shape (limen::graph::meshBody)
		if ( limen::graph::instanceOf( self ) ) {
			limen::physics::destroy( self );
			this->deleteComponent<pod::PhysicsBody>();
			limen::ObjectBehavior::body( self );
			if ( const auto mesh = limen::graph::bodyMeshOf( limen::graph::modelOf( self ) ); !mesh.empty() ) limen::graph::meshBody( self, self, mesh );
			return;
		}
		if ( !node || !root || node->mesh < 0 ) return;
		limen::physics::destroy( self );
		this->deleteComponent<pod::PhysicsBody>(); // the graph builds one where there is none
		limen::graph::reload( *root, *node );
		return;
	}
	limen::physics::destroy( self );
	limen::ObjectBehavior::body( self );
}
// its body from its metadata's `physics`
void limen::ObjectBehavior::body( limen::Object& self ) {
	const auto& physics = this->getComponent<limen::ObjectBehavior::State>().physics;
	if ( physics.type == NONE ) return;
	const auto valueOr = []( const pod::Vector3f& v, const pod::Vector3f& otherwise ) { return limen::vector::isValid( v ) ? v : otherwise; };

	auto& body = this->getComponent<pod::PhysicsBody>();
	if ( !body.world ) limen::physics::create( *this, physics.mass, physics.offset );
	switch ( physics.type ) {
		case OBB: {
			// recentred: about its origin, ignoring its centre
			const pod::Vector3f center = physics.recenter ? pod::Vector3f{} : valueOr( physics.center, pod::Vector3f{} );
			const pod::Vector3f extent = valueOr( physics.extent, pod::Vector3f{ 0.5f, 0.5f, 0.5f } );
		#if OBB_EXTENT_CENTER
			limen::physics::initialize( body, pod::OBB{ .extent = extent, .center = center } );
		#else
			limen::physics::initialize( body, pod::OBB{ .center = center, .extent = extent } );
		#endif
		} break;
		case AABB: {
			pod::Vector3f min = valueOr( physics.min, pod::Vector3f{ -0.5f, -0.5f, -0.5f } );
			pod::Vector3f max = valueOr( physics.max, pod::Vector3f{ 0.5f, 0.5f, 0.5f } );
			if ( physics.recenter ) {
				const pod::Vector3f extents = ( max - min ) * 0.5f;
				min = -extents;
				max = extents;
			}
			limen::physics::initialize( body, pod::AABB{ .min = min, .max = max } );
		} break;
		case PLANE: limen::physics::initialize( body, pod::Plane{ physics.direction, physics.distance } ); break;
		case SPHERE: limen::physics::initialize( body, pod::Sphere{ physics.radius } ); break;
		case CAPSULE: {
			auto up = physics.up;
			if ( physics.height > 0.0f ) up *= physics.height * 0.5f;
			limen::physics::initialize( body, pod::Capsule{ physics.radius, up } );
		} break;
		default: break; // a mesh or hull: built by its graph from its drawn mesh or collision model, limen::graph::reload
	}

	if ( !physics.category.empty() ) limen::physics::setColliderCategory( body, physics.category );
	if ( !physics.mask.empty() ) limen::physics::setColliderMask( body, physics.mask );
	body.velocity = physics.velocity;
	body.angularVelocity = physics.angularVelocity;
	limen::ObjectBehavior::configure( body, physics );
	body.linearFactor = physics.linearFactor;
	body.angularFactor = physics.angularFactor;
	body.activity.allowSleep = physics.allowSleep;
}
// gravity, material, damping and rotation; the graph applies it to mesh bodies too
void limen::ObjectBehavior::configure( pod::PhysicsBody& body, const limen::ObjectBehavior::State::Physics& physics ) {
	if ( limen::vector::isValid( physics.gravity ) ) limen::physics::setGravity( body, physics.gravity );
	auto& material = body.material;
	material.staticFriction = physics.friction;
	material.dynamicFriction = physics.dynamicFriction;
	material.rollingFriction = physics.rollingFriction;
	material.spinningFriction = physics.spinningFriction;
	material.restitution = physics.restitution;
	material.frictionCombine = (pod::CombineMode) physics.frictionCombine;
	material.restitutionCombine = (pod::CombineMode) physics.restitutionCombine;
	for ( auto* each = &body; each; each = each->next ) { each->seeThrough = physics.seeThrough; each->steady = physics.steady; }
	body.limits = physics.limits;
	body.linearDamping = physics.linearDamping;
	body.angularDamping = physics.angularDamping;
	if ( !physics.inertia ) body.inverseInertiaTensor = { 0.0f, 0.0f, 0.0f };
	if ( physics.asleep ) limen::physics::sleep( body );
	if ( physics.still ) limen::physics::freeze( body, true );
	if ( !physics.collides ) for ( auto* each = &body; each; each = each->next ) { limen::physics::setColliderCategory( *each, pod::Collider::CATEGORY_NONE ); limen::physics::setColliderMask( *each, pod::Collider::CATEGORY_NONE ); }
}
// its physics description, read as its first load would when it has not loaded yet
const limen::ObjectBehavior::State::Physics& limen::ObjectBehavior::physicsOf( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	if ( !metadata.deserialized ) limen::description::load( self, ::bodyTable(), &metadata );
	return metadata.physics;
}
// a sizeless OBB or AABB without a body, on an entity loading its own model: fitted to the model once loaded
bool limen::ObjectBehavior::fitsItsModel( limen::Object& self ) {
	const auto& physics = this->getComponent<limen::ObjectBehavior::State>().physics;
	if ( physics.type != OBB && physics.type != AABB ) return false;
	if ( limen::vector::isValid( physics.extent ) || limen::vector::isValid( physics.center ) || limen::vector::isValid( physics.min ) || limen::vector::isValid( physics.max ) ) return false;
	if ( this->hasComponent<pod::PhysicsBody>() && this->getComponent<pod::PhysicsBody>().world ) return false;
	pod::Behavior graph; graph.type = TYPE(limen::GraphBehavior::State);
	return this->hasBehavior( graph );
}
void limen::ObjectBehavior::destroy( limen::Object& self ) {
	// its hooks are already gone: Behaviors::destroy
	limen::io::detach( self );
	if ( this->hasComponent<limen::audio::Source>() ) {
		auto& audio = this->getComponent<limen::audio::Source>();
		limen::audio::destroy( audio );
	//	this->deleteComponent<limen::audio::Source>();
	}
	// the world mustn't point at a body about to be freed (no-op if queueDeletion() already did)
	limen::physics::destroy( self );
	limen::physics::removeMedia( self ); // nor at its volumes
	if ( this->hasComponent<limen::AudioEmitter>() ) {
		auto& audio = this->getComponent<limen::AudioEmitter>();
		audio.cleanup(true);
	//	this->deleteComponent<limen::AudioEmitter>();
	}
	limen::drawable::remove( self ); // the renderer frees its graphic once in-flight frames finish
	if ( auto* instance = limen::graph::instanceOf( self ) ) { limen::animator::unlist( self ); limen::graph::release( *instance ); }
	// a staged instance that never entered is freed with its queued load: limen::graph::Staged
	if ( this->hasComponent<pod::Atlas>() ) {
		auto& atlas = this->getComponent<pod::Atlas>();
		limen::atlas::clear( atlas );
	//	this->deleteComponent<pod::Atlas>();
	}

	// children still attached, since it was freed rather than removed, are queued for deletion like any entity and freed a frame later
	auto children = this->getChildren();
	for ( limen::Entity* kv : children ) kv->queueDeletion();
	if ( this->hasParent() ) this->getParent().removeChild(*this);
}
void limen::ObjectBehavior::tick( limen::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<limen::ObjectBehavior::State>();
	// components to look after, asked when the set changes, not every frame
	if ( metadata.components.revision != this->componentRevision() ) {
		metadata.components.audioSource = this->hasComponent<limen::audio::Source>();
		metadata.components.audioEmitter = this->hasComponent<limen::AudioEmitter>();
		metadata.components.instance = this->hasComponent<limen::graph::Instance>();
		metadata.components.revision = this->componentRevision();
	}
	// flattened transform walks the parents, so only compute it for the few entities that make sound
	const bool hasSource = metadata.components.audioSource;
	const bool hasEmitter = metadata.components.audioEmitter;
	if ( hasSource || hasEmitter ) {
		auto flattened = limen::transform::flatten( this->getComponent<pod::Transform<>>() );
		if ( hasSource ) {
			auto& source = this->getComponent<limen::audio::Source>();
			limen::audio::update( source, flattened.position, flattened.orientation );
		}
		if ( hasEmitter ) {
			auto& audio = this->getComponent<limen::AudioEmitter>();
			audio.update( flattened.position, flattened.orientation );
			audio.cleanup();
		}
	}
	// its instance's streaming reload; animation is the scene's, limen::animator::tick
	bool instanceBusy = false;
	if ( metadata.components.instance ) {
		limen::graph::update( self );
		instanceBusy = limen::graph::streamsOf( self ).enabled;
	}

	// listen for metadata file changes, an entity with a file of its own
	const bool hotReload = metadata.system.hotReload.enabled && !metadata.system.filename.empty();
#if !LIMEN_ENV_DREAMCAST
	if ( hotReload && metadata.system.hotReload.nextCheck <= limen::physics::time::current ) {
		metadata.system.hotReload.nextCheck = limen::physics::time::current + 0.5 + 0.01 * (double) ( this->uid() & 15 );
		size_t mtime = limen::io::mtime( metadata.system.filename );
		if ( metadata.system.hotReload.mtime < mtime ) {
			metadata.system.hotReload.mtime = mtime;
			this->reload();
		}
	}
#endif

	// out of the world (its body past its limits: Source's IsInWorld), told once until it is back
	if ( this->hasComponent<pod::PhysicsBody>() ) {
		const bool outside = this->getComponent<pod::PhysicsBody>().activity.outside;
		if ( outside && !metadata.outside ) limen::io::fire( self, "OnOutOfWorld", {}, this->uid() );
		metadata.outside = outside;
	}

	if ( metadata.transform.trackParent && this->hasParent() ) {
		auto& parent = this->getParent();
		auto& transform = this->getComponent<pod::Transform<>>();
		auto& parentTransform = parent.getComponent<pod::Transform<>>();
		transform.position = limen::transform::flatten( parentTransform ).position + metadata.transform.initial.position;
	}

	auto& queue = metadata.hooks.queue;
	if ( !queue.empty() ) {
		decltype(metadata.hooks.queue) unprocessed;
		unprocessed.reserve( metadata.hooks.queue.size() );

		decltype(metadata.hooks.queue) executeQueue;
		executeQueue.reserve( metadata.hooks.queue.size() );

		// one queued for now is due while paused too, so an entity the editor adds loads
		const auto now = limen::physics::time::current;
		const bool still = limen::physics::time::paused;
		for ( auto& q : queue ) {
			if ( q.timeout < now || ( still && q.timeout <= now ) ) executeQueue.emplace_back(q);
			else unprocessed.emplace_back(q);
		}
		size_t queuedBefore = queue.size(); // callbacks run below and queueHook appends to this same vector
		// a hook queued by its hashed name or its own; with no payload, a notification
		for ( auto& q : executeQueue ) {
			if ( q.hash ) this->callHook( q.hash, static_cast<const pod::Hook::userdata_t&>(q.userdata) );
			else this->callHook( q.name, static_cast<const pod::Hook::userdata_t&>(q.userdata) );
		}
		for ( size_t i = MIN(queuedBefore, queue.size()); i < queue.size(); ++i ) unprocessed.emplace_back( std::move(queue[i]) ); // the move below would drop them, and a queued output is a lost button press
		queue = std::move(unprocessed);
	}

	// nothing to do until something wakes the entity, the behavior that starts a sound wakes it
	bool idle = !hasSource && !instanceBusy && !metadata.transform.trackParent;
	if ( idle && hasEmitter ) idle = this->getComponent<limen::AudioEmitter>().empty();
	double wakeAt = 0;
	if ( idle && hotReload ) wakeAt = metadata.system.hotReload.nextCheck;
	if ( idle ) for ( auto& q : queue ) wakeAt = wakeAt > 0 ? MIN( wakeAt, q.timeout ) : q.timeout;
	if ( idle && wakeAt > 0 && wakeAt <= limen::physics::time::current ) idle = false; // due already: the next tick runs it
	// idle: skipped until woken, limen::scene::registerSleeper
	if ( !idle ) this->stayAwake( limen::scene::SLEEP_OBJECT );
	else if ( wakeAt > 0 ) this->sleepUntil( limen::scene::SLEEP_OBJECT, token, wakeAt );
	else this->sleepAt( limen::scene::SLEEP_OBJECT, token );

}
void limen::ObjectBehavior::render( limen::Object& self ) {}
#undef this

const limen::property::Table& limen::ObjectBehavior::State::properties() {
	using Self = limen::ObjectBehavior::State;
	static const auto combine = { limen::property::Name{ "average", 0 }, limen::property::Name{ "min", 1 }, limen::property::Name{ "multiply", 2 }, limen::property::Name{ "max", 3 } };
	static const auto table = limen::property::table<Self>( "object", {
		LIMEN_PROPERTY( physics.type, "physics.type", "body shape; none = no body" ).named( { { "none", NONE }, { "obb", OBB }, { "bounding box", OBB }, { "box", OBB }, { "aabb", AABB },
			{ "plane", PLANE }, { "sphere", SPHERE }, { "capsule", CAPSULE }, { "mesh", MESH }, { "hull", HULL } } ).effects( BODY ),
		LIMEN_PROPERTY( physics.mass, "physics.mass", "mass, kg; 0 = static" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.modelMass, "physics.model mass", "model's own mass, if it has one" ),
		LIMEN_PROPERTY( physics.recenter, "physics.recenter", "box about its origin, ignoring centre" ).effects( BODY ),
		LIMEN_PROPERTY( physics.offset, "physics.offset", "body offset" ).effects( BODY ),
		LIMEN_PROPERTY( physics.center, "physics.center", "OBB centre; unset = model's" ).effects( BODY ).derive(),
		LIMEN_PROPERTY( physics.extent, "physics.extent", "OBB half size; unset = model's" ).effects( BODY ).derive(),
		LIMEN_PROPERTY( physics.min, "physics.min", "AABB min corner; unset = model's" ).effects( BODY ).derive(),
		LIMEN_PROPERTY( physics.max, "physics.max", "AABB max corner; unset = model's" ).effects( BODY ).derive(),
		LIMEN_PROPERTY( physics.direction, "physics.direction", "plane normal" ).effects( BODY ),
		LIMEN_PROPERTY( physics.distance, "physics.distance", "plane distance along normal" ).effects( BODY ),
		LIMEN_PROPERTY( physics.radius, "physics.radius", "sphere or capsule radius" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.up, "physics.up", "capsule axis" ).effects( BODY ),
		LIMEN_PROPERTY( physics.height, "physics.height", "capsule length; 0 = axis length" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.gravity, "physics.gravity", "gravity; unset = world's" ).effects( BODY ),
		LIMEN_PROPERTY( physics.category, "physics.category", "collision category; unset = by mass" ).was( "physics.static" ).effects( BODY ),
		LIMEN_PROPERTY( physics.mask, "physics.mask", "collides with; unset = by mass" ).effects( BODY ),
		LIMEN_PROPERTY( physics.velocity, "physics.velocity", "initial velocity" ).effects( BODY ),
		LIMEN_PROPERTY( physics.angularVelocity, "physics.angularVelocity", "initial angular velocity" ).effects( BODY ),
		LIMEN_PROPERTY( physics.inertia, "physics.inertia", "can rotate" ).effects( BODY ),
		LIMEN_PROPERTY( physics.linearFactor, "physics.linearFactor", "movement per axis" ).effects( BODY ),
		LIMEN_PROPERTY( physics.angularFactor, "physics.angularFactor", "rotation per axis" ).effects( BODY ),
		LIMEN_PROPERTY( physics.allowSleep, "physics.allowSleep", "sleep when still" ).effects( BODY ),
		LIMEN_PROPERTY( physics.asleep, "physics.asleep", "starts asleep where it is put, until something that moves wakes it (a painting on a wall)" ).effects( BODY ),
		LIMEN_PROPERTY( physics.still, "physics.still", "held where it is with its mass until let move (EnableMotion)" ).effects( STILL ),
		LIMEN_PROPERTY( physics.collides, "physics.collides", "it meets what it meets; off: nothing (DisableCollision)" ).effects( COLLIDES ),
		LIMEN_PROPERTY( physics.seeThrough, "physics.see through", "NPCs see what is behind it (glass)" ).effects( BODY ),
		LIMEN_PROPERTY( physics.steady, "physics.steady", "what moves and meets it never pushes it (Source's NPCs)" ).effects( BODY ),
		LIMEN_PROPERTY( physics.friction, "physics.friction", "static friction (player: floor slowdown)" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.dynamicFriction, "physics.dynamicFriction", "sliding friction" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.rollingFriction, "physics.rollingFriction", "rolling friction" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.spinningFriction, "physics.spinningFriction", "spinning friction" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.restitution, "physics.restitution", "bounciness; 0 = none" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.frictionCombine, "physics.frictionCombine", "friction combine mode" ).named( combine ).effects( BODY ),
		LIMEN_PROPERTY( physics.restitutionCombine, "physics.restitutionCombine", "bounce combine mode" ).named( combine ).effects( BODY ),
		LIMEN_PROPERTY( physics.linearDamping, "physics.linearDamping", "linear damping, per second" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( physics.limits, "physics.limits", "how far from the world's origin along an axis and how fast along one before it is out of the world (OnOutOfWorld), m and m/s; 0 none" ).effects( BODY ),
		LIMEN_PROPERTY( physics.angularDamping, "physics.angularDamping", "angular damping, per second" ).min( 0 ).effects( BODY ),
		LIMEN_PROPERTY( medium, "medium", "media volumes: water or ladder" ).effects( MEDIA ),
		LIMEN_PROPERTY( holdable, "holdable", "player can carry it (light, movable)" ),
		LIMEN_PROPERTY( carried.turn, "carried.turn", "its turn to its holder's facing while carried; unset = its own as taken" ),
		LIMEN_PROPERTY( carried.upright, "carried.upright", "taken not upright, carried facing where its holder looks (Source's floor turret)" ),
		LIMEN_PROPERTY( region.persist, "region.persist", "persist when its region unloads" ),
	#if !LIMEN_ENV_DREAMCAST
		LIMEN_PROPERTY( gi.albedo, "gi.albedo", "GI colour when moving; unset = grey" ),
	#endif
		LIMEN_PROPERTY( transform.trackParent, "system.transform.track", "keep offset from parent" ).effects( WAKE ),
		LIMEN_PROPERTY( system.hotReload.enabled, "system.hot reload.enabled", "reload on file change" ).effects( WAKE ),
		LIMEN_PROPERTY( system.load.ignore, "system.load.ignore", "loader does not wait for it" ),
	} );
	return table;
}
const limen::property::Table& limen::ObjectBehavior::Medium::properties() {
	using Self = limen::ObjectBehavior::Medium;
	static const auto table = limen::property::table<Self>( "medium", {
		LIMEN_PROPERTY( kind, "kind", "water or ladder" ).named( { { "water", 1 }, { "climb", 2 }, { "ladder", 2 } } ),
		LIMEN_PROPERTY( min, "min", "box min corner, world" ),
		LIMEN_PROPERTY( max, "max", "box max corner" ),
		LIMEN_PROPERTY( surface, "surface", "water top; unset = box top" ),
		LIMEN_PROPERTY( density, "density", "water density, kg/m^3" ).min( 0 ),
		LIMEN_PROPERTY( drag, "drag", "linear drag" ).min( 0 ),
		LIMEN_PROPERTY( angularDrag, "angularDrag", "angular drag" ).min( 0 ),
		LIMEN_PROPERTY( flow, "flow", "flow velocity, m/s" ),
		LIMEN_PROPERTY( fog, "fog", "fog colour inside" ),
		LIMEN_PROPERTY( fogEnd, "fogEnd", "visibility inside, metres" ).min( 0 ),
		LIMEN_PROPERTY( normal, "normal", "ladder outward normal" ),
		LIMEN_PROPERTY( dismounts, "dismounts", "a ladder's places to step off to (feet), world; none: let go at its ends" ),
	} );
	return table;
}
namespace {
	// the `physics.*` properties alone: what a node's delta sets
	const limen::property::Table& bodyTable() {
		static const auto table = []{
			auto t = limen::ObjectBehavior::State::properties();
			t.name = "physics";
			t.properties.erase( std::remove_if( t.properties.begin(), t.properties.end(), []( const limen::property::Property& p ){ return p.path.empty() || p.path[0] != "physics"; } ), t.properties.end() );
			return t;
		}();
		return table;
	}
	// older forms: a plane's numeric offset is its distance, `static` its category, an inertia vector a bool, all zero false,
	// a single medium object a list, a track of "parent" a bool
	void upgrade( ext::json::Value& out ) {
		if ( !out.is_object() ) return;
		if ( out.contains( "physics" ) && out["physics"].is_object() ) {
			auto& physics = out["physics"];
			if ( physics.contains( "offset" ) && physics["offset"].is_number() ) {
				physics["distance"] = physics["offset"].as<float>( 0.0f );
				physics.erase( "offset" );
			}
			// static regardless of mass: its category
			if ( physics.contains( "static" ) && physics["static"].is_boolean() ) {
				if ( physics["static"].get<bool>() && !physics.contains( "category" ) ) physics["category"] = "static";
				physics.erase( "static" );
			}
			if ( physics.contains( "inertia" ) && physics["inertia"].is_array() ) {
				bool turns = false;
				for ( size_t i = 0; i < physics["inertia"].size(); ++i ) turns = turns || physics["inertia"][i].as<float>( 0.0f ) != 0.0f;
				physics["inertia"] = turns;
			}
		}
		if ( out.contains( "medium" ) && out["medium"].is_object() ) {
			ext::json::Value list;
			list.emplace_back( out["medium"] );
			out["medium"] = list;
		}
		if ( out.contains( "system" ) && out["system"].is_object() && out["system"].contains( "transform" ) && out["system"]["transform"].is_object() && out["system"]["transform"].contains( "track" ) && out["system"]["transform"]["track"].is_string() ) {
			out["system"]["transform"]["track"] = out["system"]["transform"]["track"].as<limen::stl::string>( "" ) == "parent";
		}
	}
	// rebuilds what changed: its body, its volumes, its tick
	void applyChanges( limen::Object& self, uint32_t changes ) {
		if ( changes & limen::ObjectBehavior::BODY ) limen::ObjectBehavior::rebody( self );
		if ( changes & limen::ObjectBehavior::MEDIA ) { limen::physics::removeMedia( self ); limen::ObjectBehavior::media( self ); }
		if ( changes & limen::ObjectBehavior::WAKE ) self.wake();
		// meeting nothing: its body kept with nothing to meet; again: made again as described
		if ( changes & limen::ObjectBehavior::COLLIDES ) {
			if ( self.getComponent<limen::ObjectBehavior::State>().physics.collides ) limen::ObjectBehavior::rebody( self );
			else if ( self.hasComponent<pod::PhysicsBody>() && self.getComponent<pod::PhysicsBody>().world ) {
				for ( auto* each = &self.getComponent<pod::PhysicsBody>(); each; each = each->next ) { limen::physics::setColliderCategory( *each, pod::Collider::CATEGORY_NONE ); limen::physics::setColliderMask( *each, pod::Collider::CATEGORY_NONE ); }
			}
		}
		if ( ( changes & limen::ObjectBehavior::STILL ) && self.hasComponent<pod::PhysicsBody>() && !self.frozen() ) {
			auto& body = self.getComponent<pod::PhysicsBody>();
			if ( body.world ) limen::physics::freeze( body, self.getComponent<limen::ObjectBehavior::State>().physics.still );
		}
	}
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::ObjectBehavior::State>();
		// starting to track: its offset from its parent is where it is now
		if ( metadata.transform.trackParent && &property == limen::ObjectBehavior::State::properties().find( "system.transform.track" ) ) metadata.transform.initial = self.getComponent<pod::Transform<>>();
		::applyChanges( self.as<limen::Object>(), property.changes );
	}
	static limen::init::Registration objectProperties( []{ limen::property::bind<limen::ObjectBehavior::State>( ::changed, ::upgrade ); } );
}
LIMEN_BEHAVIOR_ENTITY_CPP_END(Object)
const limen::property::Table& pod::payloads::Entity::properties() {
	using Self = pod::payloads::Entity;
	static const auto table = limen::property::table<Self>( "entity", {
		LIMEN_PROPERTY( entity, "entity", "the entity" ),
	} );
	return table;
}
const limen::property::Table& pod::payloads::transformReference::properties() {
	using Self = pod::payloads::transformReference;
	static const auto table = limen::property::table<Self>( "reference", {
		LIMEN_PROPERTY( target, "target", "what it follows: camera, the player's camera, else the player" ),
	} );
	return table;
}
// the scene skips this tick while it sleeps, limen::scene::registerSleeper
static limen::init::Registration ObjectBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::ObjectBehavior::tick, limen::scene::SLEEP_OBJECT ); } );