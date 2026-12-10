#include "VocalDetector.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>

namespace
{
constexpr int rate = vocals::Detector::sampleRate;
constexpr double pi = 3.14159265358979323846;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::vector<vocals::Detection> detect(const std::vector<double>& audio, int channels = 1, int block = 917)
{
    vocals::Detector detector;
    const auto samples = static_cast<int>(audio.size()) / channels;
    for (int offset = 0; offset < samples; offset += block)
        detector.append(audio.data() + offset * channels, std::min(block, samples - offset), channels);
    return detector.finish();
}

void addVoiced(std::vector<double>& audio, int start, int count)
{
    for (int i = 0; i < count; ++i)
    {
        const double envelope = std::min(1.0, std::min(i, count - i) / 160.0);
        const double phase = 2.0 * pi * 147.0 * i / rate;
        audio[start + i] = envelope * (0.18 * std::sin(phase) + 0.045 * std::sin(phase * 2.0));
    }
}

void addNoise(std::vector<double>& audio, int start, int count, double amplitude, double smoothing)
{
    std::mt19937 rng(31);
    std::uniform_real_distribution<double> noise(-1.0, 1.0);
    double filtered = 0.0;
    for (int i = 0; i < count; ++i)
    {
        const double envelope = std::pow(std::sin(pi * i / count), 1.8);
        filtered += smoothing * (noise(rng) - filtered);
        audio[start + i] += amplitude * filtered * envelope;
    }
}

void expectAt(const std::vector<vocals::Detection>& detections, vocals::Kind kind, double position)
{
    require(std::any_of(detections.begin(), detections.end(), [&](const auto& event)
    {
        return event.kind == kind && event.start <= position && event.end >= position && event.score >= 60;
    }), "Expected a detection spanning the fixture at the default confidence threshold");
}

void checkDetector()
{
    std::vector<double> audio(rate * 4);
    addVoiced(audio, 0, rate / 2);
    addNoise(audio, rate * 8 / 10, rate / 3, 0.10, 0.41);
    audio[rate * 3 / 2] = 0.42;
    audio[rate * 3 / 2 + 1] = -0.21;
    addNoise(audio, rate * 19 / 10, rate * 7 / 100, 0.11, 0.80);
    addVoiced(audio, rate * 5 / 2, rate / 2);
    const auto detections = detect(audio);
    expectAt(detections, vocals::Kind::breath, 0.96);
    expectAt(detections, vocals::Kind::click, 1.50);
    expectAt(detections, vocals::Kind::mouthNoise, 1.93);
    require(detections.size() == 3, "Unexpected detection in the speech or silence");

    std::vector<double> stereo;
    for (double sample : audio)
    {
        stereo.push_back(sample);
        stereo.push_back(-sample);
    }
    const auto oppositeStereo = detect(stereo, 2, 128);
    require(detections.size() == oppositeStereo.size(), "Opposite stereo polarity cancelled a detection");
    for (std::size_t i = 0; i < detections.size(); ++i)
    {
        require(detections[i].kind == oppositeStereo[i].kind && detections[i].score == oppositeStereo[i].score
                && detections[i].start == oppositeStereo[i].start && detections[i].end == oppositeStereo[i].end,
                "Detector results depend on the block size or stereo phase");
    }

    require(detect(std::vector<double>(rate, 0.0)).empty(), "Silence was detected as an artifact");

    std::vector<double> tail(rate / 2 + 77);
    tail.back() = 0.36;
    expectAt(detect(tail), vocals::Kind::click, static_cast<double>(tail.size() - 1) / rate);
}

void checkRanges()
{
    const auto cuts = vocals::mergeRanges({ { 2, 3 }, { 1, 2.1 }, { 2.8, 3.5 }, { 3.501, 4 }, { 8, 9 }, { 7, 6 } });
    require(cuts.size() == 2 && cuts[0].start == 1 && cuts[0].end == 4 && cuts[1].start == 8 && cuts[1].end == 9,
            "Adjacent accepted ranges were not combined into a single split region");
}
}

int main()
{
    try
    {
        checkDetector();
        checkRanges();
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
