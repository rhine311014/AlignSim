// 20261226 S7 被动侧实现
// 帧结构: TPKT(4) + COTP + S7 头(请求 10 / 应答 12) + 参数 + 数据, 多字节都是高字节在前
#include "comm/S7Protocol.h"

#include "core/RegisterBank.h"

#include <QStringList>
#include <algorithm>
#include <cstdint>
#include <vector>

namespace {
constexpr int s_nMaxTpkt = 8192;            // TPKT 长度上限, 超过按垃圾处理
constexpr uint8_t s_uCotpConnect = 0xE0;    // COTP 连接请求
constexpr uint8_t s_uCotpConfirm = 0xD0;    // COTP 连接确认
constexpr uint8_t s_uCotpData = 0xF0;       // COTP 数据
constexpr uint8_t s_uFuncSetup = 0xF0;      // 通信协商
constexpr uint8_t s_uFuncRead = 0x04;       // 读变量
constexpr uint8_t s_uFuncWrite = 0x05;      // 写变量
constexpr uint8_t s_uAreaDb = 0x84;         // 数据块区
constexpr uint8_t s_uItemOk = 0xFF;         // 变量返回码: 成功
constexpr uint8_t s_uItemBadAddr = 0x05;    // 变量返回码: 地址越界
constexpr uint8_t s_uItemBadType = 0x06;    // 变量返回码: 类型不支持
constexpr uint8_t s_uItemMismatch = 0x07;   // 变量返回码: 长度与类型不一致
constexpr uint8_t s_uItemNoObject = 0x0A;   // 变量返回码: 对象不存在

int be16(const uint8_t* p) { return (p[0] << 8) | p[1]; }

void appendBe16(QByteArray& ba, int nVal)
{
    ba.append(static_cast<char>((nVal >> 8) & 0xFF));
    ba.append(static_cast<char>(nVal & 0xFF));
}

// 20261226 请求里的一个变量
struct Item {
    uint8_t uError = s_uItemOk;  // 解析阶段就能判定的错误
    bool bBit = false;           // 位访问
    int nDb = 0;                 // DB 号 (只写日志)
    int nByte = 0;               // 起始字节
    int nBit = 0;                // 位号 (位访问)
    int nBytes = 0;              // 字节数
    uint8_t uDataType = 0x04;    // 应答数据的类型码: 3 位, 4 字节/字, 5 整数 (长度按位), 7 Real, 9 字符 (长度按字节)

    QString text() const
    {
        return bBit ? QStringLiteral("DB%1.DBX%2.%3").arg(nDb).arg(nByte).arg(nBit)
                    : QStringLiteral("DB%1.DBB%2×%3 (D%4)").arg(nDb).arg(nByte).arg(nBytes).arg(nByte / 2);
    }
};

// 20261226 解析 12 字节的 S7ANY 变量描述
Item parseItem(const uint8_t* p, int nItemLen)
{
    Item item;
    if (nItemLen != 12 || p[2] != 0x10) {
        item.uError = s_uItemBadType;  // 符号寻址等不支持
        return item;
    }
    const int nCount = be16(p + 4);
    item.nDb = be16(p + 6);
    const int nBitAddr = (p[9] << 16) | (p[10] << 8) | p[11];
    item.nByte = nBitAddr / 8;
    item.nBit = nBitAddr % 8;
    int nUnit = 0;  // 单个元素的字节数
    switch (p[3]) {
    case 0x01: item.bBit = true; nUnit = 1; item.uDataType = 0x03; break;  // BOOL
    case 0x02: nUnit = 1; break;                                          // BYTE
    case 0x03: nUnit = 1; item.uDataType = 0x09; break;                    // CHAR
    case 0x04: nUnit = 2; break;                                          // WORD
    case 0x05: nUnit = 2; item.uDataType = 0x05; break;                    // INT
    case 0x06: nUnit = 4; break;                                          // DWORD
    case 0x07: nUnit = 4; item.uDataType = 0x05; break;                    // DINT
    case 0x08: nUnit = 4; item.uDataType = 0x07; break;                    // REAL
    default: item.uError = s_uItemBadType; return item;
    }
    item.nBytes = nUnit * nCount;
    if (p[8] != s_uAreaDb) {
        item.uError = s_uItemNoObject;  // 只有数据块, 没有 M / I / Q
    } else if (nCount < 1 || (item.bBit && nCount != 1) || (!item.bBit && item.nBit != 0)) {
        item.uError = s_uItemBadType;
    } else if (item.nByte + item.nBytes > RegisterBank::s_nRegisterCount * 2) {
        item.uError = s_uItemBadAddr;
    }
    return item;
}

// 20261226 覆盖 [nByte, nByte+nBytes) 的 D 区范围; 高字在前时两头补成整对
void coveringWords(int nByte, int nBytes, bool bHighWordFirst, int& nFirst, int& nCount)
{
    nFirst = nByte / 2;
    int nLast = (nByte + nBytes - 1) / 2;
    if (bHighWordFirst) {
        nFirst &= ~1;
        nLast |= 1;
    }
    nCount = nLast - nFirst + 1;
}

bool readBytes(const RegisterBank& bank, const Item& item, bool bHighWordFirst, QByteArray& baOut)
{
    int nFirst = 0;
    int nCount = 0;
    coveringWords(item.nByte, item.nBytes, bHighWordFirst, nFirst, nCount);
    std::vector<uint16_t> vecWords;
    if (!bank.readWords(nFirst, nCount, vecWords)) {
        return false;
    }
    baOut.resize(item.nBytes);
    for (int i = 0; i < item.nBytes; ++i) {
        const int nPos = item.nByte + i;
        const uint16_t uWord = vecWords[S7Protocol::mapWord(nPos / 2, bHighWordFirst) - nFirst];
        baOut[i] = static_cast<char>((nPos % 2 == 0) ? (uWord >> 8) : (uWord & 0xFF));
    }
    if (item.bBit) {
        baOut[0] = static_cast<char>((static_cast<uint8_t>(baOut[0]) >> item.nBit) & 1);
    }
    return true;
}

// 20261226 半个字 / 一位的写要读改写, 整段在寄存器锁内完成, 不会冲掉脚本同时写的另一半
bool writeBytes(RegisterBank& bank, const Item& item, bool bHighWordFirst, const uint8_t* pData)
{
    int nFirst = 0;
    int nCount = 0;
    coveringWords(item.nByte, item.nBytes, bHighWordFirst, nFirst, nCount);
    return bank.updateWords(nFirst, nCount, [&](std::vector<uint16_t>& vecWords) {
        for (int i = 0; i < item.nBytes; ++i) {
            const int nPos = item.nByte + i;
            uint16_t& uWord = vecWords[S7Protocol::mapWord(nPos / 2, bHighWordFirst) - nFirst];
            const int nShift = (nPos % 2 == 0) ? 8 : 0;
            uint8_t uByte = pData[i];
            if (item.bBit) {
                const uint8_t uMask = static_cast<uint8_t>(1 << item.nBit);
                const uint8_t uOld = static_cast<uint8_t>(uWord >> nShift);
                uByte = (pData[i] & 1) ? (uOld | uMask) : (uOld & ~uMask);
            }
            uWord = static_cast<uint16_t>((uWord & ~(0xFF << nShift)) | (uByte << nShift));
        }
        return true;
    });
}

// 20261226 组 S7 应答 (ROSCTR 3): 回显请求编号, nError = 错误类别 << 8 | 错误码
QByteArray makeAnswer(const uint8_t* pS7, const QByteArray& baParam, const QByteArray& baData, int nError = 0)
{
    QByteArray ba;
    ba.append(char(0x03)).append(char(0x00));
    appendBe16(ba, 7 + 12 + static_cast<int>(baParam.size() + baData.size()));
    ba.append(char(0x02)).append(static_cast<char>(s_uCotpData)).append(static_cast<char>(0x80));
    ba.append(char(0x32)).append(char(0x03)).append(2, '\0');
    ba.append(reinterpret_cast<const char*>(pS7 + 4), 2);
    appendBe16(ba, static_cast<int>(baParam.size()));
    appendBe16(ba, static_cast<int>(baData.size()));
    appendBe16(ba, nError);
    return ba + baParam + baData;
}
}  // namespace

IPlcProtocol::FrameStatus S7Protocol::splitFrame(const QByteArray& baBuffer, int& nLen)
{
    const auto* p = reinterpret_cast<const uint8_t*>(baBuffer.constData());
    const int nSize = static_cast<int>(baBuffer.size());
    if (nSize >= 1 && (p[0] != 0x03 || (nSize >= 2 && p[1] != 0x00))) {
        nLen = 1;
        return FrameStatus::Garbage;
    }
    if (nSize < 4) {
        return FrameStatus::Incomplete;
    }
    const int nTotal = be16(p + 2);
    if (nTotal < 7 || nTotal > s_nMaxTpkt) {
        nLen = 1;
        return FrameStatus::Garbage;
    }
    if (nSize < nTotal) {
        return FrameStatus::Incomplete;
    }
    nLen = nTotal;
    return FrameStatus::Complete;
}

QByteArray S7Protocol::handleFrame(const QByteArray& baFrame, RegisterBank& bank, QString& strLog) const
{
    const auto* p = reinterpret_cast<const uint8_t*>(baFrame.constData());
    const int nSize = static_cast<int>(baFrame.size());
    const int nS7 = 5 + p[4];  // COTP 头长度不含自己这一字节
    if (nS7 > nSize) {
        strLog = QStringLiteral("S7 COTP 头长度错误");
        return {};
    }
    // ---------- 连接请求 → 连接确认: 引用号对调, 其余参数 (TPDU 大小 / TSAP) 原样回显 ----------
    if (p[5] == s_uCotpConnect) {
        if (p[4] < 6) {
            strLog = QStringLiteral("S7 连接请求过短");
            return {};
        }
        QByteArray baAns = baFrame.left(nS7);
        baAns[2] = static_cast<char>((nS7 >> 8) & 0xFF);
        baAns[3] = static_cast<char>(nS7 & 0xFF);
        baAns[5] = static_cast<char>(s_uCotpConfirm);
        baAns[6] = baFrame[8];
        baAns[7] = baFrame[9];
        baAns[8] = 0x00;
        baAns[9] = 0x01;
        strLog = QStringLiteral("S7 连接请求");
        return baAns;
    }
    if (p[5] != s_uCotpData || p[4] != 2) {
        strLog = QStringLiteral("S7 不支持的 COTP 类型 0x%1").arg(p[5], 2, 16, QLatin1Char('0'));
        return {};
    }
    if (!(p[6] & 0x80)) {
        strLog = QStringLiteral("S7 不支持分片报文");
        return {};
    }
    // ---------- S7 头 ----------
    const uint8_t* pS7 = p + nS7;
    const int nS7Size = nSize - nS7;
    if (nS7Size < 11 || pS7[0] != 0x32 || pS7[1] != 0x01) {
        strLog = QStringLiteral("S7 只支持作业请求 (读写变量), 本帧不回复");
        return {};
    }
    const int nParam = be16(pS7 + 6);
    const int nData = be16(pS7 + 8);
    if (nParam < 1 || 10 + nParam + nData != nS7Size) {
        strLog = QStringLiteral("S7 参数 / 数据长度与报文不符");
        return {};
    }
    const uint8_t* pParam = pS7 + 10;
    const uint8_t* pData = pParam + nParam;
    const uint8_t uFunc = pParam[0];

    // ---------- 协商: 并行数回显, PDU 取双方较小值 ----------
    if (uFunc == s_uFuncSetup && nParam == 8) {
        const int nPdu = std::min(be16(pParam + 6), s_nMaxPdu);
        QByteArray baParam(reinterpret_cast<const char*>(pParam), 6);
        appendBe16(baParam, nPdu);
        strLog = QStringLiteral("S7 协商 PDU=%1").arg(nPdu);
        return makeAnswer(pS7, baParam, {});
    }
    if ((uFunc != s_uFuncRead && uFunc != s_uFuncWrite) || nParam < 2) {
        strLog = QStringLiteral("S7 不支持的功能码 0x%1").arg(uFunc, 2, 16, QLatin1Char('0'));
        return makeAnswer(pS7, {}, {}, 0x8104);
    }

    // ---------- 读 / 写变量 ----------
    const bool bWrite = (uFunc == s_uFuncWrite);
    std::vector<Item> vecItems;
    int nPos = 2;
    for (int i = 0; i < pParam[1]; ++i) {
        // 每个描述: 0x12, 后续长度, 内容; 长度为奇数时补 1 字节对齐
        const int nItemLen = (nPos + 2 <= nParam) ? 2 + pParam[nPos + 1] : 0;
        if (nItemLen < 3 || pParam[nPos] != 0x12 || nPos + nItemLen > nParam) {
            strLog = QStringLiteral("S7 变量描述格式错误");
            return makeAnswer(pS7, {}, {}, 0x8500);
        }
        vecItems.push_back(parseItem(pParam + nPos, nItemLen));
        nPos += nItemLen + (nItemLen % 2);
    }

    QStringList lstText;
    QByteArray baAnsData;
    int nOff = 0;  // 写数据区的当前位置
    for (size_t i = 0; i < vecItems.size(); ++i) {
        const Item& item = vecItems[i];
        uint8_t uRet = item.uError;
        if (bWrite) {
            // 数据头: 保留, 类型码, 长度 (3/4/5 按位, 其余按字节); 奇数字节后补 1 字节
            if (nOff + 4 > nData) {
                strLog = QStringLiteral("S7 写数据长度不足");
                return makeAnswer(pS7, {}, {}, 0x8500);
            }
            const uint8_t uType = pData[nOff + 1];
            const int nRaw = be16(pData + nOff + 2);
            const int nBytes = (uType >= 0x03 && uType <= 0x05) ? (nRaw + 7) / 8 : nRaw;
            if (nOff + 4 + nBytes > nData) {
                strLog = QStringLiteral("S7 写数据长度不足");
                return makeAnswer(pS7, {}, {}, 0x8500);
            }
            if (uRet == s_uItemOk && nBytes != item.nBytes) {
                uRet = s_uItemMismatch;
            }
            if (uRet == s_uItemOk && !writeBytes(bank, item, m_bHighWordFirst, pData + nOff + 4)) {
                uRet = s_uItemBadAddr;
            }
            nOff += 4 + nBytes + (nBytes % 2);
            baAnsData.append(static_cast<char>(uRet));
        } else {
            QByteArray baValue;
            if (uRet == s_uItemOk && !readBytes(bank, item, m_bHighWordFirst, baValue)) {
                uRet = s_uItemBadAddr;
            }
            if (baAnsData.size() % 2) {
                baAnsData.append('\0');  // 上一个变量是奇数字节: 补齐
            }
            baAnsData.append(static_cast<char>(uRet));
            if (uRet == s_uItemOk) {
                const bool bBitLen = (item.uDataType == 0x04 || item.uDataType == 0x05);
                baAnsData.append(static_cast<char>(item.uDataType));
                appendBe16(baAnsData, item.bBit ? 1 : (bBitLen ? item.nBytes * 8 : item.nBytes));
                baAnsData.append(baValue);
            } else {
                baAnsData.append(3, '\0');
            }
            if (12 + 2 + baAnsData.size() > s_nMaxPdu) {
                strLog = QStringLiteral("S7 读取超过 PDU 上限 %1 字节").arg(s_nMaxPdu);
                return makeAnswer(pS7, {}, {}, 0x8500);
            }
        }
        lstText << (uRet == s_uItemOk ? item.text()
                                      : QStringLiteral("%1 失败 0x%2").arg(item.text()).arg(uRet, 2, 16, QLatin1Char('0')));
    }
    strLog = QStringLiteral("S7 %1 %2").arg(bWrite ? QStringLiteral("写") : QStringLiteral("读"), lstText.join(QStringLiteral(", ")));
    return makeAnswer(pS7, QByteArray(reinterpret_cast<const char*>(pParam), 2), baAnsData);
}
