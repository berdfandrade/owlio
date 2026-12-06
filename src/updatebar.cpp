#include "updatebar.h"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>

#include "theme.h"
#include "updater.h"

UpdateBar::UpdateBar(Updater& updater, QWidget* parent) : QFrame(parent), updater_(updater) {
    setObjectName("faixaAtualizacao");
    text_ = new QLabel;
    text_->setTextFormat(Qt::PlainText);
    progress_ = new QProgressBar;
    progress_->setObjectName("progressoAtualizacao");
    progress_->setTextVisible(false);
    progress_->setFixedSize(180, 6);
    primary_ = new QPushButton;
    primary_->setObjectName("primarioBotao");
    secondary_ = new QPushButton;
    secondary_->setObjectName("link");
    secondary_->setCursor(Qt::PointingHandCursor);
    close_ = new QToolButton;
    close_->setObjectName("botaoMenu");
    close_->setAutoRaise(true);
    close_->setIcon(ThemeManager::instance().icon("menos"));
    connect(&ThemeManager::instance(), &ThemeManager::changed, close_,
            [this] { close_->setIcon(ThemeManager::instance().icon("menos")); });
    close_->setToolTip(tr("Hide"));

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(14, 6, 8, 6);
    row->setSpacing(12);
    row->addWidget(text_);
    row->addWidget(progress_);
    row->addStretch(1);
    row->addWidget(secondary_);
    row->addWidget(primary_);
    row->addWidget(close_);

    connect(&updater_, &Updater::stateChanged, this, [this] {
        dismissed_ = false;
        refresh();
    });
    connect(&updater_, &Updater::progress, this, [this](qint64 received, qint64 total) {
        progress_->setRange(0, total > 0 ? 1000 : 0);  // sem tamanho conhecido: barra animada
        if (total > 0) progress_->setValue(static_cast<int>(received * 1000 / total));
        if (total > 0)
            text_->setText(tr("Downloading Owlio %1… %2 of %3 MB")
                               .arg(updater_.release().version)
                               .arg(received / 1048576.0, 0, 'f', 1)
                               .arg(total / 1048576.0, 0, 'f', 1));
    });
    connect(close_, &QToolButton::clicked, this, [this] {
        dismissed_ = true;
        hide();
    });
    connect(primary_, &QPushButton::clicked, this, [this] {
        switch (updater_.state()) {
            case Updater::State::Available:
            case Updater::State::Failed:
                if (Updater::canInstall()) updater_.download();
                else QDesktopServices::openUrl(updater_.release().page);
                break;
            case Updater::State::Ready: emit restartRequested(); break;
            default: break;
        }
    });
    connect(secondary_, &QPushButton::clicked, this, [this] {
        if (updater_.state() == Updater::State::Downloading) updater_.cancel();
        else QDesktopServices::openUrl(updater_.release().page);
    });
    refresh();
}

void UpdateBar::refresh() {
    const Updater::Release& r = updater_.release();
    const bool installable = Updater::canInstall();
    auto show = [this](const QString& text, const QString& primary, const QString& secondary, bool progress,
                       bool closable) {
        text_->setText(text);
        primary_->setText(primary);
        primary_->setVisible(!primary.isEmpty());
        secondary_->setText(secondary);
        secondary_->setVisible(!secondary.isEmpty());
        progress_->setVisible(progress);
        close_->setVisible(closable);
        setVisible(!dismissed_);
    };
    switch (updater_.state()) {
        case Updater::State::Available:
            show(tr("Owlio %1 is available.").arg(r.version), installable ? tr("Update") : tr("Download"),
                 r.page.isEmpty() ? QString() : tr("What's New"), false, true);
            break;
        case Updater::State::Downloading:
            progress_->setRange(0, 0);
            show(tr("Downloading Owlio %1…").arg(r.version), QString(), tr("Cancel"), true, false);
            break;
        case Updater::State::Ready:
            show(tr("Owlio %1 is ready. It installs when you close Owlio, or now in a few seconds.").arg(r.version),
                 tr("Restart Now"), QString(), false, true);
            break;
        case Updater::State::Failed:
            show(tr("The update could not be downloaded: %1").arg(updater_.error()), tr("Try Again"),
                 r.page.isEmpty() ? QString() : tr("Download from the Website"), false, true);
            break;
        default: hide(); break;
    }
}
