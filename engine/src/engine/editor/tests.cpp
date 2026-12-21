#include <uf/engine/editor/editor.h>
#include <uf/utils/tests/tests.h>

// an orbit made from where a camera is and where it looks gives that camera back, unrolled (`test Editor`)
TEST(Editor_AnOrbitGivesBackTheCameraItWasMadeFrom, {
	const pod::Vector3f eye = { 1, 2, 3 };
	const pod::Vector3f forwards[] = { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 0, -1 }, { 0.3f, -0.8f, -0.5f }, { -1, 0.5f, 0.2f } };
	for ( auto forward : forwards ) {
		forward = uf::vector::normalize( forward );
		const auto orbit = uf::editor::orbitOf( eye, forward, 4.0f );
		const auto transform = uf::editor::transformOf( orbit );
		const auto axes = uf::transform::axes( transform );
		EXPECT_NEAR( axes.forward.x, forward.x, 1.0e-4f ); EXPECT_NEAR( axes.forward.y, forward.y, 1.0e-4f ); EXPECT_NEAR( axes.forward.z, forward.z, 1.0e-4f );
		EXPECT_NEAR( transform.position.x, eye.x, 1.0e-4f ); EXPECT_NEAR( transform.position.y, eye.y, 1.0e-4f ); EXPECT_NEAR( transform.position.z, eye.z, 1.0e-4f );
		EXPECT_NEAR( axes.right.y, 0.0f, 1.0e-4f ); // level
		EXPECT_GT( axes.up.y, 0.0f ); // and not upside down
	}
})

// a value is changed where the file says it, comments and all, and a missing key goes after its object's last member in the object's layout (`test Editor`)
TEST(Editor_APatchChangesOnlyWhatItSets, {
	auto patched = []( uf::stl::string text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value ) { EXPECT_TRUE( uf::editor::patch( text, path, value ) ); return text; };
	// in place, the comments kept
	EXPECT_EQ( patched( "{\n\t// a light\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"shadows\": false } // bright\n\t}\n}", { "metadata", "light", "power" }, "8" ),
		uf::stl::string( "{\n\t// a light\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 8, \"shadows\": false } // bright\n\t}\n}" ) );
	// what is missing, nested, on a line of its own
	EXPECT_EQ( patched( "{\n\t\"name\": \"Dev Light\",\n\t\"transform\": { \"position\": [ 0, 12, 2 ] }\n}", { "metadata", "light", "power" }, "6" ),
		uf::stl::string( "{\n\t\"name\": \"Dev Light\",\n\t\"transform\": { \"position\": [ 0, 12, 2 ] },\n\t\"metadata\": { \"light\": { \"power\": 6 } }\n}" ) );
	// on one line, after a trailing comma, past a comment, into nothing, and with Windows' line ends
	EXPECT_EQ( patched( "{ \"position\": [ 0, 12, 2 ] }", { "scale" }, "[ 1, 1, 1 ]" ), uf::stl::string( "{ \"position\": [ 0, 12, 2 ], \"scale\": [ 1, 1, 1 ] }" ) );
	EXPECT_EQ( patched( "{\n\t\"a\": 1,\n}", { "b" }, "2" ), uf::stl::string( "{\n\t\"a\": 1,\n\t\"b\": 2,\n}" ) );
	EXPECT_EQ( patched( "{\n\t\"a\": 1 // one\n}", { "b" }, "2" ), uf::stl::string( "{\n\t\"a\": 1, // one\n\t\"b\": 2\n}" ) );
	EXPECT_EQ( patched( "{}", { "a" }, "1" ), uf::stl::string( "{ \"a\": 1 }" ) );
	EXPECT_EQ( patched( "{\r\n\t\"a\": 1\r\n}", { "b" }, "2" ), uf::stl::string( "{\r\n\t\"a\": 1,\r\n\t\"b\": 2\r\n}" ) );
	// a value in the way of the path is replaced by the object it needs
	EXPECT_EQ( patched( "{ \"light\": null }", { "light", "power" }, "3" ), uf::stl::string( "{ \"light\": { \"power\": 3 } }" ) );
	uf::stl::string text = "[ 1 ]";
	EXPECT_FALSE( uf::editor::patch( text, { "a" }, "1" ) );

	ext::json::Value value;
	ext::json::decode( value, uf::stl::string( "{ \"position\": [ 0, 12.5, 2 ] }" ) );
	EXPECT_EQ( uf::editor::dump( value ), uf::stl::string( "{ \"position\": [ 0, 12.5, 2 ] }" ) );
	ext::json::Value third; third = 0.3f;
	EXPECT_EQ( uf::editor::dump( third ), uf::stl::string( "0.3" ) );
})

// a rotation shown as pitch, yaw and roll is the rotation it was (`test Editor`)
TEST(Editor_EulerAnglesGiveBackTheRotation, {
	const float D = 3.14159265f / 180.0f;
	const pod::Vector3f angles[] = { { 0, 0, 0 }, { 30 * D, 0, 0 }, { 0, 45 * D, 0 }, { 0, 0, 20 * D }, { -60 * D, 135 * D, 10 * D }, { 80 * D, -170 * D, -45 * D } };
	for ( const auto& angle : angles ) {
		const auto back = uf::editor::eulerOf( uf::editor::orientationOf( angle ) );
		EXPECT_NEAR( back.x, angle.x, 1.0e-4f ); EXPECT_NEAR( back.y, angle.y, 1.0e-4f ); EXPECT_NEAR( back.z, angle.z, 1.0e-4f );
	}
	// and turned as the camera is
	const uf::editor::Orbit orbit = { {}, 40 * D, -25 * D, 3 };
	const auto camera = uf::editor::transformOf( orbit ).orientation;
	const auto made = uf::editor::orientationOf( { -25 * D, 40 * D, 0 } );
	EXPECT_NEAR( std::fabs( uf::vector::dot( pod::Vector4f{ camera.x, camera.y, camera.z, camera.w }, pod::Vector4f{ made.x, made.y, made.z, made.w } ) ), 1.0f, 1.0e-4f );
})

// an array's value is added after its last, in its layout (one made where there is none), and one taken out goes with its comma and its line
TEST(Editor_AnArrayIsAddedToAndTakenFrom, {
	uf::stl::string text = "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 }, // the first\n\t\t{ \"filename\": \"./b.json\" }\n\t],\n\t\"metadata\": {}\n}";
	EXPECT_TRUE( uf::editor::append( text, { "assets" }, "{ \"filename\": \"./c.json\" }" ) );
	EXPECT_EQ( text, uf::stl::string( "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 }, // the first\n\t\t{ \"filename\": \"./b.json\" },\n\t\t{ \"filename\": \"./c.json\" }\n\t],\n\t\"metadata\": {}\n}" ) );
	const auto named = []( const char* file ) { return [file]( const ext::json::Value& v ) { return ext::json::isObject( v ) && v["filename"].as<uf::stl::string>( "" ) == file; }; };
	EXPECT_TRUE( uf::editor::erase( text, { "assets" }, named( "./b.json" ) ) );
	EXPECT_EQ( text, uf::stl::string( "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 }, // the first\n\t\t{ \"filename\": \"./c.json\" }\n\t],\n\t\"metadata\": {}\n}" ) );
	EXPECT_TRUE( uf::editor::erase( text, { "assets" }, named( "./c.json" ) ) ); // (the last: the comma before it goes)
	EXPECT_EQ( text, uf::stl::string( "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 } // the first\n\t],\n\t\"metadata\": {}\n}" ) );
	EXPECT_FALSE( uf::editor::erase( text, { "assets" }, named( "./z.json" ) ) );
	uf::stl::string flat = "{ \"a\": 1 }";
	EXPECT_TRUE( uf::editor::append( flat, { "assets" }, "\"./x.json\"" ) );
	EXPECT_EQ( flat, uf::stl::string( "{ \"a\": 1, \"assets\": [ \"./x.json\" ] }" ) );
	EXPECT_TRUE( uf::editor::append( flat, { "assets" }, "\"./y.json\"" ) );
	EXPECT_EQ( flat, uf::stl::string( "{ \"a\": 1, \"assets\": [ \"./x.json\", \"./y.json\" ] }" ) );
})

// a file's text is made to say what it should by what changed from what it said: a member changed, added or taken out where it is written, an object
// recursed into, an array written whole; its comments and layout kept, and nothing of it touched where nothing changed (`test Editor`)
TEST(Editor_ATextIsPatchedByWhatChangedFromWhatItSaid, {
	const uf::stl::string text = "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\" } }\n\t}\n}";
	// the text after what it says (parsed) is changed so
	const auto patched = []( const uf::stl::string& text, const std::function<void( ext::json::Value& )>& change ) {
		ext::json::Value before;
		ext::json::decode( before, text );
		auto after = before;
		change( after );
		auto out = text;
		EXPECT_TRUE( uf::editor::patchChanges( out, before, after ) );
		return out;
	};
	const auto without = []( ext::json::Value& object, const char* key ) { ( (ext::json::base_value&) object ).erase( key ); };
	// unchanged, its numbers the floats they are written as too: byte for byte
	EXPECT_EQ( patched( text, []( ext::json::Value& json ) {} ), text );
	EXPECT_EQ( patched( text, []( ext::json::Value& json ) { json["metadata"]["light"]["range"] = 0.3f; json["metadata"]["light"]["power"] = 6.0f; } ), text );
	// a scalar changed where it is
	EXPECT_EQ( patched( text, []( ext::json::Value& json ) { json["metadata"]["light"]["power"] = 8; } ),
		uf::stl::string( "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 8, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\" } }\n\t}\n}" ) );
	// nested, by a key with spaces
	EXPECT_EQ( patched( text, []( ext::json::Value& json ) { json["metadata"]["graph"]["renderer"]["cull mode"] = "front"; } ),
		uf::stl::string( "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"front\" } }\n\t}\n}" ) );
	// added after its object's last member, in its layout
	EXPECT_EQ( patched( text, []( ext::json::Value& json ) { json["metadata"]["graph"]["renderer"]["flip textures"] = true; json["type"] = "Object"; } ),
		uf::stl::string( "{\n\t// a light\n\t\"name\": \"Lamp\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"range\": 0.3, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\", \"flip textures\": true } }\n\t},\n\t\"type\": \"Object\"\n}" ) );
	// taken out with its comma, and its line when it is alone on it
	EXPECT_EQ( patched( text, [&]( ext::json::Value& json ) { without( json, "name" ); without( json["metadata"]["light"], "range" ); } ),
		uf::stl::string( "{\n\t// a light\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"color\": [ 1, 0.5, 0.25 ] }, // bright\n\t\t\"graph\": { \"renderer\": { \"cull mode\": \"none\" } }\n\t}\n}" ) );
	// an array that differs changed value for value where it is written (Editor_AnArraysValuesArePatchedWhereTheyAre)
	const uf::stl::string listed = "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t\"./b.json\"\n\t]\n}";
	EXPECT_EQ( patched( listed, []( ext::json::Value& json ) { json["assets"][1] = "./c.json"; } ), uf::stl::string( "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t\"./c.json\"\n\t]\n}" ) );
	// a text that is not what `before` says is left as it was
	ext::json::Value before, after;
	ext::json::decode( before, uf::stl::string( R"({ "name": "Lamp", "gone": 1 })" ) );
	ext::json::decode( after, uf::stl::string( R"({ "name": "Lamp" })" ) );
	auto out = text;
	EXPECT_FALSE( uf::editor::patchChanges( out, before, after ) );
	EXPECT_EQ( out, text );
})

// an array that changed is changed value for value where its text writes what it said: one that differs where it is, one taken out with its comma (and its line
// where nothing else is on it), one added after its last, the comments of what is kept kept; an object of entries added (entities by their IDs) is laid out over
// lines where what it is added to is (`test Editor`)
TEST(Editor_AnArraysValuesArePatchedWhereTheyAre, {
	const auto patched = []( const uf::stl::string& text, const std::function<void( ext::json::Value& )>& change ) {
		ext::json::Value before;
		ext::json::decode( before, text );
		auto after = before;
		change( after );
		auto out = text;
		EXPECT_TRUE( uf::editor::patchChanges( out, before, after ) );
		return out;
	};
	const uf::stl::string listed = "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t{ \"filename\": \"./b.json\", \"delay\": 2 }, // the second\n\t\t\"./c.json\"\n\t],\n\t\"position\": [ 0, 12, 2 ]\n}";
	EXPECT_EQ( patched( listed, []( ext::json::Value& json ) { json["assets"][1]["filename"] = "./d.json"; json["position"][1] = 11; } ),
		uf::stl::string( "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t{ \"delay\": 2, \"filename\": \"./d.json\" }, // the second\n\t\t\"./c.json\"\n\t],\n\t\"position\": [ 0, 11, 2 ]\n}" ) ); // (an object written whole: its keys in order)
	EXPECT_EQ( patched( listed, []( ext::json::Value& json ) { ( (ext::json::base_value&) json["assets"] ).erase( 1 ); json["assets"].emplace_back( "./e.json" ); } ),
		uf::stl::string( "{\n\t\"assets\": [\n\t\t\"./a.json\", // the first\n\t\t\"./c.json\",\n\t\t\"./e.json\"\n\t],\n\t\"position\": [ 0, 12, 2 ]\n}" ) ); // (its comment with it)
	// (nothing of it kept: written whole)
	EXPECT_EQ( patched( listed, []( ext::json::Value& json ) { json["assets"] = ext::json::array(); json["assets"].emplace_back( "./z.json" ); } ),
		uf::stl::string( "{\n\t\"assets\": [ \"./z.json\" ],\n\t\"position\": [ 0, 12, 2 ]\n}" ) );
	const auto entries = []( ext::json::Value& json ) { json["entities"]["1"]["name"] = "Lamp"; json["entities"]["2"]["name"] = "Shade"; };
	EXPECT_EQ( patched( "{\n\t\"name\": \"room\"\n}", entries ), uf::stl::string( "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Lamp\" },\n\t\t\"2\": { \"name\": \"Shade\" }\n\t}\n}" ) );
	EXPECT_EQ( patched( "{ \"name\": \"room\" }", entries ), uf::stl::string( "{ \"name\": \"room\", \"entities\": { \"1\": { \"name\": \"Lamp\" }, \"2\": { \"name\": \"Shade\" } } }" ) );
})

#if UF_USE_IMGUI
#include <uf/engine/scene/scene.h>
#include <uf/engine/object/object.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/property/property.h>
#include <uf/engine/property/declared.h>
#include <uf/engine/description/description.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/io/console.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>
#include <uf/engine/mapper/geom.h>
#include <uf/engine/gui/panel.h>
#include <uf/utils/image/image.h>
#include <filesystem>
#include <cmath>

namespace {
	// the editor open on a graph of one lamp (light.json's, a spot without shadows: a point light is not turned) under the scene, the graph's file in
	// user://tmp (what is saved of its node is written into it); the scene's file there too while it is (what a save writes is the scene's own files)
	struct Bench {
		const uf::stl::string folder = "user://tmp/editor_test/";
		uf::Object* owner = NULL; // (the root of the graph's instance)
		uf::graph::ImportContext import; // (what its model is made of: its importer's descriptions of its nodes)
		uf::stl::string sceneFile, sceneRoot;
		bool opened = false;
		explicit Bench( const char* owned = "{\n\t\"name\": \"bench\"\n}\n" ) { // (its graph's file)
			std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
			uf::vfs::mkdir( folder );
			write( "owner.json", owned );
			auto& scene = uf::scene::getCurrentScene();
			auto& system = scene.getComponent<uf::ObjectBehavior::Metadata>().system;
			sceneFile = system.filename;
			sceneRoot = system.root;
			system.filename = folder + "scene.json";
			system.root = folder; // (what its entities' files are read from: what is made beside it is made there)

			owner = new uf::Object;
			scene.addChild( *owner );
			owner->setName( "zz editor bench" );
			owner->initialize();
			owner->getComponent<uf::ObjectBehavior::Metadata>().system.filename = folder + "owner.json";
			// (its instance on it, by hand: what it was put in, its token, its model)
			auto& instance = owner->getComponent<uf::graph::Instance>();
			auto& holder = uf::graph::holderOf( import );
			instance.hold.home = &holder;
			instance.hold.alive = holder.getComponent<uf::graph::Resources>().mutex;
			uf::graph::tokenOf( *owner ); // (what it gives back is its own)
			{
				static size_t benches = 0;
				auto& model = uf::graph::ownModel( import );
				model.uri = FMT_FORMAT( "{}bench{}", folder, ++benches ); // (its nodes' IDs its own: another bench's edits and history are not its)
				model.root.children = { 0 };
				uf::graph::builderOf( import, model.nodes.emplace_back() ).name( "lamp" ).prefab( "/light.json" );
			}
			described();
			// (what its file says of its node: what it is said to be)
			ext::json::Value file;
			auto& light = file["metadata"]["graph"]["nodes"]["n0"]["metadata"]["light"];
			light["type"] = "spot";
			light["shadows"] = false;
			light["cascades"].emplace_back( 1 ); // (a list)
			light["cascades"].emplace_back( 2 );
			auto& origin = owner->getComponent<uf::description::Origin>();
			origin.description = uf::description::load( folder + "owner.json" ); // (a file placed whole: its ID its file, its nodes' its graph's)
			origin.fromFile = true;
			origin.own.emplace_back( std::make_shared<const uf::description::Description>( uf::description::fromJson( file ) ) );
			origin.over.emplace_back( origin.own.back().get() );
			uf::graph::process( *owner, 0, *owner );
			if ( lamp() ) lamp()->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );

			opened = !uf::editor::editing();
			if ( opened ) uf::console::execute( "editor on" );
		}
		~Bench() {
			if ( opened ) uf::console::execute( "editor off" );
			uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.filename = sceneFile;
			uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.root = sceneRoot;
			owner->queueDeletion();
			std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
		}
		void write( const uf::stl::string& name, const uf::stl::string& text ) {
			uf::vfs::write( folder + name, text.data(), text.size() );
			uf::description::forget( folder + name ); // (another test's of the name, read within the same second, is not this one)
		}
		uf::stl::string text( const uf::stl::string& name ) {
			uf::stl::vector<uint8_t> bytes;
			uf::vfs::read( folder + name, bytes );
			return uf::stl::string( bytes.begin(), bytes.end() );
		}
		ext::json::Value read( const uf::stl::string& name ) {
			ext::json::Value json;
			ext::json::decode( json, text( name ) );
			return json;
		}
		// its nodes the importer said since described, its instance's model that one
		void described() {
			uf::graph::describe( import );
			owner->getComponent<uf::graph::Instance>().model = import.model;
		}
		uf::Object& root() { return *owner; }
		uf::Object* lamp() { return uf::graph::entityOf( root(), 0 ); }
		// its node's delta, its layers as one (by its bytes)
		uf::stl::vector<uint8_t> delta() {
			const auto layers = uf::graph::deltasOf( root(), 0 );
			if ( layers.empty() ) return {};
			auto merged = *layers.front();
			for ( size_t i = 1; i < layers.size(); ++i ) uf::description::overlay( merged, *layers[i] );
			return uf::description::toStream( merged );
		}
		// a file of its own under the scene, placed as a file that lists it places it
		uf::Object* placed( const uf::stl::string& name ) {
			auto& child = uf::scene::getCurrentScene().loadChild( folder + name, false );
			child.getComponent<uf::description::Origin>().fromFile = true;
			child.initialize();
			return &child;
		}
		uf::stl::string run( const uf::stl::string& line ) { return uf::console::execute( "editor " + line ); }
		void select( uf::Object& entity ) { run( FMT_FORMAT( "select {}", entity.getUid() ) ); }
		// its region away (its node's entity taken out), and back (made again from its node and its delta)
		void away() { uf::graph::despawn( root(), 0 ); }
		void back() { uf::graph::spawn( root(), 0 ); }
		bool unsaved() { return run( "" ).find( "unsaved=0 " ) == uf::stl::string::npos; }
	};
	float powerOf( uf::Object& entity ) { return uf::property::get( entity, "light.power" ).as<float>( -1.0f ); }
	pod::Vector3f positionOf( uf::Object& entity ) { return entity.getComponent<pod::Transform<>>().position; }
}

// a node's light (a member of a list of it too) and where it was moved to are what it is made again with when its region comes back
// (`test Editor`)
TEST(Editor_ANodesEditSurvivesItsRegionsRespawn, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const float power = powerOf( *lamp );
	const auto was = bench.delta();
	EXPECT_NEAR( power, 100.0f, 1.0e-4f ); // (light.json's)
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.run( "set transform/rotation [ 0, 90, 0 ]" );
	bench.run( "set metadata/light/cascades/1 5" );
	const auto turned = lamp->getComponent<pod::Transform<>>().orientation;
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), uf::stl::string( "[ 1, 5 ]" ) );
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
	EXPECT_NEAR( std::fabs( q.x * turned.x + q.y * turned.y + q.z * turned.z + q.w * turned.w ), 1.0f, 1.0e-4f );
	bench.select( *lamp );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), uf::stl::string( "[ 1, 5 ]" ) ); // (the list whole)
	EXPECT_TRUE( bench.unsaved() ); // (still its edit, found again as its node's)

	// put back as it was loaded: its delta too
	bench.run( "revert" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), uf::stl::string( "[ 1, 2 ]" ) );
	EXPECT_TRUE( bench.delta() == was );
	EXPECT_FALSE( bench.unsaved() );
})

// a node's edit is its node's by its ID: its graph with its nodes in another order (read again) has it saved and undone on that node (`test Editor`)
TEST(Editor_ANodesEditIsKeptByItsID, {
	Bench bench;
	auto& root = bench.root();
	{
		auto& model = uf::graph::ownModel( bench.import );
		uf::graph::builderOf( bench.import, model.nodes.emplace_back() ).name( "other" ).id( { uf::description::Id::SOURCE, 12 } ); // (its importer's)
		model.root.children.emplace_back( 1 );
	}
	bench.described();
	uf::graph::process( root, 1, root );
	auto* lamp = bench.lamp();
	auto* second = uf::graph::entityOf( root, 1 );
	if ( !lamp || !second ) { EXPECT_TRUE( lamp && second ); return; }
	const auto id = uf::graph::idOf( uf::graph::modelOf( root ), 0 );
	const auto from = positionOf( *lamp ), still = positionOf( *second );
	bench.select( *lamp );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	// (read again in another order, its entities with their nodes)
	{ auto& nodes = uf::graph::ownModel( root ).nodes; std::swap( nodes[0], nodes[1] ); }
	uf::graph::setEntity( root, 0, second ); uf::graph::setEntity( root, 1, lamp );
	EXPECT_EQ( uf::graph::idOf( uf::graph::modelOf( root ), 1 ), id );
	bench.run( "save" );
	auto file = bench.read( "owner.json" );
	EXPECT_NEAR( file["metadata"]["graph"]["nodes"][id]["transform"]["position"][1].as<float>( 0.0f ), 2.0f, 1.0e-4f );
	EXPECT_FALSE( file["metadata"]["graph"]["nodes"].contains( "12" ) );
	bench.run( "undo" );
	const auto back = positionOf( *lamp ), kept = positionOf( *second );
	EXPECT_NEAR( back.x, from.x, 1.0e-4f ); EXPECT_NEAR( back.y, from.y, 1.0e-4f ); EXPECT_NEAR( back.z, from.z, 1.0e-4f );
	EXPECT_NEAR( kept.x, still.x, 1.0e-4f ); EXPECT_NEAR( kept.y, still.y, 1.0e-4f ); EXPECT_NEAR( kept.z, still.z, 1.0e-4f );
})

// what is changed is kept by its persistent ID: a node's graph read again with its nodes in another order has its edit, its undo, its redo and its revert
// still its, the other node's untouched (`test Editor`)
TEST(Editor_ANodesKeySurvivesItsReorder, {
	Bench bench;
	bench.run( "save" ); // (what earlier tests left of what is gone now: let go)
	auto& root = bench.root();
	{
		auto& model = uf::graph::ownModel( bench.import );
		uf::graph::builderOf( bench.import, model.nodes.emplace_back() ).name( "other" ).prefab( "/light.json" ).id( { uf::description::Id::SOURCE, 12 } );
		model.root.children.emplace_back( 1 );
	}
	bench.described();
	uf::graph::process( root, 1, root );
	auto* lamp = bench.lamp();
	auto* second = uf::graph::entityOf( root, 1 );
	if ( !lamp || !second ) { EXPECT_TRUE( lamp && second ); return; }
	second->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	const auto id = uf::description::idOf( *lamp );
	EXPECT_TRUE( id.ends_with( "#" + uf::graph::idOf( uf::graph::modelOf( root ), 0 ) ) ); // (its graph's file's, then its node's)
	const float power = powerOf( *lamp ), other = powerOf( *second );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	// (read again in another order, its entities with their nodes)
	{ auto& nodes = uf::graph::ownModel( root ).nodes; std::swap( nodes[0], nodes[1] ); }
	uf::graph::setEntity( root, 0, second ); uf::graph::setEntity( root, 1, lamp );
	EXPECT_EQ( uf::description::idOf( *lamp ), id );
	EXPECT_TRUE( bench.unsaved() );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_NEAR( powerOf( *second ), other, 1.0e-4f );
	EXPECT_FALSE( bench.unsaved() );
	bench.run( "redo" );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( powerOf( *second ), other, 1.0e-4f );
	{ const auto* deltas = root.getComponentPointer<uf::graph::Deltas>(); EXPECT_TRUE( deltas && deltas->nodes.count( uf::description::split( id ).second ) ); } // (its delta by its node's ID)
	bench.select( *lamp );
	bench.run( "revert" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_FALSE( bench.unsaved() );
})

// a node of a graph a node holds (a prop's model in a map) is its by the IDs on the way to it: its edit kept where the outer graph makes that graph from
// (its node's delta, as that graph's), saved there, and undone there while the outer node is away (`test Editor`)
TEST(Editor_ANestedNodesEditIsKeptByItsNodesIDs, {
	Bench bench;
	auto* lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	// (the lamp's entity holds an instance of a model of its own: its root, the outer node's entity)
	uf::graph::ImportContext inner;
	{
		auto& model = uf::graph::ownModel( inner );
		model.uri = bench.folder + "inner";
		model.root.children = { 0 };
		uf::graph::builderOf( inner, model.nodes.emplace_back() ).name( "bulb" ).id( { uf::description::Id::SOURCE, 21 } );
	}
	uf::graph::describe( inner );
	auto& instance = lamp->getComponent<uf::graph::Instance>();
	instance.model = inner.model;
	auto& holder = uf::graph::holderOf( inner );
	instance.hold.home = &holder;
	instance.hold.alive = holder.getComponent<uf::graph::Resources>().mutex;
	uf::graph::tokenOf( *lamp );
	uf::graph::process( *lamp, 0, *lamp );
	auto* bulb = uf::graph::entityOf( *lamp, 0 );
	if ( !bulb ) { EXPECT_TRUE( bulb != NULL ); return; }
	bulb->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	const auto outer = uf::graph::idOf( uf::graph::modelOf( bench.root() ), 0 );
	// (what the editor says of a root's nodes: its Deltas)
	const auto deltaAt = []( const uf::Object& root, const uf::stl::string& id ) -> const uf::description::Description* {
		const auto* deltas = root.getComponentPointer<uf::graph::Deltas>();
		if ( !deltas ) return NULL;
		const auto found = deltas->nodes.find( id );
		return found != deltas->nodes.end() ? found->second.get() : NULL;
	};
	// (among the deltas of the outer node's delta, by its ID)
	const auto keptAt = [&]( int axis ) { const auto* said = deltaAt( bench.root(), outer ); const auto* nested = said ? said->delta( { uf::description::Id::SOURCE, 21 } ) : NULL; return nested ? nested->transform.position[axis] : 0.0f; };
	bench.select( *bulb );
	bench.run( "set transform/position [ 4, 5, 6 ]" );
	EXPECT_NEAR( keptAt( 0 ), 4.0f, 1.0e-4f );
	{ const auto* said = deltaAt( *lamp, "21" ); EXPECT_TRUE( said != NULL ); if ( said ) EXPECT_NEAR( said->transform.position[2], 6.0f, 1.0e-4f ); } // (its instance's now too)
	bench.run( "save" );
	auto file = bench.read( "owner.json" );
	EXPECT_NEAR( file["metadata"]["graph"]["nodes"][outer]["metadata"]["graph"]["nodes"]["21"]["transform"]["position"][1].as<float>( 0.0f ), 5.0f, 1.0e-4f );
	bench.select( *bulb );
	bench.run( "set transform/position [ 7, 8, 9 ]" );
	EXPECT_NEAR( keptAt( 0 ), 7.0f, 1.0e-4f );
	bench.away();
	bench.run( "undo" );
	EXPECT_NEAR( keptAt( 0 ), 4.0f, 1.0e-4f );
	bench.back();
})

// an undo and a redo find the node made again, and one while its region is away changes what it is made with as it comes back (`test Editor`)
TEST(Editor_ANodesUndoWorksAfterRespawn, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const float power = powerOf( *lamp );
	const auto from = positionOf( *lamp );
	const auto was = bench.delta();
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
	EXPECT_TRUE( bench.delta() == was );
	EXPECT_FALSE( bench.unsaved() ); // (back to what was loaded)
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

	// the move undone while it is away: it comes back where it was, with its light as it was edited
	bench.away();
	bench.run( "undo" );
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( positionOf( *lamp ).z, from.z, 1.0e-4f );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );

	bench.select( *lamp );
	bench.run( "revert" );
	EXPECT_TRUE( bench.delta() == was );
	EXPECT_FALSE( bench.unsaved() );
})

// what was changed of a node whose region is away is saved from its delta into its graph's file, as `metadata.graph.nodes.<its ID>` (`test Editor`)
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
	const auto said = bench.run( "save" );
	EXPECT_TRUE( said.find( "wrote " + bench.folder + "owner.json" ) != uf::stl::string::npos );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "owner.json" );
	auto& node = file["metadata"]["graph"]["nodes"]["n0"];
	EXPECT_NEAR( node["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( node["transform"]["position"][1].as<float>( -1.0f ), 2.0f, 1.0e-4f );
	EXPECT_FALSE( node["transform"].contains( "rotation" ) ); // (not turned)
	EXPECT_EQ( uf::editor::dump( node["metadata"]["light"]["cascades"] ), uf::stl::string( "[ 1, 5 ]" ) ); // (a member of a list: the list whole)
	EXPECT_EQ( file["name"].as<uf::stl::string>( "" ), uf::stl::string( "bench" ) ); // (the rest of it kept)

	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
})

// a `system` property is saved where its file is read for it (its root, or its `system` block), not under its metadata: it is what the file loads as
// again (`test Editor`)
TEST(Editor_ASystemPropertySavedComesBack, {
	Bench bench;
	auto& scene = uf::scene::getCurrentScene();
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"shadows\": false } }\n}\n" );
	auto* lamp = bench.placed( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	bench.run( "set metadata/system/renderer/mode \"once\"" ); // (light.json's root says nothing of `renderer`: its `system` block)
	bench.run( "set metadata/system/transform/track true" ); // (light.json's root says its `transform`)
	EXPECT_EQ( uf::property::get( *lamp, "system.renderer.mode" ).as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "lamp.json" );
	EXPECT_EQ( file["system"]["renderer"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
	EXPECT_TRUE( file["transform"]["track"].as<bool>( false ) );
	EXPECT_FALSE( file["metadata"].contains( "system" ) );

	auto* again = scene.loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( again != NULL );
	if ( again ) {
		EXPECT_EQ( uf::property::get( *again, "system.renderer.mode" ).as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
		EXPECT_TRUE( uf::property::get( *again, "system.transform.track" ).as<bool>( false ) );
		again->queueDeletion();
	}
	lamp->queueDeletion();
})
namespace {
	// a scene file of the bench's of its own each run (what was added to the last is in the editor's history)
	uf::stl::string ownScene( Bench& bench, const char* text ) {
		static size_t runs = 0;
		const auto name = FMT_FORMAT( "scene{}.json", ++runs );
		bench.write( name, text );
		uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.filename = bench.folder + name;
		return name;
	}
	// the entity an editor line made ("added Light (1234)", "duplicated Light (1234)")
	uf::Object* madeBy( const uf::stl::string& said ) {
		const auto open = said.rfind( '(' ), close = said.rfind( ')' );
		if ( open == uf::stl::string::npos || close == uf::stl::string::npos || close < open ) return NULL;
		const size_t uid = (size_t) std::strtoull( said.substr( open + 1, close - open - 1 ).c_str(), NULL, 10 );
		return uid ? (uf::Object*) uf::scene::getCurrentScene().findByUid( uid ) : NULL;
	}
}

// what is added is one of the scene file's entities, by the file's next ID, written into it as it is saved (its next ID past it); an ID given is not given
// again, an undone one's neither (`test Editor`)
TEST(Editor_AddWritesAnInlineEntityWithTheNextIdAndAnIdIsNotGivenTwice, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\",\n\t\"next id\": 5,\n\t\"entities\": { \"3\": { \"name\": \"Three\" } }\n}\n" );
	auto* first = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( first != NULL );
	if ( !first ) return;
	EXPECT_EQ( uf::description::idOf( *first ), bench.folder + scene + "#5" );
	auto* second = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( second != NULL );
	if ( second ) EXPECT_EQ( uf::description::idOf( *second ), bench.folder + scene + "#6" );
	bench.run( "undo" );
	auto* third = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( third != NULL );
	if ( third ) EXPECT_EQ( uf::description::idOf( *third ), bench.folder + scene + "#7" ); // (6 was given: not again)
	bench.select( *first );
	bench.run( "set metadata/light/power 3" );
	bench.run( "save" );
	auto file = bench.read( scene );
	EXPECT_EQ( file["entities"]["5"]["imports"][0].as<uf::stl::string>( "" ), uf::io::resolveURI( "/light.json" ) ); // (as its description says it)
	EXPECT_NEAR( file["entities"]["5"]["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_TRUE( file["entities"].contains( "7" ) );
	EXPECT_FALSE( file["entities"].contains( "6" ) );
	EXPECT_EQ( file["entities"]["3"]["name"].as<uf::stl::string>( "" ), uf::stl::string( "Three" ) ); // (the rest kept)
	EXPECT_EQ( file["next id"].as<int>( 0 ), 8 );
	for ( auto* made : { first, third } ) if ( made ) made->queueDeletion();
})

// a duplicate is one of the scene file's entities of its own, what it is said as with what was changed of it (`test Editor`)
TEST(Editor_DuplicateCopiesItsDeltas, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	auto* original = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( original != NULL );
	if ( !original ) return;
	bench.select( *original );
	bench.run( "set metadata/light/power 4" );
	auto* copy = madeBy( bench.run( "duplicate" ) );
	EXPECT_TRUE( copy != NULL );
	if ( !copy ) return;
	EXPECT_NEAR( powerOf( *copy ), 4.0f, 1.0e-4f );
	EXPECT_EQ( uf::description::idOf( *copy ), bench.folder + scene + "#2" );
	bench.run( "save" );
	auto file = bench.read( scene );
	EXPECT_EQ( file["entities"]["2"]["imports"][0].as<uf::stl::string>( "" ), uf::io::resolveURI( "/light.json" ) );
	EXPECT_NEAR( file["entities"]["2"]["metadata"]["light"]["power"].as<float>( -1.0f ), 4.0f, 1.0e-4f );
	{
		// (a block made where there was none: each of its entities on a line of its own)
		uf::stl::vector<uint8_t> bytes;
		uf::vfs::read( bench.folder + scene, bytes );
		const uf::stl::string text( bytes.begin(), bytes.end() );
		size_t lines = 0;
		for ( const char* id : { "\"1\":", "\"2\":" } ) { const auto at = text.find( id ); lines += at != uf::stl::string::npos && text.rfind( '\n', at ) != uf::stl::string::npos && text.substr( text.rfind( '\n', at ) + 1, at - text.rfind( '\n', at ) - 1 ).find_first_not_of( "\t " ) == uf::stl::string::npos; }
		EXPECT_EQ( lines, (size_t) 2 );
	}
	original->queueDeletion();
	copy->queueDeletion();
})

// a property reset is what is under it again (what its file imports says), and its key is taken out of its file as it is saved, not set to that
// (`test Editor`)
TEST(Editor_AResetToThePrefabErasesTheKey, {
	Bench bench;
	bench.write( "bulb.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 50 } }\n}\n" );
	bench.write( "lamp.json", "{\n\t\"import\": \"./bulb.json\",\n\t\"metadata\": { \"light\": { \"power\": 70, \"shadows\": false } }\n}\n" );
	auto* lamp = bench.placed( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	EXPECT_NEAR( powerOf( *lamp ), 70.0f, 1.0e-4f );
	bench.select( *lamp );
	bench.run( "reset metadata/light/power" );
	EXPECT_NEAR( powerOf( *lamp ), 50.0f, 1.0e-4f );
	bench.run( "save" );
	auto file = bench.read( "lamp.json" );
	EXPECT_FALSE( file["metadata"]["light"].contains( "power" ) );
	EXPECT_FALSE( file["metadata"]["light"]["shadows"].as<bool>( true ) ); // (the rest kept)
	lamp->queueDeletion();
})

// a property reset to what it inherits (what its file imports says) is at its default: its row's reset hidden, and what it says it goes back to is that, not
// its table's default (`test Editor`)
TEST(Editor_AResetRowIsAtWhatItInherits, {
	Bench bench;
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 70 } }\n}\n" );
	auto* lamp = bench.placed( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	const auto reset = []() -> uf::gui::Panel* {
		uf::editor::tick(); // (its inspector made, and showing it as it is)
		for ( auto* root : uf::gui::roots() ) if ( auto* p = root && root->panel ? root->panel->find( "reset:light.power" ) : NULL ) return p;
		return NULL;
	};
	auto* button = reset();
	EXPECT_TRUE( button != NULL );
	if ( button ) {
		EXPECT_TRUE( button->visible ); // (70: what its file says over what it imports)
		EXPECT_EQ( button->tooltip, uf::stl::string( "Back to its default: 100" ) ); // (light.json's)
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

// `editor get` of a group of properties (metadata/light) says each of its members as a file says them; a member's path says that one (`test Editor`)
TEST(Editor_AGroupsGetSaysItsMembers, {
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
	EXPECT_EQ( light["type"].as<uf::stl::string>( "" ), uf::stl::string( "spot" ) ); // (by its name, as its file says it)
	EXPECT_EQ( uf::editor::dump( light["cascades"] ), uf::stl::string( "[ 1, 2 ]" ) );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), uf::stl::string( "[ 1, 2 ]" ) );
	EXPECT_EQ( bench.run( "get metadata/nothing" ), uf::stl::string( "null" ) );
})

// a property, a move and a node's delta undone and done again after a save are saved again as they are then: what was set set back as it was (`test Editor`)
TEST(Editor_AnUndoAndARedoAfterASaveAreSaved, {
	Bench bench;
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 70 } }\n}\n" );
	auto* lamp = bench.placed( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const auto from = positionOf( *lamp );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.run( "save" );
	const auto saved = [&]( float power, float y ) {
		auto file = bench.read( "lamp.json" );
		EXPECT_NEAR( file["metadata"]["light"]["power"].as<float>( -1.0f ), power, 1.0e-4f );
		EXPECT_NEAR( file["transform"]["position"][1].as<float>( -1.0f ), y, 1.0e-4f );
	};
	saved( 3.0f, 2.0f );
	bench.run( "undo" ); // (the move)
	bench.run( "undo" ); // (the power)
	EXPECT_NEAR( powerOf( *lamp ), 70.0f, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).y, from.y, 1.0e-4f );
	EXPECT_TRUE( bench.unsaved() );
	bench.run( "save" );
	saved( 70.0f, from.y );
	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	bench.run( "save" );
	saved( 3.0f, 2.0f );
	EXPECT_FALSE( bench.unsaved() );
	lamp->queueDeletion();

	// a node's: its delta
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
	EXPECT_NEAR( nodePower(), -1.0f, 1.0e-4f ); // (its delta says none: taken out)
	bench.run( "redo" );
	bench.run( "save" );
	EXPECT_NEAR( nodePower(), 5.0f, 1.0e-4f );
	EXPECT_NEAR( powerOf( *node ), 5.0f, 1.0e-4f );

	// an add and a take out: each undone and done again after a save, the file says it as it is then
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\",\n\t\"next id\": 1\n}\n" );
	const auto listed = [&]{ auto json = bench.read( scene ); return ext::json::isObject( json["entities"] ) && json["entities"].contains( "1" ); };
	EXPECT_TRUE( madeBy( bench.run( "add /light.json" ) ) != NULL );
	bench.run( "save" );
	EXPECT_TRUE( listed() );
	bench.run( "delete" );
	bench.run( "save" );
	EXPECT_FALSE( listed() );
	bench.run( "undo" ); // (the take out)
	bench.run( "save" );
	EXPECT_TRUE( listed() );
	bench.run( "redo" );
	bench.run( "save" );
	EXPECT_FALSE( listed() );
	bench.run( "undo" );
	bench.run( "undo" ); // (the add)
	bench.run( "save" );
	EXPECT_FALSE( listed() );
	bench.run( "redo" );
	bench.run( "save" );
	EXPECT_TRUE( listed() );
	EXPECT_FALSE( bench.unsaved() );
	const auto status = bench.run( "" );
	const auto at = status.find( "selected=" );
	auto* chosen = at == uf::stl::string::npos ? NULL : uf::scene::getCurrentScene().findByUid( (size_t) std::strtoull( status.c_str() + at + 9, NULL, 10 ) );
	if ( chosen && chosen != (uf::Entity*) &uf::scene::getCurrentScene() ) chosen->as<uf::Object>().queueDeletion(); // (the add: not the scene's)
})

// a node taken out stays out as its region comes back (its delta leaves it out), and an undo puts it back (`test Editor`)
TEST(Editor_ATakenOutNodeStaysOutAsItsRegionComesBack, {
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

// what is added or taken out, saved, then undone or done again, is saved as it is: a node left out and not, an add written, taken out and written again, and
// one of the file's own taken out and written again (`test Editor`)
TEST(Editor_WhatIsUndoneAfterASaveIsSavedToo, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\",\n\t\"next id\": 1\n}\n" );
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const auto id = uf::graph::idOf( uf::graph::modelOf( bench.root() ), 0 );
	const auto ignored = [&]{ auto json = bench.read( "owner.json" ); return json["metadata"]["graph"]["nodes"][id]["ignore"].as<bool>( false ); };
	const auto listed = [&]{ auto json = bench.read( scene ); return ext::json::isObject( json["entities"] ) && json["entities"].contains( "1" ); };
	bench.select( *lamp );
	bench.run( "delete" );
	bench.run( "save" );
	EXPECT_TRUE( ignored() );
	bench.run( "undo" );
	bench.run( "save" );
	EXPECT_FALSE( ignored() );
	EXPECT_FALSE( bench.read( "owner.json" ).contains( "metadata" ) ); // (nothing left of it)
	EXPECT_TRUE( madeBy( bench.run( "add /light.json" ) ) != NULL );
	bench.run( "save" );
	EXPECT_TRUE( listed() );
	bench.run( "undo" );
	bench.run( "save" );
	EXPECT_FALSE( listed() );
	bench.run( "redo" ); // (chosen as it is made again)
	bench.run( "save" );
	EXPECT_TRUE( listed() );
	bench.run( "delete" );
	bench.run( "save" );
	EXPECT_FALSE( listed() );
	bench.run( "undo" );
	bench.run( "save" );
	EXPECT_TRUE( listed() );
	EXPECT_EQ( bench.read( scene )["entities"]["1"]["imports"][0].as<uf::stl::string>( "" ), uf::io::resolveURI( "/light.json" ) );
	const auto status = bench.run( "" );
	const auto at = status.find( "selected=" );
	auto* chosen = at == uf::stl::string::npos ? NULL : uf::scene::getCurrentScene().findByUid( (size_t) std::strtoull( status.c_str() + at + 9, NULL, 10 ) );
	if ( chosen && chosen != (uf::Entity*) &uf::scene::getCurrentScene() ) chosen->as<uf::Object>().queueDeletion();
})

// a node the game takes out (an I/O Kill, broken) is gone: not made again as its region comes back, and a save of it says so (`test Record`)
TEST(Record_ANodeTheGameTookOutStaysOutAsItsRegionComesBack, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	lamp->queueDeletion();
	EXPECT_TRUE( uf::graph::gone( bench.root(), 0 ) );
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.away();
	EXPECT_FALSE( uf::graph::despawned( bench.root(), 0 ) && bench.lamp() );
	bench.back();
	EXPECT_TRUE( bench.lamp() == NULL );
	EXPECT_TRUE( uf::record::isGone( uf::record::gone() ) );
})

// what is exported as a prefab (one of a file's entities with what was changed of it, and what is under it) is what adding the prefab makes
// (`test Editor`)
TEST(Editor_AnExportedPrefabMakesTheSameEntity, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Lamp\", \"import\": \"/light.json\", \"metadata\": { \"light\": { \"power\": 9 } } },\n\t\t\"2\": { \"name\": \"Shade\", \"parent\": 1 }\n\t}\n}\n" );
	auto* room = bench.placed( "room.json" );
	EXPECT_TRUE( room != NULL );
	if ( !room ) return;
	uf::Object* lamp = NULL;
	room->process( [&]( uf::Entity* e ) { if ( !lamp && e->getName() == "Lamp" ) lamp = &e->as<uf::Object>(); } );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) { room->queueDeletion(); return; }
	bench.select( *lamp );
	bench.run( "set metadata/light/power 11" );
	const auto said = bench.run( "export prefab " + bench.folder + "prefabs" );
	EXPECT_TRUE( said.find( bench.folder + "prefabs/lamp.pack" ) != uf::stl::string::npos );
	auto* made = madeBy( bench.run( "add " + bench.folder + "prefabs/lamp.pack" ) );
	EXPECT_TRUE( made != NULL );
	if ( made ) {
		EXPECT_NEAR( powerOf( *made ), 11.0f, 1.0e-4f );
		EXPECT_EQ( made->getName(), uf::stl::string( "Lamp" ) );
		bool shaded = false;
		made->process( [&]( uf::Entity* e ) { shaded = shaded || e->getName() == "Shade"; } );
		EXPECT_TRUE( shaded ); // (what is under it, its own)
		bench.run( "undo" ); // (not to be saved)
	}
	bench.select( *lamp );
	bench.run( "revert" );
	room->queueDeletion();
})

// a save of what is as its files say it leaves them byte for byte: nothing changed, a property set to what its file says, a move back where it was (`test Editor`)
TEST(Editor_ASaveOfWhatIsAsItWasLeavesItsFilesAsTheyAre, {
	Bench bench;
	const uf::stl::string written = "{\n\t// a lamp, as a person wrote it\n\t\"import\": \"/light.json\",\n\t\"transform\": { \"position\": [ 0, 2, 0 ] },\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 70 } // bright\n\t}\n}\n";
	bench.write( "lamp.json", written );
	auto* lamp = bench.placed( "lamp.json" );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const auto owned = bench.text( "owner.json" );
	EXPECT_EQ( bench.run( "save" ), uf::stl::string( "nothing to save" ) );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 70" );
	bench.run( "set transform/position [ 0, 5, 0 ]" );
	bench.run( "set transform/position [ 0, 2, 0 ]" );
	EXPECT_TRUE( bench.unsaved() );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	EXPECT_EQ( bench.text( "lamp.json" ), written );
	EXPECT_EQ( bench.text( "owner.json" ), owned );
	lamp->queueDeletion();
})

// a property set, a move, an add, a take out and a node's delta, each saved into the file that says it (its comments, its layout and what was not changed as it
// was written), and what the files are read as again is what was saved (`test Editor`)
TEST(Editor_WhatIsSavedIsWhatTheFilesAreReadAsAgain, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t// the bench's scene\n\t\"name\": \"bench scene\",\n\t\"next id\": 4\n}\n" );
	bench.write( "lamp.json", "{\n\t// a lamp\n\t\"import\": \"/light.json\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 70, \"shadows\": false } // bright\n\t}\n}\n" );
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Shelf\", \"transform\": { \"position\": [ 1, 0, 0 ] } }, // a shelf\n\t\t\"2\": { \"name\": \"Crate\" } // to go\n\t}\n}\n" );
	auto* lamp = bench.placed( "lamp.json" );
	auto* room = bench.placed( "room.json" );
	auto* node = bench.lamp();
	EXPECT_TRUE( lamp && room && node );
	if ( !lamp || !room || !node ) return;
	uf::Object* shelf = NULL, *crate = NULL;
	room->process( [&]( uf::Entity* e ) { if ( e->getName() == "Shelf" ) shelf = &e->as<uf::Object>(); else if ( e->getName() == "Crate" ) crate = &e->as<uf::Object>(); } );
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
	auto* added = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( added != NULL );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	// (each where it is written, the rest as it was written)
	EXPECT_EQ( bench.text( "lamp.json" ), uf::stl::string( "{\n\t// a lamp\n\t\"import\": \"/light.json\",\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 9, \"shadows\": false } // bright\n\t}\n}\n" ) );
	EXPECT_EQ( bench.text( "room.json" ), uf::stl::string( "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Shelf\", \"transform\": { \"position\": [ 1, 3, 0 ] } } // a shelf\n\t}\n}\n" ) );
	EXPECT_TRUE( bench.text( scene ).starts_with( "{\n\t// the bench's scene\n\t\"name\": \"bench scene\",\n\t\"next id\": 5,\n\t\"entities\": {\n\t\t\"4\": " ) );
	// (what they are read as again)
	const auto* lampSaid = uf::description::load( bench.folder + "lamp.json" );
	auto* again = uf::scene::getCurrentScene().loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( lampSaid && again );
	if ( again ) { EXPECT_NEAR( powerOf( *again ), 9.0f, 1.0e-4f ); again->queueDeletion(); }
	const auto* roomSaid = uf::description::load( bench.folder + "room.json" );
	EXPECT_TRUE( roomSaid && roomSaid->entities.size() == 1 );
	if ( roomSaid && roomSaid->entities.size() == 1 ) EXPECT_NEAR( roomSaid->entities.front().transform.position.y, 3.0f, 1.0e-4f );
	const auto* sceneSaid = uf::description::load( bench.folder + scene );
	const auto* four = sceneSaid && !sceneSaid->entities.empty() ? &sceneSaid->entities.front() : NULL;
	EXPECT_TRUE( four && four->id.text() == "4" && four->prefabs.size() == 1 && four->prefabs.front()->source == uf::io::resolveURI( "/light.json" ) );
	if ( sceneSaid ) EXPECT_EQ( sceneSaid->nextId, (uint32_t) 5 );
	const auto* ownerSaid = uf::description::load( bench.folder + "owner.json" );
	const auto* delta = ownerSaid ? ownerSaid->delta( uf::description::Id::of( uf::graph::idOf( uf::graph::modelOf( bench.root() ), 0 ) ) ) : NULL;
	float power = -1.0f;
	EXPECT_TRUE( delta && uf::description::read( { delta }, "light.power", power ) );
	EXPECT_NEAR( power, 4.0f, 1.0e-4f );
	if ( added ) added->queueDeletion();
	lamp->queueDeletion();
	room->queueDeletion();
})

// a turn of what its file says turned as an axis and an angle is saved as one, which is what is read of it (an orientation beside it is not), an entity's and a
// node's; a move of what its file places by an offset from what is under it is saved placed outright (else read as that far again from it) (`test Editor`)
TEST(Editor_ATurnAndAnOffsetAreSavedAsTheirFilesSayThem, {
	Bench bench( "{\n\t\"name\": \"bench\",\n\t\"metadata\": { \"graph\": { \"nodes\": { \"n0\": { \"transform\": { \"rotation\": { \"axis\": [ 0, 1, 0 ], \"angle\": 0.5 } } } } } }\n}\n" );
	bench.write( "bulb.json", "{\n\t\"import\": \"/light.json\",\n\t\"transform\": { \"position\": [ 0, 5, 0 ] }\n}\n" );
	bench.write( "lamp.json", "{\n\t\"import\": \"./bulb.json\",\n\t\"transform\": { \"position\": [ 0, 1, 0 ], \"offset\": true, \"rotation\": { \"axis\": [ 1, 0, 0 ], \"angle\": 0.25 } }\n}\n" );
	auto* lamp = bench.placed( "lamp.json" );
	auto* node = bench.lamp();
	EXPECT_TRUE( lamp && node );
	if ( !lamp || !node ) return;
	EXPECT_NEAR( positionOf( *lamp ).y, 6.0f, 1.0e-4f );
	const auto yaw = []( const pod::Quaternion<>& q ) { return uf::editor::eulerOf( q ).y * 180.0f / 3.14159265f; };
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
	// (where it is made again; how it is turned as its file is read: a point light, as it starts, is not)
	auto* again = uf::scene::getCurrentScene().loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( again != NULL );
	if ( again ) { EXPECT_NEAR( positionOf( *again ).y, 7.0f, 1.0e-3f ); again->queueDeletion(); }
	const auto* turned = uf::description::load( bench.folder + "lamp.json" );
	EXPECT_TRUE( turned && ( turned->transformSet & uf::description::Description::ORIENTATION ) );
	if ( turned ) EXPECT_NEAR( yaw( turned->transform.orientation ), 90.0f, 0.05f );
	const auto owner = bench.read( "owner.json" );
	EXPECT_FALSE( owner["metadata"]["graph"]["nodes"]["n0"]["transform"].contains( "orientation" ) );
	const auto* said = uf::description::load( bench.folder + "owner.json" );
	const auto* delta = said ? said->delta( uf::description::Id::of( "n0" ) ) : NULL;
	EXPECT_TRUE( delta && ( delta->transformSet & uf::description::Description::ORIENTATION ) );
	if ( delta ) EXPECT_NEAR( yaw( delta->transform.orientation ), 60.0f, 0.05f );
	lamp->queueDeletion();
})

// a node its file places by an offset from where its importer put it, changed and made again as its region comes back, is where it was (the editor's delta puts
// it there outright, not that far again); its file keeps the offset (`test Editor`)
TEST(Editor_ANodePlacedByAnOffsetIsWhereItWasAsItIsMadeAgain, {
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
	const auto node = bench.read( "owner.json" )["metadata"]["graph"]["nodes"]["n0"];
	EXPECT_TRUE( node["transform"]["offset"].as<bool>( false ) );
	EXPECT_NEAR( node["transform"]["position"][1].as<float>( -1.0f ), 1.0f, 1.0e-4f );
	EXPECT_NEAR( node["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
})

// a node's delta is saved where its graph's root is said: under the entry of the file it is one of the entities of, not in a file of the root's own (`test Editor`)
TEST(Editor_ANodesDeltaIsSavedWhereItsGraphsRootIsSaid, {
	Bench bench;
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"7\": { \"name\": \"bench\" }\n\t}\n}\n" );
	const auto* room = uf::description::load( bench.folder + "room.json" );
	if ( !room || room->entities.size() != 1 ) { EXPECT_TRUE( room && room->entities.size() == 1 ); return; }
	// (the graph's root one of room.json's entities: room.json#7, its nodes' IDs under it)
	auto& origin = bench.root().getComponent<uf::description::Origin>();
	origin.description = &room->entities.front();
	origin.scope = bench.folder + "room.json";
	auto* lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_EQ( uf::description::idOf( *lamp ), bench.folder + "room.json#7/" + uf::graph::idOf( uf::graph::modelOf( bench.root() ), 0 ) );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "room.json" );
	EXPECT_NEAR( file["entities"]["7"]["metadata"]["graph"]["nodes"]["n0"]["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_FALSE( bench.read( "owner.json" ).contains( "metadata" ) );
})

// a node saying an ID another said first (it has none of its own) is changed and undone, taken out and put back, by its place in its graph's instance
// (`test Editor`)
TEST(Editor_ANodeOfNoIDOfItsOwnIsTakenOutAndPutBack, {
	Bench bench;
	auto& root = bench.root();
	{
		auto& model = uf::graph::ownModel( bench.import );
		for ( const char* name : { "first", "again" } ) {
			uf::graph::builderOf( bench.import, model.nodes.emplace_back() ).name( name ).prefab( "/light.json" ).id( { uf::description::Id::SOURCE, 12 } );
			model.root.children.emplace_back( (int32_t) model.nodes.size() - 1 );
		}
	}
	bench.described();
	for ( int32_t index : { 1, 2 } ) uf::graph::process( root, index, root );
	auto* again = uf::graph::entityOf( root, 2 );
	if ( !again ) { EXPECT_TRUE( again != NULL ); return; }
	again->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );
	EXPECT_EQ( uf::description::idOf( *again ), uf::stl::string( "" ) ); // (12 is the first's)
	const float power = powerOf( *again );
	bench.select( *again );
	bench.run( "set metadata/light/power 3" );
	EXPECT_NEAR( powerOf( *again ), 3.0f, 1.0e-4f );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *again ), power, 1.0e-4f );
	bench.run( "delete" );
	EXPECT_TRUE( uf::graph::entityOf( root, 2 ) == NULL );
	bench.run( "undo" );
	EXPECT_TRUE( uf::graph::entityOf( root, 2 ) != NULL );
	bench.run( "redo" );
	EXPECT_TRUE( uf::graph::entityOf( root, 2 ) == NULL );
	bench.run( "undo" );
	EXPECT_TRUE( uf::graph::entityOf( root, 2 ) != NULL );
})

// what was changed of one made from a file other scenes have too (a template, outside the scene's folder) is saved into a file of the scene's own that imports
// it, which the scene lists in its place; the scene's player (its world spawns it from its file, which is its ID) the same way, into the scene's own player
// file (`test Editor`)
TEST(Editor_ATemplatesEditIsSavedIntoAFileOfTheScenesOwn, {
	Bench bench;
	auto& scene = uf::scene::getCurrentScene();
	const uf::stl::string templates = "user://tmp/editor_test_templates/";
	std::filesystem::remove_all( uf::vfs::resolveBase( templates ).c_str() );
	uf::vfs::mkdir( templates );
	const auto put = [&]( const char* name, const uf::stl::string& text ) { uf::vfs::write( templates + name, text.data(), text.size() ); uf::description::forget( templates + name ); };
	const uf::stl::string lampText = "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 70 } }\n}\n";
	put( "lamp.json", lampText );
	put( "player.json", "{\n\t\"name\": \"Player\",\n\t\"import\": \"/light.json\"\n}\n" );
	const auto listing = ownScene( bench, FMT_FORMAT( "{{\n\t\"name\": \"bench scene\",\n\t\"assets\": [\n\t\t{{ \"filename\": \"{}lamp.json\", \"delay\": 2 }}, // the lamp\n\t\t\"./other.json\"\n\t]\n}}\n", templates ).c_str() );
	const auto made = [&]( const char* name ) {
		auto& entity = scene.loadChild( templates + name, false );
		entity.getComponent<uf::description::Origin>().fromFile = true; // (made as the file that lists it makes it; the player: as its world should spawn it)
		entity.initialize();
		return &entity;
	};
	auto* lamp = made( "lamp.json" );
	bench.select( *lamp );
	bench.run( "set metadata/light/power 9" );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	{
		uf::stl::vector<uint8_t> bytes;
		uf::vfs::read( templates + "lamp.json", bytes );
		EXPECT_EQ( uf::stl::string( bytes.begin(), bytes.end() ), lampText ); // (the template as it was)
	}
	EXPECT_EQ( bench.text( listing ), uf::stl::string( "{\n\t\"name\": \"bench scene\",\n\t\"assets\": [\n\t\t{ \"delay\": 2, \"filename\": \"./lamp.json\" }, // the lamp\n\t\t\"./other.json\"\n\t]\n}\n" ) );
	auto own = bench.read( "lamp.json" );
	EXPECT_EQ( own["import"].as<uf::stl::string>( "" ), templates + "lamp.json" );
	EXPECT_TRUE( bench.text( "lamp.json" ).find( '\r' ) == uf::stl::string::npos ); // (its lines ended as the data's are)
	EXPECT_NEAR( own["metadata"]["light"]["power"].as<float>( -1.0f ), 9.0f, 1.0e-4f );
	lamp->queueDeletion();
	// (the player, where the scene has none other)
	auto* player = made( "player.json" );
	if ( &scene.getPlayer() == player ) {
		EXPECT_EQ( uf::description::idOf( *player ), templates + "player.json" );
		bench.select( *player );
		bench.run( "set metadata/light/power 5" );
		bench.run( "save" );
		EXPECT_FALSE( bench.unsaved() );
		auto file = bench.read( "player.json" );
		EXPECT_EQ( file["import"].as<uf::stl::string>( "" ), templates + "player.json" );
		EXPECT_NEAR( file["metadata"]["light"]["power"].as<float>( -1.0f ), 5.0f, 1.0e-4f );
	}
	player->queueDeletion();
	std::filesystem::remove_all( uf::vfs::resolveBase( templates ).c_str() );
})

// a duplicate and an exported prefab carry what was changed of a script's properties (what nothing but it claims) as well as of a behavior's (`test Editor`)
TEST(Editor_ADuplicateAndAPrefabCarryAScriptsProperties, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	static const uf::property::Declared* table = []{
		uf::property::Declared made;
		made.table.name = "zzbench";
		ext::json::Value one; one = 1.0;
		made.add( "zzbench.speed", "how fast", uf::property::Type::FLOAT, false, one );
		return uf::property::declare( "test://editor_tests#zzbench", std::move( made ) );
	}();
	if ( !table ) { EXPECT_TRUE( table != NULL ); return; }
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\"\n}\n" );
	auto* lamp = bench.placed( "lamp.json" );
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	uf::property::attach( *lamp, *table );
	bench.select( *lamp );
	bench.run( "set metadata/zzbench/speed 9" );
	bench.run( "set metadata/light/power 4" );
	const auto speedOf = [&]( uf::Object& entity ) { uf::property::attach( entity, *table ); return uf::property::get( entity, "zzbench.speed" ).as<float>( -1.0f ); };
	auto* copy = madeBy( bench.run( "duplicate" ) );
	EXPECT_TRUE( copy != NULL );
	if ( copy ) {
		EXPECT_NEAR( speedOf( *copy ), 9.0f, 1.0e-4f );
		EXPECT_NEAR( powerOf( *copy ), 4.0f, 1.0e-4f );
		bench.run( "undo" );
	}
	bench.select( *lamp );
	const auto said = bench.run( "export prefab " + bench.folder + "prefabs" );
	EXPECT_TRUE( said.find( bench.folder + "prefabs/" ) != uf::stl::string::npos );
	const auto at = said.find( bench.folder + "prefabs/" ), end = said.find( ".pack", at );
	auto* added = at != uf::stl::string::npos && end != uf::stl::string::npos ? madeBy( bench.run( "add " + said.substr( at, end + 5 - at ) ) ) : NULL;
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

#endif

// the mapper: the first block makes the scene's map (map.geom beside its file, and one of its entities that loads it); what is mapped is undone and done
// again as the map was, a face painted, an object moved and taken out; a save writes the map as it is, read from its file again (`test Editor`)
TEST(Editor_TheMapperMapsIntoTheScenesMap, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto map = bench.folder + "map.geom";
	const auto has = [&]( const uf::stl::string& said, const char* what ) { const bool found = said.find( what ) != uf::stl::string::npos; if ( !found ) UF_MSG_ERROR( "{} has no {}", said, what ); return found; };
	bench.run( "mesh material" ); // (none: what the mapper paints with is kept between scenes, another test's too)
	EXPECT_TRUE( has( bench.run( "mesh box -2 0 -2 2 3 2" ), "block 1 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=1 unsaved=true" ) );
	EXPECT_TRUE( uf::vfs::exists( map ) );
	EXPECT_TRUE( uf::geom::held( map ) );
	EXPECT_TRUE( has( bench.run( "mesh room -8 0 -8 8 4 8" ), "room 2 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh paint 2 all tex://missing.png" ), "6 faces of 2 painted" ) );
	EXPECT_TRUE( has( bench.run( "mesh paint 2 9" ), "has no face 9" ) );
	bench.run( "undo" ); // (the paint)
	bench.run( "undo" ); // (the room)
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
	EXPECT_FALSE( uf::geom::held( map ) );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( map, saved ) );
	EXPECT_EQ( saved.objects.size(), (size_t) 2 );
	if ( saved.objects.size() == 2 ) {
		EXPECT_EQ( saved.objects[0].transform.position.x, 1.0f );
		const auto& room = saved.objects[1].mesh;
		EXPECT_EQ( room.materials.size(), (size_t) 1 );
		for ( const auto& face : room.faces ) EXPECT_EQ( face.material, 0 );
		EXPECT_GT( uf::vector::dot( uf::polymesh::normal( room, 0 ), pod::Vector3f{ 0, 1, 0 } ), 0.0f ); // (a room's floor faces up, into it)
	}
	auto file = bench.read( scene );
	EXPECT_TRUE( file["entities"].contains( "1" ) );
	EXPECT_EQ( file["entities"]["1"]["assets"][0]["filename"].as<uf::stl::string>( "" ), uf::stl::string( "./map.geom" ) ); // (as its description says it, from the scene's folder)
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" && uf::description::idOf( e->as<uf::Object>() ) == bench.folder + scene + "#1" ) e->queueDeletion(); } );
})

// in Mapping mode a mapped object's faces, edges and vertices are chosen and changed: a block's top pulled up (the face still chosen), its old rim's loop, a ring
// of its sides cut round through their middles and moved, a face taken out, an edge collapsed; each change one undo; saved, its links sound (`test Editor`)
TEST(Editor_TheMappersElementsAreChanged, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto has = [&]( const uf::stl::string& said, const char* what ) { const bool found = said.find( what ) != uf::stl::string::npos; if ( !found ) UF_MSG_ERROR( "{} has no {}", said, what ); return found; };
	bench.run( "mesh material" );
	EXPECT_TRUE( has( bench.run( "mesh box 0 0 0 2 2 2" ), "block 1 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh select 1 face 1" ), "element=face picked=1 chosen=1" ) ); // (a box's top)
	EXPECT_TRUE( has( bench.run( "mesh extrude 0 1 0" ), "1 face pulled out, 4 walls" ) );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "12 vertices, 20 edges, 10 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "chosen=1" ) );
	EXPECT_TRUE( has( bench.run( "mesh loop" ), "error: loop is of edges" ) );
	bench.run( "mesh select 1 edge 4" ); // (the top's first edge: now round the middle)
	EXPECT_TRUE( has( bench.run( "mesh loop" ), "4 edges chosen (the loop)" ) );
	bench.run( "mesh select 1 edge 8" ); // (an upright of the sides)
	EXPECT_TRUE( has( bench.run( "mesh ring" ), "4 edges chosen (the ring)" ) );
	EXPECT_TRUE( has( bench.run( "mesh connect" ), "4 edges made" ) );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "16 vertices, 28 edges, 14 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh nudge 0 0.5 0" ), "4 vertices moved" ) );
	bench.run( "undo" );
	bench.run( "undo" );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "12 vertices, 20 edges, 10 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "chosen=none" ) ); // (renumbered as its bytes have it)
	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "16 vertices, 28 edges, 14 faces" ) );
	bench.run( "mesh select 1 face 1" );
	EXPECT_TRUE( has( bench.run( "mesh remove" ), "1 of the faces taken out" ) );
	bench.run( "mesh select 1 edge 0" );
	EXPECT_TRUE( has( bench.run( "mesh collapse" ), "1 edge collapsed" ) );
	EXPECT_TRUE( has( bench.run( "mesh list" ), "15 vertices, 27 edges, 13 faces" ) );
	EXPECT_TRUE( has( bench.run( "save" ), "map.geom" ) );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( bench.folder + "map.geom", saved ) );
	EXPECT_EQ( saved.objects.size(), (size_t) 1 );
	if ( !saved.objects.empty() ) {
		uf::stl::string said;
		for ( const auto& p : uf::polymesh::validate( saved.objects[0].mesh, 1.0e9f ) ) said += p + "; "; // (its links: a face bent by a collapse is not flat)
		EXPECT_EQ( said, uf::stl::string() );
		float highest = -1; // (the cut round the sides, moved up to 1.5)
		for ( const auto& v : saved.objects[0].mesh.vertices ) if ( v.position.y > 1.0f && v.position.y < 2.0f ) highest = v.position.y;
		EXPECT_NEAR( highest, 1.5f, 1.0e-5f );
	}
	bench.run( "mesh element object" );
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" && uf::description::idOf( e->as<uf::Object>() ).starts_with( bench.folder ) ) e->queueDeletion(); } );
})

// the mapper's operations on blocks of their own: a top inset then pulled out, an edge bevelled, a block clipped to its lower half then its right, and
// mirrored back whole; a hole through a block (top and bottom inset, bridged), an open box thickened, a top sliced, a block cut across; a polygon's prism,
// walls round a square and along a line; a block less another; textures fitted, turned and locked to a face moved; blend paint (`test Editor`)
TEST(Editor_TheMappersOperations, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto has = [&]( const uf::stl::string& said, const char* what ) { const bool found = said.find( what ) != uf::stl::string::npos; if ( !found ) UF_MSG_ERROR( "{} has no {}", said, what ); return found; };
	// (an object's line of `mesh list`)
	const auto counts = [&]( uint32_t id ) {
		for ( const auto& line : uf::string::split( bench.run( "mesh list" ), "\n" ) ) if ( line.starts_with( FMT_FORMAT( "{} ", id ) ) ) { const auto at = line.find( ": " ); return at == uf::stl::string::npos ? line : line.substr( at + 2 ); }
		return uf::stl::string( "none" );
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
	EXPECT_TRUE( has( bench.run( "mesh" ), "element=face picked=2 chosen=" ) ); // (the chamfer chosen)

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

	bench.run( "mesh select 7 face 2" ); // (a side: its middle half way up)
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
	// (a block less one moved into it, the one taken out of the map: a notch out of its corner)
	bench.run( "mesh box 50 0 0 52 2 2" );
	bench.run( "mesh box 51 1 1 53 3 3" );
	EXPECT_TRUE( has( bench.run( "mesh boolean subtract 11 12" ), "11 less 12 (taken into it)" ) );
	EXPECT_TRUE( has( counts( 12 ), "none" ) );
	EXPECT_TRUE( has( counts( 11 ), "9 faces" ) );
	EXPECT_TRUE( has( bench.run( "mesh boolean union 11 11" ), "error: a boolean is of two" ) );
	bench.run( "mesh amount 0.25" );

	// (textures: a side fitted once over it, then a repeat a metre and turned a quarter; a top moved with the lock, its texture with it)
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

	// (blend paint: a dab at a block's corner paints the corners within its radius, more nearer its middle; the chosen painted outright, undone)
	bench.run( "mesh box 70 0 0 72 2 2" );
	bench.run( "mesh brush radius 1.5" );
	bench.run( "mesh brush strength 1" );
	EXPECT_TRUE( has( bench.run( "mesh dab 70 2 2 1" ), "painted" ) );
	bench.run( "mesh select 15 vertex 0" );
	EXPECT_TRUE( has( bench.run( "mesh blend 0.5" ), "1 vertex painted 0.5" ) );
	bench.run( "undo" );
	bench.run( "mesh brush radius 1" );
	bench.run( "mesh brush strength 0.2" );
	// (a model made a mapped object: the map itself, its block of twelve triangles a box again, its default material written as an asset beside it)
	{
		size_t uid = 0;
		uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" && uf::description::idOf( e->as<uf::Object>() ).starts_with( bench.folder ) ) uid = e->getUid(); } );
		EXPECT_GT( uid, (size_t) 0 );
		bench.run( "mesh box 80 0 0 81 1 1" );
		const auto said = bench.run( FMT_FORMAT( "mesh convert {}", uid ) );
		EXPECT_TRUE( has( said, "map made object 17" ) );
		EXPECT_TRUE( has( said, "triangles into" ) );
	}

	EXPECT_TRUE( has( bench.run( "save" ), "map.geom" ) );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( bench.folder + "map.geom", saved ) );
	for ( const auto& object : saved.objects ) EXPECT_EQ( uf::polymesh::validate( object.mesh ).size(), (size_t) 0 );
	for ( const auto& object : saved.objects ) if ( object.id == 15 ) {
		// (its corner at 70, 2, 2 painted all the way, those a block's edge off (2 m) none; vertex 0 as the dab left it: the undo took the 0.5 back)
		size_t full = 0, none = 0;
		for ( const auto& v : object.mesh.vertices ) {
			const pod::Vector3f world = v.position + object.transform.position;
			if ( uf::vector::norm( world - pod::Vector3f{ 70, 2, 2 } ) < 1.0e-3f ) { EXPECT_NEAR( v.paint, 1.0f, 1.0e-5f ); ++full; }
			else if ( v.paint == 0.0f ) ++none;
		}
		EXPECT_EQ( full, (size_t) 1 ); EXPECT_EQ( none, (size_t) 7 );
	}
	for ( const auto& object : saved.objects ) {
		if ( object.id == 13 ) {
			EXPECT_NEAR( std::fabs( object.mesh.faces[2].mapping.scale.x ), 2.0f, 1.0e-4f ); EXPECT_NEAR( std::fabs( object.mesh.faces[2].mapping.scale.y ), 3.0f, 1.0e-4f );
			EXPECT_NEAR( std::fabs( object.mesh.faces[3].mapping.u.y ), 1.0f, 1.0e-4f ); // (a side's u along it, turned a quarter: up it)
		}
		if ( object.id == 14 ) EXPECT_NEAR( object.mesh.faces[1].mapping.offset.x, 65.0f - 0.5f, 1.0e-4f ); // (the world's at its origin, 65, less where it went)
	}
	bench.run( "mesh element object" );
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" && uf::description::idOf( e->as<uf::Object>() ).starts_with( bench.folder ) ) e->queueDeletion(); } );
})

// a block's textures are the world's where it is mapped, wherever its origin is (blocks side by side line up), as big as its material says it is; one painted
// another is as big as that one (`test Editor`)
TEST(Editor_ABlocksTexturesAreTheWorlds, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	pod::Material material;
	EXPECT_TRUE( uf::graph::writeMaterial( bench.folder + "two.pack", material, {}, { 2, 2 } ) );
	EXPECT_TRUE( uf::graph::writeMaterial( bench.folder + "half.pack", material, {}, { 0.5f, 0.5f } ) );
	bench.run( "mesh material ./two.pack" );
	bench.run( "mesh box 0.5 0 0.5 1.5 1.25 2.5" ); // (its origin, its base's middle: 1, 0, 1.5)
	bench.run( "mesh box 1.5 0 0.5 2 1 1" );
	bench.run( "mesh paint 2 all ./half.pack" );
	bench.run( "save" );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( bench.folder + "map.geom", saved ) );
	EXPECT_EQ( saved.objects.size(), (size_t) 2 );
	if ( saved.objects.size() == 2 ) for ( size_t o = 0; o < 2; ++o ) {
		const auto& object = saved.objects[o];
		const auto& mesh = object.mesh;
		const float size = o == 0 ? 2.0f : 0.5f;
		if ( o == 0 ) EXPECT_EQ( object.transform.position.x, 1.0f );
		for ( size_t f = 0; f < mesh.faces.size(); ++f ) {
			EXPECT_EQ( mesh.faces[f].mapping.scale.x, size );
			auto world = uf::polymesh::mappingOf( uf::polymesh::normal( mesh, (int32_t) f ) );
			world.scale = { size, size };
			for ( const auto v : uf::polymesh::verticesOf( mesh, (int32_t) f ) ) {
				const auto& local = mesh.vertices[v].position;
				const auto uv = uf::polymesh::uvOf( mesh.faces[f].mapping, local ), expected = uf::polymesh::uvOf( world, local + object.transform.position );
				EXPECT_NEAR( uv.x, expected.x, 1.0e-5f ); EXPECT_NEAR( uv.y, expected.y, 1.0e-5f );
			}
		}
	}
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" ) e->queueDeletion(); } );
})

// a block is made in the mapper's tint, an object coloured another, and what draws it is that colour (its node's object's) (`test Editor`)
TEST(Editor_AMappedObjectIsItsColour, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	bench.run( "mesh material" );
	bench.run( "mesh tint 0.9 0.45 0.1" );
	bench.run( "mesh box 0 0 0 1 1 1" );
	bench.run( "mesh box 2 0 0 3 1 1" );
	bench.run( "mesh color 2 0.2 0.4 0.8 1" );
	bench.run( "mesh tint 1 1 1" ); // (white again: another test's blocks are not this one's colour)
	bench.run( "save" );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( bench.folder + "map.geom", saved ) );
	EXPECT_EQ( saved.objects.size(), (size_t) 2 );
	if ( saved.objects.size() == 2 ) {
		EXPECT_NEAR( saved.objects[0].color.y, 0.45f, 1.0e-6f );
		EXPECT_NEAR( saved.objects[1].color.z, 0.8f, 1.0e-6f );
	}
	uf::Object* map = NULL;
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( !map && e->getName() == "map" ) map = &e->as<uf::Object>(); } );
	EXPECT_TRUE( map && uf::graph::instanceOf( *map ) );
	if ( map && uf::graph::instanceOf( *map ) ) {
		auto& root = *map; // (the root of its instance)
		const int32_t index = uf::graph::nodeOf( uf::graph::modelOf( root ), "2" );
		EXPECT_GE( index, 0 );
		// its object as given to the renderer
		const pod::Instance::Object* object = NULL;
		if ( index >= 0 && uf::graph::hasObject( root, index ) ) for ( auto& item : uf::drawable::drawables().items ) if ( item.object == uf::graph::objectOf( root, index ) ) object = &item.value;
		EXPECT_TRUE( object != NULL );
		if ( object ) EXPECT_NEAR( object->color.z, 0.8f, 1.0e-6f );
	}
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" ) e->queueDeletion(); } );
})

// the material editor makes a material asset of images (its slots), what it says of its fields and how big it is; one opened is changed and written again; an
// image is made a material beside it (`test Editor`)
TEST(Editor_TheMaterialEditorMakesMaterials, {
	Bench bench;
	{
		uf::Image image;
		pod::Image::container_t pixels( 4 * 4 * 4, 180 );
		image.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
		EXPECT_TRUE( uf::image::save( image, bench.folder + "grid.png" ) );
	}
	const auto made = bench.folder + "made.pack", image = bench.folder + "grid.png";
	const auto said = bench.run( FMT_FORMAT( "material new {} map.albedo={} size=2 base=1,0.5,0.25,1 fRoughness=0.4 modeAlpha=mask", made, image ) );
	EXPECT_TRUE( said.starts_with( "wrote" ) );
	pod::Material material;
	uf::stl::vector<uf::graph::MaterialSlot> slots;
	EXPECT_TRUE( uf::graph::readMaterial( made, material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
	EXPECT_NEAR( material.colorBase.y, 0.5f, 1.0e-6f );
	EXPECT_NEAR( material.factorRoughness, 0.4f, 1.0e-6f );
	EXPECT_EQ( material.modeAlpha, (int32_t) pod::Material::AlphaMode::MASK );
	EXPECT_EQ( uf::graph::materialSize( made ).x, 2.0f );
	// (opened, changed, written again: its image kept)
	EXPECT_FALSE( bench.run( "material open " + made ).starts_with( "error" ) );
	EXPECT_FALSE( bench.run( "material set size=3,1.5" ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material write" ).starts_with( "wrote" ) );
	EXPECT_TRUE( uf::graph::readMaterial( made, material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
	EXPECT_EQ( uf::graph::materialSize( made ).y, 1.5f );
	// (what it is not told)
	EXPECT_TRUE( bench.run( "material set map.nothing=" + image ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material set size=0" ).starts_with( "error" ) );
	// (an image made a material beside it)
	EXPECT_FALSE( bench.run( "material open " + image ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material write" ).starts_with( "wrote" ) );
	EXPECT_TRUE( uf::graph::readMaterial( bench.folder + "grid.pack", material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
})
