// 20261209 ZJH 三菱板卡仿真协议实现
#include "comm/BoardSimProtocol.h"

#include "core/RegisterBank.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

const char s_szMagic[4] = { 'P', 'V', 'M', 'D' };  // 报文头标记

// 20261209 ZJH 读小端 32 位
int32_t readLE32(const uint8_t* p)
{
    return static_cast<int32_t>(static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
                                | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24));
}

// 20261209 ZJH 追加小端 32 位
void appendLE32(QByteArray& ba, int32_t nVal)
{
    const auto u = static_cast<uint32_t>(nVal);
    for (int i = 0; i < 4; ++i) {
        ba.append(static_cast<char>((u >> (8 * i)) & 0xFF));
    }
}

// 20261209 ZJH 组回复: 返回码 + 值 [+ 数据]
QByteArray makeAnswer(int32_t nRet, int32_t nValue, const QByteArray& baData = QByteArray())
{
    QByteArray baAns(s_szMagic, 4);
    appendLE32(baAns, nRet);
    appendLE32(baAns, nValue);
    baAns.append(baData);
    return baAns;
}

// 20261209 ZJH 软元件名 + 地址 (日志用; W 按十六进制)
QString devText(int nDev, int nAddr)
{
    if (nDev == BoardSimProtocol::s_nDevW) {
        return QStringLiteral("W%1").arg(nAddr, 0, 16).toUpper();
    }
    return QStringLiteral("D%1").arg(nAddr);
}

}  // namespace

IPlcProtocol::FrameStatus BoardSimProtocol::extractFrame(const QByteArray& baBuffer, int& nLen) const
{
    // 20261209 ZJH 开头不是 "PVMD": 丢 1 字节重同步
    const int nCheck = static_cast<int>(std::min<qsizetype>(4, baBuffer.size()));
    if (std::memcmp(baBuffer.constData(), s_szMagic, static_cast<size_t>(nCheck)) != 0) {
        nLen = 1;
        return FrameStatus::Garbage;
    }
    if (baBuffer.size() < s_nHeaderBytes) {
        return FrameStatus::Incomplete;  // 头没收齐
    }
    const auto* p = reinterpret_cast<const uint8_t*>(baBuffer.constData());
    const int nOp = p[4];                   // 操作
    const int32_t nBytes = readLE32(p + 28);  // 字节数
    // 20261209 ZJH 操作号或字节数不合法: 当垃圾丢 1 字节
    if (nOp < s_nOpOpen || nOp > s_nOpSend || nBytes < 0 || nBytes > s_nMaxBytes) {
        nLen = 1;
        return FrameStatus::Garbage;
    }
    const int nTotal = s_nHeaderBytes + (nOp == s_nOpSend ? nBytes : 0);  // 写带数据
    if (baBuffer.size() < nTotal) {
        return FrameStatus::Incomplete;
    }
    nLen = nTotal;
    return FrameStatus::Complete;
}

QByteArray BoardSimProtocol::handleFrame(const QByteArray& baFrame, RegisterBank& bank, QString& strLog) const
{
    const auto* p = reinterpret_cast<const uint8_t*>(baFrame.constData());
    const int nOp = p[4];                  // 操作
    const int32_t nChanOrPath = readLE32(p + 8);  // mdOpen: 通道号; 其余: 路径
    const int32_t nNet = readLE32(p + 12);  // 网络号
    const int32_t nSt = readLE32(p + 16);   // 站号
    const int32_t nDev = readLE32(p + 20);  // 软元件类型
    const int32_t nAddr = readLE32(p + 24); // 首地址
    const int32_t nBytes = readLE32(p + 28);  // 字节数
    // 20261209 ZJH 打开: 只有 CC-Link IE 控制网通道 151 (第 1 块板卡); 别的通道回 -8 (通道号不对)
    if (nOp == s_nOpOpen) {
        if (nChanOrPath != 151) {
            strLog = QStringLiteral("mdOpen 通道 %1 → -8 (仿真板卡只有通道 151)").arg(nChanOrPath);
            return makeAnswer(-8, 0);
        }
        strLog = QStringLiteral("mdOpen 通道 151 → 路径 %1").arg(s_nPath);
        return makeAnswer(0, s_nPath);
    }
    // 20261209 ZJH 关闭: 照回 0
    if (nOp == s_nOpClose) {
        strLog = QStringLiteral("mdClose");
        return makeAnswer(0, 0);
    }
    const bool bWrite = nOp == s_nOpSend;  // 写 / 读
    // 20261209 ZJH 路径不对: -1 (通道没打开)
    if (nChanOrPath != s_nPath) {
        strLog = QStringLiteral("%1 路径 %2 → -1").arg(bWrite ? QStringLiteral("写") : QStringLiteral("读")).arg(nChanOrPath);
        return makeAnswer(-1, 0);
    }
    // 20261209 ZJH 字节数要是偶数且非 0: 否则 -5 (字数不对)
    if (nBytes <= 0 || nBytes % 2 != 0) {
        return makeAnswer(-5, 0);
    }
    const bool bOwn = nNet == 0 && nSt == s_nOwnStation;                   // 访问本卡
    const bool bPlc = nNet == s_nPlcNetwork && nSt == s_nPlcStation;       // 访问 PLC CPU
    int32_t nRet = 0;  // 返回码
    // 20261209 ZJH 软元件和对象: D 只能访问 PLC CPU; W 本卡或 PLC 都行
    if (nDev == s_nDevD) {
        if (nNet != s_nPlcNetwork && !bOwn) {
            nRet = 101;  // 网络号不对
        } else if (!bPlc) {
            nRet = 70;   // 站号不对 (含本站: 板卡没有 D)
        }
    } else if (nDev == s_nDevW) {
        if (!bOwn && !bPlc) {
            nRet = nNet != s_nPlcNetwork ? 101 : 70;
        }
    } else {
        nRet = -3;  // 软元件类型不对
    }
    const int nWords = nBytes / 2;  // 字数
    // 20261209 ZJH W 落在链接寄存器 W 区 (没设 W 区时退回 D 区, 老用法 / 单测)
    RegisterBank& area = (nDev == s_nDevW && bank.linkW()) ? *bank.linkW() : bank;
    // 20261209 ZJH 地址越界: -2 (首地址不对)
    if (nRet == 0 && !RegisterBank::isRangeValid(nAddr, nWords)) {
        nRet = -2;
    }
    const QString strWhat = QStringLiteral("%1 网络 %2 站 %3 %4~%5")
                                .arg(bWrite ? QStringLiteral("写") : QStringLiteral("读"))
                                .arg(nNet).arg(nSt).arg(devText(nDev, nAddr)).arg(devText(nDev, nAddr + nWords - 1));
    if (nRet != 0) {
        strLog = QStringLiteral("%1 → %2").arg(strWhat).arg(nRet);
        return makeAnswer(nRet, 0);
    }
    // 20261209 ZJH 读: 寄存器区原样回
    if (!bWrite) {
        std::vector<uint16_t> vecWords;
        area.readWords(nAddr, nWords, vecWords);
        QByteArray baData;
        baData.reserve(nBytes);
        for (uint16_t uWord : vecWords) {
            baData.append(static_cast<char>(uWord & 0xFF));
            baData.append(static_cast<char>((uWord >> 8) & 0xFF));
        }
        strLog = strWhat;
        return makeAnswer(0, nBytes, baData);
    }
    std::vector<uint16_t> vecWords(static_cast<size_t>(nWords));  // 要写的字
    for (int i = 0; i < nWords; ++i) {
        vecWords[static_cast<size_t>(i)] = static_cast<uint16_t>(p[s_nHeaderBytes + 2 * i] | (p[s_nHeaderBytes + 2 * i + 1] << 8));
    }
    // 20261209 ZJH 视觉写本卡 W: 只有发送区内的字刷到网络上; 区外的驱动照回 0, 但 PLC 看不到
    if (nDev == s_nDevW && bOwn) {
        const int nFirst = std::max(nAddr, s_nVisionWFirst);             // 落在发送区的首
        const int nLast = std::min(nAddr + nWords - 1, s_nVisionWLast);  // 落在发送区的末
        if (nFirst <= nLast) {
            area.writeWords(nFirst, std::vector<uint16_t>(vecWords.begin() + (nFirst - nAddr), vecWords.begin() + (nLast - nAddr + 1)));
        }
        if (nFirst != nAddr || nLast != nAddr + nWords - 1) {
            strLog = QStringLiteral("%1 → 0, 但有字不在视觉站发送区 W200~W3FF, PLC 看不到 (查视觉发送区偏移)").arg(strWhat);
            return makeAnswer(0, nBytes);
        }
        strLog = strWhat;
        return makeAnswer(0, nBytes);
    }
    area.writeWords(nAddr, vecWords);
    strLog = strWhat;
    return makeAnswer(0, nBytes);
}
