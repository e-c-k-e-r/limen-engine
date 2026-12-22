#include <uf/engine/object/behaviors/graph.h>
#include <uf/engine/description/description.h>
#include <uf/engine/animation/animator.h>

#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/string/hash.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/debug/draw.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/object/behavior.h>
#include <limits>
#include <mutex>


const uf::property::Table& pod::payloads::QueueAnimationPayload::properties() {
	using Self = pod::payloads::QueueAnimationPayload;
	static const auto table = uf::property::table<Self>( "animation", {
		UF_PROPERTY( name, "name", "the animation" ),
		UF_PROPERTY( loop, "loop", "played again as it ends" ),
		UF_PROPERTY( speed, "speed", "how fast, 1 as made" ),
	} );
	return table;
}

UF_BEHAVIOR_REGISTER_CPP(uf::GraphBehavior)
UF_BEHAVIOR_TRAITS_CPP(uf::GraphBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void uf::GraphBehavior::initialize( uf::Object& self ) {
	// its graph tables are its `graph.*` properties, bound below; a change rebuilds what it affects
	this->addHook( "animation:Set.%UID%", [&](pod::payloads::QueueAnimationPayload& payload){

		if ( !uf::graph::instanceOf( self ) ) return;

		if ( auto* animator = uf::animator::of( self ) ) animator->loop = payload.loop;
		uf::animator::animate( self, payload.name, payload.speed );
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::GRAPH ) ) return;
		// enters what its loader staged in one step; none staged: not its load; the model's names released since: load again
		const auto staged = std::static_pointer_cast<uf::graph::Staged>( std::exchange( payload.product, {} ) );
		if ( !staged || !uf::graph::enter( self, *staged ) ) {
			if ( staged && staged->again ) this->queueHook( "asset:QueueLoad.%UID%", payload );
			return;
		}

		// a sizeless box takes the model's bounds now that it is in, and the model's mass when asked for and present
		if ( uf::ObjectBehavior::fitsItsModel( self ) ) {
			const auto bounds = uf::graph::bounds( self, uf::matrix::inverse( uf::transform::model( this->getComponent<pod::Transform<>>(), true ) ) ); // in its own space
			auto& physics = this->getComponent<uf::ObjectBehavior::Metadata>().physics;
			if ( bounds.min.x <= bounds.max.x ) {
				physics.center = ( bounds.min + bounds.max ) * 0.5f;
				physics.extent = ( bounds.max - bounds.min ) * 0.5f;
				physics.min = bounds.min;
				physics.max = bounds.max;
			}
			if ( const auto& imported = uf::graph::modelOf( self ).imported; physics.modelMass && imported ) {
				// the import's, a Source model's header mass
				float mass = 0.0f;
				if ( uf::description::read( { imported.get() }, "physics.mass", mass ) && mass > 0.0f ) physics.mass = mass;
			}
			uf::ObjectBehavior::body( self );
		}

		// its Animator's animation on load
		if ( const auto* animator = uf::animator::of( self ); animator && uf::graph::skinned( self ) && !animator->rigging.animations.animation.empty() ) {
			const auto animations = animator->rigging.animations;
			uf::animator::animate( self, animations.animation, animations.speed );
		}
	});
}
void uf::GraphBehavior::destroy( uf::Object& self ) {}
void uf::GraphBehavior::tick( uf::Object& self ) {
	const auto token = this->wakeToken();
	this->stayAwake( uf::scene::SLEEP_GRAPH );
	if ( !uf::graph::instanceOf( self ) ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	if ( !uf::graph::drawDefaultsOf( self ).drawArmature ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( self );
	const auto& model = uf::graph::modelOf( self );
	for ( const auto& node : model.nodes ) {
		if ( node.skin < 0 || node.mesh < 0 ) continue;
		auto bones = uf::animator::collectBones( self, node );
		auto bounds = uf::animator::obbFromSkin( self, node );
		auto& skinName = model.skins[node.skin];
		auto& skin = resources.skins[skinName];
		for ( auto bone : bones ) {
			bone.start = uf::transform::apply( transform, bone.start );
			bone.end = uf::transform::apply( transform, bone.end );

			uf::debug::drawLine( bone.start, bone.end, pod::Vector4f{ 0, 1, 0, 1 } );
		}
		for ( auto i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto& obb = bounds[i];
			auto& bone = bones[nodeID];
			if ( obb.extent.x < 0 ) continue;
			auto bindMatrix = uf::matrix::inverse( skin.inverseBindMatrices[i] );
			auto modelMatrix = uf::transform::model( transform );
			auto finalMatrix = modelMatrix * bindMatrix;
			auto t = uf::transform::fromMatrix( finalMatrix );
			uf::debug::drawShape( obb, t );
		}
	}
}
void uf::GraphBehavior::render( uf::Object& self ) {}
#undef this
// the scene skips this tick while it sleeps, uf::scene::registerSleeper
static uf::StaticInitialization GraphBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::GraphBehavior::tick, uf::scene::SLEEP_GRAPH ); } );

namespace {
	ext::json::Value* graphOf( ext::json::Value& json ) { return json.is_object() && json.contains( "graph" ) && json["graph"].is_object() ? &json["graph"] : nullptr; }
	ext::json::Value* memberOf( ext::json::Value* json, const char* key ) { return json && json->contains( key ) ? &(*json)[key] : nullptr; }
	// older forms: a scalar grid size is that many cells per axis; valve.animations, a name or list, are its sequences; an `exporter.optimize` object is on
	void upgradeImporter( ext::json::Value& json ) {
		auto* graph = ::graphOf( json );
		auto* size = ::memberOf( ::memberOf( graph, "grid" ), "size" );
		if ( size && size->is_number() ) { const auto d = size->as<uint32_t>( 0 ); *size = ext::json::array(); for ( int i = 0; i < 3; ++i ) size->emplace_back( d ); }
		if ( auto* valve = ::memberOf( graph, "valve" ); valve && valve->is_object() && valve->contains( "animations" ) ) {
			auto& animations = (*valve)["animations"];
			if ( animations.is_string() || animations.is_array() ) {
				if ( !valve->contains( "sequences" ) ) {
					if ( animations.is_string() ) (*valve)["sequences"].emplace_back( animations );
					else (*valve)["sequences"] = animations;
				}
				( (ext::json::base_value&) *valve ).erase( "animations" );
			}
		}
		if ( auto* optimize = ::memberOf( ::memberOf( graph, "exporter" ), "optimize" ); optimize && optimize->is_object() && !optimize->contains( "enabled" ) ) (*optimize)["enabled"] = true;
		// per part: numeric material texture, mask source or alpha mode become text; a mesh's boolean or object `optimize` gains `enabled`; a scalar grid size
		if ( auto* materials = ::memberOf( graph, "materials" ); materials && materials->is_object() ) for ( auto& [ id, material ] : ( (ext::json::base_value&) *materials ).items() ) {
			if ( !material.is_object() ) continue;
			for ( auto& [ key, value ] : material.items() ) {
				const bool named = key == "modeAlpha" || ( key.size() > 1 && ( key[0] == 'i' || key[0] == 'm' ) && std::isupper( (unsigned char) key[1] ) );
				if ( named && value.is_number() ) value = FMT_FORMAT( "{}", value.get<int64_t>() );
			}
		}
		if ( auto* meshes = ::memberOf( graph, "meshes" ); meshes && meshes->is_object() ) for ( auto& [ id, mesh ] : ( (ext::json::base_value&) *meshes ).items() ) {
			if ( !mesh.is_object() ) continue;
			if ( mesh.contains( "optimize" ) ) {
				auto& optimize = mesh["optimize"];
				if ( optimize.is_boolean() ) { const bool on = optimize.get<bool>(); optimize = ext::json::base_value::object(); optimize["enabled"] = on; }
				else if ( optimize.is_object() && !optimize.contains( "enabled" ) ) optimize["enabled"] = true;
			}
			if ( mesh.contains( "grid" ) && mesh["grid"].is_object() && mesh["grid"].contains( "size" ) && mesh["grid"]["size"].is_number() ) {
				const auto d = mesh["grid"]["size"].get<uint32_t>();
				mesh["grid"]["size"] = ext::json::base_value::array( { d, d, d } );
			}
		}
	}
	// a boolean compression: true is "auto", false "none"
	void upgradeExporter( ext::json::Value& json ) {
		auto* compression = ::memberOf( ::memberOf( ::graphOf( json ), "exporter" ), "compression" );
		if ( compression && compression->is_boolean() ) { const bool on = compression->as<bool>(); *compression = on ? "auto" : "none"; }
	}
	// a draw default changed: redraw, restart its Animator's animation at its speed, wake its tick
	void drawChanged( uf::Entity& self, const uf::property::Property& property ) {
		using Changes = uf::graph::DrawDefaults::Changes;
		if ( !uf::graph::instanceOf( self ) ) return;
		const auto changes = property.changes;
		if ( changes & Changes::REDRAW ) uf::graph::redraw( self );
		if ( changes & Changes::FOLLOW ) uf::graph::updateFollowing( self );
		if ( auto* animator = uf::animator::of( self ); animator && ( changes & Changes::SKIN ) && uf::graph::skinned( self ) && !animator->rigging.animations.animation.empty() ) {
			const auto animations = animator->rigging.animations;
			uf::animator::animate( self, animations.animation, animations.speed );
			animator->speed = animations.speed;
		}
		if ( changes & Changes::WAKE ) self.wake();
	}
	// an instance's table, on its root
	template<typename T> void* rootsOf( uf::Entity& entity ) {
		return entity.hasComponent<uf::graph::Instance>() && entity.hasComponent<T>() ? (void*) &entity.getComponent<T>() : nullptr;
	}
	// import and export settings shape the model, so a record of the running instance leaves them out
	uf::property::Binding unrecorded( uf::property::Binding binding ) { binding.recorded = false; return binding; }
	static uf::StaticInitialization graphProperties( []{
		uf::property::bind( ::unrecorded( { &uf::graph::importerTable(), &::rootsOf<uf::graph::Importer>, nullptr, ::upgradeImporter } ) );
		// path only: an export reads it from the layers, uf::graph::exportFrom
		uf::property::bind( ::unrecorded( { &uf::graph::exporterTable(), []( uf::Entity& ) -> void* { return nullptr; }, nullptr, ::upgradeExporter } ) );
		// recorded: runtime changes, compared against the import's values too
		uf::property::bind( { &uf::graph::DrawDefaults::properties(), &::rootsOf<uf::graph::DrawDefaults>, ::drawChanged } );
		// path only: read as each light node is made, never changed after load
		uf::property::bind( ::unrecorded( { &uf::graph::LightDefaults::properties(), []( uf::Entity& ) -> void* { return nullptr; } } ) );
		// path only: read from its layers as the player is placed
		uf::property::bind( { &uf::graph::PlayerSpawn::properties(), []( uf::Entity& ) -> void* { return nullptr; } } );
	} );
}