// 20261024 ZJH PlcServer —— 模拟 PLC 的 TCP 服务端
// 视觉软件作为客户端连接进来读写寄存器; 每个连接维护独立接收缓冲区, 用协议的 extractFrame 处理半包/粘包
// 运行在主线程 (Qt 事件循环驱动), 所有槽函数都在主线程执行
#pragma once

#include "comm/IPlcProtocol.h"
#include "comm/ProtocolFactory.h"

#include <QHash>
#include <QObject>
#include <QTcpServer>
#include <atomic>
#include <memory>

class MasterLink;
class QTcpSocket;
class QTimer;
class RegisterBank;
class SerialSlave;

class PlcServer : public QObject
{
    Q_OBJECT
public:
    explicit PlcServer(RegisterBank* pBank, QObject* pParent = nullptr);
    ~PlcServer() override;

    // 20261226 S7 / Modbus RTU 的附加参数, 下次 start / startClient 时生效
    void setOptions(const CommOptions& opt) { m_opt = opt; }

    // 20261024 ZJH 【服务端模式】按指定协议在 strIp:nPort 开始监听; 已在监听/连接时先停止
    bool start(ProtocolType eType, const QString& strIp, int nPort);
    // 20261026 ZJH 【客户端模式】作为 TCP 客户端主动连接远端服务端 strIp:nPort (断线自动重连, 既可响应远端指令也可主动同步寄存器)
    bool startClient(ProtocolType eType, const QString& strIp, int nPort);
    // 20261024 ZJH 停止监听或客户端连接并断开所有套接字
    void stop();

    // 20261026 ZJH 是否输出逐帧收发日志; 关闭后不再做十六进制/文本转换, 高频轮询时省掉主线程开销
    void setFrameLogEnabled(bool bEnabled);
    bool isFrameLogEnabled() const { return m_bFrameLog; }

    // 20261026 ZJH 客户端模式下是否作为主站主动向远端发送读写请求同步 D100~D169 握手区
    void setClientMasterPoll(bool bEnabled);
    bool isClientMasterPoll() const { return m_bClientMasterPoll; }

    // 20261026 ZJH 客户端模式下主动向远端发送一次批量写/读请求
    bool clientSendWrite(int nStartAddr, int nWordCount);
    bool clientSendRead(int nStartAddr, int nWordCount);

    bool isClientMode() const { return m_bClientMode; }
    bool isListening() const;  // TCP 监听中, 或 RTU 从站串口已打开
    bool isClientRunning() const { return m_bClientMode && m_bClientRunning; }
    bool isClientConnected() const;
    bool isActive() const { return isListening() || isClientRunning(); }
    int clientCount() const { return static_cast<int>(m_hashBuffers.size()); }
    QString targetEndpoint() const;
    QString errorString() const { return m_server.errorString(); }

    // 20261126 ZJH 【客户端模式】应答切帧的两个纯函数 (不碰成员, 单元测试可直接调)
    // MC 3E ASCII 应答 (缓冲以 "D000" 开头时调用): 返回 -1 = 半包继续等; 1 = 长度字段非法, 丢 1 字节重同步;
    //   >= 22 = 整帧字节数 (18 字节头 + 长度字段给出的字符数, 其中至少含 4 个字符的结束码)
    static int mcAsciiResponseLength(const QByteArray& baBuffer);
    // 上位链路应答: 按 CR 切帧, CR 后面的 LF 可有可无 (只有 LF 结尾的行也认)
    // 返回 -1 = 半包继续等; > 0 = 要消费的字节数 (含行尾符); nLineLen 输出行内容的长度 (不含行尾符)
    // 缓冲开头是上一帧留下的 LF 时返回 1、nLineLen = 0 (只吃掉这个 LF)
    static int keyenceResponseLength(const QByteArray& baBuffer, int& nLineLen);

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
    void onMasterPollTick();    // [客户端] 主站定时轮询远端握手寄存器
    void onLocalRegistersChanged(int nAddr, int nCount);  // [客户端] 本机寄存器变化时主动推送远端

private:
    // 20261226 主动连接时是否走一问一答的 MasterLink
    static bool usesMasterLink(ProtocolType eType) { return eType == ProtocolType::SiemensS7 || eType == ProtocolType::ModbusRtu; }
    // 20261226 把读回的一段写进本机寄存器; 发请求之后本机又改过的字保留本机的值
    void applyRemoteWords(int nAddr, const std::vector<uint16_t>& vecBefore, const std::vector<uint16_t>& vecRemote);
    // 20261024 ZJH 把报文转成日志文本: ASCII 协议显示可读文本, 二进制显示十六进制
    QString frameToText(const QByteArray& baFrame) const;
    // 20261026 ZJH 客户端主站模式: 识别并消费远端服务端返回的读/写应答帧; 返回 0 表示不是应答帧(交由被动协议处理), >0 表示消费字节数
    int tryConsumeClientResponse(const QByteArray& baBuffer);
    QByteArray buildClientReadFrame(int nAddr, int nCount) const;
    QByteArray buildClientWriteFrame(int nAddr, int nCount) const;

    RegisterBank* m_pBank = nullptr;                // 共享寄存器区 (不持有)
    QTcpServer m_server;                            // 监听服务 (服务端模式)
    QTcpSocket* m_pClientSocket = nullptr;          // 主动连接套接字 (客户端模式)
    QTimer* m_pReconnectTimer = nullptr;            // 客户端断线重连定时器
    QTimer* m_pPollTimer = nullptr;                 // 客户端主站轮询定时器
    // 20261126 ZJH 下面 4 个标志由普通 bool 改成 std::atomic_bool:
    // registersChanged 是 DirectConnection, 脚本线程写寄存器时会在脚本线程里读它们, 主线程同时在改 → 原先是数据竞争
    std::atomic_bool m_bClientMode{ false };        // 当前是否为客户端模式
    std::atomic_bool m_bClientRunning{ false };     // 客户端是否处于启动状态
    std::atomic_bool m_bClientMasterPoll{ true };   // 客户端是否主动读写远端寄存器
    std::atomic_bool m_bUpdatingFromRemote{ false };  // 防止远端回写本机时再次触发外推 (只在本对象所在线程置位/复位)
    QString m_strClientHost;                        // 客户端目标 IP
    int m_nClientPort = 7110;                       // 客户端目标端口
    int m_nLastReadAddr = 100;                      // 最近一次主动读起始地址
    int m_nLastReadCount = 70;                      // 最近一次主动读字数
    bool m_bLastReqWasWrite = false;                // 最近一次主动请求是否为写 (用于 Keyence 文本应答区分)
    std::unique_ptr<IPlcProtocol> m_pProtocol;      // 当前协议
    ProtocolType m_eType = ProtocolType::McBinary;  // 当前协议类型
    QHash<QTcpSocket*, QByteArray> m_hashBuffers;   // 每个连接的接收缓冲区
    CommOptions m_opt;                              // 20261226 S7 / RTU 附加参数
    MasterLink* m_pLink = nullptr;                  // 20261226 S7 / RTU 主动连接
    SerialSlave* m_pSlave = nullptr;                // 20261226 RTU 从站
    bool m_bFrameLog = true;                        // 是否输出逐帧收发日志
};
