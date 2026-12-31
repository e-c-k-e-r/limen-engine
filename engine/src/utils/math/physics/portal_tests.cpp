// portals (pod::Portal): what falls into one on a floor comes out of its partner on a wall, what does not fit stays, rays stop at them or go
// through, `test Portal`
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/engine/object/object.h>
#include <limen/utils/tests/tests.h>
#include <functional>

namespace {
	constexpr float HALF_TURN = 3.14159265f;

	// a floor at y = 0 of n x n squares over [-half, half]^2, as a map's world is a mesh
	limen::Mesh floorMesh( int n, float half ) {
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		limen::stl::vector<pod::Vertex_3F2F> vertices;
		for ( int z = 0; z <= n; ++z ) for ( int x = 0; x <= n; ++x ) vertices.emplace_back( pod::Vertex_3F2F{ pod::Vector3f{ -half + 2.0f * half * x / n, 0.0f, -half + 2.0f * half * z / n }, pod::Vector2f{} } );
		limen::stl::vector<uint16_t> indices;
		for ( int z = 0; z < n; ++z ) for ( int x = 0; x < n; ++x ) {
			uint16_t a = z * ( n + 1 ) + x, b = a + 1, c = a + ( n + 1 ), d = c + 1;
			indices.insert( indices.end(), { a, b, c } );
			indices.insert( indices.end(), { b, d, c } );
		}
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>( indices );
		mesh.updateDescriptor();
		return mesh;
	}

	// a room whose floor (a mesh, at y = 0 about the origin) has a portal in it; its partner is on a wall facing -x at x = 30, 2 m up, with a
	// floor in front of it (x 20 to 30)
	// a box's hull (8 points, 12 faces wound outwards), as a model's solid is
	limen::Mesh boxHull( const pod::Vector3f& h ) {
		limen::Mesh mesh;
		mesh.bind<pod::Vertex_3F2F, uint16_t>();
		limen::stl::vector<pod::Vertex_3F2F> vertices;
		for ( int i = 0; i < 8; ++i ) vertices.emplace_back( pod::Vertex_3F2F{ pod::Vector3f{ ( i & 1 ) ? h.x : -h.x, ( i & 2 ) ? h.y : -h.y, ( i & 4 ) ? h.z : -h.z }, pod::Vector2f{} } );
		mesh.insertVertices<pod::Vertex_3F2F>( vertices );
		mesh.insertIndices<uint16_t>({ 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3 });
		mesh.updateDescriptor();
		return mesh;
	}
	// where a body is: its entity's transform and its simulation's (a sync adopts the entity's)
	void place( limen::Object& object, pod::PhysicsBody& body, const pod::Vector3f& at ) {
		object.getComponent<pod::Transform<>>().position = at;
		body.transform->position = at;
		limen::physics::update( body );
	}
	struct Rooms {
		limen::physics::World world;
		limen::Mesh floor = floorMesh( 4, 5.0f );
		limen::Object floorObject, wallObject, landingObject;
		uint32_t down = 0, out = 0;
		Rooms( bool linked = true, bool box = false ) {
			world.gravity = { 0, -9.81f, 0 };
			auto& ground = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			if ( box ) {
				limen::physics::initialize( ground, pod::OBB{ .center = {}, .extent = { 5.0f, 0.1f, 5.0f } } );
				place( floorObject, ground, { 0.0f, -0.1f, 0.0f } );
			} else limen::physics::initialize( ground, floor, false );
			auto& wall = limen::physics::create( world, wallObject, 0.0f, pod::Vector3f{} );
			limen::physics::initialize( wall, pod::OBB{ .center = {}, .extent = { 0.5f, 5.0f, 5.0f } } );
			place( wallObject, wall, { 30.5f, 2.0f, 0.0f } );
			auto& landing = limen::physics::create( world, landingObject, 0.0f, pod::Vector3f{} );
			limen::physics::initialize( landing, pod::OBB{ .center = {}, .extent = { 5.0f, 0.5f, 5.0f } } );
			place( landingObject, landing, { 25.0f, -0.5f, 0.0f } );

			pod::Portal a, b;
			a.position = {};
			a.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, -HALF_TURN * 0.5f ); // (+z up)
			b.position = { 30.0f, 2.0f, 0.0f };
			b.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -HALF_TURN * 0.5f ); // (+z towards -x)
			down = limen::physics::addPortal( world, a );
			out = limen::physics::addPortal( world, b );
			if ( linked ) {
				a.id = down; a.partner = out; limen::physics::setPortal( world, a );
				b.id = out; b.partner = down; limen::physics::setPortal( world, b );
			}
		}
		~Rooms() {
			limen::physics::destroy( floorObject );
			limen::physics::destroy( wallObject );
			limen::physics::destroy( landingObject );
		}
		void run( float seconds, const std::function<void()>& each = {} ) {
			const float dt = limen::physics::settings.timestep;
			for ( int i = 0; i < int( seconds / dt ); ++i ) {
				limen::physics::substep( world, dt, limen::physics::settings.substeps );
				if ( each ) each();
			}
		}
	};
}

// what passing does: the opening's middle to the other's, into one is out of the other
TEST(Portal_PassingTurnsIntoOneOutOfTheOther, {
	Rooms rooms;
	pod::Portal a, b;
	EXPECT_TRUE( limen::physics::getPortal( rooms.world, rooms.down, a ) && limen::physics::getPortal( rooms.world, rooms.out, b ) );
	const auto t = limen::physics::through( a, b );
	const auto middle = t.position + limen::quaternion::rotate( t.orientation, a.position );
	EXPECT_NEAR( limen::vector::norm( middle - b.position ), 0.0f, 1e-4f );
	const auto way = limen::quaternion::rotate( t.orientation, pod::Vector3f{ 0, -1, 0 } ); // (down into the floor's)
	EXPECT_NEAR( way.x, -1.0f, 1e-4f ); // (out of the wall's, along -x)
})

// a box dropped into the floor's portal comes out of the wall's, flying along -x, and lands on the floor in front of it
TEST(Portal_ABoxFallsInOneAndComesOutOfItsPartner, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms;
		limen::Object boxObject;
		auto& box = limen::physics::create( rooms.world, boxObject, 5.0f, pod::Vector3f{} );
		limen::physics::initialize( box, pod::OBB{ .center = {}, .extent = { 0.2f, 0.2f, 0.2f } } );
		box.transform->position = { 0.1f, 1.0f, 0.2f };
		float fastest = 0.0f;
		uint32_t passes = 0;
		pod::Vector3f out = {};
		rooms.run( 3.0f, [&]{
			if ( box.portalPasses > passes ) { passes = box.portalPasses; fastest = -box.velocity.x; out = box.transform->position; }
		} );
		EXPECT_NEAR( out.x, 29.8f, 0.3f ); // (out of the wall's, 2 m up)
		EXPECT_NEAR( out.y, 2.0f, 0.3f );
		EXPECT_EQ( box.portalPasses, 1u );
		EXPECT_TRUE( fastest > 3.0f ); // (a metre's fall, turned)
		EXPECT_TRUE( box.transform->position.x > 20.0f && box.transform->position.x < 29.7f );
		EXPECT_NEAR( box.transform->position.y, 0.2f, 0.05f );
		limen::physics::destroy( boxObject );
	}
	limen::physics::settings = saved;
})

// one wider than the opening rests on its edges, as on the floor
TEST(Portal_ABoxThatDoesNotFitStays, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms;
		limen::Object boxObject;
		auto& box = limen::physics::create( rooms.world, boxObject, 5.0f, pod::Vector3f{} );
		limen::physics::initialize( box, pod::OBB{ .center = {}, .extent = { 1.0f, 0.2f, 0.2f } } );
		box.transform->position = { 0.0f, 0.6f, 0.0f };
		rooms.run( 2.0f );
		EXPECT_EQ( box.portalPasses, 0u );
		EXPECT_NEAR( box.transform->position.y, 0.2f, 0.05f );
		limen::physics::destroy( boxObject );
	}
	limen::physics::settings = saved;
})

// with no partner a portal is the floor it is on
TEST(Portal_OneThatLeadsNowhereIsWhatItIsOn, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms( false );
		limen::Object boxObject;
		auto& box = limen::physics::create( rooms.world, boxObject, 5.0f, pod::Vector3f{} );
		limen::physics::initialize( box, pod::OBB{ .center = {}, .extent = { 0.2f, 0.2f, 0.2f } } );
		box.transform->position = { 0.0f, 1.0f, 0.0f };
		rooms.run( 2.0f );
		EXPECT_EQ( box.portalPasses, 0u );
		EXPECT_NEAR( box.transform->position.y, 0.2f, 0.05f );
		limen::physics::destroy( boxObject );
	}
	limen::physics::settings = saved;
})

// what does not tilt (a character) comes out upright, the rest of the turn kept for its eye
TEST(Portal_ACharacterComesOutUpright, {
	auto saved = limen::physics::settings;
	for ( bool box : { false, true } ) { // (a map's floor is a mesh, a box's a box)
		Rooms rooms( true, box );
		limen::Object bodyObject;
		auto& body = limen::physics::create( rooms.world, bodyObject, 80.0f, pod::Vector3f{} );
		limen::physics::initialize( body, pod::Capsule{ .radius = 0.3f, .up = { 0, 0.5f, 0 } } );
		if ( box ) body.inverseInertiaTensor = {}; else body.angularFactor = {}; // (both ways a body does not turn: the player has no inertia)
		body.collider.category = pod::Collider::CATEGORY_PLAYER;
		body.transform->position = { 0.0f, 1.5f, 0.0f };
		rooms.run( 3.0f );
		EXPECT_EQ( body.portalPasses, 1u );
		const auto up = limen::quaternion::rotate( body.transform->orientation, pod::Vector3f{ 0, 1, 0 } );
		EXPECT_NEAR( up.y, 1.0f, 1e-3f );
		// its eye looked along -z of its front, down: now along -x, level (a quarter turn about its right)
		const auto ahead = limen::quaternion::rotate( limen::quaternion::multiply( body.transform->orientation, body.portalTurn ), pod::Vector3f{ 0, -1, 0 } );
		EXPECT_NEAR( ahead.x, -1.0f, 1e-3f );
		EXPECT_TRUE( body.transform->position.x > 20.0f && body.transform->position.x < 29.7f );
		limen::physics::destroy( bodyObject );
	}
	limen::physics::settings = saved;
})

// out of a portal on a 45 degree panel (Test Chamber 13's) a character that fell in slowly rises at least as out of a floor (Source's 0.7071
// takes the panel's normal, 0.70710677)
TEST(Portal_ACharacterOutOfAPanelsRisesAsOutOfAFloor, {
	auto saved = limen::physics::settings;
	Rooms rooms;
	pod::Portal b;
	limen::physics::getPortal( rooms.world, rooms.out, b );
	// (its +z out and up the panel, towards -x: a quarter turn about y, then an eighth about the panel's right)
	b.orientation = limen::quaternion::multiply( limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, -HALF_TURN * 0.25f ), limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -HALF_TURN * 0.5f ) );
	limen::physics::setPortal( rooms.world, b );
	const auto out = limen::quaternion::rotate( b.orientation, pod::Vector3f{ 0, 0, 1 } );
	EXPECT_NEAR( out.y, 0.7071f, 1e-3f );
	limen::Object bodyObject;
	auto& body = limen::physics::create( rooms.world, bodyObject, 80.0f, pod::Vector3f{} );
	limen::physics::initialize( body, pod::Capsule{ .radius = 0.3f, .up = { 0, 0.5f, 0 } } );
	body.angularFactor = {};
	body.collider.category = pod::Collider::CATEGORY_PLAYER;
	body.transform->position = { 0.0f, 0.85f, 0.0f };
	float rose = -1.0f;
	rooms.run( 1.0f, [&]{ if ( body.portalPasses == 1 && rose < 0.0f ) rose = body.velocity.y; } );
	EXPECT_EQ( body.portalPasses, 1u );
	EXPECT_TRUE( rose >= 7.0f ); // (its 7.62 m/s, less the rest of that step's fall)
	limen::physics::destroy( bodyObject );
	limen::physics::settings = saved;
})

// what walks into an opening slowly goes through: the wall its partner is on, brought back to the opening's plane, has the opening's hole in it
TEST(Portal_ACharacterWalkingInGoesThrough, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms;
		// (the partner's wall a mesh too, its face where the partner is, as a map's world is)
		limen::Object meshWallObject, bodyObject;
		const auto wallMesh = floorMesh( 4, 5.0f );
		auto& meshWall = limen::physics::create( rooms.world, meshWallObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( meshWall, wallMesh, false );
		meshWallObject.getComponent<pod::Transform<>>().orientation = meshWall.transform->orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, HALF_TURN * 0.5f ); // (its up towards -x)
		place( meshWallObject, meshWall, { 30.0f, 2.0f, 0.0f } );
		limen::physics::refresh( rooms.world );
		auto& body = limen::physics::create( rooms.world, bodyObject, 80.0f, pod::Vector3f{} );
		limen::physics::initialize( body, pod::Capsule{ .radius = 0.3f, .up = { 0, 0.5f, 0 } } );
		body.angularFactor = {};
		body.collider.category = pod::Collider::CATEGORY_PLAYER;
		body.transform->position = { 0.0f, 0.85f, 0.0f };
		// (as a walk drives it: a metre a second into the opening, set each step)
		rooms.run( 3.0f, [&]{ if ( !body.portalPasses ) body.velocity = { 0.0f, -1.0f, 0.0f }; } );
		EXPECT_EQ( body.portalPasses, 1u );
		EXPECT_TRUE( body.transform->position.x > 20.0f && body.transform->position.x < 29.7f );
		limen::physics::destroy( bodyObject );
		limen::physics::destroy( meshWallObject );
	}
	limen::physics::settings = saved;
})

// a character walking into a wall portal whose bottom is a hair over the floor (Portal's fixed ones: 2 units), on the hair as a walk's step puts
// it, its partner on a wall that is a mesh with an edge across its opening (a strip of it under 30 cm), goes through, in the middle and off it
// (the partner's wall brought back lies in the opening's plane: the hole, whichever part of it a round end meets)
TEST(Portal_ACharacterWalksIntoAWallPortalWhosePartnersWallHasAnEdgeAcrossIt, {
	auto saved = limen::physics::settings;
	for ( float across : { 0.0f, 0.2f, -0.3f } ) {
		limen::physics::World world;
		world.gravity = { 0, -9.81f, 0 };
		limen::Object floorObject, wallObject, landingObject, partnerWallObject, bodyObject;
		// the near room: its floor (top at y = 0, x 0 to 10) and the wall it is on (its face at x = 0)
		auto& floor = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 5.0f, 0.5f, 5.0f } } );
		place( floorObject, floor, { 5.0f, -0.5f, 0.0f } );
		auto& wall = limen::physics::create( world, wallObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( wall, pod::OBB{ .center = {}, .extent = { 0.5f, 5.0f, 5.0f } } );
		place( wallObject, wall, { -0.5f, 5.0f, 0.0f } );
		// the far room: its floor (x 20 to 30) and its wall at x = 30, a strip 30 cm high under the rest
		auto& landing = limen::physics::create( world, landingObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( landing, pod::OBB{ .center = {}, .extent = { 5.0f, 0.5f, 5.0f } } );
		place( landingObject, landing, { 25.0f, -0.5f, 0.0f } );
		limen::Mesh partnerWall;
		partnerWall.bind<pod::Vertex_3F2F, uint16_t>();
		limen::stl::vector<pod::Vertex_3F2F> vertices;
		for ( const float y : { 0.0f, 0.3f, 5.0f } ) for ( const float z : { -5.0f, 5.0f } ) vertices.emplace_back( pod::Vertex_3F2F{ pod::Vector3f{ 30.0f, y, z }, pod::Vector2f{} } );
		partnerWall.insertVertices<pod::Vertex_3F2F>( vertices );
		partnerWall.insertIndices<uint16_t>( { 0, 1, 2, 1, 3, 2, 2, 3, 4, 3, 5, 4 } ); // (facing -x)
		partnerWall.updateDescriptor();
		auto& partnerWallBody = limen::physics::create( world, partnerWallObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( partnerWallBody, partnerWall, false );
		limen::physics::refresh( world );
		// the portals, their middles 1.42 m up (their bottoms 5 cm over the floor)
		pod::Portal a, b;
		a.position = { 0.0f, 1.4224f, 0.0f };
		a.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, HALF_TURN * 0.5f ); // (+z towards +x)
		b.position = { 30.0f, 1.4224f - 0.025f, 0.0f }; // (its floor 2.5 cm under the near one's, brought back)
		b.orientation = limen::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, -HALF_TURN * 0.5f ); // (+z towards -x)
		a.id = limen::physics::addPortal( world, a );
		b.id = limen::physics::addPortal( world, b );
		a.partner = b.id; limen::physics::setPortal( world, a );
		b.partner = a.id; limen::physics::setPortal( world, b );
		// a player's capsule (0.39 round, 1.83 tall) 2 m out, driven at 4 m/s into it, on the hair as a walk's step puts it
		auto& body = limen::physics::create( world, bodyObject, 80.0f, pod::Vector3f{} );
		limen::physics::initialize( body, pod::Capsule{ .radius = 0.39f, .up = { 0, 0.525f, 0 } } );
		body.angularFactor = {};
		body.collider.category = pod::Collider::CATEGORY_PLAYER;
		body.transform->position = { 2.0f, 0.915f + 0.05f, across };
		const float dt = limen::physics::settings.timestep;
		for ( int i = 0; i < int( 2.0f / dt ) && !body.portalPasses; ++i ) {
			body.velocity.x = -4.0f; body.velocity.z = 0.0f;
			if ( body.transform->position.y < 0.915f + 0.05f ) { body.transform->position.y = 0.915f + 0.05f; body.velocity.y = std::max( body.velocity.y, 0.0f ); }
			limen::physics::substep( world, dt, limen::physics::settings.substeps );
		}
		EXPECT_EQ( body.portalPasses, 1u );
		for ( auto* object : { &bodyObject, &partnerWallObject, &landingObject, &wallObject, &floorObject } ) limen::physics::destroy( *object );
	}
	limen::physics::settings = saved;
})

// a ray into the opening meets nothing; one that goes through meets what is past the partner, its whole way long
TEST(Portal_RaysStopAtAnOpeningOrGoThrough, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms;
		limen::Object targetObject;
		auto& target = limen::physics::create( rooms.world, targetObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( target, pod::OBB{ .center = {}, .extent = { 0.5f, 3.0f, 3.0f } } );
		place( targetObject, target, { 24.5f, 2.0f, 0.0f } );
		limen::physics::refresh( rooms.world );
		rooms.run( 1.0f / 60.0f );
		const pod::Ray down = { .origin = { 0.0f, 5.0f, 0.0f }, .direction = { 0, -1, 0 } };
		EXPECT_FALSE( limen::physics::rayCast( down, rooms.world, 100.0f ).hit );
		pod::Ray last;
		const auto hit = limen::physics::rayCastThrough( down, rooms.world, NULL, 100.0f, pod::Collider::MASK_PHYSICAL, &last );
		EXPECT_TRUE( hit.hit );
		EXPECT_NEAR( hit.contact.point.x, 25.0f, 0.01f );
		EXPECT_NEAR( hit.contact.penetration, 10.0f, 0.01f ); // (5 down, 5 along)
		EXPECT_NEAR( last.direction.x, -1.0f, 1e-4f );
		// beside it, the floor
		const pod::Ray beside = { .origin = { 3.0f, 5.0f, 0.0f }, .direction = { 0, -1, 0 } };
		EXPECT_NEAR( limen::physics::rayCast( beside, rooms.world, 100.0f ).contact.penetration, 5.0f, 0.01f );
		limen::physics::destroy( targetObject );
	}
	limen::physics::settings = saved;
})

// a body's rays from behind the opening it is in meet what its contacts meet: the lining at the opening's edge, and what is past the partner brought
// back (a step up into a raised opening, or out of it onto a higher floor); another's rays there meet neither (`test Portal_ABodysRays`)
TEST(Portal_ABodysRaysFromBehindItsOpeningMeetItsLiningAndWhatIsPastItsPartner, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms;
		limen::Object targetObject, bodyObject;
		auto& target = limen::physics::create( rooms.world, targetObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( target, pod::OBB{ .center = {}, .extent = { 0.5f, 3.0f, 3.0f } } );
		place( targetObject, target, { 24.5f, 2.0f, 0.0f } );
		auto& body = limen::physics::create( rooms.world, bodyObject, 80.0f, pod::Vector3f{} );
		limen::physics::initialize( body, pod::Capsule{ .radius = 0.3f, .up = { 0, 0.5f, 0 } } );
		place( bodyObject, body, { 0.0f, 3.0f, 0.0f } );
		limen::physics::refresh( rooms.world );
		rooms.run( 1.0f / 60.0f );
		body.portal = rooms.down; // (as the step leaves one reaching its plane)
		// sideways, a hand below the floor: the lining, at the opening's edge (Portal 1's half width)
		const pod::Ray across = { .origin = { 0.0f, -0.5f, 0.0f }, .direction = { 1, 0, 0 } };
		const auto lined = limen::physics::rayCast( across, body, 10.0f );
		EXPECT_TRUE( lined.hit );
		EXPECT_NEAR( lined.contact.penetration, 0.8128f, 0.01f );
		// down, from behind it: out of the partner, the target 4.8 m past it, met where it would be on this side
		const pod::Ray down = { .origin = { 0.0f, -0.2f, 0.0f }, .direction = { 0, -1, 0 } };
		const auto past = limen::physics::rayCast( down, body, 10.0f );
		EXPECT_TRUE( past.hit );
		EXPECT_NEAR( past.contact.penetration, 4.8f, 0.01f );
		EXPECT_NEAR( past.contact.point.y, -5.0f, 0.01f );
		EXPECT_NEAR( past.contact.normal.y, 1.0f, 1.0e-3f ); // (the target's face, turned back: towards the ray)
		// not from the body: neither
		EXPECT_FALSE( limen::physics::rayCast( across, rooms.world, 10.0f ).hit );
		EXPECT_FALSE( limen::physics::rayCast( down, rooms.world, 10.0f ).hit );
		limen::physics::destroy( bodyObject );
		limen::physics::destroy( targetObject );
	}
	limen::physics::settings = saved;
})

// what lands on the opening's edge (its middle beside it) rests there on the lining as on the floor, not thrown off it: a box and a hull, flying in
TEST(Portal_WhatLandsOnItsEdgeRestsThere, {
	auto saved = limen::physics::settings;
	limen::Mesh hull = boxHull( { 0.3f, 0.3f, 0.3f } );
	for ( bool hulled : { false, true } ) for ( bool box : { false, true } ) {
		Rooms rooms( true, box );
		limen::Object bodyObject;
		auto& body = limen::physics::create( rooms.world, bodyObject, 20.0f, pod::Vector3f{} );
		if ( hulled ) limen::physics::initialize( body, hull, true );
		else limen::physics::initialize( body, pod::OBB{ .center = {}, .extent = { 0.3f, 0.3f, 0.3f } } );
		body.transform->position = { -3.9f, 2.0f, 0.0f }; // (it comes down at x -0.95, its edge over the opening)
		body.velocity = { 5.0f, 0.0f, 0.0f };
		body.linearDamping = 0.0f;
		float rising = 0.0f;
		bool landed = false;
		rooms.run( 1.2f, [&]{ landed |= body.transform->position.y < 0.5f; if ( landed && !body.portalPasses ) rising = std::max( rising, body.velocity.y ); } );
		// (it flies on over the opening, or falls in: either way not thrown up)
		EXPECT_TRUE( rising < 2.0f );
		limen::physics::destroy( bodyObject );
	}
	limen::physics::settings = saved;
})

// what is just past the partner stops what comes out of it: a box dropped into the floor's portal with a wall a decimetre in front of the other is held by
// that wall (Source's linked physics), not let through into it
TEST(Portal_WhatIsPastThePartnerStopsWhatComesOut, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms;
		limen::Object wallObject, boxObject;
		auto& wall = limen::physics::create( rooms.world, wallObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( wall, pod::OBB{ .center = {}, .extent = { 0.5f, 1.5f, 1.5f } } );
		place( wallObject, wall, { 29.4f, 2.0f, 0.0f } ); // (its face 0.1 m before the portal's)
		limen::physics::refresh( rooms.world );
		auto& box = limen::physics::create( rooms.world, boxObject, 5.0f, pod::Vector3f{} );
		limen::physics::initialize( box, pod::OBB{ .center = {}, .extent = { 0.2f, 0.2f, 0.2f } } );
		box.transform->position = { 0.0f, 0.5f, 0.0f };
		rooms.run( 2.0f );
		EXPECT_EQ( box.portalPasses, 0u );
		EXPECT_TRUE( box.transform->position.y > 0.05f ); // (in it no deeper than the wall lets it)
		limen::physics::destroy( boxObject );
		limen::physics::destroy( wallObject );
	}
	limen::physics::settings = saved;
})

// a ball that bounces, gravity off, sent straight down onto the floor's portal goes in (its meeting the floor ahead of it, which carving stops, is past
// the plane: a sphere's contact is where it meets the triangle) and out of the wall's: Portal's energy ball
TEST(Portal_ABouncingBallSentDownGoesIn, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms;
		limen::Object ballObject;
		auto& ball = limen::physics::create( rooms.world, ballObject, 1.0f, pod::Vector3f{} );
		limen::physics::initialize( ball, pod::Sphere{ 0.3f } );
		ball.gravity = {};
		ball.material.restitution = 1.0f; ball.material.restitutionCombine = pod::CombineMode::MAX; ball.material.staticFriction = ball.material.dynamicFriction = 0.0f; ball.material.frictionCombine = pod::CombineMode::MIN;
		place( ballObject, ball, { 0.05f, 2.0f, 0.08f } );
		limen::physics::setVelocity( ball, { 0.0f, -5.0f, 0.0f } );
		rooms.run( 1.0f );
		EXPECT_EQ( ball.portalPasses, 1u );
		EXPECT_TRUE( ball.transform->position.x < 29.5f ); // (out of the wall's, along -x)
		limen::physics::destroy( ballObject );
	}
	limen::physics::settings = saved;
})
// one sent off moving from inside something still (a launcher's ball in its barrel's world) goes on out of it, not put asleep in it; and meets it once out
TEST(Portal_OneSentOffInsideSomethingStillGoesOut, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms( false, true );
		limen::Object slabObject, ballObject;
		auto& slab = limen::physics::create( rooms.world, slabObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( slab, pod::OBB{ .center = {}, .extent = { 1.0f, 0.1f, 1.0f } } );
		place( slabObject, slab, { 3.0f, 3.0f, 3.0f } );
		auto& ball = limen::physics::create( rooms.world, ballObject, 1.0f, pod::Vector3f{} );
		limen::physics::initialize( ball, pod::Sphere{ 0.3f } );
		ball.gravity = {};
		ball.material.restitution = 1.0f; ball.material.restitutionCombine = pod::CombineMode::MAX; ball.material.staticFriction = ball.material.dynamicFriction = 0.0f; ball.material.frictionCombine = pod::CombineMode::MIN;
		place( ballObject, ball, { 3.0f, 3.0f, 3.0f } );
		limen::physics::setVelocity( ball, { 0.0f, -4.0f, 0.0f } );
		float lowest = 3.0f, highest = -1.0f;
		bool rose = false;
		rooms.run( 1.5f, [&]{ lowest = std::min( lowest, ball.transform->position.y ); if ( ball.velocity.y > 0.0f ) { rose = true; highest = std::max( highest, ball.transform->position.y ); } } );
		EXPECT_TRUE( lowest < 0.5f ); // (out of the slab, down to the floor)
		EXPECT_TRUE( rose ); // (and back up off it)
		EXPECT_TRUE( highest < 2.7f + 0.05f ); // (where it meets the slab from under it)
		limen::physics::destroy( ballObject );
		limen::physics::destroy( slabObject );
	}
	limen::physics::settings = saved;
})
// a ball dropped onto a seam of a mesh floor (two triangles, one surface) bounces straight back up, not turned by the edge between them
TEST(Portal_ABallOnAFloorsSeamBouncesStraight, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms( false );
		limen::Object ballObject;
		auto& ball = limen::physics::create( rooms.world, ballObject, 1.0f, pod::Vector3f{} );
		limen::physics::initialize( ball, pod::Sphere{ 0.3f } );
		ball.gravity = {};
		ball.material.restitution = 1.0f; ball.material.restitutionCombine = pod::CombineMode::MAX; ball.material.staticFriction = ball.material.dynamicFriction = 0.0f; ball.material.frictionCombine = pod::CombineMode::MIN;
		place( ballObject, ball, { 3.79f, 1.5f, 3.79f } ); // (beside a square's seam, x + z = 7.5, its two triangles', away from its corners and the portal)
		limen::physics::setVelocity( ball, { 0.0f, -5.0f, 0.0f } );
		rooms.run( 0.6f );
		EXPECT_TRUE( ball.velocity.y > 4.0f );
		EXPECT_NEAR( ball.velocity.x, 0.0f, 0.2f );
		EXPECT_NEAR( ball.velocity.z, 0.0f, 0.2f );
		limen::physics::destroy( ballObject );
	}
	limen::physics::settings = saved;
})
// a box asleep on the floor is woken by a portal opening under it, and falls in
TEST(Portal_OneAsleepFallsInAsAnOpeningComesUnderIt, {
	auto saved = limen::physics::settings;
	{
		Rooms rooms( false );
		limen::Object boxObject;
		auto& box = limen::physics::create( rooms.world, boxObject, 5.0f, pod::Vector3f{} );
		limen::physics::initialize( box, pod::OBB{ .center = {}, .extent = { 0.2f, 0.2f, 0.2f } } );
		place( boxObject, box, { 0.1f, 0.2f, 0.2f } );
		rooms.run( 3.0f );
		EXPECT_FALSE( box.activity.awake ); // (at rest on the portal that leads nowhere)
		pod::Portal a, b;
		EXPECT_TRUE( limen::physics::getPortal( rooms.world, rooms.down, a ) && limen::physics::getPortal( rooms.world, rooms.out, b ) );
		a.partner = rooms.out; limen::physics::setPortal( rooms.world, a );
		b.partner = rooms.down; limen::physics::setPortal( rooms.world, b );
		rooms.run( 2.0f );
		EXPECT_EQ( box.portalPasses, 1u );
		limen::physics::destroy( boxObject );
	}
	limen::physics::settings = saved;
})
