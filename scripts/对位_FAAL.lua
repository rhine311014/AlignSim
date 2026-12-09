-- 20261209 ZJH 对位 (FAAL=32) —— 枢视协议 v0.2
-- 不循环: 视觉回 1 + 第 1 件目标, 模拟器走到目标就结束; 循环: 视觉回 2 + 目标 → 走 → 发 3 (MMVA) → 复检 → … → 回 1
-- 是否循环由枢视工位的「循环对位」设置决定, 本脚本两种都能跑
-- 先用「对位模拟」页的"随机偏差"模拟来料偏差; 结束时打印模拟器算出的真实残差

local pv = require("pivot")

-- 20261209 ZJH 工位设置: 与枢视「PLC → 工位通信」页保持一致
local st = pv.station{
    no       = 1,         -- 工位号 (握手 D100, 结果 D1000)
    stage    = "align",
    mode     = "pose",    -- 枢视按平台位姿 X Y θ 收发; 视觉按三轴值算时改 "axes"
    relative = false,     -- 工位设成「对位回偏移」时改 true
}

local dx0, dy0, dt0 = GetAlignResidual()
Log(string.format("对位前残差 dX=%.4f dY=%.4f dθ=%.4f", dx0, dy0, dt0))

local ok, nMoves = st:run{ cmd = pv.CMD.FAAL }

local dx, dy, dt = GetAlignResidual()
Log(string.format("FAAL %s, 移动 %d 次, 残差 dX=%.4f dY=%.4f dθ=%.4f", ok and "完成" or "未完成", nMoves, dx, dy, dt))
-- 20261209 ZJH 残差回写 (Float) 到模拟器自用区 D9000 起, 不占工位地址块 (D100n / D1000n)
SetFloat("D9000", dx)
SetFloat("D9002", dy)
SetFloat("D9004", dt)
