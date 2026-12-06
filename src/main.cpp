#include <QApplication>
#include <QIcon>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QScreen>
#include <QSettings>
#include <QStyleFactory>
#include <QTimer>
#include <cstdio>

#include "i18n.h"
#include "mainwindow.h"
#include "scriptview.h"
#include "theme.h"
#include "updater.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Owlio");
    QApplication::setApplicationName("Owlio");
    QApplication::setApplicationVersion(OWLIO_VERSION);
    QApplication::setStyle(ThemeManager::createStyle());
    QApplication::setWindowIcon(QIcon(":/owlio.png"));
    ThemeManager::instance().init();

    QCommandLineParser cli;
    cli.setApplicationDescription("Owlio, a screenwriting app");
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption pdfOpt("export-pdf", "Export the script to PDF and quit.", "out.pdf");
    QCommandLineOption shotOpt("screenshot", "Save a screenshot of the window and quit.", "image.png");
    QCommandLineOption themeOpt({"theme", "tema"}, "Force the theme for this run: light or dark.", "theme");
    QCommandLineOption langOpt({"language", "lang"}, "Interface language for this run: en or pt_BR.", "code");
    QCommandLineOption cardsOpt({"cards", "cartoes"}, "Open in the index cards view.");
    QCommandLineOption beatsOpt("beats", "Open in the beat board.");
    QCommandLineOption updatesOpt("check-updates", "Ask GitHub for the latest version, print it and quit.");
    for (const QCommandLineOption& o : {themeOpt, langOpt, cardsOpt, beatsOpt, pdfOpt, shotOpt, updatesOpt})
        cli.addOption(o);
    cli.addPositionalArgument("file", "A .fountain or .fdx script to open.");
    cli.process(app);

    i18n::install(app, cli.value(langOpt));

    // Sem janela: confere se o Owlio alcança o GitHub por HTTPS (o CI usa isto para provar que o
    // plugin de TLS foi junto no instalador). Sai com 0 se o GitHub respondeu qualquer coisa.
    if (cli.isSet(updatesOpt)) {
        Updater updater;
        QObject::connect(&updater, &Updater::stateChanged, &app, [&updater] {
            const Updater::State st = updater.state();
            if (st == Updater::State::Checking) return;
            if (st == Updater::State::Available) std::printf("New version: %s\n", qPrintable(updater.release().version));
            else if (st == Updater::State::UpToDate) std::printf("Up to date.\n");
            else std::printf("No answer: %s\n", qPrintable(updater.error()));
            QApplication::exit(updater.lastHttpStatus() > 0 ? 0 : 2);
        });
        updater.check();
        return app.exec();
    }

    if (cli.isSet(themeOpt)) {
        const QString t = cli.value(themeOpt).toLower();
        const bool dark = t == "dark" || t == "escuro";
        ThemeManager::instance().setMode(dark ? ThemeManager::Mode::Dark : ThemeManager::Mode::Light, false);
    }

    MainWindow w;
    const QStringList files = cli.positionalArguments();
    if (!files.isEmpty() && !w.openFile(files.first())) return 1;
    if (files.isEmpty() && !cli.isSet(pdfOpt) && !cli.isSet(shotOpt)) {
        QSettings s;
        const QString last = s.value("lastFile").toString();
        if (s.value("reopenLast", false).toBool() && !last.isEmpty() && QFileInfo::exists(last)) w.openFile(last);
    }

    if (cli.isSet(pdfOpt)) {
        bool ok = w.exportPdfTo(cli.value(pdfOpt));
        std::printf("%s\n", ok ? "PDF exported." : "Failed to export PDF.");
        return ok ? 0 : 1;
    }

    w.show();
    if (cli.isSet(cardsOpt)) w.setCardsMode(true);
    if (cli.isSet(beatsOpt)) w.setViewMode(MainWindow::ViewMode::Beats);
    if (!cli.isSet(shotOpt)) {
        QTimer::singleShot(0, &w, [&w] { w.offerRecovery(); });
        w.startUpdateChecks();
    }
    if (cli.isSet(shotOpt)) {
        const QString out = cli.value(shotOpt);
        QTimer::singleShot(1200, &w, [&w, out] {
            if (w.viewMode() == MainWindow::ViewMode::Script) w.view()->setFocus();
            QApplication::processEvents();
            w.grab().save(out);
            QApplication::exit(0);
        });
    }
    return app.exec();
}
