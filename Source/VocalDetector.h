#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vocals
{
enum class Kind { breath, click, mouthNoise };

struct Detection
{
    double start, end;
    Kind kind;
    int score;
};

class Detector
{
public:
    static constexpr int sampleRate = 24000;
    void append(const double* interleaved, int samples, int channels);
    std::vector<Detection> finish();

private:
    static constexpr int frameSamples = sampleRate / 100;
    struct Frame
    {
        double level, high, air, crest, sharpness, periodicity;
        std::int64_t peakSample;
    };

    void measureFrame(int channels);
    double periodicity() const;

    std::array<std::array<double, frameSamples>, 2> inputs {};
    std::array<double, 2> low {}, mid {}, top {}, previous {};
    std::array<double, 180> pitchHistory {};
    std::size_t pitchWrite = 0;
    int filled = 0, inputChannels = 0;
    std::int64_t samplesMeasured = 0;
    std::vector<Frame> frames;
};

struct Range { double start, end; };
std::vector<Range> mergeRanges(std::vector<Range> ranges);
}
