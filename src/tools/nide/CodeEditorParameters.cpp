/*---
    Current-document parameter navigation and capture-safe rename.
---*/
#include "CodeEditor.h"
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/langservice/SymbolIndex.h>
#include <QCoreApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QRegularExpression>
#include <QTextBlock>
#include <algorithm>
#include <map>

namespace nlang {
namespace {

struct Parameter {
    QString name;
    int declaration = -1;
    QVector<int> uses;
};

constexpr char BUFFER_FILE[] = "editor_buffer.n";

//Script columns count UTF-8 bytes; QTextCursor uses UTF-16 offsets.
int position(const QStringList& lines, const QVector<int>& starts,
             const ISourceLocation* location) {
    const auto* loc = dynamic_cast<const ScriptLocation*>(location);
    if (!loc || !loc->m_pTransUnit || loc->m_pTransUnit->FilePath() != BUFFER_FILE ||
        !loc->m_nStartLine || loc->m_nStartLine > size_t(lines.size()))
        return -1;
    const int row = int(loc->m_nStartLine) - 1;
    const auto prefix = lines[row].toUtf8().left(int(loc->m_nStartCol) - 1);
    return starts[row] + QString::fromUtf8(prefix).size();
}

std::map<const SnField*, Parameter> collectParameters(
        const SyntaxNode& root, const QStringList& lines, const QVector<int>& starts) {
    std::map<const SnField*, Parameter> parameters;
    auto collect = [&](auto& self, const SyntaxNode& node) -> void {
        if (node.Kind() == NK_Function) {
            const auto& function = static_cast<const SnFunction&>(node);
            for (const auto& formal : function.Params()) {
                const int start = position(lines, starts, formal.NameLocation());
                if (start >= 0) {
                    auto& parameter = parameters[&formal];
                    parameter.name = QString::fromStdString(formal.Name());
                    parameter.declaration = start;
                }
            }
            for (const auto& clause : function.Contracts())
                self(self, *clause);
        } else if (node.Kind() == NK_InvokeExpr) {
            //Use the selected overload even when a call precedes its declaration.
            const auto& call = static_cast<const SnInvokeExpr&>(node);
            for (const auto& binding : call.Bindings()) {
                if (binding.kind != FormalBinding::B_Named)
                    continue;
                auto* wrapper = binding.pCallerExpr->Parent();
                if (!wrapper || wrapper->Kind() != NK_NamedArgExpr)
                    continue;
                const int start = position(lines, starts, wrapper->Location());
                if (start >= 0)
                    parameters[binding.pFormal].uses.append(start);
            }
        } else if (node.Kind() == NK_IdentifierExpr) {
            const auto& identifier = static_cast<const SnIdentifierExpr&>(node);
            auto match = parameters.find(identifier.Field());
            if (match != parameters.end()) {
                const int start = position(lines, starts, identifier.Location());
                if (start >= 0)
                    match->second.uses.append(start);
            }
        }
        const auto& children = node.Children();
        for (auto it = children.cbegin(); it != children.cend(); ++it)
            self(self, static_cast<const SyntaxNode&>(*it));
    };
    collect(collect, root);
    return parameters;
}

Parameter parameterAt(const QString& text, int offset) {
    static const bool initialized = [] {
        Runtime::StaticInit();
        TypeCastInfo::StaticInit();
        return true;
    }();
    Q_UNUSED(initialized);
    BuildParams params;
    params.m_SourceFiles.push_back(BUFFER_FILE);
    params.m_sOutputModule = "editor_buffer";
    params.m_sStdLibDir = langservice::FindStdLibDir(
        QCoreApplication::applicationDirPath().toStdString());
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    try {
        if (!builder.AnalyzeSource(text.toStdString()))
            return {};
    } catch (const std::exception&) {
        return {};
    }

    const auto lines = text.split('\n');
    QVector<int> starts{0};
    for (const auto& line : lines)
        starts.append(starts.back() + line.size() + 1);
    auto parameters = collectParameters(builder.TreeRootView(), lines, starts);
    for (auto& entry : parameters) {
        auto& p = entry.second;
        if (p.declaration < 0)
            continue;
        auto hit = [&](int start) { return start <= offset && offset <= start + p.name.size(); };
        if (!hit(p.declaration) && !std::any_of(p.uses.begin(), p.uses.end(), hit))
            continue;
        std::sort(p.uses.begin(), p.uses.end());
        p.uses.erase(std::unique(p.uses.begin(), p.uses.end()), p.uses.end());
        return p;
    }
    return {};
}

} // namespace

QVector<int> CodeEditor::parameterPositions() const {
    auto p = parameterAt(toPlainText(), textCursor().selectionStart());
    if (p.declaration >= 0)
        p.uses.prepend(p.declaration);
    return p.uses;
}

bool CodeEditor::renameParameter(const QString& name) {
    static const QRegularExpression identifier(QStringLiteral("\\A[A-Za-z_][A-Za-z_0-9]*\\z"));
    if (isReadOnly() || !identifier.match(name).hasMatch())
        return false;
    QString text = toPlainText();
    auto p = parameterAt(text, textCursor().selectionStart());
    if (p.declaration < 0 || name == p.name)
        return false;
    auto edits = p.uses;
    edits.append(p.declaration);
    std::sort(edits.begin(), edits.end());
    for (auto it = edits.crbegin(); it != edits.crend(); ++it) {
        if (text.mid(*it, p.name.size()) != p.name)
            return false;
        text.replace(*it, p.name.size(), name);
    }

    //Rebind the proposed text. A captured or newly shadowed use changes the set.
    auto shifted = [&](int pos) {
        return pos + int(std::lower_bound(edits.begin(), edits.end(), pos) - edits.begin())
            * (name.size() - p.name.size());
    };
    const auto after = parameterAt(text, shifted(p.declaration));
    for (int& use : p.uses)
        use = shifted(use);
    if (after.declaration != shifted(p.declaration) || after.name != name || after.uses != p.uses)
        return false;

    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (auto it = edits.crbegin(); it != edits.crend(); ++it) {
        cursor.setPosition(*it);
        cursor.setPosition(*it + p.name.size(), QTextCursor::KeepAnchor);
        cursor.insertText(name);
    }
    cursor.endEditBlock();
    return true;
}

void CodeEditor::promptParameterRename() {
    if (isReadOnly())
        return;
    bool ok = false;
    const auto name = QInputDialog::getText(this, tr("Rename Parameter"),
        tr("New name:"), QLineEdit::Normal, {}, &ok);
    if (ok && !renameParameter(name))
        QMessageBox::information(this, tr("Rename Parameter"),
            tr("Check the selected parameter, new name and source errors."));
}

void CodeEditor::showParameterReferences() {
    const auto positions = parameterPositions();
    if (positions.isEmpty()) {
        QMessageBox::information(this, tr("Parameter References"),
            tr("No parameter resolved at the cursor."));
        return;
    }
    QStringList rows;
    for (int pos : positions) {
        const auto block = document()->findBlock(pos);
        rows << QStringLiteral("%1:%2  %3").arg(block.blockNumber() + 1)
            .arg(pos - block.position() + 1).arg(block.text().trimmed());
    }
    bool ok = false;
    const auto row = QInputDialog::getItem(this, tr("Parameter References"),
        tr("Declaration and references:"), rows, 0, false, &ok);
    if (ok) {
        QTextCursor cursor(document());
        cursor.setPosition(positions[rows.indexOf(row)]);
        cursor.select(QTextCursor::WordUnderCursor);
        setTextCursor(cursor);
    }
}

} // namespace nlang
