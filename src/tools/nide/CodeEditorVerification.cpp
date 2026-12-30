/*--- CodeEditorVerification.cpp - inspect ncc JSON without running a solver ---*/
#include "CodeEditor.h"

#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QTextBlock>

namespace nlang {
namespace {
QString compact(const QJsonDocument& doc) {
    return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
}

QJsonArray groupedChecks(const QJsonObject& root, bool& failure) {
    if (root.contains("checks")) return {};
    QSet<QString> names;
    QJsonObject totals{{"Verified", 0}, {"Failed", 0}, {"Unknown", 0}, {"Unsupported", 0}};
    QJsonArray rows;
    for (const auto value : root.value("functions").toArray()) {
        const auto group = value.toObject();
        const auto fn = group.value("function").toString();
        const auto checks = group.value("checks").toArray();
        if (names.contains(fn) || checks.isEmpty()) return {};
        names.insert(fn);
        QString conclusion = "passed";
        for (const auto entry : checks) {
            const auto row = entry.toObject();
            const auto status = row.value("status").toString();
            if (!row.value("function").isString() || row.value("function").toString() != fn ||
                row.value("category").toString().isEmpty() || !row.value("message").isString()) return {};
            totals.insert(status, totals.value(status).toInt() + 1);
            if (status == "Failed") conclusion = "defective";
            else if (conclusion == "passed" && status != "Verified" && status != "Feasible" &&
                     status != "Unreachable" && status != "MayWrap") conclusion = "incomplete";
            rows.append(entry);
        }
        const auto declared = group.value("conclusion").toString();
        if (declared != conclusion) return {};
        if (declared != "passed") failure = true;
    }
    return totals == root.value("totals").toObject() ? rows : QJsonArray{};
}

QString summary(const QJsonObject& check) {
    QStringList fields;
    for (const auto key : {"target", "function", "property", "status", "category", "message"})
        fields << check.value(key).toString();
    fields << compact(QJsonDocument(check.value("values").toObject()))
           << compact(QJsonDocument(check.value("path").toArray()));
    return fields.join(" ");
}
bool projectInputsValid(const QJsonObject& document, const QString& mode, bool project) {
    if (!project) return true;
    const auto inputs = document.value("inputs").toObject();
    if (inputs.value("mode").toString() != mode || inputs.value("compiler").toString().isEmpty()
        || inputs.value("solver").toString().isEmpty() || inputs.value("sources").toObject().isEmpty())
        return false;
    const int schema = inputs.value("schema").toInt();
    if ((mode == "strict" && schema != 9) || (mode == "standard" && schema != 6) ||
        (mode == "conditional" && schema != 7 && schema != 8) ||
        (mode != "strict" && mode != "conditional" && mode != "standard")) return false;
    if (schema == 8) {
        auto refs = inputs.value("io_reference").toObject();
        if (inputs.value("io_native").toString().isEmpty()) return false;
        for (const auto name : {"nvm", "nlang_io", "io.n", "io.npkg"})
            if (refs.value(name).toString().isEmpty()) return false;
    }
    if (mode == "strict" && (inputs.value("policy").toString().isEmpty() ||
                             inputs.value("baseline").toString().isEmpty())) return false;
    if (mode == "conditional" && inputs.value("runtime").toString().isEmpty()) return false;
    return true;
}

bool summaryGraphValid(const QJsonObject& root) {
    const auto graph = root.value("summary").toObject();
    for (const auto name : {"declarations", "calls", "implementations", "effects"})
        if (!graph.value(name).isArray()) return false;
    return true;
}

bool appendCheckRows(const QJsonArray& observations, const QString& gate, bool failure,
                     const QString& source, const QString& base, const QString& prefix,
                     CodeEditor::VerificationRows& rows, QStringList* locations) {
    for (const auto item : observations) {
        const auto check = item.toObject();
        const auto status = check.value("status").toString();
        if (status.isEmpty()) return false;
        if (gate == "passed" && (failure || check.value("property").toString().isEmpty() ||
            !check.value("location").isObject())) return false;
        if (status == "Verified" || status == "Feasible" || status == "Unreachable")
            continue;
        const auto loc = check.value("location").toObject();
        const auto file = loc.value("file").toString();
        const QFileInfo reported(QDir(base), file);
        const bool matches = reported.isFile() && QFileInfo(source).isFile()
            && reported == QFileInfo(source);
        const auto details = summary(check);
        auto append = [&](const QString& label, int line) {
            const auto text = QString("%1  %2 %3:%4  %5")
                .arg(rows.size() + 1).arg(label, file).arg(line).arg(details);
            if (locations) locations->append(reported.absoluteFilePath());
            rows.append(qMakePair(prefix + text, (matches || locations) ? line : 0));
        };
        append(QObject::tr("Check"), loc.value("line").toInt());
        for (auto line : check.value("related_lines").toArray())
            append(QObject::tr("Related"), line.toInt());
        for (auto branch : check.value("path").toArray())
            append(QObject::tr("Branch"), branch.toObject().value("line").toInt());
    }
    return true;
}

bool appendAssumptionRows(const QJsonArray& events, const QJsonObject& document, bool project,
                          const QString& prefix, const QString& source, const QString& base,
                          CodeEditor::VerificationRows& rows) {
    for (const auto item : events) {
        const auto event = item.toObject();
        const auto file = event.value("file").toString();
        const int line = event.value("line").toInt();
        if (file.isEmpty() || line < 1 || event.value("symbol").toString().isEmpty()
            || event.value("model").toString().isEmpty() || event.value("scope").toString().isEmpty()
            || !event.value("invalidated").isArray()) return false;
        if (event.value("symbol").toString() == "io.hasInput" &&
            (!event.value("requiresTrustedHost").toBool() ||
             (project && document.value("inputs").toObject().value("schema").toInt() != 8))) return false;
        const QFileInfo reported(QDir(base), file);
        const bool matches = reported.isFile() && reported == QFileInfo(source);
        const auto text = prefix + QString::number(rows.size() + 1) + "  " +
                          file + ":" + QString::number(line) + "  " + compact(QJsonDocument(event));
        rows.append(qMakePair(text, matches ? line : 0));
    }
    return true;
}

} // namespace

CodeEditor::VerificationRows CodeEditor::verificationRows(
        const QByteArray& json, const QString& source, const QString& base, QStringList* locations) const {
    const auto document = QJsonDocument::fromJson(json).object();
    const bool project = document.contains("evidence") || document.contains("inputs");
    const auto root = project ? document.value("evidence").toObject() : document;
    const auto mode = root.value("mode").toString();
    if (!projectInputsValid(document, mode, project)) return {};
    const auto gate = root.value("gate").toString();
    if (gate != "blocked" && gate != "passed") return {};
    const auto events = root.value("assumptions").toArray();
    if (mode != "standard" && mode != "policy" && mode != "conditional" &&
        mode != "strict" && !(gate == "blocked" && mode == "invalid")) return {};
    if (!root.value("assumptions").isArray() ||
        root.value("assumptionCount").toInt(-1) != events.size() ||
        (mode != "conditional" && !events.isEmpty())) return {};
    bool failure = false;
    const auto observations = groupedChecks(root, failure);
    if (observations.isEmpty()) return {};
    if (gate == "passed" && !summaryGraphValid(root)) return {};
    VerificationRows rows;
    const auto prefix = gate + " " + mode + "  ";
    if (!appendCheckRows(observations, gate, failure, source, base, prefix, rows, locations)) return {};
    if ((gate == "blocked") != failure) return {};
    appendAssumptionRows(events, document, project, prefix, source, base, rows);
    if (rows.isEmpty() && gate == "passed")
        rows.append(qMakePair(prefix + QObject::tr("Verification passed"), 0));
    return rows;
}

bool CodeEditor::showVerificationLine(int line) {
    if (line < 1 || line > blockCount())
        return false;
    setContractsFolded(false);
    setTextCursor(QTextCursor(document()->findBlockByNumber(line - 1)));
    centerCursor();
    setFocus();
    return true;
}

void CodeEditor::openVerificationReport(const QString& source) {
    const auto title = tr("Open Verification Report");
    QFile file(QFileDialog::getOpenFileName(this, title, QFileInfo(source).absolutePath(),
                                            "JSON (*.json)"));
    if (file.fileName().isEmpty())
        return;
    VerificationRows rows;
    if (file.open(QIODevice::ReadOnly))
        rows = verificationRows(file.readAll(), source, QFileInfo(file).absolutePath());
    if (rows.isEmpty()) {
        QMessageBox::warning(this, title, tr("Unreadable or invalid verification report."));
        return;
    }
    if (rows.size() == 1 && rows.first().first.endsWith(tr("Verification passed"))) {
        QMessageBox::information(this, title, rows.first().first);
        return;
    }
    QStringList choices;
    for (const auto& row : rows)
        choices << row.first;
    bool ok = false;
    const auto choice = QInputDialog::getItem(this, title, tr("Select a location"),
                                               choices, 0, false, &ok);
    if (ok && !showVerificationLine(rows.value(choices.indexOf(choice)).second))
        QMessageBox::warning(this, title, tr("Location unavailable in the current file."));
}
} // namespace nlang
