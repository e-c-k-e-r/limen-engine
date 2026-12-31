#if LIMEN_USE_LGS
#include "mis_internal.h"
#include <cstring>
#include <limen/ext/lgs/import.h>
#include <limen/engine/graph/importer.h>
#include <limen/engine/light/behavior.h>
#include <limen/engine/object/behavior.h>
#include <limen/utils/string/ext.h>

namespace impl {
	// do not load these
	limen::stl::unordered_set<limen::stl::string> modelBlacklist = {
		"playbox.bin",
		"fx_particle.bin",
		"spark_.bin"
	};
	void loadObjects( limen::graph::ImportContext& import, impl::DarkContext& ctx ) {
		auto& mission = limen::graph::ownModel( import );
		limen::stl::unordered_map<limen::stl::string, pod::Vector3f> facings; // each mesh read's faces' way (loadBin's), by its key
		for ( auto objectID = 0; objectID < ctx.objects.size(); ++objectID ) {
			if ( !ctx.objects[objectID] ) continue; // inactive object
			if ( ctx.properties.position.count(objectID) == 0 ) continue; // no position bound

			auto nodeID = mission.nodes.size();
			auto& node = mission.nodes.emplace_back();
			auto& builder = limen::graph::builderOf( import, node );
			auto& object = ctx.nodeObjects[nodeID];

			// bind name: own, else the archetype's
			const limen::stl::string archetype = ctx.archetypeName( objectID );
			const auto own = ctx.archetypes.find( objectID );
			if ( ctx.customNames.count(objectID) ) {
				builder.name( limen::stl::string(ctx.customNames.at(objectID).c_str()) );
			} else if ( own != ctx.archetypes.end() && !own->second.empty() ) {
				builder.name( own->second );
				object.name = own->second;
			} else {
				builder.name( !archetype.empty() ? archetype : FMT_FORMAT("object #{}", objectID) );
			}
			
			PropertyCretPose cretPose = {};
			const bool hasCretPose = ctx.findInheritedProperty( objectID, ctx.properties.cretPose, cretPose ) && ( cretPose.type == 0 || cretPose.type == 1 ) && cretPose.motion[0] != 0;
			const bool hasSaved = ctx.creatures.count( objectID ) > 0;
			const bool hasPose = hasCretPose || hasSaved;
			const float physicalScale = hasCretPose && cretPose.scale > 0.0f ? cretPose.scale : 1.0f;

			// bind position
			PropertyPosition position = ctx.properties.position.at(objectID); {
				// intentionally out of order so the struct can stay in the same order
				// auto facing = pod::Vector3f{ position.heading, position.bank, position.pitch } * -M_PI / 32768.0f;
				auto facing = pod::Vector3f{ position.facing[0], position.facing[2], position.facing[1] } * -M_PI / 32768.0f;
				if ( hasPose ) facing.x = facing.z = 0.0f;

				auto qPitch   = limen::quaternion::axisAngle(pod::Vector3f{1.0f, 0.0f, 0.0f}, facing.x);
				auto qHeading = limen::quaternion::axisAngle(pod::Vector3f{0.0f, 1.0f, 0.0f}, facing.y);
				auto qBank	  = limen::quaternion::axisAngle(pod::Vector3f{0.0f, 0.0f, 1.0f}, facing.z);

				builder.position( impl::convertPos_NewDark( position.position ) ).orientation( limen::quaternion::multiply(qHeading, limen::quaternion::multiply(qBank, qPitch)) );
			}

			// bind the model's scale along the object's x, y, z; ours are x, z, y
			pod::Vector3f modelScale;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.scale, modelScale ) && modelScale.x != 0.0f && modelScale.y != 0.0f && modelScale.z != 0.0f ) {
				builder.scale( { modelScale.x, modelScale.z, modelScale.y } );
			}

			// bind parent
			size_t parentNodeID = -1;
			for ( const auto& room : ctx.rooms ) {
				if ( room.contains( position.position ) ) {
					if ( ctx.roomNodes.count(room.roomId)) {
						parentNodeID = ctx.roomNodes.at(room.roomId);
						break;
					}
				}
			}

			if ( parentNodeID != -1 ) {
				import.absolute.insert( (int32_t) nodeID ); // its position is in world space, not its room's
				mission.nodes[parentNodeID].children.emplace_back(nodeID);
			} else {
				mission.root.children.emplace_back(nodeID);
			}

			// its look: unlit, see-through, self-lit, which its model's mesh and materials are made for; one not rendered (or the editor's alone) has none
			// (an apparition, allobjs.osm's Apparition, is in no place the game draws until it appears, then as see-through as 0.85 at the most)
			ext::lgs::Look look;
			int32_t renderType = impl::PropertyRenderTypeEnum::RENDER_NORMALLY;
			bool apparition = false;
			for ( const auto& script : ctx.scriptsOf( objectID ) ) apparition = apparition || limen::string::lowercase( script ) == "apparition";
			{
				ctx.findInheritedProperty( objectID, ctx.properties.renderType, renderType );
				look.unlit = renderType == impl::PropertyRenderTypeEnum::RENDER_UNLIT;
				ctx.findInheritedProperty( objectID, ctx.properties.renderAlpha, look.alpha );
				if ( apparition ) look.alpha = 0.85f;
				float illumination = 0.0f;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.selfIllum, illumination ) ) look.illumination = illumination;
			}

			// a guard (a camera, a turret): its model's sub-objects that turn and slide are joints
			limen::stl::string aiSet;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.ai, aiSet ) ) {
				const auto set = limen::string::lowercase( aiSet );
				look.jointed = set == "camera" || set == "turret";
			}

			// bind model: a model's mesh as this object looks, read once; its key, -1 if none
			const auto meshOf = [&]( const limen::stl::string& name, limen::stl::string& key ) -> int32_t {
				limen::stl::string model = limen::string::lowercase( name );
				if ( !model.ends_with(".bin") ) model += ".bin";
				const limen::stl::string path = "OBJ://" + model;
				key = path + look.suffix();
				auto it = std::find( mission.meshes.begin(), mission.meshes.end(), key );
				if ( it != mission.meshes.end() ) return (int32_t) std::distance( mission.meshes.begin(), it );
				if ( impl::modelBlacklist.count( model ) ) return -1;
				const int32_t meshID = (int32_t) mission.meshes.size();
				ext::lgs::Skeleton skeleton;
				if ( !ext::lgs::loadBin( import, path, &skeleton, look, &facings[key] ) ) return -1;
				if ( !skeleton.empty() ) ctx.skeletons[key] = std::move( skeleton );
				return meshID;
			};
			limen::stl::string modelName, meshPath;
			int32_t refs = 1;
			const bool rendered = renderType != impl::PropertyRenderTypeEnum::RENDER_NOT_AT_ALL && renderType != impl::PropertyRenderTypeEnum::RENDER_EDITOR_ONLY
				&& ( apparition || !( ctx.findInheritedProperty( objectID, ctx.properties.hasRefs, refs ) && refs == 0 ) ); // (no refs: the game draws it nowhere)
			if ( rendered && ctx.findInheritedProperty( objectID, ctx.modelNames, modelName ) && !modelName.empty() ) node.mesh = meshOf( modelName, meshPath );
			// an animated light: its lightmap layer as the world's cells name it, and whether it is lit
			if ( PropertyAnimLight anim{}; ctx.findInheritedProperty( objectID, ctx.properties.animLight, anim ) && anim.lightDataIndex >= 0 ) {
				object.lightLayer = anim.lightDataIndex;
				object.lightOn = anim.mode != 3 && anim.mode != 5 && !( anim.inactive && anim.current <= 0.0f ); // (not at its minimum, out, nor held dark)
			}
			// what the game draws as particles (its model fx_particle, no file): its ParticleGroup and PGLaunchInfo as the engine's emitter
			if ( rendered && limen::string::lowercase( modelName ) == "fx_particle" ) impl::bindParticles( ctx, objectID, builder );
			// one drawn nearer than it is (Z-Bias: a sign, a decal on a wall, made flat on it): lifted off it along the way its faces look, half a
			// centimetre a step (the game's depth bias, rendobj.cpp's lgd3d_push_zbias_i, as a decal's lift: Source's overlays are laid off their faces)
			if ( int32_t bias = 0; node.mesh >= 0 && ctx.findInheritedProperty( objectID, ctx.properties.zBias, bias ) && bias > 0 ) {
				const auto found = facings.find( meshPath );
				if ( found != facings.end() && limen::vector::norm( found->second ) > 1.0e-3f ) {
					auto& transform = builder.draft().transform;
					const auto way = limen::quaternion::rotate( transform.orientation, limen::vector::normalize( found->second ) );
					builder.position( transform.position + way * ( 0.005f * (float) std::min( bias, 16 ) ) );
				}
			}

			// a camera's looks by how alert it is: its CameraAlert script sets its ModelName camgrn at 0 and 1, camyel at 2, camred at 3 (allobjs.osm);
			// and broken, its Camera Corpse's camdam
			bool alerts = false;
			for ( const auto& script : ctx.scriptsOf( objectID ) ) alerts = alerts || limen::string::lowercase( script ) == "cameraalert";
			if ( alerts && node.mesh >= 0 ) {
				for ( const char* name : { "camgrn", "camyel", "camred", "camdam" } ) {
					limen::stl::string key;
					if ( meshOf( name, key ) < 0 ) { object.alertModels.clear(); break; }
					object.alertModels.emplace_back( key );
				}
			}

			// bind TweqModels: its models' meshes, read as its own is (one the game lacks: none, drawn as nothing), its rate and flags, and its state
			PropertyTweqModels tweq;
			if ( node.mesh >= 0 && ctx.findInheritedProperty( objectID, ctx.properties.tweqModels, tweq ) ) {
				auto& models = object.models.emplace();
				bool any = false;
				for ( const auto& name : tweq.names ) {
					const limen::stl::string model( name, strnlen( name, sizeof( name ) ) );
					if ( model.empty() ) break;
					limen::stl::string key;
					const bool read = meshOf( model, key ) >= 0;
					models.meshes.emplace_back( read ? key : "" );
					any = any || read;
				}
				models.rate = ( tweq.rate + 1 ) / 1000.0f;
				models.animation = tweq.animation; models.halt = tweq.halt; models.misc = tweq.misc;
				PropertyTweqState state;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.tweqModelsState, state ) ) {
					models.on = state.animation & 1;
					models.reverse = state.animation & 2;
					models.frame = state.frame;
				}
				if ( !any ) object.models.reset();
			}

			// bind door: degrees when rotating, else metres
			PropertyDoor doorProp;
			bool isDoor = false, isRotating = false;
			if ( ( isDoor = ctx.findInheritedProperty( objectID, ctx.properties.rotDoor, doorProp ) ) ) isRotating = true;
			else isDoor = ctx.findInheritedProperty( objectID, ctx.properties.transDoor, doorProp );

			if ( isDoor ) {
				auto& door = object.door.emplace();
				door.rotating = isRotating;
				if ( isRotating ) {
					// speed in radians a second, unscaled; angles are absolute, the door turns in its `clockwise` direction until open
					// dark is right handed and ours isn't, so a turn one way there is the other here
					float sweep = std::fmod( doorProp.open - doorProp.closed, 360.0f );
					if ( sweep < 0.0f ) sweep += 360.0f;
					if ( doorProp.clockwise && sweep > 0.0f ) sweep -= 360.0f;
					door.closed = 0.0f;
					door.open = -sweep;
					door.speed = doorProp.base_speed;
				} else {
					door.closed = doorProp.closed * impl::darkToMeters;
					door.open = doorProp.open * impl::darkToMeters;
					door.speed = doorProp.base_speed * impl::darkToMeters;
				}
				door.axis = doorProp.axis;
				door.status = doorProp.status;
			}

			// bind class tags, object sound name
			ctx.findInheritedProperty( objectID, ctx.properties.classTag, object.tags );
			ctx.findInheritedProperty( objectID, ctx.properties.objSoundName, object.sound );

			// bind ambient sound (AmbientHacked)
			PropertyAmbient ambient;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.ambient, ambient ) ) {
				auto& sound = object.ambient.emplace();
				sound.schema = limen::stl::string( ambient.schemaName, strnlen( ambient.schemaName, 16 ) );
				sound.volume = ambient.override_volume;
				sound.radius = ambient.radius * impl::darkToMeters;
				sound.flags = ambient.flags;
			}

			// bind scripts: own, then the donors'
			object.scripts = ctx.scriptsOf( objectID );
			impl::bindLog( ctx, objectID, object );

			// bind UseMsg: the game's string for its name, else its inline text
			limen::stl::string useMsg;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.useMsg, useMsg ) ) object.message = impl::useMessage( ctx.useMessages, useMsg );

			// bind lock
			int32_t locked = 0;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.locked, locked ) ) object.locked = locked != 0;

			// bind a trap's delay, a quest bit's name and value
			ctx.findInheritedProperty( objectID, ctx.properties.delayTime, object.delay );
			ctx.findInheritedProperty( objectID, ctx.properties.qbName, object.questName );
			ctx.findInheritedProperty( objectID, ctx.properties.qbVal, object.questValue );

			// bind trip flags
			ctx.findInheritedProperty( objectID, ctx.properties.tripFlags, object.tripFlags );
			// bind a gravity room's gravity, hundredths
			int32_t roomGrav = 0;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.roomGrav, roomGrav ) ) object.roomGrav = roomGrav;
			// bind moving terrain, an elevator, and whether it starts moving
			PropertyMovingTerrain movingTerrain{};
			if ( ctx.findInheritedProperty( objectID, ctx.properties.movingTerrain, movingTerrain ) ) object.movingTerrain = movingTerrain.active != 0;

			// bind the ai behaviour set: creatures, cameras, turrets
			ctx.findInheritedProperty( objectID, ctx.properties.ai, object.ai );

			// bind frobbage
			PropertyFrobInfo frob;
			bool isFrobbable = false;
			if ( ctx.findInheritedProperty(objectID, ctx.properties.frobInfo, frob) ) {
				isFrobbable = frob.world_action != 0;
				object.frob = frob.world_action;
			}
			// bind a weapon's or ammo's (System Shock 2's)
			impl::bindWeapon( ctx, objectID, object );
			// a grub or a swarm (an AI with no creature: a model or particles that crawl or fly at what they hunt) as a walker
			if ( const auto set = limen::string::lowercase( object.ai ); ( set == "grub" || set == "swarmer" ) && object.vitals ) impl::bindWalker( ctx, objectID, object );
			// what an AI performs (its watches, its signal responses)
			if ( const auto set = limen::string::lowercase( object.ai ); !set.empty() && set != "null" ) impl::bindScenes( ctx, objectID, object );
			// an AI signal trap's signal (TrapSignal: what it tells the AIs it is linked to as it is turned on)
			for ( const auto& script : object.scripts ) if ( limen::string::lowercase( script ) == "trapsignal" ) ctx.findInheritedProperty( objectID, ctx.properties.signalType, object.signal );
			// an egg lets out its grub or swarm as it is turned on (its script's, SwarmerEgg, GrubEgg: the archetype it makes, by name); a goo egg the
			// goo it spits (GooEgg's Egg Goo Emitter) and its cloud of venom (EggGooCloud)
			const auto archetypeNamed = [&]( const char* name ) { for ( const auto& [ id, named ] : ctx.archetypes ) if ( id < 0 && named == name ) return id; return 0; };
			for ( const auto& script : object.scripts ) {
				const auto lower = limen::string::lowercase( script );
				if ( lower == "gooegg" ) {
					if ( const int32_t spits = archetypeNamed( "Egg Goo Emitter" ) ) object.hatches = FMT_FORMAT( "dark-object://corpse/{}.json", spits );
					if ( const int32_t cloud = archetypeNamed( "EggGooCloud" ) ) object.hatchesToo.emplace_back( FMT_FORMAT( "dark-object://corpse/{}.json", cloud ) );
					continue;
				}
				const char* made = lower == "swarmeregg" ? "Swarm" : lower == "grubegg" ? "Grub" : nullptr;
				if ( const int32_t id = made ? archetypeNamed( made ) : 0 ) object.hatches = FMT_FORMAT( "dark-object://ai/{}.json", id );
			}

			// bind physics
			PropertyPhysType physType;
			// to-do: optimize this as it incurs ~1.5ms even with everything being marked as static
			if ( ctx.findInheritedProperty( objectID, ctx.properties.physType, physType ) && physType.type != impl::PropertyPhysType::NONE ) {
				auto& physics = limen::graph::builderOf( import, node );
				// a placed thing a sphere stands for that settles on a face (its rest axes: Dark's AdjustForRestAxes turns it onto the one nearest the
				// ground as it comes to rest), drawn and not posed nor a creature: its model's box, which comes to rest on a face as it does (a chair
				// that falls lands on its legs, not rolled over on a ball)
				PropertyPhysAttr settling;
				const bool sphere = physType.type == impl::PropertyPhysType::SPHERE || physType.type == impl::PropertyPhysType::SPHERE_HAT;
				// (not an item to take: a small ball as Dark's, its model's box would overlap those it lies among and push them off, a cache on a body)
				const bool boxed = sphere && node.mesh != -1 && !hasPose && object.ai.empty() && !( object.frob & 1 ) && ctx.findInheritedProperty( objectID, ctx.properties.physAttr, settling ) && ( settling.rest_axes & 0x3F ) && !settling.edge_trigger;

				if ( physType.type == impl::PropertyPhysType::OBB || boxed ) {
					physics.set( "physics.type", "obb" );
				} else if ( sphere ) {
					physics.set( "physics.type", "sphere" );
					physics.set( "physics.radius", 0.5f );
				} else {
					physics.set( "physics.type", "mesh" );
				}
				// (seen through by an AI but where it is a door that blocks vision or Blocks AI Vision: Dark's AISightCast meets the world and those)
				int32_t blocks = 0;
				const bool hides = ( isDoor && doorProp.vision_blocking ) || ( ctx.findInheritedProperty( objectID, ctx.properties.blocksVision, blocks ) && blocks );
				if ( !hides ) physics.set( "physics.see through", true );

				PropertyPhysAttr physAttr;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physAttr, physAttr ) ) {
					// an OBB is stationary (phmod.cpp: not moveable), a sphere moves: what it was put on it falls to, as Dark's moving models do (a chair
					// left above the floor), unless its control holds it where it is (kCPT_Location); its rest axes are the faces it settles on (default
					// all six), not a lock
					const bool isStaticOBB = (physType.type == impl::PropertyPhysType::OBB || physAttr.edge_trigger != 0);
					PropertyPhysControl control;
					const bool held = ctx.findInheritedProperty( objectID, ctx.properties.physControl, control ) && ( control.types & 0x0008 );

					// (a body posed where it lies, a corpse, stays: its ball, pushed out of the floor it is laid on, would lift it)
					const bool laid = hasCretPose && object.ai.empty();
					physics.set( "physics.mass", (isStaticOBB || held || laid) ? 0.0f : physAttr.mass );
					physics.set( "physics.friction", physAttr.base_friction );
					physics.set( "physics.restitution", physAttr.elasticity );
					physics.set( "physics.gravity", pod::Vector3f{0.0f, -impl::darkGravity * physAttr.gravity, 0.0f} );

					if ( physAttr.edge_trigger != 0 ) {
						physics.set( "physics.category", "trigger" );
						physics.set( "physics.inertia", false );
						object.trigger = true;
					}

					pod::Vector3f angularFactor = { 1.0f, 1.0f, 1.0f };
					if ( !(physAttr.rot_axes & 0x1) ) angularFactor.x = 0.0f;
					if ( !(physAttr.rot_axes & 0x2) ) angularFactor.y = 0.0f;
					if ( !(physAttr.rot_axes & 0x4) ) angularFactor.z = 0.0f;

					physics.set( "physics.angularFactor", impl::convertPos_NewDark( angularFactor, 1.0f ) );
					// a ball that settles on a face (an item) stops turning as Dark's AdjustForRestAxes turns it onto one, not rolled on across the floor
					if ( sphere && !boxed && !isStaticOBB && !held && ( physAttr.rest_axes & 0x3F ) ) physics.set( "physics.angularDamping", 10.0f );

				}

				PropertyPhysDims physDims;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physDims, physDims ) ) {
					if ( physType.type == impl::PropertyPhysType::OBB ) {
						pod::Vector3f center = impl::convertPos_NewDark( physDims.offset[0] ) * physicalScale;
						pod::Vector3f extent = impl::convertPos_NewDark( limen::vector::abs( physDims.size ) ) * 0.5f * physicalScale;

						// a unit of slack in the world: the player is 1.2 wide; the dims are the model's, its scale scales them
						if ( physAttr.edge_trigger != 0 ) extent += limen::vector::divide( impl::darkToMeters, limen::vector::abs( builder.draft().transform.scale ) );
						if ( extent > 0.f ) physics.set( "physics.extent", extent );
						if ( !(center == 0.f) ) physics.set( "physics.center", center );
						// its climbable sides (a ladder's: phmod's OBB climbable sides, the player climbs it facing one): a climbed volume, its box in the
						// world and the first such side's way out
						if ( physAttr.climbable_sides & 0x3F ) {
							const auto& transform = builder.draft().transform;
							const pod::Vector3f scaled = limen::vector::abs( pod::Vector3f{ extent.x * transform.scale.x, extent.y * transform.scale.y, extent.z * transform.scale.z } );
							const pod::Vector3f middle = transform.position + limen::quaternion::rotate( transform.orientation, pod::Vector3f{ center.x * transform.scale.x, center.y * transform.scale.y, center.z * transform.scale.z } );
							pod::Vector3f lo = middle, hi = middle;
							for ( int corner = 0; corner < 8; ++corner ) {
								const pod::Vector3f at = middle + limen::quaternion::rotate( transform.orientation, pod::Vector3f{ corner & 1 ? scaled.x : -scaled.x, corner & 2 ? scaled.y : -scaled.y, corner & 4 ? scaled.z : -scaled.z } );
								lo = limen::vector::min( lo, at ); hi = limen::vector::max( hi, at );
							}
							// (the climbed face: of its climbable sides, the axis whose faces are broadest, a ladder's front and back not its edges; either
							// side of it, as the climber is)
							const pod::Vector3f dims = limen::vector::abs( physDims.size );
							int axis = -1; float broadest = -1.0f;
							for ( int a = 0; a < 3; ++a ) {
								if ( !( physAttr.climbable_sides & ( ( 1 << a ) | ( 1 << ( a + 3 ) ) ) ) ) continue;
								const float area = dims[( a + 1 ) % 3] * dims[( a + 2 ) % 3];
								if ( a != 2 && area > broadest ) { broadest = area; axis = a; }
							}
							if ( axis < 0 ) axis = 2;
							pod::Vector3f out = {};
							out[axis] = 1.0f;
							limen::ObjectBehavior::Medium medium;
							medium.kind = 2; // (pod::Medium::CLIMB)
							// (half a metre over its top: the game's climber, touching it, goes on up until its feet clear the ledge it leads to)
							medium.min = lo; medium.max = hi + pod::Vector3f{ 0.0f, 0.5f, 0.0f };
							medium.normal = limen::vector::normalize( limen::quaternion::rotate( transform.orientation, impl::convertPos_NewDark( out, 1.0f ) ) );
							builder.set( "medium", limen::stl::vector<limen::ObjectBehavior::Medium>{ medium } );
						}
					} else if ( sphere && !boxed ) {
						pod::Vector3f offset = impl::convertPos_NewDark(physDims.offset[0]) * physicalScale;
						if ( physDims.radius[0] > 0.f ) physics.set( "physics.radius", physDims.radius[0] * impl::darkToMeters * physicalScale );
						if ( !(offset == 0.f) ) physics.set( "physics.offset", offset );
					}
				}

				// what its hits show by its kind (shkcret.h): flesh red, an arachnid's green, a droid's or SHODAN's none
				if ( hasSaved ) {
					static const pod::Vector4f RED = { 0.45f, 0.02f, 0.02f, 1.0f }, GREEN = { 0.35f, 0.45f, 0.05f, 1.0f }, NONE = { 0, 0, 0, 0 };
					static const pod::Vector4f KINDS[] = { RED, NONE, NONE, RED, NONE, RED, GREEN, RED, GREEN, NONE };
					const int32_t kind = ctx.creatures.at( objectID ).type;
					object.blood = 0 <= kind && kind < 10 ? KINDS[kind] : NONE;
				}
				// a living creature stands on its feet where the mission saved it, upright (impl::creatureBody)
				pod::Vector3f bottom, top;
				float radius = 0.0f;
				if ( !object.ai.empty() && hasSaved && ctx.skeletons.count( meshPath ) && impl::creatureBody( ctx.creatures.at( objectID ).type, ctx.skeletons.at( meshPath ), bottom, top, radius ) ) {
					const pod::Vector3f from = impl::convertPos_NewDark( bottom ) * physicalScale, to = impl::convertPos_NewDark( top ) * physicalScale;
					physics.set( "physics.radius", radius * impl::darkToMeters * physicalScale ).set( "physics.offset", ( from + to ) * 0.5f ).set( "physics.angularFactor", pod::Vector3f{ 0, 0, 0 } );
					// its weight as its size's: a man's 80 kg at 1.8 m, as the cube of how tall it stands (the game's are its own physics' units, a creature's
					// none: what a shot's push takes), a monkey's 14 kg, a rumbler's 200
					const float tall = limen::vector::norm( to - from ) + 2.0f * radius * impl::darkToMeters * physicalScale;
					physics.set( "physics.mass", std::clamp( 80.0f * std::pow( tall / 1.8f, 3.0f ), 5.0f, 2000.0f ) );
					if ( from == to ) physics.set( "physics.type", "sphere" );
					else physics.set( "physics.type", "capsule" ).set( "physics.up", ( to - from ) * 0.5f ).set( "physics.height", 0.0f );
				}

				PropertyPhysState physState;
				if ( ctx.findInheritedProperty( objectID, ctx.properties.physState, physState ) ) {
					pod::Vector3f vel = impl::convertPos_NewDark(physState.velocity); // units a second
					pod::Vector3f angVel = -pod::Vector3f{ physState.rot_velocity.x, physState.rot_velocity.z, physState.rot_velocity.y };

					if ( !(vel == 0.f) ) physics.set( "physics.velocity", vel );
					if ( !(angVel == 0.f) ) physics.set( "physics.angularVelocity", angVel );
				}
			} else if ( node.mesh != -1 && (isDoor || isFrobbable) ) {
				auto& physics = limen::graph::builderOf( import, node );
				physics.set( "physics.type", "obb" );
				physics.set( "physics.mass", 0.0f );
			}

			object.id = objectID;
			object.archetype = !archetype.empty() ? archetype : "Unknown";

			// bind light (at the end because we insert a new node)
			// to-do: verify if this doesn't double up on lights
			PropertyLight light;
			if ( ctx.findInheritedProperty( objectID, ctx.properties.light, light ) ) {
				PropertyLightColor lightColor = { 0.0f, 0.0f }; // white when it has none
				ctx.findInheritedProperty( objectID, ctx.properties.lightColor, lightColor );
				const pod::Vector3f hostScale = builder.draft().transform.scale;

				// create new node
				auto lightNodeName = FMT_FORMAT("{}_light", builder.draft().name);
				auto lightNodeID = mission.nodes.size();
				mission.nodes.emplace_back();
				const float found = 0.7f, ratio = impl::darkToMeters / found;
				float radiusFactor = 1.2f * ratio;
				float intensityFactor = 0.05f * ratio * ratio;
				// in the host's space, undoing the host's model scale; a point light as bright as its source, the import scales it
				auto& lit = limen::graph::builderOf( import, (int32_t) lightNodeID ).name( lightNodeName ).position( impl::convertPos_NewDark( light.offset ) / hostScale ).prefab( "/light.json" )
					.set( "light.type", limen::LightBehavior::POINT ).set( "light.color", impl::hsbToRgb( lightColor.hue, lightColor.saturation ) ).set( "light.power", light.brightness * intensityFactor );
				if ( light.radius * radiusFactor > 0.0f ) lit.set( "light.range", light.radius * radiusFactor );
				mission.nodes[nodeID].children.emplace_back(lightNodeID);

				// set emissive factor
			}

			// a creature in a pose: bones and pose on them, after the others since they add nodes and earlier references are bad past here
			// the pose is a motion by name or the database's for some tags, at a frame; none is where the mission saved it
			if ( hasPose && mission.nodes[nodeID].mesh >= 0 && ctx.skeletons.count( meshPath ) ) {
				limen::stl::unordered_map<int32_t, pod::Vector4f> rotations;
				bool posed = false;
				if ( hasCretPose ) {
					limen::stl::string motion = cretPose.type == 1 ? limen::stl::string( cretPose.motion, strnlen( cretPose.motion, 80 ) ) : limen::stl::string();
					if ( cretPose.type == 0 ) ctx.motions.find( hasSaved ? impl::actorOfCreature( ctx.creatures.at( objectID ).type ) : 0, limen::stl::string( cretPose.motion, strnlen( cretPose.motion, 80 ) ), motion );
					posed = !motion.empty() && impl::readPose( motion, cretPose.frac, rotations );
				}
				// no pose and no turned joint means not started, plays its idle unless `dark.creatures.idle` is false
				bool living = false;
				if ( !posed && hasSaved ) {
					float turned = 0.0f;
					for ( const auto& q : ctx.creatures.at( objectID ).rotations ) turned += std::abs( q.x ) + std::abs( q.y ) + std::abs( q.z );
					living = turned < 1.0e-3f;
				}
				limen::stl::string idle;
				impl::MotionClip clip;
				if ( living ) {
					limen::stl::string tags;
					ctx.findInheritedProperty( objectID, ctx.properties.motActorTags, tags );
					tags += tags.empty() ? "stand" : ", stand";
					if ( limen::graph::importerSettings<ext::lgs::Import>( import ).idle && ctx.motions.find( impl::actorOfCreature( ctx.creatures.at( objectID ).type ), tags, idle ) && impl::readClip( idle, clip ) ) {
						for ( const auto& [joint, track] : clip.rotations ) rotations[joint] = track.front();
						posed = true;
					}
				}
				if ( !posed && hasSaved ) {
					const auto& saved = ctx.creatures.at( objectID );
					for ( size_t joint = 0; joint < saved.rotations.size(); ++joint ) rotations[(int32_t) joint] = saved.rotations[joint];
					posed = !rotations.empty();
				}
				if ( posed ) {
					LIMEN_MSG_DEBUG_IN( Asset, "Creature {} ({}): posed from {}, {} rotations, {}", objectID, builder.draft().name, hasCretPose ? "a motion" : "what the mission saved", rotations.size(), meshPath );
					// (a walker's joints named its own: walkers alike are many, its NPC finds its head by name)
					static const char* const WALKERS[] = { "melee", "ranged", "rangedmelee", "rangedexplode", "protocol" };
					const auto set = limen::string::lowercase( object.ai );
					// (an apparition performs its scenes: a walker that does not fight)
					const bool walking = ( living && hasSaved && std::any_of( std::begin( WALKERS ), std::end( WALKERS ), [&]( const char* name ) { return set == name; } ) ) || ( hasSaved && apparition );
					const auto prefix = walking ? FMT_FORMAT( "{}#{}", limen::graph::nameOf( import, (int32_t) nodeID ), objectID ) : limen::stl::string();
					impl::buildCreature( import, (int32_t) nodeID, ctx.skeletons.at( meshPath ), rotations, prefix );
					if ( !idle.empty() && !clip.rotations.empty() ) impl::playCreature( import, (int32_t) nodeID, ctx.skeletons.at( meshPath ), clip, idle, (float) ( objectID % 97 ) * 0.173f );
					// a walker (a creature of a melee or ranged AI set): its AI's settings, its clips by activity from the database (its MotActorTags and
					// each's), as slow as its schema and its TimeWarp play them, in place (its body goes by its NPC's motor), and its walk's and run's speeds,
					// their strides' (a walk is its schema's left and right strides one after the other: GroundLocoPair)
					if ( walking ) {
						impl::bindWalker( ctx, objectID, object );
						auto& walker = *object.walker;
						const auto& skeleton = ctx.skeletons.at( meshPath );
						const int32_t type = ctx.creatures.at( objectID ).type, actor = impl::actorOfCreature( type );
						// its creature joints (kCJ_*: 1 its head, 12 its right fingers...) as its skeleton's, by its creature type's joint map (shkcrhum.cpp,
						// shkcrdrd.cpp, shkcrara.cpp...: the humanoid's is the rumbler's, the monkey's, SHODAN's; the arachnids' a head alone; none the overlord's)
						static const int32_t HUMANOID[] = { -1, 19, 9, 18, 8, 10, 11, 12, 13, 14, 15, 16, 17, 6, 7, 4, 5, 2, 3, 0, 1, -1 };
						static const int32_t DROID[] = { -1, 17, 10, 9, 8, 11, 12, 13, 14, 15, 16, -1, -1, 6, 7, 4, 5, 2, 3, 0, 1, -1 };
						static const int32_t ARACHNID[] = { -1, 0, -1, -1, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
						static const int32_t* const MAPS[] = { HUMANOID, nullptr, nullptr, HUMANOID, DROID, nullptr, ARACHNID, HUMANOID, ARACHNID, HUMANOID };
						const auto nodeOf = [&]( int32_t joint ) -> limen::stl::string {
							const int32_t* map = 0 <= type && type < (int32_t) std::size( MAPS ) ? MAPS[type] : nullptr;
							const int32_t id = map && 0 < joint && joint < (int32_t) std::size( HUMANOID ) ? map[joint] : -1;
							for ( size_t k = 0; id >= 0 && k < skeleton.ids.size(); ++k ) if ( skeleton.ids[k] == id && skeleton.fractions[k] >= 1.0f ) return k < skeleton.names.size() ? FMT_FORMAT( "{}_{}", prefix, skeleton.names[k] ) : FMT_FORMAT( "{}_joint{}", prefix, skeleton.ids[k] );
							return "";
						};
						// its eye its head's (AI_VisJoint: kCJ_Head); its shots leave from its AIProjectile's joint
						walker.eye = nodeOf( 1 );
						walker.muzzle = nodeOf( walker.launch );
						limen::stl::string tags;
						ctx.findInheritedProperty( objectID, ctx.properties.motActorTags, tags );
						float warp = 1.0f;
						ctx.findInheritedProperty( objectID, ctx.properties.timeWarp, warp );
						if ( !( warp > 0.0f ) ) warp = 1.0f;
						if ( !idle.empty() ) walker.clips["stand"] = FMT_FORMAT( "dark:creature:{}:{}", nodeID, idle );
						for ( size_t k = 0; k < skeleton.ids.size(); ++k ) if ( skeleton.fractions[k] >= 1.0f ) walker.feet = std::max( walker.feet, -skeleton.positions[k].z * impl::darkToMeters );
						const auto clipOf = [&]( const char* activity, const char* more, bool joined, impl::Rooted rooted = impl::Rooted::IN_PLACE ) -> int32_t {
							const int32_t schema = ctx.motions.schema( actor, tags.empty() ? limen::stl::string( more ) : tags + ", " + more );
							const auto motions = ctx.motions.motionsOf( schema );
							impl::MotionClip whole;
							for ( size_t m = 0; m < motions.size() && ( joined || m == 0 ); ++m ) {
								impl::MotionClip part;
								if ( !impl::readClip( motions[m], part ) ) continue;
								if ( whole.frames == 0 ) { whole = std::move( part ); continue; }
								// (the next stride's turns after the last's, joint by joint; a joint the next has not, held)
								for ( auto& [ joint, track ] : whole.rotations ) {
									auto next = std::find_if( part.rotations.begin(), part.rotations.end(), [&]( const auto& t ) { return t.first == joint; } );
									for ( int32_t f = 0; f < part.frames; ++f ) track.emplace_back( next != part.rotations.end() && f < (int32_t) next->second.size() ? next->second[f] : track.back() );
								}
								whole.frames += part.frames;
							}
							if ( whole.frames < 2 ) return -1;
							whole.fps /= ctx.motions.slowedOf( schema, warp );
							const auto name = impl::clipCreature( import, (int32_t) nodeID, skeleton, whole, motions.front(), rooted, FMT_FORMAT( "dark:creature:{}:{}", nodeID, activity ) );
							if ( !name.empty() ) walker.clips[activity] = name;
							return schema;
						};
						const int32_t walks = clipOf( "walk", "Locomote 0", true ), runs = clipOf( "run", "Locomote 0, LocoUrgent 0", true );
						// (a normal swing: Direction 0, aicbhtoh.cpp; a melee one's flinch is its combat's, Direction 7)
						clipOf( "swing", "MeleeCombat 0, Attack 0, Direction 0", false );
						clipOf( "shoot", "RangedCombat 0", false );
						if ( walker.explodes ) clipOf( "explode", "Explode 0", false );
						if ( clipOf( "flinch", "MeleeCombat 0, ReceiveWound 0, Direction 7", false ) < 0 ) clipOf( "flinch", "ReceiveWound 0", false );
						// what its scenes play: their motion tags' clips (a cut scene's: cs 191), by activity "scene:<tags>", carrying it as they move it
						// (the game moves a creature by its motion); none, none
						for ( auto& scene : object.scenes ) for ( auto& step : scene.steps ) if ( step.kind == "play" && step.what.starts_with( "tags:" ) ) {
							const auto tags = step.what.substr( 5 ), activity = "scene:" + tags;
							if ( !walker.clips.count( activity ) ) clipOf( activity.c_str(), tags.c_str(), false, impl::Rooted::CARRIED );
							step.what = walker.clips.count( activity ) ? activity : limen::stl::string();
						}
						if ( const float speed = ctx.motions.speedOf( walks, warp ) * impl::darkToMeters; speed > 0.1f ) walker.walk = speed;
						if ( const float speed = ctx.motions.speedOf( runs, warp ) * impl::darkToMeters; speed > 0.1f ) walker.run = speed;
						LIMEN_MSG_DEBUG_IN( Asset, "Walker {} ({}, {}): walks {:.2f} m/s, runs {:.2f}, {} clips, swing #{}, shot #{} from {}, patrols {} markers", objectID, builder.draft().name, walker.set, walker.walk, walker.run, walker.clips.size(), walker.swing, walker.shot, walker.muzzle.empty() ? limen::stl::string( "its eye" ) : walker.muzzle, walker.route.size() );
					}
					// one that can die and leaves nothing: its death, the game's for its tags and Crumple, Die (aideath.cpp), falling as the motion moves its root
					if ( object.vitals && object.vitals->corpses.empty() && hasSaved ) {
						limen::stl::string tags, death;
						impl::MotionClip dying;
						ctx.findInheritedProperty( objectID, ctx.properties.motActorTags, tags );
						tags += tags.empty() ? "crumple, die" : ", crumple, die";
						if ( ctx.motions.find( impl::actorOfCreature( ctx.creatures.at( objectID ).type ), tags, death ) && impl::readClip( death, dying ) ) object.vitals->death = impl::clipCreature( import, (int32_t) nodeID, ctx.skeletons.at( meshPath ), dying, death, impl::Rooted::POSED );
					}
					limen::graph::builderOf( import ).set( "graph.renderer.skinned", true );
				} else {
					LIMEN_MSG_DEBUG_IN( Asset, "Creature {} ({}): no pose", objectID, builder.draft().name );
				}
			} else if ( hasPose ) {
				LIMEN_MSG_DEBUG_IN( Asset, "Creature {} ({}): {} {}", objectID, builder.draft().name, mission.nodes[nodeID].mesh < 0 ? "no mesh" : "no skeleton for", meshPath );
			}
			// a guard: its joints as nodes of its own (turned and slid by its NPC), its AI's settings
			if ( look.jointed && mission.nodes[nodeID].mesh >= 0 && ctx.skeletons.count( meshPath ) ) {
				const auto named = FMT_FORMAT( "{}#{}", limen::graph::nameOf( import, (int32_t) nodeID ), objectID ); // (its joints' names its own: guards alike are many)
				impl::buildCreature( import, (int32_t) nodeID, ctx.skeletons.at( meshPath ), {}, named );
				limen::graph::builderOf( import ).set( "graph.renderer.skinned", true );
				impl::bindGuard( ctx, objectID, object, ctx.skeletons.at( meshPath ), named, meshPath.substr( 0, meshPath.find_first_of( "@#" ) ) );
			}
		}
	}

	void processLinks( limen::graph::ImportContext& import, impl::DarkContext& ctx ) {
		limen::stl::unordered_map<int32_t, size_t> objectToNode;
		for ( size_t i = 0, count = import.model->nodes.size(); i < count; ++i ) {
			auto object = ctx.nodeObjects.find( i );
			if ( object != ctx.nodeObjects.end() && object->second.id >= 0 ) objectToNode[object->second.id] = i;
		}

		bool hasStart = false;
		limen::stl::unordered_map<int32_t, int32_t> above; // (PhysAttach: a node under the one it is attached to)
		for ( const auto& link : ctx.links ) {
			if ( !objectToNode.count(link.sourceId) ) continue;

			limen::stl::string flavor = "";
			if ( ctx.linkFlavorNames.count(link.flavor) ) {
				flavor = ctx.linkFlavorNames.at(link.flavor);
			} else {
				flavor = FMT_FORMAT("Unknown_{}", link.flavor);
			}

			size_t sourceIdx = objectToNode[link.sourceId];

			// the player spawns at the marker with a `PlayerFactory` link, the mission's "Starting Point"
			// the game takes the link whose data is the player's number, 0, or else one with none; the data isn't read
			if ( flavor == "PlayerFactory" && !hasStart ) {
				hasStart = true;
				limen::graph::builderOf( import, (int32_t) sourceIdx ).name( "info_player_start" );
			}

			if ( !objectToNode.count(link.destId) ) continue;

			size_t destIdx  = objectToNode[link.destId];
			if ( flavor == "PhysAttach" && destIdx != sourceIdx ) above[(int32_t) sourceIdx] = (int32_t) destIdx;
			auto& connection = ctx.nodeObjects[sourceIdx].links.emplace_back();
			connection.flavor = flavor;
			connection.node = limen::graph::nameOf( import, (int32_t) destIdx );
			connection.object = link.destId;

			auto& inConnection = ctx.nodeObjects[destIdx].from.emplace_back();
			inConnection.flavor = flavor;
			inConnection.object = link.sourceId;

			// a TPath's leg onward from its source
			if ( auto path = ctx.terrainPaths.find( link.id ); path != ctx.terrainPaths.end() ) {
				connection.speed = inConnection.speed = path->second.speed * impl::darkToMeters;
				connection.pause = inConnection.pause = path->second.pause * 0.001f;
				connection.limit = inConnection.limit = path->second.path_limit != 0;
			}
		}
		// what is attached to another (PhysAttach: the tram's walls to the tram) is under it, moving with it as it goes, where it is (as Source's
		// parentname); one under itself by a loop stays where it is
		if ( above.empty() ) return;
		auto& model = limen::graph::ownModel( import );
		for ( auto it = above.begin(); it != above.end(); ) {
			bool loops = false;
			size_t steps = 0;
			for ( auto at = above.find( it->second ); at != above.end() && steps <= above.size(); at = above.find( at->second ), ++steps ) if ( at->second == it->first ) { loops = true; break; }
			it = loops ? above.erase( it ) : std::next( it );
		}
		// (where a node is in the mission: its transforms up through its room)
		const auto placed = [&]( int32_t node ) {
			limen::stl::vector<pod::Transform<>> chain;
			for ( int32_t at = node; at >= 0 && chain.size() < 64; at = model.nodes[at].parent ) chain.emplace_back( limen::graph::localOf( import, at ) );
			for ( size_t i = chain.size(); i-- > 1; ) chain[i - 1].reference = &chain[i];
			return limen::transform::flatten( chain.front() );
		};
		for ( const auto& [ nodeID, parentID ] : above ) {
			const auto relative = limen::transform::relative( placed( parentID ), placed( nodeID ) );
			const int32_t was = model.nodes[nodeID].parent;
			auto& from = was >= 0 ? model.nodes[was].children : model.root.children;
			from.erase( std::remove( from.begin(), from.end(), nodeID ), from.end() );
			model.nodes[parentID].children.emplace_back( nodeID );
			model.nodes[nodeID].parent = parentID;
			limen::graph::builderOf( import, nodeID ).position( relative.position ).orientation( relative.orientation ).scale( relative.scale );
		}
	}
}


namespace {
	// a wave's length from its header (its fmt's bytes a second, its data's size): 0 not one
	float waveSeconds( const limen::stl::string& path ) {
		limen::stl::vector<uint8_t> head;
		if ( path.empty() || !limen::io::readAsBuffer( head, path, 0, 512 ) || head.size() < 12 || std::memcmp( head.data(), "RIFF", 4 ) != 0 ) return 0.0f;
		uint32_t rate = 0, bytes = 0;
		for ( size_t at = 12; at + 8 <= head.size(); ) {
			uint32_t size = 0; std::memcpy( &size, head.data() + at + 4, 4 );
			if ( std::memcmp( head.data() + at, "fmt ", 4 ) == 0 && at + 20 <= head.size() ) std::memcpy( &rate, head.data() + at + 16, 4 );
			if ( std::memcmp( head.data() + at, "data", 4 ) == 0 ) { bytes = size; break; }
			at += 8 + size + ( size & 1 );
		}
		return rate ? (float) bytes / (float) rate : 0.0f;
	}
}
// ShockFindLogData's: the first deck whose LogsN it has (its own, else an archetype's), the first log of the kind its script gives (e-mails 0,
// logs 1); its e-mail or log Em0201 / Log0201 as shkemail.cpp names its schema (the wave vEmails/english/EM0201.WAV), its strings EmailName1,
// EmailText1 of level02.str
void impl::bindLog( impl::DarkContext& ctx, int32_t objectID, ext::lgs::DarkObject& object ) {
	int32_t kind = -1;
	for ( const auto& script : object.scripts ) {
		const auto lower = limen::string::lowercase( script );
		if ( lower == "emailroom" || lower == "trapemail" ) kind = 0;
		else if ( lower == "logdiscscript" ) kind = 1;
	}
	if ( kind < 0 ) return;
	for ( int32_t deck = 0; deck < 9; ++deck ) {
		limen::stl::vector<uint8_t> data;
		if ( !ctx.findInheritedProperty( objectID, ctx.logs[deck], data ) || data.size() < 16 ) continue;
		int32_t bits = 0;
		std::memcpy( &bits, data.data() + kind * 4, 4 );
		if ( !bits ) return;
		int32_t which = 0;
		while ( which < 32 && !( bits & ( 1 << which ) ) ) ++which;
		ext::lgs::DarkObject::Log log;
		log.id = FMT_FORMAT( "{}{:02d}{:02d}", kind == 0 ? "Em" : "Log", deck + 1, which + 1 );
		log.group = FMT_FORMAT( "Deck {}", deck + 1 ); // (its property's: Logs2 is Deck 2's)
		const char* root = kind == 0 ? "email" : "log";
		// (the strings' `\n` escapes their line breaks)
		const auto unescaped = []( limen::stl::string text ) { return limen::string::replace( text, "\\n", "\n" ); };
		if ( deck < (int32_t) ctx.levelStrings.size() ) {
			const auto& strings = ctx.levelStrings[deck];
			if ( const auto name = strings.find( FMT_FORMAT( "{}name{}", root, which + 1 ) ); name != strings.end() ) log.title = unescaped( name->second );
			if ( const auto text = strings.find( FMT_FORMAT( "{}text{}", root, which + 1 ) ); text != strings.end() ) log.text = unescaped( text->second );
		}
		if ( const auto wave = ctx.fileDatabase.find( limen::string::lowercase( log.id ) + ".wav" ); wave != ctx.fileDatabase.end() ) {
			log.sound = wave->second;
			log.seconds = ::waveSeconds( log.sound );
		}
		object.log = std::move( log );
		return;
	}
}

#endif
