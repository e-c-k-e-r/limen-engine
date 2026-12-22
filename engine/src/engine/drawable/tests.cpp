// an entity's object put where the entity is (`test Drawable`)
#include <limen/engine/drawable/drawable.h>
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
		limen::Object& entity( float red ) {
			auto& entity = entities.emplace_back();
			pod::Instance::Object value;
			value.color = { red, 0, 0, 1 };
			limen::drawable::add( entity, scene, id, value, false );
			return entity;
		}
		// its object as the renderer has it after a tick and an update
		pod::Instance::Object objectOf( float red ) {
			limen::drawable::tick( NULL );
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
