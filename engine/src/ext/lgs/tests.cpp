// what a Dark Engine file is read as (`test Lgs`), model ones need the game's files mounted from the config and do nothing without
#if UF_USE_LGS
#include "mis_internal.h"
#include <uf/ext/lgs/bin.h>
#include <uf/ext/lgs/common.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/ext/zlib/zlib.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/tests/tests.h>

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
	if ( !uf::vfs::exists( "game://Data/res/MESH.CRF" ) ) return;
	auto mount = uf::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	const uf::stl::string filename = "OBJ://corpmal1.bin";
	if ( !uf::io::exists( filename ) ) return;

	pod::Graph graph;
	uf::graph::preprocess( graph, filename );
	EXPECT_TRUE( ext::lgs::loadBin( graph, filename ) );
	if ( graph.meshes.size() != 1 ) { if ( graph.storage ) delete graph.storage; return; }
	auto& storage = uf::graph::getStorage( graph );
	auto& mesh = storage.meshes[graph.meshes[0]];

	// height and width, a Dark unit is 0.3048 m, its z is up (our y)
	pod::Vector3f lo = { 1.0e9f, 1.0e9f, 1.0e9f }, hi = { -1.0e9f, -1.0e9f, -1.0e9f };
	size_t triangles = 0, outward = 0, inward = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"], normalView = view["normal"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto p = uf::mesh::fetchVertex( view, posView, i );
			lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
		}
		// triangles wind counter clockwise from outside in ours, as the shaders and culling expect, facing where the file's vertex normals point
		for ( auto i = 0; i + 2 < view.index.count; i += 3 ) {
			size_t a = uf::mesh::fetchIndex( view, i ), b = uf::mesh::fetchIndex( view, i + 1 ), c = uf::mesh::fetchIndex( view, i + 2 );
			auto pa = uf::mesh::fetchVertex( view, posView, a ), pb = uf::mesh::fetchVertex( view, posView, b ), pc = uf::mesh::fetchVertex( view, posView, c );
			auto na = uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, a ) + uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, b ) + uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, c );
			float facing = uf::vector::dot( uf::vector::cross( pb - pa, pc - pa ), na );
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
	for ( auto& material : graph.materials ) corpse = corpse || material == "corpse.gif";
	EXPECT_TRUE( corpse );

	if ( graph.storage ) delete graph.storage;
})

TEST(Lgs_ACreatureInAPoseHasItsJointsWhereTheGameHasThem, {
	if ( !uf::vfs::exists( "game://Data/res/MESH.CRF" ) || !uf::vfs::exists( "game://Data/res/MOTIONS.CRF" ) ) return;
	auto mesh = uf::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	auto motion = uf::vfs::mount( ext::zlib::createZipMount( "MOT://", "game://Data/res/MOTIONS.CRF", 1000 ), true );
	if ( !uf::io::exists( "OBJ://corpmal1.bin" ) || !uf::io::exists( "OBJ://corpmal1.cal" ) || !uf::io::exists( "OBJ://aracboss.bin" ) || !uf::io::exists( "OBJ://aracboss.cal" ) ) return;

	struct Expected { int32_t joint; pod::Vector3f position; };
	struct Case { const char* model; size_t joints; const char* motion; float fraction; uf::stl::vector<Expected> expected; };
	const Case cases[] = {
		{ "corpmal1", 20, "dead2", 0.0f, { { 8, { 0, 0, 0 } }, { 18, { 0.1151f, -0.0395f, -0.1295f } }, { 19, { 0.6939f, -0.1002f, -0.6079f } }, { 14, { 0.7833f, -0.1044f, 0.0906f } }, { 15, { 0.1256f, -0.3079f, -0.7426f } }, { 2, { -0.8490f, -0.1761f, 0.7598f } }, { 5, { -0.6529f, -0.1397f, -0.0247f } }, { 12, { 0.5937f, -0.3409f, 0.0812f } } } },
		{ "corpmal1", 20, "humdie3a", 0.0f, { { 18, { -0.0032f, -0.0171f, 0.1768f } }, { 19, { -0.1243f, 0.0363f, 0.9215f } }, { 14, { 0.7685f, -0.0121f, 0.4848f } }, { 15, { -0.7376f, 0.2452f, 0.0956f } }, { 2, { 0.3224f, 0.0504f, -0.9648f } }, { 5, { 0.0894f, 0.2379f, -0.5885f } }, { 12, { 0.5062f, 0.0134f, 0.3346f } } } },
		{ "corpmal1", 20, "humstand", 0.0f, { { 19, { 0.1095f, 0.9399f, -0.0871f } }, { 2, { 0.0690f, -1.1446f, 0.1353f } }, { 12, { 0.1659f, 0.1645f, 0.3378f } } } },
		// the arachnid's skeleton: four torsos and ten limbs, forty joints
		{ "aracboss", 40, "bsstand", 0.0f, { { 13, { -0.0362f, 0.0355f, -0.6725f } }, { 20, { 0.0356f, 0.0013f, 0.1363f } }, { 26, { -0.0655f, 0.0013f, 0.1383f } }, { 39, { 0.0012f, 0.1773f, 0.0015f } } } },
		{ "aracboss", 40, "aracdyng", 100.0f / 230.0f, { { 13, { -0.2439f, -0.1012f, -0.5916f } }, { 20, { 0.0268f, 0.0268f, 0.1357f } }, { 26, { -0.0650f, -0.0157f, 0.1377f } }, { 39, { -0.0735f, 0.1607f, -0.0137f } } } },
	};

	for ( const auto& testCase : cases ) {
		const uf::stl::string filename = uf::stl::string( "OBJ://" ) + testCase.model + ".bin";
		pod::Graph graph;
		uf::graph::preprocess( graph, filename );
		ext::lgs::Skeleton skeleton;
		EXPECT_TRUE( ext::lgs::loadBin( graph, filename, &skeleton ) );
		size_t joints = 0, knots = 0;
		for ( float fraction : skeleton.fractions ) ( fraction >= 1.0f ? joints : knots )++;
		EXPECT_TRUE( joints == testCase.joints ); // a person has twenty joints
		EXPECT_TRUE( knots > 0 && knots % 2 == 0 );
		uf::stl::unordered_map<int32_t, pod::Vector4f> rotations;
		EXPECT_TRUE( impl::readPose( testCase.motion, testCase.fraction, rotations ) );
		if ( skeleton.empty() || rotations.empty() ) { if ( graph.storage ) delete graph.storage; continue; }

		graph.nodes.emplace_back().name = "creature";
		impl::buildCreature( graph, 0, skeleton, rotations );
		EXPECT_TRUE( graph.nodes.size() == 1 + skeleton.ids.size() );
		EXPECT_TRUE( graph.nodes[0].skin == 0 && graph.skins.size() == 1 );

		// each joint in the creature's space: local transforms up to the creature
		auto world = [&]( auto&& self, int32_t index ) -> pod::Matrix4f {
			pod::Matrix4f matrix = uf::transform::model( graph.nodes[index].transform );
			return graph.nodes[index].parent > 0 ? self( self, graph.nodes[index].parent ) * matrix : matrix;
		};
		for ( const auto& expected : testCase.expected ) {
			size_t k = 0;
			while ( k < skeleton.ids.size() && ( skeleton.ids[k] != expected.joint || skeleton.fractions[k] < 1.0f ) ) ++k;
			EXPECT_TRUE( k < skeleton.ids.size() );
			if ( k >= skeleton.ids.size() ) continue;
			auto position = uf::matrix::multiply<float>( world( world, 1 + (int32_t) k ), pod::Vector3f{ 0, 0, 0 }, 1.0f );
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
			EXPECT_TRUE( graph.nodes[1 + k].parent == graph.nodes[1 + real].parent );
			EXPECT_NEAR( angle( graph.nodes[1 + k].transform.orientation ), skeleton.fractions[k] * angle( graph.nodes[1 + real].transform.orientation ), 2.0e-3f );
		}
		if ( graph.storage ) delete graph.storage;
	}
})

// database results for tags, run by hand: a cutscene corpse and a creature standing
TEST(Lgs_TheMotionDatabaseGivesTheMotionForTags, {
	if ( !uf::vfs::exists( "game://Data/motiondb.bin" ) ) return;
	impl::MotionDatabase database;
	uf::stl::string motion;
	EXPECT_TRUE( database.find( 0, "cs 96", motion ) && motion == "humwlkwy" );
	EXPECT_TRUE( database.find( 0, "cs 131", motion ) && motion == "rmbplace" );
	EXPECT_TRUE( database.find( 0, "human, unarmed, stand", motion ) && motion == "humstand" );
	EXPECT_TRUE( database.find( 0, "Grunt, Shotgun, Stand", motion ) && motion == "humstand" ); // names are not case sensitive
	EXPECT_TRUE( database.find( 4, "arachnid, stand", motion ) && motion == "bsstand" );
	EXPECT_TRUE( database.find( 2, "droid, maintenance, stand", motion ) && motion == "mbtstd" );
})

// a creature a mission saved, and a corpse left in a motion is saved in that motion's frame (rotations ours, by joint)
TEST(Lgs_ACreatureThatAMissionSavedIsInThePoseOfItsMotion, {
	if ( !uf::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !uf::vfs::exists( "game://Data/res/MOTIONS.CRF" ) ) return;
	auto motion = uf::vfs::mount( ext::zlib::createZipMount( "MOT://", "game://Data/res/MOTIONS.CRF", 1000 ), true );
	impl::DarkContext ctx;
	if ( !uf::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) || ctx.buffer.size() < sizeof(impl::DarkDBHeader) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	EXPECT_TRUE( ctx.creatures.size() == 43 );
	if ( ctx.creatures.count( 867 ) == 0 ) return;

	uf::stl::unordered_map<int32_t, pod::Vector4f> pose;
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

TEST(Lgs_ACreatureModelsMaterialsKeepTheirAlphaAndSelfIllumination, {
	if ( !uf::vfs::exists( "game://Data/res/MESH.CRF" ) ) return;
	auto mount = uf::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	if ( !uf::io::exists( "OBJ://assassin.bin" ) || !uf::io::exists( "OBJ://rapier_h.bin" ) ) return;

	auto load = []( const uf::stl::string& filename, pod::Graph& graph ) {
		uf::graph::preprocess( graph, filename );
		bool loaded = ext::lgs::loadBin( graph, filename );
		impl::DarkContext ctx;
		impl::loadMaterials( graph, ctx );
		return loaded;
	};
	auto has = []( pod::Graph& graph, const uf::stl::string& name ) { for ( auto& material : graph.materials ) if ( material == name ) return true; return false; };

	pod::Graph assassin;
	EXPECT_TRUE( load( "OBJ://assassin.bin", assassin ) );
	EXPECT_TRUE( has( assassin, "visor2_.gif@a1.00e1.00" ) );
	if ( has( assassin, "visor2_.gif@a1.00e1.00" ) ) {
		auto& material = uf::graph::getStorage( assassin ).materials["visor2_.gif@a1.00e1.00"];
		EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::EMISSIVE );
		EXPECT_NEAR( material.colorEmissive.x, 1.0f, 1.0e-4f );
		EXPECT_NEAR( material.colorBase.w, 1.0f, 1.0e-4f );
	}
	if ( assassin.storage ) delete assassin.storage;

	pod::Graph rapier;
	EXPECT_TRUE( load( "OBJ://rapier_h.bin", rapier ) );
	EXPECT_TRUE( has( rapier, "rapier_h.gif@a1.00e1.00" ) && has( rapier, "rapier_h.gif@a0.39e1.00" ) ); // two materials of one name
	if ( has( rapier, "rapier_h.gif@a0.39e1.00" ) ) EXPECT_NEAR( uf::graph::getStorage( rapier ).materials["rapier_h.gif@a0.39e1.00"].colorBase.w, 0.39f, 1.0e-3f );
	if ( rapier.storage ) delete rapier.storage;
})

// player begins at the mission's starting point: the marker with a `PlayerFactory` link
TEST(Lgs_ThePlayerStartsAtTheMarkerThatHasAPlayerFactoryLink, {
	pod::Graph graph;
	impl::DarkContext ctx;
	ctx.linkFlavorNames[5] = "Contains";
	ctx.linkFlavorNames[9] = "PlayerFactory";
	for ( int32_t objectID : { 11, 12, 13 } ) {
		auto& node = graph.nodes.emplace_back();
		node.name = FMT_FORMAT( "object #{}", objectID );
		uf::graph::saidOf( graph, node )["dark"]["id"] = objectID;
	}
	graph.nodes[1].name = "Starting Point";
	graph.nodes[2].name = "Second Start";
	ctx.links.push_back( { 12, -30, 9 } );
	ctx.links.push_back( { 13, -30, 9 } ); // another: the first is the one
	ctx.links.push_back( { 11, 12, 5 } ); // not a start
	impl::processLinks( graph, ctx );
	EXPECT_TRUE( graph.nodes[1].name == "info_player_start" );
	EXPECT_TRUE( uf::graph::saidOf( graph, graph.nodes[1] )["dark"]["startingPoint"].as<uf::stl::string>("") == "Starting Point" ); // what it was called is kept
	EXPECT_TRUE( graph.nodes[0].name == "object #11" && graph.nodes[2].name == "Second Start" );
	EXPECT_TRUE( uf::graph::saidOf( graph, graph.nodes[0] )["dark"]["connections"].size() == 1 );
})

TEST(Lgs_EveryMissionHasAStartingPointWithAPosition, {
	if ( !uf::vfs::exists( "game://Data/MEDSCI1.MIS" ) ) return;
	size_t missions = 0;
	auto paths = uf::vfs::list( "game://Data", ".MIS", false ); // the files are upper case
	for ( const auto& path : uf::vfs::list( "game://Data", ".mis", false ) ) if ( std::find( paths.begin(), paths.end(), path ) == paths.end() ) paths.emplace_back( path );
	for ( const auto& path : paths ) {
		impl::DarkContext ctx;
		if ( !uf::io::readAsBuffer( ctx.buffer, path ) || ctx.buffer.size() < sizeof(impl::DarkDBHeader) ) continue;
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
// what an object takes what it does not say from (`test Lgs`): its donors by MetaProp links, metaproperties by descending priority and its archetype last,
// each with its own donors (depth first); its scripts its own, then its donors' up to one that does not inherit, each once. On a database made here
namespace {
	// a Dark database (a .gam or a .mis) of the chunks it is given
	struct Db {
		uf::stl::vector<std::pair<uf::stl::string, uf::stl::vector<uint8_t>>> chunks;
		template<typename T> static void put( uf::stl::vector<uint8_t>& out, const T& value ) { const auto* p = (const uint8_t*) &value; out.insert( out.end(), p, p + sizeof(T) ); }
		uf::stl::vector<uint8_t>& chunk( const uf::stl::string& name ) {
			for ( auto& [ named, data ] : chunks ) if ( named == name ) return data;
			return chunks.emplace_back( name, uf::stl::vector<uint8_t>{} ).second;
		}
		void property( const char* name, int32_t id, const uf::stl::vector<uint8_t>& data ) {
			auto& c = chunk( FMT_FORMAT( "P${}", name ).substr( 0, 11 ) );
			put( c, id ); put( c, (uint32_t) data.size() );
			c.insert( c.end(), data.begin(), data.end() );
		}
		void named( int32_t id, const char* name ) { // (SymName: its length, then it)
			uf::stl::vector<uint8_t> data; put( data, (uint32_t) strlen( name ) + 1 );
			data.insert( data.end(), name, name + strlen( name ) + 1 );
			property( "SymName", id, data );
		}
		void scripts( int32_t id, std::initializer_list<const char*> names, bool inherit = true ) { // (four names of 32, then don't inherit)
			uf::stl::vector<uint8_t> data( 4 * 32, 0 );
			size_t i = 0; for ( const char* name : names ) { memcpy( data.data() + 32 * i++, name, strlen( name ) ); }
			put( data, (uint32_t) ( inherit ? 0 : 1 ) );
			property( "Scripts", id, data );
		}
		void sound( int32_t id, const char* name ) { property( "ObjSoundN", id, uf::stl::vector<uint8_t>( name, name + strlen( name ) + 1 ) ); }
		void placed( int32_t id ) { uf::stl::vector<uint8_t> data( sizeof(impl::PropertyPosition), 0 ); property( "Position", id, data ); }
		void relations( std::initializer_list<const char*> names ) { auto& c = chunk( "Relations" ); for ( const char* name : names ) { uf::stl::vector<uint8_t> slot( 32, 0 ); memcpy( slot.data(), name, strlen( name ) ); c.insert( c.end(), slot.begin(), slot.end() ); } }
		void link( const char* chunkName, uint32_t id, int32_t from, int32_t to, uint16_t flavor ) { auto& c = chunk( chunkName ); put( c, id ); put( c, from ); put( c, to ); put( c, flavor ); }
		void priority( uint32_t id, int32_t priority ) { auto& c = chunk( "LD$MetaProp" ); if ( c.empty() ) put( c, (uint32_t) 4 ); put( c, id ); put( c, priority ); }
		void live( int32_t max, std::initializer_list<int32_t> ids ) { // (ObjVec: the ids that are)
			auto& c = chunk( "ObjVec" ); put( c, (int32_t) 0 ); put( c, max );
			uf::stl::vector<uint8_t> bits( ( max + 7 ) / 8, 0 ); for ( int32_t id : ids ) bits[id >> 3] |= 1 << ( id & 7 );
			c.insert( c.end(), bits.begin(), bits.end() );
		}
		uf::stl::vector<uint8_t> bytes() const {
			uf::stl::vector<uint8_t> out( sizeof(impl::DarkDBHeader), 0 );
			uf::stl::vector<impl::DarkDBInvItem> items;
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
	void read( impl::DarkContext& ctx, const uf::stl::vector<uint8_t>* gam, const uf::stl::vector<uint8_t>& mis ) {
		if ( gam ) {
			ctx.buffer = *gam;
			impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
			ctx.inventory.clear();
		}
		ctx.buffer = mis;
		impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	}
	uf::stl::string joined( const uf::stl::vector<uf::stl::string>& list ) { uf::stl::string out; for ( const auto& s : list ) out += ( out.empty() ? "" : "," ) + s; return out; }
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
	EXPECT_EQ( ctx.archetypeName( 5 ), uf::stl::string( "Message Trap" ) );
	EXPECT_EQ( ctx.archetypeName( 6 ), uf::stl::string( "Silent Message Trap" ) );
	EXPECT_TRUE( ctx.donors( -11 ).size() == 1 && ctx.donors( -11 )[0].id == -10 ); // (not a stim: MetaProp by its name)
	// the first that says it: Quiet (1032) before Loud, a metaproperty before the archetype's chain
	uf::stl::string sound;
	EXPECT_TRUE( ctx.findInheritedProperty( 5, ctx.properties.objSoundName, sound ) );
	EXPECT_EQ( sound, uf::stl::string( "quiet" ) );
	EXPECT_TRUE( ctx.findInheritedProperty( 6, ctx.properties.objSoundName, sound ) );
	EXPECT_EQ( sound, uf::stl::string( "trap" ) ); // (its archetype's archetype's)
	// its own, then Quiet's (trapmessage), Loud's, its archetype's (TrapMessage again: once, any case)
	EXPECT_EQ( joined( ctx.scriptsOf( 5 ) ), uf::stl::string( "RelayTrap,trapmessage,Alarm" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 6 ) ), uf::stl::string( "Hush" ) ); // (its archetype does not inherit)
	EXPECT_EQ( joined( ctx.scriptsOf( 8 ) ), uf::stl::string( "Mine,RelayTrap" ) ); // (its own do not, an empty slot between)
	EXPECT_EQ( joined( ctx.scriptsOf( 7 ) ), uf::stl::string( "TrapMessage" ) );
})
// as nodes: named its own name, else its archetype's (its class); its scripts all of them; only what has a place of its own is one (a place is not inherited)
TEST(Lgs_AnObjectsNodeHasItsArchetypesNameAndAllItsScripts, {
	const auto gam = game().bytes(), mis = mission().bytes();
	impl::DarkContext ctx;
	read( ctx, &gam, mis );
	pod::Graph graph;
	impl::parseObjVec( graph, ctx, ctx.inventory["ObjVec"] );
	impl::loadObjects( graph, ctx );
	EXPECT_EQ( graph.nodes.size(), (size_t) 3 ); // (5, 6, 8; not 7)
	pod::Node* five = nullptr; pod::Node* eight = nullptr;
	for ( auto& node : graph.nodes ) { const auto id = uf::graph::saidOf( graph, node )["dark"]["id"].as<int32_t>( -1 ); if ( id == 5 ) five = &node; if ( id == 8 ) eight = &node; }
	EXPECT_TRUE( five && eight );
	if ( !five || !eight ) return;
	auto& fiveSaid = uf::graph::saidOf( graph, *five );
	auto& eightSaid = uf::graph::saidOf( graph, *eight );
	EXPECT_EQ( five->name, uf::stl::string( "Message Trap" ) );
	EXPECT_EQ( fiveSaid["dark"]["archetype"].as<uf::stl::string>( "" ), uf::stl::string( "Message Trap" ) );
	EXPECT_EQ( fiveSaid["dark"]["scripts"].size(), (size_t) 3 );
	EXPECT_EQ( fiveSaid["dark"]["sound"]["schema"].as<uf::stl::string>( "" ), uf::stl::string( "quiet" ) );
	EXPECT_EQ( eight->name, uf::stl::string( "Mine Trap" ) ); // (its own)
	EXPECT_EQ( eightSaid["dark"]["archetype"].as<uf::stl::string>( "" ), uf::stl::string( "Message Trap" ) ); // (its class)
	ext::lgs::describeClass( graph, *five );
	EXPECT_EQ( fiveSaid["io"]["kind"].as<uf::stl::string>( "" ), uf::stl::string( "Message Trap" ) );
	EXPECT_FALSE( fiveSaid["io"].contains( "name" ) ); // (none of its own)
	EXPECT_TRUE( fiveSaid.contains( "relay" ) && fiveSaid.contains( "textMessage" ) ); // (RelayTrap; trapmessage and TrapMessage are one)
	ext::lgs::describeClass( graph, *eight );
	EXPECT_EQ( eightSaid["io"]["name"].as<uf::stl::string>( "" ), uf::stl::string( "Mine Trap" ) );
	EXPECT_EQ( eightSaid["io"]["kind"].as<uf::stl::string>( "" ), uf::stl::string( "Message Trap" ) );
})
// a mission read without its game: its links to archetypes are there, what they say is not: its own scripts, no archetype's name, a node all the same
TEST(Lgs_AMissionWithoutItsGameStillReads, {
	const auto mis = mission().bytes();
	impl::DarkContext ctx;
	read( ctx, nullptr, mis );
	EXPECT_EQ( ctx.donors( 5 ).size(), (size_t) 3 );
	EXPECT_TRUE( !ctx.donors( 5 ).empty() && ctx.donors( 5 )[0].id == -22 ); // (its priorities are its own)
	EXPECT_EQ( joined( ctx.scriptsOf( 5 ) ), uf::stl::string( "RelayTrap" ) );
	EXPECT_EQ( ctx.archetypeName( 5 ), uf::stl::string( "" ) );
	uf::stl::string sound;
	EXPECT_FALSE( ctx.findInheritedProperty( 5, ctx.properties.objSoundName, sound ) );
	pod::Graph graph;
	impl::parseObjVec( graph, ctx, ctx.inventory["ObjVec"] );
	impl::loadObjects( graph, ctx );
	EXPECT_EQ( graph.nodes.size(), (size_t) 3 );
	if ( !graph.nodes.empty() ) EXPECT_EQ( graph.nodes[0].name, uf::stl::string( "object #5" ) );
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
	uf::stl::string sound;
	EXPECT_FALSE( ctx.findInheritedProperty( -1, ctx.properties.objSoundName, sound ) );
	EXPECT_EQ( joined( ctx.scriptsOf( -1 ) ), uf::stl::string( "A,B" ) );
	EXPECT_EQ( ctx.archetypeName( -1 ), uf::stl::string( "" ) );
})
// a UseMsg's text: the game's for its name (usemsg.str, any case), else what it says in quotes, else none
TEST(Lgs_AMessagesTextIsTheGamesForItsName, {
	const auto strings = impl::parseStrings( "// a comment: \"not one\"\nOffline:\"Fluidics Control Offline.\"\r\nLIFTED:\"Security Lockdown Lifted\"\n  ElevQuest : \"Access denied by Xerxes-level security.\"\nexp1:\"\"\n" );
	EXPECT_EQ( strings.size(), (size_t) 4 );
	EXPECT_EQ( impl::useMessage( strings, "Offline" ), uf::stl::string( "Fluidics Control Offline." ) );
	EXPECT_EQ( impl::useMessage( strings, "lifted" ), uf::stl::string( "Security Lockdown Lifted" ) );
	EXPECT_EQ( impl::useMessage( strings, "ElevQuest: \"Access denied by Xerxes security\"" ), uf::stl::string( "Access denied by Xerxes-level security." ) ); // (the game's wins)
	EXPECT_EQ( impl::useMessage( strings, "blah: \"you suck\"" ), uf::stl::string( "you suck" ) );
	EXPECT_EQ( impl::useMessage( strings, "Nothing" ), uf::stl::string( "" ) );
})
// medsci1 with its game: 605's donors in order, scripts concatenated (1940) or not inherited (1891), an object whose first MetaProp link was a
// metaproperty has its archetype (734)
TEST(Lgs_Medsci1sObjectsHaveTheirDonorsInOrder, {
	if ( !uf::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !uf::vfs::exists( "game://Data/SHOCK2.GAM" ) ) return;
	impl::DarkContext ctx;
	impl::loadGam( ctx, "game://Data/SHOCK2.GAM" );
	if ( !uf::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	const auto& donors = ctx.donors( 605 );
	EXPECT_EQ( donors.size(), (size_t) 3 );
	if ( donors.size() == 3 ) { EXPECT_EQ( donors[0].id, -2656 ); EXPECT_EQ( donors[1].id, -2600 ); EXPECT_EQ( donors[2].id, -1431 ); }
	EXPECT_EQ( ctx.archetypeName( 605 ), uf::stl::string( "Blue Monkey" ) );
	EXPECT_EQ( ctx.archetypeName( 734 ), uf::stl::string( "MaleMedsci" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 1940 ) ), uf::stl::string( "BaseLight,LightSoundOn" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 1891 ) ), uf::stl::string( "TrapGravity,TriggerCollide" ) );
	EXPECT_EQ( joined( ctx.scriptsOf( 1081 ) ).find( "TransientCorpse" ), (size_t) 0 ); // (its own first)
	// a schema's waves once each
	size_t odd = 0; for ( const auto& [ id, schema ] : ctx.schemas ) odd += schema.wavs.size() % 2;
	EXPECT_GE( odd, (size_t) 1 );
})
// a Dark object as the engine's classes, from what its importer read: doors, button scripts, the default frob, and its signals (`test DarkClass`)
#include <uf/ext/lgs/mis.h>
#include <cmath>
namespace {
	// a Dark object as its importer reads it: a node of a graph of its own, its keys what its importer says of it
	struct Object {
		pod::Graph graph;
		Object() { graph.nodes.emplace_back(); }
		pod::Node& node() { return graph.nodes.front(); }
		ext::json::Value& said() { return uf::graph::saidOf( graph, node() ); }
	};
	Object object( const char* dark ) { Object o; ext::json::decode( o.said()["dark"], uf::stl::string( dark ) ); return o; }
	bool describeClass( Object& o ) { return ext::lgs::describeClass( o.graph, o.node() ); }
	bool lists( Object& node, const char* behavior ) {
		if ( !node.said().contains( "behaviors" ) ) return false;
		const auto& list = node.said()["behaviors"];
		for ( size_t i = 0; i < list.size(); ++i ) if ( list[i].as<uf::stl::string>( "" ) == behavior ) return true;
		return false;
	}
}
TEST(DarkClass_ADoorIsAMoverItsLinksToldBySignals, {
	auto node = object( R"({ "id": 605, "scripts": [ "StdDoor" ], "class_tags": "DoorType Metal", "locked": true, "door": { "is_rotating": true, "closed": 0, "open": -90, "speed": 1.5707963, "axis": 2, "status": 1 } })" );
	EXPECT_TRUE( ::describeClass( node ) );
	const auto& mover = node.said()["mover"];
	EXPECT_TRUE( lists( node, "MoverBehavior" ) && lists( node, "AudioEmitterBehavior" ) );
	EXPECT_EQ( mover["mode"].as<uf::stl::string>( "" ), uf::stl::string( "rotate" ) );
	EXPECT_NEAR( uf::vector::decode( mover["axis"], pod::Vector3f{} ).y, 1.0f, 1.0e-6f );
	EXPECT_NEAR( mover["angle"].as<float>( 0.0f ), -90.0f, 0.0f );
	EXPECT_NEAR( mover["turnSpeed"].as<float>( 0.0f ), 90.0f, 1.0e-3f ); // (its radians a second)
	EXPECT_NEAR( mover["position"].as<float>( 0.0f ), 1.0f, 0.0f ); // (status 1: open)
	EXPECT_TRUE( mover["use"].as<bool>( false ) ); // (StdDoor: a frob toggles it)
	EXPECT_TRUE( mover["locked"].as<bool>( false ) );
	EXPECT_EQ( mover["sounds"]["opening"].as<uf::stl::string>( "" ), uf::stl::string( "tags:DoorType Metal, Event StateChange, OpenState {state}, OldOpenState {old}" ) );
	const auto& signals = node.said()["io"]["signals"];
	EXPECT_EQ( signals.size(), (size_t) 2 );
	EXPECT_EQ( signals[0].as<uf::stl::string>( "" ), uf::stl::string( "SwitchLink" ) );
	EXPECT_FALSE( ::describeClass( node ) ); // (once)
	// one that slides: its distance, the way it opens
	auto slider = object( R"({ "id": 7, "door": { "is_rotating": false, "closed": 0, "open": -2, "speed": 1, "axis": 0, "status": 0 } })" );
	EXPECT_TRUE( ::describeClass( slider ) );
	EXPECT_NEAR( uf::vector::decode( slider.said()["mover"]["direction"], pod::Vector3f{} ).x, -1.0f, 1.0e-6f );
	EXPECT_NEAR( slider.said()["mover"]["distance"].as<float>( 0.0f ), 2.0f, 0.0f );
	EXPECT_FALSE( slider.said()["mover"]["use"].as<bool>( true ) ); // (no StdDoor)
	EXPECT_EQ( slider.said()["mover"]["sounds"]["closed"].as<uf::stl::string>( "" ), uf::stl::string( "tags:Event StateChange, OpenState {state}, OldOpenState {old}" ) );
})
TEST(DarkClass_ButtonScriptsAndTheDefaultFrobAreButtons, {
	auto momentary = object( R"({ "id": 1, "scripts": [ "basebutton" ], "class_tags": "Button Panel", "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( momentary ) );
	EXPECT_EQ( momentary.said()["button"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "momentary" ) );
	EXPECT_TRUE( momentary.said()["button"]["use"].as<bool>( false ) );
	EXPECT_EQ( momentary.said()["button"]["sounds"]["press"].as<uf::stl::string>( "" ), uf::stl::string( "tags:Button Panel, Event Activate" ) );
	EXPECT_FALSE( lists( momentary, "MoverBehavior" ) );
	auto toggle = object( R"({ "id": 2, "scripts": [ "TrapTweq" ], "frob": { "world": 0 } })" );
	EXPECT_TRUE( ::describeClass( toggle ) );
	EXPECT_EQ( toggle.said()["button"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "toggle" ) );
	EXPECT_FALSE( toggle.said()["button"]["use"].as<bool>( true ) ); // (its frob runs no script)
	auto card = object( R"({ "id": 3, "scripts": [ "TweqLockedButton" ], "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( card ) );
	EXPECT_TRUE( card.said()["button"]["locked"].as<bool>( false ) ); // (no Locked said: a card's)
	EXPECT_EQ( card.said()["button"]["sounds"]["locked"].as<uf::stl::string>( "" ), uf::stl::string( "schema:cardfail" ) );
	auto frob = object( R"({ "id": 4, "scripts": [ "TrapSpawn" ], "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( frob ) );
	EXPECT_EQ( frob.said()["button"]["sounds"]["press"].as<uf::stl::string>( "" ), uf::stl::string( "tags:Event StateChange" ) );
	auto light = object( R"({ "id": 5, "scripts": [ "BaseLight" ], "frob": { "world": 2 } })" ); // (its script takes its frob)
	EXPECT_TRUE( ::describeClass( light ) ); // (its signals)
	EXPECT_FALSE( light.said().contains( "button" ) );
	auto room = object( R"({ "id": 620, "is_room": true })" );
	EXPECT_FALSE( ::describeClass( room ) );
	EXPECT_FALSE( room.said().contains( "io" ) );
})
// the relay traps are one Relay of what they say (forwarding, at once again), a quest bit's scripts a QuestBit of its QBName and QBVal (`test DarkClass`)
TEST(DarkClass_RelayTrapsAreRelaysAndQuestBitScriptsQuestBits, {
	auto delay = object( R"({ "id": 1189, "scripts": [ "trapdelay", "TrapInverter" ], "delay_time": 2.5 })" );
	EXPECT_TRUE( ::describeClass( delay ) );
	const auto& relay = delay.said()["relay"];
	EXPECT_TRUE( lists( delay, "RelayBehavior" ) );
	EXPECT_NEAR( relay["delay"].as<float>( 0.0f ), 2.5f, 0.0f );
	EXPECT_TRUE( relay["invert"].as<bool>( false ) );
	EXPECT_TRUE( relay["forward"].as<bool>( false ) );
	EXPECT_EQ( relay["refire"].as<uf::stl::string>( "" ), uf::stl::string( "fast" ) );
	EXPECT_FALSE( relay.contains( "once" ) );
	EXPECT_FALSE( ::describeClass( delay ) ); // (once)
	auto plain = object( R"({ "id": 2, "scripts": [ "TrapDelay" ] })" );
	::describeClass( plain );
	EXPECT_NEAR( plain.said()["relay"]["delay"].as<float>( -1.0f ), 0.0f, 0.0f ); // (no DelayTime: none)
	auto once = object( R"({ "id": 3, "scripts": [ "OnceRouter" ] })" );
	::describeClass( once );
	EXPECT_TRUE( once.said()["relay"]["once"].as<bool>( false ) );
	auto all = object( R"({ "id": 4, "scripts": [ "RequireAllTrap" ] })" );
	::describeClass( all );
	EXPECT_EQ( all.said()["relay"]["require"].as<uf::stl::string>( "" ), uf::stl::string( "all" ) );
	auto filter = object( R"({ "id": 5, "scripts": [ "TrapQBNegFilter" ], "qb_name": "CorePower" })" );
	::describeClass( filter );
	EXPECT_EQ( filter.said()["relay"]["require"].as<uf::stl::string>( "" ), uf::stl::string( "notQuest" ) );
	EXPECT_EQ( filter.said()["relay"]["quest"].as<uf::stl::string>( "" ), uf::stl::string( "CorePower" ) );
	EXPECT_FALSE( lists( filter, "QuestBitBehavior" ) );
	// TrapQBSet: a QuestBit (set before it passes on) and a Relay
	auto set = object( R"({ "id": 6, "scripts": [ "TrapQBSet" ], "qb_name": "note_2_3", "qb_value": 2 })" );
	EXPECT_TRUE( ::describeClass( set ) );
	EXPECT_TRUE( lists( set, "QuestBitBehavior" ) && lists( set, "RelayBehavior" ) );
	EXPECT_EQ( set.said()["quest"]["name"].as<uf::stl::string>( "" ), uf::stl::string( "note_2_3" ) );
	EXPECT_EQ( set.said()["quest"]["value"].as<int>( 0 ), 2 );
	EXPECT_FALSE( set.said()["quest"]["use"].as<bool>( true ) );
	EXPECT_EQ( set.said()["behaviors"][0].as<uf::stl::string>( "" ), uf::stl::string( "QuestBitBehavior" ) );
	// FrobQB: a Button and a QuestBit a frob sets
	auto frob = object( R"({ "id": 7, "scripts": [ "FrobQB" ], "qb_name": "wattsy", "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( frob ) );
	EXPECT_TRUE( lists( frob, "QuestBitBehavior" ) && lists( frob, "ButtonBehavior" ) );
	EXPECT_FALSE( lists( frob, "RelayBehavior" ) );
	EXPECT_TRUE( frob.said()["quest"]["use"].as<bool>( false ) );
	EXPECT_EQ( frob.said()["quest"]["value"].as<int>( 0 ), 1 ); // (no QBVal: 1)
	EXPECT_EQ( frob.said()["button"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "momentary" ) );
	// one exported with a Button before its relay was said: the relay is added, the Button left as it is
	auto button = object( R"({ "id": 8, "scripts": [ "ElevatorButton" ], "frob": { "world": 2 } })" );
	button.said()["button"]["mode"] = "toggle";
	button.said()["behaviors"].emplace_back( "ButtonBehavior" );
	EXPECT_TRUE( ::describeClass( button ) );
	EXPECT_TRUE( lists( button, "RelayBehavior" ) );
	EXPECT_EQ( button.said()["button"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "toggle" ) );
	EXPECT_EQ( button.said()["behaviors"].size(), (size_t) 2 );
})
// a tripwire (an edge trigger's body) is a Trigger of its TripFlags; destroying and teleporting traps take out or move what their links point at (`test DarkClass`)
TEST(DarkClass_TripwiresAreTriggersAndTrapsRemoveOrTeleportWhatTheyLinkTo, {
	const auto tripwire = []( int flags, const char* scripts = "[ \"TrapNewTripwire\" ]" ) {
		auto node = object( FMT_FORMAT( R"({{ "id": 435, "scripts": {}, "trip_flags": {} }})", scripts, flags ).c_str() );
		node.said()["physics"]["category"] = "trigger";
		return node;
	};
	auto both = tripwire( 35 ); // (enter, exit, the player)
	EXPECT_TRUE( ::describeClass( both ) );
	EXPECT_TRUE( lists( both, "TriggerBehavior" ) );
	const auto& trigger = both.said()["trigger"];
	EXPECT_EQ( trigger["who"].as<int>( 0 ), 1 );
	EXPECT_EQ( trigger["enter"].as<uf::stl::string>( "" ), uf::stl::string( "on" ) );
	EXPECT_EQ( trigger["exit"].as<uf::stl::string>( "" ), uf::stl::string( "on" ) ); // (as the glue did: on as it leaves too)
	EXPECT_FALSE( trigger["once"].as<bool>( true ) );
	EXPECT_FALSE( ::describeClass( both ) ); // (once)
	auto once = tripwire( 41 ); // (enter, once, the player)
	::describeClass( once );
	EXPECT_EQ( once.said()["trigger"]["exit"].as<uf::stl::string>( "" ), uf::stl::string( "off" ) );
	EXPECT_TRUE( once.said()["trigger"]["once"].as<bool>( false ) );
	auto mono = tripwire( 45 );
	::describeClass( mono );
	EXPECT_TRUE( mono.said()["trigger"]["mono"].as<bool>( false ) );
	auto anything = tripwire( 17 ); // (enter, inverted, anything that moves)
	::describeClass( anything );
	EXPECT_EQ( anything.said()["trigger"]["who"].as<int>( 0 ), 1 | 2 | 8 );
	EXPECT_TRUE( anything.said()["trigger"]["invert"].as<bool>( false ) );
	auto unsaid = tripwire( 0 );
	::describeClass( unsaid );
	EXPECT_EQ( unsaid.said()["trigger"]["enter"].as<uf::stl::string>( "" ), uf::stl::string( "on" ) ); // (none: enter)
	auto exits = tripwire( 2 );
	::describeClass( exits );
	EXPECT_EQ( exits.said()["trigger"]["enter"].as<uf::stl::string>( "" ), uf::stl::string( "none" ) );
	EXPECT_EQ( exits.said()["trigger"]["exit"].as<uf::stl::string>( "" ), uf::stl::string( "on" ) );
	auto room = tripwire( 0, "[ \"ZeroGravRoom\" ]" );
	room.said()["dark"]["room_grav"] = 25;
	::describeClass( room );
	EXPECT_TRUE( lists( room, "GravityBehavior" ) );
	EXPECT_EQ( room.said()["trigger"]["who"].as<int>( 0 ), 64 );
	EXPECT_NEAR( room.said()["gravity"]["scale"].as<float>( 1.0f ), 0.25f, 1.0e-6f );
	auto box = object( R"({ "id": 619, "is_room": true })" ); // (a room's box: no Trigger)
	box.said()["physics"]["category"] = "trigger";
	EXPECT_FALSE( ::describeClass( box ) );
	EXPECT_FALSE( box.said().contains( "trigger" ) );
	auto duct = object( R"({ "id": 1891, "scripts": [ "TrapGravity", "TriggerCollide" ] })" ); // (its own gravity as it is turned on: no volume)
	::describeClass( duct );
	EXPECT_FALSE( lists( duct, "TriggerBehavior" ) || lists( duct, "GravityBehavior" ) );
	// traps
	auto destroyer = object( R"({ "id": 366, "scripts": [ "TrapDestroyer" ], "connections": [ { "flavor": "SwitchLink", "target_node": "New Tripwire", "target_id": 316 } ] })" );
	EXPECT_TRUE( ::describeClass( destroyer ) );
	EXPECT_TRUE( lists( destroyer, "RemoveBehavior" ) );
	EXPECT_TRUE( destroyer.said()["remove"]["linked"].as<bool>( false ) );
	EXPECT_FALSE( destroyer.said()["remove"]["dynamic"].as<bool>( true ) );
	auto terminator = object( R"({ "id": 1163, "scripts": [ "Trapterminator" ] })" );
	::describeClass( terminator );
	EXPECT_TRUE( terminator.said()["remove"]["linked"].as<bool>( false ) );
	auto byName = object( R"({ "id": 9, "scripts": [ "DestroyAllByName" ], "connections": [ { "flavor": "SwitchLink", "target_node": "Cylinder Light", "target_id": 1323 } ] })" );
	::describeClass( byName );
	EXPECT_EQ( byName.said()["remove"]["targets"].as<uf::stl::string>( "" ), uf::stl::string( "Cylinder Light" ) );
	EXPECT_FALSE( byName.said()["remove"].contains( "linked" ) );
	auto teleport = object( R"({ "id": 1245, "scripts": [ "TrapTeleport" ] })" );
	EXPECT_TRUE( ::describeClass( teleport ) );
	EXPECT_TRUE( lists( teleport, "TeleportBehavior" ) );
	EXPECT_EQ( teleport.said()["teleport"]["who"].as<uf::stl::string>( "" ), uf::stl::string( "linked" ) );
	auto slayer = object( R"({ "id": 610, "scripts": [ "turret", "TriggerDestroy" ] })" ); // (its links told as it is destroyed: not a volume)
	::describeClass( slayer );
	EXPECT_FALSE( lists( slayer, "RemoveBehavior" ) || lists( slayer, "TriggerBehavior" ) );
})
// moving terrain is a lift (by its MovingTerrain, or a TPathInit link: an export from before that was read), from its TPathInit a leg at a time to where
// its TPathNext points, moving from the start where it is active; its TerrPts are nodes whose TPath link on says the speed of the leg from them, their
// pause and their path limit (`test DarkClass`)
TEST(DarkClass_MovingTerrainIsALiftAndItsTerrPtsItsNodes, {
	auto lift = object( R"({ "id": 1853, "moving_terrain": { "active": true }, "scripts": [ "BaseElevator" ], "connections": [ { "flavor": "TPathInit", "target_id": 1859 }, { "flavor": "TPathNext", "target_id": 1860 } ] })" );
	EXPECT_TRUE( ::describeClass( lift ) );
	EXPECT_TRUE( lists( lift, "PathFollowerBehavior" ) );
	const auto& follower = lift.said()["follower"];
	EXPECT_EQ( follower["mode"].as<uf::stl::string>( "" ), uf::stl::string( "elevator" ) );
	EXPECT_EQ( follower["first"].as<uf::stl::string>( "" ), uf::stl::string( "#1859" ) );
	EXPECT_EQ( follower["target"].as<uf::stl::string>( "" ), uf::stl::string( "TPathNext" ) );
	EXPECT_NEAR( follower["speed"].as<float>( 0.0f ), 2.0f, 0.0f ); // (active: it goes from the start)
	EXPECT_EQ( follower["facing"].as<uf::stl::string>( "" ), uf::stl::string( "none" ) );
	auto still = object( R"({ "id": 548, "moving_terrain": { "active": false }, "connections": [ { "flavor": "TPathInit", "target_id": 552 } ] })" );
	::describeClass( still );
	EXPECT_NEAR( still.said()["follower"]["speed"].as<float>( 1.0f ), 0.0f, 0.0f );
	auto older = object( R"({ "id": 601, "connections": [ { "flavor": "TPathInit", "target_id": 262 }, { "flavor": "TPathNext", "target_id": 263 } ] })" );
	::describeClass( older );
	EXPECT_TRUE( lists( older, "PathFollowerBehavior" ) );
	auto walls = object( R"({ "id": 1852, "moving_terrain": { "active": false }, "scripts": [ "BaseElevator" ] })" ); // (moving terrain with no path: a lift's walls)
	::describeClass( walls );
	EXPECT_FALSE( lists( walls, "PathFollowerBehavior" ) );
	auto point = object( R"({ "id": 1859, "connections": [ { "flavor": "TPath", "target_id": 1860, "speed": 1.8288, "pause": 0.25, "limit": true } ], "incoming_connections": [ { "flavor": "TPathInit", "source_id": 1853 } ] })" );
	EXPECT_TRUE( ::describeClass( point ) );
	EXPECT_TRUE( lists( point, "PathNodeBehavior" ) );
	const auto& node = point.said()["pathNode"];
	EXPECT_EQ( node["next"].as<uf::stl::string>( "" ), uf::stl::string( "TPath" ) );
	EXPECT_EQ( node["alternate"].as<uf::stl::string>( "x" ), uf::stl::string( "" ) );
	EXPECT_NEAR( node["speed"].as<float>( 0.0f ), 1.8288f, 1.0e-6f );
	EXPECT_NEAR( node["wait"].as<float>( 0.0f ), 0.25f, 1.0e-6f );
	EXPECT_TRUE( node["stop"].as<bool>( false ) );
	auto on = object( R"({ "id": 389, "connections": [ { "flavor": "TPath", "target_id": 396, "speed": 2.4384, "pause": 0, "limit": false } ] })" );
	::describeClass( on );
	EXPECT_FALSE( on.said()["pathNode"]["stop"].as<bool>( true ) ); // (no path limit: on past it)
	auto end = object( R"({ "id": 396, "incoming_connections": [ { "flavor": "TPath", "source_id": 389 }, { "flavor": "TPathNext", "source_id": 1889 } ] })" );
	EXPECT_TRUE( ::describeClass( end ) );
	EXPECT_TRUE( lists( end, "PathNodeBehavior" ) );
	EXPECT_FALSE( end.said()["pathNode"].contains( "speed" ) );
	auto unsaid = object( R"({ "id": 263, "connections": [ { "flavor": "TPath", "target_id": 262, "speed": 1.8288, "pause": 0 } ] })" ); // (an export from before its limit was read)
	::describeClass( unsaid );
	EXPECT_TRUE( unsaid.said()["pathNode"]["stop"].as<bool>( false ) ); // (a leg at a time, as the glue went)
})
// a switched light is a LightControl of its children's lights and its own layer, used where its frob runs a script, sounding its kind's Activate; LightSoundOn
// hums too, its ObjSoundName's schema (`test DarkClass`)
TEST(DarkClass_ASwitchedLightIsALightControlAndOneThatHumsAnAmbientSoundToo, {
	auto light = object( R"({ "id": 1940, "scripts": [ "BaseLight", "LightSoundOn" ], "class_tags": "Light Lamp", "frob": { "world": 2 }, "sound": { "schema": "lamp_hum" } })" );
	EXPECT_TRUE( ::describeClass( light ) );
	EXPECT_TRUE( lists( light, "LightControlBehavior" ) && lists( light, "AmbientSoundBehavior" ) && lists( light, "AudioEmitterBehavior" ) );
	const auto& control = light.said()["lightControl"];
	EXPECT_EQ( control["lights"].as<uf::stl::string>( "" ), uf::stl::string( "children" ) );
	EXPECT_EQ( control["layer"].as<int>( -1 ), 1940 );
	EXPECT_TRUE( control["use"].as<bool>( false ) );
	EXPECT_EQ( control["sound"].as<uf::stl::string>( "" ), uf::stl::string( "tags:Light Lamp, Event Activate" ) );
	EXPECT_EQ( light.said()["ambientSound"]["sound"].as<uf::stl::string>( "" ), uf::stl::string( "schema:lamp_hum" ) );
	EXPECT_EQ( light.said()["ambientSound"]["loop"].as<uf::stl::string>( "" ), uf::stl::string( "yes" ) );
	EXPECT_FALSE( light.said().contains( "button" ) );
	auto plain = object( R"({ "id": 7, "scripts": [ "BaseLight" ], "frob": { "world": 0 } })" );
	EXPECT_TRUE( ::describeClass( plain ) );
	EXPECT_FALSE( plain.said()["lightControl"]["use"].as<bool>( true ) ); // (its frob runs no script)
	EXPECT_FALSE( plain.said().contains( "ambientSound" ) );
})
// an ambient (AmbientHacked) is an AmbientSound of its schema: its volume (millibels; none: a fifth), its radius (none: the game's rule for its volume), flags
// 1 everywhere, 4 off, 16 a song's (none); a sound trap plays once, everywhere, what its SoundDescription link or its ObjSoundName says; ObjSoundName alone is none
TEST(DarkClass_AmbientsAndSoundTrapsAreAmbientSounds, {
	auto ambient = object( R"({ "id": 10, "ambient": { "schema": "amb_hum", "volume": -1000, "radius": 6.096, "flags": 4 } })" );
	EXPECT_TRUE( ::describeClass( ambient ) );
	const auto& said = ambient.said()["ambientSound"];
	EXPECT_EQ( said["sound"].as<uf::stl::string>( "" ), uf::stl::string( "schema:amb_hum" ) );
	EXPECT_FALSE( said["on"].as<bool>( true ) );
	EXPECT_TRUE( said["spatial"].as<bool>( false ) );
	EXPECT_NEAR( said["volume"].as<float>( 0.0f ), std::pow( 10.0f, -0.5f ), 1.0e-5f );
	EXPECT_NEAR( said["radius"].as<float>( 0.0f ), 6.096f, 1.0e-5f );
	auto quiet = object( R"({ "id": 11, "sound": { "schema": "amb_wind", "volume": 0, "radius": 0, "flags": 1 } })" ); // (an export from before: its sound's)
	EXPECT_TRUE( ::describeClass( quiet ) );
	EXPECT_NEAR( quiet.said()["ambientSound"]["volume"].as<float>( 0.0f ), 0.2f, 1.0e-6f );
	EXPECT_FALSE( quiet.said()["ambientSound"]["spatial"].as<bool>( true ) );
	EXPECT_FALSE( quiet.said()["ambientSound"].contains( "radius" ) );
	auto song = object( R"({ "id": 12, "ambient": { "schema": "m_song", "flags": 16 } })" );
	::describeClass( song );
	EXPECT_FALSE( song.said().contains( "ambientSound" ) );
	auto trap = object( R"({ "id": 13, "scripts": [ "TrapSound" ], "sound": { "schema": "alarm" }, "connections": [ { "flavor": "SoundDescription", "target_node": "UnknownSchema" } ] })" );
	EXPECT_TRUE( ::describeClass( trap ) );
	EXPECT_EQ( trap.said()["ambientSound"]["sound"].as<uf::stl::string>( "" ), uf::stl::string( "schema:alarm" ) );
	EXPECT_FALSE( trap.said()["ambientSound"]["on"].as<bool>( true ) );
	EXPECT_EQ( trap.said()["ambientSound"]["loop"].as<uf::stl::string>( "" ), uf::stl::string( "no" ) );
	EXPECT_FALSE( trap.said()["ambientSound"]["spatial"].as<bool>( true ) );
	auto described = object( R"({ "id": 14, "scripts": [ "TrapSoundAmb" ], "connections": [ { "flavor": "SoundDescription", "target_node": "klaxon" } ] })" );
	::describeClass( described );
	EXPECT_EQ( described.said()["ambientSound"]["sound"].as<uf::stl::string>( "" ), uf::stl::string( "schema:klaxon" ) );
	auto named = object( R"({ "id": 15, "sound": { "schema": "crate_hit" } })" );
	::describeClass( named );
	EXPECT_FALSE( named.said().contains( "ambientSound" ) );
})
// a message trap is a TextMessage of its UseMsg, used where its frob runs a script; stacked with a delay (ENG2's Trigger Delay) it is a Relay too, scripts
// of one class are one of it, and its class is its archetype's name (`test DarkClass`)
TEST(DarkClass_StackedScriptsAreEachTheirClassesOnce, {
	auto message = object( R"({ "id": 284, "archetype": "Message Trap", "scripts": [ "TrapMessage" ], "message": "Fluidics Control Offline.", "frob": { "world": 2 } })" );
	EXPECT_TRUE( ::describeClass( message ) );
	EXPECT_TRUE( lists( message, "TextMessageBehavior" ) );
	EXPECT_EQ( message.said()["textMessage"]["text"].as<uf::stl::string>( "" ), uf::stl::string( "Fluidics Control Offline." ) );
	EXPECT_TRUE( message.said()["textMessage"]["use"].as<bool>( false ) );
	EXPECT_FALSE( message.said().contains( "button" ) ); // (its frob is its own)
	EXPECT_EQ( message.said()["io"]["kind"].as<uf::stl::string>( "" ), uf::stl::string( "Message Trap" ) );
	EXPECT_FALSE( ::describeClass( message ) ); // (once)
	auto delayed = object( R"({ "id": 393, "archetype": "Trigger Delay", "scripts": [ "TrapDelay", "trapmessage", "TRAPMESSAGE" ], "delay_time": 2, "message": "This lift is malfunctioning." })" );
	EXPECT_TRUE( ::describeClass( delayed ) );
	EXPECT_EQ( delayed.said()["behaviors"].size(), (size_t) 2 );
	EXPECT_EQ( delayed.said()["behaviors"][0].as<uf::stl::string>( "" ), uf::stl::string( "RelayBehavior" ) ); // (told first)
	EXPECT_EQ( delayed.said()["behaviors"][1].as<uf::stl::string>( "" ), uf::stl::string( "TextMessageBehavior" ) );
	EXPECT_NEAR( delayed.said()["relay"]["delay"].as<float>( 0.0f ), 2.0f, 0.0f );
	EXPECT_FALSE( delayed.said()["textMessage"]["use"].as<bool>( true ) );
	auto unknown = object( R"({ "id": 9, "archetype": "Unknown" })" );
	::describeClass( unknown );
	EXPECT_FALSE( unknown.said()["io"].contains( "kind" ) );
	// one class of two scripts: one Button; one LightControl and one AmbientSound
	auto button = object( R"({ "id": 10, "scripts": [ "TweqDepressable", "BaseButton" ], "frob": { "world": 2 } })" );
	::describeClass( button );
	EXPECT_EQ( button.said()["button"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "momentary" ) );
	EXPECT_EQ( button.said()["behaviors"].size(), (size_t) 2 ); // (ButtonBehavior, AudioEmitterBehavior)
	auto light = object( R"({ "id": 11, "scripts": [ "LightSoundOn", "BaseLight" ] })" );
	::describeClass( light );
	EXPECT_TRUE( lists( light, "LightControlBehavior" ) && lists( light, "AmbientSoundBehavior" ) );
	EXPECT_EQ( light.said()["behaviors"].size(), (size_t) 3 );
})
// an AI's frob (a creature's, a camera's, a turret's) is its AI's: no Button of none; nor is a door's, which is a Mover with the classes of its other scripts
TEST(DarkClass_AnAIsOrADoorsFrobIsNoButton, {
	auto camera = object( R"({ "id": 68, "ai": "camera", "scripts": [ "basemonster", "cameradeath", "cameraalert" ], "frob": { "world": 2 } })" );
	::describeClass( camera );
	EXPECT_FALSE( camera.said().contains( "button" ) );
	auto searched = object( R"({ "id": 70, "scripts": [ "ContainerScript" ], "frob": { "world": 2 } })" ); // (no AI: as before)
	::describeClass( searched );
	EXPECT_TRUE( searched.said().contains( "button" ) );
	auto door = object( R"({ "id": 71, "scripts": [ "TrapMessage" ], "message": "Access Denied.", "frob": { "world": 2 }, "door": { "is_rotating": false, "closed": 0, "open": 2, "speed": 1, "axis": 0, "status": 0 } })" );
	EXPECT_TRUE( ::describeClass( door ) );
	EXPECT_TRUE( lists( door, "MoverBehavior" ) && lists( door, "TextMessageBehavior" ) );
	EXPECT_FALSE( door.said().contains( "button" ) );
	EXPECT_FALSE( door.said()["mover"]["use"].as<bool>( true ) );
})
#endif
