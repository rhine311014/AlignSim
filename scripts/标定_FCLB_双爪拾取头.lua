-- 20261209 ZJH 双爪拾取头手眼标定 (FCLB=10) —— 枢视协议 v0.2
-- 先后标定 1 号爪、2 号爪: 标定 Mark 挂到该爪 → 居中到视野中央 → 走完 9 点 + 旋转
-- 枢视协议没有「爪号」参数 (标定只认参数 1 = 标定组), 两个爪按两个工位标:
--   1 号爪 → 工位 2 (D200 / D2000), 2 号爪 → 工位 3 (D300 / D3000); 枢视里建两个工位分别对应
-- 参数 2 额外写爪号, 只作记录 (枢视不读)

local pv = require("pivot")

local arrStationNo = { 2, 3 }   -- 第 n 个爪对应的工位号

SelectStage("pick")
ShowProducts(false)
ShowPickCalibMark(true)

local bAllOk = true
for nNozzle = 1, 2 do
    if not IsLoopValid() then break end
    Log(string.format("==== 开始标定 %d 号爪 (工位 %d) ====", nNozzle, arrStationNo[nNozzle]))
    SetPickCalibMount(nNozzle)      -- 将标定 Mark 挂到第 nNozzle 号爪上
    CenterPickCalibMark()           -- 自动移到视野正中央
    sleep(200)
    local st = pv.station{ no = arrStationNo[nNozzle], stage = "pick", mode = "pose" }
    local bRunOk, ok, _, msg = pcall(st.run, st, {
        cmd       = pv.CMD.FCLB,
        p1        = 0,
        p2        = nNozzle,
        record    = true,
        name      = string.format("FCLB_拾取头_%d号爪", nNozzle),
        timeoutMs = 60000,
    })
    if not bRunOk or not ok then
        Log(string.format("%d 号爪标定未完成: %s", nNozzle, tostring(bRunOk and msg or ok)))
        bAllOk = false
        break
    end
end

ShowPickCalibMark(false)
ShowProducts(true)
SetPickCalibMount(0)
Home()
Log(bAllOk and "双爪标定完成" or "双爪标定中止")
