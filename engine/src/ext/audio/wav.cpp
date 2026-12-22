#include <limen/config.h>
#if LIMEN_USE_WAV
#if LIMEN_USE_OPENAL
#include <limen/ext/openal/openal.h>
#endif

#if LIMEN_USE_AICA
#include <limen/ext/aica/aica.h>
#endif

#include <limen/ext/audio/wav.h>
#include <limen/utils/memory/pool.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>
#include <limen/utils/io/vfs.h>
#include <cstdio>
#include <cstring>

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

namespace {
	struct DrWavVfsContext {
		drwav wav;
		pod::File file;

		~DrWavVfsContext() {
			if ( file ) file.close( file.handle );
		}
	};

	namespace funs {
		size_t read( void* pUserData, void* pBufferOut, size_t bytesToRead ) {
			DrWavVfsContext* ctx = (DrWavVfsContext*)pUserData;
			if ( !ctx->file ) return 0;
			return ctx->file.read(ctx->file.handle, pBufferOut, bytesToRead);
		}

		drwav_bool32 seek( void* pUserData, int offset, drwav_seek_origin origin ) {
			DrWavVfsContext* ctx = (DrWavVfsContext*)pUserData;
			if ( !ctx->file ) return 0;

			int whence = SEEK_SET;
			if ( origin == DRWAV_SEEK_CUR ) whence = SEEK_CUR;
			else if ( origin == DRWAV_SEEK_END ) whence = SEEK_END;

			if ( ctx->file.seek(ctx->file.handle, offset, whence) ) return 1;
			return 0;
		}

		drwav_bool32 tell( void* pUserData, long long int* pCursor ) {
			DrWavVfsContext* ctx = (DrWavVfsContext*)pUserData;
			if ( !ctx->file ) return 0;
			if ( pCursor ) *pCursor = (long long int)ctx->file.tell(ctx->file.handle);
			return 1;
		}

		int fill_buffer( void* user_data, uint8_t* buffer, int req_bytes ) {
			limen::audio::Source* source = (limen::audio::Source*)user_data;
			limen::audio::Clip* clip = source->clip;
			DrWavVfsContext* ctx = (DrWavVfsContext*)source->streamState.handle;
			drwav* wav = &ctx->wav;

			size_t frameSize = wav->channels * sizeof(int16_t);
			drwav_uint64 framesToRead = req_bytes / frameSize;
			drwav_uint64 totalFramesRead = 0;
			int16_t* bufferPtr = (int16_t*)buffer;

			int zeroFrameReads = 0;

			while ( totalFramesRead < framesToRead ) {
				drwav_uint64 framesRead = drwav_read_pcm_frames_s16(wav, framesToRead - totalFramesRead, bufferPtr);

				totalFramesRead += framesRead;
				bufferPtr += (framesRead * wav->channels);

				if ( framesRead == 0 ) {
					zeroFrameReads++;
					if ( zeroFrameReads > 3 ) {
						LIMEN_MSG_WARNING("WAV: Stream break forced to prevent infinite loop on: {}", clip->filename);
						break;
					}

					if ( !source->info.pending.empty() ) {
						limen::stl::string nextFile = source->info.pending.front();
						source->info.pending.erase(source->info.pending.begin());

						drwav_uninit(wav);

						if ( ctx->file ) ctx->file.close(ctx->file.handle);
						ctx->file = limen::vfs::open( nextFile );

						if ( !drwav_init(wav, funs::read, funs::seek, funs::tell, ctx, nullptr) ) {
							LIMEN_MSG_ERROR("Transition failed! Could not open: {}", nextFile);
							break;
						}

						clip->filename = nextFile;
						clip->info.size = wav->totalPCMFrameCount * wav->channels * sizeof(int16_t);
						clip->info.duration = (double)wav->totalPCMFrameCount / wav->sampleRate;

						source->info.elapsed = 0.0f;
						source->info.timer.reset();
						source->info.timer.start();
					} else if ( source->settings.loop ) {
						drwav_seek_to_pcm_frame(wav, clip->info.loop.has ? clip->info.loop.start : 0);
					} else {
						break;
					}
				} else {
					zeroFrameReads = 0;
				}
			}

			int totalBytes = (int)(totalFramesRead * frameSize);

		#if LIMEN_USE_AICA
			int alignedBytes = (totalBytes + 31) & ~31;
			if ( alignedBytes > req_bytes ) alignedBytes = req_bytes;
			if ( alignedBytes > totalBytes ) {
				std::memset(buffer + totalBytes, 0, alignedBytes - totalBytes);
				totalBytes = alignedBytes;
			}
		#endif

			return totalBytes;
		}

		bool decode( drwav* wav, pod::PCM& pcm ) {
			pcm.channels = wav->channels;
			pcm.sampleRate = wav->sampleRate;
			pcm.samples.resize(wav->totalPCMFrameCount * wav->channels);

			drwav_read_pcm_frames_s16(wav, wav->totalPCMFrameCount, pcm.samples.data());
			return true;
		}
	}

	// default to 16-bit audio
	inline bool format( limen::audio::Clip& clip, int channels, int bitDepth ) {
		if (channels == 1) clip.info.format = AL_FORMAT_MONO16;
		else if (channels == 2) clip.info.format = AL_FORMAT_STEREO16;
		else {
			LIMEN_MSG_ERROR("WAV: unrecognized format: {} channels", channels);
			return false;
		}
		return true;
	}
}

namespace {
	// where a wave loops: its sampler chunk's first loop, else its first cue point to its end (as Valve's tools mark a loop)
	void loopOf( drwav* wav, bool& has, uint32_t& start, uint32_t& end ) {
		has = false; start = 0; end = (uint32_t) wav->totalPCMFrameCount;
		for ( drwav_uint32 i = 0; i < wav->metadataCount; ++i ) {
			if ( wav->pMetadata[i].type != drwav_metadata_type_smpl ) continue;
			const drwav_smpl& smpl = wav->pMetadata[i].data.smpl;
			if ( smpl.sampleLoopCount > 0 && smpl.pLoops != nullptr ) {
				has = true;
				start = smpl.pLoops[0].firstSampleOffset;
				end = smpl.pLoops[0].lastSampleOffset;
				if ( end == 0 ) end = (uint32_t) wav->totalPCMFrameCount;
			}
			break;
		}
		for ( drwav_uint32 i = 0; i < wav->metadataCount && !has; ++i ) {
			if ( wav->pMetadata[i].type != drwav_metadata_type_cue ) continue;
			const drwav_cue& cue = wav->pMetadata[i].data.cue;
			if ( cue.cuePointCount == 0 || !cue.pCuePoints || cue.pCuePoints[0].sampleOffset >= wav->totalPCMFrameCount ) continue;
			has = true;
			start = cue.pCuePoints[0].sampleOffset;
			end = (uint32_t) wav->totalPCMFrameCount;
		}
	}
}

void ext::wav::load( limen::audio::Clip& clip ) {
	DrWavVfsContext* ctx = new DrWavVfsContext();
	ctx->file = limen::vfs::open(clip.filename);
	if ( !ctx->file ) {
		LIMEN_MSG_ERROR("WAV: failed to open file: {}", clip.filename);
		delete ctx;
		return;
	}

	if ( !drwav_init_with_metadata(&ctx->wav, funs::read, funs::seek, funs::tell, ctx, 0, nullptr) ) { // (its chunks past the samples too: where it loops)
		LIMEN_MSG_ERROR("Could not open WAV file: {}", clip.filename);
		delete ctx;
		return;
	}

	drwav* wav = &ctx->wav;
	clip.info.channels = wav->channels;
	clip.info.bitDepth = 16; // wav->bitsPerSample;
	clip.info.size = wav->totalPCMFrameCount * wav->channels * sizeof(uint16_t); // (wav->bitsPerSample / 8);
	clip.info.frequency = wav->sampleRate;
	clip.info.duration = (double) wav->totalPCMFrameCount / wav->sampleRate;
	::loopOf( wav, clip.info.loop.has, clip.info.loop.start, clip.info.loop.end );

	if ( !format( clip, wav->channels, wav->bitsPerSample ) ) {
		drwav_uninit(wav); delete ctx;
		return;
	}

	LIMEN_MSG_DEBUG_IN(Audio, "filename={}, streamed={}", clip.filename, clip.streamed);
	if ( !clip.streamed ) {
		pod::PCM pcm;
		if ( funs::decode( &ctx->wav, pcm ) ) {
			clip.alBuffer.buffer(clip.info.format, pcm.samples.data(), (ALsizei)(pcm.samples.size() * sizeof(int16_t)), clip.info.frequency);
			if ( clip.info.loop.has ) {
				ALint loopPoints[2] = { (ALint) clip.info.loop.start, (ALint) clip.info.loop.end };
				clip.alBuffer.set( 0x2015 /* AL_LOOP_POINTS_SOFT */, loopPoints );
			}
		}
	}

	drwav_uninit(wav);
	delete ctx;
}

void ext::wav::open( limen::audio::Source& source ) {
	limen::audio::Clip* clip = source.clip;
	if ( !clip || !clip->streamed ) return;

	source.streamBuffers.initialize(source.settings.buffers);

	DrWavVfsContext* ctx = new DrWavVfsContext();
	ctx->file = limen::vfs::open(clip->filename);
	if ( !ctx->file ) {
		LIMEN_MSG_ERROR("WAV: failed to open file: {}", clip->filename);
		delete ctx;
		return;
	}

	if ( !drwav_init(&ctx->wav, funs::read, funs::seek, funs::tell, ctx, nullptr) ) {
		LIMEN_MSG_ERROR("WAV: failed to open file: {}", clip->filename);
		delete ctx; return;
	}

	source.streamState.handle = (void*) ctx;

#if LIMEN_USE_AICA
	source.streamBuffers.set( AL_STREAM_FILL_CALLBACK, (ALint*)(funs::fill_buffer) );
	source.streamBuffers.set( AL_STREAM_USER_DATA, (ALint*)(&source) );
	source.alSource.set(AL_BUFFER, (ALint)(source.streamBuffers.getIndex(0)));
	source.streamBuffers.buffer( clip->info.format, NULL, 0, clip->info.frequency );
#else
	uint8_t buffer[limen::audio::bufferSize];
	uint8_t queuedBuffers = 0;

	for ( ; queuedBuffers < source.settings.buffers; ++queuedBuffers ) {
		int totalRead = funs::fill_buffer(&source, buffer, limen::audio::bufferSize);
		if ( totalRead == 0 ) break;

		ext::al::Buffer::buffer( source.streamBuffers.getIndex(queuedBuffers), clip->info.format, buffer, totalRead, clip->info.frequency);
	}
	source.alSource.queue( queuedBuffers, &source.streamBuffers.getIndex(0) );

	if ( queuedBuffers >= source.settings.buffers ) {
		source.settings.loopMode = 1;
		source.alSource.set(AL_LOOPING, AL_FALSE);
	}
#endif
}

void ext::wav::update( limen::audio::Source& source ) {
	limen::audio::Clip* clip = source.clip;
	if ( !clip || !clip->streamed || !source.streamState.handle ) return;

#if LIMEN_USE_AICA
	source.streamBuffers.poll();
#else
	DrWavVfsContext* ctx = (DrWavVfsContext*) source.streamState.handle;
	ALint state, processed, queued;

	source.alSource.get(AL_SOURCE_STATE, state);
	source.alSource.get(AL_BUFFERS_PROCESSED, processed);
	source.alSource.get(AL_BUFFERS_QUEUED, queued);

	bool hasData = (ctx->file.tell(ctx->file.handle) < clip->info.size) || !source.info.pending.empty() || source.settings.loop;

	auto fillAndQueueBuffer = [&](ALuint index) -> bool {
		uint8_t buffer[limen::audio::bufferSize];
		int totalRead = funs::fill_buffer(&source, buffer, limen::audio::bufferSize);

		if ( totalRead > 0 ) {
			ext::al::Buffer::buffer(index, clip->info.format, buffer, totalRead, clip->info.frequency);
			source.alSource.queue( 1, &index );
			return true;
		}
		return false;
	};

	if ( queued == 0 ) {
		if ( hasData ) {
			for ( int i = 0; i < source.settings.buffers; ++i ) {
				if ( !fillAndQueueBuffer(source.streamBuffers.getIndex(i)) ) break;
			}
		}
	} else {
		while ( processed > 0 ) {
			ALuint index;
			source.alSource.unqueue( 1, &index );
			processed--;

			bool hasData = (ctx->file.tell(ctx->file.handle) < clip->info.size) || !source.info.pending.empty() || source.settings.loop;

			if ( hasData ) fillAndQueueBuffer(index);
		}
	}

	source.alSource.get(AL_SOURCE_STATE, state);
	source.alSource.get(AL_BUFFERS_QUEUED, queued);

	if ( state != AL_PLAYING && queued > 0 ) {
		source.alSource.play();
	}
#endif
}

void ext::wav::close( limen::audio::Clip& clip ) {
	// ...
}

void ext::wav::close(limen::audio::Source& source) {
	if ( !source.clip || !source.clip->streamed ) return;

#if !LIMEN_USE_AICA
	ALint queued;
	source.alSource.get(AL_BUFFERS_QUEUED, queued);
	while ( queued-- ) {
		ALuint buffer;
		source.alSource.unqueue( 1, &buffer );
	}
#endif

	source.streamBuffers.destroy();

	if ( source.streamState.handle ) {
		DrWavVfsContext* ctx = (DrWavVfsContext*)source.streamState.handle;
		drwav_uninit(&ctx->wav);
		delete ctx;
		source.streamState.handle = nullptr;
	}
}

bool ext::wav::decode( const limen::stl::string& filename, pod::PCM& outPcm ) {
	DrWavVfsContext ctx;
	ctx.file = limen::vfs::open(filename);
	if ( !ctx.file ) {
		LIMEN_MSG_ERROR("WAV Decoder: Failed to open file: {}", filename);
		return false;
	}

	if ( !drwav_init_with_metadata(&ctx.wav, funs::read, funs::seek, funs::tell, &ctx, 0, nullptr) ) {
		LIMEN_MSG_ERROR("WAV Decoder: Failed to initialize decoder on: {}", filename);
		return false;
	}

	::loopOf( &ctx.wav, outPcm.loop.has, outPcm.loop.start, outPcm.loop.end );
	bool result = funs::decode(&ctx.wav, outPcm);
	drwav_uninit(&ctx.wav);
	return result;
}

#if LIMEN_USE_WAV_ENCODER
limen::stl::vector<uint8_t> ext::wav::encode( const pod::PCM& pcm ) {
	limen::stl::vector<uint8_t> output;

	struct WAVHeader {
		char riff[4] = {'R', 'I', 'F', 'F'};
		uint32_t overallSize;
		char wave[4] = {'W', 'A', 'V', 'E'};
		char fmt_chunk_marker[4] = {'f', 'm', 't', ' '};
		uint32_t length_of_fmt = 16;
		uint16_t format_type = 1;
		uint16_t channels;
		uint32_t sample_rate;
		uint32_t byterate;
		uint16_t block_align;
		uint16_t bits_per_sample = 16;
		char data_chunk_header[4] = {'d', 'a', 't', 'a'};
		uint32_t data_size;
	};

	WAVHeader header;
	header.channels = pcm.channels;
	header.sample_rate = pcm.sampleRate;
	header.byterate = pcm.sampleRate * pcm.channels * sizeof(int16_t);
	header.block_align = pcm.channels * sizeof(int16_t);
	header.data_size = (uint32_t)(pcm.samples.size() * sizeof(int16_t));
	header.overallSize = sizeof(WAVHeader) - 8 + header.data_size;

	limen::stl::writer writer(output);
	writer.write(header);
	writer.write(pcm.samples.data(), pcm.samples.size());

	return output;
}
#endif
#endif