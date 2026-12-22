#if LIMEN_USE_SIMD
	#include "simd.inl"
#endif

#include "pod.inl"

template<typename T, size_t R, size_t C>
limen::stl::string /*LIMEN_API*/ limen::string::toString( const pod::Matrix<T,R,C>& m ) {
	return limen::matrix::toString(m);
}

template<typename T, size_t R, size_t C>
ext::json::Value /*LIMEN_API*/ ext::json::encode( const pod::Matrix<T,R,C>& v ) {
	return limen::matrix::encode(v);
}

template<typename T, size_t R, size_t C>
pod::Matrix<T,R,C>& /*LIMEN_API*/ ext::json::decode( const ext::json::Value& json, pod::Matrix<T,R,C>& m ) {
	return limen::matrix::decode<T,R,C>(json, m);
}
template<typename T, size_t R, size_t C>
pod::Matrix<T,R,C> /*LIMEN_API*/ ext::json::decode( const ext::json::Value& json, const pod::Matrix<T,R,C>& m ) {
	return limen::matrix::decode<T,R,C>(json, m);
}