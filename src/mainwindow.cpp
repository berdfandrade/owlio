#include "mainwindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPageLayout>
#include <QPainter>
#include <QPdfWriter>
#include <QPlainTextEdit>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <QActionGroup>
#include <QScrollBar>
#include <QSet>
#include <QToolButton>
#include <algorithm>

#include <QProcess>
#include <QStackedWidget>

#include "avatars.h"
#include "beatboard.h"
#include "carddelegate.h"
#include "castdialog.h"
#include "characterdialog.h"
#include "dictionarydialog.h"
#include "fdx.h"
#include "fountain.h"
#include "i18n.h"
#include "imageio.h"
#include "pagepainter.h"
#include "plaintext.h"
#include "printdialog.h"
#include "relationmap.h"
#include "sceneboard.h"
#include "scriptview.h"
#include "settingsdialog.h"
#include "spellfixdialog.h"
#include "synopsisdialog.h"
#include "theme.h"
#include "timeline.h"
#include "titlepagedialog.h"
#include "updatebar.h"
#include "updater.h"
#include "versionbrowser.h"

namespace {
QString q(const std::u32string& s) { return QString::fromStdU32String(s); }
QString q(const std::string& s) { return QString::fromStdString(s); }
}  // namespace

// ------------------------------------------------------------ Localizar / substituir

class FindDialog : public QDialog {
    Q_OBJECT
public:
    FindDialog(Editor* ed, ScriptView* view, QWidget* parent) : QDialog(parent), ed_(ed), view_(view) {
        setWindowTitle(tr("Find and Replace"));
        auto* form = new QFormLayout;
        findEdit_ = new QLineEdit;
        replaceEdit_ = new QLineEdit;
        form->addRow(tr("Find:"), findEdit_);
        form->addRow(tr("Replace with:"), replaceEdit_);
        status_ = new QLabel;
        auto* prev = new QPushButton(tr("Previous"));
        auto* next = new QPushButton(tr("Next"));
        auto* rep = new QPushButton(tr("Replace"));
        auto* all = new QPushButton(tr("Replace All"));
        next->setDefault(true);
        auto* buttons = new QHBoxLayout;
        for (auto* b : {prev, next, rep, all}) buttons->addWidget(b);
        auto* lay = new QVBoxLayout(this);
        lay->addLayout(form);
        lay->addLayout(buttons);
        lay->addWidget(status_);

        connect(next, &QPushButton::clicked, this, [this] { run(ed_->find(query(), true)); });
        connect(prev, &QPushButton::clicked, this, [this] { run(ed_->find(query(), false)); });
        connect(rep, &QPushButton::clicked, this, [this] {
            run(ed_->replaceCurrent(query(), replaceEdit_->text().toStdU32String()));
        });
        connect(all, &QPushButton::clicked, this, [this] {
            int n = ed_->replaceAll(query(), replaceEdit_->text().toStdU32String());
            view_->refreshAfterExternalEdit();
            status_->setText(tr("%n replacement(s).", "", n));
        });
    }
    void activate() {
        if (ed_->hasSelection()) {
            auto [a, b] = ed_->selection();
            if (a.para == b.para)
                findEdit_->setText(q(ed_->doc().paragraphs[a.para].text.substr(a.off, b.off - a.off)));
        }
        show();
        raise();
        activateWindow();
        findEdit_->setFocus();
        findEdit_->selectAll();
    }

private:
    std::u32string query() const { return findEdit_->text().toStdU32String(); }
    void run(bool found) {
        status_->setText(found ? QString() : tr("Nothing found."));
        view_->refreshAfterExternalEdit();
    }
    Editor* ed_;
    ScriptView* view_;
    QLineEdit* findEdit_;
    QLineEdit* replaceEdit_;
    QLabel* status_;
};

// ------------------------------------------------------------ Janela principal

namespace {
Speller::Language spellLanguageFrom(const QString& key) {
    return key == "pt" ? Speller::Language::Portuguese : key == "en" ? Speller::Language::English : Speller::Language::Automatic;
}
}  // namespace

MainWindow::MainWindow() {
    view_ = new ScriptView(&editor_, this);
    board_ = new SceneBoard(&editor_, this);
    stack_ = new QStackedWidget(this);
    stack_->addWidget(view_);
    stack_->addWidget(board_);
    beats_ = new BeatBoardView(&editor_, this);
    stack_->addWidget(beats_);
    // Faixa de atualização em cima das telas (escondida até haver novidade).
    updater_ = new Updater(this);
    updateBar_ = new UpdateBar(*updater_);
    auto* central = new QWidget;
    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(updateBar_);
    centralLayout->addWidget(stack_, 1);
    setCentralWidget(central);
    connect(updateBar_, &UpdateBar::restartRequested, this, &MainWindow::installUpdate);
    connect(updater_, &Updater::stateChanged, this, [this] {
        const Updater::State st = updater_->state();
        if (st == Updater::State::Checking) return;
        if (manualUpdateCheck_) statusBar()->clearMessage();
        if (manualUpdateCheck_ && st == Updater::State::UpToDate)
            statusBar()->showMessage(tr("You have the latest version of Owlio (%1).").arg(QApplication::applicationVersion()), 5000);
        else if (manualUpdateCheck_ && st == Updater::State::Idle && !updater_->error().isEmpty())
            statusBar()->showMessage(tr("Could not check for updates: %1").arg(updater_->error()), 6000);
        manualUpdateCheck_ = false;
    });
    setAcceptDrops(true);
    dropHint_ = new QLabel(tr("Drop to open the script"), this);
    dropHint_->setObjectName("avisoSoltar");
    dropHint_->setAlignment(Qt::AlignCenter);
    dropHint_->setAttribute(Qt::WA_TransparentForMouseEvents);
    dropHint_->hide();
    connect(beats_, &BeatBoardView::changed, this, [this] { view_->refreshAfterExternalEdit(); });
    relations_ = new RelationMapView(&editor_, this);
    stack_->addWidget(relations_);
    connect(relations_, &RelationMapView::changed, this, [this] { view_->refreshAfterExternalEdit(); });
    connect(relations_, &RelationMapView::openSheet, this, &MainWindow::editCharacter);
    timeline_ = new TimelineView(&editor_, this);
    stack_->addWidget(timeline_);
    connect(timeline_, &TimelineView::changed, this, [this] { view_->refreshAfterExternalEdit(); });
    connect(timeline_, &TimelineView::openScene, this, [this](int para) {
        setViewMode(ViewMode::Script);
        view_->gotoParagraph(para);
        view_->setFocus();
    });

    connect(board_, &SceneBoard::openScene, this, [this](int para) {
        setCardsMode(false);
        view_->gotoParagraph(para);
    });
    connect(board_, &SceneBoard::moveRequested, this, [this](int from, int to) {
        const int now = editor_.moveScene(from, to);
        view_->refreshAfterExternalEdit();  // recarrega o quadro via documentChanged
        board_->selectScene(now);
        statusBar()->showMessage(tr("Scene %1 moved to position %2.").arg(from + 1).arg(now + 1), 2500);
    });
    connect(board_, &SceneBoard::editSynopsisRequested, this, &MainWindow::editSynopsis);
    connect(board_, &SceneBoard::selectionChanged, this, [this](int i) {
        const auto scenes = editor_.scenes();
        if (i < 0 || i >= static_cast<int>(scenes.size())) return;
        editor_.setCursor({scenes[i], 0});
        onCursorMoved();
    });
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowTabbedDocks);

    // Painel de cenas (navegador).
    sceneList_ = new QListWidget;
    sceneList_->setItemDelegate(new CardDelegate(CardDelegate::Scene, sceneList_));
    addDockWidget(Qt::LeftDockWidgetArea, makeDock(tr("Scenes"), "scenes", sceneList_));
    connect(sceneList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        if (viewMode() != ViewMode::Script && viewMode() != ViewMode::Cards) setViewMode(ViewMode::Script);
        if (cardsMode()) board_->selectScene(sceneList_->row(it));
        else view_->gotoParagraph(it->data(Qt::UserRole).toInt());
    });

    // Painel de personagens.
    charList_ = new QListWidget;
    auto* charDelegate = new CardDelegate(CardDelegate::Character, charList_);
    charList_->setItemDelegate(charDelegate);
    QDockWidget* charDock = makeDock(tr("Characters"), "characters", charList_);
    addDockWidget(Qt::LeftDockWidgetArea, charDock);
    // O olho mostra ou esconde as fotos (e as iniciais) da lista; a escolha fica nas configurações.
    QToolButton* avatarsButton = addDockButton(charDock, "olho", QString());
    avatarsButton->setAccessibleName(tr("Character photos"));
    auto showAvatars = [this, charDelegate, avatarsButton](bool on) {
        charDelegate->setShowAvatars(on);
        avatarsButton->setProperty("icone", on ? "olho" : "olho-fechado");
        avatarsButton->setIcon(ThemeManager::instance().icon(on ? "olho" : "olho-fechado",
                                                             ThemeManager::instance().colors().muted));
        avatarsButton->setToolTip(on ? tr("Hide character photos") : tr("Show character photos"));
        charList_->viewport()->update();
    };
    showAvatars(QSettings().value("showAvatars", true).toBool());
    connect(avatarsButton, &QToolButton::clicked, this, [charDelegate, showAvatars] {
        const bool on = !charDelegate->showAvatars();
        QSettings().setValue("showAvatars", on);
        showAvatars(on);
    });
    // O escritor não olha a lista o tempo todo: dá para escondê-la (Exibir › Personagens traz de volta).
    connect(addDockButton(charDock, "configuracoes", tr("Manage Characters")), &QToolButton::clicked, this,
            &MainWindow::showCast);
    connect(addDockButton(charDock, "menos", tr("Hide panel (View › Characters shows it again)")),
            &QToolButton::clicked, charDock, &QDockWidget::close);
    connect(charList_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem* it) { editCharacter(it->data(Qt::UserRole).toString()); });
    charList_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(charList_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QListWidgetItem* it = charList_->itemAt(pos);
        if (!it) return;
        const QString name = it->data(Qt::UserRole).toString();
        const bool hasPhoto = !editor_.doc().avatar(name.toStdU32String()).empty();
        QMenu menu(this);
        menu.addAction(tr("Open Character Sheet..."), this, [this, name] { editCharacter(name); });
        menu.addSeparator();
        menu.addAction(hasPhoto ? tr("Change Photo...") : tr("Choose Photo..."), this,
                       [this, name] { chooseAvatar(name); });
        menu.addAction(tr("Remove Photo"), this, [this, name] {
            editor_.setAvatar(name.toStdU32String(), {});
            view_->refreshAfterExternalEdit();
        })->setEnabled(hasPhoto);
        menu.addSeparator();
        menu.addAction(tr("Go to First Line"), this, [this, name] { gotoFirstLine(name); });
        menu.addSeparator();
        // Menu temporário: o ícone vai direto, sem entrar em actionIcons_ (a ação morre com o menu).
        menu.addAction(ThemeManager::instance().icon("elenco"), tr("Manage Characters..."), this, &MainWindow::showCast);
        menu.exec(charList_->viewport()->mapToGlobal(pos));
    });

    for (QListWidget* l : {sceneList_, charList_}) {
        l->setMouseTracking(true);
        l->viewport()->setAttribute(Qt::WA_Hover);
        l->setFrameShape(QFrame::NoFrame);
        l->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }

    // Barra de status.
    sceneLabel_ = new QLabel;
    pageLabel_ = new QLabel;
    wordLabel_ = new QLabel;
    statusBar()->setSizeGripEnabled(false);
    statusBar()->addPermanentWidget(sceneLabel_);
    statusBar()->addPermanentWidget(pageLabel_);
    statusBar()->addPermanentWidget(wordLabel_);

    buildActions();

    panelTimer_.setSingleShot(true);
    panelTimer_.setInterval(250);
    connect(&panelTimer_, &QTimer::timeout, this, &MainWindow::refreshPanels);
    recoveryTimer_.setInterval(20 * 1000);
    connect(&recoveryTimer_, &QTimer::timeout, this, &MainWindow::writeRecoveryNow);
    recoveryTimer_.start();
    connect(&autosaveTimer_, &QTimer::timeout, this, &MainWindow::autosaveNow);
    applySaveSettings();
    connect(view_, &ScriptView::documentChanged, this, &MainWindow::onDocumentChanged);
    connect(view_, &ScriptView::cursorMoved, this, &MainWindow::onCursorMoved);
    connect(&ThemeManager::instance(), &ThemeManager::changed, this, &MainWindow::refreshIcons);
    refreshIcons();

    QSettings s;
    restoreGeometry(s.value("geometry").toByteArray());
    restoreState(s.value("windowState").toByteArray());
    view_->setZoom(s.value("zoom", 1.0).toDouble());
    sceneNumsAct_->setChecked(s.value("sceneNumbers", false).toBool());
    view_->setSpellCheck(s.value("spellCheck", true).toBool());
    view_->setSpellLanguage(spellLanguageFrom(s.value("spellLanguage", "auto").toString()));
    syncSidebarAction();
    if (!s.contains("geometry")) {
        resize(1320, 900);
        resizeDocks({findChild<QDockWidget*>("scenes")}, {290}, Qt::Horizontal);
    }

    editor_.setScriptLanguage(i18n::scriptLanguage());
    editor_.setPaper(QSettings().value("paper", "letter").toString() == "a4" ? Paper::A4 : Paper::Letter);
    newFile();
    view_->setFocus();
}

QDockWidget* MainWindow::makeDock(const QString& title, const QString& objectName, QWidget* content) {
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(objectName);
    auto* label = new QLabel(title.toUpper());
    label->setObjectName("tituloPainel");
    QFont f = label->font();
    f.setLetterSpacing(QFont::AbsoluteSpacing, 1.2);
    label->setFont(f);
    // Cabeçalho: título à esquerda; botões do painel (addDockButton) à direita.
    auto* header = new QWidget;
    header->setObjectName("cabecalhoPainel");
    header->setAttribute(Qt::WA_StyledBackground);
    auto* row = new QHBoxLayout(header);
    row->setContentsMargins(0, 6, 10, 0);
    row->setSpacing(2);
    row->addWidget(label, 1);
    dock->setTitleBarWidget(header);
    dock->setWidget(content);
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    return dock;
}

QToolButton* MainWindow::addDockButton(QDockWidget* dock, const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName("botaoPainel");
    b->setProperty("icone", icon);
    b->setToolTip(tip);
    b->setIconSize(QSize(15, 15));
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoRaise(true);
    b->setIcon(ThemeManager::instance().icon(icon, ThemeManager::instance().colors().muted));
    dock->titleBarWidget()->layout()->addWidget(b);
    return b;
}

QAction* MainWindow::iconAction(QAction* a, const QString& icon) {
    actionIcons_.append({a, icon});
    return a;
}

void MainWindow::refreshIcons() {
    ThemeManager& tm = ThemeManager::instance();
    if (themeToggleAct_) themeToggleAct_->setIcon(tm.icon(tm.colors().dark ? "claro" : "escuro"));
    // Cabeçalhos dos painéis têm fonte própria (espaçamento entre letras): acompanham a da interface.
    for (QLabel* h : findChildren<QLabel*>("tituloPainel")) {
        QFont f = QApplication::font();
        f.setLetterSpacing(QFont::AbsoluteSpacing, 1.2);
        h->setFont(f);
    }
    for (QToolButton* b : findChildren<QToolButton*>("botaoPainel"))
        b->setIcon(tm.icon(b->property("icone").toString(), tm.colors().muted));
    actionIcons_.removeIf([](const auto& entry) { return entry.first.isNull(); });
    for (const auto& [action, icon] : actionIcons_) {
        QColor color;
        if (action->property("primario").toBool()) color = tm.colors().accentText;
        action->setIcon(tm.icon(icon, color));
    }
    static const char* elementIcons[] = {"el-cabecalho", "el-acao", "el-personagem",
                                         "el-parentetico", "el-dialogo", "el-transicao"};
    for (int i = 0; i < kElementCount; ++i) {
        QIcon ic = tm.icon(elementIcons[i], tm.colors().muted);
        if (elementCombo_) elementCombo_->setItemIcon(i, ic);
        if (i < elementActions_.size()) elementActions_[i]->setIcon(ic);
    }
    panelTimer_.start();
}

void MainWindow::buildActions() {
    // ---- Arquivo
    QMenu* file = menuBar()->addMenu(tr("&File"));
    QAction* newAct = iconAction(file->addAction(tr("&New"), this, &MainWindow::newFile), "novo");
    newAct->setShortcut(QKeySequence::New);
    QAction* openAct = iconAction(file->addAction(tr("&Open..."), this, &MainWindow::open), "abrir");
    openAct->setShortcut(QKeySequence::Open);
    QAction* saveAct = iconAction(file->addAction(tr("&Save"), this, &MainWindow::save), "salvar");
    saveAct->setShortcut(QKeySequence::Save);
    QAction* saveAsAct = iconAction(file->addAction(tr("Save &As..."), this, &MainWindow::saveAs), "salvar-como");
    saveAsAct->setShortcut(QKeySequence::SaveAs);
    file->addSeparator();
    QAction* pdfAct = iconAction(file->addAction(tr("Export &PDF..."), this, &MainWindow::exportPdf), "pdf");
    pdfAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    iconAction(file->addAction(tr("Export to Final Draft (.fdx)..."), this, &MainWindow::exportFdx), "exportar");
    QAction* printAct = iconAction(file->addAction(tr("&Print..."), this, &MainWindow::print), "imprimir");
    printAct->setShortcut(QKeySequence::Print);
    file->addSeparator();
    QAction* versionsAct = iconAction(file->addAction(tr("&Versions..."), this, &MainWindow::browseVersions), "historico");
    versionsAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H));
    iconAction(file->addAction(tr("Open &Backup File..."), this, &MainWindow::browseBackups), "abrir");
    file->addSeparator();
    iconAction(file->addAction(tr("&Quit"), this, &QWidget::close), "sair")->setShortcut(QKeySequence::Quit);

    // ---- Editar
    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    undoAct_ = iconAction(edit->addAction(tr("&Undo"), view_, &ScriptView::undo), "desfazer");
    undoAct_->setShortcut(QKeySequence::Undo);
    redoAct_ = iconAction(edit->addAction(tr("&Redo"), view_, &ScriptView::redo), "refazer");
    redoAct_->setShortcuts({QKeySequence::Redo, QKeySequence(Qt::CTRL | Qt::Key_Y)});
    edit->addSeparator();
    // No Beat Board, colar cria beats e "selecionar tudo" seleciona os beats; nos cartões não há texto.
    iconAction(edit->addAction(tr("Cu&t"), this, [this] { if (viewMode() == ViewMode::Script) view_->cut(); }),
               "recortar")->setShortcut(QKeySequence::Cut);
    iconAction(edit->addAction(tr("&Copy"), this, [this] { if (viewMode() == ViewMode::Script) view_->copy(); }),
               "copiar")->setShortcut(QKeySequence::Copy);
    iconAction(edit->addAction(tr("&Paste"), this, [this] {
        if (viewMode() == ViewMode::Beats) beats_->pasteFromClipboard();
        else if (viewMode() == ViewMode::Script) view_->paste();
    }), "colar")->setShortcut(QKeySequence::Paste);
    iconAction(edit->addAction(tr("Select &All"), this, [this] {
        if (viewMode() == ViewMode::Beats) beats_->selectAllBeats();
        else if (viewMode() == ViewMode::Script) view_->selectAll();
    }), "selecionar")->setShortcut(QKeySequence::SelectAll);
    edit->addSeparator();
    QAction* findAct = iconAction(edit->addAction(tr("&Find and Replace..."), this, &MainWindow::showFind), "localizar");
    findAct->setShortcut(QKeySequence::Find);
    QAction* spellAct = iconAction(edit->addAction(tr("&Correct Spelling..."), this, &MainWindow::correctSpelling), "ortografia");
    spellAct->setShortcut(QKeySequence(Qt::Key_F7));  // o atalho de ortografia de outros editores
    spellAct->setObjectName("corrigirOrtografia");
    iconAction(edit->addAction(tr("Script &Dictionary..."), this, &MainWindow::showDictionary), "fonte");
    edit->addSeparator();
    QAction* settingsAct = iconAction(edit->addAction(tr("Se&ttings..."), this, &MainWindow::showSettings), "configuracoes");
    settingsAct->setShortcuts({QKeySequence::Preferences, QKeySequence(Qt::CTRL | Qt::Key_Comma)});
    settingsAct->setMenuRole(QAction::PreferencesRole);

    // ---- Formatar (elementos)
    QMenu* fmt = menuBar()->addMenu(tr("F&ormat"));
    auto* elementGroup = new QActionGroup(this);
    for (int i = 0; i < kElementCount; ++i) {
        Element e = static_cast<Element>(i);
        QAction* a = fmt->addAction(i18n::elementLabel(e), this, [this, e] { view_->setElement(e); });
        a->setShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)));
        a->setCheckable(true);
        elementGroup->addAction(a);
        elementActions_.append(a);
    }
    fmt->addSeparator();
    boldAct_ = iconAction(fmt->addAction(tr("&Bold"), this, [this] { view_->toggleStyle(kBold); }), "negrito");
    boldAct_->setShortcut(QKeySequence::Bold);
    boldAct_->setCheckable(true);
    boldAct_->setObjectName("negrito");
    italicAct_ = iconAction(fmt->addAction(tr("&Italic"), this, [this] { view_->toggleStyle(kItalic); }), "italico");
    italicAct_->setShortcut(QKeySequence::Italic);
    italicAct_->setCheckable(true);
    italicAct_->setObjectName("italico");
    underlineAct_ = iconAction(fmt->addAction(tr("&Underline"), this, [this] { view_->toggleStyle(kUnderline); }),
                               "sublinhado");
    underlineAct_->setShortcut(QKeySequence::Underline);
    underlineAct_->setCheckable(true);
    underlineAct_->setObjectName("sublinhado");
    fmt->addSeparator();
    dualAct_ = iconAction(fmt->addAction(tr("&Dual Dialogue"), this, [this] {
        if (!view_->toggleDualDialogue())
            statusBar()->showMessage(tr("Dual dialogue needs two speeches in a row: put the cursor in one of them."),
                                     4000);
        onCursorMoved();
    }), "dialogo-duplo");
    dualAct_->setCheckable(true);
    dualAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
    dualAct_->setToolTip(tr("Puts this speech side by side with the one before it"));

    // ---- Documento
    QMenu* docMenu = menuBar()->addMenu(tr("&Document"));
    QAction* titleAct = iconAction(docMenu->addAction(tr("&Title Page..."), this, &MainWindow::editTitlePage), "rosto");
    QAction* castAct = iconAction(docMenu->addAction(tr("&Characters..."), this, &MainWindow::showCast), "elenco");
    castAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K));
    docMenu->addSeparator();
    sceneNumsAct_ = iconAction(docMenu->addAction(tr("&Number Scenes")), "numerar");
    sceneNumsAct_->setCheckable(true);
    connect(sceneNumsAct_, &QAction::toggled, this, [this](bool on) {
        view_->setSceneNumbers(on);
        QSettings().setValue("sceneNumbers", on);
    });

    // ---- Exibir
    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));
    auto* modeGroup = new QActionGroup(this);
    scriptModeAct_ = iconAction(viewMenu->addAction(tr("&Script")), "roteiro");
    scriptModeAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R));
    scriptModeAct_->setToolTip(tr("Script  (Ctrl+Shift+R)"));
    cardsModeAct_ = iconAction(viewMenu->addAction(tr("&Cards")), "cartoes");
    cardsModeAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    cardsModeAct_->setToolTip(tr("Scenes as index cards  (Ctrl+Shift+C)"));
    beatsModeAct_ = iconAction(viewMenu->addAction(tr("&Beat Board")), "quadro");
    beatsModeAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B));
    beatsModeAct_->setToolTip(tr("Free board for ideas, with images and flow lines  (Ctrl+Shift+B)"));
    relationsModeAct_ = iconAction(viewMenu->addAction(tr("&Relationships")), "relacoes");
    relationsModeAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M));
    relationsModeAct_->setToolTip(tr("Map of how the characters are connected  (Ctrl+Shift+M)"));
    timelineModeAct_ = iconAction(viewMenu->addAction(tr("&Timeline")), "linha-tempo");
    timelineModeAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
    timelineModeAct_->setToolTip(tr("Timeline of the film: acts, scenes and who is in each one  (Ctrl+Shift+L)"));
    for (QAction* a : {scriptModeAct_, cardsModeAct_, beatsModeAct_, relationsModeAct_, timelineModeAct_}) {
        a->setCheckable(true);
        modeGroup->addAction(a);
    }
    scriptModeAct_->setChecked(true);
    connect(scriptModeAct_, &QAction::triggered, this, [this] { setCardsMode(false); });
    connect(cardsModeAct_, &QAction::triggered, this, [this] { setCardsMode(true); });
    connect(beatsModeAct_, &QAction::triggered, this, [this] { setViewMode(ViewMode::Beats); });
    connect(relationsModeAct_, &QAction::triggered, this, [this] { setViewMode(ViewMode::Relations); });
    connect(timelineModeAct_, &QAction::triggered, this, [this] { setViewMode(ViewMode::Timeline); });
    viewMenu->addSeparator();
    QMenu* themeMenu = viewMenu->addMenu(tr("&Theme"));
    iconAction(themeMenu->menuAction(), "tema");
    auto* themeGroup = new QActionGroup(this);
    const std::tuple<QString, ThemeManager::Mode, const char*> modes[] = {
        {tr("Follow System"), ThemeManager::Mode::System, "sistema"},
        {tr("Light"), ThemeManager::Mode::Light, "claro"},
        {tr("Dark"), ThemeManager::Mode::Dark, "escuro"}};
    for (const auto& [label, mode, icon] : modes) {
        QAction* a = iconAction(themeMenu->addAction(label, this, [mode] { ThemeManager::instance().setMode(mode); }),
                                icon);
        a->setCheckable(true);
        a->setChecked(ThemeManager::instance().mode() == mode);
        a->setData(static_cast<int>(mode));
        themeGroup->addAction(a);
    }
    connect(&ThemeManager::instance(), &ThemeManager::changed, themeMenu, [themeGroup] {
        for (QAction* a : themeGroup->actions())
            a->setChecked(a->data().toInt() == static_cast<int>(ThemeManager::instance().mode()));
    });
    QAction* focusAct = iconAction(viewMenu->addAction(tr("&Focus Mode")), "foco");
    focusAct->setCheckable(true);
    focusAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
    focusAct->setToolTip(tr("Focus mode — dims everything except the current passage (Ctrl+Shift+F)"));
    connect(focusAct, &QAction::toggled, view_, &ScriptView::setFocusMode);
    viewMenu->addSeparator();
    iconAction(viewMenu->addAction(tr("Zoom In"), view_, &ScriptView::zoomIn), "zoom-mais")
        ->setShortcuts({QKeySequence::ZoomIn, QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    iconAction(viewMenu->addAction(tr("Zoom Out"), view_, &ScriptView::zoomOut), "zoom-menos")
        ->setShortcut(QKeySequence::ZoomOut);
    iconAction(viewMenu->addAction(tr("Zoom 100%"), view_, &ScriptView::zoomReset), "zoom-100")
        ->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    viewMenu->addSeparator();

    // Barra lateral: um botão esconde ou mostra os dois painéis; cada um também tem o seu item.
    sidebarAct_ = iconAction(viewMenu->addAction(tr("Show &Sidebar")), "painel");
    sidebarAct_->setCheckable(true);
    sidebarAct_->setChecked(true);
    sidebarAct_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Backslash));
    connect(sidebarAct_, &QAction::triggered, this, &MainWindow::setSidebarVisible);
    for (QDockWidget* d : findChildren<QDockWidget*>()) {
        QAction* a = d->toggleViewAction();
        iconAction(a, d->objectName() == "scenes" ? "cenas" : "personagens");
        viewMenu->addAction(a);
        connect(d, &QDockWidget::visibilityChanged, this, &MainWindow::syncSidebarAction);
    }

    // ---- Ajuda
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    iconAction(help->addAction(tr("&Keyboard Shortcuts"), this, &MainWindow::showShortcuts), "teclado")
        ->setShortcut(QKeySequence::HelpContents);
    iconAction(help->addAction(tr("Check for &Updates..."), this, [this] {
        // Já baixando ou pronta: a faixa diz em que pé está.
        if (updater_->state() == Updater::State::Downloading || updater_->state() == Updater::State::Ready) {
            updateBar_->show();
            return;
        }
        manualUpdateCheck_ = true;
        statusBar()->showMessage(tr("Checking for updates…"));
        updater_->check();
    }), "atualizar");
    iconAction(help->addAction(tr("&About Owlio"), this, &MainWindow::about), "sobre")
        ->setMenuRole(QAction::AboutRole);

    // ---- Cantos da barra de menus: a marca à esquerda, atalhos rápidos à direita.
    auto* brand = new QLabel;
    brand->setObjectName("marca");
    brand->setPixmap(QIcon(":/owlio.png").pixmap(QSize(20, 20), devicePixelRatio()));
    brand->setToolTip(QStringLiteral("Owlio"));
    menuBar()->setCornerWidget(brand, Qt::TopLeftCorner);
    auto* quick = new QWidget;
    quick->setObjectName("cantoMenu");
    auto* ql = new QHBoxLayout(quick);
    ql->setContentsMargins(0, 0, 6, 0);
    ql->setSpacing(2);
    QAction* themeToggle = new QAction(tr("Switch Between Light and Dark"), this);
    connect(themeToggle, &QAction::triggered, this, [] {
        ThemeManager& tm = ThemeManager::instance();
        tm.setMode(tm.colors().dark ? ThemeManager::Mode::Light : ThemeManager::Mode::Dark);
    });
    themeToggleAct_ = themeToggle;
    for (QAction* a : {themeToggle, settingsAct}) {
        auto* b = new QToolButton;
        b->setObjectName("botaoMenu");
        b->setDefaultAction(a);
        b->setIconSize(QSize(16, 16));
        b->setAutoRaise(true);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setCursor(Qt::PointingHandCursor);
        ql->addWidget(b);
    }
    menuBar()->setCornerWidget(quick, Qt::TopRightCorner);

    // ---- Barra de ferramentas
    QToolBar* tb = addToolBar(tr("Main"));
    tb->setObjectName("main");
    tb->setMovable(false);
    tb->setFloatable(false);
    tb->setIconSize(QSize(18, 18));
    tb->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tb->setContextMenuPolicy(Qt::PreventContextMenu);
    auto tip = [](QAction* a, const QString& text) {
        a->setToolTip(QString("%1  <span style='opacity:.6'>%2</span>")
                          .arg(text, a->shortcut().toString(QKeySequence::NativeText)));
    };
    tip(newAct, tr("New script"));
    tip(openAct, tr("Open"));
    tip(saveAct, tr("Save"));
    tip(versionsAct, tr("Versions: go back in time to any saved version"));
    tip(undoAct_, tr("Undo"));
    tip(redoAct_, tr("Redo"));
    tip(findAct, tr("Find and Replace"));
    tip(spellAct, tr("Correct every spelling mistake in the script"));
    tip(boldAct_, tr("Bold"));
    tip(italicAct_, tr("Italic"));
    tip(underlineAct_, tr("Underline"));
    tip(sidebarAct_, tr("Show or hide the sidebar"));
    tb->addAction(sidebarAct_);
    tb->addSeparator();
    for (QAction* a : {newAct, openAct, saveAct, versionsAct}) tb->addAction(a);
    tb->addSeparator();
    tb->addAction(undoAct_);
    tb->addAction(redoAct_);
    tb->addSeparator();
    for (QAction* a : {scriptModeAct_, cardsModeAct_, beatsModeAct_, relationsModeAct_, timelineModeAct_}) {
        tb->addAction(a);
        if (auto* b = qobject_cast<QToolButton*>(tb->widgetForAction(a))) {
            b->setObjectName("segmento");
            b->setToolButtonStyle(Qt::ToolButtonIconOnly);  // o nome fica na dica
        }
    }
    tb->addSeparator();

    elementCombo_ = new QComboBox;
    elementCombo_->setToolTip(tr("Element of the current paragraph (Ctrl+1 … Ctrl+6)"));
    elementCombo_->setIconSize(QSize(16, 16));
    elementCombo_->setMinimumWidth(170);
    for (int i = 0; i < kElementCount; ++i)
        elementCombo_->addItem(i18n::elementLabel(static_cast<Element>(i)));
    elementCombo_->setFocusPolicy(Qt::NoFocus);
    connect(elementCombo_, &QComboBox::activated, this,
            [this](int i) { view_->setElement(static_cast<Element>(i)); });
    elementComboAct_ = tb->addWidget(elementCombo_);
    tb->addAction(boldAct_);
    tb->addAction(italicAct_);
    tb->addAction(underlineAct_);

    auto* spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);

    tb->addAction(findAct);
    tb->addAction(spellAct);
    tb->addAction(focusAct);
    tb->addSeparator();
    tb->addAction(titleAct);
    qobject_cast<QToolButton*>(tb->widgetForAction(titleAct))->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    titleAct->setIconText(tr("Title Page"));

    QAction* pdfTb = new QAction(tr("Export PDF"), this);
    pdfTb->setProperty("primario", true);
    pdfTb->setToolTip(tr("Export PDF  (Ctrl+Shift+E)"));
    connect(pdfTb, &QAction::triggered, this, &MainWindow::exportPdf);
    iconAction(pdfTb, "pdf");
    tb->addAction(pdfTb);
    if (auto* b = qobject_cast<QToolButton*>(tb->widgetForAction(pdfTb))) {
        b->setObjectName("primario");
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }

    // Zoom discreto na barra de status.
    zoomCombo_ = new QComboBox;
    zoomCombo_->setObjectName("plano");
    for (int z : {75, 100, 125, 150, 175, 200}) zoomCombo_->addItem(QString("%1%").arg(z), z / 100.0);
    zoomCombo_->setFocusPolicy(Qt::NoFocus);
    zoomCombo_->setToolTip(tr("Zoom (Ctrl+mouse wheel)"));
    connect(zoomCombo_, &QComboBox::activated, this,
            [this](int i) { view_->setZoom(zoomCombo_->itemData(i).toDouble()); });
    connect(view_, &ScriptView::zoomChanged, this, [this](double z) {
        QString t = QString("%1%").arg(qRound(z * 100));
        zoomCombo_->setPlaceholderText(t);
        zoomCombo_->setCurrentIndex(zoomCombo_->findText(t));
    });
    zoomCombo_->setCurrentIndex(1);
    statusBar()->addPermanentWidget(zoomCombo_);
}


void MainWindow::setSidebarVisible(bool visible) {
    for (QDockWidget* d : findChildren<QDockWidget*>()) d->setVisible(visible);
    sidebarAct_->setChecked(visible);
}

bool MainWindow::sidebarVisible() const {
    for (QDockWidget* d : findChildren<QDockWidget*>())
        if (!d->isHidden()) return true;
    return false;
}

void MainWindow::syncSidebarAction() {
    if (sidebarAct_) sidebarAct_->setChecked(sidebarVisible());
}

// ------------------------------------------------------------ arquivos

bool MainWindow::maybeSave() {
    if (!editor_.modified()) return true;
    // Enquanto a pergunta está aberta, o salvamento automático não grava por cima do arquivo:
    // o usuário pode estar prestes a descartar essas alterações.
    const QScopedValueRollback<bool> asking(askingToSave_, true);
    QMessageBox box(QMessageBox::Warning, tr("Owlio"), tr("The script has unsaved changes."), QMessageBox::NoButton,
                    this);
    box.setInformativeText(tr("Do you want to save them before closing?"));
    QPushButton* discard = box.addButton(tr("Don't Save"), QMessageBox::DestructiveRole);
    QPushButton* cancel = box.addButton(QMessageBox::Cancel);
    QPushButton* saveBtn = box.addButton(QMessageBox::Save);
    // Largura pelo texto: o estilo dos botões cortava "Close without Saving".
    for (QPushButton* b : {discard, cancel, saveBtn})
        b->setMinimumWidth(b->fontMetrics().horizontalAdvance(b->text()) + b->iconSize().width() + 56);
    box.setDefaultButton(saveBtn);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() == saveBtn) return save();
    return box.clickedButton() == discard;
}

void MainWindow::newFile() {
    if (!maybeSave()) return;
    Document d;
    d.paragraphs.push_back({Element::SceneHeading, U""});
    editor_.setDocument(d);
    path_.clear();
    clearRecovery();
    view_->refresh();
    updateTitle();
}

void MainWindow::open() {
    if (!maybeSave()) return;
    QSettings s;
    QString p = QFileDialog::getOpenFileName(
        this, tr("Open Script"), s.value("lastDir").toString(),
        tr("Scripts (*.fountain *.fdx *.txt *.spmd);;Fountain (*.fountain);;Final Draft (*.fdx);;All files (*)"));
    if (!p.isEmpty()) openFile(p);
}

bool MainWindow::openFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::critical(this, tr("Error"), tr("Could not open %1:\n%2").arg(path, f.errorString()));
        return false;
    }
    const std::string data = f.readAll().toStdString();
    Document d = path.endsWith(".fdx", Qt::CaseInsensitive) ? parseFdx(data) : parseFountain(data);
    editor_.setDocument(std::move(d));
    path_ = path;
    clearRecovery();
    QSettings().setValue("lastDir", QFileInfo(path).absolutePath());
    view_->refresh();
    updateTitle();
    statusBar()->showMessage(tr("Opened: %1").arg(QFileInfo(path).fileName()), 3000);
    return true;
}

std::string MainWindow::serialize(const QString& path) const {
    return path.endsWith(".fdx", Qt::CaseInsensitive) ? writeFdx(editor_.doc()) : writeFountain(editor_.doc());
}

bool MainWindow::writeTo(const QString& path, bool quiet) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (quiet) statusBar()->showMessage(tr("Could not save %1: %2").arg(path, f.errorString()), 6000);
        else QMessageBox::critical(this, tr("Error"), tr("Could not save %1:\n%2").arg(path, f.errorString()));
        return false;
    }
    const std::string data = serialize(path);
    const bool complete = f.write(data.data(), static_cast<qint64>(data.size())) == static_cast<qint64>(data.size());
    if (!complete) f.cancelWriting();  // disco cheio ou erro: o arquivo antigo fica intacto
    if (!complete || !f.commit()) {
        if (quiet) statusBar()->showMessage(tr("Failed to write %1.").arg(path), 6000);
        else QMessageBox::critical(this, tr("Error"), tr("Failed to write %1.").arg(path));
        return false;
    }
    return true;
}

bool MainWindow::save() {
    if (path_.isEmpty()) return saveAs();
    return saveNow(false);
}

bool MainWindow::saveNow(bool automatic) {
    if (path_.isEmpty() || !writeTo(path_, automatic)) return false;
    editor_.markSaved();
    clearRecovery();
    if (QSettings().value("keepBackups", true).toBool())
        autosave::backup(path_, QByteArray::fromStdString(serialize(path_)), automatic);
    updateTitle();
    statusBar()->showMessage(automatic ? tr("Saved automatically.") : tr("Saved."), 2000);
    return true;
}

// ------------------------------------------------------------ salvamento automático e recuperação

void MainWindow::applySaveSettings() {
    const int minutes = QSettings().value("autosaveMinutes", 5).toInt();
    if (minutes > 0) autosaveTimer_.start(minutes * 60 * 1000);
    else autosaveTimer_.stop();
}

void MainWindow::autosaveNow() {
    // Só salva no próprio arquivo quando ele já existe; sem título, fica a cópia de recuperação.
    if (editor_.modified() && !path_.isEmpty() && !askingToSave_) saveNow(true);
}

void MainWindow::writeRecoveryNow() {
    if (!editor_.modified()) {
        if (recoveryRevision_ >= 0) clearRecovery();
        return;
    }
    if (editor_.revision() == recoveryRevision_) return;
    session_.write(QByteArray::fromStdString(writeFountain(editor_.doc())), path_);
    recoveryRevision_ = editor_.revision();
}

void MainWindow::clearRecovery() {
    session_.clear();
    recoveryRevision_ = -1;
}

void MainWindow::offerRecovery() {
    for (const autosave::Recovery& r : autosave::orphans()) {
        const QString name = r.originalPath.isEmpty() ? tr("an untitled script") : QFileInfo(r.originalPath).fileName();
        QMessageBox box(QMessageBox::Warning, tr("Recover Unsaved Changes"),
                        tr("Owlio closed before saving your changes to %1.").arg(name), QMessageBox::NoButton, this);
        box.setInformativeText(tr("The last copy was kept on %1. Do you want to recover it?")
                                   .arg(QLocale().toString(r.when, QLocale::ShortFormat)));
        QPushButton* recoverBtn = box.addButton(tr("Recover"), QMessageBox::AcceptRole);
        QPushButton* discardBtn = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
        box.addButton(tr("Decide Later"), QMessageBox::RejectRole);
        box.setDefaultButton(recoverBtn);
        box.exec();
        if (box.clickedButton() == recoverBtn) {
            if (!maybeSave()) return;
            recover(r);
            return;  // uma janela, um roteiro: as outras cópias ficam para o próximo início
        }
        if (box.clickedButton() != discardBtn) return;
        autosave::discard(r);
    }
}

void MainWindow::recover(const autosave::Recovery& r) {
    QFile f(r.file);
    if (!f.open(QIODevice::ReadOnly)) return;
    editor_.setDocument(parseFountain(f.readAll().toStdString()));
    f.close();
    path_ = r.originalPath;
    editor_.markModified();  // ainda não foi salvo no arquivo original
    autosave::discard(r);
    recoveryRevision_ = -1;
    writeRecoveryNow();  // a cópia agora pertence a esta janela
    view_->refresh();
    updateTitle();
    statusBar()->showMessage(tr("Changes recovered. Save to keep them."), 5000);
}

void MainWindow::browseVersions() {
    const int page = editor_.layout().pageOfPara(editor_.cursor().para);
    const QString name = path_.isEmpty() ? tr("Untitled") : QFileInfo(path_).fileName();
    VersionBrowser dlg(editor_, name, VersionBrowser::versionsOf(path_), page, this);
    if (QSettings().value("versionsFullScreen", false).toBool()) dlg.setWindowState(Qt::WindowFullScreen);
    else dlg.cover(centralWidget());
    if (dlg.exec() != QDialog::Accepted || dlg.selected() == 0) return;
    editor_.restoreContent(dlg.selectedDocument());
    view_->refreshAfterExternalEdit();
    statusBar()->showMessage(tr("Restored the version from %1. Ctrl+Z undoes it.").arg(dlg.label(dlg.selected())), 8000);
}

void MainWindow::browseBackups() {
    QString dir = path_.isEmpty() ? autosave::backupRoot() : autosave::backupDir(path_);
    if (!QFileInfo::exists(dir)) dir = autosave::backupRoot();
    QDir().mkpath(dir);
    const QString p = QFileDialog::getOpenFileName(this, tr("Open a Backup"), dir,
                                                   tr("Scripts (*.fountain *.fdx);;All files (*)"));
    if (p.isEmpty() || !maybeSave() || !openFile(p)) return;
    // Abre como cópia sem título, para não sobrescrever o backup ao salvar.
    path_.clear();
    editor_.markModified();
    updateTitle();
    statusBar()->showMessage(tr("Opened a copy of the backup. Use Save As to keep it."), 6000);
}

// Caminho sugerido para salvar ou exportar, sem extensão: ao lado do roteiro aberto ou, sem arquivo,
// na última pasta usada (na primeira vez, em Documentos, e nunca na raiz do disco).
QString MainWindow::suggestedBase() const {
    if (!path_.isEmpty()) return QFileInfo(path_).absolutePath() + "/" + QFileInfo(path_).completeBaseName();
    QString dir = QSettings().value("lastDir").toString();
    if (dir.isEmpty() || !QDir(dir).exists())
        dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return dir + "/" + tr("script");
}

bool MainWindow::saveAs() {
    QString p = QFileDialog::getSaveFileName(this, tr("Save Script"), path_.isEmpty() ? suggestedBase() + ".fountain" : path_,
                                             tr("Fountain (*.fountain);;Final Draft (*.fdx)"));
    if (p.isEmpty()) return false;
    if (!p.endsWith(".fountain", Qt::CaseInsensitive) && !p.endsWith(".fdx", Qt::CaseInsensitive))
        p += ".fountain";
    // O roteiro só passa a ser `p` depois de gravado: se falhar, continua ligado ao arquivo de antes.
    const QString previous = path_;
    path_ = p;
    if (!saveNow(false)) {
        path_ = previous;
        updateTitle();
        return false;
    }
    QSettings().setValue("lastDir", QFileInfo(p).absolutePath());
    return true;
}

void MainWindow::exportFdx() {
    QString p = QFileDialog::getSaveFileName(this, tr("Export to Final Draft"), suggestedBase() + ".fdx",
                                             tr("Final Draft (*.fdx)"));
    if (p.isEmpty()) return;
    if (!p.endsWith(".fdx", Qt::CaseInsensitive)) p += ".fdx";
    if (writeTo(p)) statusBar()->showMessage(tr("Exported: %1").arg(QFileInfo(p).fileName()), 4000);
}

QString MainWindow::suggestedPdfPath() const { return suggestedBase() + ".pdf"; }

void MainWindow::openPrintDialog(bool pdf) {
    PrintDialog dlg(editor_, pdf ? PrintDialog::Target::Pdf : PrintDialog::Target::Printer, suggestedPdfPath(),
                    view_->sceneNumbers(), this);
    dlg.resize(1100, 720);
    if (dlg.exec() != QDialog::Accepted) return;
    if (!dlg.exportedPath().isEmpty())
        statusBar()->showMessage(tr("PDF exported: %1").arg(QFileInfo(dlg.exportedPath()).fileName()), 5000);
    else
        statusBar()->showMessage(tr("Sent to the printer."), 4000);
}

void MainWindow::exportPdf() { openPrintDialog(true); }
void MainWindow::print() { openPrintDialog(false); }

bool MainWindow::exportPdfTo(const QString& p) {
    QPdfWriter w(p);
    w.setResolution(1200);
    w.setPageLayout(pageLayoutFor(editor_.layoutOptions().paper));
    w.setTitle(q(editor_.doc().titleValue("Title")));
    w.setCreator("Owlio");
    PrintOptions opt;
    opt.sceneNumbers = view_->sceneNumbers();
    return renderScript(w, w.resolution(), editor_, opt);
}

// ------------------------------------------------------------ diálogos

void MainWindow::editTitlePage() {
    TitlePageDialog dlg(editor_.doc(), editor_.layoutOptions().paper, this);
    dlg.resize(980, 660);
    if (dlg.exec() != QDialog::Accepted) return;
    for (const auto& [key, value] : dlg.values()) editor_.setTitleValue(key, value);
    updateTitle();
    view_->refreshAfterExternalEdit();
}

void MainWindow::showFind() {
    if (!findDialog_) findDialog_ = new FindDialog(&editor_, view_, this);
    findDialog_->activate();
}

namespace {
// "Ctrl+Shift+S / Ctrl+S" vira teclas desenhadas; trechos com espaço ("on an empty line") ficam como texto.
QWidget* keysWidget(const QString& keys) {
    auto* w = new QWidget;
    auto* lay = new QHBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    auto text = [&](const QString& t) {
        auto* l = new QLabel(t);
        l->setObjectName("teclaSep");
        lay->addWidget(l);
    };
    const QStringList alternatives = keys.split(" / ");
    for (int a = 0; a < alternatives.size(); ++a) {
        if (a) text("/");
        const QStringList ranges = alternatives[a].split(QString::fromUtf8(" … "));
        for (int r = 0; r < ranges.size(); ++r) {
            if (r) text(QString::fromUtf8("…"));
            const QStringList parts = ranges[r].split(QRegularExpression("\\+(?=.)"));
            for (int k = 0; k < parts.size(); ++k) {
                if (k) text("+");
                if (parts[k].contains(' ')) { text(parts[k]); continue; }
                auto* cap = new QLabel(parts[k]);
                cap->setObjectName("tecla");
                lay->addWidget(cap);
            }
        }
    }
    lay->addStretch(1);
    return w;
}
}  // namespace

void MainWindow::showShortcuts() {
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Keyboard Shortcuts"));
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(24);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(1, 1);
    int rowN = 0;
    auto section = [&](const QString& title) {
        auto* l = new QLabel(title.toUpper());
        l->setObjectName("secao");
        if (rowN) grid->setRowMinimumHeight(rowN++, 10);
        grid->addWidget(l, rowN++, 0, 1, 2);
    };
    auto row = [&](const QString& keys, const QString& what) {
        auto* d = new QLabel(what);
        d->setWordWrap(true);
        grid->addWidget(keysWidget(keys), rowN, 0, Qt::AlignTop);
        grid->addWidget(d, rowN++, 1, Qt::AlignTop);
    };
    section(tr("Writing flow"));
    row(tr("Enter"), tr("Next element: Scene Heading → Action, Character → Dialogue, "
                        "Dialogue → Character, Transition → Scene Heading"));
    row(tr("Tab"), tr("Action → Character → Transition → Scene Heading; Dialogue ↔ Parenthetical. "
                      "At the end of a speech, inserts a parenthetical."));
    row(tr("Shift+Tab"), tr("Previous element"));
    row(tr("Enter on an empty line"), tr("Switches to Action (or Scene Heading)"));
    row("Ctrl+1 … Ctrl+6", tr("Scene Heading, Action, Character, Parenthetical, Dialogue, Transition"));
    row("Ctrl+B / Ctrl+I / Ctrl+U", tr("Bold / italic / underline on the selection, or on what you type next"));
    row(tr("Tab / Enter / →"), tr("Accepts the grey suggestion (characters, locations, times of day, transitions)"));
    section(tr("General"));
    row("Ctrl+S / Ctrl+Shift+S", tr("Save / Save As (.fountain or .fdx)"));
    row("Ctrl+Shift+E", tr("Export PDF"));
    row("Ctrl+F", tr("Find and replace"));
    row("Ctrl+Shift+C / Ctrl+Shift+R", tr("Index cards / script"));
    row("Ctrl+Shift+B / Ctrl+Shift+L", tr("Beat Board / timeline"));
    row("Ctrl+Shift+M", tr("Relationship map"));
    row("Ctrl+Shift+H", tr("Versions: browse and restore saved copies"));
    row("Ctrl+Shift+D", tr("Dual dialogue"));
    row("Ctrl+Shift+F", tr("Focus mode"));
    row("Ctrl+,", tr("Settings"));
    row("Ctrl+\\", tr("Show or hide the sidebar"));
    row(tr("Ctrl+wheel / Ctrl+= / Ctrl+-"), tr("Zoom"));
    section(tr("Index cards"));
    row(tr("Drag"), tr("Reorders scenes (the whole scene text moves with the card)"));
    row(tr("Alt+arrows"), tr("Moves the selected card"));
    row(tr("Enter / double-click"), tr("Opens the scene in the script"));
    row("F2", tr("Edits the scene synopsis"));
    row("F7", tr("Corrects every spelling mistake, after you confirm"));
    row(tr("Ctrl+wheel"), tr("Bigger or smaller cards"));
    row("Ctrl+Z / Ctrl+Y", tr("Undo / redo"));

    auto* heading = new QLabel(tr("Keyboard Shortcuts"));
    heading->setObjectName("tituloDialogo");
    auto* ok = new QPushButton(tr("Close"));
    ok->setObjectName("primarioBotao");
    connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    auto* lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(28, 24, 28, 20);
    lay->setSpacing(14);
    lay->addWidget(heading);
    lay->addLayout(grid);
    lay->addWidget(ok, 0, Qt::AlignRight);
    ok->setDefault(true);
    dlg.resize(860, dlg.sizeHint().height());
    dlg.exec();
}

void MainWindow::about() {
    QMessageBox::about(this, tr("About Owlio"),
                       tr("<h3>Owlio %1</h3><p>A screenwriting app written in C++ and Qt %2.</p>"
                          "<p>Industry-standard formatting (12 pt Courier, US Letter or A4), page breaks with "
                          "(MORE)/(CONT'D), Fountain and Final Draft (.fdx) files, PDF export.</p>")
                           .arg(QApplication::applicationVersion(), qVersion()));
}

// Corrige de uma vez as palavras sublinhadas que o usuário deixar marcadas na lista, e guarda no
// dicionário do roteiro as que ele disser que são da história.
void MainWindow::correctSpelling() {
    if (!QSettings().value("spellCheck", true).toBool()) {
        QMessageBox::information(this, tr("Correct Spelling"),
                                 tr("Spell check is off. Turn it on in Settings › Script to correct the script."));
        return;
    }
    Speller& speller = view_->speller();
    const Speller::Language before = speller.language();
    SpellFixDialog dlg(speller, this);
    if (!dlg.hasWork()) {
        QMessageBox::information(this, tr("Correct Spelling"), tr("No spelling mistakes found."));
        return;
    }
    if (dlg.exec() != QDialog::Accepted) {
        view_->setSpellLanguage(before);  // a troca de dicionário na janela só vale se confirmar
        return;
    }
    // O dicionário escolhido na janela passa a valer para o sublinhado, como em Configurações.
    if (speller.language() != before) {
        const bool pt = speller.language() == Speller::Language::Portuguese;
        QSettings().setValue("spellLanguage", pt ? "pt" : "en");
        view_->setSpellLanguage(speller.language());
    }
    // Primeiro o dicionário, depois as trocas: o primeiro Ctrl+Z desfaz as correções.
    const std::vector<std::u32string> words = dlg.dictionaryWords();
    if (!words.empty()) {
        std::vector<std::u32string> all = editor_.doc().dictionary;
        all.insert(all.end(), words.begin(), words.end());
        editor_.setCustomWords(all);
    }
    const int done = editor_.applyFixes(dlg.fixes());
    view_->refreshAfterExternalEdit();
    statusBar()->showMessage(done ? tr("%n word(s) corrected. Ctrl+Z undoes it.", "", done)
                                  : tr("%n word(s) added to the Script Dictionary.", "", static_cast<int>(words.size())),
                             5000);
}

void MainWindow::showDictionary() {
    DictionaryDialog dlg(editor_.doc().dictionary, this);
    if (dlg.exec() != QDialog::Accepted) return;
    editor_.setCustomWords(dlg.words());
    view_->refreshAfterExternalEdit();
}

void MainWindow::showSettings() {
    SettingsDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted) return;

    QSettings s;
    s.setValue("autosaveMinutes", dlg.autosaveMinutes());
    s.setValue("keepBackups", dlg.keepBackups());
    s.setValue("versionsFullScreen", dlg.versionsFullScreen());
    s.setValue("spellCheck", dlg.spellCheck());
    s.setValue("spellLanguage", dlg.spellLanguage());
    if (dlg.paper() != s.value("paper", "letter").toString()) {
        s.setValue("paper", dlg.paper());
        editor_.setPaper(dlg.paper() == "a4" ? Paper::A4 : Paper::Letter);
        view_->refreshAfterExternalEdit();
    }
    view_->setSpellCheck(dlg.spellCheck());
    view_->setSpellLanguage(spellLanguageFrom(dlg.spellLanguage()));
    s.setValue("reopenLast", dlg.reopenLastScript());
    s.setValue("updates/auto", dlg.checkUpdates());
    s.setValue("uiFont", dlg.interfaceFont());
    s.setValue("uiFontSize", dlg.interfaceFontSize());
    applySaveSettings();
    ThemeManager::instance().setInterfaceFont(dlg.interfaceFont(), dlg.interfaceFontSize());
    ThemeManager::instance().setMode(dlg.themeMode());
    if (dlg.scriptFont() != s.value("scriptFont").toString()) {
        PagePainter::setPreferredFontFamily(dlg.scriptFont());
        view_->viewport()->update();
    }
    sceneNumsAct_->setChecked(dlg.numberScenes());
    if (dlg.scriptLanguage() != editor_.scriptLanguage()) {
        i18n::setScriptLanguage(dlg.scriptLanguage());
        editor_.setScriptLanguage(dlg.scriptLanguage());
        view_->refreshAfterExternalEdit();
    }

    const QString lang = dlg.uiLanguage();
    if (lang == i18n::uiLanguage() && lang == i18n::activeLanguage()) return;
    i18n::setUiLanguage(lang);
    if (lang == i18n::activeLanguage()) return;

    QMessageBox box(QMessageBox::Question, tr("Interface Language"),
                    tr("The new language is used after Owlio restarts. Restart now?"),
                    QMessageBox::NoButton, this);
    QPushButton* now = box.addButton(tr("Restart Now"), QMessageBox::AcceptRole);
    box.addButton(tr("Later"), QMessageBox::RejectRole);
    box.setDefaultButton(now);
    box.exec();
    if (box.clickedButton() != now || !maybeSave()) return;
    QStringList args;
    if (!path_.isEmpty()) args << "--" << path_;  // "--": um arquivo cujo nome começa com "-" não vira opção
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), args)) return;
    editor_.markSaved();  // já salvo ou descartado: não perguntar de novo ao fechar
    close();
}

void MainWindow::editCharacter(const QString& name) {
    if (name.isEmpty()) return;
    CharacterDialog dlg(editor_, name, this);
    dlg.resize(900, 680);
    if (dlg.exec() != QDialog::Accepted) return;
    const CharacterInfo info = dlg.info();
    const int renamed = editor_.setCharacter(name.toStdU32String(), info);
    view_->refreshAfterExternalEdit();
    if (renamed > 0)
        statusBar()->showMessage(tr("%1 renamed to %2 in %n cue(s).", "", renamed).arg(name, q(info.name)), 4000);
    if (dlg.gotoParagraph() >= 0) {
        setCardsMode(false);
        view_->gotoParagraph(dlg.gotoParagraph());
        view_->setFocus();
    }
}

void MainWindow::showCast() {
    CastDialog dlg(&editor_, this);
    dlg.resize(1040, 640);
    auto refresh = [this, &dlg] {
        view_->refreshAfterExternalEdit();
        dlg.reload();
    };
    connect(&dlg, &CastDialog::changed, this, [this] { view_->refreshAfterExternalEdit(); });
    connect(&dlg, &CastDialog::openSheet, this, [this, refresh](const QString& n) {
        editCharacter(n);
        refresh();
    });
    connect(&dlg, &CastDialog::choosePhoto, this, [this, refresh](const QString& n) {
        chooseAvatar(n);
        refresh();
    });
    connect(&dlg, &CastDialog::gotoFirstLine, this, &MainWindow::gotoFirstLine);
    dlg.exec();
}

void MainWindow::gotoFirstLine(const QString& name) {
    const CharacterStats st = editor_.characterStats(name.toStdU32String());
    if (st.firstPara < 0) return;
    setCardsMode(false);
    view_->gotoParagraph(st.firstPara);
    view_->setFocus();
}

// ------------------------------------------------------------ atualização da UI

MainWindow::ViewMode MainWindow::viewMode() const {
    if (stack_ && stack_->currentWidget() == board_) return ViewMode::Cards;
    if (stack_ && stack_->currentWidget() == beats_) return ViewMode::Beats;
    if (stack_ && stack_->currentWidget() == relations_) return ViewMode::Relations;
    if (stack_ && stack_->currentWidget() == timeline_) return ViewMode::Timeline;
    return ViewMode::Script;
}

void MainWindow::setViewMode(ViewMode mode) {
    const bool script = mode == ViewMode::Script;
    scriptModeAct_->setChecked(script);
    cardsModeAct_->setChecked(mode == ViewMode::Cards);
    beatsModeAct_->setChecked(mode == ViewMode::Beats);
    relationsModeAct_->setChecked(mode == ViewMode::Relations);
    timelineModeAct_->setChecked(mode == ViewMode::Timeline);
    elementComboAct_->setVisible(script);
    for (QAction* a : elementActions_) a->setEnabled(script);
    if (dualAct_) dualAct_->setEnabled(script);
    if (mode == viewMode()) return;
    switch (mode) {
        case ViewMode::Cards:
            board_->reload();
            stack_->setCurrentWidget(board_);
            board_->selectScene(std::max(0, editor_.sceneIndexAt(editor_.cursor().para)));
            board_->setFocus();
            break;
        case ViewMode::Beats: {
            const bool first = beats_->beatCount() == 0;
            beats_->reload();
            stack_->setCurrentWidget(beats_);
            if (first) beats_->zoomToFit();
            beats_->setFocus();
            break;
        }
        case ViewMode::Relations:
            stack_->setCurrentWidget(relations_);
            relations_->reload();
            relations_->setFocus();
            break;
        case ViewMode::Timeline:
            timeline_->reload();
            stack_->setCurrentWidget(timeline_);
            timeline_->setFocus();
            break;
        case ViewMode::Script:
            stack_->setCurrentWidget(view_);
            view_->refreshAfterExternalEdit();
            view_->setFocus();
            break;
    }
}

void MainWindow::editSynopsis(int sceneIndex) {
    const auto scenes = editor_.sceneSummaries();
    if (sceneIndex < 0 || sceneIndex >= static_cast<int>(scenes.size())) return;
    const SceneSummary& s = scenes[sceneIndex];
    SynopsisDialog dlg(sceneIndex, s, this);
    if (dlg.exec() != QDialog::Accepted) return;
    editor_.setSynopsis(s.para, dlg.synopsis().toStdU32String());
    view_->refreshAfterExternalEdit();
    board_->selectScene(sceneIndex);
}

void MainWindow::chooseAvatar(const QString& name) {
    QSettings settings;
    const QString path = QFileDialog::getOpenFileName(this, tr("Photo of %1").arg(name),
                                                      settings.value("lastImageDir").toString(),
                                                      avatars::fileFilter());
    if (path.isEmpty()) return;
    settings.setValue("lastImageDir", QFileInfo(path).absolutePath());
    QString error;
    const std::string data = avatars::fromImageFile(path, &error);
    if (data.empty()) {
        QMessageBox::warning(this, tr("Photo"), tr("Could not open the image:\n%1").arg(error));
        return;
    }
    editor_.setAvatar(name.toStdU32String(), data);
    view_->refreshAfterExternalEdit();
    statusBar()->showMessage(tr("Photo of %1 updated.").arg(name), 2500);
}

void MainWindow::onDocumentChanged() {
    if (cardsMode()) board_->reload();
    if (viewMode() == ViewMode::Beats) beats_->reload();
    if (viewMode() == ViewMode::Relations) relations_->reload();
    if (viewMode() == ViewMode::Timeline) timeline_->reload();
    updateTitle();
    panelTimer_.start();
}

void MainWindow::onCursorMoved() {
    const int el = static_cast<int>(editor_.currentElement());
    elementCombo_->setCurrentIndex(el);
    for (int i = 0; i < elementActions_.size(); ++i) elementActions_[i]->setChecked(i == el);
    if (dualAct_) dualAct_->setChecked(editor_.isDualDialogue());
    const unsigned char style = editor_.currentStyle();
    boldAct_->setChecked(style & kBold);
    italicAct_->setChecked(style & kItalic);
    underlineAct_->setChecked(style & kUnderline);
    undoAct_->setEnabled(editor_.canUndo());
    redoAct_->setEnabled(editor_.canRedo());

    const int pages = editor_.layout().pageCount;
    pageLabel_->setText(tr("Page %1 of %2").arg(view_->currentPage() + 1).arg(pages));
    const int scene = editor_.sceneIndexAt(editor_.cursor().para);
    const int scenes = static_cast<int>(editor_.scenes().size());
    sceneLabel_->setText(scene >= 0 ? tr("Scene %1 of %2").arg(scene + 1).arg(scenes)
                                    : tr("%n scene(s)", "", scenes));
    if (scene >= 0 && scene < sceneList_->count()) {
        QSignalBlocker b(sceneList_);
        sceneList_->setCurrentRow(scene);
    } else {
        sceneList_->clearSelection();
    }
}

void MainWindow::refreshPanels() {
    const Document& d = editor_.doc();
    const Layout& L = editor_.layout();

    // Personagens que falam em cada cena, e em quantas cenas cada um aparece.
    struct SceneInfo { int para; std::vector<std::u32string> cast; };
    std::vector<SceneInfo> scenes;
    QHash<QString, QSet<int>> scenesOf;
    for (int i = 0; i < static_cast<int>(d.paragraphs.size()); ++i) {
        const Paragraph& p = d.paragraphs[i];
        if (p.type == Element::SceneHeading) scenes.push_back({i, {}});
        if (p.type == Element::Character && !scenes.empty()) {
            std::u32string name = toUpper(trim(p.text));
            size_t paren = name.find(U'(');
            if (paren != std::u32string::npos) name = trim(name.substr(0, paren));
            if (name.empty()) continue;
            auto& cast = scenes.back().cast;
            if (std::find(cast.begin(), cast.end(), name) == cast.end()) cast.push_back(name);
            scenesOf[q(name)].insert(static_cast<int>(scenes.size()));
        }
    }

    sceneList_->setUpdatesEnabled(false);
    const int keep = sceneList_->verticalScrollBar()->value();
    sceneList_->clear();
    for (size_t i = 0; i < scenes.size(); ++i) {
        std::u32string h = trim(displayText(d.paragraphs[scenes[i].para]));
        QStringList cast;
        for (const auto& n : scenes[i].cast) cast << q(n);
        QString sub = tr("Page %1").arg(L.pageOfPara(scenes[i].para) + 1);
        if (!cast.isEmpty()) sub += "  ·  " + cast.join(", ");
        auto* it = new QListWidgetItem(h.empty() ? tr("(untitled)") : q(h));
        it->setData(Qt::UserRole, scenes[i].para);
        it->setData(CardDelegate::kSubtitleRole, sub);
        it->setData(CardDelegate::kBadgeRole, QString::number(i + 1));
        it->setToolTip(plaintext::tip(q(h)));
        sceneList_->addItem(it);
    }
    sceneList_->verticalScrollBar()->setValue(keep);
    sceneList_->setUpdatesEnabled(true);

    charList_->clear();
    for (const auto& [name, count] : editor_.characters()) {
        auto* it = new QListWidgetItem(q(name));
        it->setData(Qt::UserRole, q(name));
        it->setData(CardDelegate::kBadgeRole, tr("%n line(s)", "", count));
        it->setData(CardDelegate::kAvatarRole, QByteArray::fromStdString(editor_.doc().avatar(name)));
        if (const CharacterInfo* info = editor_.doc().character(name))
            it->setData(CardDelegate::kSubtitleRole, q(info->role));
        it->setToolTip(tr("%n line(s)", "", count) + "  ·  " +
                       tr("%n scene(s)", "", static_cast<int>(scenesOf.value(q(name)).size())) +
                       "\n" + tr("Click to open the character sheet"));
        charList_->addItem(it);
    }
    wordLabel_->setText(tr("%n word(s)", "", editor_.wordCount()));
    onCursorMoved();
}


void MainWindow::updateTitle() {
    if (!path_.isEmpty() && path_ != rememberedPath_) {
        rememberedPath_ = path_;
        QSettings().setValue("lastFile", path_);
    }
    QString name = path_.isEmpty() ? tr("Untitled") : QFileInfo(path_).fileName();
    std::string t = editor_.doc().titleValue("Title");
    QString full = name + "[*]";
    if (!t.empty()) full = q(t) + " (" + name + ")[*]";
    setWindowTitle(full + " — Owlio");
    setWindowModified(editor_.modified());
}

// ------------------------------------------------------------ arrastar e soltar

namespace {
// O primeiro roteiro entre os arquivos arrastados, se estiver no próprio computador (nada de rede).
QString droppedScript(const QMimeData* md) {
    for (const QUrl& u : md->urls()) {
        const QString path = imageio::localPath(u);
        const QString ext = QFileInfo(path).suffix().toLower();
        if (!path.isEmpty() && (ext == "fountain" || ext == "fdx" || ext == "spmd" || ext == "txt")) return path;
    }
    return {};
}
}  // namespace

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (droppedScript(e->mimeData()).isEmpty()) return e->ignore();
    e->acceptProposedAction();
    dropHint_->setGeometry(centralWidget()->geometry().adjusted(24, 24, -24, -24));
    dropHint_->raise();
    dropHint_->show();
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent*) { dropHint_->hide(); }

void MainWindow::dropEvent(QDropEvent* e) {
    dropHint_->hide();
    const QString path = droppedScript(e->mimeData());
    if (path.isEmpty()) return e->ignore();
    e->acceptProposedAction();
    // Abre depois de o arraste terminar: a pergunta de salvar não pode ficar presa dentro dele.
    QTimer::singleShot(0, this, [this, path] {
        if (maybeSave()) openFile(path);
    });
}

void MainWindow::startUpdateChecks() {
    QSettings s;
    if (!s.value("updates/auto", true).toBool()) return;
    const QDateTime last = s.value("updates/lastCheck").toDateTime();
    if (last.isValid() && last.secsTo(QDateTime::currentDateTime()) < 20 * 3600) return;  // uma vez por dia
    QTimer::singleShot(4000, this, [this] {
        QSettings().setValue("updates/lastCheck", QDateTime::currentDateTime());
        updater_->check();
    });
}

// "Reiniciar agora": salva, roda o instalador em silêncio e fecha; o instalador abre o Owlio de novo
// no mesmo roteiro.
void MainWindow::installUpdate() {
    if (!maybeSave()) return;
    if (!updater_->install(path_, true)) {
        QMessageBox::warning(this, tr("Update"), tr("Owlio could not start the installer. Download it from the website."));
        return;
    }
    installingUpdate_ = true;
    editor_.markSaved();  // já salvo ou descartado: não perguntar de novo ao fechar
    close();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (!maybeSave()) { e->ignore(); return; }
    // Atualização baixada e não instalada: instala agora, em silêncio, sem reabrir.
    if (!installingUpdate_ && updater_->state() == Updater::State::Ready) updater_->install(QString(), false);
    clearRecovery();  // fechamento normal: nada a recuperar
    QSettings s;
    s.setValue("geometry", saveGeometry());
    s.setValue("windowState", saveState());
    s.setValue("zoom", view_->zoom());
    e->accept();
}

#include "mainwindow.moc"
