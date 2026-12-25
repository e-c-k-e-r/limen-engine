#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/entity/entity.h>
#include <limen/utils/memory/vector.h>
#include <limen/ext/json/json.h>
#include <functional>

namespace limen {
	// the scene editor: the running game under Gui panels, its own camera, the simulation paused; F1 or `editor`
	namespace editor {
		bool LIMEN_API editing();
		// the context menu is up, out of the editor: +context (C) held, or the window it opened (an entity's tabs) still open; the mouse is free
		bool LIMEN_API context();
		// the context menu's window opened on an entity (its Entity and Materials tabs), out of the editor; false: none, editing, or no editor
		bool LIMEN_API inspect( limen::Object* entity );
		// the scene's controller while editing, else NULL
		limen::Object* LIMEN_API camera();
		void LIMEN_API open( bool );
		// adds what a file makes at the editor's pivot, undone and saved as any add: a model file as a model (`prop`: a game's, as its props spawn: held,
		// or a ragdoll), else a description; the result as the console says it ("error: ..." if not)
		limen::stl::string LIMEN_API add( const limen::stl::string& file, bool prop );

		// the camera circles `pivot` at `distance`, `yaw` about world up, `pitch` about its own right, radians
		struct LIMEN_API Orbit {
			pod::Vector3f pivot = {};
			float yaw = 0;
			float pitch = 0;
			float distance = 5;
		};
		pod::Transform<> LIMEN_API transformOf( const Orbit& );
		Orbit LIMEN_API orbitOf( const pod::Vector3f& eye, const pod::Vector3f& forward, float distance );
		// pitch about its right, yaw about world up, roll about its forward, radians; applied yaw, then pitch, then roll, as the camera turns
		pod::Vector3f LIMEN_API eulerOf( const pod::Quaternion<>& );
		pod::Quaternion<> LIMEN_API orientationOf( const pod::Vector3f& euler );

		// edits text that parses to `before` until it parses to `after`: members changed, added or erased, objects recursed into, arrays value by value;
		// what is unchanged stays as written. false, text untouched: an edit found no place, the text is not `before`
		bool LIMEN_API patchChanges( limen::stl::string& text, const ext::json::Value& before, const ext::json::Value& after );
		// a value on one line as the scene files write it, { "a": [ 1, 2 ] }; floats printed as floats
		limen::stl::string LIMEN_API dump( const ext::json::Value& );

		void LIMEN_API initialize();
		void LIMEN_API tick(); // after the physics join
		void LIMEN_API terminate();
	}
}
