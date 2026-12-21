#if UF_USE_LGS
#include "mis_internal.h"
#include <uf/utils/math/quant.h>
#include <uf/utils/mesh/algorithms.h>

namespace impl {
	bool parseRoom(uf::stl::reader& reader, DarkRoom& outRoom) {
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
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());

		const auto* versionMajor = reader.read<int32_t>();
		const auto* versionMinor = reader.read<int32_t>();

		const auto* size = reader.read<int32_t>();
		if ( !size || *size <= 0 || *size > 10000 ) {
			UF_MSG_ERROR("Invalid EAX size");
			return;
		}

		reader.read( *size, ctx.roomEAX );
	}

	void parseRooms( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());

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
					//UF_MSG_DEBUG("Room {} truncated at EOF", i);
				} else {
					UF_MSG_WARNING("Failed to parse room {} of {}", i, *numRooms);
				}
				break;
			}
		}
	}

	// portal radius in game units, 0 without edges: its plane cut by the edge planes
	float portalRadius( const impl::DarkRoomPortal& portal ) {
		if ( portal.edgePlanes.empty() ) return 0.0f;
		const pod::Vector3f center = portal.center;
		const pod::Vector3f n = uf::vector::normalize( portal.portalPlane.normal );
		const pod::Vector3f u = uf::vector::normalize( uf::vector::cross( n, std::abs( n.x ) < 0.9f ? pod::Vector3f{ 1, 0, 0 } : pod::Vector3f{ 0, 1, 0 } ) );
		const pod::Vector3f v = uf::vector::cross( n, u );
		constexpr float big = 4096.0f;
		uf::stl::vector<pod::Vector3f> polygon = { center + u * big + v * big, center - u * big + v * big, center - u * big - v * big, center + u * big - v * big };
		for ( const auto& edge : portal.edgePlanes ) {
			const float side = uf::vector::dot( edge.normal, center ) + edge.d;
			if ( std::abs( side ) < 1.0e-4f ) continue;
			const float sign = side < 0.0f ? 1.0f : -1.0f;
			uf::stl::vector<pod::Vector3f> clipped;
			for ( size_t i = 0; i < polygon.size(); ++i ) {
				const pod::Vector3f a = polygon[i], b = polygon[( i + 1 ) % polygon.size()];
				const float da = sign * ( uf::vector::dot( edge.normal, a ) + edge.d ), db = sign * ( uf::vector::dot( edge.normal, b ) + edge.d );
				if ( da <= 0.0f ) clipped.push_back( a );
				if ( ( da < 0.0f && db > 0.0f ) || ( da > 0.0f && db < 0.0f ) ) clipped.push_back( a + ( b - a ) * ( da / ( da - db ) ) );
			}
			polygon = std::move( clipped );
			if ( polygon.size() < 3 ) return 0.0f;
		}
		float radius = 0.0f;
		for ( const auto& corner : polygon ) radius = std::max( radius, uf::vector::norm( corner - center ) );
		return radius < big ? radius : 0.0f; // a portal that the edges did not close
	}

	void processRooms( uf::graph::ImportContext& graph, impl::DarkContext& ctx ) {
		auto& model = uf::graph::ownModel( graph );
		for ( const auto& room : ctx.rooms ) {
			auto nodeID = model.nodes.size();
			model.root.children.emplace_back(nodeID);
			auto& node = model.nodes.emplace_back();
			ctx.roomNodes[room.roomId] = nodeID;

			uf::graph::builderOf( graph, node ).name( FMT_FORMAT("room_{}", room.roomId) ).position( impl::convertPos_NewDark( room.center ) );

			pod::Vector3f localExtents = room.getSize();

			auto& object = ctx.nodeObjects[nodeID];
			object.id = room.objId;
			object.room = true;
			if ( room.roomId >= 0 && room.roomId < (int32_t) ctx.roomEAX.size() ) object.eax = ctx.roomEAX[room.roomId];

			// room as a region: its box and where a viewer goes from it into portal rooms
			{
				const pod::Vector3f centre = impl::convertPos_NewDark( room.center );
				const pod::Vector3f half = uf::vector::abs( impl::convertPos_NewDark( localExtents ) );
				auto& region = graph.regions.emplace_back();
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

			auto& builder = uf::graph::builderOf( graph, node );
			builder.set( "physics.type", "obb" );
			builder.set( "physics.category", "trigger" );
			builder.set( "physics.inertia", false );
			builder.set( "physics.mass", 0.0f );
			// extents seem wrong......
			builder.set( "physics.extent", uf::vector::abs( impl::convertPos_NewDark( localExtents ) ) );
		}
	}

	void parseWorld( uf::graph::ImportContext& graph, impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		uf::stl::reader reader(ctx.buffer, item.start(), item.len());

		const auto* header = reader.read<impl::WRHeader>();
		if ( !header ) return;

		auto& resources = uf::graph::ofHolder<uf::graph::Resources>( graph );
		auto& lightLayers = uf::graph::ofHolder<pod::LightLayers>( graph ); // (`layers` is a face's below)
	#if !UF_ENV_DREAMCAST
		uf::graph::builderOf( graph ).set( "graph.ambient.follow", true );
	#endif
		auto& model = uf::graph::ownModel( graph );
		uf::stl::string meshName = "worldspawn";
		model.meshes.emplace_back(meshName);
		model.primitives.emplace_back(meshName);

		auto& mesh = resources.meshes[meshName];
		auto& primitives = resources.primitives[meshName];

		struct ParsedCell {
			uint32_t cellIdx;
			impl::WRCellHeader header;
			uf::stl::vector<pod::Vector3f> vertices;
			uf::stl::vector<impl::WRPolygon> polys;
			uf::stl::vector<impl::WRPolygonTexturing> texInfo;
			uf::stl::vector<uf::stl::vector<uint8_t>> polyIndices;
			uf::stl::vector<impl::WRPlane> planes;
			uf::stl::vector<impl::WRLightInfo> lmInfos;
			uf::stl::vector<int16_t> animLightList;
			uf::stl::vector<uint16_t> lightIndices;
		};

		struct Lightmap {
			pod::Image image;
			pod::Atlas::hash_t hash;
		};

		uf::stl::vector<ParsedCell> cells( header->numCells );
		uf::stl::unordered_map<uint32_t, uf::stl::vector<Lightmap>> faceLightmaps;
		uf::stl::unordered_map<uint32_t, uf::stl::vector<pod::LightmapTile::Layer>> faceLayers;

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
					uf::stl::vector<uint16_t> samples;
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
								uint16_t sample = samples[(layer * w * h) + (y * w + x)];
								auto color = pod::Vector3f{
									(float)((sample >> 10) & 0x1F),
									(float)((sample >>  5) & 0x1F),
									(float)((sample   ) & 0x1F),
								} / 31.0f;

								color = uf::vector::pow( color, 2.2f );
								uf::quant::encodeRGBE( color, &image.pixels[(y * w + x) * 4] );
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

		uf::stl::vector<impl::Meshlet> unpartitionedMeshlets;
		uf::stl::vector<uint32_t> indices;
		uf::stl::vector<pod::Vector2f> uvs;
		uf::stl::vector<pod::Vector2f> sts;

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
				uf::stl::string matName = "";
				if ( texInfo.txt < ctx.textureToMaterialId.size() ) {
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

				pod::Vector2f mag2 = { uf::vector::dot(texInfo.axisU, texInfo.axisU), uf::vector::dot(texInfo.axisV, texInfo.axisV) };
				float dotp = uf::vector::dot( texInfo.axisU, texInfo.axisV );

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

					pod::Vector2f pr = { uf::vector::dot(texInfo.axisU, vrel), uf::vector::dot(texInfo.axisV, vrel) };
					pod::Vector2f proj;

					if ( dotp == 0.0f ) {
						proj = pr / mag2;
					} else {
						proj.x = pr.x * c.x - pr.y * cross;
						proj.y = pr.y * c.y - pr.x * cross;
					}

					uvs[v] = (proj + sh) / rs;
					sts[v] = (proj * 4.0f) + lsh;

					minSt = uf::vector::min(minSt, sts[v]);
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

			#if !UF_ENV_DREAMCAST
				// a polygon's light is its lightmap's average, as a probe half a metre off along its normal, which nearby objects take as ambient (uf::graph::followAmbient)
				if ( auto it = faceLightmaps.find( faceID ); it != faceLightmaps.end() && !it->second.empty() ) {
					const auto& pixels = it->second.front().image.pixels;
					pod::Vector3f sum = { 0, 0, 0 };
					const size_t texels = pixels.size() / 4;
					for ( size_t k = 0; k < texels; ++k ) sum += uf::quant::decodeRGBE( &pixels[k * 4] );
					if ( texels > 0 ) {
						sum = sum / (float) texels;
						pod::Vector3f centre = { 0, 0, 0 };
						for ( uint8_t v = 0; v < poly.count; ++v ) centre += meshlet.vertices[indices[v]].position;
						centre = centre / (float) poly.count;
						const pod::Vector3f normal = uf::vector::normalize( impl::convertPos_NewDark( plane.normal, 1.0f ) );
						const pod::Vector3f cube[6] = { sum, sum, sum, sum, sum, sum };
						uf::graph::ofHolder<pod::AmbientProbes>( graph ).add( centre + normal * 0.5f, cube, uf::graph::tokenOf( graph ) );
					}
				}
			#endif

				unpartitionedMeshlets.emplace_back(std::move(meshlet));
			}
		}

		if ( unpartitionedMeshlets.empty() ) return;

		uf::meshgrid::Grid grid;
		grid.divisions = {8, 1, 8};

		for ( size_t i = 0; i < unpartitionedMeshlets.size(); ++i ) {
			auto& mlet = unpartitionedMeshlets[i];
			mlet.primitive.drawCommand.indices = mlet.indices.size();
			mlet.primitive.drawCommand.vertices = mlet.vertices.size();
			mlet.primitive.instance.primitiveID = (uint32_t)i;
			mlet.primitive.instance.bounds = uf::mesh::bounds( mlet.vertices );

			uf::mesh::tangents( mlet.vertices, mlet.indices );
		}

		auto partitioned = uf::meshgrid::partition( grid, unpartitionedMeshlets, EPS, true, true );

		uf::stl::unordered_map<size_t, uf::stl::vector<impl::Meshlet>> nodeGroups;
		for ( auto& slice : partitioned ) {
			nodeGroups[slice.primitive.instance.auxID].emplace_back(std::move(slice));
		}

		uf::stl::vector<impl::Meshlet> finalPartitioned;

		for ( auto& [nodeID, slices] : nodeGroups ) {
			uf::stl::unordered_set<uint32_t> uniqueFaces;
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
							uf::stl::vector<uint8_t> pixels( (size_t) tile.size.x * tile.size.y * 4 );
							uf::lightmap::composite( tile, lightLayers, pixels.data() );
							pod::Image summed = entry.image;
							summed.pixels = std::move( pixels );
							uf::atlas::add( nodeAtlas, summed, entry.hash );
						} else {
							uf::atlas::add( nodeAtlas, entry.image, entry.hash );
						}
					}
				}
			}

			int32_t textureID = -1;
			if ( !nodeAtlas.tiles.empty() ) {
				auto imageID = model.images.size();
				textureID = (int32_t)model.textures.size();

				auto lightmapKey = FMT_FORMAT("lightmap.node_{}", nodeID);

				uf::atlas::generate(nodeAtlas, 1);
				auto& imageKey = model.images.emplace_back(lightmapKey);
				auto& textureKey = model.textures.emplace_back(lightmapKey);

				resources.images[imageKey].data = uf::atlas::get( nodeAtlas );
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

			uf::stl::unordered_map<uint32_t, impl::Meshlet> mergedMeshlets;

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
						vert.st = uf::atlas::mapUv(nodeAtlas, vert.st, hash);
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
			mlet.primitive.instance.bounds = uf::mesh::bounds( mlet.vertices );

			uf::mesh::tangents( mlet.vertices, mlet.indices );
		}

		mesh.compile( finalPartitioned, primitives );

		if ( !lightLayers.empty() ) {
			size_t tiles = 0;
			for ( auto& pair : lightLayers.atlases ) tiles += pair.second.size();
			uf::stl::vector<int32_t> ids;
			for ( auto& pair : lightLayers.atlases ) for ( auto& tile : pair.second ) for ( auto& layer : tile.layers ) if ( std::find( ids.begin(), ids.end(), layer.id ) == ids.end() ) ids.emplace_back( layer.id );
			std::sort( ids.begin(), ids.end() );
			uf::stl::string list;
			for ( size_t i = 0; i < ids.size() && i < 16; ++i ) list += FMT_FORMAT( "{} ", ids[i] );
			UF_MSG_INFO("Lightmaps with lights that change: {} tiles in {} atlases, {:.1f} KiB, {} lights (objects {}...)", tiles, lightLayers.atlases.size(), lightLayers.bytes() / 1024.0, ids.size(), list);
		}

		auto nodeID = model.nodes.size();
		auto& node = model.nodes.emplace_back();
		uf::graph::builderOf( graph, node ).name( "worldspawn" );
		node.mesh = (int32_t)(model.meshes.size() - 1);
		uf::graph::describeWorld( graph, node ); // (a body of its mesh that does not move; its regions are its rooms)
		model.root.children.emplace_back(nodeID);
	}
}

#endif
