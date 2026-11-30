--[[
vana\relief.lua: Stone Relief's textures (Mods > Stone Relief). They don't ship with VanaCore: VanaStore's Downloads
page fetches them (/store downloads) into VanaCore's textures\stone-relief, and VanaCore unpacks them as the game starts
(src\core\relief_pack.hpp), so they show from the next start. Turning Stone Relief on without them opens VanaStore
there. Loaded by vana.lua with the shared table M: M.relief_on() is the switch turned on, M.relief_status() the panel's
Textures state and its tone (draw.lua M.state_chip), M.relief_tip() what to do about it (nil with nothing to do).
--]]

local M = ...

local on_at_start = tonumber(vana.config.get('graphics', 'relief') or '') == 1 -- VanaCore read the textures at this start
local seen_at_start = nil                                                       -- the zips there were then

local function zips()
    local list = vana.fs.list(vana.paths.install .. '\\textures\\stone-relief', '.*\\.zip', 'files') or {}
    table.sort(list)
    return table.concat(list, '|')
end
seen_at_start = zips()

local function store_loaded()
    local ok, list = pcall(vana.addons.loaded)
    if ok and type(list) == 'table' then
        for _, a in ipairs(list) do
            if tostring(a.name):lower() == 'vanastore' then return true end
        end
    end
    return false
end

-- the switch turned on: without the textures, VanaStore's Downloads page (if VanaStore is here)
function M.relief_on()
    if zips() == '' and store_loaded() then
        vana.chat.run('/store downloads')
    end
end

-- the textures now: 'none', 'restart' (here, but not read at this start) or 'ready'
local function state()
    local now = zips()
    return now == '' and 'none' or (not on_at_start or now ~= seen_at_start) and 'restart' or 'ready'
end

-- the panel's Textures state
function M.relief_status()
    local now = state()
    if now == 'none' then
        return 'Not downloaded', 'danger'
    elseif now == 'restart' then
        return 'Restart needed', 'warning'
    end
    return 'Ready', 'success'
end

-- its tooltip
function M.relief_tip()
    local now = state()
    if now == 'none' then
        return store_loaded() and 'Get them from VanaStore > Downloads (/store downloads)' or "Get them from VanaStore's Downloads page"
    elseif now == 'restart' then
        return 'Downloaded: restart the game to see them'
    end
    return nil
end
