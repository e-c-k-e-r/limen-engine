#if LIMEN_USE_VALVE
#include <limen/ext/valve/common.h>

const ext::valve::Vmt* impl::Vmts::of( const limen::stl::string& name ) {
	const auto material = name.substr( 0, name.find( '|' ) ); // (a copy's, `<material>|toggle:<name>`, `|fullbright`: its material's)
	auto found = read.find( material );
	if ( found == read.end() ) {
		ext::valve::Vmt vmt;
		const bool loaded = ext::valve::loadVmt( vmt, FMT_FORMAT( "materials/{}.vmt", material ) );
		found = read.emplace( material, loaded ? std::optional<ext::valve::Vmt>( std::move( vmt ) ) : std::nullopt ).first;
	}
	return found->second ? &*found->second : NULL;
}
pod::Vector3f impl::triple( const limen::stl::string& text ) {
	pod::Vector3f out = {};
	const char* at = text.c_str();
	for ( size_t i = 0; i < 3 && *at; ++i ) {
		while ( *at == ' ' || *at == ',' || *at == '\t' ) ++at;
		char* end = nullptr;
		out[i] = std::strtof( at, &end );
		if ( end == at ) break;
		at = end;
	}
	return out;
}

size_t impl::addMaterial( limen::graph::ImportContext& import, const limen::stl::string& name, int32_t& textureID ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );

	textureID = model.textures.size();
	size_t imageID = model.images.size();
	size_t materialID = model.materials.size();

	model.images.emplace_back(name);
	model.textures.emplace_back(name);
	model.materials.emplace_back(name);
	resources.textures[name].index = imageID;
	auto& material = resources.materials[name];
	material.colorBase = {1.0f, 1.0f, 1.0f, 1.0f};
	material.factorMetallic = 0.0f;
	material.factorRoughness = 1.0f;
	material.factorOcclusion = 1.0f;
	material.factorAlphaCutoff = 0.0f;
	material.indexNormal = -1;
	material.indexEmissive = -1;
	material.indexMetallicRoughness = -1;
	material.indexOcclusion = -1;
	material.indexCubemap = -1;
	
	return materialID;
}
#endif