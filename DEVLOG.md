# 开发记录

## [2026-12-30]

### 13:00 - 合并标定板与 S7 / Modbus RTU
- **修改文件**: `DEVLOG.md` (合并冲突, 两边记录都保留)
- **修改类型**: 合并
- **修改内容**: 用户要求合并并重新编译。claude/calib-boards 已合到 main (0894e24); 分支 claude/merge-all 在此之上再合 claude/s7-modbus-rtu, 代码无冲突; 该分支 Release 编译 0 警告, ctest 9/9
- **关联功能**: 相机内参标定板、PLC 通信

### 12:55 - 标定板扩展到 16 种 (康耐视 / Halcon / OpenCV / Kalibr)
- **修改文件**: `src/sim/CalibPatterns.h/.cpp` (新增), `src/sim/MarkerDictData.h` (新增), `src/sim/CalibBoard.h/.cpp`, `src/sim/DataMatrix.h/.cpp`, `src/gui/CalibBoardPage.h/.cpp`, `src/core/AppConfig.cpp`, `CMakeLists.txt`, `tests/test_board.cpp`, `tests/test_datamatrix.cpp`, `tests/verify_boards.py` (新增), `联调说明.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户给出康耐视 DataMatrix 标定板照片, 并要求覆盖市面上的标定板。新增 11 种图案 (清单见联调说明 8.4); DM 编码器加 ASCII+C40 与 EDIFACT, 照片中 3 个完整的码与生成结果逐模块一致; Halcon 风格圆点板的外框 / 三角改为 gen_caltab 的实际尺寸 (原来是近似值); 图像可导出 BMP, 可按打印格距写 DPI 和码内格距; 板边可印文字。验证: ctest 8/8; verify_boards.py 对 29 块板各测原图 / 透视+模糊+噪声 / PDF 共 87 项全部通过 (Halcon 26.11, OpenCV 5.1, zxing-cpp, aprilgrid)。康耐视三种板没有在 VisionPro 里试过
- **关联功能**: 相机内参标定板

## [2026-12-26]

### 17:10 - 新增西门子 S7 和 Modbus RTU
- **修改文件**: `src/comm/CommOptions.h`, `src/comm/S7Protocol.h/.cpp`, `src/comm/ModbusRtuProtocol.h/.cpp`, `src/comm/MasterLink.h/.cpp`, `src/comm/SerialSlave.h/.cpp`, `src/gui/CommOptionsDialog.h/.cpp`, `tests/test_s7_rtu.cpp` (以上新增), `src/comm/ProtocolFactory.h/.cpp`, `src/comm/PlcServer.h/.cpp`, `src/core/RegisterBank.h/.cpp`, `src/core/AppConfig.h/.cpp`, `src/gui/MainWindow.h/.cpp`, `tests/test_minipanel.cpp`, `CMakeLists.txt`, `联调说明.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 协议下拉加「西门子 S7」(枚举 7, 端口 102) 和「Modbus RTU (串口)」(枚举 8), 都能扮演 PLC 也能主动连接。S7: DBW(2n) = Dn, 双字顺序可选 (默认低字在前); RTU: 功能码处理复用 Modbus TCP。主动连接走新的 MasterLink: 一问一答、超时、重连、写入按值排队拆帧、定时读回 (发请求后本机改过的字不覆盖); 其余协议的主动连接代码没动 (一次改动超过 64 字只推前 64 字的限制仍在)。新依赖 Qt SerialPort。未与真 PLC / 真串口联调
- **关联功能**: PLC 通信

### 16:55 - 合入对位测试产品
- **修改文件**: `DEVLOG.md` (合并冲突, 两边记录都保留)
- **修改类型**: 合并
- **修改内容**: 588160b (对位测试产品) 合到已含拍完放行 (PR 4) 的 main 上, 代码无冲突; Qt 6.12.1 + VS 2026 全量编译 0 警告, ctest 8/8 (补上了 12-12 那次合并后没做的重编重测)
- **关联功能**: 对位模拟、枢视协议 v0.6

## [2026-12-13]

### 17:37 - 对位测试产品
- **修改文件**: `src/sim/AlignScene.h/.cpp`, `src/gui/AlignView.cpp`, `src/gui/AlignPage.h/.cpp`, `src/gui/MainWindow.cpp`, `src/core/AppConfig.h/.cpp`, `src/script/LuaEngine.h/.cpp`, `scripts/lib/pivot.lua`, `scripts/对位_测试产品.lua`, `tests/test_scenes.cpp`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 新增
- **修改内容**: 对位模拟页加「测试产品」（圆角矩形 + 圆孔，角点号 1 左上 2 右上 3 左下 4 右下，圆角夹到短边/4）。启用后相机 / 全局 / 离屏存图都画产品不画 Mark 对：对象实心，目标同时显示时画细框压在上面，只显示目标时画实心；全局视图标角点号。来料偏差绕对象产品中心，残差 = 中心差 + 角度差，每点差 = 4 角 + 孔。新页签「测试产品」（尺寸 / 孔 / 颜色 / 位姿 + 「测试产品预设」：单相机 160×120，产品默认 35×50、圆角 5、孔 Ø4 离底边 5），配置存 alignScene.product（颜色 #RRGGBB，旧配置不启用）。Lua 加 ShowAlignProduct / IsAlignProduct / GetAlignProductCorners，GetAlignCentroids 产品启用时返回两件中心；pivot.lua 的 Station:run 加 beforeShot / afterShot 回调（不传时行为不变）；新脚本 对位_测试产品（只显示目标拍 21 → 每次发 32 / 3 前只留对象 → N 次统计均值、3σ）。联调说明加 5b 节（枢视模板对照表）。单元测试 +7 例，0 警告，ctest 8/8
- **关联功能**: 对位模拟、枢视对位方式测试

## [2026-12-12]

### 19:45 - 合入拍完放行脚本 (claude/release-on-shot)
- **修改文件**: `DEVLOG.md` (合并冲突, 两边记录都保留)
- **修改类型**: 合并
- **修改内容**: 用户要求合入 PR 4 (1b217fd: pivot.lua 工位状态 4、枢视_拍完放行.lua、test_lua 两例、联调说明 5a 节); 先把 main (c84a354 Qt 6.12.1) 合进分支, 只有 DEVLOG 冲突, 代码无冲突。枢视端「拍完先放行」(协议 v0.6) 已在枢视 main, 两边联调过 (不放行 678 ms/件, 放行 497 ms/件)。合并后未在 Qt 6.12.1 下重编重测 (改动只涉及 Lua 脚本和 test_lua, 与 CMakePresets 的改动互不相干)
- **关联功能**: 枢视协议 v0.6「拍完先放行」

## [2026-12-11]

### 13:00 - Qt 切到 6.12.1
- **修改文件**: `CMakePresets.json`
- **修改类型**: 配置变更
- **修改内容**: CMAKE_PREFIX_PATH 从 E:/DevelopmentTools/QT/6.12.0 改到 6.12.1；`cmake --preset vs2026 --fresh` 重新配置后全量重编 0 警告，ctest 8/8；windeployqt 部署到 exe 旁的 Qt6*d.dll 均为 6.12.1，去掉 PATH 里的 Qt 后 AlignSim 能正常启动

## [2026-12-10]

### 03:15 - 枢视工位状态 4「已拍完」与放行对比脚本
- **修改文件**: `scripts/lib/pivot.lua`, `scripts/枢视_拍完放行.lua` (新增), `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 新增 / 修改
- **修改内容**: pivot.lua 工位状态加 4 已拍完 (STATE.SHOT / STATE_TEXT); Station:wait / request 加 opt.onShot(ms), 等回复期间第一次看到 4 时回调一次, ans.shotMs 记发出到拍完的毫秒 (没看到为 nil); 新脚本 枢视_拍完放行 连续检测 N 件, 模拟换料时间, 对比「回复后换料」和「见 4 就换料」的平均节拍 (参数可用全局 RS_* 覆盖, 结果留在 RS_RESULT); test_lua 加 pivotShotState / pivotReleaseOnShotScript; 联调说明加 5a 节「拍完先放行」, 地址表工位状态补 4
- **关联功能**: 枢视协议 v0.6「拍完先放行」(枢视端待多机分支合入 main 后实现)

## [2026-12-09]

### 08:05 - W 区单独存储，一键铺满目标屏
- **修改文件**: `src/core/RegisterBank.h`, `src/comm/BoardSimProtocol.h/.cpp`, `src/script/LuaEngine.cpp`, `src/gui/RegisterTableWidget.h/.cpp`, `src/gui/MainWindow.h/.cpp`, `src/gui/AlignView.h/.cpp`, `src/gui/PickPage.h/.cpp`, `src/gui/AlignPage.h/.cpp`, `scripts/lib/pivot.lua`, `tests/test_protocols.cpp`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 链接寄存器 W 单独一块 (RegisterBank::linkW, W0~WFFFF), 三菱板卡仿真的 W 读写落这里不再混进 D; 通信寄存器页加「区域」D / W 切换 (W 地址十六进制大写, 快捷 W0 / W100 / W200 / W300, D 区的快照与快捷触发在 W 区隐藏, 备注分开存); 脚本地址支持 'W1A0' (十六进制), pivot.station 加 dev = "W"。大视野拾取 / 对位模拟页加目标屏下拉 (默认第一块副屏, 插拔屏自动刷新) 和「铺满目标屏」: 按视野宽高算刚好铺满该屏的 px/mm (逻辑像素, 向下取 0.001), 开固定比例并把视图弹到该屏全屏, 已开固定比例且要改比例时先提示标定作废。测试: boardSim_basic 改查 W 落 W 区, pivotTwoStepW 改用 dev = "W" 并测 'W1A0' 读写与非法 W 地址。全量 8/8, 0 警告
- **关联功能**: 枢视三菱板卡联调、拍屏

### 07:50 - 新增三菱板卡仿真协议
- **修改文件**: `src/comm/BoardSimProtocol.h/.cpp` (新增), `src/comm/ProtocolFactory.h/.cpp`, `src/comm/PlcServer.cpp`, `src/core/AppConfig.cpp`, `CMakeLists.txt`, `scripts/lib/pivot.lua`, `scripts/枢视_双工位同时触发.lua`, `tests/test_protocols.cpp`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 协议下拉加「三菱板卡仿真 (CC-Link IE, 配枢视)」(枚举 6, 默认端口 6151, 只做服务端): 收枢视转来的 mdOpen / mdClose / mdReceiveEx / mdSendEx, 扮演视觉板卡 + 网络 + PLC CPU (网络 1 站 1); D 按网络号站号访问, 错了回 101 / 70; W 本卡 (网络 0 站 255) 和 PLC 共用寄存器表, 视觉只能写 W200~W3FF, 区外照回 0 不落地并告警。pivot.lua 加 out (视觉发送区偏移) 和 twoStep (两步握手: PLC 只清触发, 等视觉清回复触发再发下一条)。测试: test_protocols 加 boardSim_basic, test_lua 加 pivotTwoStepW; 和枢视仿真后端 + StationHandshake 跨仓联调 D / W 各 3 轮全对。全量 8/8, 0 警告
- **关联功能**: 枢视三菱板卡联调

### 07:02 - 合入观微脚本审查修复
- **修改文件**: `scripts/观微_握手.lua`, `src/comm/PlcServer.h/.cpp`, `src/script/LuaEngine.cpp`, `tests/test_lua.cpp`, `tests/test_protocols.cpp`, `联调说明.md` (来自分支 claude/review-fixes-1126)
- **修改类型**: 合并
- **修改内容**: 用户要求合入 7d14282 (观微握手脚本超时后清触发; 客户端模式线程安全与畸形应答; 寄存器接口越界报错), 无冲突; 合并后全量编译 0 警告, ctest 8/8。另按用户要求把 Quartz 脚本、`tools/`、`现场工具/` 移到回收站 (未提交过)
- **关联功能**: 观微联调

### 06:32 - 握手改按枢视协议 v0.2
- **修改文件**: `scripts/lib/pivot.lua` (新增), `scripts/lib/handshake.lua` (删除), `scripts/标定_FCLB_对位平台.lua`, `scripts/标定_FCLB_拾取头.lua`, `scripts/标定_FCLB_双爪拾取头.lua`, `scripts/对位_FAAL.lua`, `scripts/对位_FAAC.lua`, `scripts/大视野拾取.lua`, `scripts/lib/verify.lua`, `scripts/验证_重复性.lua`, `scripts/验证_精度.lua` (修改), `scripts/枢视_复位.lua`, `scripts/枢视_检测.lua`, `scripts/枢视_产品ID.lua`, `scripts/枢视_双工位同时触发.lua`, `scripts/枢视_心跳监视.lua` (新增), `src/gui/RegisterTableWidget.cpp`, `src/script/LuaEngine.h`, `tests/test_lua.cpp`, `联调说明.md`
- **修改类型**: 新增 / 修改 / 删除
- **修改内容**: 按 `D:\PivotVision\docs\PLC通信协议.md` v0.2: 每工位独立握手区 (16 项) / 结果区 / ID 区 (默认 D100n / D1000n / D1000n+500), 单双字与 X/Y/θ 小数位可设; 回复码 1 OK / 2 去移动 / 3 NG + 原因码, 去移动目标从结果区第 1 件读; 到位拍照发 3 (原 101 作废); 读完同一次扫描先清触发再清回复触发; 等回复时查心跳 (默认 3 s 不翻转报视觉异常), 开始前提示运行位 / 报警; 对位不循环回 1 时走到结果目标; 拾取改 38 + 逐件 80; 新增复位 / 检测 (数据格) / SN 收发 (85/97) / 两工位同时触发 / 心跳监视脚本。模拟器自用回写 (残差、拾取误差、验证汇总) 由 D200/D300 起移到 D9000 起, 不占工位地址块。寄存器表说明与快捷触发按新地址 (原按钮写 4/1/20 本就不对)。test_lua 用模拟视觉重写握手用例并新增: 对位循环 / 不循环、NG 原因、超时清触发、心跳停 / 心跳正常、一次全发 + 数据格、逐件发、单字 + 小数位 2、ID 编解码与互换、全部脚本语法检查。验证: 0 警告, ctest 8/8 (test_lua 18 例); 变异 4 处 (MMVA 写回 101 / 不清回复触发 / 数据区起点按本次件数 / 脚本语法错) 全被打红
- **关联功能**: 枢视 PLC 联调

### 06:22 - 升级 Qt 6.12 重新编译
- **修改文件**: `CMakePresets.json` (新增), `CMakeLists.txt`
- **修改类型**: 新增 / 修改
- **修改内容**: Qt 6.10.1 已卸载 (旧 build 与系统 PATH 仍指向它, exe 起不来); 照搬枢视预设 (VS 2026 x64, Qt E:/DevelopmentTools/QT/6.12.0/msvc2022_64), `cmake --preset vs2026 --fresh` 重新配置; AlignSim 构建后跑 windeployqt 把 Qt 运行库拷到 exe 旁, 测试经 ctest 前置 Qt bin 到 PATH。「铺满目标屏」/ 全屏自动铺满 (11-09 已提交) 与未提交的 11-05/11-06 改动一并编入。验证: 全量重编 0 警告, ctest 8/8, 去掉 PATH 里的 Qt 后 exe 能正常启动
- **关联功能**: 构建环境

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

### 19:25 - 现场工具支持角落节点
- **修改文件**: `现场工具/UVW脚坐标现场辨识.xlsx`, `现场工具/UVW脚坐标现场辨识_操作流程.txt`
- **修改类型**: 修改
- **修改内容**: 依据现场图纸 Y4050-A10 (R=219.203, 45°/135°/225° → X1(155,155) Y1(-155,155) X2(-155,-155)) 支持角落节点: 3_结果 新增 "角落节点换算" (保留沿轴分量, 只换辨识力臂), 6_尺寸反推力臂 新增比例 k 与节点缩放表 (预填现场值, 第 1 轮力臂 152.5/137 → 155.839); 流程补充节点定义、两分量作用、图纸换算、步骤 4.5 与 B3 角落示例。Excel 重算验证 +Y/-X/-Y 三向换算正确, 原有单元格除判断文字外不变
- **关联功能**: UVW 现场调试

## [2026-11-06]

### 08:45 - Quartz 实测脚本补全
- **修改文件**: `scripts/Quartz_对位_分步.lua`, `scripts/Quartz_对位_全流程.lua`, `scripts/Quartz_拾取.lua` (修改), `scripts/Quartz_对位_角度探针.lua`, `scripts/Quartz_对位_框里拍一次.lua`, `scripts/Quartz_拾取_摆一个.lua`, `scripts/Quartz_清寄存器.lua` (新增)
- **修改类型**: 新增 / 修改
- **修改内容**: 分步 / 全流程去掉切显示（框套块目标对象同时显示），每拍核对视觉偏差 + 真值（超 0.05 mm 记超差、超 3 mm 疑似抓错当场停），逐次落 CSV；真值残差改写 D400/402/404（原 D300 撞拾取工位基址 300 的命令字）；拾取 10 轮并落 CSV；角度探针（远 / 框里 × 三个角度各拍 3 次只算不走）、框里拍一次、摆一个正面产品、清命令区（B+0..9、B+47）
- **关联功能**: Quartz 对位 / 拾取实测

## [2026-11-05]

### 17:52 - 预设错开、框套块图形
- **修改文件**: `src/sim/AlignScene.h/.cpp`, `src/gui/AlignView.cpp`, `src/gui/AlignPage.h/.cpp`, `src/gui/PickPage.cpp`, `src/core/AppConfig.cpp`, `tests/test_scenes.cpp`, `tests/test_lua.cpp`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户 11-05「初始状态不要让他重合在一起，不然都不好做模板」: 四个快速预设的对象名义位置改为目标 + (0, 视野短边/3) (单相机 15mm、20×15 视野 5mm), 平台原点无来料偏差时目标与对象分开、都在视野内 (残差算法不变, 对位把对象搬到目标上); 新增图形「空心方框」「圆环」(MarkShape 5/6, 追加不改老编号) 与目标 / 对象各自尺寸 (样式 targetSize/objectSize, 0 = 跟全局, 老配置读成 0), 可做框套块 (目标空心方框大、对象实心方块小, 对齐后互不遮挡); markDrawSize 统一尺寸优先级 (该对单独 > 目标/对象尺寸 > 全局); 图形号上界改用 kMarkShapeCount。两条老用例 (align_screenOffsetPx、handshakeCalibrationFclb) 原本依赖默认预设里对象与目标重合, 改为用例里显式摆 Mark、断言不变; align_multiMarkRotation 期望值加上名义错开量。新增用例: 预设错开且在视野内、尺寸优先级、配置读写与老配置兼容。验证: 全目标 0 警告, ctest 7/7; 变异 3 处 (错开比例 0 / 忽略角色尺寸 / 不读 targetSize) 全被打红
- **关联功能**: Quartz 对位实测 (真相机拍屏)

### 17:20 - Quartz 对接脚本
- **修改文件**: `scripts/lib/quartz.lua`, `scripts/Quartz_标定_对位平台.lua`, `scripts/Quartz_对位_准备.lua`, `scripts/Quartz_对位_分步.lua`, `scripts/Quartz_对位_全流程.lua`, `scripts/Quartz_拾取_标定.lua`, `scripts/Quartz_拾取_示教.lua`, `scripts/Quartz_拾取.lua` (均新增)
- **修改类型**: 新增
- **修改内容**: AlignSim 扮演按 Quartz 装配工位 PLC 接口 (基址 B, 命令字 / 状态 / 运动请求到位握手) 写程序的 PLC; 标定 (命令字 6)、分步对位 (1→2→3→PLC 走→4, 每次落 CSV)、全流程 (5)、拾取标定 / 示教 / 拾取
- **关联功能**: Quartz 对位实测

## [2026-11-06]

### 23:45 - 现场脚坐标辨识资料修正
- **修改文件**: `现场工具/UVW脚坐标现场辨识_操作流程.txt`, `现场工具/UVW脚坐标现场辨识.xlsx`
- **修改类型**: 修改
- **修改内容**: 复算核对表格公式 (示例数据还原真值 U150/V120/W150); 修正 "尺寸与脚坐标无关" 结论: 视觉用 "两点+已知指令角" 标旋转中心时跨相机尺寸 ≈ 标准×设定力臂/实际力臂 (仿真验证); 新增 二-B 尺寸反推力臂法、步骤 1.4/5.7、注意事项 6/7、现场记录栏; 表格新增 "6_尺寸反推力臂" 页 (Excel 重算验证判断分支), 原 6 页内容不变
- **关联功能**: UVW 现场调试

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
