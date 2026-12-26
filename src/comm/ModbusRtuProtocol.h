// 20261226 Modbus RTU 被动侧 (从站): 站号 + PDU + CRC16, 功能码与 Modbus TCP 相同 (03/04/06/10), 保持寄存器 n = Dn
#pragma once

#include "comm/IPlcProtocol.h"

#include <cstdint>

class ModbusRtuProtocol : public IPlcProtocol
{
public:
    explicit ModbusRtuProtocol(int nStation = 1) : m_nStation(nStation) {}

    QString name() const override { return QStringLiteral("Modbus RTU"); }
    // 20261226 按功能码算长度再验 CRC; 总线上别的从站的请求和应答也能切出来 (handleFrame 不回复)
    FrameStatus extractFrame(const QByteArray& baBuffer, int& nLen) const override;
    QByteArray handleFrame(const QByteArray& baFrame, RegisterBank& bank, QString& strLog) const override;

    // 20261226 CRC16 (多项式 0xA001, 初值 0xFFFF), 发送时低字节在前
    static uint16_t crc16(const QByteArray& ba, int nLen);
    static void appendCrc(QByteArray& ba);
    // 20261226 前 nLen 字节是不是一帧 CRC 正确的报文
    static bool isCrcOk(const QByteArray& ba, int nLen);

private:
    int m_nStation = 1;  // 本机站号
};
