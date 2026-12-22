// same detection as limen/config.h; winsock2 must land before anything pulls in <windows.h> (the engine does, constantly)
// win64.mk's WIN32_LEAN_AND_MEAN already keeps winsock1 out of windows.h, but this TU doesn't rely on that
#if defined(_WIN32) || defined(__WIN32__) || defined(__CYGWIN__)
	#ifndef _WIN32_WINNT // winsock2.h lands before config.h can set these; WSAPoll wants Vista+
		#define _WIN32_WINNT 0x0600
	#endif
	#ifndef WINVER
		#define WINVER 0x0600
	#endif
	#include <winsock2.h>
	#include <limen/spec/windows.h> // MultiByteToWideChar for the AF_UNIX wide-path bind (windows.h, its clashing macros undone)
	#include <io.h>      // _unlink
#endif

#include <limen/utils/io/socket.h>

#include <limen/utils/io/fmt.h>
#include <limen/utils/memory/vector.h>

#include <cstring>
#include <cstdlib>
#include <csignal>

limen::io::socket::line_handler_t limen::io::socket::onLine = nullptr;
limen::io::socket::disconnect_handler_t limen::io::socket::onDisconnect = nullptr;

#if LIMEN_ENV_DREAMCAST
bool limen::io::socket::start( const limen::stl::string& ) { return false; }
void limen::io::socket::stop() {}
bool limen::io::socket::listening() { return false; }
const limen::stl::string& limen::io::socket::getPath() { static const limen::stl::string path; return path; }
void limen::io::socket::poll() {}
bool limen::io::socket::send( size_t, const limen::stl::string& ) { return false; }
void limen::io::socket::broadcast( const limen::stl::string& ) {}
#elif !LIMEN_ENV_WINDOWS
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

namespace {
	struct Client {
		int fd = -1;
		limen::stl::string inbound;
		limen::stl::string outbound;
	};
	struct Server {
		int fd = -1;
		limen::stl::string path;
		limen::stl::vector<Client> clients;
	};
	Server server;

	void closeClient( Client& client ) {
		if ( client.fd >= 0 ) ::close( client.fd );
		client.fd = -1;
	}

	// true = keep the slot; false = peer is dead
	bool flushClient( Client& client ) {
		while ( !client.outbound.empty() ) {
			ssize_t written = ::write( client.fd, client.outbound.data(), client.outbound.size() );
			if ( written > 0 ) {
				client.outbound.erase( 0, (size_t)written );
			} else if ( written < 0 && ( errno == EAGAIN || errno == EWOULDBLOCK ) ) {
				return true; // peer's too slow; finish the flush next poll
			} else {
				return false; // dead peer
			}
		}
		return true;
	}

	void acceptClients() {
		for ( size_t accepted = 0; accepted < limen::io::socket::maxClients; ++accepted ) {
			int fd = ::accept4( server.fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK );
			if ( fd < 0 ) break;
			size_t slot = SIZE_MAX;
			for ( size_t i = 0; i < server.clients.size(); ++i ) if ( server.clients[ i ].fd < 0 ) { slot = i; break; }
			if ( slot == SIZE_MAX ) {
				if ( server.clients.size() >= limen::io::socket::maxClients ) { ::close( fd ); break; }
				server.clients.emplace_back();
				slot = server.clients.size() - 1;
			}
			Client& fresh = server.clients[ slot ];
			fresh = Client{};
			fresh.fd = fd;
			LIMEN_MSG_INFO("Socket: client connected (fd {})", fd);
		}
	}
}

bool limen::io::socket::start( const limen::stl::string& path ) {
	// writing to a vanished client must kill nothing; write() returns EPIPE and flushClient drops the slot
	std::signal( SIGPIPE, SIG_IGN );

	limen::stl::string resolved = path.empty() ? "engine.sock" : path;
	int fd = ::socket( AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0 );
	if ( fd < 0 ) {
		LIMEN_MSG_ERROR("Socket: cannot create socket: {}", strerror(errno));
		return false;
	}
	sockaddr_un address;
	std::memset( &address, 0, sizeof(address) );
	address.sun_family = AF_UNIX;
	if ( resolved.size() >= sizeof(address.sun_path) ) {
		LIMEN_MSG_ERROR("Socket: path too long: {}", resolved);
		::close( fd );
		return false;
	}
	::strncpy( address.sun_path, resolved.c_str(), sizeof(address.sun_path) - 1 );
	::unlink( resolved.c_str() );
	if ( ::bind( fd, (sockaddr*)&address, sizeof(sa_family_t) + resolved.size() ) < 0 || ::listen( fd, (int)maxClients ) < 0 ) {
		LIMEN_MSG_ERROR("Socket: cannot bind {}: {}", resolved, strerror(errno) );
		::close( fd );
		return false;
	}
	server.fd = fd;
	server.path = resolved;
	return true;
}

void limen::io::socket::stop() {
	for ( auto& client : server.clients ) closeClient( client );
	server.clients.clear();
	if ( server.fd >= 0 ) {
		::close( server.fd );
		server.fd = -1;
	}
	if ( !server.path.empty() ) {
		::unlink( server.path.c_str() );
		server.path = "";
	}
}

bool limen::io::socket::listening() {
	return server.fd >= 0;
}

const limen::stl::string& limen::io::socket::getPath() {
	return server.path;
}

void limen::io::socket::poll() {
	if ( server.fd < 0 ) return;
	acceptClients();

	for ( size_t i = 0; i < server.clients.size(); ++i ) {
		Client& client = server.clients[ i ];
		if ( client.fd < 0 ) continue;
		if ( !flushClient( client ) ) { closeClient( client ); continue; }

		bool drop = false;
		char buffer[4096];
		for ( ;; ) {
			ssize_t n = ::read( client.fd, buffer, sizeof(buffer) );
			if ( n > 0 ) {
				client.inbound.append( buffer, (size_t)n );
				limen::stl::string::size_type newline;
				while ( ( newline = client.inbound.find( '\n' ) ) != limen::stl::string::npos ) {
					limen::stl::string line = client.inbound.substr( 0, newline );
					client.inbound.erase( 0, newline + 1 );
					if ( !line.empty() && line.back() == '\r' ) line.pop_back(); // windows insistence on \r
					if ( line.empty() ) continue;
					if ( onLine ) onLine( i, line );
				}
				if ( client.inbound.size() > maxLineBytes ) {
					drop = true;
					break;
				}
				if ( (size_t)n < sizeof(buffer) ) break;
			} else if ( n == 0 ) {
				closeClient( client );
				break;
			} else if ( errno == EAGAIN || errno == EWOULDBLOCK ) break;
			else {
				drop = true;
				break;
			}
		}
		if ( drop ) {
			if ( onDisconnect ) onDisconnect( i ); // session may still send() a parting reply
			closeClient( client );
		}
	}
}

bool limen::io::socket::send( size_t index, const limen::stl::string& text ) {
	if ( index >= server.clients.size() ) return false;
	Client& client = server.clients[ index ];
	if ( client.fd < 0 ) return false;
	client.outbound += text;
	if ( !flushClient( client ) ) closeClient( client );
	return true;
}

void limen::io::socket::broadcast( const limen::stl::string& text ) {
	for ( size_t i = 0; i < server.clients.size(); ++i ) if ( server.clients[ i ].fd >= 0 ) send( i, text );
}

#else
// winsock2 backend; AF_UNIX over winsock needs Windows 10 1803+. Mirrors the POSIX branch 1:1

#ifndef AF_UNIX
	#define AF_UNIX 1 // some mingw headers omit it; the value is fixed by the winsock ABI
#endif

namespace {
	struct Client {
		SOCKET fd = INVALID_SOCKET;
		limen::stl::string inbound;
		limen::stl::string outbound;
	};
	struct Server {
		SOCKET fd = INVALID_SOCKET;
		limen::stl::string path;
		limen::stl::vector<Client> clients;
		bool wsaStarted = false;
	};
	Server server;

	// no SIGPIPE on windows: send() to a vanished peer just fails with WSAECONNRESET/WSAENOTCONN and flushClient drops the slot

	void closeClient( Client& client ) {
		if ( client.fd != INVALID_SOCKET ) ::closesocket( client.fd );
		client.fd = INVALID_SOCKET;
	}

	// true = keep the slot; false = peer is dead
	bool flushClient( Client& client ) {
		while ( !client.outbound.empty() ) {
			int written = ::send( client.fd, client.outbound.data(), (int)client.outbound.size(), 0 );
			if ( written > 0 ) {
				client.outbound.erase( 0, (size_t)written );
			} else if ( written < 0 && ::WSAGetLastError() == WSAEWOULDBLOCK ) {
				return true; // peer's too slow; finish the flush next poll
			} else {
				return false; // dead peer
			}
		}
		return true;
	}

	bool readable( SOCKET fd ) {
		WSAPOLLFD probe = { fd, POLLIN, 0 };
		return ::WSAPoll( &probe, 1, 0 ) > 0 && ( probe.revents & POLLIN );
	}

	void acceptClients() {
		if ( !readable( server.fd ) ) return;
		for ( size_t accepted = 0; accepted < limen::io::socket::maxClients; ++accepted ) {
			SOCKET fd = ::accept( server.fd, nullptr, nullptr ); // no accept4 flags on winsock
			if ( fd == INVALID_SOCKET ) break;
			unsigned long nonBlocking = 1;
			::ioctlsocket( fd, FIONBIO, &nonBlocking );
			size_t slot = SIZE_MAX;
			for ( size_t i = 0; i < server.clients.size(); ++i ) if ( server.clients[ i ].fd == INVALID_SOCKET ) { slot = i; break; }
			if ( slot == SIZE_MAX ) {
				if ( server.clients.size() >= limen::io::socket::maxClients ) { ::closesocket( fd ); break; }
				server.clients.emplace_back();
				slot = server.clients.size() - 1;
			}
			Client& fresh = server.clients[ slot ];
			fresh = Client{};
			fresh.fd = fd;
			LIMEN_MSG_INFO("Socket: client connected (socket {})", (unsigned long long)fd);
		}
	}
}

bool limen::io::socket::start( const limen::stl::string& path ) {
	WSADATA wsaData;
	if ( ::WSAStartup( MAKEWORD( 2, 2 ), &wsaData ) != 0 ) {
		LIMEN_MSG_ERROR("Socket: WSAStartup failed: {}", ::WSAGetLastError());
		return false;
	}
	server.wsaStarted = true;

	limen::stl::string resolved = path.empty() ? "engine.sock" : path;
	SOCKET fd = ::socket( AF_UNIX, SOCK_STREAM, 0 );
	if ( fd == INVALID_SOCKET ) {
		LIMEN_MSG_ERROR("Socket: cannot create socket: WSA error {} (AF_UNIX needs Windows 10 1803+)", ::WSAGetLastError());
		::WSACleanup();
		server.wsaStarted = false;
		return false;
	}
	unsigned long nonBlocking = 1;
	::ioctlsocket( fd, FIONBIO, &nonBlocking ); // no SOCK_NONBLOCK on winsock

	// winsock's AF_UNIX bind expects UTF-16 inside sun_path (a POSIX byte path would bind to garbage);
	// mingw's sockaddr_un varies, so the address is declared locally with room for a wide path
	struct {
		unsigned short sun_family;
		wchar_t sun_path[512];
	} address;
	address.sun_family = AF_UNIX;
	if ( resolved.size() + 1 > sizeof(address.sun_path) / sizeof( wchar_t ) ) {
		LIMEN_MSG_ERROR("Socket: path too long: {}", resolved);
		::closesocket( fd );
		::WSACleanup();
		server.wsaStarted = false;
		return false;
	}
	int wideChars = ::MultiByteToWideChar( CP_UTF8, 0, resolved.c_str(), -1, address.sun_path, 512 ); // -1: NUL-terminated input; the NUL is counted into the output
	if ( wideChars <= 0 ) {
		LIMEN_MSG_ERROR("Socket: cannot convert path to UTF-16: {}", resolved);
		::closesocket( fd );
		::WSACleanup();
		server.wsaStarted = false;
		return false;
	}
	int addressLength = (int)( sizeof( address.sun_family ) + (size_t)wideChars * sizeof( wchar_t ) ); // addrlen counts wide bytes, terminator included
	::_unlink( resolved.c_str() ); // stale socket files can survive a crashed process; windows auto-deletes on last close anyway, so this is cheap insurance
	if ( ::bind( fd, (SOCKADDR*)&address, addressLength ) == SOCKET_ERROR || ::listen( fd, (int)maxClients ) == SOCKET_ERROR ) {
		LIMEN_MSG_ERROR("Socket: cannot bind {}: WSA error {}", resolved, ::WSAGetLastError() );
		::closesocket( fd );
		::WSACleanup();
		server.wsaStarted = false;
		return false;
	}
	server.fd = fd;
	server.path = resolved;
	return true;
}

void limen::io::socket::stop() {
	for ( auto& client : server.clients ) closeClient( client );
	server.clients.clear();
	if ( server.fd != INVALID_SOCKET ) {
		::closesocket( server.fd );
		server.fd = INVALID_SOCKET;
	}
	if ( !server.path.empty() ) {
		::_unlink( server.path.c_str() ); // usually already gone via the last-close auto-delete; harmless
		server.path = "";
	}
	if ( server.wsaStarted ) {
		::WSACleanup();
		server.wsaStarted = false;
	}
}

bool limen::io::socket::listening() {
	return server.fd != INVALID_SOCKET;
}

const limen::stl::string& limen::io::socket::getPath() {
	return server.path;
}

void limen::io::socket::poll() {
	if ( server.fd == INVALID_SOCKET ) return;
	acceptClients();

	for ( size_t i = 0; i < server.clients.size(); ++i ) {
		Client& client = server.clients[ i ];
		if ( client.fd == INVALID_SOCKET ) continue;
		if ( !flushClient( client ) ) { closeClient( client ); continue; }

		if ( !readable( client.fd ) ) continue; // WSAPoll keeps the recv loop from spinning on idle clients
		bool drop = false;
		char buffer[4096];
		for ( ;; ) {
			int n = ::recv( client.fd, buffer, sizeof(buffer), 0 );
			if ( n > 0 ) {
				client.inbound.append( buffer, (size_t)n );
				limen::stl::string::size_type newline;
				while ( ( newline = client.inbound.find( '\n' ) ) != limen::stl::string::npos ) {
					limen::stl::string line = client.inbound.substr( 0, newline );
					client.inbound.erase( 0, newline + 1 );
					if ( !line.empty() && line.back() == '\r' ) line.pop_back(); // windows insistence on \r
					if ( line.empty() ) continue;
					if ( onLine ) onLine( i, line );
				}
				if ( client.inbound.size() > maxLineBytes ) {
					drop = true;
					break;
				}
				if ( (size_t)n < sizeof(buffer) ) break;
			} else if ( n == 0 ) {
				closeClient( client );
				break;
			} else if ( ::WSAGetLastError() == WSAEWOULDBLOCK ) break;
			else { // WSAECONNRESET / WSAENOTCONN / anything else: the peer is gone
				drop = true;
				break;
			}
		}
		if ( drop ) {
			if ( onDisconnect ) onDisconnect( i ); // session may still send() a parting reply
			closeClient( client );
		}
	}
}

bool limen::io::socket::send( size_t index, const limen::stl::string& text ) {
	if ( index >= server.clients.size() ) return false;
	Client& client = server.clients[ index ];
	if ( client.fd == INVALID_SOCKET ) return false;
	client.outbound += text;
	if ( !flushClient( client ) ) closeClient( client );
	return true;
}

void limen::io::socket::broadcast( const limen::stl::string& text ) {
	for ( size_t i = 0; i < server.clients.size(); ++i ) if ( server.clients[ i ].fd != INVALID_SOCKET ) send( i, text );
}

#endif
