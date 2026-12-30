// 20261230 CalibPatterns —— 各厂家 / 开源库标定板的几何生成
//
// 所有几何以"格距"为单位, 原点为图案区左上角 (不含留白), Y 向下; 绘制时整体缩放, 屏幕 / PNG / PDF 共用
// 规格来源:
//   CognexDm / CognexL / CognexDotGrid: VisionPro 文档 "Checkerboard Calibration Plates"
//       CognexDm 的码内容、编码方式和黑白相位取自实物照片逐模块解码 (厂家未公开编码):
//       码中心在角点 (X,Y), 内容 "X,Y V1 P<格距> MM"; 符号上下镜像 → L 形实边在左、上, 时钟边在右、下,
//       即 X 向右、Y 向下; 角点 X+Y 为偶数处放码, 码区左上原为白格
//   HalconCircle : gen_caltab 输出的 .ps / .descr;  HalconHex: create_caltab 输出的 .ps / .cpd
//   Charuco / ArucoGrid / RadonChessboard: OpenCV CharucoBoard / GridBoard / gen_pattern.py
//   AprilGrid    : Kalibr kalibr_create_target_pdf (编号从左下角起, 标记黑边 2 模块, 角上加黑方块)
#pragma once

#include "sim/CalibBoard.h"

#include <QPainterPath>
#include <vector>

namespace CalibPatterns {

// 20261230 一层图形: 同一路径一次填充 (相邻方块无接缝), 按顺序覆盖
struct Layer {
    bool bForeground = true;  // true = 图案色 (默认黑), false = 背景色 (默认白)
    QPainterPath path;        // 几何 (格距单位)
};

// 20261230 本模块是否负责该板型 (其余仍由 CalibBoard::paint 直接绘制)
bool handles(BoardType eType);
// 20261230 图案区尺寸 (格距单位)
QSizeF patternSize(const CalibBoardSpec& spec);
// 20261230 特征点 (图案区坐标): 角点 / 圆心 / 交点按行优先; ArUco / AprilGrid 为每个标记 4 角 (左上起顺时针)
std::vector<QPointF> featurePoints(const CalibBoardSpec& spec);
// 20261230 生成图层
std::vector<Layer> layers(const CalibBoardSpec& spec);
// 20261230 下方留白里的文字 (图案区坐标; 所有板型通用), 无文字时为空路径
QPainterPath labelPath(const CalibBoardSpec& spec);

// 20261230 字典: 显示名 (OpenCV 常量名) / 数据区边长 / 标记总数
QString dictName(MarkerDict eDict);
int dictBits(MarkerDict eDict);
int dictSize(MarkerDict eDict);
// 20261230 该板需要的标记数 (不带标记的板型为 0) 与字典里从 nFirstId 起实际可用的数量
int markersNeeded(const CalibBoardSpec& spec);
int markersAvailable(const CalibBoardSpec& spec);

// 20261230 Halcon 六角板的定位图形中心 (列, 行); 小板只放 1 个
std::vector<QPoint> hexFinders(const CalibBoardSpec& spec);
// 20261230 带圆点标记棋盘格的 3 个标记格 (列, 行), 位置同 OpenCV 示例 (中间三格)
std::vector<QPoint> radonMarkers(const CalibBoardSpec& spec);
// 20261230 康耐视 L 形基准的原点角点 / 圆点阵的原点圆 (列, 行)
QPoint cognexOrigin(const CalibBoardSpec& spec);

}  // namespace CalibPatterns
