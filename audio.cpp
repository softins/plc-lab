#include "audio.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <istream>
#include <limits>
#include <ostream>
#include <numeric>
#include <stdexcept>

namespace plc
{
namespace
{
void readExact ( std::istream& in, void* destination, std::size_t size )
{
    if ( !in.read ( static_cast<char*> ( destination ), static_cast<std::streamsize> ( size ) ) )
        throw std::runtime_error ( "Unexpected end of WAV file." );
}

std::uint16_t u16 ( const unsigned char* p )
{
    return static_cast<std::uint16_t> ( p[0] | ( std::uint16_t ( p[1] ) << 8 ) );
}

std::uint32_t u32 ( const unsigned char* p )
{
    return std::uint32_t ( p[0] ) | ( std::uint32_t ( p[1] ) << 8 ) |
           ( std::uint32_t ( p[2] ) << 16 ) | ( std::uint32_t ( p[3] ) << 24 );
}

bool tag ( const unsigned char* p, const char* name )
{
    return std::memcmp ( p, name, 4 ) == 0;
}

void seek ( std::istream& in, std::uint64_t offset )
{
    in.seekg ( static_cast<std::streamoff> ( offset ), std::ios::beg );
    if ( !in ) throw std::runtime_error ( "Cannot seek in WAV file." );
}

void putTag ( std::ostream& out, const char* name ) { out.write ( name, 4 ); }

void put16 ( std::ostream& out, std::uint16_t n )
{
    const unsigned char b[] = { static_cast<unsigned char> ( n ), static_cast<unsigned char> ( n >> 8 ) };
    out.write ( reinterpret_cast<const char*> ( b ), 2 );
}

void put32 ( std::ostream& out, std::uint32_t n )
{
    put16 ( out, static_cast<std::uint16_t> ( n ) );
    put16 ( out, static_cast<std::uint16_t> ( n >> 16 ) );
}

float decode ( const unsigned char* p, int bits, bool floating )
{
    if ( floating )
    {
        const auto raw = u32 ( p );
        float sample;
        static_assert ( sizeof ( sample ) == 4, "IEEE float32 required" );
        std::memcpy ( &sample, &raw, 4 );
        // Nonfinite floating-point samples should never reach audio processing.
        return std::isfinite ( sample ) ? sample : 0.0f;
    }
    if ( bits == 8 ) return ( int ( p[0] ) - 128 ) / 128.0f;
    std::uint32_t raw = 0;
    for ( int i = 0; i < bits / 8; ++i ) raw |= std::uint32_t ( p[i] ) << ( 8 * i );
    const std::int64_t sign = std::int64_t ( 1 ) << ( bits - 1 );
    const std::int64_t value = raw >= sign ? std::int64_t ( raw ) - 2 * sign : raw;
    return static_cast<float> ( double ( value ) / double ( sign ) );
}
}

std::size_t Audio::frames() const
{
    return channels > 0 ? samples.size() / std::size_t ( channels ) : 0;
}

bool Audio::valid() const
{
    return ( channels == 1 || channels == 2 ) && !samples.empty() &&
           samples.size() % std::size_t ( channels ) == 0;
}

Audio readWav ( std::istream& in, WavInfo* info )
{
    in.seekg ( 0, std::ios::end );
    const auto length = in.tellg();
    if ( length < std::streampos ( 12 ) ) throw std::runtime_error ( "Not a RIFF/WAVE file." );
    const auto fileSize = static_cast<std::uint64_t> ( static_cast<std::streamoff> ( length ) );
    seek ( in, 0 );
    unsigned char header[12];
    readExact ( in, header, sizeof ( header ) );
    if ( !tag ( header, "RIFF" ) || !tag ( header + 8, "WAVE" ) )
        throw std::runtime_error ( "Only little-endian RIFF/WAVE is supported (not RF64 or RIFX)." );
    const std::uint64_t end = 8ULL + u32 ( header + 4 );
    if ( end < 12 || end > fileSize ) throw std::runtime_error ( "Invalid RIFF size." );

    bool gotFormat = false, gotData = false;
    int channels = 0, rate = 0, bits = 0, align = 0;
    bool floating = false;
    std::uint64_t dataOffset = 0;
    std::uint32_t dataSize = 0;

    // Chunks may be in any order; skip JUNK, LIST, fact, etc. and word padding.
    for ( std::uint64_t pos = 12; pos < end; )
    {
        if ( end - pos < 8 ) throw std::runtime_error ( "Truncated WAV chunk header." );
        seek ( in, pos );
        unsigned char chunk[8];
        readExact ( in, chunk, sizeof ( chunk ) );
        const auto size = u32 ( chunk + 4 );
        const auto payload = pos + 8;
        const auto next = payload + size + ( size & 1U );
        if ( next > end ) throw std::runtime_error ( "WAV chunk exceeds RIFF bounds." );
        if ( tag ( chunk, "fmt " ) && !gotFormat )
        {
            if ( size < 16 ) throw std::runtime_error ( "Invalid WAV format chunk." );
            unsigned char fmt[40] = {};
            readExact ( in, fmt, std::min<std::uint32_t> ( size, sizeof ( fmt ) ) );
            auto code = u16 ( fmt );
            channels = u16 ( fmt + 2 );
            const auto rawRate = u32 ( fmt + 4 );
            if ( rawRate == 0 || rawRate > 768000 )
                throw std::runtime_error ( "Unsupported WAV sample rate." );
            rate = static_cast<int> ( rawRate );
            align = u16 ( fmt + 12 );
            bits = u16 ( fmt + 14 );
            if ( code == 0xfffe ) // WAVE_FORMAT_EXTENSIBLE
            {
                static const unsigned char guidTail[] =
                    { 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 };
                if ( size < 40 || u16 ( fmt + 16 ) < 22 ||
                     std::uint32_t ( u16 ( fmt + 16 ) ) + 18U > size ||
                     std::memcmp ( fmt + 26, guidTail, sizeof ( guidTail ) ) != 0 )
                    throw std::runtime_error ( "Unsupported extensible WAV format." );
                const auto validBits = u16 ( fmt + 18 );
                if ( validBits == 0 || validBits > bits )
                    throw std::runtime_error ( "Invalid WAV valid-bits field." );
                // Integer valid bits are left-aligned in their container.
                code = u16 ( fmt + 24 );
            }
            floating = code == 3;
            if ( code != 1 && !floating )
                throw std::runtime_error ( "Uncompressed integer PCM or IEEE float32 WAV required." );
            if ( ( floating && bits != 32 ) ||
                 ( !floating && bits != 8 && bits != 16 && bits != 24 && bits != 32 ) )
                throw std::runtime_error ( "Unsupported WAV bit depth." );
            if ( channels != 1 && channels != 2 )
                throw std::runtime_error ( "Only mono and stereo WAV files are supported." );
            if ( align != channels * ( bits / 8 ) )
                throw std::runtime_error ( "Invalid WAV block alignment." );
            gotFormat = true;
        }
        else if ( tag ( chunk, "data" ) && !gotData )
        {
            dataOffset = payload;
            dataSize = size;
            gotData = true;
        }
        pos = next;
    }

    if ( !gotFormat || !gotData || !dataSize || dataSize % align )
        throw std::runtime_error ( "Missing, empty or incomplete WAV audio data." );

    Audio source;
    source.channels = channels;
    const int width = bits / 8;
    source.samples.resize ( dataSize / width );
    seek ( in, dataOffset );
    // Read in blocks, aligned to sample width.
    std::array<unsigned char, 12 * 4096> block;
    std::size_t index = 0;
    while ( index < source.samples.size() )
    {
        const auto n = std::min ( block.size() / width, source.samples.size() - index );
        readExact ( in, block.data(), n * width );
        for ( std::size_t i = 0; i < n; ++i )
            source.samples[index + i] = decode ( block.data() + i * width, bits, floating );
        index += n;
    }
    if ( info ) *info = { rate, bits, floating };
    if ( rate == SampleRate ) return source;
    return resampleTo48k ( source, rate );
}

Audio resampleTo48k ( const Audio& source, int rate )
{
    if ( !source.valid() || rate <= 0 || rate > 768000 )
        throw std::runtime_error ( "Invalid resampling parameters." );
    if ( rate == SampleRate ) return source;

    // Offline band-limited resampling using a Hann-windowed sinc.
    // Widen the kernel when downsampling to suppress aliasing; normalize at ends.
    constexpr double pi = 3.14159265358979323846;
    const double ratio = double ( SampleRate ) / rate;
    const double cutoff = std::min ( 1.0, ratio ) * 0.95;
    const double radius = 24.0 / cutoff;
    const double requested = std::max ( 1.0, std::round ( double ( source.frames() ) * ratio ) );
    Audio result;
    result.channels = source.channels;
    if ( requested >= double ( result.samples.max_size() / source.channels ) )
        throw std::runtime_error ( "Resampled audio is too large." );
    const auto count = static_cast<std::size_t> ( requested );
    result.samples.resize ( count * source.channels );
    const auto sourceCount = static_cast<std::int64_t> ( source.frames() );

    // For normal rates (44.1, 96 kHz, etc.) just a few distinct fractional
    // phases recur. Cache their kernels rather than evaluating sin/cos for
    // every output sample. Unusual rates use a bounded-memory fallback.
    const int divisor = std::gcd ( rate, SampleRate );
    const int phases = SampleRate / divisor;
    const int step = rate / divisor;
    const int half = static_cast<int> ( std::ceil ( radius ) );
    const int taps = 2 * half + 1;
    auto kernel = [=] ( int phase, int tap )
    {
        const double distance = double ( tap - half ) - double ( phase ) / phases;
        if ( std::abs ( distance ) > radius ) return 0.0;
        const double x = pi * cutoff * distance;
        const double sinc = std::abs ( x ) < 1e-12 ? 1.0 : std::sin ( x ) / x;
        return cutoff * sinc * ( 0.5 + 0.5 * std::cos ( pi * distance / radius ) );
    };
    std::vector<double> kernels;
    if ( phases <= 1024 )
    {
        kernels.resize ( std::size_t ( phases ) * taps );
        for ( int phase = 0; phase < phases; ++phase )
            for ( int tap = 0; tap < taps; ++tap )
                kernels[std::size_t ( phase ) * taps + tap] = kernel ( phase, tap );
    }

    std::int64_t centre = 0;
    int phase = 0;
    for ( std::size_t frame = 0; frame < count; ++frame )
    {
        const auto first = std::max<std::int64_t> ( 0, centre - half );
        const auto last = std::min<std::int64_t> ( sourceCount - 1, centre + half );
        double sum[2] = {}, weight = 0;
        for ( auto i = first; i <= last; ++i )
        {
            const auto tap = static_cast<int> ( i - centre + half );
            const double w = kernels.empty() ? kernel ( phase, tap ) :
                kernels[std::size_t ( phase ) * taps + tap];
            weight += w;
            for ( int ch = 0; ch < source.channels; ++ch )
                sum[ch] += w * source.samples[std::size_t ( i ) * source.channels + ch];
        }
        for ( int ch = 0; ch < source.channels; ++ch )
            result.samples[frame * source.channels + ch] =
                static_cast<float> ( std::abs ( weight ) > 1e-12 ? sum[ch] / weight : 0.0 );
        phase += step;
        centre += phase / phases;
        phase %= phases;
    }
    return result;
}

std::int16_t toPcm16 ( float sample )
{
    if ( !std::isfinite ( sample ) ) return 0;
    const auto clipped = std::clamp ( double ( sample ), -1.0, 32767.0 / 32768.0 );
    return static_cast<std::int16_t> ( std::lround ( clipped * 32768.0 ) );
}

void writeWav ( std::ostream& out, const Audio& audio )
{
    if ( !audio.valid() ) throw std::runtime_error ( "No valid audio to save." );
    if ( audio.samples.size() > ( std::numeric_limits<std::uint32_t>::max() - 36ULL ) / 2 )
        throw std::runtime_error ( "Output exceeds the RIFF/WAVE 4 GB limit." );
    const auto size = static_cast<std::uint32_t> ( audio.samples.size() * 2 );
    putTag ( out, "RIFF" ); put32 ( out, size + 36 );
    putTag ( out, "WAVE" ); putTag ( out, "fmt " ); put32 ( out, 16 );
    put16 ( out, 1 ); put16 ( out, static_cast<std::uint16_t> ( audio.channels ) );
    put32 ( out, SampleRate ); put32 ( out, SampleRate * audio.channels * 2 );
    put16 ( out, static_cast<std::uint16_t> ( audio.channels * 2 ) ); put16 ( out, 16 );
    putTag ( out, "data" ); put32 ( out, size );
    std::array<unsigned char, 8192> block;
    for ( std::size_t i = 0; i < audio.samples.size(); )
    {
        const auto n = std::min ( block.size() / 2, audio.samples.size() - i );
        for ( std::size_t j = 0; j < n; ++j )
        {
            const auto value = static_cast<std::uint16_t> ( toPcm16 ( audio.samples[i + j] ) );
            block[2 * j] = static_cast<unsigned char> ( value );
            block[2 * j + 1] = static_cast<unsigned char> ( value >> 8 );
        }
        out.write ( reinterpret_cast<const char*> ( block.data() ), static_cast<std::streamsize> ( n * 2 ) );
        i += n;
    }
    if ( !out ) throw std::runtime_error ( "Error writing WAV file." );
}
}
