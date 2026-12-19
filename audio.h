#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <vector>

namespace plc
{
constexpr int SampleRate = 48000;

// Interleaved, normalized floating-point PCM: L,R,L,R,... for stereo.
// A frame is one sample per channel. All PLC packet sizes are in frames.
struct Audio
{
    int channels = 0;
    std::vector<float> samples;

    std::size_t frames() const;
    bool valid() const;
};

struct WavInfo
{
    int sampleRate = 0;
    int bitsPerSample = 0;
    bool floatingPoint = false;
};

// Read little-endian RIFF/WAVE, then resample to SampleRate if necessary.
// Throws std::runtime_error on malformed or unsupported input.
Audio readWav ( std::istream& stream, WavInfo* info = nullptr );

// Write ordinary 16-bit interleaved PCM RIFF/WAVE at SampleRate.
void writeWav ( std::ostream& stream, const Audio& audio );
std::int16_t toPcm16 ( float sample );

// Independent resampling function, also useful for experiments/tests.
Audio resampleTo48k ( const Audio& source, int sourceRate );
}
