// what a graph's description says of its parts over what its importer made of them: its nodes' deltas by their IDs, its other parts' by their places
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>
#include <uf/utils/string/ext.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
	// what is said as a number (a texture's, a mask source's, an alpha mode's), false: not one
	bool numberOf( const uf::stl::string& said, int32_t& number ) {
		char* end = nullptr;
		const long read = std::strtol( said.c_str(), &end, 10 );
		if ( said.empty() || !end || *end != '\0' ) return false;
		number = (int32_t) read;
		return true;
	}
	// a texture of a material as a delta says it: a texture's key (its texture's image), else its number
	void textureOf( int32_t& index, const uf::stl::string& said, const uf::graph::Resources& resources ) {
		if ( said.empty() ) return;
		if ( const auto found = resources.textures.map.find( said ); found != resources.textures.map.end() ) index = found->second.index;
		else ::numberOf( said, index );
	}
	// a part's delta by its place
	template<typename T> const T* partOf( const uf::stl::unordered_map<uf::stl::string, T>& parts, int32_t index ) {
		if ( index < 0 || parts.empty() ) return nullptr;
		const auto found = parts.find( FMT_FORMAT( "{}", index ) );
		return found != parts.end() ? &found->second : nullptr;
	}
}

uf::stl::string uf::graph::idOf( const uf::graph::Model& model, int32_t index ) {
	const auto& nodes = model.nodes;
	if ( index < 0 || index >= (int32_t) nodes.size() ) return "";
	const auto& node = nodes[index];
	return node.description ? node.description->id.text() : uf::stl::string(); // (as its model was described: none where another said it first)
}
uint64_t uf::graph::keyOf( const uf::graph::Model& model, int32_t index ) {
	const auto& nodes = model.nodes;
	const auto* description = 0 <= index && index < (int32_t) nodes.size() ? nodes[index].description.get() : nullptr;
	return description && description->id.valid() ? description->id.key() : uf::description::Id{ uf::description::Id::NODE, (uint32_t) index }.key();
}
int32_t uf::graph::nodeOf( const uf::graph::Model& model, uint64_t key ) {
	if ( const auto found = model.nodeIds.find( key ); found != model.nodeIds.end() && uf::graph::keyOf( model, found->second ) == key ) return found->second;
	const int32_t place = ( key >> 32 ) == uf::description::Id::NODE ? (int32_t) ( key & 0xFFFFFFFFu ) : -1; // (one with none: its place)
	if ( 0 <= place && place < (int32_t) model.nodes.size() && uf::graph::keyOf( model, place ) == key ) return place;
	for ( size_t i = 0; i < model.nodes.size(); ++i ) if ( uf::graph::keyOf( model, (int32_t) i ) == key ) return (int32_t) i; // (not described, or moved since)
	return -1;
}
int32_t uf::graph::nodeOf( const uf::graph::Model& model, const uf::stl::string& id ) {
	if ( id.empty() ) return -1;
	const auto scan = [&]() -> int32_t {
		for ( size_t i = 0; i < model.nodes.size(); ++i ) if ( uf::graph::idOf( model, (int32_t) i ) == id ) return (int32_t) i;
		return -1;
	};
	if ( model.nodeIds.empty() ) return scan(); // (not described: a model made in code)
	const auto key = uf::description::Id::of( id );
	const auto found = key.valid() ? model.nodeIds.find( key.key() ) : model.nodeIds.end();
	if ( found == model.nodeIds.end() ) return -1;
	return uf::graph::idOf( model, found->second ) == id ? found->second : scan(); // (moved since it was described)
}

uf::stl::vector<std::shared_ptr<const uf::description::Description>> uf::graph::deltasOf( const uf::Object& root, int32_t index ) {
	uf::stl::vector<std::shared_ptr<const uf::description::Description>> out;
	const auto& nodes = uf::graph::modelOf( root ).nodes;
	if ( index < 0 || index >= (int32_t) nodes.size() ) return out;
	const auto& node = nodes[index];
	if ( !node.description || !node.description->id.valid() ) return out;
	const auto& id = node.description->id;
	if ( const auto* origin = uf::description::originOf( root ) ) for ( const auto& layer : origin->shared() ) if ( layer ) if ( const auto* delta = layer->delta( id ) ) out.emplace_back( layer, delta ); // (held by what holds its layer)
	if ( const auto* deltas = root.getComponentPointer<uf::graph::Deltas>() ) if ( const auto found = deltas->nodes.find( id.text() ); found != deltas->nodes.end() && found->second ) out.emplace_back( found->second );
	return out;
}

const uf::graph::Importer::Material* uf::graph::materialDeltaOf( const uf::graph::ImportContext& import, int32_t index ) { return ::partOf( import.importer.parts.materials, index ); }
const uf::graph::Importer::Mesh* uf::graph::meshDeltaOf( const uf::graph::ImportContext& import, int32_t index ) { return ::partOf( import.importer.parts.meshes, index ); }
const uf::graph::Importer::Image* uf::graph::imageDeltaOf( const uf::graph::ImportContext& import, int32_t index ) { return ::partOf( import.importer.parts.images, index ); }

void uf::graph::applyMaterial( pod::Material& material, const uf::graph::Importer::Material& delta, const uf::graph::Resources& resources ) {
	for ( size_t i = 0; i < 4; ++i ) {
		if ( !std::isnan( delta.base[i] ) ) material.colorBase[i] = delta.base[i];
		if ( !std::isnan( delta.emissive[i] ) ) material.colorEmissive[i] = delta.emissive[i];
		if ( i < 3 && !std::isnan( delta.absorption[i] ) ) material.factorAbsorption[i] = delta.absorption[i];
	}
	const auto factor = []( float& field, float said ) { if ( !std::isnan( said ) ) field = said; };
	factor( material.factorMetallic, delta.metallic );
	factor( material.factorRoughness, delta.roughness );
	factor( material.factorOcclusion, delta.occlusion );
	factor( material.factorAlphaCutoff, delta.alphaCutoff );
	factor( material.factorTransmission, delta.transmission );
	factor( material.factorIor, delta.ior );
	factor( material.factorThickness, delta.thickness );
	// (a texture by its slot's name, iAlbedo ... iMask; a mask by its effect's, mTint ...: what its table says them by)
	const auto& table = uf::graph::Importer::Material::properties();
	const auto said = [&]( const char* prefix, const char* name ) -> const uf::stl::string& {
		static const uf::stl::string none;
		uf::stl::string key = uf::stl::string( prefix ) + name;
		key[1] = (char) std::toupper( (unsigned char) key[1] );
		const auto* property = table.find( key );
		return property ? *(const uf::stl::string*) property->in( &delta ) : none;
	};
	for ( const auto& field : uf::graph::materialTextures() ) ::textureOf( material.*field.index, said( "i", field.name ), resources );
	for ( const auto& mask : uf::graph::materialMasks() ) {
		const auto& value = said( "m", mask.name );
		if ( value.empty() ) continue;
		int32_t from = uf::graph::maskFrom( value );
		if ( from >= 0 || ::numberOf( value, from ) ) material.*mask.from = from;
		else UF_MSG_WARNING( "Invalid mask source: {}", value );
	}
	if ( !delta.alpha.empty() ) {
		const auto mode = uf::string::lowercase( delta.alpha );
		int32_t number = 0;
		if ( mode == "opaque" ) material.modeAlpha = pod::Material::AlphaMode::OPAQUE;
		else if ( mode == "blend" ) material.modeAlpha = pod::Material::AlphaMode::BLEND;
		else if ( mode == "mask" ) material.modeAlpha = pod::Material::AlphaMode::MASK;
		else if ( mode == "emissive" ) material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
		else if ( mode == "additive" ) material.modeAlpha = pod::Material::AlphaMode::ADDITIVE;
		else if ( ::numberOf( mode, number ) ) material.modeAlpha = (decltype( material.modeAlpha )) number;
		else UF_MSG_WARNING( "Invalid AlphaMode enum string specified: {}", mode );
	}
}

const uf::property::Table& uf::graph::Importer::Material::properties() {
	using Self = uf::graph::Importer::Material;
	static const auto table = uf::property::table<Self>( "material", {
		UF_PROPERTY( base, "base", "base colour" ), UF_PROPERTY( emissive, "emissive", "emissive colour" ), UF_PROPERTY( absorption, "absorption", "absorption per metre" ),
		UF_PROPERTY( metallic, "fMetallic", "metallic" ), UF_PROPERTY( roughness, "fRoughness", "roughness" ), UF_PROPERTY( occlusion, "fOcclusion", "occlusion" ),
		UF_PROPERTY( alphaCutoff, "fAlphaCutoff", "alpha cutoff" ), UF_PROPERTY( transmission, "fTransmission", "transmission" ), UF_PROPERTY( ior, "fIor", "index of refraction" ),
		UF_PROPERTY( thickness, "fThickness", "thickness" ),
		UF_PROPERTY( albedo, "iAlbedo", "albedo texture: key or number" ), UF_PROPERTY( normal, "iNormal", "normal texture" ), UF_PROPERTY( emissiveTexture, "iEmissive", "emissive texture" ),
		UF_PROPERTY( occlusionTexture, "iOcclusion", "occlusion texture" ), UF_PROPERTY( metallicRoughness, "iMetallicRoughness", "metallic-roughness texture" ),
		UF_PROPERTY( transmissionTexture, "iTransmission", "transmission texture" ), UF_PROPERTY( mask, "iMask", "mask texture" ),
		UF_PROPERTY( blendAlbedo, "iBlendAlbedo", "blend albedo texture" ), UF_PROPERTY( blendNormal, "iBlendNormal", "blend normal texture" ),
		UF_PROPERTY( blend, "mBlend", "blend mask source" ), UF_PROPERTY( tint, "mTint", "tint mask source" ), UF_PROPERTY( reflection, "mReflection", "reflection mask source" ),
		UF_PROPERTY( glow, "mGlow", "glow mask source" ), UF_PROPERTY( alpha, "modeAlpha", "alpha mode (opaque, blend, mask, emissive, additive)" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Importer::Mesh::properties() {
	using Self = uf::graph::Importer::Mesh;
	static const auto table = uf::property::table<Self>( "mesh", {
		UF_PROPERTY( unwrap, "unwrap", "unwrapped for its lightmap" ),
		UF_PROPERTY( optimize.enabled, "optimize.enabled", "optimized; auto = its importer's" ), UF_PROPERTY( optimize.level, "optimize.level", "level" ),
		UF_PROPERTY( optimize.simplify, "optimize.simplify", "triangles kept" ), UF_PROPERTY( optimize.print, "optimize.print", "print" ),
		UF_PROPERTY( optimize.indicesOnly, "optimize.indicesOnly", "indices only" ), UF_PROPERTY( optimize.lods, "optimize.lods", "make LODs" ),
		UF_PROPERTY( lightmapScale, "lightmap scale", "lightmap texels to the rest's" ),
		UF_PROPERTY( grid.size, "grid.size", "grid cells along x, y, z; 0 = its graph's" ), UF_PROPERTY( grid.epsilon, "grid.epsilon", "grid snap" ),
		UF_PROPERTY( grid.print, "grid.print", "print the cut" ), UF_PROPERTY( grid.clip, "grid.clip", "clip to cells" ), UF_PROPERTY( grid.cleanup, "grid.cleanup", "clean up" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Importer::Image::properties() {
	using Self = uf::graph::Importer::Image;
	using Filter = uf::renderer::TextureFilter;
	static const auto table = uf::property::table<Self>( "image", {
		UF_PROPERTY( filter, "filter", "filter; none = its graph's" ).named( { { "linear", (int64_t) Filter::LINEAR }, { "nearest", (int64_t) Filter::NEAREST } } ),
	} );
	return table;
}

void uf::graph::describeWorld( uf::graph::ImportContext& graph, const pod::Node& node ) {
	uf::graph::builderOf( graph, node ).set( "physics.type", uf::stl::string( "mesh" ) ).set( "physics.mass", 0.0f );
}
