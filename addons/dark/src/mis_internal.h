#pragma once
#include <limen/engine/nav/nav.h>

// what the files that read a Dark Engine .mis share: on disk structures, the context a load builds and the stages that fill it
// mis.cpp entry, inventory, properties; mis_world.cpp rooms and cells; mis_objects, mis_materials, mis_sound. Not public

#if LIMEN_USE_LGS
#include <limen/ext/lgs/common.h>
#include <limen/engine/sound/sound.h>
#include <limen/ext/lgs/mis.h>
#include <limen/ext/lgs/bin.h>
#include <limen/ext/lgs/pcx.h>
#include <limen/ext/zlib/zlib.h>
#include <limen/engine/graph/animated.h>
#include <limen/utils/mesh/grid.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/io/vfs.h>
#include <mutex>
#include <memory>

namespace impl {
#pragma pack(push, 1)
	struct DarkDBHeader {
		uint32_t inv_offset;
		uint32_t zero;
		uint32_t one;
		uint8_t zeros[256];
		uint32_t dead_beef;  // 0xEFBEADDE
	};

	struct DarkDBChunkHeader {
		char name[12];
		uint32_t version_high;
		uint32_t version_low;
		uint32_t zero;

	};

	struct DarkDBInvItem {
		char name[12];
		uint32_t offset;
		uint32_t length;
		
		inline uint32_t start() const { return offset + sizeof(impl::DarkDBChunkHeader); }
		// the inventory's length is the data's, the chunk header is before it
		inline uint32_t len() const { return length; }
	};

	struct WRHeader {
		uint32_t unk;
		uint32_t numCells;
	};

	struct WRCellHeader {
		uint8_t numVertices;
		uint8_t numPolygons;
		uint8_t numTextured;
		uint8_t numPortals;
		uint8_t numPlanes;
		uint8_t mediaType;
		uint8_t cellFlags;
		uint32_t nxn;
		uint16_t polymapSize;
		uint8_t numAnimLights;
		uint8_t flowGroup;
		pod::Vector3f center;
		float radius;
	};

	struct WRPolygon {
		uint8_t flags;
		uint8_t count;
		uint8_t plane;
		uint8_t unk;
		uint16_t tgtCell;
		uint8_t unk1;
		uint8_t unk2;
	};

	struct WRPolygonTexturing {
		pod::Vector3f axisU;
		pod::Vector3f axisV;
		int16_t u;
		int16_t v;
		uint8_t txt;
		uint8_t originVertex;
		uint16_t unk;
		float scale;
		pod::Vector3f center;
	};

	struct WRLightInfo {
		int16_t u;
		int16_t v;
		uint16_t lx;
		uint8_t ly;
		uint8_t lx8;
		uint32_t staticLmapPtr;
		uint32_t dynamicLmapPtr;
		uint32_t animflags;
	};

	struct WRPlane {
		pod::Vector3f normal;
		float d;
	};

	struct DarkDBTXLIST_Header {
		uint32_t length;
		uint32_t txt_count;
		uint32_t fam_count;
	};

	struct DarkDBTXLIST_fam {
		char name[16];
	};

	struct DarkDBTXLIST_texture {
		uint8_t one;
		uint8_t fam;
		uint16_t zero;
		char name[16];
	};

	struct DarkDBObjVec_Header {
		int32_t minID;
		int32_t maxID;
	};

	struct PropertyEntry {
		int32_t objectId;
		uint32_t size;
	};

	struct DarkLinkData {
		int32_t sourceId;
		int32_t destId;
		uint16_t flavor;
		uint32_t id = 0;
	};

	struct DarkPartitionedLink {
		uint32_t id;
		int32_t src;
		int32_t dest;
		uint16_t flavor;
	};

	struct PropertyPosition {
		pod::Vector3f position;
		int32_t cell;
		int16_t facing[3]; // heading, pitch, bank
	};

	// the game's sLightProp: first 20 bytes in a map file, a newer one has more
	struct PropertyLight {
		float brightness;
		pod::Vector3f offset; // in the space of the host object, units
		float radius; // 0: no limit
		int32_t quad;
		float inner_radius;
	};

	struct PropertyLightColor {
		float hue; // 0 to 1
		float saturation; // 0 to 1
	};

	// where a still creature is left: motion by name (type 1, type 0 asks the database with tags) and progress 0 to 1
	struct PropertyCretPose {
		int32_t type;
		char motion[80];
		float frac;
		float scale;
		int32_t ballistic;
	};

	struct PropertyDoor {
		int32_t type;
		float closed;
		float open;
		float base_speed;
		int32_t axis;
		int32_t status;
		int32_t hard_limits;
		float sound_blocking;
		int32_t vision_blocking;
		float push_mass;
		// what the game sets itself, a rotating door's too (sRotDoorProp, sim/doorprop.h)
		pod::Vector3f base_closed_location;
		pod::Vector3f base_open_location;
		pod::Vector3f base_location;
		uint16_t base_angle[3];
		float base;
		int32_t room1;
		int32_t room2;
		int32_t clockwise;
		uint16_t base_closed_facing[3];
		uint16_t base_open_facing[3];
	};

	// TPath link data (physics/phmtprop.h): how a moving terrain (an elevator) goes from one waypoint to the next
	struct PropertyTerrainPath {
		float speed; // units a second
		int32_t pause; // milliseconds
		int32_t path_limit;
		int32_t cur_paused;
	};
	// P$MovingTer: an object that is moving terrain (an elevator), and whether it moves now
	struct PropertyMovingTerrain {
		int32_t active;
		int32_t prev_active;
	};

	struct PropertyAmbient {
		int32_t radius;
		int32_t override_volume;
		uint16_t flags;
		uint16_t pad;
		char schemaName[16];
		char auxSchema1[16];
		char auxSchema2[16];
	};

	// P$BaseGunDe (System Shock 2's BaseGunDesc): a gun's settings (its modes; two used), each: rounds a pull (-1 held: automatic), its clip,
	// the stimulus' multiplier, milliseconds between a burst's rounds and from a pull to the next, ammo a shot, the projectile's speed's
	// multiplier, milliseconds a reload takes
	struct PropertyGunSetting {
		int32_t burst, clip, spray;
		float stim;
		int32_t burstInterval, shotInterval, ammoUsage;
		float speed;
		int32_t reload, wear;
	};
	struct PropertyBaseGunDesc { PropertyGunSetting settings[3]; };
	static_assert( sizeof( PropertyBaseGunDesc ) == 120, "BaseGunDesc is 120 bytes in the files" );
	// the AI's (aiprdev.h, aivision.h, aiaware.h, aialert.h; shock/shkgnbas.h's AIGunDesc), as System Shock 2's files have them
	// P$AI_Device: the joint that slides it up (-1 none: a camera) from where to where at what speed (joint units a frame), the joint it turns
	// by, how near it faces its target (radians)
	struct PropertyAIDevice { int32_t activateJoint; float inactive, active, speed; int32_t rotateJoint; float facing; };
	static_assert( sizeof( PropertyAIDevice ) == 24, "AI_Device is 24 bytes in System Shock 2's files" );
	// P$AI_Camera: its scan, from one angle to the other (degrees), degrees a millisecond
	struct PropertyAICamera { float angle1, angle2, speed; };
	// P$AI_Turret: how near its aim fires (radians), milliseconds between bursts, its pitch's reach (degrees), its range (feet)
	struct PropertyAITurret { float fire; int32_t pause; float pitch, range; };
	// P$AI_VisDes: up to ten cones (flags: 1 active, 2/4/8/0x10 not at alertness 0-3, 0x20 peripheral, 0x40 omni, 0x80 low light, 0x100
	// behind; whole angles across and up, degrees; range, feet; acuity, percent), its eye over its place (feet)
	struct PropertyAIVisionCone { uint32_t flags; int32_t angle, height, range, acuity; };
	struct PropertyAIVision { uint32_t reserved[8]; PropertyAIVisionCone cones[10]; float eye; };
	static_assert( sizeof( PropertyAIVision ) == 236, "AI_VisDesc is 236 bytes" );
	// P$AI_AwrDel: milliseconds before one seen is at 2, at 3 (0xFFFFFFFF: none), their reuse windows, and feet within which there is none
	struct PropertyAIAwareDelay { uint32_t toTwo, toThree, twoReuse, threeReuse, ignore; };
	// P$AI_AlertC: its alertness's most, least, and least once it has been at 3
	struct PropertyAIAlertCap { int32_t most, least, relax; };
	// AI_Grub_Combat (shkaipr.h sAIGrubCombatParams): feet from its target it leaps within, it bites within; its bite's stimulus and intensity; its
	// leap's speed forward and up (feet a second); milliseconds between leaps, least and most
	struct PropertyAIGrubCombat { float leap, bite; char stimulus[32]; float intensity, forward, up; uint32_t least, most; };
	static_assert( sizeof( PropertyAIGrubCombat ) == 60, "AI_Grub_Combat is 60 bytes in the files" );
	// AI_Swarm (sAISwarmParams): feet from its target it closes to, then backs off to
	struct PropertyAISwarm { float close, backOff; };
	// P$AI_AwareC: milliseconds before awareness falls from 1, 2, 3
	struct PropertyAIAwareCap { int32_t low, moderate, high, reserved; };
	// P$AIGunDesc: its range (unused), where it fires from (vhot), milliseconds before, between and after a burst's shots, its aim's error (65536 a turn)
	struct PropertyHTHCombatDist { float near, ideal, huge; }; // HTHCombatDist: feet a melee AI backs off within, fights at, charges beyond (aimultcb.cpp)
	struct PropertyAIRanges { float ranges[4]; }; // AIRCRanges: feet a ranged AI's distance classes end at (aicbrnew.cpp)
	struct PropertyAIGunDesc { float range; float offset[3]; int32_t startLag, burstLag, endLag; uint16_t error; };
	static_assert( sizeof( PropertyAIGunDesc ) == 30, "AIGunDesc is 30 bytes in System Shock 2's files" );
	// P$PlayerGun: its hand model (seen from the eye) and where it is from the eye, the game's axes (forward, left, up) and units
	struct PropertyPlayerGun {
		uint32_t flags;
		char hand[16];
		char flash[16];
		float offset[3];
	};
	// P$MotPlyrLi (motprop.cpp's MotPlyrLimbOff, sMPlayerLimbOffsets): where the player's arm is from the eye (the game's axes and units: forward, left,
	// up) and how it is turned (degrees about x, y and z: bank, pitch, heading), on a player arm motion schema's archetype
	struct PropertyLimbOffsets {
		float position[3];
		float degrees[3];
	};
	static_assert( sizeof( PropertyLimbOffsets ) == 24, "MotPlyrLimbOff is two vectors" );
	// P$GunKick (shkgnbas.h sGunKick), per setting: the gun model's kick (pitch, its most, heading, return rate; back, its most, return rate), and
	// the jolt of the player's view (pitch, heading; angles of 65536 a turn) a shot gives
	#pragma pack(push, 2)
	struct PropertyGunKickSetting {
		float preKick;
		uint16_t kickPitch, kickPitchMax, kickHeading, kickReturn;
		float kickBack, kickBackMax, kickBackReturn;
		int16_t joltPitch, joltHeading;
		float joltBack;
	};
	#pragma pack(pop)
	struct PropertyGunKick { PropertyGunKickSetting settings[3]; };
	static_assert( sizeof( PropertyGunKick ) == 96, "GunKick is 96 bytes in the files" );
	// GunFlash link data: on which vhot of its hand model, and its flags (1: thrown out, a shell; else a flash)
	struct LinkGunFlash { int32_t vhot, flags; };
	// Projectile link data: which ammo (its order: 1 the first) and setting (-1 any) a gun's projectile is
	struct LinkProjectile { int32_t order, setting; };
	// AIProjectile link data (sAIProjectileRel, aiprrngd.h): how an AI picks and fires it, its burst, its accuracy, the creature joint it leaves from
	// (kCJ_*: 12 the right fingers; 0 none, its launch offset) and its vhot, then the game's own bookkeeping
	struct LinkAIProjectile { int32_t constraint, data, targeting, desire; float delay; int32_t leads, ammo, burst, accuracy, joint, vhot; float since; int32_t others; };
	static_assert( sizeof( LinkAIProjectile ) == 52, "AIProjectile link data is 52 bytes in the files" );

	// P$CfgTweqDe (sTweqBaseConfig): its type, curve, animation and misc flags, a pad, then its rate, milliseconds until it is gone
	struct PropertyTweqDelete { uint8_t type, curve, animation, misc; uint16_t pad, rate; };
	static_assert( sizeof( PropertyTweqDelete ) == 8, "CfgTweqDelete is 8 bytes in the files" );
	// CfgTweqEmit: after its rate (ms) an emittee, up to `frames` of them, sent at `velocity` (feet a second) (tweqbase.h sTweqEmitterConfig)
	struct PropertyTweqEmit { PropertyTweqDelete base; int32_t frames; char emittee[16]; pod::Vector3f velocity, random; };
	static_assert( sizeof( PropertyTweqEmit ) == 52, "CfgTweqEmit is 52 bytes in the files" );
	// CfgTweqScale: its scale by axis, each a rate, its low and its high (sTweqVectorConfig)
	struct PropertyTweqScale { PropertyTweqDelete base; pod::Vector3f axes[3]; uint8_t primary, pad[3]; };
	static_assert( sizeof( PropertyTweqScale ) == 48, "CfgTweqScale is 48 bytes in the files" );
	// ParticleGroup: a cloud of particles drawn about its object (pgrpprop.cpp's ReadObj, the 32-bit game's ParticleGroup as written, 324 bytes): how
	// they are drawn (4 a disk of one colour, 5 a bitmap scaled), how many, their colour (a palette index, its alpha), their size and the radius of
	// their arrangement (the game's units), a bitmap's name
	struct PropertyParticleGroup {
		uint8_t head[40]; int32_t render, motion, animation, d, e, count; uint8_t list[24]; pod::Vector3f velocity, gravity; uint8_t color[4];
		uint8_t flags[8]; uint32_t launch; pod::Vector3f spin; int32_t pulsePeriod; float pulsePercentage, fixedScale; uint8_t flags2[8];
		int32_t msOffset; float size; uint8_t rest[256 - 168]; char bitmap[16]; uint8_t tail[324 - 272];
	};
	static_assert( sizeof( PropertyParticleGroup ) == 324, "ParticleGroup is 324 bytes in the files" );
	static_assert( offsetof( PropertyParticleGroup, size ) == 164 && offsetof( PropertyParticleGroup, bitmap ) == 256 && offsetof( PropertyParticleGroup, fixedScale ) == 148, "ParticleGroup's fields where the game wrote them" );
	// P$AnimLight (litprops.h sAnimLightProp): an animated light; the world's cells name it by its light_data_index (animlgt.c AnimLightSetCellList),
	// its mode (animlgte.h: 3 minimum, off; 4 maximum, on; 5 extinguished) and brightness its state as the mission was saved
	struct PropertyAnimLight {
		float brightness; pod::Vector3f offset;
		int32_t refresh; uint16_t firstLightToCell, numCellsReached; int16_t lightDataIndex, mode; int32_t timeRising, timeFalling;
		float minBrightness, maxBrightness, current; int32_t rising, countdown, inactive;
		float radius; int32_t notifyScript, quad; float innerRadius;
	};
	static_assert( sizeof( PropertyAnimLight ) == 76, "AnimLight is 76 bytes in the files" );
	// PGLaunchInfo (parttype.h ParticleLaunchInfo): where a launched particle starts (0 a box, 1 a sphere's shell between two radii, 2 a cylinder),
	// how fast, how long it lives; in its object's axes unless unrotated
	struct PropertyParticleLaunch {
		int32_t type; pod::Vector3f locMin, locMax, velMin, velMax; float radiusMin, radiusMax, timeMin, timeMax; int32_t velUnrotated, locUnrotated;
		uint8_t fixed[140 - 76];
	};
	static_assert( sizeof( PropertyParticleLaunch ) == 140, "PGLaunchInfo is 140 bytes in the files" );
	// FrameAniConfig: a bitmap animation's frames a second
	struct PropertyFrameAnimation { float fps; uint8_t clamp, bounce, kill, pad; };
	static_assert( sizeof( PropertyFrameAnimation ) == 8, "FrameAniConfig is 8 bytes in the files" );

	struct PropertyFrobInfo {
		uint32_t world_action;
		uint32_t inv_action;
		uint32_t tool_action;
		uint32_t pad;
	};

	enum PropertyRenderTypeEnum : int32_t {
		RENDER_NORMALLY = 0,
		RENDER_NOT_AT_ALL = 1,
		RENDER_UNLIT = 2,
		RENDER_EDITOR_ONLY = 3,
	};

	// P$AnimTex, "Texture Anim Data": milliseconds a frame; flags, 1 wrap (the only one the game's data sets)
	struct PropertyAnimTex {
		int32_t rate;
		int32_t flags;
	};

	// P$CfgTweqModels (engfeat/tweqbase.h): models in turn, each rate + 1 milliseconds; animation flags 1 no limit, 2 always run (else seen), 4 wrap (else
	// bounce), 8 one bounce; halt 0 kill, 1 remove the tweq, 2 stop, 3 go on, 4 slay; misc flags 2 scripts told, 4 random, 128 negative logic
	struct PropertyTweqModels {
		int8_t type, curve, animation, halt;
		uint16_t misc, rate;
		char names[6][16];
	};
	// P$StTweqModels: animation state flags 1 on, 2 going back; milliseconds toward the next, the model shown
	struct PropertyTweqState {
		uint16_t animation, misc;
		uint16_t time;
		int16_t frame;
	};

	// a world polygon of this texture shows the sky (the "sky hack"); the mission's sky is the FAMILY chunk's first name, its faces skyhw/<name>{n,e,s,w,t,b}
	constexpr uint8_t SKY_TEXTURE = 249;
	const limen::stl::string SKY_MATERIAL = "sky";

	struct PropertyPhysType {
		enum int32_t {
			OBB	  		= 0,
			SPHERE   	= 1,
			SPHERE_HAT	= 2,
			NONE	 	= 3,
		};
		int32_t type;
		int32_t num_submodels;
		int32_t remove_on_sleep;
		int32_t special;
	};

	struct PropertyPhysAttr {
		float gravity;
		float mass;
		float density;
		float elasticity;
		float base_friction;
		pod::Vector3f cog_offset;
		int32_t rot_axes;
		int32_t rest_axes;
		int32_t climbable_sides;
		int32_t edge_trigger;
		float pore_size;
	};

	struct PropertyPhysDims {
		float radius[2];
		pod::Vector3f offset[2];
		pod::Vector3f size;
		int32_t pt_vs_terrain;
		int32_t pt_vs_not_special;
	};

	struct PropertyPhysState {
		pod::Vector3f location;
		pod::Vector3f facing;
		pod::Vector3f velocity;
		pod::Vector3f rot_velocity;
	};
	// P$PhysContr (phprops.h cPhysControlProp): what physics controls of it; kCPT_Location (8) holds it where it is
	struct PropertyPhysControl {
		uint32_t types;
		pod::Vector3f axis_velocity;
		pod::Vector3f velocity;
		pod::Vector3f rot_velocity;
	};


	constexpr uint8_t SCHEMA_LOOP_POLY	= 0x01;
	constexpr uint8_t SCHEMA_LOOP_COUNT = 0x02;

	struct PropertySchPlayParams {
		enum uint32_t {
			SCH_PLAY_RETRIGGER 	= (1 << 0),
			SCH_PAN_POS 		= (1 << 1),
			SCH_PAN_RANGE	  	= (1 << 2),
			SCH_NO_REPEAT	  	= (1 << 3),
			SCH_NO_CACHE	   	= (1 << 4),
			SCH_STREAM		 	= (1 << 5),
			SCH_PLAY_ONCE	  	= (1 << 6),
			SCH_NO_COMBAT	  	= (1 << 7),
			SCH_NET_AMBIENT		= (1 << 8),
			SCH_LOC_SPATIAL		= (1 << 9),
		};
		uint32_t flags;
		int32_t volume;
		int32_t pan;
		int32_t initialDelay;
		int32_t fade;
	};

	struct PropertySchLoopParams {
		uint8_t flags;
		uint8_t maxSamples;
		uint16_t count;
		uint16_t intervalMin;
		uint16_t intervalMax;
	};

	struct PropertySchSamp {
		limen::stl::string name;
		uint8_t weight;
	};

	struct PropertySongParams {
		char songName[32];
	};

	constexpr size_t kSONG_MaxStringLen = 32;

	struct sSongInfo {
		char id[kSONG_MaxStringLen];
	};

	struct sSongSectionInfo {
		char id[kSONG_MaxStringLen];
		int32_t volume;
		int32_t loopCount;
	};

	struct sSongSampleInfo {
		char name[kSONG_MaxStringLen];
	};

	struct sSongEventInfo {
		char eventString[kSONG_MaxStringLen];
		uint32_t flags;
	};

	struct sSongGotoInfo {
		int32_t sectionIndex;
		int32_t probability;
	};

	struct sTagDBData {
		int32_t objId;
		float weight;
	};

	struct cTagDBKey {
		uint32_t type;
		union {
			struct {
				int32_t minVal;
				int32_t maxVal;
			};
			uint8_t aEnum[8];
		};
	};
#pragma pack(pop)

	// pseudo-structs
	struct DarkSchema {
		limen::stl::string name;
		limen::stl::vector<PropertySchSamp> wavs;
		PropertySchPlayParams playParams{};
		PropertySchLoopParams loopParams{};

		limen::stl::string classTag;
		limen::stl::string msg;
		limen::stl::string action;

		// can probably deduce without these
		bool hasPlayParams = false;
		bool hasLoopParams = false;
	};

	// P$Scripts: up to four names; inherit is dark's "don't inherit" unset, the donors' scripts follow
	struct DarkScripts {
		limen::stl::vector<limen::stl::string> names;
		bool inherit = true;
	};
	// where an object inherits unset properties from: a MetaProp link's target and its LD$MetaProp priority; the archetype's is 0
	struct DarkDonor {
		int32_t id = 0;
		int32_t priority = 0;
	};

	struct SongGoto {
		int32_t sectionIndex;
		int32_t probability;
	};

	struct SongEvent {
		limen::stl::string eventString;
		uint32_t flags;
		limen::stl::vector<SongGoto> gotos;
	};

	struct SongSample {
		limen::stl::string name;
	};

	struct SongSection {
		limen::stl::string id;
		int32_t volume;
		int32_t loopCount;
		limen::stl::vector<SongSample> samples;
		limen::stl::vector<SongEvent> events;
	};

	struct Song {
		limen::stl::string id;
		limen::stl::vector<SongEvent> globalEvents;
		limen::stl::vector<SongSection> sections;
	};

	// what a mission saved of a creature (CRET_SYSTEM): type and joint rotations by joint id
	struct DarkCreature {
		int32_t type = 0;
		limen::stl::vector<pod::Vector4f> rotations;
	};

	// the game's motion database (Data/motiondb.bin): which motion a creature of a kind makes for some tags
	// the match is the game's own (framewrk/tagdbdat.cpp MatchPartialSet), the schema's first motion is the answer
	struct MotionDatabase {
		struct Branch { uint32_t type = 0; int32_t min = 0, max = 0, child = -1; };
		struct Node { limen::stl::vector<std::pair<int32_t, float>> data; limen::stl::vector<Branch> branches; };
		bool loaded = false, failed = false;
		limen::stl::vector<limen::stl::string> motions; // by index, lower case
		limen::stl::unordered_map<limen::stl::string, uint32_t> tags; // lower case name to type
		limen::stl::vector<std::pair<bool, float>> tagInfo; // mandatory, weight
		limen::stl::vector<Node> nodes;
		limen::stl::vector<int32_t> roots;
		limen::stl::vector<limen::stl::vector<uint32_t>> schemas; // the motions of each
		limen::stl::vector<int32_t> archetypes; // each schema's archetype, an index into `named` (-1 none)
		// how each motion moves: its root's way over it (feet) and its seconds (motdbase.h sMotStuff)
		struct Stuff { uint32_t flags = 0; pod::Vector3f xlat = {}; float duration = 0.0f; };
		limen::stl::vector<Stuff> stuff;
		// each schema's: its flags (0x2 a fixed duration, 0x4 a time warp, 0x8 a stretch, 0x10 a fixed distance: motschem.h), its time's and its
		// distance's modifiers
		struct Scale { uint32_t flags = 0; float time = 0.0f, distance = 0.0f; };
		limen::stl::vector<Scale> scales;
		limen::stl::vector<limen::stl::string> named; // the archetypes' names, as the gamesys names them (lower case)

		bool load( const limen::stl::string& filename = "game://Data/motiondb.bin" );
		// the schema for a list of tags ("stand, human") separated by commas, -1 none
		int32_t schema( int32_t actor, const limen::stl::string& tags );
		// its motion: the schema's `which`th, else its first (a player's arm's first is the camera's synch, camsynch: its arm's are the rest, mvrplyr.cpp)
		bool find( int32_t actor, const limen::stl::string& tags, limen::stl::string& motion, size_t which = 0 );
		// a schema's motions, in its order (a walk's strides, left then right), by name
		limen::stl::vector<limen::stl::string> motionsOf( int32_t schema ) const;
		// how fast one going by its motions moves (feet a second: its root's way over its time, as the schema scales them and `warp`, the
		// creature's TimeWarp, slows it: mvrgloco.cpp), and how much slower than as captured it plays (its time warp; 1 none)
		float speedOf( int32_t schema, float warp = 1.0f ) const;
		float slowedOf( int32_t schema, float warp = 1.0f ) const;
	};

	struct DarkRoomPortal {
		int32_t portalId;
		int32_t index;
		impl::WRPlane portalPlane;
		limen::stl::vector<impl::WRPlane> edgePlanes;
		int32_t farRoomId;
		int32_t nearRoomId;
		pod::Vector3f center;
		int32_t farPortalId;
	};

	struct DarkRoom {
		int32_t objId;
		int16_t roomId;
		pod::Vector3f center;
		impl::WRPlane planes[6];

		limen::stl::vector<DarkRoomPortal> portals;
		limen::stl::vector<limen::stl::vector<float>> portalDists;
		limen::stl::vector<limen::stl::vector<int32_t>> watchList;

		// half size by the axis of each plane's normal, rooms have their planes in any order
		pod::Vector3f getSize() const {
			pod::Vector3f size = {};
			for ( int i = 0; i < 6; ++i ) {
				const auto& n = planes[i].normal;
				int axis = std::abs(n.x) >= std::abs(n.y) && std::abs(n.x) >= std::abs(n.z) ? 0 : ( std::abs(n.y) >= std::abs(n.z) ? 1 : 2 );
				size[axis] = std::max( size[axis], -(limen::vector::dot(n, center) + planes[i].d) );
			}
			return size;
		}

		bool contains( const pod::Vector3f& pt ) const {
			for (int i = 0; i < 6; ++i) {
				if ( limen::vector::dot(planes[i].normal, pt) + planes[i].d > 0.001f ) {
					return false;
				}
			}
			return true;
		}
	};


	// Speech_DB (speech.cpp's SpeechLoad): its domain's concepts (by slot) and their priorities, then each voice's tag database for each
	// concept: the schemas it may say, each with the tags of the branches to it ("" none: always)
	struct DarkSpeech {
		struct Said { int32_t schema = 0; float weight = 1.0f; limen::stl::string tags; };
		limen::stl::vector<limen::stl::string> concepts;
		limen::stl::vector<int32_t> priorities;
		limen::stl::vector<limen::stl::vector<limen::stl::vector<Said>>> voices; // by voice, by concept
	};
	struct DarkContext {
		limen::stl::vector<uint8_t> buffer;

		limen::stl::unordered_map<limen::stl::string, impl::DarkDBInvItem> inventory;
		limen::stl::vector<limen::stl::string> families;

		limen::stl::unordered_map<int32_t, limen::stl::string> archetypes; // SymName of archetypes, metaproperties and objects
		// each object's donors in lookup order: metaproperties by descending priority, the archetype last
		limen::stl::unordered_map<int32_t, limen::stl::vector<DarkDonor>> donorMap;
		limen::stl::unordered_map<uint32_t, int32_t> metaPropPriority; // LD$MetaProp by link id
		limen::stl::unordered_map<int32_t, limen::stl::string> modelNames;
		limen::stl::unordered_map<int32_t, limen::stl::string> customNames;
		
		limen::stl::vector<bool> objects;
		struct {
			limen::stl::unordered_map<int32_t, PropertyPosition> position;
			limen::stl::unordered_map<int32_t, PropertyLight> light;
			limen::stl::unordered_map<int32_t, PropertyLightColor> lightColor;
			limen::stl::unordered_map<int32_t, PropertyCretPose> cretPose;
			limen::stl::unordered_map<int32_t, limen::stl::string> motActorTags;
			limen::stl::unordered_map<int32_t, pod::Vector3f> scale; // the model's, along the object's x, y, z
			limen::stl::unordered_map<int32_t, PropertyDoor> rotDoor;
			limen::stl::unordered_map<int32_t, PropertyDoor> transDoor;
			limen::stl::unordered_map<int32_t, PropertyFrobInfo> frobInfo;
			limen::stl::unordered_map<int32_t, PropertyBaseGunDesc> baseGunDesc;
			limen::stl::unordered_map<int32_t, PropertyPlayerGun> playerGun;
			limen::stl::unordered_map<int32_t, PropertyGunKick> gunKick;
			limen::stl::unordered_map<int32_t, int32_t> stackCount; // P$StackCoun: how many one is (a clip's rounds)
			limen::stl::unordered_map<int32_t, limen::stl::string> combineType; // P$CombineTy: what it stacks with (StdClip, nanite, MedicalKit)
			limen::stl::unordered_map<int32_t, uint16_t> spray; // P$Projectil: a projectile's at once (a shotgun's pellets)
			limen::stl::unordered_map<int32_t, int32_t> meleeType; // P$Melee Typ: a melee weapon
			limen::stl::unordered_map<int32_t, int32_t> hasRefs; // P$HasRefs: 0 is in no place of the world the game draws (rendprop.h: a trigger's box, a button's)
			limen::stl::unordered_map<int32_t, int32_t> blocksVision; // P$AI_BlkVis: an AI does not see through it (aisgtcst.cpp)
			limen::stl::unordered_map<int32_t, int32_t> zBias; // P$Z-Bias: drawn nearer than where it is by this much (a sign on a wall: gfxprop.cpp, rendobj.cpp)
			limen::stl::unordered_map<int32_t, limen::stl::string> limbModel; // P$InvLimbMo: a melee weapon's arm in hand, a creature model (wrench_h)
			limen::stl::unordered_map<int32_t, PropertyLimbOffsets> limbOffsets; // P$MotPlyrLi: a player arm schema's arm from the eye
			limen::stl::unordered_map<int32_t, int32_t> hitPoints; // P$HitPoints: its health
			limen::stl::unordered_map<int32_t, int32_t> weaponType; // P$ShockWeap: 0 conventional, 1 energy, 2 heavy, 3 annelid, 4 psi
			limen::stl::unordered_map<int32_t, pod::Vector3f> initialVelocity; // P$PhysInitV: what it is launched at, the game's units a second (forward first)
			limen::stl::unordered_map<int32_t, int32_t> collision; // P$Collision: as it hits (1 bounce, 2 destroyed, 4 slain: its corpse made)
			limen::stl::unordered_map<int32_t, PropertyTweqDelete> tweqDelete; // P$CfgTweqDe: slain after its rate, milliseconds
			limen::stl::unordered_map<int32_t, PropertyTweqEmit> tweqEmit; // P$CfgTweqEm: what it sends out (a Delayed Explosion its DebrisExp, a turret's wreck its top)
			limen::stl::unordered_map<int32_t, PropertyTweqScale> tweqScale; // P$CfgTweqSc: how it grows (an explosion's sprite: twice)
			limen::stl::unordered_map<int32_t, PropertyParticleGroup> particleGroup; // P$ParticleG: the particles it is (not inherited)
			limen::stl::unordered_map<int32_t, PropertyAnimLight> animLight; // P$AnimLight: its lightmap layer and state
			limen::stl::unordered_map<int32_t, limen::stl::string> materialTag; // P$Material  (Material Tags): what it sounds as (a texture object's: Material Metal)
			limen::stl::unordered_map<int32_t, PropertyParticleLaunch> particleLaunch; // P$PGLaunchI: how its particles are launched (not inherited)
			limen::stl::unordered_map<int32_t, PropertyFrameAnimation> frameAnimation; // P$FrameAniC: a bitmap animation's rate
			limen::stl::unordered_map<int32_t, PropertyPhysType> physType;
			limen::stl::unordered_map<int32_t, PropertyPhysAttr> physAttr;
			limen::stl::unordered_map<int32_t, PropertyPhysDims> physDims;
			limen::stl::unordered_map<int32_t, PropertyPhysState> physState;
			limen::stl::unordered_map<int32_t, PropertyPhysControl> physControl;
			limen::stl::unordered_map<int32_t, PropertyAmbient> ambient;
			limen::stl::unordered_map<int32_t, PropertySchPlayParams> schPlayParams;
			limen::stl::unordered_map<int32_t, PropertySchLoopParams> schLoopParams;
			limen::stl::unordered_map<int32_t, limen::stl::vector<PropertySchSamp>> schSamps;
			limen::stl::unordered_map<int32_t, limen::stl::string> objSoundName;
			limen::stl::unordered_map<int32_t, limen::stl::string> classTag;
			limen::stl::unordered_map<int32_t, limen::stl::string> schMsg;
			limen::stl::unordered_map<int32_t, limen::stl::string> schAction;

			limen::stl::unordered_map<int32_t, int32_t> tripFlags;
			limen::stl::unordered_map<int32_t, int32_t> locked; // P$Locked: a door or button that will not open
			limen::stl::unordered_map<int32_t, float> delayTime; // P$DelayTime: a TrapDelay's, seconds
			limen::stl::unordered_map<int32_t, limen::stl::string> qbName; // P$QBName: quest bit name
			limen::stl::unordered_map<int32_t, int32_t> qbVal; // P$QBVal: quest bit value
			limen::stl::unordered_map<int32_t, int32_t> roomGrav; // P$RoomGrav: share of gravity, hundredths
			limen::stl::unordered_map<int32_t, PropertyMovingTerrain> movingTerrain; // P$MovingTer: an elevator

			limen::stl::unordered_map<int32_t, DarkScripts> script;
			limen::stl::unordered_map<int32_t, limen::stl::string> useMsg; // P$UseMsg: a TrapMessage's text, `name: "text"`
			limen::stl::unordered_map<int32_t, limen::stl::string> ai; // P$AI: behaviour set; having one makes it an ai
			limen::stl::unordered_map<int32_t, PropertyAIDevice> aiDevice;
			limen::stl::unordered_map<int32_t, PropertyAICamera> aiCamera;
			limen::stl::unordered_map<int32_t, PropertyAITurret> aiTurret;
			limen::stl::unordered_map<int32_t, PropertyAIVision> aiVision;
			limen::stl::unordered_map<int32_t, PropertyAIAwareDelay> aiAwareDelay;
			limen::stl::unordered_map<int32_t, PropertyAIAlertCap> aiAlertCap;
			limen::stl::unordered_map<int32_t, limen::stl::string> speechVoice; // P$SpchVoice: the voice an AI speaks with (an archetype's name)
			limen::stl::unordered_map<int32_t, int32_t> voiceIndex; // P$VoiceIdx: a voice's place in Speech_DB's voices
			limen::stl::unordered_map<int32_t, PropertyAIAwareCap> aiAwareCap;
			limen::stl::unordered_map<int32_t, PropertyAIGunDesc> aiGun;
			limen::stl::unordered_map<int32_t, float> aiTurnRate; // P$AI_TurnRa: degrees a second
			limen::stl::unordered_map<int32_t, int32_t> aiHearing; // P$AI_Hearin: 0 deaf .. 5
			limen::stl::unordered_map<int32_t, int32_t> aiTeam; // P$AI_Team: 0 good, 1 neutral, 2-6 bad 1-5
			limen::stl::unordered_map<int32_t, int32_t> aiFreeKnow; // P$AI_FreeKn: milliseconds it follows one it lost
			limen::stl::unordered_map<int32_t, PropertyHTHCombatDist> hthCombat;
			limen::stl::unordered_map<int32_t, PropertyAIRanges> aiRanges;
			limen::stl::unordered_map<int32_t, float> timeWarp; // P$TimeWarp: a creature's motions this much slower
			limen::stl::unordered_map<int32_t, int32_t> aiPatrol; // P$AI_Patrol: it patrols its AIPatrol links
			limen::stl::unordered_map<int32_t, float> protocolExplode; // P$ProtocolEx: feet from its target within which a protocol droid blows up
			limen::stl::unordered_map<int32_t, float> aiMoveSpeed; // P$AI_MoveSp: a non-creature's (and a gliding creature's) speed, feet a second at its fastest's half
			limen::stl::unordered_map<int32_t, float> aiMoveZOffset; // P$AI_MoveZO: feet over the floor it keeps (a flyer's)
			limen::stl::unordered_map<int32_t, int32_t> aiBroadcast; // P$AI_BcstSe: its first word, its broadcasts (its speech) disabled (aisound.cpp)
			limen::stl::unordered_map<int32_t, PropertyAIGrubCombat> aiGrubCombat; // P$AI_Grub_C
			limen::stl::unordered_map<int32_t, PropertyAISwarm> aiSwarm; // P$AI_Swarm
			limen::stl::unordered_map<int32_t, limen::stl::vector<uint8_t>> aiSignalResponse; // P$AI_SigRsp: a signal's name, its priority, its steps (as they are)
			limen::stl::unordered_map<int32_t, limen::stl::string> signalType; // P$SignalTyp: an AI signal trap's signal

			limen::stl::unordered_map<int32_t, float> renderAlpha;
			limen::stl::unordered_map<int32_t, float> selfIllum;
			limen::stl::unordered_map<int32_t, int32_t> renderType;
			limen::stl::unordered_map<int32_t, PropertyAnimTex> animTex;
			limen::stl::unordered_map<int32_t, PropertyTweqModels> tweqModels;
			limen::stl::unordered_map<int32_t, PropertyTweqState> tweqModelsState;
		} properties;

		limen::stl::unordered_map<limen::stl::string, limen::stl::string> fileDatabase;
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> useMessages; // the game's strings a UseMsg names
		limen::stl::vector<limen::stl::unordered_map<limen::stl::string, limen::stl::string>> levelStrings; // level01.str...: each deck's logs' names and texts
		limen::stl::unordered_map<int32_t, limen::stl::vector<uint8_t>> logs[9]; // P$Logs1..9: a deck's logs an object gives (sLogData: e-mails, logs, notes, videos bits)
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> shortNames; // the game's names of its archetypes (DarkGame's)

		limen::stl::unordered_map<int32_t, DarkSchema> schemas;
		limen::stl::vector<DarkLinkData> links;
		limen::stl::unordered_map<uint32_t, PropertyTerrainPath> terrainPaths; // by link id
		limen::stl::unordered_map<uint32_t, LinkProjectile> projectileLinks; // LD$Projecti by link id
		limen::stl::unordered_map<uint32_t, LinkAIProjectile> aiProjectileLinks; // LD$AIProjec by link id
		limen::stl::unordered_map<uint32_t, limen::stl::vector<uint8_t>> aiWatchLinks; // LD$AIWatchO by link id: a watch's settings and steps, as they are
		limen::stl::unordered_map<uint32_t, LinkGunFlash> gunFlashLinks; // LD$GunFlash by link id
		limen::stl::unordered_map<uint32_t, float> receptronDamage; // LD$Receptro by link id: a "damage" reaction's multiplier
		limen::stl::unordered_map<uint32_t, float> stimIntensity; // LD$arSrcDes by link id: a stimulus source's intensity
		limen::stl::unordered_map<uint32_t, float> stimRadius; // and its radius, a radius propagator's (its first word 2), the game's units
		// weapons' links by their source: a gun's projectiles, a projectile's stimuli and the ammo it is in (Clip), and by an ammo what is in it
		struct {
			bool built = false;
			limen::stl::unordered_map<int32_t, limen::stl::vector<DarkLinkData>> projectiles, stimuli, flashes, receptrons;
			limen::stl::unordered_map<int32_t, limen::stl::vector<int32_t>> clips, fed, corpses;
			limen::stl::unordered_map<int32_t, limen::stl::vector<int32_t>> particles; // the particle groups attached to it (ParticleAttachement), by it
			limen::stl::unordered_map<int32_t, limen::stl::vector<int32_t>> ranged; // an AI's guns (AIRangedWeapon), by it
			limen::stl::unordered_map<int32_t, limen::stl::vector<DarkLinkData>> shots; // an AI's projectiles (AIProjectile)
			limen::stl::unordered_map<int32_t, limen::stl::vector<int32_t>> swings; // its melee weapons (Weapon)
			limen::stl::unordered_map<int32_t, limen::stl::vector<int32_t>> patrols, heading; // a patrol marker's next (AIPatrol); the one an AI heads for (AICurrentPatrol)
			limen::stl::unordered_map<int32_t, limen::stl::vector<DarkLinkData>> watches; // an AI's watches (AIWatchObj), by it
			limen::stl::unordered_map<int32_t, limen::stl::vector<int32_t>> apparitions; // where an apparition appears (ApparStart), by it
		} weaponLinks;
		limen::stl::unordered_map<limen::stl::string, ext::lgs::Skeleton> skeletons;
		limen::stl::unordered_map<int32_t, DarkCreature> creatures; // by object
		impl::MotionDatabase motions;
		limen::stl::unordered_map<uint16_t, limen::stl::string> linkFlavorNames;
		DarkSpeech speech;

		limen::stl::unordered_map<int16_t, size_t> roomNodes;
		limen::stl::vector<int32_t> roomEAX;
		limen::stl::vector<DarkRoom> rooms;
		// by node: its object's properties and links, the source of its description
		limen::stl::unordered_map<size_t, ext::lgs::DarkObject> nodeObjects;

		limen::stl::unordered_map<limen::stl::string, limen::stl::vector<uint8_t>> palettes;
		limen::stl::vector<int32_t> textureToMaterialId;
		size_t materialsMade = 0; // the model's materials loadMaterials has made, the first ones
		limen::stl::vector<limen::graph::TextureAnimation> animations; // its textures with frames, `textures.animated`
		limen::stl::unordered_map<limen::stl::string, int32_t> textureObjects; // the game's `t_fam/<family>/<name>` objects by lower case name, once asked

		const limen::stl::vector<DarkDonor>& donors( int32_t objId ) const {
			static const limen::stl::vector<DarkDonor> none;
			auto it = donorMap.find( objId );
			return it != donorMap.end() ? it->second : none;
		}
		// the donor that is not a metaproperty, 0 if none
		int32_t archetypeOf( int32_t objId ) const;
		// the first name up the archetype chain, "" if none
		limen::stl::string archetypeName( int32_t objId ) const;
		// own scripts, then each donor's depth first until one does not inherit; each once, case-insensitive
		limen::stl::vector<limen::stl::string> scriptsOf( int32_t objId ) const;

		// own value, else the first donor's, depth first; values are not merged
		template<typename T>
		bool findInheritedProperty(int32_t objId, const limen::stl::unordered_map<int32_t, T>& propMap, T& outValue, int depth = 0) const {
			auto it = propMap.find(objId);
			if ( it != propMap.end() ) {
				outValue = it->second;
				return true;
			}
			if ( depth >= 64 ) return false; // a donor loop
			for ( const auto& donor : donors( objId ) ) if ( findInheritedProperty( donor.id, propMap, outValue, depth + 1 ) ) return true;
			return false;
		}
	};

	// the stages (mis_*.cpp)
	void parseRelations( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parsePartitionedLinks( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	bool parseRoom(limen::stl::reader& reader, DarkRoom& outRoom);
	void parseRoomEAX( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseRooms( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void processRooms( limen::graph::ImportContext& import, impl::DarkContext& ctx );
	// a tag database (cTagDBDatabase::Load): each datum (an object, its weight) under the tags of the branches to it ("Event Shoot, WeaponType Pistol")
	void walkTagTree(
		limen::stl::reader& reader,
		const limen::stl::unordered_map<int32_t, limen::stl::string>& tagMap,
		const limen::stl::unordered_map<int32_t, limen::stl::string>& valueMap,
		const limen::stl::string& currentTags,
		const std::function<void( int32_t object, float weight, const limen::stl::string& tags )>& each
	);
	void parseSchSamp( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseObjVec( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseTextures( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseSchemas( impl::DarkContext& ctx );
	bool parseSong( const limen::stl::vector<uint8_t>& buffer, impl::Song& outSong );
	void loadMaterials( limen::graph::ImportContext& import, impl::DarkContext& ctx );
	// the mission's sky from its FAMILY chunk: the six faces as the graph's `sky.image`
	void loadSky( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	typedef limen::stl::unordered_map<limen::stl::string, limen::stl::string> FileDatabase;
	typedef limen::stl::unordered_map<limen::stl::string, limen::stl::vector<uint8_t>> Palettes;
	// a texture by name: `family/texture`, `texture`, or a model's `name@how`; false if not found
	bool readTexture( const FileDatabase& fileDatabase, const limen::stl::vector<limen::stl::string>& families, Palettes& palettes, const limen::stl::string& name, pod::Image& image, limen::stl::string* path = NULL ); // path: where it was found, even if unreadable
	// a strings file, `name:"text"` with `//` comments, keyed lower case
	limen::stl::unordered_map<limen::stl::string, limen::stl::string> parseStrings( const limen::stl::string& text );
	// a UseMsg's text, `name` or `name: "text"`: the game's string for the name, else its inline text
	limen::stl::string useMessage( const limen::stl::unordered_map<limen::stl::string, limen::stl::string>& messages, const limen::stl::string& useMsg );
	// the game archives a mission reads: FAM, MESH, BITMAP, OBJ, MOTIONS; sounds stay mounted separately
	// mounted with the first mission and held while a model holds it as limen::graph::Model::source
	struct DarkGame {
		limen::vfs::Mount fam, msh, bmp, obj, mot;
		FileDatabase fileDatabase;
		Palettes palettes;
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> useMessages; // usemsg.str
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> shortNames; // objshort.str: an archetype's name as the game shows it (its name's spaces underscores, lower case)
		limen::stl::vector<limen::stl::unordered_map<limen::stl::string, limen::stl::string>> levelStrings; // level01.str to level09.str (System Shock 2's decks' logs)
		std::mutex mutex; // standalone texture reads share the palettes
	};
	std::shared_ptr<DarkGame> darkGame();
	void parseWorld( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	// the AI's path database (AIPATH: its cells, the floor's convex polygons, and the links between them its walkers may take) as a navigation
	// mesh; false: none, or not of the version read
	bool parsePaths( impl::DarkContext& ctx, const impl::DarkDBInvItem& item, limen::nav::Mesh& out );
	void loadObjects( limen::graph::ImportContext& import, impl::DarkContext& ctx );
	// a weapon's or ammo's (System Shock 2's guns, melee weapons and clips) into its object (mis_weapons.cpp)
	void bindWeapon( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object );
	// its log (System Shock 2's: an EmailRoom's or a TrapEmail's e-mail, a log disc's log), by its scripts and its LogsN; none: left unset
	void bindLog( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object );
	// a colour of the game's palette (SHOCKPAL, by index), white without it (mis_weapons.cpp)
	pod::Vector4f paletteColor( uint8_t index, float alpha );
	// a placed object the game draws as particles (fx_particle): its ParticleGroup and PGLaunchInfo as the engine's emitter (mis_weapons.cpp)
	void bindParticles( impl::DarkContext& ctx, int32_t id, limen::description::Builder& builder );
	// a guard's (a camera's, a turret's) settings from its AI's properties, its model's joints (`skeleton`, jointed) and nodes (named after `node`)
	void bindGuard( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object, const ext::lgs::Skeleton& skeleton, const limen::stl::string& node, const limen::stl::string& model );
	// a walker's AI settings (its senses as a guard's, how near it fights, its swing and its shot); its clips and speeds are its creature's (mis_objects.cpp)
	void bindWalker( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object );
	// an AI walker's swing (dark-object://swing/<id>.json, its Weapon link's archetype) and shot (shot/<id>.json, its AIProjectile's), held
	limen::stl::string swingDescription( impl::DarkContext& ctx, int32_t id );
	limen::stl::string shotDescription( impl::DarkContext& ctx, int32_t id );
	// an AI's gun (its AIRangedWeapon's archetype) as a weapon held by it: dark-object://gun/<id>.json; "" none
	limen::stl::string gunDescription( impl::DarkContext& ctx, int32_t id );
	// the engine's damage kind of a stimulus archetype of System Shock 2's (Standard Impact: bullet), 0 none (mis_weapons.cpp)
	uint32_t damageKindOf( const impl::DarkContext& ctx, int32_t stimulus );
	// a projectile archetype as a description (dark-object://<id>.json), JSON text; "" none (mis_weapons.cpp)
	limen::stl::string projectileDescription( impl::DarkContext& ctx, int32_t id );
	// an AI archetype as the game makes one of it (an egg's grub or swarm: an AI with no creature), its model or particles, its body, its health,
	// its walker; "" another (a creature's body is a mission's: its skeleton)
	limen::stl::string aiDescription( impl::DarkContext& ctx, int32_t id );
	// what an AI performs: its watches (AIWatchObj links) and its signal responses (AI_SigRsp), their pseudo-scripts as the engine's scenes
	void bindScenes( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object );
	// what something leaves as it breaks or dies (a Corpse link's archetype) as a description, "" none (dark-object://corpse/<id>.json)
	limen::stl::string corpseDescription( impl::DarkContext& ctx, int32_t id );
	// an archetype that is an item (picked up, a weapon, ammo) as a description to give or drop (dark-object://item/<id>.json), JSON text; "" none (mis_weapons.cpp)
	limen::stl::string itemDescription( impl::DarkContext& ctx, int32_t id );
	// the game's sound schemas as limen::sound's, by name (mis_sound.cpp): a mission's `sound.schemas`, and what an object made from the game carries
	limen::stl::vector<limen::sound::Schema> soundSchemas( impl::DarkContext& ctx );
	void parseCreatures( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	int32_t actorOfCreature( int32_t type ); // the database's actor for a creature type

	// mis_creatures.cpp: a creature's pose and the bones it has in the graph
	pod::Vector4f convertRotation( float w, float x, float y, float z );
	// a whole motion: rate, frame count, and a rotation per frame for each joint it turns
	struct MotionClip {
		float fps = 30.0f;
		int32_t frames = 0;
		limen::stl::vector<std::pair<int32_t, limen::stl::vector<pod::Vector4f>>> rotations;
		// its root's translation a frame (the game's units: a full body motion's first component, its butt joint), -1 none
		int32_t root = -1;
		limen::stl::vector<pod::Vector3f> translation;
		// its frames' flags (motion/mvrflags.h: 0x1000 MF_TRIGGER1, a melee's weapon made physical; 0x2000 MF_TRIGGER2, its arm back at rest)
		limen::stl::vector<std::pair<int32_t, uint32_t>> flags;
		// the first frame with any of `flag`, -1 none
		int32_t frameOf( uint32_t flag ) const { for ( const auto& [ frame, set ] : flags ) if ( set & flag ) return frame; return -1; }
	};
	bool readClip( const limen::stl::string& motion, MotionClip& clip );
	void playCreature( limen::graph::ImportContext& import, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const MotionClip& clip, const limen::stl::string& motion, float phase );
	// how a creature's clip takes the way its motion moves its root: not at all (in place: what its NPC's motor moves), in its pose (a death's fall),
	// or its move over the floor carrying the creature (pod::Animation::motion: a cut scene's walk), its rise and fall in its pose
	enum class Rooted : uint8_t { IN_PLACE, POSED, CARRIED };
	// a creature's clip of a motion, its root as `rooted` says: its name, unkeyed
	limen::stl::string clipCreature( limen::graph::ImportContext& import, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const MotionClip& clip, const limen::stl::string& motion, Rooted rooted, const limen::stl::string& named = "" );
	bool readPose( const limen::stl::string& motion, float fraction, limen::stl::unordered_map<int32_t, pod::Vector4f>& rotations );
	// (its joints named after `prefix`, else its node's name)
	void buildCreature( limen::graph::ImportContext& import, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const limen::stl::unordered_map<int32_t, pod::Vector4f>& pose, const limen::stl::string& prefix = "" );
	// a creature's body standing on its feet, the game's units and axes: from its lowest joint to its type's highest sphere, as wide as its widest
	bool creatureBody( int32_t type, const ext::lgs::Skeleton& skeleton, pod::Vector3f& bottom, pod::Vector3f& top, float& radius );
	void processLinks( limen::graph::ImportContext& import, impl::DarkContext& ctx );
	void processSongs( limen::graph::ImportContext& import, impl::DarkContext& ctx );
	void processSchema( limen::graph::ImportContext& import, impl::DarkContext& ctx );
	limen::stl::unordered_map<int32_t, limen::stl::string> parseNameMap( limen::stl::reader& reader, int32_t* slots = nullptr, int32_t* lowest = nullptr );
	void readInventory( impl::DarkContext& ctx, const impl::DarkDBHeader& header );
	// each object's donors from the MetaProp links, by the priorities read so far
	void bindDonors( impl::DarkContext& ctx );
	void loadGam( impl::DarkContext& ctx, const limen::stl::string& filename );
}

#endif
