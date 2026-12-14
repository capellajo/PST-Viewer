/* main.cpp — application entry (§5.3): creates the app-data directory,
 * points the Rust index seam at the index DB, and shows the shell window. */
#include <cstdlib>
#include <filesystem>

#include <QApplication>
#include <QStandardPaths>

#include "open_controller.h"
#include "shell_window.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QStringLiteral(".");
    }
    std::filesystem::create_directories(dataDir.toStdString());

    /* The Rust seam in pst_open writes the index only when PST_INDEX_DB is
     * set (§5.3); the shell itself never touches the store. */
    if (getenv("PST_INDEX_DB") == nullptr) {
        setenv("PST_INDEX_DB", (dataDir + "/index.db").toUtf8().constData(), 1);
    }

    OpenController controller((dataDir + "/open.log").toStdString());
    ShellWindow window(controller);
    window.show();

    return app.exec();
}
