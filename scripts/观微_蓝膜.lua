-- 20261126 ZJH 观微（Guanwei）蓝膜联调脚本（观微 docs/09-P5-蓝膜.md 第 7、9 节）：AlignSim 扮演 PLC 和 X、Y 轴
--
-- 机构：相机和吸嘴装在同一个移动头上跟着 X、Y 轴走。这里拿「大视野拾取」的拾取头当这根 X、Y 轴：
--   脚本 MoveTo 到位后把轴位写进观微的「当前轴位」，再发指令；观微回的坐标脚本照着走。
-- 图从哪来：观微那边的相机选“合成图：蓝膜阵列（…跟着 PLC 的当前轴位出图）”，它按脚本写的轴位画相机视野里的那一块
--   （AlignSim 的大视野拾取画面是固定相机、随机摆的产品，画不了规则阵列，也不会跟着头移动，所以不拍屏）。
--   接真相机、真机台时把下面的阵列位置改成现场的，流程一样。
--
-- 观微的寄存器（每个工位一块，偏移相对工位基址；都能在观微的寄存器表里改）：
--   PLC 写：+0 触发、+2 指令码、+4 参数 1（32 位）、+6 参数 2（32 位）、+8 起序列号（阵列拍照位当片号）、
--           +18 当前轴位 X、+20 当前轴位 Y（32 位，×1000）
--   视觉写：+48 状态、+49 心跳、+50 视觉触发、+52 回显、+54 结果码、+56 起回复数据（32 位一个）：
--           标定“请走到”、拍角 = X、Y；取下一颗 = 晶粒号、X、Y、剩几颗
-- 指令：20 标定开始、21 走位完成、22 拍角（参数 2 = 角号）、30 取下一颗、31 取失败（参数 2 = 晶粒号）
-- 结果码：1 成功、3 取完了、101 请走到；−2 参数错、−5 没走到位、−6 没找到 / 贴边、−7 核对没过、−8 阵列没定好
--
-- 可改的全局变量（在脚本页或调用前设）：
--   GW_BASE       工位基址（缺省 100）
--   GW_SHOT       阵列拍照位的拍照号（缺省 1）
--   GW_CALIB      做不做九点标定（缺省 true；false 时直接拍角，要观微里已经标定过）
--   GW_MARK_X/Y   标定 Mark 在视野中间时的轴位（缺省 10, 40）
--   GW_ROWS/COLS  阵列几行几列（缺省 10, 20；要和观微品种里填的一样）
--   GW_FIRST_X/Y  相机对着第 1 行第 1 列那颗时的轴位（缺省 30, 40）
--   GW_PITCH_COL  列距 mm（缺省 1.2，列号往 +X 增）；GW_PITCH_ROW 行距 mm（缺省 1.0，行号往 −Y 增）
--   GW_TILT_DEG   阵列歪了多少度（缺省 0；只用来算真值比对）
--   GW_NOZZLE_X/Y 吸嘴相对相机视野中心的偏移（缺省 0, 0；要和观微标定页填的一样，只用来算真值）
--   GW_INSET      拍角时相机往阵列里面偏多少 mm（缺省 1.5：角上那颗不在正中间，离视野边也够远）
--   GW_CHECK4     拍不拍第 4 个角（缺省 true；要和观微拍照位设置里的“拍第 4 个角核对”一样）
--   GW_FAIL_EVERY 每隔多少颗报一次取失败（缺省 0 = 不报）
--   GW_LIMIT      最多取多少颗就停（缺省 0 = 取完为止）
--   GW_TOL        坐标和真值最多差多少 mm 算对（缺省 0.05）
--   GW_WAFER      片号（缺省空 = 观微用日期_时间）
--   GW_TIMEOUT    每条等视觉多久（毫秒，缺省 8000）
--   GW_WAIT_RUN   标定完等观微进生产最多等多少秒（缺省 120）：观微没标定不让开始生产，标定完要人点〔开始〕
--   GW_PACE       每走完一步（标定一个点、一个角、一颗）停多少毫秒（缺省 0；演示给人看时设 300 上下）
--   GW_CSV        结果写到哪个文件（缺省 当前目录下 guanwei_bluefilm.csv）
-- 结束时日志打印汇总，同时写进 CSV 的最后一行（“# 汇总：…”）

local nBase = GW_BASE or 100
local nShot = GW_SHOT or 1
local bCalib = GW_CALIB ~= false
local dMarkX, dMarkY = GW_MARK_X or 10, GW_MARK_Y or 40
local nRows, nCols = GW_ROWS or 10, GW_COLS or 20
local dFirstX, dFirstY = GW_FIRST_X or 30, GW_FIRST_Y or 40
local dPitchCol, dPitchRow = GW_PITCH_COL or 1.2, GW_PITCH_ROW or 1.0
local dTilt = math.rad(GW_TILT_DEG or 0)
local dNozzleX, dNozzleY = GW_NOZZLE_X or 0, GW_NOZZLE_Y or 0
local dInset = GW_INSET or 1.5
local bCheck4 = GW_CHECK4 ~= false
local nFailEvery = GW_FAIL_EVERY or 0
local nLimit = GW_LIMIT or 0
local dTol = GW_TOL or 0.05
local strWafer = GW_WAFER or ""
local nTimeout = GW_TIMEOUT or 8000
local nWaitRun = GW_WAIT_RUN or 120
local strCsv = GW_CSV or "guanwei_bluefilm.csv"  -- 文件名用英文：Lua 的 io.open 按本机代码页打开，中文名会乱码
local nScale = 1000                              -- 轴位、坐标 ×1000（观微 PLC 设置里的小数位 3）
local nPace = GW_PACE or 0

-- 演示时每走完一步停一下，人看得清
local function pace()
    if nPace > 0 then sleep(nPace) end
end

-- 相对基址的寄存器名
local function reg(nOffset)
    return string.format("D%d", nBase + nOffset)
end

-- 毫米 → 寄存器里的整数（四舍五入）
local function toReg(dMm)
    return math.floor(dMm * nScale + 0.5)
end

-- 列号增大、行号增大的方向（阵列第 1 行第 1 列在左上、一行沿 X 排；歪 dTilt）
local dUx, dUy = math.cos(dTilt), math.sin(dTilt)
local dVx, dVy = math.sin(dTilt), -math.cos(dTilt)

-- 第 r 行第 c 列那颗：相机对着它时的轴位（真值）
local function diePos(r, c)
    return dFirstX + (c - 1) * dPitchCol * dUx + (r - 1) * dPitchRow * dVx,
           dFirstY + (c - 1) * dPitchCol * dUy + (r - 1) * dPitchRow * dVy
end

-- 第 r 行第 c 列那颗的吸嘴轴位（真值）：相机对着它的轴位 − 吸嘴偏移
local function dieNozzle(r, c)
    local x, y = diePos(r, c)
    return x - dNozzleX, y - dNozzleY
end

-- 走到 (x, y)，停稳后把实到轴位写进「当前轴位」
local function moveAndReport(x, y)
    MoveTo(x, y, 0)
    sleep(50)
    local ax, ay = GetAxes()
    SetInt32(reg(18), toReg(ax))
    SetInt32(reg(20), toReg(ay))
    return ax, ay
end

-- 发一条指令并等回复：返回 ok, 结果码, {四个回复数据}, 用时 ms, 说明
local function send(nCode, nParam1, nParam2)
    local t0 = TickMs()
    SetInt32(reg(4), nParam1 or 0)
    SetInt32(reg(6), nParam2 or 0)
    SetInt16(reg(2), nCode)
    SetInt16(reg(0), 1)
    while GetInt16(reg(0)) ~= 0 do
        if not IsLoopValid() then return false, 0, {}, 0, "脚本被停止" end
        if TickMs() - t0 > nTimeout then return false, 0, {}, TickMs() - t0, "视觉没受理（触发没被清）" end
        sleep(1)
    end
    while GetInt16(reg(50)) ~= 1 do
        if not IsLoopValid() then return false, 0, {}, 0, "脚本被停止" end
        if TickMs() - t0 > nTimeout then return false, 0, {}, TickMs() - t0, "视觉触发没置 1" end
        sleep(1)
    end
    local nEcho = GetInt16(reg(52))
    local nResult = GetInt16(reg(54))
    local tData = { GetInt32(reg(56)), GetInt32(reg(58)), GetInt32(reg(60)), GetInt32(reg(62)) }
    SetInt16(reg(50), 0)  -- 取走：清视觉触发
    local nMs = TickMs() - t0
    if nEcho ~= nCode then
        return false, nResult, tData, nMs, string.format("回显 %d 和发的 %d 对不上", nEcho, nCode)
    end
    return true, nResult, tData, nMs, ""
end

-- 片号写进序列号区（+8 起 10 个字，每字两个字符、低字节在前，不足补 0）
local function writeSerial(strText)
    for i = 0, 9 do
        local b1 = string.byte(strText, i * 2 + 1) or 0
        local b2 = string.byte(strText, i * 2 + 2) or 0
        SetInt16(reg(8 + i), b1 + b2 * 256)
    end
end

local file = io.open(strCsv, "w")
if file then file:write("步骤,序号,结果码,X,Y,真值X,真值Y,差mm,用时ms,说明\n") end
local nBad = 0  -- 不对的条数
local function record(strStep, nIndex, nResult, x, y, tx, ty, dErr, nMs, strWhy)
    if file then
        file:write(string.format("%s,%d,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%s\n", strStep, nIndex, nResult, x or 0, y or 0,
                                 tx or 0, ty or 0, dErr or 0, nMs or 0, strWhy or ""))
    end
end
local function bad(strWhy)
    nBad = nBad + 1
    if nBad <= 30 then Log("不对：" .. strWhy) end
end

SelectStage("pick")
Log(string.format("观微蓝膜联调开始：基址 D%d，拍照号 %d，阵列 %d 行 × %d 列", nBase, nShot, nRows, nCols))

-- 等观微连上：心跳 +49 动起来（最多等 30 秒）
local nBeatStart = GetInt16(reg(49))
local tWait = TickMs()
while GetInt16(reg(49)) == nBeatStart and TickMs() - tWait < 30000 and IsLoopValid() do
    sleep(50)
end

-- ---------------------------------------------------------------- 九点标定
local nCalibPoints = 0
local strCalib = "没做"
if bCalib then
    moveAndReport(dMarkX, dMarkY)  -- Mark 走到视野中间
    local ok, nResult, tData, nMs, strWhy = send(20, nShot, 0)
    record("标定开始", 0, nResult, tData[1] and tData[1] / nScale, tData[2] and tData[2] / nScale, 0, 0, 0, nMs, strWhy)
    if not ok or nResult ~= 101 then
        bad(string.format("标定开始应回 101（请走到），实际回 %d %s", nResult, strWhy))
        strCalib = "没开始"
    else
        strCalib = "没走完"
        while IsLoopValid() do
            local tx, ty = tData[1] / nScale, tData[2] / nScale
            local ax, ay = moveAndReport(tx, ty)
            nCalibPoints = nCalibPoints + 1
            ok, nResult, tData, nMs, strWhy = send(21, nShot, 0)
            record("走位完成", nCalibPoints, nResult, ax, ay, tx, ty, math.sqrt((ax - tx) ^ 2 + (ay - ty) ^ 2), nMs, strWhy)
            pace()
            if not ok then
                bad("走位完成：" .. strWhy)
                break
            elseif nResult == 1 then
                strCalib = "成功"
                break
            elseif nResult ~= 101 then
                bad(string.format("第 %d 点走位完成回 %d（应回 101 或 1）", nCalibPoints, nResult))
                strCalib = string.format("失败（%d）", nResult)
                break
            elseif nCalibPoints >= 9 then
                bad("走了 9 个点观微还在要下一个点")
                break
            end
        end
    end
    Log(string.format("九点标定：%s，走了 %d 个点", strCalib, nCalibPoints))
end

-- 拍角、取料只在观微「生产」状态受理：等视觉状态（+48）变成 1（标定可以在调机状态做，标定完人点〔开始〕）
do
    local tRun = TickMs()
    if GetInt16(reg(48)) ~= 1 then Log("等观微进生产（标定好了就可以点〔开始〕）…") end
    while GetInt16(reg(48)) ~= 1 and TickMs() - tRun < nWaitRun * 1000 and IsLoopValid() do
        sleep(100)
    end
    if GetInt16(reg(48)) ~= 1 then
        bad(string.format("等了 %d 秒观微还没进生产（视觉状态不是 1），后面的拍角、取料会回 −3", nWaitRun))
    end
end

-- ---------------------------------------------------------------- 拍角
-- 要拍哪几个角：只有 1 行拍 1、2；只有 1 列拍 1、3；否则 1、2、3，开了核对再拍 4
local tCorners
if nRows <= 1 then
    tCorners = { 1, 2 }
elseif nCols <= 1 then
    tCorners = { 1, 3 }
elseif bCheck4 then
    tCorners = { 1, 2, 3, 4 }
else
    tCorners = { 1, 2, 3 }
end
-- 角 k 是第几行第几列，往阵列里面是哪边（列方向 +1 / −1，行方向 +1 / −1）
local tCornerCell = {
    { 1, 1, 1, 1 }, { 1, nCols, -1, 1 }, { nRows, 1, 1, -1 }, { nRows, nCols, -1, -1 },
}
local dCornerMax = 0  -- 角的坐标和真值最多差多少
local bArrayReady = true
writeSerial(strWafer)
for _, k in ipairs(tCorners) do
    if not IsLoopValid() then break end
    local r, c, nInCol, nInRow = tCornerCell[k][1], tCornerCell[k][2], tCornerCell[k][3], tCornerCell[k][4]
    local px, py = diePos(r, c)
    -- 相机往阵列里面偏一点：角上那颗朝外的一侧离视野边远一些
    local cx = px + nInCol * dInset * dUx + nInRow * dInset * dVx
    local cy = py + nInCol * dInset * dUy + nInRow * dInset * dVy
    moveAndReport(cx, cy)
    local ok, nResult, tData, nMs, strWhy = send(22, nShot, k)
    local x, y = (tData[1] or 0) / nScale, (tData[2] or 0) / nScale
    local tx, ty = dieNozzle(r, c)
    local dErr = math.sqrt((x - tx) ^ 2 + (y - ty) ^ 2)
    record("拍角", k, nResult, x, y, tx, ty, dErr, nMs, strWhy)
    pace()
    if not ok or nResult ~= 1 then
        bad(string.format("拍角 %d 应回 1，实际回 %d %s", k, nResult, strWhy))
        bArrayReady = false
        break
    end
    if dErr > dCornerMax then dCornerMax = dErr end
    if dErr > dTol then bad(string.format("角 %d 的吸嘴轴位和真值差 %.4f mm（超过 %.4f）", k, dErr, dTol)) end
end
Log(string.format("拍角：%s，和真值最多差 %.4f mm", bArrayReady and "阵列定好了" or "没定好", dCornerMax))

-- ---------------------------------------------------------------- 取料
-- 取料顺序的真值：从角 1 起、先行后列、蛇形（观微拍照位设置里的缺省）
local function cellOf(nNo)
    local r = math.floor((nNo - 1) / nCols) + 1
    local k = (nNo - 1) % nCols + 1
    local c = (r % 2 == 1) and k or (nCols - k + 1)
    return r, c
end
local nTotal = nRows * nCols
local nGiven, nFailed = 0, 0
local dPickMax = 0   -- 取料坐标和真值最多差多少
local nPickMs, nPickMaxMs = 0, 0
local bFinished = false
if bArrayReady then
    -- 晶粒号不对的取失败：回 −2
    do
        local ok, nResult, _, nMs, strWhy = send(31, nShot, 1)
        record("取失败（还没给过）", 0, nResult, 0, 0, 0, 0, 0, nMs, strWhy)
        if not ok or nResult ~= -2 then bad(string.format("还没给过就报取失败应回 −2，实际回 %d %s", nResult, strWhy)) end
    end
    while IsLoopValid() do
        if nLimit > 0 and nGiven >= nLimit then break end
        local ok, nResult, tData, nMs, strWhy = send(30, nShot, 0)
        if not ok then
            bad("取下一颗：" .. strWhy)
            break
        end
        nPickMs = nPickMs + nMs
        if nMs > nPickMaxMs then nPickMaxMs = nMs end
        if nResult == 3 then
            bFinished = true
            record("取完了", nGiven, nResult, 0, 0, 0, 0, 0, nMs, "")
            break
        elseif nResult ~= 1 then
            bad(string.format("取下一颗回 %d（应回 1 或 3）", nResult))
            break
        end
        nGiven = nGiven + 1
        local nNo, x, y, nRemain = tData[1], tData[2] / nScale, tData[3] / nScale, tData[4]
        local r, c = cellOf(nNo)
        local tx, ty = dieNozzle(r, c)
        local dErr = math.sqrt((x - tx) ^ 2 + (y - ty) ^ 2)
        if dErr > dPickMax then dPickMax = dErr end
        local strNote = ""
        if nNo ~= nGiven then strNote = string.format("晶粒号 %d 应为 %d", nNo, nGiven) end
        if nRemain ~= nTotal - nNo then strNote = strNote .. string.format(" 剩 %d 应为 %d", nRemain, nTotal - nNo) end
        if dErr > dTol then strNote = strNote .. string.format(" 和真值差 %.4f mm", dErr) end
        if strNote ~= "" then bad(string.format("第 %d 颗：%s", nGiven, strNote)) end
        record("取下一颗", nNo, nResult, x, y, tx, ty, dErr, nMs, strNote)
        MoveTo(x, y, 0)  -- 照观微给的吸嘴轴位走过去（吸嘴就在这颗上方）
        pace()
        -- 每隔几颗报一次取失败
        if nFailEvery > 0 and nGiven % nFailEvery == 0 then
            local okF, nResF, _, nMsF, strWhyF = send(31, nShot, nNo)
            record("取失败", nNo, nResF, x, y, tx, ty, 0, nMsF, strWhyF)
            if not okF or nResF ~= 1 then
                bad(string.format("第 %d 颗报取失败应回 1，实际回 %d %s", nNo, nResF, strWhyF))
            else
                nFailed = nFailed + 1
                -- 同一颗再报一次：已经记过了，回 −2
                local _, nResAgain = send(31, nShot, nNo)
                if nResAgain ~= -2 then bad(string.format("第 %d 颗重复报取失败应回 −2，实际回 %d", nNo, nResAgain)) end
            end
        end
        if nGiven % 50 == 0 and file then
            file:write(string.format("# 进度：取了 %d 颗，不对 %d\n", nGiven, nBad))
            file:flush()
        end
    end
    if bFinished then
        if nGiven ~= nTotal then bad(string.format("取完了，但只给了 %d 颗（应有 %d）", nGiven, nTotal)) end
        -- 取完以后再问：还是回 3
        local ok, nResult = send(30, nShot, 0)
        if not ok or nResult ~= 3 then bad(string.format("取完以后再问应回 3，实际回 %d", nResult)) end
    end
end

local strSummary = string.format(
    "汇总：标定 %s（%d 点），拍角 %s（最多差 %.4f mm），取了 %d / %d 颗（取失败 %d，%s），坐标最多差 %.4f mm，" ..
    "取下一颗平均 %.1f ms、最慢 %d ms，不对 %d",
    strCalib, nCalibPoints, bArrayReady and "定好" or "没定好", dCornerMax, nGiven, nTotal, nFailed,
    bFinished and "取完了" or "没取完", dPickMax, nPickMs / math.max(1, nGiven), nPickMaxMs, nBad)
Log(strSummary)
if file then
    file:write("# " .. strSummary .. "\n")
    file:close()
end
Home()
