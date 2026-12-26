// 20261226 S7 / Modbus RTU 通信参数对话框: 只显示所选协议用得到的项
#pragma once

#include "comm/CommOptions.h"
#include "comm/ProtocolFactory.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QSpinBox;

class CommOptionsDialog : public QDialog
{
    Q_OBJECT
public:
    CommOptionsDialog(ProtocolType eType, const CommOptions& opt, QWidget* pParent = nullptr);
    CommOptions options() const;  // 界面上的参数 (没显示的项保持传入值)

private:
    CommOptions m_opt;  // 传入的原值
    // 串口 (仅 RTU)
    QComboBox* m_pComboPort = nullptr;
    QComboBox* m_pComboBaud = nullptr;
    QComboBox* m_pComboParity = nullptr;
    QComboBox* m_pComboStop = nullptr;
    QSpinBox* m_pSpinStation = nullptr;
    // S7
    QSpinBox* m_pSpinRack = nullptr;
    QSpinBox* m_pSpinSlot = nullptr;
    QSpinBox* m_pSpinDb = nullptr;
    QCheckBox* m_pChkHighWord = nullptr;
    // 读回
    QSpinBox* m_pSpinStart = nullptr;
    QSpinBox* m_pSpinCount = nullptr;
    QSpinBox* m_pSpinInterval = nullptr;
};
