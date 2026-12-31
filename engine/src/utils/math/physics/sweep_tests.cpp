// A shape swept through the world: where it first meets something, and the way out of it (run with `test Sweep`)
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/utils/math/physics/narrowphase.h>
#include <limen/utils/math/physics/broadphase/bvh.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>

#include <deque>

namespace {
	struct Bodies {
		limen::physics::World world;
		std::deque<limen::Object> objects;
		std::deque<limen::Mesh> meshes;
		~Bodies() { for ( auto& o : objects ) limen::physics::destroy( o ); }
		template<typename T> pod::PhysicsBody& add( const T& shape, const pod::Vector3f& at, float mass = 0.0f ) {
			auto& object = objects.emplace_back();
			auto& body = limen::physics::create( world, object, mass, pod::Vector3f{} );
			limen::physics::initialize( body, shape );
			body.transform->position = at;
			body.bounds = impl::computeAABB( body );
			return body;
		}
		// a floor of two triangles, `size` each way from its middle at `y`
		pod::PhysicsBody& floor( float size, float y ) {
			auto& mesh = meshes.emplace_back();
			mesh.bind<pod::Vertex_3F2F, uint16_t>();
			mesh.insertVertices<pod::Vertex_3F2F>( {
				{ pod::Vector3f{ -size, 0.0f, size }, {} }, { pod::Vector3f{ -size, 0.0f, -size }, {} }, { pod::Vector3f{ size, 0.0f, -size }, {} },
				{ pod::Vector3f{ size, 0.0f, -size }, {} }, { pod::Vector3f{ size, 0.0f, size }, {} }, { pod::Vector3f{ -size, 0.0f, size }, {} },
			} );
			mesh.insertIndices<uint16_t>( { 0, 2, 1, 3, 5, 4 } );
			mesh.updateDescriptor();
			return add( mesh, pod::Vector3f{ 0, y, 0 } );
		}
		void ready() { for ( auto* b : world.bodies ) b->bounds = impl::computeAABB( *b ); impl::buildBroadphaseBVH( world.dynamicBvh, world.bodies ); }
		pod::PhysicsBody& capsule( const pod::Vector3f& at ) { return add( pod::Capsule{ 0.5f, pod::Vector3f{ 0, 0.5f, 0 } }, at, 1.0f ); } // 2 m tall
	};
}

// down onto a floor: it stops where its foot (a metre under its middle) meets it, the floor's up its normal; along the floor it stands on, nothing
TEST(Sweep_ACapsuleLandsOnAFloorAndSlidesAlongIt, {
	Bodies b;
	b.floor( 5.0f, 0.0f );
	auto& c = b.capsule( { 0, 3, 0 } );
	b.ready();
	const auto down = limen::physics::sweep( c, {}, { 0, -5, 0 }, b.world );
	EXPECT_TRUE( down.hit );
	EXPECT_NEAR( down.contact.penetration, 2.0f, 1.0e-3f );
	EXPECT_NEAR( down.contact.normal.y, 1.0f, 1.0e-3f );
	EXPECT_NEAR( down.contact.point.y, 0.0f, 1.0e-3f );
	// (from where it landed: along, nothing; down, at once; up, nothing)
	const pod::Vector3f landed = { 0, -down.contact.penetration, 0 };
	EXPECT_FALSE( limen::physics::sweep( c, landed, { 3, 0, 0 }, b.world ).hit );
	const auto again = limen::physics::sweep( c, landed, { 0, -1, 0 }, b.world );
	EXPECT_TRUE( again.hit );
	EXPECT_NEAR( again.contact.penetration, 0.0f, 1.0e-3f );
	EXPECT_FALSE( limen::physics::sweep( c, landed, { 0, 1, 0 }, b.world ).hit );
	// a skin kept: short of it by as much
	EXPECT_NEAR( limen::physics::sweep( c, {}, { 0, -5, 0 }, b.world, pod::Collider::MASK_PHYSICAL, 0.01f ).contact.penetration, 1.99f, 1.0e-3f );
})

// into a box and a capsule standing in the way: each where their faces meet; a step's edge met by its round foot: where the curve touches it,
// the normal out of the edge toward its middle
TEST(Sweep_ACapsuleMeetsBoxesCapsulesAndAStepsEdge, {
	{
		Bodies b;
		b.add( pod::OBB{ .center = {}, .extent = { 0.5f, 2.0f, 2.0f } }, { 3, 1, 0 } );
		auto& c = b.capsule( { 0, 1, 0 } );
		b.ready();
		const auto hit = limen::physics::sweep( c, {}, { 5, 0, 0 }, b.world );
		EXPECT_TRUE( hit.hit );
		EXPECT_NEAR( hit.contact.penetration, 2.0f, 1.0e-3f );
		EXPECT_NEAR( hit.contact.normal.x, -1.0f, 1.0e-3f );
		EXPECT_FALSE( limen::physics::sweep( c, {}, { -5, 0, 0 }, b.world ).hit );
		EXPECT_FALSE( limen::physics::sweep( c, {}, { 1.9f, 0, 0 }, b.world ).hit ); // (short of it)
	}
	{
		Bodies b;
		b.capsule( { 3, 1, 0 } );
		auto& c = b.capsule( { 0, 1, 0 } );
		b.ready();
		const auto hit = limen::physics::sweep( c, {}, { 5, 0, 0 }, b.world );
		EXPECT_TRUE( hit.hit );
		EXPECT_NEAR( hit.contact.penetration, 2.0f, 1.0e-3f );
	}
	{
		// a step 0.3 m high, its face at x 2; the foot's sphere (its middle 0.5 up) meets its edge where sqrt( dx^2 + 0.2^2 ) is its radius
		Bodies b;
		b.add( pod::OBB{ .center = {}, .extent = { 1.0f, 0.15f, 2.0f } }, { 3, 0.15f, 0 } );
		auto& c = b.capsule( { 0, 1, 0 } );
		b.ready();
		const auto hit = limen::physics::sweep( c, {}, { 5, 0, 0 }, b.world );
		const float dx = std::sqrt( 0.25f - 0.04f );
		EXPECT_TRUE( hit.hit );
		EXPECT_NEAR( hit.contact.penetration, 2.0f - dx, 2.0e-3f );
		EXPECT_NEAR( hit.contact.normal.x, -dx / 0.5f, 2.0e-3f );
		EXPECT_NEAR( hit.contact.normal.y, 0.2f / 0.5f, 2.0e-3f );
		EXPECT_NEAR( hit.contact.point.y, 0.3f, 2.0e-3f );
		// lifted by the step's height first: over it
		EXPECT_FALSE( limen::physics::sweep( c, { 0, 0.31f, 0 }, { 5, 0, 0 }, b.world ).hit );
	}
})

// only what its mask takes; a body asleep is in the way as one awake
TEST(Sweep_MeetsWhatItsMaskTakesAsleepOrNot, {
	Bodies b;
	auto& wall = b.add( pod::OBB{ .center = {}, .extent = { 0.5f, 2.0f, 2.0f } }, { 3, 1, 0 } );
	auto& c = b.capsule( { 0, 1, 0 } );
	wall.activity.awake = false;
	b.ready();
	impl::refitBVH( b.world.dynamicBvh, b.world.bodies );
	EXPECT_TRUE( limen::physics::sweep( c, {}, { 5, 0, 0 }, b.world ).hit );
	EXPECT_FALSE( limen::physics::sweep( c, {}, { 5, 0, 0 }, b.world, (uint32_t) ~wall.collider.category ).hit );
})

// a hull of pieces (a model's solids: an elevator shaft's floor and wall) met piece by piece: one standing among them, inside the hull of all of
// them, meets the wall it walks to, not let out of the whole as though it were in it
TEST(Sweep_MeetsAHullOfPiecesPieceByPiece, {
	Bodies b;
	const auto box = []( const pod::Vector3f& lo, const pod::Vector3f& hi, limen::stl::vector<pod::Vertex_3F>& vertices, limen::stl::vector<uint32_t>& indices, limen::Mesh& mesh ) {
		pod::DrawCommand draw;
		draw.indexID = (uint32_t) indices.size(); draw.vertexID = (uint32_t) vertices.size(); draw.indices = 36; draw.vertices = 8; draw.instances = 1;
		for ( int i = 0; i < 8; ++i ) vertices.emplace_back( pod::Vertex_3F{ pod::Vector3f{ ( i & 1 ) ? hi.x : lo.x, ( i & 2 ) ? hi.y : lo.y, ( i & 4 ) ? hi.z : lo.z } } );
		indices.insert( indices.end(), { 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3 } );
		mesh.insertIndirect( draw );
	};
	auto& pieces = b.meshes.emplace_back();
	pieces.bindIndirect<pod::DrawCommand>();
	pieces.bind<pod::Vertex_3F, uint32_t>();
	limen::stl::vector<pod::Vertex_3F> vertices;
	limen::stl::vector<uint32_t> indices;
	box( { -2.0f, -0.1f, -2.0f }, { 2.0f, 0.0f, 2.0f }, vertices, indices, pieces ); // (a floor slab under y = 0)
	box( { 1.0f, 0.0f, -2.0f }, { 1.2f, 3.0f, 2.0f }, vertices, indices, pieces ); // (a wall across x = 1 .. 1.2)
	pieces.insertVertices<pod::Vertex_3F>( vertices );
	pieces.insertIndices<uint32_t>( indices );
	pieces.updateDescriptor();
	auto& object = b.objects.emplace_back();
	auto& hull = limen::physics::create( b.world, object, 0.0f, pod::Vector3f{} );
	limen::physics::initialize( hull, pieces, true );
	limen::physics::update( hull );
	auto& c = b.capsule( { 0, 1.0f + 0.01f, 0 } ); // (on the floor: its foot a metre under its middle)
	b.ready();
	const auto hit = limen::physics::sweep( c, {}, { 2, 0, 0 }, b.world );
	EXPECT_TRUE( hit.hit );
	EXPECT_NEAR( hit.contact.penetration, 0.5f, 2.0e-3f ); // (its side, half a metre out, to the wall at 1)
	EXPECT_NEAR( hit.contact.normal.x, -1.0f, 1.0e-3f );
})

// a fast body launched from inside what it spares (a turret's slug, in the turret's ball): it flies on, its way ahead not stopped by that
TEST(Sweep_AFastBodyFliesOutOfWhatItSpares, {
	Bodies b;
	auto& turret = b.add( pod::Sphere{ 0.9f }, pod::Vector3f{ 0, 0, 0 } );
	auto& slug = b.add( pod::Sphere{ 0.3f }, pod::Vector3f{ 0.2f, 0, 0.5f }, 1.0f );
	limen::physics::setGravity( slug, pod::Vector3f{} );
	b.objects.front().setUid();
	slug.spared = b.objects.front().uid();
	EXPECT_TRUE( slug.spared != 0 && turret.object == &b.objects.front() );
	b.ready();
	limen::physics::setVelocity( slug, { 0, 0, 60.0f } );
	limen::physics::step( b.world, 1.0f / 60.0f );
	EXPECT_TRUE( slug.velocity.z > 50.0f );
	EXPECT_TRUE( slug.transform->position.z > 1.0f );
	b.objects.front().unsetUid();
})
