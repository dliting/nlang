// A request owns its process, input snapshot and result window together.
#include "SavedVerification.h"
#include "CodeEditor.h"
#include "nlang/langservice/SymbolIndex.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace nlang {
namespace {
class Request final : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(SavedVerification)
    CodeEditor* editor;
    ReadSources read;
    SavedSources initial;
    QStringList paths;
    QMap<QString, QByteArray> hashes;
    QMap<QString, QPair<qint64, QDateTime>> stamps;
    QFileSystemWatcher watcher;
    QProcess process;
    QTimer timer;
    QLabel* message = new QLabel(this);
    QListWidget* rows = new QListWidget(this);
    int ticks = 0;
    bool active = true;

    void status(const QString& state, const QString& text) {
        setProperty("state", state);
        message->setText(text);
    }

    void stop() {
        active = false;
        timer.stop();
        if (process.state() != QProcess::NotRunning) process.kill();
    }

    void fail(const QString& text, const QString& state = "error") {
        stop();
        rows->clear();
        status(state, text);
    }

    void invalidate() {
        if (active) fail(tr("Source, project or tools changed. Verify again."), "stale");
    }

    bool matches(bool full, bool capture = false) {
        if (watcher.files().size() != paths.size() || watcher.directories().size() != 1)
            return false;
        const auto now = read(full);
        if (now.files != initial.files || now.manifest != initial.manifest ||
            now.revisions != initial.revisions) return false;
        for (const auto& path : paths) {
            const QFileInfo info(path);
            if (!info.isFile() || info.isSymLink()) return false;
            auto stamp = qMakePair(info.size(), info.lastModified());
            if (capture) stamps.insert(path, stamp);
            else if (stamps.value(path) != stamp) return false;
            if (!full) continue;
            QFile file(path);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return false;
            if (capture) hashes.insert(path, hash.result());
            else if (hashes.value(path) != hash.result()) return false;
        }
        return true;
    }

    void complete(int code, QProcess::ExitStatus exit) {
        if (!active) return;
        if (!matches(true)) return invalidate();
        auto json = process.readAllStandardOutput();
        auto report = QJsonDocument::fromJson(json).object();
        QStringList locations;
        auto entry = initial.files.first();
        auto items = editor->verificationRows(json, entry, QFileInfo(entry).absolutePath(), &locations);
        auto gate = report.value("gate").toString();
        if (exit != QProcess::NormalExit || report.value("mode") != "standard" ||
            code != (gate == "passed" ? 0 : 1) || items.isEmpty())
            return fail(tr("Verification failed. Check ncc, Z3 and the saved sources."));
        for (int i = 0; i < items.size(); ++i) {
            auto* row = new QListWidgetItem(items[i].first, rows);
            const auto file = locations.value(i);
            if (initial.files.contains(file)) {
                row->setData(Qt::UserRole, file);
                row->setData(Qt::UserRole + 1, items[i].second);
            }
        }
        status(gate, gate == "passed" ? tr("Saved sources passed standard verification.")
                                       : tr("Verification blocked. Activate a diagnostic to locate it."));
    }

public:
    Request(CodeEditor* owner, const QString& compiler, const QString& solver,
            ReadSources sources, LocateCheck locate)
        : QDialog(owner), editor(owner), read(std::move(sources)), initial(read(true)) {
        setObjectName("savedVerification");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(initial.manifest.isEmpty() ? tr("Verify saved file and standard library")
                                                  : tr("Verify saved project"));
        resize(720, 300);
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(message);
        layout->addWidget(rows);
        auto* cancel = new QPushButton(tr("Close / Cancel"), this);
        layout->addWidget(cancel);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(this, &QDialog::finished, this, [this] { stop(); });
        connect(rows, &QListWidget::itemActivated, this, [this, locate](QListWidgetItem* row) {
            if (!active || !matches(true)) return invalidate();
            const auto file = row->data(Qt::UserRole).toString();
            int line = row->data(Qt::UserRole + 1).toInt();
            if (file.isEmpty() || line <= 0) return;
            QFile input(file);
            if (!input.open(QIODevice::ReadOnly) || input.readAll().count('\n') + 1 < line)
                return invalidate();
            locate(file, line);
        });
        if (initial.files.isEmpty()) {
            fail(tr("Save or reload all changed files and the project first."), "save");
            return;
        }
        if (!QFileInfo(compiler).isExecutable() || !QFileInfo(solver).isExecutable()) {
            fail(tr("Expected ncc beside NIDE and Z3 on PATH."));
            return;
        }
        paths = initial.files;
        paths << compiler << solver;
        if (!initial.manifest.isEmpty()) paths << initial.manifest;
        auto lib = langservice::FindStdLibDir(QFileInfo(compiler).absolutePath().toStdString());
        QDir dir(QString::fromStdString(lib));
        for (const auto& f : dir.entryInfoList({"*.n", "*.ncu", "*.npkg"}, QDir::Files))
            paths << f.absoluteFilePath();
        paths.removeDuplicates();
        connect(&watcher, &QFileSystemWatcher::fileChanged, this, [this] { invalidate(); });
        connect(&watcher, &QFileSystemWatcher::directoryChanged, this, [this] { invalidate(); });
        if (lib.empty() || !watcher.addPath(dir.absolutePath()) ||
            !watcher.addPaths(paths).isEmpty() || !matches(true, true)) {
            fail(tr("Cannot monitor all saved sources, tools or standard library files."));
            return;
        }
        if (!initial.openEditors.contains(owner)) initial.openEditors.append(owner);
        for (auto* open : initial.openEditors) {
            connect(open, &QPlainTextEdit::textChanged, this, [this] { invalidate(); });
            if (open != owner) connect(open, &QObject::destroyed, this, [this] { invalidate(); });
        }
        initial.openEditors.clear();
        connect(&timer, &QTimer::timeout, this, [this] {
            if (active && !matches(++ticks % 10 == 0)) invalidate();
        });
        timer.start(1000);
        connect(&process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, &Request::complete);
        connect(&process, &QProcess::errorOccurred, this, [this] {
            if (active) fail(tr("Cannot run the verification process."));
        });
        QTimer::singleShot(90000, this, [this] {
            if (active && process.state() != QProcess::NotRunning) fail(tr("Verification timed out."));
        });
        QStringList args{"--verify", "--format=json", "--z3", solver};
        for (const auto& dep : initial.files.mid(1)) args << "--dependency" << dep;
        args << initial.files.first();
        status("running", tr("Verifying %1 saved files (90 second limit)…").arg(initial.files.size()));
        process.setWorkingDirectory(QFileInfo(initial.files.first()).absolutePath());
        process.start(compiler, args);
    }

    ~Request() override {
        stop();
        if (process.state() != QProcess::NotRunning) process.waitForFinished(1000);
    }
};
} // namespace

QDialog* verifySaved(CodeEditor* owner, const QString& compiler, const QString& solver,
                     ReadSources read, LocateCheck locate)
{
    for (auto* previous : owner->findChildren<QDialog*>("savedVerification", Qt::FindDirectChildrenOnly))
        previous->close();
    auto* dialog = new Request(owner, compiler, solver, std::move(read), std::move(locate));
    dialog->show();
    return dialog;
}
} // namespace nlang
