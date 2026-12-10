#include "VocalDetector.h"

#include <algorithm>
#include <cmath>

namespace vocals
{
namespace
{
constexpr double frameTime = 0.01;
constexpr double epsilon = 1.0e-12;

double unit(double value)
{
    return std::clamp(value, 0.0, 1.0);
}

int score(double value)
{
    return static_cast<int>(std::lround(100.0 * unit(value)));
}
}

void Detector::append(const double* interleaved, int samples, int channels)
{
    if (channels < 1 || channels > 2)
        return;

    inputChannels = channels;
    for (int i = 0; i < samples; ++i)
    {
        for (int channel = 0; channel < channels; ++channel)
        {
            const double value = *interleaved++;
            inputs[channel][filled] = std::isfinite(value) ? value : 0.0;
        }
        if (++filled == frameSamples)
        {
            measureFrame(channels);
            filled = 0;
        }
    }
}

double Detector::periodicity() const
{
    double strongest = 0.0;
    const auto at = [this](std::size_t offset)
    {
        return pitchHistory[(pitchWrite + pitchHistory.size() - 1 - offset) % pitchHistory.size()];
    };
    // 6 kHz pitch history, with periods covering roughly 75–500 Hz.
    for (std::size_t lag = 12; lag <= 80; ++lag)
    {
        double cross = 0.0, energy = 0.0, delayedEnergy = 0.0;
        for (std::size_t i = 0; i < 80; ++i)
        {
            const auto current = at(i);
            const auto delayed = at(i + lag);
            cross += current * delayed;
            energy += current * current;
            delayedEnergy += delayed * delayed;
        }
        if (energy > epsilon && delayedEnergy > epsilon)
            strongest = std::max(strongest, cross / std::sqrt(energy * delayedEnergy));
    }
    return strongest;
}

void Detector::measureFrame(int channels)
{
    std::array<double, 2> energy {}, highEnergy {}, airEnergy {}, peak {}, step {};
    std::array<int, 2> peakOffset {};
    std::array<std::array<double, frameSamples / 4>, 2> pitch {};
    for (int channel = 0; channel < channels; ++channel)
    {
        for (int i = 0; i < frameSamples; ++i)
        {
            const auto x = inputs[channel][i];
            low[channel] += 0.25 * (x - low[channel]);
            mid[channel] += 0.38 * (x - mid[channel]);
            top[channel] += 0.72 * (x - top[channel]);
            const auto h = x - mid[channel];
            const auto a = x - top[channel];
            energy[channel] += x * x;
            highEnergy[channel] += h * h;
            airEnergy[channel] += a * a;
            const auto jump = std::abs(x - previous[channel]);
            if (jump > step[channel])
            {
                step[channel] = jump;
                peakOffset[channel] = i;
            }
            peak[channel] = std::max(peak[channel], std::abs(x));
            previous[channel] = x;
            if (i % 4 == 0)
                pitch[channel][i / 4] = low[channel];
        }
    }

    // Use the louder channel for each feature frame without summing opposite polarities.
    const int channel = channels == 2 && energy[1] > energy[0] ? 1 : 0;
    for (auto sample : pitch[channel])
    {
        pitchHistory[pitchWrite] = sample;
        pitchWrite = (pitchWrite + 1) % pitchHistory.size();
    }
    const auto rms = std::sqrt(energy[channel] / frameSamples);
    frames.push_back({ 20.0 * std::log10(std::max(epsilon, rms)),
                       highEnergy[channel] / std::max(epsilon, energy[channel]),
                       airEnergy[channel] / std::max(epsilon, energy[channel]),
                       peak[channel] / std::max(epsilon, rms),
                       step[channel] / std::max(epsilon, peak[channel]),
                       rms > 0.0001 ? periodicity() : 0.0,
                       samplesMeasured + peakOffset[channel] });
    samplesMeasured += frameSamples;
}

std::vector<Detection> Detector::finish()
{
    if (filled > 0)
    {
        for (int channel = 0; channel < inputChannels; ++channel)
            std::fill(inputs[channel].begin() + filled, inputs[channel].end(), 0.0);
        measureFrame(inputChannels);
        filled = 0;
    }

    std::vector<Detection> results;
    const int count = static_cast<int>(frames.size());
    if (count < 3)
        return results;

    // Use a high percentile of voiced levels as a reference without letting
    // clipping or one loud syllable set the threshold for the entire item.
    std::vector<double> voicedLevels;
    for (const auto& frame : frames)
        if (frame.periodicity > 0.70 && frame.level > -72.0)
            voicedLevels.push_back(frame.level);
    double reference = -30.0;
    if (!voicedLevels.empty())
    {
        auto percentile = voicedLevels.begin() + (voicedLevels.size() * 4 / 5);
        std::nth_element(voicedLevels.begin(), percentile, voicedLevels.end());
        reference = *percentile;
    }
    const double floor = std::clamp(reference - 43.0, -82.0, -54.0);
    std::vector<bool> impulse(frames.size());

    for (int i = 0; i < count; ++i)
    {
        const auto& f = frames[i];
        if (f.level < floor || f.crest < 4.2 || f.sharpness < 0.42 || f.high < 0.10)
            continue;
        const double before = i > 0 ? frames[i - 1].level : floor;
        const double after = i + 1 < count ? frames[i + 1].level : floor;
        const double isolation = f.level - 0.5 * (before + after);
        const double nearby = std::max(before, after);
        if (isolation < 4.0 || nearby > f.level + 2.0 || f.periodicity > 0.72)
            continue;

        const auto confidence = score(0.39 + 0.25 * unit((f.crest - 4.2) / 5.0)
                                     + 0.23 * unit((isolation - 4.0) / 14.0)
                                     + 0.13 * unit((f.sharpness - 0.42) / 0.7));
        const double centre = static_cast<double>(f.peakSample) / sampleRate;
        results.push_back({ std::max(0.0, centre - 0.006), centre + 0.009, Kind::click, confidence });
        impulse[i] = true;
    }

    const auto noisy = [&](int i)
    {
        const auto& frame = frames[i];
        return !impulse[i] && frame.level >= floor && frame.periodicity < 0.65 && frame.high > 0.045;
    };
    for (int first = 0; first < count;)
    {
        if (!noisy(first))
        {
            ++first;
            continue;
        }
        int last = first + 1;
        while (last < count && (noisy(last) || (last + 1 < count && noisy(last + 1)
                                              && !impulse[last] && frames[last].periodicity < 0.72)))
            ++last;

        const int length = last - first;
        const auto previousLevel = first > 0 ? frames[first - 1].level : floor;
        const auto nextLevel = last < count ? frames[last].level : floor;
        double mean = 0.0, high = 0.0, air = 0.0, peak = -240.0;
        for (int i = first; i < last; ++i)
        {
            const auto& frame = frames[i];
            mean += frame.level;
            high += frame.high;
            air += frame.air;
            peak = std::max(peak, frame.level);
        }
        mean /= length;
        high /= length;
        air /= length;
        const double edges = peak - std::max(previousLevel, nextLevel);
        const double shape = peak - mean;
        const double start = first * frameTime, end = last * frameTime;
        const bool touchesSpeech = (first > 0 && frames[first - 1].periodicity > 0.65 && previousLevel > mean - 9.0)
                                || (last < count && frames[last].periodicity > 0.65 && nextLevel > mean - 9.0);

        if (length >= 11 && length <= 125 && !touchesSpeech && edges > 4.0 && shape > 2.0
            && mean < reference + 1.0 && high < 0.45 && air < 0.14)
        {
            const auto confidence = score(0.42 + 0.16 * unit((length - 11.0) / 16.0)
                                         + 0.17 * unit((edges - 4.0) / 10.0)
                                         + 0.13 * unit((reference - mean) / 16.0)
                                         + 0.12 * unit((shape - 2.0) / 7.0));
            results.push_back({ start, end, Kind::breath, confidence });
        }
        else if (length >= 2 && length <= 10 && !touchesSpeech && edges > 7.0
                 && shape > 2.5 && high > 0.075 && mean < reference + 2.0)
        {
            const auto confidence = score(0.44 + 0.27 * unit((edges - 7.0) / 16.0)
                                         + 0.17 * unit((shape - 2.5) / 8.0)
                                         + 0.12 * unit((reference - mean) / 18.0));
            results.push_back({ start, end, Kind::mouthNoise, confidence });
        }
        first = last;
    }

    std::sort(results.begin(), results.end(), [](const Detection& a, const Detection& b) { return a.start < b.start; });
    return results;
}

std::vector<Range> mergeRanges(std::vector<Range> ranges)
{
    std::sort(ranges.begin(), ranges.end(), [](const Range& a, const Range& b) { return a.start < b.start; });
    std::vector<Range> merged;
    for (const auto& range : ranges)
    {
        if (range.end <= range.start)
            continue;
        if (!merged.empty() && range.start <= merged.back().end + 0.002)
            merged.back().end = std::max(merged.back().end, range.end);
        else
            merged.push_back(range);
    }
    return merged;
}
}
