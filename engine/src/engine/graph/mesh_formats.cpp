// vertex formats of a graph's meshes: each attribute's layout in memory and how two vertices blend for LODs

#include <limen/engine/graph/graph.h>

LIMEN_VERTEX_DESCRIPTOR(limen::graph::mesh::Base,
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base, R8G8B8A8_UNORM, color)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base, R32G32_SFLOAT, st)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base, R32G32B32_SFLOAT, normal)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base, R32G32B32A32_SFLOAT, tangent)
);
// it'd be super sugoi if I could somehow macro this annoyance
LIMEN_VERTEX_INTERPOLATE(limen::graph::mesh::Base, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
		t < 0.5 ? p1.color : p2.color,
		limen::vector::lerp( p1.st, p2.st, t ),
		limen::vector::lerp( p1.normal, p2.normal, t ),
		limen::vector::lerp( p1.tangent, p2.tangent, t ),
	};
})

LIMEN_VERTEX_DESCRIPTOR(limen::graph::mesh::Skinned,
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R32G32B32_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R32G32_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R8G8B8A8_UNORM, color)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R32G32_SFLOAT, st)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R32G32B32_SFLOAT, normal)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R32G32B32A32_SFLOAT, tangent)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R16G16B16A16_UINT, joints)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned, R32G32B32A32_SFLOAT, weights)
);
LIMEN_VERTEX_INTERPOLATE(limen::graph::mesh::Skinned, {
	return {
		limen::vector::lerp( p1.position, p2.position, t ),
		limen::vector::lerp( p1.uv, p2.uv, t ),
		t < 0.5 ? p1.color : p2.color,
		limen::vector::lerp( p1.st, p2.st, t ),
		limen::vector::lerp( p1.normal, p2.normal, t ),
		limen::vector::lerp( p1.tangent, p2.tangent, t ),
		t < 0.5 ? p1.joints : p2.joints,
		limen::vector::lerp( p1.weights, p2.weights, t ),
	};
})

#if LIMEN_USE_FLOAT16
LIMEN_VERTEX_DESCRIPTOR(limen::graph::mesh::Base_16f,
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_16f, R16G16B16_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_16f, R16G16_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_16f, R8G8B8A8_UNORM, color)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_16f, R16G16_SFLOAT, st)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_16f, R16G16B16_SFLOAT, normal)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_16f, R16G16B16A16_SFLOAT, tangent)
);
LIMEN_VERTEX_INTERPOLATE(limen::graph::mesh::Base_16f, {
	return t < 0.5 ? p1 : p2;
})

LIMEN_VERTEX_DESCRIPTOR(limen::graph::mesh::Skinned_16f,
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R16G16B16_SFLOAT, position)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R16G16_SFLOAT, uv)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R8G8B8A8_UNORM, color)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R16G16_SFLOAT, st)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R16G16B16_SFLOAT, normal)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R16G16B16A16_SFLOAT, tangent)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R16G16B16A16_UINT, joints)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_16f, R16G16B16A16_SFLOAT, weights)
);
LIMEN_VERTEX_INTERPOLATE(limen::graph::mesh::Skinned_16f, {
	return t < 0.5 ? p1 : p2;
})
#endif

LIMEN_VERTEX_DESCRIPTOR(limen::graph::mesh::Base_u16q,
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_u16q, R16G16B16_UINT, position)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_u16q, R16G16_UINT, uv)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_u16q, R8G8B8A8_UNORM, color)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_u16q, R16G16_UINT, st)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_u16q, R16G16B16_UINT, normal)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Base_u16q, R16G16B16A16_UINT, tangent)
);
LIMEN_VERTEX_INTERPOLATE(limen::graph::mesh::Base_u16q, {
	return t < 0.5 ? p1 : p2;
})

LIMEN_VERTEX_DESCRIPTOR(limen::graph::mesh::Skinned_u16q,
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R16G16B16_UINT, position)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R16G16_UINT, uv)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R8G8B8A8_UNORM, color)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R16G16_UINT, st)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R16G16B16_UINT, normal)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R16G16B16A16_UINT, tangent)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R16G16B16A16_UINT, joints)
	LIMEN_VERTEX_DESCRIPTION(limen::graph::mesh::Skinned_u16q, R16G16B16A16_UINT, weights)
);

LIMEN_VERTEX_INTERPOLATE(limen::graph::mesh::Skinned_u16q, {
	return t < 0.5 ? p1 : p2;
})
