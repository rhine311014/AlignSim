// 20261226 S7 / Modbus RTU 主站收发实现
#include "comm/MasterLink.h"

#include "comm/ModbusRtuProtocol.h"
#include "comm/S7Protocol.h"
#include "comm/SerialSlave.h"
#include "core/RegisterBank.h"

#include <QSerialPort>
#include <QTcpSocket>
#include <algorithm>

namespace {
constexpr int s_nReconnectMs = 2000;   // 重连间隔, 与其余协议一致
constexpr int s_nS7TimeoutMs = 3000;   // S7 单条应答超时
constexpr int s_nRtuTimeoutMs = 500;   // RTU 从站响应超时 (另加收发本身的时间)
constexpr int s_nRtuMaxTry = 2;        // RTU 一条请求最多发几次
constexpr int s_nMaxWords = 100;       // 每帧最多字数 (Modbus 上限 123 写 / 125 读)
constexpr int s_nMaxQueue = 4096;      // 写队列上限 (帧), 整个 D 区清零约 656 帧

int be16(const QByteArray& ba, int nPos)
{
    return (static_cast<uint8_t>(ba[nPos]) << 8) | static_cast<uint8_t>(ba[nPos + 1]);
}

void appendBe16(QByteArray& ba, int nVal)
{
    ba.append(static_cast<char>((nVal >> 8) & 0xFF));
    ba.append(static_cast<char>(nVal & 0xFF));
}

QByteArray fromHex(const char* pszHex) { return QByteArray::fromHex(pszHex); }
}  // namespace

MasterLink::MasterLink(RegisterBank* pBank, QObject* pParent)
    : QObject(pParent)
    , m_pBank(pBank)
{
    m_timerReconnect.setInterval(s_nReconnectMs);
    connect(&m_timerReconnect, &QTimer::timeout, this, [this] {
        if (m_bRunning && m_eState == State::Offline) {
            tryConnect();
        }
    });
    for (QTimer* pTimer : { &m_timerTimeout, &m_timerGap, &m_timerPoll }) {
        pTimer->setSingleShot(true);
    }
    m_timerGap.setTimerType(Qt::PreciseTimer);
    connect(&m_timerTimeout, &QTimer::timeout, this, &MasterLink::onTimeout);
    connect(&m_timerGap, &QTimer::timeout, this, &MasterLink::pump);
    connect(&m_timerPoll, &QTimer::timeout, this, &MasterLink::onPoll);
}

MasterLink::~MasterLink()
{
    stop();
}

void MasterLink::reset(ProtocolType eType, const CommOptions& opt)
{
    stop();
    m_eType = eType;
    m_opt = opt;
    m_bRunning = true;
    m_bFailLogged = false;
}

void MasterLink::startS7(const QString& strHost, int nPort, const CommOptions& opt)
{
    reset(ProtocolType::SiemensS7, opt);
    m_strHost = strHost;
    m_nPort = nPort;
    m_pSocket = new QTcpSocket(this);
    m_pDevice = m_pSocket;
    connect(m_pSocket, &QTcpSocket::connected, this, [this] {
        m_pSocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        m_baRx.clear();
        m_eState = State::WaitCotp;
        // 连接请求: 本端 TSAP 0100 (PG), 对端 TSAP 01 + 机架<<5|槽, TPDU 1024
        QByteArray baReq = fromHex("0300001611E00000000100C0010AC1020100C20201");
        baReq.append(static_cast<char>((m_opt.s7.nRack << 5) | m_opt.s7.nSlot));
        m_pSocket->write(baReq);
        m_timerTimeout.start(s_nS7TimeoutMs);
    });
    connect(m_pSocket, &QTcpSocket::readyRead, this, &MasterLink::onReadyRead);
    connect(m_pSocket, &QTcpSocket::disconnected, this, [this] { linkLost(QStringLiteral("对方断开连接")); });
    connect(m_pSocket, &QTcpSocket::errorOccurred, this, [this] { linkLost(m_pSocket->errorString()); });
    emit logMessage(QStringLiteral("[客户端模式] 正在连接 %1:%2 [西门子 S7, 机架 %3 槽 %4 DB%5] ...")
                        .arg(m_strHost).arg(m_nPort).arg(opt.s7.nRack).arg(opt.s7.nSlot).arg(opt.s7.nDb), false);
    m_timerReconnect.start();
    tryConnect();
}

void MasterLink::startRtu(const CommOptions& opt)
{
    reset(ProtocolType::ModbusRtu, opt);
    m_pSerial = new QSerialPort(this);
    m_pDevice = m_pSerial;
    connect(m_pSerial, &QSerialPort::readyRead, this, &MasterLink::onReadyRead);
    connect(m_pSerial, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError eError) {
        if (eError == QSerialPort::ResourceError && m_eState == State::Ready) {
            linkLost(m_pSerial->errorString());  // USB 串口被拔掉
        }
    });
    m_timerReconnect.start();
    tryConnect();
}

void MasterLink::startRtuOnDevice(QIODevice* pDevice, const CommOptions& opt)
{
    reset(ProtocolType::ModbusRtu, opt);
    m_pDevice = pDevice;
    connect(m_pDevice, &QIODevice::readyRead, this, &MasterLink::onReadyRead);
    setReady();
}

void MasterLink::stop()
{
    const bool bWasRunning = m_bRunning;
    m_bRunning = false;
    m_eState = State::Offline;
    for (QTimer* pTimer : { &m_timerReconnect, &m_timerTimeout, &m_timerGap, &m_timerPoll }) {
        pTimer->stop();
    }
    m_queWrite.clear();
    m_queRead.clear();
    m_bBusy = false;
    if (m_pDevice) {
        m_pDevice->disconnect(this);
        m_pDevice = nullptr;
    }
    if (m_pSocket) {
        m_pSocket->abort();
        m_pSocket->deleteLater();
        m_pSocket = nullptr;
    }
    if (m_pSerial) {
        m_pSerial->close();
        m_pSerial->deleteLater();
        m_pSerial = nullptr;
    }
    if (bWasRunning) {
        emit stateChanged();
    }
}

void MasterLink::tryConnect()
{
    if (m_pSocket) {
        m_eState = State::Connecting;
        m_pSocket->connectToHost(m_strHost, static_cast<quint16>(m_nPort));
        return;
    }
    if (m_pSerial) {
        if (SerialUtil::open(*m_pSerial, m_opt.serial)) {
            setReady();
        } else if (!m_bFailLogged) {
            m_bFailLogged = true;
            emit logMessage(QStringLiteral("[主站模式] 打开串口 %1 失败: %2 (将自动重试)")
                                .arg(m_opt.serial.strPort, m_pSerial->errorString()), true);
        }
    }
}

void MasterLink::setReady()
{
    m_baRx.clear();
    m_bFailLogged = false;
    m_bReadErrLogged = false;
    m_eState = State::Ready;
    emit logMessage(m_eType == ProtocolType::SiemensS7
                        ? QStringLiteral("[客户端模式] 已连接 %1:%2 [西门子 S7, PDU %3]").arg(m_strHost).arg(m_nPort).arg(m_nPdu)
                        : QStringLiteral("[主站模式] 已打开 %1 [Modbus RTU]").arg(SerialUtil::text(m_opt.serial)), false);
    emit stateChanged();
    if (m_opt.readBack.nIntervalMs > 0) {
        onPoll();
    }
}

void MasterLink::linkLost(const QString& strWhy)
{
    if (m_eState == State::Offline) {
        return;  // abort 引出的重复信号
    }
    m_eState = State::Offline;
    m_timerTimeout.stop();
    m_timerGap.stop();
    m_timerPoll.stop();
    // 20261226 断线时没发完的写不留到重连后: 过期的触发 / 指令码到了对方会被当成新指令执行
    m_queWrite.clear();
    m_queRead.clear();
    m_bBusy = false;
    if (m_pSocket) {
        m_pSocket->abort();
    }
    if (m_pSerial) {
        m_pSerial->close();
    }
    if (!m_bFailLogged) {
        m_bFailLogged = true;
        emit logMessage(QStringLiteral("[客户端模式] 连接中断: %1 (将自动重试)").arg(strWhy), true);
    }
    emit stateChanged();
}

int MasterLink::maxWords() const
{
    if (m_eType != ProtocolType::SiemensS7) {
        return s_nMaxWords;
    }
    // 写请求除数据外占 28 字节 (头 10 + 参数 14 + 数据头 4); 取偶数, 高字在前时不拆开一对字
    return std::max(2, std::min(s_nMaxWords, (m_nPdu - 28) / 2) & ~1);
}

std::vector<MasterLink::Range> MasterLink::splitRange(int nAddr, int nCount, int nMax, bool bPair)
{
    std::vector<Range> vecOut;
    while (nCount > 0) {
        int nTake = std::min(nCount, nMax);
        if (bPair) {
            // 奇数地址开头或只剩一个字: 单独一帧; 其余取偶数个
            nTake = (nAddr % 2 != 0 || nTake == 1) ? 1 : (nTake & ~1);
        }
        vecOut.push_back({ nAddr, nTake });
        nAddr += nTake;
        nCount -= nTake;
    }
    return vecOut;
}

bool MasterLink::queueWrite(int nAddr, int nCount)
{
    std::vector<uint16_t> vecWords;
    if (!isReady() || !m_pBank->readWords(nAddr, nCount, vecWords)) {
        return false;
    }
    const bool bPair = (m_eType == ProtocolType::SiemensS7 && m_opt.s7.bHighWordFirst);
    const std::vector<Range> vecRanges = splitRange(nAddr, nCount, maxWords(), bPair);
    if (m_queWrite.size() + vecRanges.size() > static_cast<size_t>(s_nMaxQueue)) {
        emit logMessage(QStringLiteral("写队列已满, D%1×%2 没有发出 (对方处理不过来)").arg(nAddr).arg(nCount), true);
        return false;
    }
    for (const Range& range : vecRanges) {
        Request req;
        req.bWrite = true;
        req.nAddr = range.nAddr;
        const auto itFirst = vecWords.begin() + (range.nAddr - nAddr);
        req.vecWords.assign(itFirst, itFirst + range.nCount);
        m_queWrite.push_back(std::move(req));
    }
    pump();
    return true;
}

bool MasterLink::queueRead(int nAddr, int nCount)
{
    if (!isReady() || !RegisterBank::isRangeValid(nAddr, nCount)) {
        return false;
    }
    const bool bPair = (m_eType == ProtocolType::SiemensS7 && m_opt.s7.bHighWordFirst);
    for (const Range& range : splitRange(nAddr, nCount, maxWords(), bPair)) {
        Request req;
        req.nAddr = range.nAddr;
        req.vecWords.resize(range.nCount);
        m_queRead.push_back(std::move(req));
    }
    pump();
    return true;
}

void MasterLink::onPoll()
{
    if (!queueRead(m_opt.readBack.nStart, m_opt.readBack.nCount) && isReady()) {
        emit logMessage(QStringLiteral("读回范围无效: D%1×%2").arg(m_opt.readBack.nStart).arg(m_opt.readBack.nCount), true);
    }
}

void MasterLink::pump()
{
    if (!isReady() || m_bBusy || m_timerGap.isActive()) {
        return;
    }
    // 20261226 写优先: 读回总在本机改动都送到之后才发, 读到的不会是改动前的旧值
    std::deque<Request>& que = m_queWrite.empty() ? m_queRead : m_queWrite;
    if (que.empty()) {
        // 一轮读完, 隔一段再读
        if (m_opt.readBack.nIntervalMs > 0 && !m_timerPoll.isActive()) {
            m_timerPoll.start(m_opt.readBack.nIntervalMs);
        }
        return;
    }
    m_cur = std::move(que.front());
    que.pop_front();
    m_bBusy = true;
    sendCurrent();
}

void MasterLink::sendCurrent()
{
    if (!m_cur.bWrite) {
        m_pBank->readWords(m_cur.nAddr, static_cast<int>(m_cur.vecWords.size()), m_cur.vecWords);
    }
    ++m_cur.nTry;
    ++m_uRef;
    m_baRx.clear();  // 一问一答: 此刻缓冲里只可能是上一条的迟到应答
    const bool bS7 = (m_eType == ProtocolType::SiemensS7);
    const QByteArray baReq = bS7 ? buildS7() : buildRtu();
    int nTimeoutMs = s_nS7TimeoutMs;
    if (!bS7) {
        // 请求和应答在线上的时间也算进去 (9600 波特率下 100 字约 240 ms)
        const int nBytes = 2 * static_cast<int>(m_cur.vecWords.size()) + 20;
        nTimeoutMs = s_nRtuTimeoutMs + nBytes * 11 * 1000 / std::max(1, m_opt.serial.nBaud);
    }
    m_timerTimeout.start(nTimeoutMs);
    // 20261226 定时读回不逐帧记日志, 只记写
    if (m_cur.bWrite) {
        logFrame(QStringLiteral("发 写 D%1×%2").arg(m_cur.nAddr).arg(m_cur.vecWords.size()), baReq);
    }
    m_pDevice->write(baReq);
}

void MasterLink::finishCurrent()
{
    m_timerTimeout.stop();
    m_bBusy = false;
    if (m_eType == ProtocolType::ModbusRtu) {
        m_timerGap.start(SerialUtil::frameGapMs(m_opt.serial.nBaud));  // 到时再 pump
    } else {
        pump();
    }
}

void MasterLink::onReadyRead()
{
    if (!m_pDevice) {
        return;
    }
    m_baRx.append(m_pDevice->readAll());
    if (m_eType == ProtocolType::SiemensS7) {
        parseS7();
    } else {
        parseRtu();
    }
}

void MasterLink::onTimeout()
{
    if (m_eType == ProtocolType::SiemensS7) {
        linkLost(QStringLiteral("对方 %1 ms 没有应答").arg(s_nS7TimeoutMs));
        return;
    }
    if (m_cur.nTry < s_nRtuMaxTry) {
        sendCurrent();
        return;
    }
    if (!m_bFailLogged) {
        m_bFailLogged = true;
        emit logMessage(QStringLiteral("[主站模式] 站 %1 没有应答: %2 (恢复前不再重复提示)")
                            .arg(m_opt.serial.nStation).arg(requestText()), true);
    }
    if (m_cur.bWrite && !m_queWrite.empty()) {
        emit logMessage(QStringLiteral("[主站模式] 丢弃排队中的 %1 帧写入, 避免恢复后执行过期指令").arg(m_queWrite.size()), true);
        m_queWrite.clear();
    }
    m_queRead.clear();
    finishCurrent();
}

void MasterLink::acceptRead(const std::vector<uint16_t>& vecRemote)
{
    m_bReadErrLogged = false;
    emit wordsRead(m_cur.nAddr, m_cur.vecWords, vecRemote);
}

QString MasterLink::requestText() const
{
    return QStringLiteral("%1 D%2×%3").arg(m_cur.bWrite ? QStringLiteral("写") : QStringLiteral("读"))
        .arg(m_cur.nAddr).arg(m_cur.vecWords.size());
}

void MasterLink::logRequestError(const QString& strWhy)
{
    // 20261226 读回每秒几次, 同样的错误只报一次; 写失败每次都报
    if (m_cur.bWrite || !m_bReadErrLogged) {
        m_bReadErrLogged = m_bReadErrLogged || !m_cur.bWrite;
        emit logMessage(QStringLiteral("%1 失败: %2").arg(requestText(), strWhy), true);
    }
}

void MasterLink::logFrame(const QString& strTitle, const QByteArray& baFrame)
{
    if (m_bFrameLog) {
        emit logMessage(QStringLiteral("%1  %2").arg(strTitle, QString::fromLatin1(baFrame.toHex(' ').toUpper())), false);
    }
}

// ---------------------------------------------------------------- S7

QByteArray MasterLink::buildS7() const
{
    const int nCount = static_cast<int>(m_cur.vecWords.size());
    // 高字在前时单个字映射到同一对的另一半; 偶数开头的整对映射后起点不变
    const int nFirst = (nCount == 1) ? S7Protocol::mapWord(m_cur.nAddr, m_opt.s7.bHighWordFirst) : m_cur.nAddr;
    QByteArray baParam;
    baParam.append(char(m_cur.bWrite ? 0x05 : 0x04)).append(char(0x01));
    baParam.append(fromHex("120A1002"));  // S7ANY, 按 BYTE
    appendBe16(baParam, nCount * 2);
    appendBe16(baParam, m_opt.s7.nDb);
    baParam.append(static_cast<char>(0x84));
    const int nBitAddr = nFirst * 16;
    baParam.append(static_cast<char>((nBitAddr >> 16) & 0xFF));
    appendBe16(baParam, nBitAddr & 0xFFFF);

    QByteArray baData;
    if (m_cur.bWrite) {
        baData.append(fromHex("0004"));
        appendBe16(baData, nCount * 16);
        for (int i = 0; i < nCount; ++i) {
            const int nAddr = S7Protocol::mapWord(nFirst + i, m_opt.s7.bHighWordFirst);
            appendBe16(baData, m_cur.vecWords[nAddr - m_cur.nAddr]);
        }
    }
    QByteArray ba = fromHex("0300");
    appendBe16(ba, 7 + 10 + static_cast<int>(baParam.size() + baData.size()));
    ba.append(fromHex("02F08032010000"));
    appendBe16(ba, m_uRef);
    appendBe16(ba, static_cast<int>(baParam.size()));
    appendBe16(ba, static_cast<int>(baData.size()));
    return ba + baParam + baData;
}

void MasterLink::parseS7()
{
    while (!m_baRx.isEmpty()) {
        int nLen = 0;
        const IPlcProtocol::FrameStatus eStatus = S7Protocol::splitFrame(m_baRx, nLen);
        if (eStatus == IPlcProtocol::FrameStatus::Incomplete) {
            return;
        }
        if (eStatus == IPlcProtocol::FrameStatus::Garbage) {
            linkLost(QStringLiteral("对方发来的不是 S7 报文"));
            return;
        }
        const QByteArray ba = m_baRx.left(nLen);
        m_baRx.remove(0, nLen);
        const uint8_t uCotp = static_cast<uint8_t>(ba[5]);
        if (m_eState == State::WaitCotp) {
            if (uCotp != 0xD0) {
                linkLost(QStringLiteral("对方拒绝连接, 检查机架 / 槽号"));
                return;
            }
            m_eState = State::WaitSetup;
            m_pSocket->write(fromHex("0300001902F08032010000000000080000F0000001000101E0"));  // 协商: 并行 1, PDU 480
            m_timerTimeout.start(s_nS7TimeoutMs);
            continue;
        }
        // 应答: TPKT 4 + COTP 3 + S7 头 12
        if (uCotp != 0xF0 || nLen < 19 || static_cast<uint8_t>(ba[7]) != 0x32 || ba[8] != 0x03) {
            continue;
        }
        const int nError = be16(ba, 17);
        const int nParam = be16(ba, 13);
        const int nData = be16(ba, 15);
        if (19 + nParam + nData > nLen) {
            linkLost(QStringLiteral("应答长度字段错误"));
            return;
        }
        if (m_eState == State::WaitSetup) {
            if (nError != 0 || nParam < 8 || be16(ba, 25) < 64) {
                linkLost(QStringLiteral("S7 协商失败, 错误码 0x%1").arg(nError, 4, 16, QLatin1Char('0')));
                return;
            }
            m_nPdu = be16(ba, 25);
            m_timerTimeout.stop();
            setReady();
            continue;
        }
        if (!m_bBusy || be16(ba, 11) != m_uRef) {
            continue;  // 不是当前请求的应答
        }
        const int nPos = 19 + nParam;  // 数据区起点
        const int nCount = static_cast<int>(m_cur.vecWords.size());
        const int nRet = (nError == 0 && nData >= 1) ? static_cast<uint8_t>(ba[nPos]) : -1;
        if (nRet != 0xFF) {
            const QString strHint = (nRet == 0x0A) ? QStringLiteral(" (DB%1 不存在, 或 DB 开了优化访问)").arg(m_opt.s7.nDb)
                                  : (nRet == 0x05) ? QStringLiteral(" (超出 DB%1 的长度)").arg(m_opt.s7.nDb)
                                  : (nRet == 0x03) ? QStringLiteral(" (CPU 没有允许 PUT/GET 访问)") : QString();
            logRequestError(nRet < 0 ? QStringLiteral("S7 错误码 0x%1").arg(nError, 4, 16, QLatin1Char('0'))
                                     : QStringLiteral("S7 返回码 0x%1%2").arg(nRet, 2, 16, QLatin1Char('0')).arg(strHint));
        } else if (!m_cur.bWrite) {
            if (nData < 4 + nCount * 2) {
                logRequestError(QStringLiteral("应答数据比请求的短"));
            } else {
                const int nFirst = (nCount == 1) ? S7Protocol::mapWord(m_cur.nAddr, m_opt.s7.bHighWordFirst) : m_cur.nAddr;
                std::vector<uint16_t> vecRemote(nCount);
                for (int i = 0; i < nCount; ++i) {
                    const int nAddr = S7Protocol::mapWord(nFirst + i, m_opt.s7.bHighWordFirst);
                    vecRemote[nAddr - m_cur.nAddr] = static_cast<uint16_t>(be16(ba, nPos + 4 + i * 2));
                }
                acceptRead(vecRemote);
            }
        }
        finishCurrent();
    }
}

// ---------------------------------------------------------------- Modbus RTU

QByteArray MasterLink::buildRtu() const
{
    const int nCount = static_cast<int>(m_cur.vecWords.size());
    QByteArray ba;
    ba.append(static_cast<char>(m_opt.serial.nStation)).append(char(m_cur.bWrite ? 0x10 : 0x03));
    appendBe16(ba, m_cur.nAddr);
    appendBe16(ba, nCount);
    if (m_cur.bWrite) {
        ba.append(static_cast<char>(nCount * 2));
        for (uint16_t uWord : m_cur.vecWords) {
            appendBe16(ba, uWord);
        }
    }
    ModbusRtuProtocol::appendCrc(ba);
    return ba;
}

void MasterLink::parseRtu()
{
    if (!m_bBusy) {
        m_baRx.clear();  // 没有在等应答
        return;
    }
    const int nCount = static_cast<int>(m_cur.vecWords.size());
    const uint8_t uFunc = m_cur.bWrite ? 0x10 : 0x03;
    while (m_baRx.size() >= 5) {
        const uint8_t uGot = static_cast<uint8_t>(m_baRx[1]);
        const bool bException = (uGot == (uFunc | 0x80));
        const bool bMine = static_cast<uint8_t>(m_baRx[0]) == m_opt.serial.nStation && (uGot == uFunc || bException);
        const int nLen = bException ? 5 : (m_cur.bWrite ? 8 : 5 + nCount * 2);
        if (bMine && m_baRx.size() < nLen) {
            return;  // 半包
        }
        const bool bShapeOk = bException || (m_cur.bWrite ? be16(m_baRx, 2) == m_cur.nAddr
                                                         : static_cast<uint8_t>(m_baRx[2]) == nCount * 2);
        if (!bMine || !bShapeOk || !ModbusRtuProtocol::isCrcOk(m_baRx, nLen)) {
            m_baRx.remove(0, 1);  // 干扰字节或坏帧: 前移重找, 找不到就等超时重发
            continue;
        }
        const QByteArray ba = m_baRx.left(nLen);
        m_baRx.clear();
        if (bException) {
            const int nCode = static_cast<uint8_t>(ba[2]);
            const QString strHint = (nCode == 1) ? QStringLiteral(" (不支持该功能码)")
                                  : (nCode == 2) ? QStringLiteral(" (地址不存在)")
                                  : (nCode == 3) ? QStringLiteral(" (数量或数值非法)") : QString();
            logRequestError(QStringLiteral("从站异常码 %1%2").arg(nCode).arg(strHint));
        } else {
            if (m_bFailLogged) {
                m_bFailLogged = false;
                emit logMessage(QStringLiteral("[主站模式] 站 %1 恢复应答").arg(m_opt.serial.nStation), false);
            }
            if (!m_cur.bWrite) {
                std::vector<uint16_t> vecRemote(nCount);
                for (int i = 0; i < nCount; ++i) {
                    vecRemote[i] = static_cast<uint16_t>(be16(ba, 3 + i * 2));
                }
                acceptRead(vecRemote);
            }
        }
        finishCurrent();
        return;
    }
}
