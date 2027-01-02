#if LIMEN_USE_VALVE
#include <limen/engine/portal/behavior.h>
#include <limen/ext/valve/import.h>
#include <limen/engine/graph/importer.h>
#include <limen/ext/valve/bsp.h>
#include <limen/utils/init/init.h>
#include <limen/engine/settings/settings.h>
#include <limen/ext/valve/mdl.h>
#include <limen/ext/valve/vtf.h>
#include <limen/ext/valve/sky.h>
#include <limen/ext/valve/falloff.h>
#include <limen/ext/valve/texlight.h>
#include <limen/ext/valve/vpk.h>
#include <limen/ext/valve/addon.h>
#include <limen/ext/valve/common.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/ext/valve/portal.h>
#include <limen/ext/zlib/zlib.h>

#include <limen/utils/mesh/grid.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/ext/valve/envmap.h>
#include <limen/ext/valve/npcs.h>
#include <limen/ext/valve/nav.h>
#include <limen/engine/nav/nav.h>
#include <limen/engine/region/region.h>
#include <limen/utils/math/shapes.h>
#include <limen/utils/string/base64.h>
#include <limen/ext/valve/water.h>
#include <limen/ext/valve/classes.h>
#include <limen/ext/valve/items.h>
#include <limen/engine/ext.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/engine/light/behavior.h>
#include <optional>

namespace {
	// engine.ext.valve settings for the map importer: the water shader
	struct ValveSettings {
		limen::stl::string water = "/graph/water/frag.spv";
		static const limen::property::Table& properties() {
			using Self = ValveSettings;
			static const auto table = limen::property::table<Self>( "valve", {
				LIMEN_PROPERTY( water, "water.shader", "water fragment shader" ),
			} );
			return table;
		}
	} valveSettings;
	static limen::init::Registration valveBlock( []{ limen::settings::add( "engine.ext.valve", ::valveSettings ); }, []{ limen::settings::remove( &::valveSettings ); } );
}

namespace ext {
	namespace valve {
		void parentEntities( limen::graph::ImportContext& import, const limen::stl::unordered_map<int32_t, limen::stl::string>& parentnames, const limen::stl::unordered_map<limen::stl::string, size_t>& targets,
			const limen::stl::unordered_map<int32_t, pod::Transform<>>& placed ) {
			auto& model = limen::graph::ownModel( import );
			limen::stl::unordered_map<int32_t, int32_t> above;
			for ( auto nodeID : model.root.children ) {
				const auto named = parentnames.find( nodeID );
				if ( named == parentnames.end() ) continue;
				const auto target = targets.find( named->second );
				if ( target != targets.end() && target->second < model.nodes.size() ) above[nodeID] = (int32_t) target->second;
			}
			for ( auto nodeID : model.root.children ) {
				size_t steps = 0;
				for ( auto found = above.find( nodeID ); found != above.end() && steps <= above.size(); found = above.find( found->second ), ++steps ) {
					if ( found->second != nodeID ) continue;
					LIMEN_MSG_WARNING( "{}: {} is under itself by its parentname ({}): left under the map", model.uri, limen::graph::nameOf( import, nodeID ), parentnames.at( nodeID ) );
					above.erase( nodeID );
					break;
				}
			}
			// (each about where its parent is in the map, not where that is under its own parent: read before any is moved under one)
			limen::stl::unordered_map<int32_t, pod::Transform<>> world;
			for ( auto nodeID : model.root.children ) world[nodeID] = limen::graph::localOf( import, nodeID );
			limen::stl::vector<int32_t> under;
			for ( auto nodeID : model.root.children ) {
				const auto found = above.find( nodeID );
				if ( found == above.end() ) { under.emplace_back( nodeID ); continue; }
				const int32_t parentID = found->second;
				model.nodes[parentID].children.emplace_back( nodeID );
				const auto at = placed.find( parentID );
				const auto relative = limen::transform::relative( at != placed.end() ? at->second : world.count( parentID ) ? world[parentID] : limen::graph::localOf( import, parentID ), world[nodeID] );
				limen::graph::builderOf( import, nodeID ).position( relative.position ).orientation( relative.orientation ).scale( relative.scale );
			}
			model.root.children = under;
		}
	}
}

namespace impl {
	struct RGBE {
		uint8_t r, g, b;
		int8_t e;
	};

	constexpr int VBSP_HEADER_LUMPS = 64;
	struct BspLump {
		enum Type {
			LUMP_ENTITIES = 0,
			LUMP_PLANES = 1,
			LUMP_TEXDATA = 2,
			LUMP_VERTICES = 3,
			LUMP_VISIBILITY = 4,
			LUMP_NODES = 5,
			LUMP_TEXINFO = 6,
			LUMP_FACES = 7,
			LUMP_LIGHTING = 8,
			LUMP_OCCLUSION = 9,
			LUMP_LEAFS = 10,
			LUMP_FACEIDS = 11,
			LUMP_EDGES = 12,
			LUMP_SURFEDGES = 13,
			LUMP_MODELS = 14,
			LUMP_WORLDLIGHTS = 15,
			LUMP_LEAFFACES = 16,
			LUMP_LEAFBRUSHES = 17,
			LUMP_BRUSHES = 18,
			LUMP_BRUSHSIDES = 19,
			LUMP_AREAS = 20,
			LUMP_AREAPORTALS = 21,
			LUMP_UNUSED0 = 22, // LUMP_PORTALS | LUMP_PROPCOLLISION
			LUMP_UNUSED1 = 23, // LUMP_CLUSTERS | LUMP_PROPHULLS
			LUMP_UNUSED2 = 24, // LUMP_PORTALVERTS | LUMP_FAKEENTITIES | LUMP_PROPHULLVERTS
			LUMP_UNUSED3 = 25, // LUMP_CLUSTERPORTALS | LUMP_PROPTRIS
			LUMP_DISPINFO = 26,
			LUMP_ORIGINALFACES = 27,
			LUMP_PHYSDISP = 28,
			LUMP_PHYSCOLLIDE = 29,
			LUMP_VERTNORMALS = 30,
			LUMP_VERTNORMALINDICES = 31,
			LUMP_DISP_LIGHTMAP_ALPHAS = 32,
			LUMP_DISP_VERTS = 33,
			LUMP_DISP_LIGHTMAP_SAMPLE_POSITIONS = 34,
			LUMP_GAME_LUMP = 35,
			LUMP_LEAFWATERDATA = 36,
			LUMP_PRIMITIVES = 37,
			LUMP_PRIMVERTS = 38,
			LUMP_PRIMINDICES = 39,
			LUMP_PAKFILE = 40,
			LUMP_CLIPPORTALVERTS = 41,
			LUMP_CUBEMAPS = 42,
			LUMP_TEXDATA_STRING_DATA = 43,
			LUMP_TEXDATA_STRING_TABLE = 44,
			LUMP_OVERLAYS = 45,
			LUMP_LEAFMINDISTTOWATER = 46,
			LUMP_FACE_MACRO_TEXTURE_INFO = 47,
			LUMP_DISP_TRIS = 48,
			LUMP_PHYSCOLLIDESURFACE = 49, // LUMP_PROP_BLOB
			LUMP_WATEROVERLAYS = 50,
			LUMP_LEAF_AMBIENT_INDEX_HDR = 51, // LUMP_LIGHTMAPPAGES
			LUMP_LEAF_AMBIENT_INDEX = 52, // LUMP_LIGHTMAPPAGEINFOS
			LUMP_LIGHTING_HDR = 53,
			LUMP_WORLDLIGHTS_HDR = 54,
			LUMP_LEAF_AMBIENT_LIGHTING_HDR = 55,
			LUMP_LEAF_AMBIENT_LIGHTING = 56,
			LUMP_XZIPPAKFILE = 57,
			LUMP_FACES_HDR = 58,
			LUMP_MAP_FLAGS = 59,
			LUMP_OVERLAY_FADES = 60,
			LUMP_OVERLAY_SYSTEM_LEVELS = 61,
			LUMP_PHYSLEVEL = 62,
			LUMP_DISP_MULTIBLEND = 63,
		};

		int32_t offset;
		int32_t length;
		int32_t version;
		int32_t uncompressedSize;
	};

	struct BspHeader {
		int32_t magic; // 'VBSP'
		int32_t version; // 19 or 20
		BspLump lumps[VBSP_HEADER_LUMPS];
		int32_t mapRevision;
	};


	typedef pod::Vector3f BspVertex;
	typedef pod::Vector2s BspEdge;

	struct BspFace {
		uint16_t planenum;
		uint8_t side;
		uint8_t onNode;
		int32_t firstedge;
		int16_t numedges;
		int16_t texinfo;
		int16_t dispinfo;
		int16_t surfaceFogVolumeID;
		pod::Vector4ub styles;
		int32_t lightofs;
		float area;
		pod::Vector2i lightmapTextureMins;
		pod::Vector2i lightmapTextureSize;
		int32_t origFace;
		uint16_t numPrims;
		uint16_t firstPrimID;
		uint16_t smoothingGroups;
	};

	#pragma pack(push, 1)

	struct BspPlane {
		pod::Vector3f normal;
		float dist;
		int32_t type;
	};

	struct BspNode {
		int32_t planenum;
		int32_t children[2];
		int16_t mins[3], maxs[3];
		uint16_t firstface, numfaces;
		int16_t area;
		int16_t padding;
	};

	// LUMP_LEAFWATERDATA: a leaf's water surface and depth in map units
	struct BspLeafWaterData {
		float surfaceZ, minZ;
		int16_t surfaceTexInfoID, padding;
	};

	struct BspLeaf {
		int32_t contents;
		int16_t cluster;
		int16_t area_flags;
		int16_t mins[3], maxs[3];
		uint16_t firstleafface, numleaffaces;
		uint16_t firstleafbrush, numleafbrushes;
		int16_t leafWaterDataID;
	};

	// a leaf's ambient light: a cube of ColorRGBExp32 colours +x -x +y -y +z -z in source axes, light is byte * 2^exponent
	struct BspAmbientCube {
		uint8_t colors[6][4];
	};
	struct BspAmbientSample {
		impl::BspAmbientCube cube;
		uint8_t x, y, z, padding;
	};
	struct BspAmbientIndex {
		uint16_t count, first;
	};

	struct BspDispSubNeighbor {
		uint16_t neighbor;
		uint8_t neighborOrientation;
		uint8_t span;
		uint8_t neighborSpan;
		uint8_t padding;
	};

	struct BspDispNeighbor {
		BspDispSubNeighbor subNeighbors[2];
	};

	struct BspDispCornerNeighbors {
		uint16_t neighbors[4];
		uint8_t numNeighbors;
		uint8_t padding;
	};

	struct BspDispInfo {
		pod::Vector3f startPosition;
		int32_t dispVertStart;
		int32_t dispTriStart;
		int32_t power;
		int32_t minTess;
		float smoothingAngle;
		int32_t contents;
		uint16_t mapFace;
		uint16_t padding;
		int32_t lightmapAlphaStart;
		int32_t lightmapSamplePositionStart;

		BspDispNeighbor edgeNeighbors[4];
		BspDispCornerNeighbors cornerNeighbors[4];
		uint32_t allowedVerts[10];
	};

	#pragma pack(pop)

	struct BspDispVert {
		pod::Vector3f vec;
		float dist;
		float alpha;
	};

	struct BspCubemap {
		pod::Vector3i origin;
		int32_t size;
	};

	// an info_overlay as vbsp compiles it: its faces, its texture range across its corners, its corners in its basis, origin and normal
	// the basis' U axis is stored in the corners' z, V = N x U
	struct BspOverlay {
		int32_t id;
		int16_t texinfo;
		uint16_t faceCountAndRenderOrder; // 14 bits of faces, 2 of render order
		int32_t faces[64];
		float u[2], v[2];
		pod::Vector3f uvPoints[4];
		pod::Vector3f origin;
		pod::Vector3f basisNormal;
	};
	static_assert( sizeof( BspOverlay ) == 352, "doverlay_t is 352 bytes" );

	struct BspTexInfo {
		pod::Vector4f textureVecs[2];
		pod::Vector4f lightmapVecs[2];
		int32_t flags;
		int32_t texData;
	};

	struct BspTexData {
		pod::Vector3f reflectivity;
		int32_t nameStringTableID;
		int32_t width, height;
		int32_t view_width, view_height;
	};

	// dworldlight_t: a light VRAD lit the map by, its texture lights' patches (emit_surface) among them
	struct BspWorldLight {
		static constexpr int32_t EMIT_SURFACE = 0;
		pod::Vector3f origin, intensity, normal;
		int32_t cluster, type, style;
		float stopdot, stopdot2, exponent, radius;
		float constantAttenuation, linearAttenuation, quadraticAttenuation;
		int32_t flags, texinfo, owner;
	};
	static_assert( sizeof(BspWorldLight) == 88, "dworldlight_t is 88 bytes" );

	struct BspBrush {
		int32_t firstside, numsides;
		int32_t contents;
	};
	// a brush's side: its plane, its texture (none: -1); a bevel's (the low byte) is an axial plane added for collision, on no face of it
	struct BspBrushSide {
		uint16_t planenum;
		int16_t texinfo;
		int16_t dispinfo;
		int16_t bevel;
	};
	struct BspModel {
		pod::Vector3f mins, maxs;
		pod::Vector3f origin;
		int32_t headnode;
		int32_t firstface, numfaces;
	};

	struct BspGameLump {
		int32_t id;
		uint16_t flags;
		uint16_t version;
		int32_t fileofs;
		int32_t filelen;
	};

	struct BspContext {
		limen::stl::vector<impl::BspVertex> vertices;
		limen::stl::vector<impl::BspEdge> edges;
		limen::stl::vector<int32_t> surfedges;
		limen::stl::vector<impl::BspFace> faces;
		// brush, brushside
		limen::stl::vector<impl::BspPlane> planes;
		limen::stl::vector<impl::BspNode> nodes;
		limen::stl::vector<impl::BspLeaf> leafs;
		limen::stl::vector<impl::BspLeafWaterData> leafWaterData;
		limen::stl::vector<uint16_t> leaffaces;
		limen::stl::vector<uint16_t> leafbrushes;
		limen::stl::vector<impl::BspBrush> brushes;
		limen::stl::vector<impl::BspBrushSide> brushsides;
		limen::stl::vector<impl::BspTexInfo> texinfos;
		limen::stl::vector<impl::BspTexData> texdatas;
		limen::stl::vector<int32_t> stringTable;
		limen::stl::string stringData;
		limen::stl::vector<impl::BspModel> models;
		limen::stl::vector<uint8_t> visibility;
		limen::stl::vector<int8_t> entities;
		limen::stl::vector<impl::BspGameLump> gameLumps;
		limen::stl::vector<impl::BspDispInfo> dispinfos;
		limen::stl::vector<impl::BspDispVert> dispverts;
		// disptris
		limen::stl::vector<uint8_t> pakfile;
		limen::stl::vector<impl::BspCubemap> cubemaps;
		limen::stl::vector<impl::BspOverlay> overlays;
		limen::stl::vector<uint8_t> lighting;
		// ambient lighting, see BspAmbientCube
		limen::stl::vector<impl::BspAmbientIndex> ambientIndex;
		limen::stl::vector<impl::BspAmbientSample> ambientSamples;
		limen::stl::vector<impl::BspAmbientCube> leafCubes; // version 19: the one of each leaf
		// occlusion
		// physics: PHYSCOLLIDE, each brush model's IVP solids (its bytes, in physCollide), by model
		limen::stl::vector<uint8_t> physCollide;
		limen::stl::unordered_map<int32_t, limen::stl::vector<std::pair<const uint8_t*, size_t>>> solids;
		// the lights VRAD lit it by (the low range's: its lightmaps are read from LIGHTING)
		limen::stl::vector<impl::BspWorldLight> worldLights;
		// its texture lights: each texinfo's material where it is a copy of its texdata's (-1: that one), and each material's light
		limen::stl::vector<ext::valve::LightRectangle> lightRectangles; // its texture lights, see readTextureLights
		// other

		// the map's infodecals: position in source units and material
		struct Decal { pod::Vector3f origin; uint32_t material = 0; };
		limen::stl::vector<Decal> decals;

		int32_t skyArea = -1;
		pod::Vector3f skyMins = {}, skyMaxs = {};
		struct { bool enabled = false; pod::Vector3f color = {}; float start = 0, end = 0; } skyFog; // sky_camera fog for the skybox node: colour 0-1, metres
		limen::stl::unordered_map<limen::stl::string, ext::valve::ModelBody> modelBodies; // prop model bodies, by mesh

		limen::stl::unordered_set<int32_t> skyboxFaces;
		limen::stl::vector<int32_t> modelToMesh;
		// brush models an env_texturetoggle names: their faces' materials copies of their own, `<material>|toggle:<name>`, so their frames are its
		limen::stl::unordered_map<int32_t, limen::stl::string> toggled;
		limen::stl::unordered_map<int32_t, limen::stl::string> toggledOverlays; // overlay id -> the name its info_overlay_accessor gives it, a toggle's target
		limen::stl::unordered_map<size_t, uint32_t> overlayMaterials; // a toggled overlay's (by its place in the lump) material: its toggle's copy
		int32_t compiling = -1; // the brush model readModels is on
		limen::stl::vector<int32_t> texdataToMaterial;
		limen::stl::vector<int32_t> cubemapIDs; // by cubemap of the lump, -1 for one whose image is not there

		// each node's lump entity, empty for importer-created nodes; the world's water volumes
		limen::stl::vector<ext::valve::Entity> nodeEntities;
		impl::Water water;
		ext::valve::Entity& entityOf( size_t node ) {
			if ( nodeEntities.size() <= node ) nodeEntities.resize( node + 1 );
			return nodeEntities[node];
		}
		impl::Vmts vmts;
		const ext::valve::Vmt* vmtOf( const limen::stl::string& material ) { return vmts.of( material ); }
	};

	struct BSP_IO {
		limen::stl::string output;
		limen::stl::string target;
		limen::stl::string input;
		limen::stl::string parameter;
		float delay;
		int timesToFire;
	};

	// a value's fields between its separators, an empty one kept (a parameter left out: "relay,Trigger,,66.5,-1"'s delay is its fourth)
	limen::stl::vector<limen::stl::string> fieldsOf( const limen::stl::string& value, char delimiter ) {
		limen::stl::vector<limen::stl::string> fields;
		size_t from = 0;
		for ( size_t at = value.find( delimiter ); at != limen::stl::string::npos; at = value.find( delimiter, from ) ) { fields.emplace_back( value.substr( from, at - from ) ); from = at + 1; }
		fields.emplace_back( value.substr( from ) );
		return fields;
	}
	impl::BSP_IO parseIO( const limen::stl::string& output, const limen::stl::string& value ) {
		char delimiter = value.find('\x1B') != limen::stl::string::npos ? '\x1B' : ','; // either ESC or a comma
		auto tokens = impl::fieldsOf( value, delimiter );

		impl::BSP_IO io;
		io.output = output;
		io.target = tokens.size() > 0 ? tokens[0] : "";
		io.input = tokens.size() > 1 ? tokens[1] : "";
		io.parameter = tokens.size() > 2 ? tokens[2] : "";
		// a non-numeric field keeps its default so a malformed map still imports
		char* end = nullptr;
		io.delay = 0.0f;
		if ( tokens.size() > 3 ) { const float delay = std::strtof( tokens[3].c_str(), &end ); if ( end != tokens[3].c_str() ) io.delay = delay; }
		io.timesToFire = -1;
		if ( tokens.size() > 4 ) { const long times = std::strtol( tokens[4].c_str(), &end, 10 ); if ( end != tokens[4].c_str() ) io.timesToFire = (int) times; }

		return io;
	}
	// whether an entity key is an output: an ESC split value in newer maps, an `On...` name, or else five comma fields ending in two numbers
	// target, input, parameter, delay, times: catches OutValue, Position, PlayerOn...
	bool isOutput( const limen::stl::string& key, const limen::stl::string& value ) {
		if ( value.find('\x1B') != limen::stl::string::npos ) return true;
		if ( key.starts_with("On") ) return true;
		const auto tokens = impl::fieldsOf( value, ',' );
		if ( tokens.size() != 5 ) return false;
		const auto number = []( const limen::stl::string& s, bool integer ) {
			if ( s.empty() ) return false;
			char* end = nullptr;
			if ( integer ) std::strtol( s.c_str(), &end, 10 ); else std::strtof( s.c_str(), &end );
			return end == s.c_str() + s.size();
		};
		return number( tokens[3], false ) && number( tokens[4], true );
	}

	int32_t findLeaf( const impl::BspContext& context, const pod::Vector3f& pos ) {
		if ( context.nodes.empty() || context.planes.empty() || context.leafs.empty() ) return 0;

		int32_t node = 0;
		while ( node >= 0 ) {
			const auto& n = context.nodes[node];
			const auto& p = context.planes[n.planenum];

			float d = limen::vector::dot(pos, p.normal) - p.dist;

			node = n.children[d < 0 ? 1 : 0];
		}
		return -node - 1;
	}

	// what a brush model is made of: its brushes' contents (CONTENTS_SOLID 1, PLAYERCLIP 0x10000, MONSTERCLIP 0x20000...), all of them; 0 none read
	int32_t modelContents( const impl::BspContext& context, int32_t modelID ) {
		if ( modelID < 0 || modelID >= (int32_t) context.models.size() || context.nodes.empty() ) return 0;
		int32_t contents = 0;
		limen::stl::vector<int32_t> stack = { context.models[modelID].headnode };
		while ( !stack.empty() && stack.size() < 65536 ) {
			const int32_t node = stack.back(); stack.pop_back();
			if ( node < 0 ) {
				const int32_t leaf = -node - 1;
				if ( leaf < 0 || leaf >= (int32_t) context.leafs.size() ) continue;
				const auto& l = context.leafs[leaf];
				for ( uint32_t i = 0; i < l.numleafbrushes; ++i ) {
					const uint32_t at = l.firstleafbrush + i;
					if ( at >= context.leafbrushes.size() || context.leafbrushes[at] >= context.brushes.size() ) continue;
					contents |= context.brushes[context.leafbrushes[at]].contents;
				}
				continue;
			}
			if ( node >= (int32_t) context.nodes.size() ) continue;
			stack.emplace_back( context.nodes[node].children[0] );
			stack.emplace_back( context.nodes[node].children[1] );
		}
		return contents;
	}

	bool isClusterVisible( const impl::BspContext& context, int32_t visCluster, int32_t testCluster ) {
		if ( context.visibility.size() < 8 || visCluster < 0 || testCluster < 0 ) return true;

		// PVS Header: [num_clusters] [byteofs_pvs[num_clusters]] [byteofs_phs[num_clusters]]
		int32_t numClusters = *(int32_t*)(context.visibility.data());
		if ( visCluster >= numClusters || testCluster >= numClusters ) return false;

		// offset to this cluster's PVS data
		int32_t byteOffset = *(int32_t*)(context.visibility.data() + 4 + visCluster * 8);
		const uint8_t* pvs = context.visibility.data() + byteOffset;

		// decompress RLE
		int32_t clusterCounter = 0;
		while ( clusterCounter <= testCluster ) {
			if ( *pvs == 0 ) {
				clusterCounter += 8 * pvs[1];
				pvs += 2;
			} else {
				if ( clusterCounter + 8 > testCluster ) {
					return (*pvs & (1 << (testCluster - clusterCounter))) != 0;
				}
				clusterCounter += 8;
				pvs++;
			}
		}
		return false;
	}

	// faces merge into a draw by material, lightmap and env_cubemap
	uint64_t mergeKey( uint32_t materialID, bool lit, int32_t cubemapID ) {
		return ( (uint64_t) (uint32_t) ( cubemapID + 1 ) << 33 ) | ( (uint64_t) materialID << 1 ) | ( lit ? 1u : 0u );
	}

	int32_t findClosestCubemap( const impl::BspContext& context, const pod::Vector3f& position ) {
		int32_t bestID = -1;
		float minDistance = std::numeric_limits<float>::max();

		for ( size_t i = 0; i < context.cubemaps.size() && i < context.cubemapIDs.size(); ++i ) {
			if ( context.cubemapIDs[i] < 0 ) continue;
			pod::Vector3f cubePos = impl::convertPos(pod::Vector3f{
				context.cubemaps[i].origin.x,
				context.cubemaps[i].origin.y,
				context.cubemaps[i].origin.z
			});

			float distSq = limen::vector::distanceSquared( position, cubePos );
			if ( distSq < minDistance ) {
				minDistance = distSq;
				bestID = context.cubemapIDs[i];
			}
		}
		return bestID;
	};

	pod::Atlas::hash_t faceHash( size_t i ) {
		return FMT_FORMAT("face_{}", i);
	}

	void buildDisplacement( const impl::BspContext& context, impl::Meshlet& meshlet, size_t faceID ) {
		const auto& face = context.faces[faceID];
		const auto& info = context.dispinfos[face.dispinfo];
		const auto& texInfo = context.texinfos[face.texinfo];
		int side = (1 << info.power) + 1; // 2^power + 1

		struct CornerData {
			pod::Vector3f pos;
			pod::Vector2f uv;
			pod::Vector2f st;
		};
		limen::stl::vector<CornerData> corners(4);

		float texWidth = 512.0f, texHeight = 512.0f;
		if ( texInfo.texData >= 0 && texInfo.texData < context.texdatas.size() ) {
			texWidth = (float)(context.texdatas[texInfo.texData].width);
			texHeight = (float)(context.texdatas[texInfo.texData].height);
		}

		for ( int i = 0; i < 4; ++i ) {
			int32_t se = context.surfedges[face.firstedge + i];
			uint16_t vIdx = se >= 0 ? context.edges[se].x : context.edges[-se].y;
			pod::Vector3f rawPos = context.vertices[vIdx];
			corners[i].pos = rawPos;

			pod::Vector4f v = rawPos; v.w = 1.0f;

			corners[i].uv.x = limen::vector::dot( v, texInfo.textureVecs[0] ) / texWidth;
			corners[i].uv.y = limen::vector::dot( v, texInfo.textureVecs[1] ) / texHeight;

			corners[i].st.x = (limen::vector::dot( v, texInfo.lightmapVecs[0] ) + 0.5f - face.lightmapTextureMins.x) / (face.lightmapTextureSize.x + 1.0f);
			corners[i].st.y = (limen::vector::dot( v, texInfo.lightmapVecs[1] ) + 0.5f - face.lightmapTextureMins.y) / (face.lightmapTextureSize.y + 1.0f);
		}

		int startIndex = 0;
		float minDist = 999999.0f;
		for ( int i = 0; i < 4; ++i ) {
			float dist = limen::vector::distance( corners[i].pos, info.startPosition );
			if ( dist < minDist ) {
				minDist = dist;
				startIndex = i;
			}
		}
		std::rotate(corners.begin(), corners.begin() + startIndex, corners.end());

		uint32_t startVertexID = meshlet.vertices.size();
		for ( int y = 0; y < side; ++y ) {
			float ty = (float)y / (side - 1);
			pod::Vector3f posE0 = limen::vector::lerp( corners[0].pos, corners[1].pos, ty );
			pod::Vector3f posE1 = limen::vector::lerp( corners[3].pos, corners[2].pos, ty );
			pod::Vector2f uvE0  = limen::vector::lerp( corners[0].uv,  corners[1].uv,  ty );
			pod::Vector2f uvE1  = limen::vector::lerp( corners[3].uv,  corners[2].uv,  ty );
			pod::Vector2f stE0  = limen::vector::lerp( corners[0].st,  corners[1].st,  ty );
			pod::Vector2f stE1  = limen::vector::lerp( corners[3].st,  corners[2].st,  ty );
		/*
			pod::Vector3f posE0 = limen::vector::lerp( corners[0].pos, corners[1].pos, ty );
			pod::Vector3f posE1 = limen::vector::lerp( corners[3].pos, corners[2].pos, ty );
			pod::Vector2f uvE0  = limen::vector::lerp( corners[0].uv,  corners[1].uv,  ty );
			pod::Vector2f uvE1  = limen::vector::lerp( corners[3].uv,  corners[2].uv,  ty );
			pod::Vector2f stE0  = limen::vector::lerp( corners[0].st,  corners[1].st,  ty );
			pod::Vector2f stE1  = limen::vector::lerp( corners[3].st,  corners[2].st,  ty );
		*/

			for ( int x = 0; x < side; ++x ) {
				float tx = (float)x / (side - 1);

				pod::Vector3f basePos = limen::vector::lerp( posE0, posE1, tx );

				pod::Vector4f vBase = basePos;
				vBase.w = 1.0f;

				pod::Vector2f finalUv;
				finalUv.x = limen::vector::dot( vBase, texInfo.textureVecs[0] ) / texWidth;
				finalUv.y = limen::vector::dot( vBase, texInfo.textureVecs[1] ) / texHeight;

				pod::Vector2f finalSt;
				finalSt.x = tx;
				finalSt.y = ty;

				int dispIdx = info.dispVertStart + y * side + x;
				const auto& dVert = context.dispverts[dispIdx];

				auto& vert = meshlet.vertices.emplace_back();
				vert.position = impl::convertPos( basePos + (dVert.vec * dVert.dist) );
				vert.uv = finalUv;

				vert.st = finalSt;
				vert.color = { 255, 255, 255, dVert.alpha };
			}
		}

		for ( int y = 0; y < side; ++y ) {
			for ( int x = 0; x < side; ++x ) {
				int id = startVertexID + y * side + x;

				pod::Vector3f pL = meshlet.vertices[startVertexID + y * side + std::max(x - 1, 0)].position;
				pod::Vector3f pR = meshlet.vertices[startVertexID + y * side + std::min(x + 1, side - 1)].position;
				pod::Vector3f pD = meshlet.vertices[startVertexID + std::max(y - 1, 0) * side + x].position;
				pod::Vector3f pU = meshlet.vertices[startVertexID + std::min(y + 1, side - 1) * side + x].position;

				pod::Vector3f tangent = limen::vector::normalize(pR - pL);
				pod::Vector3f bitangent = limen::vector::normalize(pU - pD);

				pod::Vector3f normal = limen::vector::normalize(limen::vector::cross(bitangent, tangent));

				pod::Vector3f t = limen::vector::normalize( impl::convertPos( texInfo.textureVecs[0], 1.0f ) );
				pod::Vector3f b = limen::vector::normalize( impl::convertPos( texInfo.textureVecs[1], 1.0f ) );

				t = limen::vector::normalize(t - normal * limen::vector::dot(normal, t));
				float w = (limen::vector::dot( limen::vector::cross(normal, t), b ) < 0.0f) ? -1.0f : 1.0f;

				meshlet.vertices[id].normal = normal;
				meshlet.vertices[id].tangent = { t.x, t.y, t.z, w };
			}
		}

		auto isVertAllowed = [&](int x, int y) -> bool {
			int index = y * side + x;
			int arrayIndex = index / 32;
			int bitIndex = index % 32;
			return ( info.allowedVerts[arrayIndex] & (1 << bitIndex) ) != 0;
		};

		for ( int y = 0; y < side - 1; ++y ) {
			for ( int x = 0; x < side - 1; ++x ) {
				if ( !isVertAllowed(x, y) || !isVertAllowed(x + 1, y) || !isVertAllowed(x, y + 1) || !isVertAllowed(x + 1, y + 1) ) {
					continue;
				}

				uint32_t v0 = startVertexID + y * side + x;
				uint32_t v1 = startVertexID + y * side + (x + 1);
				uint32_t v2 = startVertexID + (y + 1) * side + x;
				uint32_t v3 = startVertexID + (y + 1) * side + (x + 1);

				meshlet.indices.emplace_back(v0); meshlet.indices.emplace_back(v2); meshlet.indices.emplace_back(v1);
				meshlet.indices.emplace_back(v1); meshlet.indices.emplace_back(v2); meshlet.indices.emplace_back(v3);
			}
		}
	}

	void addVertex( const impl::BspContext& context, impl::Meshlet& meshlet, uint16_t vertexID, pod::Vector3f pos, pod::Vector3f normal, size_t faceID ) {
		auto& bounds = meshlet.primitive.instance.bounds;
		if ( meshlet.vertices.empty() ) {
			bounds.min = bounds.max = pos;
		} else {
			bounds.min = limen::vector::min( bounds.min, pos );
			bounds.max = limen::vector::max( bounds.max, pos );
		}

		const auto& face = context.faces[faceID];
		pod::Vector4f vertex = context.vertices[vertexID];
		vertex.w = 1; // for dot products

		// add index
		meshlet.indices.emplace_back((uint32_t)(meshlet.vertices.size()));
		// add vertex
		auto& v = meshlet.vertices.emplace_back();
		v.position = pos;
		v.color = { 255, 255, 255, 255 };
		v.normal = normal;
		v.tangent = { 1.0f, 0.0f, 0.0f, 1.0f };

		// has texture information
		if ( face.texinfo >= 0 && face.texinfo < context.texinfos.size() ) {
			const auto& info = context.texinfos[face.texinfo];
			if ( info.texData >= 0 && info.texData < context.texdatas.size() ) {
				const auto& data = context.texdatas[info.texData];

				v.uv.x = limen::vector::dot( vertex, info.textureVecs[0] ) / (float) data.width;
				v.uv.y = limen::vector::dot( vertex, info.textureVecs[1] ) / (float) data.height;
			}

			v.st.x = (limen::vector::dot( vertex, info.lightmapVecs[0] ) + 0.5f - face.lightmapTextureMins.x) / (face.lightmapTextureSize.x + 1.0f);
			v.st.y = (limen::vector::dot( vertex, info.lightmapVecs[1] ) + 0.5f - face.lightmapTextureMins.y) / (face.lightmapTextureSize.y + 1.0f);

			pod::Vector3f t = limen::vector::normalize( impl::convertPos( info.textureVecs[0], 1.0f ) );
			pod::Vector3f b = limen::vector::normalize( impl::convertPos( info.textureVecs[1], 1.0f ) );

			t = limen::vector::normalize(t - normal * limen::vector::dot(normal, t));
			float w = (limen::vector::dot( limen::vector::cross(normal, t), b ) < 0.0f) ? -1.0f : 1.0f;

			v.tangent = { t.x, t.y, t.z, w };
		}
	};

	template<typename T>
	void extractLump( const limen::stl::vector<uint8_t>& buffer, const impl::BspLump& lump, limen::stl::vector<T>& data ) {
		if ( lump.length == 0 || lump.offset >= buffer.size() ) return;

		size_t count = lump.length / sizeof(T);
		data.resize(count);
		std::copy(buffer.data() + lump.offset, buffer.data() + lump.offset + lump.length, (uint8_t*)(data.data()) );
	}
	template<typename T>
	limen::stl::vector<T> extractLump( const limen::stl::vector<uint8_t>& buffer, const impl::BspLump& lump ) {
		limen::stl::vector<T> data;
		impl::extractLump<T>( buffer, lump, data );
		return data;
	}

	template<>
	void extractLump( const limen::stl::vector<uint8_t>& buffer, const impl::BspLump& lump, limen::stl::vector<impl::BspLeaf>& data ) {
		if ( lump.length == 0 || lump.offset >= buffer.size() ) return;

		int stride = (lump.version == 0) ? 56 : 32;

		size_t count = lump.length / stride;
		data.resize(count);

		const uint8_t* src = buffer.data() + lump.offset;
		for ( size_t i = 0; i < count; ++i ) {
			limen::stl::memcpy(&data[i], src + (i * stride), sizeof(impl::BspLeaf));
		}
	}

	template<>
	void extractLump( const limen::stl::vector<uint8_t>& buffer, const impl::BspLump& lump, limen::stl::vector<impl::BspGameLump>& data ) {
		if ( lump.length == 0 || lump.offset >= buffer.size() ) return;

		const uint8_t* glData = buffer.data() + lump.offset;
		int32_t lumpCount = *(const int32_t*)glData;

		data.resize(lumpCount);
		std::copy(glData + 4, glData + 4 + (lumpCount * sizeof(impl::BspGameLump)), (uint8_t*)(data.data()));
	}

	template<>
	limen::stl::vector<impl::BspGameLump> extractLump( const limen::stl::vector<uint8_t>& buffer, const impl::BspLump& lump ) {
		limen::stl::vector<impl::BspGameLump> data;
		impl::extractLump( buffer, lump, data );
		return data;
	}

	void extractLumpString( const limen::stl::vector<uint8_t>& buffer, const impl::BspLump& lump, limen::stl::string& str ) {
		auto data = impl::extractLump<char>( buffer, lump );
		str = limen::stl::string( data.data(), data.size() );
	}
	limen::stl::string extractLumpString( const limen::stl::vector<uint8_t>& buffer, const impl::BspLump& lump ) {
		limen::stl::string str;
		impl::extractLumpString( buffer, lump, str );
		return str;
	}

	// loadBsp's stages, each reading one part of the map into the import
	struct Lightmap {
		pod::Image image;
		pod::Atlas::hash_t hash;
		// layers for switchable lights, rgbe: always-on style 0 and one per other style
		limen::stl::vector<uint8_t> base;
		limen::stl::vector<pod::LightmapTile::Layer> layers;
	};
	typedef limen::stl::unordered_map<uint32_t, Lightmap> Lightmaps;

	// lightmap of a face with its lights at their levels
	pod::Image lightmapAt( const impl::Lightmap& lightmap, const pod::LightLayers& lights ) {
		if ( lightmap.layers.empty() ) return lightmap.image;
		pod::LightmapTile tile;
		tile.size = { (uint32_t) lightmap.image.size.x, (uint32_t) lightmap.image.size.y };
		tile.base = lightmap.base;
		tile.layers = lightmap.layers;
		limen::stl::vector<uint8_t> pixels( (size_t) tile.size.x * tile.size.y * 4 );
		limen::lightmap::composite( tile, lights, pixels.data() );
		pod::Image image;
		limen::image::load( image, pixels.data(), { tile.size.x, tile.size.y }, 8, 4 );
		return image;
	}
	// where the faces of an atlas that have lights that change ended up in it
	void recordLightLayers( pod::LightLayers& layers, const limen::stl::string& imageKey, const pod::Atlas& atlas, const impl::Lightmaps& faceLightmaps, const limen::stl::unordered_set<uint32_t>& faces ) {
		for ( uint32_t faceID : faces ) {
			auto it = faceLightmaps.find( faceID );
			if ( it == faceLightmaps.end() || it->second.layers.empty() ) continue;
			auto tileIt = atlas.tiles.find( it->second.hash );
			if ( tileIt == atlas.tiles.end() ) continue;
			pod::LightmapTile tile;
			tile.coord = tileIt->second.coord;
			tile.size = tileIt->second.size;
			tile.base = it->second.base;
			tile.layers = it->second.layers;
			layers.atlases[imageKey].emplace_back( std::move( tile ) );
		}
	}

	void readLumps( const limen::stl::vector<uint8_t>& buffer, const impl::BspHeader* header, impl::BspContext& context ) {
		impl::extractLump<impl::BspVertex>(buffer, header->lumps[impl::BspLump::LUMP_VERTICES], context.vertices);
		impl::extractLump<impl::BspEdge>(buffer, header->lumps[impl::BspLump::LUMP_EDGES], context.edges);
		impl::extractLump<int32_t>(buffer, header->lumps[impl::BspLump::LUMP_SURFEDGES], context.surfedges);
		impl::extractLump<impl::BspFace>(buffer, header->lumps[impl::BspLump::LUMP_FACES], context.faces);
		impl::extractLump<impl::BspPlane>(buffer, header->lumps[impl::BspLump::LUMP_PLANES], context.planes);
		impl::extractLump<impl::BspNode>(buffer, header->lumps[impl::BspLump::LUMP_NODES], context.nodes);
		impl::extractLump<impl::BspLeaf>(buffer, header->lumps[impl::BspLump::LUMP_LEAFS], context.leafs);
		impl::extractLump<impl::BspLeafWaterData>(buffer, header->lumps[impl::BspLump::LUMP_LEAFWATERDATA], context.leafWaterData);
		{
			const auto& lump = header->lumps[impl::BspLump::LUMP_LEAFS];
			if ( lump.version == 0 && lump.length && lump.offset < buffer.size() ) {
				// a leaf is 56 bytes in version 19: its ambient cube follows the 30 bytes a version 20 leaf has
				context.leafCubes.resize( lump.length / 56 );
				for ( size_t i = 0; i < context.leafCubes.size(); ++i ) limen::stl::memcpy( &context.leafCubes[i], buffer.data() + lump.offset + i * 56 + 30, sizeof(impl::BspAmbientCube) );
			} else {
				impl::extractLump<impl::BspAmbientIndex>(buffer, header->lumps[impl::BspLump::LUMP_LEAF_AMBIENT_INDEX], context.ambientIndex);
				if ( header->lumps[impl::BspLump::LUMP_LEAF_AMBIENT_LIGHTING].version == 1 ) impl::extractLump<impl::BspAmbientSample>(buffer, header->lumps[impl::BspLump::LUMP_LEAF_AMBIENT_LIGHTING], context.ambientSamples);
			}
		}
		impl::extractLump<uint16_t>(buffer, header->lumps[impl::BspLump::LUMP_LEAFFACES], context.leaffaces);
		impl::extractLump<uint16_t>(buffer, header->lumps[impl::BspLump::LUMP_LEAFBRUSHES], context.leafbrushes);
		impl::extractLump<impl::BspBrush>(buffer, header->lumps[impl::BspLump::LUMP_BRUSHES], context.brushes);
		impl::extractLump<impl::BspBrushSide>(buffer, header->lumps[impl::BspLump::LUMP_BRUSHSIDES], context.brushsides);
		impl::extractLump<impl::BspTexInfo>(buffer, header->lumps[impl::BspLump::LUMP_TEXINFO], context.texinfos);
		impl::extractLump<impl::BspTexData>(buffer, header->lumps[impl::BspLump::LUMP_TEXDATA], context.texdatas);
		impl::extractLump<int32_t>(buffer, header->lumps[impl::BspLump::LUMP_TEXDATA_STRING_TABLE], context.stringTable);
		impl::extractLumpString(buffer, header->lumps[impl::BspLump::LUMP_TEXDATA_STRING_DATA], context.stringData);
		impl::extractLump<impl::BspModel>(buffer, header->lumps[impl::BspLump::LUMP_MODELS], context.models);
		impl::extractLump<uint8_t>(buffer, header->lumps[impl::BspLump::LUMP_VISIBILITY], context.visibility);
		impl::extractLump<int8_t>(buffer, header->lumps[impl::BspLump::LUMP_ENTITIES], context.entities);
		impl::extractLump<impl::BspGameLump>(buffer, header->lumps[impl::BspLump::LUMP_GAME_LUMP], context.gameLumps);
		impl::extractLump<impl::BspDispInfo>(buffer, header->lumps[impl::BspLump::LUMP_DISPINFO], context.dispinfos);
		impl::extractLump<impl::BspDispVert>(buffer, header->lumps[impl::BspLump::LUMP_DISP_VERTS], context.dispverts);
		impl::extractLump<uint8_t>(buffer, header->lumps[impl::BspLump::LUMP_PAKFILE], context.pakfile);
		impl::extractLump<impl::BspCubemap>(buffer, header->lumps[impl::BspLump::LUMP_CUBEMAPS], context.cubemaps);
		impl::extractLump<impl::BspOverlay>(buffer, header->lumps[impl::BspLump::LUMP_OVERLAYS], context.overlays);
		impl::extractLump<uint8_t>(buffer, header->lumps[impl::BspLump::LUMP_LIGHTING], context.lighting);
		// (version 0: the 88 bytes above; a later game's 1 has more of each)
		if ( const auto& lump = header->lumps[impl::BspLump::LUMP_WORLDLIGHTS]; lump.version == 0 && lump.length % sizeof(impl::BspWorldLight) == 0 ) impl::extractLump<impl::BspWorldLight>(buffer, lump, context.worldLights);
		impl::extractLump<uint8_t>(buffer, header->lumps[impl::BspLump::LUMP_PHYSCOLLIDE], context.physCollide);
		// (dphysmodel_t: model, data size, key data size, solid count; then each solid's size and bytes, then its key data; model -1 ends it)
		for ( size_t at = 0; at + 16 <= context.physCollide.size(); ) {
			int32_t head[4];
			std::memcpy( head, context.physCollide.data() + at, 16 );
			if ( head[0] < 0 || head[1] < 0 || head[2] < 0 || head[3] < 0 ) break;
			size_t solid = at + 16;
			for ( int32_t k = 0; k < head[3] && solid + 4 <= context.physCollide.size(); ++k ) {
				int32_t size = 0;
				std::memcpy( &size, context.physCollide.data() + solid, 4 );
				if ( size <= 0 || solid + 4 + (size_t) size > context.physCollide.size() ) break;
				context.solids[head[0]].emplace_back( context.physCollide.data() + solid + 4, (size_t) size );
				solid += 4 + (size_t) size;
			}
			at += 16 + (size_t) head[1] + (size_t) head[2];
		}
		context.modelToMesh.assign( context.models.size(), -1 );
		context.texdataToMaterial.assign( context.texdatas.size(), -1 );
	}

	limen::stl::string mapNameOf( const limen::stl::string& filename ) {
		limen::stl::string mapName = filename; {
			auto slashPos = mapName.find_last_of("/\\");
			if (slashPos != limen::stl::string::npos) mapName = mapName.substr(slashPos + 1);
			auto dotPos = mapName.find_last_of('.');
			if (dotPos != limen::stl::string::npos) mapName = mapName.substr(0, dotPos);
		}
		return mapName;
	}

	// the map's env_cubemaps, its HDR ones where it has them (linear, as its light is), and the engine's reflection probes of them
	void loadCubemaps( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, const limen::stl::string& mapName ) {
		limen::stl::vector<limen::graph::reflection::Described> probes;
		for ( const auto& cube : context.cubemaps ) {
			auto matName = FMT_FORMAT("maps/{}/c{}_{}_{}", mapName, cube.origin.x, cube.origin.y, cube.origin.z);

			int32_t textureID = -1;
			impl::addMaterial( import, matName, textureID );

			auto& image = resources.images[matName].data;
			resources.images[matName].kind = limen::renderer::TextureKind::CUBE;
		#if !LIMEN_ENV_DREAMCAST
			const auto hdr = FMT_FORMAT( "materials/{}.hdr.vtf", matName ); // (a map built without HDR has none: not an error)
			const bool loaded = ( limen::io::exists( hdr ) && ext::valve::loadVtf( image, hdr ) ) || ext::valve::loadVtf( image, FMT_FORMAT("materials/{}.vtf", matName) );
		#else
			const bool loaded = ext::valve::loadVtf( image, FMT_FORMAT("materials/{}.vtf", matName) );
		#endif
			context.cubemapIDs.emplace_back( loaded ? ( resources.materials[matName].indexCubemap = textureID ) : -1 );
			if ( loaded ) probes.emplace_back( limen::graph::reflection::Described{ impl::convertPos( pod::Vector3f{ (float) cube.origin.x, (float) cube.origin.y, (float) cube.origin.z } ), matName } );
		}
		if ( !probes.empty() ) limen::graph::builderOf( import ).set( "reflection.probes", probes );
	}

	// the map's `skyname` as a cube map from six `materials/skybox/<skyname>{ft,bk,lf,rt,up,dn}.vmt`, drawn behind the world: limen::graph::Scenery
	// stored like the other cube maps so exports keep it as `sky.image`; sky_camera is separate, see findSkybox
	void loadSkybox( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context ) {
	#if !LIMEN_ENV_DREAMCAST
		limen::stl::string skyname;
		for ( const auto& entity : context.nodeEntities ) {
			if ( entity.text( "classname" ) != "worldspawn" ) continue;
			skyname = limen::string::lowercase( entity.text( "skyname" ) );
			break;
		}
		if ( skyname.empty() ) return;

		auto store = [&]( const limen::stl::vector<uint8_t>& pixels, uint32_t size ) {
			const auto key = FMT_FORMAT( "skybox/{}", skyname );
			int32_t textureID = -1;
			impl::addMaterial( import, key, textureID );
			limen::graph::builderOf( import ).set( "sky.image", key );
			context.water.sky = key;
			limen::image::load( resources.images[key].data, pixels, { size, size * 6 }, 8, 4 );
			resources.images[key].kind = limen::renderer::TextureKind::CUBE;
		};

		// gmod `painted` is driven by env_skypaint, built as a gradient cube map; curve and sun size are guesses
		if ( skyname == "painted" ) {
			for ( const auto& entity : context.nodeEntities ) {
				if ( entity.text( "classname" ) != "env_skypaint" ) continue;
				auto colour = [&]( const char* key, const char* fallback ) { return impl::triple( entity.text( key, fallback ) ); };
				limen::stl::vector<uint8_t> pixels;
				ext::valve::skyPaint( 128, colour( "topcolor", "0.2 0.5 1" ), colour( "bottomcolor", "0.8 1 1" ), (float) entity.number( "fadebias", 1.0 ), colour( "sunnormal", "0 0 1" ), (float) entity.number( "sunsize", 0.0 ) * 0.5f, colour( "suncolor", "0 0 0" ), pixels );
				store( pixels, 128 );
				return;
			}
		}

		static const char* sides[6] = { "ft", "bk", "lf", "rt", "up", "dn" };
		pod::Image images[6];
		limen::stl::vector<uint8_t> narrowed[6];
		ext::valve::SkyFace faces[6];
		uint32_t size = 16;
		for ( size_t i = 0; i < 6; ++i ) {
			const auto name = FMT_FORMAT( "skybox/{}{}", skyname, sides[i] );
			limen::stl::string texture = name;
			if ( const auto* vmt = context.vmtOf( name ); vmt && !vmt->text( "$basetexture" ).empty() ) texture = vmt->text( "$basetexture" );
			auto& image = images[i];
			const bool loaded = ext::valve::loadVtf( image, FMT_FORMAT( "materials/{}.vtf", texture ) ) && image.channels == 4 && image.size.x != 0 && image.size.y != 0;
			const size_t texels = (size_t) image.size.x * image.size.y;
			if ( !loaded || ( image.bpp != 32 && image.bpp != 64 ) || image.pixels.size() < texels * ( image.bpp / 8 ) ) {
				LIMEN_MSG_WARNING( "Sky `{}` of the map is not there (or is in a format it is not made from): materials/{}.vtf, using the engine's own", skyname, texture );
				return;
			}
			faces[i] = { image.pixels.data(), image.size.x, image.size.y };
			if ( image.bpp == 64 ) {
				ext::valve::skyNarrow( (const uint16_t*) image.pixels.data(), texels, narrowed[i] );
				faces[i].pixels = narrowed[i].data();
			}
			size = std::max( size, std::min<uint32_t>( 2048, std::max( image.size.x, image.size.y ) ) );
		}

		limen::stl::vector<uint8_t> pixels;
		if ( !ext::valve::skyToCube( faces, size, pixels ) ) return;
		store( pixels, size );
	#endif
	}

	// each texdata's material; `only` those of a model's faces
	void readMaterials( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, int32_t only = -1 ) {
		limen::stl::unordered_set<int32_t> used;
		if ( 0 <= only && only < (int32_t) context.models.size() ) for ( int32_t i = 0; i < context.models[only].numfaces; ++i ) {
			const int32_t texinfo = context.faces[context.models[only].firstface + i].texinfo;
			if ( 0 <= texinfo && texinfo < (int32_t) context.texinfos.size() ) used.emplace( context.texinfos[texinfo].texData );
		}
		for ( int32_t texDataID = 0; texDataID < context.texdatas.size(); ++texDataID ) {
			if ( only >= 0 && !used.count( texDataID ) ) continue;
			const auto& data = context.texdatas[texDataID];
			limen::stl::string matName = "missing_texture";

			// lookup material name
			if ( data.nameStringTableID >= 0 && data.nameStringTableID < context.stringTable.size() ) {
				int32_t offset = context.stringTable[data.nameStringTableID];
				if ( offset >= 0 && offset < context.stringData.size() ) {
					matName = limen::string::lowercase( context.stringData.c_str() + offset );
				}
			}

			int32_t textureID = -1;
			context.texdataToMaterial[texDataID] = impl::addMaterial( import, matName, textureID );
			resources.materials[matName].indexAlbedo = textureID;
		}
	}

	// VRAD's texture lights (lights.rad, and whatever .rad the map was compiled with: only their patches say how bright): the faces VRAD made
	// emit_surface lights of (those it marked as lit, SURF_LIGHT) send as much as their patches do (ext::valve::textureLights), as area lights
	// of their faces (ext::valve::lightRectangles): VRAD lit the map by their patches as lights, Source's models by the bright ones
	void readTextureLights( limen::graph::ImportContext& import, impl::BspContext& context ) {
		limen::stl::vector<ext::valve::SurfaceEmitter> emitters;
		for ( const auto& light : context.worldLights ) if ( light.type == impl::BspWorldLight::EMIT_SURFACE ) emitters.push_back( { light.origin, light.normal, light.intensity } );
		if ( emitters.empty() ) return;
		constexpr int32_t SURF_LIGHT = 0x1;
		limen::stl::vector<ext::valve::EmittingFace> faces;
		for ( const auto& face : context.faces ) {
			if ( face.texinfo < 0 || face.texinfo >= (int32_t) context.texinfos.size() || face.planenum >= context.planes.size() ) continue;
			const auto& texinfo = context.texinfos[face.texinfo];
			if ( !( texinfo.flags & SURF_LIGHT ) || texinfo.texData < 0 || texinfo.texData >= (int32_t) context.texdataToMaterial.size() || context.texdataToMaterial[texinfo.texData] < 0 ) continue;
			if ( face.firstedge < 0 || face.numedges < 3 || (size_t) face.firstedge + face.numedges > context.surfedges.size() ) continue;
			auto& out = faces.emplace_back();
			out.normal = context.planes[face.planenum].normal; // (a face's plane faces as it does, whichever side of its node it is on: VRAD's patch normal)
			out.area = face.area;
			out.key = face.texinfo;
			for ( int32_t i = 0; i < face.numedges; ++i ) {
				const int32_t edge = context.surfedges[face.firstedge + i];
				const size_t at = (size_t) std::abs( edge );
				if ( at >= context.edges.size() ) { out.points.clear(); break; }
				const uint16_t vertex = edge >= 0 ? (uint16_t) context.edges[at].x : (uint16_t) context.edges[at].y;
				if ( vertex >= context.vertices.size() ) { out.points.clear(); break; }
				out.points.emplace_back( context.vertices[vertex] );
			}
		}
		size_t unplaced = 0;
		const auto lights = ext::valve::textureLights( faces, emitters, &unplaced );
		context.lightRectangles = ext::valve::lightRectangles( faces, lights );
		LIMEN_MSG_INFO( "Texture lights: {} faces, {} patches ({} on no face of theirs)", faces.size(), emitters.size(), unplaced );
	}
	// the texture lights as area lights, a light of the map's each (after its entities' nodes, which are theirs by place). A patch's intensity I
	// lights as I cos cos / d^2 with d in map units, in a lightmap's units: a face of radiance L (pi times its patches' intensity over its area) is
	// an area light of L / pi, made a point light's power as the entities' lights are (their `_light` of brightness b is I = b 10000 / 255 at
	// quadratic falloff); its reach where a point of its power and area would give a thousandth of a lightmap's unit, as theirs
	// how deep a texture light is in an opening of its shape (limen::LightBehavior::State::recess), in map units: the depth in front of it at which
	// the map stops being solid just beside one of its long sides (a unit off it, at its middle and near its ends). A strip up a slot in a ceiling
	// (Portal's recessed lights) is as deep as the slot; one on a wall or along a floor's edge, none
	float recessOf( const impl::BspContext& context, const ext::valve::LightRectangle& light ) {
		const auto solid = [&]( const pod::Vector3f& at ) {
			const int32_t leaf = impl::findLeaf( context, at );
			return 0 <= leaf && leaf < (int32_t) context.leafs.size() && ( context.leafs[leaf].contents & 0x1 ) != 0; // CONTENTS_SOLID
		};
		const float length = limen::vector::norm( light.across ), width = limen::vector::norm( light.along );
		if ( !( length > 0.0f ) || !( width > 0.0f ) ) return 0.0f;
		const pod::Vector3f u = light.across / length, v = light.along / width;
		constexpr float deepest = 64.0f;
		for ( float depth = 0.5f; depth < deepest; depth += 1.0f ) {
			for ( const float side : { 1.0f, -1.0f } ) {
				bool open = true;
				for ( const float t : { -0.8f, 0.0f, 0.8f } ) if ( solid( light.centre + light.normal * depth + v * ( side * ( width + 1.0f ) ) + u * ( t * length ) ) ) open = false;
				if ( open ) return depth - 0.5f;
			}
		}
		return 0.0f; // (solid all about it that deep: not an opening)
	}
	// the long side of a texture light that is not up an opening that a wall is beside, reaching out in front of it (a strip in a wall's corner:
	// limen::LightBehavior::State::wallEdge), +1 its `along`'s, -1 the other, 0 none: solid just past the side all the way out
	float wallOf( const impl::BspContext& context, const ext::valve::LightRectangle& light ) {
		const auto solid = [&]( const pod::Vector3f& at ) {
			const int32_t leaf = impl::findLeaf( context, at );
			return 0 <= leaf && leaf < (int32_t) context.leafs.size() && ( context.leafs[leaf].contents & 0x1 ) != 0; // CONTENTS_SOLID
		};
		const float length = limen::vector::norm( light.across ), width = limen::vector::norm( light.along );
		if ( !( length > 0.0f ) || !( width > 0.0f ) ) return 0.0f;
		const pod::Vector3f u = light.across / length, v = light.along / width;
		const float band = 2.5f * 2.0f * width; // (limen::LightBehavior::reached's band: out to there)
		for ( const float side : { 1.0f, -1.0f } ) {
			bool wall = true;
			for ( const float out : { 2.0f, 0.25f * band, 0.5f * band, band - 1.0f } ) for ( const float t : { -0.8f, 0.0f, 0.8f } ) if ( !solid( light.centre + light.normal * std::max( out, 1.0f ) + v * ( side * ( width + 1.0f ) ) + u * ( t * length ) ) ) wall = false;
			if ( wall ) return side;
		}
		return 0.0f;
	}
	// what the faces of the map in the planes just beside a texture light's long sides (`sides` of them: +1 its `along`'s, -1 the other's) send back
	// `out` in front of it: the sides of the opening it is up (limen::LightBehavior::State::recessAlbedo), the wall beside it (::wallAlbedo); their
	// reflectivity (VRAD's, its textures' mean), 0.5 where none is found
	float sideAlbedo( const impl::BspContext& context, const ext::valve::LightRectangle& light, std::initializer_list<float> sides, float out ) {
		const float width = limen::vector::norm( light.along );
		if ( !( width > 0.0f ) ) return 0.5f;
		const pod::Vector3f v = light.along / width;
		float sum = 0.0f; size_t found = 0;
		for ( const float side : sides ) {
			const pod::Vector3f at = light.centre + light.normal * out + v * ( side * width );
			for ( const auto& face : context.faces ) {
				if ( face.planenum >= context.planes.size() || face.texinfo < 0 || face.texinfo >= (int32_t) context.texinfos.size() ) continue;
				const auto& plane = context.planes[face.planenum];
				// (a side faces into the opening: against the way out to it from the middle)
				if ( limen::vector::dot( plane.normal, v ) > -0.99f * side && limen::vector::dot( plane.normal, v ) < 0.99f * side ) continue;
				if ( std::abs( limen::vector::dot( plane.normal, at ) - plane.dist ) > 0.5f ) continue;
				pod::Vector3f lo = { 1e30f, 1e30f, 1e30f }, hi = { -1e30f, -1e30f, -1e30f };
				for ( int32_t i = 0; i < face.numedges && (size_t) face.firstedge + i < context.surfedges.size(); ++i ) {
					const int32_t edge = context.surfedges[face.firstedge + i];
					const size_t e = (size_t) std::abs( edge );
					if ( e >= context.edges.size() ) continue;
					const uint16_t vertex = edge >= 0 ? (uint16_t) context.edges[e].x : (uint16_t) context.edges[e].y;
					if ( vertex >= context.vertices.size() ) continue;
					lo = limen::vector::min( lo, context.vertices[vertex] ); hi = limen::vector::max( hi, context.vertices[vertex] );
				}
				if ( at.x < lo.x - 0.5f || at.y < lo.y - 0.5f || at.z < lo.z - 0.5f || at.x > hi.x + 0.5f || at.y > hi.y + 0.5f || at.z > hi.z + 0.5f ) continue;
				const int32_t data = context.texinfos[face.texinfo].texData;
				if ( data < 0 || data >= (int32_t) context.texdatas.size() ) continue;
				const auto& r = context.texdatas[data].reflectivity;
				sum += ( r.x + r.y + r.z ) / 3.0f; ++found;
				break;
			}
		}
		return found ? sum / float( found ) : 0.5f;
	}
	void placeTextureLights( limen::graph::ImportContext& import, impl::BspContext& context ) {
		auto& model = limen::graph::ownModel( import );
		size_t recessed = 0, walled = 0;
		const float found = 0.07f, toPower = 0.2f / ( found * found ) * 255.0f / 10000.0f, cutoff = 0.005f; // (see the entities' lights in processNodes)
		for ( const auto& rectangle : context.lightRectangles ) {
			const float brightest = std::max( { rectangle.radiance.x, rectangle.radiance.y, rectangle.radiance.z } );
			if ( !( brightest > 0.0f ) ) continue;
			const float width = 2.0f * limen::vector::norm( rectangle.across ) * impl::sourceToMeters, height = 2.0f * limen::vector::norm( rectangle.along ) * impl::sourceToMeters;
			const float power = brightest / 3.14159265f * toPower;
			const float range = std::min( std::sqrt( power * width * height / cutoff ), 4000.0f * impl::sourceToMeters );
			const float recess = impl::recessOf( context, rectangle ), wall = recess > 0.0f ? 0.0f : impl::wallOf( context, rectangle );
			recessed += recess > 0.0f; walled += wall != 0.0f;
			const auto nodeID = model.nodes.size();
			auto& node = model.nodes.emplace_back();
			model.root.children.emplace_back( nodeID );
			// facing its normal, its width along its longer side (the engine's axes mirror Source's: convertPos)
			const pod::Vector3f normal = impl::convertPos( rectangle.normal, 1.0f ), along = limen::vector::normalize( impl::convertPos( rectangle.along, 1.0f ) );
			limen::graph::builderOf( import, node ).name( "texture_light" ).prefab( "/light.json" ).position( impl::convertPos( rectangle.centre ) ).orientation( limen::quaternion::lookAt( normal, along ) )
				.set( "light.type", limen::LightBehavior::AREA ).set( "light.size", pod::Vector2f{ width, height } ).set( "light.color", rectangle.radiance / brightest ).set( "light.power", power ).set( "light.range", range ).set( "light.opening.depth", recess * impl::sourceToMeters ).set( "light.opening.albedo", recess > 0.0f ? impl::sideAlbedo( context, rectangle, { 1.0f, -1.0f }, recess * 0.5f ) : 0.5f )
				// (its `along` is its up: that side's wall is at its top)
				.set( "light.wall.edge", wall > 0.0f ? limen::LightBehavior::TOP_EDGE : ( wall < 0.0f ? limen::LightBehavior::BOTTOM_EDGE : limen::LightBehavior::NO_EDGE ) )
				.set( "light.wall.albedo", wall != 0.0f ? impl::sideAlbedo( context, rectangle, { wall }, 2.5f * limen::vector::norm( rectangle.along ) ) : 0.5f );
		}
		LIMEN_MSG_INFO( "Texture lights: {} area lights, {} of them at the back of an opening, {} beside a wall", context.lightRectangles.size(), recessed, walled );
	}

	impl::Lightmaps readLightmaps( impl::BspContext& context ) {
		impl::Lightmaps faceLightmaps;

		for ( size_t i = 3; i < context.lighting.size(); i += 4 ) {
			int8_t exp = (int8_t)context.lighting[i];
			context.lighting[i] = (uint8_t)(exp + 128);
		}
		for ( auto faceID = 0; faceID < context.faces.size(); ++faceID ) {
			const auto& face = context.faces[faceID];
			if ( face.lightofs == -1 || context.lighting.empty() ) continue;

			size_t width  = face.lightmapTextureSize.x + 1;
			size_t height = face.lightmapTextureSize.y + 1;
			if ( (size_t) face.lightofs + width * height * 4 > context.lighting.size() ) continue;

			pod::Image image;
			limen::image::load( image, (uint8_t*)(context.lighting.data() + face.lightofs), { width, height }, 8, 4 );

			impl::Lightmap lightmap = { std::move(image), impl::faceHash( faceID ) };

			// a face has a lightmap per light style, up to four, 255 ends the list; style 0 is always on
			// the others are switched or patterned, each stored apart so the face can be recomposited when its light changes
			size_t styles = 0;
			for ( size_t s = 0; s < 4; ++s ) if ( face.styles[s] != 255 ) ++styles;
			if ( styles > 1 || ( styles == 1 && face.styles[0] != 0 ) ) {
				const bool bumped = 0 <= face.texinfo && face.texinfo < (int) context.texinfos.size() && ( context.texinfos[face.texinfo].flags & 0x800 ) != 0;
				const size_t slice = width * height * 4, stride = slice * ( bumped ? 4 : 1 );
				for ( size_t s = 0; s < styles; ++s ) {
					const size_t at = (size_t) face.lightofs + s * stride;
					if ( at + slice > context.lighting.size() ) break;
					limen::stl::vector<uint8_t> pixels( context.lighting.begin() + at, context.lighting.begin() + at + slice );
					if ( face.styles[s] == 0 ) lightmap.base = std::move( pixels );
					else lightmap.layers.push_back({ (int32_t) face.styles[s], std::move( pixels ) });
				}
			}

			faceLightmaps[faceID] = std::move( lightmap );
		}
		return faceLightmaps;
	}

	void readEntities( limen::graph::ImportContext& import, impl::BspContext& context ) {
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> dict;
		limen::stl::vector<impl::BSP_IO> connections;
		auto& model = limen::graph::ownModel( import );

		// unnamed blocks, one entity each; keys can repeat for outputs, see isOutput
		ext::valve::KeyValues lump;
		ext::valve::parseKeyValues( lump, limen::stl::string( (const char*) context.entities.data() ) );
		for ( size_t lumpIndex = 0; lumpIndex < lump.children.size(); ++lumpIndex ) {
			auto& entity = lump.children[lumpIndex];
			if ( !entity.block ) continue;
			dict.clear();
			connections.clear();
			for ( auto& pair : entity.children ) {
				if ( pair.block ) continue;
				if ( impl::isOutput( pair.key, pair.value ) ) {
					connections.emplace_back( impl::parseIO( pair.key, pair.value ) );
					continue;
				}
				dict[pair.key] = pair.value;
			}

			// create node
			auto nodeID = model.nodes.size();
			auto& node = model.nodes.emplace_back();
			auto& keyed = context.entityOf( nodeID );
			keyed.keys = dict;
			// its id: its hammerid, set by ext::valve::describeEntity, else its lump index
			if ( !dict.count( "hammerid" ) ) limen::graph::builderOf( import, node ).id( limen::description::Id::of( FMT_FORMAT( "l{}", lumpIndex ) ) );
			for ( auto& io : connections ) {
				auto& link = keyed.outputs.emplace_back();
				link.relation = io.output;
				link.target = io.target;
				link.input = io.input;
				link.parameter = io.parameter;
				link.delay = std::max( 0.0f, io.delay );
				link.times = io.timesToFire;
			}

			// add node as child
			model.root.children.emplace_back( nodeID );
		}
	}

	// in the 3D sky room's area or the box of its leaves, origins can be in the floor
	bool inSkyArea( const impl::BspContext& context, const pod::Vector3f& position ) {
		if ( context.skyArea == -1 ) return false;
		const int32_t leafIndex = impl::findLeaf( context, position );
		if ( 0 <= leafIndex && leafIndex < (int32_t) context.leafs.size() && ( context.leafs[leafIndex].area_flags & 0x01FF ) == context.skyArea ) return true;
		return context.skyMins.x <= position.x && position.x <= context.skyMaxs.x && context.skyMins.y <= position.y && position.y <= context.skyMaxs.y && context.skyMins.z <= position.z && position.z <= context.skyMaxs.z;
	}

	// PVS of a cluster: a bit per cluster, zero runs counted
	limen::stl::vector<uint8_t> clustersSeenFrom( const impl::BspContext& context, int32_t cluster, int32_t clusters ) {
		limen::stl::vector<uint8_t> seen( clusters, 0 );
		const int32_t offset = *(const int32_t*) ( context.visibility.data() + 4 + (size_t) cluster * 8 );
		if ( offset < 0 || (size_t) offset >= context.visibility.size() ) return seen;
		const uint8_t* at = context.visibility.data() + offset;
		const uint8_t* end = context.visibility.data() + context.visibility.size();
		for ( int32_t c = 0; c < clusters && at < end; ) {
			if ( *at == 0 ) {
				if ( at + 1 >= end ) break;
				c += 8 * at[1]; at += 2;
			} else {
				for ( int bit = 0; bit < 8 && c + bit < clusters; ++bit ) if ( *at & ( 1 << bit ) ) seen[c + bit] = 1;
				c += 8; ++at;
			}
		}
		return seen;
	}

	void tagRegions( limen::graph::ImportContext& import, impl::BspContext& context ) {
		if ( context.visibility.size() < 8 || context.leafs.empty() ) return;
		const int32_t clusters = *(const int32_t*) context.visibility.data();
		if ( clusters <= 0 || (size_t) clusters * 8 + 4 > context.visibility.size() ) return;
		// a cluster's box, and its leaves' (convex, so tight: a cluster of several far apart holds much its leaves do not)
		limen::stl::vector<limen::region::Bounds> boxes( clusters );
		limen::stl::vector<limen::stl::vector<limen::region::Bounds>> leaves( clusters );
		for ( auto& leaf : context.leafs ) {
			if ( leaf.cluster < 0 || leaf.cluster >= clusters ) continue;
			const pod::Vector3f a = impl::convertPos( pod::Vector3f{ (float) leaf.mins[0], (float) leaf.mins[1], (float) leaf.mins[2] } );
			const pod::Vector3f b = impl::convertPos( pod::Vector3f{ (float) leaf.maxs[0], (float) leaf.maxs[1], (float) leaf.maxs[2] } );
			boxes[leaf.cluster].add( a ); boxes[leaf.cluster].add( b );
			auto& own = leaves[leaf.cluster].emplace_back();
			own.add( a ); own.add( b );
		}
		auto& regions = import.regions;
		size_t listed = 0, runsTotal = 0;
		for ( int32_t cluster = 0; cluster < clusters; ++cluster ) {
			if ( !boxes[cluster].valid ) continue;
			auto& entry = regions.emplace_back();
			++listed;
			entry.id = cluster;
			entry.bounded = true;
			entry.min = boxes[cluster].lo;
			entry.max = boxes[cluster].hi;
			if ( leaves[cluster].size() > 1 ) for ( const auto& leaf : leaves[cluster] ) { entry.parts.push_back( leaf.lo ); entry.parts.push_back( leaf.hi ); }
			const auto seen = impl::clustersSeenFrom( context, cluster, clusters );
			size_t runs = 0;
			for ( int32_t c = 0; c < clusters; ) {
				if ( !seen[c] || !boxes[c].valid ) { ++c; continue; }
				int32_t last = c;
				while ( last + 1 < clusters && seen[last + 1] && boxes[last + 1].valid ) ++last;
				entry.visible.emplace_back( c, last ); ++runs;
				c = last + 1;
			}
			runsTotal += runs;
		}
		size_t placed = 0;
		const float metres = impl::sourceToMeters;
		const auto& model = *import.model;
		for ( size_t index = 0; index < model.nodes.size(); ++index ) {
			const auto& node = model.nodes[index];
			const auto& name = limen::graph::nameOf( import, (int32_t) index );
			if ( name == "worldspawn" || name == "skybox" ) continue;
			pod::Vector3f at = {};
			bool known = false;
			const auto origin = index < context.nodeEntities.size() ? context.nodeEntities[index].text( "origin" ) : limen::stl::string();
			if ( !origin.empty() ) { at = impl::triple( origin ); known = true; }
			else if ( 0 <= node.mesh && node.mesh < (int32_t) model.meshes.size() ) {
				auto& primitives = limen::graph::ofHolder<limen::graph::Resources>( import ).primitives[model.meshes[node.mesh]];
				if ( !primitives.empty() ) {
					pod::Vector3f lo = primitives[0].instance.bounds.min, hi = primitives[0].instance.bounds.max;
					for ( auto& primitive : primitives ) { lo = limen::vector::min( lo, primitive.instance.bounds.min ); hi = limen::vector::max( hi, primitive.instance.bounds.max ); }
					const auto world = limen::matrix::multiply( limen::graph::placeOf( import, (int32_t) index ), ( lo + hi ) * 0.5f, 1.0f );
					at = pod::Vector3f{ world.z / metres, -world.x / metres, world.y / metres }; // what convertPos did, undone
					known = true;
				}
			}
			if ( !known || impl::inSkyArea( context, at ) ) continue;
			const int32_t leaf = impl::findLeaf( context, at );
			if ( leaf < 0 || leaf >= (int32_t) context.leafs.size() ) continue;
			const int32_t cluster = context.leafs[leaf].cluster;
			if ( cluster < 0 || cluster >= clusters || !boxes[cluster].valid ) continue;
			import.in.emplace_back( (int32_t) index, cluster );
			++placed;
		}
		LIMEN_MSG_INFO( "Regions: {} clusters of {} ({} runs of what each sees), {} of {} nodes in one", listed, clusters, runsTotal, placed, model.nodes.size() );
	}

	// first enabled env_fog_controller: from and to in metres, max density, colour 0-1
	void findFog( limen::graph::ImportContext& import, const impl::BspContext& context ) {
		for ( const auto& entity : context.nodeEntities ) {
			if ( entity.text( "classname" ) != "env_fog_controller" || (int) entity.number( "fogenable", 0.0 ) == 0 ) continue;
			limen::graph::builderOf( import )
				.set( "light.fog.distance.from", (float) entity.number( "fogstart", 0.0 ) * impl::sourceToMeters )
				.set( "light.fog.distance.to", (float) entity.number( "fogend", 0.0 ) * impl::sourceToMeters )
				.set( "light.fog.distance.most", (float) entity.number( "fogmaxdensity", 1.0 ) )
				.set( "light.fog.distance.color", impl::triple( entity.text( "fogcolor", "255 255 255" ) ) / 255.0f );
			return;
		}
	}

	void findSkybox( limen::graph::ImportContext& import, impl::BspContext& context ) {
		pod::Vector3f skyCameraOrigin = {NAN, NAN, NAN};
		for ( const auto& entity : context.nodeEntities ) {
			if ( entity.text( "classname" ) != "sky_camera" ) continue;
			auto originStr = entity.text( "origin" );
			if ( originStr == "" ) continue;
			skyCameraOrigin = impl::triple( originStr );
			if ( (int) entity.number( "fogenable", 0.0 ) != 0 ) {
				auto& fog = context.skyFog;
				fog.enabled = true;
				fog.color = impl::triple( entity.text( "fogcolor", "255 255 255" ) ) / 255.0f;
				fog.start = (float) entity.number( "fogstart", 0.0 ) * impl::sourceToMeters;
				fog.end = (float) entity.number( "fogend", 0.0 ) * impl::sourceToMeters;
			}
			break;
		}

		if ( limen::vector::isValid( skyCameraOrigin ) ) {
			int32_t skyLeafIdx = impl::findLeaf(context, skyCameraOrigin);
			bool first = true;

			context.skyArea = context.leafs[skyLeafIdx].area_flags & 0x01FF;

			for ( const auto& leaf : context.leafs ) {
				int16_t leafArea = leaf.area_flags & 0x01FF;

				if ( leafArea == context.skyArea ) {
					for ( int i = 0; i < leaf.numleaffaces; ++i ) {
						context.skyboxFaces.insert(context.leaffaces[leaf.firstleafface + i]);
					}
					for ( int k = 0; k < 3; ++k ) {
						const float low = leaf.mins[k], high = leaf.maxs[k];
						if ( first ) { context.skyMins[k] = low; context.skyMaxs[k] = high; }
						else { context.skyMins[k] = std::min( context.skyMins[k], low ); context.skyMaxs[k] = std::max( context.skyMaxs[k], high ); }
					}
					first = false;
				}
			}

			// anything in the sky's area belongs to the sky whatever its class, drawn by the sky's camera
			// static props are marked as read by readStaticProps; the rest here: overrides, dynamic props, brush entities by their model's centre
			auto inSky = [&]( const pod::Vector3f& position ) { return impl::inSkyArea( context, position ); };
			for ( auto& entity : context.nodeEntities ) {
				if ( entity.keys.empty() ) continue;
				const auto classname = entity.text( "classname" );
				if ( classname == "sky_camera" || classname == "worldspawn" ) continue;
				const auto model = entity.text( "model" );
				const auto originStr = entity.text( "origin" );
				if ( model.starts_with("*") ) {
					const int modelID = std::atoi( model.c_str() + 1 );
					if ( modelID <= 0 || modelID >= (int) context.models.size() ) continue;
					const auto& bounds = context.models[modelID];
					pod::Vector3f center = ( bounds.mins + bounds.maxs ) * 0.5f;
					if ( originStr != "" ) center += impl::triple( originStr );
					if ( inSky( center ) ) entity.skyboxed = true;
				} else if ( originStr != "" ) {
					if ( inSky( impl::triple( originStr ) ) ) entity.skyboxed = true;
				}
			}
		}
	}

	// a vmt's alpha mode: opaque by default since basealpha is often not opacity, $basealphaenvmapmask, $selfillum
	// $translucent blends, $alphatest cuts, $selfillum emits, $additive adds over the rest; liquids have their own
	int32_t alphaModeOf( const ext::valve::Vmt& vmt ) {
		int32_t mode = pod::Material::AlphaMode::OPAQUE;
		if ( vmt.number( "$translucent" ) == 1 ) mode = pod::Material::AlphaMode::BLEND;
		if ( vmt.number( "$alphatest" ) == 1 ) mode = pod::Material::AlphaMode::MASK;
		if ( vmt.number( "$selfillum" ) == 1 ) mode = pod::Material::AlphaMode::EMISSIVE;
		if ( vmt.number( "$additive" ) == 1 ) mode = pod::Material::AlphaMode::ADDITIVE;
		return mode;
	}

	// a brush model's faces by what draws them: the world, its 3d skybox, its water, and additive or translucent ones
	// those get a node of their own drawn forward: the deferred world adds nothing to what is behind it, nor lets it through
	void gatherModelFaces( limen::graph::ImportContext& import, impl::BspContext& context, int m, limen::stl::unordered_map<uint64_t, impl::Meshlet>& meshlets, limen::stl::unordered_map<uint64_t, impl::Meshlet>& skyboxMeshlets, limen::stl::unordered_map<int32_t, impl::Meshlet>& waterMeshlets, limen::stl::unordered_map<uint64_t, impl::Meshlet>& addedMeshlets, limen::stl::unordered_map<uint64_t, impl::Meshlet>* liquidMeshlets = NULL, limen::stl::unordered_map<uint64_t, impl::Meshlet>* grateMeshlets = NULL ) {
		const auto& model = context.models[m];
		const auto& graphModel = *import.model;
		// a grate brush's drawn faces (CONTENTS_GRATE, not solid: Test Chamber 16's grate before its turret): what is solid meets them, shots, sight
		// and a portal's shot go through (Source's MASK_SHOT_PORTAL has no CONTENTS_GRATE). A face is one when its middle is on a grate brush's
		// side and within all its sides
		limen::stl::vector<int32_t> grates;
		if ( grateMeshlets ) for ( size_t b = 0; b < context.brushes.size(); ++b ) {
			const int32_t contents = context.brushes[b].contents;
			if ( ( contents & 0x8 ) && !( contents & ( 0x1 | 0x2 | 0x4000 ) ) ) grates.emplace_back( (int32_t) b );
		}
		const auto grated = [&]( const impl::BspFace& face ) {
			if ( grates.empty() ) return false;
			pod::Vector3f middle = {};
			for ( int16_t e = 0; e < face.numedges; ++e ) {
				const int32_t edge = context.surfedges[face.firstedge + e];
				middle += context.vertices[edge >= 0 ? context.edges[edge].x : context.edges[-edge].y];
			}
			middle = middle / (float) face.numedges;
			for ( const int32_t b : grates ) {
				const auto& brush = context.brushes[b];
				if ( brush.firstside < 0 || brush.firstside + brush.numsides > (int32_t) context.brushsides.size() ) continue;
				// (on a side of it the face was made of: its texture's; an invisible grate flush against a wall's face is not that face)
				bool within = true, on = false;
				for ( int32_t k = 0; k < brush.numsides && within; ++k ) {
					const auto& side = context.brushsides[brush.firstside + k];
					if ( side.planenum >= context.planes.size() ) { within = false; break; }
					const auto& plane = context.planes[side.planenum];
					const float d = limen::vector::dot( plane.normal, middle ) - plane.dist;
					if ( d > 0.1f ) within = false;
					else if ( d > -0.1f && side.texinfo == face.texinfo ) on = true;
				}
				if ( within && on ) return true;
			}
			return false;
		};
		limen::stl::vector<int8_t> forward( m == 0 ? graphModel.materials.size() : 0, -1 ); // per material, read once; -1 not yet
		const auto added = [&]( size_t materialID ) {
			if ( materialID >= forward.size() ) return false;
			if ( forward[materialID] < 0 ) {
				const auto* vmt = context.vmtOf( graphModel.materials[materialID] );
				const int32_t mode = vmt ? impl::alphaModeOf( *vmt ) : (int32_t) pod::Material::AlphaMode::OPAQUE;
				forward[materialID] = mode == pod::Material::AlphaMode::ADDITIVE || mode == pod::Material::AlphaMode::BLEND;
			}
			return forward[materialID] == 1;
		};
		// a slime's surface (%compileslime: lightmapped, not warped as water's is; Portal's goo): drawn as it is, but the liquid under it is
		// gone into, not stood on
		limen::stl::vector<int8_t> slimy( forward.size(), -1 );
		const auto slime = [&]( size_t materialID ) {
			if ( materialID >= slimy.size() ) return false;
			if ( slimy[materialID] < 0 ) {
				const auto* vmt = context.vmtOf( graphModel.materials[materialID] );
				slimy[materialID] = vmt && vmt->number( "%compileslime" ) != 0;
			}
			return slimy[materialID] == 1;
		};
		for ( auto i = 0; i < model.numfaces; ++i ) {
			const auto faceID = model.firstface + i;
			const auto& face = context.faces[faceID];

			if ( face.numedges < 3 ) continue;
			if ( face.texinfo < 0 || face.texinfo >= context.texinfos.size() ) continue;

			int32_t texDataID = context.texinfos[face.texinfo].texData;
			if ( texDataID < 0 || texDataID >= context.texdatas.size() ) continue;

			size_t materialID = context.texdataToMaterial[texDataID];
			auto& matName = graphModel.materials[materialID];

			// deduce which group to use
			bool isSkybox = (m == 0 && context.skyboxFaces.count(faceID) > 0);
			if ( !isSkybox && m == 0 && context.skyArea != -1 ) {
				int32_t se0 = context.surfedges[face.firstedge];
				int32_t se1 = context.surfedges[face.firstedge + 1];
				int32_t se2 = context.surfedges[face.firstedge + 2];

				uint16_t v0 = se0 >= 0 ? context.edges[se0].x : context.edges[-se0].y;
				uint16_t v1 = se1 >= 0 ? context.edges[se1].x : context.edges[-se1].y;
				uint16_t v2 = se2 >= 0 ? context.edges[se2].x : context.edges[-se2].y;

				pod::Vector3f p0 = context.vertices[v0];
				pod::Vector3f p1 = context.vertices[v1];
				pod::Vector3f p2 = context.vertices[v2];

				pod::Vector3f normal = limen::vector::normalize(limen::vector::cross(p1 - p0, p2 - p0));
				pod::Vector3f testPos = p0 + normal * 2.0f;

				int32_t testLeafIdx = impl::findLeaf(context, testPos);
				if ( testLeafIdx >= 0 && testLeafIdx < context.leafs.size() ) {
					int16_t testArea = context.leafs[testLeafIdx].area_flags & 0x01FF;
					if ( testArea == context.skyArea ) {
						isSkybox = true;
					}
				}
			}

			const bool isWater = !isSkybox && m == 0 && face.dispinfo == -1 && ( context.texinfos[face.texinfo].flags & 0x8 ) != 0;
			const bool isLiquid = !isSkybox && !isWater && liquidMeshlets && slime( materialID );
			const bool isGrate = !isSkybox && !isWater && !isLiquid && grateMeshlets && grated( face );
			const bool isAdded = !isSkybox && !isWater && !isLiquid && !isGrate && added( materialID );

			// read brush
			uint64_t mletKey = ((uint64_t)faceID << 32) | (uint32_t)materialID;
			auto& meshlet = (isSkybox ? skyboxMeshlets[mletKey] : ( isWater ? waterMeshlets[materialID] : isLiquid ? (*liquidMeshlets)[mletKey] : isGrate ? (*grateMeshlets)[mletKey] : isAdded ? addedMeshlets[mletKey] : meshlets[mletKey] )); // skybox faces keyed by face too: lit by their lightmaps
			meshlet.primitive.instance.materialID = materialID;
			meshlet.primitive.instance.lightmapID = faceID; // preserve face index for atlasing

			if ( !context.cubemapIDs.empty() ) {
				int32_t pivotSurfEdge = context.surfedges[face.firstedge];
				uint16_t pivotVertID = pivotSurfEdge >= 0 ? context.edges[pivotSurfEdge].x : context.edges[-pivotSurfEdge].y;
				pod::Vector3f p0 = impl::convertPos( context.vertices[pivotVertID] );

				meshlet.primitive.instance.cubemapID = impl::findClosestCubemap( context, p0 );
			}

			if ( face.dispinfo != -1 ) {
				impl::buildDisplacement( context, meshlet, faceID );
				continue;
			}

			const auto edgeID = face.firstedge;
			int32_t pivotSurfEdge = context.surfedges[edgeID];
			uint16_t pivotVertID = pivotSurfEdge >= 0 ? context.edges[pivotSurfEdge].x : context.edges[-pivotSurfEdge].y;
			pod::Vector3f p0 = impl::convertPos( context.vertices[pivotVertID] );

			pod::Vector3f faceNormal = {0.0f, 0.0f, 0.0f};
			for ( int16_t i = 1; i < face.numedges - 1; ++i ) {
				int32_t se1 = context.surfedges[edgeID + i];
				int32_t se2 = context.surfedges[edgeID + i + 1];

				uint16_t v1 = se1 >= 0 ? context.edges[se1].x : context.edges[-se1].y;
				uint16_t v2 = se2 >= 0 ? context.edges[se2].x : context.edges[-se2].y;

				pod::Vector3f p1 = impl::convertPos( context.vertices[v1] );
				pod::Vector3f p2 = impl::convertPos( context.vertices[v2] );

				faceNormal += limen::vector::cross(p1 - p0, p2 - p0);
			}
			faceNormal = limen::vector::normalize(faceNormal);

			for ( int16_t i = 1; i < face.numedges - 1; ++i ) {
				int32_t se1 = context.surfedges[edgeID + i];
				int32_t se2 = context.surfedges[edgeID + i + 1];

				uint16_t v1 = se1 >= 0 ? context.edges[se1].x : context.edges[-se1].y;
				uint16_t v2 = se2 >= 0 ? context.edges[se2].x : context.edges[-se2].y;

				pod::Vector3f p1 = impl::convertPos( context.vertices[v1] );
				pod::Vector3f p2 = impl::convertPos( context.vertices[v2] );

				impl::addVertex( context, meshlet, pivotVertID, p0, faceNormal, faceID );
				impl::addVertex( context, meshlet, v1, p1, faceNormal, faceID );
				impl::addVertex( context, meshlet, v2, p2, faceNormal, faceID );
			}
		}
	}

	constexpr const char* TOGGLED = "|toggle:"; // a toggled brush's materials' and textures' suffix, before its name
	// the brush models each env_texturetoggle's target names (by its name: every brush of that name is toggled together)
	void findToggled( impl::BspContext& context ) {
		limen::stl::unordered_set<limen::stl::string> targets;
		for ( const auto& entity : context.nodeEntities ) if ( entity.text( "classname" ) == "env_texturetoggle" && !entity.text( "target" ).empty() ) targets.insert( limen::string::lowercase( entity.text( "target" ) ) );
		if ( targets.empty() ) return;
		for ( const auto& entity : context.nodeEntities ) {
			const auto name = limen::string::lowercase( entity.text( "targetname" ) ), model = entity.text( "model" );
			if ( name.empty() || !targets.count( name ) ) continue;
			// an overlay is toggled by the name its accessor gives it (Portal's floor lines to a door)
			if ( limen::string::lowercase( entity.text( "classname" ) ) == "info_overlay_accessor" && entity.has( "OverlayID" ) ) context.toggledOverlays[(int32_t) entity.number( "OverlayID", -1.0 )] = name;
			else if ( model.starts_with( "*" ) ) context.toggled[std::atoi( model.c_str() + 1 )] = name;
		}
	}
	uint32_t toggledMaterial( limen::graph::ImportContext& import, limen::graph::Resources& resources, uint32_t matID, const limen::stl::string& name );
	// a toggled overlay's material: a copy of its own for its toggle (toggledMaterial), as a toggled brush's; before the materials' images are read
	void toggleOverlays( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context ) {
		for ( size_t i = 0; i < context.overlays.size(); ++i ) {
			const auto& overlay = context.overlays[i];
			const auto found = context.toggledOverlays.find( overlay.id );
			if ( found == context.toggledOverlays.end() || overlay.texinfo < 0 || overlay.texinfo >= (int32_t) context.texinfos.size() ) continue;
			const int32_t texData = context.texinfos[overlay.texinfo].texData;
			if ( texData < 0 || texData >= (int32_t) context.texdataToMaterial.size() || context.texdataToMaterial[texData] < 0 ) continue;
			context.overlayMaterials[i] = impl::toggledMaterial( import, resources, (uint32_t) context.texdataToMaterial[texData], found->second );
		}
	}
	// what frames each texture toggle and material control shows: a toggle its target's own textures (toggledMaterials), a control its material's
	void describeTextureFrames( limen::graph::ImportContext& import, impl::BspContext& context ) {
		const auto& model = limen::graph::ownModel( import );
		const auto& animated = limen::graph::builderOf( import ).draft();
		limen::stl::vector<limen::graph::TextureAnimation> animations;
		limen::description::read( { &animated }, "textures.animated", animations );
		const auto framed = [&]( const limen::stl::string& texture ) { return std::any_of( animations.begin(), animations.end(), [&]( const auto& a ) { return a.texture == texture && a.frames.size() > 1; } ); };
		for ( size_t i = 0; i < context.nodeEntities.size() && i < import.model->nodes.size(); ++i ) {
			const auto& entity = context.nodeEntities[i];
			const auto classname = entity.text( "classname" );
			limen::stl::vector<limen::stl::string> textures;
			if ( classname == "env_texturetoggle" ) {
				const auto target = limen::string::lowercase( entity.text( "target" ) );
				const auto suffix = limen::stl::string( TOGGLED ) + target;
				for ( const auto& texture : model.textures ) if ( texture.ends_with( suffix ) && framed( texture ) ) textures.emplace_back( texture );
				// one on from its last is its first, as Source's ToggleTexture has it unless its material says `toggleShouldWrap` 0 (Portal's say
				// `toggleTextureShouldWrap`, which it does not read: its clock's countdown goes round)
				bool wrap = true;
				for ( const auto& [ modelID, name ] : context.toggled ) {
					if ( name != target || modelID < 0 || modelID >= (int) context.models.size() ) continue;
					const auto& brush = context.models[modelID];
					for ( int f = 0; f < brush.numfaces; ++f ) {
						const auto& face = context.faces[brush.firstface + f];
						if ( face.texinfo < 0 || face.texinfo >= (int) context.texinfos.size() ) continue;
						const int32_t texData = context.texinfos[face.texinfo].texData;
						if ( texData < 0 || texData >= (int) context.texdataToMaterial.size() || context.texdataToMaterial[texData] < 0 ) continue;
						auto material = import.model->materials[context.texdataToMaterial[texData]];
						if ( const auto bar = material.find( '|' ); bar != limen::stl::string::npos ) material = material.substr( 0, bar );
						if ( const auto* vmt = context.vmts.of( material ); vmt && vmt->has( "proxies/toggletexture/toggleshouldwrap" ) && vmt->number( "proxies/toggletexture/toggleshouldwrap", 1.0f ) == 0.0f ) wrap = false;
					}
				}
				limen::graph::builderOf( import, import.model->nodes[i] ).set( "textureFrame.wrap", wrap );
			} else if ( classname == "material_modify_control" && limen::string::lowercase( entity.text( "materialVar" ) ) == "$frame" ) {
				const auto material = limen::string::lowercase( entity.text( "materialName" ) );
				for ( const auto& texture : model.textures ) if ( limen::string::lowercase( texture ) == material && framed( texture ) ) textures.emplace_back( texture );
			} else continue;
			// (a control of a material its parent's model has not does nothing in Source either: Portal's signs' signage_numNN_frame)
			if ( textures.empty() ) LIMEN_MSG_INFO( "{} {}: no frames to show ({})", classname, entity.text( "targetname" ), classname == "env_texturetoggle" ? entity.text( "target" ) : entity.text( "materialName" ) );
			limen::graph::builderOf( import, import.model->nodes[i] ).set( "textureFrame.textures", textures );
		}
	}

	// a toggled brush's material: a copy named for its toggle, finished by toggledMaterials with a texture of its own playing the same frames
	uint32_t toggledMaterial( limen::graph::ImportContext& import, limen::graph::Resources& resources, uint32_t matID, const limen::stl::string& name ) {
		auto& model = limen::graph::ownModel( import );
		if ( matID >= model.materials.size() || model.materials[matID].starts_with( "tools/" ) || model.materials[matID].find( '|' ) != limen::stl::string::npos ) return matID;
		const auto copy = model.materials[matID] + TOGGLED + name;
		const auto found = std::find( model.materials.begin(), model.materials.end(), copy );
		if ( found != model.materials.end() ) return (uint32_t) std::distance( model.materials.begin(), found );
		model.materials.emplace_back( copy );
		return (uint32_t) model.materials.size() - 1;
	}
	// each toggled copy: its base's material over a texture of its own, its base's animation played on that one (what has none is the base's again)
	void toggledMaterials( limen::graph::ImportContext& import, limen::graph::Resources& resources, limen::stl::vector<limen::graph::TextureAnimation>& animations ) {
		auto& model = limen::graph::ownModel( import );
		auto& surfaces = limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial;
		const size_t count = model.materials.size();
		for ( size_t i = 0; i < count; ++i ) {
			const auto name = model.materials[i];
			const auto at = name.find( TOGGLED );
			if ( at == limen::stl::string::npos ) continue;
			const auto base = name.substr( 0, at ), suffix = name.substr( at );
			auto material = resources.materials[base];
			if ( auto found = surfaces.find( base ); found != surfaces.end() ) { const auto surface = found->second; surfaces[name] = surface; }
			if ( 0 <= material.indexAlbedo && material.indexAlbedo < (int32_t) model.textures.size() ) {
				const auto texture = model.textures[material.indexAlbedo];
				const auto animation = std::find_if( animations.begin(), animations.end(), [&]( const auto& a ) { return a.texture == texture; } );
				if ( animation != animations.end() ) {
					const auto own = texture + suffix;
					auto copy = *animation;
					copy.texture = own;
					material.indexAlbedo = (int32_t) model.textures.size();
					model.textures.emplace_back( own );
					resources.textures[own] = resources.textures[texture];
					animations.emplace_back( std::move( copy ) );
				}
			}
			resources.materials[name] = material;
		}
	}

	// the texture an import has of a name: its place among the model's textures, which is what a material names (not its image's: a VTF's frames are
	// images of their own, so the two lists part after one); -1 if none
	int32_t textureOf( limen::graph::ImportContext& import, const limen::stl::string& name ) {
		const auto& textures = limen::graph::ownModel( import ).textures;
		const auto found = std::find( textures.begin(), textures.end(), name );
		return found == textures.end() ? -1 : (int32_t) ( found - textures.begin() );
	}
	// a VTF a material names (materials/<name>.vtf) as a texture, read once an import and shared by every material that names it; -1 if it can't be read
	int32_t vtfTexture( limen::graph::ImportContext& import, limen::graph::Resources& resources, const limen::stl::string& name, limen::renderer::TextureKind kind = limen::renderer::TextureKind::FLAT ) {
		if ( resources.images.map.count( name ) > 0 ) return resources.images[name].data.pixels.empty() ? -1 : impl::textureOf( import, name );
		int32_t textureID = -1;
		impl::addMaterial( import, name, textureID );
		auto& image = resources.images[name];
		image.kind = kind;
		return ext::valve::loadVtf( image.data, FMT_FORMAT( "materials/{}.vtf", name ) ) ? textureID : -1;
	}
	// a self-shadowing bump map's texels (Source's $ssbump: how much light comes from each of three ways about the normal, bumpBasis) as a normal map's
	// (their ways summed) and an occlusion map's (their sum over a flat open texel's, the three ways' cosines' sqrt(3): less in what it shadows); false if
	// not 8-bit RGBA
	bool ssbumpMaps( const pod::Image& ssbump, pod::Image& normal, pod::Image& occlusion ) {
		const size_t count = (size_t) ssbump.size.x * ssbump.size.y;
		if ( ssbump.bpp != 32 || ssbump.channels != 4 || count == 0 || ssbump.pixels.size() < count * 4 ) return false;
		static const pod::Vector3f basis[3] = { { 0.81649658f, 0.0f, 0.57735027f }, { -0.40824829f, 0.70710678f, 0.57735027f }, { -0.40824829f, -0.70710678f, 0.57735027f } };
		limen::stl::vector<uint8_t> normals( count * 4 ), lets( count * 4 );
		const auto byte = []( float v ) { return (uint8_t) std::lround( std::clamp( v, 0.0f, 1.0f ) * 255.0f ); };
		double sum = 0.0;
		for ( size_t i = 0; i < count; ++i ) {
			const float x = ssbump.pixels[i * 4 + 0] / 255.0f, y = ssbump.pixels[i * 4 + 1] / 255.0f, z = ssbump.pixels[i * 4 + 2] / 255.0f;
			auto n = basis[0] * x + basis[1] * y + basis[2] * z;
			const float length = limen::vector::norm( n );
			n = length > 1.0e-6f ? n / length : pod::Vector3f{ 0, 0, 1 };
			normals[i * 4 + 0] = byte( n.x * 0.5f + 0.5f ); normals[i * 4 + 1] = byte( n.y * 0.5f + 0.5f ); normals[i * 4 + 2] = byte( n.z * 0.5f + 0.5f );
			normals[i * 4 + 3] = ssbump.pixels[i * 4 + 3]; // (its alpha, which $normalmapalphaenvmapmask makes its reflection's mask)
			const uint8_t open = byte( ( x + y + z ) / 1.7320508f );
			lets[i * 4 + 0] = lets[i * 4 + 1] = lets[i * 4 + 2] = open; lets[i * 4 + 3] = 255;
			sum += x + y + z;
		}
		limen::image::load( normal, normals, ssbump.size, 8, 4 );
		limen::image::load( occlusion, lets, ssbump.size, 8, 4 );
		LIMEN_MSG_DEBUG_IN( Asset, "ssbump {}: its texels' mean sum {:.3f}", ssbump.filename, sum / (double) count );
		return true;
	}
	// faces with no lightmap draw full bright, e.g. cs_office ceiling light covers: a copy of their material, `<material>|fullbright`,
	// finished by fullbrightMaterials once the vmts are read, after the faces
	constexpr const char* FULLBRIGHT = "|fullbright";
	uint32_t fullbrightMaterial( limen::graph::ImportContext& import, limen::graph::Resources& resources, uint32_t matID ) {
		auto& model = limen::graph::ownModel( import );
		if ( matID >= model.materials.size() || model.materials[matID].starts_with( "tools/" ) ) return matID;
		const auto name = model.materials[matID] + FULLBRIGHT;
		const auto found = std::find( model.materials.begin(), model.materials.end(), name );
		if ( found != model.materials.end() ) return (uint32_t) std::distance( model.materials.begin(), found );
		model.materials.emplace_back( name );
		resources.materials[name] = resources.materials[model.materials[matID]];
		return (uint32_t) model.materials.size() - 1;
	}
	void fullbrightMaterials( limen::graph::ImportContext& import, limen::graph::Resources& resources ) {
		auto& surfaces = limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial;
		for ( const auto& name : import.model->materials ) {
			if ( !name.ends_with( FULLBRIGHT ) ) continue;
			const auto base = name.substr( 0, name.size() - limen::stl::string( FULLBRIGHT ).size() );
			auto material = resources.materials[base];
			if ( auto found = surfaces.find( base ); found != surfaces.end() ) { const auto surface = found->second; surfaces[name] = surface; } // same footstep surface
			// additive materials stay as they are; a translucent one stays translucent, unlit (its colour over what is behind, by its alpha, as Source blends it)
			if ( material.modeAlpha == pod::Material::AlphaMode::BLEND ) material.flags |= pod::Material::Flags::UNLIT;
			else if ( material.modeAlpha != pod::Material::AlphaMode::ADDITIVE ) {
				material.colorEmissive = { 1.0f, 1.0f, 1.0f, 1.0f };
				material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
			}
			resources.materials[name] = material;
		}
	}

	// the world cut along the map's own vis: each face goes to its leaf's cluster, vvis' leaf groups the pvs is of
	// touching clusters merge into chunks of about `triangles`, at most `metres` wide, `valve.chunks`, never across an area:
	// areas are what func_areaportals part. a face in no cluster goes to the nearest chunk; empty when the map has no pvs
	struct Chunks {
		limen::stl::unordered_map<uint32_t, uint32_t> ofFace; // a face's chunk
		limen::stl::vector<limen::stl::vector<int32_t>> clusters; // a chunk's
	};
	Chunks chunksOf( limen::graph::ImportContext& import, const impl::BspContext& context, const limen::stl::vector<impl::Meshlet>& mlets ) {
		Chunks chunks;
		if ( context.visibility.size() < 8 || context.leafs.empty() ) return chunks;
		const int32_t clusters = *(const int32_t*) context.visibility.data();
		if ( clusters <= 0 ) return chunks;
		const auto asked = limen::graph::importerSettings<ext::valve::Import>( import );
		const size_t triangles = asked.chunkTriangles;
		const float metres = asked.chunkMetres;

		struct Cluster { int32_t area = -1; pod::Vector3f lo = {}, hi = {}; bool any = false; size_t triangles = 0; int32_t chunk = -1; };
		limen::stl::vector<Cluster> all( clusters );
		limen::stl::unordered_map<uint32_t, int32_t> clusterOf; // a face's
		for ( const auto& leaf : context.leafs ) {
			if ( leaf.cluster < 0 || leaf.cluster >= clusters ) continue;
			auto& cluster = all[leaf.cluster];
			const pod::Vector3f lo = { (float) leaf.mins[0], (float) leaf.mins[1], (float) leaf.mins[2] }, hi = { (float) leaf.maxs[0], (float) leaf.maxs[1], (float) leaf.maxs[2] };
			cluster.lo = cluster.any ? limen::vector::min( cluster.lo, lo ) : lo;
			cluster.hi = cluster.any ? limen::vector::max( cluster.hi, hi ) : hi;
			if ( cluster.area < 0 ) cluster.area = leaf.area_flags & 0x01FF;
			cluster.any = true;
			for ( uint32_t i = 0; i < leaf.numleaffaces && leaf.firstleafface + i < context.leaffaces.size(); ++i ) clusterOf.emplace( context.leaffaces[leaf.firstleafface + i], leaf.cluster );
		}
		for ( const auto& mlet : mlets ) {
			auto found = clusterOf.find( (uint32_t) mlet.primitive.instance.lightmapID );
			if ( found != clusterOf.end() ) all[found->second].triangles += mlet.indices.size() / 3;
		}
		// boxes in map units: touching is within one
		const auto touch = []( const Cluster& a, const Cluster& b ) {
			return a.lo.x <= b.hi.x + 1 && b.lo.x <= a.hi.x + 1 && a.lo.y <= b.hi.y + 1 && b.lo.y <= a.hi.y + 1 && a.lo.z <= b.hi.z + 1 && b.lo.z <= a.hi.z + 1;
		};
		const float units = metres / impl::sourceToMeters;
		limen::stl::vector<int32_t> order;
		for ( int32_t c = 0; c < clusters; ++c ) if ( all[c].any ) order.push_back( c );
		std::sort( order.begin(), order.end(), [&]( int32_t a, int32_t b ) {
			if ( all[a].area != all[b].area ) return all[a].area < all[b].area;
			if ( all[a].lo.x != all[b].lo.x ) return all[a].lo.x < all[b].lo.x;
			return all[a].lo.y < all[b].lo.y;
		});
		for ( int32_t seed : order ) {
			if ( all[seed].chunk >= 0 ) continue;
			const int32_t chunk = (int32_t) chunks.clusters.size();
			auto& members = chunks.clusters.emplace_back();
			pod::Vector3f lo = all[seed].lo, hi = all[seed].hi;
			size_t count = all[seed].triangles;
			all[seed].chunk = chunk; members.push_back( seed );
			// grown from the seed by what touches its members
			for ( size_t next = 0; next < members.size(); ++next ) {
				const auto& from = all[members[next]];
				for ( int32_t c : order ) {
					auto& other = all[c];
					if ( other.chunk >= 0 || other.area != all[seed].area || !touch( from, other ) ) continue;
					const pod::Vector3f wider = limen::vector::max( hi, other.hi ) - limen::vector::min( lo, other.lo );
					if ( count + other.triangles > triangles && count > 0 ) continue;
					if ( std::max( wider.x, wider.y ) > units ) continue;
					other.chunk = chunk; members.push_back( c );
					lo = limen::vector::min( lo, other.lo ); hi = limen::vector::max( hi, other.hi ); count += other.triangles;
				}
			}
		}
		// each face's chunk; a face in no cluster takes the chunk whose centre is nearest
		limen::stl::vector<pod::Vector3f> middles( chunks.clusters.size() );
		for ( size_t chunk = 0; chunk < chunks.clusters.size(); ++chunk ) {
			pod::Vector3f sum = {};
			for ( int32_t c : chunks.clusters[chunk] ) sum += ( all[c].lo + all[c].hi ) * 0.5f;
			middles[chunk] = impl::convertPos( sum / (float) chunks.clusters[chunk].size() );
		}
		size_t strays = 0;
		for ( const auto& mlet : mlets ) {
			const uint32_t face = (uint32_t) mlet.primitive.instance.lightmapID;
			if ( chunks.ofFace.count( face ) ) continue;
			auto found = clusterOf.find( face );
			if ( found != clusterOf.end() && all[found->second].chunk >= 0 ) { chunks.ofFace[face] = (uint32_t) all[found->second].chunk; continue; }
			const pod::Vector3f at = mlet.primitive.instance.bounds.center;
			uint32_t nearest = 0; float best = std::numeric_limits<float>::max();
			for ( size_t chunk = 0; chunk < middles.size(); ++chunk ) {
				const float away = limen::vector::distanceSquared( middles[chunk], at );
				if ( away < best ) { best = away; nearest = (uint32_t) chunk; }
			}
			chunks.ofFace[face] = nearest;
			++strays;
		}
		LIMEN_MSG_INFO( "World: {} chunks of {} clusters (about {} triangles, {} m at most, an area each), {} faces in no cluster", chunks.clusters.size(), order.size(), triangles, metres, strays );
		return chunks;
	}

	void compileWorldModel( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, const impl::Lightmaps& faceLightmaps, limen::stl::unordered_map<uint64_t, impl::Meshlet>& meshlets, limen::Mesh& mesh, limen::stl::vector<pod::Primitive>& primitives ) {
		auto& layers = limen::graph::ofHolder<pod::LightLayers>( import );
		limen::meshgrid::Grid grid;
		grid.divisions = {8, 1, 8};
		auto mlets = limen::stl::values( meshlets );

		for ( size_t i = 0; i < mlets.size(); ++i ) {
			auto& mlet = mlets[i];
			mlet.primitive.drawCommand.indices = mlet.indices.size();
			mlet.primitive.drawCommand.vertices = mlet.vertices.size();
			mlet.primitive.instance.primitiveID = (uint32_t)i;
			mlet.primitive.instance.bounds = limen::mesh::bounds( mlet.vertices );

			limen::mesh::tangents( mlet.vertices, mlet.indices );
		}

		// by the map's own chunks of clusters, else a grid when it has no pvs
		const auto chunks = impl::chunksOf( import, context, mlets );
		limen::stl::vector<impl::Meshlet> partitioned;
		if ( !chunks.clusters.empty() ) {
			for ( auto& mlet : mlets ) {
				auto found = chunks.ofFace.find( (uint32_t) mlet.primitive.instance.lightmapID );
				mlet.primitive.instance.auxID = found != chunks.ofFace.end() ? found->second : 0;
				partitioned.emplace_back( std::move( mlet ) );
			}
			limen::stl::vector<limen::stl::vector<int64_t>> chunkClusters( chunks.clusters.size() );
			for ( size_t chunk = 0; chunk < chunks.clusters.size(); ++chunk ) for ( int32_t cluster : chunks.clusters[chunk] ) chunkClusters[chunk].emplace_back( cluster );
			limen::graph::builderOf( import ).set( "regions.chunks", chunkClusters );
		} else partitioned = limen::meshgrid::partition( grid, mlets, EPS, true, true );

		limen::stl::unordered_map<size_t, limen::stl::vector<impl::Meshlet>> nodeGroups;
		for ( auto& slice : partitioned ) {
			nodeGroups[slice.primitive.instance.auxID].emplace_back(std::move(slice));
		}

		limen::stl::vector<impl::Meshlet> finalPartitioned;

		auto& model = limen::graph::ownModel( import );
		for ( auto& [nodeID, slices] : nodeGroups ) {
			limen::stl::unordered_set<uint32_t> uniqueFaces;
			for ( const auto& slice : slices ) {
				if ( slice.primitive.instance.lightmapID != -1 ) {
					uniqueFaces.insert(slice.primitive.instance.lightmapID);
				}
			}

			pod::Atlas nodeAtlas;
			for ( uint32_t faceID : uniqueFaces ) {
				auto it = faceLightmaps.find(faceID);
				if ( it != faceLightmaps.end() ) {
					limen::atlas::add( nodeAtlas, impl::lightmapAt( it->second, layers ), it->second.hash );
				}
			}

			int32_t textureID = -1;
			if ( !nodeAtlas.tiles.empty() ) {
				auto imageID = model.images.size();
				textureID = (int32_t)model.textures.size();

				auto lightmapKey = FMT_FORMAT("lightmap.node_{}", nodeID);

				limen::atlas::generate(nodeAtlas, 1);
				auto& imageKey = model.images.emplace_back(lightmapKey);
				auto& textureKey = model.textures.emplace_back(lightmapKey);

				resources.images[imageKey].data = limen::atlas::get( nodeAtlas );
				resources.textures[textureKey].index = imageID;
				impl::recordLightLayers( layers, imageKey, nodeAtlas, faceLightmaps, uniqueFaces );
				resources.images[lightmapKey].lightmap = true;
			}

			limen::stl::unordered_map<uint64_t, impl::Meshlet> mergedMeshlets;

			for ( auto& slice : slices ) {
				uint32_t matID = slice.primitive.instance.materialID;
				uint32_t faceID = slice.primitive.instance.lightmapID;

				// a face with no game lightmap is not in the atlas, lit as if it has none
				const bool lit = textureID != -1 && faceLightmaps.find( faceID ) != faceLightmaps.end();
				if ( !lit && !context.lighting.empty() ) matID = impl::fullbrightMaterial( import, resources, matID );
				// faces of a material merge by their env_cubemap, which they keep
				const int32_t cubemapID = slice.primitive.instance.cubemapID;
				auto& merged = mergedMeshlets[impl::mergeKey( matID, lit, cubemapID )];
				merged.primitive.instance.materialID = matID;
				merged.primitive.instance.lightmapID = lit ? textureID : -1;
				merged.primitive.instance.cubemapID = cubemapID;
				merged.primitive.instance.auxID = nodeID;

				uint32_t vertOffset = (uint32_t)merged.vertices.size();
				for ( auto idx : slice.indices ) {
					merged.indices.emplace_back(idx + vertOffset);
				}

				for ( auto& vert : slice.vertices ) {
					auto lmIt = faceLightmaps.find(faceID);
					if ( lmIt != faceLightmaps.end() ) {
						vert.st = limen::atlas::mapUv(nodeAtlas, vert.st, lmIt->second.hash);
					}
					merged.vertices.emplace_back(std::move(vert));
				}
			}

			for ( auto& [_, merged] : mergedMeshlets ) {
				finalPartitioned.emplace_back(std::move(merged));
			}
		}

		size_t primitiveID = 0;
		for ( auto& mlet : finalPartitioned ) {
			mlet.primitive.drawCommand.indices = mlet.indices.size();
			mlet.primitive.drawCommand.vertices = mlet.vertices.size();
			mlet.primitive.instance.primitiveID = primitiveID++;
			mlet.primitive.instance.bounds = limen::mesh::bounds( mlet.vertices );

			limen::mesh::tangents( mlet.vertices, mlet.indices );
		}

		mesh.compile( finalPartitioned, primitives );
	}

	void compileBrushModel( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, const limen::stl::string& lightmapKey, const impl::Lightmaps& faceLightmaps, limen::stl::unordered_map<uint64_t, impl::Meshlet>& meshlets, limen::Mesh& mesh, limen::stl::vector<pod::Primitive>& primitives ) {
		auto& layers = limen::graph::ofHolder<pod::LightLayers>( import );
		limen::stl::unordered_set<uint32_t> uniqueFaces;
		for ( const auto& [_, mlet] : meshlets ) {
			if ( mlet.primitive.instance.lightmapID != -1 ) {
				uniqueFaces.insert(mlet.primitive.instance.lightmapID);
			}
		}

		pod::Atlas modelAtlas;
		for ( uint32_t faceID : uniqueFaces ) {
			auto it = faceLightmaps.find(faceID);
			if ( it != faceLightmaps.end() ) {
				limen::atlas::add( modelAtlas, impl::lightmapAt( it->second, layers ), it->second.hash );
			}
		}

		int32_t textureID = -1;
		if ( !modelAtlas.tiles.empty() ) {
			auto& model = limen::graph::ownModel( import );
			auto imageID = model.images.size();
			textureID = (int32_t)model.textures.size();

			limen::atlas::generate(modelAtlas, 1);
			auto& imageKey = model.images.emplace_back(lightmapKey);
			auto& textureKey = model.textures.emplace_back(lightmapKey);

			resources.images[imageKey].data = limen::atlas::get( modelAtlas );
			resources.textures[textureKey].index = imageID;
			impl::recordLightLayers( layers, imageKey, modelAtlas, faceLightmaps, uniqueFaces );
			resources.images[lightmapKey].lightmap = true;
		}

		limen::stl::unordered_map<uint64_t, impl::Meshlet> mergedMeshlets;
		for ( auto& [_, mlet] : meshlets ) {
			uint32_t matID = mlet.primitive.instance.materialID;
			uint32_t faceID = mlet.primitive.instance.lightmapID;

			const bool lit = textureID != -1 && faceLightmaps.find( faceID ) != faceLightmaps.end(); // see compileWorldModel
			if ( !lit && !context.lighting.empty() ) matID = impl::fullbrightMaterial( import, resources, matID );
			if ( const auto toggled = context.toggled.find( context.compiling ); toggled != context.toggled.end() ) matID = impl::toggledMaterial( import, resources, matID, toggled->second );
			const int32_t cubemapID = mlet.primitive.instance.cubemapID;
			auto& merged = mergedMeshlets[impl::mergeKey( matID, lit, cubemapID )];
			merged.primitive.instance.materialID = matID;
			merged.primitive.instance.lightmapID = lit ? textureID : -1;
			merged.primitive.instance.cubemapID = cubemapID;

			uint32_t vertOffset = (uint32_t)merged.vertices.size();
			for ( auto idx : mlet.indices ) {
				merged.indices.emplace_back(idx + vertOffset);
			}

			for ( auto& vert : mlet.vertices ) {
				auto lmIt = faceLightmaps.find(faceID);
				if ( lmIt != faceLightmaps.end() ) {
					vert.st = limen::atlas::mapUv(modelAtlas, vert.st, lmIt->second.hash);
				}
				merged.vertices.emplace_back(std::move(vert));
			}
		}

		size_t primitiveID = 0;
		for ( auto& [_, merged] : mergedMeshlets ) {
			merged.primitive.instance.bounds = limen::mesh::bounds( merged.vertices );
			merged.primitive.instance.bounds.center = ( merged.primitive.instance.bounds.max + merged.primitive.instance.bounds.min ) * 0.5f;
			merged.primitive.instance.bounds.extent = limen::vector::abs( merged.primitive.instance.bounds.max - merged.primitive.instance.bounds.min ) * 0.5f;

			merged.primitive.instance.primitiveID = primitiveID++;
			merged.primitive.drawCommand.indices = merged.indices.size();
			merged.primitive.drawCommand.vertices = merged.vertices.size();
			limen::mesh::tangents( merged.vertices, merged.indices );
		}

		mesh.compile( mergedMeshlets, primitives );
	}

	// the 3d skybox's faces, lit by an atlas of their lightmaps like a brush model
	void compileSkybox( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, int m, const impl::Lightmaps& faceLightmaps, limen::stl::unordered_map<uint64_t, impl::Meshlet>& skyboxMeshlets ) {
		auto& model = limen::graph::ownModel( import );
		auto meshName = FMT_FORMAT("model_{}_skybox", m);
		model.meshes.emplace_back(meshName);

		auto& mesh = resources.meshes[meshName];
		auto& primitives = resources.primitives[meshName];
		impl::compileBrushModel( import, resources, context, FMT_FORMAT( "lightmap.model_{}_skybox", m ), faceLightmaps, skyboxMeshlets, mesh, primitives );

		// create a skybox node for this
		auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		node.mesh = (int32_t)(model.meshes.size() - 1);
		model.root.children.emplace_back(nodeID);
		auto& builder = limen::graph::builderOf( import, node ).name( "skybox" );
		if ( const auto& fog = context.skyFog; fog.enabled ) builder.set( "fog.enabled", true ).set( "fog.color", fog.color ).set( "fog.start", fog.start ).set( "fog.end", fog.end );
	}

	// the world's additive and translucent faces (`added`), lit by an atlas of their lightmaps like a brush model, as solid as the rest of the world;
	// its grates' (`grate`), alike, a grate to what meets them (pod::Collider::CATEGORY_GRATE); or its slimes' surfaces (`liquid`), lit alike, a
	// liquid's (compileWaterVolumes) top, not solid
	void compileAdded( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, const impl::Lightmaps& faceLightmaps, limen::stl::unordered_map<uint64_t, impl::Meshlet>& addedMeshlets, const char* kind = "added" ) {
		auto& model = limen::graph::ownModel( import );
		const limen::stl::string meshName = FMT_FORMAT( "model_0_{}", kind );
		const bool solid = limen::stl::string( kind ) != "liquid";
		model.meshes.emplace_back( meshName );
		auto& mesh = resources.meshes[meshName];
		auto& primitives = resources.primitives[meshName];
		impl::compileBrushModel( import, resources, context, "lightmap." + meshName, faceLightmaps, addedMeshlets, mesh, primitives );
		LIMEN_MSG_DEBUG_IN( Asset, "{} draws of the world are {}", primitives.size(), !solid ? "a slime's surface, not solid" : limen::stl::string( kind ) == "grate" ? "a grate's" : "additive or translucent, drawn forward" );
		const auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		node.mesh = (int32_t) ( model.meshes.size() - 1 );
		auto& builder = limen::graph::builderOf( import, node ).name( FMT_FORMAT( "worldspawn_{}", kind ) );
		if ( solid ) builder.set( "physics.type", "mesh" ).set( "physics.category", limen::stl::string( kind ) == "grate" ? "grate" : "static" );
		model.root.children.emplace_back( nodeID );
	}

	// the world's brushes that draw nothing (each side a tool's texture or no face: Portal's grates over its light trenches, invisible walls, clips) as
	// bodies of their own, unseen: a solid one met by everything, a grate (CONTENTS_GRATE) by what is solid but not by shots, sight nor a portal's shot,
	// a player clip by characters alone. A side's face is its plane cut by the brush's other planes (Source's base winding, chopped)
	void compileInvisible( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, const impl::Lightmaps& faceLightmaps ) {
		if ( context.models.empty() || context.brushsides.empty() || context.nodes.empty() ) return;
		auto& model = limen::graph::ownModel( import );
		// the world's own brushes: model 0's leaves'
		limen::stl::vector<uint8_t> world( context.brushes.size(), 0 );
		limen::stl::vector<int32_t> stack = { context.models[0].headnode };
		while ( !stack.empty() && stack.size() < 65536 ) {
			const int32_t node = stack.back(); stack.pop_back();
			if ( node < 0 ) {
				const int32_t leaf = -node - 1;
				if ( leaf < 0 || leaf >= (int32_t) context.leafs.size() ) continue;
				const auto& l = context.leafs[leaf];
				for ( uint32_t i = 0; i < l.numleafbrushes; ++i ) {
					const uint32_t at = l.firstleafbrush + i;
					if ( at < context.leafbrushes.size() && context.leafbrushes[at] < world.size() ) world[context.leafbrushes[at]] = 1;
				}
				continue;
			}
			if ( node >= (int32_t) context.nodes.size() ) continue;
			stack.emplace_back( context.nodes[node].children[0] );
			stack.emplace_back( context.nodes[node].children[1] );
		}
		// a side's material: none, or a tool's (nodraw, invisible, clips, the sky's), draws nothing
		const auto materialOf = [&]( const impl::BspBrushSide& side ) -> int32_t {
			if ( side.texinfo < 0 || side.texinfo >= (int32_t) context.texinfos.size() ) return -1;
			const int32_t data = context.texinfos[side.texinfo].texData;
			return data >= 0 && data < (int32_t) context.texdataToMaterial.size() ? context.texdataToMaterial[data] : -1;
		};
		const auto drawsNothing = [&]( const impl::BspBrushSide& side ) {
			if ( side.texinfo < 0 || side.texinfo >= (int32_t) context.texinfos.size() ) return true;
			if ( context.texinfos[side.texinfo].flags & ( 0x80 | 0x100 | 0x200 ) ) return true; // SURF_NODRAW, SURF_HINT, SURF_SKIP
			const int32_t material = materialOf( side );
			return material < 0 || material >= (int32_t) model.materials.size() || model.materials[material].starts_with( "tools/" );
		};
		// the tool material a kind of brush with no texture is drawn (not drawn) with
		int32_t tools[3] = { -1, -1, -1 };
		const auto toolOf = [&]( int kind ) -> int32_t {
			if ( tools[kind] >= 0 ) return tools[kind];
			const limen::stl::string name = kind == 2 ? "tools/toolsplayerclip" : "tools/toolsnodraw";
			const auto found = std::find( model.materials.begin(), model.materials.end(), name );
			int32_t textureID = -1;
			return tools[kind] = found != model.materials.end() ? (int32_t) std::distance( model.materials.begin(), found ) : (int32_t) impl::addMaterial( import, name, textureID );
		};
		// what it is: 0 solid, 1 a grate, 2 a player clip; -1 none of them (water, monster clips, areaportals)
		const auto kindOf = []( int32_t contents ) {
			if ( contents & ( 0x1 | 0x2 | 0x4000 ) ) return 0; // CONTENTS_SOLID, WINDOW, MOVEABLE
			if ( contents & 0x8 ) return 1; // CONTENTS_GRATE
			if ( contents & 0x10000 ) return 2; // CONTENTS_PLAYERCLIP
			return -1;
		};
		limen::stl::unordered_map<uint64_t, impl::Meshlet> meshlets[3];
		for ( size_t b = 0; b < context.brushes.size(); ++b ) {
			if ( !world[b] ) continue;
			const auto& brush = context.brushes[b];
			if ( brush.firstside < 0 || brush.numsides <= 0 || brush.firstside + brush.numsides > (int32_t) context.brushsides.size() ) continue;
			const int kind = kindOf( brush.contents );
			if ( kind < 0 ) continue;
			bool unseen = true;
			int32_t material = -1;
			for ( int32_t k = 0; k < brush.numsides && unseen; ++k ) {
				const auto& side = context.brushsides[brush.firstside + k];
				if ( side.bevel & 0xFF ) continue;
				unseen = drawsNothing( side );
				if ( material < 0 ) material = materialOf( side );
			}
			if ( !unseen ) continue;
			// (a clip's sides often have no texture at all: d1_trainstation_03's window clips, that keep the player in where a TV is thrown out; a tool's)
			if ( material < 0 ) material = toolOf( kind );
			auto& meshlet = meshlets[kind][(uint64_t) material];
			meshlet.primitive.instance.materialID = (uint32_t) material;
			meshlet.primitive.instance.lightmapID = -1;
			meshlet.primitive.instance.cubemapID = -1;
			for ( int32_t k = 0; k < brush.numsides; ++k ) {
				const auto& side = context.brushsides[brush.firstside + k];
				if ( ( side.bevel & 0xFF ) || side.planenum >= context.planes.size() ) continue;
				const auto& plane = context.planes[side.planenum];
				// a square as wide as any map on its plane, its corners about the plane's point nearest the origin
				const pod::Vector3f n = plane.normal;
				const int major = std::fabs( n.x ) >= std::fabs( n.y ) && std::fabs( n.x ) >= std::fabs( n.z ) ? 0 : std::fabs( n.y ) >= std::fabs( n.z ) ? 1 : 2;
				pod::Vector3f up = major == 2 ? pod::Vector3f{ 1, 0, 0 } : pod::Vector3f{ 0, 0, 1 };
				up = limen::vector::normalize( up - n * limen::vector::dot( up, n ) ) * 65536.0f;
				const auto right = limen::vector::cross( up, n );
				const auto at = n * plane.dist;
				limen::stl::vector<pod::Vector3f> points = { at - right + up, at + right + up, at + right - up, at - right - up };
				// cut by every other plane of it, what is behind each kept
				for ( int32_t j = 0; j < brush.numsides && points.size() >= 3; ++j ) {
					if ( j == k ) continue;
					const auto& other = context.brushsides[brush.firstside + j];
					if ( other.planenum >= context.planes.size() ) continue;
					const auto& cut = context.planes[other.planenum];
					limen::stl::vector<pod::Vector3f> kept;
					for ( size_t i = 0; i < points.size(); ++i ) {
						const auto& a = points[i]; const auto& c = points[( i + 1 ) % points.size()];
						const float da = limen::vector::dot( cut.normal, a ) - cut.dist, dc = limen::vector::dot( cut.normal, c ) - cut.dist;
						if ( da <= 0.01f ) kept.emplace_back( a );
						if ( ( da > 0.01f ) != ( dc > 0.01f ) ) kept.emplace_back( a + ( c - a ) * ( da / ( da - dc ) ) );
					}
					points.swap( kept );
				}
				if ( points.size() < 3 ) continue;
				// its triangles as a fan, wound to face out in the engine's axes (which turn the hand of Source's)
				const auto normal = limen::vector::normalize( impl::convertPos( n, 1.0f ) );
				limen::stl::vector<pod::Vector3f> engine;
				for ( const auto& point : points ) engine.emplace_back( impl::convertPos( point ) );
				const bool flip = limen::vector::dot( limen::vector::cross( engine[1] - engine[0], engine[2] - engine[0] ), normal ) < 0.0f;
				for ( size_t i = 1; i + 1 < engine.size(); ++i ) {
					const pod::Vector3f triangle[3] = { engine[0], flip ? engine[i + 1] : engine[i], flip ? engine[i] : engine[i + 1] };
					for ( const auto& position : triangle ) {
						auto& bounds = meshlet.primitive.instance.bounds;
						if ( meshlet.vertices.empty() ) bounds.min = bounds.max = position;
						else { bounds.min = limen::vector::min( bounds.min, position ); bounds.max = limen::vector::max( bounds.max, position ); }
						meshlet.indices.emplace_back( (uint32_t) meshlet.vertices.size() );
						auto& v = meshlet.vertices.emplace_back();
						v.position = position;
						v.color = { 255, 255, 255, 255 };
						v.normal = normal;
						v.tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
					}
				}
			}
		}
		static const char* names[3] = { "worldspawn_invisible", "worldspawn_grates", "worldspawn_clips" };
		static const char* categories[3] = { "static", "grate", "clip" };
		for ( int kind = 0; kind < 3; ++kind ) {
			if ( meshlets[kind].empty() ) continue;
			const auto meshName = FMT_FORMAT( "model_0_{}", names[kind] + 11 );
			model.meshes.emplace_back( meshName );
			auto& mesh = resources.meshes[meshName];
			auto& primitives = resources.primitives[meshName];
			impl::compileBrushModel( import, resources, context, "lightmap." + meshName, faceLightmaps, meshlets[kind], mesh, primitives );
			const auto nodeID = model.nodes.size();
			auto& node = model.nodes.emplace_back();
			node.mesh = (int32_t) ( model.meshes.size() - 1 );
			auto& builder = limen::graph::builderOf( import, node );
			builder.name( names[kind] ).set( "physics.type", "mesh" ).set( "physics.mass", 0.0f ).set( "physics.category", limen::stl::string( categories[kind] ) );
			if ( kind == 2 ) builder.set( "physics.mask", limen::stl::string( "clip" ) );
			model.root.children.emplace_back( nodeID );
			LIMEN_MSG_DEBUG_IN( Asset, "the world's {} brushes that draw nothing: {} draws", categories[kind], primitives.size() );
		}
	}

	void compileWater( limen::graph::ImportContext& import, limen::graph::Resources& resources, int m, limen::stl::unordered_map<int32_t, impl::Meshlet>& waterMeshlets ) {
		auto& model = limen::graph::ownModel( import );
		auto meshName = FMT_FORMAT("model_{}_water", m);
		model.meshes.emplace_back(meshName);

		auto& mesh = resources.meshes[meshName];
		auto& primitives = resources.primitives[meshName];

		size_t primitiveID = 0;
		for ( auto& [_, mlet] : waterMeshlets ) {
			mlet.primitive.instance.lightmapID = -1;
			mlet.primitive.instance.bounds = limen::mesh::bounds( mlet.vertices );
			mlet.primitive.instance.bounds.center = ( mlet.primitive.instance.bounds.max + mlet.primitive.instance.bounds.min ) * 0.5f;
			mlet.primitive.instance.bounds.extent = limen::vector::abs( mlet.primitive.instance.bounds.max - mlet.primitive.instance.bounds.min ) * 0.5f;

			mlet.primitive.instance.primitiveID = primitiveID++;
			mlet.primitive.drawCommand.indices = mlet.indices.size();
			mlet.primitive.drawCommand.vertices = mlet.vertices.size();
			limen::mesh::tangents( mlet.vertices, mlet.indices );
		}

		mesh.compile( waterMeshlets, primitives );

		auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		node.mesh = (int32_t)(model.meshes.size() - 1);
		limen::graph::builderOf( import, node ).name( "water" ).set( "graph.shaders.fragment", ::valveSettings.water );
		model.root.children.emplace_back(nodeID);
	}

	// the world's water as pod::Medium volumes: leaves with CONTENTS_WATER or slime, by box and LUMP_LEAFWATERDATA surface height
	// adjacent leaves with the same surface merge into one box, a lake is a grid of them
	void compileWaterVolumes( limen::graph::ImportContext& import, impl::BspContext& context ) {
		struct Box : pod::AABB { float surface; };
		limen::stl::vector<Box> boxes;
		for ( const auto& leaf : context.leafs ) {
			if ( ( leaf.contents & 0x30 ) == 0 ) continue; // CONTENTS_WATER 0x20, CONTENTS_SLIME 0x10
			if ( leaf.leafWaterDataID < 0 || leaf.leafWaterDataID >= (int) context.leafWaterData.size() ) continue;
			const auto& data = context.leafWaterData[leaf.leafWaterDataID];
			const auto a = impl::convertPos( pod::Vector3f{ float( leaf.mins[0] ), float( leaf.mins[1] ), float( leaf.mins[2] ) } );
			const auto b = impl::convertPos( pod::Vector3f{ float( leaf.maxs[0] ), float( leaf.maxs[1] ), float( leaf.maxs[2] ) } );
			Box box = { { limen::vector::min( a, b ), limen::vector::max( a, b ) }, data.surfaceZ * impl::sourceToMeters };
			if ( box.max.x <= box.min.x || box.max.z <= box.min.z ) continue;
			boxes.emplace_back( box );
		}
		if ( boxes.empty() ) return;
		const float eps = 0.01f;
		bool merged = true;
		while ( merged ) {
			merged = false;
			for ( size_t i = 0; i < boxes.size() && !merged; ++i ) for ( size_t j = i + 1; j < boxes.size() && !merged; ++j ) {
				auto& p = boxes[i]; auto& q = boxes[j];
				if ( std::abs( p.surface - q.surface ) > eps || std::abs( p.min.y - q.min.y ) > eps || std::abs( p.max.y - q.max.y ) > eps ) continue;
				const bool sameZ = std::abs( p.min.z - q.min.z ) < eps && std::abs( p.max.z - q.max.z ) < eps;
				const bool sameX = std::abs( p.min.x - q.min.x ) < eps && std::abs( p.max.x - q.max.x ) < eps;
				if ( sameZ && ( std::abs( p.max.x - q.min.x ) < eps || std::abs( q.max.x - p.min.x ) < eps ) ) { p.min.x = std::min( p.min.x, q.min.x ); p.max.x = std::max( p.max.x, q.max.x ); }
				else if ( sameX && ( std::abs( p.max.z - q.min.z ) < eps || std::abs( q.max.z - p.min.z ) < eps ) ) { p.min.z = std::min( p.min.z, q.min.z ); p.max.z = std::max( p.max.z, q.max.z ); }
				else continue;
				boxes.erase( boxes.begin() + j );
				merged = true;
			}
		}
		auto& model = limen::graph::ownModel( import );
		auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		limen::graph::builderOf( import, node ).name( "water_volume" );
		node.mesh = -1;
		// set on the node once their liquid's fog is read: loadMaterialImages, then loadBsp
		context.water.node = (int32_t) nodeID;
		for ( const auto& box : boxes ) {
			auto& medium = context.water.media.emplace_back();
			medium.kind = 1; // water
			medium.min = box.min;
			medium.max = box.max;
			medium.surface = std::min( box.surface, box.max.y );
		}
		context.water.fogged.assign( context.water.media.size(), 0 );
		model.root.children.emplace_back( nodeID );
		LIMEN_MSG_INFO( "Water: {} volumes", boxes.size() );
	}

	// initial light styles: `Initially Dark` lights are off, styles 1 to 12 are engine patterns
	void readLightLevels( limen::graph::ImportContext& import, pod::LightLayers& layers, const impl::BspContext& context ) {
		limen::stl::unordered_map<int32_t, bool> lit;
		for ( auto nodeID : import.model->root.children ) {
			if ( nodeID >= context.nodeEntities.size() ) continue;
			const auto& entity = context.nodeEntities[nodeID];
			if ( !entity.text( "classname" ).starts_with("light") ) continue;
			const int32_t style = (int32_t) entity.number( "style", 0.0 );
			if ( style < 32 ) continue;
			const bool dark = ( (int) entity.number( "spawnflags", 0.0 ) & 1 ) != 0;
			lit[style] = lit[style] || !dark;
		}
		for ( auto& [style, on] : lit ) if ( !on ) layers.levels[style] = 0.0f;
		layers.presetStyles = true;
	}

	void readModels( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, const impl::Lightmaps& faceLightmaps ) {
		impl::readLightLevels( import, limen::graph::ofHolder<pod::LightLayers>( import ), context );
		auto& model = limen::graph::ownModel( import );
		// the brush models of what moves (its body its solids; a still brush entity's is its faces, whose materials say what takes a portal)
		limen::stl::unordered_set<int32_t> moving;
		for ( const auto& entity : context.nodeEntities ) {
			static const limen::stl::unordered_set<limen::stl::string> movers = { "func_door", "func_movelinear", "func_door_rotating", "func_button", "func_rot_button", "func_tracktrain", "func_train" };
			const auto brush = entity.text( "model" );
			if ( brush.size() > 1 && brush[0] == '*' && movers.count( entity.text( "classname" ) ) ) moving.emplace( std::atoi( brush.c_str() + 1 ) );
		}
		for ( auto m = 0; m < context.models.size(); ++m ) {
			limen::stl::unordered_map<uint64_t, impl::Meshlet> meshlets;
			limen::stl::unordered_map<uint64_t, impl::Meshlet> skyboxMeshlets; // segregate skybox geometry
			limen::stl::unordered_map<int32_t, impl::Meshlet> waterMeshlets; // and the world's water
			limen::stl::unordered_map<uint64_t, impl::Meshlet> addedMeshlets; // and what is added to the world
			limen::stl::unordered_map<uint64_t, impl::Meshlet> liquidMeshlets; // and its slimes' surfaces
			limen::stl::unordered_map<uint64_t, impl::Meshlet> grateMeshlets; // and its grates'
			impl::gatherModelFaces( import, context, m, meshlets, skyboxMeshlets, waterMeshlets, addedMeshlets, m == 0 ? &liquidMeshlets : NULL, m == 0 ? &grateMeshlets : NULL );

			if ( !meshlets.empty() ) {
				auto meshName = FMT_FORMAT("model_{}", m);
				context.modelToMesh[m] = model.meshes.size();

				model.meshes.emplace_back(meshName);

				auto& mesh = resources.meshes[meshName];
				auto& primitives = resources.primitives[meshName];

				context.compiling = m;
				if ( m == 0 ) impl::compileWorldModel( import, resources, context, faceLightmaps, meshlets, mesh, primitives );
				else impl::compileBrushModel( import, resources, context, FMT_FORMAT( "lightmap.model_{}", m ), faceLightmaps, meshlets, mesh, primitives );
				context.compiling = -1;
				// a brush entity's collider: its solids as Source's physics has them (a func_door of steps is steps, not their box), where it is drawn
				if ( moving.count( m ) ) if ( const auto found = context.solids.find( m ); found != context.solids.end() ) {
					limen::Mesh collider;
					if ( ext::valve::colliderMesh( found->second, impl::sourceToMeters, false, collider ) ) {
						const auto name = limen::graph::colliderNameOf( meshName );
						resources.meshes[name] = std::move( collider );
						if ( std::find( model.colliders.begin(), model.colliders.end(), name ) == model.colliders.end() ) model.colliders.emplace_back( name );
					}
				}
			}

			if ( !skyboxMeshlets.empty() ) impl::compileSkybox( import, resources, context, m, faceLightmaps, skyboxMeshlets );
			if ( !waterMeshlets.empty() ) impl::compileWater( import, resources, m, waterMeshlets );
			if ( !addedMeshlets.empty() ) impl::compileAdded( import, resources, context, faceLightmaps, addedMeshlets );
			if ( !liquidMeshlets.empty() ) impl::compileAdded( import, resources, context, faceLightmaps, liquidMeshlets, "liquid" );
			if ( !grateMeshlets.empty() ) impl::compileAdded( import, resources, context, faceLightmaps, grateMeshlets, "grate" );
			if ( m == 0 ) impl::compileInvisible( import, resources, context, faceLightmaps );
		}
	}

	// the map's infodecals and their materials; compileDecals lays them once image sizes are known
	void findDecals( limen::graph::ImportContext& import, impl::BspContext& context ) {
		auto& model = limen::graph::ownModel( import );
		for ( const auto& entity : context.nodeEntities ) {
			if ( entity.text( "classname" ) != "infodecal" ) continue;
			auto name = limen::string::lowercase( limen::string::replace( entity.text( "texture" ), "\\", "/" ) );
			const auto origin = entity.text( "origin" );
			if ( name.empty() || origin.empty() ) continue;
			auto it = std::find( model.materials.begin(), model.materials.end(), name );
			uint32_t material = (uint32_t) std::distance( model.materials.begin(), it );
			if ( it == model.materials.end() ) {
				int32_t textureID = -1;
				material = (uint32_t) impl::addMaterial( import, name, textureID );
				limen::graph::ofHolder<limen::graph::Resources>( import ).materials[name].indexAlbedo = textureID;
			}
			context.decals.push_back( { impl::triple( origin ), material } );
		}
	}
	// infodecals laid as source does: on faces whose plane is within DECAL_PLANE units, sized by texture times $decalscale,
	// oriented by the surface's axes, floors and ceilings along world x, walls down; cut to each face, or a displacement's nearby triangles
	// overlays as vbsp compiled them: on their listed faces, their texture range across their quad's two triangles, later ones a hair higher
	// all lit by the faces' lightmap atlas unless their shader is unlit, a hair off the faces
	constexpr float DECAL_PLANE = 4.0f, DECAL_LIFT = 0.01f; // source units; metres
	void compileDecals( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, const impl::Lightmaps& faceLightmaps ) {
		if ( ( context.decals.empty() && context.overlays.empty() ) || context.models.empty() ) return;
		auto& model = limen::graph::ownModel( import );
		limen::stl::unordered_map<uint64_t, impl::Meshlet> meshlets;
		const auto& world = context.models[0];
		limen::stl::vector<pod::Vector3f> polygon, clipped;
		// a face's corners in source units, and whether a decal can go on it
		const auto faceOf = [&]( int32_t faceID ) {
			polygon.clear();
			if ( faceID < 0 || faceID >= (int32_t) context.faces.size() ) return false;
			const auto& face = context.faces[faceID];
			if ( face.numedges < 3 || face.dispinfo != -1 || face.texinfo < 0 || face.texinfo >= (int32_t) context.texinfos.size() || face.planenum >= context.planes.size() ) return false;
			if ( context.texinfos[face.texinfo].flags & ( 0x2 | 0x4 | 0x8 | 0x80 ) ) return false; // sky, water, nodraw
			for ( int16_t k = 0; k < face.numedges; ++k ) {
				const int32_t se = context.surfedges[face.firstedge + k];
				polygon.push_back( context.vertices[se >= 0 ? context.edges[se].x : context.edges[-se].y] );
			}
			return true;
		};
		const auto normalOf = [&]( const impl::BspFace& face ) { const auto& plane = context.planes[face.planenum]; return face.side ? plane.normal * -1.0f : plane.normal; };
		// the polygon clipped to where `inside`, a signed distance, is >= 0
		const auto keep = [&]( auto&& inside ) {
			clipped.clear();
			for ( size_t k = 0; k < polygon.size(); ++k ) {
				const auto& a = polygon[k];
				const auto& b = polygon[( k + 1 ) % polygon.size()];
				const float da = inside( a ), db = inside( b );
				if ( da >= 0.0f ) clipped.push_back( a );
				if ( ( da >= 0.0f ) != ( db >= 0.0f ) ) clipped.push_back( a + ( b - a ) * ( da / ( da - db ) ) );
			}
			polygon.swap( clipped );
		};
		// a displacement's world triangles in engine space with lightmap coordinates on its grid, built once
		// a decal polygon is cut and laid on them as on a face, each corner `lift` metres off along its normal
		limen::stl::unordered_map<int32_t, impl::Meshlet> displaced;
		const auto displacementOf = [&]( int32_t faceID ) -> const impl::Meshlet* {
			if ( faceID < 0 || faceID >= (int32_t) context.faces.size() ) return NULL;
			const auto& face = context.faces[faceID];
			if ( face.dispinfo < 0 || face.dispinfo >= (int32_t) context.dispinfos.size() || face.texinfo < 0 || face.texinfo >= (int32_t) context.texinfos.size() ) return NULL;
			if ( context.texinfos[face.texinfo].flags & ( 0x2 | 0x4 | 0x8 | 0x80 ) ) return NULL;
			auto it = displaced.find( faceID );
			if ( it == displaced.end() ) { it = displaced.emplace( faceID, impl::Meshlet{} ).first; impl::buildDisplacement( context, it->second, faceID ); }
			return &it->second;
		};
		struct Corner { pod::Vector3f p, n; pod::Vector2f st; };
		limen::stl::vector<Corner> corners, cornersCut;
		const auto keepCorners = [&]( auto&& inside ) {
			cornersCut.clear();
			for ( size_t k = 0; k < corners.size(); ++k ) {
				const auto& a = corners[k];
				const auto& b = corners[( k + 1 ) % corners.size()];
				const float da = inside( a.p ), db = inside( b.p );
				if ( da >= 0.0f ) cornersCut.push_back( a );
				if ( ( da >= 0.0f ) != ( db >= 0.0f ) ) { const float t = da / ( da - db ); cornersCut.push_back( { a.p + ( b.p - a.p ) * t, a.n + ( b.n - a.n ) * t, a.st + ( b.st - a.st ) * t } ); }
			}
			corners.swap( cornersCut );
		};
		const auto layCorners = [&]( int32_t faceID, uint32_t material, float lift, auto&& uvOf ) {
			if ( corners.size() < 3 ) return false;
			auto& meshlet = meshlets[( (uint64_t) faceID << 32 ) | material];
			meshlet.primitive.instance.materialID = material;
			meshlet.primitive.instance.lightmapID = faceID;
			for ( size_t k = 1; k + 1 < corners.size(); ++k ) for ( const size_t c : { (size_t) 0, k, k + 1 } ) {
				const auto& corner = corners[c];
				meshlet.indices.emplace_back( (uint32_t) meshlet.vertices.size() );
				auto& v = meshlet.vertices.emplace_back();
				const pod::Vector3f normal = limen::vector::normalize( corner.n );
				v.position = corner.p + normal * lift;
				v.color = { 255, 255, 255, 255 };
				v.normal = normal;
				v.tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
				v.uv = uvOf( corner.p );
				v.st = corner.st;
			}
			return true;
		};
		// each displacement triangle near enough per `within`, cut by `cut` and laid
		const auto layDisplaced = [&]( int32_t faceID, uint32_t material, float lift, auto&& within, auto&& cut, auto&& uvOf ) {
			const auto* displacement = displacementOf( faceID );
			if ( !displacement ) return false;
			bool any = false;
			for ( size_t i = 0; i + 2 < displacement->indices.size(); i += 3 ) {
				corners.clear();
				for ( size_t k = 0; k < 3; ++k ) { const auto& v = displacement->vertices[displacement->indices[i + k]]; corners.push_back( { v.position, v.normal, v.st } ); }
				if ( !within() ) continue;
				cut();
				any = layCorners( faceID, material, lift, uvOf ) || any;
			}
			return any;
		};
		// the polygon fanned onto a face, texture coordinates by `uvOf`, `lift` metres off it
		// an unlit shader's decal is its own colour as in source: no lightmap, its material's fullbright copy
		limen::stl::unordered_map<uint32_t, bool> unlit;
		const auto unlitOf = [&]( uint32_t material ) {
			auto it = unlit.find( material );
			if ( it != unlit.end() ) return it->second;
			const auto* vmt = context.vmtOf( model.materials[material] );
			return unlit[material] = vmt && vmt->text( "shader" ) == "unlitgeneric";
		};
		const auto lay = [&]( int32_t faceID, uint32_t material, float lift, auto&& uvOf ) {
			if ( polygon.size() < 3 ) return false;
			const auto& face = context.faces[faceID];
			auto& meshlet = meshlets[( (uint64_t) faceID << 32 ) | material];
			meshlet.primitive.instance.materialID = material;
			meshlet.primitive.instance.lightmapID = unlitOf( material ) ? -1 : faceID;
			const auto& info = context.texinfos[face.texinfo];
			const pod::Vector3f normal = impl::convertPos( normalOf( face ), 1.0f );
			const auto vertexOf = [&]( const pod::Vector3f& p ) {
				meshlet.indices.emplace_back( (uint32_t) meshlet.vertices.size() );
				auto& v = meshlet.vertices.emplace_back();
				v.position = impl::convertPos( p ) + normal * lift;
				v.color = { 255, 255, 255, 255 };
				v.normal = normal;
				v.tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
				v.uv = uvOf( p );
				const pod::Vector4f at = { p.x, p.y, p.z, 1.0f };
				v.st.x = ( limen::vector::dot( at, info.lightmapVecs[0] ) + 0.5f - face.lightmapTextureMins.x ) / ( face.lightmapTextureSize.x + 1.0f );
				v.st.y = ( limen::vector::dot( at, info.lightmapVecs[1] ) + 0.5f - face.lightmapTextureMins.y ) / ( face.lightmapTextureSize.y + 1.0f );
			};
			for ( size_t k = 1; k + 1 < polygon.size(); ++k ) { vertexOf( polygon[0] ); vertexOf( polygon[k] ); vertexOf( polygon[k + 1] ); }
			return true;
		};

		size_t decals = 0, overlays = 0;
		// a decal over earlier ones it overlaps a layer higher, as source draws a later one over them (coplanar, they fought: litter by HL2's dumpsters)
		limen::stl::vector<float> reaches( context.decals.size(), 0.0f );
		limen::stl::vector<int32_t> layers( context.decals.size(), 0 );
		for ( size_t index = 0; index < context.decals.size(); ++index ) {
			const auto& name = model.materials[context.decals[index].material];
			const auto* vmt = context.vmtOf( name );
			const float scale = vmt ? vmt->number( "$decalscale", 1.0f ) : 1.0f;
			const auto size = resources.images[name].data.size;
			reaches[index] = 0.5f * scale * std::sqrt( float( size.x * size.x + size.y * size.y ) );
			for ( size_t under = 0; under < index; ++under ) {
				if ( reaches[under] <= 0.0f || limen::vector::distance( context.decals[index].origin, context.decals[under].origin ) >= reaches[index] + reaches[under] ) continue;
				layers[index] = std::max( layers[index], layers[under] + 1 );
			}
		}
		for ( size_t index = 0; index < context.decals.size(); ++index ) {
			const auto& decal = context.decals[index];
			const auto& name = model.materials[decal.material];
			const auto* vmt = context.vmtOf( name );
			const float scale = vmt ? vmt->number( "$decalscale", 1.0f ) : 1.0f;
			const auto size = resources.images[name].data.size;
			if ( size.x == 0 || size.y == 0 ) continue;
			const float hw = size.x * scale * 0.5f, hh = size.y * scale * 0.5f;
			const float lift = DECAL_LIFT * ( 1.0f + 0.25f * std::min( layers[index], 12 ) );
			bool any = false;
			for ( int32_t i = 0; i < world.numfaces; ++i ) {
				const int32_t faceID = world.firstface + i;
				if ( context.faces[faceID].dispinfo != -1 ) {
					// a displacement: by its base face's axes, its triangles within the decal's reach either way along that face's normal
					const auto& face = context.faces[faceID];
					if ( face.planenum >= context.planes.size() ) continue;
					const pod::Vector3f normal = normalOf( face );
					pod::Vector3f S, T;
					if ( std::fabs( normal.z ) > 0.70710678f ) { S = { 1, 0, 0 }; T = limen::vector::cross( S, normal ); S = limen::vector::cross( normal, T ); }
					else { T = { 0, 0, -1 }; S = limen::vector::cross( normal, T ); T = limen::vector::cross( S, normal ); }
					const pod::Vector3f o = impl::convertPos( decal.origin ), s = impl::convertPos( limen::vector::normalize( S ), 1.0f ), t = impl::convertPos( limen::vector::normalize( T ), 1.0f ), n = impl::convertPos( normal, 1.0f );
					const float w = hw * impl::sourceToMeters, h = hh * impl::sourceToMeters, reach = std::max( DECAL_PLANE, std::min( hw, hh ) ) * impl::sourceToMeters;
					any = layDisplaced( faceID, decal.material, lift, [&]() {
						for ( const auto& c : corners ) { const auto d = c.p - o; if ( std::fabs( limen::vector::dot( d, s ) ) <= w + reach && std::fabs( limen::vector::dot( d, t ) ) <= h + reach && std::fabs( limen::vector::dot( d, n ) ) <= reach ) return true; }
						return false;
					}, [&]() {
						keepCorners( [&]( const pod::Vector3f& p ) { return w - limen::vector::dot( p - o, s ); } ); keepCorners( [&]( const pod::Vector3f& p ) { return w + limen::vector::dot( p - o, s ); } );
						keepCorners( [&]( const pod::Vector3f& p ) { return h - limen::vector::dot( p - o, t ); } ); keepCorners( [&]( const pod::Vector3f& p ) { return h + limen::vector::dot( p - o, t ); } );
						keepCorners( [&]( const pod::Vector3f& p ) { return reach - limen::vector::dot( p - o, n ); } ); keepCorners( [&]( const pod::Vector3f& p ) { return reach + limen::vector::dot( p - o, n ); } );
					}, [&]( const pod::Vector3f& p ) {
						return pod::Vector2f{ ( limen::vector::dot( p - o, s ) + w ) / ( 2.0f * w ), ( limen::vector::dot( p - o, t ) + h ) / ( 2.0f * h ) };
					} ) || any;
					continue;
				}
				if ( !faceOf( faceID ) ) continue;
				const auto& face = context.faces[faceID];
				const pod::Vector3f normal = normalOf( face );
				const float distance = face.side ? -context.planes[face.planenum].dist : context.planes[face.planenum].dist;
				if ( std::fabs( limen::vector::dot( normal, decal.origin ) - distance ) > DECAL_PLANE ) continue;
				// its axes on the face: source's R_DecalComputeBasis without an explicit axis
				pod::Vector3f S, T;
				if ( std::fabs( normal.z ) > 0.70710678f ) { S = { 1, 0, 0 }; T = limen::vector::cross( S, normal ); S = limen::vector::cross( normal, T ); }
				else { T = { 0, 0, -1 }; S = limen::vector::cross( normal, T ); T = limen::vector::cross( S, normal ); }
				S = limen::vector::normalize( S ); T = limen::vector::normalize( T );
				keep( [&]( const pod::Vector3f& p ) { return hw - limen::vector::dot( p - decal.origin, S ); } );
				keep( [&]( const pod::Vector3f& p ) { return hw + limen::vector::dot( p - decal.origin, S ); } );
				keep( [&]( const pod::Vector3f& p ) { return hh - limen::vector::dot( p - decal.origin, T ); } );
				keep( [&]( const pod::Vector3f& p ) { return hh + limen::vector::dot( p - decal.origin, T ); } );
				any = lay( faceID, decal.material, lift, [&]( const pod::Vector3f& p ) {
					return pod::Vector2f{ ( limen::vector::dot( p - decal.origin, S ) + hw ) / ( 2.0f * hw ), ( limen::vector::dot( p - decal.origin, T ) + hh ) / ( 2.0f * hh ) };
				} ) || any;
			}
			decals += any;
		}
		for ( size_t overlayIndex = 0; overlayIndex < context.overlays.size(); ++overlayIndex ) {
			const auto& overlay = context.overlays[overlayIndex];
			if ( overlay.texinfo < 0 || overlay.texinfo >= (int32_t) context.texinfos.size() ) continue;
			const int32_t texData = context.texinfos[overlay.texinfo].texData;
			if ( texData < 0 || texData >= (int32_t) context.texdatas.size() ) continue;
			const auto toggled = context.overlayMaterials.find( overlayIndex );
			const uint32_t material = toggled != context.overlayMaterials.end() ? toggled->second : (uint32_t) context.texdataToMaterial[texData];
			const pod::Vector3f N = overlay.basisNormal, U = { overlay.uvPoints[0].z, overlay.uvPoints[1].z, overlay.uvPoints[2].z };
			const pod::Vector3f V = limen::vector::cross( N, U ) * ( overlay.uvPoints[3].z == 1.0f ? -1.0f : 1.0f );
			// its corners in its basis and their texture coordinates: lower left, upper left, upper right, lower right
			const pod::Vector2f at[4] = { { overlay.uvPoints[0].x, overlay.uvPoints[0].y }, { overlay.uvPoints[1].x, overlay.uvPoints[1].y }, { overlay.uvPoints[2].x, overlay.uvPoints[2].y }, { overlay.uvPoints[3].x, overlay.uvPoints[3].y } };
			const pod::Vector2f uv[4] = { { overlay.u[0], overlay.v[0] }, { overlay.u[0], overlay.v[1] }, { overlay.u[1], overlay.v[1] }, { overlay.u[1], overlay.v[0] } };
			const auto basisOf = [&]( const pod::Vector3f& p ) { return pod::Vector2f{ limen::vector::dot( p - overlay.origin, U ), limen::vector::dot( p - overlay.origin, V ) }; };
			const float lift = DECAL_LIFT * ( 1.0f + ( overlay.faceCountAndRenderOrder >> 14 ) );
			const uint32_t count = std::min<uint32_t>( overlay.faceCountAndRenderOrder & 0x3FFF, 64 );
			bool any = false;
			for ( uint32_t f = 0; f < count; ++f ) {
				const int32_t faceID = overlay.faces[f];
				// each quad triangle, 0 1 2 and 0 2 3, cuts the face; texture coordinates are barycentric in it
				// a displacement's triangles are cut in engine space, the basis scaled from source units
				const bool displacement = 0 <= faceID && faceID < (int32_t) context.faces.size() && context.faces[faceID].dispinfo != -1;
				const pod::Vector3f eo = impl::convertPos( overlay.origin ), eu = impl::convertPos( U, 1.0f ), ev = impl::convertPos( V, 1.0f );
				const auto basisAt = [&]( const pod::Vector3f& p ) { return pod::Vector2f{ limen::vector::dot( p - eo, eu ), limen::vector::dot( p - eo, ev ) } * ( 1.0f / impl::sourceToMeters ); };
				for ( int t = 0; t < 2; ++t ) {
					if ( displacement ) {
						const int corner[3] = { 0, 1 + t, 2 + t };
						const pod::Vector2f a = at[corner[0]], b = at[corner[1]], c = at[corner[2]];
						const float area = ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x );
						if ( !( std::fabs( area ) > 1.0e-6f ) ) continue;
						const float side = area > 0.0f ? 1.0f : -1.0f;
						any = layDisplaced( faceID, material, lift, [&]() { return true; }, [&]() {
							for ( int e = 0; e < 3; ++e ) {
								const pod::Vector2f p0 = at[corner[e]], p1 = at[corner[( e + 1 ) % 3]];
								keepCorners( [&]( const pod::Vector3f& p ) { const auto q = basisAt( p ); return side * ( ( p1.x - p0.x ) * ( q.y - p0.y ) - ( p1.y - p0.y ) * ( q.x - p0.x ) ); } );
							}
						}, [&]( const pod::Vector3f& p ) {
							const auto q = basisAt( p );
							const float wb = ( ( q.x - a.x ) * ( c.y - a.y ) - ( q.y - a.y ) * ( c.x - a.x ) ) / area, wc = ( ( b.x - a.x ) * ( q.y - a.y ) - ( b.y - a.y ) * ( q.x - a.x ) ) / area;
							return uv[corner[0]] * ( 1.0f - wb - wc ) + uv[corner[1]] * wb + uv[corner[2]] * wc;
						} ) || any;
						continue;
					}
					if ( !faceOf( faceID ) ) break;
					const int corner[3] = { 0, 1 + t, 2 + t };
					const pod::Vector2f a = at[corner[0]], b = at[corner[1]], c = at[corner[2]];
					const float area = ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x );
					if ( !( std::fabs( area ) > 1.0e-6f ) ) continue;
					const float side = area > 0.0f ? 1.0f : -1.0f;
					for ( int e = 0; e < 3; ++e ) {
						const pod::Vector2f p0 = at[corner[e]], p1 = at[corner[( e + 1 ) % 3]];
						keep( [&]( const pod::Vector3f& p ) { const auto q = basisOf( p ); return side * ( ( p1.x - p0.x ) * ( q.y - p0.y ) - ( p1.y - p0.y ) * ( q.x - p0.x ) ); } );
					}
					any = lay( faceID, material, lift, [&]( const pod::Vector3f& p ) {
						const auto q = basisOf( p );
						const float wb = ( ( q.x - a.x ) * ( c.y - a.y ) - ( q.y - a.y ) * ( c.x - a.x ) ) / area, wc = ( ( b.x - a.x ) * ( q.y - a.y ) - ( b.y - a.y ) * ( q.x - a.x ) ) / area;
						return uv[corner[0]] * ( 1.0f - wb - wc ) + uv[corner[1]] * wb + uv[corner[2]] * wc;
					} ) || any;
				}
			}
			overlays += any;
		}
		if ( meshlets.empty() ) return;
		LIMEN_MSG_INFO( "Decals: {} of {} infodecals, {} of {} overlays laid on the world", decals, context.decals.size(), overlays, context.overlays.size() );
		const limen::stl::string meshName = "model_0_decals";
		model.meshes.emplace_back( meshName );
		auto& mesh = resources.meshes[meshName];
		auto& primitives = resources.primitives[meshName];
		impl::compileBrushModel( import, resources, context, "lightmap.model_0_decals", faceLightmaps, meshlets, mesh, primitives );
		const auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		limen::graph::builderOf( import, node ).name( "decals" );
		node.mesh = (int32_t) ( model.meshes.size() - 1 );
		model.root.children.emplace_back( nodeID );
	}

	// a cube in engine order: source's +x -x +y -y +z -z are +z -z -x +x +y -y, as convertPos
	void ambientCubeToEngine( const impl::BspAmbientCube& source, pod::Vector3f cube[6] ) {
		pod::Vector3f colors[6];
		for ( size_t i = 0; i < 6; ++i ) {
			const float scale = std::ldexp( 1.0f, (int8_t) source.colors[i][3] );
			colors[i] = pod::Vector3f{ (float) source.colors[i][0], (float) source.colors[i][1], (float) source.colors[i][2] } * scale;
		}
		const size_t order[6] = { 3, 2, 4, 5, 0, 1 };
		for ( size_t i = 0; i < 6; ++i ) cube[i] = colors[order[i]];
	}

	// ambient cube at a point in source units, engine axes +x -x +y -y +z -z, from its leaf's samples weighted by nearness; false if none
	bool ambientCubeAt( const impl::BspContext& context, const pod::Vector3f& position, pod::Vector3f cube[6] ) {
		const int32_t leafIndex = impl::findLeaf( context, position );
		if ( leafIndex < 0 || leafIndex >= (int32_t) context.leafs.size() ) return false;

		pod::Vector3f sum[6] = {};
		float weights = 0.0f;
		auto add = [&]( const impl::BspAmbientCube& source, float weight ) {
			pod::Vector3f engine[6];
			impl::ambientCubeToEngine( source, engine );
			for ( size_t i = 0; i < 6; ++i ) sum[i] += engine[i] * weight;
			weights += weight;
		};
		if ( !context.leafCubes.empty() ) {
			if ( leafIndex < (int32_t) context.leafCubes.size() ) add( context.leafCubes[leafIndex], 1.0f );
		} else if ( leafIndex < (int32_t) context.ambientIndex.size() ) {
			const auto& index = context.ambientIndex[leafIndex];
			const auto& leaf = context.leafs[leafIndex];
			for ( size_t i = 0; i < index.count && index.first + i < context.ambientSamples.size(); ++i ) {
				const auto& sample = context.ambientSamples[index.first + i];
				const pod::Vector3f at = {
					leaf.mins[0] + ( leaf.maxs[0] - leaf.mins[0] ) * ( sample.x / 255.0f ),
					leaf.mins[1] + ( leaf.maxs[1] - leaf.mins[1] ) * ( sample.y / 255.0f ),
					leaf.mins[2] + ( leaf.maxs[2] - leaf.mins[2] ) * ( sample.z / 255.0f ),
				};
				const pod::Vector3f delta = at - position;
				add( sample.cube, 1.0f / ( 1.0f + limen::vector::dot( delta, delta ) ) );
			}
		}
		if ( weights <= 0.0f ) return false;
		for ( size_t i = 0; i < 6; ++i ) cube[i] = sum[i] / weights;
		return true;
	}
	// every map sample as a probe for what moves, 84 bytes each, not on dreamcast
	void readAmbientProbes( const impl::BspContext& context, pod::AmbientProbes& probes, uint32_t owner ) {
	#if !LIMEN_ENV_DREAMCAST
		auto add = [&]( const impl::BspAmbientCube& source, const pod::Vector3f& at ) {
			pod::Vector3f cube[6];
			impl::ambientCubeToEngine( source, cube );
			float most = 0.0f;
			for ( size_t i = 0; i < 6; ++i ) most = std::max( most, std::max( cube[i].x, std::max( cube[i].y, cube[i].z ) ) );
			if ( most <= 1.0e-6f ) return;
			limen::graph::ambient::add( probes, impl::convertPos( at ), cube, owner );
		};
		for ( size_t l = 0; l < context.leafs.size(); ++l ) {
			const auto& leaf = context.leafs[l];
			if ( l < context.leafCubes.size() ) {
				add( context.leafCubes[l], pod::Vector3f{ ( leaf.mins[0] + leaf.maxs[0] ) * 0.5f, ( leaf.mins[1] + leaf.maxs[1] ) * 0.5f, ( leaf.mins[2] + leaf.maxs[2] ) * 0.5f } );
			} else if ( l < context.ambientIndex.size() ) {
				const auto& index = context.ambientIndex[l];
				for ( size_t i = 0; i < index.count && index.first + i < context.ambientSamples.size(); ++i ) {
					const auto& sample = context.ambientSamples[index.first + i];
					add( sample.cube, pod::Vector3f{
						leaf.mins[0] + ( leaf.maxs[0] - leaf.mins[0] ) * ( sample.x / 255.0f ),
						leaf.mins[1] + ( leaf.maxs[1] - leaf.mins[1] ) * ( sample.y / 255.0f ),
						leaf.mins[2] + ( leaf.maxs[2] - leaf.mins[2] ) * ( sample.z / 255.0f ),
					} );
				}
			}
		}
	#endif
	}
	// props have no lightmap: source's ambient cube at their origin, as the drawable's `ambient`
	void attachAmbient( const impl::BspContext& context, limen::description::Builder& builder, const pod::Vector3f& origin ) {
		pod::Vector3f cube[6];
		if ( !impl::ambientCubeAt( context, origin, cube ) ) return;
		builder.set( "ambient", limen::stl::vector<pod::Vector3f>( cube, cube + 6 ) );
	}

	void readStaticProps( limen::graph::ImportContext& import, impl::BspContext& context, const limen::stl::vector<uint8_t>& buffer ) {
		auto& model = limen::graph::ownModel( import );
		for ( const auto& item : context.gameLumps ) {
			if ( item.id == 1936749168 ) { // 'sprp', static props
				const uint8_t* sprpData = buffer.data() + item.fileofs;
				int offset = 0;

				int32_t entries = *(const int32_t*)(sprpData + offset); offset += 4;
				limen::stl::vector<limen::stl::string> dict(entries);
				for ( int32_t d = 0; d < entries; ++d ) {
					dict[d] = limen::stl::string((const char*)(sprpData + offset), 128).c_str();
					offset += 128;
				}

				int32_t leafEntries = *(const int32_t*)(sprpData + offset); offset += 4;
				offset += leafEntries * sizeof(uint16_t);

				int32_t propEntries = *(const int32_t*)(sprpData + offset); offset += 4;
				const int32_t lod = limen::graph::importerSettings<ext::valve::Import>( import ).lod;
				size_t vertexLit = 0;

				int propStride = 0;
				switch ( item.version ) {
					case 4: propStride = 56; break;
					case 5: propStride = 60; break;
					case 6: propStride = 64; break;
					case 7: propStride = 68; break;
					case 8: propStride = 68; break;
					case 9: propStride = 72; break;
					case 10: propStride = 76; break;
					case 11: propStride = 80; break;
					default:
						LIMEN_MSG_WARNING("Unknown static prop version: {}", item.version);
						propStride = (item.filelen - offset) / propEntries;
						break;
				}

				for ( int32_t p = 0; p < propEntries; ++p ) {
					const uint8_t* propData = sprpData + offset + (p * propStride);

					pod::Vector3f origin = *(const pod::Vector3f*)(propData + 0);
					pod::Vector3f angles = *(const pod::Vector3f*)(propData + 12);
					uint16_t type = *(const uint16_t*)(propData + 24);

					if ( type < dict.size() ) {
						auto nodeID = model.nodes.size();
						auto& node = model.nodes.emplace_back();
						auto& builder = limen::graph::builderOf( import, node );
						builder.id( limen::description::Id::of( FMT_FORMAT( "s{}", p ) ) ); // its index in the game lump: a static prop has no id of its own
						auto& entity = context.entityOf( nodeID );
						entity.keys["classname"] = "prop_static";
						entity.keys["model"] = dict[type];
						entity.keys["origin"] = FMT_FORMAT("{} {} {}", origin.x, origin.y, origin.z);
						entity.keys["angles"] = FMT_FORMAT("{} {} {}", angles.x, angles.y, angles.z);
						if ( const int32_t skin = *(const int32_t*)(propData + 32); skin != 0 ) entity.keys["skin"] = FMT_FORMAT( "{}", skin ); // m_Skin, in every version since 4
						entity.keys["solid"] = FMT_FORMAT( "{}", (int) propData[30] ); // m_Solid: 0 none, 2 its box, 6 its collision model
						if ( propData[31] & 0x10 ) entity.keys["disableshadows"] = "1"; // m_Flags' STATIC_PROP_NO_SHADOW (gamebspfile.h): VRAD casts no shadow from it
						entity.skyboxed = impl::inSkyArea( context, origin );
						// VRAD's lighting of it (its map's sp_<n>.vhv, the low range's as the lightmaps; none with STATIC_PROP_NO_PER_VERTEX_LIGHTING): it is lit by
						// it as the world by its lightmaps (the key of each vertex in its mesh's st, ext::valve::mdlVertexLight)
						if ( const auto vhvName = FMT_FORMAT( "sp_{}.vhv", p ); limen::vfs::exists( vhvName ) ) { // (the pakfile's: io::exists reads the disk alone)
							limen::stl::vector<uint8_t> vhv; limen::stl::vector<uint32_t> light;
							if ( limen::io::readAsBuffer( vhv, vhvName ) && ext::valve::mdlVertexLight( dict[type], 0, lod, vhv, light ) ) { builder.set( "light.vertex", light ); ++vertexLit; }
						}

						model.root.children.emplace_back( nodeID );
					}
				}
				if ( vertexLit ) LIMEN_MSG_INFO( "Static props lit by VRAD's vertex lighting: {} of {}", vertexLit, propEntries );
				break; // no need to keep searching
			}
		}
	}

	// whether a brush model has a face of a material
	bool hasMaterial( const limen::graph::ImportContext& import, const impl::BspContext& context, int modelID, const char* material ) {
		const auto& model = context.models[modelID];
		const auto& materials = import.model->materials;
		for ( int i = 0; i < model.numfaces; ++i ) {
			const auto& face = context.faces[model.firstface + i];
			if ( face.texinfo < 0 || face.texinfo >= (int) context.texinfos.size() ) continue;
			const int32_t texData = context.texinfos[face.texinfo].texData;
			if ( texData < 0 || texData >= (int) context.texdataToMaterial.size() || context.texdataToMaterial[texData] < 0 ) continue;
			if ( limen::string::lowercase( materials[context.texdataToMaterial[texData]] ) == material ) return true;
		}
		return false;
	}
	// func_ladder is a climbable volume, its brush's box and the face of the ladder material
	// a ladder's volume, the side it is climbed from
	void ladder( limen::description::Builder& builder, const pod::Vector3f& lo, const pod::Vector3f& hi, const pod::Vector3f& normal, const limen::stl::vector<pod::Vector3f>& dismounts = {} ) {
		limen::ObjectBehavior::Medium medium;
		medium.kind = 2; // climbed
		medium.min = lo;
		medium.max = hi;
		medium.normal = limen::vector::normalize( normal );
		medium.dismounts = dismounts;
		builder.set( "medium", limen::stl::vector<limen::ObjectBehavior::Medium>{ medium } );
	}
	void attachLadder( const limen::graph::ImportContext& import, const impl::BspContext& context, int modelID, limen::description::Builder& builder ) {
		const auto& model = context.models[modelID];
		const auto& materials = import.model->materials;
		pod::Vector3f normal = {};
		for ( int i = 0; i < model.numfaces; ++i ) {
			const auto& face = context.faces[model.firstface + i];
			if ( face.texinfo < 0 || face.texinfo >= (int) context.texinfos.size() || face.planenum >= context.planes.size() ) continue;
			const int32_t texData = context.texinfos[face.texinfo].texData;
			if ( texData < 0 || texData >= (int) context.texdataToMaterial.size() || context.texdataToMaterial[texData] < 0 ) continue;
			if ( limen::string::lowercase( materials[context.texdataToMaterial[texData]] ).find( "ladder" ) == limen::stl::string::npos ) continue;
			normal = context.planes[face.planenum].normal;
			if ( face.side ) normal = -normal;
			normal = impl::convertPos( normal, 1.0f );
			break;
		}
		const auto a = impl::convertPos( model.mins ), b = impl::convertPos( model.maxs );
		pod::Vector3f lo = limen::vector::min( a, b ), hi = limen::vector::max( a, b );
		// a slab in front of the ladder, without a face use the thinnest way
		if ( limen::vector::norm( normal ) < 0.5f ) normal = ( hi.x - lo.x ) < ( hi.z - lo.z ) ? pod::Vector3f{ 1, 0, 0 } : pod::Vector3f{ 0, 0, 1 };
		const float margin = 0.2f;
		lo.x -= margin; lo.z -= margin; hi.x += margin; hi.z += margin;
		impl::ladder( builder, lo, hi, normal );
	}

	// what moves (an item, a weapon, a physics prop) that the map starts with its middle in the world's solid (an ammo box set into a wall): Source's
	// physics collides with the map's solid brushes, which hold it up; the engine's world is its faces, hollow, and it would fall inside. Moved to the
	// nearest open place, 4 units clear, as that physics would settle it; its origin, in the map's units. (A compromise: the world's own solids, its
	// PHYSCOLLIDE, would hold it; see OPEN.md)
	pod::Vector3f unstuck( const impl::BspContext& context, const pod::Vector3f& origin, const limen::stl::string& classname ) {
		const auto solid = [&]( const pod::Vector3f& at ) {
			const int32_t leaf = impl::findLeaf( context, at );
			return 0 <= leaf && leaf < (int32_t) context.leafs.size() && ( context.leafs[leaf].contents & 0x1 ) != 0; // CONTENTS_SOLID
		};
		const pod::Vector3f middle = { 0, 0, 4 }; // (its origin is on the floor, a little in it)
		if ( !solid( origin + middle ) ) return origin;
		constexpr float D = 0.70710678f;
		const pod::Vector3f ways[] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { D, D, 0 }, { D, -D, 0 }, { -D, D, 0 }, { -D, -D, 0 }, { 0, 0, 1 } };
		for ( float step = 2.0f; step <= 32.0f; step += 2.0f ) for ( const auto& way : ways ) {
			if ( solid( origin + middle + way * step ) ) continue;
			const float clear = solid( origin + middle + way * ( step + 4.0f ) ) ? step : step + 4.0f;
			LIMEN_MSG_DEBUG_IN( Asset, "{} at {} {} {} starts in the world's solid: moved {} units", classname, origin.x, origin.y, origin.z, clear );
			return origin + way * clear;
		}
		return origin;
	}

	// an energy ball launcher whose ball would overlap the world's solid: Source's physics puts the ball it makes there out of what it overlaps the
	// shortest way, and the engine's world is faces (a ball in a block went out its far side). Portal's testchmb_a_10: its point a quarter unit
	// before a thin nodraw block, firing into it: out back from it, it meets the block's face and bounces into the room. testchmb_a_03's ceiling
	// launcher: its point on a one unit slab's underside, firing down away from it: out forward, under the slab, into the room (taken back, it
	// started in its housing and bounced between it and the slab). Its point moved along its forward (`way`, the map's axes) to where the ball
	// (`radius`) is clear of the solid its line crosses, whichever way is shorter, two units more, in the map's units
	pod::Vector3f unstuckLauncher( const impl::BspContext& context, const pod::Vector3f& origin, const pod::Vector3f& way, float radius ) {
		const auto solid = [&]( const pod::Vector3f& at ) {
			const int32_t leaf = impl::findLeaf( context, at );
			return 0 <= leaf && leaf < (int32_t) context.leafs.size() && ( context.leafs[leaf].contents & 0x1 ) != 0; // CONTENTS_SOLID
		};
		constexpr float STEP = 0.25f;
		float first = FLT_MAX, last = -FLT_MAX;
		for ( float t = -radius; t <= radius; t += STEP ) if ( solid( origin + way * t ) ) { first = std::min( first, t ); last = std::max( last, t ); }
		if ( first > last ) return origin;
		const float ahead = last + STEP + radius + 2.0f, back = first - STEP - radius - 2.0f;
		const float by = std::fabs( ahead ) <= std::fabs( back ) ? ahead : back;
		LIMEN_MSG_DEBUG_IN( Asset, "point_energy_ball_launcher at {} {} {}: solid {} to {} units along it, its balls start {} units {}", origin.x, origin.y, origin.z, first, last, std::fabs( by ), by > 0.0f ? "ahead" : "back" );
		return origin + way * by;
	}

	// Half-Life 2's ladders: a line its climber's feet go up (func_useableladder's point0 and point1, or a pair of func_ladderendpoints made into one,
	// func_ladder_endpoint.cpp), as a volume about it: as wide as a climber (32 units), from its foot to a hand over its top (off it there), its face
	// away from the solid it stands against (else toward where its top lets one off, its nearest info_ladder_dismount within 100 units)
	void attachUseableLadder( const impl::BspContext& context, pod::Vector3f bottom, pod::Vector3f top, limen::description::Builder& builder ) {
		if ( bottom.z > top.z ) std::swap( bottom, top );
		const auto solid = [&]( const pod::Vector3f& at ) {
			const int32_t leaf = impl::findLeaf( context, at );
			return 0 <= leaf && leaf < (int32_t) context.leafs.size() && ( context.leafs[leaf].contents & 0x1 ) != 0; // CONTENTS_SOLID
		};
		const pod::Vector3f ways[] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 } };
		pod::Vector3f against = {};
		float nearest = 64.0f;
		for ( const auto& way : ways ) for ( const float up : { 0.25f, 0.5f, 0.75f } ) for ( float out = 4.0f; out < nearest; out += 4.0f ) {
			if ( !solid( bottom + ( top - bottom ) * up + pod::Vector3f{ 0, 0, 36 } + way * out ) ) continue;
			nearest = out; against = way;
			break;
		}
		if ( limen::vector::norm( against ) < 0.5f ) {
			float closest = 100.0f;
			for ( const auto& entity : context.nodeEntities ) {
				if ( limen::string::lowercase( entity.text( "classname" ) ) != "info_ladder_dismount" ) continue;
				const auto parts = limen::string::split( entity.text( "origin" ), " " );
				if ( parts.size() < 3 ) continue;
				const pod::Vector3f at = { (float) std::atof( parts[0].c_str() ), (float) std::atof( parts[1].c_str() ), (float) std::atof( parts[2].c_str() ) };
				const pod::Vector3f off = { at.x - top.x, at.y - top.y, 0.0f };
				const float d = limen::vector::norm( at - top );
				if ( d < closest && limen::vector::norm( off ) > 1.0f ) { closest = d; against = std::fabs( off.x ) > std::fabs( off.y ) ? pod::Vector3f{ off.x > 0 ? 1.0f : -1.0f, 0, 0 } : pod::Vector3f{ 0, off.y > 0 ? 1.0f : -1.0f, 0 }; }
			}
		}
		if ( limen::vector::norm( against ) < 0.5f ) against = { 1, 0, 0 };
		const pod::Vector3f across = { -against.y, against.x, 0.0f };
		// (its feet on the line: the body is in front of it, over it to the face)
		const float reach = std::max( 8.0f, nearest );
		const pod::Vector3f lo = bottom - across * 16.0f - against * 16.0f, hi = top + across * 16.0f + against * reach + pod::Vector3f{ 0, 0, 16 };
		const auto a = impl::convertPos( limen::vector::min( lo, hi ) ), b = impl::convertPos( limen::vector::max( lo, hi ) );
		// where its climber steps off to: the info_ladder_dismounts within 100 units of its top or its foot (func_ladder.cpp's FindNearbyDismountPoints),
		// the feet a unit over them
		limen::stl::vector<pod::Vector3f> dismounts;
		for ( const auto& entity : context.nodeEntities ) {
			if ( limen::string::lowercase( entity.text( "classname" ) ) != "info_ladder_dismount" ) continue;
			const auto at = impl::triple( entity.text( "origin" ) );
			if ( limen::vector::norm( at - top ) > 100.0f && limen::vector::norm( at - bottom ) > 100.0f ) continue;
			if ( dismounts.size() < 8 ) dismounts.emplace_back( impl::convertPos( at + pod::Vector3f{ 0, 0, 1 } ) );
		}
		impl::ladder( builder, limen::vector::min( a, b ), limen::vector::max( a, b ), impl::convertPos( -against, 1.0f ), dismounts );
	}

	// compiler turns func_ladder into an info_ladder with the brush's box (mins.x .. maxs.z)
	// a slab in front of the wall, the open side is the one not in a solid leaf
	void attachLadderBox( const impl::BspContext& context, const ext::valve::Entity& entity, limen::description::Builder& builder ) {
		const pod::Vector3f mins = { (float) entity.number( "mins.x", 0.0 ), (float) entity.number( "mins.y", 0.0 ), (float) entity.number( "mins.z", 0.0 ) };
		const pod::Vector3f maxs = { (float) entity.number( "maxs.x", 0.0 ), (float) entity.number( "maxs.y", 0.0 ), (float) entity.number( "maxs.z", 0.0 ) };
		if ( maxs.x <= mins.x && maxs.y <= mins.y ) return;
		const bool thinX = ( maxs.x - mins.x ) < ( maxs.y - mins.y );
		const pod::Vector3f centre = ( mins + maxs ) * 0.5f;
		const pod::Vector3f axis = thinX ? pod::Vector3f{ 1, 0, 0 } : pod::Vector3f{ 0, 1, 0 };
		const float half = 0.5f * ( thinX ? maxs.x - mins.x : maxs.y - mins.y ) + 4.0f; // a little way off its face
		auto solid = [&]( const pod::Vector3f& at ) {
			const int32_t leaf = impl::findLeaf( context, at );
			return 0 <= leaf && leaf < (int32_t) context.leafs.size() && ( context.leafs[leaf].contents & 0x1 ) != 0; // CONTENTS_SOLID
		};
		const bool front = !solid( centre + axis * half ), back = !solid( centre - axis * half );
		const pod::Vector3f facing = ( back && !front ) ? -axis : axis;
		const auto a = impl::convertPos( mins ), b = impl::convertPos( maxs );
		pod::Vector3f lo = limen::vector::min( a, b ), hi = limen::vector::max( a, b );
		const float margin = 0.2f;
		lo.x -= margin; lo.z -= margin; hi.x += margin; hi.z += margin;
		impl::ladder( builder, lo, hi, impl::convertPos( facing, 1.0f ) );
	}

	void processNodes( limen::graph::ImportContext& import, impl::BspContext& context ) {
		size_t lights = 0;

		int32_t spawnID = -1;
		limen::stl::vector<size_t> spawns;
		limen::stl::unordered_map<limen::stl::string, size_t> targets;
		// what an areaportal window fades in as it is seen from afar (its fading part: dev_windowportal), a stand-in for the rooms behind it, which
		// Source leaves out until it is near; nothing is left out here, so it is never needed
		limen::stl::unordered_set<limen::stl::string> standIns;
		for ( const auto& entity : context.nodeEntities ) if ( entity.text( "classname" ) == "func_areaportalwindow" && !entity.text( "target" ).empty() ) standIns.insert( entity.text( "target" ) );

		auto& graphModel = limen::graph::ownModel( import );
		for ( auto nodeID : graphModel.root.children ) {
			auto& node = graphModel.nodes[nodeID];
			if ( nodeID >= context.nodeEntities.size() || context.nodeEntities[nodeID].keys.empty() ) continue;
			auto& entity = context.nodeEntities[nodeID];

			auto classname = entity.text( "classname" );
			auto& builder = limen::graph::builderOf( import, node ).name( classname );
			if ( classname == "info_ladder" ) impl::attachLadderBox( context, entity, builder ); // what a compiled map has of a func_ladder
			// Half-Life 2's: a func_useableladder's two points, or the lower of a func_ladderendpoint pair and the one it names
			else if ( classname == "func_useableladder" || classname == "func_ladderendpoint" ) {
				const auto pointOf = []( const ext::valve::Entity& e, const char* key ) -> std::optional<pod::Vector3f> {
					const auto parts = limen::string::split( e.text( key ), " " );
					if ( parts.size() < 3 ) return std::nullopt;
					return pod::Vector3f{ (float) std::atof( parts[0].c_str() ), (float) std::atof( parts[1].c_str() ), (float) std::atof( parts[2].c_str() ) };
				};
				if ( classname == "func_useableladder" ) {
					const auto a = pointOf( entity, "point0" ), b = pointOf( entity, "point1" );
					if ( a && b ) impl::attachUseableLadder( context, *a, *b, builder );
				} else if ( const auto here = pointOf( entity, "origin" ); here && !entity.text( "target" ).empty() ) {
					for ( const auto& other : context.nodeEntities ) {
						if ( &other == &entity || limen::string::lowercase( other.text( "classname" ) ) != "func_ladderendpoint" || other.text( "targetname" ) != entity.text( "target" ) ) continue;
						// (each names the other: the lower one makes it)
						const auto there = pointOf( other, "origin" );
						const bool mutual = other.text( "target" ) == entity.text( "targetname" ) && !entity.text( "targetname" ).empty();
						if ( there && ( !mutual || here->z < there->z ) ) impl::attachUseableLadder( context, *here, *there, builder );
						break;
					}
				}
			}
			node.mesh = -1;

			// parse origin
			auto origin = entity.text( "origin" );
			if ( origin != "" ) {
				auto position = impl::triple( origin );
				if ( ext::valve::describesItem( classname ) || classname.starts_with( "prop_physics" ) || classname == "item_item_crate" ) position = impl::unstuck( context, position, classname );
				else if ( classname == "point_energy_ball_launcher" ) {
					const auto pyr = impl::triple( entity.text( "angles" ) ) * DEG_2_RAD; // (Source's AngleVectors: its forward)
					const pod::Vector3f way = { std::cos( pyr.x ) * std::cos( pyr.y ), std::cos( pyr.x ) * std::sin( pyr.y ), -std::sin( pyr.x ) };
					position = impl::unstuckLauncher( context, position, way, (float) entity.number( "ballradius", 12.0 ) );
				}
				builder.position( impl::convertPos( position ) );
			}

			// parse angles
			auto angles = entity.text( "angles" );
			if ( angles != "" ) {
				// (Source's yaw and roll turn the other way in engine axes, which mirror Source's (convertPos); its pitch, about the mirrored left, does not: a
				// pitched one was turned over, Portal's clock its back to the room)
				const auto pyr = impl::triple( angles ) * DEG_2_RAD;
				builder.orientation( limen::quaternion::euler( pyr.x, -pyr.y, -pyr.z ) );
			}

			// parse model: a weapon's or an item's its own (ext::valve::describeItem)
			if ( entity.text( "model" ).empty() ) if ( const auto world = ext::valve::itemModel( classname ); !world.empty() ) entity.keys["model"] = world;
			if ( entity.text( "model" ).empty() ) if ( const auto own = ext::valve::portal::modelOf( classname ); !own.empty() ) entity.keys["model"] = own;
			auto model = entity.text( "model" );
			if ( classname == "hostage_entity" ) model.clear();
			if ( !ext::valve::clipsOf( entity ).empty() ) model.clear(); // an animated prop imports its model on its own, see describeEntity
			// so does an NPC (ext::valve::npcModel): the map's copy of its model was drawn too, unskinned, in its bind pose where it stands (Breen's
			// A-pose about him in his broadcast room, the A-posed queue citizens that came alive as they were pushed out of it)
			if ( ext::valve::describesNpc( classname ) ) model.clear();
			if ( model.length() > 4 && model.ends_with(".mdl") && origin != "" ) impl::attachAmbient( context, builder, impl::triple( origin ) );
			if ( classname == "worldspawn" ) {
				node.mesh = context.modelToMesh[0]; // implicitly bind to model 0
				limen::graph::describeWorld( import, node ); // a static body of its mesh, its regions its clusters
				entity.bodied = true;
			} else if ( model.starts_with("*") ) {
				int modelID = std::stoi( model.substr(1) );
				// (an illusionary drawn by none (rendermode 10: kRenderNone), as HL2's windows' lighting panels, lit for the bake alone, or an areaportal
				// window's stand-in is nothing: it meets nothing either)
				const bool nothing = classname == "func_illusionary" && ( entity.number( "rendermode", 0.0 ) == 10.0 || standIns.count( entity.text( "targetname" ) ) );
				if ( 0 <= modelID && modelID < context.modelToMesh.size() && !nothing ) {
					node.mesh = context.modelToMesh[modelID];
				}
				if ( nothing ) entity.bodied = true; // (no body to give it)
				if ( classname == "func_ladder" && 0 <= modelID && modelID < (int) context.models.size() ) impl::attachLadder( import, context, modelID, builder );
			} else if ( model.length() > 4 && model.ends_with(".mdl") ) {
				// a variant per body and skin: a static prop's from the lump, an entity's from its keys
				const int32_t body = (int32_t) entity.number( "body", entity.number( "SetBodyGroup", 0.0 ) ), skin = (int32_t) entity.number( "skin", 0.0 );
				const auto variant = ext::valve::mdlVariant( model, body, skin );
				// the other skins the map shows it with (Skin), each a mesh of the world's beside it (limen::AnimatedBehavior draws with them)
				for ( const int32_t other : ext::valve::skinsOf( entity ) ) {
					const auto shown = ext::valve::mdlVariant( model, body, other );
					if ( other != skin && std::find( graphModel.meshes.begin(), graphModel.meshes.end(), shown ) == graphModel.meshes.end() ) ext::valve::loadMdl( import, model, body, other, &context.modelBodies[shown] );
				}
				auto it = std::find(graphModel.meshes.begin(), graphModel.meshes.end(), variant);
				if ( it == graphModel.meshes.end() ) {
					auto meshID = graphModel.meshes.size();
					if ( ext::valve::loadMdl(import, model, body, skin, &context.modelBodies[variant]) ) {
						node.mesh = meshID;
					} else {
						limen::stl::string model = "models/error.mdl";
						auto it = std::find(graphModel.meshes.begin(), graphModel.meshes.end(), model);

						if ( it != graphModel.meshes.end() ) {
							node.mesh = (int32_t)std::distance(graphModel.meshes.begin(), it);
						} else if ( ext::valve::loadMdl( import, model, 0, 0, &context.modelBodies[model] ) ) {
							node.mesh = (int32_t)(graphModel.meshes.size() - 1);
						} else {
							node.mesh = -1;
						}
					}
				} else {
					node.mesh = (int32_t)std::distance(graphModel.meshes.begin(), it);
				}
				// its model's body
				if ( 0 <= node.mesh && node.mesh < (int32_t) graphModel.meshes.size() ) if ( const auto found = context.modelBodies.find( graphModel.meshes[node.mesh] ); found != context.modelBodies.end() ) entity.model = found->second;
			}

			// parse lighting info
			if ( classname.starts_with("light") ) {
				pod::Vector3f color = { 1.0f, 1.0f, 1.0f };
				float intensity = 200.0f, range = 0.0f;
				float attenuation[3] = {};

				// read color and intensity
				auto _light = entity.text( "_light" );
				if ( _light != "" ) {
					// to-do: do not use stringstream
					std::istringstream stream(_light);
					color = { 255.0f, 255.0f, 255.0f };

					stream >> color.x >> color.y >> color.z;
					// linear, as VRAD takes it (LightForString: pow( c / 255, 2.2 )) and as the sun's and `_ambient` are read
					color = { std::pow( color.x / 255.0f, 2.2f ), std::pow( color.y / 255.0f, 2.2f ), std::pow( color.z / 255.0f, 2.2f ) };

					if (!(stream >> intensity)) intensity = 200.0f;
				}
				// to-do: read range
				// 0.2 was found with a unit of 0.07 m: falloff is squared so a smaller world needs lights weaker by its square, and range follows power
				const float found = 0.07f;
				// the named brightness is at 100 units (0 for distances), the factor converts that to the one at 0
				const auto falloff = ext::valve::lightFalloff( (float) entity.number( "_constant_attn", 0.0 ), (float) entity.number( "_linear_attn", 0.0 ), (float) entity.number( "_quadratic_attn", 0.0 ), (float) entity.number( "_fifty_percent_distance", 0.0 ), (float) entity.number( "_zero_percent_distance", 0.0 ) );
				if ( falloff.keyed ) {
					const float cutoff = 0.005f;
					// shader's is 1 / (c + l d + q d^2) with d in metres, the compiler's is d in map units: the default's 1 / d^2 has 0.0254^2 of that
					// so its power is the default's over that, and `scale` over the default's 10000
					intensity *= 0.2f / ( found * found ) * falloff.scale / 10000.0f;
					// shader units are metres, a map unit is `sourceToMeters` of one
					attenuation[0] = falloff.constant; attenuation[1] = falloff.linear / impl::sourceToMeters; attenuation[2] = falloff.quadratic / ( impl::sourceToMeters * impl::sourceToMeters );
					range = ext::valve::lightRange( falloff, cutoff / std::max( intensity, 1.0e-6f ), 4000.0f ) * impl::sourceToMeters; // the limit: 4000 Source units
				} else {
					intensity *= 0.2f * ( impl::sourceToMeters / found ) * ( impl::sourceToMeters / found ); // scale down
				}
				// a point light as bright as in source, scaled later by its graph; spot cones and suns: ext::valve::describeEntity
				builder.prefab( "/light.json" ).set( "light.type", limen::LightBehavior::POINT ).set( "light.color", color ).set( "light.power", intensity );
				if ( attenuation[0] + attenuation[1] + attenuation[2] > 0.0f ) builder.set( "light.attenuation", attenuation );
				if ( range > 0.0f ) builder.set( "light.range", range );
			}

			// parse parent
			if ( const auto* targetname = entity.key( "targetname" ); targetname && !targetname->empty() ) targets[*targetname] = nodeID;

			// the engine classes its keys describe: movers, buttons, relays, triggers...
			{
				pod::AABB bounds; bool bounded = false, touched = false;
				if ( model.starts_with("*") ) {
					const int modelID = std::atoi( model.c_str() + 1 );
					if ( 0 <= modelID && modelID < (int) context.models.size() ) {
						bounds = { context.models[modelID].mins, context.models[modelID].maxs }; bounded = true;
						touched = modelID > 0 && impl::hasMaterial( import, context, modelID, ext::valve::TRIGGER_MATERIAL );
						// (made of clip brushes alone: only characters meet it, block_crazy_acrobats; a shot, a portal go through)
						constexpr int32_t SOLID = 0x1 | 0x2 | 0x8 | 0x4000 | 0x2000000, CLIPS = 0x10000 | 0x20000;
						const int32_t contents = modelID > 0 ? impl::modelContents( context, modelID ) : 0;
						entity.clip = ( contents & CLIPS ) && !( contents & SOLID );
					}
				}
				if ( ext::valve::describesClass( classname ) || touched ) ext::valve::describeClass( import, node, entity, bounded ? &bounds : NULL, touched );
				ext::valve::describeEntity( import, (int32_t) nodeID, entity );
			}

			// to-do: add additional parsing
		}

		// re-parent entities
		limen::stl::unordered_map<int32_t, limen::stl::string> parentnames;
		for ( auto nodeID : graphModel.root.children ) {
			const auto* named = 0 <= nodeID && nodeID < (int32_t) context.nodeEntities.size() ? context.nodeEntities[nodeID].key( "parentname" ) : NULL;
			if ( named && !named->empty() ) parentnames[nodeID] = *named;
		}
		limen::stl::unordered_map<int32_t, pod::Transform<>> placed;
		for ( auto nodeID : graphModel.root.children ) if ( nodeID < context.nodeEntities.size() && context.nodeEntities[nodeID].placed ) placed[nodeID] = *context.nodeEntities[nodeID].placed;
		ext::valve::parentEntities( import, parentnames, targets, placed );
	}

	// AnimatedTexture: `animatedtextureframerate` frames a second (15 unsaid); TextureScroll: `texturescrollrate` uv a second along `texturescrollangle` degrees
	void animateTexture( limen::graph::ImportContext& import, limen::graph::Resources& resources, const ext::valve::Vmt& vmt, const limen::stl::string& key, pod::Image& image, limen::stl::vector<limen::graph::TextureAnimation>& animations ) {
		const auto proxy = []( const char* name, size_t n ) { return n == 1 ? FMT_FORMAT( "proxies/{}/", name ) : FMT_FORMAT( "proxies/{}{}/", name, n ); };
		limen::graph::TextureAnimation animation;
		animation.texture = key;
		animation.frames = { key };
		// the VTF's frames as images of their own, the first its own
		const auto split = [&]() {
			const size_t bytes = (size_t) image.size.x * image.size.y * ( image.bpp / 8 );
			if ( image.layers < 2 || bytes == 0 || image.pixels.size() < bytes * image.layers ) return false;
			auto& model = limen::graph::ownModel( import );
			for ( size_t frame = 1; frame < image.layers; ++frame ) {
				const auto name = FMT_FORMAT( "{}@frame{}", key, frame );
				auto& out = resources.images[name].data;
				out = {};
				out.size = image.size; out.bpp = image.bpp; out.channels = image.channels; out.format = image.format;
				out.pixels.assign( image.pixels.begin() + frame * bytes, image.pixels.begin() + ( frame + 1 ) * bytes );
				if ( std::find( model.images.begin(), model.images.end(), name ) == model.images.end() ) model.images.emplace_back( name );
				animation.frames.emplace_back( name );
			}
			image.pixels.resize( bytes );
			image.layers = 1;
			return true;
		};
		for ( size_t n = 1; vmt.has( proxy( "animatedtexture", n ) ); ++n ) {
			const auto at = proxy( "animatedtexture", n );
			if ( vmt.text( at + "animatedtexturevar" ) != "$basetexture" ) continue;
			const float rate = vmt.number( at + "animatedtextureframerate", 15.0f );
			if ( !( rate > 0.0f ) || !split() ) break;
			animation.seconds = 1.0f / rate;
			break;
		}
		// ToggleTexture and MaterialModify: still at its $frame until told another (env_texturetoggle, material_modify_control)
		const bool toggles = vmt.has( proxy( "toggletexture", 1 ) ) && vmt.text( proxy( "toggletexture", 1 ) + "toggletexturevar" ) == "$basetexture";
		if ( animation.frames.size() == 1 && ( toggles || vmt.has( proxy( "materialmodify", 1 ) ) ) && split() ) {
			animation.seconds = 0.0f;
			animation.frame = std::max( 0, (int32_t) vmt.number( "$frame", 0.0f ) );
		}
		for ( size_t n = 1; vmt.has( proxy( "texturescroll", n ) ); ++n ) {
			const auto at = proxy( "texturescroll", n );
			if ( vmt.text( at + "texturescrollvar" ) != "$basetexturetransform" ) continue;
			const float rate = vmt.number( at + "texturescrollrate", 1.0f ), angle = vmt.number( at + "texturescrollangle", 0.0f ) * 3.14159265f / 180.0f;
			animation.scroll = { rate * std::cos( angle ), rate * std::sin( angle ) };
			break;
		}
		if ( animation.frames.size() > 1 || animation.scroll.x != 0.0f || animation.scroll.y != 0.0f ) animations.emplace_back( std::move( animation ) );
	}

	void loadMaterialImages( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::Vmts& vmts, impl::Water* volumes ) {
		limen::stl::vector<uint8_t> missing_pixels = { 255, 0, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 0, 255, 255 };
		limen::stl::vector<limen::graph::TextureAnimation> animations;
		limen::stl::vector<limen::graph::MaterialAnimation> swings; // (materials' colours their Sine proxies swing)
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> feeds; // images that show a camera's feed, `images.feeds`
		auto& surfaces = limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial;
		static const ext::valve::Vmt none;
		// the loop adds materials, a range-for over a growing vector is a use after free
		auto& model = limen::graph::ownModel( import );
		const size_t materialCount = model.materials.size();
		for ( size_t materialIndex = 0; materialIndex < materialCount; ++materialIndex ) {
			const auto matName = model.materials[materialIndex];
			if ( matName.ends_with( impl::FULLBRIGHT ) || matName.find( impl::TOGGLED ) != limen::stl::string::npos ) continue; // a copy, finished later by fullbrightMaterials, toggledMaterials
			auto vtfPath = FMT_FORMAT("materials/{}.vtf", matName);
			auto& image = resources.images[matName].data;
			auto& material = resources.materials[matName];

			if ( !image.pixels.empty() ) continue; // made already (the sky's cube, a cubemap): it has no vmt to read
			const auto* read = vmts.of( matName );
			const auto& vmt = read ? *read : none;
			// opaque unless the vmt sets a mode: basealpha is often not opacity, $basealphaenvmapmask, $selfillum
			material.modeAlpha = pod::Material::AlphaMode::OPAQUE;
			bool liquid = false, refract = false;
			const auto shader = vmt.text( "shader" );
			if ( !read ) goto PEETAH;
			// its footstep and impact surface; a model's own wins, see loadMdl
			if ( !surfaces.count( matName ) ) surfaces[matName] = vmt.text( "$surfaceprop", "default" ); // the game's fallback when unset

			material.factorMetallic = vmt.number( "$metalness", 0.0f );
			material.factorRoughness = vmt.number( "$roughness", 1.0f );

			if ( vmt.number( "$phong" ) == 1 ) {
				material.factorRoughness = std::min(material.factorRoughness, 0.5f);
			}
			// a slime's surface (a lightmapped material vbsp makes a slime volume of: Portal's goo) is a liquid's, smooth: what it reflects ripples
			// with its scrolling bumps
			if ( vmt.number( "%compileslime" ) != 0 && !vmt.has( "$roughness" ) ) material.factorRoughness = 0.15f;
			material.modeAlpha = impl::alphaModeOf( vmt );
			// UnlitGeneric is drawn as its colour, whatever lights it; so are a monitor's (UnlitTwoTexture: its base times its $texture2; MonitorScreen)
			if ( shader == "unlitgeneric" || shader == "unlittwotexture" || shader == "monitorscreen" ) material.flags |= pod::Material::Flags::UNLIT;
			else material.flags &= ~pod::Material::Flags::UNLIT;
			if ( material.modeAlpha == pod::Material::AlphaMode::MASK ) material.factorAlphaCutoff = vmt.number( "$alphatestreference", 0.5f );
			if ( vmt.number( "$nocull" ) == 1 ) {
				material.modeCull = pod::Material::CullMode::NONE;
			}
			// tint, $color or a model's $color2, and opacity, $alpha, multiply its texture; each as a Sine proxy swings it (materials.animated, its middle
			// until it plays: Source's monitors' layers, a red, a green, a blue, greys, summed, flickering)
			{
				const pod::Vector4f before = material.colorBase;
				struct Swung { int32_t of, channel; float min, max, period, offset; };
				limen::stl::vector<Swung> swung;
				float tints[2][3] = { { 1, 1, 1 }, { 1, 1, 1 } }, alpha = vmt.number( "$alpha", 1.0f );
				for ( int k = 0; k < 2; ++k ) {
					float read[3];
					if ( ext::valve::colorOf( vmt.text( k == 0 ? "$color" : "$color2" ), read, 16.0f ) ) for ( int i = 0; i < 3; ++i ) tints[k][i] = read[i];
				}
				for ( size_t n = 1; n < 16; ++n ) {
					const auto at = n == 1 ? limen::stl::string( "proxies/sine/" ) : FMT_FORMAT( "proxies/sine{}/", n );
					if ( !vmt.has( at ) ) continue;
					const float low = vmt.number( at + "sinemin", 0.0f ), high = vmt.number( at + "sinemax", 1.0f ), middle = ( low + high ) * 0.5f;
					const float period = vmt.number( at + "sineperiod", 1.0f ), offset = vmt.number( at + "timeoffset", 0.0f );
					const auto into = vmt.text( at + "resultvar" );
					if ( into == "$alpha" ) { alpha = middle; swung.push_back( { 2, 3, low, high, period, offset } ); continue; }
					for ( int k = 0; k < 2; ++k ) {
						const limen::stl::string name = k == 0 ? "$color" : "$color2";
						if ( into == name ) { for ( int i = 0; i < 3; ++i ) tints[k][i] = middle; swung.push_back( { k, -1, low, high, period, offset } ); }
						else for ( int i = 0; i < 3; ++i ) if ( into == FMT_FORMAT( "{}[{}]", name, i ) ) { tints[k][i] = middle; swung.push_back( { k, i, low, high, period, offset } ); }
					}
				}
				for ( int k = 0; k < 2; ++k ) for ( int i = 0; i < 3; ++i ) material.colorBase[i] *= tints[k][i];
				material.colorBase[3] *= std::clamp( alpha, 0.0f, 1.0f );
				// (each swing times what else multiplies its channel: the colour before, the other tint; all three of a colour's by the first's)
				for ( const auto& w : swung ) {
					limen::graph::MaterialAnimation swing;
					swing.material = matName; swing.channel = w.channel;
					swing.min = w.min; swing.max = w.max; swing.period = w.period; swing.offset = w.offset;
					const int32_t c = w.channel < 0 ? 0 : w.channel;
					swing.scale = c == 3 ? before[3] : before[c] * tints[w.of == 0 ? 1 : 0][c];
					swings.emplace_back( std::move( swing ) );
				}
			}
			liquid = ext::valve::isWater( vmt.text( "shader" ), (int) vmt.number( "%compilewater" ), vmt.has( "$abovewater" ) );
			if ( liquid ) {
				const auto water = ext::valve::water( vmt.text( "$color" ), vmt.text( "$fogcolor" ), vmt.number( "$fogend", 0.0f ), vmt.number( "$abovewater", 1 ) != 0 );
				// fog seen from within: `$fogcolor`, `$fogend` of the liquid beneath the surface, else the first that sets it
				if ( volumes ) for ( size_t i = 0; i < volumes->media.size(); ++i ) {
					if ( volumes->fogged[i] && water.above ) continue;
					volumes->media[i].fog = pod::Vector3f{ water.fogColor[0], water.fogColor[1], water.fogColor[2] };
					volumes->media[i].fogEnd = water.fogEnd;
					volumes->fogged[i] = 1;
				}
				material.modeAlpha = pod::Material::AlphaMode::BLEND;
				material.colorBase = { water.tint[0], water.tint[1], water.tint[2], 0.75f };
				material.factorMetallic = 0.0f;
				material.factorRoughness = 0.04f;
				material.factorTransmission = 1.0f;
				material.factorIor = 1.333f;
				material.factorThickness = 0.0f;
				material.factorAbsorption = { water.absorption[0], water.absorption[1], water.absorption[2], water.fogEnd };
				material.modeCull = pod::Material::CullMode::DEFAULT;
				if ( volumes && !volumes->sky.empty() ) {
					const auto& sky = volumes->sky;
					const auto it = std::find( model.textures.begin(), model.textures.end(), sky );
					if ( it != model.textures.end() ) material.indexCubemap = (int32_t) std::distance( model.textures.begin(), it );
				}
			}

			// Refract's glass: no base of its own, what is behind seen through it darkened by its tint (an sRGB colour) and its envmap's reflection over
			// it: a pane of its tint over what is behind, letting through as much as its tint does, bent by its $normalmap where light is traced
			refract = vmt.text( "shader" ) == "refract";
			if ( refract ) {
				float tint[3] = { 1.0f, 1.0f, 1.0f };
				ext::valve::colorOf( vmt.text( "$refracttint" ), tint );
				for ( float& c : tint ) c = std::pow( c, 2.2f );
				material.modeAlpha = pod::Material::AlphaMode::BLEND;
				material.colorBase = { tint[0], tint[1], tint[2], std::clamp( 1.0f - ( tint[0] + tint[1] + tint[2] ) / 3.0f, 0.1f, 0.6f ) };
				material.factorMetallic = 0.0f;
				material.factorRoughness = 0.05f;
				material.factorTransmission = 1.0f;
				material.factorIor = 1.5f;
			}

			// self-illuminated; an additive material's selfillum mask emits nothing
			if ( material.modeAlpha == pod::Material::AlphaMode::EMISSIVE ) material.colorEmissive = { 1.0f, 1.0f, 1.0f, 1.0f };
			// cubemap
			if ( !vmt.text( "$envmap" ).empty() ) {
				// its light added at its tint, whatever its roughness, as Source's envmap term (a liquid's is the water's own)
				if ( !liquid ) {
					const auto envmap = ext::valve::envmapOf( vmt.text( "shader" ), vmt.text( "$envmaptint" ), vmt.number( "$envmapcontrast", 0.0f ) );
					material.colorReflection = { envmap.tint[0], envmap.tint[1], envmap.tint[2], envmap.contrast };
					material.flags |= pod::Material::Flags::TINTED_REFLECTION;
				}
				// env_cubemap: the nearest reflection probe, a world face's own (findClosestCubemap), a model's its object's (limen::renderer::setProbe)
				const auto envmapName = vmt.text( "$envmap" );
				if ( envmapName != "env_cubemap" ) material.indexCubemap = impl::vtfTexture( import, resources, envmapName, limen::renderer::TextureKind::CUBE );
			}
			// a self-shadowing bump map (Source's $ssbump): its normal map, and the share of its face's flat lightmap it lets in as its occlusion (Source
			// lights it by three bumped lightmaps, of which a flat one is the mean)
			if ( vmt.number( "$ssbump" ) == 1 && !vmt.text( "$bumpmap" ).empty() ) {
				const auto bumpName = vmt.text( "$bumpmap" );
				const auto normalName = bumpName + "#ssbump-normal", occlusionName = bumpName + "#ssbump-occlusion";
				if ( resources.images.map.count( normalName ) > 0 && resources.images.map.count( occlusionName ) > 0 ) {
					material.indexNormal = impl::textureOf( import, normalName );
					material.indexOcclusion = impl::textureOf( import, occlusionName );
				} else {
					pod::Image bump;
					if ( ext::valve::loadVtf( bump, FMT_FORMAT( "materials/{}.vtf", bumpName ) ) ) {
						int32_t normalID = -1, occlusionID = -1;
						impl::addMaterial( import, normalName, normalID );
						impl::addMaterial( import, occlusionName, occlusionID );
						if ( impl::ssbumpMaps( bump, resources.images[normalName].data, resources.images[occlusionName].data ) ) {
							material.indexNormal = normalID;
							material.indexOcclusion = occlusionID;
							material.factorOcclusion = 1.0f;
						}
					}
				}
			// normal map
			} else if ( !vmt.text( liquid || refract ? "$normalmap" : "$bumpmap" ).empty() ) {
				material.indexNormal = impl::vtfTexture( import, resources, vmt.text( liquid || refract ? "$normalmap" : "$bumpmap" ) );
			}
			// its normal map scrolled as a TextureScroll over $bumptransform says (a liquid's ripples: Portal's goo), once a normal map
			if ( material.indexNormal >= 0 ) {
				const auto bump = vmt.text( liquid || refract ? "$normalmap" : "$bumpmap" );
				for ( size_t n = 1; !bump.empty(); ++n ) {
					const auto at = n == 1 ? limen::stl::string( "proxies/texturescroll/" ) : FMT_FORMAT( "proxies/texturescroll{}/", n );
					if ( !vmt.has( at ) ) break;
					if ( vmt.text( at + "texturescrollvar" ) != "$bumptransform" ) continue;
					if ( std::any_of( animations.begin(), animations.end(), [&]( const auto& a ) { return a.texture == bump; } ) ) break;
					const float rate = vmt.number( at + "texturescrollrate", 1.0f ), angle = vmt.number( at + "texturescrollangle", 0.0f ) * 3.14159265f / 180.0f;
					limen::graph::TextureAnimation animation;
					animation.texture = bump;
					animation.frames = { bump };
					animation.scroll = { rate * std::cos( angle ), rate * std::sin( angle ) };
					animations.emplace_back( std::move( animation ) );
					break;
				}
			}
			// metallic/roughness/occlusion map
			if ( !vmt.text( "$mrao" ).empty() ) material.indexMetallicRoughness = impl::vtfTexture( import, resources, vmt.text( "$mrao" ) );
			// effect masks: reflection in the base's or normal map's alpha (Refract's always), or $envmapmask's red; tint by base alpha, a model's
			// $blendtintbybasealpha
			if ( vmt.number( "$basealphaenvmapmask" ) == 1 ) material.maskReflection = pod::Material::Mask::ALBEDO_A;
			else if ( ( vmt.number( "$normalmapalphaenvmapmask" ) == 1 || refract ) && material.indexNormal >= 0 ) material.maskReflection = pod::Material::Mask::NORMAL_A;
			else if ( !vmt.text( "$envmapmask" ).empty() ) {
				material.indexMask = impl::vtfTexture( import, resources, vmt.text( "$envmapmask" ) );
				if ( material.indexMask >= 0 ) material.maskReflection = pod::Material::Mask::R;
			}
			if ( vmt.number( "$blendtintbybasealpha" ) == 1 ) material.maskTint = pod::Material::Mask::ALBEDO_A;
			// blended toward by vertex alpha, a displacement's $basetexture2 and $bumpmap2
			for ( const auto& [ key, slot ] : { std::pair<const char*, int32_t pod::Material::*>{ "$basetexture2", &pod::Material::indexBlendAlbedo }, { "$bumpmap2", &pod::Material::indexBlendNormal } } ) {
				if ( !vmt.text( key ).empty() ) material.*slot = impl::vtfTexture( import, resources, vmt.text( key ) );
			}
			// its detail (Source's $detail): over its base at $detailscale times its coordinates, as much as $detailblendfactor, by $detailblendmode
			// (0 mod2x, 1 added, 2 over it by its alpha, 3 toward it; the self-lit ones of 5 and 6 as added)
			if ( !vmt.text( "$detail" ).empty() ) {
				material.indexDetail = impl::vtfTexture( import, resources, vmt.text( "$detail" ) );
				if ( material.indexDetail >= 0 ) {
					material.factorDetailScale = vmt.number( "$detailscale", 4.0f );
					material.factorDetail = vmt.number( "$detailblendfactor", 1.0f );
					const int mode = (int) vmt.number( "$detailblendmode", 0.0f );
					material.modeDetail = mode == 2 || mode == 3 ? mode : mode == 0 ? pod::Material::DetailMode::MOD2X : pod::Material::DetailMode::ADD;
				}
			}
			// an eye's iris (the eyes shader's $iris): over its eyeball by its alpha, at its second coordinates, where readMdl projects it
			if ( shader == "eyes" && !vmt.text( "$iris" ).empty() && material.indexDetail < 0 ) {
				material.indexDetail = impl::vtfTexture( import, resources, vmt.text( "$iris" ) );
				if ( material.indexDetail >= 0 ) {
					material.modeDetail = pod::Material::DetailMode::OVER;
					material.factorDetail = 1.0f;
					material.flags |= pod::Material::Flags::DETAIL_AT_ST;
				}
			}
			// UnlitTwoTexture's second texture: its base times it (a screen's scanlines, scrolled by its TextureScroll of $texture2transform)
			if ( ( shader == "unlittwotexture" || shader == "monitorscreen" ) && !vmt.text( "$texture2" ).empty() && material.indexDetail < 0 ) {
				const auto second = vmt.text( "$texture2" );
				material.indexDetail = impl::vtfTexture( import, resources, second );
				if ( material.indexDetail >= 0 ) {
					material.modeDetail = pod::Material::DetailMode::MULTIPLY;
					material.factorDetail = 1.0f;
					material.factorDetailScale = 1.0f;
					for ( size_t n = 1; n < 16; ++n ) {
						const auto at = n == 1 ? limen::stl::string( "proxies/texturescroll/" ) : FMT_FORMAT( "proxies/texturescroll{}/", n );
						if ( !vmt.has( at ) ) break;
						if ( vmt.text( at + "texturescrollvar" ) != "$texture2transform" ) continue;
						if ( std::any_of( animations.begin(), animations.end(), [&]( const auto& a ) { return a.texture == second; } ) ) break;
						const float rate = vmt.number( at + "texturescrollrate", 1.0f ), angle = vmt.number( at + "texturescrollangle", 0.0f ) * 3.14159265f / 180.0f;
						limen::graph::TextureAnimation animation;
						animation.texture = second;
						animation.frames = { second };
						animation.scroll = { rate * std::cos( angle ), rate * std::sin( angle ) };
						animations.emplace_back( std::move( animation ) );
						break;
					}
				}
			}
			// a camera's feed (_rt_Camera: what a point_camera draws, limen::FeedBehavior): black until one draws into it, then what it drew
			if ( vmt.text( "$basetexture" ) == "_rt_camera" ) {
				feeds[matName] = "_rt_camera";
				limen::stl::vector<uint8_t> black = { 0, 0, 0, 255 };
				limen::image::load( image, black, { 1, 1 }, 8, 4 );
				continue;
			}
			// albedo map
			if ( !vmt.text( "$basetexture" ).empty() ) {
				vtfPath = FMT_FORMAT("materials/{}.vtf", vmt.text( "$basetexture" ));
				if ( ext::valve::loadVtf( image, vtfPath ) ) {
					impl::animateTexture( import, resources, vmt, matName, image, animations );
					continue;
				}
			}
			// a liquid or a refracting pane has no base texture, white so only lighting and tint show
			if ( liquid || refract ) {
				limen::stl::vector<uint8_t> white = { 255, 255, 255, 255 };
				limen::image::load( image, white, { 1, 1 }, 8, 4 );
				continue;
			}

		PEETAH:
			limen::image::load( image, missing_pixels, { 2, 2 }, 8, 4 );
		}
		// tool materials are not drawn: nodraw, clips, triggers, skip...
		for ( const auto& name : model.materials ) {
			if ( !name.starts_with( "tools/" ) ) continue;
			auto& material = resources.materials[name];
			material.colorBase.w = 0.0f;
			material.modeAlpha = pod::Material::AlphaMode::MASK;
			material.factorAlphaCutoff = 1.0f;
			material.indexAlbedo = -1;
		}
		impl::toggledMaterials( import, resources, animations );
		if ( !animations.empty() ) limen::graph::builderOf( import ).set( "textures.animated", animations );
		// (its copies swing as it does: `<material>|fullbright`, a toggle's)
		if ( !swings.empty() ) {
			const size_t own = swings.size();
			for ( const auto& name : model.materials ) {
				const size_t bar = name.find( '|' );
				if ( bar == limen::stl::string::npos ) continue;
				for ( size_t i = 0; i < own; ++i ) if ( name.compare( 0, bar, swings[i].material ) == 0 && swings[i].material.size() == bar ) { auto copy = swings[i]; copy.material = name; swings.emplace_back( std::move( copy ) ); }
			}
			limen::graph::builderOf( import ).set( "materials.animated", swings );
		}
		if ( !feeds.empty() ) limen::graph::builderOf( import ).set( "images.feeds", feeds );
	}
}

namespace {
	// what the map reads by name besides the game's archives: its pakfile, and on disk the game folder it is in (the one holding its maps/), where
	// Source finds a map's loose materials, whichever scene loads it
	struct Content { limen::vfs::Mount pakfile, game; };
	std::shared_ptr<Content> contentOf( const limen::stl::string& filename, limen::stl::vector<uint8_t>& bytes ) {
		static std::mutex mutex;
		static limen::stl::unordered_map<limen::stl::string, std::weak_ptr<Content>> mounted;
		std::lock_guard<std::mutex> lock( mutex );
		auto& slot = mounted[filename];
		if ( auto shared = slot.lock() ) return shared;
		auto shared = std::make_shared<Content>();
		auto pakfile = limen::vfs::mount( ext::zlib::createZipMount( FMT_FORMAT( "pakfile://{}", filename ), bytes, 1000 ), true );
		shared->pakfile = pakfile; // the shared copies unmount them with the map's last graph
		pakfile.temp = false;
		auto folder = limen::io::directory( filename );
		if ( limen::string::lowercase( folder ).ends_with( "maps/" ) ) folder = limen::io::directory( folder.substr( 0, folder.size() - 1 ) );
		if ( limen::vfs::isPhysical( folder ) ) {
			auto game = limen::vfs::mount( limen::vfs::createDiskMount( "bspgame://" + limen::vfs::resolveBase( folder ), 150 ), true );
			shared->game = game;
			game.temp = false;
		}
		slot = shared;
		return shared;
	}
	// one brush model alone, as the map has it about its entity's origin (a template's brush entity made again: ext::valve::gatherTemplates): its
	// faces, their lightmaps' atlas and its materials; its mesh and atlas named under the graph's key, its materials as the map's (the same images)
	void readBrush( limen::graph::ImportContext& import, limen::graph::Resources& resources, impl::BspContext& context, int32_t m ) {
		auto& model = limen::graph::ownModel( import );
		model.nodes.resize( 1 );
		model.root.children.emplace_back( 0 );
		limen::graph::builderOf( import, 0 ).name( FMT_FORMAT( "*{}", m ) );
		if ( m <= 0 || m >= (int32_t) context.models.size() ) { LIMEN_MSG_ERROR( "{}: no brush model *{}", model.uri, m ); return; }
		impl::readMaterials( import, resources, context, m );
		const auto faceLightmaps = impl::readLightmaps( context );
		limen::stl::unordered_map<uint64_t, impl::Meshlet> meshlets, skybox, added;
		limen::stl::unordered_map<int32_t, impl::Meshlet> water;
		impl::gatherModelFaces( import, context, m, meshlets, skybox, water, added );
		if ( !meshlets.empty() ) {
			const limen::stl::string key = model.key.empty() ? "" : model.key + ":";
			const auto name = key + FMT_FORMAT( "model_{}", m );
			model.nodes[0].mesh = (int32_t) model.meshes.size();
			model.meshes.emplace_back( name );
			context.compiling = m;
			impl::compileBrushModel( import, resources, context, key + FMT_FORMAT( "lightmap.model_{}", m ), faceLightmaps, meshlets, resources.meshes[name], resources.primitives[name] );
			context.compiling = -1;
		}
		impl::loadMaterialImages( import, resources, context.vmts, NULL );
		impl::fullbrightMaterials( import, resources );
		impl::describeSurfaces( import );
	}
}
void ext::valve::loadBsp( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	limen::stl::vector<uint8_t> buffer;
	if ( !limen::io::readAsBuffer(buffer, filename) ) {
		LIMEN_MSG_ERROR("Failed to read BSP data: {}", filename);
		return;
	}

	const impl::BspHeader* header = (const impl::BspHeader*)(buffer.data());
	if ( header->magic != 0x50534256 ) {
		LIMEN_MSG_ERROR("Invalid VBSP magic number: {:X}", header->magic);
		return;
	}
	// its game's files before another's of the same name, as long as it is what is played
	ext::valve::preferGameOf( filename );

	limen::graph::preprocess( import, filename );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );

	impl::BspContext context;
	impl::readLumps( buffer, header, context );

	// mounted once for all graphs of the map, unmounted with the last; a reloaded map loads before the old one is released
	auto content = ::contentOf( filename, context.pakfile );

	// one of its brush models alone
	if ( const auto asked = limen::graph::importerSettings<ext::valve::Import>( import ); asked.brush > 0 ) {
		::readBrush( import, resources, context, asked.brush );
		limen::graph::ownModel( import ).source = content;
		if ( filename.starts_with("valve://") && import.exporter.path.empty() && import.exporter.into.empty() ) import.exporter.enabled = false;
		import.importer.unwrap = limen::graph::Importer::NONE;
		limen::graph::builderOf( import ).set( "graph.baking.enabled", false ).set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::NONE );
		limen::graph::postprocess( import );
		return;
	}

	impl::loadCubemaps( import, resources, context, impl::mapNameOf( filename ) );
	// the game's navigation mesh from the vpks, read by the scene's navigation behavior, limen::NavBehavior
	{
		// packed into the map's description so it runs without the game's files: its .nav, else the ai node graph
		limen::stl::vector<uint8_t> bytes; limen::nav::Mesh mesh; limen::stl::string error, nav;
		for ( auto candidate : { FMT_FORMAT( "valve://maps/{}.nav", impl::mapNameOf( filename ) ), FMT_FORMAT( "valve://maps/graphs/{}.ain", impl::mapNameOf( filename ) ) } ) {
			if ( !limen::io::exists( candidate ) ) continue;
			nav = candidate;
			break;
		}
		if ( !nav.empty() && limen::io::readAsBuffer( bytes, nav ) ) {
			if ( ext::valve::loadNav( bytes, mesh, error ) ) {
				const auto packed = limen::nav::pack( mesh );
				limen::graph::builderOf( import ).set( "nav.mesh", limen::base64::encode( packed.data(), packed.size() ) );
			} else {
				LIMEN_MSG_ERROR( "Nav: {}: {}", nav, error );
				limen::graph::builderOf( import ).set( "nav.file", nav ); // what the scene's behavior may still try
			}
		}
	}
	impl::readMaterials( import, resources, context );
	// what takes no portal: Portal's faces compiled with SURF_NOPORTAL (0x20), by their material
	for ( const auto& texinfo : context.texinfos ) {
		if ( !( texinfo.flags & 0x20 ) || texinfo.texData < 0 || texinfo.texData >= (int32_t) context.texdataToMaterial.size() ) continue;
		const size_t material = context.texdataToMaterial[texinfo.texData];
		const auto& materials = limen::graph::ownModel( import ).materials;
		if ( material < materials.size() ) resources.materials[materials[material]].flags |= pod::Material::Flags::NO_PORTAL;
	}
	impl::readTextureLights( import, context );
	auto faceLightmaps = impl::readLightmaps( context );
	impl::readEntities( import, context );
	ext::valve::gatherInputs( context.nodeEntities ); // (what each is sent: a prop's clips and skins)
	impl::findToggled( context );
	impl::loadSkybox( import, resources, context );
	impl::findSkybox( import, context );
	impl::findFog( import, context );
	impl::findDecals( import, context );
	impl::readModels( import, resources, context, faceLightmaps );
	impl::compileWaterVolumes( import, context );
	impl::readStaticProps( import, context, buffer );
	impl::processNodes( import, context );
	impl::placeTextureLights( import, context );
	ext::valve::gatherTemplates( import, context.nodeEntities ); // (once every entity is described)
	impl::tagRegions( import, context );
	impl::toggleOverlays( import, resources, context );
	impl::loadMaterialImages( import, resources, context.vmts, &context.water );
	impl::describeTextureFrames( import, context );
	if ( 0 <= context.water.node && context.water.node < (int32_t) import.model->nodes.size() ) limen::graph::builderOf( import, context.water.node ).set( "medium", context.water.media );
	impl::compileDecals( import, resources, context, faceLightmaps );
	impl::fullbrightMaterials( import, resources );
	impl::describeSurfaces( import );
	auto& probes = limen::graph::ofHolder<pod::AmbientProbes>( import );
	impl::readAmbientProbes( context, probes, limen::graph::tokenOf( import ) );
	if ( const size_t count = limen::graph::ambient::count( probes, import.token ); count > 0 ) LIMEN_MSG_INFO("Ambient probes: {} ({:.1f} KiB)", count, count * sizeof(pod::AmbientProbes::Probe) / 1024.0);
	if ( const auto& layers = limen::graph::ofHolder<pod::LightLayers>( import ); !layers.empty() ) {
		size_t tiles = 0;
		for ( auto& pair : layers.atlases ) tiles += pair.second.size();
		LIMEN_MSG_INFO("Lightmaps with lights that change: {} tiles in {} atlases, {:.1f} KiB", tiles, layers.atlases.size(), layers.bytes() / 1024.0);
	}

	limen::graph::ownModel( import ).source = content; // keeps pakfile://<map>/... and its game folder readable for cubemaps and packed files while the map is loaded

	// disable postprocessing flags
	if ( filename.starts_with("valve://") && import.exporter.path.empty() && import.exporter.into.empty() ) import.exporter.enabled = false; // archives aren't written, only to `exporter.path` or into a pack
	import.importer.unwrap = limen::graph::Importer::NONE; // do not unwrap UVs for baking (we already have those)
	limen::graph::builderOf( import ).set( "graph.baking.enabled", false ).set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::NONE ); // it has its own lightmaps; said, so its export reads back the same

	limen::graph::postprocess( import );
}
// the reader for limen::graph::load and the asset system
static limen::init::Registration bspGraphReader( []{ limen::graph::registerReader( { "bsp" }, ext::valve::loadBsp ); }, []{ limen::graph::unregisterReader( { "bsp" } ); } );
#endif