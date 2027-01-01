// a game model as a graph (`test Mdl`); needs HL2 files from the config's VPKs, otherwise does nothing
#if LIMEN_USE_VALVE
#include <limen/ext/valve/mdl.h>
#include <limen/engine/property/property.h>
#include <limen/ext/valve/bsp.h>
#include <limen/ext/valve/common.h>
#include <limen/engine/animation/animator.h>
#include <limen/engine/animation/animated.h>
#include <limen/engine/record/record.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/ext/valve/vtf.h>
#include <limen/ext/valve/addon.h>
#include <limen/ext/valve/import.h>
#include <limen/engine/graph/importer.h>
#include <limen/ext/valve/nav.h>
#include <limen/ext/valve/scheme.h>
#include <limen/ext/valve/sentences.h>
#include <limen/utils/audio/audio.h>
#include <limen/engine/nav/nav.h>
#include <limen/engine/gui/panel.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/math/physics/impl.h>
#include <cfloat>
#include <limen/engine/description/description.h>
#include <limen/utils/tests/tests.h>
#include <limen/engine/light/behavior.h>

namespace {
	const limen::stl::string citizen = "valve://models/humans/group01/male_02.mdl";
	bool available() { return limen::vfs::exists( citizen ) && limen::vfs::exists( "valve://models/humans/group01/male_02.phy" ); }

	struct Model {
		limen::graph::ImportContext import;
		limen::Object root; // holds the instance and its limen::Animator, as process gives them
		Model( const char* animation = NULL, const limen::stl::string& path = citizen ) {
			ext::json::Value settings;
			settings["graph"]["storage"]["own"] = true; // not the scene's: what a run leaves there would be found by the next
			if ( animation ) settings["graph"]["valve"]["sequences"].emplace_back( animation );
			settings["graph"]["exporter"]["enabled"] = false;
			import.layers = { limen::description::fromKeys( settings ) };
			ext::valve::readMdl( import, path );
			// the instance on its root by hand: its model, holder and description layers, as the loader's root has them
			auto& origin = root.getComponent<limen::description::Origin>();
			for ( const auto& layer : import.layers ) { origin.over.emplace_back( layer.get() ); origin.own.emplace_back( layer ); }
			auto& instance = root.getComponent<limen::graph::Instance>();
			instance.model = import.model;
			instance.hold.home = &limen::graph::holderOf( import );
			instance.hold.alive = resources().mutex;
			limen::animator::build( root );
		}
		limen::Animator& animator() { return *limen::animator::of( root ); }
		// a bone's posed place, in graph space
		pod::Vector3f where( const char* name ) {
			const auto& model = limen::graph::modelOf( root );
			for ( int32_t i = 0; i < (int32_t) model.nodes.size(); ++i ) if ( limen::graph::nameOf( model, i ) == name ) return limen::matrix::multiply<float>( limen::animator::world( limen::animator::of( root ), i ), pod::Vector3f{ 0, 0, 0 }, 1.0f );
			return pod::Vector3f{ NAN, NAN, NAN };
		}
		limen::graph::Resources& resources() { return limen::graph::ofHolder<limen::graph::Resources>( import ); }
		// the importer's rig and ragdoll settings, saved through the Animator's property table
		ext::json::Value rigging() {
			ext::json::Value rig;
			limen::property::save( limen::Animator::Rigging::properties(), &animator().rigging, rig, true );
			return rig["graph"];
		}
	};
}

// a prop's clip played by I/O moves its bones (Portal's bed cover closing: SetAnimation from its rest, closed, through open), and held at its end
// stays there, not returned to rest
TEST(Mdl_APropsClipPlayedOnceMovesItsBonesAndHolds, {
	if ( !limen::vfs::exists( "valve://models/props/bed_cover_reference.mdl" ) ) return;
	Model model( "closing", "valve://models/props/bed_cover_reference.mdl" );
	auto& root = model.root;
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	const auto& nodes = limen::graph::modelOf( root ).nodes;
	const auto places = [&]() { limen::stl::vector<pod::Vector3f> out; for ( int32_t i = 0; i < (int32_t) nodes.size(); ++i ) out.emplace_back( limen::matrix::multiply<float>( limen::animator::world( limen::animator::of( root ), i ), pod::Vector3f{ 0.1f, 0.1f, 0.1f }, 1.0f ) ); return out; }; // (off every axis a bone turns about)
	const auto farthest = []( const auto& a, const auto& b ) { float most = 0.0f; for ( size_t i = 0; i < a.size(); ++i ) most = std::max( most, limen::vector::norm( a[i] - b[i] ) ); return most; };
	limen::animator::update( root, 1.0f / 60.0f );
	const auto rest = places();
	EXPECT_TRUE( limen::animator::play( root, "closing", "", 1.0f, false, true ) );
	const float length = limen::animator::length( root, "closing" );
	EXPECT_GT( length, 0.0f );
	for ( int i = 0; i < (int) ( length * 30.0f ); ++i ) limen::animator::update( root, 1.0f / 60.0f );
	EXPECT_GT( farthest( places(), rest ), 0.01f ); // (halfway)
	for ( int i = 0; i < (int) ( length * 60.0f ); ++i ) limen::animator::update( root, 1.0f / 60.0f );
	EXPECT_EQ( model.animator().sequence.size(), (size_t) 1 ); // (held at its end)
	EXPECT_NEAR( model.animator().time, length, 1.0e-4f );
})

// a clip played once is in its prop's record: one still playing plays again from as far in as it was, one held at its end (an elevator's doors a
// save left open) holds that end again; its generation kept, so the record's send of its end still meets it
TEST(Mdl_AClipPlayedOnceIsInItsPropsRecord, {
	if ( !limen::vfs::exists( "valve://models/props/bed_cover_reference.mdl" ) ) return;
	using State = limen::AnimatedBehavior::State;
	Model saved( "closing", "valve://models/props/bed_cover_reference.mdl" );
	saved.root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	limen::animator::update( saved.root, 1.0f / 60.0f );
	const float length = limen::animator::length( saved.root, "closing" );
	EXPECT_GT( length, 0.0f );
	auto& m = saved.root.getComponent<State>();
	EXPECT_TRUE( limen::animator::play( saved.root, "closing", "", 1.0f, false, true ) );
	m.run.clip = m.run.last = "closing"; m.run.generation = 7;
	for ( int i = 0; i < (int) ( length * 30.0f ); ++i ) limen::animator::update( saved.root, 1.0f / 60.0f );
	const float halfway = saved.animator().time;
	const auto given = [&]( bool playing ) {
		limen::record::Writer writer;
		m.pack( saved.root, writer );
		Model loaded( "closing", "valve://models/props/bed_cover_reference.mdl" );
		loaded.root.getComponent<limen::graph::DrawDefaults>().skinned = true;
		limen::animator::update( loaded.root, 1.0f / 60.0f );
		auto& l = loaded.root.getComponent<State>();
		limen::record::Reader reader( writer.data() );
		l.unpack( loaded.root, reader );
		EXPECT_EQ( l.run.generation, (uint32_t) 7 );
		EXPECT_EQ( l.run.last, limen::stl::string( "closing" ) );
		EXPECT_EQ( l.run.clip.empty(), !playing );
		EXPECT_EQ( loaded.animator().sequence.size(), (size_t) 1 );
		limen::animator::update( loaded.root, 1.0f / 60.0f );
		return loaded.animator().time;
	};
	EXPECT_NEAR( given( true ), halfway + 1.0f / 60.0f, 1.0e-3f );
	for ( int i = 0; i < (int) ( length * 60.0f ); ++i ) limen::animator::update( saved.root, 1.0f / 60.0f );
	m.run.clip.clear(); // (its end came)
	EXPECT_NEAR( given( false ), length, 1.0e-4f );
})

// the bones are nodes posed as Source poses a model nothing plays (its first sequence's first frame: the citizen's `ragdoll`), the skin's inverse binds
// undo the bind pose the file's vertices are in
TEST(Mdl_ASkeletonIsNodesAndASkinWhoseInverseBindMatricesUndoTheBindPose, {
	if ( !available() ) return;
	Model model;
	auto& import = model.import;
	EXPECT_TRUE( import.model->nodes.size() == 59 ); // 56 bones, its two eyes' (eye.0, eye.1, after them), and the model
	EXPECT_TRUE( import.model->skins.size() == 1 );
	auto& skin = model.resources().skins[import.model->skins[0]];
	EXPECT_TRUE( skin.joints.size() == 58 );
	EXPECT_TRUE( skin.inverseBindMatrices.size() == 58 );
	EXPECT_TRUE( import.model->nodes[58].skin == 0 && import.model->nodes[58].mesh == 0 );
	EXPECT_TRUE( limen::graph::nameOf( import, 56 ) == "eye.0" && limen::graph::nameOf( import, 57 ) == "eye.1" );
	for ( size_t i = 0; i < 58; ++i ) {
		EXPECT_TRUE( skin.joints[i] == (int32_t) i );
		EXPECT_TRUE( import.model->nodes[i].parent < (int32_t) i ); // a bone comes after the one it hangs from
	}

	// the pelvis is where the file puts it: 38.57 inches up, bound and posed
	auto bound = limen::transform::fromMatrix( limen::matrix::inverse( skin.inverseBindMatrices[0] ) );
	EXPECT_NEAR( bound.position.y, 38.57f * 0.0254f, 0.01f );
	auto pelvis = limen::transform::fromMatrix( limen::graph::placeOf( import, 0 ) );
	EXPECT_NEAR( pelvis.position.y, 38.57f * 0.0254f, 0.05f );
})

// a rigid model whose bind pose lies another way than its sequence: the crossbow bolt's vertices run along the file's -y, its `idle` turns them along +x,
// as it flies (the engine's +z, forward); it came out of the crossbow sideways
TEST(Mdl_AModelIsPosedAsItsFirstSequenceIsNotAsItsBindPose, {
	const limen::stl::string bolt = "valve://models/crossbow_bolt.mdl";
	if ( !limen::vfs::exists( bolt ) ) return;
	Model model( NULL, bolt );
	auto& import = model.import;
	auto& skin = model.resources().skins[import.model->skins[0]];
	auto& mesh = model.resources().meshes[import.model->meshes[0]];
	pod::Vector3f lo = { 1e9f, 1e9f, 1e9f }, hi = { -1e9f, -1e9f, -1e9f };
	size_t vertices = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = limen::mesh::fetchVertex( view, posView, i );
			auto joint = limen::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i )[0];
			auto placed = limen::matrix::multiply( limen::matrix::multiply( limen::graph::placeOf( import, joint ), skin.inverseBindMatrices[joint] ), pos );
			for ( int a = 0; a < 3; ++a ) { lo[a] = std::min( lo[a], placed[a] ); hi[a] = std::max( hi[a], placed[a] ); }
			++vertices;
		}
	}
	EXPECT_TRUE( vertices > 0 );
	EXPECT_NEAR( hi.z - lo.z, 21.6f * 0.0254f, 0.01f );
	EXPECT_TRUE( hi.z > 0.5f ); // (its tip ahead)
	EXPECT_TRUE( hi.x - lo.x < 0.03f && hi.y - lo.y < 0.03f );
})

TEST(Mdl_TheVerticesAreBoneRelativeAndNearTheirBones, {
	if ( !available() ) return;
	Model model;
	auto& import = model.import;
	auto& skin = model.resources().skins[import.model->skins[0]];
	auto& mesh = model.resources().meshes[import.model->meshes[0]];

	size_t vertices = 0, distant = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = limen::mesh::fetchVertex( view, posView, i );
			auto joints = limen::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = limen::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			auto local = limen::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++vertices;
			if ( limen::vector::norm( local ) > 0.6f ) ++distant;
		}
	}
	EXPECT_TRUE( vertices > 1000 );
	EXPECT_TRUE( distant == 0 );
})

// an eye's iris (the eyes shader's $iris) is projected over its eyeball, facing ahead, in its second coordinates: its middle (0.5, 0.5) on the
// eyeball's front, the eyeball no more than a few irises wide; its material lays the iris there over the eyeball
TEST(Mdl_AnEyesIrisIsProjectedOverItsEyeballInItsSecondCoordinates, {
	if ( !available() ) return;
	Model model;
	auto& import = model.import;
	size_t eyes = 0;
	pod::Vector2f lo = { FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX };
	pod::Vector3f front = {};
	float frontS = 0.0f;
	for ( const auto& name : import.model->meshes ) {
		const auto& mesh = model.resources().meshes[name];
		for ( const auto& view : mesh.buffer_views ) {
			if ( !view.has( "st" ) || !view["st"].valid() ) continue;
			for ( auto i = 0; i < view.vertex.count; ++i ) {
				const auto st = limen::mesh::fetchVertexAttribute<pod::Vector2f>( view, view["st"], i );
				if ( st.x == 0.0f && st.y == 0.0f ) continue;
				++eyes;
				lo = limen::vector::min( lo, st ); hi = limen::vector::max( hi, st );
				// (the eyes' frontmost vertex, its iris's middle: HL2's humans rest facing Source's -y, the engine's +x)
				const auto p = limen::mesh::fetchVertex( view, view["position"], i );
				if ( eyes == 1 || p.x > front.x ) { front = p; frontS = std::abs( st.x - 0.5f ) + std::abs( st.y - 0.5f ); }
			}
		}
	}
	EXPECT_TRUE( eyes > 20 );
	EXPECT_TRUE( lo.x < 0.5f && 0.5f < hi.x && lo.y < 0.5f && 0.5f < hi.y );
	EXPECT_TRUE( lo.x > -1.0f && hi.x < 2.0f && lo.y > -1.0f && hi.y < 2.0f );
	EXPECT_TRUE( frontS < 0.3f );

	impl::addMaterial( import, "models/humans/male/eyeball_l" );
	impl::Vmts vmts;
	impl::loadMaterialImages( import, model.resources(), vmts );
	const auto& eye = model.resources().materials["models/humans/male/eyeball_l"];
	EXPECT_TRUE( eye.indexDetail >= 0 );
	EXPECT_TRUE( ( eye.flags & pod::Material::Flags::DETAIL_AT_ST ) != 0 );
	EXPECT_TRUE( eye.modeDetail == pod::Material::DetailMode::OVER );
})

// a model read in a skin of its own keeps its collision model, paired with its mesh by the mesh's name
TEST(Mdl_AModelInAnotherSkinHasItsCollisionModel, {
	const limen::stl::string barrel = "valve://models/props_c17/oildrum001.mdl";
	if ( !limen::vfs::exists( barrel ) || !limen::vfs::exists( "valve://models/props_c17/oildrum001.phy" ) ) return;
	ext::json::Value settings;
	settings["graph"]["storage"]["own"] = true;
	settings["graph"]["exporter"]["enabled"] = false;
	settings["graph"]["valve"]["skin"] = 1;
	limen::graph::ImportContext import;
	import.layers = { limen::description::fromKeys( settings ) };
	ext::valve::readMdl( import, barrel );
	EXPECT_FALSE( import.model->meshes.empty() );
	if ( import.model->meshes.empty() ) return;
	EXPECT_TRUE( import.model->meshes[0].ends_with( "skin1" ) );
	EXPECT_FALSE( limen::graph::colliderOf( *import.model, import.model->meshes[0] ).empty() );
})

TEST(Mdl_ThePhysicsOfAModelIsTheDescriptionOfItsRagdoll, {
	if ( !available() ) return;
	Model model;
	auto description = model.rigging()["ragdoll"];
	EXPECT_TRUE( description["bodies"].size() == 15 );
	EXPECT_TRUE( description["constraints"].size() == 14 );
	EXPECT_TRUE( description["collide"].size() == 13 );
	EXPECT_FALSE( description.contains( "mass" ) ); // the bodies' masses sum to it
	EXPECT_TRUE( description["selfCollide"].as<limen::stl::string>() == "pairs" );
	EXPECT_TRUE( description["bodies"][0]["surfaceprop"].as<limen::stl::string>() == "flesh" );

	float mass = 0.0f;
	bool pelvis = false;
	for ( size_t i = 0; i < description["bodies"].size(); ++i ) {
		auto& body = description["bodies"][i];
		mass += body["mass"].as<float>();
		pelvis = pelvis || body["name"].as<limen::stl::string>() == "ValveBiped.Bip01_Pelvis";
	}
	EXPECT_NEAR( mass, 90.0f, 0.5f );
	EXPECT_TRUE( pelvis );

	// a knee bends one way, limits per axis in degrees: [0, 0], [0, 0], [-12, 126]
	for ( size_t i = 0; i < description["constraints"].size(); ++i ) {
		auto& constraint = description["constraints"][i];
		if ( constraint["child"].as<limen::stl::string>() != "ValveBiped.Bip01_R_Calf" ) continue;
		auto& limits = constraint["limits"];
		EXPECT_TRUE( limits.size() == 6 );
		EXPECT_NEAR( limits[4].as<float>(), -12.0f, 0.01f );
		EXPECT_NEAR( limits[5].as<float>(), 126.0f, 0.01f );
	}
})

// what a spawn of it is (the spawn menu's prop or ragdoll): the citizen's .phy joins 15 solids, the barrel's is one
TEST(Mdl_AModelWhosePhysicsJoinsSolidsIsARagdollAndOneOfASolidIsNot, {
	if ( !available() ) return;
	EXPECT_TRUE( limen::graph::ragdoll( citizen ) );
	if ( limen::vfs::exists( "valve://models/props_c17/oildrum001.phy" ) ) EXPECT_FALSE( limen::graph::ragdoll( "valve://models/props_c17/oildrum001.mdl" ) );
	EXPECT_FALSE( limen::graph::ragdoll( "valve://models/humans/group01/no_such_model.mdl" ) );
	EXPECT_FALSE( limen::graph::ragdoll( "/model.json" ) );
})

TEST(Mdl_TheHullOfASolidIsWhereTheSkinOfItsBoneIs, {
	if ( !available() ) return;
	Model model;
	auto& import = model.import;
	auto& skin = model.resources().skins[import.model->skins[0]];
	auto& mesh = model.resources().meshes[import.model->meshes[0]];
	auto description = model.rigging()["ragdoll"];

	// the mean of the vertices a bone moves the most, in the space of that bone, for each bone
	limen::stl::vector<pod::Vector3f> sum( skin.joints.size(), pod::Vector3f{} );
	limen::stl::vector<size_t> count( skin.joints.size(), 0 );
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = limen::mesh::fetchVertex( view, posView, i );
			auto joints = limen::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = limen::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			sum[joints[best]] += limen::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++count[joints[best]];
		}
	}

	size_t checked = 0;
	for ( size_t b = 0; b < description["bodies"].size(); ++b ) {
		auto& body = description["bodies"][b];
		if ( !ext::json::isObject( body["hull"] ) ) continue;
		size_t joint = skin.joints.size();
		for ( size_t j = 0; j < skin.joints.size(); ++j ) if ( limen::graph::nameOf( import, skin.joints[j] ) == body["name"].as<limen::stl::string>() ) joint = j;
		EXPECT_TRUE( joint < skin.joints.size() && count[joint] > 0 );
		if ( joint >= skin.joints.size() || count[joint] == 0 ) continue;

		pod::Vector3f mean = sum[joint] / (float) count[joint];
		pod::Vector3f lo = { FLT_MAX, FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		auto& points = body["hull"]["points"];
		for ( size_t i = 0; i + 2 < points.size(); i += 3 ) {
			pod::Vector3f p = { points[i].as<float>(), points[i + 1].as<float>(), points[i + 2].as<float>() };
			lo = limen::vector::min( lo, p ); hi = limen::vector::max( hi, p );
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
	auto& import = model.import;
	EXPECT_TRUE( import.model->animations.size() == 1 );
	if ( import.model->animations.size() != 1 ) return;
	auto& animation = model.resources().animations[import.model->animations[0]];
	EXPECT_NEAR( animation.end, 100.0f / 30.0f, 1.0e-3f ); // 101 frames
	bool found = false;
	for ( auto& channel : animation.channels ) {
		if ( channel.node != 0 || channel.path != "translation" ) continue;
		found = true;
		EXPECT_NEAR( animation.samplers[channel.sampler].outputs[0].y, 38.5669f * 0.0254f, 0.005f );
	}
	EXPECT_TRUE( found );
})

// a sequence asked for is an animation of its graph, with what plays over all its model plays (its autoplay sequences)
TEST(Mdl_ASequenceOfTheModelIsAnAnimationOfItsGraph, {
	if ( !available() || !limen::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& import = model.import;
	// (it, and what plays over all its model plays: its autoplay sequences, graph.animations.layers)
	const auto& names = import.model->animations;
	const auto named = std::find_if( names.begin(), names.end(), [&]( const auto& name ) { return model.resources().animations[name].name == "idle_subtle"; } );
	EXPECT_TRUE( named != names.end() );
	if ( named == names.end() ) return;
	const auto always = model.rigging()["animations"]["layers"];
	if ( ext::json::isArray( always ) ) for ( size_t i = 0; i < always.size(); ++i ) EXPECT_TRUE( std::any_of( names.begin(), names.end(), [&]( const auto& name ) { return model.resources().animations[name].name == always[i].as<limen::stl::string>( "" ); } ) );
	auto& animation = model.resources().animations[*named];
	EXPECT_TRUE( animation.name == "idle_subtle" );
	EXPECT_TRUE( animation.channels.size() == 112 );
	EXPECT_NEAR( animation.end, 279.0f / 30.0f, 1.0e-3f ); // 280 frames

	// first track is the pelvis position: 38.14 inches up in frame 0
	for ( auto& channel : animation.channels ) {
		auto& sampler = animation.samplers[channel.sampler];
		EXPECT_TRUE( sampler.inputs.size() == 280 && sampler.outputs.size() == 280 );
		if ( channel.path == "rotation" ) {
			float worst = 0.0f;
			for ( auto& q : sampler.outputs ) worst = std::max( worst, std::abs( limen::vector::norm( q ) - 1.0f ) );
			EXPECT_TRUE( worst < 1.0e-3f ); // turns: unit quaternions
		}
		if ( channel.node == 0 && channel.path == "translation" ) EXPECT_NEAR( sampler.outputs[0].y, 38.14f * 0.0254f, 0.01f );
	}
})

TEST(Mdl_AMaterialIsOpaqueUnlessItsVmtGivesAnotherAlphaMode, {
	if ( !available() ) return;
	Model model;
	auto& import = model.import;
	const char* names[] = { "models/props_vehicles/car005a_01", "effects/fogcards/fogcard_01a", "models/pigeon/pigeon_sheet", "glass/glasswindow007a" };
	for ( auto name : names ) impl::addMaterial( import, name );
	impl::Vmts vmts;
	impl::loadMaterialImages( import, model.resources(), vmts );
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
	bool read( KeyValues& kv, const limen::stl::string& text, ext::valve::KeyValuesOptions options = ext::valve::KeyValuesOptions{} ) { return ext::valve::parseKeyValues( kv, text, options ); }
	bool has( const KeyValues& block, const limen::stl::string& key ) { return block.find( key ) != NULL; }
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
	EXPECT_TRUE( kv.get( "b" ).find( "two" ) == 0 && kv.get( "b" ).find( "lines" ) != limen::stl::string::npos );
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

// entity lump: keyless blocks, repeated output keys in order, values with braces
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
	EXPECT_TRUE( read( kv, limen::stl::string( text, sizeof(text) - 1 ) ) );
	EXPECT_EQ( kv.children.size(), (size_t) 1 );
})

TEST(KeyValues_ABackslashIsAnEscapeOnlyWithTheEscapesOption, {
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

// a parameter under a condition (`srgb?`, `hdr?` hold here; `ldr?`, `360?` not; `!` turns it) is its parameter where it holds, over its own
// unconditional one wherever that is; else left out (Source's CMaterial::ShouldSkipVar)
TEST(Vmt_AConditionedParameterIsItsParameterWhereItsConditionHolds, {
	ext::valve::Vmt vmt;
	EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt(
"UnlitTwoTexture"
{
	"srgb?$color2" "[2.5 2.5 2.5]"
	"$color2" "[1 1 1]"
	"ldr?$alpha" "0.5"
	"!ldr?$selfillum" "1"
	"!hdr?$nocull" "1"
}
)vmt" ) );
	EXPECT_TRUE( vmt.text( "$color2" ) == "[2.5 2.5 2.5]" );
	EXPECT_FALSE( vmt.has( "$alpha" ) );
	EXPECT_EQ( vmt.number( "$selfillum" ), 1.0f );
	EXPECT_FALSE( vmt.has( "$nocull" ) );
	EXPECT_FALSE( vmt.has( "srgb?$color2" ) );
})

// a material's Sine proxies on its tint leave it at their middle (Source's monitors' layers: dev_combinemonitor_b swings red .2-.3, green .3-.4),
// its $color2 over 1 kept (dev_combinemonitor_3's `srgb?$color2` 2.5 times its Sine's .4-.41)
TEST(Mdl_ATintASineSwingsIsItsMiddle, {
	if ( !available() ) return;
	Model model;
	auto& import = model.import;
	impl::addMaterial( import, "dev/dev_combinemonitor_b" );
	impl::addMaterial( import, "dev/dev_combinemonitor_3" );
	impl::Vmts vmts;
	impl::loadMaterialImages( import, model.resources(), vmts );
	const auto& b = model.resources().materials["dev/dev_combinemonitor_b"], & three = model.resources().materials["dev/dev_combinemonitor_3"];
	EXPECT_NEAR( b.colorBase[0], 0.25f, 1.0e-4f ); EXPECT_NEAR( b.colorBase[1], 0.35f, 1.0e-4f ); EXPECT_NEAR( b.colorBase[2], 1.0f, 1.0e-4f );
	EXPECT_NEAR( three.colorBase[0], 2.5f * 0.405f, 1.0e-3f );
	EXPECT_TRUE( b.modeAlpha == pod::Material::AlphaMode::ADDITIVE );
})

// a VMT is a shader and a block of parameters, patches include a VMT with `insert` and `replace`
TEST(Vmt_AMaterialIsItsParametersOfTheLevelThePcHas, {
	ext::valve::Vmt vmt;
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
	EXPECT_TRUE( vmt.text( "shader" ) == "lightmappedgeneric" );
	EXPECT_TRUE( vmt.text( "$basetexture" ) == "brick/wall" ); // lower case, the separators of a path /
	EXPECT_EQ( vmt.number( "$alphatest" ), 1.0f );
	EXPECT_TRUE( vmt.text( "$alphatest", "a number" ) == "a number" ); // a number is not text
	EXPECT_TRUE( vmt.text( "$bumpmap" ) == "brick/wall_normal" );
	EXPECT_TRUE( vmt.text( "$fallback", "none" ) == "none" );
	EXPECT_TRUE( vmt.text( "$envmap" ) == "env_cubemap" );
	EXPECT_EQ( vmt.number( "$dx8only", -1 ), -1.0f );
	EXPECT_EQ( vmt.number( "$envmap", -1 ), -1.0f ); // text is not a number
	EXPECT_TRUE( vmt.text( "resultvar", "none" ) == "none" );
	EXPECT_TRUE( vmt.text( "sineperiod", "none" ) == "none" );

	ext::valve::Vmt none;
	EXPECT_FALSE( ext::valve::parseVmt( none, "// nothing but a comment\n" ) );

	ext::valve::Vmt patch;
	EXPECT_TRUE( ext::valve::parseVmt( patch, R"vmt(
"patch" { "include" "materials/not/a/material.vmt" "insert" { "$color" "[1 0 0]" } "replace" { "$alphatest" 1 } }
)vmt" ) );
	EXPECT_TRUE( patch.text( "$color" ) == "[1 0 0]" );
	EXPECT_EQ( patch.number( "$alphatest" ), 1.0f );
	EXPECT_TRUE( patch.text( "shader", "none" ) == "none" );
})

TEST(Vmt_APatchIsTheMaterialItIncludesWithItsOwnOverIt, {
	if ( !available() ) return;
	ext::valve::Vmt vmt;
	EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt(
"patch" { "include" "materials/models/pigeon/pigeon_sheet.vmt" "insert" { "$color" "[1 0 0]" } "replace" { "$alphatestreference" 0.25 } }
)vmt" ) );
	EXPECT_EQ( vmt.number( "$alphatest" ), 1.0f ); // the pigeon's
	EXPECT_FALSE( vmt.text( "$basetexture" ).empty() );
	EXPECT_FALSE( vmt.text( "shader" ).empty() );
	EXPECT_TRUE( vmt.text( "$color" ) == "[1 0 0]" ); // its own
	EXPECT_NEAR( vmt.number( "$alphatestreference" ), 0.25f, 1.0e-4f );
})

// a map's sky cube and its cubemaps are images made before the materials are read: they have no vmt, so none is looked for
TEST(Vmt_AMaterialWhoseImageIsMadeAlreadyIsNotLookedUp, {
	limen::graph::ImportContext import;
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	const limen::stl::string name = "skybox/zz_made_already";
	impl::addMaterial( import, name );
	const limen::stl::vector<uint8_t> pixels( 4, 255 );
	limen::image::load( resources.images[name].data, pixels, { 1, 1 }, 8, 4 );
	impl::Vmts vmts;
	impl::loadMaterialImages( import, resources, vmts );
	EXPECT_EQ( vmts.read.count( name ), (size_t) 0 );
	EXPECT_EQ( resources.images[name].data.pixels.size(), (size_t) 4 );
})

// a map's own game is read before another game's file of the same name, as Source reads a game through its own search paths: Portal's maps take
// Portal's concrete_modular_wall001e, not Episode Two's decayed one (Test Chamber 00's walls were half its teal); a map of no game it mounted puts the
// config's order back
TEST(Vpk_AMapsOwnGameIsReadBeforeAnotherGamesFileOfTheSameName, {
	const limen::stl::string map = "valve://maps/testchmb_a_00.bsp", wall = "valve://materials/concrete/concrete_modular_wall001e.vtf";
	if ( !limen::vfs::exists( map ) || !limen::vfs::exists( wall ) ) return;
	const auto game = limen::string::lowercase( ext::valve::preferGameOf( map ) );
	EXPECT_TRUE( game.ends_with( "portal/portal" ) );
	limen::stl::vector<uint8_t> read;
	EXPECT_TRUE( limen::vfs::read( wall, read ) );
	EXPECT_EQ( read.size(), (size_t) 174984 ); // Portal's (Episode Two's is 175008)
	EXPECT_TRUE( ext::valve::preferGameOf( "scene://sourceengine/maps/zz_no_such_map.bsp" ).empty() );
})

// a material names a texture, and an animated texture's frames are images with no texture of their own: every material that names a detail read
// once gets that detail's texture, not whichever one is at its image's place (Portal's walls drew another picture as their detail past its clocks)
TEST(Vmt_EveryMaterialNamingATextureGetsItPastAnAnimatedTexturesFrames, {
	limen::graph::ImportContext import;
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	impl::addMaterial( import, "zz/clock" );
	model.images.emplace_back( "zz/clock@frame1" ); // (as impl::animateTexture splits its frames)
	const limen::stl::string detail = "detail/zz_shared";
	impl::addMaterial( import, detail );
	const limen::stl::vector<uint8_t> pixels( 4, 128 );
	limen::image::load( resources.images[detail].data, pixels, { 1, 1 }, 8, 4 );
	impl::Vmts vmts;
	for ( const char* name : { "zz/wall_one", "zz/wall_two" } ) {
		impl::addMaterial( import, name );
		ext::valve::Vmt vmt;
		EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt("LightmappedGeneric" { "$detail" "detail/zz_shared" "$detailscale" 3 })vmt" ) );
		vmts.read.emplace( name, std::move( vmt ) );
	}
	vmts.read.emplace( "zz/clock", std::nullopt );
	impl::loadMaterialImages( import, resources, vmts );
	for ( const char* name : { "zz/wall_one", "zz/wall_two" } ) {
		const int32_t texture = resources.materials[name].indexDetail;
		EXPECT_TRUE( 0 <= texture && texture < (int32_t) model.textures.size() );
		if ( 0 <= texture && texture < (int32_t) model.textures.size() ) EXPECT_TRUE( model.textures[texture] == detail );
	}
})

TEST(Mdl_AHumansIkChainsAreItsArmsAndLegsWithTheirPolesAndLimits, {
	if ( !available() ) return;
	Model model;
	auto chains = model.rigging()["ik"];
	EXPECT_TRUE( ext::json::isArray( chains ) && chains.size() == 4 );
	limen::stl::unordered_map<limen::stl::string, ext::json::Value> byName;
	for ( auto& chain : chains ) byName[chain["name"].as<limen::stl::string>( "" )] = chain;
	for ( auto name : { "rhand", "lhand", "rfoot", "lfoot" } ) EXPECT_TRUE( byName.count( name ) == 1 );
	if ( byName.count( "rfoot" ) == 0 ) return;
	auto& leg = byName["rfoot"];
	EXPECT_TRUE( leg["joints"].size() == 3 );
	EXPECT_TRUE( leg["joints"][0].as<limen::stl::string>( "" ) == "ValveBiped.Bip01_R_Thigh" && leg["joints"][1].as<limen::stl::string>( "" ) == "ValveBiped.Bip01_R_Calf" && leg["joints"][2].as<limen::stl::string>( "" ) == "ValveBiped.Bip01_R_Foot" );
	EXPECT_TRUE( ext::json::isArray( leg["pole"] ) && leg["pole"].size() == 3 );
	EXPECT_TRUE( ext::json::isObject( leg["limits"]["ValveBiped.Bip01_R_Calf"] ) ); // the knee has limits, from the .phy
	EXPECT_TRUE( leg["limits"]["ValveBiped.Bip01_R_Calf"]["rest"].size() == 4 );
})

// raised leg bends the knee the right way, the pole is in the thigh's axes which are rolled in the skin pose
TEST(Mdl_ALegIsSolvedToATargetWithItsKneeForward, {
	if ( !available() || !limen::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& root = model.root;
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	model.animator().rig.stale = true;
	limen::animator::animate( root, "idle_subtle" );
	for ( int i = 0; i < 12; ++i ) limen::animator::update( root, 1.0f / 60.0f );
	auto where = [&]( const char* name ) {
		return model.where( name );
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	const auto hip = where( "ValveBiped.Bip01_R_Thigh" ), foot = where( "ValveBiped.Bip01_R_Foot" );
	const pod::Vector3f target = { foot.x, foot.y + 0.25f, foot.z + 0.2f };
	EXPECT_TRUE( limen::animator::ikTarget( root, "rfoot", target ) );
	limen::animator::update( root, 1.0f / 60.0f );
	const auto knee = where( "ValveBiped.Bip01_R_Calf" ), reached = where( "ValveBiped.Bip01_R_Foot" );
	EXPECT_NEAR( limen::vector::norm( reached - target ), 0.0f, 0.01f );
	const auto line = ( hip + reached ) * 0.5f;
	EXPECT_GT( knee.z - line.z, 0.05f );

	// and it is let go: the leg is as the animation has it
	EXPECT_TRUE( limen::animator::ikRelease( root, "rfoot" ) );
	limen::animator::update( root, 1.0f / 60.0f );
	EXPECT_NEAR( limen::vector::norm( where( "ValveBiped.Bip01_R_Foot" ) - foot ), 0.0f, 0.02f );
})

TEST(Mdl_ACitizenStandsWithOneFootOnAStep, {
	if ( !available() || !limen::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& root = model.root;
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	model.animator().rigging.ground.feet = { "rfoot", "lfoot" };
	model.animator().rigging.ground.rate = 1000.0f;
	model.animator().rig.stale = true;

	limen::physics::World world;
	limen::Object floorObject, stepObject;
	auto& floor = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
	limen::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
	floor.transform->position = { 0, -0.5f, 0 }; // its top is at 0
	auto& step = limen::physics::create( world, stepObject, 0.0f, pod::Vector3f{} );
	limen::physics::initialize( step, pod::OBB{ .center = {}, .extent = { 2.5f, 0.125f, 5 } } );
	step.transform->position = { 2.5f, 0.125f, 0 };
	limen::physics::substep( world, 1.0f / 60.0f, 1 );
	model.animator().rig.ground.world = &world;

	limen::animator::animate( root, "idle_subtle" );
	for ( int i = 0; i < 30; ++i ) limen::animator::update( root, 1.0f / 60.0f );
	auto where = [&]( const char* name ) {
		return model.where( name );
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	const auto right = where( "ValveBiped.Bip01_R_Foot" ), left = where( "ValveBiped.Bip01_L_Foot" );
	EXPECT_NEAR( right.y - left.y, 0.25f, 0.02f ); // one on the step and one on the floor
	EXPECT_NEAR( left.y, 0.1087f, 0.03f );
	EXPECT_GT( model.animator().rig.chains.size(), (size_t) 0 );

	limen::physics::destroy( stepObject );
	limen::physics::destroy( floorObject );
	model.animator().rig.ground.world = NULL;
})

TEST(Mdl_AWalkingAnimationsIkRulesMarkWhenEachFootIsDown, {
	if ( !available() || !limen::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "walk_all" );
	auto rules = model.rigging()["rig"]["rules"]["walk_all"];
	EXPECT_TRUE( ext::json::isArray( rules ) && rules.size() == 2 );
	if ( !ext::json::isArray( rules ) || rules.size() != 2 ) return;
	for ( size_t i = 0; i < 2; ++i ) {
		auto& rule = rules[i];
		const bool left = rule["chain"].as<limen::stl::string>( "" ) == "lfoot";
		EXPECT_TRUE( left || rule["chain"].as<limen::stl::string>( "" ) == "rfoot" );
		EXPECT_EQ( rule["type"].as<int>( 0 ), 3 ); // on the ground
		EXPECT_NEAR( rule["start"].as<float>( 0 ), left ? 0.9333f : 0.4333f, 2.0e-3f );
		EXPECT_NEAR( rule["peak"].as<float>( 0 ), left ? 1.1667f : 0.6667f, 2.0e-3f );
		EXPECT_NEAR( rule["tail"].as<float>( 0 ), left ? 1.7f : 1.2f, 2.0e-3f );
		EXPECT_NEAR( rule["end"].as<float>( 0 ), left ? 1.9333f : 1.4333f, 2.0e-3f );
	}
})

// citizen walk: with foot locks a planted foot does not slide, without it does
TEST(Mdl_ACitizenWalkingWithFootLocksDoesNotSlideItsFeet, {
	if ( !available() || !limen::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	auto slide = [&]( bool lock ) {
		Model model( "walk_all" );
		auto& root = model.root;
		root.getComponent<limen::graph::DrawDefaults>().skinned = true;
		model.animator().rigging.ground.feet = { "rfoot", "lfoot" };
		model.animator().rigging.ground.lock = lock;
		model.animator().rig.stale = true;
		limen::physics::World world;
		limen::Object floorObject;
		auto& entity = model.root; // (the model's root entity: what walks)
		auto& floor = limen::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
		limen::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
		floor.transform->position = { 0, -0.5f, 0 };
		limen::physics::substep( world, 1.0f / 60.0f, 1 );
		model.animator().rig.ground.world = &world;
		auto& transform = entity.getComponent<pod::Transform<>>();
		limen::animator::animate( root, "walk_all" );
		auto* animator = limen::animator::of( root );
		auto& animation = model.resources().animations[animator->sequence.front()];
		auto where = [&]( const char* name ) {
			return model.where( name );
			return pod::Vector3f{ NAN, NAN, NAN };
		};
		float worst = 0.0f, first = NAN;
		for ( int frame = 0; frame < 120; ++frame ) {
			transform.position.z += 0.3f / 60.0f; // the entity: 0.3 m a second
			limen::animator::update( root, 1.0f / 60.0f );
			const float phase = animator->time / animation.end;
			if ( phase < 0.5f ) first = NAN; // a step of its own in each cycle
			if ( frame > 20 && phase > 0.74f && phase < 0.97f ) {
				const float z = transform.position.z + where( "ValveBiped.Bip01_R_Foot" ).z;
				if ( limen::property::isUnset( first ) ) first = z;
				worst = std::max( worst, std::fabs( z - first ) );
			}
		}
		model.animator().rig.ground.world = NULL;
		limen::physics::destroy( floorObject );
		return worst;
	};
	const float locked = slide( true ), free = slide( false );
	EXPECT_LT( locked, 0.01f ); // the foot is where it was put down
	EXPECT_GT( free, 0.05f );
})

TEST(Mdl_AJiggleBoneIsASpringBoneWithTheModelsOwnNumbers, {
	const limen::stl::string sack = "valve://models/props_hive/websackceiling04.mdl";
	if ( !limen::vfs::exists( sack ) ) return;
	Model model( NULL, sack );
	auto springs = model.rigging()["springs"];
	EXPECT_TRUE( ext::json::isArray( springs ) && springs.size() >= 1 );
	if ( !ext::json::isArray( springs ) || springs.empty() ) return;
	auto& spring = springs[0];
	bool named = false;
	for ( int32_t i = 0; i < (int32_t) model.import.model->nodes.size(); ++i ) named = named || limen::graph::nameOf( model.import, i ) == spring["bone"].as<limen::stl::string>( "" );
	EXPECT_TRUE( named );
	EXPECT_TRUE( ( spring["flags"].as<uint32_t>( 0 ) & ( pod::SpringBone::FLEXIBLE | pod::SpringBone::RIGID ) ) != 0 );
	EXPECT_GT( spring["length"].as<float>( 0.0f ), 0.0f );
	pod::Vector3f left = limen::vector::decode( spring["axes"]["left"], pod::Vector3f{} ), up = limen::vector::decode( spring["axes"]["up"], pod::Vector3f{} ), forward = limen::vector::decode( spring["axes"]["forward"], pod::Vector3f{} );
	EXPECT_NEAR( limen::vector::dot( left, up ), 0.0f, 1.0e-5f ); EXPECT_NEAR( limen::vector::dot( up, forward ), 0.0f, 1.0e-5f ); EXPECT_NEAR( limen::vector::dot( left, forward ), 0.0f, 1.0e-5f );
	EXPECT_LT( limen::vector::dot( limen::vector::cross( up, forward ), left ), 0.0f );
})

// a walk goes forward, the foot that is down goes back along the body, the one that is up goes forward
TEST(Mdl_TheWalkAnimationMovesTheFootThatIsDownBackwardsAlongTheBody, {
	if ( !available() ) return;
	Model model( "walk_all" );
	auto& root = model.root;
	root.getComponent<limen::graph::DrawDefaults>().skinned = true;
	model.animator().rig.stale = true;
	limen::animator::animate( root, "walk_all" );
	auto where = [&]( const char* name ) {
		return model.where( name );
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	limen::stl::vector<pod::Vector3f> foot; limen::stl::vector<float> pelvis;
	for ( int frame = 0; frame < 120; ++frame ) {
		limen::animator::update( root, 1.0f / 60.0f );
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
// a Source entity's keys as the engine's classes at import: units, flags and Source's defaults converted (`test SourceClass`)
#include <limen/ext/valve/classes.h>
#include <limen/engine/io/io.h>
#include <limen/engine/instantiator/instantiator.h>
#include <limen/utils/math/quaternion.h>
namespace {
	// keys as a lump has them, from JSON: numbers as written, `connections` its outputs, `skyboxed` in the 3D sky
	ext::valve::Entity keysOf( const char* text ) {
		ext::valve::Entity e;
		ext::json::Value json;
		ext::json::decode( json, limen::stl::string( text ) );
		for ( const auto& [ key, value ] : json.items() ) {
			if ( key == "connections" ) e.outputs = limen::io::linksOf( value );
			else if ( key == "skyboxed" ) e.skyboxed = value.as<bool>( false );
			else if ( value.is_string() ) e.keys[key] = value.get<limen::stl::string>();
			else if ( value.is_number_integer() ) e.keys[key] = FMT_FORMAT( "{}", value.get<int64_t>() );
			else if ( value.is_number() ) e.keys[key] = FMT_FORMAT( "{}", value.get<double>() );
			else if ( value.is_boolean() ) e.keys[key] = value.get<bool>() ? "1" : "0";
		}
		return e;
	}
	// an import's description as JSON by property name, with its ID, behaviors, imported files and assets
	ext::json::Value viewOf( const limen::description::Description& d ) {
		ext::json::Value view = ext::json::object();
		for ( const auto& value : limen::description::valuesOf( d.values ) ) {
			const auto paths = limen::description::paths( value.hash );
			if ( paths.empty() ) continue;
			const auto& property = *paths.front()->property;
			ext::json::Value* at = &view;
			for ( const auto& part : property.path ) at = &(*at)[part];
			*at = limen::description::json( d.values, property.name );
		}
		if ( d.id.valid() ) view["id"] = d.id.text();
		for ( const auto* behavior : d.behaviors ) if ( auto name = limen::instantiator::behaviorNameOf( behavior ); !name.empty() ) view["behaviors"].emplace_back( name );
		for ( const auto* prefab : d.prefabs ) view["imports"].emplace_back( prefab->source );
		for ( const auto& asset : d.assets ) view["assets"].emplace_back( asset.uri );
		return view;
	}
	// a Source entity as its importer reads it: the one node of its own import, and its keys
	struct Entity {
		limen::graph::ImportContext import;
		ext::valve::Entity keys;
		ext::json::Value view; // rebuilt only when it changed: references into it stay valid
		Entity( const ext::valve::Entity& entityKeys ) : keys( entityKeys ) { limen::graph::ownModel( import ).nodes.emplace_back(); }
		const pod::Node& node() { return import.model->nodes.front(); }
		ext::json::Value& description() { auto fresh = ::viewOf( limen::graph::builderOf( import, node() ).draft() ); if ( view != fresh ) view = fresh; return view; }
	};
	Entity entity( const char* keys ) { return Entity( ::keysOf( keys ) ); } // built in place: an import is not copied
	bool describeClass( Entity& e, const pod::AABB* bounds = NULL, bool touched = false ) { return ext::valve::describeClass( e.import, e.node(), e.keys, bounds, touched ); }
	bool lists( const ext::json::Value& description, const char* behavior ) {
		if ( !description.contains( "behaviors" ) ) return false;
		const auto& list = description["behaviors"];
		for ( size_t i = 0; i < list.size(); ++i ) if ( list[i].as<limen::stl::string>( "" ) == behavior ) return true;
		return false;
	}
	pod::Vector3f vec( const ext::json::Value& v ) { return limen::vector::decode( v, pod::Vector3f{} ); }
	pod::Vector2f vec2( const ext::json::Value& v ) { return limen::vector::decode( v, pod::Vector2f{} ); }
	// a brush model's bounds of a size about its origin, in Source's units and axes
	pod::AABB box( float x, float y, float z ) { return { { -x * 0.5f, -y * 0.5f, -z * 0.5f }, { x * 0.5f, y * 0.5f, z * 0.5f } }; }
}
TEST(SourceClass_ADoorSlidesItsSizeLessItsLipAtItsSpeedInMetres, {
	auto door = entity( R"({ "classname": "func_door", "movedir": "0 90 0", "speed": 200, "lip": 4, "wait": 3, "spawnflags": 2304, "dmg": 10, "noise1": "doors/door1_move.wav", "locked_sound": "DoorSound.Locked" })" );
	const pod::AABB size = ::box( 8, 66, 100 ); // (Source's x, y, z: 64 along its way, less 2 as Source's travel is)
	EXPECT_TRUE( ::describeClass( door, &size ) );
	const auto& mover = door.description()["mover"];
	EXPECT_TRUE( lists( door.description(), "MoverBehavior" ) && lists( door.description(), "AudioEmitterBehavior" ) );
	// its files heard whole as far as SNDLVL_NORM's are (75 dB: 36 inches at 60, ten times as far for each 20 dB more)
	EXPECT_NEAR( door.description()["audio"]["referenceDistance"].as<float>( 0.0f ), 0.9144f * std::pow( 10.0f, 0.75f ), 1.0e-3f );
	EXPECT_EQ( mover["mode"].as<limen::stl::string>( "" ), limen::stl::string( "slide" ) );
	const auto way = vec( mover["direction"] );
	EXPECT_NEAR( way.x, -1.0f, 1.0e-5f ); EXPECT_NEAR( way.y, 0.0f, 1.0e-5f ); EXPECT_NEAR( way.z, 0.0f, 1.0e-5f ); // (Source's +y)
	EXPECT_NEAR( mover["distance"].as<float>( 0.0f ), 60.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( mover["lip"].as<float>( 0.0f ), 4.0f * 0.0254f, 1.0e-6f );
	EXPECT_NEAR( mover["speed"].as<float>( 0.0f ), 200.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( mover["wait"].as<float>( 0.0f ), 3.0f, 0.0f );
	EXPECT_TRUE( mover["use"].as<bool>( false ) ); // (256)
	EXPECT_TRUE( mover["locked"].as<bool>( false ) ); // (2048)
	EXPECT_NEAR( mover["blockDamage"].as<float>( 0.0f ), 10.0f, 0.0f );
	EXPECT_EQ( mover["sounds"]["opening"].as<limen::stl::string>( "" ), limen::stl::string( "valve://sound/doors/door1_move.wav" ) );
	EXPECT_EQ( mover["sounds"]["closing"].as<limen::stl::string>( "" ), limen::stl::string( "valve://sound/doors/door1_move.wav" ) );
	EXPECT_EQ( mover["sounds"]["locked"].as<limen::stl::string>( "" ), limen::stl::string( "script:DoorSound.Locked" ) );
	EXPECT_EQ( door.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	// its body is its brush model's box, in the engine's axes: it may have no faces
	const auto extent = vec( door.description()["physics"]["extent"] ), center = vec( door.description()["physics"]["center"] );
	EXPECT_NEAR( extent.x, 33.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.y, 50.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.z, 4.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( limen::vector::norm( center ), 0.0f, 1.0e-6f );
	// up by its angle, a toggle, put open where its map has it shut
	auto up = entity( R"({ "classname": "func_door", "angle": -1, "spawnflags": 33, "spawnpos": 0 })" );
	const pod::AABB tall = ::box( 10, 10, 50 );
	::describeClass( up, &tall );
	EXPECT_NEAR( vec( up.description()["mover"]["direction"] ).y, 1.0f, 1.0e-6f );
	EXPECT_NEAR( up.description()["mover"]["wait"].as<float>( 0.0f ), -1.0f, 0.0f );
	EXPECT_NEAR( up.description()["mover"]["position"].as<float>( 0.0f ), 1.0f, 0.0f );
	EXPECT_NEAR( limen::graph::localOf( up.import, 0 ).position.y, 48.0f * 0.0254f, 1.0e-5f );
	EXPECT_FALSE( up.description()["mover"].contains( "sounds" ) ); // no noise keys: silent, as in Source
})
TEST(SourceClass_ARotatingDoorsAxisAndDirectionComeFromItsFlags, {
	auto door = entity( R"({ "classname": "func_door_rotating", "distance": 90, "speed": 60, "spawnflags": 64 })" );
	EXPECT_TRUE( ::describeClass( door ) );
	const auto& mover = door.description()["mover"];
	EXPECT_EQ( mover["mode"].as<limen::stl::string>( "" ), limen::stl::string( "rotate" ) );
	const auto axis = vec( mover["axis"] );
	EXPECT_NEAR( axis.z, 1.0f, 1.0e-6f ); // (Source's x, roll)
	EXPECT_NEAR( mover["angle"].as<float>( 0.0f ), -90.0f, 0.0f );
	EXPECT_NEAR( mover["turnSpeed"].as<float>( 0.0f ), 60.0f, 0.0f );
	EXPECT_EQ( mover["swing"].as<limen::stl::string>( "" ), limen::stl::string( "away" ) );
	auto oneWay = entity( R"({ "classname": "func_door_rotating", "distance": 90, "spawnflags": 18 })" );
	::describeClass( oneWay );
	EXPECT_NEAR( oneWay.description()["mover"]["angle"].as<float>( 0.0f ), 90.0f, 0.0f ); // (2: the other way)
	EXPECT_EQ( oneWay.description()["mover"]["swing"].as<limen::stl::string>( "" ), limen::stl::string( "fixed" ) ); // (16)
	EXPECT_NEAR( vec( oneWay.description()["mover"]["axis"] ).y, 1.0f, 1.0e-6f ); // (Source's z)
	auto prop = entity( R"({ "classname": "prop_door_rotating", "distance": 80, "opendir": 1, "returndelay": 3, "spawnflags": 32768 })" );
	EXPECT_TRUE( ::describeClass( prop ) );
	EXPECT_NEAR( prop.description()["mover"]["angle"].as<float>( 0.0f ), -80.0f, 0.0f );
	EXPECT_EQ( prop.description()["mover"]["swing"].as<limen::stl::string>( "" ), limen::stl::string( "fixed" ) );
	EXPECT_NEAR( prop.description()["mover"]["wait"].as<float>( 0.0f ), 3.0f, 0.0f );
	EXPECT_FALSE( prop.description()["mover"]["use"].as<bool>( true ) ); // (32768: no use)
	EXPECT_FALSE( prop.description()["holdable"].as<bool>( true ) );
	EXPECT_FALSE( prop.description().contains( "physics" ) ); // (a prop's: its model's)
})
TEST(SourceClass_AMoveLinearGoesItsDistanceFromItsStartPosition, {
	auto linear = entity( R"({ "classname": "func_movelinear", "movedir": "-90 0 0", "movedistance": 100, "speed": 50, "startposition": 0.5, "StartSound": "plats/elevator_move_loop1.wav" })" );
	EXPECT_TRUE( ::describeClass( linear ) );
	const auto& mover = linear.description()["mover"];
	EXPECT_NEAR( vec( mover["direction"] ).y, 1.0f, 1.0e-6f ); // (pitched up)
	EXPECT_NEAR( mover["distance"].as<float>( 0.0f ), 2.54f, 1.0e-5f );
	EXPECT_NEAR( mover["speed"].as<float>( 0.0f ), 1.27f, 1.0e-5f );
	EXPECT_NEAR( mover["position"].as<float>( 0.0f ), 0.5f, 0.0f );
	EXPECT_FALSE( mover["use"].as<bool>( true ) );
	EXPECT_EQ( mover["sounds"]["closing"].as<limen::stl::string>( "" ), limen::stl::string( "valve://sound/plats/elevator_move_loop1.wav" ) );
})
TEST(SourceClass_AButtonIsUsedOnlyWithItsFlagAndMovesUnlessFlaggedStill, {
	auto toggle = entity( R"({ "classname": "func_button", "movedir": "0 0 0", "spawnflags": 1056, "sounds": 3, "wait": 0 })" );
	const pod::AABB size = ::box( 12, 20, 20 );
	EXPECT_TRUE( ::describeClass( toggle, &size ) );
	const auto& button = toggle.description()["button"];
	EXPECT_TRUE( lists( toggle.description(), "ButtonBehavior" ) && lists( toggle.description(), "MoverBehavior" ) );
	EXPECT_EQ( button["mode"].as<limen::stl::string>( "" ), limen::stl::string( "toggle" ) ); // (32)
	EXPECT_TRUE( button["use"].as<bool>( false ) ); // (1024)
	EXPECT_NEAR( button["wait"].as<float>( 0.0f ), 1.0f, 0.0f ); // (0 is 1)
	EXPECT_EQ( button["sounds"]["press"].as<limen::stl::string>( "" ), limen::stl::string( "script:Buttons.snd3" ) );
	const auto& mover = toggle.description()["mover"];
	EXPECT_NEAR( mover["speed"].as<float>( 0.0f ), 40.0f * 0.0254f, 1.0e-5f ); // (Source's 40)
	EXPECT_NEAR( mover["distance"].as<float>( 0.0f ), 6.0f * 0.0254f, 1.0e-5f ); // (12 along Source's x, less 2, less its lip of 4: Source's)
	auto still = entity( R"({ "classname": "func_button", "spawnflags": 1 })" );
	::describeClass( still, &size );
	auto shallow = entity( R"({ "classname": "func_button", "movedir": "0 0 0" })" );
	const pod::AABB thin = ::box( 6, 20, 20 );
	::describeClass( shallow, &thin );
	EXPECT_FALSE( lists( shallow.description(), "MoverBehavior" ) ); // (6 less 2 less 4: under a unit, it does not move)
	EXPECT_FALSE( lists( still.description(), "MoverBehavior" ) ); // (Don't move)
	EXPECT_FALSE( still.description()["button"]["use"].as<bool>( true ) ); // (no 1024: no use)
	auto deep = entity( R"({ "classname": "func_button", "movedir": "0 0 0", "lip": 2 })" );
	const pod::AABB long_ = ::box( 12, 20, 20 );
	::describeClass( deep, &long_ );
	EXPECT_NEAR( deep.description()["mover"]["distance"].as<float>( 0.0f ), 8.0f * 0.0254f, 1.0e-5f ); // (12 less 2 less 2, along Source's x)
	EXPECT_NEAR( deep.description()["mover"]["wait"].as<float>( 0.0f ), -1.0f, 0.0f ); // (its button brings it back)
})
TEST(SourceClass_ARotatingBrushAndABrushThatIsTurnedOff, {
	auto fan = entity( R"({ "classname": "func_rotating", "maxspeed": 200, "fanfriction": 20, "spawnflags": 27, "message": "ambient/machines/fan.wav" })" );
	EXPECT_TRUE( ::describeClass( fan ) );
	const auto& rotator = fan.description()["rotator"];
	EXPECT_TRUE( rotator["on"].as<bool>( false ) && rotator["reverse"].as<bool>( false ) );
	EXPECT_NEAR( vec( rotator["axis"] ).x, -1.0f, 1.0e-6f ); // (8: Source's y)
	EXPECT_NEAR( rotator["spinUp"].as<float>( 0.0f ), 2.5f, 1.0e-5f ); // (16: it speeds up, a fifth a tenth of a second at a friction of a fifth)
	EXPECT_NEAR( rotator["speed"].as<float>( 0.0f ), 200.0f, 0.0f );
	EXPECT_TRUE( lists( fan.description(), "RotatorBehavior" ) && lists( fan.description(), "AudioEmitterBehavior" ) );
	auto brush = entity( R"({ "classname": "func_brush", "StartDisabled": 1, "Solidity": 2 })" );
	EXPECT_TRUE( ::describeClass( brush ) );
	EXPECT_FALSE( brush.description()["brush"]["enabled"].as<bool>( true ) );
	EXPECT_EQ( brush.description()["brush"]["solidity"].as<limen::stl::string>( "" ), limen::stl::string( "always" ) );
	EXPECT_EQ( brush.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "mesh" ) ); // no bounds given: its mesh
	// a faceless one, all nodraw, is its brush model's box; one with faces is its mesh
	auto clip = entity( R"({ "classname": "func_brush" })" );
	const pod::AABB bounds = { { 0, 0, 0 }, { 66, 10, 34 } };
	EXPECT_TRUE( ::describeClass( clip, &bounds ) );
	EXPECT_EQ( clip.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_NEAR( vec( clip.description()["physics"]["center"] ).z, 33.0f * 0.0254f, 1.0e-5f ); // (Source's x)
	EXPECT_NEAR( vec( clip.description()["physics"]["extent"] ).y, 17.0f * 0.0254f, 1.0e-5f ); // (Source's z)
	auto drawn = entity( R"({ "classname": "func_brush" })" );
	limen::graph::ownModel( drawn.import ).nodes.front().mesh = 0;
	::describeClass( drawn, &bounds );
	EXPECT_EQ( drawn.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "mesh" ) );
	auto wall = entity( R"({ "classname": "func_wall_toggle", "spawnflags": 1 })" );
	EXPECT_TRUE( ::describeClass( wall ) );
	EXPECT_FALSE( wall.description()["brush"]["enabled"].as<bool>( true ) );
	auto light = entity( R"({ "classname": "light" })" );
	EXPECT_FALSE( ::describeClass( light ) );
	EXPECT_FALSE( light.description().contains( "behaviors" ) );
})
// logic: a relay's flags, a timer's random bounds and oscillation, a counter's start as a whole number like Source's, a case's values, a start's removal
TEST(SourceClass_LogicEntitiesAreRelaysTimersCountersCasesAndAStart, {
	auto relay = entity( R"({ "classname": "logic_relay", "spawnflags": 3, "StartDisabled": 1 })" );
	EXPECT_TRUE( ::describeClass( relay ) );
	EXPECT_TRUE( lists( relay.description(), "RelayBehavior" ) );
	EXPECT_TRUE( relay.description()["relay"]["once"].as<bool>( false ) ); // (1)
	EXPECT_EQ( relay.description()["relay"]["refire"].as<limen::stl::string>( "" ), limen::stl::string( "fast" ) ); // (2)
	EXPECT_FALSE( relay.description()["relay"]["enabled"].as<bool>( true ) );
	auto waits = entity( R"({ "classname": "logic_relay" })" );
	::describeClass( waits );
	EXPECT_EQ( waits.description()["relay"]["refire"].as<limen::stl::string>( "" ), limen::stl::string( "wait" ) );
	EXPECT_TRUE( waits.description()["relay"]["enabled"].as<bool>( false ) );
	auto timer = entity( R"({ "classname": "logic_timer", "UseRandomTime": 1, "LowerRandomBound": 5, "UpperRandomBound": "30", "spawnflags": 1, "RefireTime": 0 })" );
	EXPECT_TRUE( ::describeClass( timer ) );
	EXPECT_TRUE( lists( timer.description(), "TimerBehavior" ) );
	EXPECT_NEAR( vec2( timer.description()["timer"]["random"] ).x, 5.0f, 0.0f );
	EXPECT_NEAR( vec2( timer.description()["timer"]["random"] ).y, 30.0f, 0.0f );
	EXPECT_TRUE( timer.description()["timer"]["oscillate"].as<bool>( false ) );
	EXPECT_NEAR( timer.description()["timer"]["interval"].as<float>( 0.0f ), 0.01f, 1.0e-6f ); // (Source's least)
	auto plain = entity( R"({ "classname": "logic_timer", "RefireTime": "2.5", "StartDisabled": 1 })" );
	::describeClass( plain );
	EXPECT_NEAR( plain.description()["timer"]["interval"].as<float>( 0.0f ), 2.5f, 0.0f );
	EXPECT_FALSE( plain.description()["timer"].contains( "random" ) );
	EXPECT_FALSE( plain.description()["timer"]["enabled"].as<bool>( true ) );
	auto counter = entity( R"({ "classname": "math_counter", "startvalue": "2.7", "min": 0, "max": "5" })" );
	EXPECT_TRUE( ::describeClass( counter ) );
	EXPECT_TRUE( lists( counter.description(), "CounterBehavior" ) );
	EXPECT_NEAR( counter.description()["counter"]["value"].as<float>( 0.0f ), 2.0f, 0.0f ); // (atoi's)
	EXPECT_NEAR( counter.description()["counter"]["max"].as<float>( 0.0f ), 5.0f, 0.0f );
	auto cases = entity( R"({ "classname": "logic_case", "Case01": "red", "Case03": 3 })" );
	EXPECT_TRUE( ::describeClass( cases ) );
	EXPECT_TRUE( lists( cases.description(), "CaseBehavior" ) );
	const auto& values = cases.description()["case"]["cases"];
	EXPECT_EQ( values.size(), (size_t) 3 );
	EXPECT_EQ( values[0].as<limen::stl::string>( "" ), limen::stl::string( "red" ) );
	EXPECT_EQ( values[1].as<limen::stl::string>( "x" ), limen::stl::string( "" ) ); // none
	EXPECT_EQ( values[2].as<limen::stl::string>( "" ), limen::stl::string( "3" ) );
	auto start = entity( R"({ "classname": "logic_auto", "spawnflags": 1, "globalstate": "gordon_precriminal" })" );
	EXPECT_TRUE( ::describeClass( start ) );
	EXPECT_TRUE( lists( start.description(), "AutoBehavior" ) );
	EXPECT_TRUE( start.description()["auto"]["remove"].as<bool>( false ) );
	EXPECT_EQ( start.description()["auto"]["globalState"].as<limen::stl::string>( "" ), limen::stl::string( "gordon_precriminal" ) );
	auto none = entity( R"({ "classname": "logic_counter" })" ); // (not Source's)
	EXPECT_FALSE( ::describeClass( none ) );
})
// triggers: who from their flags, wait, once, filter; their body their brush model's box, faces or not; their effects' keys; filters; a brush of the
// trigger material that is no other class
TEST(SourceClass_TriggersAreTriggersOfTheirFlagsAndBodiesOfTheirBrushes, {
	const pod::AABB bounds = { { -34, -18, 0 }, { 34, 18, 130 } };
	auto once = entity( R"({ "classname": "trigger_once", "spawnflags": 1, "StartDisabled": 0, "filtername": "barney_filter", "model": "*3" })" );
	EXPECT_TRUE( ::describeClass( once, &bounds ) );
	EXPECT_TRUE( lists( once.description(), "TriggerBehavior" ) );
	const auto& trigger = once.description()["trigger"];
	EXPECT_EQ( trigger["who"].as<int>( 0 ), 1 );
	EXPECT_TRUE( trigger["once"].as<bool>( false ) );
	EXPECT_TRUE( trigger["enabled"].as<bool>( false ) );
	EXPECT_EQ( trigger["filter"].as<limen::stl::string>( "" ), limen::stl::string( "barney_filter" ) );
	const auto& physics = once.description()["physics"];
	EXPECT_EQ( physics["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_EQ( physics["category"].as<limen::stl::string>( "" ), limen::stl::string( "trigger" ) );
	EXPECT_NEAR( physics["mass"].as<float>( -1.0f ), 0.0f, 0.0f );
	const auto extent = vec( physics["extent"] ), center = vec( physics["center"] );
	EXPECT_NEAR( extent.x, 18.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.y, 65.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( extent.z, 34.0f * 0.0254f, 1.0e-5f ); // (Source's y, z, x)
	EXPECT_NEAR( center.y, 65.0f * 0.0254f, 1.0e-5f );
	// a trigger brush without faces and one with them: both their brush model's box
	auto faceless = entity( R"({ "classname": "trigger_multiple", "spawnflags": 2, "wait": 0 })" );
	limen::graph::ownModel( faceless.import ).nodes.front().mesh = -1;
	EXPECT_TRUE( ::describeClass( faceless, &bounds ) );
	EXPECT_EQ( faceless.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_NEAR( vec( faceless.description()["physics"]["extent"] ).y, 65.0f * 0.0254f, 1.0e-5f );
	EXPECT_EQ( faceless.description()["trigger"]["who"].as<int>( 0 ), 2 ); // (npcs)
	EXPECT_NEAR( faceless.description()["trigger"]["wait"].as<float>( 0.0f ), 0.2f, 1.0e-6f ); // (0 is Source's 0.2)
	EXPECT_FALSE( faceless.description()["trigger"].contains( "once" ) );
	auto drawn = entity( R"({ "classname": "trigger_multiple", "spawnflags": 12, "wait": 20, "StartDisabled": 1 })" );
	limen::graph::ownModel( drawn.import ).nodes.front().mesh = 0;
	::describeClass( drawn, &bounds );
	EXPECT_EQ( drawn.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_EQ( drawn.description()["trigger"]["who"].as<int>( 0 ), 8 ); // (pushables and physics: what has a body with mass)
	EXPECT_NEAR( drawn.description()["trigger"]["wait"].as<float>( 0.0f ), 20.0f, 0.0f );
	EXPECT_FALSE( drawn.description()["trigger"]["enabled"].as<bool>( true ) );
	auto old = entity( R"({ "classname": "trigger_once", "spawnflags": 1 })" ); // (an older export's: no bounds, a box of its mesh)
	::describeClass( old );
	EXPECT_EQ( old.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_FALSE( old.description()["physics"].contains( "extent" ) );
	// the effects
	auto hurt = entity( R"({ "classname": "trigger_hurt", "spawnflags": 1, "damage": 25, "damagetype": 32, "damagecap": 100 })" );
	EXPECT_TRUE( ::describeClass( hurt, &bounds ) );
	EXPECT_TRUE( lists( hurt.description(), "TriggerBehavior" ) && lists( hurt.description(), "HurtBehavior" ) );
	EXPECT_NEAR( hurt.description()["hurt"]["damage"].as<float>( 0.0f ), 25.0f, 0.0f );
	EXPECT_EQ( hurt.description()["hurt"]["kind"].as<int>( 0 ), 32 );
	EXPECT_NEAR( hurt.description()["hurt"]["cap"].as<float>( 0.0f ), 100.0f, 0.0f );
	auto push = entity( R"({ "classname": "trigger_push", "spawnflags": 1, "pushdir": "-90 0 0", "speed": 200 })" );
	EXPECT_TRUE( ::describeClass( push, &bounds ) );
	EXPECT_TRUE( lists( push.description(), "PushBehavior" ) );
	EXPECT_NEAR( vec( push.description()["push"]["direction"] ).y, 1.0f, 1.0e-5f ); // (up)
	EXPECT_NEAR( push.description()["push"]["speed"].as<float>( 0.0f ), 200.0f * 0.0254f, 1.0e-5f );
	auto pushed = entity( R"({ "classname": "trigger_push", "spawnflags": 1, "pushdir": "0 90 0", "speed": 0 })" );
	::describeClass( pushed, &bounds );
	EXPECT_NEAR( vec( pushed.description()["push"]["direction"] ).x, -1.0f, 1.0e-5f ); // (Source's +y)
	EXPECT_NEAR( pushed.description()["push"]["speed"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f ); // (0 is Source's 100)
	auto teleport = entity( R"({ "classname": "trigger_teleport", "spawnflags": 33, "target": "dest", "landmark": "mark" })" );
	EXPECT_TRUE( ::describeClass( teleport, &bounds ) );
	EXPECT_TRUE( lists( teleport.description(), "TeleportBehavior" ) );
	EXPECT_EQ( teleport.description()["teleport"]["destination"].as<limen::stl::string>( "" ), limen::stl::string( "dest" ) );
	EXPECT_EQ( teleport.description()["teleport"]["landmark"].as<limen::stl::string>( "" ), limen::stl::string( "mark" ) );
	EXPECT_FALSE( teleport.description()["teleport"]["orient"].as<bool>( true ) ); // (32)
	auto gravity = entity( R"({ "classname": "trigger_gravity", "gravity": 0.5 })" );
	EXPECT_TRUE( ::describeClass( gravity, &bounds ) );
	EXPECT_EQ( gravity.description()["trigger"]["who"].as<int>( 0 ), 1 ); // (the player's, whatever its flags)
	EXPECT_NEAR( gravity.description()["gravity"]["scale"].as<float>( 0.0f ), 0.5f, 0.0f );
	EXPECT_TRUE( gravity.description()["gravity"]["keep"].as<bool>( false ) );
	auto remove = entity( R"({ "classname": "trigger_remove", "spawnflags": 8 })" );
	EXPECT_TRUE( ::describeClass( remove, &bounds ) );
	EXPECT_TRUE( lists( remove.description(), "RemoveBehavior" ) );
	EXPECT_FALSE( remove.description()["remove"]["dynamic"].as<bool>( true ) );
	auto autosave = entity( R"({ "classname": "trigger_autosave" })" );
	EXPECT_TRUE( ::describeClass( autosave, &bounds ) );
	EXPECT_EQ( autosave.description()["trigger"]["who"].as<int>( 0 ), 1 ); // (no flags: the player's, as its own touch takes)
	// filters; Negated is a number: the words Hammer writes are 0
	auto name = entity( R"({ "classname": "filter_activator_name", "filtername": "barney", "Negated": "Allow entities that match criteria" })" );
	EXPECT_TRUE( ::describeClass( name ) );
	EXPECT_TRUE( lists( name.description(), "FilterBehavior" ) );
	EXPECT_EQ( name.description()["filter"]["names"][0].as<limen::stl::string>( "" ), limen::stl::string( "barney" ) );
	EXPECT_FALSE( name.description()["filter"]["negate"].as<bool>( true ) );
	EXPECT_FALSE( name.description().contains( "physics" ) );
	auto kind = entity( R"({ "classname": "filter_activator_class", "filterclass": "npc_zombie", "Negated": 1 })" );
	::describeClass( kind );
	EXPECT_EQ( kind.description()["filter"]["classes"][0].as<limen::stl::string>( "" ), limen::stl::string( "npc_zombie" ) );
	EXPECT_TRUE( kind.description()["filter"]["negate"].as<bool>( false ) );
	auto multi = entity( R"({ "classname": "filter_multi", "Filter01": "a", "Filter03": "c", "FilterType": 1 })" );
	::describeClass( multi );
	EXPECT_EQ( multi.description()["filter"]["members"].size(), (size_t) 2 );
	EXPECT_EQ( multi.description()["filter"]["members"][1].as<limen::stl::string>( "" ), limen::stl::string( "c" ) );
	EXPECT_TRUE( multi.description()["filter"]["any"].as<bool>( false ) );
	// a brush of the trigger material: a Trigger where it is no other class
	auto zone = entity( R"({ "classname": "func_buyzone", "TeamNum": 3 })" );
	EXPECT_FALSE( ::describeClass( zone, &bounds ) );
	EXPECT_TRUE( ::describeClass( zone, &bounds, true ) );
	EXPECT_TRUE( lists( zone.description(), "TriggerBehavior" ) );
	EXPECT_EQ( zone.description()["trigger"]["who"].as<int>( 0 ), 1 );
	EXPECT_EQ( zone.description()["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "trigger" ) );
	auto button = entity( R"({ "classname": "func_button", "spawnflags": 1025 })" );
	EXPECT_TRUE( ::describeClass( button, &bounds, true ) );
	EXPECT_TRUE( lists( button.description(), "ButtonBehavior" ) && !lists( button.description(), "TriggerBehavior" ) ); // (a button)
})

// a train on its track: speed is its start, startspeed its most; one along its corners: its box's centre on them, unnamed ones start by themselves;
// their path nodes: next and alternate as links, speeds, flags and waits (`test SourceClass`)
TEST(SourceClass_TrainsFollowPathsOfNodes, {
	auto train = entity( R"({ "classname": "func_tracktrain", "target": "churchtram_path_bottom", "speed": 0, "startspeed": 40, "height": 16, "wheels": 50, "orientationtype": 1, "spawnflags": 3, "bank": 5, "MoveSound": "d1_town.TramRidingLoop", "StopSound": "d1_town.TramStop" })" );
	const pod::AABB bounds = ::box( 100, 60, 80 );
	EXPECT_TRUE( ::describeClass( train, &bounds ) );
	EXPECT_TRUE( lists( train.description(), "PathFollowerBehavior" ) && lists( train.description(), "AudioEmitterBehavior" ) );
	const auto& follower = train.description()["follower"];
	EXPECT_EQ( follower["mode"].as<limen::stl::string>( "" ), limen::stl::string( "track" ) );
	EXPECT_EQ( follower["first"].as<limen::stl::string>( "" ), limen::stl::string( "churchtram_path_bottom" ) );
	EXPECT_NEAR( follower["speed"].as<float>( 1.0f ), 0.0f, 0.0f ); // (still until told)
	EXPECT_NEAR( follower["max"].as<float>( 0.0f ), 40.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( vec( follower["offset"] ).y, 16.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( follower["wheels"].as<float>( 0.0f ), 50.0f * 0.0254f, 1.0e-5f );
	EXPECT_EQ( follower["facing"].as<limen::stl::string>( "" ), limen::stl::string( "ahead" ) );
	EXPECT_FALSE( follower["pitch"].as<bool>( true ) ); // (1)
	EXPECT_FALSE( follower["driven"].as<bool>( true ) ); // (2: its tracks' speeds)
	EXPECT_FALSE( follower["fixed"].as<bool>( true ) );
	EXPECT_NEAR( follower["bank"].as<float>( 0.0f ), 5.0f, 0.0f );
	EXPECT_EQ( follower["sounds"]["move"].as<limen::stl::string>( "" ), limen::stl::string( "script:d1_town.TramRidingLoop" ) );
	EXPECT_EQ( follower["sounds"]["stop"].as<limen::stl::string>( "" ), limen::stl::string( "script:d1_town.TramStop" ) );
	EXPECT_EQ( train.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_NEAR( train.description()["physics"]["mass"].as<float>( -1.0f ), 0.0f, 0.0f );
	// no startspeed: its speed is its most; facing blended, eased, or not after it is put on; never turned, not solid
	auto fast = entity( R"({ "classname": "func_tracktrain", "speed": -30, "orientationtype": 3, "velocitytype": 2, "spawnflags": 24 })" );
	::describeClass( fast );
	EXPECT_NEAR( fast.description()["follower"]["speed"].as<float>( 0.0f ), -30.0f * 0.0254f, 1.0e-5f ); // (back along its track)
	EXPECT_NEAR( fast.description()["follower"]["max"].as<float>( 0.0f ), 30.0f * 0.0254f, 1.0e-5f );
	EXPECT_NEAR( fast.description()["follower"]["wheels"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f );
	EXPECT_EQ( fast.description()["follower"]["facing"].as<limen::stl::string>( "" ), limen::stl::string( "eased" ) );
	EXPECT_EQ( fast.description()["follower"]["blend"].as<limen::stl::string>( "" ), limen::stl::string( "eased" ) );
	EXPECT_TRUE( fast.description()["follower"]["fixed"].as<bool>( false ) );
	EXPECT_EQ( fast.description()["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	auto none = entity( R"({ "classname": "func_tracktrain", "orientationtype": 0 })" );
	::describeClass( none );
	EXPECT_EQ( none.description()["follower"]["facing"].as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	EXPECT_NEAR( none.description()["follower"]["max"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f );
	// along its corners: starts by itself without a name, its box's centre on them; Source's x, y, z: 10 30 20 off its origin
	const pod::AABB off = { { 0, 20, 0 }, { 20, 40, 40 } };
	auto corners = entity( R"({ "classname": "func_train", "target": "c1", "speed": 50, "noise1": "plats/train_move.wav", "noise2": "plats/train_stop.wav" })" );
	::describeClass( corners, &off );
	const auto& along = corners.description()["follower"];
	EXPECT_EQ( along["mode"].as<limen::stl::string>( "" ), limen::stl::string( "corners" ) );
	EXPECT_NEAR( along["speed"].as<float>( 0.0f ), 50.0f * 0.0254f, 1.0e-5f ); // (no name: it goes)
	EXPECT_NEAR( along["max"].as<float>( 0.0f ), 50.0f * 0.0254f, 1.0e-5f );
	const auto centre = vec( along["offset"] );
	EXPECT_NEAR( centre.x, 30.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( centre.y, -20.0f * 0.0254f, 1.0e-5f ); EXPECT_NEAR( centre.z, -10.0f * 0.0254f, 1.0e-5f ); // (less its centre, the engine's axes)
	EXPECT_EQ( along["sounds"]["move"].as<limen::stl::string>( "" ), limen::stl::string( "valve://sound/plats/train_move.wav" ) );
	auto named = entity( R"({ "classname": "func_train", "targetname": "lift", "target": "c1" })" );
	::describeClass( named );
	EXPECT_NEAR( named.description()["follower"]["speed"].as<float>( 1.0f ), 0.0f, 0.0f ); // (named: when it is told)
	EXPECT_NEAR( named.description()["follower"]["max"].as<float>( 0.0f ), 100.0f * 0.0254f, 1.0e-5f );
	// the nodes
	const auto link = [&]( Entity& from, const char* relation ) -> limen::stl::string {
		const auto& links = from.description()["io"]["links"];
		for ( size_t i = 0; i < links.size(); ++i ) if ( links[i]["relation"].as<limen::stl::string>( "" ) == relation ) return links[i]["target"].as<limen::stl::string>( "" );
		return "";
	};
	auto track = entity( R"({ "classname": "path_track", "target": "b", "altpath": "e", "speed": 200, "spawnflags": 32797, "orientationtype": 2, "angles": "0 90 0" })" );
	EXPECT_TRUE( ::describeClass( track ) );
	EXPECT_TRUE( lists( track.description(), "PathNodeBehavior" ) );
	EXPECT_EQ( link( track, "next" ), limen::stl::string( "b" ) );
	EXPECT_EQ( link( track, "alternate" ), limen::stl::string( "e" ) );
	const auto& node = track.description()["pathNode"];
	EXPECT_NEAR( node["speed"].as<float>( 0.0f ), 200.0f * 0.0254f, 1.0e-5f );
	EXPECT_TRUE( node["disabled"].as<bool>( false ) ); // (1)
	EXPECT_TRUE( node["reverseBranch"].as<bool>( false ) ); // (4)
	EXPECT_TRUE( node["stopControl"].as<bool>( false ) ); // (8)
	EXPECT_TRUE( node["teleport"].as<bool>( false ) ); // (16)
	EXPECT_TRUE( node["alternateTaken"].as<bool>( false ) ); // (0x8000)
	EXPECT_NEAR( vec( node["facing"] ).x, -1.0f, 1.0e-5f ); // (its own angles: Source's +y)
	auto corner = entity( R"({ "classname": "path_corner", "target": "c2", "wait": 3, "speed": 20, "spawnflags": 3 })" );
	::describeClass( corner );
	EXPECT_EQ( link( corner, "next" ), limen::stl::string( "c2" ) );
	EXPECT_EQ( link( corner, "alternate" ), limen::stl::string( "" ) );
	EXPECT_NEAR( corner.description()["pathNode"]["wait"].as<float>( 0.0f ), 3.0f, 0.0f );
	EXPECT_TRUE( corner.description()["pathNode"]["stop"].as<bool>( false ) ); // (1: waits until it is told)
	EXPECT_TRUE( corner.description()["pathNode"]["teleport"].as<bool>( false ) ); // (2)
	EXPECT_FALSE( corner.description()["pathNode"].contains( "disabled" ) );
	auto last = entity( R"({ "classname": "path_track", "targetname": "end" })" );
	::describeClass( last );
	EXPECT_TRUE( last.description()["io"]["links"].empty() );
	EXPECT_FALSE( last.description()["pathNode"].contains( "facing" ) );
})
// a sound script by name, limen::sound's `script:`, resolves to its waves; needs HL2's files
#include <limen/engine/sound/sound.h>
TEST(SourceClass_ASoundScriptIsItsWaves, {
	if ( !limen::vfs::exists( "valve://scripts/game_sounds_manifest.txt" ) ) return;
	limen::sound::Resolved found;
	EXPECT_TRUE( limen::sound::resolve( "script:Buttons.snd3", nullptr, found ) );
	EXPECT_GE( found.waves.size(), (size_t) 1 );
	if ( !found.waves.empty() ) EXPECT_TRUE( found.waves[0].starts_with( "valve://sound/" ) );
	EXPECT_FALSE( limen::sound::resolve( "script:No.Such.Sound", nullptr, found ) );
	// a name Counter-Strike: Source shares with Half-Life 2 is Half-Life 2's (its loose scripts are mounted first): an explosion is explode3-5, not debris
	if ( limen::sound::resolve( "script:BaseExplosionEffect.Sound", nullptr, found ) && !found.waves.empty() ) EXPECT_TRUE( found.waves[0].find( "explode" ) != limen::stl::string::npos );
	// a gun's shot is on the weapon's channel (the next cuts it) and heard whole far off (SNDLVL_GUNFIRE: 140 dB, thousands of metres)
	if ( limen::sound::resolve( "script:Weapon_SMG1.Single", nullptr, found ) ) {
		EXPECT_EQ( found.channel, limen::stl::string( "weapon" ) );
		EXPECT_TRUE( found.reference > 1000.0f );
	}
})
// a switched or patterned light is a LightControl: dark at first by its flag, except a light_dynamic; a style's letters; styles from 32 are its layer;
// any other light is not one (`test SourceClass`)
TEST(SourceClass_ASwitchedOrPatternedLightIsALightControl, {
	auto named = entity( R"({ "classname": "light", "targetname": "lamp", "style": 32, "spawnflags": 1, "defaultstyle": 9 })" );
	EXPECT_TRUE( ::describeClass( named ) );
	const auto& control = named.description()["lightControl"];
	EXPECT_TRUE( lists( named.description(), "LightControlBehavior" ) );
	EXPECT_FALSE( control["on"].as<bool>( true ) );
	EXPECT_EQ( control["layer"].as<int>( -1 ), 32 );
	EXPECT_EQ( control["pattern"].as<limen::stl::string>( "" ), limen::stl::string( "aaaaaaaazzzzzzzz" ) ); // (its default style's)
	auto styled = entity( R"({ "classname": "light_spot", "style": 10 })" );
	EXPECT_TRUE( ::describeClass( styled ) );
	EXPECT_EQ( styled.description()["lightControl"]["pattern"].as<limen::stl::string>( "" ), limen::stl::string( "mmamammmmammamamaaamammma" ) );
	EXPECT_FALSE( styled.description()["lightControl"].contains( "layer" ) ); // (the engine runs styles 1 to 12 in its lightmaps)
	auto patterned = entity( R"({ "classname": "light", "targetname": "x", "style": 33, "pattern": "MAZ" })" );
	::describeClass( patterned );
	EXPECT_EQ( patterned.description()["lightControl"]["pattern"].as<limen::stl::string>( "" ), limen::stl::string( "maz" ) );
	auto dynamic = entity( R"({ "classname": "light_dynamic", "targetname": "d", "spawnflags": 1 })" );
	::describeClass( dynamic );
	EXPECT_TRUE( dynamic.description()["lightControl"]["on"].as<bool>( false ) ); // (its flag 1: it lights no world)
	EXPECT_TRUE( dynamic.description()["light"]["dynamic"].as<bool>( false ) ); // (in no lightmap: it lights the lightmapped world itself)
	auto unnamed = entity( R"({ "classname": "light_dynamic" })" );
	::describeClass( unnamed );
	EXPECT_TRUE( unnamed.description()["light"]["dynamic"].as<bool>( false ) );
	auto plain = entity( R"({ "classname": "light", "style": 0 })" );
	EXPECT_FALSE( ::describeClass( plain ) );
	EXPECT_FALSE( plain.description().contains( "lightControl" ) );
	EXPECT_FALSE( plain.description()["light"]["dynamic"].as<bool>( false ) );
	auto sun = entity( R"({ "classname": "light_environment", "targetname": "sun" })" );
	EXPECT_FALSE( ::describeClass( sun ) ); // (a sun only where it is switched: style 32 and up)
})
// ambient_generic: a file or a sound script, volume a tenth of its health, pitch a hundredth, radius in metres, played from its SourceEntityName; flags:
// everywhere, starts silent, not looped
TEST(SourceClass_AnAmbientGenericIsAnAmbientSound, {
	auto loop = entity( R"({ "classname": "ambient_generic", "message": "d1_town.SmallFireLoop", "health": 5, "pitch": 150, "radius": 1000, "spawnflags": 1, "fadein": 2 })" );
	EXPECT_TRUE( ::describeClass( loop ) );
	const auto& ambient = loop.description()["ambientSound"];
	EXPECT_TRUE( lists( loop.description(), "AmbientSoundBehavior" ) && lists( loop.description(), "AudioEmitterBehavior" ) );
	EXPECT_EQ( ambient["sound"].as<limen::stl::string>( "" ), limen::stl::string( "script:d1_town.SmallFireLoop" ) );
	EXPECT_TRUE( ambient["on"].as<bool>( false ) );
	EXPECT_EQ( ambient["loop"].as<limen::stl::string>( "" ), limen::stl::string( "auto" ) );
	EXPECT_FALSE( ambient["spatial"].as<bool>( true ) );
	EXPECT_NEAR( ambient["volume"].as<float>( 0.0f ), 0.5f, 1.0e-6f );
	EXPECT_NEAR( ambient["pitch"].as<float>( 0.0f ), 1.5f, 1.0e-6f );
	EXPECT_NEAR( ambient["radius"].as<float>( 0.0f ), 25.4f, 1.0e-4f );
	EXPECT_NEAR( vec2( ambient["fade"] ).x, 2.0f, 0.0f );
	EXPECT_NEAR( ambient["volumeUnits"].as<float>( 0.0f ), 0.1f, 1.0e-6f );
	auto once = entity( R"({ "classname": "ambient_generic", "message": "ambient/office/coinslot1.wav", "spawnflags": 48 })" );
	::describeClass( once );
	EXPECT_EQ( once.description()["ambientSound"]["sound"].as<limen::stl::string>( "" ), limen::stl::string( "valve://sound/ambient/office/coinslot1.wav" ) );
	EXPECT_EQ( once.description()["ambientSound"]["loop"].as<limen::stl::string>( "" ), limen::stl::string( "no" ) );
	EXPECT_FALSE( once.description()["ambientSound"]["on"].as<bool>( true ) );
	auto looped = entity( R"({ "classname": "ambient_generic", "message": "ambient/tones/projector.wav", "spawnflags": 0 })" );
	::describeClass( looped );
	EXPECT_TRUE( looped.description()["ambientSound"]["on"].as<bool>( false ) );
	EXPECT_NEAR( looped.description()["ambientSound"]["volume"].as<float>( 0.0f ), 1.0f, 1.0e-6f ); // no health key: 10
	EXPECT_EQ( looped.description()["ambientSound"]["from"].as<limen::stl::string>( "" ), limen::stl::string() );
	// one with a SourceEntityName plays from that one (testchmb_a_00's radio music, going where the radio is carried)
	auto radio = entity( R"({ "classname": "ambient_generic", "message": "Portal.room1_Radio", "SourceEntityName": "radio", "radius": 145 })" );
	::describeClass( radio );
	EXPECT_EQ( radio.description()["ambientSound"]["from"].as<limen::stl::string>( "" ), limen::stl::string( "radio" ) );
})
// func_breakable: Health and a Breakable, its material's sound, its flags, its brush's body; flags 1: only by Break, 0x200: the first impact, 0x400: no impacts
// a prop_physics with a health key breaks too, one without is no Breakable
TEST(SourceClass_ABreakableIsHealthAndABreakable, {
	auto window = entity( R"({ "classname": "func_breakable", "health": 15, "material": 0, "physdamagescale": 0.5, "spawnflags": 512 })" );
	const pod::AABB size = ::box( 4, 64, 64 );
	EXPECT_TRUE( ::describeClass( window, &size ) );
	EXPECT_TRUE( lists( window.description(), "HealthBehavior" ) && lists( window.description(), "BreakableBehavior" ) && lists( window.description(), "AudioEmitterBehavior" ) );
	EXPECT_NEAR( window.description()["health"]["health"].as<float>( 0.0f ), 15.0f, 0.0f );
	EXPECT_TRUE( window.description()["breakable"]["impact"].as<bool>( false ) );
	EXPECT_TRUE( window.description()["breakable"]["immediate"].as<bool>( false ) );
	EXPECT_NEAR( window.description()["breakable"]["scale"].as<float>( 0.0f ), 0.5f, 0.0f );
	EXPECT_EQ( window.description()["breakable"]["sound"].as<limen::stl::string>( "" ), limen::stl::string( "script:Breakable.Glass" ) );
	EXPECT_EQ( window.description()["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "static" ) );
	EXPECT_TRUE( window.description()["physics"]["see through"].as<bool>( false ) ); // (glass: NPCs see through it)
	auto board = entity( R"({ "classname": "func_breakable", "health": 1, "material": 1, "spawnflags": 1 })" );
	::describeClass( board );
	EXPECT_NEAR( board.description()["health"]["health"].as<float>( 1.0f ), 0.0f, 0.0f ); // (only its Break)
	EXPECT_FALSE( board.description()["breakable"]["impact"].as<bool>( true ) );
	EXPECT_EQ( board.description()["breakable"]["sound"].as<limen::stl::string>( "" ), limen::stl::string( "script:Breakable.Crate" ) );
	EXPECT_FALSE( board.description()["physics"]["see through"].as<bool>( false ) );
	auto unbreakable = entity( R"({ "classname": "func_breakable", "material": 7 })" );
	::describeClass( unbreakable );
	EXPECT_FALSE( unbreakable.description()["breakable"].contains( "sound" ) ); // (unbreakable glass: none)
	EXPECT_TRUE( unbreakable.description()["physics"]["see through"].as<bool>( false ) );
	auto crate = entity( R"({ "classname": "prop_physics", "model": "models/props_junk/wood_crate001a.mdl", "health": 10, "physdamagescale": 0.1 })" );
	EXPECT_TRUE( ::describeClass( crate ) );
	EXPECT_TRUE( lists( crate.description(), "BreakableBehavior" ) );
	EXPECT_NEAR( crate.description()["breakable"]["scale"].as<float>( 0.0f ), 0.1f, 1.0e-6f );
	EXPECT_FALSE( crate.description().contains( "physics" ) ); // (a prop's: its model's)
	auto prop = entity( R"({ "classname": "prop_physics", "model": "models/props_junk/x.mdl" })" );
	EXPECT_FALSE( ::describeClass( prop ) );
})
// the rest of an entity's description at import: name, outputs and hammerid as I/O, a prop's body, models of their own for a dynamic prop and a hostage,
// brush bodies, the 3D sky, the sky camera, a spot's cone, a sun's light and facing (`test SourceClass`)
TEST(SourceClass_TheRestOfAnEntitysDescriptionIsWrittenAtImport, {
	limen::graph::ImportContext import;
	limen::stl::vector<ext::valve::Entity> keyed;
	limen::stl::unordered_map<int32_t, ext::json::Value> views;
	const auto add = [&]( const char* keys ) -> int32_t { auto& node = limen::graph::ownModel( import ).nodes.emplace_back(); keyed.emplace_back( ::keysOf( keys ) ); limen::graph::builderOf( import, node ).name( keyed.back().text( "classname" ) ); return (int32_t) import.model->nodes.size() - 1; };
	const auto descriptionOf = [&]( int32_t i ) -> ext::json::Value& { auto fresh = ::viewOf( limen::graph::builderOf( import, import.model->nodes[i] ).draft() ); auto& view = views[i]; if ( view != fresh ) view = fresh; return view; };
	const auto describe = [&]( int32_t i ) { ext::valve::describeEntity( import, i, keyed[i] ); };
	// its I/O
	const auto track = add( R"({ "classname": "path_track", "targetname": 7, "hammerid": 1234, "target": "next", "connections": [ { "output": "OnPass", "target": "relay", "input": "Trigger", "parameter": "", "delay": 0.5, "times": 1 } ] })" );
	ext::valve::describeClass( import, import.model->nodes[track], keyed[track] );
	describe( track );
	EXPECT_EQ( descriptionOf( track )["io"]["name"].as<limen::stl::string>( "" ), limen::stl::string( "7" ) ); // (a number is a name too)
	EXPECT_EQ( descriptionOf( track )["id"].as<limen::stl::string>( "" ), limen::stl::string( "1234" ) );
	const auto links = limen::io::linksOf( descriptionOf( track )["io"]["links"] );
	EXPECT_EQ( links.size(), (size_t) 2 ); // (its classes' `next`, then its output)
	if ( links.size() == 2 ) { EXPECT_EQ( links[0].relation, limen::stl::string( "next" ) ); EXPECT_EQ( links[1].relation, limen::stl::string( "OnPass" ) ); EXPECT_NEAR( links[1].delay, 0.5f, 0.0f ); EXPECT_EQ( links[1].times, 1 ); }
	describe( track );
	EXPECT_EQ( limen::io::linksOf( descriptionOf( track )["io"]["links"] ).size(), (size_t) 2 ); // (again: the same)
	// a prop's body: its model's mass, moved only as a prop_physics, held when light; static where its motion is off or in the sky
	limen::graph::ownModel( import ).meshes = { "models/crate.mdl", "models/table.mdl" };
	const auto crate = add( R"({ "classname": "prop_physics", "model": "models/crate.mdl" })" ); limen::graph::ownModel( import ).nodes[crate].mesh = 0;
	const auto table = add( R"({ "classname": "prop_physics_multiplayer", "model": "models/table.mdl", "massScale": 2 })" ); limen::graph::ownModel( import ).nodes[table].mesh = 1;
	const auto still = add( R"({ "classname": "prop_physics", "model": "models/crate.mdl", "spawnflags": 8 })" ); limen::graph::ownModel( import ).nodes[still].mesh = 0;
	const auto sky = add( R"({ "classname": "prop_physics", "model": "models/crate.mdl", "skyboxed": true })" ); limen::graph::ownModel( import ).nodes[sky].mesh = 0;
	const auto stand = add( R"({ "classname": "prop_static", "model": "models/table.mdl" })" ); limen::graph::ownModel( import ).nodes[stand].mesh = 1;
	for ( auto i : { crate, still, sky } ) { keyed[i].model.mass = 20.0f; keyed[i].model.read = true; } // (as their model was read)
	keyed[crate].model.carryAngles = { 15, 180, 0 }; // (a car battery's preferred_carryangles: it faces the player, tipped back)
	for ( auto i : { table, stand } ) { keyed[i].model.mass = 50.0f; keyed[i].model.read = true; }
	for ( auto i : { crate, table, still, sky, stand } ) describe( i );
	EXPECT_EQ( descriptionOf( crate )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "obb" ) );
	EXPECT_EQ( descriptionOf( crate )["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "dynamic" ) );
	EXPECT_NEAR( descriptionOf( crate )["physics"]["mass"].as<float>( 0.0f ), 20.0f, 0.0f );
	EXPECT_TRUE( descriptionOf( crate )["holdable"].as<bool>( false ) );
	EXPECT_NEAR( descriptionOf( table )["physics"]["mass"].as<float>( 0.0f ), 100.0f, 0.0f );
	EXPECT_FALSE( descriptionOf( table )["holdable"].as<bool>( true ) ); // (heavier than one is held)
	{
		const auto& turn = descriptionOf( crate )["carried"]["turn"];
		const auto want = limen::quaternion::euler( 15.0f * 3.14159265f / 180.0f, -3.14159265f, 0.0f );
		EXPECT_TRUE( turn.is_array() && turn.size() == 4 );
		if ( turn.is_array() && turn.size() == 4 ) for ( size_t i = 0; i < 4; ++i ) EXPECT_NEAR( turn[i].as<float>( 0.0f ), want[i], 1.0e-5f );
		EXPECT_TRUE( descriptionOf( table )["carried"]["turn"].is_null() ); // (none: its own as taken)
	}
	// motion disabled: its mass kept, held still until EnableMotion (the player's use takes nothing held still)
	EXPECT_EQ( descriptionOf( still )["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "dynamic" ) );
	EXPECT_NEAR( descriptionOf( still )["physics"]["mass"].as<float>( 0.0f ), 20.0f, 0.0f );
	EXPECT_TRUE( descriptionOf( still )["physics"]["still"].as<bool>( false ) );
	EXPECT_NEAR( descriptionOf( sky )["physics"]["mass"].as<float>( 1.0f ), 0.0f, 0.0f );
	EXPECT_TRUE( descriptionOf( sky )["sky"].as<bool>( false ) );
	EXPECT_EQ( descriptionOf( stand )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "mesh" ) );
	EXPECT_FALSE( descriptionOf( stand )["holdable"].as<bool>( true ) ); // (what does not move is not held)
	EXPECT_FALSE( descriptionOf( sky )["holdable"].as<bool>( true ) );
	// a dynamic prop the map neither plays nor reskins: its one solid, still, where its model has one; none without (Portal's doors are their brushes')
	// or where it is not solid, nor a static prop not solid
	limen::graph::ownModel( import ).colliders = { limen::graph::colliderNameOf( "models/table.mdl" ) };
	const auto bed = add( R"({ "classname": "prop_dynamic", "model": "models/table.mdl" })" ); limen::graph::ownModel( import ).nodes[bed].mesh = 1;
	const auto leaf = add( R"({ "classname": "prop_dynamic", "model": "models/crate.mdl" })" ); limen::graph::ownModel( import ).nodes[leaf].mesh = 0;
	const auto ghost = add( R"({ "classname": "prop_dynamic", "model": "models/table.mdl", "solid": 0 })" ); limen::graph::ownModel( import ).nodes[ghost].mesh = 1;
	const auto mist = add( R"({ "classname": "prop_static", "model": "models/table.mdl", "solid": 0 })" ); limen::graph::ownModel( import ).nodes[mist].mesh = 1; // (a static prop's m_Solid 0)
	for ( auto i : { bed, leaf, ghost, mist } ) describe( i );
	EXPECT_EQ( descriptionOf( bed )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "hull" ) );
	EXPECT_NEAR( descriptionOf( bed )["physics"]["mass"].as<float>( 1.0f ), 0.0f, 0.0f );
	EXPECT_FALSE( descriptionOf( bed )["holdable"].as<bool>( true ) );
	EXPECT_EQ( descriptionOf( leaf )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	EXPECT_EQ( descriptionOf( ghost )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	EXPECT_EQ( descriptionOf( mist )["physics"]["type"].as<limen::stl::string>( "" ), limen::stl::string( "none" ) );
	// models of their own: a dynamic prop's sequence, body and skin; a hostage, one of four by its index
	const auto anim = add( R"({ "classname": "prop_dynamic", "model": "models/fan.mdl", "DefaultAnim": "spin", "body": 1, "skin": 2 })" );
	const auto hostage = add( R"({ "classname": "hostage_entity" })" );
	describe( anim ); describe( anim );
	describe( hostage );
	EXPECT_EQ( descriptionOf( anim )["imports"].size(), (size_t) 1 );
	EXPECT_TRUE( descriptionOf( anim )["imports"][0].as<limen::stl::string>( "" ).ends_with( "animated.json" ) );
	EXPECT_TRUE( limen::graph::builderOf( import, anim ).draft().graphed() );
	EXPECT_EQ( descriptionOf( anim )["assets"][0].as<limen::stl::string>( "" ), limen::stl::string( "valve://models/fan.mdl" ) );
	EXPECT_EQ( descriptionOf( anim )["graph"]["key"].as<limen::stl::string>( "" ), limen::stl::string( "models/fan.mdl#body1skin2#spin" ) ); // by what shapes its model: props alike share it
	EXPECT_EQ( descriptionOf( anim )["graph"]["animations"]["animation"].as<limen::stl::string>( "" ), limen::stl::string( "spin" ) );
	EXPECT_EQ( descriptionOf( anim )["graph"]["valve"]["body"].as<int>( 0 ), 1 );
	EXPECT_EQ( descriptionOf( anim )["graph"]["valve"]["skin"].as<int>( 0 ), 2 );
	EXPECT_FALSE( descriptionOf( anim ).contains( "physics" ) );
	EXPECT_TRUE( descriptionOf( hostage )["imports"][0].as<limen::stl::string>( "" ).ends_with( "hostage.json" ) );
	EXPECT_EQ( descriptionOf( hostage )["assets"][0].as<limen::stl::string>( "" ), FMT_FORMAT( "valve://models/characters/hostage_0{}.mdl", 1 + hostage % 4 ) );
	// brushes: solid, a volume passed through, a ladder none, a func_lod by its Solid
	const auto wall = add( R"({ "classname": "func_wall" })" ), zone = add( R"({ "classname": "func_buyzone" })" ), ladder = add( R"({ "classname": "func_ladder" })" ), lod = add( R"({ "classname": "func_lod", "Solid": 1 })" );
	for ( auto i : { wall, zone, ladder, lod } ) describe( i );
	EXPECT_EQ( descriptionOf( wall )["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "static" ) );
	EXPECT_EQ( descriptionOf( zone )["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "trigger" ) );
	EXPECT_FALSE( descriptionOf( ladder ).contains( "physics" ) );
	EXPECT_EQ( descriptionOf( lod )["physics"]["category"].as<limen::stl::string>( "" ), limen::stl::string( "trigger" ) );
	// the sky's camera
	const auto camera = add( R"({ "classname": "sky_camera", "scale": 32 })" );
	describe( camera );
	EXPECT_TRUE( lists( descriptionOf( camera ), "SkyCameraBehavior" ) );
	EXPECT_NEAR( descriptionOf( camera )["skyCamera"]["scale"].as<float>( 0.0f ), 32.0f, 0.0f );
	// a spot's cone; the first sun's light, later suns dark; each faces by its angles; a pitch key replaces their pitch, negated
	const auto spot = add( R"({ "classname": "light_spot", "_cone": 60, "_inner_cone": 70, "_exponent": 2, "angles": "0 90 0", "pitch": -90 })" );
	const auto sun = add( R"({ "classname": "light_environment", "_light": "255 128 0 400", "SunSpreadAngle": 5, "angles": "0 0 0", "pitch": -45 })" );
	const auto second = add( R"({ "classname": "light_environment", "_light": "255 255 255 200" })" );
	for ( auto i : { spot, sun, second } ) describe( i );
	const auto lit = [&]( int32_t i, const char* name, auto& out ) { return limen::description::read( { &limen::graph::builderOf( import, import.model->nodes[i] ).draft() }, name, out ); };
	limen::LightBehavior::Type type = limen::LightBehavior::NONE;
	float outer = 0.0f, inner = 0.0f, exponent = 0.0f, power = -1.0f, spread = 0.0f;
	pod::Vector3f color = {};
	EXPECT_TRUE( lit( spot, "light.type", type ) && type == limen::LightBehavior::SPOT );
	EXPECT_TRUE( lit( spot, "light.cone.outer", outer ) && lit( spot, "light.cone.inner", inner ) && lit( spot, "light.cone.exponent", exponent ) );
	EXPECT_NEAR( outer, 60.0f, 0.0f );
	EXPECT_NEAR( inner, 60.0f, 0.0f ); // (no wider than its outer)
	EXPECT_NEAR( exponent, 2.0f, 0.0f );
	const auto down = limen::quaternion::rotate( limen::graph::localOf( import, spot ).orientation, pod::Vector3f{ 0, 0, 1 } );
	EXPECT_NEAR( down.y, -1.0f, 1.0e-4f ); // (its pitch of -90: down)
	EXPECT_TRUE( lit( sun, "light.type", type ) && type == limen::LightBehavior::DIRECTIONAL );
	EXPECT_TRUE( lit( sun, "light.power", power ) && lit( sun, "light.color", color ) && lit( sun, "light.spread", spread ) );
	EXPECT_NEAR( power, 400.0f / 255.0f, 1.0e-5f );
	EXPECT_NEAR( color.y, std::pow( 128.0f / 255.0f, 2.2f ), 1.0e-5f );
	EXPECT_NEAR( spread, 5.0f, 0.0f );
	EXPECT_TRUE( lit( second, "light.power", power ) );
	EXPECT_NEAR( power, 0.0f, 0.0f ); // (not the first: dark)
})
// a dynamic prop the map plays clips on or shows other skins of (what its I/O sends it): the engine's AnimatedBehavior; one with clips its model of its own
// with all of them and the skins it shows, one with only skins the world's meshes (`test SourceClass_AProp`)
TEST(SourceClass_APropTheMapPlaysOrReskinsIsAnimated, {
	limen::graph::ImportContext import;
	limen::stl::vector<ext::valve::Entity> keyed;
	limen::stl::unordered_map<int32_t, ext::json::Value> views;
	const auto add = [&]( const char* keys ) -> int32_t { auto& node = limen::graph::ownModel( import ).nodes.emplace_back(); keyed.emplace_back( ::keysOf( keys ) ); limen::graph::builderOf( import, node ).name( keyed.back().text( "classname" ) ); return (int32_t) import.model->nodes.size() - 1; };
	const auto descriptionOf = [&]( int32_t i ) -> ext::json::Value& { auto fresh = ::viewOf( limen::graph::builderOf( import, import.model->nodes[i] ).draft() ); auto& view = views[i]; if ( view != fresh ) view = fresh; return view; };
	const auto door = add( R"({ "classname": "prop_dynamic", "targetname": "Door", "model": "models/door.mdl" })" );
	const auto sign = add( R"({ "classname": "prop_dynamic", "targetname": "sign_00", "model": "models/sign.mdl", "skin": 1 })" );
	const auto still = add( R"({ "classname": "prop_dynamic", "targetname": "still", "model": "models/sign.mdl" })" );
	add( R"({ "classname": "logic_relay", "connections": [
		{ "output": "OnTrigger", "target": "door", "input": "SetAnimation", "parameter": "open", "delay": 0, "times": -1 },
		{ "output": "OnTrigger", "target": "door", "input": "SetDefaultAnimation", "parameter": "", "delay": 0, "times": -1 },
		{ "output": "OnTrigger", "target": "door", "input": "SetDefaultAnimation", "parameter": "idle_closed", "delay": 1, "times": -1 },
		{ "output": "OnTrigger", "target": "sign_*", "input": "Skin", "parameter": "3", "delay": 0, "times": -1 },
		{ "output": "OnTrigger", "target": "sign_*", "input": "Skin", "parameter": "4", "delay": 0.2, "times": -1 } ] })" );
	ext::valve::gatherInputs( keyed );
	for ( auto i : { door, sign, still } ) ext::valve::describeEntity( import, i, keyed[i] );
	EXPECT_TRUE( ext::valve::clipsOf( keyed[door] ) == ( limen::stl::vector<limen::stl::string>{ "open", "idle_closed" } ) );
	EXPECT_TRUE( ext::valve::skinsOf( keyed[sign] ) == ( limen::stl::vector<int32_t>{ 1, 3, 4 } ) );
	// the door: its model of its own with its clips, played by I/O
	EXPECT_TRUE( descriptionOf( door )["imports"][0].as<limen::stl::string>( "" ).ends_with( "animated.json" ) );
	EXPECT_EQ( descriptionOf( door )["graph"]["key"].as<limen::stl::string>( "" ), limen::stl::string( "models/door.mdl#open#idle_closed" ) );
	EXPECT_EQ( descriptionOf( door )["graph"]["valve"]["sequences"].size(), (size_t) 2 );
	EXPECT_TRUE( lists( descriptionOf( door ), "AnimatedBehavior" ) );
	// the sign: the world's meshes, its skins by index, its own drawn first
	EXPECT_FALSE( descriptionOf( sign ).contains( "imports" ) );
	EXPECT_TRUE( lists( descriptionOf( sign ), "AnimatedBehavior" ) );
	const auto& skins = descriptionOf( sign )["animated"]["skins"];
	EXPECT_EQ( skins.size(), (size_t) 5 );
	EXPECT_EQ( skins[3].as<limen::stl::string>( "" ), limen::stl::string( "models/sign.mdl#body0skin3" ) );
	EXPECT_EQ( skins[0].as<limen::stl::string>( "x" ), limen::stl::string( "" ) );
	EXPECT_EQ( descriptionOf( sign )["animated"]["skin"].as<int>( 0 ), 1 );
	// what the map does nothing to: as it was
	EXPECT_FALSE( lists( descriptionOf( still ), "AnimatedBehavior" ) );
})

// an entity under itself by its parentname, directly or through a loop, stays under the map with the rest of the loop below it; each is reached from
// the root; a child keeps its map placement under its parent, one under another too (`test SourceParent`)
TEST(SourceParent_AnEntityUnderItselfByItsParentnameStaysUnderTheMap, {
	limen::graph::ImportContext import;
	limen::stl::unordered_map<int32_t, limen::stl::string> parentnames;
	limen::stl::unordered_map<limen::stl::string, size_t> targets;
	const auto add = [&]( const char* name, const char* parentname, float x ) -> int32_t {
		auto& model = limen::graph::ownModel( import );
		const int32_t index = (int32_t) model.nodes.size();
		model.nodes.emplace_back();
		model.root.children.emplace_back( index );
		limen::graph::builderOf( import, index ).name( name ).position( pod::Vector3f{ x, 0, 0 } );
		targets[name] = (size_t) index;
		if ( parentname[0] ) parentnames[index] = parentname;
		return index;
	};
	const auto self = add( "self", "self", 1 ); // (its own)
	const auto first = add( "first", "second", 2 ), second = add( "second", "first", 3 ); // (round through each other)
	const auto base = add( "base", "", 4 ), lamp = add( "lamp", "base", 5 );
	// a door that starts open, put 2 along from where the map put it: its leaf starts as far along, where the map put it under it
	const auto door = add( "door", "", 10 ), leaf = add( "leaf", "door", 11 );
	limen::graph::builderOf( import, door ).position( pod::Vector3f{ 12, 0, 0 } );
	// under one under another: about where its parent is in the map (Portal's gun on its turning pedestal on the door it sinks with)
	const auto pedestal = add( "pedestal", "", 20 ), turner = add( "turner", "pedestal", 21 ), gun = add( "gun", "turner", 23 );
	limen::stl::unordered_map<int32_t, pod::Transform<>> placed;
	placed[door].position = { 10, 0, 0 };
	ext::valve::parentEntities( import, parentnames, targets, placed );
	const auto& model = *import.model;
	const auto under = [&]( int32_t parent, int32_t child ) { const auto& children = parent < 0 ? model.root.children : model.nodes[parent].children; return std::find( children.begin(), children.end(), child ) != children.end(); };
	EXPECT_TRUE( under( -1, self ) && !under( self, self ) );
	EXPECT_TRUE( under( -1, first ) && under( first, second ) && !under( -1, second ) && !under( second, first ) ); // (broken where it was found first)
	EXPECT_TRUE( under( base, lamp ) && !under( -1, lamp ) );
	EXPECT_NEAR( limen::graph::localOf( import, lamp ).position.x, 1.0f, 1.0e-5f ); // (where it was in the map, under its base)
	EXPECT_NEAR( limen::graph::localOf( import, leaf ).position.x, 1.0f, 1.0e-5f ); // (at 13 with its door)
	EXPECT_TRUE( under( pedestal, turner ) && under( turner, gun ) );
	EXPECT_NEAR( limen::graph::localOf( import, gun ).position.x, 2.0f, 1.0e-5f );
	// each is reached from the root, so each gets an entity
	limen::graph::describe( import );
	limen::Object root;
	auto& instance = root.getComponent<limen::graph::Instance>();
	instance.model = import.model;
	instance.hold.home = &limen::graph::holderOf( import );
	instance.hold.alive = limen::graph::ofHolder<limen::graph::Resources>( import ).mutex;
	for ( auto index : import.model->root.children ) limen::graph::makeSubtree( root, index, root );
	for ( int32_t index = 0; index < (int32_t) import.model->nodes.size(); ++index ) EXPECT_TRUE( limen::graph::entityOf( root, index ) != NULL );
	limen::stl::vector<limen::Object*> spawned;
	for ( int32_t index = 0; index < (int32_t) import.model->nodes.size(); ++index ) if ( auto* entity = limen::graph::entityOf( root, index ) ) spawned.emplace_back( entity );
	for ( auto* entity : spawned ) if ( entity->hasParent() ) entity->getParent().removeChild( *entity );
	for ( auto* entity : spawned ) delete entity;
})
// a template's entities placed about it where they are in the map, one under another of its own as well, each with its parent's name; its trigger
// made again, a drawn brush entity with its brush model as a graph of its own read from the map (`test SourceTemplate`)
TEST(SourceTemplate_ItsEntitiesAreWhereTheMapHasThemWithTheirParentsAndBrushes, {
	limen::graph::ImportContext import;
	limen::graph::ownModel( import ).uri = "valve://maps/zz.bsp";
	limen::stl::vector<ext::valve::Entity> keyed;
	limen::stl::unordered_map<int32_t, limen::stl::string> parentnames;
	limen::stl::unordered_map<limen::stl::string, size_t> targets;
	const auto add = [&]( const char* keys, float x, float y ) -> int32_t {
		auto& model = limen::graph::ownModel( import );
		const int32_t index = (int32_t) model.nodes.size();
		model.nodes.emplace_back();
		model.root.children.emplace_back( index );
		keyed.emplace_back( ::keysOf( keys ) );
		limen::graph::builderOf( import, index ).name( keyed.back().text( "classname" ) ).position( pod::Vector3f{ x, y, 0 } );
		targets[keyed.back().text( "targetname" )] = (size_t) index;
		if ( !keyed.back().text( "parentname" ).empty() ) parentnames[index] = keyed.back().text( "parentname" );
		return index;
	};
	const auto made = add( R"({ "classname": "point_template", "targetname": "maker", "Template01": "ball", "Template02": "housing", "Template03": "trap", "Template04": "door" })", 100, 0 );
	add( R"({ "classname": "info_target", "targetname": "ball", "parentname": "housing" })", 101, 2 );
	add( R"({ "classname": "info_target", "targetname": "housing" })", 101, 0 );
	add( R"({ "classname": "trigger_multiple", "targetname": "trap", "model": "*1" })", 102, 0 );
	const auto door = add( R"({ "classname": "func_brush", "targetname": "door", "model": "*3" })", 103, 0 );
	limen::graph::ownModel( import ).nodes[door].mesh = 0;
	ext::valve::parentEntities( import, parentnames, targets, {} );
	ext::valve::gatherTemplates( import, keyed );
	const auto view = ::viewOf( limen::graph::builderOf( import, import.model->nodes[made] ).draft() );
	const auto& entities = view["template"]["entities"];
	const auto& parents = view["template"]["parents"];
	EXPECT_EQ( entities.size(), (size_t) 4 );
	EXPECT_EQ( parents.size(), (size_t) 4 );
	if ( entities.size() != 4 || parents.size() != 4 ) return;
	// the ball where the map has it, about the template, though it is under its housing in the map
	EXPECT_NEAR( entities[0]["transform"]["position"][0].as<float>( 0.0f ), 1.0f, 1.0e-5f );
	EXPECT_NEAR( entities[0]["transform"]["position"][1].as<float>( 0.0f ), 2.0f, 1.0e-5f );
	EXPECT_EQ( parents[0].as<limen::stl::string>( "" ), limen::stl::string( "housing" ) );
	EXPECT_EQ( parents[1].as<limen::stl::string>( "x" ), limen::stl::string( "" ) );
	// the trigger made again as it is; the drawn brush with its brush model of the map
	EXPECT_NEAR( entities[2]["transform"]["position"][0].as<float>( 0.0f ), 2.0f, 1.0e-5f );
	EXPECT_EQ( entities[3]["metadata"]["graph"]["valve"]["brush"].as<int>( 0 ), 3 );
	EXPECT_EQ( entities[3]["metadata"]["graph"]["key"].as<limen::stl::string>( "" ), limen::stl::string( "valve://maps/zz.bsp#brush3" ) );
})
// a vmt's proxies: an AnimatedTexture over $basetexture plays its VTF's frames as images of their own at its rate, a TextureScroll over its transform scrolls it;
// one over another texture is not its
TEST(ValveMaterial_AnAnimatedTextureProxyPlaysTheBaseTexturesFramesAndAScrollMovesIt, {
	ext::valve::Vmt vmt;
	EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt(
"LightmappedGeneric"
{
	"$basetexture" "decals/slide"
	"Proxies"
	{
		"AnimatedTexture" { "animatedTextureVar" "$texture2" "animatedTextureFrameRate" "3" }
		"AnimatedTexture" { "animatedTextureVar" "$basetexture" "animatedTextureFrameNumVar" "$frame" "animatedTextureFrameRate" "4" }
		"TextureScroll" { "texturescrollvar" "$basetexturetransform" "texturescrollrate" "0.5" "texturescrollangle" "90" }
	}
}
)vmt" ) );
	EXPECT_EQ( vmt.text( "proxies/animatedtexture2/animatedtexturevar" ), limen::stl::string( "$basetexture" ) );
	limen::graph::ImportContext import;
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	pod::Image image;
	limen::stl::vector<uint8_t> pixels;
	for ( uint8_t frame = 0; frame < 3; ++frame ) for ( size_t i = 0; i < 2 * 2 * 4; ++i ) pixels.emplace_back( (uint8_t) ( frame * 100 ) );
	limen::image::load( image, pixels.data(), { 2, 2 }, 8, 4 );
	image.pixels = pixels;
	image.layers = 3; // as loadVtf leaves a VTF of frames
	limen::stl::vector<limen::graph::TextureAnimation> animations;
	impl::animateTexture( import, resources, vmt, "plaster/slide", image, animations );
	EXPECT_EQ( animations.size(), size_t(1) );
	if ( animations.size() != 1 ) return;
	const auto& animation = animations[0];
	EXPECT_TRUE( animation.frames.size() == 3 && animation.frames[0] == "plaster/slide" && animation.frames[2] == "plaster/slide@frame2" );
	EXPECT_NEAR( animation.seconds, 0.25f, 1.0e-6f );
	EXPECT_NEAR( animation.scroll.x, 0.0f, 1.0e-5f );
	EXPECT_NEAR( animation.scroll.y, 0.5f, 1.0e-5f );
	EXPECT_TRUE( image.layers == 1 && image.pixels.size() == 2 * 2 * 4 ); // its own the first frame
	EXPECT_TRUE( resources.images.map.count( "plaster/slide@frame2" ) && resources.images.map.at( "plaster/slide@frame2" ).data.pixels[0] == 200 );
	EXPECT_TRUE( std::find( import.model->images.begin(), import.model->images.end(), "plaster/slide@frame1" ) != import.model->images.end() );
	// no proxy, no animation; its frames left as they are
	ext::valve::Vmt plain;
	EXPECT_TRUE( ext::valve::parseVmt( plain, "\"LightmappedGeneric\" { \"$basetexture\" \"a\" }" ) );
	image.layers = 3;
	impl::animateTexture( import, resources, plain, "a", image, animations );
	EXPECT_EQ( animations.size(), size_t(1) );
	EXPECT_EQ( image.layers, size_t(3) );
})
#endif

// the engine's nav and Gui skins read Source's formats through the readers this registers, by extension: a map's .nav, a game's .res scheme
TEST(Valve_TheEnginesNavAndSkinsReadSourcesFormatsThroughTheReadersItRegisters, {
	limen::nav::Mesh mesh;
	limen::stl::string error;
	EXPECT_FALSE( limen::nav::read( "zz/none.zznav", mesh, error ) ); // no reader for it
	EXPECT_FALSE( error.empty() );
	EXPECT_TRUE( limen::gui::readScheme( "zz/none.zzscheme" ).is_null() );
	for ( const char* map : { "valve://maps/cs_office.nav", "valve://maps/gm_construct.nav" } ) {
		limen::stl::vector<uint8_t> bytes;
		limen::nav::Mesh direct;
		if ( !limen::io::readAsBuffer( bytes, map ) || !ext::valve::loadNav( bytes, direct, error ) ) continue;
		limen::nav::Mesh read;
		EXPECT_TRUE( limen::nav::read( map, read, error ) );
		EXPECT_EQ( read.areas.size(), direct.areas.size() );
		break;
	}
	const limen::stl::string scheme = "Half-Life 2/hl2/resource/sourcescheme.res";
	const auto direct = ext::valve::loadScheme( scheme );
	if ( direct.is_object() ) EXPECT_TRUE( limen::gui::readScheme( scheme ) == direct );
})

// a Source import's own settings are its table's, `graph.valve.*` (limen::graph::registerImporterSettings): read from a graph's
// description, the older forms of `valve.animations` (a name or a list) its sequences
TEST(Valve_ItsImportSettingsAreItsOwnTablesUnderGraph, {
	const auto of = []( const char* text ) {
		ext::json::Value keys, graph; ext::json::decode( graph, limen::stl::string( text ) ); keys["graph"] = graph;
		const auto layer = limen::description::fromKeys( keys );
		ext::valve::Import read;
		limen::description::load( { layer.get() }, limen::graph::importerTableOf<ext::valve::Import>(), &read );
		return read;
	};
	const auto read = of( R"({ "valve": { "lod": 2, "scale": 0.5, "body": 1, "skin": 3, "chunks": { "triangles": 100, "metres": 8 } } })" );
	EXPECT_TRUE( read.lod == 2 && read.body == 1 && read.skin == 3 );
	EXPECT_NEAR( read.scale, 0.5f, 1.0e-6f );
	EXPECT_TRUE( read.chunkTriangles == 100u );
	EXPECT_TRUE( limen::property::isUnset( of( R"({})" ).scale ) ); // the game's
	EXPECT_TRUE( of( R"({ "valve": { "animations": true } })" ).animations );
	EXPECT_TRUE( of( R"({ "valve": { "animations": "idle" } })" ).sequences == limen::stl::vector<limen::stl::string>{ "idle" } );
	const auto listed = of( R"({ "valve": { "animations": [ "walk", "run" ] } })" );
	EXPECT_TRUE( !listed.animations && listed.sequences.size() == 2 && listed.sequences[1] == "run" );
	EXPECT_TRUE( limen::graph::isImporterTable( &limen::graph::importerTableOf<ext::valve::Import>() ) );
})

#if LIMEN_USE_VALVE
#include <limen/engine/asset/asset.h>
#include <limen/utils/image/image.h>
// the loaders its library registers: Source's textures and materials as images, maps as graphs (they go as it closes)
TEST(Valve_ItsFilesAreReadAsTheKindsItsReadersRead, {
	EXPECT_TRUE( limen::asset::loaderOf( "materials/a.vtf", TYPE_HASH(pod::Image) ) != NULL );
	EXPECT_TRUE( limen::asset::loaderOf( "materials/a.vmt", TYPE_HASH(pod::Image) ) != NULL );
	EXPECT_TRUE( limen::asset::loaderOf( "maps/a.bsp", TYPE_HASH(limen::graph::Staged) ) != NULL );
})
// (when Half-Life 2's textures are mounted)
TEST_WHEN(Valve_ASourceMaterialIsReadAloneAsItsAlbedo, limen::asset::exists( "valve://materials/brick/brickwall001a.vmt" ), {
	const limen::stl::string uri = "valve://materials/brick/brickwall001a.vmt";
	const bool had = limen::asset::has( uri );
	auto* image = limen::asset::load<pod::Image>( uri );
	EXPECT_TRUE( image != NULL );
	if ( image ) { EXPECT_GT( image->size.x, 0u ); EXPECT_GT( image->pixels.size(), size_t(0) ); }
	if ( !had ) limen::asset::remove( uri );
})

// a sentence is its words one after another (a metrocop's "on1 blockisholdingcohesive off1"): a group's sentences found, each one wave of them, about
// as long as the file says it lasts; a name it does not have, or another extension than .wav, is none
TEST(Sentences_ASentenceIsItsWordsOneAfterAnother, {
	if ( !limen::vfs::exists( "valve://scripts/sentences.txt" ) || !limen::vfs::exists( "valve://sound/npc/metropolice/vo/on1.wav" ) ) return;
	const auto idle = ext::valve::sentencesOf( "METROPOLICE_IDLE" );
	EXPECT_GE( idle.size(), size_t( 2 ) );
	EXPECT_TRUE( ext::valve::sentencesOf( "ZZ_NO_SUCH_GROUP" ).empty() );
	pod::PCM pcm;
	EXPECT_TRUE( limen::audio::decode( "valve-sentence://METROPOLICE_IDLE0@1.wav", pcm ) );
	EXPECT_EQ( pcm.channels, 1 );
	EXPECT_GT( pcm.sampleRate, 0 );
	if ( pcm.sampleRate && !idle.empty() ) {
		const float seconds = (float) pcm.samples.size() / pcm.sampleRate;
		EXPECT_GT( seconds, 0.5f );
		EXPECT_LT( seconds, idle[0].length + 4.0f );
	}
	EXPECT_FALSE( limen::vfs::exists( "valve-sentence://METROPOLICE_IDLE0@1.ogg" ) );
	EXPECT_FALSE( limen::vfs::exists( "valve-sentence://ZZ_NO_SUCH_SENTENCE.wav" ) );
})
#endif

// a point_viewcontrol under a prop, sent to one of the prop's attachments (Portal's waking body's eyes): a viewpoint fixed to that attachment's bone,
// at its place and turn on it, holding the player (flag 4); none sent: where it is (`test SourceClass_AViewControl`)
TEST(SourceClass_AViewControlSeesFromTheAttachmentItIsSentTo, {
	if ( !limen::vfs::exists( "valve://models/blackin.mdl" ) ) return;
	limen::graph::ImportContext import;
	limen::stl::vector<ext::valve::Entity> keyed;
	const auto add = [&]( const char* keys ) -> int32_t { auto& node = limen::graph::ownModel( import ).nodes.emplace_back(); keyed.emplace_back( ::keysOf( keys ) ); limen::graph::builderOf( import, node ).name( keyed.back().text( "classname" ) ); return (int32_t) import.model->nodes.size() - 1; };
	add( R"({ "classname": "prop_dynamic", "targetname": "blackout", "model": "models/blackin.mdl" })" );
	const auto eyes = add( R"({ "classname": "point_viewcontrol", "targetname": "blackout_viewcontroller", "parentname": "blackout", "spawnflags": "28" })" );
	const auto still = add( R"({ "classname": "point_viewcontrol", "targetname": "plain", "spawnflags": "0" })" );
	add( R"({ "classname": "logic_auto", "connections": [
		{ "output": "OnMapSpawn", "target": "blackout_viewcontroller", "input": "Enable", "parameter": "", "delay": 0, "times": -1 },
		{ "output": "OnMapSpawn", "target": "blackout_viewcontroller", "input": "SetParentAttachment", "parameter": "vehicle_driver_eyes", "delay": 0, "times": -1 } ] })" );
	ext::valve::gatherInputs( keyed );
	EXPECT_EQ( keyed[eyes].parentModel, limen::stl::string( "models/blackin.mdl" ) );
	for ( auto i : { eyes, still } ) ext::valve::describeClass( import, import.model->nodes[i], keyed[i], NULL, false );
	const auto viewOf = [&]( int32_t i ) { return ::viewOf( limen::graph::builderOf( import, import.model->nodes[i] ).draft() ); };
	auto seen = viewOf( eyes );
	EXPECT_TRUE( lists( seen, "ViewpointBehavior" ) );
	EXPECT_TRUE( seen["viewpoint"]["holds"].as<bool>( false ) );
	EXPECT_EQ( seen["viewpoint"]["node"].as<limen::stl::string>( "" ), limen::stl::string( "Blackout.view" ) );
	auto plain = viewOf( still );
	EXPECT_TRUE( lists( plain, "ViewpointBehavior" ) );
	EXPECT_FALSE( plain["viewpoint"]["holds"].as<bool>( true ) );
	EXPECT_TRUE( plain["viewpoint"]["node"].is_null() );
})

// a scripted_sequence is a cue for the NPC it names: its way there (walk, and turned as it faces), its action played to each of its script events
// (OnScriptEvent01 fired as it comes), OnBeginSequence and OnEndSequence about it, the next script begun as it ends; the cop given the clips scripts
// play on it; an aiscripted_schedule walks its NPC along its path (`test SourceClass_AScripted`)
TEST(SourceClass_AScriptedSequenceIsACueForTheNpcItNames, {
	if ( !limen::vfs::exists( "valve://models/police.mdl" ) ) return;
	limen::graph::ImportContext import;
	limen::stl::vector<ext::valve::Entity> keyed;
	const auto add = [&]( const char* keys ) -> int32_t { auto& node = limen::graph::ownModel( import ).nodes.emplace_back(); keyed.emplace_back( ::keysOf( keys ) ); limen::graph::builderOf( import, node ).name( keyed.back().text( "classname" ) ); return (int32_t) import.model->nodes.size() - 1; };
	const auto cop = add( R"({ "classname": "npc_metropolice", "targetname": "cupcop" })" );
	const auto script = add( R"({ "classname": "scripted_sequence", "targetname": "ss_cop_ItemKnockOff", "m_iszEntity": "cupcop", "m_fMoveTo": "1", "m_iszPlay": "itemhit", "spawnflags": "96", "m_iszNextScript": "zz_next" })" );
	add( R"({ "classname": "path_corner", "targetname": "zz_a", "target": "zz_b" })" );
	add( R"({ "classname": "path_corner", "targetname": "zz_b", "target": "zz_a" })" );
	const auto schedule = add( R"({ "classname": "aiscripted_schedule", "targetname": "zz_walk", "m_iszEntity": "cupcop", "schedule": "4", "goalent": "zz_a" })" );
	ext::valve::gatherInputs( keyed );
	EXPECT_TRUE( keyed[cop].scripted == limen::stl::vector<limen::stl::string>{ "itemhit" } );
	EXPECT_EQ( keyed[script].actorModel, limen::stl::string( "models/police.mdl" ) );
	for ( auto i : { script, schedule } ) ext::valve::describeClass( import, import.model->nodes[i], keyed[i], NULL, false );
	auto cue = ::viewOf( limen::graph::builderOf( import, import.model->nodes[script] ).draft() );
	EXPECT_TRUE( lists( cue, "CueBehavior" ) );
	EXPECT_EQ( cue["cue"]["who"].as<limen::stl::string>( "" ), limen::stl::string( "cupcop" ) );
	limen::stl::vector<limen::stl::string> steps;
	for ( auto& s : cue["cue"]["scene"]["steps"] ) steps.emplace_back( s["kind"].as<limen::stl::string>( "" ) + ( s["what"].as<limen::stl::string>( "" ).empty() ? "" : " " + s["what"].as<limen::stl::string>( "" ) ) );
	EXPECT_EQ( limen::string::join( steps, "," ), limen::stl::string( "goto !cue,align !cue,cue OnBeginSequence,play itemhit,cue OnScriptEvent01,wait,cue OnEndSequence" ) );
	EXPECT_NEAR( cue["cue"]["scene"]["priority"].as<float>( 0.0f ), 90.0f, 1.0e-6f );
	bool next = false;
	for ( const auto& link : keyed[script].outputs ) next = next || ( link.relation == "OnEndSequence" && link.target == "zz_next" && link.input == "BeginSequence" );
	EXPECT_TRUE( next );
	auto walk = ::viewOf( limen::graph::builderOf( import, import.model->nodes[schedule] ).draft() );
	steps.clear();
	for ( auto& s : walk["cue"]["scene"]["steps"] ) steps.emplace_back( s["kind"].as<limen::stl::string>( "" ) + " " + s["what"].as<limen::stl::string>( "" ) );
	EXPECT_EQ( limen::string::join( steps, "," ), limen::stl::string( "goto zz_a,goto zz_b,cue OnScheduleDone" ) );
})

// an NPC maker with a DestinationGroup makes at its places by its criteria, none while the player sees it with flag 128, its OnSpawnNPC its
// OnEntitySpawned; an info_npc_spawn_destination is a spawn place (`test SourceClass_AnNpcMaker`)
TEST(SourceClass_AnNpcMakerMakesAtItsDestinations, {
	auto maker = entity( R"({ "classname": "npc_template_maker", "TemplateName": "zz_cit", "DestinationGroup": "zz_exit", "CriterionVisibility": 1, "CriterionDistance": 2,
		"spawnflags": 160, "MaxLiveChildren": 2, "connections": [ { "output": "OnSpawnNPC", "target": "zz_busy", "input": "ForceThisNPCToLeave", "parameter": "", "delay": 0, "times": -1 } ] })" );
	EXPECT_TRUE( ::describeClass( maker ) );
	auto& made = maker.description();
	EXPECT_TRUE( lists( made, "MakerBehavior" ) );
	EXPECT_EQ( made["maker"]["places"].as<limen::stl::string>( "" ), limen::stl::string( "zz_exit" ) );
	EXPECT_EQ( made["maker"]["sight"].as<limen::stl::string>( "" ), limen::stl::string( "unseen" ) );
	EXPECT_EQ( made["maker"]["choose"].as<limen::stl::string>( "" ), limen::stl::string( "any" ) );
	EXPECT_TRUE( made["maker"]["hidden"].as<bool>( false ) );
	EXPECT_EQ( made["maker"]["count"].as<uint32_t>( 1u ), 0u ); // (flag 32: no end)
	EXPECT_TRUE( maker.keys.outputs.size() == 1 && maker.keys.outputs[0].relation == "OnEntitySpawned" );
	auto place = entity( R"({ "classname": "info_npc_spawn_destination", "targetname": "zz_exit", "ReuseDelay": 3, "RenameNPC": "zz_named" })" );
	EXPECT_TRUE( ::describeClass( place ) );
	EXPECT_TRUE( lists( place.description(), "SpawnPlaceBehavior" ) );
	EXPECT_NEAR( place.description()["spawnPlace"]["reuse"].as<float>( 0.0f ), 3.0f, 1.0e-6f );
	EXPECT_EQ( place.description()["spawnPlace"]["rename"].as<limen::stl::string>( "" ), limen::stl::string( "zz_named" ) );
})

// an act busy hint is a busy spot (its actbusy.txt entry's clips: ACT_BUSY_STAND's activity, LeanWall_Left_B's sequence), an ai_goal_actbusy a busy
// goal for its actor, who is given the clips the map's hints play (`test SourceClass_AnActBusy`)
TEST(SourceClass_AnActBusyHintIsASpotAndItsGoalSetsItsActorBusy, {
	if ( !limen::vfs::exists( "valve://scripts/actbusy.txt" ) ) return;
	limen::graph::ImportContext import;
	limen::stl::vector<ext::valve::Entity> keyed;
	const auto add = [&]( const char* keys ) -> int32_t { auto& node = limen::graph::ownModel( import ).nodes.emplace_back(); keyed.emplace_back( ::keysOf( keys ) ); limen::graph::builderOf( import, node ).name( keyed.back().text( "classname" ) ); return (int32_t) import.model->nodes.size() - 1; };
	const auto cop = add( R"({ "classname": "npc_metropolice", "targetname": "zz_plaza" })" );
	const auto stand = add( R"({ "classname": "info_node_hint", "hintactivity": "ACT_BUSY_STAND" })" );
	const auto lean = add( R"({ "classname": "info_node_hint", "hintactivity": "LeanWall_Left_B" })" );
	const auto plain = add( R"({ "classname": "info_node_hint", "hinttype": "2" })" );
	const auto out = add( R"({ "classname": "info_node_hint", "hinttype": "903" })" );
	const auto goal = add( R"({ "classname": "ai_goal_actbusy", "actor": "zz_plaza", "busysearchrange": "512", "StartActive": "1" })" );
	ext::valve::gatherInputs( keyed );
	for ( const char* name : { "ACT_BUSY_STAND", "leanwall_left_b_idle", "leanwall_left_b_exit" } ) EXPECT_TRUE( std::find( keyed[cop].scripted.begin(), keyed[cop].scripted.end(), limen::stl::string( name ) ) != keyed[cop].scripted.end() );
	for ( auto i : { stand, lean, plain, out, goal } ) ext::valve::describeClass( import, import.model->nodes[i], keyed[i], NULL, false );
	const auto viewOf = [&]( int32_t i ) { return ::viewOf( limen::graph::builderOf( import, import.model->nodes[i] ).draft() ); };
	auto leaning = viewOf( lean );
	EXPECT_TRUE( lists( leaning, "BusySpotBehavior" ) );
	limen::stl::vector<limen::stl::string> steps;
	for ( auto& s : leaning["busySpot"]["scene"]["steps"] ) steps.emplace_back( s["kind"].as<limen::stl::string>( "" ) + " " + s["what"].as<limen::stl::string>( "" ) );
	EXPECT_EQ( limen::string::join( steps, "," ), limen::stl::string( "goto !cue,align !cue,loop leanwall_left_b_idle,play leanwall_left_b_exit" ) );
	auto standing = viewOf( stand );
	EXPECT_TRUE( lists( standing, "BusySpotBehavior" ) );
	EXPECT_NEAR( standing["busySpot"]["time"][1].as<float>( 0.0f ), 20.0f, 1.0e-4f ); // (ACT_BUSY_STAND's max_time)
	EXPECT_FALSE( lists( viewOf( plain ), "BusySpotBehavior" ) );
	EXPECT_TRUE( viewOf( out )["busySpot"]["exit"].as<bool>( false ) ); // (an exit hint: a way out)
	auto busy = viewOf( goal );
	EXPECT_TRUE( lists( busy, "BusyBehavior" ) );
	EXPECT_EQ( busy["busy"]["who"].as<limen::stl::string>( "" ), limen::stl::string( "zz_plaza" ) );
	EXPECT_TRUE( busy["busy"]["start"].as<bool>( false ) );
})
