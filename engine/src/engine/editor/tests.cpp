#include <limen/engine/editor/editor.h>
#include <limen/utils/tests/tests.h>

// an orbit from a camera's eye and forward gives that camera back, unrolled (`test Editor`)
TEST(Editor_AnOrbitRoundTripsItsCamera, {
	const pod::Vector3f eye = { 1, 2, 3 };
	const pod::Vector3f forwards[] = { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 0, -1 }, { 0.3f, -0.8f, -0.5f }, { -1, 0.5f, 0.2f } };
	for ( auto forward : forwards ) {
		forward = limen::vector::normalize( forward );
		const auto orbit = limen::editor::orbitOf( eye, forward, 4.0f );
		const auto transform = limen::editor::transformOf( orbit );
		const auto axes = limen::transform::axes( transform );
		EXPECT_NEAR( axes.forward.x, forward.x, 1.0e-4f ); EXPECT_NEAR( axes.forward.y, forward.y, 1.0e-4f ); EXPECT_NEAR( axes.forward.z, forward.z, 1.0e-4f );
		EXPECT_NEAR( transform.position.x, eye.x, 1.0e-4f ); EXPECT_NEAR( transform.position.y, eye.y, 1.0e-4f ); EXPECT_NEAR( transform.position.z, eye.z, 1.0e-4f );
		EXPECT_NEAR( axes.right.y, 0.0f, 1.0e-4f ); // level
		EXPECT_GT( axes.up.y, 0.0f ); // and not upside down
	}
})

#if !LIMEN_ENV_DREAMCAST // (the editor's writing of JSON files, patch.cpp, is the PC's)
// a value is dumped on one line as the scene files write it, floats as floats (`test Editor`)
TEST(Editor_ADumpIsOneLineWithFloatsAsWritten, {
	ext::json::Value value;
	ext::json::decode( value, limen::stl::string( "{ \"position\": [ 0, 12.5, 2 ] }" ) );
	EXPECT_EQ( limen::editor::dump( value ), limen::stl::string( "{ \"position\": [ 0, 12.5, 2 ] }" ) );
	ext::json::Value third; third = 0.3f;
	EXPECT_EQ( limen::editor::dump( third ), limen::stl::string( "0.3" ) );
})
#endif

// pitch, yaw and roll give back the rotation they came from (`test Editor`)
TEST(Editor_EulerAnglesGiveBackTheRotation, {
	const float D = 3.14159265f / 180.0f;
	const pod::Vector3f angles[] = { { 0, 0, 0 }, { 30 * D, 0, 0 }, { 0, 45 * D, 0 }, { 0, 0, 20 * D }, { -60 * D, 135 * D, 10 * D }, { 80 * D, -170 * D, -45 * D } };
	for ( const auto& angle : angles ) {
		const auto back = limen::editor::eulerOf( limen::editor::orientationOf( angle ) );
		EXPECT_NEAR( back.x, angle.x, 1.0e-4f ); EXPECT_NEAR( back.y, angle.y, 1.0e-4f ); EXPECT_NEAR( back.z, angle.z, 1.0e-4f );
	}
	// and turned as the camera turns
	const limen::editor::Orbit orbit = { {}, 40 * D, -25 * D, 3 };
	const auto camera = limen::editor::transformOf( orbit ).orientation;
	const auto fromEuler = limen::editor::orientationOf( { -25 * D, 40 * D, 0 } );
	EXPECT_NEAR( std::fabs( limen::vector::dot( pod::Vector4f{ camera.x, camera.y, camera.z, camera.w }, pod::Vector4f{ fromEuler.x, fromEuler.y, fromEuler.z, fromEuler.w } ) ), 1.0f, 1.0e-4f );
})

#if !LIMEN_ENV_DREAMCAST
// patchChanges edits a text by its JSON's changes: members changed, added or erased in place, objects recursed into, arrays value by value; comments and
// layout kept, nothing touched where nothing changed (`test Editor`)
TEST(Editor_ATextIsPatchedByItsJsonChanges, {
	const limen::stl::string text = "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\" } }\n\t}\n}";
	// the text after `change` to its parsed JSON
	const auto applyChange = []( const limen::stl::string& text, const std::function<void( ext::json::Value& )>& change ) {
		ext::json::Value before;
		ext::json::decode( before, text );
		auto after = before;
		change( after );
		auto out = text;
		EXPECT_TRUE( limen::editor::patchChanges( out, before, after ) );
		return out;
	};
	const auto without = []( ext::json::Value& object, const char* key ) { object.erase( key ); };
	// unchanged, floats equal to how they are written included: byte for byte
	EXPECT_EQ( applyChange( text, []( ext::json::Value& json ) {} ), text );
	EXPECT_EQ( applyChange( text, []( ext::json::Value& json ) { json["metadata"]["light"]["range"] = 0.3f; json["metadata"]["light"]["power"] = 6.0f; } ), text );
	// a scalar in place
	EXPECT_EQ( applyChange( text, []( ext::json::Value& json ) { json["metadata"]["light"]["power"] = 8; } ),
		limen::stl::string( "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 8, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\" } }\n\t}\n}" ) );
	// nested, a key with spaces
	EXPECT_EQ( applyChange( text, []( ext::json::Value& json ) { json["metadata"]["graph"]["renderer"]["cull mode"] = "front"; } ),
		limen::stl::string( "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"front\" } }\n\t}\n}" ) );
	// added after the object's last member, in its layout
	EXPECT_EQ( applyChange( text, []( ext::json::Value& json ) { json["metadata"]["graph"]["renderer"]["flip textures"] = true; json["type"] = "Object"; } ),
		limen::stl::string( "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\", \"flip textures\": true } }\n\t},\n\t\"type\": \"Object\"\n}" ) );
	// erased with its comma, and its line when alone on it
	EXPECT_EQ( applyChange( text, [&]( ext::json::Value& json ) { without( json, "name" ); without( json["metadata"]["light"], "range" ); } ),
		limen::stl::string( "{\n\t// a light\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\" } }\n\t}\n}" ) );
	// an array changed value by value in place, see Editor_AnArraysValuesArePatchedWhereTheyAre
	const limen::stl::string assetList = "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t\"./b.json\"\n\t]\n}";
	EXPECT_EQ( applyChange( assetList, []( ext::json::Value& json ) { json["assets"][1] = "./c.json"; } ), limen::stl::string( "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t\"./c.json\"\n\t]\n}" ) );
	// a text that is not `before` is left as it was
	ext::json::Value before, after;
	ext::json::decode( before, limen::stl::string( R"({ "name": "Lamp", "gone": 1 })" ) );
	ext::json::decode( after, limen::stl::string( R"({ "name": "Lamp" })" ) );
	auto out = text;
	EXPECT_FALSE( limen::editor::patchChanges( out, before, after ) );
	EXPECT_EQ( out, text );
})

// an array changes value by value in place: one replaced, one erased with its comma and its line, one appended, kept values' comments kept; added entries
// by ID go one per line where the parent spans lines (`test Editor`)
TEST_WHEN(Editor_AnArraysValuesArePatchedWhereTheyAre, limen::unit_test::writable(), {
	const auto applyChange = []( const limen::stl::string& text, const std::function<void( ext::json::Value& )>& change ) {
		ext::json::Value before;
		ext::json::decode( before, text );
		auto after = before;
		change( after );
		auto out = text;
		EXPECT_TRUE( limen::editor::patchChanges( out, before, after ) );
		return out;
	};
	const limen::stl::string assetList = "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t{ \"filename\": \"./b.json\", \"delay\": 2 }, // the second\n\t\t\"./c.json\"\n\t],\n\t\"position\": [ 0, 12, 2 ]\n}";
	EXPECT_EQ( applyChange( assetList, []( ext::json::Value& json ) { json["assets"][1]["filename"] = "./d.json"; json["position"][1] = 11; } ),
		limen::stl::string( "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t{ \"delay\": 2, \"filename\": \"./d.json\" }, // the second\n\t\t\"./c.json\"\n\t],\n\t\"position\": [ 0, 11, 2 ]\n}" ) ); // an object written whole has sorted keys
	EXPECT_EQ( applyChange( assetList, []( ext::json::Value& json ) { json["assets"].erase( 1 ); json["assets"].emplace_back( "./e.json" ); } ),
		limen::stl::string( "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t\"./c.json\",\n\t\t\"./e.json\"\n\t],\n\t\"position\": [ 0, 12, 2 ]\n}" ) ); // its comment goes with it
	// nothing in common: written whole
	EXPECT_EQ( applyChange( assetList, []( ext::json::Value& json ) { json["assets"] = ext::json::array(); json["assets"].emplace_back( "./z.json" ); } ),
		limen::stl::string( "{\n\t\"assets\": [ \"./z.json\" ],\n\t\"position\": [ 0, 12, 2 ]\n}" ) );
	const auto entries = []( ext::json::Value& json ) { json["entities"]["1"]["name"] = "Lamp"; json["entities"]["2"]["name"] = "Shade"; };
	EXPECT_EQ( applyChange( "{\n\t\"name\": \"room\"\n}", entries ), limen::stl::string( "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Lamp\" },\n\t\t\"2\": { \"name\": \"Shade\" }\n\t}\n}" ) );
	EXPECT_EQ( applyChange( "{ \"name\": \"room\" }", entries ), limen::stl::string( "{ \"name\": \"room\", \"entities\": { \"1\": { \"name\": \"Lamp\" }, \"2\": { \"name\": \"Shade\" } } }" ) );
})
#endif

#if LIMEN_USE_IMGUI
#include <limen/engine/scene/scene.h>
#include <limen/engine/scene/behavior.h>
#include <limen/engine/asset/pack.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#endif
#include <limen/engine/object/object.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/property/property.h>
#include <limen/engine/property/declared.h>
#include <limen/engine/description/description.h>
#include "../region/world/behavior.h"
#include <limen/engine/light/behavior.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/engine/mapper/geom.h>
#include <limen/engine/gui/panel.h>
#include <limen/engine/settings/settings.h>
#include <limen/engine/object/behavior.h>
#include <limen/utils/image/image.h>
#include <filesystem>
#include <cmath>

namespace {
	size_t benches = 0;
	// the editor open on a one-lamp graph under the scene: light.json's, a spot without shadows since a point light ignores its turn; the graph's file and,
	// while the bench lives, the scene's file are in user://tmp, so saves land there
	struct Bench {
		// a folder of its own: its nodes' IDs are under owner.json's, so another bench's edits and history never match
		const limen::stl::string folder = FMT_FORMAT( "user://tmp/editor_test/{}/", ++::benches );
		limen::Object* owner = NULL; // the graph instance's root
		limen::graph::ImportContext import; // the model's node descriptions, as an importer gives them
		limen::stl::string sceneFile, sceneRoot;
		bool closesEditor = false;
		bool hadPlayer = false; // none: one a map entered here spawned goes with the bench
		explicit Bench( const char* ownerText = "{\n\t\"name\": \"bench\"\n}\n" ) { // owner.json, the graph's file
			std::filesystem::remove_all( limen::vfs::resolveBase( folder ).c_str() );
			limen::vfs::mkdir( folder );
			write( "owner.json", ownerText );
			auto& scene = limen::scene::current();
			hadPlayer = scene.findByName( "Player" ) != NULL;
			auto& system = scene.getComponent<limen::ObjectBehavior::State>().system;
			sceneFile = system.filename;
			sceneRoot = system.root;
			system.filename = folder + "scene.json";
			system.root = folder; // files the scene lists or creates resolve here

			owner = new limen::Object;
			scene.addChild( *owner );
			owner->setName( "zz editor bench" );
			owner->initialize();
			owner->getComponent<limen::ObjectBehavior::State>().system.filename = folder + "owner.json";
			// its instance by hand: holder, token, model
			auto& instance = owner->getComponent<limen::graph::Instance>();
			auto& holder = limen::graph::holderOf( import );
			instance.hold.home = &holder;
			instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
			limen::graph::tokenOf( *owner ); // it releases only its own
			{
				auto& model = limen::graph::ownModel( import );
				model.uri = folder + "bench";
				model.root.children = { 0 };
				limen::graph::builderOf( import, model.nodes.emplace_back() ).name( "lamp" ).prefab( "/light.json" );
			}
			redescribe();
			// the node's delta as its file gives it
			ext::json::Value file;
			auto& light = file["metadata"]["graph"]["nodes"]["n0"]["metadata"]["light"];
			light["type"] = "spot";
			light["shadows"] = false;
			light["cascades"].emplace_back( 1 ); // a list
			light["cascades"].emplace_back( 2 );
			auto& origin = owner->getComponent<limen::description::Origin>();
			origin.description = limen::description::load( folder + "owner.json" ); // placed whole: its ID is its file, its nodes' IDs its graph's
			origin.fromFile = true;
			origin.own.emplace_back( std::make_shared<const limen::description::Description>( limen::description::fromJson( file ) ) );
			origin.over.emplace_back( origin.own.back().get() );
			limen::graph::makeSubtree( *owner, 0, *owner );
			if ( lamp() ) lamp()->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );

			closesEditor = !limen::editor::editing();
			if ( closesEditor ) limen::console::execute( "editor on" );
		}
		~Bench() {
			if ( closesEditor ) limen::console::execute( "editor off" );
			limen::scene::current().getComponent<limen::ObjectBehavior::State>().system.filename = sceneFile;
			limen::scene::current().getComponent<limen::ObjectBehavior::State>().system.root = sceneRoot;
			owner->queueDeletion();
			if ( auto* player = hadPlayer ? NULL : limen::scene::current().findByName( "Player" ) ) { player->queueDeletion(); limen::scene::current().invalidateGraph(); }
			std::filesystem::remove_all( limen::vfs::resolveBase( folder ).c_str() );
		}
		void write( const limen::stl::string& name, const limen::stl::string& text ) {
			limen::vfs::write( folder + name, text.data(), text.size() );
			limen::description::forget( folder + name ); // a same-named file another test read within the second is stale
		}
		limen::stl::string text( const limen::stl::string& name ) {
			limen::stl::vector<uint8_t> bytes;
			limen::vfs::read( folder + name, bytes );
			return limen::stl::string( bytes.begin(), bytes.end() );
		}
		ext::json::Value read( const limen::stl::string& name ) {
			ext::json::Value json;
			ext::json::decode( json, text( name ) );
			return json;
		}
		// describes nodes added since and points the instance at the model
		void redescribe() {
			limen::graph::describe( import );
			owner->getComponent<limen::graph::Instance>().model = import.model;
		}
		limen::Object& root() { return *owner; }
		limen::Object* lamp() { return limen::graph::entityOf( root(), 0 ); }
		// the node's layered deltas merged, as bytes
		limen::stl::vector<uint8_t> delta() {
			const auto layers = limen::graph::deltasOf( root(), 0 );
			if ( layers.empty() ) return {};
			auto merged = *layers.front();
			for ( size_t i = 1; i < layers.size(); ++i ) limen::description::overlay( merged, *layers[i] );
			return limen::description::toStream( merged );
		}
		// a file under the scene, placed as a listing file would place it
		limen::Object* placeFile( const limen::stl::string& name ) {
			auto& child = limen::scene::current().loadChild( folder + name, false );
			child.getComponent<limen::description::Origin>().fromFile = true;
			child.initialize();
			return &child;
		}
		limen::stl::string run( const limen::stl::string& line ) { return limen::console::execute( "editor " + line ); }
		void select( limen::Object& entity ) { run( FMT_FORMAT( "select {}", entity.uid() ) ); }
		// the node's region away, its entity despawned, and back, respawned from node and delta
		void away() { limen::graph::despawn( root(), 0 ); }
		void back() { limen::graph::spawn( root(), 0 ); }
		bool unsaved() { return run( "" ).find( "unsaved=0 " ) == limen::stl::string::npos; }
		// how many changes a save would write, another test's left over included
		size_t unsavedCount() {
			const auto out = run( "" );
			const auto at = out.find( "unsaved=" );
			return at == limen::stl::string::npos ? 0 : (size_t) std::strtoull( out.c_str() + at + 8, NULL, 10 );
		}
	};
	float powerOf( limen::Object& entity ) { return limen::property::get( entity, "light.power" ).as<float>( -1.0f ); }
	// a root's layer of the editor's node deltas; NULL if it has none
	const limen::description::Description* editLayerOf( const limen::Object& root ) {
		if ( const auto* origin = limen::description::originOf( root ) ) for ( const auto* layer : origin->over ) if ( layer && ( layer->flags & limen::description::Description::EDITS ) ) return layer;
		return NULL;
	}
	pod::Vector3f positionOf( limen::Object& entity ) { return entity.getComponent<pod::Transform<>>().position; }
}

// a node's light edits, a list member included, and its move are what its region respawns it with (`test Editor`)
TEST(Editor_ANodesEditSurvivesItsRegionsRespawn, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const float power = powerOf( *lamp );
	const auto originalDelta = bench.delta();
	EXPECT_NEAR( power, 100.0f, 1.0e-4f ); // light.json's
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.run( "set transform/rotation [ 0, 90, 0 ]" );
	bench.run( "set metadata/light/cascades/1 5" );
	const auto target = lamp->getComponent<pod::Transform<>>().orientation;
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), limen::stl::string( "[ 1, 5 ]" ) );
	EXPECT_TRUE( bench.unsaved() );

	bench.away();
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.back();
	lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	const auto at = positionOf( *lamp );
	EXPECT_NEAR( at.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( at.y, 2.0f, 1.0e-4f ); EXPECT_NEAR( at.z, 3.0f, 1.0e-4f );
	const auto q = lamp->getComponent<pod::Transform<>>().orientation;
	EXPECT_NEAR( std::fabs( q.x * target.x + q.y * target.y + q.z * target.z + q.w * target.w ), 1.0f, 1.0e-4f );
	bench.select( *lamp );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), limen::stl::string( "[ 1, 5 ]" ) ); // the whole list
	EXPECT_TRUE( bench.unsaved() ); // still edited, found again by its node

	// revert restores the loaded state, its delta included
	bench.run( "revert" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), limen::stl::string( "[ 1, 2 ]" ) );
	EXPECT_TRUE( bench.delta() == originalDelta );
	EXPECT_FALSE( bench.unsaved() );
})

// a node's edit follows its ID: with the graph reread in another node order it is saved and undone on that node (`test Editor`)
TEST(Editor_ANodesEditFollowsItsID, {
	Bench bench;
	auto& root = bench.root();
	{
		auto& model = limen::graph::ownModel( bench.import );
		limen::graph::builderOf( bench.import, model.nodes.emplace_back() ).name( "other" ).id( { limen::description::Id::SOURCE, 12 } ); // its importer's ID
		model.root.children.emplace_back( 1 );
	}
	bench.redescribe();
	limen::graph::makeSubtree( root, 1, root );
	auto* lamp = bench.lamp();
	auto* second = limen::graph::entityOf( root, 1 );
	if ( !lamp || !second ) { EXPECT_TRUE( lamp && second ); return; }
	const auto id = limen::graph::idOf( limen::graph::modelOf( root ), 0 );
	const auto from = positionOf( *lamp ), still = positionOf( *second );
	bench.select( *lamp );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	// reread in another order, entities moved with their nodes
	{ auto& nodes = limen::graph::ownModel( root ).nodes; std::swap( nodes[0], nodes[1] ); }
	limen::graph::setEntity( root, 0, second ); limen::graph::setEntity( root, 1, lamp );
	EXPECT_EQ( limen::graph::idOf( limen::graph::modelOf( root ), 1 ), id );
	bench.run( "save" );
	auto file = bench.read( "owner.json" );
	EXPECT_NEAR( file["metadata"]["graph"]["nodes"][id]["transform"]["position"][1].as<float>( 0.0f ), 2.0f, 1.0e-4f );
	EXPECT_FALSE( file["metadata"]["graph"]["nodes"].contains( "12" ) );
	bench.run( "undo" );
	const auto back = positionOf( *lamp ), secondNow = positionOf( *second );
	EXPECT_NEAR( back.x, from.x, 1.0e-4f ); EXPECT_NEAR( back.y, from.y, 1.0e-4f ); EXPECT_NEAR( back.z, from.z, 1.0e-4f );
	EXPECT_NEAR( secondNow.x, still.x, 1.0e-4f ); EXPECT_NEAR( secondNow.y, still.y, 1.0e-4f ); EXPECT_NEAR( secondNow.z, still.z, 1.0e-4f );
})

// edits follow the persistent ID: after a reorder, edit, undo, redo and revert apply to the same node, the other untouched (`test Editor`)
TEST(Editor_ANodesKeySurvivesItsReorder, {
	Bench bench;
	bench.run( "save" ); // drops edits earlier tests left on entities gone since
	auto& root = bench.root();
	{
		auto& model = limen::graph::ownModel( bench.import );
		limen::graph::builderOf( bench.import, model.nodes.emplace_back() ).name( "other" ).prefab( "/light.json" ).id( { limen::description::Id::SOURCE, 12 } );
		model.root.children.emplace_back( 1 );
	}
	bench.redescribe();
	limen::graph::makeSubtree( root, 1, root );
	auto* lamp = bench.lamp();
	auto* second = limen::graph::entityOf( root, 1 );
	if ( !lamp || !second ) { EXPECT_TRUE( lamp && second ); return; }
	second->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	const auto id = limen::description::idOf( *lamp );
	EXPECT_EQ( id, bench.folder + "owner.json#" + limen::graph::idOf( limen::graph::modelOf( root ), 0 ) ); // its root's ID, then its node's
	const float power = powerOf( *lamp ), other = powerOf( *second );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	// reread in another order, entities moved with their nodes
	{ auto& nodes = limen::graph::ownModel( root ).nodes; std::swap( nodes[0], nodes[1] ); }
	limen::graph::setEntity( root, 0, second ); limen::graph::setEntity( root, 1, lamp );
	EXPECT_EQ( limen::description::idOf( *lamp ), id );
	EXPECT_TRUE( bench.unsaved() );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_NEAR( powerOf( *second ), other, 1.0e-4f );
	EXPECT_FALSE( bench.unsaved() );
	bench.run( "redo" );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( powerOf( *second ), other, 1.0e-4f );
	{ const auto* edits = ::editLayerOf( root ); EXPECT_TRUE( edits && edits->delta( limen::description::Id::of( limen::description::split( id ).second ) ) ); } // its delta in its root's editor layer by its node's ID
	bench.select( *lamp );
	bench.run( "revert" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_FALSE( bench.unsaved() );
})

// two roots placed from files of their own loading one model: each one's nodes have IDs under its root's, so an edit, its undo and its save are its
// root's alone (`test Editor`)
TEST(Editor_TwoRootsOfOneModelHaveNodesOfTheirOwn, {
	Bench bench;
	bench.write( "second.json", "{\n\t\"name\": \"second\"\n}\n" );
	auto& scene = limen::scene::current();
	auto* second = new limen::Object;
	scene.addChild( *second );
	second->setName( "zz editor bench second" );
	second->initialize();
	second->getComponent<limen::ObjectBehavior::State>().system.filename = bench.folder + "second.json";
	{
		auto& instance = second->getComponent<limen::graph::Instance>();
		auto& holder = limen::graph::holderOf( bench.import );
		instance.model = bench.import.model;
		instance.hold.home = &holder;
		instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
		limen::graph::tokenOf( *second );
		auto& origin = second->getComponent<limen::description::Origin>();
		origin.description = limen::description::load( bench.folder + "second.json" );
		origin.fromFile = true;
	}
	limen::graph::makeSubtree( *second, 0, *second );
	auto* lamp = bench.lamp();
	auto* other = limen::graph::entityOf( *second, 0 );
	if ( !lamp || !other ) { EXPECT_TRUE( lamp && other ); second->queueDeletion(); return; }
	other->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	EXPECT_EQ( limen::description::idOf( *lamp ), bench.folder + "owner.json#n0" );
	EXPECT_EQ( limen::description::idOf( *other ), bench.folder + "second.json#n0" );
	const float power = powerOf( *other );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.select( *other );
	bench.run( "set metadata/light/power 7" );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( powerOf( *other ), 7.0f, 1.0e-4f );
	bench.run( "undo" ); // the second's
	EXPECT_NEAR( powerOf( *other ), power, 1.0e-4f );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	bench.run( "save" );
	EXPECT_NEAR( bench.read( "owner.json" )["metadata"]["graph"]["nodes"]["n0"]["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_FALSE( bench.read( "second.json" ).contains( "metadata" ) );
	EXPECT_FALSE( bench.unsaved() );
	second->queueDeletion();
})

// a node of a graph inside a node, a prop's model in a map, is found by the node IDs on the way: its edit lives in the outer node's delta, is saved
// there, and undone there while the outer node is away (`test Editor`)
TEST(Editor_ANestedNodesEditFollowsItsNodesIDs, {
	Bench bench;
	auto* lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	// the lamp's entity roots an instance of its own model
	limen::graph::ImportContext inner;
	{
		auto& model = limen::graph::ownModel( inner );
		model.uri = bench.folder + "inner";
		model.root.children = { 0 };
		limen::graph::builderOf( inner, model.nodes.emplace_back() ).name( "bulb" ).id( { limen::description::Id::SOURCE, 21 } );
	}
	limen::graph::describe( inner );
	auto& instance = lamp->getComponent<limen::graph::Instance>();
	instance.model = inner.model;
	auto& holder = limen::graph::holderOf( inner );
	instance.hold.home = &holder;
	instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
	limen::graph::tokenOf( *lamp );
	limen::graph::makeSubtree( *lamp, 0, *lamp );
	auto* bulb = limen::graph::entityOf( *lamp, 0 );
	if ( !bulb ) { EXPECT_TRUE( bulb != NULL ); return; }
	bulb->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	const auto outer = limen::graph::idOf( limen::graph::modelOf( bench.root() ), 0 );
	// the editor's delta of a root's node
	const auto deltaAt = []( const limen::Object& root, const limen::stl::string& id ) -> const limen::description::Description* {
		const auto* edits = ::editLayerOf( root );
		return edits ? edits->delta( limen::description::Id::of( id ) ) : NULL;
	};
	// the nested delta inside the outer node's delta, by its ID
	const auto nestedAt = [&]( int axis ) { const auto* outerDelta = deltaAt( bench.root(), outer ); const auto* nested = outerDelta ? outerDelta->delta( { limen::description::Id::SOURCE, 21 } ) : NULL; return nested ? nested->transform.position[axis] : 0.0f; };
	bench.select( *bulb );
	bench.run( "set transform/position [ 4, 5, 6 ]" );
	EXPECT_NEAR( nestedAt( 0 ), 4.0f, 1.0e-4f );
	{ const auto* innerDelta = deltaAt( *lamp, "21" ); EXPECT_TRUE( innerDelta != NULL ); if ( innerDelta ) EXPECT_NEAR( innerDelta->transform.position[2], 6.0f, 1.0e-4f ); } // its own instance's too
	bench.run( "save" );
	auto file = bench.read( "owner.json" );
	EXPECT_NEAR( file["metadata"]["graph"]["nodes"][outer]["metadata"]["graph"]["nodes"]["21"]["transform"]["position"][1].as<float>( 0.0f ), 5.0f, 1.0e-4f );
	bench.select( *bulb );
	bench.run( "set transform/position [ 7, 8, 9 ]" );
	EXPECT_NEAR( nestedAt( 0 ), 7.0f, 1.0e-4f );
	bench.away();
	bench.run( "undo" );
	EXPECT_NEAR( nestedAt( 0 ), 4.0f, 1.0e-4f );
	bench.back();
})

// a nested node's edit undone once its outer node was made again with the edit in its delta: the outer node's entity and the nested node's are layered
// from the outer delta as it is now, so nothing of the edit is left to save and the nested node's layers place it where the undo put it (`test Editor`)
TEST(Editor_ANestedNodesUndoAfterItsOuterNodeWasMadeAgainLeavesNothingOfTheEdit, {
	Bench bench;
	limen::graph::ImportContext inner;
	{
		auto& model = limen::graph::ownModel( inner );
		model.uri = bench.folder + "inner";
		model.root.children = { 0 };
		limen::graph::builderOf( inner, model.nodes.emplace_back() ).name( "bulb" ).id( { limen::description::Id::SOURCE, 21 } );
	}
	limen::graph::describe( inner );
	// the lamp's entity roots an instance of its own model, its bulb made from it
	const auto bulbOf = [&]( limen::Object* lamp ) -> limen::Object* {
		if ( !lamp ) return NULL;
		auto& instance = lamp->getComponent<limen::graph::Instance>();
		instance.model = inner.model;
		auto& holder = limen::graph::holderOf( inner );
		instance.hold.home = &holder;
		instance.hold.alive = holder.getComponent<limen::graph::Resources>().mutex;
		limen::graph::tokenOf( *lamp );
		limen::graph::makeSubtree( *lamp, 0, *lamp );
		auto* bulb = limen::graph::entityOf( *lamp, 0 );
		if ( bulb ) bulb->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
		return bulb;
	};
	auto* bulb = bulbOf( bench.lamp() );
	if ( !bulb ) { EXPECT_TRUE( bulb != NULL ); return; }
	const auto from = positionOf( *bulb );
	bench.select( *bulb );
	bench.run( "set transform/position [ 4, 5, 6 ]" );
	bench.away();
	bench.back(); // the lamp made again, the outer delta with the bulb's among its layers
	bulb = bulbOf( bench.lamp() );
	if ( !bulb ) { EXPECT_TRUE( bulb != NULL ); return; }
	EXPECT_NEAR( positionOf( *bulb ).x, 4.0f, 1.0e-4f );
	bench.run( "undo" );
	EXPECT_NEAR( limen::vector::norm( positionOf( *bulb ) - from ), 0.0f, 1.0e-4f );
	const auto* origin = limen::description::originOf( *bulb );
	EXPECT_TRUE( origin && limen::vector::norm( limen::description::placed( origin->layers() ).position - from ) < 1.0e-4f );
	EXPECT_FALSE( bench.unsaved() );
})

// undo and redo find the respawned node; one while its region is away changes what it respawns with (`test Editor`)
TEST(Editor_ANodesUndoWorksAfterRespawn, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const float power = powerOf( *lamp );
	const auto from = positionOf( *lamp );
	const auto originalDelta = bench.delta();
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.away();
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }

	bench.run( "undo" );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).x, from.x, 1.0e-4f );
	EXPECT_TRUE( bench.delta() == originalDelta );
	EXPECT_FALSE( bench.unsaved() ); // back to the loaded state
	bench.away();
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).y, from.y, 1.0e-4f );

	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).z, 3.0f, 1.0e-4f );
	EXPECT_TRUE( bench.unsaved() );

	// the move undone while away: it comes back where it was, the light still edited
	bench.away();
	bench.run( "undo" );
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( positionOf( *lamp ).z, from.z, 1.0e-4f );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );

	bench.select( *lamp );
	bench.run( "revert" );
	EXPECT_TRUE( bench.delta() == originalDelta );
	EXPECT_FALSE( bench.unsaved() );
})

// an edit of a node whose region is away is saved from its delta into its graph's file at `metadata.graph.nodes.<its ID>` (`test Editor`)
TEST(Editor_AnAwayNodesEditIsSaved, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.run( "set metadata/light/cascades/1 5" );
	bench.away();
	const auto saveOutput = bench.run( "save" );
	EXPECT_TRUE( saveOutput.find( "wrote " + bench.folder + "owner.json" ) != limen::stl::string::npos );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "owner.json" );
	auto& node = file["metadata"]["graph"]["nodes"]["n0"];
	EXPECT_NEAR( node["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( node["transform"]["position"][1].as<float>( -1.0f ), 2.0f, 1.0e-4f );
	EXPECT_FALSE( node["transform"].contains( "rotation" ) ); // not turned
	EXPECT_EQ( limen::editor::dump( node["metadata"]["light"]["cascades"] ), limen::stl::string( "[ 1, 5 ]" ) ); // a list member edit writes the whole list
	EXPECT_EQ( file["name"].as<limen::stl::string>( "" ), limen::stl::string( "bench" ) ); // the rest unchanged

	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
})

// a `system` property is saved where the file is read for it, its root or its `system` block, not under metadata, and loads back (`test Editor`)
TEST(Editor_ASystemPropertySavedComesBack, {
	Bench bench;
	auto& scene = limen::scene::current();
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"shadows\": false } }\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	bench.run( "set metadata/system/renderer/mode \"once\"" ); // light.json has no root `renderer`: goes in its `system` block
	bench.run( "set metadata/system/transform/track true" ); // light.json's root has `transform`
	EXPECT_EQ( limen::property::get( *lamp, "system.renderer.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "once" ) );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "lamp.json" );
	EXPECT_EQ( file["system"]["renderer"]["mode"].as<limen::stl::string>( "" ), limen::stl::string( "once" ) );
	EXPECT_TRUE( file["transform"]["track"].as<bool>( false ) );
	EXPECT_FALSE( file["metadata"].contains( "system" ) );

	auto* reloaded = scene.loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( reloaded != NULL );
	if ( reloaded ) {
		EXPECT_EQ( limen::property::get( *reloaded, "system.renderer.mode" ).as<limen::stl::string>( "" ), limen::stl::string( "once" ) );
		EXPECT_TRUE( limen::property::get( *reloaded, "system.transform.track" ).as<bool>( false ) );
		reloaded->queueDeletion();
	}
	lamp->queueDeletion();
})
namespace {
	// a fresh scene file for the bench each run: the editor's history still holds adds to the last one
	limen::stl::string useSceneFile( Bench& bench, const char* text ) {
		static size_t runs = 0;
		const auto name = FMT_FORMAT( "scene{}.json", ++runs );
		bench.write( name, text );
		limen::scene::current().getComponent<limen::ObjectBehavior::State>().system.filename = bench.folder + name;
		return name;
	}
	// the entity an editor command reports, "added Light (1234)", "duplicated Light (1234)"
	limen::Object* createdBy( const limen::stl::string& output ) {
		const auto open = output.rfind( '(' ), close = output.rfind( ')' );
		if ( open == limen::stl::string::npos || close == limen::stl::string::npos || close < open ) return NULL;
		const size_t uid = (size_t) std::strtoull( output.substr( open + 1, close - open - 1 ).c_str(), NULL, 10 );
		return uid ? (limen::Object*) limen::scene::current().findByUid( uid ) : NULL;
	}
}

// an add becomes a scene file entity under the file's next ID, saved with `next id` past it; an ID is never given twice, an undone one's neither
// (`test Editor`)
TEST(Editor_AddWritesAnInlineEntityWithTheNextIdNeverReused, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\",\n\t\"next id\": 5,\n\t\"entities\": { \"3\": { \"name\": \"Three\" } }\n}\n" );
	auto* first = createdBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( first != NULL );
	if ( !first ) return;
	EXPECT_EQ( limen::description::idOf( *first ), bench.folder + scene + "#5" );
	auto* second = createdBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( second != NULL );
	if ( second ) EXPECT_EQ( limen::description::idOf( *second ), bench.folder + scene + "#6" );
	bench.run( "undo" );
	auto* third = createdBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( third != NULL );
	if ( third ) EXPECT_EQ( limen::description::idOf( *third ), bench.folder + scene + "#7" ); // 6 was given once already
	bench.select( *first );
	bench.run( "set metadata/light/power 3" );
	bench.run( "save" );
	auto file = bench.read( scene );
	EXPECT_EQ( file["entities"]["5"]["imports"][0].as<limen::stl::string>( "" ), limen::io::resolveURI( "/light.json" ) ); // as its description writes it
	EXPECT_NEAR( file["entities"]["5"]["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_TRUE( file["entities"].contains( "7" ) );
	EXPECT_FALSE( file["entities"].contains( "6" ) );
	EXPECT_EQ( file["entities"]["3"]["name"].as<limen::stl::string>( "" ), limen::stl::string( "Three" ) ); // the rest unchanged
	EXPECT_EQ( file["next id"].as<int>( 0 ), 8 );
	for ( auto* entity : { first, third } ) if ( entity ) entity->queueDeletion();
})

// a duplicate is a new scene file entity: the original's description plus its edits (`test Editor`)
TEST(Editor_DuplicateCopiesItsDeltas, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	auto* original = createdBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( original != NULL );
	if ( !original ) return;
	bench.select( *original );
	bench.run( "set metadata/light/power 4" );
	auto* copy = createdBy( bench.run( "duplicate" ) );
	EXPECT_TRUE( copy != NULL );
	if ( !copy ) return;
	EXPECT_NEAR( powerOf( *copy ), 4.0f, 1.0e-4f );
	EXPECT_EQ( limen::description::idOf( *copy ), bench.folder + scene + "#2" );
	bench.run( "save" );
	auto file = bench.read( scene );
	EXPECT_EQ( file["entities"]["2"]["imports"][0].as<limen::stl::string>( "" ), limen::io::resolveURI( "/light.json" ) );
	EXPECT_NEAR( file["entities"]["2"]["metadata"]["light"]["power"].as<float>( -1.0f ), 4.0f, 1.0e-4f );
	{
		// a new `entities` block: one entity per line
		limen::stl::vector<uint8_t> bytes;
		limen::vfs::read( bench.folder + scene, bytes );
		const limen::stl::string text( bytes.begin(), bytes.end() );
		size_t lines = 0;
		for ( const char* id : { "\"1\":", "\"2\":" } ) { const auto at = text.find( id ); lines += at != limen::stl::string::npos && text.rfind( '\n', at ) != limen::stl::string::npos && text.substr( text.rfind( '\n', at ) + 1, at - text.rfind( '\n', at ) - 1 ).find_first_not_of( "\t " ) == limen::stl::string::npos; }
		EXPECT_EQ( lines, (size_t) 2 );
	}
	original->queueDeletion();
	copy->queueDeletion();
})

// a reset property takes what its file imports, and the save erases its key instead of writing that value (`test Editor`)
TEST(Editor_AResetToThePrefabErasesTheKey, {
	Bench bench;
	bench.write( "bulb.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 50 } }\n}\n" );
	bench.write( "lamp.json", "{\n\t\"import\": \"./bulb.json\",\n\t\"metadata\": { \"light\": { \"power\": 70, \"shadows\": false } }\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	EXPECT_NEAR( powerOf( *lamp ), 70.0f, 1.0e-4f );
	bench.select( *lamp );
	bench.run( "reset metadata/light/power" );
	EXPECT_NEAR( powerOf( *lamp ), 50.0f, 1.0e-4f );
	bench.run( "save" );
	auto file = bench.read( "lamp.json" );
	EXPECT_FALSE( file["metadata"]["light"].contains( "power" ) );
	EXPECT_FALSE( file["metadata"]["light"]["shadows"].as<bool>( true ) ); // the rest unchanged
	lamp->queueDeletion();
})

// a property at what it inherits from its file's imports counts as default: its row's reset hidden, its tooltip naming the inherited value, not the
// table's default (`test Editor`)
TEST(Editor_AResetRowIsAtWhatItInherits, {
	Bench bench;
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 70 } }\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	const auto reset = []() -> limen::gui::Panel* {
		limen::editor::tick(); // builds and syncs the inspector
		for ( auto* root : limen::gui::roots() ) if ( auto* p = root && root->panel ? root->panel->find( "reset:light.power" ) : NULL ) return p;
		return NULL;
	};
	auto* button = reset();
	EXPECT_TRUE( button != NULL );
	if ( button ) {
		EXPECT_TRUE( button->visible ); // 70, its file's value over its import's
		EXPECT_EQ( button->tooltip, limen::stl::string( "Back to its default: 100" ) ); // light.json's
	}
	bench.run( "reset metadata/light/power" );
	EXPECT_NEAR( powerOf( *lamp ), 100.0f, 1.0e-4f );
	button = reset();
	EXPECT_TRUE( button && !button->visible );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *lamp ), 70.0f, 1.0e-4f );
	button = reset();
	EXPECT_TRUE( button && button->visible );
	lamp->queueDeletion();
})

// `editor get` of a property group, metadata/light, lists its members as a file writes them; a member's path gets that one (`test Editor`)
TEST(Editor_AGroupsGetListsItsMembers, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	ext::json::Value light;
	ext::json::decode( light, bench.run( "get metadata/light" ) );
	EXPECT_TRUE( ext::json::isObject( light ) );
	if ( !ext::json::isObject( light ) ) return;
	EXPECT_NEAR( light["power"].as<float>( -1.0f ), powerOf( *lamp ), 1.0e-4f );
	EXPECT_EQ( light["type"].as<limen::stl::string>( "" ), limen::stl::string( "spot" ) ); // by name, as the file writes it
	EXPECT_EQ( limen::editor::dump( light["cascades"] ), limen::stl::string( "[ 1, 2 ]" ) );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), limen::stl::string( "[ 1, 2 ]" ) );
	EXPECT_EQ( bench.run( "get metadata/nothing" ), limen::stl::string( "null" ) );
})

// a property, a move and a node's delta undone and redone after a save are saved again as they then are, undone values restored (`test Editor`)
TEST(Editor_AnUndoAndARedoAfterASaveAreSaved, {
	Bench bench;
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 70 } }\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const auto from = positionOf( *lamp );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.run( "save" );
	const auto expectSaved = [&]( float power, float y ) {
		auto file = bench.read( "lamp.json" );
		EXPECT_NEAR( file["metadata"]["light"]["power"].as<float>( -1.0f ), power, 1.0e-4f );
		EXPECT_NEAR( file["transform"]["position"][1].as<float>( -1.0f ), y, 1.0e-4f );
	};
	expectSaved( 3.0f, 2.0f );
	bench.run( "undo" ); // the move
	bench.run( "undo" ); // the power
	EXPECT_NEAR( powerOf( *lamp ), 70.0f, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).y, from.y, 1.0e-4f );
	EXPECT_TRUE( bench.unsaved() );
	bench.run( "save" );
	expectSaved( 70.0f, from.y );
	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	bench.run( "save" );
	expectSaved( 3.0f, 2.0f );
	EXPECT_FALSE( bench.unsaved() );
	lamp->queueDeletion();

	// a node's delta
	auto* node = bench.lamp();
	EXPECT_TRUE( node != NULL );
	if ( !node ) return;
	const float power = powerOf( *node );
	const auto nodePower = [&]{ auto file = bench.read( "owner.json" ); auto& light = file["metadata"]["graph"]["nodes"]["n0"]["metadata"]["light"]; return ext::json::isObject( light ) && light.contains( "power" ) ? light["power"].as<float>( -1.0f ) : -1.0f; };
	bench.select( *node );
	bench.run( "set metadata/light/power 5" );
	bench.run( "save" );
	EXPECT_NEAR( nodePower(), 5.0f, 1.0e-4f );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *node ), power, 1.0e-4f );
	bench.run( "save" );
	EXPECT_NEAR( nodePower(), -1.0f, 1.0e-4f ); // its delta has none: erased
	bench.run( "redo" );
	bench.run( "save" );
	EXPECT_NEAR( nodePower(), 5.0f, 1.0e-4f );
	EXPECT_NEAR( powerOf( *node ), 5.0f, 1.0e-4f );

	// an add and a removal, each undone and redone after a save: the file follows
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\",\n\t\"next id\": 1\n}\n" );
	const auto isListed = [&]{ auto json = bench.read( scene ); return ext::json::isObject( json["entities"] ) && json["entities"].contains( "1" ); };
	EXPECT_TRUE( createdBy( bench.run( "add /light.json" ) ) != NULL );
	bench.run( "save" );
	EXPECT_TRUE( isListed() );
	bench.run( "delete" );
	bench.run( "save" );
	EXPECT_FALSE( isListed() );
	bench.run( "undo" ); // the removal
	bench.run( "save" );
	EXPECT_TRUE( isListed() );
	bench.run( "redo" );
	bench.run( "save" );
	EXPECT_FALSE( isListed() );
	bench.run( "undo" );
	bench.run( "undo" ); // the add
	bench.run( "save" );
	EXPECT_FALSE( isListed() );
	bench.run( "redo" );
	bench.run( "save" );
	EXPECT_TRUE( isListed() );
	EXPECT_FALSE( bench.unsaved() );
	const auto status = bench.run( "" );
	const auto at = status.find( "selected=" );
	auto* selected = at == limen::stl::string::npos ? NULL : limen::scene::current().findByUid( (size_t) std::strtoull( status.c_str() + at + 9, NULL, 10 ) );
	if ( selected && selected != (limen::Entity*) &limen::scene::current() ) selected->as<limen::Object>().queueDeletion(); // the add, not the scene
})

// a removed node stays out as its region comes back, its delta ignoring it, and an undo puts it back (`test Editor`)
TEST(Editor_ARemovedNodeStaysOutAsItsRegionComesBack, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	bench.run( "delete" );
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.away();
	bench.back();
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.run( "undo" );
	EXPECT_TRUE( bench.lamp() != NULL );
})

// adds and removals saved, then undone or redone, are saved as they then are: a node ignored and not, an add written, erased and written again, a file's
// own entity erased and written again (`test Editor`)
TEST(Editor_WhatIsUndoneAfterASaveIsSavedToo, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\",\n\t\"next id\": 1\n}\n" );
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const auto id = limen::graph::idOf( limen::graph::modelOf( bench.root() ), 0 );
	const auto isIgnored = [&]{ auto json = bench.read( "owner.json" ); return json["metadata"]["graph"]["nodes"][id]["ignore"].as<bool>( false ); };
	const auto isListed = [&]{ auto json = bench.read( scene ); return ext::json::isObject( json["entities"] ) && json["entities"].contains( "1" ); };
	bench.select( *lamp );
	bench.run( "delete" );
	bench.run( "save" );
	EXPECT_TRUE( isIgnored() );
	bench.run( "undo" );
	bench.run( "save" );
	EXPECT_FALSE( isIgnored() );
	EXPECT_FALSE( bench.read( "owner.json" ).contains( "metadata" ) ); // nothing left of the delta
	EXPECT_TRUE( createdBy( bench.run( "add /light.json" ) ) != NULL );
	bench.run( "save" );
	EXPECT_TRUE( isListed() );
	bench.run( "undo" );
	bench.run( "save" );
	EXPECT_FALSE( isListed() );
	bench.run( "redo" ); // selects it as it is recreated
	bench.run( "save" );
	EXPECT_TRUE( isListed() );
	bench.run( "delete" );
	bench.run( "save" );
	EXPECT_FALSE( isListed() );
	bench.run( "undo" );
	bench.run( "save" );
	EXPECT_TRUE( isListed() );
	EXPECT_EQ( bench.read( scene )["entities"]["1"]["imports"][0].as<limen::stl::string>( "" ), limen::io::resolveURI( "/light.json" ) );
	const auto status = bench.run( "" );
	const auto at = status.find( "selected=" );
	auto* selected = at == limen::stl::string::npos ? NULL : limen::scene::current().findByUid( (size_t) std::strtoull( status.c_str() + at + 9, NULL, 10 ) );
	if ( selected && selected != (limen::Entity*) &limen::scene::current() ) selected->as<limen::Object>().queueDeletion();
})

// a node the game removes, an I/O Kill or broken, stays gone: not respawned with its region, and recorded gone (`test Record`)
TEST(Record_ANodeTheGameRemovedStaysOutAsItsRegionComesBack, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	lamp->queueDeletion();
	EXPECT_TRUE( limen::graph::gone( bench.root(), 0 ) );
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.away();
	EXPECT_FALSE( limen::graph::despawned( bench.root(), 0 ) && bench.lamp() );
	bench.back();
	EXPECT_TRUE( bench.lamp() == NULL );
	EXPECT_TRUE( limen::record::isGone( limen::record::gone() ) );
})

// a file's entity exported as a prefab, with its edits and its children, is what adding that prefab creates (`test Editor`)
TEST(Editor_AnExportedPrefabMakesTheSameEntity, {
	Bench bench;
	useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Lamp\", \"import\": \"/light.json\", \"metadata\": { \"light\": { \"power\": 9 } } },\n\t\t\"2\": { \"name\": \"Shade\", \"parent\": 1 }\n\t}\n}\n" );
	auto* room = bench.placeFile( "room.json" );
	EXPECT_TRUE( room != NULL );
	if ( !room ) return;
	limen::Object* lamp = NULL;
	room->process( [&]( limen::Entity* e ) { if ( !lamp && e->name() == "Lamp" ) lamp = &e->as<limen::Object>(); } );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) { room->queueDeletion(); return; }
	bench.select( *lamp );
	bench.run( "set metadata/light/power 11" );
	const auto exportOutput = bench.run( "export prefab " + bench.folder + "prefabs" );
	EXPECT_TRUE( exportOutput.find( bench.folder + "prefabs/lamp" LIMEN_PACK_SUFFIX ) != limen::stl::string::npos );
	auto* added = createdBy( bench.run( "add " + bench.folder + "prefabs/lamp" LIMEN_PACK_SUFFIX ) );
	EXPECT_TRUE( added != NULL );
	if ( added ) {
		EXPECT_NEAR( powerOf( *added ), 11.0f, 1.0e-4f );
		EXPECT_EQ( added->name(), limen::stl::string( "Lamp" ) );
		bool shaded = false;
		added->process( [&]( limen::Entity* e ) { shaded = shaded || e->name() == "Shade"; } );
		EXPECT_TRUE( shaded ); // its child came with it
		bench.run( "undo" ); // not to be saved
	}
	bench.select( *lamp );
	bench.run( "revert" );
	room->queueDeletion();
})

// a save of an unchanged state leaves the files byte for byte: no edits, a property set to its file's value, a move back to where it was (`test Editor`)
TEST(Editor_ASaveOfAnUnchangedStateLeavesItsFilesByteForByte, {
	Bench bench;
	const limen::stl::string fileText = "{\n\t// a lamp, as a person wrote it\n\t\"import\": \"/light.json\",\n\t\"transform\": { \"position\": [ 0, 2, 0 ] },\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 70 } // bright\n\t}\n}\n";
	bench.write( "lamp.json", fileText );
	auto* lamp = bench.placeFile( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const auto ownerText = bench.text( "owner.json" );
	EXPECT_EQ( bench.run( "save" ), limen::stl::string( "nothing to save" ) );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 70" );
	bench.run( "set transform/position [ 0, 5, 0 ]" );
	bench.run( "set transform/position [ 0, 2, 0 ]" );
	EXPECT_TRUE( bench.unsaved() );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	EXPECT_EQ( bench.text( "lamp.json" ), fileText );
	EXPECT_EQ( bench.text( "owner.json" ), ownerText );
	lamp->queueDeletion();
})

// a property set, a move, an add, a removal and a node's delta each land in the file that holds them, comments, layout and the rest unchanged, and the
// files read back as saved (`test Editor`)
TEST(Editor_WhatIsSavedIsWhatTheFilesAreReadAsAgain, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t// the bench's scene\n\t\"name\": \"bench scene\",\n\t\"next id\": 4\n}\n" );
	bench.write( "lamp.json", "{\n\t// a lamp\n\t\"import\": \"/light.json\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 70, \"shadows\": false } // bright\n\t}\n}\n" );
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Shelf\", \"transform\": { \"position\": [ 1, 0, 0 ] } }, // a shelf\n\t\t\"2\": { \"name\": \"Crate\" } // to go\n\t}\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	auto* room = bench.placeFile( "room.json" );
	auto* node = bench.lamp();
	EXPECT_TRUE( lamp && room && node );
	if ( !lamp || !room || !node ) return;
	limen::Object* shelf = NULL, *crate = NULL;
	room->process( [&]( limen::Entity* e ) { if ( e->name() == "Shelf" ) shelf = &e->as<limen::Object>(); else if ( e->name() == "Crate" ) crate = &e->as<limen::Object>(); } );
	EXPECT_TRUE( shelf && crate );
	if ( !shelf || !crate ) { lamp->queueDeletion(); room->queueDeletion(); return; }
	bench.select( *lamp );
	bench.run( "set metadata/light/power 9" );
	bench.select( *shelf );
	bench.run( "set transform/position [ 1, 3, 0 ]" );
	bench.select( *crate );
	bench.run( "delete" );
	bench.select( *node );
	bench.run( "set metadata/light/power 4" );
	auto* added = createdBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( added != NULL );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	// each change in place, the rest as written
	EXPECT_EQ( bench.text( "lamp.json" ), limen::stl::string( "{\n\t// a lamp\n\t\"import\": \"/light.json\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 9, \"shadows\": false } // bright\n\t}\n}\n" ) );
	EXPECT_EQ( bench.text( "room.json" ), limen::stl::string( "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Shelf\", \"transform\": { \"position\": [ 1, 3, 0 ] } } // a shelf\n\t}\n}\n" ) );
	EXPECT_TRUE( bench.text( scene ).starts_with( "{\n\t// the bench's scene\n\t\"name\": \"bench scene\",\n\t\"next id\": 5,\n\t\"entities\": {\n\t\t\"4\": " ) );
	// read back
	const auto* lampDesc = limen::description::load( bench.folder + "lamp.json" );
	auto* reloaded = limen::scene::current().loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( lampDesc && reloaded );
	if ( reloaded ) { EXPECT_NEAR( powerOf( *reloaded ), 9.0f, 1.0e-4f ); reloaded->queueDeletion(); }
	const auto* roomDesc = limen::description::load( bench.folder + "room.json" );
	EXPECT_TRUE( roomDesc && roomDesc->entities.size() == 1 );
	if ( roomDesc && roomDesc->entities.size() == 1 ) EXPECT_NEAR( roomDesc->entities.front().transform.position.y, 3.0f, 1.0e-4f );
	const auto* sceneDesc = limen::description::load( bench.folder + scene );
	const auto* four = sceneDesc && !sceneDesc->entities.empty() ? &sceneDesc->entities.front() : NULL;
	EXPECT_TRUE( four && four->id.text() == "4" && four->prefabs.size() == 1 && four->prefabs.front()->source == limen::io::resolveURI( "/light.json" ) );
	if ( sceneDesc ) EXPECT_EQ( sceneDesc->nextId, (uint32_t) 5 );
	const auto* ownerDesc = limen::description::load( bench.folder + "owner.json" );
	const auto* delta = ownerDesc ? ownerDesc->delta( limen::description::Id::of( limen::graph::idOf( limen::graph::modelOf( bench.root() ), 0 ) ) ) : NULL;
	float power = -1.0f;
	EXPECT_TRUE( delta && limen::description::read( { delta }, "light.power", power ) );
	EXPECT_NEAR( power, 4.0f, 1.0e-4f );
	if ( added ) added->queueDeletion();
	lamp->queueDeletion();
	room->queueDeletion();
})

// a turn its file writes as axis and angle is saved that way, an entity's and a node's: an orientation beside it would lose to it; a move of what its file
// places by an offset is saved outright, else read back that far again (`test Editor`)
TEST(Editor_ATurnAndAnOffsetAreSavedInTheirFilesForm, {
	Bench bench( "{\n\t\"name\": \"bench\",\n\t\"metadata\": { \"graph\": { \"nodes\": { \"n0\": { \"transform\": { \"rotation\": { \"axis\": [ 0, 1, 0 ], \"angle\": 0.5 } } } } } }\n}\n" );
	bench.write( "bulb.json", "{\n\t\"import\": \"/light.json\",\n\t\"transform\": { \"position\": [ 0, 5, 0 ] }\n}\n" );
	bench.write( "lamp.json", "{\n\t\"import\": \"./bulb.json\",\n\t\"transform\": { \"position\": [ 0, 1, 0 ], \"offset\": true, \"rotation\": { \"axis\": [ 1, 0, 0 ], \"angle\": 0.25 } }\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	auto* node = bench.lamp();
	EXPECT_TRUE( lamp && node );
	if ( !lamp || !node ) return;
	EXPECT_NEAR( positionOf( *lamp ).y, 6.0f, 1.0e-4f );
	const auto yaw = []( const pod::Quaternion<>& q ) { return limen::editor::eulerOf( q ).y * 180.0f / 3.14159265f; };
	bench.select( *lamp );
	bench.run( "set transform/position [ 0, 7, 0 ]" );
	bench.run( "set transform/rotation [ 0, 90, 0 ]" );
	bench.select( *node );
	bench.run( "set transform/rotation [ 0, 60, 0 ]" );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "lamp.json" );
	EXPECT_FALSE( file["transform"].contains( "orientation" ) );
	EXPECT_FALSE( file["transform"].contains( "offset" ) );
	// the turn is checked on the file: a point light drops its turn as it starts
	auto* reloaded = limen::scene::current().loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( reloaded != NULL );
	if ( reloaded ) { EXPECT_NEAR( positionOf( *reloaded ).y, 7.0f, 1.0e-3f ); reloaded->queueDeletion(); }
	const auto* lampDesc = limen::description::load( bench.folder + "lamp.json" );
	EXPECT_TRUE( lampDesc && ( lampDesc->transformSet & limen::description::Description::ORIENTATION ) );
	if ( lampDesc ) EXPECT_NEAR( yaw( lampDesc->transform.orientation ), 90.0f, 0.05f );
	const auto owner = bench.read( "owner.json" );
	EXPECT_FALSE( owner["metadata"]["graph"]["nodes"]["n0"]["transform"].contains( "orientation" ) );
	const auto* ownerDesc = limen::description::load( bench.folder + "owner.json" );
	const auto* delta = ownerDesc ? ownerDesc->delta( limen::description::Id::of( "n0" ) ) : NULL;
	EXPECT_TRUE( delta && ( delta->transformSet & limen::description::Description::ORIENTATION ) );
	if ( delta ) EXPECT_NEAR( yaw( delta->transform.orientation ), 60.0f, 0.05f );
	lamp->queueDeletion();
})

// a node its file places by an offset from its importer's place, edited and respawned with its region, is where it was: the editor's delta places it
// outright, not that far again; its file keeps the offset (`test Editor`)
TEST(Editor_ANodePlacedByAnOffsetRespawnsInPlace, {
	Bench bench( "{\n\t\"name\": \"bench\",\n\t\"metadata\": { \"graph\": { \"nodes\": { \"n0\": { \"transform\": { \"position\": [ 0, 1, 0 ], \"offset\": true } } } } }\n}\n" );
	auto* lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	const auto at = positionOf( *lamp );
	EXPECT_NEAR( at.y, 1.0f, 1.0e-4f );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.away();
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( positionOf( *lamp ).y, at.y, 1.0e-4f );
	bench.run( "save" );
	auto node = bench.read( "owner.json" )["metadata"]["graph"]["nodes"]["n0"]; // (not const: a key it lacks fails the test, not the run)
	LIMEN_EXPECT_( node["transform"]["offset"].as<bool>( false ), "EXPECT", "the node's offset is not saved; owner.json reads:\n{}", bench.text( "owner.json" ) );
	EXPECT_NEAR( node["transform"]["position"][1].as<float>( -1.0f ), 1.0f, 1.0e-4f );
	EXPECT_NEAR( node["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
})

// a node's edit undone and redone while its region is away is what it comes back with and what a save writes: destroyed, it respawns from its delta and
// the region's record, taken against its current layers, lacks the edit; detached, it returns as it was and the change is applied then (`test Editor`)
TEST(Editor_ANodesUndoWhileItsRegionIsAwayIsWhatItComesBackWith, {
	for ( int detach = 0; detach < 2; ++detach ) {
		Bench bench;
		limen::Object streaming;
		auto& world = streaming.getComponent<limen::WorldRegionBehavior::State>();
		world.settings.entities.away = detach ? limen::WorldRegionBehavior::Away::DETACH : limen::WorldRegionBehavior::Away::DESTROY;
		limen::region::Region region;
		region.key = 10;
		region.bounds.lo = { -5, -5, -5 }; region.bounds.hi = { 5, 5, 5 }; region.bounds.valid = true;
		world.regions.map.add( region );
		world.regions.members.push_back( { 0 } );
		world.root = bench.root().uid();
		world.nodes = limen::graph::modelOf( bench.root() ).nodes.size();
		world.built = true;
		// the region back, its records applied as the streaming's tick would, then the editor's tick
		const auto back = [&]() -> limen::Object* {
			EXPECT_EQ( limen::WorldRegionBehavior::spawn( streaming, 0 ), size_t( 1 ) );
			if ( auto* lamp = bench.lamp() ) for ( auto& [ key, waiting ] : world.waiting ) { limen::record::apply( *lamp, waiting.bytes ); limen::record::settle( *lamp, waiting.bytes ); }
			world.waiting.clear();
			limen::editor::tick();
			return bench.lamp();
		};
		const auto expectLamp = [&]( limen::Object* lamp, float power, const pod::Vector3f& at, const char* when ) {
			EXPECT_TRUE( lamp != NULL );
			if ( !lamp ) return;
			if ( std::fabs( powerOf( *lamp ) - power ) > 1.0e-4f || limen::vector::norm( positionOf( *lamp ) - at ) > 1.0e-4f ) LIMEN_MSG_ERROR( "{} ({}): power {}, at {} {} {}", when, detach ? "detached" : "destroyed", powerOf( *lamp ), positionOf( *lamp ).x, positionOf( *lamp ).y, positionOf( *lamp ).z );
			EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
			EXPECT_NEAR( limen::vector::norm( positionOf( *lamp ) - at ), 0.0f, 1.0e-4f );
		};
		auto* lamp = bench.lamp();
		EXPECT_TRUE( lamp != NULL );
		if ( lamp ) {
			const auto at = positionOf( *lamp );
			const pod::Vector3f target = { 1, 2, 3 };
			bench.select( *lamp );
			bench.run( "set metadata/light/power 3" );
			bench.run( "set transform/position [ 1, 2, 3 ]" );
			EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( streaming, 0 ), 1 );
			bench.run( "undo" ); // the move
			expectLamp( back(), 3.0f, at, "the move undone while away" );
			EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( streaming, 0 ), 1 );
			bench.run( "undo" ); // the power
			bench.run( "redo" );
			bench.run( "redo" ); // the move again
			expectLamp( back(), 3.0f, target, "both done again while away" );
			EXPECT_EQ( (int) limen::WorldRegionBehavior::despawn( streaming, 0 ), 1 );
			bench.run( "undo" );
			expectLamp( back(), 3.0f, at, "the move undone again while away" );
			bench.run( "save" );
			EXPECT_FALSE( bench.unsaved() );
			auto node = bench.read( "owner.json" )["metadata"]["graph"]["nodes"]["n0"];
			EXPECT_NEAR( node["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
			EXPECT_FALSE( ext::json::isObject( node["transform"] ) && node["transform"].contains( "position" ) );
		}
		limen::WorldRegionBehavior::destroy( streaming );
	}
})

// a node's delta is saved where its graph's root is listed: under that file entity's entry, not in a file of the root's own (`test Editor`)
TEST(Editor_ANodesDeltaIsSavedWhereItsGraphsRootIsListed, {
	Bench bench;
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"7\": { \"name\": \"bench\" }\n\t}\n}\n" );
	const auto* room = limen::description::load( bench.folder + "room.json" );
	if ( !room || room->entities.size() != 1 ) { EXPECT_TRUE( room && room->entities.size() == 1 ); return; }
	// the graph's root as room.json's entity 7: its ID room.json#7, its nodes' IDs under it
	auto& origin = bench.root().getComponent<limen::description::Origin>();
	origin.description = &room->entities.front();
	origin.scope = bench.folder + "room.json";
	auto* lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_EQ( limen::description::idOf( *lamp ), bench.folder + "room.json#7/" + limen::graph::idOf( limen::graph::modelOf( bench.root() ), 0 ) );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "room.json" );
	EXPECT_NEAR( file["entities"]["7"]["metadata"]["graph"]["nodes"]["n0"]["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_FALSE( bench.read( "owner.json" ).contains( "metadata" ) );
})

// a node repeating an ID another node has first, so with none of its own, is edited and undone, removed and restored by its place in its instance
// (`test Editor`)
TEST(Editor_ANodeOfNoIDOfItsOwnIsRemovedAndRestored, {
	Bench bench;
	auto& root = bench.root();
	{
		auto& model = limen::graph::ownModel( bench.import );
		for ( const char* name : { "first", "again" } ) {
			limen::graph::builderOf( bench.import, model.nodes.emplace_back() ).name( name ).prefab( "/light.json" ).id( { limen::description::Id::SOURCE, 12 } );
			model.root.children.emplace_back( (int32_t) model.nodes.size() - 1 );
		}
	}
	bench.redescribe();
	for ( int32_t index : { 1, 2 } ) limen::graph::makeSubtree( root, index, root );
	auto* repeat = limen::graph::entityOf( root, 2 );
	if ( !repeat ) { EXPECT_TRUE( repeat != NULL ); return; }
	repeat->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	EXPECT_EQ( limen::description::idOf( *repeat ), limen::stl::string( "" ) ); // 12 is the first's
	const float power = powerOf( *repeat );
	bench.select( *repeat );
	bench.run( "set metadata/light/power 3" );
	EXPECT_NEAR( powerOf( *repeat ), 3.0f, 1.0e-4f );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *repeat ), power, 1.0e-4f );
	bench.run( "delete" );
	EXPECT_TRUE( limen::graph::entityOf( root, 2 ) == NULL );
	bench.run( "undo" );
	EXPECT_TRUE( limen::graph::entityOf( root, 2 ) != NULL );
	bench.run( "redo" );
	EXPECT_TRUE( limen::graph::entityOf( root, 2 ) == NULL );
	bench.run( "undo" );
	EXPECT_TRUE( limen::graph::entityOf( root, 2 ) != NULL );
})

// an edit of an entity from a template, a file outside the scene's folder, is saved into a scene-own file importing it, listed in the template's place; the
// spawned player, its file its ID, the same way into the scene's own player.json (`test Editor`)
TEST_WHEN(Editor_ATemplatesEditIsSavedIntoAFileOfTheScenesOwn, limen::unit_test::writable(), {
	Bench bench;
	auto& scene = limen::scene::current();
	const limen::stl::string templates = "user://tmp/editor_test_templates/";
	std::filesystem::remove_all( limen::vfs::resolveBase( templates ).c_str() );
	limen::vfs::mkdir( templates );
	const auto put = [&]( const char* name, const limen::stl::string& text ) { limen::vfs::write( templates + name, text.data(), text.size() ); limen::description::forget( templates + name ); };
	const limen::stl::string lampText = "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 70 } }\n}\n";
	put( "lamp.json", lampText );
	put( "player.json", "{\n\t\"name\": \"Player\",\n\t\"import\": \"/light.json\",\n\t\"assets\": [ \"./hud.json\" ]\n}\n" );
	put( "hud.json", "{\n\t\"name\": \"zz bench hud\"\n}\n" );
	const auto listing = useSceneFile( bench, FMT_FORMAT( "{{\n\t\"name\": \"bench scene\",\n\t\"assets\": [\n\t\t{{ \"filename\": \"{}lamp.json\", \"delay\": 2 }}, // the lamp\n\t\t\"./other.json\"\n\t]\n}}\n", templates ).c_str() );
	const auto spawnFrom = [&]( const char* name ) {
		auto& entity = scene.loadChild( templates + name, false );
		entity.getComponent<limen::description::Origin>().fromFile = true; // as a listing file places it; the player as its world spawns it
		entity.initialize();
		return &entity;
	};
	auto* lamp = spawnFrom( "lamp.json" );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 9" );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	{
		limen::stl::vector<uint8_t> bytes;
		limen::vfs::read( templates + "lamp.json", bytes );
		EXPECT_EQ( limen::stl::string( bytes.begin(), bytes.end() ), lampText ); // the template untouched
	}
	EXPECT_EQ( bench.text( listing ), limen::stl::string( "{\n\t\"name\": \"bench scene\",\n\t\"assets\": [\n\t\t{ \"delay\": 2, \"filename\": \"./lamp.json\" }, // the lamp\n\t\t\"./other.json\"\n\t]\n}\n" ) );
	auto ownFile = bench.read( "lamp.json" );
	EXPECT_EQ( ownFile["import"].as<limen::stl::string>( "" ), templates + "lamp.json" );
	EXPECT_TRUE( bench.text( "lamp.json" ).find( '\r' ) == limen::stl::string::npos ); // LF, as the data files
	EXPECT_NEAR( ownFile["metadata"]["light"]["power"].as<float>( -1.0f ), 9.0f, 1.0e-4f );
	// a placed file the game removes is recorded gone
	const auto lampId = limen::description::idOf( *lamp );
	lamp->queueDeletion();
	EXPECT_TRUE( limen::record::goneOf( scene ).count( lampId ) > 0 );
	limen::record::unmark( scene, lampId );
	// the player, where the scene has no other: another test's queued one is found by name until freed; spawned as the world spawns it, its file its ID
	const bool alone = !scene.findByName( "Player" );
	auto* player = spawnFrom( "player.json" );
	scene.invalidateGraph(); // the player looked up again
	if ( alone ) EXPECT_TRUE( &scene.getPlayer() == player );
	if ( alone && &scene.getPlayer() == player ) {
		EXPECT_EQ( limen::description::idOf( *player ), templates + "player.json" );
		bench.select( *player );
		bench.run( "set metadata/light/power 5" );
		bench.run( "save" );
		EXPECT_FALSE( bench.unsaved() );
		auto file = bench.read( "player.json" );
		EXPECT_EQ( file["import"].as<limen::stl::string>( "" ), templates + "player.json" );
		EXPECT_NEAR( file["metadata"]["light"]["power"].as<float>( -1.0f ), 5.0f, 1.0e-4f );
		// a HUD it lists, closed by the game: not recorded gone, nor a root
		limen::Object* hud = NULL;
		player->process( [&]( limen::Entity* e ) { if ( e->name() == "zz bench hud" ) hud = &e->as<limen::Object>(); } );
		EXPECT_TRUE( hud != NULL );
		if ( hud ) {
			const auto hudId = limen::description::idOf( *hud );
			EXPECT_EQ( hudId, templates + "hud.json" );
			EXPECT_TRUE( limen::record::ofPlayer( *hud ) );
			hud->queueDeletion();
			EXPECT_FALSE( limen::record::goneOf( scene ).count( hudId ) > 0 );
		}
		for ( const auto& [ id, root ] : limen::record::rootsOf( scene ) ) EXPECT_FALSE( limen::record::ofPlayer( *root ) );
		player->queueDeletion();
		EXPECT_FALSE( limen::record::goneOf( scene ).count( templates + "player.json" ) > 0 );
	} else player->queueDeletion();
	limen::record::unmark( scene, templates + "player.json" );
	player->setName( "zz bench player, gone" ); // not found as the player while it waits to be freed
	scene.invalidateGraph();
	std::filesystem::remove_all( limen::vfs::resolveBase( templates ).c_str() );
})

// a template's edit saved into a scene-own file moves its entity onto that file: its ID is the file's at once, a reread of its file (its hot reload)
// keeps it, and an undo of a change from before the save still finds it (`test Editor`)
TEST_WHEN(Editor_ATemplatesEntityIsItsOwnFilesOnceSaved, limen::unit_test::writable(), {
	Bench bench;
	auto& scene = limen::scene::current();
	const limen::stl::string templates = FMT_FORMAT( "user://tmp/editor_test/templates_{}/", ::benches ); // outside the scene's folder
	limen::vfs::mkdir( templates );
	const limen::stl::string lampText = "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 70 } }\n}\n";
	limen::vfs::write( templates + "lamp.json", lampText.data(), lampText.size() );
	limen::description::forget( templates + "lamp.json" );
	useSceneFile( bench, FMT_FORMAT( "{{\n\t\"name\": \"bench scene\",\n\t\"assets\": [ \"{}lamp.json\" ]\n}}\n", templates ).c_str() );
	auto& lamp = scene.loadChild( templates + "lamp.json", false );
	lamp.getComponent<limen::description::Origin>().fromFile = true; // as its listing places it
	lamp.initialize();
	bench.select( lamp );
	bench.run( "set metadata/light/power 9" );
	bench.run( "save" );
	EXPECT_EQ( limen::description::idOf( lamp ), bench.folder + "lamp.json" );
	EXPECT_EQ( lamp.getComponent<limen::ObjectBehavior::State>().system.filename, bench.folder + "lamp.json" );
	lamp.reload(); // as its hot reload does
	EXPECT_EQ( limen::description::idOf( lamp ), bench.folder + "lamp.json" );
	EXPECT_NEAR( powerOf( lamp ), 9.0f, 1.0e-4f );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( lamp ), 70.0f, 1.0e-4f );
	EXPECT_TRUE( bench.unsaved() );
	bench.run( "save" );
	EXPECT_NEAR( bench.read( "lamp.json" )["metadata"]["light"]["power"].as<float>( -1.0f ), 70.0f, 1.0e-4f );
	const auto id = limen::description::idOf( lamp );
	lamp.queueDeletion();
	limen::record::unmark( scene, id );
	std::filesystem::remove_all( limen::vfs::resolveBase( templates ).c_str() );
})

// an imported light's rows are at what its instance's light layer gives (its reach, not dynamic) until changed, and a reset goes back to that (`test Editor`)
TEST(Editor_AnImportedLightInheritsItsLightLayer, {
	Bench bench;
	auto& root = bench.root();
	{
		auto& model = limen::graph::ownModel( bench.import );
		limen::graph::builderOf( bench.import, model.nodes.emplace_back() ).name( "imported" ).prefab( "/light.json" ).set( "light.power", 50.0f );
		model.root.children.emplace_back( 1 );
	}
	bench.redescribe();
	limen::graph::makeSubtree( root, 1, root );
	auto* light = limen::graph::entityOf( root, 1 );
	if ( !light ) { EXPECT_TRUE( light != NULL ); return; }
	light->process( []( limen::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	EXPECT_FALSE( limen::property::get( *light, "light.dynamic" ).as<bool>( true ) ); // the layer's
	bench.select( *light );
	const auto reset = []( const char* name ) -> limen::gui::Panel* {
		limen::editor::tick(); // builds and syncs the inspector
		for ( auto* r : limen::gui::roots() ) if ( auto* p = r && r->panel ? r->panel->find( FMT_FORMAT( "reset:{}", name ) ) : NULL ) return p;
		return NULL;
	};
	for ( const char* name : { "light.dynamic", "light.radius", "light.power" } ) {
		auto* button = reset( name );
		EXPECT_TRUE( button != NULL );
		if ( button && button->visible ) LIMEN_MSG_ERROR( "{} shows as changed", name );
		EXPECT_TRUE( button && !button->visible );
	}
	const auto unsaved = bench.unsavedCount();
	bench.run( "set metadata/light/dynamic true" );
	bench.run( "reset metadata/light/dynamic" );
	EXPECT_FALSE( limen::property::get( *light, "light.dynamic" ).as<bool>( true ) );
	EXPECT_EQ( bench.unsavedCount(), unsaved ); // its file has no such key: nothing to save
})

// a reset is unsaved only when its file has the key to take out: one of a key the file lacks leaves the count as it was, one of a key it has counts one,
// which the save takes out (`test Editor`)
TEST(Editor_AResetIsUnsavedOnlyWhenItsFileHasTheKey, {
	Bench bench;
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 7 } }\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	bench.select( *lamp );
	const auto unsaved = bench.unsavedCount();
	bench.run( "reset metadata/light/dynamic" ); // light.json's
	EXPECT_EQ( bench.unsavedCount(), unsaved );
	bench.run( "reset metadata/light/power" ); // the file's
	EXPECT_EQ( bench.unsavedCount(), unsaved + 1 );
	EXPECT_NEAR( powerOf( *lamp ), 100.0f, 1.0e-4f );
	bench.run( "save" );
	EXPECT_FALSE( bench.read( "lamp.json" )["metadata"]["light"].contains( "power" ) );
	EXPECT_EQ( bench.unsavedCount(), unsaved );
	lamp->queueDeletion();
})

// a mapped object's place set by value (the inspector, `editor set`) goes into the map as a drag's does, not into a node delta over it (`test Editor`)
TEST(Editor_AMappedObjectsPlaceSetByValueIsTheMaps, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto has = [&]( const limen::stl::string& output, const char* what ) { const bool found = output.find( what ) != limen::stl::string::npos; if ( !found ) LIMEN_MSG_ERROR( "{} has no {}", output, what ); return found; };
	bench.run( "mesh material" );
	bench.run( "mesh box 0 0 0 1 1 1" );
	limen::Object* map = NULL;
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( !map && e->name() == "map" && limen::description::idOf( e->as<limen::Object>() ) == bench.folder + scene + "#1" ) map = &e->as<limen::Object>(); } );
	auto* block = map && limen::graph::instanceOf( *map ) ? limen::graph::entityOf( *map, limen::graph::nodeOf( limen::graph::modelOf( *map ), limen::stl::string( "1" ) ) ) : NULL;
	EXPECT_TRUE( block != NULL );
	if ( !block ) { if ( map ) map->queueDeletion(); return; }
	bench.select( *block );
	const auto objectsOf = []( const limen::stl::string& list ) { const auto at = list.find( '\n' ); return at == limen::stl::string::npos ? limen::stl::string() : list.substr( at + 1 ); }; // after its status line
	const auto listed = objectsOf( bench.run( "mesh list" ) );
	bench.run( "set transform/position [ 5, 0, 0 ]" );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "at 5,0,0" ) );
	bench.run( "save" );
	pod::Geom geom;
	EXPECT_TRUE( limen::geom::read( bench.folder + "map.geom", geom ) );
	EXPECT_TRUE( geom.objects.size() == 1 && geom.objects[0].transform.position.x == 5.0f );
	EXPECT_FALSE( bench.read( scene )["entities"]["1"]["metadata"]["graph"].contains( "nodes" ) );
	bench.run( "undo" );
	EXPECT_EQ( objectsOf( bench.run( "mesh list" ) ), listed );
	map->queueDeletion();
})

// Reload Scene (`editor reload`, the Bake tab's button) saves first; what the save cannot write keeps the scene as it is, its edits with it (`test Editor`)
TEST_WHEN(Editor_ReloadingTheSceneSavesFirstAndRefusesWhatTheSaveLeaves, limen::unit_test::writable(), {
	Bench bench;
	auto& scene = limen::scene::current();
	const limen::stl::string templates = FMT_FORMAT( "user://tmp/editor_test/templates_{}/", ::benches ); // outside the scene's folder
	limen::vfs::mkdir( templates );
	const limen::stl::string lampText = "{\n\t\"import\": \"/light.json\"\n}\n";
	limen::vfs::write( templates + "lamp.json", lampText.data(), lampText.size() );
	limen::description::forget( templates + "lamp.json" );
	useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	auto& lamp = scene.loadChild( templates + "lamp.json", false ); // a template no scene file lists: not saved
	lamp.getComponent<limen::description::Origin>().fromFile = true;
	lamp.initialize();
	bench.select( lamp );
	bench.run( "set metadata/light/power 9" );
	const auto output = bench.run( "reload" );
	EXPECT_TRUE( output.find( "not reloaded" ) != limen::stl::string::npos );
	EXPECT_TRUE( bench.unsaved() );
	EXPECT_NEAR( powerOf( lamp ), 9.0f, 1.0e-4f );
	bench.run( "undo" );
	const auto id = limen::description::idOf( lamp );
	lamp.queueDeletion();
	limen::record::unmark( scene, id );
	std::filesystem::remove_all( limen::vfs::resolveBase( templates ).c_str() );
})

// a selection detached with its region is not the selection while it is away: nothing is set on it, and it is selected again once back (`test Editor`)
TEST(Editor_ASelectionDetachedWithItsRegionIsNotEdited, {
	Bench bench;
	auto* lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	const float power = powerOf( *lamp );
	bench.select( *lamp );
	const auto unsaved = bench.unsavedCount();
	limen::stl::vector<limen::Object*> detached;
	limen::graph::despawn( bench.root(), 0, &detached );
	EXPECT_TRUE( bench.run( "set metadata/light/power 3" ).starts_with( "error" ) );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_EQ( bench.unsavedCount(), unsaved );
	limen::graph::spawn( bench.root(), 0 );
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	bench.select( *lamp );
	EXPECT_EQ( bench.run( "set metadata/light/power 3" ), limen::stl::string( "3" ) );
	bench.run( "revert" );
})

// a deleted file entity's descendants in its file go with it, come back with its undo, and are taken out of the file by the save (`test Editor`)
TEST(Editor_ADeletedEntitysDescendantsGoAndComeBackWithIt, {
	Bench bench;
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"next id\": 5,\n\t\"entities\": {\n\t\t\"3\": { \"name\": \"zz room X\" },\n\t\t\"4\": { \"name\": \"zz room Y\", \"parent\": 3 }\n\t}\n}\n" );
	auto* room = bench.placeFile( "room.json" );
	if ( !room ) { EXPECT_TRUE( room != NULL ); return; }
	// one of its children by name, not one queued to go
	const auto childOf = []( limen::Entity& parent, const char* name ) -> limen::Object* {
		for ( auto* child : parent.getChildren() ) if ( child->name() == name && !child->as<limen::Object>().getComponent<limen::ObjectBehavior::State>().system.markedForDeletion ) return &child->as<limen::Object>();
		return NULL;
	};
	auto* x = childOf( *room, "zz room X" );
	EXPECT_TRUE( x && childOf( *x, "zz room Y" ) );
	if ( !x ) { room->queueDeletion(); return; }
	bench.select( *x );
	bench.run( "delete" );
	EXPECT_TRUE( childOf( *room, "zz room X" ) == NULL );
	bench.run( "undo" );
	x = childOf( *room, "zz room X" );
	EXPECT_TRUE( x && childOf( *x, "zz room Y" ) );
	if ( x ) {
		bench.select( *x );
		bench.run( "delete" );
		bench.run( "save" );
		auto file = bench.read( "room.json" );
		EXPECT_FALSE( file["entities"].contains( "3" ) );
		EXPECT_FALSE( file["entities"].contains( "4" ) );
	}
	room->queueDeletion();
})

// a duplicate of an entity placed under its parent's transform is placed under it too, beside the original (`test Editor`)
TEST(Editor_ADuplicateOfAnEntityPlacedUnderItsParentIsPlacedUnderIt, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"room\",\n\t\"next id\": 5,\n\t\"entities\": {\n\t\t\"3\": { \"name\": \"zz room X\", \"transform\": { \"position\": [ 5, 0, 0 ] } },\n\t\t\"4\": { \"name\": \"zz room Y\", \"parent\": 3, \"transform\": { \"position\": [ 1, 0, 0 ], \"reference\": \"parent\" } }\n\t}\n}\n" );
	auto* room = bench.placeFile( scene );
	if ( !room ) { EXPECT_TRUE( room != NULL ); return; }
	limen::Object* y = NULL;
	room->process( [&]( limen::Entity* e ) { if ( e && e->name() == "zz room Y" ) y = &e->as<limen::Object>(); } );
	if ( !y ) { EXPECT_TRUE( y != NULL ); room->queueDeletion(); return; }
	const auto worldOf = []( limen::Object& e ) { return limen::transform::flatten( e.getComponent<pod::Transform<>>() ).position; };
	bench.select( *y );
	auto* copy = createdBy( bench.run( "duplicate" ) );
	EXPECT_TRUE( copy != NULL );
	if ( copy ) {
		EXPECT_NEAR( limen::vector::norm( worldOf( *copy ) - worldOf( *y ) ), 1.0f, 1.0e-3f ); // beside it by its width, not at its offset from the parent
		bench.run( "save" );
		EXPECT_EQ( bench.read( scene )["entities"]["5"]["transform"]["reference"].as<limen::stl::string>( "" ), limen::stl::string( "parent" ) );
	}
	room->queueDeletion();
})

// a script table's property of a node is saved in the node's delta, as a behavior's is (`test Editor`)
TEST(Editor_ANodesScriptPropertyIsSavedInItsDelta, {
	Bench bench;
	static const limen::property::Declared* table = []{
		limen::property::Declared declared;
		declared.table.name = "zznode";
		ext::json::Value one; one = 1.0;
		declared.add( "zznode.speed", "how fast", limen::property::Type::FLOAT, false, one );
		return limen::property::declare( "test://editor_tests#zznode", std::move( declared ) );
	}();
	auto* lamp = bench.lamp();
	if ( !table || !lamp ) { EXPECT_TRUE( table && lamp ); return; }
	limen::property::attach( *lamp, *table );
	bench.select( *lamp );
	const auto unsaved = bench.unsavedCount();
	bench.run( "set metadata/zznode/speed 9" );
	bench.run( "save" );
	EXPECT_NEAR( bench.read( "owner.json" )["metadata"]["graph"]["nodes"]["n0"]["metadata"]["zznode"]["speed"].as<float>( -1.0f ), 9.0f, 1.0e-4f );
	EXPECT_TRUE( bench.unsavedCount() <= unsaved ); // the edit saved, not kept
})

// an edit of what has no ID, made by the game or a script, is never saved and is not counted unsaved (`test Editor`)
TEST(Editor_AnEditOfWhatHasNoIDIsNotCountedUnsaved, {
	Bench bench;
	auto& made = limen::scene::current().loadChild( "/light.json", true ); // not placed by a file: no ID
	bench.select( made );
	const auto unsaved = bench.unsavedCount();
	bench.run( "set metadata/light/power 3" );
	EXPECT_EQ( bench.unsavedCount(), unsaved );
	made.queueDeletion();
})

// a tab's rows are the scene's while something else is selected: a list's member row there sets the scene's list and shows it, and a table the scene
// gains is shown (`test Editor`)
TEST(Editor_ATabsMemberRowIsTheScenes, {
	Bench bench;
	static const limen::property::Declared* table = []{
		limen::property::Declared declared;
		declared.table.name = "zzregions";
		ext::json::Value list = ext::json::array(); for ( const double x : { 1.0, 2.0, 3.0, 4.0, 5.0 } ) list.emplace_back( x ); // past a vector's four: rows of members
		declared.add( "regions.zzlist", "a list", limen::property::Type::NUMBERS, false, list );
		return limen::property::declare( "test://editor_tests#zzregions", std::move( declared ) );
	}();
	auto& scene = limen::scene::current();
	auto* lamp = bench.lamp();
	if ( !table || !lamp ) { EXPECT_TRUE( table && lamp ); return; }
	limen::property::attach( scene, *table ); // the Stream tab's `regions.*`
	bench.select( *lamp );
	const auto member = []{
		limen::editor::tick(); // the tab's rows built and synced
		for ( auto* r : limen::gui::roots() ) if ( auto* p = r && r->panel ? r->panel->find( "property:regions.zzlist.1" ) : NULL ) return p;
		return (limen::gui::Panel*) NULL;
	};
	auto* second = member();
	EXPECT_TRUE( second != NULL );
	if ( second ) {
		limen::gui::Event event;
		event.type = "change";
		event.value = 7.0;
		second->fire( event );
	}
	EXPECT_EQ( limen::editor::dump( limen::property::get( scene, "regions.zzlist" ) ), limen::stl::string( "[ 1, 7, 3, 4, 5 ]" ) );
	EXPECT_TRUE( limen::property::get( *lamp, "regions.zzlist" ).is_null() );
	bench.run( "undo" );
	EXPECT_EQ( limen::editor::dump( limen::property::get( scene, "regions.zzlist" ) ), limen::stl::string( "[ 1, 2, 3, 4, 5 ]" ) );
	// shown from the scene
	ext::json::Value nine = ext::json::array(); for ( const double x : { 1.0, 9.0, 3.0, 4.0, 5.0 } ) nine.emplace_back( x );
	limen::property::set( scene, "regions.zzlist", nine );
	second = member();
	EXPECT_NEAR( second ? second->get( "value" ).as<float>( -1.0f ) : -1.0f, 9.0f, 1.0e-4f );
	auto& tables = scene.getComponent<limen::property::Declarations>().tables;
	std::erase_if( tables, [&]( const limen::property::Values& values ) { return values.declared == table; } );
	limen::editor::tick();
})

// a scene's export packs the files its descriptions name through file properties of each kind (a string, a list's and a map's values, a map's keys, a
// struct's in a list or map, a gui definition's images, a sky box's faces, a lightmap's pages) and not a string that only looks like a path (`test Editor`)
TEST(Editor_AnExportPacksWhatItsFilePropertiesName, {
	Bench bench;
	auto& scene = limen::scene::current();
	auto& named = scene.getComponent<limen::SceneBehavior::State>().name;
	const auto name = named;
	const auto everything = limen::property::get( scene, "exporter.everything" );
	named = "zz_editor_export_test"; // packed as scene://<name>.pack: the bench's graph has no file
	ext::json::Value no; no = false;
	limen::property::set( scene, "exporter.everything", no ); // the scene's own files only
	const limen::stl::string pack = "scene://zz_editor_export_test" LIMEN_PACK_SUFFIX;
	limen::vfs::remove( pack );
	for ( const char* folder : { "music/", "shaders/", "sounds/", "images/", "sky/", "lights/" } ) limen::vfs::mkdir( bench.folder + folder );
	for ( const char* file : { "music/track.ogg", "music/intro.ogg", "shaders/post.spv", "sounds/open.ogg", "sounds/wave.ogg", "images/panel.png", "decoy.png",
		"sky/front.png", "sky/back.png", "sky/up.png", "sky/down.png", "sky/right.png", "sky/left.png", "lights/lm.0.png", "lights/lm.0.dtex", "lights/lm.1.png" } ) bench.write( file, "zz" );
	bench.write( "menu.json", "{ \"name\": \"zz menu\" }\n" );
	bench.write( "things.json", R"({
	"name": "zz things",
	"metadata": {
		"mover": { "sounds": { "open": "./sounds/open.ogg" } },
		"textMessage": { "text": "./decoy.png" },
		"panel": { "children": [ { "kind": "image", "image": "./images/panel.png" } ] },
		"graph": { "baking": { "output": "./lights/lm.%i.png" } }
	},
	"entities": { "1": { "name": "zz inline", "metadata": { "sound": { "schemas": [ { "name": "zz", "waves": [ "./sounds/wave.ogg" ] } ] } } } }
}
)" );
	const auto sceneFile = useSceneFile( bench, R"({
	"name": "bench scene",
	"assets": [ "./things.json" ],
	"metadata": {
		"menus": { "pause": "./menu.json" },
		"bgm": { "tracks": { "./music/track.ogg": { "intro": "./music/intro.ogg" } } },
		"post": [ { "name": "zz", "shader": "./shaders/post.spv" } ],
		"sky": { "box": { "filename": "./sky/%d.png" } }
	}
}
)" );
	const auto output = bench.run( "export" );
	limen::stl::vector<limen::stl::string> entries;
	{
		limen::pack::Reader reader;
		EXPECT_TRUE( reader.open( pack ) );
		for ( const auto& entry : reader.entries() ) entries.emplace_back( entry.path );
	}
	std::sort( entries.begin(), entries.end() );
	limen::stl::vector<limen::stl::string> expected = { "pack.json", sceneFile, "owner.json", "things.json", "menu.json", "music/track.ogg", "music/intro.ogg", "shaders/post.spv", "sounds/open.ogg", "sounds/wave.ogg", "images/panel.png",
		"sky/front.png", "sky/back.png", "sky/up.png", "sky/down.png", "sky/right.png", "sky/left.png", "lights/lm.0.png", "lights/lm.0.dtex", "lights/lm.1.png" };
	std::sort( expected.begin(), expected.end() );
	const auto joined = []( const limen::stl::vector<limen::stl::string>& list ) { limen::stl::string out; for ( const auto& s : list ) out += s + " "; return out; };
	EXPECT_EQ( joined( entries ), joined( expected ) );
	EXPECT_TRUE( output.find( " 0 other files written to data/" ) != limen::stl::string::npos ); // the lamp's prefab (/light.json, as its builder gave it) is data/'s already
	if ( joined( entries ) != joined( expected ) ) LIMEN_MSG_ERROR( "the export said: {}", output );
	limen::vfs::remove( pack );
	named = name;
	limen::property::set( scene, "exporter.everything", everything );
})

// two scenes that read another scene's map (data/'s, outside their folders) export each into scene://<its name>.pack, changing neither's files nor
// the map's, and not into the map's own export; each pack holds the map's graph, its baked page as that graph reads it there, and the file that loads
// it, which refers to that graph (`test Editor`)
TEST_WHEN(Editor_TwoScenesSharingAMapExportEachIntoItsOwnPack, limen::unit_test::writable(), {
	Bench bench;
	auto& scene = limen::scene::current();
	auto& named = scene.getComponent<limen::SceneBehavior::State>().name;
	const auto name = named;
	const auto everything = limen::property::get( scene, "exporter.everything" );
	ext::json::Value no; no = false;
	limen::property::set( scene, "exporter.everything", no ); // the scene's own files only
	const limen::stl::string shared = "scene://zz_editor_shared/";
	const auto put = []( const limen::stl::string& file, const limen::stl::string& text ) { limen::vfs::write( file, text.data(), text.size() ); limen::description::forget( file ); };
	limen::vfs::mkdir( shared );
	put( shared + "room.shapes", R"({ "nodes": [ { "name": "floor", "box": [ 4, 0.2, 4 ], "at": [ 0, 0, 0 ] } ] })" );
	for ( const limen::stl::string folder : { "a/", "b/" } ) {
		limen::vfs::mkdir( bench.folder + folder );
		bench.write( folder + "scene.json", "{\n\t\"name\": \"bench scene\"\n}\n" );
		bench.write( folder + "owner.json", "{\n\t\"name\": \"bench\",\n\t\"assets\": [ \"" + shared + "room.shapes\" ]\n}\n" );
	}
	auto& origin = bench.root().getComponent<limen::description::Origin>();
	auto& system = scene.getComponent<limen::ObjectBehavior::State>().system;
	// its baked page beside it, by its default name (its file's); in a pack its graph reads it by the pack's
	const auto pageOf = []( const limen::stl::string& pattern ) { return limen::string::replace( pattern.starts_with( "./" ) ? pattern.substr( 2 ) : pattern, "%i", "0" ); };
	const auto page = pageOf( limen::graph::lightmapsOf( bench.root() ) );
	put( shared + page, "zz page" );
	// the bench's graph as each scene's map, read from its own file
	const auto packOf = []( const limen::stl::string& folder ) { return "scene://zz_editor_export_" + folder.substr( 0, 1 ) + LIMEN_PACK_SUFFIX; };
	const auto exportAs = [&]( const limen::stl::string& folder ) {
		origin.description = limen::description::load( bench.folder + folder + "owner.json" );
		system.filename = bench.folder + folder + "scene.json";
		named = "zz_editor_export_" + folder.substr( 0, 1 );
		limen::vfs::remove( packOf( folder ) );
		return bench.run( "export" );
	};
	const limen::stl::vector<limen::stl::string> kept = { bench.folder + "a/scene.json", bench.folder + "a/owner.json", bench.folder + "b/scene.json", bench.folder + "b/owner.json", shared + "room.shapes", shared + page };
	const auto bytesOf = [&]( const limen::stl::string& file ) { limen::stl::vector<uint8_t> bytes; limen::vfs::read( file, bytes ); return bytes; };
	limen::stl::vector<limen::stl::vector<uint8_t>> before;
	for ( const auto& file : kept ) before.emplace_back( bytesOf( file ) );

	const auto outA = exportAs( "a/" );
	EXPECT_TRUE( outA.find( packOf( "a/" ) ) != limen::stl::string::npos );
	const auto packA = bytesOf( packOf( "a/" ) );
	const auto outB = exportAs( "b/" );
	EXPECT_TRUE( outB.find( packOf( "b/" ) ) != limen::stl::string::npos );
	EXPECT_TRUE( !packA.empty() && bytesOf( packOf( "a/" ) ) == packA ); // B's export left A's pack as it was
	for ( size_t i = 0; i < kept.size(); ++i ) { EXPECT_TRUE( bytesOf( kept[i] ) == before[i] ); if ( bytesOf( kept[i] ) != before[i] ) LIMEN_MSG_ERROR( "{} changed", kept[i] ); }
	EXPECT_FALSE( limen::vfs::exists( shared + "room" LIMEN_PACK_SUFFIX ) ); // the map's own export is not where another scene's goes
	for ( const limen::stl::string folder : { "a/", "b/" } ) {
		const auto pack = packOf( folder );
		auto reader = std::make_shared<limen::pack::Reader>();
		EXPECT_TRUE( reader->open( pack ) );
		for ( const char* entry : { "pack.json", "scene.json", "owner.json", "graph.json" } ) EXPECT_TRUE( reader->find( entry ) != NULL );
		const auto readAs = pageOf( limen::graph::lightmapsOf( bench.root(), pack + "/graph.json" ) );
		EXPECT_TRUE( readAs != page && reader->find( readAs ) != NULL && reader->find( page ) == NULL );
		// read where the scene's folder is, as its load reads it
		const auto mounted = limen::vfs::mount( limen::pack::mount( bench.folder + folder, reader, "", 300 ), true );
		limen::description::forget( bench.folder + folder + "owner.json" );
		const auto* owner = limen::description::load( bench.folder + folder + "owner.json" );
		const auto map = owner && owner->assets.size() == 1 ? limen::io::normalize( owner->assets[0].uri ) : limen::stl::string( "(none)" );
		EXPECT_EQ( map, pack + "/graph.json" );
		limen::description::forget( bench.folder + folder + "owner.json" );
	}
	if ( outA.find( packOf( "a/" ) ) == limen::stl::string::npos || outB.find( packOf( "b/" ) ) == limen::stl::string::npos ) LIMEN_MSG_ERROR( "the exports said: {} | {}", outA, outB );
	for ( const limen::stl::string folder : { "a/", "b/" } ) limen::vfs::remove( packOf( folder ) );
	std::filesystem::remove_all( limen::vfs::resolveBase( shared ).c_str() );
	named = name;
	limen::property::set( scene, "exporter.everything", everything );
})

#if LIMEN_USE_LUA
// a script's declared properties name files as a behavior's do (`file`: its strings, a table's keys, or a finder): an export packs those, and not a
// string of one that does not say so, nor what a finder leaves out (`test Editor`)
TEST(Editor_AnExportPacksWhatAScriptsFilePropertiesName, {
	Bench bench;
	for ( const char* folder : { "sounds/", "music/" } ) limen::vfs::mkdir( bench.folder + folder );
	for ( const char* file : { "sounds/use.ogg", "music/theme.ogg", "decoy.png" } ) bench.write( file, "zz" );
	bench.write( "spawned.json", "{ \"name\": \"zz spawned\" }\n" );
	bench.write( "scripted.json", "{ \"name\": \"zz scripted\" }\n" );
	const auto sceneFile = useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	auto* scripted = bench.placeFile( "scripted.json" );
	if ( !scripted ) { EXPECT_TRUE( scripted != NULL ); return; }
	ext::lua::state["zzScripted"] = scripted;
	const auto declared = ext::lua::state.safe_script( R"(
		local spec = zzScripted:properties( "zzscript", {
			sound = { "", "a sound", file = true },
			tracks = { nil, "music by file", kind = "json", file = "keys" },
			spawns = { nil, "what it spawns: each { name, file }", kind = "json", file = function( spawns )
				local files = {}
				for _, spawn in ipairs( spawns or {} ) do files[#files + 1] = spawn.file end
				return files
			end },
			label = { "", "a label" },
		} )
		spec.sound = "./sounds/use.ogg"
		spec.tracks = { ["./music/theme.ogg"] = { fade = 1 } }
		spec.spawns = { { name = "./decoy.png", file = "./spawned.json" } }
		spec.label = "./decoy.png"
	)", sol::script_pass_on_error );
	EXPECT_TRUE( declared.valid() );
	auto& scene = limen::scene::current();
	auto& named = scene.getComponent<limen::SceneBehavior::State>().name;
	const auto name = named;
	const auto everything = limen::property::get( scene, "exporter.everything" );
	named = "zz_editor_export_test"; // packed as scene://<name>.pack: the bench's graph has no file
	ext::json::Value no; no = false;
	limen::property::set( scene, "exporter.everything", no ); // the scene's own files only
	const limen::stl::string pack = "scene://zz_editor_export_test" LIMEN_PACK_SUFFIX;
	limen::vfs::remove( pack );
	const auto output = bench.run( "export" );
	limen::stl::vector<limen::stl::string> entries;
	{
		limen::pack::Reader reader;
		EXPECT_TRUE( reader.open( pack ) );
		for ( const auto& entry : reader.entries() ) entries.emplace_back( entry.path );
	}
	std::sort( entries.begin(), entries.end() );
	limen::stl::vector<limen::stl::string> expected = { "pack.json", sceneFile, "owner.json", "scripted.json", "spawned.json", "sounds/use.ogg", "music/theme.ogg" };
	std::sort( expected.begin(), expected.end() );
	const auto joined = []( const limen::stl::vector<limen::stl::string>& list ) { limen::stl::string out; for ( const auto& s : list ) out += s + " "; return out; };
	EXPECT_EQ( joined( entries ), joined( expected ) );
	EXPECT_TRUE( output.find( " 0 other files written to data/" ) != limen::stl::string::npos );
	if ( joined( entries ) != joined( expected ) ) LIMEN_MSG_ERROR( "the export said: {}", output );
	limen::vfs::remove( pack );
	named = name;
	limen::property::set( scene, "exporter.everything", everything );
	ext::lua::state["zzScripted"] = sol::lua_nil;
	scripted->queueDeletion();
})
#endif

// the undo of the map's add leaves its file to the next save, which takes it off with the map's entry (`test Editor`)
TEST(Editor_UndoingTheMapsAddLeavesItsFileToTheSave, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto map = bench.folder + "map.geom";
	bench.run( "mesh material" );
	bench.run( "mesh box 0 0 0 1 1 1" );
	bench.run( "undo" ); // the box
	bench.run( "save" ); // the map's entity, its map empty
	EXPECT_TRUE( limen::vfs::exists( map ) );
	bench.run( "undo" ); // the map's add
	EXPECT_TRUE( limen::vfs::exists( map ) ); // the saved scene still names it
	bench.run( "save" );
	EXPECT_FALSE( limen::vfs::exists( map ) );
	EXPECT_FALSE( bench.read( scene )["entities"].contains( "1" ) );
})

// the selection display is the `engine.editor.selection` setting itself (`test Editor`)
TEST(Editor_TheSelectionDisplayIsItsSetting, {
	Bench bench;
	const auto before = limen::settings::get( "engine.editor.selection" );
	limen::settings::set( "engine.editor.selection", ext::json::Value( "shape" ), false );
	EXPECT_TRUE( bench.run( "" ).find( "look=shape" ) != limen::stl::string::npos );
	limen::settings::set( "engine.editor.selection", before, false );
})

// a duplicate and an exported prefab carry script property edits, which only a script claims, as well as behavior ones (`test Editor`)
TEST(Editor_ADuplicateAndAPrefabCarryAScriptsProperties, {
	Bench bench;
	useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	static const limen::property::Declared* table = []{
		limen::property::Declared declared;
		declared.table.name = "zzbench";
		ext::json::Value one; one = 1.0;
		declared.add( "zzbench.speed", "how fast", limen::property::Type::FLOAT, false, one );
		return limen::property::declare( "test://editor_tests#zzbench", std::move( declared ) );
	}();
	if ( !table ) { EXPECT_TRUE( table != NULL ); return; }
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\"\n}\n" );
	auto* lamp = bench.placeFile( "lamp.json" );
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	limen::property::attach( *lamp, *table );
	bench.select( *lamp );
	bench.run( "set metadata/zzbench/speed 9" );
	bench.run( "set metadata/light/power 4" );
	const auto speedOf = [&]( limen::Object& entity ) { limen::property::attach( entity, *table ); return limen::property::get( entity, "zzbench.speed" ).as<float>( -1.0f ); };
	auto* copy = createdBy( bench.run( "duplicate" ) );
	EXPECT_TRUE( copy != NULL );
	if ( copy ) {
		EXPECT_NEAR( speedOf( *copy ), 9.0f, 1.0e-4f );
		EXPECT_NEAR( powerOf( *copy ), 4.0f, 1.0e-4f );
		bench.run( "undo" );
	}
	bench.select( *lamp );
	const auto exportOutput = bench.run( "export prefab " + bench.folder + "prefabs" );
	EXPECT_TRUE( exportOutput.find( bench.folder + "prefabs/" ) != limen::stl::string::npos );
	const auto at = exportOutput.find( bench.folder + "prefabs/" ), end = exportOutput.find( LIMEN_PACK_SUFFIX, at );
	auto* added = at != limen::stl::string::npos && end != limen::stl::string::npos ? createdBy( bench.run( "add " + exportOutput.substr( at, end + 5 - at ) ) ) : NULL;
	EXPECT_TRUE( added != NULL );
	if ( added ) {
		EXPECT_NEAR( speedOf( *added ), 9.0f, 1.0e-4f );
		EXPECT_NEAR( powerOf( *added ), 4.0f, 1.0e-4f );
		bench.run( "undo" );
	}
	bench.select( *lamp );
	bench.run( "revert" );
	lamp->queueDeletion();
})

// the mapper: the first block creates the scene's map, map.geom beside its file and an entity loading it; mapping is undone and redone by the map's bytes,
// a face painted, an object moved and removed; a save writes the map, read back from its file (`test Editor`)
TEST(Editor_TheMapperMapsIntoTheScenesMap, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto map = bench.folder + "map.geom";
	const auto has = [&]( const limen::stl::string& output, const char* what ) { const bool found = output.find( what ) != limen::stl::string::npos; if ( !found ) LIMEN_MSG_ERROR( "{} has no {}", output, what ); return found; };
	bench.run( "mesh material" ); // none: the mapper's material persists across scenes and tests
	EXPECT_TRUE( has( bench.run( "mesh box -2 0 -2 2 3 2" ), "block 1 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=1 unsaved=true" ) );
	EXPECT_TRUE( limen::vfs::exists( map ) );
	EXPECT_TRUE( limen::geom::held( map ) );
	EXPECT_TRUE( has( bench.run( "mesh room -8 0 -8 8 4 8" ), "room 2 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh paint 2 all tex://missing.png" ), "6 faces of 2 painted" ) );
	EXPECT_TRUE( has( bench.run( "mesh paint 2 9" ), "has no face 9" ) );
	bench.run( "undo" ); // the paint
	bench.run( "undo" ); // the room
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=1 " ) );
	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=2 " ) );
	bench.run( "mesh move 1 1 0 0" );
	bench.run( "mesh delete 2" );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=1 " ) );
	bench.run( "undo" );
	EXPECT_TRUE( has( bench.run( "save" ), "map.geom" ) );
	EXPECT_FALSE( bench.unsaved() );
	EXPECT_FALSE( limen::geom::held( map ) );
	pod::Geom geom;
	EXPECT_TRUE( limen::geom::read( map, geom ) );
	EXPECT_EQ( geom.objects.size(), (size_t) 2 );
	if ( geom.objects.size() == 2 ) {
		EXPECT_EQ( geom.objects[0].transform.position.x, 1.0f );
		const auto& room = geom.objects[1].mesh;
		EXPECT_EQ( room.materials.size(), (size_t) 1 );
		for ( const auto& face : room.faces ) EXPECT_EQ( face.material, 0 );
		EXPECT_GT( limen::vector::dot( limen::polymesh::normal( room, 0 ), pod::Vector3f{ 0, 1, 0 } ), 0.0f ); // a room's floor faces up, inward
	}
	auto file = bench.read( scene );
	EXPECT_TRUE( file["entities"].contains( "1" ) );
	EXPECT_EQ( file["entities"]["1"]["assets"][0]["filename"].as<limen::stl::string>( "" ), limen::stl::string( "./map.geom" ) ); // relative to the scene's folder
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( e->name() == "map" && limen::description::idOf( e->as<limen::Object>() ) == bench.folder + scene + "#1" ) e->queueDeletion(); } );
})

// a map node's property, a map node taken out and the map entity's graph table, all unsaved, are what the map is made with again after a map edit, and
// what a save writes (`test Editor`)
TEST(Editor_AMapsEditsSurviveItsBeingMadeAgain, {
	Bench bench;
	const auto scene = useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	bench.run( "mesh material" );
	for ( const char* box : { "0 0 0 1 1 1", "3 0 0 4 1 1", "6 0 0 7 1 1" } ) bench.run( FMT_FORMAT( "mesh box {}", box ) );
	limen::Object* map = NULL;
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( !map && e->name() == "map" && limen::description::idOf( e->as<limen::Object>() ) == bench.folder + scene + "#1" ) map = &e->as<limen::Object>(); } );
	EXPECT_TRUE( map && limen::graph::instanceOf( *map ) );
	if ( !map || !limen::graph::instanceOf( *map ) ) return;
	const auto block = [&]( const char* id ) { return limen::graph::entityOf( *map, limen::graph::nodeOf( limen::graph::modelOf( *map ), limen::stl::string( id ) ) ); };
	auto* first = block( "1" );
	auto* second = block( "2" );
	EXPECT_TRUE( first && second );
	if ( !first || !second ) return;
	bench.select( *first );
	bench.run( "set metadata/physics/gravity [ 0, -2, 0 ]" );
	bench.select( *second );
	bench.run( "delete" );
	bench.select( *map );
	bench.run( "set metadata/graph/renderer/filter \"nearest\"" );
	bench.run( "mesh move 3 6 1 0" ); // the map made again
	first = block( "1" );
	EXPECT_TRUE( first != NULL );
	if ( first ) EXPECT_NEAR( limen::vector::decode( limen::property::get( *first, "physics.gravity" ), pod::Vector3f{} ).y, -2.0f, 1.0e-5f );
	EXPECT_TRUE( block( "2" ) == NULL );
	bench.select( *map );
	EXPECT_EQ( bench.run( "get metadata/graph/renderer/filter" ), limen::stl::string( "\"nearest\"" ) );
	bench.run( "save" );
	auto file = bench.read( scene );
	auto& graph = file["entities"]["1"]["metadata"]["graph"];
	EXPECT_NEAR( graph["nodes"]["1"]["metadata"]["physics"]["gravity"][1].as<float>( 0.0f ), -2.0f, 1.0e-5f );
	EXPECT_TRUE( graph["nodes"]["2"]["ignore"].as<bool>( false ) );
	EXPECT_EQ( graph["renderer"]["filter"].as<limen::stl::string>( "" ), limen::stl::string( "nearest" ) );
	map->queueDeletion();
})

// Mapping mode picks and edits a mapped object's faces, edges and vertices: a top extruded, still picked, its old rim's loop, a ring of sides cut through
// their middles and moved, a face removed, an edge collapsed; one undo each; saved with sound links (`test Editor`)
TEST(Editor_TheMappersElementsAreChanged, {
	Bench bench;
	useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto has = [&]( const limen::stl::string& output, const char* what ) { const bool found = output.find( what ) != limen::stl::string::npos; if ( !found ) LIMEN_MSG_ERROR( "{} has no {}", output, what ); return found; };
	bench.run( "mesh material" );
	EXPECT_TRUE( has( bench.run( "mesh box 0 0 0 2 2 2" ), "block 1 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh select 1 face 1" ), "element=face picked=1 chosen=1" ) ); // a box's top
	EXPECT_TRUE( has( bench.run( "mesh extrude 0 1 0" ), "1 face pulled out, 4 walls" ) );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "12 vertices, 20 edges, 10 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "chosen=1" ) );
	EXPECT_TRUE( has( bench.run( "mesh loop" ), "error: loop is of edges" ) );
	bench.run( "mesh select 1 edge 4" ); // the top's first edge, now around the middle
	EXPECT_TRUE( has( bench.run( "mesh loop" ), "4 edges chosen (the loop)" ) );
	bench.run( "mesh select 1 edge 8" ); // a vertical side edge
	EXPECT_TRUE( has( bench.run( "mesh ring" ), "4 edges chosen (the ring)" ) );
	EXPECT_TRUE( has( bench.run( "mesh connect" ), "4 edges made" ) );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "16 vertices, 28 edges, 14 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh nudge 0 0.5 0" ), "4 vertices moved" ) );
	bench.run( "undo" );
	bench.run( "undo" );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "12 vertices, 20 edges, 10 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "chosen=none" ) ); // renumbered by the restored bytes
	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "16 vertices, 28 edges, 14 faces" ) );
	bench.run( "mesh select 1 face 1" );
	EXPECT_TRUE( has( bench.run( "mesh remove" ), "1 of the faces taken out" ) );
	bench.run( "mesh select 1 edge 0" );
	EXPECT_TRUE( has( bench.run( "mesh collapse" ), "1 edge collapsed" ) );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "15 vertices, 27 edges, 13 faces" ) );
	EXPECT_TRUE( has( bench.run( "save" ), "map.geom" ) );
	pod::Geom geom;
	EXPECT_TRUE( limen::geom::read( bench.folder + "map.geom", geom ) );
	EXPECT_EQ( geom.objects.size(), (size_t) 1 );
	if ( !geom.objects.empty() ) {
		limen::stl::string problems;
		for ( const auto& p : limen::polymesh::validate( geom.objects[0].mesh, 1.0e9f ) ) problems += p + "; "; // links only: a face bent by a collapse is not flat
		EXPECT_EQ( problems, limen::stl::string() );
		float highest = -1; // the cut around the sides, moved up to 1.5
		for ( const auto& v : geom.objects[0].mesh.vertices ) if ( v.position.y > 1.0f && v.position.y < 2.0f ) highest = v.position.y;
		EXPECT_NEAR( highest, 1.5f, 1.0e-5f );
	}
	bench.run( "mesh element object" );
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( e->name() == "map" && limen::description::idOf( e->as<limen::Object>() ).starts_with( bench.folder ) ) e->queueDeletion(); } );
})

// the mapper's operations, each on its own block: a top inset then extruded, an edge bevelled, a block clipped to its lower then right half and mirrored back
// whole; a hole through a block, top and bottom inset and bridged; an open box thickened, a top sliced, a block cut across; a polygon prism, closed and open
// walls; a block minus another; textures fitted, turned and locked to a moved face; blend paint (`test Editor`)
TEST(Editor_TheMappersOperations, {
	Bench bench;
	useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto has = [&]( const limen::stl::string& output, const char* what ) { const bool found = output.find( what ) != limen::stl::string::npos; if ( !found ) LIMEN_MSG_ERROR( "{} has no {}", output, what ); return found; };
	// an object's line of `mesh list`
	const auto counts = [&]( uint32_t id ) {
		for ( const auto& line : limen::string::split( bench.run( "mesh list" ), "\n" ) ) if ( line.starts_with( FMT_FORMAT( "{} ", id ) ) ) { const auto at = line.find( ": " ); return at == limen::stl::string::npos ? line : line.substr( at + 2 ); }
		return limen::stl::string( "none" );
	};
	bench.run( "mesh material" );
	for ( const char* box : { "0 0 0 2 2 2", "4 0 0 6 2 2", "8 0 0 10 2 2", "14 0 0 16 2 2", "18 0 0 20 2 2", "22 0 0 24 2 2", "26 0 0 28 2 2" } ) bench.run( FMT_FORMAT( "mesh box {}", box ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=7 " ) );

	bench.run( "mesh select 1 face 1" );
	EXPECT_TRUE( has( bench.run( "mesh inset 0.5" ), "1 face inset 0.5 m" ) );
	EXPECT_TRUE( has( bench.run( "mesh push 1" ), "1 face pulled out 1 m" ) );
	EXPECT_TRUE( has( counts( 1 ), "16 vertices, 28 edges, 14 faces" ) );

	bench.run( "mesh select 2 edge 0" );
	EXPECT_TRUE( has( bench.run( "mesh bevel 0.25" ), "1 edge bevelled 0.25 m" ) );
	EXPECT_TRUE( has( counts( 2 ), "10 vertices, 15 edges, 7 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "element=face picked=2 chosen=" ) ); // the chamfer picked

	bench.run( "mesh select 3 face 1" );
	EXPECT_TRUE( has( bench.run( "mesh clip 9 1 1 0 1 0 -1" ), "3 clipped" ) );
	EXPECT_TRUE( has( bench.run( "mesh clip 9 0 0 1 0 0 1" ), "3 clipped" ) );
	EXPECT_TRUE( has( counts( 3 ), "8 vertices, 12 edges, 6 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh mirror x" ), "3 mirrored" ) );
	EXPECT_TRUE( has( counts( 3 ), "12 vertices, 20 edges, 10 faces" ) );

	bench.run( "mesh select 4 face 0 1" );
	bench.run( "mesh inset 0.5" );
	EXPECT_TRUE( has( bench.run( "mesh bridge" ), "bridged by 4 faces" ) );
	EXPECT_TRUE( has( counts( 4 ), "16 vertices, 32 edges, 16 faces" ) );

	bench.run( "mesh select 5 face 1" );
	bench.run( "mesh remove" );
	bench.run( "mesh select 5 face 0 2 3 4 5" );
	EXPECT_TRUE( has( bench.run( "mesh thicken 0.1" ), "5 faces made 0.1 m thick" ) );
	EXPECT_TRUE( has( counts( 5 ), "16 vertices, 28 edges, 14 faces" ) );

	bench.run( "mesh select 6 face 1" );
	EXPECT_TRUE( has( bench.run( "mesh slice 2 2" ), "sliced 2 by 2 into 4 faces" ) );
	EXPECT_TRUE( has( counts( 6 ), "9 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh combine" ), "4 faces combined into 1" ) );
	EXPECT_TRUE( has( counts( 6 ), "6 faces" ) );

	bench.run( "mesh select 7 face 2" ); // a side, its middle half way up
	EXPECT_TRUE( has( bench.run( "mesh cut y" ), "7 cut" ) );
	EXPECT_TRUE( has( counts( 7 ), "12 vertices, 20 edges, 10 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh bridge" ), "error: a bridge is between two faces" ) );

	EXPECT_TRUE( has( bench.run( "mesh polygon 0 2 30 0 32 0 31 -2" ), "polygon 8 mapped, 3 points, 2 m high" ) );
	EXPECT_TRUE( has( counts( 8 ), "6 vertices, 9 edges, 5 faces" ) );
	bench.run( "mesh amount 0.5" );
	EXPECT_TRUE( has( bench.run( "mesh walls closed 0 3 34 0 38 0 38 -4 34 -4" ), "walls 9 mapped, 4 points, 3 m high" ) );
	EXPECT_TRUE( has( counts( 9 ), "16 vertices, 32 edges, 16 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh walls open 0 3 40 0 44 0" ), "walls 10 mapped" ) );
	EXPECT_TRUE( has( counts( 10 ), "8 vertices, 12 edges, 6 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh polygon 0 2 30 0 32 0" ), "error: a polygon is of three points or more" ) );
	// a block minus one overlapping it, which leaves the map: a notch out of its corner
	bench.run( "mesh box 50 0 0 52 2 2" );
	bench.run( "mesh box 51 1 1 53 3 3" );
	EXPECT_TRUE( has( bench.run( "mesh boolean subtract 11 12" ), "11 less 12 (taken into it)" ) );
	EXPECT_TRUE( has( counts( 12 ), "none" ) );
	EXPECT_TRUE( has( counts( 11 ), "9 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh boolean union 11 11" ), "error: a boolean is of two" ) );
	bench.run( "mesh amount 0.25" );

	// textures: a side fitted once across, another at a metre per repeat turned a quarter; a top moved with the lock on carries its texture
	bench.run( "mesh box 60 0 0 62 3 4" );
	bench.run( "mesh select 13 face 2" );
	EXPECT_TRUE( has( bench.run( "mesh texture fit" ), "texture of 1 face: fit" ) );
	bench.run( "mesh box 64 0 0 66 2 2" );
	bench.run( "mesh select 14 face 1" );
	bench.run( "mesh lock on" );
	EXPECT_TRUE( has( bench.run( "mesh nudge 0.5 0 0" ), "4 vertices moved" ) );
	bench.run( "mesh select 13 face 3" );
	bench.run( "mesh texture scale 1 1" );
	EXPECT_TRUE( has( bench.run( "mesh texture turn 90" ), "texture of 1 face: turn" ) );
	EXPECT_TRUE( has( bench.run( "mesh texture spin" ), "error: no texture spin" ) );

	// blend paint: a dab at a block's corner paints corners within its radius, more near its middle; picked vertices painted outright, undone
	bench.run( "mesh box 70 0 0 72 2 2" );
	bench.run( "mesh brush radius 1.5" );
	bench.run( "mesh brush strength 1" );
	EXPECT_TRUE( has( bench.run( "mesh dab 70 2 2 1" ), "painted" ) );
	bench.run( "mesh select 15 vertex 0" );
	EXPECT_TRUE( has( bench.run( "mesh blend 0.5" ), "1 vertex painted 0.5" ) );
	bench.run( "undo" );
	bench.run( "mesh brush radius 1" );
	bench.run( "mesh brush strength 0.2" );
	// a model converted to a mapped object: the map itself, its 12-triangle block a box again, its default material written as an asset beside it
	{
		size_t uid = 0;
		limen::scene::current().process( [&]( limen::Entity* e ) { if ( e->name() == "map" && limen::description::idOf( e->as<limen::Object>() ).starts_with( bench.folder ) ) uid = e->uid(); } );
		EXPECT_GT( uid, (size_t) 0 );
		bench.run( "mesh box 80 0 0 81 1 1" );
		const auto convertOutput = bench.run( FMT_FORMAT( "mesh convert {}", uid ) );
		EXPECT_TRUE( has( convertOutput, "map made object 17" ) );
		EXPECT_TRUE( has( convertOutput, "triangles into" ) );
	}

	EXPECT_TRUE( has( bench.run( "save" ), "map.geom" ) );
	pod::Geom geom;
	EXPECT_TRUE( limen::geom::read( bench.folder + "map.geom", geom ) );
	for ( const auto& object : geom.objects ) EXPECT_EQ( limen::polymesh::validate( object.mesh ).size(), (size_t) 0 );
	for ( const auto& object : geom.objects ) if ( object.id == 15 ) {
		// the corner at 70, 2, 2 fully painted, corners a block edge (2 m) away not at all; vertex 0 as the dab left it, the undo took the 0.5 back
		size_t full = 0, none = 0;
		for ( const auto& v : object.mesh.vertices ) {
			const pod::Vector3f world = v.position + object.transform.position;
			if ( limen::vector::norm( world - pod::Vector3f{ 70, 2, 2 } ) < 1.0e-3f ) { EXPECT_NEAR( v.paint, 1.0f, 1.0e-5f ); ++full; }
			else if ( v.paint == 0.0f ) ++none;
		}
		EXPECT_EQ( full, (size_t) 1 ); EXPECT_EQ( none, (size_t) 7 );
	}
	for ( const auto& object : geom.objects ) {
		if ( object.id == 13 ) {
			EXPECT_NEAR( std::fabs( object.mesh.faces[2].mapping.scale.x ), 2.0f, 1.0e-4f ); EXPECT_NEAR( std::fabs( object.mesh.faces[2].mapping.scale.y ), 3.0f, 1.0e-4f );
			EXPECT_NEAR( std::fabs( object.mesh.faces[3].mapping.u.y ), 1.0f, 1.0e-4f ); // a side's u, turned a quarter, points up
		}
		if ( object.id == 14 ) EXPECT_NEAR( object.mesh.faces[1].mapping.offset.x, 65.0f - 0.5f, 1.0e-4f ); // world mapping at its origin, 65, less the move
	}
	// symmetry (the Cut tool's Ctrl+click): the side the normal faces kept and its mirror put in place of the other, joined at the plane
	{
		uint32_t id = 0;
		EXPECT_EQ( std::sscanf( bench.run( "mesh box 80 0 0 84 1 1" ).c_str(), "block %u mapped", &id ), 1 );
		bench.run( FMT_FORMAT( "mesh select {} face 0", id ) );
		EXPECT_TRUE( has( bench.run( "mesh symmetry 81 0.5 0.5 -1 0 0 1" ), "mirrored" ) );
		EXPECT_TRUE( has( counts( id ), "12 vertices, 20 edges, 10 faces" ) );
	}
	bench.run( "mesh element object" );
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( e->name() == "map" && limen::description::idOf( e->as<limen::Object>() ).starts_with( bench.folder ) ) e->queueDeletion(); } );
})

// a block's textures are world-aligned wherever its origin is, so neighbours line up, sized as its material says; one painted another material takes that
// one's size (`test Editor`)
TEST(Editor_ABlocksTexturesAreTheWorlds, {
	Bench bench;
	useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	pod::Material material;
	EXPECT_TRUE( limen::graph::writeMaterial( bench.folder + "two" LIMEN_PACK_SUFFIX, material, {}, { 2, 2 } ) );
	EXPECT_TRUE( limen::graph::writeMaterial( bench.folder + "half" LIMEN_PACK_SUFFIX, material, {}, { 0.5f, 0.5f } ) );
	bench.run( "mesh material ./two" LIMEN_PACK_SUFFIX );
	bench.run( "mesh box 0.5 0 0.5 1.5 1.25 2.5" ); // its origin, the base's middle: 1, 0, 1.5
	bench.run( "mesh box 1.5 0 0.5 2 1 1" );
	bench.run( "mesh paint 2 all ./half" LIMEN_PACK_SUFFIX );
	bench.run( "save" );
	pod::Geom geom;
	EXPECT_TRUE( limen::geom::read( bench.folder + "map.geom", geom ) );
	EXPECT_EQ( geom.objects.size(), (size_t) 2 );
	if ( geom.objects.size() == 2 ) for ( size_t o = 0; o < 2; ++o ) {
		const auto& object = geom.objects[o];
		const auto& mesh = object.mesh;
		const float size = o == 0 ? 2.0f : 0.5f;
		if ( o == 0 ) EXPECT_EQ( object.transform.position.x, 1.0f );
		for ( size_t f = 0; f < mesh.faces.size(); ++f ) {
			EXPECT_EQ( mesh.faces[f].mapping.scale.x, size );
			auto world = limen::polymesh::mappingOf( limen::polymesh::normal( mesh, (int32_t) f ) );
			world.scale = { size, size };
			for ( const auto v : limen::polymesh::verticesOf( mesh, (int32_t) f ) ) {
				const auto& local = mesh.vertices[v].position;
				const auto uv = limen::polymesh::uvOf( mesh.faces[f].mapping, local ), expected = limen::polymesh::uvOf( world, local + object.transform.position );
				EXPECT_NEAR( uv.x, expected.x, 1.0e-5f ); EXPECT_NEAR( uv.y, expected.y, 1.0e-5f );
			}
		}
	}
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( e->name() == "map" ) e->queueDeletion(); } );
})

// a block takes the mapper's tint, another object a colour of its own, and its node's draw object carries that colour (`test Editor`)
TEST(Editor_AMappedObjectIsItsColour, {
	Bench bench;
	useSceneFile( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	bench.run( "mesh material" );
	bench.run( "mesh tint 0.9 0.45 0.1" );
	bench.run( "mesh box 0 0 0 1 1 1" );
	bench.run( "mesh box 2 0 0 3 1 1" );
	bench.run( "mesh color 2 0.2 0.4 0.8 1" );
	bench.run( "mesh tint 1 1 1" ); // white again for other tests' blocks
	bench.run( "save" );
	pod::Geom geom;
	EXPECT_TRUE( limen::geom::read( bench.folder + "map.geom", geom ) );
	EXPECT_EQ( geom.objects.size(), (size_t) 2 );
	if ( geom.objects.size() == 2 ) {
		EXPECT_NEAR( geom.objects[0].color.y, 0.45f, 1.0e-6f );
		EXPECT_NEAR( geom.objects[1].color.z, 0.8f, 1.0e-6f );
	}
	limen::Object* map = NULL;
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( !map && e->name() == "map" ) map = &e->as<limen::Object>(); } );
	EXPECT_TRUE( map && limen::graph::instanceOf( *map ) );
	if ( map && limen::graph::instanceOf( *map ) ) {
		auto& root = *map; // its instance's root
		const int32_t index = limen::graph::nodeOf( limen::graph::modelOf( root ), "2" );
		EXPECT_GE( index, 0 );
		// its object as given to the renderer
		const pod::Instance::Object* object = NULL;
		if ( index >= 0 && limen::graph::hasObject( root, index ) ) for ( auto& item : limen::drawable::current().items ) if ( item.object == limen::graph::objectOf( root, index ) ) object = &item.value;
		EXPECT_TRUE( object != NULL );
		if ( object ) EXPECT_NEAR( object->color.z, 0.8f, 1.0e-6f );
	}
	limen::scene::current().process( [&]( limen::Entity* e ) { if ( e->name() == "map" ) e->queueDeletion(); } );
})

// the material editor writes a material asset from images in its slots, its fields and its size; one opened is changed and written again; an image becomes a
// material beside it (`test Editor`)
TEST(Editor_TheMaterialEditorMakesMaterials, {
	Bench bench;
	{
		pod::Image image;
		pod::Image::container_t pixels( 4 * 4 * 4, 180 );
		limen::image::load( image, pixels, { 4, 4 }, 8, 4 );
		EXPECT_TRUE( limen::image::save( image, bench.folder + "grid.png" ) );
	}
	const auto asset = bench.folder + "made" LIMEN_PACK_SUFFIX, image = bench.folder + "grid.png";
	const auto newOutput = bench.run( FMT_FORMAT( "material new {} map.albedo={} size=2 base=1,0.5,0.25,1 fRoughness=0.4 modeAlpha=mask", asset, image ) );
	EXPECT_TRUE( newOutput.starts_with( "wrote" ) );
	pod::Material material;
	limen::stl::vector<limen::graph::MaterialSlot> slots;
	EXPECT_TRUE( limen::graph::readMaterial( asset, material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
	EXPECT_NEAR( material.colorBase.y, 0.5f, 1.0e-6f );
	EXPECT_NEAR( material.factorRoughness, 0.4f, 1.0e-6f );
	EXPECT_EQ( material.modeAlpha, (int32_t) pod::Material::AlphaMode::MASK );
	EXPECT_EQ( limen::graph::materialSize( asset ).x, 2.0f );
	// opened, changed, written again: its image kept
	EXPECT_FALSE( bench.run( "material open " + asset ).starts_with( "error" ) );
	EXPECT_FALSE( bench.run( "material set size=3,1.5" ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material write" ).starts_with( "wrote" ) );
	EXPECT_TRUE( limen::graph::readMaterial( asset, material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
	EXPECT_EQ( limen::graph::materialSize( asset ).y, 1.5f );
	// invalid keys and sizes refused
	EXPECT_TRUE( bench.run( "material set map.nothing=" + image ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material set size=0" ).starts_with( "error" ) );
	// an image converted to a material beside it
	EXPECT_FALSE( bench.run( "material open " + image ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material write" ).starts_with( "wrote" ) );
	EXPECT_TRUE( limen::graph::readMaterial( bench.folder + "grid" LIMEN_PACK_SUFFIX, material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
})

// a model material's mask source and alpha mode set in the Materials tab are what it draws with after the next sync, the rest of it as it was, and are
// saved by name into its graph's `materials` delta (`test Editor`)
TEST(Editor_AModelMaterialsMaskAndAlphaAreKeptAndSaved, {
	Bench bench;
	auto& root = bench.root();
	const auto key = FMT_FORMAT( "zz bench paint {}", root.uid() ); // the model's own (a standalone asset's key is a URI)
	limen::graph::ownModel( bench.import ).materials = { key };
	bench.redescribe();
	root.getComponent<limen::graph::Importer>(); // its `graph.*` import table, as an entered instance has
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( root );
	{
		pod::Material paint;
		paint.colorBase = { 1, 1, 1, 1 };
		paint.maskReflection = pod::Material::Mask::B;
		resources.materials[key] = paint;
	}
	bench.select( root );
	// a field's row in the tab changed as a drag would, then let go
	const auto change = [&]( const char* tag, int32_t item ) {
		limen::editor::tick(); // builds the Materials tab
		limen::gui::Panel* field = NULL;
		for ( auto* r : limen::gui::roots() ) if ( !field && r && r->panel ) field = r->panel->find( FMT_FORMAT( "material:{}:{}", key, tag ) );
		EXPECT_TRUE( field != NULL );
		if ( !field ) return;
		limen::gui::Event event;
		event.type = "change";
		event.value = item;
		field->fire( event );
		limen::editor::tick(); // committed and synced
	};
	change( "mTint", pod::Material::Mask::G );
	change( "modeAlpha", 2 ); // "blend", after "default" and "opaque"
	const auto now = resources.materials.map.at( key );
	EXPECT_EQ( now.maskTint, pod::Material::Mask::G );
	EXPECT_EQ( now.modeAlpha, pod::Material::AlphaMode::BLEND );
	EXPECT_EQ( now.maskReflection, pod::Material::Mask::B );
	EXPECT_EQ( now.maskGlow, pod::Material::Mask::NONE );
	EXPECT_EQ( now.maskBlend, pod::Material::Mask::NONE );
	EXPECT_EQ( now.flags, 0 );
	EXPECT_NEAR( now.colorBase.y, 1.0f, 1.0e-6f );
	bench.run( "save" );
	auto file = bench.read( "owner.json" );
	auto& delta = file["metadata"]["graph"]["materials"]["0"];
	EXPECT_EQ( delta["mTint"].as<limen::stl::string>( "" ), limen::stl::string( "mask.g" ) );
	EXPECT_EQ( delta["modeAlpha"].as<limen::stl::string>( "" ), limen::stl::string( "blend" ) );
	resources.materials.erase( key );
})

#endif
