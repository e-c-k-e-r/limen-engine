#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/damage/damage.h>

namespace limen { namespace record { class Writer; class Reader; } }

// items and what holds them (limen::inventory): an item is stowed while held, out of the world until let out
namespace limen {
	// something to hold: taken by a use (by one that takes), stacked with its kind, held in hand by its slot
	namespace ItemBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// a sound its view's clip plays as it plays: `at` seconds into it, a sound (a view model's event: the 357's reload)
		struct LIMEN_API Cue { float at = 0.0f; limen::stl::string sound; static const limen::property::Table& properties(); };
		// a piece of what is shown in the middle of the screen while it is in hand (the HUD's): a part of a picture (`uv`, 0 to 1) or a font's `text`,
		// `size` the screen's height times, `at` from the middle in its own widths and heights (+y up), tinted; a portal gun's piece shown as its trigger
		// `portal` (1, 2) may (`when` 1) or may not (2) put its portal where it aims, else always
		struct LIMEN_API Reticle {
			limen::stl::string image, font, text;
			pod::Vector4f uv = { 0, 0, 1, 1 };
			float size = 32.0f, aspect = 1.0f; // (pixels high as the Gui draws at its scale 1; its width over its height)
			bool additive = false; // a picture that adds to what is behind it (Source's $additive): its brightness drawn as its alpha
			pod::Vector2f at = {};
			pod::Vector4f color = { 1, 1, 1, 1 };
			uint8_t portal = 0, when = 0;
			bool alone = false; // shown only while its gun fires that portal and not the other (a one-portal gun's both brackets)
			static const limen::property::Table& properties();
		};
		// a picture on its view model while it is in hand, at a node of its model and a place from it (Portal's gun's lights and insides): added to what is
		// behind, coloured by the trigger that fired last (`colors`: none yet, the first, the second; one with no alpha not shown; none: white), its
		// size and alpha from their first to their second and back a second each way (`flicker`: at random each frame); a flare (limen::inventory::flare,
		// a cleanser's) puts its size's second at `flare`, back at `fade` metres a second
		struct LIMEN_API Glow {
			limen::stl::string node, image;
			pod::Vector3f offset = {};
			pod::Vector2f size = { 0.05f, 0.05f }; // metres across, as its view is drawn
			pod::Vector2f alpha = { 1, 1 };
			bool flicker = false;
			limen::stl::vector<pod::Vector4f> colors;
			float flare = 0.0f, fade = 0.0f;
			static const limen::property::Table& properties();
		};
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string name; // as shown; its entity's when empty
			uint32_t slot = 0; // 1 to 9: held in hand, chosen by that key; 0 never in hand (a key, loot)
			uint32_t count = 1; // how many it is
			uint32_t stack = 1; // most in one: one of its kind given where one has room is added to it
			limen::stl::string kind; // what stacks with it; its name when empty
			bool take = true; // a use takes it, by one that takes
			bool touch = false; // touching it takes it, by one that takes (Source's weapons and ammo)
			uint32_t most = 0; // the most of its kind one holds (Source's ammo): what is past it is lost as it is taken, none taken at the most; 0 no limit
			bool unique = false; // one of its kind is all one holds: another is not taken (a tool)
			float heal = 0.0f; // health given to who takes it, and it is gone (a health kit): none taken at full health
			float armor = 0.0f; // armour given likewise, up to the most the taker holds (a battery)
			limen::stl::string sound; // heard by who takes it as it is taken (a weapon's pick up, ammo's, a battery's)
			// what a use of it does (in its holder's hand, the attack; inventory::use): health given, or all of it (`full`); a charged weapon's charge filled by
			// `charge` of it (1 full: the one emptiest); used, it is one less, and none of it to do, not used (System Shock 2's hypos, kits, batteries)
			struct { float heal = 0.0f; bool full = false; float charge = 0.0f; limen::stl::string sound; } use;
			bool keep = false; // never let go (the player's tools): not dropped, not given on
			limen::stl::vector<Reticle> crosshair; // its own in the middle of the screen while in hand; none: the HUD's
			bool stowed = false; // in something from its start (Dark's contained): out of the world until what holds it takes it
			// what it is in hand, seen from the player's eye (a view model): drawn over the world with its own field of view, its clips played as it is used
			struct {
				limen::stl::string model; // none: nothing shown
				limen::stl::string prefab = "/view.json"; // what it is made from under its model
				float fov = 0.0f; // its field of view, degrees up and down as the camera's; 0 the eye's
				pod::Vector3f offset = {}; // from the eye, metres: right, up, forward
				pod::Quaternion<> orientation = { 0, 0, 0, 1 }; // turned so in the eye's axes (a model that faces another way)
				// its clips by what it does (idle, draw, fire, fire2, empty, reload, hit, miss), one of them picked; a name without one plays the clip of that name
				limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> animations;
				limen::stl::unordered_map<limen::stl::string, limen::stl::vector<Cue>> sounds; // the sounds of its clips, by the clip's name, as they play
				struct { limen::stl::string node; pod::Vector3f offset = {}; } muzzle; // where its shots leave it: a node of its model, a place from it; none none
				limen::stl::vector<Glow> glows;
			} view;

			// runtime state, not properties
			struct {
				size_t holder = 0;
				bool out = false; // out of the world (its draws hidden, its body out of collisions and frozen)
				bool hand = false; // in its holder's hand: thawed
				bool froze = false; // it froze itself (stowed): only that is undone, not a freeze of another's (a region's far from the player)
				uint32_t category = 0; // its body's collision category before it was stowed
				bool categorized = false;
				float reach = 0.0f; // how far its body reached from its middle as it was stowed (what is let out is clear of the eye by it)
				size_t view = 0; // its view model's entity, while in the player's hand
				bool viewHidden = false; // its view hidden: the editor's eye is not the player's, or its pictures are still to come
				bool viewApplied = true; // that is so on all of its view's parts (some still loading as it was asked: asked again)
				double viewSince = 0.0; // when its view was made
				bool viewTextured = false; // its view's pictures were all made by its last tick (so the scene's images a frame takes hold them)
				bool attack = false; // its holder's attack held as it last ticked (a use is a press)
				limen::stl::string pending; // what its view is to play once its model is in
				limen::stl::vector<std::pair<double, limen::stl::string>> cues; // its playing clip's sounds still to come, by when
				struct { double last = -1.0, bob = 0.0; pod::Vector3f facing = {}; } sway; // its view's lag behind the eye and its bob
				double flared = -1.0; // when its glows last flared; less than 0 never
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// out of the world or back in it as `run.out` says, its ticks frozen while stowed and not in hand; false while it waits on its instance or body
		bool settle( limen::Object& );
		// what it stacks with
		const limen::stl::string& kindOf( limen::Object& );
		// its view model made, in front of `holder`'s eye (the player's, as it is taken in hand), or gone (NULL)
		void view( limen::Object&, limen::Object* holder );
	}

	// an item that shoots, strikes or throws while in hand: its trigger (its holder's attack and attack2, or limen::weapon::trigger), its clip and its
	// holder's ammo (items of a kind), reloads; Source's weapons' numbers by default (metres, seconds)
	namespace WeaponBehavior {
		enum Kind : uint8_t { NONE, HITSCAN, PROJECTILE, MELEE, THROWN, ZOOM, PORTAL };
		// a trigger's: what it does as it is pulled
		struct LIMEN_API Fire {
			uint8_t kind = NONE;
			float damage = 0.0f; // a bullet's or a strike's (a projectile's is its own)
			uint32_t hurts = limen::damage::BULLET; // its damage's kinds (limen::damage bits)
			uint32_t bullets = 1; // a shot's (a shotgun's pellets)
			float spread = 0.0f; // degrees across the cone they leave in (Source's VECTOR_CONE_nDEGREES)
			float range = 1440.0f; // metres a bullet goes, a strike reaches (Source's 56756 units)
			float rate = 0.5f; // seconds from a shot to the next
			float tap = 0.0f; // seconds from a shot to one pressed for again, when sooner than `rate` (the pistol's); 0 none
			bool automatic = false; // held, it fires again
			float impulse = 0.0f; // N s a bullet pushes what it hits (Source's BULLET_IMPULSE); a strike's pushes as its damage
			limen::stl::string ammo; // the kind of item it uses; none: it needs none
			// other ammo it takes, switched to in turn (System Shock 2's AP and HE rounds): kinds, and each one's damage by place (0 or none its own)
			limen::stl::vector<limen::stl::string> alternates;
			limen::stl::vector<float> alternateDamage;
			limen::stl::vector<uint32_t> alternateHurts; // and each one's damage's kinds, by place (0 or none its own: AP rounds pierce)
			uint32_t uses = 1; // ammo a shot
			int32_t clip = -1; // rounds a clip holds; -1 none, it uses its holder's ammo as it fires
			bool shares = false; // it fires from the first trigger's clip (a shotgun's second barrel)
			uint32_t brings = 0; // rounds its first holder is given as ammo (Source's default_clip of one without a clip: a grenade)
			uint32_t most = 0; // the most of its ammo one holds (Source's sk_max_*), for the ammo it gives; 0 no limit
			limen::stl::string projectile; // PROJECTILE and THROWN: a description launched; PORTAL: its portal's, made where its group has none of its kind
			int32_t group = 0; // PORTAL: its portals' group (limen::PortalBehavior's: Portal's linkage group); the first trigger places the first, the second the second
			float fov = 0.0f; // ZOOM: its holder's eye's field of view while it is pulled to (pulled again, back), degrees up and down
			float speed = 0.0f; // its speed, m/s
			limen::stl::string sound; // a shot's; a strike's that misses
			limen::stl::string hit; // a strike's that hits
			limen::stl::string hitWorld; // a strike's that hits what has no health (a wall: Source's melee_hit_world); none: `hit`
			limen::stl::string animation; // its view model's (`fire`)
			// its holder's view thrown a shot (degrees up, right, rolled; Source's ViewPunch): between min and max, and as it is held `climb` more up
			// (a third of it across, an eighth rolled, either way) by `climbs` seconds of it (a machine gun's)
			struct { pod::Vector3f min = {}, max = {}; float climb = 0.0f, climbs = 0.0f; } kick;
			float flash = 0.0f; // its muzzle's light at a shot (Source's dlight), its power; 0 none
			// its muzzle's flash at a shot: one of these pictures there, `size` metres across (as its view model is drawn), for a frame or so; none none
			struct { limen::stl::vector<limen::stl::string> images; float size = 0.1f; } muzzle;
			// once its shot's animation is done (`delay` seconds): its view plays this, and this sound (the shotgun's pump)
			struct { limen::stl::string animation, sound; float delay = 0.0f; } after;
			// before its shot: `delay` seconds from the pull, and this sound and its view's animation then (the AR2's energy ball's charge); 0 none.
			// And an effect (limen::particles) at its muzzle as it is told to charge (Charge: Portal's portal_1_charge, its gun on its pedestal)
			struct { limen::stl::string animation, sound, effect; float delay = 0.0f; } charge;
			// held, it winds up (its view's `windup`, kept at its end) and goes as it is let go, its charge then its swing (System Shock 2's melee:
			// shkmelee.cpp, its windup at the press, its swing at the release, the weapon striking some way into it)
			bool windsUp = false;
			// its holder's eye carried `by` metres forward over `out` seconds as it swings (its charge's start, else its shot's), then back over `back`
			// (System Shock 2's kMoWeaponSwing: the head 0.8 feet ahead over 0.6 s, back as its rest's 0.8 s); 0 none
			struct { float by = 0.0f, out = 0.0f, back = 0.0f; } lunge;
			// a bullet's or a strike's mark where it hits what does not move: one of its surface's pictures (`default`: any other's), `size` metres across
			limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> decals;
			float decal = 0.12f;
			limen::stl::string tracer; // a streak from the muzzle to where a bullet goes, a picture; none: none
			uint32_t tracers = 1; // every how many bullets has one
			float tracerWidth = 0.015f; // its width, metres (Source's: under an inch; the AR2's gunship tracer a hand's)
			pod::Vector4f tint = { 1, 1, 1, 1 }; // a PORTAL shot's tracer's colour (it flies from the muzzle at `speed` and puts the portal as it gets there)
			limen::stl::string fizzle; // PORTAL: an effect (limen::particles) where its shot fits no portal (Portal's portal_1_badsurface)
			// PORTAL: an effect that flies with its shot, curving from along the aim onto where it goes (Portal's portal_1_projectile_stream, C_PortalBlast);
			// its tracer where there is none
			limen::stl::string stream;
		};
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			Fire primary, secondary;
			float reload = 1.5f; // seconds a reload takes; one round's when `single`
			bool single = false; // it loads a round at a time (a shotgun's)
			float reloadStart = 0.0f, reloadEnd = 0.0f; // one that loads a round at a time: seconds before its first round, after its last (its view's `reload start`, `reload end`)
			float deploy = 0.5f; // seconds from being taken in hand until it fires
			// what its holder (an NPC) plays in place of its own activities while it holds it, by them (Source's acttables: ACT_IDLE as ACT_IDLE_PISTOL)
			limen::stl::unordered_map<limen::stl::string, limen::stl::string> activities;
			struct { limen::stl::string empty, reload, deploy; } sounds; // as its trigger is pulled with nothing to fire; reloading; taken in hand
			// where its shots leave it and which way while nothing holds it (Fire, Fire2), in its own frame (its world model's muzzle)
			struct { pod::Vector3f at = {}, way = { 0, 0, 1 }; } barrel;

			// runtime state, not properties
			struct {
				int32_t clip[2] = { -1, -1 }; // rounds in its clips; -1 unfilled (full as it starts)
				double next = 0.0; // when it fires again
				double loaded = 0.0; // when its reload is done; 0 none
				bool down[2] = { false, false }; // its triggers held
				bool was[2] = { false, false }; // as they were at its last tick
				double since[2] = { 0.0, 0.0 }; // when each was pulled
				double after = 0.0; uint32_t afterOf = 0; // when its last shot's after comes, of which trigger; 0 none
				double charged = 0.0; uint32_t chargeOf = 0; // when a charged shot goes, of which trigger; 0 none
				bool wound[2] = { false, false }; // one that winds up: wound up by its trigger's pull, to go as it is let go
				uint32_t with[2] = { 0, 0 }; // which ammo each clip holds: 0 its own, then its alternates
				float unzoomed = 0.0f; // its holder's eye's field of view before it zoomed; 0 not zoomed
				bool reloading = false; // one that loads a round at a time is in its reload (its start played)
				bool pump = false; // its reload began from empty: its first trigger's after (a pump) once it is done
				uint32_t bullets = 0; // fired, for its tracers
				bool dry[2] = { false, false }; // pulled with nothing to fire: once a pull
				bool reloadHeld = false;
				bool hand = false; // in hand as it last ticked
				bool brought = false; // what it brings was given
				uint8_t last = 0; // which trigger fired last, 1 or 2; 0 none yet (Portal's gun's light)
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// it is being taken: a weapon of a kind its holder has gives its rounds as ammo and is gone (1), or is not taken when none could be (-1, Source's);
		// else (0) its first holder is given the rounds it brings
		int taken( limen::Object& holder, limen::Object& item );
	}

	// what an entity holds: what it starts with, what it takes, what it gives (a chest), what falls where it dies
	namespace InventoryBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			// what it starts with: a description (a file: `.json`, or a uri) made for it, else a target in its scene (a name, `#id`), taken where it is
			limen::stl::vector<limen::stl::string> items;
			bool takes = false; // a use of an item takes it (the player)
			bool gives = true; // a use of it gives what it holds to the user (a chest, a body), when the user takes and it does not
			bool drops = true; // where it dies, what it holds falls
			int32_t held = -1; // which of what it starts with is in hand, by its place; -1 none
			// the node of its model what is in its hand is shown on (an NPC's: Source's ValveBiped.Bip01_R_Hand), the item's own node of that name laid
			// on it (Source's bone merge), else its origin; none: what it holds is stowed (the player's is seen as its view)
			limen::stl::string hand;
			// what its hands carry (a prop the player's +use took up), 0 none: what is in its hand does not fire meanwhile, as Source's player with a
			// use entity runs no weapon (its +attack throws what is carried)
			size_t carrying = 0;

			// runtime state, not properties
			struct {
				limen::stl::vector<size_t> items; // uids, in order
				int32_t held = -1;
				limen::stl::vector<limen::stl::string> unresolved; // of `items`, still to be found or made
				bool started = false; // `items` taken in
				double since = 0.0; // when it started looking for them
				bool dropped = false; // its death's drop is done
				size_t lowered = 0; // what is in its hand, put away while its hands carry (Source's player holsters it, and draws it again after)
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
