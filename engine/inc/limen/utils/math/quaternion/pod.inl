template<typename T> FORCE_INLINE pod::Quaternion<T> limen::quaternion::identity() {
	return pod::Quaternion<T>{ 0, 0, 0, 1 };
}
// (scalar: limen::simd's quaternion forms measured slower, one call at a time and in loops)
template<typename T> FORCE_INLINE T limen::quaternion::multiply( const T& q1, const T& q2 ) {
	return {
		q1.w * q2.x + q1.x * q2.w + q1.y * q2.z - q1.z * q2.y,
		q1.w * q2.y + q1.y * q2.w + q1.z * q2.x - q1.x * q2.z,
		q1.w * q2.z + q1.z * q2.w + q1.x * q2.y - q1.y * q2.x,
		q1.w * q2.w - q1.x * q2.x - q1.y * q2.y - q1.z * q2.z,
	};
}
template<typename T> FORCE_INLINE pod::Vector3t<T> limen::quaternion::rotate( const pod::Quaternion<T>& Q, const pod::Vector3t<T>& v ) {
	// v + 2w (q x v) + 2 q x (q x v): a zeroed quaternion leaves v as it is, as limen::simd's did (the dot form zeroed it)
	const pod::Vector3t<T> q = { Q.x, Q.y, Q.z };
	const pod::Vector3t<T> t = limen::vector::cross( q, v ) * static_cast<T>(2);
	return v + t * Q.w + limen::vector::cross( q, t );
}
template<typename T> FORCE_INLINE pod::Vector4t<T> limen::quaternion::rotate( const pod::Quaternion<T>& q, const pod::Vector4t<T>& v ) {
	pod::Vector3t<T> vector = limen::quaternion::rotate(q, { v.x, v.y, v.z });
	return { vector.x, vector.y, vector.z, v.w };
}
template<typename T> FORCE_INLINE typename T::type_t limen::quaternion::dot( const T& left, const T& right ) {
	return limen::vector::dot(left, right);
}
template<typename T> pod::Angle limen::quaternion::angle( const T& a, const T& b ) {
	T tmp = limen::quaternion::multiply( b, limen::quaternion::inverse(a) );
	return acosf(tmp.w) * static_cast<typename T::type_t>(2);
}

template<typename T>
pod::Quaternion<T> limen::quaternion::euler( T pitch, T yaw, T roll ) {
	T cy = cos( yaw * static_cast<T>(0.5) );
	T sy = sin( yaw * static_cast<T>(0.5) );
	T cp = cos( pitch * static_cast<T>(0.5) );
	T sp = sin( pitch * static_cast<T>(0.5) );
	T cr = cos( roll * static_cast<T>(0.5) );
	T sr = sin( roll * static_cast<T>(0.5) );

	pod::Quaternion<T> q;
	q.w = cr * cp * cy + sr * sp * sy;
	q.x = cr * sp * cy + sr * cp * sy;
	q.y = cr * cp * sy - sr * sp * cy;
	q.z = sr * cp * cy - cr * sp * sy;

	return limen::quaternion::normalize(q);
}

template<typename T>
pod::Quaternion<T> limen::quaternion::euler( const pod::Vector3t<T>& angles ) {
	return limen::quaternion::euler( angles.x, angles.y, angles.z );
}

template<typename T> pod::Vector3t<T> limen::quaternion::euler( const pod::Quaternion<T>& quaternion ) {
	return pod::Vector3t<T>{
		limen::quaternion::pitch( quaternion ),
		limen::quaternion::yaw( quaternion ),
		limen::quaternion::roll( quaternion ),
	};
}
template<typename T> T limen::quaternion::pitch( const pod::Quaternion<T>& q ) {
	const T y = static_cast<T>(2) * (q.y * q.z + q.w * q.x);
	auto s = limen::vector::multiply( q, q );
	const T x = s.w - s.x - s.y - s.z;
	T epsilon = std::numeric_limits<T>::epsilon();
	if ( fabs(x) < epsilon && fabs(y) < epsilon  ) return static_cast<T>(static_cast<T>(2) * atan2(q.x, q.w));
	return static_cast<T>(atan2(y, x));
}
template<typename T> T limen::quaternion::yaw( const pod::Quaternion<T>& q ) {
	return asin(std::clamp(static_cast<T>(-2) * (q.x * q.z - q.w * q.y), static_cast<T>(-1), static_cast<T>(1)));
}
template<typename T> T limen::quaternion::roll( const pod::Quaternion<T>& q ) {
	const T y = static_cast<T>(2) * (q.x * q.y + q.w * q.z);
	auto s = limen::vector::multiply( q, q );
	const T x = s.w - s.x - s.y - s.z;
	T epsilon = std::numeric_limits<T>::epsilon();
	if ( fabs(x) < epsilon && fabs(y) < epsilon ) return static_cast<T>(0);
	return static_cast<T>(atan2(y, x));
}
template<typename T> T limen::quaternion::lerp( const T& from, const T& to, typename T::type_t delta ) {
	return limen::vector::lerp( from, to, delta );
}
template<typename T> T limen::quaternion::nlerp( const T& from, const T& to, typename T::type_t delta ) {
	const T way = limen::quaternion::dot( from, to ) < 0 ? -to : to;
	return limen::quaternion::normalize( limen::vector::lerp( from, way, delta, false ) );
}
template<typename T> T limen::quaternion::slerp( const T& x, const T& y, typename T::type_t a ) {
	T z = y;
	auto cosTheta = limen::quaternion::dot(x, y);
	if ( cosTheta < 0 ) {
		z = -y;
		cosTheta = -cosTheta;
	}
	if (cosTheta > 1 - std::numeric_limits<typename T::type_t>::epsilon()) return limen::vector::mix(x, z, a);

	typename T::type_t angle = acos(cosTheta);
	// return ( sin( ( 1 - a ) * angle) * x + sin( a * angle ) * y ) / sin( angle );
	return limen::vector::divide( limen::vector::add( limen::vector::multiply(x, sin((1 - a) * angle)), limen::vector::multiply(z, sin(a * angle)) ), sin( angle ) );
}
template<typename T> typename T::type_t limen::quaternion::distanceSquared( const T& a, const T& b ) {
	return limen::vector::distanceSquared(a, b);
}
template<typename T> typename T::type_t limen::quaternion::distance( const T& a, const T& b ) {
	return limen::vector::distance(a, b);
}
template<typename T> FORCE_INLINE typename T::type_t limen::quaternion::magnitude( const T& quaternion ) {
	return limen::vector::magnitude(quaternion);
}
template<typename T> FORCE_INLINE typename T::type_t limen::quaternion::norm( const T& quaternion ) {
	return limen::vector::norm(quaternion);
}
template<typename T> FORCE_INLINE T limen::quaternion::normalize( const T& quaternion ) {
	if ( limen::vector::magnitude( quaternion ) < EPS2 ) return T{ 0, 0, 0, 1 };
	return limen::vector::normalize(quaternion);
}
template<typename T> FORCE_INLINE pod::Matrix4t<T> limen::quaternion::matrix( const pod::Quaternion<T>& q ) {
	auto normal = limen::quaternion::normalize(q);

	const T xx = 2 * normal.x * normal.x;
	const T xy = 2 * normal.x * normal.y;
	const T xz = 2 * normal.x * normal.z;
	const T xw = 2 * normal.x * normal.w;

	const T yy = 2 * normal.y * normal.y;
	const T yz = 2 * normal.y * normal.z;
	const T yw = 2 * normal.y * normal.w;

	const T zz = 2 * normal.z * normal.z;
	const T zw = 2 * normal.z * normal.w;

	return pod::Matrix4t<T>({
		1 - yy - zz,   xy + zw,       xz - yw,   0,
		xy - zw,       1 - xx - zz,   yz + xw,   0,
		xz + yw,       yz - xw,       1 - xx - yy, 0,
		0,             0,             0,         1
	});
}
template<typename T> pod::Matrix3t<T> limen::quaternion::matrix3( const pod::Quaternion<T>& q ) {
	auto normal = limen::quaternion::normalize(q);

	const T xx = 2 * normal.x * normal.x;
	const T xy = 2 * normal.x * normal.y;
	const T xz = 2 * normal.x * normal.z;
	const T xw = 2 * normal.x * normal.w;

	const T yy = 2 * normal.y * normal.y;
	const T yz = 2 * normal.y * normal.z;
	const T yw = 2 * normal.y * normal.w;

	const T zz = 2 * normal.z * normal.z;
	const T zw = 2 * normal.z * normal.w;

	return pod::Matrix3t<T>({
		1 - yy - zz,   xy + zw,       xz - yw,
		xy - zw,       1 - xx - zz,   yz + xw,
		xz + yw,       yz - xw,       1 - xx - yy
	});
}
template<typename T> pod::Quaternion<T> limen::quaternion::axisAngle( const pod::Vector3t<T>& axis, T angle ) { 
	pod::Quaternion<T> q;

	T sinAngle = sin( angle * static_cast<T>(0.5) );
	T cosAngle = cos( angle * static_cast<T>(0.5) );

	q = pod::Vector4t<T>{ axis.x, axis.y, axis.z, 1 } * pod::Vector4t<T>{ sinAngle, sinAngle, sinAngle, cosAngle };
	return limen::quaternion::normalize( q );
}
template<typename T> pod::Quaternion<T> limen::quaternion::unitVectors( const pod::Vector3t<T>& u, const pod::Vector3t<T>& v ) {
	pod::Vector3t<T> uNorm = limen::vector::normalize( u );
	pod::Vector3t<T> vNorm = limen::vector::normalize( v );

	T dot = limen::vector::dot( uNorm, vNorm );

	if ( dot < -1 + EPS ) {
		pod::Vector3t<T> orthogonal = (fabs(uNorm.x) > fabs(uNorm.z)) ? pod::Vector3t<T>{ -uNorm.y, uNorm.x, 0 } : pod::Vector3t<T>{ 0, -uNorm.z, uNorm.y };
		orthogonal = limen::vector::normalize( orthogonal );
		return limen::quaternion::axisAngle( orthogonal, static_cast<T>(M_PI) );
	}

	pod::Vector3t<T> cross = limen::vector::cross(uNorm, vNorm);
	T s = sqrt((1 + dot) * 2);

	return limen::quaternion::normalize(pod::Quaternion<>{
		.x = cross.x / s,
		.y = cross.y / s,
		.z = cross.z / s,
		.w = s * static_cast<T>(0.5)
	});
}
template<typename T> pod::Quaternion<T> limen::quaternion::lookAt( const pod::Vector3t<T>& at, const pod::Vector3t<T>& _up ) { 
	pod::Vector3t<T> forward = limen::vector::normalize(at);
	pod::Vector3t<T> up = limen::vector::orthonormalize( _up, forward );
	pod::Vector3t<T> right = limen::vector::cross(up, forward);
	// (its axes the matrix's columns: the list is read a column at a time, so each line is one)
	pod::Matrix4t<T> m({
		right.x,     right.y,     right.z,     0,
		up.x,        up.y,        up.z,        0,
		forward.x,   forward.y,   forward.z,   0,
		0,           0,           0,           1
	});
	return limen::quaternion::fromMatrix( m );
}


template<typename T> FORCE_INLINE T limen::quaternion::conjugate( const T& q ) {
	return limen::vector::multiply( q, { -1, -1, -1, 1 } );
}

template<typename T> FORCE_INLINE T limen::quaternion::inverse( const T& q ) {
	return limen::quaternion::conjugate( q ) / limen::quaternion::dot( q, q );
}

template<typename T> FORCE_INLINE T& limen::quaternion::multiply_( T& left, const T& right ) {
	return left = limen::quaternion::multiply((const T&) left, right );
}
template<typename T> FORCE_INLINE T& limen::quaternion::normalize_( T& q ) {
	return q = limen::quaternion::normalize((const T&) q);
}
template<typename T> FORCE_INLINE T& limen::quaternion::conjugate_( T& q ) {
	return q = limen::quaternion::conjugate((const T&) q);
}
template<typename T> FORCE_INLINE T& limen::quaternion::inverse_( T& q ) {
	return q = limen::quaternion::inverse((const T&) q);
}

template<typename T> pod::Quaternion<T> limen::quaternion::fromMatrix( const pod::Matrix4t<T>& m ) {
	pod::Quaternion<T> q;

	T m00 = m(0,0),  m01 = m(0,1),  m02 = m(0,2);
	T m10 = m(1,0),  m11 = m(1,1),  m12 = m(1,2);
	T m20 = m(2,0),  m21 = m(2,1),  m22 = m(2,2);

	T trace = m00 + m11 + m22;
	if ( trace > 0 ) {
		T s = sqrt(trace + 1) * static_cast<T>(2);
		q.w = static_cast<T>(0.25) * s;
		q.x = (m21 - m12) / s;
		q.y = (m02 - m20) / s;
		q.z = (m10 - m01) / s;
	}
	else if ( m00 > m11 && m00 > m22 ) {
		T s = sqrt(1 + m00 - m11 - m22) * static_cast<T>(2);
		q.w = (m21 - m12) / s;
		q.x = static_cast<T>(0.25) * s;
		q.y = (m01 + m10) / s;
		q.z = (m02 + m20) / s;
	}
	else if ( m11 > m22 ) {
		T s = sqrt(1 + m11 - m00 - m22) * static_cast<T>(2);
		q.w = (m02 - m20) / s;
		q.x = (m01 + m10) / s;
		q.y = static_cast<T>(0.25) * s;
		q.z = (m12 + m21) / s;
	}
	else {
		T s = sqrt(1 + m22 - m00 - m11) * static_cast<T>(2);
		q.w = (m10 - m01) / s;
		q.x = (m02 + m20) / s;
		q.y = (m12 + m21) / s;
		q.z = static_cast<T>(0.25) * s;
	}

	return limen::quaternion::normalize(q);
}