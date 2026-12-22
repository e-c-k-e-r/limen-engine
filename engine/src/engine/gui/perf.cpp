#include <uf/engine/gui/gui.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/time/time.h>

#include <algorithm>
#include <uf/utils/memory/map.h>

// what the frame and the threads cost: a frame-time graph and a load a thread (F3), and the last frame's zones a thread (F3 again)
namespace {
	int mode = 0; // 0 off, 1 the panel, 2 the panel and the timeline
	bool profiled = false; // the timeline turned the profiler on (and turns it off again)
	const uf::gui::Style SMALL = { .size = 13.0f, .color = { 0.85f, 0.87f, 0.9f, 1 }, .mono = true };
	const pod::Vector4f PANEL = { 0.035f, 0.04f, 0.055f, 0.85f }, ACCENT = { 0.9f, 0.6f, 0.2f, 1 };

	pod::Vector4f costColor( double ms ) {
		if ( ms <= 17.0 ) return { 0.35f, 0.8f, 0.45f, 1 };
		if ( ms <= 34.0 ) return { 0.95f, 0.75f, 0.3f, 1 };
		return { 1.0f, 0.4f, 0.35f, 1 };
	}
	// a zone's colour by its name, the same every frame
	pod::Vector4f zoneColor( const char* name ) {
		const uint32_t h = uf::algo::fnv1a<uint32_t>( name );
		const float hue = ( h % 360 ) / 360.0f;
		auto channel = [&]( float offset ) { float x = std::fmod( hue + offset, 1.0f ); return 0.45f + 0.35f * std::max( 0.0f, 1.0f - std::abs( x * 6.0f - 3.0f ) + 0.0f ) * 0.5f + 0.1f; };
		return { channel( 0.0f ), channel( 0.33f ), channel( 0.66f ), 0.9f };
	}

	float panel() {
		const auto size = uf::gui::screen();
		const float width = 380.0f, pad = 8.0f, x = size.x - width - 12.0f, top = 12.0f;
		const auto times = uf::profile::frameTimes( 240 );
		double sum = 0, worst = 0; size_t recent = std::min<size_t>( times.size(), 60 );
		for ( size_t i = times.size() - recent; i < times.size(); ++i ) { sum += times[i]; worst = std::max( worst, times[i] ); }
		const double average = recent ? sum / recent : 0.0;

	#if UF_THREAD_METRICS
		auto stats = uf::thread::collectStats();
		uf::stl::vector<std::pair<uf::stl::string, uf::thread::Thread::Performance::tuple_t>> threads( stats.begin(), stats.end() );
		std::sort( threads.begin(), threads.end(), []( const auto& a, const auto& b ) { return a.first < b.first; } );
	#endif
		const float line = uf::gui::lineHeight( SMALL ), graph = 64.0f;
	#if UF_THREAD_METRICS
		const float height = pad * 3 + line + graph + line * threads.size() + ( uf::profile::enabled ? line : 0.0f );
	#else
		const float height = pad * 3 + line + graph;
	#endif
		uf::gui::rect( { x, top, width, height }, PANEL );
		uf::gui::rect( { x, top, width, 2 }, ACCENT );

		float y = top + pad;
		uf::gui::text( { x + pad, y }, FMT_FORMAT( "{:5.2f} ms  {:4.0f} fps  worst {:5.2f} ms", average, average > 0 ? 1000.0 / average : 0.0, worst ), { .size = SMALL.size, .color = costColor( average ), .mono = true } );
		y += line;

		// the frame graph: a bar a frame, with the 60 and 30 fps lines
		const pod::Vector4f area = { x + pad, y + 4, width - pad * 2, graph - 8 };
		uf::gui::rect( area, { 1, 1, 1, 0.04f } );
		const double scale = 50.0; // a frame longer goes off the top
		const float bar = area.z / 240.0f;
		for ( size_t i = 0; i < times.size(); ++i ) {
			const float h = (float) ( std::min( times[i], scale ) / scale ) * area.w;
			uf::gui::rect( { area.x + ( 240 - times.size() + i ) * bar, area.y + area.w - h, std::max( bar, 1.0f ), h }, costColor( times[i] ) );
		}
		for ( double mark : { 16.667, 33.333 } ) {
			const float my = area.y + area.w - (float) ( mark / scale ) * area.w;
			uf::gui::rect( { area.x, my, area.z, 1 }, { 1, 1, 1, 0.25f } );
		}
		y += graph;

	#if UF_THREAD_METRICS
		// a row a thread: its name, the share of its frame that it worked, and its tasks
		for ( const auto& [ name, stat ] : threads ) {
			const float active = std::get<0>( stat ), total = std::get<2>( stat );
			const uint32_t tasks = std::get<3>( stat );
			const float load = total > 0.0f ? std::clamp( active / total, 0.0f, 1.0f ) : 0.0f;
			uf::gui::text( { x + pad, y }, name.substr( 0, 10 ), SMALL );
			const pod::Vector4f track = { x + pad + 92, y + 4, 150, line - 8 };
			uf::gui::rect( track, { 1, 1, 1, 0.08f } );
			uf::gui::rect( { track.x, track.y, track.z * load, track.w }, load < 0.6f ? pod::Vector4f{ 0.35f, 0.8f, 0.45f, 1 } : load < 0.85f ? pod::Vector4f{ 0.95f, 0.75f, 0.3f, 1 } : pod::Vector4f{ 1.0f, 0.4f, 0.35f, 1 } );
			uf::gui::text( { track.x + track.z + 8, y }, FMT_FORMAT( "{:3.0f}% {:5.2f}ms {:>3}", load * 100.0f, active, tasks ), SMALL );
			y += line;
		}
	#endif
		if ( uf::profile::enabled ) {
			// the GPU's: each render mode's latest total ("gpu: <mode>"; its passes are "gpu: <mode>: <pass>")
			uf::stl::map<uf::stl::string, std::pair<uint64_t, double>> latest;
			const uint64_t now = uf::profile::now();
			uf::profile::spans( now - 500000000ull, now, [&]( const uf::stl::string& thread, const uf::profile::Span& span ) {
				if ( thread != "gpu" ) return;
				const uf::stl::string name = span.name;
				if ( name.find( ": ", 5 ) != uf::stl::string::npos ) return;
				auto& l = latest[name];
				if ( span.end > l.first ) l = { span.end, ( span.end - span.start ) / 1e6 };
			});
			double gpu = 0.0; for ( const auto& [ _, l ] : latest ) gpu += l.second;
			uf::gui::text( { x + pad, y }, latest.empty() ? uf::stl::string( "profiling" ) : FMT_FORMAT( "profiling   GPU {:5.2f} ms", gpu ), { .size = SMALL.size, .color = ACCENT, .mono = true } );
		}
		return top + height;
	}

	// the timeline shows the slowest frame of the last half second and holds it (a frame a refresh is too quick to read), on an axis and in lanes that change slowly
	struct Placed { uf::profile::Span span; int depth; };
	struct Frame { uint64_t start = 0, end = 0; uf::stl::map<uf::stl::string, uf::stl::vector<uf::profile::Span>> spans; };
	struct Lane { int depth = 0; double seen = 0.0, reached = 0.0; uf::stl::vector<Placed> zones; };
	Frame slowest;
	uint64_t heldStart = 0, heldEnd = 0;
	double heldAt = 0.0;
	uf::stl::map<uf::stl::string, Lane> lanes; // kept 5 s after their thread's zones stop, and as deep as they were for 5 s
	double axisMs = 0.0, axisNeeded = 0.0; // a frame budget (16.7 ms, 33.3...): grows at once, shrinks after 3 s

	void hold() {
		const double now = uf::time::current;
		heldStart = slowest.start; heldEnd = slowest.end; heldAt = now;
		for ( auto& [ _, lane ] : lanes ) lane.zones.clear();
		for ( auto& [ thread, spans ] : slowest.spans ) {
			// a zone's depth: how many of the lane's zones it is inside
			std::sort( spans.begin(), spans.end(), []( const auto& a, const auto& b ) { return a.start < b.start || ( a.start == b.start && a.end > b.end ); } );
			auto& lane = lanes[thread];
			uf::stl::vector<uint64_t> open;
			int deepest = 0;
			for ( const auto& s : spans ) {
				while ( !open.empty() && open.back() <= s.start ) open.pop_back();
				const int depth = (int) open.size();
				if ( depth < 5 ) lane.zones.push_back( { s, depth } );
				deepest = std::max( deepest, std::min( depth, 4 ) );
				open.push_back( s.end );
			}
			lane.seen = now;
			if ( deepest >= lane.depth || now - lane.reached > 5.0 ) { lane.depth = deepest; lane.reached = now; }
		}
		for ( auto it = lanes.begin(); it != lanes.end(); ) it = now - it->second.seen > 5.0 ? lanes.erase( it ) : std::next( it );
		const double ms = ( heldEnd - heldStart ) / 1e6;
		double budget = 1000.0 / 240.0; while ( budget < ms ) budget *= 2.0;
		if ( budget >= axisMs ) { axisMs = budget; axisNeeded = now; }
		else if ( now - axisNeeded > 3.0 ) { axisMs = budget; axisNeeded = now; }
		slowest = {};
	}

	// a lane a thread, a zone in a zone drawn under it
	void timeline() {
		uint64_t start = 0, end = 0;
		if ( uf::profile::lastFrame( start, end ) && end > start && start != slowest.start && ( !slowest.end || end - start > slowest.end - slowest.start ) ) {
			slowest.start = start; slowest.end = end; slowest.spans.clear();
			uf::profile::spans( start, end, [&]( const uf::stl::string& thread, const uf::profile::Span& span ) { if ( thread != "gpu" ) slowest.spans[thread].emplace_back( span ); } );
		}
		if ( slowest.end && ( !heldEnd || uf::time::current - heldAt >= 0.5 ) ) hold();
		if ( !heldEnd || lanes.empty() ) return;

		const auto size = uf::gui::screen();
		const float pad = 8.0f, row = 15.0f, label = 96.0f, line = uf::gui::lineHeight( SMALL );
		const float width = size.x - 24.0f, x = 12.0f, span = width - label - pad * 2;
		int rows = 0; for ( const auto& [ _, lane ] : lanes ) rows += lane.depth + 1;
		const float height = pad * 2 + line + rows * row + lanes.size() * 4.0f;
		const float y0 = size.y - height - 12.0f;
		uf::gui::rect( { x, y0, width, height }, PANEL );
		uf::gui::rect( { x, y0, width, 2 }, ACCENT );
		const double ms = ( heldEnd - heldStart ) / 1e6;
		uf::gui::text( { x + pad, y0 + pad }, FMT_FORMAT( "slowest frame of 0.5 s {:6.2f} ms   axis {:.1f} ms", ms, axisMs ), { .size = SMALL.size, .color = ACCENT, .mono = true } );
		// a tick a millisecond (2 or 5 on a longer axis), and the 60 fps budget
		const float axis = x + pad + label;
		const int step = axisMs <= 34.0 ? 1 : axisMs <= 70.0 ? 2 : 5;
		for ( int t = 0; t <= (int) axisMs; t += step ) {
			const float tx = axis + (float) ( t / axisMs ) * span;
			uf::gui::rect( { tx, y0 + pad + line - 2, 1, height - pad * 2 - line }, { 1, 1, 1, t % ( step * 5 ) ? 0.05f : 0.15f } );
		}
		if ( axisMs > 17.0 ) uf::gui::rect( { axis + (float) ( ( 1000.0 / 60.0 ) / axisMs ) * span, y0 + pad + line - 2, 1, height - pad * 2 - line }, { ACCENT.x, ACCENT.y, ACCENT.z, 0.5f } );
		auto px = [&]( uint64_t ns ) { return (float) ( ( (double) ns / 1e6 ) / axisMs ) * span; };
		float y = y0 + pad + line;
		uf::gui::clip( { axis, y0, span, height } );
		for ( const auto& [ thread, lane ] : lanes ) {
			for ( const auto& p : lane.zones ) {
				const float zx = axis + ( p.span.start >= heldStart ? px( p.span.start - heldStart ) : -px( heldStart - p.span.start ) );
				const float zw = std::max( 1.0f, px( p.span.end - p.span.start ) );
				const pod::Vector4f box = { zx, y + p.depth * row, zw, row - 2 };
				uf::gui::rect( box, zoneColor( p.span.name ) );
				if ( zw > 40.0f ) {
					uf::gui::clip( { std::max( box.x, axis ), box.y, std::min( box.z, axis + span - box.x ), box.w } );
					uf::gui::text( { box.x + 3, box.y - 1 }, FMT_FORMAT( "{} {:.2f}", p.span.name, ( p.span.end - p.span.start ) / 1e6 ), { .size = 11.0f, .color = { 0.05f, 0.05f, 0.07f, 1 }, .mono = true } );
					uf::gui::clip( { axis, y0, span, height } );
				}
			}
			y += ( lane.depth + 1 ) * row + 4.0f;
		}
		uf::gui::unclip();
		y = y0 + pad + line;
		for ( const auto& [ thread, lane ] : lanes ) {
			uf::gui::text( { x + pad, y }, thread.substr( 0, 12 ), { .size = SMALL.size, .color = lane.zones.empty() ? pod::Vector4f{ 0.5f, 0.52f, 0.56f, 1 } : SMALL.color, .mono = true } );
			y += ( lane.depth + 1 ) * row + 4.0f;
		}
	}
}

void uf::gui::perf::show( int which ) {
	mode = std::clamp( which, 0, 2 );
	// the timeline needs the profiler's zones: on while it shows, back as it was after
	if ( mode == 2 && !uf::profile::enabled ) { uf::profile::enabled = true; profiled = true; }
	if ( mode != 2 && profiled ) { uf::profile::enabled = false; profiled = false; }
	if ( mode != 2 ) { slowest = {}; heldStart = heldEnd = 0; lanes.clear(); axisMs = 0.0; }
}
int uf::gui::perf::shown() { return mode; }
void uf::gui::perf::tick() {
	if ( !uf::inputs::focused() ) for ( const auto& e : uf::inputs::events() ) if ( e.type == uf::inputs::Event::KEY && e.pressed && !e.repeat && e.text == "F3" ) show( ( mode + 1 ) % 3 );
	if ( !mode ) return;
	panel();
	if ( mode == 2 ) timeline();
}
