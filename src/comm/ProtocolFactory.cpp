// 20261024 ZJH 协议工厂实现
#include "comm/ProtocolFactory.h"

#include "comm/BoardSimProtocol.h"
#include "comm/KeyenceLinkProtocol.h"
#include "comm/McAsciiProtocol.h"
#include "comm/McBinaryProtocol.h"
#include "comm/ModbusRtuProtocol.h"
#include "comm/ModbusTcpProtocol.h"
#include "comm/S7Protocol.h"

namespace ProtocolFactory {

std::unique_ptr<IPlcProtocol> create(ProtocolType eType, const CommOptions& opt)
{
    // 20261024 ZJH 按类型分发; KV 的 MC 兼容模式复用三菱解析器, 只换显示名
    switch (eType) {
    case ProtocolType::McAscii:
        return std::make_unique<McAsciiProtocol>();
    case ProtocolType::KeyenceLink:
        return std::make_unique<KeyenceLinkProtocol>();
    case ProtocolType::KeyenceMcBinary:
        return std::make_unique<McBinaryProtocol>(QStringLiteral("基恩士 KV-MC 二进制"));
    case ProtocolType::KeyenceMcAscii:
        return std::make_unique<McAsciiProtocol>(QStringLiteral("基恩士 KV-MC ASCII"));
    case ProtocolType::ModbusTcp:
        return std::make_unique<ModbusTcpProtocol>();
    case ProtocolType::MelsecBoardSim:
        return std::make_unique<BoardSimProtocol>();  // 20261209 ZJH 仿真板卡
    case ProtocolType::SiemensS7:
        return std::make_unique<S7Protocol>(opt.s7.bHighWordFirst);
    case ProtocolType::ModbusRtu:
        return std::make_unique<ModbusRtuProtocol>(opt.serial.nStation);
    case ProtocolType::McBinary:
    default:
        return std::make_unique<McBinaryProtocol>();  // 默认与未知类型都用 MC 二进制
    }
}

QStringList displayNames()
{
    // 20261024 ZJH 顺序必须与 ProtocolType 数值一致 (下拉框索引 = 枚举值)
    return { QStringLiteral("三菱 MC 3E 二进制"), QStringLiteral("三菱 MC 3E ASCII"),
             QStringLiteral("基恩士上位链路"), QStringLiteral("基恩士 KV-MC 二进制"),
             QStringLiteral("基恩士 KV-MC ASCII"), QStringLiteral("Modbus TCP"),
             QStringLiteral("三菱板卡仿真 (CC-Link IE, 配枢视)"), QStringLiteral("西门子 S7"), QStringLiteral("Modbus RTU (串口)") };
}

int defaultPort(ProtocolType eType)
{
    // 20261024 ZJH 上位链路固定 8501, Modbus TCP 常用 502, 其余沿用参考工程的 7110
    if (eType == ProtocolType::KeyenceLink) {
        return 8501;
    }
    if (eType == ProtocolType::ModbusTcp) {
        return 502;
    }
    // 20261209 ZJH 仿真板卡: 枢视默认连 127.0.0.1:6151 (6151 取自板卡通道号 151)
    if (eType == ProtocolType::MelsecBoardSim) {
        return 6151;
    }
    if (eType == ProtocolType::SiemensS7) {
        return 102;  // 20261226 ISO-on-TCP 固定端口
    }
    return 7110;
}

}  // namespace ProtocolFactory
