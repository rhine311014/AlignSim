// 20261226 S7 / Modbus RTU 通信参数对话框实现
#include "gui/CommOptionsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QIntValidator>
#include <QPushButton>
#include <QSerialPortInfo>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>

namespace {
QSpinBox* makeSpin(int nMin, int nMax, int nValue, QWidget* pParent)
{
    auto* pSpin = new QSpinBox(pParent);
    pSpin->setRange(nMin, nMax);
    pSpin->setValue(nValue);
    return pSpin;
}
}  // namespace

CommOptionsDialog::CommOptionsDialog(ProtocolType eType, const CommOptions& opt, QWidget* pParent)
    : QDialog(pParent)
    , m_opt(opt)
{
    const bool bRtu = (eType == ProtocolType::ModbusRtu);
    setWindowTitle(bRtu ? QStringLiteral("Modbus RTU 参数") : QStringLiteral("西门子 S7 参数"));
    auto* pMain = new QVBoxLayout(this);

    if (bRtu) {
        auto* pGroup = new QGroupBox(QStringLiteral("串口"), this);
        auto* pForm = new QFormLayout(pGroup);
        m_pComboPort = new QComboBox(pGroup);
        m_pComboPort->setEditable(true);  // 虚拟串口有时枚举不到, 允许手填
        for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
            m_pComboPort->addItem(info.portName());
            m_pComboPort->setItemData(m_pComboPort->count() - 1, info.description(), Qt::ToolTipRole);
        }
        m_pComboPort->setCurrentText(opt.serial.strPort);
        m_pComboBaud = new QComboBox(pGroup);
        m_pComboBaud->setEditable(true);
        m_pComboBaud->setValidator(new QIntValidator(300, 4000000, m_pComboBaud));
        m_pComboBaud->addItems({ "4800", "9600", "19200", "38400", "57600", "115200" });
        m_pComboBaud->setCurrentText(QString::number(opt.serial.nBaud));
        m_pComboParity = new QComboBox(pGroup);
        m_pComboParity->addItem(QStringLiteral("无 (N)"), QStringLiteral("N"));
        m_pComboParity->addItem(QStringLiteral("偶 (E)"), QStringLiteral("E"));
        m_pComboParity->addItem(QStringLiteral("奇 (O)"), QStringLiteral("O"));
        m_pComboParity->setCurrentIndex(std::max(0, m_pComboParity->findData(QString(opt.serial.chParity))));
        m_pComboStop = new QComboBox(pGroup);
        m_pComboStop->addItems({ "1", "2" });
        m_pComboStop->setCurrentIndex(opt.serial.nStopBits == 2 ? 1 : 0);
        m_pSpinStation = makeSpin(1, 247, opt.serial.nStation, pGroup);
        m_pSpinStation->setToolTip(QStringLiteral("服务端 (从站): 本机站号; 客户端 (主站): 对方站号"));
        pForm->addRow(QStringLiteral("串口"), m_pComboPort);
        pForm->addRow(QStringLiteral("波特率"), m_pComboBaud);
        pForm->addRow(QStringLiteral("校验"), m_pComboParity);
        pForm->addRow(QStringLiteral("停止位"), m_pComboStop);
        pForm->addRow(QStringLiteral("站号"), m_pSpinStation);
        pMain->addWidget(pGroup);
    } else {
        auto* pGroup = new QGroupBox(QStringLiteral("西门子 S7"), this);
        auto* pForm = new QFormLayout(pGroup);
        m_pSpinRack = makeSpin(0, 7, opt.s7.nRack, pGroup);
        m_pSpinSlot = makeSpin(0, 31, opt.s7.nSlot, pGroup);
        m_pSpinSlot->setToolTip(QStringLiteral("S7-1200 / 1500 填 1, S7-300 填 2"));
        m_pSpinDb = makeSpin(1, 65535, opt.s7.nDb, pGroup);
        m_pSpinDb->setToolTip(QStringLiteral("主动连接时读写的 DB; 被动时对方用哪个 DB 号都可以"));
        m_pChkHighWord = new QCheckBox(QStringLiteral("双字高字在前 (对方按 DInt / Real 读 DBD)"), pGroup);
        m_pChkHighWord->setChecked(opt.s7.bHighWordFirst);
        m_pChkHighWord->setToolTip(QStringLiteral("关: DBW200 = D100, 双字低字在前 (枢视的规定)\n"
                                                  "开: DBD200 = D100/D101 组成的双字, 西门子原生顺序; 此时 DBW200 = D101, DBW202 = D100"));
        pForm->addRow(QStringLiteral("机架 (主动连接)"), m_pSpinRack);
        pForm->addRow(QStringLiteral("槽 (主动连接)"), m_pSpinSlot);
        pForm->addRow(QStringLiteral("DB 号 (主动连接)"), m_pSpinDb);
        pForm->addRow(m_pChkHighWord);
        pMain->addWidget(pGroup);
    }

    auto* pGroupRead = new QGroupBox(QStringLiteral("读回对方寄存器 (主动连接)"), this);
    auto* pFormRead = new QFormLayout(pGroupRead);
    m_pSpinStart = makeSpin(0, 65535, opt.readBack.nStart, pGroupRead);
    m_pSpinStart->setPrefix(QStringLiteral("D"));
    m_pSpinCount = makeSpin(1, 65536, opt.readBack.nCount, pGroupRead);
    m_pSpinInterval = makeSpin(0, 60000, opt.readBack.nIntervalMs, pGroupRead);
    m_pSpinInterval->setSuffix(QStringLiteral(" ms"));
    m_pSpinInterval->setSpecialValueText(QStringLiteral("不读回"));
    pFormRead->addRow(QStringLiteral("起始"), m_pSpinStart);
    pFormRead->addRow(QStringLiteral("字数"), m_pSpinCount);
    pFormRead->addRow(QStringLiteral("间隔"), m_pSpinInterval);
    pMain->addWidget(pGroupRead);

    auto* pButtons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    pButtons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    pButtons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    connect(pButtons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(pButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    pMain->addWidget(pButtons);
}

CommOptions CommOptionsDialog::options() const
{
    CommOptions opt = m_opt;
    if (m_pComboPort) {
        opt.serial.strPort = m_pComboPort->currentText().trimmed().toUpper();
        const int nBaud = m_pComboBaud->currentText().toInt();
        opt.serial.nBaud = nBaud >= 300 ? nBaud : m_opt.serial.nBaud;
        opt.serial.chParity = m_pComboParity->currentData().toString().at(0);
        opt.serial.nStopBits = m_pComboStop->currentIndex() + 1;
        opt.serial.nStation = m_pSpinStation->value();
    } else {
        opt.s7.nRack = m_pSpinRack->value();
        opt.s7.nSlot = m_pSpinSlot->value();
        opt.s7.nDb = m_pSpinDb->value();
        opt.s7.bHighWordFirst = m_pChkHighWord->isChecked();
    }
    opt.readBack.nStart = m_pSpinStart->value();
    opt.readBack.nCount = std::min(m_pSpinCount->value(), 65536 - opt.readBack.nStart);
    opt.readBack.nIntervalMs = m_pSpinInterval->value();
    return opt;
}
