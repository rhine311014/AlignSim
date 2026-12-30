// 20261226 Modbus RTU 从站串口收发实现
#include "comm/SerialSlave.h"

#include "comm/ModbusRtuProtocol.h"

#include <QPointer>
#include <QSerialPort>
#include <cmath>

namespace {
constexpr int s_nIdleMs = 50;  // 半帧等待上限: 要大于 USB 转串口的 16 ms 攒包延时, 小于主站的常见超时
}

bool SerialUtil::open(QSerialPort& port, const SerialOptions& opt)
{
    port.setPortName(opt.strPort);
    port.setBaudRate(opt.nBaud);
    port.setDataBits(QSerialPort::Data8);
    port.setParity(opt.chParity == QLatin1Char('E') ? QSerialPort::EvenParity
                   : opt.chParity == QLatin1Char('O') ? QSerialPort::OddParity : QSerialPort::NoParity);
    port.setStopBits(opt.nStopBits == 2 ? QSerialPort::TwoStop : QSerialPort::OneStop);
    port.setFlowControl(QSerialPort::NoFlowControl);
    return port.open(QIODevice::ReadWrite);
}

int SerialUtil::frameGapMs(int nBaud)
{
    const double dMs = (nBaud > 19200 || nBaud <= 0) ? 1.75 : 3.5 * 11.0 * 1000.0 / nBaud;
    return static_cast<int>(std::ceil(dMs));
}

QString SerialUtil::text(const SerialOptions& opt)
{
    return QStringLiteral("%1 %2 8%3%4 站%5").arg(opt.strPort).arg(opt.nBaud).arg(opt.chParity).arg(opt.nStopBits).arg(opt.nStation);
}

SerialSlave::SerialSlave(RegisterBank* pBank, QObject* pParent)
    : QObject(pParent)
    , m_pBank(pBank)
{
    m_timerIdle.setSingleShot(true);
    m_timerIdle.setInterval(s_nIdleMs);
    connect(&m_timerIdle, &QTimer::timeout, this, &SerialSlave::onIdle);
}

SerialSlave::~SerialSlave()
{
    stop();
}

bool SerialSlave::start(const SerialOptions& opt)
{
    stop();
    m_pSerial = new QSerialPort(this);
    if (!SerialUtil::open(*m_pSerial, opt)) {
        emit logMessage(QStringLiteral("[从站模式] 打开串口 %1 失败: %2").arg(opt.strPort, m_pSerial->errorString()), true);
        delete m_pSerial;
        m_pSerial = nullptr;
        return false;
    }
    connect(m_pSerial, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError eError) {
        // 20261226 USB 串口被拔掉: 关闭并提示; 其余错误 (校验错等) 由 CRC 兜住
        if (eError == QSerialPort::ResourceError && m_pSerial) {
            emit logMessage(QStringLiteral("[从站模式] 串口 %1 已断开: %2").arg(m_opt.strPort, m_pSerial->errorString()), true);
            stop();
        }
    });
    startOnDevice(m_pSerial, opt);
    return true;
}

void SerialSlave::startOnDevice(QIODevice* pDevice, const SerialOptions& opt)
{
    if (pDevice != m_pSerial) {
        stop();
    }
    m_opt = opt;
    m_pProtocol = std::make_unique<ModbusRtuProtocol>(opt.nStation);
    m_pDevice = pDevice;
    connect(m_pDevice, &QIODevice::readyRead, this, &SerialSlave::onReadyRead);
    emit logMessage(QStringLiteral("[从站模式] 已打开 %1 [Modbus RTU]").arg(SerialUtil::text(opt)), false);
    emit stateChanged();
}

void SerialSlave::stop()
{
    m_timerIdle.stop();
    m_baRx.clear();
    m_nDropped = 0;
    if (!m_pDevice) {
        return;
    }
    m_pDevice->disconnect(this);
    m_pDevice = nullptr;
    if (m_pSerial) {
        m_pSerial->close();
        m_pSerial->deleteLater();  // 可能正在它的信号里
        m_pSerial = nullptr;
    }
    emit logMessage(QStringLiteral("[从站模式] 已关闭串口"), false);
    emit stateChanged();
}

void SerialSlave::onReadyRead()
{
    m_baRx.append(m_pDevice->readAll());
    process();
}

void SerialSlave::onIdle()
{
    // 20261226 逐字节前移重找: 帧前混入干扰字节时, 后面完整的请求仍能认出来
    while (!m_baRx.isEmpty()) {
        m_baRx.remove(0, 1);
        ++m_nDropped;
        process();
    }
    m_timerIdle.stop();
    if (m_nDropped > 0 && m_bFrameLog) {
        emit logMessage(QStringLiteral("收 丢弃 %1 字节 (校验不符或不完整, 检查波特率 / 校验位)").arg(m_nDropped), false);
    }
    m_nDropped = 0;
}

void SerialSlave::process()
{
    while (!m_baRx.isEmpty()) {
        int nLen = 0;
        const IPlcProtocol::FrameStatus eStatus = m_pProtocol->extractFrame(m_baRx, nLen);
        if (eStatus == IPlcProtocol::FrameStatus::Incomplete) {
            break;
        }
        const QByteArray baFrame = m_baRx.left(nLen);
        m_baRx.remove(0, nLen);
        if (eStatus == IPlcProtocol::FrameStatus::Garbage) {
            m_nDropped += nLen;
            continue;
        }
        QString strDesc;
        const QByteArray baAnswer = m_pProtocol->handleFrame(baFrame, *m_pBank, strDesc);
        if (!baAnswer.isEmpty()) {
            // 20261226 留出帧间静默再回; 期间关了串口就不发
            const QPointer<QIODevice> pDevice(m_pDevice);
            QTimer::singleShot(SerialUtil::frameGapMs(m_opt.nBaud), Qt::PreciseTimer, this, [this, pDevice, baAnswer] {
                if (pDevice && pDevice == m_pDevice) {
                    pDevice->write(baAnswer);
                }
            });
        }
        if (m_bFrameLog) {
            emit logMessage(QStringLiteral("收 %1  | %2").arg(QString::fromLatin1(baFrame.toHex(' ').toUpper()), strDesc), false);
            if (!baAnswer.isEmpty()) {
                emit logMessage(QStringLiteral("发 %1").arg(QString::fromLatin1(baAnswer.toHex(' ').toUpper())), false);
            }
        }
    }
    if (m_baRx.isEmpty() && m_nDropped == 0) {
        m_timerIdle.stop();
    } else {
        m_timerIdle.start();
    }
}
