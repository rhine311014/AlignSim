-- 20261210 ZJH 枢视「拍完先放行」节拍对比 (检测 FINS=86)
-- 枢视工位开了「拍完先放行」时: 图一拍完就把工位状态 (H+30) 写成 4「已拍完, 可以移走」, 算完再回复
-- 本脚本连续检测 N 件, 每件之后模拟 PLC 换料 (mechMs), 分两轮对比:
--   不放行: 发 86 → 等回复 → 换料 → 下一件              (每件 ≈ 拍完 + 计算 + 握手 + 换料)
--   放行:   发 86 → 见状态 4 就开始换料 → 等回复 → 换料走完 → 下一件 (每件 ≈ 拍完 + max(换料, 计算 + 握手))
-- 枢视没开放行 (看不到 4) 时, 放行轮自动退回「回复后再换料」, 两轮节拍相同
-- 参数可在前面用全局变量覆盖 (测试用): RS_NO / RS_COUNT / RS_MECH / RS_POS / RS_ROUNDS / RS_BEAT
local pv = require("pivot")

local st = pv.station{
    no        = RS_NO or 1,      -- 检测站工位号
    maxPieces = 1,               -- 最多件数 (必须与枢视一致)
    dataSlots = 32,              -- 数据格数
    beatMs    = RS_BEAT or 3000, -- 心跳超时 (0 = 不查)
}
local nCount = RS_COUNT or 20            -- 每轮检测几件
local nMechMs = RS_MECH or 200           -- 模拟换料 / 移料时间 (ms)
local nPosition = RS_POS or 0            -- 位置号 (0 = 全部)
local strRounds = RS_ROUNDS or "both"    -- "both" 两轮对比 | "off" 只跑不放行 | "on" 只跑放行

-- 20261210 ZJH 等到某个时刻 (可被停止打断); 返回 false 表示脚本被停止
local function waitUntil(nTick)
    while TickMs() < nTick do
        if not IsLoopValid() then return false end
        sleep(math.min(10, nTick - TickMs()))
    end
    return true
end

-- 20261210 ZJH 跑一轮; bRelease = 见 4 就开始换料。返回统计表或 nil, msg
local function round(bRelease)
    local t0 = TickMs()
    local nShotSum, nShotCount, nAnsSum, nNg = 0, 0, 0, 0
    for i = 1, nCount do
        if not IsLoopValid() then return nil, "脚本被停止" end
        local nMechStart = nil  -- 换料开始的时刻
        local ans, err = st:request(pv.CMD.FINS, {
            p1 = nPosition,
            onShot = function()
                if bRelease then nMechStart = TickMs() end  -- 放行: 拍完就开始换料
            end,
        })
        if not ans then return nil, string.format("第 %d 件: %s", i, err) end
        if ans.code ~= pv.REPLY.OK then nNg = nNg + 1 end
        nAnsSum = nAnsSum + ans.ms
        if ans.shotMs then
            nShotSum = nShotSum + ans.shotMs
            nShotCount = nShotCount + 1
        end
        -- 20261210 ZJH 换料: 放行时从看到 4 起算 (可能已经走完), 否则从回复起算
        if not waitUntil((nMechStart or TickMs()) + nMechMs) then return nil, "脚本被停止" end
    end
    local nTotal = TickMs() - t0
    return {
        takt = nTotal / nCount,                                         -- 平均每件节拍
        ans = nAnsSum / nCount,                                         -- 平均发出到回复
        shot = nShotCount > 0 and nShotSum / nShotCount or nil,         -- 平均发出到拍完 (没看到 4 为 nil)
        shotCount = nShotCount,                                         -- 看到 4 的件数
        ng = nNg,                                                       -- NG 件数
    }
end

-- 20261210 ZJH 打印一轮
local function report(strName, r)
    Log(string.format("%s: %d 件, 平均节拍 %.1f ms, 发出到回复 %.1f ms, 发出到拍完 %s (看到 4 的 %d 件), NG %d",
        strName, nCount, r.takt, r.ans, r.shot and string.format("%.1f ms", r.shot) or "无", r.shotCount, r.ng))
end

local ok, msg = st:waitReady(5000)
if not ok then
    Log(msg)
    return
end
Log(string.format("工位%d 检测 %d 件 × %s, 换料 %d ms, 位置 %d", st.no, nCount,
    strRounds == "both" and "两轮" or "一轮", nMechMs, nPosition))

local rOff, rOn
if strRounds ~= "on" then
    local r, err = round(false)
    if not r then Log("不放行轮失败: " .. err) return end
    rOff = r
    report("不放行", rOff)
end
if strRounds ~= "off" then
    local r, err = round(true)
    if not r then Log("放行轮失败: " .. err) return end
    rOn = r
    report("放行", rOn)
    if rOn.shotCount == 0 then
        Log("没看到状态 4: 枢视这个工位没开「拍完先放行」, 或指令 / 工位不适用 (对位、拾取不放行)")
    end
end
if rOff and rOn then
    Log(string.format("放行每件省 %.1f ms (%.0f%%)", rOff.takt - rOn.takt, 100 * (rOff.takt - rOn.takt) / rOff.takt))
end
RS_RESULT = { off = rOff, on = rOn }  -- 20261210 ZJH 留给测试读
