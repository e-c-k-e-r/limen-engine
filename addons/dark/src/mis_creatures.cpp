#if LIMEN_USE_LGS
#include "mis_internal.h"

namespace impl {
	// the game rotates by the conjugate of w, x, y, z with y and z swapped, a reflection that undoes it: x, z, y, w
	// zero quaternions are identity: 4407 of 1.05 million; non-unit ones, 282, are normalized
	pod::Vector4f convertRotation( float w, float x, float y, float z ) {
		const float length2 = w * w + x * x + y * y + z * z;
		if ( !( length2 > 1.0e-12f ) ) return { 0.0f, 0.0f, 0.0f, 1.0f };
		const float s = 1.0f / std::sqrt( length2 );
		return { x * s, z * s, y * s, w * s };
	}

	// database actor for a creature type, wrench and avatar are the player's limbs
	int32_t actorOfCreature( int32_t type ) {
		static const int32_t actors[] = { 0, 1, 1, 0, 2, 3, 4, 0, 4, 0 };
		return 0 <= type && type < 10 ? actors[type] : 0;
	}

	// a mission's saved creatures: the CRET_SYSTEM chunk, version 10, as creature.cpp:1643 cCreature::Write writes it
	// a count of motion names, then for each creature its object, kind and skeleton structure
	void parseCreatures( impl::DarkContext& ctx, const impl::DarkDBInvItem& item ) {
		limen::stl::reader reader( ctx.buffer, item.start(), item.len() );
		const uint8_t* data = ctx.buffer.data() + item.start();
		const size_t size = item.len();
		if ( size < 12 ) return;
		auto i32 = [&]( size_t at ) { int32_t v = 0; if ( at + 4 <= size ) memcpy( &v, data + at, 4 ); return v; };
		const int32_t swizzles = i32( 4 );
		if ( swizzles < 0 || swizzles > 100000 ) return;
		size_t at = 8 + 20 * (size_t) swizzles;
		const int32_t count = i32( at ); at += 4;
		for ( int32_t i = 0; i < count && i < 100000; ++i ) {
			if ( at + 16 > size ) break;
			const int32_t object = i32( at ), type = i32( at + 4 ), torsos = i32( at + 8 ), limbs = i32( at + 12 );
			if ( torsos < 0 || torsos > 16 || limbs < 0 || limbs > 32 ) break;
			at += 16 + 268 * (size_t) torsos + 302 * (size_t) limbs + 4 + 52 + 12 + 44;
			if ( at + 4 > size ) break;
			const int32_t bytes = i32( at ); at += 4;
			if ( bytes < 0 || at + (size_t) bytes > size ) break;
			if ( bytes >= 40 ) {
				const int32_t joints = i32( at + 36 );
				if ( 0 < joints && joints <= 255 && 36 + 4 + (size_t) joints + 16 * ( (size_t) joints + 1 ) + 12 == (size_t) bytes ) {
					auto& creature = ctx.creatures[object];
					creature.type = type;
					creature.rotations.resize( joints );
					for ( int32_t j = 0; j < joints; ++j ) {
						float q[4]; memcpy( q, data + at + 40 + joints + 16 * (size_t) j, 16 );
						creature.rotations[j] = impl::convertRotation( q[0], q[1], q[2], q[3] );
					}
				}
			}
			at += (size_t) bytes;
		}
	}

	namespace {
		struct MotionFiles { limen::stl::vector<uint8_t> info, data; int32_t frames = 0, components = 0, entries = 0, rate = 30, flags = 0; };
		bool openMotion( const limen::stl::string& motion, MotionFiles& files ) {
			limen::stl::string name = motion.substr( 0, strnlen( motion.c_str(), motion.size() ) );
			std::transform( name.begin(), name.end(), name.begin(), ::tolower );
			if ( !limen::io::exists( "MOT://" + name + ".mi" ) || !limen::io::readAsBuffer( files.info, "MOT://" + name + ".mi" ) ) return false;
			if ( !limen::io::exists( "MOT://" + name + "_.mc" ) || !limen::io::readAsBuffer( files.data, "MOT://" + name + "_.mc" ) ) return false;
			if ( files.info.size() < 112 || files.data.size() < 4 ) return false;
			float frames;
			memcpy( &frames, &files.info[8], 4 ); memcpy( &files.rate, &files.info[12], 4 ); memcpy( &files.components, &files.info[96], 4 ); memcpy( &files.flags, &files.info[104], 4 ); memcpy( &files.entries, &files.data[0], 4 );
			files.frames = (int32_t) ( frames + 0.5f );
			return files.frames >= 1 && files.components >= 0 && files.entries >= 0 && files.info.size() >= 112 + (size_t) files.components * 12 && files.data.size() >= 4 + (size_t) files.entries * 4;
		}
		// the components of a kind (0 rotations, 1 translations: mp's CM_ROT, CM_TRANS): the joint and the offset of its frames in the file
		template<typename F> void eachComponent( const MotionFiles& files, int32_t of, F&& use ) {
			for ( int32_t c = 0; c < files.components; ++c ) {
				int32_t kind, joint; uint32_t entry;
				memcpy( &kind, &files.info[112 + c * 12], 4 ); memcpy( &joint, &files.info[116 + c * 12], 4 ); memcpy( &entry, &files.info[120 + c * 12], 4 );
				if ( kind != of || (int32_t) entry >= files.entries ) continue;
				uint32_t offset; memcpy( &offset, &files.data[4 + entry * 4], 4 );
				use( joint, (size_t) offset );
			}
		}
	}

	bool readPose( const limen::stl::string& motion, float fraction, limen::stl::unordered_map<int32_t, pod::Vector4f>& rotations ) {
		MotionFiles files;
		if ( !impl::openMotion( motion, files ) ) return false;
		// the frame the game shows: the nearest one
		const int32_t frame = std::clamp( (int32_t) std::floor( fraction * ( files.frames - 1 ) + 0.5f ), 0, files.frames - 1 );
		impl::eachComponent( files, 0, [&]( int32_t joint, size_t offset ) {
			const size_t at = offset + (size_t) frame * 16;
			if ( at + 16 > files.data.size() ) return;
			float q[4]; memcpy( q, &files.data[at], 16 );
			rotations[joint] = impl::convertRotation( q[0], q[1], q[2], q[3] );
		});
		return !rotations.empty();
	}

	bool readClip( const limen::stl::string& motion, MotionClip& clip ) {
		MotionFiles files;
		if ( !impl::openMotion( motion, files ) ) return false;
		clip.frames = files.frames;
		clip.fps = files.rate > 0 ? (float) files.rate : 30.0f;
		impl::eachComponent( files, 0, [&]( int32_t joint, size_t offset ) {
			if ( offset + (size_t) files.frames * 16 > files.data.size() ) return;
			auto& track = clip.rotations.emplace_back();
			track.first = joint;
			track.second.reserve( files.frames );
			for ( int32_t f = 0; f < files.frames; ++f ) {
				float q[4]; memcpy( q, &files.data[offset + (size_t) f * 16], 16 );
				track.second.emplace_back( impl::convertRotation( q[0], q[1], q[2], q[3] ) );
			}
		});
		impl::eachComponent( files, 1, [&]( int32_t joint, size_t offset ) {
			if ( clip.root >= 0 || offset + (size_t) files.frames * 12 > files.data.size() ) return;
			clip.root = joint;
			clip.translation.resize( files.frames );
			for ( int32_t f = 0; f < files.frames; ++f ) memcpy( &clip.translation[f], &files.data[offset + (size_t) f * 12], 12 );
		});
		// its flags after its components (mps_motion: num_flags at 104, then each a frame and its flags)
		for ( int32_t i = 0; i < files.flags; ++i ) {
			const size_t at = 112 + (size_t) files.components * 12 + (size_t) i * 8;
			if ( at + 8 > files.info.size() ) break;
			int32_t frame; uint32_t set;
			memcpy( &frame, &files.info[at], 4 ); memcpy( &set, &files.info[at + 4], 4 );
			clip.flags.emplace_back( frame, set );
		}
		return clip.frames > 1 && !clip.rotations.empty();
	}

	// a node per joint under the game's parent joint, posed as given
	// in the model's nodes but not under its root, so none is an entity
	void buildCreature( limen::graph::ImportContext& import, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const limen::stl::unordered_map<int32_t, pod::Vector4f>& pose, const limen::stl::string& prefix ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& model = limen::graph::ownModel( import );
		const size_t count = skeleton.ids.size();
		const int32_t first = (int32_t) model.nodes.size();
		const limen::stl::string creature = prefix.empty() ? limen::graph::nameOf( import, nodeID ) : prefix;
		model.nodes.resize( first + count );

		const limen::stl::string key = model.key.empty() ? model.key : model.key + ":";
		auto& name = model.skins.emplace_back( FMT_FORMAT( "{}dark:creature:{}", key, nodeID ) );
		auto& skin = resources.skins[name];
		skin.name = creature;
		skin.joints.resize( count );
		skin.inverseBindMatrices.resize( count );
		skin.posed = true;

		for ( size_t k = 0; k < count; ++k ) {
			const int32_t index = first + (int32_t) k;
			const int32_t parent = skeleton.parents[k];
			model.nodes[index].parent = parent >= 0 ? first + parent : nodeID;
			auto& builder = limen::graph::builderOf( import, index );
			builder.name( k < skeleton.names.size() ? FMT_FORMAT( "{}_{}", creature, skeleton.names[k] ) : FMT_FORMAT( "{}_joint{}", creature, skeleton.ids[k] ) );
			builder.position( impl::convertPos_NewDark( skeleton.positions[k] - ( parent >= 0 ? skeleton.positions[parent] : pod::Vector3f{ 0, 0, 0 } ) ) );
			builder.scale( { 1, 1, 1 } );
			if ( auto it = pose.find( skeleton.ids[k] ); it != pose.end() ) {
				builder.orientation( skeleton.fractions[k] >= 1.0f ? it->second : limen::quaternion::normalize( limen::quaternion::slerp( pod::Vector4f{ 0, 0, 0, 1 }, it->second, skeleton.fractions[k] ) ) );
			}

			pod::Transform<> rest;
			rest.position = impl::convertPos_NewDark( skeleton.positions[k] );
			skin.joints[k] = index;
			skin.inverseBindMatrices[k] = limen::matrix::inverse( limen::transform::model( rest ) );
		}
		model.nodes[nodeID].skin = (int32_t) model.skins.size() - 1;
	}

	// the game puts a creature's spheres on its joints, or a fraction from one to another (creature.cpp GetPhysSubModelPos), and holds them up by its motions;
	// ours stands: a capsule upright from its lowest joint to its highest sphere. Each type's first two spheres (radii in feet), shkcret.cpp's order
	bool creatureBody( int32_t type, const ext::lgs::Skeleton& skeleton, pod::Vector3f& bottom, pod::Vector3f& top, float& radius ) {
		struct Sphere { int32_t from = -1, to = -1; float fraction = 0, radius = 0; };
		static const Sphere spheres[][2] = {
			{ { 8, 8, 0.0f, 1.0f }, { 18, 9, 0.8f, 1.2f } }, // humanoid: the butt, the chest
			{ {}, {} }, // the player's arm
			{ { 18, 8, 1.0f, 1.0f }, { 18, 9, 0.3f, 1.2f } }, // avatar
			{ { 8, 8, 0.0f, 1.5f }, { 18, 9, 0.5f, 1.5f } }, // rumbler
			{ { 8, 8, 0.0f, 1.95f }, { 9, 10, 0.7f, 1.95f } }, // droid
			{ { 0, 0, 0.0f, 4.0f }, {} }, // overlord
			{ { 0, 0, 0.0f, 0.8f }, { 0, 39, 2.0f, 1.0f } }, // arachnid: the base, past the sac
			{ { 8, 8, 0.0f, 0.5f }, { 18, 9, 0.5f, 0.5f } }, // monkey
			{ { 0, 0, 0.0f, 0.4f }, { 0, 39, 2.0f, 0.5f } }, // baby arachnid
			{ { 8, 8, 0.0f, 1.0f }, { 18, 9, 0.8f, 1.2f } }, // shodan
		};
		if ( type < 0 || type >= (int32_t) ( sizeof( spheres ) / sizeof( spheres[0] ) ) || spheres[type][0].from < 0 ) return false;
		auto joint = [&]( int32_t id, pod::Vector3f& at ) {
			for ( size_t k = 0; k < skeleton.ids.size(); ++k ) if ( skeleton.ids[k] == id && skeleton.fractions[k] >= 1.0f ) { at = skeleton.positions[k]; return true; }
			return false;
		};
		float feet = 1.0e9f;
		for ( size_t k = 0; k < skeleton.ids.size(); ++k ) if ( skeleton.fractions[k] >= 1.0f ) feet = std::min( feet, skeleton.positions[k].z );
		bool any = false;
		float highest = -1.0e9f;
		pod::Vector3f base = {};
		radius = 0.0f;
		for ( const auto& sphere : spheres[type] ) {
			pod::Vector3f a, b;
			if ( sphere.from < 0 || !joint( sphere.from, a ) || !joint( sphere.to, b ) ) continue;
			const pod::Vector3f center = a * ( 1.0f - sphere.fraction ) + b * sphere.fraction;
			if ( !any ) base = center;
			highest = std::max( highest, center.z );
			radius = std::max( radius, sphere.radius );
			any = true;
		}
		if ( !any || feet > highest ) return false;
		top = { base.x, base.y, highest };
		bottom = { base.x, base.y, std::min( feet + radius, highest ) };
		return true;
	}

	// a creature's clip of a motion: its joints turned as the motion turns them, and its root moved as the motion moves it from its first frame as
	// `rooted` says (a death's fall in its pose; a cut scene's walk carrying it; an idle's in place: the game moves the creature by it); its name,
	// unkeyed ("" none)
	limen::stl::string clipCreature( limen::graph::ImportContext& import, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const MotionClip& clip, const limen::stl::string& motion, Rooted rooted, const limen::stl::string& named ) {
		auto& resources = limen::graph::ofHolder<limen::graph::Resources>( import );
		auto& model = limen::graph::ownModel( import );
		const int32_t skinIndex = model.nodes[nodeID].skin;
		if ( skinIndex < 0 || skinIndex >= (int32_t) model.skins.size() ) return "";
		auto& skin = resources.skins[model.skins[skinIndex]];
		if ( skin.joints.size() != skeleton.ids.size() ) return "";

		const limen::stl::string unkeyed = named.empty() ? FMT_FORMAT( "dark:creature:{}:{}", nodeID, motion ) : named;
		auto& name = model.animations.emplace_back( model.key.empty() ? unkeyed : model.key + ":" + unkeyed );
		auto& animation = resources.animations[name];
		animation.name = motion;
		animation.start = 0.0f;
		animation.end = (float) ( clip.frames - 1 ) / clip.fps;

		for ( size_t k = 0; k < skeleton.ids.size(); ++k ) {
			const pod::Vector4f identity = { 0, 0, 0, 1 };
			auto track = std::find_if( clip.rotations.begin(), clip.rotations.end(), [&]( const auto& t ) { return t.first == skeleton.ids[k]; } );
			if ( track == clip.rotations.end() ) continue;
			auto& sampler = animation.samplers.emplace_back();
			sampler.interpolator = "LINEAR";
			sampler.inputs.reserve( clip.frames ); sampler.outputs.reserve( clip.frames );
			for ( int32_t f = 0; f < clip.frames; ++f ) {
				sampler.inputs.emplace_back( (float) f / clip.fps );
				const auto& q = track->second[f];
				sampler.outputs.emplace_back( skeleton.fractions[k] >= 1.0f ? q : limen::quaternion::normalize( limen::quaternion::slerp( identity, q, skeleton.fractions[k] ) ) );
			}
			auto& channel = animation.channels.emplace_back();
			channel.path = "rotation";
			channel.node = skin.joints[k];
			channel.sampler = (uint32_t) animation.samplers.size() - 1;
		}
		// the root's translation: where it rests, moved as the motion moves it (carried: its move over the floor the clip's motion, its rise and fall
		// its own)
		for ( size_t k = 0; rooted != Rooted::IN_PLACE && clip.root >= 0 && (int32_t) clip.translation.size() == clip.frames && k < skeleton.ids.size(); ++k ) {
			if ( skeleton.ids[k] != clip.root || skeleton.fractions[k] < 1.0f ) continue;
			const int32_t parent = skeleton.parents[k];
			const pod::Vector3f rest = impl::convertPos_NewDark( skeleton.positions[k] - ( parent >= 0 ? skeleton.positions[parent] : pod::Vector3f{ 0, 0, 0 } ) );
			auto& sampler = animation.samplers.emplace_back();
			sampler.interpolator = "LINEAR";
			for ( int32_t f = 0; f < clip.frames; ++f ) {
				sampler.inputs.emplace_back( (float) f / clip.fps );
				const pod::Vector3f moved = impl::convertPos_NewDark( clip.translation[f] - clip.translation[0] );
				const pod::Vector3f at = rest + ( rooted == Rooted::CARRIED ? pod::Vector3f{ 0, moved.y, 0 } : moved );
				sampler.outputs.emplace_back( pod::Vector4f{ at.x, at.y, at.z, 0.0f } );
				if ( rooted == Rooted::CARRIED ) animation.motion.emplace_back( pod::Vector4f{ moved.x, 0.0f, moved.z, 0.0f } );
			}
			auto& channel = animation.channels.emplace_back();
			channel.path = "translation";
			channel.node = skin.joints[k];
			channel.sampler = (uint32_t) animation.samplers.size() - 1;
			break;
		}
		return unkeyed;
	}

	// plays a creature's idle over and over, offset by `phase` so a room is not in step; root translation is left out
	void playCreature( limen::graph::ImportContext& import, int32_t nodeID, const ext::lgs::Skeleton& skeleton, const MotionClip& clip, const limen::stl::string& motion, float phase ) {
		const auto unkeyed = impl::clipCreature( import, nodeID, skeleton, clip, motion, Rooted::IN_PLACE );
		if ( unkeyed.empty() ) return;
		auto& model = limen::graph::ownModel( import );
		const auto& animation = limen::graph::ofHolder<limen::graph::Resources>( import ).animations[model.animations.back()];
		auto& player = model.players.emplace_back();
		player.name = model.animations.back();
		player.skin = model.nodes[nodeID].skin;
		player.time = animation.end > 0.0f ? std::fmod( phase, animation.end ) : 0.0f;
		player.loop = true;
	}
}

#endif
