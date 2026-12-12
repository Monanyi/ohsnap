#include "settings/SettingsDialog.h"

#include "Appearance.h"
#include "GlobalHotkey.h"
#include "settings/Autostart.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QKeySequence storedHotkey()
{
    return QKeySequence::fromString(Settings::instance().get(Setting::CaptureHotkey).toString(),
                                    QKeySequence::PortableText);
}

// A wrapping label only grows to the row's width when its policy says it may.
QLabel *wrappingLabel(const QString &text = QString())
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return label;
}

QLabel *noteLabel(const QString &text)
{
    auto *label = wrappingLabel(text);
    label->setObjectName(QStringLiteral("note"));
    return label;
}

QFormLayout *pageForm(QWidget *page, const QString &title, const QString &subtitle)
{
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(26, 24, 26, 12);
    layout->setSpacing(6);
    auto *heading = new QLabel(title);
    heading->setObjectName(QStringLiteral("heading"));
    layout->addWidget(heading);
    layout->addWidget(noteLabel(subtitle));
    layout->addSpacing(14);
    auto *card = new QFrame;
    card->setObjectName(QStringLiteral("card"));
    layout->addWidget(card);
    layout->addStretch();

    auto *form = new QFormLayout(card);
    form->setContentsMargins(20, 20, 20, 20);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setHorizontalSpacing(18);
    form->setVerticalSpacing(16);
    return form;
}

// Retain the native checkbox's focus, keyboard and accessibility behavior.
class Switch : public QCheckBox
{
public:
    explicit Switch(const QString &text) : QCheckBox(text)
    {
        setCursor(Qt::PointingHandCursor);
        setMinimumHeight(28);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override { return {fontMetrics().horizontalAdvance(text()) + 58, 28}; }

protected:
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled())
            p.setOpacity(0.55);
        p.setPen(QColor("#242a40"));
        p.drawText(rect().adjusted(0, 0, -48, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
        const QRectF track(width() - 40, height() / 2 - 10, 36, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(isChecked() ? QColor("#5362e8") : QColor("#abb3c5"));
        p.drawRoundedRect(track, 10, 10);
        p.setBrush(Qt::white);
        p.drawEllipse(track.center() + QPointF(isChecked() ? 8 : -8, 0), 7, 7);
        if (hasFocus() || underMouse()) {
            p.setPen(QPen(QColor("#abb5ff"), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(track.adjusted(-3, -3, 3, 3), 13, 13);
        }
    }
};

} // namespace

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("ohsnap 设置"));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(750, 470);
    setStyleSheet(QStringLiteral(R"(
        QDialog { background: #f5f7fc; }
        QWidget { font: 14px "Microsoft YaHei UI"; color: #232a41; }
        #sidebar { background: #ffffff; border-right: 1px solid #e3e7f2; }
        #brand { font: bold 21px "Segoe UI"; color: #202743; }
        #heading { font-size: 23px; font-weight: bold; }
        #note { color: #66718a; font-size: 13px; }
        #card { background: white; border: 1px solid #dfe4f0; border-radius: 12px; }
        QListWidget { background: transparent; border: none; outline: 0; }
        QListWidget::item { height: 44px; padding: 0 12px; border-radius: 8px; margin-bottom: 5px; }
        QListWidget::item:hover { background: #f4f6ff; }
        QListWidget::item:selected { background: #e9edff; color: #3947c2; }
        QPushButton, QLineEdit, QSpinBox {
            border: 1px solid #d9dfed; border-radius: 7px; background: #fff; min-height: 32px;
            padding: 0 10px; selection-background-color: #5262e8; selection-color: white;
        }
        QLineEdit:read-only { background: #f7f8fc; }
        QPushButton:hover { background: #f2f4ff; border-color: #a0affc; }
        QPushButton:pressed { background: #e4e9ff; }
        QPushButton:disabled { color: #9ba4b9; background: #f9faff; }
        QPushButton:focus, QLineEdit:focus, QSpinBox:focus { border-color: #6574e8; }
        QPushButton#primary { background: #4e5cdb; color: white; border-color: #4e5cdb; padding: 0 22px; }
        QPushButton#primary:hover { background: #3948c9; }
        QSlider::groove:horizontal { height: 5px; background: #e4e9f5; border-radius: 2px; }
        QSlider::sub-page:horizontal { background: #6371ec; border-radius: 2px; }
        QSlider::handle:horizontal { width: 14px; margin: -6px 0; background: #fff;
            border: 2px solid #5362e8; border-radius: 8px; }
    )"));

    auto *sidebar = new QFrame;
    sidebar->setObjectName(QStringLiteral("sidebar"));
    sidebar->setFixedWidth(174);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(14, 26, 14, 18);
    auto *brand = new QHBoxLayout;
    brand->setSpacing(9);
    brand->addSpacing(7);
    auto *logo = new QLabel;
    logo->setPixmap(Appearance::logo().pixmap(33, 33));
    brand->addWidget(logo);
    auto *wordmark = new QLabel(QStringLiteral("ohsnap"));
    wordmark->setObjectName(QStringLiteral("brand"));
    brand->addWidget(wordmark, 1);
    side->addLayout(brand);
    side->addSpacing(24);
    auto *navigation = new QListWidget;
    using Appearance::Symbol;
    const auto addPage = [&](Symbol symbol, const QString &text) {
        new QListWidgetItem(Appearance::icon(symbol), text, navigation);
    };
    addPage(Symbol::General, tr("常规"));
    addPage(Symbol::Hotkey, tr("快捷键"));
    addPage(Symbol::Capture, tr("截图"));
    addPage(Symbol::Pin, tr("贴图"));
    navigation->setIconSize(QSize(19, 19));
    navigation->setCurrentRow(0);
    navigation->setCursor(Qt::PointingHandCursor);
    navigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    side->addWidget(navigation, 1);

    auto *pages = new QStackedWidget;
    pages->addWidget(createGeneralPage());
    pages->addWidget(createHotkeyPage());
    pages->addWidget(createCapturePage());
    pages->addWidget(createPinPage());
    connect(navigation, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);

    auto *resetButton = new QPushButton(Appearance::icon(Symbol::Reset), tr("恢复默认设置"));
    connect(resetButton, &QPushButton::clicked, this, &SettingsDialog::resetAll);
    side->addWidget(resetButton);
    auto *closeButton = new QPushButton(tr("关闭"));
    closeButton->setObjectName(QStringLiteral("primary"));
    connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(28, 0, 26, 18);
    buttons->addWidget(noteLabel(tr("更改会自动保存")));
    buttons->addWidget(closeButton);
    auto *content = new QVBoxLayout;
    content->addWidget(pages, 1);
    content->addLayout(buttons);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(sidebar);
    layout->addLayout(content, 1);
    for (auto *button : findChildren<QPushButton *>()) {
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
    }

    connect(&Settings::instance(), &Settings::changed, this, &SettingsDialog::reload);
    m_focusConnection = connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        const bool recording = now && (now == m_hotkeyEdit || m_hotkeyEdit->isAncestorOf(now));
        emit hotkeyRecording(recording);
    });
    reload();
}

SettingsDialog::~SettingsDialog()
{
    // ~QWidget moves the focus while it deletes the children, m_hotkeyEdit among them.
    disconnect(m_focusConnection);
    emit hotkeyRecording(false);
}

QWidget *SettingsDialog::createGeneralPage()
{
    auto *page = new QWidget;
    auto *form = pageForm(page, tr("常规"), tr("管理启动方式和截图文件的保存位置。"));
    Settings &settings = Settings::instance();

    auto *autostart = new Switch(tr("登录 Windows 时自动启动"));
    form->addRow(autostart);
    if (Autostart::isAvailable()) {
        connect(autostart, &QCheckBox::toggled, this, [this, autostart](bool enabled) {
            if (!Autostart::setEnabled(enabled)) {
                QMessageBox::warning(this, windowTitle(), tr("无法修改开机启动设置。"));
                const QSignalBlocker blocker(autostart);
                autostart->setChecked(Autostart::isEnabled());
            }
        });
        m_reloaders.push_back([autostart] {
            const QSignalBlocker blocker(autostart);
            autostart->setChecked(Autostart::isEnabled());
        });
    } else {
        autostart->setEnabled(false);
        form->addRow(noteLabel(tr("开发版不支持开机启动，请从 dist 文件夹运行 ohsnap。")));
    }

    auto *dirEdit = new QLineEdit;
    dirEdit->setReadOnly(true);
    auto *browse = new QPushButton(Appearance::icon(Appearance::Symbol::Folder), tr("浏览"));
    browse->setAutoDefault(false);
    auto *resetDir = new QPushButton(tr("恢复默认"));
    resetDir->setAutoDefault(false);
    resetDir->setToolTip(tr("使用 Windows 的“图片”文件夹"));
    auto *dirRow = new QHBoxLayout;
    dirRow->setSpacing(8);
    dirRow->addWidget(dirEdit, 1);
    dirRow->addWidget(browse);
    dirRow->addWidget(resetDir);
    form->addRow(tr("保存位置"), dirRow);
    connect(browse, &QPushButton::clicked, this, [this, &settings] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("选择截图保存位置"), settings.saveDir());
        if (!dir.isEmpty())
            settings.set(Setting::SaveDir, QDir::cleanPath(dir));
    });
    connect(resetDir, &QPushButton::clicked, this, [&settings] { settings.set(Setting::SaveDir, QString()); });
    m_reloaders.push_back([dirEdit, resetDir, &settings] {
        dirEdit->setText(QDir::toNativeSeparators(settings.saveDir()));
        dirEdit->setToolTip(dirEdit->text());
        dirEdit->setCursorPosition(0);
        resetDir->setEnabled(!settings.get(Setting::SaveDir).toString().isEmpty());
    });
    addCheckBox(form, tr("记住上次保存的文件夹"), Setting::RememberSaveDir);

    auto *fileLabel = new QLineEdit(QDir::toNativeSeparators(settings.filePath()));
    fileLabel->setReadOnly(true);
    fileLabel->setCursorPosition(0);
    fileLabel->setToolTip(fileLabel->text());
    auto *openFolder = new QPushButton(tr("打开文件夹"));
    openFolder->setAutoDefault(false);
    connect(openFolder, &QPushButton::clicked, this, [&settings] {
        QProcess::startDetached(QStringLiteral("explorer.exe"),
                                {QStringLiteral("/select,"), QDir::toNativeSeparators(settings.filePath())});
    });
    auto *fileRow = new QHBoxLayout;
    fileRow->setSpacing(8);
    fileRow->addWidget(fileLabel, 1);
    fileRow->addWidget(openFolder);
    form->addRow(tr("配置文件"), fileRow);

    return page;
}

QWidget *SettingsDialog::createHotkeyPage()
{
    auto *page = new QWidget;
    auto *form = pageForm(page, tr("快捷键"), tr("点击输入框，按下一个组合键即可更改全局截图快捷键。"));

    m_hotkeyEdit = new QKeySequenceEdit;
    m_hotkeyEdit->setMaximumSequenceLength(1);
    auto *clear = new QPushButton(tr("清除"));
    auto *defaultButton = new QPushButton(tr("恢复默认"));
    defaultButton->setAutoDefault(false);
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    row->addWidget(m_hotkeyEdit, 1);
    row->addWidget(clear);
    row->addWidget(defaultButton);
    form->addRow(tr("截图"), row);

    m_hotkeyStatus = wrappingLabel();
    form->addRow(QString(), m_hotkeyStatus);
    form->addRow(noteLabel(tr("可单独使用 F1 等功能键。字母和数字需要配合 Ctrl、Alt 或 Shift。")));
    form->addRow(tr("选区操作"), noteLabel(tr("Ctrl+L  滚动截图       Ctrl+T  贴图\nCtrl+S  保存              Enter  复制")));

    // QKeySequenceEdit temporarily clears its value on the first modifier.
    // An incomplete chord must never disable the user's existing shortcut.
    connect(m_hotkeyEdit, &QKeySequenceEdit::editingFinished, this, [this] {
        if (m_hotkeyEdit->keySequence().isEmpty()) {
            const QSignalBlocker blocker(m_hotkeyEdit);
            m_hotkeyEdit->setKeySequence(storedHotkey());
        } else {
            applyRecordedHotkey();
        }
        QTimer::singleShot(0, m_hotkeyEdit, &QWidget::clearFocus);
    });
    connect(clear, &QPushButton::clicked, this, [this] {
        m_hotkeyEdit->clear();
        applyRecordedHotkey();
    });
    connect(defaultButton, &QPushButton::clicked, this, [this] {
        m_hotkeyEdit->setKeySequence(QKeySequence(Qt::Key_F1));
        applyRecordedHotkey();
    });
    m_reloaders.push_back([this] {
        const QSignalBlocker blocker(m_hotkeyEdit);
        m_hotkeyEdit->setKeySequence(storedHotkey());
    });

    return page;
}

QWidget *SettingsDialog::createCapturePage()
{
    auto *page = new QWidget;
    auto *form = pageForm(page, tr("截图"), tr("调整框选时的显示效果，下次截图时生效。"));
    addCheckBox(form, tr("框选时显示放大镜"), Setting::ShowMagnifier);
    addPercentBox(form, tr("遮罩深浅"), Setting::MaskOpacity, 0, 90)
        ->setToolTip(tr("选区以外的屏幕变暗的程度，0% 为不变暗"));
    form->addRow(tr("精细调整"), noteLabel(tr("方向键移动 1 像素，按住 Shift 每次移动 10 像素。")));
    form->addRow(tr("滚动截图"), noteLabel(tr("框选后按 Ctrl+L。未接上时，滚回预览位置再慢慢滚动。")));
    return page;
}

QWidget *SettingsDialog::createPinPage()
{
    auto *page = new QWidget;
    auto *form = pageForm(page, tr("贴图"), tr("滚轮缩放贴图，按住 Ctrl 滚动调节透明度。"));
    addPercentBox(form, tr("滚轮缩放步长"), Setting::PinZoomStep, 1, 50);
    addPercentBox(form, tr("透明度步长"), Setting::PinOpacityStep, 1, 50);
    addPercentBox(form, tr("最低不透明度"), Setting::PinMinOpacity, 5, 90)
        ->setToolTip(tr("贴图最透明能到多少，太低会找不到它"));
    addCheckBox(form, tr("双击关闭贴图"), Setting::PinCloseOnDoubleClick);
    return page;
}

QCheckBox *SettingsDialog::addCheckBox(QFormLayout *form, const QString &text, Setting setting)
{
    auto *box = new Switch(text);
    form->addRow(box);
    connect(box, &QCheckBox::toggled, this, [setting](bool checked) { Settings::instance().set(setting, checked); });
    m_reloaders.push_back([box, setting] {
        const QSignalBlocker blocker(box);
        box->setChecked(Settings::instance().get(setting).toBool());
    });
    return box;
}

QSpinBox *SettingsDialog::addPercentBox(QFormLayout *form, const QString &label, Setting setting, int minimum,
                                        int maximum)
{
    auto *box = new QSpinBox;
    box->setRange(minimum, maximum);
    box->setSuffix(QStringLiteral("%"));
    box->setFixedWidth(76);
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);
    box->setAlignment(Qt::AlignCenter);
    box->setKeyboardTracking(false);
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setMinimumHeight(24);
    slider->setTracking(false);
    slider->setRange(minimum, maximum);
    slider->setAccessibleName(label);
    box->setAccessibleName(label);
    auto *row = new QHBoxLayout;
    row->setSpacing(16);
    row->addWidget(slider, 1);
    row->addWidget(box);
    form->addRow(label, row);
    connect(slider, &QSlider::valueChanged, box, &QSpinBox::setValue);
    connect(box, &QSpinBox::valueChanged, slider, &QSlider::setValue);
    connect(box, &QSpinBox::valueChanged, this, [setting](int value) { Settings::instance().set(setting, value); });
    m_reloaders.push_back([box, slider, setting] {
        const QSignalBlocker blocker(box);
        box->setValue(Settings::instance().get(setting).toInt());
        slider->setValue(box->value());
    });
    return box;
}

void SettingsDialog::applyRecordedHotkey()
{
    Settings &settings = Settings::instance();
    const QKeySequence recorded = m_hotkeyEdit->keySequence();
    const QString text = recorded.toString(QKeySequence::NativeText);
    const auto revert = [this] {
        const QSignalBlocker blocker(m_hotkeyEdit);
        m_hotkeyEdit->setKeySequence(storedHotkey());
    };

    if (recorded.isEmpty()) {
        settings.set(Setting::CaptureHotkey, QString());
        showHotkeyStatus(tr("已清除快捷键，只能点击托盘图标截图"), Status::Neutral);
        return;
    }
    if (recorded == storedHotkey()) {
        // Leaving the editor finishes editing again; keep what the last change said.
        if (m_hotkeyStatus->text().isEmpty())
            showHotkeyStatus(tr("正在使用 %1").arg(text), Status::Ok);
        return;
    }
    QString error;
    const auto key = GlobalHotkey::fromKeySequence(recorded, &error);
    if (!key) {
        revert();
        showHotkeyStatus(error, Status::Error);
        return;
    }
    if (!GlobalHotkey::isAvailable(*key)) {
        revert();
        showHotkeyStatus(tr("%1 已被其他程序或系统占用，请换一个").arg(text), Status::Error);
        return;
    }
    settings.set(Setting::CaptureHotkey, recorded.toString(QKeySequence::PortableText));
    showHotkeyStatus(tr("已改为 %1").arg(text), Status::Ok);
}

void SettingsDialog::showHotkeyStatus(const QString &text, Status status)
{
    const char *color = status == Status::Ok ? "#2e7d32" : status == Status::Error ? "#c62828" : "#666";
    m_hotkeyStatus->setStyleSheet(QStringLiteral("color: %1;").arg(QLatin1String(color)));
    m_hotkeyStatus->setText(text);
}

void SettingsDialog::resetAll()
{
    const auto answer = QMessageBox::question(this, windowTitle(),
                                              tr("把所有设置恢复为默认值吗？开机启动不受影响。"));
    if (answer != QMessageBox::Yes)
        return;
    Settings::instance().resetToDefaults();
    showHotkeyStatus(tr("已恢复默认设置"), Status::Neutral);
}

void SettingsDialog::reload()
{
    for (const auto &reloadControl : m_reloaders)
        reloadControl();
}
