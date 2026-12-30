#include <limen/ext/valve/pcf.h>
#include <limen/ext/valve/common.h>
#include <limen/ext/valve/vtf.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/renderer/backend.h>
#include <limen/utils/init/init.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace {
	// binary DMX (datamodel's dmserializerbinary.cpp, encoding 1 and 2): a text header, the names (2: a table of them), the elements (type, name, id), then
	// each element's attributes (name, type, value). Element references are indices (-1 none, -2 another file's by its id)
	enum Type : uint8_t { ELEMENT = 1, INT, FLOAT, BOOL, STRING, VOID, OBJECTID, COLOR, VECTOR2, VECTOR3, VECTOR4, QANGLE, QUATERNION, VMATRIX, ARRAYS = 14 };
	struct Value {
		uint8_t type = 0;
		int32_t integer = 0;
		float numbers[4] = {};
		limen::stl::string text;
		limen::stl::vector<int32_t> elements; // an element's (one), an element array's
	};
	struct Element {
		limen::stl::string type, name;
		limen::stl::unordered_map<limen::stl::string, Value> attributes;
		const Value* get( const char* key ) const { const auto found = attributes.find( key ); return found == attributes.end() ? nullptr : &found->second; }
		float number( const char* key, float fallback ) const {
			const auto* v = get( key );
			if ( !v ) return fallback;
			if ( v->type == FLOAT ) return v->numbers[0];
			if ( v->type == INT ) return (float) v->integer;
			if ( v->type == BOOL ) return v->integer ? 1.0f : 0.0f;
			return fallback;
		}
		pod::Vector3f vector( const char* key, const pod::Vector3f& fallback ) const {
			const auto* v = get( key );
			return v && ( v->type == VECTOR3 || v->type == QANGLE ) ? pod::Vector3f{ v->numbers[0], v->numbers[1], v->numbers[2] } : fallback;
		}
		pod::Vector4f color( const char* key, const pod::Vector4f& fallback ) const {
			const auto* v = get( key );
			return v && v->type == COLOR ? pod::Vector4f{ v->numbers[0] / 255.0f, v->numbers[1] / 255.0f, v->numbers[2] / 255.0f, v->numbers[3] / 255.0f } : fallback;
		}
		limen::stl::string text( const char* key ) const { const auto* v = get( key ); return v && v->type == STRING ? v->text : limen::stl::string(); }
	};

	struct Reader {
		const uint8_t* at = nullptr;
		const uint8_t* end = nullptr;
		bool ok = true;
		bool has( size_t n ) { if ( (size_t) ( end - at ) < n ) ok = false; return ok; }
		template<typename T> T read() { T v{}; if ( has( sizeof( T ) ) ) { std::memcpy( &v, at, sizeof( T ) ); at += sizeof( T ); } return v; }
		limen::stl::string string() {
			const uint8_t* zero = std::find( at, end, (uint8_t) 0 );
			if ( zero == end ) { ok = false; return {}; }
			limen::stl::string s( (const char*) at, zero - at );
			at = zero + 1;
			return s;
		}
		void skip( size_t n ) { if ( has( n ) ) at += n; }
	};
	void readValue( Reader& r, uint8_t type, Value& v ) {
		switch ( type ) {
			case ELEMENT: {
				const int32_t index = r.read<int32_t>();
				if ( index == -2 ) r.string(); // (another file's: none here)
				v.elements.emplace_back( index );
			} break;
			case INT: v.integer = r.read<int32_t>(); break;
			case FLOAT: v.numbers[0] = r.read<float>(); break;
			case BOOL: v.integer = r.read<uint8_t>(); break;
			case STRING: v.text = r.string(); break;
			case VOID: r.skip( (size_t) std::max<int32_t>( 0, r.read<int32_t>() ) ); break;
			case OBJECTID: r.skip( 16 ); break;
			case COLOR: for ( int k = 0; k < 4; ++k ) v.numbers[k] = (float) r.read<uint8_t>(); break;
			case VECTOR2: for ( int k = 0; k < 2; ++k ) v.numbers[k] = r.read<float>(); break;
			case VECTOR3: case QANGLE: for ( int k = 0; k < 3; ++k ) v.numbers[k] = r.read<float>(); break;
			case VECTOR4: case QUATERNION: for ( int k = 0; k < 4; ++k ) v.numbers[k] = r.read<float>(); break;
			case VMATRIX: r.skip( 64 ); break;
			default: r.ok = false; break;
		}
	}
	bool readDmx( const limen::stl::vector<uint8_t>& bytes, limen::stl::vector<Element>& elements ) {
		// its header, text to its first zero: "<!-- dmx encoding binary 2 format pcf 1 -->"
		const auto zero = std::find( bytes.begin(), bytes.end(), (uint8_t) 0 );
		if ( zero == bytes.end() ) return false;
		const limen::stl::string header( bytes.begin(), zero );
		const auto encoding = header.find( "encoding binary " );
		if ( encoding == limen::stl::string::npos ) return false;
		const int version = std::atoi( header.c_str() + encoding + 16 );
		if ( version < 1 || version > 2 ) return false;
		Reader r{ bytes.data() + ( zero - bytes.begin() ) + 1, bytes.data() + bytes.size() };
		limen::stl::vector<limen::stl::string> names;
		if ( version >= 2 ) {
			const uint16_t count = r.read<uint16_t>();
			names.reserve( count );
			for ( uint16_t i = 0; i < count && r.ok; ++i ) names.emplace_back( r.string() );
		}
		const auto name = [&]() -> limen::stl::string {
			if ( version < 2 ) return r.string();
			const uint16_t index = r.read<uint16_t>();
			return index < names.size() ? names[index] : limen::stl::string();
		};
		const int32_t count = r.read<int32_t>();
		if ( count < 0 || count > ( 1 << 20 ) ) return false;
		elements.resize( count );
		for ( auto& e : elements ) { e.type = name(); e.name = r.string(); r.skip( 16 ); if ( !r.ok ) return false; }
		for ( auto& e : elements ) {
			const int32_t attributes = r.read<int32_t>();
			for ( int32_t a = 0; a < attributes && r.ok; ++a ) {
				const auto key = name();
				const uint8_t type = r.read<uint8_t>();
				Value v;
				v.type = type;
				if ( type > ARRAYS ) {
					// (an array: only element arrays kept, the rest read past)
					const int32_t n = r.read<int32_t>();
					for ( int32_t k = 0; k < n && r.ok; ++k ) { Value item; readValue( r, type - ARRAYS, item ); if ( type - ARRAYS == ELEMENT ) v.elements.insert( v.elements.end(), item.elements.begin(), item.elements.end() ); }
				} else readValue( r, type, v );
				if ( !r.ok ) return false;
				e.attributes[key] = std::move( v );
			}
			if ( !r.ok ) return false;
		}
		return r.ok;
	}

	// what a material is drawn with, read once (its vmt's $additive)
	limen::stl::unordered_map<limen::stl::string, uint8_t> blends;
	uint8_t blendOf( const limen::stl::string& material ) {
		if ( const auto found = ::blends.find( material ); found != ::blends.end() ) return found->second;
		ext::valve::Vmt vmt;
		const bool read = ext::valve::loadVmt( vmt, "materials/" + material );
		const uint8_t blend = read && vmt.number( "$additive", 0.0f ) != 0.0f ? limen::renderer::WorldSprite::ADDITIVE : limen::renderer::WorldSprite::ALPHA;
		return ::blends[material] = blend;
	}

	// a material's sheet (its $basetexture's VTF's, read once): its frames as a grid of columns by rows in a region of the picture, where they are one
	// (mksheet's sheets: frames alike, side by side); and whether each sequence is a single frame (a particle takes one at random: Sequence Random)
	struct Grid { uint32_t columns = 1, rows = 1; pod::Vector4f region = { 0, 0, 1, 1 }; bool single = false, read = false; };
	limen::stl::unordered_map<limen::stl::string, Grid> grids;
	Grid gridOf( const limen::stl::string& material ) {
		if ( const auto found = ::grids.find( material ); found != ::grids.end() ) return found->second;
		Grid grid;
		ext::valve::Vmt vmt;
		ext::valve::Sheet sheet;
		auto texture = ext::valve::loadVmt( vmt, "materials/" + material ) ? vmt.text( "$basetexture" ) : limen::stl::string();
		if ( !texture.empty() && ext::valve::vtfSheet( "valve://materials/" + limen::string::lowercase( limen::string::replace( texture, "\\", "/" ) ) + ".vtf", sheet ) ) {
			// its distinct frames' lefts and tops: a grid where every frame is a cell of the region they span
			limen::stl::vector<pod::Vector4f> frames;
			bool single = true;
			for ( const auto& sequence : sheet.sequences ) {
				single &= sequence.frames.size() <= 1;
				for ( const auto& frame : sequence.frames ) if ( std::none_of( frames.begin(), frames.end(), [&]( const auto& f ) { return limen::vector::norm( f - frame.uv ) < 1.0e-4f; } ) ) frames.emplace_back( frame.uv );
			}
			limen::stl::vector<float> lefts, tops;
			const auto add = []( limen::stl::vector<float>& to, float v ) { if ( std::none_of( to.begin(), to.end(), [&]( float u ) { return std::fabs( u - v ) < 1.0e-3f; } ) ) to.emplace_back( v ); };
			pod::Vector4f region = { 1, 1, 0, 0 };
			for ( const auto& f : frames ) { add( lefts, f.x ); add( tops, f.y ); region = { std::min( region.x, f.x ), std::min( region.y, f.y ), std::max( region.z, f.z ), std::max( region.w, f.w ) }; }
			const uint32_t columns = (uint32_t) std::max<size_t>( 1, lefts.size() ), rows = (uint32_t) std::max<size_t>( 1, tops.size() );
			bool even = !frames.empty() && frames.size() == (size_t) columns * rows;
			const float width = ( region.z - region.x ) / columns, height = ( region.w - region.y ) / rows;
			for ( const auto& f : frames ) even &= std::fabs( ( f.z - f.x ) - width ) < 0.01f && std::fabs( ( f.w - f.y ) - height ) < 0.01f;
			// (not a grid: its first frame alone)
			if ( even ) { grid.columns = columns; grid.rows = rows; grid.region = region; }
			else if ( !frames.empty() ) grid.region = frames.front();
			grid.single = single && even && frames.size() > 1;
			grid.read = true;
		}
		return ::grids[material] = grid;
	}

	// Source's axes and units as the engine's (a direction's: its axes alone)
	pod::Vector3f placed( const pod::Vector3f& v ) { return ::impl::convertPos( v ); }
	pod::Vector3f turned( const pod::Vector3f& v ) { return ::impl::convertPos( v, 1.0f ); }
	pod::Vector3f absolute( const pod::Vector3f& v ) { return { std::fabs( v.x ), std::fabs( v.y ), std::fabs( v.z ) }; }

	// a local speed between two vectors (Source's speed_in_local_coordinate_system_min, _max): its way, how far round it, how fast; one that varies along
	// one axis alone a line of speeds along it, either way where it spans none (the cleanser's flow across its field)
	void localSpeed( pod::ParticleSettings& s, const pod::Vector3f& min, const pod::Vector3f& max ) {
		const pod::Vector3f middle = ::placed( ( min + max ) * 0.5f ), spread = ::placed( ( max - min ) * 0.5f );
		const float along = limen::vector::norm( middle ), across = limen::vector::norm( spread );
		const int varying = ( std::fabs( spread.x ) > 1.0e-4f ) + ( std::fabs( spread.y ) > 1.0e-4f ) + ( std::fabs( spread.z ) > 1.0e-4f );
		if ( varying == 1 ) {
			const pod::Vector3f axis = ::absolute( spread ) / across;
			const float at = limen::vector::dot( middle, axis );
			if ( limen::vector::norm( middle - axis * at ) < 1.0e-4f ) {
				s.direction = axis;
				s.speed = { at - across, at + across };
				s.spread = 0.0f;
				return;
			}
		}
		if ( along > 1.0e-4f ) {
			s.direction = middle / along;
			s.speed = { std::max( 0.0f, along - across ), along + across };
			s.spread = std::atan2( across, along ) * ( 180.0f / 3.14159265f );
		} else if ( across > 1.0e-4f ) {
			s.direction = spread / across;
			s.speed = { 0.0f, across };
			s.spread = 180.0f;
		}
	}

	void partsOf( const limen::stl::vector<Element>& elements, const Element& definition, ext::valve::ParticleEffect& effect, int depth ) {
		using S = pod::ParticleSettings;
		limen::particles::Part part;
		auto& s = part.settings;
		s.cap = (uint32_t) std::clamp( definition.number( "max_particles", 1000.0f ), 1.0f, 4096.0f );
		s.lifetime = { 1.0f, 1.0f };
		s.gravity = {};
		s.speed = { 0.0f, 0.0f };
		s.spread = 180.0f;
		const pod::Vector4f tint = definition.color( "color", { 1, 1, 1, 1 } );
		float radius = definition.number( "radius", 5.0f ), startScale = 1.0f, endScale = 1.0f, alpha = 1.0f, trail = 0.1f;
		pod::Vector3f rgb = { 1, 1, 1 }, fade = { -1, -1, -1 };
		bool fadesOut = false, trails = false, lived = false;
		float scaleFrom = 0.0f, scaleTo = 0.0f; // (when its radius scale runs, s)
		auto material = limen::string::lowercase( limen::string::replace( definition.text( "material" ), "\\", "/" ) );
		if ( !material.empty() && !material.ends_with( ".vmt" ) ) material += ".vmt";
		const auto each = [&]( const char* list, auto&& f ) {
			const auto* v = definition.get( list );
			if ( !v ) return;
			for ( const int32_t index : v->elements ) if ( index >= 0 && index < (int32_t) elements.size() ) f( elements[index], elements[index].text( "functionName" ) );
		};
		s.rate = 0.0f;
		each( "emitters", [&]( const Element& op, const limen::stl::string& function ) {
			if ( function == "emit_continuously" ) { s.rate = op.number( "emission_rate", 100.0f ); part.duration = op.number( "emission_duration", 0.0f ); }
			else if ( function == "emit_instantaneously" ) { part.burst += (uint32_t) std::max( 0.0f, op.number( "num_to_emit", 100.0f ) ); }
			else if ( function == "emit noise" ) s.rate = 0.5f * ( op.number( "emission minimum", 0.0f ) + op.number( "emission maximum", 100.0f ) );
		} );
		each( "initializers", [&]( const Element& op, const limen::stl::string& function ) {
			if ( function == "Position Within Sphere Random" ) {
				const float near = op.number( "distance_min", 0.0f ), far = op.number( "distance_max", 0.0f );
				const pod::Vector3f bias = op.vector( "distance_bias", { 1, 1, 1 } );
				s.shape = S::SPHERE;
				s.extents = ::absolute( ::placed( bias * far ) );
				s.surface = far > 0.0f && near >= far * 0.95f;
				s.radial = pod::Vector2f{ op.number( "speed_min", 0.0f ), op.number( "speed_max", 0.0f ) } * ::impl::sourceToMeters;
				::localSpeed( s, op.vector( "speed_in_local_coordinate_system_min", {} ), op.vector( "speed_in_local_coordinate_system_max", {} ) );
			} else if ( function == "Position Within Box Random" ) {
				s.shape = S::BOX;
				s.extents = ::absolute( ::placed( ( op.vector( "max", {} ) - op.vector( "min", {} ) ) * 0.5f ) );
			} else if ( function == "Position Modify Offset Random" ) {
				// (a box of offsets about where they start: from a point, the box; about a sphere or a box, as much wider)
				const auto half = ::absolute( ::placed( ( op.vector( "offset max", {} ) - op.vector( "offset min", {} ) ) * 0.5f ) );
				const bool point = s.shape == S::POINT || ( s.shape == S::SPHERE && limen::vector::norm( s.extents ) < 1.0e-5f );
				if ( point ) { s.shape = S::BOX; s.extents = half; s.surface = false; }
				else s.extents += half;
			} else if ( function == "Position Along Ring" ) {
				const float ring = op.number( "initial radius", 0.0f ) * ::impl::sourceToMeters;
				s.shape = S::RING;
				s.extents = { ring, op.number( "thickness", 0.0f ) * ::impl::sourceToMeters, ring };
				s.radial = pod::Vector2f{ op.number( "min initial speed", 0.0f ), op.number( "max initial speed", 0.0f ) } * ::impl::sourceToMeters;
			} else if ( function == "Lifetime Random" ) {
				s.lifetime = { op.number( "lifetime_min", 0.0f ), op.number( "lifetime_max", 0.0f ) };
				lived = true;
			} else if ( function == "Radius Random" ) {
				radius = 0.5f * ( op.number( "radius_min", 1.0f ) + op.number( "radius_max", 1.0f ) );
			} else if ( function == "Color Random" ) {
				const auto a = op.color( "color1", { 1, 1, 1, 1 } ), b = op.color( "color2", { 1, 1, 1, 1 } );
				rgb = { 0.5f * ( a.x + b.x ), 0.5f * ( a.y + b.y ), 0.5f * ( a.z + b.z ) };
			} else if ( function == "Alpha Random" ) {
				alpha = 0.5f * ( op.number( "alpha_min", 255.0f ) + op.number( "alpha_max", 255.0f ) ) / 255.0f;
			} else if ( function == "Velocity Random" ) {
				const float lo = op.number( "speed_min", 0.0f ), hi = op.number( "speed_max", 0.0f );
				if ( hi > 0.0f ) { s.speed = pod::Vector2f{ lo, hi } * ::impl::sourceToMeters; s.spread = 180.0f; }
				::localSpeed( s, op.vector( "LocalCoordinateSystemSpeedMin", {} ), op.vector( "LocalCoordinateSystemSpeedMax", {} ) );
			} else if ( function == "Trail Length Random" ) {
				trail = 0.5f * ( op.number( "length_min", 0.1f ) + op.number( "length_max", 0.1f ) );
			}
		} );
		each( "operators", [&]( const Element& op, const limen::stl::string& function ) {
			if ( function == "Movement Basic" ) {
				s.gravity = ::placed( op.vector( "gravity", {} ) );
				// (Source's drag: what is left of its velocity a 30th of a second is 1 - drag)
				const float drag = std::clamp( op.number( "drag", 0.0f ), 0.0f, 0.999f );
				s.damping = drag > 0.0f ? -30.0f * std::log( 1.0f - drag ) : 0.0f;
			} else if ( function == "Alpha Fade and Decay" || function == "Alpha Fade Out Random" || function == "Alpha Fade Out Simple" ) {
				fadesOut = true;
				// (one that decays is gone as it has faded: its life, where none was said)
				if ( function == "Alpha Fade and Decay" && !lived ) { const float gone = op.number( "end_fade_out_time", 1.0f ); if ( gone > 0.0f ) s.lifetime = { gone, gone }; }
			} else if ( function == "Radius Scale" ) {
				startScale = op.number( "radius_start_scale", 1.0f ); endScale = op.number( "radius_end_scale", 1.0f );
				scaleFrom = op.number( "start_time", 0.0f ); scaleTo = op.number( "end_time", 1.0f );
			} else if ( function == "Color Fade" ) {
				const auto c = op.color( "color_fade", { 1, 1, 1, 1 } );
				fade = { c.x, c.y, c.z };
			}
		} );
		bool level = false, randomFrame = false;
		each( "renderers", [&]( const Element& op, const limen::stl::string& function ) {
			if ( function == "render_sprite_trail" ) trails = true;
			// (orientation_type 2: PARTICLE_ORIENTATION_WORLD_Z_ALIGNED, lying level)
			if ( function == "render_animated_sprites" && (int) op.number( "orientation_type", 0.0f ) == 2 ) level = true;
		} );
		each( "initializers", [&]( const Element& op, const limen::stl::string& function ) { if ( function == "Sequence Random" && op.number( "sequence_max", 0.0f ) > op.number( "sequence_min", 0.0f ) ) randomFrame = true; } );
		// its scale where it ends: as far between as its life reaches into the scale's time
		if ( scaleTo > scaleFrom ) endScale = startScale + ( endScale - startScale ) * std::clamp( ( 0.5f * ( s.lifetime.x + s.lifetime.y ) - scaleFrom ) / ( scaleTo - scaleFrom ), 0.0f, 1.0f );
		const float across = 2.0f * radius * ::impl::sourceToMeters;
		s.size = { across * startScale, across * endScale };
		s.colorStart = { rgb.x * tint.x, rgb.y * tint.y, rgb.z * tint.z, alpha * tint.w };
		const pod::Vector3f end = fade.x >= 0.0f ? pod::Vector3f{ fade.x * tint.x, fade.y * tint.y, fade.z * tint.z } : pod::Vector3f{ s.colorStart.x, s.colorStart.y, s.colorStart.z };
		s.colorEnd = { end.x, end.y, end.z, fadesOut ? 0.0f : s.colorStart.w };
		if ( trails ) { s.facing = S::VELOCITY; s.stretch = trail; }
		else if ( level ) s.facing = S::LEVEL;
		if ( !material.empty() ) {
			part.image = "valve://materials/" + material; part.blend = ::blendOf( material );
			// its sheet's frames: one at random of single frames (Sequence Random), else over its life
			const auto grid = ::gridOf( material );
			part.columns = grid.columns; part.rows = grid.rows; part.region = grid.region;
			if ( grid.single && randomFrame ) part.fps = -1.0f;
		}
		if ( s.rate > 0.0f || part.burst > 0 ) effect.parts.emplace_back( part );
		// its children: each a part of its own (four deep at most)
		if ( depth >= 4 ) return;
		each( "children", [&]( const Element& child, const limen::stl::string& ) {
			const auto* to = child.get( "child" );
			if ( !to || to->elements.empty() ) return;
			const int32_t index = to->elements.front();
			if ( index >= 0 && index < (int32_t) elements.size() ) ::partsOf( elements, elements[index], effect, depth + 1 );
		} );
	}

	std::mutex effectsMutex;
	limen::stl::unordered_map<limen::stl::string, ext::valve::ParticleEffect> effects; // by their names, lowercase
	bool effectsRead = false;
}

bool ext::valve::readPcf( const limen::stl::vector<uint8_t>& bytes, limen::stl::unordered_map<limen::stl::string, ParticleEffect>& out ) {
	limen::stl::vector<Element> elements;
	if ( !::readDmx( bytes, elements ) ) return false;
	for ( const auto& e : elements ) {
		if ( e.type != "DmeParticleSystemDefinition" ) continue;
		ParticleEffect effect;
		::partsOf( elements, e, effect, 0 );
		out[limen::string::lowercase( e.name )] = std::move( effect );
	}
	return true;
}

const ext::valve::ParticleEffect* ext::valve::particleEffect( const limen::stl::string& name ) {
	std::lock_guard<std::mutex> lock( ::effectsMutex );
	if ( !::effectsRead ) {
		::effectsRead = true;
		// every mounted game's particles/*.pcf (a manifest is one game's: the first mounted's would hide the rest), not their DirectX 8 fallbacks; one of a
		// name read once, as the files system has it
		limen::stl::vector<limen::stl::string> files;
		for ( auto file : limen::vfs::list( "valve://particles", "pcf" ) ) {
			file = limen::string::lowercase( limen::string::replace( file, "\\", "/" ) );
			const auto slash = file.find_last_of( '/' );
			const auto name = slash == limen::stl::string::npos ? file : file.substr( slash + 1 );
			if ( !name.ends_with( ".pcf" ) || name.ends_with( "_dx80.pcf" ) ) continue;
			const auto path = "valve://particles/" + name;
			if ( std::find( files.begin(), files.end(), path ) == files.end() ) files.emplace_back( path );
		}
		for ( const auto& file : files ) {
			limen::stl::vector<uint8_t> bytes;
			if ( !limen::io::readAsBuffer( bytes, file ) || !ext::valve::readPcf( bytes, ::effects ) ) LIMEN_MSG_WARNING( "valve: particles {} not read", file );
		}
	}
	const auto found = ::effects.find( limen::string::lowercase( name ) );
	return found == ::effects.end() ? nullptr : &found->second;
}

// the engine's effects by name (limen::particles::effect: an emitter's `particles.effect`) are the game's particle systems
static limen::init::Registration valveParticleEffects( []{
	limen::particles::effects( "valve", []( const limen::stl::string& name, limen::stl::vector<limen::particles::Part>& out ) {
		const auto* effect = ext::valve::particleEffect( name );
		if ( !effect || effect->parts.empty() ) return false;
		out = effect->parts;
		return true;
	} );
}, []{ limen::particles::effects( "valve", nullptr ); } );
