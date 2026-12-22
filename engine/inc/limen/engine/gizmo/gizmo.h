#pragma once

#include <limen/config.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/math/shapes.h>

namespace limen {
	// handles to move, turn and size a transform with the mouse: the arms (along an axis), squares (in a plane) and rings (about an axis) an editor shows over what is selected
	// what looks (an editor's camera, a player's) and what is moved are given: it is the editor's and could be a game's tool's
	namespace gizmo {
		enum class Mode : uint8_t { MOVE, TURN, SIZE };
		enum class Space : uint8_t { WORLD, LOCAL }; // the world's axes or the transform's (sizing is always its own)

		// where it is looked from, in the window's pixels (from the top left)
		struct LIMEN_API View {
			pod::Transform<> eye; // in the world
			float fov = 1.5f; // up and down, radians
			float aspect = 16.0f / 9.0f;
			pod::Vector2f size = { 1280, 720 };
			float height = 0; // an orthographic view's: how high it sees, metres (0: a perspective one, by its fov)
			float behind = 0; // (an orthographic view's: how far behind the eye it sees, its rays starting there)

			pod::Ray ray( const pod::Vector2f& pixel ) const;
			pod::Vector3f project( const pod::Vector3f& point ) const; // pixel x, y and how far in front (<= 0: behind)
			float pixel( const pod::Vector3f& point ) const; // how long a pixel is there
		};

		// the handles: an axis's arm or ring (0-2), the square of the plane across an axis (3-5), the middle (6)
		enum Handle : int { NONE = -1, X = 0, Y = 1, Z = 2, YZ = 3, XZ = 4, XY = 5, CENTRE = 6 };

		struct LIMEN_API Gizmo {
			Mode mode = Mode::MOVE;
			Space space = Space::WORLD;
			float length = 100.0f; // an arm, in pixels
			float reach = 7.0f; // how near the mouse is to a handle, in pixels
			float snaps[3] = { 0.25f, 0.2617994f, 0.1f }; // a move, a turn (15 degrees), a size, when snapping

			int hovered = NONE;
			int active = NONE;
			// at the press
			pod::Transform<> start;
			pod::Vector2f pressed = {};
			pod::Vector3f grabbed = {}; // where on the axis or plane the press was
			// a turn: by where the mouse is on the ring's plane, or (seen edge on at the press) by its angle about the middle on screen
			bool planar = false;
			pod::Vector3f last = {};
			float turned = 0.0f;
		};

		// what the mouse at `pixel` is over
		int LIMEN_API hover( Gizmo&, const View&, const pod::Transform<>& world, const pod::Vector2f& pixel );
		// a press: true when it is on a handle, which is then dragged
		bool LIMEN_API begin( Gizmo&, const View&, const pod::Transform<>& world, const pod::Vector2f& pixel );
		// where the transform is for the mouse at `pixel` (in the world)
		pod::Transform<> LIMEN_API drag( Gizmo&, const View&, const pod::Vector2f& pixel, bool snapping );
		void LIMEN_API end( Gizmo& );
		// over everything, through limen::gui (`toGui` from the window's pixels to the Gui's)
		void LIMEN_API draw( const Gizmo&, const View&, const pod::Transform<>& world, float toGui );
	}
}
