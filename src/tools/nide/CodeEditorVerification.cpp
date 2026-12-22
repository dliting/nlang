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

QString summary(const QJsonObject& check) {
    QStringList fields;
    for (const auto key : {"target", "function", "property", "status", "reason"})
        fields << check.value(key).toString();
    fields << compact(QJsonDocument(check.value("values").toObject()))
           << compact(QJsonDocument(check.value("path").toArray()));
    return fields.join(" ");
}
} // namespace

CodeEditor::VerificationRows CodeEditor::verificationRows(
        const QByteArray& json, const QString& source, const QString& base) const {
    const auto root = QJsonDocument::fromJson(json).object();
    const auto gate = root.value("gate").toString();
    if (gate != "blocked" && gate != "passed")
        return {};
    VerificationRows rows;
    for (const auto item : root.value("checks").toArray()) {
        const auto check = item.toObject();
        const auto status = check.value("status").toString();
        if (status.isEmpty())
            return {};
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
            rows.append(qMakePair(text, matches ? line : 0));
        };
        append(tr("Check"), loc.value("line").toInt());
        for (auto line : check.value("related_lines").toArray())
            append(tr("Related"), line.toInt());
        for (auto branch : check.value("path").toArray())
            append(tr("Branch"), branch.toObject().value("line").toInt());
    }
    if (rows.isEmpty() && gate == "passed" && !root.value("checks").toArray().isEmpty())
        rows.append(qMakePair(tr("Verification passed"), 0));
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
    if (rows.size() == 1 && rows.first().first == tr("Verification passed")) {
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
