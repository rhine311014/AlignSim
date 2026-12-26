// 20261024 ZJH 场景单元测试: 对位残差 (单/多 Mark)、来料偏差、拾取命中与误差、产品跟随、随机摆放
#include <QtTest>

#include "core/AppConfig.h"
#include "motion/Stage.h"
#include "sim/AlignScene.h"
#include "sim/PickScene.h"

#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <functional>

class TestScenes : public QObject
{
    Q_OBJECT
private slots:
    void align_singleMarkResidual()
    {
        Stage stage(QStringLiteral("align"));  // XYD, 旋转中心 (0,0)
        AlignScene scene(&stage);
        scene.setCameras({ AlignCamera{ QStringLiteral("相机1"), 0, 0, 20, 15 } });
        scene.setMarks({ MarkPair{ QStringLiteral("M1"), 0, 0, 0, 0, 0, 0, 0 } });
        scene.setObjectOffset(Pose{ 1.0, -0.5, 0.3 });
        AlignResidual res = scene.residual();
        QVERIFY(res.bValid);
        QVERIFY(std::abs(res.dX - 1.0) < 1e-9);
        QVERIFY(std::abs(res.dThetaDeg - 0.3) < 1e-9);
        // 20261024 ZJH 纯平移偏差: 平台反向平移即归零
        scene.setObjectOffset(Pose{ 1.0, -0.5, 0.0 });
        stage.movePoseAbs(Pose{ -1.0, 0.5, 0.0 });
        res = scene.residual();
        QVERIFY(std::abs(res.dX) < 1e-9);
        QVERIFY(std::abs(res.dY) < 1e-9);
        // 20261024 ZJH 纯旋转偏差且 Mark 在旋转中心: 平台反向旋转即归零
        // (Mark 不在旋转中心时, 旋转补偿会带出平移, 见 align_rotCenterOffset)
        scene.setObjectOffset(Pose{ 0.0, 0.0, 0.3 });
        stage.movePoseAbs(Pose{ 0.0, 0.0, -0.3 });
        res = scene.residual();
        QVERIFY(std::abs(res.dX) < 1e-9);
        QVERIFY(std::abs(res.dThetaDeg) < 1e-9);
    }

    void align_multiMarkRotation()
    {
        Stage stage(QStringLiteral("align"));
        AlignScene scene(&stage);
        scene.applyPresetDualCamera();  // 两个目标 Mark 质心在 (0,0) 与旋转中心重合; 对象名义位置错开在目标上方 (20261105 ZJH)
        QCOMPARE(static_cast<int>(scene.cameras().size()), 2);
        const double dApart = scene.marks()[1].dObjectY - scene.marks()[1].dTargetY;  // 20261105 ZJH 预设里对象相对目标的名义错开量
        QVERIFY(dApart > 0.0);
        scene.setObjectOffset(Pose{ 0.0, 0.0, 0.5 });
        AlignResidual res = scene.residual();
        QVERIFY(std::abs(res.dThetaDeg - 0.5) < 1e-9);
        QVERIFY(std::abs(res.dX) < 1e-9);
        QCOMPARE(static_cast<int>(res.vecMarkDelta.size()), 2);
        // 20261024 ZJH 单个 Mark 的位置差: 右侧 Mark 绕对象质心转 0.5° → Δy ≈ 100·sin(0.5°)
        // 20261105 ZJH 预设对象改成错开在目标上方 → 再加上名义错开量
        QVERIFY(std::abs(res.vecMarkDelta[1].y() - (dApart + 100.0 * std::sin(0.5 * 3.14159265358979323846 / 180.0))) < 1e-9);
        stage.movePoseRel(Pose{ 0.0, 0.0, -0.5 });
        res = scene.residual();
        QVERIFY(std::abs(res.dThetaDeg) < 1e-9);
    }

    void align_rotCenterOffset()
    {
        // 20261024 ZJH 旋转中心不在 Mark 质心: 只转不平移会产生平移残差 (真实平台的典型现象)
        Stage stage(QStringLiteral("align"));
        StageGeometry geo;
        geo.dRotCenterX = 0.0;
        geo.dRotCenterY = -50.0;
        stage.setGeometry(geo);
        AlignScene scene(&stage);
        scene.applyPresetDualCamera();
        stage.movePoseAbs(Pose{ 0.0, 0.0, 1.0 });
        const AlignResidual res = scene.residual();
        QVERIFY(std::abs(res.dThetaDeg - 1.0) < 1e-9);
        QVERIFY(std::abs(res.dX) > 0.5);  // 质心绕 (0,-50) 转 1° → Δx ≈ -0.87mm
    }

    void pick_hitAndFollow()
    {
        Stage head(QStringLiteral("pick"));  // XYD, 旋转中心 (0,0) → 吸嘴世界坐标 = 平移量
        PickScene scene(&head);
        PickSceneConfig cfg;
        cfg.nCount = 2;
        scene.setConfig(cfg);
        scene.spawnProducts(2, 7);
        QVERIFY(scene.setProductPose(0, Pose{ 100.0, 100.0, 30.0 }));
        QVERIFY(scene.setProductFlipped(0, false));
        QVERIFY(scene.setProductPose(1, Pose{ 400.0, 300.0, 0.0 }));
        head.movePoseAbs(Pose{ 101.0, 100.0, 31.0 });
        const PickResult res = scene.pick();
        QVERIFY(res.bHit);
        QCOMPARE(res.nProductId, 1);
        QVERIFY(std::abs(res.dX - 1.0) < 1e-9);
        QVERIFY(std::abs(res.dThetaDeg - 1.0) < 1e-9);
        QVERIFY(res.bInTolerance);
        QVERIFY(scene.isHolding());
        // 20261024 ZJH 吸着后再吸 → 不命中
        QVERIFY(!scene.pick().bHit);
        // 20261024 ZJH 拾取头平移 50mm, 产品跟着走, 相对关系不变
        head.movePoseRel(Pose{ 50.0, 0.0, 0.0 });
        std::vector<Product> vecProd = scene.products();
        QVERIFY(std::abs(vecProd[0].pose.dX - 150.0) < 1e-9);
        QVERIFY(std::abs(vecProd[0].pose.dThetaDeg - 30.0) < 1e-9);
        // 20261024 ZJH 拾取头转 10°, 产品绕吸嘴转
        head.movePoseRel(Pose{ 0.0, 0.0, 10.0 });
        vecProd = scene.products();
        QVERIFY(std::abs(vecProd[0].pose.dThetaDeg - 40.0) < 1e-9);
        QVERIFY(scene.place());
        QVERIFY(!scene.isHolding());
        QVERIFY(!scene.place());
        const PickStats stats = scene.stats();
        QCOMPARE(stats.nAttempts, 2);
        QCOMPARE(stats.nHits, 1);
        QVERIFY(std::abs(stats.dMaxDist - 1.0) < 1e-9);
    }

    void pick_missAndTolerance()
    {
        Stage head(QStringLiteral("pick"));
        PickScene scene(&head);
        scene.spawnProducts(1, 1);
        scene.setProductPose(0, Pose{ 200.0, 200.0, 0.0 });
        head.movePoseAbs(Pose{ 10.0, 10.0, 0.0 });
        QVERIFY(!scene.pick().bHit);  // 远离产品
        // 20261024 ZJH 落在产品轮廓内但偏离中心 20mm → 命中但超容差
        head.movePoseAbs(Pose{ 220.0, 200.0, 0.0 });
        const PickResult res = scene.pick();
        QVERIFY(res.bHit);
        QVERIFY(!res.bInTolerance);
    }

    void pick_spawnInsideField()
    {
        Stage head(QStringLiteral("pick"));
        PickScene scene(&head);
        PickSceneConfig cfg;
        cfg.nCount = 6;
        scene.setConfig(cfg);
        scene.spawnProducts(-1, 42);
        const std::vector<Product> vecProd = scene.products();
        QCOMPARE(static_cast<int>(vecProd.size()), 6);
        for (const Product& prod : vecProd) {
            QVERIFY(prod.pose.dX > 0 && prod.pose.dX < cfg.dFieldW);
            QVERIFY(prod.pose.dY > 0 && prod.pose.dY < cfg.dFieldH);
        }
        // 20261024 ZJH 相同种子可复现
        scene.spawnProducts(-1, 42);
        QCOMPARE(scene.products()[3].pose.dX, vecProd[3].pose.dX);
    }

    void align_screenOffsetPx()
    {
        Stage stage(QStringLiteral("align"));
        AlignScene scene(&stage);  // 默认单相机 (0,0)
        // 20261105 ZJH 本例只测世界 → 屏幕的换算: 显式摆 Mark1 目标 / 对象都在 (-20,0), 不依赖预设里对象错开多少
        scene.setMarks({ MarkPair{ QStringLiteral("Mark1"), 0, -20.0, 0.0, 0.0, -20.0, 0.0, 0.0 } });
        QPointF ptPx;
        QVERIFY(!scene.objectMarkScreenOffset(0, ptPx));  // 未开固定比例 → 无效
        AlignDisplay disp;
        disp.bFixedScale = true;
        disp.dPxPerMm = 10.0;
        scene.setDisplay(disp);
        QVERIFY(scene.objectMarkScreenOffset(0, ptPx));
        QCOMPARE(ptPx, QPointF(-200.0, 0.0));
        // 20261025 ZJH 平台 Y+1mm: Y 朝上显示时屏幕向上 10px (屏幕 Y 减小)
        stage.movePoseAbs(Pose{ 0.0, 1.0, 0.0 });
        QVERIFY(scene.objectMarkScreenOffset(0, ptPx));
        QVERIFY(std::abs(ptPx.y() + 10.0) < 1e-9);
        disp.bYDown = true;
        scene.setDisplay(disp);
        QVERIFY(scene.objectMarkScreenOffset(0, ptPx));
        QVERIFY(std::abs(ptPx.y() - 10.0) < 1e-9);
        QVERIFY(!scene.objectMarkScreenOffset(5, ptPx));  // 越界
    }

    void pick_calibMark()
    {
        Stage head(QStringLiteral("pick"));
        PickScene scene(&head);  // 视野 600x400, 中心 (300,200)
        PickDisplay disp;
        disp.dCalibOffsetX = 20.0;
        disp.bFixedScale = true;
        disp.dPxPerMm = 1.5;
        scene.setDisplay(disp);
        head.movePoseAbs(Pose{ 100.0, 50.0, 0.0 });
        Pose poseMark = scene.calibMarkPose();
        QVERIFY(std::abs(poseMark.dX - 120.0) < 1e-9);
        QPointF ptPx;
        QVERIFY(scene.calibMarkScreenOffset(ptPx));
        QVERIFY(std::abs(ptPx.x() + 270.0) < 1e-9);  // (120-300)*1.5
        QVERIFY(std::abs(ptPx.y() - 225.0) < 1e-9);  // -(50-200)*1.5
        // 20261025 ZJH 拾取头转 90°: 偏移跟着转, Mark 到 (100, 70)
        head.movePoseAbs(Pose{ 100.0, 50.0, 90.0 });
        poseMark = scene.calibMarkPose();
        QVERIFY(std::abs(poseMark.dX - 100.0) < 1e-9);
        QVERIFY(std::abs(poseMark.dY - 70.0) < 1e-9);
        // 20261026 ZJH moveCalibMarkToFieldCenter: 标定 Mark 正好落在视野中心 (300, 200)
        scene.moveCalibMarkToFieldCenter();
        poseMark = scene.calibMarkPose();
        QVERIFY(std::abs(poseMark.dX - 300.0) < 1e-9);
        QVERIFY(std::abs(poseMark.dY - 200.0) < 1e-9);
    }

    void pick_uvwHead()
    {
        // 20261024 ZJH UVW 拾取头: 用位姿接口移动 (纯平移, 不依赖正解迭代精度)
        Stage head(QStringLiteral("pick"));
        StageGeometry geo;
        geo.eType = StageType::UVW;
        head.setGeometry(geo);
        PickScene scene(&head);
        scene.spawnProducts(1, 3);
        scene.setProductPose(0, Pose{ 50.0, 60.0, 0.0 });
        head.movePoseAbs(Pose{ 50.5, 60.0, 0.0 });
        const PickResult res = scene.pick();
        QVERIFY(res.bHit);
        QVERIFY( std::abs(res.dX - 0.5) < 1e-6);
    }

    void pick_flippedProduct()
    {
        // 20261026 ZJH 反面产品: 随机摆放包含正反, 手动切换反面后拾取判为不合格并计入 nFlippedPicked
        Stage head(QStringLiteral("pick"));
        PickScene scene(&head);
        PickSceneConfig cfg;
        cfg.nCount = 4;
        cfg.bRandomFlip = true;
        scene.setConfig(cfg);
        scene.spawnProducts(4, 11);
        int nFront = 0, nBack = 0;
        for (const Product& p : scene.products()) {
            if (p.bFlipped) ++nBack; else ++nFront;
        }
        QVERIFY(nFront > 0 && nBack > 0);
        // 把第 0 个设为反面并精确对准拾取 → 命中但因反面判为 NG
        QVERIFY(scene.setProductPose(0, Pose{ 100.0, 100.0, 0.0 }));
        QVERIFY(scene.setProductFlipped(0, true));
        head.movePoseAbs(Pose{ 100.0, 100.0, 0.0 });
        const PickResult res = scene.pick();
        QVERIFY(res.bHit);
        QVERIFY(res.bFlipped);
        QVERIFY(!res.bInTolerance);
        QCOMPARE(scene.stats().nFlippedPicked, 1);
    }

    void pick_dualGripperSequential()
    {
        // 20261026 ZJH 双爪先后拾取测试: 1号爪(-30,0) 先抓产品 1, 再移 2号爪(+30,0) 抓产品 2 (产品 1 跟随平移+旋转), 最后一起放下
        Stage head(QStringLiteral("pick"));
        PickScene scene(&head);
        PickSceneConfig cfg;
        cfg.nCount = 2;
        cfg.bDualGripper = true;
        cfg.dNozzle1OffX = -30.0;
        cfg.dNozzle1OffY = 0.0;
        cfg.dNozzle2OffX = 30.0;
        cfg.dNozzle2OffY = 0.0;
        scene.setConfig(cfg);
        QCOMPARE(scene.nozzleCount(), 2);
        scene.spawnProducts(2, 5);
        QVERIFY(scene.setProductPose(0, Pose{ 120.0, 150.0, 0.0 }));
        QVERIFY(scene.setProductFlipped(0, false));
        QVERIFY(scene.setProductPose(1, Pose{ 320.0, 250.0, 90.0 }));
        QVERIFY(scene.setProductFlipped(1, false));

        // 1. 移动拾取头使 1号爪对准产品 1 (120, 150, 0°)
        head.movePoseAbs(scene.headPoseForNozzleTarget(1, Pose{ 120.0, 150.0, 0.0 }));
        const Pose poseN1 = scene.nozzlePose(1);
        QVERIFY(std::abs(poseN1.dX - 120.0) < 1e-9);
        QVERIFY(std::abs(poseN1.dY - 150.0) < 1e-9);
        const PickResult r1 = scene.pick(1);
        QVERIFY(r1.bHit);
        QCOMPARE(r1.nNozzle, 1);
        QCOMPARE(r1.nProductId, 1);
        QVERIFY(scene.isHolding(1));
        QVERIFY(!scene.isHolding(2));
        QVERIFY(scene.isHolding(0));

        // 2. 移动拾取头使 2号爪对准产品 2 (320, 250, 90°), 验证 1号爪上的产品 1 跟随旋转中心同步旋转和平移
        head.movePoseAbs(scene.headPoseForNozzleTarget(2, Pose{ 320.0, 250.0, 90.0 }));
        const Pose poseN2 = scene.nozzlePose(2);
        QVERIFY(std::abs(poseN2.dX - 320.0) < 1e-9);
        QVERIFY(std::abs(poseN2.dY - 250.0) < 1e-9);
        QVERIFY(std::abs(poseN2.dThetaDeg - 90.0) < 1e-9);
        const PickResult r2 = scene.pick(2);
        QVERIFY(r2.bHit);
        QCOMPARE(r2.nNozzle, 2);
        QCOMPARE(r2.nProductId, 2);
        QVERIFY(scene.isHolding(1));
        QVERIFY(scene.isHolding(2));

        // 3. 移到放料位 (650, 200, 0°) 并一次性放下两个产品
        head.movePoseAbs(Pose{ 650.0, 200.0, 0.0 });
        const std::vector<Product> vecBeforePlace = scene.products();
        // 此时 θ=0, 1号爪在 (620, 200), 2号爪在 (680, 200)
        QVERIFY(std::abs(vecBeforePlace[0].pose.dX - 620.0) < 1e-9);
        QVERIFY(std::abs(vecBeforePlace[0].pose.dY - 200.0) < 1e-9);
        QVERIFY(std::abs(vecBeforePlace[1].pose.dX - 680.0) < 1e-9);
        QVERIFY(std::abs(vecBeforePlace[1].pose.dY - 200.0) < 1e-9);
        QVERIFY(scene.place(0));
        QVERIFY(!scene.isHolding(0));
        QVERIFY(!scene.isHolding(1));
        QVERIFY(!scene.isHolding(2));
    }

    // 20261105 ZJH 用户 11-05「初始状态不要让他重合在一起，不然都不好做模板」: 四个预设平台原点、无来料偏差时
    // 每对目标与对象都错开 视野短边/3, 且目标、对象都落在自己相机的视野里 (对象中心离视野边至少 视野短边/6)
    void align_presetsApartAndInView()
    {
        Stage stage(QStringLiteral("align"));
        AlignScene scene(&stage);
        // 20261105 ZJH 四个预设逐个摆
        const std::vector<std::function<void()>> vecPresets = {
            [&] { scene.applyPresetSingleCamera(); }, [&] { scene.applyPresetDualCamera(); },
            [&] { scene.applyPresetTripleCamera(); }, [&] { scene.applyPresetQuadCamera(); } };
        for (std::size_t p = 0; p < vecPresets.size(); ++p) {
            vecPresets[p]();
            const std::vector<AlignCamera> vecCams = scene.cameras();
            const std::vector<MarkPair> vecMarks = scene.marks();
            const AlignResidual res = scene.residual();
            QVERIFY(res.bValid);
            QCOMPARE(res.vecMarkDelta.size(), vecMarks.size());
            for (std::size_t i = 0; i < vecMarks.size(); ++i) {  // 逐对 Mark 查
                const MarkPair& m = vecMarks[i];
                QVERIFY(m.nCamera >= 0 && m.nCamera < static_cast<int>(vecCams.size()));
                const AlignCamera& cam = vecCams[static_cast<std::size_t>(m.nCamera)];
                const double dShort = std::min(cam.dFovW, cam.dFovH);  // 视野短边
                // 20261105 ZJH 初始真值残差 = 对象名义位置 − 目标 = (0, 短边/3): 两者分开
                QVERIFY2(std::abs(res.vecMarkDelta[i].x()) < 1e-9, qPrintable(QStringLiteral("预设 %1 %2").arg(p).arg(m.strName)));
                QVERIFY2(std::abs(res.vecMarkDelta[i].y() - dShort / 3.0) < 1e-9, qPrintable(QStringLiteral("预设 %1 %2").arg(p).arg(m.strName)));
                // 20261105 ZJH 目标与对象中心都在视野里, 且离视野边至少 短边/6
                auto inView = [&](double dX, double dY) {
                    return std::abs(dX - cam.dCenterX) <= cam.dFovW / 2.0 - dShort / 6.0 + 1e-9
                        && std::abs(dY - cam.dCenterY) <= cam.dFovH / 2.0 - dShort / 6.0 + 1e-9;
                };
                QVERIFY2(inView(m.dTargetX, m.dTargetY), qPrintable(QStringLiteral("预设 %1 %2 目标出视野").arg(p).arg(m.strName)));
                QVERIFY2(inView(m.dObjectX, m.dObjectY), qPrintable(QStringLiteral("预设 %1 %2 对象出视野").arg(p).arg(m.strName)));
            }
        }
    }

    // 20261105 ZJH 画多大: 该对单独尺寸 > 目标 / 对象各自尺寸 > 全局尺寸
    void align_markDrawSizePrecedence()
    {
        MarkStyle style;
        style.dSize = 4.0;
        MarkPair mark;
        // 20261105 ZJH 都没设: 跟全局
        QCOMPARE(markDrawSize(mark, style, true), 4.0);
        QCOMPARE(markDrawSize(mark, style, false), 4.0);
        // 20261105 ZJH 目标 / 对象各自设了: 框套块 (目标 10、对象 3)
        style.dTargetSize = 10.0;
        style.dObjectSize = 3.0;
        QCOMPARE(markDrawSize(mark, style, true), 10.0);
        QCOMPARE(markDrawSize(mark, style, false), 3.0);
        // 20261105 ZJH 该对单独尺寸 > 0: 目标对象都用它
        mark.dSize = 6.0;
        QCOMPARE(markDrawSize(mark, style, true), 6.0);
        QCOMPARE(markDrawSize(mark, style, false), 6.0);
    }

    // 20261105 ZJH 配置读写: 新图形与目标 / 对象尺寸存得进读得回; 老配置 (没有尺寸键) 读成 0 = 跟全局; 越界图形号取默认
    void appConfig_markStyleRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString strPath = dir.filePath(QStringLiteral("app_config.json"));
        AppSettings out;
        out.markStyle.eTargetShape = MarkShape::HollowRect;
        out.markStyle.eObjectShape = MarkShape::Rect;
        out.markStyle.dTargetSize = 10.0;
        out.markStyle.dObjectSize = 3.0;
        out.alignDisplay.nCalibShape = static_cast<int>(MarkShape::Ring);
        QString strErr;
        QVERIFY2(AppConfig::save(strPath, out, strErr), qPrintable(strErr));
        AppSettings in;
        QVERIFY2(AppConfig::load(strPath, in, strErr), qPrintable(strErr));
        QCOMPARE(static_cast<int>(in.markStyle.eTargetShape), static_cast<int>(MarkShape::HollowRect));
        QCOMPARE(static_cast<int>(in.markStyle.eObjectShape), static_cast<int>(MarkShape::Rect));
        QCOMPARE(in.markStyle.dTargetSize, 10.0);
        QCOMPARE(in.markStyle.dObjectSize, 3.0);
        QCOMPARE(in.alignDisplay.nCalibShape, static_cast<int>(MarkShape::Ring));
        // 20261105 ZJH 老配置: style 里没有 targetSize / objectSize, 图形号 7 越界
        QFile file(strPath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(R"({"alignScene":{"style":{"targetShape":7,"objectShape":2,"size":5.0,"lineWidth":0.4}}})");
        file.close();
        AppSettings old;
        QVERIFY2(AppConfig::load(strPath, old, strErr), qPrintable(strErr));
        QCOMPARE(old.markStyle.dTargetSize, 0.0);
        QCOMPARE(old.markStyle.dObjectSize, 0.0);
        QCOMPARE(static_cast<int>(old.markStyle.eTargetShape), static_cast<int>(MarkStyle().eTargetShape));  // 越界 → 默认
        QCOMPARE(static_cast<int>(old.markStyle.eObjectShape), static_cast<int>(MarkShape::LCorner));
        QCOMPARE(old.markStyle.dSize, 5.0);
    }

    // 20261213 ZJH 测试产品: 默认尺寸、平台原点、无偏差 → 角点 (±17.5, ±25) 按点号 1 左上 2 右上 3 左下 4 右下, 孔心 (0,−20), 残差 0
    void align_testProductDefaultGeometry()
    {
        Stage stage(QStringLiteral("align"));
        AlignScene scene(&stage);
        scene.applyPresetTestProduct();
        const TestProduct prod = scene.product();
        QVERIFY(prod.bEnabled);
        QCOMPARE(scene.cameras().size(), std::size_t(1));
        QCOMPARE(scene.cameras()[0].dFovW, 160.0);
        QCOMPARE(scene.cameras()[0].dFovH, 120.0);
        QVERIFY(!scene.marks().empty());  // 原有 Mark 对保留
        const QPointF arrExpect[4] = { { -17.5, 25 }, { 17.5, 25 }, { -17.5, -25 }, { 17.5, -25 } };
        for (bool bTarget : { true, false }) {  // 目标和对象重合
            const std::vector<QPointF> vecCorners = scene.productCorners(bTarget);
            QCOMPARE(vecCorners.size(), std::size_t(4));
            for (int i = 0; i < 4; ++i) {  // 逐角比
                QVERIFY2(std::hypot(vecCorners[i].x() - arrExpect[i].x(), vecCorners[i].y() - arrExpect[i].y()) < 1e-9,
                         qPrintable(QStringLiteral("角%1 目标=%2").arg(i + 1).arg(bTarget)));
            }
            const QPointF ptHole = scene.productHoleCenter(bTarget);
            QVERIFY(std::abs(ptHole.x()) < 1e-9 && std::abs(ptHole.y() + 20.0) < 1e-9);
        }
        const AlignResidual res = scene.residual();
        QVERIFY(res.bValid);
        QVERIFY(std::abs(res.dX) < 1e-12 && std::abs(res.dY) < 1e-12 && std::abs(res.dThetaDeg) < 1e-12);
        QCOMPARE(res.vecMarkDelta.size(), std::size_t(5));  // 4 角 + 孔
        for (const QPointF& pt : res.vecMarkDelta) {
            QVERIFY(std::hypot(pt.x(), pt.y()) < 1e-9);
        }
        // 20261213 ZJH 无孔: 每点差只有 4 角
        TestProduct noHole = prod;
        noHole.dHoleDia = 0.0;
        scene.setProduct(noHole);
        QCOMPARE(scene.residual().vecMarkDelta.size(), std::size_t(4));
        // 20261213 ZJH 世界 Y 朝下显示: 局部 Y 翻转, 屏幕上仍是 1 左上、孔在下 → 世界坐标 角1 (−17.5,−25)、孔 (0,+20)
        AlignDisplay disp = scene.display();
        disp.bYDown = true;
        scene.setDisplay(disp);
        scene.setProduct(prod);
        QVERIFY(std::hypot(scene.productCorners(true)[0].x() + 17.5, scene.productCorners(true)[0].y() + 25.0) < 1e-9);
        QVERIFY(std::abs(scene.productHoleCenter(true).y() - 20.0) < 1e-9);
    }

    // 20261213 ZJH 测试产品: 来料偏差 (绕对象产品中心) + 平台移动 → 对象中心 / 角点 / 孔心是刚体变换, 残差 = 预期
    void align_testProductRigidMotion()
    {
        Stage stage(QStringLiteral("align"));  // XYD, 旋转中心 (0,0)
        AlignScene scene(&stage);
        scene.applyPresetTestProduct();
        TestProduct prod = scene.product();
        prod.dObjectX = 5.0;   // 对象原点不在旋转中心, 旋转会带出平移
        prod.dObjectY = -3.0;
        prod.dObjectAngle = 10.0;
        prod.dTargetX = 1.0;
        prod.dTargetY = 2.0;
        prod.dTargetAngle = 4.0;
        scene.setProduct(prod);
        const Pose offset{ 1.5, -0.7, 0.8 };      // 来料偏差
        const Pose stagePose{ -2.0, 1.0, -1.3 };  // 平台位姿
        scene.setObjectOffset(offset);
        stage.movePoseAbs(stagePose);
        // 20261213 ZJH 期望: 对象中心 = 平台(中心原点 + 来料平移), 角度 = 原点角 + 来料角 + 平台角
        const QPointF ptCenterHome(prod.dObjectX + offset.dX, prod.dObjectY + offset.dY);
        const QPointF ptCenterExp = applyPose(stagePose, QPointF(0, 0), ptCenterHome);
        const double dAngleExp = prod.dObjectAngle + offset.dThetaDeg + stagePose.dThetaDeg;
        const MarkWorldPose obj = scene.objectProductWorld();
        QVERIFY(std::hypot(obj.ptPos.x() - ptCenterExp.x(), obj.ptPos.y() - ptCenterExp.y()) < 1e-9);
        QVERIFY(std::abs(obj.dAngleDeg - dAngleExp) < 1e-9);
        // 20261213 ZJH 角点 / 孔心 = 中心 + R(角度)·局部点
        auto expectPoint = [&](const QPointF& ptLocal) {
            return applyPose(Pose{ ptCenterExp.x(), ptCenterExp.y(), dAngleExp }, QPointF(0, 0), ptLocal);
        };
        const std::vector<QPointF> vecCorners = scene.productCorners(false);
        for (int i = 0; i < 4; ++i) {  // 逐角比
            const QPointF ptExp = expectPoint(productLocalCorner(prod, i + 1));
            QVERIFY2(std::hypot(vecCorners[i].x() - ptExp.x(), vecCorners[i].y() - ptExp.y()) < 1e-9, qPrintable(QString::number(i + 1)));
        }
        const QPointF ptHoleExp = expectPoint(QPointF(prod.dHoleX, prod.dHoleY));
        const QPointF ptHole = scene.productHoleCenter(false);
        QVERIFY(std::hypot(ptHole.x() - ptHoleExp.x(), ptHole.y() - ptHoleExp.y()) < 1e-9);
        // 20261213 ZJH 残差 = 对象 − 目标 (中心差 + 角度差), 每点差 = 角点差 / 孔心差
        const AlignResidual res = scene.residual();
        QVERIFY(std::abs(res.dX - (ptCenterExp.x() - prod.dTargetX)) < 1e-9);
        QVERIFY(std::abs(res.dY - (ptCenterExp.y() - prod.dTargetY)) < 1e-9);
        QVERIFY(std::abs(res.dThetaDeg - (dAngleExp - prod.dTargetAngle)) < 1e-9);
        const std::vector<QPointF> vecTgt = scene.productCorners(true);
        for (int i = 0; i < 4; ++i) {
            const QPointF ptDelta = vecCorners[i] - vecTgt[i];
            QVERIFY(std::hypot(res.vecMarkDelta[i].x() - ptDelta.x(), res.vecMarkDelta[i].y() - ptDelta.y()) < 1e-9);
        }
        // 20261213 ZJH 平台按残差补偿到位 (先绕旋转中心转 −dθ, 再把中心平移到目标) → 残差全 0
        const double dRad = -res.dThetaDeg * 3.14159265358979323846 / 180.0;
        const QPointF ptRc = stage.rotCenter() + QPointF(stage.commandedPose().dX, stage.commandedPose().dY);
        const QPointF ptRel = obj.ptPos - ptRc;
        const QPointF ptRot = ptRc + QPointF(ptRel.x() * std::cos(dRad) - ptRel.y() * std::sin(dRad),
                                             ptRel.x() * std::sin(dRad) + ptRel.y() * std::cos(dRad));
        stage.movePoseRel(Pose{ prod.dTargetX - ptRot.x(), prod.dTargetY - ptRot.y(), -res.dThetaDeg });
        const AlignResidual resDone = scene.residual();
        QVERIFY(std::abs(resDone.dX) < 1e-9 && std::abs(resDone.dY) < 1e-9 && std::abs(resDone.dThetaDeg) < 1e-9);
        for (const QPointF& pt : resDone.vecMarkDelta) {  // 角点 / 孔全部重合
            QVERIFY(std::hypot(pt.x(), pt.y()) < 1e-9);
        }
    }

    // 20261213 ZJH 未启用测试产品: residual() 与改前一致 (单相机双 Mark 预设 + 偏差, 与 Mark 最小二乘结果逐位相同)
    void align_testProductDisabledKeepsMarkResidual()
    {
        Stage stage(QStringLiteral("align"));
        AlignScene scene(&stage);
        scene.applyPresetSingleCamera();
        scene.setObjectOffset(Pose{ 0.6, -0.4, 0.5 });
        stage.movePoseAbs(Pose{ 0.2, 0.1, -0.2 });
        const AlignResidual resBefore = scene.residual();
        // 20261213 ZJH 改了产品参数但不启用: 结果不变
        TestProduct prod;
        prod.dObjectX = 30.0;
        prod.dTargetAngle = 7.0;
        scene.setProduct(prod);
        const AlignResidual resAfter = scene.residual();
        QCOMPARE(resAfter.dX, resBefore.dX);
        QCOMPARE(resAfter.dY, resBefore.dY);
        QCOMPARE(resAfter.dThetaDeg, resBefore.dThetaDeg);
        QCOMPARE(resAfter.vecMarkDelta.size(), scene.marks().size());
        // 20261213 ZJH 质心差 = 两对 Mark 位置差的平均
        const QPointF ptMean = (resAfter.vecMarkDelta[0] + resAfter.vecMarkDelta[1]) / 2.0;
        QVERIFY(std::abs(ptMean.x() - resAfter.dX) < 1e-12 && std::abs(ptMean.y() - resAfter.dY) < 1e-12);
        // 20261213 ZJH 刚体运动的两点 Procrustes 角 = 来料角 + 平台角
        QVERIFY(std::abs(resAfter.dThetaDeg - (0.5 - 0.2)) < 1e-9);
    }

    // 20261213 ZJH 有效圆角半径夹到 [0, 短边/4]
    void align_testProductCornerClamp()
    {
        TestProduct prod;
        prod.dWidth = 70.0;  // 显式 70×100, 不跟默认尺寸走
        prod.dHeight = 100.0;
        prod.dCornerR = 10.0;
        QCOMPARE(effectiveCornerR(prod), 10.0);
        prod.dCornerR = 30.0;  // 超过 70/4 = 17.5
        QCOMPARE(effectiveCornerR(prod), 17.5);
        prod.dCornerR = -2.0;
        QCOMPARE(effectiveCornerR(prod), 0.0);
        prod.dWidth = 120.0;
        prod.dHeight = 40.0;
        prod.dCornerR = 50.0;
        QCOMPARE(effectiveCornerR(prod), 10.0);  // 短边 40 → 10
    }

    // 20261213 ZJH 配置读写: 测试产品存得进读得回 (颜色 "#RRGGBB"); 老配置没有 product 节点 → 不启用、默认值
    void appConfig_testProductRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString strPath = dir.filePath(QStringLiteral("app_config.json"));
        AppSettings out;
        TestProduct& tp = out.alignProduct;
        tp.bEnabled = true;
        tp.dWidth = 80.0;
        tp.dHeight = 60.0;
        tp.dCornerR = 5.0;
        tp.dHoleDia = 6.0;
        tp.dHoleX = 12.0;
        tp.dHoleY = -20.0;
        tp.colFill = QColor(0x12, 0x34, 0x56);
        tp.colHole = QColor(0x01, 0x02, 0x03);
        tp.colTargetLine = QColor(0xAB, 0xCD, 0xEF);
        tp.dTargetLineWidth = 0.5;
        tp.dTargetX = 1.0;
        tp.dTargetY = 2.0;
        tp.dTargetAngle = 3.0;
        tp.dObjectX = 4.0;
        tp.dObjectY = 5.0;
        tp.dObjectAngle = 6.0;
        QString strErr;
        QVERIFY2(AppConfig::save(strPath, out, strErr), qPrintable(strErr));
        AppSettings in;
        QVERIFY2(AppConfig::load(strPath, in, strErr), qPrintable(strErr));
        const TestProduct& rp = in.alignProduct;
        QVERIFY(rp.bEnabled);
        QCOMPARE(rp.dWidth, 80.0);
        QCOMPARE(rp.dHeight, 60.0);
        QCOMPARE(rp.dCornerR, 5.0);
        QCOMPARE(rp.dHoleDia, 6.0);
        QCOMPARE(rp.dHoleX, 12.0);
        QCOMPARE(rp.dHoleY, -20.0);
        QCOMPARE(rp.colFill, QColor(0x12, 0x34, 0x56));
        QCOMPARE(rp.colHole, QColor(0x01, 0x02, 0x03));
        QCOMPARE(rp.colTargetLine, QColor(0xAB, 0xCD, 0xEF));
        QCOMPARE(rp.dTargetLineWidth, 0.5);
        QCOMPARE(rp.dTargetX, 1.0);
        QCOMPARE(rp.dTargetY, 2.0);
        QCOMPARE(rp.dTargetAngle, 3.0);
        QCOMPARE(rp.dObjectX, 4.0);
        QCOMPARE(rp.dObjectY, 5.0);
        QCOMPARE(rp.dObjectAngle, 6.0);
        // 20261213 ZJH 颜色按 "#rrggbb" 存
        QFile fileSaved(strPath);
        QVERIFY(fileSaved.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(fileSaved.readAll()).contains(QStringLiteral("#123456")));
        fileSaved.close();
        // 20261213 ZJH 老配置: 没有 product 节点
        QFile file(strPath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(R"({"alignScene":{"style":{"size":5.0}}})");
        file.close();
        AppSettings old;
        QVERIFY2(AppConfig::load(strPath, old, strErr), qPrintable(strErr));
        const TestProduct def;
        QVERIFY(!old.alignProduct.bEnabled);
        QCOMPARE(old.alignProduct.dWidth, def.dWidth);
        QCOMPARE(old.alignProduct.dHoleY, def.dHoleY);
        QCOMPARE(old.alignProduct.colFill, def.colFill);
    }
};

QTEST_APPLESS_MAIN(TestScenes)
#include "test_scenes.moc"
