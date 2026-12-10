#pragma once

#include <pluginterfaces/base/funknown.h>

namespace reaper
{
// REAPER SDK, sdk/reaper_vst3_interfaces.h
class HostApplication : public Steinberg::FUnknown
{
public:
    virtual void* PLUGIN_API getReaperApi(Steinberg::CStringA) = 0;
    virtual void* PLUGIN_API getReaperParent(Steinberg::uint32) = 0;
    virtual void* PLUGIN_API reaperExtended(Steinberg::uint32, void*, void*, void*) = 0;
};

inline constexpr Steinberg::TUID hostId = INLINE_UID(0x79655E36, 0x77EE4267, 0xA573FEF7, 0x4912C27C);
}
