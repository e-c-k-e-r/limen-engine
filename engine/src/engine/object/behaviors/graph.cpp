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
	// (its graph's settings are its properties: `graph.*`, bound below, a change of one makes again what it is made into)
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

		// its configured animation
		const auto& configured = graph.settings.animations.configured;
		if ( uf::graph::skinned( graph ) && !configured.animation.empty() ) uf::graph::animate( graph, configured.animation, configured.speed );
	});
}
void uf::GraphBehavior::destroy( uf::Object& self ) {}
void uf::GraphBehavior::tick( uf::Object& self ) {
	const auto token = this->wakeToken();
	this->stayAwake( uf::scene::SLEEP_GRAPH );
	if ( !this->hasComponent<pod::Graph>() ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& graph = this->getComponent<pod::Graph>();
	if ( !graph.rootEntity || !graph.rootEntity->isValid() ) return; // not ready: looks again next frame
	if ( !graph.settings.debug.drawArmature ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& storage = uf::graph::getStorage( graph );
	const auto& model = *graph.model;
	for ( const auto& node : model.nodes ) {
		if ( node.skin < 0 || node.mesh < 0 ) continue;
		auto bones = uf::graph::collectBones( graph, node );
		auto bounds = uf::graph::obbFromSkin( graph, node );
		auto& skinName = model.skins[node.skin];
		auto& skin = storage.skins[skinName];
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
	// what an older file says, as the tables read it: a grid's size as one number (as many cells along each); a spring chain's bone as its node's name
	void upgradeSettings( ext::json::Value& json ) {
		auto* graph = ::graphOf( json );
		auto* size = ::memberOf( ::memberOf( graph, "grid" ), "size" );
		if ( size && size->is_number() ) { const auto d = size->as<uint32_t>( 0 ); *size = ext::json::array(); for ( int i = 0; i < 3; ++i ) size->emplace_back( d ); }
		if ( auto* chains = ::memberOf( graph, "springChains" ); chains && chains->is_array() ) for ( auto& chain : *chains ) {
			if ( !chain.is_object() || !chain.contains( "bones" ) || !chain["bones"].is_array() ) continue;
			for ( auto& bone : chain["bones"] ) if ( bone.is_string() ) { const auto name = bone.get<uf::stl::string>(); bone = ext::json::base_value::object(); bone["node"] = name; }
		}
	}
	// a model's animations as a name or a list of them (its sequences); an `exporter.optimize` of how (an object) is on
	void upgradeImporter( ext::json::Value& json ) {
		auto* graph = ::graphOf( json );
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
	// what a change of one makes again: its drawables, its rig, what it plays, its tick
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		using Settings = pod::Graph::Settings;
		if ( !self.hasComponent<pod::Graph>() ) return;
		auto& graph = self.getComponent<pod::Graph>();
		auto& settings = graph.settings;
		const auto changes = property.changes;
		if ( changes & Settings::BAKE ) settings.baking.active = settings.baking.enabled; // (said now: whatever its lightmaps made it)
		if ( changes & ( Settings::REDRAW | Settings::BAKE ) ) uf::graph::redraw( graph );
		const auto& configured = settings.animations.configured;
		if ( ( changes & ( Settings::SKIN | Settings::ANIMATE ) ) && uf::graph::skinned( graph ) && !configured.animation.empty() ) {
			uf::graph::animate( graph, configured.animation, configured.speed );
			if ( auto* animator = uf::animator::of( graph ) ) animator->speed = configured.speed; // the playing one isn't restarted, only its speed changes
		}
		if ( changes & ( Settings::WAKE | Settings::ANIMATE ) ) self.wake();
	}
	// (a graph's description, made of its model too: not what a record of its entity keeps)
	uf::property::Binding unrecorded( uf::property::Binding binding ) { binding.recorded = false; return binding; }
	static uf::StaticInitialization graphProperties( []{
		uf::property::bind( ::unrecorded( { &uf::graph::settingsTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().settings : nullptr; }, ::changed, ::upgradeSettings } ) );
		uf::property::bind( ::unrecorded( { &uf::graph::importerTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().importer : nullptr; }, nullptr, ::upgradeImporter } ) );
		uf::property::bind( ::unrecorded( { &uf::graph::exporterTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().exporter : nullptr; }, nullptr, ::upgradeExporter } ) );
	} );
}