template<typename T>
limen::stl::string /*LIMEN_API*/ limen::string::join( const T& container, const limen::stl::string& token, bool trailing ) {
	limen::stl::string out;
	size_t len = container.size();
	for ( size_t i = 0; i < len; ++i ) {
		using E = std::decay_t<decltype( container[i] )>;
		if constexpr ( std::is_convertible_v<const E&, limen::stl::string> ) out += container[i];
		else if constexpr ( std::is_floating_point_v<E> ) out += FMT_FORMAT( "{:g}", container[i] );
		else out += FMT_FORMAT( "{}", +container[i] );
		if ( trailing || i + 1 < len ) out += token;
	}
	return out;
}
template<typename T>
limen::stl::string /*LIMEN_API*/ limen::string::toString( const T& var ) {
	return FMT_FORMAT( "{}", (const void*) &var );
}