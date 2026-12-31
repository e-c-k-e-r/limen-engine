// what a Dark Engine file is read as (`test Lgs`), model ones need the game's files mounted from the config and do nothing without
#if LIMEN_USE_LGS
#include "mis_internal.h"
#include <limen/ext/lgs/import.h>
#include <limen/engine/graph/importer.h>
#include <limen/ext/lgs/bin.h>
#include <limen/ext/lgs/common.h>
#include <limen/ext/lgs/pcx.h>
#include <limen/utils/image/image.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/ext/zlib/zlib.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/ext/json/json.h>
#include <limen/engine/damage/damage.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/graph/manifest.h>
#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/asset/asset.h>
#include <cstring>

// the game's hue and saturation conversion: 24 hue steps red to blue, blended with white
TEST(Lgs_ALightsColourIsTheGamesHueAndSaturation, {
	auto red = impl::hsbToRgb( 0.0f, 1.0f );
	EXPECT_NEAR( red.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( red.y, 0.0f, 1.0e-4f ); EXPECT_NEAR( red.z, 0.0f, 1.0e-4f );

	auto cyan = impl::hsbToRgb( 0.5f, 1.0f );
	EXPECT_NEAR( cyan.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( cyan.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( cyan.z, 1.0f, 1.0e-4f );

	auto blue = impl::hsbToRgb( 2.0f / 3.0f, 1.0f );
	EXPECT_NEAR( blue.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( blue.y, 0.0f, 1.0e-4f ); EXPECT_NEAR( blue.z, 1.0f, 1.0e-4f );
	auto round = impl::hsbToRgb( 1.0f, 1.0f );
	EXPECT_NEAR( round.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( round.y, 0.0f, 1.0e-4f ); EXPECT_NEAR( round.z, 0.0f, 1.0e-4f );

	auto white = impl::hsbToRgb( 0.37f, 0.0f );
	EXPECT_NEAR( white.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( white.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( white.z, 1.0f, 1.0e-4f );

	auto pale = impl::hsbToRgb( 0.5f, 0.5f ); // half of the way to white
	EXPECT_NEAR( pale.x, 0.5f, 1.0e-4f ); EXPECT_NEAR( pale.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( pale.z, 1.0f, 1.0e-4f );

	auto stepped = impl::hsbToRgb( 0.25f, 1.0f );
	EXPECT_NEAR( stepped.x, 1.0f / 3.0f, 1.0e-4f ); EXPECT_NEAR( stepped.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( stepped.z, 0.0f, 1.0e-4f );
})

TEST(Lgs_ARoomsSizeDoesNotDependOnTheOrderOfItsPlanes, {
	impl::DarkRoom room;
	room.center = { 10.0f, 20.0f, 30.0f };
	// plane is n . p + d = 0, inside is less: half size 3 along y, 2 along x, 4 along z
	room.planes[0] = { { 0, 1, 0 }, -23.0f }; room.planes[1] = { { 0, -1, 0 }, 17.0f };
	room.planes[2] = { { 1, 0, 0 }, -12.0f }; room.planes[3] = { { -1, 0, 0 }, 8.0f };
	room.planes[4] = { { 0, 0, 1 }, -34.0f }; room.planes[5] = { { 0, 0, -1 }, 26.0f };
	auto size = room.getSize();
	EXPECT_NEAR( size.x, 2.0f, 1.0e-5f ); EXPECT_NEAR( size.y, 3.0f, 1.0e-5f ); EXPECT_NEAR( size.z, 4.0f, 1.0e-5f );
})

// inventory length is that of a chunk's data, after a header that is not in it
TEST(Lgs_AChunksLengthIsThatOfItsData, {
	impl::DarkDBInvItem item = {};
	item.offset = 1000; item.length = 98; // seven links of 14 bytes
	EXPECT_TRUE( item.start() == 1000 + sizeof(impl::DarkDBChunkHeader) );
	EXPECT_TRUE( item.len() == 98 );
})

TEST(Lgs_ACreatureModelIsAPersonInItsRestPose, {
	if ( !limen::vfs::exists( "game://Data/res/MESH.CRF" ) ) return;
	auto mount = limen::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	const limen::stl::string filename = "OBJ://corpmal1.bin";
	if ( !limen::io::exists( filename ) ) return;

	limen::graph::ImportContext import;
	limen::graph::preprocess( import, filename );
	EXPECT_TRUE( ext::lgs::loadBin( import, filename ) );
	if ( import.model->meshes.size() != 1 ) return;
	auto& mesh = limen::graph::ofHolder<limen::graph::Resources>( import ).meshes[import.model->meshes[0]];

	// height and width, a Dark unit is 0.3048 m, its z is up (our y)
	pod::Vector3f lo = { 1.0e9f, 1.0e9f, 1.0e9f }, hi = { -1.0e9f, -1.0e9f, -1.0e9f };
	size_t triangles = 0, outward = 0, inward = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"], normalView = view["normal"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto p = limen::mesh::fetchVertex( view, posView, i );
			lo = limen::vector::min( lo, p ); hi = limen::vector::max( hi, p );
		}
		// triangles wind counter clockwise from outside in ours, as the shaders and culling expect, facing where the file's vertex normals point
		for ( auto i = 0; i + 2 < view.index.count; i += 3 ) {
			size_t a = limen::mesh::fetchIndex( view, i ), b = limen::mesh::fetchIndex( view, i + 1 ), c = limen::mesh::fetchIndex( view, i + 2 );
			auto pa = limen::mesh::fetchVertex( view, posView, a ), pb = limen::mesh::fetchVertex( view, posView, b ), pc = limen::mesh::fetchVertex( view, posView, c );
			auto na = limen::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, a ) + limen::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, b ) + limen::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, c );
			float facing = limen::vector::dot( limen::vector::cross( pb - pa, pc - pa ), na );
			if ( facing > 0.0f ) ++outward; else if ( facing < 0.0f ) ++inward;
			++triangles;
		}
	}
	EXPECT_TRUE( triangles == 364 ); // a triangle to a polygon of the file
	EXPECT_NEAR( hi.y - lo.y, 7.13f * 0.3048f, 0.1f ); // tall
	EXPECT_TRUE( hi.z - lo.z > 0.8f * ( hi.y - lo.y ) ); // the arms are out, as wide as it is tall
	EXPECT_TRUE( outward > 20 * inward );

	// skin is a texture by its whole name (CORPSE.gif and CORPSE.pcx are two)
	bool corpse = false;
	for ( const auto& material : import.model->materials ) corpse = corpse || material == "corpse.gif";
	EXPECT_TRUE( corpse );
})

TEST(Lgs_ACreatureInAPoseHasItsJointsWhereTheGameHasThem, {
	if ( !limen::vfs::exists( "game://Data/res/MESH.CRF" ) || !limen::vfs::exists( "game://Data/res/MOTIONS.CRF" ) ) return;
	auto mesh = limen::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	auto motion = limen::vfs::mount( ext::zlib::createZipMount( "MOT://", "game://Data/res/MOTIONS.CRF", 1000 ), true );
	if ( !limen::io::exists( "OBJ://corpmal1.bin" ) || !limen::io::exists( "OBJ://corpmal1.cal" ) || !limen::io::exists( "OBJ://aracboss.bin" ) || !limen::io::exists( "OBJ://aracboss.cal" ) ) return;

	struct Expected { int32_t joint; pod::Vector3f position; };
	struct Case { const char* model; size_t joints; const char* motion; float fraction; limen::stl::vector<Expected> expected; };
	const Case cases[] = {
		{ "corpmal1", 20, "dead2", 0.0f, { { 8, { 0, 0, 0 } }, { 18, { 0.1151f, -0.0395f, -0.1295f } }, { 19, { 0.6939f, -0.1002f, -0.6079f } }, { 14, { 0.7833f, -0.1044f, 0.0906f } }, { 15, { 0.1256f, -0.3079f, -0.7426f } }, { 2, { -0.8490f, -0.1761f, 0.7598f } }, { 5, { -0.6529f, -0.1397f, -0.0247f } }, { 12, { 0.5937f, -0.3409f, 0.0812f } } } },
		{ "corpmal1", 20, "humdie3a", 0.0f, { { 18, { -0.0032f, -0.0171f, 0.1768f } }, { 19, { -0.1243f, 0.0363f, 0.9215f } }, { 14, { 0.7685f, -0.0121f, 0.4848f } }, { 15, { -0.7376f, 0.2452f, 0.0956f } }, { 2, { 0.3224f, 0.0504f, -0.9648f } }, { 5, { 0.0894f, 0.2379f, -0.5885f } }, { 12, { 0.5062f, 0.0134f, 0.3346f } } } },
		{ "corpmal1", 20, "humstand", 0.0f, { { 19, { 0.1095f, 0.9399f, -0.0871f } }, { 2, { 0.0690f, -1.1446f, 0.1353f } }, { 12, { 0.1659f, 0.1645f, 0.3378f } } } },
		// the arachnid's skeleton: four torsos and ten limbs, forty joints
		{ "aracboss", 40, "bsstand", 0.0f, { { 13, { -0.0362f, 0.0355f, -0.6725f } }, { 20, { 0.0356f, 0.0013f, 0.1363f } }, { 26, { -0.0655f, 0.0013f, 0.1383f } }, { 39, { 0.0012f, 0.1773f, 0.0015f } } } },
		{ "aracboss", 40, "aracdyng", 100.0f / 230.0f, { { 13, { -0.2439f, -0.1012f, -0.5916f } }, { 20, { 0.0268f, 0.0268f, 0.1357f } }, { 26, { -0.0650f, -0.0157f, 0.1377f } }, { 39, { -0.0735f, 0.1607f, -0.0137f } } } },
	};

	for ( const auto& testCase : cases ) {
		const limen::stl::string filename = limen::stl::string( "OBJ://" ) + testCase.model + ".bin";
		limen::graph::ImportContext import;
		limen::graph::preprocess( import, filename );
		ext::lgs::Skeleton skeleton;
		EXPECT_TRUE( ext::lgs::loadBin( import, filename, &skeleton ) );
		size_t joints = 0, knots = 0;
		for ( float fraction : skeleton.fractions ) ( fraction >= 1.0f ? joints : knots )++;
		EXPECT_TRUE( joints == testCase.joints ); // a person has twenty joints
		EXPECT_TRUE( knots > 0 && knots % 2 == 0 );
		limen::stl::unordered_map<int32_t, pod::Vector4f> rotations;
		EXPECT_TRUE( impl::readPose( testCase.motion, testCase.fraction, rotations ) );
		if ( skeleton.empty() || rotations.empty() ) continue;

		limen::graph::builderOf( import, limen::graph::ownModel( import ).nodes.emplace_back() ).name( "creature" );
		impl::buildCreature( import, 0, skeleton, rotations );
		EXPECT_TRUE( import.model->nodes.size() == 1 + skeleton.ids.size() );
		EXPECT_TRUE( import.model->nodes[0].skin == 0 && import.model->skins.size() == 1 );

		// each joint in the creature's space: local transforms up to the creature
		auto world = [&]( auto&& self, int32_t index ) -> pod::Matrix4f {
			pod::Matrix4f matrix = limen::transform::model( limen::graph::localOf( import, index ) );
			return import.model->nodes[index].parent > 0 ? self( self, import.model->nodes[index].parent ) * matrix : matrix;
		};
		for ( const auto& expected : testCase.expected ) {
			size_t k = 0;
			while ( k < skeleton.ids.size() && ( skeleton.ids[k] != expected.joint || skeleton.fractions[k] < 1.0f ) ) ++k;
			EXPECT_TRUE( k < skeleton.ids.size() );
			if ( k >= skeleton.ids.size() ) continue;
			auto position = limen::matrix::multiply<float>( world( world, 1 + (int32_t) k ), pod::Vector3f{ 0, 0, 0 }, 1.0f );
			EXPECT_NEAR( position.x, expected.position.x, 0.003f );
			EXPECT_NEAR( position.y, expected.position.y, 0.003f );
			EXPECT_NEAR( position.z, expected.position.z, 0.003f );
		}

		auto angle = []( const pod::Vector4f& q ) { return 2.0f * std::acos( std::min( 1.0f, std::abs( q.w ) ) ); };
		for ( size_t k = 0; k < skeleton.ids.size(); ++k ) {
			if ( skeleton.fractions[k] >= 1.0f ) continue;
			size_t real = 0;
			while ( real < skeleton.ids.size() && ( skeleton.ids[real] != skeleton.ids[k] || skeleton.fractions[real] < 1.0f ) ) ++real;
			EXPECT_TRUE( real < skeleton.ids.size() );
			if ( real >= skeleton.ids.size() ) continue;
			EXPECT_TRUE( import.model->nodes[1 + k].parent == import.model->nodes[1 + real].parent );
			EXPECT_NEAR( angle( limen::graph::localOf( import, 1 + (int32_t) k ).orientation ), skeleton.fractions[k] * angle( limen::graph::localOf( import, 1 + (int32_t) real ).orientation ), 2.0e-3f );
		}
	}
})

// database results for tags, run by hand: a cutscene corpse and a creature standing
TEST(Lgs_TheMotionDatabaseGivesTheMotionForTags, {
	if ( !limen::vfs::exists( "game://Data/motiondb.bin" ) ) return;
	impl::MotionDatabase database;
	limen::stl::string motion;
	EXPECT_TRUE( database.find( 0, "cs 96", motion ) && motion == "humwlkwy" );
	EXPECT_TRUE( database.find( 0, "cs 131", motion ) && motion == "rmbplace" );
	EXPECT_TRUE( database.find( 0, "human, unarmed, stand", motion ) && motion == "humstand" );
	EXPECT_TRUE( database.find( 0, "Grunt, Shotgun, Stand", motion ) && motion == "humstand" ); // names are not case sensitive
	EXPECT_TRUE( database.find( 4, "arachnid, stand", motion ) && motion == "bsstand" );
	EXPECT_TRUE( database.find( 2, "droid, maintenance, stand", motion ) && motion == "mbtstd" );
})

// a walk is its schema's strides, left then right, and goes at their root's way over their time as the schema scales it (mvrgloco.cpp): a
// shotgun hybrid walks about 4 feet a second and runs about 10
TEST(Lgs_AWalkIsItsSchemasStridesAtTheirRootsSpeed, {
	if ( !limen::vfs::exists( "game://Data/motiondb.bin" ) ) return;
	impl::MotionDatabase database;
	const int32_t walk = database.schema( 0, "grunt, shotgun, Locomote 0" ), run = database.schema( 0, "grunt, shotgun, Locomote 0, LocoUrgent 0" );
	EXPECT_TRUE( walk >= 0 && run >= 0 );
	if ( walk < 0 || run < 0 ) return;
	const auto strides = database.motionsOf( walk );
	EXPECT_TRUE( strides.size() == 2 && strides[0] == "ogswlkl" && strides[1] == "ogswlkr" );
	EXPECT_NEAR( database.speedOf( walk ), 4.0f, 0.6f );
	EXPECT_NEAR( database.speedOf( run ), 10.0f, 1.5f );
	EXPECT_NEAR( database.slowedOf( walk ), 1.5f, 1.0e-3f ); // (its schema's time warp)
})

// a creature a mission saved, and a corpse left in a motion is saved in that motion's frame (rotations ours, by joint)
TEST(Lgs_ACreatureStandsOnItsFeetUpToItsHighestSphere, {
	if ( !limen::vfs::exists( "game://Data/res/MESH.CRF" ) ) return;
	auto mount = limen::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	if ( !limen::io::exists( "OBJ://corpmal1.bin" ) || !limen::io::exists( "OBJ://corpmal1.cal" ) ) return;
	limen::graph::ImportContext import;
	limen::graph::preprocess( import, "OBJ://corpmal1.bin" );
	ext::lgs::Skeleton skeleton;
	EXPECT_TRUE( ext::lgs::loadBin( import, "OBJ://corpmal1.bin", &skeleton ) );
	if ( skeleton.empty() ) return;
	pod::Vector3f joints[20] = {};
	float feet = 1.0e9f;
	for ( size_t k = 0; k < skeleton.ids.size(); ++k ) if ( skeleton.fractions[k] >= 1.0f && skeleton.ids[k] < 20 ) { joints[skeleton.ids[k]] = skeleton.positions[k]; feet = std::min( feet, skeleton.positions[k].z ); }

	// a humanoid's spheres: a foot at the butt, a foot and a fifth eight tenths from the abdomen to the neck
	pod::Vector3f bottom, top;
	float radius = 0.0f;
	EXPECT_TRUE( impl::creatureBody( 0, skeleton, bottom, top, radius ) );
	EXPECT_NEAR( radius, 1.2f, 1.0e-4f );
	EXPECT_NEAR( top.z, joints[18].z * 0.2f + joints[9].z * 0.8f, 1.0e-3f );
	EXPECT_NEAR( bottom.z, feet + 1.2f, 1.0e-3f );
	EXPECT_NEAR( bottom.x, joints[8].x, 1.0e-4f ); EXPECT_NEAR( top.y, joints[8].y, 1.0e-4f );
	EXPECT_TRUE( top.z - bottom.z > 3.0f ); // a person stands taller than the two spheres
	// the player's arm has none
	EXPECT_FALSE( impl::creatureBody( 1, skeleton, bottom, top, radius ) );
})

TEST(Lgs_ACreatureThatAMissionSavedIsInThePoseOfItsMotion, {
	if ( !limen::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !limen::vfs::exists( "game://Data/res/MOTIONS.CRF" ) ) return;
	auto motion = limen::vfs::mount( ext::zlib::createZipMount( "MOT://", "game://Data/res/MOTIONS.CRF", 1000 ), true );
	impl::DarkContext ctx;
	if ( !limen::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) || ctx.buffer.size() < sizeof(impl::DarkDBHeader) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	EXPECT_TRUE( ctx.creatures.size() == 43 );
	if ( ctx.creatures.count( 867 ) == 0 ) return;

	limen::stl::unordered_map<int32_t, pod::Vector4f> pose;
	EXPECT_TRUE( impl::readPose( "Dead2", 0.0f, pose ) );
	const auto& saved = ctx.creatures.at( 867 );
	EXPECT_TRUE( saved.rotations.size() == 20 );
	size_t compared = 0;
	for ( const auto& [joint, rotation] : pose ) {
		if ( joint < 0 || joint >= (int32_t) saved.rotations.size() ) continue;
		const auto& other = saved.rotations[joint];
		const float dot = std::abs( rotation.x * other.x + rotation.y * other.y + rotation.z * other.z + rotation.w * other.w ); // q and -q are one rotation
		EXPECT_NEAR( dot, 1.0f, 1.0e-4f );
		++compared;
	}
	EXPECT_TRUE( compared >= 15 );
})

// an exported mission's creatures start their idles at the phases the source gives each, from the JSON and from the pack's bytes
#if !LIMEN_ENV_DREAMCAST
TEST_WHEN(Lgs_AnExportedMissionsCreaturesStartTheirIdlesWhereTheSourcesDo, limen::unit_test::writable(), {
	const limen::stl::string base = "user://cache/tests/lgs-creatures";
	limen::io::mkdir( base );
	// two creatures of a hip and a knee, a one second idle turning the knee
	ext::lgs::Skeleton skeleton;
	skeleton.ids = { 0, 1 }; skeleton.parents = { -1, 0 }; skeleton.positions = { { 0, 0, 0 }, { 0, 0, -1 } }; skeleton.fractions = { 1, 1 };
	impl::MotionClip clip;
	clip.fps = 10.0f; clip.frames = 11;
	auto& track = clip.rotations.emplace_back( 1, limen::stl::vector<pod::Vector4f>{} ).second;
	for ( int32_t f = 0; f < clip.frames; ++f ) track.emplace_back( limen::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 0.1f * (float) f ) );
	const float phases[] = { 0.3f, 1.7f }; // past its end: 0.7

	limen::graph::ImportContext source;
	limen::graph::storeOf( source );
	auto& model = limen::graph::ownModel( source );
	model.uri = base + "/mission.mis";
	source.exporter.compression = "none";
	for ( int32_t i = 0; i < 2; ++i ) limen::graph::builderOf( source, model.nodes.emplace_back() ).name( FMT_FORMAT( "creature #{}", i ) );
	for ( int32_t i = 0; i < 2; ++i ) {
		impl::buildCreature( source, i, skeleton, {} );
		impl::playCreature( source, i, skeleton, clip, "idle", phases[i] );
	}
	limen::graph::describe( source );
	const auto path = limen::graph::save( source, source.exporter, model.uri );

	limen::graph::ImportContext exported;
	limen::graph::storeOf( exported );
	ext::json::Value keys; keys["graph"]["storage"]["own"] = true;
	exported.layers = { limen::description::fromKeys( keys ) };
	limen::graph::load( exported, path );

	// each player's start in an Animator built on an instance of the model
	const auto startsOf = []( limen::graph::ImportContext& import ) {
		limen::Object root;
		auto& instance = root.getComponent<limen::graph::Instance>();
		instance.model = import.model;
		instance.hold.home = import.store.get();
		instance.hold.alive = import.store->getComponent<limen::graph::Resources>().mutex;
		limen::stl::vector<float> starts;
		if ( auto* animator = limen::animator::build( root ) ) for ( const auto& player : animator->players ) starts.emplace_back( player.time );
		return starts;
	};
	const auto fromSource = startsOf( source ), fromExport = startsOf( exported );
	EXPECT_EQ( fromSource.size(), size_t(2) );
	EXPECT_EQ( fromExport.size(), size_t(2) );
	if ( fromSource.size() == 2 ) { EXPECT_NEAR( fromSource[0], 0.3f, 1.0e-5f ); EXPECT_NEAR( fromSource[1], 0.7f, 1.0e-5f ); }
	if ( fromSource.size() == 2 && fromExport.size() == 2 ) for ( size_t i = 0; i < 2; ++i ) EXPECT_NEAR( fromExport[i], fromSource[i], 1.0e-6f );

	limen::graph::Manifest manifest, fromBytes;
	EXPECT_TRUE( limen::graph::readManifest( path, manifest ) && fromBytes.fromBytes( manifest.toBytes() ) );
	EXPECT_EQ( fromBytes.players.size(), size_t(2) );
	if ( fromBytes.players.size() == 2 && fromSource.size() == 2 ) for ( size_t i = 0; i < 2; ++i ) EXPECT_NEAR( fromBytes.players[i].time, fromSource[i], 1.0e-6f );
})
#endif

TEST(Lgs_ACreatureModelsMaterialsKeepTheirAlphaAndSelfIllumination, {
	if ( !limen::vfs::exists( "game://Data/res/MESH.CRF" ) ) return;
	auto mount = limen::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	if ( !limen::io::exists( "OBJ://assassin.bin" ) || !limen::io::exists( "OBJ://rapier_h.bin" ) ) return;

	auto load = []( const limen::stl::string& filename, limen::graph::ImportContext& import ) {
		limen::graph::preprocess( import, filename );
		bool loaded = ext::lgs::loadBin( import, filename );
		impl::DarkContext ctx;
		impl::loadMaterials( import, ctx );
		return loaded;
	};
	auto has = []( limen::graph::ImportContext& import, const limen::stl::string& name ) { for ( const auto& material : import.model->materials ) if ( material == name ) return true; return false; };

	{
		limen::graph::ImportContext assassin;
		EXPECT_TRUE( load( "OBJ://assassin.bin", assassin ) );
		EXPECT_TRUE( has( assassin, "visor2_.gif@a1.00e1.00" ) );
		if ( has( assassin, "visor2_.gif@a1.00e1.00" ) ) {
			auto& material = limen::graph::ofHolder<limen::graph::Resources>( assassin ).materials["visor2_.gif@a1.00e1.00"];
			EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::EMISSIVE );
			EXPECT_NEAR( material.colorEmissive.x, 1.0f, 1.0e-4f );
			EXPECT_NEAR( material.colorBase.w, 1.0f, 1.0e-4f );
			EXPECT_TRUE( ( material.flags & pod::Material::Flags::UNLIT ) != 0 ); // (all of a glow: as bright whatever lights it)
		}
	}

	limen::graph::ImportContext rapier;
	EXPECT_TRUE( load( "OBJ://rapier_h.bin", rapier ) );
	EXPECT_TRUE( has( rapier, "rapier_h.gif@a1.00e1.00" ) && has( rapier, "rapier_h.gif@a0.39e1.00" ) ); // two materials of one name
	if ( has( rapier, "rapier_h.gif@a0.39e1.00" ) ) {
		const auto& material = limen::graph::ofHolder<limen::graph::Resources>( rapier ).materials["rapier_h.gif@a0.39e1.00"];
		EXPECT_NEAR( material.colorBase.w, 0.39f, 1.0e-3f );
		// a see-through one of all of a glow: its colour, unlit, glowing no more on top of it
		EXPECT_TRUE( ( material.flags & pod::Material::Flags::UNLIT ) != 0 );
		EXPECT_NEAR( material.colorEmissive.x, 0.0f, 1.0e-6f );
	}
})

// player begins at the mission's starting point: the marker with a `PlayerFactory` link
TEST(Lgs_ThePlayerStartsAtTheMarkerThatHasAPlayerFactoryLink, {
	limen::graph::ImportContext import;
	impl::DarkContext ctx;
	ctx.linkFlavorNames[5] = "Contains";
	ctx.linkFlavorNames[9] = "PlayerFactory";
	for ( int32_t objectID : { 11, 12, 13 } ) {
		ctx.nodeObjects[import.model->nodes.size()].id = objectID;
		limen::graph::builderOf( import, limen::graph::ownModel( import ).nodes.emplace_back() ).name( FMT_FORMAT( "object #{}", objectID ) );
	}
	limen::graph::builderOf( import, 1 ).name( "Starting Point" );
	limen::graph::builderOf( import, 2 ).name( "Second Start" );
	ctx.links.push_back( { 12, -30, 9 } );
	ctx.links.push_back( { 13, -30, 9 } ); // another: the first is the one
	ctx.links.push_back( { 11, 12, 5 } ); // not a start
	impl::processLinks( import, ctx );
	EXPECT_TRUE( limen::graph::nameOf( import, 1 ) == "info_player_start" );
	EXPECT_TRUE( limen::graph::nameOf( import, 0 ) == "object #11" && limen::graph::nameOf( import, 2 ) == "Second Start" );
	EXPECT_TRUE( ctx.nodeObjects[0].links.size() == 1 );
})

TEST(Lgs_EveryMissionHasAStartingPointWithAPosition, {
	if ( !limen::vfs::exists( "game://Data/MEDSCI1.MIS" ) ) return;
	size_t missions = 0;
	auto paths = limen::vfs::list( "game://Data", ".MIS", false ); // the files are upper case
	for ( const auto& path : limen::vfs::list( "game://Data", ".mis", false ) ) if ( std::find( paths.begin(), paths.end(), path ) == paths.end() ) paths.emplace_back( path );
	for ( const auto& path : paths ) {
		impl::DarkContext ctx;
		if ( !limen::io::readAsBuffer( ctx.buffer, path ) || ctx.buffer.size() < sizeof(impl::DarkDBHeader) ) continue;
		impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
		++missions;
		size_t starts = 0;
		for ( const auto& link : ctx.links ) {
			if ( !ctx.linkFlavorNames.count( link.flavor ) || ctx.linkFlavorNames.at( link.flavor ) != "PlayerFactory" ) continue;
			++starts;
			EXPECT_TRUE( ctx.properties.position.count( link.sourceId ) == 1 ); // so it is an object with a node
			EXPECT_TRUE( link.destId < 0 ); // to an archetype
		}
		EXPECT_GE( starts, (size_t) 1 );
	}
	EXPECT_GE( missions, (size_t) 1 );
})
// property inheritance: donors by MetaProp links, metaproperties by descending priority, the archetype last, each depth first
// scripts: own, then the donors' until one does not inherit, each once; on a database built here
namespace {
	// a dark database, .gam or .mis, of the given chunks
	struct Db {
		limen::stl::vector<std::pair<limen::stl::string, limen::stl::vector<uint8_t>>> chunks;
		template<typename T> static void put( limen::stl::vector<uint8_t>& out, const T& value ) { const auto* p = (const uint8_t*) &value; out.insert( out.end(), p, p + sizeof(T) ); }
		limen::stl::vector<uint8_t>& chunk( const limen::stl::string& name ) {
			for ( auto& [ named, data ] : chunks ) if ( named == name ) return data;
			return chunks.emplace_back( name, limen::stl::vector<uint8_t>{} ).second;
		}
		void property( const char* name, int32_t id, const limen::stl::vector<uint8_t>& data ) {
			auto& c = chunk( FMT_FORMAT( "P${}", name ).substr( 0, 11 ) );
			put( c, id ); put( c, (uint32_t) data.size() );
			c.insert( c.end(), data.begin(), data.end() );
		}
		void named( int32_t id, const char* name ) { // (SymName: its length, then it)
			limen::stl::vector<uint8_t> data; put( data, (uint32_t) strlen( name ) + 1 );
			data.insert( data.end(), name, name + strlen( name ) + 1 );
			property( "SymName", id, data );
		}
		void scripts( int32_t id, std::initializer_list<const char*> names, bool inherit = true ) { // (four names of 32, then don't inherit)
			limen::stl::vector<uint8_t> data( 4 * 32, 0 );
			size_t i = 0; for ( const char* name : names ) { memcpy( data.data() + 32 * i++, name, strlen( name ) ); }
			put( data, (uint32_t) ( inherit ? 0 : 1 ) );
			property( "Scripts", id, data );
		}
		void sound( int32_t id, const char* name ) { property( "ObjSoundN", id, limen::stl::vector<uint8_t>( name, name + strlen( name ) + 1 ) ); }
		void placed( int32_t id ) { limen::stl::vector<uint8_t> data( sizeof(impl::PropertyPosition), 0 ); property( "Position", id, data ); }
		void relations( std::initializer_list<const char*> names ) { auto& c = chunk( "Relations" ); for ( const char* name : names ) { limen::stl::vector<uint8_t> slot( 32, 0 ); memcpy( slot.data(), name, strlen( name ) ); c.insert( c.end(), slot.begin(), slot.end() ); } }
		void link( const char* chunkName, uint32_t id, int32_t from, int32_t to, uint16_t flavor ) { auto& c = chunk( chunkName ); put( c, id ); put( c, from ); put( c, to ); put( c, flavor ); }
		void priority( uint32_t id, int32_t priority ) { auto& c = chunk( "LD$MetaProp" ); if ( c.empty() ) put( c, (uint32_t) 4 ); put( c, id ); put( c, priority ); }
		void live( int32_t max, std::initializer_list<int32_t> ids ) { // (ObjVec: the ids that are)
			auto& c = chunk( "ObjVec" ); put( c, (int32_t) 0 ); put( c, max );
			limen::stl::vector<uint8_t> bits( ( max + 7 ) / 8, 0 ); for ( int32_t id : ids ) bits[id >> 3] |= 1 << ( id & 7 );
			c.insert( c.end(), bits.begin(), bits.end() );
		}
		limen::stl::vector<uint8_t> bytes() const {
			limen::stl::vector<uint8_t> out( sizeof(impl::DarkDBHeader), 0 );
			limen::stl::vector<impl::DarkDBInvItem> items;
			for ( const auto& [ name, data ] : chunks ) {
				impl::DarkDBInvItem item{}; memcpy( item.name, name.c_str(), std::min<size_t>( name.size(), 11 ) );
				item.offset = (uint32_t) out.size(); item.length = (uint32_t) data.size();
				impl::DarkDBChunkHeader header{}; memcpy( header.name, item.name, 12 );
				put( out, header ); out.insert( out.end(), data.begin(), data.end() );
				items.emplace_back( item );
			}
			impl::DarkDBHeader header{}; header.inv_offset = (uint32_t) out.size(); header.one = 1; header.dead_beef = 0xEFBEADDE;
			memcpy( out.data(), &header, sizeof(header) );
			put( out, (uint32_t) items.size() ); for ( const auto& item : items ) put( out, item );
			return out;
		}
	};
	// a game: archetypes Object > Trap > Message Trap > Silent Message Trap (which does not inherit its scripts), metaproperties Loud and Quiet; stims
	// point at more archetypes than MetaProp does (a count would take them for the hierarchy)
	Db game() {
		Db db;
		db.relations( { "StimSensor", "SwitchLink", "MetaProp" } ); // (MetaProp is the third: found by its name)
		db.named( -1, "Object" ); db.named( -10, "Trap" ); db.named( -11, "Message Trap" ); db.named( -12, "Silent Message Trap" );
		db.named( -4, "MetaProperty" ); db.named( -21, "Loud" ); db.named( -22, "Quiet" );
		db.link( "L$MetaProp", 0x30001, -10, -1, 3 ); db.link( "L$MetaProp", 0x30002, -11, -10, 3 ); db.link( "L$MetaProp", 0x30003, -12, -11, 3 );
		db.link( "L$MetaProp", 0x30004, -21, -4, 3 ); db.link( "L$MetaProp", 0x30005, -22, -4, 3 );
		for ( uint32_t id = 0x30001; id <= 0x30005; ++id ) db.priority( id, 0 );
		for ( int32_t i = 0; i < 8; ++i ) db.link( "L$StimSenso", 0x10001 + i, -11, -100 - i, 1 );
		db.scripts( -11, { "TrapMessage" } );
		db.scripts( -12, { "Hush" }, false );
		db.scripts( -21, { "Alarm" } ); db.sound( -21, "loud" );
		db.scripts( -22, { "trapmessage" } ); db.sound( -22, "quiet" );
		db.sound( -10, "trap" );
		return db;
	}
	// a mission: 5 a Message Trap with Loud (1024) and Quiet (1032), its own RelayTrap; 6 a Silent Message Trap; 8 a Message Trap whose own scripts do not
	// inherit; 7 a Message Trap without a place (no node)
	Db mission() {
		Db db;
		db.relations( { "StimSensor", "SwitchLink", "MetaProp" } );
		db.live( 16, { 5, 6, 7, 8 } );
		for ( int32_t id : { 5, 6, 8 } ) db.placed( id );
		db.named( 8, "Mine Trap" );
		db.link( "L$MetaProp", 0x31001, 5, -11, 3 ); db.link( "L$MetaProp", 0x31002, 5, -21, 3 ); db.link( "L$MetaProp", 0x31003, 5, -22, 3 );
		db.link( "L$MetaProp", 0x31004, 6, -12, 3 ); db.link( "L$MetaProp", 0x31005, 7, -11, 3 ); db.link( "L$MetaProp", 0x31006, 8, -11, 3 );
		db.priority( 0x31001, 0 ); db.priority( 0x31002, 1024 ); db.priority( 0x31003, 1032 );
		for ( uint32_t id = 0x31004; id <= 0x31006; ++id ) db.priority( id, 0 );
		db.scripts( 5, { "RelayTrap" } );
		db.scripts( 8, { "Mine", "", "RelayTrap" }, false );
		return db;
	}
	// read as the importer reads them: its game's, then it (none: a mission alone)
	void read( impl::DarkContext& ctx, const limen::stl::vector<uint8_t>* gam, const limen::stl::vector<uint8_t>& mis ) {
		if ( gam ) {
			ctx.buffer = *gam;
			impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
			ctx.inventory.clear();
		}
		ctx.buffer = mis;
		impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	}
	limen::stl::string joined( const limen::stl::vector<limen::stl::string>& list ) { limen::stl::string out; for ( const auto& s : list ) out += ( out.empty() ? "" : "," ) + s; return out; }
}
TEST(Lgs_AnObjectsDonorsAreItsMetapropertiesByPriorityThenItsArchetype, {
	const auto gam = game().bytes(), mis = mission().bytes();
	impl::DarkContext ctx;
	read( ctx, &gam, mis );
	const auto& donors = ctx.donors( 5 );
	EXPECT_EQ( donors.size(), (size_t) 3 );
	if ( donors.size() == 3 ) {
		EXPECT_EQ( donors[0].id, -22 ); EXPECT_EQ( donors[0].priority, 1032 );
		EXPECT_EQ( donors[1].id, -21 ); EXPECT_EQ( donors[1].priority, 1024 );
		EXPECT_EQ( donors[2].id, -11 ); EXPECT_EQ( donors[2].priority, 0 );
	}
	EXPECT_EQ( ctx.archetypeOf( 5 ), -11 );
	EXPECT_EQ( ctx.archetypeName( 5 ), limen::stl::string( "Message Trap" ) );
	EXPECT_EQ( ctx.archetypeName( 6 ), limen::stl::string( "Silent Message Trap" ) );
	EXPECT_TRUE( ctx.donors( -11 ).size() == 1 && ctx.donors( -11 )[0].id == -10 ); // not a stim: MetaProp is found by name
	// the first donor that sets it: Quiet, 1032, before Loud; a metaproperty before the archetype chain
	limen::stl::string sound;
	EXPECT_TRUE( ctx.findInheritedProperty( 5, ctx.properties.objSoundName, sound ) );
	EXPECT_EQ( sound, limen::stl::string( "quiet" ) );
	EXPECT_TRUE( ctx.findInheritedProperty( 6, ctx.properties.objSoundName, sound ) );
	EXPECT_EQ( sound, limen::stl::string( "trap" ) ); // (its archetype's archetype's)
	// its own, then Quiet's (trapmessage), Loud's, its archetype's (TrapMessage again: once, any case)
	EXPECT_EQ( joined( ctx.scriptsOf( 5 ) ), limen::stl::string( "RelayTrap,trapmessage,Alarm" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 6 ) ), limen::stl::string( "Hush" ) ); // (its archetype does not inherit)
	EXPECT_EQ( joined( ctx.scriptsOf( 8 ) ), limen::stl::string( "Mine,RelayTrap" ) ); // (its own do not, an empty slot between)
	EXPECT_EQ( joined( ctx.scriptsOf( 7 ) ), limen::stl::string( "TrapMessage" ) );
})
// as nodes: named its own name, else its archetype's (its class); its scripts all of them; only what has a place of its own is one (a place is not inherited)
TEST(Lgs_AnObjectsNodeHasItsArchetypesNameAndAllItsScripts, {
	const auto gam = game().bytes(), mis = mission().bytes();
	impl::DarkContext ctx;
	read( ctx, &gam, mis );
	limen::graph::ImportContext import;
	impl::parseObjVec( import, ctx, ctx.inventory["ObjVec"] );
	impl::loadObjects( import, ctx );
	EXPECT_EQ( import.model->nodes.size(), (size_t) 3 ); // (5, 6, 8; not 7)
	int32_t five = -1, eight = -1;
	for ( auto& [ index, object ] : ctx.nodeObjects ) { if ( object.id == 5 ) five = (int32_t) index; if ( object.id == 8 ) eight = (int32_t) index; }
	EXPECT_TRUE( five >= 0 && eight >= 0 );
	if ( five < 0 || eight < 0 ) return;
	const auto& fiveObject = ctx.nodeObjects[five];
	const auto& eightObject = ctx.nodeObjects[eight];
	const auto key = [&]( int32_t node, const char* name ) { return limen::description::json( limen::graph::builderOf( import, import.model->nodes[node] ).draft().values, name ); };
	EXPECT_EQ( limen::graph::nameOf( import, five ), limen::stl::string( "Message Trap" ) );
	EXPECT_EQ( fiveObject.archetype, limen::stl::string( "Message Trap" ) );
	EXPECT_EQ( fiveObject.scripts.size(), (size_t) 3 );
	EXPECT_EQ( fiveObject.sound, limen::stl::string( "quiet" ) );
	EXPECT_EQ( limen::graph::nameOf( import, eight ), limen::stl::string( "Mine Trap" ) ); // (its own)
	EXPECT_EQ( eightObject.archetype, limen::stl::string( "Message Trap" ) ); // (its class)
	ext::lgs::describeClass( import, import.model->nodes[five], fiveObject );
	EXPECT_EQ( key( five, "io.kind" ).as<limen::stl::string>( "" ), limen::stl::string( "Message Trap" ) );
	EXPECT_TRUE( key( five, "io.name" ).is_null() ); // (none of its own)
	EXPECT_TRUE( !key( five, "relay.forward" ).is_null() && !key( five, "textMessage.text" ).is_null() ); // (RelayTrap; trapmessage and TrapMessage are one)
	ext::lgs::describeClass( import, import.model->nodes[eight], eightObject );
	EXPECT_EQ( key( eight, "io.name" ).as<limen::stl::string>( "" ), limen::stl::string( "Mine Trap" ) );
	EXPECT_EQ( key( eight, "io.kind" ).as<limen::stl::string>( "" ), limen::stl::string( "Message Trap" ) );
})
// a mission read without its game: its links to archetypes are there, what they say is not: its own scripts, no archetype's name, a node all the same
TEST(Lgs_AMissionWithoutItsGameStillReads, {
	const auto mis = mission().bytes();
	impl::DarkContext ctx;
	read( ctx, nullptr, mis );
	EXPECT_EQ( ctx.donors( 5 ).size(), (size_t) 3 );
	EXPECT_TRUE( !ctx.donors( 5 ).empty() && ctx.donors( 5 )[0].id == -22 ); // (its priorities are its own)
	EXPECT_EQ( joined( ctx.scriptsOf( 5 ) ), limen::stl::string( "RelayTrap" ) );
	EXPECT_EQ( ctx.archetypeName( 5 ), limen::stl::string( "" ) );
	limen::stl::string sound;
	EXPECT_FALSE( ctx.findInheritedProperty( 5, ctx.properties.objSoundName, sound ) );
	limen::graph::ImportContext import;
	impl::parseObjVec( import, ctx, ctx.inventory["ObjVec"] );
	impl::loadObjects( import, ctx );
	EXPECT_EQ( import.model->nodes.size(), (size_t) 3 );
	if ( !import.model->nodes.empty() ) EXPECT_EQ( limen::graph::nameOf( import, 0 ), limen::stl::string( "object #5" ) );
})
// a loop of donors (a broken file) ends
TEST(Lgs_ALoopOfDonorsEnds, {
	impl::DarkContext ctx;
	ctx.linkFlavorNames[4] = "MetaProp";
	ctx.links.push_back( { -1, -2, 4, 1 } );
	ctx.links.push_back( { -2, -1, 4, 2 } );
	impl::bindDonors( ctx );
	ctx.properties.script[-1].names = { "A" };
	ctx.properties.script[-2].names = { "B" };
	limen::stl::string sound;
	EXPECT_FALSE( ctx.findInheritedProperty( -1, ctx.properties.objSoundName, sound ) );
	EXPECT_EQ( joined( ctx.scriptsOf( -1 ) ), limen::stl::string( "A,B" ) );
	EXPECT_EQ( ctx.archetypeName( -1 ), limen::stl::string( "" ) );
})
// a UseMsg's text: the game's usemsg.str string for its name, case-insensitive, else its quoted text, else none
TEST(Lgs_AMessagesTextIsTheGamesForItsName, {
	const auto strings = impl::parseStrings( "// a comment: \"not one\"\nOffline:\"Fluidics Control Offline.\"\r\nLIFTED:\"Security Lockdown Lifted\"\n  ElevQuest : \"Access denied by Xerxes-level security.\"\nexp1:\"\"\n" );
	EXPECT_EQ( strings.size(), (size_t) 4 );
	EXPECT_EQ( impl::useMessage( strings, "Offline" ), limen::stl::string( "Fluidics Control Offline." ) );
	EXPECT_EQ( impl::useMessage( strings, "lifted" ), limen::stl::string( "Security Lockdown Lifted" ) );
	EXPECT_EQ( impl::useMessage( strings, "ElevQuest: \"Access denied by Xerxes security\"" ), limen::stl::string( "Access denied by Xerxes-level security." ) ); // (the game's wins)
	EXPECT_EQ( impl::useMessage( strings, "blah: \"you suck\"" ), limen::stl::string( "you suck" ) );
	EXPECT_EQ( impl::useMessage( strings, "Nothing" ), limen::stl::string( "" ) );
})
// what medsci1's AIs perform: the hybrid that shoots the crawling crewman (613: its watch on crawlscene, 8 ft round, once its steps are
// done: a wait of 3 s, a run to Ogspot, its shot, a run to crawlrun, a wait, a press of killcrawl), Dingo going on patrol as it is signalled
// SwitchOn (its route set, its hearing back), the signal trap that tells two hybrids killdorian
TEST(Lgs_Medsci1sAIsPerformTheirWatchesAndSignals, {
	if ( !limen::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	if ( !limen::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	ext::lgs::DarkObject shooter;
	impl::bindScenes( ctx, 613, shooter );
	EXPECT_EQ( shooter.scenes.size(), (size_t) 1 );
	if ( !shooter.scenes.empty() ) {
		const auto& scene = shooter.scenes[0];
		EXPECT_NEAR( scene.radius, 8.0f * impl::darkToMeters, 1.0e-3f );
		EXPECT_EQ( scene.at, limen::stl::string( "#612" ) );
		EXPECT_TRUE( scene.again < 0.0f );
		limen::stl::vector<limen::stl::string> kinds;
		for ( const auto& step : scene.steps ) kinds.emplace_back( step.kind );
		EXPECT_EQ( limen::string::join( kinds, "," ), limen::stl::string( "wait,goto,say,play,goto,wait,use" ) );
		if ( scene.steps.size() == 7 ) {
			EXPECT_EQ( scene.steps[1].what, limen::stl::string( "Ogspot" ) );
			EXPECT_NEAR( scene.steps[1].number, 1.0f, 1.0e-6f ); // (fast: it runs)
			EXPECT_EQ( scene.steps[3].what, limen::stl::string( "tags:Grunt, shotgun, RangedCombat" ) );
		}
	}
	int32_t dingo = 0;
	for ( const auto& [ id, named ] : ctx.archetypes ) if ( id > 0 && named == "Dingo" ) dingo = id;
	ext::lgs::DarkObject walker;
	impl::bindScenes( ctx, dingo, walker );
	EXPECT_EQ( walker.scenes.size(), (size_t) 1 );
	if ( !walker.scenes.empty() ) {
		EXPECT_EQ( walker.scenes[0].name, limen::stl::string( "SwitchOn" ) );
		bool route = false, hearing = false;
		for ( const auto& step : walker.scenes[0].steps ) {
			route = route || ( step.kind == "set" && step.what == "patrol.route" && step.value.size() > 2 );
			hearing = hearing || ( step.kind == "set" && step.what == "npc.hearing.reach" && step.value == "1" );
		}
		EXPECT_TRUE( route && hearing );
	}
	limen::stl::string signal;
	EXPECT_TRUE( ctx.findInheritedProperty( 1255, ctx.properties.signalType, signal ) );
	EXPECT_EQ( signal, limen::stl::string( "killdorian" ) );
	// the running apparition (1326): its watch of its ectoplasm, 10 ft round and 5 up or down, signals itself; its signal response puts it at its
	// ApparStart marker, fades it in, plays its three cut scene motions, fades it out
	ext::lgs::DarkObject ghost;
	impl::bindScenes( ctx, 1326, ghost );
	EXPECT_EQ( ghost.scenes.size(), (size_t) 2 );
	if ( ghost.scenes.size() == 2 ) {
		EXPECT_NEAR( ghost.scenes[0].radius, 10.0f * impl::darkToMeters, 1.0e-3f );
		EXPECT_NEAR( ghost.scenes[0].height, 5.0f * impl::darkToMeters, 1.0e-3f );
		EXPECT_EQ( ghost.scenes[0].at, limen::stl::string( "#1321" ) );
		limen::stl::vector<limen::stl::string> kinds;
		for ( const auto& step : ghost.scenes[1].steps ) kinds.emplace_back( step.kind + ( step.value.empty() ? "" : " " + step.value ) );
		EXPECT_EQ( limen::string::join( kinds, "," ), limen::stl::string( "teleport,use FadeIn,play,play,play,use FadeOut" ) );
		if ( !ghost.scenes[1].steps.empty() ) EXPECT_EQ( ghost.scenes[1].steps[0].what, limen::stl::string( "#1327" ) );
	}
})

// medsci1 with its game: 605's donors in order, scripts concatenated (1940) or not inherited (1891), an object whose first MetaProp link was a
// metaproperty has its archetype (734)
TEST(Lgs_Medsci1sObjectsHaveTheirDonorsInOrder, {
	if ( !limen::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	if ( !limen::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	const auto& donors = ctx.donors( 605 );
	EXPECT_EQ( donors.size(), (size_t) 3 );
	if ( donors.size() == 3 ) { EXPECT_EQ( donors[0].id, -2656 ); EXPECT_EQ( donors[1].id, -2600 ); EXPECT_EQ( donors[2].id, -1431 ); }
	EXPECT_EQ( ctx.archetypeName( 605 ), limen::stl::string( "Blue Monkey" ) );
	EXPECT_EQ( ctx.archetypeName( 734 ), limen::stl::string( "MaleMedsci" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 1940 ) ), limen::stl::string( "BaseLight,LightSoundOn" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 1891 ) ), limen::stl::string( "TrapGravity,TriggerCollide" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 1081 ) ).find( "TransientCorpse" ), (size_t) 0 ); // (its own first)
	// a schema's waves once each
	size_t odd = 0; for ( const auto& [ id, schema ] : ctx.schemas ) odd += schema.wavs.size() % 2;
	EXPECT_GE( odd, (size_t) 1 );
})
// System Shock 2's weapons as the game has them: the pistol's settings (its clip, a standard bullet's 4, a burst of 3 from any setting's projectile, its
// ammo the standard clips'), the shotgun's slugs (8; 16 doubled), the wrench's bash and its swing (leftswing: 31 frames at 30 a second, its weapon
// made physical at the 20th), a small AP clip's kind and rounds; a shot of the pistol's heard; what stacks; the grenade launcher's grenade and its
// explosion
TEST(Lgs_ShockWeaponsAreTheGamesOwn, {
	if ( !limen::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) || !limen::vfs::exists( "game://Data/res/MOTIONS.CRF" ) ) return;
	auto motion = limen::vfs::mount( ext::zlib::createZipMount( "MOT://", "game://Data/res/MOTIONS.CRF", 1000 ), true );
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	if ( !limen::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	const auto idOf = [&]( const char* name ) { for ( const auto& [ id, named ] : ctx.archetypes ) if ( named == name && id < 0 ) return id; return 0; };
	ext::lgs::DarkObject pistol, shotgun, wrench, clip;
	impl::bindWeapon( ctx, idOf( "Pistol" ), pistol );
	impl::bindWeapon( ctx, idOf( "Shotgun" ), shotgun );
	impl::bindWeapon( ctx, idOf( "Wrench" ), wrench );
	impl::bindWeapon( ctx, idOf( "Small AP Clip" ), clip );
	EXPECT_TRUE( pistol.weapon.has_value() && pistol.weapon->settings.size() == 2 );
	if ( pistol.weapon && pistol.weapon->settings.size() == 2 ) {
		const auto& a = pistol.weapon->settings[0], & b = pistol.weapon->settings[1];
		EXPECT_EQ( a.clip, 12 ); EXPECT_NEAR( a.damage, 4.0f, 1.0e-4f ); EXPECT_NEAR( a.rate, 0.5f, 1.0e-4f ); EXPECT_TRUE( a.hits );
		EXPECT_EQ( a.ammo, limen::stl::string( "StdClip" ) ); // (its CombineType)
		EXPECT_EQ( b.burst, 3 ); EXPECT_NEAR( b.damage, 4.0f, 1.0e-4f );
		EXPECT_EQ( pistol.weapon->hand, limen::stl::string( "OBJ://atek_h.bin" ) );
		EXPECT_TRUE( a.alternates.size() == 2 && a.alternates[0] == "APClip" && a.alternates[1] == "HEClip" ); // (its AP, then HE rounds)
	}
	EXPECT_TRUE( shotgun.weapon.has_value() && shotgun.weapon->settings.size() == 2 );
	if ( shotgun.weapon && shotgun.weapon->settings.size() == 2 ) {
		EXPECT_NEAR( shotgun.weapon->settings[0].damage, 8.0f, 1.0e-4f );
		EXPECT_NEAR( shotgun.weapon->settings[1].damage, 16.0f, 1.0e-4f );
		EXPECT_EQ( shotgun.weapon->settings[0].ammo, limen::stl::string( "RifledSlug" ) );
	}
	EXPECT_TRUE( wrench.weapon.has_value() && wrench.weapon->melee );
	if ( wrench.weapon ) { EXPECT_NEAR( wrench.weapon->damage, 6.0f, 1.0e-4f ); EXPECT_NEAR( wrench.weapon->strike, 20.0f / 30.0f, 1.0e-4f ); EXPECT_NEAR( wrench.weapon->swing, 31.0f / 30.0f, 1.0e-4f ); }
	EXPECT_TRUE( clip.stack.has_value() );
	if ( clip.stack ) { EXPECT_EQ( clip.stack->kind, limen::stl::string( "APClip" ) ); EXPECT_EQ( clip.stack->count, 6 ); }
	// a med hypo and nanites stack by what they combine with
	ext::lgs::DarkObject hypo, nanites;
	impl::bindWeapon( ctx, idOf( "Med Patch" ), hypo );
	impl::bindWeapon( ctx, idOf( "10 Nanites" ), nanites );
	EXPECT_TRUE( hypo.stack && hypo.stack->kind == "MedPatch" && hypo.stack->count == 1 );
	EXPECT_TRUE( nanites.stack && nanites.stack->kind == "nanite" && nanites.stack->count == 10 );
	EXPECT_EQ( pistol.weapon ? pistol.weapon->settings[0].tags : limen::stl::string(), limen::stl::string( "AmmoType Std" ) );
	// its shot's schema's tags as the game has them: Event 0 is Shoot, WeaponMode a range (fire_pistol_std)
	bool heard = false;
	for ( const auto& [ id, schema ] : ctx.schemas ) heard = heard || ( schema.name == "fire_pistol_std" && schema.classTag == "Event Shoot, WeaponType Pistol, AmmoType Std, WeaponMode [0-1]" );
	EXPECT_TRUE( heard );
	// the damage kinds of its rounds (standard a bullet's, AP piercing, HE a blast); a robot's health and what it takes (Mechanical Vulnerability)
	if ( pistol.weapon && !pistol.weapon->settings.empty() ) {
		const auto& a = pistol.weapon->settings[0];
		EXPECT_EQ( a.hurts, (uint32_t) limen::damage::BULLET );
		EXPECT_TRUE( a.alternateHurts.size() == 2 && a.alternateHurts[0] == limen::damage::PIERCE && a.alternateHurts[1] == limen::damage::BLAST );
	}
	ext::lgs::DarkObject robot;
	robot.ai = "x"; // (an AI's)
	impl::bindWeapon( ctx, idOf( "Assault" ), robot );
	EXPECT_TRUE( robot.vitals.has_value() );
	if ( robot.vitals ) {
		EXPECT_NEAR( robot.vitals->health, 200.0f, 1.0e-4f );
		EXPECT_NEAR( robot.vitals->takes["emp"], 4.0f, 1.0e-4f );
		EXPECT_NEAR( robot.vitals->takes["pierce"], 4.0f, 1.0e-4f );
		EXPECT_NEAR( robot.vitals->takes["blast"], 0.5f, 1.0e-4f );
	}
	// the grenade launcher's first setting launches its first grenade (impact: slain as it hits), its Standard Explosion's 20 over 10 feet
	ext::lgs::DarkObject launcher;
	impl::bindWeapon( ctx, idOf( "Gren Launcher" ), launcher );
	EXPECT_TRUE( launcher.weapon && !launcher.weapon->settings.empty() && launcher.weapon->settings[0].projectile == idOf( "Normal Grenade Proj" ) );
	if ( launcher.weapon && !launcher.weapon->settings.empty() ) EXPECT_GT( launcher.weapon->settings[0].speed, 1.0f );
	ext::json::Value grenade;
	ext::json::decode( grenade, impl::projectileDescription( ctx, idOf( "Normal Grenade Proj" ) ) );
	const auto& explosive = grenade["metadata"]["explosive"];
	EXPECT_NEAR( explosive["damage"].as<float>( 0.0f ), 20.0f, 1.0e-4f );
	EXPECT_NEAR( explosive["radius"].as<float>( 0.0f ), 10.0f * 0.3048f, 1.0e-3f );
	EXPECT_TRUE( explosive["contact"].as<bool>( false ) );
})
// an archetype given as an item (dark-object://item/<id>.json, the spawn menu's Weapons): the pistol a gun with its clip and hand model, a med patch a
// use that heals, a wall none
// the game's file alone (no mission read after it) gives its schemas their sound tags, so what is made from it is heard by them: its pistol's shot finds
// its schema in them, the laser pistol's bolt flies (it has a model), the pistol's bullet strikes where it is aimed (it has none)
TEST(Lgs_TheGamesOwnFileTagsItsSchemasAndFliesWhatIsSeen, {
	if ( !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	const auto schemas = impl::soundSchemas( ctx );
	const auto* shot = limen::sound::schemaTagged( schemas, "WeaponType Pistol, AmmoType Std, WeaponMode 0, Event Shoot" );
	EXPECT_TRUE( shot && shot->name == "fire_pistol_std" );
	const auto idOf = [&]( const char* name ) { for ( const auto& [ id, named ] : ctx.archetypes ) if ( named == name && id < 0 ) return id; return 0; };
	ext::json::Value laser, pistol;
	ext::json::decode( laser, impl::itemDescription( ctx, idOf( "Laser Pistol" ) ) );
	ext::json::decode( pistol, impl::itemDescription( ctx, idOf( "Pistol" ) ) );
	EXPECT_EQ( laser["metadata"]["weapon"]["primary"]["kind"].as<limen::stl::string>( "" ), limen::stl::string( "projectile" ) );
	EXPECT_EQ( pistol["metadata"]["weapon"]["primary"]["kind"].as<limen::stl::string>( "" ), limen::stl::string( "hitscan" ) );
})

// what an AI says is its voice's (SpchVoice, Speech_DB): a once-grunt's (voncegrunt, or one of the voices under it) as it comes up to 1, spots
// the player, attacks, at the game's delays and the domain's priorities, its concepts' schemas that need no tags; a camera's (vcamera) as it
// comes back to calm
TEST(Lgs_WhatAnAISaysIsItsVoices, {
	if ( !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	EXPECT_GE( ctx.speech.voices.size(), size_t( 10 ) );
	EXPECT_TRUE( std::find( ctx.speech.concepts.begin(), ctx.speech.concepts.end(), "spotplayer" ) != ctx.speech.concepts.end() );
	const auto idOf = [&]( const char* name ) { for ( const auto& [ id, named ] : ctx.archetypes ) if ( named == name && id < 0 ) return id; return 0; };
	ext::lgs::DarkObject pipe;
	impl::bindWalker( ctx, idOf( "OG-Pipe" ), pipe );
	EXPECT_TRUE( pipe.walker.has_value() );
	if ( !pipe.walker ) return;
	const auto& lines = pipe.walker->senses.lines;
	for ( const char* event : { "alert 1", "found", "active", "die", "at 0" } ) EXPECT_TRUE( lines.count( event ) );
	if ( lines.count( "found" ) && lines.count( "alert 1" ) ) {
		const auto& found = lines.at( "found" );
		EXPECT_FALSE( found.sounds.empty() );
		if ( !found.sounds.empty() ) EXPECT_TRUE( found.sounds[0].starts_with( "schema:og" ) );
		EXPECT_NEAR( found.again[0], 10.0f, 1.0e-4f ); EXPECT_NEAR( found.again[1], 20.0f, 1.0e-4f );
		EXPECT_GT( found.priority, lines.at( "alert 1" ).priority ); // (spotting the player cuts short its coming up to 1)
	}
	ext::lgs::DarkObject camera;
	camera.ai = "Camera";
	impl::bindGuard( ctx, idOf( "Security Camera" ), camera, ext::lgs::Skeleton{}, "zz", "" );
	EXPECT_TRUE( camera.guard.has_value() );
	if ( camera.guard ) {
		EXPECT_TRUE( camera.guard->lines.count( "calm" ) );
		if ( camera.guard->lines.count( "calm" ) ) EXPECT_TRUE( camera.guard->lines.at( "calm" ).sounds == limen::stl::vector<limen::stl::string>{ "schema:cambak" } );
	}
})

// what an egg lets out is made from its archetype alone: a swarm flies 5 ft up, a cloud in no one's way, backs off 10 ft after it stings (its own
// stimulus its swing); a grub crawls at its AI_MoveSpeed, has weight, leaps within 15 ft; an overlord flies 10 ft up, at its AI_MoveSpeed
TEST(Lgs_AnEggsSwarmOrGrubIsMadeFromItsArchetype, {
	if ( !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	const auto idOf = [&]( const char* name ) { for ( const auto& [ id, named ] : ctx.archetypes ) if ( named == name && id < 0 ) return id; return 0; };
	ext::json::Value swarm, grub;
	ext::json::decode( swarm, impl::aiDescription( ctx, idOf( "Swarm" ) ) );
	ext::json::decode( grub, impl::aiDescription( ctx, idOf( "Grub" ) ) );
	auto& s = swarm["metadata"];
	EXPECT_EQ( s["npc"]["move"]["motor"].as<limen::stl::string>( "" ), limen::stl::string( "path" ) );
	EXPECT_NEAR( s["npc"]["move"]["above"].as<float>( 0.0f ), 5.0f * impl::darkToMeters, 1.0e-3f );
	EXPECT_NEAR( s["attack"]["withdraw"].as<float>( 0.0f ), 10.0f * impl::darkToMeters, 1.0e-3f );
	EXPECT_EQ( s["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "loot" ) );
	EXPECT_FALSE( s["sprite"]["image"].as<limen::stl::string>( "" ).empty() );
	auto& g = grub["metadata"];
	EXPECT_EQ( g["npc"]["move"]["motor"].as<limen::stl::string>( "" ), limen::stl::string( "body" ) );
	EXPECT_NEAR( g["attack"]["leap"]["reach"].as<float>( 0.0f ), 15.0f * impl::darkToMeters, 1.0e-3f );
	EXPECT_NEAR( g["npc"]["move"]["run"].as<float>( 0.0f ), 1.5f * 2.0f * impl::darkToMeters, 1.0e-3f );
	EXPECT_GT( g["physics"]["mass"].as<float>( 0.0f ), 0.0f );
	EXPECT_TRUE( impl::aiDescription( ctx, idOf( "OG-Pipe" ) ).empty() ); // (a creature's body is its mission's)
	// a goo egg's spits: its emitter a launcher of four Goo Projectiles, a tenth of a second apart
	ext::json::Value spits;
	ext::json::decode( spits, impl::corpseDescription( ctx, idOf( "Egg Goo Emitter" ) ) );
	auto& launcher = spits["metadata"]["launcher"];
	EXPECT_EQ( launcher["count"].as<uint32_t>( 0 ), 4u );
	EXPECT_NEAR( launcher["every"].as<float>( 0.0f ), 0.1f, 1.0e-4f );
	EXPECT_EQ( launcher["what"].as<limen::stl::string>( "" ), FMT_FORMAT( "dark-object://{}.json", idOf( "Goo Projectile" ) ) );
	ext::lgs::DarkObject overlord;
	impl::bindWalker( ctx, idOf( "Overlord" ), overlord );
	EXPECT_TRUE( overlord.walker.has_value() );
	if ( overlord.walker ) {
		EXPECT_NEAR( overlord.walker->above, 10.0f * impl::darkToMeters, 1.0e-3f );
		EXPECT_NEAR( overlord.walker->run, 1.4f * 2.0f * impl::darkToMeters, 1.0e-3f );
	}
})

TEST(Lgs_AShockArchetypeIsAnItemToGive, {
	if ( !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	const auto idOf = [&]( const char* name ) { for ( const auto& [ id, named ] : ctx.archetypes ) if ( named == name && id < 0 ) return id; return 0; };
	ext::json::Value pistol, patch;
	ext::json::decode( pistol, impl::itemDescription( ctx, idOf( "Pistol" ) ) );
	auto& gun = pistol["metadata"];
	EXPECT_EQ( gun["weapon"]["primary"]["kind"].as<limen::stl::string>( "" ), limen::stl::string( "hitscan" ) );
	EXPECT_EQ( gun["weapon"]["primary"]["clip"].as<int>( 0 ), 12 );
	EXPECT_TRUE( gun["item"]["take"].as<bool>( false ) && !gun["item"]["stowed"].as<bool>( true ) );
	EXPECT_FALSE( gun["item"]["view"]["model"].as<limen::stl::string>( "" ).empty() );
	EXPECT_FALSE( pistol.contains( "id" ) ); // (each made is its own)
	ext::json::decode( patch, impl::itemDescription( ctx, idOf( "Med Patch" ) ) );
	EXPECT_GT( patch["metadata"]["item"]["use"]["heal"].as<float>( 0.0f ), 0.0f );
	EXPECT_TRUE( impl::itemDescription( ctx, idOf( "Wall" ) ).empty() );
})
// what System Shock 2's robots and turrets leave as they die (their Corpse links): a maintenance robot its Delayed Explosion, which is its DebrisExp 75 ms
// on, a bitmap animation that goes off (re318_'s eleven frames at ten a second, 64 texels at 16 a foot, grown twice); a slug turret its wreck, a box of
// its model as heavy as Turret Corpses say
TEST(Lgs_ShockRobotsAndTurretsLeaveTheirCorpses, {
	if ( !limen::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) || !limen::vfs::exists( "game://Data/res/BITMAP.CRF" ) ) return;
	auto bitmaps = limen::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/BITMAP.CRF", 1000 ), true );
	auto meshes = limen::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/OBJ.CRF", 1000 ), true );
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	if ( !limen::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	const auto idOf = [&]( const char* name ) { for ( const auto& [ id, named ] : ctx.archetypes ) if ( named == name && id < 0 ) return id; return 0; };
	ext::lgs::DarkObject robot, turret;
	robot.ai = turret.ai = "an AI";
	impl::bindWeapon( ctx, idOf( "Maintenance" ), robot );
	impl::bindWeapon( ctx, idOf( "Slug Turret" ), turret );
	EXPECT_TRUE( robot.vitals && robot.vitals->corpses.size() == 1 && robot.vitals->corpses[0] == idOf( "Delayed Explosion" ) );
	EXPECT_TRUE( turret.vitals && !turret.vitals->corpses.empty() && turret.vitals->corpses[0] == idOf( "Slug Turret Corpse" ) );

	ext::json::Value debris, wreck;
	ext::json::decode( debris, impl::corpseDescription( ctx, idOf( "Delayed Explosion" ) ) );
	const auto& explosive = debris["metadata"]["explosive"];
	EXPECT_NEAR( explosive["fuse"].as<float>( 0.0f ), 0.075f, 1.0e-4f );
	EXPECT_TRUE( explosive["gone"].as<bool>( false ) );
	EXPECT_EQ( explosive["sprite"]["image"].as<limen::stl::string>( "" ), limen::stl::string( "OBJ://re318_.pcx#frames" ) );
	EXPECT_NEAR( explosive["sprite"]["seconds"].as<float>( 0.0f ), 1.1f, 1.0e-4f );
	EXPECT_NEAR( explosive["sprite"]["size"].as<float>( 0.0f ), 64.0f / 16.0f * 2.0f * 0.3048f, 1.0e-3f );
	EXPECT_EQ( explosive["sound"].as<limen::stl::string>( "" ), limen::stl::string( "tags:ExplosionType ExpHeDebris, Event Create" ) );
	pod::Image frames;
	EXPECT_TRUE( ext::lgs::loadFrames( frames, "OBJ://re318_.pcx" ) );
	EXPECT_EQ( frames.layers, (size_t) 11 );
	EXPECT_EQ( frames.pixels.size(), (size_t) 64 * 64 * 4 * 11 );
	// packed, a picture the engine reads (limen::editor's export, the add-on off): read back as it was, frames and all
	pod::Image picture;
	picture.filename = "zz.png";
	const auto png = limen::asset::pictureOf( frames );
	EXPECT_TRUE( limen::image::open( picture, png, "png" ) ); // (as the core image loader opens it)
	EXPECT_EQ( picture.layers, frames.layers );
	EXPECT_EQ( picture.size.x, frames.size.x );
	EXPECT_EQ( picture.size.y, frames.size.y );
	EXPECT_TRUE( picture.pixels == frames.pixels );
	EXPECT_EQ( limen::asset::pictureExportOf( "OBJ://re318_.pcx#frames" ), limen::asset::pictureExportOf( "OBJ://re318_.pcx" ).substr( 0, limen::asset::pictureExportOf( "OBJ://re318_.pcx" ).size() - 4 ) + ".frames.png" );

	ext::json::decode( wreck, impl::corpseDescription( ctx, idOf( "Slug Turret Corpse" ) ) );
	EXPECT_EQ( wreck["metadata"]["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_NEAR( wreck["metadata"]["physics"]["mass"].as<float>( 0.0f ), 1000.0f, 1.0e-3f ); // (PhysAttr: gravity 100, mass 1000)
	EXPECT_FALSE( wreck["metadata"].contains( "explosive" ) );
})
// a Dark object as the engine's classes, from what its importer read: doors, button scripts, the default frob, and its signals (`test DarkClass`)
#include <limen/ext/lgs/mis.h>
#include <limen/engine/instantiator/instantiator.h>
#include <algorithm>
#include <cmath>
namespace {
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { static const ext::json::Value none; return json.is_object() && json.contains( key ) ? json[key] : none; }
	// a Dark object as its importer reads it, written as the chunks' keys (`id`, `scripts`, `door`, `connections`, ...)
	ext::lgs::DarkObject darkOf( const char* text ) {
		ext::json::Value json;
		ext::json::decode( json, limen::stl::string( text ) );
		ext::lgs::DarkObject dark;
		dark.id = ::at( json, "id" ).as<int32_t>( -1 );
		dark.room = ::at( json, "is_room" ).as<bool>( false );
		dark.name = ::at( json, "name" ).as<limen::stl::string>( "" );
		dark.archetype = ::at( json, "archetype" ).as<limen::stl::string>( "Unknown" );
		dark.tags = ::at( json, "class_tags" ).as<limen::stl::string>( "" );
		dark.sound = ::at( ::at( json, "sound" ), "schema" ).as<limen::stl::string>( "" );
		for ( const auto& script : ::at( json, "scripts" ) ) dark.scripts.emplace_back( script.as<limen::stl::string>( "" ) );
		if ( const auto& door = ::at( json, "door" ); door.is_object() ) {
			auto& parsed = dark.door.emplace();
			parsed.rotating = ::at( door, "is_rotating" ).as<bool>( false );
			parsed.closed = ::at( door, "closed" ).as<float>( 0.0f );
			parsed.open = ::at( door, "open" ).as<float>( parsed.rotating ? 90.0f : 0.0f );
			parsed.speed = ::at( door, "speed" ).as<float>( 2.0f );
			parsed.axis = ::at( door, "axis" ).as<int32_t>( 2 );
			parsed.status = ::at( door, "status" ).as<int32_t>( 0 );
		}
		if ( const auto& ambient = ::at( json, "ambient" ); ambient.is_object() ) {
			auto& parsed = dark.ambient.emplace();
			parsed.schema = ::at( ambient, "schema" ).as<limen::stl::string>( "" );
			parsed.volume = ::at( ambient, "volume" ).as<float>( 0.0f );
			parsed.radius = ::at( ambient, "radius" ).as<float>( 0.0f );
			parsed.flags = ::at( ambient, "flags" ).as<int32_t>( 0 );
		}
		if ( const auto& models = ::at( json, "models" ); models.is_object() ) {
			auto& parsed = dark.models.emplace();
			for ( const auto& mesh : ::at( models, "meshes" ) ) parsed.meshes.emplace_back( mesh.as<limen::stl::string>( "" ) );
			parsed.rate = ::at( models, "rate" ).as<float>( 0.0f );
			parsed.animation = ::at( models, "animation" ).as<int32_t>( 0 );
			parsed.halt = ::at( models, "halt" ).as<int32_t>( 2 );
			parsed.misc = ::at( models, "misc" ).as<int32_t>( 0 );
			parsed.on = ::at( models, "on" ).as<bool>( false );
			parsed.frame = ::at( models, "frame" ).as<int32_t>( 0 );
		}
		dark.message = ::at( json, "message" ).as<limen::stl::string>( "" );
		if ( ::at( json, "locked" ).is_boolean() ) dark.locked = ::at( json, "locked" ).as<bool>( false );
		dark.delay = ::at( json, "delay_time" ).as<float>( 0.0f );
		dark.questName = ::at( json, "qb_name" ).as<limen::stl::string>( "" );
		dark.questValue = ::at( json, "qb_value" ).as<int32_t>( 1 );
		dark.tripFlags = ::at( json, "trip_flags" ).as<int32_t>( 0 );
		if ( ::at( json, "room_grav" ).is_number() ) dark.roomGrav = ::at( json, "room_grav" ).as<int32_t>( 0 );
		if ( ::at( json, "moving_terrain" ).is_object() ) dark.movingTerrain = ::at( ::at( json, "moving_terrain" ), "active" ).as<bool>( false );
		dark.ai = ::at( json, "ai" ).as<limen::stl::string>( "" );
		dark.frob = ::at( ::at( json, "frob" ), "world" ).as<int32_t>( 0 );
		const auto linksOf = [&]( const char* key, const char* id, limen::stl::vector<ext::lgs::DarkObject::Link>& out ) {
			for ( const auto& from : ::at( json, key ) ) {
				auto& link = out.emplace_back();
				link.flavor = ::at( from, "flavor" ).as<limen::stl::string>( "" );
				link.node = ::at( from, "target_node" ).as<limen::stl::string>( "" );
				if ( ::at( from, id ).is_number() ) link.object = ::at( from, id ).as<int32_t>( 0 );
				link.speed = ::at( from, "speed" ).as<float>( 0.0f );
				link.pause = ::at( from, "pause" ).as<float>( 0.0f );
				link.limit = ::at( from, "limit" ).as<bool>( true );
			}
		};
		linksOf( "connections", "target_id", dark.links );
		linksOf( "incoming_connections", "source_id", dark.from );
		return dark;
	}
	const pod::Behavior* behaviorNamed( const char* name ) {
		return limen::instantiator::behaviorOf( name );
	}
	// a dark object alone in an import of its own: the parsed object and its node's description
	struct Object {
		limen::graph::ImportContext import;
		ext::lgs::DarkObject dark;
		Object( const ext::lgs::DarkObject& from ) : dark( from ) { limen::graph::ownModel( import ).nodes.emplace_back(); }
		const pod::Node& node() { return import.model->nodes.front(); }
		limen::description::Builder& builder() { return limen::graph::builderOf( import, node() ); }
		// a description value, null if unset
		ext::json::Value key( const char* name ) { return limen::description::json( builder().draft().values, name ); }
		// any value under a prefix, e.g. `mover`
		bool has( const char* prefix ) {
			const limen::stl::string under = limen::stl::string( prefix ) + ".";
			for ( const auto& value : limen::description::valuesOf( builder().draft().values ) ) for ( const auto* path : limen::description::paths( value.hash ) ) if ( path->property->name.rfind( under, 0 ) == 0 ) return true;
			return false;
		}
		const limen::stl::vector<const pod::Behavior*>& behaviors() { return builder().draft().behaviors; }
	};
	Object object( const char* dark ) { return Object( ::darkOf( dark ) ); } // constructed in place: an import is not copyable
	bool describeClass( Object& o ) { return ext::lgs::describeClass( o.import, o.node(), o.dark ); }
	bool lists( Object& node, const char* behavior ) {
		const auto* named = ::behaviorNamed( behavior );
		return named && std::find( node.behaviors().begin(), node.behaviors().end(), named ) != node.behaviors().end();
	}
	bool listsAt( Object& node, size_t index, const char* behavior ) { return index < node.behaviors().size() && node.behaviors()[index] == ::behaviorNamed( behavior ); }
}
// what an object Contains is its inventory, by the contents' ids; what is contained is an item, stowed; a frob's Move makes an item where it lies
TEST(DarkClass_ContainsIsAnInventoryAndItsContentsAreStowedItems, {
	auto crate = object( R"({ "id": 70, "connections": [ { "flavor": "Contains", "target_node": "a", "target_id": 71 }, { "flavor": "Contains", "target_node": "b", "target_id": 72 }, { "flavor": "ControlDevice", "target_node": "c", "target_id": 73 } ] })" );
	EXPECT_TRUE( ::describeClass( crate ) );
	EXPECT_TRUE( ::lists( crate, "InventoryBehavior" ) );
	const auto items = crate.key( "inventory.items" );
	EXPECT_TRUE( items.is_array() && items.size() == 2 && items[0].as<limen::stl::string>( "" ) == "#71" && items[1].as<limen::stl::string>( "" ) == "#72" );
	EXPECT_FALSE( ::lists( crate, "ItemBehavior" ) );

	auto hypo = object( R"({ "id": 71, "archetype": "Medical Hypo", "incoming_connections": [ { "flavor": "Contains", "source_id": 70 } ] })" );
	EXPECT_TRUE( ::describeClass( hypo ) );
	EXPECT_TRUE( ::lists( hypo, "ItemBehavior" ) );
	EXPECT_TRUE( hypo.key( "item.stowed" ).as<bool>( false ) );
	EXPECT_TRUE( hypo.key( "item.name" ).as<limen::stl::string>( "" ) == "Medical Hypo" );

	auto lying = object( R"({ "id": 74, "archetype": "Nanites", "frob": { "world": 1 } })" );
	EXPECT_TRUE( ::describeClass( lying ) );
	EXPECT_TRUE( ::lists( lying, "ItemBehavior" ) );
	EXPECT_FALSE( lying.key( "item.stowed" ).as<bool>( true ) );
	auto scripted = object( R"({ "id": 75, "frob": { "world": 2 } })" );
	::describeClass( scripted );
	EXPECT_FALSE( ::lists( scripted, "ItemBehavior" ) );
})
TEST(DarkClass_ADoorIsAMoverItsLinksToldBySignals, {
	auto node = object( R"({ "id": 605, "scripts": [ "StdDoor" ], "class_tags": "DoorType Metal", "locked": true, "door": { "is_rotating": true, "closed": 0, "open": -90, "speed": 1.5707963, "axis": 2, "status": 1 } })" );
	EXPECT_TRUE( ::describeClass( node ) );
	EXPECT_TRUE( lists( node, "MoverBehavior" ) && lists( node, "AudioEmitterBehavior" ) );
	EXPECT_EQ( node.key( "mover.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "rotate" ) );
	EXPECT_NEAR( limen::vector::decode( node.key( "mover.axis" ), pod::Vector3f{} ).y, 1.0f, 1.0e-6f );
	EXPECT_NEAR( node.key( "mover.angle" ).as<float>( 0.0f ), -90.0f, 0.0f );
	EXPECT_NEAR( node.key( "mover.turnSpeed" ).as<float>( 0.0f ), 90.0f, 1.0e-3f ); // (its radians a second)
	EXPECT_NEAR( node.key( "mover.position" ).as<float>( 0.0f ), 1.0f, 0.0f ); // (status 1: open)
	EXPECT_TRUE( node.key( "mover.use" ).as<bool>( false ) ); // (StdDoor: a frob toggles it)
	EXPECT_TRUE( node.key( "mover.locked" ).as<bool>( false ) );
	EXPECT_EQ( node.key( "mover.sounds.opening" ).as<limen::stl::string>( "" ), limen::stl::string( "tags:DoorType Metal, Event StateChange, OpenState {state}, OldOpenState {old}" ) );
	const auto signals = node.key( "io.signals" );
	EXPECT_EQ( signals.size(), (size_t) 2 );
	EXPECT_EQ( signals[0].as<limen::stl::string>( "" ), limen::stl::string( "SwitchLink" ) );
	EXPECT_FALSE( ::describeClass( node ) ); // (once)
	// one that slides: its distance, the way it opens
	auto slider = object( R"({ "id": 7, "door": { "is_rotating": false, "closed": 0, "open": -2, "speed": 1, "axis": 0, "status": 0 } })" );
	EXPECT_TRUE( ::describeClass( slider ) );
	EXPECT_NEAR( limen::vector::decode( slider.key( "mover.direction" ), pod::Vector3f{} ).x, -1.0f, 1.0e-6f );
	EXPECT_NEAR( slider.key( "mover.distance" ).as<float>( 0.0f ), 2.0f, 0.0f );
	EXPECT_FALSE( slider.key( "mover.use" ).as<bool>( true ) ); // (no StdDoor)
	EXPECT_EQ( slider.key( "mover.sounds.closed" ).as<limen::stl::string>( "" ), limen::stl::string( "tags:Event StateChange, OpenState {state}, OldOpenState {old}" ) );
})
TEST(DarkClass_ButtonScriptsAndTheDefaultFrobAreButtons, {
	auto momentary = object( R"({ "id": 1, "scripts": [ "basebutton" ], "class_tags": "Button Panel", "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( momentary ) );
	EXPECT_EQ( momentary.key( "button.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "momentary" ) );
	EXPECT_TRUE( momentary.key( "button.use" ).as<bool>( false ) );
	EXPECT_EQ( momentary.key( "button.sounds.press" ).as<limen::stl::string>( "" ), limen::stl::string( "tags:Button Panel, Event Activate" ) );
	EXPECT_FALSE( lists( momentary, "MoverBehavior" ) );
	auto toggle = object( R"({ "id": 2, "scripts": [ "TrapTweq" ], "frob": { "world": 0 } })" );
	EXPECT_TRUE( ::describeClass( toggle ) );
	EXPECT_EQ( toggle.key( "button.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "toggle" ) );
	EXPECT_FALSE( toggle.key( "button.use" ).as<bool>( true ) ); // (its frob runs no script)
	auto card = object( R"({ "id": 3, "scripts": [ "TweqLockedButton" ], "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( card ) );
	EXPECT_TRUE( card.key( "button.locked" ).as<bool>( false ) ); // (no Locked: a card's)
	EXPECT_EQ( card.key( "button.sounds.locked" ).as<limen::stl::string>( "" ), limen::stl::string( "schema:cardfail" ) );
	auto frob = object( R"({ "id": 4, "scripts": [ "TrapSpawn" ], "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( frob ) );
	EXPECT_EQ( frob.key( "button.sounds.press" ).as<limen::stl::string>( "" ), limen::stl::string( "tags:Event StateChange" ) );
	auto light = object( R"({ "id": 5, "scripts": [ "BaseLight" ], "frob": { "world": 2 } })" ); // (its script takes its frob)
	EXPECT_TRUE( ::describeClass( light ) ); // (its signals)
	EXPECT_FALSE( light.has( "button" ) );
	auto room = object( R"({ "id": 620, "is_room": true })" );
	EXPECT_FALSE( ::describeClass( room ) );
	EXPECT_FALSE( room.has( "io" ) );
})
// the relay traps are one Relay of what they say (forwarding, at once again), a quest bit's scripts a QuestBit of its QBName and QBVal (`test DarkClass`)
TEST(DarkClass_RelayTrapsAreRelaysAndQuestBitScriptsQuestBits, {
	auto delay = object( R"({ "id": 1189, "scripts": [ "trapdelay", "TrapInverter" ], "delay_time": 2.5 })" );
	EXPECT_TRUE( ::describeClass( delay ) );
	EXPECT_TRUE( lists( delay, "RelayBehavior" ) );
	EXPECT_NEAR( delay.key( "relay.delay" ).as<float>( 0.0f ), 2.5f, 0.0f );
	EXPECT_TRUE( delay.key( "relay.invert" ).as<bool>( false ) );
	EXPECT_TRUE( delay.key( "relay.forward" ).as<bool>( false ) );
	EXPECT_EQ( delay.key( "relay.refire" ).as<limen::stl::string>( "" ), limen::stl::string( "fast" ) );
	EXPECT_TRUE( delay.key( "relay.once" ).is_null() );
	EXPECT_FALSE( ::describeClass( delay ) ); // (once)
	auto plain = object( R"({ "id": 2, "scripts": [ "TrapDelay" ] })" );
	::describeClass( plain );
	EXPECT_NEAR( plain.key( "relay.delay" ).as<float>( -1.0f ), 0.0f, 0.0f ); // (no DelayTime: none)
	auto once = object( R"({ "id": 3, "scripts": [ "OnceRouter" ] })" );
	::describeClass( once );
	EXPECT_TRUE( once.key( "relay.once" ).as<bool>( false ) );
	auto all = object( R"({ "id": 4, "scripts": [ "RequireAllTrap" ] })" );
	::describeClass( all );
	EXPECT_EQ( all.key( "relay.require" ).as<limen::stl::string>( "" ), limen::stl::string( "all" ) );
	auto filter = object( R"({ "id": 5, "scripts": [ "TrapQBNegFilter" ], "qb_name": "CorePower" })" );
	::describeClass( filter );
	EXPECT_EQ( filter.key( "relay.require" ).as<limen::stl::string>( "" ), limen::stl::string( "notQuest" ) );
	EXPECT_EQ( filter.key( "relay.quest" ).as<limen::stl::string>( "" ), limen::stl::string( "CorePower" ) );
	EXPECT_FALSE( lists( filter, "QuestBitBehavior" ) );
	// TrapQBSet: a QuestBit (set before it passes on) and a Relay
	auto set = object( R"({ "id": 6, "scripts": [ "TrapQBSet" ], "qb_name": "note_2_3", "qb_value": 2 })" );
	EXPECT_TRUE( ::describeClass( set ) );
	EXPECT_TRUE( lists( set, "QuestBitBehavior" ) && lists( set, "RelayBehavior" ) );
	EXPECT_EQ( set.key( "quest.name" ).as<limen::stl::string>( "" ), limen::stl::string( "note_2_3" ) );
	EXPECT_EQ( set.key( "quest.value" ).as<int>( 0 ), 2 );
	EXPECT_FALSE( set.key( "quest.use" ).as<bool>( true ) );
	EXPECT_TRUE( listsAt( set, 0, "QuestBitBehavior" ) );
	// FrobQB: a Button and a QuestBit a frob sets
	auto frob = object( R"({ "id": 7, "scripts": [ "FrobQB" ], "qb_name": "wattsy", "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( frob ) );
	EXPECT_TRUE( lists( frob, "QuestBitBehavior" ) && lists( frob, "ButtonBehavior" ) );
	EXPECT_FALSE( lists( frob, "RelayBehavior" ) );
	EXPECT_TRUE( frob.key( "quest.use" ).as<bool>( false ) );
	EXPECT_EQ( frob.key( "quest.value" ).as<int>( 0 ), 1 ); // (no QBVal: 1)
	EXPECT_EQ( frob.key( "button.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "momentary" ) );
	// one with a Button set before its relay: the relay is added, the Button left as it is
	auto button = object( R"({ "id": 8, "scripts": [ "ElevatorButton" ], "frob": { "world": 2 } })" );
	button.builder().set( "button.mode", "toggle" ).behavior( "ButtonBehavior" );
	EXPECT_TRUE( ::describeClass( button ) );
	EXPECT_TRUE( lists( button, "RelayBehavior" ) );
	EXPECT_EQ( button.key( "button.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "toggle" ) );
	EXPECT_EQ( button.behaviors().size(), (size_t) 2 );
})
// TweqModels is a Flipbook of its models' meshes: one that goes on loops if it wraps, else bounces, one that stops returns after one bounce if it says
// so; TrapTweq's signals step it forward and back (the other way with negative logic) and make no Button of it; TrapEmail passes its signals on
TEST(DarkClass_TweqModelsAreFlipbooksTrapTweqDrivesThemAndTrapEmailPassesOn, {
	auto window = object( R"({ "id": 464, "scripts": [ "TrapTweq" ], "models": { "meshes": [ "OBJ://wnd24.bin", "OBJ://wndw126.bin" ], "rate": 0.064, "animation": 2, "halt": 2 } })" );
	EXPECT_TRUE( ::describeClass( window ) );
	EXPECT_TRUE( lists( window, "FlipbookBehavior" ) );
	EXPECT_FALSE( window.has( "button" ) );
	EXPECT_EQ( window.key( "flipbook.models" ).size(), (size_t) 2 );
	EXPECT_NEAR( window.key( "flipbook.rate" ).as<float>( 0.0f ), 0.064f, 1.0e-6f );
	EXPECT_EQ( window.key( "flipbook.end" ).as<limen::stl::string>( "" ), limen::stl::string( "stop" ) );
	EXPECT_EQ( window.key( "flipbook.signals" ).as<limen::stl::string>( "" ), limen::stl::string( "forward" ) );
	EXPECT_FALSE( window.key( "flipbook.on" ).as<bool>( true ) );
	auto inverted = object( R"({ "id": 1, "scripts": [ "TweqTrap" ], "models": { "meshes": [ "a", "b" ], "misc": 128, "animation": 8 } })" );
	::describeClass( inverted );
	EXPECT_EQ( inverted.key( "flipbook.signals" ).as<limen::stl::string>( "" ), limen::stl::string( "inverted" ) );
	EXPECT_EQ( inverted.key( "flipbook.end" ).as<limen::stl::string>( "" ), limen::stl::string( "return" ) );
	auto loops = object( R"({ "id": 2, "models": { "meshes": [ "a", "b" ], "halt": 3, "animation": 4, "on": true } })" );
	::describeClass( loops );
	EXPECT_EQ( loops.key( "flipbook.end" ).as<limen::stl::string>( "" ), limen::stl::string( "loop" ) );
	EXPECT_TRUE( loops.key( "flipbook.signals" ).is_null() ); // (no TrapTweq: not driven by signals)
	EXPECT_TRUE( loops.key( "flipbook.on" ).as<bool>( false ) );
	auto bounces = object( R"({ "id": 3, "models": { "meshes": [ "a", "b" ], "halt": 3 } })" );
	::describeClass( bounces );
	EXPECT_EQ( bounces.key( "flipbook.end" ).as<limen::stl::string>( "" ), limen::stl::string( "bounce" ) );
	auto email = object( R"({ "id": 638, "scripts": [ "TrapEmail" ] })" );
	EXPECT_TRUE( ::describeClass( email ) );
	EXPECT_TRUE( lists( email, "RelayBehavior" ) );
	// an egg opens as it is turned on, its tripwire's (GrubEgg, SwarmerEgg, GooEgg): its model tweq stepped forward, no button of it
	auto egg = object( R"({ "id": 627, "scripts": [ "GrubEgg" ], "models": { "meshes": [ "OBJ://eggcl.bin", "OBJ://eggop.bin" ], "halt": 2, "animation": 0, "misc": 1 } })" );
	EXPECT_TRUE( ::describeClass( egg ) );
	EXPECT_EQ( egg.key( "flipbook.signals" ).as<limen::stl::string>( "" ), limen::stl::string( "forward" ) );
	EXPECT_FALSE( egg.has( "button" ) );
})
// a log (System Shock 2's e-mail or audio log, bindLog's): a TrapEmail's is a Log played by its signal, still passing them on; a log disc's
// played by a use and gone after; an EmailRoom's room box played as the player comes in; none with no log
TEST(DarkClass_ALogIsPlayedByATrapsSignalALogDiscsUseAndARoomsEntering, {
	const auto logged = []( const char* json, const char* id ) {
		auto dark = ::darkOf( json );
		ext::lgs::DarkObject::Log log; log.id = id; log.title = "POLITO 12.JUL.14\nre: Keycodes"; log.sound = "SND://vemails/english/em0202.wav"; log.seconds = 15.4f;
		dark.log = log;
		return Object( dark );
	};
	auto trap = logged( R"({ "id": 1276, "scripts": [ "TrapEmail" ] })", "Em0201" );
	EXPECT_TRUE( ::describeClass( trap ) );
	EXPECT_TRUE( lists( trap, "LogBehavior" ) && lists( trap, "RelayBehavior" ) );
	EXPECT_EQ( trap.key( "log.id" ).as<limen::stl::string>( "" ), limen::stl::string( "Em0201" ) );
	EXPECT_NEAR( trap.key( "log.seconds" ).as<float>( 0.0f ), 15.4f, 1.0e-4f );
	EXPECT_FALSE( trap.key( "log.use" ).as<bool>( false ) );
	auto disc = logged( R"({ "id": 526, "scripts": [ "LogDiscScript" ] })", "Log0223" );
	EXPECT_TRUE( ::describeClass( disc ) );
	EXPECT_TRUE( disc.key( "log.use" ).as<bool>( false ) && disc.key( "log.take" ).as<bool>( false ) );
	auto room = logged( R"({ "id": 713, "is_room": true, "scripts": [ "EmailRoom" ] })", "Em0206" );
	EXPECT_TRUE( ::describeClass( room ) );
	EXPECT_TRUE( lists( room, "LogBehavior" ) );
	EXPECT_TRUE( room.key( "log.enter" ).as<bool>( false ) );
	auto bare = Object( ::darkOf( R"({ "id": 714, "is_room": true })" ) );
	EXPECT_FALSE( ::describeClass( bare ) );
})
// a tripwire (an edge trigger's body) is a Trigger of its TripFlags; destroying and teleporting traps take out or move what their links point at (`test DarkClass`)
TEST(DarkClass_TripwiresAreTriggersAndTrapsRemoveOrTeleportWhatTheyLinkTo, {
	const auto tripwire = []( int flags, const char* scripts = "[ \"TrapNewTripwire\" ]" ) {
		auto dark = ::darkOf( FMT_FORMAT( R"({{ "id": 435, "scripts": {}, "trip_flags": {} }})", scripts, flags ).c_str() );
		dark.trigger = true; // its body is an edge trigger
		return Object( dark );
	};
	auto both = tripwire( 35 ); // (enter, exit, the player)
	EXPECT_TRUE( ::describeClass( both ) );
	EXPECT_TRUE( lists( both, "TriggerBehavior" ) );
	EXPECT_EQ( both.key( "trigger.who" ).as<int>( 0 ), 1 );
	EXPECT_EQ( both.key( "trigger.enter" ).as<limen::stl::string>( "" ), limen::stl::string( "on" ) );
	EXPECT_EQ( both.key( "trigger.exit" ).as<limen::stl::string>( "" ), limen::stl::string( "on" ) ); // (as the glue did: on as it leaves too)
	EXPECT_FALSE( both.key( "trigger.once" ).as<bool>( true ) );
	EXPECT_FALSE( ::describeClass( both ) ); // (once)
	auto once = tripwire( 41 ); // (enter, once, the player)
	::describeClass( once );
	EXPECT_EQ( once.key( "trigger.exit" ).as<limen::stl::string>( "" ), limen::stl::string( "off" ) );
	EXPECT_TRUE( once.key( "trigger.once" ).as<bool>( false ) );
	auto mono = tripwire( 45 );
	::describeClass( mono );
	EXPECT_TRUE( mono.key( "trigger.mono" ).as<bool>( false ) );
	auto anything = tripwire( 17 ); // (enter, inverted, anything that moves)
	::describeClass( anything );
	EXPECT_EQ( anything.key( "trigger.who" ).as<int>( 0 ), 1 | 2 | 8 );
	EXPECT_TRUE( anything.key( "trigger.invert" ).as<bool>( false ) );
	auto none = tripwire( 0 );
	::describeClass( none );
	EXPECT_EQ( none.key( "trigger.enter" ).as<limen::stl::string>( "" ), limen::stl::string( "on" ) ); // (none: enter)
	auto exits = tripwire( 2 );
	::describeClass( exits );
	EXPECT_EQ( exits.key( "trigger.enter" ).as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	EXPECT_EQ( exits.key( "trigger.exit" ).as<limen::stl::string>( "" ), limen::stl::string( "on" ) );
	auto room = tripwire( 0, "[ \"ZeroGravRoom\" ]" );
	room.dark.roomGrav = 25;
	::describeClass( room );
	EXPECT_TRUE( lists( room, "GravityBehavior" ) );
	EXPECT_EQ( room.key( "trigger.who" ).as<int>( 0 ), 64 );
	EXPECT_NEAR( room.key( "gravity.scale" ).as<float>( 1.0f ), 0.25f, 1.0e-6f );
	auto box = object( R"({ "id": 619, "is_room": true })" ); // (a room's box: no Trigger)
	box.dark.trigger = true;
	EXPECT_FALSE( ::describeClass( box ) );
	EXPECT_FALSE( box.has( "trigger" ) );
	auto duct = object( R"({ "id": 1891, "scripts": [ "TrapGravity", "TriggerCollide" ] })" ); // (its own gravity as it is turned on: no volume)
	::describeClass( duct );
	EXPECT_FALSE( lists( duct, "TriggerBehavior" ) || lists( duct, "GravityBehavior" ) );
	// traps
	auto destroyer = object( R"({ "id": 366, "scripts": [ "TrapDestroyer" ], "connections": [ { "flavor": "SwitchLink", "target_node": "New Tripwire", "target_id": 316 } ] })" );
	EXPECT_TRUE( ::describeClass( destroyer ) );
	EXPECT_TRUE( lists( destroyer, "RemoveBehavior" ) );
	EXPECT_TRUE( destroyer.key( "remove.linked" ).as<bool>( false ) );
	EXPECT_FALSE( destroyer.key( "remove.dynamic" ).as<bool>( true ) );
	auto terminator = object( R"({ "id": 1163, "scripts": [ "Trapterminator" ] })" );
	::describeClass( terminator );
	EXPECT_TRUE( terminator.key( "remove.linked" ).as<bool>( false ) );
	auto byName = object( R"({ "id": 9, "scripts": [ "DestroyAllByName" ], "connections": [ { "flavor": "SwitchLink", "target_node": "Cylinder Light", "target_id": 1323 } ] })" );
	::describeClass( byName );
	EXPECT_EQ( byName.key( "remove.targets" ).as<limen::stl::string>( "" ), limen::stl::string( "Cylinder Light" ) );
	EXPECT_TRUE( byName.key( "remove.linked" ).is_null() );
	auto teleport = object( R"({ "id": 1245, "scripts": [ "TrapTeleport" ] })" );
	EXPECT_TRUE( ::describeClass( teleport ) );
	EXPECT_TRUE( lists( teleport, "TeleportBehavior" ) );
	EXPECT_EQ( teleport.key( "teleport.who" ).as<limen::stl::string>( "" ), limen::stl::string( "linked" ) );
	auto slayer = object( R"({ "id": 610, "scripts": [ "turret", "TriggerDestroy" ] })" ); // (its links told as it is destroyed: not a volume)
	::describeClass( slayer );
	EXPECT_FALSE( lists( slayer, "RemoveBehavior" ) || lists( slayer, "TriggerBehavior" ) );
})
// moving terrain, by MovingTerrain or a TPathInit link for older exports, is a lift from its TPathInit leg by leg to its TPathNext, moving if active
// its TerrPts are path nodes; the TPath link onward gives each leg's speed, pause and path limit
TEST(DarkClass_MovingTerrainIsALiftAndItsTerrPtsItsNodes, {
	auto lift = object( R"({ "id": 1853, "moving_terrain": { "active": true }, "scripts": [ "BaseElevator" ], "connections": [ { "flavor": "TPathInit", "target_id": 1859 }, { "flavor": "TPathNext", "target_id": 1860 } ] })" );
	EXPECT_TRUE( ::describeClass( lift ) );
	EXPECT_TRUE( lists( lift, "PathFollowerBehavior" ) );
	EXPECT_EQ( lift.key( "follower.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "elevator" ) );
	EXPECT_EQ( lift.key( "follower.first" ).as<limen::stl::string>( "" ), limen::stl::string( "#1859" ) );
	EXPECT_EQ( lift.key( "follower.target" ).as<limen::stl::string>( "" ), limen::stl::string( "TPathNext" ) );
	EXPECT_NEAR( lift.key( "follower.speed" ).as<float>( 0.0f ), 2.0f, 0.0f ); // (active: it goes from the start)
	EXPECT_EQ( lift.key( "follower.facing" ).as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	auto still = object( R"({ "id": 548, "moving_terrain": { "active": false }, "connections": [ { "flavor": "TPathInit", "target_id": 552 } ] })" );
	::describeClass( still );
	EXPECT_NEAR( still.key( "follower.speed" ).as<float>( 1.0f ), 0.0f, 0.0f );
	auto older = object( R"({ "id": 601, "connections": [ { "flavor": "TPathInit", "target_id": 262 }, { "flavor": "TPathNext", "target_id": 263 } ] })" );
	::describeClass( older );
	EXPECT_TRUE( lists( older, "PathFollowerBehavior" ) );
	auto walls = object( R"({ "id": 1852, "moving_terrain": { "active": false }, "scripts": [ "BaseElevator" ] })" ); // (moving terrain with no path: a lift's walls)
	::describeClass( walls );
	EXPECT_FALSE( lists( walls, "PathFollowerBehavior" ) );
	auto point = object( R"({ "id": 1859, "connections": [ { "flavor": "TPath", "target_id": 1860, "speed": 1.8288, "pause": 0.25, "limit": true } ], "incoming_connections": [ { "flavor": "TPathInit", "source_id": 1853 } ] })" );
	EXPECT_TRUE( ::describeClass( point ) );
	EXPECT_TRUE( lists( point, "PathNodeBehavior" ) );
	EXPECT_EQ( point.key( "pathNode.next" ).as<limen::stl::string>( "" ), limen::stl::string( "TPath" ) );
	EXPECT_EQ( point.key( "pathNode.alternate" ).as<limen::stl::string>( "x" ), limen::stl::string( "" ) );
	EXPECT_NEAR( point.key( "pathNode.speed" ).as<float>( 0.0f ), 1.8288f, 1.0e-6f );
	EXPECT_NEAR( point.key( "pathNode.wait" ).as<float>( 0.0f ), 0.25f, 1.0e-6f );
	EXPECT_TRUE( point.key( "pathNode.stop" ).as<bool>( false ) );
	auto on = object( R"({ "id": 389, "connections": [ { "flavor": "TPath", "target_id": 396, "speed": 2.4384, "pause": 0, "limit": false } ] })" );
	::describeClass( on );
	EXPECT_FALSE( on.key( "pathNode.stop" ).as<bool>( true ) ); // (no path limit: on past it)
	auto end = object( R"({ "id": 396, "incoming_connections": [ { "flavor": "TPath", "source_id": 389 }, { "flavor": "TPathNext", "source_id": 1889 } ] })" );
	EXPECT_TRUE( ::describeClass( end ) );
	EXPECT_TRUE( lists( end, "PathNodeBehavior" ) );
	EXPECT_TRUE( end.key( "pathNode.speed" ).is_null() );
	auto unlimited = object( R"({ "id": 263, "connections": [ { "flavor": "TPath", "target_id": 262, "speed": 1.8288, "pause": 0 } ] })" ); // (no path limit read)
	::describeClass( unlimited );
	EXPECT_TRUE( unlimited.key( "pathNode.stop" ).as<bool>( false ) ); // (a leg at a time, as the glue went)
})
// a switched light is a LightControl of its children's lights and its own layer, used where its frob runs a script, sounding its kind's Activate; LightSoundOn
// hums too, its ObjSoundName's schema (`test DarkClass`)
TEST(DarkClass_ASwitchedLightIsALightControlAndOneThatHumsAnAmbientSoundToo, {
	auto light = object( R"({ "id": 1940, "scripts": [ "BaseLight", "LightSoundOn" ], "class_tags": "Light Lamp", "frob": { "world": 2 }, "sound": { "schema": "lamp_hum" } })" );
	EXPECT_TRUE( ::describeClass( light ) );
	EXPECT_TRUE( lists( light, "LightControlBehavior" ) && lists( light, "AmbientSoundBehavior" ) && lists( light, "AudioEmitterBehavior" ) );
	EXPECT_EQ( light.key( "lightControl.lights" ).as<limen::stl::string>( "" ), limen::stl::string( "children" ) );
	EXPECT_EQ( light.key( "lightControl.layer" ).as<int>( -1 ), 1940 );
	EXPECT_TRUE( light.key( "lightControl.use" ).as<bool>( false ) );
	EXPECT_EQ( light.key( "lightControl.sound" ).as<limen::stl::string>( "" ), limen::stl::string( "tags:Light Lamp, Event Activate" ) );
	EXPECT_EQ( light.key( "ambientSound.sound" ).as<limen::stl::string>( "" ), limen::stl::string( "schema:lamp_hum" ) );
	EXPECT_EQ( light.key( "ambientSound.loop" ).as<limen::stl::string>( "" ), limen::stl::string( "yes" ) );
	EXPECT_FALSE( light.has( "button" ) );
	auto plain = object( R"({ "id": 7, "scripts": [ "BaseLight" ], "frob": { "world": 0 } })" );
	EXPECT_TRUE( ::describeClass( plain ) );
	EXPECT_FALSE( plain.key( "lightControl.use" ).as<bool>( true ) ); // (its frob runs no script)
	EXPECT_FALSE( plain.has( "ambientSound" ) );
})
// AmbientHacked is an AmbientSound of its schema: volume in millibels, unset a fifth; radius, unset by the game's volume rule; flags 1 everywhere, 4 off,
// 16 a song marker, not a sound; a sound trap plays its SoundDescription link's or ObjSoundName's schema once, everywhere; ObjSoundName alone is none
TEST(DarkClass_AmbientsAndSoundTrapsAreAmbientSounds, {
	auto ambient = object( R"({ "id": 10, "ambient": { "schema": "amb_hum", "volume": -1000, "radius": 6.096, "flags": 4 } })" );
	EXPECT_TRUE( ::describeClass( ambient ) );
	EXPECT_EQ( ambient.key( "ambientSound.sound" ).as<limen::stl::string>( "" ), limen::stl::string( "schema:amb_hum" ) );
	EXPECT_FALSE( ambient.key( "ambientSound.on" ).as<bool>( true ) );
	EXPECT_TRUE( ambient.key( "ambientSound.spatial" ).as<bool>( false ) );
	EXPECT_NEAR( ambient.key( "ambientSound.volume" ).as<float>( 0.0f ), std::pow( 10.0f, -0.5f ), 1.0e-5f );
	EXPECT_NEAR( ambient.key( "ambientSound.radius" ).as<float>( 0.0f ), 6.096f, 1.0e-5f );
	auto quiet = object( R"({ "id": 11, "ambient": { "schema": "amb_wind", "volume": 0, "radius": 0, "flags": 1 } })" ); // (no volume, no radius, everywhere)
	EXPECT_TRUE( ::describeClass( quiet ) );
	EXPECT_NEAR( quiet.key( "ambientSound.volume" ).as<float>( 0.0f ), 0.2f, 1.0e-6f );
	EXPECT_FALSE( quiet.key( "ambientSound.spatial" ).as<bool>( true ) );
	EXPECT_TRUE( quiet.key( "ambientSound.radius" ).is_null() );
	auto song = object( R"({ "id": 12, "ambient": { "schema": "m_song", "flags": 16 } })" );
	::describeClass( song );
	EXPECT_FALSE( song.has( "ambientSound" ) );
	auto trap = object( R"({ "id": 13, "scripts": [ "TrapSound" ], "sound": { "schema": "alarm" }, "connections": [ { "flavor": "SoundDescription", "target_node": "UnknownSchema" } ] })" );
	EXPECT_TRUE( ::describeClass( trap ) );
	EXPECT_EQ( trap.key( "ambientSound.sound" ).as<limen::stl::string>( "" ), limen::stl::string( "schema:alarm" ) );
	EXPECT_FALSE( trap.key( "ambientSound.on" ).as<bool>( true ) );
	EXPECT_EQ( trap.key( "ambientSound.loop" ).as<limen::stl::string>( "" ), limen::stl::string( "no" ) );
	EXPECT_FALSE( trap.key( "ambientSound.spatial" ).as<bool>( true ) );
	auto described = object( R"({ "id": 14, "scripts": [ "TrapSoundAmb" ], "connections": [ { "flavor": "SoundDescription", "target_node": "klaxon" } ] })" );
	::describeClass( described );
	EXPECT_EQ( described.key( "ambientSound.sound" ).as<limen::stl::string>( "" ), limen::stl::string( "schema:klaxon" ) );
	auto named = object( R"({ "id": 15, "sound": { "schema": "crate_hit" } })" );
	::describeClass( named );
	EXPECT_FALSE( named.has( "ambientSound" ) );
})
// a message trap is a TextMessage of its UseMsg, used where its frob runs a script; stacked with a delay (ENG2's Trigger Delay) it is a Relay too, scripts
// of one class are one of it, and its class is its archetype's name (`test DarkClass`)
TEST(DarkClass_StackedScriptsAreEachTheirClassesOnce, {
	auto message = object( R"({ "id": 284, "archetype": "Message Trap", "scripts": [ "TrapMessage" ], "message": "Fluidics Control Offline.", "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( message ) );
	EXPECT_TRUE( lists( message, "TextMessageBehavior" ) );
	EXPECT_EQ( message.key( "textMessage.text" ).as<limen::stl::string>( "" ), limen::stl::string( "Fluidics Control Offline." ) );
	EXPECT_TRUE( message.key( "textMessage.use" ).as<bool>( false ) );
	EXPECT_FALSE( message.has( "button" ) ); // (its frob is its own)
	EXPECT_EQ( message.key( "io.kind" ).as<limen::stl::string>( "" ), limen::stl::string( "Message Trap" ) );
	EXPECT_FALSE( ::describeClass( message ) ); // (once)
	auto delayed = object( R"({ "id": 393, "archetype": "Trigger Delay", "scripts": [ "TrapDelay", "trapmessage", "TRAPMESSAGE" ], "delay_time": 2, "message": "This lift is malfunctioning." })" );
	EXPECT_TRUE( ::describeClass( delayed ) );
	EXPECT_EQ( delayed.behaviors().size(), (size_t) 2 );
	EXPECT_TRUE( listsAt( delayed, 0, "RelayBehavior" ) ); // (first)
	EXPECT_TRUE( listsAt( delayed, 1, "TextMessageBehavior" ) );
	EXPECT_NEAR( delayed.key( "relay.delay" ).as<float>( 0.0f ), 2.0f, 0.0f );
	EXPECT_FALSE( delayed.key( "textMessage.use" ).as<bool>( true ) );
	auto unknown = object( R"({ "id": 9, "archetype": "Unknown" })" );
	::describeClass( unknown );
	EXPECT_TRUE( unknown.key( "io.kind" ).is_null() );
	// one class of two scripts: one Button; one LightControl and one AmbientSound
	auto button = object( R"({ "id": 10, "scripts": [ "TweqDepressable", "BaseButton" ], "frob": { "world": 2 } })" );
	::describeClass( button );
	EXPECT_EQ( button.key( "button.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "momentary" ) );
	EXPECT_EQ( button.behaviors().size(), (size_t) 2 ); // (ButtonBehavior, AudioEmitterBehavior)
	auto light = object( R"({ "id": 11, "scripts": [ "LightSoundOn", "BaseLight" ] })" );
	::describeClass( light );
	EXPECT_TRUE( lists( light, "LightControlBehavior" ) && lists( light, "AmbientSoundBehavior" ) );
	EXPECT_EQ( light.behaviors().size(), (size_t) 3 );
})
// a camera with its CameraAlert script's models looks as alert as it is: its skins green, yellow and red, green calm and at 1, yellow at 2, red at 3;
// broken once dead
TEST(DarkClass_ACamerasLooksAreItsAlertModels, {
	auto dark = ::darkOf( R"({ "id": 69, "ai": "camera", "scripts": [ "basemonster", "cameraalert" ] })" );
	dark.guard.emplace(); dark.guard->camera = true;
	dark.alertModels = { "OBJ://camgrn.bin", "OBJ://camyel.bin", "OBJ://camred.bin", "OBJ://camdam.bin" };
	Object camera( dark );
	::describeClass( camera );
	EXPECT_TRUE( lists( camera, "AnimatedBehavior" ) && lists( camera, "AlarmBehavior" ) );
	EXPECT_EQ( camera.key( "animated.skins" ).size(), (size_t) 4 );
	EXPECT_EQ( camera.key( "npc.death.skin" ).as<int32_t>( -1 ), 3 ); // (broken: camdam)
	const auto skins = camera.key( "npc.skins" );
	EXPECT_TRUE( skins.size() == 4 && skins[2].as<int32_t>( -1 ) == 1 && skins[3].as<int32_t>( -1 ) == 2 );
})
// an AI's frob (a creature's, a camera's, a turret's) is its AI's: no Button of none; nor is a door's, which is a Mover with the classes of its other scripts
TEST(DarkClass_AnAIsOrADoorsFrobIsNoButton, {
	auto camera = object( R"({ "id": 68, "ai": "camera", "scripts": [ "basemonster", "cameradeath", "cameraalert" ], "frob": { "world": 2 } })" );
	::describeClass( camera );
	EXPECT_FALSE( camera.has( "button" ) );
	auto searched = object( R"({ "id": 70, "scripts": [ "ContainerScript" ], "frob": { "world": 2 } })" ); // (no AI: as before)
	::describeClass( searched );
	EXPECT_TRUE( searched.has( "button" ) );
	auto door = object( R"({ "id": 71, "scripts": [ "TrapMessage" ], "message": "Access Denied.", "frob": { "world": 2 }, "door": { "is_rotating": false, "closed": 0, "open": 2, "speed": 1, "axis": 0, "status": 0 } })" );
	EXPECT_TRUE( ::describeClass( door ) );
	EXPECT_TRUE( lists( door, "MoverBehavior" ) && lists( door, "TextMessageBehavior" ) );
	EXPECT_FALSE( door.has( "button" ) );
	EXPECT_FALSE( door.key( "mover.use" ).as<bool>( true ) );
})
#endif
#if LIMEN_USE_LGS
// a mission's sky: its FAMILY chunk's first name, the six faces of skyhw/<name> as one cube image, the graph's `sky.image`
TEST(Lgs_AMissionsSkyIsItsFamilysSixFacesAsTheGraphsCube, {
	if ( !limen::vfs::exists( "game://Data/res/FAM.CRF" ) ) return;
	limen::graph::ImportContext import;
	impl::DarkContext ctx;
	const auto game = impl::darkGame();
	ctx.fileDatabase = game->fileDatabase;
	ctx.buffer.assign( sizeof( impl::DarkDBChunkHeader ), 0 );
	const uint32_t head[2] = { 24, 2 };
	ctx.buffer.insert( ctx.buffer.end(), (const uint8_t*) head, (const uint8_t*) head + sizeof( head ) );
	for ( const char* name : { "sky", "bl" } ) { char entry[24] = {}; std::strncpy( entry, name, sizeof( entry ) - 1 ); ctx.buffer.insert( ctx.buffer.end(), entry, entry + sizeof( entry ) ); }
	impl::DarkDBInvItem item = {};
	item.offset = 0; item.length = (uint32_t) ( ctx.buffer.size() - sizeof( impl::DarkDBChunkHeader ) );
	impl::loadSky( import, ctx, item );
	auto& images = limen::graph::ofHolder<limen::graph::Resources>( import ).images.map;
	EXPECT_TRUE( images.count( "skyhw/sky" ) && images.at( "skyhw/sky" ).kind == limen::renderer::TextureKind::CUBE );
	if ( images.count( "skyhw/sky" ) ) EXPECT_TRUE( images.at( "skyhw/sky" ).data.size.y == images.at( "skyhw/sky" ).data.size.x * 6 );
	limen::stl::string sky;
	limen::description::read( { &import.imported.draft() }, "sky.image", sky );
	EXPECT_EQ( sky, limen::stl::string( "skyhw/sky" ) );
	// its faces the hardware sky's own, not the software family `sky`'s of the same names: space is black between its stars
	if ( images.count( "skyhw/sky" ) ) EXPECT_TRUE( images.at( "skyhw/sky" ).data.pixels[0] == 0 && images.at( "skyhw/sky" ).data.pixels[1] == 0 && images.at( "skyhw/sky" ).data.pixels[2] == 0 );
})
// a texture with frames beside it, `<name>_1`, `<name>_2`...: its graph animates it, at its texture object's AnimTex (eng_3/goo's 125 ms), a model's
// `<name>_` at 250 ms, a model's plain `green` not (its `green_1` is another light); the sky's polygons are not drawn
TEST(Lgs_ATextureWithFramesBesideItIsAnimatedAtItsTextureObjectsRate, {
	if ( !limen::vfs::exists( "game://Data/res/FAM.CRF" ) || !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	limen::graph::ImportContext import;
	impl::DarkContext ctx;
	const auto game = impl::darkGame();
	ctx.fileDatabase = game->fileDatabase;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	ctx.families = { "eng_3" };
	limen::graph::ownModel( import ).materials = { "eng_3/goo", "p0020_@a1.00e1.00", "medsci_2/white", "green", impl::SKY_MATERIAL };
	impl::loadMaterials( import, ctx );
	EXPECT_EQ( ctx.animations.size(), size_t(2) );
	for ( const auto& animation : ctx.animations ) {
		if ( animation.texture == "eng_3/goo" ) {
			EXPECT_TRUE( animation.frames.size() == 4 && animation.frames[3] == "eng_3/goo_3" );
			EXPECT_NEAR( animation.seconds, 0.125f, 1.0e-6f );
		} else {
			EXPECT_EQ( animation.texture, limen::stl::string( "p0020_" ) );
			EXPECT_TRUE( animation.frames.size() == 5 && animation.frames[4] == "p0020_4" );
			EXPECT_NEAR( animation.seconds, 0.25f, 1.0e-6f );
		}
	}
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	EXPECT_TRUE( resources.images.map.count( "eng_3/goo_2" ) && resources.images.map.at( "eng_3/goo_2" ).data.size.x > 0 );
	const auto& sky = resources.materials[impl::SKY_MATERIAL];
	EXPECT_TRUE( sky.modeAlpha == pod::Material::AlphaMode::MASK && sky.colorBase.w < sky.factorAlphaCutoff && sky.indexAlbedo < 0 );
})

// a Dark import's own settings are its table's, `graph.dark.*` (limen::graph::registerImporterSettings)
TEST(Lgs_ItsImportSettingsAreItsOwnTableUnderGraph, {
	ext::json::Value keys, graph; ext::json::decode( graph, limen::stl::string( R"({ "dark": { "creatures": { "idle": false } } })" ) ); keys["graph"] = graph;
	const auto layer = limen::description::fromKeys( keys );
	ext::lgs::Import read;
	limen::description::load( { layer.get() }, limen::graph::importerTableOf<ext::lgs::Import>(), &read );
	EXPECT_FALSE( read.idle );
	EXPECT_TRUE( ext::lgs::Import{}.idle );
})
#include <limen/engine/path/behavior.h>
#include <limen/engine/io/io.h>
#include <limen/engine/object/object.h>
#include <memory>
namespace {
	// a private I/O scene and clock for what the importer made of a Dark lift: its path nodes and its follower, run step by step
	struct LiftBench {
		size_t key;
		double clock = 100.0;
		limen::io::State* state;
		limen::stl::vector<std::unique_ptr<limen::Object>> entities;
		explicit LiftBench( size_t key ) : key( key ), state( limen::io::stateOf( key ) ) { state->clock = &clock; }
		~LiftBench() { for ( auto& e : entities ) limen::io::detach( *e ); entities.clear(); limen::io::forget( key ); }
		limen::Object& make( const char* name, const limen::stl::string& description, std::initializer_list<const char*>, const pod::Vector3f& at = {} ) {
			auto& e = *entities.emplace_back( std::make_unique<limen::Object>() );
			e.setUid();
			e.setName( name );
			e.getComponent<pod::Transform<>>().position = at;
			ext::json::Value json;
			ext::json::decode( json, description );
			limen::description::describe( e, json );
			e.getComponent<limen::io::Links>().scope = limen::io::scopeOf( "test://lgs-lift" );
			limen::io::attach( e, key );
			return e;
		}
		void send( limen::Object& e, const char* input ) {
			limen::io::Message m; m.input = input;
			limen::io::input( e, m );
			limen::io::tick( *state );
		}
		void run( double seconds, float dt = 0.05f ) {
			for ( double end = clock + seconds - 1.0e-6; clock < end; ) {
				for ( auto& e : entities ) if ( e->hasComponent<limen::PathFollowerBehavior::State>() ) limen::PathFollowerBehavior::advance( *e, dt );
				clock += dt;
				limen::io::tick( *state );
			}
		}
	};
	bool nearTo( const pod::Vector3f& a, const pod::Vector3f& b, float eps ) { return limen::vector::norm( a - b ) < eps; }
}
// a Dark lift as imported: each TPath link's speed and pause become its TerrPt's leg speed and wait; a path limit stops it there
TEST(Lgs_ADarkLiftGoesItsLegsAtItsTPathSpeedsAndPauses, {
	LiftBench b( 0x50A00016 );
	// a Dark object imported: its description's keys, its id, its behaviours bound
	const auto imported = [&]( const ext::lgs::DarkObject& dark, const char* name, const pod::Vector3f& place ) -> limen::Object& {
		limen::graph::ImportContext import;
		const auto& node = limen::graph::ownModel( import ).nodes.emplace_back();
		ext::lgs::describeClass( import, node, dark );
		const auto& built = limen::graph::builderOf( import, node ).draft();
		ext::json::Value keys; // its chain's, farthest first
		const auto chain = built.chain();
		for ( auto it = chain.rbegin(); it != chain.rend(); ++it ) ext::json::overlay( keys, limen::description::toJson( **it )["metadata"] );
		keys["io"]["id"] = built.id.value; // "#id" targets it
		limen::stl::vector<limen::stl::string> names;
		for ( const auto* behavior : built.behaviors ) if ( auto named = limen::instantiator::behaviorNameOf( behavior ); !named.empty() ) names.emplace_back( named );
		auto& e = b.make( name, ext::json::encode( keys ), {}, place );
		for ( const auto& n : names ) if ( n == "PathNodeBehavior" || n == "PathFollowerBehavior" ) limen::instantiator::attach( n, e );
		for ( const auto& n : names ) {
			if ( n == "PathNodeBehavior" ) limen::instantiator::behaviorOf( n )->initialize( e );
			if ( n == "PathFollowerBehavior" ) limen::instantiator::behaviorOf( n )->initialize( e );
		}
		return e;
	};
	using Dark = ext::lgs::DarkObject;
	const auto linked = []( const char* flavor, int32_t object, float speed = 0, float pause = 0, bool limit = true ) { Dark::Link link; link.flavor = flavor; link.object = object; link.speed = speed; link.pause = pause; link.limit = limit; return link; };
	Dark ten, eleven, twelve, elevator;
	ten.id = 10; ten.links = { linked( "TPath", 11, 1.5f, 0.5f, false ) }; ten.from = { linked( "TPathInit", 20 ) };
	eleven.id = 11; eleven.links = { linked( "TPath", 12, 3.0f, 0.5f, false ) };
	twelve.id = 12; twelve.links = { linked( "TPath", 10, 1.0f, 0.0f, true ) };
	elevator.id = 20; elevator.movingTerrain = false; elevator.links = { linked( "TPathInit", 10 ), linked( "TPathNext", 11 ) };
	imported( ten, "10", { 0, 0, 0 } );
	imported( eleven, "11", { 0, 3, 0 } );
	imported( twelve, "12", { 3, 3, 0 } );
	auto& lift = imported( elevator, "lift", { 0, 0, 0 } );
	limen::io::tick( *b.state );
	EXPECT_EQ( lift.getComponent<limen::PathFollowerBehavior::State>().target, limen::stl::string( "TPathNext" ) );
	EXPECT_FALSE( limen::PathFollowerBehavior::moving( lift ) ); // not active: still until told
	b.send( lift, "TurnOn" );
	b.run( 1.0 );
	EXPECT_NEAR( lift.getComponent<pod::Transform<>>().position.y, 1.5f, 1.0e-3f ); // 10's leg: 1.5 m/s
	b.run( 1.25 );
	EXPECT_TRUE( ::nearTo( lift.getComponent<pod::Transform<>>().position, { 0, 3, 0 }, 1.0e-4f ) ); // pausing at 11
	b.run( 0.5 );
	EXPECT_TRUE( lift.getComponent<pod::Transform<>>().position.x > 0.5f && lift.getComponent<pod::Transform<>>().position.x < 1.5f ); // 11's leg, 3 m/s
	b.run( 1.5 );
	EXPECT_TRUE( ::nearTo( lift.getComponent<pod::Transform<>>().position, { 3, 3, 0 }, 1.0e-4f ) ); // 12's path limit stops it
	b.run( 1.0 );
	EXPECT_TRUE( ::nearTo( lift.getComponent<pod::Transform<>>().position, { 3, 3, 0 }, 1.0e-4f ) );
	const auto links = limen::io::linksOf( lift, "TPathNext" );
	EXPECT_TRUE( links.size() == 1 && links.front()->target == "#10" );
})
#include <limen/engine/asset/asset.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/string/ext.h>
// the loaders its library registers: the Dark games' bitmaps as images
TEST(Lgs_ItsBitmapsAreReadAsImages, {
	EXPECT_TRUE( limen::asset::loaderOf( "fam/a.pcx", TYPE_HASH(pod::Image) ) != NULL );
})
namespace {
	// a graph of System Shock 2's MEDSCI1 in the scene (loaded by the dark scene)
	bool medsciLoaded() {
		if ( limen::scene::scenes.empty() ) return false;
		for ( auto* entity : limen::scene::current().getGraph() ) if ( limen::graph::instanceOf( std::as_const( *entity ) ) && limen::string::lowercase( limen::graph::modelOf( *entity ).uri ).ends_with( "medsci1.mis" ) ) return true;
		return false;
	}
}
// (when the mission is loaded: its game's archives are mounted while a graph of it is)
TEST_WHEN(Lgs_ALoadedMissionsTextureIsReadAlone, ::medsciLoaded(), {
	const limen::stl::string uri = "game://Data/MEDSCI1.MIS#texture/medsci_2/white";
	const bool had = limen::asset::has( uri );
	auto* image = limen::asset::load<pod::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) EXPECT_GT( image->size.x, 0u );
	EXPECT_TRUE( limen::asset::load<pod::Image>( "game://Data/MEDSCI1.MIS#texture/nothing/here" ) == NULL );
	if ( !had ) limen::asset::remove( uri );
})
#endif

// COMMAND2's protocol droid 2401 stands in stasis (its Frozen metaproperty) until its signal (monkeybrain) takes Frozen off it
TEST(Lgs_AFrozenAIIsHeldUntilItsSignalLetsItGo, {
	if ( !limen::vfs::exists( "game://Data/COMMAND2.MIS" ) || !limen::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	if ( !limen::io::readAsBuffer( ctx.buffer, "game://Data/COMMAND2.MIS" ) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	ext::lgs::DarkObject droid;
	droid.ai = "protocol";
	impl::bindWalker( ctx, 2401, droid );
	EXPECT_TRUE( droid.walker.has_value() && droid.walker->senses.frozen );
	impl::bindScenes( ctx, 2401, droid );
	bool lets = false;
	for ( const auto& scene : droid.scenes ) for ( const auto& step : scene.steps ) lets = lets || ( step.kind == "set" && step.what == "npc.frozen" && step.value == "false" );
	EXPECT_TRUE( lets );
})
