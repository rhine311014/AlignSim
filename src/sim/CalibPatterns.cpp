// 20261230 CalibPatterns 实现
#include "sim/CalibPatterns.h"

#include "sim/DataMatrix.h"
#include "sim/MarkerDictData.h"

#include <QFont>
#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace {

constexpr double s_dHexRow = 0.86602540378443864676;  // 六角排列行距 / 点距 = √3/2
constexpr double s_dRadonMark = 0.17;                 // 棋盘格圆点标记半径 / 格距 (gen_pattern.py)
constexpr double s_dRingInner = 0.5;                  // 圆环内径 / 外径
constexpr double s_dCrossArm = 0.6;                   // 十字全长 / 格距

struct DictInfo {
    const char* szName;     // OpenCV 常量名
    int nBits;              // 数据区边长 (模块)
    int nCount;             // 标记总数
    const uint64_t* pData;  // 码表
};

template <size_t N>
constexpr DictInfo makeDict(const char* szName, int nBits, const uint64_t (&arr)[N])
{
    return { szName, nBits, static_cast<int>(N), arr };
}

const DictInfo& dictInfo(MarkerDict eDict)
{
    using namespace MarkerDictData;
    // 20261230 顺序与 MarkerDict 枚举一致
    static const DictInfo s_arr[] = {
        makeDict("DICT_4X4_1000", 4, s_arr4X4_1000),
        makeDict("DICT_5X5_1000", 5, s_arr5X5_1000),
        makeDict("DICT_6X6_1000", 6, s_arr6X6_1000),
        makeDict("DICT_7X7_1000", 7, s_arr7X7_1000),
        makeDict("DICT_ARUCO_ORIGINAL", 5, s_arrARUCO_ORIGINAL),
        makeDict("DICT_APRILTAG_16h5", 4, s_arrAPRILTAG_16h5),
        makeDict("DICT_APRILTAG_25h9", 5, s_arrAPRILTAG_25h9),
        makeDict("DICT_APRILTAG_36h11", 6, s_arrAPRILTAG_36h11),
        makeDict("DICT_ARUCO_MIP_36h12", 6, s_arrARUCO_MIP_36h12),
    };
    return s_arr[std::clamp(static_cast<int>(eDict), 0, static_cast<int>(std::size(s_arr)) - 1)];
}

QPainterPath newPath()
{
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);  // 相接 / 重叠的方块都算填充
    return path;
}

void addCircle(QPainterPath& path, double dX, double dY, double dRadius)
{
    path.addEllipse(QPointF(dX, dY), dRadius, dRadius);
}

// 20261230 方阵标记: 外围 nBorder 模块黑边 + nBits×nBits 数据区; bReverse 时数据整体转 180°
void addMarker(QPainterPath& path, double dX, double dY, double dSize, uint64_t nCode, int nBits, int nBorder, bool bReverse)
{
    const int n = nBits + 2 * nBorder;  // 标记总模块数
    const auto black = [&](int r, int c) {
        const int i = r - nBorder, j = c - nBorder;
        if (i < 0 || j < 0 || i >= nBits || j >= nBits) {
            return true;  // 黑边
        }
        const int k = i * nBits + j;                               // 行优先序号
        const int nShift = bReverse ? k : nBits * nBits - 1 - k;   // 左上角为最高位
        return ((nCode >> nShift) & 1u) == 0;                      // 1 = 白
    };
    const auto edge = [&](double d0, int i) { return d0 + dSize * i / n; };  // 共用边坐标完全一致, 不留缝
    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n;) {  // 同行连续黑模块合并
            if (!black(r, c)) {
                ++c;
                continue;
            }
            int c1 = c;
            while (c1 < n && black(r, c1)) {
                ++c1;
            }
            path.addRect(QRectF(QPointF(edge(dX, c), edge(dY, r)), QPointF(edge(dX, c1), edge(dY, r + 1))));
            c = c1;
        }
    }
}

double markerGap(const CalibBoardSpec& spec)
{
    return 1.0 - spec.dMarkerRatio;  // 相邻标记间隙 (格距单位)
}

double dotRatio(const CalibBoardSpec& spec)
{
    // 20261230 双密度行列的点距只有半格, 直径超过 0.4 格会粘连
    return std::min(spec.dCircleRatio, 0.4);
}

bool charucoBlack(const CalibBoardSpec& spec, int nRow, int nCol)
{
    // 20261230 OpenCV ≥ 4.6 左上恒为黑格; 旧版在行数为偶数时左上为白格
    const int nShift = (spec.bCharucoLegacy && spec.nRows % 2 == 0) ? 1 : 0;
    return (nRow + nCol + nShift) % 2 == 0;
}

// 20261230 带圆点标记棋盘格的边缘黑格: 朝外的角改成圆弧 (gen_pattern.py), 避免误检外角
void addRadonCell(QPainterPath& path, int nCol, int nRow, int nCols, int nRows)
{
    const bool bL = nCol == 0, bT = nRow == 0, bR = nCol == nCols - 1, bB = nRow == nRows - 1;
    const QRectF rc(nCol, nRow, 1, 1);
    if (!(bL || bT || bR || bB)) {
        path.addRect(rc);
        return;
    }
    QPainterPath cell = newPath();
    cell.moveTo(rc.left(), rc.center().y());
    // 四角依次: 左上 / 右上 / 右下 / 左下; 圆角半径 = 半格 (arcTo 外接矩形即整格)
    if (bL || bT) { cell.arcTo(rc, 180, -90); } else { cell.lineTo(rc.topLeft()); cell.lineTo(rc.center().x(), rc.top()); }
    if (bT || bR) { cell.arcTo(rc, 90, -90); } else { cell.lineTo(rc.topRight()); cell.lineTo(rc.right(), rc.center().y()); }
    if (bR || bB) { cell.arcTo(rc, 0, -90); } else { cell.lineTo(rc.bottomRight()); cell.lineTo(rc.center().x(), rc.bottom()); }
    if (bB || bL) { cell.arcTo(rc, 270, -90); } else { cell.lineTo(rc.bottomLeft()); }
    cell.closeSubpath();
    path.addPath(cell);
}

}  // namespace

namespace CalibPatterns {

bool handles(BoardType eType)
{
    return static_cast<int>(eType) >= static_cast<int>(BoardType::CognexDm);
}

QString dictName(MarkerDict eDict) { return QString::fromLatin1(dictInfo(eDict).szName); }
int dictBits(MarkerDict eDict) { return dictInfo(eDict).nBits; }
int dictSize(MarkerDict eDict) { return dictInfo(eDict).nCount; }

int markersNeeded(const CalibBoardSpec& spec)
{
    switch (spec.eType) {
    case BoardType::ArucoGrid:
    case BoardType::AprilGrid:
        return spec.nCols * spec.nRows;
    case BoardType::Charuco: {
        int nWhite = 0;
        for (int i = 0; i < spec.nRows; ++i) {
            for (int j = 0; j < spec.nCols; ++j) {
                nWhite += charucoBlack(spec, i, j) ? 0 : 1;
            }
        }
        return nWhite;  // 每个白格一个标记
    }
    default:
        return 0;
    }
}

int markersAvailable(const CalibBoardSpec& spec)
{
    // 20261230 AprilGrid 固定 tag36h11、编号从 0 起
    return spec.eType == BoardType::AprilGrid ? dictSize(MarkerDict::April36h11) : dictSize(spec.eDict) - spec.nFirstId;
}

QSizeF patternSize(const CalibBoardSpec& spec)
{
    const double c = spec.nCols, r = spec.nRows;
    switch (spec.eType) {
    case BoardType::HalconHex:
        return QSizeF(c + 2.0, (r - 1.0) * s_dHexRow + 2.5);      // .cpd 的 rim 尺寸
    case BoardType::ArucoGrid:
        return QSizeF(c - markerGap(spec), r - markerGap(spec));  // 首尾标记外侧不留间隙
    case BoardType::AprilGrid:
        return QSizeF(c + markerGap(spec), r + markerGap(spec));  // 四周有角上小方块
    case BoardType::LineGrid:
        return QSizeF(c + spec.dLineRatio, r + spec.dLineRatio);  // 外框线宽各出半条
    default:
        return QSizeF(c, r);
    }
}

std::vector<QPoint> hexFinders(const CalibBoardSpec& spec)
{
    const QPoint ptMid(spec.nCols / 2, spec.nRows / 2);
    // 20261230 比例取自官方 27×31 板: 中心 (15,13), 四角 (6,6)(24,6)(6,20)(24,20); 太小的板放不开, 只放中心一个
    if (spec.nCols < 17 || spec.nRows < 15) {
        return { ptMid };
    }
    const int dx = static_cast<int>(std::lround((spec.nCols - 1) * 0.2));
    const int dy = static_cast<int>(std::lround((spec.nRows - 1) * 0.23));
    return { ptMid, QPoint(dx, dy), QPoint(spec.nCols - 1 - dx, dy), QPoint(dx, spec.nRows - 1 - dy),
             QPoint(spec.nCols - 1 - dx, spec.nRows - 1 - dy) };
}

std::vector<QPoint> radonMarkers(const CalibBoardSpec& spec)
{
    const int c = spec.nCols / 2, r = spec.nRows / 2;
    return { QPoint(c, r - 1), QPoint(c, r), QPoint(c + 1, r) };
}

QPoint cognexOrigin(const CalibBoardSpec& spec)
{
    if (spec.eType == BoardType::CognexL) {
        // 20261230 长条 5×1 起于 (c0, r0), 原点 = (c0+5, r0+4); 长条两端须与白格相邻 → c0+r0 为偶数 (左上角为黑格)
        int c0 = spec.nCols / 2 - 4;
        const int r0 = spec.nRows / 2 - 3;
        if ((c0 + r0) % 2 != 0) {
            ++c0;
        }
        return QPoint(c0 + 5, r0 + 4);
    }
    return QPoint(spec.nCols / 2, spec.nRows / 2);
}

std::vector<QPointF> featurePoints(const CalibBoardSpec& spec)
{
    std::vector<QPointF> vecPts;
    // 20261230 规则阵列: 第 i 行第 j 个点
    const auto grid = [&vecPts](int i0, int i1, int j0, int j1, auto fnPos) {
        for (int i = i0; i < i1; ++i) {
            for (int j = j0; j < j1; ++j) {
                vecPts.push_back(fnPos(i, j));
            }
        }
    };
    switch (spec.eType) {
    case BoardType::CognexDm:
    case BoardType::CognexL:
    case BoardType::Charuco:
    case BoardType::RadonChessboard:
        grid(1, spec.nRows, 1, spec.nCols, [](int i, int j) { return QPointF(j, i); });  // 内角点
        break;
    case BoardType::LineGrid: {
        const double h = spec.dLineRatio / 2;
        grid(0, spec.nRows + 1, 0, spec.nCols + 1, [h](int i, int j) { return QPointF(j + h, i + h); });  // 线交点
        break;
    }
    case BoardType::HalconHex:
        // 20261230 偶数行 (从 0 起) 右移半格
        grid(0, spec.nRows, 0, spec.nCols,
             [](int i, int j) { return QPointF(j + (i % 2 == 0 ? 1.75 : 1.25), i * s_dHexRow + 1.25); });
        break;
    case BoardType::ArucoGrid:
    case BoardType::AprilGrid: {
        const double d0 = spec.eType == BoardType::AprilGrid ? markerGap(spec) : 0.0;
        const double m = spec.dMarkerRatio;
        for (int i = 0; i < spec.nRows; ++i) {
            for (int j = 0; j < spec.nCols; ++j) {
                const QPointF p(j + d0, i + d0);
                vecPts.insert(vecPts.end(), { p, p + QPointF(m, 0), p + QPointF(m, m), p + QPointF(0, m) });
            }
        }
        break;
    }
    default:
        grid(0, spec.nRows, 0, spec.nCols, [](int i, int j) { return QPointF(j + 0.5, i + 0.5); });  // 格心
        break;
    }
    return vecPts;
}

std::vector<Layer> layers(const CalibBoardSpec& spec)
{
    Layer fg{ true, newPath() };        // 底层图案
    Layer bg{ false, newPath() };       // 盖在上面的背景色
    Layer top{ true, newPath() };       // 再盖一层图案色
    const int nC = spec.nCols, nR = spec.nRows;

    switch (spec.eType) {
    case BoardType::CognexDm: {
        const CalibBoard::DmLayout layout = CalibBoard::dmLayout(spec);
        const QPoint ptO = CalibBoard::dmOrigin(spec);
        const std::vector<QPoint> vecCodes = CalibBoard::dmCodeCorners(spec);
        std::set<std::pair<int, int>> setBlock;  // 被码区占用的格 (行, 列)
        for (const QPoint& pt : vecCodes) {
            fg.path.addRect(pt.x() - 1, pt.y() - 1, 2, 2);  // 码区整块涂黑
            for (int k = 0; k < 4; ++k) {
                setBlock.emplace(pt.y() - k / 2, pt.x() - k % 2);
            }
        }
        for (int i = 0; i < nR; ++i) {
            for (int j = 0; j < nC; ++j) {
                // 20261230 相位跟原点走: 角点 X+Y 为偶数时其左上格为白
                if (((j - ptO.x() + i - ptO.y()) % 2 != 0) && setBlock.count({ i, j }) == 0) {
                    fg.path.addRect(j, i, 1, 1);
                }
            }
        }
        const double p = spec.nPitchPx;
        for (const QPoint& pt : vecCodes) {
            DmSymbol sym;
            std::string strErr;
            if (!DataMatrix::encode(CalibBoard::dmCodeText(spec, pt.x(), pt.y()).toStdString(), sym, strErr,
                                    layout.nSymbolSize, true)) {
                continue;  // 内容为短 ASCII, 不会失败
            }
            const auto edge = [&](int nCorner, int i) { return nCorner - 1 + (layout.dOffsetPx + i * layout.dModulePx) / p; };
            for (int r = 0; r < sym.nSize; ++r) {
                for (int c = 0; c < sym.nSize; ++c) {
                    if (sym.dark(sym.nSize - 1 - r, c)) {  // 上下镜像
                        bg.path.addRect(QRectF(QPointF(edge(pt.x(), c), edge(pt.y(), r)),
                                               QPointF(edge(pt.x(), c + 1), edge(pt.y(), r + 1))));
                    }
                }
            }
        }
        break;
    }
    case BoardType::CognexL: {
        const QPoint ptO = cognexOrigin(spec);
        const int c0 = ptO.x() - 5, r0 = ptO.y() - 4;
        const QRect rcLong(c0, r0, 5, 1), rcShort(c0 + 1, r0 + 1, 1, 3);
        for (int i = 0; i < nR; ++i) {
            for (int j = 0; j < nC; ++j) {
                if ((i + j) % 2 == 0 && !rcLong.contains(j, i) && !rcShort.contains(j, i)) {
                    fg.path.addRect(j, i, 1, 1);
                }
            }
        }
        for (const QRect& rc : { rcLong, rcShort }) {  // 白条带 1/4 格黑边
            fg.path.addRect(QRectF(rc));
            bg.path.addRect(QRectF(rc).adjusted(0.25, 0.25, -0.25, -0.25));
        }
        break;
    }
    case BoardType::CognexDotGrid: {
        const double r = dotRatio(spec) / 2;
        for (const QPointF& pt : featurePoints(spec)) {
            addCircle(fg.path, pt.x(), pt.y(), r);
        }
        // 20261230 过原点的行列加半格点; 从原点数第 3 个缺 → +X (向右), 第 1 个缺 → +Y (向下)
        const QPoint ptO = cognexOrigin(spec);
        for (int j = 0; j + 1 < nC; ++j) {
            if (j != ptO.x() + 1) {
                addCircle(fg.path, j + 1.0, ptO.y() + 0.5, r);
            }
        }
        for (int i = 0; i + 1 < nR; ++i) {
            if (i != ptO.y()) {
                addCircle(fg.path, ptO.x() + 0.5, i + 1.0, r);
            }
        }
        break;
    }
    case BoardType::HalconHex: {
        fg.path.addRect(QRectF(QPointF(0, 0), patternSize(spec)));  // 整板黑底
        const std::vector<QPointF> vecPts = featurePoints(spec);
        for (const QPointF& pt : vecPts) {
            addCircle(bg.path, pt.x(), pt.y(), 0.25);  // 直径 = 点距 / 2
        }
        // 20261230 带孔标记相对中心的位置 (0.5 格, 行), 顺序与 hexFinders 一致; 孔半径 = 点半径 / 3
        static const std::vector<std::vector<QPoint>> s_vecHoles = {
            { { -1, -1 }, { 1, -1 }, { -2, 0 }, { 0, 0 }, { -1, 1 }, { 1, 1 } },
            { { -1, -1 }, { -2, 0 }, { 2, 0 }, { -1, 1 } },
            { { -2, 0 }, { 0, 0 }, { 2, 0 }, { 1, 1 } },
            { { -2, 0 }, { 0, 0 }, { 2, 0 }, { -1, 1 } },
            { { -1, -1 }, { 1, -1 }, { -2, 0 }, { -1, 1 } },
        };
        const std::vector<QPoint> vecFinders = hexFinders(spec);
        for (size_t k = 0; k < vecFinders.size(); ++k) {
            const QPointF ptMid = vecPts[static_cast<size_t>(vecFinders[k].y()) * nC + vecFinders[k].x()];
            for (const QPoint& h : s_vecHoles[k]) {
                addCircle(top.path, ptMid.x() + h.x() * 0.5, ptMid.y() + h.y() * s_dHexRow, 0.25 / 3);
            }
        }
        break;
    }
    case BoardType::Charuco: {
        const DictInfo& dict = dictInfo(spec.eDict);
        const double dOff = markerGap(spec) / 2;  // 标记在白格内居中
        int nId = spec.nFirstId;
        for (int i = 0; i < nR; ++i) {
            for (int j = 0; j < nC; ++j) {
                if (charucoBlack(spec, i, j)) {
                    fg.path.addRect(j, i, 1, 1);
                } else if (nId < dict.nCount) {
                    addMarker(fg.path, j + dOff, i + dOff, spec.dMarkerRatio, dict.pData[nId++], dict.nBits, 1, false);
                }
            }
        }
        break;
    }
    case BoardType::ArucoGrid: {
        const DictInfo& dict = dictInfo(spec.eDict);
        for (int k = 0; k < nC * nR && spec.nFirstId + k < dict.nCount; ++k) {
            addMarker(fg.path, k % nC, k / nC, spec.dMarkerRatio, dict.pData[spec.nFirstId + k], dict.nBits, 1, false);
        }
        break;
    }
    case BoardType::AprilGrid: {
        const DictInfo& dict = dictInfo(MarkerDict::April36h11);
        const double g = markerGap(spec);
        for (int k = 0; k < nC * nR && k < dict.nCount; ++k) {
            const int nRow = nR - 1 - k / nC;  // 编号 0 在左下角
            // 20261230 OpenCV 的 AprilTag 码表相对原始码表转了 180°, Kalibr 用原始方向
            addMarker(fg.path, k % nC + g, nRow + g, spec.dMarkerRatio, dict.pData[k], dict.nBits, 2, true);
        }
        for (int i = 0; i <= nR; ++i) {
            for (int j = 0; j <= nC; ++j) {
                fg.path.addRect(QRectF(j, i, g, g));  // 标记四角之间的黑方块
            }
        }
        break;
    }
    case BoardType::RadonChessboard:
        for (int i = 0; i < nR; ++i) {
            for (int j = 0; j < nC; ++j) {
                if ((i + j) % 2 == 0) {
                    addRadonCell(fg.path, j, i, nC, nR);
                }
            }
        }
        for (const QPoint& pt : radonMarkers(spec)) {  // 黑格上白点, 白格上黑点
            addCircle((pt.x() + pt.y()) % 2 == 0 ? bg.path : fg.path, pt.x() + 0.5, pt.y() + 0.5, s_dRadonMark);
        }
        break;
    case BoardType::LineGrid: {
        const double w = spec.dLineRatio;
        for (int j = 0; j <= nC; ++j) {
            fg.path.addRect(QRectF(j, 0, w, nR + w));
        }
        for (int i = 0; i <= nR; ++i) {
            fg.path.addRect(QRectF(0, i, nC + w, w));
        }
        break;
    }
    case BoardType::CrossGrid: {
        const double w = spec.dLineRatio, a = s_dCrossArm;
        for (const QPointF& pt : featurePoints(spec)) {
            fg.path.addRect(QRectF(pt.x() - a / 2, pt.y() - w / 2, a, w));
            fg.path.addRect(QRectF(pt.x() - w / 2, pt.y() - a / 2, w, a));
        }
        break;
    }
    case BoardType::RingGrid:
        for (const QPointF& pt : featurePoints(spec)) {
            addCircle(fg.path, pt.x(), pt.y(), spec.dCircleRatio / 2);
            addCircle(bg.path, pt.x(), pt.y(), spec.dCircleRatio / 2 * s_dRingInner);
        }
        break;
    default:
        break;  // 旧板型不走这里
    }
    std::vector<Layer> vecOut;
    for (Layer* pLayer : { &fg, &bg, &top }) {
        if (!pLayer->path.isEmpty()) {
            vecOut.push_back(std::move(*pLayer));
        }
    }
    return vecOut;
}

QPainterPath labelPath(const CalibBoardSpec& spec)
{
    QPainterPath out = newPath();
    if (spec.strLabel.trimmed().isEmpty() || spec.nMarginPitch < 1) {
        return out;  // 不印
    }
    // 20261230 字高与离图案的距离取自实物照片 (0.92 / 0.58 格); 留白窄时按比例缩小
    const double dHeight = std::min(0.92, spec.nMarginPitch * 0.5);
    const double dGap = std::min(0.58, spec.nMarginPitch * 0.25);
    QFont font(QStringLiteral("Arial"));
    font.setPixelSize(100);
    QPainterPath text = newPath();
    text.addText(0, 0, font, spec.strLabel.trimmed());
    const QRectF rcText = text.boundingRect();
    if (rcText.isEmpty()) {
        return out;
    }
    const QSizeF size = CalibBoard::patternSizeInPitch(spec);
    int nCount = 1;           // 重复次数
    double dStep = 0.0;       // 间隔 (格)
    if (spec.nLabelRepeat > 0) {
        dStep = spec.nLabelRepeat;
        nCount = std::max(1, static_cast<int>(size.width() / dStep));
    }
    // 20261230 太长时缩小, 不与相邻文字或板边相碰
    const double dMaxW = nCount > 1 ? dStep * 0.9 : size.width();
    const double k = std::min(dHeight / rcText.height(), dMaxW / rcText.width());
    for (int i = 0; i < nCount; ++i) {
        const double dCx = size.width() / 2 + (i - (nCount - 1) / 2.0) * dStep;
        QTransform tf;
        tf.translate(dCx - rcText.width() * k / 2, size.height() + dGap);
        tf.scale(k, k);
        tf.translate(-rcText.left(), -rcText.top());
        out.addPath(tf.map(text));
    }
    return out;
}

}  // namespace CalibPatterns
