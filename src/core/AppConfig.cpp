// 20261024 ZJH 应用配置实现
// 读取策略: 每个字段缺失时保留默认值, 保证老版本配置文件可以继续使用
#include "core/AppConfig.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>

namespace {

// ---------------- 平台 ----------------
QJsonObject stageToJson(const StageSettings& s)
{
    QJsonArray arrUvw;  // 三轴安装参数
    for (const UvwAxisMount& m : s.geo.arrUvw) {
        arrUvw.append(QJsonObject{ { "x", m.dMountX }, { "y", m.dMountY }, { "dir", m.dDirDeg } });
    }
    // 20261025 ZJH 误差模型
    const StageErrorModel& e = s.err;
    QJsonArray arrScale, arrMount;
    for (double d : e.arrScalePpm) {
        arrScale.append(d);
    }
    for (double d : e.arrUvwMountErrUm) {
        arrMount.append(d);
    }
    const QJsonObject err{ { "enabled", e.bEnabled }, { "repeatUm", e.dRepeatUm }, { "repeatDeg", e.dRepeatDeg },
                           { "backlashUm", e.dBacklashUm }, { "backlashDeg", e.dBacklashDeg },
                           { "scalePpm", arrScale }, { "skewDeg", e.dSkewDeg },
                           { "rotCenterErrX", e.dRotCenterErrX }, { "rotCenterErrY", e.dRotCenterErrY },
                           { "uvwMountErrUm", arrMount }, { "speedMm", e.dSpeedMmPerS }, { "speedDeg", e.dSpeedDegPerS },
                           { "settleMs", e.nSettleMs }, { "seed", e.nSeed } };
    return QJsonObject{ { "type", static_cast<int>(s.geo.eType) },
                        { "rotCenterX", s.geo.dRotCenterX }, { "rotCenterY", s.geo.dRotCenterY },
                        { "uvw", arrUvw },
                        { "linearPower", s.nLinearPower }, { "anglePower", s.nAnglePower },
                        { "error", err } };
}

void stageFromJson(const QJsonObject& o, StageSettings& s)
{
    s.geo.eType = o.value("type").toInt(static_cast<int>(s.geo.eType)) == 1 ? StageType::UVW : StageType::XYD;
    s.geo.dRotCenterX = o.value("rotCenterX").toDouble(s.geo.dRotCenterX);
    s.geo.dRotCenterY = o.value("rotCenterY").toDouble(s.geo.dRotCenterY);
    const QJsonArray arrUvw = o.value("uvw").toArray();
    // 20261024 ZJH 只有正好 3 项才覆盖默认 UVW 结构
    if (arrUvw.size() == 3) {
        for (int i = 0; i < 3; ++i) {
            const QJsonObject m = arrUvw[i].toObject();
            s.geo.arrUvw[i] = UvwAxisMount{ m.value("x").toDouble(), m.value("y").toDouble(), m.value("dir").toDouble() };
        }
    }
    s.nLinearPower = o.value("linearPower").toInt(s.nLinearPower);
    s.nAnglePower = o.value("anglePower").toInt(s.nAnglePower);
    // 20261025 ZJH 误差模型 (缺字段保留默认, 老配置兼容)
    const QJsonObject err = o.value("error").toObject();
    StageErrorModel& e = s.err;
    e.bEnabled = err.value("enabled").toBool(e.bEnabled);
    e.dRepeatUm = err.value("repeatUm").toDouble(e.dRepeatUm);
    e.dRepeatDeg = err.value("repeatDeg").toDouble(e.dRepeatDeg);
    e.dBacklashUm = err.value("backlashUm").toDouble(e.dBacklashUm);
    e.dBacklashDeg = err.value("backlashDeg").toDouble(e.dBacklashDeg);
    const QJsonArray arrScale = err.value("scalePpm").toArray();
    for (int i = 0; i < 3 && i < arrScale.size(); ++i) {
        e.arrScalePpm[i] = arrScale[i].toDouble();
    }
    e.dSkewDeg = err.value("skewDeg").toDouble(e.dSkewDeg);
    e.dRotCenterErrX = err.value("rotCenterErrX").toDouble(e.dRotCenterErrX);
    e.dRotCenterErrY = err.value("rotCenterErrY").toDouble(e.dRotCenterErrY);
    const QJsonArray arrMount = err.value("uvwMountErrUm").toArray();
    for (int i = 0; i < 6 && i < arrMount.size(); ++i) {
        e.arrUvwMountErrUm[i] = arrMount[i].toDouble();
    }
    e.dSpeedMmPerS = err.value("speedMm").toDouble(e.dSpeedMmPerS);
    e.dSpeedDegPerS = err.value("speedDeg").toDouble(e.dSpeedDegPerS);
    e.nSettleMs = err.value("settleMs").toInt(e.nSettleMs);
    e.nSeed = err.value("seed").toInt(e.nSeed);
}

// ---------------- 对位场景 ----------------
QJsonArray camerasToJson(const std::vector<AlignCamera>& vec)
{
    QJsonArray arr;
    for (const AlignCamera& c : vec) {
        arr.append(QJsonObject{ { "name", c.strName }, { "cx", c.dCenterX }, { "cy", c.dCenterY },
                                { "w", c.dFovW }, { "h", c.dFovH } });
    }
    return arr;
}

std::vector<AlignCamera> camerasFromJson(const QJsonArray& arr)
{
    std::vector<AlignCamera> vec;
    for (const QJsonValue& v : arr) {
        const QJsonObject o = v.toObject();
        vec.push_back(AlignCamera{ o.value("name").toString(), o.value("cx").toDouble(), o.value("cy").toDouble(),
                                   o.value("w").toDouble(40.0), o.value("h").toDouble(30.0) });
    }
    return vec;
}

QJsonArray marksToJson(const std::vector<MarkPair>& vec)
{
    QJsonArray arr;
    for (const MarkPair& m : vec) {
        arr.append(QJsonObject{ { "name", m.strName }, { "camera", m.nCamera },
                                { "tx", m.dTargetX }, { "ty", m.dTargetY }, { "ta", m.dTargetAngle },
                                { "ox", m.dObjectX }, { "oy", m.dObjectY }, { "oa", m.dObjectAngle },
                                { "size", m.dSize }, { "lineWidth", m.dLineWidth } });
    }
    return arr;
}

std::vector<MarkPair> marksFromJson(const QJsonArray& arr)
{
    std::vector<MarkPair> vec;
    for (const QJsonValue& v : arr) {
        const QJsonObject o = v.toObject();
        vec.push_back(MarkPair{ o.value("name").toString(), o.value("camera").toInt(),
                                o.value("tx").toDouble(), o.value("ty").toDouble(), o.value("ta").toDouble(),
                                o.value("ox").toDouble(), o.value("oy").toDouble(), o.value("oa").toDouble(),
                                o.value("size").toDouble(0.0), o.value("lineWidth").toDouble(0.0) });
    }
    return vec;
}

// 20261024 ZJH 整数 → Mark 图形 (越界取默认)
MarkShape toMarkShape(int nValue, MarkShape eDefault)
{
    return (nValue >= 0 && nValue < kMarkShapeCount) ? static_cast<MarkShape>(nValue) : eDefault;  // 20261105 ZJH 上界跟图形总数
}

// 20261213 ZJH "#RRGGBB" → 颜色; 缺键或写错保留默认
QColor colorFromJson(const QJsonValue& value, const QColor& colDefault)
{
    const QColor col(value.toString());  // 解析颜色串
    return col.isValid() ? col : colDefault;  // 返回解析结果或默认
}
}  // namespace

namespace AppConfig {

QString defaultPath()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/config/app_config.json");
}

bool load(const QString& strPath, AppSettings& s, QString& strErr)
{
    QFile file(strPath);
    // 20261024 ZJH 文件不存在: 首次运行, 用默认值 (不算错误信息)
    if (!file.exists()) {
        strErr.clear();
        return false;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        strErr = QStringLiteral("无法打开配置文件: %1").arg(file.errorString());
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    // 20261024 ZJH JSON 损坏: 保留默认值并报告位置
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        strErr = QStringLiteral("配置文件格式错误 (偏移 %1): %2").arg(err.offset).arg(err.errorString());
        return false;
    }
    const QJsonObject root = doc.object();

    const QJsonObject comm = root.value("comm").toObject();
    const int nProto = comm.value("protocol").toInt(static_cast<int>(s.eProtocol));
    s.eProtocol = (nProto >= 0 && nProto <= static_cast<int>(ProtocolType::ModbusRtu)) ? static_cast<ProtocolType>(nProto) : ProtocolType::McBinary;
    s.bClientMode = comm.value("clientMode").toBool(s.bClientMode);
    s.bClientMasterPoll = comm.value("clientMasterPoll").toBool(s.bClientMasterPoll);
    s.strIp = comm.value("ip").toString(s.strIp);
    s.nPort = comm.value("port").toInt(s.nPort);
    // 20261226 S7 / RTU 附加参数; 旧配置没有这些节点时用默认值, 手改出界的夹回合法范围
    const QJsonObject serial = comm.value("serial").toObject();
    SerialOptions& ser = s.commOpt.serial;
    ser.strPort = serial.value("port").toString(ser.strPort);
    ser.nBaud = std::clamp(serial.value("baud").toInt(ser.nBaud), 300, 4000000);
    const QString strParity = serial.value("parity").toString(QString(ser.chParity)).toUpper();
    ser.chParity = (strParity == "E" || strParity == "O") ? strParity[0] : QChar('N');
    ser.nStopBits = serial.value("stopBits").toInt(ser.nStopBits) == 2 ? 2 : 1;
    ser.nStation = std::clamp(serial.value("station").toInt(ser.nStation), 1, 247);
    const QJsonObject s7 = comm.value("s7").toObject();
    s.commOpt.s7.nRack = std::clamp(s7.value("rack").toInt(s.commOpt.s7.nRack), 0, 7);
    s.commOpt.s7.nSlot = std::clamp(s7.value("slot").toInt(s.commOpt.s7.nSlot), 0, 31);
    s.commOpt.s7.nDb = std::clamp(s7.value("db").toInt(s.commOpt.s7.nDb), 1, 65535);
    s.commOpt.s7.bHighWordFirst = s7.value("highWordFirst").toBool(s.commOpt.s7.bHighWordFirst);
    const QJsonObject readBack = comm.value("readBack").toObject();
    ReadBackOptions& rb = s.commOpt.readBack;
    rb.nStart = std::clamp(readBack.value("start").toInt(rb.nStart), 0, 65535);
    rb.nCount = std::clamp(readBack.value("count").toInt(rb.nCount), 1, 65536 - rb.nStart);
    rb.nIntervalMs = std::clamp(readBack.value("intervalMs").toInt(rb.nIntervalMs), 0, 60000);
    s.bAutoStart = comm.value("autoStart").toBool(s.bAutoStart);

    stageFromJson(root.value("alignStage").toObject(), s.alignStage);
    stageFromJson(root.value("pickStage").toObject(), s.pickStage);

    const QJsonObject align = root.value("alignScene").toObject();
    s.vecCameras = camerasFromJson(align.value("cameras").toArray());
    s.vecMarks = marksFromJson(align.value("marks").toArray());
    const QJsonObject style = align.value("style").toObject();
    s.markStyle.eTargetShape = toMarkShape(style.value("targetShape").toInt(-1), s.markStyle.eTargetShape);
    s.markStyle.eObjectShape = toMarkShape(style.value("objectShape").toInt(-1), s.markStyle.eObjectShape);
    s.markStyle.dSize = style.value("size").toDouble(s.markStyle.dSize);
    s.markStyle.dLineWidth = style.value("lineWidth").toDouble(s.markStyle.dLineWidth);
    // 20261105 ZJH 目标 / 对象各自尺寸: 老配置没有这两个键 → 0 (跟全局), 画法与老版本逐位一致
    s.markStyle.dTargetSize = style.value("targetSize").toDouble(s.markStyle.dTargetSize);
    s.markStyle.dObjectSize = style.value("objectSize").toDouble(s.markStyle.dObjectSize);
    // 20261213 ZJH 测试产品: 旧配置没有 "product" 节点 → 全部保持默认 (不启用)
    const QJsonObject prod = align.value("product").toObject();
    TestProduct& tp = s.alignProduct;
    tp.bEnabled = prod.value("enabled").toBool(tp.bEnabled);
    tp.dWidth = std::max(0.1, prod.value("width").toDouble(tp.dWidth));
    tp.dHeight = std::max(0.1, prod.value("height").toDouble(tp.dHeight));
    tp.dCornerR = std::max(0.0, prod.value("cornerR").toDouble(tp.dCornerR));
    tp.dHoleDia = std::max(0.0, prod.value("holeDia").toDouble(tp.dHoleDia));
    tp.dHoleX = prod.value("holeX").toDouble(tp.dHoleX);
    tp.dHoleY = prod.value("holeY").toDouble(tp.dHoleY);
    tp.colFill = colorFromJson(prod.value("fill"), tp.colFill);
    tp.colHole = colorFromJson(prod.value("hole"), tp.colHole);
    tp.colTargetLine = colorFromJson(prod.value("targetLine"), tp.colTargetLine);
    tp.dTargetLineWidth = std::max(0.01, prod.value("targetLineWidth").toDouble(tp.dTargetLineWidth));
    tp.dTargetX = prod.value("targetX").toDouble(tp.dTargetX);
    tp.dTargetY = prod.value("targetY").toDouble(tp.dTargetY);
    tp.dTargetAngle = prod.value("targetAngle").toDouble(tp.dTargetAngle);
    tp.dObjectX = prod.value("objectX").toDouble(tp.dObjectX);
    tp.dObjectY = prod.value("objectY").toDouble(tp.dObjectY);
    tp.dObjectAngle = prod.value("objectAngle").toDouble(tp.dObjectAngle);

    const QJsonObject pick = root.value("pickScene").toObject();
    s.pickConfig.dFieldW = pick.value("fieldW").toDouble(s.pickConfig.dFieldW);
    s.pickConfig.dFieldH = pick.value("fieldH").toDouble(s.pickConfig.dFieldH);
    const int nShape = pick.value("shape").toInt(static_cast<int>(s.pickConfig.eShape));
    s.pickConfig.eShape = (nShape >= 0 && nShape <= 2) ? static_cast<ProductShape>(nShape) : ProductShape::Rect;
    s.pickConfig.dProductW = pick.value("productW").toDouble(s.pickConfig.dProductW);
    s.pickConfig.dProductH = pick.value("productH").toDouble(s.pickConfig.dProductH);
    s.pickConfig.nCount = pick.value("count").toInt(s.pickConfig.nCount);
    s.pickConfig.dMaxAngleDeg = pick.value("maxAngle").toDouble(s.pickConfig.dMaxAngleDeg);
    s.pickConfig.dPickToleranceMm = pick.value("tolMm").toDouble(s.pickConfig.dPickToleranceMm);
    s.pickConfig.dPickToleranceDeg = pick.value("tolDeg").toDouble(s.pickConfig.dPickToleranceDeg);
    s.pickConfig.strMarkText = pick.value("markText").toString(s.pickConfig.strMarkText);
    s.pickConfig.dMarkTextHeightMm = pick.value("markTextH").toDouble(s.pickConfig.dMarkTextHeightMm);
    s.pickConfig.bRandomFlip = pick.value("randomFlip").toBool(s.pickConfig.bRandomFlip);
    s.pickConfig.bDualGripper = pick.value("dualGripper").toBool(s.pickConfig.bDualGripper);
    s.pickConfig.dNozzle1OffX = pick.value("nozzle1OffX").toDouble(s.pickConfig.dNozzle1OffX);
    s.pickConfig.dNozzle1OffY = pick.value("nozzle1OffY").toDouble(s.pickConfig.dNozzle1OffY);
    s.pickConfig.dNozzle2OffX = pick.value("nozzle2OffX").toDouble(s.pickConfig.dNozzle2OffX);
    s.pickConfig.dNozzle2OffY = pick.value("nozzle2OffY").toDouble(s.pickConfig.dNozzle2OffY);

    // 20261025 ZJH 拍屏显示配置
    const QJsonObject alignDisp = root.value("alignDisplay").toObject();
    s.alignDisplay.bFixedScale = alignDisp.value("fixedScale").toBool(s.alignDisplay.bFixedScale);
    s.alignDisplay.dPxPerMm = alignDisp.value("pxPerMm").toDouble(s.alignDisplay.dPxPerMm);
    s.alignDisplay.nCalibShape = std::clamp(alignDisp.value("calibShape").toInt(s.alignDisplay.nCalibShape), 0, kMarkShapeCount - 1);
    s.alignDisplay.dCalibSize = alignDisp.value("calibSize").toDouble(s.alignDisplay.dCalibSize);
    s.alignDisplay.dCalibLineWidth = alignDisp.value("calibLineWidth").toDouble(s.alignDisplay.dCalibLineWidth);
    s.alignDisplay.dCalibOffsetX = alignDisp.value("calibOffsetX").toDouble(s.alignDisplay.dCalibOffsetX);
    s.alignDisplay.dCalibOffsetY = alignDisp.value("calibOffsetY").toDouble(s.alignDisplay.dCalibOffsetY);
    s.alignDisplay.nNoiseLevel = std::clamp(alignDisp.value("noiseLevel").toInt(s.alignDisplay.nNoiseLevel), 0, 100);
    s.alignDisplay.nBlurLevel = std::clamp(alignDisp.value("blurLevel").toInt(s.alignDisplay.nBlurLevel), 0, 10);
    s.alignDisplay.bSimulateDefect = alignDisp.value("simulateDefect").toBool(s.alignDisplay.bSimulateDefect);
    const QJsonObject pickDisp = root.value("pickDisplay").toObject();
    s.pickDisplay.bFixedScale = pickDisp.value("fixedScale").toBool(s.pickDisplay.bFixedScale);
    s.pickDisplay.dPxPerMm = pickDisp.value("pxPerMm").toDouble(s.pickDisplay.dPxPerMm);
    s.pickDisplay.nCalibShape = std::clamp(pickDisp.value("calibShape").toInt(s.pickDisplay.nCalibShape), 0, kMarkShapeCount - 1);
    s.pickDisplay.dCalibSize = pickDisp.value("calibSize").toDouble(s.pickDisplay.dCalibSize);
    s.pickDisplay.dCalibLineWidth = pickDisp.value("calibLineWidth").toDouble(s.pickDisplay.dCalibLineWidth);
    s.pickDisplay.nCalibMount = std::clamp(pickDisp.value("calibMount").toInt(s.pickDisplay.nCalibMount), 0, 3);
    s.pickDisplay.dCalibOffsetX = pickDisp.value("calibOffsetX").toDouble(s.pickDisplay.dCalibOffsetX);
    s.pickDisplay.dCalibOffsetY = pickDisp.value("calibOffsetY").toDouble(s.pickDisplay.dCalibOffsetY);
    s.pickDisplay.nNoiseLevel = std::clamp(pickDisp.value("noiseLevel").toInt(s.pickDisplay.nNoiseLevel), 0, 100);
    s.pickDisplay.nBlurLevel = std::clamp(pickDisp.value("blurLevel").toInt(s.pickDisplay.nBlurLevel), 0, 10);
    s.pickDisplay.bSimulateDefect = pickDisp.value("simulateDefect").toBool(s.pickDisplay.bSimulateDefect);

    const QJsonObject ui = root.value("ui").toObject();
    // 20261103 ZJH 内参标定板
    const QJsonObject board = root.value("calibBoard").toObject();
    // 20261108 ZJH 上限含 DM 码棋盘格 (4), 原上限 3 会把保存的 DM 板读成 Halcon 板
    s.calibBoard.eType = static_cast<BoardType>(std::clamp(board.value("type").toInt(static_cast<int>(s.calibBoard.eType)), 0,
                                                           s_nBoardTypeCount - 1));
    s.calibBoard.nCols = board.value("cols").toInt(s.calibBoard.nCols);
    s.calibBoard.nRows = board.value("rows").toInt(s.calibBoard.nRows);
    s.calibBoard.nPitchPx = board.value("pitchPx").toInt(s.calibBoard.nPitchPx);
    s.calibBoard.dCircleRatio = board.value("circleRatio").toDouble(s.calibBoard.dCircleRatio);
    s.calibBoard.nCodeSpacing = board.value("codeSpacing").toInt(s.calibBoard.nCodeSpacing);  // 缺省保留默认 10
    s.calibBoard.nMarginPitch = board.value("margin").toInt(s.calibBoard.nMarginPitch);
    s.calibBoard.bInvert = board.value("invert").toBool(s.calibBoard.bInvert);
    // 20261230 新板型参数 (旧配置没有时保留默认)
    s.calibBoard.eDict = static_cast<MarkerDict>(board.value("dict").toInt(static_cast<int>(s.calibBoard.eDict)));
    s.calibBoard.nFirstId = board.value("firstId").toInt(s.calibBoard.nFirstId);
    s.calibBoard.dMarkerRatio = board.value("markerRatio").toDouble(s.calibBoard.dMarkerRatio);
    s.calibBoard.dLineRatio = board.value("lineRatio").toDouble(s.calibBoard.dLineRatio);
    s.calibBoard.bCharucoLegacy = board.value("charucoLegacy").toBool(s.calibBoard.bCharucoLegacy);
    s.calibBoard.strLabel = board.value("label").toString(s.calibBoard.strLabel);
    s.calibBoard.bImagePrintPitch = board.value("imagePrintPitch").toBool(s.calibBoard.bImagePrintPitch);
    s.calibBoard.nLabelRepeat = board.value("labelRepeat").toInt(s.calibBoard.nLabelRepeat);
    s.calibBoard = CalibBoard::normalized(s.calibBoard);
    s.dBoardPixelPitchMm = std::max(0.0, board.value("pixelPitchMm").toDouble(s.dBoardPixelPitchMm));
    s.dBoardPrintPitchMm = board.value("printPitchMm").toDouble(s.dBoardPrintPitchMm);

    s.bViewYDown = ui.value("viewYDown").toBool(s.bViewYDown);
    s.nRegisterViewStart = ui.value("registerStart").toInt(s.nRegisterViewStart);

    // 20261108 ZJH 小窗模式; 没有 "mini" 节点 (旧配置) 时保留默认常用脚本
    const QJsonObject mini = root.value("mini").toObject();
    if (mini.contains("favorites")) {
        s.lstMiniFavorites.clear();
        for (const QJsonValue& v : mini.value("favorites").toArray()) {  // 按顺序读出常用脚本名
            s.lstMiniFavorites.append(v.toString());
        }
    }
    s.bMiniStayOnTop = mini.value("stayOnTop").toBool(s.bMiniStayOnTop);
    s.bGlobalHotkeys = mini.value("hotkeys").toBool(s.bGlobalHotkeys);
    s.rcMini = QRect(mini.value("x").toInt(), mini.value("y").toInt(), mini.value("w").toInt(), mini.value("h").toInt());
    return true;  // 返回读取成功
}

bool save(const QString& strPath, const AppSettings& s, QString& strErr)
{
    QJsonObject root;
    root["comm"] = QJsonObject{ { "protocol", static_cast<int>(s.eProtocol) },
                                { "clientMode", s.bClientMode },
                                { "clientMasterPoll", s.bClientMasterPoll },
                                { "ip", s.strIp },
                                { "port", s.nPort }, { "autoStart", s.bAutoStart },
                                { "serial", QJsonObject{ { "port", s.commOpt.serial.strPort }, { "baud", s.commOpt.serial.nBaud },
                                                         { "parity", QString(s.commOpt.serial.chParity) },
                                                         { "stopBits", s.commOpt.serial.nStopBits },
                                                         { "station", s.commOpt.serial.nStation } } },
                                { "s7", QJsonObject{ { "rack", s.commOpt.s7.nRack }, { "slot", s.commOpt.s7.nSlot },
                                                     { "db", s.commOpt.s7.nDb },
                                                     { "highWordFirst", s.commOpt.s7.bHighWordFirst } } },
                                { "readBack", QJsonObject{ { "start", s.commOpt.readBack.nStart },
                                                           { "count", s.commOpt.readBack.nCount },
                                                           { "intervalMs", s.commOpt.readBack.nIntervalMs } } } };
    root["alignStage"] = stageToJson(s.alignStage);
    root["pickStage"] = stageToJson(s.pickStage);
    root["alignScene"] = QJsonObject{
        { "cameras", camerasToJson(s.vecCameras) }, { "marks", marksToJson(s.vecMarks) },
        { "style", QJsonObject{ { "targetShape", static_cast<int>(s.markStyle.eTargetShape) },
                                { "objectShape", static_cast<int>(s.markStyle.eObjectShape) },
                                { "size", s.markStyle.dSize }, { "lineWidth", s.markStyle.dLineWidth },
                                // 20261105 ZJH 目标 / 对象各自尺寸 (0 = 跟全局)
                                { "targetSize", s.markStyle.dTargetSize }, { "objectSize", s.markStyle.dObjectSize } } },
        // 20261213 ZJH 测试产品 (颜色存 "#RRGGBB")
        { "product", QJsonObject{ { "enabled", s.alignProduct.bEnabled },
                                  { "width", s.alignProduct.dWidth }, { "height", s.alignProduct.dHeight },
                                  { "cornerR", s.alignProduct.dCornerR }, { "holeDia", s.alignProduct.dHoleDia },
                                  { "holeX", s.alignProduct.dHoleX }, { "holeY", s.alignProduct.dHoleY },
                                  { "fill", s.alignProduct.colFill.name(QColor::HexRgb) },
                                  { "hole", s.alignProduct.colHole.name(QColor::HexRgb) },
                                  { "targetLine", s.alignProduct.colTargetLine.name(QColor::HexRgb) },
                                  { "targetLineWidth", s.alignProduct.dTargetLineWidth },
                                  { "targetX", s.alignProduct.dTargetX }, { "targetY", s.alignProduct.dTargetY },
                                  { "targetAngle", s.alignProduct.dTargetAngle },
                                  { "objectX", s.alignProduct.dObjectX }, { "objectY", s.alignProduct.dObjectY },
                                  { "objectAngle", s.alignProduct.dObjectAngle } } } };
    root["pickScene"] = QJsonObject{
        { "fieldW", s.pickConfig.dFieldW }, { "fieldH", s.pickConfig.dFieldH },
        { "shape", static_cast<int>(s.pickConfig.eShape) },
        { "productW", s.pickConfig.dProductW }, { "productH", s.pickConfig.dProductH },
        { "count", s.pickConfig.nCount }, { "maxAngle", s.pickConfig.dMaxAngleDeg },
        { "tolMm", s.pickConfig.dPickToleranceMm }, { "tolDeg", s.pickConfig.dPickToleranceDeg },
        { "markText", s.pickConfig.strMarkText }, { "markTextH", s.pickConfig.dMarkTextHeightMm },
        { "randomFlip", s.pickConfig.bRandomFlip },
        { "dualGripper", s.pickConfig.bDualGripper },
        { "nozzle1OffX", s.pickConfig.dNozzle1OffX }, { "nozzle1OffY", s.pickConfig.dNozzle1OffY },
        { "nozzle2OffX", s.pickConfig.dNozzle2OffX }, { "nozzle2OffY", s.pickConfig.dNozzle2OffY } };
    root["alignDisplay"] = QJsonObject{
        { "fixedScale", s.alignDisplay.bFixedScale }, { "pxPerMm", s.alignDisplay.dPxPerMm },
        { "calibShape", s.alignDisplay.nCalibShape }, { "calibSize", s.alignDisplay.dCalibSize },
        { "calibLineWidth", s.alignDisplay.dCalibLineWidth },
        { "calibOffsetX", s.alignDisplay.dCalibOffsetX }, { "calibOffsetY", s.alignDisplay.dCalibOffsetY },
        { "noiseLevel", s.alignDisplay.nNoiseLevel }, { "blurLevel", s.alignDisplay.nBlurLevel },
        { "simulateDefect", s.alignDisplay.bSimulateDefect } };
    root["pickDisplay"] = QJsonObject{
        { "fixedScale", s.pickDisplay.bFixedScale }, { "pxPerMm", s.pickDisplay.dPxPerMm },
        { "calibShape", s.pickDisplay.nCalibShape }, { "calibSize", s.pickDisplay.dCalibSize },
        { "calibLineWidth", s.pickDisplay.dCalibLineWidth }, { "calibMount", s.pickDisplay.nCalibMount },
        { "calibOffsetX", s.pickDisplay.dCalibOffsetX }, { "calibOffsetY", s.pickDisplay.dCalibOffsetY },
        { "noiseLevel", s.pickDisplay.nNoiseLevel }, { "blurLevel", s.pickDisplay.nBlurLevel },
        { "simulateDefect", s.pickDisplay.bSimulateDefect } };
    root["calibBoard"] = QJsonObject{
        { "type", static_cast<int>(s.calibBoard.eType) }, { "cols", s.calibBoard.nCols }, { "rows", s.calibBoard.nRows },
        { "pitchPx", s.calibBoard.nPitchPx }, { "circleRatio", s.calibBoard.dCircleRatio },
        { "codeSpacing", s.calibBoard.nCodeSpacing },
        { "dict", static_cast<int>(s.calibBoard.eDict) }, { "firstId", s.calibBoard.nFirstId },
        { "markerRatio", s.calibBoard.dMarkerRatio }, { "lineRatio", s.calibBoard.dLineRatio },
        { "charucoLegacy", s.calibBoard.bCharucoLegacy }, { "imagePrintPitch", s.calibBoard.bImagePrintPitch },
        { "label", s.calibBoard.strLabel }, { "labelRepeat", s.calibBoard.nLabelRepeat },
        { "margin", s.calibBoard.nMarginPitch }, { "invert", s.calibBoard.bInvert },
        { "pixelPitchMm", s.dBoardPixelPitchMm }, { "printPitchMm", s.dBoardPrintPitchMm } };
    root["ui"] = QJsonObject{ { "viewYDown", s.bViewYDown }, { "registerStart", s.nRegisterViewStart } };
    root["mini"] = QJsonObject{ { "favorites", QJsonArray::fromStringList(s.lstMiniFavorites) },
                                { "stayOnTop", s.bMiniStayOnTop }, { "hotkeys", s.bGlobalHotkeys },
                                { "x", s.rcMini.x() }, { "y", s.rcMini.y() },
                                { "w", s.rcMini.width() }, { "h", s.rcMini.height() } };

    QDir().mkpath(QFileInfo(strPath).absolutePath());  // 确保目录存在
    QSaveFile file(strPath);  // 先写临时文件再原子替换, 写一半断电不会损坏原配置
    if (!file.open(QIODevice::WriteOnly)) {
        strErr = QStringLiteral("无法写配置文件: %1").arg(file.errorString());
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        strErr = QStringLiteral("保存配置失败: %1").arg(file.errorString());
        return false;
    }
    return true;  // 返回保存成功
}

}  // namespace AppConfig
