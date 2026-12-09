// 20261209 ZJH BoardSimProtocol —— 仿真三菱板卡 (CC-Link IE 控制网板卡 + MDFUNC) + 网络 + PLC CPU
// 枢视 PLC 设置选「三菱板卡 · 模拟器仿真」时, 把 mdOpen / mdClose / mdReceiveEx / mdSendEx 原样发到这里;
// 本模拟器扮演: 视觉板卡 (网络 1 站 2)、网络、PLC CPU (网络 1 站 1)。寄存器区即 PLC CPU 的软元件 (W 在 RegisterBank::linkW 那块):
//   D: 按网络号 + 站号访问 PLC CPU 的 D (与真机一样只认网络 1 站 1, 错了回 101 / 70)
//   W: 链接寄存器, 网络刷新后全网一份; 视觉访问本卡 (网络 0 站 255) 或 PLC (网络 1 站 1) 读到的都是这一份。
//      视觉只能写自己的发送区 W200~W3FF (与工控机实测的网络参数一致), 写别处驱动照样回 0 但 PLC 看不到 —— 这里不落地并写告警日志
//
// 报文 (小端), 枢视 pv::plc 的 BoardSimLink 是另一头:
//   请求: "PVMD"(4) + 操作(1) + 保留(3) + 通道/路径(4) + 网络号(4) + 站号(4) + 软元件类型(4) + 首地址(4) + 字节数(4) [+ 写的数据]
//         操作: 1 mdOpen, 2 mdClose, 3 mdReceiveEx (读), 4 mdSendEx (写)
//   回复: "PVMD"(4) + 返回码(4) + 值(4) [+ 读到的数据]; 值 = mdOpen 的路径, 或读 / 写的字节数
#pragma once

#include "comm/IPlcProtocol.h"

class BoardSimProtocol : public IPlcProtocol
{
public:
    static constexpr int s_nHeaderBytes = 32;    // 请求头字节数
    static constexpr int s_nMaxBytes = 8192;     // 单次读写最多字节数 (枢视按 960 字分块, 即 1920 字节)
    static constexpr int s_nOpOpen = 1;          // mdOpen
    static constexpr int s_nOpClose = 2;         // mdClose
    static constexpr int s_nOpReceive = 3;       // mdReceiveEx
    static constexpr int s_nOpSend = 4;          // mdSendEx
    static constexpr int s_nDevD = 13;           // Mdfunc.h DevD
    static constexpr int s_nDevW = 24;           // Mdfunc.h DevW
    static constexpr int s_nPlcNetwork = 1;      // PLC CPU 所在网络号
    static constexpr int s_nPlcStation = 1;      // PLC CPU 站号
    static constexpr int s_nOwnStation = 255;    // 站号 255 = 本站 (配网络号 0)
    static constexpr int s_nVisionWFirst = 0x200;  // 视觉站 W 发送区首
    static constexpr int s_nVisionWLast = 0x3FF;   // 视觉站 W 发送区末
    static constexpr int s_nPath = 0x2A;         // mdOpen 给的路径 (固定值, 不区分连接)

    QString name() const override { return QStringLiteral("三菱板卡仿真 (CC-Link IE)"); }
    FrameStatus extractFrame(const QByteArray& baBuffer, int& nLen) const override;
    QByteArray handleFrame(const QByteArray& baFrame, RegisterBank& bank, QString& strLog) const override;
};
