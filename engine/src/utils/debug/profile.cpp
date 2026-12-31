#include <limen/utils/debug/profile.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/time/time.h>
#include <limen/utils/math/hash.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#if defined(__linux__)
	#include <pthread.h>
	#include <execinfo.h>
	#include <dlfcn.h>
	#include <cxxabi.h>
#endif
#if LIMEN_ENV_DREAMCAST
	#include <dc/perfctr.h>
#endif

bool limen::profile::enabled = false;

namespace {
	struct Event { uint64_t start, end; const char* name; };

#if LIMEN_ENV_DREAMCAST
	// (the Dreamcast's) what the SH4's second performance counter counts through each zone (its first is KallistiOS's clock), shown beside the zone's time:
	// cycles the pipeline waited (as ms), or how many. It counts whatever ran meanwhile, as a zone's time does
	struct HardwareEvent { const char* name; perf_cntr_event_t mode; bool cycles; };
	constexpr HardwareEvent hardwareEvents[] = {
		{ "data stalls", PMCR_PIPELINE_FREEZE_BY_DCACHE_MISS_MODE, true },
		{ "instruction stalls", PMCR_PIPELINE_FREEZE_BY_ICACHE_MISS_MODE, true },
		{ "fpu stalls", PMCR_PIPELINE_FREEZE_BY_FPU_MODE, true },
		{ "data misses", PMCR_OPERAND_CACHE_MISS_MODE, false },
		{ "instruction misses", PMCR_INSTRUCTION_CACHE_MISS_MODE, false },
		{ "instructions", PMCR_INSTRUCTION_ISSUED_MODE, false },
	};
	constexpr double MS_PER_CYCLE = 5.0e-6; // (200 MHz)
	const HardwareEvent* hardwareEvent = NULL;
	uint32_t hardwareGeneration = 0; // (one more each time the counter is set: a zone open across that counts nothing)
	FORCE_INLINE uint32_t counted() { return hardwareEvent ? (uint32_t) perf_cntr_count( PRFC1 ) : 0; }
	// the count as each open zone of this thread began (its innermost last), and the counter's generation then
	struct CountedAt { uint32_t count, generation; };
	thread_local CountedAt countedAt[32];
	thread_local uint32_t countedDepth = 0;
#endif

	struct Buffer {
	#if LIMEN_ENV_DREAMCAST
		static constexpr size_t capacity = 1 << 13; // (a thread's ring: 24 bytes an event, of 16 MB)
	#else
		static constexpr size_t capacity = 1 << 14;
	#endif
		std::mutex mutex;
		std::vector<Event> events = std::vector<Event>( capacity );
		// each zone's calls and time since the last reset, by name pointer: the summary's, however many the ring still holds (the ring is for spans and dump)
		struct ZoneRow { const char* name = nullptr; uint64_t calls = 0, ns = 0, most = 0, counted = 0; };
		static constexpr size_t zoneSlots = 256;
		ZoneRow zones[zoneSlots];
		void tally( const char* zone, uint64_t ns, uint64_t counted ) {
			size_t slot = ( (uintptr_t) zone >> 2 ) % zoneSlots;
			for ( size_t probe = 0; probe < zoneSlots; ++probe, slot = ( slot + 1 ) % zoneSlots ) {
				auto& row = zones[slot];
				if ( row.name && row.name != zone ) continue;
				row.name = zone;
				++row.calls; row.ns += ns; row.most = std::max( row.most, ns ); row.counted += counted;
				return;
			}
		}
		// allocations by the innermost zone, keyed by name pointer (open addressing, the hook can't allocate)
		struct AllocationRow { std::atomic<const char*> name{ nullptr }; std::atomic<uint64_t> count{ 0 }, bytes{ 0 }; };
		static constexpr size_t allocationSlots = 256;
		AllocationRow allocations[allocationSlots];
		// call stacks of one in every `sampleEvery` allocations, by hash
		struct SiteRow { std::atomic<uint64_t> hash{ 0 }; std::atomic<uint64_t> samples{ 0 }, bytes{ 0 }; void* frames[16] = {}; const char* zone = nullptr; };
	#if LIMEN_ENV_DREAMCAST
		static constexpr size_t siteSlots = 1; // (no backtraces there)
	#else
		static constexpr size_t siteSlots = 512;
	#endif
		static constexpr uint32_t sampleEvery = 64;
		SiteRow sites[siteSlots];
		uint32_t sampleCounter = 0;
		// time per behavior tick by function, same scheme as allocations
		struct BehaviorRow { std::atomic<const void*> function{ nullptr }; std::atomic<uint64_t> calls{ 0 }, ns{ 0 }; };
		static constexpr size_t behaviorSlots = 64;
		BehaviorRow behaviors[behaviorSlots];
		size_t head = 0; // total events ever written
		int id = 0;
		std::string name;
	};
	std::mutex buffersMutex;
	std::vector<Buffer*> buffers;
	thread_local const char* currentZone = nullptr; // the innermost zone open on this thread

	Buffer& local() {
		thread_local Buffer* buffer = nullptr;
		if ( !buffer ) {
			buffer = new Buffer;
			std::lock_guard<std::mutex> lock( buffersMutex );
			buffer->id = (int) buffers.size();
			buffer->name = "thread " + std::to_string( buffer->id );
		#if defined(__linux__)
			char name[32] = {};
			if ( pthread_getname_np( pthread_self(), name, sizeof(name) ) == 0 && name[0] ) buffer->name = name;
		#endif
			buffers.push_back( buffer );
		}
		return *buffer;
	}

	// zones in time order per thread, oldest first
	template<typename F> void forEachEvent( F&& fun ) {
		std::lock_guard<std::mutex> lock( buffersMutex );
		for ( auto* b : buffers ) {
			std::lock_guard<std::mutex> inner( b->mutex );
			size_t count = std::min( b->head, Buffer::capacity );
			for ( size_t i = b->head - count; i < b->head; ++i ) fun( *b, b->events[i % Buffer::capacity] );
		}
	}

	// frame timing
	constexpr size_t frameCapacity = 1 << 12;
	std::mutex frameMutex;
	std::vector<double> frameMs( frameCapacity ); // ms
	size_t frameHead = 0;
	uint64_t latestFrame = 0, frameBefore = 0;
	uint64_t zonesSinceFrames = 0;
	size_t framesWhileEnabled = 0;

	std::string json( const char* s ) {
		std::string out;
		for ( ; *s; ++s ) { if ( *s == '"' || *s == '\\' ) out += '\\'; out += *s; }
		return out;
	}
}

uint64_t limen::profile::now() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>( std::chrono::steady_clock::now().time_since_epoch() ).count();
}

void limen::profile::record( const char* name, uint64_t start, uint64_t end ) {
	uint64_t through = 0;
#if LIMEN_ENV_DREAMCAST
	if ( countedDepth && countedDepth <= std::size( countedAt ) && countedAt[countedDepth - 1].generation == hardwareGeneration ) through = (uint32_t) ( counted() - countedAt[countedDepth - 1].count );
#endif
	auto& b = local();
	std::lock_guard<std::mutex> lock( b.mutex );
	b.events[b.head++ % Buffer::capacity] = { start, end, name };
	b.tally( name, end - start, through );
}

uint64_t limen::profile::allocations() {
	uint64_t total = 0;
	std::lock_guard<std::mutex> lock( buffersMutex );
	for ( auto* b : buffers ) for ( auto& row : b->allocations ) total += row.count.load( std::memory_order_relaxed );
	return total;
}
const char* limen::profile::enter( const char* name ) {
	const char* previous = currentZone;
	currentZone = name;
#if LIMEN_ENV_DREAMCAST
	if ( countedDepth < std::size( countedAt ) ) countedAt[countedDepth] = { counted(), hardwareGeneration };
	++countedDepth;
#endif
	return previous;
}
void limen::profile::leave( const char* previous ) {
	currentZone = previous;
#if LIMEN_ENV_DREAMCAST
	if ( countedDepth ) --countedDepth;
#endif
}
void limen::profile::allocation( size_t bytes ) {
	if ( !enabled ) return;
	auto& b = local();
	const char* zone = currentZone ? currentZone : "(outside any zone)";
	size_t slot = ( (uintptr_t) zone >> 4 ) % Buffer::allocationSlots;
	for ( size_t probe = 0; probe < Buffer::allocationSlots; ++probe, slot = ( slot + 1 ) % Buffer::allocationSlots ) {
		auto& row = b.allocations[slot];
		const char* current = row.name.load( std::memory_order_relaxed );
		if ( current && current != zone ) continue;
		if ( !current ) row.name.store( zone, std::memory_order_relaxed );
		row.count.fetch_add( 1, std::memory_order_relaxed );
		row.bytes.fetch_add( bytes, std::memory_order_relaxed );
		break;
	}
#if defined(__linux__)
	if ( ++b.sampleCounter % Buffer::sampleEvery == 0 ) {
		void* frames[18];
		int count = backtrace( frames, 18 );
		if ( count > 2 ) {
			uint64_t hash = limen::algo::fnv1a_bytes<uint64_t>( frames + 2, ( count - 2 ) * sizeof( void* ) );
			hash |= 1;
			size_t at = hash % Buffer::siteSlots;
			for ( size_t probe = 0; probe < Buffer::siteSlots; ++probe, at = ( at + 1 ) % Buffer::siteSlots ) {
				auto& site = b.sites[at];
				uint64_t current = site.hash.load( std::memory_order_relaxed );
				if ( current && current != hash ) continue;
				if ( !current ) { for ( int i = 2; i < count && i < 18; ++i ) site.frames[i - 2] = frames[i]; site.zone = zone; site.hash.store( hash, std::memory_order_relaxed ); }
				site.samples.fetch_add( 1, std::memory_order_relaxed );
				site.bytes.fetch_add( bytes, std::memory_order_relaxed );
				break;
			}
		}
	}
#endif
}

const char* limen::profile::intern( const limen::stl::string& name ) {
	static std::mutex mutex; static std::map<std::string, std::unique_ptr<std::string>> names;
	std::lock_guard<std::mutex> lock( mutex );
	auto& slot = names[name.c_str()];
	if ( !slot ) slot = std::make_unique<std::string>( name.c_str() );
	return slot->c_str();
}

namespace {
	std::mutex behaviorNamesMutex;
	std::unordered_map<const void*, std::string> behaviorNames;
}
void limen::profile::behaviorName( const void* function, const char* name ) {
	std::lock_guard<std::mutex> lock( behaviorNamesMutex );
	behaviorNames[function] = name;
}
void limen::profile::behavior( const void* function, uint64_t ns ) {
	if ( !enabled ) return;
	auto& b = local();
	size_t slot = ( (uintptr_t) function >> 4 ) % Buffer::behaviorSlots;
	for ( size_t probe = 0; probe < Buffer::behaviorSlots; ++probe, slot = ( slot + 1 ) % Buffer::behaviorSlots ) {
		auto& row = b.behaviors[slot];
		const void* current = row.function.load( std::memory_order_relaxed );
		if ( current && current != function ) continue;
		if ( !current ) row.function.store( function, std::memory_order_relaxed );
		row.calls.fetch_add( 1, std::memory_order_relaxed );
		row.ns.fetch_add( ns, std::memory_order_relaxed );
		break;
	}
	// (a long one in the rings as well, by its name: what a hitch's "scene serial behaviors" was)
	if ( ns >= 500000 ) {
		const char* name = "behavior";
		{ std::lock_guard<std::mutex> lock( behaviorNamesMutex ); if ( auto it = behaviorNames.find( function ); it != behaviorNames.end() ) name = it->second.c_str(); }
		const uint64_t end = now();
		std::lock_guard<std::mutex> lock( b.mutex );
		b.events[b.head++ % Buffer::capacity] = { end - ns, end, name };
	}
}

void limen::profile::gpu( const char* name, double ms ) {
	if ( !enabled ) return;
	static Buffer* track = [] { auto* b = new Buffer; std::lock_guard<std::mutex> lock( buffersMutex ); b->id = (int) buffers.size(); b->name = "gpu"; buffers.push_back( b ); return b; }();
	uint64_t end = now(), dur = (uint64_t)( ms * 1e6 );
	std::lock_guard<std::mutex> lock( track->mutex );
	track->events[track->head++ % Buffer::capacity] = { end - dur, end, name };
	track->tally( name, dur, 0 );
}

namespace {
	std::mutex counterMutex;
	std::map<std::string, int64_t> counters;
}
void limen::profile::count( const char* name, int64_t amount ) {
	if ( !enabled ) return;
	std::lock_guard<std::mutex> lock( counterMutex );
	counters[name] += amount;
}

namespace {
	// `profile hitch <ms> [file]`: a frame that took longer, every thread's zones through it of half a millisecond or more, appended to the file
	// (a stall that comes now and then, gone from the rings before a dump: what each thread was doing as it happened)
	std::atomic<double> hitchMs{ 0.0 };
	std::string hitchPath = "hitches.txt";
	std::atomic<size_t> hitchCount{ 0 };
	void hitched( uint64_t from, uint64_t to );
}
void limen::profile::frame() {
	uint64_t t = now();
	uint64_t from = 0;
	{
		std::lock_guard<std::mutex> lock( frameMutex );
		if ( latestFrame ) frameMs[frameHead++ % frameCapacity] = ( t - latestFrame ) / 1e6;
		frameBefore = latestFrame;
		latestFrame = t;
		if ( enabled ) ++framesWhileEnabled;
		from = frameBefore;
	}
	const double most = hitchMs.load();
	if ( enabled && most > 0.0 && from && ( t - from ) / 1e6 > most ) ::hitched( from, t );
}

void limen::profile::spans( uint64_t from, uint64_t to, const std::function<void( const limen::stl::string& thread, const Span& span )>& visit ) {
	std::lock_guard<std::mutex> lock( buffersMutex );
	for ( auto* b : buffers ) {
		std::lock_guard<std::mutex> inner( b->mutex );
		const size_t count = std::min( b->head, Buffer::capacity );
		// a thread's zones are written as they end, so the newest end last
		for ( size_t i = b->head; i > b->head - count; --i ) {
			const auto& e = b->events[( i - 1 ) % Buffer::capacity];
			if ( e.end < from ) break;
			if ( e.start <= to ) visit( b->name, { e.name, e.start, e.end } );
		}
	}
}
limen::stl::vector<double> limen::profile::frameTimes( size_t count ) {
	std::lock_guard<std::mutex> lock( frameMutex );
	count = std::min( { count, frameHead, frameCapacity } );
	limen::stl::vector<double> out;
	out.reserve( count );
	for ( size_t i = frameHead - count; i < frameHead; ++i ) out.emplace_back( frameMs[i % frameCapacity] );
	return out;
}
void limen::profile::nameThread( const limen::stl::string& name ) {
	auto& b = local();
	std::lock_guard<std::mutex> lock( buffersMutex );
	b.name = name;
}
namespace {
	void hitched( uint64_t from, uint64_t to ) {
		struct Row { std::string thread; const char* name; uint64_t start, end; };
		std::vector<Row> rows;
		limen::profile::spans( from, to, [&]( const limen::stl::string& thread, const limen::profile::Span& span ) {
			if ( span.end - span.start >= 500000 ) rows.push_back( { thread.c_str(), span.name, span.start, span.end } );
		} );
		std::sort( rows.begin(), rows.end(), []( const Row& a, const Row& b ) { return a.thread != b.thread ? a.thread < b.thread : a.start < b.start; } );
		FILE* f = fopen( hitchPath.c_str(), "ab" );
		if ( !f ) return;
		fprintf( f, "hitch %zu: frame %zu took %.2f ms\n", ++hitchCount, (size_t) limen::time::frame, ( to - from ) / 1e6 );
		for ( const auto& row : rows ) fprintf( f, "  %-16s at %8.2f ms for %7.2f ms  %s\n", row.thread.c_str(), ( (double) row.start - (double) from ) / 1e6, ( row.end - row.start ) / 1e6, row.name );
		fclose( f );
	}
}
bool limen::profile::lastFrame( uint64_t& start, uint64_t& end ) {
	std::lock_guard<std::mutex> lock( frameMutex );
	if ( !frameBefore ) return false;
	start = frameBefore; end = latestFrame;
	return true;
}

namespace {
	std::string summary() {
		struct Row { uint64_t calls = 0, counted = 0; double total = 0, max = 0; };
		std::map<std::string, Row> rows;
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) {
				std::lock_guard<std::mutex> inner( b->mutex );
				for ( const auto& zone : b->zones ) {
					if ( !zone.name || !zone.calls ) continue;
					auto& r = rows[zone.name]; r.calls += zone.calls; r.total += zone.ns / 1e6; r.max = std::max( r.max, zone.most / 1e6 ); r.counted += zone.counted;
				}
			}
		}
		size_t frames; { std::lock_guard<std::mutex> lock( frameMutex ); frames = framesWhileEnabled; }
		std::vector<std::pair<std::string, Row>> sorted( rows.begin(), rows.end() );
		std::sort( sorted.begin(), sorted.end(), []( auto& a, auto& b ) { return a.second.total > b.second.total; } );
		std::string out = fmt::format( "{} zones, {} frames while recording (totals are inclusive of nested zones)\n", sorted.size(), frames );
		std::string column;
	#if LIMEN_ENV_DREAMCAST
		if ( hardwareEvent ) column = fmt::format( "{} {}", hardwareEvent->name, hardwareEvent->cycles ? "ms/frame" : "/frame" );
	#endif
		out += fmt::format( "{:<36} {:>8} {:>10} {:>9} {:>9} {:>10}  {}\n", "zone", "calls", "total ms", "mean ms", "max ms", "ms/frame", column );
		for ( auto& [name, r] : sorted ) {
			out += fmt::format( "{:<36} {:>8} {:>10.2f} {:>9.4f} {:>9.3f} {:>10.4f}", name, r.calls, r.total, r.total / r.calls, r.max, frames ? r.total / frames : 0.0 );
		#if LIMEN_ENV_DREAMCAST
			if ( hardwareEvent && frames ) out += hardwareEvent->cycles ? fmt::format( "  {:>10.4f}", r.counted * MS_PER_CYCLE / frames ) : fmt::format( "  {:>10.1f}", (double) r.counted / frames );
		#endif
			out += "\n";
		}
		return out;
	}

	// (the Dreamcast's) what the second performance counter counts through each zone: one of hardwareEvents by name, "off", or none (what there is)
	std::string counter( const std::string& name ) {
	#if LIMEN_ENV_DREAMCAST
		if ( name == "off" ) { perf_cntr_stop( PRFC1 ); hardwareEvent = NULL; ++hardwareGeneration; return "counter off"; }
		for ( const auto& event : hardwareEvents ) {
			if ( name != event.name ) continue;
			hardwareEvent = &event;
			++hardwareGeneration;
			perf_cntr_start( PRFC1, event.mode, PMCR_COUNT_CPU_CYCLES );
			return fmt::format( "counting {}", event.name );
		}
		std::string out = "counters: off";
		for ( const auto& event : hardwareEvents ) out += fmt::format( ", {}", event.name );
		return out;
	#else
		return "no hardware counters here";
	#endif
	}

	std::string counterReport() {
		size_t frames; { std::lock_guard<std::mutex> lock( frameMutex ); frames = framesWhileEnabled; }
		std::lock_guard<std::mutex> lock( counterMutex );
		std::string out = fmt::format( "{} counters over {} frames\n{:<36} {:>12} {:>12}\n", counters.size(), frames, "counter", "total", "per frame" );
		for ( auto& [name, total] : counters ) out += fmt::format( "{:<36} {:>12} {:>12.2f}\n", name, total, frames ? (double) total / frames : 0.0 );
		return out;
	}

	std::string sampledSites( size_t frames, const std::string& filter ) {
	#if defined(__linux__)
		struct Site { void* frames[16] = {}; const char* zone = nullptr; uint64_t samples = 0, bytes = 0; };
		std::map<uint64_t, Site> sites;
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) for ( auto& row : b->sites ) {
				uint64_t hash = row.hash.load( std::memory_order_relaxed );
				if ( !hash || !row.samples.load( std::memory_order_relaxed ) ) continue;
				auto& s = sites[hash]; std::copy( std::begin( row.frames ), std::end( row.frames ), std::begin( s.frames ) ); s.zone = row.zone;
				s.samples += row.samples.load( std::memory_order_relaxed ); s.bytes += row.bytes.load( std::memory_order_relaxed );
			}
		}
		std::vector<Site> sorted; for ( auto& [hash, s] : sites ) sorted.push_back( s );
		std::sort( sorted.begin(), sorted.end(), []( auto& a, auto& b ) { return a.samples > b.samples; } );
		auto name = []( void* address ) -> std::string {
			Dl_info info;
			if ( !dladdr( address, &info ) ) return fmt::format( "{}", address );
			int status = 0; char* demangled = info.dli_sname ? abi::__cxa_demangle( info.dli_sname, nullptr, nullptr, &status ) : nullptr;
			std::string out = demangled ? demangled : ( info.dli_sname ? info.dli_sname : "(local)" );
			free( demangled );
			out = out.size() > 90 ? out.substr( 0, 87 ) + "..." : out;
			// module and offset for `addr2line -C -i -f -e <module> <offset>`
			const char* module = info.dli_fname ? strrchr( info.dli_fname, '/' ) : nullptr;
			return fmt::format( "{} [{}+0x{:x}]", out, module ? module + 1 : "?", (uintptr_t) address - (uintptr_t) info.dli_fbase );
		};
		std::string out = fmt::format( "\nbiggest allocation sites{} (1 in {} sampled, counts scaled; the frames are the call stack, innermost first)\n", filter.empty() ? "" : " through '" + filter + "'", Buffer::sampleEvery );
		size_t shown = 0;
		for ( size_t i = 0; i < sorted.size() && shown < ( filter.empty() ? 14 : 40 ); ++i ) {
			std::string text; bool matches = filter.empty() || ( sorted[i].zone && std::string( sorted[i].zone ).find( filter ) != std::string::npos );
			text = fmt::format( "      in zone '{}'\n", sorted[i].zone ? sorted[i].zone : "(none)" );
			for ( int f = 0; f < 16 && sorted[i].frames[f]; ++f ) {
				std::string n = name( sorted[i].frames[f] );
				if ( !filter.empty() && n.find( filter ) != std::string::npos ) matches = true;
				if ( f < 6 ) text += fmt::format( "      {}\n", n );
			}
			if ( !matches ) continue;
			++shown;
			out += fmt::format( "{:>10.1f} allocs/frame {:>10.1f} KiB/frame\n", frames ? (double) sorted[i].samples * Buffer::sampleEvery / frames : 0.0, frames ? sorted[i].bytes * (double) Buffer::sampleEvery / 1024.0 / frames : 0.0 ) + text;
		}
		return out;
	#else
		return "";
	#endif
	}

	std::string behaviorReport() {
		size_t frames; { std::lock_guard<std::mutex> lock( frameMutex ); frames = framesWhileEnabled; }
		struct Row { uint64_t calls = 0, ns = 0; };
		std::map<const void*, Row> rows;
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) for ( auto& row : b->behaviors ) {
				const void* function = row.function.load( std::memory_order_relaxed );
				if ( !function || !row.calls.load( std::memory_order_relaxed ) ) continue;
				auto& r = rows[function]; r.calls += row.calls.load( std::memory_order_relaxed ); r.ns += row.ns.load( std::memory_order_relaxed );
			}
		}
		// name of each key (symbol, or where a Lua closure is defined), same names added up
		struct Named { Row row; size_t instances = 0; };
		std::map<std::string, Named> byName;
		for ( auto& [function, r] : rows ) {
			std::string name = fmt::format( "{}", function );
			bool named = false; { std::lock_guard<std::mutex> lock( behaviorNamesMutex ); auto it = behaviorNames.find( function ); if ( it != behaviorNames.end() ) { name = it->second; named = true; } }
		#if defined(__linux__)
			Dl_info info;
			if ( !named && dladdr( function, &info ) ) {
				int status = 0; char* demangled = info.dli_sname ? abi::__cxa_demangle( info.dli_sname, nullptr, nullptr, &status ) : nullptr;
				if ( demangled || info.dli_sname ) name = demangled ? demangled : info.dli_sname;
				else { const char* module = info.dli_fname ? strrchr( info.dli_fname, '/' ) : nullptr; name = fmt::format( "(local) {}+0x{:x}", module ? module + 1 : "?", (uintptr_t) function - (uintptr_t) info.dli_fbase ); }
				free( demangled );
			}
		#endif
			if ( name.size() > 64 ) name = name.substr( 0, 61 ) + "...";
			auto& n = byName[name]; n.row.calls += r.calls; n.row.ns += r.ns; ++n.instances;
		}
		std::vector<std::pair<std::string, Named>> sorted( byName.begin(), byName.end() );
		std::sort( sorted.begin(), sorted.end(), []( auto& a, auto& b ) { return a.second.row.ns > b.second.row.ns; } );
		std::string out = fmt::format( "{} behaviors over {} frames (time inside each tick function, summed over the threads that ran it; a behavior that ticks on workers adds up past the wall time)\n", sorted.size(), frames );
		out += fmt::format( "{:<64} {:>5} {:>9} {:>10} {:>10} {:>10}\n", "behavior", "n", "calls", "total ms", "us/call", "ms/frame" );
		for ( auto& [name, n] : sorted ) {
			double ms = n.row.ns / 1e6;
			out += fmt::format( "{:<64} {:>5} {:>9} {:>10.2f} {:>10.3f} {:>10.4f}\n", name, n.instances, n.row.calls, ms, n.row.calls ? n.row.ns / 1e3 / n.row.calls : 0.0, frames ? ms / frames : 0.0 );
		}
		return out;
	}

	std::string allocationReport( const std::string& filter ) {
		size_t frames; { std::lock_guard<std::mutex> lock( frameMutex ); frames = framesWhileEnabled; }
		struct Row { uint64_t count = 0, bytes = 0; };
		std::map<std::string, Row> rows;
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) for ( auto& row : b->allocations ) {
				const char* name = row.name.load( std::memory_order_relaxed );
				if ( !name || !row.count.load( std::memory_order_relaxed ) ) continue;
				auto& r = rows[name]; r.count += row.count.load( std::memory_order_relaxed ); r.bytes += row.bytes.load( std::memory_order_relaxed );
			}
		}
		std::vector<std::pair<std::string, Row>> sorted( rows.begin(), rows.end() );
		std::sort( sorted.begin(), sorted.end(), []( auto& a, auto& b ) { return a.second.count > b.second.count; } );
		uint64_t total = 0; for ( auto& [name, r] : sorted ) total += r.count;
		std::string out = fmt::format( "{} allocations over {} frames, by the innermost zone open when they were made (an allocation inside a nested zone is counted against that zone only)\n{:<36} {:>10} {:>10} {:>12}\n", total, frames, "zone", "allocs", "KiB", "allocs/frame" );
		for ( auto& [name, r] : sorted ) out += fmt::format( "{:<36} {:>10} {:>10.1f} {:>12.2f}\n", name, r.count, r.bytes / 1024.0, frames ? (double) r.count / frames : 0.0 );
		// and by thread (the zones of one thread are not open on another: a worker running a task has none)
		out += fmt::format( "\n{:<36} {:>10} {:>10} {:>12}\n", "thread", "allocs", "KiB", "allocs/frame" );
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) {
				uint64_t count = 0, bytes = 0;
				for ( auto& row : b->allocations ) { count += row.count.load( std::memory_order_relaxed ); bytes += row.bytes.load( std::memory_order_relaxed ); }
				if ( count ) out += fmt::format( "{:<36} {:>10} {:>10.1f} {:>12.2f}\n", b->name, count, bytes / 1024.0, frames ? (double) count / frames : 0.0 );
			}
		}
		out += sampledSites( frames, filter );
		return out;
	}

	std::string frames() {
		std::vector<double> v;
		{ std::lock_guard<std::mutex> lock( frameMutex ); v.assign( frameMs.begin(), frameMs.begin() + std::min( frameHead, frameCapacity ) ); }
		if ( v.empty() ) return "no frames recorded yet";
		std::vector<double> s = v; std::sort( s.begin(), s.end() );
		auto pct = [&]( double p ) { return s[std::min( s.size() - 1, (size_t)( p * s.size() ) )]; };
		double mean = 0; for ( double x : v ) mean += x; mean /= v.size();
		size_t hitches = 0; for ( double x : v ) if ( x > 2 * pct( 0.5 ) ) ++hitches;
		return fmt::format( "frames={} (last {}) mean={:.3f}ms p50={:.3f} p95={:.3f} p99={:.3f} max={:.3f} hitches(>2x median)={}", v.size(), frameCapacity, mean, pct( 0.5 ), pct( 0.95 ), pct( 0.99 ), s.back(), hitches );
	}

	std::string dump( std::string path ) {
		if ( path.empty() ) path = fmt::format( "profile_{}.json", limen::time::frame );
		FILE* f = fopen( path.c_str(), "wb" );
		if ( !f ) return "error: cannot open " + path;
		uint64_t origin = ~0ull; size_t count = 0;
		forEachEvent([&]( Buffer&, const Event& e ) { origin = std::min( origin, e.start ); ++count; });
		fputs( "{\"traceEvents\":[\n", f );
		bool first = true;
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) { fprintf( f, "%s{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"%s\"}}", first ? "" : ",\n", b->id, json( b->name.c_str() ).c_str() ); first = false; }
		}
		forEachEvent([&]( Buffer& b, const Event& e ) {
			fprintf( f, ",\n{\"ph\":\"X\",\"pid\":1,\"tid\":%d,\"name\":\"%s\",\"ts\":%.3f,\"dur\":%.3f}", b.id, json( e.name ).c_str(), ( e.start - origin ) / 1e3, ( e.end - e.start ) / 1e3 );
		});
		fputs( "\n]}\n", f );
		fclose( f );
		return fmt::format( "wrote {} zones to {}", count, path );
	}

	void reset() {
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) {
				std::lock_guard<std::mutex> inner( b->mutex ); b->head = 0;
				for ( auto& row : b->zones ) row = {};
				for ( auto& row : b->allocations ) { row.count.store( 0, std::memory_order_relaxed ); row.bytes.store( 0, std::memory_order_relaxed ); }
				for ( auto& row : b->behaviors ) { row.calls.store( 0, std::memory_order_relaxed ); row.ns.store( 0, std::memory_order_relaxed ); }
				for ( auto& site : b->sites ) { site.hash.store( 0, std::memory_order_relaxed ); site.samples.store( 0, std::memory_order_relaxed ); site.bytes.store( 0, std::memory_order_relaxed ); }
			}
		}
		{ std::lock_guard<std::mutex> lock( counterMutex ); counters.clear(); }
		std::lock_guard<std::mutex> lock( frameMutex ); framesWhileEnabled = 0;
	}
}

limen::stl::string limen::profile::command( const limen::stl::string& arguments ) {
	std::string a( arguments.c_str() );
	std::string verb = a.substr( 0, a.find( ' ' ) ), rest = a.find( ' ' ) == std::string::npos ? "" : a.substr( a.find( ' ' ) + 1 );
	if ( verb == "start" ) { reset(); enabled = true; return "profiling on"; }
	if ( verb == "stop" ) { enabled = false; return "profiling off"; }
	if ( verb == "reset" ) { reset(); return "cleared"; }
	if ( verb == "summary" ) return summary().c_str();
	if ( verb == "counters" ) return counterReport().c_str();
	if ( verb == "allocations" ) return allocationReport( rest ).c_str();
	if ( verb == "behaviors" ) return behaviorReport().c_str();
	if ( verb == "frames" ) return frames().c_str();
	if ( verb == "dump" ) return dump( rest ).c_str();
	if ( verb == "counter" ) return counter( rest ).c_str();
	if ( verb == "hitch" ) {
		std::string ms = rest.substr( 0, rest.find( ' ' ) ), path = rest.find( ' ' ) == std::string::npos ? "" : rest.substr( rest.find( ' ' ) + 1 );
		if ( ms.empty() || ms == "off" ) { hitchMs = 0.0; return fmt::format( "hitch capture off ({} written to {})", hitchCount.load(), hitchPath ); }
		const double most = std::atof( ms.c_str() );
		if ( !( most > 0.0 ) ) return "usage: profile hitch <ms> [file] | profile hitch off";
		if ( !path.empty() ) hitchPath = path;
		if ( FILE* f = fopen( hitchPath.c_str(), "wb" ) ) { fprintf( f, "frames over %.1f ms, each thread's zones of half a millisecond or more through them (at: from the frame's start)\n", most ); fclose( f ); }
		hitchCount = 0;
		hitchMs = most;
		if ( !enabled ) { reset(); enabled = true; }
		return fmt::format( "profiling on; frames over {} ms written to {}", most, hitchPath );
	}
	return "usage: profile start | stop | reset | summary | counters | allocations | behaviors | frames | dump [path] | counter [event | off] | hitch <ms> [file] | hitch off";
}
