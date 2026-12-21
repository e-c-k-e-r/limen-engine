#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/math/transform.h>
#include <uf/engine/entity/entity.h>
#include <uf/utils/memory/vector.h>
#include <uf/ext/json/json.h>
#include <functional>

namespace uf {
	// the scene editor: the running game under Gui panels, its own camera, the simulation paused; F1 or `editor`
	namespace editor {
		extern UF_API bool enabled; // engine.editor.enabled: F1 opens it
		bool UF_API editing();
		// the scene's controller while editing, else NULL
		uf::Object* UF_API camera();
		void UF_API open( bool );

		// the camera circles `pivot` at `distance`, `yaw` about world up, `pitch` about its own right, radians
		struct UF_API Orbit {
			pod::Vector3f pivot = {};
			float yaw = 0;
			float pitch = 0;
			float distance = 5;
		};
		pod::Transform<> UF_API transformOf( const Orbit& );
		Orbit UF_API orbitOf( const pod::Vector3f& eye, const pod::Vector3f& forward, float distance );
		// pitch about its right, yaw about world up, roll about its forward, radians; applied yaw, then pitch, then roll, as the camera turns
		pod::Vector3f UF_API eulerOf( const pod::Quaternion<>& );
		pod::Quaternion<> UF_API orientationOf( const pod::Vector3f& euler );

		// sets the value at `path` in a JSON file's text in place, comments and layout kept, adding missing keys; false if a non-object is in the way
		bool UF_API patch( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value );
		// an array's: appends after its last value, making the array if missing; erases the first value `which` matches, with its comma and line
		bool UF_API append( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value );
		bool UF_API erase( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const std::function<bool( const ext::json::Value& )>& which );
		// erases an object's member at `path` the same way; false if missing
		bool UF_API erase( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path );
		// edits text that parses to `before` until it parses to `after`: members changed, added or erased, objects recursed into, arrays value by value;
		// what is unchanged stays as written. false, text untouched: an edit found no place, the text is not `before`
		bool UF_API patchChanges( uf::stl::string& text, const ext::json::Value& before, const ext::json::Value& after );
		// a value on one line as the scene files write it, { "a": [ 1, 2 ] }; floats printed as floats
		uf::stl::string UF_API dump( const ext::json::Value& );

		void UF_API initialize();
		void UF_API tick(); // after the physics join
		void UF_API terminate();
	}
}
