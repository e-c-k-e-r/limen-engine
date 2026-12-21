#pragma once

// what the files that read a Dark Engine .mis share: on disk structures, the context a load builds and the stages that fill it
// mis.cpp entry, inventory, properties; mis_world.cpp rooms and cells; mis_objects, mis_materials, mis_sound. Not public

#if UF_USE_LGS
#include <uf/ext/lgs/common.h>
#include <uf/ext/lgs/mis.h>
#include <uf/ext/lgs/bin.h>
#include <uf/ext/lgs/pcx.h>
#include <uf/ext/valve/common.h>
#include <uf/ext/zlib/zlib.h>
#include <uf/utils/mesh/grid.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/reader.h>
#include <uf/utils/io/vfs.h>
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

	// ?
	struct PropertyAnimLight {
		uint32_t mode;
		float millis;
		pod::Vector3f color;
		float brightness;
		float radius;
	};

	struct PropertyFrobInfo {
		uint32_t world_action;
		uint32_t inv_action;
		uint32_t tool_action;
		uint32_t pad;
	};

	struct PropertyJointPos {
		float el[6];
	};

	struct PropertyBitmapWorldspace {
		float x_size;
		float y_size;
		float x_feet_per_tile;
		float y_feet_per_tile;
	};

	enum PropertyRenderTypeEnum : int32_t {
		RENDER_NORMALLY = 0,
		RENDER_NOT_AT_ALL = 1,
		RENDER_UNLIT = 2,
		RENDER_EDITOR_ONLY = 3,
	};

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
		uf::stl::string name;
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
		uf::stl::string name;
		uf::stl::vector<PropertySchSamp> wavs;
		PropertySchPlayParams playParams{};
		PropertySchLoopParams loopParams{};

		uf::stl::string classTag;
		uf::stl::string msg;
		uf::stl::string action;

		// can probably deduce without these
		bool hasPlayParams = false;
		bool hasLoopParams = false;
	};

	// an object's P$Scripts: up to four names, and whether its donors' are taken after them (Dark's "don't inherit" not set)
	struct DarkScripts {
		uf::stl::vector<uf::stl::string> names;
		bool inherit = true;
	};
	// what an object takes what it does not say from: a MetaProp link's target, its priority (LD$MetaProp; its archetype's is 0)
	struct DarkDonor {
		int32_t id = 0;
		int32_t priority = 0;
	};

	struct SongGoto {
		int32_t sectionIndex;
		int32_t probability;
	};

	struct SongEvent {
		uf::stl::string eventString;
		uint32_t flags;
		uf::stl::vector<SongGoto> gotos;
	};

	struct SongSample {
		uf::stl::string name;
	};

	struct SongSection {
		uf::stl::string id;
		int32_t volume;
		int32_t loopCount;
		uf::stl::vector<SongSample> samples;
		uf::stl::vector<SongEvent> events;
	};

	struct Song {
		uf::stl::string id;
		uf::stl::vector<SongEvent> globalEvents;
		uf::stl::vector<SongSection> sections;
	};

	// what a mission saved of a creature (CRET_SYSTEM): type and joint rotations by joint id
	struct DarkCreature {
		int32_t type = 0;
		uf::stl::vector<pod::Vector4f> rotations;
	};

	// the game's motion database (Data/motiondb.bin): which motion a creature of a kind makes for some tags
	// the match is the game's own (framewrk/tagdbdat.cpp MatchPartialSet), the schema's first motion is the answer
	struct MotionDatabase {
		struct Branch { uint32_t type = 0; int32_t min = 0, max = 0, child = -1; };
		struct Node { uf::stl::vector<std::pair<int32_t, float>> data; uf::stl::vector<Branch> branches; };
		bool loaded = false, failed = false;
		uf::stl::vector<uf::stl::string> motions; // by index, lower case
		uf::stl::unordered_map<uf::stl::string, uint32_t> tags; // lower case name to type
		uf::stl::vector<std::pair<bool, float>> tagInfo; // mandatory, weight
		uf::stl::vector<Node> nodes;
		uf::stl::vector<int32_t> roots;
		uf::stl::vector<uf::stl::vector<uint32_t>> schemas; // the motions of each

		bool load( const uf::stl::string& filename = "game://Data/motiondb.bin" );
		// motion for a list of tags ("stand, human") separated by commas
		bool find( int32_t actor, const uf::stl::string& tags, uf::stl::string& motion );
	};

	struct DarkRoomPortal {
		int32_t portalId;
		int32_t index;
		impl::WRPlane portalPlane;
		uf::stl::vector<impl::WRPlane> edgePlanes;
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

		uf::stl::vector<DarkRoomPortal> portals;
		uf::stl::vector<uf::stl::vector<float>> portalDists;
		uf::stl::vector<uf::stl::vector<int32_t>> watchList;

		// half size by the axis of each plane's normal, rooms have their planes in any order
		pod::Vector3f getSize() const {
			pod::Vector3f size = {};
			for ( int i = 0; i < 6; ++i ) {
				const auto& n = planes[i].normal;
				int axis = std::abs(n.x) >= std::abs(n.y) && std::abs(n.x) >= std::abs(n.z) ? 0 : ( std::abs(n.y) >= std::abs(n.z) ? 1 : 2 );
				size[axis] = std::max( size[axis], -(uf::vector::dot(n, center) + planes[i].d) );
			}
			return size;
		}

		bool contains( const pod::Vector3f& pt ) const {
			for (int i = 0; i < 6; ++i) {
				if ( uf::vector::dot(planes[i].normal, pt) + planes[i].d > 0.001f ) {
					return false;
				}
			}
			return true;
		}
	};


	struct DarkContext {
		uf::stl::vector<uint8_t> buffer;

		uf::stl::unordered_map<uf::stl::string, impl::DarkDBInvItem> inventory;
		uf::stl::vector<uf::stl::string> families;

		uf::stl::unordered_map<int32_t, uf::stl::string> archetypes; // (SymName: an archetype's, a metaproperty's, an object's own)
		// each object's donors, in the order a property is looked for in them: its metaproperties by descending priority, its archetype last
		uf::stl::unordered_map<int32_t, uf::stl::vector<DarkDonor>> donorMap;
		uf::stl::unordered_map<uint32_t, int32_t> metaPropPriority; // (LD$MetaProp, by link id)
		uf::stl::unordered_map<int32_t, uf::stl::string> modelNames;
		uf::stl::unordered_map<int32_t, uf::stl::string> customNames;
		
		uf::stl::vector<bool> objects;
		struct {
			uf::stl::unordered_map<int32_t, PropertyPosition> position;
			uf::stl::unordered_map<int32_t, PropertyLight> light;
			uf::stl::unordered_map<int32_t, PropertyLightColor> lightColor;
			uf::stl::unordered_map<int32_t, PropertyCretPose> cretPose;
			uf::stl::unordered_map<int32_t, uf::stl::string> motActorTags;
			uf::stl::unordered_map<int32_t, pod::Vector3f> scale; // the model's, along the object's x, y, z
			uf::stl::unordered_map<int32_t, PropertyDoor> rotDoor;
			uf::stl::unordered_map<int32_t, PropertyDoor> transDoor;
			uf::stl::unordered_map<int32_t, PropertyFrobInfo> frobInfo;
			uf::stl::unordered_map<int32_t, PropertyPhysType> physType;
			uf::stl::unordered_map<int32_t, PropertyPhysAttr> physAttr;
			uf::stl::unordered_map<int32_t, PropertyPhysDims> physDims;
			uf::stl::unordered_map<int32_t, PropertyPhysState> physState;
			uf::stl::unordered_map<int32_t, PropertyAmbient> ambient;
			uf::stl::unordered_map<int32_t, PropertySchPlayParams> schPlayParams;
			uf::stl::unordered_map<int32_t, PropertySchLoopParams> schLoopParams;
			uf::stl::unordered_map<int32_t, uf::stl::vector<PropertySchSamp>> schSamps;
			uf::stl::unordered_map<int32_t, uf::stl::string> objSoundName;
			uf::stl::unordered_map<int32_t, uf::stl::string> classTag;
			uf::stl::unordered_map<int32_t, uf::stl::string> schMsg;
			uf::stl::unordered_map<int32_t, uf::stl::string> schAction;

			uf::stl::unordered_map<int32_t, int32_t> tripFlags;
			uf::stl::unordered_map<int32_t, int32_t> locked; // (P$Locked: a door or a button that will not open)
			uf::stl::unordered_map<int32_t, float> delayTime; // (P$DelayTime: a TrapDelay's, seconds)
			uf::stl::unordered_map<int32_t, uf::stl::string> qbName; // (P$QBName: a quest bit's name)
			uf::stl::unordered_map<int32_t, int32_t> qbVal; // (P$QBVal: what a quest bit is set to)
			uf::stl::unordered_map<int32_t, int32_t> roomGrav; // (P$RoomGrav: a gravity room's share of gravity, in hundredths)
			uf::stl::unordered_map<int32_t, PropertyMovingTerrain> movingTerrain; // (P$MovingTer: an elevator's)
			
			uf::stl::unordered_map<int32_t, DarkScripts> script;
			uf::stl::unordered_map<int32_t, uf::stl::string> useMsg; // (P$UseMsg: what a TrapMessage says, `name: "text"`)
			uf::stl::unordered_map<int32_t, uf::stl::string> ai; // (P$AI: a creature's behaviour set; what has one is an AI)

			uf::stl::unordered_map<int32_t, int32_t> hasRefs;
			uf::stl::unordered_map<int32_t, float> renderAlpha;
			uf::stl::unordered_map<int32_t, float> selfIllum;
			uf::stl::unordered_map<int32_t, int32_t> objShad;
			uf::stl::unordered_map<int32_t, int32_t> renderType;
			uf::stl::unordered_map<int32_t, int32_t> invisible;

			uf::stl::unordered_map<int32_t, PropertyJointPos> jointPos;
			uf::stl::unordered_map<int32_t, PropertyBitmapWorldspace> bitmapWorldspace;
			uf::stl::unordered_map<int32_t, int32_t> bitmapAnimation;
		} properties;

		uf::stl::unordered_map<uf::stl::string, uf::stl::string> fileDatabase;
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> useMessages; // (its game's: what a UseMsg names)

		uf::stl::unordered_map<int32_t, DarkSchema> schemas;
		uf::stl::vector<DarkLinkData> links;
		uf::stl::unordered_map<uint32_t, PropertyTerrainPath> terrainPaths; // by link id
		uf::stl::unordered_map<uf::stl::string, ext::lgs::Skeleton> skeletons;
		uf::stl::unordered_map<int32_t, DarkCreature> creatures; // by object
		impl::MotionDatabase motions;
		uf::stl::unordered_map<uint16_t, uf::stl::string> linkFlavorNames;

		uf::stl::unordered_map<int16_t, size_t> roomNodes;
		uf::stl::vector<int32_t> roomEAX;
		uf::stl::vector<DarkRoom> rooms;
		// by node: what its object's properties and links say (its description is made of it)
		uf::stl::unordered_map<size_t, ext::lgs::DarkObject> nodeObjects;

		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<uint8_t>> palettes;
		uf::stl::vector<int32_t> textureToMaterialId;

		const uf::stl::vector<DarkDonor>& donors( int32_t objId ) const {
			static const uf::stl::vector<DarkDonor> none;
			auto it = donorMap.find( objId );
			return it != donorMap.end() ? it->second : none;
		}
		// its archetype: the donor that is not a metaproperty (0: none)
		int32_t archetypeOf( int32_t objId ) const;
		// its archetype's name, the first along its archetypes that has one ("": none)
		uf::stl::string archetypeName( int32_t objId ) const;
		// its scripts: its own, then each donor's in turn (depth first), up to one that says its donors' are not taken; each once (any case)
		uf::stl::vector<uf::stl::string> scriptsOf( int32_t objId ) const;

		// its own value, else the first of its donors' (each with its own donors, depth first); none is merged
		template<typename T>
		bool findInheritedProperty(int32_t objId, const uf::stl::unordered_map<int32_t, T>& propMap, T& outValue, int depth = 0) const {
			auto it = propMap.find(objId);
			if ( it != propMap.end() ) {
				outValue = it->second;
				return true;
			}
			if ( depth >= 64 ) return false; // (a loop)
			for ( const auto& donor : donors( objId ) ) if ( findInheritedProperty( donor.id, propMap, outValue, depth + 1 ) ) return true;
			return false;
		}
	};

	// the stages (mis_*.cpp)
	void parseRelations( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parsePartitionedLinks( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	bool parseRoom(uf::stl::reader& reader, DarkRoom& outRoom);
	void parseRoomEAX( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseRooms( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void processRooms( uf::graph::ImportContext& graph, impl::DarkContext& ctx );
	void parseEnvSoundTree(
		uf::stl::reader& reader,
		const uf::stl::unordered_map<int32_t, uf::stl::string>& tagMap,
		const uf::stl::unordered_map<int32_t, uf::stl::string>& valueMap,
		uf::stl::string currentTags,
		impl::DarkContext& ctx
	);
	void parseSchSamp( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseObjVec( uf::graph::ImportContext& graph, impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseTextures( uf::graph::ImportContext& graph, impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void parseSchemas( impl::DarkContext& ctx );
	bool parseSong( const uf::stl::vector<uint8_t>& buffer, impl::Song& outSong );
	void loadMaterials( uf::graph::ImportContext& graph, impl::DarkContext& ctx );
	typedef uf::stl::unordered_map<uf::stl::string, uf::stl::string> FileDatabase;
	typedef uf::stl::unordered_map<uf::stl::string, uf::stl::vector<uint8_t>> Palettes;
	// a material's texture by its name (`family/texture`, `texture`, a model's `name@how`), where the game's files have it: false, not found
	bool readTexture( const FileDatabase& fileDatabase, const uf::stl::vector<uf::stl::string>& families, Palettes& palettes, const uf::stl::string& name, uf::Image& image, uf::stl::string* path = NULL ); // (path: where it was found, read or not)
	// a game's strings file (`name:"text"`, `//` comments): by name, lower case
	uf::stl::unordered_map<uf::stl::string, uf::stl::string> parseStrings( const uf::stl::string& text );
	// what a UseMsg says (`name`, `name: "text"`): the game's text for its name, else its own text ("": none)
	uf::stl::string useMessage( const uf::stl::unordered_map<uf::stl::string, uf::stl::string>& messages, const uf::stl::string& said );
	// the game's archives a mission's parts are in (FAM, MESH, BITMAP, OBJ, MOTIONS; the sounds' stay mounted) and the names in them: mounted with the first mission, kept while a model of one is (uf::graph::Model::source)
	struct DarkGame {
		uf::vfs::Mount fam, msh, bmp, obj, mot;
		FileDatabase fileDatabase;
		Palettes palettes;
		uf::stl::unordered_map<uf::stl::string, uf::stl::string> useMessages; // (its strings' usemsg.str)
		std::mutex mutex; // (what reads a texture alone uses the palettes too)
	};
	std::shared_ptr<DarkGame> darkGame();
	void processMaterials( uf::graph::ImportContext& graph, impl::DarkContext& ctx );
	void parseWorld( uf::graph::ImportContext& graph, impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	void loadObjects( uf::graph::ImportContext& graph, impl::DarkContext& ctx );
	void parseCreatures( impl::DarkContext& ctx, const impl::DarkDBInvItem& item );
	int32_t actorOfCreature( int32_t type ); // the database's actor for a creature type

	// mis_creatures.cpp: a creature's pose and the bones it has in the graph
	pod::Vector4f convertRotation( float w, float x, float y, float z );
	// a whole motion: rate, frame count, and a rotation per frame for each joint it turns
	struct MotionClip {
		float fps = 30.0f;
		int32_t frames = 0;
		uf::stl::vector<std::pair<int32_t, uf::stl::vector<pod::Vector4f>>> rotations;
	};
	bool readClip( const uf::stl::string& motion, MotionClip& clip );
	void playCreature( uf::graph::ImportContext& graph, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const MotionClip& clip, const uf::stl::string& motion, float phase );
	bool readPose( const uf::stl::string& motion, float fraction, uf::stl::unordered_map<int32_t, pod::Vector4f>& rotations );
	void buildCreature( uf::graph::ImportContext& graph, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const uf::stl::unordered_map<int32_t, pod::Vector4f>& pose );
	void processLinks( uf::graph::ImportContext& graph, impl::DarkContext& ctx );
	void processSongs( uf::graph::ImportContext& graph, impl::DarkContext& ctx );
	void processSchema( uf::graph::ImportContext& graph, impl::DarkContext& ctx );
	uf::stl::unordered_map<int32_t, uf::stl::string> parseNameMap( uf::stl::reader& reader );
	void readInventory( impl::DarkContext& ctx, const impl::DarkDBHeader& header );
	// each object's donors, from the MetaProp links (found by name) and their priorities read so far
	void bindDonors( impl::DarkContext& ctx );
	void loadGam( impl::DarkContext& ctx, const uf::stl::string& filename );
}

#endif
