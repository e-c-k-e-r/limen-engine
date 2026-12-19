// what a scene's entities' descriptions said that nothing claims (no JSON at runtime: every key read after load has an owner), said once as it starts
#include <uf/engine/property/unclaimed.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/settings/settings.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#include <mutex>

namespace {
	// engine.debug.properties
	struct Settings {
		bool unclaimed = false;
		bool heap = false;
		static const uf::property::Table& properties() {
			using Self = Settings;
			static const auto table = uf::property::table<Self>( "properties", {
				UF_PROPERTY( unclaimed, "unclaimed", "log unclaimed description keys on start (dev)" ),
				UF_PROPERTY( heap, "heap", "log description JSON size on start" ),
			} );
			return table;
		}
	} settings;
	static uf::StaticInitialization settingsBlock( []{ uf::settings::add( "engine.debug.properties", ::settings ); } );

}

uf::property::JsonHeap& uf::property::JsonHeap::operator+=( const JsonHeap& o ) {
	objects += o.objects; members += o.members; arrays += o.arrays; elements += o.elements; strings += o.strings;
	heapStrings += o.heapStrings; characters += o.characters; bytes += o.bytes; allocations += o.allocations;
	return *this;
}
namespace {
	// a string's own room: what it holds without the heap (libstdc++'s, 15 characters)
	constexpr size_t SMALL = 15;
	void heapOf( const ext::json::base_value& value, uf::property::JsonHeap& heap ) {
		using Base = ext::json::base_value;
		const auto past = [&]( size_t length ) { if ( length > SMALL ) { ++heap.heapStrings; heap.characters += length + 1; heap.bytes += length + 1; ++heap.allocations; } };
		if ( value.is_object() ) {
			const auto& object = value.get_ref<const Base::object_t&>();
			++heap.objects; heap.bytes += sizeof( Base::object_t ); ++heap.allocations;
			for ( const auto& [ key, member ] : object ) {
				++heap.members; heap.bytes += sizeof( Base::object_t::value_type ) + 4 * sizeof( void* ); ++heap.allocations; // (a tree's node: three links and its colour)
				past( key.size() );
				heapOf( member, heap );
			}
		} else if ( value.is_array() ) {
			const auto& array = value.get_ref<const Base::array_t&>();
			++heap.arrays; heap.bytes += sizeof( Base::array_t ); ++heap.allocations;
			heap.elements += array.size();
			if ( array.capacity() ) { heap.bytes += array.capacity() * sizeof( Base ); ++heap.allocations; }
			for ( const auto& element : array ) heapOf( element, heap );
		} else if ( value.is_string() ) {
			++heap.strings; heap.bytes += sizeof( Base::string_t ); ++heap.allocations;
			past( value.get_ref<const Base::string_t&>().size() );
		}
	}
}
uf::property::JsonHeap uf::property::jsonHeapOf( uf::Entity& entity ) {
	JsonHeap heap;
	if ( entity.hasComponent<uf::Serializer>() ) ::heapOf( (const ext::json::base_value&) entity.getComponent<uf::Serializer>(), heap );
	return heap;
}

namespace {
	uf::stl::vector<uf::property::Unclaimed>& kept() { static uf::stl::vector<uf::property::Unclaimed> list; return list; }
	// what it was loaded as, else its name
	uf::stl::string nameOf( uf::Entity& scene ) {
		const auto* said = scene.hasComponent<uf::SceneBehavior::Metadata>() ? &scene.getComponent<uf::SceneBehavior::Metadata>().name : nullptr;
		return said && !said->empty() ? *said : scene.getName();
	}
}
uf::property::Unclaimed uf::property::unclaimedIn( uf::Entity& scene ) {
	Unclaimed out;
	out.scene = ::nameOf( scene );
	const auto look = [&]( uf::Entity* entity ) {
		if ( !entity ) return;
		++out.entities;
		if ( entity->hasComponent<uf::Serializer>() ) { ++out.described; out.json += uf::property::jsonHeapOf( *entity ); }
	};
	look( &scene );
	scene.process( look );
	// (what the descriptions its entities were made from said that nothing claims, as they were built: each once)
	for ( const auto& [ key, example ] : uf::description::unclaimed() ) {
		auto& seen = out.keys[key];
		if ( !seen.count++ ) seen.example = example;
		++out.saying;
	}
	return out;
}
const uf::stl::vector<uf::property::Unclaimed>& uf::property::unclaimedOfScenes() { return ::kept(); }

void uf::property::reportUnclaimed( uf::Entity& scene ) {
#if UF_DEV_ENV
	auto report = uf::property::unclaimedIn( scene );
	if ( ::settings.unclaimed ) {
		const auto& json = report.json;
		uf::stl::string text = FMT_FORMAT( "Unclaimed keys in {}: its {} entities' descriptions say {} keys nothing claims; {} hold JSON: {} bytes in {} allocations ({} objects of {} members, {} arrays of {} elements, {} strings, {} strings past their own room of {} bytes)",
			report.scene, report.entities, report.keys.size(), report.described, json.bytes, json.allocations, json.objects, json.members, json.arrays, json.elements, json.strings, json.heapStrings, json.characters );
		uf::stl::vector<std::pair<uf::stl::string, Unclaimed::Seen>> sorted( report.keys.begin(), report.keys.end() );
		std::stable_sort( sorted.begin(), sorted.end(), []( const auto& a, const auto& b ) { return a.second.count > b.second.count; } );
		for ( const auto& [ key, seen ] : sorted ) text += FMT_FORMAT( "\n\t{} ({}: {})", key, seen.count, seen.example );
		UF_MSG_INFO( "{}", text );
	}
	::kept().emplace_back( std::move( report ) );
#endif
	// (any build)
	if ( ::settings.heap ) {
		size_t entities = 0, described = 0;
		JsonHeap json;
		const auto look = [&]( uf::Entity* entity ) {
			if ( !entity ) return;
			++entities;
			if ( !entity->hasComponent<uf::Serializer>() ) return;
			++described;
			json += uf::property::jsonHeapOf( *entity );
		};
		look( &scene );
		scene.process( look );
		UF_MSG_INFO( "JSON of {}'s entities: {} of {} hold {} bytes in {} allocations ({} objects of {} members, {} arrays of {} elements, {} strings, {} strings past their own room of {} bytes)",
			::nameOf( scene ), described, entities, json.bytes, json.allocations, json.objects, json.members, json.arrays, json.elements, json.strings, json.heapStrings, json.characters );
	}
}
