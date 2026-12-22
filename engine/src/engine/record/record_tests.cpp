// a record's encoding, `test Record`
#include <uf/engine/record/record.h>
#include <uf/utils/tests/tests.h>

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
	uf::record::Writer writer;
	const uint64_t unsigned_[] = { 0, 1, 127, 128, 16383, 16384, 0xFFFFFFFFull, 0x100000000ull, std::numeric_limits<uint64_t>::max() };
	const int64_t signed_[] = { 0, 1, -1, 63, -64, 64, -65, std::numeric_limits<int64_t>::max(), std::numeric_limits<int64_t>::min() };
	for ( auto v : unsigned_ ) writer.varint( v );
	for ( auto v : signed_ ) writer.zigzag( v );
	writer.u8( 200 ); writer.u16( 51000 ); writer.u32( 4000000000u ); writer.u64( 0x0123456789ABCDEFull );

	uf::record::Reader reader( writer.data() );
	for ( auto v : unsigned_ ) EXPECT_TRUE( reader.varint() == v );
	for ( auto v : signed_ ) EXPECT_TRUE( reader.zigzag() == v );
	EXPECT_EQ( int( reader.u8() ), 200 ); EXPECT_EQ( int( reader.u16() ), 51000 ); EXPECT_TRUE( reader.u32() == 4000000000u ); EXPECT_TRUE( reader.u64() == 0x0123456789ABCDEFull );
	EXPECT_TRUE( reader.ok() ); EXPECT_EQ( reader.remaining(), size_t(0) );
	uf::record::Writer small; small.varint( 100 ); small.zigzag( -3 ); small.zigzag( 5 );
	EXPECT_EQ( small.size(), size_t(3) );
})

TEST(Record_FloatsStringsAndPositionsAreReadBackAsTheyWere, {
	uf::record::Writer writer;
	writer.f32( 1.5f ); writer.f32( -0.0f ); writer.f64( 3.141592653589793 ); writer.string( "door_12" ); writer.string( "" ); writer.vec3( { 1.0f, -2.5f, 1.0e-6f } );
	writer.quantized( 0.5f, 1.0f / 128 ); writer.quantized( -0.01f, 1.0f / 128 ); writer.quantized( 0.0f, 1.0f / 128 );
	uf::record::Reader reader( writer.data() );
	EXPECT_NEAR( reader.f32(), 1.5f, 0.0f ); EXPECT_TRUE( std::signbit( reader.f32() ) ); EXPECT_TRUE( reader.f64() == 3.141592653589793 );
	EXPECT_EQ( reader.string(), uf::stl::string( "door_12" ) ); EXPECT_EQ( reader.string(), uf::stl::string( "" ) );
	const auto p = reader.vec3(); EXPECT_TRUE( p.x == 1.0f && p.y == -2.5f && p.z == 1.0e-6f );
	EXPECT_NEAR( reader.quantized( 1.0f / 128 ), 0.5f, 1.0f / 256 ); EXPECT_NEAR( reader.quantized( 1.0f / 128 ), -0.01f, 1.0f / 256 ); EXPECT_NEAR( reader.quantized( 1.0f / 128 ), 0.0f, 0.0f );
	EXPECT_TRUE( reader.ok() );
	uf::record::Writer rest; rest.quantized( 0.001f, 1.0f / 128 );
	EXPECT_EQ( rest.size(), size_t(1) );
})

TEST(Record_AReaderThatRunsPastTheEndIsNotOkAndReadsZerosAfterIt, {
	uf::record::Writer writer; writer.u16( 7 ); writer.varint( 300 );
	uf::record::Reader reader( writer.data() );
	EXPECT_EQ( int( reader.u16() ), 7 ); EXPECT_TRUE( reader.ok() );
	EXPECT_TRUE( reader.u64() == 0 ); // not enough left
	EXPECT_FALSE( reader.ok() );
	EXPECT_TRUE( reader.varint() == 0 && reader.u32() == 0 && reader.f32() == 0.0f && reader.string().empty() ); // and stays so
	EXPECT_FALSE( reader.ok() );
	// a string whose length overruns the data, and a varint that does not end
	uf::record::Writer lying; lying.varint( 1000 ); lying.u8( 1 );
	uf::record::Reader liar( lying.data() ); EXPECT_TRUE( liar.string().empty() ); EXPECT_FALSE( liar.ok() );
	const uint8_t endless[12] = { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 };
	uf::record::Reader unending( endless, sizeof(endless) ); unending.varint(); EXPECT_FALSE( unending.ok() );
	uf::record::Reader nothing; EXPECT_TRUE( nothing.u8() == 0 ); EXPECT_FALSE( nothing.ok() );
})

TEST(Record_AnOrientationIsSixBytesAndComesBackWithinAThousandthOfAComponent, {
	// the axes, the half turns, one with the largest component negative, and a spread of the rest
	uf::stl::vector<pod::Quaternion<float>> cases = {
		{ 0, 0, 0, 1 }, { 0, 0, 0, -1 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, unit( 1, 1, 1, 1 ), unit( -1, 1, -1, 1 ), unit( 0.1f, -0.9f, 0.2f, -0.3f ), unit( 0.5f, 0.5f, 0.5f, -0.5f ), unit( 0.0f, 0.7071f, 0.0f, 0.7071f ) };
	for ( int i = 0; i < 300; ++i ) cases.push_back( unit( std::sin( i * 1.3f ), std::cos( i * 2.1f ), std::sin( i * 0.7f + 1.0f ), std::cos( i * 0.31f ) ) );
	float worst = 0.0f;
	for ( auto& q : cases ) {
		uf::record::Writer writer; writer.quat( q );
		EXPECT_EQ( writer.size(), size_t(6) );
		uf::record::Reader reader( writer.data() );
		const auto back = reader.quat();
		EXPECT_TRUE( reader.ok() );
		worst = std::max( worst, apart( q, back ) );
		const float length = std::sqrt( back.x * back.x + back.y * back.y + back.z * back.z + back.w * back.w );
		EXPECT_NEAR( length, 1.0f, 2.0e-4f );
	}
	EXPECT_TRUE( worst < 1.0e-3f );
	// q and -q are one rotation and encode the same
	uf::record::Writer a, b; a.quat( unit( 0.2f, 0.4f, -0.6f, 0.3f ) ); b.quat( unit( -0.2f, -0.4f, 0.6f, -0.3f ) );
	EXPECT_TRUE( a.data() == b.data() );
	uf::record::Writer big; big.quat( pod::Quaternion<float>{ 0, 0, 0, 5 } ); uf::record::Reader bigger( big.data() ); EXPECT_NEAR( bigger.quat().w, 1.0f, 1.0e-6f );
	uf::record::Writer none; none.quat( pod::Quaternion<float>{ 0, 0, 0, 0 } ); uf::record::Reader nothing( none.data() ); EXPECT_NEAR( nothing.quat().w, 1.0f, 1.0e-6f );
})

TEST(Record_AWindowIsASectionThatAReaderGoesPastWhateverIsReadOfIt, {
	uf::record::Writer writer;
	writer.u8( 1 ); writer.varint( 5 ); writer.u8( 10 ); writer.u8( 11 ); writer.u8( 12 ); writer.u8( 13 ); writer.u8( 14 ); writer.u8( 99 );
	uf::record::Reader reader( writer.data() );
	EXPECT_EQ( int( reader.u8() ), 1 );
	auto section = reader.window( (size_t) reader.varint() );
	EXPECT_EQ( section.remaining(), size_t(5) );
	EXPECT_EQ( int( section.u8() ), 10 ); // reads some of it: not all
	EXPECT_EQ( int( reader.u8() ), 99 ); EXPECT_TRUE( reader.ok() ); // the reader is past it all the same
	auto past = reader.window( 4 ); EXPECT_FALSE( reader.ok() ); EXPECT_TRUE( past.u8() == 0 );
})

// an entity's record, `test Record`
#include <uf/engine/record/entity.h>
#include <uf/engine/object/behaviors/lua.h>
#include <uf/ext/lua/record.h>
#include <uf/utils/math/physics.h>

namespace {
	pod::Transform<> at( float x, float y, float z ) {
		pod::Transform<> transform;
		transform.position = { x, y, z };
		return transform;
	}
	struct NoStateKnown {};
}

TEST(Record_AnEntityThatIsWhereItsMapPutItAndRunsNothingIsPristineAndNothingIsKept, {
	uf::Object entity;
	entity.getComponent<pod::Transform<>>() = at( 1, 2, 3 );
	auto capture = uf::record::capture( entity, at( 1, 2, 3 ) );
	EXPECT_TRUE( capture.kind == uf::record::Kind::PRISTINE );
	EXPECT_TRUE( capture.bytes.empty() );
	entity.getComponent<pod::Transform<>>() = at( 1.0005f, 2, 3 );
	EXPECT_TRUE( uf::record::capture( entity, at( 1, 2, 3 ) ).kind == uf::record::Kind::PRISTINE );
})

TEST(Record_AnEntityThatHasMovedIsDirtyAndItsRecordPutsItBackWithinWhatIsKept, {
	uf::Object entity, again;
	auto& transform = entity.getComponent<pod::Transform<>>();
	transform = at( 10.25f, -3.5f, 7.125f );
	transform.orientation = unit( 0.1f, 0.7f, -0.2f, 0.6f );
	transform.scale = { 1, 2, 1 };
	auto capture = uf::record::capture( entity, at( 0, 0, 0 ) );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_EQ( capture.bytes.size(), size_t(32) );

	again.getComponent<pod::Transform<>>() = at( 0, 0, 0 );
	EXPECT_TRUE( uf::record::apply( again, capture.bytes ) );
	auto& back = again.getComponent<pod::Transform<>>();
	EXPECT_TRUE( back.position.x == 10.25f && back.position.y == -3.5f && back.position.z == 7.125f );
	EXPECT_TRUE( apart( back.orientation, transform.orientation ) < 1.0e-3f );
	EXPECT_NEAR( back.scale.y, 2.0f, 0.0f );
	uf::stl::vector<uint8_t> cut( capture.bytes.begin(), capture.bytes.begin() + 10 );
	EXPECT_FALSE( uf::record::apply( again, cut ) );
	EXPECT_FALSE( uf::record::apply( again, {} ) );
	auto first = capture.bytes;
	first[0] = 1; // the first version's: refused
	EXPECT_FALSE( uf::record::apply( again, first ) );
})

TEST(Record_ABodyThatMovesIsKeptByHowFastAndASleepingOneIsNot, {
	pod::World world;
	uf::Object entity, again;
	auto& body = uf::physics::create( world, entity, 1.0f );
	uf::physics::initialize( body, pod::Sphere{ 0.5f } );
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE ); // at rest
	body.velocity = { 1.5f, -0.25f, 0.0f }; body.angularVelocity = { 0.0f, 3.0f, 0.0f };
	auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_TRUE( capture.bytes.size() <= size_t(12) );

	auto& other = uf::physics::create( world, again, 1.0f );
	uf::physics::initialize( other, pod::Sphere{ 0.5f } );
	EXPECT_TRUE( uf::record::apply( again, capture.bytes ) );
	EXPECT_NEAR( other.velocity.x, 1.5f, 1.0f / 128 ); EXPECT_NEAR( other.velocity.y, -0.25f, 1.0f / 128 ); EXPECT_NEAR( other.angularVelocity.y, 3.0f, 1.0f / 256 );
	uf::physics::destroy( entity ); uf::physics::destroy( again );
})

TEST(Record_AnEntityThatRunsABehaviorNotAllowedAsStatelessIsComplexUntilItIs, {
	uf::Object entity;
	entity.addBehavior( pod::Behavior{ .type = TYPE( NoStateKnown ) } );
	auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::COMPLEX );
	EXPECT_FALSE( capture.why.empty() );
	uf::record::allow( TYPE_HASH( NoStateKnown ) );
	EXPECT_TRUE( uf::record::allowed( TYPE_HASH( NoStateKnown ) ) );
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	uf::record::disallow( TYPE_HASH( NoStateKnown ) ); // the set is process-wide: a second run would start allowed
})

// one the game spawns (a save's player): where it is is said wherever it is, and a behavior that says nothing leaves it out rather than refusing it
TEST(Record_ASpawnedEntityIsSaidWhereverItIsWhateverItRuns, {
	uf::Object entity, again;
	entity.addBehavior( pod::Behavior{ .type = TYPE( NoStateKnown ) } );
	entity.getComponent<pod::Transform<>>() = at( 0, 0, 0 );
	auto capture = uf::record::captureSpawned( entity );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY ); // at the origin, unturned: still said
	entity.getComponent<pod::Transform<>>() = at( 4, 5, -6 );
	capture = uf::record::captureSpawned( entity );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	again.getComponent<pod::Transform<>>() = at( 0, 1, 10 );
	EXPECT_TRUE( uf::record::apply( again, capture.bytes ) );
	const auto& back = again.getComponent<pod::Transform<>>().position;
	EXPECT_TRUE( back.x == 4.0f && back.y == 5.0f && back.z == -6.0f );
	EXPECT_TRUE( uf::record::capture( entity, at( 4, 5, -6 ) ).kind == uf::record::Kind::COMPLEX ); // a placed one with it is not
})

#if UF_USE_LUA
TEST(Record_ATableOfAScriptIsReadBackAsItWasAndWhatIsNotAValueIsRefused, {
	sol::state lua;
	lua.open_libraries( sol::lib::base );
	sol::table table = lua.script( "return { open = true, at = 0.25, count = 3, name = 'door', parts = { 1, 2, { x = 5 } }, [7] = 'seven' }" );
	uf::record::Writer writer;
	EXPECT_TRUE( ext::lua::pack( table, writer ) );
	uf::record::Reader reader( writer.data() );
	sol::table back = ext::lua::unpack( reader, lua );
	EXPECT_TRUE( reader.ok() && reader.remaining() == 0 );
	EXPECT_TRUE( back["open"].get<bool>() ); EXPECT_NEAR( back["at"].get<double>(), 0.25, 0.0 ); EXPECT_TRUE( back["count"].get<int>() == 3 ); EXPECT_EQ( back["name"].get<std::string>(), std::string( "door" ) );
	EXPECT_TRUE( back["parts"][2].get<int>() == 2 && back["parts"][3]["x"].get<int>() == 5 ); EXPECT_EQ( back[7].get<std::string>(), std::string( "seven" ) );
	uf::record::Writer small; ext::lua::pack( sol::make_object( lua, 3 ), small ); EXPECT_EQ( small.size(), size_t(2) );
	uf::record::Writer refused;
	EXPECT_FALSE( ext::lua::pack( lua.script( "return function() end" ), refused ) );
	EXPECT_FALSE( ext::lua::pack( lua.script( "return { f = function() end }" ), refused ) );
	EXPECT_FALSE( ext::lua::pack( lua.script( "return { { { { { { { 1 } } } } } } }" ), refused ) );
	uf::record::Reader cut( writer.data().data(), 3 ); EXPECT_TRUE( ext::lua::unpack( cut, lua ).get_type() == sol::type::lua_nil ); EXPECT_FALSE( cut.ok() );
})

TEST(Record_AnEntityWhoseScriptsAllPackTheirStateIsRecordedWithIt, {
	if ( !ext::lua::enabled ) return;
	sol::state& lua = ext::lua::state;
	lua.script( "record_test_state = 2; record_test_at = 0.75; function record_test_pack() return { state = record_test_state, at = record_test_at } end; function record_test_unpack( t ) record_test_state = t.state; record_test_at = t.at end; function record_test_nothing() end" );
	uf::Object entity;
	auto& metadata = entity.getComponent<uf::LuaBehavior::Metadata>();
	// a script ran without a pack: it cannot be unloaded
	metadata.scripts = 1;
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::COMPLEX );
	// its pack returns nothing
	metadata.packs.push_back( { lua["record_test_nothing"], LUA_FUN() } );
	EXPECT_TRUE( uf::record::capture( entity, entity.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	// a second packs its state
	metadata.scripts = 2;
	metadata.packs.push_back( { lua["record_test_pack"], lua["record_test_unpack"] } );
	auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_TRUE( capture.bytes.size() < size_t(40) );

	// the packed state is handed back when the entity is respawned
	lua.script( "record_test_state = 0; record_test_at = 0" );
	EXPECT_TRUE( uf::record::ready( entity ) );
	EXPECT_TRUE( uf::record::settle( entity, capture.bytes ) );
	EXPECT_TRUE( lua["record_test_state"].get<int>() == 2 ); EXPECT_NEAR( lua["record_test_at"].get<double>(), 0.75, 0.0 );
	metadata.scripts = 3;
	EXPECT_FALSE( uf::record::ready( entity ) );
	metadata.packs.clear();
	lua.script( "record_test_state = nil; record_test_at = nil; record_test_pack = nil; record_test_unpack = nil; record_test_nothing = nil" );
})
#endif

#include <uf/engine/record/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/entity.h>

// a property changed in play, a counter's value, is recorded and restored on a respawn from the same description;
// one changed back records nothing, `test Record`
TEST(Record_APropertyChangedInPlayComesBack, {
	auto& scene = uf::scene::getCurrentScene();
	uf::Serializer description;
	description.deserialize( uf::stl::string( R"({ "name": "zz counter", "behaviors": [ "CounterBehavior" ], "metadata": { "counter": { "value": 1, "max": 10 } } })" ) );
	auto* counted = scene.loadChildPointer( description, true );
	auto* again = scene.loadChildPointer( description, true );
	EXPECT_TRUE( counted && again );
	if ( !counted || !again ) return;
	EXPECT_TRUE( uf::record::capture( *counted, counted->getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	EXPECT_TRUE( uf::property::set( *counted, "counter.value", ext::json::Value( 7 ) ).empty() );
	const auto changed = uf::record::changedOf( *counted );
	EXPECT_TRUE( changed.size() == 1 && changed[0] == "counter.value" );
	const auto capture = uf::record::capture( *counted, counted->getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	EXPECT_TRUE( uf::record::settle( *again, capture.bytes ) );
	EXPECT_NEAR( uf::property::get( *again, "counter.value" ).as<float>( -1.0f ), 7.0f, 1.0e-5f );
	EXPECT_NEAR( uf::property::get( *again, "counter.max" ).as<float>( -1.0f ), 10.0f, 1.0e-5f ); // unchanged ones as described
	uf::property::set( *counted, "counter.value", ext::json::Value( 1 ) );
	EXPECT_TRUE( uf::record::capture( *counted, counted->getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	counted->queueDeletion();
	again->queueDeletion();
})

#include <uf/engine/graph/graph.h>
#include <uf/engine/animation/animator.h>
#include <uf/engine/record/archive.h>
#include "../ext/baking/behavior.h"

namespace {
	// three joints under a skinned, meshed node, instanced on a root with its own store, the root a whole file `source` its parent lists;
	// the import sets skinning and the ground margin, which are its built rig, not changes
	struct Ragged {
		uf::graph::ImportContext import;
		uf::Object root, joints[3];
		uf::description::Description file;
		explicit Ragged( const uf::stl::string& source ) {
			uf::graph::initialize( uf::graph::storeOf( import ).getComponent<uf::graph::Drawn>() );
			auto& resources = uf::graph::ofHolder<uf::graph::Resources>( import );
			auto& model = uf::graph::ownModel( import );
			model.nodes.resize( 4 );
			resources.meshes["body"];
			model.meshes = { "body" };
			model.nodes[0].skin = 0; model.nodes[0].mesh = 0;
			const char* names[] = { "", "shoulder", "elbow", "wrist" };
			for ( int32_t i = 1; i < 4; ++i ) {
				model.nodes[i].parent = i - 1;
				uf::graph::builderOf( import, i ).name( names[i] ).position( i == 1 ? pod::Vector3f{ 0, 0, 0 } : pod::Vector3f{ 1, 0, 0 } );
			}
			model.skins.emplace_back( "skin" );
			uf::graph::builderOf( import ).set( "graph.renderer.skinned", true ).set( "graph.rig.ground.margin", 0.25f );
			uf::graph::describe( import );
			file.source = source;
			auto& origin = root.getComponent<uf::description::Origin>();
			origin.description = &file;
			origin.fromFile = true;
			// the instance on its root by hand, its tables read as an instance's are when it enters
			auto& instance = root.getComponent<uf::graph::Instance>();
			instance.model = import.model;
			instance.hold.home = &uf::graph::storeOf( import );
			instance.hold.alive = resources.mutex;
			for ( int32_t i = 1; i < 4; ++i ) uf::graph::setEntity( root, i, &joints[i - 1] );
			auto& skin = resources.skins["skin"];
			skin.joints = { 1, 2, 3 };
			for ( int32_t i = 1; i < 4; ++i ) skin.inverseBindMatrices.emplace_back( uf::matrix::inverse( uf::graph::placeOf( *import.model, i ) ) );
			uf::description::load( uf::graph::layersOf( root ), uf::graph::DrawDefaults::properties(), &root.getComponent<uf::graph::DrawDefaults>() );
			uf::description::load( uf::graph::layersOf( root ), uf::graph::LightDefaults::properties(), &root.getComponent<uf::graph::LightDefaults>() );
			uf::animator::build( root );
		}
		~Ragged() {
			for ( auto& joint : joints ) uf::physics::destroy( joint );
			for ( int32_t i = 1; i < 4; ++i ) uf::graph::setEntity( root, i, NULL );
			uf::graph::destroy( uf::graph::storeOf( import ) );
		}
		uf::Animator& animator() { return *uf::animator::of( root ); }
		size_t bodies() { size_t n = 0; for ( auto& joint : joints ) n += joint.hasComponent<pod::PhysicsBody>() ? 1 : 0; return n; }
	};
	struct HoldsUnknown {};
}

// a save keeps a root's instance tables whatever runs on it: a rig ragged in play is ragged again when the save loads into the rebuilt scene,
// the root found by its file's ID; the imported rig is not a change, `test Record`
TEST(Record_ARootRaggedAsItRunsIsRaggedAgainWhenItsSaveIsLoaded, {
	const uf::stl::string scope = "zz/records/scene.json", source = "zz/records/model.json";
	// the scene, an instance root with nothing to record, and a file it lists that loads the model
	uf::description::Description sceneFile;
	sceneFile.source = scope;
	uf::Object scene;
	scene.getComponent<uf::description::Origin>().description = &sceneFile;
	scene.getComponent<uf::graph::Instance>();
	Ragged ragged( source );
	scene.addChild( ragged.root );
	ragged.root.addBehavior( pod::Behavior{ .type = TYPE( HoldsUnknown ) } );
	const auto roots = uf::record::rootsOf( scene );
	EXPECT_EQ( roots.size(), (size_t) 2 );
	EXPECT_TRUE( roots.size() == 2 && roots[0].first == scope && roots[0].second == &scene && roots[1].first == source && roots[1].second == &ragged.root );
	EXPECT_NEAR( ragged.animator().rigging.ground.margin, 0.25f, 0.0f );
	EXPECT_TRUE( uf::record::captureRoot( ragged.root ).kind == uf::record::Kind::PRISTINE ); // imported rig and skinning are as built
	// ragged as it runs
	EXPECT_EQ( uf::property::set( ragged.root, "graph.physics.ragdoll", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( ragged.animator().ragdolled );
	EXPECT_TRUE( uf::record::capture( ragged.root, pod::Transform<>{} ).kind == uf::record::Kind::COMPLEX ); // a full entity record cannot hold it
	// saved: each root's record by its ID, in the file of the scene's records
	uf::stl::vector<uf::record::Entry> saved;
	for ( const auto& [ id, entity ] : roots ) {
		auto capture = uf::record::captureRoot( *entity );
		if ( capture.kind != uf::record::Kind::DIRTY ) continue;
		auto& entry = saved.emplace_back();
		entry.id = id;
		entry.name = entity->getName();
		entry.bytes = std::move( capture.bytes );
	}
	EXPECT_EQ( saved.size(), (size_t) 1 );
	const auto bytes = uf::record::archive( scope, saved );
	// loaded into the rebuilt scene: each root gets its record by ID
	uf::Object again;
	again.getComponent<uf::description::Origin>().description = &sceneFile;
	again.getComponent<uf::graph::Instance>();
	Ragged loaded( source );
	again.addChild( loaded.root );
	EXPECT_FALSE( loaded.animator().ragdolled );
	uf::stl::vector<uf::record::Entry> read;
	EXPECT_TRUE( uf::record::unarchive( bytes, scope, read ) );
	size_t given = 0;
	const auto rootsAgain = uf::record::rootsOf( again );
	for ( const auto& entry : read ) for ( const auto& [ id, entity ] : rootsAgain ) {
		if ( id != entry.id ) continue;
		uf::record::apply( *entity, entry.bytes );
		given += uf::record::settle( *entity, entry.bytes ) ? 1 : 0;
	}
	EXPECT_EQ( given, (size_t) 1 );
	EXPECT_TRUE( loaded.animator().rigging.physics.ragdoll );
	EXPECT_TRUE( loaded.animator().ragdolled );
	EXPECT_EQ( loaded.bodies(), (size_t) 3 );
	EXPECT_NEAR( loaded.animator().rigging.ground.margin, 0.25f, 0.0f ); // the imported value, unchanged
	// unragged: as built, nothing recorded
	EXPECT_EQ( uf::property::set( ragged.root, "graph.physics.ragdoll", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::record::captureRoot( ragged.root ).kind == uf::record::Kind::PRISTINE );
	scene.removeChild( ragged.root );
	again.removeChild( loaded.root );
})

// a root with the baker's behavior is still recordable: its bakes are written beside its graph, `test Record`
TEST(Record_ARootThatBakesIsStillRecordable, {
	EXPECT_TRUE( uf::record::allowed( TYPE_HASH( ext::BakingBehavior::Metadata ) ) );
	uf::Object root;
	root.addBehavior( pod::Behavior{ .type = TYPE( ext::BakingBehavior::Metadata ) } );
	EXPECT_TRUE( uf::record::capture( root, root.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
})

#include <uf/engine/description/description.h>
#include <uf/engine/property/declared.h>
#include <uf/engine/object/payloads.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/hook/payloads.h>
#include <uf/utils/time/time.h>
#include <algorithm>

namespace {
	struct RecordQueueUnsaid { int said = 0; }; // a payload with no property table
	uf::stl::vector<uf::ObjectBehavior::Metadata::Queued>& queueOf( uf::Object& entity ) { return entity.getComponent<uf::ObjectBehavior::Metadata>().hooks.queue; }
}

// a hook queued with a delay is in its record: its name's text, its payload and its time left; given to another entity it runs once, when due,
// `test Record`
TEST(Record_AQueuedHookComesBackWithItsTimeLeftAndPayloadAndRunsOnce, {
	uf::Object entity, again;
	entity.setUid(); again.setUid();
	pod::payloads::sceneLoad load; load.scene = "zz scene"; load.map = "zz map";
	entity.queueHook( "test:Record.Queued.%UID%", load, 2.5f );
	const auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	int ran = 0;
	uf::stl::string heard;
	again.addHook( "test:Record.Queued.%UID%", [&]( pod::payloads::sceneLoad& payload ) { ++ran; heard = payload.scene + "/" + payload.map; } );
	EXPECT_TRUE( uf::record::settle( again, capture.bytes ) );
	auto& queue = ::queueOf( again );
	EXPECT_EQ( queue.size(), size_t(1) );
	if ( queue.size() != 1 ) return;
	EXPECT_EQ( queue.front().name, uf::stl::string( "test:Record.Queued.%UID%" ) ); // its text: formatted for the entity it is given to
	EXPECT_NEAR( queue.front().timeout - uf::time::simulation::current, 2.5, 1.0e-3 );
	uf::ObjectBehavior::tick( again );
	EXPECT_EQ( ran, 0 ); // not due yet
	queue.front().timeout = uf::time::simulation::current - 1.0; // (its time come)
	uf::ObjectBehavior::tick( again );
	uf::ObjectBehavior::tick( again );
	EXPECT_EQ( ran, 1 );
	EXPECT_EQ( heard, uf::stl::string( "zz scene/zz map" ) );
})

// a queued hook whose payload has no property table cannot be said: a placed entity's record is complex for it, saying why, a spawned one's leaves
// it out; an asset's queued load is its making's, not said, `test Record`
TEST(Record_AQueuedHookWhosePayloadHasNoTableMakesItsRecordComplex, {
	uf::Object entity, loading;
	entity.queueHook( "test:Record.Unsaid", ::RecordQueueUnsaid{ 3 }, 5.0f );
	const auto capture = uf::record::capture( entity, entity.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( capture.kind == uf::record::Kind::COMPLEX );
	EXPECT_TRUE( capture.why.find( "queued hook" ) != uf::stl::string::npos );
	EXPECT_TRUE( uf::record::captureSpawned( entity ).kind != uf::record::Kind::COMPLEX );
	loading.queueHook( "asset:QueueLoad.%UID%", uf::asset::Payload{}, 1.0f );
	EXPECT_TRUE( uf::record::capture( loading, loading.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
})

// a record given twice queues its hooks once; one the entity queued again itself, as its making does, is not queued twice; two the same are both
// kept, `test Record`
TEST(Record_ARecordGivenTwiceQueuesNothingTwice, {
	uf::Object entity, again;
	entity.queueHook( "test:Record.Twice.%UID%", 4.0f );
	entity.queueHook( "test:Record.Twice.%UID%", 6.0f );
	pod::payloads::sceneLoad load; load.scene = "zz";
	entity.queueHook( "test:Record.TwiceToo", load, 1.0f );
	const auto capture = uf::record::captureSpawned( entity );
	again.queueHook( "test:Record.TwiceToo", load, 0.0f ); // as its making queues it
	EXPECT_TRUE( uf::record::settle( again, capture.bytes ) );
	EXPECT_EQ( ::queueOf( again ).size(), size_t(3) );
	EXPECT_TRUE( uf::record::settle( again, capture.bytes ) );
	EXPECT_EQ( ::queueOf( again ).size(), size_t(3) );
})

// what a record refers to it names by persistent ID, a placed entity's or a spawn's: given back, it names whichever entity has that ID then,
// whatever its uid (a queued hook's payload, a script's declared property); a reference to one with no ID makes a placed entity's record complex
// and a spawned one's say none, `test Record`
TEST_WHEN(Record_AReferenceIsAPersistentIdAndNamesTheEntityWithItWhenGiven, !uf::scene::scenes.empty(), {
	using Entity = pod::Resolvable<uf::Entity>;
	auto& scene = uf::scene::getCurrentScene();
	uf::Object* placed = NULL; // any placed by its file, not the player's
	scene.process( [&]( uf::Entity* e ) { if ( !placed && e != (uf::Entity*) &scene && !uf::record::ofPlayer( *e ) && !uf::description::spawned( *e ) && !uf::description::idOf( *e ).empty() ) placed = &e->as<uf::Object>(); } );
	uf::Serializer json;
	json.deserialize( uf::stl::string( R"({ "name": "zz referred" })" ) );
	const auto spawnOne = [&]() -> uf::Object& { auto& made = scene.loadChild( json, false ).as<uf::Object>(); uf::description::spawn( made ); made.initialize(); return made; };
	auto& target = spawnOne();
	auto& holder = spawnOne();
	const auto targetId = uf::description::idOf( target );
	EXPECT_FALSE( targetId.empty() );
	// its queued hook names the spawn, its script's property the placed one
	pod::payloads::Entity named;
	named.entity = Entity{ target.getUid(), &target };
	holder.queueHook( "test:Record.Refers.%UID%", named, 30.0f );
	uf::property::Declared declaring;
	declaring.table.name = "zzrefers";
	declaring.add( "zzrefers.target", "what it refers to", uf::property::Type::ENTITY, false, ext::json::Value() );
	const auto* declared = uf::property::declare( "test:zzrefers", std::move( declaring ) );
	EXPECT_TRUE( declared != nullptr );
	if ( !declared ) return;
	const auto& property = declared->table.properties[0];
	*(Entity*) property.in( uf::property::attach( holder, *declared ).object() ) = Entity{ placed ? placed->getUid() : 0, placed };
	const auto capture = uf::record::captureSpawned( holder );
	EXPECT_TRUE( capture.kind == uf::record::Kind::DIRTY );
	const auto ids = uf::record::referencesOf( capture.bytes );
	EXPECT_TRUE( std::find( ids.begin(), ids.end(), targetId ) != ids.end() );
	if ( placed ) EXPECT_TRUE( std::find( ids.begin(), ids.end(), uf::description::idOf( *placed ) ) != ids.end() );
	// the spawn made again from what a save keeps: another uid, the same ID
	uf::description::Spawn kept;
	EXPECT_TRUE( uf::description::spawnOf( target, kept ) );
	const size_t was = target.getUid();
	target.queueDeletion();
	auto* remade = uf::description::respawn( scene, kept );
	EXPECT_TRUE( remade != nullptr );
	if ( remade ) {
		EXPECT_TRUE( remade->getUid() != was );
		EXPECT_EQ( uf::description::idOf( *remade ), targetId );
		// given to another: both name the entities with those IDs now
		auto& again = scene.loadChild( json, true ).as<uf::Object>();
		uf::property::attach( again, *declared );
		EXPECT_TRUE( uf::record::settle( again, capture.bytes ) );
		const auto& queue = ::queueOf( again );
		EXPECT_EQ( queue.size(), size_t(1) );
		if ( queue.size() == 1 ) {
			EXPECT_TRUE( queue.front().userdata.is<pod::payloads::Entity>() );
			if ( queue.front().userdata.is<pod::payloads::Entity>() ) EXPECT_EQ( queue.front().userdata.get<pod::payloads::Entity>().entity.uid, remade->getUid() );
		}
		auto* values = uf::property::declarationsOf( again ) ? uf::property::declarationsOf( again )->find( *declared ) : nullptr;
		EXPECT_TRUE( values != nullptr );
		if ( values && placed ) EXPECT_EQ( ( (const Entity*) property.in( values->object() ) )->uid, placed->getUid() );
		again.queueDeletion();
		remade->queueDeletion();
	}
	// one with no ID: made by code, not spawned
	auto& anonymous = scene.loadChild( json, true ).as<uf::Object>();
	auto& placedHolder = scene.loadChild( json, true ).as<uf::Object>();
	named.entity = Entity{ anonymous.getUid(), &anonymous };
	placedHolder.queueHook( "test:Record.Refers.%UID%", named, 30.0f );
	const auto unsaid = uf::record::capture( placedHolder, placedHolder.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( unsaid.kind == uf::record::Kind::COMPLEX );
	EXPECT_TRUE( unsaid.why.find( "no persistent ID" ) != uf::stl::string::npos );
	const auto spawned = uf::record::captureSpawned( placedHolder );
	EXPECT_TRUE( spawned.kind == uf::record::Kind::DIRTY && uf::record::referencesOf( spawned.bytes ).empty() );
	for ( auto* each : { &holder, &anonymous, &placedHolder } ) each->queueDeletion();
})
