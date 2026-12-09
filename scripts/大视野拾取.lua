-- 20261209 ZJH 大视野拾取 —— 枢视协议 v0.2: 拾取拍照 FALP=38 (+ 逐件发时 FGET=80 取每件)
-- 一次全发: 发 38 → 视觉回 1 + 件数 N + 各件 {状态, X, Y, θ}; 一件 OK 都没有回 3 原因 7
-- 逐件发:   发 38 → 视觉回 1 + 件数 N (不带坐标) → 依次发 80 (参数 1 = 1..N) → 每次回该件
-- 各件 X / Y = 定位点平台坐标 (绝对目标, 免基准), θ = 来料角度 − 放置角度; 模拟器把拾取头走到该位姿后吸取
-- 支持单爪与双爪 (GetNozzleCount() == 2 时 1 号爪抓一个、2 号爪抓一个, 一起去料盘放下)
-- 拾取结果回写模拟器自用区: D9100 是否吸到, D9102/D9104/D9106 拾取误差 ΔX/ΔY/Δθ (Float), D9108 是否反面

local pv = require("pivot")

-- 20261209 ZJH 工位设置: 与枢视「PLC → 工位通信」页保持一致
local st = pv.station{
    no        = 2,        -- 工位号 (握手 D200, 结果 D2000)
    stage     = "pick",
    mode      = "pose",
    maxPieces = 8,        -- 最多件数 (枢视工位里填的片数)
}
local bPieceByPiece = false   -- 枢视工位设成「多件结果: 逐件发」时改 true
local nMaxRounds = 100        -- 最多拍几轮 (防止视觉一直回同一批产品时死循环)

-- 20261026 ZJH 阵列码盘放料位 (2 列 × 5 行) 与 NG 抛料盒位置
local trayBaseX, trayBaseY = 660, 80
local trayStepX, trayStepY = 75, 55
local trayCols = 2
local ngX, ngY = 660, 360

local nPlacedBatch = 0
local function nextTrayPos()
    local nCol = nPlacedBatch % trayCols
    local nRow = math.floor(nPlacedBatch / trayCols)
    nPlacedBatch = nPlacedBatch + 1
    return trayBaseX + nCol * trayStepX, trayBaseY + nRow * trayStepY
end

-- 20261209 ZJH 拍一次, 返回本轮的件列表 {state, x, y, t}; nil = 结束 (没料 / 出错)
local function shoot(nNozzle)
    Home()                                          -- 拾取头回零避让, 不挡视野
    local ans, err = st:request(pv.CMD.FALP, { p1 = nNozzle })
    if not ans then
        Log("拾取拍照失败: " .. err)
        return nil
    end
    if ans.code ~= pv.REPLY.OK then
        Log("视觉回 NG (" .. pv.reasonText(ans.reason) .. "), 拾取结束")
        return nil
    end
    if not bPieceByPiece then
        Log(string.format("拍照: %d 件, OK %d 件 (%d ms)", ans.n, ans.nOk, ans.ms))
        return ans.pieces
    end
    -- 20261209 ZJH 逐件发: 依次发 80 取每件
    Log(string.format("拍照: %d 件, OK %d 件, 逐件取", ans.n, ans.nOk))
    local pieces = {}
    for k = 1, ans.n do
        local one, err2 = st:request(pv.CMD.FGET, { p1 = k })
        if not one then
            Log(string.format("取第 %d 件失败: %s", k, err2))
            break
        end
        local p = one.pieces[1]
        if one.code == pv.REPLY.OK and p then
            pieces[#pieces + 1] = p
        else
            pieces[#pieces + 1] = { state = 3, x = 0, y = 0, t = 0 }  -- 这一件 NG
        end
    end
    return pieces
end

SelectStage("pick")
SpawnProducts()            -- 重新随机摆放产品
Home()

local nNozzles = GetNozzleCount()  -- 1 = 单爪, 2 = 双爪
local nCurNozzle = 1
local nPicked = 0
for nRound = 1, nMaxRounds do
    if not IsLoopValid() then break end
    local pieces = shoot(nCurNozzle)
    if not pieces then break end
    local nOkThisRound = 0
    for i, p in ipairs(pieces) do
        if not IsLoopValid() then break end
        if p.state == 1 then
            nOkThisRound = nOkThisRound + 1
            st:moveTo(p.x, p.y, p.t)                -- 拾取头走到视觉给的位姿
            sleep(200)
            local ok, dx, dy, dt, flipped = PickAt(nCurNozzle)
            SetInt32("D9100", ok and 1 or 0)
            SetFloat("D9102", dx)
            SetFloat("D9104", dy)
            SetFloat("D9106", dt)
            SetInt32("D9108", flipped and 1 or 0)
            if not ok then
                Log(string.format("第 %d 轮第 %d 件 (%d号爪): 未吸到产品", nRound, i, nCurNozzle))
            else
                nPicked = nPicked + 1
                Log(string.format("第 %d 轮第 %d 件 (%d号爪): %s 拾取误差 dX=%.4f dY=%.4f dθ=%.4f", nRound, i, nCurNozzle,
                    flipped and "[NG:误吸反面]" or "[正面]", dx, dy, dt))
                if flipped then
                    MoveNozzleTo(nCurNozzle, ngX, ngY, 0)   -- 误吸反面 → 送 NG 抛料盒
                    sleep(200)
                    PlaceAt(nCurNozzle)
                elseif nCurNozzle < nNozzles then
                    nCurNozzle = nCurNozzle + 1             -- 1 号爪抓完, 换 2 号爪抓下一件
                    break                                   -- 换爪后重拍: 参数 1 = 爪号, 视觉按新爪给目标
                else
                    local px, py = nextTrayPos()
                    MoveTo(px, py, 0)                       -- 抓满后一起搬到料盘下一格放下
                    sleep(200)
                    PlaceAt()
                    nCurNozzle = 1
                end
            end
        end
    end
    if nOkThisRound == 0 then
        Log("本轮没有可拾取的件, 结束")
        break
    end
end
-- 20261209 ZJH 爪上还有料: 放到料盘
if IsHolding() then
    local px, py = nextTrayPos()
    MoveTo(px, py, 0)
    sleep(200)
    PlaceAt()
end
Log(string.format("拾取结束, 共吸到 %d 个", nPicked))
