template<typename T>
limen::stl::string /*LIMEN_API*/ limen::string::join( const T& container, const limen::stl::string& token, bool trailing ) {
	limen::stl::stringstream ss;
	size_t len = container.size();
	for ( size_t i = 0; i < len; ++i ) {
		ss << container[i];
		if ( trailing || i + 1 < len ) ss << token;
	}
	return ss.str();
}
template<typename T>
limen::stl::string /*LIMEN_API*/ limen::string::toString( const T& var ) {
	limen::stl::stringstream ss;
	ss << &var;
	return ss.str();
}