#if UF_USE_VALVE
#include <uf/ext/valve/bsp.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/ext/valve/mdl.h>
#include <uf/ext/valve/vtf.h>
#include <uf/ext/valve/vpk.h>
#include <uf/ext/valve/common.h>
#include <uf/engine/animation/animator.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/ext/valve/keyvalues.h>
#include <uf/utils/memory/memcpy.h>
#include <cmath>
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
		uint8_t pad[56];
	};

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
		uf::stl::string name;
		int32_t parent = -1;
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
		bool hasJiggle = false;
		impl::mstudiojigglebone_t jiggle = {};
	};

	// an IK chain (arm, leg): bones from the root and the way the middle bends, in the root bone's Source axes (not turned to ours)
	struct MdlChain {
		uf::stl::string name;
		uf::stl::vector<int32_t> bones;
		pod::Vector3f kneeDir = {};
	};

	// reads the mesh into `graph`, bones too if given; prefix starts the mesh's name
	// a model's meshes: of each of its body parts the one `body` chooses (Source's: (body / the part's base) % its models), its materials those of skin
	// family `skin`; named its file's (`prefix` before it), and `variant` after it when it is not the first body and skin
	bool readMdl( uf::graph::ImportContext& graph, const uf::stl::string& filename, float scale, const uf::stl::string& prefix, uf::stl::vector<impl::MdlBone>* bones, uf::stl::vector<impl::MdlChain>* chains = NULL, int32_t body = 0, int32_t skin = 0, ext::valve::ModelBody* model = NULL ) {
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
	auto& made = uf::graph::ownModel( graph ); // (`model`: the file's body)
	uf::stl::vector<impl::Meshlet> meshlets;

	// Read MDL file
	uf::stl::vector<uint8_t> mdlBuffer;
	if ( !uf::io::readAsBuffer(mdlBuffer, filename) ) {
		UF_MSG_ERROR("Failed to find MDL: {}", filename);
		return false;
	}

	const impl::studiohdr_t* mdlHdr = (const impl::studiohdr_t*)mdlBuffer.data();
	if ( mdlHdr->magic != 0x54534449 ) { // "IDST"
		UF_MSG_ERROR("Invalid MDL magic: {}", filename);
		return false;
	}

	// mass, and the surface of the whole model (over its materials')
	if ( model ) {
		model->read = true;
		model->mass = mdlHdr->mass;
		if ( 0 < mdlHdr->surfacepropindex && (size_t) mdlHdr->surfacepropindex < mdlBuffer.size() ) {
			const char* at = (const char*) mdlBuffer.data() + mdlHdr->surfacepropindex;
			const uf::stl::string surface( at, strnlen( at, mdlBuffer.size() - mdlHdr->surfacepropindex ) );
			if ( !surface.empty() ) model->surface = uf::string::lowercase( surface );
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
			bone.orientation = uf::quaternion::normalize( pod::Quaternion<>{ src.quat.y, -src.quat.z, -src.quat.x, src.quat.w } );
			if ( src.proctype == 5 && src.procindex > 0 ) {
				const size_t at = (size_t) mdlHdr->boneindex + i * sizeof(impl::mstudiobone_t) + src.procindex;
				if ( at + sizeof(impl::mstudiojigglebone_t) <= mdlBuffer.size() ) {
					bone.hasJiggle = true;
					std::memcpy( &bone.jiggle, mdlBuffer.data() + at, sizeof(impl::mstudiojigglebone_t) );
				}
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
	uf::stl::string vvdPath = filename.substr(0, filename.find_last_of('.')) + ".vvd";
	uf::stl::vector<uint8_t> vvdBuffer;
	if ( !uf::io::readAsBuffer(vvdBuffer, vvdPath) ) {
		UF_MSG_ERROR("Failed to find VVD: {}", vvdPath);
		return false;
	}

	const impl::vertexFileHeader_t* vvdHdr = (const impl::vertexFileHeader_t*)vvdBuffer.data();
	if ( vvdHdr->magic != 0x56534449 || vvdHdr->checksum != mdlHdr->checksum ) {
		UF_MSG_ERROR("VVD magic/checksum mismatch for: {}", vvdPath);
		return false;
	}

	// extract material directories (cdtextures)
	uf::stl::vector<uf::stl::string> cdmaterials(mdlHdr->numcdtextures);
	for ( int i = 0; i < mdlHdr->numcdtextures; ++i ) {
		int32_t cdOffset = *(int32_t*)(mdlBuffer.data() + mdlHdr->cdtextureindex + (i * 4));
		uf::stl::string cdPath = (const char*)(mdlBuffer.data() + cdOffset);

		std::replace(cdPath.begin(), cdPath.end(), '\\', '/');
		std::transform(cdPath.begin(), cdPath.end(), cdPath.begin(), ::tolower);
		cdmaterials[i] = cdPath;
	}

	// extract material names from MDL and resolve their full relative paths
	uf::stl::vector<uf::stl::string> materials(mdlHdr->numtextures);
	for ( int i = 0; i < mdlHdr->numtextures; ++i ) {
		int32_t texStructOffset = mdlHdr->textureindex + (i * 64);
		int32_t nameOffset = *(int32_t*)(mdlBuffer.data() + texStructOffset);
		uf::stl::string baseName = (const char*)(mdlBuffer.data() + texStructOffset + nameOffset);
		std::transform(baseName.begin(), baseName.end(), baseName.begin(), ::tolower);

		materials[i] = baseName;

		for ( const auto& cd : cdmaterials ) {
			uf::stl::string attempt = cd + baseName;
			if ( uf::vfs::exists("materials/" + attempt + ".vmt") ) {
				materials[i] = attempt;
				break;
			}
		}
	}

	// the LOD it is read at (`valve.lod`: the model's own lower ones, fewer triangles for a cheaper renderer), and that LOD's vertices from the VVD: through
	// the fixups that reach it (each fixup is of its LOD and every one before), else one list for every LOD
	const int32_t lod = std::clamp( graph.importer.valve.lod, 0, std::max( 0, vvdHdr->numLODs - 1 ) );
	const impl::mstudiovertex_t* vvdVertices = (const impl::mstudiovertex_t*)(vvdBuffer.data() + vvdHdr->vertexDataStart);
	const pod::Vector4f* vvdTangents = nullptr;
	if ( vvdHdr->tangentDataStart != 0 ) vvdTangents = (const pod::Vector4f*)(vvdBuffer.data() + vvdHdr->tangentDataStart);

	uf::stl::vector<impl::mstudiovertex_t> lod0Vertices;
	uf::stl::vector<pod::Vector4f> lod0Tangents;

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
				uf::stl::memcpy(&lod0Vertices[targetIndex], &vvdVertices[fixups[i].sourceVertexID], fixups[i].numVertexes * sizeof(impl::mstudiovertex_t));
				if ( vvdTangents ) uf::stl::memcpy(&lod0Tangents[targetIndex], &vvdTangents[fixups[i].sourceVertexID], fixups[i].numVertexes * sizeof(pod::Vector4f));
				targetIndex += fixups[i].numVertexes;
			}
		}
	}
	/*
	*/

	// read VTX file
	uf::stl::string vtxPath = filename.substr(0, filename.find_last_of('.')) + ".dx90.vtx";
	uf::stl::vector<uint8_t> vtxBuffer;
	if ( !uf::io::readAsBuffer(vtxBuffer, vtxPath)) return false;

	const impl::vtxHeader_t* vtxHdr = (const impl::vtxHeader_t*)vtxBuffer.data();
	if ( vtxHdr->checksum != mdlHdr->checksum ) {
		UF_MSG_ERROR("VTX checksum mismatch for: {}", vtxPath);
		return false;
	}

	// traverse: BodyPart -> Model -> LOD0 -> Mesh -> StripGroup -> Indices
	const impl::vtxBodyPart_t* bodyParts = (const impl::vtxBodyPart_t*)(vtxBuffer.data() + vtxHdr->bodyPartOffset);
	const impl::mstudiobodyparts_t* mdlBodyParts = (const impl::mstudiobodyparts_t*)((uint8_t*)mdlHdr + mdlHdr->bodypartindex);

	// (a lower LOD's meshes are one after another in its vertices, each as many as it has at that LOD)
	int32_t lodVertexStart = 0;
	for ( int bp = 0; bp < vtxHdr->numBodyParts; ++bp ) {
		const impl::vtxModel_t* models = (const impl::vtxModel_t*)((uint8_t*)&bodyParts[bp] + bodyParts[bp].modelOffset);
		const impl::mstudiomodel_t* mdlModels = (const impl::mstudiomodel_t*)((uint8_t*)&mdlBodyParts[bp] + mdlBodyParts[bp].modelindex);

		for ( int m = 0; m < bodyParts[bp].numModels; ++m ) {
			const impl::vtxModelLOD_t* lods = (const impl::vtxModelLOD_t*)((uint8_t*)&models[m] + models[m].lodOffset);
			const impl::vtxModelLOD_t& lod0 = lods[std::min( lod, std::max( 0, models[m].numLODs - 1 ) )];
			// (the body's choice of this part; another's vertices are still stepped over)
			const int32_t chosen = mdlBodyParts[bp].nummodels > 0 && mdlBodyParts[bp].base > 0 ? ( std::max( 0, body ) / mdlBodyParts[bp].base ) % mdlBodyParts[bp].nummodels : 0;

			const impl::vtxMesh_t* meshes = (const impl::vtxMesh_t*)((uint8_t*)&lod0 + lod0.meshOffset);
			const impl::mstudiomesh_t* mdlMeshes = (const impl::mstudiomesh_t*)((uint8_t*)&mdlModels[m] + mdlModels[m].meshindex);

			for ( int meshID = 0; meshID < lod0.numMeshes; ++meshID ) {
				const impl::vtxMesh_t& mesh = meshes[meshID];
				const impl::mstudiomesh_t& mdlMesh = mdlMeshes[meshID];
				const int32_t vertexBase = lod > 0 && vvdHdr->numFixups > 0 ? lodVertexStart : mdlMesh.vertexoffset;
				lodVertexStart += mdlMesh.vertexdata_lod[lod];
				if ( m != chosen ) continue;

				auto& meshlet = meshlets.emplace_back();
				uf::stl::unordered_map<uint16_t, uint32_t> vertRemap;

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
								vert.normal = uf::vector::normalize( impl::convertPos( srcVert.m_vecNormal, 1.0f ) );
								vert.tangent = {0.0f, 0.0f, 0.0f, 1.0f};

								if ( !lod0Tangents.empty() ) {
									auto srcTangent = lod0Tangents[vertexBase + originalVvdID];
									pod::Vector3f tangent = uf::vector::normalize( impl::convertPos( srcTangent, 1.0f ) );
									vert.tangent = { tangent.x, tangent.y, tangent.z, srcTangent.w }; // might need to -w
								}

								vert.uv = srcVert.m_vecTexCoord;
								vert.color = { 255, 255, 255, 255 };
								vert.joints.x = srcVert.m_BoneWeights.numbones > 0 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[0]) : 0;
								vert.joints.y = srcVert.m_BoneWeights.numbones > 1 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[1]) : 0;
								vert.joints.z = srcVert.m_BoneWeights.numbones > 2 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[2]) : 0;
								vert.joints.w = 0;

								vert.weights.x = srcVert.m_BoneWeights.numbones > 0 ? srcVert.m_BoneWeights.weight[0] : 1.0f;
								vert.weights.y = srcVert.m_BoneWeights.numbones > 1 ? srcVert.m_BoneWeights.weight[1] : 0.0f;
								vert.weights.z = srcVert.m_BoneWeights.numbones > 2 ? srcVert.m_BoneWeights.weight[2] : 0.0f;
								vert.weights.w = 0.0f;

								auto& bounds = meshlet.primitive.instance.bounds;
								if ( vertRemap.size() == 1 ) {
									bounds.min = bounds.max = vert.position;
								} else {
									bounds.min = uf::vector::min( bounds.min, vert.position );
									bounds.max = uf::vector::max( bounds.max, vert.position );
								}
							}

							meshlet.indices.emplace_back(tri[j] = vertRemap[originalVvdID]);
						}
					}
				}

				if ( lod0Tangents.empty() ) uf::mesh::tangents( meshlet.vertices, meshlet.indices );

				size_t materialID = 0;
				uf::stl::string matName = "missing_texture";
				// (by the skin family's table of textures: family 0's are the meshes' own)
				int32_t texture = mdlMesh.material;
				if ( skin > 0 && skin < mdlHdr->numskinfamilies && 0 <= texture && texture < mdlHdr->numskinref ) texture = ( (const int16_t*) ( mdlBuffer.data() + mdlHdr->skinindex ) )[skin * mdlHdr->numskinref + texture];
				if ( 0 <= texture && texture < (int32_t) materials.size() ) matName = materials[texture];
				if ( auto it = std::find(made.materials.begin(), made.materials.end(), matName); it != made.materials.end() ) {
					materialID = (int32_t)(std::distance(made.materials.begin(), it));
				} else {
					int32_t textureID = -1;
					materialID = impl::addMaterial( graph, matName, textureID );
					resources.materials[matName].indexAlbedo = textureID;
				}

				meshlet.primitive.instance.materialID = materialID;

				// recompute bounds
				{
					auto& bounds = meshlet.primitive.instance.bounds;
					bounds.center = ( bounds.max + bounds.min ) * 0.5f;
					bounds.extent = uf::vector::abs( bounds.max - bounds.min ) * 0.5f;
				}
			}
		}
	}

	{
		size_t triangles = 0, vertices = 0;
		for ( const auto& meshlet : meshlets ) { triangles += meshlet.indices.size() / 3; vertices += meshlet.vertices.size(); }
		UF_MSG_DEBUG_IN(Asset, "{}: LOD {} of {}, {} triangles, {} vertices", filename, lod, vvdHdr->numLODs, triangles, vertices);
	}
	if ( meshlets.empty() ) {
		UF_MSG_DEBUG_IN(Asset, "Empty mesh={}", filename);
		return false;
	}

	auto meshName = prefix + ext::valve::mdlVariant( filename, body, skin );
	made.meshes.emplace_back(meshName);
	made.primitives.emplace_back(meshName);

	auto& mesh = resources.meshes[meshName];
	auto& primitives = resources.primitives[meshName];

	mesh.compile( meshlets, primitives );

	return true;
	}
}

namespace impl {
	// IVP collision data of a .phy solid, convex pieces of triangles, in metres in the bone's space
	struct PhyHull {
		uf::stl::vector<pod::Vector3f> points;
		uf::stl::vector<uint32_t> indices;
		pod::Vector3f center = {};
	};
	// (`pieces`: each convex piece (ledge) of it too, a hull of its own)
	bool readHull( const uint8_t* data, size_t size, float scale, impl::PhyHull& hull, uf::stl::vector<impl::PhyHull>* pieces = NULL ) {
		auto i32 = [&]( size_t at ) { int32_t v = 0; if ( at + 4 <= size ) std::memcpy( &v, data + at, 4 ); return v; };
		auto f32 = [&]( size_t at ) { float v = 0; if ( at + 4 <= size ) std::memcpy( &v, data + at, 4 ); return v; };
		if ( size < 28 + 48 || std::memcmp( data, "VPHY", 4 ) != 0 ) return false;

		const float toEngine = scale / 0.0254f;
		auto convert = [&]( float x, float y, float z ) { return pod::Vector3f{ -z, -y, x } * toEngine; };

		size_t surface = 28;
		hull.center = convert( f32( surface + 0 ), f32( surface + 4 ), f32( surface + 8 ) );
		int32_t root = i32( surface + 32 );

		// node is 28 bytes (right child offset, ledge offset, bound), left child follows; a node with no right child is a convex piece (a ledge), one
		// with children has a ledge too: the hull round all below it, not a piece
		// ledge is 16 bytes then 16 per triangle (edge point indices at +4)
		uf::stl::unordered_map<uint64_t, uint32_t> remap;
		uf::stl::vector<size_t> pending = { surface + (size_t) root };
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
			uf::stl::unordered_map<uint32_t, uint32_t> own; // (its points in the piece)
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
			if ( piece && ( piece->points.size() < 4 || piece->indices.size() < 12 ) ) pieces->pop_back(); // (not a solid)
		}
		if ( hull.points.size() < 4 || hull.indices.size() < 12 ) return false;

		// each triangle facing away from the middle (of the whole, of each piece)
		auto outward = []( impl::PhyHull& h ) {
			pod::Vector3f middle = {};
			for ( auto& p : h.points ) middle += p;
			middle = middle / (float) h.points.size();
			for ( size_t i = 0; i + 2 < h.indices.size(); i += 3 ) {
				auto& a = h.points[h.indices[i]];
				auto& b = h.points[h.indices[i + 1]];
				auto& c = h.points[h.indices[i + 2]];
				if ( uf::vector::dot( uf::vector::cross( b - a, c - a ), a - middle ) < 0.0f ) std::swap( h.indices[i + 1], h.indices[i + 2] );
			}
		};
		outward( hull );
		if ( pieces ) for ( auto& p : *pieces ) outward( p );
		return true;
	}

	// a .phy as the ragdoll the rigger reads (`graph.ragdoll`): solids by bone with mass and damping, joint limits (degrees, min and max per axis), pairs
	// that collide (the rest don't); a header, each solid's convex mesh, then key-value text blocks
	bool readPhy( const uf::stl::string& filename, float scale, pod::rig::Ragdoll& ragdoll ) {
		uf::stl::string phyPath = filename.substr( 0, filename.find_last_of('.') ) + ".phy";
		uf::stl::vector<uint8_t> buffer;
		if ( !uf::io::exists( phyPath ) ) return false; // (a model with no physics: a prop that is only seen)
		if ( !uf::io::readAsBuffer( buffer, phyPath ) || buffer.size() < 16 ) return false;

		int32_t headerSize = *(const int32_t*)( buffer.data() + 0 );
		int32_t solids = *(const int32_t*)( buffer.data() + 8 );
		size_t offset = headerSize;
		uf::stl::vector<impl::PhyHull> hulls( solids > 0 ? solids : 0 );
		uf::stl::vector<bool> hasHull( hulls.size(), false );
		for ( int32_t i = 0; i < solids; ++i ) {
			if ( offset + 4 > buffer.size() ) return false;
			size_t length = (size_t) *(const int32_t*)( buffer.data() + offset );
			if ( offset + 4 + length > buffer.size() ) return false;
			hasHull[i] = impl::readHull( buffer.data() + offset + 4, length, scale, hulls[i] );
			offset += 4 + length;
		}
		if ( offset >= buffer.size() ) return false;

		uf::stl::string text( (const char*) buffer.data() + offset, buffer.size() - offset );
		typedef uf::stl::unordered_map<uf::stl::string, uf::stl::string> Keys;
		uf::stl::vector<Keys> bodies, constraints;
		uf::stl::vector<std::pair<int32_t, int32_t>> collisions;
		bool hasRules = false;
		int selfCollisions = -1;
		uf::stl::vector<uf::stl::string> names; // the name of solid n
		const auto textOf = []( const Keys& keys, const char* name ) { auto found = keys.find( name ); return found == keys.end() ? uf::stl::string() : found->second; };
		const auto numberOf = []( const Keys& keys, const char* name, double fallback ) {
			auto found = keys.find( name );
			if ( found == keys.end() ) return fallback;
			char* end = nullptr;
			const double read = std::strtod( found->second.c_str(), &end );
			return end != found->second.c_str() ? read : fallback;
		};

		ext::valve::KeyValues phy;
		ext::valve::parseKeyValues( phy, text );
		auto lower = []( uf::stl::string string ) { std::transform( string.begin(), string.end(), string.begin(), ::tolower ); return string; };
		for ( auto& entry : phy.children ) {
			if ( !entry.block ) continue;
			uf::stl::string block = lower( entry.key );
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
					uf::stl::string key = lower( pair.key );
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
				constraint.limits[k++] = (float) numberOf( src, ( uf::stl::string( axis ) + "min" ).c_str(), 0.0 );
				constraint.limits[k++] = (float) numberOf( src, ( uf::stl::string( axis ) + "max" ).c_str(), 0.0 );
			}
		}
		ragdoll.selfCollide = !hasRules ? "all" : ( selfCollisions == 0 ? "none" : "pairs" ); // (the entity can say another, over it)
		ragdoll.collide.clear();
		for ( auto& [a, b] : collisions ) {
			if ( a < 0 || b < 0 || a >= (int32_t) names.size() || b >= (int32_t) names.size() ) continue;
			ragdoll.collide.emplace_back( names[a], names[b] );
		}
		return !bodies.empty();
	}
}

namespace impl {
	// a model of one solid (a prop: a ragdoll's are its bones') collides as its .phy says rather than as it is drawn: its convex pieces' triangles as the
	// graph's collision model of its mesh (uf::graph::colliderOf), about its mass centre (ModelBody::center)
	bool readCollider( uf::graph::ImportContext& graph, const uf::stl::string& filename, const uf::stl::string& meshName, float scale, ext::valve::ModelBody* model = NULL ) {
		const uf::stl::string phyPath = filename.substr( 0, filename.find_last_of('.') ) + ".phy";
		uf::stl::vector<uint8_t> buffer;
		if ( !uf::vfs::exists( uf::io::normalize( phyPath ) ) || !uf::io::readAsBuffer( buffer, phyPath ) || buffer.size() < 16 ) return false; // (as its other files are found: a map's in the game's archives; none: it is only seen)
		const int32_t headerSize = *(const int32_t*)( buffer.data() + 0 );
		const int32_t solids = *(const int32_t*)( buffer.data() + 8 );
		if ( solids != 1 || headerSize < 0 || (size_t) headerSize + 4 > buffer.size() ) return false;
		const size_t length = (size_t) *(const int32_t*)( buffer.data() + headerSize );
		if ( (size_t) headerSize + 4 + length > buffer.size() ) return false;
		impl::PhyHull hull;
		uf::stl::vector<impl::PhyHull> pieces;
		if ( !impl::readHull( buffer.data() + headerSize + 4, length, scale, hull, &pieces ) ) return false;

		// a draw a convex piece: what a hull body is, each of its mesh's draws a hull of its own (one body, solid as its pieces); its triangles a mesh's
		if ( pieces.empty() ) pieces.emplace_back( hull );
		uf::Mesh mesh;
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<pod::Vertex_3F, uint32_t>();
		uf::stl::vector<pod::Vertex_3F> vertices;
		uf::stl::vector<uint32_t> indices;
		for ( const auto& piece : pieces ) {
			pod::DrawCommand draw;
			draw.indexID = (uint32_t) indices.size();
			draw.vertexID = (uint32_t) vertices.size();
			draw.indices = (uint32_t) piece.indices.size();
			draw.vertices = (uint32_t) piece.points.size();
			draw.instances = 1;
			for ( const auto& p : piece.points ) vertices.emplace_back( pod::Vertex_3F{ p - hull.center } );
			indices.insert( indices.end(), piece.indices.begin(), piece.indices.end() ); // (each draw's from its first vertex)
			mesh.insertIndirect( draw );
		}
		mesh.insertVertices<pod::Vertex_3F>( vertices );
		mesh.insertIndices<uint32_t>( indices );
		mesh.updateDescriptor();

		const auto name = uf::graph::colliderNameOf( meshName );
		uf::graph::ofHolder<uf::graph::Resources>( graph ).meshes[name] = std::move( mesh );
		auto& colliders = uf::graph::ownModel( graph ).colliders;
		if ( std::find( colliders.begin(), colliders.end(), name ) == colliders.end() ) colliders.emplace_back( name );
		if ( model ) {
			model->centered = true;
			model->center = hull.center;
		}
		return true;
	}
}

namespace impl {
	// IK chains and jiggle bones for the stage after the animation (`graph.ik`, `graph.springs`, see rig.cpp), engine axes and metres; a chain's pole
	// the model's (`kneeDir`, the bone's own axes), its middle joints limited as its ragdoll's are
	void describeRig( uf::graph::ImportContext& graph, const uf::stl::vector<impl::MdlBone>& bones, const uf::stl::vector<impl::MdlChain>& chains, float scale, const pod::rig::Ragdoll& ragdoll ) {
		// a bone's axes get the positions' swizzle, (x, y, z) -> (-y, z, x)
		auto toEngine = []( const pod::Vector3f& v ) { return pod::Vector3f{ -v.y, v.z, v.x }; };

		uf::stl::unordered_map<uf::stl::string, pod::Vector<float, 6>> limits;
		for ( const auto& constraint : ragdoll.constraints ) {
			auto& l = limits[constraint.child];
			for ( auto k = 0; k < 6; ++k ) l[k] = constraint.limits[k];
		}

		uf::stl::vector<pod::Vector3f> placed( bones.size(), pod::Vector3f{ 0, 0, 0 } );
		uf::stl::vector<pod::Quaternion<>> turned( bones.size(), pod::Quaternion<>{ 0, 0, 0, 1 } );
		for ( size_t i = 0; i < bones.size(); ++i ) {
			const int32_t parent = bones[i].parent;
			if ( 0 <= parent && (size_t) parent < i ) {
				placed[i] = placed[parent] + uf::quaternion::rotate( turned[parent], bones[i].position );
				turned[i] = uf::quaternion::multiply( turned[parent], bones[i].orientation );
			} else {
				placed[i] = bones[i].position;
				turned[i] = bones[i].orientation;
			}
		}

		const float radians = (float) M_PI / 180.0f;
		uf::stl::vector<pod::rig::Chain> ik;
		for ( auto& chain : chains ) {
			bool ok = chain.bones.size() >= 2;
			for ( auto bone : chain.bones ) ok = ok && 0 <= bone && bone < (int32_t) bones.size();
			if ( !ok ) continue;
			auto& entry = ik.emplace_back();
			entry.name = chain.name;
			entry.sole = placed[chain.bones.back()].y;
			for ( auto bone : chain.bones ) entry.joints.emplace_back( bones[bone].name );
			if ( uf::vector::dot( chain.kneeDir, chain.kneeDir ) > 0.0f ) entry.pole = toEngine( chain.kneeDir );
			// only middle hinges (knee, elbow): hips and shoulders are rolled a quarter turn in animations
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

		uf::stl::vector<pod::rig::Spring> springs;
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
		auto& builder = uf::graph::builderOf( graph );
		if ( !ik.empty() ) builder.set( "graph.ik", ik );
		if ( !springs.empty() ) builder.set( "graph.springs", springs );
	}
}

namespace impl {
	// a model's animations: sequences from the model or its includes, as per-bone local frames in engine axes
	struct MdlAnimation {
		uf::stl::string name;
		float fps = 30.0f;
		bool loop = false;
		int32_t frames = 0;
		uf::stl::vector<int32_t> nodes; // the bone of the model each track moves
		uf::stl::vector<uf::stl::vector<pod::Vector3f>> positions; // [track][frame]
		uf::stl::vector<uf::stl::vector<pod::Quaternion<>>> orientations;
		// where the animation puts a chain on something (a foot on the ground type 3, in the world 2): cycles (0 to 1, past 1 is the next) where influence starts, is full, ends
		struct IkRule { uf::stl::string chain; int32_t type = 0; float start = 0, peak = 0, tail = 0, end = 0; };
		uf::stl::vector<IkRule> rules;
	};

	struct AnimBone {
		uf::stl::string name;
		pod::Vector3f pos, rot, posscale, rotscale;
		pod::Vector4f quat;
	};

	struct AnimFile {
		uf::stl::vector<uint8_t> mdl, ani;
		uf::stl::vector<AnimBone> bones;
		uf::stl::vector<int32_t> mainBone;
		int32_t animdescs = 0, animdescIndex = 0, sequences = 0, sequenceIndex = 0, blocks = 0, blockIndex = 0;
	};

	template<typename T> bool animRead( const uf::stl::vector<uint8_t>& data, int64_t offset, T& out ) {
		if ( offset < 0 || offset + (int64_t) sizeof(T) > (int64_t) data.size() ) return false;
		uf::stl::memcpy( &out, data.data() + offset, sizeof(T) );
		return true;
	}
	template<typename T> T animAt( const uf::stl::vector<uint8_t>& data, int64_t offset ) { T v{}; animRead( data, offset, v ); return v; }
	uf::stl::string animString( const uf::stl::vector<uint8_t>& data, int64_t offset ) {
		if ( offset < 0 || offset >= (int64_t) data.size() ) return "";
		size_t end = offset;
		while ( end < data.size() && data[end] ) ++end;
		return uf::stl::string( (const char*) data.data() + offset, end - offset );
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
	float animTrack( const uf::stl::vector<uint8_t>& data, int64_t offset, int frame, float scale ) {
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

	bool openAnimFile( AnimFile& file, const uf::stl::string& path, const uf::stl::vector<impl::MdlBone>& model ) {
		if ( !uf::io::readAsBuffer( file.mdl, path ) || file.mdl.size() < 400 ) return false;
		if ( animAt<int32_t>( file.mdl, 0 ) != 0x54534449 || animAt<int32_t>( file.mdl, 4 ) < 44 || animAt<int32_t>( file.mdl, 4 ) > 48 ) return false;
		const int32_t bones = animAt<int32_t>( file.mdl, 156 ), boneIndex = animAt<int32_t>( file.mdl, 160 );
		file.animdescs = animAt<int32_t>( file.mdl, 180 ); file.animdescIndex = animAt<int32_t>( file.mdl, 184 );
		file.sequences = animAt<int32_t>( file.mdl, 188 ); file.sequenceIndex = animAt<int32_t>( file.mdl, 192 );
		file.blocks = animAt<int32_t>( file.mdl, 352 ); file.blockIndex = animAt<int32_t>( file.mdl, 356 );
		if ( file.sequences <= 0 || file.animdescs <= 0 || bones <= 0 || bones > 256 ) return false;

		const int32_t aniName = animAt<int32_t>( file.mdl, 348 );
		if ( file.blocks > 0 && aniName > 0 ) {
			uf::stl::string ani = animString( file.mdl, aniName );
			for ( auto& c : ani ) if ( c == '\\' ) c = '/';
			ani = uf::string::lowercase( ani );
			const size_t scheme = path.find( "://" );
			if ( !uf::io::readAsBuffer( file.ani, ( scheme == uf::stl::string::npos ? uf::stl::string() : path.substr( 0, scheme + 3 ) ) + ani ) ) UF_MSG_DEBUG_IN( Asset, "No animation blocks (.ani) for: {}", path );
		}
		file.bones.resize( bones );
		file.mainBone.assign( bones, -1 );
		for ( int32_t i = 0; i < bones; ++i ) {
			const int64_t at = boneIndex + (int64_t) i * sizeof(impl::mstudiobone_t);
			impl::mstudiobone_t src = animAt<impl::mstudiobone_t>( file.mdl, at );
			auto& bone = file.bones[i];
			bone.name = animString( file.mdl, at + src.sznameindex );
			bone.pos = src.pos; bone.rot = src.rot; bone.posscale = src.posscale; bone.rotscale = src.rotscale; bone.quat = src.quat;
			for ( size_t m = 0; m < model.size(); ++m ) if ( uf::string::lowercase( model[m].name ) == uf::string::lowercase( bone.name ) ) { file.mainBone[i] = (int32_t) m; break; }
		}
		return true;
	}

	// pose of the file's bones at an animation frame in Source's axes and units, false if not decodable
	bool animPose( const AnimFile& file, int32_t animdesc, int frame, uf::stl::vector<pod::Vector3f>& positions, uf::stl::vector<pod::Quaternion<>>& orientations ) {
		const int64_t desc = file.animdescIndex + (int64_t) animdesc * 100;
		const int32_t frames = animAt<int32_t>( file.mdl, desc + 16 ), sectionIndex = animAt<int32_t>( file.mdl, desc + 80 ), sectionFrames = animAt<int32_t>( file.mdl, desc + 84 );
		int32_t block = animAt<int32_t>( file.mdl, desc + 52 ), index = animAt<int32_t>( file.mdl, desc + 56 );
		if ( sectionIndex != 0 && sectionFrames != 0 ) {
			int32_t section;
			if ( frames > sectionFrames && frame == frames - 1 ) { frame = 0; section = frames / sectionFrames + 1; }
			else { section = frame / sectionFrames; frame -= section * sectionFrames; }
			block = animAt<int32_t>( file.mdl, desc + sectionIndex + (int64_t) section * 8 );
			index = animAt<int32_t>( file.mdl, desc + sectionIndex + (int64_t) section * 8 + 4 );
		}
		for ( size_t i = 0; i < file.bones.size(); ++i ) {
			positions[i] = file.bones[i].pos;
			orientations[i] = { file.bones[i].quat.x, file.bones[i].quat.y, file.bones[i].quat.z, file.bones[i].quat.w };
		}
		if ( block < 0 ) return true;
		const uf::stl::vector<uint8_t>* data = &file.mdl;
		int64_t at = desc + index;
		if ( block != 0 ) {
			if ( file.ani.empty() || block >= file.blocks ) return false;
			data = &file.ani;
			at = (int64_t) animAt<int32_t>( file.mdl, file.blockIndex + (int64_t) block * 8 ) + index;
		}
		for ( int guard = 0; guard < 1024; ++guard ) {
			const uint8_t boneID = animAt<uint8_t>( *data, at ), flags = animAt<uint8_t>( *data, at + 1 );
			const int16_t next = animAt<int16_t>( *data, at + 2 );
			if ( boneID >= file.bones.size() ) return false;
			const auto& bone = file.bones[boneID];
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
				pod::Vector3f angles = bone.rot;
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
				pod::Vector3f position = bone.pos;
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

	// sequences of a model and its includes, `all` or by name, appended to `out`; first by name is kept
	void readAnimations( const uf::stl::string& filename, const uf::stl::vector<impl::MdlBone>& model, float scale, bool all, const uf::stl::vector<uf::stl::string>& wanted, uf::stl::vector<impl::MdlAnimation>& out ) {
		uf::stl::vector<uint8_t> main;
		if ( !uf::io::readAsBuffer( main, filename ) ) return;
		const size_t scheme = filename.find( "://" );
		const uf::stl::string root = scheme == uf::stl::string::npos ? uf::stl::string() : filename.substr( 0, scheme + 3 );

		uf::stl::vector<uf::stl::string> files = { filename };
		const int32_t includes = animAt<int32_t>( main, 336 ), includeIndex = animAt<int32_t>( main, 340 );
		for ( int32_t i = 0; i < includes && i < 64; ++i ) {
			uf::stl::string path = animString( main, includeIndex + (int64_t) i * 8 + animAt<int32_t>( main, includeIndex + (int64_t) i * 8 + 4 ) );
			for ( auto& c : path ) if ( c == '\\' ) c = '/';
			if ( !path.empty() ) files.emplace_back( root + uf::string::lowercase( path ) );
		}

		std::unordered_set<uf::stl::string> wantedLower, found;
		for ( auto& w : wanted ) wantedLower.insert( uf::string::lowercase( w ) );
		for ( auto& path : files ) {
			AnimFile file;
			if ( !openAnimFile( file, path, model ) ) { UF_MSG_DEBUG_IN( Asset, "No sequences read from: {}", path ); continue; }
			size_t before = out.size();
			uf::stl::vector<pod::Vector3f> positions( file.bones.size() );
			uf::stl::vector<pod::Quaternion<>> orientations( file.bones.size() );
			for ( int32_t s = 0; s < file.sequences; ++s ) {
				const int64_t seq = file.sequenceIndex + (int64_t) s * 212;
				const uf::stl::string label = animString( file.mdl, seq + animAt<int32_t>( file.mdl, seq + 4 ) );
				const uf::stl::string lower = uf::string::lowercase( label );
				if ( label.empty() || found.count( lower ) || ( !all && !wantedLower.count( lower ) ) ) continue;
				const int32_t flags = animAt<int32_t>( file.mdl, seq + 12 );
				if ( flags & 0x0004 ) continue;
				const int32_t blendIndex = animAt<int32_t>( file.mdl, seq + 60 );
				// a sequence blended over one or two pose parameters is a grid of animations: play where they are 0 (forwards, the middle), not the grid's first corner (backwards)
				const int32_t groups[2] = { std::max( 1, animAt<int32_t>( file.mdl, seq + 68 ) ), std::max( 1, animAt<int32_t>( file.mdl, seq + 72 ) ) };
				int32_t pick[2] = { 0, 0 };
				for ( int k = 0; k < 2; ++k ) {
					const float start = animAt<float>( file.mdl, seq + 84 + 4 * k ), end = animAt<float>( file.mdl, seq + 92 + 4 * k );
					if ( groups[k] > 1 && end > start ) pick[k] = (int32_t) std::lround( std::clamp( ( 0.0f - start ) / ( end - start ), 0.0f, 1.0f ) * float( groups[k] - 1 ) );
				}
				const int32_t blend = pick[0] + pick[1] * groups[0];
				const int32_t animdesc = animAt<int16_t>( file.mdl, seq + blendIndex + 2 * blend );
				if ( animdesc < 0 || animdesc >= file.animdescs ) continue;
				const int64_t desc = file.animdescIndex + (int64_t) animdesc * 100;
				const int32_t frames = animAt<int32_t>( file.mdl, desc + 16 ), descFlags = animAt<int32_t>( file.mdl, desc + 12 );
				if ( frames <= 0 || frames > 4096 || ( descFlags & ( 0x0004 | 0x0040 ) ) ) continue;

				impl::MdlAnimation animation;
				animation.name = label;
				animation.fps = animAt<float>( file.mdl, desc + 8 );
				if ( !( animation.fps > 0.0f ) ) animation.fps = 30.0f;
				animation.loop = ( descFlags & 0x0001 ) != 0;
				animation.frames = frames;
				// IK rules, in the model or the animation block (mstudioikrule_t, 152 bytes)
				{
					const int32_t count = animAt<int32_t>( file.mdl, desc + 60 ), inModel = animAt<int32_t>( file.mdl, desc + 64 ), inBlock = animAt<int32_t>( file.mdl, desc + 68 ), block = animAt<int32_t>( file.mdl, desc + 52 );
					const int32_t chains = animAt<int32_t>( file.mdl, 284 ), chainIndex = animAt<int32_t>( file.mdl, 288 );
					const uf::stl::vector<uint8_t>* data = NULL;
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
				}
				uf::stl::vector<int32_t> track( file.bones.size(), -1 );
				for ( size_t b = 0; b < file.bones.size(); ++b ) {
					if ( file.mainBone[b] < 0 ) continue;
					track[b] = (int32_t) animation.nodes.size();
					animation.nodes.emplace_back( file.mainBone[b] );
				}
				animation.positions.assign( animation.nodes.size(), uf::stl::vector<pod::Vector3f>( frames ) );
				animation.orientations.assign( animation.nodes.size(), uf::stl::vector<pod::Quaternion<>>( frames ) );
				bool good = true;
				for ( int32_t f = 0; f < frames && good; ++f ) {
					good = animPose( file, animdesc, f, positions, orientations );
					for ( size_t b = 0; b < file.bones.size() && good; ++b ) {
						if ( track[b] < 0 ) continue;
						animation.positions[track[b]][f] = impl::convertPos( positions[b], scale );
						animation.orientations[track[b]][f] = uf::quaternion::normalize( pod::Quaternion<>{ orientations[b].y, -orientations[b].z, -orientations[b].x, orientations[b].w } );
					}
				}
				if ( !good ) { UF_MSG_DEBUG_IN( Asset, "Could not decode the animation: {}", label ); continue; }
				found.insert( lower );
				out.emplace_back( std::move( animation ) );
			}
			UF_MSG_DEBUG_IN( Asset, "{} animations read from {} ({} sequences)", out.size() - before, path, file.sequences );
		}
	}
}

uf::stl::string ext::valve::mdlVariant( const uf::stl::string& filename, int32_t body, int32_t skin ) {
	return body == 0 && skin == 0 ? filename : FMT_FORMAT( "{}#body{}skin{}", filename, body, skin );
}
bool ext::valve::loadMdl( uf::graph::ImportContext& graph, const uf::stl::string& filename, int32_t body, int32_t skin, ModelBody* model ) {
	if ( !impl::readMdl( graph, filename, impl::sourceToMeters, "", NULL, NULL, body, skin, model ) ) return false;
	impl::readCollider( graph, filename, ext::valve::mdlVariant( filename, body, skin ), impl::sourceToMeters, model );
	return true;
}

void ext::valve::readMdl( uf::graph::ImportContext& graph, const uf::stl::string& filename ) {
	uf::graph::preprocess( graph, filename );
	auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
	auto& made = uf::graph::ownModel( graph ); // (`model`: the file's body)

	uf::stl::string key = graph.model->key;
	if ( key != "" ) key += ":";
	const auto& asked = graph.importer.valve;
	float scale = !uf::property::isUnset( asked.scale ) ? asked.scale : impl::sourceToMeters;

	uf::stl::vector<impl::MdlBone> bones;
	uf::stl::vector<impl::MdlChain> chains;
	int32_t meshID = (int32_t) made.meshes.size();
	ext::valve::ModelBody model;
	if ( !impl::readMdl( graph, filename, scale, key, &bones, &chains, asked.body, asked.skin, &model ) ) return;
	impl::readCollider( graph, filename, key + filename, scale, &model );
	if ( model.mass > 0.0f ) uf::graph::builderOf( graph ).set( "physics.mass", model.mass ); // (read where `physics.model mass` asks)

	// the nodes: bones each at its own index (the vertices' joints refer to it), then the model
	const int32_t modelID = (int32_t) bones.size();
	made.nodes.resize( bones.size() + 1 );
	for ( int32_t i = 0; i < (int32_t) bones.size(); ++i ) {
		auto& node = made.nodes[i];
		node.parent = bones[i].parent;
		uf::graph::builderOf( graph, i ).name( bones[i].name ).position( bones[i].position ).orientation( bones[i].orientation );
		if ( node.parent < 0 ) made.root.children.emplace_back( i );
		else made.nodes[node.parent].children.emplace_back( i );
	}
	{
		auto& node = made.nodes[modelID];
		uf::graph::builderOf( graph, modelID ).name( uf::io::basename( filename ) );
		node.parent = -1;
		node.mesh = meshID;
		node.skin = 0;
		made.root.children.emplace_back( modelID );
	}

	// every bone is a joint in bone order, the inverse bind is the inverse of the bone's place
	{
		auto& name = made.skins.emplace_back( key + filename + ":skin" );
		auto& skin = resources.skins[name];
		skin.name = filename;
		skin.joints.resize( bones.size() );
		skin.inverseBindMatrices.resize( bones.size() );

		for ( size_t i = 0; i < bones.size(); ++i ) {
			skin.joints[i] = (int32_t) i;
			skin.inverseBindMatrices[i] = uf::matrix::inverse( uf::graph::placeOf( graph, (int32_t) i ) );
		}
	}

	impl::loadMaterialImages( graph, resources );
	if ( !model.surface.empty() ) for ( const auto& material : made.materials ) uf::graph::ofHolder<uf::sound::Surfaces>( graph ).byMaterial[material] = model.surface;
	impl::describeSurfaces( graph );
	pod::rig::Ragdoll ragdoll;
	if ( impl::readPhy( filename, scale, ragdoll ) ) {
		auto& builder = uf::graph::builderOf( graph );
		builder.set( "graph.ragdoll.bodies", ragdoll.bodies );
		builder.set( "graph.ragdoll.constraints", ragdoll.constraints );
		builder.set( "graph.ragdoll.selfCollide", ragdoll.selfCollide );
		builder.set( "graph.ragdoll.collide", ragdoll.collide );
	} else UF_MSG_DEBUG_IN( Asset, "No physics for the model: {}", filename );
	impl::describeRig( graph, bones, chains, scale, ragdoll );

	// `valve.animations`: true for all sequences or a list (cheaper), and the ragdoll's starting one
	{
		const bool all = asked.animations;
		uf::stl::vector<uf::stl::string> wanted = asked.sequences;
		uf::Animator::Rigging rigging; // (what its entity says of its ragdoll: the clip it starts in is read too)
		uf::description::load( uf::graph::layersOf( graph ), uf::Animator::Rigging::properties(), &rigging );
		if ( !rigging.ragdoll.animation.empty() ) wanted.emplace_back( rigging.ragdoll.animation );
		if ( all || !wanted.empty() ) {
			uf::stl::vector<impl::MdlAnimation> animations;
			impl::readAnimations( filename, bones, scale, all, wanted, animations );
			uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::rig::Rule>> rules;
			for ( auto& source : animations ) {
				auto& name = made.animations.emplace_back( key + source.name );
				auto& animation = resources.animations[name];
				animation.name = source.name;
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
			if ( !rules.empty() ) uf::graph::builderOf( graph ).set( "graph.rig.rules", rules );
		}
	}

	graph.importer.unwrap = uf::graph::Importer::NONE;
	uf::graph::builderOf( graph ).set( "graph.baking.enabled", false );
	if ( filename.starts_with("valve://") && graph.exporter.path.empty() && graph.exporter.into.empty() ) graph.exporter.enabled = false; // (archives aren't written: only to `exporter.path` or into a pack)

	uf::graph::postprocess( graph );
}
// read as a graph by uf::graph::load and the asset system
static uf::StaticInitialization mdlGraphReader( []{ uf::graph::registerReader( { "mdl" }, []( uf::graph::ImportContext& graph, const uf::stl::string& filename ) { ext::valve::readMdl( graph, filename ); } ); } );
#endif