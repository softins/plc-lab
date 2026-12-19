# PCM Packet Loss Lab

A small offline packet-loss concealment experimenter for mono and stereo PCM,
intended as a companion to Jamulus development. Qt Widgets + Qt Multimedia,
C++17, qmake. No third-party audio libraries are required.

## Build on Windows

Use a 64-bit Qt 6 desktop installation built for MSVC 2019 (e.g. a compatible
Qt 6.6 kit), including Qt Multimedia.

**Qt Creator:** open `plc-lab.pro`, select the MSVC 2019 Qt 6 desktop kit,
then build and run.

**Command line:** in an x64 Native Tools Command Prompt for VS 2019:

```bat
set PATH=C:\Qt\6.6.1\msvc2019_64\bin;%PATH%
mkdir build
cd build
qmake ..\plc-lab.pro CONFIG+=release
nmake
release\plc-lab.exe
```

Adjust the Qt path to suit your installation. For a standalone deployment,
run `windeployqt release\plc-lab.exe` from the selected Qt installation.

## Operation

1. **Load** a WAV file. Audio is decoded into a 48 kHz float buffer, resampling
   only if the file has another sample rate. The output initially contains a
   clean copy, so pressing **Play** before **Apply** plays the reference.
2. Choose a packet size (64, 128, 256 samples **per channel**), loss percentage,
   concealment algorithm and random seed.
3. **Apply** always starts with the original 48 kHz input, not the previous
   output. This produces a new output without accumulating modifications.
   The actual number and percentage of dropped packets are displayed.
4. **Play** auditions the output on the default audio device. During playback
   the button becomes **Stop**. Loading another file or applying new settings
   also stops playback. Changing settings alone does not alter the output.
5. **Save** writes the current output as ordinary 48 kHz 16-bit PCM WAV.
   The save dialog confirms overwrites; QSaveFile commits the completed file.
   Stereo stays stereo, mono stays mono. There is no save-time resampling.

Use 0% packet loss to regenerate a clean reference after any experiment.
Keep the seed unchanged when comparing algorithms. Change it to hear a
different loss realization.

## Source layout

- `audio.h/.cpp`: Audio structure, WAV reader/writer, resampling and PCM conversion.
- `concealment.h/.cpp`: Loss model, packet traversal, statistics, concealment.
- `mainwindow.h/.cpp`: Qt Widgets UI, dialogs, playback.
- `main.cpp`: entry point.
- `plc-lab.pro`: qmake application project.
- `tests/`: portable core tests and a separate qmake console project.

### Working buffers

```cpp
struct Audio
{
    int channels;
    std::vector<float> samples;
    std::size_t frames() const;
    bool valid() const;
};
```

The model is interleaved normalized float PCM, nominally -1 to +1. Stereo
is L0,R0,L1,R1,...; a frame is one sample in each channel.
Input and output contain equal numbers of frames and channels after Apply.
Float is useful for experimenting without repeatedly quantizing intermediate
samples. Playback and saving both round and saturate to signed PCM16, with
no normalization, automatic gain or dither.

### Add algorithms

Add a value to `plc::Algorithm`, an item to `m_algorithm` in the
MainWindow constructor, and a case to `concealRun()` in concealment.cpp.
The latter is deliberately small and separate from the UI.

```cpp
Audio apply ( const Audio& input, const Settings& settings,
              Statistics* stats = nullptr );
```

The `apply()` wrapper generates a deterministic independent random loss
mask, then calls `conceal()`. Good samples are copied individually; each
contiguous run of missing packets is passed to `concealRun()` with
`[first, end)` frame indices. A run may contain multiple packets or part
of the final packet. Keep the original input const and do not use its
samples inside the missing run to estimate the missing audio.

If you want to experiment with burst loss, hand-craft a `LossMask` (true
means lost), change `makeLossMask()`, or add a new loss model. The GUI's
loss percentage is the probability per packet, not a fixed quota; the
realized percentage can vary, especially for short files. Both channels
always lose the same packet. The PRNG is mt19937 with a 32-bit integer
threshold for repeatability across standard-library implementations.

**Zero:** missing samples become 0.

**Linear:** interpolate from the last valid sample before the gap to the
first valid sample after it, independently for each channel. For a run of
N missing frames, missing frame j (zero-based) is:

```
t = (j + 1) / (N + 1)
sample = (1 - t) * previous + t * next
```

If only one endpoint exists, hold that endpoint. If the entire clip is
lost, output zero. This is offline, noncausal interpolation across the loss
run. In Jamulus, access to the next valid sample would depend on lookahead
or jitter-buffer availability; it is not a direct real-time PLC design.

## WAV formats and resampling

The reader accepts RIFF/WAVE with mono or stereo uncompressed 8-, 16-,
24- or 32-bit integer PCM or IEEE 32-bit float. WAVE_FORMAT_EXTENSIBLE with
those subformats is accepted; integer valid bits must be left-aligned.
Ancillary chunks and odd-size chunk padding are handled. Compressed WAV,
RF64, big-endian RIFX and multichannel layouts are rejected.
The resampler is a Hann-windowed sinc low-pass interpolator, with a widened
kernel for downsampling to limit aliasing, and normalized edge weights.
For typical sample rates it caches the recurrent fractional-phase kernels.
It bypasses 48 kHz material entirely. It is suitable for offline comparison,
not a benchmarked production-quality sample-rate converter.

Playback uses QAudioSink with a QBuffer containing PCM16. If the default
device does not accept mono PCM16 at 48 kHz, the player tries duplicating
mono to stereo without changing the source/output buffers. If the device
does not accept the resulting 48 kHz format, the application reports an error.
It does not silently change output sample rate or downmix stereo.

This application keeps the entire decoded input and processed output in RAM,
plus a PCM16 copy during playback; use reasonably sized audio clips. Load,
Apply and Save are synchronous with a wait cursor. For large recordings,
worker-thread processing, streaming or progress feedback could be added.

## Core tests

Open `tests/core-tests.pro` with a Qt Creator desktop kit, or from an
MSVC Developer Command Prompt, run qmake and nmake in a separate build
directory. These tests are standard C++17 and need no Qt libraries.

Example with GCC (from the project root):

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic \
    tests/core_tests.cpp audio.cpp concealment.cpp -o core-tests
./core-tests
```

Tests cover PCM and float WAV parsing, extensible PCM, ancillary chunks,
truncated input, stereo WAV round-trip, resampled length and tone accuracy,
downsampling anti-aliasing, zero loss, reproducibility, contiguous gaps,
channel independence and boundary/partial packets.

Validation: the core test executable was built and passed with GCC in the
development environment. The environment did not have Qt development
libraries or MSVC installed, so the Qt GUI and Windows audio playback have
not been built or run there. Please build with your desktop Qt 6 kit.
