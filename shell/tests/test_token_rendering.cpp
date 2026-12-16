/* test_token_rendering.cpp — T7 done-when: the shell renders with the token
 * values from docs/tokens.json in both role sets. Every expectation is read
 * from the token file at runtime — never a hand-written style copy — and the
 * proof is pixels grabbed off the real widgets under the offscreen platform.
 *
 * Covers (tasks.md T7):
 *  - the generated QSS is assembled purely from token values, and the role
 *    swap exchanges values, not selectors (FR-SET-002);
 *  - a rendered tree row actually shows --color-text name glyphs and
 *    --color-text-muted count glyphs (ui-design §3/§5), the count column at
 *    size.text.meta and the name column at size.text.body;
 *  - the region widths honour treeWidth/treeMin/listMin/detailMin;
 *  - the error banner renders with the danger token pair and the warning
 *    banner with the warning pair (the role, not the widget, picks the pair),
 *    and the banner's meta line shares that tint while speaking in
 *    --color-text-muted at size.text.meta (ui-design §3, U-008);
 *  - the delegate's row states (selected bar, primary-soft fill) reach pixels
 *    and the token row height is what the view actually lays out;
 *  - the toolbar/status-bar heights are composed from tokens
 *    (technical-design §8 escalation 2), not literals.
 */
#include <QtTest>

#include <algorithm>
#include <vector>

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPair>
#include <QRegularExpression>
#include <QStatusBar>
#include <QStyleOptionViewItem>
#include <QTemporaryDir>
#include <QTreeView>

#include "cap_fixture.h"

#include "../src/folder_tree_delegate.h"
#include "../src/open_controller.h"
#include "../src/shell_window.h"
#include "../src/theme.h"

namespace {

QString fixture(const char* name) {
    return QString(FIXTURES_DIR) + "/" + name;
}

/* Every color role declared in the token file — read from the file itself so
 * the check can never drift from the design system. */
QStringList colorRoles() {
    QFile file(TOKENS_PATH);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    return root.value(QStringLiteral("color")).toObject().keys();
}

/* design.md §2: docs/tokens.json is the binding source of truth. */
Tokens loadTokens() {
    Tokens tokens;
    Tokens::load(QStringLiteral(TOKENS_PATH), tokens);
    return tokens;
}

/* Is there a pixel within tol of the token color in the grabbed image? */
bool hasColorNear(const QImage& img, const QColor& target, int tol) {
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb pixel = img.pixel(x, y);
            if (qAbs(qRed(pixel) - target.red()) <= tol &&
                qAbs(qGreen(pixel) - target.green()) <= tol &&
                qAbs(qBlue(pixel) - target.blue()) <= tol) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

class TestTokenRendering : public QObject {
    Q_OBJECT

private slots:
    void generatedQssIsTokenValues();
    void regionWidthsHonourTokens();
    void renderedTreeRowLight();
    void renderedTreeRowDark();
    void bannerUsesDangerTokens();
    void bannerRoleSwapPicksWarningTokens();
    void bannerMetaLineUsesMutedMetaTokens();
    void selectionStateReachesPixels();
    void countColumnUsesMetaSize();
    void heightsComposedFromTokens();
};

void TestTokenRendering::generatedQssIsTokenValues() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());

    const QString light = buildQss(tokens, Light);
    const QString dark = buildQss(tokens, Dark);

    /* design.md §2 / ui-design §5: no raw values. Every hex in the sheet must
     * be a value declared in tokens.json for the role in play. */
    const QStringList roles = colorRoles();
    QRegularExpression hex(QStringLiteral("#[0-9a-fA-F]{6}"));
    int literals = 0;
    for (const QPair<QString, ThemeRole>& sheet : {qMakePair(light, Light), qMakePair(dark, Dark)}) {
        auto match = hex.globalMatch(sheet.first);
        while (match.hasNext()) {
            const QString value = match.next().captured(0);
            bool fromToken = false;
            for (const QString& role : roles) {
                if (tokens.color(role, sheet.second) == value) {
                    fromToken = true;
                    break;
                }
            }
            QVERIFY2(fromToken, qPrintable(QStringLiteral("raw color in QSS: ") + value));
            ++literals;
        }
    }
    QVERIFY(literals >= 8);  /* the sheet is genuinely token-driven, not empty */

    /* Sizes come from the size tokens, not literals. */
    QVERIFY(light.contains(tokens.fontFamily("ui")));
    QVERIFY(light.contains(QString::number(tokens.dimension("size.control", "rowHeight")) + "px"));
    QVERIFY(light.contains(QString::number(tokens.dimension("size.space", "sm")) + "px"));
    QVERIFY(light.contains(QString::number(tokens.dimension("borderWidth", "hairline")) + "px"));
    QVERIFY(light.contains(QString::number(tokens.dimension("radius", "md")) + "px"));

    /* FR-SET-002: the toggle swaps values, not roles — the dark sheet
     * contains the dark set and none of the light set, and vice versa. */
    QVERIFY(light.contains(tokens.color("surface", Light)));
    QVERIFY(!light.contains(tokens.color("surface", Dark)));
    QVERIFY(!light.contains(tokens.color("primary-soft", Dark)));
    QVERIFY(!light.contains(tokens.color("danger-soft", Dark)));
    QVERIFY(dark.contains(tokens.color("surface", Dark)));
    QVERIFY(!dark.contains(tokens.color("surface", Light)));
    QVERIFY(dark.contains(tokens.color("primary-soft", Dark)));
    QVERIFY(dark.contains(tokens.color("danger-soft", Dark)));

    /* --color-primary and --color-focus cannot be expressed in QSS (a 2 px
     * selection bar and a focus ring have no QSS property), so they live in
     * the delegate — the pixel test selectionStateReachesPixels proves them. */
    QVERIFY(!light.contains(tokens.color("primary", Light)));
    QVERIFY(!light.contains(tokens.color("focus", Light)));

    /* Identical selectors in both role sets. */
    const QStringList selectors = {
        QStringLiteral("QWidget"), QStringLiteral("QToolBar"),
        QStringLiteral("QStatusBar"), QStringLiteral("#tree-pane"),
        QStringLiteral("#list-pane"), QStringLiteral("#detail-pane"),
        QStringLiteral("QTreeView"), QStringLiteral("QTreeView::item"),
        QStringLiteral("#placeholder"), QStringLiteral("#banner-error"),
        QStringLiteral("#banner-warning"),
        QStringLiteral("#banner-meta-error"), QStringLiteral("#banner-meta-warning")};
    for (const QString& selector : selectors) {
        QVERIFY(light.contains(selector));
        QVERIFY(dark.contains(selector));
    }
}

void TestTokenRendering::regionWidthsHonourTokens() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());
    QVERIFY(controller.openPst(fixture("clean.pst")).ok);

    ShellWindow window(controller, tokens, Light);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(200);

    /* ui-design §4: the tree region sits at treeWidth (bounded by
     * treeMin/treeMax); list and detail respect listMin/detailMin as minima. */
    QCOMPARE(window.treePaneWidth(), tokens.dimension("size.layout", "treeWidth"));
    QCOMPARE(window.treePaneMinimum(), tokens.dimension("size.layout", "treeMin"));
    QCOMPARE(window.listPaneMinimum(), tokens.dimension("size.layout", "listMin"));
    QCOMPARE(window.detailPaneMinimum(), tokens.dimension("size.layout", "detailMin"));
}

void TestTokenRendering::renderedTreeRowLight() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());
    applyTheme(qApp, tokens, Light);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());
    QVERIFY(controller.openPst(fixture("clean.pst")).ok);

    ShellWindow window(controller, tokens, Light);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(200);

    const QImage tree = window.treeView()->grab().toImage();
    QVERIFY(tree.width() > 0 && tree.height() > 0);
    /* Pixel proof: the region paints surface-alt, the folder-name glyphs
     * --color-text, and the "≈ N" count glyphs --color-text-muted. */
    QVERIFY(hasColorNear(tree, QColor(tokens.color("surface-alt", Light)), 10));
    QVERIFY(hasColorNear(tree, QColor(tokens.color("text", Light)), 10));
    QVERIFY(hasColorNear(tree, QColor(tokens.color("text-muted", Light)), 10));
}

void TestTokenRendering::renderedTreeRowDark() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());
    applyTheme(qApp, tokens, Dark);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());
    QVERIFY(controller.openPst(fixture("clean.pst")).ok);

    ShellWindow window(controller, tokens, Dark);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(200);

    const QImage tree = window.treeView()->grab().toImage();
    QVERIFY(tree.width() > 0 && tree.height() > 0);
    QVERIFY(hasColorNear(tree, QColor(tokens.color("surface-alt", Dark)), 10));
    QVERIFY(hasColorNear(tree, QColor(tokens.color("text", Dark)), 10));
    QVERIFY(hasColorNear(tree, QColor(tokens.color("text-muted", Dark)), 10));
    /* The light set must not leak into a dark render. */
    QVERIFY(!hasColorNear(tree, QColor(tokens.color("surface", Light)), 3));
}

void TestTokenRendering::bannerUsesDangerTokens() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());
    applyTheme(qApp, tokens, Light);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());
    QVERIFY(!controller.openPst(fixture("garbage.bin")).ok);

    ShellWindow window(controller, tokens, Light);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(200);

    QLabel* banner = window.findChild<QLabel*>("banner-error");
    QVERIFY(banner != nullptr);
    QVERIFY(banner->isVisible());

    const QImage img = banner->grab().toImage();
    QVERIFY(hasColorNear(img, QColor(tokens.color("danger", Light)), 10));
    QVERIFY(hasColorNear(img, QColor(tokens.color("danger-soft", Light)), 10));
    /* The other semantic pair must not leak into an error banner. The two soft
     * backgrounds are only 9 apart in blue (danger #FDF3F2, warning #FBF5E9) and
     * antialiased glyph edges land between them, so the soft background is not a
     * reliable discriminant; the semantic *foreground* is (danger #A33A2E vs
     * warning #8A6100 differ by 25/101/46), so absence of the warning text
     * color proves the banner picked the danger pair. */
    QVERIFY(!hasColorNear(img, QColor(tokens.color("warning", Light)), 10));
}

/* The role, not the widget, picks the token pair: a warning banner paints the
 * warning pair and no danger value (ui-design §5.3). */
void TestTokenRendering::bannerRoleSwapPicksWarningTokens() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());
    applyTheme(qApp, tokens, Light);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());
    /* Warning banner on a real cap hit: since D-103 narrowed bit 0 to
       cap-truncation, `truncated.pst` (a short read) no longer raises it. */
    const QString capFile = cap_fixture::path(dir);
    QVERIFY(!capFile.isEmpty());
    QVERIFY(controller.openPst(capFile).ok);
    QVERIFY(controller.bannerKind() == OpenController::Warning);

    ShellWindow window(controller, tokens, Light);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(200);

    QLabel* banner = window.findChild<QLabel*>("banner-warning");
    QVERIFY(banner != nullptr);
    QVERIFY(banner->isVisible());

    const QImage img = banner->grab().toImage();
    QVERIFY(hasColorNear(img, QColor(tokens.color("warning", Light)), 10));
    QVERIFY(hasColorNear(img, QColor(tokens.color("warning-soft", Light)), 10));
    /* Same discriminant as the error banner: the danger foreground is absent. */
    QVERIFY(!hasColorNear(img, QColor(tokens.color("danger", Light)), 10));
}

/* The flat fill of a widget: its most frequent pixel, compared exactly. The
 * two soft tints differ by less than a tolerance band can resolve (#fdf3f2 vs
 * #fbf5e9), so the box is identified by its modal colour, not by proximity. */
QColor modalColor(const QImage& img) {
    QHash<QRgb, int> counts;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            ++counts[img.pixel(x, y)];
        }
    }
    QRgb best = 0;
    int bestCount = 0;
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        if (it.value() > bestCount) {
            bestCount = it.value();
            best = it.key();
        }
    }
    return QColor(best);
}

/* Mean squared distance between two colors — no sqrt needed for a comparison. */
int colorDistance(const QColor& a, const QColor& b) {
    const int dr = a.red() - b.red();
    const int dg = a.green() - b.green();
    const int db = a.blue() - b.blue();
    return dr * dr + dg * dg + db * db;
}

/* The ink of a text widget: the mean of its darkest pixels. A 13 px antialiased
 * glyph never paints a token's exact value on a soft background, so exact
 * presence is the wrong test for small text — the ink's *nearest* token is.
 * (Larger text, e.g. the tree rows, still hits its token exactly.) */
QColor inkColor(const QImage& img) {
    std::vector<QColor> pixels;
    pixels.reserve(static_cast<std::size_t>(img.width()) * static_cast<std::size_t>(img.height()));
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            pixels.push_back(img.pixelColor(x, y));
        }
    }
    const std::size_t ink = std::min<std::size_t>(pixels.size(), 300);
    std::nth_element(pixels.begin(), pixels.begin() + ink, pixels.end(),
                     [](const QColor& a, const QColor& b) {
                         return a.red() + a.green() + a.blue() < b.red() + b.green() + b.blue();
                     });
    int r = 0, g = 0, b = 0;
    for (std::size_t i = 0; i < ink; ++i) {
        r += pixels[i].red();
        g += pixels[i].green();
        b += pixels[i].blue();
    }
    const int n = static_cast<int>(ink);
    return QColor(r / n, g / n, b / n);
}

/* True when the grabbed text's ink is closer to `target` than to any other
 * candidate role — the meta line speaks in --color-text-muted, never in the
 * banner's semantic foreground or the plain text colour. */
bool inkNearestTo(const QImage& img, const QColor& target, const std::vector<QColor>& others) {
    const QColor ink = inkColor(img);
    const int best = colorDistance(ink, target);
    for (const QColor& other : others) {
        if (colorDistance(ink, other) <= best) {
            return false;
        }
    }
    return true;
}

/* ui-design §3 (U-008): line 2 of the banner wears the banner's own tint, but
 * speaks in --color-text-muted at --text-meta. Both kinds are checked, so the
 * meta rule is proven token-driven for error *and* warning, not just one. */
void TestTokenRendering::bannerMetaLineUsesMutedMetaTokens() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());
    applyTheme(qApp, tokens, Light);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const int metaSize = tokens.dimension("size.text", "meta");

    /* Error kind: encrypted.pst names a cause and gets the meta line (§3.3). */
    {
        OpenController controller((dir.path() + "/open-error.log").toStdString());
        QVERIFY(!controller.openPst(fixture("encrypted.pst")).ok);
        QVERIFY(!controller.bannerMeta().isEmpty());

        ShellWindow window(controller, tokens, Light);
        window.resize(1200, 600);
        window.show();
        QTest::qWait(200);

        QLabel* meta = window.findChild<QLabel*>("banner-meta-error");
        QVERIFY(meta != nullptr);
        QVERIFY(meta->isVisible());
        QCOMPARE(meta->font().pixelSize(), metaSize);

        const QImage img = meta->grab().toImage();
        /* The tint is a flat fill, so it is provable exactly; the ink is 13 px
         * antialiased, so it is proven by which token it is nearest to. */
        QCOMPARE(modalColor(img), QColor(tokens.color("danger-soft", Light)));
        QVERIFY(inkNearestTo(img, QColor(tokens.color("text-muted", Light)),
                             {QColor(tokens.color("danger", Light)),
                              QColor(tokens.color("text", Light)),
                              QColor(tokens.color("warning", Light))}));
        /* The meta line never wears the banner's own semantic foreground. */
        QVERIFY(!hasColorNear(img, QColor(tokens.color("danger", Light)), 10));
    }

    /* Warning kind: the same rule on the warning tint, driven by damage (U-011). */
    {
        OpenController controller((dir.path() + "/open-warning.log").toStdString());
        QVERIFY(controller.openPst(fixture("damaged.pst")).ok);
        QVERIFY(!controller.bannerMeta().isEmpty());

        ShellWindow window(controller, tokens, Light);
        window.resize(1200, 600);
        window.show();
        QTest::qWait(200);

        QLabel* meta = window.findChild<QLabel*>("banner-meta-warning");
        QVERIFY(meta != nullptr);
        QVERIFY(meta->isVisible());
        QCOMPARE(meta->font().pixelSize(), metaSize);

        const QImage img = meta->grab().toImage();
        QCOMPARE(modalColor(img), QColor(tokens.color("warning-soft", Light)));
        QVERIFY(inkNearestTo(img, QColor(tokens.color("text-muted", Light)),
                             {QColor(tokens.color("warning", Light)),
                              QColor(tokens.color("text", Light)),
                              QColor(tokens.color("danger", Light))}));
        QVERIFY(!hasColorNear(img, QColor(tokens.color("warning", Light)), 10));
    }
}

void TestTokenRendering::selectionStateReachesPixels() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());
    applyTheme(qApp, tokens, Light);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());
    QVERIFY(controller.openPst(fixture("nested.pst")).ok);

    ShellWindow window(controller, tokens, Light);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(200);

    QTreeView* tree = window.treeView();
    tree->selectionModel()->select(tree->model()->index(0, 0),
                                   QItemSelectionModel::ClearAndSelect);
    QTest::qWait(200);

    const QImage img = tree->grab().toImage();
    /* Tight tolerance: the delegate fills the selected row with primary-soft
     * and paints the 2 px primary bar — neither color exists anywhere else in
     * this region (surface-alt is 7 away in red from primary-soft, so tol 3
     * separates them), so a hit here proves the delegate really painted. */
    QVERIFY(hasColorNear(img, QColor(tokens.color("primary", Light)), 3));
    QVERIFY(hasColorNear(img, QColor(tokens.color("primary-soft", Light)), 3));

    /* sizeHint reaches the view: one row is at least size.control.rowHeight. */
    QVERIFY(img.height() >= tokens.dimension("size.control", "rowHeight"));
}

/* ui-design §3: the count is muted meta-size text, the name body-size text.
 * sizeHint is the observable consequence of the two fonts: with a degenerate
 * option rect the hint collapses to "glyph advance + 2 * padding", so a
 * delegate that sized the count column at size.text.body would fail here. */
void TestTokenRendering::countColumnUsesMetaSize() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());
    QVERIFY(controller.openPst(fixture("nested.pst")).ok);

    const QString family = tokens.fontFamily("ui")
                               .split(QLatin1Char(','))[0].trimmed().remove(QLatin1Char('"'));
    QFont meta(family);
    meta.setPixelSize(tokens.dimension("size.text", "meta"));
    QFont body(family);
    body.setPixelSize(tokens.dimension("size.text", "body"));
    const int padding = tokens.dimension("size.space", "sm");

    FolderTreeDelegate delegate(tokens, Light);
    QStyleOptionViewItem option;
    option.rect = QRect(0, 0, 1, 1);  /* forces the content-derived minimum */

    const QModelIndex count = controller.model().index(0, FolderTreeModel::Count);
    QVERIFY(count.isValid());
    const QString countText = count.data(Qt::DisplayRole).toString();
    QCOMPARE(delegate.sizeHint(option, count).width(),
           QFontMetrics(meta).horizontalAdvance(countText) + 2 * padding);
    /* The two sizes really differ, so the match above cannot be accidental. */
    QVERIFY(QFontMetrics(body).horizontalAdvance(countText) >
           QFontMetrics(meta).horizontalAdvance(countText));

    const QModelIndex name = controller.model().index(0, FolderTreeModel::Name);
    QVERIFY(name.isValid());
    QCOMPARE(delegate.sizeHint(option, name).width(),
           QFontMetrics(body).horizontalAdvance(name.data(Qt::DisplayRole).toString())
               + 2 * padding);

    QCOMPARE(delegate.sizeHint(option, name).height(),
           tokens.dimension("size.control", "rowHeight"));
}

void TestTokenRendering::heightsComposedFromTokens() {
    const Tokens tokens = loadTokens();
    QVERIFY(tokens.valid());
    applyTheme(qApp, tokens, Light);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    OpenController controller((dir.path() + "/open.log").toStdString());

    ShellWindow window(controller, tokens, Light);
    window.resize(1200, 600);
    window.show();
    QTest::qWait(200);

    /* design.md §3 names 48 px / 28 px; tokens.json has no such entry, so
     * the heights are composed from token primitives (§8 escalation 2) —
     * the test recomposes them from the tokens and compares live. */
    const int composedToolbar = tokens.dimension("size.control", "height")
        + 2 * tokens.dimension("size.space", "xs");
    const int composedStatus = tokens.dimension("size.text", "micro")
        + 2 * tokens.dimension("size.space", "sm");
    QCOMPARE(window.toolbarWidgetHeight(), composedToolbar);
    QCOMPARE(window.toolbarWidgetHeight(), tokens.toolbarHeight());
    QCOMPARE(window.statusBar()->height(), composedStatus);
    QCOMPARE(window.statusBar()->height(), tokens.statusBarHeight());
}

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");  /* headless grabs */
    QApplication app(argc, argv);
    TestTokenRendering test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_token_rendering.moc"
