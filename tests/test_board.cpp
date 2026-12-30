// 20261103 ZJH 标定板生成测试: 尺寸、棋盘格像素边界、圆心亚像素精度、非对称布局、Halcon 边框/三角、反色、DPI、PDF、参数说明
#include <QtTest>

#include "sim/CalibBoard.h"
#include "sim/CalibPatterns.h"
#include "sim/DataMatrix.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>

namespace {
// 20261103 ZJH 以 (dCx,dCy) 为中心、半宽 nHalf 的窗口内求暗像素加权质心 (像素中心坐标 = 下标 + 0.5)
QPointF darkCentroid(const QImage& img, double dCx, double dCy, int nHalf)
{
    double dSumW = 0.0, dSumX = 0.0, dSumY = 0.0;
    for (int y = static_cast<int>(dCy) - nHalf; y <= static_cast<int>(dCy) + nHalf; ++y) {
        const uchar* pLine = img.constScanLine(y);
        for (int x = static_cast<int>(dCx) - nHalf; x <= static_cast<int>(dCx) + nHalf; ++x) {
            const double w = 255.0 - pLine[x];
            dSumW += w;
            dSumX += w * (x + 0.5);
            dSumY += w * (y + 0.5);
        }
    }
    return dSumW > 0 ? QPointF(dSumX / dSumW, dSumY / dSumW) : QPointF();
}
}  // namespace

class TestBoard : public QObject
{
    Q_OBJECT
private slots:
    void sizes()
    {
        CalibBoardSpec spec;  // 棋盘格 10×7, 40px, 边距 1
        QCOMPARE(CalibBoard::boardSizePx(spec), QSize(480, 360));
        QCOMPARE(static_cast<int>(CalibBoard::featurePointsInPitch(spec).size()), 9 * 6);
        spec.eType = BoardType::CircleAsymmetric;
        spec.nCols = 4;
        spec.nRows = 11;
        QCOMPARE(CalibBoard::boardSizePx(spec), QSize((8 + 2) * 40, (11 + 2) * 40));
        spec.eType = BoardType::HalconCircle;
        spec.nCols = 7;
        spec.nRows = 7;
        QCOMPARE(CalibBoard::boardSizePx(spec), QSize((8 + 2) * 40, (8 + 2) * 40));
        // 20261103 ZJH 非法参数被合法化
        spec.nPitchPx = 1;
        spec.nCols = 0;
        QCOMPARE(CalibBoard::normalized(spec).nPitchPx, 4);
        QCOMPARE(CalibBoard::normalized(spec).nCols, 2);
    }

    void fitToScreen()
    {
        // 20261109 ZJH 棋盘格 10×7 + 边距 1 = 12×9 格; 1920×1080 时高度限制格距 120
        CalibBoardSpec spec;
        CalibBoardSpec fit = CalibBoard::fitToScreen(spec, QSize(1920, 1080), false);
        QCOMPARE(fit.nPitchPx, 120);
        QCOMPARE(fit.nCols, 10);  // 不补行列时行列不变
        QCOMPARE(fit.nRows, 7);
        // 20261109 ZJH 补行列: 宽度方向 (14+2)×120 = 1920 刚好放下
        fit = CalibBoard::fitToScreen(spec, QSize(1920, 1080), true);
        QCOMPARE(fit.nPitchPx, 120);
        QCOMPARE(fit.nCols, 14);
        QCOMPARE(fit.nRows, 7);
        // 20261109 ZJH 笔记本屏 2560×1600: 格距 floor(1600/9) = 177, 列 floor(2560/177) − 2 = 12
        fit = CalibBoard::fitToScreen(spec, QSize(2560, 1600), true);
        QCOMPARE(fit.nPitchPx, 177);
        QCOMPARE(fit.nCols, 12);
        QCOMPARE(fit.nRows, 7);
        // 20261109 ZJH Halcon 板含边框多 1 格: 13×10 格 → 格距 108, 列补到 14
        spec.eType = BoardType::HalconCircle;
        fit = CalibBoard::fitToScreen(spec, QSize(1920, 1080), true);
        QCOMPARE(fit.nPitchPx, 108);
        QCOMPARE(fit.nCols, 14);
        QCOMPARE(fit.nRows, 7);
        // 20261109 ZJH 非对称圆点每列占 2 格: 4×11 → 格距 83, 列补到 10
        spec.eType = BoardType::CircleAsymmetric;
        spec.nCols = 4;
        spec.nRows = 11;
        fit = CalibBoard::fitToScreen(spec, QSize(1920, 1080), true);
        QCOMPARE(fit.nPitchPx, 83);
        QCOMPARE(fit.nCols, 10);
        QCOMPARE(fit.nRows, 11);
        // 20261109 ZJH 结果整板一定放得下
        const QSize sizeBoard = CalibBoard::boardSizePx(fit);
        QVERIFY(sizeBoard.width() <= 1920 && sizeBoard.height() <= 1080);
        // 20261109 ZJH DM 码棋盘格铺满 1920×1080 成 14×7: 码间距 10 只放得下 1 个码 (现场实拍失败),
        //   铺满时自动减小到能放下 ≥ 4 个码的最大偶数间距 = 6
        CalibBoardSpec specDm;
        specDm.eType = BoardType::DmChessboard;
        specDm.nCodeSpacing = 10;
        CalibBoardSpec specTen = specDm;
        specTen.nCols = 14;
        QCOMPARE(static_cast<int>(CalibBoard::dmCodeCorners(specTen).size()), 1);
        fit = CalibBoard::fitToScreen(specDm, QSize(1920, 1080), true);
        QCOMPARE(fit.nCols, 14);
        QCOMPARE(fit.nCodeSpacing, 6);
        QVERIFY(static_cast<int>(CalibBoard::dmCodeCorners(fit).size()) >= CalibBoard::s_nMinDmCodes);
        // 20261109 ZJH 码够多时不改间距; 放不下 4 个时退到最小 4
        specTen.nCols = 22;
        specTen.nRows = 22;
        QCOMPARE(CalibBoard::dmCodeSpacingFor(specTen), 10);
        specTen.nCols = 4;
        specTen.nRows = 4;
        QCOMPARE(CalibBoard::dmCodeSpacingFor(specTen), 4);
        // 20261109 ZJH 读不到屏幕尺寸时原样返回
        QCOMPARE(CalibBoard::fitToScreen(spec, QSize(), true).nPitchPx, spec.nPitchPx);
    }

    void chessboardPixelExact()
    {
        CalibBoardSpec spec;
        const QImage img = CalibBoard::render(spec);
        QCOMPARE(img.size(), QSize(480, 360));
        // 20261103 ZJH 左上角方格 [40,80) 全黑, 边界外一像素全白, 无抗锯齿灰边
        QCOMPARE(qGray(img.pixel(40, 40)), 0);
        QCOMPARE(qGray(img.pixel(79, 79)), 0);
        QCOMPARE(qGray(img.pixel(80, 40)), 255);
        QCOMPARE(qGray(img.pixel(39, 40)), 255);
        QCOMPARE(qGray(img.pixel(40, 80)), 255);
        QCOMPARE(qGray(img.pixel(80, 80)), 0);
        // 20261103 ZJH 全图只有 0 和 255 两种灰度
        for (int y = 0; y < img.height(); ++y) {
            const uchar* p = img.constScanLine(y);
            for (int x = 0; x < img.width(); ++x) {
                QVERIFY(p[x] == 0 || p[x] == 255);
            }
        }
        // 20261103 ZJH 第一个内角点在 (80,80) 像素交界
        QCOMPARE(CalibBoard::featurePointsInPitch(spec).front() * spec.nPitchPx, QPointF(80, 80));
    }

    void circleCentroidSubpixel_data()
    {
        QTest::addColumn<int>("type");
        QTest::newRow("对称") << static_cast<int>(BoardType::CircleSymmetric);
        QTest::newRow("非对称") << static_cast<int>(BoardType::CircleAsymmetric);
        QTest::newRow("Halcon") << static_cast<int>(BoardType::HalconCircle);
    }

    void circleCentroidSubpixel()
    {
        QFETCH(int, type);
        CalibBoardSpec spec;
        spec.eType = static_cast<BoardType>(type);
        spec.nCols = 4;
        spec.nRows = 5;
        spec.nPitchPx = 41;  // 奇数格距: 圆心落在像素中间, 检验非整数位置
        const QImage img = CalibBoard::render(spec);
        const int nHalf = static_cast<int>(spec.dCircleRatio * spec.nPitchPx / 2.0) + 2;
        double dMaxErr = 0.0;
        for (const QPointF& ptPitch : CalibBoard::featurePointsInPitch(spec)) {  // 每个圆心
            const QPointF ptExpect = ptPitch * spec.nPitchPx;
            const QPointF ptMeas = darkCentroid(img, ptExpect.x(), ptExpect.y(), nHalf);
            dMaxErr = std::max(dMaxErr, std::hypot(ptMeas.x() - ptExpect.x(), ptMeas.y() - ptExpect.y()));
        }
        QVERIFY2(dMaxErr < 0.05, qPrintable(QString::number(dMaxErr)));
    }

    void asymmetricLayout()
    {
        CalibBoardSpec spec;
        spec.eType = BoardType::CircleAsymmetric;
        spec.nCols = 4;
        spec.nRows = 11;
        const std::vector<QPointF> vecPts = CalibBoard::featurePointsInPitch(spec);
        QCOMPARE(static_cast<int>(vecPts.size()), 44);
        QCOMPARE(vecPts[0], QPointF(1.5, 1.5));            // 第 0 行第 0 个
        QCOMPARE(vecPts[1], QPointF(3.5, 1.5));            // 同行相邻相距 2
        QCOMPARE(vecPts[4], QPointF(2.5, 2.5));            // 第 1 行右移 1
    }

    void halconFrameAndTriangle()
    {
        CalibBoardSpec spec;
        spec.eType = BoardType::HalconCircle;
        spec.nCols = 7;
        spec.nRows = 7;
        const QImage img = CalibBoard::render(spec);
        QCOMPARE(qGray(img.pixel(41, 200)), 0);   // 左边框 (边距 40px 起, 厚 6px)
        QCOMPARE(qGray(img.pixel(50, 50)), 0);    // 定向三角内部
        QCOMPARE(qGray(img.pixel(348, 52)), 255); // 右上框内角无三角 (只在左上定向)
        QCOMPARE(qGray(img.pixel(20, 20)), 255);  // 边距白
    }

    void invertAndDpi()
    {
        CalibBoardSpec spec;
        spec.bInvert = true;
        const QImage img = CalibBoard::render(spec, 0.25);
        QCOMPARE(qGray(img.pixel(5, 5)), 0);      // 背景黑
        QCOMPARE(qGray(img.pixel(40, 40)), 255);  // 左上方格白
        QCOMPARE(img.dotsPerMeterX(), 4000);      // 0.25mm/px → 4000 点/米
    }

    void pdfAndDescribe()
    {
        QTemporaryDir dir;
        const QString strPath = dir.path() + QStringLiteral("/board.pdf");
        CalibBoardSpec spec;
        spec.eType = BoardType::HalconCircle;
        QString strErr;
        QVERIFY2(CalibBoard::exportPdf(spec, 10.0, strPath, strErr), qPrintable(strErr));
        QFile file(strPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.read(5) == "%PDF-");
        QVERIFY(!CalibBoard::exportPdf(spec, 0.0, strPath, strErr));
        const QString strDesc = CalibBoard::describe(spec, 10.0);
        QVERIFY(strDesc.contains(QStringLiteral("gen_caltab(10, 7, 0.01, 0.5")));
        spec.eType = BoardType::Chessboard;
        QVERIFY(CalibBoard::describe(spec, 5.0).contains(QStringLiteral("cv::Size(9, 6)")));
    }

    void dmChessboard()
    {
        // 20261103 ZJH DM 码棋盘格 (康耐视风格): 交错网格放码, 2×2 格黑底白码, 内容 "X,Y V1 P格距 MM"
        CalibBoardSpec spec;
        spec.eType = BoardType::DmChessboard;
        spec.nCols = 22;
        spec.nRows = 12;
        spec.nPitchPx = 45;
        spec.dCodePitchMm = 2.0;
        QCOMPARE(CalibBoard::featurePointsInPitch(spec).size(), size_t(21 * 11));
        // 20261103 ZJH 内容格式与参考板 (康耐视) 解码结果一致
        QCOMPARE(CalibBoard::dmCodeText(spec, 80, 90), QStringLiteral("80,90 V1 P2 MM"));
        // 20261103 ZJH 间距 10: 主网格 (10,10)(20,10), 错排 (5,5)(15,5); 行优先
        QCOMPARE(CalibBoard::dmCodeCorners(spec),
                 (std::vector<QPoint>{ QPoint(5, 5), QPoint(15, 5), QPoint(10, 10), QPoint(20, 10) }));
        CalibBoardSpec specOdd = spec;
        specOdd.nCodeSpacing = 7;  // 奇数间距取偶数 6
        QCOMPARE(CalibBoard::normalized(specOdd).nCodeSpacing, 6);

        // 20261103 ZJH 布局: 内容 12 码字 → 16×16; 码区 90px / 18 → 5px 模块, 符号 80px, 偏移 5px
        const CalibBoard::DmLayout layout = CalibBoard::dmLayout(spec);
        QCOMPARE(layout.nSymbolSize, 16);
        QCOMPARE(layout.dModulePx, 5.0);
        QCOMPARE(layout.dOffsetPx, 5.0);

        // 20261103 ZJH 角点 (5,5) 的码区左上角像素 = (1 + 5 − 1) × 45 = 225; 逐模块比对 (深色模块画成白)
        const QImage img = CalibBoard::render(spec);
        DmSymbol sym;
        std::string strErr;
        QVERIFY(DataMatrix::encode("5,5 V1 P2 MM", sym, strErr, layout.nSymbolSize));
        const int nX0 = 225 + 5, nY0 = 225 + 5;  // 符号左上角像素
        for (int r = 0; r < sym.nSize; ++r) {
            for (int c = 0; c < sym.nSize; ++c) {
                const int nGray = qGray(img.pixel(nX0 + c * 5 + 2, nY0 + r * 5 + 2));  // 模块中心像素
                QCOMPARE(nGray > 128, sym.dark(r, c));
            }
        }
        // 20261103 ZJH 码区四周黑边; 码区内原本的白格也被涂黑
        QCOMPARE(qGray(img.pixel(225 + 2, 225 + 2)), 0);
        QCOMPARE(qGray(img.pixel(225 + 88, 225 + 2)), 0);
        // 20261103 ZJH 参数说明: 码数量、极性、Halcon 读码
        const QString strDesc = CalibBoard::describe(spec, 2.0);
        QVERIFY(strDesc.contains(QStringLiteral("DM 码: 4 个")));
        QVERIFY(strDesc.contains(QStringLiteral("light_on_dark")));
        QVERIFY(!strDesc.contains(QStringLiteral("警告")));
        spec.nCols = 4;  // 放不下码 → 警告
        QVERIFY(CalibBoard::describe(spec, 2.0).contains(QStringLiteral("警告")));
    }

    // 20261230 康耐视 DM 板: 与实物照片逐项一致 (中心原点、相位、镜像码、模块数)
    void cognexDm()
    {
        CalibBoardSpec spec = CalibBoard::cognexDmPreset(CalibBoardSpec());
        spec.dCodePitchMm = 2.0;
        QCOMPARE(CalibBoard::dmOrigin(spec), QPoint(48, 48));
        const std::vector<QPoint> vecCodes = CalibBoard::dmCodeCorners(spec);
        // 照片中可见的 4 个码位 (-20,40)(-10,40)(-15,45)(-5,45) 都有码; 错开位置没有
        for (const QPoint& pt : { QPoint(-20, 40), QPoint(-10, 40), QPoint(-15, 45), QPoint(-5, 45), QPoint(0, 0) }) {
            QVERIFY(std::find(vecCodes.begin(), vecCodes.end(), pt + QPoint(48, 48)) != vecCodes.end());
        }
        QVERIFY(std::find(vecCodes.begin(), vecCodes.end(), QPoint(48 - 15, 48 + 40)) == vecCodes.end());
        QCOMPARE(CalibBoard::dmCodeText(spec, 48 - 15, 48 + 45), QStringLiteral("-15,45 V1 P2 MM"));
        const CalibBoard::DmLayout layout = CalibBoard::dmLayout(spec);
        QCOMPARE(layout.nSymbolSize, 16);  // 负坐标也放得进 16×16
        QCOMPARE(layout.dModulePx, 4.0);
        QCOMPARE(layout.dOffsetPx, 4.0);

        const QImage img = CalibBoard::render(spec);
        QCOMPARE(img.size(), QSize(104 * 36, 104 * 36));
        for (int y = 0; y < img.height(); ++y) {  // 整数像素边界: 只有纯黑白
            const uchar* p = img.constScanLine(y);
            QVERIFY(std::all_of(p, p + img.width(), [](uchar v) { return v == 0 || v == 255; }));
        }
        // 照片逐模块读出的两个码 (分别为 C40 / EDIFACT 编码), '#' = 白
        static const struct { int X, Y; const char* arrRow[16]; } s_arrPhoto[] = {
            { -15, 45, { "################", "#.#.##.##.....#.", "#......#..#..#.#", "#.#..##..#....#.",
            "#####.###..#...#", "#..###...#.##.#.", "#.###.#..#..####", "##..#...###.....",
            "###...##.###.###", "#....#.###.###..", "#..######.##...#", "##..##.#####.##.",
            "#..##..####.##.#", "#.#.######.#..#.", "##.#.##.#..#.###", "#.#.#.#.#.#.#.#." } },
            { -5, 45, { "################", "#.#...##...##.#.", "#...#.#.##.###.#", "####.###.#.#..#.",
            "##..##.##.######", "#..###...###.#..", "#.....###.######", "#.##...#####.##.",
            "##.#.##.##.##..#", "#.#.#..##.#####.", "#.....###.#.####", "#...##...#.##.#.",
            "####.#..######.#", "###.###....##.#.", "##..####..#....#", "#.#.#.#.#.#.#.#." } },
        };
        for (const auto& photo : s_arrPhoto) {
            const int nX0 = (4 + 48 + photo.X - 1) * 36 + 4, nY0 = (4 + 48 + photo.Y - 1) * 36 + 4;
            int nDiff = 0;
            for (int r = 0; r < 16; ++r) {
                for (int c = 0; c < 16; ++c) {
                    nDiff += (qGray(img.pixel(nX0 + c * 4 + 2, nY0 + r * 4 + 2)) > 128) != (photo.arrRow[r][c] == '#') ? 1 : 0;
                }
            }
            QCOMPARE(nDiff, 0);
        }
        // 相位: 码区左上斜邻格为黑, 码区正上方右格为白 (照片); 图案最下一行到 Y = 48
        const auto cell = [&img](int X, int Y) { return qGray(img.pixel((4 + 48 + X) * 36 + 18, (4 + 48 + Y) * 36 + 18)); };
        QCOMPARE(cell(-16, 43), 0);
        QCOMPARE(cell(-15, 43), 255);
        QCOMPARE(cell(-16, 47), 0);
        QCOMPARE(cell(-16, 48), 255);
    }

    // 20261230 新板型: 尺寸、特征点数、印字、说明
    void vendorBoards()
    {
        for (int i = static_cast<int>(BoardType::CognexDm); i < s_nBoardTypeCount; ++i) {
            CalibBoardSpec spec;
            spec.eType = static_cast<BoardType>(i);
            spec.nCols = 20;
            spec.nRows = 16;
            const QImage img = CalibBoard::render(spec, 0.25);
            QCOMPARE(img.size(), CalibBoard::boardSizePx(spec));
            QCOMPARE(qGray(img.pixel(3, 3)), 255);  // 留白
            const QRectF rcBoard(QPointF(0, 0), CalibBoard::boardSizeInPitch(spec));
            const std::vector<QPointF> vecPts = CalibBoard::featurePointsInPitch(spec);
            QVERIFY(!vecPts.empty());
            for (const QPointF& pt : vecPts) {
                QVERIFY(rcBoard.contains(pt));
            }
            QVERIFY(CalibBoard::describe(spec, 2.0).startsWith(QStringLiteral("图案: ") + CalibBoard::typeName(spec.eType)));
            QVERIFY(!CalibBoard::describe(spec, 2.0).contains(QStringLiteral("%")));  // 占位符都填上了
            // 印字只动留白
            CalibBoardSpec specText = spec;
            specText.strLabel = QStringLiteral("TEST-2.0");
            const QImage imgText = CalibBoard::render(specText, 0.25);
            const int nBottom = static_cast<int>(std::floor((rcBoard.height() - 1) * 40));
            QCOMPARE(imgText.copy(0, 0, img.width(), nBottom), img.copy(0, 0, img.width(), nBottom));
            QVERIFY(imgText != img);
        }
        // 点距 = 格距 / 像素 时码内写整 2 mm, 不出现浮点尾数
        const CalibBoardSpec preset = CalibBoard::cognexDmPreset(CalibBoardSpec());
        CalibBoardSpec presetMm = preset;
        presetMm.dCodePitchMm = 2.0;
        QVERIFY(CalibBoard::render(preset, 2.0 / preset.nPitchPx).copy(0, 0, 1000, 1000) == CalibBoard::render(presetMm).copy(0, 0, 1000, 1000));
        // 导出 BMP 与用户样图同格式: 8 位灰度
        QTemporaryDir dir;
        const QString strBmp = dir.path() + QStringLiteral("/b.bmp");
        QVERIFY(CalibBoard::render(preset).save(strBmp, "BMP"));
        QCOMPARE(QImage(strBmp).depth(), 8);
        // 字典编号不够 → 警告 (16h5 只有 30 个)
        CalibBoardSpec spec;
        spec.eType = BoardType::ArucoGrid;
        spec.eDict = MarkerDict::April16h5;
        spec.nCols = 6;
        spec.nRows = 6;
        QVERIFY(CalibBoard::describe(spec, 2.0).contains(QStringLiteral("警告")));
    }

    // 20261230 设了 ALIGNSIM_BOARD_DUMP 目录时导出全部板型 (PNG / PDF / 理论坐标), 供 tests/verify_boards.py 用第三方软件识别
    void dumpForExternalCheck()
    {
        const QString strDir = qEnvironmentVariable("ALIGNSIM_BOARD_DUMP");
        if (strDir.isEmpty()) {
            QSKIP("ALIGNSIM_BOARD_DUMP not set");
        }
        QVERIFY(QDir().mkpath(strDir));
        struct Item { QString strName; CalibBoardSpec spec; };
        std::vector<Item> vecItems;
        const auto add = [&vecItems](const char* szName, BoardType eType, int nCols, int nRows, int nPx, auto fnTune) {
            CalibBoardSpec spec;
            spec.eType = eType;
            spec.nCols = nCols;
            spec.nRows = nRows;
            spec.nPitchPx = nPx;
            spec.nMarginPitch = 2;
            fnTune(spec);
            vecItems.push_back({ QString::fromLatin1(szName), CalibBoard::normalized(spec) });
        };
        const auto none = [](CalibBoardSpec&) {};
        vecItems.push_back({ QStringLiteral("cognexdm_96x96"), CalibBoard::cognexDmPreset(CalibBoardSpec()) });
        vecItems.back().spec.strLabel = QStringLiteral("CB192-P2.0");
        add("cognexdm_30x20", BoardType::CognexDm, 30, 20, 54, none);
        add("cognexl_20x16", BoardType::CognexL, 20, 16, 40, none);
        add("cognexdot_15x13", BoardType::CognexDotGrid, 15, 13, 60, [](CalibBoardSpec& s) { s.dCircleRatio = 0.3; });
        add("caltab_7x7", BoardType::HalconCircle, 7, 7, 80, none);
        add("caltab_9x6", BoardType::HalconCircle, 9, 6, 80, [](CalibBoardSpec& s) { s.dCircleRatio = 0.4; });
        add("hex_31x27", BoardType::HalconHex, 31, 27, 48, none);
        add("hex_17x15", BoardType::HalconHex, 17, 15, 60, none);
        add("hex_20x16", BoardType::HalconHex, 20, 16, 60, none);
        add("hex_12x9", BoardType::HalconHex, 12, 9, 60, none);
        add("hex_inv_31x27", BoardType::HalconHex, 31, 27, 48, [](CalibBoardSpec& s) { s.bInvert = true; });
        add("charuco_7x5", BoardType::Charuco, 7, 5, 80, none);
        add("charuco_8x6", BoardType::Charuco, 8, 6, 80, [](CalibBoardSpec& s) { s.eDict = MarkerDict::Aruco5x5; s.nFirstId = 5; });
        add("charuco_legacy_8x6", BoardType::Charuco, 8, 6, 80, [](CalibBoardSpec& s) { s.bCharucoLegacy = true; });
        for (int d = 0; d <= static_cast<int>(MarkerDict::ArucoMip36h12); ++d) {
            add(qPrintable(QStringLiteral("aruco_%1").arg(d)), BoardType::ArucoGrid, 6, 5, 80,
                [d](CalibBoardSpec& s) { s.eDict = static_cast<MarkerDict>(d); });
        }
        add("aprilgrid_6x6", BoardType::AprilGrid, 6, 6, 100, [](CalibBoardSpec& s) { s.dMarkerRatio = 1.0 / 1.3; });
        add("radon_15x10", BoardType::RadonChessboard, 15, 10, 60, none);
        add("radon_10x7", BoardType::RadonChessboard, 10, 7, 60, none);
        add("line_12x9", BoardType::LineGrid, 12, 9, 60, none);
        add("cross_12x9", BoardType::CrossGrid, 12, 9, 60, none);
        add("ring_12x9", BoardType::RingGrid, 12, 9, 60, [](CalibBoardSpec& s) { s.dCircleRatio = 0.6; });
        QJsonArray arr;
        for (Item& it : vecItems) {
            CalibBoardSpec& s = it.spec;
            QVERIFY(CalibBoard::render(s, 2.0 / s.nPitchPx).save(strDir + QLatin1Char('/') + it.strName + QStringLiteral(".png")));
            QString strErr;
            QVERIFY2(CalibBoard::exportPdf(s, 2.0, strDir + QLatin1Char('/') + it.strName + QStringLiteral(".pdf"), strErr), qPrintable(strErr));
            QJsonArray pts;
            for (const QPointF& pt : CalibBoard::featurePointsInPitch(s)) {
                pts.append(QJsonArray{ pt.x(), pt.y() });
            }
            QJsonArray finders;
            for (const QPoint& pt : CalibPatterns::hexFinders(s)) {
                finders.append(QJsonArray{ pt.x(), pt.y() });
            }
            const QPoint ptL = CalibPatterns::cognexOrigin(s);
            arr.append(QJsonObject{ { "name", it.strName }, { "type", static_cast<int>(s.eType) }, { "cols", s.nCols }, { "rows", s.nRows },
                                    { "px", s.nPitchPx }, { "margin", s.nMarginPitch }, { "dict", CalibPatterns::dictName(s.eDict) },
                                    { "firstId", s.nFirstId }, { "markerRatio", s.dMarkerRatio }, { "circleRatio", s.dCircleRatio },
                                    { "legacy", s.bCharucoLegacy }, { "invert", s.bInvert }, { "features", pts }, { "finders", finders },
                                    { "origin", QJsonArray{ ptL.x(), ptL.y() } }, { "codes", static_cast<int>(CalibBoard::isDmBoard(s.eType) ? CalibBoard::dmCodeCorners(s).size() : 0) } });
        }
        QFile file(strDir + QStringLiteral("/boards.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    }
};

QTEST_MAIN(TestBoard)
#include "test_board.moc"
