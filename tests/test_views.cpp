// 20261129 ZJH 视图测试: 固定比例 px/mm 按物理像素绘制 (Windows 显示缩放 / devicePixelRatio ≠ 1 时屏上比例不变)
#include <QtTest>

#include "gui/AlignView.h"
#include "motion/Stage.h"
#include "sim/AlignScene.h"

#include <QApplication>
#include <QImage>
#include <QPixmap>
#include <cmath>

namespace {
// 20261129 ZJH 区域内暗像素质心 (像素中心 = 下标 + 0.5); 无暗像素返回 (-1,-1)
QPointF darkCentroid(const QImage& img, const QRect& rc)
{
    double dSum = 0.0, dSumX = 0.0, dSumY = 0.0;
    for (int y = std::max(0, rc.top()); y <= std::min(img.height() - 1, rc.bottom()); ++y) {
        for (int x = std::max(0, rc.left()); x <= std::min(img.width() - 1, rc.right()); ++x) {
            const int nGray = qGray(img.pixel(x, y));
            if (nGray < 128) {
                dSum += 1.0;
                dSumX += x + 0.5;
                dSumY += y + 0.5;
            }
        }
    }
    return dSum > 0 ? QPointF(dSumX / dSum, dSumY / dSum) : QPointF(-1, -1);
}
}  // namespace

class TestViews : public QObject
{
    Q_OBJECT
private slots:
    void mapperFixedUsesPhysicalPx()
    {
        // 20261129 ZJH 10 px/mm, DPR 1.5: 逻辑比例 6.667, 屏上 1mm = 10 物理像素
        WorldViewMapper mapper;
        mapper.setupFixed(QPointF(0, 0), 10.0, QRectF(0, 0, 600, 400), false, 1.5);
        QVERIFY(std::abs(mapper.scale() - 10.0 / 1.5) < 1e-12);
        const QPointF ptC = mapper.toScreen(QPointF(0, 0));
        const QPointF ptR = mapper.toScreen(QPointF(3, 0));
        QVERIFY(std::abs((ptR.x() - ptC.x()) * 1.5 - 30.0) < 1e-9);  // 3mm = 30 物理像素
        QVERIFY(std::abs(ptC.x() - 300.0) < 1e-9);                    // 视窗中心在控件中心
        // 20261129 ZJH 默认 DPR=1 (截图 QImage): 比例就是 px/mm
        mapper.setupFixed(QPointF(0, 0), 10.0, QRectF(0, 0, 600, 400), false);
        QVERIFY(std::abs(mapper.scale() - 10.0) < 1e-12);
        // 20261129 ZJH 屏幕 → 世界往返
        mapper.setupFixed(QPointF(5, -2), 10.0, QRectF(0, 0, 600, 400), true, 2.0);
        const QPointF ptW = mapper.toWorld(mapper.toScreen(QPointF(7.25, 1.5)));
        QVERIFY(std::abs(ptW.x() - 7.25) < 1e-9 && std::abs(ptW.y() - 1.5) < 1e-9);
    }

    void alignViewPhysicalScale()
    {
        // 20261129 ZJH 程序以 QT_SCALE_FACTOR=2 启动 (见 main): 控件 DPR=2, 实心圆 Mark 在相机中心右侧 10mm,
        //   10 px/mm → 抓图 (物理像素) 中 Mark 中心应在中心右侧 100 px (旧实现按逻辑像素画成 200 px)
        Stage stage(QStringLiteral("align"));
        AlignScene scene(&stage);
        scene.setCameras({ AlignCamera{ QStringLiteral("相机1"), 0, 0, 60, 45 } });
        scene.setMarks({ MarkPair{ QStringLiteral("M1"), 0, 10.0, 0.0, 0.0, 10.0, 0.0, 0.0 } });
        MarkStyle style;
        style.eTargetShape = MarkShape::Circle;
        style.dSize = 4.0;
        scene.setStyle(style);
        AlignDisplay disp;
        disp.bFixedScale = true;
        disp.dPxPerMm = 10.0;
        disp.bShowStage = false;
        disp.bShowObject = false;
        disp.bShowCalibMark = false;
        scene.setDisplay(disp);
        AlignView view(&scene, 0);
        view.resize(400, 300);
        const QImage img = view.grab().toImage();
        const double dDpr = view.devicePixelRatioF();
        QVERIFY2(std::abs(dDpr - 2.0) < 1e-9, qPrintable(QStringLiteral("DPR=%1").arg(dDpr)));
        QCOMPARE(img.width(), 800);
        // 20261129 ZJH 只在 Mark 所在水平带内找 (中心十字等其它叠加物在中心附近, 排除中心 ±30px)
        const QPointF ptMark = darkCentroid(img, QRect(430, 260, 370, 80));
        QVERIFY2(std::abs(ptMark.x() - 500.0) < 2.0 && std::abs(ptMark.y() - 300.0) < 2.0,
                 qPrintable(QStringLiteral("Mark at (%1, %2)").arg(ptMark.x()).arg(ptMark.y())));
    }
};

int main(int argc, char** argv)
{
    // 20261129 ZJH 模拟 Windows 200% 显示缩放; 无显示环境时用 offscreen
    qputenv("QT_SCALE_FACTOR", "2");
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && qEnvironmentVariableIsEmpty("DISPLAY")
        && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) {
#ifndef Q_OS_WIN
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    }
    QApplication app(argc, argv);
    TestViews tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "test_views.moc"
