// 20261226 Modbus RTU 被动侧实现
#include "comm/ModbusRtuProtocol.h"

#include "comm/ModbusTcpProtocol.h"

namespace {
// 20261226 请求帧长度: 0 = 不认识的功能码, -1 = 还差字节才能算
int requestLength(const QByteArray& ba)
{
    switch (static_cast<uint8_t>(ba[1])) {
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06:
        return 8;
    case 0x0F: case 0x10:
        return ba.size() < 7 ? -1 : 9 + static_cast<uint8_t>(ba[6]);
    default:
        return 0;
    }
}

// 20261226 应答帧长度 (总线上别的从站发的)
int responseLength(const QByteArray& ba)
{
    const uint8_t uFunc = static_cast<uint8_t>(ba[1]);
    if (uFunc & 0x80) {
        return 5;  // 异常应答
    }
    if (uFunc >= 0x01 && uFunc <= 0x04) {
        return ba.size() < 3 ? -1 : 5 + static_cast<uint8_t>(ba[2]);
    }
    return (uFunc == 0x05 || uFunc == 0x06 || uFunc == 0x0F || uFunc == 0x10) ? 8 : 0;
}
}  // namespace

uint16_t ModbusRtuProtocol::crc16(const QByteArray& ba, int nLen)
{
    uint16_t uCrc = 0xFFFF;
    for (int i = 0; i < nLen; ++i) {
        uCrc ^= static_cast<uint8_t>(ba[i]);
        for (int nBit = 0; nBit < 8; ++nBit) {
            uCrc = (uCrc & 1) ? static_cast<uint16_t>((uCrc >> 1) ^ 0xA001) : static_cast<uint16_t>(uCrc >> 1);
        }
    }
    return uCrc;
}

void ModbusRtuProtocol::appendCrc(QByteArray& ba)
{
    const uint16_t uCrc = crc16(ba, static_cast<int>(ba.size()));
    ba.append(static_cast<char>(uCrc & 0xFF));
    ba.append(static_cast<char>(uCrc >> 8));
}

bool ModbusRtuProtocol::isCrcOk(const QByteArray& ba, int nLen)
{
    if (nLen < 4 || ba.size() < nLen) {
        return false;
    }
    const uint16_t uCrc = crc16(ba, nLen - 2);
    return static_cast<uint8_t>(ba[nLen - 2]) == (uCrc & 0xFF) && static_cast<uint8_t>(ba[nLen - 1]) == (uCrc >> 8);
}

IPlcProtocol::FrameStatus ModbusRtuProtocol::extractFrame(const QByteArray& baBuffer, int& nLen) const
{
    if (baBuffer.size() < 4) {
        return FrameStatus::Incomplete;
    }
    const int nStation = static_cast<uint8_t>(baBuffer[0]);
    // 发给本机 / 广播的只可能是请求; 不去试应答格式, 免得写请求的前 8 字节碰巧像一条应答
    const bool bOther = (nStation != m_nStation && nStation != 0);
    const int arrLen[2] = { requestLength(baBuffer), bOther ? responseLength(baBuffer) : 0 };
    bool bWait = false;  // 还有没收齐的可能长度
    for (int nTry : arrLen) {
        if (nTry < 0 || nTry > baBuffer.size()) {
            bWait = true;
        } else if (nTry > 0 && isCrcOk(baBuffer, nTry)) {
            nLen = nTry;
            return FrameStatus::Complete;
        }
    }
    if (bWait) {
        return FrameStatus::Incomplete;  // 一直收不齐时由串口层的静默定时器处理
    }
    nLen = 1;
    return FrameStatus::Garbage;
}

QByteArray ModbusRtuProtocol::handleFrame(const QByteArray& baFrame, RegisterBank& bank, QString& strLog) const
{
    const int nStation = static_cast<uint8_t>(baFrame[0]);
    if (nStation != m_nStation && nStation != 0) {
        strLog = QStringLiteral("站 %1 的报文, 非本站, 不处理").arg(nStation);
        return {};
    }
    // 去掉 CRC、补上 MBAP 头, 功能码处理与 Modbus TCP 共用一份代码
    const int nPdu = static_cast<int>(baFrame.size()) - 2;  // 站号 + PDU
    QByteArray baTcp(4, '\0');
    baTcp.append(static_cast<char>(nPdu >> 8)).append(static_cast<char>(nPdu & 0xFF));
    baTcp.append(baFrame.left(nPdu));
    const QByteArray baAnsTcp = ModbusTcpProtocol().handleFrame(baTcp, bank, strLog);
    if (nStation == 0) {
        strLog += QStringLiteral(" (广播, 不回复)");
        return {};
    }
    if (baAnsTcp.size() < 8) {
        return {};
    }
    QByteArray baAns = baAnsTcp.mid(6);
    appendCrc(baAns);
    return baAns;
}
