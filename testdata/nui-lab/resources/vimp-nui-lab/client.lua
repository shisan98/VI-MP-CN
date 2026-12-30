local mode = 'off'
local sequence = 0
local keyCount = 0
local resource = GetCurrentResourceName()

local function publish()
    sequence = sequence + 1
    SendNUIMessage({
        kind = 'nui-lab:state',
        mode = mode,
        sequence = sequence,
        keyCount = keyCount,
        resource = resource,
    })
end

local function setMode(nextMode)
    mode = nextMode
    SetNuiFocusKeepInput(mode == 'keep' or mode == 'cursor')
    SetNuiFocus(mode == 'focus' or mode == 'keep', mode ~= 'off')
    publish()
end

RegisterCommand('nui_lab', function(_, args)
    local requested = args[1] or 'focus'
    if requested ~= 'focus' and requested ~= 'keep' and requested ~= 'cursor' and requested ~= 'off' then
        print('[nui-lab] Usage: nui_lab [focus|keep|cursor|off]')
        return
    end
    setMode(requested)
    print(('[nui-lab] mode=%s sequence=%d'):format(mode, sequence))
end, false)

RegisterCommand('nui_lab_probe', function()
    keyCount = keyCount + 1
    publish()
end, false)
RegisterKeyMapping('nui_lab_probe', 'NUI lab input probe', 'keyboard', 'F7')

RegisterNUICallback('ready', function(_, cb)
    cb({ok = true, resource = resource})
    publish()
end)

RegisterNUICallback('ping', function(data, cb)
    local id = type(data) == 'table' and data.id or nil
    if type(id) ~= 'number' or id < 1 or id > 1000000 or id % 1 ~= 0 then
        cb({ok = false})
        return
    end
    cb({ok = true, id = id, resource = resource})
    publish()
end)

RegisterNUICallback('release', function(_, cb)
    setMode('off')
    cb({ok = true})
end)

AddEventHandler('onClientResourceStop', function(stopped)
    if stopped ~= resource then return end
    SetNuiFocusKeepInput(false)
    SetNuiFocus(false, false)
end)
