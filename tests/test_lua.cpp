// 20261024 ZJH Lua 引擎测试: 寄存器读写、轴/位姿运动与 Int32 换算、拾取函数、停止死循环、语法检查
#include <QtTest>

#include "core/RegisterBank.h"
#include "motion/Stage.h"
#include "script/LuaEngine.h"
#include "sim/AlignScene.h"
#include "sim/PickScene.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <array>
#include <cmath>

class TestLua : public QObject
{
    Q_OBJECT
private:
    // 20261024 ZJH 每个用例一套独立对象
    struct Fixture {
        RegisterBank bank;
        Stage alignStage{ QStringLiteral("align") };
        Stage pickStage{ QStringLiteral("pick") };
        AlignScene alignScene{ &alignStage };
        PickScene pickScene{ &pickStage };
        QTemporaryDir logDir;  // 标定 CSV 输出目录 (用例结束自动删除)
        LuaEngine engine{ LuaContext{ &bank, &alignStage, &pickStage, &alignScene, &pickScene,
                                      QString::fromUtf8(ALIGNSIM_SCRIPTS_DIR), logDir.path() } };
    };

    // 20261025 ZJH 轮询等待条件成立 (不依赖事件循环); 超时返回 false
    template <typename Pred>
    static bool waitFor(Pred pred, int nTimeoutMs = 3000)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < nTimeoutMs) {
            if (pred()) {
                return true;
            }
            QThread::msleep(5);
        }
        return false;
    }

    // 20261209 ZJH 扮演枢视视觉 (协议 v0.2, 双字): 看请求、写回复
    struct FakeVision {
        RegisterBank& bank;  // 寄存器
        int nHs = 100;       // 握手区首地址
        int nRes = 1000;     // 结果区首地址
        int hs(int k) const { return nHs + 2 * k; }    // 握手区第 k 项地址
        int res(int k) const { return nRes + 2 * k; }  // 结果区第 k 项地址
        // 20261209 ZJH 有指令码为 nCmd 的新请求: 触发非 0、回复触发为 0
        bool pending(int nCmd) const
        {
            return bank.getInt32(hs(0)) != 0 && bank.getInt32(hs(10)) == 0 && bank.getInt32(hs(1)) == nCmd;
        }
        // 20261209 ZJH 回复: 先写结果区 (件 {状态, X, Y, θ}、数据格), 再写回显 / 回复码 / 原因码, 最后置回复触发
        // bWriteCount = false 时不写件数 (逐件发拍照: 件数由调用方先写好)
        void reply(int nEcho, int nCode, int nReason, const std::vector<std::array<int32_t, 4>>& vecPieces,
                   const std::vector<int32_t>& vecData = {}, int nMaxPieces = 1, bool bWriteCount = true)
        {
            if (bWriteCount) {
                int nOk = 0;  // OK 件数
                for (const auto& piece : vecPieces) {
                    nOk += piece[0] == 1 ? 1 : 0;
                }
                bank.setInt32(res(0), static_cast<int32_t>(vecPieces.size()));
                bank.setInt32(res(1), nOk);
            }
            for (size_t i = 0; i < vecPieces.size(); ++i) {  // 各件 4 项
                for (int f = 0; f < 4; ++f) {
                    bank.setInt32(res(2 + 4 * static_cast<int>(i) + f), vecPieces[i][f]);
                }
            }
            const int nDataItem = 2 + 4 * nMaxPieces;  // 数据个数的项号
            bank.setInt32(res(nDataItem), static_cast<int32_t>(vecData.size()));
            for (size_t k = 0; k < vecData.size(); ++k) {
                bank.setInt32(res(nDataItem + 1 + static_cast<int>(k)), vecData[k]);
            }
            bank.setInt32(hs(11), nEcho);
            bank.setInt32(hs(12), nCode);
            bank.setInt32(hs(13), nReason);
            bank.setInt32(hs(14), 0);
            bank.setInt32(hs(10), 1);  // 最后置回复触发
        }
    };

    // 20261024 ZJH 同步运行脚本, 返回是否成功; strErr 输出错误
    static bool runSync(Fixture& fx, const QString& strCode, QString& strErr, int nTimeoutMs = 5000)
    {
        bool bOk = false;
        QString strFinishErr;
        QObject::connect(&fx.engine, &LuaEngine::scriptFinished, &fx.engine,
                         [&](const QString&, bool b, const QString& e) { bOk = b; strFinishErr = e; }, Qt::DirectConnection);
        if (!fx.engine.start(QStringLiteral("t"), strCode, strErr)) {
            return false;
        }
        fx.engine.waitForDone(nTimeoutMs);
        strErr = strFinishErr;
        return bOk;
    }

private slots:
    void registers()
    {
        Fixture fx;
        QString strErr;
        QVERIFY2(runSync(fx, "SetInt32('D100', 123456)\n"
                             "local x = GetInt32('DM100')\n"
                             "SetInt16(200, x % 1000)\n"
                             "SetFloat('D300', 1.25)\n", strErr), qPrintable(strErr));
        QCOMPARE(fx.bank.getInt32(100), 123456);
        QCOMPARE(fx.bank.getInt16(200), int16_t(456));
        QCOMPARE(fx.bank.getFloat(300), 1.25f);
    }

    void axisMovesInt32()
    {
        Fixture fx;
        fx.alignStage.setUnitPowers(3, 4);  // 直线 0.001mm, 角度 0.0001°
        fx.bank.setInt32(10, 1500);
        fx.bank.setInt32(12, -2000);
        fx.bank.setInt32(14, 5000);  // 0.5°
        QString strErr;
        QVERIFY2(runSync(fx, "MoveAbsInt32('D10','D12','D14')\n"
                             "MoveRelativeInt32('D10','D12','D14')\n"
                             "WriteCurrentPosInt32('D20','D22','D24')\n"
                             "WritePoseFloat('D30','D32','D34')\n", strErr), qPrintable(strErr));
        QVERIFY(std::abs(fx.alignStage.axes().dA1 - 3.0) < 1e-9);
        QCOMPARE(fx.bank.getInt32(24), 10000);
        QVERIFY(std::abs(fx.bank.getFloat(32) + 4.0f) < 1e-6f);
    }

    void selectStageAndPick()
    {
        Fixture fx;
        QString strErr;
        QVERIFY2(runSync(fx, "SelectStage('pick')\n"
                             "SpawnProducts(1)\n"
                             "local x, y, t = GetProductPose(1)\n"
                             "MoveTo(x + 0.25, y, t)\n"
                             "local ok, dx, dy, dt = PickAt()\n"
                             "assert(ok, 'pick failed')\n"
                             "SetFloat('D400', dx)\n"
                             "assert(IsHolding())\n"
                             "MoveBy(10, 0, 0)\n"
                             "assert(PlaceAt())\n", strErr), qPrintable(strErr));
        QVERIFY(std::abs(fx.bank.getFloat(400) - 0.25f) < 1e-5f);
        QVERIFY(std::abs(fx.alignStage.axes().dA1) < 1e-12);  // 对位平台未被移动
        QCOMPARE(fx.pickScene.stats().nHits, 1);
    }

    void alignResidualFunctions()
    {
        Fixture fx;
        QString strErr;
        QVERIFY2(runSync(fx, "SetObjectOffset(0.5, 0, 0)\n"
                             "local dx, dy, dt = GetAlignResidual()\n"
                             "MovePoseRelFloat('D0','D2','D4')\n"
                             "SetFloat('D10', dx)\n", strErr), qPrintable(strErr));
        QVERIFY(std::abs(fx.bank.getFloat(10) - 0.5f) < 1e-6f);
    }

    void stopInfiniteLoop()
    {
        Fixture fx;
        QString strErr;
        bool bFinishedOk = true;
        QString strFinishErr;
        connect(&fx.engine, &LuaEngine::scriptFinished, &fx.engine,
                [&](const QString&, bool b, const QString& e) { bFinishedOk = b; strFinishErr = e; }, Qt::DirectConnection);
        QVERIFY(fx.engine.start(QStringLiteral("loop"), "while true do end", strErr));
        QVERIFY(fx.engine.isRunning(QStringLiteral("loop")));
        // 20261024 ZJH 同名脚本不能重复启动
        QVERIFY(!fx.engine.start(QStringLiteral("loop"), "x=1", strErr));
        QTest::qWait(100);
        fx.engine.stop(QStringLiteral("loop"));
        QVERIFY(fx.engine.waitForDone(2000));
        QVERIFY(!bFinishedOk);
        QVERIFY(strFinishErr.contains("stopped"));
        QVERIFY(!fx.engine.isRunning(QStringLiteral("loop")));
    }

    void pivotCalibrationFclb()
    {
        // 20261209 ZJH 枢视协议 v0.2 标定: 发 10 → 视觉回 2 (回显 3) + 目标 → 走 → 发 3 → … → 回 1 (回显 10)
        // 9 点平移 (步长 1mm) + 2 个旋转点 (±1°), 双字、小数位 3, 工位 1 (握手 D100, 结果 D1000), 位姿模式
        Fixture fx;
        // 20261105 ZJH 本例核的是 CSV 里 Mark 的屏幕像素: 显式摆两对 Mark 目标 / 对象重合在 (∓20,0), 不依赖预设里对象错开多少
        fx.alignScene.setMarks({ MarkPair{ QStringLiteral("Mark1"), 0, -20.0, 0.0, 0.0, -20.0, 0.0, 0.0 },
                                 MarkPair{ QStringLiteral("Mark2"), 0, 20.0, 0.0, 0.0, 20.0, 0.0, 0.0 } });
        AlignDisplay disp;
        disp.bFixedScale = true;  // 开启固定比例, CSV 才有像素列
        disp.dPxPerMm = 10.0;
        fx.alignScene.setDisplay(disp);
        bool bFinishedOk = false;
        QString strFinishErr;
        connect(&fx.engine, &LuaEngine::scriptFinished, &fx.engine,
                [&](const QString&, bool b, const QString& e) { bFinishedOk = b; strFinishErr = e; }, Qt::DirectConnection);
        QString strErr;
        QVERIFY2(fx.engine.start(QStringLiteral("fclb"),
                                 "local pv = require('pivot')\n"
                                 "local st = pv.station{ no = 1, beatMs = 0 }\n"
                                 "assert(st:run{ cmd = pv.CMD.FCLB, p1 = 0, record = true, name = 'test', settleMs = 10 })\n",
                                 strErr), qPrintable(strErr));

        FakeVision vision{ fx.bank, 100, 1000 };
        // 20261209 ZJH 等 PLC 触发 FCLB
        QVERIFY(waitFor([&] { return vision.pending(10); }));
        std::vector<std::array<int32_t, 3>> vecPoints;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                vecPoints.push_back({ x * 1000, y * 1000, 0 });
            }
        }
        vecPoints.push_back({ 0, 0, 1000 });
        vecPoints.push_back({ 0, 0, -1000 });
        for (const auto& pt : vecPoints) {  // 逐点下发
            vision.reply(3, 2, 0, { { 1, pt[0], pt[1], pt[2] } });
            // 20261209 ZJH 等 PLC 收走回复 (回复触发清 0)、走到位、回写位置并发 3 (MMVA) 到位拍照
            QVERIFY2(waitFor([&] {
                return vision.pending(3) && fx.bank.getInt32(vision.hs(5)) == pt[0]
                    && fx.bank.getInt32(vision.hs(6)) == pt[1] && fx.bank.getInt32(vision.hs(7)) == pt[2];
            }), qPrintable(QStringLiteral("point %1,%2,%3").arg(pt[0]).arg(pt[1]).arg(pt[2])));
        }
        vision.reply(10, 1, 0, {});  // 标定完成
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));
        QCOMPARE(fx.bank.getInt32(vision.hs(0)), 0);   // 触发已清
        QCOMPARE(fx.bank.getInt32(vision.hs(10)), 0);  // 回复触发已清

        // 20261025 ZJH 检查 CSV: 表头 + 起始点 + 11 个移动点
        const QStringList lstFiles = QDir(fx.logDir.path()).entryList({ QStringLiteral("*.csv") }, QDir::Files);
        QCOMPARE(lstFiles.size(), 1);
        QFile file(fx.logDir.path() + QLatin1Char('/') + lstFiles.first());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QStringList lstLines = QString::fromUtf8(file.readAll()).split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
        QCOMPARE(lstLines.size(), 1 + 1 + 11);
        QVERIFY(lstLines[0].contains(QStringLiteral("Mark1_屏幕px_X")));
        // 20261025 ZJH 第 1 个移动点 (-1,-1): Mark1 原点 (-20,0) → (-21,-1); 相对相机中心 (0,0), 10px/mm, Y 朝上 → (-210, 10)
        const QStringList lstCells = lstLines[2].split(QLatin1Char(','));
        QCOMPARE(lstCells.value(3).toDouble(), -1000.0);  // 目标1 (寄存器原值)
        QVERIFY(std::abs(lstCells.value(15).toDouble() + 21.0) < 1e-6);   // Mark1_X (前 15 列: 序号..实际位姿θ)
        QVERIFY(std::abs(lstCells.value(18).toDouble() + 210.0) < 1e-6);  // Mark1_屏幕px_X
        QVERIFY(std::abs(lstCells.value(19).toDouble() - 10.0) < 1e-6);   // Mark1_屏幕px_Y
    }

    void pivotAlignNonLoopAndLoop()
    {
        Fixture fx;
        FakeVision vision{ fx.bank, 100, 1000 };
        QString strErr;
        // 20261209 ZJH 不循环: 视觉回 1 (回显 32) + 第 1 件绝对目标, 模拟器走到目标就结束, 不发 3
        QVERIFY(fx.engine.start(QStringLiteral("faal"),
                                "local pv = require('pivot')\n"
                                "local st = pv.station{ beatMs = 0 }\n"
                                "local ok, n = st:run{ cmd = pv.CMD.FAAL, settleMs = 0 }\n"
                                "assert(ok and n == 1, 'moves ' .. n)\n", strErr));
        QVERIFY(waitFor([&] { return vision.pending(32); }));
        vision.reply(32, 1, 0, { { 1, 500, -300, 200 } });
        QVERIFY(fx.engine.waitForDone(3000));
        Pose pose = fx.alignStage.commandedPose();
        QVERIFY(std::abs(pose.dX - 0.5) < 1e-9 && std::abs(pose.dY + 0.3) < 1e-9 && std::abs(pose.dThetaDeg - 0.2) < 1e-9);

        // 20261209 ZJH 循环: 视觉回 2 + 目标 → 走 → 发 3 → 复检收敛回 1 (不带件); 共走 1 次, 停在去移动的目标
        QVERIFY(fx.engine.start(QStringLiteral("faac"),
                                "local pv = require('pivot')\n"
                                "local st = pv.station{ beatMs = 0 }\n"
                                "local ok, n = st:run{ cmd = pv.CMD.FAAC, settleMs = 0 }\n"
                                "assert(ok and n == 1, 'moves ' .. n)\n", strErr));
        QVERIFY(waitFor([&] { return vision.pending(33); }));
        vision.reply(3, 2, 0, { { 1, 1000, 2000, -500 } });
        QVERIFY(waitFor([&] { return vision.pending(3) && fx.bank.getInt32(vision.hs(5)) == 1000; }));
        vision.reply(33, 1, 0, {});
        QVERIFY(fx.engine.waitForDone(3000));
        pose = fx.alignStage.commandedPose();
        QVERIFY(std::abs(pose.dX - 1.0) < 1e-9 && std::abs(pose.dY - 2.0) < 1e-9 && std::abs(pose.dThetaDeg + 0.5) < 1e-9);
    }

    void pivotNgTimeoutAndHeartbeat()
    {
        Fixture fx;
        FakeVision vision{ fx.bank, 100, 1000 };
        bool bFinishedOk = false;
        QString strFinishErr;
        connect(&fx.engine, &LuaEngine::scriptFinished, &fx.engine,
                [&](const QString&, bool b, const QString& e) { bFinishedOk = b; strFinishErr = e; }, Qt::DirectConnection);
        QString strErr;
        // 20261209 ZJH 回 3 NG 原因 8: run 返回 false, 说明带原因码文字; 结束清触发
        QVERIFY(fx.engine.start(QStringLiteral("ng"),
                                "local pv = require('pivot')\n"
                                "local ok, n, msg, ans = pv.station{ beatMs = 0 }:run{ cmd = 32 }\n"
                                "assert(not ok and msg:find('没有标定') and ans.reason == 8, msg)\n", strErr));
        QVERIFY(waitFor([&] { return vision.pending(32); }));
        vision.reply(32, 3, 8, {});
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));
        QCOMPARE(fx.bank.getInt32(vision.hs(0)), 0);
        // 20261209 ZJH 协议外的回复码
        QVERIFY(fx.engine.start(QStringLiteral("bad"),
                                "local pv = require('pivot')\n"
                                "local ok, n, msg = pv.station{ beatMs = 0 }:run{ cmd = 33 }\n"
                                "assert(not ok and msg:find('异常码'), msg)\n", strErr));
        QVERIFY(waitFor([&] { return vision.pending(33); }));
        vision.reply(33, 999, 0, {});
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));
        // 20261209 ZJH 超时: 视觉不回复, 超时后清掉触发 (不留一条没人要的请求)
        QVERIFY(fx.engine.start(QStringLiteral("timeout"),
                                "local pv = require('pivot')\n"
                                "local ok, n, msg = pv.station{ beatMs = 0 }:run{ cmd = 10, timeoutMs = 200 }\n"
                                "assert(not ok and msg:find('超时'), msg)\n", strErr));
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));
        QCOMPARE(fx.bank.getInt32(vision.hs(0)), 0);
        // 20261209 ZJH 心跳不翻转: 300ms 内报「心跳」, 不必等 5 秒回复超时
        QElapsedTimer timer;
        timer.start();
        QVERIFY(fx.engine.start(QStringLiteral("beat"),
                                "local pv = require('pivot')\n"
                                "local ok, n, msg = pv.station{ beatMs = 300 }:run{ cmd = 10, timeoutMs = 5000 }\n"
                                "assert(not ok and msg:find('心跳'), msg)\n", strErr));
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));
        QVERIFY2(timer.elapsed() < 2000, qPrintable(QString::number(timer.elapsed())));
        // 20261209 ZJH 心跳在翻: 视觉晚 600ms 才回复也不误报
        QVERIFY(fx.engine.start(QStringLiteral("beatOk"),
                                "local pv = require('pivot')\n"
                                "local ans, err = pv.station{ beatMs = 300 }:request(pv.CMD.FRST)\n"
                                "assert(ans and ans.code == 1, err)\n", strErr));
        QVERIFY(waitFor([&] { return vision.pending(1); }));
        for (int i = 0; i < 6; ++i) {  // 每 100ms 翻一次心跳
            fx.bank.setInt32(vision.hs(9), i % 2);
            QThread::msleep(100);
        }
        vision.reply(1, 1, 0, {});
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));
    }

    void pivotPickAndResultArea()
    {
        Fixture fx;
        FakeVision vision{ fx.bank, 200, 2000 };  // 工位 2 默认地址
        bool bFinishedOk = false;
        QString strFinishErr;
        connect(&fx.engine, &LuaEngine::scriptFinished, &fx.engine,
                [&](const QString&, bool b, const QString& e) { bFinishedOk = b; strFinishErr = e; }, Qt::DirectConnection);
        QString strErr;
        // 20261209 ZJH 一次全发: 38 → 2 件 + 3 个数据格 (数据区起点 = 2 + 4 × 最多件数 4 = 项 18)
        QVERIFY(fx.engine.start(QStringLiteral("all"),
                                "local pv = require('pivot')\n"
                                "local st = pv.station{ no = 2, stage = 'pick', maxPieces = 4, beatMs = 0 }\n"
                                "local a = assert(st:request(pv.CMD.FALP, { p1 = 2 }))\n"
                                "assert(a.n == 2 and a.nOk == 1 and #a.pieces == 2, 'n ' .. a.n)\n"
                                "assert(a.pieces[1].state == 1 and a.pieces[1].x == 12.5 and a.pieces[1].t == -90)\n"
                                "assert(a.pieces[2].state == 3)\n"
                                "assert(#a.data == 3 and a.data[2] == -0.25, 'data ' .. #a.data)\n", strErr));
        QVERIFY(waitFor([&] { return vision.pending(38); }));
        QCOMPARE(fx.bank.getInt32(vision.hs(2)), 2);  // 参数 1 = 爪号
        vision.reply(38, 1, 0, { { 1, 12500, 3000, -90000 }, { 3, 0, 0, 0 } }, { 1000, -250, 7 }, 4);
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));

        // 20261209 ZJH 逐件发: 38 只报件数, 再发 80 (参数 1 = 件号) 取每件
        QVERIFY(fx.engine.start(QStringLiteral("each"),
                                "local pv = require('pivot')\n"
                                "local st = pv.station{ no = 2, stage = 'pick', maxPieces = 4, beatMs = 0 }\n"
                                "local a = assert(st:request(pv.CMD.FALP))\n"
                                "assert(a.n == 2)\n"
                                "for k = 1, a.n do\n"
                                "  local one = assert(st:request(pv.CMD.FGET, { p1 = k }))\n"
                                "  SetFloat(9500 + 2 * k, one.pieces[1].x)\n"
                                "end\n", strErr));
        QVERIFY(waitFor([&] { return vision.pending(38); }));
        // 20261209 ZJH 逐件发拍照: 件数 2, 不带坐标
        fx.bank.setInt32(vision.res(0), 2);
        fx.bank.setInt32(vision.res(1), 2);
        vision.reply(38, 1, 0, {}, {}, 4, false);
        for (int k = 1; k <= 2; ++k) {
            QVERIFY(waitFor([&] { return vision.pending(80) && fx.bank.getInt32(vision.hs(2)) == k; }));
            vision.reply(80, 1, 0, { { 1, k * 1000, 0, 0 } }, {}, 4);
        }
        QVERIFY(fx.engine.waitForDone(3000));
        QVERIFY2(bFinishedOk, qPrintable(strFinishErr));
        QCOMPARE(fx.bank.getFloat(9502), 1.0f);
        QCOMPARE(fx.bank.getFloat(9504), 2.0f);
    }

    void pivotSingleWordAndId()
    {
        Fixture fx;
        QString strErr;
        // 20261209 ZJH 单字 + 小数位 2: 第 k 项 = 首地址 + k; 位置 ×100
        QVERIFY2(runSync(fx, "local pv = require('pivot')\n"
                             "local st = pv.station{ no = 3, double = false, dec = { 2, 2, 2 } }\n"
                             "assert(st.hs == 300 and st.res == 3000 and st.idAddr == 3500)\n"
                             "MovePoseBy(1.234, -4.56, 0.5)\n"
                             "st:send(pv.CMD.FINS, { p1 = 4 })\n"
                             "assert(not pcall(st.setItem, st, 300, 40000), 'single word overflow must error')\n"
                             "assert(not pcall(pv.station, { hs = 101 }), 'odd address must error')\n"
                             "st:writeId('AB12C')\n"
                             "assert(st:readId() == 'AB12C', st:readId())\n"
                             "local sw = pv.station{ no = 3, idSwap = true }\n"
                             "sw:writeId('XY')\n"
                             "SetInt32('D9600', GetInt16(3501))\n"
                             "assert(sw:readId() == 'XY')\n", strErr), qPrintable(strErr));
        QCOMPARE(fx.bank.getInt16(300), int16_t(1));      // 触发
        QCOMPARE(fx.bank.getInt16(301), int16_t(86));     // 指令码
        QCOMPARE(fx.bank.getInt16(302), int16_t(4));      // 参数 1
        QCOMPARE(fx.bank.getInt16(305), int16_t(123));    // X 1.234 → 123
        QCOMPARE(fx.bank.getInt16(306), int16_t(-456));   // Y
        QCOMPARE(fx.bank.getInt16(307), int16_t(50));     // θ
        QCOMPARE(fx.bank.getInt32(9600), int32_t('X' * 256 + 'Y'));  // 互换: 高字节是第 1 个字符
    }

    void allScriptsCompile()
    {
        // 20261209 ZJH 随附的所有脚本 (含 lib) 语法正确, 且不再引用已删除的旧握手库 handshake
        const QString strDir = QString::fromUtf8(ALIGNSIM_SCRIPTS_DIR);
        int nCount = 0;  // 检查过的脚本数
        for (const QString& strSub : { QString(), QStringLiteral("/lib") }) {
            const QDir dir(strDir + strSub);
            for (const QString& strName : dir.entryList({ QStringLiteral("*.lua") }, QDir::Files)) {
                QFile file(dir.filePath(strName));
                QVERIFY(file.open(QIODevice::ReadOnly));
                const QString strCode = QString::fromUtf8(file.readAll());
                QString strErr;
                QVERIFY2(LuaEngine::checkSyntax(strCode, strErr), qPrintable(strName + QStringLiteral(": ") + strErr));
                QVERIFY2(!strCode.contains(QStringLiteral("require(\"handshake\")"))
                             && !strCode.contains(QStringLiteral("require('handshake')")), qPrintable(strName));
                ++nCount;
            }
        }
        QVERIFY(nCount >= 15);  // 20261209 ZJH 至少检查到随附的标定 / 对位 / 拾取 / 枢视脚本 (现有 20 个)
    }

    void verifyIdealNoError()
    {
        // 20261025 ZJH 无误差 + 理想视觉: 随机来料偏差下残差应≈0, 合格率 100%, 报告含统计行
        Fixture fx;
        QString strErr;
        QVERIFY2(runSync(fx, "local v = require('verify')\n"
                             "local r = v.run{ kind = 'accuracy', count = 5, logEach = false }\n"
                             "assert(r.n == 5 and r.passRate == 100, 'passRate ' .. r.passRate)\n"
                             "SetFloat('D500', r.maxX) SetFloat('D502', r.maxT)\n", strErr, 20000), qPrintable(strErr));
        QVERIFY(fx.bank.getFloat(500) < 1e-3f);   // µm
        QVERIFY(fx.bank.getFloat(502) < 1e-6f);   // °
        QCOMPARE(fx.bank.getFloat(9016), 100.0f);  // 合格率寄存器 (20261209 ZJH 移到模拟器自用区 D9016)
        const QStringList lstFiles = QDir(fx.logDir.path()).entryList({ QStringLiteral("验证_*.csv") }, QDir::Files);
        QCOMPARE(lstFiles.size(), 1);
        QFile file(fx.logDir.path() + QLatin1Char('/') + lstFiles.first());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString strCsv = QString::fromUtf8(file.readAll());
        QVERIFY(strCsv.contains(QStringLiteral("3σ")));
        QVERIFY(strCsv.contains(QStringLiteral("合格率,100.0%")));
    }

    void verifyIdealWithError()
    {
        // 20261025 ZJH 开误差: 重复定位 σ=2µm + 间隙 3µm + 旋转中心偏差
        Fixture fx;
        StageErrorModel err;
        err.bEnabled = true;
        err.dRepeatUm = 2.0;
        err.dBacklashUm = 3.0;
        err.dRotCenterErrX = 0.5;
        err.dRotCenterErrY = 0.2;
        err.nSeed = 3;
        fx.alignStage.setErrorModel(err);
        QString strErr;
        // 20261025 ZJH 标定完美 (actual): 残差来自随机误差, σ>0 且最大值在合理范围
        QVERIFY2(runSync(fx, "local v = require('verify')\n"
                             "local r = v.run{ kind = 'repeat', count = 20, logEach = false, idealRotCenter = 'actual' }\n"
                             "SetFloat('D500', r.sigmaX) SetFloat('D502', r.maxX)\n", strErr, 20000), qPrintable(strErr));
        QVERIFY2(fx.bank.getFloat(500) > 0.1f, qPrintable(QString::number(fx.bank.getFloat(500))));
        QVERIFY2(fx.bank.getFloat(502) < 20.0f, qPrintable(QString::number(fx.bank.getFloat(502))));
        // 20261025 ZJH 只知道标称旋转中心且只允许 1 次移动: 转 1° 时旋转补偿带出平移误差
        // (R−I)·e ≈ θ·(−ey, ex) = 0.01745 × (−0.2, 0.5) mm ≈ (−3.5, 8.7) µm → Y 超出 ±5µm, 合格率应很低
        QVERIFY2(runSync(fx, "local v = require('verify')\n"
                             "local r = v.run{ kind = 'repeat', count = 5, logEach = false, idealRotCenter = 'nominal',\n"
                             "                 maxIter = 1, offset = { 0, 0, 1.0 } }\n"
                             "SetFloat('D504', r.passRate) SetFloat('D506', r.maxY)\n", strErr, 20000), qPrintable(strErr));
        QVERIFY2(fx.bank.getFloat(504) < 50.0f, qPrintable(QString::number(fx.bank.getFloat(504))));
        QVERIFY2(fx.bank.getFloat(506) > 5.0f, qPrintable(QString::number(fx.bank.getFloat(506))));
    }

    void motionTiming()
    {
        // 20261025 ZJH 速度 100mm/s 走 10mm + 整定 50ms → 至少约 150ms; 插补结束停在目标 (无随机误差)
        Fixture fx;
        StageErrorModel err;
        err.bEnabled = true;
        err.dSpeedMmPerS = 100.0;
        err.nSettleMs = 50;
        fx.alignStage.setErrorModel(err);
        QString strErr;
        QElapsedTimer timer;
        timer.start();
        QVERIFY2(runSync(fx, "MoveTo(10, 0, 0)", strErr), qPrintable(strErr));
        QVERIFY2(timer.elapsed() >= 140, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(std::abs(fx.alignStage.actualAxes().dA1 - 10.0) < 1e-12);
        // 20261025 ZJH 关闭速度后瞬间到位
        err.dSpeedMmPerS = 0.0;
        err.nSettleMs = 0;
        fx.alignStage.setErrorModel(err);
        timer.restart();
        QVERIFY2(runSync(fx, "MoveTo(0, 0, 0)", strErr), qPrintable(strErr));
        QVERIFY(timer.elapsed() < 100);
    }

    void requireMissingModule()
    {
        Fixture fx;
        QString strErr;
        QVERIFY(!runSync(fx, "require('no_such_module')", strErr));
        QVERIFY(strErr.contains("no_such_module"));
    }

    void errors()
    {
        Fixture fx;
        QString strErr;
        QVERIFY(!LuaEngine::checkSyntax("if then", strErr));
        QVERIFY(!strErr.isEmpty());
        QVERIFY(!runSync(fx, "SetInt16('X100', 1)", strErr));
        QVERIFY(strErr.contains("invalid register address"));
        QVERIFY(!runSync(fx, "SelectStage('foo')", strErr));
        QVERIFY(LuaEngine::functionNames().contains("MovePoseAbsInt32"));
    }
};

QTEST_MAIN(TestLua)
#include "test_lua.moc"
