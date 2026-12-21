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


UF_BEHAVIOR_REGISTER_CPP(uf::GraphBehavior)
UF_BEHAVIOR_TRAITS_CPP(uf::GraphBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void uf::GraphBehavior::initialize( uf::Object& self ) {
	// (its graph's tables are its properties: `graph.*`, bound below, a change of one makes again what it is made into)
	this->addHook( "animation:Set.%UID%", [&](ext::json::Value& json){
		auto name = json["name"].as<uf::stl::string>();
		auto loop = json["loop"].as<bool>();
		auto speed = json["speed"].as<float>();

		pod::payloads::QueueAnimationPayload payload;
		payload.name = name;
		payload.loop = loop;
		payload.speed = speed;
		this->callHook( "animation:Set.%UID%", payload );
	});
	this->addHook( "animation:Set.%UID%", [&](pod::payloads::QueueAnimationPayload& payload){

		if ( !this->hasComponent<pod::Graph>() ) return;
		auto& graph = this->getComponent<pod::Graph>();

		if ( auto* animator = uf::animator::of( graph ) ) animator->loop = payload.loop;
		uf::graph::animate( graph, payload.name, payload.speed );
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::GRAPH ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );
		auto& graph = payload.asComponent ? this->getComponent<pod::Graph>() : uf::asset::get<pod::Graph>( payload );

		if ( !payload.asComponent ) {
			auto userdata = uf::asset::release( payload.filename );
			this->moveComponent<pod::Graph>( userdata );
		}

		// bind graph's root entity to self if different
		if ( graph.rootEntity && graph.rootEntity != this ) {
			//UF_MSG_DEBUG("binding root transform to self");
			auto& transform = this->getComponent<pod::Transform<>>();
			auto& root = *graph.rootEntity;
			root.getComponent<pod::Transform<>>().reference = &transform;
			this->addChild(root.as<uf::Entity>());
		}

		uf::graph::initialize( graph );

		// a box of no size given: its model's, now that it is in (and the model's own mass, asked for and said)
		if ( uf::ObjectBehavior::fitsItsModel( self ) ) {
			const auto bounds = uf::graph::bounds( graph, uf::matrix::inverse( uf::transform::model( this->getComponent<pod::Transform<>>(), true ) ) ); // (in its own space)
			auto& physics = this->getComponent<uf::ObjectBehavior::Metadata>().physics;
			if ( bounds.min.x <= bounds.max.x ) {
				physics.center = ( bounds.min + bounds.max ) * 0.5f;
				physics.extent = ( bounds.max - bounds.min ) * 0.5f;
				physics.min = bounds.min;
				physics.max = bounds.max;
			}
			if ( const auto& imported = graph.model->imported; physics.modelMass && imported ) {
				// (its import's: a Source model's header mass)
				const auto said = uf::description::jsonOf( { imported.get() }, "physics.mass" );
				if ( said.is_number() && said.as<float>( 0.0f ) > 0.0f ) physics.mass = said.as<float>( 0.0f );
			}
			uf::ObjectBehavior::body( self );
		}

		// what its Animator plays on load
		if ( const auto* animator = uf::animator::of( graph ); animator && uf::graph::skinned( graph ) && !animator->rigging.animations.animation.empty() ) {
			const auto said = animator->rigging.animations;
			uf::graph::animate( graph, said.animation, said.speed );
		}
	});
}
void uf::GraphBehavior::destroy( uf::Object& self ) {}
void uf::GraphBehavior::tick( uf::Object& self ) {
	const auto token = this->wakeToken();
	this->stayAwake( uf::scene::SLEEP_GRAPH );
	if ( !this->hasComponent<pod::Graph>() ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& graph = this->getComponent<pod::Graph>();
	if ( !graph.rootEntity || !graph.rootEntity->isValid() ) return; // not ready: looks again next frame
	if ( !uf::graph::drawDefaultsOf( graph ).drawArmature ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& resources = uf::graph::ofGraph<uf::graph::Resources>( graph );
	const auto& model = *graph.model;
	for ( const auto& node : model.nodes ) {
		if ( node.skin < 0 || node.mesh < 0 ) continue;
		auto bones = uf::graph::collectBones( graph, node );
		auto bounds = uf::graph::obbFromSkin( graph, node );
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
// the scene skips this tick while it is asleep (uf::scene::registerSleeper)
static uf::StaticInitialization GraphBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::GraphBehavior::tick, uf::scene::SLEEP_GRAPH ); } );

namespace {
	ext::json::Value* graphOf( ext::json::Value& json ) { return json.is_object() && json.contains( "graph" ) && json["graph"].is_object() ? &json["graph"] : nullptr; }
	ext::json::Value* memberOf( ext::json::Value* json, const char* key ) { return json && json->contains( key ) ? &(*json)[key] : nullptr; }
	// what an older file says, as the table reads it: a grid's size as one number (as many cells along each); a model's animations as a name or a list
	// of them (its sequences); an `exporter.optimize` of how (an object) is on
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
		// its parts': a material's texture, mask source or alpha mode as a number (its text); a mesh's `optimize` as true or false, or how (on); its grid's
		// size as one number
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
	// a compression of true or false: the engine's, or none
	void upgradeExporter( ext::json::Value& json ) {
		auto* compression = ::memberOf( ::memberOf( ::graphOf( json ), "exporter" ), "compression" );
		if ( compression && compression->is_boolean() ) { const bool on = compression->as<bool>(); *compression = on ? "auto" : "none"; }
	}
	// a draw default changed: redraw, replay its Animator's animation (the playing one keeps going, at its speed), wake its tick
	void drawChanged( uf::Entity& self, const uf::property::Property& property ) {
		using Changes = uf::graph::DrawDefaults::Changes;
		if ( !self.hasComponent<pod::Graph>() ) return;
		auto& graph = self.getComponent<pod::Graph>();
		const auto changes = property.changes;
		if ( changes & Changes::REDRAW ) uf::graph::redraw( graph );
		if ( auto* animator = uf::animator::of( graph ); animator && ( changes & Changes::SKIN ) && uf::graph::skinned( graph ) && !animator->rigging.animations.animation.empty() ) {
			const auto said = animator->rigging.animations;
			uf::graph::animate( graph, said.animation, said.speed );
			animator->speed = said.speed;
		}
		if ( changes & Changes::WAKE ) self.wake();
	}
	// an instance's table on its graph's root entity, through the graph's entity
	template<typename T> void* rootsOf( uf::Entity& entity ) {
		if ( !entity.hasComponent<pod::Graph>() ) return nullptr;
		auto* root = entity.getComponent<pod::Graph>().rootEntity;
		return root && root->hasComponent<T>() ? (void*) &root->getComponent<T>() : nullptr;
	}
	// (a graph's description, made of its model too: not what a record of its entity keeps)
	uf::property::Binding unrecorded( uf::property::Binding binding ) { binding.recorded = false; return binding; }
	static uf::StaticInitialization graphProperties( []{
		uf::property::bind( ::unrecorded( { &uf::graph::importerTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().importer : nullptr; }, nullptr, ::upgradeImporter } ) );
		uf::property::bind( ::unrecorded( { &uf::graph::exporterTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().exporter : nullptr; }, nullptr, ::upgradeExporter } ) );
		uf::property::bind( ::unrecorded( { &uf::graph::DrawDefaults::properties(), &::rootsOf<uf::graph::DrawDefaults>, ::drawChanged } ) );
		uf::property::bind( ::unrecorded( { &uf::graph::LightDefaults::properties(), &::rootsOf<uf::graph::LightDefaults> } ) );
		// (path only: read off its layers as the player is put in the scene)
		uf::property::bind( { &uf::graph::PlayerSpawn::properties(), []( uf::Entity& ) -> void* { return nullptr; } } );
	} );
}