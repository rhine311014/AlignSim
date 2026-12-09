# HANDOFF - 会话遗留工作

> 保存时间: 2026-12-09 06:35:00
> 触发原因: 里程碑 (Qt 6.12 重编 + 握手改按枢视协议 v0.2)

## 1. 当前任务主题
AlignSim 升级 Qt 6.12 重编, 握手对上枢视 PLC 协议 v0.2 (D:\PivotVision\docs\PLC通信协议.md)

## 2. 已完成的关键步骤
- [x] CMakePresets.json (vs2026 + Qt 6.12.0), windeployqt 构建后部署, ctest 前置 Qt PATH; 0 警告, ctest 8/8, exe 不依赖系统 PATH
- [x] 「铺满目标屏」(用户说的「一键适应分辨率」) 11-09 已在 main, 随重编进入新程序
- [x] scripts/lib/pivot.lua 取代 handshake.lua; 标定/对位/拾取/验证脚本迁移; 新增 枢视_* 5 个脚本
- [x] 寄存器表说明 / 快捷触发按 v0.2; 自用回写移到 D9000 起; 联调说明更新
- [x] test_lua 18 例 (模拟视觉覆盖 v0.2 各路径 + 全脚本语法检查)

## 3. 未完成的工作 (重要!)
- [ ] 全部改动未提交 (含 11-05/11-06 旧的未提交改动、未跟踪的 Quartz 脚本 / tools / 现场工具): 等用户同意再提交
- [ ] claude/review-fixes-1126 分支 (观微脚本审查修复) 未合入 main, 等用户决定
- [ ] 与真枢视 TCP 端到端联调 (只做了模拟视觉单元测试)
- [ ] 双爪拾取: 协议无爪号, 暂按「1 号爪 = 工位 2、2 号爪 = 工位 3」标定, 拾取时参数 1 = 爪号 (枢视预留), 需现场确认

## 4. 关键文件路径
- `scripts/lib/pivot.lua`: 枢视 v0.2 握手库 (pv.station{...}:run / :request / :writeId)
- `scripts/枢视_*.lua`: 复位 / 检测 / 产品ID / 双工位同时触发 / 心跳监视
- `CMakePresets.json`: 构建预设
- `联调说明.md` 第 2 节: 新地址表

## 5. 下次会话应该做什么 (关键!)
1. 回归: `cmake --preset vs2026` → `cmake --build --preset debug` → `ctest --preset debug`
2. 用户同意后提交; 开枢视「生产时连 PLC」跑 `枢视_心跳监视`、`标定_FCLB_对位平台`、`对位_FAAL` 做端到端联调
