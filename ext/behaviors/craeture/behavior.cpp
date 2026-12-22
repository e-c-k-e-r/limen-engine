#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/utils/hook/hook.h>
#include <limen/utils/time/time.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/userdata/userdata.h>
#include <limen/utils/window/payloads.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/engine/graph/graph.h>
#include <limen/spec/controller/controller.h>
#include <limen/utils/io/inputs.h>

#include <sstream>


LIMEN_BEHAVIOR_REGISTER_CPP(ext::CraetureBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(ext::CraetureBehavior, ticks = false, renders = false, thread = "")
#define this (&self)
namespace {
	void load( limen::Object& self, const pod::Image& image ) {
		self.getComponent<pod::Image>() = image; // (what convert gives its mesh as its albedo)

		auto& mesh = self.getComponent<limen::Mesh>();
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<limen::graph::mesh::Base, uint16_t>();

		float scaleX = 1;
		float scaleY = 1;

		mesh.insertVertices<limen::graph::mesh::Base>({
			{ {-1.0f * scaleX, 1.0f * scaleY, 0.0f}, {0.0f, 1.0f}, {}, {0.0f, 1.0f}, {0.0f, 0.0f, -1.0f} },
			{ {-1.0f * scaleX, -1.0f * scaleY, 0.0f}, {0.0f, 0.0f}, {}, {0.0f, 0.0f}, {0.0f, 0.0f, -1.0f} },
			{ {1.0f * scaleX, -1.0f * scaleY, 0.0f}, {1.0f, 0.0f}, {}, {1.0f, 0.0f}, {0.0f, 0.0f, -1.0f} },
			{ {1.0f * scaleX, 1.0f * scaleY, 0.0f}, {1.0f, 1.0f}, {}, {1.0f, 1.0f}, {0.0f, 0.0f, -1.0f}, }
		});
		mesh.insertIndices<uint16_t>({
			0, 1, 2, 2, 3, 0
		});

		limen::graph::convert( self );
	}

	void load_migoto( limen::Object& self, const limen::Serializer& json ) {
	#if !LIMEN_ENV_DREAMCAST && LIMEN_USE_FLOAT16
		struct Position {
			pod::Vector3f position;
			pod::Vector3f normal;
			pod::Vector4f tangent;
		};
		struct TexCoord {
			pod::Vector4b color;
			pod::Vector2f16 uv;
			pod::Vector2f st;
			pod::Vector2f16 wx;
		};
		struct Weight {
			pod::Vector4f alpha;
			pod::Vector4f indices;
		};

		auto root = json["root"].as( this->getComponent<limen::ObjectBehavior::State>().system.root );

		auto ib_buffer = limen::io::readAsBuffer( root + "/" + json["ib_buffer"].as<limen::stl::string>() );
		auto ib_buffer_start = (uint32_t*) ib_buffer.data();

		auto pos_buffer = limen::io::readAsBuffer( root + "/" + json["pos_buffer"].as<limen::stl::string>() );
		auto uv_buffer = limen::io::readAsBuffer( root + "/" + json["texcoord_buffer"].as<limen::stl::string>() );
		auto weight_buffer = limen::io::readAsBuffer( root + "/" + json["weight_buffer"].as<limen::stl::string>() );

		auto pos_buffer_start = (Position*) pos_buffer.data();
		auto uv_buffer_start = (TexCoord*) uv_buffer.data();
		auto weight_buffer_start = (Weight*) weight_buffer.data();

		auto pos_stride = sizeof(float) * 10;
		auto uv_stride = sizeof(uint8_t) * 4 + sizeof(float) * 4;
		auto weight_stride = sizeof(float) * 8;

		auto vb_stride =  pos_stride + uv_stride + weight_stride;
		auto ib_stride = sizeof(uint32_t);

		auto ib_count = ib_buffer.size() / ib_stride;
		auto vb_count = pos_buffer.size() / pos_stride;

		limen::stl::vector<uint32_t> indices( ib_buffer_start, ib_buffer_start + ib_count );
		limen::stl::vector<limen::graph::mesh::Skinned> vertices( vb_count );

		for ( auto i = 0; i < vb_count; ++i ) {
			auto& vertex = vertices[i];

			auto& pos = pos_buffer_start[i];
			auto& uv = uv_buffer_start[i];
			auto& weight = weight_buffer_start[i];

			vertex.position = pos.position;
			vertex.normal = pos.normal;
			vertex.tangent = pos.tangent;
			
			vertex.color = uv.color;
			vertex.uv[0] = uv.uv[0];
			vertex.uv[1] = uv.uv[1];
			//vertex.st = uv.st;
			
			vertex.joints = weight.indices;
			vertex.weights = weight.alpha;
		}

		pod::Image albedoImage;
		limen::image::open( albedoImage, root + "/" + json["albedo_path"].as<limen::stl::string>() );

		auto& mesh = self.getComponent<limen::Mesh>();
		self.getComponent<pod::Image>() = albedoImage; // (what convert gives its mesh as its albedo)

		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<limen::graph::mesh::Skinned, uint32_t>();

		mesh.insertVertices<limen::graph::mesh::Skinned>( vertices );
		mesh.insertIndices<uint32_t>( indices );

		limen::graph::convert( self );
	#endif
	}
}
void ext::CraetureBehavior::initialize( limen::Object& self ) {
/*
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !limen::asset::isExpected( payload, limen::asset::Type::IMAGE ) ) return;
		if ( !limen::asset::has( payload ) ) limen::asset::load( payload );
		const auto& image = limen::asset::get<pod::Image>( payload );

		::load( self, image );
	});
*/

	auto& metadata = this->getComponent<ext::CraetureBehavior::State>();

	// (what its description says that nothing claims: its script's, and this)
	limen::Serializer said = limen::description::pendingOf( self );
	if ( !ext::json::isNull( said["migoto"] ) ) {
		::load_migoto( self, said["migoto"] );
	}
}
void ext::CraetureBehavior::tick( limen::Object& self ) {
	auto& metadata = this->getComponent<ext::CraetureBehavior::State>();

	if ( this->hasComponent<limen::graph::Instance>() && metadata.animation != "" ) {
		pod::payloads::QueueAnimationPayload payload;
		payload.name = metadata.animation;
		this->queueHook("animation:Set.%UID%", payload);
		metadata.animation = "";
	}
}
void ext::CraetureBehavior::render( limen::Object& self ){}
void ext::CraetureBehavior::destroy( limen::Object& self ){}
#undef this