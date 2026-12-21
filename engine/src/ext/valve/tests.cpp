// a game model as a graph (`test Mdl`); needs HL2 files from the config's VPKs, otherwise does nothing
#if UF_USE_VALVE
#include <uf/ext/valve/mdl.h>
#include <uf/ext/valve/common.h>
#include <uf/engine/animation/animator.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/ext/valve/keyvalues.h>
#include <uf/ext/valve/vtf.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/math/physics/impl.h>
#include <cfloat>
#include <uf/engine/description/description.h>
#include <uf/utils/tests/tests.h>

namespace {
	const uf::stl::string citizen = "valve://models/humans/group01/male_02.mdl";
	bool available() { return uf::vfs::exists( citizen ) && uf::vfs::exists( "valve://models/humans/group01/male_02.phy" ); }

	struct Model {
		uf::graph::ImportContext import;
		uf::Object root; // (its instance's: uf::Animator, as process gives it)
		Model( const char* animation = NULL, const uf::stl::string& path = citizen ) {
			ext::json::Value said;
			said["graph"]["storage"]["own"] = true; // (not the scene's: what a run leaves there is found by the next)
			if ( animation ) said["graph"]["valve"]["sequences"].emplace_back( animation );
			said["graph"]["exporter"]["enabled"] = false;
			import.layers = { uf::description::fromKeys( said ) };
			ext::valve::readMdl( import, path );
			// its instance on its root, by hand: its model, where it was put, what it is said to be (as the loader's root has them)
			auto& origin = root.getComponent<uf::description::Origin>();
			for ( const auto& layer : import.layers ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
			auto& instance = root.getComponent<uf::graph::Instance>();
			instance.model = import.model;
			instance.hold.home = &uf::graph::holderOf( import );
			instance.hold.alive = resources().mutex;
			uf::animator::build( root );
		}
		uf::Animator& animator() { return *uf::animator::of( root ); }
		// a bone's place as posed (graph space)
		pod::Vector3f where( const char* name ) {
			const auto& model = uf::graph::modelOf( root );
			for ( int32_t i = 0; i < (int32_t) model.nodes.size(); ++i ) if ( uf::graph::nameOf( model, i ) == name ) return uf::matrix::multiply<float>( uf::animator::world( uf::animator::of( root ), i ), pod::Vector3f{ 0, 0, 0 }, 1.0f );
			return pod::Vector3f{ NAN, NAN, NAN };
		}
		uf::graph::Resources& resources() { return uf::graph::ofHolder<uf::graph::Resources>( import ); }
		// what its importer said of its rig and its ragdoll, as its Animator's table says them
		ext::json::Value rigging() {
			ext::json::Value rig;
			uf::property::save( uf::Animator::Rigging::properties(), &animator().rigging, rig, true );
			return rig["graph"];
		}
	};
}

TEST(Mdl_ASkeletonIsNodesAndASkinWhoseInverseBindMatricesUndoTheirNodes, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.import;
	EXPECT_TRUE( graph.model->nodes.size() == 57 ); // 56 bones, and the model
	EXPECT_TRUE( graph.model->skins.size() == 1 );
	auto& skin = model.resources().skins[graph.model->skins[0]];
	EXPECT_TRUE( skin.joints.size() == 56 );
	EXPECT_TRUE( skin.inverseBindMatrices.size() == 56 );
	EXPECT_TRUE( graph.model->nodes[56].skin == 0 && graph.model->nodes[56].mesh == 0 );

	float worst = 0.0f;
	for ( size_t i = 0; i < 56; ++i ) {
		EXPECT_TRUE( skin.joints[i] == (int32_t) i );
		EXPECT_TRUE( graph.model->nodes[i].parent < (int32_t) i ); // a bone comes after the one it hangs from
		auto product = skin.inverseBindMatrices[i] * uf::graph::placeOf( graph, (int32_t) i );
		auto identity = uf::matrix::identity();
		for ( size_t k = 0; k < 16; ++k ) worst = std::max( worst, std::abs( product[k] - identity[k] ) );
	}
	EXPECT_TRUE( worst < 1.0e-4f );

	// the pelvis is where the file says: 38.57 inches up
	auto pelvis = uf::transform::fromMatrix( uf::graph::placeOf( graph, 0 ) );
	EXPECT_NEAR( pelvis.position.y, 38.57f * 0.0254f, 0.01f );
})

TEST(Mdl_TheVerticesAreBoneRelativeAndNearTheirBones, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.import;
	auto& skin = model.resources().skins[graph.model->skins[0]];
	auto& mesh = model.resources().meshes[graph.model->meshes[0]];

	size_t vertices = 0, distant = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			auto local = uf::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++vertices;
			if ( uf::vector::norm( local ) > 0.6f ) ++distant;
		}
	}
	EXPECT_TRUE( vertices > 1000 );
	EXPECT_TRUE( distant == 0 );
})

TEST(Mdl_ThePhysicsOfAModelIsTheDescriptionOfItsRagdoll, {
	if ( !available() ) return;
	Model model;
	auto description = model.rigging()["ragdoll"];
	EXPECT_TRUE( description["bodies"].size() == 15 );
	EXPECT_TRUE( description["constraints"].size() == 14 );
	EXPECT_TRUE( description["collide"].size() == 13 );
	EXPECT_FALSE( description.contains( "mass" ) ); // (its bodies' masses say it)
	EXPECT_TRUE( description["selfCollide"].as<uf::stl::string>() == "pairs" );
	EXPECT_TRUE( description["bodies"][0]["surfaceprop"].as<uf::stl::string>() == "flesh" );

	float mass = 0.0f;
	bool pelvis = false;
	for ( size_t i = 0; i < description["bodies"].size(); ++i ) {
		auto& body = description["bodies"][i];
		mass += body["mass"].as<float>();
		pelvis = pelvis || body["name"].as<uf::stl::string>() == "ValveBiped.Bip01_Pelvis";
	}
	EXPECT_NEAR( mass, 90.0f, 0.5f );
	EXPECT_TRUE( pelvis );

	// a knee bends one way, limits per axis in degrees: [0, 0], [0, 0], [-12, 126]
	for ( size_t i = 0; i < description["constraints"].size(); ++i ) {
		auto& constraint = description["constraints"][i];
		if ( constraint["child"].as<uf::stl::string>() != "ValveBiped.Bip01_R_Calf" ) continue;
		auto& limits = constraint["limits"];
		EXPECT_TRUE( limits.size() == 6 );
		EXPECT_NEAR( limits[4].as<float>(), -12.0f, 0.01f );
		EXPECT_NEAR( limits[5].as<float>(), 126.0f, 0.01f );
	}
})

TEST(Mdl_TheHullOfASolidIsWhereTheSkinOfItsBoneIs, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.import;
	auto& skin = model.resources().skins[graph.model->skins[0]];
	auto& mesh = model.resources().meshes[graph.model->meshes[0]];
	auto description = model.rigging()["ragdoll"];

	// the mean of the vertices a bone moves the most, in the space of that bone, for each bone
	uf::stl::vector<pod::Vector3f> sum( skin.joints.size(), pod::Vector3f{} );
	uf::stl::vector<size_t> count( skin.joints.size(), 0 );
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			sum[joints[best]] += uf::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++count[joints[best]];
		}
	}

	size_t checked = 0;
	for ( size_t b = 0; b < description["bodies"].size(); ++b ) {
		auto& body = description["bodies"][b];
		if ( !ext::json::isObject( body["hull"] ) ) continue;
		size_t joint = skin.joints.size();
		for ( size_t j = 0; j < skin.joints.size(); ++j ) if ( uf::graph::nameOf( graph, skin.joints[j] ) == body["name"].as<uf::stl::string>() ) joint = j;
		EXPECT_TRUE( joint < skin.joints.size() && count[joint] > 0 );
		if ( joint >= skin.joints.size() || count[joint] == 0 ) continue;

		pod::Vector3f mean = sum[joint] / (float) count[joint];
		pod::Vector3f lo = { FLT_MAX, FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		auto& points = body["hull"]["points"];
		for ( size_t i = 0; i + 2 < points.size(); i += 3 ) {
			pod::Vector3f p = { points[i].as<float>(), points[i + 1].as<float>(), points[i + 2].as<float>() };
			lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
		}
		const float slack = 0.06f;
		EXPECT_TRUE( mean.x > lo.x - slack && mean.x < hi.x + slack && mean.y > lo.y - slack && mean.y < hi.y + slack && mean.z > lo.z - slack && mean.z < hi.z + slack );
		++checked;
	}
	EXPECT_TRUE( checked == 15 );
})

TEST(Mdl_ASequenceInTheModelItselfIsReadToo, {
	if ( !available() ) return;
	Model model( "ragdoll" );
	auto& graph = model.import;
	EXPECT_TRUE( graph.model->animations.size() == 1 );
	if ( graph.model->animations.size() != 1 ) return;
	auto& animation = model.resources().animations[graph.model->animations[0]];
	EXPECT_NEAR( animation.end, 100.0f / 30.0f, 1.0e-3f ); // 101 frames
	bool found = false;
	for ( auto& channel : animation.channels ) {
		if ( channel.node != 0 || channel.path != "translation" ) continue;
		found = true;
		EXPECT_NEAR( animation.samplers[channel.sampler].outputs[0].y, 38.5669f * 0.0254f, 0.005f );
	}
	EXPECT_TRUE( found );
})

TEST(Mdl_ASequenceOfTheModelIsAnAnimationOfItsGraph, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& graph = model.import;
	EXPECT_TRUE( graph.model->animations.size() == 1 );
	if ( graph.model->animations.size() != 1 ) return;
	auto& animation = model.resources().animations[graph.model->animations[0]];
	EXPECT_TRUE( animation.name == "idle_subtle" );
	EXPECT_TRUE( animation.channels.size() == 112 );
	EXPECT_NEAR( animation.end, 279.0f / 30.0f, 1.0e-3f ); // 280 frames

	// first track is the pelvis position: 38.14 inches up in frame 0
	for ( auto& channel : animation.channels ) {
		auto& sampler = animation.samplers[channel.sampler];
		EXPECT_TRUE( sampler.inputs.size() == 280 && sampler.outputs.size() == 280 );
		if ( channel.path == "rotation" ) {
			float worst = 0.0f;
			for ( auto& q : sampler.outputs ) worst = std::max( worst, std::abs( uf::vector::norm( q ) - 1.0f ) );
			EXPECT_TRUE( worst < 1.0e-3f ); // turns: unit quaternions
		}
		if ( channel.node == 0 && channel.path == "translation" ) EXPECT_NEAR( sampler.outputs[0].y, 38.14f * 0.0254f, 0.01f );
	}
})

TEST(Mdl_AMaterialIsOpaqueUnlessItSaysItIsNot, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.import;
	const char* names[] = { "models/props_vehicles/car005a_01", "effects/fogcards/fogcard_01a", "models/pigeon/pigeon_sheet", "glass/glasswindow007a" };
	for ( auto name : names ) impl::addMaterial( graph, name );
	impl::loadMaterialImages( graph, model.resources() );
	auto& materials = model.resources().materials;
	EXPECT_TRUE( materials["models/props_vehicles/car005a_01"].modeAlpha == pod::Material::AlphaMode::OPAQUE );
	EXPECT_TRUE( materials["glass/glasswindow007a"].modeAlpha == pod::Material::AlphaMode::BLEND );
	// `$additive` over `$translucent`, tinted by its `$color` ([.60 .45 .32])
	const auto& fogcard = materials["effects/fogcards/fogcard_01a"];
	EXPECT_TRUE( fogcard.modeAlpha == pod::Material::AlphaMode::ADDITIVE );
	EXPECT_NEAR( fogcard.colorBase[0], 0.60f, 1.0e-4f ); EXPECT_NEAR( fogcard.colorBase[2], 0.32f, 1.0e-4f );
	EXPECT_TRUE( materials["models/pigeon/pigeon_sheet"].modeAlpha == pod::Material::AlphaMode::MASK ); // `"$alphatest" 1`, a value with no quotes
})

namespace {
	using ext::valve::KeyValues;
	bool read( KeyValues& kv, const uf::stl::string& text, ext::valve::KeyValuesOptions options = ext::valve::KeyValuesOptions{} ) { return ext::valve::parseKeyValues( kv, text, options ); }
	bool has( const KeyValues& block, const uf::stl::string& key ) { return block.find( key ) != NULL; }
}

TEST(KeyValues_AStringIsQuotedOrNotAndABlockIsInBraces, {
	KeyValues kv;
	bool whole = read( kv, R"vmt(
"LightmappedGeneric"
{
	"$basetexture" "brick/wall" // a comment
	"$alphatest" 1
	$translucent 0
	"$color" "[1 1 1]"
	"$tint" [0 0.5 1]
	// "$nothing" "here"
	"Proxies"
	{
		"Sine" { "resultVar" "$alpha" }
	}
}
)vmt" );
	EXPECT_TRUE( whole );
	EXPECT_TRUE( kv.block );
	EXPECT_EQ( kv.children.size(), (size_t) 1 );
	auto& shader = kv.children[0];
	EXPECT_TRUE( shader.block && shader.key == "LightmappedGeneric" );
	EXPECT_EQ( shader.children.size(), (size_t) 6 );
	EXPECT_TRUE( shader.get( "$basetexture" ) == "brick/wall" );
	EXPECT_TRUE( shader.get( "$alphatest" ) == "1" );
	EXPECT_TRUE( shader.get( "$ALPHATEST" ) == "1" ); // keys are of any case
	EXPECT_TRUE( shader.get( "$translucent" ) == "0" );
	EXPECT_TRUE( shader.get( "$color" ) == "[1 1 1]" );
	EXPECT_TRUE( shader.get( "$tint" ) == "[0 0.5 1]" );
	EXPECT_FALSE( has( shader, "$nothing" ) );
	EXPECT_TRUE( shader.get( "$nothing", "none" ) == "none" );
	auto* sine = shader.find( "proxies" ) ? shader.find( "proxies" )->find( "sine" ) : NULL;
	EXPECT_TRUE( sine != NULL );
	if ( sine ) EXPECT_TRUE( sine->get( "resultvar" ) == "$alpha" );
})

TEST(KeyValues_ACommentIsNotInAStringAndAStringCanGoOverLines, {
	KeyValues kv;
	EXPECT_TRUE( read( kv, "\"a\" \"http://x//y\" // trailing\n\"b\" \"two\nlines\"\n\"c\" \"3\"//with no space\n\"d\" \"4\"\r\n" ) );
	EXPECT_EQ( kv.children.size(), (size_t) 4 );
	EXPECT_TRUE( kv.get( "a" ) == "http://x//y" );
	EXPECT_TRUE( kv.get( "b" ).find( "two" ) == 0 && kv.get( "b" ).find( "lines" ) != uf::stl::string::npos );
	EXPECT_TRUE( kv.get( "c" ) == "3" );
	EXPECT_TRUE( kv.get( "d" ) == "4" );
})

TEST(KeyValues_AConditionLeavesAnEntryOutWhenItIsFalse, {
	const char* text = R"kv(
"a" "1" [$WIN32]
"b" "2" [$X360]
"c" [!$X360] "3"
"d" "4" [$X360 || $WIN32]
"e" "5" [$WIN32 && $X360]
"f" "6" [!$WIN32 || $X360]
"blk" { "x" "1" } [$X360]
"blk2" [$WIN32] { "y" "1" }
"g" "7"
)kv";
	KeyValues pc;
	EXPECT_TRUE( read( pc, text ) );
	EXPECT_EQ( pc.children.size(), (size_t) 5 );
	for ( auto key : { "a", "c", "d", "blk2", "g" } ) EXPECT_TRUE( has( pc, key ) );
	for ( auto key : { "b", "e", "f", "blk" } ) EXPECT_FALSE( has( pc, key ) );
	EXPECT_TRUE( pc.get( "c" ) == "3" );
	EXPECT_TRUE( pc.find( "blk2" )->block && pc.find( "blk2" )->get( "y" ) == "1" );

	ext::valve::KeyValuesOptions console; console.defines = { "X360" };
	KeyValues x360;
	EXPECT_TRUE( read( x360, text, console ) );
	for ( auto key : { "b", "d", "f", "blk", "g" } ) EXPECT_TRUE( has( x360, key ) );
	for ( auto key : { "a", "c", "e", "blk2" } ) EXPECT_FALSE( has( x360, key ) );
})

// entity lump: keyless blocks, repeating keys (outputs) in order, values with braces
TEST(KeyValues_AnEntityLumpIsABlockOfPairsEachAndTheirOutputsRepeat, {
	KeyValues kv;
	EXPECT_TRUE( read( kv, R"kv(
{
"classname" "worldspawn"
"skyname" "sky_day01_01"
}
{
"classname" "func_button"
"OnPressed" "door,Open,,0,-1"
"OnPressed" "light,TurnOn,,0.5,-1"
"message" "{not a brace}"
"model" "*12"
}
)kv" ) );
	EXPECT_EQ( kv.children.size(), (size_t) 2 );
	EXPECT_TRUE( kv.children[0].block && kv.children[0].key.empty() );
	EXPECT_TRUE( kv.children[0].get( "classname" ) == "worldspawn" );
	auto& button = kv.children[1];
	EXPECT_EQ( button.children.size(), (size_t) 5 );
	EXPECT_TRUE( button.get( "message" ) == "{not a brace}" );
	EXPECT_TRUE( button.get( "OnPressed" ) == "light,TurnOn,,0.5,-1" ); // the last
	EXPECT_TRUE( button.find( "OnPressed" )->value == "door,Open,,0,-1" ); // the first
	EXPECT_TRUE( button.children[1].key == "OnPressed" && button.children[2].key == "OnPressed" ); // and in the order they are in
})

TEST(KeyValues_AFileThatIsNotWholeIsReadAsFarAsItGoes, {
	KeyValues kv;
	EXPECT_FALSE( read( kv, "\"a\" { \"b\" \"c\"" ) ); // never closed
	EXPECT_TRUE( kv.children.size() == 1 && kv.children[0].block && kv.children[0].get( "b" ) == "c" );

	EXPECT_FALSE( read( kv, "\"a\" \"1\" } \"b\" \"2\"" ) ); // a brace that closes nothing
	EXPECT_TRUE( kv.get( "a" ) == "1" && kv.get( "b" ) == "2" );

	EXPECT_FALSE( read( kv, "\"a\" \"1\" \"b\"" ) ); // a key with nothing
	EXPECT_TRUE( kv.get( "a" ) == "1" );
	EXPECT_FALSE( read( kv, "\"a\" \"1\" \"b\" }" ) ); // nor is it the brace of what is not open

	EXPECT_FALSE( read( kv, "\"a\" \"1" ) ); // a quote never closed

	const char text[] = "\"a\" \"1\"\0\"b\" \"2\"";
	EXPECT_TRUE( read( kv, uf::stl::string( text, sizeof(text) - 1 ) ) );
	EXPECT_EQ( kv.children.size(), (size_t) 1 );
})

TEST(KeyValues_ABackslashIsAnEscapeOnlyWhenTheFileSaysItIs, {
	const char* text = R"kv("a" "x\\y" "b" "t\tb" "c" "say \"hi\"")kv";
	KeyValues kv;
	EXPECT_TRUE( read( kv, "\"a\" \"x\\\\y\" \"b\" \"models\\props\"" ) ); // a path: left as it is
	EXPECT_TRUE( kv.get( "a" ) == "x\\\\y" && kv.get( "b" ) == "models\\props" );

	ext::valve::KeyValuesOptions steam; steam.escapes = true;
	EXPECT_TRUE( read( kv, text, steam ) );
	EXPECT_TRUE( kv.get( "a" ) == "x\\y" );
	EXPECT_TRUE( kv.get( "b" ) == "t\tb" );
	EXPECT_TRUE( kv.get( "c" ) == "say \"hi\"" );
})

TEST(KeyValues_ASteamLibraryFoldersFileHasItsPathsInItsNumberedBlocks, {
	ext::valve::KeyValuesOptions steam; steam.escapes = true;
	KeyValues kv;
	EXPECT_TRUE( read( kv, R"kv(
"libraryfolders"
{
	"0"
	{
		"path"		"C:\\Program Files (x86)\\Steam"
		"label"		""
		"apps"
		{
			"228980"		"1048576"
		}
	}
	"1"
	{
		"path"		"D:\\Games\\SteamLibrary"
	}
}
)kv", steam ) );
	auto* folders = kv.find( "LibraryFolders" );
	EXPECT_TRUE( folders != NULL );
	if ( folders ) {
		EXPECT_EQ( folders->children.size(), (size_t) 2 );
		EXPECT_TRUE( folders->children[0].get( "path" ) == "C:\\Program Files (x86)\\Steam" );
		EXPECT_TRUE( folders->children[1].get( "path" ) == "D:\\Games\\SteamLibrary" );
		EXPECT_TRUE( folders->children[0].find( "apps" )->block );
	}
})

// a VMT is a shader and a block of parameters, patches include a VMT with `insert` and `replace`
TEST(Vmt_AMaterialIsItsParametersOfTheLevelThePcHas, {
	uf::Serializer vmt;
	EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt(
"LightmappedGeneric"
{
	"$basetexture" "Brick\Wall"
	"$alphatest" 1
	"$color" "[1 1 1]"
	">=DX90" { "$bumpmap" "brick/wall_normal" }
	"<DX90" { "$bumpmap" "brick/wall_flat" "$fallback" "yes" }
	"LightmappedGeneric_DX9" { "$envmap" "env_cubemap" }
	"LightmappedGeneric_DX8" { "$envmap" "env_cubemap_dx8" "$dx8only" 1 }
	"Proxies" { "Sine" { "resultVar" "$alpha" "sinePeriod" "2" } }
}
)vmt" ) );
	EXPECT_TRUE( vmt["shader"].as<uf::stl::string>("") == "lightmappedgeneric" );
	EXPECT_TRUE( vmt["$basetexture"].as<uf::stl::string>("") == "brick/wall" ); // lower case, the separators of a path /
	EXPECT_EQ( vmt["$alphatest"].as<int>(0), 1 );
	EXPECT_TRUE( vmt["$bumpmap"].as<uf::stl::string>("") == "brick/wall_normal" );
	EXPECT_TRUE( vmt["$fallback"].as<uf::stl::string>("none") == "none" );
	EXPECT_TRUE( vmt["$envmap"].as<uf::stl::string>("") == "env_cubemap" );
	EXPECT_EQ( vmt["$dx8only"].as<int>(-1), -1 );
	EXPECT_TRUE( vmt["resultvar"].as<uf::stl::string>("none") == "none" );
	EXPECT_TRUE( vmt["sineperiod"].as<uf::stl::string>("none") == "none" );

	uf::Serializer none;
	EXPECT_FALSE( ext::valve::parseVmt( none, "// nothing but a comment\n" ) );

	uf::Serializer patch;
	EXPECT_TRUE( ext::valve::parseVmt( patch, R"vmt(
"patch" { "include" "materials/not/a/material.vmt" "insert" { "$color" "[1 0 0]" } "replace" { "$alphatest" 1 } }
)vmt" ) );
	EXPECT_TRUE( patch["$color"].as<uf::stl::string>("") == "[1 0 0]" );
	EXPECT_EQ( patch["$alphatest"].as<int>(0), 1 );
	EXPECT_TRUE( patch["shader"].as<uf::stl::string>("none") == "none" );
})

TEST(Vmt_APatchIsTheMaterialItIncludesWithItsOwnOverIt, {
	if ( !available() ) return;
	uf::Serializer vmt;
	EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt(
"patch" { "include" "materials/models/pigeon/pigeon_sheet.vmt" "insert" { "$color" "[1 0 0]" } "replace" { "$alphatestreference" 0.25 } }
)vmt" ) );
	EXPECT_EQ( vmt["$alphatest"].as<int>(0), 1 ); // the pigeon's
	EXPECT_FALSE( vmt["$basetexture"].as<uf::stl::string>("").empty() );
	EXPECT_FALSE( vmt["shader"].as<uf::stl::string>("").empty() );
	EXPECT_TRUE( vmt["$color"].as<uf::stl::string>("") == "[1 0 0]" ); // its own
	EXPECT_NEAR( vmt["$alphatestreference"].as<float>(0.0f), 0.25f, 1.0e-4f );
})

TEST(Mdl_AHumansIkChainsAreItsArmsAndLegsWithTheirPolesAndLimits, {
	if ( !available() ) return;
	Model model;
	auto chains = model.rigging()["ik"];
	EXPECT_TRUE( ext::json::isArray( chains ) && chains.size() == 4 );
	uf::stl::unordered_map<uf::stl::string, ext::json::Value> byName;
	ext::json::forEach( chains, [&]( ext::json::Value& chain ){ byName[chain["name"].as<uf::stl::string>( "" )] = chain; });
	for ( auto name : { "rhand", "lhand", "rfoot", "lfoot" } ) EXPECT_TRUE( byName.count( name ) == 1 );
	if ( byName.count( "rfoot" ) == 0 ) return;
	auto& leg = byName["rfoot"];
	EXPECT_TRUE( leg["joints"].size() == 3 );
	EXPECT_TRUE( leg["joints"][0].as<uf::stl::string>( "" ) == "ValveBiped.Bip01_R_Thigh" && leg["joints"][1].as<uf::stl::string>( "" ) == "ValveBiped.Bip01_R_Calf" && leg["joints"][2].as<uf::stl::string>( "" ) == "ValveBiped.Bip01_R_Foot" );
	EXPECT_TRUE( ext::json::isArray( leg["pole"] ) && leg["pole"].size() == 3 );
	EXPECT_TRUE( ext::json::isObject( leg["limits"]["ValveBiped.Bip01_R_Calf"] ) ); // the knee has limits, from the .phy
	EXPECT_TRUE( leg["limits"]["ValveBiped.Bip01_R_Calf"]["rest"].size() == 4 );
})

// raised leg bends the knee the right way, the pole is in the thigh's axes which are rolled in the skin pose
TEST(Mdl_ALegIsSolvedToATargetWithItsKneeForward, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& root = model.root;
	root.getComponent<uf::graph::DrawDefaults>().skinned = true;
	model.animator().rig.stale = true;
	uf::graph::animate( root, "idle_subtle" );
	for ( int i = 0; i < 12; ++i ) uf::graph::updateAnimation( root, 1.0f / 60.0f );
	auto where = [&]( const char* name ) {
		return model.where( name );
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	const auto hip = where( "ValveBiped.Bip01_R_Thigh" ), foot = where( "ValveBiped.Bip01_R_Foot" );
	const pod::Vector3f target = { foot.x, foot.y + 0.25f, foot.z + 0.2f };
	EXPECT_TRUE( uf::graph::ikTarget( root, "rfoot", target ) );
	uf::graph::updateAnimation( root, 1.0f / 60.0f );
	const auto knee = where( "ValveBiped.Bip01_R_Calf" ), reached = where( "ValveBiped.Bip01_R_Foot" );
	EXPECT_NEAR( uf::vector::norm( reached - target ), 0.0f, 0.01f );
	const auto line = ( hip + reached ) * 0.5f;
	EXPECT_GT( knee.z - line.z, 0.05f );

	// and it is let go: the leg is as the animation has it
	EXPECT_TRUE( uf::graph::ikRelease( root, "rfoot" ) );
	uf::graph::updateAnimation( root, 1.0f / 60.0f );
	EXPECT_NEAR( uf::vector::norm( where( "ValveBiped.Bip01_R_Foot" ) - foot ), 0.0f, 0.02f );
})

TEST(Mdl_ACitizenStandsWithOneFootOnAStep, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& root = model.root;
	root.getComponent<uf::graph::DrawDefaults>().skinned = true;
	model.animator().rigging.ground.feet = { "rfoot", "lfoot" };
	model.animator().rigging.ground.rate = 1000.0f;
	model.animator().rig.stale = true;

	pod::World world;
	uf::Object floorObject, stepObject;
	auto& floor = uf::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
	uf::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
	floor.transform->position = { 0, -0.5f, 0 }; // its top is at 0
	auto& step = uf::physics::create( world, stepObject, 0.0f, pod::Vector3f{} );
	uf::physics::initialize( step, pod::OBB{ .center = {}, .extent = { 2.5f, 0.125f, 5 } } );
	step.transform->position = { 2.5f, 0.125f, 0 };
	uf::physics::substep( world, 1.0f / 60.0f, 1 );
	model.animator().rig.ground.world = &world;

	uf::graph::animate( root, "idle_subtle" );
	for ( int i = 0; i < 30; ++i ) uf::graph::updateAnimation( root, 1.0f / 60.0f );
	auto where = [&]( const char* name ) {
		return model.where( name );
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	const auto right = where( "ValveBiped.Bip01_R_Foot" ), left = where( "ValveBiped.Bip01_L_Foot" );
	EXPECT_NEAR( right.y - left.y, 0.25f, 0.02f ); // one on the step and one on the floor
	EXPECT_NEAR( left.y, 0.1087f, 0.03f );
	EXPECT_GT( model.animator().rig.chains.size(), (size_t) 0 );

	uf::physics::destroy( stepObject );
	uf::physics::destroy( floorObject );
	model.animator().rig.ground.world = NULL;
})

TEST(Mdl_AWalkingAnimationSaysWhenEachFootIsDown, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "walk_all" );
	auto rules = model.rigging()["rig"]["rules"]["walk_all"];
	EXPECT_TRUE( ext::json::isArray( rules ) && rules.size() == 2 );
	if ( !ext::json::isArray( rules ) || rules.size() != 2 ) return;
	for ( size_t i = 0; i < 2; ++i ) {
		auto& rule = rules[i];
		const bool left = rule["chain"].as<uf::stl::string>( "" ) == "lfoot";
		EXPECT_TRUE( left || rule["chain"].as<uf::stl::string>( "" ) == "rfoot" );
		EXPECT_EQ( rule["type"].as<int>( 0 ), 3 ); // on the ground
		EXPECT_NEAR( rule["start"].as<float>( 0 ), left ? 0.9333f : 0.4333f, 2.0e-3f );
		EXPECT_NEAR( rule["peak"].as<float>( 0 ), left ? 1.1667f : 0.6667f, 2.0e-3f );
		EXPECT_NEAR( rule["tail"].as<float>( 0 ), left ? 1.7f : 1.2f, 2.0e-3f );
		EXPECT_NEAR( rule["end"].as<float>( 0 ), left ? 1.9333f : 1.4333f, 2.0e-3f );
	}
})

// citizen walk: with foot locks a planted foot does not slide, without it does
TEST(Mdl_ACitizenWalkingWithFootLocksDoesNotSlideItsFeet, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	auto slide = [&]( bool lock ) {
		Model model( "walk_all" );
		auto& root = model.root;
		root.getComponent<uf::graph::DrawDefaults>().skinned = true;
		model.animator().rigging.ground.feet = { "rfoot", "lfoot" };
		model.animator().rigging.ground.lock = lock;
		model.animator().rig.stale = true;
		pod::World world;
		uf::Object floorObject;
		auto& entity = model.root; // (the model's root entity: what walks)
		auto& floor = uf::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
		uf::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
		floor.transform->position = { 0, -0.5f, 0 };
		uf::physics::substep( world, 1.0f / 60.0f, 1 );
		model.animator().rig.ground.world = &world;
		auto& transform = entity.getComponent<pod::Transform<>>();
		uf::graph::animate( root, "walk_all" );
		auto* animator = uf::animator::of( root );
		auto& animation = model.resources().animations[animator->sequence.front()];
		auto where = [&]( const char* name ) {
			return model.where( name );
			return pod::Vector3f{ NAN, NAN, NAN };
		};
		float worst = 0.0f, first = NAN;
		for ( int frame = 0; frame < 120; ++frame ) {
			transform.position.z += 0.3f / 60.0f; // the entity: 0.3 m a second
			uf::graph::updateAnimation( root, 1.0f / 60.0f );
			const float phase = animator->time / animation.end;
			if ( phase < 0.5f ) first = NAN; // a step of its own in each cycle
			if ( frame > 20 && phase > 0.74f && phase < 0.97f ) {
				const float z = transform.position.z + where( "ValveBiped.Bip01_R_Foot" ).z;
				if ( std::isnan( first ) ) first = z;
				worst = std::max( worst, std::fabs( z - first ) );
			}
		}
		model.animator().rig.ground.world = NULL;
		uf::physics::destroy( floorObject );
		return worst;
	};
	const float locked = slide( true ), free = slide( false );
	EXPECT_LT( locked, 0.01f ); // the foot is where it was put down
	EXPECT_GT( free, 0.05f );
})

TEST(Mdl_AJiggleBoneIsASpringBoneWithTheModelsOwnNumbers, {
	const uf::stl::string sack = "valve://models/props_hive/websackceiling04.mdl";
	if ( !uf::vfs::exists( sack ) ) return;
	Model model( NULL, sack );
	auto springs = model.rigging()["springs"];
	EXPECT_TRUE( ext::json::isArray( springs ) && springs.size() >= 1 );
	if ( !ext::json::isArray( springs ) || springs.empty() ) return;
	auto& spring = springs[0];
	bool named = false;
	for ( int32_t i = 0; i < (int32_t) model.import.model->nodes.size(); ++i ) named = named || uf::graph::nameOf( model.import, i ) == spring["bone"].as<uf::stl::string>( "" );
	EXPECT_TRUE( named );
	EXPECT_TRUE( ( spring["flags"].as<uint32_t>( 0 ) & ( pod::SpringBone::FLEXIBLE | pod::SpringBone::RIGID ) ) != 0 );
	EXPECT_GT( spring["length"].as<float>( 0.0f ), 0.0f );
	pod::Vector3f left = uf::vector::decode( spring["axes"]["left"], pod::Vector3f{} ), up = uf::vector::decode( spring["axes"]["up"], pod::Vector3f{} ), forward = uf::vector::decode( spring["axes"]["forward"], pod::Vector3f{} );
	EXPECT_NEAR( uf::vector::dot( left, up ), 0.0f, 1.0e-5f ); EXPECT_NEAR( uf::vector::dot( up, forward ), 0.0f, 1.0e-5f ); EXPECT_NEAR( uf::vector::dot( left, forward ), 0.0f, 1.0e-5f );
	EXPECT_LT( uf::vector::dot( uf::vector::cross( up, forward ), left ), 0.0f );
})

// a walk goes forward, the foot that is down goes back along the body, the one that is up goes forward
TEST(Mdl_TheWalkAnimationMovesTheFootThatIsDownBackwardsAlongTheBody, {
	if ( !available() ) return;
	Model model( "walk_all" );
	auto& root = model.root;
	root.getComponent<uf::graph::DrawDefaults>().skinned = true;
	model.animator().rig.stale = true;
	uf::graph::animate( root, "walk_all" );
	auto where = [&]( const char* name ) {
		return model.where( name );
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	uf::stl::vector<pod::Vector3f> foot; uf::stl::vector<float> pelvis;
	for ( int frame = 0; frame < 120; ++frame ) {
		uf::graph::updateAnimation( root, 1.0f / 60.0f );
		if ( frame < 20 ) continue;
		foot.emplace_back( where( "ValveBiped.Bip01_R_Foot" ) ); pelvis.emplace_back( where( "ValveBiped.Bip01_Pelvis" ).z );
	}
	float lowest = 1.0e9f, highest = -1.0e9f;
	for ( auto& f : foot ) { lowest = std::min( lowest, f.y ); highest = std::max( highest, f.y ); }
	double down = 0.0, up = 0.0; size_t downFrames = 0, upFrames = 0;
	for ( size_t i = 1; i < foot.size(); ++i ) {
		const double along = ( foot[i].z - pelvis[i] ) - ( foot[i - 1].z - pelvis[i - 1] );
		if ( foot[i].y < lowest + 0.15f * ( highest - lowest ) ) { down += along; ++downFrames; }
		else if ( foot[i].y > lowest + 0.6f * ( highest - lowest ) ) { up += along; ++upFrames; }
	}
	EXPECT_TRUE( downFrames > 5 && upFrames > 5 );
	EXPECT_LT( down, 0.0 );
	EXPECT_GT( up, 0.0 );
})
// a Source entity's keys as the engine's classes: units, flags and Source's defaults made the engine's, at import (`test SourceClass`)
#include <uf/ext/valve/classes.h>
#include <uf/engine/io/io.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/utils/math/quaternion.h>
namespace {
	// keys as a lump has them, from JSON (numbers as written; `connections` its outputs, `skyboxed` in the 3D sky)
	ext::valve::Entity keysOf( const char* text ) {
		ext::valve::Entity e;
		ext::json::Value json;
		ext::json::decode( json, uf::stl::string( text ) );
		ext::json::forEach( json, [&]( const uf::stl::string& key, const ext::json::Value& value ) {
			if ( key == "connections" ) e.outputs = uf::io::linksOf( value );
			else if ( key == "skyboxed" ) e.skyboxed = value.as<bool>( false );
			else if ( value.is_string() ) e.keys[key] = value.get<uf::stl::string>();
			else if ( value.is_number_integer() ) e.keys[key] = FMT_FORMAT( "{}", value.get<int64_t>() );
			else if ( value.is_number() ) e.keys[key] = FMT_FORMAT( "{}", value.get<double>() );
			else if ( value.is_boolean() ) e.keys[key] = value.get<bool>() ? "1" : "0";
		} );
		return e;
	}
	// what its import said of it as JSON, by property name; its ID, behaviors, imports (their files) and assets
	ext::json::Value viewOf( const uf::description::Description& d ) {
		ext::json::Value view = ext::json::object();
		for ( const auto& value : uf::description::valuesOf( d.values ) ) {
			const auto paths = uf::description::paths( value.hash );
			if ( paths.empty() ) continue;
			const auto& property = *paths.front()->property;
			ext::json::Value* at = &view;
			for ( const auto& part : property.path ) at = &(*at)[part];
			*at = uf::description::json( d.values, property.name );
		}
		if ( d.id.valid() ) view["id"] = d.id.text();
		for ( const auto* behavior : d.behaviors ) if ( uf::instantiator::behaviors ) for ( const auto& [ name, b ] : *uf::instantiator::behaviors ) if ( &b == behavior ) view["behaviors"].emplace_back( name );
		for ( const auto* prefab : d.prefabs ) view["imports"].emplace_back( prefab->source );
		for ( const auto& asset : d.assets ) view["assets"].emplace_back( asset.uri );
		return view;
	}
	// a Source entity as its importer reads it: a node of a graph of its own, its keys
	struct Entity {
		uf::graph::ImportContext graph;
		ext::valve::Entity keys;
		ext::json::Value view; // (made again only when it changed: what was read of it stays)
		Entity( const ext::valve::Entity& said ) : keys( said ) { uf::graph::ownModel( graph ).nodes.emplace_back(); }
		const pod::Node& node() { return graph.model->nodes.front(); }
		ext::json::Value& said() { auto fresh = ::viewOf( uf::graph::builderOf( graph, node() ).description() ); if ( view != fresh ) view = fresh; return view; }
	};
	Entity entity( const char* keys ) { return Entity( ::keysOf( keys ) ); } // (made where it is returned: an import is not copied)
	bool describeClass( Entity& e, const pod::AABB* bounds = NULL, bool touched = false ) { return ext::valve::describeClass( e.graph, e.node(), e.keys, bounds, touched ); }
	bool lists( const ext::json::Value& said, const char* behavior ) {
		if ( !said.contains( "behaviors" ) ) return false;
		const auto& list = said["behaviors"];
		for ( size_t i = 0; i < list.size(); ++i ) if ( list[i].as<uf::stl::string>( "" ) == behavior ) return true;
		return false;
	}
	pod::Vector3f vec( const ext::json::Value& v ) { return uf::vector::decode( v, pod::Vector3f{} ); }
	pod::Vector2f vec2( const ext::json::Value& v ) { return uf::vector::decode( v, pod::Vector2f{} ); }
	// a brush model's bounds of a size, about its origin (Source's units and axes)
	pod::AABB box( float x, float y, float z ) { return { { -x * 0.5f, -y * 0.5f, -z * 0.5f }, { x * 0.5f, y * 0.5f, z * 0.5f } }; }
}
TEST(SourceClass_ADoorSlidesItsSizeLessItsLipAtItsSpeedInMetres, {
	auto node = entity( R"({ "classname": "func_door", "movedir": "0 90 0", "speed": 200, "lip": 4, "wait": 3, "spawnflags": 2304, "dmg": 10, "noise1": "doors/door1_move.wav", "locked_sound": "DoorSound.Locked" })" );
	const pod::AABB size = ::box( 8, 66, 100 ); // (Source's x, y, z: 64 along its way, less 2 as Source's travel is)
	EXPECT_TRUE( ::describeClass( node, &size ) );
	const auto& mover = node.said()["mover"];
	EXPECT_TRUE( lists( node.said(), "MoverBehavior" ) && lists( node.said(), "AudioEmitterBehavior" ) );
	EXPECT_EQ( mover["mode"].as<uf::stl::string>( "" ), uf::stl::string( "slide" ) );
	const auto way = vec( mover["direction"] );
	EXPECT_NEAR( way.x, -1.0f, 1.0e-5f ); EXPECT_NEAR( way.y, 0.0f, 1.0e-5f ); EXPECT_NEAR( way.z, 0.0f, 1.0e-5f ); // (Source's +y)
	EXPECT_NEAR( mover["distance"].as<float>( 0.0f ), 60.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( mover["lip"].as<float>( 0.0f ), 4.0f * 0.0254f, 1.0e-6f );
	EXPECT_NEAR( mover["speed"].as<float>( 0.0f ), 200.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( mover["wait"].as<float>( 0.0f ), 3.0f, 0.0f );
	EXPECT_TRUE( mover["use"].as<bool>( false ) ); // (256)
	EXPECT_TRUE( mover["locked"].as<bool>( false ) ); // (2048)
	EXPECT_NEAR( mover["blockDamage"].as<float>( 0.0f ), 10.0f, 0.0f );
	EXPECT_EQ( mover["sounds"]["opening"].as<uf::stl::string>( "" ), uf::stl::string( "valve://sound/doors/door1_move.wav" ) );
	EXPECT_EQ( mover["sounds"]["closing"].as<uf::stl::string>( "" ), uf::stl::string( "valve://sound/doors/door1_move.wav" ) );
	EXPECT_EQ( mover["sounds"]["locked"].as<uf::stl::string>( "" ), uf::stl::string( "script:DoorSound.Locked" ) );
	EXPECT_EQ( node.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	// its body is its brush model's box (it may have no faces to be made of), in the engine's axes
	const auto extent = vec( node.said()["physics"]["extent"] ), center = vec( node.said()["physics"]["center"] );
	EXPECT_NEAR( extent.x, 33.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.y, 50.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.z, 4.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( uf::vector::norm( center ), 0.0f, 1.0e-6f );
	// up by its angle, a toggle, put open where its map has it shut
	auto up = entity( R"({ "classname": "func_door", "angle": -1, "spawnflags": 33, "spawnpos": 0 })" );
	const pod::AABB tall = ::box( 10, 10, 50 );
	::describeClass( up, &tall );
	EXPECT_NEAR( vec( up.said()["mover"]["direction"] ).y, 1.0f, 1.0e-6f );
	EXPECT_NEAR( up.said()["mover"]["wait"].as<float>( 0.0f ), -1.0f, 0.0f );
	EXPECT_NEAR( up.said()["mover"]["position"].as<float>( 0.0f ), 1.0f, 0.0f );
	EXPECT_NEAR( uf::graph::localOf( up.graph, 0 ).position.y, 48.0f * 0.0254f, 1.0e-5f );
	EXPECT_FALSE( up.said()["mover"].contains( "sounds" ) ); // (none said: silent, as Source's)
})
TEST(SourceClass_ARotatingDoorTurnsAboutItsFlagsAxisTheWayItsHandednessSays, {
	auto node = entity( R"({ "classname": "func_door_rotating", "distance": 90, "speed": 60, "spawnflags": 64 })" );
	EXPECT_TRUE( ::describeClass( node ) );
	const auto& mover = node.said()["mover"];
	EXPECT_EQ( mover["mode"].as<uf::stl::string>( "" ), uf::stl::string( "rotate" ) );
	const auto axis = vec( mover["axis"] );
	EXPECT_NEAR( axis.z, 1.0f, 1.0e-6f ); // (Source's x, roll)
	EXPECT_NEAR( mover["angle"].as<float>( 0.0f ), -90.0f, 0.0f );
	EXPECT_NEAR( mover["turnSpeed"].as<float>( 0.0f ), 60.0f, 0.0f );
	EXPECT_EQ( mover["swing"].as<uf::stl::string>( "" ), uf::stl::string( "away" ) );
	auto oneWay = entity( R"({ "classname": "func_door_rotating", "distance": 90, "spawnflags": 18 })" );
	::describeClass( oneWay );
	EXPECT_NEAR( oneWay.said()["mover"]["angle"].as<float>( 0.0f ), 90.0f, 0.0f ); // (2: the other way)
	EXPECT_EQ( oneWay.said()["mover"]["swing"].as<uf::stl::string>( "" ), uf::stl::string( "fixed" ) ); // (16)
	EXPECT_NEAR( vec( oneWay.said()["mover"]["axis"] ).y, 1.0f, 1.0e-6f ); // (Source's z)
	auto prop = entity( R"({ "classname": "prop_door_rotating", "distance": 80, "opendir": 1, "returndelay": 3, "spawnflags": 32768 })" );
	EXPECT_TRUE( ::describeClass( prop ) );
	EXPECT_NEAR( prop.said()["mover"]["angle"].as<float>( 0.0f ), -80.0f, 0.0f );
	EXPECT_EQ( prop.said()["mover"]["swing"].as<uf::stl::string>( "" ), uf::stl::string( "fixed" ) );
	EXPECT_NEAR( prop.said()["mover"]["wait"].as<float>( 0.0f ), 3.0f, 0.0f );
	EXPECT_FALSE( prop.said()["mover"]["use"].as<bool>( true ) ); // (32768: no use)
	EXPECT_FALSE( prop.said()["holdable"].as<bool>( true ) );
	EXPECT_FALSE( prop.said().contains( "physics" ) ); // (a prop's: its model's)
})
TEST(SourceClass_AMoveLinearGoesItsDistanceFromItsStartPosition, {
	auto node = entity( R"({ "classname": "func_movelinear", "movedir": "-90 0 0", "movedistance": 100, "speed": 50, "startposition": 0.5, "StartSound": "plats/elevator_move_loop1.wav" })" );
	EXPECT_TRUE( ::describeClass( node ) );
	const auto& mover = node.said()["mover"];
	EXPECT_NEAR( vec( mover["direction"] ).y, 1.0f, 1.0e-6f ); // (pitched up)
	EXPECT_NEAR( mover["distance"].as<float>( 0.0f ), 2.54f, 1.0e-5f );
	EXPECT_NEAR( mover["speed"].as<float>( 0.0f ), 1.27f, 1.0e-5f );
	EXPECT_NEAR( mover["position"].as<float>( 0.0f ), 0.5f, 0.0f );
	EXPECT_FALSE( mover["use"].as<bool>( true ) );
	EXPECT_EQ( mover["sounds"]["closing"].as<uf::stl::string>( "" ), uf::stl::string( "valve://sound/plats/elevator_move_loop1.wav" ) );
})
TEST(SourceClass_AButtonIsUsedOnlyWithItsFlagAndMovesUnlessItSaysNot, {
	auto node = entity( R"({ "classname": "func_button", "movedir": "0 0 0", "spawnflags": 1056, "sounds": 3, "wait": 0 })" );
	const pod::AABB size = ::box( 12, 20, 20 );
	EXPECT_TRUE( ::describeClass( node, &size ) );
	const auto& button = node.said()["button"];
	EXPECT_TRUE( lists( node.said(), "ButtonBehavior" ) && lists( node.said(), "MoverBehavior" ) );
	EXPECT_EQ( button["mode"].as<uf::stl::string>( "" ), uf::stl::string( "toggle" ) ); // (32)
	EXPECT_TRUE( button["use"].as<bool>( false ) ); // (1024)
	EXPECT_NEAR( button["wait"].as<float>( 0.0f ), 1.0f, 0.0f ); // (0 is 1)
	EXPECT_EQ( button["sounds"]["press"].as<uf::stl::string>( "" ), uf::stl::string( "script:Buttons.snd3" ) );
	const auto& mover = node.said()["mover"];
	EXPECT_NEAR( mover["speed"].as<float>( 0.0f ), 40.0f * 0.0254f, 1.0e-5f ); // (Source's 40)
	EXPECT_NEAR( mover["distance"].as<float>( 0.0f ), 6.0f * 0.0254f, 1.0e-5f ); // (12 along Source's x, less 2, less its lip of 4: Source's)
	auto still = entity( R"({ "classname": "func_button", "spawnflags": 1 })" );
	::describeClass( still, &size );
	auto shallow = entity( R"({ "classname": "func_button", "movedir": "0 0 0" })" );
	const pod::AABB thin = ::box( 6, 20, 20 );
	::describeClass( shallow, &thin );
	EXPECT_FALSE( lists( shallow.said(), "MoverBehavior" ) ); // (6 less 2 less 4: under a unit, it does not move)
	EXPECT_FALSE( lists( still.said(), "MoverBehavior" ) ); // (Don't move)
	EXPECT_FALSE( still.said()["button"]["use"].as<bool>( true ) ); // (no 1024: no use)
	auto deep = entity( R"({ "classname": "func_button", "movedir": "0 0 0", "lip": 2 })" );
	const pod::AABB long_ = ::box( 12, 20, 20 );
	::describeClass( deep, &long_ );
	EXPECT_NEAR( deep.said()["mover"]["distance"].as<float>( 0.0f ), 8.0f * 0.0254f, 1.0e-5f ); // (12 less 2 less 2, along Source's x)
	EXPECT_NEAR( deep.said()["mover"]["wait"].as<float>( 0.0f ), -1.0f, 0.0f ); // (its button brings it back)
})
TEST(SourceClass_ARotatingBrushAndABrushThatIsTurnedOff, {
	auto fan = entity( R"({ "classname": "func_rotating", "maxspeed": 200, "fanfriction": 20, "spawnflags": 27, "message": "ambient/machines/fan.wav" })" );
	EXPECT_TRUE( ::describeClass( fan ) );
	const auto& rotator = fan.said()["rotator"];
	EXPECT_TRUE( rotator["on"].as<bool>( false ) && rotator["reverse"].as<bool>( false ) );
	EXPECT_NEAR( vec( rotator["axis"] ).x, -1.0f, 1.0e-6f ); // (8: Source's y)
	EXPECT_NEAR( rotator["spinUp"].as<float>( 0.0f ), 2.5f, 1.0e-5f ); // (16: it speeds up, a fifth a tenth of a second at a friction of a fifth)
	EXPECT_NEAR( rotator["speed"].as<float>( 0.0f ), 200.0f, 0.0f );
	EXPECT_TRUE( lists( fan.said(), "RotatorBehavior" ) && lists( fan.said(), "AudioEmitterBehavior" ) );
	auto brush = entity( R"({ "classname": "func_brush", "StartDisabled": 1, "Solidity": 2 })" );
	EXPECT_TRUE( ::describeClass( brush ) );
	EXPECT_FALSE( brush.said()["brush"]["enabled"].as<bool>( true ) );
	EXPECT_EQ( brush.said()["brush"]["solidity"].as<uf::stl::string>( "" ), uf::stl::string( "always" ) );
	EXPECT_EQ( brush.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "mesh" ) ); // (no bounds said: its mesh)
	// one of no faces (nodraw: no mesh) is a box of its brush model, one with faces its mesh
	auto clip = entity( R"({ "classname": "func_brush" })" );
	const pod::AABB bounds = { { 0, 0, 0 }, { 66, 10, 34 } };
	EXPECT_TRUE( ::describeClass( clip, &bounds ) );
	EXPECT_EQ( clip.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	EXPECT_NEAR( vec( clip.said()["physics"]["center"] ).z, 33.0f * 0.0254f, 1.0e-5f ); // (Source's x)
	EXPECT_NEAR( vec( clip.said()["physics"]["extent"] ).y, 17.0f * 0.0254f, 1.0e-5f ); // (Source's z)
	auto drawn = entity( R"({ "classname": "func_brush" })" );
	uf::graph::ownModel( drawn.graph ).nodes.front().mesh = 0;
	::describeClass( drawn, &bounds );
	EXPECT_EQ( drawn.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "mesh" ) );
	auto wall = entity( R"({ "classname": "func_wall_toggle", "spawnflags": 1 })" );
	EXPECT_TRUE( ::describeClass( wall ) );
	EXPECT_FALSE( wall.said()["brush"]["enabled"].as<bool>( true ) );
	auto light = entity( R"({ "classname": "light" })" );
	EXPECT_FALSE( ::describeClass( light ) );
	EXPECT_FALSE( light.said().contains( "behaviors" ) );
})
// logic: a relay's flags, a timer's random bounds and oscillation, a counter's start (a whole number, as Source reads it), a case's values, a start's removal
TEST(SourceClass_LogicEntitiesAreRelaysTimersCountersCasesAndAStart, {
	auto relay = entity( R"({ "classname": "logic_relay", "spawnflags": 3, "StartDisabled": 1 })" );
	EXPECT_TRUE( ::describeClass( relay ) );
	EXPECT_TRUE( lists( relay.said(), "RelayBehavior" ) );
	EXPECT_TRUE( relay.said()["relay"]["once"].as<bool>( false ) ); // (1)
	EXPECT_EQ( relay.said()["relay"]["refire"].as<uf::stl::string>( "" ), uf::stl::string( "fast" ) ); // (2)
	EXPECT_FALSE( relay.said()["relay"]["enabled"].as<bool>( true ) );
	auto waits = entity( R"({ "classname": "logic_relay" })" );
	::describeClass( waits );
	EXPECT_EQ( waits.said()["relay"]["refire"].as<uf::stl::string>( "" ), uf::stl::string( "wait" ) );
	EXPECT_TRUE( waits.said()["relay"]["enabled"].as<bool>( false ) );
	auto timer = entity( R"({ "classname": "logic_timer", "UseRandomTime": 1, "LowerRandomBound": 5, "UpperRandomBound": "30", "spawnflags": 1, "RefireTime": 0 })" );
	EXPECT_TRUE( ::describeClass( timer ) );
	EXPECT_TRUE( lists( timer.said(), "TimerBehavior" ) );
	EXPECT_NEAR( vec2( timer.said()["timer"]["random"] ).x, 5.0f, 0.0f );
	EXPECT_NEAR( vec2( timer.said()["timer"]["random"] ).y, 30.0f, 0.0f );
	EXPECT_TRUE( timer.said()["timer"]["oscillate"].as<bool>( false ) );
	EXPECT_NEAR( timer.said()["timer"]["interval"].as<float>( 0.0f ), 0.01f, 1.0e-6f ); // (Source's least)
	auto plain = entity( R"({ "classname": "logic_timer", "RefireTime": "2.5", "StartDisabled": 1 })" );
	::describeClass( plain );
	EXPECT_NEAR( plain.said()["timer"]["interval"].as<float>( 0.0f ), 2.5f, 0.0f );
	EXPECT_FALSE( plain.said()["timer"].contains( "random" ) );
	EXPECT_FALSE( plain.said()["timer"]["enabled"].as<bool>( true ) );
	auto counter = entity( R"({ "classname": "math_counter", "startvalue": "2.7", "min": 0, "max": "5" })" );
	EXPECT_TRUE( ::describeClass( counter ) );
	EXPECT_TRUE( lists( counter.said(), "CounterBehavior" ) );
	EXPECT_NEAR( counter.said()["counter"]["value"].as<float>( 0.0f ), 2.0f, 0.0f ); // (atoi's)
	EXPECT_NEAR( counter.said()["counter"]["max"].as<float>( 0.0f ), 5.0f, 0.0f );
	auto cases = entity( R"({ "classname": "logic_case", "Case01": "red", "Case03": 3 })" );
	EXPECT_TRUE( ::describeClass( cases ) );
	EXPECT_TRUE( lists( cases.said(), "CaseBehavior" ) );
	const auto& said = cases.said()["case"]["cases"];
	EXPECT_EQ( said.size(), (size_t) 3 );
	EXPECT_EQ( said[0].as<uf::stl::string>( "" ), uf::stl::string( "red" ) );
	EXPECT_EQ( said[1].as<uf::stl::string>( "x" ), uf::stl::string( "" ) ); // (none)
	EXPECT_EQ( said[2].as<uf::stl::string>( "" ), uf::stl::string( "3" ) );
	auto start = entity( R"({ "classname": "logic_auto", "spawnflags": 1, "globalstate": "gordon_precriminal" })" );
	EXPECT_TRUE( ::describeClass( start ) );
	EXPECT_TRUE( lists( start.said(), "AutoBehavior" ) );
	EXPECT_TRUE( start.said()["auto"]["remove"].as<bool>( false ) );
	EXPECT_EQ( start.said()["auto"]["globalState"].as<uf::stl::string>( "" ), uf::stl::string( "gordon_precriminal" ) );
	auto none = entity( R"({ "classname": "logic_counter" })" ); // (not Source's)
	EXPECT_FALSE( ::describeClass( none ) );
})
// triggers: a Trigger of their flags (who), wait, once, filter; their body a box of their brush model whether it has faces or not; their effects' keys;
// filters; a brush of the trigger material that is no other class
TEST(SourceClass_TriggersAreTriggersOfTheirFlagsAndBodiesOfTheirBrushes, {
	const pod::AABB bounds = { { -34, -18, 0 }, { 34, 18, 130 } };
	auto once = entity( R"({ "classname": "trigger_once", "spawnflags": 1, "StartDisabled": 0, "filtername": "barney_filter", "model": "*3" })" );
	EXPECT_TRUE( ::describeClass( once, &bounds ) );
	EXPECT_TRUE( lists( once.said(), "TriggerBehavior" ) );
	const auto& trigger = once.said()["trigger"];
	EXPECT_EQ( trigger["who"].as<int>( 0 ), 1 );
	EXPECT_TRUE( trigger["once"].as<bool>( false ) );
	EXPECT_TRUE( trigger["enabled"].as<bool>( false ) );
	EXPECT_EQ( trigger["filter"].as<uf::stl::string>( "" ), uf::stl::string( "barney_filter" ) );
	const auto& physics = once.said()["physics"];
	EXPECT_EQ( physics["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	EXPECT_EQ( physics["category"].as<uf::stl::string>( "" ), uf::stl::string( "trigger" ) );
	EXPECT_NEAR( physics["mass"].as<float>( -1.0f ), 0.0f, 0.0f );
	const auto extent = vec( physics["extent"] ), center = vec( physics["center"] );
	EXPECT_NEAR( extent.x, 18.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.y, 65.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.z, 34.0f * 0.0254f, 1.0e-5f ); // (Source's y, z, x)
	EXPECT_NEAR( center.y, 65.0f * 0.0254f, 1.0e-5f );
	// a trigger brush with no faces (none drawn: no mesh) and one with them: both boxes of their brush model
	auto faceless = entity( R"({ "classname": "trigger_multiple", "spawnflags": 2, "wait": 0 })" );
	uf::graph::ownModel( faceless.graph ).nodes.front().mesh = -1;
	EXPECT_TRUE( ::describeClass( faceless, &bounds ) );
	EXPECT_EQ( faceless.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	EXPECT_NEAR( vec( faceless.said()["physics"]["extent"] ).y, 65.0f * 0.0254f, 1.0e-5f );
	EXPECT_EQ( faceless.said()["trigger"]["who"].as<int>( 0 ), 2 ); // (npcs)
	EXPECT_NEAR( faceless.said()["trigger"]["wait"].as<float>( 0.0f ), 0.2f, 1.0e-6f ); // (0 is Source's 0.2)
	EXPECT_FALSE( faceless.said()["trigger"].contains( "once" ) );
	auto drawn = entity( R"({ "classname": "trigger_multiple", "spawnflags": 12, "wait": 20, "StartDisabled": 1 })" );
	uf::graph::ownModel( drawn.graph ).nodes.front().mesh = 0;
	::describeClass( drawn, &bounds );
	EXPECT_EQ( drawn.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	EXPECT_EQ( drawn.said()["trigger"]["who"].as<int>( 0 ), 8 ); // (pushables and physics: what has a body with mass)
	EXPECT_NEAR( drawn.said()["trigger"]["wait"].as<float>( 0.0f ), 20.0f, 0.0f );
	EXPECT_FALSE( drawn.said()["trigger"]["enabled"].as<bool>( true ) );
	auto old = entity( R"({ "classname": "trigger_once", "spawnflags": 1 })" ); // (an older export's: no bounds, a box of its mesh)
	::describeClass( old );
	EXPECT_EQ( old.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	EXPECT_FALSE( old.said()["physics"].contains( "extent" ) );
	// the effects
	auto hurt = entity( R"({ "classname": "trigger_hurt", "spawnflags": 1, "damage": 25, "damagetype": 32, "damagecap": 100 })" );
	EXPECT_TRUE( ::describeClass( hurt, &bounds ) );
	EXPECT_TRUE( lists( hurt.said(), "TriggerBehavior" ) && lists( hurt.said(), "HurtBehavior" ) );
	EXPECT_NEAR( hurt.said()["hurt"]["damage"].as<float>( 0.0f ), 25.0f, 0.0f );
	EXPECT_EQ( hurt.said()["hurt"]["kind"].as<int>( 0 ), 32 );
	EXPECT_NEAR( hurt.said()["hurt"]["cap"].as<float>( 0.0f ), 100.0f, 0.0f );
	auto push = entity( R"({ "classname": "trigger_push", "spawnflags": 1, "pushdir": "-90 0 0", "speed": 200 })" );
	EXPECT_TRUE( ::describeClass( push, &bounds ) );
	EXPECT_TRUE( lists( push.said(), "PushBehavior" ) );
	EXPECT_NEAR( vec( push.said()["push"]["direction"] ).y, 1.0f, 1.0e-5f ); // (up)
	EXPECT_NEAR( push.said()["push"]["speed"].as<float>( 0.0f ), 200.0f * 0.0254f, 1.0e-5f );
	auto pushed = entity( R"({ "classname": "trigger_push", "spawnflags": 1, "pushdir": "0 90 0", "speed": 0 })" );
	::describeClass( pushed, &bounds );
	EXPECT_NEAR( vec( pushed.said()["push"]["direction"] ).x, -1.0f, 1.0e-5f ); // (Source's +y)
	EXPECT_NEAR( pushed.said()["push"]["speed"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f ); // (0 is Source's 100)
	auto teleport = entity( R"({ "classname": "trigger_teleport", "spawnflags": 33, "target": "dest", "landmark": "mark" })" );
	EXPECT_TRUE( ::describeClass( teleport, &bounds ) );
	EXPECT_TRUE( lists( teleport.said(), "TeleportBehavior" ) );
	EXPECT_EQ( teleport.said()["teleport"]["destination"].as<uf::stl::string>( "" ), uf::stl::string( "dest" ) );
	EXPECT_EQ( teleport.said()["teleport"]["landmark"].as<uf::stl::string>( "" ), uf::stl::string( "mark" ) );
	EXPECT_FALSE( teleport.said()["teleport"]["orient"].as<bool>( true ) ); // (32)
	auto gravity = entity( R"({ "classname": "trigger_gravity", "gravity": 0.5 })" );
	EXPECT_TRUE( ::describeClass( gravity, &bounds ) );
	EXPECT_EQ( gravity.said()["trigger"]["who"].as<int>( 0 ), 1 ); // (the player's, whatever its flags)
	EXPECT_NEAR( gravity.said()["gravity"]["scale"].as<float>( 0.0f ), 0.5f, 0.0f );
	EXPECT_TRUE( gravity.said()["gravity"]["keep"].as<bool>( false ) );
	auto remove = entity( R"({ "classname": "trigger_remove", "spawnflags": 8 })" );
	EXPECT_TRUE( ::describeClass( remove, &bounds ) );
	EXPECT_TRUE( lists( remove.said(), "RemoveBehavior" ) );
	EXPECT_FALSE( remove.said()["remove"]["dynamic"].as<bool>( true ) );
	auto autosave = entity( R"({ "classname": "trigger_autosave" })" );
	EXPECT_TRUE( ::describeClass( autosave, &bounds ) );
	EXPECT_EQ( autosave.said()["trigger"]["who"].as<int>( 0 ), 1 ); // (no flags: the player's, as its own touch takes)
	// filters (Negated: a number, the words Hammer writes are none)
	auto name = entity( R"({ "classname": "filter_activator_name", "filtername": "barney", "Negated": "Allow entities that match criteria" })" );
	EXPECT_TRUE( ::describeClass( name ) );
	EXPECT_TRUE( lists( name.said(), "FilterBehavior" ) );
	EXPECT_EQ( name.said()["filter"]["names"][0].as<uf::stl::string>( "" ), uf::stl::string( "barney" ) );
	EXPECT_FALSE( name.said()["filter"]["negate"].as<bool>( true ) );
	EXPECT_FALSE( name.said().contains( "physics" ) );
	auto kind = entity( R"({ "classname": "filter_activator_class", "filterclass": "npc_zombie", "Negated": 1 })" );
	::describeClass( kind );
	EXPECT_EQ( kind.said()["filter"]["classes"][0].as<uf::stl::string>( "" ), uf::stl::string( "npc_zombie" ) );
	EXPECT_TRUE( kind.said()["filter"]["negate"].as<bool>( false ) );
	auto multi = entity( R"({ "classname": "filter_multi", "Filter01": "a", "Filter03": "c", "FilterType": 1 })" );
	::describeClass( multi );
	EXPECT_EQ( multi.said()["filter"]["members"].size(), (size_t) 2 );
	EXPECT_EQ( multi.said()["filter"]["members"][1].as<uf::stl::string>( "" ), uf::stl::string( "c" ) );
	EXPECT_TRUE( multi.said()["filter"]["any"].as<bool>( false ) );
	// a brush of the trigger material: a Trigger where it is no other class
	auto zone = entity( R"({ "classname": "func_buyzone", "TeamNum": 3 })" );
	EXPECT_FALSE( ::describeClass( zone, &bounds ) );
	EXPECT_TRUE( ::describeClass( zone, &bounds, true ) );
	EXPECT_TRUE( lists( zone.said(), "TriggerBehavior" ) );
	EXPECT_EQ( zone.said()["trigger"]["who"].as<int>( 0 ), 1 );
	EXPECT_EQ( zone.said()["physics"]["category"].as<uf::stl::string>( "" ), uf::stl::string( "trigger" ) );
	auto button = entity( R"({ "classname": "func_button", "spawnflags": 1025 })" );
	EXPECT_TRUE( ::describeClass( button, &bounds, true ) );
	EXPECT_TRUE( lists( button.said(), "ButtonBehavior" ) && !lists( button.said(), "TriggerBehavior" ) ); // (a button)
})

// a train on its track (its speed the one it starts at, startspeed its most), one along its corners (its box's centre on them, going by itself with no
// name), and the nodes of their paths: their next and alternate as links, their speeds, flags and waits (`test SourceClass`)
TEST(SourceClass_TrainsFollowPathsOfNodes, {
	auto train = entity( R"({ "classname": "func_tracktrain", "target": "churchtram_path_bottom", "speed": 0, "startspeed": 40, "height": 16, "wheels": 50, "orientationtype": 1, "spawnflags": 3, "bank": 5, "MoveSound": "d1_town.TramRidingLoop", "StopSound": "d1_town.TramStop" })" );
	const pod::AABB bounds = ::box( 100, 60, 80 );
	EXPECT_TRUE( ::describeClass( train, &bounds ) );
	EXPECT_TRUE( lists( train.said(), "PathFollowerBehavior" ) && lists( train.said(), "AudioEmitterBehavior" ) );
	const auto& follower = train.said()["follower"];
	EXPECT_EQ( follower["mode"].as<uf::stl::string>( "" ), uf::stl::string( "track" ) );
	EXPECT_EQ( follower["first"].as<uf::stl::string>( "" ), uf::stl::string( "churchtram_path_bottom" ) );
	EXPECT_NEAR( follower["speed"].as<float>( 1.0f ), 0.0f, 0.0f ); // (still until told)
	EXPECT_NEAR( follower["max"].as<float>( 0.0f ), 40.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( vec( follower["offset"] ).y, 16.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( follower["wheels"].as<float>( 0.0f ), 50.0f * 0.0254f, 1.0e-5f );
	EXPECT_EQ( follower["facing"].as<uf::stl::string>( "" ), uf::stl::string( "ahead" ) );
	EXPECT_FALSE( follower["pitch"].as<bool>( true ) ); // (1)
	EXPECT_FALSE( follower["driven"].as<bool>( true ) ); // (2: its tracks' speeds)
	EXPECT_FALSE( follower["fixed"].as<bool>( true ) );
	EXPECT_NEAR( follower["bank"].as<float>( 0.0f ), 5.0f, 0.0f );
	EXPECT_EQ( follower["sounds"]["move"].as<uf::stl::string>( "" ), uf::stl::string( "script:d1_town.TramRidingLoop" ) );
	EXPECT_EQ( follower["sounds"]["stop"].as<uf::stl::string>( "" ), uf::stl::string( "script:d1_town.TramStop" ) );
	EXPECT_EQ( train.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	EXPECT_NEAR( train.said()["physics"]["mass"].as<float>( -1.0f ), 0.0f, 0.0f );
	// its speed its most where it says none; facing blended, eased, or not after it is put on; never turned, not solid
	auto fast = entity( R"({ "classname": "func_tracktrain", "speed": -30, "orientationtype": 3, "velocitytype": 2, "spawnflags": 24 })" );
	::describeClass( fast );
	EXPECT_NEAR( fast.said()["follower"]["speed"].as<float>( 0.0f ), -30.0f * 0.0254f, 1.0e-5f ); // (back along its track)
	EXPECT_NEAR( fast.said()["follower"]["max"].as<float>( 0.0f ), 30.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( fast.said()["follower"]["wheels"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f );
	EXPECT_EQ( fast.said()["follower"]["facing"].as<uf::stl::string>( "" ), uf::stl::string( "eased" ) );
	EXPECT_EQ( fast.said()["follower"]["blend"].as<uf::stl::string>( "" ), uf::stl::string( "eased" ) );
	EXPECT_TRUE( fast.said()["follower"]["fixed"].as<bool>( false ) );
	EXPECT_EQ( fast.said()["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "none" ) );
	auto none = entity( R"({ "classname": "func_tracktrain", "orientationtype": 0 })" );
	::describeClass( none );
	EXPECT_EQ( none.said()["follower"]["facing"].as<uf::stl::string>( "" ), uf::stl::string( "none" ) );
	EXPECT_NEAR( none.said()["follower"]["max"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f );
	// along its corners: by itself without a name, its box's centre on them (Source's x, y, z: 10 30 20 off its origin)
	const pod::AABB off = { { 0, 20, 0 }, { 20, 40, 40 } };
	auto corners = entity( R"({ "classname": "func_train", "target": "c1", "speed": 50, "noise1": "plats/train_move.wav", "noise2": "plats/train_stop.wav" })" );
	::describeClass( corners, &off );
	const auto& along = corners.said()["follower"];
	EXPECT_EQ( along["mode"].as<uf::stl::string>( "" ), uf::stl::string( "corners" ) );
	EXPECT_NEAR( along["speed"].as<float>( 0.0f ), 50.0f * 0.0254f, 1.0e-5f ); // (no name: it goes)
	EXPECT_NEAR( along["max"].as<float>( 0.0f ), 50.0f * 0.0254f, 1.0e-5f );
	const auto centre = vec( along["offset"] );
	EXPECT_NEAR( centre.x, 30.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( centre.y, -20.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( centre.z, -10.0f * 0.0254f, 1.0e-5f ); // (less its centre, the engine's axes)
	EXPECT_EQ( along["sounds"]["move"].as<uf::stl::string>( "" ), uf::stl::string( "valve://sound/plats/train_move.wav" ) );
	auto named = entity( R"({ "classname": "func_train", "targetname": "lift", "target": "c1" })" );
	::describeClass( named );
	EXPECT_NEAR( named.said()["follower"]["speed"].as<float>( 1.0f ), 0.0f, 0.0f ); // (named: when it is told)
	EXPECT_NEAR( named.said()["follower"]["max"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f );
	// the nodes
	const auto link = [&]( Entity& node, const char* relation ) -> uf::stl::string {
		const auto& links = node.said()["io"]["links"];
		for ( size_t i = 0; i < links.size(); ++i ) if ( links[i]["relation"].as<uf::stl::string>( "" ) == relation ) return links[i]["target"].as<uf::stl::string>( "" );
		return "";
	};
	auto track = entity( R"({ "classname": "path_track", "target": "b", "altpath": "e", "speed": 200, "spawnflags": 32797, "orientationtype": 2, "angles": "0 90 0" })" );
	EXPECT_TRUE( ::describeClass( track ) );
	EXPECT_TRUE( lists( track.said(), "PathNodeBehavior" ) );
	EXPECT_EQ( link( track, "next" ), uf::stl::string( "b" ) );
	EXPECT_EQ( link( track, "alternate" ), uf::stl::string( "e" ) );
	const auto& node = track.said()["pathNode"];
	EXPECT_NEAR( node["speed"].as<float>( 0.0f ), 200.0f * 0.0254f, 1.0e-5f );
	EXPECT_TRUE( node["disabled"].as<bool>( false ) ); // (1)
	EXPECT_TRUE( node["reverseBranch"].as<bool>( false ) ); // (4)
	EXPECT_TRUE( node["stopControl"].as<bool>( false ) ); // (8)
	EXPECT_TRUE( node["teleport"].as<bool>( false ) ); // (16)
	EXPECT_TRUE( node["alternateTaken"].as<bool>( false ) ); // (0x8000)
	EXPECT_NEAR( vec( node["facing"] ).x, -1.0f, 1.0e-5f ); // (its own angles: Source's +y)
	auto corner = entity( R"({ "classname": "path_corner", "target": "c2", "wait": 3, "speed": 20, "spawnflags": 3 })" );
	::describeClass( corner );
	EXPECT_EQ( link( corner, "next" ), uf::stl::string( "c2" ) );
	EXPECT_EQ( link( corner, "alternate" ), uf::stl::string( "" ) );
	EXPECT_NEAR( corner.said()["pathNode"]["wait"].as<float>( 0.0f ), 3.0f, 0.0f );
	EXPECT_TRUE( corner.said()["pathNode"]["stop"].as<bool>( false ) ); // (1: waits until it is told)
	EXPECT_TRUE( corner.said()["pathNode"]["teleport"].as<bool>( false ) ); // (2)
	EXPECT_FALSE( corner.said()["pathNode"].contains( "disabled" ) );
	auto last = entity( R"({ "classname": "path_track", "targetname": "end" })" );
	::describeClass( last );
	EXPECT_TRUE( last.said()["io"]["links"].empty() );
	EXPECT_FALSE( last.said()["pathNode"].contains( "facing" ) );
})
// a sound script by its name (uf::sound `script:`): its waves, from the game's files (needs HL2's)
#include <uf/engine/sound/sound.h>
TEST(SourceClass_ASoundScriptIsItsWaves, {
	if ( !uf::vfs::exists( "valve://scripts/game_sounds_manifest.txt" ) ) return;
	uf::sound::Resolved found;
	EXPECT_TRUE( uf::sound::resolve( "script:Buttons.snd3", nullptr, found ) );
	EXPECT_GE( found.waves.size(), (size_t) 1 );
	if ( !found.waves.empty() ) EXPECT_TRUE( found.waves[0].starts_with( "valve://sound/" ) );
	EXPECT_FALSE( uf::sound::resolve( "script:No.Such.Sound", nullptr, found ) );
})
// a light that is switched or runs a pattern is a LightControl: dark at first by its flag (not a light_dynamic's), a style's letters, its style its layer
// from 32; one that is none of these is not (`test SourceClass`)
TEST(SourceClass_ASwitchedOrPatternedLightIsALightControl, {
	auto named = entity( R"({ "classname": "light", "targetname": "lamp", "style": 32, "spawnflags": 1, "defaultstyle": 9 })" );
	EXPECT_TRUE( ::describeClass( named ) );
	const auto& control = named.said()["lightControl"];
	EXPECT_TRUE( lists( named.said(), "LightControlBehavior" ) );
	EXPECT_FALSE( control["on"].as<bool>( true ) );
	EXPECT_EQ( control["layer"].as<int>( -1 ), 32 );
	EXPECT_EQ( control["pattern"].as<uf::stl::string>( "" ), uf::stl::string( "aaaaaaaazzzzzzzz" ) ); // (its default style's)
	auto styled = entity( R"({ "classname": "light_spot", "style": 10 })" );
	EXPECT_TRUE( ::describeClass( styled ) );
	EXPECT_EQ( styled.said()["lightControl"]["pattern"].as<uf::stl::string>( "" ), uf::stl::string( "mmamammmmammamamaaamammma" ) );
	EXPECT_FALSE( styled.said()["lightControl"].contains( "layer" ) ); // (the engine runs styles 1 to 12 in its lightmaps)
	auto patterned = entity( R"({ "classname": "light", "targetname": "x", "style": 33, "pattern": "MAZ" })" );
	::describeClass( patterned );
	EXPECT_EQ( patterned.said()["lightControl"]["pattern"].as<uf::stl::string>( "" ), uf::stl::string( "maz" ) );
	auto dynamic = entity( R"({ "classname": "light_dynamic", "targetname": "d", "spawnflags": 1 })" );
	::describeClass( dynamic );
	EXPECT_TRUE( dynamic.said()["lightControl"]["on"].as<bool>( false ) ); // (its flag 1: it lights no world)
	auto plain = entity( R"({ "classname": "light", "style": 0 })" );
	EXPECT_FALSE( ::describeClass( plain ) );
	EXPECT_FALSE( plain.said().contains( "lightControl" ) );
	auto sun = entity( R"({ "classname": "light_environment", "targetname": "sun" })" );
	EXPECT_FALSE( ::describeClass( sun ) ); // (a sun only where it is switched: style 32 and up)
})
// ambient_generic: its sound a file or a sound script, its volume a tenth of its health, its pitch a hundredth, radius in metres; flags: everywhere, silent,
// not looped (none at the start)
TEST(SourceClass_AnAmbientGenericIsAnAmbientSound, {
	auto loop = entity( R"({ "classname": "ambient_generic", "message": "d1_town.SmallFireLoop", "health": 5, "pitch": 150, "radius": 1000, "spawnflags": 1, "fadein": 2 })" );
	EXPECT_TRUE( ::describeClass( loop ) );
	const auto& ambient = loop.said()["ambientSound"];
	EXPECT_TRUE( lists( loop.said(), "AmbientSoundBehavior" ) && lists( loop.said(), "AudioEmitterBehavior" ) );
	EXPECT_EQ( ambient["sound"].as<uf::stl::string>( "" ), uf::stl::string( "script:d1_town.SmallFireLoop" ) );
	EXPECT_TRUE( ambient["on"].as<bool>( false ) );
	EXPECT_EQ( ambient["loop"].as<uf::stl::string>( "" ), uf::stl::string( "auto" ) );
	EXPECT_FALSE( ambient["spatial"].as<bool>( true ) );
	EXPECT_NEAR( ambient["volume"].as<float>( 0.0f ), 0.5f, 1.0e-6f );
	EXPECT_NEAR( ambient["pitch"].as<float>( 0.0f ), 1.5f, 1.0e-6f );
	EXPECT_NEAR( ambient["radius"].as<float>( 0.0f ), 25.4f, 1.0e-4f );
	EXPECT_NEAR( vec2( ambient["fade"] ).x, 2.0f, 0.0f );
	EXPECT_NEAR( ambient["volumeUnits"].as<float>( 0.0f ), 0.1f, 1.0e-6f );
	auto once = entity( R"({ "classname": "ambient_generic", "message": "ambient/office/coinslot1.wav", "spawnflags": 48 })" );
	::describeClass( once );
	EXPECT_EQ( once.said()["ambientSound"]["sound"].as<uf::stl::string>( "" ), uf::stl::string( "valve://sound/ambient/office/coinslot1.wav" ) );
	EXPECT_EQ( once.said()["ambientSound"]["loop"].as<uf::stl::string>( "" ), uf::stl::string( "no" ) );
	EXPECT_FALSE( once.said()["ambientSound"]["on"].as<bool>( true ) );
	auto looped = entity( R"({ "classname": "ambient_generic", "message": "ambient/tones/projector.wav", "spawnflags": 0 })" );
	::describeClass( looped );
	EXPECT_TRUE( looped.said()["ambientSound"]["on"].as<bool>( false ) );
	EXPECT_NEAR( looped.said()["ambientSound"]["volume"].as<float>( 0.0f ), 1.0f, 1.0e-6f ); // (no health said: 10)
})
// func_breakable: Health and a Breakable, its material's sound, its flags (1 only by Break, 0x200 the first impact, 0x400 no impacts), its body its brush's; a
// prop of the physics that says its health breaks too, one that does not is no Breakable
TEST(SourceClass_ABreakableIsHealthAndABreakable, {
	auto window = entity( R"({ "classname": "func_breakable", "health": 15, "material": 0, "physdamagescale": 0.5, "spawnflags": 512 })" );
	const pod::AABB size = ::box( 4, 64, 64 );
	EXPECT_TRUE( ::describeClass( window, &size ) );
	EXPECT_TRUE( lists( window.said(), "HealthBehavior" ) && lists( window.said(), "BreakableBehavior" ) && lists( window.said(), "AudioEmitterBehavior" ) );
	EXPECT_NEAR( window.said()["health"]["health"].as<float>( 0.0f ), 15.0f, 0.0f );
	EXPECT_TRUE( window.said()["breakable"]["impact"].as<bool>( false ) );
	EXPECT_TRUE( window.said()["breakable"]["immediate"].as<bool>( false ) );
	EXPECT_NEAR( window.said()["breakable"]["scale"].as<float>( 0.0f ), 0.5f, 0.0f );
	EXPECT_EQ( window.said()["breakable"]["sound"].as<uf::stl::string>( "" ), uf::stl::string( "script:Breakable.Glass" ) );
	EXPECT_EQ( window.said()["physics"]["category"].as<uf::stl::string>( "" ), uf::stl::string( "static" ) );
	auto board = entity( R"({ "classname": "func_breakable", "health": 1, "material": 1, "spawnflags": 1 })" );
	::describeClass( board );
	EXPECT_NEAR( board.said()["health"]["health"].as<float>( 1.0f ), 0.0f, 0.0f ); // (only its Break)
	EXPECT_FALSE( board.said()["breakable"]["impact"].as<bool>( true ) );
	EXPECT_EQ( board.said()["breakable"]["sound"].as<uf::stl::string>( "" ), uf::stl::string( "script:Breakable.Crate" ) );
	auto unbreakable = entity( R"({ "classname": "func_breakable", "material": 7 })" );
	::describeClass( unbreakable );
	EXPECT_FALSE( unbreakable.said()["breakable"].contains( "sound" ) ); // (unbreakable glass: none)
	auto crate = entity( R"({ "classname": "prop_physics", "model": "models/props_junk/wood_crate001a.mdl", "health": 10, "physdamagescale": 0.1 })" );
	EXPECT_TRUE( ::describeClass( crate ) );
	EXPECT_TRUE( lists( crate.said(), "BreakableBehavior" ) );
	EXPECT_NEAR( crate.said()["breakable"]["scale"].as<float>( 0.0f ), 0.1f, 1.0e-6f );
	EXPECT_FALSE( crate.said().contains( "physics" ) ); // (a prop's: its model's)
	auto prop = entity( R"({ "classname": "prop_physics", "model": "models/props_junk/x.mdl" })" );
	EXPECT_FALSE( ::describeClass( prop ) );
})
// what else a Source entity is, said at import: its name, outputs and hammerid as its I/O (beside the links its classes made), a prop's body by its model
// (moved only as a prop_physics, held when light, not in the sky), a dynamic prop that plays a sequence and a hostage as models of their own, a brush's
// body (a volume passed through, a ladder none), what is of the 3D sky, the sky's camera, a spot's cone and a sun's light and facing (`test SourceClass`)
TEST(SourceClass_WhatElseAnEntityIsIsSaidAtImport, {
	uf::graph::ImportContext graph;
	uf::stl::vector<ext::valve::Entity> keyed;
	uf::stl::unordered_map<int32_t, ext::json::Value> views;
	const auto add = [&]( const char* keys ) -> int32_t { auto& node = uf::graph::ownModel( graph ).nodes.emplace_back(); keyed.emplace_back( ::keysOf( keys ) ); uf::graph::builderOf( graph, node ).name( keyed.back().text( "classname" ) ); return (int32_t) graph.model->nodes.size() - 1; };
	const auto said = [&]( int32_t i ) -> ext::json::Value& { auto fresh = ::viewOf( uf::graph::builderOf( graph, graph.model->nodes[i] ).description() ); auto& view = views[i]; if ( view != fresh ) view = fresh; return view; };
	const auto describe = [&]( int32_t i ) { ext::valve::describeEntity( graph, i, keyed[i] ); };
	// its I/O
	const auto track = add( R"({ "classname": "path_track", "targetname": 7, "hammerid": 1234, "target": "next", "connections": [ { "output": "OnPass", "target": "relay", "input": "Trigger", "parameter": "", "delay": 0.5, "times": 1 } ] })" );
	ext::valve::describeClass( graph, graph.model->nodes[track], keyed[track] );
	describe( track );
	EXPECT_EQ( said( track )["io"]["name"].as<uf::stl::string>( "" ), uf::stl::string( "7" ) ); // (a number is a name too)
	EXPECT_EQ( said( track )["id"].as<uf::stl::string>( "" ), uf::stl::string( "1234" ) );
	const auto links = uf::io::linksOf( said( track )["io"]["links"] );
	EXPECT_EQ( links.size(), (size_t) 2 ); // (its classes' `next`, then its output)
	if ( links.size() == 2 ) { EXPECT_EQ( links[0].relation, uf::stl::string( "next" ) ); EXPECT_EQ( links[1].relation, uf::stl::string( "OnPass" ) ); EXPECT_NEAR( links[1].delay, 0.5f, 0.0f ); EXPECT_EQ( links[1].times, 1 ); }
	describe( track );
	EXPECT_EQ( uf::io::linksOf( said( track )["io"]["links"] ).size(), (size_t) 2 ); // (again: the same)
	// a prop's body: its model's mass, moved only as a prop_physics, held when light; static where its motion is off or in the sky
	uf::graph::ownModel( graph ).meshes = { "models/crate.mdl", "models/table.mdl" };
	const auto crate = add( R"({ "classname": "prop_physics", "model": "models/crate.mdl" })" ); uf::graph::ownModel( graph ).nodes[crate].mesh = 0;
	const auto table = add( R"({ "classname": "prop_physics_multiplayer", "model": "models/table.mdl", "massScale": 2 })" ); uf::graph::ownModel( graph ).nodes[table].mesh = 1;
	const auto still = add( R"({ "classname": "prop_physics", "model": "models/crate.mdl", "spawnflags": 8 })" ); uf::graph::ownModel( graph ).nodes[still].mesh = 0;
	const auto sky = add( R"({ "classname": "prop_physics", "model": "models/crate.mdl", "skyboxed": true })" ); uf::graph::ownModel( graph ).nodes[sky].mesh = 0;
	const auto stand = add( R"({ "classname": "prop_static", "model": "models/table.mdl" })" ); uf::graph::ownModel( graph ).nodes[stand].mesh = 1;
	for ( auto i : { crate, still, sky } ) { keyed[i].model.mass = 20.0f; keyed[i].model.read = true; } // (as their model was read)
	for ( auto i : { table, stand } ) { keyed[i].model.mass = 50.0f; keyed[i].model.read = true; }
	for ( auto i : { crate, table, still, sky, stand } ) describe( i );
	EXPECT_EQ( said( crate )["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "obb" ) );
	EXPECT_EQ( said( crate )["physics"]["category"].as<uf::stl::string>( "" ), uf::stl::string( "dynamic" ) );
	EXPECT_NEAR( said( crate )["physics"]["mass"].as<float>( 0.0f ), 20.0f, 0.0f );
	EXPECT_TRUE( said( crate )["holdable"].as<bool>( false ) );
	EXPECT_NEAR( said( table )["physics"]["mass"].as<float>( 0.0f ), 100.0f, 0.0f );
	EXPECT_FALSE( said( table )["holdable"].as<bool>( true ) ); // (heavier than one is held)
	EXPECT_EQ( said( still )["physics"]["category"].as<uf::stl::string>( "" ), uf::stl::string( "static" ) );
	EXPECT_FALSE( said( still )["holdable"].as<bool>( true ) );
	EXPECT_NEAR( said( sky )["physics"]["mass"].as<float>( 1.0f ), 0.0f, 0.0f );
	EXPECT_TRUE( said( sky )["sky"].as<bool>( false ) );
	EXPECT_EQ( said( stand )["physics"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "mesh" ) );
	EXPECT_FALSE( said( stand )["holdable"].as<bool>( true ) ); // (what does not move is not held)
	EXPECT_FALSE( said( sky )["holdable"].as<bool>( true ) );
	// models of their own: a dynamic prop's sequence (of its body and skin), a hostage (one of four by its place)
	const auto anim = add( R"({ "classname": "prop_dynamic", "model": "models/fan.mdl", "DefaultAnim": "spin", "body": 1, "skin": 2 })" );
	const auto hostage = add( R"({ "classname": "hostage_entity" })" );
	describe( anim ); describe( anim );
	describe( hostage );
	EXPECT_EQ( said( anim )["imports"].size(), (size_t) 1 );
	EXPECT_TRUE( said( anim )["imports"][0].as<uf::stl::string>( "" ).ends_with( "animated.json" ) );
	EXPECT_TRUE( uf::graph::builderOf( graph, anim ).description().graphed() );
	EXPECT_EQ( said( anim )["assets"][0].as<uf::stl::string>( "" ), uf::stl::string( "valve://models/fan.mdl" ) );
	EXPECT_EQ( said( anim )["graph"]["key"].as<uf::stl::string>( "" ), FMT_FORMAT( "prop_dynamic_{}", anim ) );
	EXPECT_EQ( said( anim )["graph"]["animations"]["animation"].as<uf::stl::string>( "" ), uf::stl::string( "spin" ) );
	EXPECT_EQ( said( anim )["graph"]["valve"]["body"].as<int>( 0 ), 1 );
	EXPECT_EQ( said( anim )["graph"]["valve"]["skin"].as<int>( 0 ), 2 );
	EXPECT_FALSE( said( anim ).contains( "physics" ) );
	EXPECT_TRUE( said( hostage )["imports"][0].as<uf::stl::string>( "" ).ends_with( "hostage.json" ) );
	EXPECT_EQ( said( hostage )["assets"][0].as<uf::stl::string>( "" ), FMT_FORMAT( "valve://models/characters/hostage_0{}.mdl", 1 + hostage % 4 ) );
	// brushes: solid, a volume passed through, a ladder none, a func_lod by its Solid
	const auto wall = add( R"({ "classname": "func_wall" })" ), zone = add( R"({ "classname": "func_buyzone" })" ), ladder = add( R"({ "classname": "func_ladder" })" ), lod = add( R"({ "classname": "func_lod", "Solid": 1 })" );
	for ( auto i : { wall, zone, ladder, lod } ) describe( i );
	EXPECT_EQ( said( wall )["physics"]["category"].as<uf::stl::string>( "" ), uf::stl::string( "static" ) );
	EXPECT_EQ( said( zone )["physics"]["category"].as<uf::stl::string>( "" ), uf::stl::string( "trigger" ) );
	EXPECT_FALSE( said( ladder ).contains( "physics" ) );
	EXPECT_EQ( said( lod )["physics"]["category"].as<uf::stl::string>( "" ), uf::stl::string( "trigger" ) );
	// the sky's camera
	const auto camera = add( R"({ "classname": "sky_camera", "scale": 32 })" );
	describe( camera );
	EXPECT_TRUE( lists( said( camera ), "SkyCameraBehavior" ) );
	EXPECT_NEAR( said( camera )["skyCamera"]["scale"].as<float>( 0.0f ), 32.0f, 0.0f );
	// a spot's cone, the first sun's light (the rest dark), each facing as its angles say (a pitch the angle turned over)
	const auto spot = add( R"({ "classname": "light_spot", "_cone": 60, "_inner_cone": 70, "_exponent": 2, "angles": "0 90 0", "pitch": -90 })" );
	const auto sun = add( R"({ "classname": "light_environment", "_light": "255 128 0 400", "SunSpreadAngle": 5, "angles": "0 0 0", "pitch": -45 })" );
	const auto second = add( R"({ "classname": "light_environment", "_light": "255 255 255 200" })" );
	for ( auto i : { spot, sun, second } ) describe( i );
	const auto lit = [&]( int32_t i, const char* name, auto& out ) { return uf::description::read( { &uf::graph::builderOf( graph, graph.model->nodes[i] ).description() }, name, out ); };
	int32_t type = 0;
	float outer = 0.0f, inner = 0.0f, exponent = 0.0f, power = -1.0f, spread = 0.0f;
	pod::Vector3f color = {};
	EXPECT_TRUE( lit( spot, "light.type", type ) && type == 2 );
	EXPECT_TRUE( lit( spot, "light.cone.outer", outer ) && lit( spot, "light.cone.inner", inner ) && lit( spot, "light.cone.exponent", exponent ) );
	EXPECT_NEAR( outer, 60.0f, 0.0f );
	EXPECT_NEAR( inner, 60.0f, 0.0f ); // (no wider than its outer)
	EXPECT_NEAR( exponent, 2.0f, 0.0f );
	const auto down = uf::quaternion::rotate( uf::graph::localOf( graph, spot ).orientation, pod::Vector3f{ 0, 0, 1 } );
	EXPECT_NEAR( down.y, -1.0f, 1.0e-4f ); // (its pitch of -90: down)
	EXPECT_TRUE( lit( sun, "light.type", type ) && type == 4 );
	EXPECT_TRUE( lit( sun, "light.power", power ) && lit( sun, "light.color", color ) && lit( sun, "light.spread", spread ) );
	EXPECT_NEAR( power, 400.0f / 255.0f, 1.0e-5f );
	EXPECT_NEAR( color.y, std::pow( 128.0f / 255.0f, 2.2f ), 1.0e-5f );
	EXPECT_NEAR( spread, 5.0f, 0.0f );
	EXPECT_TRUE( lit( second, "light.power", power ) );
	EXPECT_NEAR( power, 0.0f, 0.0f ); // (not the first: dark)
})
#endif
