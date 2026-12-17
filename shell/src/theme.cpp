#include "theme.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace {

/* Walk "size.text.micro" through the parsed token tree and return its
 * $value. A missing node yields an empty QJsonValue — callers treat that
 * as "no token", never as an invented value. */
QJsonValue tokenValue(const QJsonObject& root, const QString& path) {
    QJsonObject current = root;
    for (const QString& part : path.split(QLatin1Char('.'))) {
        const QJsonValue value = current.value(part);
        if (!value.isObject()) {
            return QJsonValue();
        }
        current = value.toObject();
    }
    return current.value(QStringLiteral("$value"));
}

/* "240px" -> 240; numeric tokens pass through. Leading digits only. */
int pxValue(const QJsonValue& value) {
    if (value.isDouble()) {
        return int(value.toDouble());
    }
    if (!value.isString()) {
        return 0;
    }
    int n = 0;
    for (const QChar& c : value.toString()) {
        if (c < '0' || c > '9') {
            break;
        }
        n = n * 10 + (c.unicode() - u'0');  /* QChar has no operator- */
    }
    return n;
}

QString px(int n) {
    return QString::number(n) + QStringLiteral("px");
}

}  // namespace

bool Tokens::load(const QString& path, Tokens& out) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return false;
    }
    out.root_ = doc.object();
    return true;
}

QString Tokens::color(const QString& role, ThemeRole theme) const {
    const QJsonValue value = tokenValue(root_, QStringLiteral("color.") + role);
    if (value.isString()) {
        return value.toString();  /* single-valued roles (none today) */
    }
    if (value.isObject()) {
        const QString key = theme == Dark ? QStringLiteral("dark") : QStringLiteral("light");
        return value.toObject().value(key).toString();
    }
    return QString();
}

int Tokens::dimension(const QString& group, const QString& key) const {
    return pxValue(tokenValue(root_, group + QLatin1Char('.') + key));
}

QString Tokens::fontFamily(const QString& name) const {
    return tokenValue(root_, QStringLiteral("font.") + name).toString();
}

int Tokens::toolbarHeight() const {
    /* design.md §3: 48 px toolbar — composed, not invented (§8 escalation 2). */
    return dimension("size.control", "height") + 2 * dimension("size.space", "xs");
}

int Tokens::statusBarHeight() const {
    return dimension("size.text", "micro") + 2 * dimension("size.space", "sm");
}

QString buildQss(const Tokens& tokens, ThemeRole role) {
    const QString surface = tokens.color("surface", role);
    const QString surfaceAlt = tokens.color("surface-alt", role);
    const QString text = tokens.color("text", role);
    const QString muted = tokens.color("text-muted", role);
    const QString border = tokens.color("border", role);
    const QString borderSoft = tokens.color("border-soft", role);
    const QString primarySoft = tokens.color("primary-soft", role);
    const QString danger = tokens.color("danger", role);
    const QString dangerSoft = tokens.color("danger-soft", role);
    const QString warning = tokens.color("warning", role);
    const QString warningSoft = tokens.color("warning-soft", role);
    const QString info = tokens.color("info", role);
    const QString infoSoft = tokens.color("info-soft", role);
    const QString success = tokens.color("success", role);

    const QString body = px(tokens.dimension("size.text", "body"));
    const QString meta = px(tokens.dimension("size.text", "meta"));
    const QString micro = px(tokens.dimension("size.text", "micro"));
    const QString row = px(tokens.dimension("size.control", "rowHeight"));
    const QString pad = px(tokens.dimension("size.space", "sm"));
    const QString hair = px(tokens.dimension("borderWidth", "hairline"));
    const QString radiusSm = px(tokens.dimension("radius", "sm"));
    const QString radiusMd = px(tokens.dimension("radius", "md"));
    const QString uiFont = tokens.fontFamily("ui");

    /* U-014: „Abbrechen" is 40 px visual inside a 44 px hit area. The inset is
     * not invented — it is (size.control.targetMin - size.control.height) / 2,
     * so the painted box shrinks by exactly the difference between the two
     * size.control tokens. */
    const int inset = (tokens.dimension("size.control", "targetMin")
                       - tokens.dimension("size.control", "height")) / 2;

    /* design.md §3: pane edges are 1 px --color-border component outlines;
     * banner outlines per ui-design §5.3. QSS cannot express the 2 px focus
     * ring or the selection bar — the delegate paints those from tokens. */
    QString qss;
    qss += QStringLiteral("QWidget { background: ") + surface +
           QStringLiteral("; color: ") + text +
           QStringLiteral("; font-family: ") + uiFont +
           QStringLiteral("; font-size: ") + body + QStringLiteral("; }\n");
    qss += QStringLiteral("QToolBar { background: ") + surfaceAlt +
           QStringLiteral("; border-bottom: ") + hair + QStringLiteral(" solid ") +
           borderSoft + QStringLiteral("; }\n");
    /* The bar's rule alone does not reach its QLabel child: the generic
     * QWidget rule would paint the status line surface/text (design.md
     * "Status bar": surface-alt, muted, micro). Child rule pins it. */
    qss += QStringLiteral("QStatusBar, QStatusBar QLabel { background: ") + surfaceAlt +
           QStringLiteral("; color: ") + muted +
           QStringLiteral("; font-size: ") + micro + QStringLiteral("; }\n");
    qss += QStringLiteral("#tree-pane { background: ") + surfaceAlt +
           QStringLiteral("; border: ") + hair + QStringLiteral(" solid ") + border +
           QStringLiteral("; border-radius: ") + radiusMd + QStringLiteral("; }\n");
    qss += QStringLiteral("#list-pane, #detail-pane { background: ") + surface +
           QStringLiteral("; border: ") + hair + QStringLiteral(" solid ") + border +
           QStringLiteral("; }\n");
    qss += QStringLiteral("QTreeView { background: ") + surfaceAlt +
           QStringLiteral("; color: ") + text + QStringLiteral("; }\n");
    qss += QStringLiteral("QTreeView::item { height: ") + row +
           QStringLiteral("; padding: ") + pad + QStringLiteral("; }\n");
    qss += QStringLiteral("QTreeView::item:hover { background: ") + primarySoft + QStringLiteral("; }\n");
    qss += QStringLiteral("QTreeView::item:selected { background: ") + primarySoft + QStringLiteral("; }\n");
    qss += QStringLiteral("#placeholder { color: ") + muted +
           QStringLiteral("; font-size: ") + meta + QStringLiteral("; }\n");
    qss += QStringLiteral("#banner-error { background: ") + dangerSoft +
           QStringLiteral("; color: ") + danger +
           QStringLiteral("; border: ") + hair + QStringLiteral(" solid ") + border +
           QStringLiteral("; border-radius: ") + radiusSm + QStringLiteral("; }\n");
    qss += QStringLiteral("#banner-warning { background: ") + warningSoft +
           QStringLiteral("; color: ") + warning +
           QStringLiteral("; border: ") + hair + QStringLiteral(" solid ") + border +
           QStringLiteral("; border-radius: ") + radiusSm + QStringLiteral("; }\n");
    /* Banner line 2 (ui-design §3, U-008): the meta line shares the banner's
     * tint but speaks in --color-text-muted at --text-meta. No border — it is
     * the second line of the same box, not a second banner (U-011). */
    qss += QStringLiteral("#banner-meta-error { background: ") + dangerSoft +
           QStringLiteral("; color: ") + muted +
           QStringLiteral("; font-size: ") + meta + QStringLiteral("; }\n");
    qss += QStringLiteral("#banner-meta-warning { background: ") + warningSoft +
           QStringLiteral("; color: ") + muted +
           QStringLiteral("; font-size: ") + meta + QStringLiteral("; }\n");

    /* Index strip (ui-design §SCR-DESK-003, U-012–U-014): the §4 banner
     * pattern used as a non-dismissible state line — the §4 banner tint is
     * FEAT-003's info pair, since a running index is neither an error nor a
     * warning. The bar's 8 px height is applied in C++ because Qt ignores a
     * QSS height on QProgressBar (measured 19 px for an 8 px rule); its track
     * and chunk colours are here. */
    qss += QStringLiteral("#index-strip { background: ") + infoSoft +
           QStringLiteral("; color: ") + info +
           QStringLiteral("; border: ") + hair + QStringLiteral(" solid ") + border +
           QStringLiteral("; border-radius: ") + radiusSm + QStringLiteral("; }\n");
    qss += QStringLiteral("#index-progress { background: ") + infoSoft +
           QStringLiteral("; border: 0px; }\n");
    qss += QStringLiteral("#index-progress::chunk { background: ") + info +
           QStringLiteral("; }\n");
    qss += QStringLiteral("#index-progress-text { color: ") + muted +
           QStringLiteral("; font-size: ") + meta + QStringLiteral("; }\n");
    /* U-014: the button's geometry is 44 px (set in C++ from
     * size.control.targetMin); the border of (targetMin - height) / 2 in the
     * strip's own tint insets the painted box to size.control.height. */
    qss += QStringLiteral("#index-cancel { background: ") + surface +
           QStringLiteral("; color: ") + info +
           QStringLiteral("; border: ") + px(inset) + QStringLiteral(" solid ") + infoSoft +
           QStringLiteral("; border-radius: ") + radiusMd + QStringLiteral("; }\n");

    /* §4, line 2: the terminal index row is the status bar's, tinted by its
     * kind — success for a finished index, warning for an aborted or failed
     * one. The rule wins over QStatusBar QLabel's muted colour. */
    qss += QStringLiteral("#status-success { color: ") + success + QStringLiteral("; }\n");
    qss += QStringLiteral("#status-warning { color: ") + warning + QStringLiteral("; }\n");
    return qss;
}

void applyTheme(QApplication* app, const Tokens& tokens, ThemeRole role) {
    app->setStyleSheet(buildQss(tokens, role));
}
