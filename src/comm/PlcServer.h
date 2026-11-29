// 20261024 ZJH PlcServer —— 模拟 PLC 的 TCP 服务端
// 视觉软件作为客户端连接进来读写寄存器; 每个连接维护独立接收缓冲区, 用协议的 extractFrame 处理半包/粘包
// 运行在主线程 (Qt 事件循环驱动), 所有槽函数都在主线程执行
#pragma once

#include "comm/IPlcProtocol.h"
#include "comm/ProtocolFactory.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTcpServer>
#include <atomic>
#include <deque>
#include <memory>
#include <vector>

class QTcpSocket;
class QTimer;
class RegisterBank;

// 20261129 ZJH 客户端主站「按需读回」参数: 本机置触发后周期读远端回复区, 直到读到回复触发或超时
//   默认值与 scripts/lib/handshake.lua 的 DEFAULT_REGS / 等待参数一致 (触发 D100, 回复区 D150~D159, 每 10ms, 超时 30s)
struct ClientReadBackConfig {
    int nTrigAddr = 100;              // 本机触发寄存器 (Int32, 占 2 字): 写入非 0 开始/重新读回, 写 0 停止
    int nReplyAddr = 150;             // 远端回复区起始地址
    int nReplyCount = 10;             // 回复区字数 (回复触发 + 回复码 + 目标位置 3×Int32)
    int nAnsTrigAddr = 150;           // 回复触发 (Int32, 须在回复区内): 读到非 0 即视为收到应答
    int nIntervalMs = 10;             // 读回周期 (同 handshake pollMs; 上一次读未应答时不重发)
    int nTimeoutMs = 30000;           // 读回总超时 (同 handshake timeoutMs)
    int nRequestTimeoutMs = 1000;     // 单次读请求无应答超时: 超时后作废, 重新发读

    // 20261129 ZJH 全部字段相等
    bool sameAs(const ClientReadBackConfig& o) const
    {
        return nTrigAddr == o.nTrigAddr && nReplyAddr == o.nReplyAddr && nReplyCount == o.nReplyCount
               && nAnsTrigAddr == o.nAnsTrigAddr && nIntervalMs == o.nIntervalMs && nTimeoutMs == o.nTimeoutMs
               && nRequestTimeoutMs == o.nRequestTimeoutMs;
    }
};

class PlcServer : public QObject
{
    Q_OBJECT
public:
    explicit PlcServer(RegisterBank* pBank, QObject* pParent = nullptr);
    ~PlcServer() override;

    // 20261024 ZJH 【服务端模式】按指定协议在 strIp:nPort 开始监听; 已在监听/连接时先停止
    bool start(ProtocolType eType, const QString& strIp, int nPort);
    // 20261026 ZJH 【客户端模式】作为 TCP 客户端主动连接远端服务端 strIp:nPort (断线自动重连, 既可响应远端指令也可主动同步寄存器)
    bool startClient(ProtocolType eType, const QString& strIp, int nPort);
    // 20261024 ZJH 停止监听或客户端连接并断开所有套接字
    void stop();

    // 20261026 ZJH 是否输出逐帧收发日志; 关闭后不再做十六进制/文本转换, 高频轮询时省掉主线程开销
    void setFrameLogEnabled(bool bEnabled) { m_bFrameLog = bEnabled; }
    bool isFrameLogEnabled() const { return m_bFrameLog; }

    // 20261026 ZJH 客户端模式下是否作为主站主动向远端发送读写请求同步 D100~D169 握手区
    // 20261129 ZJH 开启时: 本机改值推送远端 + 置触发后按需读回远端回复区 (见 ClientReadBackConfig); 关闭时两者都停
    void setClientMasterPoll(bool bEnabled);
    bool isClientMasterPoll() const { return m_bClientMasterPoll; }
    // 20261129 ZJH 按需读回的配置参数 (comm.readBack; 非法值返回 false 且不修改); 参数有变化且正在读回时立即停止,
    //   等下次置触发按新参数开始. 只在本对象线程调用
    bool setClientReadBack(const ClientReadBackConfig& cfg);
    // 20261129 ZJH 当前生效的读回参数 (脚本覆盖时为覆盖值, 否则为配置参数); 只在本对象线程读
    const ClientReadBackConfig& clientReadBack() const { return m_cfgReadBack; }
    // 20261129 ZJH 校验读回参数 (纯函数, 任意线程); 非法时 pErr 给出中文原因
    static bool validateReadBack(const ClientReadBackConfig& cfg, QString* pErr);
    // 20261129 ZJH 【任意线程】脚本覆盖读回参数 (handshake 按实际 regs/pollMs/timeoutMs 设置); 排队到本对象线程执行,
    //   单次请求超时沿用配置值; 调用前须先用 validateReadBack 校验
    void requestReadBackOverride(const ClientReadBackConfig& cfg);
    // 20261129 ZJH 【任意线程】撤销脚本覆盖, 恢复配置参数 (脚本结束时由 LuaEngine 调用)
    void requestReadBackReset();
    bool isReadBackActive() const { return m_bReadBackActive; }

    // 20261026 ZJH 客户端模式下主动向远端发送一次批量写/读请求
    bool clientSendWrite(int nStartAddr, int nWordCount);
    bool clientSendRead(int nStartAddr, int nWordCount);

    bool isClientMode() const { return m_bClientMode; }
    bool isListening() const { return m_server.isListening(); }
    bool isClientRunning() const { return m_bClientMode && m_bClientRunning; }
    bool isClientConnected() const;
    bool isActive() const { return isListening() || isClientRunning(); }
    int clientCount() const { return static_cast<int>(m_hashBuffers.size()); }
    QString targetEndpoint() const { return QStringLiteral("%1:%2").arg(m_strClientHost).arg(m_nClientPort); }
    QString errorString() const { return m_server.errorString(); }

signals:
    // 20261024 ZJH 通信日志 (收发报文/解析结果), bError 表示异常类日志
    void logMessage(const QString& strMsg, bool bError);
    // 20261024 ZJH 客户端连接数或连接状态变化
    void clientCountChanged(int nCount);

private slots:
    void onNewConnection();     // [服务端] 有新客户端接入
    void onClientConnected();   // [客户端] 成功连上远端服务端
    void onReadyRead();         // 某套接字有数据可读
    void onDisconnected();      // 某套接字断开
    void onReconnectTick();     // [客户端] 断线自动重连定时尝试
    void onReadBackTick();      // 20261129 ZJH [客户端主站] 按需读回: 周期读远端回复区 (直到收到应答/超时)
    void onLocalRegistersChanged(int nAddr, int nCount);  // [客户端] 本机寄存器变化时主动推送远端
    void onGarbageLogTick();    // 20261129 ZJH 垃圾数据日志限频窗口结束: 汇总窗口内被合并的字节数

private:
    // 20261024 ZJH 把报文转成日志文本: ASCII 协议显示可读文本, 二进制显示十六进制
    QString frameToText(const QByteArray& baFrame) const;
    // 20261026 ZJH 客户端主站模式: 识别并消费远端服务端返回的读/写应答帧; 返回 0 表示不是应答帧(交由被动协议处理), >0 表示消费字节数
    int tryConsumeClientResponse(const QByteArray& baBuffer);
    // 20261129 ZJH 主动读请求的应答数据: 按待应答队列首项写入本机 (标记来自远端, 不回推); 读回请求只在读到回复触发时写入
    void onClientReadData(const std::vector<uint16_t>& vecWords);
    // 20261129 ZJH 主动读请求的错误应答 (无数据): 作废待应答队列首项
    void onClientReadError();
    // 20261129 ZJH 按需读回启停; strReason 非空时记日志 (bError 红字)
    void startReadBack();
    // 20261129 ZJH 切换生效的读回参数 (本对象线程): 与当前相同则什么都不做, 否则停止进行中的读回后替换
    void applyReadBack(const ClientReadBackConfig& cfg);
    void stopReadBack(const QString& strReason, bool bError);
    // 20261129 ZJH 本机寄存器变化 [nAddr, nAddr+nCount) 是否覆盖触发寄存器 → 开始/停止读回
    void checkReadBackTrigger(int nAddr, int nCount);
    bool sendRead(int nStartAddr, int nWordCount, bool bReadBack);
    QByteArray buildClientReadFrame(int nAddr, int nCount) const;
    QByteArray buildClientWriteFrame(int nAddr, int nCount) const;
    // 20261129 ZJH 本机寄存器变化是否推送远端 (客户端模式 + 运行中 + 勾选改值写远端), 主线程改、任意线程读
    void updatePushFlag();
    // 20261129 ZJH 记录一次 onReadyRead 内合并的垃圾数据 (限频: 1 秒内只记 1 条, 其余汇总)
    void noteGarbage(const QByteArray& baPreview, int nBytes);

    RegisterBank* m_pBank = nullptr;                // 共享寄存器区 (不持有)
    QTcpServer m_server;                            // 监听服务 (服务端模式)
    QTcpSocket* m_pClientSocket = nullptr;          // 主动连接套接字 (客户端模式)
    QTimer* m_pReconnectTimer = nullptr;            // 客户端断线重连定时器
    QTimer* m_pReadBackTimer = nullptr;             // 20261129 ZJH 客户端主站按需读回定时器
    bool m_bClientMode = false;                     // 当前是否为客户端模式
    bool m_bClientRunning = false;                  // 客户端是否处于启动状态
    bool m_bClientMasterPoll = true;                // 客户端是否主动读写远端寄存器
    bool m_bUpdatingFromRemote = false;             // 防止远端回写本机时再次触发外推 (20261129 ZJH 只在本对象线程读写)
    std::atomic<bool> m_bPushToRemote{ false };     // 20261129 ZJH 寄存器变化是否推送远端 (Lua 线程的 DirectConnection 也读)
    QTimer* m_pGarbageLogTimer = nullptr;           // 20261129 ZJH 垃圾数据日志限频窗口
    int m_nGarbagePendingBytes = 0;                 // 20261129 ZJH 限频窗口内被合并未记录的垃圾字节数
    QByteArray m_baGarbagePendingPreview;           // 20261129 ZJH 被合并垃圾数据的开头 (日志预览)
    QString m_strClientHost;                        // 客户端目标 IP
    int m_nClientPort = 7110;                       // 客户端目标端口
    // 20261129 ZJH 已发出、未应答的主动读请求 (TCP 上应答按发送顺序到达, 应答对队首); 原先只记最近一次读地址,
    //   读请求未应答时又推送写, 基恩士读应答会因「最近一次是写」被丢弃
    struct PendingRead {
        int nAddr = 0;            // 起始地址
        int nCount = 0;           // 字数
        bool bReadBack = false;   // 是否为按需读回发出的
        qint64 nSentMs = 0;       // 发出时刻 (m_tmMono)
    };
    std::deque<PendingRead> m_deqPendingReads;
    bool m_bLastReqWasWrite = false;                // 最近一次主动请求是否为写 (错误应答归属判断)
    ClientReadBackConfig m_cfgReadBack;             // 20261129 ZJH 当前生效的按需读回参数
    ClientReadBackConfig m_cfgReadBackBase;         // 20261129 ZJH 配置参数 (comm.readBack), 脚本覆盖撤销后恢复为它
    std::vector<uint16_t> m_vecReadBackCandidate;   // 20261129 ZJH 上一次读到的回复区 (触发非 0, 待第二次读确认); 空 = 无
    bool m_bReadBackActive = false;                 // 20261129 ZJH 是否正在按需读回
    qint64 m_nReadBackStartMs = 0;                  // 20261129 ZJH 本轮读回开始时刻 (m_tmMono)
    QElapsedTimer m_tmMono;                         // 20261129 ZJH 单调计时 (读回超时/单次请求超时)
    std::unique_ptr<IPlcProtocol> m_pProtocol;      // 当前协议
    ProtocolType m_eType = ProtocolType::McBinary;  // 当前协议类型
    QHash<QTcpSocket*, QByteArray> m_hashBuffers;   // 每个连接的接收缓冲区
    bool m_bFrameLog = true;                        // 是否输出逐帧收发日志
};
