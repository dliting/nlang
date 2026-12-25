#pragma once
#include <QMap>
#include <QStringList>
#include <functional>

class QDialog;
namespace nlang {
class CodeEditor;

struct SavedSources {
    QStringList files; // Entry first. Empty if any editor or project needs saving.
    QString manifest;
    QMap<QString, int> revisions;
    QList<CodeEditor*> openEditors; // Used only to connect change notifications at startup.
};
using ReadSources = std::function<SavedSources(bool compareText)>;
using LocateCheck = std::function<void(const QString&, int)>;

QDialog* verifySaved(CodeEditor*, const QString& compiler, const QString& solver,
                     ReadSources, LocateCheck);
}
