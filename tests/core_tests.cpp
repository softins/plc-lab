#include "../audio.h"
#include "../concealment.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
void check ( bool condition, const char* message )
{
    if ( !condition ) throw std::runtime_error ( message );
}

bool near ( float a, float b, float tolerance = 1e-5f )
{
    return std::abs ( a - b ) < tolerance;
}

void put ( std::string& s, std::uint32_t value, int width )
{
    for ( int i = 0; i < width; ++i ) s.push_back ( static_cast<char> ( value >> ( 8 * i ) ) );
}

std::string chunk ( const std::string& name, const std::string& data )
{
    std::string s = name;
    put ( s, static_cast<std::uint32_t> ( data.size() ), 4 );
    s += data;
    if ( data.size() % 2 ) s += '\0';
    return s;
}

// A synthetic WAV with an odd-sized JUNK chunk and data before fmt.
std::string fixture ( int bits, int code, const std::string& data, int rate = 48000 )
{
    std::string fmt;
    put ( fmt, code, 2 ); put ( fmt, 1, 2 ); put ( fmt, rate, 4 );
    put ( fmt, rate * bits / 8, 4 ); put ( fmt, bits / 8, 2 ); put ( fmt, bits, 2 );
    if ( code == 0xfffe )
    {
        put ( fmt, 22, 2 ); put ( fmt, bits, 2 ); put ( fmt, 4, 4 );
        const unsigned char guid[] = { 1,0,0,0,0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71 };
        fmt.append ( reinterpret_cast<const char*> ( guid ), sizeof ( guid ) );
    }
    const std::string body = "WAVE" + chunk ( "JUNK", "a" ) + chunk ( "data", data ) + chunk ( "fmt ", fmt );
    std::string file = "RIFF";
    put ( file, static_cast<std::uint32_t> ( body.size() ), 4 );
    return file + body;
}

plc::Audio read ( const std::string& s )
{
    std::istringstream in ( s, std::ios::binary );
    return plc::readWav ( in );
}

void wavTests()
{
    for ( int bits : { 8, 16, 24, 32 } )
    {
        std::string data;
        const auto sign = std::uint32_t ( 1 ) << ( bits - 1 );
        put ( data, bits == 8 ? 0 : sign, bits / 8 );
        put ( data, bits == 8 ? sign : 0, bits / 8 );
        put ( data, bits == 8 ? 192 : sign / 2, bits / 8 );
        const auto audio = read ( fixture ( bits, 1, data ) );
        check ( audio.samples == std::vector<float> { -1, 0, 0.5f }, "Integer WAV decode" );
        if ( bits == 24 )
            check ( read ( fixture ( bits, 0xfffe, data ) ).samples == audio.samples, "Extensible PCM" );
    }
    std::string floats;
    for ( float sample : { -0.5f, 0.0f, 0.75f } )
    {
        std::uint32_t bits;
        std::memcpy ( &bits, &sample, 4 );
        put ( floats, bits, 4 );
    }
    check ( read ( fixture ( 32, 3, floats ) ).samples == std::vector<float> { -0.5f, 0, 0.75f }, "Float WAV decode" );

    const plc::Audio stereo { 2, { -1, 0.5f, 0, -0.25f, 32767.0f / 32768, 0.125f } };
    std::ostringstream stream ( std::ios::binary );
    plc::writeWav ( stream, stereo );
    const auto file = stream.str();
    const auto result = read ( file );
    check ( result.channels == 2 && result.samples == stereo.samples && file.size() == 56, "WAV round trip" );
    check ( plc::toPcm16 ( 2 ) == 32767 && plc::toPcm16 ( -2 ) == -32768, "PCM clipping" );
    bool rejected = false;
    try { read ( file.substr ( 0, file.size() - 1 ) ); }
    catch ( const std::runtime_error& ) { rejected = true; }
    check ( rejected, "Truncated WAV rejected" );
}

void resampleTests()
{
    const plc::Audio stereo { 2, std::vector<float> ( 44100 * 2 ) };
    auto input = stereo;
    constexpr double pi = 3.14159265358979323846;
    for ( std::size_t i = 0; i < input.frames(); ++i )
    {
        input.samples[2 * i] = 0.3f;
        input.samples[2 * i + 1] = static_cast<float> ( 0.5 * std::sin ( 2 * pi * 1000 * double ( i ) / 44100 ) );
    }
    const auto result = plc::resampleTo48k ( input, 44100 );
    check ( result.frames() == 48000 && result.channels == 2, "Resampled length" );
    for ( std::size_t i = 100; i < 47900; ++i )
    {
        check ( near ( result.samples[2 * i], 0.3f ), "Resampled DC/channel isolation" );
        check ( near ( result.samples[2 * i + 1], static_cast<float> ( 0.5 * std::sin ( 2 * pi * 1000 * double ( i ) / 48000 ) ), 2e-4f ), "Resampled tone" );
    }
    check ( plc::resampleTo48k ( result, 48000 ).samples == result.samples, "48kHz bypass" );

    plc::Audio ultrasonic { 1, std::vector<float> ( 9600 ) };
    for ( std::size_t i = 0; i < ultrasonic.frames(); ++i )
        ultrasonic.samples[i] = static_cast<float> ( std::sin ( 2 * pi * 32000 * double ( i ) / 96000 ) );
    const auto down = plc::resampleTo48k ( ultrasonic, 96000 );
    check ( down.frames() == 4800, "Downsample length" );
    double energy = 0;
    for ( std::size_t i = 100; i < 4700; ++i ) energy += double ( down.samples[i] ) * down.samples[i];
    check ( std::sqrt ( energy / 4600 ) < 0.002, "Downsampling alias suppression" );
}

void plcTests()
{
    const plc::Audio mono { 1, { 0, 1, 9, 9, 9, 9, 6, 7, 8 } };
    const plc::LossMask lost { false, true, true, false, true };
    plc::Statistics stats;
    const auto zero = plc::conceal ( mono, 2, lost, plc::Algorithm::Zero, &stats );
    check ( zero.samples == std::vector<float> { 0,1,0,0,0,0,6,7,0 }, "Zero concealment" );
    check ( stats.packets == 5 && stats.lostPackets == 3 && stats.lostFrames == 5, "Partial packet statistics" );
    const auto linear = plc::conceal ( mono, 2, lost, plc::Algorithm::Linear );
    check ( linear.samples == std::vector<float> { 0,1,2,3,4,5,6,7,7 }, "Adjacent gaps and trailing endpoint" );
    check ( plc::conceal ( mono, 2, { true,false,false,false,false }, plc::Algorithm::Linear ).samples[0] == 9, "Leading endpoint" );
    check ( plc::conceal ( mono, 2, { true,true,true,true,true }, plc::Algorithm::Linear ).samples == std::vector<float> ( 9 ), "All packets lost" );

    const plc::Audio stereo { 2, { 0,0, 99,99, 1,-1 } };
    const auto interp = plc::conceal ( stereo, 1, { false,true,false }, plc::Algorithm::Linear );
    check ( interp.samples[2] == 0.5f && interp.samples[3] == -0.5f, "Independent stereo interpolation" );
    plc::Settings settings;
    settings.lossTenths = 0;
    check ( plc::apply ( stereo, settings ).samples == stereo.samples, "Zero percent is unchanged" );
    settings.lossTenths = 50;
    const auto a = plc::makeLossMask ( 12800000, settings );
    settings.algorithm = plc::Algorithm::Linear;
    const auto b = plc::makeLossMask ( 12800000, settings );
    check ( a == b, "Loss pattern independent of algorithm" );
    std::size_t n = 0;
    for ( bool x : a ) if ( x ) ++n;
    check ( n > 4600 && n < 5400, "Random loss rate approximately 5%" );
}
}

int main()
{
    try
    {
        wavTests();
        resampleTests();
        plcTests();
        std::cout << "All WAV, resampling and PLC core tests passed.\n";
        return 0;
    }
    catch ( const std::exception& e )
    {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
