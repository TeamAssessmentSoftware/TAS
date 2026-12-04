#include "Theme.h"

#include <QMenu>
#include <QProxyStyle>

#include <array>
#include <utility>

namespace sa::app::theme {

namespace {

class AppStyle : public QProxyStyle {
public:
    int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override {
        if (metric == PM_SmallIconSize && qobject_cast<const QMenu*>(widget) != nullptr &&
            widget->objectName() == QLatin1String("MainMenu")) {
            return kIconMenu;
        }
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
};

}  // namespace

QStyle* makeStyle() { return new AppStyle; }

QString styleSheet() {
    QString css = QStringLiteral(R"(
        QWidget { background: @panel; color: @text; }
        QMainWindow, QDialog { background: @title; }

        #CommandBar, #TitleRow, #TabRow { background: @title; }
        #WindowButtons { background: transparent; }
        #CommandBar QLabel { background: transparent; }
        #CommandBar QToolButton {
            background: transparent;
            border: none;
            border-radius: 0px;
            padding: 0px 8px;
            color: @text;
        }
        #CommandBar QToolButton:hover { background: @hover; }
        #CommandBar QToolButton:pressed, #CommandBar QToolButton:open { background: @pressed; }
        #CommandBar QToolButton::menu-indicator { image: none; width: 0px; }
        #CommandBar QToolButton#AppTitle { padding: 0px 6px 0px 2px; color: @text; }
        #CommandBar QToolButton#NotificationBell {
            background: #F5D000;
            color: #111111;
            padding: 0px 8px;
            margin: 2px 0px;
        }
        #CommandBar QToolButton#NotificationBell:hover { background: #FFE14D; }
        #CommandBar QToolButton#NotificationBell[unread="false"] {
            background: transparent;
            color: @text;
            border: 1px solid @line;
        }
        #CommandBar QToolButton#NotificationBell[unread="false"]:hover { background: @hover; }
        #CommandBar QToolButton#MainMenu { padding: 0px 6px; }
        #CommandBar QToolButton#RibbonCollapse { padding: 0px 4px; }
        #CommandBar QToolButton[role="window"] { padding: 0px; }
        #CommandBar QToolButton[role="window"]:pressed { background: @selected; }
        #CommandBar QToolButton#WindowClose:hover { background: #E81123; }
        #CommandBar QToolButton#WindowClose:pressed { background: #F1707A; }
        #CommandBar QToolButton[role="ribbonTab"] {
            background: transparent;
            border: 1px solid transparent;
            border-bottom: none;
            padding: 0px 18px;
            color: @dim;
        }
        #CommandBar QToolButton[role="ribbonTab"]:hover { color: @tab; background: transparent; }
        #CommandBar QToolButton[role="ribbonTab"]:checked {
            color: @tab;
            background: @chrome;
            border: 1px solid @line;
            border-top: 2px solid @tab;
            border-bottom: 1px solid @chrome;
        }

        #GoToPopup { background: @menu; border: 1px solid @line; }
        #GoToPopup QLabel { background: transparent; }
        #GoToTitle { color: @text; }
        #GoToHint { color: @muted; }
        #CommandSearch {
            background: @raised;
            border: 1px solid @lineStrong;
            padding: 0px 6px 0px 2px;
            min-height: 28px;
            max-height: 28px;
            color: @text;
            selection-background-color: @accent;
            selection-color: @ink;
        }
        #CommandSearch:focus { border: 1px solid @accent; }
        #CommandSearch[invalid="true"] { border: 1px solid @danger; }

        #NotificationPanel { background: @menu; border: 1px solid @line; }
        #NotificationHead { background: @title; border-bottom: 1px solid @line; }
        #NotificationHead QToolButton { background: transparent; border: none; padding: 3px; }
        #NotificationHead QToolButton:hover { background: @hover; }
        #NotificationScroll, #NotificationBody { background: @menu; }
        #NoticeRow { background: transparent; border-bottom: 1px solid @line; border-left: 3px solid transparent; }
        #NoticeRow:hover { background: @hover; }
        #NoticeRow[unread="true"] { border-left: 3px solid @accent; }
        #NotificationHeading, #NoticeTitle { color: @text; background: transparent; }
        #NoticeText, #NoticeEmpty { color: @dim; background: transparent; }
        #NoticeTime { color: @muted; background: transparent; }

        #ToastStack { background: transparent; }
        #Toast { background: @title; border: 1px solid @line; border-left: 3px solid @accent; }
        #Toast:hover { background: @hover; }
        #ToastTitle { color: @text; background: transparent; }
        #ToastText { color: @dim; background: transparent; }
        #ToastIcon { background: transparent; }
        #ToastClose { background: transparent; border: none; padding: 1px; }
        #ToastClose:hover { background: @hover; }

        QMenuBar { background: @title; color: @text; }
        QMenuBar::item { background: transparent; padding: 4px 8px; }
        QMenuBar::item:selected { background: @hover; }
        QMenu {
            background: @menu;
            border: 1px solid @lineStrong;
            padding: 2px 0px;
        }
        QMenu::item { padding: 4px 24px 4px 26px; color: @text; background: transparent; }
        QMenu::icon { padding-left: 6px; }
        QMenu::item:selected { background: @wash; color: @text; }
        QMenu::item:disabled { color: @disabled; }
        QMenu::separator { height: 1px; background: @line; margin: 3px 0px; }
        QMenu::section { color: @muted; padding: 5px 8px 2px 8px; }
        QMenu::indicator { width: 14px; height: 14px; margin-left: 5px; }
        QMenu#MainMenu { padding: 0px; border: 1px solid @line; }
        QMenu#MainMenu::item { padding: 10px 30px 10px 50px; }
        QMenu#MainMenu::icon { padding-left: 10px; }
        QMenu#MainMenu::separator { margin: 0px; }

        #Ribbon { background: @chrome; border-bottom: 3px solid @title; }
        #RibbonGroup { background: transparent; }
        #RibbonRule { background: @line; margin: 6px 0px 4px 0px; }
        QToolButton[role="ribbon"] {
            background: transparent;
            border: none;
            padding: 0px 3px;
            color: @text;
        }
        QToolButton[role="ribbon"]:hover { background: @hover; }
        QToolButton[role="ribbon"]:pressed, QToolButton[role="ribbon"]:open { background: @pressed; }
        QToolButton[role="ribbon"]:checked { background: @selected; border-bottom: 2px solid @tab; }
        QToolButton[role="ribbon"]:checked:hover { background: @hover; border-bottom: 2px solid @tab; }
        QToolButton[role="ribbon"]:disabled { color: @disabled; }
        QToolButton[role="ribbon"]::menu-indicator { image: none; width: 0px; }
        QLabel[role="groupCaption"] { color: @muted; background: transparent; }
        #RibbonTabs { background: transparent; }
        #RibbonPage, #RibbonScroll, #RibbonScroll > QWidget > QWidget { background: transparent; }
        QToolButton[role="ribbonScroll"] { background: @title; border: 1px solid @line; }
        QToolButton[role="ribbonScroll"]:hover { background: @hover; }

        #SidePanel { background: @panel; }
        #SidePanel[side="left"] { border-right: 1px solid @line; }
        #SidePanel[side="right"] { border-left: 1px solid @line; }
        #DockHeader { background: transparent; }
        #DockHeader QToolButton { background: transparent; border: none; padding: 0px; }
        #DockHeader QToolButton:hover { background: @hover; }
        #DockHeader[active="true"] QToolButton:hover { background: @accent2; }
        #DockHeader QToolButton::menu-indicator { image: none; width: 0px; }
        QTabBar#DockTabs { background: @title; }
        QTabBar#DockTabs::tab {
            background: transparent;
            color: @dim;
            border: none;
            padding: 3px 8px;
            margin: 0px;
        }
        QTabBar#DockTabs::tab { border-top: 2px solid transparent; }
        QTabBar#DockTabs::tab:selected { color: @tab; background: @panel; border-top: 2px solid @tab; }
        QTabBar#DockTabs::tab:hover:!selected { color: @text; background: @hover; }
        #ChatRoom { background: @title; border-bottom: 1px solid @line; }
        #ChatRoom QLabel { background: transparent; }
        #ChatLog { background: @map; border: none; }
        #ChatCompose { background: @title; border-top: 1px solid @line; }
        QToolButton#ChatSend { background: @accent; border: 1px solid @accent; }
        QToolButton#ChatSend:hover { background: @accent2; border: 1px solid @accent2; }
        QWidget[role="sectionRow"] {
            background: @title;
            border-top: 1px solid @line;
            border-bottom: 1px solid @line;
            border-left: 3px solid @tab;
        }
        QLabel[role="section"] { color: @text; background: transparent; padding-top: 0px; }
        QWidget[role="sectionRow"] QToolButton[role="rowAction"]:hover { background: @hover; }
        QLabel[role="caption"] { color: @muted; background: transparent; }
        QLabel[role="value"]   { color: @text; background: transparent; }
        QLabel[role="hint"]    { color: @muted; background: transparent; padding-top: 3px; }

        QToolButton[role="paneTool"] {
            background: #000000;
            border: 1px solid #6E6E6F;
            border-radius: 2px;
            padding: 3px;
        }
        QToolButton[role="paneTool"]:hover { background: @hover; }
        QToolButton[role="paneTool"]:pressed { background: @accent; }
        QToolButton[role="paneTool"]:checked { background: #27535C; }
        QToolButton[role="barTool"] {
            background: @menu;
            border: 1px solid #6E6E6F;
            padding: 0px 8px;
            color: @text;
        }
        QToolButton[role="barTool"]:hover { background: @hover; border: 1px solid @dim; }
        QToolButton[role="barTool"]:pressed { background: @pressed; }
        QToolButton[role="barTool"]:checked { background: @wash; border: 1px solid @tab; }
        QToolButton[role="barTool"]:disabled { color: @disabled; border: 1px solid @line; }
        QToolButton[role="barTool"]::menu-indicator { image: none; width: 0px; }
        QTabBar#PaneTabs { background: @title; }
        QTabBar#PaneTabs::tab {
            background: @title;
            color: @text;
            border: none;
            border-bottom: 2px solid transparent;
            padding: 5px 0px;
        }
        QTabBar#PaneTabs::tab:selected { border-bottom: 2px solid @tabLine; }
        QTabBar#PaneTabs::tab:hover:!selected { background: @hover; }
        QPushButton[role="mapRow"] {
            background: transparent;
            border: none;
            border-left: 3px solid transparent;
            padding: 0px 12px;
            text-align: left;
            color: @text;
            min-height: 38px;
        }
        QPushButton[role="mapRow"]:hover { background: @hover; }
        QPushButton[role="mapRow"]:checked { border-left: 3px solid @tab; background: @selected; }
        QLabel[role="mapHeading"] { color: @muted; background: transparent; padding: 10px 12px 2px 12px; }

        #MapDialog { background: #1E1E1E; border: 1px solid @line; }
        #MapDialogTitle { color: #2DB7F5; background: transparent; }
        #MapDialogRule { background: @tabLine; border: none; }
        #MapDialogText { color: @text; background: transparent; }
        #MapDialog QLabel, #MapDialog QCheckBox { background: transparent; }
        QToolButton#MapDialogClose { background: transparent; border: none; padding: 2px; }
        QToolButton#MapDialogClose:hover { background: @hover; }
        QPushButton#MapChoice {
            background: transparent;
            border: none;
            text-align: left;
            padding: 4px 6px;
            min-height: 36px;
            color: @text;
        }
        QPushButton#MapChoice:hover { background: @hover; }
        QPushButton#MapDialogButton {
            background: #1E1E1E;
            border: 1px solid #D0D0D0;
            border-radius: 2px;
            padding: 0px;
            min-height: 24px;
            max-height: 24px;
            min-width: 62px;
            color: @text;
        }
        QPushButton#MapDialogButton:hover { background: @hover; }
        QPushButton#MapDialogButton:pressed { background: @accent; }

        QLabel#CasevacGold { color: #E8B33A; background: transparent; }
        QLabel#CasevacTitle { color: @text; background: transparent; border-bottom: 1px solid #8C8C8C; padding-bottom: 2px; }
        QPushButton#CasevacLine {
            background: #000000;
            border: 1px solid #8C8C8C;
            border-radius: 4px;
            text-align: left;
            padding: 5px 8px;
            color: @text;
        }
        QPushButton#CasevacLine:hover { border: 1px solid @text; }
        QPushButton#CasevacLine:checked { background: #3A3A3C; }
        QPushButton#CasevacSection {
            background: transparent;
            border: none;
            border-top: 1px solid #8C8C8C;
            text-align: left;
            padding: 8px 2px;
            color: #E8B33A;
            font-size: 15px;
        }
        QPushButton#CasevacSection:hover { color: #FFD066; }
        QPushButton#CasevacSend { background: #000000; border: 1px solid #8C8C8C; border-radius: 4px; min-height: 36px; }
        QPushButton#CasevacSend:hover { border: 1px solid @text; }
        QPushButton#EmergencyRow { background: transparent; border: none; text-align: left; padding: 4px; color: @text; }
        QPushButton#EmergencyRow:hover { background: @hover; }
        #OverlayCategory, #OverlayItem { background: transparent; }
        #OverlayCategory:hover, #OverlayItem:hover { background: @hover; }
        #OverlayCategory QLabel, #OverlayItem QLabel { background: transparent; }
        QToolButton#DropperSwatch { background: @menu; border: 2px solid transparent; }
        QToolButton#DropperSwatch:hover { background: @hover; }
        QToolButton#DropperSwatch:checked { background: @menu; border: 2px solid @accent2; }
        QToolButton#DropperExpand { background: transparent; border: none; color: @text; }

        #ToolPalette, #MapControls { background: transparent; border: none; }
        QToolButton[role="tool"] { background: transparent; border: 1px solid transparent; }
        QToolButton[role="tool"]:hover { background: @hover; }
        QToolButton[role="tool"]:pressed { background: @pressed; }
        QToolButton[role="tool"]:checked { background: @selected; border: 1px solid @accent; }

        QFrame#Picker { background: @menu; border: 1px solid #6E6E6F; }
        QFrame#Picker:hover { border: 1px solid @tab; }
        QLabel#PickerSwatch { background: @wash; border: none; border-right: 1px solid #6E6E6F; }
        QFrame#ArchiveRow { background: transparent; border: none; }
        QFrame#ArchiveRow:hover { background: @hover; }
        QFrame#Picker QLabel, QFrame#ArchiveRow QLabel { background: transparent; }
        QPushButton[role="layer"] {
            background: transparent;
            border: none;
            padding: 5px 8px;
            text-align: left;
            color: @text;
        }
        QPushButton[role="layer"]:hover { background: @hover; }
        QPushButton[role="layer"]:checked { background: transparent; }
        QPushButton[role="layer"]:checked:hover { background: @hover; }
        QPushButton[role="layer"] QLabel { background: transparent; color: @text; }
        #LayerTray { background: #1F1F21; border: none; border-left: 2px solid @tab; margin-left: 30px; margin-right: 10px; }
        #LayerTray QLabel { background: transparent; }
        QPushButton[role="segment"] {
            background: @menu;
            border: 1px solid #6E6E6F;
            border-radius: 0px;
            margin-left: -1px;
            padding: 0px 4px;
            min-height: 22px;
            max-height: 22px;
        }
        QPushButton[role="segment"]:hover { background: @hover; }
        QPushButton[role="segment"]:pressed { background: @pressed; }
        QToolButton[role="rowAction"] { background: transparent; border: none; padding: 2px; }
        QToolButton[role="rowAction"]:hover { background: @hover; }
        QToolButton[role="rowAction"]:pressed { background: @pressed; }
        QToolButton[role="rowAction"]::menu-indicator { image: none; width: 0px; }
        QLabel[role="menuHeading"] {
            color: @tab;
            background: transparent;
            border-bottom: 1px solid @line;
            padding: 6px 10px 3px 10px;
            margin-bottom: 2px;
        }

        QSplitter::handle { background: @line; }
        QSplitter::handle:horizontal { width: 1px; }
        QSplitter::handle:vertical { height: 1px; }
        QSplitter::handle:hover { background: @accent; }
        QTabWidget::pane { border: none; border-top: 1px solid @line; background: @panel; }
        QTabBar { background: @title; }
        QTabBar::tab {
            background: transparent;
            color: @dim;
            border: none;
            border-bottom: 2px solid transparent;
            padding: 4px 12px;
        }
        QTabBar::tab:selected { color: @text; background: @panel; border-bottom: 2px solid @tab; }
        QTabBar::tab:hover:!selected { color: @text; background: @hover; }

        QTreeWidget, QTreeView, QListView, QTableView {
            background: @panel;
            border: none;
            outline: none;
            alternate-background-color: @panel;
            selection-background-color: @accent;
            selection-color: @ink;
        }
        QTreeWidget::item, QTreeView::item, QListView::item, QTableView::item { padding: 3px 2px; border: none; }
        QTreeWidget::item:hover, QTreeView::item:hover, QListView::item:hover { background: @hover; }
        QTreeWidget::item:selected, QTreeView::item:selected, QListView::item:selected,
        QTableView::item:selected { background: @accent; color: @ink; }
        QTreeView::branch:hover { background: @hover; }
        QHeaderView { background: @title; border: none; }
        QHeaderView::section {
            background: @title;
            color: @dim;
            border: none;
            border-right: 1px solid @line;
            border-bottom: 1px solid @line;
            padding: 3px 6px;
        }
        QHeaderView::section:hover { background: @hover; color: @text; }
        QTableCornerButton::section { background: @title; border: none; border-bottom: 1px solid @line; }
        QPlainTextEdit, QTextEdit {
            background: @map;
            border: 1px solid @line;
            color: @dim;
            selection-background-color: @accent;
            selection-color: @ink;
        }

        QComboBox {
            background: @menu;
            border: 1px solid #6E6E6F;
            padding: 2px 6px;
            min-height: @controlh;
            color: @text;
        }
        QComboBox:hover { border: 1px solid @dim; }
        QComboBox:focus, QComboBox:on { border: 1px solid @accent; }
        QComboBox:disabled { color: @disabled; background: @panel; }
        QComboBox::drop-down { border: none; width: 24px; }
        QComboBox::down-arrow { image: url(:/ui/arrow_down.svg); width: 14px; height: 14px; }
        QComboBox QAbstractItemView {
            background: @menu;
            border: 1px solid @lineStrong;
            selection-background-color: #333334;
            selection-color: @text;
            outline: none;
        }
        QLineEdit, QSpinBox, QDoubleSpinBox, QDateTimeEdit {
            background: @raised;
            border: 1px solid #434346;
            padding: 2px 6px;
            min-height: @controlh;
            color: @text;
            selection-background-color: @accent;
            selection-color: @ink;
        }
        QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover { border: 1px solid @lineStrong; }
        QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QDateTimeEdit:focus { border: 1px solid @accent; }
        QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled { color: @disabled; background: @panel; }
        QSpinBox::up-button, QDoubleSpinBox::up-button,
        QSpinBox::down-button, QDoubleSpinBox::down-button {
            background: @raised;
            border-left: 1px solid #434346;
            width: 20px;
        }
        QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(:/ui/arrow_up.svg); width: 12px; height: 12px; }
        QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(:/ui/arrow_down.svg); width: 12px; height: 12px; }
        QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
        QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover { background: @hover; }
        QPushButton {
            background: @menu;
            border: 1px solid #6E6E6F;
            border-radius: 2px;
            padding: 3px 12px;
            min-height: @controlh;
            color: @text;
        }
        QPushButton:hover { background: @hover; border: 1px solid @dim; }
        QPushButton:pressed { background: @pressed; }
        QPushButton:default { border: 1px solid @accent; }
        QPushButton:disabled { color: @disabled; background: @panel; border: 1px solid @line; }
        QPushButton[role="primary"] {
            background: @wash;
            border: 1px solid @tab;
            border-radius: 0px;
            color: @text;
            font-weight: 600;
            min-height: 26px;
            max-height: 26px;
        }
        QPushButton[role="primary"]:hover { background: @accent; border: 1px solid @accent2; color: @ink; }
        QPushButton[role="primary"]:pressed { background: @pressed; border: 1px solid @ink; }
        QPushButton[role="primary"]:disabled { color: @disabled; background: @panel; border: 1px solid @line; }
        QPushButton[role="link"] { background: transparent; border: none; color: @tab; padding: 1px 3px; min-height: 0px; }
        QPushButton[role="link"]:hover { color: @accent2; text-decoration: underline; }
        QCheckBox, QRadioButton { background: transparent; spacing: 7px; }
        QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px; }
        QCheckBox::indicator { background: @panel; border: 1px solid @muted; }
        QCheckBox::indicator:hover { border: 1px solid @text; }
        QCheckBox::indicator:checked { background: @accent; border: 1px solid @accent; image: url(:/ui/check.svg); }
        QCheckBox::indicator:checked:hover { background: @accent2; border: 1px solid @accent2; }
        QCheckBox::indicator:disabled { border: 1px solid @line; }
        QRadioButton::indicator { background: @panel; border: 1px solid @muted; border-radius: 7px; }
        QRadioButton::indicator:checked { background: @ok; border: 1px solid @ok; }
        QGroupBox {
            background: transparent;
            border: 1px solid @line;
            margin-top: 8px;
            padding-top: 6px;
        }
        QGroupBox::title { color: @muted; subcontrol-origin: margin; left: 7px; padding: 0 3px; }
        QProgressBar {
            background: @raised;
            border: 1px solid @line;
            text-align: center;
            color: @dim;
            max-height: 12px;
        }
        QProgressBar::chunk { background: @accent; }
        QSlider { background: transparent; }
        QSlider::groove:horizontal { height: 3px; background: @lineStrong; }
        QSlider::sub-page:horizontal { background: @accent; }
        QSlider::handle:horizontal {
            background: @text;
            border: 1px solid @chrome;
            width: 9px;
            height: 13px;
            margin: -6px 0;
        }
        QSlider::handle:horizontal:hover { background: @accent2; }

        QStatusBar { background: @title; border: none; border-top: 1px solid @line; color: @text; }
        QStatusBar::item { border: none; }
        QStatusBar QLabel { background: transparent; padding: 0 4px; color: @text; }
        QStatusBar QLabel[role="caption"] { color: @muted; }
        QStatusBar QToolButton { background: transparent; border: none; padding: 0px 6px; color: @text; }
        QStatusBar QToolButton:hover { background: @hover; }
        QStatusBar QToolButton:pressed { background: @pressed; }
        QStatusBar QLabel#CoordinateReadout { padding: 0px; color: #FFFFFF; }
        QStatusBar QLabel#CoordinateCaption { padding: 0px; color: #FFFFFF; }
        QStatusBar QWidget#CoordinateBox { background: #000000; border: 1px solid #5A5A5A; border-radius: 3px; }

        QScrollBar:vertical   { background: transparent; width: 9px; margin: 0; }
        QScrollBar:horizontal { background: transparent; height: 9px; margin: 0; }
        QScrollBar::handle:vertical, QScrollBar::handle:horizontal {
            background: #4E4E52;
            min-height: 28px;
            min-width: 28px;
            margin: 2px;
        }
        QScrollBar::handle:hover { background: #8A8A8E; }
        QScrollBar::handle:pressed { background: @accent; }
        QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

        QToolTip {
            background: @menu;
            color: @text;
            border: 1px solid @lineStrong;
            border-left: 2px solid @tab;
            padding: 4px 8px;
        }
    )");
    const std::array<std::pair<const char*, QColor>, 24> colours{{
        {"@wash", kAccentWash},
        {"@lineStrong", kBorderStrong},
        {"@tabLine", kTabLine},
        {"@title", kBgTitle},
        {"@accent2", kAccent2},
        {"@accent", kAccent},
        {"@pressed", kPressed},
        {"@selected", kSelected},
        {"@chrome", kBgChrome},
        {"@danger", kDanger},
        {"@raised", kBgRow},
        {"@disabled", kTextDisabled},
        {"@muted", kTextMuted},
        {"@panel", kBgPanel},
        {"@hover", kHover},
        {"@menu", kBgMenu},
        {"@line", kBorder},
        {"@text", kText},
        {"@warn", kWarn},
        {"@dim", kTextDim},
        {"@ink", kAccentInk},
        {"@map", kBgDark},
        {"@tab", kTabActive},
        {"@ok", kOk},
    }};
    for (const auto& [name, colour] : colours) {
        css.replace(QLatin1String(name), colour.name());
    }
    const std::array<std::pair<const char*, int>, 3> metrics{{
        {"@radiusPanel", kRadiusPanel},
        {"@radius", kRadius},
        {"@controlh", kControlH},
    }};
    for (const auto& [name, px] : metrics) {
        css.replace(QLatin1String(name), QString::number(px) + QStringLiteral("px"));
    }
    return css;
}

}  // namespace sa::app::theme
