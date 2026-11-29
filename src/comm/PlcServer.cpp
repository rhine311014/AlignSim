// 20261024 ZJH PlcServer 实现 (支持 TCP 服务端监听 + TCP 客户端主动连接双模式)
#include "comm/PlcServer.h"

#include "core/RegisterBank.h"

#include <QHostAddress>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <cstring>

namespace {
constexpr int s_nMaxBufferSize = 1024 * 1024;  // 单连接缓冲上限 1MB, 防止异常客户端撑爆内存
constexpr int s_nMaxPushWords = 64;            // 20261129 ZJH 客户端推送每帧最多字数 (各协议单帧上限内), 超出分包
constexpr int s_nGarbageLogIntervalMs = 1000;  // 20261129 ZJH 垃圾数据日志限频窗口
constexpr int s_nGarbagePreviewBytes = 64;     // 20261129 ZJH 垃圾数据日志最多显示的字节数

// 20261129 ZJH 基恩士上位链路一行的首个指令字是否为本机能应答的指令 (与 KeyenceLinkProtocol::handleFrame 一致, 大小写无关)
bool isKeyenceRequestLine(const QByteArray& baLine)
{
    const QByteArray baCmd = baLine.trimmed().simplified().split(' ').value(0).toUpper();
    return baCmd == "RD" || baCmd == "RDS" || baCmd == "WR" || baCmd == "WRS" || baCmd == "CR" || baCmd == "?K";
}
}  // namespace

PlcServer::PlcServer(RegisterBank* pBank, QObject* pParent)
    : QObject(pParent)
    , m_pBank(pBank)
{
    // 20261024 ZJH 新连接到来时接入
    connect(&m_server, &QTcpServer::newConnection, this, &PlcServer::onNewConnection);

    m_pReconnectTimer = new QTimer(this);
    m_pReconnectTimer->setInterval(2000);
    connect(m_pReconnectTimer, &QTimer::timeout, this, &PlcServer::onReconnectTick);

    // 20261129 ZJH 客户端主站按需读回 (置触发后才启动, 收到应答/超时/清触发即停)
    m_tmMono.start();
    m_pReadBackTimer = new QTimer(this);
    m_pReadBackTimer->setTimerType(Qt::PreciseTimer);
    m_pReadBackTimer->setInterval(m_cfgReadBack.nIntervalMs);
    connect(m_pReadBackTimer, &QTimer::timeout, this, &PlcServer::onReadBackTick);

    m_pGarbageLogTimer = new QTimer(this);
    m_pGarbageLogTimer->setSingleShot(true);
    m_pGarbageLogTimer->setInterval(s_nGarbageLogIntervalMs);
    connect(m_pGarbageLogTimer, &QTimer::timeout, this, &PlcServer::onGarbageLogTick);

    if (m_pBank) {
        // 20261026 ZJH 用 DirectConnection 在 writeWords 发生的同一时刻同步检查 m_bUpdatingFromRemote,
        // 防止网络回写触发 QueuedConnection 时 m_bUpdatingFromRemote 已复位导致死循环回写!
        // 20261129 ZJH 本 lambda 在写寄存器的线程执行 (Lua 脚本在工作线程): 跨线程只读原子 m_bPushToRemote;
        //   远端回写只发生在本对象线程, 因此「是否来自远端」= 本线程且 m_bUpdatingFromRemote, 其它线程的写一律是本机修改
        //   (原先跨线程读普通 bool 是数据竞争, 且远端帧处理期间 Lua 线程的写会被误判为远端回写而漏推)
        connect(m_pBank, &RegisterBank::registersChanged, this, [this](int nAddr, int nCount) {
            if (!m_bPushToRemote.load(std::memory_order_acquire)) {
                return;
            }
            if (QThread::currentThread() == thread() && m_bUpdatingFromRemote) {
                return;  // 远端写本机引起的变化, 不回推
            }
            QMetaObject::invokeMethod(this, [this, nAddr, nCount] {
                onLocalRegistersChanged(nAddr, nCount);
            }, Qt::QueuedConnection);
        }, Qt::DirectConnection);
    }
}

PlcServer::~PlcServer()
{
    stop();  // 析构时断开所有连接
}

bool PlcServer::start(ProtocolType eType, const QString& strIp, int nPort)
{
    stop();  // 先停掉旧的监听或客户端连接
    m_bClientMode = false;
    updatePushFlag();
    m_eType = eType;
    m_pProtocol = ProtocolFactory::create(eType);  // 创建协议实例
    // 20261024 ZJH IP 为空或 0.0.0.0 时监听所有网卡
    const QHostAddress addr = (strIp.isEmpty() || strIp == QStringLiteral("0.0.0.0"))
                                  ? QHostAddress(QHostAddress::AnyIPv4) : QHostAddress(strIp);
    // 20261024 ZJH 端口范围校验
    if (nPort <= 0 || nPort > 65535) {
        emit logMessage(QStringLiteral("端口无效: %1").arg(nPort), true);
        return false;  // 返回失败: 端口非法
    }
    const bool bOk = m_server.listen(addr, static_cast<quint16>(nPort));
    // 20261024 ZJH 记录监听结果
    if (bOk) {
        emit logMessage(QStringLiteral("[服务端模式] 开始监听 %1:%2 [%3]").arg(addr.toString()).arg(nPort).arg(m_pProtocol->name()), false);
    } else {
        emit logMessage(QStringLiteral("[服务端模式] 监听失败: %1").arg(m_server.errorString()), true);
    }
    return bOk;  // 返回监听结果
}

bool PlcServer::startClient(ProtocolType eType, const QString& strIp, int nPort)
{
    stop();
    if (nPort <= 0 || nPort > 65535) {
        emit logMessage(QStringLiteral("端口无效: %1").arg(nPort), true);
        return false;
    }
    m_bClientMode = true;
    m_bClientRunning = true;
    m_deqPendingReads.clear();
    updatePushFlag();
    m_eType = eType;
    m_pProtocol = ProtocolFactory::create(eType);
    m_strClientHost = (strIp.isEmpty() || strIp == QStringLiteral("0.0.0.0"))
                          ? QStringLiteral("127.0.0.1") : strIp.trimmed();
    m_nClientPort = nPort;

    m_pClientSocket = new QTcpSocket(this);
    m_pClientSocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_pClientSocket, &QTcpSocket::connected, this, &PlcServer::onClientConnected);
    connect(m_pClientSocket, &QTcpSocket::readyRead, this, &PlcServer::onReadyRead);
    connect(m_pClientSocket, &QTcpSocket::disconnected, this, &PlcServer::onDisconnected);
    connect(m_pClientSocket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (m_pClientSocket && m_bClientRunning) {
            emit logMessage(QStringLiteral("[客户端模式] 连接 %1:%2 提示: %3 (将自动重试)")
                                .arg(m_strClientHost).arg(m_nClientPort).arg(m_pClientSocket->errorString()), true);
        }
    });

    emit logMessage(QStringLiteral("[客户端模式] 正在连接远端 %1:%2 [%3] ...")
                        .arg(m_strClientHost).arg(m_nClientPort).arg(m_pProtocol->name()), false);
    m_pClientSocket->connectToHost(m_strClientHost, static_cast<quint16>(m_nClientPort));
    m_pReconnectTimer->start();
    emit clientCountChanged(0);
    return true;
}

void PlcServer::stop()
{
    m_pReconnectTimer->stop();
    stopReadBack(QString(), false);
    m_deqPendingReads.clear();
    const bool bWasClient = m_bClientRunning;
    m_bClientRunning = false;
    updatePushFlag();

    // 20261024 ZJH 先取出所有连接再断开, 避免遍历时 onDisconnected 修改哈希表
    const QList<QTcpSocket*> lstSockets = m_hashBuffers.keys();
    m_hashBuffers.clear();
    for (QTcpSocket* pSocket : lstSockets) {  // 逐个断开并延迟释放
        if (pSocket != m_pClientSocket) {
            pSocket->disconnect(this);
            pSocket->abort();
            pSocket->deleteLater();
        }
    }
    if (m_pClientSocket) {
        m_pClientSocket->disconnect(this);
        m_pClientSocket->abort();
        m_pClientSocket->deleteLater();
        m_pClientSocket = nullptr;
    }
    // 20261024 ZJH 正在监听才关闭并记日志
    if (m_server.isListening()) {
        m_server.close();
        emit logMessage(QStringLiteral("[服务端模式] 停止监听"), false);
    } else if (bWasClient) {
        emit logMessage(QStringLiteral("[客户端模式] 已断开连接"), false);
    }
    emit clientCountChanged(0);
}

void PlcServer::setClientMasterPoll(bool bEnabled)
{
    m_bClientMasterPoll = bEnabled;
    updatePushFlag();
    // 20261026 ZJH 不做后台定时轮询心跳: 本机寄存器被修改时按需推送;
    // 20261129 ZJH 用户定: 置触发后按需读回远端回复区 (远端为被动服务端、视觉也连它时, 视觉的回复写在远端, 要读回来);
    //   远端为主站主动写本机时照常处理 (读回期间本机回复触发被远端写成非 0 也算收到应答)
    if (!bEnabled) {
        stopReadBack(QString(), false);
    }
}

bool PlcServer::validateReadBack(const ClientReadBackConfig& cfg, QString* pErr)
{
    // 20261129 ZJH 地址/字数/时间非法直接拒绝; 回复触发 (Int32) 必须整个落在回复区内, 否则读回永远判断不到应答
    QString strWhy;
    if (!RegisterBank::isRangeValid(cfg.nTrigAddr, 2)) {
        strWhy = QStringLiteral("触发地址 D%1 越界").arg(cfg.nTrigAddr);
    } else if (cfg.nReplyCount < 2 || cfg.nReplyCount > s_nMaxPushWords || !RegisterBank::isRangeValid(cfg.nReplyAddr, cfg.nReplyCount)) {
        strWhy = QStringLiteral("回复区 D%1×%2 无效 (须 2~%3 字且不越界)").arg(cfg.nReplyAddr).arg(cfg.nReplyCount).arg(s_nMaxPushWords);
    } else if (cfg.nAnsTrigAddr < cfg.nReplyAddr || cfg.nAnsTrigAddr + 2 > cfg.nReplyAddr + cfg.nReplyCount) {
        strWhy = QStringLiteral("回复触发 D%1 不在回复区 D%2×%3 内").arg(cfg.nAnsTrigAddr).arg(cfg.nReplyAddr).arg(cfg.nReplyCount);
    } else if (cfg.nIntervalMs < 1 || cfg.nTimeoutMs < 1 || cfg.nRequestTimeoutMs < 1) {
        strWhy = QStringLiteral("周期 %1 ms / 超时 %2 ms / 单次超时 %3 ms 须为正").arg(cfg.nIntervalMs).arg(cfg.nTimeoutMs).arg(cfg.nRequestTimeoutMs);
    }
    if (pErr) {
        *pErr = strWhy;
    }
    return strWhy.isEmpty();
}

bool PlcServer::setClientReadBack(const ClientReadBackConfig& cfg)
{
    QString strWhy;
    if (!validateReadBack(cfg, &strWhy)) {
        emit logMessage(QStringLiteral("[客户端主站] 读回参数无效: %1, 保持原参数").arg(strWhy), true);
        return false;
    }
    m_cfgReadBackBase = cfg;
    applyReadBack(cfg);
    return true;
}

void PlcServer::requestReadBackOverride(const ClientReadBackConfig& cfg)
{
    // 20261129 ZJH 可能在 Lua 线程调用: 只排队, 不碰成员. 与 registersChanged 触发的推送排在同一队列,
    //   脚本先设参数再写触发时, 主线程一定先换参数再处理触发
    QMetaObject::invokeMethod(this, [this, cfg] {
        ClientReadBackConfig cfgUse = cfg;
        cfgUse.nRequestTimeoutMs = m_cfgReadBackBase.nRequestTimeoutMs;
        if (!validateReadBack(cfgUse, nullptr)) {
            return;  // 调用方已校验, 这里只防御
        }
        applyReadBack(cfgUse);
    }, Qt::QueuedConnection);
}

void PlcServer::requestReadBackReset()
{
    QMetaObject::invokeMethod(this, [this] { applyReadBack(m_cfgReadBackBase); }, Qt::QueuedConnection);
}

void PlcServer::applyReadBack(const ClientReadBackConfig& cfg)
{
    if (cfg.sameAs(m_cfgReadBack)) {
        return;  // 参数没变: 进行中的读回不打断 (handshake 每次 run 都会设一次)
    }
    stopReadBack(QString(), false);
    m_cfgReadBack = cfg;
    m_pReadBackTimer->setInterval(cfg.nIntervalMs);
}

void PlcServer::checkReadBackTrigger(int nAddr, int nCount)
{
    // 20261129 ZJH 只看触发寄存器 (Int32 两个字) 有没有被这次修改覆盖: 置非 0 = 开始 (或重新计时), 清 0 = 停止
    const int nTrig = m_cfgReadBack.nTrigAddr;
    if (!m_pBank || nAddr > nTrig + 1 || nAddr + nCount <= nTrig) {
        return;
    }
    if (m_pBank->getInt32(nTrig) != 0) {
        startReadBack();
    } else if (m_bReadBackActive) {
        stopReadBack(QString(), false);  // 本机清触发: 握手已结束或被中止, 不必再读
    }
}

void PlcServer::startReadBack()
{
    if (!isClientConnected() || !m_bClientMasterPoll) {
        return;
    }
    if (!m_bReadBackActive && m_bFrameLog) {
        emit logMessage(QStringLiteral("[客户端主站] 置触发 D%1, 开始读回远端 D%2×%3 (每 %4 ms, 超时 %5 ms)")
                            .arg(m_cfgReadBack.nTrigAddr).arg(m_cfgReadBack.nReplyAddr).arg(m_cfgReadBack.nReplyCount)
                            .arg(m_cfgReadBack.nIntervalMs).arg(m_cfgReadBack.nTimeoutMs), false);
    }
    m_bReadBackActive = true;
    m_vecReadBackCandidate.clear();
    m_nReadBackStartMs = m_tmMono.elapsed();  // 每次置触发重新计时 (握手每一步都重新等视觉)
    if (!m_pReadBackTimer->isActive()) {
        m_pReadBackTimer->start();
    }
    onReadBackTick();  // 立即发第一次读, 不等一个周期
}

void PlcServer::stopReadBack(const QString& strReason, bool bError)
{
    m_pReadBackTimer->stop();
    m_vecReadBackCandidate.clear();
    if (!m_bReadBackActive) {
        return;
    }
    m_bReadBackActive = false;
    if (!strReason.isEmpty()) {
        emit logMessage(strReason, bError);
    }
}

void PlcServer::onReadBackTick()
{
    if (!m_bReadBackActive) {
        m_pReadBackTimer->stop();
        return;
    }
    if (!isClientConnected() || !m_bClientMasterPoll) {
        stopReadBack(QStringLiteral("[客户端主站] 连接断开或已关闭主站, 停止读回远端回复区"), !isClientConnected());
        return;
    }
    // 20261129 ZJH 远端为主站时回复可能直接写到本机: 本机回复触发已非 0 也算收到
    if (m_pBank && m_pBank->getInt32(m_cfgReadBack.nAnsTrigAddr) != 0) {
        stopReadBack(QString(), false);
        return;
    }
    const qint64 nNow = m_tmMono.elapsed();
    if (nNow - m_nReadBackStartMs >= m_cfgReadBack.nTimeoutMs) {
        stopReadBack(QStringLiteral("[客户端主站] 读回远端 D%1×%2 超时 (%3 ms 内未读到回复触发 D%4 非 0), 停止读回")
                         .arg(m_cfgReadBack.nReplyAddr).arg(m_cfgReadBack.nReplyCount)
                         .arg(m_cfgReadBack.nTimeoutMs).arg(m_cfgReadBack.nAnsTrigAddr), true);
        return;
    }
    // 20261129 ZJH 上一次读未应答: 不重发 (最多一个读回请求在途); 单次请求超时则作废, 重新发
    for (auto it = m_deqPendingReads.begin(); it != m_deqPendingReads.end(); ++it) {
        if (!it->bReadBack) {
            continue;
        }
        if (nNow - it->nSentMs < m_cfgReadBack.nRequestTimeoutMs) {
            return;
        }
        emit logMessage(QStringLiteral("[客户端主站] 读远端 D%1×%2 请求 %3 ms 无应答, 重发")
                            .arg(it->nAddr).arg(it->nCount).arg(m_cfgReadBack.nRequestTimeoutMs), true);
        m_deqPendingReads.erase(it);
        break;
    }
    sendRead(m_cfgReadBack.nReplyAddr, m_cfgReadBack.nReplyCount, true);
}

void PlcServer::onClientReadData(const std::vector<uint16_t>& vecWords)
{
    if (m_deqPendingReads.empty()) {
        return;  // 没有在途的读请求 (如已作废请求的迟到应答): 丢弃
    }
    const PendingRead req = m_deqPendingReads.front();
    m_deqPendingReads.pop_front();
    if (!m_pBank || vecWords.empty()) {
        return;
    }
    std::vector<uint16_t> vecData(vecWords.begin(), vecWords.begin() + std::min<size_t>(vecWords.size(), static_cast<size_t>(req.nCount)));
    if (req.bReadBack) {
        // 20261129 ZJH 读回: 远端回复触发仍为 0 (视觉还没回) 时不写本机, 免得冲掉远端主站直接写给本机的值;
        //   触发非 0 且与上一次读到的回复区完全相同 (连续两次一致) 才整块写入并停止读回;
        //   第一次读到非 0 只记下, 再读一次比对 —— 视觉先写触发、后写回复码时不会把旧码交给握手
        const int nOff = m_cfgReadBack.nAnsTrigAddr - req.nAddr;
        if (!m_bReadBackActive || req.nAddr != m_cfgReadBack.nReplyAddr || nOff < 0 || nOff + 1 >= static_cast<int>(vecData.size())) {
            return;  // 已停止, 或参数切换前发出的旧区域读请求: 丢弃
        }
        const uint32_t uAnsTrig = static_cast<uint32_t>(vecData[nOff]) | (static_cast<uint32_t>(vecData[nOff + 1]) << 16);
        if (uAnsTrig == 0) {
            m_vecReadBackCandidate.clear();
            return;
        }
        if (m_vecReadBackCandidate != vecData) {
            m_vecReadBackCandidate = vecData;  // 第一次 (或内容又变了): 等下一次读确认
            return;
        }
    }
    // 20261129 ZJH 内容不变时不写 (避免每 10ms 刷一次寄存器表)
    std::vector<uint16_t> vecOld;
    if (m_pBank->readWords(req.nAddr, static_cast<int>(vecData.size()), vecOld) && vecOld == vecData) {
        // 不变
    } else {
        m_bUpdatingFromRemote = true;  // 本线程写, registersChanged 回调据此不回推远端
        m_pBank->writeWords(req.nAddr, vecData);
        m_bUpdatingFromRemote = false;
    }
    if (req.bReadBack) {
        stopReadBack(m_bFrameLog ? QStringLiteral("[客户端主站] 读到远端回复触发 D%1 = %2, 停止读回")
                                       .arg(m_cfgReadBack.nAnsTrigAddr).arg(m_pBank->getInt32(m_cfgReadBack.nAnsTrigAddr))
                                 : QString(), false);
    }
}

void PlcServer::onClientReadError()
{
    if (!m_deqPendingReads.empty()) {
        const PendingRead req = m_deqPendingReads.front();
        m_deqPendingReads.pop_front();
        emit logMessage(QStringLiteral("[客户端主站] 远端拒绝读 D%1×%2 (错误应答)").arg(req.nAddr).arg(req.nCount), true);
    }
}

void PlcServer::updatePushFlag()
{
    m_bPushToRemote.store(m_bClientMode && m_bClientRunning && m_bClientMasterPoll, std::memory_order_release);
}

bool PlcServer::isClientConnected() const
{
    return m_bClientMode && m_pClientSocket && m_pClientSocket->state() == QAbstractSocket::ConnectedState;
}

void PlcServer::onNewConnection()
{
    // 20261024 ZJH 一次可能有多个挂起连接, 循环全部取出
    while (QTcpSocket* pSocket = m_server.nextPendingConnection()) {
        m_hashBuffers.insert(pSocket, QByteArray());  // 为该连接建立空缓冲
        pSocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);  // 关闭 Nagle, 降低回复延迟
        connect(pSocket, &QTcpSocket::readyRead, this, &PlcServer::onReadyRead);
        connect(pSocket, &QTcpSocket::disconnected, this, &PlcServer::onDisconnected);
        emit logMessage(QStringLiteral("客户端接入 %1:%2").arg(pSocket->peerAddress().toString()).arg(pSocket->peerPort()), false);
    }
    emit clientCountChanged(clientCount());
}

void PlcServer::onClientConnected()
{
    if (!m_pClientSocket) {
        return;
    }
    m_hashBuffers.insert(m_pClientSocket, QByteArray());
    emit logMessage(QStringLiteral("[客户端模式] 已成功连接远端 %1:%2 [%3]")
                        .arg(m_strClientHost).arg(m_nClientPort).arg(m_pProtocol ? m_pProtocol->name() : QString()), false);
    emit clientCountChanged(clientCount());
}

void PlcServer::onReconnectTick()
{
    if (!m_bClientMode || !m_bClientRunning || !m_pClientSocket) {
        m_pReconnectTimer->stop();
        return;
    }
    if (m_pClientSocket->state() == QAbstractSocket::UnconnectedState) {
        m_pClientSocket->connectToHost(m_strClientHost, static_cast<quint16>(m_nClientPort));
    }
}

void PlcServer::onLocalRegistersChanged(int nAddr, int nCount)
{
    if (!isClientConnected() || !m_bClientMasterPoll || m_bUpdatingFromRemote || nCount <= 0) {
        return;
    }
    // 20261026 ZJH 本机寄存器修改时(如脚本写入 D100~D114 或手动改表), 客户端自动将变更推送写入远端服务端
    // 20261129 ZJH 超过单帧字数时分包发送 (原先截断成 64 字, 后面的修改丢失)
    for (int nOffset = 0; nOffset < nCount; nOffset += s_nMaxPushWords) {
        if (!clientSendWrite(nAddr + nOffset, std::min(s_nMaxPushWords, nCount - nOffset))) {
            break;  // 断线或越界, 后续分包不再发
        }
    }
    checkReadBackTrigger(nAddr, nCount);  // 20261129 ZJH 写了触发: 开始/停止按需读回
}

bool PlcServer::clientSendWrite(int nStartAddr, int nWordCount)
{
    if (!isClientConnected() || nStartAddr < 0 || nWordCount <= 0) {
        return false;
    }
    const QByteArray baFrame = buildClientWriteFrame(nStartAddr, nWordCount);
    if (baFrame.isEmpty()) {
        return false;
    }
    m_bLastReqWasWrite = true;
    m_pClientSocket->write(baFrame);
    if (m_bFrameLog) {
        emit logMessage(QStringLiteral("[客户端主站发写] D%1×%2  %3").arg(nStartAddr).arg(nWordCount).arg(frameToText(baFrame)), false);
    }
    return true;
}

bool PlcServer::clientSendRead(int nStartAddr, int nWordCount)
{
    return sendRead(nStartAddr, nWordCount, false);
}

bool PlcServer::sendRead(int nStartAddr, int nWordCount, bool bReadBack)
{
    if (!isClientConnected() || !RegisterBank::isRangeValid(nStartAddr, nWordCount)) {
        return false;
    }
    const QByteArray baFrame = buildClientReadFrame(nStartAddr, nWordCount);
    if (baFrame.isEmpty()) {
        return false;
    }
    m_deqPendingReads.push_back(PendingRead{ nStartAddr, nWordCount, bReadBack, m_tmMono.elapsed() });
    m_bLastReqWasWrite = false;
    m_pClientSocket->write(baFrame);
    return true;
}

void PlcServer::onReadyRead()
{
    auto* pSocket = qobject_cast<QTcpSocket*>(sender());  // 触发信号的连接
    // 20261024 ZJH 连接已被 stop() 移除或协议未创建时忽略
    if (!pSocket || !m_hashBuffers.contains(pSocket) || !m_pProtocol) {
        return;
    }
    QByteArray& baBuffer = m_hashBuffers[pSocket];  // 该连接的累计缓冲
    baBuffer.append(pSocket->readAll());
    // 20261024 ZJH 缓冲超限: 客户端发了大量无法切帧的数据, 清空自保
    if (baBuffer.size() > s_nMaxBufferSize) {
        emit logMessage(QStringLiteral("接收缓冲超限, 已清空"), true);
        baBuffer.clear();
        return;
    }

    // 20261129 ZJH 本次收到的垃圾数据合并成一条日志 (Modbus/MC 逐字节重同步时原先每字节一条红字)
    QByteArray baGarbagePreview;
    int nGarbageBytes = 0;
    // 20261024 ZJH 循环切帧, 直到数据不足一帧
    while (!baBuffer.isEmpty()) {
        // 20261026 ZJH 若处于客户端模式, 先检查是否为远端服务端对主动读/写请求的【应答帧】
        if (m_bClientMode && pSocket == m_pClientSocket) {
            const int nConsumed = tryConsumeClientResponse(baBuffer);
            if (nConsumed > 0) {
                baBuffer.remove(0, nConsumed);
                continue;
            }
            if (nConsumed < 0) {
                // 应答帧半包, 等待后续字节
                break;
            }
        }

        int nLen = 0;  // 帧长或丢弃长度
        const IPlcProtocol::FrameStatus eStatus = m_pProtocol->extractFrame(baBuffer, nLen);
        // 20261024 ZJH 半包: 等下一次 readyRead
        if (eStatus == IPlcProtocol::FrameStatus::Incomplete) {
            break;
        }
        // 20261129 ZJH 帧间分隔符 (如基恩士 CRLF 结尾残留的 LF): 静默丢弃
        if (eStatus == IPlcProtocol::FrameStatus::Skip) {
            baBuffer.remove(0, std::max(1, nLen));
            continue;
        }
        // 20261024 ZJH 垃圾数据: 丢弃并记日志, 继续尝试同步
        if (eStatus == IPlcProtocol::FrameStatus::Garbage) {
            nLen = std::max(1, nLen);
            if (baGarbagePreview.size() < s_nGarbagePreviewBytes) {
                baGarbagePreview.append(baBuffer.left(std::min<int>(nLen, s_nGarbagePreviewBytes - baGarbagePreview.size())));
            }
            nGarbageBytes += nLen;
            baBuffer.remove(0, nLen);
            continue;
        }
        const QByteArray baFrame = baBuffer.left(nLen);  // 完整一帧
        baBuffer.remove(0, nLen);
        QString strDesc;  // 协议给出的解析描述
        m_bUpdatingFromRemote = true;
        const QByteArray baAnswer = m_pProtocol->handleFrame(baFrame, *m_pBank, strDesc);
        m_bUpdatingFromRemote = false;
        // 20261026 ZJH 先回复再记日志, 日志格式化不计入视觉看到的响应延迟
        if (!baAnswer.isEmpty()) {
            pSocket->write(baAnswer);
        }
        // 20261026 ZJH 逐帧日志可关闭 (视觉高频轮询时每秒上百帧)
        if (m_bFrameLog) {
            emit logMessage(QStringLiteral("收 %1  | %2").arg(frameToText(baFrame), strDesc), false);
            if (!baAnswer.isEmpty()) {
                emit logMessage(QStringLiteral("发 %1").arg(frameToText(baAnswer)), false);
            }
        }
    }
    if (nGarbageBytes > 0) {
        noteGarbage(baGarbagePreview, nGarbageBytes);
    }
}

void PlcServer::noteGarbage(const QByteArray& baPreview, int nBytes)
{
    // 20261129 ZJH 限频窗口外: 立即记一条并开窗; 窗口内: 只累计, 窗口结束时汇总一条
    if (!m_pGarbageLogTimer->isActive()) {
        emit logMessage(QStringLiteral("丢弃无法识别数据 %1 字节: %2%3").arg(nBytes).arg(frameToText(baPreview))
                            .arg(nBytes > baPreview.size() ? QStringLiteral(" ...") : QString()), true);
        m_pGarbageLogTimer->start();
        return;
    }
    if (m_baGarbagePendingPreview.isEmpty()) {
        m_baGarbagePendingPreview = baPreview;
    }
    m_nGarbagePendingBytes += nBytes;
}

void PlcServer::onGarbageLogTick()
{
    if (m_nGarbagePendingBytes <= 0) {
        return;  // 窗口内没有新垃圾, 关窗
    }
    emit logMessage(QStringLiteral("近 %1 秒内另丢弃无法识别数据 %2 字节 (已合并), 开头: %3")
                        .arg(s_nGarbageLogIntervalMs / 1000).arg(m_nGarbagePendingBytes).arg(frameToText(m_baGarbagePendingPreview)), true);
    m_nGarbagePendingBytes = 0;
    m_baGarbagePendingPreview.clear();
    m_pGarbageLogTimer->start();  // 继续限频
}

void PlcServer::onDisconnected()
{
    auto* pSocket = qobject_cast<QTcpSocket*>(sender());  // 断开的连接
    if (!pSocket) {
        return;
    }
    m_hashBuffers.remove(pSocket);  // 释放缓冲
    if (pSocket == m_pClientSocket) {
        m_deqPendingReads.clear();  // 20261129 ZJH 断线: 在途请求的应答不会再来
        stopReadBack(QStringLiteral("[客户端主站] 连接断开, 停止读回远端回复区"), true);
        emit logMessage(QStringLiteral("[客户端模式] 与远端服务端断开连接 (正在等待自动重连...)"), true);
    } else {
        pSocket->deleteLater();     // 延迟删除 (仍在其信号处理中)
        emit logMessage(QStringLiteral("客户端断开"), false);
    }
    emit clientCountChanged(clientCount());
}

int PlcServer::tryConsumeClientResponse(const QByteArray& baBuffer)
{
    const auto u8 = [&](int i) { return static_cast<uint8_t>(baBuffer[i]); };
    // 1. MC 3E 二进制应答帧: 头为 D0 00 00 FF FF 03 00
    if ((m_eType == ProtocolType::McBinary || m_eType == ProtocolType::KeyenceMcBinary)
        && baBuffer.size() >= 2 && u8(0) == 0xD0 && u8(1) == 0x00) {
        if (baBuffer.size() < 11) {
            return -1;  // 半包
        }
        const int nDataLen = u8(7) | (u8(8) << 8);
        const int nTotal = 9 + nDataLen;
        if (baBuffer.size() < nTotal) {
            return -1;
        }
        const int nEndCode = u8(9) | (u8(10) << 8);
        if (nEndCode == 0 && nDataLen > 2) {
            const int nWords = (nDataLen - 2) / 2;
            std::vector<uint16_t> vecWords(nWords);
            for (int i = 0; i < nWords; ++i) {
                vecWords[i] = static_cast<uint16_t>(u8(11 + i * 2) | (u8(12 + i * 2) << 8));
            }
            onClientReadData(vecWords);  // 20261129 ZJH 带数据 = 读应答 (写应答只有结束码)
        } else if (nEndCode != 0 && !m_bLastReqWasWrite) {
            onClientReadError();
        }
        return nTotal;
    }
    // 2. MC 3E ASCII 应答帧: 头为 "D000"
    if ((m_eType == ProtocolType::McAscii || m_eType == ProtocolType::KeyenceMcAscii)
        && baBuffer.startsWith("D000")) {
        if (baBuffer.size() < 22) {
            return -1;
        }
        bool bOk = false;
        const int nDataChars = baBuffer.mid(14, 4).toInt(&bOk, 16);
        if (!bOk) {
            return 4;
        }
        const int nTotal = 18 + nDataChars;
        if (baBuffer.size() < nTotal) {
            return -1;
        }
        const int nEndCode = baBuffer.mid(18, 4).toInt(&bOk, 16);
        if (bOk && nEndCode == 0 && nDataChars > 4) {
            const int nWords = (nDataChars - 4) / 4;
            std::vector<uint16_t> vecWords(nWords);
            for (int i = 0; i < nWords; ++i) {
                vecWords[i] = static_cast<uint16_t>(baBuffer.mid(22 + i * 4, 4).toUInt(&bOk, 16));
            }
            onClientReadData(vecWords);  // 20261129 ZJH 带数据 = 读应答
        } else if (bOk && nEndCode != 0 && !m_bLastReqWasWrite) {
            onClientReadError();
        }
        return nTotal;
    }
    // 3. Keyence 上位链路应答帧: "OK\r\n"、"E0\r\n" 或 数字空格序列+"\r\n"
    // 20261129 ZJH 按 CR 或 LF 分行; 首个指令字 (大小写无关) 是本机能应答的指令 (RD/RDS/WR/WRS/CR/?K) 时交给被动协议处理.
    //   原先只认大写 "RD"/"WR" 开头, 其余一律当应答等 LF, 远端发 "CR\r" "?K\r" "rd dm100\r" 时缓冲永久卡住
    if (m_eType == ProtocolType::KeyenceLink) {
        int nLead = 0;  // 行首残留的 CR/LF (上一条应答 CRLF 被拆包) 静默跳过
        while (nLead < baBuffer.size() && (baBuffer[nLead] == '\r' || baBuffer[nLead] == '\n')) {
            ++nLead;
        }
        if (nLead > 0) {
            return nLead;
        }
        int nEol = -1;  // 第一个 CR 或 LF
        for (int i = 0; i < baBuffer.size(); ++i) {
            if (baBuffer[i] == '\r' || baBuffer[i] == '\n') {
                nEol = i;
                break;
            }
        }
        if (nEol < 0) {
            return 0;  // 行未收完: 交给 extractFrame (等 CR, 行过长按垃圾丢弃), 不在这里无限等
        }
        if (isKeyenceRequestLine(baBuffer.left(nEol))) {
            return 0;  // 远端发来的指令
        }
        int nLf = nEol;  // 应答行结束位置 (CRLF 一并消费)
        if (baBuffer[nEol] == '\r' && nEol + 1 < baBuffer.size() && baBuffer[nEol + 1] == '\n') {
            nLf = nEol + 1;
        }
        // 20261129 ZJH 数字行 = 读应答 (按待应答读请求写入, 与最近一次是不是写无关); OK = 写应答; E 开头 = 错误
        const QString strLine = QString::fromLatin1(baBuffer.left(nEol)).trimmed();
        if (strLine.startsWith(QLatin1Char('E'))) {
            if (!m_bLastReqWasWrite) {
                onClientReadError();
            }
        } else if (strLine != QStringLiteral("OK")) {
            const QStringList lstTokens = strLine.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            std::vector<uint16_t> vecWords;
            for (const QString& strTok : lstTokens) {
                bool bOk = false;
                const int nVal = strTok.toInt(&bOk);
                if (bOk) {
                    vecWords.push_back(static_cast<uint16_t>(static_cast<int16_t>(nVal)));
                }
            }
            if (!vecWords.empty()) {
                onClientReadData(vecWords);
            }
        }
        return nLf + 1;
    }
    // 4. Modbus TCP 主站应答帧: Transaction ID 为 0xA55A (客户端主站主动发出的标志)
    if (m_eType == ProtocolType::ModbusTcp && baBuffer.size() >= 2 && u8(0) == 0xA5 && u8(1) == 0x5A) {
        if (baBuffer.size() < 8) {
            return -1;
        }
        const int nMbapLen = (u8(4) << 8) | u8(5);
        const int nTotal = 6 + nMbapLen;
        if (baBuffer.size() < nTotal) {
            return -1;
        }
        const uint8_t uFc = u8(7);
        if (uFc == 0x03 && nTotal >= 9) {
            const int nBytes = u8(8);
            const int nWords = nBytes / 2;
            if (9 + nBytes <= nTotal) {
                std::vector<uint16_t> vecWords(nWords);
                for (int i = 0; i < nWords; ++i) {
                    vecWords[i] = static_cast<uint16_t>((u8(9 + i * 2) << 8) | u8(10 + i * 2));
                }
                onClientReadData(vecWords);
            } else {
                onClientReadError();
            }
        } else if (uFc == 0x83) {
            onClientReadError();  // 20261129 ZJH 读异常应答
        }
        return nTotal;
    }
    return 0;
}

QByteArray PlcServer::buildClientReadFrame(int nAddr, int nCount) const
{
    if (m_eType == ProtocolType::McBinary || m_eType == ProtocolType::KeyenceMcBinary) {
        QByteArray ba(21, '\0');
        const uint8_t hdr[15] = { 0x50, 0x00, 0x00, 0xFF, 0xFF, 0x03, 0x00, 0x0C, 0x00, 0x10, 0x00, 0x01, 0x04, 0x00, 0x00 };
        std::memcpy(ba.data(), hdr, 15);
        ba[15] = static_cast<char>(nAddr & 0xFF);
        ba[16] = static_cast<char>((nAddr >> 8) & 0xFF);
        ba[17] = static_cast<char>((nAddr >> 16) & 0xFF);
        ba[18] = static_cast<char>(0xA8);
        ba[19] = static_cast<char>(nCount & 0xFF);
        ba[20] = static_cast<char>((nCount >> 8) & 0xFF);
        return ba;
    }
    if (m_eType == ProtocolType::McAscii || m_eType == ProtocolType::KeyenceMcAscii) {
        return QStringLiteral("500000FF03FF000018001004010000D*%1%2")
            .arg(nAddr, 6, 10, QLatin1Char('0'))
            .arg(nCount, 4, 16, QLatin1Char('0')).toUpper().toLatin1();
    }
    if (m_eType == ProtocolType::KeyenceLink) {
        return QStringLiteral("RDS DM%1.S %2\r").arg(nAddr).arg(nCount).toLatin1();
    }
    if (m_eType == ProtocolType::ModbusTcp) {
        QByteArray ba(12, '\0');
        ba[0] = static_cast<char>(0xA5);
        ba[1] = static_cast<char>(0x5A);
        ba[5] = 0x06;
        ba[6] = 0x01;
        ba[7] = 0x03;
        ba[8] = static_cast<char>((nAddr >> 8) & 0xFF);
        ba[9] = static_cast<char>(nAddr & 0xFF);
        ba[10] = static_cast<char>((nCount >> 8) & 0xFF);
        ba[11] = static_cast<char>(nCount & 0xFF);
        return ba;
    }
    return {};
}

QByteArray PlcServer::buildClientWriteFrame(int nAddr, int nCount) const
{
    std::vector<uint16_t> vecWords;
    if (!m_pBank || nCount <= 0 || !m_pBank->readWords(nAddr, nCount, vecWords)) {
        return {};
    }
    if (m_eType == ProtocolType::McBinary || m_eType == ProtocolType::KeyenceMcBinary) {
        const int nDataLen = 12 + nCount * 2;
        QByteArray ba(9 + nDataLen, '\0');
        const uint8_t hdr[7] = { 0x50, 0x00, 0x00, 0xFF, 0xFF, 0x03, 0x00 };
        std::memcpy(ba.data(), hdr, 7);
        ba[7] = static_cast<char>(nDataLen & 0xFF);
        ba[8] = static_cast<char>((nDataLen >> 8) & 0xFF);
        ba[9] = 0x10;
        ba[10] = 0x00;
        ba[11] = 0x01;
        ba[12] = 0x14;
        ba[13] = 0x00;
        ba[14] = 0x00;
        ba[15] = static_cast<char>(nAddr & 0xFF);
        ba[16] = static_cast<char>((nAddr >> 8) & 0xFF);
        ba[17] = static_cast<char>((nAddr >> 16) & 0xFF);
        ba[18] = static_cast<char>(0xA8);
        ba[19] = static_cast<char>(nCount & 0xFF);
        ba[20] = static_cast<char>((nCount >> 8) & 0xFF);
        for (int i = 0; i < nCount; ++i) {
            ba[21 + i * 2] = static_cast<char>(vecWords[i] & 0xFF);
            ba[22 + i * 2] = static_cast<char>((vecWords[i] >> 8) & 0xFF);
        }
        return ba;
    }
    if (m_eType == ProtocolType::McAscii || m_eType == ProtocolType::KeyenceMcAscii) {
        const int nChars = 24 + nCount * 4;
        QString str = QStringLiteral("500000FF03FF00%1001014010000D*%2%3")
                          .arg(nChars, 4, 16, QLatin1Char('0'))
                          .arg(nAddr, 6, 10, QLatin1Char('0'))
                          .arg(nCount, 4, 16, QLatin1Char('0')).toUpper();
        for (int i = 0; i < nCount; ++i) {
            str += QStringLiteral("%1").arg(vecWords[i], 4, 16, QLatin1Char('0')).toUpper();
        }
        return str.toLatin1();
    }
    if (m_eType == ProtocolType::KeyenceLink) {
        QString str = QStringLiteral("WRS DM%1.S %2").arg(nAddr).arg(nCount);
        for (int i = 0; i < nCount; ++i) {
            str += QStringLiteral(" %1").arg(static_cast<int16_t>(vecWords[i]));
        }
        str += QLatin1Char('\r');
        return str.toLatin1();
    }
    if (m_eType == ProtocolType::ModbusTcp) {
        const int nMbapLen = 7 + nCount * 2;
        QByteArray ba(6 + nMbapLen, '\0');
        ba[0] = static_cast<char>(0xA5);
        ba[1] = static_cast<char>(0x5A);
        ba[4] = static_cast<char>((nMbapLen >> 8) & 0xFF);
        ba[5] = static_cast<char>(nMbapLen & 0xFF);
        ba[6] = 0x01;
        ba[7] = 0x10;
        ba[8] = static_cast<char>((nAddr >> 8) & 0xFF);
        ba[9] = static_cast<char>(nAddr & 0xFF);
        ba[10] = static_cast<char>((nCount >> 8) & 0xFF);
        ba[11] = static_cast<char>(nCount & 0xFF);
        ba[12] = static_cast<char>(nCount * 2);
        for (int i = 0; i < nCount; ++i) {
            ba[13 + i * 2] = static_cast<char>((vecWords[i] >> 8) & 0xFF);
            ba[14 + i * 2] = static_cast<char>(vecWords[i] & 0xFF);
        }
        return ba;
    }
    return {};
}

QString PlcServer::frameToText(const QByteArray& baFrame) const
{
    // 20261024 ZJH 二进制协议显示十六进制, 文本协议显示可读文本 (CR/LF 转义)
    if (m_eType == ProtocolType::McBinary || m_eType == ProtocolType::KeyenceMcBinary || m_eType == ProtocolType::ModbusTcp) {
        return QString::fromLatin1(baFrame.toHex(' ').toUpper());
    }
    QString strText = QString::fromLatin1(baFrame);
    strText.replace('\r', QStringLiteral("\\r")).replace('\n', QStringLiteral("\\n"));
    return strText;  // 返回可读文本
}
