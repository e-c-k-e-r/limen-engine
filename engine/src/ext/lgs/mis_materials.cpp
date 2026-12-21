#if UF_USE_LGS
#include "mis_internal.h"
#include <cstdlib>

namespace impl {
	bool readTexture( const FileDatabase& fileDatabase, const uf::stl::vector<uf::stl::string>& families, Palettes& palettes, const uf::stl::string& name, uf::Image& image, uf::stl::string* path ) {
		uf::stl::vector<uint8_t> buffer;
		bool loaded = false;
		uf::stl::string family = "";
		// the file is the name before an @; after it, the model's alpha and glow, see `loadMm`
		const uf::stl::string fileName = name.substr( 0, name.find('@') );
		uf::stl::string texName = fileName;

		size_t slashPos = fileName.find('/');
		if ( slashPos != uf::stl::string::npos ) {
			family = fileName.substr(0, slashPos);
			texName = fileName.substr(slashPos + 1);
		}

		uf::stl::string targetPath = "";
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
			if ( dot != uf::stl::string::npos && fileDatabase.count(texName.substr(0, dot)) ) targetPath = fileDatabase.at(texName.substr(0, dot));
		}
		if ( path ) *path = targetPath;

		if ( !targetPath.empty() && uf::io::readAsBuffer( buffer, targetPath ) ) {
			uf::stl::string lowerTarget = targetPath;
			std::transform(lowerTarget.begin(), lowerTarget.end(), lowerTarget.begin(), ::tolower);

			if ( lowerTarget.ends_with(".pcx") ) {
				if ( !family.empty() ) ext::lgs::loadPalette( family, palettes[family] );
				const uint8_t* palette = (!family.empty() && !palettes[family].empty()) ? palettes[family].data() : nullptr;
				if ( !ext::lgs::loadPcx( image, buffer, palette ) ) {
					UF_MSG_ERROR("Failed to load PCX: {}", targetPath);
				} else {
					loaded = true;
				}
			} else if ( uf::image::open(image, buffer, targetPath ) ) {
				loaded = true;
			}

			if ( loaded && lowerTarget.find("/anim/") != uf::stl::string::npos ) {
				UF_MSG_DEBUG_IN(Asset, "Animated texture found: {}", targetPath);
			}
		}
		return loaded;
	}
	void loadMaterials( uf::graph::ImportContext& import, impl::DarkContext& ctx ) {
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );
		uf::stl::vector<uint8_t> missing_pixels = { 255, 0, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 0, 255, 255 };
		uf::stl::vector<uint8_t> buffer;

		auto& model = uf::graph::ownModel( import );
		for ( const auto& matName : model.materials ) {
			auto& image = resources.images[matName].data;
			if ( !image.getPixels().empty() ) continue; // already loaded

			uf::stl::string targetPath;
			const bool loaded = impl::readTexture( ctx.fileDatabase, ctx.families, ctx.palettes, matName, image, &targetPath );
			if ( !loaded ) {
				UF_MSG_DEBUG_IN(Asset, "Could not load material: {}", matName);
				image.loadFromBuffer( missing_pixels, { 2, 2 }, 8, 4 );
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
			if ( const auto at = matName.rfind( "@a" ); at != uf::stl::string::npos ) {
				const auto e = matName.find( 'e', at + 2 );
				// cut at the `e`: strtof would read "0.39e1" as an exponent
				const float alpha = std::strtof( matName.substr( at + 2, e == uf::stl::string::npos ? uf::stl::string::npos : e - at - 2 ).c_str(), nullptr );
				const float glow = e != uf::stl::string::npos ? std::strtof( matName.c_str() + e + 1, nullptr ) : 0.0f;
				if ( alpha < 1.0f ) {
					material.modeAlpha = pod::Material::AlphaMode::BLEND;
					material.colorBase.w *= alpha;
				}
				if ( glow > 0.0f ) {
					material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
					material.colorEmissive = { glow, glow, glow, 1.0f };
				}
			}
			uf::stl::string mtlPath = targetPath;
			size_t extPos = mtlPath.find_last_of('.');
			if ( extPos != uf::stl::string::npos ) {
				mtlPath = mtlPath.substr(0, extPos) + ".mtl";
			}

			uf::stl::vector<uint8_t> mtlBuffer;
			if ( uf::io::exists( mtlPath ) && uf::io::readAsBuffer( mtlBuffer, mtlPath ) ) {
				uf::stl::string mtlText(mtlBuffer.begin(), mtlBuffer.end());
				std::transform(mtlText.begin(), mtlText.end(), mtlText.begin(), ::tolower);

				UF_MSG_DEBUG_IN(Asset, "Found NewDark MTL for: {}: {}", matName, mtlText);
			}
		}
	}

	void processMaterials( uf::graph::ImportContext& import, impl::DarkContext& ctx ) {
		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );

		uf::stl::unordered_set<uf::stl::string> updated;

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

			// Check if this node is a light (for tinting emissives)
			const auto& name = uf::graph::nameOf( import, nodeID );
			const uf::stl::vector<const uf::description::Description*> layers{ &uf::graph::builderOf( import, nodeID ).description() };
			pod::Vector3f lightColor = { 1, 1, 1 };
			float lightPower = 0.0f;
			const bool hasLight = uf::description::read( layers, "light.power", lightPower );
			uf::description::read( layers, "light.color", lightColor );

			// Iterate primitives for materials
			auto& primitives = resources.primitives.map[model.primitives[node.mesh]];
			for ( auto& primitive : primitives ) {
				auto materialID = primitive.instance.materialID;
				if ( !(0 <= materialID && materialID <= model.materials.size()) ) continue;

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
					UF_MSG_DEBUG_IN(Asset, "node={}, material={}, alpha={}", name, materialName, alpha);
				}

				// Apply Emissive (SelfIllum or Unlit)
				if ( selfIllum > 0.0f || unlit ) {
					material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
					float glow = (selfIllum > 0.0f) ? selfIllum : 1.0f;

					if ( hasLight ) {
						material.colorEmissive = lightColor * (lightPower * glow);
					} else {
						material.colorEmissive = { glow, glow, glow, 1.0f };
					}
					UF_MSG_DEBUG_IN(Asset, "node={}, material={}, emissive={}", name, materialName, uf::vector::toString(material.colorEmissive));
				}
			}
		}
	}
}

#endif
