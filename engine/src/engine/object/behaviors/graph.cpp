#include <limen/engine/object/behaviors/graph.h>
#include <limen/engine/description/description.h>
#include <limen/engine/animation/animator.h>

#include <limen/engine/asset/asset.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/utils/string/hash.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/debug/draw.h>
#include <limen/utils/init/init.h>
#include <limen/engine/object/behavior.h>
#include <limits>
#include <mutex>


const limen::property::Table& pod::payloads::QueueAnimationPayload::properties() {
	using Self = pod::payloads::QueueAnimationPayload;
	static const auto table = limen::property::table<Self>( "animation", {
		LIMEN_PROPERTY( name, "name", "the animation" ),
		LIMEN_PROPERTY( loop, "loop", "played again as it ends" ),
		LIMEN_PROPERTY( speed, "speed", "how fast, 1 as made" ),
	} );
	return table;
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::GraphBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::GraphBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void limen::GraphBehavior::initialize( limen::Object& self ) {
	// its graph tables are its `graph.*` properties, bound below; a change rebuilds what it affects
	this->addHook( "animation:Set.%UID%", [&](pod::payloads::QueueAnimationPayload& payload){

		if ( !limen::graph::instanceOf( self ) ) return;

		if ( auto* animator = limen::animator::of( self ) ) animator->loop = payload.loop;
		limen::animator::animate( self, payload.name, payload.speed );
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !limen::asset::isExpected( payload, limen::asset::Type::GRAPH ) ) return;
		// enters what its loader staged in one step; none staged: not its load; the model's names released since: load again
		const auto staged = std::static_pointer_cast<limen::graph::Staged>( std::exchange( payload.product, {} ) );
		if ( !staged || !limen::graph::enter( self, *staged ) ) {
			if ( staged && staged->again ) this->queueHook( "asset:QueueLoad.%UID%", payload );
			return;
		}

		// a sizeless box takes the model's bounds now that it is in, and the model's mass when asked for and present
		if ( limen::ObjectBehavior::fitsItsModel( self ) ) {
			const auto bounds = limen::graph::bounds( self, limen::matrix::inverse( limen::transform::model( this->getComponent<pod::Transform<>>(), true ) ) ); // in its own space
			auto& physics = this->getComponent<limen::ObjectBehavior::State>().physics;
			if ( bounds.min.x <= bounds.max.x ) {
				physics.center = ( bounds.min + bounds.max ) * 0.5f;
				physics.extent = ( bounds.max - bounds.min ) * 0.5f;
				physics.min = bounds.min;
				physics.max = bounds.max;
			}
			if ( const auto& imported = limen::graph::modelOf( self ).imported; physics.modelMass && imported ) {
				// the import's, a Source model's header mass
				float mass = 0.0f;
				if ( limen::description::read( { imported.get() }, "physics.mass", mass ) && mass > 0.0f ) physics.mass = mass;
			}
			limen::ObjectBehavior::body( self );
		}
		// a mesh or hull body of its own model's, as a map's node has of its mesh: about the model's mass centre where it says none
		else if ( auto& physics = this->getComponent<limen::ObjectBehavior::State>().physics; limen::ObjectBehavior::ofItsMesh( physics ) ) {
			if ( const auto& imported = limen::graph::modelOf( self ).imported; imported && !limen::vector::isValid( physics.center ) ) {
				pod::Vector3f center;
				if ( limen::description::read( { imported.get() }, "physics.center", center ) && limen::vector::isValid( center ) ) physics.center = physics.offset = center;
			}
			limen::ObjectBehavior::rebody( self );
		}

		// its Animator's animation on load
		if ( const auto* animator = limen::animator::of( self ); animator && limen::graph::skinned( self ) && !animator->rigging.animations.animation.empty() ) {
			const auto animations = animator->rigging.animations;
			limen::animator::animate( self, animations.animation, animations.speed );
		}
	});
}
void limen::GraphBehavior::destroy( limen::Object& self ) {}
void limen::GraphBehavior::tick( limen::Object& self ) {
	const auto token = this->wakeToken();
	this->stayAwake( limen::scene::SLEEP_GRAPH );
	if ( !limen::graph::instanceOf( self ) ) return this->sleepAt( limen::scene::SLEEP_GRAPH, token );
	if ( !limen::graph::drawDefaultsOf( self ).drawArmature ) return this->sleepAt( limen::scene::SLEEP_GRAPH, token );
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( self );
	const auto& model = limen::graph::modelOf( self );
	for ( const auto& node : model.nodes ) {
		if ( node.skin < 0 || node.mesh < 0 ) continue;
		auto bones = limen::animator::collectBones( self, node );
		auto bounds = limen::animator::obbFromSkin( self, node );
		auto& skinName = model.skins[node.skin];
		auto& skin = resources.skins[skinName];
		for ( auto bone : bones ) {
			bone.start = limen::transform::apply( transform, bone.start );
			bone.end = limen::transform::apply( transform, bone.end );

			limen::debug::drawLine( bone.start, bone.end, pod::Vector4f{ 0, 1, 0, 1 } );
		}
		for ( auto i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto& obb = bounds[i];
			auto& bone = bones[nodeID];
			if ( obb.extent.x < 0 ) continue;
			auto bindMatrix = limen::matrix::inverse( skin.inverseBindMatrices[i] );
			auto modelMatrix = limen::transform::model( transform );
			auto finalMatrix = modelMatrix * bindMatrix;
			auto t = limen::transform::fromMatrix( finalMatrix );
			limen::debug::drawShape( obb, t );
		}
	}
}
void limen::GraphBehavior::render( limen::Object& self ) {}
#undef this
// the scene skips this tick while it sleeps, limen::scene::registerSleeper
static limen::init::Registration GraphBehaviorSleeper( []{ limen::scene::registerSleeper( &limen::GraphBehavior::tick, limen::scene::SLEEP_GRAPH ); } );

namespace {
	ext::json::Value* graphOf( ext::json::Value& json ) { return json.is_object() && json.contains( "graph" ) && json["graph"].is_object() ? &json["graph"] : nullptr; }
	ext::json::Value* memberOf( ext::json::Value* json, const char* key ) { return json && json->contains( key ) ? &(*json)[key] : nullptr; }
	// older forms: a scalar grid size is that many cells per axis; an `exporter.optimize` object is on (an importer's own: its registration's)
	void upgradeImporter( ext::json::Value& json ) {
		auto* graph = ::graphOf( json );
		auto* size = ::memberOf( ::memberOf( graph, "grid" ), "size" );
		if ( size && size->is_number() ) { const auto d = size->as<uint32_t>( 0 ); *size = ext::json::array(); for ( int i = 0; i < 3; ++i ) size->emplace_back( d ); }
		if ( auto* optimize = ::memberOf( ::memberOf( graph, "exporter" ), "optimize" ); optimize && optimize->is_object() && !optimize->contains( "enabled" ) ) (*optimize)["enabled"] = true;
		// per part: numeric material texture, mask source or alpha mode become text; a mesh's boolean or object `optimize` gains `enabled`; a scalar grid size
		if ( auto* materials = ::memberOf( graph, "materials" ); materials && materials->is_object() ) for ( auto& [ id, material ] : materials->items() ) {
			if ( !material.is_object() ) continue;
			for ( auto& [ key, value ] : material.items() ) {
				const bool named = key == "modeAlpha" || ( key.size() > 1 && ( key[0] == 'i' || key[0] == 'm' ) && std::isupper( (unsigned char) key[1] ) );
				if ( named && value.is_number() ) value = FMT_FORMAT( "{}", value.get<int64_t>() );
			}
		}
		if ( auto* meshes = ::memberOf( graph, "meshes" ); meshes && meshes->is_object() ) for ( auto& [ id, mesh ] : meshes->items() ) {
			if ( !mesh.is_object() ) continue;
			if ( mesh.contains( "optimize" ) ) {
				auto& optimize = mesh["optimize"];
				if ( optimize.is_boolean() ) { const bool on = optimize.get<bool>(); optimize = ext::json::Value::object(); optimize["enabled"] = on; }
				else if ( optimize.is_object() && !optimize.contains( "enabled" ) ) optimize["enabled"] = true;
			}
			if ( mesh.contains( "grid" ) && mesh["grid"].is_object() && mesh["grid"].contains( "size" ) && mesh["grid"]["size"].is_number() ) {
				const auto d = mesh["grid"]["size"].get<uint32_t>();
				mesh["grid"]["size"] = ext::json::Value::array( { d, d, d } );
			}
		}
	}
	// a boolean compression: true is "auto", false "none"
	void upgradeExporter( ext::json::Value& json ) {
		auto* compression = ::memberOf( ::memberOf( ::graphOf( json ), "exporter" ), "compression" );
		if ( compression && compression->is_boolean() ) { const bool on = compression->as<bool>(); *compression = on ? "auto" : "none"; }
	}
	// a draw default changed: redraw, restart its Animator's animation at its speed, wake its tick
	void drawChanged( limen::Entity& self, const limen::property::Property& property ) {
		using Changes = limen::graph::DrawDefaults::Changes;
		if ( !limen::graph::instanceOf( self ) ) return;
		const auto changes = property.changes;
		if ( changes & Changes::REDRAW ) limen::graph::redraw( self );
		if ( changes & Changes::FOLLOW ) limen::graph::updateFollowing( self );
		if ( auto* animator = limen::animator::of( self ); animator && ( changes & Changes::SKIN ) && limen::graph::skinned( self ) && !animator->rigging.animations.animation.empty() ) {
			const auto animations = animator->rigging.animations;
			limen::animator::animate( self, animations.animation, animations.speed );
			animator->speed = animations.speed;
		}
		if ( changes & Changes::WAKE ) self.wake();
	}
	// an instance's table, on its root
	template<typename T> void* rootsOf( limen::Entity& entity ) {
		return entity.hasComponent<limen::graph::Instance>() && entity.hasComponent<T>() ? (void*) &entity.getComponent<T>() : nullptr;
	}
	// import and export settings shape the model, so a record of the running instance leaves them out
	limen::property::Binding unrecorded( limen::property::Binding binding ) { binding.recorded = false; return binding; }
	static limen::init::Registration graphProperties( []{
		limen::property::bind( ::unrecorded( { &limen::graph::importerTable(), &::rootsOf<limen::graph::Importer>, nullptr, ::upgradeImporter } ) );
		// path only: an export reads it from the layers, limen::graph::exportFrom
		limen::property::bind( ::unrecorded( { &limen::graph::exporterTable(), []( limen::Entity& ) -> void* { return nullptr; }, nullptr, ::upgradeExporter } ) );
		// recorded: runtime changes, compared against the import's values too
		limen::property::bind( { &limen::graph::DrawDefaults::properties(), &::rootsOf<limen::graph::DrawDefaults>, ::drawChanged } );
		// path only: read as each light node is made, never changed after load
		limen::property::bind( ::unrecorded( { &limen::graph::LightDefaults::properties(), []( limen::Entity& ) -> void* { return nullptr; } } ) );
		// path only: read from its layers as the player is placed
		limen::property::bind( { &limen::graph::PlayerSpawn::properties(), []( limen::Entity& ) -> void* { return nullptr; } } );
	} );
}