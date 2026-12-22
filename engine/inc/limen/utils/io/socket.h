#pragma once

#include <limen/config.h>
#include <limen/utils/memory/string.h>

#include <functional>

namespace limen {
	namespace io {
		namespace socket {
			// generic non-blocking AF_UNIX line server; one newline-terminated line in per client

			// windows: winsock2 AF_UNIX (needs Windows 10 1803+); same behavior, see socket.cpp
			inline constexpr size_t maxClients = 8;
			inline constexpr size_t maxLineBytes = 64 * 1024;

			// fired from poll() per complete inbound line (stable client slot + content)
			typedef std::function<void(size_t, const limen::stl::string&)> line_handler_t;
			// fired right before a client gets dropped (oversized line / broken read); the slot is still send()able
			typedef std::function<void(size_t)> disconnect_handler_t;

			extern LIMEN_API line_handler_t onLine;
			extern LIMEN_API disconnect_handler_t onDisconnect;

			bool LIMEN_API start( const limen::stl::string& path = "" ); // empty -> "engine.sock" (relative paths resolve against the CWD)
			void LIMEN_API stop(); // closes every client, unlinks the path
			bool LIMEN_API listening();
			const limen::stl::string& LIMEN_API getPath();
			void LIMEN_API poll(); // accept, flush short-writes, frame inbound lines into onLine
			bool LIMEN_API send( size_t client, const limen::stl::string& text ); // append + best-effort flush; false when the slot is dead
			void LIMEN_API broadcast( const limen::stl::string& text ); // send to every live client
		}
	}
}
