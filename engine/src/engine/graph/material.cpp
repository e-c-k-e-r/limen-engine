// a material as an asset of its own (uf/engine/graph/graph.h: readMaterial, writeMaterial), and an image as the Dreamcast reads it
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
	static const uf::stl::vector<MaterialTexture> textures = {
		{ "albedo", &pod::Material::indexAlbedo },
		{ "normal", &pod::Material::indexNormal },
		{ "emissive", &pod::Material::indexEmissive },
		{ "occlusion", &pod::Material::indexOcclusion },
		{ "metallicRoughness", &pod::Material::indexMetallicRoughness },
		{ "transmission", &pod::Material::indexTransmission },
		{ "mask", &pod::Material::indexMask },
		{ "blendAlbedo", &pod::Material::indexBlendAlbedo },
		{ "blendNormal", &pod::Material::indexBlendNormal },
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

	uf::Serializer manifest;
	if ( uf::io::exists( path + "/pack.json" ) ) manifest.readFromFile( path + "/pack.json" );
	for ( const auto& slot : uf::graph::materialTextures() ) {
		material.*slot.index = -1;
		MaterialSlot made{ slot.name, path + "/" + slot.name + ".png", "", "", slot.index };
		if ( !uf::io::exists( made.filename ) ) continue;
		const uf::stl::string dtex = path + "/" + slot.name + ".dtex.png";
		if ( uf::io::exists( dtex ) ) {
			made.dtex = dtex;
			made.dtexFormat = manifest["slots"][slot.name]["dtex"].as<uf::stl::string>( "ARGB4444" );
		}
		material.*slot.index = 0; // (which texture of the graph's it is is the reader's to say)
		found.emplace_back( made );
	}
	return true;
}

pod::Vector2f uf::graph::materialSize( const uf::stl::string& path ) {
	pod::Vector2f size = { 1, 1 };
	if ( path.empty() || ::isImage( path ) || !uf::io::exists( path + "/pack.json" ) ) return size;
	uf::Serializer manifest;
	if ( !manifest.readFromFile( path + "/pack.json" ) || !manifest.contains( "size" ) ) return size;
	const auto& said = manifest["size"];
	if ( said.is_number() ) size.x = size.y = said.as<float>( 1.0f );
	else if ( said.is_array() && said.size() > 0 ) { size.x = said[0].as<float>( 1.0f ); size.y = said.size() > 1 ? said[1].as<float>( 1.0f ) : size.x; }
	if ( !( size.x > 0 ) ) size.x = 1; // (none, or not a size: as one that says none)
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

bool uf::graph::writeMaterial( const uf::stl::string& path, const pod::Material& material, const uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>>& images, const pod::Vector2f& size ) {
	uf::pack::Writer writer;
	uf::Serializer manifest;
	manifest["root"] = "material.bin";
	manifest["kind"] = "material";
	if ( size.x != 1 || size.y != 1 ) {
		if ( size.x == size.y ) manifest["size"] = size.x;
		else { manifest["size"].emplace_back( size.x ); manifest["size"].emplace_back( size.y ); }
	}

	pod::Material written = material;
	for ( const auto& slot : uf::graph::materialTextures() ) written.*slot.index = -1;
	for ( const auto& [ name, image ] : images ) {
		if ( !image ) continue;
		const uf::graph::MaterialTexture* slot = NULL;
		for ( const auto& s : uf::graph::materialTextures() ) if ( name == s.name ) slot = &s;
		if ( !slot ) continue;
		uf::stl::vector<uint8_t> png;
		image->save( png );
		if ( png.empty() ) continue;
		written.*slot->index = 0;
		writer.add( name + ".png", png );
		uf::stl::vector<uint8_t> dtex;
		uf::stl::string format;
		if ( uf::graph::dtexOf( *image, name, dtex, format ) ) {
			writer.add( name + ".png", dtex, uf::pack::Format::RAW, uf::pack::Compression::NONE, "dtex" );
			manifest["slots"][name]["dtex"] = format;
		}
	}
	writer.add( "material.bin", &written, sizeof(written), uf::pack::Format::NATIVE );
	const uf::stl::string text = manifest.serialize();
	writer.add( "pack.json", text.data(), text.size(), uf::pack::Format::JSON );
	return writer.write( path );
}

// (the one rule: ext::texconv::dreamcast)
uf::stl::string uf::graph::dtexFormatOf( const uf::Image& image, const uf::stl::string& name ) {
#if UF_USE_DC_TEXCONV
	const bool lightmap = ext::texconv::lightmapOf( image, name );
	return ext::texconv::dreamcastFormat( lightmap ? image : image.scale( ext::texconv::dreamcastSize( image, false ), "linear" ), lightmap );
#else
	return "";
#endif
}

bool uf::graph::dtexOf( const uf::Image& image, const uf::stl::string& name, uf::stl::vector<uint8_t>& out, uf::stl::string& format ) {
#if UF_USE_DC_TEXCONV
	format = uf::graph::dtexFormatOf( image, name );
	out.clear();
	ext::texconv::save( ext::texconv::dreamcast( image, ext::texconv::lightmapOf( image, name ) ), out );
	return !out.empty();
#else
	return false;
#endif
}
