#if LIMEN_USE_LGS
#include "mis_internal.h"
#include <limen/engine/sound/sound.h>
#include <limen/utils/string/ext.h>
#include <cstdlib>

namespace impl {
	namespace {
		// where a texture is: its file and the family whose palette a PCX of it without its own is read in
		bool findTexture( const FileDatabase& fileDatabase, const limen::stl::vector<limen::stl::string>& families, const limen::stl::string& name, limen::stl::string& targetPath, limen::stl::string& family ) {
			// the file is the name before an @; after it, the model's alpha and glow, see `loadMm`
			const limen::stl::string fileName = name.substr( 0, name.find('@') );
			limen::stl::string texName = fileName;
			family = "";
			targetPath = "";

			size_t slashPos = fileName.find('/');
			if ( slashPos != limen::stl::string::npos ) {
				family = fileName.substr(0, slashPos);
				texName = fileName.substr(slashPos + 1);
			}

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
			return !targetPath.empty();
		}
		bool decodeTexture( const limen::stl::string& targetPath, const limen::stl::string& family, Palettes& palettes, pod::Image& image ) {
			limen::stl::vector<uint8_t> buffer;
			if ( !limen::io::readAsBuffer( buffer, targetPath ) ) return false;
			if ( limen::string::lowercase( targetPath ).ends_with(".pcx") ) {
				if ( !family.empty() ) ext::lgs::loadPalette( family, palettes[family] );
				const uint8_t* palette = (!family.empty() && !palettes[family].empty()) ? palettes[family].data() : nullptr;
				if ( ext::lgs::loadPcx( image, buffer, palette ) ) return true;
				LIMEN_MSG_ERROR("Failed to load PCX: {}", targetPath);
				return false;
			}
			return limen::image::open(image, buffer, targetPath, false ); // top row first, as the PCX decode and the models' uvs have it (the creatures' GIFs)
		}
		// the game's texture object `t_fam/<family>/<name>`, 0 none
		int32_t textureObject( impl::DarkContext& ctx, const limen::stl::string& name ) {
			if ( ctx.textureObjects.empty() ) for ( const auto& [ id, symbol ] : ctx.archetypes ) if ( symbol.starts_with( "t_" ) ) ctx.textureObjects[limen::string::lowercase( symbol )] = id;
			auto it = ctx.textureObjects.find( limen::string::lowercase( name ) );
			return it != ctx.textureObjects.end() ? it->second : 0;
		}
		// its frames beside it, `<name>_1`, `<name>_2`... (a model's `<name>_` has `<name>_1`...), each its texture object's AnimTex long, else
		// 250 ms (NewDark's default `ani_rate`): a texture animation of its graph
		void animateFrames( limen::graph::ImportContext& import, impl::DarkContext& ctx, const limen::stl::string& imageName, const limen::stl::string& targetPath, const limen::stl::string& family ) {
			const size_t slash = targetPath.find_last_of( '/' ), dot = targetPath.find_last_of( '.' );
			if ( slash == limen::stl::string::npos || dot == limen::stl::string::npos || dot < slash ) return;
			limen::stl::string stem = limen::string::lowercase( targetPath.substr( slash + 1, dot - slash - 1 ) );
			if ( stem.ends_with( '_' ) ) stem.pop_back();
			const auto directory = targetPath.substr( 0, slash + 1 ), extension = limen::string::lowercase( targetPath.substr( dot ) );
			const auto prefix = imageName.substr( 0, imageName.find_last_of( '/' ) + 1 ); // its family, if it has one

			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
			auto& model = limen::graph::ownModel( import );
			limen::graph::TextureAnimation animation;
			animation.texture = imageName;
			animation.frames = { imageName };
			for ( size_t k = 1; k < 100; ++k ) { // NewDark's most: 99
				const auto file = FMT_FORMAT( "{}{}_{}{}", directory, stem, k, extension );
				if ( !limen::io::exists( file ) ) break;
				const auto key = FMT_FORMAT( "{}{}_{}", prefix, stem, k );
				if ( std::find( model.images.begin(), model.images.end(), key ) == model.images.end() ) {
					pod::Image image;
					if ( !decodeTexture( file, family, ctx.palettes, image ) ) break;
					resources.images[key].data = std::move( image );
					model.images.emplace_back( key );
				}
				animation.frames.emplace_back( key );
			}
			if ( animation.frames.size() < 2 ) return;
			impl::PropertyAnimTex rate{ 250, 1 };
			if ( const int32_t object = family.empty() ? 0 : textureObject( ctx, "t_fam/" + family + "/" + stem ) ) ctx.findInheritedProperty( object, ctx.properties.animTex, rate ); // (the family it was found in)
			animation.seconds = ( rate.rate > 0 ? rate.rate : 250 ) / 1000.0f;
			animation.mode = rate.flags & 1 ? limen::graph::TextureAnimation::LOOP : limen::graph::TextureAnimation::BOUNCE;
			ctx.animations.emplace_back( std::move( animation ) );
		}
	}
	bool readTexture( const FileDatabase& fileDatabase, const limen::stl::vector<limen::stl::string>& families, Palettes& palettes, const limen::stl::string& name, pod::Image& image, limen::stl::string* path ) {
		limen::stl::string targetPath, family;
		const bool found = findTexture( fileDatabase, families, name, targetPath, family );
		if ( path ) *path = targetPath;
		return found && decodeTexture( targetPath, family, palettes, image );
	}
	void loadSky( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		// FAMILY: a name's size, their count, then the names; the first the sky's
		limen::stl::reader reader( ctx.buffer, item.start(), item.len() );
		const auto* size = reader.read<uint32_t>();
		const auto* count = reader.read<uint32_t>();
		if ( !size || !count || *count == 0 || *size == 0 ) return;
		const char* name = reader.read< char >( *size );
		if ( !name ) return;
		const auto sky = limen::string::lowercase( limen::stl::string( name, strnlen( name, *size ) ) );
		if ( sky.empty() || sky == "null" ) return;

		// the cube's +x -x +y -y +z -z are east, west, top, bottom, north, south (Dark's +x -x +z -z +y -y); the top turned a quarter anticlockwise and
		// the bottom clockwise: NewDark's cube map of an old sky's faces has them so, turned half round about the up axis for ours
		static const char faces[6] = { 'e', 'w', 't', 'b', 'n', 's' };
		static const int turns[6] = { 0, 0, -1, 1, 0, 0 };
		pod::Image images[6];
		uint32_t extent = 0;
		for ( size_t i = 0; i < 6; ++i ) {
			if ( !impl::readTexture( ctx.fileDatabase, ctx.families, ctx.palettes, FMT_FORMAT( "skyhw/{}{}", sky, faces[i] ), images[i] ) || images[i].size.x == 0 || images[i].size.y == 0 || images[i].channels != 4 ) {
				LIMEN_MSG_WARNING( "Sky `{}` of the mission is not there: skyhw/{}{}, using the scene's", sky, sky, faces[i] );
				return;
			}
			extent = std::max( extent, std::max( images[i].size.x, images[i].size.y ) );
		}
		limen::stl::vector<uint8_t> pixels( (size_t) extent * extent * 6 * 4, 255 );
		for ( size_t layer = 0; layer < 6; ++layer ) {
			const auto& face = images[layer];
			for ( uint32_t j = 0; j < extent; ++j ) for ( uint32_t i = 0; i < extent; ++i ) {
				uint32_t x = i, y = j;
				if ( turns[layer] < 0 ) { x = extent - 1 - j; y = i; }
				else if ( turns[layer] > 0 ) { x = j; y = extent - 1 - i; }
				x = x * face.size.x / extent; y = y * face.size.y / extent;
				const uint8_t* from = &face.pixels[( (size_t) y * face.size.x + x ) * 4];
				uint8_t* to = &pixels[( ( layer * extent + j ) * extent + i ) * 4];
				to[0] = from[0]; to[1] = from[1]; to[2] = from[2]; // (not its alpha: the palette's first colour is see-through, the sky is not)
			}
		}
		const auto key = "skyhw/" + sky;
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& model = limen::graph::ownModel( import );
		auto& entry = resources.images[key];
		limen::image::load( entry.data, pixels, { extent, extent * 6 }, 8, 4 );
		entry.kind = limen::renderer::TextureKind::CUBE;
		if ( std::find( model.images.begin(), model.images.end(), key ) == model.images.end() ) model.images.emplace_back( key );
		limen::graph::builderOf( import ).set( "sky.image", key );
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
			auto& material = resources.materials[matName];
			// the sky's polygons: not drawn, the sky behind them seen through them (kept: they are walls)
			if ( matName == impl::SKY_MATERIAL ) {
				material = {};
				material.colorBase = { 1.0f, 1.0f, 1.0f, 0.0f };
				material.modeAlpha = pod::Material::AlphaMode::MASK;
				material.factorAlphaCutoff = 1.0f;
				continue;
			}

			limen::stl::string targetPath;
			int32_t textureID = -1;
			if ( !colour ) {
				if ( auto it = std::find( model.textures.begin(), model.textures.end(), imageName ); it != model.textures.end() ) {
					textureID = (int32_t) std::distance( model.textures.begin(), it );
				} else {
					auto& image = resources.images[imageName].data;
					limen::stl::string family;
					if ( !findTexture( ctx.fileDatabase, ctx.families, matName, targetPath, family ) || !decodeTexture( targetPath, family, ctx.palettes, image ) ) {
						LIMEN_MSG_DEBUG_IN(Asset, "Could not load material: {}", matName);
						limen::image::load( image, missing_pixels, { 2, 2 }, 8, 4 );
					} else if ( imageName.find( '/' ) != limen::stl::string::npos || imageName.ends_with( '_' ) ) {
						// (a world texture, of a family, with any frames beside it; a model's only where it names itself `<name>_`: one naming
						// `green` keeps its own, though `green_1` is beside it, anim_txt.c's ectsAnimTxtCheckLoad)
						animateFrames( import, ctx, imageName, targetPath, family );
					}
					textureID = (int32_t) model.textures.size();
					resources.textures[imageName].index = model.images.size();
					model.images.emplace_back( imageName );
					model.textures.emplace_back( imageName );
				}
			}
			// what it sounds stepped on: its texture object's Material Tags (Material Metal), the footsteps of that (processSchema)
			if ( !colour && imageName.find( '/' ) != limen::stl::string::npos ) {
				limen::stl::string where, family;
				if ( findTexture( ctx.fileDatabase, ctx.families, matName, where, family ) && !family.empty() ) {
					const auto stem = imageName.substr( imageName.find_last_of( '/' ) + 1 );
					limen::stl::string tags;
					if ( const int32_t object = textureObject( ctx, "t_fam/" + family + "/" + stem ); object && ctx.findInheritedProperty( object, ctx.properties.materialTag, tags ) ) {
						for ( const auto& [ key, value ] : limen::sound::tagsOf( tags ) ) if ( key == "material" && !value.empty() ) { limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial[matName] = value; break; }
					}
				}
			}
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
				// all of a glow (RenderType unlit, a whole SelfIllum) is as bright as the game draws it whatever lights it: unlit, a see-through one shown as its colour
				if ( glow > 0.0f ) {
					material.colorEmissive = { glow, glow, glow, 1.0f };
					if ( alpha >= 1.0f ) material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
					else if ( glow >= 1.0f ) material.colorEmissive = {};
					else if ( colour ) material.colorEmissive = { glow * material.colorBase.x, glow * material.colorBase.y, glow * material.colorBase.z, 1.0f };
					else material.indexEmissive = textureID;
					if ( glow >= 1.0f ) material.flags |= pod::Material::Flags::UNLIT;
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
