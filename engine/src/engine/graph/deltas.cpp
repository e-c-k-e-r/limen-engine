// a graph description's deltas over its imported parts: nodes' by ID, other parts' by index
#include <limen/engine/graph/graph.h>
#include <limen/engine/description/description.h>
#include <limen/utils/string/ext.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
	// a texture, mask source or alpha mode given as a number; false if not one
	bool numberOf( const limen::stl::string& text, int32_t& number ) {
		char* end = nullptr;
		const long read = std::strtol( text.c_str(), &end, 10 );
		if ( text.empty() || !end || *end != '\0' ) return false;
		number = (int32_t) read;
		return true;
	}
	// a material's texture from a delta: a texture key, else a number
	void textureOf( int32_t& index, const limen::stl::string& value, const limen::graph::Resources& resources ) {
		if ( value.empty() ) return;
		if ( const auto found = resources.textures.map.find( value ); found != resources.textures.map.end() ) index = found->second.index;
		else ::numberOf( value, index );
	}
	// a part's delta by its index
	template<typename T> const T* partOf( const limen::stl::unordered_map<limen::stl::string, T>& parts, int32_t index ) {
		if ( index < 0 || parts.empty() ) return nullptr;
		const auto found = parts.find( FMT_FORMAT( "{}", index ) );
		return found != parts.end() ? &found->second : nullptr;
	}
}

limen::stl::string limen::graph::idOf( const limen::graph::Model& model, int32_t index ) {
	const auto& nodes = model.nodes;
	if ( index < 0 || index >= (int32_t) nodes.size() ) return "";
	const auto& node = nodes[index];
	return node.description ? node.description->id.text() : limen::stl::string(); // empty where another node declared the ID first
}
uint64_t limen::graph::keyOf( const limen::graph::Model& model, int32_t index ) {
	const auto& nodes = model.nodes;
	const auto* description = 0 <= index && index < (int32_t) nodes.size() ? nodes[index].description : nullptr;
	return description && description->id.valid() ? description->id.key() : limen::description::Id{ limen::description::Id::NODE, (uint32_t) index }.key();
}
int32_t limen::graph::nodeOf( const limen::graph::Model& model, uint64_t key ) {
	if ( const auto found = model.nodeIds.find( key ); found != model.nodeIds.end() && limen::graph::keyOf( model, found->second ) == key ) return found->second;
	const int32_t place = ( key >> 32 ) == limen::description::Id::NODE ? (int32_t) ( key & 0xFFFFFFFFu ) : -1; // a node without an ID is keyed by its index
	if ( 0 <= place && place < (int32_t) model.nodes.size() && limen::graph::keyOf( model, place ) == key ) return place;
	for ( size_t i = 0; i < model.nodes.size(); ++i ) if ( limen::graph::keyOf( model, (int32_t) i ) == key ) return (int32_t) i; // not described, or moved since
	return -1;
}
int32_t limen::graph::nodeOf( const limen::graph::Model& model, const limen::stl::string& id ) {
	if ( id.empty() ) return -1;
	const auto scan = [&]() -> int32_t {
		for ( size_t i = 0; i < model.nodes.size(); ++i ) if ( limen::graph::idOf( model, (int32_t) i ) == id ) return (int32_t) i;
		return -1;
	};
	if ( model.nodeIds.empty() ) return scan(); // not described: a model built in code
	const auto key = limen::description::Id::of( id );
	const auto found = key.valid() ? model.nodeIds.find( key.key() ) : model.nodeIds.end();
	if ( found == model.nodeIds.end() ) return -1;
	return limen::graph::idOf( model, found->second ) == id ? found->second : scan(); // moved since it was described
}

limen::stl::vector<std::shared_ptr<const limen::description::Description>> limen::graph::deltasOf( const limen::Object& root, int32_t index ) {
	limen::stl::vector<std::shared_ptr<const limen::description::Description>> out;
	const auto& nodes = limen::graph::modelOf( root ).nodes;
	if ( index < 0 || index >= (int32_t) nodes.size() ) return out;
	const auto& node = nodes[index];
	if ( !node.description || !node.description->id.valid() ) return out;
	const auto& id = node.description->id;
	if ( const auto* origin = limen::description::originOf( root ) ) for ( const auto& layer : origin->shared() ) if ( layer ) if ( const auto* delta = layer->delta( id ) ) {
		if ( delta->flags & limen::description::Description::WHOLE ) out.clear(); // the editor's: the ones under it are in it
		out.emplace_back( layer, delta ); // aliasing: kept alive by its layer
	}
	return out;
}

const limen::graph::Importer::Material* limen::graph::materialDeltaOf( const limen::graph::ImportContext& import, int32_t index ) { return ::partOf( import.importer.parts.materials, index ); }
const limen::graph::Importer::Mesh* limen::graph::meshDeltaOf( const limen::graph::ImportContext& import, int32_t index ) { return ::partOf( import.importer.parts.meshes, index ); }
const limen::graph::Importer::Image* limen::graph::imageDeltaOf( const limen::graph::ImportContext& import, int32_t index ) { return ::partOf( import.importer.parts.images, index ); }

void limen::graph::applyMaterial( pod::Material& material, const limen::graph::Importer::Material& delta, const limen::graph::Resources& resources ) {
	for ( size_t i = 0; i < 4; ++i ) {
		if ( !limen::math::isNaN( delta.base[i] ) ) material.colorBase[i] = delta.base[i];
		if ( !limen::math::isNaN( delta.emissive[i] ) ) material.colorEmissive[i] = delta.emissive[i];
		if ( i < 3 && !limen::math::isNaN( delta.absorption[i] ) ) material.factorAbsorption[i] = delta.absorption[i];
	}
	const auto factor = []( float& field, float value ) { if ( !limen::math::isNaN( value ) ) field = value; };
	factor( material.factorMetallic, delta.metallic );
	factor( material.factorRoughness, delta.roughness );
	factor( material.factorOcclusion, delta.occlusion );
	factor( material.factorAlphaCutoff, delta.alphaCutoff );
	factor( material.factorTransmission, delta.transmission );
	factor( material.factorIor, delta.ior );
	factor( material.factorThickness, delta.thickness );
	factor( material.factorDetailScale, delta.detailScale );
	factor( material.factorDetail, delta.detailFactor );
	// a texture by its slot's property name, iAlbedo ... iMask; a mask by its effect's, mTint ...
	const auto& table = limen::graph::Importer::Material::properties();
	const auto stringOf = [&]( const char* prefix, const char* name ) -> const limen::stl::string& {
		static const limen::stl::string none;
		limen::stl::string key = limen::stl::string( prefix ) + name;
		key[1] = (char) std::toupper( (unsigned char) key[1] );
		const auto* property = table.find( key );
		return property ? *(const limen::stl::string*) property->in( &delta ) : none;
	};
	for ( const auto& field : limen::graph::materialTextures() ) ::textureOf( material.*field.index, stringOf( "i", field.name ), resources );
	for ( const auto& mask : limen::graph::materialMasks() ) {
		const auto& value = stringOf( "m", mask.name );
		if ( value.empty() ) continue;
		int32_t from = limen::graph::maskFrom( value );
		if ( from >= 0 || ::numberOf( value, from ) ) material.*mask.from = from;
		else LIMEN_MSG_WARNING( "Invalid mask source: {}", value );
	}
	if ( !delta.alpha.empty() ) {
		const auto mode = limen::string::lowercase( delta.alpha );
		int32_t number = 0;
		if ( mode == "opaque" ) material.modeAlpha = pod::Material::AlphaMode::OPAQUE;
		else if ( mode == "blend" ) material.modeAlpha = pod::Material::AlphaMode::BLEND;
		else if ( mode == "mask" ) material.modeAlpha = pod::Material::AlphaMode::MASK;
		else if ( mode == "emissive" ) material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
		else if ( mode == "additive" ) material.modeAlpha = pod::Material::AlphaMode::ADDITIVE;
		else if ( ::numberOf( mode, number ) ) material.modeAlpha = (decltype( material.modeAlpha )) number;
		else LIMEN_MSG_WARNING( "Invalid AlphaMode enum string specified: {}", mode );
	}
}

const limen::property::Table& limen::graph::Importer::Material::properties() {
	using Self = limen::graph::Importer::Material;
	static const auto table = limen::property::table<Self>( "material", {
		LIMEN_PROPERTY( base, "base", "base colour" ), LIMEN_PROPERTY( emissive, "emissive", "emissive colour" ), LIMEN_PROPERTY( absorption, "absorption", "absorption per metre" ),
		LIMEN_PROPERTY( metallic, "fMetallic", "metallic" ), LIMEN_PROPERTY( roughness, "fRoughness", "roughness" ), LIMEN_PROPERTY( occlusion, "fOcclusion", "occlusion" ),
		LIMEN_PROPERTY( alphaCutoff, "fAlphaCutoff", "alpha cutoff" ), LIMEN_PROPERTY( transmission, "fTransmission", "transmission" ), LIMEN_PROPERTY( ior, "fIor", "index of refraction" ),
		LIMEN_PROPERTY( thickness, "fThickness", "thickness" ),
		LIMEN_PROPERTY( detailScale, "fDetailScale", "detail texture's scale of its coordinates" ), LIMEN_PROPERTY( detailFactor, "fDetail", "how much of its detail" ),
		LIMEN_PROPERTY( albedo, "iAlbedo", "albedo texture: key or number" ), LIMEN_PROPERTY( normal, "iNormal", "normal texture" ), LIMEN_PROPERTY( emissiveTexture, "iEmissive", "emissive texture" ),
		LIMEN_PROPERTY( occlusionTexture, "iOcclusion", "occlusion texture" ), LIMEN_PROPERTY( metallicRoughness, "iMetallicRoughness", "metallic-roughness texture" ),
		LIMEN_PROPERTY( transmissionTexture, "iTransmission", "transmission texture" ), LIMEN_PROPERTY( mask, "iMask", "mask texture" ),
		LIMEN_PROPERTY( blendAlbedo, "iBlendAlbedo", "blend albedo texture" ), LIMEN_PROPERTY( blendNormal, "iBlendNormal", "blend normal texture" ),
		LIMEN_PROPERTY( detail, "iDetail", "detail texture" ),
		LIMEN_PROPERTY( blend, "mBlend", "blend mask source" ), LIMEN_PROPERTY( tint, "mTint", "tint mask source" ), LIMEN_PROPERTY( reflection, "mReflection", "reflection mask source" ),
		LIMEN_PROPERTY( glow, "mGlow", "glow mask source" ), LIMEN_PROPERTY( alpha, "modeAlpha", "alpha mode (opaque, blend, mask, emissive, additive)" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Importer::Mesh::properties() {
	using Self = limen::graph::Importer::Mesh;
	static const auto table = limen::property::table<Self>( "mesh", {
		LIMEN_PROPERTY( unwrap, "unwrap", "unwrapped for its lightmap" ),
		LIMEN_PROPERTY( optimize.enabled, "optimize.enabled", "optimized; auto = its importer's" ), LIMEN_PROPERTY( optimize.level, "optimize.level", "level" ),
		LIMEN_PROPERTY( optimize.simplify, "optimize.simplify", "triangles kept" ), LIMEN_PROPERTY( optimize.print, "optimize.print", "print" ),
		LIMEN_PROPERTY( optimize.indicesOnly, "optimize.indicesOnly", "indices only" ), LIMEN_PROPERTY( optimize.lods, "optimize.lods", "make LODs" ),
		LIMEN_PROPERTY( lightmapScale, "lightmap scale", "lightmap texels to the rest's" ),
		LIMEN_PROPERTY( grid.size, "grid.size", "grid cells along x, y, z; 0 = its graph's" ), LIMEN_PROPERTY( grid.epsilon, "grid.epsilon", "grid snap" ),
		LIMEN_PROPERTY( grid.print, "grid.print", "print the cut" ), LIMEN_PROPERTY( grid.clip, "grid.clip", "clip to cells" ), LIMEN_PROPERTY( grid.cleanup, "grid.cleanup", "clean up" ),
	} );
	return table;
}
const limen::property::Table& limen::graph::Importer::Image::properties() {
	using Self = limen::graph::Importer::Image;
	using Filter = limen::renderer::TextureFilter;
	static const auto table = limen::property::table<Self>( "image", {
		LIMEN_PROPERTY( filter, "filter", "filter; none = its graph's" ).named( { { "linear", (int64_t) Filter::LINEAR }, { "nearest", (int64_t) Filter::NEAREST } } ),
	} );
	return table;
}

void limen::graph::describeWorld( limen::graph::ImportContext& import, const pod::Node& node ) {
	limen::graph::builderOf( import, node ).set( "physics.type", limen::stl::string( "mesh" ) ).set( "physics.mass", 0.0f );
}
