-- 20261209 ZJH 枢视运行位 / 心跳 / 工位状态监视 (一直跑, 点停止结束)
-- 心跳: 视觉开着就每秒 0 / 1 翻转; 超过 3 秒不变 = 视觉死机 / 断线
-- 运行位: 1 = 生产运行中, 0 = 停止 / 调试; 工位状态: 0 未就绪 1 空闲 2 忙 3 报警
-- 只在变化时写日志
local pv = require("pivot")

local arrStations = { pv.station{ no = 1 }, pv.station{ no = 2 } }
local nBeatTimeoutMs = 3000

local arrLast = {}
for k, st in ipairs(arrStations) do
    local nRun, nBeat, nState = st:status()
    arrLast[k] = { run = nRun, state = nState, beat = nBeat, beatTick = TickMs(), dead = false }
    Log(string.format("工位%d 初始: 运行位=%d 状态=%s 心跳=%d", st.no, nRun, pv.STATE_TEXT[nState] or tostring(nState), nBeat))
end

while IsLoopValid() do
    for k, st in ipairs(arrStations) do
        local last = arrLast[k]
        local nRun, nBeat, nState = st:status()
        local nNow = TickMs()
        if nBeat ~= last.beat then
            last.beat = nBeat
            last.beatTick = nNow
            if last.dead then
                last.dead = false
                Log(string.format("工位%d 心跳恢复", st.no))
            end
        elseif not last.dead and nNow - last.beatTick >= nBeatTimeoutMs then
            last.dead = true
            Log(string.format("工位%d 心跳 %d ms 没翻转: 视觉死机 / 断线", st.no, nBeatTimeoutMs))
        end
        if nRun ~= last.run then
            Log(string.format("工位%d 运行位 %d → %d (%s)", st.no, last.run, nRun, nRun == 1 and "开始生产" or "停止"))
            last.run = nRun
        end
        if nState ~= last.state then
            Log(string.format("工位%d 状态 %s → %s", st.no, pv.STATE_TEXT[last.state] or tostring(last.state),
                pv.STATE_TEXT[nState] or tostring(nState)))
            last.state = nState
        end
    end
    sleep(100)
end
