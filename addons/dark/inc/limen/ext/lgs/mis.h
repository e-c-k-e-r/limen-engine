#pragma once
#if LIMEN_USE_LGS
#include <limen/config.h>
#include <limen/engine/graph/graph.h>
#include <limen/utils/io/vfs.h>

#include <optional>

namespace ext {
	namespace lgs {
		void loadMis( limen::graph::ImportContext& import, const limen::stl::string& filename );
		// a model of the game's on its own (OBJ://<name>.bin: a gun's hand model seen from the eye): its mesh, its materials the game's textures
		void readBin( limen::graph::ImportContext& import, const limen::stl::string& filename );
		// dark-object://<id>.json: an archetype of the game's (a projectile) as a description, from its gamesys
		limen::vfs::Mount mountObjects();

		// a dark object's properties and links as the importer reads them; import-time only
		struct DarkObject {
			int32_t id = -1;
			bool room = false; // a room's box, set from the room's object
			limen::stl::string hatches; // an egg's (SwarmerEgg, GrubEgg): what it lets out as it is turned on, a description
			limen::stl::string signal; // an AI signal trap's (TrapSignal, SignalType): what the AIs it is linked to perform as it is turned on
			// what an AI performs (its watches' and signal responses' pseudo-scripts), as the engine's scenes: a name (its signal's), its bid, its
			// watch (the player within `radius` m across and `height` up or down of `at`, a name, as aware as `least` to `most`), again after `again`
			// s (less than 0 once), its steps (limen::PerformBehavior's: goto, face, play, say, wait, use, signal, set)
			struct Scene {
				struct Step { limen::stl::string kind, what, value, on; float number = 0.0f; };
				limen::stl::string name;
				float priority = 45.0f, radius = 0.0f, height = 0.0f, again = -1.0f;
				limen::stl::string at;
				uint8_t least = 0, most = 3;
				bool self = false; // it watches itself come near, not the player (a watch of kind Enter)
				limen::stl::vector<Step> steps;
			};
			limen::stl::vector<Scene> scenes;
			limen::stl::vector<limen::stl::string> hatchesToo; // what it lets out along with what it hatches (a goo egg's cloud), descriptions
			int32_t eax = -1; // ROOM_EAX reverb; nothing reads it yet
			int32_t lightLayer = -1; // an animated light's lightmap layer (its AnimLight's light_data_index), -1 none
			bool lightOn = true; // an animated light lit as the mission was saved (not its minimum or extinguished)
			pod::Vector4f blood = { 0, 0, 0, 0 }; // what a hit on it shows, by its creature's kind (red, an arachnid's green); none a droid's
			limen::stl::string name; // empty: the archetype's
			limen::stl::string archetype = "Unknown";
			limen::stl::string tags; // class tags
			limen::stl::string sound; // ObjSoundName's schema
			// RotDoor, TransDoor: degrees when rotating, else metres; dark's axis 0 x, 1 y, 2 z; status 1 open
			struct Door { bool rotating = false; float closed = 0, open = 0, speed = 2; int32_t axis = 2, status = 0; };
			std::optional<Door> door;
			// AmbientHacked: volume in millibels, 0 none; radius in metres; flags 1 everywhere, 4 off, 16 a song marker
			struct Ambient { limen::stl::string schema; float volume = 0, radius = 0; int32_t flags = 0; };
			std::optional<Ambient> ambient;
			limen::stl::vector<limen::stl::string> scripts; // own, then the donors'
			limen::stl::string message; // UseMsg's text
			std::optional<bool> locked;
			float delay = 0; // DelayTime, seconds
			limen::stl::string questName; // QBName
			int32_t questValue = 1; // QBVal
			int32_t tripFlags = 0;
			std::optional<int32_t> roomGrav; // hundredths of gravity
			std::optional<bool> movingTerrain; // MovingTerrain: active
			limen::stl::string ai; // ai behaviour set, empty: not an ai
			int32_t frob = 0; // FrobInfo world action, 2: its scripts
			// a recorded message it gives (System Shock 2's e-mails and audio logs: its LogsN property, an EmailRoom's, a TrapEmail's, a log disc's): its id
			// (Em0201: deck 2's e-mail 1; Log0201), title and text (levelNN.str), the wave heard and how long it runs; none: no id
			struct Log { limen::stl::string id, group, title, text, sound; float seconds = 0; }; // (group: its deck, Deck 2)
			std::optional<Log> log;
			// TweqModels: its models' meshes in turn, each `rate` seconds; Dark's animation flags (4 wrap, 8 one bounce), halt (2 stop, 3 go on), misc flags
			// (4 random, 128 negative logic); and its state: on, going back, at which
			struct Models { limen::stl::vector<limen::stl::string> meshes; float rate = 0; int32_t animation = 0, halt = 2, misc = 0; bool on = false, reverse = false; int32_t frame = 0; };
			std::optional<Models> models;
			limen::stl::vector<limen::stl::string> alertModels; // its meshes by how alert it is (its CameraAlert script's: green, yellow, red), then broken, by key
			bool trigger = false; // the body is an edge trigger
			// a weapon (System Shock 2's): a gun's settings in use (BaseGunDesc, its projectiles' stimuli and its ammo by its Projectile and Clip links),
			// or a melee one's (Melee Type, its WeaponBash); its hand model (PlayerGunDesc)
			struct Weapon {
				// a setting: rounds a pull (-1 held), each `pellets` at once doing `damage`; its clip, ammo a shot; seconds from a pull to the next, between
				// rounds held, of a reload; the ammo's kind ("" none: an energy gun's charge); `hits` false: its projectile is none the import makes yet
				// `tags` its projectile's (AmmoType: which of its schemas a shot is heard by)
				// `jolt` what the player's view a shot throws, degrees up and right, between two (GunKick's, a half to all of it, either way the gun's flags let)
				// `projectile` an archetype launched (one that leaves a corpse: a grenade, an energy shot's blast; 0 none, its hits a bullet's), `speed` m/s
				// `alternates` its other ammo (the gun's other projectiles for the setting, by order: AP, HE), their kinds and damage (all their pellets')
				// `hurts` its damage's kind (its projectile's stimulus': limen::damage bits)
				struct Setting { int32_t burst = 1, clip = 0, uses = 1, pellets = 1; float damage = 0, rate = 0.5f, held = 0, reload = 0; limen::stl::string ammo, tags; bool hits = false; pod::Vector2f joltMin = {}, joltMax = {}; int32_t projectile = 0; float speed = 0;
					uint32_t hurts = 0; limen::stl::vector<limen::stl::string> alternates; limen::stl::vector<float> alternateDamage; limen::stl::vector<uint32_t> alternateHurts; };
				limen::stl::vector<Setting> settings;
				bool melee = false;
				float damage = 0; // a melee one's
				// a melee one's swing (its arm's PlyrMelee 2 motion): seconds into it its weapon strikes (its MF_TRIGGER1 frame, where the game makes the
				// weapon physical: shkmelee.cpp) and its length; 0 none read
				float strike = 0, swing = 0;
				int32_t type = -1; // ShockWeapon: 0 conventional, 1 energy, 2 heavy, 3 annelid, 4 psi
				limen::stl::string hand; // its hand model, an OBJ:// model
				pod::Vector3f offset = {}; // where from the eye: right, up, forward, metres
				pod::Quaternion<> turn = { 0, 0, 0, 1 }; // how it is turned, in its model's axes (a melee arm's: its schema's MotPlyrLimbOff)
				// its muzzle: where on its hand model its flash is (its GunFlash's vhot), the engine's axes; its flash's picture (its model's texture), metres across
				bool muzzled = false; pod::Vector3f muzzle = {};
				limen::stl::string flash; float flashSize = 0;
			};
			std::optional<Weapon> weapon;
			// a guard (System Shock 2's cameras and turrets: an AI of its camera or turret set; aidev.cpp, aicamera.cpp, aiturret.cpp): its joints' nodes,
			// what it sees and how soon (AI_VisDesc, AI_AwrDel2, AI_AwareCap, AI_AlertCap, AI_FreeKnow), how it turns (AI_TurnRate), its team, a
			// camera's scan (AI_Camera), a turret's pop-up (AI_Device) and fire (AI_Turret; its gun: its AIRangedWeapon's archetype and AIGunDesc)
			struct Guard {
				bool camera = false;
				limen::stl::string yaw, slide; // nodes: the one it turns by, the one it slides out by
				float slideOpen = 0.0f, slideSpeed = 1.0f; // metres, m/s
				bool muzzled = false; pod::Vector3f muzzle = {}; // where on its yaw node its shots leave (its vhot 0), metres
				struct Cone { float angle = 0, height = 0, range = 0; uint8_t alerts = 0x0f; bool behind = false; };
				limen::stl::vector<Cone> cones; // degrees whole, metres
				float eye = 0.0f; // metres over its place
				float moderate = 0.0f, reaction = 0.5f, near = 0.0f; // seconds to 2, to 3; metres within which none
				pod::Vector3f decay = { 4, 8, 45 }; float free = 1.5f; uint8_t floor = 1, engage = 3, most = 3;
				float turn = 45.0f, hearing = 0.0f; // degrees a second; its hearing's reach (0 deaf)
				bool silent = false; // it says nothing (AI_BcstSet's disabled: a Silent metaproperty's)
				bool frozen = false; // held in stasis until a scene lets it go (its Frozen metaproperty, FreezeFX's)
				int32_t team = 2; // 0 good, 1 neutral, 2-6 bad 1-5
				float scanFrom = -180.0f, scanTo = 180.0f, scanSpeed = 50.0f; // a camera's: degrees, degrees a second
				float cone = 5.7f, pitch = 10.0f, range = 30.48f, pause = 0.0f; // a turret's: degrees, degrees, metres, seconds between bursts
				int32_t gun = 0, burst = 1; // its gun's archetype, shots a burst
				// what it says (its voice's concepts: SpchVoice, Speech_DB) by the engine's line events ("alert 3", "found", "at 0"...): its schemas,
				// seconds before it says it again (between the two), its concept's priority
				struct Line { limen::stl::vector<limen::stl::string> sounds; float again[2] = { 0, 0 }; int32_t priority = 0; };
				limen::stl::unordered_map<limen::stl::string, Line> lines;
			};
			std::optional<Guard> guard;
			// a walker (System Shock 2's hybrids, monkeys, midwives, rumblers...: a creature of a melee, ranged, rangedmelee, rangedexplode or protocol
			// AI set): what it sees and how soon (a guard's), how fast it walks and runs (its walk's and run's schemas' strides, metres a second), its
			// clips by activity (stand, walk, run, swing, shoot, flinch: unkeyed mission animations), how near it fights (its HTHCombatDist's ideal,
			// metres; its AIRCRanges' far end for one that shoots), what its swing does (its Weapon link's WeaponBash) and what it shoots (its
			// AIProjectile link's archetype)
			struct Walker {
				Guard senses;
				limen::stl::string set;
				float walk = 1.2f, run = 3.0f;
				limen::stl::unordered_map<limen::stl::string, limen::stl::string> clips;
				float reach = 0.0f, shoots = 0.0f;
				float close = 0.0f; // within it, it swings rather than shoots (0: it fights with the one it has)
				bool explodes = false; // within its reach it blows up (a protocol droid)
				float above = 0.0f; // metres over the floor it keeps (a flyer's: an overlord's, a swarm's); 0 it walks
				float mass = 0.0f; // its body's kilograms where it walks with no creature's (a grub's PhysAttr: a resting object's is none); 0 its own
				struct { float reach = 0.0f, forward = 0.0f, least = 1.0f, most = 2.0f; } leap; // a grub's: metres, m/s across, seconds
				float withdraw = 0.0f; // metres it backs off to after a strike (a swarm's)
				float feet = 0.0f; // metres its place is over its lowest joint (its middle: a creature's origin)
				int32_t swing = 0, shot = 0; // archetypes: its melee weapon, its projectile (0 none)
				int32_t launch = 0; // the creature joint its shots leave from (kCJ_*; 0 none: its eye)
				limen::stl::string eye, muzzle; // its head's joint node, where it sees from ("" its guard's height); its shots' joint node ("" its eye)
				limen::stl::vector<int32_t> route; // the patrol markers it walks to in turn (none: it keeps its post)
			};
			std::optional<Walker> walker;
			// what can be hurt (HitPoints): its health, and how much of each kind of damage it takes (its vulnerability's receptrons: limen::damage names)
			// death: its dying clip; corpses: what it leaves as it dies (Corpse links' archetypes: a robot's explosion, a turret's wreck)
			// (`breaks`: no AI: it breaks as it dies, gone, what it leaves in its place)
			struct Vitals { float health = 0; limen::stl::unordered_map<limen::stl::string, float> takes; limen::stl::string death; limen::stl::vector<int32_t> corpses; bool breaks = false; };
			std::optional<Vitals> vitals;
			// what stacks (StackCount): its kind, what it stacks with (CombineType: StdClip, nanite, MedicalKit; a clip without one its family's, those a
			// gun's projectiles take alike), and how many it is (a clip's rounds)
			struct Stack { limen::stl::string kind; int32_t count = 1; };
			std::optional<Stack> stack;
			// flavour and the other end's node name and id; for a TPath, the leg onward: speed m/s, pause s, path limit
			struct Link { limen::stl::string flavor, node; std::optional<int32_t> object; float speed = 0, pause = 0; bool limit = true; };
			limen::stl::vector<Link> links, from; // from: incoming links, `node` empty
		};

		// maps a dark object to engine classes in its node's description: doors to Mover, button scripts to Button, the default frob
		// also its id, links both ways and the relations its signals use; false if nothing more was set
		bool describeClass( limen::graph::ImportContext& import, const pod::Node& node, const DarkObject& object );
		bool describeClass( limen::description::Builder&, const DarkObject& object );
	}
}
#endif
