
#include <uf/utils/renderer/material.h>

namespace pod {
	struct UF_API Light {
		pod::Matrix4f view;
		pod::Matrix4f projection;

		pod::Vector3f position;
		alignas(4) float range = 0.0f;
		pod::Vector3f color;
		alignas(4) float intensity = 0.0f;

		int32_t type = 0;
		int32_t typeMap = 0;
		int32_t indexMap = -1; // its shadow map's first place in the texture table, -1: none to read; CASTS: it casts shadows a renderer with no maps draws its own way
		static constexpr int32_t CASTS = -2;
		float depthBias = 0;

		// spot: direction (world space) and cosines of the cone's half angles, light between them raised to `exponent`
		// no cone is cosOuter -1; the graph cache keeps the struct's size, see decode.cpp
		pod::Vector3f direction = { 0, 0, 1 };
		alignas(4) float cosOuter = -1.0f;
		alignas(4) float cosInner = -1.0f;
		alignas(4) float exponent = 1.0f;
		alignas(4) float cascadeNear = 0.0f;
		alignas(4) float cascadeFar = 0.0f;
		alignas(4) float spread = 0.0f;
		// light falloff 1 / (a0 + a1 d + a2 d^2), d in metres (min 1 cm), all 0 is 1 / (1 + d^2)
		alignas(4) float attenuation[3] = {};
	};
	static_assert( sizeof(pod::Light) == 224, "the light buffer is read by the shaders (structs.slangh) and by the graph cache: change both" );
	//
	struct UF_API Skin {
		uf::stl::string name = "";

		uf::stl::vector<int32_t> joints;
		uf::stl::vector<pod::Matrix4f> inverseBindMatrices;

		// a pose: joints are where their nodes were put, matrices made once (`settled`, unset to remake)
		bool posed = false;
		bool settled = false;
	};

	struct UF_API Bone {
		pod::Vector3f start;
		pod::Vector3f end;
	};

	struct UF_API Animation {
		struct Sampler {
			uf::stl::string interpolator;
			uf::stl::vector<float> inputs;
			uf::stl::vector<pod::Vector4f> outputs;
		};

		struct Channel {
			uf::stl::string path;
			int32_t node;
			uint32_t sampler;
		};

		uf::stl::string name = "";
		uf::stl::string path = "";

		uf::stl::vector<Sampler> samplers;
		uf::stl::vector<Channel> channels;
		float start = std::numeric_limits<float>::max();
		float end = std::numeric_limits<float>::min();
		float cur = 0;
	};
	//
	struct UF_API Node {
		uf::stl::string name = "";

		int32_t index = -1;
		int32_t parent = -1;
		int32_t mesh = -1;
		int32_t skin = -1;
		uf::renderer::ObjectId object = 0; // its entity's, uf::graph::OBJECT_GIVEN_BACK once given back
		uf::stl::vector<int32_t> children;

		uf::Object* entity = NULL;
		pod::Transform<> transform;
		bool absolute = false; // its transform is the world's, not under its parent's (a Dark object listed under its room)
		// what its entity is made from (its importer's), and whether that loads a graph of its own (whose `graph.*` it then says)
		std::shared_ptr<const uf::description::Description> description;
		bool ownsGraph = false;
		bool despawned = false; // (taken out of the scene: uf::graph::despawn)
		bool gone = false; // (taken out by the game: killed, broken; not made again as its region comes back, and saved so)

		// a skin's joint and its entity agree: the entity is given where the bone is each update, and one moved by someone else since (the editor, a script) holds the bone there, over the animation and the rig, until let go
		pod::Transform<> given;
		pod::Transform<> held;
		bool giving = false;
		bool holding = false;
		// its body is of its mesh (or of its collision model), as its entity was made, or made again: its mesh is kept in memory for it
		bool meshBody = false;
	};

	struct StreamRegion {
		uf::stl::string filename = "";
		size_t offset = 0;
		size_t length = 0;
	};

	struct UF_API ImageTexture {
		uf::Image data;
		uint8_t detail = 0;
		uf::renderer::TextureKind kind = uf::renderer::TextureKind::FLAT; // CUBE: an importer's cube map (exported), else decided at process
		bool lightmap = false; // an importer's own lightmap (RGBE, linear; the graph isn't baked)
		uf::renderer::TextureDesc desc; // how it is uploaded (desc.kind is its kind): decided at process and kept, so a later upload (streamed, a restart's) is the same
		uf::renderer::TextureId texture = 0; // the backend's
		// the image itself, when `data` is the Dreamcast's layout of it (read for a renderer that draws those): what a renderer that does not, or an export, reads
		pod::StreamRegion full;
		size_t fullFormat = 0;
	};

	// how a texture asks to be sampled (glTF's), the same whichever backend draws it
	struct UF_API TextureSampler {
		using Filter = uf::renderer::TextureFilter;
		using Address = uf::renderer::TextureAddress;

		Filter min = Filter::LINEAR;
		Filter mag = Filter::LINEAR;
		Address u = Address::REPEAT;
		Address v = Address::REPEAT;
		Address w = Address::REPEAT;
	};

}

namespace pod {
	struct AnimationStream {
		struct SamplerStream {
			pod::StreamRegion inputs;
			pod::StreamRegion outputs;
		};
		uf::stl::vector<SamplerStream> samplers;
	};

	struct MeshStream {
		uf::stl::vector<pod::StreamRegion> buffers;
	};

	struct SkinStream {
		pod::StreamRegion inverseBindMatrices;
	};

	struct ImageStream {
		pod::StreamRegion buffer;
	};

	struct BvhStream {
		pod::StreamRegion buffer;
	};
}