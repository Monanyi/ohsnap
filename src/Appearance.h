#pragma once

#include <QIcon>

class QMenu;

namespace Appearance {

enum class Symbol { General, Hotkey, Capture, Pin, Scroll, Save, Copy, Close, Folder, Reset, Pause, Play };

QIcon logo();
QIcon icon(Symbol symbol, const QColor &color = QColor("#4251c7"));
QString panelStyle();
void styleMenu(QMenu *menu);

} // namespace Appearance
