#if LIMEN_USE_LGS
#include "mis_internal.h"
#include <limen/utils/math/quant.h>
#include <limen/utils/mesh/algorithms.h>

namespace impl {
	bool parseRoom(limen::stl::reader& reader, DarkRoom& outRoom) {
		const auto* pObjId = reader.read<int32_t>();
		const auto* pRoomId = reader.read<int16_t>();
		// reader.skip(2);
		const auto* pCenter = reader.read<pod::Vector3f>();
		if ( !pObjId || !pRoomId || !pCenter ) return false;

		outRoom.objId = *pObjId;
		outRoom.roomId = *pRoomId;
		outRoom.center = *pCenter;

		for ( int i = 0; i < 6; ++i ) {
			const auto* pPlane = reader.read<impl::WRPlane>();
			if (!pPlane) return false;
			outRoom.planes[i] = *pPlane;
		}

		const auto* numPortals = reader.read<int32_t>();
		if (!numPortals) return false;

		outRoom.portals.resize(*numPortals);
		for ( int i = 0; i < *numPortals; ++i ) {
			auto& portal = outRoom.portals[i];

			portal.portalId = *reader.read<int32_t>();
			portal.index = *reader.read<int32_t>();
			portal.portalPlane = *reader.read<impl::WRPlane>();

			int32_t numEdges = *reader.read<int32_t>();
			reader.read(numEdges, portal.edgePlanes);

			portal.farRoomId = *reader.read<int32_t>();
			portal.nearRoomId = *reader.read<int32_t>();
			portal.center = *reader.read<pod::Vector3f>();
			portal.farPortalId = *reader.read<int32_t>();
		}

		outRoom.portalDists.resize(*numPortals);
		for ( int i = 0; i < *numPortals; ++i ) {
			reader.read(*numPortals, outRoom.portalDists[i]);
		}

		const auto* numWatches = reader.read<int32_t>();
		if ( !numWatches ) return false;

		outRoom.watchList.resize(*numWatches);
		for ( int i = 0; i < *numWatches; ++i ) {
			int32_t watchSize = *reader.read<int32_t>();
			reader.read(watchSize, outRoom.watchList[i]);
		}

		return true;
	}

	// each room's reverb (EAX environment), by room id
	void parseRoomEAX( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());

		const auto* versionMajor = reader.read<int32_t>();
		const auto* versionMinor = reader.read<int32_t>();

		const auto* size = reader.read<int32_t>();
		if ( !size || *size <= 0 || *size > 10000 ) {
			LIMEN_MSG_ERROR("Invalid EAX size");
			return;
		}

		reader.read( *size, ctx.roomEAX );
	}

	void parseRooms( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());

		const auto* roomsOK = reader.read<int32_t>();
		if ( !roomsOK || *roomsOK == 0 ) return;

		const auto* numRooms = reader.read<int32_t>();
		if ( !numRooms ) return;

		for ( int32_t i = 0; i < *numRooms; ++i ) {
			impl::DarkRoom room;
			if ( impl::parseRoom( reader, room ) ) {
				ctx.rooms.emplace_back( room );
			} else {
				if ( i == *numRooms - 1 ) {
					//LIMEN_MSG_DEBUG("Room {} truncated at EOF", i);
				} else {
					LIMEN_MSG_WARNING("Failed to parse room {} of {}", i, *numRooms);
				}
				break;
			}
		}
	}

	// portal radius in game units, 0 without edges: its plane cut by the edge planes
	float portalRadius( const impl::DarkRoomPortal& portal ) {
		if ( portal.edgePlanes.empty() ) return 0.0f;
		const pod::Vector3f center = portal.center;
		const pod::Vector3f n = limen::vector::normalize( portal.portalPlane.normal );
		const pod::Vector3f u = limen::vector::normalize( limen::vector::cross( n, std::abs( n.x ) < 0.9f ? pod::Vector3f{ 1, 0, 0 } : pod::Vector3f{ 0, 1, 0 } ) );
		const pod::Vector3f v = limen::vector::cross( n, u );
		constexpr float big = 4096.0f;
		limen::stl::vector<pod::Vector3f> polygon = { center + u * big + v * big, center - u * big + v * big, center - u * big - v * big, center + u * big - v * big };
		for ( const auto& edge : portal.edgePlanes ) {
			const float side = limen::vector::dot( edge.normal, center ) + edge.d;
			if ( std::abs( side ) < 1.0e-4f ) continue;
			const float sign = side < 0.0f ? 1.0f : -1.0f;
			limen::stl::vector<pod::Vector3f> clipped;
			for ( size_t i = 0; i < polygon.size(); ++i ) {
				const pod::Vector3f a = polygon[i], b = polygon[( i + 1 ) % polygon.size()];
				const float da = sign * ( limen::vector::dot( edge.normal, a ) + edge.d ), db = sign * ( limen::vector::dot( edge.normal, b ) + edge.d );
				if ( da <= 0.0f ) clipped.push_back( a );
				if ( ( da < 0.0f && db > 0.0f ) || ( da > 0.0f && db < 0.0f ) ) clipped.push_back( a + ( b - a ) * ( da / ( da - db ) ) );
			}
			polygon = std::move( clipped );
			if ( polygon.size() < 3 ) return 0.0f;
		}
		float radius = 0.0f;
		for ( const auto& corner : polygon ) radius = std::max( radius, limen::vector::norm( corner - center ) );
		return radius < big ? radius : 0.0f; // a portal that the edges did not close
	}

	void processRooms( limen::graph::ImportContext& import, impl::DarkContext& ctx ) {
		auto& model = limen::graph::ownModel( import );
		for ( const auto& room : ctx.rooms ) {
			auto nodeID = model.nodes.size();
			model.root.children.emplace_back(nodeID);
			auto& node = model.nodes.emplace_back();
			ctx.roomNodes[room.roomId] = nodeID;

			limen::graph::builderOf( import, node ).name( FMT_FORMAT("room_{}", room.roomId) ).position( impl::convertPos_NewDark( room.center ) );

			pod::Vector3f localExtents = room.getSize();

			auto& object = ctx.nodeObjects[nodeID];
			object.id = room.objId;
			object.room = true;
			// (its room object's scripts: an EmailRoom gives its e-mail as one comes in)
			object.scripts = ctx.scriptsOf( room.objId );
			impl::bindLog( ctx, room.objId, object );
			if ( room.roomId >= 0 && room.roomId < (int32_t) ctx.roomEAX.size() ) object.eax = ctx.roomEAX[room.roomId];

			// room as a region: its box and where a viewer goes from it into portal rooms
			{
				const pod::Vector3f centre = impl::convertPos_NewDark( room.center );
				const pod::Vector3f half = limen::vector::abs( impl::convertPos_NewDark( localExtents ) );
				auto& region = import.regions.emplace_back();
				region.id = room.roomId;
				region.node = (int32_t) nodeID;
				region.bounded = true;
				region.min = centre - half;
				region.max = centre + half;
				for ( const auto& portal : room.portals ) {
					auto& to = region.portals.emplace_back();
					to.to = portal.farRoomId;
					to.at =impl::convertPos_NewDark( portal.center );
					if ( const float radius = impl::portalRadius( portal ); radius > 0.0f ) to.radius = radius * impl::darkToMeters;
				}
			}

			auto& builder = limen::graph::builderOf( import, node );
			builder.set( "physics.type", "obb" );
			builder.set( "physics.category", "trigger" );
			builder.set( "physics.inertia", false );
			builder.set( "physics.mass", 0.0f );
			// extents seem wrong......
			builder.set( "physics.extent", limen::vector::abs( impl::convertPos_NewDark( localExtents ) ) );
		}
	}

	void parseWorld( limen::graph::ImportContext& import, impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader(ctx.buffer, item.start(), item.len());

		const auto* header = reader.read<impl::WRHeader>();
		if ( !header ) return;

		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& lightLayers = limen::graph::ofHolder<pod::LightLayers>( import ); // not `layers`: that is a face's below
	#if !LIMEN_ENV_DREAMCAST
		limen::graph::builderOf( import ).set( "graph.ambient.follow", true );
	#endif
		auto& model = limen::graph::ownModel( import );
		limen::stl::string meshName = "worldspawn";
		model.meshes.emplace_back(meshName);

		auto& mesh = resources.meshes[meshName];
		auto& primitives = resources.primitives[meshName];

		struct ParsedCell {
			uint32_t cellIdx;
			impl::WRCellHeader header;
			limen::stl::vector<pod::Vector3f> vertices;
			limen::stl::vector<impl::WRPolygon> polys;
			limen::stl::vector<impl::WRPolygonTexturing> texInfo;
			limen::stl::vector<limen::stl::vector<uint8_t>> polyIndices;
			limen::stl::vector<impl::WRPlane> planes;
			limen::stl::vector<impl::WRLightInfo> lmInfos;
			limen::stl::vector<int16_t> animLightList;
			limen::stl::vector<uint16_t> lightIndices;
		};

		struct Lightmap {
			pod::Image image;
			pod::Atlas::hash_t hash;
		};

		limen::stl::vector<ParsedCell> cells( header->numCells );
		limen::stl::unordered_map<uint32_t, limen::stl::vector<Lightmap>> faceLightmaps;
		limen::stl::unordered_map<uint32_t, limen::stl::vector<pod::LightmapTile::Layer>> faceLayers;

		for ( uint32_t c = 0; c < cells.size(); ++c ) {
			auto& cell = cells[c];
			cell.cellIdx = c;

			const auto* cellHeader = reader.read<impl::WRCellHeader>();
			if ( !cellHeader ) break;
			cell.header = *cellHeader;

			reader.read( cell.header.numVertices, cell.vertices );
			reader.read( cell.header.numPolygons, cell.polys );
			reader.read( cell.header.numTextured, cell.texInfo );

			const auto* numIndices = reader.read<uint32_t>();
			if ( !numIndices ) break;
			if ( reader.remaining() < *numIndices ) break;

			cell.polyIndices.resize( cell.header.numPolygons );
			for ( uint8_t i = 0; i < cell.header.numPolygons; ++i ) {
				reader.read( cell.polys[i].count, cell.polyIndices[i] );
			}

			reader.read( cell.header.numPlanes, cell.planes );
			reader.read( cell.header.numAnimLights, cell.animLightList );
			reader.read( cell.header.numTextured, cell.lmInfos );

			uint32_t lightPixelSize = 2;
			for ( uint8_t i = 0; i < cell.header.numTextured; ++i ) {
				int lmCount = 1;
				uint32_t flags = cell.lmInfos[i].animflags;
				while ( flags ) {
					if ( flags & 1 ) lmCount++;
					flags >>= 1;
				}

				uint32_t w = cell.lmInfos[i].lx;
				uint32_t h = cell.lmInfos[i].ly;
				uint32_t lmSizeBytes = w * h * lightPixelSize;
				uint32_t totalLmBytes = lmSizeBytes * lmCount;

				if ( lmSizeBytes > 0 && reader.remaining() >= totalLmBytes ) {
					limen::stl::vector<uint16_t> samples;
					reader.read( w * h * lmCount, samples );

					uint32_t faceID = (c << 16) | i;

					for ( int layer = 0; layer < lmCount; ++layer ) {
						pod::Image image;
						image.size = { w, h };
						image.channels = 4;
						image.bpp = 32;
						image.pixels.resize( w * h * 4 );

						for ( auto y = 0; y < h; ++y ) {
							for ( auto x = 0; x < w; ++x ) {
								// 0BBBBBGGGGGRRRRR: red in the low bits (portal.c's pl_red_mask 0x001f, pl_blue_mask 0x7c00)
								uint16_t sample = samples[(layer * w * h) + (y * w + x)];
								auto color = pod::Vector3f{
									(float)((sample      ) & 0x1F),
									(float)((sample >>  5) & 0x1F),
									(float)((sample >> 10) & 0x1F),
								} / 31.0f;

								color = limen::vector::pow( color, 2.2f );
								limen::quant::encodeRGBE( color, &image.pixels[(y * w + x) * 4] );
							}
						}

						pod::Atlas::hash_t hash;
						int lightID = -1;
						if ( layer == 0 ) {
							hash = FMT_FORMAT("c_{}_p_{}", c, i);
						} else {
							int currentLayer = 1;
							for ( int bit = 0; bit < 32; ++bit ) {
								if ( cell.lmInfos[i].animflags & (1 << bit) ) {
									if ( currentLayer == layer ) {
										if ( bit < cell.animLightList.size() ) {
											lightID = cell.animLightList[bit];
										}
										break;
									}
									currentLayer++;
								}
							}
							hash = FMT_FORMAT("c_{}_p_{}_anim_{}", c, i, lightID);
						}

						if ( layer == 0 ) {
							faceLightmaps[faceID].emplace_back(Lightmap{ std::move(image), hash });
						} else {
							faceLayers[faceID].push_back({ lightID, std::move(image.pixels) });
						}
					}
				} else {
					reader.skip( totalLmBytes );
				}
			}

			const auto* lightCount = reader.read<uint32_t>();
			if ( lightCount ) {
				reader.read( *lightCount, cell.lightIndices );
			}
		}

		limen::stl::vector<impl::Meshlet> unpartitionedMeshlets;
		limen::stl::vector<uint32_t> indices;
		limen::stl::vector<pod::Vector2f> uvs;
		limen::stl::vector<pod::Vector2f> sts;

		for ( const auto& cell : cells ) {
			uint8_t solidPolys = cell.header.numPolygons - cell.header.numPortals;
			for ( uint8_t p = 0; p < solidPolys; ++p ) {
				const auto& poly = cell.polys[p];
				if ( p >= cell.header.numTextured || poly.plane >= cell.header.numPlanes) continue;

				const auto& lm = cell.lmInfos[p];
				const auto& texInfo = cell.texInfo[p];
				const auto& plane = cell.planes[poly.plane];

				indices.clear(); indices.resize(poly.count);
				uvs.clear(); uvs.resize(poly.count);
				sts.clear(); sts.resize(poly.count);

				int32_t materialID = -1;
				limen::stl::string matName = "";
				const bool sky = texInfo.txt == impl::SKY_TEXTURE;
				if ( sky ) {
					auto it = std::find( model.materials.begin(), model.materials.end(), impl::SKY_MATERIAL );
					materialID = (int32_t) std::distance( model.materials.begin(), it );
					if ( it == model.materials.end() ) model.materials.emplace_back( impl::SKY_MATERIAL ); // made by loadMaterials
				} else if ( texInfo.txt < ctx.textureToMaterialId.size() ) {
					materialID = ctx.textureToMaterialId[texInfo.txt];
					if ( materialID >= 0 && materialID < model.materials.size() ) {
						matName = model.materials[materialID];
					}
				}
				if ( materialID == -1 ) materialID = 0;

				uint32_t faceID = (cell.cellIdx << 16) | p;

				impl::Meshlet meshlet;
				meshlet.primitive.instance.materialID = materialID;
				meshlet.primitive.instance.lightmapID = faceID;

				pod::Vector3f origin = cell.vertices[cell.polyIndices[p][texInfo.originVertex]];

				pod::Vector2f mag2 = { limen::vector::dot(texInfo.axisU, texInfo.axisU), limen::vector::dot(texInfo.axisV, texInfo.axisV) };
				float dotp = limen::vector::dot( texInfo.axisU, texInfo.axisV );

				pod::Vector2f sh = pod::Vector2f{ (float)texInfo.u, (float)texInfo.v } / 4096.0f;

				pod::Vector2f texSize = { 64.0f, 64.0f };
				if ( !matName.empty() && resources.images.map.count(matName) ) {
					const auto& img = resources.images[matName].data;
					if ( img.size.x > 0 && img.size.y > 0 ) {
						texSize = { (float)img.size.x, (float)img.size.y };
					}
				}

				pod::Vector2f rs = texSize / 64.0f;

				pod::Vector2f lmBase = { (float)lm.u, (float)lm.v };
				pod::Vector2f texBase = { (float)texInfo.u, (float)texInfo.v };
				pod::Vector2f lsh = (pod::Vector2f{0.5f, 0.5f} - lmBase) + (texBase / 1024.0f);

				float corr = 0.0f;
				float det = ( mag2.x * mag2.y - dotp * dotp );
				if ( std::abs(det) > EPS ) corr = 1.0f / det;

				pod::Vector2f c = { corr * mag2.y, corr * mag2.x };
				float cross = corr * dotp;

				pod::Vector2f minSt = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };

				for ( uint8_t v = 0; v < poly.count; ++v ) {
					pod::Vector3f pos = cell.vertices[cell.polyIndices[p][v]];
					pod::Vector3f vrel = pos - origin;

					pod::Vector2f pr = { limen::vector::dot(texInfo.axisU, vrel), limen::vector::dot(texInfo.axisV, vrel) };
					pod::Vector2f proj;

					if ( dotp == 0.0f ) {
						proj = pr / mag2;
					} else {
						proj.x = pr.x * c.x - pr.y * cross;
						proj.y = pr.y * c.y - pr.x * cross;
					}

					uvs[v] = (proj + sh) / rs;
					sts[v] = (proj * 4.0f) + lsh;

					minSt = limen::vector::min(minSt, sts[v]);
				}

				pod::Vector2f lmSh = {
					impl::findWrap(minSt.x),
					impl::findWrap(minSt.y)
				};

				pod::Vector2f lmSize = {
					lm.lx > 0 ? (float)(lm.lx) : 0.5f,
					lm.ly > 0 ? (float)(lm.ly) : 0.5f
				};

				for ( uint8_t v = 0; v < poly.count; ++v ) {
					indices[v] = meshlet.vertices.size();

					auto& vert = meshlet.vertices.emplace_back();
					vert.position = impl::convertPos_NewDark( cell.vertices[cell.polyIndices[p][v]] );
					vert.normal = impl::convertPos_NewDark( plane.normal, 1.0f );
					vert.color = { 255, 255, 255, 255 };
					vert.uv = uvs[v];
					vert.st = (sts[v] + lmSh) / lmSize;
				}

				for ( uint8_t t = 1; t < poly.count - 1; ++t ) {
					meshlet.indices.emplace_back(indices[0]);
					meshlet.indices.emplace_back(indices[t]);
					meshlet.indices.emplace_back(indices[t + 1]);
				}

			#if !LIMEN_ENV_DREAMCAST
				// a polygon's lightmap average as an ambient probe half a metre along its normal, for limen::graph::followAmbient; not the sky's, out of the world
				if ( auto it = faceLightmaps.find( faceID ); !sky && it != faceLightmaps.end() && !it->second.empty() ) {
					const auto& pixels = it->second.front().image.pixels;
					pod::Vector3f sum = { 0, 0, 0 };
					const size_t texels = pixels.size() / 4;
					for ( size_t k = 0; k < texels; ++k ) sum += limen::quant::decodeRGBE( &pixels[k * 4] );
					if ( texels > 0 ) {
						sum = sum / (float) texels;
						pod::Vector3f centre = { 0, 0, 0 };
						for ( uint8_t v = 0; v < poly.count; ++v ) centre += meshlet.vertices[indices[v]].position;
						centre = centre / (float) poly.count;
						const pod::Vector3f normal = limen::vector::normalize( impl::convertPos_NewDark( plane.normal, 1.0f ) );
						const pod::Vector3f cube[6] = { sum, sum, sum, sum, sum, sum };
						limen::graph::ambient::add( limen::graph::ofHolder<pod::AmbientProbes>( import ), centre + normal * 0.5f, cube, limen::graph::tokenOf( import ) );
					}
				}
			#endif

				unpartitionedMeshlets.emplace_back(std::move(meshlet));
			}
		}

		if ( unpartitionedMeshlets.empty() ) return;

		limen::meshgrid::Grid grid;
		grid.divisions = {8, 1, 8};

		for ( size_t i = 0; i < unpartitionedMeshlets.size(); ++i ) {
			auto& mlet = unpartitionedMeshlets[i];
			mlet.primitive.drawCommand.indices = mlet.indices.size();
			mlet.primitive.drawCommand.vertices = mlet.vertices.size();
			mlet.primitive.instance.primitiveID = (uint32_t)i;
			mlet.primitive.instance.bounds = limen::mesh::bounds( mlet.vertices );

			limen::mesh::tangents( mlet.vertices, mlet.indices );
		}

		auto partitioned = limen::meshgrid::partition( grid, unpartitionedMeshlets, EPS, true, true );

		limen::stl::unordered_map<size_t, limen::stl::vector<impl::Meshlet>> nodeGroups;
		for ( auto& slice : partitioned ) {
			nodeGroups[slice.primitive.instance.auxID].emplace_back(std::move(slice));
		}

		limen::stl::vector<impl::Meshlet> finalPartitioned;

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
					for ( const auto& entry : it->second ) {
						// polygon with animated lights is their sum plus the always-on, at starting brightness
						auto layers = faceLayers.find(faceID);
						if ( layers != faceLayers.end() && !layers->second.empty() ) {
							pod::LightmapTile tile;
							tile.size = { (uint32_t) entry.image.size.x, (uint32_t) entry.image.size.y };
							tile.base = entry.image.pixels;
							tile.layers = layers->second;
							limen::stl::vector<uint8_t> pixels( (size_t) tile.size.x * tile.size.y * 4 );
							limen::lightmap::composite( tile, lightLayers, pixels.data() );
							pod::Image summed = entry.image;
							summed.pixels = std::move( pixels );
							limen::atlas::add( nodeAtlas, summed, entry.hash );
						} else {
							limen::atlas::add( nodeAtlas, entry.image, entry.hash );
						}
					}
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

				// where the polygons that have animated lights are in it
				for ( uint32_t faceID : uniqueFaces ) {
					auto layers = faceLayers.find(faceID);
					auto lightmaps = faceLightmaps.find(faceID);
					if ( layers == faceLayers.end() || layers->second.empty() || lightmaps == faceLightmaps.end() || lightmaps->second.empty() ) continue;
					auto tileIt = nodeAtlas.tiles.find( lightmaps->second.front().hash );
					if ( tileIt == nodeAtlas.tiles.end() ) continue;
					pod::LightmapTile tile;
					tile.coord = tileIt->second.coord;
					tile.size = tileIt->second.size;
					tile.base = lightmaps->second.front().image.pixels;
					tile.layers = layers->second;
					lightLayers.atlases[imageKey].emplace_back( std::move( tile ) );
				}
				resources.images[lightmapKey].lightmap = true;
			}

			limen::stl::unordered_map<uint32_t, impl::Meshlet> mergedMeshlets;

			for ( auto& slice : slices ) {
				uint32_t matID = slice.primitive.instance.materialID;
				uint32_t faceID = slice.primitive.instance.lightmapID;

				auto& merged = mergedMeshlets[matID];
				merged.primitive.instance.materialID = matID;
				merged.primitive.instance.lightmapID = textureID;
				merged.primitive.instance.auxID = nodeID;

				uint32_t vertOffset = (uint32_t)merged.vertices.size();
				for ( auto idx : slice.indices ) {
					merged.indices.emplace_back(idx + vertOffset);
				}

				for ( auto& vert : slice.vertices ) {
					auto lmIt = faceLightmaps.find(faceID);
					if ( lmIt != faceLightmaps.end() ) {
						uint32_t c = faceID >> 16;
						uint32_t p = faceID & 0xFFFF;
						pod::Atlas::hash_t hash = FMT_FORMAT("c_{}_p_{}", c, p);
						vert.st = limen::atlas::mapUv(nodeAtlas, vert.st, hash);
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

		if ( !lightLayers.empty() ) {
			size_t tiles = 0;
			for ( auto& pair : lightLayers.atlases ) tiles += pair.second.size();
			limen::stl::vector<int32_t> ids;
			for ( auto& pair : lightLayers.atlases ) for ( auto& tile : pair.second ) for ( auto& layer : tile.layers ) if ( std::find( ids.begin(), ids.end(), layer.id ) == ids.end() ) ids.emplace_back( layer.id );
			std::sort( ids.begin(), ids.end() );
			limen::stl::string list;
			for ( size_t i = 0; i < ids.size() && i < 16; ++i ) list += FMT_FORMAT( "{} ", ids[i] );
			LIMEN_MSG_INFO("Lightmaps with lights that change: {} tiles in {} atlases, {:.1f} KiB, {} lights (objects {}...)", tiles, lightLayers.atlases.size(), lightLayers.bytes() / 1024.0, ids.size(), list);
		}

		auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		limen::graph::builderOf( import, node ).name( "worldspawn" );
		node.mesh = (int32_t)(model.meshes.size() - 1);
		limen::graph::describeWorld( import, node ); // a static body of its mesh; its regions are the rooms
		model.root.children.emplace_back(nodeID);
	}
}

#endif

// AIPathFindRead (ai/aipathdb.cpp), tag version 3.3 (Thief 2's) and 2.9 (System Shock 2's: the same up to its cells' vertices, all that is read
// here): made, an obsolete int; cells (1-based, 32 bytes: the first of its vertices and of its links,
// how many of each, its flags), planes, vertices (a point and its kind), links (to a cell across an edge of two vertices, which AIs may take
// it: its okBits), each cell's vertices; the rest (hints, zones, doors) is the game's own bookkeeping
bool impl::parsePaths( impl::DarkContext& ctx, const impl::DarkDBInvItem& item, limen::nav::Mesh& out ) {
	if ( (size_t) item.offset + sizeof( impl::DarkDBChunkHeader ) > ctx.buffer.size() ) return false;
	impl::DarkDBChunkHeader header;
	limen::stl::memcpy( &header, ctx.buffer.data() + item.offset, sizeof( header ) );
	if ( !( header.version_high == 3 && header.version_low == 3 ) && !( header.version_high == 2 && header.version_low == 9 ) ) { LIMEN_MSG_DEBUG_IN( Asset, "AIPATH {}.{}: a version not read (2.9, 3.3)", header.version_high, header.version_low ); return false; }
	limen::stl::reader in( ctx.buffer, item.start(), item.len() );
	if ( !in.u32() ) return false; // (the database was never made)
	in.u32();
	struct Cell { uint32_t firstVertex = 0, firstLink = 0; uint8_t vertices = 0, flags = 0, links = 0; };
	const uint32_t cells = in.u32();
	if ( !in.ok() || cells == 0 || cells > 0xfffe ) return false;
	limen::stl::vector<Cell> cell( cells + 1 );
	for ( auto& c : cell ) {
		c.firstVertex = in.u16(); c.firstLink = in.u16(); in.skip( 8 );
		c.vertices = in.u8(); c.flags = in.u8(); c.links = in.u8(); in.skip( 1 + 12 + 4 );
	}
	const uint32_t planes = in.u32(); in.skip( ( (size_t) planes + 1 ) * 16 );
	const uint32_t vertices = in.u32();
	if ( !in.ok() || vertices > 0x100000 ) return false;
	limen::stl::vector<pod::Vector3f> points( vertices + 1 );
	for ( auto& p : points ) { pod::Vector3f v; v.x = in.f32(); v.y = in.f32(); v.z = in.f32(); in.skip( 4 ); p = impl::convertPos_NewDark( v ); }
	struct Link { uint16_t to = 0, a = 0, b = 0; uint8_t ok = 0; };
	const uint32_t links = in.u32();
	if ( !in.ok() || links > 0x100000 ) return false;
	limen::stl::vector<Link> link( links + 1 );
	for ( auto& l : link ) { l.to = in.u16(); l.a = in.u16(); l.b = in.u16(); l.ok = in.u8(); in.skip( 1 ); }
	const uint32_t cellVertices = in.u32();
	if ( !in.ok() || cellVertices > 0x400000 ) return false;
	limen::stl::vector<uint32_t> corner( cellVertices + 1 );
	for ( auto& c : corner ) c = in.u32();
	if ( !in.ok() ) return false;
	limen::stl::vector<int32_t> area( cells + 1, -1 );
	constexpr uint8_t UNPATHABLE = 0x01; // (kAIPF_Unpathable)
	for ( uint32_t i = 1; i <= cells; ++i ) {
		const auto& c = cell[i]; // (its firsts 16 bits, as the game indexes by them)
		if ( ( c.flags & UNPATHABLE ) || c.vertices < 3 || (size_t) c.firstVertex + c.vertices > corner.size() ) continue;
		limen::nav::Area a;
		a.key = i;
		a.x0 = a.z0 = std::numeric_limits<float>::max(); a.x1 = a.z1 = -std::numeric_limits<float>::max();
		bool good = true;
		for ( uint32_t k = 0; k < c.vertices && good; ++k ) {
			const uint32_t v = corner[c.firstVertex + k];
			good = v < points.size();
			if ( !good ) break;
			const auto& p = points[v];
			a.corners.emplace_back( p );
			a.x0 = std::min( a.x0, p.x ); a.z0 = std::min( a.z0, p.z ); a.x1 = std::max( a.x1, p.x ); a.z1 = std::max( a.z1, p.z );
		}
		if ( !good ) continue;
		for ( float& y : a.y ) y = a.corners.front().y;
		area[i] = (int32_t) out.add( a );
	}
	// a walker's links (kAIOK_Walk: its database's builder clears it where one cannot walk, a rise too high), across their edges; the other bits
	// qualify one (Thief 2's conditions; System Shock 2's 0x08 0x10 0x20 beside its walks, unread)
	constexpr uint8_t WALK = 0x01;
	for ( uint32_t i = 1; i <= cells; ++i ) {
		if ( area[i] < 0 ) continue;
		const auto& c = cell[i];
		for ( uint32_t k = 0; k < c.links && (size_t) c.firstLink + k < link.size(); ++k ) {
			const auto& l = link[c.firstLink + k];
			if ( !( l.ok & WALK ) || l.to == 0 || l.to > cells || area[l.to] < 0 || l.a >= points.size() || l.b >= points.size() ) continue;
			out.linkAcross( (uint32_t) area[i], (uint32_t) area[l.to], points[l.a], points[l.b], false );
		}
	}
	out.finish();
	LIMEN_MSG_DEBUG_IN( Asset, "AIPATH: {} cells, {} of them areas, {} links", cells, out.areas.size(), out.links() );
	return !out.areas.empty();
}
