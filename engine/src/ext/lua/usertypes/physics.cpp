#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/ext/lua/properties.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/object/object.h>

namespace {
	// a collision as a script reads it (its bodies, a and b, beside it)
	const uf::property::Table& collisionProperties() {
		using Self = pod::CollisionEvent;
		static const auto table = uf::property::table<Self>( "collision", {
			UF_PROPERTY( state, "state", "0 entered, 1 sustained, 2 exited" ),
			UF_PROPERTY( point, "point", "where, in the world" ),
			UF_PROPERTY( normal, "normal", "from a to b" ),
			UF_PROPERTY( impulse, "impulse", "how hard" ),
			UF_PROPERTY( approach, "approach", "how fast they met" ),
			UF_PROPERTY( featureA, "featureA", "a's triangle or feature, its storage place; -1 none" ),
			UF_PROPERTY( featureB, "featureB", "b's" ),
		} );
		return table;
	}
}

namespace binds {
	namespace body {
		bool initialized( pod::PhysicsBody& self ) { return !!self.world; }
		uf::Object* getObject( pod::PhysicsBody& self ) { return self.object; }
		pod::Collider& getCollider( pod::PhysicsBody& self ) { return self.collider; }
		pod::Vector3f& getVelocity( pod::PhysicsBody& self ) { return self.velocity; }
		pod::Vector3f& getAngularVelocity( pod::PhysicsBody& self ) { return self.angularVelocity; }
		float getSubmerged( const pod::PhysicsBody& self ) { return self.water.submerged; }
		float getWaterDepth( const pod::PhysicsBody& self ) { return self.water.depth; }
		bool atLadder( const pod::PhysicsBody& self ) { return self.ladder.kind != pod::Medium::NONE; }
		bool isAwake( pod::PhysicsBody& self ) { return self.activity.awake; }
		float getSleepTimer( pod::PhysicsBody& self ) { return self.activity.sleepTimer; }

		void setVelocity( pod::PhysicsBody& self, const pod::Vector3f& v ) { uf::physics::setVelocity( self, v ); }
		void setAngularVelocity( pod::PhysicsBody& self, const pod::Quaternion<>& q, float dt = 0 ) { uf::physics::setAngularVelocity( self, q, dt ); }

		void applyVelocity( pod::PhysicsBody& self, const pod::Vector3f& v ) { uf::physics::applyVelocity( self, v ); }
		void applyAngularVelocity( pod::PhysicsBody& self, const pod::Quaternion<>& q, float dt = 0 ) { uf::physics::applyAngularVelocity( self, q, dt ); }
		
		float getMass( const pod::PhysicsBody& self ) { return self.inverseMass == 0.0f ? 0.0f : 1.0f / self.inverseMass; }
		void setMass( pod::PhysicsBody& self, float mass ) { self.inverseMass = ( mass == 0.0f ? 0.0f : 1.0f / mass );  }

		void setGravity( pod::PhysicsBody& self, const pod::Vector3f& gravity ) {
			uf::physics::setGravity( self, gravity );
		}
		void enableGravity( pod::PhysicsBody& self, bool s ) {
			if ( s ) uf::physics::setGravity( self, pod::Vector3f{ 0, -9.81f, 0 } );
			else uf::physics::setGravity( self );
		}
		
		// what it collides as, by name ("static", "dynamic", "trigger", "none", ...: uf::physics::setColliderCategory)
		void setCategory( pod::PhysicsBody& self, const uf::stl::string& category ) { uf::physics::setColliderCategory( self, category ); }
		void applyRotation( pod::PhysicsBody& self, const pod::Quaternion<>& q ) {
			return uf::physics::applyRotation( self, q );
		}

		pod::Transform<> getTransform( pod::PhysicsBody& body ) {
			pod::Transform<> t;
			t.position = body.offsetPosition;
			t.orientation = body.offsetOrientation;
			t.reference = body.transform;
			return uf::transform::flatten( t );
		}

		bool hasCollisionEvents( const pod::PhysicsBody& body ) {
			return uf::physics::hasCollisionEvents( body );
		}
		auto getTouching( const pod::PhysicsBody& body ) {
			return sol::as_table( uf::physics::getTouching( body ) );
		}
		// each a plain table by its property table, its bodies beside it as a and b
		sol::table getCollisionEvents( const pod::PhysicsBody& body ) {
			lua_State* L = ext::lua::state.lua_state();
			const auto events = uf::physics::getCollisionEvents( body );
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

		std::tuple<uf::Object*, float> rayCast( pod::PhysicsBody& self, const pod::Vector3f& center, const pod::Vector3f& direction, sol::optional<uint32_t> mask ) {
			pod::RayQuery query = uf::physics::rayCast( pod::Ray{center, uf::vector::normalize( direction )}, self, uf::vector::norm( direction ), mask.value_or(pod::Collider::MASK_PHYSICAL) );
			uf::Object* object = query.hit ? query.body->object : NULL;
			float depth = query.hit ? query.contact.penetration : -1;		
			return std::make_tuple( object, depth );
		}

		pod::AABB bounds( const pod::PhysicsBody& self ) {
			return self.bounds;
		}

		pod::PhysicsBody& asAabb( pod::PhysicsBody& self, const pod::AABB& shape ) {
			return uf::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asObb( pod::PhysicsBody& self, const pod::OBB& shape ) {
			return uf::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asSphere( pod::PhysicsBody& self, const pod::Sphere& shape ) {
			return uf::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asPlane( pod::PhysicsBody& self, const pod::Plane& shape ) {
			return uf::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asCapsule( pod::PhysicsBody& self, const pod::Capsule& shape ) {
			return uf::physics::initialize( self, shape );
		}
		pod::PhysicsBody& asMesh( pod::PhysicsBody& self, const uf::Mesh& shape, sol::optional<bool> convex ) {
			return uf::physics::initialize( self, shape, convex.value_or(false) );
		}

		pod::Constraint& constrain( pod::PhysicsBody& a, pod::PhysicsBody& b ) {
			return uf::physics::constrain( a, b );
		}
		void unconstrain( pod::PhysicsBody& body ) {
			return uf::physics::unconstrain( body );
		}
	}
	namespace collider {
		const pod::AABB& asAabb( pod::Collider& self ) {
			UF_ASSERT( self.type == pod::ShapeType::AABB );
			return self.aabb;
		}
		const pod::OBB& asObb( pod::Collider& self ) {
			UF_ASSERT( self.type == pod::ShapeType::OBB );
			return self.obb;
		}
		const pod::Sphere& asSphere( pod::Collider& self ) {
			UF_ASSERT( self.type == pod::ShapeType::SPHERE );
			return self.sphere;
		}
		const pod::Plane& asPlane( pod::Collider& self ) {
			UF_ASSERT( self.type == pod::ShapeType::PLANE );
			return self.plane;
		}
		const pod::Capsule& asCapsule( pod::Collider& self ) {
			UF_ASSERT( self.type == pod::ShapeType::CAPSULE );
			return self.capsule;
		}
		const uf::Mesh* asMesh( pod::Collider& self ) { // returning a reference causes needless copies
			UF_ASSERT( self.type == pod::ShapeType::MESH );
			return self.mesh.mesh;
		}
	}
	namespace constraint {
		void setConstraintLimits( pod::Constraint& self, float lower, float upper ) {
			return uf::physics::setConstraintLimits( self, lower, upper );
		}
		pod::Constraint& constrainBallSocket( pod::Constraint& self, const pod::Vector3f& joint ) {
			return uf::physics::constrainBallSocket( self, joint );
		}
		pod::Constraint& constrainConeTwist( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis, sol::optional<float> swingLimit, sol::optional<float> twistLimit ) {
			return uf::physics::constrainConeTwist( self, joint, axis, swingLimit.value_or(M_PI / 4.0f), twistLimit.value_or(M_PI / 8.0f) );
		}
		pod::Constraint& constrainDistance( pod::Constraint& self, const pod::Vector3f& pA, const pod::Vector3f& pB, sol::optional<bool> isRope ) {
			return uf::physics::constrainDistance( self, pA, pB, isRope.value_or(false) );
		}
		pod::Constraint& constrainHinge( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis ) {
			return uf::physics::constrainHinge( self, joint, axis );
		}
		pod::Constraint& constrainMotor( pod::Constraint& self, float targetVelocity, float maxForceOrTorque ) {
			return uf::physics::constrainMotor( self, targetVelocity, maxForceOrTorque );
		}
		pod::Constraint& constrainSlider( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis, float lowerLimit, float upperLimit ) {
			return uf::physics::constrainSlider( self, joint, axis, lowerLimit, upperLimit );
		}
		pod::Constraint& constrainSpring( pod::Constraint& self, const pod::Vector3f& pA, const pod::Vector3f& pB, float stiffness, float damping ) {
			return uf::physics::constrainSpring( self, pA, pB, stiffness, damping );
		}
		pod::Constraint& constrainWeld( pod::Constraint& self, const pod::Vector3f& joint, const pod::Vector3f& axis ) {
			return uf::physics::constrainWeld( self, joint, axis );
		}
	}
}

#include <uf/ext/lua/component.h>

UF_LUA_REGISTER_ENUM(pod::ShapeType,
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
		pod::OBB obbOfAabb( const pod::AABB& copy ) { return pod::OBB{ .extent = uf::vector::abs(copy.max - copy.min) * 0.5f, .center = (copy.max + copy.min) * 0.5f }; }
		pod::OBB obbOf( const pod::Vector3f& extent, const pod::Vector3f& center ) { return pod::OBB{ .extent = extent, .center = center }; }
	#else
		pod::OBB obbOfAabb( const pod::AABB& copy ) { return pod::OBB{ .center = (copy.max + copy.min) * 0.5f, .extent = uf::vector::abs(copy.max - copy.min) * 0.5f }; }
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

UF_LUA_REGISTER_COMPONENT(pod::Collider)
UF_LUA_REGISTER_COMPONENT(pod::AABB)
UF_LUA_REGISTER_COMPONENT(pod::OBB)
UF_LUA_REGISTER_COMPONENT(pod::Sphere)
UF_LUA_REGISTER_COMPONENT(pod::Capsule)
UF_LUA_REGISTER_COMPONENT(pod::Plane)
UF_LUA_REGISTER_COMPONENT(pod::Ray)
UF_LUA_REGISTER_COMPONENT(pod::PhysicsBody)
UF_LUA_REGISTER_COMPONENT(pod::Constraint)

// bound by the Lua C API (native.h), as Sol had them: the types without constructors have Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativePhysics( []{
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
				.method<&binds::body::applyAngularVelocity>( "applyAngularVelocity" )
				.method<&uf::physics::applyImpulse>( "applyImpulse" )
				.method<&binds::body::applyRotation>( "applyRotation" )
				.method<&binds::body::setCategory>( "setCategory" )
				.method<&binds::body::getTransform>( "getTransform" )
				.method<&binds::body::getCollisionEvents>( "getCollisionEvents" )
				.method<&binds::body::hasCollisionEvents>( "hasCollisionEvents" )
				.method<&binds::body::getTouching>( "getTouching" )
				.method<&binds::body::setGravity>( "setGravity" )
				.method<&binds::body::enableGravity>( "enableGravity" )
				.method<&binds::body::rayCast>( "rayCast" )
				.method<&binds::body::getMass>( "getMass" )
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
