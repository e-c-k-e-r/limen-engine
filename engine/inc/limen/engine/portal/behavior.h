#pragma once

#include <limen/utils/renderer/backend.h>

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/memory/unordered_set.h>

#include <functional>

namespace pod { struct PhysicsBody; }

namespace limen { namespace record { class Writer; class Reader; } }

// portals: an opening on a surface that leads to its partner's (limen::physics::addPortal): bodies pass it and come out of the partner turned as
// it faces, rays go through it, the eye sees through it. Portal's prop_portal and the gun's portals are these
namespace limen {
	// its transform: +z out of the surface it is on, +y its up; its middle on the surface
	namespace PortalBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string partner; // the portal it leads to (a name, #id or class); none: it leads nowhere
			// or by group (Portal's linkage group, 0 and up; -1: by `partner`): it leads to the open one of its group that is the other of the two (`second`)
			int32_t group = -1;
			bool second = false;
			bool open = true; // closed: it is the surface it is on
			pod::Vector2f size = { 1.6256f, 2.7432f }; // (m) its opening, wide and high: Portal 1's 64 by 108 units
			bool rectangle = false; // seen through all of its rectangle (a doorway), else the oval in it (Portal 1's); with no frame (no ramp, no colour) a seamless way through
			// its frame round its opening (Portal's fire): a noise picture scrolled two ways through the colours of a ramp (a row of them, dark to
			// bright), `brightness` times; no noise: the engine's; no ramp: one made of its colour (w: how strong); neither: no frame
			pod::Vector4f color = {};
			limen::stl::string noise, ramp;
			float brightness = 4.0f;
			limen::stl::string edge; // an effect (limen::particles::effect: Portal's portal_1_edge) sent out round its opening while it is open; none: none
			float depth = 2.0f; // (m) how far behind it what is in it may reach
			// (m/s) out of it while it faces up (within 45 degrees) at least this fast upwards: Portal 1's 50 units/s, 225 when in by one that
			// faces up too, 300 for a character; out of it no faster than `fastest` (1000 units/s); 0: none
			float rise = 1.27f, riseBetweenFloors = 5.715f, riseCharacter = 7.62f, fastest = 25.4f;
			float opening = 0.25f; // seconds its frame takes to open out, and to close up where it was
			// (m) opened by SetActivatedState, it is put on the surface behind it within this, facing out of it (Portal's fixed portals, set into
			// their walls by prop_portal.cpp's InputSetActivatedState: 8 units); none there, on the one nearest its middle; 0: opened where it is
			float settle = 0.0f;
			// on what may move or go (anything but the world), Portal's way: it stays where it was put, and closes (fizzles) once a corner of it has
			// nothing behind it; riding, it goes with what it is on, and closes the same once it no longer fits on it
			bool rides = false;
			struct { limen::stl::string open, close, enter, exit, fizzle; } sounds; // as it opens; as it closes or leaves for another place (where it was); as the player goes in by it, comes out of it; as a cleanser closes it (none: `close`)
			struct { limen::stl::string open, close; } effects; // (limen::particles) likewise, where it is, where it was

			// runtime state, not properties: its physics portal, its partner's (resolved), where it was last given to the physics
			struct {
				uint32_t id = 0;
				const void* world = NULL; // (the physics world `id` is of)
				size_t partner = 0;
				bool placed = false;
				pod::Vector3f position = {};
				pod::Quaternion<> orientation = { 0, 0, 0, 1 };
				size_t edge = 0; // its edge's emitter (an entity's uid)
				bool shown = false; // open as it was last seen
				bool fizzled = false; // closed by a cleanser: heard so as it closes
				double opened = -1.0; // since when it opens out; and since when it closes up where it was (`left`)
				double closed = -1.0; pod::Transform<> left;
				struct { bool due = false; double when = 0.0; pod::Vector3f at = {}; pod::Quaternion<> orientation = { 0, 0, 0, 1 }; size_t by = 0; } pending; // a place after a shot's flight (by: the gun's uid)
				// what it rests on that may move or go (an entity's uid; 0: the world alone, nothing to watch), where it is on it, when it was last looked behind
				struct { size_t uid = 0; pod::Transform<> on; double tested = 0.0; } surface;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// its place, partner and state given to the physics (it moved: the gun placed it; a property changed); its partner's too
		void LIMEN_API update( limen::Object& );
		// its physics portal (pod::Portal::id), 0: none
		uint32_t LIMEN_API idOf( limen::Entity& );
		// the portal of a group that is the first or the second of its two, an open one first; none: NULL
		limen::Object* LIMEN_API find( int32_t group, bool second );
		// put where it is to be (the world's place and turn) and opened (a gun's placing), `after` seconds from now (its shot's flight); `by` a gun: its
		// OnPlacedSuccessfully as it gets there
		void LIMEN_API place( limen::Object&, const pod::Vector3f& at, const pod::Quaternion<>& orientation, float after = 0.0f, size_t by = 0 );
	}

	// a field what carries a portal gun passes without its portals (they close), and nothing loose passes whole (it is taken out): Portal's emancipation grid
	// (trigger_portal_cleanser). Its trigger tells it who comes in. OnFizzle: portals were closed; OnDissolve: something was taken out; OnDissolveBox: and it
	// was named `box`
	namespace CleanserBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool enabled = true;
			limen::stl::string box; // a name whose taking out is also told as OnDissolveBox (Portal's cubes are each named "box")
			limen::stl::vector<limen::stl::string> spares; // classes it lets through (Portal's g_pszPortalNonCleansable: its energy balls, doors, trains)

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		void LIMEN_API entered( limen::Object&, size_t uid );
	}

	// where no portal may be put while it is active (its body's box: Portal's func_noportal_volume); Activate, Deactivate, Toggle
	namespace NoPortalBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool active = true;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}

	// tells when a portal of its group is put where its box is (opened or placed there: Portal's func_portal_detector): OnStartTouchPortal1 (its
	// group's first), OnStartTouchPortal2 (second), OnStartTouchLinkedPortal (one leading on), OnStartTouchBothLinkedPortals (and its partner in it
	// too); Enable (a look at those there are now), Disable, Toggle
	namespace PortalDetectorBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool active = true;
			int32_t group = 0; // the portals' group it tells of; -1: any

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}

	namespace portal {
		// portal:Passed.%UID%, what passed's: it went in by one and out of the other (their uids)
		struct LIMEN_API Passed {
			size_t from = 0, to = 0;
			static const limen::property::Table& properties();
		};
		// a point no portal may cover (in an active NoPortal volume, a bumper's too)
		bool LIMEN_API refused( const pod::Vector3f& point );
		// a way across a portal, from its middle to its edge, that goes into an active NoPortal volume (one it starts in is not in its way: Portal's
		// TraceBumpingEntities, a func_portal_bumper's and a func_noportal_volume's): a fit moves it off
		bool LIMEN_API refused( const pod::Vector3f& from, const pod::Vector3f& to );
		// whether a portal's shot from `from` to `to` meets an enabled cleanser's bounds on the way, where first (Portal's TraceFirePortal: an
		// emancipation grill stops the shot, PORTAL_FIZZLE_CLEANSER)
		bool LIMEN_API cleansed( const pod::Vector3f& from, const pod::Vector3f& to, pod::Vector3f* at = nullptr );
		// the open portals' frames this frame, as world sprites (limen::renderer::WorldSprite::ramp's); an unpaired one's hole filled (its static)
		void LIMEN_API frames( limen::stl::vector<limen::renderer::WorldSprite>& out );
		// a group's portals closed (a cleanser's fizzle); false: none was open
		bool LIMEN_API close( int32_t group );
		// a portal may be put on what a ray met there (its body and feature): what is still, of a material that takes them (not NO_PORTAL)
		bool LIMEN_API takes( const pod::PhysicsBody&, uint32_t feature );
		// a portal's turn on a surface: +z out along `normal`, +y as near `up` as it can be on it
		pod::Quaternion<> LIMEN_API frame( const pod::Vector3f& normal, const pod::Vector3f& up );
		// a portal's place fitted on the surface it is on as Portal's VerifyPortalPlacement fits a fired or a fixed one: `at` (on it, `normal` out of
		// it, `up` its up) moved off what reaches into it across the surface (a floor its foot is in: FitPortalOnSurface's bumps), then out in
		// rings for an edge it overhangs, `clear` saying whether a middle will do (the other portal not overlapped); upright on a wall, its foot
		// within a unit and a half of the floor stood on it. False: it fits nowhere within its size
		bool LIMEN_API fit( pod::Vector3f& at, const pod::Vector3f& normal, const pod::Vector3f& up, const std::function<bool( const pod::Vector3f& )>& clear = {} );
		// how far a portal has opened out (0 to 1: its frame's and the view through it, as Portal's m_fOpenAmount), 0 closed
		float LIMEN_API openness( const limen::Object& portal );
	}
}
