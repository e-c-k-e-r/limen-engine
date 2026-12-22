// a body's shape is as big as its transform's scale makes it, the rule at pod::Collider (`test Scale`)
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

namespace {
	const pod::Vector3f once = { 1, 1, 1 }, twice = { 2, 2, 2 }, thrice = { 3, 3, 3 };
	const pod::Quaternion<> unturned = { 0, 0, 0, 1 };
	pod::OBB cube( float half ) { return pod::OBB{ .center = {}, .extent = { half, half, half } }; }
	pod::AABB box( float half ) { return pod::AABB{ .min = { -half, -half, -half }, .max = { half, half, half } }; }

	// a body on an object placed and scaled so: the entity's transform, which its body's is made from
	pod::PhysicsBody& placed( limen::physics::World& world, limen::Object& object, float mass, const pod::Vector3f& scale, const pod::Vector3f& position = {}, const pod::Quaternion<>& orientation = { 0, 0, 0, 1 } ) {
		auto& transform = object.getComponent<pod::Transform<>>();
		transform.position = position; transform.orientation = orientation; transform.scale = scale;
		return limen::physics::create( world, object, mass );
	}
	template<typename T> pod::PhysicsBody& make( limen::physics::World& world, limen::Object& object, const T& shape, float mass, const pod::Vector3f& scale, const pod::Vector3f& position = {}, const pod::Quaternion<>& orientation = { 0, 0, 0, 1 } ) {
		return limen::physics::initialize( ::placed( world, object, mass, scale, position, orientation ), shape );
	}
	void run( limen::physics::World& world, float seconds ) {
		for ( int i = 0; i < int( seconds * 60.0f ); ++i ) limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps );
	}
	// how high the centre of a body of `shape` so scaled and turned rests on a floor whose top is at 0
	template<typename T> float rests( const T& shape, const pod::Vector3f& scale, const pod::Quaternion<>& orientation = { 0, 0, 0, 1 }, bool turns = true ) {
		auto saved = limen::physics::settings;
		float height = 0.0f;
		{
			limen::physics::World world;
			limen::Object floorObject, bodyObject;
			make( world, floorObject, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } }, 0.0f, once, { 0, -0.5f, 0 } );
			auto& body = make( world, bodyObject, shape, 2.0f, scale, { 0, 2.5f, 0 }, orientation );
			if ( !turns ) body.angularFactor = {};
			run( world, 3.0f );
			height = impl::getTransform( body ).position.y;
			limen::physics::destroy( bodyObject );
			limen::physics::destroy( floorObject );
		}
		limen::physics::settings = saved;
		return height;
	}

	// a box with these half extents as a hull: 8 points, 12 faces wound outwards
	limen::Mesh boxHull( float h ) {
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		limen::stl::vector<pod::Vertex_3F2F> vertices;
		for ( int i = 0; i < 8; ++i ) vertices.emplace_back( pod::Vertex_3F2F{ pod::Vector3f{ ( i & 1 ) ? h : -h, ( i & 2 ) ? h : -h, ( i & 4 ) ? h : -h }, pod::Vector2f{} } );
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>({ 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3 });
		mesh.updateDescriptor();
		return mesh;
	}
	// a floor at y = 0 of two triangles over [-half, half]^2
	limen::Mesh floorMesh( float half ) {
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		mesh.insertVertices<pod::Vertex_3F2F>({
			{ pod::Vector3f{ -half, 0, -half }, pod::Vector2f{} }, { pod::Vector3f{ half, 0, -half }, pod::Vector2f{} },
			{ pod::Vector3f{ -half, 0, half }, pod::Vector2f{} }, { pod::Vector3f{ half, 0, half }, pod::Vector2f{} },
		});
		mesh.insertIndices<uint16_t>({ 0, 2, 1, 1, 2, 3 });
		mesh.updateDescriptor();
		return mesh;
	}
}

// a box, a box that does not turn (an AABB), a ball and an upright capsule, each 0.5 high and scaled twice over, rest 0.5 up
TEST(Scale_AScaledShapeRestsAtItsScaledHeight, {
	EXPECT_NEAR( ::rests( ::cube( 0.25f ), ::twice ), 0.5f, 0.03f );
	EXPECT_NEAR( ::rests( ::box( 0.25f ), ::twice ), 0.5f, 0.03f );
	EXPECT_NEAR( ::rests( pod::Sphere{ 0.25f }, ::twice ), 0.5f, 0.03f );
	EXPECT_NEAR( ::rests( pod::Capsule{ 0.125f, { 0, 0.125f, 0 } }, ::twice, ::unturned, false ), 0.5f, 0.03f );
})

// a hull scaled twice over rests on a mesh floor scaled three times across, where only the scaled floor reaches
TEST(Scale_AScaledHullRestsOnAScaledMeshFloor, {
	auto saved = limen::physics::settings;
	float height = 0.0f;
	{
		limen::physics::World world;
		limen::Mesh floor = ::floorMesh( 2.0f ), hull = ::boxHull( 0.25f );
		limen::Object floorObject, hullObject;
		limen::physics::initialize( ::placed( world, floorObject, 0.0f, { 3, 1, 3 } ), floor, false );
		auto& body = limen::physics::initialize( ::placed( world, hullObject, 3.0f, ::twice, { 3.0f, 1.5f, 0.2f } ), hull, true );
		::run( world, 3.0f );
		height = body.transform->position.y;
		limen::physics::destroy( hullObject );
		limen::physics::destroy( floorObject );
	}
	limen::physics::settings = saved;
	EXPECT_NEAR( height, 0.5f, 0.03f );
})

// a box, a box that does not turn, a ball and a capsule scaled three times over are touched at their scaled surface, 1.5 out:
// by a ball a tenth into them, by a ray, and in what GJK takes of them
TEST(Scale_AScaledShapeIsTouchedAtItsScaledSurface, {
	limen::physics::World world;
	limen::Object objects[5];
	auto& obb = ::make( world, objects[0], ::cube( 0.5f ), 0.0f, ::thrice );
	auto& aabb = ::make( world, objects[1], ::box( 0.5f ), 0.0f, ::thrice );
	auto& ball = ::make( world, objects[2], pod::Sphere{ 0.5f }, 0.0f, ::thrice );
	auto& capsule = ::make( world, objects[3], pod::Capsule{ 0.5f, { 0, 0.5f, 0 } }, 0.0f, ::thrice ); // 1.5 wide, its axis 1.5 up and down
	auto& probe = ::make( world, objects[4], pod::Sphere{ 0.25f }, 1.0f, ::once, { 1.65f, 0, 0 } );
	const auto touches = [&]( bool hit, const pod::Manifold& manifold ) {
		EXPECT_TRUE( hit && !manifold.points.empty() );
		if ( hit && !manifold.points.empty() ) EXPECT_NEAR( manifold.points[0].penetration, 0.1f, 1.0e-3f );
	};
	{ pod::Manifold m; touches( impl::obbSphere( obb, probe, m ), m ); }
	{ pod::Manifold m; touches( impl::sphereAabb( probe, aabb, m ), m ); }
	{ pod::Manifold m; touches( impl::sphereSphere( ball, probe, m ), m ); }
	{ pod::Manifold m; touches( impl::capsuleSphere( capsule, probe, m ), m ); }

	const pod::Ray ray = { { 5, 0, 0 }, { -1, 0, 0 } };
	const auto distance = [&]( bool (*cast)( const pod::Ray&, const pod::PhysicsBody&, pod::RayQuery& ), const pod::PhysicsBody& body ) {
		pod::RayQuery query;
		cast( ray, body, query );
		return query.hit ? query.contact.penetration : -1.0f;
	};
	EXPECT_NEAR( distance( impl::rayObb, obb ), 3.5f, 1.0e-3f );
	EXPECT_NEAR( distance( impl::rayAabb, aabb ), 3.5f, 1.0e-3f );
	EXPECT_NEAR( distance( impl::raySphere, ball ), 3.5f, 1.0e-3f );
	EXPECT_NEAR( distance( impl::rayCapsule, capsule ), 3.5f, 1.0e-3f );

	EXPECT_NEAR( impl::support( obb, { 1, 0, 0 } ).x, 1.5f, 1.0e-4f );
	EXPECT_NEAR( impl::support( ball, { 1, 0, 0 } ).x, 1.5f, 1.0e-4f );
	EXPECT_NEAR( impl::support( capsule, { 0, 1, 0 } ).y, 3.0f, 1.0e-4f );
	for ( auto& object : objects ) limen::physics::destroy( object );
})

// a shape scaled twice over turns, fills and floats as the same shape twice its size
TEST(Scale_AScaledShapesInertiaVolumeAndBuoyancyAreItsScaledSizes, {
	{
		limen::physics::World world;
		limen::Object objects[8];
		const auto same = [&]( const pod::PhysicsBody& scaled, const pod::PhysicsBody& big ) {
			for ( int axis = 0; axis < 3; ++axis ) EXPECT_NEAR( scaled.inverseInertiaTensor[axis], big.inverseInertiaTensor[axis], big.inverseInertiaTensor[axis] * 1.0e-4f );
			EXPECT_NEAR( limen::physics::volume( scaled ), limen::physics::volume( big ), limen::physics::volume( big ) * 1.0e-4f );
		};
		same( ::make( world, objects[0], ::cube( 0.5f ), 10.0f, ::twice ), ::make( world, objects[1], ::cube( 1.0f ), 10.0f, ::once ) );
		same( ::make( world, objects[2], ::box( 0.5f ), 10.0f, ::twice ), ::make( world, objects[3], ::box( 1.0f ), 10.0f, ::once ) );
		same( ::make( world, objects[4], pod::Sphere{ 0.5f }, 10.0f, ::twice ), ::make( world, objects[5], pod::Sphere{ 1.0f }, 10.0f, ::once ) );
		auto& capsule = ::make( world, objects[6], pod::Capsule{ 0.25f, { 0, 0.5f, 0 } }, 10.0f, ::twice );
		same( capsule, ::make( world, objects[7], pod::Capsule{ 0.5f, { 0, 1.0f, 0 } }, 10.0f, ::once ) );
		// its cylinder as long as twice its axis, with a ball's worth of ends: radius 0.5, 2 long
		EXPECT_NEAR( limen::physics::volume( capsule ), float( M_PI ) * 0.25f * 2.0f + 4.0f / 3.0f * float( M_PI ) * 0.125f, 1.0e-4f );
		for ( auto& object : objects ) limen::physics::destroy( object );
	}
	// a 1 m box of 500 kg, half the water's density, a box of 0.5 scaled twice: half under
	auto saved = limen::physics::settings;
	float y = 0.0f, submerged = 0.0f;
	{
		limen::physics::World world;
		limen::Object floorObject, boxObject;
		::make( world, floorObject, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } }, 0.0f, ::once, { 0, -5.5f, 0 } );
		pod::Medium water;
		water.kind = pod::Medium::WATER; water.min = { -10, -5, -10 }; water.max = { 10, 3, 10 }; water.surface = 0.0f;
		limen::physics::addMedium( world, water );
		auto& body = ::make( world, boxObject, ::cube( 0.25f ), 500.0f, ::twice, { 0, 2.0f, 0 } );
		body.linearDamping = 0.0f;
		::run( world, 12.0f );
		y = body.transform->position.y;
		submerged = body.water.submerged;
		limen::physics::destroy( boxObject );
		limen::physics::destroy( floorObject );
	}
	limen::physics::settings = saved;
	EXPECT_NEAR( y, 0.0f, 0.12f );
	EXPECT_NEAR( submerged, 0.5f, 0.12f );
})

// a box scaled (2, 1, 0.5) is scaled along its own axes and then turned: a quarter about y it is 0.5 across x, 1 high and 2 deep; an eighth,
// a ball 1.2 out along its own x touches it and one along its own z does not; scaled (3, 1, 1) and turned a quarter about z it stands 3 high
TEST(Scale_ANonUniformlyScaledTurnedBoxIsScaledAlongItsOwnAxes, {
	limen::physics::World world;
	limen::Object objects[5];
	const pod::Vector3f y = { 0, 1, 0 };
	auto& quarter = ::make( world, objects[0], ::cube( 0.5f ), 0.0f, { 2, 1, 0.5f }, {}, limen::quaternion::axisAngle( y, float( M_PI ) * 0.5f ) );
	EXPECT_NEAR( quarter.bounds.max.x, 0.25f, 1.0e-4f );
	EXPECT_NEAR( quarter.bounds.max.y, 0.5f, 1.0e-4f );
	EXPECT_NEAR( quarter.bounds.max.z, 1.0f, 1.0e-4f );

	const auto turn = limen::quaternion::axisAngle( y, float( M_PI ) * 0.25f );
	auto& eighth = ::make( world, objects[1], ::cube( 0.5f ), 0.0f, { 2, 1, 0.5f }, {}, turn );
	auto& along = ::make( world, objects[2], pod::Sphere{ 0.3f }, 1.0f, ::once, limen::quaternion::rotate( turn, pod::Vector3f{ 1.2f, 0, 0 } ) );
	auto& across = ::make( world, objects[3], pod::Sphere{ 0.3f }, 1.0f, ::once, limen::quaternion::rotate( turn, pod::Vector3f{ 0, 0, 1.2f } ) );
	{
		pod::Manifold m;
		EXPECT_TRUE( impl::obbSphere( eighth, along, m ) );
		if ( !m.points.empty() ) EXPECT_NEAR( m.points[0].penetration, 0.1f, 1.0e-3f );
	}
	{ pod::Manifold m; EXPECT_FALSE( impl::obbSphere( eighth, across, m ) ); }
	{
		pod::Manifold m;
		EXPECT_TRUE( impl::obbObb( eighth, quarter, m ) );
	}
	for ( auto& object : objects ) limen::physics::destroy( object );

	EXPECT_NEAR( ::rests( ::cube( 0.5f ), { 3, 1, 1 }, limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, float( M_PI ) * 0.5f ) ), 1.5f, 0.03f );
})

// a sphere's or capsule's radius takes the largest scale (a capsule along y scaled (1, 3, 1) is three times as long and as wide), and a mirrored
// box or ball is as big as the unmirrored one
TEST(Scale_ARadiusTakesTheLargestScaleAndAMirrorIsAsBig, {
	limen::physics::World world;
	limen::Object objects[3];
	auto& capsule = ::make( world, objects[0], pod::Capsule{ 0.25f, { 0, 0.5f, 0 } }, 0.0f, { 1, 3, 1 } );
	EXPECT_NEAR( capsule.bounds.max.y, 2.25f, 1.0e-4f );
	EXPECT_NEAR( capsule.bounds.max.x, 0.75f, 1.0e-4f );
	auto& mirrored = ::make( world, objects[1], ::cube( 0.5f ), 0.0f, { -2, 1, 1 } );
	EXPECT_NEAR( mirrored.bounds.min.x, -1.0f, 1.0e-4f );
	EXPECT_NEAR( mirrored.bounds.max.x, 1.0f, 1.0e-4f );
	auto& ball = ::make( world, objects[2], pod::Sphere{ 0.5f }, 0.0f, { -2, 1, 1 } );
	EXPECT_NEAR( ball.bounds.max.y, 1.0f, 1.0e-4f );
	EXPECT_NEAR( ball.bounds.min.x, -1.0f, 1.0e-4f );
	for ( auto& object : objects ) limen::physics::destroy( object );
})

// an entity scaled at runtime, as the editor does, has its body follow without being made again: a box at rest scaled twice over rests twice as
// high and turns as the bigger box; the floor under it scaled to twice its thickness lifts it
TEST(Scale_AScaleSetAtRuntimeIsFollowed, {
	auto saved = limen::physics::settings;
	{
		limen::physics::World world;
		limen::Object floorObject, boxObject;
		::make( world, floorObject, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } }, 0.0f, ::once, { 0, -0.5f, 0 } );
		auto& body = ::make( world, boxObject, ::cube( 0.25f ), 2.0f, ::once, { 0, 1.0f, 0 } );
		auto& transform = boxObject.getComponent<pod::Transform<>>();
		const auto tick = [&]( float seconds ) { for ( int i = 0; i < int( seconds * 60.0f ); ++i ) limen::physics::tick( world, 1.0f / 60.0f ); };
		tick( 2.0f );
		EXPECT_NEAR( transform.position.y, 0.25f, 0.03f );
		const auto inertia = body.inverseInertiaTensor;

		transform.scale = ::twice;
		tick( 2.0f );
		EXPECT_NEAR( transform.position.y, 0.5f, 0.03f );
		for ( int axis = 0; axis < 3; ++axis ) EXPECT_NEAR( body.inverseInertiaTensor[axis] * 4.0f, inertia[axis], inertia[axis] * 1.0e-4f );

		floorObject.getComponent<pod::Transform<>>().scale = { 1, 2, 1 }; // its top from 0 to 0.5
		tick( 2.0f );
		EXPECT_NEAR( transform.position.y, 1.0f, 0.03f );
		limen::physics::destroy( boxObject );
		limen::physics::destroy( floorObject );
	}
	limen::physics::settings = saved;
})
