// 20261129 ZJH 配置测试: 显示缩放迁移判断 (纯函数)、px/mm 物理像素标记与按需读回参数的读写
#include <QtTest>

#include "core/AppConfig.h"

#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <limits>

class TestConfig : public QObject
{
    Q_OBJECT
private slots:
    void dprAdviceOldConfigScaled()
    {
        // 20261129 ZJH 旧配置 + 150%: 提示, 不立即写标记, 建议值 = 旧值 × 1.5
        const AppConfig::DprMigrationAdvice a = AppConfig::dprMigrationAdvice(false, 1.5, 20.0, 1.5);
        QVERIFY(a.bPrompt);
        QVERIFY(!a.bMarkNow);
        QCOMPARE(a.dAlignNew, 30.0);
        QCOMPARE(a.dPickNew, 2.25);
        QCOMPARE(a.dAlignOld, 20.0);
        QCOMPARE(a.dPickOld, 1.5);
        // 20261129 ZJH 125% 与 200% 同样提示
        QVERIFY(AppConfig::dprMigrationAdvice(false, 1.25, 20.0, 1.5).bPrompt);
        QCOMPARE(AppConfig::dprMigrationAdvice(false, 2.0, 12.5, 3.0).dAlignNew, 25.0);
        // 20261129 ZJH 缩放 < 100% (少见, 但 DPR ≠ 1) 也提示
        QVERIFY(AppConfig::dprMigrationAdvice(false, 0.75, 20.0, 1.5).bPrompt);
    }

    void dprAdviceNoPrompt()
    {
        // 20261129 ZJH 100%: 不提示, 直接写标记
        const AppConfig::DprMigrationAdvice a = AppConfig::dprMigrationAdvice(false, 1.0, 20.0, 1.5);
        QVERIFY(!a.bPrompt);
        QVERIFY(a.bMarkNow);
        QVERIFY(AppConfig::dprMigrationAdvice(false, 1.0000001, 20.0, 1.5).bMarkNow);
        // 20261129 ZJH 已有标记: 什么都不做 (不论缩放)
        for (double dDpr : { 1.0, 1.25, 1.5, 2.0 }) {
            const AppConfig::DprMigrationAdvice b = AppConfig::dprMigrationAdvice(true, dDpr, 20.0, 1.5);
            QVERIFY(!b.bPrompt);
            QVERIFY(!b.bMarkNow);
        }
        // 20261129 ZJH DPR 读不到 (0 / 负 / NaN / inf): 不提示也不写标记, 下次再判
        for (double dDpr : { 0.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() }) {
            const AppConfig::DprMigrationAdvice c = AppConfig::dprMigrationAdvice(false, dDpr, 20.0, 1.5);
            QVERIFY(!c.bPrompt);
            QVERIFY(!c.bMarkNow);
        }
    }

    void dprText()
    {
        // 20261129 ZJH 提示正文: 缩放百分比、倍数、两项旧值与建议值 (去掉末尾 0)
        const QString str = AppConfig::dprMigrationText(AppConfig::dprMigrationAdvice(false, 1.5, 20.0, 1.5));
        QVERIFY2(str.contains(QStringLiteral("150%")), qPrintable(str));
        QVERIFY2(str.contains(QStringLiteral("对位 px/mm：20 → 建议改为 30")), qPrintable(str));
        QVERIFY2(str.contains(QStringLiteral("拾取 px/mm：1.5 → 建议改为 2.25")), qPrintable(str));
        QVERIFY2(str.contains(QStringLiteral("旧值 × 1.5")), qPrintable(str));
        QVERIFY2(str.contains(QStringLiteral("不会自动修改")), qPrintable(str));
        const QString str2 = AppConfig::dprMigrationText(AppConfig::dprMigrationAdvice(false, 1.25, 17.333, 1.5));
        QVERIFY2(str2.contains(QStringLiteral("125%")), qPrintable(str2));
        QVERIFY2(str2.contains(QStringLiteral("17.333 → 建议改为 21.666")), qPrintable(str2));  // 21.66625 → 3 位小数
        QVERIFY2(str2.contains(QStringLiteral("1.5 → 建议改为 1.875")), qPrintable(str2));
    }

    void markerPersistence()
    {
        // 20261129 ZJH 旧版配置 (没有 pxPerMmPhysical 键) 读出为 false; 保存后再读为保存值
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString strPath = dir.filePath(QStringLiteral("app_config.json"));
        {
            QFile f(strPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(R"({"alignDisplay":{"fixedScale":true,"pxPerMm":20},"ui":{"viewYDown":false}})");
        }
        AppSettings s;
        s.bPxPerMmPhysical = true;  // 读取应覆盖成 false (旧配置)
        QString strErr;
        QVERIFY2(AppConfig::load(strPath, s, strErr), qPrintable(strErr));
        QVERIFY(!s.bPxPerMmPhysical);
        QCOMPARE(s.alignDisplay.dPxPerMm, 20.0);  // 不自动改值

        s.bPxPerMmPhysical = true;
        QVERIFY2(AppConfig::save(strPath, s, strErr), qPrintable(strErr));
        AppSettings s2;
        QVERIFY2(AppConfig::load(strPath, s2, strErr), qPrintable(strErr));
        QVERIFY(s2.bPxPerMmPhysical);
        QCOMPARE(s2.alignDisplay.dPxPerMm, 20.0);
    }

    void readBackPersistence()
    {
        // 20261129 ZJH 按需读回参数: 缺省 = handshake 默认; 保存/读取往返
        QTemporaryDir dir;
        const QString strPath = dir.filePath(QStringLiteral("c.json"));
        AppSettings s;
        QCOMPARE(s.clientReadBack.nTrigAddr, 100);
        QCOMPARE(s.clientReadBack.nReplyAddr, 150);
        QCOMPARE(s.clientReadBack.nReplyCount, 10);
        QCOMPARE(s.clientReadBack.nAnsTrigAddr, 150);
        QCOMPARE(s.clientReadBack.nIntervalMs, 10);
        QCOMPARE(s.clientReadBack.nTimeoutMs, 30000);
        s.clientReadBack.nTrigAddr = 200;
        s.clientReadBack.nReplyAddr = 250;
        s.clientReadBack.nAnsTrigAddr = 252;
        s.clientReadBack.nTimeoutMs = 5000;
        QString strErr;
        QVERIFY(AppConfig::save(strPath, s, strErr));
        AppSettings s2;
        QVERIFY(AppConfig::load(strPath, s2, strErr));
        QCOMPARE(s2.clientReadBack.nTrigAddr, 200);
        QCOMPARE(s2.clientReadBack.nReplyAddr, 250);
        QCOMPARE(s2.clientReadBack.nAnsTrigAddr, 252);
        QCOMPARE(s2.clientReadBack.nTimeoutMs, 5000);
        QCOMPARE(s2.clientReadBack.nIntervalMs, 10);
    }
};

QTEST_GUILESS_MAIN(TestConfig)
#include "test_config.moc"
