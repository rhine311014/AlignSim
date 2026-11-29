// 20261024 ZJH 应用配置 (JSON 持久化): 通信 / 两个平台 / 对位场景 / 拾取场景 / 界面
#pragma once

#include "comm/PlcServer.h"
#include "comm/ProtocolFactory.h"
#include "motion/StageErrorModel.h"
#include "motion/StageKinematics.h"
#include "sim/AlignScene.h"
#include "sim/CalibBoard.h"
#include "sim/PickScene.h"

#include <QRect>
#include <QString>
#include <QStringList>
#include <vector>

// 20261024 ZJH 单个平台配置
struct StageSettings {
    StageGeometry geo;      // 几何
    int nLinearPower = 3;   // 直线轴 Int32 小数位
    int nAnglePower = 3;    // 角度轴 Int32 小数位
    StageErrorModel err;    // 误差注入模型
};

// 20261024 ZJH 全部配置
struct AppSettings {
    ProtocolType eProtocol = ProtocolType::McBinary;  // 协议
    bool bClientMode = false;                         // 20261026 ZJH false=服务端(被连监听), true=客户端(主动连接远端)
    bool bClientMasterPoll = true;                    // 20261026 ZJH 客户端模式下是否主动轮询/同步远端寄存器
    QString strIp = QStringLiteral("0.0.0.0");        // 服务端监听 IP 或 客户端目标 IP
    int nPort = 7110;                                 // 端口
    bool bAutoStart = true;                           // 启动时自动开始监听/连接
    ClientReadBackConfig clientReadBack;              // 20261129 ZJH 客户端主站按需读回参数 (配置文件 comm.readBack, 界面不显示)

    StageSettings alignStage;  // 对位平台
    StageSettings pickStage;   // 拾取头

    std::vector<AlignCamera> vecCameras;  // 对位相机 (空表示用默认预设)
    std::vector<MarkPair> vecMarks;       // 对位 Mark
    MarkStyle markStyle;                  // Mark 外观

    PickSceneConfig pickConfig;  // 拾取场景
    AlignDisplay alignDisplay;   // 对位拍屏显示 (固定比例; Y 轴方向以 bViewYDown 为准)
    PickDisplay pickDisplay;     // 拾取拍屏显示与标定 Mark (显示产品/标定Mark 开关属运行态, 不保存)

    CalibBoardSpec calibBoard;          // 20261103 ZJH 内参标定板参数
    double dBoardPixelPitchMm = 0.0;    // 标定板显示器像素点距 (0 = 使用系统读数)
    double dBoardPrintPitchMm = 10.0;   // 标定板 PDF 打印格距 (mm)
    bool bBoardFullScreenAutoFit = true; // 20261129 ZJH 标定板全屏前自动铺满 (按目标 mm 换算格距后自动关闭)

    // 20261129 ZJH px/mm 物理像素标记: true = 本配置的 px/mm 已按物理像素口径 (新版首次生成, 或用户已确认过缩放迁移提示);
    //   旧版配置没有这个键 → false, 在缩放 ≠ 100% 的屏上启动时提示一次 (不自动改值)
    bool bPxPerMmPhysical = false;

    bool bViewYDown = false;     // 视图 Y 轴朝下 (默认数学坐标 Y 朝上)
    int nRegisterViewStart = 0;  // 寄存器表起始地址

    // 20261108 ZJH 小窗模式: 常用脚本 (按顺序对应 Ctrl+Alt+1~6)、置顶、全局热键、窗口位置 (宽高 ≤0 = 未保存过)
    QStringList lstMiniFavorites = { QStringLiteral("标定_FCLB_对位平台"), QStringLiteral("对位_FAAC"),
                                     QStringLiteral("对位_FAAL"), QStringLiteral("验证_精度") };
    bool bMiniStayOnTop = true;   // 小窗置顶
    bool bGlobalHotkeys = true;   // 启用全局热键
    QRect rcMini;                 // 小窗位置与大小
};

namespace AppConfig {
// 20261024 ZJH 默认配置文件路径: <exe 目录>/config/app_config.json
QString defaultPath();
// 20261024 ZJH 读取; 文件不存在或损坏返回 false, settings 保持默认值 (损坏时 strErr 给原因)
bool load(const QString& strPath, AppSettings& settings, QString& strErr);
// 20261024 ZJH 保存 (自动创建目录); 失败返回 false
bool save(const QString& strPath, const AppSettings& settings, QString& strErr);

// 20261129 ZJH 显示缩放迁移判断 (纯函数): px/mm 由「逻辑像素」改为「物理像素」后, 旧配置在缩放 ≠ 100% 的屏上屏上比例会变
struct DprMigrationAdvice {
    bool bPrompt = false;      // 是否弹提示 (用户确认后再写标记)
    bool bMarkNow = false;     // 是否不弹提示、直接写标记 (100% 缩放)
    double dDpr = 1.0;         // 当前屏 devicePixelRatio
    double dAlignOld = 0.0;    // 对位 px/mm 当前值
    double dAlignNew = 0.0;    // 对位 px/mm 建议值 = 旧值 × DPR
    double dPickOld = 0.0;     // 拾取 px/mm 当前值
    double dPickNew = 0.0;     // 拾取 px/mm 建议值 = 旧值 × DPR
};
// 20261129 ZJH bPhysicalMarker = 配置已有物理像素标记; dDpr 非法 (≤0 / 非有限) 时既不提示也不写标记
DprMigrationAdvice dprMigrationAdvice(bool bPhysicalMarker, double dDpr, double dAlignPxPerMm, double dPickPxPerMm);
// 20261129 ZJH 提示正文 (中文, 含缩放百分比与两项建议新值)
QString dprMigrationText(const DprMigrationAdvice& advice);
}
