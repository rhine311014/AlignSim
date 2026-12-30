// 20261024 ZJH AlignScene 实现
#include "sim/AlignScene.h"

#include "motion/Stage.h"

#include <QMutexLocker>
#include <QRandomGenerator>
#include <algorithm>
#include <cstddef>
#include <cmath>

namespace {
constexpr double s_dRad2Deg = 180.0 / 3.14159265358979323846;
// 20261105 ZJH 预设里对象相对目标错开多远: 视野短边 × 它 (用户 11-05: 初始状态目标、对象不要重合, 不然框模板会框进另一个)
constexpr double s_dPresetApartRatio = 1.0 / 3.0;

// 20261105 ZJH 预设用的一对 Mark: 目标在 (dX, dY), 对象名义位置在目标上方 视野短边/3 处 (平台原点、无来料偏差时两者分开;
// 残差仍是对象 − 目标, 对位要把对象搬到目标上). 错开量取视野短边 1/3: 对象留在视野里 (中心离视野边至少 1/6 短边)
MarkPair presetApartPair(const QString& strName, int nCamera, double dX, double dY, const AlignCamera& cam)
{
    const double dApart = std::min(cam.dFovW, cam.dFovH) * s_dPresetApartRatio;  // 对象相对目标错开的距离 (mm)
    return MarkPair{ strName, nCamera, dX, dY, 0.0, dX, dY + dApart, 0.0 };       // 交回: 目标原位, 对象上移
}
}

double markDrawSize(const MarkPair& mark, const MarkStyle& style, bool bTarget)
{
    // 20261105 ZJH 该对单独尺寸优先 (Mark 表「尺寸」列, 目标对象同大)
    if (mark.dSize > 0.0) {
        return mark.dSize;
    }
    const double dRole = bTarget ? style.dTargetSize : style.dObjectSize;  // 目标 / 对象各自的尺寸
    // 20261105 ZJH 各自尺寸 > 0 用它, 否则跟全局
    return dRole > 0.0 ? dRole : style.dSize;
}

double effectiveCornerR(const TestProduct& product)
{
    const double dMaxR = 0.25 * std::min(product.dWidth, product.dHeight);  // 上限: 短边的 1/4 (每条边至少一半是直边)
    // 20261213 ZJH 尺寸非正时上限为 0, 一律尖角
    return std::clamp(product.dCornerR, 0.0, std::max(0.0, dMaxR));  // 返回夹取后的半径
}

QPointF productLocalCorner(const TestProduct& product, int nIndex)
{
    const double dHalfW = product.dWidth / 2.0;   // 半宽
    const double dHalfH = product.dHeight / 2.0;  // 半高
    // 20261213 ZJH 点号: 1 左上 2 右上 3 左下 4 右下 (+Y 为上)
    switch (nIndex) {
    case 1: return QPointF(-dHalfW, dHalfH);   // 左上
    case 2: return QPointF(dHalfW, dHalfH);    // 右上
    case 3: return QPointF(-dHalfW, -dHalfH);  // 左下
    case 4: return QPointF(dHalfW, -dHalfH);   // 右下
    default: return QPointF();                 // 越界: 原点
    }
}

AlignScene::AlignScene(Stage* pStage, QObject* pParent)
    : QObject(pParent)
    , m_pStage(pStage)
{
    applyPresetSingleCamera();  // 默认: 单相机双 Mark
}

void AlignScene::setCameras(const std::vector<AlignCamera>& vecCameras)
{
    {
        QMutexLocker locker(&m_mutex);
        m_vecCameras = vecCameras;
    }
    emit changed();
}

std::vector<AlignCamera> AlignScene::cameras() const
{
    QMutexLocker locker(&m_mutex);
    return m_vecCameras;
}

void AlignScene::setMarks(const std::vector<MarkPair>& vecMarks)
{
    {
        QMutexLocker locker(&m_mutex);
        m_vecMarks = vecMarks;
    }
    emit changed();
}

std::vector<MarkPair> AlignScene::marks() const
{
    QMutexLocker locker(&m_mutex);
    return m_vecMarks;
}

void AlignScene::setStyle(const MarkStyle& style)
{
    {
        QMutexLocker locker(&m_mutex);
        m_style = style;
    }
    emit changed();
}

MarkStyle AlignScene::style() const
{
    QMutexLocker locker(&m_mutex);
    return m_style;
}

void AlignScene::setDisplay(const AlignDisplay& display)
{
    {
        QMutexLocker locker(&m_mutex);
        m_display = display;
        m_display.dPxPerMm = std::max(0.01, m_display.dPxPerMm);  // 防御: 比例必须为正
    }
    emit changed();
}

AlignDisplay AlignScene::display() const
{
    QMutexLocker locker(&m_mutex);
    return m_display;
}

bool AlignScene::objectMarkScreenOffset(int nIndex, QPointF& ptOffsetPx) const
{
    QPointF ptCamCenter;    // 所属相机视窗中心
    AlignDisplay display;   // 显示配置副本
    {
        QMutexLocker locker(&m_mutex);
        // 20261025 ZJH 非固定比例或下标越界 → 无意义
        if (!m_display.bFixedScale || nIndex < 0 || nIndex >= static_cast<int>(m_vecMarks.size())) {
            return false;
        }
        const int nCam = m_vecMarks[nIndex].nCamera;
        if (nCam < 0 || nCam >= static_cast<int>(m_vecCameras.size())) {
            return false;
        }
        ptCamCenter = QPointF(m_vecCameras[nCam].dCenterX, m_vecCameras[nCam].dCenterY);
        display = m_display;
    }
    // 20261025 ZJH objectMarkWorld 内部自己加锁, 放在锁外调用
    ptOffsetPx = screenOffsetPx(objectMarkWorld(nIndex).ptPos, ptCamCenter, display.dPxPerMm, display.bYDown);
    return true;  // 返回有效
}

void AlignScene::setObjectOffset(const Pose& offset)
{
    {
        QMutexLocker locker(&m_mutex);
        m_objectOffset = offset;
    }
    emit changed();
}

Pose AlignScene::objectOffset() const
{
    QMutexLocker locker(&m_mutex);
    return m_objectOffset;
}

void AlignScene::setProduct(const TestProduct& product)
{
    {
        QMutexLocker locker(&m_mutex);
        m_product = product;
        // 20261213 ZJH 防御: 尺寸 / 孔径 / 线宽不能为负
        m_product.dWidth = std::max(0.1, m_product.dWidth);
        m_product.dHeight = std::max(0.1, m_product.dHeight);
        m_product.dCornerR = std::max(0.0, m_product.dCornerR);
        m_product.dHoleDia = std::max(0.0, m_product.dHoleDia);
        m_product.dTargetLineWidth = std::max(0.01, m_product.dTargetLineWidth);
    }
    emit changed();
}

TestProduct AlignScene::product() const
{
    QMutexLocker locker(&m_mutex);
    return m_product;
}

double AlignScene::productYSign() const
{
    QMutexLocker locker(&m_mutex);
    return m_display.bYDown ? -1.0 : 1.0;  // 世界 Y 朝下显示时局部 Y 翻转, 局部 +Y 仍是屏幕上方
}

MarkWorldPose AlignScene::objectProductWorld() const
{
    QPointF ptAfterOffset;     // 加了来料偏差、平台在原点时的中心
    double dAngleAfterOffset;  // 加了来料偏差后的角度
    {
        QMutexLocker locker(&m_mutex);
        // 20261213 ZJH 来料偏差绕对象产品中心作用: 中心只平移, 角度叠加
        ptAfterOffset = QPointF(m_product.dObjectX + m_objectOffset.dX, m_product.dObjectY + m_objectOffset.dY);
        dAngleAfterOffset = m_product.dObjectAngle + m_objectOffset.dThetaDeg;
    }
    // 20261213 ZJH 平台运动 (Stage 自带锁, 放在本锁外调用)
    MarkWorldPose result;
    result.ptPos = m_pStage ? m_pStage->mapFromHome(ptAfterOffset) : ptAfterOffset;
    result.dAngleDeg = m_pStage ? m_pStage->mapAngleFromHome(dAngleAfterOffset) : dAngleAfterOffset;
    return result;  // 返回对象产品实时位姿
}

QPointF AlignScene::productPointWorld(const QPointF& ptLocal, bool bTarget) const
{
    TestProduct product;  // 产品副本
    Pose offset;          // 来料偏差副本
    double dSign = 1.0;   // 局部 Y 符号
    {
        QMutexLocker locker(&m_mutex);
        product = m_product;
        offset = m_objectOffset;
        dSign = m_display.bYDown ? -1.0 : 1.0;
    }
    const QPointF ptLocalSigned(ptLocal.x(), ptLocal.y() * dSign);  // 局部 Y 按显示方向翻转
    // 20261213 ZJH 目标: 固定位姿 (中心 + 角度) 直接摆
    if (bTarget) {
        return applyPose(Pose{ product.dTargetX, product.dTargetY, product.dTargetAngle }, QPointF(), ptLocalSigned);
    }
    // 20261213 ZJH 对象: 先摆到原点位姿, 再加来料偏差 (绕对象产品中心), 最后经平台运动 —— 与对象 Mark 同一条链, 保证刚体一致
    const QPointF ptCenter(product.dObjectX, product.dObjectY);  // 对象产品原点中心
    const QPointF ptHome = applyPose(Pose{ product.dObjectX, product.dObjectY, product.dObjectAngle }, QPointF(), ptLocalSigned);
    const QPointF ptAfterOffset = applyPose(offset, ptCenter, ptHome);  // 来料偏差
    return m_pStage ? m_pStage->mapFromHome(ptAfterOffset) : ptAfterOffset;  // 返回平台运动后的世界坐标
}

std::vector<QPointF> AlignScene::productCorners(bool bTarget) const
{
    const TestProduct prod = product();  // 产品副本 (取尺寸)
    std::vector<QPointF> vecCorners;     // 4 个角点
    vecCorners.reserve(4);
    for (int i = 1; i <= 4; ++i) {  // 点号 1~4
        vecCorners.push_back(productPointWorld(productLocalCorner(prod, i), bTarget));
    }
    return vecCorners;  // 返回按点号排好的角点
}

QPointF AlignScene::productHoleCenter(bool bTarget) const
{
    const TestProduct prod = product();  // 产品副本 (取孔位)
    return productPointWorld(QPointF(prod.dHoleX, prod.dHoleY), bTarget);  // 返回孔心世界坐标
}

void AlignScene::randomizeObjectOffset(double dMaxXY, double dMaxThetaDeg)
{
    QRandomGenerator* pRng = QRandomGenerator::global();  // 线程安全的全局随机源
    // 20261024 ZJH 在 [-max, max] 内均匀取值
    auto uniform = [pRng](double dMax) { return (pRng->generateDouble() * 2.0 - 1.0) * dMax; };
    setObjectOffset(Pose{ uniform(dMaxXY), uniform(dMaxXY), uniform(dMaxThetaDeg) });
}

QPointF AlignScene::objectCentroidLocked() const
{
    QPointF ptSum;  // 坐标累加
    for (const MarkPair& mark : m_vecMarks) {
        ptSum += QPointF(mark.dObjectX, mark.dObjectY);
    }
    // 20261024 ZJH 无 Mark 时返回原点
    return m_vecMarks.empty() ? QPointF() : ptSum / static_cast<double>(m_vecMarks.size());
}

MarkWorldPose AlignScene::objectMarkWorld(int nIndex) const
{
    QPointF ptAfterOffset;     // 加了来料偏差、平台在原点时的位置
    double dAngleAfterOffset;  // 加了来料偏差后的角度
    {
        QMutexLocker locker(&m_mutex);
        // 20261024 ZJH 下标越界返回原点
        if (nIndex < 0 || nIndex >= static_cast<int>(m_vecMarks.size())) {
            return {};
        }
        const MarkPair& mark = m_vecMarks[nIndex];
        // 20261024 ZJH 第一步: 来料偏差, 绕对象 Mark 质心做刚体变换
        ptAfterOffset = applyPose(m_objectOffset, objectCentroidLocked(), QPointF(mark.dObjectX, mark.dObjectY));
        dAngleAfterOffset = mark.dObjectAngle + m_objectOffset.dThetaDeg;
    }
    // 20261024 ZJH 第二步: 平台运动 (Stage 自带锁, 放在本锁外调用避免嵌套)
    MarkWorldPose result;
    result.ptPos = m_pStage ? m_pStage->mapFromHome(ptAfterOffset) : ptAfterOffset;
    result.dAngleDeg = m_pStage ? m_pStage->mapAngleFromHome(dAngleAfterOffset) : dAngleAfterOffset;
    return result;  // 返回实时位姿
}

MarkWorldPose AlignScene::calibMarkWorld(int nCamIndex) const
{
    QPointF ptHome;
    {
        QMutexLocker locker(&m_mutex);
        if (nCamIndex < 0 || nCamIndex >= static_cast<int>(m_vecCameras.size())) {
            return {};
        }
        const AlignCamera& cam = m_vecCameras[nCamIndex];
        ptHome = QPointF(cam.dCenterX + m_display.dCalibOffsetX, cam.dCenterY + m_display.dCalibOffsetY);
    }
    MarkWorldPose result;
    result.ptPos = m_pStage ? m_pStage->mapFromHome(ptHome) : ptHome;
    result.dAngleDeg = m_pStage ? m_pStage->mapAngleFromHome(0.0) : 0.0;
    return result;
}

bool AlignScene::calibMarkScreenOffset(int nCamIndex, QPointF& ptOffsetPx) const
{
    QPointF ptCamCenter;
    AlignDisplay display;
    {
        QMutexLocker locker(&m_mutex);
        if (!m_display.bFixedScale || nCamIndex < 0 || nCamIndex >= static_cast<int>(m_vecCameras.size())) {
            return false;
        }
        ptCamCenter = QPointF(m_vecCameras[nCamIndex].dCenterX, m_vecCameras[nCamIndex].dCenterY);
        display = m_display;
    }
    ptOffsetPx = screenOffsetPx(calibMarkWorld(nCamIndex).ptPos, ptCamCenter, display.dPxPerMm, display.bYDown);
    return true;
}

void AlignScene::centerCalibMark()
{
    double dOffX = 0.0;
    double dOffY = 0.0;
    {
        QMutexLocker locker(&m_mutex);
        m_objectOffset = Pose{};
        dOffX = m_display.bShowCalibMark ? m_display.dCalibOffsetX : 0.0;
        dOffY = m_display.bShowCalibMark ? m_display.dCalibOffsetY : 0.0;
    }
    if (m_pStage) {
        // 20261026 ZJH 移动对位平台至 (-dOffX, -dOffY, 0), 使标定 Mark 正好落在相机视野中心 (cam.dCenterX, cam.dCenterY)
        m_pStage->movePoseAbs(Pose{ -dOffX, -dOffY, 0.0 });
    }
    emit changed();
}

AlignResidual AlignScene::residual() const
{
    AlignResidual res;
    const TestProduct prod = product();  // 20261213 ZJH 测试产品副本
    // 20261213 ZJH 测试产品启用: 中心差 + 角度差 (精确真值), 每点差 = 角 1~4 + 孔 (有孔时)
    if (prod.bEnabled) {
        const MarkWorldPose obj = objectProductWorld();  // 对象产品实时位姿
        res.bValid = true;
        res.dX = obj.ptPos.x() - prod.dTargetX;  // 中心差
        res.dY = obj.ptPos.y() - prod.dTargetY;
        res.dThetaDeg = normalizeDeg(obj.dAngleDeg - prod.dTargetAngle);  // 角度差
        const std::vector<QPointF> vecObj = productCorners(false);  // 对象角点
        const std::vector<QPointF> vecTgt = productCorners(true);   // 目标角点
        for (std::size_t i = 0; i < vecObj.size(); ++i) {  // 角 1~4 差
            res.vecMarkDelta.push_back(vecObj[i] - vecTgt[i]);
        }
        // 20261213 ZJH 有孔时追加孔心差
        if (prod.dHoleDia > 0.0) {
            res.vecMarkDelta.push_back(productHoleCenter(false) - productHoleCenter(true));
        }
        return res;  // 返回产品残差
    }
    const std::vector<MarkPair> vecMarks = marks();  // 拷贝一份, 避免长时间持锁
    const int nCount = static_cast<int>(vecMarks.size());
    // 20261024 ZJH 没有 Mark 无残差
    if (nCount == 0) {
        return res;
    }
    std::vector<QPointF> vecObj(nCount);  // 对象 Mark 实时位置
    std::vector<QPointF> vecTgt(nCount);  // 目标 Mark 位置
    QPointF ptObjMean, ptTgtMean;         // 两组质心
    for (int i = 0; i < nCount; ++i) {    // 收集点集并累加质心
        const MarkWorldPose obj = objectMarkWorld(i);
        vecObj[i] = obj.ptPos;
        vecTgt[i] = QPointF(vecMarks[i].dTargetX, vecMarks[i].dTargetY);
        res.vecMarkDelta.push_back(vecObj[i] - vecTgt[i]);
        ptObjMean += vecObj[i];
        ptTgtMean += vecTgt[i];
    }
    ptObjMean /= nCount;
    ptTgtMean /= nCount;
    res.bValid = true;
    res.dX = ptObjMean.x() - ptTgtMean.x();  // 质心差
    res.dY = ptObjMean.y() - ptTgtMean.y();

    // 20261024 ZJH 单 Mark: 角度差直接用 Mark 角度
    if (nCount == 1) {
        res.dThetaDeg = normalizeDeg(objectMarkWorld(0).dAngleDeg - vecMarks[0].dTargetAngle);
        return res;
    }
    // 20261024 ZJH 多 Mark: 二维 Procrustes, θ = atan2(Σ t×o, Σ t·o) (去质心后)
    double dCross = 0.0;  // Σ 叉积
    double dDot = 0.0;    // Σ 点积
    for (int i = 0; i < nCount; ++i) {
        const QPointF o = vecObj[i] - ptObjMean;
        const QPointF t = vecTgt[i] - ptTgtMean;
        dCross += t.x() * o.y() - t.y() * o.x();
        dDot += t.x() * o.x() + t.y() * o.y();
    }
    res.dThetaDeg = std::atan2(dCross, dDot) * s_dRad2Deg;
    return res;  // 返回残差
}

void AlignScene::applyPresetSingleCamera()
{
    // 20261024 ZJH 一个相机 60x45mm 视野, 内有两对 Mark, 间距 40mm
    const AlignCamera cam{ QStringLiteral("相机1"), 0.0, 0.0, 60.0, 45.0 };  // 唯一的相机
    setCameras({ cam });
    // 20261105 ZJH 对象错开在目标上方 15mm (视野短边 1/3), 初始状态两者分开
    setMarks({ presetApartPair(QStringLiteral("Mark1"), 0, -20.0, 0.0, cam),
               presetApartPair(QStringLiteral("Mark2"), 0, 20.0, 0.0, cam) });
}

void AlignScene::applyPresetDualCamera()
{
    // 20261024 ZJH 两个相机相距 200mm, 各看一对 Mark (视野 20x15mm, 典型高精度对位)
    const AlignCamera cam1{ QStringLiteral("相机1"), -100.0, 0.0, 20.0, 15.0 };  // 左相机
    const AlignCamera cam2{ QStringLiteral("相机2"), 100.0, 0.0, 20.0, 15.0 };   // 右相机
    setCameras({ cam1, cam2 });
    // 20261105 ZJH 对象错开在目标上方 5mm (视野短边 1/3)
    setMarks({ presetApartPair(QStringLiteral("Mark1"), 0, -100.0, 0.0, cam1),
               presetApartPair(QStringLiteral("Mark2"), 1, 100.0, 0.0, cam2) });
}

void AlignScene::applyPresetTripleCamera()
{
    // 20261026 ZJH 三个相机呈品字形/L形分布, 各看一对 Mark
    const AlignCamera cam1{ QStringLiteral("相机1"), -100.0, -60.0, 20.0, 15.0 };  // 左下
    const AlignCamera cam2{ QStringLiteral("相机2"), 100.0, -60.0, 20.0, 15.0 };   // 右下
    const AlignCamera cam3{ QStringLiteral("相机3"), 0.0, 60.0, 20.0, 15.0 };      // 上中
    setCameras({ cam1, cam2, cam3 });
    // 20261105 ZJH 对象错开在目标上方 5mm (视野短边 1/3)
    setMarks({ presetApartPair(QStringLiteral("Mark1"), 0, -100.0, -60.0, cam1),
               presetApartPair(QStringLiteral("Mark2"), 1, 100.0, -60.0, cam2),
               presetApartPair(QStringLiteral("Mark3"), 2, 0.0, 60.0, cam3) });
}

void AlignScene::applyPresetQuadCamera()
{
    // 20261024 ZJH 四个相机分布在 200x120mm 矩形四角, 各看一对 Mark
    std::vector<AlignCamera> vecCams;
    std::vector<MarkPair> vecMarks;
    const double arrX[4] = { -100.0, 100.0, 100.0, -100.0 };  // 四角 X
    const double arrY[4] = { 60.0, 60.0, -60.0, -60.0 };      // 四角 Y
    for (int i = 0; i < 4; ++i) {  // 逐角创建相机和 Mark
        vecCams.push_back(AlignCamera{ QStringLiteral("相机%1").arg(i + 1), arrX[i], arrY[i], 20.0, 15.0 });
        // 20261105 ZJH 对象错开在目标上方 5mm (视野短边 1/3)
        vecMarks.push_back(presetApartPair(QStringLiteral("Mark%1").arg(i + 1), i, arrX[i], arrY[i], vecCams.back()));
    }
    setCameras(vecCams);
    setMarks(vecMarks);
}

void AlignScene::applyPresetTestProduct()
{
    // 20261213 ZJH 单相机 160×120 视野 (4:3), 35×50 的产品约占视野高 40% (20261213 ZJH 用户说缩小点, 原 70×100), 来料偏差余量大
    setCameras({ AlignCamera{ QStringLiteral("相机1"), 0.0, 0.0, 160.0, 120.0 } });
    TestProduct prod;       // 默认尺寸 / 颜色
    prod.bEnabled = true;   // 启用; 目标对象都在 (0,0,0) 重合, 靠来料偏差错开
    setProduct(prod);       // 原有 Mark 对保留不删 (关掉产品就回来)
}
