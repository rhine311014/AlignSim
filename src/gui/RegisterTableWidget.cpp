// 20261024 ZJH RegisterTableWidget 实现
#include "gui/RegisterTableWidget.h"

#include "core/RegisterBank.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {
// 20261024 ZJH 列定义
enum Column { ColAddr = 0, ColInt16, ColHex, ColInt32, ColFloat, ColDesc, ColCount };

// 20261209 ZJH 起始地址框: 十六进制时大写 (W1A0, 与 GX Works / 枢视一致; QSpinBox 默认小写)
class AddrSpinBox : public QSpinBox
{
public:
    using QSpinBox::QSpinBox;

protected:
    QString textFromValue(int nValue) const override
    {
        return displayIntegerBase() == 16 ? QString::number(nValue, 16).toUpper() : QSpinBox::textFromValue(nValue);
    }
};

// 20261209 ZJH 枢视协议 v0.2 握手区 16 项说明 (项号 = 下标)
const char* const s_arrHandshakeItems[16] = {
    "PLC→视觉: 触发 (非 0 = 有请求)",
    "PLC→视觉: 指令码 (1复位 3到位拍照 10标定 21目标拍照 32/33对位 38拾取拍照 80取结果 85读SN 86检测 97读码)",
    "PLC→视觉: 参数 1 (标定组 / 件号 / 位置号 / 爪号)",
    "PLC→视觉: 参数 2",
    "PLC→视觉: 参数 3",
    "PLC→视觉: 当前位置 X (×10^小数位)",
    "PLC→视觉: 当前位置 Y (×10^小数位)",
    "PLC→视觉: 当前位置 θ (×10^小数位)",
    "视觉→PLC: 运行位 (1 生产中, 0 停止 / 调试)",
    "视觉→PLC: 心跳 (每秒 0/1 翻转, 3 秒不变 = 视觉异常)",
    "视觉→PLC: 回复触发 (1 = 回复好了)",
    "视觉→PLC: 回显指令码 (去移动时 3, 结束时回起始指令)",
    "视觉→PLC: 回复码 (1 OK / 2 去移动 / 3 NG)",
    "视觉→PLC: NG 原因码 (0 无, 见协议第 7 节)",
    "视觉→PLC: 缺陷类型码 (0 无缺陷)",
    "视觉→PLC: 工位状态 (0 未就绪 1 空闲 2 忙 3 报警)",
};

// 20261209 ZJH 寄存器中文说明: 按枢视协议 v0.2 默认地址 (双字) 对照
// 工位 n (1~9): 握手区 D(100n) 起 16 项, 结果区 D(1000n) 起, ID 区 D(1000n+500) 起 (单字); D9000 起为模拟器自用回写
QString registerDescription(int nAddr)
{
    // 20261209 ZJH 模拟器自用回写区 (残差 / 拾取误差 / 验证汇总, Float)
    switch (nAddr) {
    case 9000: return QStringLiteral("模拟器回写: 对位残差 ΔX (Float mm)");
    case 9002: return QStringLiteral("模拟器回写: 对位残差 ΔY (Float mm)");
    case 9004: return QStringLiteral("模拟器回写: 对位残差 Δθ (Float °)");
    case 9010: return QStringLiteral("验证汇总: X 3σ (Float µm)");
    case 9012: return QStringLiteral("验证汇总: Y 3σ (Float µm)");
    case 9014: return QStringLiteral("验证汇总: θ 3σ (Float °)");
    case 9016: return QStringLiteral("验证汇总: 合格率 % (Float)");
    case 9018: return QStringLiteral("验证汇总: 有效轮数 (Float)");
    case 9100: return QStringLiteral("模拟器回写: 是否吸到 (1=吸到)");
    case 9102: return QStringLiteral("模拟器回写: 拾取误差 ΔX (Float mm)");
    case 9104: return QStringLiteral("模拟器回写: 拾取误差 ΔY (Float mm)");
    case 9106: return QStringLiteral("模拟器回写: 拾取误差 Δθ (Float °)");
    case 9108: return QStringLiteral("模拟器回写: 是否误吸反面 (1=反面)");
    default: break;
    }
    // 20261209 ZJH 工位 n 握手区: D(100n) ~ D(100n+31), 双字每项占偶数地址
    if (nAddr >= 100 && nAddr < 1000) {
        const int nNo = nAddr / 100;           // 工位号
        const int nOffset = nAddr - nNo * 100;  // 区内偏移 (字)
        // 20261209 ZJH 只对每项的低字 (偶数偏移) 标说明, 高字留空
        if (nOffset < 32 && nOffset % 2 == 0) {
            return QStringLiteral("工位%1 握手 项%2 · ").arg(nNo).arg(nOffset / 2)
                + QString::fromUtf8(s_arrHandshakeItems[nOffset / 2]);
        }
        return QString();
    }
    // 20261209 ZJH 工位 n 结果区与 ID 区: D(1000n) 起
    if (nAddr >= 1000 && nAddr < 10000) {
        const int nNo = nAddr / 1000;            // 工位号
        const int nOffset = nAddr - nNo * 1000;  // 区内偏移 (字)
        // 20261209 ZJH ID 区 (固定单字): +500 字符数, +501 起每字 2 个 ASCII
        if (nOffset == 500) {
            return QStringLiteral("工位%1 ID 区: 字符数").arg(nNo);
        }
        if (nOffset > 500 && nOffset < 520) {
            return QStringLiteral("工位%1 ID 区: 第 %2~%3 个字符 (低字节在前)").arg(nNo).arg(2 * (nOffset - 500) - 1).arg(2 * (nOffset - 500));
        }
        // 20261209 ZJH 结果区按双字: 项 0 件数, 项 1 OK 件数, 项 2+4i 起第 i+1 件 (数据区起点取决于「最多件数」)
        if (nOffset < 500 && nOffset % 2 == 0) {
            const int nItem = nOffset / 2;  // 项号
            if (nItem == 0) {
                return QStringLiteral("工位%1 结果 项0 · 本次件数 N").arg(nNo);
            }
            if (nItem == 1) {
                return QStringLiteral("工位%1 结果 项1 · OK 件数").arg(nNo);
            }
            const int nPiece = (nItem - 2) / 4 + 1;  // 第几件
            static const char* const s_arrField[4] = { "状态 (1 OK 3 NG 0 空)", "X", "Y", "θ" };
            // 20261209 ZJH 第 1 件之后的项也可能是数据格 (最多件数 = 1 时项 6 是数据个数), 一并说明
            const QString strNote = nPiece == 1 ? QString() : QStringLiteral(" / 或数据区");
            return QStringLiteral("工位%1 结果 项%2 · 第 %3 件 %4%5").arg(nNo).arg(nItem).arg(nPiece)
                .arg(QString::fromUtf8(s_arrField[(nItem - 2) % 4]), strNote);
        }
    }
    return QString();  // 其他地址无说明
}
}

RegisterTableWidget::RegisterTableWidget(RegisterBank* pBank, QWidget* pParent)
    : QWidget(pParent)
    , m_pBank(pBank)
    , m_pBankD(pBank)
{
    auto* pMain = new QVBoxLayout(this);
    pMain->setContentsMargins(10, 10, 10, 10);
    pMain->setSpacing(8);

    auto* pTopCard = new QFrame(this);
    pTopCard->setObjectName(QStringLiteral("ToolbarCard"));
    auto* pTopCardLayout = new QVBoxLayout(pTopCard);
    pTopCardLayout->setContentsMargins(10, 8, 10, 8);
    pTopCardLayout->setSpacing(6);

    auto* pTop = new QHBoxLayout();
    pTop->setSpacing(8);
    // 20261209 ZJH 区域: D 数据寄存器 / W 链接寄存器 (没有 W 区时只能看 D)
    m_pComboArea = new QComboBox(pTopCard);
    m_pComboArea->addItems({ QStringLiteral("D 数据寄存器"), QStringLiteral("W 链接寄存器 (十六进制)") });
    m_pComboArea->setToolTip(QStringLiteral("W 区给「三菱板卡仿真」用: PLC 站发 W0~W1FF, 视觉站发 W200~W3FF"));
    m_pComboArea->setEnabled(pBank->linkW() != nullptr);
    m_pSpinStart = new AddrSpinBox(pTopCard);
    m_pSpinStart->setRange(0, RegisterBank::s_nRegisterCount - s_nRowCount);
    m_pSpinStart->setPrefix(QStringLiteral("D"));
    m_pSpinStart->setSingleStep(s_nRowCount);
    auto* pBtnD0 = new QPushButton(QStringLiteral("D0 (基础区)"), pTopCard);
    // 20261209 ZJH 跳转按钮按枢视协议 v0.2 默认地址: 工位 1 握手 / 结果, 工位 2 握手, 模拟器回写区
    auto* pBtnD100 = new QPushButton(QStringLiteral("D100 (工位1握手)"), pTopCard);
    pBtnD100->setProperty("primary", true);
    auto* pBtnD1000 = new QPushButton(QStringLiteral("D1000 (工位1结果)"), pTopCard);
    auto* pBtnD200St2 = new QPushButton(QStringLiteral("D200 (工位2握手)"), pTopCard);
    auto* pBtnD9000 = new QPushButton(QStringLiteral("D9000 (模拟器回写)"), pTopCard);
    auto* pBtnExport = new QPushButton(QStringLiteral("导出快照"), pTopCard);
    pBtnExport->setToolTip(QStringLiteral("导出当前所有非零寄存器数值与协议备注到 JSON 文件"));
    auto* pBtnImport = new QPushButton(QStringLiteral("导入快照"), pTopCard);
    pBtnImport->setToolTip(QStringLiteral("从 JSON 快照文件恢复寄存器数值与协议备注"));
    auto* pBtnClear = new QPushButton(QStringLiteral("全部寄存器清零"), pTopCard);
    pBtnClear->setProperty("danger", true);
    // 20261209 ZJH W 区跳转: PLC / 视觉两个发送区, 及按偏移 200 排的工位 1 握手 (PLC 写 W100, 视觉写 W300)
    auto* pBtnW0 = new QPushButton(QStringLiteral("W0 (PLC 发送区)"), pTopCard);
    auto* pBtnW100 = new QPushButton(QStringLiteral("W100 (工位1握手·PLC写)"), pTopCard);
    pBtnW100->setProperty("primary", true);
    auto* pBtnW200 = new QPushButton(QStringLiteral("W200 (视觉发送区)"), pTopCard);
    auto* pBtnW300 = new QPushButton(QStringLiteral("W300 (工位1握手·视觉写)"), pTopCard);
    m_lstDOnly = { pBtnD0, pBtnD100, pBtnD1000, pBtnD200St2, pBtnD9000, pBtnExport, pBtnImport };
    m_lstWOnly = { pBtnW0, pBtnW100, pBtnW200, pBtnW300 };
    pTop->addWidget(new QLabel(QStringLiteral("区域:"), pTopCard));
    pTop->addWidget(m_pComboArea);
    pTop->addWidget(new QLabel(QStringLiteral("起始地址:"), pTopCard));
    pTop->addWidget(m_pSpinStart);
    for (QPushButton* pBtnW : { pBtnW0, pBtnW100, pBtnW200, pBtnW300 }) {
        pTop->addWidget(pBtnW);
        pBtnW->setVisible(false);
    }
    pTop->addWidget(pBtnD0);
    pTop->addWidget(pBtnD100);
    pTop->addWidget(pBtnD1000);
    pTop->addWidget(pBtnD200St2);
    pTop->addWidget(pBtnD9000);
    pTop->addStretch();
    pTop->addWidget(pBtnExport);
    pTop->addWidget(pBtnImport);
    pTop->addWidget(pBtnClear);
    pTopCardLayout->addLayout(pTop);

    // 第二行: 联调快捷握手触发按钮 + 实时闪烁说明
    auto* pQuickRow = new QHBoxLayout();
    pQuickRow->setSpacing(8);
    // 20261209 ZJH 快捷触发按枢视协议 v0.2 (双字): 对位 / 标定发工位 1 (D100 起), 拾取发工位 2 (D200 起)
    auto* pBtnTrigAlign = new QPushButton(QStringLiteral("⚡ 触发对位 (工位1 D102=32)"), pTopCard);
    pBtnTrigAlign->setProperty("primary", true);
    pBtnTrigAlign->setToolTip(QStringLiteral("清 D120 (回复触发), 写 D102=32 (FAAL 对位), 再置 D100=1 (触发), 模拟一次 PLC 对位请求; 只发一次, 不走移动循环"));
    auto* pBtnTrigCalib = new QPushButton(QStringLiteral("⚡ 触发标定 (工位1 D102=10)"), pTopCard);
    pBtnTrigCalib->setToolTip(QStringLiteral("清 D120, 写 D102=10 (FCLB 标定), 再置 D100=1, 模拟一次 PLC 标定请求; 走完整标定请运行脚本 标定_FCLB_对位平台"));
    auto* pBtnTrigPick = new QPushButton(QStringLiteral("⚡ 触发拾取 (工位2 D202=38)"), pTopCard);
    pBtnTrigPick->setToolTip(QStringLiteral("清 D220, 写 D202=38 (FALP 拾取拍照), 再置 D200=1, 模拟一次 PLC 拾取请求"));
    auto* pBtnResetHandshake = new QPushButton(QStringLiteral("复位握手 (工位1/2 触发与回复触发清零)"), pTopCard);
    pBtnResetHandshake->setToolTip(QStringLiteral("将 D100 / D200 (触发) 与 D120 / D220 (回复触发) 清零"));
    auto* pLabelQuick = new QLabel(QStringLiteral("联调快捷触发:"), pTopCard);
    m_lstDOnly << pLabelQuick << pBtnTrigAlign << pBtnTrigCalib << pBtnTrigPick << pBtnResetHandshake;  // 20261209 ZJH 快捷触发按 D 区协议
    pQuickRow->addWidget(pLabelQuick);
    pQuickRow->addWidget(pBtnTrigAlign);
    pQuickRow->addWidget(pBtnTrigCalib);
    pQuickRow->addWidget(pBtnTrigPick);
    pQuickRow->addWidget(pBtnResetHandshake);
    pQuickRow->addStretch();
    pQuickRow->addWidget(new QLabel(QStringLiteral("提示: 刚被写入的寄存器高亮橙黄 2 秒; 双击任意数值或「协议说明」可直接修改"), pTopCard));
    pTopCardLayout->addLayout(pQuickRow);
    pMain->addWidget(pTopCard);

    m_pTable = new QTableWidget(s_nRowCount, ColCount, this);
    m_pTable->setAlternatingRowColors(true);
    m_pTable->setHorizontalHeaderLabels({ QStringLiteral("地址"), QStringLiteral("16位 (Int16)"), QStringLiteral("十六进制 (HEX)"),
                                          QStringLiteral("32位 (Int32 低字在前)"), QStringLiteral("浮点数 (Float)"), QStringLiteral("协议说明 (可双击编辑)") });
    m_pTable->verticalHeader()->setVisible(false);
    m_pTable->verticalHeader()->setDefaultSectionSize(24);
    m_pTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_pTable->horizontalHeader()->setSectionResizeMode(ColDesc, QHeaderView::Interactive);
    m_pTable->setColumnWidth(ColDesc, 320);
    pMain->addWidget(m_pTable);

    m_pRefreshTimer = new QTimer(this);
    m_pRefreshTimer->setSingleShot(true);
    m_pRefreshTimer->setInterval(100);

    connect(m_pSpinStart, qOverload<int>(&QSpinBox::valueChanged), this, &RegisterTableWidget::refresh);
    connect(pBtnD0, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(0); });
    connect(pBtnD100, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(100); });
    connect(pBtnD1000, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(1000); });
    connect(pBtnD200St2, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(200); });
    connect(pBtnD9000, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(9000); });
    connect(pBtnW0, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(0); });
    connect(pBtnW100, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(0x100); });
    connect(pBtnW200, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(0x200); });
    connect(pBtnW300, &QPushButton::clicked, this, [this] { m_pSpinStart->setValue(0x300); });
    connect(m_pComboArea, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int nIndex) { setArea(nIndex == 1); });
    connect(pBtnExport, &QPushButton::clicked, this, &RegisterTableWidget::onExportSnapshot);
    connect(pBtnImport, &QPushButton::clicked, this, &RegisterTableWidget::onImportSnapshot);
    connect(pBtnClear, &QPushButton::clicked, this, [this] {
        m_hashChangedTick.clear();
        m_pBank->clear();
    });
    // 20261209 ZJH 一次快捷触发: 先清回复触发 (视觉见回复触发为 0 才接单), 写指令码, 最后置触发 (协议: 参数先写好再置触发)
    auto triggerStation = [this](int nHsAddr, int nCmd) {
        m_pSpinStart->setValue(nHsAddr);           // 跳到该工位握手区, 方便看回复
        m_pBankD->setInt32(nHsAddr + 20, 0);        // 项 10 回复触发清零
        m_pBankD->setInt32(nHsAddr + 2, nCmd);      // 项 1 指令码
        m_pBankD->setInt32(nHsAddr, 1);             // 项 0 触发
    };
    connect(pBtnTrigAlign, &QPushButton::clicked, this, [triggerStation] { triggerStation(100, 32); });
    connect(pBtnTrigCalib, &QPushButton::clicked, this, [triggerStation] { triggerStation(100, 10); });
    connect(pBtnTrigPick, &QPushButton::clicked, this, [triggerStation] { triggerStation(200, 38); });
    connect(pBtnResetHandshake, &QPushButton::clicked, this, [this] {
        // 20261209 ZJH 工位 1、2: 先清触发再清回复触发 (协议规定的清除顺序)
        for (int nHsAddr : { 100, 200 }) {
            m_pBankD->setInt32(nHsAddr, 0);
            m_pBankD->setInt32(nHsAddr + 20, 0);
        }
    });
    connect(m_pRefreshTimer, &QTimer::timeout, this, &RegisterTableWidget::refresh);
    // 20261024 ZJH 寄存器写入可能来自脚本线程, 排队连接
    // 20261209 ZJH D / W 两区各自的写入只在显示该区时刷新
    connect(m_pBankD, &RegisterBank::registersChanged, this, [this](int nAddr, int nCount) {
        if (!m_bW) {
            onRegistersChanged(nAddr, nCount);
        }
    }, Qt::QueuedConnection);
    if (m_pBankD->linkW()) {
        connect(m_pBankD->linkW(), &RegisterBank::registersChanged, this, [this](int nAddr, int nCount) {
            if (m_bW) {
                onRegistersChanged(nAddr, nCount);
            }
        }, Qt::QueuedConnection);
    }
    connect(m_pTable, &QTableWidget::itemChanged, this, &RegisterTableWidget::onItemChanged);

    loadCustomDescriptions();
    refresh();
}

QString RegisterTableWidget::descriptionFor(int nAddr) const
{
    auto it = m_hashCustomDesc.find(descKey(nAddr));
    if (it != m_hashCustomDesc.end()) {
        return it.value();
    }
    return m_bW ? QString() : registerDescription(nAddr);  // 20261209 ZJH 内置说明只有 D 区
}

// 20261209 ZJH 切 D / W 区: 换寄存器块、地址进制和前缀、显隐各区按钮, 起始地址回 0
void RegisterTableWidget::setArea(bool bW)
{
    if (bW && !m_pBankD->linkW()) {
        return;  // 没有 W 区
    }
    m_bW = bW;
    m_pBank = bW ? m_pBankD->linkW() : m_pBankD;
    m_hashChangedTick.clear();
    for (QWidget* pWidget : m_lstDOnly) {
        pWidget->setVisible(!bW);
    }
    for (QWidget* pWidget : m_lstWOnly) {
        pWidget->setVisible(bW);
    }
    m_pSpinStart->blockSignals(true);
    m_pSpinStart->setPrefix(bW ? QStringLiteral("W") : QStringLiteral("D"));
    m_pSpinStart->setDisplayIntegerBase(bW ? 16 : 10);
    m_pSpinStart->setSingleStep(bW ? 0x40 : s_nRowCount);
    m_pSpinStart->setValue(bW ? 0x100 : 100);
    m_pSpinStart->blockSignals(false);
    refresh();
}

void RegisterTableWidget::loadCustomDescriptions()
{
    QFile file(QCoreApplication::applicationDirPath() + QStringLiteral("/config/register_notes.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        bool bOk = false;
        const int nAddr = it.key().toInt(&bOk);
        // 20261209 ZJH D 区 0~65535, W 区备注键 s_nWKeyBase 起
        if (bOk && nAddr >= 0 && (nAddr < RegisterBank::s_nRegisterCount
                                  || (nAddr >= s_nWKeyBase && nAddr < s_nWKeyBase + RegisterBank::s_nRegisterCount))) {
            m_hashCustomDesc.insert(nAddr, it.value().toString());
        }
    }
}

void RegisterTableWidget::saveCustomDescriptions() const
{
    const QString strPath = QCoreApplication::applicationDirPath() + QStringLiteral("/config/register_notes.json");
    QDir().mkpath(QFileInfo(strPath).absolutePath());
    QJsonObject obj;
    for (auto it = m_hashCustomDesc.begin(); it != m_hashCustomDesc.end(); ++it) {
        obj.insert(QString::number(it.key()), it.value());
    }
    QFile file(strPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    }
}

void RegisterTableWidget::setStartAddress(int nAddr)
{
    m_pSpinStart->setValue(nAddr);
}

int RegisterTableWidget::startAddress() const
{
    return m_pSpinStart->value();
}

void RegisterTableWidget::onRegistersChanged(int nAddr, int nCount)
{
    const qint64 nNow = QDateTime::currentMSecsSinceEpoch();
    for (int i = 0; i < nCount; ++i) {
        m_hashChangedTick.insert(nAddr + i, nNow);
    }
    const int nStart = m_pSpinStart->value();
    // 20261024 ZJH 写入区间 [nAddr, nAddr+nCount) 与可视区间 [nStart-1, nStart+rows) 相交才刷新 (32位列会读到下一个字)
    if (nAddr + nCount >= nStart - 1 && nAddr <= nStart + s_nRowCount) {
        // 20261026 ZJH 页签不可见时只记脏标记, 切回来 (showEvent) 再刷新
        if (!isVisible()) {
            m_bDirty = true;
        } else if (!m_pRefreshTimer->isActive()) {
            m_pRefreshTimer->start(100);
        }
    }
}

void RegisterTableWidget::showEvent(QShowEvent* pEvent)
{
    QWidget::showEvent(pEvent);
    // 20261026 ZJH 隐藏期间有写入 → 显示时补一次刷新
    if (m_bDirty) {
        refresh();
    }
}

void RegisterTableWidget::refresh()
{
    m_bDirty = false;
    m_bUpdating = true;  // 屏蔽 itemChanged
    const qint64 nNow = QDateTime::currentMSecsSinceEpoch();
    bool bAnyRecentChange = false;
    const int nStart = m_pSpinStart->value();
    // 20261026 ZJH 一次加锁读出整页 (+1 字给最后一行的 32 位列), 末页越界时少读一个字补 0
    std::vector<uint16_t> vecWords;
    const int nReadCount = std::min(s_nRowCount + 1, RegisterBank::s_nRegisterCount - nStart);
    m_pBank->readWords(nStart, nReadCount, vecWords);
    vecWords.resize(s_nRowCount + 1, 0);
    for (int nRow = 0; nRow < s_nRowCount; ++nRow) {  // 逐行刷新
        const int nAddr = nStart + nRow;
        const uint16_t nLow = vecWords[nRow];
        const uint32_t nRaw32 = static_cast<uint32_t>(nLow) | (static_cast<uint32_t>(vecWords[nRow + 1]) << 16);  // 低字在前
        // 20261026 ZJH 最后一个寄存器没有下一个字, 32 位/浮点列与 RegisterBank 越界读一致显示 0
        const bool bHas32 = nAddr + 1 < RegisterBank::s_nRegisterCount;
        float fValue = 0.0f;
        std::memcpy(&fValue, &nRaw32, sizeof(fValue));
        const QStringList lstText = {
            m_bW ? QStringLiteral("W%1").arg(nAddr, 0, 16).toUpper() : QStringLiteral("D%1").arg(nAddr), QString::number(static_cast<int16_t>(nLow)),
            QStringLiteral("%1").arg(nLow, 4, 16, QChar('0')).toUpper(),
            QString::number(bHas32 ? static_cast<int32_t>(nRaw32) : 0),
            QString::number(bHas32 ? fValue : 0.0f, 'g', 7),
            descriptionFor(nAddr) };
        const bool bNonZero = (nLow != 0 || (bHas32 && nRaw32 != 0));
        const qint64 nElapsed = nNow - m_hashChangedTick.value(nAddr, 0);
        const bool bRecent = (nElapsed >= 0 && nElapsed < 2000);
        if (bRecent) {
            bAnyRecentChange = true;
        }
        for (int nCol = 0; nCol < ColCount; ++nCol) {  // 逐列填写 (复用已有单元格, 减少分配)
            QTableWidgetItem* pItem = m_pTable->item(nRow, nCol);
            if (!pItem) {
                pItem = new QTableWidgetItem();
                // 20261026 ZJH 仅地址列只读; 16位、HEX、32位、浮点与协议说明列均可直接双击或打字编辑
                if (nCol == ColAddr) {
                    pItem->setFlags(pItem->flags() & ~Qt::ItemIsEditable);
                }
                m_pTable->setItem(nRow, nCol, pItem);
            }
            if (pItem->text() != lstText[nCol]) {
                pItem->setText(lstText[nCol]);
            }
            // 20261026 ZJH 2秒内新写入寄存器高亮暖琥珀色, 常规非零寄存器行浅黄底高亮, 说明列深灰蓝字体
            if (nCol == ColDesc) {
                pItem->setForeground(QColor(60, 90, 140));
            }
            if (bRecent) {
                pItem->setBackground(QColor(253, 230, 138));
            } else if (bNonZero) {
                pItem->setBackground(QColor(255, 250, 205));
            } else {
                pItem->setBackground(Qt::transparent);
            }
        }
    }
    m_bUpdating = false;
    if (bAnyRecentChange && !m_pRefreshTimer->isActive()) {
        m_pRefreshTimer->start(400);
    }
}

void RegisterTableWidget::onItemChanged(QTableWidgetItem* pItem)
{
    // 20261024 ZJH 程序填表时忽略
    if (m_bUpdating || !pItem) {
        return;
    }
    const int nAddr = m_pSpinStart->value() + pItem->row();
    bool bOk = false;
    // 20261024 ZJH 按列解析并写入; 输入非法时刷新回原值
    switch (pItem->column()) {
    case ColInt16: {
        const int nValue = pItem->text().toInt(&bOk);
        if (bOk && nValue >= -32768 && nValue <= 65535) {
            m_pBank->setInt16(nAddr, static_cast<int16_t>(nValue));
        }
        break;
    }
    case ColHex: {
        const uint nValue = pItem->text().trimmed().toUInt(&bOk, 16);
        if (bOk && nValue <= 0xFFFFu) {
            m_pBank->setInt16(nAddr, static_cast<int16_t>(static_cast<uint16_t>(nValue)));
        }
        break;
    }
    case ColInt32: {
        const qint64 nValue = pItem->text().toLongLong(&bOk);
        if (bOk && nValue >= INT32_MIN && nValue <= INT32_MAX && nAddr + 1 < RegisterBank::s_nRegisterCount) {
            m_pBank->setInt32(nAddr, static_cast<int32_t>(nValue));
        }
        break;
    }
    case ColFloat: {
        const float fValue = pItem->text().toFloat(&bOk);
        if (bOk && nAddr + 1 < RegisterBank::s_nRegisterCount) {
            m_pBank->setFloat(nAddr, fValue);
        }
        break;
    }
    case ColDesc: {
        m_hashCustomDesc.insert(descKey(nAddr), pItem->text().trimmed());
        saveCustomDescriptions();
        return;  // 备注编辑无需触发数值还原刷新
    }
    default:
        break;
    }
    m_pRefreshTimer->start();  // 无论成功与否都刷新, 非法输入被还原
}

void RegisterTableWidget::onExportSnapshot()
{
    const QString strDefault = QCoreApplication::applicationDirPath() + QStringLiteral("/logs/寄存器快照_%1.json")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    QDir().mkpath(QFileInfo(strDefault).absolutePath());
    const QString strPath = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出寄存器快照"), strDefault, QStringLiteral("JSON 文件 (*.json)"));
    if (strPath.isEmpty()) {
        return;
    }
    std::vector<uint16_t> vecAll;
    m_pBank->readWords(0, RegisterBank::s_nRegisterCount, vecAll);
    QJsonObject objWords;
    for (int i = 0; i < static_cast<int>(vecAll.size()); ++i) {
        if (vecAll[i] != 0) {
            objWords.insert(QString::number(i), static_cast<int>(static_cast<int16_t>(vecAll[i])));
        }
    }
    QJsonObject objNotes;
    for (auto it = m_hashCustomDesc.begin(); it != m_hashCustomDesc.end(); ++it) {
        objNotes.insert(QString::number(it.key()), it.value());
    }
    QJsonObject root;
    root.insert(QStringLiteral("timestamp"), QDateTime::currentDateTime().toString(Qt::ISODate));
    root.insert(QStringLiteral("words"), objWords);
    root.insert(QStringLiteral("notes"), objNotes);
    QFile file(strPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    }
}

void RegisterTableWidget::onImportSnapshot()
{
    const QString strPath = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入寄存器快照"), QCoreApplication::applicationDirPath() + QStringLiteral("/logs"),
        QStringLiteral("JSON 文件 (*.json)"));
    if (strPath.isEmpty()) {
        return;
    }
    QFile file(strPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject objWords = root.value(QStringLiteral("words")).toObject();
    m_pBank->clear();
    for (auto it = objWords.begin(); it != objWords.end(); ++it) {
        bool bOk = false;
        const int nAddr = it.key().toInt(&bOk);
        if (bOk && nAddr >= 0 && nAddr < RegisterBank::s_nRegisterCount) {
            m_pBank->setInt16(nAddr, static_cast<int16_t>(it.value().toInt()));
        }
    }
    const QJsonObject objNotes = root.value(QStringLiteral("notes")).toObject();
    for (auto it = objNotes.begin(); it != objNotes.end(); ++it) {
        bool bOk = false;
        const int nAddr = it.key().toInt(&bOk);
        if (bOk && nAddr >= 0 && nAddr < RegisterBank::s_nRegisterCount) {
            m_hashCustomDesc.insert(nAddr, it.value().toString());
        }
    }
    saveCustomDescriptions();
    refresh();
}
