// 20261226 Modbus RTU 从站的串口收发: 收字节 → ModbusRtuProtocol 切帧处理 → 静默 3.5 字符后回复
#pragma once

#include "comm/CommOptions.h"

#include <QByteArray>
#include <QObject>
#include <QTimer>
#include <memory>

class IPlcProtocol;
class QIODevice;
class QSerialPort;
class RegisterBank;

namespace SerialUtil {
// 20261226 按参数打开串口 (8 数据位, 无流控)
bool open(QSerialPort& port, const SerialOptions& opt);
// 20261226 帧间静默 (ms, 向上取整): 3.5 个 11 位字符; 波特率高于 19200 固定按 1.75 ms
int frameGapMs(int nBaud);
// 20261226 参数的可读文本: "COM3 9600 8N1 站1"
QString text(const SerialOptions& opt);
}

class SerialSlave : public QObject
{
    Q_OBJECT
public:
    explicit SerialSlave(RegisterBank* pBank, QObject* pParent = nullptr);
    ~SerialSlave() override;

    bool start(const SerialOptions& opt);                              // 打开串口, 失败返回 false
    void startOnDevice(QIODevice* pDevice, const SerialOptions& opt);  // 用现成的已打开设备 (不持有, 单元测试用)
    void stop();
    bool isOpen() const { return m_pDevice != nullptr; }
    void setFrameLogEnabled(bool bEnabled) { m_bFrameLog = bEnabled; }

signals:
    void logMessage(const QString& strMsg, bool bError);
    void stateChanged();

private:
    void onReadyRead();
    void onIdle();     // 缓冲里剩半帧且总线已静默: 丢 1 字节重新找帧头
    void process();    // 切出所有完整帧

    RegisterBank* m_pBank = nullptr;
    std::unique_ptr<IPlcProtocol> m_pProtocol;
    SerialOptions m_opt;
    QSerialPort* m_pSerial = nullptr;
    QIODevice* m_pDevice = nullptr;
    QByteArray m_baRx;
    int m_nDropped = 0;  // 本次静默前累计丢弃的字节
    QTimer m_timerIdle;
    bool m_bFrameLog = true;
};
