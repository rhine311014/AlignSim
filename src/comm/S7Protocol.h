// 20261226 西门子 S7 通信 (ISO-on-TCP, 默认端口 102) 被动侧: 扮演 S7 PLC, 应答连接 / 协商 / 读变量 / 写变量
// 地址: DBn.DBB(2k) / DBB(2k+1) = Dk 的高 / 低字节, 即 DBW(2k) = Dk; DB 号不区分, 都落在同一块 D 区
#pragma once

#include "comm/IPlcProtocol.h"

class S7Protocol : public IPlcProtocol
{
public:
    static constexpr int s_nMaxPdu = 480;  // 协商上限: 加 7 字节头仍小于常见的 512 字节 TPDU, 不用分片

    explicit S7Protocol(bool bHighWordFirst = false) : m_bHighWordFirst(bHighWordFirst) {}

    QString name() const override { return QStringLiteral("西门子 S7"); }
    FrameStatus extractFrame(const QByteArray& baBuffer, int& nLen) const override { return splitFrame(baBuffer, nLen); }
    QByteArray handleFrame(const QByteArray& baFrame, RegisterBank& bank, QString& strLog) const override;

    // 20261226 按 TPKT 头切帧 (主动侧共用)
    static FrameStatus splitFrame(const QByteArray& baBuffer, int& nLen);
    // 20261226 DB 里第 n 个字对应的 D 地址 (反过来也一样): 高字在前时每对字互换
    static int mapWord(int nWord, bool bHighWordFirst) { return bHighWordFirst ? (nWord ^ 1) : nWord; }

private:
    bool m_bHighWordFirst = false;  // 双字高字在前
};
