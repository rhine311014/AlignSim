// 20261103 ZJH CalibBoard —— 相机内参标定板生成 (屏幕 1:1 显示 / PNG / PDF 共用同一绘制函数)
//
// 坐标约定: 标定板局部坐标以"格距 (pitch)"为单位绘制, 原点为图案区左上角 (不含边距/边框)
//   棋盘格         : nCols × nRows 个方格, 内角点 (nCols−1) × (nRows−1); 左上角方格为黑
//   对称圆点       : nCols × nRows 个圆, 圆心 ((j+0.5)·p, (i+0.5)·p)
//   非对称圆点     : OpenCV ASYMMETRIC_GRID 约定, 第 i 行第 j 个圆心 x = (2j + i%2 + 0.5)·p, y = (i + 0.5)·p
//                    (OpenCV patternSize = (nCols, nRows), 其 squareSize 参数 = p)
//   Halcon 风格圆点: nCols × nRows 圆点阵列 + 外围黑色方框 + 左上角定向三角 (近似 caltab, 配套 gen_caltab 参数)
//   DM 码棋盘格    : 康耐视风格 —— 棋盘格上按交错网格稀疏放置 Data Matrix ECC200:
//                    码中心落在内角点 (X,Y) 上, 以其为中心的 2×2 格整块涂黑, 码为黑底白模块 (light_on_dark),
//                    四周留 1 模块黑边; 内容 "X,Y V1 P<格距> MM" (X,Y = 角点格坐标, 0 起, 左上为原点)
//                    网格: X、Y 同为码间距 s 的整数倍, 或同为 s/2 的奇数倍 (相邻两排错开半个间距)
//                    相机只拍到局部时也能由码确定角点的绝对坐标 (Halcon find_data_code_2d 原生可读)
//   其余板型 (康耐视 / Halcon 六角 / ChArUco / ArUco / AprilGrid 等) 的几何见 CalibPatterns.h
//
// 精度要点: 屏幕/PNG 输出时格距为整数像素; 棋盘格关闭抗锯齿, 边缘正好落在像素边界;
//           圆点开启抗锯齿 (对称灰度过渡不改变质心, 反而提高亚像素精度)
#pragma once

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QSize>
#include <QString>
#include <vector>

class QPainter;

// 20261103 ZJH 标定板图案 (数值写入配置)
enum class BoardType {
    Chessboard = 0,        // 棋盘格
    CircleSymmetric = 1,   // 对称圆点阵列
    CircleAsymmetric = 2,  // 非对称圆点阵列 (OpenCV)
    HalconCircle = 3,      // Halcon 风格圆点板
    DmChessboard = 4,      // DM 码棋盘格
    CognexDm = 5,          // 康耐视 DataMatrix 棋盘格 (中心原点, 坐标带正负号)
    CognexL = 6,           // 康耐视 L 形基准棋盘格
    CognexDotGrid = 7,     // 康耐视圆点阵 (双密度行列定原点)
    HalconHex = 8,         // Halcon 六角排列圆点板 (create_caltab)
    Charuco = 9,           // OpenCV ChArUco
    ArucoGrid = 10,        // OpenCV ArUco / AprilTag 网格 (GridBoard)
    AprilGrid = 11,        // Kalibr AprilGrid (tag36h11)
    RadonChessboard = 12,  // OpenCV 带圆点标记棋盘格 (findChessboardCornersSB)
    LineGrid = 13,         // 网格线
    CrossGrid = 14,        // 十字阵列
    RingGrid = 15,         // 圆环阵列
};
inline constexpr int s_nBoardTypeCount = 16;  // 图案种类数

// 20261230 标记字典 (数值写入配置)
enum class MarkerDict {
    Aruco4x4 = 0,       // DICT_4X4_1000 (_50/_100/_250 是它的前缀, 编号通用)
    Aruco5x5 = 1,       // DICT_5X5_1000
    Aruco6x6 = 2,       // DICT_6X6_1000
    Aruco7x7 = 3,       // DICT_7X7_1000
    ArucoOriginal = 4,  // DICT_ARUCO_ORIGINAL
    April16h5 = 5,      // DICT_APRILTAG_16h5
    April25h9 = 6,      // DICT_APRILTAG_25h9
    April36h11 = 7,     // DICT_APRILTAG_36h11
    ArucoMip36h12 = 8,  // DICT_ARUCO_MIP_36h12
};

// 20261103 ZJH 标定板参数
struct CalibBoardSpec {
    BoardType eType = BoardType::Chessboard;
    int nCols = 10;               // 列数 (棋盘格为方格数; 圆点为每行圆数)
    int nRows = 7;                // 行数
    int nPitchPx = 40;            // 格距 / 圆心距 (像素, 屏幕与 PNG 输出用)
    double dCircleRatio = 0.5;    // 圆直径 / 圆心距 (圆点类)
    int nCodeSpacing = 10;        // DM 码间距 (格, 偶数 ≥ 4; 同排相邻码间隔, 相邻排错开一半)
    double dCodePitchMm = 0.0;    // 写入 DM 码内容的格距 (mm); ≤ 0 时写 0
    int nMarginPitch = 1;         // 四周白色留白 (以格距为单位; 识别算法需要静区)
    bool bInvert = false;         // 黑白反色 (Halcon 六角板默认黑底白点, 反色后为白底黑点)
    // 20261230 以下为新板型参数
    MarkerDict eDict = MarkerDict::Aruco4x4;  // ChArUco / ArUco 网格的标记字典
    int nFirstId = 0;             // 第一个标记的编号 (ChArUco / ArUco 网格)
    double dMarkerRatio = 0.75;   // 标记边长 / 格距 (ChArUco / ArUco 网格 / AprilGrid)
    double dLineRatio = 0.05;     // 线宽 / 格距 (网格线 / 十字)
    bool bCharucoLegacy = false;  // ChArUco 旧版排布 (OpenCV 4.6 之前; 只在行数为偶数时有差别)
    QString strLabel;             // 印在图案下方留白里的文字 (空 = 不印; 留白为 0 时不印)
    bool bImagePrintPitch = false;  // 导出图像的 DPI 和码内格距按打印格距 (false = 按屏幕点距)
    int nLabelRepeat = 0;         // 文字重复间隔 (格); 0 = 只印一处, 居中
};

namespace CalibBoard {

// 20261103 ZJH 参数合法化: 行列 ≥ 2 (非对称圆点行 ≥ 3)、格距 ≥ 4px、直径比 0.1~0.9、边距 0~10
CalibBoardSpec normalized(const CalibBoardSpec& spec);

// 20261103 ZJH 图案区尺寸 (以格距为单位, 不含边距; Halcon 含边框)
QSizeF patternSizeInPitch(const CalibBoardSpec& spec);
// 20261103 ZJH 整板尺寸 (以格距为单位, 含边距)
QSizeF boardSizeInPitch(const CalibBoardSpec& spec);
// 20261103 ZJH 整板像素尺寸 (格距 = nPitchPx)
QSize boardSizePx(const CalibBoardSpec& spec);
// 20261109 ZJH 按屏幕物理像素铺满: 取能放下整板的最大整数格距; bGrowGrid 时再把列/行加到放得下的最大值;
//   DM 码棋盘格再按 dmCodeSpacingFor 调码间距 (保证码数够). sizeScreenPx 为空时原样返回
CalibBoardSpec fitToScreen(const CalibBoardSpec& spec, const QSize& sizeScreenPx, bool bGrowGrid);

// 20261103 ZJH 特征点理论位置 (以格距为单位, 整板坐标含边距):
//   棋盘格 = 内角点 (行优先); 圆点 = 圆心 (行优先)
std::vector<QPointF> featurePointsInPitch(const CalibBoardSpec& spec);

// 20261103 ZJH 在 painter 上绘制整板, 1 个格距 = dUnitPerPitch 个 painter 单位, 左上角在 painter 原点
// bAntialiasCircles: 圆点是否抗锯齿 (屏幕/PNG 建议 true; PDF 为矢量无所谓)
void paint(QPainter& painter, const CalibBoardSpec& spec, double dUnitPerPitch, bool bAntialiasCircles = true);

// 20261103 ZJH 渲染为精确像素的灰度图 (格距 = nPitchPx); dPixelPitchMm > 0 时写入对应 DPI 元数据
QImage render(const CalibBoardSpec& spec, double dPixelPitchMm = 0.0);

// 20261103 ZJH 导出 PDF (矢量), 1 个格距 = dPitchMm 毫米, 页面大小 = 整板物理尺寸
bool exportPdf(const CalibBoardSpec& spec, double dPitchMm, const QString& strPath, QString& strErr);

// 20261103 ZJH 视觉软件参数说明 (图案数量、间距、OpenCV / Halcon 调用写法); dPitchMm 为实际格距
QString describe(const CalibBoardSpec& spec, double dPitchMm);

// 20261103 ZJH DM 码棋盘格布局 (以 nPitchPx 像素格距计算, 保证屏幕/PNG 输出时模块为整数像素)
//   码区 = 以码角点为中心的 2×2 格 (边长 2·格距), 符号居中, 四周至少 1 模块黑边
struct DmLayout {
    int nSymbolSize = 0;   // 符号边长 (模块数, 整板统一)
    double dModulePx = 0;  // 模块边长 (像素, 放得下 1px 模块时为整数)
    double dOffsetPx = 0;  // 符号左上角相对码区左上角的偏移 (像素)
};
DmLayout dmLayout(const CalibBoardSpec& spec);
// 20261103 ZJH 放码的内角点 (格坐标 X 列, Y 行; 均在 1..nCols−1 / 1..nRows−1 内)
std::vector<QPoint> dmCodeCorners(const CalibBoardSpec& spec);
// 20261109 ZJH 板上至少要有的码数: 视觉至少 2 个码才定得出板的姿态, 局部拍摄/遮挡再留余量
inline constexpr int s_nMinDmCodes = 4;
// 20261109 ZJH 不超过当前间距、能放下 ≥ s_nMinDmCodes 个码的最大偶数码间距; 都放不下时返回最小 4
int dmCodeSpacingFor(const CalibBoardSpec& spec);
// 20261103 ZJH 角点 (nX, nY) 处的码内容, 如 "80,90 V1 P2 MM"
QString dmCodeText(const CalibBoardSpec& spec, int nX, int nY);

// 20261103 ZJH 图案显示名
QString typeName(BoardType eType);

// 20261230 带 DataMatrix 码的棋盘格 (两种坐标约定)
bool isDmBoard(BoardType eType);
// 20261230 放得下时码内坐标原点所在的角点 (列, 行): 中心原点板为中心角点, 其余为 (0, 0)
QPoint dmOrigin(const CalibBoardSpec& spec);
// 20261230 与原厂样板一致的参数: 96×96 格, 2 mm, 码间距 10, 码坐标 ±48 (整个图案 192×192 mm); 其余参数沿用 base
CalibBoardSpec cognexDmPreset(const CalibBoardSpec& base);

}  // namespace CalibBoard
