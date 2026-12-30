#if LIMEN_USE_VALVE
#include <limen/engine/asset/asset.h>
#include <limen/utils/init/init.h>
#include <limen/ext/valve/bsp.h>
#include <limen/ext/valve/mdl.h>
#include <limen/ext/valve/vtf.h>
#include <limen/ext/valve/vpk.h>
#include <limen/ext/valve/common.h>
#include <limen/ext/valve/keyvalues.h>
#include <limen/utils/memory/memcpy.h>

namespace impl {
	constexpr uint32_t IMAGE_FORMAT_RGBA8888 = 0;
	constexpr uint32_t IMAGE_FORMAT_RGB888 = 2;
	constexpr uint32_t IMAGE_FORMAT_BGR888 = 3;
	constexpr uint32_t IMAGE_FORMAT_BGR565 = 4;
	constexpr uint32_t IMAGE_FORMAT_BGRX8888 = 11;
	constexpr uint32_t IMAGE_FORMAT_BGRA8888 = 12;
	constexpr uint32_t IMAGE_FORMAT_DXT1 = 13;
	constexpr uint32_t IMAGE_FORMAT_DXT3 = 14;
	constexpr uint32_t IMAGE_FORMAT_DXT5 = 15;
	constexpr uint32_t IMAGE_FORMAT_RGBA16161616F = 24;

	constexpr uint32_t MATERIAL_VAR_DEBUG = 0x0001; //	$debug
	constexpr uint32_t MATERIAL_VAR_NO_DEBUG_OVERRIDE = 0x0002; //	$no_fullbright
	constexpr uint32_t MATERIAL_VAR_NO_DRAW = 0x0004; //	$no_draw
	constexpr uint32_t MATERIAL_VAR_USE_IN_FILLRATE_MODE = 0x0008; //	$use_in_fillrate_mode
	constexpr uint32_t MATERIAL_VAR_VERTEXCOLOR = 0x0010; //	$vertexcolor
	constexpr uint32_t MATERIAL_VAR_VERTEXALPHA = 0x0020; //	$vertexalpha
	constexpr uint32_t MATERIAL_VAR_SELFILLUM = 0x0040; //	$selfillum
	constexpr uint32_t MATERIAL_VAR_ADDITIVE = 0x0080; //	$additive
	constexpr uint32_t MATERIAL_VAR_ALPHATEST = 0x0100; //	$alphatest
	constexpr uint32_t MATERIAL_VAR_MULTIPASS = 0x0200; //	$multipass
	constexpr uint32_t MATERIAL_VAR_ZNEARER = 0x0400; //	$znearer
	constexpr uint32_t MATERIAL_VAR_MODEL = 0x0800; //	$model
	constexpr uint32_t MATERIAL_VAR_FLAT = 0x1000; //	$flat
	constexpr uint32_t MATERIAL_VAR_NOCULL = 0x2000; //	$nocull
	constexpr uint32_t MATERIAL_VAR_NOFOG = 0x4000; //	$nofog
	constexpr uint32_t MATERIAL_VAR_IGNOREZ = 0x8000; //	$ignorez
	constexpr uint32_t MATERIAL_VAR_DECAL = 0x10000; //	$decal
	constexpr uint32_t MATERIAL_VAR_ENVMAPSPHERE = 0x20000; //	$envmapsphere
	constexpr uint32_t MATERIAL_VAR_NOALPHAMOD = 0x40000; //	$noalphamod
	constexpr uint32_t MATERIAL_VAR_ENVMAPCAMERASPACE = 0x80000; //	$envmapcameraspace
	constexpr uint32_t MATERIAL_VAR_BASEALPHAENVMAPMASK = 0x100000; //	$basealphaenvmapmask
	constexpr uint32_t MATERIAL_VAR_TRANSLUCENT = 0x200000; //	$translucent
	constexpr uint32_t MATERIAL_VAR_NORMALMAPALPHAENVMAPMASK = 0x400000; //	$normalmapalphaenvmapmask
	constexpr uint32_t MATERIAL_VAR_NEEDS_SOFTWARE_SKINNING = 0x800000; //	$softwareskin
	constexpr uint32_t MATERIAL_VAR_OPAQUETEXTURE = 0x1000000; //	$opaquetexture
	constexpr uint32_t MATERIAL_VAR_ENVMAPMODE = 0x2000000; //	$envmapmode
	constexpr uint32_t MATERIAL_VAR_SUPPRESS_DECALS = 0x4000000; //	$nodecal
	constexpr uint32_t MATERIAL_VAR_HALFLAMBERT = 0x8000000; //	$halflambert
	constexpr uint32_t MATERIAL_VAR_WIREFRAME = 0x10000000; //	$wireframe
	constexpr uint32_t MATERIAL_VAR_ALLOWALPHATOCOVERAGE = 0x20000000; //	$allowalphatocoverage
	constexpr uint32_t MATERIAL_VAR_IGNORE_ALPHA_MODULATION = 0x40000000; //	

	constexpr uint32_t TEXTUREFLAGS_POINTSAMPLE = 1;
	constexpr uint32_t TEXTUREFLAGS_TRILINEAR = 2;
	constexpr uint32_t TEXTUREFLAGS_CLAMPS = 4;
	constexpr uint32_t TEXTUREFLAGS_CLAMPT = 8;
	constexpr uint32_t TEXTUREFLAGS_ANISOTROPIC = 16;
	constexpr uint32_t TEXTUREFLAGS_HINT_DXT5 = 32;
	constexpr uint32_t TEXTUREFLAGS_PWL_CORRECTED = 64;
	constexpr uint32_t TEXTUREFLAGS_NORMAL = 128;
	constexpr uint32_t TEXTUREFLAGS_NOMIP = 256;
	constexpr uint32_t TEXTUREFLAGS_NOLOD = 512;
	constexpr uint32_t TEXTUREFLAGS_ALL_MIPS = 1024;
	constexpr uint32_t TEXTUREFLAGS_PROCEDURAL = 2048;
	constexpr uint32_t TEXTUREFLAGS_ONEBITALPHA = 4096;
	constexpr uint32_t TEXTUREFLAGS_EIGHTBITALPHA = 8192;
	constexpr uint32_t TEXTUREFLAGS_ENVMAP = 16384;
	constexpr uint32_t TEXTUREFLAGS_RENDERTARGET = 32768;
	constexpr uint32_t TEXTUREFLAGS_DEPTHRENDERTARGET = 65536;
	constexpr uint32_t TEXTUREFLAGS_NODEBUGOVERRIDE = 131072;
	constexpr uint32_t TEXTUREFLAGS_SINGLECOPY = 262144;
	constexpr uint32_t TEXTUREFLAGS_STAGING_MEMORY = 524288;
	constexpr uint32_t TEXTUREFLAGS_IMMEDIATE_CLEANUP = 1048576;
	constexpr uint32_t TEXTUREFLAGS_IGNORE_PICMIP = 2097152;
	constexpr uint32_t TEXTUREFLAGS_UNUSED_00400000 = 4194304;
	constexpr uint32_t TEXTUREFLAGS_NODEPTHBUFFER = 8388608;
	constexpr uint32_t TEXTUREFLAGS_UNUSED_01000000 = 16777216;
	constexpr uint32_t TEXTUREFLAGS_CLAMPU = 33554432;
	constexpr uint32_t TEXTUREFLAGS_VERTEXTEXTURE = 67108864;
	constexpr uint32_t TEXTUREFLAGS_SSBUMP = 134217728;
	constexpr uint32_t TEXTUREFLAGS_UNUSED_10000000 = 268435456;
	constexpr uint32_t TEXTUREFLAGS_BORDER = 536870912;
	constexpr uint32_t TEXTUREFLAGS_STREAMABLE_COARSE = 1073741824;
	constexpr uint32_t TEXTUREFLAGS_STREAMABLE_FINE = 2147483648;

#pragma pack(push, 1)
	struct VTFHeader {
		char signature[4]; // "VTF\0"
		uint32_t version[2];
		uint32_t headerSize;
		uint16_t width, height;
		uint32_t flags;
		uint16_t frames;
		uint16_t firstFrame;
		uint8_t padding0[4];
		float reflectivity[3];
		uint8_t padding1[4];
		float bumpmapScale;
		uint32_t highResImageFormat;
		uint8_t mipmapCount;
		uint32_t lowResImageFormat;
		uint8_t lowResImageWidth;
		uint8_t lowResImageHeight;
	};
#pragma pack(pop)

	// a 7.3 VTF's resource (its dictionary after its header: a 3 byte tag, flags, an offset into the file or, flag 2, the value itself): where it
	// is; false: before 7.3, or none of that tag
	bool resourceAt( const limen::stl::vector<uint8_t>& buffer, uint32_t tag, uint32_t& at ) {
		if ( buffer.size() < 80 ) return false;
		const auto* header = (const VTFHeader*) buffer.data();
		if ( header->version[0] != 7 || header->version[1] < 3 ) return false;
		uint32_t count = 0;
		std::memcpy( &count, buffer.data() + 68, 4 );
		for ( uint32_t i = 0; i < count && 80 + ( i + 1 ) * 8 <= buffer.size(); ++i ) {
			const uint8_t* entry = buffer.data() + 80 + i * 8;
			if ( ( (uint32_t) entry[0] | ( (uint32_t) entry[1] << 8 ) | ( (uint32_t) entry[2] << 16 ) ) != tag ) continue;
			std::memcpy( &at, entry + 4, 4 );
			return true;
		}
		return false;
	}

	inline size_t getMipSize( uint32_t format, int width, int height ) {
		int blocksX = (width + 3) / 4;
		int blocksY = (height + 3) / 4;

		switch ( format ) {
			case impl::IMAGE_FORMAT_DXT1:
				return blocksX * blocksY * 8;
			case impl::IMAGE_FORMAT_DXT3:
			case impl::IMAGE_FORMAT_DXT5:
				return blocksX * blocksY * 16;
			case impl::IMAGE_FORMAT_BGR888:
			case impl::IMAGE_FORMAT_RGB888:
				return width * height * 3;
			case impl::IMAGE_FORMAT_BGRA8888:
			case impl::IMAGE_FORMAT_BGRX8888:
			case impl::IMAGE_FORMAT_RGBA8888:
				return width * height * 4;
			case impl::IMAGE_FORMAT_BGR565:
				return width * height * 2;
			case impl::IMAGE_FORMAT_RGBA16161616F:
				return width * height * 8;
			default:
				return 0;
		}
	};

	// to-do: cram this inside the image functions
	inline void decodeRGB565( uint16_t color, uint8_t& r, uint8_t& g, uint8_t& b ) {
		r = (uint8_t)(((color >> 11) & 0x1F) * 255 / 31);
		g = (uint8_t)(((color >> 5) & 0x3F) * 255 / 63);
		b = (uint8_t)((color & 0x1F) * 255 / 31);
	}

	inline uint8_t halfTo8Bit(uint16_t h) {
		uint32_t exp = (h >> 10) & 0x1F;
		uint32_t mant = h & 0x3FF;
		if (exp == 0) return 0;
		if (exp == 31) return 255;

		exp = exp + (127 - 15);
		uint32_t f = (exp << 23) | (mant << 13);
		float val;
		limen::stl::memcpy(&val, &f, sizeof(float));

		return (uint8_t)(std::min(std::max(val, 0.0f), 1.0f) * 255.0f);
	}

	inline float halfToFloat(uint16_t h) {
		uint32_t exp = (h >> 10) & 0x1F;
		uint32_t mant = h & 0x3FF;
		if (exp == 0 && mant == 0) return 0.0f;

		exp = exp + (127 - 15);
		uint32_t f = (exp << 23) | (mant << 13);
		float val;
		limen::stl::memcpy(&val, &f, sizeof(float));
		return val;
	}

	void decompressDXT1Block( const uint8_t* block, uint8_t* out, int x, int y, int width, int height ) {
		uint16_t color0 = *(const uint16_t*)(block + 0);
		uint16_t color1 = *(const uint16_t*)(block + 2);
		uint32_t indices = *(const uint32_t*)(block + 4);

		uint8_t r[4], g[4], b[4];
		decodeRGB565(color0, r[0], g[0], b[0]);
		decodeRGB565(color1, r[1], g[1], b[1]);

		if (color0 > color1) {
			r[2] = (2 * r[0] + r[1]) / 3; g[2] = (2 * g[0] + g[1]) / 3; b[2] = (2 * b[0] + b[1]) / 3;
			r[3] = (r[0] + 2 * r[1]) / 3; g[3] = (g[0] + 2 * g[1]) / 3; b[3] = (b[0] + 2 * b[1]) / 3;
		} else {
			r[2] = (r[0] + r[1]) / 2; g[2] = (g[0] + g[1]) / 2; b[2] = (b[0] + b[1]) / 2;
			r[3] = 0; g[3] = 0; b[3] = 0;
		}

		for ( int py = 0; py < 4; ++py ) {
			for ( int px = 0; px < 4; ++px ) {
				if (x + px >= width || y + py >= height) continue;
				uint8_t idx = (indices >> ((py * 4 + px) * 2)) & 0x03;

				int offset = ((y + py) * width + (x + px)) * 4;
				out[offset + 0] = r[idx];
				out[offset + 1] = g[idx];
				out[offset + 2] = b[idx];
				out[offset + 3] = (color0 <= color1 && idx == 3) ? 0 : 255;
			}
		}
	}

	void decompressDXT3Block(const uint8_t* block, uint8_t* out, int x, int y, int width, int height) {
		uint16_t color0 = *(const uint16_t*)(block + 8);
		uint16_t color1 = *(const uint16_t*)(block + 10);
		uint32_t colorIndices = *(const uint32_t*)(block + 12);

		uint8_t r[4], g[4], b[4];
		decodeRGB565(color0, r[0], g[0], b[0]);
		decodeRGB565(color1, r[1], g[1], b[1]);

		r[2] = (2 * r[0] + r[1]) / 3; g[2] = (2 * g[0] + g[1]) / 3; b[2] = (2 * b[0] + b[1]) / 3;
		r[3] = (r[0] + 2 * r[1]) / 3; g[3] = (g[0] + 2 * g[1]) / 3; b[3] = (b[0] + 2 * b[1]) / 3;

		for ( int py = 0; py < 4; ++py ) {
			for ( int px = 0; px < 4; ++px ) {
				if (x + px >= width || y + py >= height) continue;

				uint8_t colorIdx = (colorIndices >> ((py * 4 + px) * 2)) & 0x03;

				int alphaOffset = (py * 4 + px) / 2;
				int alphaShift = ((py * 4 + px) % 2) * 4;
				uint8_t alpha4 = (block[alphaOffset] >> alphaShift) & 0x0F;
				uint8_t alpha = (alpha4 << 4) | alpha4;

				int offset = ((y + py) * width + (x + px)) * 4;
				out[offset + 0] = r[colorIdx];
				out[offset + 1] = g[colorIdx];
				out[offset + 2] = b[colorIdx];
				out[offset + 3] = alpha;
			}
		}
	}

	void decompressDXT5Block(const uint8_t* block, uint8_t* out, int x, int y, int width, int height) {
		uint8_t a0 = block[0];
		uint8_t a1 = block[1];
		uint64_t alphaIndices = (*(const uint64_t*)block) >> 16;

		uint8_t alphas[8];
		alphas[0] = a0;
		alphas[1] = a1;
		if (a0 > a1) {
			for (int i = 0; i < 6; ++i) alphas[2 + i] = ((6 - i) * a0 + (i + 1) * a1) / 7;
		} else {
			for (int i = 0; i < 4; ++i) alphas[2 + i] = ((4 - i) * a0 + (i + 1) * a1) / 5;
			alphas[6] = 0;
			alphas[7] = 255;
		}

		uint16_t color0 = *(const uint16_t*)(block + 8);
		uint16_t color1 = *(const uint16_t*)(block + 10);
		uint32_t colorIndices = *(const uint32_t*)(block + 12);

		uint8_t r[4], g[4], b[4];
		decodeRGB565(color0, r[0], g[0], b[0]);
		decodeRGB565(color1, r[1], g[1], b[1]);

		r[2] = (2 * r[0] + r[1]) / 3; g[2] = (2 * g[0] + g[1]) / 3; b[2] = (2 * b[0] + b[1]) / 3;
		r[3] = (r[0] + 2 * r[1]) / 3; g[3] = (g[0] + 2 * g[1]) / 3; b[3] = (b[0] + 2 * b[1]) / 3;

		for ( int py = 0; py < 4; ++py ) {
			for ( int px = 0; px < 4; ++px ) {
				if (x + px >= width || y + py >= height) continue;

				int bitOffset = (py * 4 + px) * 3;
				uint8_t alphaIdx = (alphaIndices >> bitOffset) & 0x07;
				uint8_t colorIdx = (colorIndices >> ((py * 4 + px) * 2)) & 0x03;

				int offset = ((y + py) * width + (x + px)) * 4;
				out[offset + 0] = r[colorIdx];
				out[offset + 1] = g[colorIdx];
				out[offset + 2] = b[colorIdx];
				out[offset + 3] = alphas[alphaIdx];
			}
		}
	}
}

namespace {
	const int dxLevel = 95;

	bool loadVmtAt( ext::valve::Vmt& dict, const limen::stl::string& filename, size_t depth );
	// the whole of the text a number
	bool numberIn( const limen::stl::string& text, float& out ) {
		if ( text.empty() ) return false;
		char* end = nullptr;
		out = std::strtof( text.c_str(), &end );
		return end == text.c_str() + text.size();
	}

	limen::stl::string lowercase( limen::stl::string string ) {
		std::transform( string.begin(), string.end(), string.begin(), ::tolower );
		return string;
	}

	// `>=dx90`, `<dx90_20b`, `dx80` hold when the PC's level matches, a PC has all variants
	// `lightmappedgeneric_dx9` is shader and level, levels 9, 90, 95 are in
	bool dxBlockApplies( const limen::stl::string& name ) {
		size_t suffix = name.rfind( "_dx" );
		if ( suffix != limen::stl::string::npos && suffix > 0 ) {
			int level = std::atoi( name.c_str() + suffix + 3 );
			if ( level < 10 ) level *= 10; // `_DX9` is `_DX90`
			return 90 <= level && level <= dxLevel;
		}
		size_t at = 0;
		while ( at < name.size() && ( name[at] == '<' || name[at] == '>' || name[at] == '=' ) ) ++at;
		if ( name.compare( at, 2, "dx" ) != 0 ) return false;
		int level = std::atoi( name.c_str() + at + 2 );
		limen::stl::string comparison = name.substr( 0, at );
		if ( comparison == ">=" ) return dxLevel >= level;
		if ( comparison == ">" ) return dxLevel > level;
		if ( comparison == "<=" ) return dxLevel <= level;
		if ( comparison == "<" ) return dxLevel < level;
		return dxLevel == level;
	}

	// a parameter set under a condition, `<test>?$name` (`!` before it: unless it holds): what Source's CMaterial::ShouldSkipVar tests, as this
	// engine draws (high dynamic range, sRGB-correct blending: `hdr` and `srgb` hold, `ldr` and `360` not); `name` its name without it
	bool conditionHolds( const limen::stl::string& key, limen::stl::string& name ) {
		const size_t question = key.find( '?' );
		if ( question == limen::stl::string::npos || question == 0 ) return false;
		limen::stl::string test = key.substr( 0, question );
		const bool unless = test[0] == '!';
		if ( unless ) test = test.substr( 1 );
		name = key.substr( question + 1 );
		return ( test == "hdr" || test == "srgb" ) != unless;
	}
	void flattenVmt( ext::valve::Vmt& dict, const ext::valve::KeyValues& shader, size_t depth ) {
		// (a condition's that holds over its unconditional one, wherever either is: Source's ParseMaterialVars)
		limen::stl::vector<limen::stl::string> conditioned;
		for ( auto& entry : shader.children ) {
			limen::stl::string name;
			if ( entry.block || !conditionHolds( lowercase( entry.key ), name ) ) continue;
			limen::stl::string value = lowercase( entry.value );
			std::replace( value.begin(), value.end(), '\\', '/' );
			dict.values[name] = value;
			conditioned.emplace_back( name );
		}
		for ( auto& entry : shader.children ) {
			limen::stl::string key = lowercase( entry.key );
			const size_t question = key.find( '?' );
			const bool conditional = question != limen::stl::string::npos && question > 0;
			if ( !entry.block && ( conditional || std::find( conditioned.begin(), conditioned.end(), key ) != conditioned.end() ) ) continue; // (a condition's: above)
			if ( entry.block ) {
				if ( key == "insert" || key == "replace" || dxBlockApplies( key ) ) flattenVmt( dict, entry, depth );
				// proxies as `proxies/<name>/<key>`, a name's second `proxies/<name>2/<key>`...
				else if ( key == "proxies" ) for ( auto& proxy : entry.children ) {
					if ( !proxy.block ) continue;
					limen::stl::string name = "proxies/" + lowercase( proxy.key );
					for ( size_t n = 2; dict.values.count( name + "/" ) && n < 16; ++n ) name = "proxies/" + lowercase( proxy.key ) + std::to_string( n );
					dict.values[name + "/"] = "";
					for ( auto& value : proxy.children ) if ( !value.block ) dict.values[name + "/" + lowercase( value.key )] = lowercase( value.value );
				}
				continue;
			}
			limen::stl::string value = lowercase( entry.value );
			std::replace( value.begin(), value.end(), '\\', '/' );
			if ( key == "include" ) {
				if ( depth < 8 ) loadVmtAt( dict, value, depth + 1 );
			} else {
				dict.values[key] = value;
			}
		}
	}

	bool parseVmtAt( ext::valve::Vmt& dict, const limen::stl::string& text, size_t depth ) {
		ext::valve::KeyValues vmt;
		ext::valve::parseKeyValues( vmt, text );
		for ( auto& shader : vmt.children ) {
			if ( !shader.block ) continue;
			limen::stl::string name = lowercase( shader.key );
			if ( name != "patch" ) dict.values["shader"] = name;
			flattenVmt( dict, shader, depth );
			return true;
		}
		return false;
	}

	bool loadVmtAt( ext::valve::Vmt& dict, const limen::stl::string& filename, size_t depth ) {
		limen::stl::string content;
		if ( !limen::io::readAsString( content, filename ) ) return false;
		parseVmtAt( dict, content, depth );
		return true;
	}
}

// a vmt is a shader name and a block of `$` parameters: a dictionary by lowercase name, the shader under `shader`; a patch takes its material's
bool ext::valve::parseVmt( ext::valve::Vmt& dict, const limen::stl::string& text ) {
	return parseVmtAt( dict, text, 0 );
}

bool ext::valve::loadVmt( ext::valve::Vmt& dict, const limen::stl::string& filename ) {
	return loadVmtAt( dict, filename, 0 );
}
limen::stl::string ext::valve::Vmt::text( const limen::stl::string& key, const limen::stl::string& fallback ) const {
	const auto found = values.find( key );
	float number = 0;
	return found == values.end() || ::numberIn( found->second, number ) ? fallback : found->second;
}
float ext::valve::Vmt::number( const limen::stl::string& key, float fallback ) const {
	const auto found = values.find( key );
	float number = 0;
	return found != values.end() && ::numberIn( found->second, number ) ? number : fallback;
}

bool ext::valve::loadVtf( pod::Image& image, const limen::stl::string& filename ) {
	limen::stl::vector<uint8_t> buffer;
	if ( !limen::io::readAsBuffer(buffer, filename) ) return false;

	const impl::VTFHeader* header = (const impl::VTFHeader*)(buffer.data());
	if ( strncmp(header->signature, "VTF", 3) != 0 ) return false;

	switch ( header->highResImageFormat ) {
		case impl::IMAGE_FORMAT_RGBA8888:
		case impl::IMAGE_FORMAT_RGB888:
		case impl::IMAGE_FORMAT_BGR888:
		case impl::IMAGE_FORMAT_BGR565:
		case impl::IMAGE_FORMAT_BGRX8888:
		case impl::IMAGE_FORMAT_BGRA8888:
		case impl::IMAGE_FORMAT_DXT1:
		case impl::IMAGE_FORMAT_DXT3:
		case impl::IMAGE_FORMAT_DXT5:
		case impl::IMAGE_FORMAT_RGBA16161616F: {
			break;
		}
		default: {
			LIMEN_MSG_ERROR("VTF '{}' has unrecognized format: 0x{:x}", filename, header->highResImageFormat);
		} break;
	}

	size_t singleFaceSize = 0;
	for ( int mip = 0; mip < header->mipmapCount; ++mip ) {
		int mipWidth = std::max(1, header->width >> mip);
		int mipHeight = std::max(1, header->height >> mip);
		singleFaceSize += impl::getMipSize(header->highResImageFormat, mipWidth, mipHeight);
	}

	size_t offset = header->headerSize;
	if ( header->lowResImageFormat != 0xFFFFFFFF ) {
		offset += impl::getMipSize(header->lowResImageFormat, header->lowResImageWidth, header->lowResImageHeight);
	}
	// (7.3: where its picture is, as its resources say: a sheet's, or another resource's, may be before it)
	if ( uint32_t at = 0; impl::resourceAt( buffer, 0x30, at ) && at < buffer.size() ) offset = at;
	int numFaces = 1;
	int numFrames = std::max<int>(1, header->frames);
	if ( singleFaceSize > 0 && numFrames > 0 ) {
		numFaces = (buffer.size() - offset) / (singleFaceSize * numFrames);
	}

	bool isHDR = (header->highResImageFormat == impl::IMAGE_FORMAT_RGBA16161616F);
	bool isCubemap = (header->flags & impl::TEXTUREFLAGS_ENVMAP) != 0 && numFaces >= 6;

	for ( int mip = header->mipmapCount - 1; mip > 0; --mip ) {
		int mipWidth = std::max(1, header->width >> mip);
		int mipHeight = std::max(1, header->height >> mip);
		offset += impl::getMipSize(header->highResImageFormat, mipWidth, mipHeight) * numFrames * numFaces;
	}

	int outputFaces = isCubemap ? 6 : 1;
	int bytesPerPixel = isHDR ? 8 : 4;
	image.size = { header->width, header->height * outputFaces };
	image.channels = 4;
	image.bpp = 8 * bytesPerPixel;
	image.layers = numFrames;
	image.format = isHDR ? limen::renderer::enums::Format::R16G16B16A16_SFLOAT : limen::renderer::enums::Format::R8G8B8A8_UNORM;
	image.pixels.resize( header->width * header->height * bytesPerPixel * outputFaces * numFrames );

	int faceSize = header->width * header->height;
	int blocksX = (header->width + 3) / 4;
	int blocksY = (header->height + 3) / 4;

	const int faceMap[6] = { 4, 5, 0, 1, 2, 3 };
	const int faceModes[6] = { 2, 0, 6, 1, 1, 3  };
	for ( int frame = 0; frame < numFrames; ++frame ) {
		for ( int face = 0; face < outputFaces; ++face ) {
			const uint8_t* data = buffer.data() + offset;
			int mappedFace = (isCubemap && face < 6) ? faceMap[face] : face;
			size_t outOffset = (frame * outputFaces + mappedFace) * faceSize * bytesPerPixel;
			uint8_t* outPixels = image.pixels.data() + outOffset;

			if ( header->highResImageFormat == impl::IMAGE_FORMAT_DXT1 ) {
				for ( int by = 0; by < blocksY; ++by ) {
					for ( int bx = 0; bx < blocksX; ++bx ) {
						impl::decompressDXT1Block(data + (by * blocksX + bx) * 8, outPixels, bx * 4, by * 4, header->width, header->height);
					}
				}
				offset += blocksX * blocksY * 8;
			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_DXT3 ) {
				for ( int by = 0; by < blocksY; ++by) {
					for ( int bx = 0; bx < blocksX; ++bx) {
						impl::decompressDXT3Block(data + (by * blocksX + bx) * 16, outPixels, bx * 4, by * 4, header->width, header->height);
					}
				}
				offset += blocksX * blocksY * 16;

			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_DXT5 ) {
				for ( int by = 0; by < blocksY; ++by) {
					for ( int bx = 0; bx < blocksX; ++bx) {
						impl::decompressDXT5Block(data + (by * blocksX + bx) * 16, outPixels, bx * 4, by * 4, header->width, header->height);
					}
				}
				offset += blocksX * blocksY * 16;
			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_BGRX8888 || header->highResImageFormat == impl::IMAGE_FORMAT_RGBA8888 ) {
				bool isRgba = (header->highResImageFormat == impl::IMAGE_FORMAT_RGBA8888);
				for ( auto i = 0; i < faceSize; ++i ) {
					outPixels[i * 4 + 0] = data[i * 4 + (isRgba ? 0 : 2)];
					outPixels[i * 4 + 1] = data[i * 4 + 1];
					outPixels[i * 4 + 2] = data[i * 4 + (isRgba ? 2 : 0)];
					outPixels[i * 4 + 3] = isRgba ? data[i * 4 + 3] : 255;
				}
				offset += faceSize * 4;
			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_BGR888 ) {
				for ( auto i = 0; i < faceSize; ++i ) {
					outPixels[i * 4 + 0] = data[i * 3 + 2];
					outPixels[i * 4 + 1] = data[i * 3 + 1];
					outPixels[i * 4 + 2] = data[i * 3 + 0];
					outPixels[i * 4 + 3] = 255;
				}
				offset += faceSize * 3;
			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_BGRA8888 ) {
				for ( auto i = 0; i < faceSize; ++i ) {
					outPixels[i * 4 + 0] = data[i * 4 + 2];
					outPixels[i * 4 + 1] = data[i * 4 + 1];
					outPixels[i * 4 + 2] = data[i * 4 + 0];
					outPixels[i * 4 + 3] = data[i * 4 + 3];
				}
				offset += faceSize * 4;
			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_RGB888 ) {
				for ( auto i = 0; i < faceSize; ++i ) {
					outPixels[i * 4 + 0] = data[i * 3 + 0];
					outPixels[i * 4 + 1] = data[i * 3 + 1];
					outPixels[i * 4 + 2] = data[i * 3 + 2];
					outPixels[i * 4 + 3] = 255;
				}
				offset += faceSize * 3;
			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_BGR565 ) {
				for ( auto i = 0; i < faceSize; ++i ) {
					uint16_t color = *(const uint16_t*)(data + i * 2);
					impl::decodeRGB565(color, outPixels[i * 4 + 0], outPixels[i * 4 + 1], outPixels[i * 4 + 2]);
					outPixels[i * 4 + 3] = 255;
				}
				offset += faceSize * 2;
			} else if ( header->highResImageFormat == impl::IMAGE_FORMAT_RGBA16161616F ) {
				limen::stl::memcpy(outPixels, data, faceSize * 8);
				offset += faceSize * 8;
			} else {
				LIMEN_MSG_ERROR("VTF '{}' has unimplemented format: 0x{:x}", filename, header->highResImageFormat );
			}

			if ( isCubemap ) {
				int mode = faceModes[mappedFace];
				if ( mode == 0 ) continue;
				limen::stl::vector<uint8_t> temp(faceSize * bytesPerPixel);
				limen::stl::memcpy(temp.data(), outPixels, faceSize * bytesPerPixel);

				int size = header->width;
				int max = size - 1;

				for ( int y = 0; y < size; ++y ) {
					for ( int x = 0; x < size; ++x ) {
						int srcX = x, srcY = y;

						switch ( mode ) {
							case 1: srcX = y; srcY = max - x; break; // 90 CW
							case 2: srcX = max - x; srcY = max - y; break; // 180
							case 3: srcX = max - y; srcY = x; break; // 90 CCW
							case 4: srcX = max - x; srcY = y; break; // Flip Horizontal
							case 5: srcX = x; srcY = max - y; break; // Flip Vertical
							case 6: srcX = y; srcY = x; break; // Transpose
							case 7: srcX = max - y; srcY = max - x; break; // Anti-Transpose
						}

						int srcIdx = (srcY * size + srcX) * bytesPerPixel;
						int dstIdx = (y * size + x) * bytesPerPixel;

						limen::stl::memcpy(&outPixels[dstIdx], &temp[srcIdx], bytesPerPixel);
					}
				}
			}
		}
	}

	image.filename = filename; // derived data is keyed by its source
	return true;
}

// image loaders: a vtf, and a vmt as its $basetexture from the same mount
static limen::init::Registration valveImageLoaders( []{
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "vtf" }, []( pod::Image& image, limen::asset::Payload& payload ) {
		return ext::valve::loadVtf( image, payload.filename );
	} );
	limen::asset::registerLoader<pod::Image>( limen::asset::Type::IMAGE, { "vmt" }, []( pod::Image& image, limen::asset::Payload& payload ) {
		ext::valve::Vmt vmt;
		if ( !ext::valve::loadVmt( vmt, payload.filename ) || vmt.text( "$basetexture" ).empty() ) return false;
		const size_t at = limen::string::lowercase( payload.filename ).rfind( "materials/" );
		const limen::stl::string root = at == limen::stl::string::npos ? "" : payload.filename.substr( 0, at );
		return ext::valve::loadVtf( image, FMT_FORMAT( "{}materials/{}.vtf", root, limen::string::replace( vmt.text( "$basetexture" ), "\\", "/" ) ) ); // (cable/cable's is cable\black)
	} );
}, []{ limen::asset::unregisterLoader( { "vtf", "vmt" }, TYPE_HASH( pod::Image ) ); } );
#endif
bool ext::valve::vtfSheet( const limen::stl::string& filename, Sheet& sheet ) {
	sheet = {};
	limen::stl::vector<uint8_t> buffer;
	if ( !limen::io::readAsBuffer( buffer, filename ) || buffer.size() < 80 || strncmp( (const char*) buffer.data(), "VTF", 3 ) != 0 ) return false;
	uint32_t at = 0;
	if ( !impl::resourceAt( buffer, 0x10, at ) || (size_t) at + 12 > buffer.size() ) return false;
	// its size, its version (1: four pictures a frame, the first drawn), its sequences: each its number, clamped, its frames, its length; each frame
	// how long and its part of the picture (psheet.cpp's CSheet)
	size_t p = (size_t) at + 4;
	bool ok = true;
	const auto i32 = [&]() -> int32_t { int32_t v = 0; if ( p + 4 > buffer.size() ) { ok = false; return 0; } std::memcpy( &v, buffer.data() + p, 4 ); p += 4; return v; };
	const auto f32 = [&]() -> float { float v = 0; if ( p + 4 > buffer.size() ) { ok = false; return 0; } std::memcpy( &v, buffer.data() + p, 4 ); p += 4; return v; };
	const int32_t version = i32(), sequences = i32();
	const int32_t pictures = version ? 4 : 1;
	for ( int32_t s = 0; s < sequences && ok && s < 64; ++s ) {
		Sheet::Sequence sequence;
		sequence.number = i32();
		sequence.clamp = i32() != 0;
		const int32_t frames = i32();
		f32(); // (its length: the sum of its frames')
		for ( int32_t f = 0; f < frames && ok && f < 512; ++f ) {
			Sheet::Frame frame;
			frame.seconds = f32();
			for ( int32_t k = 0; k < pictures; ++k ) { const float l = f32(), t = f32(), r = f32(), b = f32(); if ( k == 0 ) frame.uv = { l, t, r, b }; }
			sequence.frames.emplace_back( frame );
		}
		sheet.sequences.emplace_back( std::move( sequence ) );
	}
	return ok && !sheet.sequences.empty();
}
