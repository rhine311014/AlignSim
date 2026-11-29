// 20261129 ZJH PlcServer 测试 (真实 TCP 回环): 客户端模式推送分包、基恩士客户端模式收远端指令不卡缓冲、
//   远端回写不回推、其它线程写寄存器照常推送、帧间 CR/LF 静默跳过、垃圾数据日志合并
// 20261129 ZJH 客户端主站按需读回: 被动服务端 (只应答读写, 不主动写) 下握手拿到视觉回复、超时停止读回
#include <QtTest>

#include "comm/PlcServer.h"
#include "core/RegisterBank.h"
#include "motion/Stage.h"
#include "script/LuaEngine.h"
#include "sim/AlignScene.h"
#include "sim/PickScene.h"

#include <QTemporaryDir>
#include <atomic>
#include <functional>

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

// 20261129 ZJH 本地假「被动服务端」(Modbus TCP): 只应答 0x03 读 / 0x10 写, 从不主动写对方;
//   视觉软件也连它, 测试里由用例直接改 bank 模拟视觉写回复区
class FakePassiveServer : public QObject
{
public:
    RegisterBank bank;
    QTcpServer server;
    QTcpSocket* pPeer = nullptr;
    QByteArray baRx;
    int nReads = 0;                                 // 收到的读请求数
    std::vector<int> vecReadAddrs;                  // 20261129 ZJH 每次读请求的起始地址
    std::function<void(int)> fnBeforeRead;          // 20261129 ZJH 第 n 次 (从 1 起) 读请求应答前回调: 模拟视觉在两次读之间写值
    std::vector<std::pair<int, int>> vecWrites;     // 收到的写请求 (起始地址, 个数)
    std::vector<std::vector<uint16_t>> vecWriteData;  // 对应写入值

    bool listen() { return server.listen(QHostAddress::LocalHost, 0); }
    int port() const { return server.serverPort(); }

    bool accept(int nTimeoutMs = 3000)
    {
        if (!QTest::qWaitFor([this] { return server.hasPendingConnections(); }, nTimeoutMs)) {
            return false;
        }
        pPeer = server.nextPendingConnection();
        QObject::connect(pPeer, &QTcpSocket::readyRead, this, [this] { onData(); });
        return true;
    }

    // 20261129 ZJH 收到的写请求里是否有覆盖 nAddr 的
    bool wroteAddr(int nAddr) const
    {
        for (const auto& w : vecWrites) {
            if (nAddr >= w.first && nAddr < w.first + w.second) {
                return true;
            }
        }
        return false;
    }

private:
    void onData()
    {
        baRx.append(pPeer->readAll());
        const auto u8 = [this](int i) { return static_cast<uint8_t>(baRx[i]); };
        while (baRx.size() >= 8) {
            const int nLen = (u8(4) << 8) | u8(5);
            if (baRx.size() < 6 + nLen) {
                break;
            }
            const uint8_t uFc = u8(7);
            const int nAddr = (u8(8) << 8) | u8(9);
            const int nCount = (u8(10) << 8) | u8(11);
            QByteArray baAns = baRx.left(8);  // 事务号/协议/长度/单元/功能码 原样带回, 长度后面改
            if (uFc == 0x03) {
                ++nReads;
                vecReadAddrs.push_back(nAddr);
                if (fnBeforeRead) {
                    fnBeforeRead(nReads);
                }
                std::vector<uint16_t> vecWords;
                bank.readWords(nAddr, nCount, vecWords);
                baAns.append(static_cast<char>(nCount * 2));
                for (uint16_t w : vecWords) {
                    baAns.append(static_cast<char>((w >> 8) & 0xFF));
                    baAns.append(static_cast<char>(w & 0xFF));
                }
            } else if (uFc == 0x10) {
                std::vector<uint16_t> vecWords(nCount);
                for (int i = 0; i < nCount; ++i) {
                    vecWords[i] = static_cast<uint16_t>((u8(13 + i * 2) << 8) | u8(14 + i * 2));
                }
                bank.writeWords(nAddr, vecWords);
                vecWrites.emplace_back(nAddr, nCount);
                vecWriteData.push_back(vecWords);
                baAns.append(baRx.mid(8, 4));
            }
            const int nAnsLen = baAns.size() - 6;
            baAns[4] = static_cast<char>((nAnsLen >> 8) & 0xFF);
            baAns[5] = static_cast<char>(nAnsLen & 0xFF);
            baRx.remove(0, 6 + nLen);
            pPeer->write(baAns);
        }
    }
};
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

    void clientReadBackFromPassiveServer()
    {
        // 20261129 ZJH 远端是被动服务端: 本机置触发后按需读回 D150~D159, 视觉写的回复读到本机;
        //   读到回复后停止读回, 读回的值不回推远端
        int nErrorLogs = 0;
        FakePassiveServer remote;
        RegisterBank bank;
        PlcServer server(&bank);
        connect(&server, &PlcServer::logMessage, &server, [&](const QString&, bool bError) { nErrorLogs += bError ? 1 : 0; });
        QVERIFY(remote.listen());
        server.setClientMasterPoll(true);
        QVERIFY(server.startClient(ProtocolType::ModbusTcp, QStringLiteral("127.0.0.1"), remote.port()));
        QVERIFY(remote.accept());
        QVERIFY(QTest::qWaitFor([&] { return server.isClientConnected(); }, 3000));
        QTest::qWait(100);
        QCOMPARE(remote.nReads, 0);  // 没置触发不读

        bank.setInt32(102, 10);  // 指令码 (触发仍为 0): 只推送, 不读回
        QTest::qWait(100);
        QCOMPARE(remote.nReads, 0);
        QVERIFY(!server.isReadBackActive());

        bank.setInt32(100, 1);  // 置触发
        QVERIFY(QTest::qWaitFor([&] { return remote.bank.getInt32(100) == 1 && remote.nReads >= 3; }, 3000));
        QVERIFY(server.isReadBackActive());
        // 20261129 ZJH 视觉还没回复时远端回复区是 0: 不覆盖本机 (远端主动写本机的值不被冲掉)
        bank.setInt32(158, 777);
        QTest::qWait(100);
        QCOMPARE(bank.getInt32(158), 777);

        // 20261129 ZJH 视觉写远端回复区 (先码后触发)
        const int nWritesBefore = static_cast<int>(remote.vecWrites.size());
        remote.bank.setInt32(152, 10);
        remote.bank.setInt32(154, -2500);
        remote.bank.setInt32(158, 0);
        remote.bank.setInt32(150, 1);
        QVERIFY(QTest::qWaitFor([&] { return bank.getInt32(150) == 1; }, 3000));
        QCOMPARE(bank.getInt32(152), 10);
        QCOMPARE(bank.getInt32(154), -2500);
        QCOMPARE(bank.getInt32(158), 0);
        QVERIFY(QTest::qWaitFor([&] { return !server.isReadBackActive(); }, 1000));
        const int nReadsAtAnswer = remote.nReads;
        QTest::qWait(200);
        QCOMPARE(remote.nReads, nReadsAtAnswer);  // 拿到回复后停止读回
        // 20261129 ZJH 读回的值没有回推远端
        for (size_t i = static_cast<size_t>(nWritesBefore); i < remote.vecWrites.size(); ++i) {
            QVERIFY2(remote.vecWrites[i].first + remote.vecWrites[i].second <= 150 || remote.vecWrites[i].first >= 160,
                     qPrintable(QStringLiteral("回推了 D%1×%2").arg(remote.vecWrites[i].first).arg(remote.vecWrites[i].second)));
        }
        QCOMPARE(nErrorLogs, 0);
    }

    void clientReadBackTimeoutStops()
    {
        // 20261129 ZJH 视觉一直不回: 超时后停止读回并记红色日志; 清触发也停止读回
        QStringList lstErrors;
        FakePassiveServer remote;
        RegisterBank bank;
        PlcServer server(&bank);
        connect(&server, &PlcServer::logMessage, &server, [&](const QString& strMsg, bool bError) {
            if (bError) {
                lstErrors << strMsg;
            }
        });
        QVERIFY(remote.listen());
        server.setClientMasterPoll(true);
        ClientReadBackConfig cfg;
        cfg.nTimeoutMs = 300;
        server.setClientReadBack(cfg);
        QVERIFY(server.startClient(ProtocolType::ModbusTcp, QStringLiteral("127.0.0.1"), remote.port()));
        QVERIFY(remote.accept());
        QVERIFY(QTest::qWaitFor([&] { return server.isClientConnected(); }, 3000));
        bank.setInt32(100, 1);
        QVERIFY(QTest::qWaitFor([&] { return remote.nReads > 0; }, 1000));
        QVERIFY(QTest::qWaitFor([&] { return !server.isReadBackActive(); }, 2000));
        const int nReads = remote.nReads;
        QTest::qWait(300);
        QCOMPARE(remote.nReads, nReads);
        QCOMPARE(lstErrors.size(), 1);
        QVERIFY2(lstErrors.first().contains(QStringLiteral("超时")), qPrintable(lstErrors.first()));

        // 20261129 ZJH 再置触发重新读回; 清触发立即停止 (不等超时)
        cfg.nTimeoutMs = 30000;
        server.setClientReadBack(cfg);
        bank.setInt32(100, 1);
        QVERIFY(QTest::qWaitFor([&] { return remote.nReads > nReads; }, 1000));
        bank.setInt32(100, 0);
        QVERIFY(QTest::qWaitFor([&] { return !server.isReadBackActive(); }, 1000));
        QTest::qWait(50);
        const int nReads2 = remote.nReads;
        QTest::qWait(200);
        QCOMPARE(remote.nReads, nReads2);
        QCOMPARE(lstErrors.size(), 1);
    }

    void handshakeOverPassiveServer()
    {
        // 20261129 ZJH 端到端: Lua handshake 经被动服务端与「视觉」握手 (一次移动 + 完成), waitAnswer 每次都能拿到回复
        FakePassiveServer remote;
        RegisterBank bank;
        Stage alignStage{ QStringLiteral("align") };
        Stage pickStage{ QStringLiteral("pick") };
        AlignScene alignScene{ &alignStage };
        PickScene pickScene{ &pickStage };
        QTemporaryDir logDir;
        PlcServer server(&bank);  // 20261129 ZJH 先于 engine 声明 (engine 先析构)
        LuaEngine engine{ LuaContext{ &bank, &alignStage, &pickStage, &alignScene, &pickScene,
                                      QString::fromUtf8(ALIGNSIM_SCRIPTS_DIR), logDir.path(), &server } };
        QVERIFY(remote.listen());
        server.setClientMasterPoll(true);
        QVERIFY(server.startClient(ProtocolType::ModbusTcp, QStringLiteral("127.0.0.1"), remote.port()));
        QVERIFY(remote.accept());
        QVERIFY(QTest::qWaitFor([&] { return server.isClientConnected(); }, 3000));

        std::atomic<bool> bFinished{ false };
        std::atomic<bool> bOk{ false };
        QString strFinishErr;
        connect(&engine, &LuaEngine::scriptFinished, &engine, [&](const QString&, bool b, const QString& e) {
            strFinishErr = e;
            bOk = b;
            bFinished = true;
        }, Qt::DirectConnection);
        QString strErr;
        QVERIFY2(engine.start(QStringLiteral("hs"),
                              "local hs = require('handshake')\n"
                              "local ok, n, msg = hs.run{ cmd = 10, timeoutMs = 5000 }\n"
                              "assert(ok and n == 1, msg)\n", strErr), qPrintable(strErr));
        // 20261129 ZJH 视觉: 读到触发 + 指令码 10 → 回 101 移动到 (1.000, 0, 0)
        QVERIFY(QTest::qWaitFor([&] { return remote.bank.getInt32(100) == 1 && remote.bank.getInt32(102) == 10; }, 3000));
        remote.bank.setInt32(152, 101);
        remote.bank.setInt32(154, 1000);
        remote.bank.setInt32(156, 0);
        remote.bank.setInt32(158, 0);
        remote.bank.setInt32(150, 1);
        // 20261129 ZJH 本机清回复触发 → 推到远端; 移动完成再置触发
        QVERIFY(QTest::qWaitFor([&] { return remote.bank.getInt32(100) == 1 && remote.bank.getInt32(102) == 101; }, 3000));
        QCOMPARE(remote.bank.getInt32(150), 0);
        QCOMPARE(remote.bank.getInt32(108), 1000);  // 回写的当前位置
        remote.bank.setInt32(152, 10);
        remote.bank.setInt32(150, 1);
        QVERIFY(QTest::qWaitFor([&] { return bFinished.load(); }, 5000));
        QVERIFY2(bOk, qPrintable(strFinishErr));
        QCOMPARE(alignStage.axes().dA1, 1.0);
        QVERIFY(QTest::qWaitFor([&] { return !server.isReadBackActive(); }, 1000));
        engine.waitForDone(1000);
    }

    void clientReadBackConfirmsTwice()
    {
        // 20261129 ZJH 视觉先置回复触发、后写回复码: 第一次读到触发非 0 不写本机, 再读一次比对,
        //   两次内容相同才写入 —— 本机只会拿到新回复码, 从不出现旧码
        FakePassiveServer remote;
        RegisterBank bank;
        PlcServer server(&bank);
        QVERIFY(remote.listen());
        server.setClientMasterPoll(true);
        QVERIFY(server.startClient(ProtocolType::ModbusTcp, QStringLiteral("127.0.0.1"), remote.port()));
        QVERIFY(remote.accept());
        QVERIFY(QTest::qWaitFor([&] { return server.isClientConnected(); }, 3000));
        bool bSawOldCode = false;
        connect(&bank, &RegisterBank::registersChanged, &bank, [&](int, int) {
            if (bank.getInt32(152) == 55) {
                bSawOldCode = true;
            }
        }, Qt::DirectConnection);
        remote.bank.setInt32(152, 55);  // 上一轮残留的旧回复码
        int nArmRead = 0;
        remote.fnBeforeRead = [&](int nRead) {
            if (nArmRead == 0) {
                nArmRead = nRead;
                remote.bank.setInt32(150, 1);   // 视觉先置触发 (这次读看到 触发=1 + 旧码 55)
            } else if (nRead == nArmRead + 1) {
                remote.bank.setInt32(152, 10);  // 下一次读之前才写回复码
            }
        };
        bank.setInt32(100, 1);
        QVERIFY(QTest::qWaitFor([&] { return bank.getInt32(150) == 1; }, 3000));
        QCOMPARE(bank.getInt32(152), 10);
        QVERIFY(!bSawOldCode);
        QVERIFY(remote.nReads >= nArmRead + 2);  // 触发=1 至少读了 3 次: 旧码 / 新码 / 新码 (确认)
        QVERIFY(QTest::qWaitFor([&] { return !server.isReadBackActive(); }, 1000));
        remote.fnBeforeRead = nullptr;
    }

    void handshakeCustomRegsReadBack()
    {
        // 20261129 ZJH 脚本改了握手地址 (触发 D200、回复区 D250~D259): hs.run 开始时读回参数跟随 regs,
        //   读回按新地址进行; 脚本结束后恢复配置参数 (comm.readBack)
        FakePassiveServer remote;
        RegisterBank bank;
        Stage alignStage{ QStringLiteral("align") };
        Stage pickStage{ QStringLiteral("pick") };
        AlignScene alignScene{ &alignStage };
        PickScene pickScene{ &pickStage };
        QTemporaryDir logDir;
        PlcServer server(&bank);
        LuaEngine engine{ LuaContext{ &bank, &alignStage, &pickStage, &alignScene, &pickScene,
                                      QString::fromUtf8(ALIGNSIM_SCRIPTS_DIR), logDir.path(), &server } };
        QVERIFY(remote.listen());
        server.setClientMasterPoll(true);
        QVERIFY(server.startClient(ProtocolType::ModbusTcp, QStringLiteral("127.0.0.1"), remote.port()));
        QVERIFY(remote.accept());
        QVERIFY(QTest::qWaitFor([&] { return server.isClientConnected(); }, 3000));
        QCOMPARE(server.clientReadBack().nTrigAddr, 100);

        std::atomic<bool> bFinished{ false };
        std::atomic<bool> bOk{ false };
        QString strFinishErr;
        connect(&engine, &LuaEngine::scriptFinished, &engine, [&](const QString&, bool b, const QString& e) {
            strFinishErr = e;
            bOk = b;
            bFinished = true;
        }, Qt::DirectConnection);
        QString strErr;
        QVERIFY2(engine.start(QStringLiteral("hs2"),
                              "local hs = require('handshake')\n"
                              "local ok, n, msg = hs.run{ cmd = 33, timeoutMs = 4000, pollMs = 20, regs = {\n"
                              "  trig = 'D200', cmd = 'D202', p1 = 'D204', p2 = 'D206', pos = { 'D208', 'D210', 'D212' },\n"
                              "  ansTrig = 'D250', ansCode = 'D252', target = { 'D254', 'D256', 'D258' } } }\n"
                              "assert(ok and n == 0, msg)\n", strErr), qPrintable(strErr));
        QVERIFY(QTest::qWaitFor([&] { return remote.bank.getInt32(200) == 1 && remote.bank.getInt32(202) == 33; }, 3000));
        QVERIFY(QTest::qWaitFor([&] { return remote.nReads > 0; }, 1000));
        QCOMPARE(server.clientReadBack().nTrigAddr, 200);
        QCOMPARE(server.clientReadBack().nReplyAddr, 250);
        QCOMPARE(server.clientReadBack().nReplyCount, 10);
        QCOMPARE(server.clientReadBack().nAnsTrigAddr, 250);
        QCOMPARE(server.clientReadBack().nIntervalMs, 20);
        QCOMPARE(server.clientReadBack().nTimeoutMs, 4000);
        for (int nAddr : remote.vecReadAddrs) {
            QCOMPARE(nAddr, 250);  // 只读新回复区
        }
        remote.bank.setInt32(252, 33);
        remote.bank.setInt32(250, 1);
        QVERIFY(QTest::qWaitFor([&] { return bFinished.load(); }, 5000));
        QVERIFY2(bOk, qPrintable(strFinishErr));
        // 20261129 ZJH 脚本结束: 恢复配置参数
        QVERIFY(QTest::qWaitFor([&] { return server.clientReadBack().nTrigAddr == 100; }, 1000));
        QCOMPARE(server.clientReadBack().nReplyAddr, 150);
        QCOMPARE(server.clientReadBack().nTimeoutMs, 30000);
        engine.waitForDone(1000);
    }

    void keyenceReadAnswerAfterInterleavedWrite()
    {
        // 20261129 ZJH 读请求发出后、应答到达前又推送了一次写: 读应答照常写入本机 (原先按「最近一次是写」丢弃读数据)
        ClientFixture fx;
        QVERIFY(fx.connect(ProtocolType::KeyenceLink));
        fx.server.setClientMasterPoll(true);
        QVERIFY(fx.server.clientSendRead(150, 2));
        fx.bank.setInt16(170, 3);
        QVERIFY(QTest::qWaitFor([&] { return fx.baFromSim.contains("WRS DM170.S 1 3\r"); }, 2000));
        fx.pPeer->write("+00004 +00005\r\nOK\r\n");
        QVERIFY(QTest::qWaitFor([&] { return fx.bank.getInt16(151) == 5; }, 2000));
        QCOMPARE(fx.bank.getInt16(150), int16_t(4));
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
