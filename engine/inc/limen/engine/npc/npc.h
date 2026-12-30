#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/transform.h>

#include <cstdint>
#include <functional>

namespace limen { class Entity; typedef limen::Entity Object; }

// NPCs: what they sense, know of others and how they regard them, and how they choose what to do: the behaviours an NPC has bid for its turn, the
// winner's schedule of tasks runs until it is done, fails, or a condition it is cut short by comes up. A game's NPCs (Source's, Dark's) are these;
// what decides may differ per NPC (a bidder is any code), what feeds it (senses, knowledge, I/O, tasks) stays
namespace limen {
	namespace npc {
		// how one regards another (Source's dispositions, Dark's teams)
		enum Disposition : uint8_t { NEUTRAL = 0, HATE = 1, FEAR = 2, LIKE = 3 };
		struct LIMEN_API Relation { Disposition disposition = NEUTRAL; int32_t priority = 0; };
		// "hate", "fear", "like", "neutral" (Source's D_HT, D_FR, D_LI, D_NU too); false: none such
		bool LIMEN_API dispositionNamed( const limen::stl::string&, Disposition& );
		const char* LIMEN_API nameOf( Disposition );

		// the factions' table: how `from` regards `to` (a game's rules: Source's default relationships, Dark's teams); what it does not say: its own
		// faction liked, others neutral
		void LIMEN_API relate( const limen::stl::string& from, const limen::stl::string& to, const Relation& );
		Relation LIMEN_API relation( const limen::stl::string& from, const limen::stl::string& to );
		// the rules a faction is in, either way (an add-on that said them goes)
		void LIMEN_API forget( const limen::stl::string& faction );
		// how one regards another, both entities: its own overrides (by name, faction, "!player"), then the table; NEUTRAL where either has no faction
		Relation LIMEN_API regard( limen::Object& self, limen::Object& other );

		// what NPCs sense: entities with an ActorBehavior, as they start
		const limen::stl::vector<limen::Object*>& LIMEN_API actors();
		// where it is seen at (its eye: the player's camera, else its actor eye) and aimed at (its body's middle), world space
		pod::Vector3f LIMEN_API eyeOf( limen::Object& actor );
		pod::Vector3f LIMEN_API centreOf( limen::Object& actor );
		// alive and not hidden from NPCs
		bool LIMEN_API noticeable( limen::Object& actor );

		// a noise those that hear may (Source's CSoundEnt): a place, how far it carries (m), its kinds, whose, for how long
		enum NoiseKind : uint32_t { COMBAT = 1 << 0, WORLD = 1 << 1, PLAYER = 1 << 2, DANGER = 1 << 3, IMPACT = 1 << 4, PHYSICS = 1 << 5 };
		struct LIMEN_API Noise { pod::Vector3f at = {}; float radius = 0.0f; uint32_t kinds = 0; size_t source = 0; double until = 0.0; };
		void LIMEN_API noise( const pod::Vector3f& at, float radius, uint32_t kinds, size_t source = 0, float seconds = 0.5f );
		// those not yet over
		const limen::stl::vector<Noise>& LIMEN_API noises();
		uint32_t LIMEN_API noiseKindsNamed( const limen::stl::string& ); // "combat|world", 0 none

		// what its senses and tasks found at its last think
		enum Condition : uint64_t {
			SEE_ENEMY	= 1ull << 0,	// its enemy is in sight
			NEW_ENEMY	= 1ull << 1,	// it took another enemy (or its first)
			LOST_ENEMY	= 1ull << 2,	// it has an enemy it does not see
			NO_ENEMY	= 1ull << 3,	// it has none
			SEE_HATE	= 1ull << 4,	// it sees one it hates
			SEE_FEAR	= 1ull << 5,	// it sees one it fears
			SEE_PLAYER	= 1ull << 6,
			HEAR_COMBAT	= 1ull << 7,	// a noise of a kind it listens for, within its reach
			HEAR_DANGER	= 1ull << 8,
			HEAR_WORLD	= 1ull << 9,
			HEAR_PLAYER	= 1ull << 10,
			HEAR_IMPACT	= 1ull << 11,
			HURT		= 1ull << 12,	// hurt since its last think
			TIPPED		= 1ull << 13,	// its up is further than its `upset` from the world's (or it is under water, where it says so)
			HELD		= 1ull << 14,	// carried (driven by a gun or a hand)
			DISABLED	= 1ull << 15,	// told off
			DEAD		= 1ull << 16,
			IN_RANGE	= 1ull << 17,	// its enemy is within its aim's reach (its fire's cone)
			HEAR_ANY	= HEAR_COMBAT | HEAR_DANGER | HEAR_WORLD | HEAR_PLAYER | HEAR_IMPACT,
		};
		uint64_t LIMEN_API conditionsNamed( const limen::stl::string& ); // "see enemy|hurt", 0 none

		// a step of a schedule: a kind of task (the core's or a behaviour's) and what it is given
		struct LIMEN_API Task { limen::stl::string kind, text; float number = 0.0f; };
		// what a bidder's turn runs: its tasks in order, cut short by any of `interrupts`
		struct LIMEN_API Schedule { limen::stl::string name; limen::stl::vector<Task> tasks; uint64_t interrupts = 0; };
		// a task's work, each think until it is done or fails; `first` as it starts, `since` seconds since then
		enum Status : uint8_t { RUNNING = 0, DONE = 1, FAILED = 2 };
		typedef std::function<Status( limen::Object& npc, const Task&, bool first, float since )> TaskWork;
		void LIMEN_API defineTask( const limen::stl::string& kind, const TaskWork& );
		const TaskWork* LIMEN_API taskOf( const limen::stl::string& kind );

		// a behaviour of an NPC bidding for its turn: its bid (none at 0 or less), then the schedule it runs if it wins. It is asked again each think;
		// one that bids higher than the running one's bid takes over
		struct LIMEN_API Bidder {
			limen::stl::string name;
			std::function<float( limen::Object& )> bid;
			std::function<Schedule( limen::Object& )> schedule;
			std::function<void( limen::Object& )> tick; // what it does each time its NPC ticks, whatever wins (a turret's slide, its laser); none: none
		};
		void LIMEN_API offer( limen::Object& npc, const Bidder& );
		void LIMEN_API withdraw( limen::Object& npc, const limen::stl::string& name );

		// what it aims at (its aim's goal each think): nothing new, its enemy (where it is, else where it was last known), straight ahead, a sweep
		// to and fro within its limits, at random within them (a thrash), a place
		enum class Aim : uint8_t { HOLD, ENEMY, AHEAD, SWEEP, WILD, AT };
		void LIMEN_API aim( limen::Object& npc, Aim, const pod::Vector3f& at = {} );
		// its trigger: its weapon in hand fires while it is held, `aimed` only while its enemy is in its fire's cone and, where it spares them
		// (npc.aim.spares), no one it likes is in the way (Source's COND_WEAPON_BLOCKED_BY_FRIEND)
		void LIMEN_API trigger( limen::Object& npc, bool down, bool aimed = true );
		// one it likes between its eye and its enemy, nearest it; NULL none
		limen::Object* LIMEN_API allyInTheWay( limen::Object& npc );
		// where its weapon fires from and the way it faces (its eye turned by its aim), and the muzzle it leaves by (its next, in turn); false: not an NPC
		bool LIMEN_API muzzle( limen::Object& npc, pod::Transform<>& eye, pod::Vector3f& at );
		// the activity it plays for one: what its weapon in hand has it play instead (weapon.activities, Source's acttables) where it has that, else it
		limen::stl::string LIMEN_API activityOf( limen::Object& npc, const limen::stl::string& activity );
		// a clip for an activity (its activityOf's: Source's ACT_*, its model's sequences tagged so, at random), else the name as a clip; "" none
		limen::stl::string LIMEN_API clipFor( limen::Object& npc, const limen::stl::string& activity );
		// a clip played on it once, or (`loops`) as what it plays when nothing else does; one that is a node of a bigger graph (a Dark creature in its
		// mission) plays on its skin, back to what it loops after a one-off. A one-off that moves what plays it (pod::Animation::motion) takes it
		// along as it plays. False: no such clip
		bool LIMEN_API play( limen::Object& npc, const limen::stl::string& clip, bool loops = false );
		// seconds a clip of it lasts, 0 none
		float LIMEN_API length( limen::Object& npc, const limen::stl::string& clip );
		// what its clips play on: itself (a model of its own), else the graph it is a node of; NULL none
		limen::Object* LIMEN_API animatorOf( limen::Object& npc );
		// its head turned toward `target` (an entity's uid) for `seconds`, over its aim (its look's node); 0 none: back
		void LIMEN_API look( limen::Object& npc, size_t target, float seconds );
		// a gesture: a clip (or an activity's) laid over what it plays, once; false: none such
		bool LIMEN_API gesture( limen::Object& npc, const limen::stl::string& clip );
		// its enemy, NULL none
		limen::Object* LIMEN_API enemy( limen::Object& npc );
		// where it goes: a way over the scene's navigation (straight on where there is none), at its walk or its run, until within `within` m of
		// it (its arrive at least); NO_WAY: none reaches it, STUCK: it stopped getting on (either stays so for that goal until it halts or is sent
		// elsewhere). A goal near the one it goes to keeps its way
		enum class Going : uint8_t { STILL, GOING, ARRIVED, NO_WAY, STUCK };
		Going LIMEN_API moveTo( limen::Object& npc, const pod::Vector3f& at, bool run = false, float within = 0.0f );
		void LIMEN_API halt( limen::Object& npc );
		Going LIMEN_API going( limen::Object& npc );
		// it dies: dead to all, its OnDeath (its health's, where it has some), its death's skin and sound
		void LIMEN_API kill( limen::Object& npc, size_t killer = 0 );
		// the line it says as it comes to `event` (its `npc.lines`), unless it said one lately; `force`: at once, its quiet over
		void LIMEN_API line( limen::Object& npc, const limen::stl::string& event, bool force = false );
		// it goes places (a motor), and it is able to act (one that opens is not while it is closed)
		bool LIMEN_API walks( limen::Object& npc );
		bool LIMEN_API ready( limen::Object& npc );
	}
}
