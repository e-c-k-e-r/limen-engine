#if LIMEN_USE_VULKAN
#include <limen/ext/vulkan/vulkan.h>
#include <limen/engine/scene/settings.h>
#include "backend.h"
#include <limen/ext/vulkan/rendermodes/deferred.h>
#include <limen/ext/vulkan/texturetable.h>
#include <limen/ext/ffx/fsr.h>
#include <limen/ext/openvr/openvr.h>
#include <limen/utils/string/ext.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/residency.h>
#include <limen/engine/gi/static.h>
#include <limen/engine/ext.h>
#include <limen/utils/time/time.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/noise/noise.h>
#include <chrono>
#include <cstring>
#include <mutex>

// a scene's view: its deferred render mode (registered as "", which is what the rest of the renderer looks it up by), created and given back here,
// and what its passes read of the frame: its camera and settings (setCamera, setSettings) written into the deferred pass's uniforms
namespace {
	struct UniformDescriptor {
		struct Matrices {
			alignas(16) pod::Matrix4f view;
			alignas(16) pod::Matrix4f projection;

			alignas(16) pod::Matrix4f model;
			alignas(16) pod::Matrix4f previous;

			alignas(16) pod::Matrix4f iView;
			alignas(16) pod::Matrix4f iProjection;

			alignas(16) pod::Vector4f eyePos;
			alignas(16) pod::Vector4f skyEye; // (the camera the sky is drawn by: the views after the eyes)
		} matrices[2];

		struct Settings {
			struct Lengths {
				alignas(4) uint32_t lights = 0;
				alignas(4) uint32_t materials = 0;
				alignas(4) uint32_t textures = 0;
				alignas(4) uint32_t drawCommands = 0;
			} lengths;

			struct Mode {
				alignas(16) pod::Vector4f parameters;

				alignas(4) uint32_t mode;
				alignas(4) uint32_t scalar;

				alignas(4) uint32_t msaa;
				alignas(4) uint32_t frameAccumulate;
			} mode;

			struct Lighting {
				pod::Vector3f ambient;
				alignas(4) uint32_t indexSkybox;

				alignas(4) uint32_t maxShadows;
				alignas(4) uint32_t shadowSamples;
				alignas(4) uint32_t useLightmaps;
			} lighting;

			struct Fog {
				pod::Vector3f color;
				alignas(4) float stepScale;

				pod::Vector3f offset;
				alignas(4) float densityScale;

				alignas(8) pod::Vector2f range;
				alignas(4) float densityThreshold;
				alignas(4) float densityMultiplier;

				alignas(4) float absorbtion;
				// (the water that the camera is under: the height of its surface, its colour at the depth its light has gone (8 bits each, bit 24 set when the camera is under water at all), and how many metres that depth is)
				alignas(4) float waterSurface;
				alignas(4) uint32_t waterColor;
				alignas(4) float waterEnd;
				// (by distance: from, to, the most of it; its colour, 8 bits each)
				alignas(16) pod::Vector3f distance;
				alignas(4) uint32_t distanceColor;
			} fog;

			struct Bloom {
				alignas(4) float exposure;
				alignas(4) float gamma;
				alignas(4) float threshold;
				alignas(4) uint32_t padding2;
			} bloom;

			struct RT {
				alignas(4) float maxDistance;
				alignas(4) float skyLight;
				alignas(4) uint accumulated;
				alignas(4) uint accumulateLimit;

				alignas(4) uint samples;
				alignas(4) uint paths;
				alignas(4) uint temporalLength;
				alignas(4) uint lightmapsHaveGI;

				alignas(4) float lightClearance;
				alignas(4) float fireflies;
				alignas(4) uint checker;
				alignas(4) uint sparse;

				alignas(4) float tail;
				alignas(4) float field;
				alignas(4) uint split;
				alignas(4) float extrapolate;

				alignas(4) float lagFrom;
				alignas(4) float lagOver;
				alignas(4) float lagKeeps;
				alignas(4) float lightShare;
				alignas(4) uint padding7;
				alignas(4) uint calibrate;
				alignas(4) uint padding8;
				alignas(4) float tailGrid;
			} rt;

			struct Proxies {
				alignas(16) pod::Vector4f center[limen::renderer::ViewGI::PROXIES];
				alignas(16) pod::Vector4f extent[limen::renderer::ViewGI::PROXIES];
				alignas(16) pod::Vector4f rotation[limen::renderer::ViewGI::PROXIES];
				alignas(16) pod::Vector4f albedo[limen::renderer::ViewGI::PROXIES];
				alignas(4) uint32_t count;
				alignas(4) uint32_t dynamicFrozen;
				alignas(4) uint32_t fieldIdle;
				alignas(4) uint32_t lightEpoch;
				alignas(4) uint32_t lightTick;
				alignas(4) uint32_t padding4, padding5, padding6;
			} proxies;
		} settings;
	};

	using RtSettings = limen::renderer::RtSettings;

	struct View {
		limen::renderer::ViewId id = 0;
		ext::vulkan::DeferredRenderMode* mode = NULL;
		limen::renderer::ViewSettings settings;
		limen::renderer::Camera camera;
		UniformDescriptor previous = {}; // what was uploaded when the view last changed (its model matrices are the frame before's)
		struct { float threshold = -1, smoothness = -1; uint32_t size = 0; float scale = -1; } bloom; // as uploaded
		struct { uint64_t last = 0; } dof;
		struct { uint64_t last = 0; } exposure;
		uint32_t frameBase = 0; // the frame count the backend last saw the view change at (its textures): the accumulation counts from it
		limen::renderer::TextureId sky = 0; // (the scene's: setSky)
		ext::vulkan::Texture3D noise; // what its fog's density is read from
		ext::vulkan::Buffer shared; // its deferred pass's uniforms again, created at its first frame: what its scene's drawables read (setSceneSettings)
		limen::renderer::SceneId scene = 0; // what it draws (setScene)
		// a feed (ViewDesc::feed): drawn into `texture` (its colour blitted each frame it draws), its eyes in its own `camera` buffer that its scene's
		// draws read in its passes; its scene's table, noise and uniforms are the window's view's
		bool feed = false;
		limen::renderer::TextureId texture = 0;
		limen::renderer::ViewGI gi; // (setGI, each frame)
		limen::renderer::ViewPortals portals; // (setPortals, each frame)
		struct Eyes { pod::Matrix4f view[2], projection[2]; bool valid = false; } now, before; // (the frame's and the one before's, for culling against the depth of the one before)
		size_t eyesFrame = size_t( -1 ), eyesFrames = 0;
		struct {
			RtSettings settings;
			uint32_t epoch = 0; // one more each time its TLAS is rebuilt
			struct { uint64_t frame = ~0ull, hash = 0; uint32_t count = 0; } accumulation;
			// what its TLAS was built from
			uint64_t version = 0;
			bool built = false, dirty = false;
			limen::stl::vector<pod::Instance> instances;
			limen::stl::vector<pod::Matrix4f> models;
			limen::stl::vector<int32_t> notOpaque;
			limen::stl::vector<ext::vulkan::Graphic*> graphics;
			limen::stl::vector<ext::vulkan::AccelerationStructure> blases;
		} rt;
	};
	std::mutex viewsMutex;
	limen::stl::vector<View> views( 1 ); // [0]: none
	limen::stl::vector<limen::renderer::ViewId> unusedViews;
	// given back: not drawn from at once, destroyed a tick on (the frames in flight done with it)
	struct Retired { ext::vulkan::DeferredRenderMode* mode = NULL; ext::vulkan::Texture3D noise; ext::vulkan::Buffer shared; limen::renderer::TextureId texture = 0; uint8_t ticks = 1; };
	limen::stl::vector<Retired> retired;

	View* viewOf( limen::renderer::ViewId id ) { return id && id < ::views.size() && ::views[id].mode ? &::views[id] : NULL; }

	// what a view is drawn at: an upscaler's preset over what it is asked for
	float scaled( float scale ) {
	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		if ( ext::vulkan::settings::pipelines::fsr ) {
			auto mode = limen::string::lowercase( ext::fsr::preset );
			if ( mode == "native" ) return 1;
			if ( mode == "quality" ) return 1.0f / (1.5f);
			if ( mode == "balanced" ) return 1.0f / (1.7f);
			if ( mode == "performance" ) return 1.0f / (2.0f);
			if ( mode == "ultra" ) return 1.0f / (3.0f);
			LIMEN_MSG_WARNING("Invalid FFX FSR preset enum string specified: {}", mode);
			return 1;
		}
	#endif
		return scale;
	}

	// the fog's noise: perlin noise over a volume, as the scene's `noise` has it (amplitude, size, coefficients)
	void makeNoise( ext::vulkan::Texture3D& texture, const decltype( limen::renderer::ViewDesc::noise )& settings ) {
		texture.sampler.descriptor.addressMode = {
			ext::vulkan::enums::AddressMode::MIRRORED_REPEAT,
			ext::vulkan::enums::AddressMode::MIRRORED_REPEAT,
			ext::vulkan::enums::AddressMode::MIRRORED_REPEAT
		};

		static const unsigned seed = (unsigned) rand(); // one a process: a view recreated (a restart) has the same fog
		limen::PerlinNoise noiseGenerator;
		noiseGenerator.seed( settings.seed >= 0 ? (unsigned) settings.seed : seed );

		float high = std::numeric_limits<float>::min();
		float low = std::numeric_limits<float>::max();
		float amplitude = settings.amplitude;
		pod::Vector3ui size = settings.size;
		pod::Vector3d coefficients = { settings.coefficients.x, settings.coefficients.y, settings.coefficients.z };

		limen::stl::vector<uint8_t> pixels(size.x * size.y * size.z);
		limen::stl::vector<float> perlins(size.x * size.y * size.z);
		for ( uint32_t z = 0; z < size.z; ++z ) {
		for ( uint32_t y = 0; y < size.y; ++y ) {
		for ( uint32_t x = 0; x < size.x; ++x ) {
			float nx = (float) x / (float) size.x;
			float ny = (float) y / (float) size.y;
			float nz = (float) z / (float) size.z;

			float n = amplitude * noiseGenerator.noise(coefficients.x * nx, coefficients.y * ny, coefficients.z * nz);
			high = std::max( high, n );
			low = std::min( low, n );
			perlins[x + y * size.x + z * size.x * size.y] = n;
		}
		}
		}
		for ( uint32_t i = 0; i < perlins.size(); ++i ) {
			float n = perlins[i];
			n = n - floor(n);
			float normalized = (n - low) / (high - low);
			if ( normalized >= 1.0f ) normalized = 1.0f;
			pixels[i] = static_cast<uint8_t>(floor(normalized * 255));
		}
		texture.fromBuffers( (void*) pixels.data(), pixels.size(), limen::renderer::enums::Format::R8_UNORM, size.x, size.y, size.z, 1 );
	}

	// where the sky is in the table the window's view last wrote (a feed's passes read the same table)
	size_t tableSky = 0;
	// the texture table every pass reads (ext::vulkan::TextureTable): its scene's images (setImages), the lights' maps after them (setShadows), its sky last; where the sky the lighting reads is
	bool updateTable( View& view, size_t& indexSkybox ) {
		if ( view.feed ) { indexSkybox = ::tableSky; return false; }
		static thread_local limen::stl::vector<VkDescriptorImageInfo> flat, cube;
		static thread_local limen::stl::vector<ext::vulkan::Texture2D> shadowFlat;
		static thread_local limen::stl::vector<ext::vulkan::TextureCube> shadowCube;
		ext::vulkan::shadowMaps( view.id, shadowFlat, shadowCube );
		flat.clear(); cube.clear();
		const auto infoOf = []( const ext::vulkan::Texture& texture, const ext::vulkan::Texture& missing ) {
			const auto& from = texture.view != VK_NULL_HANDLE ? texture : missing;
			VkDescriptorImageInfo info = {}; info.sampler = from.sampler.sampler; info.imageView = from.view; info.imageLayout = from.layout;
			return info;
		};
		static thread_local limen::stl::vector<limen::renderer::TextureId> flatIds, cubeIds;
		int32_t skyPlace = -1;
		if ( !ext::vulkan::sceneImages( view.scene, flatIds, cubeIds, skyPlace ) ) { flatIds.clear(); cubeIds.clear(); }
		for ( auto id : flatIds ) flat.emplace_back( ext::vulkan::textureInfo( id, limen::renderer::TextureKind::FLAT ) );
		for ( auto& texture : shadowFlat ) flat.emplace_back( infoOf( texture, ext::vulkan::Texture2D::empty ) );
		for ( auto id : cubeIds ) cube.emplace_back( ext::vulkan::textureInfo( id, limen::renderer::TextureKind::CUBE ) );
		for ( auto& texture : shadowCube ) cube.emplace_back( infoOf( texture, ext::vulkan::TextureCube::empty ) );
		indexSkybox = skyPlace >= 0 && skyPlace < (int32_t) cubeIds.size() ? (size_t) skyPlace : cube.size();
		cube.emplace_back( ext::vulkan::textureInfo( view.sky, limen::renderer::TextureKind::CUBE ) );
		::tableSky = indexSkybox;
		return ext::vulkan::textureTable().update( flat, cube );
	}

	// the deferred pass's uniforms, its bloom's and DOF's, and its textures (the noise; the 2D images and cube maps are the texture table's)
	void bindBuffers( View& view, ext::vulkan::Graphic& graphic, const limen::stl::string& shaderType, const limen::stl::string& shaderPipeline ) {
		LIMEN_PROFILE_ZONE("scene: bind buffers"); // (a descriptor rewrite in here is what makes the render mode re-record, see `profile counters`)
		if ( !graphic.initialized ) return;
		const auto& rt = view.rt.settings;
		const auto& settings = view.settings;
		const auto& camera = view.camera;
		const uint32_t maxTextures2D = limen::scene::settings.max.textures2D;

		const float bloomThreshold = view.settings.bloom.threshold;
		// (when it changed: its weights)
		if ( ext::vulkan::settings::pipelines::bloom && graphic.material.hasShader("compute", "bloom-down") ) {
			const float smoothness = view.settings.bloom.smoothness;
			const uint32_t size = view.settings.bloom.size;
			const float scale = view.settings.bloom.scale;
			if ( view.bloom.threshold != bloomThreshold || view.bloom.smoothness != smoothness || view.bloom.size != size || view.bloom.scale != scale ) {
				auto& shader = graphic.material.getShader("compute", "bloom-down");
				struct UniformDescriptor {
					float threshold;
					float smoothness;
					uint32_t size;
					float scale;

					float weights[32];
				};
				UniformDescriptor uniforms = {
					.threshold = bloomThreshold,
					.smoothness = smoothness,
					.size = size,
					.scale = scale,
				};

				uint kernelSize = uniforms.size * 2 + 1;
				float sigma = kernelSize / (6 * std::max(0.001f, uniforms.smoothness));

				float sum = 0;
				limen::stl::vector<float> tempWeights(uniforms.size);
				tempWeights[0] = (1.0f / (sqrtf(2.0f * M_PI) * sigma));
				sum = tempWeights[0];

				for ( auto i = 1; i < uniforms.size; ++i ) {
					float x = (float) i;
					tempWeights[i] = (expf(-(x * x) / (2.0f * sigma * sigma)) / (sqrtf(2.0f * M_PI) * sigma));
					sum += 2.0f * tempWeights[i];
				}

				// normalize
				for ( auto i = 0; i < uniforms.size; ++i ) uniforms.weights[i] = tempWeights[i] / sum;

				view.bloom = { bloomThreshold, smoothness, size, scale };
				if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
			}
		}

		if ( ext::vulkan::settings::pipelines::dof && graphic.material.hasShader("compute", "dof-down") ) {
			auto& shader = graphic.material.getShader("compute", "dof-down");

			struct UniformDescriptor {
				float distance;
				float range;
				float maxCoc;
				float nearPlane;

				float speed;
				float dt;
				uint32_t autofocus;
				float skyScale;
			};

		#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
			auto projection = ext::fsr::getJitterMatrix() * camera.eyes[0].projection;
		#else
			auto projection = camera.eyes[0].projection;
		#endif

			// The depth becomes a distance by the near plane of the projection (reversed and infinite: the depth is near / distance), which the camera does not have when the scene is created: it is the identity then. It is looked at every frame
			const float nearPlane = projection(2,3);
			if ( nearPlane > 0.0f && projection(3,3) == 0.0f ) { // (a perspective's: an orthographic view has no distance to focus by)
				// (every frame: the time the eye has to move to what it looks at is of the frame)
				const uint64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>( std::chrono::steady_clock::now().time_since_epoch() ).count();
				const float dt = view.dof.last ? std::clamp( float( double( now - view.dof.last ) * 1.0e-9 ), 0.0f, 0.25f ) : 0.0f;
				view.dof.last = now;
				UniformDescriptor uniforms = {
					.distance = settings.dof.distance,
					.range = settings.dof.range,
					.maxCoc = settings.dof.maxCoc,
					.nearPlane = nearPlane,
					.speed = settings.dof.speed,
					.dt = dt,
					.autofocus = settings.dof.autofocus ? 1u : 0u,
					.skyScale = settings.skyScale,
				};
				if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
			}
		}


		// the exposure found from how bright the frame is (display/exposure): each frame, with the time since the last
		if ( graphic.material.hasShader( "compute", "exposure" ) ) {
			auto& shader = graphic.material.getShader( "compute", "exposure" );
			const auto& a = settings.adaptation;
			const uint64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>( std::chrono::steady_clock::now().time_since_epoch() ).count();
			const float dt = view.exposure.last ? std::clamp( float( double( now - view.exposure.last ) * 1.0e-9 ), 0.0f, 0.25f ) : 0.0f;
			view.exposure.last = now;
			struct { uint32_t enabled; float min, max, rate, bright, target, floor, hold, dt, padding[3]; } uniforms = {
				.enabled = a.enabled ? 1u : 0u, .min = a.min, .max = a.max, .rate = a.rate, .bright = a.bright, .target = a.target, .floor = a.floor, .hold = a.hold, .dt = dt,
			};
			if ( shader.hasUniform( "UBO" ) ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer( "UBO" ) );
		}

		// What is bound is the noise (samplerNoise), in the graphic's own list: an image is only written when what it should alias is not what it aliases already (view, sampler and layout),
		// which is also how it is known whether the descriptor sets have to be rewritten (below)
		auto& bound = graphic.material.textures;
		size_t slot = 0;
		bool changed = false;
		auto put = [&]( const limen::stl::string& variable, const ext::vulkan::Texture& source ) {
			if ( slot < bound.size() && bound[slot].variable == variable ) {
				// (aliasTexture() builds the alias's descriptor from the source's view, sampler and layout, not from the source's own descriptor, which can be stale: that is what is compared)
				auto& current = bound[slot].texture.descriptor;
				// (the image too: a view destroyed and recreated for another image can get its old handle back, and a set holding a copy of the old one is not the new one)
				if ( current.imageView != source.view || bound[slot].texture.image != source.image || current.sampler != source.sampler.sampler || current.imageLayout != source.layout ) {
					bound[slot].texture.aliasTexture( source );
					changed = true;
				}
			} else {
				if ( slot < bound.size() ) bound[slot] = ext::vulkan::NamedTexture{ variable };
				else bound.emplace_back( ext::vulkan::NamedTexture{ variable } );
				bound[slot].texture.aliasTexture( source );
				changed = true;
			}
			++slot;
		};

		// the 2D images and the cube maps are the table that every pass reads (ext::vulkan::TextureTable), the same wherever it is asked: what is left for the graphic's own list is the noise
		size_t indexSkybox = 0;
		const bool tableChanged = ::updateTable( view, indexSkybox );
		if ( shaderPipeline == "deferred" ) put( "samplerNoise", view.noise );
		if ( bound.size() > slot ) { bound.erase( bound.begin() + slot, bound.end() ); changed = true; } // (fewer than before)

		auto& previousUniforms = view.previous;
		// the frames accumulated, counted from what the backend last saw change (the engine counts from the camera's moves; all ones: a GI warm-up)
		if ( settings.frame != 0xFFFFFFFFu && settings.frame < view.frameBase ) view.frameBase = 0; // (the engine's count started again)
		const uint32_t frameTick = settings.frame == 0xFFFFFFFFu ? settings.frame : settings.frame - view.frameBase;

		// update uniform information
		UniformDescriptor uniforms; {
			for ( auto i = 0; i < 2; ++i ) {
			#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
				auto projection = ext::fsr::getJitterMatrix() * camera.eyes[i].projection;
			#else
				auto projection = camera.eyes[i].projection;
			#endif
				// (where the sky's camera is: its view is the eye's view of the sky, and the camera's own position is the player's, so it is read from the view)
				const auto skyView = limen::matrix::inverse( camera.sky[i] );
				// (an eye is where the camera is, a headset's moved by its eye)
				pod::Vector3f eye = camera.position;
			#if LIMEN_USE_OPENVR
				if ( ext::openvr::enabled && i > 0 ) { const auto iView = limen::matrix::inverse( camera.eyes[i].view ); eye = { iView(0,3), iView(1,3), iView(2,3) }; }
			#endif
				uniforms.matrices[i] = UniformDescriptor::Matrices{
					.view = camera.eyes[i].view,
					.projection = projection,

					.model = projection * camera.eyes[i].view,
					.previous = previousUniforms.matrices[i].model,

					.iView = limen::matrix::inverse( camera.eyes[i].view ),
					.iProjection = limen::matrix::inverse( projection ),

					.eyePos = eye,
					.skyEye = pod::Vector4f{ skyView(0,3), skyView(1,3), skyView(2,3), 1.0f },
				};
			}
			uniforms.settings.lengths = UniformDescriptor::Settings::Lengths{
				.lights = ext::vulkan::arraySent( view.scene, limen::renderer::SceneArray::LIGHTS ) / sizeof( pod::Light ), // (every entry of the buffer, which is more than `max` when lights are off: those keep their place, and the ones that are on come after them. It is never more than the 256 a tile lists)
				.materials = MIN( ext::vulkan::arraySent( view.scene, limen::renderer::SceneArray::MATERIALS ) / sizeof( pod::Material ), maxTextures2D ),
				.textures = MIN( ext::vulkan::arraySent( view.scene, limen::renderer::SceneArray::TEXTURES ) / sizeof( pod::Texture ), maxTextures2D ),
				.drawCommands = MIN( 0, maxTextures2D ),
			};
			uniforms.settings.mode = UniformDescriptor::Settings::Mode{
				.parameters = settings.parameters,

				.mode = settings.mode,
				.scalar = settings.scalar,

				.msaa = ext::vulkan::settings::msaa,
				.frameAccumulate = frameTick,
			};
			uniforms.settings.lighting = UniformDescriptor::Settings::Lighting{
				.ambient = settings.ambient,
				.indexSkybox = indexSkybox,

				.maxShadows = settings.maxShadows,
				.shadowSamples = settings.shadowSamples,
				.useLightmaps = settings.lightmaps,
			};
			const auto byte = []( float v ) { return uint32_t( std::clamp( v, 0.0f, 1.0f ) * 255.0f + 0.5f ); };
			uniforms.settings.fog = UniformDescriptor::Settings::Fog{
				.color = settings.fog.color,
				.stepScale = settings.fog.stepScale,

				.offset = settings.fog.offset,
				.densityScale = settings.fog.densityScale,

				.range = settings.fog.range,
				.densityThreshold = settings.fog.densityThreshold,
				.densityMultiplier = settings.fog.densityMultiplier,

				.absorbtion = settings.fog.absorption,
				.waterSurface = settings.water.under ? settings.water.surface : 0.0f,
				.waterColor = settings.water.under ? byte( settings.water.color.x ) | ( byte( settings.water.color.y ) << 8 ) | ( byte( settings.water.color.z ) << 16 ) | 0x1000000u : 0u,
				.waterEnd = settings.water.under ? settings.water.end : 0.0f,
				.distance = settings.fog.distance,
				.distanceColor = byte( settings.fog.distanceColor.x ) | ( byte( settings.fog.distanceColor.y ) << 8 ) | ( byte( settings.fog.distanceColor.z ) << 16 ),
			};
			uniforms.settings.bloom = UniformDescriptor::Settings::Bloom{
				.exposure = settings.exposure,
				.gamma = settings.gamma,
				.threshold = bloomThreshold,
			};
			// (a view that stands still, with the lights where they were and what is traced as it was: a frame's paths are added to the frames' before it, a mean of them, see `rt.accumulate`. Once a frame)
			uint32_t accumulated = 0xFFFFFFFFu;
			if ( rt.accumulate ) {
				auto& state = view.rt.accumulation;
				if ( state.frame != limen::time::frame ) {
					state.frame = limen::time::frame;
					uint64_t hash = limen::algo::fnv_constants<uint64_t>::basis;
					const auto mix = [&]( const void* data, size_t size ) { hash = limen::algo::fnv1a_bytes<uint64_t>( data, size, hash ); };
					for ( auto i = 0; i < 2; ++i ) { mix( &uniforms.matrices[i].view, sizeof(uniforms.matrices[i].view) ); mix( &uniforms.matrices[i].projection, sizeof(uniforms.matrices[i].projection) ); }
					// (the lights as they were sent, the objects and the poses: the skinned BLASes are refit by the GPU and nothing here sees it, the pose is what was sent)
					for ( auto array : { limen::renderer::SceneArray::LIGHTS, limen::renderer::SceneArray::OBJECTS, limen::renderer::SceneArray::JOINTS_PREVIOUS } ) { uint64_t version = 0; ext::vulkan::arraySent( view.scene, array, &version ); mix( &version, sizeof(version) ); }
					mix( &view.rt.epoch, sizeof(view.rt.epoch) );
					mix( &rt.samples, sizeof(rt.samples) ); mix( &rt.paths, sizeof(rt.paths) );
					mix( &settings.ambient, sizeof(settings.ambient) ); mix( &indexSkybox, sizeof(indexSkybox) );
					state.count = hash == state.hash ? state.count + 1 : 0;
					state.hash = hash;
				}
				accumulated = state.count;
			}
			// (the paths for one pixel in n by n come from a pass the renderer has when the paths' light is kept, the frame is not multisampled and there is one eye: the shading gathers them only then)
			bool sparse = rt.sparse > 1 && rt.temporal > 0 && ext::vulkan::settings::msaa <= 1;
		#if LIMEN_USE_OPENVR
			if ( ext::openvr::enabled ) sparse = false;
		#endif
			uniforms.settings.rt = UniformDescriptor::Settings::RT{
				.maxDistance = rt.maxDistance,
				.skyLight = rt.skyLight,
				.accumulated = accumulated,
				.accumulateLimit = rt.accumulateLimit,

				.samples = rt.samples,
				.paths = rt.paths,
				.temporalLength = rt.temporal,
				.lightmapsHaveGI = rt.bakedGI ? 1u : 0u,

				.lightClearance = rt.lightClearance,
				.fireflies = rt.fireflies,
				.checker = rt.checker,
				.sparse = sparse ? rt.sparse : 0u,

				.tail = rt.tail,
				.field = rt.field,
				.split = rt.split,
				.extrapolate = rt.extrapolate,

				.lagFrom = rt.lagFrom,
				.lagOver = rt.lagOver,
				.lagKeeps = rt.lagKeeps,
				.lightShare = rt.lightShare,
				.calibrate = rt.calibrate,
				.tailGrid = rt.tailGrid,
			};
			// (what moves, as the shapes the physics has of it, and whether the field and what moves are still: the engine's GI, setGI)
			const auto& gi = view.gi;
			uniforms.settings.proxies = {};
			uniforms.settings.proxies.count = std::min( gi.count, limen::renderer::ViewGI::PROXIES );
			for ( uint32_t i = 0; i < uniforms.settings.proxies.count; ++i ) {
				uniforms.settings.proxies.center[i] = gi.center[i]; uniforms.settings.proxies.extent[i] = gi.extent[i];
				uniforms.settings.proxies.rotation[i] = gi.rotation[i]; uniforms.settings.proxies.albedo[i] = gi.albedo[i];
			}
			uniforms.settings.proxies.dynamicFrozen = gi.dynamicFrozen ? 1u : 0u;
			uniforms.settings.proxies.lightEpoch = gi.lightEpoch;
			uniforms.settings.proxies.lightTick = uint32_t( limen::time::frame );
			uniforms.settings.proxies.fieldIdle = gi.fieldIdle ? 1u : 0u;
		}

		// rewrite the descriptor sets only when what they point at changed (a different count, view, sampler or layout in any slot: `changed`, above)
		// (a change of the table is not a write of a set: it is the table's, and is written. It is a change of what is seen all the same, which the accumulation of frames starts again for)
		const bool accumulationReset = changed || tableChanged;

		if ( graphic.material.hasShader(shaderType, shaderPipeline) ) {
			auto& shader = graphic.material.getShader(shaderType, shaderPipeline);
			if ( changed ) {
				auto samplerNoiseDefinition = shader.getDefinition("samplerNoise"); // (the 2D images and the cube maps are the table's: what the graphic's list has is the noise)
				// the sets that are written are those of the pipeline of the shader: the graphic's own descriptor is its default pipeline's (for the deferred blitter, the blit to the swapchain), and the lighting is a compute pipeline of its own
				const limen::stl::vector<ext::vulkan::Shader::Metadata::Definition> filter = { samplerNoiseDefinition };
				if ( graphic.updateDescriptorSets( shaderPipeline, filter ) == 0 ) {
					auto descriptor = graphic.descriptor;
					graphic.getDescriptorSet( descriptor ).update( graphic, descriptor, filter );
				}
				// (the shader of the GI's passes reads the same textures, in the same list: its sets are written when the shading's are)
				if ( shaderPipeline == "deferred" ) for ( const char* name : { "deferred-gi", "gi", "pt-filter", "pt-paths", "bake" } ) if ( graphic.material.hasShader( shaderType, name ) ) graphic.updateDescriptorSets( name, filter );
			}
			if ( shader.hasUniform("UBO") ) {
				shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
				// (and the shader of the GI's passes has the same uniforms)
				if ( shaderPipeline == "deferred" ) for ( const char* name : { "deferred-gi", "gi", "pt-filter", "pt-paths", "bake" } ) if ( graphic.material.hasShader( shaderType, name ) ) {
					auto& giShader = graphic.material.getShader( shaderType, name );
					if ( giShader.hasUniform("UBO") ) giShader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), giShader.getUniformBuffer("UBO") );
				}
			}
		}

		// (its own copy, which its scene's drawables read: created at its first frame)
		if ( !view.shared.buffer ) {
			view.shared.initialize( (const void*) &uniforms, sizeof( uniforms ), ext::vulkan::enums::Buffer::UNIFORM );
			if ( view.scene && !view.feed ) { ext::vulkan::setSceneSettings( view.scene, view.shared ); ext::vulkan::rebindDrawables( view.scene ); }
		} else view.shared.update( (const void*) &uniforms, sizeof( uniforms ) );

		const bool moved = !limen::matrix::equals( uniforms.matrices[0].view, previousUniforms.matrices[0].view, 0.0001f );
		if ( view.feed ) { previousUniforms = uniforms; return; } // (its moves start no frames accumulated again)
		if ( accumulationReset || moved ) {
			// (the engine starts its count again when the camera moved; what changed here starts it here)
			if ( accumulationReset && settings.frame != 0xFFFFFFFFu ) view.frameBase = settings.frame + 1;
			ext::vulkan::states::frameAccumulateReset = true;
			previousUniforms = uniforms;
		}
	}

	// the camera its scene's draws read: the eyes, the sky's camera's (a map's 3D skybox) after them with their projections, an upscaler's jitter on all, and the frame before's eyes last (culling reads
	// the depth of the frame before, from them: zeros, none, on the first frames and after a cut)
	void writeCamera( View& view ) {
		pod::Camera::Viewports viewport;
		const auto& camera = view.camera;
		for ( size_t i = 0; i < 2; ++i ) {
			const auto& eye = camera.eyes[i < camera.count ? i : 0];
			viewport.matrices[i] = { eye.view, eye.projection };
			viewport.matrices[2 + i] = { camera.sky[i < camera.count ? i : 0], eye.projection };
			viewport.matrices[4 + i] = { eye.view, eye.projection };
		}
	#if LIMEN_USE_FFX_FSR || LIMEN_USE_FFX_SDK
		if ( ext::fsr::initialized ) {
			auto jitter = ext::fsr::getJitterMatrix();
			for ( auto i = 0; i < limen::camera::maxViews; ++i ) viewport.matrices[i].projection = jitter * viewport.matrices[i].projection;
		}
	#endif
		if ( view.eyesFrame != limen::time::frame ) {
			view.eyesFrame = limen::time::frame; view.before = view.now;
			for ( size_t eye = 0; eye < 2; ++eye ) { view.now.view[eye] = viewport.matrices[eye].view; view.now.projection[eye] = viewport.matrices[eye].projection; }
			view.now.valid = true;
			view.eyesFrames = view.before.valid ? view.eyesFrames + 1 : 0;
			if ( view.eyesFrames > 0 ) {
				const auto place = [&]( const pod::Matrix4f& m ) { return limen::matrix::multiply( limen::matrix::inverse( m ), pod::Vector3f{ 0, 0, 0 }, 1.0f ); };
				const auto ahead = [&]( const pod::Matrix4f& m ) { return limen::matrix::multiply( limen::matrix::inverse( m ), pod::Vector3f{ 0, 0, 1 }, 0.0f ); };
				const bool jumped = limen::vector::magnitude( place( view.now.view[0] ) - place( view.before.view[0] ) ) > 2.0f || limen::vector::dot( limen::vector::normalize( ahead( view.now.view[0] ) ), limen::vector::normalize( ahead( view.before.view[0] ) ) ) < 0.94f;
				if ( jumped ) view.eyesFrames = 0;
			}
		}
		for ( size_t eye = 0; eye < 2; ++eye ) {
			auto& slot = viewport.matrices[4 + eye];
			if ( view.eyesFrames > 1 && !view.feed ) { slot.view = view.before.view[eye]; slot.projection = view.before.projection[eye]; }
			else { slot.view = pod::Matrix4f{}; slot.projection = pod::Matrix4f{}; } // all zeros: the shader takes it for none (a feed's: the window's depth is no use to it)
		}
		if ( view.feed ) {
			if ( view.mode && view.mode->hasBuffer( "camera" ) ) view.mode->getBuffer( "camera" ).update( (const void*) &viewport, sizeof( viewport ) );
			return;
		}
		ext::vulkan::uploadArray( view.scene, limen::renderer::SceneArray::CAMERA, (const void*) &viewport, sizeof( viewport ), {} );
		// what it sees through portals: their views drawn after its own, as many as it has, and what is halfway through one, its drawable's again (a change
		// of how many, or of a ghost's drawable, records its draws again)
		ext::vulkan::uploadArray( view.scene, limen::renderer::SceneArray::PORTALS, (const void*) &view.portals, sizeof( view.portals ), {} );
		if ( view.mode ) {
			bool same = view.mode->portalViews == view.portals.count && view.mode->portalGhosts == view.portals.ghosts;
			for ( uint32_t i = 0; same && i < view.portals.ghosts; ++i ) same = view.mode->portalGhostDrawables[i] == view.portals.ghost[i].drawable;
			if ( !same ) {
				view.mode->portalViews = view.portals.count; view.mode->portalGhosts = view.portals.ghosts;
				for ( uint32_t i = 0; i < view.portals.ghosts; ++i ) view.mode->portalGhostDrawables[i] = view.portals.ghost[i].drawable;
				view.mode->rerecord = true;
			}
		}
	}

	// the view's blitter (the frame's time, its gamma and exposure) and its passes' uniforms
	void bind( View& view ) {
		::writeCamera( view );
		auto& renderMode = *view.mode;
		auto& blitter = renderMode.getBlitter();
		if ( ext::vulkan::settings::pipelines::deferred ) bindBuffers( view, blitter, blitter.material.hasShader( "compute", "deferred" ) ? "compute" : "fragment", "deferred" );
		if ( blitter.material.hasShader( "fragment" ) ) {
			auto& shader = blitter.material.getShader( "fragment" );
			// (display() in the shaders' functions: a frame, tone mapped, for the swapchain's encoding)
			struct {
				float curTime = 0;
				float gamma = 1.0;
				float exposure = 1.0;
				uint32_t flags = 0;
				float white = 80.0f; // (as the shaders' UBO: 20 bytes, no padding, a copy each frame in flight at that stride)
				
			} uniforms = {
				.curTime = limen::physics::time::current,
				.gamma = view.settings.gamma * limen::renderer::settings::display.gamma,
				.exposure = view.settings.exposure,
				.flags = 1u | ( ext::vulkan::settings::formats::encoding() << 1 ) | ( view.settings.curve == limen::renderer::ViewSettings::LINEAR ? 8u : 0u ),
				.white = limen::renderer::settings::display.white,
			};
			if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
		}
	}
}

limen::renderer::ViewId ext::vulkan::createView( const limen::renderer::ViewDesc& desc ) {
	const bool feed = desc.feed.x > 0 && desc.feed.y > 0;
	limen::renderer::ViewId id;
	{
		std::lock_guard<std::mutex> lock( ::viewsMutex );
		if ( !::unusedViews.empty() ) { id = ::unusedViews.back(); ::unusedViews.pop_back(); }
		else { id = (limen::renderer::ViewId) ::views.size(); ::views.emplace_back(); }
		::views[id] = View{};
	}
	ext::vulkan::Texture3D noise;
	::makeNoise( noise, desc.noise );
	auto* mode = new ext::vulkan::DeferredRenderMode(); // (value-initialized, as the component it was)
	auto& renderMode = *mode;
	renderMode.blitter.material.addTexture( "samplerNoise" ).aliasTexture( noise ); // (its passes' sets are written with it from the first)
	renderMode.blitter.descriptor.renderMode = "Swapchain";
	renderMode.blitter.descriptor.subpass = 0;
	renderMode.scale = ::scaled( desc.scale );
	renderMode.metadata.eyes = desc.eyes;
	renderMode.viewPosts = desc.post;
	LIMEN_MSG_DEBUG_IN(Render, "Geometry render scale: {:.3f}", renderMode.scale);
#if LIMEN_USE_OPENVR
	if ( ext::openvr::enabled && !feed ) renderMode.metadata.eyes = 2;
#endif
	if ( ext::vulkan::settings::pipelines::deferred ) renderMode.metadata.pipelines.emplace_back( ext::vulkan::settings::pipelines::names::deferred );
	if ( ext::vulkan::settings::pipelines::culling ) renderMode.metadata.pipelines.emplace_back( ext::vulkan::settings::pipelines::names::culling );
	if ( ext::vulkan::settings::pipelines::rt && !feed ) renderMode.metadata.pipelines.emplace_back( "skinning" );
	renderMode.metadata.pipelines.emplace_back( "particles" ); // (ext::vulkan::particles: theirs moved before the frame's passes)
	renderMode.metadata.name = "";
	// a feed: its size, drawing the window's view's graphics (target "") with its own eyes, after the window's view, its colour into its texture
	limen::renderer::TextureId texture = 0;
	if ( feed ) {
		renderMode.width = desc.feed.x; renderMode.height = desc.feed.y; renderMode.scale = 1.0f;
		renderMode.metadata.offscreen = true;
		renderMode.metadata.eyes = 1;
		renderMode.setTarget( "" );
		pod::Image image;
		limen::stl::vector<uint8_t> black( size_t( desc.feed.x ) * desc.feed.y * 4, 0 );
		for ( size_t i = 3; i < black.size(); i += 4 ) black[i] = 255;
		limen::image::load( image, black, desc.feed, 8, 4 );
		limen::renderer::TextureDesc made;
		made.srgb = true; made.mips = false; made.address = limen::renderer::TextureAddress::CLAMP_TO_EDGE;
		texture = ext::vulkan::createTexture( image, made );
		// (each frame it draws: its colour, its shading's linear light, into the texture's sRGB, clamped where it is past white; the texture read by the window's next)
		renderMode.bindCallback( ext::vulkan::RenderMode::CALLBACK_END, [mode, texture]( VkCommandBuffer commandBuffer, size_t frame ) {
			ext::vulkan::Texture target;
			if ( !mode->hasAttachment( "color" ) || !ext::vulkan::textureOf( texture, target ) || target.image == VK_NULL_HANDLE ) return;
			const auto& color = mode->getAttachment( "color" );
			VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			ext::vulkan::Texture::setImageLayout( commandBuffer, color.getImage( frame ), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, range );
			ext::vulkan::Texture::setImageLayout( commandBuffer, target.image, target.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, range );
			VkImageBlit blit = {};
			blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
			blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
			blit.srcOffsets[1] = { (int32_t) mode->width, (int32_t) mode->height, 1 };
			blit.dstOffsets[1] = { (int32_t) target.width, (int32_t) target.height, 1 };
			vkCmdBlitImage( commandBuffer, color.getImage( frame ), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR );
			ext::vulkan::Texture::setImageLayout( commandBuffer, target.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, target.layout, range );
			ext::vulkan::Texture::setImageLayout( commandBuffer, color.getImage( frame ), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, range );
		} );
	}
	const limen::stl::string name = feed ? FMT_FORMAT( "feed#{}", id ) : limen::stl::string( "" );
	renderMode.metadata.name = name;
	if ( ext::vulkan::settings::experimental::registerRenderMode || feed ) {
		ext::vulkan::addRenderMode( &renderMode, name );
	} else {
		renderMode.initialize( ext::vulkan::device );
		renderMode.tick();
	}
	ext::vulkan::states::rebuild = true;

	std::lock_guard<std::mutex> lock( ::viewsMutex );
	::views[id].id = id;
	::views[id].mode = mode;
	::views[id].noise = noise;
	::views[id].feed = feed;
	::views[id].texture = texture;
	return id;
}
limen::renderer::TextureId ext::vulkan::viewTexture( limen::renderer::ViewId id ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	const auto* view = ::viewOf( id );
	return view && view->feed ? view->texture : 0;
}
void ext::vulkan::destroyView( limen::renderer::ViewId id ) {
	ext::vulkan::releaseShadows( id );
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	ext::vulkan::unregisterRenderMode( view->mode ); // (the next scene's makes its own: it finds none)
	if ( view->scene ) { ext::vulkan::setSceneNoise( view->scene, ext::vulkan::Texture3D::empty ); ext::vulkan::setSceneSettings( view->scene, ext::vulkan::Buffer::empty ); ext::vulkan::rebindDrawables( view->scene ); } // (its noise and uniforms are let go)
	::retired.emplace_back( Retired{ view->mode, view->noise, {}, view->texture } );
	::retired.back().shared.swap( view->shared );
	*view = View{};
	::unusedViews.emplace_back( id );
}
// the sky box (a cube) the deferred pass reads where nothing was drawn
void ext::vulkan::setSky( limen::renderer::ViewId id, limen::renderer::TextureId sky ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	view->sky = sky;
}
bool ext::vulkan::setPost( limen::renderer::ViewId id, const limen::stl::string& pass, bool enabled, const limen::renderer::PostParams& values ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return false;
	const auto* post = view->mode->post( pass );
	if ( !post || !post->usable ) return false;
	for ( const auto& [ key, value ] : values ) view->mode->postSet( pass, key, value );
	view->mode->postEnable( pass, enabled );
	return true;
}
void ext::vulkan::setScene( limen::renderer::ViewId id, limen::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	if ( view->scene == scene ) return;
	ext::vulkan::states::rebuild = true; // (its passes are bound to that scene's arrays)
	view->scene = scene;
	view->mode->scene = scene;
	if ( view->feed ) return; // (its scene's drawables read the window's view's noise and uniforms)
	// (its drawables read the fog's noise too: water's waves without a normal map; and its uniforms, once it has them: the forward pass's fog)
	ext::vulkan::setSceneNoise( scene, view->noise );
	if ( view->shared.buffer ) ext::vulkan::setSceneSettings( scene, view->shared );
	ext::vulkan::rebindDrawables( scene );
}
void ext::vulkan::setGI( limen::renderer::ViewId id, const limen::renderer::ViewGI& gi ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) view->gi = gi;
}
void ext::vulkan::setPortals( limen::renderer::ViewId id, const limen::renderer::ViewPortals& portals ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) {
		view->portals = portals; view->portals.count = std::min( portals.count, limen::renderer::ViewPortals::MAX ); view->portals.ghosts = std::min( portals.ghosts, limen::renderer::ViewPortals::GHOSTS );
		// last frame's projection * view, clipped as the eyes' projections are (setCamera): its rows are the projection's
		for ( uint32_t i = 0; i < view->portals.count; ++i ) view->portals.views[i].previous = ext::vulkan::clipped( view->portals.views[i].previous );
	}
}
bool ext::vulkan::viewImageCounts( limen::renderer::ViewId id, uint32_t& flat, uint32_t& cube ) {
	limen::renderer::SceneId scene = 0;
	{
		std::lock_guard<std::mutex> lock( ::viewsMutex );
		auto* view = ::viewOf( id );
		if ( !view ) return false;
		scene = view->scene;
	}
	static thread_local limen::stl::vector<limen::renderer::TextureId> flatIds, cubeIds;
	int32_t sky = -1;
	if ( !ext::vulkan::sceneImages( scene, flatIds, cubeIds, sky ) ) return false;
	flat = flatIds.size(); cube = cubeIds.size();
	return true;
}
void ext::vulkan::setScale( limen::renderer::ViewId id, float scale ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) view->mode->scale = ::scaled( scale );
}
void ext::vulkan::setSettings( limen::renderer::ViewId id, const limen::renderer::ViewSettings& settings ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) {
		view->settings = settings;
		const bool rebuild = view->rt.settings.rebuild || settings.rt.rebuild; // (once: until its acceleration structure is rebuilt)
		view->rt.settings = settings.rt;
		view->rt.settings.rebuild = rebuild;
	}
}
// once a frame, after its settings: what the view's passes read is written then
void ext::vulkan::setCamera( limen::renderer::ViewId id, const limen::renderer::Camera& camera ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	if ( !view->feed && !limen::matrix::equals( camera.eyes[0].view, view->camera.eyes[0].view, 0.0001f ) ) ext::vulkan::states::frameAccumulateReset = true; // (the frames accumulated start again when the view moved)
	view->camera = camera;
	for ( auto& eye : view->camera.eyes ) eye.projection = ext::vulkan::clipped( eye.projection );
	::bind( *view );
}
// after the engine's tick sent the frame's objects: a view's TLAS holds where they are drawn (built in the scene's tick, a crate that moves is drawn in one place and its shadows are of the frame before's)
void ext::vulkan::tickRayTracing() {
	if ( !ext::vulkan::tracing() ) return; // (the shading's rays, or a bake's)
	LIMEN_PROFILE_ZONE("raytrace tick");
	static thread_local limen::stl::vector<pod::Instance> instances;
	static thread_local limen::stl::vector<pod::Matrix4f> models;
	static thread_local limen::stl::vector<int32_t> notOpaque;
	static thread_local limen::stl::vector<ext::vulkan::Graphic*> drawn, graphics;
	static thread_local limen::stl::vector<ext::vulkan::AccelerationStructure> blases;
	const auto differs = []( const auto& a, const auto& b ) { return a.size() != b.size() || ( !a.empty() && std::memcmp( (const void*) a.data(), (const void*) b.data(), a.size() * sizeof( a[0] ) ) != 0 ); };
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	for ( auto& view : ::views ) {
		if ( !view.mode || !view.scene || view.feed ) continue;
		auto& rt = view.rt;
		// what its scene's arrays hold, when they were sent since (the objects are, each tick one moves: what they hold is what tells)
		if ( ext::vulkan::sceneTraced( view.scene, rt.version, instances, models, notOpaque ) ) {
			rt.dirty = rt.dirty || differs( instances, rt.instances ) || differs( models, rt.models ) || differs( notOpaque, rt.notOpaque );
			std::swap( instances, rt.instances ); std::swap( models, rt.models ); std::swap( notOpaque, rt.notOpaque );
		}
		if ( rt.instances.empty() || rt.models.empty() ) continue;

		// BLASes are built with the drawables, skinned ones refit by the frame; this tells which are in the scene
		drawn.clear(); graphics.clear(); blases.clear();
		ext::vulkan::drawableGraphics( drawn, true, view.scene );
		for ( auto* graphic : drawn ) {
			if ( graphic->accelerationStructures.bottoms.empty() ) continue;
			graphics.emplace_back( graphic );
			for ( auto& as : graphic->accelerationStructures.bottoms ) blases.emplace_back( as );
		}
		if ( graphics.empty() ) continue;

		if ( rt.settings.rebuild ) {
			rt.dirty = true;
			rt.settings.rebuild = false;
		}
		if ( rt.built && !rt.dirty && !differs( graphics, rt.graphics ) && !differs( blases, rt.blases ) ) continue;
		view.mode->getBlitter().updateTopAccelerationStructure( graphics, rt.instances, rt.models, rt.notOpaque );
		rt.built = true;
		rt.dirty = false;
		rt.graphics = graphics;
		rt.blases = blases;
		++rt.epoch;
		// (the frames accumulated start again)
		if ( view.settings.frame != 0xFFFFFFFFu ) view.frameBase = view.settings.frame + 1;
		ext::vulkan::states::frameAccumulateReset = true;
	}
}
// the given back ones a tick on; at the end, every one
void ext::vulkan::tickViews( bool all ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		ext::vulkan::removeRenderMode( r.mode, true );
		r.noise.destroy( !all );
		r.shared.destroy( !all );
		if ( r.texture ) ext::vulkan::destroyTexture( r.texture );
		r = ::retired.back(); ::retired.pop_back();
	}
	ext::vulkan::tickShadows( all );
	if ( all ) ext::vulkan::tickDrawables( true ); // (each tick's is before the backend's tick records: the table's tick)
	ext::vulkan::tickScenes( all );
	if ( !all ) return;
	for ( auto& view : ::views ) if ( view.mode ) { ext::vulkan::removeRenderMode( view.mode, true ); view.noise.destroy( false ); view.shared.destroy( false ); if ( view.texture ) ext::vulkan::destroyTexture( view.texture ); view = View{}; }
	::views.resize( 1 ); ::unusedViews.clear();
}
#endif
