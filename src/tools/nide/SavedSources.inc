// Resolve the document's owner rather than the selection in the solution tree.
SavedSources MainWindow::savedSources(CodeEditor* code, bool full) const
{
    auto* entry = m_editors.findEditor(code);
    if (!entry || entry->dirty()) return {};
    SavedSources result;
    result.files << entry->filePath();
    if (auto* node = findFileNodeByPath(entry->filePath())) {
        auto* project = node->project();
        if (!project || project->isDirty()) return {};
        result.manifest = projectFilePath(project);
        if (result.manifest.isEmpty()) return {};
        for (const auto& file : project->files())
            if (!result.files.contains(file->absolutePath())) result.files << file->absolutePath();
    }
    for (const auto& path : result.files) {
        auto* open = m_editors.find(path);
        if (!open) continue;
        auto* text = qobject_cast<CodeEditor*>(open->widget());
        if (!text || open->dirty()) return {};
        result.openEditors.append(text);
        result.revisions.insert(path, text->document()->revision());
        if (!full) continue;
        QFile input(path);
        if (!input.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
        QTextStream stream(&input);
        stream.setCodec("UTF-8");
        if (stream.readAll() != text->toPlainText()) return {};
    }
    return result;
}
