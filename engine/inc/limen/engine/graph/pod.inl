#include <cstddef>

#include <limen/utils/renderer/material.h>
#include <limen/engine/animation/clip.h>

namespace pod {
	struct LIMEN_API Light {
		pod::Matrix4f view;
		pod::Matrix4f projection;

		pod::Vector3f position;
		alignas(4) float range = 0.0f;
		pod::Vector3f color;
		alignas(4) float intensity = 0.0f;

		int32_t type = 0;
		int32_t typeMap = 0;
		int32_t indexMap = -1; // first shadow map slot in the texture table, -1 none; CASTS: shadows for a renderer without maps
		static constexpr int32_t CASTS = -2;
		float depthBias = 0;

		// spot: world space direction and cosines of the cone's half angles, light between them raised to `exponent`
		// no cone is cosOuter -1
		pod::Vector3f direction = { 0, 0, 1 };
		alignas(4) float cosOuter = -1.0f;
		alignas(4) float cosInner = -1.0f;
		alignas(4) float exponent = 1.0f;
		alignas(4) float cascadeNear = 0.0f;
		alignas(4) float cascadeFar = 0.0f;
		alignas(4) float spread = 0.0f;
		// light falloff 1 / (a0 + a1 d + a2 d^2), d in metres (min 1 cm), all 0 is 1 / (1 + d^2)
		alignas(4) float attenuation[3] = {};
		// an area light (type AREA): half its sides, the rectangle about `position` that sends its light along `direction` (both 0: none)
		pod::Vector3f across = {};
		// 1: a spot's light goes as the cosine of its angle from its axis as well, within its inner cone too (Source's: VRAD's and its engine's dot2);
		// 0 not
		alignas(4) float lobe = 0.0f;
		pod::Vector3f along = {};
		// an area light at the back of an opening of its own shape this deep (a strip up a slot): what it gives is what is seen of it through that
		alignas(4) float recess = 0.0f;
		// and what of its light bounces about in that opening and comes out of its mouth, as a lit surface there of this share of its radiance
		alignas(4) float glow = 0.0f;
		// a wall beside one of its edges, reaching out in front of it (a strip in a wall's corner): the band of that wall `wallHeight` out from the
		// edge sends this share of its radiance, what the wall gives back of what the light gives it (the GI's grid, a surface a voxel, holds no
		// band thinner than a voxel at a corner); `wallEdge` which edge: 0 none, 1 +along, 2 -along, 3 +across, 4 -across
		alignas(4) float wall = 0.0f;
		alignas(4) float wallEdge = 0.0f;
		alignas(4) float wallHeight = 0.0f;
	};
	static_assert( sizeof(pod::Light) == 272, "the light buffer is read by the shaders (structs.slangh): change both" );
	static_assert( offsetof(pod::Light, across) == 224 && offsetof(pod::Light, along) == 240, "a float3 of the shaders' is on 16 bytes" );
	//
	struct LIMEN_API Skin {
		limen::stl::string name = "";

		limen::stl::vector<int32_t> joints;
		limen::stl::vector<pod::Matrix4f> inverseBindMatrices;

		// posed: joints follow their nodes, given to each instance's object once and again when they move (limen::Animator::Skinned::sent)
		bool posed = false;
	};

	struct LIMEN_API Bone {
		pod::Vector3f start;
		pod::Vector3f end;
	};

	struct LIMEN_API Animation {
		struct Sampler {
			limen::stl::string interpolator;
			limen::stl::vector<float> inputs;
			limen::stl::vector<pod::Vector4f> outputs;
		};

		struct Channel {
			limen::stl::string path;
			int32_t node;
			uint32_t sampler;
		};

		limen::stl::string name = "";
		limen::stl::string path = "";

		limen::stl::vector<Sampler> samplers;
		limen::stl::vector<Channel> channels;
		float start = std::numeric_limits<float>::max();
		float end = std::numeric_limits<float>::min();

		pod::clip::Grid grid; // its pose from a grid of clips instead of its channels
		bool additive = false; // what it poses is added onto what plays under it (Source's delta sequences): moved by, turned by before what is
		bool local = false; // an additive one's turns after what is, in each joint's own space (Source's STUDIO_POST: its aim layers)
		limen::stl::vector<float> weights; // how much of it each joint takes, by node (Source's weight lists: an arms' layer leaves the legs); none: wholly
		limen::stl::vector<pod::clip::Layer> layers; // what plays along with it
		// where it moves what plays it, from its start, at even steps over its start to its end: x, y, z in its model's space, w its turn about
		// its up (radians); none: in place (a cut scene's walk, a scripted sequence's: its holder taken along, the root's own move left out)
		limen::stl::vector<pod::Vector4f> motion;
	};
	//
	// name and place come from its description: limen::graph::nameOf, localOf, placeOf; its entity from the instance: limen::graph::entityOf
	struct LIMEN_API Node {
		int32_t parent = -1;
		int32_t mesh = -1;
		int32_t skin = -1;
		limen::stl::vector<int32_t> children;

		// the importer's description its entity is built from; owned by its Model's `descriptions`
		const limen::description::Description* description = nullptr;
	};

	struct StreamRegion {
		limen::stl::string filename = "";
		size_t offset = 0;
		size_t length = 0;
	};

	struct LIMEN_API ImageTexture {
		pod::Image data;
		uint8_t detail = 0;
		limen::renderer::TextureKind kind = limen::renderer::TextureKind::FLAT; // CUBE: an importer's exported cube map, else decided at process
		bool lightmap = false; // an importer's own lightmap: RGBE, linear, the graph isn't baked
		uint8_t filter = 0xFF; // its source's own filter (a glTF sampler's), limen::renderer::TextureFilter; 0xFF: none
		limen::renderer::TextureDesc desc; // decided at process and kept so a streamed or restarted upload matches
		limen::renderer::TextureId texture = 0; // the backend's
		// the plain image when `data` holds the Dreamcast layout: for renderers that don't draw that layout, and exports
		pod::StreamRegion full;
		size_t fullFormat = 0;
	};
}

namespace pod {
	struct AnimationStream {
		struct SamplerStream {
			pod::StreamRegion inputs;
			pod::StreamRegion outputs;
		};
		limen::stl::vector<SamplerStream> samplers;
	};

	struct MeshStream {
		limen::stl::vector<pod::StreamRegion> buffers;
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