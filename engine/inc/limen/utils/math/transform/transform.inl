template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::initialize( pod::Transform<T>& transform ) {
	transform.position = {0, 0, 0};
	transform.scale = {1, 1, 1};
	transform.orientation = {0, 0, 0, 1};
	transform.reference = nullptr;

	return transform;
}

template<typename T>
pod::Transform<T> /*LIMEN_API*/ limen::transform::initialize() {
	pod::Transform<T> transform;
	return limen::transform::initialize(transform);
}

template<typename T>
pod::Axes /*LIMEN_API*/ limen::transform::axes( const pod::Transform<T>& transform, const pod::Vector3t<T>& at ) {
	pod::Axes axes;
	auto& q = transform.orientation;
	axes.forward = { 2 * (q.x * q.z + q.w * q.y),  2 * (q.y * q.z - q.w * q.x), 1 - 2 * (q.x * q.x + q.y * q.y) };
	axes.up = { 2 * (q.x * q.y - q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.w * q.x)};
	axes.right = { 1 - 2 * (q.y * q.y + q.z * q.z), 2 * (q.x * q.y + q.w * q.z), 2 * (q.x * q.z - q.w * q.y)};
	
	if ( at != pod::Vector3f{} ) {
		axes.forward = limen::vector::normalize( at - transform.position );
		axes.right = limen::vector::normalize(limen::vector::cross( axes.up, axes.forward ));
		axes.up = limen::vector::normalize(limen::vector::cross( axes.forward, axes.right ));
	}
	
	return axes;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::lookAt( pod::Transform<T>& transform, const pod::Vector3t<T>& at ) {
	auto axes = limen::transform::axes( transform, at );
	transform.orientation = limen::quaternion::lookAt( axes.forward, axes.up );
	return transform;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::move( pod::Transform<T>& transform, const pod::Vector3t<T>& axis, pod::Math::num_t delta ) {
	transform.position += (axis * delta);
	return transform;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::move( pod::Transform<T>& transform, const pod::Vector3t<T>& delta ) {
	transform.position += delta;
	return transform;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::rotate( pod::Transform<T>& transform, const pod::Vector3t<T>& axis, pod::Math::num_t delta ) {
	pod::Quaternion<> quat = limen::quaternion::axisAngle( axis, delta );
	transform.orientation = limen::vector::normalize(limen::quaternion::multiply(quat, transform.orientation));
	return transform;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::rotate( pod::Transform<T>& transform, const pod::Quaternion<T>& quat ) {
	transform.orientation = limen::vector::normalize(limen::quaternion::multiply(quat, transform.orientation));
	return transform;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::scale( pod::Transform<T>& transform, const pod::Vector3t<T>& factor ) {
	transform.scale = factor;
	return transform;
}

template<typename T>
inline pod::Transform<T> /*LIMEN_API*/ limen::transform::condense( const pod::Transform<T>& transform ) {
	return limen::transform::fromMatrix( limen::transform::model( transform, false ) );
}

template<typename T>
pod::Transform<T> /*LIMEN_API*/ limen::transform::flatten( const pod::Transform<T>& transform, size_t depth ) {
	if ( !transform.reference ) return transform;

	pod::Transform<T> combined = transform;
	combined.reference = nullptr;
	const pod::Transform<T>* pointer = transform.reference;

	while ( pointer && depth-- > 0 ) {
		combined.position = pointer->position + limen::quaternion::rotate(pointer->orientation, combined.position * pointer->scale);
		combined.orientation = limen::quaternion::multiply( pointer->orientation, combined.orientation );
		combined.scale = combined.scale * pointer->scale;

		if ( pointer == pointer->reference ) break;
		pointer = pointer->reference;
	}
	return combined;
}

template<typename T>
pod::Matrix4t<T> /*LIMEN_API*/ limen::transform::model( const pod::Transform<T>& transform, bool flatten, size_t depth ) {
	if ( flatten ) {
		pod::Transform<T> flat = limen::transform::flatten(transform, depth);
		return limen::matrix::translate( limen::matrix::identity(), flat.position ) *
			limen::quaternion::matrix( flat.orientation ) *
			limen::matrix::scale( limen::matrix::identity(), flat.scale );
	}

	pod::Matrix4t<T> matrix = limen::matrix::identity();
	const pod::Transform<T>* pointer = &transform;

	do {
		pod::Matrix4t<T> modelMat = limen::matrix::translate( limen::matrix::identity(), pointer->position ) *
			limen::quaternion::matrix( pointer->orientation ) *
			limen::matrix::scale( limen::matrix::identity(), pointer->scale );
		matrix = modelMat * matrix;

		if ( pointer == pointer->reference ) break;
		pointer = pointer->reference;
	} while ( pointer && --depth > 0 );

	return matrix;
}

template<typename T>
pod::Transform<T> limen::transform::fromMatrix( const pod::Matrix4t<T>& matrix ) {
	pod::Transform<T> transform;
	transform.position = limen::matrix::extractTranslation( matrix );
	transform.orientation = limen::quaternion::fromMatrix( matrix );
	transform.scale = limen::matrix::extractScale( matrix );
	return transform;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::reference( pod::Transform<T>& transform, const pod::Transform<T>& parent, bool reorient ) {
	transform.reference = const_cast<pod::Transform<T>*>(&parent);
	if ( reorient ) transform.position = parent.position - transform.position;
	return transform;
}

template<typename T>
pod::Transform<T> /*LIMEN_API*/ limen::transform::interpolate( const pod::Transform<T>& from, const pod::Transform<T>& to, float factor ) {
	pod::Transform transform = to;
	transform.position = limen::vector::lerp( from.position, to.position, factor );
	transform.orientation = limen::quaternion::slerp( from.orientation, to.orientation, factor );
	return transform;
}

template<typename T>
pod::Transform<T> limen::transform::inverse(const pod::Transform<T>& t) {
	pod::Transform<T> inv;

	pod::Quaternion<T> qInv = limen::quaternion::conjugate(limen::vector::normalize(t.orientation));

	pod::Vector3t<T> sInv {
		(fabs(t.scale.x) > 1e-8) ? (1.0f / t.scale.x) : 0.0f,
		(fabs(t.scale.y) > 1e-8) ? (1.0f / t.scale.y) : 0.0f,
		(fabs(t.scale.z) > 1e-8) ? (1.0f / t.scale.z) : 0.0f
	};

	inv.scale = sInv;
	inv.orientation = qInv;

	pod::Vector3t<T> negPos = -t.position;
	inv.position = limen::quaternion::rotate(qInv, pod::Vector3f{
		negPos.x * sInv.x,
		negPos.y * sInv.y,
		negPos.z * sInv.z
	});

	return inv;
}

template<typename T>
pod::Vector3t<T> limen::transform::apply( const pod::Transform<T>& t, const pod::Vector3t<T>& p ) {
	return limen::quaternion::rotate( t.orientation, p * t.scale ) + t.position;
}

template<typename T>
pod::Vector3t<T> limen::transform::applyInverse( const pod::Transform<T>& t, const pod::Vector3t<T>& worldPoint ) {
	pod::Vector3t<T> translated = worldPoint - t.position;
	return limen::quaternion::rotate(limen::quaternion::inverse(t.orientation), translated) / t.scale;
}

template<typename T>
pod::Transform<T> limen::transform::relative( const pod::Transform<T>& a, const pod::Transform<T>& b ) {
	pod::Transform<T> rel;
	auto invOriA = limen::quaternion::inverse(a.orientation);
	rel.position = limen::quaternion::rotate(invOriA, b.position - a.position);
	rel.orientation = limen::quaternion::multiply( invOriA, b.orientation );
	return rel;
}

template<typename T>
limen::stl::string /*LIMEN_API*/ limen::transform::toString( const pod::Transform<T>& t, bool flatten ) {
	pod::Transform<T> transform = flatten ? limen::transform::flatten(t) : t;
	limen::stl::stringstream ss;
	ss << "Transform(" << limen::string::toString(transform.position) << "; " << limen::string::toString(transform.orientation) << ")";
	return ss.str();
}

template<typename T>
ext::json::Value /*LIMEN_API*/ limen::transform::encode( const pod::Transform<T>& t, bool flatten, const ext::json::EncodingSettings& settings ) {
	pod::Transform<T> transform = flatten ? limen::transform::flatten(t) : t;
	ext::json::Value json;
	json["position"] = limen::vector::encode(transform.position, settings);
	json["orientation"] = limen::vector::encode(transform.orientation, settings);
	json["scale"] = limen::vector::encode(transform.scale, settings);
	return json;
}

template<typename T>
pod::Transform<T>& /*LIMEN_API*/ limen::transform::decode( const ext::json::Value& _json, pod::Transform<T>& transform ) {
	ext::json::Value json = _json; // cringe null behavior
	transform.position = limen::vector::decode<T, 3>(json["position"], transform.position);
	transform.scale = limen::vector::decode<T, 3>(json["scale"], transform.scale);
	transform.orientation = limen::vector::decode<T, 4>(json["orientation"], transform.orientation);

	if ( ext::json::isObject(json["rotation"]) && !ext::json::isNull(json["rotation"]["axis"]) && !ext::json::isNull(json["rotation"]["angle"]) ) {
		pod::Vector3t<T> axis = limen::vector::decode<T, 3>(json["rotation"]["axis"]);
		T angle = json["rotation"]["angle"].as<T>();
		transform.orientation = limen::quaternion::axisAngle( axis, angle );
	}
	return transform;
}

template<typename T>
pod::Transform<T> /*LIMEN_API*/ limen::transform::decode( const ext::json::Value& json, const pod::Transform<T>& t ) {
	pod::Transform<T> transform = t;
	return limen::transform::decode(json, transform);
}