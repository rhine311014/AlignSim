-- 20261209 ZJH 大视野拾取头标定 (FCLB=10) —— 枢视协议 v0.2
-- 拾取头带标定 Mark, 视觉下发走点, 大视野相机拍 Mark 做手眼标定
-- 使用前:
--   1. 「大视野拾取」页勾选「固定比例」, 弹出视图到相机前显示器并 F11 全屏
--   2. 标定 Mark 相对吸嘴的偏移不要为 0 (默认 X=20mm), 否则旋转标定求不出旋转中心
--   3. 枢视点「开始生产」, 再运行本脚本 (自动显示标定 Mark、隐藏产品)

local pv = require("pivot")

-- 20261209 ZJH 拾取工位默认用工位 2 (握手 D200, 结果 D2000), 与枢视里大视野拾取工位的工位号一致即可
local st = pv.station{
    no    = 2,
    stage = "pick",
    mode  = "pose",
}

SelectStage("pick")
-- 20261026 ZJH 把拾取头移到使【标定 Mark】正好落在视野正中央的位置
CenterPickCalibMark()
ShowPickCalibMark(true)
ShowProducts(false)

-- 20261025 ZJH pcall 包裹: 脚本被停止时仍能执行下面的显示恢复
local bRunOk, ok, nMoves, msg = pcall(st.run, st, {
    cmd       = pv.CMD.FCLB,
    p1        = 0,          -- 标定组 (对象)
    record    = true,
    name      = "FCLB_拾取头",
    timeoutMs = 60000,
})

-- 20261025 ZJH 恢复显示 (被停止时也执行, 避免产品一直隐藏)
ShowProducts(true)
ShowPickCalibMark(false)
if not bRunOk then
    Log("拾取头标定中断: " .. tostring(ok))
    return
end
Home()
Log(ok and ("拾取头标定完成, 共 " .. nMoves .. " 个点") or ("拾取头标定未完成: " .. msg))
