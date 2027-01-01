// the renderer's indirection: object slots, rows, joints and draw commands per scene, laid out by mesh, sent as they change
#include <limen/utils/renderer/scene.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/memory/unordered_map.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace {
	using A = limen::renderer::SceneArray;
	using limen::renderer::ObjectId;
	using limen::renderer::SceneId;
	using limen::renderer::MeshId;

	// byte ranges changed since sent
	struct Spans {
		limen::stl::vector<limen::renderer::ByteRange> list;
		void add( size_t offset, size_t length ) {
			if ( !length ) return;
			if ( !list.empty() && list.back().offset + list.back().length == offset ) { list.back().length += length; return; }
			list.push_back( { offset, length } );
		}
		// merges ranges closer than gap
		void join( size_t gap ) {
			if ( list.size() < 2 ) return;
			std::sort( list.begin(), list.end(), []( const auto& a, const auto& b ) { return a.offset < b.offset; } );
			size_t last = 0;
			for ( size_t i = 1; i < list.size(); ++i ) {
				const size_t end = list[last].offset + list[last].length;
				if ( list[i].offset <= end + gap ) list[last].length = std::max( end, list[i].offset + list[i].length ) - list[last].offset;
				else list[++last] = list[i];
			}
			list.resize( last + 1 );
		}
		bool empty() const { return list.empty(); }
		void clear() { list.clear(); }
	};

	template<typename T>
	void put( limen::stl::vector<T>& list, size_t at, const T& value, Spans& spans ) {
		if ( std::memcmp( &list[at], &value, sizeof(T) ) == 0 ) return;
		list[at] = value;
		spans.add( at * sizeof(T), sizeof(T) );
	}

	// an id is its index and the index's generation, so a removed id names nothing
	constexpr uint32_t INDEX_BITS = 20, INDEX_MASK = ( 1u << INDEX_BITS ) - 1;
	uint32_t nextGeneration( uint32_t g ) { const uint32_t n = ( g + 1 ) & ( ~0u >> INDEX_BITS ); return n ? n : 1; }

	struct Object {
		SceneId scene = 0;
		MeshId mesh = 0;
		uint32_t slot = 0; // in OBJECTS
		uint32_t joint0 = 0, joints = 0; // in JOINTS
		uint32_t light0 = 0, lights = 0; // its vertices' baked light, in VERTEX_LIGHTS
		int32_t probe = -1; // its rows' cube map where their draw has none
		bool hidden = false, still = false, live = false, shadowless = false;
	};

	// a mesh in a scene: its objects' rows laid out together, drawn by one graphic
	struct Batch {
		MeshId mesh = 0; // 0: a hole
		bool gone = false; // its mesh was destroyed: dropped with its last object
		limen::stl::vector<pod::Primitive> draws;
		limen::stl::vector<ObjectId> objects;
		limen::stl::vector<pod::DrawCommand> commands; // what its graphic draws
		pod::Instance::Addresses addresses;
		limen::renderer::DrawableId drawable = 0; // exists while wanted and it has objects
		limen::renderer::DrawState state;
		bool wanted = false;
		pod::Vector4f sphere = { 0, 0, 0, -1 }; // its draws' bounds, w < 0 unknown
		bool touched = true, sendCommands = false;
		// room in the flat arrays, and what was laid out in it
		uint32_t draw0 = 0, row0 = 0, drawCap = 0, rowCap = 0;
		uint32_t laidDraws = 0, laidCount = 0;
		bool laid = false;
		limen::stl::vector<uint32_t> dynamicRows, dynamicTriangles;
	};

	struct Scene {
		limen::stl::vector<pod::Instance::Object> objects; // by slot
		limen::stl::vector<ObjectId> slots; // 0: free
		limen::stl::vector<uint32_t> freeSlots;
		Spans objectSpans;

		limen::stl::vector<pod::Matrix4f> joints, jointsSent;
		limen::stl::vector<std::pair<uint32_t, uint32_t>> freeJoints; // offset, count
		bool jointsChanged = false, jointsSettled = false;

		limen::stl::vector<uint32_t> vertexLights;
		limen::stl::vector<std::pair<uint32_t, uint32_t>> freeVertexLights; // offset, count
		bool vertexLightsChanged = false;

		limen::stl::vector<Batch> batches;
		limen::stl::vector<pod::Instance> instances;
		limen::stl::vector<pod::Instance::Addresses> addresses;
		limen::stl::vector<pod::DrawCommand> drawCommands;
		limen::stl::vector<pod::LODMetadata> lodMetadata;
		limen::stl::vector<uint32_t> emitterTriangles;
		Spans instanceSpans, addressSpans, commandSpans, lodSpans;

		limen::stl::vector<pod::Material> materials, materialsSent;
		limen::stl::vector<pod::Texture> textures, texturesSent;
		limen::stl::vector<uint8_t> emitters;
		bool materialsChanged = false;

		bool uploaded = false; // sent whole once
		bool stale = true; // laid out again next update
		struct Changed { limen::stl::vector<pod::Vector4f> spheres; bool all = false; } pending, changed;
		bool moved = false;
		limen::stl::vector<uint32_t> dynamicRows, dynamicTriangles;
	};

	std::mutex mutex;
	limen::stl::unordered_map<SceneId, Scene> scenes;
	limen::stl::vector<Object> objects( 1 ); // [0]: none
	limen::stl::vector<uint32_t> generations( 1, 1 ), unused;

	Object* objectOf( ObjectId id ) {
		const uint32_t index = id & INDEX_MASK;
		return index && index < ::objects.size() && ::objects[index].live && ::generations[index] == ( id >> INDEX_BITS ) ? &::objects[index] : NULL;
	}
	Scene* sceneOf( SceneId id ) {
		auto it = ::scenes.find( id );
		return it == ::scenes.end() ? NULL : &it->second;
	}
	Batch* batchOf( Scene& scene, MeshId mesh, bool make ) {
		for ( auto& batch : scene.batches ) if ( batch.mesh == mesh && !batch.gone ) return &batch;
		if ( !make ) return NULL;
		Batch* batch = NULL;
		for ( auto& hole : scene.batches ) if ( !hole.mesh ) { batch = &hole; break; }
		if ( !batch ) batch = &scene.batches.emplace_back();
		const uint32_t draw0 = batch->draw0, row0 = batch->row0, drawCap = batch->drawCap, rowCap = batch->rowCap; // (a hole's room is kept)
		*batch = Batch{};
		batch->mesh = mesh;
		batch->draw0 = draw0; batch->row0 = row0; batch->drawCap = drawCap; batch->rowCap = rowCap;
		scene.stale = true;
		return batch;
	}
	void touch( Scene& scene, Batch& batch ) { batch.touched = true; scene.stale = true; }

	// sphere round the draws' bounds (unknown if any is not a box)
	pod::Vector4f sphereOf( const limen::stl::vector<pod::Primitive>& draws ) {
		if ( draws.empty() ) return { 0, 0, 0, -1 };
		pod::Vector3f lo = { 1.0e30f, 1.0e30f, 1.0e30f }, hi = { -1.0e30f, -1.0e30f, -1.0e30f };
		for ( const auto& draw : draws ) {
			const auto& b = draw.instance.bounds;
			const float span = b.max.x - b.min.x + b.max.y - b.min.y + b.max.z - b.min.z;
			if ( !( b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z ) || !limen::math::isFinite( span ) || span > 1.0e6f ) return { 0, 0, 0, -1 };
			for ( int a = 0; a < 3; ++a ) { lo[a] = std::min( lo[a], b.min[a] ); hi[a] = std::max( hi[a], b.max[a] ); }
		}
		const pod::Vector3f d = { hi.x - lo.x, hi.y - lo.y, hi.z - lo.z };
		return { 0.5f * ( lo.x + hi.x ), 0.5f * ( lo.y + hi.y ), 0.5f * ( lo.z + hi.z ), 0.5f * std::sqrt( d.x * d.x + d.y * d.y + d.z * d.z ) };
	}
	pod::Vector4f placed( const pod::Vector4f& local, const pod::Matrix4f& model ) {
		const auto length = []( const pod::Vector3f& v ) { return std::sqrt( v.x * v.x + v.y * v.y + v.z * v.z ); };
		const float scale = std::max( { length( limen::matrix::multiply( model, pod::Vector3f{ 1, 0, 0 }, 0.0f ) ), length( limen::matrix::multiply( model, pod::Vector3f{ 0, 1, 0 }, 0.0f ) ), length( limen::matrix::multiply( model, pod::Vector3f{ 0, 0, 1 }, 0.0f ) ) } );
		const pod::Vector3f world = limen::matrix::multiply( model, pod::Vector3f{ local.x, local.y, local.z }, 1.0f );
		return { world.x, world.y, world.z, local.w * scale };
	}

	bool upload( SceneId id, A array, const void* data, size_t bytes, const Spans* spans = NULL ) {
		if ( !bytes ) return false;
		return spans ? limen::renderer::uploadArray( id, array, data, bytes, spans->list ) : limen::renderer::uploadArray( id, array, data, bytes );
	}
	// only what differs from `sent`, or all when not sent or resized
	template<typename T>
	bool sendDifferences( SceneId id, A array, limen::stl::vector<T>& sent, const limen::stl::vector<T>& fresh, bool known ) {
		bool reallocated = false;
		const size_t bytes = fresh.size() * sizeof(T);
		if ( !bytes ) { sent = fresh; return false; }
		if ( !known || sent.size() != fresh.size() ) reallocated = upload( id, array, fresh.data(), bytes );
		else {
			constexpr size_t block = 64;
			const auto* a = (const uint8_t*) sent.data();
			const auto* b = (const uint8_t*) fresh.data();
			Spans spans;
			for ( size_t at = 0; at < bytes; at += block ) {
				const size_t length = std::min( block, bytes - at );
				if ( std::memcmp( a + at, b + at, length ) != 0 ) spans.add( at, length );
			}
			if ( !spans.empty() ) { spans.join( 256 ); reallocated = upload( id, array, fresh.data(), bytes, &spans ); }
		}
		sent = fresh;
		return reallocated;
	}

	// draws that glow, for the paths to pick from (`ptEmitterSample`): count and total weight, then row, triangles, cumulative weight, weight
	constexpr size_t EMITTERS = 4096;
	limen::stl::vector<uint8_t> emittersOf( const Scene& s, bool sampled ) {
		struct Emitter { uint32_t instance, triangles; float cumulative, weight; };
		limen::stl::vector<Emitter> list( 1, Emitter{ 0, 0, 0.0f, 0.0f } );
		float total = 0.0f;
		for ( size_t i = 0; sampled && i < s.instances.size() && i < s.emitterTriangles.size() && list.size() <= EMITTERS; ++i ) {
			const auto& instance = s.instances[i];
			const uint32_t triangles = s.emitterTriangles[i];
			if ( triangles == 0 || instance.jointID >= 0 || instance.materialID >= s.materials.size() ) continue;
		#if !LIMEN_ENV_DREAMCAST
			if ( instance.objectID < s.objects.size() && s.objects[instance.objectID].sky != 0 ) continue; // (the sky room's lights are not the world's)
		#endif
			const auto& e = s.materials[instance.materialID].colorEmissive;
			const float weight = 0.2126f * e.x + 0.7152f * e.y + 0.0722f * e.z;
			if ( !( weight > 0.0f ) || !limen::math::isFinite( weight ) ) continue;
			total += weight * float( triangles );
			list.push_back( Emitter{ uint32_t( i ), triangles, total, weight } );
		}
		list[0] = Emitter{ uint32_t( list.size() - 1 ), 0, total, 0.0f };
		limen::stl::vector<uint8_t> bytes( list.size() * sizeof(Emitter) );
		std::memcpy( bytes.data(), list.data(), bytes.size() );
		return bytes;
	}

	// lays out a batch's rows in its room: a row per draw per shown object, draw-major
	void emit( Scene& s, Batch& batch, bool touched ) {
		limen::stl::vector<const Object*> shown;
		if ( batch.mesh ) for ( auto id : batch.objects ) if ( auto* object = objectOf( id ); object && !object->hidden ) shown.push_back( object );
		const uint32_t draws = batch.mesh ? (uint32_t) batch.draws.size() : 0, count = (uint32_t) shown.size();

		bool send = touched;
		batch.commands.resize( draws );
		batch.dynamicRows.clear();
		batch.dynamicTriangles.clear();
		for ( uint32_t drawID = 0; drawID < draws; ++drawID ) {
			const auto& draw = batch.draws[drawID];
			const uint32_t first = batch.row0 + drawID * count;
			pod::DrawCommand command = draw.drawCommand;
			command.instanceID = first;
			command.instances = count;
			command.total = count;
			if ( std::memcmp( &batch.commands[drawID], &command, sizeof(command) ) != 0 ) send = true;
			batch.commands[drawID] = command;
			put( s.drawCommands, batch.draw0 + drawID, command, s.commandSpans );
			put( s.lodMetadata, batch.draw0 + drawID, draw.lod, s.lodSpans );

			pod::Instance::Addresses addresses = batch.addresses;
			addresses.drawID = drawID; // (the deferred pass fetches the draw by row, then the triangle)
			const bool stops = draw.instance.materialID < s.materials.size() ? limen::renderer::stopsLight( s.materials[draw.instance.materialID] ) : true;
			for ( uint32_t i = 0; i < count; ++i ) {
				const uint32_t row = first + i;
				pod::Instance instance = draw.instance;
				instance.objectID = shown[i]->slot;
				instance.flags = ( shown[i]->still ? pod::Instance::FLAG_STILL : 0u ) | ( shown[i]->shadowless ? pod::Instance::FLAG_NO_SHADOW : 0u );
				instance.jointID = shown[i]->joints ? (int32_t) shown[i]->joint0 : -1;
				if ( instance.cubemapID < 0 ) instance.cubemapID = shown[i]->probe;
				if ( 3 <= command.indices && !shown[i]->still && stops && !( batch.state.view > 0.0f ) ) { // (a view model is not in the world's light)
					batch.dynamicRows.emplace_back( row );
					batch.dynamicTriangles.emplace_back( command.indices / 3 );
				}
				put( s.instances, row, instance, s.instanceSpans );
				put( s.addresses, row, addresses, s.addressSpans );
				s.emitterTriangles[row] = command.indices / 3;
			}
		}

		static const pod::DrawCommand noCommand = {};
		static const pod::LODMetadata noLevels = {};
		static const pod::Instance noInstance = {};
		static const pod::Instance::Addresses noAddresses = {};
		for ( uint32_t drawID = draws; drawID < batch.drawCap; ++drawID ) {
			put( s.drawCommands, batch.draw0 + drawID, noCommand, s.commandSpans );
			put( s.lodMetadata, batch.draw0 + drawID, noLevels, s.lodSpans );
		}
		for ( uint32_t at = draws * count; at < batch.rowCap; ++at ) {
			const size_t row = batch.row0 + at;
			put( s.instances, row, noInstance, s.instanceSpans );
			put( s.addresses, row, noAddresses, s.addressSpans );
			s.emitterTriangles[row] = 0;
		}

		batch.laidDraws = draws;
		batch.laidCount = count;
		batch.laid = true;
		batch.touched = false;
		if ( send && batch.drawable ) batch.sendCommands = true;
	}

	// what changed is laid out again; each batch keeps its room unless it outgrows it
	void layOut( Scene& s ) {
		struct Plan { bool dirty = false, touched = false; };
		limen::stl::vector<Plan> plans( s.batches.size() );
		uint32_t draw0 = 0, row0 = 0;
		for ( size_t place = 0; place < s.batches.size(); ++place ) {
			auto& batch = s.batches[place];
			uint32_t count = 0;
			if ( batch.mesh ) for ( auto id : batch.objects ) if ( auto* object = objectOf( id ); object && !object->hidden ) ++count;
			const uint32_t draws = batch.mesh ? (uint32_t) batch.draws.size() : 0;
			const uint32_t rows = draws * count;
			uint32_t drawCap = batch.drawCap, rowCap = batch.rowCap;
			if ( draws > drawCap ) drawCap = drawCap ? std::max( draws, drawCap + drawCap / 2 ) : draws;
			if ( rows > rowCap ) rowCap = rowCap ? std::max( rows, rowCap + rowCap / 2 ) : rows;
			auto& plan = plans[place];
			plan.touched = batch.touched;
			plan.dirty = plan.touched || !batch.laid || batch.laidDraws != draws || batch.laidCount != count || batch.drawCap != drawCap || batch.rowCap != rowCap || batch.draw0 != draw0 || batch.row0 != row0;
			batch.drawCap = drawCap; batch.rowCap = rowCap;
			batch.draw0 = draw0; batch.row0 = row0;
			draw0 += drawCap; row0 += rowCap;
		}

		const auto size = []( auto& list, size_t total, Spans* spans ) {
			using T = typename std::decay_t<decltype( list )>::value_type;
			const size_t before = list.size();
			list.resize( total );
			if ( spans && total > before ) spans->add( before * sizeof(T), ( total - before ) * sizeof(T) );
		};
		size( s.instances, row0, &s.instanceSpans );
		size( s.addresses, row0, &s.addressSpans );
		size( s.emitterTriangles, row0, NULL );
		size( s.drawCommands, draw0, &s.commandSpans );
		size( s.lodMetadata, draw0, &s.lodSpans );

		int64_t laid = 0;
		for ( size_t place = 0; place < s.batches.size(); ++place ) {
			if ( !plans[place].dirty ) continue;
			emit( s, s.batches[place], plans[place].touched );
			++laid;
		}
		limen::profile::count( "renderer draws laid out", laid );
		limen::profile::count( "renderer draws kept", int64_t( s.batches.size() ) - laid );

		s.dynamicRows.clear();
		s.dynamicTriangles.clear();
		for ( auto& batch : s.batches ) {
			s.dynamicRows.insert( s.dynamicRows.end(), batch.dynamicRows.begin(), batch.dynamicRows.end() );
			s.dynamicTriangles.insert( s.dynamicTriangles.end(), batch.dynamicTriangles.begin(), batch.dynamicTriangles.end() );
		}
	}

	void undraw( Batch& batch ) {
		if ( !batch.drawable ) return;
		limen::renderer::backend->removeDrawable( batch.drawable );
		batch.drawable = 0;
		batch.addresses = {};
		batch.commands.clear();
	}
	void draw( SceneId id, Scene& s, Batch& batch ) {
		if ( batch.drawable || !batch.wanted || batch.objects.empty() ) return;
		batch.drawable = limen::renderer::backend->addDrawable( id, batch.mesh, batch.state );
		if ( !batch.drawable ) return;
		if ( limen::renderer::backend->addressesOf ) limen::renderer::backend->addressesOf( batch.drawable, batch.addresses );
		batch.commands.clear(); // (sent whole to the new graphic)
		touch( s, batch );
	}
	void forget( SceneId id, Scene& s, bool backend ) {
		for ( auto& batch : s.batches ) if ( backend ) undraw( batch );
		for ( size_t index = 1; index < ::objects.size(); ++index ) {
			auto& object = ::objects[index];
			if ( !object.live || object.scene != id ) continue;
			object = {};
			::generations[index] = nextGeneration( ::generations[index] );
			::unused.emplace_back( (uint32_t) index );
		}
	}
}

void limen::renderer::setDraws( SceneId id, MeshId mesh, const limen::stl::vector<pod::Primitive>& draws ) {
	if ( !id || !mesh ) return;
	std::lock_guard<std::mutex> lock( ::mutex );
	auto& s = ::scenes[id];
	auto* batch = ::batchOf( s, mesh, true );
	batch->draws = draws;
	batch->sphere = ::sphereOf( draws );
	::touch( s, *batch );
}
void limen::renderer::drawMesh( SceneId id, MeshId mesh, const DrawState& state ) {
	if ( !id || !mesh ) return;
	std::lock_guard<std::mutex> lock( ::mutex );
	auto& s = ::scenes[id];
	auto* batch = ::batchOf( s, mesh, true );
	if ( !batch->wanted ) batch->state = state;
	batch->wanted = true;
	::draw( id, s, *batch );
}
void limen::renderer::undrawMesh( MeshId mesh ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	for ( auto& [ id, s ] : ::scenes ) for ( auto& batch : s.batches ) {
		if ( batch.mesh != mesh ) continue;
		batch.wanted = false;
		if ( batch.drawable ) { ::undraw( batch ); ::touch( s, batch ); }
	}
}
bool limen::renderer::meshDrawn( SceneId id, MeshId mesh ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* s = ::sceneOf( id );
	auto* batch = s ? ::batchOf( *s, mesh, false ) : NULL;
	return batch && batch->drawable;
}

limen::renderer::ObjectId limen::renderer::addObject( SceneId id, MeshId mesh, uint32_t joints, bool still, bool shadowless ) {
	if ( !id || !mesh ) return 0;
	std::lock_guard<std::mutex> lock( ::mutex );
	auto& s = ::scenes[id];
	auto* batch = ::batchOf( s, mesh, true );

	uint32_t index;
	if ( !::unused.empty() ) { index = ::unused.back(); ::unused.pop_back(); }
	else { index = (uint32_t) ::objects.size(); ::objects.emplace_back(); ::generations.emplace_back( 1 ); }
	const ObjectId objectId = ( ::generations[index] << INDEX_BITS ) | index;
	auto& object = ::objects[index];
	object = {};
	object.scene = id; object.mesh = mesh; object.still = still; object.shadowless = shadowless; object.live = true;

	if ( !s.freeSlots.empty() ) { object.slot = s.freeSlots.back(); s.freeSlots.pop_back(); }
	else { object.slot = (uint32_t) s.objects.size(); s.objects.emplace_back(); s.slots.emplace_back( 0 ); }
	s.slots[object.slot] = objectId;
	s.objects[object.slot] = {};
	s.objectSpans.add( object.slot * sizeof(pod::Instance::Object), sizeof(pod::Instance::Object) );

	if ( joints ) {
		object.joints = joints;
		auto room = std::find_if( s.freeJoints.begin(), s.freeJoints.end(), [&]( const auto& r ) { return r.second == joints; } );
		if ( room != s.freeJoints.end() ) { object.joint0 = room->first; s.freeJoints.erase( room ); }
		else { object.joint0 = (uint32_t) s.joints.size(); s.joints.resize( s.joints.size() + joints ); }
		for ( uint32_t j = 0; j < joints; ++j ) s.joints[object.joint0 + j] = limen::matrix::identity();
		s.jointsChanged = true;
	}

	batch->objects.emplace_back( objectId );
	::touch( s, *batch );
	::draw( id, s, *batch );
	return objectId;
}
void limen::renderer::removeObject( ObjectId objectId ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* object = ::objectOf( objectId );
	if ( !object ) return;
	auto* s = ::sceneOf( object->scene );
	if ( s ) {
		if ( object->slot < s->slots.size() ) {
			s->slots[object->slot] = 0;
			s->freeSlots.emplace_back( object->slot );
			s->objects[object->slot] = {};
			s->objectSpans.add( object->slot * sizeof(pod::Instance::Object), sizeof(pod::Instance::Object) );
		}
		if ( object->joints ) s->freeJoints.emplace_back( object->joint0, object->joints ); // (the room is kept)
		if ( object->lights ) s->freeVertexLights.emplace_back( object->light0, object->lights );
		for ( auto& batch : s->batches ) {
			if ( batch.mesh != object->mesh ) continue;
			auto it = std::find( batch.objects.begin(), batch.objects.end(), objectId );
			if ( it == batch.objects.end() ) continue;
			batch.objects.erase( it );
			if ( batch.objects.empty() ) {
				::undraw( batch ); // (nothing to draw)
				if ( batch.gone ) batch.mesh = 0;
			}
			::touch( *s, batch );
			break;
		}
	}
	const uint32_t index = objectId & INDEX_MASK;
	::objects[index] = {};
	::generations[index] = ::nextGeneration( ::generations[index] );
	::unused.emplace_back( index );
}
void limen::renderer::setObject( ObjectId objectId, const pod::Instance::Object& value ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* object = ::objectOf( objectId );
	auto* s = object ? ::sceneOf( object->scene ) : NULL;
	if ( !s || object->slot >= s->objects.size() ) return;
	auto& held = s->objects[object->slot];
	pod::Instance::Object given = value;
#if !LIMEN_ENV_DREAMCAST
	given.vertexLight = object->lights ? (int32_t) object->light0 : -1; // (the renderer's: where setVertexLight put it)
#endif
	if ( std::memcmp( &held, &given, sizeof(given) ) == 0 ) return;
	// where it was and where it is: a shadow map is wrong in both
	if ( std::memcmp( &held.model, &given.model, sizeof(given.model) ) != 0 ) {
		auto* batch = ::batchOf( *s, object->mesh, false );
		if ( batch && batch->sphere.w >= 0.0f ) {
			s->pending.spheres.emplace_back( ::placed( batch->sphere, held.model ) );
			s->pending.spheres.emplace_back( ::placed( batch->sphere, given.model ) );
		} else s->pending.all = true;
	}
	held = given;
	s->objectSpans.add( object->slot * sizeof(pod::Instance::Object), sizeof(pod::Instance::Object) );
}
void limen::renderer::setVertexLight( ObjectId objectId, const uint32_t* colors, size_t count ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* object = ::objectOf( objectId );
	auto* s = object ? ::sceneOf( object->scene ) : NULL;
	if ( !s || object->slot >= s->objects.size() ) return;
	// room for it: its own if the same size, a freed one of its size, else more at the end; none given lets its room go
	if ( object->lights && object->lights != count ) { s->freeVertexLights.emplace_back( object->light0, object->lights ); object->lights = 0; }
	if ( count && !object->lights ) {
		auto room = std::find_if( s->freeVertexLights.begin(), s->freeVertexLights.end(), [&]( const auto& r ) { return r.second == count; } );
		if ( room != s->freeVertexLights.end() ) { object->light0 = room->first; s->freeVertexLights.erase( room ); }
		else { object->light0 = (uint32_t) s->vertexLights.size(); s->vertexLights.resize( s->vertexLights.size() + count ); }
		object->lights = (uint32_t) count;
	}
	if ( count ) std::memcpy( &s->vertexLights[object->light0], colors, count * sizeof(uint32_t) );
	s->vertexLightsChanged = true;
#if !LIMEN_ENV_DREAMCAST
	s->objects[object->slot].vertexLight = object->lights ? (int32_t) object->light0 : -1;
	s->objectSpans.add( object->slot * sizeof(pod::Instance::Object), sizeof(pod::Instance::Object) );
#endif
}
void limen::renderer::setJoints( ObjectId objectId, const pod::Matrix4f* joints, size_t count ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* object = ::objectOf( objectId );
	auto* s = object ? ::sceneOf( object->scene ) : NULL;
	if ( !s || !joints ) return;
	count = std::min<size_t>( count, object->joints );
	if ( !count || object->joint0 + count > s->joints.size() ) return;
	if ( std::memcmp( &s->joints[object->joint0], joints, count * sizeof(pod::Matrix4f) ) == 0 ) return;
	std::memcpy( &s->joints[object->joint0], joints, count * sizeof(pod::Matrix4f) );
	s->jointsChanged = true;
}
void limen::renderer::setProbe( ObjectId objectId, int32_t texture ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* object = ::objectOf( objectId );
	if ( !object || object->probe == texture ) return;
	object->probe = texture;
	auto* s = ::sceneOf( object->scene );
	auto* batch = s ? ::batchOf( *s, object->mesh, false ) : NULL;
	if ( batch ) ::touch( *s, *batch );
}
void limen::renderer::setHidden( ObjectId objectId, bool hidden ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* object = ::objectOf( objectId );
	if ( !object || object->hidden == hidden ) return;
	object->hidden = hidden;
	auto* s = ::sceneOf( object->scene );
	auto* batch = s ? ::batchOf( *s, object->mesh, false ) : NULL;
	if ( batch ) ::touch( *s, *batch );
}
bool limen::renderer::isHidden( ObjectId objectId ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* object = ::objectOf( objectId );
	return object && object->hidden;
}
size_t limen::renderer::hiddenObjects( SceneId id ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	size_t count = 0;
	for ( auto& object : ::objects ) count += object.live && object.scene == id && object.hidden;
	return count;
}

void limen::renderer::setMaterials( SceneId id, const limen::stl::vector<pod::Material>& materials ) {
	if ( !id ) return;
	std::lock_guard<std::mutex> lock( ::mutex );
	auto& s = ::scenes[id];
	if ( s.materials.size() == materials.size() && ( materials.empty() || std::memcmp( s.materials.data(), materials.data(), materials.size() * sizeof(pod::Material) ) == 0 ) ) return;
	s.materials = materials;
	s.materialsChanged = true;
}
void limen::renderer::setTextures( SceneId id, const limen::stl::vector<pod::Texture>& textures ) {
	if ( !id ) return;
	std::lock_guard<std::mutex> lock( ::mutex );
	auto& s = ::scenes[id];
	if ( s.textures.size() == textures.size() && ( textures.empty() || std::memcmp( s.textures.data(), textures.data(), textures.size() * sizeof(pod::Texture) ) == 0 ) ) return;
	s.textures = textures;
	s.materialsChanged = true; // (sent with the materials: an animated texture's frame)
}

bool limen::renderer::updateScene( SceneId id, bool emitters ) {
	if ( !id ) return false;
	std::lock_guard<std::mutex> lock( ::mutex );
	auto& s = ::scenes[id];
	bool rebuild = false;

	// joints, and the frame before's for motion: given when they differ and once more after they stop
	bool jointsMoved = false;
	if ( !s.joints.empty() && ( s.jointsChanged || !s.uploaded ) ) {
		rebuild = ::upload( id, A::JOINTS, s.joints.data(), s.joints.size() * sizeof(pod::Matrix4f) ) || rebuild;
	}
	if ( !s.joints.empty() && limen::renderer::caps().motion ) {
		const bool same = s.jointsSent.size() == s.joints.size() && std::memcmp( s.jointsSent.data(), s.joints.data(), s.joints.size() * sizeof(pod::Matrix4f) ) == 0;
		if ( !same ) {
			const auto& previous = s.jointsSent.size() == s.joints.size() ? s.jointsSent : s.joints;
			rebuild = ::upload( id, A::JOINTS_PREVIOUS, previous.data(), previous.size() * sizeof(pod::Matrix4f) ) || rebuild;
			s.jointsSettled = false;
			jointsMoved = true;
		} else if ( !s.jointsSettled ) {
			rebuild = ::upload( id, A::JOINTS_PREVIOUS, s.joints.data(), s.joints.size() * sizeof(pod::Matrix4f) ) || rebuild;
			s.jointsSettled = true;
			jointsMoved = true;
		}
	} else jointsMoved = s.jointsChanged;
	s.jointsSent = s.joints;
	s.jointsChanged = false;
	// skinned: moves in its own box
	if ( jointsMoved ) for ( auto& object : ::objects ) {
		if ( !object.live || object.scene != id || !object.joints || object.slot >= s.objects.size() ) continue;
		auto* batch = ::batchOf( s, object.mesh, false );
		if ( !batch || batch->sphere.w < 0.0f ) { s.pending.all = true; continue; }
		const pod::Vector3f world = limen::matrix::multiply( s.objects[object.slot].model, pod::Vector3f{ batch->sphere.x, batch->sphere.y, batch->sphere.z }, 1.0f );
		s.pending.spheres.emplace_back( pod::Vector4f{ world.x, world.y, world.z, batch->sphere.w * 2.0f + 1.0f } );
	}

	// objects' baked vertex light: given whole when it changed (set once, as a map's static props come)
	if ( !s.vertexLights.empty() && ( s.vertexLightsChanged || !s.uploaded ) ) rebuild = ::upload( id, A::VERTEX_LIGHTS, s.vertexLights.data(), s.vertexLights.size() * sizeof(uint32_t) ) || rebuild;
	s.vertexLightsChanged = false;

	const bool objectsMoved = !s.objectSpans.empty() || !s.uploaded;
	if ( !s.objects.empty() && objectsMoved ) {
		s.objectSpans.join( 256 );
		rebuild = ::upload( id, A::OBJECTS, s.objects.data(), s.objects.size() * sizeof(pod::Instance::Object), s.uploaded ? &s.objectSpans : NULL ) || rebuild;
	}
	s.objectSpans.clear();

	const bool wasStale = s.stale;
	if ( s.stale ) {
		s.stale = false;
		::layOut( s );
		const auto send = [&]( A array, const auto& list, Spans& spans ) {
			using T = typename std::decay_t<decltype( list )>::value_type;
			bool reallocated = false;
			if ( !list.empty() ) {
				if ( !s.uploaded ) reallocated = ::upload( id, array, list.data(), list.size() * sizeof(T) );
				else if ( !spans.empty() ) { spans.join( 256 ); reallocated = ::upload( id, array, list.data(), list.size() * sizeof(T), &spans ); }
			}
			spans.clear();
			return reallocated;
		};
		rebuild = send( A::INSTANCES, s.instances, s.instanceSpans ) || rebuild;
		rebuild = send( A::ADDRESSES, s.addresses, s.addressSpans ) || rebuild;
		rebuild = send( A::DRAW_COMMANDS, s.drawCommands, s.commandSpans ) || rebuild;
		rebuild = send( A::LOD_METADATA, s.lodMetadata, s.lodSpans ) || rebuild;
		int64_t sent = 0;
		for ( auto& batch : s.batches ) {
			if ( !batch.sendCommands || !batch.drawable ) continue;
			limen::renderer::backend->updateDraws( batch.drawable, batch.commands.data(), batch.commands.size() );
			batch.sendCommands = false;
			++sent;
		}
		limen::profile::count( "renderer draw commands sent", sent );
	}
	if ( wasStale || s.materialsChanged || !s.uploaded ) {
		rebuild = ::sendDifferences( id, A::TEXTURES, s.texturesSent, s.textures, s.uploaded ) || rebuild;
		rebuild = ::sendDifferences( id, A::MATERIALS, s.materialsSent, s.materials, s.uploaded ) || rebuild;
		if ( limen::renderer::caps().rt ) rebuild = ::sendDifferences( id, A::PT_EMITTERS, s.emitters, ::emittersOf( s, emitters ), s.uploaded ) || rebuild;
		s.materialsChanged = false;
	}

	// what this update moved
	s.changed = std::move( s.pending );
	s.pending = {};
	if ( wasStale || rebuild ) s.changed.all = true;
	s.moved = objectsMoved || jointsMoved || wasStale || rebuild;
	s.uploaded = true;
	return rebuild;
}
bool limen::renderer::changedWithin( SceneId id, const pod::Vector4f& sphere ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* s = ::sceneOf( id );
	if ( !s ) return false;
	if ( s->changed.all ) return true;
	for ( const auto& c : s->changed.spheres ) {
		const float dx = c.x - sphere.x, dy = c.y - sphere.y, dz = c.z - sphere.z, reach = c.w + sphere.w;
		if ( dx * dx + dy * dy + dz * dz <= reach * reach ) return true;
	}
	return false;
}
bool limen::renderer::movedLastUpdate( SceneId id ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	auto* s = ::sceneOf( id );
	return s && s->moved;
}
void limen::renderer::dynamicRows( SceneId id, limen::stl::vector<uint32_t>& rows, limen::stl::vector<uint32_t>& triangles ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	rows.clear(); triangles.clear();
	auto* s = ::sceneOf( id );
	if ( !s ) return;
	rows = s->dynamicRows;
	triangles = s->dynamicTriangles;
}
void limen::renderer::setPortals( ViewId view, ViewPortals portals ) {
	if ( !limen::renderer::backend || !limen::renderer::backend->setPortals ) return;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		uint32_t kept = 0;
		for ( uint32_t i = 0; i < std::min( portals.ghosts, ViewPortals::GHOSTS ); ++i ) {
			auto* object = ::objectOf( portals.ghost[i].object );
			auto* scene = object ? ::sceneOf( object->scene ) : NULL;
			const auto* batch = scene ? ::batchOf( *scene, object->mesh, false ) : NULL;
			if ( !batch || !batch->drawable ) continue; // (not drawn: nothing to draw again)
			portals.ghost[kept] = portals.ghost[i];
			portals.ghost[kept].object = object->slot;
			portals.ghost[kept].drawable = batch->drawable;
			++kept;
		}
		portals.ghosts = kept;
	}
	limen::renderer::backend->setPortals( view, portals );
}
bool limen::renderer::takesSeen() { return limen::renderer::backend && limen::renderer::backend->setSeen; }
void limen::renderer::setSeen( ViewId view, const ViewSeen& seen ) {
	if ( limen::renderer::takesSeen() ) limen::renderer::backend->setSeen( view, seen );
}
bool limen::renderer::outlineObjects( ViewId view, const limen::stl::vector<ObjectId>& ids, PostParams values ) {
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		auto& selected = values["selected"];
		selected.clear();
		for ( auto id : ids ) if ( auto* object = ::objectOf( id ) ) selected.emplace_back( (double) object->slot );
		if ( selected.empty() ) values.erase( "selected" );
		else values["count"] = { (double) selected.size() };
	}
	const bool any = values.count( "selected" ) > 0;
	return limen::renderer::setPost( view, "outline", any, values );
}
limen::renderer::SceneArrays limen::renderer::sceneArrays( SceneId id ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	SceneArrays arrays;
	if ( auto* s = ::sceneOf( id ) ) {
		arrays.instances = s->instances;
		arrays.drawCommands = s->drawCommands;
		arrays.objects = s->objects;
		arrays.joints = s->joints;
		arrays.vertexLights = s->vertexLights;
	}
	return arrays;
}
void limen::renderer::forgetScenes() {
	std::lock_guard<std::mutex> lock( ::mutex );
	::scenes.clear();
	::objects.assign( 1, Object{} );
	::generations.assign( 1, 1 );
	::unused.clear();
}

void limen::renderer::destroyScene( SceneId id ) {
	if ( !id ) return;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		if ( auto* s = ::sceneOf( id ) ) {
			::forget( id, *s, true );
			::scenes.erase( id );
		}
	}
	limen::renderer::backend->destroyScene( id );
}
bool limen::renderer::updateMesh( MeshId mesh, const limen::Mesh& given ) {
	const bool recorded = limen::renderer::backend->updateMesh( mesh, given );
	std::lock_guard<std::mutex> lock( ::mutex );
	for ( auto& [ id, s ] : ::scenes ) for ( auto& batch : s.batches ) {
		if ( batch.mesh != mesh || !batch.drawable ) continue;
		pod::Instance::Addresses addresses;
		if ( limen::renderer::backend->addressesOf ) limen::renderer::backend->addressesOf( batch.drawable, addresses );
		batch.addresses = addresses;
		batch.commands.clear(); // (sent whole again)
		::touch( s, batch );
	}
	return recorded;
}
void limen::renderer::destroyMesh( MeshId mesh ) {
	if ( !mesh ) return;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		for ( auto& [ id, s ] : ::scenes ) for ( auto& batch : s.batches ) {
			if ( batch.mesh != mesh ) continue;
			::undraw( batch );
			batch.wanted = false;
			batch.gone = true;
			if ( batch.objects.empty() ) batch.mesh = 0;
			::touch( s, batch );
		}
	}
	limen::renderer::backend->destroyMesh( mesh );
}
