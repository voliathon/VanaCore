--[[
vana\relief.lua: Stone Relief's textures (Mods > Stone Relief). They don't ship with VanaCore: VanaStore's Downloads
page fetches them (/store downloads) into VanaCore's textures\stone-relief, and VanaCore unpacks them as the game starts
(src\core\relief_pack.hpp), so they show from the next start. Turning Stone Relief on without them opens VanaStore
there. Loaded by vana.lua with the shared table M: M.relief_on() is the switch turned on, M.relief_status() the panel's
Textures line.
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

-- the panel's Textures line
function M.relief_status()
    local now = zips()
    if now == '' then
        return store_loaded() and 'not downloaded: VanaStore > Downloads (/store downloads)'
            or 'not downloaded: get them from VanaStore\'s Downloads page'
    end
    if not on_at_start or now ~= seen_at_start then
        return 'downloaded; restart the game to see them'
    end
    return 'ready'
end
