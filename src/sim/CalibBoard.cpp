// 20261103 ZJH CalibBoard 实现
#include "sim/CalibBoard.h"

#include "sim/CalibPatterns.h"
#include "sim/DataMatrix.h"

#include <QFile>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPolygonF>
#include <algorithm>
#include <cmath>

namespace {
constexpr double s_dHalconFrame = 0.25;     // Halcon 边框厚度 (格距; 20261230 改为 gen_caltab 的实际值)
constexpr double s_dHalconTriangle = 0.5;   // 左上定向三角在框内的直角边长 (格距; 同上)
constexpr int s_nPdfResolution = 1200;   // PDF 绘制分辨率 (dpi), 仅影响内部坐标精度, 输出为矢量
}

namespace CalibBoard {

CalibBoardSpec normalized(const CalibBoardSpec& spec)
{
    CalibBoardSpec out = spec;
    // 20261103 ZJH 非对称圆点至少 3 行才有交错结构, 其余至少 2×2
    out.nCols = std::clamp(out.nCols, 2, 200);
    out.nRows = std::clamp(out.nRows, out.eType == BoardType::CircleAsymmetric ? 3 : 2, 200);
    out.nPitchPx = std::clamp(out.nPitchPx, 4, 2000);
    out.dCircleRatio = std::clamp(out.dCircleRatio, 0.1, 0.9);
    out.nCodeSpacing = std::clamp(out.nCodeSpacing / 2 * 2, 4, 100);  // 取偶数, 保证错排位置为整数角点
    out.nMarginPitch = std::clamp(out.nMarginPitch, 0, 10);
    // 20261230 新板型: 保证放得下基准图形 / 定位图形, 编号不越界
    out.eType = static_cast<BoardType>(std::clamp(static_cast<int>(out.eType), 0, s_nBoardTypeCount - 1));
    out.eDict = static_cast<MarkerDict>(std::clamp(static_cast<int>(out.eDict), 0, static_cast<int>(MarkerDict::ArucoMip36h12)));
    out.nFirstId = std::clamp(out.nFirstId, 0, CalibPatterns::dictSize(out.eDict) - 1);
    out.dMarkerRatio = std::clamp(out.dMarkerRatio, 0.3, 0.95);
    out.dLineRatio = std::clamp(out.dLineRatio, 0.01, 0.3);
    out.nLabelRepeat = std::clamp(out.nLabelRepeat, 0, 200);
    int nMin = 2;  // 最少行列
    switch (out.eType) {
    case BoardType::Charuco: nMin = 3; break;
    case BoardType::HalconHex:
    case BoardType::CognexDotGrid:
    case BoardType::RadonChessboard: nMin = 5; break;
    case BoardType::CognexL: nMin = 9; break;
    default: break;
    }
    out.nCols = std::max(out.nCols, nMin);
    out.nRows = std::max(out.nRows, nMin);
    return out;  // 返回合法化参数
}

QSizeF patternSizeInPitch(const CalibBoardSpec& specIn)
{
    const CalibBoardSpec spec = normalized(specIn);
    if (CalibPatterns::handles(spec.eType)) {
        return CalibPatterns::patternSize(spec);
    }
    switch (spec.eType) {
    case BoardType::CircleAsymmetric:
        return QSizeF(2.0 * spec.nCols, spec.nRows);         // 交错排列, 每行横向占 2 个格距
    case BoardType::HalconCircle:
        return QSizeF(spec.nCols + 1.0, spec.nRows + 1.0);   // 圆点四周各留半格 + 边框
    case BoardType::Chessboard:
    case BoardType::DmChessboard:
    case BoardType::CircleSymmetric:
    default:
        return QSizeF(spec.nCols, spec.nRows);
    }
}

QSizeF boardSizeInPitch(const CalibBoardSpec& specIn)
{
    const CalibBoardSpec spec = normalized(specIn);
    const QSizeF sizePattern = patternSizeInPitch(spec);
    return QSizeF(sizePattern.width() + 2.0 * spec.nMarginPitch, sizePattern.height() + 2.0 * spec.nMarginPitch);
}

QSize boardSizePx(const CalibBoardSpec& specIn)
{
    const CalibBoardSpec spec = normalized(specIn);
    const QSizeF size = boardSizeInPitch(spec);
    // 20261103 ZJH 多数图案的格距数是整数, 乘整数像素格距即精确像素尺寸; 其余 (六角 / 标记网格) 四舍五入, 只影响外侧留白
    return QSize(static_cast<int>(std::lround(size.width() * spec.nPitchPx)),
                 static_cast<int>(std::lround(size.height() * spec.nPitchPx)));
}

CalibBoardSpec fitToScreen(const CalibBoardSpec& specIn, const QSize& sizeScreenPx, bool bGrowGrid)
{
    CalibBoardSpec spec = normalized(specIn);  // 先合法化, 保证格数计算有效
    // 20261109 ZJH 读不到屏幕尺寸时不改参数
    if (sizeScreenPx.isEmpty()) {
        return spec;  // 原样返回
    }
    // 20261109 ZJH 最大整数格距 = floor(min(屏宽 / 整板格数宽, 屏高 / 整板格数高)), 向下取整保证放得下
    const QSizeF sizePitch = boardSizeInPitch(spec);
    const double dMax = std::min(sizeScreenPx.width() / sizePitch.width(), sizeScreenPx.height() / sizePitch.height());
    spec.nPitchPx = std::clamp(static_cast<int>(std::floor(dMax)), 4, 2000);
    // 20261109 ZJH 不补行列时只再调 DM 码间距
    if (!bGrowGrid) {
        if (isDmBoard(spec.eType)) {
            spec.nCodeSpacing = dmCodeSpacingFor(spec);  // 保证码数够
        }
        return spec;  // 只改格距 (DM 另调码间距)
    }
    // 20261109 ZJH 格距定好后, 受限方向已满; 另一方向逐列/逐行加到再加就放不下为止 (上限 200)
    auto fitsAt = [&sizeScreenPx](const CalibBoardSpec& specTry) {
        const QSize sizeBoard = boardSizePx(specTry);  // 加一列/行后的整板像素
        return sizeBoard.width() <= sizeScreenPx.width() && sizeBoard.height() <= sizeScreenPx.height();
    };
    while (spec.nCols < 200) {  // 补列
        CalibBoardSpec specTry = spec;
        ++specTry.nCols;
        if (!fitsAt(specTry)) {
            break;  // 再加一列就超宽
        }
        spec = specTry;
    }
    while (spec.nRows < 200) {  // 补行
        CalibBoardSpec specTry = spec;
        ++specTry.nRows;
        if (!fitsAt(specTry)) {
            break;  // 再加一行就超高
        }
        spec = specTry;
    }
    // 20261109 ZJH DM 码棋盘格: 行列定好后按码数调间距 (现场 14×7 + 间距 10 只有 1 个码, 视觉解不出姿态)
    if (isDmBoard(spec.eType)) {
        spec.nCodeSpacing = dmCodeSpacingFor(spec);
    }
    return spec;  // 返回铺满后的参数
}

std::vector<QPointF> featurePointsInPitch(const CalibBoardSpec& specIn)
{
    const CalibBoardSpec spec = normalized(specIn);
    const double m = spec.nMarginPitch;  // 边距偏移
    std::vector<QPointF> vecPts;
    if (CalibPatterns::handles(spec.eType)) {
        vecPts = CalibPatterns::featurePoints(spec);
        for (QPointF& pt : vecPts) {
            pt += QPointF(m, m);  // 图案区 → 整板坐标
        }
        return vecPts;
    }
    switch (spec.eType) {
    case BoardType::Chessboard:
    case BoardType::DmChessboard:
        // 20261103 ZJH 内角点: 方格交点, 去掉外圈
        for (int i = 1; i < spec.nRows; ++i) {
            for (int j = 1; j < spec.nCols; ++j) {
                vecPts.emplace_back(m + j, m + i);
            }
        }
        break;
    case BoardType::CircleAsymmetric:
        for (int i = 0; i < spec.nRows; ++i) {
            for (int j = 0; j < spec.nCols; ++j) {
                vecPts.emplace_back(m + 2.0 * j + (i % 2) + 0.5, m + i + 0.5);
            }
        }
        break;
    case BoardType::HalconCircle:
        for (int i = 0; i < spec.nRows; ++i) {
            for (int j = 0; j < spec.nCols; ++j) {
                vecPts.emplace_back(m + j + 1.0, m + i + 1.0);
            }
        }
        break;
    case BoardType::CircleSymmetric:
    default:
        for (int i = 0; i < spec.nRows; ++i) {
            for (int j = 0; j < spec.nCols; ++j) {
                vecPts.emplace_back(m + j + 0.5, m + i + 0.5);
            }
        }
        break;
    }
    return vecPts;  // 返回特征点 (行优先)
}

void paint(QPainter& painter, const CalibBoardSpec& specIn, double u, bool bAntialiasCircles)
{
    const CalibBoardSpec spec = normalized(specIn);
    const QColor colorBg = spec.bInvert ? Qt::black : Qt::white;  // 背景色
    const QColor colorFg = spec.bInvert ? Qt::white : Qt::black;  // 图案色
    const QSizeF sizeBoard = boardSizeInPitch(spec);
    const double m = spec.nMarginPitch;

    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setRenderHint(QPainter::Antialiasing, false);  // 矩形一律不抗锯齿 (整数像素边界)
    painter.fillRect(QRectF(0, 0, sizeBoard.width() * u, sizeBoard.height() * u), colorBg);

    // 20261230 印字与新板型: 格距坐标的路径整体缩放; 抗锯齿下整数像素边界仍是纯黑白, 非整数边界按面积取灰度 (亚像素不偏)
    const auto fillLayer = [&](const QPainterPath& path, bool bForeground) {
        QTransform tf;
        tf.scale(u, u);
        tf.translate(m, m);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.fillPath(tf.map(path), bForeground ? colorFg : colorBg);
        painter.setRenderHint(QPainter::Antialiasing, false);
    };
    const QPainterPath pathLabel = CalibPatterns::labelPath(spec);
    if (!pathLabel.isEmpty()) {
        fillLayer(pathLabel, true);
    }
    if (CalibPatterns::handles(spec.eType)) {
        for (const CalibPatterns::Layer& layer : CalibPatterns::layers(spec)) {
            fillLayer(layer.path, layer.bForeground);
        }
        painter.restore();
        return;
    }

    // 20261103 ZJH 棋盘格: 左上角方格为黑, (i+j) 为偶数的格子填色
    if (spec.eType == BoardType::Chessboard || spec.eType == BoardType::DmChessboard) {
        for (int i = 0; i < spec.nRows; ++i) {
            for (int j = 0; j < spec.nCols; ++j) {
                if ((i + j) % 2 == 0) {
                    painter.fillRect(QRectF((m + j) * u, (m + i) * u, u, u), colorFg);
                }
            }
        }
        // 20261103 ZJH DM 码: 码区 2×2 格涂黑 (前景色), 码的"深色"模块用背景色画 → 黑底白码 (light_on_dark)
        //            几何按像素格距计算后整体缩放 (屏幕/PNG 时缩放为 1, 模块落在整数像素)
        if (spec.eType == BoardType::DmChessboard) {
            const DmLayout layout = dmLayout(spec);
            const double k = u / spec.nPitchPx;        // 像素 → painter 单位
            const double dMod = layout.dModulePx * k;  // 模块边长
            for (const QPoint& pt : dmCodeCorners(spec)) {  // 遍历每个放码角点
                const double dBx = (m + pt.x() - 1) * u;  // 码区左上角 (角点左上一格)
                const double dBy = (m + pt.y() - 1) * u;
                painter.fillRect(QRectF(dBx, dBy, 2 * u, 2 * u), colorFg);
                DmSymbol sym;
                std::string strErr;
                if (!DataMatrix::encode(dmCodeText(spec, pt.x(), pt.y()).toStdString(), sym, strErr, layout.nSymbolSize)) {
                    continue;  // 理论上不会失败 (内容为短 ASCII)
                }
                const double dX0 = dBx + layout.dOffsetPx * k;  // 符号左上角
                const double dY0 = dBy + layout.dOffsetPx * k;
                for (int r = 0; r < sym.nSize; ++r) {  // 逐模块绘制
                    for (int c = 0; c < sym.nSize; ++c) {
                        if (sym.dark(r, c)) {
                            painter.fillRect(QRectF(dX0 + c * dMod, dY0 + r * dMod, dMod, dMod), colorBg);
                        }
                    }
                }
            }
        }
        painter.restore();
        return;
    }

    // 20261103 ZJH Halcon 风格: 外框 (四条边) + 左上角定向三角
    if (spec.eType == BoardType::HalconCircle) {
        const QSizeF sizePat = patternSizeInPitch(spec);
        const double dX0 = m * u, dY0 = m * u;                              // 图案区左上角
        const double dW = sizePat.width() * u, dH = sizePat.height() * u;   // 图案区宽高
        const double t = s_dHalconFrame * u;                                // 边框厚度
        painter.fillRect(QRectF(dX0, dY0, dW, t), colorFg);                 // 上
        painter.fillRect(QRectF(dX0, dY0 + dH - t, dW, t), colorFg);        // 下
        painter.fillRect(QRectF(dX0, dY0, t, dH), colorFg);                 // 左
        painter.fillRect(QRectF(dX0 + dW - t, dY0, t, dH), colorFg);        // 右
        painter.setRenderHint(QPainter::Antialiasing, bAntialiasCircles);
        painter.setBrush(colorFg);
        // 20261103 ZJH 定向三角: 直角在左上框内角
        const double a = s_dHalconTriangle * u;
        painter.drawPolygon(QPolygonF({ QPointF(dX0 + t, dY0 + t), QPointF(dX0 + t + a, dY0 + t), QPointF(dX0 + t, dY0 + t + a) }));
    }

    // 20261103 ZJH 圆点: 圆心 = 特征点, 半径 = 直径比 × 格距 / 2
    painter.setRenderHint(QPainter::Antialiasing, bAntialiasCircles);
    painter.setBrush(colorFg);
    const double r = spec.dCircleRatio * u / 2.0;
    for (const QPointF& pt : featurePointsInPitch(spec)) {
        painter.drawEllipse(QPointF(pt.x() * u, pt.y() * u), r, r);
    }
    painter.restore();
}

QImage render(const CalibBoardSpec& specIn, double dPixelPitchMm)
{
    CalibBoardSpec spec = normalized(specIn);
    // 20261103 ZJH 未指定码内格距时按 格距像素 × 点距 推算 (DM 码内容写入物理格距)
    if (spec.dCodePitchMm <= 0.0 && dPixelPitchMm > 0.0) {
        spec.dCodePitchMm = spec.nPitchPx * dPixelPitchMm;
    }
    QImage image(boardSizePx(spec), QImage::Format_Grayscale8);
    image.fill(Qt::white);
    {
        QPainter painter(&image);
        paint(painter, spec, spec.nPitchPx, true);
    }
    // 20261103 ZJH 写入 DPI 元数据 (每米点数 = 1000 / 点距mm), 打印/查看软件可按物理尺寸显示
    if (dPixelPitchMm > 0.0) {
        const int nDpm = static_cast<int>(std::lround(1000.0 / dPixelPitchMm));
        image.setDotsPerMeterX(nDpm);
        image.setDotsPerMeterY(nDpm);
    }
    return image;  // 返回精确像素图
}

bool exportPdf(const CalibBoardSpec& specIn, double dPitchMm, const QString& strPath, QString& strErr)
{
    CalibBoardSpec spec = normalized(specIn);
    spec.dCodePitchMm = dPitchMm;  // PDF 的码内格距 = 打印格距
    // 20261230 PDF 是矢量, 码模块不受屏幕整像素限制: 换成能整除的格距, 模块 = 2 格 / (符号边长 + 2), 与实物一致
    if (spec.eType == BoardType::CognexDm) {
        spec.nPitchPx = (dmLayout(spec).nSymbolSize + 2) * 50;
    }
    // 20261103 ZJH 格距必须为正
    if (dPitchMm <= 0.0) {
        strErr = QStringLiteral("格距必须大于 0");
        return false;
    }
    const QSizeF sizeBoard = boardSizeInPitch(spec);
    QPdfWriter writer(strPath);
    writer.setResolution(s_nPdfResolution);
    writer.setPageSize(QPageSize(QSizeF(sizeBoard.width() * dPitchMm, sizeBoard.height() * dPitchMm),
                                 QPageSize::Millimeter, QStringLiteral("CalibBoard")));
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    writer.setTitle(QStringLiteral("AlignSim 标定板 - %1").arg(typeName(spec.eType)));
    QPainter painter;
    if (!painter.begin(&writer)) {
        strErr = QStringLiteral("无法写入 PDF: %1").arg(strPath);
        return false;
    }
    const double dUnitPerPitch = dPitchMm / 25.4 * s_nPdfResolution;  // 1 格距对应的设备单位
    paint(painter, spec, dUnitPerPitch, true);
    painter.end();
    return true;  // 返回成功
}

std::vector<QPoint> dmCodeCorners(const CalibBoardSpec& specIn)
{
    const CalibBoardSpec spec = normalized(specIn);
    const int s = spec.nCodeSpacing;  // 码间距 (格)
    const int h = s / 2;              // 错排偏移
    const QPoint ptO = dmOrigin(spec);  // 码坐标原点
    std::vector<QPoint> vecPts;
    // 20261103 ZJH 交错网格: (X%s==0 且 Y%s==0) 或 (X%s==h 且 Y%s==h); 码区 2×2 格须完全在图案内
    for (int y = 1; y < spec.nRows; ++y) {
        for (int x = 1; x < spec.nCols; ++x) {
            const int nAx = std::abs(x - ptO.x()) % s, nAy = std::abs(y - ptO.y()) % s;  // h = s/2, 取绝对值不影响判断
            const bool bMain = (nAx == 0) && (nAy == 0);  // 主网格
            const bool bHalf = (nAx == h) && (nAy == h);  // 错排网格
            if (bMain || bHalf) {
                vecPts.emplace_back(x, y);
            }
        }
    }
    return vecPts;  // 返回放码角点 (行优先)
}

int dmCodeSpacingFor(const CalibBoardSpec& specIn)
{
    CalibBoardSpec spec = normalized(specIn);  // 间距已取偶数且 ≥ 4
    // 20261109 ZJH 从当前间距往下每次减 2, 第一个码数够的就是最大可用间距
    for (; spec.nCodeSpacing >= 4; spec.nCodeSpacing -= 2) {
        if (static_cast<int>(dmCodeCorners(spec).size()) >= s_nMinDmCodes) {
            return spec.nCodeSpacing;  // 码数够
        }
    }
    return 4;  // 行列太少, 最密也放不下 4 个, 用最小间距尽量多放
}

QString dmCodeText(const CalibBoardSpec& specIn, int nX, int nY)
{
    const CalibBoardSpec spec = normalized(specIn);
    // 20261103 ZJH 康耐视格式 "X,Y V1 P<格距> MM": 格距用最短十进制表示 (2 → "2", 1.3434 → "1.3434")
    const double dPitch = spec.dCodePitchMm > 0.0 ? spec.dCodePitchMm : 0.0;
    return QStringLiteral("%1,%2 V1 P%3 MM").arg(nX - dmOrigin(spec).x()).arg(nY - dmOrigin(spec).y()).arg(QString::number(dPitch, 'g', 6));
}

DmLayout dmLayout(const CalibBoardSpec& specIn)
{
    const CalibBoardSpec spec = normalized(specIn);
    DmLayout layout;
    // 20261103 ZJH 整板统一符号尺寸: 取所有码内容所需尺寸的最大值 (至少 10)
    layout.nSymbolSize = 10;
    for (const QPoint& pt : dmCodeCorners(spec)) {
        std::vector<int> vecCw;
        const std::string strText = dmCodeText(spec, pt.x(), pt.y()).toStdString();
        if (spec.eType == BoardType::CognexDm) {
            bool bOpenC40 = false;
            DataMatrix::encodeCompact(strText, vecCw, bOpenC40);
        } else {
            DataMatrix::encodeAscii(strText, vecCw);
        }
        layout.nSymbolSize = std::max(layout.nSymbolSize, DataMatrix::symbolSizeFor(static_cast<int>(vecCw.size())));
    }
    // 20261103 ZJH 码区边长 2 格; 符号 + 两侧各 1 模块黑边 = 码区 → 模块 = 2p / (S + 2), 取整数像素
    const double dBlockPx = 2.0 * spec.nPitchPx;
    const int nModPx = static_cast<int>(std::floor(dBlockPx / (layout.nSymbolSize + 2)));
    layout.dModulePx = nModPx >= 1 ? nModPx : dBlockPx / (layout.nSymbolSize + 2);
    const double dCodePx = layout.dModulePx * layout.nSymbolSize;  // 符号边长
    // 20261103 ZJH 居中; 整数模块时偏移也取整, 保证模块边界落在像素边界
    layout.dOffsetPx = nModPx >= 1 ? std::floor((dBlockPx - dCodePx) / 2.0) : (dBlockPx - dCodePx) / 2.0;
    return layout;  // 返回布局
}

bool isDmBoard(BoardType eType)
{
    return eType == BoardType::DmChessboard || eType == BoardType::CognexDm;
}

QPoint dmOrigin(const CalibBoardSpec& spec)
{
    return spec.eType == BoardType::CognexDm ? QPoint(spec.nCols / 2, spec.nRows / 2) : QPoint(0, 0);
}

CalibBoardSpec cognexDmPreset(const CalibBoardSpec& base)
{
    CalibBoardSpec spec = base;
    spec.eType = BoardType::CognexDm;
    spec.nCols = 96;
    spec.nRows = 96;
    spec.nPitchPx = 36;      // 模块正好 4 像素, 与实物比例 (1/9 格) 一致
    spec.nCodeSpacing = 10;
    spec.nMarginPitch = 4;   // 整板 208 mm, A4 纸放得下
    spec.nLabelRepeat = 16;  // 照片上文字约每 16 格重复一次
    spec.bInvert = false;
    spec.bImagePrintPitch = true;  // 导出图像也写 2 mm
    return spec;
}

QString typeName(BoardType eType)
{
    switch (eType) {
    case BoardType::CognexDm: return QStringLiteral("康耐视 DM 码棋盘格");
    case BoardType::CognexL: return QStringLiteral("康耐视 L 形基准棋盘格");
    case BoardType::CognexDotGrid: return QStringLiteral("康耐视圆点阵");
    case BoardType::HalconHex: return QStringLiteral("Halcon 六角圆点板");
    case BoardType::Charuco: return QStringLiteral("ChArUco 板");
    case BoardType::ArucoGrid: return QStringLiteral("ArUco-AprilTag 网格");
    case BoardType::AprilGrid: return QStringLiteral("Kalibr AprilGrid");
    case BoardType::RadonChessboard: return QStringLiteral("带圆点标记棋盘格");
    case BoardType::LineGrid: return QStringLiteral("网格线");
    case BoardType::CrossGrid: return QStringLiteral("十字阵列");
    case BoardType::RingGrid: return QStringLiteral("圆环阵列");
    case BoardType::CircleSymmetric: return QStringLiteral("对称圆点");
    case BoardType::CircleAsymmetric: return QStringLiteral("非对称圆点");
    case BoardType::HalconCircle: return QStringLiteral("Halcon 风格圆点板");
    case BoardType::DmChessboard: return QStringLiteral("DM 码棋盘格 (左上原点)");
    case BoardType::Chessboard:
    default: return QStringLiteral("棋盘格");
    }
}

QString describe(const CalibBoardSpec& specIn, double dPitchMm)
{
    CalibBoardSpec spec = normalized(specIn);
    // 20261103 ZJH 未指定码内格距时与实际格距一致
    if (spec.dCodePitchMm <= 0.0) {
        spec.dCodePitchMm = dPitchMm;
    }
    const QSizeF sizeBoard = boardSizeInPitch(spec);
    const QString strPitch = QString::number(dPitchMm, 'f', 4);
    QString strText = QStringLiteral("图案: %1\n格距/圆心距: %2 mm (%3 px)\n整板尺寸: %4 × %5 mm\n")
                          .arg(typeName(spec.eType), strPitch).arg(spec.nPitchPx)
                          .arg(sizeBoard.width() * dPitchMm, 0, 'f', 3).arg(sizeBoard.height() * dPitchMm, 0, 'f', 3);
    switch (spec.eType) {
    case BoardType::Chessboard:
        strText += QStringLiteral("方格: %1 × %2, 内角点: %3 × %4\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.nCols - 1).arg(spec.nRows - 1);
        strText += QStringLiteral("OpenCV: findChessboardCorners(img, cv::Size(%1, %2), corners); squareSize = %3 mm\n")
                       .arg(spec.nCols - 1).arg(spec.nRows - 1).arg(strPitch);
        strText += QStringLiteral("Halcon: 棋盘格用 find_calib_object 不支持, 建议改用圆点板或 OpenCV 标定\n");
        break;
    case BoardType::CircleSymmetric:
        strText += QStringLiteral("圆点: %1 × %2, 直径 %3 mm\n").arg(spec.nCols).arg(spec.nRows)
                       .arg(spec.dCircleRatio * dPitchMm, 0, 'f', 4);
        strText += QStringLiteral("OpenCV: findCirclesGrid(img, cv::Size(%1, %2), centers, CALIB_CB_SYMMETRIC_GRID); squareSize = %3 mm\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(strPitch);
        break;
    case BoardType::CircleAsymmetric:
        strText += QStringLiteral("圆点: 每行 %1 个 × %2 行 (交错), 直径 %3 mm\n").arg(spec.nCols).arg(spec.nRows)
                       .arg(spec.dCircleRatio * dPitchMm, 0, 'f', 4);
        strText += QStringLiteral("OpenCV: findCirclesGrid(img, cv::Size(%1, %2), centers, CALIB_CB_ASYMMETRIC_GRID); "
                                  "物点 ((2j + i%%2)·s, i·s), s = %3 mm (同行相邻圆心距 2s)\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(strPitch).replace(QStringLiteral("%%"), QStringLiteral("%"));
        break;
    case BoardType::DmChessboard:
    case BoardType::CognexDm: {
        const bool bCognex = spec.eType == BoardType::CognexDm;
        const QPoint ptO = dmOrigin(spec);
        const DmLayout layout = dmLayout(spec);
        const std::vector<QPoint> vecCodes = dmCodeCorners(spec);
        const double dModMm = layout.dModulePx / spec.nPitchPx * dPitchMm;  // 模块物理尺寸
        strText += QStringLiteral("方格: %1 × %2, 内角点: %3 × %4 (格坐标 X = %5..%6, Y = %7..%8, %9为原点)\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.nCols - 1).arg(spec.nRows - 1)
                       .arg(1 - ptO.x()).arg(spec.nCols - 1 - ptO.x()).arg(1 - ptO.y()).arg(spec.nRows - 1 - ptO.y())
                       .arg(bCognex ? QStringLiteral("板中心") : QStringLiteral("左上"));
        if (bCognex) {
            strText += QStringLiteral("VisionPro: CogCalibCheckerboardTool, 特征提取用 CheckerboardExhaustiveMultiRegion / CheckerboardEfficientMultiRegion,\n"
                                      "           FiducialMark = DataMatrixWithGridPitch, 格距 %1 mm\n"
                                      "码为上下镜像 (L 形实边在左、上), 表示 X 向右、Y 向下; 普通读码软件需允许镜像码\n").arg(strPitch);
        }
        strText += QStringLiteral("DM 码: %1 个, 间距 %2 格 (相邻排错开 %3 格); 每个码占以角点为中心的 2×2 格, 黑底白码 (light_on_dark)\n")
                       .arg(vecCodes.size()).arg(spec.nCodeSpacing).arg(spec.nCodeSpacing / 2);
        strText += QStringLiteral("      Data Matrix ECC200 %1×%1 模块, 模块 %2 px = %3 mm\n")
                       .arg(layout.nSymbolSize).arg(layout.dModulePx, 0, 'g', 4).arg(dModMm, 0, 'f', 4);
        if (!vecCodes.empty()) {
            strText += QStringLiteral("码内容: \"X,Y V1 P格距 MM\", 如 \"%1\" = 角点 (%2, %3), 物理坐标 (X·s, Y·s), s = %4 mm\n")
                           .arg(dmCodeText(spec, vecCodes.front().x(), vecCodes.front().y()))
                           .arg(vecCodes.front().x() - ptO.x()).arg(vecCodes.front().y() - ptO.y()).arg(strPitch);
        }
        strText += QStringLiteral("Halcon: create_data_code_2d_model('Data Matrix ECC 200', 'polarity', 'light_on_dark', DataCodeHandle)\n"
                                  "        find_data_code_2d(Image, SymbolXLDs, DataCodeHandle, 'stop_after_result_num', 1000,\n"
                                  "                          ResultHandles, DecodedDataStrings)\n"
                                  "        → 码中心即角点 (X,Y), 由此确定周围角点的格坐标 (saddle_points_sub_pix 亚像素精化)\n"
                                  "        → 物点 (X·s, Y·s, 0) 经 set_calib_data_calib_object 自定义标定物, 再 calibrate_cameras\n");
        // 20261103 ZJH 码太少无法定位, 模块过小读不出码 (实测 Halcon 26 读 2px 模块原图失败, 3px 起成功)
        // 20261109 ZJH 视觉至少 2 个码才定得出板的姿态, 少于 s_nMinDmCodes 即警告
        if (static_cast<int>(vecCodes.size()) < s_nMinDmCodes) {
            strText += QStringLiteral("警告: 板上只有 %1 个码 (建议 ≥ %2 个, 视觉至少要 2 个才定得出姿态), 请减小码间距或增加行列数\n")
                           .arg(vecCodes.size()).arg(s_nMinDmCodes);
        }
        if (layout.dModulePx < 3.0) {
            strText += QStringLiteral("警告: 屏上模块不足 3 px, 读码不可靠, 请增大格距\n");
        }
        strText += QStringLiteral("提示: 相机图像中每个模块应 ≥ 3~4 像素才能稳定读码\n");
        break;
    }
    case BoardType::HalconCircle:
        strText += QStringLiteral("圆点: %1 × %2, 直径 %3 mm, 带外框与左上角定向三角\n").arg(spec.nCols).arg(spec.nRows)
                       .arg(spec.dCircleRatio * dPitchMm, 0, 'f', 4);
        strText += QStringLiteral("Halcon: gen_caltab(%1, %2, %3, %4, 'caltab.descr', 'caltab.ps')  (MarkDist 单位 m)\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(dPitchMm / 1000.0, 0, 'g', 8).arg(spec.dCircleRatio);
        break;
    case BoardType::CognexL: {
        const QPoint ptO = CalibPatterns::cognexOrigin(spec);
        strText += QStringLiteral("方格: %1 × %2, 内角点: %3 × %4; 原点在第 %5 列、第 %6 行角点 (从左上 0 起数), X 向右、Y 向下\n"
                                  "VisionPro: CogCalibCheckerboardTool, 特征提取用 CheckerboardExhaustive / CheckerboardEfficient,\n"
                                  "           FiducialMark = StandardRectangles, 格子 %7 × %7 mm\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.nCols - 1).arg(spec.nRows - 1).arg(ptO.x()).arg(ptO.y()).arg(strPitch);
        break;
    }
    case BoardType::CognexDotGrid: {
        const QPoint ptO = CalibPatterns::cognexOrigin(spec);
        strText += QStringLiteral("圆点: %1 × %2, 直径 %3 mm; 原点在第 %4 列、第 %5 行的圆 (从 0 起数), 过原点的行列点距减半\n"
                                  "+X 向右 (第 3 个点空缺), +Y 向下 (第 1 个点空缺)\n"
                                  "VisionPro: CogCalibCheckerboardTool, 特征提取用 DotGrid, FiducialMark = DotGridAxes, 点距 %6 mm\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(std::min(spec.dCircleRatio, 0.4) * dPitchMm, 0, 'f', 4)
                       .arg(ptO.x()).arg(ptO.y()).arg(strPitch);
        break;
    }
    case BoardType::HalconHex: {
        QStringList lstRow, lstCol;
        for (const QPoint& pt : CalibPatterns::hexFinders(spec)) {
            lstRow << QString::number(pt.y());
            lstCol << QString::number(pt.x());
        }
        strText += QStringLiteral("圆点: %1 行 × 每行 %2 个, 六角排列, 直径 = 点距 / 2, 定位图形 %3 个\n"
                                  "Halcon: create_caltab(%1, %2, %4, [%5], [%6], '%7', 'board.cpd', 'board.ps')  (直径单位 m)\n"
                                  "        生成的 board.cpd 传给 set_calib_data_calib_object, 再用 find_calib_object 识别本板\n")
                       .arg(spec.nRows).arg(spec.nCols).arg(lstRow.size()).arg(dPitchMm / 2000.0, 0, 'g', 8)
                       .arg(lstRow.join(QStringLiteral(", ")), lstCol.join(QStringLiteral(", ")),
                            spec.bInvert ? QStringLiteral("dark_on_light") : QStringLiteral("light_on_dark"));
        break;
    }
    case BoardType::Charuco:
        strText += QStringLiteral("方格: %1 × %2, 标记 %3 个, 字典 %4, 编号从 %5 起\n"
                                  "OpenCV: dict = getPredefinedDictionary(%4)\n"
                                  "        board = CharucoBoard(Size(%1, %2), %6, %7, dict%8)  (方格边长, 标记边长; mm)\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(CalibPatterns::markersNeeded(spec))
                       .arg(CalibPatterns::dictName(spec.eDict)).arg(spec.nFirstId).arg(strPitch)
                       .arg(spec.dMarkerRatio * dPitchMm, 0, 'f', 4)
                       .arg(spec.nFirstId > 0 ? QStringLiteral(", ids = %1 起连续").arg(spec.nFirstId) : QString());
        if (spec.bCharucoLegacy) {
            strText += QStringLiteral("        board.setLegacyPattern(true)  (OpenCV 4.6 之前的排布)\n");
        }
        break;
    case BoardType::ArucoGrid:
        strText += QStringLiteral("标记: %1 × %2, 字典 %3, 编号从 %4 起 (左上角起, 行优先)\n"
                                  "OpenCV: GridBoard(Size(%1, %2), %5, %6, getPredefinedDictionary(%3)%7)  (标记边长, 间隙; mm)\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(CalibPatterns::dictName(spec.eDict)).arg(spec.nFirstId)
                       .arg(spec.dMarkerRatio * dPitchMm, 0, 'f', 4).arg((1.0 - spec.dMarkerRatio) * dPitchMm, 0, 'f', 4)
                       .arg(spec.nFirstId > 0 ? QStringLiteral(", ids = %1 起连续").arg(spec.nFirstId) : QString());
        break;
    case BoardType::AprilGrid:
        strText += QStringLiteral("标记: %1 × %2, tag36h11, 编号 0 在左下角, 向右、向上递增, 黑边 2 模块\n"
                                  "Kalibr aprilgrid.yaml:\n  target_type: 'aprilgrid'\n  tagCols: %1\n  tagRows: %2\n"
                                  "  tagSize: %3    # m\n  tagSpacing: %4  # 间隙 / 标记边长\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.dMarkerRatio * dPitchMm / 1000.0, 0, 'g', 8)
                       .arg((1.0 - spec.dMarkerRatio) / spec.dMarkerRatio, 0, 'g', 8);
        break;
    case BoardType::RadonChessboard: {
        QStringList lstCells;
        for (const QPoint& pt : CalibPatterns::radonMarkers(spec)) {
            lstCells << QStringLiteral("(%1,%2)").arg(pt.x()).arg(pt.y());
        }
        strText += QStringLiteral("方格: %1 × %2, 内角点: %3 × %4, 圆点标记在 %5 格 (列,行, 从 0 起)\n"
                                  "OpenCV: findChessboardCornersSB(img, Size(%3, %4), corners, CALIB_CB_MARKER, meta); 局部入画时加 CALIB_CB_LARGER\n"
                                  "        带 CALIB_CB_MARKER 时返回的角点从左下角起, 先向右再向上排列 (由圆点标记定向)\n"
                                  "        squareSize = %6 mm\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.nCols - 1).arg(spec.nRows - 1)
                       .arg(lstCells.join(QStringLiteral(" "))).arg(strPitch);
        break;
    }
    case BoardType::LineGrid:
        strText += QStringLiteral("格子: %1 × %2, 线交点: %3 × %4, 线宽 %5 mm\n特征点为线中心交点, 间距 %6 mm\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.nCols + 1).arg(spec.nRows + 1)
                       .arg(spec.dLineRatio * dPitchMm, 0, 'f', 4).arg(strPitch);
        break;
    case BoardType::CrossGrid:
        strText += QStringLiteral("十字: %1 × %2, 线宽 %3 mm, 全长 %4 mm\n特征点为十字中心, 间距 %5 mm\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.dLineRatio * dPitchMm, 0, 'f', 4).arg(0.6 * dPitchMm, 0, 'f', 4).arg(strPitch);
        break;
    case BoardType::RingGrid:
        strText += QStringLiteral("圆环: %1 × %2, 外径 %3 mm, 内径 %4 mm\n特征点为环心, 间距 %5 mm\n")
                       .arg(spec.nCols).arg(spec.nRows).arg(spec.dCircleRatio * dPitchMm, 0, 'f', 4)
                       .arg(spec.dCircleRatio * dPitchMm / 2, 0, 'f', 4).arg(strPitch);
        break;
    }
    // 20261230 字典编号不够时, 多出的位置是空的
    if (CalibPatterns::markersNeeded(spec) > CalibPatterns::markersAvailable(spec)) {
        strText += QStringLiteral("警告: 需要 %1 个标记, 字典只剩 %2 个编号可用, 多出的位置没有标记; 请减少行列数、起始编号或换字典\n")
                       .arg(CalibPatterns::markersNeeded(spec)).arg(CalibPatterns::markersAvailable(spec));
    }
    return strText;  // 返回说明文本
}

}  // namespace CalibBoard
