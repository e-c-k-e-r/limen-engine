#if UF_USE_VALVE
#include <uf/ext/valve/common.h>

uf::stl::string impl::readString( std::ifstream& file ) {
	uf::stl::string str;
	char c;
	while ( file.get(c) && c != '\0' ) str += c;
	return str;
}

size_t impl::addMaterial( uf::graph::ImportContext& import, const uf::stl::string& name, int32_t& textureID ) {
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );
	auto& model = uf::graph::ownModel( import );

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

ext::json::Value impl::processValue( const uf::stl::string& v ) {
	if ( v.empty() ) return ext::json::Value(v);

	char* end = nullptr;
	long intVal = std::strtol( v.c_str(), &end, 10 );
	if ( end == v.c_str() + v.size() ) return ext::json::Value( intVal );

	float floatVal = std::strtof( v.c_str(), &end );
	if ( end == v.c_str() + v.size() ) return ext::json::Value( floatVal );

	return ext::json::Value( v );
}
#endif