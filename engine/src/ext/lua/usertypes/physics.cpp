#include <limen/ext/lua/lua.h>
#if LIMEN_USE_LUA
#include <limen/ext/lua/properties.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/mesh/mesh.h>
#include <limen/engine/object/object.h>

namespace {
	// a collision as a script reads it (its bodies, a and b, beside it)
	const limen::property::Table& collisionProperties() {
		using Self = pod::CollisionEvent;
		static const auto table = limen::property::table<Self>( "collision", {
			LIMEN_PROPERTY( state, "state", "0 entered, 1 sustained, 2 exited" ),
			LIMEN_PROPERTY( point, "point", "where, in the world" ),
			LIMEN_PROPERTY( normal, "normal", "from a to b" ),
			LIMEN_PROPERTY( impulse, "impulse", "how hard" ),
			LIMEN_PROPERTY( approach, "approach", "how fast they met" ),
			LIMEN_PROPERTY( featureA, "featureA", "a's triangle or feature, its storage place; -1 none" ),
			LIMEN_PROPERTY( featureB, "featureB", "b's" ),
		} );
		return table;
	}
}

namespace binds {
	namespace body {
		bool initialized( pod::PhysicsBody& self ) { return !!self.world; }
		limen::Object* getObject( pod::PhysicsBody& self ) { return self.object; }
		pod::Collider& getCollider( pod::PhysicsBody& self ) { return self.collider; }
		pod::Vector3f& getVelocity( pod::PhysicsBody& self ) { return self.velocity; }
		pod::Vector3f& getAngularVelocity( pod::PhysicsBody& self ) { return self.angularVelocity; }
		float getSubmerged( const pod::PhysicsBody& self ) { return self.water.submerged; }
		float getWaterDepth( const pod::PhysicsBody& self ) { return self.water.depth; }
		bool atLadder( const pod::PhysicsBody& self ) { return self.ladder.kind != pod::Medium::NONE; }
		bool isAwake( pod::PhysicsBody& self ) { return self.activity.awake; }
		float getSleepTimer( pod::PhysicsBody& self ) { return self.activity.sleepTimer; }

		void setVelocity( pod::PhysicsBody& self, const pod::Vector3f& v ) { limen::physics::setVelocity( self, v ); }
		void setAngularVelocity( pod::PhysicsBody& self, const pod::Quaternion<>& q, float dt = 0 ) { limen::physics::setAngularVelocity( self, q, dt ); }

		// driven to a pose each step (its transform's, world space) in `arrive` seconds, at most `speed` m/s and `turn` rad/s (0: any): what holds it gives it each tick
		void driveTo( pod::PhysicsBody& self, const pod::Vector3f& position, const pod::Quaternion<>& orientation, float arrive, float speed, float turn ) { limen::physics::driveTo( self, position, orientation, arrive, speed, turn ); }
		void stopDriving( pod::PhysicsBody& self ) { limen::physics::stopDriving( self ); }

		void applyVelocity( pod::PhysicsBody& self, const pod::Vector3f& v ) { limen::physics::applyVelocity( self, v ); }
		void applyAngularVelocity( pod::PhysicsBody& self, const pod::Quaternion<>& q, float dt = 0 ) { limen::physics::applyAngularVelocity( self, q, dt ); }
		
		float getMass( const pod::PhysicsBody& self ) { return self.inverseMass == 0.0f ? 0.0f : 1.0f / self.inverseMass; }
		// frozen where it is (the physics gun's freeze): not simulated, others stop against it; let go, it moves with its mass again
		void freeze( pod::PhysicsBody& self, bool frozen ) { limen::physics::freeze( self, frozen ); }
		bool frozen( const pod::PhysicsBody& self ) { return self.activity.frozen; }
		// held by a joint to another body or the world (a carousel on its hinge, a swing's seat on its ropes)
		bool jointed( const pod::PhysicsBody& self ) { return self.activity.constraints > 0; }
		void setMass( pod::PhysicsBody& self, float mass ) { self.inverseMass = ( mass == 0.0f ? 0.0f : 1.0f / mass );  }

		void setGravity( pod::PhysicsBody& self, const pod::Vector3f& gravity ) {
			limen::physics::setGravity( self, gravity );
		}
		void enableGravity( pod::PhysicsBody& self, bool s ) {
			if ( s ) limen::physics::setGravity( self, pod::Vector3f{ 0, -9.81f, 0 } );
			else limen::physics::setGravity( self );
		}
		
		// what it collides as, by name ("static", "dynamic", "trigger", "none", ...: limen::physics::setColliderCategory)
		void setCategory( pod::PhysicsBody& self, const limen::stl::string& category ) { limen::physics::setColliderCategory( self, category ); }
		void applyRotation( pod::PhysicsBody& self, const pod::Quaternion<>& q ) {
			return limen::physics::applyRotation( self, q );
		}

		pod::Transform<> getTransform( pod::PhysicsBody& body ) {
			pod::Transform<> t;
			t.position = body.offsetPosition;
			t.orientation = body.offsetOrientation;
			t.reference = body.transform;
			return limen::transform::flatten( t );
		}

		bool hasCollisionEvents( const pod::PhysicsBody& body ) {
			return limen::physics::hasCollisionEvents( body );
		}
		auto getTouching( const pod::PhysicsBody& body ) {
			return sol::as_table( limen::physics::getTouching( body ) );
		}
		// each a plain table by its property table, its bodies beside it as a and b
		sol::table getCollisionEvents( const pod::PhysicsBody& body ) {
			lua_State* L = ext::lua::state.lua_state();
			const auto events = limen::physics::getCollisionEvents( body );
			lua_createtable( L, (int) events.size(), 0 );
			for ( size_t i = 0; i < events.size(); ++i ) {
				const auto& event = events[i];
				ext::lua::pushDescribed( L, ::collisionProperties(), &event );
				for ( const auto& [ key, of ] : { std::pair{ "a", event.a }, std::pair{ "b", event.b } } ) {
					ext::lua::native::pushRef<pod::PhysicsBody>( L, of, of && of->object ? of->object->uid() : 0 ); // (a reference into its entity: none once it is gone)
					lua_setfield( L, -2, key );
				}
				lua_rawseti( L, -2, (int) i + 1 );
			}
			return sol::stack::pop<sol::table>( L );
		}

		// where it is to be held from an eye: through the portals the eye looks through when it went through them
		// (its holder's body: across the portal it went through without what it holds)
		std::tuple<pod::Vector3f, pod::Quaternion<>> heldThrough( pod::PhysicsBody& self, const pod::Vector3f& eye, const pod::Vector3f& want, const pod::Quaternion<>& turn, pod::PhysicsBody& holder ) {
			pod::Vector3f at = want;
			pod::Quaternion<> turned = turn;
			limen::physics::heldThrough( self, &holder, eye, at, turned );
			return std::make_tuple( at, turned );
		}
		std::tuple<limen::Object*, float> rayCast( pod::PhysicsBody& self, const pod::Vector3f& center, const pod::Vector3f& direction, sol::optional<uint32_t> mask ) {
			pod::RayQuery query = limen::physics::rayCast( pod::Ray{center, limen::vector::normalize( direction )}, self, limen::vector::norm( direction ), mask.value_or(pod::Collider::MASK_PHYSICAL) );
			limen::Object* object = query.hit ? query.body->object : NULL;
			float depth = query.hit ? query.contact.penetration : -1;		
			return std::make_tuple( object, depth );
		}

		// as rayCast, through the portals it meets: what it meets past them, how far in all, where, and which way it went on out of the last
		std::tuple<limen::Object*, float, pod::Vector3f, pod::Vector3f> rayCastThrough( pod::PhysicsBody& self, const pod::Vector3f& center, const pod::Vector3f& direction, sol::optional<uint32_t> mask ) {
			const auto way = limen::vector::normalize( direction );
			pod::Ray last = { center, way };
			pod::RayQuery query = self.world ? limen::physics::rayCastThrough( pod::Ray{ center, way }, *self.world, &self, limen::vector::norm( direction ), mask.value_or( pod::Collider::MASK_PHYSICAL ), &last ) : limen::physics::rayCast( pod::Ray{ center, way }, self, limen::vector::norm( direction ), mask.value_or( pod::Collider::MASK_PHYSICAL ) );
			limen::Object* object = query.hit ? query.body->object : NULL;
			const auto at = query.hit ? ( self.world ? query.contact.point : center + way * query.contact.penetration ) : pod::Vector3f{};
			return std::make_tuple( object, query.hit ? query.contact.penetration : -1.0f, at, last.direction );
		}
		pod::AABB bounds( const pod::PhysicsBody& self ) {
			return self.bounds;
		}

		pod::PhysicsBody& asAabb( pod::PhysicsBody& self, const pod::AABB& shape ) {
			return limen::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asObb( pod::PhysicsBody& self, const pod::OBB& shape ) {
			return limen::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asSphere( pod::PhysicsBody& self, const pod::Sphere& shape ) {
			return limen::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asPlane( pod::PhysicsBody& self, const pod::Plane& shape ) {
			return limen::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asCapsule( pod::PhysicsBody& self, const pod::Capsule& shape ) {
			return limen::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asMesh( pod::PhysicsBody& self, const limen::Mesh& shape, sol::optional<bool> convex ) {
			return limen::physics::initialize( self, shape, convex.value_or(false) );
		}

		pod::Constraint& constrain( pod::PhysicsBody& a, pod::PhysicsBody& b ) {
			return limen::physics::constrain( a, b );
		}
		void unconstrain( pod::PhysicsBody& body ) {
			return limen::physics::unconstrain( body );
		}
	}
	namespace collider {
		// a script's ask for a shape its collider is not: said, and an empty one (nil for a mesh)
		void other( const char* as ) { LIMEN_MSG_ERROR( "Lua: collider:{}() of a collider of another shape: none", as ); }
		const pod::AABB& asAabb( pod::Collider& self ) {
			static const pod::AABB none{};
			if ( self.type != pod::ShapeType::AABB ) { other( "asAabb" ); return none; }
			return self.aabb;
		}
		const pod::OBB& asObb( pod::Collider& self ) {
			static const pod::OBB none{};
			if ( self.type != pod::ShapeType::OBB ) { other( "asObb" ); return none; }
			return self.obb;
		}
		const pod::Sphere& asSphere( pod::Collider& self ) {
			static const pod::Sphere none{};
			if ( self.type != pod::ShapeType::SPHERE ) { other( "asSphere" ); return none; }
			return self.sphere;
		}
		const pod::Plane& asPlane( pod::Collider& self ) {
			static const pod::Plane none{};
			if ( self.type != pod::ShapeType::PLANE ) { other( "asPlane" ); return none; }
			return self.plane;
		}
		const pod::Capsule& asCapsule( pod::Collider& self ) {
			static const pod::Capsule none{};
			if ( self.type != pod::ShapeType::CAPSULE ) { other( "asCapsule" ); return none; }
			return self.capsule;
		}
		const limen::Mesh* asMesh( pod::Collider& self ) { // returning a reference causes needless copies
			if ( self.type != pod::ShapeType::MESH ) { other( "asMesh" ); return nullptr; }
			return self.mesh.mesh;
		}
	}
	namespace constraint {
		void setConstraintLimits( pod::Constraint& self, float lower, float upper ) {
			return limen::physics::setConstraintLimits( self, lower, upper );
		}
		pod::Constraint& constrainBallSocket( pod::Constraint& self, const pod::Vector3f& joint ) {
			return limen::physics::constrainBallSocket( self, joint );
		}
		pod::Constraint& constrainConeTwist( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis, sol::optional<float> swingLimit, sol::optional<float> twistLimit ) {
			return limen::physics::constrainConeTwist( self, joint, axis, swingLimit.value_or(M_PI / 4.0f), twistLimit.value_or(M_PI / 8.0f) );
		}
		pod::Constraint& constrainDistance( pod::Constraint& self, const pod::Vector3f& pA, const pod::Vector3f& pB, sol::optional<bool> isRope ) {
			return limen::physics::constrainDistance( self, pA, pB, isRope.value_or(false) );
		}
		pod::Constraint& constrainHinge( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis ) {
			return limen::physics::constrainHinge( self, joint, axis );
		}
		pod::Constraint& constrainMotor( pod::Constraint& self, float targetVelocity, float maxForceOrTorque ) {
			return limen::physics::constrainMotor( self, targetVelocity, maxForceOrTorque );
		}
		pod::Constraint& constrainSlider( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis, float lowerLimit, float upperLimit ) {
			return limen::physics::constrainSlider( self, joint, axis, lowerLimit, upperLimit );
		}
		pod::Constraint& constrainSpring( pod::Constraint& self, const pod::Vector3f& pA, const pod::Vector3f& pB, float stiffness, float damping ) {
			return limen::physics::constrainSpring( self, pA, pB, stiffness, damping );
		}
		pod::Constraint& constrainWeld( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis ) {
			return limen::physics::constrainWeld( self, joint, axis );
		}
	}
}

#include <limen/ext/lua/component.h>

LIMEN_LUA_REGISTER_ENUM(pod::ShapeType,
	"AABB",			pod::ShapeType::AABB,
	"OBB",			pod::ShapeType::OBB,
	"SPHERE",		pod::ShapeType::SPHERE,
	"PLANE",		pod::ShapeType::PLANE,
	"CAPSULE",		pod::ShapeType::CAPSULE,
	"TRIANGLE",		pod::ShapeType::TRIANGLE,
	"MESH",			pod::ShapeType::MESH,
	"CONVEX_HULL",	pod::ShapeType::CONVEX_HULL
)

// the shapes' constructors, as Sol's initializers were
namespace binds {
	namespace make {
		pod::AABB aabb() { return {}; }
		pod::AABB aabbCopy( const pod::AABB& copy ) { return copy; }
		pod::AABB aabbOf( const pod::Vector3f& min, const pod::Vector3f& max ) { return pod::AABB{ min, max }; }
		pod::OBB obb() { return {}; }
		pod::OBB obbCopy( const pod::OBB& copy ) { return copy; }
	#if OBB_EXTENT_CENTER
		pod::OBB obbOfAabb( const pod::AABB& copy ) { return pod::OBB{ .extent = limen::vector::abs(copy.max - copy.min) * 0.5f, .center = (copy.max + copy.min) * 0.5f }; }
		pod::OBB obbOf( const pod::Vector3f& extent, const pod::Vector3f& center ) { return pod::OBB{ .extent = extent, .center = center }; }
	#else
		pod::OBB obbOfAabb( const pod::AABB& copy ) { return pod::OBB{ .center = (copy.max + copy.min) * 0.5f, .extent = limen::vector::abs(copy.max - copy.min) * 0.5f }; }
		pod::OBB obbOf( const pod::Vector3f& center, const pod::Vector3f& extent ) { return pod::OBB{ .center = center, .extent = extent }; }
	#endif
		pod::Sphere sphere() { return {}; }
		pod::Sphere sphereCopy( const pod::Sphere& copy ) { return copy; }
		pod::Sphere sphereOf( float radius ) { return pod::Sphere{ radius }; }
		pod::Capsule capsule() { return {}; }
		pod::Capsule capsuleCopy( const pod::Capsule& copy ) { return copy; }
		pod::Capsule capsuleOf( float radius, pod::Vector3f up ) { return pod::Capsule{ .radius = radius, .up = up }; }
		pod::Plane plane() { return {}; }
		pod::Plane planeCopy( const pod::Plane& copy ) { return copy; }
		pod::Plane planeOf( const pod::Vector3f& normal, float offset ) { return pod::Plane{ .normal = normal, .offset = offset }; }
		pod::Ray ray() { return {}; }
		pod::Ray rayCopy( const pod::Ray& copy ) { return copy; }
		pod::Ray rayOf( const pod::Vector3f& origin, const pod::Vector3f& direction ) { return pod::Ray{ origin, direction }; }
	}
}

LIMEN_LUA_REGISTER_COMPONENT(pod::Collider)
LIMEN_LUA_REGISTER_COMPONENT(pod::AABB)
LIMEN_LUA_REGISTER_COMPONENT(pod::OBB)
LIMEN_LUA_REGISTER_COMPONENT(pod::Sphere)
LIMEN_LUA_REGISTER_COMPONENT(pod::Capsule)
LIMEN_LUA_REGISTER_COMPONENT(pod::Plane)
LIMEN_LUA_REGISTER_COMPONENT(pod::Ray)
LIMEN_LUA_REGISTER_COMPONENT(pod::PhysicsBody)
LIMEN_LUA_REGISTER_COMPONENT(pod::Constraint)

// bound by the Lua C API (native.h), as Sol had them: the types without constructors have Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static limen::init::Registration nativePhysics( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<pod::Collider>( L, "Collider" )
				.field<&pod::Collider::type>( "type" ).field<&pod::Collider::category>( "category" ).field<&pod::Collider::mask>( "mask" )
				.method<&binds::collider::asAabb>( "asAabb" )
				.method<&binds::collider::asObb>( "asObb" )
				.method<&binds::collider::asSphere>( "asSphere" )
				.method<&binds::collider::asPlane>( "asPlane" )
				.method<&binds::collider::asCapsule>( "asCapsule" )
				.method<&binds::collider::asMesh>( "asMesh" )
				.method<&make<pod::Collider>>( "new" )
				.global( "Collider" )
				.done();
			Class<pod::AABB>( L, "AABB" )
				.field<&pod::AABB::min>( "min" ).field<&pod::AABB::max>( "max" )
				.global( "AABB", &construct<&binds::make::aabb, &binds::make::aabbCopy, &binds::make::aabbOf> )
				.done();
			Class<pod::OBB>( L, "OBB" )
				.field<&pod::OBB::extent>( "extent" ).field<&pod::OBB::center>( "center" )
				.global( "OBB", &construct<&binds::make::obb, &binds::make::obbCopy, &binds::make::obbOfAabb, &binds::make::obbOf> )
				.done();
			Class<pod::Sphere>( L, "Sphere" )
				.field<&pod::Sphere::radius>( "radius" )
				.global( "Sphere", &construct<&binds::make::sphere, &binds::make::sphereCopy, &binds::make::sphereOf> )
				.done();
			Class<pod::Capsule>( L, "Capsule" )
				.field<&pod::Capsule::radius>( "radius" ).field<&pod::Capsule::up>( "up" )
				.global( "Capsule", &construct<&binds::make::capsule, &binds::make::capsuleCopy, &binds::make::capsuleOf> )
				.done();
			Class<pod::Plane>( L, "Plane" )
				.field<&pod::Plane::normal>( "normal" ).field<&pod::Plane::offset>( "offset" )
				.global( "Plane", &construct<&binds::make::plane, &binds::make::planeCopy, &binds::make::planeOf> )
				.done();
			Class<pod::Ray>( L, "Ray" )
				.field<&pod::Ray::origin>( "origin" ).field<&pod::Ray::direction>( "direction" )
				.global( "Ray", &construct<&binds::make::ray, &binds::make::rayCopy, &binds::make::rayOf> )
				.done();
			Class<pod::PhysicsBody>( L, "PhysicsBody" )
				.field<&pod::PhysicsBody::portal>( "portal" ).field<&pod::PhysicsBody::portalPasses>( "portalPasses" ) // (the opening it is in; the portals it passed)
				.method<&binds::body::initialized>( "initialized" )
				.method<&binds::body::getObject>( "getObject" )
				.method<&binds::body::getCollider>( "getCollider" )
				.method<&binds::body::getVelocity>( "getVelocity" )
				.method<&binds::body::setVelocity>( "setVelocity" )
				.method<&binds::body::applyVelocity>( "applyVelocity" )
				.method<&binds::body::getAngularVelocity>( "getAngularVelocity" )
				.method<&binds::body::getSubmerged>( "getSubmerged" )
				.method<&binds::body::getWaterDepth>( "getWaterDepth" )
				.method<&binds::body::atLadder>( "atLadder" )
				.method<&binds::body::isAwake>( "isAwake" )
				.method<&binds::body::getSleepTimer>( "getSleepTimer" )
				.method<&binds::body::setAngularVelocity>( "setAngularVelocity" )
				.method<&binds::body::driveTo>( "driveTo" )
				.method<&binds::body::stopDriving>( "stopDriving" )
				.method<&binds::body::applyAngularVelocity>( "applyAngularVelocity" )
				.method<&limen::physics::applyImpulse>( "applyImpulse" )
				.method<&limen::physics::applyImpulseAtPoint>( "applyImpulseAtPoint" )
				.method<&binds::body::applyRotation>( "applyRotation" )
				.method<&binds::body::setCategory>( "setCategory" )
				.method<&binds::body::getTransform>( "getTransform" )
				.method<&binds::body::getCollisionEvents>( "getCollisionEvents" )
				.method<&binds::body::hasCollisionEvents>( "hasCollisionEvents" )
				.method<&binds::body::getTouching>( "getTouching" )
				.method<&binds::body::setGravity>( "setGravity" )
				.method<&binds::body::enableGravity>( "enableGravity" )
				.method<&binds::body::rayCast>( "rayCast" )
				.method<&binds::body::rayCastThrough>( "rayCastThrough" )
				.method<&binds::body::heldThrough>( "heldThrough" )
				.method<&binds::body::getMass>( "getMass" )
				.method<&binds::body::freeze>( "freeze" )
				.method<&binds::body::frozen>( "frozen" )
				.method<&binds::body::jointed>( "jointed" )
				.method<&binds::body::setMass>( "setMass" )
				.method<&binds::body::bounds>( "bounds" )
				.method<&binds::body::asAabb>( "asAabb" )
				.method<&binds::body::asObb>( "asObb" )
				.method<&binds::body::asSphere>( "asSphere" )
				.method<&binds::body::asPlane>( "asPlane" )
				.method<&binds::body::asCapsule>( "asCapsule" )
				.method<&binds::body::asMesh>( "asMesh" )
				.method<&binds::body::constrain>( "constrain" )
				.method<&binds::body::unconstrain>( "unconstrain" )
				.method<&make<pod::PhysicsBody>>( "new" )
				.global( "PhysicsBody" )
				.done();
			Class<pod::Constraint>( L, "Constraint" )
				.method<&binds::constraint::setConstraintLimits>( "setConstraintLimits" )
				.method<&binds::constraint::constrainBallSocket>( "constrainBallSocket" )
				.method<&binds::constraint::constrainConeTwist>( "constrainConeTwist" )
				.method<&binds::constraint::constrainDistance>( "constrainDistance" )
				.method<&binds::constraint::constrainHinge>( "constrainHinge" )
				.method<&binds::constraint::constrainMotor>( "constrainMotor" )
				.method<&binds::constraint::constrainSlider>( "constrainSlider" )
				.method<&binds::constraint::constrainSpring>( "constrainSpring" )
				.method<&binds::constraint::constrainWeld>( "constrainWeld" )
				.method<&make<pod::Constraint>>( "new" )
				.global( "Constraint" )
				.done();
		} );
	} );
}
#endif
