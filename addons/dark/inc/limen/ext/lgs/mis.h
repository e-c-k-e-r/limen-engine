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
			int32_t eax = -1; // ROOM_EAX reverb; nothing reads it yet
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
			// TweqModels: its models' meshes in turn, each `rate` seconds; Dark's animation flags (4 wrap, 8 one bounce), halt (2 stop, 3 go on), misc flags
			// (4 random, 128 negative logic); and its state: on, going back, at which
			struct Models { limen::stl::vector<limen::stl::string> meshes; float rate = 0; int32_t animation = 0, halt = 2, misc = 0; bool on = false, reverse = false; int32_t frame = 0; };
			std::optional<Models> models;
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
				int32_t type = -1; // ShockWeapon: 0 conventional, 1 energy, 2 heavy, 3 annelid, 4 psi
				limen::stl::string hand; // its hand model, an OBJ:// model
				pod::Vector3f offset = {}; // where from the eye: right, up, forward, metres
				pod::Quaternion<> turn = { 0, 0, 0, 1 }; // how it is turned, in its model's axes (a melee arm's: its schema's MotPlyrLimbOff)
				// its muzzle: where on its hand model its flash is (its GunFlash's vhot), the engine's axes; its flash's picture (its model's texture), metres across
				bool muzzled = false; pod::Vector3f muzzle = {};
				limen::stl::string flash; float flashSize = 0;
			};
			std::optional<Weapon> weapon;
			// what can be hurt (HitPoints): its health, and how much of each kind of damage it takes (its vulnerability's receptrons: limen::damage names)
			// death: its dying clip; corpses: what it leaves as it dies (Corpse links' archetypes: a robot's explosion, a turret's wreck)
			struct Vitals { float health = 0; limen::stl::unordered_map<limen::stl::string, float> takes; limen::stl::string death; limen::stl::vector<int32_t> corpses; };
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
