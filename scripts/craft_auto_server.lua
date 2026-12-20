-- Locally disable this packet while keeping the login module loaded.
local craftAutoEnabled = true
local Module = ModuleBase:createModule('craft_auto_server')

function Module:onLogin(player)
    if not Char.IsPlayer(player) or Char.IsDummy(player) then return end
    Protocol.Send(player, 'craftAuto', craftAutoEnabled and '1' or '0')
end

function Module:onLoad()
    self:regCallback('LoginEvent', Func.bind(self.onLogin, self))
end

return Module