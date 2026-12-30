-- 20261209 ZJH 枢视 (PivotVision) PLC 通信协议 v0.2 握手库 —— 本模拟器扮演 PLC
-- 协议原文: D:\PivotVision\docs\PLC通信协议.md (每工位独立地址块, 指令码沿用 BetterVision)
--
-- 地址布局 (双字时第 k 项 = 首地址 + 2k, 单字时 = 首地址 + k):
--   握手区 H (16 项): 0 触发 / 1 指令码 / 2~4 参数1~3 / 5~7 当前位置 X Y θ   (PLC → 视觉)
--                     8 运行位 / 9 心跳 / 10 回复触发 / 11 回显 / 12 回复码 / 13 原因码 / 14 缺陷码 / 15 工位状态 (视觉 → PLC)
--   结果区 R: 0 件数 N / 1 OK 件数 / 2+4i 第 i+1 件状态 / 3+4i~5+4i 第 i+1 件 X Y θ / 2+4·Nmax 数据个数 / 之后数据格
--   ID 区 I (固定单字): I+0 字符数, I+1 起每字 2 个 ASCII (低字节在前)
-- 数值 = 实际值 × 10^小数位 (默认 X/Y/θ 都 3 位, 即 ×1000)
--
-- 用法:
--   local pv = require("pivot")
--   local st = pv.station{ no = 1 }                          -- 工位 1: 握手 D100, 结果 D1000
--   local ok, nMoves, msg = st:run{ cmd = pv.CMD.FCLB, record = true, name = "FCLB" }
--   local ans = st:request(pv.CMD.FINS, { p1 = 0 })           -- 一问一答 (不走移动循环)
--   local ans = st:request(pv.CMD.FINS, { onShot = function(ms) Log("拍完 " .. ms) end })
--                                                             -- 20261210 ZJH 等回复期间看到状态 4 (已拍完) 时回调一次, ans.shotMs = 发出到拍完的毫秒
--
-- 工位设置 (pv.station 的参数, 都有默认值, 与枢视「工位通信」页一一对应):
--   no         工位号 (默认 1)
--   hs         握手区首地址 (默认 100×工位号)
--   res        结果区首地址 (默认 1000×工位号)
--   double     双字 (默认 true; false = 单字)
--   dec        { X, Y, θ } 小数位 (默认 {3,3,3})
--   decData    数据格小数位 (默认 3)
--   maxPieces  最多件数 (默认 1; 大视野多片填片数)
--   dataSlots  数据格数 (默认 32)
--   relative   视觉回偏移 (默认 false = 绝对目标)
--   idAddr     ID 区首地址 (默认 1000×工位号 + 500)
--   idWords    ID 区字数 (默认 20, 含第 1 个字的字符数)
--   idSwap     ID 高低字节互换 (默认 false)
--   stage      "align" | "pick" (默认 "align")
--   mode       "pose" 位置为平台位姿 X Y θ (默认, 枢视按位姿算) | "axes" 为三轴值 (XYD/UVW)
--   beatMs     心跳超时 (默认 3000; 0 = 不查心跳)
--   timeoutMs  等回复超时 (默认 30000)
--   pollMs     轮询间隔 (默认 10)
--   out        视觉发送区偏移 (默认 0; 枢视用三菱板卡 W 时填与枢视相同的值, 如 0x200): 视觉写的项 (握手 8~15 项、结果区、读码写回的 ID) 在 地址 + out
--   dev        "D" (默认) | "W": W 时所有地址落在链接寄存器 W 区 (通信寄存器页选 W 区可看), 地址按十六进制写
--   twoStep    两步握手 (默认 false; 板卡 W 时 true): PLC 读完只清触发, 等视觉把回复触发清回 0 再发下一条
--
-- 板卡 W 方式 (W 每字只能一个站写) 的用法: 模拟器通信选「三菱板卡仿真」, 地址按十六进制写, 例:
--   local st = pv.station{ no = 1, dev = "W", hs = 0x100, res = 0x120, idAddr = 0x180, out = 0x200, twoStep = true }

local M = {}

-- 20261209 ZJH 指令码 (PLC 写到 H+2)
M.CMD = {
    FRST = 1,   -- 复位
    MMVA = 3,   -- 到位拍照 (PLC 按视觉给的目标走完后发; 原来的 101 作废)
    FSPC = 5,   -- 换型 (枢视暂不支持)
    FCLB = 10,  -- 标定
    FTGC = 21,  -- 目标拍照
    FOBC = 26,  -- 对象拍照 (枢视暂不支持)
    FAAL = 32,  -- 对位
    FAAC = 33,  -- 对位 (同 32)
    FALP = 38,  -- 拾取拍照 (大视野多片)
    FDRP = 64,  -- 示教修正 (枢视暂不支持)
    FGET = 80,  -- 取结果 (逐件发)
    FQRC = 85,  -- 读 PLC 写的 SN 并记录
    FINS = 86,  -- 检测
    FQRI = 97,  -- 视觉读码写回 ID 区
}

-- 20261209 ZJH 回复码 (H+24)
M.REPLY = { OK = 1, MOVE = 2, NG = 3 }

-- 20261209 ZJH 工位状态 (H+30)
-- 20261210 ZJH 加 4 已拍完 (枢视工位开了「拍完先放行」时, 检测 86 / 读码 97 的图拍完、还在算时写 4, 回复后回 1)
M.STATE = { NOT_READY = 0, IDLE = 1, BUSY = 2, ALARM = 3, SHOT = 4 }
M.STATE_TEXT = { [0] = "未就绪", [1] = "空闲", [2] = "忙", [3] = "报警", [4] = "已拍完" }

-- 20261209 ZJH NG 原因码 (H+26) 中文说明, 写日志用
M.REASON_TEXT = {
    [0] = "无", [1] = "指令码不认识 / 暂不支持", [2] = "参数不对", [3] = "不在生产 / 工位没准备好",
    [4] = "相机取图失败", [5] = "没找到特征", [6] = "检测超规格", [7] = "对位超限 / 没收敛",
    [8] = "没有标定", [9] = "没有基准", [10] = "数值超范围", [11] = "读码失败",
    [12] = "缺陷", [13] = "流程顺序不对", [14] = "标定失败", [99] = "其他 (看视觉日志)",
}

-- 20261209 ZJH 握手区项号
local HS = { TRIG = 0, CMD = 1, P1 = 2, P2 = 3, P3 = 4, POS = 5, RUN = 8, BEAT = 9,
             ANS = 10, ECHO = 11, CODE = 12, REASON = 13, DEFECT = 14, STATE = 15 }
M.HS = HS

-- 20261209 ZJH 原因码 → 「码 说明」
function M.reasonText(nReason)
    return string.format("%d %s", nReason, M.REASON_TEXT[nReason] or "未定义")
end

local Station = {}
Station.__index = Station

-- 20261209 ZJH 新建一个工位 (只算地址, 不读写寄存器)
function M.station(opt)
    opt = opt or {}
    local st = setmetatable({}, Station)
    st.no        = opt.no or 1
    st.hs        = opt.hs or 100 * st.no
    st.res       = opt.res or 1000 * st.no
    st.double    = opt.double ~= false
    st.dec       = opt.dec or { 3, 3, 3 }
    st.decData   = opt.decData or 3
    st.maxPieces = opt.maxPieces or 1
    st.dataSlots = opt.dataSlots or 32
    st.relative  = opt.relative or false
    st.idAddr    = opt.idAddr or (1000 * st.no + 500)
    st.idWords   = opt.idWords or 20
    st.idSwap    = opt.idSwap or false
    st.stage     = opt.stage or "align"
    st.mode      = opt.mode or "pose"
    st.beatMs    = opt.beatMs or 3000
    st.timeoutMs = opt.timeoutMs or 30000
    st.pollMs    = opt.pollMs or 10
    st.out       = opt.out or 0           -- 20261209 ZJH 视觉发送区偏移 (板卡 W)
    st.twoStep   = opt.twoStep or false   -- 20261209 ZJH 两步握手 (板卡 W)
    st.dev       = opt.dev or "D"         -- 20261209 ZJH 软元件: "D" 或 "W" (链接寄存器 W 区)
    -- 20261209 ZJH 双字首地址必须偶数 (与枢视自检一致), 写错了当场报错, 不带病联调
    if st.double and (st.hs % 2 ~= 0 or st.res % 2 ~= 0 or st.out % 2 ~= 0) then
        error(string.format("工位%d 双字模式首地址必须是偶数 (握手 D%d, 结果 D%d)", st.no, st.hs, st.res))
    end
    return st
end

-- ---------------- 地址与读写 ----------------

-- 20261209 ZJH 每项几个字
function Station:itemWords()
    return self.double and 2 or 1
end

-- 20261209 ZJH 握手区第 k 项地址 (第 8 项起是视觉写的, 加发送区偏移)
function Station:hsAddr(k)
    local nAddr = self.hs + k * self:itemWords()
    if k >= HS.RUN then nAddr = nAddr + self.out end
    return nAddr
end

-- 20261209 ZJH 结果区第 k 项地址 (视觉写, 加发送区偏移)
function Station:resAddr(k)
    return self.res + k * self:itemWords() + self.out
end

-- 20261209 ZJH 地址 → 寄存器接口用的地址 (W 区写成 "W1A0" 字符串)
function Station:ref(nAddr)
    if self.dev == "W" then return string.format("W%X", nAddr) end
    return nAddr
end

-- 20261209 ZJH 读一项 (按字长)
function Station:getItem(nAddr)
    if self.double then return GetInt32(self:ref(nAddr)) end
    return GetInt16(self:ref(nAddr))
end

-- 20261209 ZJH 写一项 (按字长); 装不下当场报错 —— PLC 侧写超范围的值是脚本配置错误
function Station:setItem(nAddr, nValue)
    nValue = math.tointeger(nValue) or math.floor(nValue + 0.5)
    if self.double then
        if nValue < -2147483648 or nValue > 2147483647 then
            error(string.format("D%d 值 %d 超出双字范围", nAddr, nValue))
        end
        SetInt32(self:ref(nAddr), nValue)
    else
        if nValue < -32768 or nValue > 32767 then
            error(string.format("D%d 值 %d 超出单字范围 (改双字或减小数位)", nAddr, nValue))
        end
        SetInt16(self:ref(nAddr), nValue)
    end
end

-- 20261209 ZJH 握手区读 / 写第 k 项
function Station:getHs(k) return self:getItem(self:hsAddr(k)) end
function Station:setHs(k, v) self:setItem(self:hsAddr(k), v) end

-- 20261209 ZJH 实际值 → 整数 / 整数 → 实际值 (第 i 个坐标, 1=X 2=Y 3=θ)
function Station:scale(dValue, i)
    local d = dValue * 10 ^ self.dec[i]
    return d >= 0 and math.floor(d + 0.5) or -math.floor(-d + 0.5)  -- 四舍五入 (远离 0)
end
function Station:unscale(nValue, i)
    return nValue / 10 ^ self.dec[i]
end

-- 20261209 ZJH 当前位置 (按 mode 取位姿或轴值, 单位 mm / 度)
function Station:currentPos()
    SelectStage(self.stage)
    if self.mode == "axes" then return GetAxes() end
    return GetPose()
end

-- 20261209 ZJH 把当前位置写到握手区第 5~7 项
function Station:writePos()
    local p = { self:currentPos() }
    for i = 1, 3 do
        self:setHs(HS.POS + i - 1, self:scale(p[i], i))
    end
end

-- 20261209 ZJH 按目标移动 (目标为实际值; relative 时为偏移)
function Station:moveTo(x, y, t)
    SelectStage(self.stage)
    if self.mode == "axes" then
        if self.relative then MoveBy(x, y, t) else MoveTo(x, y, t) end
    else
        if self.relative then
            MovePoseBy(x, y, t)
        else
            local px, py, pt = GetPose()
            MovePoseBy(x - px, y - py, t - pt)  -- 绝对位姿 = 当前指令位姿 + 差值
        end
    end
end

-- ---------------- 状态 (运行位 / 心跳 / 工位状态) ----------------

-- 20261209 ZJH 读运行位、心跳、工位状态
function Station:status()
    return self:getHs(HS.RUN), self:getHs(HS.BEAT), self:getHs(HS.STATE)
end

-- 20261209 ZJH 心跳跟踪: 每次轮询调用, 返回 false 表示心跳超过 beatMs 没翻转
function Station:beatAlive()
    if self.beatMs <= 0 then return true end
    local nBeat = self:getHs(HS.BEAT)
    local nNow = TickMs()
    if self.lastBeat == nil or nBeat ~= self.lastBeat then
        self.lastBeat = nBeat
        self.lastBeatTick = nNow
        return true
    end
    return nNow - self.lastBeatTick < self.beatMs
end

-- 20261209 ZJH 等视觉就绪: 运行位 = 1、工位状态 = 空闲、心跳在翻; 返回 ok, msg
function Station:waitReady(nTimeoutMs)
    nTimeoutMs = nTimeoutMs or 5000
    local t0 = TickMs()
    self.lastBeat = nil
    local nToggles = 0
    local nPrevBeat = self:getHs(HS.BEAT)
    while IsLoopValid() do
        local nRun, nBeat, nState = self:status()
        if nBeat ~= nPrevBeat then
            nToggles = nToggles + 1
            nPrevBeat = nBeat
        end
        local bBeatOk = self.beatMs <= 0 or nToggles > 0
        if nRun == 1 and nState == M.STATE.IDLE and bBeatOk then
            return true, "就绪"
        end
        if TickMs() - t0 >= nTimeoutMs then
            return false, string.format("工位%d 视觉未就绪: 运行位=%d 状态=%s 心跳%s", self.no, nRun,
                M.STATE_TEXT[nState] or tostring(nState), bBeatOk and "正常" or "不翻转")
        end
        sleep(self.pollMs)
    end
    return false, "脚本被停止"
end

-- ---------------- 一次握手 (发 / 等 / 收) ----------------

-- 20261209 ZJH 发请求: 写当前位置、参数、指令码, 最后置触发 (协议: 参数先写好再置触发)
function Station:send(nCmd, opt)
    opt = opt or {}
    if opt.writePos ~= false then self:writePos() end
    self:setHs(HS.P1, opt.p1 or 0)
    self:setHs(HS.P2, opt.p2 or 0)
    self:setHs(HS.P3, opt.p3 or 0)
    self:setHs(HS.CMD, nCmd)
    self:setHs(HS.TRIG, 1)
    self.sentCmd = nCmd
    self.sentTick = TickMs()
end

-- 20261209 ZJH 回复好了没 (回复触发 = 1)
function Station:answered()
    return self:getHs(HS.ANS) == 1
end

-- 20261209 ZJH 读回复: 握手区 11~15 项 + 结果区 (件、数据格); 读完按协议清触发、清回复触发 (同一次扫描, 先触发后回复触发)
function Station:collect()
    local ans = {
        echo   = self:getHs(HS.ECHO),
        code   = self:getHs(HS.CODE),
        reason = self:getHs(HS.REASON),
        defect = self:getHs(HS.DEFECT),
        state  = self:getHs(HS.STATE),
        n      = self:getItem(self:resAddr(0)),
        nOk    = self:getItem(self:resAddr(1)),
        pieces = {},
        data   = {},
        ms     = TickMs() - (self.sentTick or TickMs()),
    }
    -- 20261209 ZJH 件: 最多读「最多件数」个 (本次件数 N 可能更少; 逐件发时 N 是总件数, 只有第 1 件有坐标)
    local nRead = math.min(math.max(ans.n, 0), self.maxPieces)
    for i = 0, nRead - 1 do
        local base = 2 + 4 * i
        ans.pieces[#ans.pieces + 1] = {
            state = self:getItem(self:resAddr(base)),
            x = self:unscale(self:getItem(self:resAddr(base + 1)), 1),
            y = self:unscale(self:getItem(self:resAddr(base + 2)), 2),
            t = self:unscale(self:getItem(self:resAddr(base + 3)), 3),
        }
    end
    -- 20261209 ZJH 数据格: 起点只由最多件数决定
    local nDataItem = 2 + 4 * self.maxPieces
    local nData = math.min(math.max(self:getItem(self:resAddr(nDataItem)), 0), self.dataSlots)
    for k = 1, nData do
        ans.data[k] = self:getItem(self:resAddr(nDataItem + k)) / 10 ^ self.decData
    end
    self:setHs(HS.TRIG, 0)
    -- 20261209 ZJH 两步握手: 回复触发是视觉的字, 由视觉见触发回 0 后清; 普通握手 PLC 同一扫描清
    if not self.twoStep then
        self:setHs(HS.ANS, 0)
    end
    return ans
end

-- 20261209 ZJH 两步握手: 等视觉把回复触发清回 0 (上一条收完才能发下一条); 返回 ok, msg
function Station:waitAnsCleared(nTimeoutMs)
    local t0 = TickMs()
    while IsLoopValid() do
        if self:getHs(HS.ANS) == 0 then return true end
        if TickMs() - t0 >= nTimeoutMs then
            return false, string.format("工位%d 视觉 %d ms 没清回复触发 (两步握手, 查视觉是否用了板卡 W)", self.no, nTimeoutMs)
        end
        sleep(self.pollMs)
    end
    return false, "脚本被停止"
end

-- 20261209 ZJH 等回复; 返回 ans 表或 nil, msg (超时 / 心跳停 / 被停止)
-- 20261210 ZJH opt.onShot(ms): 等回复期间第一次看到工位状态 4 (已拍完) 时调用, ms = 发出请求到看到 4 的毫秒;
--             ans.shotMs 记同一个值 (没看到 4 为 nil: 视觉没开「拍完先放行」、不适用的指令或拍图失败)
function Station:wait(nTimeoutMs, opt)
    nTimeoutMs = nTimeoutMs or self.timeoutMs
    opt = opt or {}
    local t0 = TickMs()
    local nShotMs = nil  -- 20261210 ZJH 看到已拍完的时刻 (相对发出请求)
    self.lastBeat = nil
    while IsLoopValid() do
        if self:answered() then
            sleep(1)  -- 视觉最后才置回复触发, 前面的项已写全; 留 1ms 给通信线程把同批写入落完
            local ans = self:collect()
            ans.shotMs = nShotMs  -- 20261210 ZJH 没看到 4 时为 nil
            return ans
        end
        -- 20261210 ZJH 已拍完: 只回调一次 (心跳每秒重写状态, 4 会一直保持到回复)
        if nShotMs == nil and self:getHs(HS.STATE) == M.STATE.SHOT then
            nShotMs = TickMs() - (self.sentTick or t0)
            if opt.onShot then opt.onShot(nShotMs) end
        end
        if not self:beatAlive() then
            return nil, string.format("工位%d 视觉心跳 %d ms 没翻转 (视觉死机 / 断线)", self.no, self.beatMs)
        end
        if TickMs() - t0 >= nTimeoutMs then
            return nil, string.format("工位%d 等待视觉回复超时 (%d ms)", self.no, nTimeoutMs)
        end
        sleep(self.pollMs)
    end
    return nil, "脚本被停止"
end

-- 20261209 ZJH 一问一答; 返回 ans 或 nil, msg。超时 / 出错时清掉触发, 不留一条没人要的请求
function Station:request(nCmd, opt)
    opt = opt or {}
    self:setHs(HS.TRIG, 0)
    if self.twoStep then
        -- 20261209 ZJH 两步握手: 等视觉清回复触发 (视觉见触发 0 才清)
        local bOk, strMsg = self:waitAnsCleared(opt.timeoutMs or self.timeoutMs)
        if not bOk then return nil, strMsg end
    else
        self:setHs(HS.ANS, 0)  -- 清上一轮残留的回复触发 (否则视觉不接新单)
    end
    self:send(nCmd, opt)
    local ans, msg = self:wait(opt.timeoutMs, opt)  -- 20261210 ZJH 透传 onShot
    if not ans then
        self:setHs(HS.TRIG, 0)
        return nil, msg
    end
    if ans.code == M.REPLY.NG then
        Log(string.format("工位%d 指令 %d 回 NG, 原因 %s, 缺陷码 %d", self.no, nCmd, M.reasonText(ans.reason), ans.defect))
    end
    return ans
end

-- ---------------- 带移动的完整流程 (标定 / 对位) ----------------

-- 20261209 ZJH 标定 / 对位全流程:
--   发 cmd → 视觉回 2 (回显 3) + 第 1 件目标 → PLC 走 → 发 3 (MMVA) → … → 视觉回 1 结束 / 回 3 NG
--   对位不循环时视觉直接回 1 + 第 1 件目标: moveFinal (对位默认 true) 时 PLC 走到该目标
-- 参数: cmd, p1~p3, record, name, settleMs (默认 100), timeoutMs, moveFinal, onMoved(nIndex)
--       20261213 ZJH beforeShot(nSend) / afterShot(nSend, ans): 每次发请求 (首条指令和每次 MMVA) 前 / 收到回复后调用,
--       用来拍照那一刻切换屏幕显示 (例: 只留对象); ans 失败时为 nil。不传时行为与原来一字不差
-- 返回: ok, nMoves, msg, ans (最后一次回复)
function Station:run(opt)
    opt = opt or {}
    local nCmd = opt.cmd or M.CMD.FCLB
    local settleMs = opt.settleMs or 100
    local bAlignCmd = nCmd == M.CMD.FAAL or nCmd == M.CMD.FAAC
    local moveFinal = opt.moveFinal
    if moveFinal == nil then moveFinal = bAlignCmd end

    SelectStage(self.stage)
    if opt.record then
        CalibBegin(opt.name or ("cmd" .. nCmd))
        CalibRecord()  -- 第 0 点: 起始位置
    end
    local nRun, _, nState = self:status()
    if nRun ~= 1 then
        Log(string.format("工位%d 提示: 视觉运行位=%d (没在生产), 视觉可能回 NG 原因 3", self.no, nRun))
    elseif nState == M.STATE.ALARM then
        Log(string.format("工位%d 提示: 视觉工位状态=报警", self.no))
    end
    Log(string.format("工位%d 握手开始 指令码=%d 平台=%s 模式=%s", self.no, nCmd, self.stage, self.mode))

    local nMoves = 0
    local ok, msg, ans = false, "", nil
    local nSend = nCmd
    local sendOpt = { p1 = opt.p1, p2 = opt.p2, p3 = opt.p3, timeoutMs = opt.timeoutMs }
    while true do
        local err
        if opt.beforeShot then opt.beforeShot(nSend) end  -- 20261213 ZJH 拍照前回调
        ans, err = self:request(nSend, sendOpt)
        if opt.afterShot then opt.afterShot(nSend, ans) end  -- 20261213 ZJH 拍照后回调 (失败时 ans = nil)
        if not ans then
            msg = err
            break
        end
        local piece = ans.pieces[1]
        if ans.code == M.REPLY.MOVE then
            if not piece then
                msg = "视觉回 2 去移动, 但结果区没有目标 (件数 = 0)"
                break
            end
            if ans.echo ~= M.CMD.MMVA then
                Log(string.format("工位%d 提示: 去移动时回显应为 3, 实际 %d", self.no, ans.echo))
            end
            self:moveTo(piece.x, piece.y, piece.t)
            sleep(settleMs)
            nMoves = nMoves + 1
            if opt.record then
                CalibRecord(self:getItem(self:resAddr(3)), self:getItem(self:resAddr(4)), self:getItem(self:resAddr(5)))
            end
            local a1, a2, a3 = GetAxes()
            Log(string.format("  第 %d 次移动 目标=(%.4f, %.4f, %.4f) 轴=(%.4f, %.4f, %.4f)", nMoves,
                piece.x, piece.y, piece.t, a1, a2, a3))
            if opt.onMoved then opt.onMoved(nMoves) end
            nSend = M.CMD.MMVA  -- 到位拍照
            sendOpt = { timeoutMs = opt.timeoutMs }
        elseif ans.code == M.REPLY.OK then
            if ans.echo ~= nCmd then
                Log(string.format("工位%d 提示: 完成时回显应为 %d, 实际 %d", self.no, nCmd, ans.echo))
            end
            if moveFinal and piece and piece.state == 1 then
                self:moveTo(piece.x, piece.y, piece.t)
                sleep(settleMs)
                nMoves = nMoves + 1
                Log(string.format("  对位结果 目标=(%.4f, %.4f, %.4f) 已走到", piece.x, piece.y, piece.t))
            end
            ok = true
            msg = string.format("完成, 共移动 %d 次", nMoves)
            break
        else
            -- 20261209 ZJH 回 3 NG 带原因码; 其他回复码不在协议里
            if ans.code == M.REPLY.NG then
                msg = string.format("视觉回 NG, 原因 %s", M.reasonText(ans.reason))
            else
                msg = string.format("视觉回复异常码 %d", ans.code)
            end
            break
        end
    end

    if opt.record then CalibEnd() end
    self:setHs(HS.TRIG, 0)
    Log(string.format("工位%d 握手结束: %s", self.no, msg))
    return ok, nMoves, msg, ans
end

-- ---------------- ID 区 (固定单字) ----------------

-- 20261209 ZJH 写产品 ID (PLC → 视觉): I+0 字符数, I+1 起每字 2 个 ASCII, 低字节在前 (idSwap 反过来); 超长截断, 余下补 0
function Station:writeId(strId)
    local nMaxChars = (self.idWords - 1) * 2
    strId = string.sub(strId or "", 1, nMaxChars)
    SetInt16(self:ref(self.idAddr), #strId)
    for w = 1, self.idWords - 1 do
        local c1 = string.byte(strId, 2 * w - 1) or 0
        local c2 = string.byte(strId, 2 * w) or 0
        local lo, hi = c1, c2
        if self.idSwap then lo, hi = c2, c1 end
        local nWord = lo + hi * 256
        if nWord >= 32768 then nWord = nWord - 65536 end  -- 按有符号 16 位写
        SetInt16(self:ref(self.idAddr + w), nWord)
    end
end

-- 20261209 ZJH 读产品 ID (视觉 → PLC)
function Station:readId()
    local nBase = self.idAddr + self.out  -- 20261209 ZJH 视觉写回的 ID 在发送区 (板卡 W 时加偏移)
    local nChars = GetInt16(self:ref(nBase))
    local nMaxChars = (self.idWords - 1) * 2
    if nChars < 0 or nChars > nMaxChars then nChars = nMaxChars end
    local bytes = {}
    for w = 1, self.idWords - 1 do
        local nWord = GetInt16(self:ref(nBase + w)) & 0xFFFF
        local lo, hi = nWord & 0xFF, (nWord >> 8) & 0xFF
        if self.idSwap then lo, hi = hi, lo end
        bytes[#bytes + 1] = lo
        bytes[#bytes + 1] = hi
    end
    local chars = {}
    for i = 1, nChars do
        if bytes[i] == 0 then break end
        chars[#chars + 1] = string.char(bytes[i])
    end
    return (table.concat(chars):gsub("^%s+", ""):gsub("%s+$", ""))
end

return M
