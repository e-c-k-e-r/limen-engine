// a record's encoding, `test Record`
#include <limen/engine/record/record.h>
#include <limen/utils/tests/tests.h>

#include <bit>
#include <cmath>
#include <limits>

namespace {
	// largest component difference between two orientations, q and -q are the same rotation
	float apart( const pod::Quaternion<float>& a, const pod::Quaternion<float>& b ) {
		const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
		const float sign = dot < 0.0f ? -1.0f : 1.0f;
		return std::max( std::max( std::fabs( a.x - sign * b.x ), std::fabs( a.y - sign * b.y ) ), std::max( std::fabs( a.z - sign * b.z ), std::fabs( a.w - sign * b.w ) ) );
	}
	pod::Quaternion<float> unit( float x, float y, float z, float w ) {
		const float length = std::sqrt( x * x + y * y + z * z + w * w );
		return pod::Quaternion<float>{ x / length, y / length, z / length, w / length };
	}
}

TEST(Record_TheIntegersOfAWriterAreReadBackAtTheirEdges, {
	limen::record::Writer writer;
	const uint64_t unsigned_[] = { 0, 1, 127, 128, 16383, 16384, 0xFFFFFFFFull, 0x100000000ull, std::numeric_limits<uint64_t>::max() };
	const int64_t signed_[] = { 0, 1, -1, 63, -64, 64, -65, std::numeric_limits<int64_t>::max(), std::numeric_limits<int64_t>::min() };
	for ( auto v : unsigned_ ) writer.varint( v );
	for ( auto v : signed_ ) writer.zigzag( v );
	writer.u8( 200 ); writer.u16( 51000 ); writer.u32( 4000000000u ); writer.u64( 0x0123456789ABCDEFull );

	limen::record::Reader reader( writer.data() );
	for ( auto v : unsigned_ ) EXPECT_TRUE( reader.varint() == v );
	for ( auto v : signed_ ) EXPECT_TRUE( reader.zigzag() == v );
	EXPECT_EQ( int( reader.u8() ), 200 ); EXPECT_EQ( int( reader.u16() ), 51000 ); EXPECT_TRUE( reader.u32() == 4000000000u ); EXPECT_TRUE( reader.u64() == 0x0123456789ABCDEFull );
	EXPECT_TRUE( reader.ok() ); EXPECT_EQ( reader.remaining(), size_t(0) );
	limen::record::Writer small; small.varint( 100 ); small.zigzag( -3 ); small.zigzag( 5 );
	EXPECT_EQ( small.size(), size_t(3) );
})

TEST(Record_FloatsStringsAndPositionsAreReadBackAsTheyWere, {
	limen::record::Writer writer;
	// -0 made and checked by its bits: -ffast-math on the Dreamcast may take -0.0f for 0 and fold std::signbit
	const float negativeZero = std::bit_cast<float>( 0x80000000u );
	writer.f32( 1.5f ); writer.f32( negativeZero ); writer.f64( 3.141592653589793 ); writer.string( "door_12" ); writer.string( "" ); writer.vec3( { 1.0f, -2.5f, 1.0e-6f } );
	writer.quantized( 0.5f, 1.0f / 128 ); writer.quantized( -0.01f, 1.0f / 128 ); writer.quantized( 0.0f, 1.0f / 128 );
	limen::record::Reader reader( writer.data() );
	EXPECT_NEAR( reader.f32(), 1.5f, 0.0f ); EXPECT_TRUE( std::bit_cast<uint32_t>( reader.f32() ) == 0x80000000u ); EXPECT_TRUE( reader.f64() == 3.141592653589793 );
	EXPECT_EQ( reader.string(), limen::stl::string( "door_12" ) ); EXPECT_EQ( reader.string(), limen::stl::string( "" ) );
	const auto p = reader.vec3(); EXPECT_TRUE( p.x == 1.0f && p.y == -2.5f && p.z == 1.0e-6f );
	EXPECT_NEAR( reader.quantized( 1.0f / 128 ), 0.5f, 1.0f / 256 ); EXPECT_NEAR( reader.quantized( 1.0f / 128 ), -0.01f, 1.0f / 256 ); EXPECT_NEAR( reader.quantized( 1.0f / 128 ), 0.0f, 0.0f );
	EXPECT_TRUE( reader.ok() );
	limen::record::Writer rest; rest.quantized( 0.001f, 1.0f / 128 );
	EXPECT_EQ( rest.size(), size_t(1) );
})

TEST(Record_AReaderThatRunsPastTheEndIsNotOkAndReadsZerosAfterIt, {
	limen::record::Writer writer; writer.u16( 7 ); writer.varint( 300 );
	limen::record::Reader reader( writer.data() );
	EXPECT_EQ( int( reader.u16() ), 7 ); EXPECT_TRUE( reader.ok() );
	EXPECT_TRUE( reader.u64() == 0 ); // not enough left
	EXPECT_FALSE( reader.ok() );
	EXPECT_TRUE( reader.varint() == 0 && reader.u32() == 0 && reader.f32() == 0.0f && reader.string().empty() ); // and stays so
	EXPECT_FALSE( reader.ok() );
	// a string whose length overruns the data, and a varint that does not end
	limen::record::Writer lying; lying.varint( 1000 ); lying.u8( 1 );
	limen::record::Reader liar( lying.data() ); EXPECT_TRUE( liar.string().empty() ); EXPECT_FALSE( liar.ok() );
	const uint8_t endless[12] = { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 };
	limen::record::Reader unending( endless, sizeof(endless) ); unending.varint(); EXPECT_FALSE( unending.ok() );
	limen::record::Reader nothing; EXPECT_TRUE( nothing.u8() == 0 ); EXPECT_FALSE( nothing.ok() );
})

TEST(Record_AnOrientationIsSixBytesAndComesBackWithinAThousandthOfAComponent, {
	// the axes, the half turns, one with the largest component negative, and a spread of the rest
	limen::stl::vector<pod::Quaternion<float>> cases = {
		{ 0, 0, 0, 1 }, { 0, 0, 0, -1 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, unit( 1, 1, 1, 1 ), unit( -1, 1, -1, 1 ), unit( 0.1f, -0.9f, 0.2f, -0.3f ), unit( 0.5f, 0.5f, 0.5f, -0.5f ), unit( 0.0f, 0.7071f, 0.0f, 0.7071f ) };
	for ( int i = 0; i < 300; ++i ) cases.push_back( unit( std::sin( i * 1.3f ), std::cos( i * 2.1f ), std::sin( i * 0.7f + 1.0f ), std::cos( i * 0.31f ) ) );
	float worst = 0.0f;
	for ( auto& q : cases ) {
		limen::record::Writer writer; writer.quat( q );
		EXPECT_EQ( writer.size(), size_t(6) );
		limen::record::Reader reader( writer.data() );
		const auto back = reader.quat();
		EXPECT_TRUE( reader.ok() );
		worst = std::max( worst, apart( q, back ) );
		const float length = std::sqrt( back.x * back.x + back.y * back.y + back.z * back.z + back.w * back.w );
		EXPECT_NEAR( length, 1.0f, 2.0e-4f );
	}
	EXPECT_TRUE( worst < 1.0e-3f );
	// q and -q are one rotation and encode the same
	limen::record::Writer a, b; a.quat( unit( 0.2f, 0.4f, -0.6f, 0.3f ) ); b.quat( unit( -0.2f, -0.4f, 0.6f, -0.3f ) );
	EXPECT_TRUE( a.data() == b.data() );
	limen::record::Writer big; big.quat( pod::Quaternion<float>{ 0, 0, 0, 5 } ); limen::record::Reader bigger( big.data() ); EXPECT_NEAR( bigger.quat().w, 1.0f, 1.0e-6f );
	limen::record::Writer none; none.quat( pod::Quaternion<float>{ 0, 0, 0, 0 } ); limen::record::Reader nothing( none.data() ); EXPECT_NEAR( nothing.quat().w, 1.0f, 1.0e-6f );
})

TEST(Record_AWindowIsASectionThatAReaderGoesPastWhateverIsReadOfIt, {
	limen::record::Writer writer;
	writer.u8( 1 ); writer.varint( 5 ); writer.u8( 10 ); writer.u8( 11 ); writer.u8( 12 ); writer.u8( 13 ); writer.u8( 14 ); writer.u8( 99 );
	limen::record::Reader reader( writer.data() );
	EXPECT_EQ( int( reader.u8() ), 1 );
	auto section = reader.window( (size_t) reader.varint() );
	EXPECT_EQ( section.remaining(), size_t(5) );
	EXPECT_EQ( int( section.u8() ), 10 ); // reads some of it: not all
	EXPECT_EQ( int( reader.u8() ), 99 ); EXPECT_TRUE( reader.ok() ); // the reader is past it all the same
	auto past = reader.window( 4 ); EXPECT_FALSE( reader.ok() ); EXPECT_TRUE( past.u8() == 0 );
})

// an entity's record, `test Record`
#include <limen/engine/record/entity.h>
#include <limen/engine/object/behaviors/lua.h>
#include <limen/ext/lua/record.h>
#include <limen/utils/math/physics.h>

namespace {
	pod::Transform<> at( float x, float y, float z ) {
		pod::Transform<> transform;
		transform.position = { x, y, z };
		return transform;
	}
	struct NoStateKnown {};
}

TEST(Record_AnEntityThatIsWhereItsMapPutItAndRunsNothingIsPristineAndNothingIsKept, {
	limen::Object entity;
	entity.getComponent<pod::Transform<>>() = at( 1, 2, 3 );
	auto capture = limen::record::capture( entity, at( 1, 2, 3 ) );
	EXPECT_TRUE( capture.kind == limen::record::Kind::PRISTINE );
	EXPECT_TRUE( capture.bytes.empty() );
	entity.getComponent<pod::Transform<>>() = at( 1.0005f, 2, 3 );
	EXPECT_TRUE( limen::record::capture( entity, at( 1, 2, 3 ) ).kind == limen::record::Kind::PRISTINE );
})

TEST(Record_AnEntityThatHasMovedIsDirtyAndItsRecordPutsItBackWithinWhatIsKept, {
	limen::Object entity, again;
	auto& transform = entity.getComponent<pod::Transform<>>();
	transform = at( 10.25f, -3.5f, 7.125f );
	transform.orientation = unit( 0.1f, 0.7f, -0.2f, 0.6f );
	transform.scale = { 1, 2, 1 };
	auto capture = limen::record::capture( entity, at( 0, 0, 0 ) );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	EXPECT_EQ( capture.bytes.size(), size_t(32) );

	again.getComponent<pod::Transform<>>() = at( 0, 0, 0 );
	EXPECT_TRUE( limen::record::apply( again, capture.bytes ) );
	auto& back = again.getComponent<pod::Transform<>>();
	EXPECT_TRUE( back.position.x == 10.25f && back.position.y == -3.5f && back.position.z == 7.125f );
	EXPECT_TRUE( apart( back.orientation, transform.orientation ) < 1.0e-3f );
	EXPECT_NEAR( back.scale.y, 2.0f, 0.0f );
	limen::stl::vector<uint8_t> cut( capture.bytes.begin(), capture.bytes.begin() + 10 );
	EXPECT_FALSE( limen::record::apply( again, cut ) );
	EXPECT_FALSE( limen::record::apply( again, {} ) );
	auto first = capture.bytes;
	first[0] = 1; // the first version's: refused
	EXPECT_FALSE( limen::record::apply( again, first ) );
})

TEST(Record_ABodyThatMovesIsKeptByHowFastAndASleepingOneIsNot, {
	limen::physics::World world;
	limen::Object entity, again;
	auto& body = limen::physics::create( world, entity, 1.0f );
	limen::physics::initialize( body, pod::Sphere{ 0.5f } );
	EXPECT_TRUE( limen::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE ); // at rest
	body.velocity = { 1.5f, -0.25f, 0.0f }; body.angularVelocity = { 0.0f, 3.0f, 0.0f };
	auto capture = limen::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	EXPECT_TRUE( capture.bytes.size() <= size_t(12) );

	auto& other = limen::physics::create( world, again, 1.0f );
	limen::physics::initialize( other, pod::Sphere{ 0.5f } );
	EXPECT_TRUE( limen::record::apply( again, capture.bytes ) );
	EXPECT_NEAR( other.velocity.x, 1.5f, 1.0f / 128 ); EXPECT_NEAR( other.velocity.y, -0.25f, 1.0f / 128 ); EXPECT_NEAR( other.angularVelocity.y, 3.0f, 1.0f / 256 );
	limen::physics::destroy( entity ); limen::physics::destroy( again );
})

TEST(Record_AnEntityThatRunsABehaviorNotAllowedAsStatelessIsComplexUntilItIs, {
	limen::Object entity;
	entity.addBehavior( pod::Behavior{ .type = TYPE( NoStateKnown ) } );
	auto capture = limen::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == limen::record::Kind::COMPLEX );
	EXPECT_FALSE( capture.why.empty() );
	limen::record::allow( TYPE_HASH( NoStateKnown ) );
	EXPECT_TRUE( limen::record::allowed( TYPE_HASH( NoStateKnown ) ) );
	EXPECT_TRUE( limen::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
	limen::record::disallow( TYPE_HASH( NoStateKnown ) ); // the set is process-wide: a second run would start allowed
})

// one the game spawns (a save's player): where it is is said wherever it is, and a behavior that says nothing leaves it out rather than refusing it
TEST(Record_ASpawnedEntityIsSaidWhereverItIsWhateverItRuns, {
	limen::Object entity, again;
	entity.addBehavior( pod::Behavior{ .type = TYPE( NoStateKnown ) } );
	entity.getComponent<pod::Transform<>>() = at( 0, 0, 0 );
	auto capture = limen::record::captureSpawned( entity );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY ); // at the origin, unturned: still said
	entity.getComponent<pod::Transform<>>() = at( 4, 5, -6 );
	capture = limen::record::captureSpawned( entity );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	again.getComponent<pod::Transform<>>() = at( 0, 1, 10 );
	EXPECT_TRUE( limen::record::apply( again, capture.bytes ) );
	const auto& back = again.getComponent<pod::Transform<>>().position;
	EXPECT_TRUE( back.x == 4.0f && back.y == 5.0f && back.z == -6.0f );
	EXPECT_TRUE( limen::record::capture( entity, at( 4, 5, -6 ) ).kind == limen::record::Kind::COMPLEX ); // a placed one with it is not
})

#if LIMEN_USE_LUA
TEST(Record_ATableOfAScriptIsReadBackAsItWasAndWhatIsNotAValueIsRefused, {
	sol::state lua;
	lua.open_libraries( sol::lib::base );
	sol::table table = lua.script( "return { open = true, at = 0.25, count = 3, name = 'door', parts = { 1, 2, { x = 5 } }, [7] = 'seven' }" );
	limen::record::Writer writer;
	EXPECT_TRUE( ext::lua::pack( table, writer ) );
	limen::record::Reader reader( writer.data() );
	sol::table back = ext::lua::unpack( reader, lua );
	EXPECT_TRUE( reader.ok() && reader.remaining() == 0 );
	EXPECT_TRUE( back["open"].get<bool>() ); EXPECT_NEAR( back["at"].get<double>(), 0.25, 0.0 ); EXPECT_TRUE( back["count"].get<int>() == 3 ); EXPECT_EQ( back["name"].get<std::string>(), std::string( "door" ) );
	EXPECT_TRUE( back["parts"][2].get<int>() == 2 && back["parts"][3]["x"].get<int>() == 5 ); EXPECT_EQ( back[7].get<std::string>(), std::string( "seven" ) );
	limen::record::Writer small; ext::lua::pack( sol::make_object( lua, 3 ), small ); EXPECT_EQ( small.size(), size_t(2) );
	limen::record::Writer refused;
	EXPECT_FALSE( ext::lua::pack( lua.script( "return function() end" ), refused ) );
	EXPECT_FALSE( ext::lua::pack( lua.script( "return { f = function() end }" ), refused ) );
	EXPECT_FALSE( ext::lua::pack( lua.script( "return { { { { { { { 1 } } } } } } }" ), refused ) );
	limen::record::Reader cut( writer.data().data(), 3 ); EXPECT_TRUE( ext::lua::unpack( cut, lua ).get_type() == sol::type::lua_nil ); EXPECT_FALSE( cut.ok() );
})

TEST(Record_AnEntityWhoseScriptsAllPackTheirStateIsRecordedWithIt, {
	if ( !ext::lua::enabled ) return;
	sol::state& lua = ext::lua::state;
	lua.script( "record_test_state = 2; record_test_at = 0.75; function record_test_pack() return { state = record_test_state, at = record_test_at } end; function record_test_unpack( t ) record_test_state = t.state; record_test_at = t.at end; function record_test_nothing() end" );
	limen::Object entity;
	auto& metadata = entity.getComponent<limen::LuaBehavior::State>();
	// a script ran without a pack: it cannot be unloaded
	metadata.scripts = 1;
	EXPECT_TRUE( limen::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::COMPLEX );
	// its pack returns nothing
	metadata.packs.push_back( { lua["record_test_nothing"], LUA_FUN() } );
	EXPECT_TRUE( limen::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
	// a second packs its state
	metadata.scripts = 2;
	metadata.packs.push_back( { lua["record_test_pack"], lua["record_test_unpack"] } );
	auto capture = limen::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	EXPECT_TRUE( capture.bytes.size() < size_t(40) );

	// the packed state is handed back when the entity is respawned
	lua.script( "record_test_state = 0; record_test_at = 0" );
	EXPECT_TRUE( limen::record::ready( entity ) );
	EXPECT_TRUE( limen::record::settle( entity, capture.bytes ) );
	EXPECT_TRUE( lua["record_test_state"].get<int>() == 2 ); EXPECT_NEAR( lua["record_test_at"].get<double>(), 0.75, 0.0 );
	metadata.scripts = 3;
	EXPECT_FALSE( limen::record::ready( entity ) );
	metadata.packs.clear();
	lua.script( "record_test_state = nil; record_test_at = nil; record_test_pack = nil; record_test_unpack = nil; record_test_nothing = nil" );
})
#endif

#include <limen/engine/record/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/entity.h>

// a property changed in play, a counter's value, is recorded and restored on a respawn from the same description;
// one changed back records nothing, `test Record`
TEST(Record_APropertyChangedInPlayComesBack, {
	auto& scene = limen::scene::current();
	ext::json::Value description;
	ext::json::decode( description, limen::stl::string( R"({ "name": "zz counter", "behaviors": [ "CounterBehavior" ], "metadata": { "counter": { "value": 1, "max": 10 } } })" ) );
	auto* counted = scene.loadChildPointer( description, true );
	auto* again = scene.loadChildPointer( description, true );
	EXPECT_TRUE( counted && again );
	if ( !counted || !again ) return;
	EXPECT_TRUE( limen::record::capture( *counted, counted->getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
	EXPECT_TRUE( limen::property::set( *counted, "counter.value", ext::json::Value( 7 ) ).empty() );
	const auto changed = limen::record::changedOf( *counted );
	EXPECT_TRUE( changed.size() == 1 && changed[0] == "counter.value" );
	const auto capture = limen::record::capture( *counted, counted->getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	EXPECT_TRUE( limen::record::settle( *again, capture.bytes ) );
	EXPECT_NEAR( limen::property::get( *again, "counter.value" ).as<float>( -1.0f ), 7.0f, 1.0e-5f );
	EXPECT_NEAR( limen::property::get( *again, "counter.max" ).as<float>( -1.0f ), 10.0f, 1.0e-5f ); // unchanged ones as described
	limen::property::set( *counted, "counter.value", ext::json::Value( 1 ) );
	EXPECT_TRUE( limen::record::capture( *counted, counted->getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
	counted->queueDeletion();
	again->queueDeletion();
})

#include <limen/engine/graph/graph.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/record/archive.h>
#include "../baking/behavior.h"

namespace {
	// three joints under a skinned, meshed node, instanced on a root with its own store, the root a whole file `source` its parent lists;
	// the import sets skinning and the ground margin, which are its built rig, not changes
	struct Ragged {
		limen::graph::ImportContext import;
		limen::Object root, joints[3];
		limen::description::Description file;
		explicit Ragged( const limen::stl::string& source ) {
			limen::graph::initialize( limen::graph::storeOf( import ).getComponent<limen::graph::Drawn>() );
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
			auto& model = limen::graph::ownModel( import );
			model.nodes.resize( 4 );
			resources.meshes["body"];
			model.meshes = { "body" };
			model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
			const char* names[] = { "", "shoulder", "elbow", "wrist" };
			for ( int32_t i = 1; i < 4; ++i ) {
				model.nodes[i].parent = i - 1;
				limen::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? pod::Vector3f{ 0, 0, 0 } : pod::Vector3f{ 1, 0, 0 } );
			}
			model.skins.emplace_back( "skin" );
			limen::graph::builderOf( import ).set( "graph.renderer.skinned", true ).set( "graph.rig.ground.margin", 0.25f );
			limen::graph::describe( import );
			file.source = source;
			auto& origin = root.getComponent<limen::description::Origin>();
			origin.description = &file;
			origin.fromFile = true;
			// the instance on its root by hand, its tables read as an instance's are when it enters
			auto& instance = root.getComponent<limen::graph::Instance>();
			instance.model = import.model;
			instance.hold.home = &limen::graph::storeOf( import );
			instance.hold.alive = resources.mutex;
			for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( root, i, &joints[i - 1] );
			auto& skin = resources.skins["skin"];
			skin.joints = { 1, 2, 3 };
			for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices.emplace_back( limen::matrix::inverse( limen::graph::placeOf( *import.model, i ) ) );
			limen::description::load( limen::graph::layersOf( root ), limen::graph::DrawDefaults::properties(), &root.getComponent<limen::graph::DrawDefaults>() );
			limen::description::load( limen::graph::layersOf( root ), limen::graph::LightDefaults::properties(), &root.getComponent<limen::graph::LightDefaults>() );
			limen::animator::build( root );
		}
		~Ragged() {
			for ( auto& joint : joints ) limen::physics::destroy( joint );
			for ( int32_t i = 1; i < 4; ++i ) limen::graph::setEntity( root, i, NULL );
			limen::graph::destroy( limen::graph::storeOf( import ) );
		}
		limen::Animator& animator() { return *limen::animator::of( root ); }
		size_t bodies() { size_t n = 0; for ( auto& joint : joints ) n += joint.hasComponent<pod::PhysicsBody>() ? 1 : 0; return n; }
	};
	struct HoldsUnknown {};
}

// a save keeps a root's instance tables whatever runs on it: a rig ragged in play is ragged again when the save loads into the rebuilt scene,
// the root found by its file's ID; the imported rig is not a change, `test Record`
TEST(Record_ARootRaggedAsItRunsIsRaggedAgainWhenItsSaveIsLoaded, {
	const limen::stl::string scope = "zz/records/scene.json", source = "zz/records/model.json";
	// the scene, an instance root with nothing to record, and a file it lists that loads the model
	limen::description::Description sceneFile;
	sceneFile.source = scope;
	limen::Object scene;
	scene.getComponent<limen::description::Origin>().description = &sceneFile;
	scene.getComponent<limen::graph::Instance>();
	Ragged ragged( source );
	scene.addChild( ragged.root );
	ragged.root.addBehavior( pod::Behavior{ .type = TYPE( HoldsUnknown ) } );
	const auto roots = limen::record::rootsOf( scene );
	EXPECT_EQ( roots.size(), (size_t) 2 );
	EXPECT_TRUE( roots.size() == 2 && roots[0].first == scope && roots[0].second == &scene && roots[1].first == source && roots[1].second == &ragged.root );
	EXPECT_NEAR( ragged.animator().rigging.ground.margin, 0.25f, 0.0f );
	EXPECT_TRUE( limen::record::captureRoot( ragged.root ).kind == limen::record::Kind::PRISTINE ); // imported rig and skinning are as built
	// ragged as it runs
	EXPECT_EQ( limen::property::set( ragged.root, "graph.physics.ragdoll", ext::json::Value( true ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( ragged.animator().ragdolled );
	EXPECT_TRUE( limen::record::capture( ragged.root, pod::Transform<>{} ).kind == limen::record::Kind::COMPLEX ); // a full entity record cannot hold it
	// saved: each root's record by its ID, in the file of the scene's records
	limen::stl::vector<limen::record::Entry> saved;
	for ( const auto& [ id, entity ] : roots ) {
		auto capture = limen::record::captureRoot( *entity );
		if ( capture.kind != limen::record::Kind::DIRTY ) continue;
		auto& entry = saved.emplace_back();
		entry.id = id;
		entry.name = entity->name();
		entry.bytes = std::move( capture.bytes );
	}
	EXPECT_EQ( saved.size(), (size_t) 1 );
	const auto bytes = limen::record::archive( scope, saved );
	// loaded into the rebuilt scene: each root gets its record by ID
	limen::Object again;
	again.getComponent<limen::description::Origin>().description = &sceneFile;
	again.getComponent<limen::graph::Instance>();
	Ragged loaded( source );
	again.addChild( loaded.root );
	EXPECT_FALSE( loaded.animator().ragdolled );
	limen::stl::vector<limen::record::Entry> read;
	EXPECT_TRUE( limen::record::unarchive( bytes, scope, read ) );
	size_t given = 0;
	const auto rootsAgain = limen::record::rootsOf( again );
	for ( const auto& entry : read ) for ( const auto& [ id, entity ] : rootsAgain ) {
		if ( id != entry.id ) continue;
		limen::record::apply( *entity, entry.bytes );
		given += limen::record::settle( *entity, entry.bytes ) ? 1 : 0;
	}
	EXPECT_EQ( given, (size_t) 1 );
	EXPECT_TRUE( loaded.animator().rigging.physics.ragdoll );
	EXPECT_TRUE( loaded.animator().ragdolled );
	EXPECT_EQ( loaded.bodies(), (size_t) 3 );
	EXPECT_NEAR( loaded.animator().rigging.ground.margin, 0.25f, 0.0f ); // the imported value, unchanged
	// unragged: as built, nothing recorded
	EXPECT_EQ( limen::property::set( ragged.root, "graph.physics.ragdoll", ext::json::Value( false ) ), limen::stl::string( "" ) );
	EXPECT_TRUE( limen::record::captureRoot( ragged.root ).kind == limen::record::Kind::PRISTINE );
	scene.removeChild( ragged.root );
	again.removeChild( loaded.root );
})

// a root with the baker's behavior is still recordable: its bakes are written beside its graph, `test Record`
TEST(Record_ARootThatBakesIsStillRecordable, {
	EXPECT_TRUE( limen::record::allowed( TYPE_HASH( limen::BakingBehavior::State ) ) );
	limen::Object root;
	root.addBehavior( pod::Behavior{ .type = TYPE( limen::BakingBehavior::State ) } );
	EXPECT_TRUE( limen::record::capture( root, root.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
})

#include <limen/engine/description/description.h>
#include <limen/engine/property/declared.h>
#include <limen/engine/object/payloads.h>
#include <limen/engine/asset/asset.h>
#include <limen/utils/hook/payloads.h>
#include <limen/utils/time/time.h>
#include <algorithm>

namespace {
	struct RecordQueueUnsaid { int said = 0; }; // a payload with no property table
	limen::stl::vector<limen::ObjectBehavior::State::Queued>& queueOf( limen::Object& entity ) { return entity.getComponent<limen::ObjectBehavior::State>().hooks.queue; }
}

// a hook queued with a delay is in its record: its name's text, its payload and its time left; given to another entity it runs once, when due,
// `test Record`
TEST(Record_AQueuedHookComesBackWithItsTimeLeftAndPayloadAndRunsOnce, {
	limen::Object entity, again;
	entity.setUid(); again.setUid();
	pod::payloads::sceneLoad load; load.scene = "zz scene"; load.map = "zz map";
	entity.queueHook( "test:Record.Queued.%UID%", load, 2.5f );
	const auto capture = limen::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	int ran = 0;
	limen::stl::string heard;
	again.addHook( "test:Record.Queued.%UID%", [&]( pod::payloads::sceneLoad& payload ) { ++ran; heard = payload.scene + "/" + payload.map; } );
	EXPECT_TRUE( limen::record::settle( again, capture.bytes ) );
	auto& queue = ::queueOf( again );
	EXPECT_EQ( queue.size(), size_t(1) );
	if ( queue.size() != 1 ) return;
	EXPECT_EQ( queue.front().name, limen::stl::string( "test:Record.Queued.%UID%" ) ); // its text: formatted for the entity it is given to
	EXPECT_NEAR( queue.front().timeout - limen::time::simulation::current, 2.5, 1.0e-3 );
	limen::ObjectBehavior::tick( again );
	EXPECT_EQ( ran, 0 ); // not due yet
	queue.front().timeout = limen::time::simulation::current - 1.0; // (its time come)
	limen::ObjectBehavior::tick( again );
	limen::ObjectBehavior::tick( again );
	EXPECT_EQ( ran, 1 );
	EXPECT_EQ( heard, limen::stl::string( "zz scene/zz map" ) );
})

// a queued hook whose payload has no property table cannot be said: a placed entity's record is complex for it, saying why, a spawned one's leaves
// it out; an asset's queued load is its making's, not said, `test Record`
TEST(Record_AQueuedHookWhosePayloadHasNoTableMakesItsRecordComplex, {
	limen::Object entity, loading;
	entity.queueHook( "test:Record.Unsaid", ::RecordQueueUnsaid{ 3 }, 5.0f );
	const auto capture = limen::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == limen::record::Kind::COMPLEX );
	EXPECT_TRUE( capture.why.find( "queued hook" ) != limen::stl::string::npos );
	EXPECT_TRUE( limen::record::captureSpawned( entity ).kind != limen::record::Kind::COMPLEX );
	loading.queueHook( "asset:QueueLoad.%UID%", limen::asset::Payload{}, 1.0f );
	EXPECT_TRUE( limen::record::capture( loading, loading.getComponent<pod::Transform<>>() ).kind == limen::record::Kind::PRISTINE );
})

// a record given twice queues its hooks once; one the entity queued again itself, as its making does, is not queued twice; two the same are both
// kept, `test Record`
TEST(Record_ARecordGivenTwiceQueuesNothingTwice, {
	limen::Object entity, again;
	entity.queueHook( "test:Record.Twice.%UID%", 4.0f );
	entity.queueHook( "test:Record.Twice.%UID%", 6.0f );
	pod::payloads::sceneLoad load; load.scene = "zz";
	entity.queueHook( "test:Record.TwiceToo", load, 1.0f );
	const auto capture = limen::record::captureSpawned( entity );
	again.queueHook( "test:Record.TwiceToo", load, 0.0f ); // as its making queues it
	EXPECT_TRUE( limen::record::settle( again, capture.bytes ) );
	EXPECT_EQ( ::queueOf( again ).size(), size_t(3) );
	EXPECT_TRUE( limen::record::settle( again, capture.bytes ) );
	EXPECT_EQ( ::queueOf( again ).size(), size_t(3) );
})

// what a record refers to it names by persistent ID, a placed entity's or a spawn's: given back, it names whichever entity has that ID then,
// whatever its uid (a queued hook's payload, a script's declared property); a reference to one with no ID makes a placed entity's record complex
// and a spawned one's say none, `test Record`
TEST_WHEN(Record_AReferenceIsAPersistentIdAndNamesTheEntityWithItWhenGiven, !limen::scene::scenes.empty(), {
	using Entity = pod::Resolvable<limen::Entity>;
	auto& scene = limen::scene::current();
	limen::Object* placed = NULL; // any placed by its file, not the player's
	scene.process( [&]( limen::Entity* e ) { if ( !placed && e != (limen::Entity*) &scene && !limen::record::ofPlayer( *e ) && !limen::description::spawned( *e ) && !limen::description::idOf( *e ).empty() ) placed = &e->as<limen::Object>(); } );
	ext::json::Value json;
	ext::json::decode( json, limen::stl::string( R"({ "name": "zz referred" })" ) );
	const auto spawnOne = [&]() -> limen::Object& { auto& made = scene.loadChild( json, false ).as<limen::Object>(); limen::description::spawn( made ); made.initialize(); return made; };
	auto& target = spawnOne();
	auto& holder = spawnOne();
	const auto targetId = limen::description::idOf( target );
	EXPECT_FALSE( targetId.empty() );
	// its queued hook names the spawn, its script's property the placed one
	pod::payloads::Entity named;
	named.entity = Entity{ target.uid(), &target };
	holder.queueHook( "test:Record.Refers.%UID%", named, 30.0f );
	limen::property::Declared declaring;
	declaring.table.name = "zzrefers";
	declaring.add( "zzrefers.target", "what it refers to", limen::property::Type::ENTITY, false, ext::json::Value() );
	const auto* declared = limen::property::declare( "test:zzrefers", std::move( declaring ) );
	EXPECT_TRUE( declared != nullptr );
	if ( !declared ) return;
	const auto& property = declared->table.properties[0];
	*(Entity*) property.in( limen::property::attach( holder, *declared ).object() ) = Entity{ placed ? placed->uid() : 0, placed };
	const auto capture = limen::record::captureSpawned( holder );
	EXPECT_TRUE( capture.kind == limen::record::Kind::DIRTY );
	const auto ids = limen::record::referencesOf( capture.bytes );
	EXPECT_TRUE( std::find( ids.begin(), ids.end(), targetId ) != ids.end() );
	if ( placed ) EXPECT_TRUE( std::find( ids.begin(), ids.end(), limen::description::idOf( *placed ) ) != ids.end() );
	// its reference to one made again elsewhere under another ID is to that one (a level change carries what the player holds), the rest as it was
	const auto moved = limen::record::withReferences( capture.bytes, { { targetId, "zz elsewhere#r9" } } );
	const auto movedIds = limen::record::referencesOf( moved );
	EXPECT_EQ( movedIds.size(), ids.size() );
	EXPECT_TRUE( std::find( movedIds.begin(), movedIds.end(), limen::stl::string( "zz elsewhere#r9" ) ) != movedIds.end() );
	EXPECT_TRUE( std::find( movedIds.begin(), movedIds.end(), targetId ) == movedIds.end() );
	EXPECT_TRUE( limen::record::withReferences( moved, { { "zz elsewhere#r9", targetId } } ) == capture.bytes );
	// the spawn made again from what a save keeps: another uid, the same ID
	limen::description::Spawn kept;
	EXPECT_TRUE( limen::description::spawnOf( target, kept ) );
	const size_t was = target.uid();
	target.queueDeletion();
	auto* remade = limen::description::respawn( scene, kept );
	EXPECT_TRUE( remade != nullptr );
	if ( remade ) {
		EXPECT_TRUE( remade->uid() != was );
		EXPECT_EQ( limen::description::idOf( *remade ), targetId );
		// given to another: both name the entities with those IDs now
		auto& again = scene.loadChild( json, true ).as<limen::Object>();
		limen::property::attach( again, *declared );
		EXPECT_TRUE( limen::record::settle( again, capture.bytes ) );
		const auto& queue = ::queueOf( again );
		EXPECT_EQ( queue.size(), size_t(1) );
		if ( queue.size() == 1 ) {
			EXPECT_TRUE( queue.front().userdata.is<pod::payloads::Entity>() );
			if ( queue.front().userdata.is<pod::payloads::Entity>() ) EXPECT_EQ( queue.front().userdata.get<pod::payloads::Entity>().entity.uid, remade->uid() );
		}
		auto* values = limen::property::declarationsOf( again ) ? limen::property::declarationsOf( again )->find( *declared ) : nullptr;
		EXPECT_TRUE( values != nullptr );
		if ( values && placed ) EXPECT_EQ( ( (const Entity*) property.in( values->object() ) )->uid, placed->uid() );
		again.queueDeletion();
		remade->queueDeletion();
	}
	// one with no ID: made by code, not spawned
	auto& anonymous = scene.loadChild( json, true ).as<limen::Object>();
	auto& placedHolder = scene.loadChild( json, true ).as<limen::Object>();
	named.entity = Entity{ anonymous.uid(), &anonymous };
	placedHolder.queueHook( "test:Record.Refers.%UID%", named, 30.0f );
	const auto unsaid = limen::record::capture( placedHolder, placedHolder.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( unsaid.kind == limen::record::Kind::COMPLEX );
	EXPECT_TRUE( unsaid.why.find( "no persistent ID" ) != limen::stl::string::npos );
	const auto spawned = limen::record::captureSpawned( placedHolder );
	EXPECT_TRUE( spawned.kind == limen::record::Kind::DIRTY && limen::record::referencesOf( spawned.bytes ).empty() );
	for ( auto* each : { &holder, &anonymous, &placedHolder } ) each->queueDeletion();
})
