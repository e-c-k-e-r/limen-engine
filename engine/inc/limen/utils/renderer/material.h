#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <cstdint>

#undef OPAQUE

// as the shaders read them (MATERIALS, TEXTURES)
namespace pod {
	struct LIMEN_API Material {
		struct AlphaMode {
			static constexpr int32_t NONE = -1;
			static constexpr int32_t OPAQUE = 0;
			static constexpr int32_t BLEND = 1;
			static constexpr int32_t MASK = 2;
			static constexpr int32_t EMISSIVE = 3;
			static constexpr int32_t ADDITIVE = 4; // Source's $additive: added by its alpha, never darkens
		};

		struct CullMode {
			static constexpr int32_t DEFAULT = -1;
			static constexpr int32_t NONE = 0;
		};

		pod::Vector4f colorBase = { 0, 0, 0, 0 };
		pod::Vector4f colorEmissive = { 0, 0, 0, 0 };

		float factorMetallic = 0.0f;
		float factorRoughness = 1.0f;
		float factorOcclusion = 1.0f;
		float factorAlphaCutoff = 0.0f;

		int32_t indexAlbedo = -1;
		int32_t indexNormal = -1;
		int32_t indexEmissive = -1;
		int32_t indexOcclusion = -1;

		int32_t indexMetallicRoughness = -1;
		int32_t indexCubemap = -1;
		int32_t modeCull = -1;
		int32_t modeAlpha = -1;

		// KHR_materials_transmission/ior/volume, rt only; thickness 0 = thin
		float factorTransmission = 0.0f;
		float factorIor = 1.5f;
		float factorThickness = 0.0f;
		int32_t indexTransmission = -1;

		pod::Vector4f factorAbsorption = { 0, 0, 0, 0 };

		// masks: tint (object/vertex colour), reflection (cubemap), glow (emissive)
		struct Mask {
			static constexpr int32_t NONE = 0; // everywhere
			static constexpr int32_t R = 1, G = 2, B = 3, A = 4; // mask texture channel
			static constexpr int32_t ALBEDO_A = 5, NORMAL_A = 6;
		};
		int32_t indexMask = -1;
		int32_t maskTint = Mask::NONE;
		int32_t maskReflection = Mask::NONE;
		int32_t maskGlow = Mask::NONE;

		// blended toward by vertex alpha (Source's $basetexture2)
		int32_t indexBlendAlbedo = -1;
		int32_t indexBlendNormal = -1;
		int32_t maskBlend = Mask::NONE;
		// UNLIT: takes no light (Source's UnlitGeneric, Dark's unlit and wholly self-lit): shows its colour, an emissive one its glow
		// NO_PORTAL: no portal is put on it (Source's SURF_NOPORTAL faces, Portal's black walls, and its models): limen::portal::takes
		// TINTED_REFLECTION: its cube map's light added times `colorReflection`, whatever its roughness and the angle (Source's $envmap), not by its
		// Fresnel
		// DETAIL_AT_ST: its detail is read at its second coordinates (`st`) as they are, and none outside [0, 1] (Source's eyes: the iris projected
		// over the eyeball)
		struct Flags {
			static constexpr int32_t UNLIT = 1;
			static constexpr int32_t NO_PORTAL = 2;
			static constexpr int32_t TINTED_REFLECTION = 4;
			static constexpr int32_t DETAIL_AT_ST = 8;
		};
		int32_t flags = 0;
		// its detail (Source's $detail): a texture over its albedo at `factorDetailScale` times its coordinates, as much as `factorDetail`, by `modeDetail`
		struct DetailMode {
			static constexpr int32_t MOD2X = 0; // the albedo times twice it (grey leaves it)
			static constexpr int32_t ADD = 1; // added
			static constexpr int32_t OVER = 2; // over it by its alpha
			static constexpr int32_t TOWARD = 3; // toward it
			static constexpr int32_t MULTIPLY = 4; // times it (Source's UnlitTwoTexture: a screen's scanlines over its feed)
		};
		int32_t indexDetail = -1;
		float factorDetailScale = 4.0f;
		float factorDetail = 1.0f;
		int32_t modeDetail = DetailMode::MOD2X;
		// its tinted reflection (Flags::TINTED_REFLECTION): the tint, and in its alpha how far toward its square it goes (Source's $envmaptint,
		// $envmapcontrast)
		pod::Vector4f colorReflection = { 1, 1, 1, 0 };
		// the light it sends as a light source, apart from how it is drawn (Source's texture lights, lights.rad: a panel drawn as its texture
		// lights the room as its rad says): the radiance the GI's grid takes of it in place of its glow; none when black
		pod::Vector4f colorLight = { 0, 0, 0, 0 };
	};

	struct LIMEN_API Texture {
		int32_t index = -1;
		int32_t sampler = -1;
		int32_t remap = -1;
		float blend = 0;

		pod::Vector4f lerp = {0, 0, 1, 1};
	};
}

namespace limen {
	namespace renderer {
		// whether light stops at it in the GI's grid, as VRAD has it: what is translucent lets light through (a decal, a pane of glass, a blended
		// sign: any textured one stopped it, so glass walled rooms in and a decal took its wall's place), an alpha-tested or opaque surface stops it
		// (the path tracer's rtStopsAt reads each texel's alpha instead)
		inline bool stopsLight( const pod::Material& material ) {
			if ( material.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) return false;
			if ( material.modeAlpha == pod::Material::AlphaMode::BLEND ) return material.indexAlbedo < 0 && material.colorBase[3] >= 0.5f;
			if ( material.modeAlpha == pod::Material::AlphaMode::MASK && material.indexAlbedo < 0 ) return material.colorBase[3] >= ( material.factorAlphaCutoff < 0 ? -material.factorAlphaCutoff : material.factorAlphaCutoff );
			return true;
		}
	}
}
