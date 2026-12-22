#include "behavior.h"
#include <limen/engine/description/description.h>
#include "../behavior.h"

#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/window/payloads.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/asset/asset.h>
#include <limen/spec/controller/controller.h>
#include <limen/utils/image/image.h>
#include <limen/utils/io/inputs.h>
#include <limen/utils/singletons/pre_main.h>
#include <limen/engine/property/entity.h>

#include <sstream>


LIMEN_BEHAVIOR_REGISTER_CPP(limen::RegionChunkBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::RegionChunkBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
namespace {
	void load( limen::Object& self, const pod::Image& image ) {
		auto& metadata = this->getComponent<limen::RegionChunkBehavior::State>();

		auto& mesh = this->getComponent<limen::Mesh>();
		

		auto& region = this->getParent();
		auto& regionMetadata = region.getComponent<limen::RegionBehavior::State>();
		
		// logic to load from disk here // logic to generate terrain here

		this->getComponent<pod::Image>() = image; // attach uses it as the mesh's albedo
		{
			mesh.bindIndirect<pod::DrawCommand>();
			mesh.bind<limen::graph::mesh::Base, uint16_t>();
			
			pod::Vector3f scale = {
				regionMetadata.settings.chunkSize.x / 2,
				regionMetadata.settings.chunkSize.y / 2,
				regionMetadata.settings.chunkSize.z / 2,
			};

			mesh.insertVertices<limen::graph::mesh::Base>({
				{ scale * pod::Vector3f{ -1.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, { 255, 255, 255, 255 }, {0.0f, 0.0f}, {0.0f, 1.0f, 0.0f} },
				{ scale * pod::Vector3f{ -1.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, { 255, 255, 255, 255 }, {0.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
				{ scale * pod::Vector3f{ 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, { 255, 255, 255, 255 }, {1.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
				{ scale * pod::Vector3f{ 1.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, { 255, 255, 255, 255 }, {0.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
			});
			mesh.insertIndices<uint16_t>({
				0, 1, 2, 2, 3, 0
			});
		}
		
		{
			limen::graph::attach( self );
		}

	}
}
void limen::RegionChunkBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::RegionChunkBehavior::State>();
	auto& transform = this->getComponent<pod::Transform<>>();
	
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !limen::asset::isExpected( payload, limen::asset::Type::IMAGE ) ) return;
		if ( !limen::asset::has( payload ) ) limen::asset::load( payload );
		const auto& image = limen::asset::get<pod::Image>( payload );

		LIMEN_MSG_DEBUG_IN(Scene, "LOADING: {} // {}", payload.filename, limen::string::toString(transform.position));

		::load( self, image );
	});

	// probably add logic to ensure the position is properly set here

	limen::description::load( self, metadata );
}
void limen::RegionChunkBehavior::tick( limen::Object& self ) {}
void limen::RegionChunkBehavior::render( limen::Object& self ){}
void limen::RegionChunkBehavior::destroy( limen::Object& self ){}
#undef this
const limen::property::Table& limen::RegionChunkBehavior::State::properties() {
	using Self = limen::RegionChunkBehavior::State;
	static const auto table = limen::property::table<Self>( "region chunk", {
		LIMEN_PROPERTY( index, "region.index", "grid cell" ),
	} );
	return table;
}
namespace {
	static limen::StaticInitialization regionChunkProperties( []{ limen::property::bind<limen::RegionChunkBehavior::State>(); } );
}
