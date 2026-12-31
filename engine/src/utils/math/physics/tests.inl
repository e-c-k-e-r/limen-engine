#include <limen/utils/tests/tests.h>
#include <deque>
#include <limen/utils/debug/profile.h>

#define FRAMERATE 60
#define INV_FRAMERATE 1.0f / FRAMERATE

#define PHYSICS_STEP(time) for ( int i = 0; i < time * FRAMERATE; i++ ) limen::physics::step(world, INV_FRAMERATE);

namespace impl {
	limen::Mesh generateMesh( float size = 1 ) {
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		mesh.insertVertices<pod::Vertex_3F2F>({
			{ pod::Vector3f{-1.0f * size, 0.0f,  1.0f * size}, pod::Vector2f{0.0f, 0.0f} },
			{ pod::Vector3f{-1.0f * size, 0.0f, -1.0f * size}, pod::Vector2f{0.0f, 1.0f} },
			{ pod::Vector3f{ 1.0f * size, 0.0f, -1.0f * size}, pod::Vector2f{1.0f, 1.0f} },
		
			{ pod::Vector3f{ 1.0f * size, 0.0f, -1.0f * size}, pod::Vector2f{1.0f, 1.0f} },
			{ pod::Vector3f{ 1.0f * size, 0.0f,  1.0f * size}, pod::Vector2f{1.0f, 0.0f} },
			{ pod::Vector3f{-1.0f * size, 0.0f,  1.0f * size}, pod::Vector2f{0.0f, 0.0f} },
		});
		mesh.insertIndices<uint16_t>({
			//0, 1, 2, 3, 4, 5
			0, 2, 1, 3, 5, 4 
		});
		mesh.updateDescriptor();

		return mesh;
	}
}

// cringe wrapper because i changed the api again
namespace limen {
	namespace physics {
		template<typename T> pod::PhysicsBody& create( limen::physics::World& world, limen::Object& object, const T& shape, float mass, const pod::Vector3f& center = {} ) {
			auto& body = limen::physics::create( world, object, mass, center );
			return limen::physics::initialize( body, shape );
		}
	}
}

// list of unit tests to "standardly" verify the system works, but honestly this is a mess
// to-do: clean up all of this
TEST(SphereSphere_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	
	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Sphere{1.0f}, 1.0f);

	bodyA.transform->position = {};
	bodyB.transform->position.x = 1.5f;

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::sphereSphere(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
	EXPECT_NEAR(m.points[0].penetration, 0.5f, EPS);
})

TEST(AabbAabb_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	pod::AABB box = { {-1,-1,-1}, {1,1,1} };

	auto& bodyA = limen::physics::create(world, objA, box, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, box, 1.0f);

	bodyA.transform->position = {};
	bodyB.transform->position.x = 1.5f;

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::aabbAabb(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(RaySphere_Hit, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create(world, obj, pod::Sphere{1.0f}, 1.0f);
	body.transform->position = {0,0,0};
	body.bounds = impl::computeAABB( body );

	impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );

	pod::Ray ray{ {0,0,-5}, limen::vector::normalize(pod::Vector3f{0,0,1}) };
	pod::RayQuery hit = limen::physics::rayCast(ray, world, 100.0f);

	EXPECT_TRUE(hit.hit);
	EXPECT_NEAR(hit.contact.penetration, 4.0f, EPS);
})

// a body at rest is still in a ray's way: the BVH marks it asleep (for pairs), which a ray is not to care about (the editor's pick went through settled crates)
TEST(RaySphere_HitsABodyAtRest, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create(world, obj, pod::Sphere{1.0f}, 1.0f);
	body.transform->position = {0,0,0};
	body.bounds = impl::computeAABB( body );
	body.activity.awake = false;

	impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );
	impl::refitBVH( world.dynamicBvh, world.bodies );

	pod::Ray ray{ {0,0,-5}, limen::vector::normalize(pod::Vector3f{0,0,1}) };
	pod::RayQuery hit = limen::physics::rayCast(ray, world, 100.0f);

	EXPECT_TRUE(hit.hit);
	EXPECT_NEAR(hit.contact.penetration, 4.0f, EPS);
})

// a body made since the BVH was built (no step since: the editor pauses the simulation) is in a ray's way once the world is refreshed; one taken
// away is not in it at once, and the rest are where they are: the BVH's indices are others' since (a dead ragdoll's limbs crashed the next ray)
TEST(RaySphere_MeetsTheBodiesThereAreSinceTheLastStep, {
	limen::physics::World world;
	limen::Object first, added, other;
	auto& old = limen::physics::create(world, first, pod::Sphere{1.0f}, 1.0f);
	old.transform->position = {10,0,0};
	old.bounds = impl::computeAABB( old );
	auto& later = limen::physics::create(world, other, pod::Sphere{1.0f}, 1.0f);
	later.transform->position = {20,0,0};
	later.bounds = impl::computeAABB( later );
	impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );

	auto& body = limen::physics::create(world, added, pod::Sphere{1.0f}, 1.0f);
	body.transform->position = {0,0,0};
	body.bounds = impl::computeAABB( body );

	pod::Ray ray{ {0,0,-5}, limen::vector::normalize(pod::Vector3f{0,0,1}) };
	EXPECT_FALSE(limen::physics::rayCast(ray, world, 100.0f).hit); // (the BVH built before it)
	limen::physics::refresh( world );
	pod::RayQuery hit = limen::physics::rayCast(ray, world, 100.0f);
	EXPECT_TRUE(hit.hit);
	EXPECT_TRUE(hit.body == &body);
	EXPECT_NEAR(hit.contact.penetration, 4.0f, EPS);

	// (the first taken away: the BVH's index of the last now past the end)
	limen::physics::destroy( first );
	EXPECT_TRUE(limen::physics::rayCast(ray, world, 100.0f).body == &body);
	pod::Ray far{ {20,0,-5}, limen::vector::normalize(pod::Vector3f{0,0,1}) };
	EXPECT_TRUE(limen::physics::rayCast(far, world, 100.0f).body == &later);
	pod::Ray gone{ {10,0,-5}, limen::vector::normalize(pod::Vector3f{0,0,1}) };
	EXPECT_FALSE(limen::physics::rayCast(gone, world, 100.0f).hit);
})

TEST(SphereSphere_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Sphere{1.0f}, 1.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {5.0f,0,0}; // too far

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::sphereSphere(bodyA, bodyB, m);
	EXPECT_TRUE(!collided);
})

TEST(SphereAabb_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::AABB{{-1,-1,-1}, {1,1,1}}, 1.0f);

	bodyA.transform->position = {0.5f, 0.0f, 0.0f}; // overlapping inside box
	bodyB.transform->position = {0,0,0};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::sphereAabb(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
	EXPECT_GT(m.points[0].penetration, 0.0f);
})

TEST(SpherePlane_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0},0.0f}, 0.0f);

	// Place sphere so it's intersecting the plane
	bodyA.transform->position = {0,0.5f,0};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::planeSphere(bodyB, bodyA, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
	EXPECT_NEAR(m.points[0].penetration, 0.5f, EPS);
})

TEST(SpherePlane_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0},0.0f}, 0.0f);

	bodyA.transform->position = {0, 5.0f, 0}; // clearly above
	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::planeSphere(bodyB, bodyA, m);
	EXPECT_TRUE(!collided);
})

TEST(CapsuleCapsule_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0.8f,0,0}; // slight overlap

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::capsuleCapsule(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
	EXPECT_GT(m.points[0].penetration, 0.0f);
})

TEST(RayAabb_Miss, {
	limen::physics::World world;
	limen::Object obj;
	auto& box = limen::physics::create(world, obj, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	box.transform->position = {0,0,0};
	box.bounds = impl::computeAABB( box );

	impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );

	pod::Ray ray{{5,5,5}, limen::vector::normalize(pod::Vector3f{1,0,0})};
	auto hit = limen::physics::rayCast(ray, world, 100.0f);
	EXPECT_TRUE(!hit.hit);
})

// two spheres on an axis: origin on a simplex edge sent GJK in circles and aborted EPA
#if 1
TEST(Gjk_SphereSphereOverlap, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& a = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& b = limen::physics::create(world, objB, pod::Sphere{1.0f}, 1.0f);

	a.transform->position = {0,0,0};
	b.transform->position = {1.5f,0,0};

	pod::Simplex simplex;
	bool inside = impl::gjk(a, b, simplex);
	EXPECT_TRUE(inside);
	auto contact = impl::epa(a, b, simplex);
	EXPECT_GT(contact.penetration, 0.0f);
})
#endif

#if 1
TEST(PhysicsStep_Gravity, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create(world, obj, pod::Sphere{1.0f}, 1.0f);
	body.transform->position = {0, 10, 0};
	body.velocity = {0,0,0};

	PHYSICS_STEP(1)

	EXPECT_NEAR(body.transform->position.y, 10.0f + 0.5f * world.gravity.y, 0.15f);
})
#endif

TEST(PhysicsStep_SpherePlane_Bounce, {
	limen::physics::World world;
	limen::Object objSphere, objPlane;

	auto& sphere = limen::physics::create(world, objSphere, pod::Sphere{1.0f}, 1.0f);
	auto& plane  = limen::physics::create(world, objPlane, pod::Plane{{0,1,0}, 0.0f}, 0.0f);

	sphere.transform->position = {0, 2, 0};
	sphere.material.restitution = 1.0f;

	PHYSICS_STEP(1)

	// After bouncing, sphere should be near plane surface, not sinking below
	EXPECT_GE(sphere.transform->position.y, 0.9f);
	EXPECT_LT(fabs(sphere.velocity.y), 10.0f); // should have reversed sign at least once
})

// restitution is leaving speed over arriving speed, e = 1 spheres at 10 m/s part at 10
TEST(PhysicsStep_SphereSphere_RestitutionSpeed, {
	for ( float e : { 0.5f, 0.8f, 1.0f } ) {
		limen::physics::World world;
		world.gravity = {};
		limen::Object objA, objB;

		auto& A = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
		auto& B = limen::physics::create(world, objB, pod::Sphere{1.0f}, 1.0f);
		for ( auto* body : { &A, &B } ) {
			body->material.restitution = e;
			body->material.restitutionCombine = pod::CombineMode::MAX;
		}
		A.transform->position = {-5,0,0};
		B.transform->position = { 5,0,0};
		A.velocity = { 5,0,0};
		B.velocity = {-5,0,0};

		PHYSICS_STEP(3);

		EXPECT_NEAR( A.velocity.x, -5.0f * e, 0.15f );
		EXPECT_NEAR( B.velocity.x,  5.0f * e, 0.15f );
	}
})

TEST(PhysicsStep_AabbStacking, {
	limen::physics::World world;
	limen::Object bottomObj, fallingObj;

	auto& bottom = limen::physics::create(world, bottomObj, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f);
	bottom.transform->position = {0,0,0};

	auto& falling = limen::physics::create(world, fallingObj, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	falling.transform->position = {0,5,0};

	PHYSICS_STEP(5);

	// After time, falling cube should rest on top of static one
	EXPECT_GT(falling.transform->position.y, 1.9f);
	EXPECT_LT(fabs(falling.velocity.y),0.1f);
})

TEST(PhysicsStep_SphereSphere_HeadOn, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& A = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& B = limen::physics::create(world, objB, pod::Sphere{1.0f}, 1.0f);

	A.transform->position = {-5,0,0};
	B.transform->position = { 5,0,0};
	A.velocity = { 5,0,0};
	B.velocity = {-5,0,0};

	PHYSICS_STEP(5);

	// Expect velocities swapped (perfect elastic bounce with equal masses)
	EXPECT_LT(A.velocity.x,0.0f);
	EXPECT_GT(B.velocity.x, 0.0f);
})

TEST(PhysicsStep_RaycastDynamic, {
	limen::physics::World world;
	limen::Object obj;
	world.gravity = {};
	auto& body = limen::physics::create(world, obj, pod::Sphere{1.0f}, 1.0f);
	body.transform->position = {0,0,0};
	body.velocity = {0,0,10};

	PHYSICS_STEP(1);

	pod::Ray ray{ {0,0,-5}, {0,0,1} };
	pod::RayQuery q = limen::physics::rayCast(ray, world, 100.0f);
	EXPECT_TRUE(q.hit);
	EXPECT_LE(fabs(q.contact.point.z - 10.0f), 1.0f); // near where it moved
})

TEST(SphereSphere_TouchingButNotOverlapping, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Sphere{1.0f}, 1.0f);
	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {2.0f,0,0}; // exactly touching

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::sphereSphere(bodyA, bodyB, m);

	EXPECT_TRUE(collided);	   // should count as a collision
	EXPECT_NEAR(m.points[0].penetration, 0.0f, EPS);
})

#if 1
TEST(RaySphere_OriginInside, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create(world, obj, pod::Sphere{2.0f}, 1.0f);
	body.transform->position = {0,0,0};
	body.bounds = impl::computeAABB( body );

	impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );

	pod::Ray ray{ {0,0,0}, {1,0,0} }; // starts inside
	auto q = limen::physics::rayCast(ray, world, 100.0f);

	EXPECT_TRUE(q.hit);
	EXPECT_NEAR(q.contact.penetration, 0.0f, EPS);
})
#endif

TEST(PhysicsStep_StaticFriction_Holds, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
	auto& bodyB  = limen::physics::create(world, objB, pod::Plane{{0,1,0}, 0.0f}, 0.0f);

	world.gravity = {0,-9.81f,0};
	bodyA.transform->position = {0,1.0f,0};
	bodyA.material.staticFriction = 2.0f; // stronger grip to cover solver slop

	// Apply smaller force (well below μ_s * N)
	limen::physics::applyForce(bodyA, {2,0,0});

	PHYSICS_STEP(1);

	EXPECT_NEAR(bodyA.transform->position.x, 0.0f, 0.05f); // allow tiny error
})

TEST(PhysicsStep_StaticFriction_Slips, {
    limen::physics::World world;
    limen::Object objA, objB;

    auto& bodyA = limen::physics::create(world, objA, pod::Sphere{1.0f}, 1.0f);
    auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0}, 0.0f}, 0.0f);

    world.gravity = {0,-9.81f,0};
    bodyA.transform->position = {0,1.0f,0};
    bodyA.material.staticFriction = 1.0f;

    for ( int i = 0; i < 1 * FRAMERATE; i++ ) {
        limen::physics::applyForce(bodyA, {15,0,0});
        limen::physics::step(world, INV_FRAMERATE);
    }

    EXPECT_GT(fabs(bodyA.transform->position.x), 0.1f);
})

// capsule with angularFactor 0 on a 45 degree slope with enough friction is caught where it lands
#if 1
TEST(CapsulePlane_Slope_StaticHold, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,1},0.0f}, 0.0f);

	// Place capsule on slope
	bodyA.transform->position = {0,2,0};
	bodyA.angularFactor = {0,0,0};
	bodyA.material.staticFriction = 2.0f;
	bodyA.material.dynamicFriction = 1.5f;
	bodyB.material.staticFriction = 2.0f;
	bodyB.material.dynamicFriction = 1.5f;

	PHYSICS_STEP(5);

	EXPECT_NEAR(bodyA.transform->position.z, 0.0f, 0.2f); // Held in place
	EXPECT_NEAR(bodyA.velocity.z, 0.0f, 0.05f);
})
#endif

TEST(CapsulePlane_Slope_Slip, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,1},0.0f}, 0.0f);

	bodyA.transform->position = {0,2,0};
	bodyA.material.staticFriction = 0.5f;   // Less than tan(45) => must slip
	bodyA.material.dynamicFriction = 0.5f;

	PHYSICS_STEP(5);

	EXPECT_GT(fabs(bodyA.transform->position.z), 1.0f); // Should have slid downhill
})

TEST(CapsulePlane_RestingContact, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0}, 0.0f}, 0.0f);

	bodyA.transform->position = {0, 1.5f, 0}; // halfHeight=1, radius=0.5, so "foot" at y=0
	bodyA.velocity = {0,0,0};

	PHYSICS_STEP(1);

	// Capsule should rest on the floor at y=1.5
	EXPECT_NEAR(bodyA.transform->position.y, 1.5f, 0.05f);
	EXPECT_NEAR(bodyA.velocity.y, 0.0f, 0.05f); // no jitter
})

TEST(CapsuleAabb_RestingContact, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::AABB{{-5, -1, -5},{5, 0, 5}}, 0.0f);

	bodyA.transform->position = {0, 1.5f, 0};
	bodyA.velocity = {0,0,0};

	PHYSICS_STEP(2);

	EXPECT_NEAR(bodyA.transform->position.y, 1.5f, 0.05f);
	EXPECT_NEAR(bodyA.velocity.y, 0.0f, 0.05f);
})

TEST(CapsulePlane_Settling, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0},0.0f}, 0.0f);

	bodyA.transform->position = {0, 2.0f, 0}; // slightly above
	bodyA.velocity = {0,0,0};
	bodyA.angularFactor = {0,0,0};

	PHYSICS_STEP(3);

	EXPECT_NEAR(bodyA.transform->position.y, 1.5f, 0.05f);
})

#if 1
TEST(CapsulePlane_SlopeStaticFriction, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,1},0.0f}, 0.0f); // 45° slope

	bodyA.transform->position = {0, 3.0f, 0};
	bodyA.angularFactor = {0,0,0}; // see CapsulePlane_Slope_StaticHold
	bodyA.material.staticFriction = 2.0f;
	bodyA.material.dynamicFriction = 1.5f;
	bodyA.material.restitution = 0.0f;
	bodyB.material.staticFriction = 2.0f;
	bodyB.material.dynamicFriction = 1.5f;

	PHYSICS_STEP(4);

	// Should not slide much if static friction is strong
	EXPECT_NEAR(bodyA.transform->position.z, 0.0f, 0.1f);
})
#endif

TEST(CapsuleAabb_StepEdge, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::AABB{{0,-1,-5},{5,0,5}}, 0.0f);

	bodyA.transform->position = {0.25f, 1.5f, 0}; // Capsule foot half on, half off

	PHYSICS_STEP(4);

	// Should not spaz out or fall through
	EXPECT_NEAR(bodyA.transform->position.y, 1.5f, 0.1f);
})

TEST(Diagnostic_CapsuleGrounding, {
	limen::physics::World world;
	limen::Object objA, objFloor;

	// Capsule: radius 0.5, half-height 1.0 (total height 2.0 + end caps)
	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);

	// Test toggle: try both AABB floors and Plane floors.
	bool usePlane = true;
	auto& bodyB = usePlane ? limen::physics::create(world, objFloor, pod::Plane{{0,1,0}, 0.0f}, 0.0f) : limen::physics::create(world, objFloor, pod::AABB{{-5,-1,-5},{5,0,5}}, 0.0f);

	bodyA.transform->position = {0, 3, 0}; // start a little above floor
	bodyA.velocity = {0,0,0};
	bodyA.angularFactor = {0,0,0};

	PHYSICS_STEP(2);

	// Final resting state: should be near Y=1.5 (halfHeight + radius)
	EXPECT_NEAR(bodyA.transform->position.y, 1.5f, 0.1f);
})

TEST(CapsulePlane_ContactNormal, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0,1,0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0},0.0f}, 0.0f);

	bodyA.transform->position = {0,1.5f,0};
	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::capsulePlane(bodyA, bodyB, m);

	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
	if ( !m.points.empty() ) {
		EXPECT_NEAR(m.points[0].normal.y, -1.0f, 1e-3f);
	} else {
		EXPECT_NEAR(1.0f, 0.0f, 0.0f);
	}
})

TEST(AabbPlane_RestingNoSink, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::AABB{{-0.5f,-1.0f,-0.5f},{0.5f,0.0f,0.5f}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0},0}, 0.0f);

	bodyA.transform->position = {0, 2.0f, 0};
	
	PHYSICS_STEP(5);		

	// Expect the box to remain on plane at y=0.0 without sinking further
	EXPECT_NEAR(bodyA.transform->position.y, 1.0f, 0.05f);
	EXPECT_NEAR(bodyA.velocity.y, 0.0f, 0.05f);
})

TEST(CapsuleSphere_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Sphere{0.5f}, 1.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0,0.5f,0}; // overlap

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::capsuleSphere(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(CapsuleSphere_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Sphere{0.5f}, 1.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0,5,0}; // too far

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::capsuleSphere(bodyA, bodyB, m);
	EXPECT_TRUE(!collided);
})


TEST(AabbSphere_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Sphere{0.5f}, 1.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0.75f,0,0}; // Intersecting into box

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::aabbSphere( bodyA, bodyB, m );
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(AabbSphere_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Sphere{0.5f}, 1.0f);

	bodyA.transform->position	= {0,0,0};
	bodyB.transform->position = {5,0,0}; // too far away

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::aabbSphere(bodyA,bodyB,m);
	EXPECT_TRUE(!collided);
})


TEST(AabbPlane_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA   = limen::physics::create(world, objA, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0},0.0f}, 0.0f);

	bodyA.transform->position = {0,0.5f,0}; // half interpenetrating plane

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::aabbPlane(bodyA,bodyB,m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(AabbPlane_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA   = limen::physics::create(world, objA, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::Plane{{0,1,0},0.0f}, 0.0f);

	bodyA.transform->position = {0,5,0}; // clearly above

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::aabbPlane(bodyA,bodyB,m);
	EXPECT_TRUE(!collided);
})


TEST(AabbCapsule_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA	 = limen::physics::create(world, objA, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	auto& bodyB	 = limen::physics::create(world, objB, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0,0.5f,0}; // partially overlapping

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::aabbCapsule(bodyA,bodyB,m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(AabbCapsule_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA	 = limen::physics::create(world, objA, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);
	auto& bodyB	 = limen::physics::create(world, objB, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0,5,0};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::aabbCapsule(bodyA,bodyB,m);
	EXPECT_TRUE(!collided);
})


TEST(SphereCapsule_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{0.5f}, 1.0f);
	auto& bodyB	= limen::physics::create(world, objB, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);

	bodyA.transform->position = {0,0.0f,0};
	bodyB.transform->position	= {0,0.25f,0};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::sphereCapsule(bodyA,bodyB,m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(SphereCapsule_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Sphere{0.5f}, 1.0f);
	auto& bodyB	= limen::physics::create(world, objB, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);

	bodyA.transform->position = {0,5,0};
	bodyB.transform->position	= {0,0,0};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::sphereCapsule(bodyA,bodyB,m);
	EXPECT_TRUE(!collided);
})

TEST(PlanePlane_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA= limen::physics::create(world, objA, pod::Plane{{0,1,0},0.0f}, 0.0f);
	auto& bodyB= limen::physics::create(world, objB, pod::Plane{{0,0,1},0.0f}, 0.0f);

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::planePlane(bodyA,bodyB,m);
	EXPECT_TRUE(!collided); // always false in your engine
})


TEST(PlaneCapsule_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Plane{{0,1,0},0.0f}, 0.0f);
	auto& bodyB   = limen::physics::create(world, objB, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);

	bodyB.transform->position = {0,0.25f,0}; // foot intersecting

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::planeCapsule(bodyA,bodyB,m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(PlaneCapsule_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& bodyA = limen::physics::create(world, objA, pod::Plane{{0,1,0},0.0f}, 0.0f);
	auto& bodyB   = limen::physics::create(world, objB, pod::Capsule{0.5f, pod::Vector3f{0, 1, 0}}, 1.0f);

	bodyB.transform->position = {0,5,0}; // far above

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::planeCapsule(bodyA,bodyB,m);
	EXPECT_TRUE(!collided);
})
TEST(MeshSphere_Collision, {
	limen::physics::World world;
	limen::Object objMesh, objSphere;

	// Create mesh body (a plane on Y=0, size=1)
	auto mesh = impl::generateMesh(1.0f);
	auto& bodyA = limen::physics::create(world, objMesh, mesh, 0.0f); // static mesh
	bodyA.transform->position = {0,0,0};

	// Sphere just above plane, radius 1, intersects
	auto& bodyB = limen::physics::create(world, objSphere, pod::Sphere{2.0f}, 1.0f);
	bodyB.transform->position = {0,0.5f,0}; // half below plane (since plane is at y=0)

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::meshSphere(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
	if ( !m.points.empty() ) EXPECT_GT(m.points[0].penetration, 0.0f);
})

TEST(MeshSphere_NoCollision, {
	limen::physics::World world;
	limen::Object objMesh, objSphere;

	auto mesh = impl::generateMesh(1.0f);
	auto& bodyA = limen::physics::create(world, objMesh, mesh, 0.0f);
	bodyA.transform->position = {0,0,0};

	auto& bodyB = limen::physics::create(world, objSphere, pod::Sphere{0.5f}, 1.0f);
	bodyB.transform->position = {0,5.0f,0}; // far above plane

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::meshSphere(bodyA, bodyB, m);
	EXPECT_FALSE(collided);
})

TEST(MeshAabb_Collision, {
	limen::physics::World world;
	limen::Object objMesh, objBox;

	auto mesh = impl::generateMesh(2.0f);
	auto& bodyA = limen::physics::create(world, objMesh, mesh, 0.0f);
	bodyA.transform->position = {0,0,0};

	pod::AABB box = { {-0.5f,-0.5f,-0.5f}, {0.5f,0.5f,0.5f} };
	auto& bodyB = limen::physics::create(world, objBox, box, 1.0f);
	bodyB.transform->position = {0,0.25f,0}; // overlaps plane

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::meshAabb(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
	EXPECT_TRUE(!m.points.empty());
})

TEST(MeshAabb_NoCollision, {
	limen::physics::World world;
	limen::Object objMesh, objBox;

	auto mesh = impl::generateMesh(2.0f);
	auto& bodyA = limen::physics::create(world, objMesh, mesh, 0.0f);
	bodyA.transform->position = {0,0,0};

	pod::AABB box = { {-0.5f,-0.5f,-0.5f}, {0.5f,0.5f,0.5f} };
	auto& bodyB = limen::physics::create(world, objBox, box, 1.0f);
	bodyB.transform->position = {0,5.0f,0}; // above plane, no overlap

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::meshAabb(bodyA, bodyB, m);
	EXPECT_FALSE(collided);
})

TEST(RayMesh_Hit, {
	limen::physics::World world;
	limen::Object objMesh;

	auto mesh = impl::generateMesh(1.0f);
	auto& bodyA = limen::physics::create(world, objMesh, mesh, 0.0f);
	bodyA.transform->position = {0,0,0};

	impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );

	pod::Ray ray{ {0,1,0}, {0,-1,0} }; // from above, pointing down
	pod::RayQuery hit = limen::physics::rayCast(ray, world, 100.0f);

	EXPECT_TRUE(hit.hit);
	EXPECT_GT(hit.contact.penetration, 0.0f);
})

TEST(RayMesh_Miss, {
	limen::physics::World world;
	limen::Object objMesh;

	auto mesh = impl::generateMesh(1.0f);
	auto& bodyA = limen::physics::create(world, objMesh, mesh, 0.0f);
	bodyA.transform->position = {0,0,0};

	impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );

	pod::Ray ray{ {0,2,0}, {1,0,0} }; // parallel, goes sideways
	pod::RayQuery hit = limen::physics::rayCast(ray, world, 100.0f);

	EXPECT_FALSE(hit.hit);
})

TEST(MeshMesh_Collision, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto mesh = impl::generateMesh(1.0f);

	auto& bodyA = limen::physics::create(world, objA, mesh, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, mesh, 0.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0,0,0}; // same location

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::meshMesh(bodyA, bodyB, m);
	EXPECT_TRUE(collided);
})

TEST(MeshMesh_NoCollision, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto mesh = impl::generateMesh(1.0f);

	auto& bodyA = limen::physics::create(world, objA, mesh, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, mesh, 0.0f);

	bodyA.transform->position = {0,0,0};
	bodyB.transform->position = {0,10.0f,0}; // too far apart

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::meshMesh(bodyA, bodyB, m);
	EXPECT_FALSE(collided);
})

TEST(TriangleTriangle_Collision_SimpleOverlap, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal triA{
		{ { {0,0,0}, {1,0,0}, {0,1,0} } },
		{0,0,1},
	};
	pod::TriangleWithNormal triB{
		{ { {0.2f,0.2f,0}, {0.8f,0.2f,0}, {0.2f,0.8f,0} } },
		{0,0,1},
	};

	auto& bodyA = limen::physics::create( world, objA, triA, 0.0f );
	auto& bodyB = limen::physics::create( world, objB, triB, 0.0f );

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleTriangle(bodyA, bodyB, m);

	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
	if ( !m.points.empty() ) {
		EXPECT_GE(m.points[0].penetration, 0.0f);
		EXPECT_NEAR(limen::vector::norm(m.points[0].normal), 1.0f, EPS);
	}
})

TEST(TriangleTriangle_Collision_CoplanarOverlap, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal triA{
		{ { {0,0,0}, {2,0,0}, {0,2,0} } },
		{0,0,1},
	};
	pod::TriangleWithNormal triB{
		{ { {1,1,0}, {2,1,0}, {1,2,0} } },
		{0,0,1},
	};

	auto& bodyA = limen::physics::create(world, objA, triA, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, triB, 0.0f);

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleTriangle(bodyA, bodyB, m);

	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
})

TEST(TriangleTriangle_Collision_TouchingEdge, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal triA{
		{ { {0,0,0}, {1,0,0}, {0.5f,1,0} } },
		{0,0,1},
	};
	pod::TriangleWithNormal triB{
		{ { {0.5f,1,0}, {1.5f,0,0}, {1,1,0} } },
		{0,0,1},
	};

	auto& bodyA = limen::physics::create(world, objA, triA, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, triB, 0.0f);

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleTriangle(bodyA, bodyB, m);

	// Should still report as collision (tangent contact)
	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
	if(!m.points.empty()) {
		EXPECT_NEAR(limen::vector::norm(m.points[0].normal), 1.0f, EPS);
	}
})

TEST(TriangleAabb_Collision_OverlapCenter, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal tri {
		{ { {0,0,0}, {1,0,0}, {0,1,0} } },
		{0,0,1},
	};

	pod::AABB box = {{0.25f, 0.25f, -0.25f}, {0.75f, 0.75f, +0.25f}};

	auto& bodyA = limen::physics::create( world, objA, tri, 0.0f );
	auto& bodyB = limen::physics::create( world, objB, box, 0.0f );

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleAabb(bodyA, bodyB, m);

	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
	if ( !m.points.empty() ) {
		EXPECT_GE(m.points[0].penetration, 0.0f);
	}
})

TEST(TriangleAabb_Collision_NoOverlap, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal tri {
		{ { {0,0,0}, {1,0,0}, {0,1,0} } },
		{0,0,1},
	};

	pod::AABB box = {{2,2,2}, {3,3,3}};

	auto& bodyA = limen::physics::create( world, objA, tri, 0.0f );
	auto& bodyB = limen::physics::create( world, objB, box, 0.0f );

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleAabb(bodyA, bodyB, m);
	EXPECT_FALSE(collided);
})

TEST(TrianglePlane_Collision_BelowPlane, {
	limen::physics::World world;
	limen::Object objA, objB;

	// Plane: z=0 with upward normal
	pod::Plane plane = { {0,0,1}, 0.0f };

	pod::TriangleWithNormal tri{
		{ { {0,0,-0.1f}, {1,0,-0.1f}, {0,1,-0.1f} } },
		{0,0,1},
	};

	auto& bodyA = limen::physics::create(world, objA, tri, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, plane, 0.0f);

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::trianglePlane(bodyA, bodyB, m);

	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
	if (!m.points.empty()) {
		EXPECT_GE(m.points[0].penetration, 0.0f);
	}
})

TEST(TrianglePlane_NoCollision_AbovePlane, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::Plane plane = { {0,0,1}, 0.0f };

	pod::TriangleWithNormal tri{
		{ { {0,0,1}, {1,0,1}, {0,1,1} } },
		{0,0,-1},
		//{ {0,0,-1}, {0,0,-1}, {0,0,-1} }, // facing down, but above plane
	};

	auto& bodyA = limen::physics::create(world, objA, tri, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, plane, 0.0f);

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::trianglePlane(bodyA, bodyB, m);
	EXPECT_FALSE(collided);
})

TEST(TriangleSphere_Collision_Tangent, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal tri{
		{ { {0,0,0}, {1,0,0}, {0,1,0} } },
		{0,0,1},
	};

	pod::Sphere sphere = { 0.5f }; // radius

	auto& bodyA = limen::physics::create(world, objA, tri, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, sphere, 0.0f);
	bodyB.transform->position = pod::Vector3f{0.25f, 0.25f, 0.5f}; // exactly tangent above

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleSphere(bodyA, bodyB, m);

	// At tangency: considered collision
	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
	if(!m.points.empty()) {
		EXPECT_NEAR(m.points[0].penetration, 0.0f, EPS);
	}
})

TEST(TriangleCapsule_Collision_Overlap, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal tri{
		{ { {0,0,0}, {1,0,0}, {0,1,0} } },
		{0,0,1},
	};

	// Capsule aligned along Z axis, radius 0.2
	pod::Capsule capsule;
	capsule.radius = 0.2f;
	capsule.up = pod::Vector3f{0,1,0} * 1.0f; // segment lengt * 0.5fh
	// placed so capsule overlaps the tri plane
	auto& bodyA = limen::physics::create(world, objA, tri, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, capsule, 0.0f);
	bodyB.transform->position = {0.25f, 0.25f, 0.1f};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleCapsule(bodyA, bodyB, m);

	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
	if(!m.points.empty()) {
		EXPECT_GE(m.points[0].penetration, 0.0f);
	}
})

TEST(TriangleCapsule_Collision_NoOverlap, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal tri{
		{ { {0,0,0}, {1,0,0}, {0,1,0} } },
		{0,0,1},
	};

	pod::Capsule capsule;
	capsule.radius = 0.2f;
	capsule.up = pod::Vector3f{0,1,0} * 1.0f * 0.5f;
	// place it well above the tri plane
	auto& bodyA = limen::physics::create(world, objA, tri, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, capsule, 0.0f);
	bodyB.transform->position = {0.5f, 0.5f, 2.0f};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleCapsule(bodyA, bodyB, m);
	EXPECT_FALSE(collided);
})

TEST(TriangleCapsule_Collision_Tangent, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal tri{
		{ { {0,0,0}, {1,0,0}, {0,1,0} } },
		{0,0,1},
	};

	pod::Capsule capsule;
	capsule.radius = 0.5f;
	capsule.up = pod::Vector3f{0,1,0} * 1.0f * 0.5f;
	auto& bodyA = limen::physics::create(world, objA, tri, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, capsule, 0.0f);
	// place the capsule so its sphere-bottom just kisses the triangle
	bodyB.transform->position = {0.2f, 0.2f, 0.5f};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleCapsule(bodyA, bodyB, m);

	// At tangency, should still count as collision (penetration ≈ 0)
	EXPECT_TRUE(collided);
	EXPECT_FALSE(m.points.empty());
	if(!m.points.empty()) {
		EXPECT_NEAR(m.points[0].penetration, 0.0f, EPS);
	}
})


TEST(TriangleCapsule_Collision_EdgeAlignment, {
	limen::physics::World world;
	limen::Object objA, objB;

	pod::TriangleWithNormal tri{
		{ { {0,0,0}, {2,0,0}, {0,2,0} } },
		{0,0,1},
	};

	pod::Capsule capsule;
	capsule.radius = 0.1f;
	capsule.up = pod::Vector3f{0,1,0} * 2.0f; // segment tall and skinn * 0.5fy
	auto& bodyA = limen::physics::create(world, objA, tri, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, capsule, 0.0f);
	// lay the capsule along edge (x-axis direction near tri’s base)
	bodyB.transform->position = {1.0f, -0.05f, 0.0f};

	bodyA.bounds = impl::computeAABB( bodyA );
	bodyB.bounds = impl::computeAABB( bodyB );

	pod::Manifold m;
	bool collided = impl::triangleCapsule(bodyA, bodyB, m);

	EXPECT_TRUE(collided);
})

TEST(BallSocketJoint_Constraint, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::OBB{ .center = {}, .extent = {1,1,1} }, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::OBB{ .center = {}, .extent = {1,1,1} }, 1.0f);

	bodyA.transform->position = {0, 0, 0};
	bodyB.transform->position = {5, 0, 0};

	pod::Constraint constraint;
	pod::BallSocket ballSocket = {};
	ballSocket.localAnchorA = {1, 0, 0};
	ballSocket.localAnchorB = {-1, 0, 0};

	constraint.type = pod::ConstraintType::HINGE;
	constraint.a = &bodyA;
	constraint.b = &bodyB;
	constraint.ballSocket = ballSocket;

	float dt = 1.0f / 60.0f;

	for (int i = 0; i < 10; ++i) {
		bodyB.velocity.y -= 9.8f * dt;

		for (int solverIters = 0; solverIters < 10; ++solverIters) {
			impl::solveBallSocketConstraint( constraint, dt );
		}
		if ( limen::physics::settings.ngsPositionSolver ) for ( int i = 0; i < 4; ++i ) impl::solveConstraintPosition( constraint );

		bodyB.transform->position += bodyB.velocity * dt;
	}

	auto tA = impl::getTransform(bodyA);
	auto tB = impl::getTransform(bodyB);
	pod::Vector3f worldAnchorA = tA.position + limen::quaternion::rotate(tA.orientation, constraint.ballSocket.localAnchorA);
	pod::Vector3f worldAnchorB = tB.position + limen::quaternion::rotate(tB.orientation, constraint.ballSocket.localAnchorB);

	float errorSq = limen::vector::distanceSquared(worldAnchorA, worldAnchorB);
	EXPECT_LT( errorSq, 0.2f );
})

TEST(Hinge_Constraint, {
	limen::physics::World world;
	limen::Object objA, objB;

	auto& bodyA = limen::physics::create(world, objA, pod::OBB{ .center = {}, .extent = {1,1,1} }, 0.0f);
	auto& bodyB = limen::physics::create(world, objB, pod::OBB{ .center = {}, .extent = {1,1,1} }, 1.0f);

	bodyA.transform->position = {0, 0, 0};
	bodyA.transform->orientation = {0, 0, 0, 1};

	bodyB.transform->position = {3, 1, 0}; // expected to be at {2, 0, 0}
	bodyB.transform->orientation = limen::quaternion::axisAngle({0, 0, 1}, M_PI / 4.0f);

	bodyB.angularVelocity = {0, 2.0f, 0};

	pod::Hinge hinge = {};
	hinge.localAnchorA = {1, 0, 0};
	hinge.localAnchorB = {-1, 0, 0};
	hinge.localAxisA = {0, 1, 0};
	hinge.localAxisB = {0, 1, 0};

	pod::Constraint constraint;
	constraint.type = pod::ConstraintType::HINGE;
	constraint.a = &bodyA;
	constraint.b = &bodyB;
	constraint.hinge = hinge;

	float dt = 1.0f / 60.0f;

	for (int i = 0; i < 20; ++i) {
		bodyB.velocity.y -= 9.81f * dt;

		for (int solverIters = 0; solverIters < 10; ++solverIters) {
			impl::solveHingeConstraint( constraint, dt );
		}
		if ( limen::physics::settings.ngsPositionSolver ) for ( int i = 0; i < 4; ++i ) impl::solveConstraintPosition( constraint );

		bodyB.transform->position += bodyB.velocity * dt;

		float angularSpeed2 = limen::vector::magnitude( bodyB.angularVelocity );
		if ( angularSpeed2 > 0.0001f ) {
			float angularSpeed = std::sqrt( angularSpeed2 );
			pod::Quaternion<> dq = limen::quaternion::axisAngle( bodyB.angularVelocity / angularSpeed, angularSpeed * dt );
			bodyB.transform->orientation = limen::quaternion::multiply(dq, bodyB.transform->orientation);
			bodyB.transform->orientation = limen::quaternion::normalize(bodyB.transform->orientation);
		}
	}

	auto tA = impl::getTransform(bodyA);
	auto tB = impl::getTransform(bodyB);
	pod::Vector3f worldAnchorA = tA.position + limen::quaternion::rotate(tA.orientation, constraint.hinge.localAnchorA);
	pod::Vector3f worldAnchorB = tB.position + limen::quaternion::rotate(tB.orientation, constraint.hinge.localAnchorB);

	float posErrorSq = limen::vector::distanceSquared(worldAnchorA, worldAnchorB);
	EXPECT_LT( posErrorSq, 0.01f );

	pod::Vector3f worldAxisA = limen::quaternion::rotate(tA.orientation, constraint.hinge.localAxisA);
	pod::Vector3f worldAxisB = limen::quaternion::rotate(tB.orientation, constraint.hinge.localAxisB);

	float axisDot = limen::vector::dot(worldAxisA, worldAxisB);
	EXPECT_GT( axisDot, 0.99f );
})

TEST(ConeTwist_Constraint, {
    limen::physics::World world;
    limen::Object objA, objB;

    auto& bodyA = limen::physics::create(world, objA, pod::OBB{ .center = {}, .extent = {1,1,1} }, 0.0f);
    auto& bodyB = limen::physics::create(world, objB, pod::OBB{ .center = {}, .extent = {1,1,1} }, 1.0f);

    bodyA.transform->position = {0, 0, 0};
    bodyA.transform->orientation = {0, 0, 0, 1};

    bodyB.transform->position = {3, 1, 0};
    bodyB.transform->orientation = {0, 0, 0, 1};

    bodyB.angularVelocity = {10.0f, 0.0f, 10.0f};

    pod::ConeTwist coneTwist = {};
    coneTwist.localAnchorA = {1, 0, 0};
    coneTwist.localAnchorB = {-1, 0, 0};

    coneTwist.localTwistAxisA = {1, 0, 0};
    coneTwist.localTwistAxisB = {1, 0, 0};

    coneTwist.localReferenceAxisA = {0, 1, 0};
    coneTwist.localReferenceAxisB = {0, 1, 0};

    coneTwist.swingLimit = M_PI / 4.0f; // 45 degrees
    coneTwist.twistLimit = M_PI / 8.0f; // 22.5 degrees

    pod::Constraint constraint;
    constraint.type = pod::ConstraintType::CONE_TWIST;
    constraint.a = &bodyA;
    constraint.b = &bodyB;
    constraint.coneTwist = coneTwist;

    float dt = 1.0f / 60.0f;

    for (int i = 0; i < 60; ++i) {
        bodyB.velocity.y -= 9.81f * dt;

        for (int solverIters = 0; solverIters < 10; ++solverIters) {
        	impl::solveConeTwistConstraint( constraint, dt );
        }
        if ( limen::physics::settings.ngsPositionSolver ) for ( int i = 0; i < 4; ++i ) impl::solveConstraintPosition( constraint );

        bodyB.transform->position += bodyB.velocity * dt;

        float angularSpeedSq = limen::vector::dot(bodyB.angularVelocity, bodyB.angularVelocity);
        if ( angularSpeedSq > 0.0001f ) {
            float angularSpeed = std::sqrt( angularSpeedSq );
            pod::Quaternion<> dq = limen::quaternion::axisAngle( bodyB.angularVelocity / angularSpeed, angularSpeed * dt );
            bodyB.transform->orientation = limen::quaternion::multiply(dq, bodyB.transform->orientation);
            bodyB.transform->orientation = limen::quaternion::normalize(bodyB.transform->orientation);
        }
    }

    auto tA = impl::getTransform(bodyA);
    auto tB = impl::getTransform(bodyB);

    pod::Vector3f worldAnchorA = tA.position + limen::quaternion::rotate(tA.orientation, constraint.coneTwist.localAnchorA);
    pod::Vector3f worldAnchorB = tB.position + limen::quaternion::rotate(tB.orientation, constraint.coneTwist.localAnchorB);

    float posErrorSq = limen::vector::distanceSquared(worldAnchorA, worldAnchorB);
    EXPECT_LT( posErrorSq, 0.01f );

    pod::Vector3f worldTwistA = limen::quaternion::rotate(tA.orientation, constraint.coneTwist.localTwistAxisA);
    pod::Vector3f worldTwistB = limen::quaternion::rotate(tB.orientation, constraint.coneTwist.localTwistAxisB);

    float swingDot = limen::vector::dot(worldTwistA, worldTwistB);

    swingDot = std::clamp(swingDot, -1.0f, 1.0f);
    float swingAngle = std::acos(swingDot);

    EXPECT_LE( swingAngle, coneTwist.swingLimit + 0.05f );

    pod::Vector3f worldRefA = limen::quaternion::rotate(tA.orientation, constraint.coneTwist.localReferenceAxisA);
    pod::Vector3f worldRefB = limen::quaternion::rotate(tB.orientation, constraint.coneTwist.localReferenceAxisB);

    pod::Vector3f projectedRefB = worldRefB - (worldTwistA * limen::vector::dot(worldRefB, worldTwistA));
    float projectedLength2 = limen::vector::dot(projectedRefB, projectedRefB);
    if ( projectedLength2 > 0.0001f ) {
        projectedRefB = projectedRefB / std::sqrt(projectedLength2);

        pod::Vector3f crossRef = limen::vector::cross(worldRefA, projectedRefB);
        float sinTheta = limen::vector::dot(crossRef, worldTwistA);
        float cosTheta = limen::vector::dot(worldRefA, projectedRefB);
        float twistAngle = std::atan2(sinTheta, cosTheta);

        EXPECT_LE( std::fabs(twistAngle), coneTwist.twistLimit + 0.05f );
    }
})

TEST(DistanceJoint_Constraint, {
    limen::physics::World world;
    limen::Object objA, objB;

    auto& bodyA = limen::physics::create(world, objA, pod::OBB{ .center = {}, .extent = {1,1,1} }, 0.0f);
    auto& bodyB = limen::physics::create(world, objB, pod::OBB{ .center = {}, .extent = {1,1,1} }, 1.0f);

    bodyA.transform->position = {0, 10, 0};
    bodyB.transform->position = {0, 5, 0};

    pod::Constraint constraint;
    constraint.type = pod::ConstraintType::DISTANCE;
    constraint.a = &bodyA;
    constraint.b = &bodyB;

    constraint.distance.localAnchorA = {0, 0, 0};
    constraint.distance.localAnchorB = {0, 0, 0};
    constraint.distance.targetDistance = 5.0f;
    constraint.distance.isRope = false;
    constraint.distance.accumulatedImpulse = 0.0f;

    float dt = 1.0f / 60.0f;

    for (int i = 0; i < 60; ++i) {
        bodyB.velocity.y -= 9.8f * dt;

        for (int solverIters = 0; solverIters < 10; ++solverIters) {
            impl::solveDistanceConstraint( constraint, dt );
        }

        bodyB.transform->position += bodyB.velocity * dt;
    }

    auto tA = impl::getTransform(bodyA);
    auto tB = impl::getTransform(bodyB);
    pod::Vector3f worldAnchorA = tA.position + limen::quaternion::rotate(tA.orientation, constraint.distance.localAnchorA);
    pod::Vector3f worldAnchorB = tB.position + limen::quaternion::rotate(tB.orientation, constraint.distance.localAnchorB);

    float currentDistance = std::sqrt(limen::vector::distanceSquared(worldAnchorA, worldAnchorB));
    float error = std::abs(currentDistance - constraint.distance.targetDistance);

    EXPECT_LT( error, 0.1f );
})

TEST(WeldJoint_Constraint, {
    limen::physics::World world;
    limen::Object objA, objB;

    auto& bodyA = limen::physics::create(world, objA, pod::OBB{ .center = {}, .extent = {1,1,1} }, 0.0f);
    auto& bodyB = limen::physics::create(world, objB, pod::OBB{ .center = {}, .extent = {1,1,1} }, 1.0f);

    bodyA.transform->position = {0, 0, 0};
    bodyB.transform->position = {2, 0, 0};

    pod::Constraint constraint;
    constraint.type = pod::ConstraintType::WELD;
    constraint.a = &bodyA;
    constraint.b = &bodyB;

    constraint.weld.localAnchorA = {1, 0, 0};
    constraint.weld.localAnchorB = {-1, 0, 0};
    constraint.weld.localAxisA = {1, 0, 0};
    constraint.weld.localAxisB = {1, 0, 0};
    constraint.weld.localReferenceAxisA = {0, 1, 0};
    constraint.weld.localReferenceAxisB = {0, 1, 0};

    float dt = 1.0f / 60.0f;

    for (int i = 0; i < 30; ++i) {
        bodyB.velocity.y -= 10.0f * dt;
        bodyB.angularVelocity.z += 5.0f * dt;

        for (int solverIters = 0; solverIters < 10; ++solverIters) {
            impl::solveWeldConstraint( constraint, dt );
        }

        bodyB.transform->position += bodyB.velocity * dt;
    }

    auto tA = impl::getTransform(bodyA);
    auto tB = impl::getTransform(bodyB);
    pod::Vector3f worldAnchorA = tA.position + limen::quaternion::rotate(tA.orientation, constraint.weld.localAnchorA);
    pod::Vector3f worldAnchorB = tB.position + limen::quaternion::rotate(tB.orientation, constraint.weld.localAnchorB);

    float posErrorSq = limen::vector::distanceSquared(worldAnchorA, worldAnchorB);
    EXPECT_LT( posErrorSq, 0.1f );
})

TEST(SliderJoint_Constraint, {
    limen::physics::World world;
    limen::Object objA, objB;

    auto& bodyA = limen::physics::create(world, objA, pod::OBB{ .center = {}, .extent = {1,1,1} }, 0.0f);
    auto& bodyB = limen::physics::create(world, objB, pod::OBB{ .center = {}, .extent = {1,1,1} }, 1.0f);

    bodyA.transform->position = {0, 0, 0};
    bodyB.transform->position = {2, 0, 0};

    pod::Constraint constraint;
    constraint.type = pod::ConstraintType::SLIDER;
    constraint.a = &bodyA;
    constraint.b = &bodyB;

    constraint.slider.localAnchorA = {0, 0, 0};
    constraint.slider.localAnchorB = {0, 0, 0};
    constraint.slider.localAxisA = {1, 0, 0};
    constraint.slider.localAxisB = {1, 0, 0};
    constraint.slider.localReferenceAxisA = {0, 1, 0};
    constraint.slider.localReferenceAxisB = {0, 1, 0};
    constraint.slider.lowerLimit = -5.0f;
    constraint.slider.upperLimit = 5.0f;

    float dt = 1.0f / 60.0f;

    for (int i = 0; i < 60; ++i) {
        bodyB.velocity.x += 50.0f * dt;

        for (int solverIters = 0; solverIters < 10; ++solverIters) {
            impl::solveSliderConstraint( constraint, dt );
        }

        bodyB.transform->position += bodyB.velocity * dt;
    }

    auto tA = impl::getTransform(bodyA);
    auto tB = impl::getTransform(bodyB);
    pod::Vector3f relPos = tB.position - tA.position;
    float slideDistance = limen::vector::dot(relPos, constraint.slider.localAxisA);

    EXPECT_LT( slideDistance, constraint.slider.upperLimit + 0.2f );
})

TEST(SpringJoint_Constraint, {
    limen::physics::World world;
    limen::Object objA, objB;

    auto& bodyA = limen::physics::create(world, objA, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f);
    auto& bodyB = limen::physics::create(world, objB, pod::AABB{{-1,-1,-1},{1,1,1}}, 1.0f);

    bodyA.transform->position = {0, 10, 0};
    bodyB.transform->position = {0, 0, 0};

    pod::Constraint constraint;
    constraint.type = pod::ConstraintType::SPRING;
    constraint.a = &bodyA;
    constraint.b = &bodyB;

    constraint.spring.localAnchorA = {0, 0, 0};
    constraint.spring.localAnchorB = {0, 0, 0};
    constraint.spring.restLength = 5.0f;
    constraint.spring.stiffness = 50.0f;
    constraint.spring.damping = 5.0f;
    constraint.spring.accumulatedImpulse = 0.0f;

    float dt = 1.0f / 60.0f;

    for (int i = 0; i < 180; ++i) {
        bodyB.velocity.y -= 9.8f * dt;

        for (int solverIters = 0; solverIters < 10; ++solverIters) {
            impl::solveSpringConstraint( constraint, dt );
        }

        bodyB.transform->position += bodyB.velocity * dt;
    }

    auto tA = impl::getTransform(bodyA);
    auto tB = impl::getTransform(bodyB);
    float distance = std::sqrt(limen::vector::distanceSquared(tA.position, tB.position));

    EXPECT_LT( distance, constraint.spring.restLength + 2.0f );
    EXPECT_GT( distance, constraint.spring.restLength - 0.1f );
})

// ---- render interpolation (PhysicsBody::Pose, sync() / present()) ----
namespace {
	// restores the settings these tests change
	struct SettingsGuard {
		pod::PhysicsSettings saved = limen::physics::settings;
		SettingsGuard( bool interpolate ) {
			auto& settings = limen::physics::settings;
			settings.interpolate = interpolate;
			settings.fixedStep = true;
			settings.timestep = 1.0f / 60.0f;
			settings.substeps = 1;
			settings.debugDraw.mask = pod::Collider::CATEGORY_NONE;
		}
		~SettingsGuard() { limen::physics::settings = saved; }
	};
	limen::stl::vector<float> freeFall( float y, int steps ) {
		limen::physics::World world;
		limen::Object obj;
		auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
		body.transform->position = { 0, y, 0 };
		limen::stl::vector<float> positions = { y };
		for ( int i = 0; i < steps; ++i ) {
			limen::physics::step( world, limen::physics::settings.timestep );
			positions.emplace_back( body.transform->position.y );
		}
		return positions;
	}
}

// ticks shorter than a step: presented position is the lerp of the last two steps
TEST(PhysicsInterpolation_MatchesTheSteps, {
	SettingsGuard guard( true );
	const float timestep = limen::physics::settings.timestep;
	const float tick = 0.37f * timestep;
	const auto reference = freeFall( 10.0f, 16 );

	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	auto& entity = obj.getComponent<pod::Transform<>>();
	entity.position = { 0, 10, 0 };

	float previous = 10.0f;
	bool alwaysMoved = true, matches = true;
	for ( int k = 1; k <= 40; ++k ) {
		limen::physics::tick( world, tick );
		float y = entity.position.y;
		// nothing to interpolate before the first step, bodies move with the last solve's velocity
		if ( k * tick >= 2.0f * timestep && !( y < previous ) ) alwaysMoved = false;
		previous = y;

		float elapsed = tick * k;
		int steps = (int) std::floor( elapsed / timestep + 1.0e-4f );
		float alpha = elapsed / timestep - steps;
		if ( steps + 1 >= (int) reference.size() ) break;
		float expected = steps == 0 ? reference[0] : reference[steps - 1] + ( reference[steps] - reference[steps - 1] ) * alpha;
		if ( std::fabs( y - expected ) > 2.0e-3f ) matches = false;
	}
	EXPECT_TRUE( alwaysMoved );
	EXPECT_TRUE( matches );
})

// without interpolation the transform is the last step's, ticks with no step leave it
TEST(PhysicsInterpolation_OffIsTheLastStep, {
	SettingsGuard guard( false );
	const float timestep = limen::physics::settings.timestep;
	const auto reference = freeFall( 10.0f, 6 );

	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	auto& entity = obj.getComponent<pod::Transform<>>();
	entity.position = { 0, 10, 0 };

	for ( int k = 1; k <= 5; ++k ) {
		limen::physics::tick( world, timestep );
		EXPECT_NEAR( entity.position.y, reference[k], 1.0e-5f );
	}
	float before = entity.position.y;
	limen::physics::tick( world, 0.3f * timestep );
	EXPECT_EQ( entity.position.y, before );
})

TEST(PhysicsInterpolation_AdoptsExternalWrites, {
	SettingsGuard guard( true );
	const float timestep = limen::physics::settings.timestep;

	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	auto& entity = obj.getComponent<pod::Transform<>>();
	entity.position = { 0, 10, 0 };

	for ( int k = 0; k < 5; ++k ) limen::physics::tick( world, 0.6f * timestep );
	float y = entity.position.y;
	EXPECT_LT( y, 10.0f );

	// teleport sideways: x is taken as written, y carries on
	entity.position.x = 5.0f;
	limen::physics::tick( world, 0.3f * timestep );
	EXPECT_NEAR( entity.position.x, 5.0f, 1.0e-6f );
	EXPECT_LT( entity.position.y, y );
	y = entity.position.y;

	// turn it: the position keeps interpolating and the turn is kept
	auto turned = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.0f );
	entity.orientation = turned;
	limen::physics::tick( world, 0.3f * timestep );
	EXPECT_NEAR( entity.orientation.y, turned.y, 1.0e-4f );
	EXPECT_NEAR( entity.position.x, 5.0f, 1.0e-6f );
	EXPECT_LT( entity.position.y, y );
})

// a turn applied to the sim (applyRotation: the player's mouse) in the tick its entity's place is also written (a step up) is kept, the place
// taken as written
TEST(PhysicsInterpolation_ATurnKeptWhenThePlaceIsWrittenToo, {
	SettingsGuard guard( true );
	const float timestep = limen::physics::settings.timestep;

	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	auto& entity = obj.getComponent<pod::Transform<>>();
	entity.position = { 0, 10, 0 };
	for ( int k = 0; k < 3; ++k ) limen::physics::tick( world, timestep );

	limen::physics::applyRotation( body, pod::Vector3f{ 0, 1, 0 }, 1.0f );
	entity.position.y += 0.1f;
	const float x = entity.position.x;
	for ( int k = 0; k < 2; ++k ) limen::physics::tick( world, timestep );
	const auto turned = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.0f );
	EXPECT_NEAR( std::fabs( limen::vector::dot( entity.orientation, turned ) ), 1.0f, 1.0e-4f );
	EXPECT_NEAR( entity.position.x, x, 1.0e-5f );
})

// a shift moves a body with what it is presented between: on a tick with no step it goes on falling from where it was put (a place written is
// taken as it is and shown still that tick)
TEST(PhysicsInterpolation_AShiftKeepsItsMotion, {
	SettingsGuard guard( true );
	const float timestep = limen::physics::settings.timestep;

	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	auto& entity = obj.getComponent<pod::Transform<>>();
	entity.position = { 0, 10, 0 };

	for ( int k = 0; k < 5; ++k ) limen::physics::tick( world, 0.6f * timestep );
	const float y = entity.position.y;
	limen::physics::shift( body, { 1.0f, 0.5f, 0.0f } );
	limen::physics::tick( world, 0.3f * timestep ); // (no step: what is shown is between the last two)
	EXPECT_NEAR( entity.position.x, 1.0f, 1.0e-6f );
	EXPECT_LT( entity.position.y, y + 0.5f );
	EXPECT_GT( entity.position.y, y + 0.4f );
	EXPECT_NEAR( body.sim.position.x, 1.0f, 1.0e-6f );
})

// the sim never writes the entity's transform (that raced async physics): step() moves the pose, present() the transform
TEST(PhysicsInterpolation_StepLeavesTheTransformAlone, {
	SettingsGuard guard( true );
	const float timestep = limen::physics::settings.timestep;

	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	auto& entity = obj.getComponent<pod::Transform<>>();
	entity.position = { 0, 10, 0 };

	limen::physics::sync( world );
	for ( int k = 0; k < 4; ++k ) limen::physics::step( world, timestep );
	EXPECT_EQ( entity.position.y, 10.0f );
	EXPECT_LT( body.sim.position.y, 10.0f );
	EXPECT_TRUE( body.transform == &body.sim );

	limen::physics::tick( world, 1.5f * timestep ); // one fixed step, half of the next
	EXPECT_NEAR( entity.position.y, 0.5f * ( body.pose.prevPosition.y + body.pose.currPosition.y ), 1.0e-5f );
	EXPECT_LT( entity.position.y, 10.0f );
})



// compound bodies share the first one's sim transform, the first is bridged
TEST(PhysicsBridge_ACompoundSharesOneSimTransform, {
	limen::physics::World world;
	limen::Object obj;
	auto& a = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	auto& b = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	EXPECT_TRUE( a.transform == &a.sim );
	EXPECT_TRUE( b.transform == &a.sim );
	EXPECT_TRUE( a.owner == &a );
	EXPECT_TRUE( b.owner == &a );
	EXPECT_TRUE( a.entityTransform == b.entityTransform );
	limen::physics::destroy( obj );
})

TEST(PhysicsBridge_AStaticBodyFollowsItsParent, {
	SettingsGuard guard( false );
	limen::physics::World world;
	limen::Object parentObj, childObj;
	auto& parent = parentObj.getComponent<pod::Transform<>>();
	auto& child = childObj.getComponent<pod::Transform<>>();
	auto& body = limen::physics::create( world, childObj, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f );
	child.reference = &parent;
	parent.position = { 10, 0, 0 };
	child.position = { 1, 0, 0 };
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_NEAR( body.sim.position.x, 11.0f, 1.0e-5f );
	parent.position = { 15, 0, 0 };
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_NEAR( body.sim.position.x, 16.0f, 1.0e-5f );
	EXPECT_NEAR( child.position.x, 1.0f, 1.0e-6f );
	limen::physics::destroy( childObj );
})

// a door turning on its hinge calls applyRotation each tick, a static or kinematic body's sim transform under a reference must keep it
TEST(PhysicsBridge_ApplyRotationReachesTheEntityOfAKinematicBodyUnderAParent, {
	SettingsGuard guard( false );
	limen::physics::World world;
	limen::Object parentObj, childObj;
	auto& parent = parentObj.getComponent<pod::Transform<>>();
	auto& child = childObj.getComponent<pod::Transform<>>();
	auto& body = limen::physics::create( world, childObj, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f );
	child.reference = &parent;
	parent.position = { 10, 0, 0 };
	child.position = { 1, 0, 0 };
	limen::physics::tick( world, 1.0f / 60.0f );
	const pod::Quaternion<> step = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 0.05f );
	for ( int i = 0; i < 10; ++i ) {
		limen::physics::applyRotation( body, step );
		limen::physics::tick( world, 1.0f / 60.0f );
	}
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_NEAR( child.orientation.y, std::sin( 0.25f ), 1.0e-3f ); // 10 * 0.05 rad about y
	EXPECT_NEAR( child.orientation.w, std::cos( 0.25f ), 1.0e-3f );
	EXPECT_NEAR( body.sim.orientation.y, std::sin( 0.25f ), 1.0e-3f ); // and the simulation agrees
	EXPECT_NEAR( child.position.x, 1.0f, 1.0e-5f ); // turning did not move it
	limen::physics::destroy( childObj );
})
TEST(PhysicsBridge_ApplyRotationReachesTheEntityOfABodyWithNoParent, {
	SettingsGuard guard( false );
	limen::physics::World world;
	limen::Object obj;
	auto& transform = obj.getComponent<pod::Transform<>>();
	auto& body = limen::physics::create( world, obj, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f );
	transform.position = { 3, 0, 0 };
	limen::physics::tick( world, 1.0f / 60.0f );
	const pod::Quaternion<> step = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 0.05f );
	for ( int i = 0; i < 10; ++i ) {
		limen::physics::applyRotation( body, step );
		limen::physics::tick( world, 1.0f / 60.0f );
	}
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_NEAR( transform.orientation.y, std::sin( 0.25f ), 1.0e-3f );
	EXPECT_NEAR( transform.position.x, 3.0f, 1.0e-5f );
	limen::physics::destroy( obj );
})

// a dynamic body's world pose is its own: the parent moving doesn't carry it
TEST(PhysicsBridge_ADynamicBodyKeepsItsWorldPoseWhenItsParentMoves, {
	SettingsGuard guard( false );
	limen::physics::World world;
	world.gravity = {};
	limen::Object parentObj, childObj;
	auto& parent = parentObj.getComponent<pod::Transform<>>();
	auto& child = childObj.getComponent<pod::Transform<>>();
	auto& body = limen::physics::create( world, childObj, pod::Sphere{1.0f}, 1.0f );
	child.reference = &parent;
	parent.position = { 10, 0, 0 };
	child.position = { 1, 0, 0 };
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_NEAR( body.sim.position.x, 11.0f, 1.0e-4f );
	parent.position = { 15, 0, 0 };
	for ( int i = 0; i < 4; ++i ) limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_NEAR( body.sim.position.x, 11.0f, 1.0e-3f ); // not carried
	EXPECT_NEAR( limen::transform::flatten( child ).position.x, body.sim.position.x, 1.0e-3f ); // and the entity is where the body is
	limen::physics::destroy( childObj );
})

// a chain of bodies (ragdoll limbs): the parent moves, the child simulates on its own, its transform is relative to the parent's body not to where its entity was left
TEST(PhysicsBridge_AChainOfBodiesIsConsistentAtOnePointInTime, {
	SettingsGuard guard( false );
	limen::physics::World world;
	world.gravity = {};
	limen::Object parentObj, childObj;
	auto& parentBody = limen::physics::create( world, parentObj, pod::Sphere{1.0f}, 1.0f );
	auto& childBody = limen::physics::create( world, childObj, pod::Sphere{1.0f}, 1.0f );
	auto& parent = parentObj.getComponent<pod::Transform<>>();
	auto& child = childObj.getComponent<pod::Transform<>>();
	child.reference = &parent;
	parent.position = { 0, 0, 0 };
	child.position = { 5, 0, 0 };
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_TRUE( childBody.parent == &parentBody );
	limen::physics::setVelocity( parentBody, { 1, 0, 0 } );
	for ( int i = 0; i < 60; ++i ) {
		limen::physics::tick( world, 1.0f / 60.0f );
		EXPECT_NEAR( limen::transform::flatten( child ).position.x, childBody.sim.position.x, 1.0e-3f ); // the same point in time, every tick
	}
	EXPECT_GT( parentBody.sim.position.x, 0.5f );
	EXPECT_NEAR( childBody.sim.position.x, 5.0f, 1.0e-3f );
	limen::physics::destroy( childObj );
	limen::physics::destroy( parentObj );
})

// destroyed parent body is forgotten, child's transform is parented under the entity again
TEST(PhysicsBridge_ADestroyedParentBodyIsForgotten, {
	SettingsGuard guard( false );
	limen::physics::World world;
	world.gravity = {};
	limen::Object parentObj, childObj;
	auto& parentBody = limen::physics::create( world, parentObj, pod::Sphere{1.0f}, 1.0f );
	auto& childBody = limen::physics::create( world, childObj, pod::Sphere{1.0f}, 1.0f );
	auto& parent = parentObj.getComponent<pod::Transform<>>();
	auto& child = childObj.getComponent<pod::Transform<>>();
	child.reference = &parent;
	child.position = { 5, 0, 0 };
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_TRUE( childBody.parent == &parentBody );
	limen::physics::destroy( parentObj );
	EXPECT_TRUE( childBody.parent == NULL );
	limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_TRUE( childBody.parent == NULL );
	limen::physics::destroy( childObj );
})

// ---- activity and islands ----

// waking an already awake still static body hasn't moved it, the static BVH must not be rebuilt
// scripts call setVelocity on doors every frame, which rebuilt the whole static BVH each step
TEST(PhysicsActivity_WakingAStillStaticBodyKeepsTheBvh, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f );
	body.transform->position = { 3, 0, 0 };
	limen::physics::update( body );

	world.staticBvh.dirty = false;
	impl::wakeBody( body );
	EXPECT_FALSE( world.staticBvh.dirty );

	// it moved (a sliding door): the BVH has to follow
	body.transform->position.x = 4.0f;
	impl::wakeBody( body );
	EXPECT_TRUE( world.staticBvh.dirty );

	// it was asleep: bounds may be stale, so it is dirtied too
	world.staticBvh.dirty = false;
	impl::sleepBody( body );
	impl::wakeBody( body );
	EXPECT_TRUE( world.staticBvh.dirty );
})

// a frozen body has no mass, nothing wakes or moves it, thawed it has its mass again
TEST(PhysicsBroadphase_ABvhThatIsDirtyIsRebuiltWithoutReadingBodiesItsIndicesAreNotOf, {
	limen::physics::World world;
	limen::Object a, b, c;
	auto& bodyA = limen::physics::create( world, a, pod::Sphere{ 0.5f }, 1.0f );
	auto& bodyB = limen::physics::create( world, b, pod::Sphere{ 0.5f }, 1.0f );
	auto& bodyC = limen::physics::create( world, c, pod::Sphere{ 0.5f }, 1.0f );
	bodyA.transform->position = { 0, 0, 0 }; bodyB.transform->position = { 5, 0, 0 }; bodyC.transform->position = { 10, 0, 0 };
	for ( auto* body : { &bodyA, &bodyB, &bodyC } ) body->bounds = impl::computeAABB( *body );
	limen::stl::vector<pod::PhysicsBody*> three = { &bodyA, &bodyB, &bodyC };
	pod::BVH bvh;
	impl::buildBroadphaseBVH( bvh, three, 1, false, false );
	EXPECT_FALSE( bvh.indices.empty() );
	EXPECT_FALSE( bvh.dirty );
	limen::stl::vector<pod::PhysicsBody*> one = { &bodyA };
	bvh.dirty = true;
	EXPECT_TRUE( impl::decideBVHUpdate( bvh, one, limen::physics::settings.bvhUpdatePolicy, 1 ) == pod::BVH::UpdatePolicy::Decision::REBUILD );
	limen::physics::destroy( a ); limen::physics::destroy( b ); limen::physics::destroy( c );
})

TEST(PhysicsReferences_ABodyOfAMeshOrAHullIsFoundByTheMeshItHasForItsCollider, {
	limen::physics::World world;
	limen::Object object, hullObject, sphere;
	auto mesh = impl::generateMesh(), other = impl::generateMesh();
	EXPECT_FALSE( limen::physics::references( world, mesh ) );

	auto& body = limen::physics::create( world, object, 0.0f );
	limen::physics::initialize( body, mesh, false );
	bool unknown = false;
	EXPECT_TRUE( limen::physics::references( world, mesh, &unknown ) ); EXPECT_FALSE( unknown );
	EXPECT_FALSE( limen::physics::references( world, other ) );
	limen::physics::destroy( object );
	EXPECT_FALSE( limen::physics::references( world, mesh ) );

	// a hull reads the mesh too, a body with no mesh has none to read
	auto& hull = limen::physics::create( world, hullObject, 1.0f );
	limen::physics::initialize( hull, mesh, true );
	EXPECT_TRUE( limen::physics::references( world, mesh ) );
	limen::physics::destroy( hullObject );
	auto& ball = limen::physics::create( world, sphere, 1.0f );
	limen::physics::initialize( ball, pod::Sphere{ 1.0f } );
	EXPECT_FALSE( limen::physics::references( world, mesh ) );
	limen::physics::destroy( sphere );
})

TEST(PhysicsFreeze_AFrozenBodyHasNoMassAndNothingMovesItUntilItIsThawed, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::AABB{{-1,-1,-1},{1,1,1}}, 2.0f );
	const float inverseMass = body.inverseMass;
	EXPECT_TRUE( inverseMass > 0.0f );
	limen::physics::freeze( body );
	EXPECT_TRUE( body.activity.frozen );
	EXPECT_FLOAT_EQ( body.inverseMass, 0.0f );
	EXPECT_TRUE( world.staticBvh.dirty );
	impl::wakeBody( body );
	EXPECT_FLOAT_EQ( body.inverseMass, 0.0f );
	// gameplay that doesn't know it's frozen: a massless body takes no impulse
	limen::physics::applyImpulse( body, { 5, 0, 0 } );
	limen::physics::setVelocity( body, { 0, 3, 0 } );
	limen::physics::freeze( body ); // again: nothing
	EXPECT_FLOAT_EQ( body.activity.frozenInverseMass, inverseMass );
	limen::physics::freeze( body, false );
	EXPECT_FALSE( body.activity.frozen );
	EXPECT_FLOAT_EQ( body.inverseMass, inverseMass );
	EXPECT_TRUE( body.activity.awake );
	EXPECT_FLOAT_EQ( body.velocity.x, 0.0f ); EXPECT_FLOAT_EQ( body.velocity.y, 0.0f );
})

TEST(PhysicsFreeze_AFrozenBodyDoesNotFallAndAThawedOneDoes, {
	limen::physics::World world;
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	body.transform->position = {0, 10, 0};
	limen::physics::freeze( body );
	PHYSICS_STEP(1)
	EXPECT_NEAR( body.transform->position.y, 10.0f, 1.0e-4f );
	limen::physics::freeze( body, false );
	PHYSICS_STEP(1)
	EXPECT_LT( body.transform->position.y, 8.0f );
})

TEST(PhysicsFreeze_ABodyThatFallsOnAFrozenOneStopsOnItAsOnOneThatNeverHadMassAndAFrozenOneThatHasNoMassIsLeftAlone, {
	float landed[2] = {};
	for ( int frozen = 0; frozen < 2; ++frozen ) {
		limen::physics::World world;
		limen::Object objFloor, objUnder, objOver;
		auto& floor = limen::physics::create( world, objFloor, pod::Plane{{0,1,0}, 0.0f}, 0.0f );
		auto& under = limen::physics::create( world, objUnder, pod::Sphere{1.0f}, frozen ? 1.0f : 0.0f );
		auto& over = limen::physics::create( world, objOver, pod::Sphere{1.0f}, 1.0f );
		under.transform->position = { 0, 1.0f, 0 };
		over.transform->position = { 0, 6.0f, 0 };
		if ( frozen ) {
			limen::physics::freeze( under );
			limen::physics::freeze( floor ); // no mass: there is nothing to stop
			EXPECT_FALSE( floor.activity.frozen );
		}
		PHYSICS_STEP(2)
		EXPECT_NEAR( under.transform->position.y, 1.0f, 1.0e-3f );
		landed[frozen] = over.transform->position.y;
	}
	EXPECT_NEAR( landed[1], landed[0], 1.0e-3f );
})

TEST(PhysicsIslands_GroupTouchingDynamicBodies, {
	limen::physics::World world;
	limen::Object objA, objB, objC, objS;
	auto& a = limen::physics::create( world, objA, pod::Sphere{1.0f}, 1.0f );
	auto& b = limen::physics::create( world, objB, pod::Sphere{1.0f}, 1.0f );
	auto& c = limen::physics::create( world, objC, pod::Sphere{1.0f}, 1.0f );
	auto& s = limen::physics::create( world, objS, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f );
	// bodies: 0 = a, 1 = b, 2 = c, 3 = s

	limen::stl::vector<pod::Island> islands;
	{
		pod::BVH::pairs_t pairs;
		pairs.emplace_back( 0, 1 ); // a-b
		pairs.emplace_back( 0, 3 ); // a-s
		pairs.emplace_back( 2, 3 );
		impl::buildIslands( pairs, world.bodies, world.constraints, islands );
		EXPECT_EQ( islands.size(), (size_t) 2 );
		if ( islands.size() == 2 ) {
			EXPECT_EQ( islands[0].indices.size(), (size_t) 2 );
			EXPECT_EQ( islands[1].indices.size(), (size_t) 1 );
			EXPECT_EQ( islands[0].pairs.size(), (size_t) 2 ); // a-b, a-s
			EXPECT_EQ( islands[1].pairs.size(), (size_t) 1 ); // c-s
		}
	}
	{
		// a constraint between b and c joins everything
		pod::Constraint constraint;
		constraint.type = pod::ConstraintType::DISTANCE;
		constraint.a = &b;
		constraint.b = &c;
		world.constraints.emplace_back( &constraint );
		pod::BVH::pairs_t pairs;
		pairs.emplace_back( 0, 1 );
		impl::buildIslands( pairs, world.bodies, world.constraints, islands );
		world.constraints.clear();
		EXPECT_EQ( islands.size(), (size_t) 1 );
		if ( islands.size() == 1 ) {
			EXPECT_EQ( islands[0].indices.size(), (size_t) 3 );
			EXPECT_EQ( islands[0].constraints.size(), (size_t) 1 );
		}
	}
})


// ---- world bookkeeping ----

// planes are unit vectors, {0,3,4} offset 5 is n = {0,.6,.8} offset 1
TEST(PhysicsPlane_IsNormalizedWhenCreated, {
	limen::physics::World world;
	limen::Object objPlane, objSphere;
	auto& plane = limen::physics::create( world, objPlane, pod::Plane{ {0,3,4}, 5.0f }, 0.0f );
	EXPECT_NEAR( plane.collider.plane.normal.y, 0.6f, 1.0e-6f );
	EXPECT_NEAR( plane.collider.plane.normal.z, 0.8f, 1.0e-6f );
	EXPECT_NEAR( plane.collider.plane.offset, 1.0f, 1.0e-6f );

	// a unit sphere at the origin is 1 below the plane: dist = -1, penetration = r - dist = 2
	auto& sphere = limen::physics::create( world, objSphere, pod::Sphere{1.0f}, 1.0f );
	sphere.transform->position = {};
	sphere.bounds = impl::computeAABB( sphere );
	pod::Manifold m;
	EXPECT_TRUE( impl::planeSphere( plane, sphere, m ) );
	if ( !m.points.empty() ) EXPECT_NEAR( m.points[0].penetration, 2.0f, 1.0e-5f );
})

TEST(Wake_ACollisionWakesTheObjectsOfBothBodies, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object a, b, c;
	auto& bodyA = limen::physics::create( world, a, pod::Sphere{1.0f}, 1.0f );
	auto& bodyB = limen::physics::create( world, b, pod::Sphere{1.0f}, 1.0f );
	auto& bodyC = limen::physics::create( world, c, pod::Sphere{1.0f}, 1.0f );
	bodyA.transform->position = { 0, 0, 0 }; bodyB.transform->position = { 1.5f, 0, 0 }; bodyC.transform->position = { 100, 0, 0 };
	limen::physics::update( bodyA ); limen::physics::update( bodyB ); limen::physics::update( bodyC );
	auto tokenA = a.wakeToken(), tokenB = b.wakeToken(), tokenC = c.wakeToken();
	limen::physics::step( world, limen::physics::settings.timestep );
	EXPECT_TRUE( a.wakeToken() != tokenA );
	EXPECT_TRUE( b.wakeToken() != tokenB );
	EXPECT_EQ( c.wakeToken(), tokenC ); // nothing touches it: nothing to look at
})

TEST(PhysicsEvents_PerBodyLookupMatchesAScan, {
	limen::physics::World world;
	limen::Object objA, objB, objC, objD;
	auto& a = limen::physics::create( world, objA, pod::Sphere{1.0f}, 1.0f );
	auto& b = limen::physics::create( world, objB, pod::Sphere{1.0f}, 1.0f );
	auto& c = limen::physics::create( world, objC, pod::Sphere{1.0f}, 1.0f );
	auto& d = limen::physics::create( world, objD, pod::Sphere{1.0f}, 1.0f );
	world.collisionEvents.push_back({ pod::CollisionState::ENTER, &a, &b });
	world.collisionEvents.push_back({ pod::CollisionState::SUSTAIN, &c, &a });
	world.collisionEvents.push_back({ pod::CollisionState::EXIT, &b, &c });
	auto scan = [&]( const pod::PhysicsBody& body ) { pod::CollisionEvent::events_t res; for ( auto& e : world.collisionEvents ) if ( e.a == &body || e.b == &body ) res.emplace_back( e ); return res; };
	for ( auto* body : { &a, &b, &c, &d } ) {
		auto got = limen::physics::getCollisionEvents( *body ), expected = scan( *body );
		EXPECT_EQ( got.size(), expected.size() );
		for ( size_t i = 0; i < got.size() && i < expected.size(); ++i ) EXPECT_TRUE( got[i].a == expected[i].a && got[i].b == expected[i].b && got[i].state == expected[i].state );
	}
	EXPECT_EQ( limen::physics::getCollisionEvents( a ).size(), (size_t) 2 );
	EXPECT_EQ( limen::physics::getCollisionEvents( d ).size(), (size_t) 0 );
	// the uids of the others: a touches b (a, b) and c (c, a); d touches nothing
	{
		auto touching = limen::physics::getTouching( a );
		EXPECT_EQ( touching.size(), (size_t) 2 );
		if ( touching.size() == 2 ) EXPECT_TRUE( ( touching[0] == objB.uid() && touching[1] == objC.uid() ) || ( touching[0] == objC.uid() && touching[1] == objB.uid() ) );
		EXPECT_EQ( limen::physics::getTouching( d ).size(), (size_t) 0 );
		auto ofB = limen::physics::getTouching( b );
		EXPECT_EQ( ofB.size(), (size_t) 2 ); // a, and c through the exit
	}
	EXPECT_TRUE( limen::physics::hasCollisionEvents( a ) ); EXPECT_TRUE( limen::physics::hasCollisionEvents( c ) );
	EXPECT_FALSE( limen::physics::hasCollisionEvents( d ) );
	// the events change (a step does this): the index follows
	world.collisionEvents.push_back({ pod::CollisionState::ENTER, &d, &a });
	EXPECT_EQ( limen::physics::getCollisionEvents( d ).size(), (size_t) 1 );
	EXPECT_EQ( limen::physics::getCollisionEvents( a ).size(), (size_t) 3 );
	world.collisionEvents.clear();
	world.eventIndex.valid = false;
	EXPECT_EQ( limen::physics::getCollisionEvents( a ).size(), (size_t) 0 );
	// and a step's own events come through it
	world.gravity = {};
	a.transform->position = { 0, 0, 0 }; b.transform->position = { 0.5f, 0, 0 };
	limen::physics::update( a ); limen::physics::update( b );
	limen::physics::step( world, limen::physics::settings.timestep );
	EXPECT_EQ( limen::physics::getCollisionEvents( a ).size(), scan( a ).size() );
	EXPECT_EQ( limen::physics::getCollisionEvents( b ).size(), scan( b ).size() );
})

// destroying a body takes exactly that body out and leaves nothing pointing at it
TEST(PhysicsDestroy_LeavesNothingPointingAtTheBody, {
	limen::physics::World world;
	limen::Object objA, objB;
	auto& a = limen::physics::create( world, objA, pod::Sphere{1.0f}, 1.0f );
	auto& b = limen::physics::create( world, objB, pod::Sphere{1.0f}, 1.0f );
	b.activity.referenceFrame = &a;
	world.activeCollisions.push_back({ 1, &a, &b });
	world.previousCollisions.push_back({ 1, &b, &a });
	world.collisionEvents.push_back({ pod::CollisionState::EXIT, &a, &b });

	limen::physics::destroy( a );
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
	EXPECT_TRUE( world.bodies.size() == 1 && world.bodies[0] == &b );
	EXPECT_TRUE( b.activity.referenceFrame == NULL );
	EXPECT_TRUE( world.activeCollisions.empty() );
	EXPECT_TRUE( world.previousCollisions.empty() );
	EXPECT_TRUE( world.collisionEvents.empty() );
})

// an object with several colliders is a chain of bodies, destroying it removes all
TEST(PhysicsDestroy_CompoundObject, {
	limen::physics::World world;
	limen::Object obj, other;
	limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	limen::physics::create( world, other, pod::Sphere{1.0f}, 1.0f );
	limen::physics::create( world, obj, pod::Sphere{0.5f}, 1.0f ); // second body on the same object
	EXPECT_EQ( world.bodies.size(), (size_t) 3 );
	limen::physics::destroy( obj );
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
	EXPECT_TRUE( world.bodies.size() == 1 && world.bodies[0]->object == &other );
})

// events describe the most recent step (scripts read them as "what is touching me right now")
TEST(PhysicsEvents_EnterOnceThenSustain, {
	limen::physics::World world;
	limen::Object floorObj, ball;
	limen::physics::create( world, floorObj, pod::Plane{ {0,1,0}, 0.0f }, 0.0f );
	auto& b = limen::physics::create( world, ball, pod::Sphere{0.5f}, 1.0f );
	b.transform->position = { 0, 0.49f, 0 }; // (touching it: one put deeper in starts asleep, settings.startAsleepInside)
	// stays awake the first few steps: a grounded body sleeps after 0.125 s
	for ( int i = 0; i < 6; ++i ) {
		limen::physics::step( world, limen::physics::settings.timestep );
		EXPECT_EQ( world.collisionEvents.size(), (size_t) 1 );
		if ( world.collisionEvents.empty() ) break;
		EXPECT_TRUE( world.collisionEvents[0].state == ( i == 0 ? pod::CollisionState::ENTER : pod::CollisionState::SUSTAIN ) );
	}
	// a tick too short to run a step leaves the last step's events in place
	limen::physics::tick( world, limen::physics::settings.timestep * 0.1f );
	EXPECT_EQ( world.collisionEvents.size(), (size_t) 1 );
})

// a step that has nothing colliding replaces the last step's events
TEST(PhysicsEvents_ReplacedByNextStep, {
	limen::physics::World world;
	limen::Object obj;
	limen::physics::create( world, obj, pod::Sphere{1.0f}, 1.0f );
	world.collisionEvents.push_back({});
	EXPECT_EQ( world.collisionEvents.size(), (size_t) 1 );
	limen::physics::step( world, limen::physics::settings.timestep );
	EXPECT_TRUE( world.collisionEvents.empty() );
})

// a queued for deletion entity takes its bodies out at the next sync (the world kept a pointer to the freed body: a crash after the GC)
TEST(PhysicsLifecycle_QueueDestroyLeavesAtNextSync, {
	limen::physics::World world;
	limen::Object a, b;
	limen::physics::create( world, a, pod::Sphere{1.0f}, 1.0f );
	limen::physics::create( world, b, pod::Sphere{1.0f}, 1.0f );
	limen::physics::queueDestroy( a );
	EXPECT_EQ( world.bodies.size(), (size_t) 2 );
	limen::physics::sync( world );
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
	EXPECT_TRUE( world.bodies.size() == 1 && world.bodies[0]->object == &b );
	EXPECT_TRUE( a.getComponent<pod::PhysicsBody>().world == NULL );
	limen::physics::destroy( a );
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
	limen::physics::tick( world, limen::physics::settings.timestep ); // and the world keeps working
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
})

// the GC can free an entity before the next sync: its queued destroy must not be left behind
TEST(PhysicsLifecycle_DestroyCancelsQueuedDestroy, {
	limen::physics::World world;
	limen::Object a, b;
	limen::physics::create( world, a, pod::Sphere{1.0f}, 1.0f );
	limen::physics::create( world, b, pod::Sphere{1.0f}, 1.0f );
	limen::physics::queueDestroy( a );
	limen::physics::destroy( a );
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
	limen::physics::sync( world );
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
})

// a script may ask a destroyed body things later in the frame
TEST(PhysicsLifecycle_DestroyedBodyIsInert, {
	limen::physics::World world;
	limen::Object a;
	auto& body = limen::physics::create( world, a, pod::Sphere{1.0f}, 1.0f );
	limen::physics::destroy( a );
	EXPECT_TRUE( body.world == NULL );
	EXPECT_TRUE( limen::physics::getCollisionEvents( body ).empty() );
	limen::physics::update( body );
	limen::physics::unconstrain( body );
	limen::physics::setVelocity( body, { 0, 1, 0 } );
	EXPECT_TRUE( world.bodies.empty() );
	// and the object can get a new one
	limen::physics::create( world, a, pod::Sphere{1.0f}, 1.0f );
	EXPECT_EQ( world.bodies.size(), (size_t) 1 );
})

namespace {
	// two boxes a draw each (0.5 m either side of x = -1 and of x = 1, a gap between them): a hull body of it is the two, not what is round both
	limen::Mesh twoBoxes() {
		limen::Mesh mesh;
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<pod::Vertex_3F, uint32_t>();
		limen::stl::vector<pod::Vertex_3F> vertices;
		limen::stl::vector<uint32_t> indices;
		const limen::stl::vector<uint32_t> box = { 0,2,1, 1,2,3,  4,5,6, 5,7,6,  0,1,4, 1,5,4,  2,6,3, 3,6,7,  0,4,2, 2,4,6,  1,3,5, 3,7,5 };
		for ( float x : { -1.0f, 1.0f } ) {
			pod::DrawCommand draw;
			draw.indexID = (uint32_t) indices.size(); draw.vertexID = (uint32_t) vertices.size(); draw.indices = (uint32_t) box.size(); draw.vertices = 8; draw.instances = 1;
			for ( int i = 0; i < 8; ++i ) vertices.emplace_back( pod::Vertex_3F{ pod::Vector3f{ x + ( ( i & 1 ) ? 0.5f : -0.5f ), ( i & 2 ) ? 0.5f : -0.5f, ( i & 4 ) ? 0.5f : -0.5f } } );
			indices.insert( indices.end(), box.begin(), box.end() );
			mesh.insertIndirect( draw );
		}
		mesh.insertVertices<pod::Vertex_3F>( vertices );
		mesh.insertIndices<uint32_t>( indices );
		mesh.updateDescriptor();
		return mesh;
	}
}

// a hull body is each of its mesh's draws, a convex piece each (a model's collision model): what falls between them falls through, what falls on one
// stays on it; and one that moves lands on all its pieces as one body
TEST(PhysicsHull_EachDrawOfAHullsMeshIsAPieceOfIt, {
	SettingsGuard guard( false );
	{
		limen::physics::World world;
		limen::Object still, between, onOne;
		const auto mesh = twoBoxes();
		auto& body = limen::physics::create( world, still, 0.0f );
		limen::physics::initialize( body, mesh, true );
		between.getComponent<pod::Transform<>>().position = { 0, 1.5f, 0 };
		onOne.getComponent<pod::Transform<>>().position = { 1, 1.5f, 0 };
		limen::physics::create( world, between, pod::Sphere{ 0.2f }, 1.0f );
		limen::physics::create( world, onOne, pod::Sphere{ 0.2f }, 1.0f );
		for ( int i = 0; i < 90; ++i ) limen::physics::tick( world, 1.0f / 60.0f );
		EXPECT_LT( between.getComponent<pod::Transform<>>().position.y, -1.0f );
		EXPECT_NEAR( onOne.getComponent<pod::Transform<>>().position.y, 0.7f, 0.03f );
		limen::physics::destroy( between ); limen::physics::destroy( onOne ); limen::physics::destroy( still );
	}
	{
		limen::physics::World world;
		limen::Object ground, moving;
		const auto mesh = twoBoxes();
		limen::physics::create( world, ground, pod::AABB{ { -5, -1, -5 }, { 5, 0, 5 } }, 0.0f );
		moving.getComponent<pod::Transform<>>().position = { 0, 1.0f, 0 };
		auto& body = limen::physics::create( world, moving, 4.0f );
		limen::physics::initialize( body, mesh, true );
		for ( int i = 0; i < 120; ++i ) limen::physics::tick( world, 1.0f / 60.0f );
		const auto& t = moving.getComponent<pod::Transform<>>();
		EXPECT_NEAR( t.position.y, 0.5f, 0.03f );
		EXPECT_GT( std::fabs( limen::quaternion::rotate( t.orientation, pod::Vector3f{ 0, 1, 0 } ).y ), 0.999f ); // (level: on both)
		limen::physics::destroy( moving ); limen::physics::destroy( ground );
	}
})

// a body put deep inside something still (a map's prop inside another's solid) starts asleep where it was put, one that only touches it moves, and one
// asleep so moves once it is pushed
TEST(PhysicsStep_ABodyPutInsideSomethingStillStartsAsleepWhereItWasPut, {
	SettingsGuard guard( false );
	limen::physics::settings.startAsleepInside = 0.02f;
	limen::physics::World world;
	limen::Object ground, inside, onTop;
	inside.getComponent<pod::Transform<>>().position = { -1, -0.3f, 0 }; // (all of it in the ground, nearer its top)
	onTop.getComponent<pod::Transform<>>().position = { 1, 0.26f, 0 }; // (just above it: it falls onto it)
	limen::physics::create( world, ground, pod::AABB{ { -2, -1, -2 }, { 2, 0, 2 } }, 0.0f );
	auto& deep = limen::physics::create( world, inside, pod::AABB{ { -0.25f, -0.25f, -0.25f }, { 0.25f, 0.25f, 0.25f } }, 1.0f );
	limen::physics::create( world, onTop, pod::AABB{ { -0.25f, -0.25f, -0.25f }, { 0.25f, 0.25f, 0.25f } }, 1.0f );
	for ( int i = 0; i < 30; ++i ) limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_FALSE( deep.activity.awake );
	EXPECT_NEAR( inside.getComponent<pod::Transform<>>().position.y, -0.3f, 0.01f );
	EXPECT_NEAR( onTop.getComponent<pod::Transform<>>().position.y, 0.25f, 0.02f ); // (it settled on the ground)
	// pushed: it moves from there, the ground pushing it out as it would anything in it
	limen::physics::applyImpulse( deep, { 0, 1, 0 } );
	for ( int i = 0; i < 30; ++i ) limen::physics::tick( world, 1.0f / 60.0f );
	EXPECT_GT( inside.getComponent<pod::Transform<>>().position.y, 0.1f ); // (out of the top, on it)
	limen::physics::destroy( inside ); limen::physics::destroy( onTop ); limen::physics::destroy( ground );
})

// bodies of a compound (two colliders on one entity) share the entity's transform that the solver writes, so they are solved together not by two island tasks
TEST(PhysicsStep_CompoundBodiesAreOneIsland, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object a, b;
	limen::physics::create( world, a, pod::Sphere{0.5f}, 1.0f );
	auto& first = limen::physics::create( world, b, pod::Sphere{0.5f}, 1.0f );
	auto& second = limen::physics::create( world, b, pod::Sphere{0.25f}, 1.0f ); // a compound with b's first
	second.transform->position = first.transform->position = { 10, 0, 0 }; // far from `a`: nothing touches anything
	EXPECT_TRUE( first.next == &second || second.next == &first || first.next != NULL || second.next != NULL );
	limen::stl::vector<pod::PhysicsBody*> bodies( world.bodies.begin(), world.bodies.end() );
	limen::stl::vector<pod::Constraint*> constraints;
	pod::BVH::pairs_t pairs;
	limen::stl::vector<pod::Island> islands;
	impl::buildIslands( pairs, bodies, constraints, islands );
	size_t withFirst = 0, withSecond = 0; bool together = false;
	for ( auto& island : islands ) {
		bool hasFirst = false, hasSecond = false;
		for ( auto index : island.indices ) { hasFirst |= bodies[index] == &first; hasSecond |= bodies[index] == &second; }
		withFirst += hasFirst; withSecond += hasSecond; together |= hasFirst && hasSecond;
	}
	EXPECT_EQ( islands.size(), (size_t) 2 ); // `a` alone, and b's two together
	EXPECT_TRUE( together );
	EXPECT_EQ( withFirst, (size_t) 1 ); EXPECT_EQ( withSecond, (size_t) 1 );
})

// terminate() destroys every body, compound chains included
TEST(PhysicsLifecycle_TerminateDestroysEverything, {
	limen::physics::World world;
	limen::Object a, b, c;
	limen::physics::create( world, a, pod::Sphere{1.0f}, 1.0f );
	limen::physics::create( world, b, pod::Sphere{1.0f}, 1.0f );
	limen::physics::create( world, b, pod::Sphere{0.5f}, 1.0f ); // compound: a chain of two
	limen::physics::create( world, c, pod::Plane{ {0,1,0}, 0.0f }, 0.0f );
	limen::physics::tick( world, limen::physics::settings.timestep );
	EXPECT_EQ( world.bodies.size(), (size_t) 4 );
	limen::physics::terminate( world );
	EXPECT_TRUE( world.bodies.empty() );
	EXPECT_TRUE( world.activeCollisions.empty() && world.previousCollisions.empty() );
	EXPECT_TRUE( a.getComponent<pod::PhysicsBody>().world == NULL );
	EXPECT_TRUE( b.getComponent<pod::PhysicsBody>().world == NULL && b.getComponent<pod::PhysicsBody>().next == NULL );
	EXPECT_TRUE( c.getComponent<pod::PhysicsBody>().world == NULL );
	limen::physics::tick( world, limen::physics::settings.timestep ); // an empty world still ticks
})

// a door driven every step lives with the dynamic bodies while it moves, no static BVH rebuild
TEST(PhysicsActivity_MovingKinematicBodyLeavesTheStaticBvhAlone, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object wallObj, doorObj;
	limen::physics::create( world, wallObj, pod::AABB{{-10,-1,-10},{10,0,10}}, 0.0f );
	auto& door = limen::physics::create( world, doorObj, pod::AABB{{-1,-1,-1},{1,1,1}}, 0.0f );
	door.transform->position = { 0, 5, 0 };
	limen::physics::update( door );
	float dt = limen::physics::settings.timestep;

	limen::physics::step( world, dt ); // builds both BVHs
	EXPECT_FALSE( door.activity.kinematic );

	int rebuilds = 0;
	for ( int i = 0; i < 30; ++i ) {
		limen::physics::setVelocity( door, { 1, 0, 0 } ); // what the door script does, every frame
		bool wasDirty = world.staticBvh.dirty;
		limen::physics::step( world, dt );
		if ( wasDirty ) ++rebuilds;
	}
	EXPECT_TRUE( door.activity.kinematic );
	EXPECT_TRUE( rebuilds <= 1 );
	EXPECT_FALSE( world.staticBvh.dirty );
	EXPECT_TRUE( door.transform->position.x > 0.4f ); // and it moved

	limen::physics::setVelocity( door, {} );
	limen::physics::step( world, dt );
	EXPECT_FALSE( door.activity.kinematic );
	limen::physics::step( world, dt );
	EXPECT_FALSE( world.staticBvh.dirty );
})

// ...and it is still solid while it is in the dynamic BVH
TEST(PhysicsActivity_MovingKinematicBodyStillPushesThings, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object doorObj, ballObj;
	auto& door = limen::physics::create( world, doorObj, pod::AABB{{-0.5f,-2,-2},{0.5f,2,2}}, 0.0f );
	door.transform->position = { -3, 0, 0 };
	limen::physics::update( door );
	auto& ball = limen::physics::create( world, ballObj, pod::Sphere{0.5f}, 1.0f );
	ball.transform->position = { 0, 0, 0 };
	limen::physics::update( ball );
	float dt = limen::physics::settings.timestep;
	for ( int i = 0; i < 180; ++i ) {
		limen::physics::setVelocity( door, { 2, 0, 0 } );
		limen::physics::step( world, dt );
	}
	EXPECT_TRUE( door.activity.kinematic );
	EXPECT_TRUE( ball.transform->position.x > 1.0f );
	EXPECT_TRUE( door.transform->position.x < ball.transform->position.x ); // still behind it
})

// a massless body moved by writing where it is (a script's transform, a parent) moves as one its velocity moves: what rides it is carried and what
// is in its way pushed the same, and it is with the moving bodies (its bounds where it is) while it moves, the static BVH rebuilt once when it stops
namespace {
	// a platform under a box, moved along x at 1 m/s for 2 s: driven as the door script does, or by where it is put each step
	float carried( bool byVelocity ) {
		limen::physics::World world;
		limen::Object platformObj, boxObj;
		auto& platform = limen::physics::create( world, platformObj, pod::AABB{{-2,-0.25f,-2},{2,0.25f,2}}, 0.0f );
		platform.transform->position = { 0, 0, 0 };
		limen::physics::update( platform );
		auto& box = limen::physics::create( world, boxObj, pod::AABB{{-0.25f,-0.25f,-0.25f},{0.25f,0.25f,0.25f}}, 1.0f );
		box.transform->position = { 0, 0.5f, 0 };
		limen::physics::update( box );
		const float dt = limen::physics::settings.timestep;
		for ( int i = 0; i < 120; ++i ) {
			if ( byVelocity ) limen::physics::setVelocity( platform, { 1, 0, 0 } );
			else platform.transform->position.x += dt;
			limen::physics::step( world, dt );
		}
		return box.transform->position.x;
	}
	float pushed( bool byVelocity, int& rebuilds, bool& kinematic, float& boundsX, bool& stopped ) {
		limen::physics::World world;
		world.gravity = {};
		limen::Object doorObj, ballObj, wallObj;
		limen::physics::create( world, wallObj, pod::AABB{{-10,-6,-10},{10,-5,10}}, 0.0f );
		auto& door = limen::physics::create( world, doorObj, pod::AABB{{-0.5f,-2,-2},{0.5f,2,2}}, 0.0f );
		door.transform->position = { -3, 0, 0 };
		limen::physics::update( door );
		auto& ball = limen::physics::create( world, ballObj, pod::Sphere{0.5f}, 1.0f );
		ball.transform->position = { 0, 0, 0 };
		limen::physics::update( ball );
		const float dt = limen::physics::settings.timestep;
		limen::physics::step( world, dt ); // (builds both BVHs)
		rebuilds = 0;
		for ( int i = 0; i < 180; ++i ) {
			if ( byVelocity ) limen::physics::setVelocity( door, { 2, 0, 0 } );
			else door.transform->position.x += 2 * dt;
			const bool wasDirty = world.staticBvh.dirty;
			limen::physics::step( world, dt );
			if ( wasDirty ) ++rebuilds;
		}
		kinematic = door.activity.kinematic;
		boundsX = ( door.bounds.min.x + door.bounds.max.x ) * 0.5f - door.transform->position.x;
		if ( byVelocity ) limen::physics::setVelocity( door, {} );
		for ( int i = 0; i < 12; ++i ) limen::physics::step( world, dt );
		stopped = !door.activity.kinematic && !world.staticBvh.dirty;
		return ball.transform->position.x;
	}
}
TEST(PhysicsActivity_AMasslessBodyMovedByItsTransformCarriesAsOneMovedByItsVelocity, {
	const float byVelocity = carried( true ), byTransform = carried( false );
	EXPECT_TRUE( byVelocity > 1.5f );
	EXPECT_NEAR( byTransform, byVelocity, 0.05f );
})
TEST(PhysicsActivity_AMasslessBodyMovedByItsTransformPushesAndMovesInTheBroadphase, {
	int rebuildsV = 0, rebuildsT = 0; bool kinematicV = false, kinematicT = false, stoppedV = false, stoppedT = false; float boundsV = 1, boundsT = 1;
	const float byVelocity = pushed( true, rebuildsV, kinematicV, boundsV, stoppedV ), byTransform = pushed( false, rebuildsT, kinematicT, boundsT, stoppedT );
	EXPECT_TRUE( byVelocity > 1.0f );
	EXPECT_NEAR( byTransform, byVelocity, 0.1f );
	EXPECT_TRUE( kinematicT && rebuildsT <= 1 );
	EXPECT_NEAR( boundsT, 0.0f, 1.0e-3f ); // (its bounds where it is)
	EXPECT_TRUE( stoppedT );
})

// GJK / EPA against brute force
// depth is min over unit n of (support_A(n) - support_B(-n)) . n, apart when negative
namespace {
	struct GjkCase { const char* name; int a, b; };
	const GjkCase gjkCases[] = {
		{ "sphere-sphere", 0, 0 }, { "aabb-aabb", 1, 1 }, { "obb-obb", 2, 2 }, { "sphere-aabb", 0, 1 }, { "sphere-obb", 0, 2 },
		{ "capsule-sphere", 3, 0 }, { "capsule-capsule", 3, 3 }, { "aabb-obb", 1, 2 }, { "aabb-capsule", 1, 3 }, { "obb-capsule", 2, 3 },
		{ "hull-hull", 4, 4 }, { "hull-sphere", 4, 0 }, { "sphere-hull", 0, 4 }, { "hull-obb", 4, 2 }, { "aabb-hull", 1, 4 }, { "hull-capsule", 4, 3 }, { "capsule-hull", 3, 4 },
	};
	// one convex hull: box 0.6 x 0.5 x 0.7 as a mesh of one buffer view with the hull BVH the engine builds
	struct HullAsset {
		limen::Mesh mesh;
		pod::BVH bvh;
		HullAsset() {
			mesh.bind<pod::Vertex_3F2F, uint16_t>();
			pod::Vector3f e = { 0.6f, 0.5f, 0.7f };
			limen::stl::vector<pod::Vertex_3F2F> vertices;
			for ( int i = 0; i < 8; ++i ) vertices.emplace_back( pod::Vertex_3F2F{ pod::Vector3f{ ( i & 1 ) ? e.x : -e.x, ( i & 2 ) ? e.y : -e.y, ( i & 4 ) ? e.z : -e.z }, pod::Vector2f{} } );
			mesh.insertVertices<pod::Vertex_3F2F>( vertices );
			mesh.insertIndices<uint16_t>({ 0,2,1, 1,2,3,  4,5,6, 5,7,6,  0,1,4, 1,5,4,  2,6,3, 3,6,7,  0,4,2, 2,4,6,  1,3,5, 3,7,5 });
			mesh.updateDescriptor();
			impl::buildConvexHullBVH( bvh, mesh );
		}
	};
	HullAsset& hullAsset() { static HullAsset asset; return asset; }
	pod::PhysicsBody& makeGjkBody( limen::physics::World& world, limen::Object& object, int type, const pod::Vector3f& position, float turn ) {
		pod::PhysicsBody* body = NULL;
		switch ( type ) {
			case 0: body = &limen::physics::create( world, object, pod::Sphere{ 0.8f }, 1.0f ); break;
			case 1: body = &limen::physics::create( world, object, pod::AABB{ {-0.6f,-0.5f,-0.7f}, {0.6f,0.5f,0.7f} }, 1.0f ); break;
			case 2: body = &limen::physics::create( world, object, pod::OBB{ .center = {}, .extent = { 0.6f, 0.5f, 0.7f } }, 1.0f ); break;
			case 4: body = &limen::physics::create( world, object, 1.0f ); limen::physics::initialize( *body, hullAsset().mesh, hullAsset().bvh, true ); break;
			default: body = &limen::physics::create( world, object, pod::Capsule{ 0.4f, { 0, 0.6f, 0 } }, 1.0f ); break;
		}
		body->transform->position = position;
		if ( type != 1 ) body->transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0.3f, 1.0f, 0.2f }, turn );
		body->bounds = impl::computeAABB( *body );
		return *body;
	}
	// smallest h(n) over a spread of directions (and the axes: boxes have their minimum exactly there)
	float bruteForceDepth( const pod::PhysicsBody& a, const pod::PhysicsBody& b ) {
		float best = FLT_MAX;
		auto consider = [&]( const pod::Vector3f& n ) { best = std::min( best, limen::vector::dot( impl::supportMinkowski( a, b, n ), n ) ); };
		for ( int axis = 0; axis < 3; ++axis ) for ( float sign : { -1.0f, 1.0f } ) { pod::Vector3f n = {}; n[axis] = sign; consider( n ); }
		const int count = 2000;
		for ( int i = 0; i < count; ++i ) { // fibonacci sphere
			float y = 1.0f - 2.0f * ( i + 0.5f ) / count, r = std::sqrt( 1.0f - y * y ), phi = i * 2.399963f;
			consider( pod::Vector3f{ std::cos( phi ) * r, y, std::sin( phi ) * r } );
		}
		return best;
	}
	template<typename F> void forEachGjkConfiguration( F&& fun ) {
	#if LIMEN_ENV_DREAMCAST // a sample, each still against the brute force: all of them take minutes on the SH4
		const pod::Vector3f directions[] = { { 1, 0, 0 }, limen::vector::normalize( pod::Vector3f{ 1, 1, 0 } ), limen::vector::normalize( pod::Vector3f{ 0.5f, 0.3f, -0.6f } ) };
		const float distances[] = { 0.5f, 1.3f, 2.4f };
	#else
		const pod::Vector3f directions[] = {
			{ 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { -1, 0, 0 }, { 0, -1, 0 },
			limen::vector::normalize( pod::Vector3f{ 1, 1, 0 } ), limen::vector::normalize( pod::Vector3f{ 0.5f, 0.3f, -0.6f } ), limen::vector::normalize( pod::Vector3f{ -0.2f, 0.9f, 0.4f } ),
		};
		const float distances[] = { 0.5f, 0.9f, 1.3f, 1.7f, 2.4f, 4.0f };
	#endif
		for ( auto& c : gjkCases ) for ( auto& direction : directions ) for ( float distance : distances ) for ( float turn : { 0.0f, 0.7f } ) {
			limen::physics::World world;
			limen::Object objA, objB;
			auto& a = makeGjkBody( world, objA, c.a, {}, 0.0f );
			auto& b = makeGjkBody( world, objB, c.b, direction * distance, turn );
			fun( c, direction, distance, turn, a, b );
		}
	}
}

TEST(Gjk_EpaMatchesBruteForce, {
	size_t compared = 0, overlaps = 0, failures = 0;
	forEachGjkConfiguration( [&]( const GjkCase& c, const pod::Vector3f& direction, float distance, float turn, pod::PhysicsBody& a, pod::PhysicsBody& b ) {
		float truth = bruteForceDepth( a, b );
		if ( std::fabs( truth ) < 0.03f ) return; // touching: either answer is right
		++compared;
		pod::Simplex simplex;
		bool hit = impl::gjk( a, b, simplex );
		bool ok = hit == ( truth > 0.0f );
		float depth = 0.0f, along = 0.0f;
		if ( ok && hit ) {
			++overlaps;
			auto contact = impl::epa( a, b, simplex );
			depth = contact.penetration;
			along = limen::vector::dot( impl::supportMinkowski( a, b, contact.normal ), contact.normal );
			ok = limen::vector::isValid( contact.point ) && std::fabs( depth - truth ) < 0.04f && std::fabs( along - depth ) < 0.04f;
		}
		if ( !ok ) {
			if ( ++failures <= 12 ) LIMEN_MSG_DEBUG("GJK/EPA wrong {} dir=({},{},{}) d={} turn={}: truth={} gjk hit={} depth={} along the normal={}", c.name, direction.x, direction.y, direction.z, distance, turn, truth, hit, depth, along );
		}
	});
	LIMEN_MSG_DEBUG("GJK/EPA compared {} configurations ({} overlapping), {} wrong", compared, overlaps, failures);
	EXPECT_TRUE( overlaps > 100 );
	EXPECT_EQ( failures, (size_t) 0 );
})

// fill what is under the stack pointer with NaN so a member a contact isn't given a value for isn't a stack's lucky zero
__attribute__((noinline)) static void poisonTheStack() {
	volatile uint32_t pad[4096];
	for ( auto i = 0; i < 4096; ++i ) pad[i] = 0x7FC00000u;
}
// a fresh contact has no friction directions and nothing accumulated
static bool isFresh( const pod::Contact& c ) {
	return c.lifetime == 0 && limen::vector::magnitude( c.tangent ) == 0.0f && limen::vector::magnitude( c.tangent2 ) == 0.0f && limen::vector::magnitude( c.localA ) == 0.0f && limen::vector::magnitude( c.localB ) == 0.0f
		&& c.accumulatedNormalImpulse == 0.0f && c.accumulatedTangentImpulse == 0.0f && c.accumulatedTangentImpulse2 == 0.0f && c.accumulatedPseudoImpulse == 0.0f;
}

TEST(Narrowphase_ContactsAreFinite, {
	// a wedge as a hull: a triangle face and a knife edge, like a .phy's solids
	struct WedgeAsset {
		limen::Mesh mesh; pod::BVH bvh;
		WedgeAsset() {
			mesh.bind<pod::Vertex_3F2F, uint16_t>();
			const pod::Vector3f p[6] = { { -0.5f, -0.3f, -0.4f }, { 0.5f, -0.3f, -0.4f }, { 0.0f, 0.5f, -0.4f }, { -0.5f, -0.3f, 0.4f }, { 0.5f, -0.3f, 0.4f }, { 0.0f, 0.5f, 0.4f } };
			limen::stl::vector<pod::Vertex_3F2F> vertices;
			for ( auto& v : p ) vertices.emplace_back( pod::Vertex_3F2F{ v, pod::Vector2f{} } );
			mesh.insertVertices<pod::Vertex_3F2F>( vertices );
			mesh.insertIndices<uint16_t>({ 0,2,1,  3,4,5,  0,1,4, 0,4,3,  1,2,5, 1,5,4,  0,3,5, 0,5,2 });
			mesh.updateDescriptor();
			impl::buildConvexHullBVH( bvh, mesh );
		}
	};
	static WedgeAsset wedge;
	uint32_t seed = 12345u;
	auto random = [&]() { seed = seed * 1664525u + 1013904223u; return float( seed >> 8 ) / float( 1 << 24 ); };
	auto quarter = [&]( float jitter ) { return float( int( random() * 4.0f ) ) * float( M_PI ) * 0.5f + ( random() - 0.5f ) * jitter; };
	const bool useGjk = limen::physics::settings.useGjk;
	size_t manifolds = 0, bad = 0;
	for ( bool general : { false, true } ) {
		limen::physics::settings.useGjk = general;
		for ( int caseIndex = 0; caseIndex < 25; ++caseIndex ) {
			const int types[] = { 0, 1, 2, 3, 4, 5 };
			const int a = types[caseIndex % 6], b = types[( caseIndex / 6 + caseIndex ) % 6];
			size_t caseBad = 0;
			for ( int n = 0; n < 600; ++n ) {
				limen::physics::World world;
				limen::Object objA, objB;
				auto build = [&]( limen::Object& object, int type ) -> pod::PhysicsBody& {
					pod::PhysicsBody* body = NULL;
					switch ( type ) {
						case 0: body = &limen::physics::create( world, object, pod::Sphere{ 0.3f + random() * 0.6f }, 1.0f ); break;
						case 1: body = &limen::physics::create( world, object, pod::AABB{ {-0.6f,-0.5f,-0.7f}, {0.6f,0.5f,0.7f} }, 1.0f ); break;
						case 2: body = &limen::physics::create( world, object, pod::OBB{ .center = {}, .extent = { 0.2f + random() * 0.6f, 0.2f + random() * 0.6f, 0.2f + random() * 0.6f } }, 1.0f ); break;
						case 3: body = &limen::physics::create( world, object, pod::Capsule{ 0.2f + random() * 0.3f, { 0, 0.2f + random(), 0 } }, 1.0f ); break;
						case 4: body = &limen::physics::create( world, object, 1.0f ); limen::physics::initialize( *body, hullAsset().mesh, hullAsset().bvh, true ); break;
						default: body = &limen::physics::create( world, object, 1.0f ); limen::physics::initialize( *body, wedge.mesh, wedge.bvh, true ); break;
					}
					return *body;
				};
				auto& bodyA = build( objA, a ); auto& bodyB = build( objB, b );
				const bool special = n % 3 != 0;
				const float jitter = n % 3 == 1 ? 0.0f : 1.0e-4f;
				auto orient = [&]( pod::PhysicsBody& body ) {
					if ( special ) body.transform->orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, quarter( jitter ) ), limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, quarter( jitter ) ) );
					else body.transform->orientation = limen::vector::normalize( pod::Quaternion<>{ random() - 0.5f, random() - 0.5f, random() - 0.5f, random() + 0.1f } );
				};
				orient( bodyA ); orient( bodyB );
				bodyA.transform->position = {};
				const float reach = 0.3f + random() * 1.8f;
				bodyB.transform->position = special && n % 2 ? pod::Vector3f{ float( int( random() * 3.0f ) - 1 ) * reach, float( int( random() * 3.0f ) - 1 ) * reach, float( int( random() * 3.0f ) - 1 ) * reach } : pod::Vector3f{ ( random() - 0.5f ) * 2.0f * reach, ( random() - 0.5f ) * 2.0f * reach, ( random() - 0.5f ) * 2.0f * reach };
				bodyA.bounds = impl::computeAABB( bodyA ); bodyB.bounds = impl::computeAABB( bodyB );
				pod::Manifold manifold;
				poisonTheStack();
				if ( !impl::generateManifold( bodyA, bodyB, manifold, 0.016f ) ) continue;
				++manifolds;
				for ( auto& c : manifold.points ) {
					const bool ok = limen::vector::isValid( c.point ) && limen::vector::isValid( c.normal ) && std::isfinite( c.penetration ) && std::fabs( limen::vector::norm( c.normal ) - 1.0f ) < 1.0e-2f && std::fabs( c.penetration ) < 20.0f && isFresh( c );
					if ( !ok ) {
						++bad; ++caseBad;
						if ( bad <= 10 ) LIMEN_MSG_DEBUG("contact not a number, or one that begins with what it was not given ({}) types {} {} n={} normal=({},{},{}) |normal|={} depth={} point=({},{},{}) A at {} {} {} B at {} {} {}", general ? "gjk" : "specialised", a, b, n, c.normal.x, c.normal.y, c.normal.z, limen::vector::norm( c.normal ), c.penetration, c.point.x, c.point.y, c.point.z, bodyA.transform->position.x, bodyA.transform->position.y, bodyA.transform->position.z, bodyB.transform->position.x, bodyB.transform->position.y, bodyB.transform->position.z );
						break;
					}
				}
			}
		}
	}
	limen::physics::settings.useGjk = useGjk;
	LIMEN_MSG_DEBUG("contacts made {}, not a number, not a unit normal or not fresh {}", manifolds, bad);
	EXPECT_EQ( bad, (size_t) 0 );
})

TEST(Narrowphase_HullOnATriangleIsFinite, {
	struct WedgeAsset {
		limen::Mesh mesh; pod::BVH bvh;
		WedgeAsset() {
			mesh.bind<pod::Vertex_3F2F, uint16_t>();
			const pod::Vector3f p[6] = { { -0.5f, -0.3f, -0.4f }, { 0.5f, -0.3f, -0.4f }, { 0.0f, 0.5f, -0.4f }, { -0.5f, -0.3f, 0.4f }, { 0.5f, -0.3f, 0.4f }, { 0.0f, 0.5f, 0.4f } };
			limen::stl::vector<pod::Vertex_3F2F> vertices;
			for ( auto& v : p ) vertices.emplace_back( pod::Vertex_3F2F{ v, pod::Vector2f{} } );
			mesh.insertVertices<pod::Vertex_3F2F>( vertices );
			mesh.insertIndices<uint16_t>({ 0,2,1,  3,4,5,  0,1,4, 0,4,3,  1,2,5, 1,5,4,  0,3,5, 0,5,2 });
			mesh.updateDescriptor();
			impl::buildConvexHullBVH( bvh, mesh );
		}
	};
	static WedgeAsset wedge;
	uint32_t seed = 777u;
	auto random = [&]() { seed = seed * 1664525u + 1013904223u; return float( seed >> 8 ) / float( 1 << 24 ); };
	const bool useGjk = limen::physics::settings.useGjk;
	const pod::TriangleWithNormal floors[2] = {
		{ { { { -8, 0, -8 }, { 8, 0, 8 }, { 8, 0, -8 } } }, { 0, 1, 0 } },
		{ { { { -8, 0, -8 }, { -8, 0, 8 }, { 8, 0, 8 } } }, { 0, 1, 0 } },
	};
	size_t manifolds = 0, bad = 0;
	for ( bool general : { false, true } ) {
		limen::physics::settings.useGjk = general;
		for ( int asset = 0; asset < 2; ++asset ) for ( int n = 0; n < 4000; ++n ) {
			limen::physics::World world;
			limen::Object object;
			auto& body = limen::physics::create( world, object, 1.0f );
			limen::physics::initialize( body, asset == 0 ? hullAsset().mesh : wedge.mesh, asset == 0 ? hullAsset().bvh : wedge.bvh, true );
			const float jitter[3] = { 0.0f, 1.0e-5f, 1.0e-3f };
			const float quarter = float( int( random() * 4.0f ) ) * float( M_PI ) * 0.5f + ( random() - 0.5f ) * jitter[n % 3];
			const float tip = ( n % 5 == 0 ? float( int( random() * 4.0f ) ) * float( M_PI ) * 0.5f : 0.0f ) + ( random() - 0.5f ) * jitter[( n / 3 ) % 3];
			body.transform->orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, quarter ), limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, tip ) );
			const bool edge = n % 4 == 1;
			body.transform->position = edge ? pod::Vector3f{ ( random() - 0.5f ) * 0.2f, 0.0f, ( random() - 0.5f ) * 0.2f } : pod::Vector3f{ ( random() - 0.5f ) * 6.0f, 0.0f, ( random() - 0.5f ) * 6.0f };
			body.bounds = impl::computeAABB( body );
			const float depths[] = { -0.05f, -0.01f, -1.0e-3f, -1.0e-5f, 0.0f, 1.0e-5f, 1.0e-3f, 0.01f };
			body.transform->position.y = -( body.bounds.min.y ) + depths[n % 8] * -1.0f;
			body.bounds = impl::computeAABB( body );
			pod::Manifold manifold;
			poisonTheStack();
			if ( !impl::triangleHull( floors[n & 1], body, manifold ) ) continue;
			++manifolds;
			for ( auto& c : manifold.points ) {
				const bool ok = limen::vector::isValid( c.point ) && limen::vector::isValid( c.normal ) && std::isfinite( c.penetration ) && std::fabs( limen::vector::norm( c.normal ) - 1.0f ) < 1.0e-2f && std::fabs( c.penetration ) < 20.0f && isFresh( c );
				if ( !ok ) {
					++bad;
					if ( bad <= 10 ) LIMEN_MSG_DEBUG("hull on a triangle: a contact is not a number, or begins with what it was not given ({}) asset {} n={} normal=({},{},{}) |normal|={} depth={} point=({},{},{}) at {} {} {}", general ? "gjk" : "specialised", asset, n, c.normal.x, c.normal.y, c.normal.z, limen::vector::norm( c.normal ), c.penetration, c.point.x, c.point.y, c.point.z, body.transform->position.x, body.transform->position.y, body.transform->position.z );
					break;
				}
			}
		}
	}
	limen::physics::settings.useGjk = useGjk;
	LIMEN_MSG_DEBUG("hull on a triangle: {} contacts, {} not a number, not a unit normal or not fresh", manifolds, bad);
	EXPECT_EQ( bad, (size_t) 0 );
})

TEST(Narrowphase_VerdictsMatchBruteForce, {
	const bool useGjk = limen::physics::settings.useGjk;
	for ( bool general : { false, true } ) {
		size_t compared = 0, failures = 0;
		limen::physics::settings.useGjk = general;
		forEachGjkConfiguration( [&]( const GjkCase& c, const pod::Vector3f& direction, float distance, float turn, pod::PhysicsBody& a, pod::PhysicsBody& b ) {
			float truth = bruteForceDepth( a, b );
			if ( std::fabs( truth ) < 0.03f ) return;
			++compared;
			pod::Manifold manifold;
			bool hit = impl::generateManifold( a, b, manifold, 0.016f ) && !manifold.points.empty();
			if ( hit != ( truth > 0.0f ) ) {
				if ( ++failures <= 12 ) LIMEN_MSG_DEBUG("narrowphase verdict wrong ({}) {} dir=({},{},{}) d={} turn={}: truth={} hit={}", general ? "gjk" : "specialised", c.name, direction.x, direction.y, direction.z, distance, turn, truth, hit );
			}
		});
		LIMEN_MSG_DEBUG("narrowphase ({}) compared {} configurations, {} wrong verdicts", general ? "gjk" : "specialised", compared, failures);
		EXPECT_EQ( failures, (size_t) 0 );
	}
	limen::physics::settings.useGjk = useGjk;
})

// relative(a, b) takes a point in b's space to a's; its rotation was component-wise
TEST(Transform_RelativeIsBInA, {
	pod::Transform<> a, b;
	a.position = { 1, -2, 0.5f }; a.orientation = limen::quaternion::axisAngle( limen::vector::normalize( pod::Vector3f{ 0.2f, 1.0f, 0.3f } ), 0.9f );
	b.position = { 2.5f, 0.3f, -1 }; b.orientation = limen::quaternion::axisAngle( limen::vector::normalize( pod::Vector3f{ -0.4f, 0.5f, 1.0f } ), 0.7f );
	auto rel = limen::transform::relative( a, b );
	for ( auto p : { pod::Vector3f{ 0, 0, 0 }, pod::Vector3f{ 1, 0, 0 }, pod::Vector3f{ 0.3f, -0.8f, 0.6f } } ) {
		auto viaRelative = impl::apply( a, impl::apply( rel, p ) );
		auto direct = impl::apply( b, p );
		EXPECT_NEAR( viaRelative.x, direct.x, 1e-4f ); EXPECT_NEAR( viaRelative.y, direct.y, 1e-4f ); EXPECT_NEAR( viaRelative.z, direct.z, 1e-4f );
	}
})

TEST(Ray_OriginInside_HitsAtTheOriginForEveryShape, {
	const pod::Ray ray{ { 0.1f, 0.0f, 0.0f }, { 0, 0, 1 } };
	for ( int type = 0; type < 4; ++type ) {
		limen::physics::World world;
		limen::Object obj;
		pod::PhysicsBody* body = NULL;
		switch ( type ) {
			case 0: body = &limen::physics::create( world, obj, pod::Sphere{ 2.0f }, 1.0f ); break;
			case 1: body = &limen::physics::create( world, obj, pod::AABB{ {-2,-2,-2}, {2,2,2} }, 1.0f ); break;
			case 2: body = &limen::physics::create( world, obj, pod::OBB{ .center = {}, .extent = { 2, 2, 2 } }, 1.0f ); break;
			default: body = &limen::physics::create( world, obj, pod::Capsule{ 1.0f, { 0, 1.0f, 0 } }, 1.0f ); break;
		}
		body->bounds = impl::computeAABB( *body );
		impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );
		auto q = limen::physics::rayCast( ray, world, 100.0f );
		EXPECT_TRUE( q.hit );
		EXPECT_NEAR( q.contact.penetration, 0.0f, EPS );
		EXPECT_NEAR( q.contact.normal.z, -1.0f, 1.0e-4f ); // back along the ray
	}
})

// ...and one that starts outside is not affected: it hits the near surface
TEST(Ray_OriginOutside_HitsTheNearSurface, {
	const pod::Ray ray{ { 0.0f, 0.0f, -5.0f }, { 0, 0, 1 } };
	for ( int type = 0; type < 3; ++type ) {
		limen::physics::World world;
		limen::Object obj;
		pod::PhysicsBody* body = NULL;
		switch ( type ) {
			case 0: body = &limen::physics::create( world, obj, pod::Sphere{ 2.0f }, 1.0f ); break;
			case 1: body = &limen::physics::create( world, obj, pod::AABB{ {-2,-2,-2}, {2,2,2} }, 1.0f ); break;
			default: body = &limen::physics::create( world, obj, pod::Capsule{ 1.0f, { 0, 1.0f, 0 } }, 1.0f ); break;
		}
		body->bounds = impl::computeAABB( *body );
		impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );
		auto q = limen::physics::rayCast( ray, world, 100.0f );
		EXPECT_TRUE( q.hit );
		EXPECT_NEAR( q.contact.penetration, type == 2 ? 4.0f : 3.0f, 1.0e-3f ); // capsule radius 1, sphere / box 2
		EXPECT_NEAR( q.contact.normal.z, -1.0f, 1.0e-3f );
	}
})

// a convex hull away from the origin and turned (a Source prop's .phy) is hit where it is, as far along as the same box as an OBB, and a ray beside
// it misses (the ray was cast in the hull's own space against its support points in the world's: the editor's clicks went through props)
TEST(Ray_HitsAConvexHullWhereItIs, {
	for ( float turn : { 0.0f, 0.7f } ) {
		float t[2] = {};
		for ( int k = 0; k < 2; ++k ) {
			limen::physics::World world;
			limen::Object obj;
			auto& body = makeGjkBody( world, obj, k == 0 ? 4 : 2, { 10, 2, -5 }, turn );
			impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies );
			const auto q = limen::physics::rayCast( pod::Ray{ { 10.1f, 7, -4.9f }, { 0, -1, 0 } }, world, 100.0f );
			EXPECT_TRUE( q.hit && q.body == &body );
			t[k] = q.contact.penetration;
			if ( k == 0 ) {
				EXPECT_NEAR( q.contact.point.y, 7.0f - q.contact.penetration, 1.0e-4f );
				EXPECT_TRUE( q.contact.normal.y > 0.0f );
				EXPECT_FALSE( limen::physics::rayCast( pod::Ray{ { 12, 7, -5 }, { 0, -1, 0 } }, world, 100.0f ).hit );
				const auto inside = limen::physics::rayCast( pod::Ray{ { 10, 2, -5 }, { 0, 0, 1 } }, world, 100.0f ); // (from in it: where it starts)
				EXPECT_TRUE( inside.hit && inside.contact.penetration == 0.0f && inside.contact.normal.z < -0.99f );
			}
		}
		EXPECT_NEAR( t[0], t[1], 1.0e-3f );
	}
})

namespace {
	struct FrictionRig {
		limen::physics::World world;
		limen::Object objA, objB;
		pod::PhysicsBody* body = NULL;
		pod::Vector3f normal;
		pod::Vector3f downhill; // along the slope, downwards
		FrictionRig( bool capsule, const pod::Vector3f& planeNormal, float staticFriction, float dynamicFriction, bool lockRotation = true ) {
			normal = limen::vector::normalize( planeNormal );
			body = capsule ? &limen::physics::create( world, objA, pod::Capsule{ 0.5f, pod::Vector3f{ 0, 1, 0 } }, 1.0f ) : &limen::physics::create( world, objA, pod::Sphere{ 0.5f }, 1.0f );
			auto& plane = limen::physics::create( world, objB, pod::Plane{ planeNormal, 0.0f }, 0.0f );
			body->material.staticFriction = plane.material.staticFriction = staticFriction;
			body->material.dynamicFriction = plane.material.dynamicFriction = dynamicFriction;
			if ( lockRotation ) body->angularFactor = {};
			world.gravity = { 0, -9.81f, 0 };
			downhill = limen::vector::normalize( pod::Vector3f{ 0, -1, 0 } - normal * limen::vector::dot( pod::Vector3f{ 0, -1, 0 }, normal ) );
			if ( limen::vector::magnitude( downhill ) < 0.5f ) downhill = {}; // flat
			// resting on the plane, the lowest point of the shape just touching it
			float lowest = capsule ? 1.0f * normal.y + 0.5f : 0.5f;
			body->transform->position = normal * lowest + ( capsule ? pod::Vector3f{ 0, 1, 0 } - normal * normal.y : pod::Vector3f{} ) * 0.0f;
			if ( capsule ) body->transform->position = normal * 0.5f + pod::Vector3f{ 0, 1, 0 };
		}
		void run( float seconds ) { for ( int i = 0; i < (int) std::round( seconds * 60.0f ); ++i ) limen::physics::step( world, 1.0f / 60.0f ); }
	};
}

// mu 2 > tan 45, so a body on a 45 degree slope stays, sphere and capsule
TEST(Friction_HoldsOnASlope, {
	for ( bool capsule : { false, true } ) {
		FrictionRig rig( capsule, { 0, 1, 1 }, 2.0f, 1.5f );
		auto start = rig.body->transform->position;
		rig.run( 3.0f );
		EXPECT_TRUE( limen::vector::distance( rig.body->transform->position, start ) < 0.005f );
		EXPECT_NEAR( limen::vector::dot( rig.body->velocity, rig.downhill ), 0.0f, 0.02f );
	}
})

// ...and with too little (mu 0.3 < tan 45) it accelerates at g (sin - mu cos)
TEST(Friction_SlidesOnASlopeAtTheRightAcceleration, {
	const float theta = 3.14159265f / 4.0f, mu = 0.3f;
	const float expected = 9.81f * ( std::sin( theta ) - mu * std::cos( theta ) );
	for ( bool capsule : { false, true } ) {
		FrictionRig rig( capsule, { 0, 1, 1 }, mu, mu );
		rig.run( 1.0f );
		float speed = limen::vector::dot( rig.body->velocity, rig.downhill );
		EXPECT_NEAR( speed, expected * 1.0f, expected * 0.08f );
		EXPECT_NEAR( limen::vector::dot( rig.body->velocity, rig.normal ), 0.0f, 0.05f ); // stays on the plane
	}
})

// a body pushed along level ground slows at mu g and stops after v^2 / (2 mu g)
TEST(Friction_StopsASlidingBodyOnLevelGround, {
	const float mu = 0.5f, v0 = 3.0f;
	for ( bool capsule : { false, true } ) {
		FrictionRig rig( capsule, { 0, 1, 0 }, mu, mu );
		float x0 = rig.body->transform->position.x;
		rig.body->velocity = { v0, 0, 0 };
		rig.run( 0.3f );
		EXPECT_NEAR( rig.body->velocity.x, v0 - mu * 9.81f * 0.3f, 0.15f ); // slowing at mu g
		rig.run( 2.0f );
		EXPECT_NEAR( rig.body->velocity.x, 0.0f, 0.02f );
		EXPECT_NEAR( rig.body->transform->position.x - x0, v0 * v0 / ( 2.0f * mu * 9.81f ), 0.12f );
	}
})

TEST(Friction_ActsAgainstSlipInEveryDirection, {
	FrictionRig rig( false, { 0, 1, 1 }, 2.0f, 1.5f );
	rig.body->velocity = { 2.0f, 0, 0 }; // across the slope
	rig.run( 2.0f );
	EXPECT_NEAR( rig.body->velocity.x, 0.0f, 0.02f );
	EXPECT_NEAR( limen::vector::dot( rig.body->velocity, rig.downhill ), 0.0f, 0.02f );
})

// kinetic friction is what a sliding body feels, static is the threshold: mu_s 1 holds, mu_d 0.2 once pushed
TEST(Friction_StaticHoldsKineticSlides, {
	{
		FrictionRig rig( false, { 0, 1.7320508f, 1 }, 1.0f, 0.2f );
		rig.run( 2.0f );
		EXPECT_NEAR( limen::vector::dot( rig.body->velocity, rig.downhill ), 0.0f, 0.02f );
	}
	{
		FrictionRig rig( false, { 0, 1.7320508f, 1 }, 1.0f, 0.2f );
		rig.body->velocity = rig.downhill * 5.0f;
		rig.run( 0.5f );
		float expected = 5.0f + 9.81f * ( 0.5f - 0.2f * 0.8660254f ) * 0.5f;
		EXPECT_NEAR( limen::vector::dot( rig.body->velocity, rig.downhill ), expected, expected * 0.08f );
	}
})

TEST(Friction_DoesNotEatAScriptDrivenBodysSpeed, {
	FrictionRig rig( true, { 0, 1, 0 }, 0.5f, 0.3f ); // the default materials
	float x0 = rig.body->transform->position.x;
	for ( int i = 0; i < 60; ++i ) {
		rig.body->velocity.x = 5.0f; // what the movement script does
		limen::physics::step( rig.world, 1.0f / 60.0f );
	}
	EXPECT_NEAR( rig.body->transform->position.x - x0, 5.0f, 0.25f ); // 1 s at 5 m/s
	EXPECT_NEAR( rig.body->transform->position.y, 1.5f, 0.05f ); // and still on the ground
})

namespace {
	pod::Vector3f bruteForceDirection( const pod::PhysicsBody& a, const pod::PhysicsBody& b, float& depth ) {
		float best = FLT_MAX; pod::Vector3f bestN = {};
		auto consider = [&]( const pod::Vector3f& n ) { float h = limen::vector::dot( impl::supportMinkowski( a, b, n ), n ); if ( h < best ) { best = h; bestN = n; } };
		for ( int axis = 0; axis < 3; ++axis ) for ( float sign : { -1.0f, 1.0f } ) { pod::Vector3f n = {}; n[axis] = sign; consider( n ); }
		const int count = 2000;
		for ( int i = 0; i < count; ++i ) { float y = 1.0f - 2.0f * ( i + 0.5f ) / count, r = std::sqrt( 1.0f - y * y ), phi = i * 2.399963f; consider( pod::Vector3f{ std::cos( phi ) * r, y, std::sin( phi ) * r } ); }
		depth = best;
		return bestN;
	}
}
// every narrowphase normal points A to B, step() used to reorient them by origin which broke floors
TEST(Narrowphase_NormalsPointFromAToB, {
	const bool useGjk = limen::physics::settings.useGjk;
	size_t checked = 0, wrong = 0;
	limen::stl::unordered_map<limen::stl::string, size_t> wrongBy;
	auto report = [&]( const char* what, const char* name, float dot ) { ++wrong; ++wrongBy[FMT_FORMAT("({}) {}", what, name)]; };

	// the shapes that can be brute forced: the push direction is the n with the smallest h(n)
	for ( bool general : { false, true } ) {
		limen::physics::settings.useGjk = general;
		forEachGjkConfiguration( [&]( const GjkCase& c, const pod::Vector3f& direction, float distance, float turn, pod::PhysicsBody& a, pod::PhysicsBody& b ) {
			float depth; auto truth = bruteForceDirection( a, b, depth );
			if ( depth < 0.1f ) return; // clearly overlapping
			if ( limen::vector::dot( impl::supportMinkowski( a, b, -truth ), -truth ) < depth + 0.1f ) return;
			pod::Manifold manifold;
			if ( !impl::generateManifold( a, b, manifold, 0.016f ) || manifold.points.empty() ) return;
			size_t best = 0; for ( size_t i = 1; i < manifold.points.size(); ++i ) if ( manifold.points[i].penetration > manifold.points[best].penetration ) best = i;
			float d = limen::vector::dot( manifold.points[best].normal, truth );
			if ( std::fabs( d ) < 0.5f ) return;
			++checked;
			if ( d < 0 ) report( general ? "gjk" : "specialised", c.name, d );
		});
	}
	limen::physics::settings.useGjk = false;

	// planes and meshes, with the plane / mesh as A and as B
	for ( int type = 0; type < 4; ++type ) for ( int surface = 0; surface < 2; ++surface ) for ( bool surfaceFirst : { true, false } ) {
		const char* names[] = { "sphere", "aabb", "obb", "capsule" };
		limen::physics::World world;
		limen::Object surfaceObj, bodyObj;
		limen::Mesh floorMesh = impl::generateMesh( 4.0f );
		pod::Vector3f up = surface == 0 ? limen::vector::normalize( pod::Vector3f{ 0, 1, 1 } ) : pod::Vector3f{ 0, 1, 0 };
		pod::PhysicsBody* surfaceBody = NULL;
		if ( surface == 0 ) surfaceBody = &limen::physics::create( world, surfaceObj, pod::Plane{ up, 0.0f }, 0.0f );
		else surfaceBody = &limen::physics::create( world, surfaceObj, floorMesh, 0.0f );
		pod::PhysicsBody* body = NULL;
		switch ( type ) {
			case 0: body = &limen::physics::create( world, bodyObj, pod::Sphere{ 0.5f }, 1.0f ); break;
			case 1: body = &limen::physics::create( world, bodyObj, pod::AABB{ {-0.5f,-0.5f,-0.5f}, {0.5f,0.5f,0.5f} }, 1.0f ); break;
			case 2: body = &limen::physics::create( world, bodyObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f ); break;
			default: body = &limen::physics::create( world, bodyObj, pod::Capsule{ 0.4f, { 0, 0.6f, 0 } }, 1.0f ); break;
		}
		if ( type == 2 ) body->transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0.3f, 0.2f, 1.0f }, 0.3f );
		body->transform->position = {};
		body->bounds = impl::computeAABB( *body );
		// sunk 0.1 into the surface: its lowest point along the way out is that far below it
		float below = -limen::vector::dot( impl::support( *body, -up ), up );
		body->transform->position = up * ( below - 0.1f );
		surfaceBody->bounds = impl::computeAABB( *surfaceBody );
		body->bounds = impl::computeAABB( *body );
		pod::PhysicsBody& a = surfaceFirst ? *surfaceBody : *body;
		pod::PhysicsBody& b = surfaceFirst ? *body : *surfaceBody;
		pod::Manifold manifold;
		if ( !impl::generateManifold( a, b, manifold, 0.016f ) || manifold.points.empty() ) { ++checked; report( "no contact at all", FMT_FORMAT("{} vs {}{}", names[type], surface == 0 ? "plane" : "mesh", surfaceFirst ? " (surface is A)" : " (surface is B)").c_str(), 0 ); continue; }
		size_t best = 0; for ( size_t i = 1; i < manifold.points.size(); ++i ) if ( manifold.points[i].penetration > manifold.points[best].penetration ) best = i;
		pod::Vector3f expected = surfaceFirst ? up : -up;
		float d = limen::vector::dot( manifold.points[best].normal, expected );
		++checked;
		if ( d < 0.8f ) report( surface == 0 ? "plane" : "mesh", FMT_FORMAT("{} {}", names[type], surfaceFirst ? "vs surface as B" : "surface as A").c_str(), d );
	}
	limen::physics::settings.useGjk = useGjk;
	for ( auto& [name, count] : wrongBy ) LIMEN_MSG_DEBUG("normal points the wrong way {}: {} times", name, count);
	LIMEN_MSG_DEBUG("normal directions: {} checked, {} wrong", checked, wrong);
	EXPECT_TRUE( checked > 150 );
	EXPECT_EQ( wrong, (size_t) 0 );
})

// capsule axis crossing a triangle: both sides are ways out, the nearer is the normal
TEST(Narrowphase_CapsuleCrossingATriangleLeavesByTheNearerSide, {
	const float useGjk = limen::physics::settings.useGjk;
	limen::physics::settings.useGjk = false;
	// the capsule is 0.4 round with its axis from y - 0.6 to y + 0.6; the quad is at y = 0 facing up
	for ( bool surfaceFirst : { true, false } ) for ( float y : { 0.1f, -0.1f, 0.3f, -0.3f } ) {
		limen::physics::World world;
		limen::Object surfaceObj, bodyObj;
		limen::Mesh floorMesh = impl::generateMesh( 4.0f );
		auto& surface = limen::physics::create( world, surfaceObj, floorMesh, 0.0f );
		auto& capsule = limen::physics::create( world, bodyObj, pod::Capsule{ 0.4f, { 0, 0.6f, 0 } }, 1.0f );
		capsule.transform->position = { 0, y, 0 };
		surface.bounds = impl::computeAABB( surface );
		capsule.bounds = impl::computeAABB( capsule );
		pod::PhysicsBody& a = surfaceFirst ? surface : capsule;
		pod::PhysicsBody& b = surfaceFirst ? capsule : surface;
		pod::Manifold manifold;
		bool hit = impl::generateManifold( a, b, manifold, 0.016f ) && !manifold.points.empty();
		EXPECT_TRUE( hit );
		if ( !hit ) continue;
		size_t best = 0; for ( size_t i = 1; i < manifold.points.size(); ++i ) if ( manifold.points[i].penetration > manifold.points[best].penetration ) best = i;
		float depth = 1.0f - std::abs( y );
		pod::Vector3f way = { 0, y >= 0.0f ? 1.0f : -1.0f, 0 }; // from the surface out to the capsule
		pod::Vector3f expected = surfaceFirst ? way : -way;
		EXPECT_GT( limen::vector::dot( manifold.points[best].normal, expected ), 0.9f );
		EXPECT_NEAR( manifold.points[best].penetration, depth, 0.02f );
	}
	limen::physics::settings.useGjk = useGjk;
})

// a capsule's round end beside a box's edge, apart by more than its radius between them though within it along each of the box's axes, does not
// meet it (as a portal's lining under an opening a hair over the floor: the axes alone had the player stand in the air in front of it); nearer, it
// meets it along the way from the edge, rolling over it; standing on the face, straight up
TEST(Narrowphase_ACapsulesRoundEndMeetsABoxsEdgeOnlyWithinItsRadius, {
	const float useGjk = limen::physics::settings.useGjk;
	limen::physics::settings.useGjk = false;
	for ( bool boxFirst : { true, false } ) {
		limen::physics::World world;
		limen::Object boxObj, bodyObj;
		// the box's top face at y = 0, its front at z = 0 (it lies behind, z < 0); the capsule 0.4 round, its segment 0.5 above and below its middle
		auto& box = limen::physics::create( world, boxObj, pod::OBB{ .center = { 0, -0.5f, -1.0f }, .extent = { 2, 0.5f, 1 } }, 0.0f );
		auto& capsule = limen::physics::create( world, bodyObj, pod::Capsule{ 0.4f, { 0, 0.5f, 0 } }, 1.0f );
		const auto meets = [&]( const pod::Vector3f& at, pod::Vector3f* normal ) {
			capsule.transform->position = at;
			box.bounds = impl::computeAABB( box );
			capsule.bounds = impl::computeAABB( capsule );
			pod::Manifold manifold;
			const bool hit = impl::generateManifold( boxFirst ? box : capsule, boxFirst ? capsule : box, manifold, 0.016f ) && !manifold.points.empty();
			if ( hit && normal ) *normal = boxFirst ? manifold.points[0].normal : -manifold.points[0].normal; // (from the box out to the capsule)
			return hit;
		};
		// its lowest point at the face's height, 0.25 m in front of the edge: 0.47 m from it
		EXPECT_FALSE( meets( { 0, 0.9f, 0.25f }, nullptr ) );
		// its round end 0.3 m from the edge, along the diagonal
		pod::Vector3f normal = {};
		const pod::Vector3f diagonal = limen::vector::normalize( pod::Vector3f{ 0, 1, 1 } );
		EXPECT_TRUE( meets( pod::Vector3f{ 0, 0.5f, 0 } + diagonal * 0.3f, &normal ) );
		EXPECT_GT( limen::vector::dot( normal, diagonal ), 0.99f );
		// on the face: straight up
		EXPECT_TRUE( meets( { 0, 0.88f, -1.0f }, &normal ) );
		EXPECT_GT( normal.y, 0.99f );
	}
	limen::physics::settings.useGjk = useGjk;
})

// ---- sleeping and stacking ----
namespace {
	struct Rest {
		limen::physics::World world;
		limen::Object floorObj;
		Rest() { limen::physics::create( world, floorObj, pod::Plane{ {0,1,0}, 0.0f }, 0.0f ); }
		void run( float seconds ) { for ( int i = 0; i < (int) std::round( seconds * 60.0f ); ++i ) limen::physics::step( world, 1.0f / 60.0f ); }
	};
	bool touching( const limen::physics::World& world, const pod::PhysicsBody& a, const pod::PhysicsBody& b ) {
		for ( auto& e : world.collisionEvents ) if ( ( e.a == &a && e.b == &b ) || ( e.a == &b && e.b == &a ) ) return e.state != pod::CollisionState::EXIT;
		return false;
	}
}

// a stack at rest sleeps as a whole
TEST(Sleep_AStackSleepsTogether, {
	Rest rig;
	limen::Object objs[3];
	pod::PhysicsBody* boxes[3];
	for ( int i = 0; i < 3; ++i ) { boxes[i] = &limen::physics::create( rig.world, objs[i], pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f ); boxes[i]->transform->position = { 0, 0.52f + i * 1.02f, 0 }; }
	rig.run( 4.0f );
	for ( int i = 0; i < 3; ++i ) {
		EXPECT_FALSE( boxes[i]->activity.awake );
		EXPECT_NEAR( boxes[i]->transform->position.y, 0.5f + i * 1.0f, 0.06f );
		EXPECT_NEAR( boxes[i]->transform->position.x, 0.0f, 0.05f );
	}
})

// not asleep while any body of it moves or is kept awake from outside
TEST(Sleep_AnIslandSleepsOnlyWhenEveryBodyIsStill, {
	Rest rig;
	limen::Object lowObj, highObj;
	auto& low = limen::physics::create( rig.world, lowObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
	auto& high = limen::physics::create( rig.world, highObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
	low.transform->position = { 0, 0.52f, 0 }; high.transform->position = { 0, 1.54f, 0 };
	for ( int i = 0; i < 180; ++i ) { limen::physics::applyForce( high, { 0, 0, 0 } ); limen::physics::step( rig.world, 1.0f / 60.0f ); }
	EXPECT_TRUE( high.activity.awake );
	EXPECT_TRUE( low.activity.awake );
	rig.run( 3.0f );
	EXPECT_FALSE( high.activity.awake );
	EXPECT_FALSE( low.activity.awake );
})

// the still time is consecutive: 0.3 s still, a bump, 0.3 s still is not asleep (it used to add up)
TEST(Sleep_TheTimerResetsWhenTheBodyMoves, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{ 0.5f }, 1.0f );
	for ( int i = 0; i < 18; ++i ) limen::physics::step( world, 1.0f / 60.0f ); // 0.3 s still
	EXPECT_TRUE( body.activity.awake );
	body.velocity = { 2, 0, 0 }; // moved from outside, not through the API
	limen::physics::step( world, 1.0f / 60.0f );
	body.velocity = {};
	for ( int i = 0; i < 24; ++i ) limen::physics::step( world, 1.0f / 60.0f );
	EXPECT_TRUE( body.activity.awake );
	for ( int i = 0; i < 12; ++i ) limen::physics::step( world, 1.0f / 60.0f ); // 0.6 s since it moved
	EXPECT_FALSE( body.activity.awake );
})

// a turn is as still as the body's farthest point: a small slow one is still, a large one at the same rate isn't (its end moves a metre a second)
TEST(Sleep_ATurnIsMeasuredAtTheEndOfTheBody, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object smallObj, largeObj;
	auto& small = limen::physics::create( world, smallObj, pod::Sphere{ 0.1f }, 1.0f );
	auto& large = limen::physics::create( world, largeObj, pod::Sphere{ 3.0f }, 1.0f );
	small.transform->position = { -20, 0, 0 };
	large.transform->position = {  20, 0, 0 };
	for ( int i = 0; i < 90; ++i ) {
		small.angularVelocity = { 0, 0, 0.8f };
		large.angularVelocity = { 0, 0, 0.8f };
		limen::physics::step( world, 1.0f / 60.0f );
	}
	EXPECT_FALSE( small.activity.awake ); // its end moves at 0.08 m/s
	EXPECT_TRUE( large.activity.awake ); // its end moves at 2.4 m/s
})

// a body that must not sleep, and what it is in an island with, does not
TEST(Sleep_AllowSleepFalseNeverSleeps, {
	Rest rig;
	limen::Object lowObj, highObj;
	auto& low = limen::physics::create( rig.world, lowObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
	auto& high = limen::physics::create( rig.world, highObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
	low.transform->position = { 0, 0.52f, 0 }; high.transform->position = { 0, 1.54f, 0 };
	high.activity.allowSleep = false;
	rig.run( 5.0f );
	EXPECT_TRUE( high.activity.awake );
	EXPECT_TRUE( low.activity.awake );
})

// sleeping does not end a contact, waking does not start one
TEST(Sleep_ContactsPersistWhileAsleep, {
	Rest rig;
	limen::Object obj;
	auto& body = limen::physics::create( rig.world, obj, pod::Sphere{ 0.5f }, 1.0f );
	body.transform->position = { 0, 0.52f, 0 };
	size_t enters = 0, exits = 0; bool everUntouching = false;
	for ( int i = 0; i < 240; ++i ) {
		limen::physics::step( rig.world, 1.0f / 60.0f );
		for ( auto& e : rig.world.collisionEvents ) { if ( e.state == pod::CollisionState::ENTER ) ++enters; if ( e.state == pod::CollisionState::EXIT ) ++exits; }
		if ( i > 20 && !touching( rig.world, body, *rig.world.bodies[0] ) ) everUntouching = true;
	}
	EXPECT_FALSE( body.activity.awake );
	EXPECT_EQ( enters, (size_t) 1 );
	EXPECT_EQ( exits, (size_t) 0 );
	EXPECT_FALSE( everUntouching );
	for ( auto& e : rig.world.collisionEvents ) EXPECT_NEAR( e.impulse, 0.0f, 1.0e-6f );
	limen::physics::setVelocity( body, { 0, 0.5f, 0 } ); // woken from outside
	rig.run( 0.5f );
	for ( auto& e : rig.world.collisionEvents ) EXPECT_TRUE( e.state != pod::CollisionState::ENTER );
})

TEST(Sleep_WakesWhenItsSupportIsRemoved, {
	limen::physics::World world;
	limen::Object platformObj, boxObj, topObj;
	limen::physics::create( world, platformObj, pod::AABB{ {-5,-1,-5}, {5,0,5} }, 0.0f );
	auto& box = limen::physics::create( world, boxObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
	auto& top = limen::physics::create( world, topObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
	box.transform->position = { 0, 0.52f, 0 }; top.transform->position = { 0, 1.54f, 0 };
	for ( int i = 0; i < 240; ++i ) limen::physics::step( world, 1.0f / 60.0f );
	EXPECT_FALSE( box.activity.awake );
	EXPECT_FALSE( top.activity.awake );
	float y = box.transform->position.y;
	limen::physics::destroy( platformObj );
	EXPECT_TRUE( box.activity.awake );
	for ( int i = 0; i < 30; ++i ) limen::physics::step( world, 1.0f / 60.0f );
	EXPECT_TRUE( box.transform->position.y < y - 0.5f ); // it fell, and took what was on it along
	EXPECT_TRUE( top.transform->position.y < 1.0f );
})

// moving a sleeping body from outside (a teleport) wakes it where it was put
TEST(Sleep_WakesWhenMovedFromOutside, {
	Rest rig;
	limen::Object obj;
	auto& body = limen::physics::create( rig.world, obj, pod::Sphere{ 0.5f }, 1.0f );
	auto& entity = obj.getComponent<pod::Transform<>>();
	entity.position = { 0, 0.52f, 0 };
	for ( int i = 0; i < 240; ++i ) limen::physics::tick( rig.world, 1.0f / 60.0f );
	EXPECT_FALSE( body.activity.awake );
	entity.position = { 3, 4, 0 }; // what a script does
	limen::physics::tick( rig.world, 1.0f / 60.0f );
	EXPECT_TRUE( body.activity.awake );
	rig.run( 0.3f );
	EXPECT_TRUE( body.transform->position.y < 4.0f && body.transform->position.x > 2.9f ); // it falls from where it was put
})

// a body on a moving platform is carried by friction and doesn't sleep while it is
TEST(Sleep_AMovingPlatformKeepsWhatItCarriesAwake, {
	limen::physics::World world;
	limen::Object platformObj, boxObj;
	auto& platform = limen::physics::create( world, platformObj, pod::AABB{ {-50,-1,-50}, {50,0,50} }, 0.0f );
	auto& box = limen::physics::create( world, boxObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
	box.material.staticFriction = box.material.dynamicFriction = platform.material.staticFriction = platform.material.dynamicFriction = 0.8f;
	box.transform->position = { 0, 0.52f, 0 };
	for ( int i = 0; i < 120; ++i ) limen::physics::step( world, 1.0f / 60.0f ); // settle
	for ( int i = 0; i < 180; ++i ) { limen::physics::setVelocity( platform, { 0.05f, 0, 0 } ); limen::physics::step( world, 1.0f / 60.0f ); } // 3 s at 5 cm/s: below the sleep speed
	EXPECT_TRUE( box.activity.awake );
	EXPECT_NEAR( box.velocity.x, 0.05f, 0.02f );
	for ( int i = 0; i < 120; ++i ) { limen::physics::setVelocity( platform, { 1.0f, 0, 0 } ); limen::physics::step( world, 1.0f / 60.0f ); }
	EXPECT_NEAR( box.velocity.x, 1.0f, 0.1f ); // carried along at the platform's speed
	limen::physics::setVelocity( platform, {} );
	for ( int i = 0; i < 240; ++i ) limen::physics::step( world, 1.0f / 60.0f );
	EXPECT_FALSE( box.activity.awake ); // and asleep again once nothing moves
})

TEST(Stacking_OffCentreBoxesComeToRest, {
	for ( int floorType = 0; floorType < 3; ++floorType ) {
		limen::physics::World world;
		limen::Object floorObj, aObj, bObj;
		if ( floorType == 0 ) limen::physics::create( world, floorObj, pod::Plane{ {0,1,0}, 0.0f }, 0.0f );
		else if ( floorType == 1 ) limen::physics::create( world, floorObj, pod::AABB{ {-10,-1,-10}, {10,0,10} }, 0.0f );
		else limen::physics::create( world, floorObj, pod::OBB{ .center = { 0, -0.5f, 0 }, .extent = { 10, 0.5f, 10 } }, 0.0f );
		auto& a = limen::physics::create( world, aObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
		auto& b = limen::physics::create( world, bObj, pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
		a.transform->position = { 0, 0.8f, 0 }; a.transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 0.4f );
		b.transform->position = { 0.1f, 2.2f, 0 };
		for ( int i = 0; i < 480; ++i ) limen::physics::step( world, 1.0f / 60.0f );
		EXPECT_FALSE( a.activity.awake );
		EXPECT_FALSE( b.activity.awake );
		EXPECT_TRUE( limen::vector::norm( b.velocity ) < 0.01f );
		EXPECT_TRUE( std::fabs( b.transform->position.x ) < 3.0f ); // not wandered off
	}
})

// light box under a much heavier one on static floor: what does not move wins the position correction
TEST(Stacking_AHeavyBodyPressedIntoALightOneDoesNotPushItThroughTheFloor, {
	const bool ngs = limen::physics::settings.ngsPositionSolver;
	limen::physics::settings.ngsPositionSolver = true;
	for ( int floorType = 0; floorType < 2; ++floorType ) {
		limen::physics::World world;
		limen::Object floorObj, lightObj, heavyObj;
		if ( floorType == 0 ) limen::physics::create( world, floorObj, pod::AABB{ {-10,-1,-10}, {10,0,10} }, 0.0f );
		else limen::physics::create( world, floorObj, pod::OBB{ .center = { 0, -0.5f, 0 }, .extent = { 10, 0.5f, 10 } }, 0.0f );
		auto& light = limen::physics::create( world, lightObj, pod::OBB{ .center = {}, .extent = { 0.4f, 0.25f, 0.4f } }, 3.0f );
		auto& heavy = limen::physics::create( world, heavyObj, pod::OBB{ .center = {}, .extent = { 0.4f, 0.5f, 0.4f } }, 90.0f );
		light.transform->position = { 0, 0.25f, 0 };
		heavy.transform->position = { 0, 0.5f + 0.5f - 0.3f, 0 }; // 0.3 m into the light one
		float lowest = 0.0f;
		for ( int i = 0; i < 120; ++i ) {
			limen::physics::step( world, 1.0f / 60.0f );
			if ( i >= 30 ) lowest = std::min( lowest, light.transform->position.y - 0.25f );
		}
		EXPECT_TRUE( limen::vector::isValid( light.transform->position ) );
		EXPECT_TRUE( lowest > -0.15f );
	}
	limen::physics::settings.ngsPositionSolver = ngs;
})

TEST(Narrowphase_DegenerateDirectionsAreGeometric, {
	limen::physics::World world;
	limen::Object capsuleObj, sphereObj, capsule2Obj;
	auto& capsule = limen::physics::create( world, capsuleObj, pod::Capsule{ 0.5f, { 0, 1.0f, 0 } }, 1.0f );
	auto& sphere = limen::physics::create( world, sphereObj, pod::Sphere{ 1.2f }, 0.0f );
	capsule.transform->position = { 0, 1.0f, 0 }; sphere.transform->position = { 0, 0.15f, 0 };
	capsule.bounds = impl::computeAABB( capsule ); sphere.bounds = impl::computeAABB( sphere );
	pod::Manifold m;
	EXPECT_TRUE( impl::capsuleSphere( capsule, sphere, m ) && !m.points.empty() );
	if ( !m.points.empty() ) EXPECT_TRUE( m.points[0].normal.y < -0.99f );
	pod::Manifold reversed;
	EXPECT_TRUE( impl::sphereCapsule( sphere, capsule, reversed ) && !reversed.points.empty() );
	if ( !reversed.points.empty() ) EXPECT_TRUE( reversed.points[0].normal.y > 0.99f );

	// two capsules whose axes cross
	auto& other = limen::physics::create( world, capsule2Obj, pod::Capsule{ 0.5f, { 1.0f, 0, 0 } }, 1.0f );
	other.transform->position = { 0, 1.2f, 0 };
	other.bounds = impl::computeAABB( other );
	pod::Manifold crossing;
	EXPECT_TRUE( impl::capsuleCapsule( capsule, other, crossing ) && !crossing.points.empty() );
	if ( !crossing.points.empty() ) {
		EXPECT_TRUE( limen::vector::isValid( crossing.points[0].normal ) );
		EXPECT_NEAR( limen::vector::norm( crossing.points[0].normal ), 1.0f, 1.0e-3f );
		EXPECT_TRUE( crossing.points[0].normal.y > 0.9f );
	}
})

// ...which lets a capsule starting inside a static sphere (the player's spawn in dark) come out of the top and stand
TEST(Capsule_StartingInsideAStaticSphereIsPushedOutTheNearestWay, {
	limen::physics::World world;
	limen::Object capsuleObj, sphereObj;
	auto& capsule = limen::physics::create( world, capsuleObj, pod::Capsule{ 0.5f, { 0, 1.0f, 0 } }, 1.0f );
	auto& sphere = limen::physics::create( world, sphereObj, pod::Sphere{ 1.2f }, 0.0f );
	capsule.angularFactor = {};
	limen::physics::setColliderCategory( capsule, "PLAYER" ); // (the player's: a body put inside something still that is not a character's starts asleep there)
	sphere.transform->position = { 0, 0.15f, 0 };
	capsule.transform->position = { 0, 1.0f, 0 };
	for ( int i = 0; i < 240; ++i ) limen::physics::step( world, 1.0f / 60.0f );
	EXPECT_TRUE( capsule.transform->position.y > 2.5f && capsule.transform->position.y < 3.0f );
	EXPECT_TRUE( std::fabs( capsule.transform->position.x ) < 0.3f );
	EXPECT_TRUE( limen::vector::norm( capsule.velocity ) < 0.2f );
})

// ---- materials: how coefficients combine, rolling resistance, damping ----

// PhysX's rule: the later of AVERAGE < MIN < MULTIPLY < MAX wins
TEST(Material_CombineModes, {
	using M = pod::CombineMode;
	EXPECT_NEAR( impl::combineMaterial( M::AVERAGE, M::AVERAGE, 2.0f, 0.5f ), 1.25f, 1e-6f );
	EXPECT_NEAR( impl::combineMaterial( M::MIN, M::MIN, 2.0f, 0.5f ), 0.5f, 1e-6f );
	EXPECT_NEAR( impl::combineMaterial( M::MULTIPLY, M::MULTIPLY, 2.0f, 0.5f ), 1.0f, 1e-6f );
	EXPECT_NEAR( impl::combineMaterial( M::MAX, M::MAX, 2.0f, 0.5f ), 2.0f, 1e-6f );
	EXPECT_NEAR( impl::combineMaterial( M::AVERAGE, M::MIN, 2.0f, 0.5f ), 0.5f, 1e-6f ); // the higher priority of the two modes
	EXPECT_NEAR( impl::combineMaterial( M::MIN, M::MAX, 2.0f, 0.5f ), 2.0f, 1e-6f );
	EXPECT_NEAR( impl::combineMaterial( M::MULTIPLY, M::MIN, 2.0f, 0.5f ), 1.0f, 1e-6f );
	EXPECT_NEAR( impl::combineMaterial( M::MAX, M::AVERAGE, 2.0f, 0.5f ), 2.0f, 1e-6f );
})

TEST(Material_CombineModeDecidesWhetherItHolds, {
	struct Case { pod::CombineMode mode; bool holds; };
	const Case cases[] = {
		{ pod::CombineMode::AVERAGE, true }, // 1.25
		{ pod::CombineMode::MIN, false }, // 0.5
		{ pod::CombineMode::MULTIPLY, false },
		{ pod::CombineMode::MAX, true }, // 2.0
	};
	for ( auto& c : cases ) {
		FrictionRig rig( false, { 0, 1.0f, 1.1917536f }, 2.0f, 2.0f ); // 50 degrees: the slope's tangent is z / y
		rig.world.bodies[1]->material.staticFriction = rig.world.bodies[1]->material.dynamicFriction = 0.5f; // the plane
		rig.body->material.frictionCombine = c.mode;
		rig.run( 1.5f );
		float speed = limen::vector::dot( rig.body->velocity, rig.downhill );
		if ( c.holds ) { EXPECT_NEAR( speed, 0.0f, 0.05f ); } else { EXPECT_TRUE( speed > 1.0f ); }
	}
})

// rolling friction slows a ball at mu_r g / (r (1 + I / (m r^2))), without it keeps rolling
TEST(Material_RollingResistanceStopsABall, {
	const float radius = 0.5f, v0 = 2.0f;
	for ( float rolling : { 0.0f, 0.05f } ) {
		FrictionRig rig( false, { 0, 1, 0 }, 0.5f, 0.5f, false ); // free to rotate
		rig.body->angularDamping = 0.0f;
		rig.body->material.rollingFriction = rolling;
		rig.body->velocity = { v0, 0, 0 };
		rig.body->angularVelocity = { 0, 0, -v0 / radius }; // rolling without slipping
		float x0 = rig.body->transform->position.x;
		if ( rolling == 0.0f ) {
			rig.run( 3.0f );
			EXPECT_NEAR( rig.body->velocity.x, v0, 0.15f ); // keeps rolling
		} else {
			float inertiaRatio = ( 1.0f / rig.body->inverseInertiaTensor.z ) / ( 1.0f * radius * radius );
			float deceleration = rolling * 9.81f / ( radius * ( 1.0f + inertiaRatio ) );
			rig.run( 1.0f );
			EXPECT_NEAR( rig.body->velocity.x, v0 - deceleration * 1.0f, 0.15f );
			rig.run( v0 / deceleration );
			EXPECT_NEAR( rig.body->velocity.x, 0.0f, 0.1f ); // stopped
			EXPECT_NEAR( rig.body->transform->position.x - x0, v0 * v0 / ( 2.0f * deceleration ), 0.35f );
		}
	}
})

TEST(Material_SpinningFrictionStopsASpinningBall, {
	const float w0 = 4.0f;
	for ( float spinning : { 0.0f, 0.02f } ) {
		FrictionRig rig( false, { 0, 1, 0 }, 0.5f, 0.5f, false ); // free to rotate
		rig.body->angularDamping = 0.0f;
		rig.body->material.spinningFriction = spinning;
		rig.body->angularVelocity = { 0, w0, 0 };
		if ( spinning == 0.0f ) {
			rig.run( 2.0f );
			EXPECT_NEAR( rig.body->angularVelocity.y, w0, 0.1f ); // keeps turning
		} else {
			float inertia = 1.0f / rig.body->inverseInertiaTensor.y; // m = 1
			float deceleration = spinning * 9.81f / inertia;
			rig.run( 1.0f );
			EXPECT_NEAR( rig.body->angularVelocity.y, w0 - deceleration, 0.15f );
			rig.run( w0 / deceleration );
			EXPECT_NEAR( rig.body->angularVelocity.y, 0.0f, 0.1f ); // stopped, and not spun the other way
		}
	}
})

// damping is per body, in the air as on the ground: v *= 1 - d dt each step
TEST(Material_DampingIsPerBody, {
	limen::physics::World world;
	world.gravity = {};
	limen::Object obj;
	auto& body = limen::physics::create( world, obj, pod::Sphere{ 0.5f }, 1.0f );
	body.activity.allowSleep = false;
	body.linearDamping = 0.5f; body.angularDamping = 1.0f;
	body.velocity = { 4, 0, 0 }; body.angularVelocity = { 0, 3, 0 };
	for ( int i = 0; i < 60; ++i ) limen::physics::step( world, 1.0f / 60.0f );
	float linear = std::pow( 1.0f - 0.5f / 60.0f, 60.0f ), angular = std::pow( 1.0f - 1.0f / 60.0f, 60.0f );
	EXPECT_NEAR( body.velocity.x, 4.0f * linear, 0.05f );
	EXPECT_NEAR( body.angularVelocity.y, 3.0f * angular, 0.05f );
})

// ---- allocations ----

// once buffers have grown a step does not allocate, only the island task closures
TEST(Physics_AWarmStepAllocatesNextToNothing, {
	Rest rig;
	limen::Object objs[8];
	for ( int i = 0; i < 8; ++i ) {
		auto& box = limen::physics::create( rig.world, objs[i], pod::OBB{ .center = {}, .extent = { 0.5f, 0.5f, 0.5f } }, 1.0f );
		box.transform->position = { 0.05f * i, 0.52f + i * 1.03f, 0 };
		box.activity.allowSleep = false;
	}
	rig.run( 4.0f ); // buffers grow
	limen::profile::command( "reset" );
	limen::profile::enabled = true;
	const int steps = 120;
	rig.run( steps / 60.0f );
	limen::profile::enabled = false;
	double perStep = (double) limen::profile::allocations() / steps;
	LIMEN_MSG_DEBUG("allocations per warm step: {}\n{}", perStep, limen::profile::command( "allocations" ) ); // (by zone: where they come from)
	EXPECT_TRUE( perStep < 12.0 );
})


// bodies at rest on a mesh floor (closed box: top is two triangles, diagonal and edges make contacts)
namespace impl {
	limen::Mesh generateBoxMesh( const pod::Vector3f& half, const pod::Vector3f& center ) {
		pod::Vector3f corners[8];
		for ( int i = 0; i < 8; ++i ) corners[i] = center + pod::Vector3f{ ( i & 1 ) ? half.x : -half.x, ( i & 2 ) ? half.y : -half.y, ( i & 4 ) ? half.z : -half.z };
		// the four corners of each of the six faces, and the way out of it
		const int faces[6][4] = { { 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 } };
		const pod::Vector3f out[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		limen::stl::vector<pod::Vertex_3F2F> vertices;
		limen::stl::vector<uint16_t> indices;
		for ( int f = 0; f < 6; ++f ) {
			uint16_t base = (uint16_t) vertices.size();
			for ( int k = 0; k < 4; ++k ) vertices.push_back( { corners[faces[f][k]], pod::Vector2f{ (float) ( k & 1 ), (float) ( k >> 1 ) } } );
			// counter-clockwise seen from outside, whichever way the four corners were listed
			auto n = limen::vector::cross( corners[faces[f][1]] - corners[faces[f][0]], corners[faces[f][2]] - corners[faces[f][0]] );
			bool flip = limen::vector::dot( n, out[f] ) < 0;
			if ( !flip ) indices.insert( indices.end(), { base, (uint16_t) ( base + 1 ), (uint16_t) ( base + 2 ), base, (uint16_t) ( base + 2 ), (uint16_t) ( base + 3 ) } );
			else indices.insert( indices.end(), { base, (uint16_t) ( base + 2 ), (uint16_t) ( base + 1 ), base, (uint16_t) ( base + 3 ), (uint16_t) ( base + 2 ) } );
		}
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>( indices );
		mesh.updateDescriptor();
		return mesh;
	}
	// drops a body from `height` onto a box floor (top at y = 0), lies 4 s: how fast it still moves and how far below the floor it went
	template<typename F> void lieOnAMeshFloor( F make, float height, float& speed, float& sunk ) {
		auto saved = limen::physics::settings;
		limen::physics::World world;
		limen::Object floorObject, object;
		auto mesh = impl::generateBoxMesh( { 10, 0.2f, 10 }, { 0, -0.2f, 0 } );
		limen::physics::create( world, floorObject, mesh, 0.0f );
		float bottomOffset = 0;
		auto& body = make( world, object, bottomOffset );
		body.transform->position.y = height;
		float lowest = 1.0e9f;
		for ( int i = 0; i < 240; ++i ) limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps );
		speed = limen::vector::norm( body.velocity );
		sunk = bottomOffset - body.transform->position.y;
		limen::physics::destroy( object );
		limen::physics::destroy( floorObject );
		limen::physics::settings = saved;
	}
}
TEST(MeshFloor_ASphereLiesStill, {
	float speed = 0, sunk = 0;
	impl::lieOnAMeshFloor( []( limen::physics::World& world, limen::Object& object, float& bottom ) -> pod::PhysicsBody& {
		bottom = 0.17f; return limen::physics::create( world, object, pod::Sphere{ 0.17f }, 5.0f );
	}, 0.6f, speed, sunk );
	EXPECT_TRUE( speed < 0.05f );
	EXPECT_TRUE( sunk < 0.02f ); // the slop
})
TEST(MeshFloor_ALyingCapsuleLiesStill, {
	float speed = 0, sunk = 0;
	impl::lieOnAMeshFloor( []( limen::physics::World& world, limen::Object& object, float& bottom ) -> pod::PhysicsBody& {
		bottom = 0.06f; return limen::physics::create( world, object, pod::Capsule{ 0.06f, { 0.15f, 0, 0 } }, 3.0f );
	}, 0.5f, speed, sunk );
	EXPECT_TRUE( speed < 0.05f );
	EXPECT_TRUE( sunk < 0.02f );
})
TEST(MeshFloor_ADiagonalCapsuleLiesStill, {
	float speed = 0, sunk = 0;
	impl::lieOnAMeshFloor( []( limen::physics::World& world, limen::Object& object, float& bottom ) -> pod::PhysicsBody& {
		bottom = 0.06f; return limen::physics::create( world, object, pod::Capsule{ 0.06f, { 0.1f, 0, 0.1f } }, 3.0f );
	}, 0.5f, speed, sunk );
	EXPECT_TRUE( speed < 0.05f );
	EXPECT_TRUE( sunk < 0.02f );
})
TEST(MeshFloor_CapsulesLieOnTheFloorWhereverTheyLand, {
	struct Config { pod::Vector3f axis; float x, z; };
	Config configs[] = { { {0.15f,0,0}, 0, 0 }, { {0.15f,0,0}, 0.5f, 0.5f }, { {0.15f,0,0}, 0.5f, -0.5f }, { {0,0,0.15f}, 0, 0 }, { {0,0,0.15f}, 0.5f, 0.5f }, { {0.15f,0,0}, 3.0f, 1.0f }, { {0.15f,0,0}, 0, 1.0f }, { {0.15f, 0, 0}, 0, 0.1f } };
	for ( auto& c : configs ) {
		float speed = 0, sunk = 0;
		impl::lieOnAMeshFloor( [&]( limen::physics::World& world, limen::Object& object, float& bottom ) -> pod::PhysicsBody& {
			bottom = 0.06f;
			auto& body = limen::physics::create( world, object, pod::Capsule{ 0.06f, c.axis }, 3.0f );
			body.transform->position.x = c.x; body.transform->position.z = c.z;
			return body;
		}, 0.5f, speed, sunk );
		EXPECT_TRUE( speed < 0.1f );
		EXPECT_TRUE( sunk < 0.02f );
	}
})

namespace impl {
	float chainOnAMeshFloor( bool mesh, int links, float swing, float twist, float& gapOut, float& sunkOut ) {
		auto saved = limen::physics::settings;
		limen::physics::World world;
		world.gravity = { 0, -9.81f, 0 };
		limen::Object floorObject;
		std::deque<limen::Object> objects;
		auto boxMesh = impl::generateBoxMesh( { 10, 0.2f, 10 }, { 0, -0.2f, 0 } );
		if ( mesh ) limen::physics::create( world, floorObject, boxMesh, 0.0f );
		else { auto& g = limen::physics::create( world, floorObject, 0.0f ); g.transform->position = { 0, -0.2f, 0 }; limen::physics::initialize( g, pod::OBB{ .center = {}, .extent = { 10, 0.2f, 10 } } ); }
		limen::stl::vector<pod::PhysicsBody*> bodies;
		limen::stl::vector<pod::Constraint*> joints;
		const float length = 0.25f, radius = 0.06f;
		for ( int i = 0; i < links; ++i ) {
			auto& object = objects.emplace_back();
			auto& body = limen::physics::create( world, object, 3.0f );
			limen::physics::initialize( body, pod::Capsule{ radius, { length * 0.5f - radius, 0, 0 } } );
			body.transform->position = { ( i + 0.5f ) * length, 0.3f, 0 };
			bodies.push_back( &body );
		}
		for ( int i = 1; i < links; ++i ) {
			auto& joint = limen::physics::constrain( *bodies[i - 1], *bodies[i] );
			limen::physics::constrainConeTwist( joint, pod::Vector3f{ i * length, 0.3f, 0 }, pod::Vector3f{ 1, 0, 0 }, swing, twist );
			joints.push_back( &joint );
		}
		for ( int i = 0; i < 360; ++i ) limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps );
		float fastest = 0; gapOut = 0; sunkOut = 0;
		for ( int i = 0; i < 60; ++i ) {
			limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps );
			for ( auto* b : bodies ) { fastest = std::max( fastest, limen::vector::norm( b->velocity ) ); sunkOut = std::max( sunkOut, radius - b->transform->position.y ); }
			for ( auto* j : joints ) {
				auto tA = impl::getTransform( *j->a ), tB = impl::getTransform( *j->b );
				gapOut = std::max( gapOut, limen::vector::distance( impl::apply( tA, j->coneTwist.localAnchorA ), impl::apply( tB, j->coneTwist.localAnchorB ) ) );
			}
		}
		for ( auto& o : objects ) limen::physics::destroy( o );
		limen::physics::destroy( floorObject );
		limen::physics::settings = saved;
		return fastest;
	}
}
TEST(MeshFloor_AChainOfLimbsComesToRest, {
	float gap = 0, sunk = 0;
	float onBox = impl::chainOnAMeshFloor( false, 5, (float) M_PI / 2.0f, (float) M_PI / 4.0f, gap, sunk );
	float onMesh = impl::chainOnAMeshFloor( true, 5, (float) M_PI / 2.0f, (float) M_PI / 4.0f, gap, sunk );
	EXPECT_TRUE( onBox < 0.05f );
	EXPECT_TRUE( onMesh < 0.1f );
	EXPECT_TRUE( gap < 0.005f ); // the joints held
	EXPECT_TRUE( sunk < 0.02f );
})

// a lift moved by its entity at its own speed through frames of uneven length (a display's), which the fixed steps meet by whole steps: what stands on
// it rides at its speed as the steps go, never thrown up nor sinking (its place between frames goes by time, not by the frame's count of steps)
TEST(PhysicsActivity_ALiftMovedByItsEntityThroughUnevenFramesCarriesSteadily, {
	auto saved = limen::physics::settings;
	limen::physics::settings.fixedStep = true;
	limen::physics::settings.interpolate = false;
	{
		limen::physics::World world;
		limen::Object liftObj, boxObj;
		limen::physics::create( world, liftObj, pod::AABB{{-2,-0.25f,-2},{2,0.25f,2}}, 0.0f );
		auto& box = limen::physics::create( world, boxObj, pod::AABB{{-0.25f,-0.25f,-0.25f},{0.25f,0.25f,0.25f}}, 1.0f );
		boxObj.getComponent<pod::Transform<>>().position = { 0, 0.5f, 0 };
		const float frames[] = { 1.0f / 55, 1.0f / 72, 1.0f / 60, 1.0f / 48, 1.0f / 90, 1.0f / 61 };
		for ( int i = 0; i < 60; ++i ) limen::physics::tick( world, frames[i % 6] ); // (settled first)
		// where it is as the steps go: on a line of the lift's speed over the steps' time
		limen::stl::vector<std::pair<double, float>> at;
		double lastTime = -1.0;
		for ( int i = 0; i < 240; ++i ) {
			const float dt = frames[i % 6];
			liftObj.getComponent<pod::Transform<>>().position.y += 3.0f * dt; // (its entity, as a train's tick moves it before the steps)
			limen::physics::tick( world, dt );
			if ( i >= 30 && world.time != lastTime ) at.emplace_back( world.time, box.transform->position.y );
			lastTime = world.time;
		}
		double st = 0, sy = 0, stt = 0, sty = 0;
		for ( const auto& [ t, y ] : at ) { st += t; sy += y; stt += t * t; sty += t * y; }
		const double n = (double) at.size(), slope = ( n * sty - st * sy ) / ( n * stt - st * st ), offset = ( sy - slope * st ) / n;
		float worst = 0.0f;
		for ( const auto& [ t, y ] : at ) worst = std::max( worst, (float) std::fabs( y - ( slope * t + offset ) ) );
		EXPECT_NEAR( slope, 3.0, 0.05 );
		EXPECT_LT( worst, 0.01f );
		limen::physics::destroy( boxObj );
		limen::physics::destroy( liftObj );
	}
	limen::physics::settings = saved;
})
