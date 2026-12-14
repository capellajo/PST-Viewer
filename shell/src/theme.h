/* theme.h — the token layer (design.md §2): every value the shell renders
 * comes from docs/tokens.json at runtime, never from a hand-written style
 * copy. The stylesheet is generated from the parsed token file, so the
 * rendered values are provably the token values (FR-SET-002: the same role
 * names carry light and dark values; the theme swaps values, not roles).
 *
 * Component heights absent from tokens.json (design.md §3 names toolbar 48
 * px, status bar 28 px) are composed from token dimensions, not invented:
 * see technical-design §8 escalation 2.
 */
#ifndef PST_SHELL_THEME_H
#define PST_SHELL_THEME_H

#include <QApplication>
#include <QJsonObject>
#include <QString>

enum ThemeRole { Light, Dark };

class Tokens {
public:
    /* Parses docs/tokens.json. A missing file leaves valid() false; the
     * shell still runs, it just renders with Qt's own defaults. */
    static bool load(const QString& path, Tokens& out);
    bool valid() const { return !root_.isEmpty(); }

    /* Semantic role colour in the given theme role, e.g. color("danger", Dark). */
    QString color(const QString& role, ThemeRole theme) const;
    /* Size tokens in whole px: dimension("text", "micro") == 12. */
    int dimension(const QString& group, const QString& key) const;
    QString fontFamily(const QString& name) const;

    /* Token-composed heights (no height token exists — §8 escalation 2):
     * toolbar = control height + one space token on each side;
     * status bar = micro line box + one space token on each side. */
    int toolbarHeight() const;
    int statusBarHeight() const;

private:
    QJsonObject root_;
};

/* The QSS is generated from the token file: every value in it is a token
 * value of the given role (design.md §2 maps the role names 1:1). */
QString buildQss(const Tokens& tokens, ThemeRole role);

void applyTheme(QApplication* app, const Tokens& tokens, ThemeRole role);

#endif /* PST_SHELL_THEME_H */
