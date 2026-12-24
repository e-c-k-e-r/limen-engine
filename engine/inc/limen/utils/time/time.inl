namespace limen {
	namespace time_detail {
		// 10^e for time exponents, a multiply instead of pow() which is slow on SH4
		template<typename F> constexpr F pow10( int e ) {
			F r = 1;
			if ( e >= 0 ) { while ( e-- > 0 ) r *= 10; return r; }
			while ( e++ < 0 ) r *= 10;
			return 1 / r;
		}
		template<typename F, int N = 10> struct Pow10Table {
			F values[2 * N + 1];
			constexpr Pow10Table() : values{} { for ( int i = -N; i <= N; ++i ) values[i + N] = pow10<F>( i ); }
			static __attribute__((noinline)) F outOfRange( int e ) { return pow10<F>( e ); } // (exact to 10^22 in a double, as std::pow is not on the Dreamcast)
			FORCE_INLINE constexpr F operator()( int e ) const { return (unsigned) ( e + N ) <= (unsigned) ( 2 * N ) ? values[e + N] : outOfRange( e ); }
		};
		constexpr Pow10Table<float> pow10f;
		constexpr Pow10Table<double> pow10d;
	}
}

template<typename T>
pod::Time<T>::Time(pod::Time<T>::time_t t, pod::Time<T>::exp_t b ) : 
	m_time(t),
	m_exp(b)
{

}
template<typename T>
void pod::Time<T>::set(pod::Time<T>::time_t t) { 
	this->m_time = t;
}
template<typename T>
void pod::Time<T>::set(pod::Time<T>::time_t t, pod::Time<T>::exp_t b) { 
	this->m_time = t;
	this->m_exp = b;
}
template<typename T>
inline void pod::Time<T>::fromSeconds(pod::Time<T>::time_t t) { 
	this->set(t, pod::Time<T>::seconds );
}
template<typename T>
inline void pod::Time<T>::fromMilliseconds(pod::Time<T>::time_t t) { 
	this->set(t, pod::Time<T>::milliseconds );
}
template<typename T>
inline void pod::Time<T>::fromMicroseconds(pod::Time<T>::time_t t) { 
	this->set(t, pod::Time<T>::microseconds );
}
template<typename T>
inline void pod::Time<T>::fromNanoseconds(pod::Time<T>::time_t t) { 
	this->set(t, pod::Time<T>::nanoseconds );
}

template<typename T>
typename pod::Time<T>::time_t pod::Time<T>::get() const { 
	return this->m_time;
}
template<typename T>
typename pod::Time<T>::exp_t pod::Time<T>::getBase() const { 
	return this->m_exp;
}

template<typename T>
typename pod::Time<T>::time_t pod::Time<T>::asBase(pod::Time<T>::exp_t base) const { 
	return this->m_time * limen::time_detail::pow10d( this->m_exp - base );
}
template<typename T>
inline typename pod::Time<T>::time_t pod::Time<T>::asSeconds() const {
	return this->asBase( pod::Time<T>::seconds );
}
template<typename T>
inline typename pod::Time<T>::time_t pod::Time<T>::asMilliseconds() const {
	return this->asBase( pod::Time<T>::milliseconds );
}
template<typename T>
inline typename pod::Time<T>::time_t pod::Time<T>::asMicroseconds() const {
	return this->asBase( pod::Time<T>::microseconds );
}
template<typename T>
inline typename pod::Time<T>::time_t pod::Time<T>::asNanoseconds() const {
	return this->asBase( pod::Time<T>::nanoseconds );
}
template<typename T>
float pod::Time<T>::asFloat() const {
	return this->m_time * limen::time_detail::pow10f( this->m_exp );
}
template<typename T>
double pod::Time<T>::asDouble() const {
	return this->m_time * limen::time_detail::pow10d( this->m_exp );
}

template<typename T>
pod::Time<T>& pod::Time<T>::operator=( const pod::Time<T>::time_t& t ) { 
	this->m_time = t;
	return *this;
}
template<typename T>
pod::Time<T>::operator double() const {
	return this->asDouble();
}
template<typename T>
pod::Time<T>::operator float() const {
	return this->asFloat();
}
template<typename T>
bool pod::Time<T>::operator>( const pod::Time<T>::time_t& t ) const {
	return this->m_time > t;
}
template<typename T>
bool pod::Time<T>::operator>=( const pod::Time<T>::time_t& t ) const {
	return this->m_time >= t;
}
template<typename T>
bool pod::Time<T>::operator<( const pod::Time<T>::time_t& t ) const {
	return this->m_time < t;
}
template<typename T>
bool pod::Time<T>::operator<=( const pod::Time<T>::time_t& t ) const {
	return this->m_time <= t;
}
template<typename T>
bool pod::Time<T>::operator==( const pod::Time<T>::time_t& t ) const {
	return this->m_time == t;
}
template<typename T>
bool pod::Time<T>::operator>( const pod::Time<T>& t ) const {
	return this->m_time > t.m_time;
}
template<typename T>
bool pod::Time<T>::operator>=( const pod::Time<T>& t ) const {
	return this->m_time >= t.m_time;
}
template<typename T>
bool pod::Time<T>::operator<( const pod::Time<T>& t ) const {
	return this->m_time < t.m_time;
}
template<typename T>
bool pod::Time<T>::operator<=( const pod::Time<T>& t ) const {
	return this->m_time <= t.m_time;
}
template<typename T>
bool pod::Time<T>::operator==( const pod::Time<T>& t ) const {
	return this->m_time == t.m_time;
}
template<typename T>
pod::Time<T> pod::Time<T>::operator-( const pod::Time<T>& t ) const {
	return pod::Time<T>(this->m_time - t.m_time);
}
template<typename T>
pod::Time<T> pod::Time<T>::operator+( const pod::Time<T>& t ) const {
	return pod::Time<T>(this->m_time + t.m_time);
}