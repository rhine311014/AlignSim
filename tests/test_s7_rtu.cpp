// 20261226 西门子 S7 / Modbus RTU 测试
// 报文按协议格式手写字节核对; 收发层用本机回环 TCP 端到端跑 (RTU 用 TCP 套接字代替串口, 只有 QSerialPort 本身没覆盖)
#include <QtTest>

#include "comm/MasterLink.h"
#include "comm/ModbusRtuProtocol.h"
#include "comm/PlcServer.h"
#include "comm/S7Protocol.h"
#include "comm/SerialSlave.h"
#include "core/AppConfig.h"
#include "core/RegisterBank.h"

#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

using FrameStatus = IPlcProtocol::FrameStatus;

static QByteArray hex(const char* pszHex)
{
    return QByteArray::fromHex(QByteArray(pszHex).replace(' ', ""));
}
static QByteArray withCrc(const char* pszHex)
{
    QByteArray ba = hex(pszHex);
    ModbusRtuProtocol::appendCrc(ba);
    return ba;
}
static uint16_t word(const RegisterBank& bank, int nAddr) { return static_cast<uint16_t>(bank.getInt16(nAddr)); }

// 20261226 取一个空闲端口
static int freePort()
{
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    return server.serverPort();
}

// 20261226 一对连好的套接字, 当作一根串口线的两端
struct Wire {
    QTcpServer server;
    QTcpSocket a;
    QTcpSocket* pB = nullptr;
    bool open()
    {
        if (!server.listen(QHostAddress::LocalHost)) {
            return false;
        }
        a.connectToHost(QHostAddress::LocalHost, server.serverPort());
        if (!a.waitForConnected(2000) || !server.waitForNewConnection(2000)) {
            return false;
        }
        pB = server.nextPendingConnection();
        return pB != nullptr;
    }
};

class TestS7Rtu : public QObject
{
    Q_OBJECT
private slots:
    // ---------------- S7 被动侧 ----------------
    void s7_connectAndSetup()
    {
        RegisterBank bank;
        S7Protocol pro;
        QString strLog;
        const QByteArray baCr = hex("03 00 00 16 11 E0 00 00 00 05 00 C0 01 0A C1 02 01 00 C2 02 01 02");
        int nLen = 0;
        QCOMPARE(pro.extractFrame(baCr, nLen), FrameStatus::Complete);
        QCOMPARE(nLen, 22);
        // 目的引用 = 对方的源引用, TPDU / TSAP 原样回显
        QCOMPARE(pro.handleFrame(baCr, bank, strLog), hex("03 00 00 16 11 D0 00 05 00 01 00 C0 01 0A C1 02 01 00 C2 02 01 02"));
        // 对方要 960 → 压到 480; 要 240 → 照 240
        QCOMPARE(pro.handleFrame(hex("03 00 00 19 02 F0 80 32 01 00 00 04 00 00 08 00 00 F0 00 00 01 00 01 03 C0"), bank, strLog),
                 hex("03 00 00 1B 02 F0 80 32 03 00 00 04 00 00 08 00 00 00 00 F0 00 00 01 00 01 01 E0"));
        QVERIFY(pro.handleFrame(hex("03 00 00 19 02 F0 80 32 01 00 00 04 00 00 08 00 00 F0 00 00 01 00 01 00 F0"), bank, strLog).endsWith(hex("00 F0")));
        // 半包 / 粘包 / 垃圾
        QCOMPARE(pro.extractFrame(baCr.left(3), nLen), FrameStatus::Incomplete);
        QCOMPARE(pro.extractFrame(baCr.left(21), nLen), FrameStatus::Incomplete);
        QCOMPARE(pro.extractFrame(baCr + baCr, nLen), FrameStatus::Complete);
        QCOMPARE(nLen, 22);
        QCOMPARE(pro.extractFrame(hex("50 00 00 FF"), nLen), FrameStatus::Garbage);
    }

    void s7_readWrite()
    {
        RegisterBank bank;
        S7Protocol pro;
        QString strLog;
        // 写 DB1.DBB200 起 4 字节 = 12 34 AB CD → D100 = 1234, D101 = ABCD
        QCOMPARE(pro.handleFrame(hex("03 00 00 27 02 F0 80 32 01 00 00 00 07 00 0E 00 08 05 01 12 0A 10 02 00 04 00 01 84 00 06 40"
                                     "00 04 00 20 12 34 AB CD"), bank, strLog),
                 hex("03 00 00 16 02 F0 80 32 03 00 00 00 07 00 02 00 01 00 00 05 01 FF"));
        QCOMPARE(word(bank, 100), uint16_t(0x1234));
        QCOMPARE(word(bank, 101), uint16_t(0xABCD));
        // 按 WORD×2 读回 (DB5 也落同一块 D 区)
        QCOMPARE(pro.handleFrame(hex("03 00 00 1F 02 F0 80 32 01 00 00 00 08 00 0E 00 00 04 01 12 0A 10 04 00 02 00 05 84 00 06 40"), bank, strLog),
                 hex("03 00 00 1D 02 F0 80 32 03 00 00 00 08 00 02 00 08 00 00 04 01 FF 04 00 20 12 34 AB CD"));
        // 两个变量: DBB201×1 (奇数字节, 后面补 0) + M 区 (对象不存在)
        QCOMPARE(pro.handleFrame(hex("03 00 00 2B 02 F0 80 32 01 00 00 00 09 00 1A 00 00 04 02"
                                     "12 0A 10 02 00 01 00 01 84 00 06 48  12 0A 10 02 00 01 00 00 83 00 00 00"), bank, strLog),
                 hex("03 00 00 1F 02 F0 80 32 03 00 00 00 09 00 02 00 0A 00 00 04 02 FF 04 00 08 34 00 0A 00 00 00"));
        // 写 DBB201 只改低字节
        pro.handleFrame(hex("03 00 00 24 02 F0 80 32 01 00 00 00 0A 00 0E 00 05 05 01 12 0A 10 02 00 01 00 01 84 00 06 48 00 04 00 08 99"), bank, strLog);
        QCOMPARE(word(bank, 100), uint16_t(0x1299));
        // 写位 DBX200.7 = 1 → D100 最高位; 读回该位 = 1
        pro.handleFrame(hex("03 00 00 24 02 F0 80 32 01 00 00 00 0B 00 0E 00 05 05 01 12 0A 10 01 00 01 00 01 84 00 06 47 00 03 00 01 01"), bank, strLog);
        QCOMPARE(word(bank, 100), uint16_t(0x9299));
        QVERIFY(pro.handleFrame(hex("03 00 00 1F 02 F0 80 32 01 00 00 00 0C 00 0E 00 00 04 01 12 0A 10 01 00 01 00 01 84 00 06 47"), bank, strLog)
                    .endsWith(hex("04 01 FF 03 00 01 01")));
    }

    void s7_errors()
    {
        RegisterBank bank;
        S7Protocol pro;
        QString strLog;
        // 最后一个字 D65535 = DBB131070 可读; 再多一字节越界 → 05
        QVERIFY(pro.handleFrame(hex("03 00 00 1F 02 F0 80 32 01 00 00 00 01 00 0E 00 00 04 01 12 0A 10 02 00 02 00 01 84 0F FF F0"), bank, strLog)
                    .endsWith(hex("04 01 FF 04 00 10 00 00")));
        QVERIFY(pro.handleFrame(hex("03 00 00 1F 02 F0 80 32 01 00 00 00 01 00 0E 00 00 04 01 12 0A 10 02 00 03 00 01 84 0F FF F0"), bank, strLog)
                    .endsWith(hex("04 01 05 00 00 00")));
        // 写的数据比描述短 → 07, 不落地
        QVERIFY(pro.handleFrame(hex("03 00 00 25 02 F0 80 32 01 00 00 00 02 00 0E 00 06 05 01 12 0A 10 02 00 04 00 01 84 00 06 40 00 04 00 10 12 34"), bank, strLog)
                    .endsWith(hex("05 01 07")));
        QCOMPARE(word(bank, 100), uint16_t(0));
        // 不支持的功能码 → 81 04
        QCOMPARE(pro.handleFrame(hex("03 00 00 12 02 F0 80 32 01 00 00 00 03 00 01 00 00 28"), bank, strLog),
                 hex("03 00 00 13 02 F0 80 32 03 00 00 00 03 00 00 00 00 81 04"));
        // 读取超过 PDU → 85 00
        QVERIFY(pro.handleFrame(hex("03 00 00 1F 02 F0 80 32 01 00 00 00 04 00 0E 00 00 04 01 12 0A 10 02 02 00 00 01 84 00 00 00"), bank, strLog).endsWith(hex("85 00")));
        // 截断 / 长度字段造假的报文: 不越界, 不回复
        const QByteArray baRead = hex("03 00 00 1F 02 F0 80 32 01 00 00 00 08 00 0E 00 00 04 01 12 0A 10 04 00 02 00 05 84 00 06 40");
        for (int nLen = 7; nLen < baRead.size(); ++nLen) {
            QVERIFY(pro.handleFrame(baRead.left(nLen), bank, strLog).isEmpty());
        }
        QByteArray baBad = baRead;
        baBad[4] = static_cast<char>(0xFF);
        QVERIFY(pro.handleFrame(baBad, bank, strLog).isEmpty());
    }

    void s7_highWordFirst()
    {
        RegisterBank bank;
        S7Protocol pro(true);
        QString strLog;
        bank.setInt32(100, 0x12345678);  // 本机低字在前: D100 = 5678, D101 = 1234
        const QByteArray baAns = pro.handleFrame(hex("03 00 00 1F 02 F0 80 32 01 00 00 00 01 00 0E 00 00 04 01 12 0A 10 07 00 01 00 01 84 00 06 40"), bank, strLog);
        QVERIFY(baAns.endsWith(hex("FF 05 00 20 12 34 56 78")));  // DBD200 按西门子 DInt 读
        // 写 DBD200 = 0A0B0C0D → GetInt32(100) 相同
        pro.handleFrame(hex("03 00 00 27 02 F0 80 32 01 00 00 00 07 00 0E 00 08 05 01 12 0A 10 02 00 04 00 01 84 00 06 40 00 04 00 20 0A 0B 0C 0D"), bank, strLog);
        QCOMPARE(bank.getInt32(100), 0x0A0B0C0D);
    }

    // ---------------- RTU 被动侧 ----------------
    void rtu_codec()
    {
        RegisterBank bank;
        ModbusRtuProtocol pro(1);
        QString strLog;
        int nLen = 0;
        // 公开的 CRC 例子: 01 03 00 00 00 0A → C5 CD
        QCOMPARE(withCrc("01 03 00 00 00 0A"), hex("01 03 00 00 00 0A C5 CD"));

        const QByteArray baWrite = withCrc("01 10 00 64 00 02 04 12 34 AB CD");
        QCOMPARE(pro.extractFrame(baWrite, nLen), FrameStatus::Complete);
        QCOMPARE(nLen, baWrite.size());
        QCOMPARE(pro.handleFrame(baWrite, bank, strLog), withCrc("01 10 00 64 00 02"));
        QCOMPARE(pro.handleFrame(withCrc("01 03 00 64 00 02"), bank, strLog), withCrc("01 03 04 12 34 AB CD"));
        QCOMPARE(pro.handleFrame(withCrc("01 06 00 66 55 66"), bank, strLog), withCrc("01 06 00 66 55 66"));
        QCOMPARE(word(bank, 102), uint16_t(0x5566));
        QCOMPARE(pro.handleFrame(withCrc("01 03 FF FF 00 02"), bank, strLog), withCrc("01 83 02"));
        QCOMPARE(pro.handleFrame(withCrc("01 01 00 00 00 08"), bank, strLog), withCrc("01 81 01"));
        // 每个半包长度都等待, 不误判
        for (int i = 1; i < baWrite.size(); ++i) {
            QCOMPARE(pro.extractFrame(baWrite.left(i), nLen), FrameStatus::Incomplete);
        }
        // CRC 错 → 丢 1 字节重找
        QByteArray baBad = withCrc("01 03 00 64 00 02");
        baBad[7] = static_cast<char>(baBad[7] ^ 1);
        QCOMPARE(pro.extractFrame(baBad, nLen), FrameStatus::Garbage);
        QCOMPARE(nLen, 1);
        // 广播: 执行不回复
        QVERIFY(pro.handleFrame(withCrc("00 06 00 67 00 09"), bank, strLog).isEmpty());
        QCOMPARE(word(bank, 103), uint16_t(9));
        // 总线上别的从站的请求和应答: 切得出, 不回复, 不写入
        for (const QByteArray& ba : { withCrc("02 06 00 67 00 01"), withCrc("02 03 06 00 01 00 02 00 03"), withCrc("02 83 02") }) {
            QCOMPARE(pro.extractFrame(ba, nLen), FrameStatus::Complete);
            QCOMPARE(nLen, ba.size());
            QVERIFY(pro.handleFrame(ba, bank, strLog).isEmpty());
        }
        QCOMPARE(word(bank, 103), uint16_t(9));
    }

    // 从站收发: 帧前有干扰字节、请求被拆开到达, 都能回
    void rtu_slaveNoise()
    {
        Wire wire;
        QVERIFY(wire.open());
        RegisterBank bank;
        bank.setInt16(100, 7);
        SerialSlave slave(&bank);
        slave.startOnDevice(wire.pB, SerialOptions());
        QByteArray baGot;
        connect(&wire.a, &QTcpSocket::readyRead, this, [&] { baGot += wire.a.readAll(); });
        const QByteArray baReq = withCrc("01 03 00 64 00 01");
        const QByteArray baAns = withCrc("01 03 02 00 07");
        for (const QByteArray& baNoise : { QByteArray(), hex("00"), hex("FF"), hex("FF 03"), hex("01 10 00 00 00 7B F6") }) {
            baGot.clear();
            wire.a.write(baNoise + baReq.left(3));
            wire.a.flush();
            QTest::qWait(5);
            wire.a.write(baReq.mid(3));
            QTRY_COMPARE_WITH_TIMEOUT(baGot, baAns, 1000);
        }
        disconnect(&wire.a, nullptr, this, nullptr);
    }

    // ---------------- 主动连接 ----------------
    void split_ranges()
    {
        const auto text = [](const std::vector<MasterLink::Range>& vec) {
            QString str;
            for (const MasterLink::Range& r : vec) {
                str += QStringLiteral("%1x%2 ").arg(r.nAddr).arg(r.nCount);
            }
            return str.trimmed();
        };
        QCOMPARE(text(MasterLink::splitRange(100, 250, 100, false)), QStringLiteral("100x100 200x100 300x50"));
        QCOMPARE(text(MasterLink::splitRange(101, 4, 100, true)), QStringLiteral("101x1 102x2 104x1"));
        QCOMPARE(text(MasterLink::splitRange(100, 1, 100, true)), QStringLiteral("100x1"));
    }

    void s7_endToEnd_data()
    {
        QTest::addColumn<bool>("bHighWordFirst");
        QTest::newRow("low word first") << false;
        QTest::newRow("high word first") << true;
    }
    void s7_endToEnd()
    {
        QFETCH(bool, bHighWordFirst);
        RegisterBank bankPlc;
        RegisterBank bankMaster;
        CommOptions opt;
        opt.s7.bHighWordFirst = bHighWordFirst;
        opt.readBack = { 1000, 250, 20 };
        const int nPort = freePort();
        PlcServer plc(&bankPlc);
        PlcServer master(&bankMaster);
        plc.setOptions(opt);
        master.setOptions(opt);
        QVERIFY(plc.start(ProtocolType::SiemensS7, QStringLiteral("127.0.0.1"), nPort));
        QVERIFY(master.startClient(ProtocolType::SiemensS7, QStringLiteral("127.0.0.1"), nPort));
        QTRY_VERIFY_WITH_TIMEOUT(master.isClientConnected(), 3000);

        // 一次写 201 个字 (奇数起始): 全部送到, 不截断
        std::vector<uint16_t> vecWords(201);
        for (int i = 0; i < 201; ++i) {
            vecWords[i] = static_cast<uint16_t>(i + 1);
        }
        bankMaster.writeWords(301, vecWords);
        QTRY_COMPARE_WITH_TIMEOUT(word(bankPlc, 501), uint16_t(201), 3000);
        std::vector<uint16_t> vecGot;
        QVERIFY(bankPlc.readWords(301, 201, vecGot));
        QVERIFY(vecGot == vecWords);
        QCOMPARE(word(bankPlc, 300), uint16_t(0));
        QCOMPARE(word(bankPlc, 502), uint16_t(0));

        // 读回 (跨多帧的范围两头都到)
        bankPlc.setInt32(1000, 0x11223344);
        bankPlc.setInt16(1249, 77);
        QTRY_COMPARE_WITH_TIMEOUT(bankMaster.getInt32(1000), 0x11223344, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(word(bankMaster, 1249), uint16_t(77), 3000);

        // 对方断开后自动重连
        plc.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!master.isClientConnected(), 3000);
        QVERIFY(plc.start(ProtocolType::SiemensS7, QStringLiteral("127.0.0.1"), nPort));
        QTRY_VERIFY_WITH_TIMEOUT(master.isClientConnected(), 6000);
        bankPlc.setInt16(1001, 5);
        QTRY_COMPARE_WITH_TIMEOUT(word(bankMaster, 1001), uint16_t(5), 3000);
    }

    // 脚本连着写 1 再写 0: 对方两次都要看到, 顺序不变
    void s7_keepsEdges()
    {
        RegisterBank bankPlc;
        RegisterBank bankMaster;
        CommOptions opt;
        opt.readBack.nIntervalMs = 0;
        const int nPort = freePort();
        PlcServer plc(&bankPlc);
        PlcServer master(&bankMaster);
        master.setOptions(opt);
        QVERIFY(plc.start(ProtocolType::SiemensS7, QStringLiteral("127.0.0.1"), nPort));
        QVERIFY(master.startClient(ProtocolType::SiemensS7, QStringLiteral("127.0.0.1"), nPort));
        QTRY_VERIFY_WITH_TIMEOUT(master.isClientConnected(), 3000);
        QList<int> listSeen;
        connect(&bankPlc, &RegisterBank::registersChanged, this, [&] { listSeen << bankPlc.getInt16(100); });
        for (int nVal : { 1, 0, 2, 0 }) {
            bankMaster.setInt16(100, static_cast<int16_t>(nVal));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 1);  // 让排队的外推执行, 但来不及等应答
        }
        QTRY_COMPARE_WITH_TIMEOUT(listSeen, QList<int>({ 1, 0, 2, 0 }), 3000);
    }

    void rtu_endToEnd()
    {
        Wire wire;
        QVERIFY(wire.open());
        RegisterBank bankSlave;
        RegisterBank bankMaster;
        CommOptions opt;
        opt.serial.nBaud = 115200;
        opt.readBack = { 1000, 150, 20 };
        SerialSlave slave(&bankSlave);
        slave.startOnDevice(wire.pB, opt.serial);
        MasterLink link(&bankMaster);
        std::vector<uint16_t> vecLast;
        connect(&link, &MasterLink::wordsRead, this, [&](int nAddr, const std::vector<uint16_t>&, const std::vector<uint16_t>& vecRemote) {
            if (nAddr == 1100) {
                vecLast = vecRemote;
            }
        });
        bankSlave.setInt16(1149, -2);
        link.startRtuOnDevice(&wire.a, opt);
        std::vector<uint16_t> vecWords(250);
        for (int i = 0; i < 250; ++i) {
            vecWords[i] = static_cast<uint16_t>(0xFF00 + i);
        }
        bankMaster.writeWords(100, vecWords);
        QVERIFY(link.queueWrite(100, 250));
        std::vector<uint16_t> vecGot;
        QTRY_VERIFY_WITH_TIMEOUT(bankSlave.readWords(100, 250, vecGot) && vecGot == vecWords, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(vecLast.size() == 50 && vecLast.back() == 0xFFFE, 3000);
        link.stop();
        slave.stop();
    }

    // 从站没应答: 重发一次后放弃, 清掉排队的写 (恢复后不能补发过期指令), 之后仍能恢复
    void rtu_timeoutDropsQueue()
    {
        Wire wire;
        QVERIFY(wire.open());
        RegisterBank bankSlave;
        RegisterBank bankMaster;
        CommOptions opt;
        opt.serial.nBaud = 115200;
        opt.readBack.nIntervalMs = 0;
        MasterLink link(&bankMaster);
        QStringList lstErr;
        connect(&link, &MasterLink::logMessage, this, [&](const QString& str, bool bError) { if (bError) { lstErr << str; } });
        link.startRtuOnDevice(&wire.a, opt);
        bankMaster.setInt16(100, 1);
        bankMaster.setInt16(200, 2);
        QVERIFY(link.queueWrite(100, 1));
        QVERIFY(link.queueWrite(200, 1));
        QTRY_COMPARE_WITH_TIMEOUT(lstErr.size(), 2, 4000);
        QCOMPARE(wire.pB->bytesAvailable(), qint64(2 * 11));  // 只有第一条, 发了两次
        wire.pB->readAll();
        SerialSlave slave(&bankSlave);
        slave.startOnDevice(wire.pB, opt.serial);
        bankMaster.setInt16(300, 3);
        QVERIFY(link.queueWrite(300, 1));
        QTRY_COMPARE_WITH_TIMEOUT(word(bankSlave, 300), uint16_t(3), 2000);
        QCOMPARE(word(bankSlave, 200), uint16_t(0));
        link.stop();
        slave.stop();
    }

    // 发读请求之后脚本改了本机值: 旧应答不能盖掉, 且新值要送到对方
    void readBackKeepsLocalChange()
    {
        QTcpServer fake;
        QVERIFY(fake.listen(QHostAddress::LocalHost));
        RegisterBank bankMaster;
        RegisterBank bankPlc;
        bankPlc.setInt16(100, 1);
        bankPlc.setInt16(101, 8);
        CommOptions opt;
        opt.readBack = { 100, 2, 10 };
        PlcServer master(&bankMaster);
        master.setOptions(opt);
        QVERIFY(master.startClient(ProtocolType::SiemensS7, QStringLiteral("127.0.0.1"), fake.serverPort()));
        QTRY_VERIFY_WITH_TIMEOUT(fake.hasPendingConnections(), 3000);
        QTcpSocket* pPeer = fake.nextPendingConnection();
        S7Protocol pro;
        QByteArray baRx;
        bool bHooked = false;  // 收到第一条读请求、还没应答时, 改本机的 D100
        const auto fnServe = [&] {
            baRx += pPeer->readAll();
            int nLen = 0;
            while (pro.extractFrame(baRx, nLen) == FrameStatus::Complete) {
                const QByteArray baReq = baRx.left(nLen);
                baRx.remove(0, nLen);
                QString strLog;
                const QByteArray baAns = pro.handleFrame(baReq, bankPlc, strLog);
                if (!bHooked && baReq.size() > 17 && baReq[17] == 0x04) {
                    bHooked = true;
                    bankMaster.setInt16(100, 55);
                }
                pPeer->write(baAns);
            }
        };
        connect(pPeer, &QTcpSocket::readyRead, this, fnServe);
        fnServe();  // 连接请求可能在挂上处理之前就到了, 不会再有 readyRead
        QTRY_COMPARE_WITH_TIMEOUT(word(bankMaster, 101), uint16_t(8), 3000);  // 没动过的字照常读回
        QCOMPARE(word(bankMaster, 100), uint16_t(55));
        QTRY_COMPARE_WITH_TIMEOUT(word(bankPlc, 100), uint16_t(55), 3000);
        QTest::qWait(50);
        QCOMPARE(word(bankMaster, 100), uint16_t(55));
        master.stop();
    }

    // 串口打不开: 从站模式报错返回 false, 不算运行中
    void rtu_badPort()
    {
        RegisterBank bank;
        PlcServer server(&bank);
        CommOptions opt;
        opt.serial.strPort = QStringLiteral("NO_SUCH_PORT");
        server.setOptions(opt);
        QVERIFY(!server.start(ProtocolType::ModbusRtu, QString(), 0));
        QVERIFY(!server.isActive());
        QVERIFY(server.startClient(ProtocolType::ModbusRtu, QString(), 0));  // 主站模式: 运行中, 持续重试
        QVERIFY(server.isActive());
        QVERIFY(!server.isClientConnected());
        server.stop();
        QVERIFY(!server.isActive());
    }

    void config_roundTrip()
    {
        QTemporaryDir dir;
        const QString strPath = dir.filePath(QStringLiteral("c.json"));
        AppSettings out;
        out.eProtocol = ProtocolType::ModbusRtu;
        out.commOpt.serial = { QStringLiteral("COM7"), 19200, QLatin1Char('E'), 2, 9 };
        out.commOpt.s7 = { 1, 2, 33, true };
        out.commOpt.readBack = { 500, 40, 0 };
        QString strErr;
        QVERIFY(AppConfig::save(strPath, out, strErr));
        AppSettings in;
        QVERIFY(AppConfig::load(strPath, in, strErr));
        QCOMPARE(in.eProtocol, ProtocolType::ModbusRtu);
        QCOMPARE(SerialUtil::text(in.commOpt.serial), QStringLiteral("COM7 19200 8E2 站9"));
        QCOMPARE(in.commOpt.s7.nRack, 1);
        QCOMPARE(in.commOpt.s7.nSlot, 2);
        QCOMPARE(in.commOpt.s7.nDb, 33);
        QVERIFY(in.commOpt.s7.bHighWordFirst);
        QCOMPARE(in.commOpt.readBack.nStart, 500);
        QCOMPARE(in.commOpt.readBack.nCount, 40);
        QCOMPARE(in.commOpt.readBack.nIntervalMs, 0);
        QCOMPARE(ProtocolFactory::displayNames().size(), static_cast<int>(ProtocolType::ModbusRtu) + 1);  // 下拉框索引 = 枚举值
    }
};

QTEST_GUILESS_MAIN(TestS7Rtu)
#include "test_s7_rtu.moc"
