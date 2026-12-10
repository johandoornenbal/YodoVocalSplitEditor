local section = "YodoVocalSplitEditor"
local request = reaper.GetExtState(section, "request")
if request == "" then
    reaper.ShowMessageBox("Open YODO Vocal Split Editor on a track, scan it, then click Split Accepted.",
        "YODO Vocal Split Editor", 0)
    return
end

local function report(message)
    reaper.SetExtState(section, "result", message, false)
end

local function build_plan(file, project)
    if file:read("*l") ~= "YODO_VOCAL_SPLIT_1" then return nil, "Invalid split request." end
    local track_guid = file:read("*l")
    local revision = tonumber(file:read("*l"))
    if revision ~= reaper.GetProjectStateChangeCount(project) or reaper.GetPlayStateEx(project) ~= 0 then
        return nil, "Stop transport and rescan the track before splitting."
    end

    local track
    for i = 0, reaper.CountTracks(project) - 1 do
        local candidate = reaper.GetTrack(project, i)
        if reaper.GetTrackGUID(candidate) == track_guid then
            track = candidate
            break
        end
    end
    if not track then return nil, "The scanned track is no longer available." end

    local items = {}
    for i = 0, reaper.CountTrackMediaItems(track) - 1 do
        local item = reaper.GetTrackMediaItem(track, i)
        local ok, guid = reaper.GetSetMediaItemInfo_String(item, "GUID", "", false)
        if ok then items[guid] = item end
    end

    local plan = {}
    local tolerance = 0.0005
    for line in file:lines() do
        local guid, start_text, end_text = line:match("^({[%x%-]+})\t([^\t]+)\t([^\t]+)$")
        local start_pos, end_pos = tonumber(start_text), tonumber(end_text)
        if not start_pos or not end_pos or start_pos ~= start_pos or end_pos ~= end_pos or start_pos >= end_pos then
            return nil, "Invalid range in split request."
        end
        local item = items[guid]
        if not item or (reaper.GetMediaItemInfo_Value(item, "C_LOCK") & 1) ~= 0
            or reaper.GetMediaItemInfo_Value(item, "B_MUTE") ~= 0 then
            return nil, "An audio item changed. Scan the track again."
        end
        local item_start = reaper.GetMediaItemInfo_Value(item, "D_POSITION")
        local item_end = item_start + reaper.GetMediaItemInfo_Value(item, "D_LENGTH")
        if start_pos < item_start - tolerance or end_pos > item_end + tolerance then
            return nil, "A detection no longer fits its audio item. Scan the track again."
        end
        local points = plan[item] or {}
        plan[item] = points
        for _, pos in ipairs({ start_pos, end_pos }) do
            if pos > item_start + tolerance and pos < item_end - tolerance then
                points[#points + 1] = pos
            end
        end
    end
    return plan
end

local project = reaper.EnumProjects(-1, "")
local file = io.open(request, "r")
if not file or not project then
    if file then file:close() end
    report("Could not open the split request in the active project.")
    return
end
local plan, error_message = build_plan(file, project)
file:close()
if not plan then
    report(error_message)
    return
end

local cuts = 0
for _, points in pairs(plan) do cuts = cuts + #points end
if cuts == 0 then
    report("The accepted ranges already sit on item boundaries.")
    return
end

local split_count = 0
reaper.Undo_BeginBlock2(project)
reaper.PreventUIRefresh(1)
local success = pcall(function()
    for item, points in pairs(plan) do
        -- The original item is always the left piece after each split.
        table.sort(points, function(a, b) return a > b end)
        local previous = math.huge
        for _, point in ipairs(points) do
            if previous - point > 0.0005 then
                if not reaper.SplitMediaItem(item, point) then error("Split failed") end
                split_count = split_count + 1
                previous = point
            end
        end
    end
end)
reaper.PreventUIRefresh(-1)
reaper.Undo_EndBlock2(project, "YODO split vocal artifacts", 4)
reaper.UpdateArrange()
if not success then
    report(split_count > 0 and "REAPER stopped partway through. Undo to restore the original items."
        or "REAPER could not split the audio item.")
else
    report(("Created %d split points. Audio remains on the track."):format(split_count))
end
