#include <limen/config.h>
#if LIMEN_USE_MP3
#if LIMEN_USE_OPENAL
#include <limen/ext/openal/openal.h>
#endif

#if LIMEN_USE_AICA
#include <limen/ext/aica/aica.h>
#endif

#include <limen/ext/audio/mp3.h>
#include <limen/utils/io/vfs.h>
#include <cstdio>
#include <cstring>

#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

// as ext::wav, by dr_mp3: the file through the VFS, 16-bit samples, streamed a buffer at a time or decoded whole
namespace {
	struct DrMp3VfsContext {
		drmp3 mp3;
		pod::File file;
		bool opened = false;

		~DrMp3VfsContext() {
			if ( opened ) drmp3_uninit( &mp3 );
			if ( file ) file.close( file.handle );
		}
	};

	namespace funs {
		size_t read( void* user, void* out, size_t bytes ) {
			auto* ctx = (DrMp3VfsContext*) user;
			return ctx->file ? ctx->file.read( ctx->file.handle, out, bytes ) : 0;
		}
		drmp3_bool32 seek( void* user, int offset, drmp3_seek_origin origin ) {
			auto* ctx = (DrMp3VfsContext*) user;
			if ( !ctx->file ) return 0;
			const int whence = origin == DRMP3_SEEK_CUR ? SEEK_CUR : origin == DRMP3_SEEK_END ? SEEK_END : SEEK_SET;
			return ctx->file.seek( ctx->file.handle, offset, whence ) ? 1 : 0;
		}
		drmp3_bool32 tell( void* user, drmp3_int64* cursor ) {
			auto* ctx = (DrMp3VfsContext*) user;
			if ( !ctx->file ) return 0;
			if ( cursor ) *cursor = (drmp3_int64) ctx->file.tell( ctx->file.handle );
			return 1;
		}
		// the file at `filename` opened into the context, false (and nothing held) if it cannot be read as MP3
		bool open( DrMp3VfsContext& ctx, const limen::stl::string& filename ) {
			if ( ctx.opened ) { drmp3_uninit( &ctx.mp3 ); ctx.opened = false; }
			if ( ctx.file ) ctx.file.close( ctx.file.handle );
			ctx.file = limen::vfs::open( filename );
			if ( !ctx.file ) return false;
			ctx.opened = drmp3_init( &ctx.mp3, funs::read, funs::seek, funs::tell, nullptr, &ctx, nullptr ) != 0;
			return ctx.opened;
		}

		int fill_buffer( void* user_data, uint8_t* buffer, int req_bytes ) {
			auto* source = (limen::audio::Source*) user_data;
			limen::audio::Clip* clip = source->clip;
			auto* ctx = (DrMp3VfsContext*) source->streamState.handle;
			drmp3* mp3 = &ctx->mp3;

			const size_t frameSize = mp3->channels * sizeof(int16_t);
			const drmp3_uint64 framesToRead = req_bytes / frameSize;
			drmp3_uint64 totalFramesRead = 0;
			auto* at = (int16_t*) buffer;
			int zeroFrameReads = 0;
			while ( totalFramesRead < framesToRead ) {
				const drmp3_uint64 framesRead = drmp3_read_pcm_frames_s16( mp3, framesToRead - totalFramesRead, at );
				totalFramesRead += framesRead;
				at += framesRead * mp3->channels;
				if ( framesRead != 0 ) { zeroFrameReads = 0; continue; }
				if ( ++zeroFrameReads > 3 ) {
					LIMEN_MSG_WARNING( "MP3: stream break forced to prevent an endless loop on: {}", clip->filename );
					break;
				}
				if ( !source->info.pending.empty() ) {
					const limen::stl::string next = source->info.pending.front();
					source->info.pending.erase( source->info.pending.begin() );
					if ( !funs::open( *ctx, next ) ) { LIMEN_MSG_ERROR( "MP3: transition failed, could not open: {}", next ); break; }
					mp3 = &ctx->mp3;
					const drmp3_uint64 frames = drmp3_get_pcm_frame_count( mp3 );
					clip->filename = next;
					clip->info.size = frames * mp3->channels * sizeof(int16_t);
					clip->info.duration = (double) frames / mp3->sampleRate;
					source->info.elapsed = 0.0f;
					source->info.timer.reset();
					source->info.timer.start();
				} else if ( source->settings.loop ) {
					drmp3_seek_to_pcm_frame( mp3, 0 );
				} else break;
			}

			int totalBytes = (int) ( totalFramesRead * frameSize );
		#if LIMEN_USE_AICA
			int alignedBytes = ( totalBytes + 31 ) & ~31;
			if ( alignedBytes > req_bytes ) alignedBytes = req_bytes;
			if ( alignedBytes > totalBytes ) {
				std::memset( buffer + totalBytes, 0, alignedBytes - totalBytes );
				totalBytes = alignedBytes;
			}
		#endif
			return totalBytes;
		}

		bool decode( drmp3* mp3, pod::PCM& pcm ) {
			const drmp3_uint64 frames = drmp3_get_pcm_frame_count( mp3 );
			pcm.channels = mp3->channels;
			pcm.sampleRate = mp3->sampleRate;
			pcm.samples.resize( frames * mp3->channels );
			const drmp3_uint64 read = drmp3_read_pcm_frames_s16( mp3, frames, pcm.samples.data() );
			pcm.samples.resize( read * mp3->channels );
			return read > 0;
		}
	}

	inline bool format( limen::audio::Clip& clip, int channels ) {
		if ( channels == 1 ) clip.info.format = AL_FORMAT_MONO16;
		else if ( channels == 2 ) clip.info.format = AL_FORMAT_STEREO16;
		else {
			LIMEN_MSG_ERROR( "MP3: unrecognized format: {} channels", channels );
			return false;
		}
		return true;
	}
}

void ext::mp3::load( limen::audio::Clip& clip ) {
	DrMp3VfsContext ctx;
	if ( !funs::open( ctx, clip.filename ) ) {
		LIMEN_MSG_ERROR( "MP3: could not open: {}", clip.filename );
		return;
	}
	drmp3* mp3 = &ctx.mp3;
	const drmp3_uint64 frames = drmp3_get_pcm_frame_count( mp3 );
	clip.info.channels = mp3->channels;
	clip.info.bitDepth = 16;
	clip.info.size = frames * mp3->channels * sizeof(int16_t);
	clip.info.frequency = mp3->sampleRate;
	clip.info.duration = mp3->sampleRate ? (double) frames / mp3->sampleRate : 0.0;
	clip.info.loop.has = false; // (an MP3 names no loop: Source's music plays once or is told to loop)
	if ( !format( clip, mp3->channels ) ) return;

	LIMEN_MSG_DEBUG_IN( Audio, "filename={}, streamed={}", clip.filename, clip.streamed );
	if ( !clip.streamed ) {
		pod::PCM pcm;
		if ( funs::decode( mp3, pcm ) ) clip.alBuffer.buffer( clip.info.format, pcm.samples.data(), (ALsizei)( pcm.samples.size() * sizeof(int16_t) ), clip.info.frequency );
	}
}

void ext::mp3::open( limen::audio::Source& source ) {
	limen::audio::Clip* clip = source.clip;
	if ( !clip || !clip->streamed ) return;

	source.streamBuffers.initialize( source.settings.buffers );
	auto* ctx = new DrMp3VfsContext();
	if ( !funs::open( *ctx, clip->filename ) ) {
		LIMEN_MSG_ERROR( "MP3: failed to open: {}", clip->filename );
		delete ctx;
		return;
	}
	source.streamState.handle = (void*) ctx;

#if LIMEN_USE_AICA
	source.streamBuffers.set( AL_STREAM_FILL_CALLBACK, (ALint*)( funs::fill_buffer ) );
	source.streamBuffers.set( AL_STREAM_USER_DATA, (ALint*)( &source ) );
	source.alSource.set( AL_BUFFER, (ALint)( source.streamBuffers.getIndex( 0 ) ) );
	source.streamBuffers.buffer( clip->info.format, NULL, 0, clip->info.frequency );
#else
	uint8_t buffer[limen::audio::bufferSize];
	uint8_t queuedBuffers = 0;
	for ( ; queuedBuffers < source.settings.buffers; ++queuedBuffers ) {
		const int totalRead = funs::fill_buffer( &source, buffer, limen::audio::bufferSize );
		if ( totalRead == 0 ) break;
		ext::al::Buffer::buffer( source.streamBuffers.getIndex( queuedBuffers ), clip->info.format, buffer, totalRead, clip->info.frequency );
	}
	source.alSource.queue( queuedBuffers, &source.streamBuffers.getIndex( 0 ) );
	if ( queuedBuffers >= source.settings.buffers ) {
		source.settings.loopMode = 1;
		source.alSource.set( AL_LOOPING, AL_FALSE );
	}
#endif
}

void ext::mp3::update( limen::audio::Source& source ) {
	limen::audio::Clip* clip = source.clip;
	if ( !clip || !clip->streamed || !source.streamState.handle ) return;

#if LIMEN_USE_AICA
	source.streamBuffers.poll();
#else
	ALint state, processed, queued;
	source.alSource.get( AL_SOURCE_STATE, state );
	source.alSource.get( AL_BUFFERS_PROCESSED, processed );
	source.alSource.get( AL_BUFFERS_QUEUED, queued );

	// (a buffer that fills with nothing is the end: what is left is what fill_buffer finds, the pending clips and a loop its own)
	auto fillAndQueueBuffer = [&]( ALuint index ) -> bool {
		uint8_t buffer[limen::audio::bufferSize];
		const int totalRead = funs::fill_buffer( &source, buffer, limen::audio::bufferSize );
		if ( totalRead <= 0 ) return false;
		ext::al::Buffer::buffer( index, clip->info.format, buffer, totalRead, clip->info.frequency );
		source.alSource.queue( 1, &index );
		return true;
	};

	if ( queued == 0 ) {
		for ( int i = 0; i < source.settings.buffers; ++i ) if ( !fillAndQueueBuffer( source.streamBuffers.getIndex( i ) ) ) break;
	} else {
		while ( processed > 0 ) {
			ALuint index;
			source.alSource.unqueue( 1, &index );
			--processed;
			fillAndQueueBuffer( index );
		}
	}

	source.alSource.get( AL_SOURCE_STATE, state );
	source.alSource.get( AL_BUFFERS_QUEUED, queued );
	if ( state != AL_PLAYING && queued > 0 ) source.alSource.play();
#endif
}

void ext::mp3::close( limen::audio::Clip& ) {}

void ext::mp3::close( limen::audio::Source& source ) {
	if ( !source.clip || !source.clip->streamed ) return;
#if !LIMEN_USE_AICA
	ALint queued;
	source.alSource.get( AL_BUFFERS_QUEUED, queued );
	while ( queued-- ) {
		ALuint buffer;
		source.alSource.unqueue( 1, &buffer );
	}
#endif
	source.streamBuffers.destroy();
	if ( source.streamState.handle ) {
		delete (DrMp3VfsContext*) source.streamState.handle;
		source.streamState.handle = nullptr;
	}
}

bool ext::mp3::decode( const limen::stl::string& filename, pod::PCM& pcm ) {
	DrMp3VfsContext ctx;
	if ( !funs::open( ctx, filename ) ) {
		LIMEN_MSG_ERROR( "MP3 decoder: failed to open: {}", filename );
		return false;
	}
	return funs::decode( &ctx.mp3, pcm );
}
#endif
