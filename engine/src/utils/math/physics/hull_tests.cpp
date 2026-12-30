// Convex hulls (a mesh whose triangles are the faces of one convex shape) against a mesh floor, the way a ragdoll's limbs are when they use their model's solids (run with `test Hull`)
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/constraints/contact.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>
#if LIMEN_USE_MESHOPT
	#include <limen/ext/meshopt/meshopt.h>
#endif

namespace {
	// a box with these half extents, as the hull of a model's solid would be: 8 points, 12 faces wound outwards
	limen::Mesh boxHull( const pod::Vector3f& h ) {
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		limen::stl::vector<pod::Vertex_3F2F> vertices;
		for ( int i = 0; i < 8; ++i ) vertices.emplace_back( pod::Vertex_3F2F{ pod::Vector3f{ ( i & 1 ) ? h.x : -h.x, ( i & 2 ) ? h.y : -h.y, ( i & 4 ) ? h.z : -h.z }, pod::Vector2f{} } );
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>({
			0, 2, 3,  0, 3, 1, // -z
			4, 5, 7,  4, 7, 6, // +z
			0, 4, 6,  0, 6, 2, // -x
			1, 3, 7,  1, 7, 5, // +x
			0, 1, 5,  0, 5, 4, // -y
			2, 6, 7,  2, 7, 3, // +y
		});
		mesh.updateDescriptor();
		return mesh;
	}
	// a floor at y = 0 of n x n squares (two triangles each) over [-half, half]^2
	limen::Mesh floorMesh( int n, float half ) {
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		limen::stl::vector<pod::Vertex_3F2F> vertices;
		for ( int z = 0; z <= n; ++z ) for ( int x = 0; x <= n; ++x ) vertices.emplace_back( pod::Vertex_3F2F{ pod::Vector3f{ -half + 2.0f * half * x / n, 0.0f, -half + 2.0f * half * z / n }, pod::Vector2f{} } );
		limen::stl::vector<uint16_t> indices;
		for ( int z = 0; z < n; ++z ) for ( int x = 0; x < n; ++x ) {
			uint16_t a = z * ( n + 1 ) + x, b = a + 1, c = a + ( n + 1 ), d = c + 1;
			indices.insert( indices.end(), { a, b, c } ); // (up)
			indices.insert( indices.end(), { b, d, c } );
		}
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>( indices );
		mesh.updateDescriptor();
		return mesh;
	}

	struct Landing {
		float fastest = 0, height = 0, tilt = 0;
		bool asleep = false;
		size_t contacts = 0;
	};
	// a hull box dropped (tilted a little) from `drop` metres onto a mesh floor of n x n squares, left for 5 s: where it ends up and how still it is
	Landing land( int squares, const pod::Vector3f& half, float drop, float tilt, float mass = 3.0f, bool strips = false ) {
		auto saved = limen::physics::settings;
		Landing result;
		{
			limen::physics::World world;
			world.gravity = { 0, -9.81f, 0 };
			limen::Mesh floor = floorMesh( squares, 4.0f );
		#if LIMEN_USE_MESHOPT
			if ( strips ) ext::meshopt::stripify( floor );
		#endif
			limen::Mesh hull = boxHull( half );
			limen::Object floorObject, boxObject;
			auto& ground = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			limen::physics::initialize( ground, floor, false );
			auto& body = limen::physics::create( world, boxObject, mass, pod::Vector3f{} );
			limen::physics::initialize( body, hull, true );
			body.transform->position = { 0.3f, drop, 0.2f };
			body.transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0.6f, 0.0f, 0.8f }, tilt );
			body.material.restitution = 0.0f;
			body.material.staticFriction = 0.8f;
			body.material.dynamicFriction = 0.6f;
			body.linearDamping = 0.05f;
			body.angularDamping = 0.15f;
			const float dt = 1.0f / 60.0f;
			for ( int i = 0; i < 240; ++i ) limen::physics::substep( world, dt, limen::physics::settings.substeps );
			for ( int i = 0; i < 60; ++i ) {
				limen::physics::substep( world, dt, limen::physics::settings.substeps );
				result.fastest = std::max( result.fastest, limen::vector::norm( body.velocity ) + limen::vector::norm( body.angularVelocity ) * 0.1f );
			}
			result.height = body.transform->position.y;
			result.asleep = !body.activity.awake;
			auto up = limen::quaternion::rotate( body.transform->orientation, pod::Vector3f{ 0, 1, 0 } );
			result.tilt = std::acos( std::min( 1.0f, std::fabs( up.y ) ) );
			limen::physics::destroy( boxObject );
			limen::physics::destroy( floorObject );
		}
		limen::physics::settings = saved;
		return result;
	}
}

TEST(Hull_ABoxRestsOnAFlatFloorOfTwoTriangles, {
	auto r = land( 1, { 0.2f, 0.06f, 0.06f }, 0.3f, 0.3f );
	EXPECT_NEAR( r.height, 0.06f, 0.01f ); // (a box lying on a face: its centre is a half extent up)
	EXPECT_NEAR( r.fastest, 0.0f, 0.05f );
	EXPECT_TRUE( r.asleep );
})
TEST(Hull_ABoxRestsOnAFloorOfManyTriangles, {
	auto r = land( 8, { 0.2f, 0.06f, 0.06f }, 0.3f, 0.3f );
	EXPECT_NEAR( r.height, 0.06f, 0.01f );
	EXPECT_NEAR( r.fastest, 0.0f, 0.05f );
	EXPECT_TRUE( r.asleep );
})
TEST(Hull_AFlatBoxLiesFlat, {
	auto r = land( 8, { 0.3f, 0.03f, 0.15f }, 0.4f, 0.5f );
	EXPECT_NEAR( r.height, 0.03f, 0.01f );
	EXPECT_NEAR( r.tilt, 0.0f, 0.05f ); // (and not on an edge)
	EXPECT_TRUE( r.asleep );
})
// what holds a box up is the corners of the face it touches with (all four of a face that lies flat, the two ends of an edge it rests on), not one triangle of the face
namespace {
	size_t contactsOf( float angle, float y, float x, float z, float* depth = nullptr, float* normalY = nullptr, bool strips = false ) {
		limen::physics::World world;
		limen::Mesh floor = floorMesh( strips ? 4 : 1, 4.0f );
	#if LIMEN_USE_MESHOPT
		if ( strips ) ext::meshopt::stripify( floor );
	#endif
		limen::Mesh hull = boxHull( { 0.2f, 0.06f, 0.06f } );
		limen::Object floorObject, boxObject;
		auto& ground = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( ground, floor, false );
		auto& body = limen::physics::create( world, boxObject, 3.0f, pod::Vector3f{} );
		limen::physics::initialize( body, hull, true );
		body.transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, angle );
		body.transform->position = { x, y, z };
		body.bounds = impl::computeAABB( body );
		ground.bounds = impl::computeAABB( ground );
		pod::Manifold manifold;
		impl::meshHull( ground, body, manifold );
		if ( depth && !manifold.points.empty() ) *depth = manifold.points[0].penetration;
		if ( normalY && !manifold.points.empty() ) *normalY = manifold.points[0].normal.y;
		size_t count = manifold.points.size();
		limen::physics::destroy( boxObject );
		limen::physics::destroy( floorObject );
		return count;
	}
}
TEST(Hull_AFaceLyingFlatTouchesWithItsFourCorners, {
	float depth = 0, normalY = 0;
	EXPECT_TRUE( contactsOf( 0.0f, 0.055f, 1.0f, 0.5f, &depth, &normalY ) == 4 );
	EXPECT_NEAR( depth, 0.005f, 1.0e-4f );
	EXPECT_NEAR( normalY, 1.0f, 1.0e-3f );
	EXPECT_TRUE( contactsOf( 0.0f, 0.055f, 0.1f, 0.0f ) == 4 ); // (over the edge between two triangles of the floor: each has some of the face, and the corners they share are one contact)
})
TEST(Hull_AnEdgeItRestsOnTouchesWithBothEnds, {
	EXPECT_TRUE( contactsOf( 0.7853982f, 0.0849f - 0.005f, 1.0f, 0.5f ) == 2 );
	EXPECT_TRUE( contactsOf( 0.349f, 0.06f * std::cos( 0.349f ) + 0.06f * std::sin( 0.349f ) - 0.005f, 1.0f, 0.5f ) == 2 );
})

// a hull on a hull: the same two faces, from the other side
TEST(Hull_ABoxRestsOnAnotherHullAndSleeps, {
	auto saved = limen::physics::settings;
	limen::physics::World world;
	world.gravity = { 0, -9.81f, 0 };
	limen::Mesh slab = boxHull( { 2.0f, 0.1f, 2.0f } );
	limen::Mesh hull = boxHull( { 0.2f, 0.06f, 0.06f } );
	limen::Object slabObject, boxObject;
	auto& ground = limen::physics::create( world, slabObject, 0.0f, pod::Vector3f{} );
	limen::physics::initialize( ground, slab, true );
	ground.transform->position = { 0, -0.1f, 0 };
	auto& body = limen::physics::create( world, boxObject, 3.0f, pod::Vector3f{} );
	limen::physics::initialize( body, hull, true );
	body.transform->position = { 0.3f, 0.3f, 0.2f };
	body.transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0.6f, 0.0f, 0.8f }, 0.3f );
	body.material.restitution = 0.0f; body.material.staticFriction = 0.8f; body.material.dynamicFriction = 0.6f;
	body.linearDamping = 0.05f; body.angularDamping = 0.15f;
	const float dt = 1.0f / 60.0f;
	for ( int i = 0; i < 300; ++i ) limen::physics::substep( world, dt, limen::physics::settings.substeps );
	EXPECT_NEAR( body.transform->position.y, 0.06f, 0.01f );
	EXPECT_NEAR( limen::vector::norm( body.velocity ), 0.0f, 0.05f );
	EXPECT_TRUE( !body.activity.awake );
	limen::physics::destroy( boxObject );
	limen::physics::destroy( slabObject );
	limen::physics::settings = saved;
})

#if LIMEN_USE_MESHOPT
// a mesh of strips (the Dreamcast's): the same triangles as the list it was built from, wound the same way, found by place alone; what collides with it
// collides as with the list
namespace {
	// a mesh's triangles by their corners, each turned to start at its least corner (the same triangle wound the same way is the same entry), in order
	limen::stl::vector<limen::stl::vector<float>> trianglesOf( const limen::Mesh& mesh ) {
		limen::stl::vector<limen::stl::vector<float>> triangles;
		for ( const auto& view : mesh.buffer_views ) {
			const auto& indices = view["index"];
			const auto& positions = view["position"];
			for ( size_t t = 0, slots = limen::mesh::triangleSlots( view ); t < slots; ++t ) {
				if ( !limen::mesh::isTriangle( view, indices, t ) ) continue;
				const auto tri = limen::mesh::fetchTriangle( view, indices, positions, t );
				size_t least = 0;
				for ( size_t k = 1; k < 3; ++k ) {
					const auto& a = tri.points[k]; const auto& b = tri.points[least];
					if ( a.x < b.x || ( a.x == b.x && ( a.y < b.y || ( a.y == b.y && a.z < b.z ) ) ) ) least = k;
				}
				limen::stl::vector<float> corners;
				for ( size_t k = 0; k < 3; ++k ) { const auto& p = tri.points[( least + k ) % 3]; corners.insert( corners.end(), { p.x, p.y, p.z } ); }
				triangles.emplace_back( corners );
			}
		}
		std::sort( triangles.begin(), triangles.end() );
		return triangles;
	}
}
TEST(Strips_HoldTheTrianglesOfTheirList, {
	limen::Mesh list = floorMesh( 8, 4.0f ), strips = floorMesh( 8, 4.0f );
	EXPECT_TRUE( ext::meshopt::stripify( strips ) );
	EXPECT_TRUE( strips.topology == limen::mesh::Topology::STRIP && strips.buffer_views.front().topology == limen::mesh::Topology::STRIP );
	EXPECT_TRUE( strips.index.count < list.index.count ); // (what they are for)
	EXPECT_EQ( trianglesOf( strips ).size(), (size_t) 128 );
	EXPECT_TRUE( trianglesOf( list ) == trianglesOf( strips ) );
	EXPECT_TRUE( !ext::meshopt::stripify( strips ) ); // (strips already)
})
// a mesh with no normals given its geometry's: a floor's all along y, and its strips' the same as its list's (every other one of a strip turned)
TEST(Strips_HaveTheNormalsOfTheirList, {
	limen::Mesh list = floorMesh( 8, 4.0f ), strips = floorMesh( 8, 4.0f );
	EXPECT_TRUE( ext::meshopt::stripify( strips ) );
	limen::stl::vector<pod::Vector3f> fromList, fromStrips;
	limen::mesh::normalsOf( list, fromList );
	limen::mesh::normalsOf( strips, fromStrips );
	EXPECT_EQ( fromList.size(), (size_t) 81 );
	EXPECT_EQ( fromStrips.size(), fromList.size() );
	size_t same = 0, upright = 0;
	for ( size_t v = 0; v < fromList.size() && v < fromStrips.size(); ++v ) {
		same += limen::vector::dot( fromList[v], fromStrips[v] ) > 0.9999f;
		upright += std::fabs( fromList[v].y ) > 0.9999f;
	}
	EXPECT_EQ( same, fromList.size() );
	EXPECT_EQ( upright, fromList.size() );
})
TEST(Strips_ABoxRestsOnAFloorOfStrips, {
	auto r = land( 8, { 0.2f, 0.06f, 0.06f }, 0.3f, 0.3f, 3.0f, true );
	EXPECT_NEAR( r.height, 0.06f, 0.01f );
	EXPECT_NEAR( r.fastest, 0.0f, 0.05f );
	EXPECT_TRUE( r.asleep );
	float depth = 0, normalY = 0;
	EXPECT_TRUE( contactsOf( 0.0f, 0.055f, 1.0f, 0.5f, &depth, &normalY, true ) == 4 );
	EXPECT_NEAR( depth, 0.005f, 1.0e-4f );
	EXPECT_NEAR( normalY, 1.0f, 1.0e-3f );
})
#endif

// a hull of two pieces (one draw each, as a model's solids: an elevator's floor and its wall): a capsule standing on the one and into the other meets
// both, the wall pushing it back across, not the floor's contact alone (run with `test Hull_ACapsule`)
TEST(Hull_ACapsuleOnOnePieceMeetsTheOtherItIsIn, {
	auto saved = limen::physics::settings;
	{
		limen::physics::World world;
		world.gravity = { 0, -9.81f, 0 };
		// a floor slab 4 x 0.1 x 4 under y = 0 and a wall slab across x = 1 .. 1.2, 3 high
		const auto box = []( const pod::Vector3f& lo, const pod::Vector3f& hi, limen::stl::vector<pod::Vertex_3F>& vertices, limen::stl::vector<uint32_t>& indices, limen::Mesh& mesh ) {
			pod::DrawCommand draw;
			draw.indexID = (uint32_t) indices.size(); draw.vertexID = (uint32_t) vertices.size(); draw.indices = 36; draw.vertices = 8; draw.instances = 1;
			for ( int i = 0; i < 8; ++i ) vertices.emplace_back( pod::Vertex_3F{ pod::Vector3f{ ( i & 1 ) ? hi.x : lo.x, ( i & 2 ) ? hi.y : lo.y, ( i & 4 ) ? hi.z : lo.z } } );
			indices.insert( indices.end(), { 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3 } );
			mesh.insertIndirect( draw );
		};
		limen::Mesh pieces;
		pieces.bindIndirect<pod::DrawCommand>();
		pieces.bind<pod::Vertex_3F, uint32_t>();
		limen::stl::vector<pod::Vertex_3F> vertices;
		limen::stl::vector<uint32_t> indices;
		box( { -2.0f, -0.1f, -2.0f }, { 2.0f, 0.0f, 2.0f }, vertices, indices, pieces );
		box( { 1.0f, 0.0f, -2.0f }, { 1.2f, 3.0f, 2.0f }, vertices, indices, pieces );
		pieces.insertVertices<pod::Vertex_3F>( vertices );
		pieces.insertIndices<uint32_t>( indices );
		pieces.updateDescriptor();
		limen::Object hullObject, capsuleObject;
		auto& hull = limen::physics::create( world, hullObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( hull, pieces, true );
		auto& capsule = limen::physics::create( world, capsuleObject, 80.0f, pod::Vector3f{} );
		limen::physics::initialize( capsule, pod::Capsule{ 0.4f, pod::Vector3f{ 0.0f, 0.5f, 0.0f } } );
		// standing on the floor (its foot 0.9 under its middle), a tenth into the wall
		capsule.transform->position = { 1.0f - 0.4f + 0.1f, 0.9f - 0.005f, 0.0f };
		limen::physics::update( hull ); limen::physics::update( capsule );
		pod::Manifold manifold;
		EXPECT_TRUE( impl::generateManifold( capsule, hull, manifold, 1.0f / 60.0f ) );
		bool floor = false, wall = false;
		for ( const auto& c : manifold.points ) { floor |= std::fabs( c.normal.y ) > 0.9f; wall |= std::fabs( c.normal.x ) > 0.9f && c.penetration > 0.05f; }
		EXPECT_TRUE( floor );
		EXPECT_TRUE( wall );
		limen::physics::destroy( capsuleObject );
		limen::physics::destroy( hullObject );
	}
	limen::physics::settings = saved;
})
