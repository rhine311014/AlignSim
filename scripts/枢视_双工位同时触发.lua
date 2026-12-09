-- 20261209 ZJH 两个工位同时触发, 验证枢视各工位独立握手、互不等待
-- 同一时刻给工位 1、工位 2 置触发, 分别记各自回复用时; 两个用时都短 (而不是一个等另一个) 即为不互等
local pv = require("pivot")

local nCmd = pv.CMD.FINS   -- 两个工位都发的指令 (检测站用 86; 对位站可改 32)
local nTimes = 10          -- 重复几次
local nTimeoutMs = 10000

local arrStations = { pv.station{ no = 1 }, pv.station{ no = 2 } }

for i = 1, nTimes do
    if not IsLoopValid() then break end
    -- 20261209 ZJH 先都清, 再连着置两个触发 (中间不等)
    for _, st in ipairs(arrStations) do
        st:setHs(pv.HS.TRIG, 0)
        -- 20261209 ZJH 两步握手 (板卡 W) 时回复触发由视觉清, 等它清完; 普通握手 PLC 自己清
        if st.twoStep then
            st:waitAnsCleared(nTimeoutMs)
        else
            st:setHs(pv.HS.ANS, 0)
        end
    end
    for _, st in ipairs(arrStations) do
        st:send(nCmd, { p1 = 0 })
    end
    -- 20261209 ZJH 轮询两个工位, 谁先回谁先收
    local arrAns = {}
    local t0 = TickMs()
    while IsLoopValid() and TickMs() - t0 < nTimeoutMs do
        local bAll = true
        for k, st in ipairs(arrStations) do
            if not arrAns[k] then
                if st:answered() then
                    arrAns[k] = st:collect()
                else
                    bAll = false
                end
            end
        end
        if bAll then break end
        sleep(2)
    end
    local arrText = {}
    for k, st in ipairs(arrStations) do
        local a = arrAns[k]
        if a then
            arrText[#arrText + 1] = string.format("工位%d 回 %d (%d ms)", st.no, a.code, a.ms)
        else
            st:setHs(pv.HS.TRIG, 0)
            arrText[#arrText + 1] = string.format("工位%d 超时", st.no)
        end
    end
    Log(string.format("第 %d 次: %s", i, table.concat(arrText, ", ")))
end
