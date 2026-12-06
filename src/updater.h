#pragma once
#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;

// Atualizações pelo GitHub. Pergunta à API qual é a release mais recente, baixa o instalador do
// Windows (com progresso), confere o SHA-256 publicado na mesma release (SHA256SUMS.txt) e instala
// em silêncio, reabrindo o Owlio no mesmo roteiro. Nada é baixado sem o usuário pedir.
//
// Só instala quando o Owlio veio do instalador (há um desinstalador ao lado da pasta bin); na
// Microsoft Store, no Linux ou numa compilação local, só avisa e aponta a página da release.
class Updater : public QObject {
    Q_OBJECT
public:
    struct Release {
        QString version;    // "1.2" (sem o "v" da tag)
        QUrl page;          // página da release, para ler as novidades ou baixar à mão
        QString installerName;
        QUrl installer;     // Owlio-Setup-<versão>.exe
        QUrl checksums;     // SHA256SUMS.txt
    };
    enum class State { Idle, Checking, UpToDate, Available, Downloading, Ready, Failed };

    static constexpr const char* kApi = "https://api.github.com/repos/berdfandrade/owlio/releases/latest";
    static constexpr const char* kDownloads = "https://github.com/berdfandrade/owlio/releases/download/";

    // `api` e `trustedPrefix` mudam só nos testes (arquivos locais) ou num fork do projeto.
    explicit Updater(QObject* parent = nullptr, QUrl api = QUrl(kApi), QString trustedPrefix = kDownloads);

    // "v1.10" é mais nova que "1.9"; partes que faltam valem zero. Texto que não é versão: false.
    static bool isNewer(const QString& candidate, const QString& current);
    // A release no JSON da API; os arquivos só valem se vierem de `trustedPrefix`.
    static std::optional<Release> parseRelease(const QByteArray& json, const QString& trustedPrefix = kDownloads);
    // O hash (hex, minúsculo) de um arquivo numa lista "hash  nome" do sha256sum.
    static QByteArray checksumFor(const QByteArray& sums, const QString& fileName);
    // Esta cópia pode se atualizar sozinha (Windows, instalada pelo instalador)?
    static bool canInstall();

    State state() const { return state_; }
    const Release& release() const { return release_; }
    QString error() const { return error_; }
    QString installerPath() const { return path_; }
    int lastHttpStatus() const { return httpStatus_; }  // da última pergunta ao GitHub (0 = sem resposta)

    void check();                                   // pergunta ao GitHub (em segundo plano)
    void handleReleaseJson(const QByteArray& json);  // o que a resposta da API faz
    void download();                                // baixa e confere a release disponível
    void cancel();
    // Roda o instalador em silêncio, fora deste processo; quem chama fecha o Owlio em seguida.
    // `relaunch`: o instalador abre o Owlio de novo, com `reopen` (o roteiro aberto), se houver.
    bool install(const QString& reopen, bool relaunch);

signals:
    void stateChanged();
    void progress(qint64 received, qint64 total);

private:
    void setState(State s, const QString& error = QString());
    void fetchInstaller(const QByteArray& expected);
    QNetworkReply* get(const QUrl& url);

    QNetworkAccessManager* net_;
    QUrl api_;
    QString trustedPrefix_;
    State state_ = State::Idle;
    Release release_;
    QString error_, path_;
    int httpStatus_ = 0;
    QPointer<QNetworkReply> reply_;
    QFile part_;
    QCryptographicHash hash_{QCryptographicHash::Sha256};
};
