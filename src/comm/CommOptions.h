// 20261226 西门子 S7 / Modbus RTU 的附加通信参数 (其余协议只用 IP + 端口)
#pragma once

#include <QString>

// 20261226 串口参数 (Modbus RTU); 数据位固定 8 (RTU 规定)
struct SerialOptions {
    QString strPort = QStringLiteral("COM1");  // 串口名
    int nBaud = 9600;                          // 波特率
    QChar chParity = QLatin1Char('N');         // 校验: N 无 / E 偶 / O 奇
    int nStopBits = 1;                         // 停止位 1 / 2
    int nStation = 1;                          // 站号 1~247: 从站模式 = 本机站号, 主站模式 = 对方站号
};

// 20261226 S7 参数; 机架 / 槽 / DB 号只在主动连接时用, 被动时任何 DB 号都映射到 D 区
struct S7Options {
    int nRack = 0;                // 机架
    int nSlot = 1;                // 槽: S7-1200/1500 = 1, S7-300 = 2
    int nDb = 1;                  // 主动连接时读写的 DB 号
    bool bHighWordFirst = false;  // 双字高字在前: 开 = DBD 按西门子原生 DInt/Real 读写; 关 = DBW(2n) 就是 Dn
};

// 20261226 主动连接时定时读回对方寄存器 (S7 / RTU 的对方只会应答, 不读就拿不到它写的回复)
struct ReadBackOptions {
    int nStart = 100;       // 起始 D 地址
    int nCount = 70;        // 字数
    int nIntervalMs = 200;  // 两轮之间的间隔, 0 = 不读
};

struct CommOptions {
    SerialOptions serial;
    S7Options s7;
    ReadBackOptions readBack;
};
