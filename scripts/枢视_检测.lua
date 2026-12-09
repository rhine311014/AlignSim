-- 20261209 ZJH 枢视检测 (FINS=86): 参数 1 = 位置号 (0 = 全部位置)
-- 视觉回 1 OK / 3 NG + 原因码 + 缺陷码 + 数据格 (测量值 / CPK, 按流程顺序); 本脚本逐格打印
local pv = require("pivot")

local st = pv.station{
    no        = 1,      -- 检测站工位号
    maxPieces = 1,      -- 最多件数 (数据区起点 = 2 + 4 × 最多件数, 必须与枢视一致)
    dataSlots = 32,     -- 数据格数
    decData   = 3,      -- 数据小数位
}
local nPosition = 0     -- 位置号 (0 = 全部)
local nTimes = 1        -- 连续检测几次

for i = 1, nTimes do
    if not IsLoopValid() then break end
    local ans, err = st:request(pv.CMD.FINS, { p1 = nPosition })
    if not ans then
        Log("检测失败: " .. err)
        break
    end
    Log(string.format("第 %d 次检测: %s, 原因 %s, 缺陷码 %d, 数据 %d 格, 用时 %d ms", i,
        ans.code == pv.REPLY.OK and "OK" or "NG", pv.reasonText(ans.reason), ans.defect, #ans.data, ans.ms))
    for k, v in ipairs(ans.data) do
        Log(string.format("  格 %d = %.4f", k, v))
    end
end
