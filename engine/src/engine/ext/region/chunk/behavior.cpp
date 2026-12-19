#include "behavior.h"
#include <uf/engine/description/description.h>
#include "../behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/payloads.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/asset/asset.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/image/image.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

#include <sstream>


UF_BEHAVIOR_REGISTER_CPP(ext::RegionChunkBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::RegionChunkBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
namespace {
	void load( uf::Object& self, const uf::Image& image ) {
		auto& metadata = this->getComponent<ext::RegionChunkBehavior::Metadata>();

		auto& mesh = this->getComponent<uf::Mesh>();
		

		auto& region = this->getParent();
		auto& regionMetadata = region.getComponent<ext::RegionBehavior::Metadata>();
		
		// logic to load from disk here // logic to generate terrain here

		this->getComponent<uf::Image>() = image; // (what attach gives its mesh as its albedo)
		{
			mesh.bindIndirect<pod::DrawCommand>();
			mesh.bind<uf::graph::mesh::Base, uint16_t>();
			
			pod::Vector3f scale = {
				regionMetadata.settings.chunkSize.x / 2,
				regionMetadata.settings.chunkSize.y / 2,
				regionMetadata.settings.chunkSize.z / 2,
			};

			mesh.insertVertices<uf::graph::mesh::Base>({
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
			uf::graph::attach( self );
		}

	}
}
void ext::RegionChunkBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::RegionChunkBehavior::Metadata>();
	auto& transform = this->getComponent<pod::Transform<>>();
	
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::IMAGE ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );
		const auto& image = uf::asset::get<uf::Image>( payload );

		UF_MSG_DEBUG_IN(Scene, "LOADING: {} // {}", payload.filename, uf::string::toString(transform.position));

		::load( self, image );
	});

	// probably add logic to ensure the position is properly set here

	uf::description::load( self, metadata );
}
void ext::RegionChunkBehavior::tick( uf::Object& self ) {}
void ext::RegionChunkBehavior::render( uf::Object& self ){}
void ext::RegionChunkBehavior::destroy( uf::Object& self ){}
#undef this
const uf::property::Table& ext::RegionChunkBehavior::Metadata::properties() {
	using Self = ext::RegionChunkBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "region chunk", {
		UF_PROPERTY( index, "region.index", "grid cell" ),
	} );
	return table;
}
namespace {
	static uf::StaticInitialization regionChunkProperties( []{ uf::property::bind<ext::RegionChunkBehavior::Metadata>(); } );
}
