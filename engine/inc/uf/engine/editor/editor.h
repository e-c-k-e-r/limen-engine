#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/math/transform.h>
#include <uf/engine/entity/entity.h>
#include <uf/utils/memory/vector.h>
#include <uf/ext/json/json.h>
#include <functional>

namespace uf {
	// the scene editor: the running game with panels over it (the Gui's), its own camera, the simulation paused (F1, or `editor`)
	namespace editor {
		extern UF_API bool enabled; // engine.editor.enabled: F1 opens it
		bool UF_API editing();
		// what the scene is looked from while editing (the scene's controller then), else NULL
		uf::Object* UF_API camera();
		void UF_API open( bool );

		// its camera circles a pivot it looks at from `distance`, turned `yaw` about the world's up and `pitch` about its own right (radians)
		struct UF_API Orbit {
			pod::Vector3f pivot = {};
			float yaw = 0;
			float pitch = 0;
			float distance = 5;
		};
		pod::Transform<> UF_API transformOf( const Orbit& );
		Orbit UF_API orbitOf( const pod::Vector3f& eye, const pod::Vector3f& forward, float distance );
		// pitch (about its right), yaw (about the world's up) and roll (about its forward) in radians, turned as the camera is: yaw, then pitch, then roll
		pod::Vector3f UF_API eulerOf( const pod::Quaternion<>& );
		pod::Quaternion<> UF_API orientationOf( const pod::Vector3f& euler );

		// sets the value at `path` in a JSON file's text where it is written (its comments, layout and the rest kept), adding the keys that are missing; false when it is not an object on the way
		bool UF_API patch( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value );
		// an array's: a value added after its last (the array made where there is none), and the first that `which` says taken out with its comma and its line
		bool UF_API append( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value );
		bool UF_API erase( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path, const std::function<bool( const ext::json::Value& )>& which );
		// an object's member at `path` taken out the same way; false when it is not there
		bool UF_API erase( uf::stl::string& text, const uf::stl::vector<uf::stl::string>& path );
		// the text of what `before` says (it, parsed) made to say what `after` says by those edits: members changed, added or taken out, an object's
		// recursed into, anything else (an array) written whole; what is the same is left as it is written. False, the text left alone: an edit found no
		// place (the text is not what `before` says)
		bool UF_API patchChanges( uf::stl::string& text, const ext::json::Value& before, const ext::json::Value& after );
		// a value on one line as the scene files write it ({ "a": [ 1, 2 ] }), a float as the float it is
		uf::stl::string UF_API dump( const ext::json::Value& );

		void UF_API initialize();
		void UF_API tick(); // after the physics join
		void UF_API terminate();
	}
}
