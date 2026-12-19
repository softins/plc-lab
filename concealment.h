#pragma once

#include "audio.h"

namespace plc
{
enum class Algorithm { Zero, Linear };

struct Settings
{
    int packetFrames = 128;
    int lossTenths = 10; // 0..100 represents 0.0..10.0 percent.
    std::uint32_t seed = 1;
    Algorithm algorithm = Algorithm::Zero;
};

using LossMask = std::vector<bool>; // true = entire packet missing, both channels.

struct Statistics
{
    std::size_t packets = 0;
    std::size_t lostPackets = 0;
    std::size_t lostFrames = 0;
};

// Separate the model from concealment so identical loss patterns can be reused.
LossMask makeLossMask ( std::size_t frameCount, const Settings& settings );

Audio conceal ( const Audio& input, int packetFrames, const LossMask& lost,
                Algorithm algorithm, Statistics* stats = nullptr );

Audio apply ( const Audio& input, const Settings& settings, Statistics* stats = nullptr );
}
