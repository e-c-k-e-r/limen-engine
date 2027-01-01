// an entity's object put where the entity is (`test Drawable`)
#include <limen/engine/drawable/drawable.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/tests/tests.h>

#include <cstring>
#include <deque>

namespace {
	// a scene and a mesh of one draw, entities of it told apart by their colour's red
	struct Bench {
		limen::renderer::SceneId scene = limen::renderer::createScene();
		limen::Mesh mesh;
		limen::renderer::MeshId id = limen::renderer::registerMesh( mesh );
		std::deque<limen::Object> entities;
		Bench() {
			limen::stl::vector<pod::Primitive> draws( 1 );
			draws[0].drawCommand.indices = 3;
			limen::renderer::setDraws( scene, id, draws );
		}
		~Bench() { limen::drawable::forget( scene ); limen::renderer::destroyScene( scene ); limen::renderer::destroyMesh( id ); }
		limen::Object& entity( float red, bool follows = false ) {
			auto& entity = entities.emplace_back();
			pod::Instance::Object value;
			value.color = { red, 0, 0, 1 };
			limen::drawable::add( entity, scene, id, value, follows );
			return entity;
		}
		// its object as the renderer has it after a tick (with the scene's ambient probes) and an update
		pod::Instance::Object objectOf( float red, const pod::AmbientProbes* probes = NULL ) {
			limen::drawable::tick( probes );
			limen::renderer::updateScene( scene );
			for ( auto& object : limen::renderer::sceneArrays( scene ).objects ) if ( object.color.x == red ) return object;
			return {};
		}
	};
	bool same( const pod::Matrix4f& a, const pod::Matrix4f& b ) { return std::memcmp( &a, &b, sizeof(a) ) == 0; }
}

TEST(Drawable_AnEntitysObjectIsPutWhereTheEntityIsAndWhereItWasIsKept, {
	Bench bench;
	auto& entity = bench.entity( 300.0f );
	auto& transform = entity.getComponent<pod::Transform<>>();
	transform.position = { 1, 2, 3 };
	const auto there = limen::transform::model( transform );
	EXPECT_TRUE( same( bench.objectOf( 300.0f ).model, there ) );
	transform.position = { 4, 5, 6 };
	const auto object = bench.objectOf( 300.0f );
	EXPECT_TRUE( same( object.model, limen::transform::model( transform ) ) );
	EXPECT_TRUE( same( object.previous, there ) );
	// still: the frame before is where it is
	EXPECT_TRUE( same( bench.objectOf( 300.0f ).previous, limen::transform::model( transform ) ) );
})

TEST(Drawable_AnEntityRemovedOrOfAForgottenSceneIsReadNoLonger, {
	Bench bench;
	auto& remaining = bench.entity( 301.0f );
	auto& removed = bench.entity( 302.0f );
	const auto count = [&]( limen::Object& entity ) { size_t n = 0; for ( auto& item : limen::drawable::current().items ) n += item.entity == &entity; return n; };
	limen::drawable::remove( removed );
	EXPECT_EQ( removed.getComponent<pod::Drawable>().object, limen::renderer::ObjectId(0) );
	limen::drawable::tick( NULL );
	EXPECT_EQ( count( removed ), size_t(0) );
	EXPECT_EQ( count( remaining ), size_t(1) );
	limen::drawable::forget( bench.scene );
	limen::drawable::tick( NULL );
	EXPECT_EQ( count( remaining ), size_t(0) );
})


#if !LIMEN_ENV_DREAMCAST
// what stands still takes the ambient light of probes that came after it (a map's, after what stands in it): a turret standing from the start had none
// until it fell
TEST(Drawable_WhatStandsStillTakesTheLightOfProbesThatCameAfterIt, {
	Bench bench;
	auto& entity = bench.entity( 303.0f, true );
	entity.getComponent<pod::Transform<>>().position = { 1, 0, 0 };
	pod::AmbientProbes probes;
	EXPECT_FLOAT_EQ( bench.objectOf( 303.0f, &probes ).ambient[0].w, 0.0f ); // (none yet)
	EXPECT_FLOAT_EQ( bench.objectOf( 303.0f, &probes ).ambient[0].w, 0.0f );
	const pod::Vector3f cube[6] = { { 2, 2, 2 }, { 2, 2, 2 }, { 2, 2, 2 }, { 2, 2, 2 }, { 2, 2, 2 }, { 2, 2, 2 } };
	limen::graph::ambient::add( probes, { 0, 0, 0 }, cube );
	const auto lit = bench.objectOf( 303.0f, &probes );
	EXPECT_FLOAT_EQ( lit.ambient[0].w, 1.0f );
	EXPECT_NEAR( lit.ambient[0].x, 2.0f, 1.0e-4f );
})
#endif
