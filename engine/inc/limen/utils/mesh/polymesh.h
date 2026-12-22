#pragma once

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/writer.h>
#include <limen/utils/memory/reader.h>

namespace pod {
	// a polygon mesh as a mapper edits it: n-gon faces over a half-edge topology (each edge two halves, a face's going round it counter-clockwise seen
	// from outside, an open side's halves of no face); an element is an index into its list, -1 none; what is removed is `gone` until it is compacted
	struct LIMEN_API PolyMesh {
		// a face's texture, as Hammer's: uv = ( p·u / scale.x + offset.x, p·v / scale.y + offset.y ), p in the mesh's own space, scale in metres a repeat
		struct Mapping {
			pod::Vector3f u = { 1, 0, 0 };
			pod::Vector3f v = { 0, 0, 1 };
			pod::Vector2f offset = { 0, 0 };
			pod::Vector2f scale = { 1, 1 };
		};
		enum Smooth : uint8_t { DEFAULT = 0, HARD = 1, SOFT = 2 }; // an edge: by the mesh's `smoothing` angle, or always / never a crease

		struct Vertex {
			pod::Vector3f position = {};
			int32_t edge = -1; // a half going out of it (an open side's where it has one), -1 alone
			float paint = 0; // how far toward its faces' blend textures it is painted (0 to 1: drawn as its vertices' alpha)
			bool gone = false;
		};
		struct HalfEdge {
			int32_t vertex = -1; // the one it goes to (its opposite is its index ^ 1)
			int32_t next = -1, prev = -1; // round its face, or along its open side
			int32_t face = -1; // -1 an open side's
		};
		struct Edge {
			Smooth smooth = DEFAULT;
			bool gone = false;
		};
		struct Face {
			int32_t edge = -1; // one of its halves
			int32_t material = -1; // into `materials`, -1 none
			Mapping mapping;
			bool gone = false;
		};

		limen::stl::vector<Vertex> vertices;
		limen::stl::vector<HalfEdge> halves; // two an edge: edge e's are 2e and 2e+1
		limen::stl::vector<Edge> edges;
		limen::stl::vector<Face> faces;
		limen::stl::vector<limen::stl::string> materials;
		float smoothing = 0; // degrees: faces less than this apart meet smoothly across a DEFAULT edge (0: every face is flat)

		// as it is drawn: each face cut into triangles, each corner its own vertex (its face's uv, its normal as the edges round it say)
		struct Triangles {
			struct Vertex { pod::Vector3f position = {}, normal = {}; pod::Vector2f uv = {}; float paint = 0; };
			struct Part { int32_t material = -1; uint32_t first = 0, count = 0; }; // a material's indices
			limen::stl::vector<Vertex> vertices;
			limen::stl::vector<uint32_t> indices; // three a triangle, a material's together (in its parts' order)
			limen::stl::vector<Part> parts;
			limen::stl::vector<int32_t> faces; // each triangle's face
		};
	};
}

namespace limen {
	namespace polymesh {
		// (its topology)
		inline int32_t opposite( int32_t half ) { return half ^ 1; }
		inline int32_t edgeOf( int32_t half ) { return half >> 1; }
		int32_t LIMEN_API from( const pod::PolyMesh& mesh, int32_t half );
		int32_t LIMEN_API to( const pod::PolyMesh& mesh, int32_t half );
		bool LIMEN_API open( const pod::PolyMesh& mesh, int32_t half ); // of no face
		bool LIMEN_API onEdge( const pod::PolyMesh& mesh, int32_t vertex ); // alone, or on an open side
		int32_t LIMEN_API find( const pod::PolyMesh& mesh, int32_t a, int32_t b ); // the half from a to b, -1 none
		limen::stl::vector<int32_t> LIMEN_API halvesOf( const pod::PolyMesh& mesh, int32_t face ); // round it, from its `edge`
		limen::stl::vector<int32_t> LIMEN_API verticesOf( const pod::PolyMesh& mesh, int32_t face ); // round it: each of its halves' `vertex`
		limen::stl::vector<int32_t> LIMEN_API outgoing( const pod::PolyMesh& mesh, int32_t vertex ); // the halves out of it, round it
		size_t LIMEN_API count( const pod::PolyMesh& mesh, int32_t& vertices, int32_t& edges, int32_t& faces ); // what is not gone (returns the open halves)

		// (making and removing)
		int32_t LIMEN_API addVertex( pod::PolyMesh& mesh, const pod::Vector3f& position );
		// a face round `vertices` (counter-clockwise seen from outside), its mapping the world's (`mappingOf`): -1 when it cannot be, the mesh as it was
		// (fewer than three, one twice, an edge it would share that already has a face that way, a vertex between faces with no open side)
		int32_t LIMEN_API addFace( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& vertices, int32_t material = -1 );
		void LIMEN_API removeFace( pod::PolyMesh& mesh, int32_t face, bool keepVertices = false ); // and its edges no other face has
		void LIMEN_API removeVertex( pod::PolyMesh& mesh, int32_t vertex ); // and its faces
		void LIMEN_API compact( pod::PolyMesh& mesh ); // what is gone taken out, the rest renumbered in order
		void LIMEN_API flip( pod::PolyMesh& mesh ); // every face turned the other way (a box seen from inside: a room), as compacted
		int32_t LIMEN_API material( pod::PolyMesh& mesh, const limen::stl::string& name ); // its index, added if new

		// (shapes: added to the mesh, their faces returned)
		limen::stl::vector<int32_t> LIMEN_API box( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, int32_t material = -1 );
		// a flat outline (either way round) swept by `extent`: its two caps and a side an edge of it
		limen::stl::vector<int32_t> LIMEN_API prism( pod::PolyMesh& mesh, const limen::stl::vector<pod::Vector3f>& outline, const pod::Vector3f& extent, int32_t material = -1 );
		limen::stl::vector<int32_t> LIMEN_API cylinder( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, uint32_t sides = 16, int32_t material = -1 ); // upright, in the box
		limen::stl::vector<int32_t> LIMEN_API wedge( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, int32_t material = -1 ); // rising to -z
		limen::stl::vector<int32_t> LIMEN_API stairs( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, uint32_t steps = 4, int32_t material = -1 ); // rising to -z
		// walls along a path on the ground (its points' y the floor's), `thickness` across it (the path their middle, mitred where they turn), `height` up; a
		// closed path's go round, an open one's are capped at its ends
		limen::stl::vector<int32_t> LIMEN_API walls( pod::PolyMesh& mesh, const limen::stl::vector<pod::Vector3f>& path, bool closed, float thickness, float height, int32_t material = -1 );

		// (operations: each all or nothing, the mesh as it was when it cannot be done (false or -1); what of its faces there was kept, their material and mapping,
		// their edges' smoothing)
		// faces moved out by `offset` as one region, walled to where they were by a face each edge of its rim: false when it cannot be; `added` its new walls
		bool LIMEN_API extrude( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, const pod::Vector3f& offset, limen::stl::vector<int32_t>* added = NULL );
		// vertices merged into one at their middle (a face left with fewer than three corners goes): the one, -1 when it cannot be
		int32_t LIMEN_API merge( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& vertices );
		int32_t LIMEN_API collapse( pod::PolyMesh& mesh, int32_t edge ); // its ends merged
		int32_t LIMEN_API split( pod::PolyMesh& mesh, int32_t edge, float t = 0.5f ); // a vertex put along it, in its faces too: the vertex
		bool LIMEN_API connect( pod::PolyMesh& mesh, int32_t a, int32_t b ); // a face that has both cut in two by an edge between them (not already one)
		bool LIMEN_API dissolve( pod::PolyMesh& mesh, int32_t edge ); // its two faces joined into one
		// two faces joined into one across the edges they share (one run of them, the vertices inside it of no other edge: they go); `a`'s material and texture
		bool LIMEN_API combine( pod::PolyMesh& mesh, int32_t a, int32_t b );
		// cut by a plane (through `point`, facing `normal`): each face across it cut along it; keep 1 or -1, the side the normal faces or the other kept and the
		// opening there closed by a face each loop of it (cap), 0 both, cut only
		bool LIMEN_API clip( pod::PolyMesh& mesh, const pod::Vector3f& point, const pod::Vector3f& normal, int keep = 0, bool cap = true );
		// each face shrunk into itself by `amount` metres (its corners along their sides' inward offsets), a ring of faces round it in its plane; `added` those
		bool LIMEN_API inset( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, float amount, limen::stl::vector<int32_t>* added = NULL );
		// edges cut off by a face `width` metres along each of the faces beside them (a chamfer): each end of three edges and of no other edge chosen; `added` the chamfers
		bool LIMEN_API bevel( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& edges, float width, limen::stl::vector<int32_t>* added = NULL );
		// two faces of as many corners taken out and joined by a face each side (a tunnel through, or a bridge between), their corners paired the nearest way
		bool LIMEN_API bridge( pod::PolyMesh& mesh, int32_t a, int32_t b, limen::stl::vector<int32_t>* added = NULL );
		// faces of an open surface turned into a solid `amount` metres thick: a copy of them behind (along their corners' normals, turned the other way), walls round
		// their rim (each edge of it open)
		bool LIMEN_API thicken( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, float amount, limen::stl::vector<int32_t>* added = NULL );
		// mirrored through a plane: in place (keep: false), or its mirror image added to it (keep: true), joined where it meets the plane (its faces on the
		// plane go, its vertices there are each one with their image)
		bool LIMEN_API mirror( pod::PolyMesh& mesh, const pod::Vector3f& point, const pod::Vector3f& normal, bool keep = true );
		// a solid combined with another (in its space): 0 their union, 1 it less the other, 2 what both are of; the faces kept are cut where they meet, joined
		// again where what is left of one lies flat with another of the same material and texture (a face with a hole stays in pieces)
		enum Boolean : int { UNION = 0, SUBTRACT = 1, INTERSECT = 2 };
		bool LIMEN_API boolean( pod::PolyMesh& mesh, const pod::PolyMesh& other, int op );
		// faces lying flat together, of one material and texture, joined into one, and corners along a straight side taken out: what a boolean or a conversion leaves in
		// pieces (as compacted)
		void LIMEN_API joinFlat( pod::PolyMesh& mesh );
		// triangles turned into a mesh (a model's: three corners each in `positions`, their texture coordinates in `uvs`, a material each): corners as near as can be told
		// apart merged, each triangle a face mapped by its UVs (the plane's mapping that gives its corners theirs), then joined where they lie flat together
		// (joinFlat); how many could not become a face (none of an area, or an edge a third would share): those are left out
		size_t LIMEN_API fromTriangles( pod::PolyMesh& mesh, const limen::stl::vector<pod::Vector3f>& positions, const limen::stl::vector<pod::Vector2f>& uvs, const limen::stl::vector<int32_t>& materials );
		// four-sided faces cut into a grid of `u` by `v` (u along each one's first edge); `pieces` the grid's faces
		bool LIMEN_API quadSlice( pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces, uint32_t u, uint32_t v, limen::stl::vector<int32_t>* pieces = NULL );
		// (selections)
		limen::stl::vector<int32_t> LIMEN_API loop( const pod::PolyMesh& mesh, int32_t edge ); // its edge loop: on through each four-edged vertex, straight across
		limen::stl::vector<int32_t> LIMEN_API ring( const pod::PolyMesh& mesh, int32_t edge ); // its edge ring: across each four-sided face to the opposite edge
		limen::stl::vector<int32_t> LIMEN_API grow( const pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces ); // and the faces sharing an edge with them
		limen::stl::vector<int32_t> LIMEN_API shrink( const pod::PolyMesh& mesh, const limen::stl::vector<int32_t>& faces ); // less those with an edge on another

		// (its shape)
		pod::Vector3f LIMEN_API normal( const pod::PolyMesh& mesh, int32_t face ); // unit, -0 for no area (Newell's: right for a face not quite flat)
		pod::Vector3f LIMEN_API center( const pod::PolyMesh& mesh, int32_t face ); // of its corners
		float LIMEN_API area( const pod::PolyMesh& mesh, int32_t face );
		bool LIMEN_API smooth( const pod::PolyMesh& mesh, int32_t half ); // its faces meet smoothly across it
		pod::PolyMesh::Mapping LIMEN_API mappingOf( const pod::Vector3f& normal ); // the world's, as Hammer's: by the axis it faces most, v down a wall
		pod::Vector2f LIMEN_API uvOf( const pod::PolyMesh::Mapping& mapping, const pod::Vector3f& position );

		// (its faces' textures)
		// a face's texture put against its edges: once over it (FIT), or its left, right, top or bottom edge at the face's, or its middle at the face's middle
		enum Justify : int { FIT = 0, LEFT = 1, RIGHT = 2, TOP = 3, BOTTOM = 4, CENTER = 5 };
		bool LIMEN_API justify( pod::PolyMesh& mesh, int32_t face, int how );
		// a face's texture along the face (u its first edge's way, v across it, as a wall's goes down), as big as it was, its first corner at the texture's origin
		bool LIMEN_API alignToFace( pod::PolyMesh& mesh, int32_t face );
		// `to`'s texture `from`'s carried on across the edge they share (folded round it: the same along the edge, on as it goes)
		bool LIMEN_API wrap( pod::PolyMesh& mesh, int32_t from, int32_t to );
		void LIMEN_API turn( pod::PolyMesh::Mapping& mapping, const pod::Vector3f& normal, float degrees ); // its axes turned about a face's normal
		// the face a ray meets first from in front of it (from `origin` along `direction`, the mesh's own space), -1 none; `distance` how far, in `direction`s
		int32_t LIMEN_API pick( const pod::PolyMesh& mesh, const pod::Vector3f& origin, const pod::Vector3f& direction, float* distance = NULL );

		// as it is drawn (concave faces cut by their ears)
		void LIMEN_API triangulate( const pod::PolyMesh& mesh, pod::PolyMesh::Triangles& out );
		// what is wrong with it, empty if nothing: its links (each a bug in what built it), then faces of no area or not flat by more than `flatness` metres
		limen::stl::vector<limen::stl::string> LIMEN_API validate( const pod::PolyMesh& mesh, float flatness = 1.0e-3f );

		// (on disk: its vertices, faces round them, what its edges say; read back to the same vertices and faces in the same order, gone ones left out)
		// its bytes: what is written and read
		void LIMEN_API toStream( const pod::PolyMesh& mesh, limen::stl::writer& writer );
		bool LIMEN_API fromStream( limen::stl::reader& reader, pod::PolyMesh& mesh );
		// as JSON, to edit by hand: the same as its bytes
		ext::json::Value LIMEN_API encode( const pod::PolyMesh& mesh );
		bool LIMEN_API decode( const ext::json::Value& json, pod::PolyMesh& mesh );
	}
}
