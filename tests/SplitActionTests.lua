local script = assert(arg[1])
local track_guid, other_track = "{1000-0000}", "{1000-0001}"
local target_guid = "{2000-0000}"

local function run_case(body, expected, cuts_expected, options)
    options = options or {}
    local project, undo, refresh, result = {}, 0, 0, nil
    local points = {}
    local target = { guid = target_guid, start = 12.0, finish = 14.0, locked = options.locked }
    local other = { guid = "{2000-0001}", start = 12.0, finish = 14.0 }
    local tracks = {
        { guid = other_track, items = { other } },
        { guid = track_guid, items = { target } },
    }
    local path = os.tmpname()
    local request = assert(io.open(path, "w"))
    request:write("YODO_VOCAL_SPLIT_1\n" .. track_guid .. "\n" .. (options.revision or 17) .. "\n" .. body)
    request:close()

    reaper = {
        EnumProjects = function() return project end,
        GetProjectStateChangeCount = function() return 17 end,
        GetPlayStateEx = function() return options.playing and 1 or 0 end,
        GetExtState = function() return path end,
        SetExtState = function(_, key, value)
            assert(key == "result")
            result = value
        end,
        CountTracks = function() return #tracks end,
        GetTrack = function(_, index) return tracks[index + 1] end,
        GetTrackGUID = function(track) return track.guid end,
        CountTrackMediaItems = function(track) return #track.items end,
        GetTrackMediaItem = function(track, index) return track.items[index + 1] end,
        GetSetMediaItemInfo_String = function(item) return true, item.guid end,
        GetMediaItemInfo_Value = function(item, key)
            if key == "C_LOCK" then return item.locked and 1 or 0 end
            if key == "B_MUTE" then return 0 end
            if key == "D_POSITION" then return item.start end
            if key == "D_LENGTH" then return item.finish - item.start end
            error("Unexpected item property")
        end,
        Undo_BeginBlock2 = function(p)
            assert(p == project and undo == 0)
            undo = 1
        end,
        Undo_EndBlock2 = function(p)
            assert(p == project and undo == 1 and refresh == 0)
            undo = 2
        end,
        PreventUIRefresh = function(change) refresh = refresh + change end,
        SplitMediaItem = function(item, position)
            assert(undo == 1 and refresh == 1)
            assert(item == target and position > item.start and position < item.finish)
            if options.failSecond and #points == 1 then return nil end
            points[#points + 1] = position
            local right = { start = position, finish = item.finish }
            item.finish = position
            return right
        end,
        UpdateArrange = function() assert(undo == 2) end,
    }
    local ok, err = pcall(dofile, script)
    os.remove(path)
    assert(ok, err)
    assert(result and result:find(expected, 1, true), result)
    assert(#points == #cuts_expected)
    for i, cut in ipairs(cuts_expected) do assert(cut == points[i]) end
    assert(undo == (#points > 0 and 2 or 0) and refresh == 0)
    assert(other.finish == 14.0)
end

local function row(start_pos, end_pos, guid)
    return string.format("%s\t%s\t%s\n", guid or target_guid, start_pos, end_pos)
end

run_case(row(12, 12.3) .. row(13, 13.2), "Created 3 split points", { 13.2, 13, 12.3 })
run_case(row(12, 14), "already sit on item boundaries", {})
run_case(row(12.5, 13) .. row(13, 13.5, "{2000-0001}"), "An audio item changed", {})
run_case(row(11, 13), "no longer fits", {})
run_case(row(12.5, 13), "An audio item changed", {}, { locked = true })
run_case(row(12.5, 13), "Stop transport and rescan", {}, { revision = 16 })
run_case(row(12.5, 13), "Stop transport and rescan", {}, { playing = true })
run_case(row(12.5, 13), "Undo to restore", { 13 }, { failSecond = true })
