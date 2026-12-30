// a material as an asset of its own, readMaterial and writeMaterial in graph.h, and an image in the Dreamcast's format
#include <limen/engine/graph/graph.h>
#include <limen/engine/asset/pack.h>
#include <limen/utils/io/file.h>
#include <limen/utils/string/ext.h>
#include <limen/ext/json/json.h>
#if LIMEN_USE_DC_TEXCONV
	#include <limen/ext/texconv/texconv.h>
#endif

#include <cmath>

namespace {
	const char* MASK_NAMES[] = { "none", "mask.r", "mask.g", "mask.b", "mask.a", "albedo.a", "normal.a" };
	bool isImage( const limen::stl::string& path ) {
		const auto extension = limen::string::lowercase( limen::io::extension( path, -1 ) );
		return extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga" || extension == "dtex";
	}
}

const limen::stl::vector<limen::graph::MaterialTexture>& limen::graph::materialTextures() {
	using U = limen::renderer::TextureUsage;
	static const limen::stl::vector<MaterialTexture> textures = {
		{ "albedo", &pod::Material::indexAlbedo, U::COLOR },
		{ "normal", &pod::Material::indexNormal, U::DATA },
		{ "emissive", &pod::Material::indexEmissive, U::DATA }, // (a glow the PVR and GL never draw)
		{ "occlusion", &pod::Material::indexOcclusion, U::DATA },
		{ "metallicRoughness", &pod::Material::indexMetallicRoughness, U::DATA },
		{ "transmission", &pod::Material::indexTransmission, U::DATA },
		{ "mask", &pod::Material::indexMask, U::DATA },
		{ "blendAlbedo", &pod::Material::indexBlendAlbedo, U::COLOR },
		{ "blendNormal", &pod::Material::indexBlendNormal, U::DATA },
		{ "detail", &pod::Material::indexDetail, U::DATA }, // (read as it is: Source's mod2x takes its grey as no change)
	};
	return textures;
}
const limen::stl::vector<limen::graph::MaterialMask>& limen::graph::materialMasks() {
	static const limen::stl::vector<MaterialMask> masks = {
		{ "blend", &pod::Material::maskBlend },
		{ "tint", &pod::Material::maskTint },
		{ "reflection", &pod::Material::maskReflection },
		{ "glow", &pod::Material::maskGlow },
	};
	return masks;
}
const char* limen::graph::maskName( int32_t from ) { return from >= 0 && from < (int32_t) std::size( ::MASK_NAMES ) ? ::MASK_NAMES[from] : "none"; }
int32_t limen::graph::maskFrom( const limen::stl::string& name ) {
	for ( int32_t i = 0; i < (int32_t) std::size( ::MASK_NAMES ); ++i ) if ( name == ::MASK_NAMES[i] ) return i;
	return -1;
}

bool limen::graph::readMaterial( const limen::stl::string& path, pod::Material& material, limen::stl::vector<MaterialSlot>& found ) {
	found.clear();
	// a bare image: white, rough, with it as its albedo
	if ( ::isImage( path ) ) {
		if ( !limen::io::exists( path ) ) return false;
		material = pod::Material{};
		material.colorBase = { 1, 1, 1, 1 };
		material.indexAlbedo = 0;
		found.emplace_back( MaterialSlot{ "albedo", path, "", "", &pod::Material::indexAlbedo } );
		return true;
	}

	limen::stl::vector<uint8_t> bytes;
	if ( !limen::io::exists( path + "/material.bin" ) || !limen::io::readAsBuffer( bytes, path + "/material.bin" ) ) return false;
	const auto materials = limen::graph::unpackMaterials( bytes.data(), bytes.size(), 1 );
	if ( materials.size() != 1 ) return false;
	material = materials.front();

	limen::pack::Manifest manifest;
	limen::pack::manifestOf( path, manifest );
	const auto dtexOf = [&]( const limen::stl::string& slot ) {
		for ( const auto& entry : manifest.dtex ) if ( entry.starts_with( slot + ":" ) ) return entry.substr( slot.size() + 1 );
		return limen::stl::string( "ARGB4444" );
	};
	for ( const auto& slot : limen::graph::materialTextures() ) {
		material.*slot.index = -1;
		MaterialSlot texture{ slot.name, path + "/" + slot.name + ".png", "", "", slot.index };
		if ( !limen::io::exists( texture.filename ) ) continue;
		const limen::stl::string dtex = path + "/" + slot.name + ".dtex.png";
		if ( limen::io::exists( dtex ) ) {
			texture.dtex = dtex;
			texture.dtexFormat = dtexOf( slot.name );
		}
		material.*slot.index = 0; // the reader sets which of the graph's textures it is
		found.emplace_back( texture );
	}
	return true;
}

pod::Vector2f limen::graph::materialSize( const limen::stl::string& path ) {
	pod::Vector2f size = { 1, 1 };
	limen::pack::Manifest manifest;
	if ( path.empty() || ::isImage( path ) || !limen::pack::manifestOf( path, manifest ) ) return size;
	size = manifest.size;
	if ( !( size.x > 0 ) ) size.x = 1; // unset or NaN: 1
	if ( !( size.y > 0 ) ) size.y = 1;
	return size;
}

bool limen::graph::rewriteMaterial( const limen::stl::string& path, const pod::Material& material ) {
	limen::pack::Reader reader;
	if ( !reader.open( path ) ) return false;
	limen::pack::Writer writer;
	pod::Material written = material;
	for ( const auto& slot : limen::graph::materialTextures() ) written.*slot.index = written.*slot.index >= 0 ? 0 : -1;
	for ( const auto& entry : reader.entries() ) {
		if ( entry.path == "material.bin" && entry.variant.empty() ) continue;
		limen::stl::vector<uint8_t> bytes;
		if ( !reader.read( entry, bytes ) ) return false;
		writer.add( entry.path, bytes, entry.format, entry.compression, entry.variant, entry.flags );
	}
	writer.add( "material.bin", &written, sizeof(written), limen::pack::Format::NATIVE );
	return writer.write( path );
}

bool limen::graph::writeMaterial( const limen::stl::string& path, const pod::Material& material, const limen::stl::vector<std::pair<limen::stl::string, const pod::Image*>>& images, const pod::Vector2f& size ) {
	limen::pack::Writer writer;
	limen::pack::Manifest manifest;
	manifest.root = "material.bin";
	manifest.size = size;

	pod::Material written = material;
	for ( const auto& slot : limen::graph::materialTextures() ) written.*slot.index = -1;
	for ( const auto& [ name, image ] : images ) {
		if ( !image ) continue;
		const limen::graph::MaterialTexture* slot = NULL;
		for ( const auto& s : limen::graph::materialTextures() ) if ( name == s.name ) slot = &s;
		if ( !slot ) continue;
		limen::stl::vector<uint8_t> png;
		limen::image::save( *image, png );
		if ( png.empty() ) continue;
		written.*slot->index = 0;
		writer.add( name + ".png", png );
		limen::stl::vector<uint8_t> dtex;
		limen::stl::string format;
		if ( limen::graph::dtexOf( *image, name, dtex, format ) ) {
			writer.add( name + ".png", dtex, limen::pack::Format::RAW, limen::pack::Compression::NONE, "dtex" );
			manifest.dtex.emplace_back( name + ":" + format );
		}
	}
	writer.add( "material.bin", &written, sizeof(written), limen::pack::Format::NATIVE );
	writer.add( "pack.json", limen::pack::bytesOf( manifest ), limen::pack::Format::NATIVE );
	return writer.write( path );
}

// the same rule as ext::texconv::dreamcast
limen::stl::string limen::graph::dtexFormatOf( const pod::Image& image, const limen::stl::string& name ) {
#if LIMEN_USE_DC_TEXCONV
	const bool lightmap = ext::texconv::lightmapOf( image, name );
	return ext::texconv::dreamcastFormat( lightmap ? image : limen::image::scale( image, ext::texconv::dreamcastSize( image, false ), "linear" ), lightmap );
#else
	return "";
#endif
}

bool limen::graph::dtexOf( const pod::Image& image, const limen::stl::string& name, limen::stl::vector<uint8_t>& out, limen::stl::string& format ) {
#if LIMEN_USE_DC_TEXCONV
	format = limen::graph::dtexFormatOf( image, name );
	out.clear();
	ext::texconv::save( ext::texconv::dreamcast( image, ext::texconv::lightmapOf( image, name ) ), out );
	return !out.empty();
#else
	return false;
#endif
}
