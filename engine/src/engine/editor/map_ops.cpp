#include "common.h"

#if LIMEN_USE_IMGUI
// the mapper's operations on chosen elements and objects: extrude to slice, boolean, cut, mirror, converting a model
namespace limen::editor::internal {
	// an operation on the selected elements: a selection change (loop, ring on edges; grow, shrink on faces) or a map edit (extrude and nudge by a world
	// offset; merge, collapse; split at t; connect; dissolve; remove)
	limen::stl::string mapShapeOp( const limen::stl::string& op, const pod::Vector3f& offset, float t, const char* merge ) {
		::keepChosen();
		const int element = ::mapper.element;
		const char* names[] = { "objects", "vertices", "edges", "faces" };
		const auto wants = [&]( int which ) { return FMT_FORMAT( "error: {} is of {} (picking {} now: 1, 2 and 3 pick vertices, edges and faces)", op, names[which], names[std::clamp( element, 0, 3 )] ); };
		auto& chosen = ::mapper.chosen;
		const uint32_t id = ::mapper.picked;
		if ( !limen::geom::find( ::mapper.geom, id ) || chosen.empty() ) return "error: nothing of the map is chosen (Mapping mode: 1, 2 or 3, then a click)";
		if ( op == "loop" || op == "ring" ) {
			if ( element != 2 ) return wants( 2 );
			const auto& mesh = limen::geom::find( ::mapper.geom, id )->mesh;
			limen::stl::vector<int32_t> out;
			for ( const auto e : chosen ) for ( const auto f : op == "loop" ? limen::polymesh::loop( mesh, e ) : limen::polymesh::ring( mesh, e ) ) if ( std::find( out.begin(), out.end(), f ) == out.end() ) out.emplace_back( f );
			chosen = out;
			return FMT_FORMAT( "{} edges chosen (the {})", chosen.size(), op );
		}
		if ( op == "grow" || op == "shrink" ) {
			if ( element != 3 ) return wants( 3 );
			const auto& mesh = limen::geom::find( ::mapper.geom, id )->mesh;
			chosen = op == "grow" ? limen::polymesh::grow( mesh, chosen ) : limen::polymesh::shrink( mesh, chosen );
			return FMT_FORMAT( "{} faces chosen", chosen.size() );
		}
		return ::mapEdit( [&]() -> limen::stl::string {
			auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			auto& mesh = object->mesh;
			const auto world = ::worldOfMapped( id );
			const auto toLocal = [&]( const pod::Vector3f& way ) { return limen::quaternion::rotate( limen::quaternion::inverse( world.orientation ), way ) / world.scale; };
			if ( op == "extrude" ) {
				if ( element != 3 ) return wants( 3 );
				limen::stl::vector<int32_t> walls;
				if ( !limen::polymesh::extrude( mesh, chosen, toLocal( offset ), &walls ) ) return "error: those faces cannot be pulled out";
				::alignFaces( *object, walls );
				return FMT_FORMAT( "{} face{} pulled out, {} walls", chosen.size(), chosen.size() == 1 ? "" : "s", walls.size() );
			}
			// by the amount: along the faces' normals, into them, edges cut off, a surface made solid
			if ( op == "push" || op == "inset" || op == "thicken" || op == "bridge" || op == "slice" ) {
				if ( element != 3 ) return wants( 3 );
				limen::stl::vector<int32_t> created;
				if ( op == "push" ) {
					pod::Vector3f way = { 0, 0, 0 };
					for ( const auto f : chosen ) way = way + limen::polymesh::normal( mesh, f );
					if ( limen::vector::dot( way, way ) <= 0 ) return "error: those faces face no way together";
					if ( !limen::polymesh::extrude( mesh, chosen, limen::vector::normalize( way ) * t, &created ) ) return "error: those faces cannot be pulled out";
					::alignFaces( *object, created );
					return FMT_FORMAT( "{} face{} pulled out {:.4g} m", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "inset" ) {
					if ( !limen::polymesh::inset( mesh, chosen, t, &created ) ) return "error: those faces cannot be inset that far";
					return FMT_FORMAT( "{} face{} inset {:.4g} m", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "thicken" ) {
					if ( !limen::polymesh::thicken( mesh, chosen, t, &created ) ) return "error: those faces are not of an open surface (each edge round them open)";
					::alignFaces( *object, created );
					return FMT_FORMAT( "{} face{} made {:.4g} m thick", chosen.size(), chosen.size() == 1 ? "" : "s", t );
				}
				if ( op == "bridge" ) {
					if ( chosen.size() != 2 || !limen::polymesh::bridge( mesh, chosen[0], chosen[1], &created ) ) return "error: a bridge is between two faces of as many corners, none shared";
					::alignFaces( *object, created );
					chosen = created;
					return FMT_FORMAT( "bridged by {} faces", created.size() );
				}
				const uint32_t u = (uint32_t) std::max( 1.0f, offset.x ), v = (uint32_t) std::max( 1.0f, offset.y );
				if ( !limen::polymesh::quadSlice( mesh, chosen, u, v, &created ) ) return "error: only four-sided faces are sliced";
				chosen = created;
				return FMT_FORMAT( "sliced {} by {} into {} faces", u, v, created.size() );
			}
			if ( op == "combine" ) {
				if ( element != 3 ) return wants( 3 );
				size_t joined = 0;
				for ( bool again = true; again; ) {
					again = false;
					for ( size_t i = 0; i < chosen.size() && !again; ++i ) for ( size_t j = i + 1; j < chosen.size() && !again; ++j ) {
						if ( mesh.faces[chosen[i]].gone || mesh.faces[chosen[j]].gone || !limen::polymesh::combine( mesh, chosen[i], chosen[j] ) ) continue;
						++joined; again = true;
					}
				}
				chosen.erase( std::remove_if( chosen.begin(), chosen.end(), [&]( int32_t f ) { return mesh.faces[f].gone; } ), chosen.end() );
				return joined ? FMT_FORMAT( "{} face{} combined into {}", joined + chosen.size(), joined + chosen.size() == 1 ? "" : "s", chosen.size() ) : "error: none of those faces share a run of edges";
			}
			if ( op == "bevel" ) {
				if ( element != 2 ) return wants( 2 );
				limen::stl::vector<int32_t> created;
				if ( !limen::polymesh::bevel( mesh, chosen, t, &created ) ) return "error: those edges cannot be cut off (each end of three edges, of one chosen edge, and longer than it is wide)";
				::alignFaces( *object, created );
				::mapper.element = 3;
				chosen = created;
				return FMT_FORMAT( "{} edge{} bevelled {:.4g} m", created.size(), created.size() == 1 ? "" : "s", t );
			}
			// the selected faces' textures
			if ( op.starts_with( "texture." ) ) {
				if ( element != 3 ) return wants( 3 );
				const auto how = op.substr( 8 );
				const int justified = how == "fit" ? limen::polymesh::FIT : how == "left" ? limen::polymesh::LEFT : how == "right" ? limen::polymesh::RIGHT : how == "top" ? limen::polymesh::TOP : how == "bottom" ? limen::polymesh::BOTTOM : how == "center" ? limen::polymesh::CENTER : -1;
				if ( how == "wrap" ) {
					// from the first, each continues the texture of an already wrapped face it shares an edge with
					limen::stl::vector<int32_t> wrapped = { chosen.front() };
					for ( bool more = true; more; ) {
						more = false;
						for ( const auto f : chosen ) if ( std::find( wrapped.begin(), wrapped.end(), f ) == wrapped.end() ) for ( const auto from : wrapped ) if ( limen::polymesh::wrap( mesh, from, f ) ) { wrapped.emplace_back( f ); more = true; break; }
					}
					return FMT_FORMAT( "{} face{} wrapped from {}", wrapped.size() - 1, wrapped.size() == 2 ? "" : "s", chosen.front() );
				}
				for ( const auto f : chosen ) {
					auto& m = mesh.faces[f].mapping;
					if ( justified >= 0 ) limen::polymesh::justify( mesh, f, justified );
					else if ( how == "face" ) limen::polymesh::alignToFace( mesh, f );
					else if ( how == "world" ) ::alignFaces( *object, { f } );
					else if ( how == "turn" ) limen::polymesh::turn( m, limen::polymesh::normal( mesh, f ), t );
					else if ( how == "scale" ) m.scale = { offset.x != 0 ? offset.x : m.scale.x, offset.y != 0 ? offset.y : m.scale.y };
					else if ( how == "offset" ) m.offset = { offset.x, offset.y };
					else if ( how == "scale.u" ) m.scale.x = t != 0 ? t : m.scale.x;
					else if ( how == "scale.v" ) m.scale.y = t != 0 ? t : m.scale.y;
					else if ( how == "offset.u" ) m.offset.x = t;
					else if ( how == "offset.v" ) m.offset.y = t;
					else return FMT_FORMAT( "error: no texture {}", how );
				}
				return FMT_FORMAT( "{} of {} face{}: {}", chosen.size() == 1 ? "texture" : "textures", chosen.size(), chosen.size() == 1 ? "" : "s", how );
			}
			// the selected vertices, or faces' corners, painted this far toward their blend textures
			if ( op == "blend" ) {
				if ( element != 1 && element != 3 ) return wants( 1 );
				const auto vertices = ::chosenVertices( mesh );
				for ( const auto v : vertices ) mesh.vertices[v].paint = std::clamp( t, 0.0f, 1.0f );
				return FMT_FORMAT( "{} vert{} painted {:.3g}", vertices.size(), vertices.size() == 1 ? "ex" : "ices", std::clamp( t, 0.0f, 1.0f ) );
			}
			if ( op == "nudge" ) {
				const auto vertices = ::chosenVertices( mesh );
				const auto way = toLocal( offset );
				for ( const auto v : vertices ) mesh.vertices[v].position = mesh.vertices[v].position + way;
				// texture lock: a face whose corners all moved keeps its texture
				if ( ::mapper.lock ) for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
					const auto corners = limen::polymesh::verticesOf( mesh, (int32_t) f );
					if ( !std::all_of( corners.begin(), corners.end(), [&]( int32_t v ) { return std::find( vertices.begin(), vertices.end(), v ) != vertices.end(); } ) ) continue;
					auto& m = mesh.faces[f].mapping;
					m.offset = { m.offset.x - limen::vector::dot( way, m.u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f ), m.offset.y - limen::vector::dot( way, m.v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f ) };
				}
				return FMT_FORMAT( "{} vert{} moved", vertices.size(), vertices.size() == 1 ? "ex" : "ices" );
			}
			if ( op == "remove" ) {
				size_t count = 0;
				for ( const auto i : chosen ) {
					if ( element == 1 && !mesh.vertices[i].gone ) { limen::polymesh::removeVertex( mesh, i ); ++count; }
					else if ( element == 2 ) count += limen::polymesh::dissolve( mesh, i ) ? 1 : 0;
					else if ( element == 3 && !mesh.faces[i].gone ) { limen::polymesh::removeFace( mesh, i ); ++count; }
				}
				chosen.clear();
				return count ? FMT_FORMAT( "{} of the {} taken out", count, names[element] ) : FMT_FORMAT( "error: none of those {} could be taken out", names[element] );
			}
			if ( op == "merge" || op == "collapse" ) {
				if ( element == 1 ) {
					const int32_t one = limen::polymesh::merge( mesh, chosen );
					if ( one < 0 ) return "error: those vertices cannot be made one (a face would go round one twice)";
					chosen = { one };
					return FMT_FORMAT( "vertices made one ({})", one );
				}
				if ( element != 2 ) return wants( 2 );
				limen::stl::vector<int32_t> ones;
				for ( const auto e : chosen ) if ( const int32_t one = limen::polymesh::collapse( mesh, e ); one >= 0 ) ones.emplace_back( one );
				if ( ones.empty() ) return "error: those edges cannot be collapsed";
				::mapper.element = 1;
				chosen = ones;
				return FMT_FORMAT( "{} edge{} collapsed", ones.size(), ones.size() == 1 ? "" : "s" );
			}
			if ( op == "split" ) {
				if ( element != 2 ) return wants( 2 );
				limen::stl::vector<int32_t> created;
				for ( const auto e : chosen ) if ( const int32_t v = limen::polymesh::split( mesh, e, t ); v >= 0 ) created.emplace_back( v );
				if ( created.empty() ) return "error: those edges cannot be cut there";
				::mapper.element = 1;
				chosen = created;
				return FMT_FORMAT( "{} edge{} cut", created.size(), created.size() == 1 ? "" : "s" );
			}
			if ( op == "connect" ) {
				// vertices: each pair sharing a face; edges: cut through their midpoints, as a selected ring is cut around
				if ( element != 1 && element != 2 ) return wants( 1 );
				const auto before = mesh;
				limen::stl::vector<int32_t> ends = chosen, edges;
				if ( element == 2 ) { ends.clear(); for ( const auto e : chosen ) if ( const int32_t v = limen::polymesh::split( mesh, e, 0.5f ); v >= 0 ) ends.emplace_back( v ); }
				for ( size_t i = 0; i < ends.size(); ++i ) for ( size_t j = i + 1; j < ends.size(); ++j ) if ( limen::polymesh::connect( mesh, ends[i], ends[j] ) ) {
					const int32_t half = limen::polymesh::find( mesh, ends[i], ends[j] );
					if ( half >= 0 ) edges.emplace_back( limen::polymesh::edgeOf( half ) );
				}
				if ( edges.empty() ) { mesh = before; return "error: no two of those have a face to cut between them"; }
				::mapper.element = 2;
				chosen = edges;
				return FMT_FORMAT( "{} edge{} made", edges.size(), edges.size() == 1 ? "" : "s" );
			}
			if ( op == "dissolve" ) {
				if ( element != 2 ) return wants( 2 );
				size_t dissolved = 0;
				for ( const auto e : chosen ) dissolved += limen::polymesh::dissolve( mesh, e ) ? 1 : 0;
				chosen.clear();
				return dissolved ? FMT_FORMAT( "{} edge{} dissolved", dissolved, dissolved == 1 ? "" : "s" ) : "error: none of those edges is between two faces";
			}
			return FMT_FORMAT( "error: {} is not done to elements", op );
		}, merge );
	}
	// Convert to Mesh: a model's triangles as drawn now become a mapped object at the model's place, mapped by their UVs (limen::polymesh::fromTriangles);
	// materials that are assets stay, a model's own are written beside the map (materials/<model>/<name>.pack, with the images held now); a selected node
	// converts its model
	limen::stl::string mapConvert( limen::Object& chosen ) {
		limen::Object* model = &chosen;
		int32_t node = -1;
		if ( !limen::graph::instanceOf( chosen ) && !( ::nodeOf( chosen, model, node ) && model && limen::graph::instanceOf( *model ) ) ) return FMT_FORMAT( "error: {} is no model (nothing of it is drawn as a graph's)", chosen.name() );
		uint32_t mapped = 0;
		size_t skipped = 0, triangles = 0, unseen = 0;
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *model );
			std::lock_guard<std::mutex> lock( *resources.mutex ); // loader threads read the registry under it
			const auto slots = limen::graph::textureSlots( resources );
			const auto origin = ::worldOf( *model ).position;
			const auto folder = ::directoryOf( ::mapper.file );
			const auto uri = limen::graph::fileOf( *model );
			auto stem = limen::io::basename( uri.empty() ? model->name() : uri );
			for ( auto& c : stem ) if ( !std::isalnum( (unsigned char) c ) && c != '_' && c != '-' ) c = '_';
			pod::Geom::Object object;
			object.name = FMT_FORMAT( "{}_mesh", stem );
			object.transform.position = origin;
			// a material by key: an asset path as is, else written as an asset with the images it is drawn with
			limen::stl::unordered_map<limen::stl::string, int32_t> materials;
			const auto materialOf = [&]( int32_t place ) -> int32_t {
				if ( place < 0 || place >= (int32_t) resources.materials.keys.size() ) return -1;
				const auto& key = resources.materials.keys[place];
				if ( auto it = materials.find( key ); it != materials.end() ) return it->second;
				limen::stl::string path = key;
				if ( key.find( "://" ) == limen::stl::string::npos ) {
					auto name = key;
					for ( auto& c : name ) if ( !std::isalnum( (unsigned char) c ) && c != '_' && c != '-' ) c = '_';
					path = FMT_FORMAT( "./materials/{}/{}" LIMEN_PACK_SUFFIX, stem, name );
					const auto found = resources.materials.map.find( key );
					if ( found == resources.materials.map.end() ) return materials[key] = -1;
					const auto& material = found->second;
					limen::stl::vector<std::pair<limen::stl::string, const pod::Image*>> images;
					for ( const auto& texture : limen::graph::materialTextures() ) {
						const int32_t index = material.*texture.index;
						if ( index < 0 ) continue;
						const auto image = resources.images.map.find( limen::graph::imageOf( resources, slots, index, false ) );
						if ( image != resources.images.map.end() && !image->second.data.pixels.empty() ) images.emplace_back( texture.name, &image->second.data );
						else ++unseen;
					}
					const auto file = limen::io::resolveURI( path, folder );
					limen::io::mkdir( limen::io::directory( file ) );
					if ( !limen::graph::writeMaterial( file, material, images ) ) path.clear();
				}
				const int32_t index = path.empty() ? -1 : limen::polymesh::material( object.mesh, path );
				materials[key] = index;
				return index;
			};
			limen::stl::vector<pod::Vector3f> positions;
			limen::stl::vector<pod::Vector2f> uvs;
			limen::stl::vector<int32_t> faced;
			const auto& graphModel = limen::graph::modelOf( *model );
			for ( size_t n = 0; n < graphModel.nodes.size(); ++n ) {
				const auto& at = graphModel.nodes[n];
				auto* entity = limen::graph::entityOf( *model, (int32_t) n );
				if ( at.mesh < 0 || at.mesh >= (int32_t) graphModel.meshes.size() || !entity ) continue;
				const pod::Matrix4f world = limen::transform::model( ::worldOf( *entity ) );
				const auto& name = graphModel.meshes[at.mesh];
				const auto meshFound = resources.meshes.map.find( name );
				const auto primitivesFound = resources.primitives.map.find( name );
				if ( meshFound == resources.meshes.map.end() || primitivesFound == resources.primitives.map.end() ) continue; // streamed out
				auto& mesh = meshFound->second;
				const auto& primitives = primitivesFound->second;
				mesh.updateDescriptor();
				for ( size_t v = 0; v < mesh.buffer_views.size(); ++v ) {
					const auto& view = mesh.buffer_views[v];
					if ( !view.has( "position" ) || !view["position"].valid() ) continue;
					const auto& place = view["position"];
					const bool textured = view.has( "uv" ) && view["uv"].valid();
					const bool indexed = view.has( "index" ) && view["index"].valid() && view.index.count;
					const int32_t material = v < primitives.size() ? materialOf( (int32_t) primitives[v].instance.materialID ) : -1;
					const bool strip = view.topology == limen::mesh::Topology::STRIP;
					const size_t slotsOf = indexed ? ( strip ? limen::mesh::triangleSlots( view ) : view.index.count / 3 ) : view.vertex.count / 3;
					for ( size_t t = 0; t < slotsOf; ++t ) {
						size_t corner[3];
						if ( strip ) {
							if ( !limen::mesh::isTriangle( view, view["index"], t ) ) continue;
							for ( int k = 0; k < 3; ++k ) corner[k] = limen::mesh::fetchIndex( view, view["index"], t + k );
							if ( t % 2 ) std::swap( corner[1], corner[2] ); // a strip alternates winding
						} else for ( int k = 0; k < 3; ++k ) corner[k] = indexed ? limen::mesh::fetchIndex( view, view["index"], t * 3 + k ) : t * 3 + k;
						for ( int k = 0; k < 3; ++k ) {
							positions.emplace_back( limen::matrix::multiply( world, limen::mesh::fetchVertex( view, place, corner[k] ) ) - origin );
							uvs.emplace_back( textured ? limen::mesh::fetchVertexAttribute<pod::Vector2f>( view, view["uv"], corner[k] ) : pod::Vector2f{ 0, 0 } );
						}
						faced.emplace_back( material );
					}
				}
			}
			triangles = faced.size();
			if ( !triangles ) return FMT_FORMAT( "error: {} draws no triangles here (streamed out, or none of its own)", model->name() );
			skipped = limen::polymesh::fromTriangles( object.mesh, positions, uvs, faced );
			mapped = limen::geom::add( ::mapper.geom, std::move( object ) );
			return "";
		} );
		if ( result.starts_with( "error" ) ) return result;
		if ( mapped ) { ::mapper.choosing = mapped; ::mapper.waited = 0; }
		const auto* object = limen::geom::find( ::mapper.geom, mapped );
		int32_t v = 0, e = 0, f = 0;
		if ( object ) limen::polymesh::count( object->mesh, v, e, f );
		return FMT_FORMAT( "{} made object {}: {} triangles into {} faces{}{}", model->name(), mapped, triangles, f, skipped ? FMT_FORMAT( ", {} left out (no area, or an edge of three)", skipped ) : limen::stl::string(), unseen ? FMT_FORMAT( ", {} of its textures not held here (written without them)", unseen ) : limen::stl::string() );
	}
	// whole-object operations on a mapped object: cut by a world plane (keep 1 or -1 keeps that side closed, 0 both), mirrored through one (keep: joined to
	// its image, 0 in place)
	// a boolean of two mapped objects (union, subtract, intersect: limen::polymesh::boolean); the second is consumed
	limen::stl::string mapBoolean( uint32_t a, uint32_t b, int op ) {
		const char* names[] = { "made one with", "less", "kept where it meets" };
		if ( op < 0 || op > 2 ) return "error: a boolean is a union, a subtract or an intersect";
		const auto result = ::mapEdit( [&]() -> limen::stl::string {
			auto* one = limen::geom::find( ::mapper.geom, a );
			const auto* two = limen::geom::find( ::mapper.geom, b );
			if ( !one || !two || a == b ) return FMT_FORMAT( "error: a boolean is of two of the map's objects ({} and {})", a, b );
			// the second in the first's space, its vertices and textures kept where they are in the world
			const auto wa = ::worldOfMapped( a ), wb = ::worldOfMapped( b );
			auto other = two->mesh;
			for ( auto& v : other.vertices ) if ( !v.gone ) v.position = ::localAt( wa, ::worldAt( wb, v.position ) );
			const auto back = limen::quaternion::inverse( wa.orientation );
			for ( auto& face : other.faces ) if ( !face.gone ) {
				auto& m = face.mapping;
				const auto u = limen::quaternion::rotate( wb.orientation, m.u ), v = limen::quaternion::rotate( wb.orientation, m.v );
				m.offset.x += limen::vector::dot( wa.position - wb.position, u ) / ( m.scale.x != 0 ? m.scale.x : 1.0f );
				m.offset.y += limen::vector::dot( wa.position - wb.position, v ) / ( m.scale.y != 0 ? m.scale.y : 1.0f );
				m.u = limen::quaternion::rotate( back, u ); m.v = limen::quaternion::rotate( back, v );
			}
			if ( !limen::polymesh::boolean( one->mesh, other, op ) ) return "error: those cannot be made one (their pieces would not join)";
			auto& objects = ::mapper.geom.objects;
			objects.erase( std::remove_if( objects.begin(), objects.end(), [&]( const pod::Geom::Object& o ) { return o.id == b; } ), objects.end() );
			if ( ::mapper.picked == a || ::mapper.picked == b ) ::mapper.chosen.clear();
			return FMT_FORMAT( "{} {} {} (taken into it)", a, names[op], b );
		} );
		if ( !result.starts_with( "error" ) ) { ::mapper.current = a; ::mapper.previous = 0; ::mapper.choosing = a; ::mapper.waited = 0; }
		return result;
	}
	uint32_t mapTarget() {
		if ( ::mapper.on && ::mapper.element && limen::geom::find( ::mapper.geom, ::mapper.picked ) ) return ::mapper.picked;
		auto* chosen = ::selection();
		return chosen ? ::mappedId( *chosen ) : 0;
	}
	// a plane's operation on object `id`, else the chosen one: clip (keep as limen::polymesh::clip), mirror (keep: its image added), or symmetry (the side `keep`
	// says kept and its image added: the other side made its mirror)
	limen::stl::string mapObjectOp( const limen::stl::string& op, const pod::Vector3f& point, const pod::Vector3f& normal, int keep, uint32_t id ) {
		if ( !id ) id = ::mapTarget();
		if ( !id ) return "error: no mapped object is chosen";
		return ::mapEdit( [&]() -> limen::stl::string {
			auto* object = limen::geom::find( ::mapper.geom, id );
			if ( !object ) return FMT_FORMAT( "error: the map has no object {}", id );
			const auto world = ::worldOfMapped( id );
			// the plane in object space: a normal transforms by the inverse scale
			const auto at = ::localAt( world, point );
			const auto way = limen::quaternion::rotate( limen::quaternion::inverse( world.orientation ), normal ) * world.scale;
			if ( op == "clip" ) {
				if ( !limen::polymesh::clip( object->mesh, at, way, keep ) ) return "error: it cannot be cut there";
				return keep ? FMT_FORMAT( "{} clipped", id ) : FMT_FORMAT( "{} cut", id );
			}
			if ( op == "mirror" ) {
				if ( !limen::polymesh::mirror( object->mesh, at, way, keep != 0 ) ) return "error: it cannot be mirrored there (clip it to one side first)";
				if ( id == ::mapper.picked ) ::mapper.chosen.clear();
				return FMT_FORMAT( "{} mirrored", id );
			}
			if ( op == "symmetry" ) {
				if ( !limen::polymesh::clip( object->mesh, at, way, keep ) || !limen::polymesh::mirror( object->mesh, at, way, true ) ) return "error: it cannot be mirrored there";
				if ( id == ::mapper.picked ) ::mapper.chosen.clear();
				return FMT_FORMAT( "{} mirrored", id );
			}
			return FMT_FORMAT( "error: {} is not done to objects", op );
		} );
	}
	// cuts a mapped object along an axis through its selected elements' centre, else its origin
	limen::stl::string mapCut( int axis ) {
		const uint32_t id = ::mapTarget();
		pod::Transform<> pivot;
		const pod::Vector3f point = id == ::mapper.picked && ::elementPivot( pivot ) ? pivot.position : ::worldOfMapped( id ).position;
		pod::Vector3f normal = { 0, 0, 0 };
		normal[axis] = 1;
		return ::mapObjectOp( "clip", point, normal, 0 );
	}
	limen::stl::string mapMirror( int axis ) {
		pod::Vector3f normal = { 0, 0, 0 };
		normal[axis] = 1;
		return ::mapObjectOp( "mirror", ::worldOfMapped( ::mapTarget() ).position, normal, 1 );
	}
	// Cut (X): the plane through the point under the mouse, on the grid, facing the tool's axis, on the mapped object there; a click cuts it along the
	// plane, Shift+click cuts away the far side, Ctrl+click makes the far side the near side's mirror
	bool mapCutTool( const pod::Vector2i& mouse, bool panel, bool press ) {
		using namespace limen::inputs::kbm::states;
		auto& cut = ::mapper.cut;
		const auto ray = ::rayAt( mouse );
		int32_t face = -1; float t = 0; pod::Vector3f normal = {};
		cut.id = panel ? 0 : ::mapRay( ray, face, t, normal );
		cut.hit = cut.id != 0;
		if ( !cut.hit ) return press && !panel; // a click beside the map is not a pick
		cut.at = ray.origin + ray.direction * t;
		cut.at[cut.axis] = std::round( cut.at[cut.axis] / ::mapper.step ) * ::mapper.step;
		if ( !press ) return true;
		pod::Vector3f facing = {};
		facing[cut.axis] = 1;
		const int near = limen::vector::dot( ray.origin - cut.at, facing ) >= 0 ? 1 : -1; // the side the eye is on
		const bool shift = LShift || RShift, ctrl = LControl || RControl;
		::saveStatus = ::mapObjectOp( ctrl ? "symmetry" : "clip", cut.at, facing, ctrl || shift ? near : 0, cut.id );
		return true;
	}
	// where the cut would go: the line its plane makes across the object's faces
	void drawCut() {
		const auto& cut = ::mapper.cut;
		if ( !::mapper.on || !cut.on || !cut.hit ) return;
		const auto* object = limen::geom::find( ::mapper.geom, cut.id );
		if ( !object ) return;
		const auto world = ::worldOfMapped( cut.id );
		const auto& mesh = object->mesh;
		const pod::Vector4f colour = { 1.0f, 0.6f, 0.1f, 1 };
		const float plane = cut.at[cut.axis];
		for ( size_t f = 0; f < mesh.faces.size(); ++f ) {
			if ( mesh.faces[f].gone ) continue;
			const auto loop = limen::polymesh::verticesOf( mesh, (int32_t) f );
			limen::stl::vector<pod::Vector3f> crossings;
			for ( size_t i = 0; i < loop.size(); ++i ) {
				const auto a = ::worldAt( world, mesh.vertices[loop[i]].position ), b = ::worldAt( world, mesh.vertices[loop[( i + 1 ) % loop.size()]].position );
				const float da = a[cut.axis] - plane, db = b[cut.axis] - plane;
				if ( ( da < 0.0f ) != ( db < 0.0f ) ) crossings.emplace_back( a + ( b - a ) * ( da / ( da - db ) ) );
			}
			for ( size_t i = 0; i + 1 < crossings.size(); i += 2 ) limen::debug::drawLine( crossings[i], crossings[i + 1], colour );
		}
		for ( int i = 0; i < 3; ++i ) if ( i != cut.axis ) { pod::Vector3f arm = {}; arm[i] = ::mapper.step * 0.5f; limen::debug::drawLine( cut.at - arm, cut.at + arm, colour ); }
	}
}
#endif
