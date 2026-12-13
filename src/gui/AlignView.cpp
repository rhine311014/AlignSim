// 20261024 ZJH AlignView / ViewWindow 实现
#include "gui/AlignView.h"

#include "motion/Stage.h"
#include "sim/AlignScene.h"

#include <QComboBox>
#include <QFont>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QScreen>
#include <QWindow>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace {
// 20261026 ZJH 针对黑白工业相机高对比度重新规划配色:
//   - 相机视野底色: 纯白 #FFFFFF (灰度 255)
//   - 目标 Mark / 标定 Mark / 纯净相机对象 Mark: 纯黑 #000000 (灰度 0, 对比度 255:0)
//   - 全局视图同时显示目标与对象时, 对象 Mark 用碳黑深藏青 #08182E (灰度 18, 黑白相机下仍为近纯黑高对比, 人眼可微辨)
const QColor s_colorTarget(0, 0, 0);            // 目标 Mark: 纯黑 (灰度 0)
const QColor s_colorObject(0, 0, 0);            // 对象 Mark (单显/相机拍屏): 纯黑 (灰度 0)
const QColor s_colorObjectDual(8, 24, 46);      // 对象 Mark (全局双显区分): 碳黑藏青 (灰度 18)
const QColor s_colorCalib(0, 0, 0);             // 标定 Mark: 纯黑 (灰度 0, 避免彩色在黑白相机下灰度偏浅抓空)
const QColor s_colorBackground(255, 255, 255);  // 相机视野底色: 纯白 (灰度 255)
const QColor s_colorLetterbox(30, 34, 42);      // 视野外留边: 深石板灰
const QColor s_colorGlobalBg(226, 232, 240);    // 全局视图视野外画布底色: 柔和浅灰蓝
}

// ============================================================
// WorldViewMapper
// ============================================================
void WorldViewMapper::setup(const QRectF& rcWorld, const QRectF& rcScreen, bool bYDown)
{
    m_rcWorld = rcWorld;
    m_bYDown = bYDown;
    // 20261024 ZJH 等比缩放: 取宽高两个方向缩放比的较小值, 世界区域整体可见
    const double dSx = rcWorld.width() > 0 ? rcScreen.width() / rcWorld.width() : 1.0;
    const double dSy = rcWorld.height() > 0 ? rcScreen.height() / rcWorld.height() : 1.0;
    m_dScale = std::max(1e-6, std::min(dSx, dSy));
    // 20261024 ZJH 居中偏移
    m_dOffX = rcScreen.left() + (rcScreen.width() - rcWorld.width() * m_dScale) / 2.0;
    m_dOffY = rcScreen.top() + (rcScreen.height() - rcWorld.height() * m_dScale) / 2.0;
}

void WorldViewMapper::setupFixed(const QPointF& ptWorldCenter, double dPxPerMm, const QRectF& rcScreen, bool bYDown)
{
    m_bYDown = bYDown;
    m_dScale = std::max(1e-6, dPxPerMm);
    // 20261025 ZJH 整个控件就是可见世界区域: 宽高 = 像素 / 比例, 以 ptWorldCenter 为中心
    const double dWorldW = rcScreen.width() / m_dScale;
    const double dWorldH = rcScreen.height() / m_dScale;
    m_rcWorld = QRectF(ptWorldCenter.x() - dWorldW / 2, ptWorldCenter.y() - dWorldH / 2, dWorldW, dWorldH);
    m_dOffX = rcScreen.left();
    m_dOffY = rcScreen.top();
}

QPointF WorldViewMapper::toScreen(const QPointF& ptWorld) const
{
    const double dSx = m_dOffX + (ptWorld.x() - m_rcWorld.left()) * m_dScale;
    // 20261024 ZJH Y 朝上时以世界区域上边 (最大 Y) 为屏幕顶部
    const double dSy = m_bYDown ? m_dOffY + (ptWorld.y() - m_rcWorld.top()) * m_dScale
                                : m_dOffY + (m_rcWorld.bottom() - ptWorld.y()) * m_dScale;
    return QPointF(dSx, dSy);  // 返回屏幕坐标
}

QPointF WorldViewMapper::toWorld(const QPointF& ptScreen) const
{
    const double dWx = m_rcWorld.left() + (ptScreen.x() - m_dOffX) / m_dScale;
    const double dWy = m_bYDown ? m_rcWorld.top() + (ptScreen.y() - m_dOffY) / m_dScale
                                : m_rcWorld.bottom() - (ptScreen.y() - m_dOffY) / m_dScale;
    return QPointF(dWx, dWy);
}

QRectF WorldViewMapper::worldRectOnScreen() const
{
    return QRectF(m_dOffX, m_dOffY, m_rcWorld.width() * m_dScale, m_rcWorld.height() * m_dScale);
}

void WorldViewMapper::applyLocalFrame(QPainter& painter, const QPointF& ptWorld, double dAngleDeg) const
{
    painter.translate(toScreen(ptWorld));
    // 20261024 ZJH 先缩放 (Y 朝上时翻转 Y), 再旋转: 局部坐标与世界坐标手性一致, 正角度始终为世界逆时针
    painter.scale(m_dScale, m_bYDown ? m_dScale : -m_dScale);
    painter.rotate(dAngleDeg);
}

// ============================================================
// Mark 绘制
// ============================================================
void drawMarkShape(QPainter& painter, int nShape, double dSize, double dLineWidth, const QColor& color, bool bDefect)
{
    QPen pen(color, dLineWidth, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);  // 线宽单位 mm (已缩放)
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const double dHalf = dSize / 2.0;
    switch (static_cast<MarkShape>(nShape)) {
    case MarkShape::Circle:
        // 20261024 ZJH 实心圆
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(QPointF(0, 0), dHalf, dHalf);
        break;
    case MarkShape::LCorner: {
        // 20261024 ZJH L 角: 角点在原点, 两臂沿 +X 和 +Y, 臂宽 = 2 倍线宽
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        const double dArm = dLineWidth * 2.0;
        painter.drawRect(QRectF(0, 0, dSize, dArm));
        painter.drawRect(QRectF(0, 0, dArm, dSize));
        break;
    }
    case MarkShape::Rect:
        // 20261024 ZJH 实心正方形
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRect(QRectF(-dHalf, -dHalf, dSize, dSize));
        break;
    case MarkShape::CrossCircle:
        // 20261024 ZJH 圆环 + 内十字
        painter.drawEllipse(QPointF(0, 0), dHalf, dHalf);
        painter.drawLine(QPointF(-dHalf * 0.7, 0), QPointF(dHalf * 0.7, 0));
        painter.drawLine(QPointF(0, -dHalf * 0.7), QPointF(0, dHalf * 0.7));
        break;
    case MarkShape::HollowRect:
        // 20261105 ZJH 空心方框: 边长 = 尺寸, 线宽 = 线宽 (线压在边长上, 外沿多出半个线宽); 中间是空的, 对象小块放进去不遮挡
        painter.drawRect(QRectF(-dHalf, -dHalf, dSize, dSize));
        break;
    case MarkShape::Ring:
        // 20261105 ZJH 圆环: 直径 = 尺寸, 只描边不填充
        painter.drawEllipse(QPointF(0, 0), dHalf, dHalf);
        break;
    case MarkShape::Cross:
    default:
        // 20261024 ZJH 十字
        painter.drawLine(QPointF(-dHalf, 0), QPointF(dHalf, 0));
        painter.drawLine(QPointF(0, -dHalf), QPointF(0, dHalf));
        break;
    }
    // 20261026 ZJH 模拟边缘缺口与旁侧小污点瑕疵, 供测试视觉边缘抗干扰能力
    if (bDefect) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawEllipse(QPointF(dSize * 0.22, 0.0), dLineWidth * 0.55, dLineWidth * 0.55);
        painter.setBrush(color);
        painter.drawEllipse(QPointF(-dSize * 0.28, dSize * 0.26), dLineWidth * 0.45, dLineWidth * 0.45);
    }
}

void drawOpticalNoiseOverlay(QPainter& painter, const QRectF& rcArea, int nNoiseLevel)
{
    if (nNoiseLevel <= 0 || rcArea.isEmpty()) {
        return;
    }
    const int nClamped = std::clamp(nNoiseLevel, 1, 100);
    painter.save();
    // 1. 模拟镜头渐晕/斜射光照不均
    QLinearGradient grad(rcArea.topLeft(), rcArea.bottomRight());
    grad.setColorAt(0.0, QColor(0, 0, 0, nClamped));
    grad.setColorAt(0.5, QColor(0, 0, 0, 0));
    grad.setColorAt(1.0, QColor(0, 0, 0, nClamped * 3 / 2));
    painter.fillRect(rcArea, grad);

    // 2. 模拟传感器散斑噪点 (固定伪随机序列, 保证不闪烁)
    const int nDots = std::min(1200, static_cast<int>(rcArea.width() * rcArea.height() * 0.002 * (nClamped / 15.0 + 0.5)));
    uint32_t uState = 0x9E3779B9u;
    auto nextRand = [&uState]() {
        uState ^= uState << 13;
        uState ^= uState >> 17;
        uState ^= uState << 5;
        return static_cast<double>(uState & 0xFFFFu) / 65535.0;
    };
    painter.setPen(QPen(QColor(40, 40, 40, std::min(220, nClamped * 2 + 20)), 1.3));
    for (int i = 0; i < nDots; ++i) {
        const double dX = rcArea.left() + nextRand() * rcArea.width();
        const double dY = rcArea.top() + nextRand() * rcArea.height();
        painter.drawPoint(QPointF(dX, dY));
    }
    painter.restore();
}

// ============================================================
// 20261213 ZJH 测试产品绘制
// ============================================================
namespace {
// 20261213 ZJH 一件产品怎么画
enum class ProductLook {
    Solid,    // 实心: 填充色圆角矩形 + 孔色实心孔 (对象, 或对象隐藏时的目标 —— 给相机拍)
    Outline,  // 细框: 圆角矩形轮廓 + 孔圆环 (对象也显示时的目标, 压在对象上面, 看得出对没对到位)
};

// 20261213 ZJH 在 painter 当前坐标系 (产品局部 mm, +Y 已按显示方向翻成屏幕上方) 里画一件产品
// dHaloMm > 0: 先沿轮廓画一圈半透明光晕模拟失焦 (宽 dHaloMm)
void drawProductShape(QPainter& painter, const TestProduct& prod, ProductLook eLook, double dHaloMm)
{
    const double dR = effectiveCornerR(prod);  // 夹取后的圆角半径
    const QRectF rcBody(-prod.dWidth / 2.0, -prod.dHeight / 2.0, prod.dWidth, prod.dHeight);  // 产品外形 (局部 mm)
    const double dHoleR = prod.dHoleDia / 2.0;                 // 孔半径
    const QPointF ptHole(prod.dHoleX, prod.dHoleY);            // 孔心 (局部)
    const bool bHole = prod.dHoleDia > 0.0;                    // 有没有孔
    const QColor colEdge = eLook == ProductLook::Solid ? prod.colFill : prod.colTargetLine;  // 光晕颜色跟边的颜色
    // 20261213 ZJH 失焦光晕: 沿外形 (和孔) 描一圈半透明粗线
    if (dHaloMm > 0.0) {
        QColor colHalo = colEdge;
        colHalo.setAlpha(70);
        painter.setPen(QPen(colHalo, dHaloMm, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(rcBody, dR, dR);
        // 20261213 ZJH 孔边也有光晕 (实心时孔色, 细框时框色)
        if (bHole) {
            QColor colHoleHalo = eLook == ProductLook::Solid ? prod.colHole : prod.colTargetLine;
            colHoleHalo.setAlpha(70);
            painter.setPen(QPen(colHoleHalo, dHaloMm));
            painter.drawEllipse(ptHole, dHoleR, dHoleR);
        }
    }
    // 20261213 ZJH 实心: 无描边填充 + 实心孔
    if (eLook == ProductLook::Solid) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(prod.colFill);
        painter.drawRoundedRect(rcBody, dR, dR);
        // 20261213 ZJH 有孔才画孔
        if (bHole) {
            painter.setBrush(prod.colHole);
            painter.drawEllipse(ptHole, dHoleR, dHoleR);
        }
        return;  // 实心画完
    }
    // 20261213 ZJH 细框: 线居中压在边界上 (线宽 mm, 已在 mm 坐标系里), 不填充
    painter.setPen(QPen(prod.colTargetLine, prod.dTargetLineWidth, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(rcBody, dR, dR);
    // 20261213 ZJH 孔画成圆环轮廓
    if (bHole) {
        painter.drawEllipse(ptHole, dHoleR, dHoleR);
    }
}

// 20261213 ZJH 画测试产品 (相机视图 / 全局视图 / 离屏存图共用): 对象在下、目标在上;
// 两件都显示时目标画细框, 只显示目标时目标画实心 (拍目标那一刻); dHaloMm > 0 画失焦光晕
void drawTestProducts(QPainter& painter, const WorldViewMapper& mapper, const AlignScene* pScene,
                      const AlignDisplay& display, double dHaloMm)
{
    const TestProduct prod = pScene->product();       // 产品参数副本
    const double dSign = pScene->productYSign();      // 局部 Y 翻转符号 (+Y 永远是屏幕上方)
    // 20261213 ZJH 对象: 实心, 随平台运动
    if (display.bShowObject) {
        const MarkWorldPose obj = pScene->objectProductWorld();
        painter.save();
        mapper.applyLocalFrame(painter, obj.ptPos, obj.dAngleDeg);
        painter.scale(1.0, dSign);  // 局部 Y 按显示方向翻转
        drawProductShape(painter, prod, ProductLook::Solid, dHaloMm);
        painter.restore();
    }
    // 20261213 ZJH 目标: 固定位姿; 对象也显示时画细框压在上面, 对象隐藏时画实心给相机拍
    if (display.bShowTarget) {
        painter.save();
        mapper.applyLocalFrame(painter, QPointF(prod.dTargetX, prod.dTargetY), prod.dTargetAngle);
        painter.scale(1.0, dSign);
        drawProductShape(painter, prod, display.bShowObject ? ProductLook::Outline : ProductLook::Solid, dHaloMm);
        painter.restore();
    }
}

// 20261213 ZJH 全局视图: 在可见那件产品的 4 个角点外侧标点号 1~4 (相机视图不标, 保持干净)
void drawProductCornerLabels(QPainter& painter, const WorldViewMapper& mapper, const AlignScene* pScene, const AlignDisplay& display)
{
    // 20261213 ZJH 两件都不显示就不标
    if (!display.bShowObject && !display.bShowTarget) {
        return;
    }
    const bool bTarget = !display.bShowObject;                       // 对象显示时标对象, 否则标目标
    const std::vector<QPointF> vecCorners = pScene->productCorners(bTarget);  // 世界角点 (点号顺序)
    QPointF ptCenter;  // 角点质心 (用来把标注往外推)
    for (const QPointF& pt : vecCorners) {
        ptCenter += mapper.toScreen(pt);
    }
    ptCenter /= static_cast<double>(std::max<std::size_t>(1, vecCorners.size()));
    painter.save();
    QFont font = painter.font();
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(QColor(30, 41, 59));
    for (std::size_t i = 0; i < vecCorners.size(); ++i) {  // 逐角标号
        const QPointF ptScreen = mapper.toScreen(vecCorners[i]);
        QPointF ptDir = ptScreen - ptCenter;                // 质心 → 角点方向
        const double dLen = std::hypot(ptDir.x(), ptDir.y());
        ptDir = dLen > 1e-6 ? ptDir / dLen : QPointF(1, 0);
        const QPointF ptText = ptScreen + ptDir * 12.0;     // 往外推 12 px
        painter.drawText(QRectF(ptText - QPointF(8, 8), QSizeF(16, 16)), Qt::AlignCenter, QString::number(i + 1));
    }
    painter.restore();
}
}  // namespace

// ============================================================
// AlignView
// ============================================================
AlignView::AlignView(AlignScene* pScene, int nCameraIndex, QWidget* pParent)
    : QWidget(pParent)
    , m_pScene(pScene)
    , m_nCameraIndex(nCameraIndex)
{
    setMinimumSize(160, 120);
    setMouseTracking(true);  // 20261106 ZJH 启用鼠标移动追踪, 实时显示世界/像素坐标
    // 20261024 ZJH 场景或平台变化时重绘 (信号可能来自脚本线程, 用排队连接回到界面线程)
    connect(m_pScene, &AlignScene::changed, this, qOverload<>(&QWidget::update), Qt::QueuedConnection);
    connect(m_pScene->stage(), &Stage::changed, this, qOverload<>(&QWidget::update), Qt::QueuedConnection);
}

void AlignView::setCameraIndex(int nIndex)
{
    m_nCameraIndex = nIndex;
    update();
}

QRectF AlignView::worldRect() const
{
    const std::vector<AlignCamera> vecCams = m_pScene->cameras();
    // 20261024 ZJH 相机模式: 正好是该相机视野
    if (m_nCameraIndex >= 0 && m_nCameraIndex < static_cast<int>(vecCams.size())) {
        const AlignCamera& cam = vecCams[m_nCameraIndex];
        return QRectF(cam.dCenterX - cam.dFovW / 2, cam.dCenterY - cam.dFovH / 2, cam.dFovW, cam.dFovH);
    }
    // 20261024 ZJH 全局模式: 所有相机视野 + 所有 Mark 的外包框, 四周留 10%
    QRectF rcAll;
    for (const AlignCamera& cam : vecCams) {
        rcAll = rcAll.united(QRectF(cam.dCenterX - cam.dFovW / 2, cam.dCenterY - cam.dFovH / 2, cam.dFovW, cam.dFovH));
    }
    for (const MarkPair& mark : m_pScene->marks()) {
        rcAll = rcAll.united(QRectF(mark.dTargetX - 1, mark.dTargetY - 1, 2, 2));
    }
    // 20261213 ZJH 测试产品启用: 包含目标产品外包框
    const TestProduct prod = m_pScene->product();
    if (prod.bEnabled) {
        const double dR = std::hypot(prod.dWidth, prod.dHeight) / 2.0;  // 外接圆半径
        rcAll = rcAll.united(QRectF(prod.dTargetX - dR, prod.dTargetY - dR, dR * 2.0, dR * 2.0));
    }
    rcAll = rcAll.united(QRectF(m_pScene->stage()->rotCenter() - QPointF(1, 1), QSizeF(2, 2)));  // 包含旋转中心
    // 20261024 ZJH 没有任何内容时给一个默认 100x75 区域
    if (rcAll.isEmpty()) {
        rcAll = QRectF(-50, -37.5, 100, 75);
    }
    const double dRatio = m_pScene->display().bShowStage ? 0.24 : 0.10;
    const double dMargin = std::max(rcAll.width(), rcAll.height()) * dRatio;
    return rcAll.adjusted(-dMargin, -dMargin, dMargin, dMargin);  // 返回带边距区域
}

void AlignView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const std::vector<AlignCamera> vecCams = m_pScene->cameras();
    const AlignDisplay display = m_pScene->display();
    // 20261025 ZJH 相机模式: 下标必须有效 (相机被删后退化为全局视图)
    const bool bCameraMode = m_nCameraIndex >= 0 && m_nCameraIndex < static_cast<int>(vecCams.size());
    const bool bFixed = display.bFixedScale;  // 20261026 ZJH 单画面模式下全局视图与相机视图均支持固定比例
    WorldViewMapper mapper;
    if (bFixed) {
        const QPointF ptCenter = bCameraMode
            ? QPointF(vecCams[m_nCameraIndex].dCenterX, vecCams[m_nCameraIndex].dCenterY)
            : worldRect().center();
        mapper.setupFixed(ptCenter, display.dPxPerMm, rect(), display.bYDown);
    } else {
        QRectF rcW = worldRect();
        if (m_dZoom != 1.0 || !m_ptPanWorld.isNull()) {
            const QPointF ptCenter = rcW.center() + m_ptPanWorld;
            const double dW = rcW.width() / m_dZoom;
            const double dH = rcW.height() / m_dZoom;
            rcW = QRectF(ptCenter.x() - dW / 2.0, ptCenter.y() - dH / 2.0, dW, dH);
        }
        mapper.setup(rcW, rect(), display.bYDown);
    }

    // 20261026 ZJH 背景: 相机模式视野外深石板灰 + 视野内纯白 #FFFFFF; 全局模式视野外柔和浅灰蓝
    painter.fillRect(rect(), bCameraMode ? s_colorLetterbox : s_colorGlobalBg);
    if (bCameraMode) {
        painter.fillRect(mapper.worldRectOnScreen(), s_colorBackground);
        painter.setClipRect(mapper.worldRectOnScreen());  // Mark 超出视野部分不画
    }

    const std::vector<MarkPair> vecMarks = m_pScene->marks();
    const MarkStyle style = m_pScene->style();

    // 20261026 ZJH 全局模式: 先在底层绘制对位平台台面外框 (在相机视野纯白背景之前绘制, 绝不污染相机视野内部纯白底色!)
    Stage* pStage = m_pScene->stage();
    const StageGeometry geo = pStage->geometry();
    const Pose poseAct = pStage->pose();
    const AxisValues axesAct = pStage->actualAxes();
    const QPointF ptRcHome = pStage->actualRotCenter();
    const QPointF ptRcWorld = pStage->mapFromHome(ptRcHome);
    const double dStageAngle = pStage->mapAngleFromHome(0.0);
    double dHalfW = 28.0;
    double dHalfH = 20.0;
    for (const AlignCamera& cam : vecCams) {
        dHalfW = std::max(dHalfW, std::abs(cam.dCenterX - ptRcHome.x()) + cam.dFovW * 0.58);
        dHalfH = std::max(dHalfH, std::abs(cam.dCenterY - ptRcHome.y()) + cam.dFovH * 0.58);
    }
    for (const MarkPair& mark : vecMarks) {
        dHalfW = std::max(dHalfW, std::abs(mark.dObjectX - ptRcHome.x()) + 12.0);
        dHalfH = std::max(dHalfH, std::abs(mark.dObjectY - ptRcHome.y()) + 10.0);
    }

    const TestProduct prodCfg = m_pScene->product();  // 20261213 ZJH 测试产品 (启用时取代 Mark 对)
    if (prodCfg.bEnabled) {
        // 20261213 ZJH 台面要盖住对象产品 (外接圆半径 + 留边)
        const double dR = std::hypot(prodCfg.dWidth, prodCfg.dHeight) / 2.0;
        dHalfW = std::max(dHalfW, std::abs(prodCfg.dObjectX - ptRcHome.x()) + dR + 6.0);
        dHalfH = std::max(dHalfH, std::abs(prodCfg.dObjectY - ptRcHome.y()) + dR + 6.0);
    }

    if (!bCameraMode && display.bShowStage) {
        painter.save();
        mapper.applyLocalFrame(painter, ptRcWorld, dStageAngle);
        const double dPxMm = 1.0 / std::max(1e-6, mapper.scale());
        const QRectF rcTable(-dHalfW, -dHalfH, dHalfW * 2.0, dHalfH * 2.0);
        painter.setPen(QPen(QColor(37, 99, 235, 210), 2.0 * dPxMm, Qt::SolidLine));
        painter.setBrush(QColor(219, 234, 254, 140));
        painter.drawRoundedRect(rcTable, 6.0 * dPxMm, 6.0 * dPxMm);
        painter.setPen(QPen(QColor(59, 130, 246, 130), 1.0 * dPxMm, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(rcTable.adjusted(4.0 * dPxMm, 4.0 * dPxMm, -4.0 * dPxMm, -4.0 * dPxMm), 4.0 * dPxMm, 4.0 * dPxMm);
        // 台面四角安装定位孔
        painter.setPen(QPen(QColor(37, 99, 235, 190), 1.4 * dPxMm));
        painter.setBrush(Qt::white);
        const double dHoleOff = 9.0 * dPxMm;
        const double dHoleR = 3.0 * dPxMm;
        for (const QPointF& ptCorner : { QPointF(-dHalfW + dHoleOff, -dHalfH + dHoleOff),
                                         QPointF(dHalfW - dHoleOff, -dHalfH + dHoleOff),
                                         QPointF(dHalfW - dHoleOff, dHalfH - dHoleOff),
                                         QPointF(-dHalfW + dHoleOff, dHalfH - dHoleOff) }) {
            painter.drawEllipse(ptCorner, dHoleR, dHoleR);
        }
        painter.restore();
    }

    // 20261026 ZJH 全局模式: 画每个相机的纯白视野框 (100% #FFFFFF 覆盖底层台面底色), 并将相机名称画在视野框【上方外部】避免干扰黑白相机抓取
    if (!bCameraMode) {
        for (const AlignCamera& cam : vecCams) {
            const QPointF ptA = mapper.toScreen(QPointF(cam.dCenterX - cam.dFovW / 2, cam.dCenterY - cam.dFovH / 2));
            const QPointF ptB = mapper.toScreen(QPointF(cam.dCenterX + cam.dFovW / 2, cam.dCenterY + cam.dFovH / 2));
            const QRectF rcCam = QRectF(ptA, ptB).normalized();
            painter.fillRect(rcCam, s_colorBackground);
            painter.setPen(QPen(QColor(100, 116, 139), 1.2, Qt::DashLine));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(rcCam);
            if (display.bShowStage) {
                painter.setPen(QColor(30, 41, 59));
                painter.drawText(rcCam.topLeft() + QPointF(2, -5), cam.strName);
            }
        }
    }

    // 20261213 ZJH 测试产品启用: 画产品 (对象实心、目标细框 / 实心), 不画 Mark 对
    if (prodCfg.bEnabled) {
        drawTestProducts(painter, mapper, m_pScene, display, display.nBlurLevel * 0.20);
        // 20261213 ZJH 全局视图标角点号 1~4
        if (!bCameraMode) {
            drawProductCornerLabels(painter, mapper, m_pScene, display);
        }
    }
    // 20261024 ZJH 画目标 Mark (固定, 纯黑 #000000, 可单独隐藏)
    if (display.bShowTarget && !prodCfg.bEnabled) {
        for (const MarkPair& mark : vecMarks) {
            const double dSz = markDrawSize(mark, style, true);   // 20261105 ZJH 目标尺寸 (该对单独 > 目标尺寸 > 全局)
            const double dLw = mark.dLineWidth > 0.0 ? mark.dLineWidth : style.dLineWidth;
            painter.save();
            mapper.applyLocalFrame(painter, QPointF(mark.dTargetX, mark.dTargetY), mark.dTargetAngle);
            if (display.nBlurLevel > 0) {
                QColor cHalo = s_colorTarget;
                cHalo.setAlpha(70);
                drawMarkShape(painter, static_cast<int>(style.eTargetShape),
                              dSz + display.nBlurLevel * 0.12, dLw + display.nBlurLevel * 0.10, cHalo, false);
            }
            drawMarkShape(painter, static_cast<int>(style.eTargetShape), dSz, dLw, s_colorTarget, display.bSimulateDefect);
            painter.restore();
        }
    }
    // 20261026 ZJH 画对象 Mark (随平台运动: 相机模式或单显时用纯黑 #000000, 全局双显时用灰度18的碳黑藏青, 确保黑白相机 93%~100% 满对比度)
    if (display.bShowObject && !prodCfg.bEnabled) {  // 20261213 ZJH 测试产品启用时不画对象 Mark
        const QColor cObj = (!bCameraMode && display.bShowTarget) ? s_colorObjectDual : s_colorObject;
        for (int i = 0; i < static_cast<int>(vecMarks.size()); ++i) {
            const MarkPair& mark = vecMarks[i];
            const double dSz = markDrawSize(mark, style, false);  // 20261105 ZJH 对象尺寸 (该对单独 > 对象尺寸 > 全局)
            const double dLw = mark.dLineWidth > 0.0 ? mark.dLineWidth : style.dLineWidth;
            const MarkWorldPose obj = m_pScene->objectMarkWorld(i);
            painter.save();
            mapper.applyLocalFrame(painter, obj.ptPos, obj.dAngleDeg);
            if (display.nBlurLevel > 0) {
                QColor cHalo = cObj;
                cHalo.setAlpha(70);
                drawMarkShape(painter, static_cast<int>(style.eObjectShape),
                              dSz + display.nBlurLevel * 0.12, dLw + display.nBlurLevel * 0.10, cHalo, false);
            }
            drawMarkShape(painter, static_cast<int>(style.eObjectShape), dSz, dLw, cObj, display.bSimulateDefect);
            painter.restore();
        }
    }
    // 20261026 ZJH 画对位平台专用标定 Mark (纯黑 #000000, 不在视野内画文字, 防止黑白相机将文字误当特征或因浅色抓空)
    if (display.bShowCalibMark) {
        for (int i = 0; i < static_cast<int>(vecCams.size()); ++i) {
            const MarkWorldPose calibPose = m_pScene->calibMarkWorld(i);
            painter.save();
            mapper.applyLocalFrame(painter, calibPose.ptPos, calibPose.dAngleDeg);
            if (display.nBlurLevel > 0) {
                QColor cHalo = s_colorCalib;
                cHalo.setAlpha(70);
                drawMarkShape(painter, display.nCalibShape,
                              display.dCalibSize + display.nBlurLevel * 0.12,
                              display.dCalibLineWidth + display.nBlurLevel * 0.10, cHalo, false);
            }
            drawMarkShape(painter, display.nCalibShape, display.dCalibSize, display.dCalibLineWidth,
                          s_colorCalib, display.bSimulateDefect);
            painter.restore();
        }
    }
    if (display.nNoiseLevel > 0) {
        drawOpticalNoiseOverlay(painter, bCameraMode ? mapper.worldRectOnScreen() : QRectF(rect()), display.nNoiseLevel);
    }

    // 20261026 ZJH 全局模式: 在相机视野外部绘制平台状态铭牌、UVW 驱动支点与旋转中心 (可由 display.bShowStage 一键隐藏)
    if (!bCameraMode) {
        if (display.bShowStage) {
            // 台面左上角状态铭牌 (位于台面外侧上方)
            const QPointF ptTableTopLeft = mapper.toScreen(pStage->mapFromHome(ptRcHome + QPointF(-dHalfW, display.bYDown ? -dHalfH : dHalfH)));
            painter.setPen(QColor(30, 64, 175));
            painter.drawText(ptTableTopLeft + QPointF(4, -8),
                             QStringLiteral("对位平台 [%1]  X=%2  Y=%3  θ=%4°")
                                 .arg(geo.eType == StageType::UVW ? QStringLiteral("UVW") : QStringLiteral("XYD"))
                                 .arg(poseAct.dX, 0, 'f', 3).arg(poseAct.dY, 0, 'f', 3).arg(poseAct.dThetaDeg, 0, 'f', 3));

            // 若为 UVW 平台, 在台面外边缘绘制 U / V / W 三个驱动滑块与方向箭头
            if (geo.eType == StageType::UVW) {
                const QStringList lstUvwNames = { QStringLiteral("U"), QStringLiteral("V"), QStringLiteral("W") };
                const double arrAxisVal[3] = { axesAct.dA1, axesAct.dA2, axesAct.dA3 };
                for (int i = 0; i < 3; ++i) {
                    const double dDx = geo.arrUvw[i].dMountX - geo.dRotCenterX;
                    const double dDy = geo.arrUvw[i].dMountY - geo.dRotCenterY;
                    const double dAng = std::atan2(dDy, dDx);
                    const QPointF ptVisHome = ptRcHome + QPointF(std::cos(dAng) * dHalfW, std::sin(dAng) * dHalfH);
                    const QPointF ptPinScreen = mapper.toScreen(pStage->mapFromHome(ptVisHome));
                    const double dDirRad = geo.arrUvw[i].dDirDeg * 3.14159265358979323846 / 180.0;
                    const QPointF ptDirScreen(std::cos(dDirRad), display.bYDown ? std::sin(dDirRad) : -std::sin(dDirRad));

                    painter.save();
                    painter.setPen(QPen(QColor(217, 119, 6), 2.0));
                    painter.setBrush(QColor(254, 243, 199));
                    painter.drawRoundedRect(QRectF(ptPinScreen - QPointF(7, 7), QSizeF(14, 14)), 3, 3);
                    painter.drawLine(ptPinScreen - ptDirScreen * 16.0, ptPinScreen + ptDirScreen * 16.0);
                    painter.setPen(QColor(180, 83, 9));
                    painter.drawText(ptPinScreen + QPointF(10, 4),
                                     QStringLiteral("%1=%2mm (%3°)")
                                         .arg(lstUvwNames[i])
                                         .arg(arrAxisVal[i], 0, 'f', 3)
                                         .arg(geo.arrUvw[i].dDirDeg, 0, 'f', 0));
                    painter.restore();
                }
            }

            // 绘制实际旋转中心 (位于相机视野之间的中心区)
            const QPointF ptRc = mapper.toScreen(ptRcWorld);
            painter.setPen(QPen(QColor(220, 38, 38), 1.5));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(ptRc, 5, 5);
            painter.drawLine(ptRc - QPointF(9, 0), ptRc + QPointF(9, 0));
            painter.drawLine(ptRc - QPointF(0, 9), ptRc + QPointF(0, 9));
            painter.drawText(ptRc + QPointF(7, 13), QStringLiteral("旋转中心"));
        }

        // 20261106 ZJH 右键拖拽两点测距与测角标尺 (仅在全局视图且开启显示平台时绘制)
        if (m_bMeasuring && display.bShowStage) {
            const QPointF ptA = mapper.toScreen(m_ptRulerStartWorld);
            const QPointF ptB = mapper.toScreen(m_ptRulerEndWorld);
            const double dDx = m_ptRulerEndWorld.x() - m_ptRulerStartWorld.x();
            const double dDy = m_ptRulerEndWorld.y() - m_ptRulerStartWorld.y();
            const double dLen = std::hypot(dDx, dDy);
            const double dAng = std::atan2(dDy, dDx) * 180.0 / 3.14159265358979323846;
            painter.save();
            painter.setPen(QPen(QColor(14, 165, 233), 2.0, Qt::DashLine));
            painter.drawLine(ptA, ptB);
            painter.setPen(QPen(QColor(2, 132, 199), 2.0));
            painter.setBrush(Qt::white);
            painter.drawEllipse(ptA, 4.0, 4.0);
            painter.drawEllipse(ptB, 4.0, 4.0);
            const QString strRuler = QStringLiteral("测距 L=%1 mm (ΔX=%2, ΔY=%3, ∠=%4°)")
                                         .arg(dLen, 0, 'f', 3).arg(dDx, 0, 'f', 3).arg(dDy, 0, 'f', 3).arg(dAng, 0, 'f', 2);
            const QPointF ptMid = (ptA + ptB) * 0.5 + QPointF(0, -14);
            painter.setPen(QColor(15, 23, 42));
            painter.drawText(QRectF(ptMid - QPointF(150, 12), QSizeF(300, 24)), Qt::AlignCenter, strRuler);
            painter.restore();
        }

        painter.setPen(QColor(71, 85, 105));
        if (m_bHasHover) {
            painter.drawText(rect().adjusted(8, 4, -8, -6), Qt::AlignLeft | Qt::AlignBottom,
                             QStringLiteral("鼠标: 世界 (%1, %2) mm  |  屏幕 (%3, %4) px  (左键拖Mark调偏差 / Ctrl+滚轮调角 / 右键拖标尺)")
                                 .arg(m_ptHoverWorld.x(), 0, 'f', 3).arg(m_ptHoverWorld.y(), 0, 'f', 3)
                                 .arg(m_ptHoverScreen.x(), 0, 'f', 0).arg(m_ptHoverScreen.y(), 0, 'f', 0));
        }
        painter.drawText(rect().adjusted(8, 4, -8, -6), Qt::AlignRight | Qt::AlignBottom,
                         QStringLiteral("黑白相机高对比 (白底#FFFFFF / 黑标#000000)  |  比例 %1 px/mm").arg(mapper.scale(), 0, 'f', 2));
    }
}

WorldViewMapper AlignView::currentMapper() const
{
    const std::vector<AlignCamera> vecCams = m_pScene->cameras();
    const AlignDisplay display = m_pScene->display();
    const bool bCameraMode = m_nCameraIndex >= 0 && m_nCameraIndex < static_cast<int>(vecCams.size());
    WorldViewMapper mapper;
    if (display.bFixedScale) {
        const QPointF ptCenter = bCameraMode
            ? QPointF(vecCams[m_nCameraIndex].dCenterX, vecCams[m_nCameraIndex].dCenterY)
            : worldRect().center();
        mapper.setupFixed(ptCenter, display.dPxPerMm, rect(), display.bYDown);
    } else {
        QRectF rcW = worldRect();
        if (m_dZoom != 1.0 || !m_ptPanWorld.isNull()) {
            const QPointF ptCenter = rcW.center() + m_ptPanWorld;
            const double dW = rcW.width() / m_dZoom;
            const double dH = rcW.height() / m_dZoom;
            rcW = QRectF(ptCenter.x() - dW / 2.0, ptCenter.y() - dH / 2.0, dW, dH);
        }
        mapper.setup(rcW, rect(), display.bYDown);
    }
    return mapper;
}

void AlignView::wheelEvent(QWheelEvent* pEvent)
{
    const bool bCameraMode = m_nCameraIndex >= 0 && m_nCameraIndex < static_cast<int>(m_pScene->cameras().size());
    if (bCameraMode && m_pScene->display().bFixedScale) {
        pEvent->ignore();
        return;
    }
    // 20261106 ZJH 按住 Ctrl 滚轮: 直接微调对象来料偏差角度 Δθ (每格 ±0.25°), 方便交互测试旋转对位
    if (pEvent->modifiers() & Qt::ControlModifier) {
        Pose offset = m_pScene->objectOffset();
        const double dStep = pEvent->angleDelta().y() > 0 ? 0.25 : -0.25;
        offset.dThetaDeg = normalizeDeg(offset.dThetaDeg + dStep);
        m_pScene->setObjectOffset(offset);
        emit interactiveOffsetChanged();
        pEvent->accept();
        return;
    }
    const double dFactor = pEvent->angleDelta().y() > 0 ? 1.15 : (1.0 / 1.15);
    m_dZoom = std::clamp(m_dZoom * dFactor, 0.25, 25.0);
    update();
}

void AlignView::mousePressEvent(QMouseEvent* pEvent)
{
    const bool bCameraMode = m_nCameraIndex >= 0 && m_nCameraIndex < static_cast<int>(m_pScene->cameras().size());
    const WorldViewMapper mapper = currentMapper();
    const QPointF ptWorld = mapper.toWorld(pEvent->position());

    // 20261106 ZJH 全局模式下: 右键拖拽启用两点测距标尺
    if (!bCameraMode && pEvent->button() == Qt::RightButton && m_pScene->display().bShowStage) {
        m_bMeasuring = true;
        m_ptRulerStartWorld = ptWorld;
        m_ptRulerEndWorld = ptWorld;
        update();
        return;
    }

    // 20261106 ZJH 全局模式下: 左键点中某个对象 Mark 附近 → 直接拖拽调节来料偏差 (dX, dY)
    if (!bCameraMode && pEvent->button() == Qt::LeftButton && m_pScene->display().bShowObject) {
        // 20261213 ZJH 测试产品启用: 点在对象产品外形内 (按不带圆角的矩形判) 就拖产品
        const TestProduct prod = m_pScene->product();
        if (prod.bEnabled) {
            const MarkWorldPose objPose = m_pScene->objectProductWorld();
            const double dRad = -objPose.dAngleDeg * 3.14159265358979323846 / 180.0;  // 转回产品局部
            const QPointF ptRel = ptWorld - objPose.ptPos;
            const double dLx = ptRel.x() * std::cos(dRad) - ptRel.y() * std::sin(dRad);
            const double dLy = ptRel.x() * std::sin(dRad) + ptRel.y() * std::cos(dRad);
            if (std::abs(dLx) <= prod.dWidth / 2.0 && std::abs(dLy) <= prod.dHeight / 2.0) {
                m_bDraggingObj = true;
                m_ptDragStartWorld = ptWorld;
                const Pose off = m_pScene->objectOffset();
                m_ptDragStartOffset = QPointF(off.dX, off.dY);
                return;  // 开始拖产品
            }
        }
        const std::vector<MarkPair> vecMarks = m_pScene->marks();
        const MarkStyle style = m_pScene->style();
        for (int i = 0; i < static_cast<int>(vecMarks.size()); ++i) {
            const MarkWorldPose objPose = m_pScene->objectMarkWorld(i);
            const double dHitR = std::max(3.0, markDrawSize(vecMarks[i], style, false) * 0.75);
            if (std::hypot(ptWorld.x() - objPose.ptPos.x(), ptWorld.y() - objPose.ptPos.y()) <= dHitR) {
                m_bDraggingObj = true;
                m_ptDragStartWorld = ptWorld;
                const Pose off = m_pScene->objectOffset();
                m_ptDragStartOffset = QPointF(off.dX, off.dY);
                return;
            }
        }
    }

    if (!(bCameraMode && m_pScene->display().bFixedScale)
        && (pEvent->button() == Qt::LeftButton || pEvent->button() == Qt::MiddleButton || pEvent->button() == Qt::RightButton)) {
        m_bPanning = true;
        m_ptLastMouse = pEvent->position();
    }
}

void AlignView::mouseMoveEvent(QMouseEvent* pEvent)
{
    const WorldViewMapper mapper = currentMapper();
    m_bHasHover = true;
    m_ptHoverScreen = pEvent->position();
    m_ptHoverWorld = mapper.toWorld(m_ptHoverScreen);

    if (m_bMeasuring) {
        m_ptRulerEndWorld = m_ptHoverWorld;
        update();
        return;
    }
    if (m_bDraggingObj) {
        const QPointF ptDelta = m_ptHoverWorld - m_ptDragStartWorld;
        Pose off = m_pScene->objectOffset();
        off.dX = m_ptDragStartOffset.x() + ptDelta.x();
        off.dY = m_ptDragStartOffset.y() + ptDelta.y();
        m_pScene->setObjectOffset(off);
        emit interactiveOffsetChanged();
        return;
    }
    if (!m_bPanning) {
        if (m_nCameraIndex < 0) {
            update();  // 刷新底部实时鼠标坐标
        }
        return;
    }
    const AlignDisplay display = m_pScene->display();
    const QPointF ptDeltaPx = pEvent->position() - m_ptLastMouse;
    m_ptLastMouse = pEvent->position();
    if (mapper.scale() > 1e-6) {
        m_ptPanWorld -= QPointF(ptDeltaPx.x() / mapper.scale(),
                                (display.bYDown ? ptDeltaPx.y() : -ptDeltaPx.y()) / mapper.scale());
        update();
    }
}

void AlignView::mouseReleaseEvent(QMouseEvent*)
{
    m_bPanning = false;
    m_bDraggingObj = false;
    if (m_bMeasuring) {
        m_bMeasuring = false;
        update();
    }
}

void AlignView::leaveEvent(QEvent* pEvent)
{
    m_bHasHover = false;
    update();
    QWidget::leaveEvent(pEvent);
}

void AlignView::mouseDoubleClickEvent(QMouseEvent* pEvent)
{
    m_dZoom = 1.0;
    m_ptPanWorld = QPointF();
    update();
    QWidget::mouseDoubleClickEvent(pEvent);
}

QImage renderAlignSnapshot(AlignScene* pScene, int nCameraIndex, const QSize& szImage)
{
    QImage img(szImage.isValid() ? szImage : QSize(800, 600), QImage::Format_RGB32);
    img.fill(Qt::white);
    if (!pScene) {
        return img;
    }
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const std::vector<AlignCamera> vecCams = pScene->cameras();
    const AlignDisplay display = pScene->display();
    const bool bCameraMode = nCameraIndex >= 0 && nCameraIndex < static_cast<int>(vecCams.size());
    WorldViewMapper mapper;
    const QRectF rcScreen(0, 0, img.width(), img.height());
    if (bCameraMode && display.bFixedScale) {
        const AlignCamera& cam = vecCams[nCameraIndex];
        mapper.setupFixed(QPointF(cam.dCenterX, cam.dCenterY), display.dPxPerMm, rcScreen, display.bYDown);
    } else if (bCameraMode) {
        const AlignCamera& cam = vecCams[nCameraIndex];
        mapper.setup(QRectF(cam.dCenterX - cam.dFovW / 2, cam.dCenterY - cam.dFovH / 2, cam.dFovW, cam.dFovH),
                     rcScreen, display.bYDown);
    } else {
        QRectF rcAll(-120, -80, 240, 160);
        for (const AlignCamera& cam : vecCams) {
            rcAll = rcAll.united(QRectF(cam.dCenterX - cam.dFovW / 2, cam.dCenterY - cam.dFovH / 2, cam.dFovW, cam.dFovH));
        }
        mapper.setup(rcAll, rcScreen, display.bYDown);
    }
    const std::vector<MarkPair> vecMarks = pScene->marks();
    const MarkStyle style = pScene->style();
    const bool bProduct = pScene->product().bEnabled;  // 20261213 ZJH 测试产品启用: 画产品不画 Mark 对
    if (bProduct) {
        drawTestProducts(painter, mapper, pScene, display, 0.0);  // 离屏存图与 Mark 一致不加失焦光晕
    }
    if (display.bShowTarget && !bProduct) {
        for (const MarkPair& mark : vecMarks) {
            const double dSz = markDrawSize(mark, style, true);   // 20261105 ZJH 目标尺寸 (该对单独 > 目标尺寸 > 全局)
            const double dLw = mark.dLineWidth > 0.0 ? mark.dLineWidth : style.dLineWidth;
            painter.save();
            mapper.applyLocalFrame(painter, QPointF(mark.dTargetX, mark.dTargetY), mark.dTargetAngle);
            drawMarkShape(painter, static_cast<int>(style.eTargetShape), dSz, dLw, s_colorTarget, display.bSimulateDefect);
            painter.restore();
        }
    }
    if (display.bShowObject && !bProduct) {
        for (int i = 0; i < static_cast<int>(vecMarks.size()); ++i) {
            const MarkPair& mark = vecMarks[i];
            const double dSz = markDrawSize(mark, style, false);  // 20261105 ZJH 对象尺寸 (该对单独 > 对象尺寸 > 全局)
            const double dLw = mark.dLineWidth > 0.0 ? mark.dLineWidth : style.dLineWidth;
            const MarkWorldPose obj = pScene->objectMarkWorld(i);
            painter.save();
            mapper.applyLocalFrame(painter, obj.ptPos, obj.dAngleDeg);
            drawMarkShape(painter, static_cast<int>(style.eObjectShape), dSz, dLw, s_colorObject, display.bSimulateDefect);
            painter.restore();
        }
    }
    if (display.bShowCalibMark) {
        for (int i = 0; i < static_cast<int>(vecCams.size()); ++i) {
            const MarkWorldPose calibPose = pScene->calibMarkWorld(i);
            painter.save();
            mapper.applyLocalFrame(painter, calibPose.ptPos, calibPose.dAngleDeg);
            drawMarkShape(painter, display.nCalibShape, display.dCalibSize, display.dCalibLineWidth,
                          s_colorCalib, display.bSimulateDefect);
            painter.restore();
        }
    }
    if (display.nNoiseLevel > 0) {
        drawOpticalNoiseOverlay(painter, rcScreen, display.nNoiseLevel);
    }
    return img;
}

// ============================================================
// ViewWindow
// ============================================================
ViewWindow::ViewWindow(QWidget* pView, const QString& strTitle, QWidget* pParent)
    : QWidget(pParent, Qt::Window)
{
    setWindowTitle(strTitle + QStringLiteral("  (F11/双击 全屏, Esc 退出全屏)"));
    setAttribute(Qt::WA_DeleteOnClose);  // 关闭即释放
    auto* pLayout = new QVBoxLayout(this);
    pLayout->setContentsMargins(0, 0, 0, 0);
    pLayout->addWidget(pView);
    resize(800, 600);
}

void ViewWindow::keyPressEvent(QKeyEvent* pEvent)
{
    // 20261024 ZJH F11 切换全屏; Esc 仅在全屏时退出全屏
    if (pEvent->key() == Qt::Key_F11) {
        toggleFullScreen();
    } else if (pEvent->key() == Qt::Key_Escape && isFullScreen()) {
        showNormal();
    } else {
        QWidget::keyPressEvent(pEvent);
    }
}

void ViewWindow::mouseDoubleClickEvent(QMouseEvent*)
{
    toggleFullScreen();
}

void ViewWindow::showFullScreenOn(QScreen* pScreen)
{
    if (pScreen) {
        setGeometry(pScreen->geometry().adjusted(50, 50, -50, -50));  // 先放到目标屏
        winId();  // 创建原生窗口句柄
        if (windowHandle()) {
            windowHandle()->setScreen(pScreen);
        }
    }
    showFullScreen();
    raise();
    activateWindow();
}

void fillScreenCombo(QComboBox* pCombo)
{
    // 20261209 ZJH 重填: 每块屏 名称 + 逻辑分辨率 (视图按逻辑像素画) + 缩放
    auto refill = [pCombo] {
        const int nKeep = pCombo->currentIndex();
        const QSignalBlocker blocker(pCombo);
        pCombo->clear();
        const QList<QScreen*> lstScreens = QGuiApplication::screens();
        int nDefault = 0;  // 默认第一块副屏 (只有一块屏时用主屏)
        for (int i = 0; i < lstScreens.size(); ++i) {
            QScreen* pScreen = lstScreens[i];
            const QSize size = pScreen->geometry().size();
            pCombo->addItem(QStringLiteral("屏%1 %2×%3%4").arg(i + 1).arg(size.width()).arg(size.height())
                                .arg(pScreen == QGuiApplication::primaryScreen() ? QStringLiteral(" (主屏)") : QString()));
            if (nDefault == 0 && pScreen != QGuiApplication::primaryScreen()) {
                nDefault = i;
            }
        }
        pCombo->setCurrentIndex(nKeep >= 0 && nKeep < pCombo->count() ? nKeep : nDefault);
    };
    pCombo->setToolTip(QStringLiteral("目标屏: 相机对着拍的那块显示器"));
    refill();  // 首次: 框是空的, 按默认副屏选
    QObject::connect(qApp, &QGuiApplication::screenAdded, pCombo, refill);
    QObject::connect(qApp, &QGuiApplication::screenRemoved, pCombo, refill);
}

QScreen* comboScreen(const QComboBox* pCombo)
{
    const QList<QScreen*> lstScreens = QGuiApplication::screens();
    const int nIndex = pCombo->currentIndex();
    return (nIndex >= 0 && nIndex < lstScreens.size()) ? lstScreens[nIndex] : QGuiApplication::primaryScreen();
}

double fitPxPerMm(const QScreen* pScreen, double dWidthMm, double dHeightMm)
{
    if (!pScreen || dWidthMm <= 0.0 || dHeightMm <= 0.0) {
        return 0.0;  // 参数不对
    }
    const QSize size = pScreen->geometry().size();  // 逻辑像素
    const double dFit = std::min(size.width() / dWidthMm, size.height() / dHeightMm);
    return std::floor(dFit * 1000.0) / 1000.0;  // 向下取 0.001, 保证放得下
}

void ViewWindow::toggleFullScreen()
{
    // 20261024 ZJH 全屏 ↔ 普通
    if (isFullScreen()) {
        showNormal();
    } else {
        showFullScreen();
    }
}
