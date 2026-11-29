// 20261129 ZJH PlcServer 测试 (真实 TCP 回环): 客户端模式推送分包、基恩士客户端模式收远端指令不卡缓冲、
//   远端回写不回推、其它线程写寄存器照常推送、帧间 CR/LF 静默跳过、垃圾数据日志合并
#include <QtTest>

#include "comm/PlcServer.h"
#include "core/RegisterBank.h"

#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <memory>
#include <vector>

namespace {
// 20261129 ZJH 取一个当前空闲的本机端口
int freePort()
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0)) {
        return 0;
    }
    const int nPort = probe.serverPort();
    probe.close();
    return nPort;
}

// 20261129 ZJH 从 Modbus TCP 字节流里切出写多个寄存器 (0x10) 请求: 返回 (起始地址, 个数) 列表, 消费已切出的字节
std::vector<std::pair<int, int>> takeModbusWrites(QByteArray& baStream)
{
    std::vector<std::pair<int, int>> vecOut;
    while (baStream.size() >= 6) {
        const int nLen = (static_cast<uint8_t>(baStream[4]) << 8) | static_cast<uint8_t>(baStream[5]);
        if (baStream.size() < 6 + nLen) {
            break;  // 半包
        }
        if (static_cast<uint8_t>(baStream[7]) == 0x10) {
            const int nAddr = (static_cast<uint8_t>(baStream[8]) << 8) | static_cast<uint8_t>(baStream[9]);
            const int nCount = (static_cast<uint8_t>(baStream[10]) << 8) | static_cast<uint8_t>(baStream[11]);
            vecOut.emplace_back(nAddr, nCount);
        }
        baStream.remove(0, 6 + nLen);
    }
    return vecOut;
}
}  // namespace

class TestPlcServer : public QObject
{
    Q_OBJECT
private:
    // 20261129 ZJH 客户端模式夹具: 本机 PlcServer 主动连接测试里的远端 QTcpServer
    struct ClientFixture {
        // 20261129 ZJH 日志计数放在 server 之前声明: server 析构时 stop() 还会发日志
        int nErrorLogs = 0;           // 红色日志条数
        QStringList lstLogs;
        QByteArray baFromSim;         // 远端收到的全部字节
        RegisterBank bank;
        PlcServer server{ &bank };
        QTcpServer remote;
        QTcpSocket* pPeer = nullptr;  // 远端接受的连接 (属于 remote)

        bool connect(ProtocolType eType)
        {
            QObject::connect(&server, &PlcServer::logMessage, &server, [this](const QString& strMsg, bool bError) {
                lstLogs << strMsg;
                nErrorLogs += bError ? 1 : 0;
            });
            if (!remote.listen(QHostAddress::LocalHost, 0)) {
                return false;
            }
            if (!server.startClient(eType, QStringLiteral("127.0.0.1"), remote.serverPort())) {
                return false;
            }
            if (!QTest::qWaitFor([this] { return remote.hasPendingConnections() || pPeer; }, 3000)) {
                return false;
            }
            pPeer = remote.nextPendingConnection();
            QObject::connect(pPeer, &QTcpSocket::readyRead, pPeer, [this] { baFromSim.append(pPeer->readAll()); });
            return QTest::qWaitFor([this] { return server.isClientConnected(); }, 3000);
        }

        // 20261129 ZJH 远端发送并等到本机回复以 strEnd 结尾 (或超时)
        QByteArray request(const QByteArray& baReq, const QByteArray& baEnd = "\r\n", int nTimeoutMs = 2000)
        {
            baFromSim.clear();
            pPeer->write(baReq);
            const bool bDone = QTest::qWaitFor([this, &baEnd] { return baFromSim.endsWith(baEnd); }, nTimeoutMs);
            return bDone ? baFromSim : baFromSim + "<超时>";
        }
    };

private slots:
    void clientPushSplitsLargeWrites()
    {
        // 20261129 ZJH 本机一次改 150 个字: 分 64+64+22 三帧推送, 不再截断成 64 个字
        ClientFixture fx;
        QVERIFY(fx.connect(ProtocolType::ModbusTcp));
        fx.server.setClientMasterPoll(true);
        std::vector<uint16_t> vecWords(150);
        for (int i = 0; i < 150; ++i) {
            vecWords[i] = static_cast<uint16_t>(i + 1);
        }
        fx.bank.writeWords(100, vecWords);
        std::vector<std::pair<int, int>> vecWrites;
        QVERIFY(QTest::qWaitFor([&] {
            const auto vecNew = takeModbusWrites(fx.baFromSim);
            vecWrites.insert(vecWrites.end(), vecNew.begin(), vecNew.end());
            int nTotal = 0;
            for (const auto& w : vecWrites) {
                nTotal += w.second;
            }
            return nTotal >= 150;
        }, 3000));
        QCOMPARE(static_cast<int>(vecWrites.size()), 3);
        QCOMPARE(vecWrites[0], std::make_pair(100, 64));
        QCOMPARE(vecWrites[1], std::make_pair(164, 64));
        QCOMPARE(vecWrites[2], std::make_pair(228, 22));
    }

    void clientPushFromOtherThread()
    {
        // 20261129 ZJH Lua 脚本在工作线程写寄存器: 照常推送远端 (是否来自远端按线程区分, 不读跨线程的普通 bool)
        ClientFixture fx;
        QVERIFY(fx.connect(ProtocolType::ModbusTcp));
        fx.server.setClientMasterPoll(true);
        std::unique_ptr<QThread> pThread(QThread::create([&fx] { fx.bank.setInt32(120, 0x00050006); }));
        pThread->start();
        QVERIFY(pThread->wait(3000));
        std::vector<std::pair<int, int>> vecWrites;
        QVERIFY(QTest::qWaitFor([&] {
            const auto vecNew = takeModbusWrites(fx.baFromSim);
            vecWrites.insert(vecWrites.end(), vecNew.begin(), vecNew.end());
            return !vecWrites.empty();
        }, 3000));
        QCOMPARE(vecWrites[0], std::make_pair(120, 2));
    }

    void keyenceClientHandlesRemoteRequests()
    {
        // 20261129 ZJH 基恩士客户端模式: 远端发 CR / ?K / 小写 rd / wr (只以 CR 结尾) 都要应答, 接收缓冲不能卡住
        ClientFixture fx;
        QVERIFY(fx.connect(ProtocolType::KeyenceLink));
        fx.server.setClientMasterPoll(true);
        fx.bank.setInt16(100, 42);
        QTest::qWait(50);  // 本地改值引起的推送先发完
        QCOMPARE(fx.request("CR\r"), QByteArray("CC\r\n"));
        QCOMPARE(fx.request("?K\r"), QByteArray("55\r\n"));
        QCOMPARE(fx.request("rd dm100\r"), QByteArray("00042\r\n"));
        QCOMPARE(fx.request("Rds DM100 2\r"), QByteArray("00042 00000\r\n"));
        // 20261129 ZJH 远端写本机: 应答 OK, 且不回推 (来自远端的修改不再写回远端)
        QCOMPARE(fx.request("wr dm101 7\r"), QByteArray("OK\r\n"));
        QCOMPARE(fx.bank.getInt16(101), int16_t(7));
        QTest::qWait(100);
        QVERIFY2(!fx.baFromSim.contains("WRS"), fx.baFromSim.constData());
        // 20261129 ZJH 一包里两条指令 + 帧间残留 LF
        QCOMPARE(fx.request("CR\r\n?K\r"), QByteArray("CC\r\n55\r\n"));
        QCOMPARE(fx.nErrorLogs, 0);
    }

    void keyenceClientConsumesRemoteAnswers()
    {
        // 20261129 ZJH 本机主动读远端: 远端应答 "+00001 +00002\r\n" 写入本机; 应答 CR 与 LF 分两包到达也能处理
        ClientFixture fx;
        QVERIFY(fx.connect(ProtocolType::KeyenceLink));
        fx.server.setClientMasterPoll(false);
        QVERIFY(fx.server.clientSendRead(150, 2));
        QVERIFY(QTest::qWaitFor([&] { return fx.baFromSim.endsWith("\r"); }, 2000));
        QCOMPARE(fx.baFromSim, QByteArray("RDS DM150.S 2\r"));
        fx.pPeer->write("+00001 +00002\r");
        QVERIFY(QTest::qWaitFor([&] { return fx.bank.getInt16(151) == 2; }, 2000));
        QCOMPARE(fx.bank.getInt16(150), int16_t(1));
        fx.pPeer->write("\n");  // 应答的 LF 单独到达: 静默跳过
        // 20261129 ZJH 之后的远端指令照常应答
        QCOMPARE(fx.request("rd dm151\r"), QByteArray("00002\r\n"));
        // 20261129 ZJH 写应答 OK 被消费, 不当指令回 E1
        fx.server.setClientMasterPoll(true);
        fx.baFromSim.clear();
        fx.bank.setInt16(160, 3);
        QVERIFY(QTest::qWaitFor([&] { return fx.baFromSim.endsWith("\r"); }, 2000));
        QCOMPARE(fx.baFromSim, QByteArray("WRS DM160.S 1 3\r"));
        QCOMPARE(fx.request("OK\r\nCR\r"), QByteArray("CC\r\n"));
        QCOMPARE(fx.nErrorLogs, 0);
    }

    void serverSkipsLineBreaksAndMergesGarbageLog()
    {
        // 20261129 ZJH 服务端模式: 视觉用 CRLF 结尾 (残留 LF) 或发空行, 不记红色日志也不回 E1
        int nErrorLogs = 0;  // 20261129 ZJH 先于 server 声明 (server 析构时还会发日志)
        QStringList lstErrors;
        RegisterBank bank;
        PlcServer server(&bank);
        connect(&server, &PlcServer::logMessage, &server, [&](const QString& strMsg, bool bError) {
            if (bError) {
                ++nErrorLogs;
                lstErrors << strMsg;
            }
        });
        server.setFrameLogEnabled(false);
        const int nPort = freePort();
        QVERIFY(nPort > 0);
        QVERIFY(server.start(ProtocolType::KeyenceLink, QStringLiteral("127.0.0.1"), nPort));
        QTcpSocket sock;
        sock.connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(nPort));
        QVERIFY(sock.waitForConnected(3000));
        bank.setInt16(100, 5);
        QByteArray baRx;
        connect(&sock, &QTcpSocket::readyRead, &sock, [&] { baRx.append(sock.readAll()); });
        sock.write("RD DM100\r\n\r\nRD DM100\r\n\r");
        QVERIFY(QTest::qWaitFor([&] { return baRx.count("\r\n") >= 2; }, 3000));
        QTest::qWait(100);
        QCOMPARE(baRx, QByteArray("00005\r\n00005\r\n"));  // 空行不回 E1
        QCOMPARE(nErrorLogs, 0);
        sock.disconnectFromHost();
        server.stop();

        // 20261129 ZJH Modbus 逐字节重同步: 一包 200 字节垃圾只记 1 条红色日志 (原先每字节一条)
        int nErr2 = 0;
        RegisterBank bank2;
        PlcServer server2(&bank2);
        connect(&server2, &PlcServer::logMessage, &server2, [&](const QString&, bool bError) { nErr2 += bError ? 1 : 0; });
        const int nPort2 = freePort();
        QVERIFY(server2.start(ProtocolType::ModbusTcp, QStringLiteral("127.0.0.1"), nPort2));
        QTcpSocket sock2;
        sock2.connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(nPort2));
        QVERIFY(sock2.waitForConnected(3000));
        sock2.write(QByteArray(200, '\x7F'));
        QVERIFY(QTest::qWaitFor([&] { return nErr2 > 0; }, 3000));
        QTest::qWait(200);
        QCOMPARE(nErr2, 1);
        // 20261129 ZJH 1 秒内再来的垃圾不逐条记录 (限频), 合法请求照常应答
        sock2.write(QByteArray(50, '\x7F'));
        QTest::qWait(200);
        QCOMPARE(nErr2, 1);
    }
};

QTEST_GUILESS_MAIN(TestPlcServer)
#include "test_plcserver.moc"
