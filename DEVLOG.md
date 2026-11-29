# 开发记录

## [2026-11-29]

### 06:20 - 读回参数跟随脚本、两次一致确认 (分支 fix/review-20261129)
- **修改文件**: `src/comm/PlcServer.h/.cpp`, `src/script/LuaEngine.h/.cpp`, `src/gui/MainWindow.cpp`, `scripts/lib/handshake.lua`, `tests/test_plcserver.cpp`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 修改
- **修改内容**: 新增 Lua `SetPlcReadBack(触发, 回复触发, {回复区寄存器}, 周期, 超时)`, `hs.run` 开始时按实际 regs / pollMs / timeoutMs 设置读回参数; Lua 线程只调 `PlcServer::requestReadBackOverride` (排队到主线程, 与寄存器推送同一队列, 先换参数后处理触发), 脚本结束 (含出错/停止) 时 `requestReadBackReset` 恢复配置 comm.readBack; 参数非法在 Lua 里报错 (`PlcServer::validateReadBack`)。读回确认改为「回复触发非 0 且连续两次回复区完全相同」才写入本机并停止, 第一次非 0 只记下。test_plcserver +2 (先置触发后写码拿到新码、改地址后按新地址读回并恢复), test_lua +1 (SetPlcReadBack 参数); TSan 无告警
- **说明**: 配置文件损坏时按新配置处理 (用默认值, 写 px/mm 物理像素标记, 不弹缩放迁移提示), 用户确认保持现状; 不可达异常码 9999 用户确认不变
- **关联功能**: PLC 通信 (客户端模式)

### 05:30 - 用户决定落实: 客户端按需读回、不可达默认 9999、DPR 迁移提示 (分支 fix/review-20261129)
- **修改文件**: `src/comm/PlcServer.h/.cpp`, `src/core/AppConfig.h/.cpp`, `src/gui/MainWindow.cpp`, `CMakeLists.txt`, `tests/test_plcserver.cpp`
- **修改类型**: 修改
- **修改内容**: 客户端主站模式写触发 D100 非 0 后每 10ms 读远端回复区 D150~D159, 读到回复触发非 0 整块写入本机并停止; 清触发 / 30s 超时 (红字) / 断线 / 取消主站即停; 单个读请求在途, 1s 无应答重发; 远端回复触发为 0 时不写本机; 读回值不回推。主动读改为待应答队列 (修复基恩士读应答在写之后被丢弃)。参数 `ClientReadBackConfig` (配置 `comm.readBack`)。删除 onMasterPollTick / m_pPollTimer 死代码与「待决定」注释; test_plcserver +4 例 (本地假被动服务端、端到端 handshake)
- **关联功能**: PLC 通信 (客户端模式)

- **修改文件**: `scripts/lib/handshake.lua`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 修改
- **修改内容**: `moveFailCode` 默认 9999 (`hs.MOVE_FAIL_CODE`), `false` 恢复不回码旧行为, 非数字报错; 联调说明新增「2.1 客户端模式」; test_lua 更新 handshakeMoveFailed、新增 handshakeMoveFailCodeInvalid
- **关联功能**: UVW 平台 / 视觉握手

- **修改文件**: `src/core/AppConfig.h/.cpp`, `src/gui/MainWindow.h/.cpp`, `CMakeLists.txt`, `tests/test_config.cpp` (新增), `联调说明.md`
- **修改类型**: 新增
- **修改内容**: 配置新增 `ui.pxPerMmPhysical` 标记 (首次运行/新保存为 true, 旧配置无此键为 false); 启动时旧配置 + DPR ≠ 1 非阻塞弹一次提示, 给出对位/拾取 px/mm 建议值 (旧值 × DPR), 点「知道了」后写标记保存, 不自动改值; 100% 直接写标记; 判断与文字为纯函数 `AppConfig::dprMigrationAdvice` / `dprMigrationText`; 新增 test_config 5 例。ctest 11/11 (ASan/UBSan), test_plcserver TSan 无告警
- **关联功能**: 相机拍屏标定 (旧现场升级)

### 03:50 - 代码审查修复 (分支 fix/review-20261129)
- **修改文件**: `src/sim/PickScene.cpp`, `tests/test_scenes.cpp`
- **修改类型**: 修改
- **修改内容**: `stepConveyor` 删除越界空闲产品后按旧→新下标映射重算 `m_arrHeldIndex` (原先被吸产品不跟随、place 失败或指向新补产品); 新增 `pick_conveyorKeepsHeldIndex`
- **关联功能**: 大视野拾取皮带步进

- **修改文件**: `src/sim/CalibBoard.h/.cpp`, `src/gui/CalibBoardPage.cpp`, `tests/test_board.cpp`
- **修改类型**: 修改
- **修改内容**: 3D 姿态透视由 `QTransform::rotate` (投影距离固定 1024) 改为 `CalibBoard::poseTransform` (距离 = 2×max(板宽,板高), 显式单应), 任意角度 w ≥ 0.65 不翻折, 透视强度与板像素尺寸无关; 导出画布按透视后四角包围盒 (至少 1.24 倍, 留白 8px), 板中心仍在画布中心; 新增 `poseTransformInCanvas` / `renderWithPoseNotCropped`。小板 (≤ 512px) 透视比原来略弱 (距离 960~1024 → 2×板尺寸), 大板明显减弱
- **关联功能**: 内参标定板合成姿态导出

- **修改文件**: `src/gui/AlignView.h/.cpp`, `src/gui/PickView.cpp`, `src/gui/AlignPage.cpp`, `src/gui/PickPage.cpp`, `src/sim/AlignScene.h`, `src/sim/PickScene.h`, `src/motion/StageKinematics.h`, `CMakeLists.txt`, `tests/test_views.cpp` (新增), `联调说明.md`
- **修改类型**: 修改
- **修改内容**: 固定比例 px/mm 定义为物理屏幕像素, `WorldViewMapper::setupFixed` 加 DPR 参数, 视图按 px/mm ÷ DPR 绘制 (截图 QImage 仍按 1); 标定真值、CSV 屏幕px、视野像素本就按物理像素, 现与屏上一致。**注意: 在 Windows 缩放 ≠ 100% 的屏上已标定过的现场, 屏上比例会变 (旧版实际是 px/mm × DPR 物理像素), 需按 旧值 × DPR 重设 px/mm 或重新标定**; 新增 test_views (QT_SCALE_FACTOR=2)
- **关联功能**: 相机拍屏标定

- **修改文件**: `src/sim/CalibBoard.h/.cpp`, `src/gui/CalibBoardPage.h/.cpp`, `src/core/AppConfig.h/.cpp`, `src/gui/MainWindow.cpp`, `tests/test_board.cpp`, `联调说明.md`
- **修改类型**: 修改
- **修改内容**: 新增「全屏自动铺满」勾选 (默认开, 配置 `calibBoard.fullScreenAutoFit`); 「换算像素格距」后自动取消, 全屏时保留用户格距, 只有放不下才缩小并弹框/信息栏说明; 决策函数 `CalibBoard::fitForFullScreen`
- **关联功能**: 内参标定板全屏 1:1

- **修改文件**: `src/comm/IPlcProtocol.h`, `src/comm/KeyenceLinkProtocol.cpp`, `src/comm/PlcServer.h/.cpp`, `CMakeLists.txt`, `tests/test_protocols.cpp`, `tests/test_plcserver.cpp` (新增)
- **修改类型**: 修改
- **修改内容**: 客户端改值推送超 64 字分包; 基恩士客户端模式按 CR/LF 分行、大小写无关识别 RD/RDS/WR/WRS/CR/?K (原先远端发 CR/?K/小写指令缓冲永久卡住); registersChanged 回调只读原子推送开关, 「来自远端」按线程判断; 新增 `FrameStatus::Skip`, 帧间 CR/LF 静默跳过 (单独 CR 不再回 E1); 垃圾数据每次接收合并为一条并 1 秒限频。主站定时读回远端回复区仍未启用 (待用户决定)
- **关联功能**: PLC 通信 (客户端模式 / 基恩士上位链路)

- **修改文件**: `src/motion/Stage.h/.cpp`, `src/script/LuaEngine.cpp`, `scripts/lib/handshake.lua`, `scripts/lib/verify.lua`, `tests/test_stage.cpp`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 修改
- **修改内容**: 正解失败拒绝移动并整体回滚 (轴值/间隙/随机序列/位姿); Lua 移动函数返回 true/false; handshake 目标不可达不回「移动完成」, 可选 `moveFailCode`; test_lua `runSync` 每次断开结果连接 (原先 ASan 报 stack-use-after-return)
- **关联功能**: UVW 平台 / 视觉握手

## [2026-11-09]

### 08:15 - 拍屏标定失败防呆
- **修改文件**: `src/sim/CalibBoard.h/.cpp`, `src/gui/CalibBoardPage.cpp`, `tests/test_board.cpp`, `联调说明.md`
- **修改类型**: 修改
- **修改内容**: 新增 `dmCodeSpacingFor` / `s_nMinDmCodes=4`, 铺满时自动减小 DM 码间距保证码数 (14×7 由 1 个码变 4 个); 信息栏第一行醒目显示「视觉软件格距 = X mm」及 gen_caltab MarkDist(m); DM 码少于 4 个、3D 姿态不为 0 时红字警告; 拍屏全屏带模拟倾斜时左上角红字; 纠正「无需物理倾斜即可内参标定」的错误说明
- **关联功能**: 现场标定向导失败 (重投影 15.9 px、MarkDist 填 1 mm、DM 只解出 1 个码)

### 07:10 - 标定板全屏自动铺满
- **修改文件**: `src/sim/CalibBoard.h/.cpp`, `src/gui/CalibBoardPage.h/.cpp`, `tests/test_board.cpp`, `联调说明.md`
- **修改类型**: 修改
- **修改内容**: 新增 `CalibBoard::fitToScreen` (最大整数格距 + 可选自动补行列); 「全屏 1:1 显示」前自动铺满目标屏; 全屏窗口换屏时目标显示器跟随并重新铺满; 新增「自动补行列」勾选 (默认开); 手填点距与本屏系统读数差 > 20% 时提示; test_board 新增 fitToScreen 用例
- **关联功能**: 相机内参标定板拍屏 (修复全屏留白: 窗口在笔记本屏而目标屏选的是 Mi 1080)

## [2026-11-08]

### 21:14 - 标定板加下一姿态按钮
- **修改文件**: `src/gui/CalibBoardPage.h`, `src/gui/CalibBoardPage.cpp`
- **修改类型**: 新增
- **修改内容**: 「内参标定板」页加「下一姿态 ▶」按钮 (15 个标准姿态循环, 预览与全屏同步); 全屏窗口内 → / 空格 下一张、← 上一张; 自动轮播与按钮共用 stepPose
- **关联功能**: 相机内参多姿态拍屏

### 19:55 - 小窗模式与全局热键
- **修改文件**: `src/gui/MiniPanel.h/.cpp` (新增), `src/gui/GlobalHotkeys.h/.cpp` (新增), `src/gui/MainWindow.h/.cpp`, `src/main.cpp`, `src/core/AppConfig.h/.cpp`, `CMakeLists.txt`, `tests/test_minipanel.cpp` (新增), `联调说明.md`
- **修改类型**: 新增
- **修改内容**: 置顶小窗 (Qt::Tool): 通信状态 / 运行中脚本 / 脚本下拉运行停止 / 常用脚本 ≤6 / 最近日志 / 置顶与热键开关, 关闭=回主界面; 主窗口「小窗模式」按钮 + Ctrl+M + 命令行 --mini; 全局热键 RegisterHotKey Ctrl+Alt+1~6 运行常用脚本、Ctrl+Alt+0 全部停止, 占用时提示; 配置 "mini" 节点持久化 (常用脚本/置顶/热键/位置); 顺带修复配置读取板型上限 3 → 4 (DM 码棋盘格被读成 Halcon 板); test_minipanel 5 例 (含真实注册热键 + WM_HOTKEY 分发)
- **关联功能**: 拍屏联调操作

## [2026-11-03]

### 22:20 - DM 码棋盘格改为康耐视风格
- **修改文件**: `src/sim/CalibBoard.h/.cpp`, `src/gui/CalibBoardPage.h/.cpp`, `src/core/AppConfig.cpp`, `tests/test_board.cpp`, `联调说明.md`
- **修改类型**: 重构
- **修改内容**: 按用户参考板 (Halcon 解码 13 个码: "80,90 V1 P2 MM", 16×16, light_on_dark) 重做: 码中心落在内角点, 交错网格稀疏分布 (间距 s, 错排 s/2), 2×2 格涂黑 + 白模块 + 1 模块黑边, 内容 "X,Y V1 P格距 MM"; 「码边长/格距」改为「DM 码间距」(配置 codeSpacing), 码内格距随点距/PDF 打印格距写入。验证: Halcon 解码 12/12, 格式/符号尺寸/极性与参考板一致, 反色可读; 主屏 30×18 铺满全屏逐像素一致; ctest 7/7

### 21:30 - DM 码棋盘格标定板
- **修改文件**: `src/sim/DataMatrix.h/.cpp` (新增), `src/sim/CalibBoard.h/.cpp`, `src/gui/CalibBoardPage.h/.cpp`, `src/core/AppConfig.cpp`, `CMakeLists.txt`, `tests/test_datamatrix.cpp` (新增), `tests/test_board.cpp`, `联调说明.md`
- **修改类型**: 新增
- **修改内容**: 自研 Data Matrix ECC200 编码器 (ASCII 数字对压缩、GF(256) RS 纠错、ISO 16022 附录 F 排布, 10×10~26×26); 新板型「DM 码棋盘格」: 白格中心放码, 内容 R行C列 (补零统一码长), 模块整数像素, 码占比可调; 参数框给出 Halcon 读码 + 自定义标定物流程; 配置 codeRatio 持久化。验证: ISO 例子纠错码字一致; Halcon 26 find_data_code_2d 解码 10×7/15×11/120×5/反色/透视+模糊全部正确 (3px 模块起); OpenCV findChessboardCornersSB 角点偏差 ≈0.1px; 主屏铺满全屏逐像素一致
- **关联功能**: 相机内参标定板

### 20:55 - 全屏居中偏移差1像素修复
- **修改文件**: `src/gui/CalibBoardPage.cpp`
- **修改类型**: 修改
- **修改内容**: 1:1 模式窗口物理尺寸由四舍五入改为向下取整 (150% 下 1067×1.5=1600.5 被算成 1601, 板高与屏高差为奇数时整板下移 1px)。主屏 2560×1600@150% 铺满实测: 棋盘格/反色棋盘格/对称/非对称/Halcon 五种全部逐像素一致, 板外均为纯背景

### 20:45 - 标定板铺满屏幕与预览清晰
- **修改文件**: `src/gui/CalibBoardPage.h/.cpp`, `联调说明.md`
- **修改类型**: 修改
- **修改内容**: 新增「铺满目标屏」按钮, 按目标屏物理分辨率取能放下整板的最大整数格距 (改格距参数本身, 显示/导出/视觉参数保持一致); 预览由放大位图改为按窗口尺寸矢量重绘, 圆点边缘清晰; 全屏后 raise + activateWindow 置顶并取键盘焦点。实测 2560×1600@150% 铺满后逐像素一致 (0/3328000)
- **关联功能**: 相机内参标定板

### 17:55 - 相机内参标定板
- **修改文件**: `src/sim/CalibBoard.h/.cpp`, `src/gui/CalibBoardPage.h/.cpp`, `src/gui/MainWindow.h/.cpp`, `src/core/AppConfig.h/.cpp`, `CMakeLists.txt`, `tests/test_board.cpp`, `联调说明.md`
- **修改类型**: 新增
- **修改内容**: 棋盘格/对称圆点/非对称圆点/Halcon 风格圆点板生成 (屏幕/PNG/PDF 共用绘制函数, 整数像素格距, 棋盘格无抗锯齿); 「内参标定板」页签: 预览、显示器选择、像素点距 (系统读数可覆盖)、按目标 mm 换算格距、目标屏 1:1 物理像素全屏 (抵消 Windows 缩放)、导出 PNG(含 DPI)/PDF(物理尺寸)/参数 TXT、OpenCV 与 gen_caltab 参数; 配置持久化; alignsim_core 新增 Qt6::Gui 依赖
- **关联功能**: 相机内参标定 (验证: test_board 9 例; 100%/150% 缩放双屏 1:1 逐像素一致; OpenCV 4.13 四种图案识别偏差 < 0.001px)

## [2026-10-26]

### 11:18 - 吉嘉 G+ 真实 UVW 运动学对齐、Modbus TCP 与全项优化
- **修改文件**: `src/motion/StageKinematics.h/.cpp`, `src/motion/Stage.cpp`, `src/gui/StageConfigWidget.h/.cpp`, `src/comm/ModbusTcpProtocol.h/.cpp`, `src/comm/ProtocolFactory.h/.cpp`, `src/comm/PlcServer.cpp`, `src/sim/AlignScene.h/.cpp`, `src/sim/PickScene.h/.cpp`, `src/gui/AlignView.h/.cpp`, `src/gui/AlignPage.h/.cpp`, `src/gui/PickView.h/.cpp`, `src/gui/PickPage.h/.cpp`, `src/gui/RegisterTableWidget.cpp`, `src/core/AppConfig.cpp`, `src/script/LuaEngine.h/.cpp`, `scripts/标定_FCLB_双爪拾取头.lua`, `scripts/拾取自测_无视觉.lua`, `scripts/大视野拾取.lua`, `tests/test_kinematics.cpp`, `tests/test_protocols.cpp`
- **修改类型**: 新增/优化
- **修改内容**:
  1. **吉嘉 G+ (`XXY250-90-250-SV-X`) 真实 UVW 平台对齐**: 严格按说明书第 5~7 页实现 `(Ux - at, Uy - bt)` 力臂与 `Y1(+90°)/X(180°)/Y2(-90°)` 轴向投影, 正解增加阻尼步长回退保证大角度 100% 收敛; 平台配置页内置 `G+ XXY250 (R=85mm)` 与 `G+ 说明书3-4示例 (25.456)` 预设、精度规格一键填入 (`±2.5µm/7″, 间隙8µm/12″`)、相对位姿步进 (`X'/Y'/θ'`) 与单步马达位移 `ΔU/ΔV/ΔW` 及 `±4mm/±5mm` 限位提示; 单元测试逐项核对说明书第 7 页全部 5 步数值 (误差 `< 1e-5 mm`).
  2. **Modbus TCP 协议完整实现**: 支持功能码 `0x03/0x04` 读多字、`0x06` 写单字、`0x10` 写多字、异常码与半包/粘包切帧.
  3. **光学退化模拟与虚拟存图**: 对位与拾取视图支持光照渐变/散斑噪点 (`0~100%`)、边缘微小缺口瑕疵模拟, 以及一键渲染保存 PNG 拍屏图到 `logs/`.
  4. **双爪独立挂载标定与码盘/抛料**: 支持标定 Mark 切换挂载在 `旋转中心 / 1号爪 / 2号爪` (`SetPickCalibMount`), 新增 `标定_FCLB_双爪拾取头.lua`; 拾取脚本支持 `2×5` 阵列料盘码放与反面 NG 独立抛料位.
  5. **视图交互与寄存器协议注释**: 拾取视图支持左键拖拽产品、双击翻转正反、右键直接移动当前吸嘴到点击处; 对位视图支持滚轮缩放与拖拽平移; 寄存器表新增协议中文说明列、快捷跳转按钮 (`D0/D100/D200/D300`) 与非零行高亮.
- **关联功能**: 真实 UVW 运动学 / Modbus TCP / 视觉仿真与交互

### 10:38 - 双爪先后拾取模式、标定 Mark 居中与目标/对象独立显示
- **修改文件**: `src/sim/PickScene.h/.cpp`, `src/gui/PickView.cpp`, `src/gui/PickPage.h/.cpp`, `src/gui/AlignPage.h/.cpp`, `src/gui/AlignView.cpp`, `src/core/AppConfig.cpp`, `src/script/LuaEngine.h/.cpp`, `scripts/大视野拾取.lua`, `scripts/拾取自测_无视觉.lua`, `scripts/标定_FCLB_对位平台.lua`, `scripts/标定_FCLB_拾取头.lua`, `tests/test_scenes.cpp`
- **修改类型**: 新增/优化
- **修改内容**:
  1. **双爪先后拾取 (Mode A)**: 同一拾取头支持搭载 1号爪(红) 与 2号爪(蓝), 可配各自相对旋转中心的偏移 (`dNozzle1OffX/Y`, `dNozzle2OffX/Y`); 1号爪先吸产品 1, 随后拾取头平移+旋转将 2号爪对准产品 2 吸取 (期间产品 1 随 1号爪刚性跟随平移与旋转), 最后两件一起移到放料位放下; 新增 Lua `GetNozzleCount` / `GetNozzleOffset` / `GetNozzlePose` / `MoveNozzleTo` 及 `PickAt(nozzle)` / `PlaceAt(nozzle)` / `IsHolding(nozzle)`.
  2. **标定 Mark 视野正中央**: 新增 `PickScene::moveCalibMarkToFieldCenter()` 与 Lua `CenterPickCalibMark()`, 勾选「显示标定Mark」或点击「Mark移到视野中央」时自动补偿偏移使标定 Mark 精确落在 `(W/2, H/2)`.
  3. **正面小丝印字符 / 反面无字符 + 目标/对象单独显示**: 反面产品不绘制字符 (模拟背面无丝印), 正面字符改为小字高 (`3.5mm` 可调); 对位页新增「显示目标(黑)」与「显示对象(蓝)」独立开关及 Lua `ShowAlignTarget` / `ShowAlignObject`.
- **关联功能**: 双爪拾取 / 手眼标定 / 产品正反测试

### 09:40 - Mark 大小调节与拾取产品字符/正反面 + 性能与超时优化
- **修改文件**: `src/sim/AlignScene.h`, `src/sim/PickScene.h/.cpp`, `src/gui/AlignPage.h/.cpp`, `src/gui/AlignView.cpp`, `src/gui/PickPage.h/.cpp`, `src/gui/PickView.cpp`, `src/gui/MainWindow.h/.cpp`, `src/gui/RegisterTableWidget.h/.cpp`, `src/comm/PlcServer.h/.cpp`, `src/sim/CalibRecorder.cpp`, `src/script/LuaEngine.h/.cpp`, `src/core/AppConfig.cpp`, `scripts/lib/handshake.lua`, `scripts/大视野拾取.lua`, `scripts/拾取自测_无视觉.lua`, `tests/test_scenes.cpp`
- **修改类型**: 新增/优化
- **修改内容**: 对位页将 Mark 外观/大小/线宽提至顶部即时调节, Mark 表支持单对独立尺寸; 拾取页标定 Mark 新增线宽调节; 拾取产品支持可配表面丝印字符 (默认 `TOP`) 与正反面状态 (反面时字符与特征点镜像翻转, 拾取反面判 NG 并统计, Lua 新增 `SetProductFlipped` 及 `GetProductPose/PickAt` 正反返回值); 新增 `TickMs` 单调计时修复 `sleep(10)` 粒度导致超时翻倍; 通信日志 50ms 批量纯文本写入 + 关闭报文时跳过格式化; 隐藏页签延迟刷新
- **关联功能**: Mark 尺寸调整 / 拾取产品正反测试 / 性能与稳定性

## [2026-10-25]

### 16:55 - 重复性/精度验证脚本与报告
- **修改文件**: `scripts/lib/verify.lua`, `scripts/验证_重复性.lua`, `scripts/验证_精度.lua`, `src/script/LuaEngine.h/.cpp`, `src/sim/CalibRecorder.h/.cpp`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 新增
- **修改内容**: Lua `GetActualPose/MovePoseBy/GetRotCenter/GetAlignCentroids/CsvBegin/CsvRow/CsvEnd`; 脚本移动按误差模型速度插补 + 整定; 验证库支持视觉握手与理想视觉 (actual/nominal 旋转中心) 两种对位, 输出逐轮明细与 平均/σ/3σ/最大/合格率 统计 (CSV + 日志 + D310~D318)
- **关联功能**: 对位精度验证

### 16:50 - 误差注入界面与持久化
- **修改文件**: `src/gui/StageConfigWidget.h/.cpp`, `src/gui/MainWindow.cpp`, `src/gui/AlignPage.cpp`, `src/core/AppConfig.h/.cpp`
- **修改类型**: 新增
- **修改内容**: 平台配置页误差注入分组 (勾选即开启); 状态区显示指令/实际位姿及差值; 标定真值显示实际旋转中心与偏差; 平台配置页加滚动区; 误差模型写入配置
- **关联功能**: 误差注入

### 16:47 - 平台误差模型 (指令/实际双位置)
- **修改文件**: `src/motion/StageErrorModel.h`, `src/motion/Stage.h/.cpp`, `src/sim/PickScene.cpp`, `src/gui/AlignView.cpp`, `CMakeLists.txt`, `tests/test_stage.cpp`
- **修改类型**: 新增/重构
- **修改内容**: Stage 维护指令轴值/位姿 (回写视觉) 与实际轴值/位姿 (显示与真值); 误差项: 重复定位高斯误差、反向间隙迟滞、比例 ppm、XYD 垂直度、实际旋转中心偏差、UVW 安装点偏差, 带种子可复现; 位姿移动按标称运动学逆解
- **关联功能**: 误差注入

### 15:52 - 联调说明文档
- **修改文件**: `联调说明.md`
- **修改类型**: 新增
- **修改内容**: 角色分工、握手地址表、拍屏准备、对位平台/拾取头标定与对位操作步骤、排查清单
- **关联功能**: 视觉软件 + 相机联调

### 15:49 - 拾取头标定起点移到视野中心
- **修改文件**: `src/script/LuaEngine.h/.cpp`, `scripts/标定_FCLB_拾取头.lua`
- **修改类型**: 修改
- **修改内容**: 新增 Lua `GetFieldSize()`; 拾取头标定开始时移到视野中心 (原点在视野角上, 标定 Mark 被裁掉一半)
- **关联功能**: 大视野拾取头标定

### 15:45 - 握手公共库与标定/对位脚本
- **修改文件**: `scripts/lib/handshake.lua`, `scripts/标定_FCLB_对位平台.lua`, `scripts/标定_FCLB_拾取头.lua`, `scripts/对位_FAAC.lua`, `scripts/对位_FAAL.lua`; 删除 `scripts/对位_XYD.lua`, `scripts/对位_UVW.lua`
- **修改类型**: 新增/删除
- **修改内容**: 参考工程 FCLB/FAAC/FAAL 共用流程封装为 `hs.run{}` (地址可覆盖、超时/异常码处理、可选逐点记录); 原脚本把 FCLB(标定) 误当对位, 按指令码重新拆分
- **关联功能**: 标定 / 对位

### 15:40 - 标定记录与 Lua 新函数
- **修改文件**: `src/sim/CalibRecorder.h/.cpp`, `src/script/LuaEngine.h/.cpp`, `src/gui/MainWindow.cpp`, `CMakeLists.txt`, `tests/test_lua.cpp`
- **修改类型**: 新增
- **修改内容**: CSV 逐点记录 (轴值/位姿/Mark 世界坐标与屏幕像素, UTF-8 BOM); Lua `CalibBegin/CalibRecord/CalibEnd/ShowPickCalibMark/ShowProducts`; 自定义 require 搜索器 (QFile 读取, 支持中文路径); 测试: C++ 模拟视觉跑完整 FCLB、超时、异常码
- **关联功能**: 标定记录

### 15:30 - 拍屏固定比例、拾取头标定 Mark、标定真值
- **修改文件**: `src/motion/StageKinematics.*`, `src/sim/AlignScene.*`, `src/sim/PickScene.*`, `src/gui/AlignView.*`, `src/gui/AlignPage.*`, `src/gui/PickView.*`, `src/gui/PickPage.*`, `src/core/AppConfig.*`, `src/gui/MainWindow.cpp`, `tests/test_scenes.cpp`
- **修改类型**: 新增/重构
- **修改内容**: 显示配置 (固定 px/mm、Y 轴方向) 下沉到场景, 视图从场景读取; 相机/拾取视图固定比例渲染; 拾取头标定 Mark (可配图形/尺寸/偏移); 对位页与拾取页新增标定真值; 配置持久化
- **关联功能**: 相机拍屏标定

## [2026-10-24]

### 14:16 - 补完 UVW 正解牛顿迭代
- **修改文件**: `src/motion/StageKinematics.cpp`, `tests/test_kinematics.cpp`
- **修改类型**: 修改
- **修改内容**: `UvwKinematics::axesToPose` 由一次线性解改为牛顿迭代 (最多 20 次, 轴值残差 < 1e-9mm 判收敛, 不收敛/奇异返回 bOk=false); 新增 20° 往返用例; 全部 4 个测试套件通过
- **关联功能**: UVW 平台位姿显示与对位残差

### 13:00 - 修复退出时 Qt 断言
- **修改文件**: `src/gui/MainWindow.cpp`
- **修改类型**: 修改
- **修改内容**: `~MainWindow` 先停止 PlcServer 并断开其信号; 原先子对象析构时 `PlcServer::stop()` 发信号到已析构的 MainWindow, 触发 "class destructor may have already run" 断言, 进程挂在 CRT 对话框
- **关联功能**: 程序退出

### 12:58 - 新增命令行自动运行与截图
- **修改文件**: `src/main.cpp`, `src/gui/MainWindow.h/.cpp`
- **修改类型**: 新增
- **修改内容**: `--run <脚本名>` 启动后自动运行脚本; `--grab <目录> [延时ms]` 截取所有页签后退出
- **关联功能**: 产线自动化 / 界面自检

### 12:50 - 默认 Lua 脚本
- **修改文件**: `scripts/对位_XYD.lua`, `scripts/对位_UVW.lua`, `scripts/大视野拾取.lua`, `scripts/对位自测_无视觉.lua`, `scripts/拾取自测_无视觉.lua`
- **修改类型**: 新增
- **修改内容**: 对位沿用参考工程 FCLB 握手 (D100/D102/D150/D152/D154); 拾取指令码为占位值; 两个自测脚本无需视觉软件即可跑闭环
- **关联功能**: 脚本驱动流程

### 12:45 - 界面 (P2/P3)
- **修改文件**: `src/gui/*`
- **修改类型**: 新增
- **修改内容**: 主窗口 (通信栏 + 5 个页签 + 日志)、寄存器表、对位页 (单/多相机多 Mark、可弹出相机窗口全屏拍屏)、拾取页 (产品外形/数量/视野可配、拾取误差与统计)、脚本页、平台配置页 (XYD/UVW 各自独立配置)
- **关联功能**: 界面

### 12:35 - Lua 引擎与配置持久化
- **修改文件**: `src/script/LuaEngine.h/.cpp`, `src/core/AppConfig.h/.cpp`, `tests/test_lua.cpp`
- **修改类型**: 新增
- **修改内容**: 每脚本独立 lua_State + 线程池; 指令计数钩子可打断死循环; 兼容参考工程函数名并新增位姿/对位/拾取函数; JSON 配置 (QSaveFile 原子写)
- **关联功能**: 脚本 / 配置

### 12:25 - 对位与拾取场景
- **修改文件**: `src/sim/AlignScene.h/.cpp`, `src/sim/PickScene.h/.cpp`, `tests/test_scenes.cpp`
- **修改类型**: 新增
- **修改内容**: 对位: 相机视窗 + Mark 对 + 来料偏差, 多 Mark 用 Procrustes 拟合整体残差; 拾取: 随机摆放、命中判定、拾取误差、产品随拾取头运动、统计
- **关联功能**: 对位模拟 / 大视野拾取

### 12:15 - 平台运动学 (XYD/UVW)
- **修改文件**: `src/motion/StageKinematics.h/.cpp`, `src/motion/Stage.h/.cpp`, `tests/test_kinematics.cpp`
- **修改类型**: 新增
- **修改内容**: XYD 恒等映射; UVW 逆解闭式、正解牛顿法 (迭代部分留 TODO 待补); 旋转中心可配; Stage 线程安全
- **关联功能**: 轴型 UVW / XYD

### 12:05 - 通信层 (P1)
- **修改文件**: `src/core/RegisterBank.*`, `src/comm/*`, `tests/test_protocols.cpp`
- **修改类型**: 新增
- **修改内容**: MC 3E 二进制 / MC 3E ASCII / 基恩士上位链路 / KV-MC 兼容; 每连接接收缓冲处理半包粘包; 非法报文按协议回错误码
- **关联功能**: PLC 通信

### 12:00 - 工程骨架
- **修改文件**: `CMakeLists.txt`, `.gitignore`, `third_party/lua/*`
- **修改类型**: 新增
- **修改内容**: Qt6 + CMake 工程, 复用参考工程预编译 Lua 5.4 (ScriptRunner.dll, MIT)
- **关联功能**: 构建
