#if LIMEN_USE_LGS
#include "mis_internal.h"
#include <cstdlib>

namespace impl {
	bool readTexture( const FileDatabase& fileDatabase, const limen::stl::vector<limen::stl::string>& families, Palettes& palettes, const limen::stl::string& name, pod::Image& image, limen::stl::string* path ) {
		limen::stl::vector<uint8_t> buffer;
		bool loaded = false;
		limen::stl::string family = "";
		// the file is the name before an @; after it, the model's alpha and glow, see `loadMm`
		const limen::stl::string fileName = name.substr( 0, name.find('@') );
		limen::stl::string texName = fileName;

		size_t slashPos = fileName.find('/');
		if ( slashPos != limen::stl::string::npos ) {
			family = fileName.substr(0, slashPos);
			texName = fileName.substr(slashPos + 1);
		}

		limen::stl::string targetPath = "";
		if ( fileDatabase.count(fileName) ) {
			targetPath = fileDatabase.at(fileName);
		} else {
			for ( const auto& fam : families ) {
				if ( fileDatabase.count(fam + "/" + texName) ) {
					targetPath = fileDatabase.at(fam + "/" + texName);
					family = fam;
					break;
				}
			}
		}
		if ( targetPath.empty() && fileDatabase.count(texName) ) {
			targetPath = fileDatabase.at(texName);
		}
		if ( targetPath.empty() ) {
			size_t dot = texName.find_last_of('.');
			if ( dot != limen::stl::string::npos && fileDatabase.count(texName.substr(0, dot)) ) targetPath = fileDatabase.at(texName.substr(0, dot));
		}
		if ( path ) *path = targetPath;

		if ( !targetPath.empty() && limen::io::readAsBuffer( buffer, targetPath ) ) {
			limen::stl::string lowerTarget = targetPath;
			std::transform(lowerTarget.begin(), lowerTarget.end(), lowerTarget.begin(), ::tolower);

			if ( lowerTarget.ends_with(".pcx") ) {
				if ( !family.empty() ) ext::lgs::loadPalette( family, palettes[family] );
				const uint8_t* palette = (!family.empty() && !palettes[family].empty()) ? palettes[family].data() : nullptr;
				if ( !ext::lgs::loadPcx( image, buffer, palette ) ) {
					LIMEN_MSG_ERROR("Failed to load PCX: {}", targetPath);
				} else {
					loaded = true;
				}
			} else if ( limen::image::open(image, buffer, targetPath ) ) {
				loaded = true;
			}

			if ( loaded && lowerTarget.find("/anim/") != limen::stl::string::npos ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Animated texture found: {}", targetPath);
			}
		}
		return loaded;
	}
	void loadMaterials( limen::graph::ImportContext& import, impl::DarkContext& ctx ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		limen::stl::vector<uint8_t> missing_pixels = { 255, 0, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 0, 255, 255 };
		limen::stl::vector<uint8_t> buffer;

		auto& model = limen::graph::ownModel( import );
		for ( const auto& matName : model.materials ) {
			auto& image = resources.images[matName].data;
			if ( !image.pixels.empty() ) continue; // already loaded

			limen::stl::string targetPath;
			const bool loaded = impl::readTexture( ctx.fileDatabase, ctx.families, ctx.palettes, matName, image, &targetPath );
			if ( !loaded ) {
				LIMEN_MSG_DEBUG_IN(Asset, "Could not load material: {}", matName);
				limen::image::load( image, missing_pixels, { 2, 2 }, 8, 4 );
			}
			bool hasTransparency = false;
			if ( image.channels == 4 && !image.pixels.empty() ) {
				for ( size_t i = 3; i < image.pixels.size(); i += 4 ) {
					if ( image.pixels[i] == 255 ) continue;
					hasTransparency = true;
					break;
				}
			}

			size_t imageID = model.images.size();
			size_t textureID = model.textures.size();

			model.images.emplace_back( matName );
			model.textures.emplace_back( matName );
			resources.textures[matName].index = imageID;

			auto& material = resources.materials[matName];
			material.colorBase = { 1.0f, 1.0f, 1.0f, 1.0f };
			material.factorRoughness = 1.0f;
			material.factorMetallic = 0.0f;
			material.factorOcclusion = 1.0f;
			material.factorAlphaCutoff = 0.5f;
			material.indexAlbedo = textureID;
			material.indexNormal = -1;
			material.indexEmissive = -1;
			material.indexMetallicRoughness = -1;
			material.indexOcclusion = -1;
			material.indexCubemap = -1;
		/*
			if ( hasTransparency ) {
				material.modeAlpha = pod::Material::AlphaMode::MASK;
			}
		*/
			// a model material's alpha and glow from its name, `name@a0.39e1.00`: see bin.cpp
			if ( const auto at = matName.rfind( "@a" ); at != limen::stl::string::npos ) {
				const auto e = matName.find( 'e', at + 2 );
				// cut at the `e`: strtof would read "0.39e1" as an exponent
				const float alpha = std::strtof( matName.substr( at + 2, e == limen::stl::string::npos ? limen::stl::string::npos : e - at - 2 ).c_str(), nullptr );
				const float glow = e != limen::stl::string::npos ? std::strtof( matName.c_str() + e + 1, nullptr ) : 0.0f;
				if ( alpha < 1.0f ) {
					material.modeAlpha = pod::Material::AlphaMode::BLEND;
					material.colorBase.w *= alpha;
				}
				if ( glow > 0.0f ) {
					material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
					material.colorEmissive = { glow, glow, glow, 1.0f };
				}
			}
			limen::stl::string mtlPath = targetPath;
			size_t extPos = mtlPath.find_last_of('.');
			if ( extPos != limen::stl::string::npos ) {
				mtlPath = mtlPath.substr(0, extPos) + ".mtl";
			}

			limen::stl::vector<uint8_t> mtlBuffer;
			if ( limen::io::exists( mtlPath ) && limen::io::readAsBuffer( mtlBuffer, mtlPath ) ) {
				limen::stl::string mtlText(mtlBuffer.begin(), mtlBuffer.end());
				std::transform(mtlText.begin(), mtlText.end(), mtlText.begin(), ::tolower);

				LIMEN_MSG_DEBUG_IN(Asset, "Found NewDark MTL for: {}: {}", matName, mtlText);
			}
		}
	}

	void processMaterials( limen::graph::ImportContext& import, impl::DarkContext& ctx ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );

		limen::stl::unordered_set<limen::stl::string> updated;

		const auto& model = *import.model;
		for ( auto nodeID = 0; nodeID < model.nodes.size(); ++nodeID ) {
			const auto& node = model.nodes[nodeID];
			if ( !(0 <= node.mesh && node.mesh < model.meshes.size()) ) continue;

			auto object = ctx.nodeObjects.find( nodeID );
			if ( object == ctx.nodeObjects.end() ) continue;
			const auto& render = object->second.render;
			const float alpha = render.alpha, selfIllum = render.emissive;
			const bool unlit = render.unlit;

			// If this node uses standard opaque/lit rendering, no patching needed.
			if ( alpha >= 1.0f && selfIllum <= 0.0f && !unlit ) continue;

			const auto& name = limen::graph::nameOf( import, nodeID );

			// Iterate primitives for materials
			auto& primitives = resources.primitives.map[model.meshes[node.mesh]];
			for ( auto& primitive : primitives ) {
				auto materialID = primitive.instance.materialID;
				if ( !(0 <= materialID && materialID < model.materials.size()) ) continue;

				auto& materialName = model.materials[materialID];
				auto& material = resources.materials[materialName];

				if ( updated.count( materialName ) ) continue;
				updated.insert( materialName );

				// Apply Alpha
				if ( alpha < 1.0f ) {
					// Only override to BLEND if it wasn't already set to MASK (grates/fences)
					if ( material.modeAlpha != pod::Material::AlphaMode::MASK ) {
						material.modeAlpha = pod::Material::AlphaMode::BLEND;
					}
					// Multiply base color alpha
					material.colorBase.w *= alpha;
					LIMEN_MSG_DEBUG_IN(Asset, "node={}, material={}, alpha={}", name, materialName, alpha);
				}

				// Apply Emissive (SelfIllum or Unlit): white, as the game draws it; a lamp's light colours what it lights, not itself
				if ( selfIllum > 0.0f || unlit ) {
					material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
					float glow = (selfIllum > 0.0f) ? selfIllum : 1.0f;
					material.colorEmissive = { glow, glow, glow, 1.0f };
					LIMEN_MSG_DEBUG_IN(Asset, "node={}, material={}, emissive={}", name, materialName, limen::vector::toString(material.colorEmissive));
				}
			}
		}
	}
}

#endif
