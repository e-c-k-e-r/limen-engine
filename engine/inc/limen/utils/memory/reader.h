#pragma once

#include "vector.h"
#include "string.h"
#include "memcpy.h"

#include <cstdint>

namespace limen {
	namespace stl {
		// reads what limen::stl::writer wrote: values as their bytes (little-endian, as every target is), from a buffer or a pointer and a length
		// offsets are from the start of what it was given (a buffer's start, not `offset`); aligned: a value starts at a multiple of its
		// alignment from there, as an aligned writer put it
		// the variable-length forms (varint, zigzag, string, quantized) and fixed ones by name (u8 .. f64) fail softly: past the end they read
		// zeros, the rest reads nothing more, and ok() turns false
		// technically NOT a templated class, but it works with templates
		class LIMEN_API reader {
		private:
			const uint8_t* m_data = NULL;
			uint32_t m_offset = 0;
			uint32_t m_endOffset = 0;
			bool m_zeroCopy = true; // if true, returns a pointer to the original buffer in memory
			bool m_aligned = false;
			bool m_failed = false;

			inline void align( size_t alignment ) {
				if ( !m_aligned ) return;
				const uint32_t misaligned = m_offset % alignment;
				if ( misaligned != 0 ) m_offset += ( alignment - misaligned );
			}
			inline bool take( size_t length ) {
				if ( m_failed || remaining() < length ) { m_failed = true; m_offset = m_endOffset; return false; }
				return true;
			}
		public:
			reader() = default;
			reader( const uint8_t* data, size_t length, bool zeroCopy = true, bool aligned = false );
			explicit reader( const limen::stl::vector<uint8_t>& buffer );
			reader( const limen::stl::vector<uint8_t>& buffer, uint32_t offset, uint32_t length, bool zeroCopy = true, bool aligned = false );

			inline bool eof() const { return m_offset >= m_endOffset; }
			inline uint32_t offset() const { return m_offset; }
			inline uint32_t remaining() const { return m_offset < m_endOffset ? m_endOffset - m_offset : 0; }
			inline void skip( size_t bytes ) { if ( take( bytes ) ) m_offset += bytes; } // (past the end: as a read past it)
			// on to the next multiple of `alignment` from its start, aligned or not (as limen::stl::writer's pad)
			inline void pad( size_t alignment ) {
				const uint32_t misaligned = m_offset % alignment;
				if ( misaligned != 0 ) skip( alignment - misaligned );
			}
			// false once a read went past the end
			inline bool ok() const { return !m_failed; }

			template<typename T>
			void read( T* copy, size_t elements = 1 ) {
				size_t readSize = sizeof(T) * elements;
				align( alignof(T) );

				if ( m_offset + readSize > m_endOffset ) { m_failed = true; return; }
				limen::stl::memcpy(copy, m_data + m_offset, readSize);
				m_offset += readSize;
			}

			template<typename T>
			const T* read( size_t readSize = sizeof(T) ) {
				align( alignof(T) );

				if ( m_offset + readSize > m_endOffset ) { m_failed = true; return nullptr; }
				if ( !m_zeroCopy ) {
					static thread_local T copy;
					memset(&copy, 0, sizeof(T));
					size_t copySize = std::min(sizeof(T), readSize);
					limen::stl::memcpy(&copy, m_data + m_offset, copySize);
					m_offset += readSize;
					return &copy;
				}

				const T* ptr = (const T*)(m_data + m_offset);
				m_offset += readSize;
				return ptr;
			}

			template<typename T>
			bool read( size_t count, limen::stl::vector<T>& outArray ) {
				align( alignof(T) );

				size_t bytes = count * sizeof(T);
				if ( m_offset + bytes > m_endOffset ) {
					bytes = remaining();
					count = bytes / sizeof(T);
					if (count == 0) { m_failed = true; return false; }
					bytes = count * sizeof(T);
				}

				if ( !m_zeroCopy ) {
					outArray.resize(count);
					limen::stl::memcpy(outArray.data(), m_data + m_offset, bytes);
				} else {
					outArray.assign(
						(const T*)(m_data + m_offset),
						(const T*)(m_data + m_offset + bytes)
					);
				}
				m_offset += bytes;
				return true;
			}

			template<typename T>
			const T* peek() const {
				uint32_t alignedOffset = m_offset;
				uint32_t misaligned = alignedOffset % alignof(T);
				if ( misaligned != 0 ) alignedOffset += ( alignof(T) - misaligned );

				if ( alignedOffset + sizeof(T) > m_endOffset ) return nullptr;
				return (const T*)(m_data + alignedOffset);
			}

		// to-do: #if C++ >= 20 or something
		/*
			template<typename T>
			std::span<const T> view( size_t count ) {
				size_t bytes = count * sizeof(T);
				if (m_offset + bytes > m_endOffset) return {};
				std::span<const T> view((const T*)(m_data + m_offset), count);
				m_offset += bytes;
				return view;
			}
		*/

			// by name, as limen::stl::writer writes them
			uint8_t u8() { uint8_t v = 0; fixed( v ); return v; }
			uint16_t u16() { uint16_t v = 0; fixed( v ); return v; }
			uint32_t u32() { uint32_t v = 0; fixed( v ); return v; }
			uint64_t u64() { uint64_t v = 0; fixed( v ); return v; }
			float f32() { float v = 0; fixed( v ); return v; }
			double f64() { double v = 0; fixed( v ); return v; }
			uint64_t varint();
			int64_t zigzag();
			limen::stl::string string();
			bool bytes( void* data, size_t length );
			float quantized( float step ) { return (float) zigzag() * step; }
			// the next `length` bytes as a reader of their own (offsets from their start), gone past here whatever is read of them
			reader window( size_t length );

		private:
			template<typename T> void fixed( T& value ) {
				align( alignof(T) );
				if ( !take( sizeof(T) ) ) return;
				std::memcpy( &value, m_data + m_offset, sizeof(T) );
				m_offset += sizeof(T);
			}
		};
	}
}

template<> const char* LIMEN_API limen::stl::reader::read<char>( size_t readSize );
