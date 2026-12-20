// how draws are laid out in the flat arrays shaders read, each place of `storage.primitives` has a fixed room (see LayoutGroup)
// a tick lays out only changed places and sends only what changed

#include <uf/engine/graph/graph.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/memory/unordered_set.h>

#include <algorithm>
#include <cstring>
#include <mutex>

#include "graph_internal.h"

using namespace graphdetail;

void graphdetail::Spans::add( size_t offset, size_t length ) {
	if ( !length ) return;
	if ( !list.empty() && list.back().first + list.back().second == offset ) {
		list.back().second += length;
		return;
	}
	list.emplace_back( offset, length );
}
void graphdetail::Spans::join( size_t gap ) {
	if ( list.size() < 2 ) return;
	std::sort( list.begin(), list.end() );
	size_t last = 0;
	for ( size_t i = 1; i < list.size(); ++i ) {
		const size_t end = list[last].first + list[last].second;
		if ( list[i].first <= end + gap ) list[last].second = std::max( end, list[i].first + list[i].second ) - list[last].first;
		else list[++last] = list[i];
	}
	list.resize( last + 1 );
}

namespace {
	// changes come from other threads than the tick's
	std::mutex layoutMutex;

	template<typename T>
	bool put( uf::stl::vector<T>& list, size_t at, const T& value, Spans& spans ) {
		if ( std::memcmp( &list[at], &value, sizeof(T) ) == 0 ) return false;
		list[at] = value;
		spans.add( at * sizeof(T), sizeof(T) );
		return true;
	}

	// draws of a key: how many, objects, and shown count (hidden are left out)
	struct Shape { uint32_t draws = 0, objects = 0, count = 0; };
	Shape shapeOf( pod::Graph::Storage& storage, const Layout& layout, const uf::stl::string& key ) {
		Shape shape;
		auto primitives = storage.primitives.map.find( key );
		if ( primitives == storage.primitives.map.end() ) return shape;
		shape.draws = primitives->second.size();
		auto grouped = storage.instances.map.find( key );
		if ( shape.draws > 0 && grouped != storage.instances.map.end() ) shape.objects = grouped->second.size() / shape.draws;
		shape.count = shape.objects;
		if ( shape.count > 0 && !layout.hidden.empty() ) {
			const auto& rows = grouped->second;
			for ( uint32_t i = 0; i < shape.objects; ++i ) if ( layout.hidden.count( rows[(size_t) i * shape.draws].objectID ) > 0 ) --shape.count;
		}
		return shape;
	}
	// The objects of a key that are shown, by their number among the key's
	void shownOf( pod::Graph::Storage& storage, const Layout& layout, const uf::stl::string& key, const Shape& shape, uf::stl::vector<uint32_t>& out ) {
		out.clear();
		if ( layout.hidden.empty() || shape.objects == 0 ) return;
		const auto& rows = storage.instances.map.find( key )->second;
		for ( uint32_t i = 0; i < shape.objects; ++i ) if ( layout.hidden.count( rows[(size_t) i * shape.draws].objectID ) == 0 ) out.push_back( i );
	}

	// Lays out the draws of the key at a place, in the room it has
	void emit( pod::Graph::Storage& storage, Layout& layout, size_t place, bool touched ) {
		auto& group = layout.groups[place];
		const auto& key = storage.primitives.keys[place];
		const auto shape = shapeOf( storage, layout, key );
		const uint32_t draws = shape.draws, count = shape.count;
		uf::stl::vector<uint32_t> shown;
		shownOf( storage, layout, key, shape, shown );

		auto primitivesIt = storage.primitives.map.find( key );
		auto groupedIt = storage.instances.map.find( key );
		auto meshIt = storage.meshes.map.find( key );

		pod::DrawCommand* commands = NULL;
		size_t commandCount = 0;
		if ( meshIt != storage.meshes.map.end() && meshIt->second.indirect.count > 0 && !meshIt->second.indirect.attributes.empty() ) {
			auto& mesh = meshIt->second;
			const auto& attribute = mesh.indirect.attributes.front();
			if ( attribute.buffer < mesh.buffers.size() ) {
				commands = (pod::DrawCommand*) mesh.buffers[attribute.buffer].data();
				commandCount = mesh.indirect.count;
			}
		}

		bool send = touched;
		group.dynamicRows.clear();
		group.dynamicTriangles.clear();
		for ( uint32_t drawID = 0; drawID < draws; ++drawID ) {
			auto& primitive = primitivesIt->second[drawID];
			const uint32_t first = group.row0 + drawID * count;

			primitive.drawCommand.instanceID = first;
			primitive.drawCommand.instances = count;
			primitive.drawCommand.total = count;
			if ( commands && drawID < commandCount ) {
				auto& command = commands[drawID];
				if ( command.instanceID != first || command.instances != count || command.total != count ) send = true;
				command.instanceID = first;
				command.instances = count;
				command.total = count;
			}
			put( layout.drawCommands, group.draw0 + drawID, primitive.drawCommand, layout.commandSpans );
			put( layout.lodMetadata, group.draw0 + drawID, primitive.lod, layout.lodSpans );

			for ( uint32_t i = 0; i < count; ++i ) {
				const uint32_t row = first + i;
				const auto& instance = groupedIt->second[( shown.empty() ? i : shown[i] ) * draws + drawID];

			#if !UF_ENV_DREAMCAST
				if ( 3 <= primitive.drawCommand.indices ) {
					auto entityIt = storage.entities.map.find( keyedID( instance.objectID ) );
					if ( entityIt != storage.entities.map.end() && entityIt->second ) {
						auto& entity = *entityIt->second;
						const bool still = entity.hasComponent<pod::Drawable>() && entity.getComponent<pod::Drawable>().overrides.still;
						if ( !( entity.getName() == "worldspawn" || entity.getName() == "skybox" || still ) && uf::gi::stopsLight( storage, instance.materialID ) ) {
							group.dynamicRows.emplace_back( row );
							group.dynamicTriangles.emplace_back( primitive.drawCommand.indices / 3 );
						}
					}
				}
			#endif

				put( layout.instances, row, instance, layout.instanceSpans );
				put( layout.addresses, row, primitive.addresses, layout.addressSpans );
				layout.emitterTriangles[row] = primitive.drawCommand.indices / 3;
				auto& flat = storage.flattenedPrimitives[row];
				flat = primitive;
				flat.instance = instance;
			}
		}

		static const pod::DrawCommand noCommand = {};
		static const pod::LODMetadata noLevels = {};
		static const pod::Instance noInstance = {};
		static const pod::Instance::Addresses noAddresses = {};
		static const pod::Primitive noPrimitive = {};
		for ( uint32_t drawID = draws; drawID < group.drawCap; ++drawID ) {
			put( layout.drawCommands, group.draw0 + drawID, noCommand, layout.commandSpans );
			put( layout.lodMetadata, group.draw0 + drawID, noLevels, layout.lodSpans );
		}
		for ( uint32_t at = draws * count; at < group.rowCap; ++at ) {
			const size_t row = group.row0 + at;
			put( layout.instances, row, noInstance, layout.instanceSpans );
			put( layout.addresses, row, noAddresses, layout.addressSpans );
			layout.emitterTriangles[row] = 0;
			storage.flattenedPrimitives[row] = noPrimitive;
		}

		group.key = key;
		group.draws = draws;
		group.count = count;
		if ( send ) layout.sendIndirect.emplace_back( uint32_t( place ) );
	}
}

Layout& graphdetail::layoutOf( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock( layoutMutex );
	if ( !storage.drawLayout.layout ) storage.drawLayout.layout = std::make_shared<Layout>();
	return *storage.drawLayout.layout;
}

void graphdetail::touchKey( Layout& layout, const uf::stl::string& key ) {
	std::lock_guard<std::mutex> lock( layoutMutex );
	layout.touched.insert( key );
}

void uf::graph::touch( pod::Graph::Storage& storage, const uf::stl::string& key ) {
	graphdetail::touchKey( graphdetail::layoutOf( storage ), key );
	storage.stale = true;
}
void uf::graph::touch( pod::Graph::Storage& storage ) {
	auto& layout = graphdetail::layoutOf( storage );
	{
		std::lock_guard<std::mutex> lock( layoutMutex );
		layout.touchedAll = true;
	}
	storage.stale = true;
}
void uf::graph::touch( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	auto& layout = graphdetail::layoutOf( storage );
	{
		std::lock_guard<std::mutex> lock( layoutMutex );
		for ( auto& name : graph.primitives ) layout.touched.insert( name );
	}
	storage.stale = true;
}

void graphdetail::refreshLayout( pod::Graph::Storage& storage, Layout& layout ) {
	uf::stl::unordered_set<uf::stl::string> touched;
	bool touchedAll = false;
	{
		std::lock_guard<std::mutex> lock( layoutMutex );
		touched.swap( layout.touched );
		touchedAll = layout.touchedAll;
		layout.touchedAll = false;
	}

	const size_t places = storage.primitives.keys.size();
	layout.groups.resize( places );
	struct Plan { bool dirty = false, touched = false; };
	uf::stl::vector<Plan> plans( places );
	uint32_t draw0 = 0, row0 = 0;
	for ( size_t place = 0; place < places; ++place ) {
		auto& group = layout.groups[place];
		const auto& key = storage.primitives.keys[place];
		const auto shape = shapeOf( storage, layout, key );
		const uint32_t rows = shape.draws * shape.count;
		uint32_t drawCap = group.drawCap, rowCap = group.rowCap;
		if ( shape.draws > drawCap ) drawCap = drawCap ? std::max( shape.draws, drawCap + drawCap / 2 ) : shape.draws;
		if ( rows > rowCap ) rowCap = rowCap ? std::max( rows, rowCap + rowCap / 2 ) : rows;

		auto& plan = plans[place];
		plan.touched = touchedAll || ( !touched.empty() && touched.count( key ) > 0 );
		plan.dirty = plan.touched || group.key != key || group.draws != shape.draws || group.count != shape.count || group.drawCap != drawCap || group.rowCap != rowCap || group.draw0 != draw0 || group.row0 != row0;
		group.drawCap = drawCap; group.rowCap = rowCap;
		group.draw0 = draw0; group.row0 = row0;
		draw0 += drawCap; row0 += rowCap;
	}

	const auto size = []( auto& list, size_t total, Spans* spans ) {
		using T = typename std::decay_t<decltype( list )>::value_type;
		const size_t before = list.size();
		list.resize( total );
		if ( spans && total > before ) spans->add( before * sizeof(T), ( total - before ) * sizeof(T) );
	};
	size( layout.instances, row0, &layout.instanceSpans );
	size( layout.addresses, row0, &layout.addressSpans );
	size( layout.emitterTriangles, row0, NULL );
	size( layout.drawCommands, draw0, &layout.commandSpans );
	size( layout.lodMetadata, draw0, &layout.lodSpans );
	storage.flattenedPrimitives.resize( row0 );

	layout.sendIndirect.clear();
	int64_t laid = 0;
	for ( size_t place = 0; place < places; ++place ) {
		if ( !plans[place].dirty ) continue;
		emit( storage, layout, place, plans[place].touched );
		++laid;
	}
	uf::profile::count( "graph draws laid out", laid );
	uf::profile::count( "graph draws kept", int64_t( places ) - laid );

	layout.dynamicInstances.clear();
	layout.dynamicTriangles.clear();
	for ( auto& group : layout.groups ) {
		layout.dynamicInstances.insert( layout.dynamicInstances.end(), group.dynamicRows.begin(), group.dynamicRows.end() );
		layout.dynamicTriangles.insert( layout.dynamicTriangles.end(), group.dynamicTriangles.begin(), group.dynamicTriangles.end() );
	}
}

bool graphdetail::sendLayout( pod::Graph::Storage& storage, Layout& layout ) {
	using A = uf::renderer::SceneArray;
	const auto send = [&]( A array, const auto& list, Spans& spans ) {
		using T = typename std::decay_t<decltype( list )>::value_type;
		bool made = false;
		if ( !list.empty() ) {
			if ( !layout.uploaded ) made = graphdetail::upload( storage, array, (const void*) list.data(), list.size() * sizeof(T) );
			else if ( !spans.empty() ) {
				spans.join( 256 );
				made = graphdetail::upload( storage, array, (const void*) list.data(), list.size() * sizeof(T), &spans.list );
			}
		}
		spans.clear();
		return made;
	};
	bool rebuild = false;
	rebuild = send( A::INSTANCES, layout.instances, layout.instanceSpans ) || rebuild;
	rebuild = send( A::ADDRESSES, layout.addresses, layout.addressSpans ) || rebuild;
	rebuild = send( A::DRAW_COMMANDS, layout.drawCommands, layout.commandSpans ) || rebuild;
	rebuild = send( A::LOD_METADATA, layout.lodMetadata, layout.lodSpans ) || rebuild;
	return rebuild;
}

void graphdetail::sendIndirect( pod::Graph::Storage& storage, Layout& layout ) {
	for ( const uint32_t place : layout.sendIndirect ) {
		if ( place >= storage.primitives.keys.size() ) continue;
		const auto& key = storage.primitives.keys[place];
		auto meshIt = storage.meshes.map.find( key );
		auto groupedIt = storage.instances.map.find( key );
		if ( meshIt == storage.meshes.map.end() || groupedIt == storage.instances.map.end() || groupedIt->second.empty() ) continue;
		auto& mesh = meshIt->second;
		if ( mesh.indirect.count == 0 || mesh.indirect.attributes.empty() ) continue;
		auto id = layout.meshIds.find( key );
		if ( id != layout.meshIds.end() ) uf::renderer::updateDraws( id->second, mesh ); // (each drawable of it: Vulkan its indirect buffer, GL records again)
	}
	uf::profile::count( "graph indirect sent", int64_t( layout.sendIndirect.size() ) );
	layout.sendIndirect.clear();
}

bool graphdetail::upload( pod::Graph::Storage& storage, uf::renderer::SceneArray array, const void* data, size_t bytes, const uf::stl::vector<std::pair<size_t, size_t>>* ranges ) {
	if ( !ranges ) return uf::renderer::uploadArray( storage.scene, array, data, bytes );
	static thread_local uf::stl::vector<uf::renderer::ByteRange> changed;
	changed.clear();
	for ( auto& range : *ranges ) changed.emplace_back( uf::renderer::ByteRange{ range.first, range.second } );
	return uf::renderer::uploadArray( storage.scene, array, data, bytes, changed );
}
bool graphdetail::sendDifferences( pod::Graph::Storage& storage, uf::renderer::SceneArray array, const void* held, size_t heldBytes, const void* fresh, size_t bytes, bool known ) {
	if ( !bytes ) return false;
	if ( !known || heldBytes != bytes ) return graphdetail::upload( storage, array, fresh, bytes );
	constexpr size_t block = 64;
	const auto* a = static_cast<const uint8_t*>( held );
	const auto* b = static_cast<const uint8_t*>( fresh );
	Spans spans;
	for ( size_t at = 0; at < bytes; at += block ) {
		const size_t length = std::min( block, bytes - at );
		if ( std::memcmp( a + at, b + at, length ) != 0 ) spans.add( at, length );
	}
	if ( spans.empty() ) return false;
	spans.join( 256 );
	return graphdetail::upload( storage, array, fresh, bytes, &spans.list );
}

#include <uf/engine/graph/visibility.h>
#include <uf/engine/graph/residency.h>

bool uf::graph::setHidden( pod::Graph& graph, pod::Node& node, bool hidden ) {
	if ( node.object < 0 || node.mesh < 0 || node.mesh >= (int32_t) graph.primitives.size() ) return false;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto& layout = graphdetail::layoutOf( storage );
	if ( !hidden ) {
		auto given = node.mesh < (int32_t) graph.meshes.size() ? layout.meshes.find( graph.meshes[node.mesh] ) : layout.meshes.end();
		if ( given != layout.meshes.end() ) {
			layout.wanted.insert( (uint32_t) node.object );
			if ( given->second == uf::graph::MESH_EVICTED ) given->second = uf::graph::MESH_LOADING;
			storage.stale = true;
			return false;
		}
	} else layout.wanted.erase( (uint32_t) node.object );
	const bool changed = hidden ? layout.hidden.insert( (uint32_t) node.object ).second : layout.hidden.erase( (uint32_t) node.object ) > 0;
	if ( changed ) uf::graph::touch( storage, graph.primitives[node.mesh] );
	return changed;
}
bool uf::graph::isHidden( pod::Graph& graph, const pod::Node& node ) {
	if ( node.object < 0 ) return false;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	return graphdetail::layoutOf( storage ).hidden.count( (uint32_t) node.object ) > 0;
}
size_t uf::graph::hiddenCount( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock( *storage.mutex );
	return graphdetail::layoutOf( storage ).hidden.size();
}
