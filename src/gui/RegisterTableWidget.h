// 20261024 ZJH RegisterTableWidget —— 寄存器监视/编辑表
// 每行一个 D 寄存器: 地址 | 16位十进制 | 十六进制 | 32位(本字+下一字, 低字在前) | 浮点(同 32 位)
// 20261209 ZJH 区域可切到链接寄存器 W (三菱板卡仿真用, 地址十六进制; W 区 = RegisterBank::linkW)
// 16位/32位/浮点列可双击编辑; 寄存器变化时合并刷新 (100ms 节流, 避免高频通信卡界面)
#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QWidget>

class RegisterBank;
class QComboBox;
class QSpinBox;
class QTableWidget;
class QTableWidgetItem;
class QTimer;

class RegisterTableWidget : public QWidget
{
    Q_OBJECT
public:
    static constexpr int s_nRowCount = 100;  // 一页显示行数

    explicit RegisterTableWidget(RegisterBank* pBank, QWidget* pParent = nullptr);

    void setStartAddress(int nAddr);
    int startAddress() const;

protected:
    void showEvent(QShowEvent* pEvent) override;  // 20261026 ZJH 切回本页签时补刷新

private slots:
    void onRegistersChanged(int nAddr, int nCount);  // 寄存器被写 → 若在可视范围内标记刷新
    void refresh();                                  // 重新读取并显示
    void onItemChanged(QTableWidgetItem* pItem);     // 用户编辑单元格
    void onExportSnapshot();                         // 20261106 ZJH 导出非零寄存器与备注快照 JSON
    void onImportSnapshot();                         // 20261106 ZJH 导入寄存器与备注快照 JSON

private:
    QString descriptionFor(int nAddr) const;         // 20261026 ZJH 取某地址的协议说明 (用户自定义优先)
    void setArea(bool bW);                           // 20261209 ZJH 切 D / W 区
    int descKey(int nAddr) const { return m_bW ? s_nWKeyBase + nAddr : nAddr; }  // 20261209 ZJH 备注键 (W 区加基数, 与 D 区分开)
    void loadCustomDescriptions();                   // 从 config/register_notes.json 加载用户备注
    void saveCustomDescriptions() const;             // 保存用户备注到 config/register_notes.json

    static constexpr int s_nWKeyBase = 0x100000;  // 20261209 ZJH W 区备注键基数

    RegisterBank* m_pBank = nullptr;     // 当前显示的寄存器区 (不持有; D 区或 W 区)
    RegisterBank* m_pBankD = nullptr;    // 20261209 ZJH D 区 (快照 / 快捷触发只对 D 区)
    bool m_bW = false;                   // 20261209 ZJH 当前显示 W 区
    QComboBox* m_pComboArea = nullptr;   // 20261209 ZJH 区域 D / W
    QList<QWidget*> m_lstDOnly;          // 20261209 ZJH 只在 D 区显示的按钮
    QList<QWidget*> m_lstWOnly;          // 20261209 ZJH 只在 W 区显示的按钮
    QSpinBox* m_pSpinStart = nullptr;    // 起始地址
    QTableWidget* m_pTable = nullptr;    // 表格
    QTimer* m_pRefreshTimer = nullptr;   // 节流定时器
    QHash<int, QString> m_hashCustomDesc;// 20261026 ZJH 用户自定义协议说明备注 (地址 → 备注文本)
    QHash<int, qint64> m_hashChangedTick;// 20261106 ZJH 最近被改写的寄存器时间戳 (地址 → ms, 2秒内高亮显示)
    bool m_bUpdating = false;            // 程序填表中, 忽略 itemChanged
    bool m_bDirty = false;               // 20261026 ZJH 不可见期间寄存器有变化, 待显示时刷新
};
