// 20261226 S7 / Modbus RTU 主动连接: 一问一答的主站收发
// 与 PlcServer 里 MC / 上位链路 / Modbus TCP 的 "发完不管" 不同: S7 要先连接再协商, RTU 总线同一时刻只能有一条请求,
// 所以这里排队发送, 收到应答或超时才发下一条; 写请求优先于读回。全部在主线程运行
#pragma once

#include "comm/CommOptions.h"
#include "comm/ProtocolFactory.h"

#include <QByteArray>
#include <QObject>
#include <QTimer>
#include <cstdint>
#include <deque>
#include <vector>

class QIODevice;
class QSerialPort;
class QTcpSocket;
class RegisterBank;

class MasterLink : public QObject
{
    Q_OBJECT
public:
    explicit MasterLink(RegisterBank* pBank, QObject* pParent = nullptr);
    ~MasterLink() override;

    void startS7(const QString& strHost, int nPort, const CommOptions& opt);  // 断线每 2 秒重连
    void startRtu(const CommOptions& opt);                                    // 串口打不开 / 拔掉后每 2 秒重试
    void startRtuOnDevice(QIODevice* pDevice, const CommOptions& opt);        // 用现成的已打开设备 (不持有, 单元测试用)
    void stop();

    bool isRunning() const { return m_bRunning; }
    bool isReady() const { return m_eState == State::Ready; }  // S7 = 协商完成; RTU = 串口已打开
    void setFrameLogEnabled(bool bEnabled) { m_bFrameLog = bEnabled; }

    // 20261226 排队写 / 读; 超长自动拆成多帧。写入值在调用时就取好, 同一地址连写两次会发两帧, 不会丢掉触发沿
    bool queueWrite(int nAddr, int nCount);
    bool queueRead(int nAddr, int nCount);

    // 20261226 [nAddr, nAddr+nCount) 拆成每帧不超过 nMax 字; bPair 时保证每段在 S7 高字在前映射后仍连续
    struct Range { int nAddr; int nCount; };
    static std::vector<Range> splitRange(int nAddr, int nCount, int nMax, bool bPair);

signals:
    void logMessage(const QString& strMsg, bool bError);
    void stateChanged();
    // 20261226 读回一段: vecBefore = 发请求那一刻本机的值, vecRemote = 对方的值
    void wordsRead(int nAddr, const std::vector<uint16_t>& vecBefore, const std::vector<uint16_t>& vecRemote);

private:
    enum class State { Offline, Connecting, WaitCotp, WaitSetup, Ready };
    struct Request {
        bool bWrite = false;
        int nAddr = 0;
        std::vector<uint16_t> vecWords;  // 写: 要写的值; 读: 发送时的本机快照 (长度即字数)
        int nTry = 0;                    // 已发送次数
    };

    void reset(ProtocolType eType, const CommOptions& opt);  // 停掉旧连接并记下新参数
    void tryConnect();                    // 连 TCP / 开串口
    void setReady();                      // 进入可收发状态
    void linkLost(const QString& strWhy); // 连接断开: 清队列, 等重连
    void pump();                          // 空闲时发下一条
    void sendCurrent();                   // 发送当前请求
    void finishCurrent();                 // 当前请求结束 (成功或对方报错)
    void onReadyRead();
    void onTimeout();
    void onPoll();                        // 开始一轮读回
    void parseS7();
    void parseRtu();
    void acceptRead(const std::vector<uint16_t>& vecRemote);
    void logRequestError(const QString& strWhy);
    void logFrame(const QString& strTitle, const QByteArray& baFrame);
    QString requestText() const;
    QByteArray buildS7() const;
    QByteArray buildRtu() const;
    int maxWords() const;

    RegisterBank* m_pBank = nullptr;     // 不持有
    ProtocolType m_eType = ProtocolType::SiemensS7;
    CommOptions m_opt;
    QString m_strHost;
    int m_nPort = 102;
    QIODevice* m_pDevice = nullptr;      // 当前收发设备 (下面两个之一, 或外部给的)
    QTcpSocket* m_pSocket = nullptr;
    QSerialPort* m_pSerial = nullptr;
    State m_eState = State::Offline;
    bool m_bRunning = false;
    bool m_bFrameLog = true;
    bool m_bFailLogged = false;          // 连不上 / 无应答已经报过, 恢复前不重复刷日志
    bool m_bReadErrLogged = false;       // 读回被对方拒绝已经报过, 读成功前不重复
    QByteArray m_baRx;
    std::deque<Request> m_queWrite;
    std::deque<Request> m_queRead;
    Request m_cur;                       // 正在等应答的请求
    bool m_bBusy = false;
    uint16_t m_uRef = 0;                 // S7 请求编号
    int m_nPdu = 240;                    // S7 协商后的 PDU
    QTimer m_timerReconnect;
    QTimer m_timerTimeout;
    QTimer m_timerGap;                   // RTU 帧间静默
    QTimer m_timerPoll;                  // 读回间隔
};
