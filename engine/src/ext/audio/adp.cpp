#if LIMEN_USE_ADP
#include <limen/config.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>
#include <limen/ext/audio/adp.h>
#include <limen/utils/io/vfs.h>
#if LIMEN_USE_OPENAL
#include <limen/ext/openal/openal.h>
#endif
#if LIMEN_USE_AICA
#include <limen/ext/aica/aica.h>
#endif

namespace {
	struct AdpHeader {
		char magic[4]; // "ADPF"
		uint32_t channels;
		uint32_t sampleRate;
		uint32_t totalSamples;
		uint32_t dataSize;
	};

	struct AdpState {
		int32_t predictor = 0;
		int32_t step = 127;
	};

	// after the data, where it loops (frames; older files lack it: they loop whole when asked to)
	struct AdpLoop {
		char tag[4]; // "LOOP"
		uint32_t start;
		uint32_t end;
	};
	// its loop's frames as bytes of its data (two frames a byte alone, a frame a byte as a pair)
	inline size_t bytesOf( uint32_t frames, uint32_t channels ) { return channels == 2 ? frames : frames / 2; }
	bool readLoop( pod::File& file, const AdpHeader& header, uint32_t& start, uint32_t& end ) {
		AdpLoop loop;
		bool found = file.seek( file.handle, (long) ( sizeof( AdpHeader ) + header.dataSize ), SEEK_SET ) && file.read( file.handle, &loop, sizeof( loop ) ) == sizeof( loop ) && std::strncmp( loop.tag, "LOOP", 4 ) == 0 && loop.start < loop.end && loop.end <= header.totalSamples;
		if ( found ) { start = loop.start; end = loop.end; }
		file.seek( file.handle, (long) sizeof( AdpHeader ), SEEK_SET );
		return found;
	}

	struct AdpVfsContext {
		AdpHeader header;
		pod::File file;
		size_t dataOffset = 0;
		size_t position = 0; // (bytes of its data read)
		size_t loopStart = 0, loopEnd = 0; // (bytes of its data: what is played again, from where to where)
		AdpState state[2];

		~AdpVfsContext() {
			if ( file ) file.close( file.handle );
		}
	};

	static const int32_t YAMAHA_SCALE[8] = { 230, 230, 230, 230, 307, 409, 512, 614 };

	inline int16_t decode_sample(uint8_t nibble, AdpState& state) {
		int32_t d = nibble & 7;

		int32_t diff = state.step >> 3;
		if ( d & 1 ) diff += state.step >> 2;
		if ( d & 2 ) diff += state.step >> 1;
		if ( d & 4 ) diff += state.step;

		if ( nibble & 8 ) {
			state.predictor -= diff;
		} else {
			state.predictor += diff;
		}

		if ( state.predictor > 32767 ) state.predictor = 32767;
		else if ( state.predictor < -32768 ) state.predictor = -32768;

		state.step = (state.step * YAMAHA_SCALE[d]) >> 8;
		if ( state.step < 127 ) state.step = 127;
		if ( state.step > 24576 ) state.step = 24576;

		return (int16_t)state.predictor;
	}

	int fill_buffer( void* user_data, uint8_t* buffer, int req_bytes ) {
		limen::audio::Source* source = (limen::audio::Source*)user_data;
		limen::audio::Clip* clip = source->clip;
		AdpVfsContext* ctx = (AdpVfsContext*)source->streamState.handle;

		// (what is read again, looped: its loop, or all of it; read to its data's end, not past it to its loop chunk)
		const bool looping = source->settings.loop && ctx->loopEnd > ctx->loopStart;
		const size_t end = looping ? ctx->loopEnd : ctx->header.dataSize;
	#if LIMEN_USE_AICA
		int bytesRead = 0;
		while ( bytesRead < req_bytes ) {
			if ( ctx->position >= end ) {
				if ( !looping ) break;
				ctx->file.seek(ctx->file.handle, (long) ( ctx->dataOffset + ctx->loopStart ), SEEK_SET);
				ctx->position = ctx->loopStart;
				continue;
			}
			size_t read = ctx->file.read(ctx->file.handle, buffer + bytesRead, std::min<size_t>( req_bytes - bytesRead, end - ctx->position ));
			if ( read == 0 ) break;
			ctx->position += read;
			bytesRead += read;
		}

		int alignedBytes = (bytesRead + 31) & ~31;
		if ( alignedBytes > req_bytes ) alignedBytes = req_bytes;
		if ( alignedBytes > bytesRead ) {
			std::memset(buffer + bytesRead, 0, alignedBytes - bytesRead);
			bytesRead = alignedBytes;
		}

		return bytesRead;
	#else
		int16_t* pcmOut = (int16_t*)buffer;
		int totalPcmSamplesNeeded = req_bytes / sizeof(int16_t);
		int totalSamplesRead = 0;

		int channels = ctx->header.channels;
		uint8_t adpByte;

		while ( totalSamplesRead < totalPcmSamplesNeeded ) {
			if ( ctx->position >= end ) {
				if ( !looping ) break;
				ctx->file.seek(ctx->file.handle, (long) ( ctx->dataOffset + ctx->loopStart ), SEEK_SET);
				ctx->position = ctx->loopStart;
				ctx->state[0] = {0, 127}; ctx->state[1] = {0, 127}; // (as the encoder began its loop)
				continue;
			}
			if ( ctx->file.read(ctx->file.handle, &adpByte, 1) != 1 ) break;
			++ctx->position;

			if ( channels == 1 ) {
				pcmOut[totalSamplesRead++] = decode_sample(adpByte & 0x0F, ctx->state[0]);
				if ( totalSamplesRead < totalPcmSamplesNeeded ) {
					pcmOut[totalSamplesRead++] = decode_sample((adpByte >> 4) & 0x0F, ctx->state[0]);
				}
			} else if ( channels == 2 ) {
				pcmOut[totalSamplesRead++] = decode_sample(adpByte & 0x0F, ctx->state[0]); // Left
				pcmOut[totalSamplesRead++] = decode_sample((adpByte >> 4) & 0x0F, ctx->state[1]); // Right
			}
		}
		return totalSamplesRead * sizeof(int16_t);
	#endif
	}

	bool decode( const AdpHeader& header, const limen::stl::vector<uint8_t>& rawAdp, pod::PCM& pcm ) {
		pcm.channels = header.channels;
		pcm.sampleRate = header.sampleRate;
		pcm.samples.resize(header.totalSamples * header.channels);

		AdpState decState[2] = { {0, 127}, {0, 127} };
		size_t sampleIdx = 0;

		limen::stl::reader reader(rawAdp, 0, rawAdp.size());
		const uint8_t* adpData = reader.read<uint8_t>(header.dataSize);
		if ( !adpData ) return false;

		if ( header.channels == 1 ) {
			for ( size_t i = 0; i < header.dataSize; ++i ) {
				pcm.samples[sampleIdx++] = decode_sample(adpData[i] & 0x0F, decState[0]);
				if ( sampleIdx < pcm.samples.size() ) {
					pcm.samples[sampleIdx++] = decode_sample((adpData[i] >> 4) & 0x0F, decState[0]);
				}
			}
		} else if ( header.channels == 2 ) {
			for ( size_t i = 0; i < header.dataSize; ++i ) {
				pcm.samples[sampleIdx++] = decode_sample(adpData[i] & 0x0F, decState[0]); // Left
				pcm.samples[sampleIdx++] = decode_sample((adpData[i] >> 4) & 0x0F, decState[1]); // Right
			}
		}
		return true;
	}
}

void ext::adp::load( limen::audio::Clip& clip ) {
	AdpVfsContext* ctx = new AdpVfsContext();
	ctx->file = limen::vfs::open(clip.filename);
	if ( !ctx->file ) {
		LIMEN_MSG_ERROR("ADP: Failed to open file: {}", clip.filename);
		delete ctx; return;
	}

	ctx->file.read(ctx->file.handle, &ctx->header, sizeof(AdpHeader));
	clip.info.channels = ctx->header.channels;
	clip.info.bitDepth = 4;
	clip.info.frequency = ctx->header.sampleRate;
	clip.info.size = ctx->header.dataSize;
	clip.info.duration = (double)ctx->header.totalSamples / ctx->header.sampleRate;
	clip.info.loop.start = 0;
	clip.info.loop.end = ctx->header.totalSamples;
	clip.info.loop.has = ::readLoop( ctx->file, ctx->header, clip.info.loop.start, clip.info.loop.end );


#if LIMEN_USE_AICA
	clip.info.format = (ctx->header.channels == 2) ? AL_FORMAT_STEREO_ADPCM_SEGA : AL_FORMAT_MONO_ADPCM_SEGA;
#else
	clip.info.format = (ctx->header.channels == 2) ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16;
#endif

	LIMEN_MSG_DEBUG_IN(Audio, "filename={}, streamed={}", clip.filename, clip.streamed);
	if ( !clip.streamed ) {
		limen::stl::vector<uint8_t> rawAdp(ctx->header.dataSize);
		ctx->file.read(ctx->file.handle, rawAdp.data(), ctx->header.dataSize);

	#if LIMEN_USE_AICA
		clip.alBuffer.buffer(clip.info.format, rawAdp.data(), (ALsizei)rawAdp.size(), clip.info.frequency);
	#else
		pod::PCM pcm;
		if ( ::decode(ctx->header, rawAdp, pcm) ) {
			clip.alBuffer.buffer(clip.info.format, pcm.samples.data(), (ALsizei)(pcm.samples.size() * sizeof(int16_t)), clip.info.frequency);
		}
	#endif
		if ( clip.info.loop.has ) {
			ALint loopPoints[2] = { (ALint) clip.info.loop.start, (ALint) clip.info.loop.end };
			clip.alBuffer.set( 0x2015 /* AL_LOOP_POINTS_SOFT */, loopPoints );
		}
	}

	delete ctx;
}

void ext::adp::open( limen::audio::Source& source ) {
	limen::audio::Clip* clip = source.clip;
	if ( !clip || !clip->streamed ) return;

	source.streamBuffers.initialize(source.settings.buffers);

	AdpVfsContext* ctx = new AdpVfsContext();
	ctx->file = limen::vfs::open(clip->filename);
	if ( !ctx->file ) {
		LIMEN_MSG_ERROR("ADP: Failed to open streaming file: {}", clip->filename);
		delete ctx; return;
	}

	ctx->file.read(ctx->file.handle, &ctx->header, sizeof(AdpHeader));
	ctx->dataOffset = sizeof(AdpHeader);
	ctx->state[0] = {0, 127}; ctx->state[1] = {0, 127};
	ctx->loopStart = clip->info.loop.has ? ::bytesOf( clip->info.loop.start, ctx->header.channels ) : 0;
	ctx->loopEnd = clip->info.loop.has ? std::min<size_t>( ::bytesOf( clip->info.loop.end, ctx->header.channels ), ctx->header.dataSize ) : ctx->header.dataSize;

	source.streamState.handle = (void*)ctx;

#if LIMEN_USE_AICA
	source.streamBuffers.set( AL_STREAM_FILL_CALLBACK, (ALint*)(::fill_buffer) );
	source.streamBuffers.set( AL_STREAM_USER_DATA, (ALint*)(&source) );
	source.alSource.set(AL_BUFFER, (ALint)(source.streamBuffers.getIndex(0)));
	source.streamBuffers.buffer( clip->info.format, NULL, 0, clip->info.frequency );
#else
	uint8_t buffer[limen::audio::bufferSize];
	uint8_t queuedBuffers = 0;

	for ( ; queuedBuffers < source.settings.buffers; ++queuedBuffers ) {
		int totalRead = ::fill_buffer(&source, buffer, limen::audio::bufferSize);
		if ( totalRead == 0 ) break;

		ext::al::Buffer::buffer( source.streamBuffers.getIndex(queuedBuffers), clip->info.format, buffer, totalRead, clip->info.frequency);
	}
	source.alSource.queue( queuedBuffers, &source.streamBuffers.getIndex(0) );
#endif
}

void ext::adp::update( limen::audio::Source& source ) {
	limen::audio::Clip* clip = source.clip;
	if ( !clip || !clip->streamed || !source.streamState.handle ) return;

#if LIMEN_USE_AICA
	source.streamBuffers.poll();
#else
	AdpVfsContext* ctx = (AdpVfsContext*)source.streamState.handle;
	ALint state, processed, queued;

	source.alSource.get(AL_SOURCE_STATE, state);
	source.alSource.get(AL_BUFFERS_PROCESSED, processed);
	source.alSource.get(AL_BUFFERS_QUEUED, queued);

	bool hasData = ctx->position < ctx->header.dataSize || !source.info.pending.empty() || source.settings.loop;

	auto fillAndQueueBuffer = [&](ALuint index) -> bool {
		uint8_t buffer[limen::audio::bufferSize];
		int totalRead = ::fill_buffer(&source, buffer, limen::audio::bufferSize);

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
			if ( hasData ) fillAndQueueBuffer(index);
		}
	}

	if ( state != AL_PLAYING && queued > 0 ) {
		source.alSource.play();
	}
#endif
}

void ext::adp::close( limen::audio::Clip& clip ) {}

void ext::adp::close( limen::audio::Source& source ) {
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
		AdpVfsContext* ctx = (AdpVfsContext*)source.streamState.handle;
		delete ctx;
		source.streamState.handle = nullptr;
	}
}

bool ext::adp::decode( const limen::stl::string& filename, pod::PCM& pcm ) {
	pod::File file = limen::vfs::open(filename);
	if ( !file ) {
		LIMEN_MSG_ERROR("ADP Decoder: Failed to open file: {}", filename);
		return false;
	}

	AdpHeader header;
	file.read(file.handle, &header, sizeof(AdpHeader));

	if ( std::strncmp(header.magic, "ADPF", 4) != 0 ) {
		LIMEN_MSG_ERROR("ADP Decoder: Invalid file format magic in: {}", filename);
		file.close(file.handle);
		return false;
	}

	pcm.loop.start = 0; pcm.loop.end = header.totalSamples;
	pcm.loop.has = ::readLoop( file, header, pcm.loop.start, pcm.loop.end );
	limen::stl::vector<uint8_t> rawAdp(header.dataSize);
	file.read(file.handle, rawAdp.data(), header.dataSize);
	file.close(file.handle);

	return ::decode(header, rawAdp, pcm);
}

#if LIMEN_USE_ADP_ENCODER
namespace {
	uint8_t adp_encode_sample(int16_t sample, AdpState& state) {
		int32_t diff = sample - state.predictor;
		uint8_t nibble = 0;

		if (diff < 0) {
			nibble = 8;
			diff = -diff;
		}

		int32_t d = 0;
		int32_t temp_step = state.step;
		if (diff >= temp_step) {
			d |= 4;
			diff -= temp_step;
		}
		temp_step >>= 1;
		if (diff >= temp_step) {
			d |= 2;
			diff -= temp_step;
		}
		temp_step >>= 1;
		if (diff >= temp_step) {
			d |= 1;
		}

		nibble |= d;

		int32_t reconstructed_diff = state.step >> 3;
		if ( d & 1 ) reconstructed_diff += state.step >> 2;
		if ( d & 2 ) reconstructed_diff += state.step >> 1;
		if ( d & 4 ) reconstructed_diff += state.step;

		if (nibble & 8) {
			state.predictor -= reconstructed_diff;
		} else {
			state.predictor += reconstructed_diff;
		}

		if (state.predictor > 32767) state.predictor = 32767;
		else if (state.predictor < -32768) state.predictor = -32768;

		state.step = (state.step * YAMAHA_SCALE[d]) >> 8;
		if (state.step < 127) state.step = 127;
		if (state.step > 24576) state.step = 24576;

		return nibble;
	}
}

limen::stl::vector<uint8_t> ext::adp::encode( const pod::PCM& pcm ) {
	limen::stl::vector<uint8_t> output;
	if ( pcm.samples.empty() ) return output;

	AdpHeader header;
	limen::stl::memcpy(header.magic, "ADPF", 4);
	header.channels = pcm.channels;
	header.sampleRate = pcm.sampleRate;

	uint32_t totalFrames = (uint32_t)(pcm.samples.size() / pcm.channels);
	header.totalSamples = totalFrames;
	header.dataSize = (totalFrames * pcm.channels + 1) / 2;

	limen::stl::writer writer(output);
	writer.write(header);

	uint8_t* adpData = writer.reserve<uint8_t>(header.dataSize);

	AdpState state[2] = { {0, 127}, {0, 127} };
	// its loop begins where a byte does (an even frame alone), the encoding begun again there: what plays it again from there decodes it as it was
	const bool loops = pcm.loop.has && pcm.loop.start < pcm.loop.end && pcm.loop.end <= totalFrames;
	const uint32_t loopStart = loops ? ( pcm.channels == 1 ? pcm.loop.start & ~1u : pcm.loop.start ) : 0;
	const size_t restartAt = loops ? (size_t) loopStart * pcm.channels : (size_t) -1;

	if ( pcm.channels == 1 ) {
		for ( size_t i = 0; i < pcm.samples.size(); i += 2 ) {
			if ( i == restartAt ) state[0] = {0, 127};
			uint8_t n0 = ::adp_encode_sample(pcm.samples[i], state[0]);
			uint8_t n1 = (i + 1 < pcm.samples.size()) ? ::adp_encode_sample(pcm.samples[i + 1], state[0]) : 0;
			adpData[i / 2] = n0 | (n1 << 4);
		}
	} else if ( pcm.channels == 2 ) {
		for ( size_t i = 0; i < pcm.samples.size(); i += 2 ) {
			if ( i == restartAt ) { state[0] = {0, 127}; state[1] = {0, 127}; }
			uint8_t left = ::adp_encode_sample(pcm.samples[i], state[0]);
			uint8_t right = ::adp_encode_sample(pcm.samples[i + 1], state[1]);
			adpData[i / 2] = left | (right << 4);
		}
	}
	if ( loops ) {
		AdpLoop loop;
		limen::stl::memcpy( loop.tag, "LOOP", 4 );
		loop.start = loopStart;
		loop.end = pcm.loop.end;
		writer.write( loop );
	}

	return output;
}
#endif
#endif