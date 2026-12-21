// an entity's object put where the entity is (`test Drawable`)
#include <uf/engine/drawable/drawable.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/tests/tests.h>

#include <cstring>
#include <deque>

namespace {
	// a scene and a mesh of one draw, entities of it told apart by their colour's red
	struct Bench {
		uf::renderer::SceneId scene = uf::renderer::createScene();
		uf::Mesh mesh;
		uf::renderer::MeshId id = uf::renderer::registerMesh( mesh );
		std::deque<uf::Object> entities;
		Bench() {
			uf::stl::vector<pod::Primitive> draws( 1 );
			draws[0].drawCommand.indices = 3;
			uf::renderer::setDraws( scene, id, draws );
		}
		~Bench() { uf::drawable::forget( scene ); uf::renderer::destroyScene( scene ); uf::renderer::destroyMesh( id ); }
		uf::Object& entity( float red ) {
			auto& entity = entities.emplace_back();
			pod::Instance::Object value;
			value.color = { red, 0, 0, 1 };
			uf::drawable::add( entity, scene, id, value, false );
			return entity;
		}
		// its object as the renderer has it after a tick and an update
		pod::Instance::Object objectOf( float red ) {
			uf::drawable::tick( NULL );
			uf::renderer::updateScene( scene );
			for ( auto& object : uf::renderer::sceneArrays( scene ).objects ) if ( object.color.x == red ) return object;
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
	const auto there = uf::transform::model( transform );
	EXPECT_TRUE( same( bench.objectOf( 300.0f ).model, there ) );
	transform.position = { 4, 5, 6 };
	const auto object = bench.objectOf( 300.0f );
	EXPECT_TRUE( same( object.model, uf::transform::model( transform ) ) );
	EXPECT_TRUE( same( object.previous, there ) );
	// still: the frame before is where it is
	EXPECT_TRUE( same( bench.objectOf( 300.0f ).previous, uf::transform::model( transform ) ) );
})

TEST(Drawable_AnEntityRemovedOrOfAForgottenSceneIsReadNoLonger, {
	Bench bench;
	auto& remaining = bench.entity( 301.0f );
	auto& removed = bench.entity( 302.0f );
	const auto count = [&]( uf::Object& entity ) { size_t n = 0; for ( auto& item : uf::drawable::drawables().items ) n += item.entity == &entity; return n; };
	uf::drawable::remove( removed );
	EXPECT_EQ( removed.getComponent<pod::Drawable>().object, uf::renderer::ObjectId(0) );
	uf::drawable::tick( NULL );
	EXPECT_EQ( count( removed ), size_t(0) );
	EXPECT_EQ( count( remaining ), size_t(1) );
	uf::drawable::forget( bench.scene );
	uf::drawable::tick( NULL );
	EXPECT_EQ( count( remaining ), size_t(0) );
})
