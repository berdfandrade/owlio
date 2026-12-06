#include "updater.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <vector>

namespace {
constexpr qint64 kMaxInstaller = 400LL * 1024 * 1024;  // o instalador tem uns 40 MB; isto é só um teto

// "v1.2.3" -> {1, 2, 3}; nada se não for uma versão.
std::optional<std::vector<int>> versionParts(QString v) {
    v = v.trimmed();
    if (v.startsWith('v') || v.startsWith('V')) v.remove(0, 1);
    static const QRegularExpression re(QStringLiteral("^\\d{1,6}(\\.\\d{1,6})*$"));
    if (!re.match(v).hasMatch()) return std::nullopt;
    std::vector<int> out;
    for (const QString& part : v.split('.')) out.push_back(part.toInt());
    return out;
}

QString updatesDir() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(QStringLiteral("updates"));
}
}  // namespace

Updater::Updater(QObject* parent, QUrl api, QString trustedPrefix)
    : QObject(parent), net_(new QNetworkAccessManager(this)), api_(std::move(api)), trustedPrefix_(std::move(trustedPrefix)) {}

bool Updater::isNewer(const QString& candidate, const QString& current) {
    const auto a = versionParts(candidate);
    if (!a) return false;
    const std::vector<int> b = versionParts(current).value_or(std::vector<int>{});
    for (size_t i = 0; i < std::max(a->size(), b.size()); ++i) {
        const int x = i < a->size() ? (*a)[i] : 0, y = i < b.size() ? b[i] : 0;
        if (x != y) return x > y;
    }
    return false;
}

std::optional<Updater::Release> Updater::parseRelease(const QByteArray& json, const QString& trustedPrefix) {
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (o.value("draft").toBool() || o.value("prerelease").toBool()) return std::nullopt;
    QString version = o.value("tag_name").toString().trimmed();
    if (!versionParts(version)) return std::nullopt;
    if (version.startsWith('v') || version.startsWith('V')) version.remove(0, 1);
    Release r;
    r.version = version;
    const QUrl page(o.value("html_url").toString());
    if (page.scheme() == "https" && page.host() == "github.com") r.page = page;
    // Só o instalador com nome esperado e vindo das releases deste projeto; o nome vira nome de
    // arquivo no disco, então nada de barras nem "..".
    static const QRegularExpression installerName(QStringLiteral("^Owlio-Setup-[0-9A-Za-z.\\-]+\\.exe$"));
    for (const QJsonValue& v : o.value("assets").toArray()) {
        const QJsonObject a = v.toObject();
        const QString name = a.value("name").toString();
        const QString url = a.value("browser_download_url").toString();
        if (!url.startsWith(trustedPrefix)) continue;
        if (installerName.match(name).hasMatch() && !name.contains("..")) {
            r.installerName = name;
            r.installer = QUrl(url);
        } else if (name == QLatin1String("SHA256SUMS.txt")) {
            r.checksums = QUrl(url);
        }
    }
    return r;
}

QByteArray Updater::checksumFor(const QByteArray& sums, const QString& fileName) {
    static const QRegularExpression line(QStringLiteral("^([0-9A-Fa-f]{64})\\s+\\*?(.+)$"));
    for (const QByteArray& raw : sums.split('\n')) {
        const auto m = line.match(QString::fromUtf8(raw).trimmed());
        if (m.hasMatch() && m.captured(2).trimmed() == fileName) return m.captured(1).toLower().toLatin1();
    }
    return {};
}

bool Updater::canInstall() {
#ifdef Q_OS_WIN
    // {app}\bin\owlio.exe e {app}\unins000.exe: o desinstalador só existe numa instalação do Inno Setup.
    return QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath("../unins000.exe"));
#else
    return false;
#endif
}

QNetworkReply* Updater::get(const QUrl& url) {
    QNetworkRequest r(url);
    // A API do GitHub exige um User-Agent; vai só o nome e a versão do programa.
    r.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Owlio/%1").arg(QCoreApplication::applicationVersion()));
    if (url == api_) r.setRawHeader("Accept", "application/vnd.github+json");
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(30000);  // 30 s sem receber nada: desiste
    return net_->get(r);
}

void Updater::setState(State s, const QString& error) {
    state_ = s;
    error_ = error;
    emit stateChanged();
}

void Updater::check() {
    if (state_ == State::Checking || state_ == State::Downloading || state_ == State::Ready) return;
    setState(State::Checking);
    QNetworkReply* reply = get(api_);
    reply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        httpStatus_ = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            setState(State::Idle, reply->errorString());
            return;
        }
        handleReleaseJson(reply->readAll());
    });
}

void Updater::handleReleaseJson(const QByteArray& json) {
    const std::optional<Release> r = parseRelease(json, trustedPrefix_);
    if (!r) {
        setState(State::Idle, tr("GitHub sent an answer Owlio does not understand."));
        return;
    }
    if (!isNewer(r->version, QCoreApplication::applicationVersion())) {
        setState(State::UpToDate);
        return;
    }
    release_ = *r;
    setState(State::Available);
}

void Updater::download() {
    if (state_ != State::Available && state_ != State::Failed) return;
    if (release_.installer.isEmpty() || release_.checksums.isEmpty()) {
        setState(State::Failed, tr("This release has no installer to download."));
        return;
    }
    setState(State::Downloading);
    emit progress(0, 0);
    // Primeiro a lista de hashes (pequena), depois o instalador, conferido contra ela.
    QNetworkReply* reply = get(release_.checksums);
    reply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (state_ != State::Downloading) return;  // cancelado
        if (reply->error() != QNetworkReply::NoError) {
            setState(State::Failed, reply->errorString());
            return;
        }
        const QByteArray expected = checksumFor(reply->readAll(), release_.installerName);
        if (expected.isEmpty()) {
            setState(State::Failed, tr("The release does not list a checksum for the installer."));
            return;
        }
        fetchInstaller(expected);
    });
}

void Updater::fetchInstaller(const QByteArray& expected) {
    const QString dir = updatesDir();
    QDir().mkpath(dir);
    // Instaladores de atualizações anteriores não servem mais.
    for (const QFileInfo& old : QDir(dir).entryInfoList({"Owlio-Setup-*"}, QDir::Files)) QFile::remove(old.filePath());
    path_ = QDir(dir).filePath(release_.installerName);
    part_.setFileName(path_ + ".part");
    if (!part_.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setState(State::Failed, part_.errorString());
        return;
    }
    hash_.reset();
    QNetworkReply* reply = get(release_.installer);
    reply_ = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        const QByteArray data = reply->readAll();
        if (part_.size() + data.size() > kMaxInstaller || part_.write(data) != data.size()) {
            reply->abort();
            return;
        }
        hash_.addData(data);
    });
    connect(reply, &QNetworkReply::downloadProgress, this, &Updater::progress);
    connect(reply, &QNetworkReply::finished, this, [this, reply, expected] {
        reply->deleteLater();
        if (reply->bytesAvailable()) {  // o resto que chegou junto com o fim
            const QByteArray data = reply->readAll();
            if (part_.write(data) == data.size()) hash_.addData(data);
        }
        part_.close();
        if (state_ != State::Downloading) {  // cancelado
            part_.remove();
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            part_.remove();
            setState(State::Failed, reply->errorString());
            return;
        }
        if (hash_.result().toHex() != expected) {
            part_.remove();
            setState(State::Failed, tr("The downloaded file does not match the release checksum."));
            return;
        }
        QFile::remove(path_);
        if (!part_.rename(path_)) {
            part_.remove();
            setState(State::Failed, part_.errorString());
            return;
        }
        setState(State::Ready);
    });
}

void Updater::cancel() {
    if (state_ != State::Downloading) return;
    setState(State::Available);  // antes do abort: o "finished" que ele dispara já vê o cancelamento
    if (reply_) reply_->abort();
}

bool Updater::install(const QString& reopen, bool relaunch) {
    if (state_ != State::Ready || !QFileInfo::exists(path_)) return false;
#ifdef Q_OS_WIN
    // Os mesmos parâmetros de uma instalação silenciosa do Inno Setup; o instalador fecha o que
    // restar do Owlio (Restart Manager) e, com /RELAUNCH=1, abre de novo pelo [Run] do owlio.iss.
    QStringList args = {"/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CLOSEAPPLICATIONS", "/NORESTARTAPPLICATIONS"};
    // Mesmo escopo da instalação atual: só para este usuário (AppData\Local) ou para todos.
    const QString local = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const bool perUser = QDir::cleanPath(QCoreApplication::applicationDirPath())
                             .startsWith(QDir::cleanPath(local), Qt::CaseInsensitive);
    args << (perUser ? "/CURRENTUSER" : "/ALLUSERS");
    if (relaunch) {
        args << "/RELAUNCH=1";
        if (!reopen.isEmpty()) args << "/OPEN=" + QDir::toNativeSeparators(reopen);
    }
    return QProcess::startDetached(path_, args);
#else
    Q_UNUSED(reopen);
    Q_UNUSED(relaunch);
    return false;
#endif
}
