#include "pod.inl"

template<typename T, size_t N>
limen::stl::string /*LIMEN_API*/ limen::string::toString( const pod::Vector<T,N>& v, const limen::stl::string& s ) {
	return limen::vector::toString(v, s);
}

template<typename T, size_t N>
ext::json::Value /*LIMEN_API*/ ext::json::encode( const pod::Vector<T,N>& v ) {
	return limen::vector::encode(v);
}

template<typename T, size_t N>
pod::Vector<T,N>& /*LIMEN_API*/ ext::json::decode( const ext::json::Value& json, pod::Vector<T,N>& v ) {
	return limen::vector::decode<T,N>(json, v);
}
template<typename T, size_t N>
pod::Vector<T,N> /*LIMEN_API*/ ext::json::decode( const ext::json::Value& json, const pod::Vector<T,N>& v ) {
	return limen::vector::decode<T,N>(json, v);
}

template<typename T, size_t N>
size_t std::hash<pod::Vector<T,N>>::operator()( const pod::Vector<T,N>& v ) const {
	return limen::vector::hash( v );
}