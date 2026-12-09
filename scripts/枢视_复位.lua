-- 20261209 ZJH 枢视复位 (FRST=1): 清视觉进行中的流程、逐件缓存、报警; 视觉回 1
local pv = require("pivot")

local arrStations = { 1, 2 }   -- 要复位的工位号

for _, nNo in ipairs(arrStations) do
    local st = pv.station{ no = nNo }
    local ans, err = st:request(pv.CMD.FRST, { timeoutMs = 5000 })
    if not ans then
        Log(string.format("工位%d 复位失败: %s", nNo, err))
    else
        Log(string.format("工位%d 复位: 回复码 %d, 回显 %d, 工位状态 %s", nNo, ans.code, ans.echo,
            pv.STATE_TEXT[ans.state] or tostring(ans.state)))
    end
end
