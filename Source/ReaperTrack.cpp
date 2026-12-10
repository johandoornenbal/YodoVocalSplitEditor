#include "ReaperTrack.h"
#include "ReaperHostInterface.h"

#include <cmath>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>

class AudioAccessor;
class MediaItem;
class MediaItem_Take;
class MediaTrack;
class PCM_source;
class ReaProject;
struct _GUID;

namespace
{
constexpr auto section = "YodoVocalSplitEditor";
constexpr auto actionName = "Scripts/YODO/VocalSplitEditor/Yodo Split Vocal Artifacts.lua";
constexpr int blockSamples = 4096;
constexpr int sampleRate = vocals::Detector::sampleRate;
}

struct ReaperTrack::Host
{
    explicit Host(reaper::HostApplication* contextIn) : context(contextIn)
    {
        bind(currentProject, "EnumProjects");
        bind(valid, "ValidatePtr2");
        bind(revision, "GetProjectStateChangeCount");
        bind(playState, "GetPlayStateEx");
        bind(getTrackName, "GetTrackName");
        bind(trackGuid, "GetTrackGUID");
        bind(guidToString, "guidToString");
        bind(itemCount, "GetTrackNumMediaItems");
        bind(itemAt, "GetTrackMediaItem");
        bind(itemValue, "GetMediaItemInfo_Value");
        bind(itemString, "GetSetMediaItemInfo_String");
        bind(activeTake, "GetActiveTake");
        bind(isMidi, "TakeIsMIDI");
        bind(sourceOf, "GetMediaItemTake_Source");
        bind(channelCount, "GetMediaSourceNumChannels");
        bind(create, "CreateTakeAudioAccessor");
        bind(destroy, "DestroyAudioAccessor");
        bind(startTime, "GetAudioAccessorStartTime");
        bind(endTime, "GetAudioAccessorEndTime");
        bind(read, "GetAudioAccessorSamples");
        bind(cursor, "SetEditCurPos2");
        bind(resourcePath, "GetResourcePath");
        bind(registerScript, "AddRemoveReaScript");
        bind(run, "Main_OnCommandEx");
        bind(set, "SetExtState");
        bind(get, "GetExtState");
        bind(erase, "DeleteExtState");
    }

    ~Host() { context->release(); }

    template<typename Function>
    void bind(Function& target, const char* name)
    {
        target = reinterpret_cast<Function>(context->getReaperApi(name));
    }

    bool canScan() const
    {
        return currentProject && valid && revision && playState && getTrackName && trackGuid && guidToString
            && itemCount && itemAt && itemValue && itemString && activeTake && isMidi && sourceOf && channelCount
            && create && destroy && startTime && endTime && read && cursor;
    }

    bool canSplit() const { return resourcePath && registerScript && run && set && get && erase; }

    bool trackInActiveProject(ReaProject* project, MediaTrack* track) const
    {
        return project && track && currentProject(-1, nullptr, 0) == project
            && valid(project, track, "MediaTrack*");
    }

    reaper::HostApplication* context;
    ReaProject* (*currentProject)(int, char*, int) = nullptr;
    bool (*valid)(ReaProject*, void*, const char*) = nullptr;
    int (*revision)(ReaProject*) = nullptr;
    int (*playState)(ReaProject*) = nullptr;
    bool (*getTrackName)(MediaTrack*, char*, int) = nullptr;
    _GUID* (*trackGuid)(MediaTrack*) = nullptr;
    void (*guidToString)(const _GUID*, char*) = nullptr;
    int (*itemCount)(MediaTrack*) = nullptr;
    MediaItem* (*itemAt)(MediaTrack*, int) = nullptr;
    double (*itemValue)(MediaItem*, const char*) = nullptr;
    bool (*itemString)(MediaItem*, const char*, char*, bool) = nullptr;
    MediaItem_Take* (*activeTake)(MediaItem*) = nullptr;
    bool (*isMidi)(MediaItem_Take*) = nullptr;
    PCM_source* (*sourceOf)(MediaItem_Take*) = nullptr;
    int (*channelCount)(PCM_source*) = nullptr;
    AudioAccessor* (*create)(MediaItem_Take*) = nullptr;
    void (*destroy)(AudioAccessor*) = nullptr;
    double (*startTime)(AudioAccessor*) = nullptr;
    double (*endTime)(AudioAccessor*) = nullptr;
    int (*read)(AudioAccessor*, int, int, double, int, double*) = nullptr;
    void (*cursor)(ReaProject*, double, bool, bool) = nullptr;
    const char* (*resourcePath)() = nullptr;
    int (*registerScript)(bool, int, const char*, bool) = nullptr;
    void (*run)(int, int, ReaProject*) = nullptr;
    void (*set)(const char*, const char*, const char*, bool) = nullptr;
    const char* (*get)(const char*, const char*) = nullptr;
    void (*erase)(const char*, const char*, bool) = nullptr;
};

struct ReaperTrack::Scan::State
{
    struct Item
    {
        MediaItem_Take* take;
        juce::String guid;
        double position, length;
        int channels;
    };

    explicit State(std::shared_ptr<Host> hostIn)
        : host(std::move(hostIn)), accessor(nullptr, host->destroy) {}

    bool isCurrent() const
    {
        return host->trackInActiveProject(project, track) && host->revision(project) == revision;
    }

    bool fail(const juce::String& message)
    {
        failure = message;
        accessor.reset();
        candidates.clear();
        return true;
    }

    bool tick()
    {
        if (!isCurrent())
            return fail("The project changed. Scan the track again.");
        if (host->playState(project) != 0)
            return fail("Stop playback or recording before scanning.");

        const auto deadline = juce::Time::getMillisecondCounterHiRes() + 8.0;
        do
        {
            if (index >= items.size())
            {
                std::stable_sort(candidates.begin(), candidates.end(),
                                 [](const Candidate& a, const Candidate& b) { return a.event.start < b.event.start; });
                return true;
            }

            const auto& item = items[index];
            if (!accessor)
            {
                accessor.reset(host->create(item.take));
                if (!accessor)
                    return fail("REAPER could not read an audio take.");
                accessorStart = host->startTime(accessor.get());
                const auto duration = std::min(item.length, host->endTime(accessor.get()) - accessorStart);
                if (!std::isfinite(duration) || !std::isfinite(accessorStart) || duration <= 0.0)
                    return fail("REAPER returned an invalid take range.");
                itemSamples = static_cast<std::int64_t>(std::llround(duration * sampleRate));
                offset = 0;
                detector = {};
            }

            const auto count = static_cast<int>(std::min<std::int64_t>(blockSamples, itemSamples - offset));
            if (count > 0)
            {
                std::fill_n(buffer.data(), count * item.channels, 0.0);
                const auto result = host->read(accessor.get(), sampleRate, item.channels,
                                               accessorStart + static_cast<double>(offset) / sampleRate,
                                               count, buffer.data());
                if (result < 0)
                    return fail("REAPER reported an error while reading the take.");
                detector.append(buffer.data(), count, item.channels);
                offset += count;
            }
            if (offset >= itemSamples)
            {
                for (auto event : detector.finish())
                {
                    const double pad = event.kind == vocals::Kind::breath ? 0.015 : 0.006;
                    event.start = item.position + std::max(0.0, event.start - pad);
                    event.end = item.position + std::min(item.length, event.end + pad);
                    if (event.end - event.start >= 0.004)
                        candidates.push_back({ item.guid, event });
                }
                accessor.reset();
                completed += item.length;
                offset = 0;
                ++index;
            }
        }
        while (juce::Time::getMillisecondCounterHiRes() < deadline);
        return false;
    }

    std::shared_ptr<Host> host;
    std::unique_ptr<AudioAccessor, void (*)(AudioAccessor*)> accessor;
    ReaProject* project = nullptr;
    MediaTrack* track = nullptr;
    juce::String trackGuid, failure;
    int revision = 0;
    std::vector<Item> items;
    std::vector<Candidate> candidates;
    std::size_t index = 0;
    std::int64_t offset = 0, itemSamples = 0;
    double total = 0.0, completed = 0.0, accessorStart = 0.0;
    vocals::Detector detector;
    std::array<double, blockSamples * 2> buffer {};
};

ReaperTrack::ReaperTrack() = default;
ReaperTrack::~ReaperTrack() = default;

void ReaperTrack::setIHostApplication(Steinberg::FUnknown* context)
{
    std::shared_ptr<Host> next;
    void* interface = nullptr;
    if (context && context->queryInterface(reaper::hostId, &interface) == Steinberg::kResultOk && interface)
        next = std::make_shared<Host>(static_cast<reaper::HostApplication*>(interface));

    const juce::ScopedLock guard(lock);
    host = std::move(next);
}

std::shared_ptr<ReaperTrack::Host> ReaperTrack::getHost() const
{
    const juce::ScopedLock guard(lock);
    return host;
}

juce::String ReaperTrack::trackName() const
{
    const auto api = getHost();
    if (!api || !api->canScan())
        return {};
    auto* track = static_cast<MediaTrack*>(api->context->getReaperParent(1));
    auto* project = static_cast<ReaProject*>(api->context->getReaperParent(3));
    if (api->context->getReaperParent(2) || !api->trackInActiveProject(project, track))
        return {};
    char name[256] {};
    api->getTrackName(track, name, sizeof name);
    return name[0] != 0 ? juce::String::fromUTF8(name) : "Vocal track";
}

std::unique_ptr<ReaperTrack::Scan> ReaperTrack::startScan(juce::String& error) const
{
    const auto api = getHost();
    if (!api || !api->canScan())
    {
        error = "Open this VST3 as a REAPER track effect.";
        return {};
    }

    auto scan = std::make_unique<Scan::State>(api);
    scan->track = static_cast<MediaTrack*>(api->context->getReaperParent(1));
    scan->project = static_cast<ReaProject*>(api->context->getReaperParent(3));
    if (api->context->getReaperParent(2) || !api->trackInActiveProject(scan->project, scan->track))
    {
        error = "Open the plugin on the vocal track in the active REAPER project.";
        return {};
    }
    if (api->playState(scan->project) != 0)
    {
        error = "Stop playback or recording before scanning.";
        return {};
    }

    char trackId[64] {};
    const auto* guid = api->trackGuid(scan->track);
    if (guid)
        api->guidToString(guid, trackId);
    if (trackId[0] == 0)
    {
        error = "REAPER did not supply the track ID.";
        return {};
    }
    scan->trackGuid = trackId;
    scan->revision = api->revision(scan->project);
    for (int i = 0, count = api->itemCount(scan->track); i < count; ++i)
    {
        auto* item = api->itemAt(scan->track, i);
        if (!item || api->itemValue(item, "B_MUTE") != 0.0
            || (static_cast<int>(api->itemValue(item, "C_LOCK")) & 1) != 0)
            continue;
        auto* take = api->activeTake(item);
        auto* source = take && !api->isMidi(take) ? api->sourceOf(take) : nullptr;
        const int channels = source ? api->channelCount(source) : 0;
        const double position = api->itemValue(item, "D_POSITION");
        const double length = api->itemValue(item, "D_LENGTH");
        char itemId[64] {};
        if (channels <= 0 || !std::isfinite(position) || !std::isfinite(length) || length < 0.03
            || !api->itemString(item, "GUID", itemId, false) || itemId[0] == 0)
            continue;

        scan->items.push_back({ take, itemId, position, length, std::min(2, channels) });
        scan->total += length;
    }
    if (scan->items.empty())
    {
        error = "This track has no unlocked, unmuted audio items to scan.";
        return {};
    }
    return std::unique_ptr<Scan>(new Scan(std::move(scan)));
}

ReaperTrack::Scan::Scan(std::unique_ptr<State> next) : state(std::move(next)) {}
ReaperTrack::Scan::~Scan() = default;
bool ReaperTrack::Scan::tick() { return state->tick(); }
bool ReaperTrack::Scan::isCurrent() const { return state->isCurrent(); }
const juce::String& ReaperTrack::Scan::error() const { return state->failure; }
const std::vector<ReaperTrack::Candidate>& ReaperTrack::Scan::results() const { return state->candidates; }

double ReaperTrack::Scan::progress() const
{
    return std::clamp((state->completed + static_cast<double>(state->offset) / sampleRate) / state->total,
                      0.0, 1.0);
}

bool ReaperTrack::Scan::locate(double position) const
{
    if (!isCurrent())
        return false;
    state->host->cursor(state->project, std::max(0.0, position - 0.10), true, false);
    return true;
}

juce::String ReaperTrack::Scan::split(const std::vector<const Candidate*>& accepted)
{
    auto& s = *state;
    const auto& api = *s.host;
    if (!isCurrent())
        return "The project changed. Scan the track again.";
    if (api.playState(s.project) != 0)
        return "Stop playback or recording before splitting.";
    if (!api.canSplit())
        return "This REAPER version does not expose the split action API.";

    const auto* resource = api.resourcePath();
    if (!resource || *resource == 0)
        return "REAPER did not supply its resource folder.";
    const auto script = juce::File(juce::String::fromUTF8(resource)).getChildFile(actionName);
    if (!script.existsAsFile())
        return "Install the REAPER split action with --install-reaper-action.";
    const int command = api.registerScript(true, 0, script.getFullPathName().toRawUTF8(), true);
    if (command <= 0)
        return "REAPER could not register the split action.";

    std::map<juce::String, std::vector<vocals::Range>> byItem;
    for (const auto* candidate : accepted)
        byItem[candidate->itemGuid].push_back({ candidate->event.start, candidate->event.end });
    if (byItem.empty())
        return "Select at least one detection to split.";

    std::ostringstream data;
    data.imbue(std::locale::classic());
    data << "YODO_VOCAL_SPLIT_1\n" << s.trackGuid.toStdString() << '\n' << s.revision << '\n'
         << std::setprecision(17);
    for (auto& [item, ranges] : byItem)
        for (const auto& range : vocals::mergeRanges(std::move(ranges)))
            data << item.toStdString() << '\t' << range.start << '\t' << range.end << '\n';

    juce::TemporaryFile request(".txt");
    if (!request.getFile().replaceWithText(juce::String(data.str()), false, false, "\n"))
        return "Could not write the split request.";

    api.erase(section, "result", false);
    api.set(section, "request", request.getFile().getFullPathName().toRawUTF8(), false);
    api.run(command, 0, s.project);
    const auto result = juce::String::fromUTF8(api.get(section, "result"));
    api.erase(section, "request", false);
    api.erase(section, "result", false);
    return result.isNotEmpty() ? result : "The REAPER action did not return a result.";
}
