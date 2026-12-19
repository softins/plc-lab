#include "concealment.h"

#include <algorithm>
#include <random>
#include <stdexcept>

namespace plc
{
namespace
{
std::size_t packetCount ( std::size_t frames, int packetFrames )
{
    if ( packetFrames <= 0 ) throw std::runtime_error ( "Invalid packet size." );
    const auto size = static_cast<std::size_t> ( packetFrames );
    return frames / size + ( frames % size != 0 );
}

// Add new algorithms here. The complete contiguous loss run is [first, end).
// Input samples inside that run MUST NOT be used to estimate missing audio.
void concealRun ( const Audio& input, Audio& output, std::size_t first,
                  std::size_t end, Algorithm algorithm )
{
    const auto channels = input.channels;
    const bool hasPrevious = first != 0;
    const bool hasNext = end < input.frames();

    for ( std::size_t frame = first; frame < end; ++frame )
    {
        for ( int ch = 0; ch < channels; ++ch )
        {
            float value = 0.0f;
            switch ( algorithm )
            {
                case Algorithm::Zero:
                    break;

                case Algorithm::Linear:
                {
                    // Interpolate separately in each channel across the whole
                    // gap, not separately for each missing packet.
                    const float previous = hasPrevious ? input.samples[( first - 1 ) * channels + ch] : 0.0f;
                    const float next = hasNext ? input.samples[end * channels + ch] : 0.0f;
                    if ( hasPrevious && hasNext )
                    {
                        const double t = double ( frame - first + 1 ) / ( double ( end - first ) + 1.0 );
                        value = static_cast<float> ( ( 1.0 - t ) * previous + t * next );
                    }
                    else if ( hasPrevious ) value = previous;
                    else if ( hasNext ) value = next;
                    // Entire file lost: no valid endpoint, so output silence.
                    break;
                }
            }
            output.samples[frame * channels + ch] = value;
        }
    }
}
}

LossMask makeLossMask ( std::size_t frameCount, const Settings& settings )
{
    if ( settings.lossTenths < 0 || settings.lossTenths > 100 )
        throw std::runtime_error ( "Packet loss must be between 0 and 10 percent." );
    LossMask lost ( packetCount ( frameCount, settings.packetFrames ) );
    std::mt19937 rng ( settings.seed );
    // Integer threshold makes random decisions repeatable across C++ libraries.
    const auto threshold = ( std::uint64_t ( settings.lossTenths ) << 32 ) / 1000;
    for ( std::size_t packet = 0; packet < lost.size(); ++packet )
        lost[packet] = std::uint64_t ( rng() ) < threshold;
    return lost;
}

Audio conceal ( const Audio& input, int packetFrames, const LossMask& lost,
                Algorithm algorithm, Statistics* stats )
{
    if ( !input.valid() ) throw std::runtime_error ( "No valid input audio." );
    const auto count = packetCount ( input.frames(), packetFrames );
    if ( lost.size() != count ) throw std::runtime_error ( "Wrong loss mask size." );

    Statistics result;
    result.packets = count;

    Audio output;
    output.channels = input.channels;
    output.samples.resize ( input.samples.size() );
    const auto channels = input.channels;
    const auto size = static_cast<std::size_t> ( packetFrames );
    // Walk packets in order. Good packets are copied sample by sample;
    // adjacent missing packets are concealed as one contiguous run.
    for ( std::size_t packet = 0; packet < count; )
    {
        const auto first = packet * size;
        if ( !lost[packet] )
        {
            const auto end = first + std::min ( size, input.frames() - first );
            for ( auto i = first * channels; i < end * channels; ++i )
                output.samples[i] = input.samples[i];
            ++packet;
        }
        else
        {
            const auto firstPacket = packet;
            do { ++packet; } while ( packet < count && lost[packet] );
            const auto end = packet == count ? input.frames() : packet * size;
            result.lostPackets += packet - firstPacket;
            result.lostFrames += end - first;
            concealRun ( input, output, first, end, algorithm );
        }
    }
    if ( stats ) *stats = result;
    return output;
}

Audio apply ( const Audio& input, const Settings& settings, Statistics* stats )
{
    return conceal ( input, settings.packetFrames, makeLossMask ( input.frames(), settings ),
                     settings.algorithm, stats );
}
}
