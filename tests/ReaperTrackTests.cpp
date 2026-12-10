#include "ReaperTrack.h"
#include "ReaperHostInterface.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

class ReaProject {};
class MediaTrack {};
class MediaItem_Take {};
class PCM_source {};
class AudioAccessor {};
class MediaItem {};
struct _GUID {};

namespace
{
constexpr double itemPosition = 12.0, itemLength = 1.0, clickOffset = 0.53;
ReaProject project;
MediaTrack track;
MediaItem item;
MediaItem_Take take;
PCM_source source;
AudioAccessor accessor;
_GUID trackId;
int revision = 4;
int destroyCalls = 0;
double accessorOrigin = 0.0, cursorPosition = 0.0;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

class Host final : public reaper::HostApplication
{
public:
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID iid, void** out) override
    {
        if (std::memcmp(iid, reaper::hostId, sizeof reaper::hostId) != 0)
            return Steinberg::kNoInterface;
        *out = this;
        addRef();
        return Steinberg::kResultOk;
    }

    Steinberg::uint32 PLUGIN_API addRef() override { return ++refs; }
    Steinberg::uint32 PLUGIN_API release() override { return --refs; }

    void* PLUGIN_API getReaperApi(Steinberg::CStringA name) override
    {
        // Decay stateless lambdas to function pointers matching the REAPER SDK.
        const auto address = [](auto fn) { return reinterpret_cast<void*>(+fn); };
        const juce::String api(name);
        if (api == "EnumProjects") return address([](int, char*, int) { return &project; });
        if (api == "ValidatePtr2") return address([](ReaProject* p, void* ptr, const char*)
            { return p == &project && ptr == &track; });
        if (api == "GetProjectStateChangeCount") return address([](ReaProject*) { return revision; });
        if (api == "GetPlayStateEx") return address([](ReaProject*) { return 0; });
        if (api == "GetTrackName") return address([](MediaTrack*, char* text, int)
            { std::strcpy(text, "Lead Vocal"); return true; });
        if (api == "GetTrackGUID") return address([](MediaTrack*) { return &trackId; });
        if (api == "guidToString") return address([](const _GUID*, char* text) { std::strcpy(text, "{1-0}"); });
        if (api == "GetTrackNumMediaItems") return address([](MediaTrack*) { return 1; });
        if (api == "GetTrackMediaItem") return address([](MediaTrack*, int) { return &item; });
        if (api == "GetMediaItemInfo_Value") return address([](MediaItem*, const char* key)
        {
            if (std::strcmp(key, "D_POSITION") == 0) return itemPosition;
            if (std::strcmp(key, "D_LENGTH") == 0) return itemLength;
            return 0.0;
        });
        if (api == "GetSetMediaItemInfo_String") return address([](MediaItem*, const char*, char* text, bool)
            { std::strcpy(text, "{2-0}"); return true; });
        if (api == "GetActiveTake") return address([](MediaItem*) { return &take; });
        if (api == "TakeIsMIDI") return address([](MediaItem_Take*) { return false; });
        if (api == "GetMediaItemTake_Source") return address([](MediaItem_Take*) { return &source; });
        if (api == "GetMediaSourceNumChannels") return address([](PCM_source*) { return 1; });
        if (api == "CreateTakeAudioAccessor") return address([](MediaItem_Take*) { return &accessor; });
        if (api == "DestroyAudioAccessor") return address([](AudioAccessor*) { ++destroyCalls; });
        if (api == "GetAudioAccessorStartTime") return address([](AudioAccessor*) { return accessorOrigin; });
        if (api == "GetAudioAccessorEndTime") return address([](AudioAccessor*) { return accessorOrigin + itemLength; });
        if (api == "GetAudioAccessorSamples")
            return address([](AudioAccessor*, int rate, int, double time, int count, double* output)
            {
                const auto offset = std::llround((time - accessorOrigin) * rate);
                if (offset < 0 || offset + count > std::llround(itemLength * rate))
                    return -1;
                const auto click = std::llround(clickOffset * rate);
                for (int i = 0; i < count; ++i)
                    output[i] = offset + i == click ? 0.5 : 0.0;
                return 1;
            });
        if (api == "SetEditCurPos2") return address([](ReaProject*, double time, bool, bool) { cursorPosition = time; });
        return nullptr;
    }

    void* PLUGIN_API getReaperParent(Steinberg::uint32 kind) override
    {
        if (kind == 1) return &track;
        if (kind == 2 && takeFx) return &take;
        if (kind == 3) return &project;
        return nullptr;
    }

    void* PLUGIN_API reaperExtended(Steinberg::uint32, void*, void*, void*) override { return nullptr; }
    Steinberg::uint32 refs = 1;
    bool takeFx = false;
};

void checkHost()
{
    Host host;
    {
        ReaperTrack link;
        juce::String error;
        require(!link.startScan(error), "Scan must require the REAPER host interface");
        link.setIHostApplication(&host);
        require(link.trackName() == "Lead Vocal", "Did not bind to the plugin's parent track");
        host.takeFx = true;
        require(!link.startScan(error), "Take FX must not scan the enclosing track");
        host.takeFx = false;

        for (auto origin : { 0.0, itemPosition })
        {
            accessorOrigin = origin;
            auto scan = link.startScan(error);
            require(scan != nullptr, "Could not start offline take scan");
            while (!scan->tick()) {}
            require(scan->error().isEmpty() && scan->results().size() == 1, "Offline scan did not find one click");
            const auto& candidate = scan->results().front();
            const auto position = itemPosition + clickOffset;
            require(candidate.itemGuid == "{2-0}" && candidate.event.kind == vocals::Kind::click
                    && candidate.event.start < position && candidate.event.end > position,
                    "Detection was not assigned to its item at the correct project time");
            require(scan->locate(candidate.event.start) && cursorPosition < candidate.event.start,
                    "Locate did not move the project cursor");
            ++revision;
            require(!scan->isCurrent() && !scan->locate(position),
                    "A project change must invalidate the results");
        }
        require(destroyCalls == 2, "Audio accessors must be destroyed at the end of each scan");
    }
    require(host.refs == 1, "Host interface reference leaked");
}
}

int main()
{
    try
    {
        checkHost();
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
