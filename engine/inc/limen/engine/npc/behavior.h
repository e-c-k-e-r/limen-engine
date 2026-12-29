#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/property/property.h>
#include <limen/engine/npc/npc.h>
#include <limen/engine/nav/nav.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/memory/unordered_map.h>

namespace limen { namespace record { class Writer; class Reader; } }

namespace limen {
	// what NPCs see and regard: its faction, where its eye is, whether it is hidden from them (Source's notarget). The player is one, and every NPC
	namespace ActorBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string faction;
			limen::stl::string kind; // its game's class (Source's classname): what a relationship may name it by
			pod::Vector3f eye = { 0, 1.6f, 0 }; // (m) over its place, in its own space; one with a camera is seen at its camera's
			bool hidden = false;
			static const limen::property::Table& properties();
		);
	}

	// an NPC: its senses, what it knows of others and how high it is on its guard, the behaviours that bid for its turn and the schedule of the one
	// that won, its aim (a model's bones turned) and its trigger (its weapon in hand)
	namespace NpcBehavior {
		// a cone it sees within: as wide across (degrees, whole) and high (0: any height, Source's), as far (m); what one seen in it is to it
		// (its awareness, 1 to 3); `alerts`: at which of its alertness (bits 0-3) it is used, all by default (Dark's NoAlert flags); `behind`:
		// measured from its back
		struct LIMEN_API Cone {
			float angle = 132.8f, height = 0.0f, range = 38.1f;
			uint8_t level = 3, alerts = 0x0f;
			bool behind = false;
			static const limen::property::Table& properties();
		};
		// how it regards one (a name, a faction, "!player"), over the factions' table
		struct LIMEN_API Regard {
			limen::stl::string who;
			limen::stl::string disposition = "hate";
			int32_t priority = 0;
			static const limen::property::Table& properties();
		};
		// a place on its model (a node by name, and where on it) its eye or a muzzle is
		struct LIMEN_API Place {
			limen::stl::string node;
			pod::Vector3f offset = {};
			static const limen::property::Table& properties();
		};
		// what it knows of another: how aware of it it is (0 to 3) and since when, when it last sensed it at all, where it is (followed for a
		// while after it is lost: free knowledge) and where to aim to hit it (its image through a portal, where it was seen through one)
		struct LIMEN_API Known {
			size_t uid = 0;
			uint8_t level = 0, peak = 0;
			double since = 0.0; // came to its level, or was last told of it at it
			double contact = -1.0, seen = -1.0, rising = -1.0; // sensed last, seen last, first sensed past 1 (its reaction's start)
			pod::Vector3f at = {}, aim = {};
			bool visible = false, through = false;
		};
		// a line it says as it comes to something (Portal's turret's: search, deploy, active, retire, tipped...), and how long it is quiet after
		struct LIMEN_API Line {
			limen::stl::string sound;
			float quiet = 1.75f;
			static const limen::property::Table& properties();
		};
		enum Changes : uint32_t { ON = 1 };
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			bool on = true; // off: it neither senses nor acts (Disable)
			float think = 0.1f; // seconds between its thinks while it is alert
			float idle = 0.3f; // and while it is not
			struct {
				limen::stl::vector<Cone> cones = { Cone{} }; // the first it is in is what it sees it as
				float every = 0.15f; // seconds between its looks
				bool portals = true; // through open portals too
				bool turns = false; // its cones turn with its aim (Dark's devices: a camera's head), else they are its body's
				float pitch = 0.0f; // (degrees) not its enemy further than `near` beyond this up or down off its facing (a floor turret's); 0 any
				float near = 1.6256f;
				// how much wider and further it sees at each alertness (Dark's AI_AlSnMul): angle, range
				pod::Vector2f boost[4] = { { 1, 1 }, { 1, 1 }, { 1.15f, 1.1f }, { 1.3f, 1.25f } };
			} sight;
			struct {
				float reach = 0.0f; // its hearing's reach, times a noise's (0: deaf)
				uint32_t kinds = limen::npc::COMBAT | limen::npc::WORLD | limen::npc::PLAYER | limen::npc::IMPACT | limen::npc::DANGER;
			} hearing;
			// how it comes to know one and forgets it: seconds to be seen at 2 (moderate), at 3 while calm, at 3 while alert (none within
			// `near` m); seconds at 1, 2, 3 before it falls a level; seconds it knows where one it lost goes; seconds it keeps one not sensed
			struct {
				float moderate = 0.0f, reaction = 0.3f, alerted = 0.1f, near = 0.0f;
				pod::Vector3f decay = { 4.0f, 8.0f, 45.0f };
				float free = 1.75f, forget = 60.0f;
				uint8_t floor = 0; // its alertness never falls below this once it has been at 3 (Dark's minRelax)
				uint8_t engage = 3; // how aware of one it is to make it its enemy
				bool hurts = true; // what hurts it is known to it at 3 (not Dark's cameras: AI_NoticeDmg)
			} memory;
			limen::stl::vector<Regard> relations;
			Place eye; // where it sees from (none: its actor eye)
			limen::stl::vector<Place> muzzles; // where its shots leave by, in turn (none: its eye)
			struct {
				limen::stl::string yaw, pitch; // its nodes turned about its model's up and right
				// its animator's parameters set to its turn off its rest (degrees), times `ways` (Source's aim_yaw, aim_pitch: its yaw the other way)
				struct { limen::stl::string yaw, pitch; pod::Vector2f ways = { 1, 1 }; } parameters;
				float speed = 120.0f; // degrees a second (0: at once)
				float follow = 0.0f; // else: the share of the way left it turns each second (a rocket turret's ease)
				pod::Vector2f yawLimits = { -60, 60 }, pitchLimits = { -15, 15 }; // its turns off its rest, degrees
				pod::Vector2f rest = {}; // where it faces with its nodes unturned, degrees yaw and pitch off its forward (a gun that faces aside at rest)
				float cone = 10.0f; // degrees off its enemy within which it fires
				bool spares = true; // its fire holds while one it likes is in its way (Source's soldiers'; its turrets' does not)
				pod::Vector2f sweep = { 60, 15 }, sweepRate = { 2, 1 }; // its search's reach to either side (degrees), and its rate (radians a second)
			} aim;
			limen::stl::unordered_map<limen::stl::string, limen::stl::vector<limen::stl::string>> activities; // clips by activity (Source's ACT_*)
			limen::stl::unordered_map<limen::stl::string, Line> lines; // what it says by what it comes to (limen::npc::line)
			struct { int32_t skin = -1; limen::stl::string sound; } death; // as it dies: its skin (-1 none), its sound
			// a beam from a place on it along its aim to what it meets (Portal's turrets' lasers), while it is on and alive; no picture: none
			struct { limen::stl::string image; float width = 0.02f, range = 208.0f; pod::Vector4f color = { 1, 1, 1, 1 }; Place from; } beam;
			bool falls = false; // its input Ragdoll: it stops and falls (its body, held still, moves: Portal's camera)
			float upset = 0.0f; // (degrees) off upright that tips it over; 0 never
			bool drowns = false; // under water tips it too (Portal's turret)
			// it rights itself while it is let be: turns its up toward the world's this fast (degrees a second), unless it moves faster than `fastest`
			// (m/s) or turns faster than `spin` (degrees a second)
			struct { float turn = 0.0f, fastest = 2.54f, spin = 30.0f; } upright;
			// how it goes where limen::npc::moveTo sends it: its walk and run (m/s), how fast it gets to them (m/s a second), how fast its body turns
			// to its way or its aim (degrees a second; 0: it never does), within how far of a step of its way it has reached it, how high a step it
			// takes; its motor: "body", its body simulated as the player's (limen::motor), "path", moved along its way with its feet on the
			// navigation's floor (cheaper: what the way does not know of is not in its way), "none", it goes nowhere; the activities it plays going
			// and standing
			struct {
				float walk = 1.5f, run = 4.0f, accel = 10.0f, turn = 0.0f, arrive = 0.4f, step = 0.45f;
				limen::stl::string motor = "none"; // (none: it goes nowhere, a turret)
				limen::stl::string walking = "ACT_WALK", running = "ACT_RUN", standing = "ACT_IDLE", wary = "ACT_IDLE_ANGRY"; // (wary: standing with an enemy, or alert)
			} move;

			// runtime state, not properties
			struct {
				uint8_t alert = 0, peak = 0;
				bool dead = false;
				limen::stl::vector<Known> known;
				size_t enemy = 0;
				bool seen = false; // its enemy in its sight at its last think
				uint64_t conditions = 0;
				double looked = -1.0, thought = -1.0, hurt = -1.0;
				size_t hurtBy = 0;
				limen::stl::vector<limen::npc::Bidder> bidders;
				limen::stl::string bidder;
				float bid = 0.0f;
				limen::stl::string looping; // what it loops on its skin, a node of a bigger graph's (limen::npc::play)
				limen::npc::Schedule schedule;
				size_t task = 0;
				double taskSince = -1.0;
				bool started = false;
				// its aim: what at, where it is turned (yaw, pitch, degrees) and to; its bones, their axes
				limen::npc::Aim aiming = limen::npc::Aim::HOLD;
				pod::Vector3f aimAt = {};
				pod::Vector2f turned = {}, goal = {};
				double aimed = -1.0, wild = -1.0;
				bool bones = false;
				int32_t yaw = -1, pitch = -1;
				pod::Vector3f yawAxis = { 0, 1, 0 }, pitchAxis = { 1, 0, 0 };
				bool trigger = false, aimedOnly = true;
				size_t muzzle = 0;
				bool tipped = false, held = false;
				bool ready = true; // able to act (one that opens is not while it is closed: DeployBehavior)
				double talked = -1.0; // quiet until then
				bool beaming = false;
				// where it is going: its way, the step it goes to, how it goes, how it is getting on, the activity it plays for it
				struct {
					pod::Vector3f goal = {}; limen::nav::Path path; size_t next = 0; float within = 0.0f;
					bool running = false, stood = false;
					limen::npc::Going status = limen::npc::Going::STILL;
					double planned = -1.0, checked = -1.0; pod::Vector3f checkedAt = {}; uint8_t stalls = 0;
					limen::stl::string playing;
				} move;
			} run;

			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
		// the yaw and pitch (degrees) that look from its model's forward (+z, up +y) along `direction` in its own space; and back
		pod::Vector2f LIMEN_API anglesOf( const pod::Vector3f& direction );
		pod::Vector3f LIMEN_API directionOf( const pod::Vector2f& angles );
		// a pulse of awareness of one (its sight's, hearing's, a hurt's): its level rises to it (its reaction allowing), where it is is known
		void LIMEN_API sense( limen::Object& self, size_t uid, uint8_t level, const pod::Vector3f& at, bool seen = false, const pod::Vector3f& aim = {} );
		// it was hurt (limen::damage::apply), by `attacker` (a uid, 0 none)
		void LIMEN_API hurt( limen::Object& self, float amount, size_t attacker );
		// where it sees from, world space
		pod::Vector3f LIMEN_API eyeAt( limen::Object& self );
		// a place on its model, world space; the way its aim faces, world space
		pod::Vector3f LIMEN_API placeAt( limen::Object& self, const Place& );
		pod::Vector3f LIMEN_API facingOf( limen::Object& self );
		// a node of its model moved off its pose by `offset` (its model's space), as its clips leave it (Animator::moves); false: none such
		bool LIMEN_API move( limen::Object& self, const limen::stl::string& node, const pod::Vector3f& offset );
		// its going each tick: along its way, its body turned, its activity played (move.cpp)
		void LIMEN_API locomote( limen::Object& self, float dt );
	}

	// a rule of how some regard others (Source's ai_relationship): its subjects (by name, class, faction, !player; within `radius` m of it, 0 any)
	// regard its targets so (an NPC's own word, over the factions' table), and they them where it is reciprocal; applied as it starts where it
	// is active, by ApplyRelationship; RevertRelationship puts back what they said before, RevertToDefaultRelationship takes its word away
	namespace RelationshipBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::string subject, target;
			limen::stl::string disposition = "hate";
			int32_t priority = 0;
			float radius = 0.0f;
			bool active = false, reciprocal = false;

			// runtime state, not properties: what each NPC it told said before (its word on that one, none)
			struct Said { size_t uid = 0; limen::stl::string who; bool had = false; limen::NpcBehavior::Regard was; };
			struct { limen::stl::vector<Said> said; } run;
			static const limen::property::Table& properties();
		);
		// its subjects regard its targets so (and back); false: none to tell
		bool LIMEN_API apply( limen::Object& );
		void LIMEN_API revert( limen::Object&, bool toDefault );
		// whether an actor is one a name speaks of: its name, its I/O name, its class, its faction, or the player by !player
		bool LIMEN_API names( limen::Object& actor, const limen::stl::string& name );
	}

	// what an NPC does, by capability: each bids its own turns through the NPC core (limen::npc::offer), its settings its own block. An NPC is
	// those it has: a turret Attack, Search, Deploy, Topple and Patrol; a camera Search, Alarm and Patrol; a walker Attack, Search and Patrol

	// it attacks its enemy with what it holds: one in sight (or seen within `lost` s) fought once it is ready, after a grace before its first shot
	// (longer for the player, and by the square of the share of its sight's range away); in bursts of `burst` shots (0: as long as it may)
	// `pause` s apart, each after `lock` s of warning (a rocket turret's) and `cooldown` s after; one beyond its `reach` (or out of sight) it
	// closes in on where it walks; one it lost it fires at where it was `suppress` s more
	namespace AttackBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct { float player = 0.5f, other = 0.1f, far = 0.0f; } grace;
			float reach = 0.0f; // (m) it fights from as far as this, no further than its weapon reaches; 0: as far as it sees
			float lost = 0.0f; // seconds out of its sight it still fights one where it stands
			float suppress = 0.0f; // seconds it fires at where it lost one (0 none)
			struct { uint32_t burst = 0; float pause = 0.0f, lock = 0.0f, cooldown = 0.0f; limen::stl::string lockSound, lockedSound; int32_t lockSkin = -1, lockedSkin = -1; } fire;
			limen::stl::vector<limen::stl::string> activities; // what it plays as it fires, in turn
			bool empty = false; // out of ammo: it clicks (DepleteAmmo, RestoreAmmo)
			struct { limen::stl::string alert, active, dry; } sounds; // as it finds one, as it starts firing, a click with nothing to fire

			// runtime state, not properties
			struct {
				double lost = -1.0, shot = -1.0, burst = -1.0, clicked = -1.0, observed = -1.0;
				uint32_t shots = 0;
				size_t target = 0, found = 0; // the one its grace was for, the one it said it found
				bool firing = false;
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// it looks for what it lost or heard: its enemy lost (for `time` s after, or while its alertness is over `calm`) hunted where it was last;
	// what it sensed and did not see looked into; walked to where it walks (its NPC's motor), else looked at from where it is (its aim's sweep, a
	// ping every `ping` s); a hunt given up waits for the enemy to be seen again
	namespace SearchBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float time = 5.0f;
			uint8_t calm = 3;
			bool listens = true; // what it heard is looked into
			float ping = 0.0f;
			struct { limen::stl::string ping, lost, done; } sounds; // its search's ping, as it goes after one it lost, as it gives up

			// runtime state, not properties
			struct { double gaveUp = -1.0, looked = -1.0, pinged = -1.0, began = -1.0; } run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// what it does while calm: walks its `route` (names, its I/O's) in turn with a pause at each, else goes back to its post (where it started)
	// and stands there: holding its aim, sweeping it (a ping every `ping` s), or facing as it did at its post
	namespace PatrolBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			limen::stl::vector<limen::stl::string> route;
			float pause = 2.0f;
			bool post = true;
			limen::stl::string idle = "post"; // post (facing as it did there), ahead, sweep, hold
			float ping = 0.0f;
			struct { limen::stl::string ping; } sounds; // its idle sweep's ping

			// runtime state, not properties
			struct {
				bool posted = false; pod::Vector3f post = {}, facing = { 0, 0, 1 };
				size_t next = 0; double paused = -1.0, pinged = -1.0;
			} run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// it opens to act and closes when calm (turrets): opens (its `open` activity once, then `openIdle`, a node of it slid out) as one is in sight
	// or its alertness comes to `wakes`; closes once nothing else of it bids, or as it is told off; closed, it is not ready (it does not attack)
	namespace DeployBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			uint8_t wakes = 0; // the alertness that opens it (Dark's turrets: 3); 0: one in sight
			struct { limen::stl::string open, openIdle, close, closedIdle; } activities; // none of them (and no slide): it is always open
			// a node of it slid out along its model's up as it opens, `closed` to `open` metres at `speed` m/s (Dark's pop-up turret); none: none
			struct { limen::stl::string node; float closed = 0.0f, open = 0.0f, speed = 1.0f; } slide;
			struct { limen::stl::string open, close, opened; } sounds; // as it opens, closes, stands open

			// runtime state, not properties
			struct { bool open = false; float opened = 0.0f, slideTo = 0.0f; double slid = -1.0; } run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// knocked over or carried: tipped (its up off the world's past its NPC's `upset`), its alarm, it fires wildly `thrash` s (a random share of
	// `more` added; `fires` false: it only thrashes), faces ahead, closes, dies; held, where `clicks`, it clicks at random and does not fire
	namespace ToppleBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float thrash = 2.0f, more = 0.5f;
			bool fires = true;
			bool clicks = false;
			struct { limen::stl::string alarm, dry; } sounds;

			// runtime state, not properties
			struct { bool dying = false, held = false; double clicked = -1.0, observed = -1.0; } run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
	// it watches what it finds and raises the alarm (cameras): one it heeds (sensed at `follows` or more, or its enemy, within `hold` s) its aim
	// follows; found within `near` (0: anywhere it sees) its found sound, and where it is `angry` its alarm and its clicks; what it says as its
	// alertness comes to each level (Dark's camera's lines); at 3 it signals where it `signals` (TurnOn along its links)
	namespace AlarmBehavior {
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		LIMEN_BEHAVIOR_DEFINE_STATE(
			float near = 0.0f;
			bool angry = false;
			float hold = 0.5f;
			uint8_t follows = 2;
			struct { limen::stl::string found, lost, angry, click; } sounds;
			limen::stl::vector<limen::stl::string> levels; // what it says as its alertness comes to 0, 1, 2, 3 (Dark's camera: cambak, camto1..3)
			bool signals = false;

			// runtime state, not properties
			struct { size_t found = 0; double flash = -1.0; uint32_t flashes = 0; uint8_t alert = 0; bool following = false; } run;
			static const limen::property::Table& properties();
			void pack( limen::Object&, limen::record::Writer& );
			void unpack( limen::Object&, limen::record::Reader& );
		);
	}
}
