// a material as an asset of its own, readMaterial and writeMaterial in graph.h, and an image in the Dreamcast's format
#include <uf/engine/graph/graph.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/io/file.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/serialize/serializer.h>
#if UF_USE_DC_TEXCONV
	#include <uf/ext/texconv/texconv.h>
#endif

#include <cmath>

namespace {
	const char* MASK_NAMES[] = { "none", "mask.r", "mask.g", "mask.b", "mask.a", "albedo.a", "normal.a" };
	bool isImage( const uf::stl::string& path ) {
		const auto extension = uf::string::lowercase( uf::io::extension( path, -1 ) );
		return extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga" || extension == "dtex";
	}
}

const uf::stl::vector<uf::graph::MaterialTexture>& uf::graph::materialTextures() {
	using U = uf::renderer::TextureUsage;
	static const uf::stl::vector<MaterialTexture> textures = {
		{ "albedo", &pod::Material::indexAlbedo, U::COLOR },
		{ "normal", &pod::Material::indexNormal, U::DATA },
		{ "emissive", &pod::Material::indexEmissive, U::DATA }, // (a glow the PVR and GL never draw)
		{ "occlusion", &pod::Material::indexOcclusion, U::DATA },
		{ "metallicRoughness", &pod::Material::indexMetallicRoughness, U::DATA },
		{ "transmission", &pod::Material::indexTransmission, U::DATA },
		{ "mask", &pod::Material::indexMask, U::DATA },
		{ "blendAlbedo", &pod::Material::indexBlendAlbedo, U::COLOR },
		{ "blendNormal", &pod::Material::indexBlendNormal, U::DATA },
	};
	return textures;
}
const uf::stl::vector<uf::graph::MaterialMask>& uf::graph::materialMasks() {
	static const uf::stl::vector<MaterialMask> masks = {
		{ "blend", &pod::Material::maskBlend },
		{ "tint", &pod::Material::maskTint },
		{ "reflection", &pod::Material::maskReflection },
		{ "glow", &pod::Material::maskGlow },
	};
	return masks;
}
const char* uf::graph::maskName( int32_t from ) { return from >= 0 && from < (int32_t) std::size( ::MASK_NAMES ) ? ::MASK_NAMES[from] : "none"; }
int32_t uf::graph::maskFrom( const uf::stl::string& name ) {
	for ( int32_t i = 0; i < (int32_t) std::size( ::MASK_NAMES ); ++i ) if ( name == ::MASK_NAMES[i] ) return i;
	return -1;
}

bool uf::graph::readMaterial( const uf::stl::string& path, pod::Material& material, uf::stl::vector<MaterialSlot>& found ) {
	found.clear();
	// a bare image: white, rough, with it as its albedo
	if ( ::isImage( path ) ) {
		if ( !uf::io::exists( path ) ) return false;
		material = pod::Material{};
		material.colorBase = { 1, 1, 1, 1 };
		material.indexAlbedo = 0;
		found.emplace_back( MaterialSlot{ "albedo", path, "", "", &pod::Material::indexAlbedo } );
		return true;
	}

	uf::stl::vector<uint8_t> bytes;
	if ( !uf::io::exists( path + "/material.bin" ) || !uf::io::readAsBuffer( bytes, path + "/material.bin" ) ) return false;
	const auto materials = uf::graph::unpackMaterials( bytes.data(), bytes.size(), 1 );
	if ( materials.size() != 1 ) return false;
	material = materials.front();

	uf::pack::Manifest manifest;
	uf::pack::manifestOf( path, manifest );
	const auto dtexOf = [&]( const uf::stl::string& slot ) {
		for ( const auto& entry : manifest.dtex ) if ( entry.starts_with( slot + ":" ) ) return entry.substr( slot.size() + 1 );
		return uf::stl::string( "ARGB4444" );
	};
	for ( const auto& slot : uf::graph::materialTextures() ) {
		material.*slot.index = -1;
		MaterialSlot texture{ slot.name, path + "/" + slot.name + ".png", "", "", slot.index };
		if ( !uf::io::exists( texture.filename ) ) continue;
		const uf::stl::string dtex = path + "/" + slot.name + ".dtex.png";
		if ( uf::io::exists( dtex ) ) {
			texture.dtex = dtex;
			texture.dtexFormat = dtexOf( slot.name );
		}
		material.*slot.index = 0; // the reader sets which of the graph's textures it is
		found.emplace_back( texture );
	}
	return true;
}

pod::Vector2f uf::graph::materialSize( const uf::stl::string& path ) {
	pod::Vector2f size = { 1, 1 };
	uf::pack::Manifest manifest;
	if ( path.empty() || ::isImage( path ) || !uf::pack::manifestOf( path, manifest ) ) return size;
	size = manifest.size;
	if ( !( size.x > 0 ) ) size.x = 1; // unset or NaN: 1
	if ( !( size.y > 0 ) ) size.y = 1;
	return size;
}

bool uf::graph::rewriteMaterial( const uf::stl::string& path, const pod::Material& material ) {
	uf::pack::Reader reader;
	if ( !reader.open( path ) ) return false;
	uf::pack::Writer writer;
	pod::Material written = material;
	for ( const auto& slot : uf::graph::materialTextures() ) written.*slot.index = written.*slot.index >= 0 ? 0 : -1;
	for ( const auto& entry : reader.entries() ) {
		if ( entry.path == "material.bin" && entry.variant.empty() ) continue;
		uf::stl::vector<uint8_t> bytes;
		if ( !reader.read( entry, bytes ) ) return false;
		writer.add( entry.path, bytes, entry.format, entry.compression, entry.variant, entry.flags );
	}
	writer.add( "material.bin", &written, sizeof(written), uf::pack::Format::NATIVE );
	return writer.write( path );
}

bool uf::graph::writeMaterial( const uf::stl::string& path, const pod::Material& material, const uf::stl::vector<std::pair<uf::stl::string, const pod::Image*>>& images, const pod::Vector2f& size ) {
	uf::pack::Writer writer;
	uf::pack::Manifest manifest;
	manifest.root = "material.bin";
	manifest.size = size;

	pod::Material written = material;
	for ( const auto& slot : uf::graph::materialTextures() ) written.*slot.index = -1;
	for ( const auto& [ name, image ] : images ) {
		if ( !image ) continue;
		const uf::graph::MaterialTexture* slot = NULL;
		for ( const auto& s : uf::graph::materialTextures() ) if ( name == s.name ) slot = &s;
		if ( !slot ) continue;
		uf::stl::vector<uint8_t> png;
		uf::image::save( *image, png );
		if ( png.empty() ) continue;
		written.*slot->index = 0;
		writer.add( name + ".png", png );
		uf::stl::vector<uint8_t> dtex;
		uf::stl::string format;
		if ( uf::graph::dtexOf( *image, name, dtex, format ) ) {
			writer.add( name + ".png", dtex, uf::pack::Format::RAW, uf::pack::Compression::NONE, "dtex" );
			manifest.dtex.emplace_back( name + ":" + format );
		}
	}
	writer.add( "material.bin", &written, sizeof(written), uf::pack::Format::NATIVE );
	writer.add( "pack.json", uf::pack::bytesOf( manifest ), uf::pack::Format::NATIVE );
	return writer.write( path );
}

// the same rule as ext::texconv::dreamcast
uf::stl::string uf::graph::dtexFormatOf( const pod::Image& image, const uf::stl::string& name ) {
#if UF_USE_DC_TEXCONV
	const bool lightmap = ext::texconv::lightmapOf( image, name );
	return ext::texconv::dreamcastFormat( lightmap ? image : uf::image::scale( image, ext::texconv::dreamcastSize( image, false ), "linear" ), lightmap );
#else
	return "";
#endif
}

bool uf::graph::dtexOf( const pod::Image& image, const uf::stl::string& name, uf::stl::vector<uint8_t>& out, uf::stl::string& format ) {
#if UF_USE_DC_TEXCONV
	format = uf::graph::dtexFormatOf( image, name );
	out.clear();
	ext::texconv::save( ext::texconv::dreamcast( image, ext::texconv::lightmapOf( image, name ) ), out );
	return !out.empty();
#else
	return false;
#endif
}
