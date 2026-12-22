#pragma once

// the definitions of mesh.h's templates (attributes, bounds, winding, normals, tangents, meshlets into primitives)
#include <limen/utils/mesh/mesh.h>

template<typename T>
T limen::mesh::fetchVertexAttribute( const limen::Mesh::View& view, const limen::Mesh::AttributeView& attributeView, size_t index ) {
	// direct copy
	if ( limen::renderer::typeToEnum<typename T::type_t>() == attributeView.type() && T::size == attributeView.components() && !attributeView.attribute.descriptor.quantized() ) {
		return limen::vector::copy<typename T::type_t, T::size>( (typename T::type_t*) attributeView.data( view.vertex.first + index ) );
	}
	// what it stands for (limen::mesh::read), integers as they are (joints)
	T res;
	const uint8_t* at = (const uint8_t*) attributeView.data( view.vertex.first + index );
	if constexpr ( std::is_integral_v<typename T::type_t> ) {
		uint32_t values[T::size > 4 ? T::size : 4] = {};
		limen::mesh::readIntegers( attributeView.attribute.descriptor, at, values, T::size );
		for ( auto i = 0; i < T::size; ++i ) res[i] = (typename T::type_t) values[i];
	} else {
		float values[T::size > 4 ? T::size : 4] = {};
		limen::mesh::read( attributeView.attribute.descriptor, at, values, T::size );
		for ( auto i = 0; i < T::size; ++i ) res[i] = (typename T::type_t) values[i];
	}
	return res;
}

template<typename T>
pod::Instance::Bounds limen::mesh::bounds( limen::stl::vector<T>& vertices ) {
	pod::Instance::Bounds bounds;

	if ( !vertices.empty() ) {
		bounds.min = bounds.max = vertices[0].position;
		for ( const auto& v : vertices ) {
			bounds.min = limen::vector::min(bounds.min, v.position);
			bounds.max = limen::vector::max(bounds.max, v.position);
		}
	}

	bounds.center = (bounds.max + bounds.min) * 0.5f;
	bounds.extent = limen::vector::abs(bounds.max - bounds.min) * 0.5f;
	return bounds;
}
template<typename T>
size_t limen::mesh::windingOrder( limen::stl::vector<T>& vertices ) {
	if constexpr ( !limen::mesh::has_normal<T>::value ) return 0;

	size_t corrected = 0;
	for ( size_t i = 0; i < vertices.size() / 3; ++i ) {
		pod::Vector3f position[3] = {
			vertices[i * 3 + 0].position,
			vertices[i * 3 + 1].position,
			vertices[i * 3 + 2].position,
		};
		pod::Vector3f normal = limen::vector::normalize( limen::vector::cross((position[0] - position[1]), (position[1] - position[2])) );

		if ( limen::vector::dot( vertices[i * 3 + 0].normal, normal ) < 0.0f ) {
			std::swap( vertices[i * 3 + 0], vertices[i * 3 + 2] );
			++corrected;
		}
	}
	return corrected;
}

template<typename T, typename U>
size_t limen::mesh::windingOrder( limen::stl::vector<T>& vertices, limen::stl::vector<U>& indices ) {
	if constexpr ( !limen::mesh::has_normal<T>::value ) return 0;
	if ( indices.empty() ) return limen::mesh::windingOrder( vertices );

	size_t corrected = 0;
	for ( size_t i = 0; i < indices.size() / 3; ++i ) {
		size_t idx[3] = {
			indices[i * 3 + 0],
			indices[i * 3 + 1],
			indices[i * 3 + 2],
		};
		pod::Vector3f position[3] = {
			vertices[idx[0]].position,
			vertices[idx[1]].position,
			vertices[idx[2]].position,
		};
		pod::Vector3f normal = limen::vector::normalize( limen::vector::cross((position[0] - position[1]), (position[1] - position[2])) );

		if ( limen::vector::dot( vertices[idx[0]].normal, normal ) < 0.0f ) {
			indices[i * 3 + 0] = idx[2];
			indices[i * 3 + 2] = idx[0];
			++corrected;
		}
	}
	return corrected;
}

template<typename T>
void limen::mesh::tangents( limen::stl::vector<T>& vertices ) {
	if constexpr ( !limen::mesh::has_tangent<T>::value ) return;

	for ( size_t i = 0; i < vertices.size(); i += 3 ) {
		size_t idx[3] = { i + 0, i + 1, i + 2 };

		auto p0 = vertices[idx[0]].position;
		auto p1 = vertices[idx[1]].position;
		auto p2 = vertices[idx[2]].position;

		auto uv0 = vertices[idx[0]].uv;
		auto uv1 = vertices[idx[1]].uv;
		auto uv2 = vertices[idx[2]].uv;

		auto p10 = p1 - p0;
		auto p20 = p2 - p0;

		auto uv10 = uv1 - uv0;
		auto uv20 = uv2 - uv0;

		auto det = (uv10.x * uv20.y - uv10.y * uv20.x);

		float r = (det != 0.0f) ? (1.0f / det) : 0.0f;

		auto t = (p10 * uv20.y - p20 * uv10.y) * r;
		auto b = (p20 * uv10.x - p10 * uv20.x) * r;

		for ( auto j = 0; j < 3; ++j ) {
			auto& n = vertices[idx[j]].normal;
			auto& tangent = vertices[idx[j]].tangent;

			auto t_ortho = limen::vector::normalize(t - n * limen::vector::dot(n, t));
			float w = (limen::vector::dot( limen::vector::cross(n, t_ortho), b) < 0.0f) ? -1.0f : 1.0f;

			tangent = { t_ortho.x, t_ortho.y, t_ortho.z, w };
		}
	}
}

template<typename T, typename U>
void limen::mesh::tangents( limen::stl::vector<T>& vertices, const limen::stl::vector<U>& indices ) {
	if constexpr ( !limen::mesh::has_tangent<T>::value ) return;
	if ( indices.empty() ) return tangents( vertices );

	for ( size_t i = 0; i < indices.size(); i += 3 ) {
		size_t idx[3] = { indices[i + 0], indices[i + 1], indices[i + 2] };

		auto p0 = vertices[idx[0]].position;
		auto p1 = vertices[idx[1]].position;
		auto p2 = vertices[idx[2]].position;

		auto uv0 = vertices[idx[0]].uv;
		auto uv1 = vertices[idx[1]].uv;
		auto uv2 = vertices[idx[2]].uv;

		auto p10 = p1 - p0;
		auto p20 = p2 - p0;

		auto uv10 = uv1 - uv0;
		auto uv20 = uv2 - uv0;

		auto det = (uv10.x * uv20.y - uv10.y * uv20.x);

		float r = (det != 0.0f) ? (1.0f / det) : 0.0f;

		auto t = (p10 * uv20.y - p20 * uv10.y) * r;
		auto b = (p20 * uv10.x - p10 * uv20.x) * r;

		for ( auto j = 0; j < 3; ++j ) {
			auto& n = vertices[idx[j]].normal;
			auto& tangent = vertices[idx[j]].tangent;

			auto t_ortho = limen::vector::normalize(t - n * limen::vector::dot(n, t));
			float w = (limen::vector::dot( limen::vector::cross(n, t_ortho), b) < 0.0f) ? -1.0f : 1.0f;

			tangent = { t_ortho.x, t_ortho.y, t_ortho.z, w };
		}
	}
}

template<typename T>
void limen::mesh::normals( limen::stl::vector<T>& vertices ) {
	if constexpr ( !limen::mesh::has_normal<T>::value ) return;

	for ( size_t i = 0; i < vertices.size(); i += 3 ) {
		auto& v0 = vertices[i + 0];
		auto& v1 = vertices[i + 1];
		auto& v2 = vertices[i + 2];

		pod::Vector3f normal = limen::vector::normalize(limen::vector::cross(v1.position - v0.position, v2.position - v0.position));
		v0.normal = normal;
		v1.normal = normal;
		v2.normal = normal;
	}
}

template<typename T, typename U>
void limen::mesh::normals( limen::stl::vector<T>& vertices, const limen::stl::vector<U>& indices ) {
	if constexpr ( !limen::mesh::has_normal<T>::value ) return;
	if ( indices.empty() ) return normals( vertices );

	for ( auto& v : vertices ) v.normal = {};
	for ( size_t i = 0; i < indices.size(); i += 3 ) {
		auto& v0 = vertices[indices[i + 0]];
		auto& v1 = vertices[indices[i + 1]];
		auto& v2 = vertices[indices[i + 2]];

		pod::Vector3f normal = limen::vector::cross(v1.position - v0.position, v2.position - v0.position);
		v0.normal += normal;
		v1.normal += normal;
		v2.normal += normal;
	}

	for ( auto& v : vertices ) v.normal = limen::vector::normalize( v.normal );
}

template<typename T> limen::stl::vector<pod::Primitive> limen::Mesh::compile( const limen::stl::vector<T>& meshlets ) {
	limen::stl::vector<pod::Primitive> primitives;
	limen::mesh::compile( *this, meshlets, primitives );
	return primitives;
}
template<typename K, typename V> limen::stl::vector<pod::Primitive> limen::Mesh::compile( const limen::stl::unordered_map<K, V>& meshlets ) {
	limen::stl::vector<pod::Primitive> primitives;
	limen::mesh::compile( *this, limen::stl::values( meshlets ), primitives );
	return primitives;
}

template<typename T> void limen::Mesh::compile( const limen::stl::vector<T>& meshlets, limen::stl::vector<pod::Primitive>& primitives ) {
	return limen::mesh::compile( *this, meshlets, primitives );
}
template<typename K, typename V> void limen::Mesh::compile( const limen::stl::unordered_map<K, V>& meshlets, limen::stl::vector<pod::Primitive>& primitives ) {
	return limen::mesh::compile( *this, limen::stl::values( meshlets ), primitives );
}
//
template<typename T> limen::stl::vector<pod::Primitive> limen::mesh::compile( limen::Mesh& mesh, const limen::stl::vector<T>& meshlets ) {
	limen::stl::vector<pod::Primitive> primitives;
	limen::mesh::compile( mesh, meshlets, primitives );
	return primitives;
}
template<typename K, typename V> limen::stl::vector<pod::Primitive> limen::mesh::compile( limen::Mesh& mesh, const limen::stl::unordered_map<K, V>& meshlets ) {
	limen::stl::vector<pod::Primitive> primitives;
	limen::mesh::compile( mesh, limen::stl::values( meshlets ), primitives );
	return primitives;
}
template<typename K, typename V> void limen::mesh::compile( limen::Mesh& mesh, const limen::stl::unordered_map<K, V>& meshlets, limen::stl::vector<pod::Primitive>& primitives ) {
	return limen::mesh::compile( mesh, limen::stl::values( meshlets ), primitives );
}
//
template<typename T, typename U> void limen::mesh::compile( limen::Mesh& mesh, const limen::stl::vector<limen::Meshlet_T<T, U>>& meshlets, limen::stl::vector<pod::Primitive>& primitives ) {
	mesh.bindIndirect<pod::DrawCommand>();
	mesh.bind<T, U>();

	size_t indexID = 0;
	size_t vertexID = 0;
	size_t instanceID = 0;

	limen::stl::vector<pod::DrawCommand> drawCommands;
	drawCommands.reserve( meshlets.size() );
	primitives.reserve( primitives.size() + meshlets.size() );

	// to-do: probably sync primitiveID
	for ( auto& meshlet : meshlets ) {
		if ( meshlet.indices.empty() ) continue;
		auto& primitive = primitives.emplace_back(meshlet.primitive);
		// write draw command
		primitive.drawCommand = {
			.indices = meshlet.indices.size(),
			.instances = MAX(1, primitive.drawCommand.instances),
			.indexID = indexID,
			.vertexID = vertexID,
			.instanceID = instanceID,
			.auxID = 0,
			.total = 0,
			.vertices = meshlet.vertices.size(),
		};
		// write LOD0
		primitive.lod.levels[0] = {
			.indices = meshlet.indices.size(),
			.indexID = indexID,
			.vertexID = vertexID,
			.vertices = meshlet.vertices.size(),
		};
		// sync draw command with primitive
		drawCommands.emplace_back(primitive.drawCommand);
		// increase IDs
		indexID += primitive.drawCommand.indices;
		vertexID += primitive.drawCommand.vertices;
		instanceID += primitive.drawCommand.instances;
		// insert
		mesh.insertVertices( meshlet.vertices );
		mesh.insertIndices( meshlet.indices );
	}

	mesh.insertIndirects(drawCommands);
	mesh.updateDescriptor();
}
