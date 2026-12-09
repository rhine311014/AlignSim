-- 20261209 ZJH 对位平台标定 (FCLB=10) —— 枢视协议 v0.2, 视觉主导九点 + 旋转
-- 流程: 发 10 → 视觉回 2 + 第一点目标 → 模拟器走 → 发 3 (MMVA) → … → 视觉回 1 完成 (失败回 3 原因 14)
-- 使用前:
--   1. 「对位模拟」页勾选「相机视图固定比例」, 把相机视图弹出到相机前的显示器并 F11 全屏, 之后不要再改比例/窗口
--   2. 「平台配置」页确认对位平台轴型 (XYD/UVW)
--   3. 枢视点「开始生产」(运行位 = 1), 再运行本脚本
-- 每个点记录到 <exe目录>/logs/标定_*_FCLB_对位平台.csv

local pv = require("pivot")

-- 20261209 ZJH 工位设置: 与枢视「PLC → 工位通信」页保持一致
local st = pv.station{
    no    = 1,          -- 工位号 (握手 D100, 结果 D1000)
    stage = "align",
    mode  = "pose",     -- 枢视按平台位姿 X Y θ 收发
}
local nCalibGroup = 0   -- 参数 1: 标定组 (0 / 1 对象, 2 目标)

-- 20261026 ZJH 标定时显示对位平台专用标定 Mark 并移到各相机视野中央 (隐藏目标/对象 Mark, 防止多 Mark 干扰视觉识别)
SelectStage("align")
ShowAlignCalibMark(true)
ShowAlignTarget(false)
ShowAlignObject(false)
CenterAlignCalibMark()

-- 20261025 ZJH pcall 包裹: 脚本被停止时仍能执行下面的显示恢复
local bRunOk, ok, nMoves, msg = pcall(st.run, st, {
    cmd       = pv.CMD.FCLB,
    p1        = nCalibGroup,
    record    = true,
    name      = "FCLB_对位平台",
    timeoutMs = 60000,  -- 标定每点视觉可能要拍多张, 给足时间
})

ShowAlignCalibMark(false)
ShowAlignTarget(true)
ShowAlignObject(true)
if not bRunOk then
    Log("对位平台标定中断: " .. tostring(ok))
    return
end
Home()

if ok then
    Log("对位平台标定完成, 共 " .. nMoves .. " 个点; 请在「对位模拟」页「标定真值」对照视觉结果")
else
    Log("对位平台标定未完成: " .. msg)
end
