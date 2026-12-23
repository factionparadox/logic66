/*
 * The Mondas look for Qt programs, 5 and 6: a style that Qt finds by its name. It
 * is Qt's own Fusion underneath, in one colour and with everything squared off.
 *
 * It is found through QT_PLUGIN_PATH and asked for with QT_STYLE_OVERRIDE, which
 * the compositor sets, so nothing is written to anyone's own settings.
 */
#include <QApplication>
#include <QPalette>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStylePlugin>

static const char *sheet = R"(
* { font-family: "Mondas Anchor"; font-size: 18px; }
QMainWindow, QDialog { background: #0e2350; }
QPushButton, QToolButton, QComboBox {
  background: #0e2350; color: #a0ceff; border: 1px solid #5c86cc; padding: 2px 10px; min-height: 22px;
}
QToolButton { border-color: transparent; padding: 3px; }
QPushButton:hover, QToolButton:hover, QComboBox:hover { background: #142d64; border-color: #a0ceff; }
QPushButton:pressed, QPushButton:checked, QToolButton:pressed, QToolButton:checked { background: #a0ceff; color: #0e2350; }
QPushButton:default { border: 2px solid #a0ceff; }
QPushButton:disabled, QComboBox:disabled { color: #5c86cc; border-color: #2f56a8; }
QToolButton:disabled { color: #5c86cc; border-color: transparent; }
QLineEdit, QAbstractSpinBox, QTextEdit, QPlainTextEdit {
  background: #0e2350; color: #a0ceff; border: 1px solid #5c86cc; selection-background-color: #a0ceff;
  selection-color: #0e2350;
}
QLineEdit:focus, QAbstractSpinBox:focus { border-color: #a0ceff; }
QMenuBar { background: #0e2350; border-bottom: 1px solid #2f56a8; }
QMenuBar::item { padding: 2px 10px; background: transparent; }
QMenuBar::item:selected, QMenu::item:selected { background: #a0ceff; color: #0e2350; }
QMenu { background: #0e2350; border: 2px solid #a0ceff; }
QMenu::item { padding: 2px 24px; }
QMenu::item:disabled { color: #5c86cc; }
QMenu::separator { height: 1px; background: #2f56a8; margin: 3px 0; }
QToolBar { background: #0e2350; border: none; border-bottom: 1px solid #2f56a8; }
QStatusBar { background: #0e2350; border-top: 1px solid #2f56a8; }
QTabWidget::pane { border: 1px solid #2f56a8; }
QTabBar::tab { background: #0e2350; color: #5c86cc; padding: 2px 12px; border: 1px solid transparent; }
QTabBar::tab:selected { color: #a0ceff; border-color: #2f56a8; border-bottom: 3px solid #a0ceff; }
QHeaderView::section { background: #0e2350; color: #5c86cc; border: none; border-bottom: 2px solid #5c86cc; padding: 2px 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 8px; height: 8px; border: 1px solid #5c86cc; padding: 3px; }
QCheckBox::indicator:checked, QRadioButton::indicator:checked { border-color: #a0ceff; background-color: #a0ceff; background-clip: content; }
QGroupBox { border: 1px solid #2f56a8; margin-top: 12px; padding-top: 8px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; }
QProgressBar { border: 1px solid #5c86cc; padding: 2px; text-align: center; }
QProgressBar::chunk { background: #a0ceff; }
QScrollBar { background: #0e2350; border: none; }
QScrollBar:vertical { width: 12px; }
QScrollBar:horizontal { height: 12px; }
QScrollBar::handle { background: #2f56a8; margin: 2px; min-height: 24px; min-width: 24px; }
QScrollBar::handle:hover { background: #a0ceff; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QToolTip { background: #0e2350; color: #a0ceff; border: 1px solid #a0ceff; }
)";

class Mondas : public QProxyStyle {
public:
    Mondas() : QProxyStyle(QStyleFactory::create("Fusion")) {}

    QPalette standardPalette() const override
    {
        const QColor ground(0x0e2350), raised(0x142d64), line(0x2f56a8), dim(0x5c86cc), bright(0xa0ceff);
        QPalette p(bright, ground, raised, line, line, bright, bright, ground, ground);
        p.setColor(QPalette::Highlight, bright);
        p.setColor(QPalette::HighlightedText, ground);
        p.setColor(QPalette::Link, bright);
        p.setColor(QPalette::LinkVisited, dim);
        p.setColor(QPalette::AlternateBase, raised);
        p.setColor(QPalette::ToolTipBase, ground);
        p.setColor(QPalette::ToolTipText, bright);
        for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
            p.setColor(QPalette::Disabled, role, dim);
        return p;
    }

    using QProxyStyle::polish;
    void polish(QPalette &p) override { p = standardPalette(); }
    void polish(QApplication *app) override
    {
        QProxyStyle::polish(app);
        app->setPalette(standardPalette());
        if (app->styleSheet().isEmpty())        /* a program's own comes first */
            app->setStyleSheet(sheet);
    }
};

class MondasPlugin : public QStylePlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QStyleFactoryInterface" FILE "mondas.json")
public:
    QStyle *create(const QString &) override { return new Mondas; }
};

#include "mondas.moc"
