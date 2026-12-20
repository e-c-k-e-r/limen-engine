#pragma once

#include <uf/utils/math/vector.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/math/quant.h>
#include <uf/utils/math/shapes.h>
#include <uf/utils/mesh/bvh.h>
#include <type_traits>
#include <uf/utils/string/hash.h>

#include <functional>
#include <type_traits>
#include <uf/utils/memory/unordered_map.h>

#include <uf/spec/renderer/namespace.h>

namespace uf {
	namespace renderer {
	// (32-bit for GLdc's and the PVR's: what the engine builds at run time inserts 32-bit lists; a scene's meshes are narrowed when minified, uf::Mesh::narrowIndices)
	#if UF_ENV_DREAMCAST && !UF_USE_OPENGL_GLDC && !UF_USE_PVR
		typedef uint16_t index_t;
	#else
		typedef uint32_t index_t;
	#endif
		struct UF_API AttributeDescriptor {
			// essential for vertex input
			size_t offset = 0;
			size_t size = 0;
			enums::Format::type_t format = enums::Format::UNDEFINED;
			// not as essential
			uf::stl::string name = "";
			enums::Type::type_t type = 0;
			size_t components = 0;
			// a quantized attribute's integers as what they stand for: each component q * scale + offset; one kept once for all that have it (intern), as
			// every mesh and draw holds a dozen of these per input; none for any other
			struct Quantization { pod::Vector4f scale = { 1, 1, 1, 1 }, offset = {}; };
			const Quantization* quantization = NULL;
			bool quantized() const { return quantization != NULL; }
			static const Quantization* intern( const Quantization& );
			// how its components make what it stands for: as they are, or a unit vector folded onto an octahedron (two signed normalized components: a normal)
			enum class Encoding : uint8_t { PLAIN, OCTAHEDRAL };
			Encoding encoding = Encoding::PLAIN;
			
			bool operator==( const AttributeDescriptor& right ) const { return name == right.name;
			/*
				offset == right.offset && 
				size == right.size && 
				format == right.format &&
				name == right.name &&
				type == right.type && 
				components == right.components;
			*/
			}
			bool operator!=( const AttributeDescriptor& right ) const { return !(*this == right); };
		};
	}
}
namespace ext {
	namespace vulkan {
		using uf::renderer::index_t;
		using uf::renderer::AttributeDescriptor;
	}
	namespace opengl {
		using uf::renderer::index_t;
		using uf::renderer::AttributeDescriptor;
	}
}

namespace pod {
	// stores information for a draw call
	// used for GPU-driven indirection
	// to-do: probably repurpose auxID and materialIDs
	struct UF_API DrawCommand {
		alignas(4) uint32_t indices = 0; // triangle count
		alignas(4) uint32_t instances = 0; // instance count
		alignas(4) uint32_t indexID = 0; // starting triangle position
		alignas(4) uint32_t vertexID = 0; // starting vertex position
		alignas(4) uint32_t instanceID = 0; // starting instance position
		// extra data for padding
		alignas(4) uint32_t auxID = 0; // used for storing which grid this belongs to when slicing, otherwise unused
		alignas(4) uint32_t total = 0;
		alignas(4) uint32_t vertices = 0; // stores vertex count, should be unused
	};
	// the shaders read these as laid out, the culling pass writes `instances`, see DrawCommand in common/structs.slangh
	static_assert( sizeof(DrawCommand) == 32 && offsetof(DrawCommand, instances) == 4 && offsetof(DrawCommand, instanceID) == 16 && offsetof(DrawCommand, total) == 24 && offsetof(DrawCommand, vertices) == 28, "the draw command is read by shaders" );

	// stores index offsets for LODs
	struct UF_API LODMetadata {
		struct Level {
			alignas(4) uint32_t indices = 0;
			alignas(4) uint32_t indexID = 0;
			alignas(4) uint32_t vertexID = 0;
			alignas(4) uint32_t vertices = 0;
		} levels[4];
	};

	// stores information about how to transform a draw call
	// to-do: clean up this mess
	struct UF_API Instance {
		alignas(4) uint32_t materialID = 0; // index for material information
		alignas(4) uint32_t primitiveID = 0; // index to reference the primitive(?)
		alignas(4) uint32_t meshID = 0; // unused
		alignas(4) uint32_t objectID = 0; // index for the object buffer

		alignas(4)  int32_t jointID = -1; // offset for skins(?)
		alignas(4)  int32_t lightmapID = -1; // index for lightmap to use
		alignas(4)  int32_t cubemapID = -1; // index for cubemap to use
		alignas(4) uint32_t auxID = 0; // index for which grid this belonged to (which is then used to deduce lightmap ID)

		// AABB for this primitive
		// should be for the specific draw call itself, rather than the mesh(let) entirely
		struct Bounds {
			pod::Vector3f min = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
			alignas(4) float padding1;
			pod::Vector3f max = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
			alignas(4) float padding2;
			pod::Vector3f center = { 0, 0, 0 };
			alignas(4) float padding3;
			pod::Vector3f extent = { 0, 0, 0 };
			alignas(4) float padding4;
		} bounds;

		// stores "pointers" on the GPU side for buffer locations, used for RT / recalculating barycentrics
		struct UF_API Addresses {
			alignas(8) uint64_t vertex{};
			alignas(8) uint64_t index{};
			
			alignas(8) uint64_t indirect{};
			alignas(4) uint32_t drawID{};
			alignas(4) uint32_t padding0{};
			
			alignas(8) uint64_t position{};
			alignas(8) uint64_t uv{};

			alignas(8) uint64_t color{};
			alignas(8) uint64_t st{};

			alignas(8) uint64_t normal{};
			alignas(8) uint64_t tangent{};

			alignas(8) uint64_t joints{};
			alignas(8) uint64_t weights{};
		};

		struct UF_API Object {
			pod::Matrix4f model;
			pod::Matrix4f previous;

			pod::Vector4f color = { 1, 1, 1, 1 };
		#if !UF_ENV_DREAMCAST
			// ambient light of the object's place as a cube of colours (+x -x +y -y +z -z, world axes), w 1 if any
			pod::Vector4f ambient[6] = {};
			alignas(16) uint32_t sky = 0;
			uint32_t fogColor = 0;
			float fogStart = 0, fogEnd = 0;
		#else
			uint32_t ambient[6] = {}; // (the same as RGBE, uf::quant's: none when all are 0; read by the CPU, not a shader. uf::graph::ambientOf reads either)
		#endif
		};
	//	Addresses addresses = {};
	};


	struct Primitive {
		pod::DrawCommand drawCommand;
		pod::Instance instance;
		pod::LODMetadata lod;
		pod::Instance::Addresses addresses;
	};
}

namespace uf {
	namespace mesh {
		// how a mesh's indices make its triangles: three each, or strips (a triangle at each index but a strip's last two, of it and the two after it, every
		// other one turned; a strip starts at an even place, and an index of all ones ends one: so a triangle is found by its place alone)
		enum class Topology : uint8_t { TRIANGLES, STRIP };
	}
	struct UF_API Mesh {
	public:
		typedef uf::stl::vector<uint8_t> buffer_t;
		struct Attribute {
			uf::renderer::AttributeDescriptor descriptor;
			 int32_t buffer = -1;
			size_t offset = 0;

			size_t stride = 0;
			size_t length = 0;
		//	void* pointer = NULL;
			uint8_t* pointer = NULL;
		};
		struct Input {
			uf::stl::static_vector<Attribute> attributes;
			size_t count = 0; // how many elements is the input using
			size_t first = 0; // base index to start from
			size_t size = 0; // size of one element in the input's buffer
			size_t offset = 0; // bytes to offset from within the associated buffer
		} vertex, index, instance, indirect;

		struct AttributeView {
			Attribute attribute;

			const void* data(size_t first = 0) const {
				if ( !valid() ) return NULL;
				return static_cast<const uint8_t*>(attribute.pointer) + attribute.stride * first;
			}

			template<typename T>
			const T* get(size_t first = 0) const {
				return reinterpret_cast<const T*>(data(first));
			}

			bool valid() const { return attribute.pointer != NULL; }
			size_t stride() const { return attribute.stride; }
			size_t components() const { return attribute.descriptor.components; }
			uf::renderer::enums::Type::type_t type() const { return attribute.descriptor.type; }
		};

		struct View {
			uf::Mesh::Input vertex;
			uf::Mesh::Input index;
			int32_t indirectIndex = -1;
			uf::mesh::Topology topology = uf::mesh::Topology::TRIANGLES;

			uf::stl::static_vector<uf::Mesh::AttributeView> attributes;

			bool has( const uf::stl::string& name ) const {
				for ( const auto& attrView : attributes ) {
					if ( attrView.attribute.descriptor.name == name ) return true;
				}
				return false;
			}

			const AttributeView& operator[]( const uf::stl::string& name ) const {
				for ( const auto& attrView : attributes ) {
					if ( attrView.attribute.descriptor.name == name ) return attrView;
				}
				UF_EXCEPTION("invalid view name: {}", name);
			}
		};
		typedef uf::stl::vector<uf::Mesh::View> views_t;

		struct State {
			const uint8_t* pointer = nullptr;
			size_t size = 0;
		};

		uf::stl::vector<buffer_t> buffers;
		uf::mesh::Topology topology = uf::mesh::Topology::TRIANGLES;

		// mega cringe, but i'd like to have a way to cache it
		uf::stl::vector<uf::Mesh::View> buffer_views;
		// more cringe, but it helps avoid unneeded descriptor updates
		uf::stl::vector<State> buffer_state;
	protected:
		void _destroy( uf::Mesh::Input& input );
		void _bind();
		void _updateDescriptor( uf::Mesh::Input& input );
		void _updateViews();
		void _updateViewPointers();
		uf::Mesh::Attribute _remapAttribute( const uf::Mesh::Input& input, const uf::Mesh::Attribute& attribute, size_t i = 0 ) const;

		bool _hasV( const uf::Mesh::Input& input, const uf::stl::vector<uf::renderer::AttributeDescriptor>& descriptors ) const;
		bool _hasV( const uf::Mesh::Input& input, const uf::Mesh::Input& src ) const;
		void _bindV( uf::Mesh::Input& input, const uf::stl::vector<uf::renderer::AttributeDescriptor>& descriptors );
		void _resizeVs( uf::Mesh::Input& input, size_t count );
		void _reserveVs( uf::Mesh::Input& input, size_t count );
		void _insertV( uf::Mesh::Input& input, const void* data );
		void _insertVs( uf::Mesh::Input& input, const void* data, size_t size );
		void _insertVs( uf::Mesh::Input& input, const uf::Mesh& mesh, const uf::Mesh::Input& srcInput );
		
		template<typename T> inline bool _hasV( const uf::Mesh::Input& input ) const { return _hasV( input, T::descriptor ); }
		template<typename T> inline void _bindV( uf::Mesh::Input& input ) { return _bindV( input, T::descriptor ); }
		template<typename T> inline void _insertV( uf::Mesh::Input& input, const T& vertex ) { return _insertV( input, (const void*) &vertex ); }
		template<typename T> inline void _insertVs( uf::Mesh::Input& input, const uf::stl::vector<T>& vs ) { return _insertVs( input, (const void*) vs.data(), vs.size() ); }

		void _bindI( uf::Mesh::Input& input, size_t size, uf::renderer::enums::Type::type_t type, size_t count = 1 );
		void _reserveIs( uf::Mesh::Input& input, size_t count, size_t i = 0 );
		void _resizeIs( uf::Mesh::Input& input, size_t count, size_t i = 0 );
		void _insertI( uf::Mesh::Input& input, const void* data, size_t i );
		void _insertIs( uf::Mesh::Input& input, const void* data, size_t size, size_t i );
		void _insertIs( uf::Mesh::Input& input, const uf::Mesh& mesh, const uf::Mesh::Input& srcInput );
		
		template<typename U> inline void _bindI( uf::Mesh::Input& input, size_t indices = 1 ) { return _bindI( input, sizeof(U), uf::renderer::typeToEnum<U>(), indices ); }
		template<typename U> inline void _insertI( uf::Mesh::Input& input, U index, size_t i = 0 ) { return _insertI( input, (const void*) &index, i ); }
		template<typename U> inline void _insertIs( uf::Mesh::Input& input, const uf::stl::vector<U>& is, size_t i = 0 ) { return _insertIs( input, (const void*) is.data(), is.size(), i ); }
	public:
		Mesh() = default;
		Mesh( const Mesh& m ) { copy( m ); }
		Mesh& operator=( const Mesh& m ) { return copy( m ); }
		Mesh( Mesh&& ) noexcept = default;
		Mesh& operator=( Mesh&& ) noexcept = default;

		void initialize();
		void destroy();

		uf::Mesh& copy( const uf::Mesh& );
		uf::Mesh copy() const;
		uf::Mesh alias() const;
		uf::Mesh expand();
		void interleave();
		void prune( const uf::stl::vector<uf::stl::string>& keep );
		// these float attributes as 16-bit integers over each of their components' range in the mesh (what they stand for: their descriptors' quantization)
		void quantize( const uf::stl::vector<uf::stl::string>& names );
		// a skin's weights as bytes (each vertex's summing to 255) and its joints as bytes when there are no more than 256
		void quantizeSkin();
		// a unit vector attribute (a normal) as two signed bytes, folded onto an octahedron
		void octahedral( const uf::stl::string& name );
		// its indices 16-bit when they fit (an end of strips too: all ones)
		void narrowIndices();
		// what a renderer that draws minified meshes reads (caps().minified): only what it draws by (positions, UVs, STs, colours, a skin's joints and
		// weights; normals when asked, octahedral: what is lit by them instead of its geometry's), quantized, its indices narrowed, interleaved
		struct Minify { bool normals = false; };
		void minify( const Minify& options );
		void minify() { minify( Minify() ); } // (a nested type's defaults are not known in a default argument)

		void updateDescriptor();
		// after a change of its attributes (their kind, their buffers), not only of their data: its views rebuilt
		void relayout();
		
		void bind( const uf::Mesh& );
		void insert( const uf::Mesh& );
		
		void generateIndices();
		void generateIndirect();

		// API hell
		template<typename T> inline void compile( const uf::stl::vector<T>& meshlets, uf::stl::vector<pod::Primitive>& primitives );
		template<typename K, typename V> inline void compile( const uf::stl::unordered_map<K, V>& meshlets, uf::stl::vector<pod::Primitive>& primitives );
		template<typename T> inline uf::stl::vector<pod::Primitive> compile( const uf::stl::vector<T>& meshlets );
		template<typename K, typename V> inline uf::stl::vector<pod::Primitive> compile( const uf::stl::unordered_map<K, V>& meshlets );

		buffer_t& getBuffer( const uf::Mesh::Input&, size_t = 0 );
		buffer_t& getBuffer( const uf::Mesh::Input&, const uf::Mesh::Attribute& );
		
		const buffer_t& getBuffer( const uf::Mesh::Input&, size_t = 0 ) const;
		const buffer_t& getBuffer( const uf::Mesh::Input&, const uf::Mesh::Attribute& ) const;

		void clearAttribute( uf::Mesh::Input&, const uf::Mesh::Attribute& );
		void clearAttribute( uf::Mesh::Input&, size_t );
		void clear();

		uf::Mesh::Input remapInput( const uf::Mesh::Input&, size_t = 0, size_t = 0 ) const;
		uf::Mesh::Input remapVertexInput( size_t i = 0, size_t = 0 ) const;
		uf::Mesh::Input remapIndexInput( size_t i = 0, size_t = 0 ) const;

		uf::Mesh::View makeView( const uf::stl::vector<uf::stl::string>& wanted = {}, size_t index = 0 ) const;
		uf::Mesh::View makeView( size_t commandIndex, const uf::stl::vector<uf::stl::string>& wanted = {}, size_t index = 0 ) const;
		uf::stl::vector<uf::Mesh::View> makeViews( const uf::stl::vector<uf::stl::string>& wanted = {}, size_t index = 0 ) const;

		inline bool hasVertex( const uf::stl::vector<uf::renderer::AttributeDescriptor>& descriptors ) const { return _hasV( vertex, descriptors ); }
		inline bool hasVertex( const uf::Mesh& mesh ) const { return _hasV( vertex, mesh.vertex ); }
		inline void bindVertex( const uf::stl::vector<uf::renderer::AttributeDescriptor>& descriptors ) { return _bindV( vertex, descriptors ); }
		inline void resizeVertices( size_t count ) { return _resizeVs( vertex, count ); }
		inline void reserveVertices( size_t count ) { return _reserveVs( vertex, count ); }
		inline void insertVertex( const void* data ) { return _insertV( vertex, data ); }
		inline void insertVertices( const void* data, size_t size ) { return _insertVs( vertex, data, size ); }
		inline void insertVertices( const uf::Mesh& mesh ) { return _insertVs( vertex, mesh, mesh.vertex ); }
		inline void updateVertexDescriptor() { return _updateDescriptor( vertex ); }
		inline uf::Mesh::Attribute remapVertexAttribute( const uf::Mesh::Attribute& attribute, size_t i = 0 ) const { return _remapAttribute( vertex, attribute, i ); }

		template<typename T> inline bool hasVertex() const { return _hasV( vertex, T::descriptor ); }
		template<typename T> inline void bindVertex() { return _bindV( vertex, T::descriptor ); }
		template<typename T> requires ( !std::is_pointer_v<T> ) inline void insertVertex( const T& v ) { return _insertV( vertex, (const void*) &v ); }
		template<typename T> inline void insertVertices( const uf::stl::vector<T>& vertices ) { return _insertVs( vertex, (const void*) vertices.data(), vertices.size() ); }

		inline void bindIndex( size_t size, uf::renderer::enums::Type::type_t type, size_t count = 1 ) { return _bindI( index, size, type, count ); }
		inline void reserveIndices( size_t count, size_t i = 0 ) { return _reserveIs( index, count, i ); }
		inline void resizeIndices( size_t count, size_t i = 0 ) { return _resizeIs( index, count, i ); }
		inline void insertIndex( const void* data, size_t i = 0 ) { return _insertI( index, data, i ); }
		inline void insertIndices( const void* data, size_t size, size_t i = 0 ) { return _insertIs( index, data, size, i ); }
		inline void insertIndices( const uf::Mesh& mesh ) { return _insertIs( index, mesh, mesh.index ); }
		inline void updateIndexDescriptor() { return _updateDescriptor( index ); }
		inline uf::Mesh::Attribute remapIndexAttribute( const uf::Mesh::Attribute& attribute, size_t i = 0 ) const { return _remapAttribute( index, attribute, i ); }

		template<typename U> inline void bindIndex( size_t count = 1 ) { return _bindI( index, sizeof(U), uf::renderer::typeToEnum<U>(), count ); }
		template<typename U> requires ( !std::is_pointer_v<U> ) inline void insertIndex( U I, size_t i = 0 ) { return _insertI( index, (const void*) &I, i ); }
		template<typename U> inline void insertIndices( const uf::stl::vector<U>& indices, size_t i = 0 ) { return _insertIs( index, (const void*) indices.data(), indices.size(), i ); }

		inline bool hasInstance( const uf::stl::vector<uf::renderer::AttributeDescriptor>& descriptors ) const { return _hasV( instance, descriptors ); }
		inline bool hasInstance( const uf::Mesh& mesh ) const { return _hasV( instance, mesh.instance ); }
		inline void bindInstance( const uf::stl::vector<uf::renderer::AttributeDescriptor>& descriptors ) { return _bindV( instance, descriptors ); }
		inline void resizeInstances( size_t count ) { return _resizeVs( instance, count ); }
		inline void reserveInstances( size_t count ) { return _reserveVs( instance, count ); }
		inline void insertInstance( const void* data ) { return _insertV( instance, data ); }
		inline void insertInstances( const void* data, size_t size ) { return _insertVs( instance, data, size ); }
		inline void insertInstances( const uf::Mesh& mesh ) { return _insertVs( instance, mesh, mesh.instance ); }
		inline void updateInstanceDescriptor() { return _updateDescriptor( instance ); }

		template<typename T> inline bool hasInstance() const { return _hasV( instance, T::descriptor ); }
		template<typename T> inline void bindInstance() { return _bindV( instance, T::descriptor ); }
		template<typename T> requires ( !std::is_pointer_v<T> ) inline void insertInstance( const T& v ) { return _insertV( instance, (const void*) &v ); }
		template<typename T> inline void insertInstances( const uf::stl::vector<T>& instances ) { return _insertVs( instance, (const void*) instances.data(), instances.size() ); }

		inline void bindIndirect( size_t size, uf::renderer::enums::Type::type_t type, size_t count = 1 ) { return _bindI( indirect, size, type, count ); }
		inline void reserveIndirects( size_t count, size_t i = 0 ) { return _reserveIs( indirect, count, i ); }
		inline void resizeIndirects( size_t count, size_t i = 0 ) { return _resizeIs( indirect, count, i ); }
		inline void insertIndirect( const void* data, size_t i = 0 ) { return _insertI( indirect, data, i ); }
		inline void insertIndirects( const void* data, size_t size, size_t i = 0 ) { return _insertIs( indirect, data, size, i ); }
		inline void insertIndirects( const uf::Mesh& mesh ) { return _insertIs( indirect, mesh, mesh.indirect ); }
		inline void updateIndirectDescriptor() { return _updateDescriptor( indirect ); }

		template<typename U> inline void bindIndirect( size_t i = 1 ) { return _bindI( indirect, sizeof(U), uf::renderer::typeToEnum<U>(), i ); }
		template<typename U> requires ( !std::is_pointer_v<U> ) inline void insertIndirect( U v, size_t i = 0 ) { return _insertI( indirect, (const void*) &v, i ); }
		template<typename U> inline void insertIndirects( const uf::stl::vector<U>& indirects, size_t i = 0 ) { return _insertIs( indirect, (const void*) indirects.data(), indirects.size(), i ); }

		template<typename T, typename U = uf::renderer::index_t>
		void bind( size_t indices = 1 ) {
			bindVertex<T>();
			bindIndex<U>( indices );
			_bind();
		}

		template<typename From, typename To>
		void convert() {
			auto fromEnum = uf::renderer::typeToEnum<From>();
			auto toEnum = uf::renderer::typeToEnum<To>();
			if ( toEnum == fromEnum ) return;

			for ( auto& attribute : this->vertex.attributes ) {
				if ( attribute.descriptor.type == toEnum ) continue;
				if ( attribute.descriptor.type != fromEnum ) continue;

				size_t elements = this->vertex.count * attribute.descriptor.components;
				size_t bytes = elements * sizeof(To);
				
				auto& srcBuffer = this->buffers[attribute.buffer];

				if ( srcBuffer.empty() ) continue;

				uf::stl::vector<uint8_t> dstBuffer( bytes );

				From* srcPtr = (From*) (srcBuffer.data());
				To* dstPtr = (To*) (dstBuffer.data());
				
				if ( toEnum == uf::renderer::enums::Type::USHORT ) {
					for ( size_t i = 0; i < elements; ++i ) dstPtr[i] = (To) uf::quant::quantize_f32u16(srcPtr[i]);
				} else if ( fromEnum == uf::renderer::enums::Type::USHORT ) {
					for ( size_t i = 0; i < elements; ++i ) dstPtr[i] = (To) uf::quant::dequantize_u16f32(srcPtr[i]);
				} else {
					for ( size_t i = 0; i < elements; ++i ) dstPtr[i] = (To) srcPtr[i];
				}
				
				srcBuffer.swap( dstBuffer );

				attribute.offset = 0;
				attribute.stride = sizeof(To) * attribute.descriptor.components;
				attribute.pointer = (uint8_t*) ( srcBuffer.data() );
				attribute.descriptor.type = toEnum;
				attribute.descriptor.size = sizeof(To) * attribute.descriptor.components;
				attribute.length = sizeof(To) * elements;

				if ( toEnum == uf::renderer::enums::Type::FLOAT ) {
					switch ( attribute.descriptor.components ) {
						case 1: attribute.descriptor.format = uf::renderer::enums::Format::R32_SFLOAT; break;
						case 2: attribute.descriptor.format = uf::renderer::enums::Format::R32G32_SFLOAT; break;
						case 3: attribute.descriptor.format = uf::renderer::enums::Format::R32G32B32_SFLOAT; break;
						case 4: attribute.descriptor.format = uf::renderer::enums::Format::R32G32B32A32_SFLOAT; break;
					}
				} else if ( toEnum == uf::renderer::enums::Type::FLOAT16 ) {
					switch ( attribute.descriptor.components ) {
						case 1: attribute.descriptor.format = uf::renderer::enums::Format::R16_SFLOAT; break;
						case 2: attribute.descriptor.format = uf::renderer::enums::Format::R16G16_SFLOAT; break;
						case 3: attribute.descriptor.format = uf::renderer::enums::Format::R16G16B16_SFLOAT; break;
						case 4: attribute.descriptor.format = uf::renderer::enums::Format::R16G16B16A16_SFLOAT; break;
					}
				} else if ( toEnum == uf::renderer::enums::Type::USHORT ) {
					switch ( attribute.descriptor.components ) {
						case 1: attribute.descriptor.format = uf::renderer::enums::Format::R16_UINT; break;
						case 2: attribute.descriptor.format = uf::renderer::enums::Format::R16G16_UINT; break;
						case 3: attribute.descriptor.format = uf::renderer::enums::Format::R16G16B16_UINT; break;
						case 4: attribute.descriptor.format = uf::renderer::enums::Format::R16G16B16A16_UINT; break;
					}
				}
			}

			relayout();
		}
	};
}

#define UF_VERTEX_DESCRIPTION( TYPE, FORMAT, ATTRIBUTE ) {\
		.offset = offsetof(TYPE, ATTRIBUTE),\
		.size = sizeof(decltype(TYPE::ATTRIBUTE)),\
		.format = uf::renderer::enums::Format::FORMAT,\
		.name = #ATTRIBUTE,\
		.type = uf::renderer::typeToEnum<decltype(TYPE::ATTRIBUTE)::type_t>(),\
		.components = decltype(TYPE::ATTRIBUTE)::size,\
	},

#define UF_VERTEX_DESCRIPTOR( TYPE, ... )\
	uf::stl::vector<uf::renderer::AttributeDescriptor> TYPE::descriptor = { __VA_ARGS__ };

#define UF_VERTEX_INTERPOLATE( TYPE, ... )\
	TYPE UF_API TYPE::interpolate( const TYPE& p1, const TYPE& p2, float t ) __VA_ARGS__

namespace pod {
	struct /*UF_API*/ Vertex_3F2F3F4F {
		pod::Vector3f position;
		pod::Vector2f uv;
		pod::Vector3f normal;
		pod::Vector4f color;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_3F2F3F4F interpolate( const Vertex_3F2F3F4F& p1, const Vertex_3F2F3F4F& p2, float t );
	};
	struct /*UF_API*/ Vertex_3F2F3F32B {
		pod::Vector3f position;
		pod::Vector2f uv;
		pod::Vector3f normal;
		pod::Vector4t<uint8_t> color;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_3F2F3F32B interpolate( const Vertex_3F2F3F32B& p1, const Vertex_3F2F3F32B& p2, float t );
	};
	struct /*UF_API*/ Vertex_3F3F3F {
		pod::Vector3f position;
		pod::Vector3f uv;
		pod::Vector3f normal;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_3F3F3F interpolate( const Vertex_3F3F3F& p1, const Vertex_3F3F3F& p2, float t );
	};
	struct /*UF_API*/ Vertex_3F2F3F1UI {
		pod::Vector3f position;
		pod::Vector2f uv;
		pod::Vector3f normal;
		pod::Vector1ui id;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_3F2F3F1UI interpolate( const Vertex_3F2F3F1UI& p1, const Vertex_3F2F3F1UI& p2, float t );
	};
	struct /*UF_API*/ Vertex_3F2F3F {
		pod::Vector3f position;
		pod::Vector2f uv;
		pod::Vector3f normal;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_3F2F3F interpolate( const Vertex_3F2F3F& p1, const Vertex_3F2F3F& p2, float t );
	};
	struct /*UF_API*/ Vertex_3F2F {
		pod::Vector3f position;
		pod::Vector2f uv;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_3F2F interpolate( const Vertex_3F2F& p1, const Vertex_3F2F& p2, float t );
	};
	struct /*UF_API*/ Vertex_2F2F {
		pod::Vector2f position;
		pod::Vector2f uv;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_2F2F interpolate( const Vertex_2F2F& p1, const Vertex_2F2F& p2, float t );
	};
	struct /*UF_API*/ Vertex_3F {
		pod::Vector3f position;

		static UF_API uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
		static UF_API Vertex_3F interpolate( const Vertex_3F& p1, const Vertex_3F& p2, float t );
	};
}

namespace uf {
	// ???
	template<typename T = pod::Vertex_3F, typename U = uf::renderer::index_t>
	struct UF_API Mesh_T {
		typedef T vertex_t;
		typedef U index_t;

		uf::stl::vector<vertex_t> vertices;
		uf::stl::vector<index_t> indices;
		uf::stl::vector<pod::Primitive> primitives;
	};

	template<typename T = pod::Vertex_3F, typename U = uf::renderer::index_t>
	struct UF_API Meshlet_T {
		typedef T vertex_t;
		typedef U index_t;

		uf::stl::vector<vertex_t> vertices;
		uf::stl::vector<index_t> indices;
		pod::Primitive primitive;
	};

	namespace mesh {
		template <typename T, typename = void> struct has_tangent : std::false_type {};
		template <typename T> struct has_tangent<T, std::void_t<decltype(std::declval<T>().tangent)>> : std::true_type {};

		template <typename T, typename = void> struct has_normal : std::false_type {};
		template <typename T> struct has_normal<T, std::void_t<decltype(std::declval<T>().normal)>> : std::true_type {};

		// a vertex's attribute as the floats it stands for, `n` of them at most (the rest left as they are): floats, halves (and the engine's older
		// 16-bit quantization, USHORT: a half's bits), bfloats, a quantized attribute's integers through its scale and offset, a normalized byte's (UNORM)
		// over 255, other integers as they are
		// a unit vector folded onto an octahedron, its two components (-1 to 1) unfolded
		inline void unfold( float x, float y, float* out ) {
			float z = 1.0f - std::fabs( x ) - std::fabs( y );
			const float t = std::max( -z, 0.0f );
			x += x >= 0.0f ? -t : t;
			y += y >= 0.0f ? -t : t;
			const float l = std::sqrt( x * x + y * y + z * z );
			const float s = l > 0.0f ? 1.0f / l : 0.0f;
			out[0] = x * s; out[1] = y * s; out[2] = z * s;
		}
		inline void read( const uf::renderer::AttributeDescriptor& descriptor, const uint8_t* at, float* out, size_t n ) {
			namespace Type = uf::renderer::enums::Type;
			namespace Format = uf::renderer::enums::Format;
			if ( descriptor.encoding == uf::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL ) {
				float v[3];
				if ( descriptor.type == Type::SHORT ) uf::mesh::unfold( ( (const int16_t*) at )[0] * ( 1.0f / 32767.0f ), ( (const int16_t*) at )[1] * ( 1.0f / 32767.0f ), v );
				else uf::mesh::unfold( ( (const int8_t*) at )[0] * ( 1.0f / 127.0f ), ( (const int8_t*) at )[1] * ( 1.0f / 127.0f ), v );
				for ( size_t i = 0; i < n && i < 3; ++i ) out[i] = v[i];
				return;
			}
			n = std::min( n, descriptor.components );
			const auto* q = descriptor.quantization;
			const bool quantized = q != NULL;
			switch ( descriptor.type ) {
				case Type::FLOAT: for ( size_t i = 0; i < n; ++i ) out[i] = ( (const float*) at )[i]; return;
				case Type::USHORT:
					if ( quantized ) for ( size_t i = 0; i < n; ++i ) out[i] = ( (const uint16_t*) at )[i] * q->scale[i] + q->offset[i];
					else for ( size_t i = 0; i < n; ++i ) out[i] = uf::quant::dequantize( ( (const uint16_t*) at )[i] );
					return;
			#if UF_USE_FLOAT16
				case Type::HALF: for ( size_t i = 0; i < n; ++i ) out[i] = (float) ( (const std::float16_t*) at )[i]; return;
			#endif
				case Type::BFLOAT: for ( size_t i = 0; i < n; ++i ) { const uint32_t bits = (uint32_t) ( (const uint16_t*) at )[i] << 16; memcpy( &out[i], &bits, sizeof( float ) ); } return;
				case Type::SHORT: for ( size_t i = 0; i < n; ++i ) out[i] = quantized ? ( (const int16_t*) at )[i] * q->scale[i] + q->offset[i] : ( (const int16_t*) at )[i]; return;
				case Type::BYTE: for ( size_t i = 0; i < n; ++i ) out[i] = quantized ? ( (const int8_t*) at )[i] * q->scale[i] + q->offset[i] : ( (const int8_t*) at )[i]; return;
				case Type::UBYTE: {
					const bool normalized = descriptor.format == Format::R8_UNORM || descriptor.format == Format::R8G8_UNORM || descriptor.format == Format::R8G8B8_UNORM || descriptor.format == Format::R8G8B8A8_UNORM || descriptor.format == Format::B8G8R8A8_UNORM;
					for ( size_t i = 0; i < n; ++i ) out[i] = quantized ? at[i] * q->scale[i] + q->offset[i] : normalized ? at[i] * ( 1.0f / 255.0f ) : at[i];
				} return;
				case Type::UINT: for ( size_t i = 0; i < n; ++i ) out[i] = quantized ? ( (const uint32_t*) at )[i] * q->scale[i] + q->offset[i] : ( (const uint32_t*) at )[i]; return;
				case Type::INT: for ( size_t i = 0; i < n; ++i ) out[i] = quantized ? ( (const int32_t*) at )[i] * q->scale[i] + q->offset[i] : ( (const int32_t*) at )[i]; return;
				default: return;
			}
		}
		inline void read( const uf::Mesh::Attribute& attribute, size_t vertex, float* out, size_t n ) { read( attribute.descriptor, attribute.pointer + attribute.stride * vertex, out, n ); }
		// one whose values are integers (a skin's joints) as they are: a 16-bit one is not a half here
		inline void readIntegers( const uf::renderer::AttributeDescriptor& descriptor, const uint8_t* at, uint32_t* out, size_t n ) {
			namespace Type = uf::renderer::enums::Type;
			n = std::min( n, descriptor.components );
			switch ( descriptor.type ) {
				case Type::UBYTE: case Type::BYTE: for ( size_t i = 0; i < n; ++i ) out[i] = at[i]; return;
				case Type::USHORT: case Type::SHORT: for ( size_t i = 0; i < n; ++i ) out[i] = ( (const uint16_t*) at )[i]; return;
				case Type::UINT: case Type::INT: for ( size_t i = 0; i < n; ++i ) out[i] = ( (const uint32_t*) at )[i]; return;
				case Type::FLOAT: for ( size_t i = 0; i < n; ++i ) out[i] = (uint32_t) ( (const float*) at )[i]; return;
				default: return;
			}
		}
		inline void readIntegers( const uf::Mesh::Attribute& attribute, size_t vertex, uint32_t* out, size_t n ) { readIntegers( attribute.descriptor, attribute.pointer + attribute.stride * vertex, out, n ); }

		size_t UF_API fetchIndex( const void* pointer, size_t stride, size_t index );
		pod::Vector3f UF_API fetchVertex( const uf::Mesh::View& view, const uf::Mesh::AttributeView& positions, size_t index );
		// a triangle's place in a view: a list's every third index, a strip's every index but the last two (some of which are not a triangle: `isTriangle`)
		size_t UF_API triangleSlots( const uf::Mesh::View& view );
		bool UF_API isTriangle( const uf::Mesh::View& view, const uf::Mesh::AttributeView& indices, size_t triID );
		bool UF_API isTriangle( const uf::Mesh& mesh, size_t triID ); // (its place among all of its views', as fetchTriangle( mesh, triID ) takes it)
		// what ends a strip: an index of all ones, of its size
		inline size_t restartOf( size_t stride ) { return stride >= sizeof(uint32_t) ? (size_t) 0xFFFFFFFFu : ( (size_t) 1 << ( stride * 8 ) ) - 1; }
		pod::Triangle UF_API fetchTriangle( const uf::Mesh::View& view, const uf::Mesh::AttributeView& indices, const uf::Mesh::AttributeView& positions, size_t triID );
		pod::TriangleWithNormal UF_API fetchTriangle( const uf::Mesh& mesh, size_t triID );
		pod::TriangleWithNormal UF_API fetchTriangle( const uf::Mesh& mesh, size_t viewID, size_t triID );
		// its geometry's normals, for a mesh with none (a minified one): each vertex's triangles' by their area, by its place in the mesh (as many as it has
		// vertices); a vertex the mesh splits (a hard edge, a seam) has its side's
		void UF_API normalsOf( const uf::Mesh& mesh, uf::stl::vector<pod::Vector3f>& normals );

		const pod::DrawCommand& UF_API fetchDrawCommand( const uf::Mesh& mesh, const uf::Mesh::View& view );
		const pod::DrawCommand& UF_API fetchDrawCommand( const uf::Mesh& mesh, size_t triID );
		const uf::Mesh::View* UF_API fetchView( const uf::Mesh& mesh, size_t& triID );

		// (these, fetchVertexAttribute and compile are defined in algorithms.h)
		template<typename T> pod::Instance::Bounds bounds( uf::stl::vector<T>& vertices );
		template<typename T> size_t windingOrder( uf::stl::vector<T>& vertices );
		template<typename T, typename U> size_t windingOrder( uf::stl::vector<T>& vertices, uf::stl::vector<U>& indices );
		template<typename T> void normals( uf::stl::vector<T>& vertices );
		template<typename T, typename U = uint32_t> void normals( uf::stl::vector<T>& vertices, const uf::stl::vector<U>& indices );
		// specifically refuses to work properly
		template<typename T> void tangents( uf::stl::vector<T>& vertices );
		template<typename T, typename U = uint32_t> void tangents( uf::stl::vector<T>& vertices, const uf::stl::vector<U>& indices );

		template<typename T> T fetchVertexAttribute( const uf::Mesh::View& view, const uf::Mesh::AttributeView& attributeView, size_t index );
		template<typename T>
		T& getVertexAttribute( const uf::Mesh::View& view, const uf::Mesh::AttributeView& attributeView, size_t index ) {
			UF_ASSERT( uf::renderer::typeToEnum<typename T::type_t>() == attributeView.type() && T::size == attributeView.components() );
			return *(T*) attributeView.data( view.vertex.first + index );
		}
		//
		template<typename U> inline U& getIndex( void* pointer, size_t index ) {
			return ((U*) pointer)[index];
		}
		template<typename U> inline U& getIndex( const uf::Mesh::View& view, const uf::Mesh::AttributeView& indices, size_t index ) {
			return uf::mesh::getIndex<U>( indices.data(view.index.first), index );
		}
		template<typename U> inline U& getIndex( const uf::Mesh::View& view, size_t index ) {
			return uf::mesh::getIndex<U>( view, view["index"], index );
		}
		template<typename U> inline U& getIndex( const uf::Mesh::View& view, const uf::stl::string& indices, size_t index ) {
			return uf::mesh::getIndex<U>( view, view[indices], index );
		}
		
		void UF_API setIndex( void* pointer, size_t stride, size_t index, size_t value );
		
		//
		template<typename T, typename U> void compile( uf::Mesh& mesh, const uf::stl::vector<uf::Meshlet_T<T, U>>& meshlets, uf::stl::vector<pod::Primitive>& primitives );
		template<typename K, typename V> inline void compile( uf::Mesh& mesh, const uf::stl::unordered_map<K, V>& meshlets, uf::stl::vector<pod::Primitive>& primitives );
		
		template<typename K, typename V> inline uf::stl::vector<pod::Primitive> compile( uf::Mesh& mesh, const uf::stl::unordered_map<K, V>& meshlets );
		template<typename T> inline uf::stl::vector<pod::Primitive> compile( uf::Mesh& mesh, const uf::stl::vector<T>& meshlets );
		template<typename K, typename V> inline uf::stl::vector<pod::Primitive> compile( uf::Mesh& mesh, const uf::stl::unordered_map<K, V>& meshlets );

		//
		static inline size_t fetchIndex( const uf::Mesh::View& view, const uf::Mesh::AttributeView& indices, size_t index ) {
			return uf::mesh::fetchIndex( indices.data(view.index.first), indices.stride(), index );
		}
		static inline size_t fetchIndex( const uf::Mesh::View& view, size_t index ) {
			return uf::mesh::fetchIndex( view, view["index"], index );
		}
		static inline size_t fetchIndex( const uf::Mesh::View& view, const uf::stl::string& indices, size_t index ) {
			return uf::mesh::fetchIndex( view, view[indices], index );
		}
		static inline pod::Vector3f fetchVertex( const uf::Mesh::View& view, size_t index ) {
			return uf::mesh::fetchVertex( view, view["position"], index );
		}
		static inline pod::Vector3f fetchVertex( const uf::Mesh::View& view, const uf::stl::string& positions, size_t index ) {
			return uf::mesh::fetchVertex( view, view[positions], index );
		}
		static inline pod::Triangle fetchTriangle( const uf::Mesh::View& view, const uf::stl::string& indices, const uf::stl::string& positions, size_t triID ) {
			return uf::mesh::fetchTriangle( view, view[indices], view[positions], triID );
		}
		static inline pod::Triangle fetchTriangle( const uf::Mesh::View& view, size_t triID ) {
			return uf::mesh::fetchTriangle( view, view["index"], view["position"], triID );
		}

		static inline void setIndex( const uf::Mesh::View& view, const uf::Mesh::AttributeView& indices, size_t index, size_t value ) {
			return uf::mesh::setIndex( const_cast<void*>(indices.data(view.index.first)), indices.stride(), index, value );
		}
		static inline void setIndex( const uf::Mesh::View& view, size_t index, size_t value ) {
			return uf::mesh::setIndex( view, view["index"], index, value );
		}
	}
}
