-- 20261209 ZJH 枢视产品 ID 收发
--   FQRC=85: PLC 把 SN 写进 ID 区 → 视觉读出来记录 (不拍照), 回 1
--   FQRI=97: 视觉读码写回 ID 区, 回 1 (读码失败回 3 原因 11); 本脚本读回并打印
-- ID 区固定单字: I+0 字符数, I+1 起每字 2 个 ASCII (低字节在前, 可设互换); 默认首地址 1000×工位号 + 500
local pv = require("pivot")

local st = pv.station{
    no      = 1,
    idWords = 20,       -- ID 区字数 (含字符数那 1 个字)
    idSwap  = false,    -- 高低字节互换
}
local strSn = string.format("SN%s", os.date("%Y%m%d%H%M%S"))  -- 要写给视觉的 SN

-- 20261209 ZJH PLC → 视觉
st:writeId(strSn)
local ans, err = st:request(pv.CMD.FQRC)
if not ans then
    Log("FQRC 失败: " .. err)
else
    Log(string.format("FQRC: 写入 SN %s, 视觉回 %s", strSn, ans.code == pv.REPLY.OK and "OK" or ("NG " .. pv.reasonText(ans.reason))))
end

-- 20261209 ZJH 视觉 → PLC
st:writeId("")
ans, err = st:request(pv.CMD.FQRI)
if not ans then
    Log("FQRI 失败: " .. err)
elseif ans.code == pv.REPLY.OK then
    Log("FQRI: 视觉读到 ID = " .. st:readId())
else
    Log("FQRI: 视觉回 NG " .. pv.reasonText(ans.reason))
end
