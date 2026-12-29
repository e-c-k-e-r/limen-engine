// the rig stage after animation: ik chains and spring bones; `test GraphRig`
#include <limen/engine/graph/graph.h>
#include <limen/engine/property/property.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/graph/spawn.h>
#include <limen/utils/math/physics/impl.h>
#include <limen/utils/math/physics/common.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/tests/tests.h>

#include "graph_internal.h"

namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;

	struct Limb {
		limen::graph::ImportContext import; // its own store and renderer scene
		limen::Object root; // the instance root, holds the Animator
		limen::Object body; // the skinned node's entity; its drawable's object gets the joints
		// joint names and local positions, applied by lay()
		limen::stl::string names[4] = { "", "shoulder", "elbow", "wrist" };
		Vec places[4] = { {}, { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 } };
		Limb() {
			limen::graph::initialize( limen::graph::storeOf( import ).getComponent<limen::graph::Drawn>() );
			root.getComponent<limen::graph::DrawDefaults>().skinned = true;
			auto& built = limen::graph::ownModel( import );
			built.nodes.resize( 4 );
			// the skin's mesh, where the joints go
			resources().meshes["body"];
			built.nodes[0].skin = 0;
			for ( int32_t i = 1; i < 4; ++i ) built.nodes[i].parent = i - 1;
			built.skins.emplace_back( "skin" );
			lay();
			auto& instance = root.getComponent<limen::graph::Instance>();
			instance.hold.home = &limen::graph::storeOf( import );
			instance.hold.alive = resources().mutex;
			limen::graph::setEntity( root, 0, &body ); body.getComponent<pod::Drawable>().object = limen::renderer::addObject( drawn().scene, graphdetail::meshIdOf( drawn(), resources(), "body" ), 3 );
			auto& skin = resources().skins["skin"];
			skin.joints = { 1, 2, 3 };
			for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( model(), i ) ) );
			limen::animator::build( root );
		}
		~Limb() { limen::graph::destroy( limen::graph::storeOf( import ) ); }
		// describes the joints from `names` and `places`, honouring import.absolute, and points the instance at the model
		void lay() {
			auto& laid = limen::graph::ownModel( import );
			for ( int32_t i = 1; i < 4; ++i ) {
				laid.nodes[i].description = nullptr;
				limen::graph::builderOf( import, i ).name( names[i] ).position( places[i] );
			}
			limen::graph::describe( import );
			root.getComponent<limen::graph::Instance>().model = import.model;
		}
		const limen::graph::Model& model() { return limen::graph::modelOf( root ); }
		limen::graph::Resources& resources() { return limen::graph::ofHolder<limen::graph::Resources>( import ); }
		limen::graph::Drawn& drawn() { return limen::graph::ofHolder<limen::graph::Drawn>( import ); }
		limen::Animator& animator() { return *limen::animator::of( root ); }
		pod::Rig& rig() { return animator().rig; }
		limen::Animator::Rigging& rigging() { return animator().rigging; }
		// a joint's local pose
		pod::Transform<>& pose( int32_t node ) { return limen::animator::pose( &animator(), node ); }
		// re-poses the joints from the nodes after lay(), keeping the rig
		void repose() { for ( auto& joint : animator().joints ) joint.pose = joint.rest = limen::graph::localOf( model(), joint.node ); }
		// a joint's posed position in graph space: the Animator's, else the node's
		Vec place( int32_t node, const Vec& at = {} ) {
			if ( auto* animator = limen::animator::of( root ) ) return limen::matrix::multiply<float>( limen::animator::world( animator, node ), at, 1.0f );
			return limen::matrix::multiply<float>( limen::graph::placeOf( model(), node ), at, 1.0f );
		}
		// a skin point skinned by one joint; the wrist is joint 2
		Vec through( size_t joint, const Vec& point ) {
			limen::renderer::updateScene( drawn().scene );
			const auto joints = limen::renderer::sceneArrays( drawn().scene ).joints;
			return joint < joints.size() ? limen::matrix::multiply<float>( joints[joint], point, 1.0f ) : Vec{ 1.0e9f, 1.0e9f, 1.0e9f };
		}
		void arm() {
			auto& chain = rigging().ik.emplace_back();
			chain.name = "arm";
			chain.joints = { "shoulder", "elbow", "wrist" };
			chain.pole = { 0, -1, 0 };
			rig().stale = true;
		}
		float distance( const Vec& a, const Vec& b ) { const Vec d = { a.x - b.x, a.y - b.y, a.z - b.z }; return std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z ); }
	};
}

TEST(GraphRig_AChainWithATargetIsTurnedToItAfterTheAnimation, {
	Limb limb;
	limb.arm();
	EXPECT_FALSE( limen::animator::ikTarget( limb.root, "leg", { 0, 0, 0 } ) ); // there is no such chain
	EXPECT_TRUE( limen::animator::ikTarget( limb.root, "arm", { 1, 1, 0 } ) );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 1, 1, 0 } ), 0.0f, 1.0e-4f ); // the wrist is where it was sent
	EXPECT_NEAR( limb.distance( limb.place( 2 ), { 1, 0, 0 } ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), { 1, 1, 0 } ), 0.0f, 1.0e-4f );
})

TEST(GraphRig_AReleasedChainIsBackInThePoseOfTheAnimation, {
	Limb limb;
	limb.arm();
	limen::animator::ikTarget( limb.root, "arm", { 1, 1, 0 } );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_GT( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.5f );
	EXPECT_TRUE( limen::animator::ikRelease( limb.root, "arm" ) );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), { 2, 0, 0 } ), 0.0f, 1.0e-5f ); // and its joints are the animation's again
	EXPECT_TRUE( limb.rig().active );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_FALSE( limb.rig().active ); // and the one after has nothing to do
})

// animation sets the node each frame, the chain solves from that and not its last solution
TEST(GraphRig_AChainStartsEachFrameFromTheAnimationNotFromItsLastSolution, {
	Limb limb;
	limb.arm();
	auto& chain = limb.rig();
	(void) chain;
	limen::animator::ikTarget( limb.root, "arm", { 1, 1, 0 }, 0.5f ); // half of the way from the pose
	limen::animator::update( limb.root, 0.016f );
	const Vec first = limb.place( 3 );
	for ( int i = 0; i < 5; ++i ) limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), first ), 0.0f, 1.0e-4f );

	limb.pose( 1 ).orientation = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.4f );
	limen::animator::update( limb.root, 0.016f );
	const Vec second = limb.place( 3 );
	EXPECT_GT( limb.distance( second, first ), 0.01f );
	limb.pose( 1 ).orientation = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.4f );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), second ), 0.0f, 1.0e-4f );
})

TEST(GraphRig_AChainThatDoesNotNameJointsThatAreEachTheChildOfTheOneBeforeIsNotUsed, {
	Limb limb;
	limb.rigging().ik.push_back( { "bad", { "shoulder", "wrist" } } ); // the wrist is the elbow's child
	limb.rigging().ik.push_back( { "missing", { "shoulder", "nothing" } } );
	limb.rig().stale = true;
	EXPECT_FALSE( limen::animator::ikTarget( limb.root, "bad", { 0, 1, 0 } ) );
	EXPECT_FALSE( limen::animator::ikTarget( limb.root, "missing", { 0, 1, 0 } ) );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-6f );
})

TEST(GraphRig_AJointsLimitsComeFromTheMetadata, {
	Limb limb;
	limb.arm();
	// the elbow is a hinge bending one way only, about z up to 2.5 radians
	auto& limits = limb.rigging().ik[0].limits["elbow"];
	limits.min = { 0, 0, 0 }; limits.max = { 0, 0, 2.5f };
	limb.rigging().ik[0].pole.y = 1.0f;
	limb.rig().stale = true;
	limen::animator::ikTarget( limb.root, "arm", { 1, -1, 0 } );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 1, -1, 0 } ), 0.0f, 1.0e-3f );
	Vec bend = limen::physics::ik::rotationVector( limb.pose( 2 ).orientation );
	EXPECT_GE( bend.z, -1.0e-5f );
	EXPECT_NEAR( std::fabs( bend.x ) + std::fabs( bend.y ), 0.0f, 1.0e-3f );

	// a hinge that cannot bend as far as the target needs: the end is short of it
	limb.rigging().ik[0].limits["elbow"].max.z = 0.3f;
	limb.rig().stale = true;
	limen::animator::update( limb.root, 0.016f );
	EXPECT_GT( limb.distance( limb.place( 3 ), { 1, -1, 0 } ), 0.3f );
	EXPECT_LE( limen::physics::ik::rotationVector( limb.pose( 2 ).orientation ).z, 0.3f + 1.0e-4f );
})

TEST(GraphRig_ARagdolledGraphIsLeftToItsBodies, {
	Limb limb;
	limb.arm();
	limen::animator::ikTarget( limb.root, "arm", { 1, 1, 0 } );
	limb.animator().ragdolled = true;
	limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-6f );
})

// `graph.physics.ragdoll` set at runtime gives the joints bodies where they are; unset, the bodies go and the animation drives the joints again
TEST(GraphRig_ARagdollIsBuiltAndRemovedAsItsSettingIsSet, {
	limen::graph::ImportContext import;
	limen::Object root, joints[3];
	limen::graph::initialize( limen::graph::storeOf( import ).getComponent<limen::graph::Drawn>() ); // its own store
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	auto& model = limen::graph::ownModel( import );
	model.nodes.resize( 4 );
	resources.meshes["body"];
	model.meshes = { "body" };
	model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
	const char* names[] = { "", "shoulder", "elbow", "wrist" };
	for ( int32_t i = 1; i < 4; ++i ) {
		model.nodes[i].parent = i - 1;
		limen::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 } );
	}
	model.skins.emplace_back( "skin" );
	limen::graph::describe( import );
	// the instance, built by hand
	auto& instance = root.getComponent<limen::graph::Instance>();
	instance.model = import.model;
	instance.hold.home = &limen::graph::storeOf( import );
	instance.hold.alive = resources.mutex;
	for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( root, i, &joints[i - 1] );
	auto& skin = resources.skins["skin"];
	skin.joints = { 1, 2, 3 };
	for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( *import.model, i ) ) );
	auto& animator = *limen::animator::build( root );
	const auto bodies = [&]() { size_t n = 0; for ( auto& joint : joints ) n += joint.hasComponent<pod::PhysicsBody>() ? 1 : 0; return n; };

	EXPECT_EQ( limen::property::set( root, "graph.physics.ragdoll", ext::json::Value( true ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( animator.ragdolled );
	EXPECT_EQ( bodies(), (size_t) 3 );
	joints[1].getComponent<pod::Transform<>>().position = { 1, -1, 0 }; // moved by its body
	EXPECT_EQ( limen::property::set( root, "graph.physics.ragdoll", ext::json::Value( false ) ), limen::stl::string( "" ) );
	EXPECT_FALSE( animator.ragdolled );
	EXPECT_EQ( bodies(), (size_t) 0 );
	limen::animator::update( root, 1.0f / 60.0f );
	EXPECT_FALSE( limen::animator::holding( joints[1] ) );
	const auto at = joints[1].getComponent<pod::Transform<>>().position;
	EXPECT_NEAR( std::fabs( at.x - 1.0f ) + std::fabs( at.y ) + std::fabs( at.z ), 0.0f, 1.0e-6f );

	for ( auto& joint : joints ) limen::physics::destroy( joint );
	for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( root, i, NULL );
	limen::graph::destroy( limen::graph::storeOf( import ) );
})

// a ragdoll starts in its clip's pose when the clip is streamed and not read yet (an export read where clips stream, the PVR's and the Dreamcast's)
TEST_WHEN(GraphRig_ARagdollStartsInItsClipWhenTheClipIsStreamed, limen::unit_test::writable(), {
	limen::graph::ImportContext import;
	limen::Object root, joints[3];
	limen::graph::initialize( limen::graph::storeOf( import ).getComponent<limen::graph::Drawn>() ); // its own store
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	auto& model = limen::graph::ownModel( import );
	model.nodes.resize( 4 );
	resources.meshes["body"];
	model.meshes = { "body" };
	model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
	const char* names[] = { "", "shoulder", "elbow", "wrist" };
	for ( int32_t i = 1; i < 4; ++i ) {
		model.nodes[i].parent = i - 1;
		limen::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 } );
	}
	model.skins.emplace_back( "skin" );
	limen::graph::describe( import );
	// the clip turns the elbow a quarter about z; its samplers' data in a file, not read yet
	const pod::Quaternion<> turned = limen::quaternion::axisAngle( { 0, 0, 1 }, 1.5707963f );
	const float inputs[2] = { 0.0f, 1.0f };
	const pod::Vector4f outputs[2] = { { turned.x, turned.y, turned.z, turned.w }, { turned.x, turned.y, turned.z, turned.w } };
	const limen::stl::string file = "user://cache/tests/rig-streamed-clip.bin";
	limen::io::mkdir( "user://cache/tests" );
	limen::stl::vector<uint8_t> bytes( sizeof( inputs ) + sizeof( outputs ) );
	std::memcpy( bytes.data(), inputs, sizeof( inputs ) );
	std::memcpy( bytes.data() + sizeof( inputs ), outputs, sizeof( outputs ) );
	EXPECT_EQ( limen::io::write( file, bytes.data(), bytes.size() ), bytes.size() );
	auto& clip = resources.animations["clip"];
	clip.name = "clip"; clip.end = 1.0f;
	clip.samplers.emplace_back().interpolator = "LINEAR";
	auto& channel = clip.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	model.animations = { "clip" };
	auto& stream = model.streams.animations["clip"].samplers.emplace_back();
	stream.inputs = pod::StreamRegion{ file, 0, sizeof( inputs ) };
	stream.outputs = pod::StreamRegion{ file, sizeof( inputs ), sizeof( outputs ) };
	// the instance, built by hand
	auto& instance = root.getComponent<limen::graph::Instance>();
	instance.model = import.model;
	instance.hold.home = &limen::graph::storeOf( import );
	instance.hold.alive = resources.mutex;
	for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( root, i, &joints[i - 1] );
	auto& skin = resources.skins["skin"];
	skin.joints = { 1, 2, 3 };
	for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( *import.model, i ) ) );
	auto& animator = *limen::animator::build( root );
	animator.rigging.ragdoll.animation = "clip";
	animator.rigging.ragdoll.time = 0.5f;

	limen::animator::rigRagdoll( root, model.nodes[0] );
	EXPECT_EQ( clip.samplers[0].inputs.size(), (size_t) 2 ); // read for it
	const auto& at = joints[1].getComponent<pod::Transform<>>().orientation;
	EXPECT_NEAR( std::fabs( limen::quaternion::dot( at, turned ) ), 1.0f, 1.0e-4f );

	for ( auto& joint : joints ) limen::physics::destroy( joint );
	for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( root, i, NULL );
	limen::graph::destroy( limen::graph::storeOf( import ) );
})

// a ragdoll body's hull is a mesh of its holder's by its model and joint: one for every instance of the model, given back with the last
TEST(GraphRig_ARagdollsHullIsOneMeshOfItsHoldersGivenBackWithItsLastInstance, {
	limen::graph::ImportContext import;
	limen::Object roots[2], joints[2][3];
	limen::graph::initialize( limen::graph::storeOf( import ).getComponent<limen::graph::Drawn>() ); // its own store
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	model.uri = "zz_rig_hull";
	model.nodes.resize( 4 );
	{
		// the skin's mesh: eight points about the shoulder, all its
		auto& mesh = resources.meshes["body"];
		mesh.bind<limen::graph::mesh::Skinned, uint32_t>();
		limen::stl::vector<limen::graph::mesh::Skinned> vertices( 8 );
		for ( size_t i = 0; i < vertices.size(); ++i ) {
			vertices[i].position = { i & 1 ? 0.9f : 0.1f, i & 2 ? 0.2f : -0.2f, i & 4 ? 0.2f : -0.2f };
			vertices[i].weights = { 1, 0, 0, 0 };
		}
		mesh.insertVertices<limen::graph::mesh::Skinned>( vertices );
		mesh.insertIndices<uint32_t>( { 0, 1, 2 } );
		mesh.updateDescriptor();
	}
	model.meshes = { "body" };
	model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
	const char* names[] = { "", "shoulder", "elbow", "wrist" };
	for ( int32_t i = 1; i < 4; ++i ) {
		model.nodes[i].parent = i - 1;
		limen::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 } );
	}
	model.skins.emplace_back( "skin" );
	limen::graph::describe( import );
	auto& skin = resources.skins["skin"];
	skin.joints = { 1, 2, 3 };
	for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( *import.model, i ) ) );
	// the shoulder's body is its hull, a tetrahedron
	pod::rig::Body body;
	body.name = "shoulder";
	body.hull.points = { 0, 0, 0, 0.5f, 0, 0, 0, 0.5f, 0, 0, 0, 0.5f };
	body.hull.indices = { 0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3 };
	body.hull.center = { 0.125f, 0.125f, 0.125f };
	for ( int r = 0; r < 2; ++r ) {
		auto& instance = roots[r].getComponent<limen::graph::Instance>();
		instance.model = import.model;
		instance.hold.home = &limen::graph::storeOf( import );
		instance.hold.alive = resources.mutex;
		if ( r > 0 ) graphdetail::share( resources, model ); // a second instance of the model
		roots[r].getComponent<limen::graph::DrawDefaults>().skinned = true;
		for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( roots[r], i, &joints[r][i - 1] );
		auto& animator = *limen::animator::build( roots[r] );
		animator.rigging.ragdoll.bodies = { body };
		limen::animator::ragdoll( roots[r], true );
	}
	const auto hullOf = []( limen::Object& joint ) -> const limen::Mesh* { return joint.hasComponent<pod::PhysicsBody>() && joint.getComponent<pod::PhysicsBody>().collider.type == pod::ShapeType::CONVEX_HULL ? joint.getComponent<pod::PhysicsBody>().collider.mesh.mesh : NULL; };
	const auto held = [&]( const limen::Mesh* mesh ) { for ( const auto& [ key, each ] : resources.meshes.map ) if ( &each == mesh ) return true; return false; };
	const auto* hull = hullOf( joints[0][0] );
	EXPECT_TRUE( hull != NULL && hull == hullOf( joints[1][0] ) );
	EXPECT_TRUE( held( hull ) );
	for ( int r = 0; r < 2; ++r ) limen::animator::ragdoll( roots[r], false );
	EXPECT_TRUE( limen::graph::release( *limen::graph::instanceOf( roots[0] ) ) );
	EXPECT_TRUE( held( hull ) ); // the other's still
	EXPECT_TRUE( limen::graph::release( *limen::graph::instanceOf( roots[1] ) ) );
	EXPECT_EQ( resources.meshes.live(), size_t(0) );

	for ( int r = 0; r < 2; ++r ) for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( roots[r], i, NULL );
	limen::graph::destroy( limen::graph::storeOf( import ) );
})

// a skinned model's bones have no entities as it is instanced, the Animator poses them: a ragdoll's bodies make the ones they go on
// and take them away again; a bone an editor's delta moved has one from the start, with the bones above it
TEST(GraphRig_ABoneHasAnEntityOnlyWhileSomethingIsOnIt, {
	limen::graph::ImportContext import;
	auto& store = limen::graph::storeOf( import );
	limen::graph::initialize( store.getComponent<limen::graph::Drawn>() ); // its own store
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	model.uri = "zz_rig_bones";
	model.nodes.resize( 5 );
	{
		// the skin's mesh: eight points about the shoulder, all its
		auto& mesh = resources.meshes["body"];
		mesh.bind<limen::graph::mesh::Skinned, uint32_t>();
		limen::stl::vector<limen::graph::mesh::Skinned> vertices( 8 );
		for ( size_t i = 0; i < vertices.size(); ++i ) {
			vertices[i].position = { i & 1 ? 0.9f : 0.1f, i & 2 ? 0.2f : -0.2f, i & 4 ? 0.2f : -0.2f };
			vertices[i].weights = { 1, 0, 0, 0 };
		}
		mesh.insertVertices<limen::graph::mesh::Skinned>( vertices );
		mesh.insertIndices<uint32_t>( { 0, 1, 2 } );
		mesh.updateDescriptor();
	}
	model.meshes = { "body" };
	model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
	model.root.children = { 0 };
	const char* names[] = { "body", "shoulder", "elbow", "wrist", "finger" };
	limen::graph::builderOf( import, 0 ).name( names[0] );
	for ( int32_t i = 1; i < 5; ++i ) {
		model.nodes[i].parent = i - 1;
		model.nodes[i - 1].children = { i };
		limen::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 } );
	}
	model.skins.emplace_back( "skin" );
	auto& skin = resources.skins["skin"];
	skin.joints = { 1, 2, 3, 4 };
	for ( int32_t i = 1; i < 5; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( *import.model, i ) ) );
	// an instance as the loader makes one, its Animator as it enters
	const auto instanced = [&]( limen::Object& root ) {
		limen::graph::instantiate( import, root );
		auto& instance = root.getComponent<limen::graph::Instance>();
		instance.hold.home = &store;
		instance.hold.alive = resources.mutex;
		root.getComponent<limen::graph::DrawDefaults>().skinned = true;
		auto& animator = *limen::animator::build( root );
		animator.rigging.ragdoll.bodies.resize( 2 );
		animator.rigging.ragdoll.bodies[0].name = "shoulder";
		animator.rigging.ragdoll.bodies[1].name = "elbow";
		return &animator;
	};
	const auto made = []( limen::Object& root ) { limen::stl::string out; for ( int32_t i = 0; i < 5; ++i ) out += limen::graph::entityOf( root, i ) ? '1' : '0'; return out; };
	const auto bodied = []( limen::Object& root, int32_t node ) { auto* entity = limen::graph::entityOf( root, node ); return entity && entity->hasComponent<pod::PhysicsBody>(); };

	auto* root = new limen::Object;
	instanced( *root );
	EXPECT_EQ( made( *root ), limen::stl::string( "10000" ) ); // the skinned mesh's node only
	limen::animator::ragdoll( *root, true );
	EXPECT_EQ( made( *root ), limen::stl::string( "11100" ) ); // and the bones the bodies are on
	EXPECT_TRUE( bodied( *root, 1 ) && bodied( *root, 2 ) );
	limen::animator::ragdoll( *root, false );
	EXPECT_EQ( made( *root ), limen::stl::string( "10000" ) );
	EXPECT_FALSE( limen::graph::gone( *root, 1 ) || limen::graph::gone( *root, 2 ) ); // the game did not take them out

	// a script's socket on the finger: it and the bones above it, given their poses as they move; let go, they go again
	auto& animator = *limen::animator::of( *root );
	const Quat turn = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.5f );
	limen::animator::pose( &animator, 2 ).orientation = turn;
	auto* finger = limen::animator::attach( *root, 4, limen::animator::EDITOR );
	EXPECT_EQ( made( *root ), limen::stl::string( "11111" ) );
	EXPECT_TRUE( finger && finger == limen::graph::entityOf( *root, 4 ) && finger->hasParent() && &finger->getParent() == limen::graph::entityOf( *root, 3 ) );
	EXPECT_NEAR( std::fabs( limen::graph::entityOf( *root, 2 )->getComponent<pod::Transform<>>().orientation.w - turn.w ), 0.0f, 1.0e-6f ); // made at its pose
	limen::animator::pose( &animator, 2 ).orientation = { 0, 0, 0, 1 };
	limen::animator::update( *root, 1.0f / 60.0f );
	EXPECT_NEAR( limen::graph::entityOf( *root, 2 )->getComponent<pod::Transform<>>().orientation.w, 1.0f, 1.0e-6f ); // and given it
	const Vec tip = limen::matrix::multiply<float>( limen::animator::worldOf( *root, 4 ), Vec{ 0, 0, 0 }, 1.0f );
	EXPECT_NEAR( limen::vector::distance( tip, Vec{ 3, 0, 0 } ), 0.0f, 1.0e-5f );
	limen::animator::detach( *root, 4, limen::animator::EDITOR );
	EXPECT_EQ( made( *root ), limen::stl::string( "10000" ) );
	const Vec posed = limen::matrix::multiply<float>( limen::animator::worldOf( *root, 4 ), Vec{ 0, 0, 0 }, 1.0f ); // where the Animator has it
	EXPECT_NEAR( limen::vector::distance( posed, Vec{ 3, 0, 0 } ), 0.0f, 1.0e-5f );

	// a delta on the wrist in a layer of its root: it and the bones above it are made with the instance
	auto* moved = new limen::Object;
	{
		limen::description::Description layer;
		auto& delta = layer.deltas.emplace_back();
		delta.id = limen::description::Id::of( limen::graph::idOf( *import.model, 3 ) );
		delta.transform.position = { 1, 1, 0 };
		delta.transformSet = limen::description::Description::POSITION;
		auto& origin = moved->getComponent<limen::description::Origin>();
		origin.own.emplace_back( std::make_shared<const limen::description::Description>( std::move( layer ) ) );
		origin.over.emplace_back( origin.own.back().get() );
	}
	instanced( *moved );
	EXPECT_EQ( made( *moved ), limen::stl::string( "11110" ) );

	for ( auto* each : { root, moved } ) each->queueDeletion();
	limen::graph::destroy( store );
})

// a node anchored to a bone with no entity gives the bone one (and the bones above it) as its instance enters and is placed under it; the bones go
// again with the last thing anchored to them (`test GraphRig`)
TEST(GraphRig_ANodeAnchoredToABoneKeepsTheBonesEntity, {
	limen::graph::ImportContext import;
	auto& store = limen::graph::storeOf( import );
	limen::graph::initialize( store.getComponent<limen::graph::Drawn>() );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	model.uri = "zz_rig_anchor";
	model.nodes.resize( 6 );
	{
		auto& mesh = resources.meshes["anchor body"];
		mesh.bind<limen::graph::mesh::Skinned, uint32_t>();
		limen::stl::vector<limen::graph::mesh::Skinned> vertices( 3 );
		for ( auto& vertex : vertices ) vertex.weights = { 1, 0, 0, 0 };
		mesh.insertVertices<limen::graph::mesh::Skinned>( vertices );
		mesh.insertIndices<uint32_t>( { 0, 1, 2 } );
		mesh.updateDescriptor();
	}
	model.meshes = { "anchor body" };
	model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
	model.root.children = { 0, 5 };
	const char* names[] = { "body", "shoulder", "elbow", "wrist", "finger", "lamp" };
	limen::graph::builderOf( import, 0 ).name( names[0] );
	for ( int32_t i = 1; i < 5; ++i ) {
		model.nodes[i].parent = i - 1;
		model.nodes[i - 1].children = { i };
		limen::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 } );
	}
	limen::graph::builderOf( import, 5 ).name( names[5] );
	model.skins.emplace_back( "anchor skin" );
	auto& skin = resources.skins["anchor skin"];
	skin.joints = { 1, 2, 3, 4 };
	for ( int32_t i = 1; i < 5; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( *import.model, i ) ) );
	auto* root = new limen::Object;
	{
		// its file anchors the lamp to the finger
		limen::description::Description layer;
		auto& delta = layer.deltas.emplace_back();
		delta.id = { limen::description::Id::NODE, 5 };
		delta.anchor = "finger";
		auto& origin = root->getComponent<limen::description::Origin>();
		origin.own.emplace_back( std::make_shared<const limen::description::Description>( std::move( layer ) ) );
		origin.over.emplace_back( origin.own.back().get() );
	}
	limen::graph::instantiate( import, *root );
	auto& instance = root->getComponent<limen::graph::Instance>();
	instance.hold.home = &store;
	instance.hold.alive = resources.mutex;
	root->getComponent<limen::graph::DrawDefaults>().skinned = true;
	limen::animator::build( *root );
	root->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	limen::animator::anchorAll( *root ); // as it enters
	const auto made = [&]() { limen::stl::string out; for ( int32_t i = 0; i < 6; ++i ) out += limen::graph::entityOf( *root, i ) ? '1' : '0'; return out; };
	EXPECT_EQ( made(), limen::stl::string( "111111" ) );
	auto* lamp = limen::graph::entityOf( *root, 5 );
	auto* finger = limen::graph::entityOf( *root, 4 );
	EXPECT_TRUE( lamp && finger && lamp->getComponent<pod::Transform<>>().reference == &finger->getComponent<pod::Transform<>>() );
	if ( lamp ) lamp->queueDeletion();
	EXPECT_EQ( made().substr( 1, 4 ), limen::stl::string( "0000" ) );
	root->queueDeletion();
	limen::graph::destroy( store );
})

// `graph.physics.ragdoll` set at runtime on a root scaled twice over: each body, a hull's among them, is twice as big in the same place in
// the model, eight times the mass and 32 times the inertia of an unscaled one's, and the skin is drawn where it was posed before the bodies took it
TEST(GraphRig_ARagdollOnAScaledRootIsAsBigAsItsSkinAndWhereItWas, {
	struct Made { pod::AABB bounds[2] = {}; float mass[2] = {}; Vec inertia[2] = {}, before = {}, after = {}; size_t bodies = 0; };
	const auto made = []( float scale ) {
		Made out;
		limen::graph::ImportContext import;
		auto& store = limen::graph::storeOf( import );
		limen::graph::initialize( store.getComponent<limen::graph::Drawn>() ); // its own store
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& drawn = limen::graph::ofHolder<limen::graph::Drawn>( import );
		auto& model = limen::graph::ownModel( import );
		model.uri = "zz_rig_scaled";
		model.nodes.resize( 3 );
		{
			// eight points about each bone, all of them its bone's
			auto& mesh = resources.meshes["body"];
			mesh.bind<limen::graph::mesh::Skinned, uint32_t>();
			limen::stl::vector<limen::graph::mesh::Skinned> vertices( 16 );
			for ( size_t i = 0; i < vertices.size(); ++i ) {
				const uint16_t bone = i < 8 ? 0 : 1;
				vertices[i].position = { bone + ( i & 1 ? 0.9f : 0.1f ), i & 2 ? 0.2f : -0.2f, i & 4 ? 0.2f : -0.2f };
				vertices[i].joints = { bone, 0, 0, 0 };
				vertices[i].weights = { 1, 0, 0, 0 };
			}
			mesh.insertVertices<limen::graph::mesh::Skinned>( vertices );
			mesh.insertIndices<uint32_t>( { 0, 1, 2 } );
			mesh.updateDescriptor();
		}
		model.meshes = { "body" };
		model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
		model.root.children = { 0 };
		const char* names[] = { "body", "shoulder", "elbow" };
		limen::graph::builderOf( import, 0 ).name( names[0] );
		for ( int32_t i = 1; i < 3; ++i ) {
			model.nodes[i].parent = i - 1;
			model.nodes[i - 1].children = { i };
			limen::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? Vec{ 0, 0, 0 } : Vec{ 1, 0, 0 } );
		}
		model.skins.emplace_back( "skin" );
		auto& skin = resources.skins["skin"];
		skin.joints = { 1, 2 };
		skin.posed = true;
		for ( int32_t i = 1; i < 3; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( *import.model, i ) ) );

		auto* root = new limen::Object;
		root->getComponent<pod::Transform<>>().scale = { scale, scale, scale };
		limen::graph::instantiate( import, *root );
		auto& instance = root->getComponent<limen::graph::Instance>();
		instance.hold.home = &store;
		instance.hold.alive = resources.mutex;
		root->getComponent<limen::graph::DrawDefaults>().skinned = true;
		auto& animator = *limen::animator::build( *root );
		// the shoulder's body is its hull, a tetrahedron; the elbow's a capsule about its points
		auto& shoulder = animator.rigging.ragdoll.bodies.emplace_back();
		shoulder.name = "shoulder";
		shoulder.hull.points = { 0, 0, 0, 0.5f, 0, 0, 0, 0.5f, 0, 0, 0, 0.5f };
		shoulder.hull.indices = { 0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3 };
		shoulder.hull.center = { 0.125f, 0.125f, 0.125f };
		animator.rigging.ragdoll.bodies.emplace_back().name = "elbow";
		if ( auto* body = limen::graph::entityOf( *root, 0 ) ) body->getComponent<pod::Drawable>().object = limen::renderer::addObject( drawn.scene, graphdetail::meshIdOf( drawn, resources, "body" ), 2 );
		// a point of the elbow's limb as the skin draws it, in the model's space
		const auto skinned = [&]() {
			for ( auto& each : animator.skinned ) each.sent = 0;
			limen::animator::update( *root, 1.0f / 60.0f );
			limen::renderer::updateScene( drawn.scene );
			const auto joints = limen::renderer::sceneArrays( drawn.scene ).joints;
			return joints.size() > 1 ? limen::matrix::multiply<float>( joints[1], Vec{ 1.5f, 0.2f, 0 }, 1.0f ) : Vec{ 1.0e9f, 1.0e9f, 1.0e9f };
		};
		limen::animator::pose( &animator, 2 ).orientation = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.5f ); // the elbow bent: a pose to keep
		out.before = skinned();
		limen::animator::ragdoll( *root, true );
		out.after = skinned();
		for ( int32_t i = 1; i < 3; ++i ) {
			auto* entity = limen::graph::entityOf( *root, i );
			if ( !entity || !entity->hasComponent<pod::PhysicsBody>() ) continue;
			const auto& body = entity->getComponent<pod::PhysicsBody>();
			out.bounds[i - 1] = impl::computeAABB( body );
			out.mass[i - 1] = body.inverseMass > 0.0f ? 1.0f / body.inverseMass : 0.0f;
			out.inertia[i - 1] = body.inverseInertiaTensor;
			++out.bodies;
		}
		limen::animator::ragdoll( *root, false );
		root->queueDeletion();
		limen::graph::destroy( store );
		return out;
	};
	const auto plain = made( 1.0f ), twice = made( 2.0f );
	EXPECT_TRUE( plain.bodies == 2 && twice.bodies == 2 );
	for ( int b = 0; b < 2; ++b ) {
		EXPECT_NEAR( limen::vector::distance( twice.bounds[b].min, plain.bounds[b].min * 2.0f ), 0.0f, 1.0e-3f );
		EXPECT_NEAR( limen::vector::distance( twice.bounds[b].max, plain.bounds[b].max * 2.0f ), 0.0f, 1.0e-3f );
		EXPECT_NEAR( twice.mass[b], plain.mass[b] * 8.0f, plain.mass[b] * 1.0e-3f );
		// and as hard to turn: eight times the mass at twice the reach
		for ( int axis = 0; axis < 3; ++axis ) EXPECT_NEAR( twice.inertia[b][axis] * 32.0f, plain.inertia[b][axis], plain.inertia[b][axis] * 1.0e-3f );
	}
	// the skin is in the model's space, where it was posed
	EXPECT_NEAR( limen::vector::distance( plain.after, plain.before ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( limen::vector::distance( twice.after, twice.before ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( limen::vector::distance( twice.before, plain.before ), 0.0f, 1.0e-4f );
})

// a joint's world matrix in graph space matches its node's placement, including a node the importer placed absolutely, like Dark's objects
TEST(GraphRig_AJointsWorldIsWhereItsNodeIsPlacedOneInTheWorldsPlaceToo, {
	Limb limb;
	limb.places[1] = { 0, 1, 0 };
	limb.import.absolute.insert( 2 ); // the elbow is in world space, not under the shoulder
	limb.lay();
	limen::animator::build( limb.root );
	for ( int32_t node = 1; node < 4; ++node ) EXPECT_NEAR( limb.distance( limb.place( node ), limen::matrix::multiply<float>( limen::graph::placeOf( limb.model(), node ), Vec{ 0, 0, 0 }, 1.0f ) ), 0.0f, 1.0e-5f );
})

// a ragdoll joint without an entity follows the nearest ancestor that has one, by its pose under it
TEST(GraphRig_ARagdollsJointWithNoEntityGoesWithTheOneAboveIt, {
	Limb limb;
	limen::Object shoulder, elbow;
	limen::graph::setEntity( limb.root, 1, &shoulder ); limen::graph::setEntity( limb.root, 2, &elbow );
	limb.animator().ragdolled = true;
	auto& put = elbow.getComponent<pod::Transform<>>();
	put.position = { 1, 1, 0 }; put.orientation = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 1.5707963f ); // moved by its body
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.through( 1, { 1, 0, 0 } ), { 1, 1, 0 } ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), { 1, 2, 0 } ), 0.0f, 1.0e-4f ); // the wrist: a metre along the elbow's turn, not where it was bound
	limen::graph::setEntity( limb.root, 1, NULL ); limen::graph::setEntity( limb.root, 2, NULL );
})

namespace {
	void jiggle( Limb& limb, float gravity ) {
		auto& spring = limb.rigging().springs.emplace_back();
		spring.bone = "elbow";
		spring.flags = 1;
		spring.left = { 0, 0, -1 }; spring.up = { 0, 1, 0 }; spring.forward = { 1, 0, 0 };
		spring.length = 1.0f;
		spring.gravity = gravity;
		spring.yaw = spring.pitch = spring.along = { 100.0f, 8.0f };
		limb.rig().stale = true;
	}
}

TEST(GraphRig_ASpringBoneSagsUnderItsGravityAndSettles, {
	Limb limb;
	jiggle( limb, 9.81f );
	for ( int i = 0; i < 60 * 8; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.place( 3 ).y, -9.81f / 100.0f, 3.0e-3f );
	EXPECT_NEAR( limb.distance( limb.place( 2 ), { 1, 0, 0 } ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( limb.distance( limb.through( 1, { 2, 0, 0 } ), limb.place( 3 ) ), 0.0f, 1.0e-3f ); // and the skin goes with it
})

TEST(GraphRig_ASpringBoneThatWasMovedFarStartsAgainFromWhereItIs, {
	Limb limb;
	jiggle( limb, 0.0f );
	for ( int i = 0; i < 30; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	limb.pose( 1 ).position = { 50, 0, 0 }; // carried off, in a frame
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 52, 0, 0 } ), 0.0f, 1.0e-3f );
})

TEST(GraphRig_ASpringBoneGoesOnTheGoalInTheEntityWhenItMoves, {
	// a bone that is carried sideways lags, then catches up
	Limb limb;
	jiggle( limb, 0.0f );
	float worst = 0.0f;
	for ( int i = 0; i < 90; ++i ) {
		limb.pose( 1 ).position = { 0, 0, i * 0.02f }; // two metres a second along z
		limen::animator::update( limb.root, 1.0f / 60.0f );
		worst = std::max( worst, std::fabs( limb.place( 3 ).z - limb.pose( 1 ).position.z ) );
	}
	EXPECT_GT( worst, 0.01f ); // it lagged
	for ( int i = 0; i < 240; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.place( 3 ).z, limb.pose( 1 ).position.z, 2.0e-3f ); // and it is back
})

TEST(GraphRig_ASpringBoneAtRestIsNotSimulatedUntilTheGoalMoves, {
	Limb limb;
	jiggle( limb, 9.81f );
	for ( int i = 0; i < 60 * 10; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_GE( limb.rig().springs[0].stillFrames, 15 );
	const Vec rest = limb.place( 3 );
	for ( int i = 0; i < 20; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), rest ), 0.0f, 1.0e-6f );
	limb.pose( 1 ).position = { 0, 0, 0.1f }; // the goal moves: it is simulated again
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_LT( limb.rig().springs[0].stillFrames, 15 );
})

// graph on an entity in the world: a target is the world's, a spring bone lags the entity
TEST(GraphRig_ATargetIsInTheWorldAndTheEntityPutsTheGraphThere, {
	Limb limb;
	limb.arm();
	auto& transform = limb.root.getComponent<pod::Transform<>>();
	transform.position = { 10, 0, 5 };
	transform.orientation = limen::quaternion::axisAngle( Vec{ 0, 1, 0 }, (float) M_PI * 0.5f );
	const Vec target = { 10.0f, 1.0f, 4.0f }; // the world's: the graph's (1, 1, 0)
	limen::animator::ikTarget( limb.root, "arm", target );
	limen::animator::update( limb.root, 0.016f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 1, 1, 0 } ), 0.0f, 1.0e-3f ); // in the graph's own space
})

TEST(GraphRig_ASpringBoneLagsWhenItsEntityMovesAndNotWhenItDoesNot, {
	Limb limb;
	jiggle( limb, 0.0f );
	auto& transform = limb.root.getComponent<pod::Transform<>>();
	for ( int i = 0; i < 60; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f ); // at rest
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-4f );
	float worst = 0.0f;
	for ( int i = 0; i < 60; ++i ) {
		transform.position = { 0, 0, i * 0.05f };
		limen::animator::update( limb.root, 1.0f / 60.0f );
		worst = std::max( worst, -limb.place( 3 ).z );
	}
	EXPECT_GT( worst, 0.02f );
})

namespace {
	// first two joints as VRM spring bones: each turned to point at its tail
	void strand( Limb& limb, float stiffness, float gravity, const limen::stl::vector<limen::stl::string>& bones ) {
		auto& group = limb.rigging().springChains.emplace_back();
		group.name = "strand";
		for ( const auto& node : bones ) group.bones.emplace_back().node = node;
		group.stiffness = stiffness;
		group.gravity = gravity;
		group.drag = 0.4f;
		limb.rig().stale = true;
	}
}

TEST(GraphRig_AGroupOfSpringBonesHangsWhereTheirPullsBalance, {
	Limb limb;
	strand( limb, 1.0f, 1.0f, { "shoulder", "elbow" } );
	for ( int i = 0; i < 60 * 10; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 2 ), { std::sqrt( 0.5f ), -std::sqrt( 0.5f ), 0 } ), 0.0f, 5.0e-3f );
	EXPECT_NEAR( limb.distance( limb.place( 1 ), limb.place( 2 ) ), 1.0f, 1.0e-4f ); // and it is as long as it was
	EXPECT_NEAR( limb.distance( limb.place( 2 ), limb.place( 3 ) ), 1.0f, 1.0e-4f );
	EXPECT_NEAR( limb.distance( limb.through( 0, { 1, 0, 0 } ), limb.place( 2 ) ), 0.0f, 1.0e-3f ); // the skin goes with it
})

TEST(GraphRig_AGroupWithNoPullAndNoGravityIsLeftAsTheAnimationHasIt, {
	Limb limb;
	strand( limb, 1.0f, 0.0f, { "shoulder", "elbow" } );
	for ( int i = 0; i < 120; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-4f );
	// teleported, not swung: it restarts from there
	limb.pose( 1 ).position = { 0, 80, 0 };
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 80, 0 } ), 0.0f, 1.0e-3f );
})

TEST(GraphRig_AColliderOnANodeKeepsASpringBonesTipOutOfIt, {
	// the tip of a bone that sags 0.4 under its gravity, over a ball that is in the way
	auto sag = [&]( bool ball ) {
		Limb limb;
		jiggle( limb, 40.0f );
		if ( ball ) {
			auto& collider = limb.rigging().colliders.emplace_back();
			collider.name = "ball"; collider.node = ""; collider.shape = "sphere"; collider.radius = 0.3f; // on the root, the unnamed node
			collider.offset = { 2.0f, -0.5f, 0.0f };
			limb.rigging().springs[0].colliders = { "ball" };
			limb.rig().stale = true;
		}
		for ( int i = 0; i < 60 * 8; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
		return limb.place( 3 ).y;
	};
	const float free = sag( false ), held = sag( true );
	EXPECT_NEAR( free, -0.4f / std::sqrt( 1.16f ), 5.0e-3f );
	EXPECT_GT( held, free + 0.1f );
	EXPECT_GE( held, -0.25f );
})

// ragdoll arm pinned at the hand, ball and sockets
TEST(GraphRig_ARagdollsHandIsPinnedAndDragsTheRest, {
	Limb limb;
	limb.arm();
	limen::physics::World world;
	world.gravity = { 0, -9.81f, 0 };
	limen::Object objects[3];
	pod::PhysicsBody* bodies[3] = {};
	for ( int i = 0; i < 3; ++i ) {
		bodies[i] = &limen::physics::create( world, objects[i], 1.0f, pod::Vector3f{} );
		limen::physics::initialize( *bodies[i], pod::OBB{ .center = {}, .extent = { 0.1f, 0.1f, 0.1f } } );
		bodies[i]->transform->position = { (float) i, 0, 0 };
		bodies[i]->linearDamping = 0.6f; bodies[i]->angularDamping = 0.6f;
		limen::graph::setEntity( limb.root, i + 1, &objects[i] );
	}
	for ( int i = 1; i < 3; ++i ) {
		auto& joint = limen::physics::constrain( *bodies[i - 1], *bodies[i] );
		limen::physics::constrainBallSocket( joint, pod::Vector3f{ i - 0.5f, 0, 0 } );
	}
	EXPECT_FALSE( limen::animator::ragdollPin( limb.root, "nothing", { 0, 0, 0 } ) ); // no such chain
	EXPECT_TRUE( limen::animator::ragdollPin( limb.root, "arm", { 2.0f, 2.0f, 0.0f }, 8.0f ) );
	for ( int i = 0; i < 240; ++i ) limen::physics::substep( world, 1.0f / 60.0f, limen::physics::settings.substeps );
	EXPECT_NEAR( bodies[2]->transform->position.y, 2.0f, 0.1f ); // the hand is where it was sent
	EXPECT_GT( bodies[0]->transform->position.y, -0.5f );
	EXPECT_TRUE( limen::physics::findPin( *bodies[2] ) != NULL );
	EXPECT_TRUE( limen::animator::ragdollRelease( limb.root, "arm" ) );
	EXPECT_TRUE( limen::physics::findPin( *bodies[2] ) == NULL );
	for ( int i = 0; i < 3; ++i ) { limen::graph::setEntity( limb.root, i + 1, NULL ); limen::physics::destroy( objects[i] ); }
})

namespace {
	struct Leg : Limb {
		limen::physics::World world;
		limen::Object floorObject, stepObject;
		Leg() {
			names[1] = "hip"; names[2] = "knee"; names[3] = "foot";
			stance( { 0, 1, 0 }, { 0, -0.5f, 0 }, { 0, -0.5f, 0 } );
			auto& chain = rigging().ik.emplace_back();
			chain.name = "leg";
			chain.joints = { "hip", "knee", "foot" };
			chain.pole = { 0, 0, 1 };
			chain.sole = 0.0f;
			rigging().ground.feet = { "leg" };
			rigging().ground.probe = 1.0f;
			rigging().ground.margin = 0.2f;
			rigging().ground.rate = 1000.0f;
			rig().stale = true;
			world.gravity = { 0, -9.81f, 0 };
			rig().ground.world = &world;
		}
		// lays out hip, knee and foot and binds the skin there
		void stance( const Vec& hip, const Vec& knee, const Vec& foot ) {
			places[1] = hip; places[2] = knee; places[3] = foot;
			lay();
			auto& skin = resources().skins["skin"];
			for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices[i - 1] = limen::matrix::inverse( limen::graph::placeOf( model(), i ) );
			repose();
		}
		// a static block under the foot with its top at this height; one substep builds the world's structures
		void ground( float top ) {
			auto& body = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
			limen::physics::initialize( body, pod::OBB{ .center = {}, .extent = { 5, 5, 5 } } );
			body.transform->position = { 0, top - 5.0f, 0 };
			limen::physics::substep( world, 1.0f / 60.0f, 1 );
		}
		~Leg() { limen::physics::destroy( floorObject ); }
	};
}

TEST(GraphRig_AFootIsPutOnTheGroundUnderIt, {
	Leg leg;
	leg.ground( 0.25f );
	limen::animator::update( leg.root, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, 0.25f, 5.0e-3f );
	EXPECT_NEAR( leg.place( 3 ).x, 0.0f, 5.0e-3f );
	EXPECT_NEAR( leg.distance( leg.place( 1 ), leg.place( 2 ) ), 0.5f, 1.0e-3f ); // the bones are as long as they were
	// the knee bends forward, toward the pole
	EXPECT_GT( leg.place( 2 ).z, 0.05f );
})

TEST(GraphRig_ABodyIsLoweredToTheFootThatGoesLowestSoTheLegCanReach, {
	Leg leg;
	leg.ground( -0.4f );
	for ( int i = 0; i < 5; ++i ) limen::animator::update( leg.root, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, -0.4f, 5.0e-3f ); // the foot is on it
	EXPECT_NEAR( leg.pose( 0 ).position.y, -0.4f, 5.0e-3f );
})

TEST(GraphRig_AFootWithNoGroundUnderItIsLeftToTheAnimation, {
	Leg leg; // no ground: the ray finds nothing
	limen::physics::substep( leg.world, 1.0f / 60.0f, 1 );
	for ( int i = 0; i < 5; ++i ) limen::animator::update( leg.root, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, 0.0f, 1.0e-4f );
	EXPECT_NEAR( leg.pose( 0 ).position.y, 0.0f, 1.0e-4f );
	EXPECT_FALSE( leg.rig().chains[0].grounded );
})

TEST(GraphRig_AFootTheAnimationHasInTheAirIsLeftToIt, {
	Leg leg;
	leg.pose( 1 ).orientation = limen::quaternion::axisAngle( Vec{ 1, 0, 0 }, -1.0f );
	leg.ground( 0.25f );
	limen::animator::update( leg.root, 1.0f / 60.0f );
	const Vec swung = leg.place( 3 );
	EXPECT_GT( swung.y - 0.0f, 0.3f ); // more than the margin up
	EXPECT_FALSE( leg.rig().chains[0].grounded );
	leg.pose( 1 ).orientation = { 0, 0, 0, 1 };
})

// a joint's entity follows its bone; moved by the editor or a script, it holds the bone there and the skin follows
TEST(GraphRig_AJointsEntityShowsItsBoneAndMovingItHoldsTheBone, {
	Limb limb;
	limen::Object elbow;
	auto* animator = &limb.animator();
	limen::graph::setEntity( limb.root, 2, &elbow );
	elbow.getComponent<pod::Transform<>>().position = { 9, 9, 9 }; // overwritten by the bone
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( elbow.getComponent<pod::Transform<>>().position, { 1, 0, 0 } ), 0.0f, 1.0e-6f );

	const Quat turn = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.5f );
	elbow.getComponent<pod::Transform<>>().orientation = turn;
	for ( int i = 0; i < 2; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_TRUE( limen::animator::jointOf( animator, 2 ) && limen::animator::jointOf( animator, 2 )->holding );
	const Vec wrist = limen::quaternion::rotate( turn, Vec{ 1, 0, 0 } ) + Vec{ 1, 0, 0 };
	EXPECT_NEAR( limb.distance( limen::matrix::multiply<float>( limen::animator::world( animator, 3 ), Vec{ 0, 0, 0 }, 1.0f ), wrist ), 0.0f, 1.0e-4f );
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), wrist ), 0.0f, 1.0e-4f ); // and the skin goes with it
	EXPECT_NEAR( std::fabs( elbow.getComponent<pod::Transform<>>().orientation.w - turn.w ), 0.0f, 1.0e-6f );
	limen::graph::setEntity( limb.root, 2, NULL );
})

// a bone's follower: a body of no mass of its ragdoll solid on the bone's entity, which the animation moves and nothing holds; a bone named with no
// solid has none; a ragdoll's bodies take the followers' place while it is on, and they come back after (`test GraphRig_ABonesFollower`)
TEST(GraphRig_ABonesFollowerIsABodyOfNoMassTheAnimationMoves, {
	Limb limb;
	limen::Object joints[3];
	auto& elbow = joints[1];
	for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( limb.root, i, &joints[i - 1] );
	limen::graph::ownModel( limb.import ).meshes = { "body" };
	limen::graph::ownModel( limb.import ).nodes[0].mesh = 0; // (a skinned mesh, which a ragdoll needs)
	pod::rig::Body solid;
	solid.name = "elbow";
	solid.hull.points = { 0, 0, 0, 0.5f, 0, 0, 0, 0.5f, 0, 0, 0, 0.5f };
	solid.hull.indices = { 0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3 };
	solid.hull.center = { 0.125f, 0.125f, 0.125f };
	limb.rigging().ragdoll.bodies = { solid };
	limb.rigging().followers = { "shoulder", "elbow" };
	limen::animator::rigFollowers( limb.root );
	EXPECT_FALSE( joints[0].hasComponent<pod::PhysicsBody>() ); // (no solid of its own)
	EXPECT_TRUE( elbow.hasComponent<pod::PhysicsBody>() );
	{
		const auto& body = elbow.getComponent<pod::PhysicsBody>();
		EXPECT_TRUE( body.collider.type == pod::ShapeType::CONVEX_HULL );
		EXPECT_NEAR( body.inverseMass, 0.0f, 0.0f );
		EXPECT_EQ( body.collider.category, (uint32_t) pod::Collider::CATEGORY_STATIC );
	}
	// the animation moves the elbow: its entity goes there, and is never held
	limb.pose( 2 ).position = { 1, 1, 0 };
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( elbow.getComponent<pod::Transform<>>().position, { 1, 1, 0 } ), 0.0f, 1.0e-6f );
	// what the physics writes back between (where it was presented) is no hold, and is not written over while the bone stays
	elbow.getComponent<pod::Transform<>>().position = { 1, 1.0000001f, 0 };
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_FALSE( limen::animator::holding( elbow ) );
	EXPECT_NEAR( elbow.getComponent<pod::Transform<>>().position.y, 1.0000001f, 0.0f );
	limb.pose( 2 ).position = { 1, 2, 0 };
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( elbow.getComponent<pod::Transform<>>().position, { 1, 2, 0 } ), 0.0f, 1.0e-6f );
	// ragdolled: a ragdoll's body in its place; back: the follower again
	limen::animator::ragdoll( limb.root, true );
	EXPECT_TRUE( limb.animator().ragdolled );
	EXPECT_TRUE( elbow.hasComponent<pod::PhysicsBody>() && elbow.getComponent<pod::PhysicsBody>().inverseMass != 0.0f );
	limen::animator::ragdoll( limb.root, false );
	EXPECT_TRUE( elbow.hasComponent<pod::PhysicsBody>() && elbow.getComponent<pod::PhysicsBody>().inverseMass == 0.0f );
	EXPECT_FALSE( joints[0].hasComponent<pod::PhysicsBody>() );

	for ( auto& joint : joints ) limen::physics::destroy( joint );
	for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( limb.root, i, NULL );
})

// a streamed clip's data is shared by the store, so it is only released when no Animator plays or queues it
TEST(GraphRig_AClipAnotherStillPlaysIsNotLetGoWhenOneIsDoneWithIt, {
	Limb limb;
	auto& animation = limb.resources().animations["clip"];
	animation.name = "clip"; animation.end = 0.25f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 0.25f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, 0, 1 } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	limen::graph::ownModel( limb.root ).animations.emplace_back( "clip" );
	limb.root.getComponent<limen::graph::Streaming>().animations = true; // clips load on play and release after
	limb.animator().loop = false;
	// another Animator of its holder with it queued
	limen::Object other;
	other.getComponent<limen::graph::Instance>().hold.home = &limen::graph::storeOf( limb.import );
	other.getComponent<limen::graph::Instance>().hold.alive = limb.resources().mutex;
	other.getComponent<limen::Animator>().sequence.emplace( "clip" );
	limen::animator::list( other );
	const auto play = [&]() { limen::animator::animate( limb.root, "clip" ); for ( int i = 0; i < 60; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f ); };
	play();
	EXPECT_TRUE( limb.animator().sequence.empty() );
	EXPECT_EQ( animation.samplers[0].inputs.size(), (size_t) 2 ); // still queued by the other
	other.getComponent<limen::Animator>().sequence.pop();
	play();
	EXPECT_TRUE( animation.samplers[0].inputs.empty() ); // no one plays it
	limen::animator::unlist( other );
})

// a bone held by its entity is where the rig starts, so a chain through it solves from there
TEST(GraphRig_AChainIsSolvedFromWhereAHeldBoneIs, {
	Limb limb;
	limb.arm();
	limen::Object shoulder;
	limen::graph::setEntity( limb.root, 1, &shoulder );
	limen::animator::update( limb.root, 1.0f / 60.0f ); // the entity takes its bone
	shoulder.getComponent<pod::Transform<>>().position = { 0, 0.5f, 0 }; // held there
	limen::animator::ikTarget( limb.root, "arm", { 1, 1, 0 } );
	for ( int i = 0; i < 2; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_NEAR( limb.distance( limb.place( 1 ), { 0, 0.5f, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 1, 1, 0 } ), 0.0f, 1.0e-3f ); // solving from the old shoulder would miss
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), { 1, 1, 0 } ), 0.0f, 1.0e-3f );
	limen::graph::setEntity( limb.root, 1, NULL );
})

// a non-looping clip ends in the described rest pose, not with every joint collapsed onto its parent
TEST(GraphRig_AClipThatEndsLeavesTheJointsAtRest, {
	Limb limb;
	auto& animation = limb.resources().animations["clip"];
	animation.name = "clip"; animation.end = 0.25f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 0.25f };
	const Quat turn = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.5f );
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ turn.x, turn.y, turn.z, turn.w } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	limen::graph::ownModel( limb.root ).animations.emplace_back( "clip" );
	limb.animator().loop = false;
	limen::animator::animate( limb.root, "clip" );
	for ( int i = 0; i < 120; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_TRUE( limb.animator().sequence.empty() );
	EXPECT_NEAR( limb.distance( limb.place( 2 ), { 1, 0, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( limb.distance( limb.place( 3 ), { 2, 0, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( limb.distance( limb.through( 2, { 2, 0, 0 } ), { 2, 0, 0 } ), 0.0f, 1.0e-5f ); // the skin as bound
})

// a clip played once and held (a door a map leaves open: Source's SetAnimation with no default) stays at its end, not back at rest
TEST(GraphRig_AClipPlayedAndHeldStaysAtItsEnd, {
	Limb limb;
	auto& animation = limb.resources().animations["clip"];
	animation.name = "clip"; animation.end = 0.25f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 0.25f };
	const Quat turn = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.5f );
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ turn.x, turn.y, turn.z, turn.w } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	limen::graph::ownModel( limb.root ).animations.emplace_back( "clip" );
	EXPECT_TRUE( limen::animator::play( limb.root, "clip", "", 1.0f, false, true ) );
	for ( int i = 0; i < 120; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_EQ( limb.animator().sequence.size(), (size_t) 1 );
	const Vec wrist = limen::quaternion::rotate( turn, Vec{ 1, 0, 0 } ) + Vec{ 1, 0, 0 };
	EXPECT_NEAR( limb.distance( limb.place( 3 ), wrist ), 0.0f, 1.0e-4f );
})

namespace {
	// a clip of the limb's that holds joints turned (each by its turn), a quarter second long
	pod::Animation& turning( Limb& limb, const limen::stl::string& name, const limen::stl::vector<std::pair<int32_t, Quat>>& turns ) {
		auto& animation = limb.resources().animations[name];
		animation.name = name; animation.start = 0.0f; animation.end = 0.25f;
		for ( const auto& [ node, turn ] : turns ) {
			auto& sampler = animation.samplers.emplace_back();
			sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 0.25f };
			sampler.outputs = { pod::Vector4f{ turn.x, turn.y, turn.z, turn.w }, pod::Vector4f{ turn.x, turn.y, turn.z, turn.w } };
			auto& channel = animation.channels.emplace_back();
			channel.path = "rotation"; channel.node = node; channel.sampler = (uint32_t) animation.samplers.size() - 1;
		}
		limen::graph::ownModel( limb.root ).animations.emplace_back( name );
		return animation;
	}
	float apart( const Quat& a, const Quat& b ) { return 1.0f - std::fabs( a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w ); }
}

// a grid's pose is its cells' weighed by its animator's parameter (Source's blended sequences): between two, halfway; at either end, that one
TEST(GraphRig_AGridsCellsAreWeighedByItsParameter, {
	Limb limb;
	const Vec z = { 0, 0, 1 };
	::turning( limb, "left", { { 2, limen::quaternion::axisAngle( z, -0.5f ) } } );
	::turning( limb, "right", { { 2, limen::quaternion::axisAngle( z, 0.5f ) } } );
	auto& grid = ::turning( limb, "aim", {} );
	grid.grid.parameters = { "aim" }; grid.grid.from = { -1, 0 }; grid.grid.to = { 1, 0 }; grid.grid.columns = 2; grid.grid.cells = { "left", "right" };
	EXPECT_TRUE( limen::animator::play( limb.root, "aim", "aim" ) );
	for ( const float aim : { -1.0f, 0.0f, 1.0f, 0.5f } ) {
		limen::animator::setParameter( limb.root, "aim", aim );
		limen::animator::update( limb.root, 1.0f / 60.0f );
		EXPECT_LT( ::apart( limb.pose( 2 ).orientation, limen::quaternion::axisAngle( z, 0.5f * aim ) ), 1.0e-5f );
	}
	EXPECT_NEAR( limen::animator::parameter( limb.root, "aim" ), 0.5f, 1.0e-6f );
})

// an additive layer turns a joint by its turn as well as what plays under it: before it (in its parent's space), or after it (`local`, Source's
// STUDIO_POST); a layer leaves a joint its weights leave
TEST(GraphRig_AnAdditiveLayerTurnsAJointBeforeOrAfterWhatPlaysUnderIt, {
	Limb limb;
	const Quat base = limen::quaternion::axisAngle( Vec{ 0, 0, 1 }, 0.5f ), delta = limen::quaternion::axisAngle( Vec{ 1, 0, 0 }, 0.3f );
	auto& under = ::turning( limb, "under", { { 2, base }, { 3, base } } );
	auto& over = ::turning( limb, "over", { { 2, delta }, { 3, delta } } );
	over.additive = true;
	under.layers.emplace_back().clip = "over";
	EXPECT_TRUE( limen::animator::play( limb.root, "under", "under" ) );
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_LT( ::apart( limb.pose( 2 ).orientation, limen::quaternion::multiply( delta, base ) ), 1.0e-5f );
	over.local = true;
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_LT( ::apart( limb.pose( 2 ).orientation, limen::quaternion::multiply( base, delta ) ), 1.0e-5f );
	// (the wrist left out of it)
	over.weights.assign( 4, 1.0f ); over.weights[3] = 0.0f;
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_LT( ::apart( limb.pose( 2 ).orientation, limen::quaternion::multiply( base, delta ) ), 1.0e-5f );
	EXPECT_LT( ::apart( limb.pose( 3 ).orientation, base ), 1.0e-5f );
	// (weighed in after half of its clip's length: none of it before)
	over.weights.clear();
	under.layers[0].start = 0.5f; under.layers[0].peak = 0.75f; under.layers[0].tail = 1.0f; under.layers[0].end = 1.0f;
	EXPECT_TRUE( limen::animator::play( limb.root, "under", "under" ) );
	limen::animator::update( limb.root, 1.0f / 60.0f );
	EXPECT_LT( ::apart( limb.pose( 2 ).orientation, base ), 1.0e-5f );
})

// a paused simulation gives the rig no time: feet and springs hold, not drop back to the animation
TEST(GraphRig_NoTimeHoldsTheFeetAndTheSprings, {
	Leg leg;
	leg.ground( 0.25f );
	limen::animator::update( leg.root, 1.0f / 60.0f );
	for ( int i = 0; i < 5; ++i ) limen::animator::update( leg.root, 0.0f );
	EXPECT_NEAR( leg.place( 3 ).y, 0.25f, 5.0e-3f );
	EXPECT_TRUE( leg.rig().chains[0].grounded );

	Limb limb;
	jiggle( limb, 9.81f );
	for ( int i = 0; i < 60 * 8; ++i ) limen::animator::update( limb.root, 1.0f / 60.0f );
	const float sagged = limb.place( 3 ).y;
	for ( int i = 0; i < 5; ++i ) limen::animator::update( limb.root, 0.0f );
	EXPECT_NEAR( limb.place( 3 ).y, sagged, 1.0e-4f );
	EXPECT_LT( sagged, -0.05f );
})

TEST(GraphRig_AFootFollowsTheGroundNotAllAtOnce, {
	Leg leg;
	leg.rigging().ground.rate = 6.0f; // a tenth of a second or so
	leg.rig().stale = true;
	leg.ground( 0.25f );
	limen::animator::update( leg.root, 1.0f / 60.0f );
	const float first = leg.place( 3 ).y;
	EXPECT_GT( first, 0.0f ); EXPECT_LT( first, 0.2f ); // on its way
	for ( int i = 0; i < 60; ++i ) limen::animator::update( leg.root, 1.0f / 60.0f );
	EXPECT_NEAR( leg.place( 3 ).y, 0.25f, 5.0e-3f );
})

TEST(GraphRig_AFootTheAnimationHasDownStaysWhereItWasPutWhileTheEntityGoesOn, {
	Leg leg;
	leg.stance( { 0, 1.2f, 0 }, { 0, -0.6f, 0 }, { 0, -0.6f, 0 } );
	leg.rigging().ground.lock = true;
	leg.rigging().rules["walk"].push_back( { "leg", 3, 0.1f, 0.3f, 0.7f, 0.9f } );
	leg.rig().stale = true;
	auto& animation = leg.resources().animations["walk"];
	animation.name = "walk"; animation.start = 0.0f; animation.end = 1.0f;
	limen::graph::ownModel( leg.root ).animations.emplace_back( "walk" );
	auto& transform = leg.root.getComponent<pod::Transform<>>();
	auto* animator = &leg.animator();
	animator->sequence.emplace( "walk" );

	const float dt = 1.0f / 60.0f, pace = 0.5f;
	float firstDown = NAN, worstDown = 0.0f, ahead = 0.0f;
	for ( int frame = 0; frame < 55; ++frame ) {
		transform.position.z += pace * dt;
		limen::animator::update( leg.root, dt );
		const float phase = animator->time;
		const float world = transform.position.z + leg.place( 3 ).z;
		if ( phase > 0.35f && phase < 0.65f ) {
			if ( limen::property::isUnset( firstDown ) ) firstDown = world;
			worstDown = std::max( worstDown, std::fabs( world - firstDown ) );
		}
		if ( phase > 0.0f && phase < 0.08f ) ahead = world - transform.position.z;
	}
	EXPECT_FALSE( limen::property::isUnset( firstDown ) );
	EXPECT_LT( worstDown, 2.0e-3f );
	EXPECT_NEAR( ahead, 0.0f, 2.0e-3f );
	// after the rule ends it is back with the entity
	for ( int frame = 0; frame < 20; ++frame ) { transform.position.z += pace * dt; limen::animator::update( leg.root, dt ); }
	EXPECT_NEAR( leg.place( 3 ).z, 0.0f, 2.0e-3f );
})

TEST(GraphRig_AFootGoesWithTheEntityWhenLockIsNotAskedFor, {
	Leg leg; // no `lock`
	leg.stance( { 0, 1.2f, 0 }, { 0, -0.6f, 0 }, { 0, -0.6f, 0 } );
	leg.rigging().rules["walk"].push_back( { "leg", 3, 0.1f, 0.3f, 0.7f, 0.9f } );
	leg.rig().stale = true;
	auto& animation = leg.resources().animations["walk"];
	animation.name = "walk"; animation.end = 1.0f;
	leg.animator().sequence.emplace( "walk" );
	for ( int frame = 0; frame < 30; ++frame ) { leg.root.getComponent<pod::Transform<>>().position.z += 0.5f / 60.0f; limen::animator::update( leg.root, 1.0f / 60.0f ); }
	EXPECT_NEAR( leg.place( 3 ).z, 0.0f, 1.0e-3f );
})
