#pragma once

#include <QColor>
#include <QString>

class QApplication;

/// Shell visual system: one palette for custom painting and one application stylesheet,
/// in a dark ("reading lamp") and a light variant. Default is dark.
namespace Theme {

struct Colors {
    QColor windowBg;
    QColor panelBg;
    QColor panelAlt;
    QColor line;
    QColor text;
    QColor textDim;
    QColor textFaint;
    QColor accent;
    QColor accentSoft;
    QColor amber;
    QColor red;
    QColor green;
    QColor inputBg;
    QColor hoverBg;
    QColor cardBg;
    QColor onAccent;     // text / check marks drawn on top of accent fills
    QColor accentHover;  // hovered primary button
    QColor surround;     // canvas around the previewed page
    QColor scroll;       // scrollbar thumb, resting
    QColor scrollHover;  // scrollbar thumb hover, unchecked control borders
};

bool isDark();
const Colors &colors();
void apply(QApplication &app, bool dark);

} // namespace Theme
