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
			} else if ( limen::image::open(image, buffer, targetPath, false ) ) { // top row first, as the PCX decode and the models' uvs have it (the creatures' GIFs)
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
		for ( ; ctx.materialsMade < model.materials.size(); ++ctx.materialsMade ) {
			const auto& matName = model.materials[ctx.materialsMade];
			// its texture is the name before an @, once however many ways it is shown; a `#rrggbb` is a colour (bin.cpp)
			const limen::stl::string imageName = matName.substr( 0, matName.find( '@' ) );
			const bool colour = imageName.size() == 7 && imageName[0] == '#';

			limen::stl::string targetPath;
			int32_t textureID = -1;
			if ( !colour ) {
				if ( auto it = std::find( model.textures.begin(), model.textures.end(), imageName ); it != model.textures.end() ) {
					textureID = (int32_t) std::distance( model.textures.begin(), it );
				} else {
					auto& image = resources.images[imageName].data;
					if ( !impl::readTexture( ctx.fileDatabase, ctx.families, ctx.palettes, matName, image, &targetPath ) ) {
						LIMEN_MSG_DEBUG_IN(Asset, "Could not load material: {}", matName);
						limen::image::load( image, missing_pixels, { 2, 2 }, 8, 4 );
					}
					textureID = (int32_t) model.textures.size();
					resources.textures[imageName].index = model.images.size();
					model.images.emplace_back( imageName );
					model.textures.emplace_back( imageName );
				}
			}

			auto& material = resources.materials[matName];
			material.colorBase = { 1.0f, 1.0f, 1.0f, 1.0f };
			if ( colour ) {
				const uint32_t rgb = (uint32_t) std::strtoul( imageName.c_str() + 1, nullptr, 16 );
				const pod::Vector3f linear = limen::vector::pow( pod::Vector3f{ float( ( rgb >> 16 ) & 0xFF ), float( ( rgb >> 8 ) & 0xFF ), float( rgb & 0xFF ) } / 255.0f, 2.2f );
				material.colorBase = { linear.x, linear.y, linear.z, 1.0f };
			}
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
				// glowing in its own colours: a solid one by the emissive mode, a see-through one through its texture as its glow map (the forward pass's)
				if ( glow > 0.0f ) {
					material.colorEmissive = { glow, glow, glow, 1.0f };
					if ( alpha >= 1.0f ) material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
					else if ( colour ) material.colorEmissive = { glow * material.colorBase.x, glow * material.colorBase.y, glow * material.colorBase.z, 1.0f };
					else material.indexEmissive = textureID;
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
}

#endif
