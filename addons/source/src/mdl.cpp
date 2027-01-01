#if LIMEN_USE_VALVE
#include <limen/engine/portal/behavior.h>
#include <limen/ext/valve/import.h>
#include <limen/engine/graph/importer.h>
#include <limen/ext/valve/bsp.h>
#include <limen/utils/init/init.h>
#include <limen/ext/valve/mdl.h>
#include <limen/utils/math/quant.h>
#include <limen/ext/valve/vtf.h>
#include <limen/ext/valve/vpk.h>
#include <limen/ext/valve/common.h>
#include <limen/engine/animation/animator.h>
#include <limen/utils/mesh/algorithms.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/utils/io/vfs.h>
#include <cmath>
#include <cfloat>
#include <cstddef>
#include <cstring>
#include <unordered_set>

namespace impl {
#pragma pack(push, 1)
	struct mstudiomesh_t {
		int32_t material;
		int32_t modelindex;
		int32_t numvertices;
		int32_t vertexoffset;
		int32_t flexes;
		int32_t flexindex;
		int32_t materialtype;
		int32_t materialparam;
		int32_t meshid;
		pod::Vector3f center;
		int32_t vertexdata_ptr;
		int32_t vertexdata_lod[8];
		uint8_t pad[32];
	};

	struct mstudiomodel_t {
		char name[64];
		int32_t type;
		float boundingradius;
		int32_t nummeshes;
		int32_t meshindex;
		int32_t numvertices;
		int32_t vertexindex;
		int32_t tangentsindex;
		int32_t numattachments;
		int32_t attachmentindex;
		int32_t numeyeballs;
		int32_t eyeballindex;
		uint8_t pad[40];
	};

	// an eye (a mesh of materialtype 1, its materialparam this): a sphere about `org` in its bone's space, its iris projected on it facing
	// ahead (studiorender's R_StudioEyeballPosition)
	struct mstudioeyeball_t {
		int32_t sznameindex;
		int32_t bone;
		pod::Vector3f org;
		float zoffset;
		float radius;
		pod::Vector3f up;
		pod::Vector3f forward;
		int32_t texture;
		int32_t unused1;
		float iris_scale;
		int32_t unused2;
		uint8_t rest[104];
	};
	static_assert( sizeof(mstudioeyeball_t) == 172, "mstudioeyeball_t is 172 bytes in the files" );

	struct mstudiobodyparts_t {
		int32_t sznameindex;
		int32_t nummodels;
		int32_t base;
		int32_t modelindex;
	};

	struct mstudiobone_t {
		int32_t sznameindex;
		int32_t parent;
		int32_t bonecontroller[6];
		pod::Vector3f pos;
		pod::Vector4f quat;
		pod::Vector3f rot;
		pod::Vector3f posscale;
		pod::Vector3f rotscale;
		float poseToBone[12];
		pod::Vector4f qAlignment;
		int32_t flags;
		int32_t proctype;
		int32_t procindex;
		int32_t physicsbone;
		int32_t surfacepropidx;
		int32_t contents;
		int32_t unused[8];
	};
	static_assert( sizeof(mstudiobone_t) == 216, "mstudiobone_t is 216 bytes in the files" );

	struct vertexFileHeader_t {
		int32_t magic;
		int32_t version;
		int32_t checksum;
		int32_t numLODs;
		int32_t numLODVertexes[8];
		int32_t numFixups;
		int32_t fixupTableStart;
		int32_t vertexDataStart;
		int32_t tangentDataStart;
	};

	struct vertexFileFixup_t {
		int32_t lod;
		int32_t sourceVertexID;
		int32_t numVertexes;
	};

	struct mstudioboneweight_t {
		float weight[3];
		int8_t bone[3];
		uint8_t numbones;
	};

	struct mstudiovertex_t {
		mstudioboneweight_t m_BoneWeights;
		pod::Vector3f m_vecPosition;
		pod::Vector3f m_vecNormal;
		pod::Vector2f m_vecTexCoord;
	};

	struct studiohdr_t {
		int32_t magic; // "IDST" (0x54534449)
		int32_t version;
		int32_t checksum;
		char name[64];
		int32_t dataLength;

		pod::Vector3f eyeposition;
		pod::Vector3f illumposition;
		pod::Vector3f hull_min, hull_max;
		pod::Vector3f view_bbmin, view_bbmax;

		int32_t flags;
		int32_t numbones;
		int32_t boneindex;
		int32_t numbonecontrollers;
		int32_t bonecontrollerindex;
		int32_t numhitboxsets;
		int32_t hitboxsetindex;
		int32_t numlocalanim;
		int32_t localanimindex;
		int32_t numlocalseq;
		int32_t localseqindex;
		int32_t activitylistversion;
		int32_t eventsindexed;
		int32_t numtextures;
		int32_t textureindex;
		int32_t numcdtextures;
		int32_t cdtextureindex;
		int32_t numskinref;
		int32_t numskinfamilies;
		int32_t skinindex;
		int32_t numbodyparts;
		int32_t bodypartindex;
		int32_t numlocalattachments;
		int32_t localattachmentindex;
		int32_t numlocalnodes;
		int32_t localnodeindex;
		int32_t localnodenameindex;
		int32_t numflexdesc;
		int32_t flexdescindex;
		int32_t numflexcontrollers;
		int32_t flexcontrollerindex;
		int32_t numflexrules;
		int32_t flexruleindex;
		int32_t numikchains;
		int32_t ikchainindex;
		int32_t nummouths;
		int32_t mouthindex;
		int32_t numlocalposeparameters;
		int32_t localposeparamindex;
		int32_t surfacepropindex;
		int32_t keyvalueindex;
		int32_t keyvaluesize;
		int32_t numlocalikautoplaylocks;
		int32_t localikautoplaylockindex;

		float mass;
		int32_t contents;

		// etc
	};

	struct vtxVertex_t {
		uint8_t boneWeightIndex[3];
		uint8_t numBones;
		uint16_t origMeshVertID;
		int8_t boneID[3];
	};

	struct vtxStrip_t {
		int32_t numIndices;
		int32_t indexOffset;
		int32_t numVerts;
		int32_t vertOffset;
		int16_t numBones;
		uint8_t flags;
		int32_t numBoneStateChanges;
		int32_t boneStateChangeOffset;
	};

	struct vtxStripGroup_t {
		int32_t numVerts;
		int32_t vertOffset;
		int32_t numIndices;
		int32_t indexOffset;
		int32_t numStrips;
		int32_t stripOffset;
		uint8_t flags;
	};

	struct vtxMesh_t {
		int32_t numStripGroups;
		int32_t stripGroupHeaderOffset;
		uint8_t flags;
	};

	struct vtxModelLOD_t {
		int32_t numMeshes;
		int32_t meshOffset;
		float switchPoint;
	};

	struct vtxModel_t {
		int32_t numLODs;
		int32_t lodOffset;
	};

	struct vtxBodyPart_t {
		int32_t numModels;
		int32_t modelOffset;
	};

	struct mstudiojigglebone_t {
		int32_t flags;
		float length, tipMass;
		float yawStiffness, yawDamping, pitchStiffness, pitchDamping, alongStiffness, alongDamping;
		float angleLimit;
		float minYaw, maxYaw, yawFriction, yawBounce;
		float minPitch, maxPitch, pitchFriction, pitchBounce;
		float baseMass, baseStiffness, baseDamping;
		float baseMinLeft, baseMaxLeft, baseLeftFriction;
		float baseMinUp, baseMaxUp, baseUpFriction;
		float baseMinForward, baseMaxForward, baseForwardFriction;
		float boingImpactSpeed, boingImpactAngle, boingDampingRate, boingFrequency, boingAmplitude;
	};
	static_assert( sizeof(mstudiojigglebone_t) == 140, "mstudiojigglebone_t is 140 bytes in the files" );

	struct mstudioikchain_t {
		int32_t sznameindex;
		int32_t linktype;
		int32_t numlinks;
		int32_t linkindex;
	};

	struct mstudioiklink_t {
		int32_t bone;
		pod::Vector3f kneeDir;
		pod::Vector3f unused0;
	};
	static_assert( sizeof(mstudioiklink_t) == 28, "mstudioiklink_t is 28 bytes in the files" );

	struct vtxHeader_t {
		int32_t version;
		int32_t vertCacheSize;
		uint16_t maxBonesPerStrip;
		uint16_t maxBonesPerTri;
		int32_t maxBonesPerVert;
		int32_t checksum;
		int32_t numLODs;
		int32_t materialReplacementListOffset;
		int32_t numBodyParts;
		int32_t bodyPartOffset;
	};
#pragma pack(pop)
}

namespace impl {
	// a bone as the node it becomes: where it sits in its parent, in the engine's axes and units
	struct MdlBone {
		limen::stl::string name;
		int32_t parent = -1;
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
		bool hasJiggle = false;
		impl::mstudiojigglebone_t jiggle = {};
	};

	// an IK chain, an arm or a leg: bones from the root, and the way the middle bends in the root bone's Source axes, not ours
	struct MdlChain {
		limen::stl::string name;
		limen::stl::vector<int32_t> bones;
		pod::Vector3f kneeDir = {};
	};

	// an eye's iris over it, as coordinates of a vertex where it rests (Source's model space): the rows u, v of R_StudioEyeballPosition's projection,
	// the eye looking ahead (its forward's opposite, as Source's when eyes don't move) turned out by its zoffset; false for a bone the file does not
	// have
	bool irisProjection( const uint8_t* mdl, size_t size, const impl::studiohdr_t* hdr, const impl::mstudioeyeball_t& eye, pod::Vector4f& u, pod::Vector4f& v ) {
		if ( eye.bone < 0 || eye.bone >= hdr->numbones || eye.iris_scale <= 0.0f ) return false;
		const size_t at = (size_t) hdr->boneindex + eye.bone * sizeof(impl::mstudiobone_t);
		if ( at + sizeof(impl::mstudiobone_t) > size ) return false;
		const auto& bone = *(const impl::mstudiobone_t*)( mdl + at );
		// poseToBone: model to bone, rows of a turn and its move; its inverse carries the eye's place and up out of the bone
		const float* m = bone.poseToBone;
		const pod::Vector3f t = { m[3], m[7], m[11] };
		auto out = [&]( const pod::Vector3f& p ) { return pod::Vector3f{ m[0] * p.x + m[4] * p.y + m[8] * p.z, m[1] * p.x + m[5] * p.y + m[9] * p.z, m[2] * p.x + m[6] * p.y + m[10] * p.z }; };
		const pod::Vector3f org = out( eye.org - t );
		pod::Vector3f up = limen::vector::normalize( out( eye.up ) );
		pod::Vector3f forward = limen::vector::normalize( out( eye.forward ) ) * -1.0f;
		pod::Vector3f right = limen::vector::normalize( limen::vector::cross( forward, up ) );
		forward = limen::vector::normalize( forward + right * ( eye.zoffset * 2.0f ) );
		right = limen::vector::normalize( limen::vector::cross( forward, up ) );
		up = limen::vector::normalize( limen::vector::cross( right, forward ) );
		const pod::Vector3f ru = right * -eye.iris_scale, rv = up * -eye.iris_scale;
		u = { ru.x, ru.y, ru.z, 0.5f - limen::vector::dot( org, ru ) };
		v = { rv.x, rv.y, rv.z, 0.5f - limen::vector::dot( org, rv ) };
		return true;
	}

	// reads the mesh into `import`, bones too if given; `prefix` starts the mesh's name, mdlVariant ends it
	// per body part, Source's pick: ( body / part base ) % part models; materials from skin family `skin`
	bool restPose( const limen::stl::string& filename, const limen::stl::vector<impl::MdlBone>& model, float scale, limen::stl::vector<pod::Vector3f>& positions, limen::stl::vector<pod::Quaternion<>>& orientations );
	// `rested`: its vertices posed as Source shows the model when nothing plays it (restPose), for one drawn as it is (a map's)
	// the keys of a model's drawn vertices (of LOD `lod` and the body part models `body` picks), numbered in the order of its VTX strip groups'
	// vertices: what VRAD's per-vertex lighting of a static prop (a map's sp_<n>.vhv) is read by (readMdl puts a vertex's key in its st's x)
	uint64_t vertexKeyOf( int32_t bodyPart, int32_t mesh, uint16_t vertex ) { return ( uint64_t( uint32_t( bodyPart ) ) << 40 ) | ( uint64_t( uint32_t( mesh ) ) << 16 ) | vertex; }
	int32_t chosenModel( const impl::mstudiobodyparts_t& part, int32_t body ) { return part.nummodels > 0 && part.base > 0 ? ( std::max( 0, body ) / part.base ) % part.nummodels : 0; }
	limen::stl::unordered_map<uint64_t, uint32_t> vertexKeys( const impl::vtxHeader_t* vtxHdr, const impl::studiohdr_t* mdlHdr, int32_t lod, int32_t body ) {
		limen::stl::unordered_map<uint64_t, uint32_t> keys;
		const impl::vtxBodyPart_t* bodyParts = (const impl::vtxBodyPart_t*)((const uint8_t*)vtxHdr + vtxHdr->bodyPartOffset);
		const impl::mstudiobodyparts_t* mdlBodyParts = (const impl::mstudiobodyparts_t*)((const uint8_t*)mdlHdr + mdlHdr->bodypartindex);
		for ( int bp = 0; bp < vtxHdr->numBodyParts && bp < mdlHdr->numbodyparts; ++bp ) {
			const impl::vtxModel_t* models = (const impl::vtxModel_t*)((const uint8_t*)&bodyParts[bp] + bodyParts[bp].modelOffset);
			const int32_t m = impl::chosenModel( mdlBodyParts[bp], body );
			if ( m >= bodyParts[bp].numModels ) continue;
			const impl::vtxModelLOD_t* lods = (const impl::vtxModelLOD_t*)((const uint8_t*)&models[m] + models[m].lodOffset);
			const impl::vtxModelLOD_t& at = lods[std::min( lod, std::max( 0, models[m].numLODs - 1 ) )];
			const impl::vtxMesh_t* meshes = (const impl::vtxMesh_t*)((const uint8_t*)&at + at.meshOffset);
			for ( int meshID = 0; meshID < at.numMeshes; ++meshID ) {
				const impl::vtxStripGroup_t* groups = (const impl::vtxStripGroup_t*)((const uint8_t*)&meshes[meshID] + meshes[meshID].stripGroupHeaderOffset);
				for ( int sg = 0; sg < meshes[meshID].numStripGroups; ++sg ) {
					const impl::vtxVertex_t* vertices = (const impl::vtxVertex_t*)((const uint8_t*)&groups[sg] + groups[sg].vertOffset);
					for ( int k = 0; k < groups[sg].numVerts; ++k ) keys.try_emplace( impl::vertexKeyOf( bp, meshID, vertices[k].origMeshVertID ), (uint32_t) keys.size() );
				}
			}
		}
		return keys;
	}

	bool readMdl( limen::graph::ImportContext& import, const limen::stl::string& filename, float scale, const limen::stl::string& prefix, limen::stl::vector<impl::MdlBone>* bones, limen::stl::vector<impl::MdlChain>* chains = NULL, int32_t body = 0, int32_t skin = 0, ext::valve::ModelBody* modelBody = NULL, bool rested = false ) {
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );
	limen::stl::vector<impl::Meshlet> meshlets;

	// Read MDL file
	limen::stl::vector<uint8_t> mdlBuffer;
	if ( !limen::io::readAsBuffer(mdlBuffer, filename) ) {
		LIMEN_MSG_ERROR("Failed to find MDL: {}", filename);
		return false;
	}

	// (a file too short for its header is none: read as one, an empty one's nothing was its header)
	const impl::studiohdr_t* mdlHdr = (const impl::studiohdr_t*)mdlBuffer.data();
	if ( mdlBuffer.size() < sizeof( impl::studiohdr_t ) || mdlHdr->magic != 0x54534449 ) { // "IDST"
		LIMEN_MSG_ERROR("Not a model ({} bytes, from {}): {}", mdlBuffer.size(), limen::vfs::resolveBase( filename ), filename);
		return false;
	}

	// mass, and the whole model's surface, over its materials'
	if ( modelBody ) {
		modelBody->read = true;
		modelBody->mass = mdlHdr->mass;
		modelBody->contents = mdlHdr->contents;
		if ( 0 < mdlHdr->surfacepropindex && (size_t) mdlHdr->surfacepropindex < mdlBuffer.size() ) {
			const char* at = (const char*) mdlBuffer.data() + mdlHdr->surfacepropindex;
			const limen::stl::string surface( at, strnlen( at, mdlBuffer.size() - mdlHdr->surfacepropindex ) );
			if ( !surface.empty() ) modelBody->surface = limen::string::lowercase( surface );
		}
		// how a player carries it, Source's CPhysicsProp's (its $keyvalues, one "mdlkeyvalue" block)
		if ( 0 < mdlHdr->keyvalueindex && 0 < mdlHdr->keyvaluesize && (size_t) mdlHdr->keyvalueindex + (size_t) mdlHdr->keyvaluesize <= mdlBuffer.size() ) {
			const char* text = (const char*) mdlBuffer.data() + mdlHdr->keyvalueindex;
			ext::valve::KeyValues keys;
			ext::valve::parseKeyValues( keys, limen::stl::string( text, strnlen( text, (size_t) mdlHdr->keyvaluesize ) ) );
			const auto* interactions = keys.find( "physgun_interactions" );
			for ( const auto& block : keys.children ) if ( !interactions && block.block ) interactions = block.find( "physgun_interactions" );
			if ( interactions && interactions->block ) if ( const auto angles = interactions->get( "preferred_carryangles" ); !angles.empty() ) modelBody->carryAngles = impl::triple( angles );
		}
	}

	// read the skeleton: source is right handed z up, x forward, y left; the engine is left handed y up, z forward, x right
	// positions get the vertices' swizzle, and since it's a reflection a rotation turns into the one about the mirrored axis
	if ( bones ) {
		bones->resize( mdlHdr->numbones );
		for ( int i = 0; i < mdlHdr->numbones; ++i ) {
			const impl::mstudiobone_t& src = *(const impl::mstudiobone_t*)( mdlBuffer.data() + mdlHdr->boneindex + i * sizeof(impl::mstudiobone_t) );
			auto& bone = (*bones)[i];
			bone.name = (const char*)( (const uint8_t*)&src + src.sznameindex );
			bone.parent = src.parent;
			bone.position = impl::convertPos( src.pos, scale );
			bone.orientation = limen::quaternion::normalize( pod::Quaternion<>{ src.quat.y, -src.quat.z, -src.quat.x, src.quat.w } );
			if ( src.proctype == 5 && src.procindex > 0 ) {
				const size_t at = (size_t) mdlHdr->boneindex + i * sizeof(impl::mstudiobone_t) + src.procindex;
				if ( at + sizeof(impl::mstudiojigglebone_t) <= mdlBuffer.size() ) {
					bone.hasJiggle = true;
					std::memcpy( &bone.jiggle, mdlBuffer.data() + at, sizeof(impl::mstudiojigglebone_t) );
				}
			}
		}
	}

	// each eye's bone (eye.N) by its model and eyeball, made as its mesh is read
	limen::stl::unordered_map<limen::stl::string, int32_t> eyeJoints;
	// what each bone's vertices are carried by from the bind pose to the rest pose, where they differ (none: as they are)
	limen::stl::vector<pod::Matrix4f> posing;
	if ( rested && bones && !bones->empty() ) {
		limen::stl::vector<pod::Vector3f> restPositions;
		limen::stl::vector<pod::Quaternion<>> restOrientations;
		if ( impl::restPose( filename, *bones, scale, restPositions, restOrientations ) ) {
			const size_t count = bones->size();
			limen::stl::vector<pod::Matrix4f> bind( count ), rest( count );
			bool differs = false;
			for ( size_t i = 0; i < count; ++i ) {
				const auto& bone = (*bones)[i];
				pod::Transform<> b, r;
				b.position = bone.position; b.orientation = bone.orientation;
				r.position = restPositions[i]; r.orientation = restOrientations[i];
				const bool parented = bone.parent >= 0 && bone.parent < (int32_t) i;
				bind[i] = parented ? limen::matrix::multiply( bind[bone.parent], limen::transform::model( b ) ) : limen::transform::model( b );
				rest[i] = parented ? limen::matrix::multiply( rest[bone.parent], limen::transform::model( r ) ) : limen::transform::model( r );
				differs |= limen::vector::norm( restPositions[i] - bone.position ) > 1.0e-4f || std::abs( std::abs( limen::vector::dot( restOrientations[i], bone.orientation ) ) - 1.0f ) > 1.0e-5f;
			}
			if ( differs ) {
				posing.resize( count );
				for ( size_t i = 0; i < count; ++i ) posing[i] = limen::matrix::multiply( rest[i], limen::matrix::inverse( bind[i] ) );
			}
		}
	}

	// the chains of its `$ikchain`s
	if ( chains && mdlHdr->numikchains > 0 ) {
		for ( int c = 0; c < mdlHdr->numikchains; ++c ) {
			const size_t at = (size_t) mdlHdr->ikchainindex + c * sizeof(impl::mstudioikchain_t);
			if ( at + sizeof(impl::mstudioikchain_t) > mdlBuffer.size() ) break;
			const impl::mstudioikchain_t& src = *(const impl::mstudioikchain_t*)( mdlBuffer.data() + at );
			if ( src.numlinks < 2 || at + src.linkindex + src.numlinks * sizeof(impl::mstudioiklink_t) > mdlBuffer.size() ) continue;
			auto& chain = chains->emplace_back();
			chain.name = (const char*)( mdlBuffer.data() + at + src.sznameindex );
			for ( int l = 0; l < src.numlinks; ++l ) {
				const impl::mstudioiklink_t& link = *(const impl::mstudioiklink_t*)( mdlBuffer.data() + at + src.linkindex + l * sizeof(impl::mstudioiklink_t) );
				chain.bones.emplace_back( link.bone );
				if ( l == 0 ) chain.kneeDir = link.kneeDir;
			}
		}
	}

	// Read VVD file
	limen::stl::string vvdPath = filename.substr(0, filename.find_last_of('.')) + ".vvd";
	limen::stl::vector<uint8_t> vvdBuffer;
	if ( !limen::io::readAsBuffer(vvdBuffer, vvdPath) ) {
		LIMEN_MSG_ERROR("Failed to find VVD: {}", vvdPath);
		return false;
	}

	const impl::vertexFileHeader_t* vvdHdr = (const impl::vertexFileHeader_t*)vvdBuffer.data();
	if ( vvdBuffer.size() < sizeof( impl::vertexFileHeader_t ) || vvdHdr->magic != 0x56534449 || vvdHdr->checksum != mdlHdr->checksum ) {
		LIMEN_MSG_ERROR("VVD magic/checksum mismatch for: {}", vvdPath);
		return false;
	}

	// extract material directories (cdtextures)
	limen::stl::vector<limen::stl::string> cdmaterials(mdlHdr->numcdtextures);
	for ( int i = 0; i < mdlHdr->numcdtextures; ++i ) {
		int32_t cdOffset = *(int32_t*)(mdlBuffer.data() + mdlHdr->cdtextureindex + (i * 4));
		limen::stl::string cdPath = (const char*)(mdlBuffer.data() + cdOffset);

		std::replace(cdPath.begin(), cdPath.end(), '\\', '/');
		std::transform(cdPath.begin(), cdPath.end(), cdPath.begin(), ::tolower);
		// (one slash between its parts and after it, as Source's file system reads it: doll01's "models\props_c17\\")
		cdPath.erase( std::unique( cdPath.begin(), cdPath.end(), []( char a, char b ) { return a == '/' && b == '/'; } ), cdPath.end() );
		if ( !cdPath.empty() && cdPath.front() == '/' ) cdPath.erase( cdPath.begin() );
		if ( !cdPath.empty() && cdPath.back() != '/' ) cdPath += '/';
		cdmaterials[i] = cdPath;
	}

	// extract material names from MDL and resolve their full relative paths
	limen::stl::vector<limen::stl::string> materials(mdlHdr->numtextures);
	for ( int i = 0; i < mdlHdr->numtextures; ++i ) {
		int32_t texStructOffset = mdlHdr->textureindex + (i * 64);
		int32_t nameOffset = *(int32_t*)(mdlBuffer.data() + texStructOffset);
		limen::stl::string baseName = (const char*)(mdlBuffer.data() + texStructOffset + nameOffset);
		std::transform(baseName.begin(), baseName.end(), baseName.begin(), ::tolower);

		materials[i] = baseName;

		for ( const auto& cd : cdmaterials ) {
			limen::stl::string attempt = cd + baseName;
			if ( limen::vfs::exists("materials/" + attempt + ".vmt") ) {
				materials[i] = attempt;
				break;
			}
		}
	}

	// `valve.lod`: the model's own lower LODs, for a cheaper renderer; its VVD vertices through the fixups that reach it, else one list for every LOD
	// a fixup covers its LOD and every one before it
	const int32_t lod = std::clamp( limen::graph::importerSettings<ext::valve::Import>( import ).lod, 0, std::max( 0, vvdHdr->numLODs - 1 ) );
	const impl::mstudiovertex_t* vvdVertices = (const impl::mstudiovertex_t*)(vvdBuffer.data() + vvdHdr->vertexDataStart);
	const pod::Vector4f* vvdTangents = nullptr;
	if ( vvdHdr->tangentDataStart != 0 ) vvdTangents = (const pod::Vector4f*)(vvdBuffer.data() + vvdHdr->tangentDataStart);

	limen::stl::vector<impl::mstudiovertex_t> lod0Vertices;
	limen::stl::vector<pod::Vector4f> lod0Tangents;

	if ( vvdHdr->numFixups == 0 ) {
		lod0Vertices.assign(vvdVertices, vvdVertices + vvdHdr->numLODVertexes[0]);
		if (vvdTangents) lod0Tangents.assign(vvdTangents, vvdTangents + vvdHdr->numLODVertexes[0]);

	} else {
		lod0Vertices.resize(vvdHdr->numLODVertexes[lod]);
		if (vvdTangents) lod0Tangents.resize(vvdHdr->numLODVertexes[lod]);

		const impl::vertexFileFixup_t* fixups = (const impl::vertexFileFixup_t*)(vvdBuffer.data() + vvdHdr->fixupTableStart);
		int targetIndex = 0;
		for ( int i = 0; i < vvdHdr->numFixups; ++i ) {
			if ( fixups[i].lod >= lod ) {
				limen::stl::memcpy(&lod0Vertices[targetIndex], &vvdVertices[fixups[i].sourceVertexID], fixups[i].numVertexes * sizeof(impl::mstudiovertex_t));
				if ( vvdTangents ) limen::stl::memcpy(&lod0Tangents[targetIndex], &vvdTangents[fixups[i].sourceVertexID], fixups[i].numVertexes * sizeof(pod::Vector4f));
				targetIndex += fixups[i].numVertexes;
			}
		}
	}
	/*
	*/

	// read VTX file
	limen::stl::string vtxPath = filename.substr(0, filename.find_last_of('.')) + ".dx90.vtx";
	limen::stl::vector<uint8_t> vtxBuffer;
	if ( !limen::io::readAsBuffer(vtxBuffer, vtxPath)) return false;

	const impl::vtxHeader_t* vtxHdr = (const impl::vtxHeader_t*)vtxBuffer.data();
	if ( vtxBuffer.size() < sizeof( impl::vtxHeader_t ) || vtxHdr->checksum != mdlHdr->checksum ) {
		LIMEN_MSG_ERROR("VTX checksum mismatch for: {}", vtxPath);
		return false;
	}

	// a map's model's (loadMdl: a static prop's) each drawn vertex's key, in its st's x where nothing else is there: what its VRAD lighting is read
	// by (ext::valve::mdlVertexLight)
	const auto vertexKeys = rested ? impl::vertexKeys( vtxHdr, mdlHdr, lod, body ) : limen::stl::unordered_map<uint64_t, uint32_t>{};
	// traverse: BodyPart -> Model -> LOD0 -> Mesh -> StripGroup -> Indices
	const impl::vtxBodyPart_t* bodyParts = (const impl::vtxBodyPart_t*)(vtxBuffer.data() + vtxHdr->bodyPartOffset);
	const impl::mstudiobodyparts_t* mdlBodyParts = (const impl::mstudiobodyparts_t*)((uint8_t*)mdlHdr + mdlHdr->bodypartindex);

	// a lower LOD's meshes sit back to back in its vertices, each sized at that LOD
	int32_t lodVertexStart = 0;
	for ( int bp = 0; bp < vtxHdr->numBodyParts; ++bp ) {
		const impl::vtxModel_t* models = (const impl::vtxModel_t*)((uint8_t*)&bodyParts[bp] + bodyParts[bp].modelOffset);
		const impl::mstudiomodel_t* mdlModels = (const impl::mstudiomodel_t*)((uint8_t*)&mdlBodyParts[bp] + mdlBodyParts[bp].modelindex);

		for ( int m = 0; m < bodyParts[bp].numModels; ++m ) {
			const impl::vtxModelLOD_t* lods = (const impl::vtxModelLOD_t*)((uint8_t*)&models[m] + models[m].lodOffset);
			const impl::vtxModelLOD_t& lod0 = lods[std::min( lod, std::max( 0, models[m].numLODs - 1 ) )];
			// the body's pick of this part; the others' vertices are still stepped over
			const int32_t chosen = mdlBodyParts[bp].nummodels > 0 && mdlBodyParts[bp].base > 0 ? ( std::max( 0, body ) / mdlBodyParts[bp].base ) % mdlBodyParts[bp].nummodels : 0;

			const impl::vtxMesh_t* meshes = (const impl::vtxMesh_t*)((uint8_t*)&lod0 + lod0.meshOffset);
			const impl::mstudiomesh_t* mdlMeshes = (const impl::mstudiomesh_t*)((uint8_t*)&mdlModels[m] + mdlModels[m].meshindex);

			for ( int meshID = 0; meshID < lod0.numMeshes; ++meshID ) {
				const impl::vtxMesh_t& mesh = meshes[meshID];
				const impl::mstudiomesh_t& mdlMesh = mdlMeshes[meshID];
				const int32_t vertexBase = lod > 0 && vvdHdr->numFixups > 0 ? lodVertexStart : mdlMesh.vertexoffset;
				lodVertexStart += mdlMesh.vertexdata_lod[lod];
				if ( m != chosen ) continue;

				// an eye's: its iris projected over it, in its second coordinates (Source's eyes shader's $iris, a material's detail on them)
				pod::Vector4f irisU = {}, irisV = {};
				bool eye = false;
				int32_t eyeJoint = -1;
				if ( mdlMesh.materialtype == 1 && 0 <= mdlMesh.materialparam && mdlMesh.materialparam < mdlModels[m].numeyeballs ) {
					const size_t at = (size_t) ( (const uint8_t*) &mdlModels[m] - mdlBuffer.data() ) + mdlModels[m].eyeballindex + mdlMesh.materialparam * sizeof(impl::mstudioeyeball_t);
					if ( at + sizeof(impl::mstudioeyeball_t) <= mdlBuffer.size() ) {
						const auto& eyeball = *(const impl::mstudioeyeball_t*)( mdlBuffer.data() + at );
						eye = impl::irisProjection( mdlBuffer.data(), mdlBuffer.size(), mdlHdr, eyeball, irisU, irisV );
						// (a bone of its own at its middle under its own bone, which its vertices go with: turned, the iris on it turns, where it looks,
						// Source's moving the projection; named eye.N, after the file's bones)
						if ( eye && bones && 0 <= eyeball.bone && eyeball.bone < mdlHdr->numbones ) {
							const auto key = FMT_FORMAT( "eye.{}.{}", m, mdlMesh.materialparam );
							if ( const auto found = eyeJoints.find( key ); found != eyeJoints.end() ) eyeJoint = found->second;
							else {
								impl::MdlBone joint;
								joint.name = FMT_FORMAT( "eye.{}", eyeJoints.size() );
								joint.parent = eyeball.bone;
								joint.position = impl::convertPos( eyeball.org, scale );
								eyeJoint = eyeJoints[key] = (int32_t) bones->size();
								bones->emplace_back( std::move( joint ) );
							}
						}
					}
				}

				auto& meshlet = meshlets.emplace_back();
				limen::stl::unordered_map<uint16_t, uint32_t> vertRemap;

				const impl::vtxStripGroup_t* stripGroups = (const impl::vtxStripGroup_t*)((uint8_t*)&mesh + mesh.stripGroupHeaderOffset);
				for ( int sg = 0; sg < mesh.numStripGroups; ++sg ) {
					const impl::vtxStripGroup_t& stripGroup = stripGroups[sg];

					const uint16_t* indices = (const uint16_t*)((uint8_t*)&stripGroup + stripGroup.indexOffset);
					const impl::vtxVertex_t* vtxVerts = (const impl::vtxVertex_t*)((uint8_t*)&stripGroup + stripGroup.vertOffset);

					for ( int i = 0; i < stripGroup.numIndices; i += 3 ) {
						uint32_t tri[3];
						for ( int j = 0; j < 3; ++j ) {
							uint16_t localVertIndex = indices[i + j];
							const impl::vtxVertex_t& vtxVert = vtxVerts[localVertIndex];
							uint16_t originalVvdID = vtxVert.origMeshVertID;

							if ( vertRemap.find(originalVvdID) == vertRemap.end() ) {
								vertRemap[originalVvdID] = meshlet.vertices.size();
								auto& vert = meshlet.vertices.emplace_back();

								const auto& srcVert = lod0Vertices[vertexBase + originalVvdID];

								vert.position = impl::convertPos( srcVert.m_vecPosition, scale );
								vert.normal = limen::vector::normalize( impl::convertPos( srcVert.m_vecNormal, 1.0f ) );
								vert.tangent = {0.0f, 0.0f, 0.0f, 1.0f};

								if ( !lod0Tangents.empty() ) {
									auto srcTangent = lod0Tangents[vertexBase + originalVvdID];
									pod::Vector3f tangent = limen::vector::normalize( impl::convertPos( srcTangent, 1.0f ) );
									vert.tangent = { tangent.x, tangent.y, tangent.z, srcTangent.w }; // might need to -w
								}

								vert.uv = srcVert.m_vecTexCoord;
								if ( eye ) {
									const auto& p = srcVert.m_vecPosition;
									vert.st = { irisU.x * p.x + irisU.y * p.y + irisU.z * p.z + irisU.w, irisV.x * p.x + irisV.y * p.y + irisV.z * p.z + irisV.w };
								} else if ( const auto key = vertexKeys.find( impl::vertexKeyOf( bp, meshID, originalVvdID ) ); key != vertexKeys.end() ) vert.st = { (float) key->second, 0.0f };
								vert.color = { 255, 255, 255, 255 };
								vert.joints.x = srcVert.m_BoneWeights.numbones > 0 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[0]) : 0;
								vert.joints.y = srcVert.m_BoneWeights.numbones > 1 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[1]) : 0;
								vert.joints.z = srcVert.m_BoneWeights.numbones > 2 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[2]) : 0;
								vert.joints.w = 0;

								vert.weights.x = srcVert.m_BoneWeights.numbones > 0 ? srcVert.m_BoneWeights.weight[0] : 1.0f;
								vert.weights.y = srcVert.m_BoneWeights.numbones > 1 ? srcVert.m_BoneWeights.weight[1] : 0.0f;
								vert.weights.z = srcVert.m_BoneWeights.numbones > 2 ? srcVert.m_BoneWeights.weight[2] : 0.0f;
								vert.weights.w = 0.0f;
								// (posed: each bone's share of its carry)
								if ( !posing.empty() ) {
									pod::Vector3f position = {}, normal = {}, tangent = {};
									for ( int k = 0; k < 3; ++k ) {
										const float w = vert.weights[k];
										const int32_t joint = (int32_t) vert.joints[k];
										if ( w <= 0.0f || joint >= (int32_t) posing.size() ) continue;
										position += limen::matrix::multiply( posing[joint], vert.position, 1.0f ) * w;
										normal += limen::matrix::multiply( posing[joint], vert.normal, 0.0f ) * w;
										tangent += limen::matrix::multiply( posing[joint], pod::Vector3f{ vert.tangent.x, vert.tangent.y, vert.tangent.z }, 0.0f ) * w;
									}
									vert.position = position;
									if ( limen::vector::norm( normal ) > 0.0f ) vert.normal = limen::vector::normalize( normal );
									if ( limen::vector::norm( tangent ) > 0.0f ) { tangent = limen::vector::normalize( tangent ); vert.tangent = { tangent.x, tangent.y, tangent.z, vert.tangent.w }; }
								}
								// (an eye's with its eye's bone alone, once posed by the bones it had)
								if ( eyeJoint >= 0 ) { vert.joints = { (uint16_t) eyeJoint, 0, 0, 0 }; vert.weights = { 1, 0, 0, 0 }; }

								auto& bounds = meshlet.primitive.instance.bounds;
								if ( vertRemap.size() == 1 ) {
									bounds.min = bounds.max = vert.position;
								} else {
									bounds.min = limen::vector::min( bounds.min, vert.position );
									bounds.max = limen::vector::max( bounds.max, vert.position );
								}
							}

							meshlet.indices.emplace_back(tri[j] = vertRemap[originalVvdID]);
						}
					}
				}

				if ( lod0Tangents.empty() ) limen::mesh::tangents( meshlet.vertices, meshlet.indices );

				size_t materialID = 0;
				limen::stl::string matName = "missing_texture";
				// through the skin family's texture table: family 0 is the meshes' own
				int32_t texture = mdlMesh.material;
				if ( skin > 0 && skin < mdlHdr->numskinfamilies && 0 <= texture && texture < mdlHdr->numskinref ) texture = ( (const int16_t*) ( mdlBuffer.data() + mdlHdr->skinindex ) )[skin * mdlHdr->numskinref + texture];
				if ( 0 <= texture && texture < (int32_t) materials.size() ) matName = materials[texture];
				if ( auto it = std::find(model.materials.begin(), model.materials.end(), matName); it != model.materials.end() ) {
					materialID = (int32_t)(std::distance(model.materials.begin(), it));
				} else {
					int32_t textureID = -1;
					materialID = impl::addMaterial( import, matName, textureID );
					resources.materials[matName].indexAlbedo = textureID;
				}

				meshlet.primitive.instance.materialID = materialID;

				// recompute bounds
				{
					auto& bounds = meshlet.primitive.instance.bounds;
					bounds.center = ( bounds.max + bounds.min ) * 0.5f;
					bounds.extent = limen::vector::abs( bounds.max - bounds.min ) * 0.5f;
				}
			}
		}
	}

	{
		size_t triangles = 0, vertices = 0;
		for ( const auto& meshlet : meshlets ) { triangles += meshlet.indices.size() / 3; vertices += meshlet.vertices.size(); }
		LIMEN_MSG_DEBUG_IN(Asset, "{}: LOD {} of {}, {} triangles, {} vertices", filename, lod, vvdHdr->numLODs, triangles, vertices);
	}
	if ( meshlets.empty() ) {
		LIMEN_MSG_DEBUG_IN(Asset, "Empty mesh={}", filename);
		return false;
	}

	auto meshName = prefix + ext::valve::mdlVariant( filename, body, skin );
	model.meshes.emplace_back(meshName);

	auto& mesh = resources.meshes[meshName];
	auto& primitives = resources.primitives[meshName];

	mesh.compile( meshlets, primitives );

	return true;
	}
}

namespace impl {
	// IVP collision data of a .phy solid, convex pieces of triangles, in metres in the bone's space
	struct PhyHull {
		limen::stl::vector<pod::Vector3f> points;
		limen::stl::vector<uint32_t> indices;
		pod::Vector3f center = {};
	};
	// `pieces`: each convex piece, a ledge, as a hull of its own too
	bool readHull( const uint8_t* data, size_t size, float scale, impl::PhyHull& hull, limen::stl::vector<impl::PhyHull>* pieces = NULL ) {
		auto i32 = [&]( size_t at ) { int32_t v = 0; if ( at + 4 <= size ) std::memcpy( &v, data + at, 4 ); return v; };
		auto f32 = [&]( size_t at ) { float v = 0; if ( at + 4 <= size ) std::memcpy( &v, data + at, 4 ); return v; };
		if ( size < 28 + 48 || std::memcmp( data, "VPHY", 4 ) != 0 ) return false;

		const float toEngine = scale / 0.0254f;
		auto convert = [&]( float x, float y, float z ) { return pod::Vector3f{ -z, -y, x } * toEngine; };

		size_t surface = 28;
		hull.center = convert( f32( surface + 0 ), f32( surface + 4 ), f32( surface + 8 ) );
		int32_t root = i32( surface + 32 );

		// node: 28 bytes, right child offset, ledge offset, bound; the left child follows
		// a node without a right child is a convex piece; one with children has a ledge too, the hull of all below it, not a piece
		// ledge: 16 bytes, then 16 per triangle, edge point indices at +4
		limen::stl::unordered_map<uint64_t, uint32_t> remap;
		limen::stl::vector<size_t> pending = { surface + (size_t) root };
		size_t guard = 0;
		while ( !pending.empty() && ++guard < 100000 ) {
			size_t node = pending.back(); pending.pop_back();
			if ( node + 28 > size ) return false;
			int32_t right = i32( node ), ledgeOffset = i32( node + 4 );
			if ( right != 0 ) {
				pending.emplace_back( node + (size_t) right );
				pending.emplace_back( node + 28 );
				continue;
			}
			if ( ledgeOffset == 0 ) continue;
			size_t ledge = node + (size_t) ledgeOffset;
			size_t points = ledge + (size_t) i32( ledge );
			int16_t triangles = 0;
			if ( ledge + 16 > size ) return false;
			std::memcpy( &triangles, data + ledge + 12, 2 );
			impl::PhyHull* piece = pieces ? &pieces->emplace_back() : NULL;
			limen::stl::unordered_map<uint32_t, uint32_t> own; // ledge point -> piece point
			if ( piece ) piece->center = hull.center;
			for ( int t = 0; t < triangles; ++t ) {
				size_t triangle = ledge + 16 + (size_t) t * 16;
				uint32_t corner[3], mine[3];
				for ( int e = 0; e < 3; ++e ) {
					uint32_t index = (uint32_t) i32( triangle + 4 + e * 4 ) & 0xFFFF;
					uint64_t key = ( (uint64_t) ledge << 16 ) | index;
					auto found = remap.find( key );
					if ( found == remap.end() ) {
						found = remap.emplace( key, (uint32_t) hull.points.size() ).first;
						hull.points.emplace_back( convert( f32( points + index * 16 + 0 ), f32( points + index * 16 + 4 ), f32( points + index * 16 + 8 ) ) );
					}
					corner[e] = found->second;
					if ( piece ) {
						auto at = own.find( index );
						if ( at == own.end() ) { at = own.emplace( index, (uint32_t) piece->points.size() ).first; piece->points.emplace_back( hull.points[corner[e]] ); }
						mine[e] = at->second;
					}
				}
				if ( corner[0] == corner[1] || corner[1] == corner[2] || corner[0] == corner[2] ) continue;
				hull.indices.insert( hull.indices.end(), { corner[0], corner[1], corner[2] } );
				if ( piece ) piece->indices.insert( piece->indices.end(), { mine[0], mine[1], mine[2] } );
			}
			if ( piece && ( piece->points.size() < 4 || piece->indices.size() < 12 ) ) pieces->pop_back(); // not a solid
		}
		if ( hull.points.size() < 4 || hull.indices.size() < 12 ) return false;

		// each triangle faces away from its hull's middle
		auto outward = []( impl::PhyHull& h ) {
			pod::Vector3f middle = {};
			for ( auto& p : h.points ) middle += p;
			middle = middle / (float) h.points.size();
			for ( size_t i = 0; i + 2 < h.indices.size(); i += 3 ) {
				auto& a = h.points[h.indices[i]];
				auto& b = h.points[h.indices[i + 1]];
				auto& c = h.points[h.indices[i + 2]];
				if ( limen::vector::dot( limen::vector::cross( b - a, c - a ), a - middle ) < 0.0f ) std::swap( h.indices[i + 1], h.indices[i + 2] );
			}
		};
		outward( hull );
		if ( pieces ) for ( auto& p : *pieces ) outward( p );
		return true;
	}
}
// IVP solids' convex pieces as one collider mesh, a draw each (a hull body makes each draw a hull of its own): `centered`, about the first's mass
// centre (`center`), else where they are
bool ext::valve::colliderMesh( const limen::stl::vector<std::pair<const uint8_t*, size_t>>& solids, float scale, bool centered, limen::Mesh& mesh, pod::Vector3f* center ) {
	limen::stl::vector<impl::PhyHull> pieces;
	pod::Vector3f middle = {};
	bool any = false;
	for ( const auto& [ data, size ] : solids ) {
		impl::PhyHull hull;
		const size_t had = pieces.size();
		if ( !impl::readHull( data, size, scale, hull, &pieces ) ) continue;
		if ( pieces.size() == had ) pieces.emplace_back( hull );
		if ( !any ) middle = hull.center;
		any = true;
	}
	if ( !any ) return false;
	if ( !centered ) middle = {};
	mesh.bindIndirect<pod::DrawCommand>();
	mesh.bind<pod::Vertex_3F, uint32_t>();
	limen::stl::vector<pod::Vertex_3F> vertices;
	limen::stl::vector<uint32_t> indices;
	for ( const auto& piece : pieces ) {
		pod::DrawCommand draw;
		draw.indexID = (uint32_t) indices.size();
		draw.vertexID = (uint32_t) vertices.size();
		draw.indices = (uint32_t) piece.indices.size();
		draw.vertices = (uint32_t) piece.points.size();
		draw.instances = 1;
		for ( const auto& p : piece.points ) vertices.emplace_back( pod::Vertex_3F{ p - middle } );
		indices.insert( indices.end(), piece.indices.begin(), piece.indices.end() ); // relative to the draw's first vertex
		mesh.insertIndirect( draw );
	}
	mesh.insertVertices<pod::Vertex_3F>( vertices );
	mesh.insertIndices<uint32_t>( indices );
	mesh.updateDescriptor();
	if ( center ) *center = middle;
	return true;
}
namespace impl {
	// a .phy as the rigger's `graph.ragdoll`: solids by bone, joint limits in degrees, min and max per axis, and the pairs that collide
	// layout: a header, each solid's convex mesh, then key-value text blocks
	bool readPhy( const limen::stl::string& filename, float scale, pod::rig::Ragdoll& ragdoll ) {
		limen::stl::string phyPath = filename.substr( 0, filename.find_last_of('.') ) + ".phy";
		limen::stl::vector<uint8_t> buffer;
		if ( !limen::io::exists( phyPath ) ) return false; // no physics: only seen
		if ( !limen::io::readAsBuffer( buffer, phyPath ) || buffer.size() < 16 ) return false;

		int32_t headerSize = *(const int32_t*)( buffer.data() + 0 );
		int32_t solids = *(const int32_t*)( buffer.data() + 8 );
		size_t offset = headerSize;
		limen::stl::vector<impl::PhyHull> hulls( solids > 0 ? solids : 0 );
		limen::stl::vector<bool> hasHull( hulls.size(), false );
		for ( int32_t i = 0; i < solids; ++i ) {
			if ( offset + 4 > buffer.size() ) return false;
			size_t length = (size_t) *(const int32_t*)( buffer.data() + offset );
			if ( offset + 4 + length > buffer.size() ) return false;
			hasHull[i] = impl::readHull( buffer.data() + offset + 4, length, scale, hulls[i] );
			offset += 4 + length;
		}
		if ( offset >= buffer.size() ) return false;

		limen::stl::string text( (const char*) buffer.data() + offset, buffer.size() - offset );
		typedef limen::stl::unordered_map<limen::stl::string, limen::stl::string> Keys;
		limen::stl::vector<Keys> bodies, constraints;
		limen::stl::vector<std::pair<int32_t, int32_t>> collisions;
		bool hasRules = false;
		int selfCollisions = -1;
		limen::stl::vector<limen::stl::string> names; // the name of solid n
		const auto textOf = []( const Keys& keys, const char* name ) { auto found = keys.find( name ); return found == keys.end() ? limen::stl::string() : found->second; };
		const auto numberOf = []( const Keys& keys, const char* name, double fallback ) {
			auto found = keys.find( name );
			if ( found == keys.end() ) return fallback;
			char* end = nullptr;
			const double read = std::strtod( found->second.c_str(), &end );
			return end != found->second.c_str() ? read : fallback;
		};

		ext::valve::KeyValues phy;
		ext::valve::parseKeyValues( phy, text );
		auto lower = []( limen::stl::string string ) { std::transform( string.begin(), string.end(), string.begin(), ::tolower ); return string; };
		for ( auto& entry : phy.children ) {
			if ( !entry.block ) continue;
			limen::stl::string block = lower( entry.key );
			if ( block == "solid" || block == "ragdollconstraint" ) {
				Keys current;
				for ( auto& pair : entry.children ) if ( !pair.block ) current[pair.key] = pair.value;
				if ( block == "solid" ) {
					names.emplace_back( textOf( current, "name" ) );
					bodies.emplace_back( std::move( current ) );
				} else constraints.emplace_back( std::move( current ) );
			} else if ( block == "collisionrules" ) {
				hasRules = true;
				for ( auto& pair : entry.children ) {
					if ( pair.block ) continue;
					limen::stl::string key = lower( pair.key );
					if ( key == "selfcollisions" ) selfCollisions = std::atoi( pair.value.c_str() );
					else if ( key == "collisionpair" ) {
						int a = -1, b = -1;
						if ( std::sscanf( pair.value.c_str(), "%d,%d", &a, &b ) == 2 ) collisions.emplace_back( a, b );
					}
				}
			}
		}

		ragdoll.bodies.clear();
		ragdoll.constraints.clear();
		for ( size_t solidIndex = 0; solidIndex < bodies.size(); ++solidIndex ) {
			auto& solid = bodies[solidIndex];
			auto& body = ragdoll.bodies.emplace_back();
			body.name = textOf( solid, "name" );
			body.mass = (float) numberOf( solid, "mass", 0.0 );
			body.surfaceprop = textOf( solid, "surfaceprop" );
			body.damping = (float) numberOf( solid, "damping", 0.0 );
			body.rotdamping = (float) numberOf( solid, "rotdamping", 0.0 );
			if ( solidIndex < hulls.size() && hasHull[solidIndex] ) {
				auto& hull = hulls[solidIndex];
				body.hull.center = hull.center;
				for ( auto& p : hull.points ) { body.hull.points.emplace_back( p.x ); body.hull.points.emplace_back( p.y ); body.hull.points.emplace_back( p.z ); }
				for ( auto i : hull.indices ) body.hull.indices.emplace_back( (uint32_t) i );
			}
		}
		for ( auto& src : constraints ) {
			const int32_t parent = (int32_t) numberOf( src, "parent", -1.0 ), child = (int32_t) numberOf( src, "child", -1.0 );
			if ( parent < 0 || child < 0 || parent >= (int32_t) names.size() || child >= (int32_t) names.size() ) continue;
			auto& constraint = ragdoll.constraints.emplace_back();
			constraint.child = names[child];
			size_t k = 0;
			for ( auto axis : { "x", "y", "z" } ) {
				constraint.limits[k++] = (float) numberOf( src, ( limen::stl::string( axis ) + "min" ).c_str(), 0.0 );
				constraint.limits[k++] = (float) numberOf( src, ( limen::stl::string( axis ) + "max" ).c_str(), 0.0 );
			}
		}
		ragdoll.selfCollide = !hasRules ? "all" : ( selfCollisions == 0 ? "none" : "pairs" ); // the entity's description overrides it
		ragdoll.collide.clear();
		for ( auto& [a, b] : collisions ) {
			if ( a < 0 || b < 0 || a >= (int32_t) names.size() || b >= (int32_t) names.size() ) continue;
			ragdoll.collide.emplace_back( names[a], names[b] );
		}
		return !bodies.empty();
	}
}

namespace impl {
	// a one-solid model, a prop, collides as its .phy's convex pieces rather than as drawn: the mesh's collider, about the mass centre
	// a ragdoll's solids are its bones'
	bool readCollider( limen::graph::ImportContext& import, const limen::stl::string& filename, const limen::stl::string& meshName, float scale, ext::valve::ModelBody* modelBody = NULL ) {
		const limen::stl::string phyPath = filename.substr( 0, filename.find_last_of('.') ) + ".phy";
		limen::stl::vector<uint8_t> buffer;
		if ( !limen::vfs::exists( limen::io::normalize( phyPath ) ) || !limen::io::readAsBuffer( buffer, phyPath ) || buffer.size() < 16 ) return false; // through the vfs: a map's are in the game's archives
		const int32_t headerSize = *(const int32_t*)( buffer.data() + 0 );
		const int32_t solids = *(const int32_t*)( buffer.data() + 8 );
		if ( solids != 1 || headerSize < 0 || (size_t) headerSize + 4 > buffer.size() ) return false;
		const size_t length = (size_t) *(const int32_t*)( buffer.data() + headerSize );
		if ( (size_t) headerSize + 4 + length > buffer.size() ) return false;
		// its solid's damping, from the text after it
		if ( modelBody && (size_t) headerSize + 4 + length < buffer.size() ) {
			ext::valve::KeyValues phy;
			ext::valve::parseKeyValues( phy, limen::stl::string( (const char*) buffer.data() + headerSize + 4 + length, buffer.size() - ( headerSize + 4 + length ) ) );
			for ( const auto& entry : phy.children ) {
				if ( !entry.block || limen::string::lowercase( entry.key ) != "solid" ) continue;
				for ( const auto& pair : entry.children ) {
					if ( pair.block ) continue;
					const auto key = limen::string::lowercase( pair.key );
					if ( key == "damping" ) modelBody->damping = (float) std::atof( pair.value.c_str() );
					else if ( key == "rotdamping" ) modelBody->rotdamping = (float) std::atof( pair.value.c_str() );
				}
				break;
			}
		}
		limen::Mesh mesh;
		pod::Vector3f center = {};
		if ( !ext::valve::colliderMesh( { { buffer.data() + headerSize + 4, length } }, scale, true, mesh, &center ) ) return false;
		LIMEN_MSG_DEBUG_IN( Asset, "{}: its collider is {} convex pieces about its centre ({:.2f} {:.2f} {:.2f})", filename, mesh.indirect.count, center.x, center.y, center.z );

		const auto name = limen::graph::colliderNameOf( meshName );
		limen::graph::ofHolder<limen::graph::Resources>( import ).meshes[name] = std::move( mesh );
		auto& colliders = limen::graph::ownModel( import ).colliders;
		if ( std::find( colliders.begin(), colliders.end(), name ) == colliders.end() ) colliders.emplace_back( name );
		if ( modelBody ) {
			modelBody->centered = true;
			modelBody->center = center;
		}
		return true;
	}
}

namespace impl {
	// IK chains and jiggle bones for the rig stage, `graph.ik` and `graph.springs`, in engine axes and metres
	// a chain's pole is the model's kneeDir, in the bone's axes; its middle joints take the ragdoll's limits
	void describeRig( limen::graph::ImportContext& import, const limen::stl::vector<impl::MdlBone>& bones, const limen::stl::vector<impl::MdlChain>& chains, float scale, const pod::rig::Ragdoll& ragdoll ) {
		// a bone's axes get the positions' swizzle, (x, y, z) -> (-y, z, x)
		auto toEngine = []( const pod::Vector3f& v ) { return pod::Vector3f{ -v.y, v.z, v.x }; };

		limen::stl::unordered_map<limen::stl::string, pod::Vector<float, 6>> limits;
		for ( const auto& constraint : ragdoll.constraints ) {
			auto& l = limits[constraint.child];
			for ( auto k = 0; k < 6; ++k ) l[k] = constraint.limits[k];
		}

		limen::stl::vector<pod::Vector3f> placed( bones.size(), pod::Vector3f{ 0, 0, 0 } );
		limen::stl::vector<pod::Quaternion<>> turned( bones.size(), pod::Quaternion<>{ 0, 0, 0, 1 } );
		for ( size_t i = 0; i < bones.size(); ++i ) {
			const int32_t parent = bones[i].parent;
			if ( 0 <= parent && (size_t) parent < i ) {
				placed[i] = placed[parent] + limen::quaternion::rotate( turned[parent], bones[i].position );
				turned[i] = limen::quaternion::multiply( turned[parent], bones[i].orientation );
			} else {
				placed[i] = bones[i].position;
				turned[i] = bones[i].orientation;
			}
		}

		const float radians = (float) M_PI / 180.0f;
		limen::stl::vector<pod::rig::Chain> ik;
		for ( auto& chain : chains ) {
			bool ok = chain.bones.size() >= 2;
			for ( auto bone : chain.bones ) ok = ok && 0 <= bone && bone < (int32_t) bones.size();
			if ( !ok ) continue;
			auto& entry = ik.emplace_back();
			entry.name = chain.name;
			entry.sole = placed[chain.bones.back()].y;
			for ( auto bone : chain.bones ) entry.joints.emplace_back( bones[bone].name );
			if ( limen::vector::dot( chain.kneeDir, chain.kneeDir ) > 0.0f ) entry.pole = toEngine( chain.kneeDir );
			// only middle hinges, knee and elbow: hips and shoulders are rolled a quarter turn in animations
			for ( size_t k = 1; k + 1 < chain.bones.size(); ++k ) {
				const auto bone = chain.bones[k];
				auto found = limits.find( bones[bone].name );
				if ( found == limits.end() ) continue;
				auto& l = found->second;
				int locked = 0;
				for ( int axis = 0; axis < 3; ++axis ) locked += l[axis * 2 + 1] - l[axis * 2] < 1.0f; // degrees
				if ( locked < 2 ) continue;
				// the ragdoll joints' axes and signs: the swizzle is a reflection, each turn flips
				auto& limit = entry.limits[bones[bone].name];
				limit.min = pod::Vector3f{ l[2] * radians, -l[5] * radians, -l[1] * radians };
				limit.max = pod::Vector3f{ l[3] * radians, -l[4] * radians, -l[0] * radians };
				limit.rest = pod::Vector4f{ bones[bone].orientation.x, bones[bone].orientation.y, bones[bone].orientation.z, bones[bone].orientation.w };
			}
		}

		limen::stl::vector<pod::rig::Spring> springs;
		for ( auto& bone : bones ) {
			if ( !bone.hasJiggle ) continue;
			auto& j = bone.jiggle;
			const uint32_t flags = (uint32_t) j.flags & 0x7F;
			if ( !( flags & ( pod::SpringBone::FLEXIBLE | pod::SpringBone::RIGID | pod::SpringBone::BASE ) ) ) continue;
			auto& entry = springs.emplace_back();
			entry.bone = bone.name;
			entry.flags = flags;
			entry.left = toEngine( { 1, 0, 0 } ); entry.up = toEngine( { 0, 1, 0 } ); entry.forward = toEngine( { 0, 0, 1 } );
			entry.length = j.length * scale;
			entry.gravity = j.tipMass * scale;
			entry.yaw = { j.yawStiffness, j.yawDamping };
			entry.pitch = { j.pitchStiffness, j.pitchDamping };
			entry.along = { j.alongStiffness, j.alongDamping };
			entry.angle = j.angleLimit;
			entry.yawLimit = { j.minYaw, j.maxYaw };
			entry.pitchLimit = { j.minPitch, j.maxPitch };
			if ( flags & pod::SpringBone::BASE ) {
				entry.base.gravity = j.baseMass * scale;
				entry.base.stiffness = j.baseStiffness;
				entry.base.damping = j.baseDamping;
				entry.base.min = pod::Vector3f{ j.baseMinLeft, j.baseMinUp, j.baseMinForward } * scale;
				entry.base.max = pod::Vector3f{ j.baseMaxLeft, j.baseMaxUp, j.baseMaxForward } * scale;
				entry.base.friction = pod::Vector3f{ j.baseLeftFriction, j.baseUpFriction, j.baseForwardFriction };
			}
		}
		auto& builder = limen::graph::builderOf( import );
		if ( !ik.empty() ) builder.set( "graph.ik", ik );
		if ( !springs.empty() ) builder.set( "graph.springs", springs );
	}
}

namespace impl {
	// a model's animations: sequences from the model or its includes, as per-bone local frames in engine axes
	struct MdlAnimation {
		limen::stl::string name;
		float fps = 30.0f;
		bool loop = false;
		int32_t frames = 0;
		limen::stl::vector<int32_t> nodes; // the bone of the model each track moves
		limen::stl::vector<limen::stl::vector<pod::Vector3f>> positions; // [track][frame]
		limen::stl::vector<limen::stl::vector<pod::Quaternion<>>> orientations;
		// where the animation plants a chain, type 3 on the ground, 2 in the world: the cycle where influence starts, peaks, tails, ends; past 1 is the next cycle
		struct IkRule { limen::stl::string chain; int32_t type = 0; float start = 0, peak = 0, tail = 0, end = 0; };
		limen::stl::vector<IkRule> rules;
		bool additive = false, local = false; // a delta's (STUDIO_DELTA): what it adds; turned after (STUDIO_POST)
		limen::stl::vector<float> weights; // how much of it each bone of the model takes (its sequence's weight list); none: wholly
		pod::clip::Grid grid; // its blends over pose parameters, each a clip of its own, in place of its frames
		limen::stl::vector<pod::clip::Layer> layers; // what plays along with it (its autolayers)
		limen::stl::vector<pod::Vector4f> motion; // where it moves what plays it, by frame (its linear movement): pod::Animation::motion
	};

	struct AnimBone {
		limen::stl::string name;
		pod::Vector3f pos, rot, posscale, rotscale;
		pod::Vector4f quat;
	};

	struct AnimFile {
		limen::stl::vector<uint8_t> mdl, ani;
		limen::stl::vector<AnimBone> bones;
		limen::stl::vector<int32_t> mainBone;
		int32_t animdescs = 0, animdescIndex = 0, sequences = 0, sequenceIndex = 0, blocks = 0, blockIndex = 0;
	};

	template<typename T> bool animRead( const limen::stl::vector<uint8_t>& data, int64_t offset, T& out ) {
		if ( offset < 0 || offset + (int64_t) sizeof(T) > (int64_t) data.size() ) return false;
		limen::stl::memcpy( &out, data.data() + offset, sizeof(T) );
		return true;
	}
	template<typename T> T animAt( const limen::stl::vector<uint8_t>& data, int64_t offset ) { T v{}; animRead( data, offset, v ); return v; }
	limen::stl::string animString( const limen::stl::vector<uint8_t>& data, int64_t offset ) {
		if ( offset < 0 || offset >= (int64_t) data.size() ) return "";
		size_t end = offset;
		while ( end < data.size() && data[end] ) ++end;
		return limen::stl::string( (const char*) data.data() + offset, end - offset );
	}
	float halfToFloat( uint16_t h ) {
		const int sign = ( h >> 15 ) & 1, exponent = ( h >> 10 ) & 0x1F, mantissa = h & 0x3FF;
		float v;
		if ( exponent == 0 ) v = std::ldexp( (float) mantissa / 1024.0f, -14 );
		else if ( exponent == 31 ) v = mantissa ? NAN : INFINITY;
		else v = std::ldexp( 1.0f + (float) mantissa / 1024.0f, exponent - 15 );
		return sign ? -v : v;
	}
	// run length track at a frame: {valid, total} runs then `valid` values, the last one is held
	float animTrack( const limen::stl::vector<uint8_t>& data, int64_t offset, int frame, float scale ) {
		int64_t p = offset;
		int k = frame;
		for ( ;; ) {
			uint8_t valid = 0, total = 0;
			if ( !animRead( data, p, valid ) || !animRead( data, p + 1, total ) || total == 0 ) return 0.0f;
			if ( total > k ) break;
			k -= total;
			p += ( (int64_t) valid + 1 ) * 2;
		}
		const uint8_t valid = data[p];
		const int16_t value = animAt<int16_t>( data, p + 2 + 2 * ( valid > k ? k : valid - 1 ) );
		return (float) value * scale;
	}
	// Source's AngleQuaternion: angles about x (roll), y (pitch) and z (yaw)
	pod::Quaternion<> animEuler( const pod::Vector3f& a ) {
		const float sy = std::sin( a.z * 0.5f ), cy = std::cos( a.z * 0.5f ), sp = std::sin( a.y * 0.5f ), cp = std::cos( a.y * 0.5f ), sr = std::sin( a.x * 0.5f ), cr = std::cos( a.x * 0.5f );
		return { sr * cp * cy - cr * sp * sy, cr * sp * cy + sr * cp * sy, cr * cp * sy - sr * sp * cy, cr * cp * cy + sr * sp * sy };
	}

	bool openAnimFile( AnimFile& file, const limen::stl::string& path, const limen::stl::vector<impl::MdlBone>& model ) {
		if ( !limen::io::readAsBuffer( file.mdl, path ) || file.mdl.size() < 400 ) return false;
		if ( animAt<int32_t>( file.mdl, 0 ) != 0x54534449 || animAt<int32_t>( file.mdl, 4 ) < 44 || animAt<int32_t>( file.mdl, 4 ) > 48 ) return false;
		const int32_t bones = animAt<int32_t>( file.mdl, 156 ), boneIndex = animAt<int32_t>( file.mdl, 160 );
		file.animdescs = animAt<int32_t>( file.mdl, 180 ); file.animdescIndex = animAt<int32_t>( file.mdl, 184 );
		file.sequences = animAt<int32_t>( file.mdl, 188 ); file.sequenceIndex = animAt<int32_t>( file.mdl, 192 );
		file.blocks = animAt<int32_t>( file.mdl, 352 ); file.blockIndex = animAt<int32_t>( file.mdl, 356 );
		if ( file.sequences <= 0 || file.animdescs <= 0 || bones <= 0 || bones > 256 ) return false;

		const int32_t aniName = animAt<int32_t>( file.mdl, 348 );
		if ( file.blocks > 0 && aniName > 0 ) {
			limen::stl::string ani = animString( file.mdl, aniName );
			for ( auto& c : ani ) if ( c == '\\' ) c = '/';
			ani = limen::string::lowercase( ani );
			const size_t scheme = path.find( "://" );
			if ( !limen::io::readAsBuffer( file.ani, ( scheme == limen::stl::string::npos ? limen::stl::string() : path.substr( 0, scheme + 3 ) ) + ani ) ) LIMEN_MSG_DEBUG_IN( Asset, "No animation blocks (.ani) for: {}", path );
		}
		file.bones.resize( bones );
		file.mainBone.assign( bones, -1 );
		for ( int32_t i = 0; i < bones; ++i ) {
			const int64_t at = boneIndex + (int64_t) i * sizeof(impl::mstudiobone_t);
			impl::mstudiobone_t src = animAt<impl::mstudiobone_t>( file.mdl, at );
			auto& bone = file.bones[i];
			bone.name = animString( file.mdl, at + src.sznameindex );
			bone.pos = src.pos; bone.rot = src.rot; bone.posscale = src.posscale; bone.rotscale = src.rotscale; bone.quat = src.quat;
			for ( size_t m = 0; m < model.size(); ++m ) if ( limen::string::lowercase( model[m].name ) == limen::string::lowercase( bone.name ) ) { file.mainBone[i] = (int32_t) m; break; }
		}
		return true;
	}

	// pose of the file's bones at an animation frame in Source's axes and units, false if not decodable. A delta's (STUDIO_DELTA, 0x4) is what it
	// adds: none of a bone's own, nothing for a bone it leaves alone (Source's CalcAnimation)
	bool animPose( const AnimFile& file, int32_t animdesc, int frame, limen::stl::vector<pod::Vector3f>& positions, limen::stl::vector<pod::Quaternion<>>& orientations ) {
		const int64_t desc = file.animdescIndex + (int64_t) animdesc * 100;
		const int32_t frames = animAt<int32_t>( file.mdl, desc + 16 ), sectionIndex = animAt<int32_t>( file.mdl, desc + 80 ), sectionFrames = animAt<int32_t>( file.mdl, desc + 84 );
		const int32_t descFlags = animAt<int32_t>( file.mdl, desc + 12 );
		const bool delta = ( descFlags & 0x0004 ) != 0;
		int32_t block = animAt<int32_t>( file.mdl, desc + 52 ), index = animAt<int32_t>( file.mdl, desc + 56 );
		if ( sectionIndex != 0 && sectionFrames != 0 ) {
			int32_t section;
			if ( frames > sectionFrames && frame == frames - 1 ) { frame = 0; section = frames / sectionFrames + 1; }
			else { section = frame / sectionFrames; frame -= section * sectionFrames; }
			block = animAt<int32_t>( file.mdl, desc + sectionIndex + (int64_t) section * 8 );
			index = animAt<int32_t>( file.mdl, desc + sectionIndex + (int64_t) section * 8 + 4 );
		}
		for ( size_t i = 0; i < file.bones.size(); ++i ) {
			positions[i] = delta ? pod::Vector3f{} : file.bones[i].pos;
			orientations[i] = delta ? pod::Quaternion<>{ 0, 0, 0, 1 } : pod::Quaternion<>{ file.bones[i].quat.x, file.bones[i].quat.y, file.bones[i].quat.z, file.bones[i].quat.w };
		}
		if ( block < 0 || ( descFlags & 0x0020 ) ) return true; // (STUDIO_ALLZEROS: nothing of its own)
		const limen::stl::vector<uint8_t>* data = &file.mdl;
		int64_t at = desc + index;
		if ( block != 0 ) {
			if ( file.ani.empty() || block >= file.blocks ) return false;
			data = &file.ani;
			at = (int64_t) animAt<int32_t>( file.mdl, file.blockIndex + (int64_t) block * 8 ) + index;
		}
		for ( int guard = 0; guard < 1024; ++guard ) {
			const uint8_t boneID = animAt<uint8_t>( *data, at ), flags = animAt<uint8_t>( *data, at + 1 );
			const int16_t next = animAt<int16_t>( *data, at + 2 );
			if ( boneID == 255 ) break; // (no bone's: a delta that adds nothing)
			if ( boneID >= file.bones.size() ) return false;
			const auto& bone = file.bones[boneID];
			const bool relative = ( flags & 0x10 ) != 0; // (STUDIO_ANIM_DELTA: none of the bone's own under it)
			int64_t d = at + 4;
			if ( flags & 0x02 ) { // a quaternion in 48 bits
				const uint16_t x = animAt<uint16_t>( *data, d ), y = animAt<uint16_t>( *data, d + 2 ), z = animAt<uint16_t>( *data, d + 4 );
				pod::Quaternion<> q = { ( (int) x - 32768 ) / 32768.0f, ( (int) y - 32768 ) / 32768.0f, ( (int) ( z & 0x7FFF ) - 16384 ) / 16384.0f, 0.0f };
				q.w = std::sqrt( std::max( 0.0f, 1.0f - q.x * q.x - q.y * q.y - q.z * q.z ) );
				if ( z & 0x8000 ) q.w = -q.w;
				orientations[boneID] = q;
				d += 6;
			} else if ( flags & 0x20 ) { // in 64
				const uint64_t v = animAt<uint64_t>( *data, d );
				pod::Quaternion<> q = { ( (int64_t) ( v & 0x1FFFFF ) - 1048576 ) / 1048576.5f, ( (int64_t) ( ( v >> 21 ) & 0x1FFFFF ) - 1048576 ) / 1048576.5f, ( (int64_t) ( ( v >> 42 ) & 0x1FFFFF ) - 1048576 ) / 1048576.5f, 0.0f };
				q.w = std::sqrt( std::max( 0.0f, 1.0f - q.x * q.x - q.y * q.y - q.z * q.z ) );
				if ( ( v >> 63 ) & 1 ) q.w = -q.w;
				orientations[boneID] = q;
				d += 8;
			} else if ( flags & 0x08 ) {
				pod::Vector3f angles = relative ? pod::Vector3f{} : bone.rot;
				for ( int j = 0; j < 3; ++j ) {
					const int16_t offset = animAt<int16_t>( *data, d + 2 * j );
					if ( offset > 0 ) angles[j] += animTrack( *data, d + offset, frame, bone.rotscale[j] );
				}
				orientations[boneID] = animEuler( angles );
				d += 6;
			}
			if ( flags & 0x01 ) { // three half floats
				positions[boneID] = { halfToFloat( animAt<uint16_t>( *data, d ) ), halfToFloat( animAt<uint16_t>( *data, d + 2 ) ), halfToFloat( animAt<uint16_t>( *data, d + 4 ) ) };
			} else if ( flags & 0x04 ) { // offsets from the bone's own
				pod::Vector3f position = relative ? pod::Vector3f{} : bone.pos;
				for ( int j = 0; j < 3; ++j ) {
					const int16_t offset = animAt<int16_t>( *data, d + 2 * j );
					if ( offset > 0 ) position[j] += animTrack( *data, d + offset, frame, bone.posscale[j] );
				}
				positions[boneID] = position;
			}
			if ( next <= 0 ) break;
			at += next;
		}
		return true;
	}

	// the animation a sequence plays: a sequence blended over pose parameters is a grid of them, where they are 0 (forwards, not the first corner,
	// backwards); -1 none (a delta's, or none of its own)
	int32_t animdescOf( const AnimFile& file, int32_t s ) {
		const int64_t seq = file.sequenceIndex + (int64_t) s * 212;
		if ( animAt<int32_t>( file.mdl, seq + 12 ) & 0x0004 ) return -1;
		const int32_t blendIndex = animAt<int32_t>( file.mdl, seq + 60 );
		const int32_t groups[2] = { std::max( 1, animAt<int32_t>( file.mdl, seq + 68 ) ), std::max( 1, animAt<int32_t>( file.mdl, seq + 72 ) ) };
		int32_t pick[2] = { 0, 0 };
		for ( int k = 0; k < 2; ++k ) {
			const float start = animAt<float>( file.mdl, seq + 84 + 4 * k ), end = animAt<float>( file.mdl, seq + 92 + 4 * k );
			if ( groups[k] > 1 && end > start ) pick[k] = (int32_t) std::lround( std::clamp( ( 0.0f - start ) / ( end - start ), 0.0f, 1.0f ) * float( groups[k] - 1 ) );
		}
		const int32_t animdesc = animAt<int16_t>( file.mdl, seq + blendIndex + 2 * ( pick[0] + pick[1] * groups[0] ) );
		if ( animdesc < 0 || animdesc >= file.animdescs ) return -1;
		const int64_t desc = file.animdescIndex + (int64_t) animdesc * 100;
		const int32_t frames = animAt<int32_t>( file.mdl, desc + 16 ), descFlags = animAt<int32_t>( file.mdl, desc + 12 );
		if ( frames <= 0 || frames > 4096 || ( descFlags & ( 0x0004 | 0x0040 ) ) ) return -1;
		return animdesc;
	}
	// the pose Source shows a model in when nothing plays it: its first sequence's first frame, each bone's in the engine's axes and units (a bone the
	// sequence leaves alone, its own); false when there is none. A model's bind pose may lie another way: a crossbow bolt's lies across, its sequence
	// turns it along +x
	bool restPose( const limen::stl::string& filename, const limen::stl::vector<impl::MdlBone>& model, float scale, limen::stl::vector<pod::Vector3f>& positions, limen::stl::vector<pod::Quaternion<>>& orientations ) {
		AnimFile file;
		if ( !openAnimFile( file, filename, model ) ) return false;
		const int32_t animdesc = animdescOf( file, 0 );
		if ( animdesc < 0 ) return false;
		limen::stl::vector<pod::Vector3f> p( file.bones.size() );
		limen::stl::vector<pod::Quaternion<>> q( file.bones.size() );
		if ( !animPose( file, animdesc, 0, p, q ) ) return false;
		positions.resize( model.size() ); orientations.resize( model.size() );
		for ( size_t i = 0; i < model.size(); ++i ) { positions[i] = model[i].position; orientations[i] = model[i].orientation; }
		for ( size_t b = 0; b < file.bones.size(); ++b ) {
			if ( file.mainBone[b] < 0 ) continue;
			positions[file.mainBone[b]] = impl::convertPos( p[b], scale );
			orientations[file.mainBone[b]] = limen::quaternion::normalize( pod::Quaternion<>{ q[b].y, -q[b].z, -q[b].x, q[b].w } );
		}
		return true;
	}

	// sequences of a model and its includes, `all` or by name, appended to `out`; the first of a name wins
	void readAnimations( const limen::stl::string& filename, const limen::stl::vector<impl::MdlBone>& model, float scale, bool all, const limen::stl::vector<limen::stl::string>& wanted, limen::stl::vector<impl::MdlAnimation>& out, limen::stl::vector<limen::stl::string>& always ) {
		limen::stl::vector<uint8_t> main;
		if ( !limen::io::readAsBuffer( main, filename ) ) return;
		const size_t scheme = filename.find( "://" );
		const limen::stl::string root = scheme == limen::stl::string::npos ? limen::stl::string() : filename.substr( 0, scheme + 3 );

		limen::stl::vector<limen::stl::string> files = { filename };
		const int32_t includes = animAt<int32_t>( main, 336 ), includeIndex = animAt<int32_t>( main, 340 );
		for ( int32_t i = 0; i < includes && i < 64; ++i ) {
			limen::stl::string path = animString( main, includeIndex + (int64_t) i * 8 + animAt<int32_t>( main, includeIndex + (int64_t) i * 8 + 4 ) );
			for ( auto& c : path ) if ( c == '\\' ) c = '/';
			if ( !path.empty() ) files.emplace_back( root + limen::string::lowercase( path ) );
		}

		std::unordered_set<limen::stl::string> wantedLower, found, cellsMade;
		for ( auto& w : wanted ) wantedLower.insert( limen::string::lowercase( w ) );
		for ( size_t f = 0; f < files.size(); ++f ) {
			const auto& path = files[f];
			AnimFile file;
			if ( !openAnimFile( file, path, model ) ) { LIMEN_MSG_DEBUG_IN( Asset, "No sequences read from: {}", path ); continue; }
			size_t before = out.size();
			limen::stl::vector<pod::Vector3f> positions( file.bones.size() );
			limen::stl::vector<pod::Quaternion<>> orientations( file.bones.size() );
			const auto seqAt = [&]( int32_t s ) { return file.sequenceIndex + (int64_t) s * 212; };
			const auto labelOf = [&]( int32_t s ) { return animString( file.mdl, seqAt( s ) + animAt<int32_t>( file.mdl, seqAt( s ) + 4 ) ); };
			// its pose parameters' names (Source's: aim_yaw, move_yaw), what its grids are weighed by
			limen::stl::vector<limen::stl::string> poses;
			for ( int32_t k = 0, count = animAt<int32_t>( file.mdl, 300 ), index = animAt<int32_t>( file.mdl, 304 ); k < count && k < 64; ++k ) poses.emplace_back( animString( file.mdl, index + (int64_t) k * 20 + animAt<int32_t>( file.mdl, index + (int64_t) k * 20 ) ) );
			// those read: asked for (or all), what plays along with them (their autolayers, so on), and what plays over all (autoplay) once any is
			limen::stl::vector<uint8_t> take( file.sequences, 0 );
			limen::stl::vector<int32_t> pending;
			for ( int32_t s = 0; s < file.sequences; ++s ) if ( all || wantedLower.count( limen::string::lowercase( labelOf( s ) ) ) ) { take[s] = 1; pending.emplace_back( s ); }
			if ( !pending.empty() ) for ( int32_t s = 0; s < file.sequences; ++s ) if ( !take[s] && ( animAt<int32_t>( file.mdl, seqAt( s ) + 12 ) & 0x0008 ) ) { take[s] = 1; pending.emplace_back( s ); }
			while ( !pending.empty() ) {
				const int32_t s = pending.back(); pending.pop_back();
				const int32_t layers = animAt<int32_t>( file.mdl, seqAt( s ) + 148 ), layerIndex = animAt<int32_t>( file.mdl, seqAt( s ) + 152 );
				for ( int32_t l = 0; l < layers && l < 32; ++l ) {
					const int16_t other = animAt<int16_t>( file.mdl, seqAt( s ) + layerIndex + (int64_t) l * 24 );
					if ( 0 <= other && other < file.sequences && !take[other] ) { take[other] = 1; pending.emplace_back( other ); }
				}
			}
			// where its animation plants its feet: IK rules in the model or the animation block, mstudioikrule_t, 152 bytes
			const auto rulesOf = [&]( int32_t animdesc, impl::MdlAnimation& animation ) {
				const int64_t desc = file.animdescIndex + (int64_t) animdesc * 100;
				const int32_t count = animAt<int32_t>( file.mdl, desc + 60 ), inModel = animAt<int32_t>( file.mdl, desc + 64 ), inBlock = animAt<int32_t>( file.mdl, desc + 68 ), block = animAt<int32_t>( file.mdl, desc + 52 );
				const int32_t chains = animAt<int32_t>( file.mdl, 284 ), chainIndex = animAt<int32_t>( file.mdl, 288 );
				const limen::stl::vector<uint8_t>* data = NULL;
				int64_t at = -1;
				if ( count > 0 && count <= 32 && inModel ) { data = &file.mdl; at = desc + inModel; }
				else if ( count > 0 && count <= 32 && inBlock ) {
					if ( block == 0 ) { data = &file.mdl; at = desc + inBlock; }
					else if ( block > 0 && block < file.blocks && !file.ani.empty() ) { data = &file.ani; at = animAt<int32_t>( file.mdl, file.blockIndex + (int64_t) block * 8 ) + inBlock; }
				}
				for ( int32_t r = 0; data && r < count; ++r ) {
					const int64_t rule = at + (int64_t) r * 152;
					const int32_t type = animAt<int32_t>( *data, rule + 4 ), chain = animAt<int32_t>( *data, rule + 8 );
					if ( ( type != 2 && type != 3 ) || chain < 0 || chain >= chains ) continue;
					const int64_t chainAt = chainIndex + (int64_t) chain * 16;
					auto& out = animation.rules.emplace_back();
					out.chain = animString( file.mdl, chainAt + animAt<int32_t>( file.mdl, chainAt ) );
					out.type = type;
					out.start = animAt<float>( *data, rule + 76 ); out.peak = animAt<float>( *data, rule + 80 ); out.tail = animAt<float>( *data, rule + 84 ); out.end = animAt<float>( *data, rule + 88 );
				}
			};
			// an animation read into a clip of a name: per-bone local frames in engine axes; false: not decodable
			const auto decode = [&]( int32_t animdesc, const limen::stl::string& name, impl::MdlAnimation& animation ) {
				const int64_t desc = file.animdescIndex + (int64_t) animdesc * 100;
				const int32_t frames = animAt<int32_t>( file.mdl, desc + 16 ), descFlags = animAt<int32_t>( file.mdl, desc + 12 );
				if ( frames <= 0 || frames > 4096 || ( descFlags & 0x0040 ) ) return false; // (STUDIO_FRAMEANIM: another encoding, not read)
				animation.name = name;
				animation.fps = animAt<float>( file.mdl, desc + 8 );
				if ( !( animation.fps > 0.0f ) ) animation.fps = 30.0f;
				animation.loop = ( descFlags & 0x0001 ) != 0;
				animation.additive = ( descFlags & 0x0004 ) != 0;
				animation.frames = frames;
				rulesOf( animdesc, animation );
				// its movement (mstudiomovement_t, 44 bytes: its last frame, flags, its speeds, its yaw at its end, its way, where it is at its end
				// from the start): where it has gone by each frame, in a line from piece to piece (the root's move studiomdl took out of its bones, LX
				// LY: what moves an NPC that plays it); none that moves it, none
				if ( const int32_t pieces = animAt<int32_t>( file.mdl, desc + 20 ), piecesAt = animAt<int32_t>( file.mdl, desc + 24 ); pieces > 0 && pieces < 64 && frames > 1 && piecesAt > 0 ) {
					animation.motion.assign( frames, pod::Vector4f{} );
					int32_t from = 0;
					pod::Vector3f was = {};
					float wasYaw = 0.0f;
					bool moves = false;
					for ( int32_t p = 0; p < pieces; ++p ) {
						const int64_t at = desc + piecesAt + (int64_t) p * 44;
						if ( at + 44 > (int64_t) file.mdl.size() ) break;
						const int32_t to = std::clamp( animAt<int32_t>( file.mdl, at ), from, frames - 1 );
						const float yaw = animAt<float>( file.mdl, at + 16 );
						const pod::Vector3f there = { animAt<float>( file.mdl, at + 32 ), animAt<float>( file.mdl, at + 36 ), animAt<float>( file.mdl, at + 40 ) };
						for ( int32_t f = from; f <= to; ++f ) {
							const float t = to > from ? (float) ( f - from ) / (float) ( to - from ) : 1.0f;
							const auto moved = impl::convertPos( was + ( there - was ) * t, scale );
							// (Source's yaw turns the other way in engine axes, as an entity's angles do)
							animation.motion[f] = pod::Vector4f{ moved.x, moved.y, moved.z, -( wasYaw + ( yaw - wasYaw ) * t ) * 0.0174532925f };
						}
						moves = moves || limen::vector::norm( there ) > 1.0e-3f || std::fabs( yaw ) > 1.0e-3f;
						from = to; was = there; wasYaw = yaw;
					}
					for ( int32_t f = from + 1; f < frames; ++f ) animation.motion[f] = animation.motion[from];
					if ( !moves ) animation.motion.clear();
				}
				limen::stl::vector<int32_t> track( file.bones.size(), -1 );
				for ( size_t b = 0; b < file.bones.size(); ++b ) {
					if ( file.mainBone[b] < 0 ) continue;
					track[b] = (int32_t) animation.nodes.size();
					animation.nodes.emplace_back( file.mainBone[b] );
				}
				animation.positions.assign( animation.nodes.size(), limen::stl::vector<pod::Vector3f>( frames ) );
				animation.orientations.assign( animation.nodes.size(), limen::stl::vector<pod::Quaternion<>>( frames ) );
				for ( int32_t at = 0; at < frames; ++at ) {
					if ( !animPose( file, animdesc, at, positions, orientations ) ) return false;
					for ( size_t b = 0; b < file.bones.size(); ++b ) {
						if ( track[b] < 0 ) continue;
						animation.positions[track[b]][at] = impl::convertPos( positions[b], scale );
						animation.orientations[track[b]][at] = limen::quaternion::normalize( pod::Quaternion<>{ orientations[b].y, -orientations[b].z, -orientations[b].x, orientations[b].w } );
					}
				}
				return true;
			};
			// a grid's cell: its animation's clip, once for all the grids that share it ("@" and its name)
			const auto cellOf = [&]( int32_t animdesc ) -> limen::stl::string {
				if ( animdesc < 0 || animdesc >= file.animdescs ) return "";
				const int64_t desc = file.animdescIndex + (int64_t) animdesc * 100;
				auto name = "@" + animString( file.mdl, desc + animAt<int32_t>( file.mdl, desc + 4 ) );
				if ( f > 0 ) name += FMT_FORMAT( "#{}", f ); // (an included model's apart from the model's own)
				if ( cellsMade.count( name ) ) return name;
				impl::MdlAnimation animation;
				if ( !decode( animdesc, name, animation ) ) return "";
				cellsMade.insert( name );
				out.emplace_back( std::move( animation ) );
				return name;
			};
			for ( int32_t s = 0; s < file.sequences; ++s ) {
				if ( !take[s] ) continue;
				const int64_t seq = seqAt( s );
				const limen::stl::string label = labelOf( s );
				const limen::stl::string lower = limen::string::lowercase( label );
				if ( label.empty() || found.count( lower ) ) continue;
				const int32_t flags = animAt<int32_t>( file.mdl, seq + 12 );
				const int32_t blendIndex = animAt<int32_t>( file.mdl, seq + 60 );
				const int32_t groups[2] = { std::max( 1, animAt<int32_t>( file.mdl, seq + 68 ) ), std::max( 1, animAt<int32_t>( file.mdl, seq + 72 ) ) };
				impl::MdlAnimation animation;
				if ( groups[0] * groups[1] == 1 || groups[0] * groups[1] > 64 ) {
					if ( !decode( animAt<int16_t>( file.mdl, seq + blendIndex ), label, animation ) ) { LIMEN_MSG_DEBUG_IN( Asset, "Could not decode the animation: {}", label ); continue; }
				} else {
					// a grid of its blends over its pose parameters, its length its middle one's (where they are 0)
					auto& grid = animation.grid;
					grid.columns = (uint32_t) groups[0]; grid.rows = (uint32_t) groups[1];
					for ( int k = 0; k < 2; ++k ) {
						const int32_t parameter = animAt<int32_t>( file.mdl, seq + 76 + 4 * k );
						if ( groups[k] > 1 && 0 <= parameter && parameter < (int32_t) poses.size() ) grid.parameters.emplace_back( poses[parameter] );
						else if ( groups[k] > 1 ) grid.parameters.emplace_back( "" );
						grid.from[k] = animAt<float>( file.mdl, seq + 84 + 4 * k ); grid.to[k] = animAt<float>( file.mdl, seq + 92 + 4 * k );
					}
					bool good = true;
					for ( int32_t c = 0; c < groups[0] * groups[1] && good; ++c ) {
						const auto cell = cellOf( animAt<int16_t>( file.mdl, seq + blendIndex + 2 * c ) );
						good = !cell.empty();
						grid.cells.emplace_back( cell );
					}
					if ( !good ) { LIMEN_MSG_DEBUG_IN( Asset, "Could not decode the blends of: {}", label ); continue; }
					const int32_t middle = animdescOf( file, s );
					const int64_t desc = file.animdescIndex + (int64_t) std::max( 0, middle >= 0 ? middle : (int32_t) animAt<int16_t>( file.mdl, seq + blendIndex ) ) * 100;
					animation.name = label;
					rulesOf( (int32_t) ( ( desc - file.animdescIndex ) / 100 ), animation ); // (its feet planted as its middle's)
					animation.fps = animAt<float>( file.mdl, desc + 8 );
					if ( !( animation.fps > 0.0f ) ) animation.fps = 30.0f;
					animation.frames = animAt<int32_t>( file.mdl, desc + 16 );
					animation.loop = ( flags & 0x0001 ) != 0;
				}
				animation.additive = ( flags & 0x0004 ) != 0;
				animation.local = animation.additive && ( flags & 0x0010 ) != 0;
				// how much of it each bone takes: its weight list, a float a bone of its file (kept only where one is not whole)
				{
					const int32_t list = animAt<int32_t>( file.mdl, seq + 156 );
					limen::stl::vector<float> weights( model.size(), 1.0f );
					bool any = false;
					for ( size_t b = 0; list > 0 && b < file.bones.size(); ++b ) {
						const float w = animAt<float>( file.mdl, seq + list + (int64_t) b * 4 );
						if ( file.mainBone[b] < 0 || !std::isfinite( w ) || w == 1.0f ) continue;
						weights[file.mainBone[b]] = std::clamp( w, 0.0f, 1.0f );
						any = true;
					}
					if ( any ) animation.weights = std::move( weights );
				}
				// what plays along with it: mstudioautolayer_t, 24 bytes (a layer weighed by a pose parameter, STUDIO_AL_POSE, wholly)
				const int32_t layers = animAt<int32_t>( file.mdl, seq + 148 ), layerIndex = animAt<int32_t>( file.mdl, seq + 152 );
				for ( int32_t l = 0; l < layers && l < 32; ++l ) {
					const int64_t at = seq + layerIndex + (int64_t) l * 24;
					const int16_t other = animAt<int16_t>( file.mdl, at );
					if ( other < 0 || other >= file.sequences ) continue;
					pod::clip::Layer layer;
					layer.clip = labelOf( other );
					const int32_t layerFlags = animAt<int32_t>( file.mdl, at + 4 );
					const float ramp[4] = { animAt<float>( file.mdl, at + 8 ), animAt<float>( file.mdl, at + 12 ), animAt<float>( file.mdl, at + 16 ), animAt<float>( file.mdl, at + 20 ) };
					if ( !( layerFlags & 0x4000 ) && std::isfinite( ramp[0] ) && std::isfinite( ramp[1] ) && std::isfinite( ramp[2] ) && std::isfinite( ramp[3] ) ) { layer.start = ramp[0]; layer.peak = ramp[1]; layer.tail = ramp[2]; layer.end = ramp[3]; }
					layer.eased = ( layerFlags & 0x0040 ) != 0; // (STUDIO_AL_SPLINE)
					animation.layers.emplace_back( std::move( layer ) );
				}
				if ( flags & 0x0008 ) always.emplace_back( label ); // (STUDIO_AUTOPLAY)
				found.insert( lower );
				out.emplace_back( std::move( animation ) );
			}
			LIMEN_MSG_DEBUG_IN( Asset, "{} animations read from {} ({} sequences)", out.size() - before, path, file.sequences );
		}
	}
}

bool ext::valve::mdlSequences( const limen::stl::string& filename, limen::stl::vector<Sequence>& out ) {
	using impl::animAt;
	// its own, then those of the models it includes ($includemodel: an NPC's animations, police_animations.mdl), the first of a name kept
	limen::stl::vector<limen::stl::string> files = { filename };
	{
		limen::stl::vector<uint8_t> main;
		if ( !limen::io::exists( filename ) || !limen::io::readAsBuffer( main, filename ) || main.size() < 400 || animAt<int32_t>( main, 0 ) != 0x54534449 ) return false;
		const size_t scheme = filename.find( "://" );
		const limen::stl::string root = scheme == limen::stl::string::npos ? limen::stl::string() : filename.substr( 0, scheme + 3 );
		const int32_t includes = animAt<int32_t>( main, 336 ), includeIndex = animAt<int32_t>( main, 340 );
		for ( int32_t i = 0; i < includes && i < 64; ++i ) {
			limen::stl::string path = impl::animString( main, includeIndex + (int64_t) i * 8 + animAt<int32_t>( main, includeIndex + (int64_t) i * 8 + 4 ) );
			for ( auto& c : path ) if ( c == '\\' ) c = '/';
			if ( !path.empty() ) files.emplace_back( root + limen::string::lowercase( path ) );
		}
	}
	std::unordered_set<limen::stl::string> named;
	for ( const auto& sequence : out ) named.insert( limen::string::lowercase( sequence.name ) );
	for ( const auto& path : files ) {
		limen::stl::vector<uint8_t> mdl;
		if ( !limen::io::exists( path ) || !limen::io::readAsBuffer( mdl, path ) || mdl.size() < 400 || animAt<int32_t>( mdl, 0 ) != 0x54534449 ) continue;
		const int32_t animdescs = animAt<int32_t>( mdl, 180 ), animdescIndex = animAt<int32_t>( mdl, 184 ), sequences = animAt<int32_t>( mdl, 188 ), sequenceIndex = animAt<int32_t>( mdl, 192 );
		for ( int32_t s = 0; s < sequences && s < 1024; ++s ) {
			const int64_t seq = sequenceIndex + (int64_t) s * 212;
			Sequence sequence;
			sequence.name = impl::animString( mdl, seq + animAt<int32_t>( mdl, seq + 4 ) );
			sequence.activity = impl::animString( mdl, seq + animAt<int32_t>( mdl, seq + 8 ) );
			// its first blend's animation: (frames - 1) / fps
			const int32_t animdesc = animAt<int16_t>( mdl, seq + animAt<int32_t>( mdl, seq + 60 ) );
			if ( 0 <= animdesc && animdesc < animdescs ) {
				const int64_t desc = animdescIndex + (int64_t) animdesc * 100;
				const float fps = animAt<float>( mdl, desc + 8 );
				const int32_t frames = animAt<int32_t>( mdl, desc + 16 );
				if ( fps > 0.0f && frames > 1 ) sequence.seconds = (float) ( frames - 1 ) / fps;
			}
			// its events that play a sound (AE_CL_PLAYSOUND, 5004, or named so) or stop one (named AE_CL_STOPSOUND): mstudioevent_t, 80 bytes, its cycle,
			// event, type, options
			const int32_t events = animAt<int32_t>( mdl, seq + 24 ), eventIndex = animAt<int32_t>( mdl, seq + 28 );
			for ( int32_t e = 0; e < events && e < 64; ++e ) {
				const int64_t at = seq + eventIndex + (int64_t) e * 80;
				const int32_t event = animAt<int32_t>( mdl, at + 4 ), type = animAt<int32_t>( mdl, at + 8 );
				const auto named = ( type & ( 1 << 10 ) ) ? impl::animString( mdl, at + animAt<int32_t>( mdl, at + 76 ) ) : limen::stl::string();
				const bool stops = named == "AE_CL_STOPSOUND";
				limen::stl::string options;
				for ( int64_t k = at + 12; k < at + 76 && k < (int64_t) mdl.size() && mdl[k]; ++k ) options += (char) mdl[k];
				if ( event == 1003 || named == "SCRIPT_EVENT_FIREEVENT" ) { sequence.fired.emplace_back( Sequence::Fired{ animAt<float>( mdl, at ) * sequence.seconds, (int32_t) std::atoi( options.c_str() ) } ); continue; }
				if ( event != 5004 && named != "AE_CL_PLAYSOUND" && !stops ) continue;
				if ( !options.empty() ) sequence.sounds.emplace_back( Sequence::Sound{ animAt<float>( mdl, at ) * sequence.seconds, limen::string::trim( options ), stops } );
			}
			if ( !sequence.name.empty() && named.insert( limen::string::lowercase( sequence.name ) ).second ) out.emplace_back( std::move( sequence ) );
		}
	}
	return !out.empty();
}
bool ext::valve::mdlAttachments( const limen::stl::string& filename, limen::stl::vector<Attachment>& out ) {
	using impl::animAt;
	limen::stl::vector<uint8_t> mdl;
	if ( !limen::io::exists( filename ) || !limen::io::readAsBuffer( mdl, filename ) || mdl.size() < 400 || animAt<int32_t>( mdl, 0 ) != 0x54534449 ) return false;
	const int32_t bones = animAt<int32_t>( mdl, 156 ), boneIndex = animAt<int32_t>( mdl, 160 ), count = animAt<int32_t>( mdl, 240 ), index = animAt<int32_t>( mdl, 244 );
	// its bones as Source shows the model when nothing plays it (impl::restPose: its first sequence's first frame, which may turn a bone off its bind
	// pose, as w_portalgun's idle turns its one a quarter), each in the model's space: an attachment is on its bone as it is posed, as drawn
	limen::stl::vector<impl::MdlBone> skeleton( std::max( 0, std::min( bones, 256 ) ) );
	for ( int32_t i = 0; i < (int32_t) skeleton.size(); ++i ) {
		const int64_t b = boneIndex + (int64_t) i * sizeof( impl::mstudiobone_t );
		if ( b + (int64_t) sizeof( impl::mstudiobone_t ) > (int64_t) mdl.size() ) { skeleton.clear(); break; }
		const auto& src = *(const impl::mstudiobone_t*)( mdl.data() + b );
		skeleton[i].name = impl::animString( mdl, b + src.sznameindex );
		skeleton[i].parent = src.parent;
		skeleton[i].position = impl::convertPos( src.pos );
		skeleton[i].orientation = limen::quaternion::normalize( pod::Quaternion<>{ src.quat.y, -src.quat.z, -src.quat.x, src.quat.w } );
	}
	limen::stl::vector<pod::Vector3f> restPositions;
	limen::stl::vector<pod::Quaternion<>> restOrientations;
	limen::stl::vector<pod::Transform<>> posed;
	if ( !skeleton.empty() && impl::restPose( filename, skeleton, impl::sourceToMeters, restPositions, restOrientations ) ) {
		posed.resize( skeleton.size() );
		for ( size_t i = 0; i < skeleton.size(); ++i ) {
			pod::Transform<> local; local.position = restPositions[i]; local.orientation = restOrientations[i];
			const int32_t parent = skeleton[i].parent;
			if ( parent < 0 || parent >= (int32_t) i ) { posed[i] = local; continue; }
			posed[i].position = posed[parent].position + limen::quaternion::rotate( posed[parent].orientation, local.position );
			posed[i].orientation = limen::quaternion::normalize( limen::quaternion::multiply( posed[parent].orientation, local.orientation ) );
		}
	}
	// mstudioattachment_t: its name, flags, its bone, the 3x4 matrix of its place on it (its last column where), 8 unused
	for ( int32_t a = 0; a < count && a < 256; ++a ) {
		const int64_t at = index + (int64_t) a * 92;
		Attachment attachment;
		attachment.name = impl::animString( mdl, at + animAt<int32_t>( mdl, at ) );
		const int32_t bone = animAt<int32_t>( mdl, at + 8 );
		float local[12];
		for ( int i = 0; i < 12; ++i ) local[i] = animAt<float>( mdl, at + 12 + i * 4 );
		const pod::Vector3f position = { local[3], local[7], local[11] }, forward = { local[0], local[4], local[8] };
		pod::Vector3f place = position, way = forward;
		if ( 0 <= bone && bone < bones ) {
			const int64_t b = boneIndex + (int64_t) bone * sizeof( impl::mstudiobone_t );
			attachment.bone = impl::animString( mdl, b + animAt<int32_t>( mdl, b ) );
			// (its bone at rest: poseToBone's inverse, the model to the bone a turn and a move, rows of three and where)
			float m[12];
			for ( int i = 0; i < 12; ++i ) m[i] = animAt<float>( mdl, b + (int64_t) offsetof( impl::mstudiobone_t, poseToBone ) + i * 4 );
			const auto turned = [&]( const pod::Vector3f& v ) { return pod::Vector3f{ m[0] * v.x + m[4] * v.y + m[8] * v.z, m[1] * v.x + m[5] * v.y + m[9] * v.z, m[2] * v.x + m[6] * v.y + m[10] * v.z }; };
			place = turned( position - pod::Vector3f{ m[3], m[7], m[11] } );
			way = turned( forward );
		}
		attachment.position = impl::convertPos( position );
		// (its turn on its bone: the matrix's, as the bones' quaternions come over)
		{
			const float m00 = local[0], m01 = local[1], m02 = local[2], m10 = local[4], m11 = local[5], m12 = local[6], m20 = local[8], m21 = local[9], m22 = local[10];
			pod::Quaternion<> q;
			const float trace = m00 + m11 + m22;
			if ( trace > 0.0f ) { const float s = std::sqrt( trace + 1.0f ) * 2.0f; q = { ( m21 - m12 ) / s, ( m02 - m20 ) / s, ( m10 - m01 ) / s, 0.25f * s }; }
			else if ( m00 > m11 && m00 > m22 ) { const float s = std::sqrt( 1.0f + m00 - m11 - m22 ) * 2.0f; q = { 0.25f * s, ( m01 + m10 ) / s, ( m02 + m20 ) / s, ( m21 - m12 ) / s }; }
			else if ( m11 > m22 ) { const float s = std::sqrt( 1.0f + m11 - m00 - m22 ) * 2.0f; q = { ( m01 + m10 ) / s, 0.25f * s, ( m12 + m21 ) / s, ( m02 - m20 ) / s }; }
			else { const float s = std::sqrt( 1.0f + m22 - m00 - m11 ) * 2.0f; q = { ( m02 + m20 ) / s, ( m12 + m21 ) / s, 0.25f * s, ( m10 - m01 ) / s }; }
			attachment.turn = limen::quaternion::normalize( pod::Quaternion<>{ q.y, -q.z, -q.x, q.w } );
		}
		attachment.place = impl::convertPos( place );
		attachment.way = limen::vector::normalize( impl::convertPos( way, 1.0f ) );
		if ( 0 <= bone && bone < (int32_t) posed.size() ) {
			attachment.place = posed[bone].position + limen::quaternion::rotate( posed[bone].orientation, attachment.position );
			attachment.way = limen::vector::normalize( limen::quaternion::rotate( posed[bone].orientation, limen::vector::normalize( impl::convertPos( forward, 1.0f ) ) ) );
		}
		if ( !attachment.name.empty() ) out.emplace_back( std::move( attachment ) );
	}
	return !out.empty();
}
limen::stl::vector<limen::stl::string> ext::valve::mdlFollowers( const limen::stl::string& filename ) {
	using impl::animAt;
	limen::stl::vector<limen::stl::string> out;
	limen::stl::vector<uint8_t> mdl;
	if ( !limen::io::exists( filename ) || !limen::io::readAsBuffer( mdl, filename ) || mdl.size() < sizeof( impl::studiohdr_t ) || animAt<int32_t>( mdl, 0 ) != 0x54534449 ) return out;
	const int32_t index = animAt<int32_t>( mdl, offsetof( impl::studiohdr_t, keyvalueindex ) ), size = animAt<int32_t>( mdl, offsetof( impl::studiohdr_t, keyvaluesize ) );
	if ( index <= 0 || size <= 0 || (size_t) index + (size_t) size > mdl.size() ) return out;
	ext::valve::KeyValues keys;
	ext::valve::parseKeyValues( keys, limen::stl::string( (const char*) mdl.data() + index, strnlen( (const char*) mdl.data() + index, (size_t) size ) ) );
	// (its text is one block, "mdlkeyvalue", of what $keyvalues says)
	const auto* followers = keys.find( "bone_followers" );
	for ( const auto& block : keys.children ) if ( !followers && block.block ) followers = block.find( "bone_followers" );
	if ( followers && followers->block ) for ( const auto& entry : followers->children ) if ( !entry.block && limen::string::lowercase( entry.key ) == "bone" && !entry.value.empty() ) out.emplace_back( entry.value );
	return out;
}
int32_t ext::valve::phySolids( const limen::stl::string& filename ) {
	const limen::stl::string phy = filename.substr( 0, filename.find_last_of( '.' ) ) + ".phy";
	limen::stl::vector<uint8_t> buffer;
	if ( !limen::io::exists( phy ) || !limen::io::readAsBuffer( buffer, phy ) || buffer.size() < 16 ) return 0;
	return std::max( 0, *(const int32_t*)( buffer.data() + 8 ) );
}
limen::stl::string ext::valve::mdlVariant( const limen::stl::string& filename, int32_t body, int32_t skin ) {
	return body == 0 && skin == 0 ? filename : FMT_FORMAT( "{}#body{}skin{}", filename, body, skin );
}
bool ext::valve::loadMdl( limen::graph::ImportContext& import, const limen::stl::string& filename, int32_t body, int32_t skin, ModelBody* modelBody ) {
	// (a map's models are drawn as they are: posed as Source shows them)
	limen::stl::vector<impl::MdlBone> bones;
	const size_t before = limen::graph::ownModel( import ).materials.size();
	if ( !impl::readMdl( import, filename, impl::sourceToMeters, "", &bones, NULL, body, skin, modelBody, true ) ) return false;
	// (Portal puts none on a model: its materials take none)
	const auto& materials = limen::graph::ownModel( import ).materials;
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	for ( size_t i = before; i < materials.size(); ++i ) resources.materials[materials[i]].flags |= pod::Material::Flags::NO_PORTAL;
	impl::readCollider( import, filename, ext::valve::mdlVariant( filename, body, skin ), impl::sourceToMeters, modelBody );
	return true;
}

bool ext::valve::mdlVertexLight( const limen::stl::string& filename, int32_t body, int32_t lod, const limen::stl::vector<uint8_t>& vhv, limen::stl::vector<uint32_t>& out ) {
	out.clear();
	limen::stl::vector<uint8_t> mdl, vtx, vvd;
	const auto stem = filename.substr( 0, filename.find_last_of( '.' ) );
	if ( !limen::io::readAsBuffer( mdl, filename ) || !limen::io::readAsBuffer( vtx, stem + ".dx90.vtx" ) || !limen::io::readAsBuffer( vvd, stem + ".vvd" ) ) return false;
	if ( mdl.size() < sizeof(impl::studiohdr_t) || vtx.size() < sizeof(impl::vtxHeader_t) || vvd.size() < sizeof(impl::vertexFileHeader_t) ) return false;
	const auto* mdlHdr = (const impl::studiohdr_t*) mdl.data();
	const auto* vtxHdr = (const impl::vtxHeader_t*) vtx.data();
	const auto* vvdHdr = (const impl::vertexFileHeader_t*) vvd.data();
	// HardwareVerts::FileHeader_t (40 bytes: version 2, the model's checksum, flags, 4 bytes a vertex, vertices, meshes) and a MeshHeader_t of 28 a mesh
	struct Header { int32_t version; uint32_t checksum, flags, size, vertices; int32_t meshes; uint32_t unused[4]; };
	struct Mesh { uint32_t lod, vertices, offset, unused[4]; };
	if ( vhv.size() < sizeof(Header) ) return false;
	Header header; std::memcpy( &header, vhv.data(), sizeof(Header) );
	if ( header.version != 2 || header.size != 4 || header.checksum != (uint32_t) mdlHdr->checksum || vtxHdr->checksum != mdlHdr->checksum || header.meshes < 0 || sizeof(Header) + (size_t) header.meshes * sizeof(Mesh) > vhv.size() ) return false;
	lod = std::clamp( lod, 0, std::max( 0, vvdHdr->numLODs - 1 ) ); // (as readMdl)
	const auto keys = impl::vertexKeys( vtxHdr, mdlHdr, lod, body );
	out.assign( keys.size(), 0u );
	// its meshes as VRAD wrote them (vradstaticprops.cpp ApplyLightingToStaticProp): every body part's every model, every LOD of the VTX, every mesh,
	// every strip group, a colour a strip group vertex (BGRA in Source's vertex light space: x 0.5, to the 1/2.2: LinearToVertexLight)
	const impl::vtxBodyPart_t* bodyParts = (const impl::vtxBodyPart_t*)( vtx.data() + vtxHdr->bodyPartOffset );
	const impl::mstudiobodyparts_t* mdlBodyParts = (const impl::mstudiobodyparts_t*)( mdl.data() + mdlHdr->bodypartindex );
	int32_t next = 0;
	for ( int bp = 0; bp < vtxHdr->numBodyParts; ++bp ) {
		const impl::vtxModel_t* models = (const impl::vtxModel_t*)( (const uint8_t*) &bodyParts[bp] + bodyParts[bp].modelOffset );
		const int32_t chosen = bp < mdlHdr->numbodyparts ? impl::chosenModel( mdlBodyParts[bp], body ) : -1;
		for ( int m = 0; m < bodyParts[bp].numModels; ++m ) {
			const impl::vtxModelLOD_t* lods = (const impl::vtxModelLOD_t*)( (const uint8_t*) &models[m] + models[m].lodOffset );
			for ( int l = 0; l < vtxHdr->numLODs && l < models[m].numLODs; ++l ) {
				const impl::vtxMesh_t* meshes = (const impl::vtxMesh_t*)( (const uint8_t*) &lods[l] + lods[l].meshOffset );
				for ( int meshID = 0; meshID < lods[l].numMeshes; ++meshID ) {
					const impl::vtxStripGroup_t* groups = (const impl::vtxStripGroup_t*)( (const uint8_t*) &meshes[meshID] + meshes[meshID].stripGroupHeaderOffset );
					for ( int sg = 0; sg < meshes[meshID].numStripGroups; ++sg, ++next ) {
						if ( next >= header.meshes ) return false;
						Mesh mesh; std::memcpy( &mesh, vhv.data() + sizeof(Header) + (size_t) next * sizeof(Mesh), sizeof(Mesh) );
						if ( mesh.vertices != (uint32_t) groups[sg].numVerts || (size_t) mesh.offset + (size_t) mesh.vertices * 4 > vhv.size() ) return false; // (laid out otherwise)
						if ( m != chosen || l != std::min( lod, models[m].numLODs - 1 ) ) continue;
						const impl::vtxVertex_t* vertices = (const impl::vtxVertex_t*)( (const uint8_t*) &groups[sg] + groups[sg].vertOffset );
						for ( int k = 0; k < groups[sg].numVerts; ++k ) {
							const auto key = keys.find( impl::vertexKeyOf( bp, meshID, vertices[k].origMeshVertID ) );
							if ( key == keys.end() ) continue;
							const uint8_t* c = vhv.data() + mesh.offset + (size_t) k * 4;
							const auto linear = []( uint8_t v ) { return std::pow( std::min( v / 255.0f * 2.0f, 4.0f ), 2.2f ); };
							out[key->second] = limen::quant::encodeRGBE( pod::Vector3f{ linear( c[2] ), linear( c[1] ), linear( c[0] ) } );
						}
					}
				}
			}
		}
	}
	return next == header.meshes;
}

void ext::valve::readMdl( limen::graph::ImportContext& import, const limen::stl::string& filename ) {
	limen::graph::preprocess( import, filename );
	auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
	auto& model = limen::graph::ownModel( import );

	limen::stl::string key = import.model->key;
	if ( key != "" ) key += ":";
	const auto asked = limen::graph::importerSettings<ext::valve::Import>( import );
	float scale = !limen::property::isUnset( asked.scale ) ? asked.scale : impl::sourceToMeters;

	limen::stl::vector<impl::MdlBone> bones;
	limen::stl::vector<impl::MdlChain> chains;
	int32_t meshID = (int32_t) model.meshes.size();
	ext::valve::ModelBody modelBody;
	if ( !impl::readMdl( import, filename, scale, key, &bones, &chains, asked.body, asked.skin, &modelBody ) ) return;
	impl::readCollider( import, filename, key + ext::valve::mdlVariant( filename, asked.body, asked.skin ), scale, &modelBody ); // its mesh's name: the collider is paired by it
	// its other skins, a mesh each of the same vertices and joints (what is drawn with by turns: limen::AnimatedBehavior's skins)
	for ( const int32_t skin : asked.skins ) {
		if ( skin == asked.skin || std::find( model.meshes.begin(), model.meshes.end(), key + ext::valve::mdlVariant( filename, asked.body, skin ) ) != model.meshes.end() ) continue;
		limen::stl::vector<impl::MdlBone> scratch;
		impl::readMdl( import, filename, scale, key, &scratch, NULL, asked.body, skin );
	}
	if ( modelBody.mass > 0.0f ) limen::graph::builderOf( import ).set( "physics.mass", modelBody.mass ); // read where `physics.model mass` asks for it
	if ( modelBody.centered ) limen::graph::builderOf( import ).set( "physics.center", modelBody.center ); // its collider's, about which a holder's hull body is
	for ( const auto& name : model.materials ) resources.materials[name].flags |= pod::Material::Flags::NO_PORTAL; // (as a map's models: loadMdl)

	// the nodes: each bone at its own index, which the vertices' joints refer to, then the model; the bones posed as Source poses a model nothing
	// plays (impl::restPose), their bind pose where it has no sequence
	const int32_t modelID = (int32_t) bones.size();
	model.nodes.resize( bones.size() + 1 );
	limen::stl::vector<pod::Vector3f> restPositions;
	limen::stl::vector<pod::Quaternion<>> restOrientations;
	const bool posed = impl::restPose( filename, bones, scale, restPositions, restOrientations );
	for ( int32_t i = 0; i < (int32_t) bones.size(); ++i ) {
		auto& node = model.nodes[i];
		node.parent = bones[i].parent;
		limen::graph::builderOf( import, i ).name( bones[i].name ).position( posed ? restPositions[i] : bones[i].position ).orientation( posed ? restOrientations[i] : bones[i].orientation );
		if ( node.parent < 0 ) model.root.children.emplace_back( i );
		else model.nodes[node.parent].children.emplace_back( i );
	}
	{
		auto& node = model.nodes[modelID];
		limen::graph::builderOf( import, modelID ).name( limen::io::basename( filename ) );
		node.parent = -1;
		node.mesh = meshID;
		node.skin = 0;
		model.root.children.emplace_back( modelID );
	}

	// every bone is a joint in bone order, the inverse bind is the inverse of the bone's place in the bind pose (parents before children)
	{
		limen::stl::vector<pod::Matrix4f> bind( bones.size() );
		for ( size_t i = 0; i < bones.size(); ++i ) {
			pod::Transform<> local;
			local.position = bones[i].position;
			local.orientation = bones[i].orientation;
			const pod::Matrix4f matrix = limen::transform::model( local );
			bind[i] = bones[i].parent >= 0 && bones[i].parent < (int32_t) i ? limen::matrix::multiply( bind[bones[i].parent], matrix ) : matrix;
		}
		auto& name = model.skins.emplace_back( key + filename + ":skin" );
		auto& skin = resources.skins[name];
		skin.name = filename;
		skin.joints.resize( bones.size() );
		skin.inverseBindMatrices.resize( bones.size() );

		for ( size_t i = 0; i < bones.size(); ++i ) {
			skin.joints[i] = (int32_t) i;
			skin.inverseBindMatrices[i] = limen::matrix::inverse( bind[i] );
		}
		// its joints follow the nodes even when nothing plays, where that pose is not the bind pose (else they are left as bound: no cost)
		if ( posed ) for ( size_t i = 0; i < bones.size() && !skin.posed; ++i ) {
			const auto d = restPositions[i] - bones[i].position;
			const float turned = std::abs( std::abs( limen::vector::dot( restOrientations[i], bones[i].orientation ) ) - 1.0f );
			skin.posed = limen::vector::norm( d ) > 1.0e-4f || turned > 1.0e-5f;
		}
		// (and drawn skinned, which a description of it need not say: a model drawn unskinned shows its vertices as they are, in the bind pose)
		if ( skin.posed ) limen::graph::builderOf( import ).set( "graph.renderer.skinned", true );
	}

	impl::Vmts vmts;
	impl::loadMaterialImages( import, resources, vmts );
	if ( !modelBody.surface.empty() ) for ( const auto& material : model.materials ) limen::graph::ofHolder<limen::sound::Surfaces>( import ).byMaterial[material] = modelBody.surface;
	impl::describeSurfaces( import );
	pod::rig::Ragdoll ragdoll;
	if ( impl::readPhy( filename, scale, ragdoll ) ) {
		auto& builder = limen::graph::builderOf( import );
		builder.set( "graph.ragdoll.bodies", ragdoll.bodies );
		builder.set( "graph.ragdoll.constraints", ragdoll.constraints );
		builder.set( "graph.ragdoll.selfCollide", ragdoll.selfCollide );
		builder.set( "graph.ragdoll.collide", ragdoll.collide );
	} else LIMEN_MSG_DEBUG_IN( Asset, "No physics for the model: {}", filename );
	impl::describeRig( import, bones, chains, scale, ragdoll );

	// `valve.animations`: true for all sequences, or a cheaper list; plus the ragdoll's starting one
	{
		const bool all = asked.animations;
		limen::stl::vector<limen::stl::string> wanted = asked.sequences;
		limen::Animator::Rigging rigging; // the entity's ragdoll settings: its starting clip is read too
		limen::description::load( limen::graph::layersOf( import ), limen::Animator::Rigging::properties(), &rigging );
		if ( !rigging.ragdoll.animation.empty() ) wanted.emplace_back( rigging.ragdoll.animation );
		if ( all || !wanted.empty() ) {
			limen::stl::vector<impl::MdlAnimation> animations;
			limen::stl::vector<limen::stl::string> always;
			impl::readAnimations( filename, bones, scale, all, wanted, animations, always );
			if ( !always.empty() ) limen::graph::builderOf( import ).set( "graph.animations.layers", always );
			limen::stl::unordered_map<limen::stl::string, limen::stl::vector<pod::rig::Rule>> rules;
			for ( auto& source : animations ) {
				auto& name = model.animations.emplace_back( key + source.name );
				auto& animation = resources.animations[name];
				animation.name = source.name;
				animation.grid = source.grid; animation.additive = source.additive; animation.local = source.local; animation.weights = source.weights; animation.layers = source.layers;
				animation.motion = source.motion;
				// where a foot is on the ground, for rig foot locks: by animation, chain, cycle
				for ( auto& rule : source.rules ) {
					auto& entry = rules[source.name].emplace_back();
					entry.chain = rule.chain; entry.type = rule.type;
					entry.start = rule.start; entry.peak = rule.peak; entry.tail = rule.tail; entry.end = rule.end;
				}
				animation.start = 0.0f;
				animation.end = std::max( 0, source.frames - 1 ) / source.fps;
				for ( size_t t = 0; t < source.nodes.size(); ++t ) {
					for ( int path = 0; path < 2; ++path ) {
						auto& sampler = animation.samplers.emplace_back();
						sampler.interpolator = "LINEAR";
						sampler.inputs.reserve( source.frames );
						sampler.outputs.reserve( source.frames );
						for ( int32_t f = 0; f < source.frames; ++f ) {
							sampler.inputs.emplace_back( f / source.fps );
							if ( path == 0 ) sampler.outputs.emplace_back( pod::Vector4f{ source.positions[t][f].x, source.positions[t][f].y, source.positions[t][f].z, 0.0f } );
							else sampler.outputs.emplace_back( pod::Vector4f{ source.orientations[t][f].x, source.orientations[t][f].y, source.orientations[t][f].z, source.orientations[t][f].w } );
						}
						auto& channel = animation.channels.emplace_back();
						channel.path = path == 0 ? "translation" : "rotation";
						channel.node = source.nodes[t];
						channel.sampler = (uint32_t) ( animation.samplers.size() - 1 );
					}
				}
			}
			if ( !rules.empty() ) limen::graph::builderOf( import ).set( "graph.rig.rules", rules );
		}
	}

	import.importer.unwrap = limen::graph::Importer::NONE;
	limen::graph::builderOf( import ).set( "graph.baking.enabled", false ).set( "graph.exporter.unwrap", (uint8_t) limen::graph::Importer::NONE ); // (said, so its export reads back the same)
	if ( filename.starts_with("valve://") && import.exporter.path.empty() && import.exporter.into.empty() ) import.exporter.enabled = false; // archives are written only to `exporter.path` or into a pack

	limen::graph::postprocess( import );
}
// read as a graph by limen::graph::load and the asset system
static limen::init::Registration mdlGraphReader( []{
	limen::graph::registerReader( { "mdl" }, []( limen::graph::ImportContext& import, const limen::stl::string& filename ) { ext::valve::readMdl( import, filename ); } );
	// a ragdoll: its .phy joins solids (a prop's has one)
	limen::graph::registerRagdoll( { "mdl" }, []( const limen::stl::string& filename ) {
		pod::rig::Ragdoll ragdoll;
		return impl::readPhy( filename, impl::sourceToMeters, ragdoll ) && !ragdoll.constraints.empty();
	} );
}, []{
	limen::graph::unregisterReader( { "mdl" } );
	limen::graph::unregisterRagdoll( { "mdl" } );
} );
#endif