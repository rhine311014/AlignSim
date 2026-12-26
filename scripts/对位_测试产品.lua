-- 20261213 ZJH 对位测试产品 —— 一台相机拍整件, 测枢视各种对位方式 (枢视协议 v0.2)
-- 前提: 对位模拟页点「测试产品预设」(或 ShowAlignProduct(true)), 「铺满目标屏」弹到拍屏显示器, 已用 标定_FCLB_对位平台 标定过
-- 显示规则: 平时目标细框 + 对象实心同时显示 (看得出对没对到位); 拍照那一刻只留被拍的那件 (目标单拍画实心)
--   → 枢视对位工位必须设「分两次触发」(先 21 目标拍照, 再 32 对位)
-- 流程: 启用产品 → (shootTarget) 只显示目标 → 发 21 目标拍照 → 两件都显示
--       → 循环 N 次: 随机来料偏差 → 发 32 对位 (每次发请求前只留对象, 收到回复后两件都显示) → 记残差
--       → 打印每次残差、X/Y/θ 均值与 3σ (N ≥ 2), 最后一次残差回写 D9000 / D9002 / D9004 (Float)
--
-- 可改的全局变量 (在脚本页或调用前设, 不设用缺省):
--   TP_NO          工位号 (缺省 1: 握手 D100, 结果 D1000)
--   TP_MODE        "pose" 位姿 X Y θ (缺省) | "axes" 三轴值
--   TP_RELATIVE    true = 枢视工位设了「对位回偏移」(缺省 false)
--   TP_N           对位次数 (缺省 1)
--   TP_MAX_XY      随机来料偏差 ±mm (缺省 3)
--   TP_MAX_T       随机来料偏差 ±° (缺省 1.5)
--   TP_SHOT_MS     拍照前等多少毫秒 (让屏幕重绘 + 相机曝光, 缺省 200)
--   TP_SHOOT_TARGET 先拍目标 (缺省 true; 枢视已有目标、只想连跑对位时设 false)
--   TP_BEAT_MS     心跳超时 (缺省 3000; 0 = 不查心跳)

local pv = require("pivot")

local nNo = TP_NO or 1
local strMode = TP_MODE or "pose"
local bRelative = TP_RELATIVE or false
local nCount = TP_N or 1
local dMaxXY = TP_MAX_XY or 3.0
local dMaxT = TP_MAX_T or 1.5
local nShotMs = TP_SHOT_MS or 200
local bShootTarget = TP_SHOOT_TARGET
if bShootTarget == nil then bShootTarget = true end
local nBeatMs = TP_BEAT_MS or 3000

-- 20261213 ZJH 工位设置: 与枢视「PLC → 工位通信」页保持一致
local st = pv.station{
    no       = nNo,
    stage    = "align",
    mode     = strMode,
    relative = bRelative,
    beatMs   = nBeatMs,
}

-- 20261213 ZJH 显示切换: 只留目标 / 只留对象 / 两件都显示
local function showOnly(strWhich)
    ShowAlignTarget(strWhich == "target")
    ShowAlignObject(strWhich == "object")
end
local function showBoth()
    ShowAlignTarget(true)
    ShowAlignObject(true)
end

ShowAlignCalibMark(false)  -- 标定 Mark 别混进产品图里
ShowAlignProduct(true)
Log(string.format("对位测试产品: 工位%d 模式=%s 回偏移=%s 次数=%d 来料偏差 ±%.3f mm ±%.3f° 拍前等 %d ms",
    nNo, strMode, tostring(bRelative), nCount, dMaxXY, dMaxT, nShotMs))

-- 20261213 ZJH 第一步: 目标拍照 (21), 拍的时候只显示目标 (画实心)
if bShootTarget then
    showOnly("target")
    sleep(nShotMs)
    local ans, err = st:request(pv.CMD.FTGC)
    showBoth()
    if not ans then
        Log("目标拍照失败: " .. err)
        return
    end
    if ans.code ~= pv.REPLY.OK then
        Log(string.format("目标拍照 NG, 原因 %s", pv.reasonText(ans.reason)))
        return
    end
    Log(string.format("目标拍照 OK, 用时 %d ms", ans.ms))
end

-- 20261213 ZJH 第二步: 循环对位 N 次
local vecRes = {}  -- 每次残差 { dx, dy, dt, ok, moves }
for i = 1, nCount do
    if not IsLoopValid() then break end
    RandomObjectOffset(dMaxXY, dMaxT)
    local dx0, dy0, dt0 = GetAlignResidual()
    local ok, nMoves, msg = st:run{
        cmd = pv.CMD.FAAL,
        beforeShot = function(nSend)   -- 发 32 / 3 之前: 只留对象, 等屏幕重绘 + 曝光
            showOnly("object")
            sleep(nShotMs)
        end,
        afterShot = function(nSend, ans)  -- 收到回复: 两件都显示 (看对没对到位)
            showBoth()
        end,
    }
    local dx, dy, dt = GetAlignResidual()
    vecRes[#vecRes + 1] = { dx, dy, dt, ok, nMoves }
    Log(string.format("第 %d 次: 来料 (%.4f, %.4f, %.4f°) → %s, 移动 %d 次, 残差 dX=%.4f dY=%.4f dθ=%.4f°",
        i, dx0, dy0, dt0, ok and "完成" or ("未完成: " .. msg), nMoves, dx, dy, dt))
    if not ok then break end
end
showBoth()

-- 20261213 ZJH 统计: 均值与 3σ (样本标准差, N ≥ 2)
local n = #vecRes
if n > 0 then
    local arrNames = { "X", "Y", "θ" }
    for k = 1, 3 do
        local dSum = 0.0
        for _, r in ipairs(vecRes) do dSum = dSum + r[k] end
        local dMean = dSum / n
        if n >= 2 then
            local dSq = 0.0
            for _, r in ipairs(vecRes) do dSq = dSq + (r[k] - dMean) ^ 2 end
            local dSigma = math.sqrt(dSq / (n - 1))
            Log(string.format("残差 %s: 均值 %.4f  3σ %.4f  (%d 次)", arrNames[k], dMean, 3 * dSigma, n))
        else
            Log(string.format("残差 %s: %.4f", arrNames[k], dMean))
        end
    end
    -- 20261213 ZJH 最后一次残差回写 (Float) 到模拟器自用区 D9000 起, 与 对位_FAAL 一致
    local last = vecRes[n]
    SetFloat("D9000", last[1])
    SetFloat("D9002", last[2])
    SetFloat("D9004", last[3])
end
