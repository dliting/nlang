/*--- test_mainwindow.cpp - MainWindow integration tests ---*/
#include "MainWindow.h"
#include "CodeEditor.h"
#include "CompileLogBrowser.h"
#include "DebugClient.h"
#include "FileEditor.h"
#include "HelpBrowser.h"
#include "HelpPagePath.h"
#include "ProjectModel.h"
#include "TranslationLoader.h"
#include "WindowLayout.h"
#include "nide_test_process_names.h"
#include "terminal/TerminalWidget.h"

#include <nlang_version.h>  // generated from the repo VERSION file

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFocusEvent>
#include <QIcon>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSplitter>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>
#include <QTextBlock>
#include <QTextBrowser>
#include <QWheelEvent>
#include <functional>
#include <string>
#include <QTextEdit>
#include <QTextLayout>
#include <QTimer>
#include <QToolBar>
#include <QTreeView>
#include <QTranslator>
#include <QTreeWidget>
#include <QWebEngineView>
#include <QtTest>

using namespace nlang;

namespace {

//A tiny program whose process exit code nvm propagates (must stay <= 255
//on Windows).
const char* const kMainSource =
    "public int main() {\n"
    "    return 42;\n"
    "}\n";

//0.7.5: int 16777217 does not survive the float mantissa -- ncc warns
//"implicit conversion ... loses precision" on this line, which is how
//the build tests observe whether --no-warn rode along.
const char* const kLossySource =
    "public int main() {\n"
    "    float f = 16777217;\n"
    "    return 42;\n"
    "}\n";

//Debug fixture: an output line, a local and a mid-program breakpoint
//site (line 6). A stop there shows total == 40; continuing exits 42.
const char* const kDebugSource =
    "import io;\n"
    "\n"
    "public int main() {\n"
    "    io.printLine(\"hi\");\n"
    "    int total = 40;\n"
    "    total = total + 2;\n"
    "    return 42;\n"
    "}\n";

//K5 multi-context debug fixture (deterministic under ndb's pinned single
//carrier): main spawns the receiver and parks in the empty-channel recv
//(line 19) after ~5 statements, while the worker needs its whole 50-trip
//loop to reach the line-10 breakpoint -- so the stop always lands on the
//worker (context 1) with main parked-chan-recv at line 19. Stepping the
//SELECTED parked main lands on line 20 (the statement after recv).
const char* const kDebugConcurrencySource =
    "import concurrent;\n"                   //1
    "import thread;\n"                       //2
    "class Receiver {\n"                     //3
    "    public Channel<int> ch;\n"          //4
    "    public void run() {\n"              //5
    "        int k = 0;\n"                   //6
    "        while (k < 50) {\n"             //7
    "            k = k + 1;\n"               //8
    "        }\n"                            //9
    "        int ready = 1;\n"               //10 <- breakpoint
    "        ch.send(99);\n"                 //11 wakes main
    "        int after = 2;\n"               //12
    "    }\n"                                //13
    "}\n"                                    //14
    "public int main() {\n"                  //15
    "    Receiver r = Receiver();\n"         //16
    "    r.ch = {};\n"                       //17
    "    Thread t = thread.spawn(r.run);\n"  //18
    "    int v = r.ch.recv();\n"             //19 <- parks (empty)
    "    int done = v + 1;\n"                //20 <- selected step lands
    "    thread.join(t);\n"                  //21
    "    return 42;\n"                       //22
    "}\n";                                   //23

//A program that never returns: the stop/teardown tests need a session
//that stays alive until killed.
const char* const kSpinSource =
    "public int main() {\n"
    "    while (1 < 2) {\n"
    "    }\n"
    "    return 0;\n"
    "}\n";

//Long-Running-window fixture: the counted loop runs ~5s under ndb, so
//toggles made after QTRY(state == Running) reliably land in the Running
//window (the only state where the wire queue is used). touch() runs
//once AFTER the loop, and line 10 freezes before the call -- so a
//breakpoint on line 2 that ndb still holds would stop there.
const char* const kLoopSource =
    "public int touch() {\n"          //1
    "    return 1;\n"                 //2  <- toggled line
    "}\n"                             //3
    "\n"                              //4
    "public int main() {\n"           //5
    "    int spin = 0;\n"             //6
    "    while (spin < 5000000) {\n"  //7
    "        spin = spin + 1;\n"      //8
    "    }\n"                         //9
    "    int t = touch();\n"          //10 <- prelude breakpoint
    "    return 42;\n"                //11
    "}\n";                            //12

//The loop only has to outlive the queued-toggle window (the toggles
//land right after the Running state is observed). The count and the
//QTRY ceiling are calibrated against the machine-speed range's two
//ends: on the calibration desktop the debugged loop runs ~0.17us per
//iteration (5M ~= 0.8s, a 4x margin over the toggle-delivery latency
//— both sides slow down together under load, so the ratio holds), and
//the worst observed straddle ran ~3.1us per iteration (93s for a 30M
//loop, 2026-11-14 straddle sample), putting 5M at ~16s against the
//30s ceiling. A 100M loop once made the whole family flake on a
//machine ~2.4x slower than the calibration desktop (loop-stop ~95s
//against the then-90s ceiling, 2026-11-05); the 30M form stayed
//marginal under concurrent session load (straddle pass,fail,fail at
//90-110s per function). Failure detection also tightens: a hung stop
//is reported in 30s instead of 90s.
constexpr int kLoopStopTimeoutMs = 30000;

//The embedded help's mkdocs-material search needs the page-side retry
//loop to report (its bundle binds the input handler asynchronously),
//so the test polls the reported flag at this interval and gives up
//after the timeout. Keep the polling throttled: a runJavaScript per
//poll crashed the renderer once (thousands of queued IPC round trips).
constexpr int kHelpSearchProbeMs = 250;
//Debug WebEngine (the d-suffixed Chromium build) runs several times
//slower than Release — the first JS round trip on the material bundle
//blew past the Release ceilings on Debug sweeps. Scale the ceilings
//by configuration; Release keeps the tight 15s numbers.
#ifdef _DEBUG
constexpr int kHelpSearchTimeoutMs = 45000;
constexpr int kHelpPageLoadTimeoutMs = 45000;
#else
constexpr int kHelpSearchTimeoutMs = 15000;
constexpr int kHelpPageLoadTimeoutMs = 15000;
#endif

//Schedule an action to run inside the modal exec() loop that the NEXT
//blocking call opens (queue right before triggering it).
template<typename Fn>
void inExec(Fn action) {
    QTimer::singleShot(0, action);
}

//Chain steps across CONSECUTIVE modal loops: each step is queued from
//inside the previous one, so it fires in the NEXT exec() loop (queueing
//both up front would collapse them into the first loop -- see the
//detailed comment in test_dialogs.cpp).
template<typename Fn1, typename Fn2>
void inExecSteps2(Fn1 step1, Fn2 step2) {
    QTimer::singleShot(0, [step1, step2]() mutable {
        step1();
        QTimer::singleShot(0, step2);
    });
}

//Close the dialog as accepted. QDialog::accept is public but
//QFileDialog re-declares it protected, so go through the meta-object
//(name-based invocation ignores C++ access).
void acceptDialog(QDialog* dialog) {
    QMetaObject::invokeMethod(dialog, "accept");
}

//Answer the active QMessageBox with the given button; a no-op when the
//active modal is not a message box.
void answerMessageBox(QMessageBox::StandardButton button) {
    if (QMessageBox* box =
            qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
        box->button(button)->click();
}

//Detectors for scenarios that promise NO prompt: when the forbidden
//modal did open, dismiss it (so the exec loop unblocks instead of
//hanging the suite) and fail the test. No-ops when nothing is open.
void failOnMessageBox(const char* message) {
    if (QMessageBox* box =
            qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
        box->button(QMessageBox::Discard)->click();
        QFAIL(message);
    }
}

void failOnFileDialog(const char* message) {
    if (QFileDialog* dialog =
            qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
        acceptDialog(dialog);
        QFAIL(message);
    }
}

//A repeating zero-interval tripwire around a call that may open modals:
//while armed, every event-loop pass runs check() whenever a modal is
//active, so each exec opened by the guarded call gets inspected
//(answering one prompt can chain another modal). The destructor cancels
//the timer -- a bare singleShot(0) would linger past a silent call and
//fire inside the NEXT test's modal loop (cross-test bleed, where it
//would dismiss and fail a perfectly healthy dialog).
class ModalTripwire {
public:
    explicit ModalTripwire(std::function<void()> check) {
        m_timer.setInterval(0);
        QObject::connect(&m_timer, &QTimer::timeout, [check]() {
            if (QApplication::activeModalWidget())
                check();
        });
        m_timer.start();
    }
    ~ModalTripwire() { m_timer.stop(); }

private:
    QTimer m_timer;
};

//Accept the active (non-native) file dialog with the chosen path.
void acceptFileDialog(const QString& filePath) {
    if (QFileDialog* dialog =
            qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
        dialog->selectFile(filePath);
        acceptDialog(dialog);
    }
}

//Accept the active project-properties dialog with name/dir; the
//optional noWarn ticks the per-project warning-suppression checkbox.
void acceptProjectDialog(const QString& name, const QString& dir,
                         bool noWarn = false) {
    QDialog* dialog =
        qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QLineEdit* nameEdit =
        dialog != nullptr ? dialog->findChild<QLineEdit*>("edtProjectName")
                          : nullptr;
    if (nameEdit != nullptr) {
        nameEdit->setText(name);
        dialog->findChild<QLineEdit*>("edtProjectDir")->setText(dir);
        if (QCheckBox* box = dialog->findChild<QCheckBox*>("chkNoWarn"))
            box->setChecked(noWarn);
        acceptDialog(dialog);
    }
}

//Accept the active project-properties dialog with name/dir only --
//every other field keeps its default (the "authored but untouched"
//creation, where no property setter fires to mark the project dirty).
void acceptProjectDialogDefaults(const QString& name, const QString& dir) {
    QDialog* dialog =
        qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QLineEdit* nameEdit =
        dialog != nullptr ? dialog->findChild<QLineEdit*>("edtProjectName")
                          : nullptr;
    if (nameEdit != nullptr) {
        nameEdit->setText(name);
        dialog->findChild<QLineEdit*>("edtProjectDir")->setText(dir);
        acceptDialog(dialog);
    }
}

//Accept the active new-file dialog with the given file name (the
//directory field keeps its per-project default; an explicit directory
//overrides it -- the no-solution case would default to the CWD).
void acceptNewFileDialog(const QString& fileName,
                         const QString& directory = QString()) {
    QDialog* dialog =
        qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QLineEdit* nameEdit =
        dialog != nullptr ? dialog->findChild<QLineEdit*>("edtName")
                          : nullptr;
    if (nameEdit != nullptr) {
        nameEdit->setText(fileName);
        if (!directory.isEmpty())
            dialog->findChild<QLineEdit*>("edtDirectory")
                ->setText(directory);
        acceptDialog(dialog);
    }
}

QAction* act(MainWindow& window, const char* name) {
    return window.findChild<QAction*>(name);
}

QTabWidget* tabCodes(MainWindow& window) {
    return window.findChild<QTabWidget*>("tabCodes");
}

QTreeView* solutionView(MainWindow& window) {
    return window.findChild<QTreeView*>("tvwSolution");
}

//The run page's embedded terminal (the successor of the legacy
//txtExecuteOut reader these tests used to findChild).
terminal::TerminalWidget* runTerminal(MainWindow& window) {
    return window.findChild<terminal::TerminalWidget*>("terminalWidget");
}

CodeEditor* currentCode(MainWindow& window) {
    return qobject_cast<CodeEditor*>(tabCodes(window)->currentWidget());
}

//Deliver one Ctrl+wheel notch to the editor's viewport (QTest has no
//wheel helper; the qt4-style ctor carries the +/-120 delta that
//angleDelta() reports).
void sendCtrlWheel(CodeEditor* editor, int notches) {
    QWheelEvent event(editor->viewport()->rect().center(),
        QPointF(), 120 * notches, Qt::NoButton, Qt::ControlModifier,
        Qt::Vertical);
    QCoreApplication::sendEvent(editor->viewport(), &event);
}

//Deliver one Ctrl+wheel notch straight to the terminal widget (a
//plain QWidget — no viewport indirection like the editor).
void sendTerminalWheel(terminal::TerminalWidget* term, int notches) {
    QWheelEvent event(term->rect().center(), QPointF(),
        120 * notches, Qt::NoButton, Qt::ControlModifier,
        Qt::Vertical);
    QCoreApplication::sendEvent(term, &event);
}

//Park the editor caret on the 1-based line (F9 places breakpoints at
//the cursor line).
void moveCursorToLine(CodeEditor* code, int line) {
    QTextCursor cursor = code->textCursor();
    cursor.movePosition(QTextCursor::Start);
    for (int i = 1; i < line; ++i)
        cursor.movePosition(QTextCursor::NextBlock);
    code->setTextCursor(cursor);
}

//The first file row (solution -> project -> file); the single-project
//fixtures all have exactly one.
QModelIndex firstFileIndex(MainWindow& window) {
    QAbstractItemModel* model = solutionView(window)->model();
    return model->index(0, 0, model->index(0, 0, model->index(0, 0)));
}

//A source file on disk.
void writeFile(const QString& filePath, const char* content) {
    QFile file(filePath);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write(content);
}

//Foreground color the highlighter applied at a block position
//(mirrors the helper in test_syntaxhighlighter.cpp); invalid color
//when the position carries no format span.
QColor colorAt(const QTextBlock& block, int pos) {
    for (const QTextLayout::FormatRange& range : block.layout()->formats()) {
        if (pos >= range.start && pos < range.start + range.length)
            return range.format.foreground().color();
    }
    return QColor();
}

//An on-disk project fixture: <dir>/App/{App.nproj,main.n}. Returns the
//two paths through the out-params.
void writeProjectFixture(const QString& baseDir, QString* nprojPath,
                         QString* mainPath) {
    QDir(baseDir).mkpath("App");
    *nprojPath = QDir(baseDir).filePath("App/App.nproj");
    *mainPath = QDir(baseDir).filePath("App/main.n");
    writeFile(*nprojPath,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Project name=\"App\">\n"
        "  <Sources>\n"
        "    <File path=\"main.n\"/>\n"
        "  </Sources>\n"
        "</Project>\n");
    writeFile(*mainPath, kMainSource);
}

//An on-disk solution fixture referencing projects by .nsln-relative
//paths (mirrors SolutionNode::writeToXml).
void writeSolutionFixture(const QString& baseDir, const QString& name,
                          const QStringList& projectRelPaths) {
    QDir(baseDir).mkpath(".");
    QFile file(QDir(baseDir).filePath(name + ".nsln"));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    file.write(("<Solution name=\"" + name + "\">\n").toUtf8());
    file.write(" <Projects>\n");
    for (const QString& rel : projectRelPaths)
        file.write(("  <Project path=\"" + rel + "\"/>\n").toUtf8());
    file.write(" </Projects>\n</Solution>\n");
}

//Open the fixture project through the real menu action + file dialog
//(ensureSolution, load, select). Returns the project's tree index.
QModelIndex openFixtureProject(MainWindow& window, const QString& baseDir) {
    QString nprojPath;
    QString mainPath;
    writeProjectFixture(baseDir, &nprojPath, &mainPath);
    inExec([&] { acceptFileDialog(nprojPath); });
    act(window, "actOpenProject")->trigger();

    const QModelIndex solutionIndex = solutionView(window)->model()->index(0, 0);
    return solutionView(window)->model()->index(0, 0, solutionIndex);
}

//Commit an inline rename on the first file row through the view's real
//editor (the same path F2 takes): edit() -> delegate -> commitData ->
//model setData -> fileRenameRequested. commitData is protected, so the
//call goes through the meta-object (name-based, like acceptDialog).
void renameViaTree(MainWindow& window, const QString& newName) {
    QTreeView* view = solutionView(window);
    const QModelIndex fileIndex = firstFileIndex(window);
    view->setCurrentIndex(fileIndex);
    view->edit(fileIndex);  // Qt5's edit(index) returns void
    QLineEdit* nameEdit = qobject_cast<QLineEdit*>(view->focusWidget());
    QVERIFY(nameEdit != nullptr);
    nameEdit->setText(newName);
    QMetaObject::invokeMethod(view, "commitData",
                              Q_ARG(QWidget*, nameEdit));
}

//The text inside a file on disk (empty on open failure).
QString readTextFile(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}

//Recent-list plumbing reads/writes the same QSettings the app uses;
//tests pin org/app in initTestCase, so this never touches the real
//registry entry.
void clearRecentStore() {
    QSettings settings;
    settings.remove(QStringLiteral("recent/entries"));
}

QStringList recentEntries() {
    QSettings settings;
    return settings.value(QStringLiteral("recent/entries")).toStringList();
}

//Breakpoint-table plumbing (the ctor loads the store, so every
//breakpoint/debug test clears BEFORE constructing the window).
void clearBreakpointStore() {
    QSettings settings;
    settings.remove(QStringLiteral("breakpoints/entries"));
}

QStringList breakpointEntries() {
    QSettings settings;
    return settings.value(QStringLiteral("breakpoints/entries"))
        .toStringList();
}

//Fire the File menu's aboutToShow rebuild (popup emits it before
//showing; close right after -- the menu is non-modal).
void rebuildRecentMenu(MainWindow& window) {
    QMenu* fileMenu = window.findChild<QMenu*>("menuFile");
    fileMenu->popup(QPoint(0, 0));
    fileMenu->close();
}

QMenu* recentMenu(MainWindow& window) {
    return window.findChild<QMenu*>("menuRecent");
}

//The last action of a rebuilt menu is always Clear Recent List.
//Callers rebuild first; a null/empty menu here is a test-authoring
//error -- fail loudly instead of crashing.
QAction* clearRecentAction(MainWindow& window) {
    QMenu* menu = recentMenu(window);
    if (menu == nullptr || menu->actions().isEmpty())
        return nullptr;
    return menu->actions().last();
}

//An exec()ed QMenu is a POPUP, not a modal widget; when driven
//synthetic (no real mouse), it may register as neither active popup
//nor active modal -- fall back to a scan for a visible top-level menu.
QMenu* activeMenu() {
    if (QMenu* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget()))
        return menu;
    if (QMenu* menu = qobject_cast<QMenu*>(QApplication::activeModalWidget()))
        return menu;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (QMenu* menu = qobject_cast<QMenu*>(widget)) {
            if (menu->isVisible())
                return menu;
        }
    }
    return nullptr;
}

//Click the named action on the active popup menu the way a user does:
//QMenu::exec only reports actions chosen through the menu's own
//activation, so a raw action->trigger() never reaches the exec return.
void clickMenuAction(const QString& text) {
    QMenu* menu = activeMenu();
    if (menu == nullptr)
        return;
    for (QAction* action : menu->actions()) {
        if (action->text() == text && action->isEnabled()) {
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                              menu->actionGeometry(action).center());
            return;
        }
    }
}

//Close the active popup menu without choosing anything (a check-only
//visit still leaves the exec() loop).
void closeActiveMenu() {
    if (QMenu* menu = activeMenu())
        menu->close();
}

//Accept the active input dialog with the given text.
void acceptInputDialog(const QString& text) {
    if (QInputDialog* dialog =
            qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
        dialog->setTextValue(text);
        acceptDialog(dialog);
    }
}

//Menu handlers open their follow-up modal SYNCHRONOUSLY inside the
//trigger call, so the answer cannot be queued from after the menu step
//(it would deadlock behind the nested loop). Retry instead: the helper
//re-fires until the expected modal shows up, then answers it.
void acceptInputDialogSoon(const QString& text, int retries = 20) {
    //Zero-delay retries would burn out inside the menu's loop before
    //the nested dialog appears; 20ms spans the transition.
    QTimer::singleShot(20, [text, retries]() {
        if (qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
            acceptInputDialog(text);
        } else if (retries > 0) {
            acceptInputDialogSoon(text, retries - 1);
        }
    });
}

//Same retry pattern for a message box (see acceptInputDialogSoon).
void answerMessageBoxSoon(QMessageBox::StandardButton button,
                          int retries = 20) {
    QTimer::singleShot(20, [button, retries]() {
        QMessageBox* box =
            qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (box != nullptr && box->button(button) != nullptr)
            box->button(button)->click();
        else if (retries > 0)
            answerMessageBoxSoon(button, retries - 1);
    });
}

} // namespace

class TestMainWindow : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        //Static QFileDialog::get* calls must produce drivable QFileDialog
        //widgets, not native platform dialogs.
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        qRegisterMetaType<nlang::CompileLogItemInfo>(
            "nlang::CompileLogItemInfo");
        //The MainWindow ctor restores layout from DEFAULT-constructed
        //QSettings: pin the app name so tests never touch the real
        //nide registry entry, and scope it by the per-tree token the
        //ctest wrapper exports so concurrent build trees own distinct
        //registry keys (D-12; a token-less direct run keeps the legacy
        //name).
        QCoreApplication::setOrganizationName(QStringLiteral("NLang"));
        QCoreApplication::setApplicationName(nlang::nideTestApplicationName(
            QStringLiteral("nide-test")));
        //A build-output test that fails mid-way leaves the key behind
        //(QVERIFY returns early): start every run from the unset state.
        QSettings().remove("ide/buildOutputDir");
    }

    //D-12: the QSettings application name this process pins must be
    //scoped by the per-tree token the ctest wrapper exports
    //(NLANG_TEST_TREE_TOKEN, the MD5 of the configuring binary
    //directory): concurrent ctest trees may not share one registry key
    //under the "NLang" organization, and none may share the product's
    //"nide". The key-segment bound the derived name must satisfy —
    //length far under the 255-char registry key-name limit, character
    //set inside [A-Za-z0-9_.-], never the hierarchy-separating
    //backslash — is pinned by this case against the fixed prefix and
    //the fixed-length token instead of an external-document citation.
    void applicationNameScopedByTreeToken() {
        const QByteArray token = qgetenv("NLANG_TEST_TREE_TOKEN");
        QVERIFY2(token.size() == 32,
                 "the ctest wrapper must export a 32-char tree token");
        for (const char c : token) {
            QVERIFY2((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'),
                     "the tree token must stay in the MD5's lowercase-hex shape");
        }
        QCOMPARE(QCoreApplication::applicationName(),
                 QStringLiteral("nide-test-")
                     + QString::fromLatin1(token));
        //The same derivation, driven directly, must satisfy the
        //key-segment bounds for an arbitrary prefix (registry key-name
        //length limit, hierarchy separator, key-name charset).
        const QString derived = nlang::nideTestApplicationName(
            QStringLiteral("pin-segment"));
        QVERIFY(derived.size() < 255);
        QVERIFY(!derived.contains(QLatin1Char('\\')));
        for (const QChar ch : derived) {
            const ushort code = ch.unicode();
            QVERIFY2((code >= 'A' && code <= 'Z')
                         || (code >= 'a' && code <= 'z')
                         || (code >= '0' && code <= '9')
                         || code == ushort('_') || code == ushort('.')
                         || code == ushort('-'),
                     "the derived name must stay inside the key-name set");
        }
        //Two distinct tree tokens scope to two distinct names.
        qputenv("NLANG_TEST_TREE_TOKEN",
                "00000000000000000000000000000000");
        const QString firstScoped = nlang::nideTestApplicationName(
            QStringLiteral("nide-test"));
        qputenv("NLANG_TEST_TREE_TOKEN",
                "0000000000000000000000000000000f");
        QVERIFY2(firstScoped != nlang::nideTestApplicationName(
                                    QStringLiteral("nide-test")),
                 "distinct tree tokens must scope distinct names");
        //A malformed token (wrong length or wrong alphabet) falls back
        //to the legacy name; then the real token is restored.
        qputenv("NLANG_TEST_TREE_TOKEN", "deadbeef");
        QCOMPARE(nlang::nideTestApplicationName(
                     QStringLiteral("nide-test")),
                 QStringLiteral("nide-test"));
        qputenv("NLANG_TEST_TREE_TOKEN",
                "ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ");
        QCOMPARE(nlang::nideTestApplicationName(
                     QStringLiteral("nide-test")),
                 QStringLiteral("nide-test"));
        qputenv("NLANG_TEST_TREE_TOKEN", token);
    }

    //Hang diagnosability: QTest's -o log is exclusively locked for the
    //whole run, so an outside watcher cannot tail it. This sidecar
    //appends one line per finished function (own open/close, so the
    //file is readable between writes); tools/qtest_progress.py tails
    //it to report live per-function timing. Invoked reflectively by
    //the QtTest framework (slots, not virtual overrides). A missing
    //directory (a direct run from elsewhere) simply skips the log.
    void cleanup() {
        QFile log(QStringLiteral("qtest_logs/test_mainwindow.live.txt"));
        if (QDir().mkpath(QStringLiteral("qtest_logs"))
            && log.open(QIODevice::Append | QIODevice::Text)) {
            log.write(QByteArray(QTest::currentTestFunction())
                      + ' '
                      + QByteArray::number(
                          QDateTime::currentMSecsSinceEpoch())
                      + '\n');
        }
    }

    //--- initial state ---

    void testInitialMenuState() {
        MainWindow window;

        QVERIFY(!act(window, "actSaveFile")->isEnabled());
        QVERIFY(!act(window, "actSaveFileAs")->isEnabled());
        QVERIFY(!act(window, "actCloseFile")->isEnabled());
        QVERIFY(!act(window, "actSaveProject")->isEnabled());
        QVERIFY(!act(window, "actCloseProject")->isEnabled());
        QVERIFY(!act(window, "actAddExistFile")->isEnabled());
        QVERIFY(!act(window, "actAddNewFile")->isEnabled());
        QVERIFY(!act(window, "actRemoveFile")->isEnabled());
        QVERIFY(!act(window, "actProjectProp")->isEnabled());
        QVERIFY(!act(window, "actBuild")->isEnabled());
        QVERIFY(!act(window, "actSaveSolution")->isEnabled());
        QVERIFY(!act(window, "actCloseSolution")->isEnabled());
        QVERIFY(act(window, "actNewSolution")->isEnabled());
        QVERIFY(act(window, "actOpenSolution")->isEnabled());
        //Start needs a selected project AND an idle run; Stop only a
        //running process. Neither holds initially.
        QVERIFY(!act(window, "actStartRunning")->isEnabled());
        QVERIFY(!act(window, "actStopRunning")->isEnabled());
        QVERIFY(!act(window, "actGotoDefinition")->isEnabled());
        QCOMPARE(tabCodes(window)->count(), 0);
        QCOMPARE(solutionView(window)->model()->rowCount(), 0);
    }

    void testAboutShowsVersion() {
        MainWindow window;
        QMessageBox* box = nullptr;
        QString aboutText;
        inExec([&] {
            box = qobject_cast<QMessageBox*>(
                QApplication::activeModalWidget());
            if (box) {
                aboutText = box->text();
                box->accept();
            }
        });
        act(window, "actHelpAbout")->trigger();
        QVERIFY(box != nullptr);
        //Only the version substring and the GitHub anchor are pinned: the
        //prose is translatable and the locale may differ from English in
        //this environment. The anchor markup is what turns the address
        //into a clickable link.
        QVERIFY2(aboutText.contains(QLatin1String(NLANG_VERSION)),
                 qPrintable(aboutText));
        QVERIFY2(aboutText.contains(
                     QLatin1String("<a href=\"https://github.com/dliting/nlang\">")),
                 qPrintable(aboutText));
    }

    //--- solution lifecycle ---

    void testNewSolution() {
        MainWindow window;
        act(window, "actNewSolution")->trigger();

        QAbstractItemModel* model = solutionView(window)->model();
        QCOMPARE(model->rowCount(), 1);
        const QModelIndex solutionIndex = model->index(0, 0);
        QCOMPARE(solutionIndex.data().toString(), QString("Solution1"));
        QCOMPARE(model->rowCount(solutionIndex), 0);  // no projects yet
        QVERIFY(act(window, "actSaveSolution")->isEnabled());
        QVERIFY(act(window, "actCloseSolution")->isEnabled());
        //Nothing is selected: project-scoped actions stay off.
        QVERIFY(!act(window, "actBuild")->isEnabled());
    }

    void testCloseSolutionDiscardDirty() {
        MainWindow window;
        act(window, "actNewSolution")->trigger();

        //Adding a project marks the solution dirty (solution-level
        //state, not per-project isDirty).
        QTemporaryDir dir;
        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();
        QVERIFY(act(window, "actBuild")->isEnabled());  // project selected

        inExec([&] { answerMessageBox(QMessageBox::Discard); });
        act(window, "actCloseSolution")->trigger();

        QCOMPARE(solutionView(window)->model()->rowCount(), 0);
        QVERIFY(!act(window, "actSaveSolution")->isEnabled());
        QVERIFY(!act(window, "actBuild")->isEnabled());
    }

    //Opening a project with no solution open auto-creates a wrapper;
    //that scaffolding alone must never read as unsaved changes at close
    //(nothing user-visible was modified -- the phantom-prompt bug).
    void testCloseSolutionSilentAfterOpenProjectOnly() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        QVERIFY(act(window, "actBuild")->isEnabled());  // project open

        ModalTripwire noPhantomPrompt(
            [] { failOnMessageBox("close must stay silent when only the "
                                  "implicit wrapper exists"); });
        act(window, "actCloseSolution")->trigger();

        QCOMPARE(solutionView(window)->model()->rowCount(), 0);
        QVERIFY(!act(window, "actSaveSolution")->isEnabled());
    }

    //A project AUTHORED through the New Project dialog (all-default
    //properties, no file added, nothing written to disk) is user work:
    //closing must prompt even though the surrounding solution is the
    //implicit wrapper. Before the born-unsaved fix this exact flow
    //closed silently and dropped the project.
    void testClosePromptsAfterNewProject() {
        MainWindow window;
        QTemporaryDir dir;
        inExec([&] { acceptProjectDialogDefaults("App", dir.path()); });
        act(window, "actNewProject")->trigger();  // implicit wrapper
        QVERIFY(act(window, "actBuild")->isEnabled());

        bool prompted = false;
        ModalTripwire guard([&] {
            prompted = true;
            answerMessageBox(QMessageBox::Discard);
        });
        act(window, "actCloseSolution")->trigger();

        QVERIFY(prompted);
        QCOMPARE(solutionView(window)->model()->rowCount(), 0);
        QVERIFY(!QFileInfo::exists(
            QDir(dir.path()).filePath("App.nproj")));  // discard kept
    }

    //Save at close routes by domain state: the wrapper has no file of
    //its own, so only the dirty project is written to its own .nproj --
    //no .nsln name may be demanded for scaffolding the user never
    //created.
    void testCloseSolutionSavesDirtyProjectWithoutNsln() {
        MainWindow window;
        QTemporaryDir dir;
        QString nprojPath, mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        openFixtureProject(window, dir.path());

        //A real user change: a tree rename marks the project dirty.
        renameViaTree(window, "renamed.n");

        //The close prompt is legitimate (a project is dirty) and gets
        //Save; the tripwire only fails a PHANTOM .nsln name demand.
        inExec([&] { answerMessageBox(QMessageBox::Save); });
        ModalTripwire noNslnDialog([] {
            failOnFileDialog("wrapper save must not ask for a .nsln name");
        });
        act(window, "actCloseSolution")->trigger();

        QVERIFY(readTextFile(nprojPath).contains("renamed.n"));
        QCOMPARE(solutionView(window)->model()->rowCount(), 0);
    }

    //Once the user names and saves the wrapper (Save Solution), it is
    //first-class: later membership changes prompt again at close.
    void testSavedWrapperBecomesPrompting() {
        MainWindow window;
        QTemporaryDir dir;
        QString nprojPath, mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        const QString slnPath = QDir(dir.path()).filePath("Wrapper.nsln");
        openFixtureProject(window, dir.path());

        inExec([&] { acceptFileDialog(slnPath); });
        act(window, "actSaveSolution")->trigger();
        QVERIFY(QFileInfo::exists(slnPath));

        //A second project is a membership change on a first-class
        //solution -- user work again.
        QTemporaryDir secondDir;
        inExec([&] { acceptProjectDialog("Second", secondDir.path()); });
        act(window, "actNewProject")->trigger();

        inExec([&] { answerMessageBox(QMessageBox::Discard); });
        act(window, "actCloseSolution")->trigger();
        QCOMPARE(solutionView(window)->model()->rowCount(), 0);
    }

    void testOpenSolution() {
        MainWindow window;
        QTemporaryDir dir;
        QString nprojPath;
        QString mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        const QString slnPath = QDir(dir.path()).filePath("IdeSln.nsln");
        writeFile(slnPath,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<Solution name=\"Sln\">\n"
            "  <Projects>\n"
            "    <Project path=\"App/App.nproj\"/>\n"
            "  </Projects>\n"
            "</Solution>\n");

        inExec([&] { acceptFileDialog(slnPath); });
        act(window, "actOpenSolution")->trigger();

        QAbstractItemModel* model = solutionView(window)->model();
        QCOMPARE(model->rowCount(), 1);
        const QModelIndex solutionIndex = model->index(0, 0);
        QCOMPARE(solutionIndex.data().toString(), QString("Sln"));
        //Deep load: the project and its file arrived too.
        const QModelIndex projectIndex = model->index(0, 0, solutionIndex);
        QCOMPARE(projectIndex.data().toString(), QString("App"));
        QCOMPARE(model->rowCount(projectIndex), 1);
        //Loading selects nothing: project-scoped actions stay off.
        QVERIFY(!act(window, "actBuild")->isEnabled());
    }

    //--- library code assistance (signature help / completion / F12) ---

    void testF12OpensStdLibDefinition() {
        MainWindow window;
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("app.n");
        writeFile(srcPath,
            "import io;\n"
            "public int main() {\n"
            "    io.printLine(\"hi\");\n"
            "    return 0;\n"
            "}\n");

        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        // Put the cursor inside "print" on the io.printLine line.
        QTextBlock block = src->document()->findBlockByNumber(2);
        QVERIFY(block.isValid());
        const int nameCol = block.text().indexOf("print");
        QVERIFY(nameCol >= 0);
        QTextCursor atName(block);
        atName.setPosition(block.position() + nameCol + 2);
        src->setTextCursor(atName);

        const int tabsBefore = tabCodes(window)->count();
        QTest::keyClick(src, Qt::Key_F12);

        // F12 opened one more tab showing the stdlib declaration.
        QCOMPARE(tabCodes(window)->count(), tabsBefore + 1);
        CodeEditor* lib = currentCode(window);
        QVERIFY(lib != nullptr && lib != src);
        QVERIFY(lib->toPlainText().contains("native void print"));
        // The cursor landed on the print declaration line.
        QVERIFY(lib->textCursor().block().text().contains("print"));
    }

    void testF6OpensStdLibDefinition() {
        MainWindow window;
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("app.n");
        writeFile(srcPath,
            "import io;\n"
            "public int main() {\n"
            "    io.printLine(\"hi\");\n"
            "    return 0;\n"
            "}\n");

        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        QTextBlock block = src->document()->findBlockByNumber(2);
        const int nameCol = block.text().indexOf("print");
        QTextCursor atName(block);
        atName.setPosition(block.position() + nameCol + 2);
        src->setTextCursor(atName);

        const int tabsBefore = tabCodes(window)->count();
        QTest::keyClick(src, Qt::Key_F6);

        QCOMPARE(tabCodes(window)->count(), tabsBefore + 1);
        CodeEditor* lib = currentCode(window);
        QVERIFY(lib != nullptr && lib != src);
        QVERIFY(lib->textCursor().block().text().contains("print"));
    }

    void testCtrlClickOpensStdLibDefinition() {
        MainWindow window;
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("app.n");
        writeFile(srcPath,
            "import io;\n"
            "public int main() {\n"
            "    io.printLine(\"hi\");\n"
            "    return 0;\n"
            "}\n");

        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        //Click the middle of "print" with Ctrl held.
        QTextBlock block = src->document()->findBlockByNumber(2);
        const int nameCol = block.text().indexOf("print");
        QTextCursor atName(block);
        atName.setPosition(block.position() + nameCol + 2);
        src->setTextCursor(atName);
        const QPoint clickPoint = src->cursorRect(atName).center();

        const int tabsBefore = tabCodes(window)->count();
        QTest::mouseClick(src->viewport(), Qt::LeftButton,
            Qt::ControlModifier, clickPoint);

        QCOMPARE(tabCodes(window)->count(), tabsBefore + 1);
        CodeEditor* lib = currentCode(window);
        QVERIFY(lib != nullptr && lib != src);
        QVERIFY(lib->textCursor().block().text().contains("print"));
    }

    void testGoToDefinitionOpensProjectFile() {
        MainWindow window;
        QTemporaryDir dir;
        const QDir appDir(QDir(dir.path()).filePath("App"));
        QVERIFY(appDir.mkpath("."));
        writeFile(QDir(dir.path()).filePath("App/App.nproj"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<Project name=\"App\">\n"
            "  <Sources>\n"
            "    <File path=\"main.n\"/>\n"
            "  </Sources>\n"
            "</Project>\n");
        //A sibling package: util.n next to the .nproj is the package
        //"util" (the flat local-directory layer the compiler searches).
        writeFile(appDir.filePath("util.n"),
            "public string greet(string who) {\n"
            "    return \"hi \" + who;\n"
            "}\n");
        writeFile(appDir.filePath("main.n"),
            "import util;\n"
            "public int main() {\n"
            "    util.greet(\"world\");\n"
            "    return 0;\n"
            "}\n");

        inExec([&] {
            acceptFileDialog(QDir(dir.path()).filePath("App/App.nproj"));
        });
        act(window, "actOpenProject")->trigger();
        inExec([&] { acceptFileDialog(appDir.filePath("main.n")); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        QTextBlock block = src->document()->findBlockByNumber(2);
        const int nameCol = block.text().indexOf("greet");
        QTextCursor atName(block);
        atName.setPosition(block.position() + nameCol + 2);
        src->setTextCursor(atName);

        const int tabsBefore = tabCodes(window)->count();
        QTest::keyClick(src, Qt::Key_F6);

        //The jump opened util.n at the greet declaration.
        QCOMPARE(tabCodes(window)->count(), tabsBefore + 1);
        CodeEditor* util = currentCode(window);
        QVERIFY(util != nullptr && util != src);
        QVERIFY(util->toPlainText().contains("string greet"));
        QVERIFY(util->textCursor().block().text().contains("greet"));
    }

    void testGoToDefinitionFromImportOpensStdLibModule() {
        MainWindow window;
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("app.n");
        writeFile(srcPath,
            "import io;\n"
            "public int main() {\n"
            "    return 0;\n"
            "}\n");

        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        //The cursor inside the "io" of the import statement: the
        //package chain itself is the jump target.
        QTextBlock block = src->document()->findBlockByNumber(0);
        const int importCol = block.text().indexOf("io");
        QVERIFY(importCol >= 0);
        QTextCursor atName(block);
        atName.setPosition(block.position() + importCol + 1);
        src->setTextCursor(atName);

        const int tabsBefore = tabCodes(window)->count();
        QTest::keyClick(src, Qt::Key_F12);

        QCOMPARE(tabCodes(window)->count(), tabsBefore + 1);
        CodeEditor* lib = currentCode(window);
        QVERIFY(lib != nullptr && lib != src);
        QVERIFY(lib->toPlainText().contains("native void print"));
    }

    void testCtrlClickOnImportOpensProjectFile() {
        MainWindow window;
        QTemporaryDir dir;
        const QDir appDir(QDir(dir.path()).filePath("App"));
        QVERIFY(appDir.mkpath("."));
        writeFile(QDir(dir.path()).filePath("App/App.nproj"),
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<Project name=\"App\">\n"
            "  <Sources>\n"
            "    <File path=\"main.n\"/>\n"
            "  </Sources>\n"
            "</Project>\n");
        writeFile(appDir.filePath("util.n"),
            "public string greet(string who) {\n"
            "    return \"hi \" + who;\n"
            "}\n");
        writeFile(appDir.filePath("main.n"),
            "import util;\n"
            "public int main() {\n"
            "    return 0;\n"
            "}\n");

        inExec([&] {
            acceptFileDialog(QDir(dir.path()).filePath("App/App.nproj"));
        });
        act(window, "actOpenProject")->trigger();
        inExec([&] { acceptFileDialog(appDir.filePath("main.n")); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        QTextBlock block = src->document()->findBlockByNumber(0);
        const int importCol = block.text().indexOf("util");
        QVERIFY(importCol >= 0);
        QTextCursor atImport(block);
        atImport.setPosition(block.position() + importCol + 2);
        src->setTextCursor(atImport);
        const QPoint clickPoint = src->cursorRect(atImport).center();

        const int tabsBefore = tabCodes(window)->count();
        QTest::mouseClick(src->viewport(), Qt::LeftButton,
            Qt::ControlModifier, clickPoint);

        QCOMPARE(tabCodes(window)->count(), tabsBefore + 1);
        CodeEditor* util = currentCode(window);
        QVERIFY(util != nullptr && util != src);
        QVERIFY(util->toPlainText().contains("string greet"));
    }

    void testGotoDefinitionMenuAction() {
        MainWindow window;
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("app.n");
        writeFile(srcPath,
            "import io;\n"
            "public int main() {\n"
            "    return 0;\n"
            "}\n");

        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);
        QAction* gotoAction = act(window, "actGotoDefinition");
        QVERIFY(gotoAction != nullptr);

        //Cursor on the import package: the menu action is live and jumps.
        QTextBlock block = src->document()->firstBlock();
        const int importCol = block.text().indexOf("io");
        QTextCursor atImport(block);
        atImport.setPosition(block.position() + importCol + 1);
        src->setTextCursor(atImport);
        QVERIFY(gotoAction->isEnabled());

        const int tabsBefore = tabCodes(window)->count();
        gotoAction->trigger();
        QCOMPARE(tabCodes(window)->count(), tabsBefore + 1);
        CodeEditor* lib = currentCode(window);
        QVERIFY(lib != nullptr && lib != src);
        QVERIFY(lib->toPlainText().contains("native void print"));

        //Cursor away from any jump target: the action grays out (the
        //now-current editor drives it).
        QTextCursor atEnd(lib->document());
        atEnd.movePosition(QTextCursor::End);
        lib->setTextCursor(atEnd);
        QVERIFY(!gotoAction->isEnabled());
    }

    void testCompletionAfterPackageDot() {
        MainWindow window;
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("snippet.n");
        writeFile(srcPath, "public int main() {\n    return 0;\n}\n");

        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);
        src->setPlainText("io");
        QTextCursor cursor = src->textCursor();
        cursor.movePosition(QTextCursor::End);
        src->setTextCursor(cursor);

        QTest::keyClick(src, Qt::Key_Period);

        const QList<QListWidget*> popups =
            src->findChildren<QListWidget*>();
        QVERIFY2(!popups.isEmpty(), "completion popup must open after io.");
        // io has 22 functions: print/write/eprint, the input face
        // (hasInput/readLine/readToken/readChar), readFile/writeFile/
        // appendFile, the five typed readers, the park/byte face
        // (parkForIo/toBytes/fromBytes), and the Base64 codecs
        // (base64Encode/base64Decode/base64UrlEncode/base64UrlDecode).
        QCOMPARE(popups.constFirst()->count(), 22);

        // Picking an entry inserts the function name.
        QListWidgetItem* first = popups.constFirst()->item(0);
        popups.constFirst()->setCurrentItem(first);
        QTest::keyClick(popups.constFirst(), Qt::Key_Enter);
        QVERIFY(src->toPlainText().startsWith("io."));
        QVERIFY(src->toPlainText().contains(
            first->text()));
    }

    void testCompletionDismissesOnOutsideInteraction() {
        MainWindow window;
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("snippet.n");
        writeFile(srcPath, "public int main() {\n    return 0;\n}\n");

        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();

        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);
        window.show();
        QVERIFY2(QTest::qWaitForWindowExposed(&window),
                 "the main window must be on screen before its widgets are driven");

        // Open the package completion popup ("io" + '.').
        auto openPopup = [src] {
            src->setPlainText("io");
            QTextCursor cursor = src->textCursor();
            cursor.movePosition(QTextCursor::End);
            src->setTextCursor(cursor);
            QTest::keyClick(src, Qt::Key_Period);
        };
        // Visible completion popups of the editor (hidden-but-pending-
        // delete ones from a previous round are excluded).
        auto visiblePopups = [src] {
            QList<QListWidget*> visible;
            for (QListWidget* list : src->findChildren<QListWidget*>())
                if (list->isVisible())
                    visible.append(list);
            return visible;
        };

        // A click elsewhere in the editor repositions the cursor and
        // must close the popup like a menu. QTest delivers the click to
        // the widget directly, so no focus is needed for this round.
        openPopup();
        QVERIFY2(!visiblePopups().isEmpty(),
                 "the completion popup must open for 'io.'");
        QTest::mouseClick(src->viewport(), Qt::LeftButton);
        QVERIFY2(visiblePopups().isEmpty(),
                 "a click in the editor must close the completion popup");

        // Focus leaving the editor must close it too (focusOutEvent).
        // The focus change is delivered as the event Qt delivers it when
        // the user moves to another panel, rather than by asking the
        // window system for focus: only the foreground process has a
        // focus chain at all, and a test process run in parallel with
        // others is not guaranteed to be it. Measured in a red run —
        // show() plus setFocus() left the editor with hasFocus false for
        // the whole test, so clearFocus() fired no focus-out event and
        // the assertion below proved nothing but the widget's own state.
        openPopup();
        QVERIFY2(!visiblePopups().isEmpty(),
                 "the completion popup must open for 'io.'");
        QFocusEvent focusOut(QEvent::FocusOut, Qt::OtherFocusReason);
        QApplication::sendEvent(src, &focusOut);
        QTest::qWait(100);
        QVERIFY2(visiblePopups().isEmpty(),
                 "losing focus must close the completion popup");
    }

    //--- projects ---

    void testNewProjectViaDialog() {
        MainWindow window;
        act(window, "actNewSolution")->trigger();

        QTemporaryDir dir;
        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();

        QAbstractItemModel* model = solutionView(window)->model();
        const QModelIndex solutionIndex = model->index(0, 0);
        QCOMPARE(model->rowCount(solutionIndex), 1);
        QCOMPARE(model->index(0, 0, solutionIndex).data().toString(),
                 QString("App"));
        //selectProject picked the new row: project actions are live.
        QVERIFY(act(window, "actBuild")->isEnabled());
        QVERIFY(act(window, "actSaveProject")->isEnabled());
        QVERIFY(act(window, "actAddNewFile")->isEnabled());
        //Creation only registers the project; the .nproj is not on disk.
        QVERIFY(!QFileInfo::exists(QDir(dir.path()).filePath("App.nproj")));
    }

    void testOpenProjectAndDoubleClickedFile() {
        MainWindow window;
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());

        QAbstractItemModel* model = solutionView(window)->model();
        QCOMPARE(projectIndex.data().toString(), QString("App"));
        QCOMPARE(model->rowCount(projectIndex), 1);
        const QModelIndex fileIndex = model->index(0, 0, projectIndex);
        QCOMPARE(fileIndex.data().toString(), QString("main.n"));
        QVERIFY(act(window, "actBuild")->isEnabled());
        //The project row (not a file) is selected after opening: file
        //removal stays unavailable until a file row is selected.
        QVERIFY(!act(window, "actRemoveFile")->isEnabled());

        //Double-clicking the file opens an editor with the disk content.
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
                                  Q_ARG(QModelIndex, fileIndex));
        QCOMPARE(tabCodes(window)->count(), 1);
        QCOMPARE(tabCodes(window)->tabText(0), QString("main.n"));
        QVERIFY(currentCode(window)->toPlainText().contains("return 42"));
        QVERIFY(act(window, "actSaveFile")->isEnabled());
    }

    void testRemoveFileFromProject() {
        MainWindow window;
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());

        const QModelIndex fileIndex =
            solutionView(window)->model()->index(0, 0, projectIndex);
        solutionView(window)->setCurrentIndex(fileIndex);
        QVERIFY(act(window, "actRemoveFile")->isEnabled());

        act(window, "actRemoveFile")->trigger();
        QCOMPARE(solutionView(window)->model()->rowCount(projectIndex), 0);
        QVERIFY(!act(window, "actRemoveFile")->isEnabled());
    }

    void testAddExistingFile() {
        MainWindow window;
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());

        const QString extraPath = QDir(dir.path()).filePath("App/util.n");
        writeFile(extraPath, "int util() { return 1; }\n");
        inExec([&] { acceptFileDialog(extraPath); });
        act(window, "actAddExistFile")->trigger();

        QCOMPARE(solutionView(window)->model()->rowCount(projectIndex), 2);
    }

    void testCloseProject() {
        //A loaded (clean) project closes silently -- no modal, nothing
        //to answer.
        {
            MainWindow window;
            QTemporaryDir dir;
            openFixtureProject(window, dir.path());
            QVERIFY(act(window, "actCloseProject")->isEnabled());

            act(window, "actCloseProject")->trigger();

            QAbstractItemModel* model = solutionView(window)->model();
            const QModelIndex solutionIndex = model->index(0, 0);
            QCOMPARE(model->rowCount(solutionIndex), 0);
            QVERIFY(!act(window, "actBuild")->isEnabled());
        }

        //A project with an added-but-unsaved file prompts once; Discard
        //removes it anyway.
        {
            MainWindow window;
            QTemporaryDir dir;
            openFixtureProject(window, dir.path());
            const QString extraPath =
                QDir(dir.path()).filePath("App/util.n");
            writeFile(extraPath, "int util() { return 1; }\n");
            inExec([&] { acceptFileDialog(extraPath); });
            act(window, "actAddExistFile")->trigger();

            inExec([&] { answerMessageBox(QMessageBox::Discard); });
            act(window, "actCloseProject")->trigger();

            QVERIFY(!act(window, "actBuild")->isEnabled());
        }
    }

    //--- editors ---

    void testEditorDirtySaveClose() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        const QString mainPath = QDir(dir.path()).filePath("App/main.n");
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));

        //An edit dirties the editor: the tab title gains a "*".
        currentCode(window)->appendPlainText("    int x = 1;");
        QCOMPARE(tabCodes(window)->tabText(0), QString("main.n*"));

        act(window, "actSaveFile")->trigger();
        QCOMPARE(tabCodes(window)->tabText(0), QString("main.n"));
        QFile onDisk(mainPath);
        QVERIFY(onDisk.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(onDisk.readAll()).contains("int x = 1;"));

        //A clean close prompts nothing.
        act(window, "actCloseFile")->trigger();
        QCOMPARE(tabCodes(window)->count(), 0);
    }

    void testSaveFileAs() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));

        const QString copyPath = QDir(dir.path()).filePath("App/copy.n");
        inExec([&] { acceptFileDialog(copyPath); });
        act(window, "actSaveFileAs")->trigger();

        QCOMPARE(tabCodes(window)->tabText(0), QString("copy.n"));
        QVERIFY(QFileInfo::exists(copyPath));
    }

    void testNewFileAddedToProject() {
        MainWindow window;
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());

        inExec([&] { acceptNewFileDialog("created.n"); });
        act(window, "actAddNewFile")->trigger();

        //The file exists on disk, joined the project, and is being edited.
        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("App/created.n")));
        QCOMPARE(solutionView(window)->model()->rowCount(projectIndex), 2);
        QCOMPARE(tabCodes(window)->count(), 1);
        QCOMPARE(tabCodes(window)->tabText(0), QString("created.n"));
    }

    void testNewFileFromMenuJoinsSelectedProject() {
        MainWindow window;
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());

        inExec([&] { acceptNewFileDialog("extra.n"); });
        act(window, "actNewFile")->trigger();

        //File->New joins the selected project, not just the editor tab.
        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("App/extra.n")));
        QCOMPARE(solutionView(window)->model()->rowCount(projectIndex), 2);
        QCOMPARE(solutionView(window)->currentIndex().data().toString(),
                 QString("extra.n"));
        QCOMPARE(tabCodes(window)->count(), 1);
        QCOMPARE(tabCodes(window)->tabText(0), QString("extra.n"));
    }

    void testNewFileFromMenuJoinsSoleProjectWithoutSelection() {
        MainWindow window;
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());

        //Selection moved to the solution root: no project row is
        //selected, so the sole project takes the file.
        solutionView(window)->setCurrentIndex(
            solutionView(window)->model()->index(0, 0));
        inExec([&] { acceptNewFileDialog("extra.n"); });
        act(window, "actNewFile")->trigger();

        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("App/extra.n")));
        QCOMPARE(solutionView(window)->model()->rowCount(projectIndex), 2);
        QCOMPARE(tabCodes(window)->count(), 1);
    }

    void testNewFileWithoutSolutionOpensStandaloneEditor() {
        MainWindow window;
        QTemporaryDir dir;

        //No solution open: the new file stays standalone, mirrored in
        //the tree's standalone group.
        inExec([&] { acceptNewFileDialog("extra.n", dir.path()); });
        act(window, "actNewFile")->trigger();

        QAbstractItemModel* model = solutionView(window)->model();
        QCOMPARE(model->rowCount(), 1);  // the standalone group
        QCOMPARE(model->index(0, 0).data().toString(),
                 QString("Standalone Files"));
        QCOMPARE(model->index(0, 0, model->index(0, 0)).data().toString(),
                 QString("extra.n"));
        QCOMPARE(tabCodes(window)->count(), 1);
        QCOMPARE(tabCodes(window)->tabText(0), QString("extra.n"));
        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("extra.n")));
    }

    //--- file rename (tree inline edit pipeline) ---

    void testRenameFileWithDirtyEditorSavesAndFollows() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        const QString oldPath = QDir(dir.path()).filePath("App/main.n");
        const QString newPath = QDir(dir.path()).filePath("App/renamed.n");

        currentCode(window)->appendPlainText("// dirty\n");
        renameViaTree(window, "renamed.n");

        //Save-then-rename: the dirty content reached the new name and
        //the old one is gone (a move, not a copy).
        QVERIFY(!QFileInfo::exists(oldPath));
        QVERIFY(QFileInfo::exists(newPath));
        QVERIFY(readTextFile(newPath).contains("// dirty"));
        //Tree and tab follow the new name; the editor is clean after
        //the implicit save (no asterisk).
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("renamed.n"));
        QCOMPARE(tabCodes(window)->tabText(0), QString("renamed.n"));
        //A later edit saves through the NEW path.
        currentCode(window)->appendPlainText("// more\n");
        act(window, "actSaveFile")->trigger();
        QVERIFY(readTextFile(newPath).contains("// more"));
    }

    void testRenameFileWithoutEditorOpen() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        const QString oldPath = QDir(dir.path()).filePath("App/main.n");
        const QString newPath = QDir(dir.path()).filePath("App/renamed.n");

        renameViaTree(window, "renamed.n");

        QVERIFY(!QFileInfo::exists(oldPath));
        QVERIFY(readTextFile(newPath).contains("return 42"));
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("renamed.n"));
        QCOMPARE(tabCodes(window)->count(), 0);
    }

    void testRenameFileInvalidNameRejected() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        const QString oldPath = QDir(dir.path()).filePath("App/main.n");

        inExec([&] { answerMessageBox(QMessageBox::Ok); });  // warning
        renameViaTree(window, "bad/name.n");

        //Nothing moved: disk, tree and editors all stay on the old name.
        QVERIFY(QFileInfo::exists(oldPath));
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("main.n"));
        QCOMPARE(tabCodes(window)->count(), 0);
    }

    void testRenameFileLockedOnDiskKeepsEverything() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        const QString oldPath = QDir(dir.path()).filePath("App/main.n");
        const QString newPath = QDir(dir.path()).filePath("App/renamed.n");

        //An external read handle's effect follows the host's locking
        //semantics: Windows enforces it (blocks both the disk rename
        //AND any write through the old path — verified the hard way),
        //so the rename fails, a warning dialog opens, and everything
        //stays on the old path. POSIX locks are advisory: the rename
        //succeeds and everything follows the new name.
        QFile lock(oldPath);
        QVERIFY(lock.open(QIODevice::ReadOnly));
#ifdef _WIN32
        inExec([&] { answerMessageBox(QMessageBox::Ok); });  // warning
        renameViaTree(window, "renamed.n");

        QVERIFY(QFileInfo::exists(oldPath));
        QVERIFY(!QFileInfo::exists(newPath));
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("main.n"));
        //The editor kept the old path: once the lock is gone, a later
        //edit saves through it (nothing was redirected to the new name).
        lock.close();
        currentCode(window)->appendPlainText("// still here\n");
        act(window, "actSaveFile")->trigger();
        QVERIFY(readTextFile(oldPath).contains("// still here"));
#else
        renameViaTree(window, "renamed.n");

        QVERIFY(!QFileInfo::exists(oldPath));
        QVERIFY(QFileInfo::exists(newPath));
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("renamed.n"));
        //The editor retargeted to the new name: a later edit saves the
        //new path (no warning dialog opens on the success path).
        lock.close();
        currentCode(window)->appendPlainText("// moved\n");
        act(window, "actSaveFile")->trigger();
        QVERIFY(readTextFile(newPath).contains("// moved"));
#endif
    }

    void testRenameCaseVariantChangesCasingEverywhere() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        currentCode(window)->appendPlainText("// dirty\n");

        renameViaTree(window, "Main.n");

        //exists() folds case on Windows, so read the directory's actual
        //entry names: the casing must have moved.
        QVERIFY(QDir(QDir(dir.path()).filePath("App"))
                    .entryList(QStringList() << "*.n", QDir::Files)
                    .contains("Main.n"));
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("Main.n"));
        //The dirty save ran before the move, so the tab is clean.
        QCOMPARE(tabCodes(window)->tabText(0), QString("Main.n"));
        QVERIFY(readTextFile(QDir(dir.path()).filePath("App/Main.n"))
                    .contains("// dirty"));
    }

    void testRenameDomainRejectionRollsDiskBack() {
        MainWindow window;
        QTemporaryDir dir;
        QString nprojPath;
        QString mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        //A stale project entry: ghost.n is listed in the .nproj but
        //absent on disk, so the disk-exists check passes and only the
        //domain's dedup catches the clash.
        writeFile(nprojPath,
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<Project name=\"App\">\n"
            "  <Sources>\n"
            "    <File path=\"main.n\"/>\n"
            "    <File path=\"ghost.n\"/>\n"
            "  </Sources>\n"
            "</Project>\n");
        inExec([&] { acceptFileDialog(nprojPath); });
        act(window, "actOpenProject")->trigger();

        const QString ghostPath = QDir(dir.path()).filePath("App/ghost.n");
        inExec([&] { answerMessageBox(QMessageBox::Ok); });  // error
        renameViaTree(window, "ghost.n");

        //The rollback restored the pre-rename disk state.
        QVERIFY(QFileInfo::exists(mainPath));
        QVERIFY(!QFileInfo::exists(ghostPath));
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("main.n"));
    }

    //--- context menus (tree + tab bar) ---

    void testTreeContextMenuRenameEditsInPlace() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        const QString newPath = QDir(dir.path()).filePath("App/renamed.n");

        QTreeView* view = solutionView(window);
        const QModelIndex fileIndex = firstFileIndex(window);
        const QPoint pos = view->visualRect(fileIndex).center();
        inExec([&] { clickMenuAction(MainWindow::tr("Rename (F2)")); });
        QMetaObject::invokeMethod(view, "customContextMenuRequested",
                                  Q_ARG(QPoint, pos));

        //The handler opened the inline editor once the menu closed.
        QLineEdit* nameEdit = view->findChild<QLineEdit*>();
        QVERIFY2(nameEdit != nullptr, "inline editor must be open");
        nameEdit->setText("renamed.n");
        QMetaObject::invokeMethod(view, "commitData",
                                  Q_ARG(QWidget*, nameEdit));

        QVERIFY(QFileInfo::exists(newPath));
        QCOMPARE(firstFileIndex(window).data().toString(),
                 QString("renamed.n"));
    }

    void testTreeContextMenuRenameDisabledOnProjectRow() {
        MainWindow window;
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());
        QTreeView* view = solutionView(window);
        const QPoint pos = view->visualRect(projectIndex).center();

        inExec([&] {
            QMenu* menu = activeMenu();
            QVERIFY2(menu != nullptr, "context menu must open");
            for (QAction* action : menu->actions()) {
                if (action->text() == MainWindow::tr("Rename (F2)"))
                    QVERIFY(!action->isEnabled());
            }
            menu->close();
        });
        QMetaObject::invokeMethod(view, "customContextMenuRequested",
                                  Q_ARG(QPoint, pos));
    }

    void testTabContextMenuRenameViaInputDialog() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        const QString newPath = QDir(dir.path()).filePath("App/renamed.n");

        //The menu handler opens the input dialog synchronously inside
        //its trigger, so the answer is scheduled as a retry (see
        //acceptInputDialogSoon).
        QTabBar* bar = tabCodes(window)->tabBar();
        const QPoint pos = bar->tabRect(0).center();
        acceptInputDialogSoon("renamed.n");
        inExec([&] { clickMenuAction(MainWindow::tr("Rename...")); });
        QMetaObject::invokeMethod(bar, "customContextMenuRequested",
                                  Q_ARG(QPoint, pos));

        QVERIFY(QFileInfo::exists(newPath));
        QCOMPARE(tabCodes(window)->tabText(0), QString("renamed.n"));
    }

    //A file opened outside any project: the tab menu is its only rename
    //entry, and the pipeline runs with trackedFile == null (no domain,
    //no tree selection -- just disk + editor).
    void testTabContextMenuRenameStandaloneFile() {
        MainWindow window;
        QTemporaryDir dir;
        const QString oldPath = QDir(dir.path()).filePath("solo.n");
        writeFile(oldPath, kMainSource);
        inExec([&] { acceptFileDialog(oldPath); });
        act(window, "actOpenFile")->trigger();
        const QString newPath = QDir(dir.path()).filePath("solo2.n");

        //Before the rename: the tree's group row mirrors the old name.
        QAbstractItemModel* treeModel = solutionView(window)->model();
        QCOMPARE(treeModel->index(0, 0, treeModel->index(0, 0))
                     .data().toString(),
                 QString("solo.n"));

        QTabBar* bar = tabCodes(window)->tabBar();
        const QPoint pos = bar->tabRect(0).center();
        acceptInputDialogSoon("solo2.n");
        inExec([&] { clickMenuAction(MainWindow::tr("Rename...")); });
        QMetaObject::invokeMethod(bar, "customContextMenuRequested",
                                  Q_ARG(QPoint, pos));

        QVERIFY(!QFileInfo::exists(oldPath));
        QVERIFY(readTextFile(newPath).contains("return 42"));
        QCOMPARE(tabCodes(window)->tabText(0), QString("solo2.n"));
        //The group row followed the rename for free
        //(onEditorSaveStateChanged ends in updateMenuState).
        QCOMPARE(treeModel->index(0, 0).data().toString(),
                 QString("Standalone Files"));
        QCOMPARE(treeModel->index(0, 0, treeModel->index(0, 0))
                     .data().toString(),
                 QString("solo2.n"));
    }

    void testTabContextMenuSaveNonCurrentTab() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        const QString mainPath = QDir(dir.path()).filePath("App/main.n");
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        const QString secondPath = QDir(dir.path()).filePath("App/second.n");
        writeFile(secondPath, kMainSource);
        inExec([&] { acceptFileDialog(secondPath); });
        act(window, "actOpenFile")->trigger();

        //main.n is dirty AND a background tab.
        tabCodes(window)->setCurrentIndex(0);
        currentCode(window)->appendPlainText("// dirty\n");
        QCOMPARE(tabCodes(window)->tabText(0), QString("main.n*"));
        tabCodes(window)->setCurrentIndex(1);

        QTabBar* bar = tabCodes(window)->tabBar();
        const QPoint pos = bar->tabRect(0).center();
        inExec([&] { clickMenuAction(MainWindow::tr("Save")); });
        QMetaObject::invokeMethod(bar, "customContextMenuRequested",
                                  Q_ARG(QPoint, pos));

        //The save reached the background tab (and it became current,
        //like the menu's other file actions).
        QCOMPARE(tabCodes(window)->tabText(0), QString("main.n"));
        QCOMPARE(tabCodes(window)->currentIndex(), 0);
        QVERIFY(readTextFile(mainPath).contains("// dirty"));
    }

    void testTabContextMenuCloseOthers() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        const QString secondPath = QDir(dir.path()).filePath("App/second.n");
        writeFile(secondPath, kMainSource);
        inExec([&] { acceptFileDialog(secondPath); });
        act(window, "actOpenFile")->trigger();

        //main.n (tab 0) dirty; keep tab 1.
        tabCodes(window)->setCurrentIndex(0);
        currentCode(window)->appendPlainText("// dirty\n");
        QCOMPARE(tabCodes(window)->count(), 2);

        QTabBar* bar = tabCodes(window)->tabBar();
        const QPoint pos = bar->tabRect(1).center();
        //The dirty tab's prompt opens synchronously inside the menu
        //action, hence the retry-based answer.
        answerMessageBoxSoon(QMessageBox::Discard);
        inExec([&] { clickMenuAction(MainWindow::tr("Close Others")); });
        QMetaObject::invokeMethod(bar, "customContextMenuRequested",
                                  Q_ARG(QPoint, pos));

        QCOMPARE(tabCodes(window)->count(), 1);
        QCOMPARE(tabCodes(window)->tabText(0), QString("second.n"));
    }

    //--- standalone files: tree membership ---

    void testOpenStandaloneFileJoinsTree() {
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo.n");
        writeFile(path, kMainSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();

        QAbstractItemModel* model = solutionView(window)->model();
        QCOMPARE(model->rowCount(), 1);  // group, no solution open
        QCOMPARE(model->index(0, 0).data().toString(),
                 QString("Standalone Files"));
        QCOMPARE(model->rowCount(model->index(0, 0)), 1);
        QCOMPARE(model->index(0, 0, model->index(0, 0)).data().toString(),
                 QString("solo.n"));
        QCOMPARE(tabCodes(window)->count(), 1);
    }

    void testCloseStandaloneTabRemovesGroupRow() {
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo.n");
        writeFile(path, kMainSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        QCOMPARE(solutionView(window)->model()->rowCount(), 1);

        // The tab-bar close path (same route as the close button).
        QMetaObject::invokeMethod(&window, "on_tabCodes_tabCloseRequested",
                                  Q_ARG(int, 0));
        QCOMPARE(solutionView(window)->model()->rowCount(), 0);
        QCOMPARE(tabCodes(window)->count(), 0);
    }

    void testOpenProjectAdoptsStandaloneEditor() {
        MainWindow window;
        QTemporaryDir dir;
        QString nprojPath, mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        // The project's file opened FIRST: standalone until tracked.
        inExec([&mainPath] { acceptFileDialog(mainPath); });
        act(window, "actOpenFile")->trigger();
        QAbstractItemModel* model = solutionView(window)->model();
        QCOMPARE(model->rowCount(), 1);  // the standalone group

        inExec([&nprojPath] { acceptFileDialog(nprojPath); });
        act(window, "actOpenProject")->trigger();
        // Tracked now: solution -> project -> main.n, no group row.
        QCOMPARE(model->rowCount(), 1);  // the solution root
        const QModelIndex solutionIndex = model->index(0, 0);
        QCOMPARE(model->rowCount(solutionIndex), 1);  // the project
        const QModelIndex projectIndex =
            model->index(0, 0, solutionIndex);
        QCOMPARE(model->rowCount(projectIndex), 1);   // the file
        QCOMPARE(model->index(0, 0, projectIndex).data().toString(),
                 QString("main.n"));

        // A second standalone editor under an OPEN solution: the group
        // sits at the solution root's end, and closing its tab removes
        // the group while the solution stays (open-state empty removal).
        const QString extra = QDir(dir.path()).filePath("extra.n");
        writeFile(extra, kMainSource);
        inExec([&extra] { acceptFileDialog(extra); });
        act(window, "actOpenFile")->trigger();
        QCOMPARE(model->rowCount(model->index(0, 0)), 2);  // project + group
        QMetaObject::invokeMethod(&window, "on_tabCodes_tabCloseRequested",
                                  Q_ARG(int, 1));  // extra's tab (0 = main.n)
        QCOMPARE(model->rowCount(model->index(0, 0)), 1);  // project only

        // Closing the solution flips main.n's editor back to standalone
        // (the reverse membership flip). The implicitly created wrapper
        // never prompts on its own (scaffolding is not user work), so
        // the close is silent; the tripwire answers any phantom prompt
        // a regression might reintroduce.
        ModalTripwire phantomCloseGuard(
            [] { answerMessageBox(QMessageBox::Discard); });
        act(window, "actCloseSolution")->trigger();
        QCOMPARE(model->rowCount(), 1);  // the group again
        QCOMPARE(model->index(0, 0).data().toString(),
                 QString("Standalone Files"));
        QCOMPARE(model->index(0, 0, model->index(0, 0)).data().toString(),
                 QString("main.n"));
    }

    //A standalone row only exists while its editor is open (the group
    //mirrors open untracked editors), so "reopen" here is the real
    //user-facing behavior: refocusing a backgrounded standalone tab
    //from the tree opens no second editor.
    void testDoubleClickStandaloneRowReopensTab() {
        MainWindow window;
        QTemporaryDir dir;
        //Names picked so path order (a.n < b.n) matches open order: the
        //group lists editors in EditorManager's path-keyed order.
        const QString firstPath = QDir(dir.path()).filePath("a.n");
        writeFile(firstPath, kMainSource);
        inExec([&firstPath] { acceptFileDialog(firstPath); });
        act(window, "actOpenFile")->trigger();
        const QString secondPath = QDir(dir.path()).filePath("b.n");
        writeFile(secondPath, kMainSource);
        inExec([&secondPath] { acceptFileDialog(secondPath); });
        act(window, "actOpenFile")->trigger();
        QCOMPARE(tabCodes(window)->count(), 2);

        //Focus moved on to b.n; double-clicking a.n's group row routes
        //through the standalone path (NT_StandaloneFile) and brings the
        //existing tab back.
        tabCodes(window)->setCurrentIndex(1);
        QAbstractItemModel* model = solutionView(window)->model();
        const QModelIndex firstIndex =
            model->index(0, 0, model->index(0, 0));  // group child 0: a.n
        QCOMPARE(firstIndex.data().toString(), QString("a.n"));
        QMetaObject::invokeMethod(&window, "on_tvwSolution_doubleClicked",
                                  Q_ARG(QModelIndex, firstIndex));
        QCOMPARE(tabCodes(window)->count(), 2);
        QCOMPARE(tabCodes(window)->currentIndex(), 0);
    }

    void testTreeContextMenuOnStandaloneRow() {
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo.n");
        writeFile(path, kMainSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        QAbstractItemModel* model = solutionView(window)->model();
        const QModelIndex fileIndex =
            model->index(0, 0, model->index(0, 0));
        solutionView(window)->setCurrentIndex(fileIndex);

        //activeMenu()'s three-level fallback (see the helper): a
        //synthetic QMenu::exec may register as neither active popup nor
        //active modal -- leaving it open would hang the test.
        inExec([] {
            QMenu* menu = activeMenu();
            QVERIFY2(menu != nullptr, "context menu must open");
            const QList<QAction*> actions = menu->actions();
            QVERIFY(actions.at(0)->isEnabled());    // Open
            QVERIFY(!actions.at(1)->isEnabled());   // Rename (F2)
            QVERIFY(!actions.at(2)->isEnabled());   // Remove
            menu->close();
        });
        const QPoint pos =
            solutionView(window)->visualRect(fileIndex).center();
        QMetaObject::invokeMethod(
            solutionView(window), "customContextMenuRequested",
            Q_ARG(QPoint, pos));
        //Drain the helper's singleShot even when the menu never opened,
        //so its failure lands on THIS test instead of the next one.
        QTest::qWait(1);
        QCOMPARE(tabCodes(window)->count(), 1);  // untouched
    }

    //--- standalone build / run ---

    void testCollapsedStandaloneGroupStaysCollapsed() {
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo_collapse.n");
        writeFile(path, kMainSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();

        QTreeView* view = solutionView(window);
        QAbstractItemModel* model = view->model();
        const QModelIndex groupIndex = model->index(0, 0);
        QCOMPARE(groupIndex.data().toString(),
                 QString("Standalone Files"));
        QVERIFY(view->isExpanded(groupIndex));  // fresh group is open

        //Collapse, then run a menu refresh that does NOT change the
        //group's membership (edit + save flips the dirty state): only
        //a real membership change may re-expand the group.
        view->collapse(groupIndex);
        CodeEditor* code = window.findChild<CodeEditor*>();
        QVERIFY(code != nullptr);
        code->appendPlainText("// touch");  // dirty via real text edit
        act(window, "actSaveFile")->trigger();
        QVERIFY(!view->isExpanded(groupIndex));
    }

    void testBuildActionsFollowStandaloneTarget() {
        MainWindow window;
        QVERIFY(!act(window, "actBuild")->isEnabled());
        QVERIFY(!act(window, "actStartRunning")->isEnabled());

        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo_enable.n");
        writeFile(path, kMainSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        QVERIFY(act(window, "actBuild")->isEnabled());
        QVERIFY(act(window, "actStartRunning")->isEnabled());

        QMetaObject::invokeMethod(&window, "on_tabCodes_tabCloseRequested",
                                  Q_ARG(int, 0));
        QVERIFY(!act(window, "actBuild")->isEnabled());
        QVERIFY(!act(window, "actStartRunning")->isEnabled());
    }

    void testBuildStandaloneFileWritesTempNcu() {
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo_build.n");
        writeFile(path, kMainSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actBuild")->trigger();  // synchronous QProcess

        const QString ncu = QDir(QDir::temp())
            .filePath("nlang-nide/solo_build.ncu");
        QVERIFY(QFileInfo::exists(ncu));
        QFile::remove(ncu);  // scratch cleanup
    }

    void testBuildStandaloneHonorsBuildOutputDir() {
        //The global build output directory redirects the standalone
        //.ncu slot (org/app are pinned to NLang/nide-test-<token> in
        //initTestCase, so this QSettings is test-local).
        QTemporaryDir outDir;
        QSettings settings;
        settings.setValue("ide/buildOutputDir", outDir.path());
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo_out.n");
        writeFile(path, kMainSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actBuild")->trigger();  // synchronous QProcess

        const QString ncu = QDir(outDir.path()).filePath("solo_out.ncu");
        QVERIFY(QFileInfo::exists(ncu));
        QFile::remove(ncu);
        settings.remove("ide/buildOutputDir");
    }

    void testBuildProjectHonorsBuildOutputDir() {
        QTemporaryDir outDir;
        QSettings settings;
        settings.setValue("ide/buildOutputDir", outDir.path());
        MainWindow window;
        QTemporaryDir dir;

        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();
        currentCode(window)->setPlainText(kMainSource);
        act(window, "actBuild")->trigger();

        //Unset .nproj outputDir falls back to the global directory.
        const QString pkg = QDir(outDir.path()).filePath("App.npkg");
        QVERIFY(QFileInfo::exists(pkg));
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build succeeded"));
        QFile::remove(pkg);
        QFile::remove(QDir(dir.path()).filePath("App.nproj"));
        settings.remove("ide/buildOutputDir");
    }

    //--- 0.7.5: --no-warn three-state assembly (real ncc builds) ---

    void testBuildStandaloneNoWarnFollowsGlobal() {
        //Standalone files have no project half: both settings off keeps
        //the warning visible; the global switch alone suppresses it.
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("compiler");
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo_warn.n");
        writeFile(path, kLossySource);

        //Both off: the lossy warning reaches the compile log.
        {
            MainWindow window;
            inExec([&path] { acceptFileDialog(path); });
            act(window, "actOpenFile")->trigger();
            act(window, "actBuild")->trigger();  // synchronous QProcess
            QTextEdit* out = window.findChild<QTextEdit*>("txtCompileOut");
            QVERIFY(out->toPlainText().contains("loses precision"));
            QCOMPARE(window.statusBar()->currentMessage(),
                     QString("Build succeeded"));
        }
        //Global on: suppressed (standalone builds read the global
        //setting only -- no project override exists for them).
        {
            settings.setValue("compiler/noWarn", true);
            MainWindow window;
            inExec([&path] { acceptFileDialog(path); });
            act(window, "actOpenFile")->trigger();
            act(window, "actBuild")->trigger();
            QTextEdit* out = window.findChild<QTextEdit*>("txtCompileOut");
            QVERIFY(!out->toPlainText().contains("loses precision"));
            QCOMPARE(window.statusBar()->currentMessage(),
                     QString("Build succeeded"));
        }
        settings.remove("compiler");
        QFile::remove(QDir(QDir::temp())
                          .filePath("nlang-nide/solo_warn.nmod"));
    }

    void testBuildProjectNoWarnOverride() {
        //Global off + project opt-in: the .nproj-level override
        //suppresses the warning for the project build.
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("compiler");
        MainWindow window;
        QTemporaryDir dir;
        inExec([&] { acceptProjectDialog("App", dir.path(), true); });
        act(window, "actNewProject")->trigger();
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();
        currentCode(window)->setPlainText(kLossySource);
        act(window, "actBuild")->trigger();

        QTextEdit* out = window.findChild<QTextEdit*>("txtCompileOut");
        QVERIFY(!out->toPlainText().contains("loses precision"));
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build succeeded"));
        QFile::remove(QDir(dir.path()).filePath("App.nmod"));
        QFile::remove(QDir(dir.path()).filePath("App.nproj"));
    }

    //--- Tools > Options ---

    void testToolsOptionsPersistsSettings() {
        MainWindow window;
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("ide");
        //Two modals: accept the Options dialog, then dismiss the restart notice.
        inExecSteps2(
            [&] {
                QDialog* dialog = qobject_cast<QDialog*>(
                    QApplication::activeModalWidget());
                dialog->findChild<QComboBox*>("cmbLanguage")
                    ->setCurrentIndex(2);  // data "en"
                acceptDialog(dialog);
            },
            [] { answerMessageBox(QMessageBox::Ok); });
        act(window, "actToolsOptions")->trigger();
        QCOMPARE(QSettings().value("ide/language").toString(),
                 QString("en"));
        settings.remove("ide");
    }

    void testToolsOptionsRejectPersistsNothing() {
        MainWindow window;
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("ide");
        inExec([&] {
            qobject_cast<QDialog*>(QApplication::activeModalWidget())
                ->reject();
        });
        act(window, "actToolsOptions")->trigger();
        QVERIFY(!settings.contains("ide/language"));
        settings.remove("ide");
    }

    //--- editor font size (Tools > Options + Ctrl+wheel) ---

    void testCtrlWheelZoomsEditorFont() {
        MainWindow window;
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("ide");
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("a.n");
        writeFile(srcPath, "public int main() {\n    return 0;\n}\n");
        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        const int before = src->font().pointSize();
        sendCtrlWheel(src, +1);
        QCOMPARE(src->font().pointSize(), before + 1);
        QCOMPARE(QSettings().value("ide/editorFontPt").toInt(),
                 before + 1);

        //A fresh editor opens with the zoomed size.
        const QString nextPath = QDir(dir.path()).filePath("b.n");
        writeFile(nextPath, "public int helper() {\n    return 1;\n}\n");
        inExec([&] { acceptFileDialog(nextPath); });
        act(window, "actOpenFile")->trigger();
        QCOMPARE(currentCode(window)->font().pointSize(), before + 1);
        settings.remove("ide");
    }

    void testCtrlWheelClampsEditorFont() {
        MainWindow window;
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("ide");
        QTemporaryDir dir;
        const QString srcPath = QDir(dir.path()).filePath("a.n");
        writeFile(srcPath, "public int main() {\n    return 0;\n}\n");
        inExec([&] { acceptFileDialog(srcPath); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* src = currentCode(window);
        QVERIFY(src != nullptr);

        for (int i = 0; i != 100; ++i)
            sendCtrlWheel(src, -1);
        QCOMPARE(src->font().pointSize(), 6);  // EDITOR_FONT_MIN_PT
        settings.remove("ide");
    }

    void testToolsOptionsSetsEditorFont() {
        MainWindow window;
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("ide");
        QTemporaryDir dir;
        const QString aPath = QDir(dir.path()).filePath("a.n");
        const QString bPath = QDir(dir.path()).filePath("b.n");
        writeFile(aPath, "public int main() {\n    return 0;\n}\n");
        writeFile(bPath, "public int helper() {\n    return 1;\n}\n");
        inExec([&] { acceptFileDialog(aPath); });
        act(window, "actOpenFile")->trigger();
        inExec([&] { acceptFileDialog(bPath); });
        act(window, "actOpenFile")->trigger();
        //The tab behind the current one also holds a CodeEditor.
        CodeEditor* back = qobject_cast<CodeEditor*>(
            tabCodes(window)->widget(0));
        QVERIFY(back != nullptr);

        inExec([&] {
            QDialog* dialog = qobject_cast<QDialog*>(
                QApplication::activeModalWidget());
            dialog->findChild<QSpinBox*>("spnEditorFont")->setValue(14);
            acceptDialog(dialog);
        });
        act(window, "actToolsOptions")->trigger();

        QCOMPARE(QSettings().value("ide/editorFontPt").toInt(), 14);
        QCOMPARE(currentCode(window)->font().pointSize(), 14);
        QCOMPARE(back->font().pointSize(), 14);
        settings.remove("ide");
    }

    //--- terminal font size (Tools > Options + Ctrl+wheel) ---

    void testCtrlWheelZoomsTerminalFont() {
        MainWindow window;
        QSettings settings;  // org/app pinned: NLang/nide-test-<token>
        settings.remove("ide");
        terminal::TerminalWidget* term = runTerminal(window);
        QVERIFY(term != nullptr);

        const int before = term->font().pointSize();
        sendTerminalWheel(term, +1);
        QCOMPARE(term->font().pointSize(), before + 1);
        QCOMPARE(QSettings().value("ide/terminalFontPt").toInt(),
                 before + 1);
        settings.remove("ide");
    }

    void testCtrlWheelClampsTerminalFont() {
        MainWindow window;
        QSettings settings;
        settings.remove("ide");
        terminal::TerminalWidget* term = runTerminal(window);
        QVERIFY(term != nullptr);
        for (int i = 0; i != 100; ++i)
            sendTerminalWheel(term, -1);
        QCOMPARE(term->font().pointSize(), 6);  // TERMINAL_FONT_MIN_PT
        settings.remove("ide");
    }

    void testToolsOptionsSetsTerminalFont() {
        MainWindow window;
        QSettings settings;
        settings.remove("ide");
        terminal::TerminalWidget* term = runTerminal(window);
        QVERIFY(term != nullptr);
        inExec([&] {
            QDialog* dialog = qobject_cast<QDialog*>(
                QApplication::activeModalWidget());
            dialog->findChild<QSpinBox*>("spnTerminalFont")->setValue(14);
            acceptDialog(dialog);
        });
        act(window, "actToolsOptions")->trigger();
        QCOMPARE(QSettings().value("ide/terminalFontPt").toInt(), 14);
        QCOMPARE(term->font().pointSize(), 14);
        settings.remove("ide");
    }

    void testBuildStandaloneDiagnosticsReachOutput() {
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo_bad.n");
        writeFile(path, "public int main() {\n    return oops\n}\n");
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actBuild")->trigger();
        //ncc diagnoses on stderr: only MergedChannels brings the text
        //into the pane (same trap as the project build).
        QTextEdit* out = window.findChild<QTextEdit*>("txtCompileOut");
        QVERIFY(out != nullptr);
        QVERIFY(out->toPlainText().contains("Error", Qt::CaseInsensitive));
    }

    void testRunStandaloneFileAutoBuildsAndExits() {
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("solo_run.n");
        writeFile(path, kMainSource);  // exit code 42
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();

        const QString ncu =
            QDir(QDir::temp()).filePath("nlang-nide/solo_run.ncu");
        QFile::remove(ncu);  // force the auto-build path (D2)
        act(window, "actStartRunning")->trigger();

        terminal::TerminalWidget* out = runTerminal(window);
        QVERIFY(out != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            out->screenText().find("exited with code 42")
                != std::string::npos, 30000);
        QFile::remove(ncu);
    }

    void testRunRestartAfterNaturalExitIsPrompt() {
        //Regression pin for the pending-Finished drain: the pty waiter
        //clears IsRunning() before its Finished post reaches the queue
        //consumer, so a restart inside that window must drain the
        //stale delivery promptly (poll the witness — a connect-based
        //quit cannot observe an already-emitted signal and would burn
        //the 3s fallback), and the stale exit line must be wiped off
        //the fresh session's screen.
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("prompt_run.n");
        writeFile(path, kMainSource);  // exit code 42
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actStartRunning")->trigger();  // auto-builds + runs

        //Observe the child's exit WITHOUT event processing: processing
        //here would also deliver Finished and close the window under
        //test. Friend access stands in for a public run-state probe.
        for (int i = 0; i < 3000 && window.m_pty.IsRunning(); ++i)
            QThread::msleep(10);
        QVERIFY(!window.m_pty.IsRunning());
        QThread::msleep(100);  //the Finished post is queued, undelivered

        act(window, "actStartRunning")->trigger();
        //The restart must drain the stale Finished delivery before the
        //fresh session starts. The two state legs below pin that outcome
        //(exactly one exit line, Character mode) instead of timing it: a
        //wall-clock bound here would only measure how fast this box is.

        terminal::TerminalWidget* out = runTerminal(window);
        QVERIFY(out != nullptr);
        QVERIFY(out->mode() == terminal::TerminalWidget::Mode::Character);
        QTRY_VERIFY_WITH_TIMEOUT(
            out->screenText().find("exited with code 42")
                != std::string::npos, 30000);
        //Exactly one exit line: the first session's was wiped by the
        //fresh session's reset, not left to land on the new screen.
        const std::string screen = out->screenText();
        QVERIFY(screen.find("exited with code 42")
                == screen.rfind("exited with code 42"));

        const QString ncu =
            QDir(QDir::temp()).filePath("nlang-nide/prompt_run.ncu");
        QFile::remove(ncu);
    }

    void testRunStandaloneResolvesSameDirLibrary() {
        //Phase 6 flip: a standalone artifact embeds no library code — the
        //library unit joins the closure at load time from the search
        //path. The compile side resolves a same-dir library implicitly
        //(ncc's source-dir base dir), so Run must mirror that dir or the
        //program compiles yet cannot run. Here the library ships as a
        //compiled unit beside its source, like a user's own package dir.
        QTemporaryDir dir;
        const QString libSrc = QDir(dir.path()).filePath("sidelib.n");
        const QString libNcu = QDir(dir.path()).filePath("sidelib.ncu");
        writeFile(libSrc, "int triple(int v) { return v * 3; }\n");
        QProcess ncc;
        ncc.setProcessChannelMode(QProcess::MergedChannels);
        ncc.start(QDir(QCoreApplication::applicationDirPath())
                      .filePath("ncc"),
                  {"build", libSrc, "-o", libNcu});
        QVERIFY(ncc.waitForFinished(30000));
        QVERIFY2(ncc.exitCode() == 0,
                 ncc.readAll().constData());
        QVERIFY(QFileInfo::exists(libNcu));

        MainWindow window;
        const QString path = QDir(dir.path()).filePath("use_sidelib.n");
        writeFile(path,
                  "import sidelib;\n"
                  "int main() { return sidelib.triple(14); }\n");
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actStartRunning")->trigger();  // auto-builds + runs

        terminal::TerminalWidget* out = runTerminal(window);
        QVERIFY(out != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            out->screenText().find("exited with code 42")
                != std::string::npos, 30000);
        QFile::remove(QDir(QDir::temp())
                          .filePath("nlang-nide/use_sidelib.ncu"));
    }

    void testDebugProjectResolvesUnlistedSameDirLibrary() {
        //Project debug with redirected output: the artifact lands in the
        //global build output dir while the library unit sits UNLISTED in
        //the project dir (ncc resolves it from the projectDir base dir
        //at compile time). The debug session's CWD is the ARTIFACT dir,
        //so the project dir must ride in the search list explicitly or
        //the program compiles yet the debug run fails to resolve the
        //library at load time.
        QTemporaryDir projDir;
        QTemporaryDir outDir;
        QSettings settings;
        settings.setValue("ide/buildOutputDir", outDir.path());

        //The library unit, compiled beside the project (not a source of
        //it): mylib.ncu in the project dir.
        const QString libSrc = QDir(projDir.path()).filePath("mylib.n");
        const QString libNcu = QDir(projDir.path()).filePath("mylib.ncu");
        writeFile(libSrc, "int f() { return 42; }\n");
        QProcess ncc;
        ncc.setProcessChannelMode(QProcess::MergedChannels);
        ncc.start(QDir(QCoreApplication::applicationDirPath())
                      .filePath("ncc"),
                  {"build", libSrc, "-o", libNcu});
        QVERIFY(ncc.waitForFinished(30000));
        QVERIFY2(ncc.exitCode() == 0, ncc.readAll().constData());
        QVERIFY(QFileInfo::exists(libNcu));

        clearBreakpointStore();  //no stops: the session runs to its exit
        MainWindow window;
        inExec([&] { acceptProjectDialog("App", projDir.path()); });
        act(window, "actNewProject")->trigger();
        inExec([] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();
        currentCode(window)->setPlainText(
            "import mylib;\n"
            "int main() { return mylib.f(); }\n");
        act(window, "actSaveFile")->trigger();
        act(window, "actStartDebug")->trigger();  // synchronous build

        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(
            status->text(), MainWindow::tr("Exited (code %1)").arg(42),
            30000);
        QVERIFY(QFileInfo::exists(
            QDir(outDir.path()).filePath("App.npkg")));
        settings.remove("ide/buildOutputDir");
    }

    void testTreeSelectedStandaloneRowWinsOverActiveEditor() {
        MainWindow window;
        QTemporaryDir dir;
        const QString pathA = QDir(dir.path()).filePath("solo_sel_a.n");
        const QString pathB = QDir(dir.path()).filePath("solo_sel_b.n");
        writeFile(pathA, kMainSource);
        writeFile(pathB, kMainSource);
        inExec([&pathA] { acceptFileDialog(pathA); });
        act(window, "actOpenFile")->trigger();
        inExec([&pathB] { acceptFileDialog(pathB); });
        act(window, "actOpenFile")->trigger();  // B is the active editor
        const QString nmodA = QDir(QDir::temp())
            .filePath("nlang-nide/solo_sel_a.ncu");
        const QString nmodB = QDir(QDir::temp())
            .filePath("nlang-nide/solo_sel_b.ncu");

        //Select A's row in the tree: it wins over the active editor
        //(spec 3.4: rule 2 beats rule 3).
        QAbstractItemModel* model = solutionView(window)->model();
        solutionView(window)->setCurrentIndex(
            model->index(0, 0, model->index(0, 0)));
        act(window, "actBuild")->trigger();

        QVERIFY(QFileInfo::exists(nmodA));
        QVERIFY(!QFileInfo::exists(nmodB));
        QFile::remove(nmodA);
    }

    //--- recent list ---

    void testOpenedFileJoinsRecent() {
        //Clear BEFORE the ctor: MainWindow loads the store from
        //QSettings when it is constructed.
        clearRecentStore();
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("hello.n");
        writeFile(path, kMainSource);
        inExec([&] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        QCOMPARE(recentEntries().size(), 1);
        QVERIFY(recentEntries().first().endsWith("hello.n"));
        //Opening the already-open file again just refocuses: MRU top, no
        //duplicate entry.
        inExec([&] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        QCOMPARE(recentEntries().size(), 1);
    }

    void testNewFileJoinsRecent() {
        clearRecentStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        inExec([&] { acceptNewFileDialog("scratch.n", dir.path()); });
        act(window, "actNewFile")->trigger();
        QCOMPARE(recentEntries().size(), 1);
        QVERIFY(recentEntries().first().endsWith("scratch.n"));
    }

    void testOpenedSolutionAndProjectPushRecent() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        //Project through the real dialog path.
        QString nprojPath, mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        inExec([&] { acceptFileDialog(nprojPath); });
        act(window, "actOpenProject")->trigger();
        QCOMPARE(recentEntries().size(), 1);
        QVERIFY(recentEntries().first().endsWith("App.nproj"));

        //A .nsln over that solution: the implicit wrapper closes
        //silently (it never reads as unsaved on its own), so the file
        //dialog is the first modal -- then the solution itself is
        //pushed on top. The tripwire answers any phantom close prompt a
        //regression might reintroduce.
        writeSolutionFixture(dir.path(), "Sol", {"App/App.nproj"});
        const QString nslnPath = QDir(dir.path()).filePath("Sol.nsln");
        ModalTripwire phantomCloseGuard(
            [] { answerMessageBox(QMessageBox::Discard); });
        inExec([&] { acceptFileDialog(nslnPath); });
        act(window, "actOpenSolution")->trigger();
        QCOMPARE(recentEntries().size(), 2);
        QVERIFY(recentEntries().first().endsWith("Sol.nsln"));
        //The solution's project loaded: the file row exists again.
        QVERIFY(firstFileIndex(window).isValid());
    }

    void testRecentMenuListsAndReopensFiles() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        openFixtureProject(window, dir.path());
        //Open the file through the tree (the editExistingFile funnel).
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        //Close the (clean) editor so reopening is observable.
        act(window, "actCloseFile")->trigger();
        QCOMPARE(tabCodes(window)->count(), 0);

        rebuildRecentMenu(window);
        QMenu* menu = recentMenu(window);
        QVERIFY(menu != nullptr);
        QVERIFY(menu->menuAction()->isVisible());
        QAction* entry = nullptr;
        for (QAction* action : menu->actions()) {
            if (action->data().toString().endsWith("main.n"))
                entry = action;
        }
        QVERIFY(entry != nullptr);
        QCOMPARE(entry->toolTip(), recentEntries().first());
        //QMenu hides item tooltips by default; the full-path tooltip is the
        //same-name disambiguation fallback and must actually display.
        QVERIFY(menu->toolTipsVisible());
        entry->trigger();
        QCOMPARE(tabCodes(window)->count(), 1);
        //The reopen pushed it back to the top (MRU).
        QVERIFY(recentEntries().first().endsWith("main.n"));
    }

    void testRecentMenuHidesMissingEntries() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        QString nprojPath, mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        inExec([&] { acceptFileDialog(nprojPath); });
        act(window, "actOpenProject")->trigger();
        inExec([&] { acceptFileDialog(mainPath); });
        act(window, "actOpenFile")->trigger();
        QFile::remove(mainPath);

        rebuildRecentMenu(window);
        for (QAction* action : recentMenu(window)->actions()) {
            QVERIFY(!action->data().toString().endsWith("main.n"));
        }
        //Hidden, not dropped: the store still holds it until evicted.
        QVERIFY(recentEntries().first().endsWith("main.n"));
    }

    void testRecentMenuClearHidesItself() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        openFixtureProject(window, dir.path());
        rebuildRecentMenu(window);
        QVERIFY(recentMenu(window)->menuAction()->isVisible());
        QAction* clearAction = clearRecentAction(window);
        QVERIFY(clearAction != nullptr);
        clearAction->trigger();
        QVERIFY(recentEntries().isEmpty());
        QVERIFY(!recentMenu(window)->menuAction()->isVisible());
    }

    void testRecentSolutionEntryHonorsUnsavedPrompt() {
        QTemporaryDir dir1, dir2;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        //Two one-project solutions on disk.
        QString nproj1, main1, nproj2, main2;
        writeProjectFixture(dir1.path(), &nproj1, &main1);
        writeProjectFixture(dir2.path(), &nproj2, &main2);
        writeSolutionFixture(dir1.path(), "Sol1", {"App/App.nproj"});
        writeSolutionFixture(dir2.path(), "Sol2", {"App/App.nproj"});
        const QString nsln1 = QDir(dir1.path()).filePath("Sol1.nsln");
        const QString nsln2 = QDir(dir2.path()).filePath("Sol2.nsln");

        inExec([&] { acceptFileDialog(nsln1); });
        act(window, "actOpenSolution")->trigger();
        //Sol1 loaded from disk is CLEAN: closing it to open Sol2 is silent.
        inExec([&] { acceptFileDialog(nsln2); });
        act(window, "actOpenSolution")->trigger();
        QCOMPARE(recentEntries().first(), nsln2);

        //Make Sol2's project dirty: a tree rename marks the project.
        renameViaTree(window, "renamed.n");

        rebuildRecentMenu(window);
        QAction* entry = nullptr;
        for (QAction* action : recentMenu(window)->actions()) {
            if (action->data().toString() == nsln1)
                entry = action;
        }
        QVERIFY(entry != nullptr);
        inExec([] { answerMessageBox(QMessageBox::Cancel); });
        entry->trigger();
        //Cancel aborted before load AND before push: Sol2 still on top and
        //still open.
        QCOMPARE(recentEntries().first(), nsln2);
        QVERIFY(firstFileIndex(window).isValid());
    }

    void testRecentProjectEntryEnsuresSolution() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        openFixtureProject(window, dir.path());
        //The implicit wrapper closes silently (scaffolding is not user
        //work); the tripwire answers any phantom prompt a regression
        //might reintroduce.
        ModalTripwire phantomCloseGuard(
            [] { answerMessageBox(QMessageBox::Discard); });
        act(window, "actCloseSolution")->trigger();
        QCOMPARE(solutionView(window)->model()->rowCount(), 0);

        rebuildRecentMenu(window);
        QAction* entry = nullptr;
        for (QAction* action : recentMenu(window)->actions()) {
            if (action->data().toString().endsWith("App.nproj"))
                entry = action;
        }
        QVERIFY(entry != nullptr);
        entry->trigger();
        //ensureSolution silently created Solution1, the project reopened.
        QVERIFY(solutionView(window)->model()->rowCount() > 0);
        QVERIFY(recentEntries().first().endsWith("App.nproj"));
    }

    void testRecentSurvivesWindowRestart() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        {
            MainWindow window;
            openFixtureProject(window, dir.path());
            QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
                Q_ARG(QModelIndex, firstFileIndex(window)));
        }  //destroyed: write-through already persisted
        MainWindow second;
        rebuildRecentMenu(second);
        QCOMPARE(recentEntries().size(), 2);
        QVERIFY(recentEntries().first().endsWith("main.n"));
        QVERIFY(recentMenu(second)->menuAction()->isVisible());
    }

    void testRecentMenuDisambiguatesSameNames() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        //Two same-named files in different directories, both opened.
        const QString dirA = QDir(dir.path()).filePath("alpha");
        const QString dirB = QDir(dir.path()).filePath("beta");
        QDir().mkpath(dirA);
        QDir().mkpath(dirB);
        const QString pathA = QDir(dirA).filePath("main.n");
        const QString pathB = QDir(dirB).filePath("main.n");
        writeFile(pathA, kMainSource);
        writeFile(pathB, kMainSource);
        inExec([&] { acceptFileDialog(pathA); });
        act(window, "actOpenFile")->trigger();
        inExec([&] { acceptFileDialog(pathB); });
        act(window, "actOpenFile")->trigger();

        rebuildRecentMenu(window);
        const QStringList texts = [&] {
            QStringList result;
            for (QAction* action : recentMenu(window)->actions())
                if (!action->data().toString().isEmpty())
                    result << action->text();
            return result;
        }();
        //Both entries carry their PARENT DIRECTORY name (not the file
        //name again).
        QVERIFY(texts.contains(QStringLiteral("main.n (beta)")));
        QVERIFY(texts.contains(QStringLiteral("main.n (alpha)")));
        QVERIFY(!texts.contains(QStringLiteral("main.n (main.n)")));
        QVERIFY(!texts.contains(QStringLiteral("main.n")));
    }

    void testRecentMenuEscapesAmpersands() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        const QString path = QDir(dir.path()).filePath("a&b.n");
        writeFile(path, kMainSource);
        inExec([&] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();

        rebuildRecentMenu(window);
        for (QAction* action : recentMenu(window)->actions()) {
            if (action->data().toString() == path)
                QCOMPARE(action->text(), QStringLiteral("a&&b.n"));
        }
    }

    void testSaveAsPushesNewPath() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));

        const QString copyPath = QDir(dir.path()).filePath("App/copy.n");
        inExec([&] { acceptFileDialog(copyPath); });
        act(window, "actSaveFileAs")->trigger();
        QCOMPARE(tabCodes(window)->tabText(0), QString("copy.n"));

        const QStringList entries = recentEntries();
        QCOMPARE(entries.size(), 3);
        QVERIFY(entries.first().endsWith("copy.n"));
        bool keptOld = false;
        for (const QString& entry : entries) {
            if (entry.endsWith("main.n"))
                keptOld = true;
        }
        QVERIFY(keptOld);  //the old path stays: its file still exists
    }

    void testRenameReplacesRecentInPlace() {
        QTemporaryDir dir;
        clearRecentStore();  //must precede the ctor: MainWindow loads the store
        MainWindow window;
        openFixtureProject(window, dir.path());
        QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
            Q_ARG(QModelIndex, firstFileIndex(window)));
        //entries: [main.n, App.nproj]
        renameViaTree(window, "renamed.n");
        QStringList entries = recentEntries();
        QCOMPARE(entries.size(), 2);
        QVERIFY(entries.first().endsWith("renamed.n"));  //rank kept (top)

        //Case-only variant: one entry, new spelling (Windows folding).
        renameViaTree(window, "Renamed.n");
        entries = recentEntries();
        QCOMPARE(entries.size(), 2);
        QVERIFY(entries.first().endsWith("Renamed.n"));
    }

    //--- layout ---

    void testDefaultLayoutFavorsEditor() {
        MainWindow window;
        applyDefaultLayout(window);
        window.resize(1000, 700);
        window.show();

        //sizes() (not width()) sidesteps frame/handle widths. The
        //solution column stays under a third of the editor pane; inside
        //the right column the editor keeps most of the vertical space.
        QSplitter* solutionSplitter =
            window.findChild<QSplitter*>("splitter");
        QSplitter* editorSplitter =
            window.findChild<QSplitter*>("splitter_2");
        QVERIFY(solutionSplitter != nullptr);
        QVERIFY(editorSplitter != nullptr);
        QVERIFY(solutionSplitter->sizes().at(0)
                < solutionSplitter->sizes().at(1) * 0.5);
        QVERIFY(editorSplitter->sizes().at(0)
                > editorSplitter->sizes().at(1) * 1.5);
    }

    void testLayoutRoundTripsThroughSettings() {
        QTemporaryDir dir;
        QSettings writer(QDir(dir.path()).filePath("layout.ini"),
                         QSettings::IniFormat);
        QSettings reader(QDir(dir.path()).filePath("layout.ini"),
                         QSettings::IniFormat);

        MainWindow window1;
        window1.resize(1000, 700);
        window1.show();
        QSplitter* solutionSplitter =
            window1.findChild<QSplitter*>("splitter");
        solutionSplitter->setSizes({300, 700});
        saveLayout(window1, writer);

        MainWindow window2;
        window2.resize(1000, 700);
        window2.show();
        QVERIFY(restoreLayout(window2, reader));
        QCOMPARE(window2.findChild<QSplitter*>("splitter")->sizes(),
                 solutionSplitter->sizes());
    }

    void testLayoutRestoreGarbageFallsBackToDefault() {
        QTemporaryDir dir;
        const QString iniPath = QDir(dir.path()).filePath("garbage.ini");
        writeFile(iniPath, "this is not splitter state");

        QSettings settings(iniPath, QSettings::IniFormat);
        MainWindow window;
        //A hidden splitter reports no meaningful sizes; show first so the
        //fallback proportions are measurable (same as the default-layout
        //test).
        window.resize(1000, 700);
        window.show();
        QVERIFY(!restoreLayout(window, settings));
        //The fallback is the editor-favoring default proportions.
        QSplitter* solutionSplitter =
            window.findChild<QSplitter*>("splitter");
        QVERIFY(solutionSplitter->sizes().at(0)
                < solutionSplitter->sizes().at(1) * 0.5);
    }

    //--- solution save ---

    void testSaveSolutionWritesFiles() {
        MainWindow window;
        QTemporaryDir dir;

        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();  // implicit solution
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();

        const QString slnPath = QDir(dir.path()).filePath("IdeSln.nsln");
        inExec([&] { acceptFileDialog(slnPath); });
        act(window, "actSaveSolution")->trigger();

        QVERIFY(QFileInfo::exists(slnPath));
        QFile sln(slnPath);
        QVERIFY(sln.open(QIODevice::ReadOnly));
        QVERIFY(sln.readAll().contains("App.nproj"));
        const QString nprojPath = QDir(dir.path()).filePath("App.nproj");
        QVERIFY(QFileInfo::exists(nprojPath));
        QFile nproj(nprojPath);
        QVERIFY(nproj.open(QIODevice::ReadOnly));
        QVERIFY(nproj.readAll().contains("main.n"));
    }

    void testSaveAll() {
        MainWindow window;
        QTemporaryDir dir;

        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();
        currentCode(window)->appendPlainText("    int x = 1;");

        //The wrapper around the new project is scaffolding the user
        //never named: Save All writes the editor and the project to
        //their own homes and must NOT demand a .nsln path (the phantom
        //name-prompt family).
        ModalTripwire noNslnDialog([] {
            failOnFileDialog("Save All must not ask for a .nsln "
                             "name for the implicit wrapper");
        });
        act(window, "actSaveAll")->trigger();

        //The suggested name for an unnamed solution is Solution1.nsln.
        QVERIFY(
            !QFileInfo::exists(QDir(dir.path()).filePath("Solution1.nsln")));
        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("App.nproj")));
        QCOMPARE(tabCodes(window)->tabText(0), QString("main.n"));  // saved
    }

    //A first-class solution keeps the one-write Save All: every project
    //is written along with the .nsln, silently (the .nsln already has
    //a home, so no name dialog).
    void testSaveAllFirstClassSolution() {
        MainWindow window;
        QTemporaryDir dir;
        QString nprojPath, mainPath;
        writeProjectFixture(dir.path(), &nprojPath, &mainPath);
        writeSolutionFixture(dir.path(), "Sol", {"App/App.nproj"});
        const QString nslnPath = QDir(dir.path()).filePath("Sol.nsln");
        inExec([&] { acceptFileDialog(nslnPath); });
        act(window, "actOpenSolution")->trigger();

        renameViaTree(window, "renamed.n");  // project dirty

        ModalTripwire noNameDialog([] {
            failOnFileDialog("Save All must not prompt when the "
                             ".nsln already has a home");
        });
        act(window, "actSaveAll")->trigger();

        QVERIFY(readTextFile(nprojPath).contains("renamed.n"));
    }

    //--- build & run (real ncc + nvm) ---

    void testBuildAndRun() {
        MainWindow window;
        QTemporaryDir dir;

        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();

        //Type the program; the build must save the dirty editor and the
        //never-saved .nproj before invoking ncc.
        currentCode(window)->setPlainText(kMainSource);
        act(window, "actBuild")->trigger();

        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("App.nproj")));
        //The status summarizes the ncc run (asserted before the product
        //check so a failed start names the wrong message, not just a
        //missing file).
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build succeeded"));
        const QString nmodPath = QDir(dir.path()).filePath("App.npkg");
        QVERIFY(QFileInfo::exists(nmodPath));

        //Run the built module: nvm propagates main's return value.
        act(window, "actStartRunning")->trigger();
        terminal::TerminalWidget* executeTerminal = runTerminal(window);
        QVERIFY(QTest::qWaitFor([&] {
            return executeTerminal->screenText()
                .find("Program exited with code 42") != std::string::npos;
        }, 15000));
        QVERIFY(act(window, "actStartRunning")->isEnabled());
        QVERIFY(!act(window, "actStopRunning")->isEnabled());
    }

    //0.7.6: program output is verbatim UTF-8 bytes (the char
    //representation chain ends in UTF-8 on the console), so the run
    //page must decode it as UTF-8 — fromLocal8Bit rendered '中'
    //(E4 B8 AD) as mojibake under a GBK system code page.
    void testRunOutputDecodesUtf8() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());

        //Overwrite the fixture source on disk (the editor stays clean,
        //so the build compiles what is here): print one non-ASCII char.
        writeFile(QDir(dir.path()).filePath("App/main.n"),
            "import io;\n"
            "public int main() {\n"
            "    io.printLine('\xE4\xB8\xAD');\n"  // '中' as raw UTF-8
            "    return 42;\n"
            "}\n");

        act(window, "actBuild")->trigger();
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build succeeded"));
        act(window, "actStartRunning")->trigger();
        terminal::TerminalWidget* executeTerminal = runTerminal(window);
        QVERIFY(QTest::qWaitFor([&] {
            return executeTerminal->screenText()
                .find("Program exited with code 42") != std::string::npos;
        }, 15000));
        //The emulator stores code points and re-encodes UTF-8 on
        //readout, so '中' comes back as its three UTF-8 bytes.
        QVERIFY(executeTerminal->screenText().find("\xE4\xB8\xAD")
                    != std::string::npos);
    }

    //0.7.7: the run page's terminal feeds a running program's stdin.
    //The nvm child parks in io.readline reading its console; the typed
    //keys must pass through the pseudo console to the child (echo is
    //the child console host's doing) and the terminal must return to
    //Idle once the child exits.
    void testStdinRowFeedsRunningProgram() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());

        writeFile(QDir(dir.path()).filePath("App/main.n"),
            "import io;\n"
            "public int main() {\n"
            "    io.write(\"Name: \");\n"
            "    string n = io.readLine();\n"
            "    io.printLine(\"Hi \" + n);\n"
            "    return 7;\n"
            "}\n");

        act(window, "actBuild")->trigger();
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build succeeded"));

        terminal::TerminalWidget* term = runTerminal(window);
        QVERIFY(term != nullptr);
        //Nothing is live yet: Idle drops keys instead of buffering them.
        QVERIFY(term->mode() == terminal::TerminalWidget::Mode::Idle);

        act(window, "actStartRunning")->trigger();
        QVERIFY(term->mode() == terminal::TerminalWidget::Mode::Character);

        //The runtime prints its interactive "> " prompt when the program
        //blocks on input; the run page is a ConPTY, i.e. both of the
        //child's console gates hold — this is the pinned positive side
        //of that gate (its redirection-silence side is pinned in
        //test_native_host).
        //The program's own "Name: " has a ConPTY gap cell before the
        //prompt (conhost steps over it with CUF); read-back synthesizes
        //the space, so the needle is the exact screen content.
        QVERIFY(QTest::qWaitFor([&] {
            return term->screenText().find("Name: >")
                != std::string::npos;
        }, 15000));

        //Character mode: keys encode straight to the child's console.
        QTest::keyClicks(term, "Alice");
        QTest::keyClick(term, Qt::Key_Return);

        QVERIFY(QTest::qWaitFor([&] {
            return term->screenText().find("Hi Alice") != std::string::npos;
        }, 15000));
        QVERIFY(QTest::qWaitFor([&] {
            return term->screenText()
                .find("Program exited with code 7") != std::string::npos;
        }, 15000));
        QVERIFY(term->mode() == terminal::TerminalWidget::Mode::Idle);
    }

    //0.7.7: the terminal also feeds a debug session — in Line mode the
    //edited line rides the machine channel (the stdin data command),
    //not a child pipe; the IDE synthesizes the echo locally and the
    //program's reply lands on the same terminal.
    void testStdinRowFeedsDebugSession() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_echo.n");
        writeFile(path,
            "import io;\n"
            "public int main() {\n"
            "    io.write(\"Name: \");\n"
            "    string n = io.readLine();\n"
            "    io.printLine(\"Hi \" + n);\n"
            "    return 0;\n"
            "}\n");
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actStartDebug")->trigger();  // synchronous build
        QVERIFY(!window.findChildren<DebugClient*>().isEmpty());

        terminal::TerminalWidget* term = runTerminal(window);
        QVERIFY(term != nullptr);
        QVERIFY(term->mode() == terminal::TerminalWidget::Mode::Line);

        QTest::keyClicks(term, "Bob");
        QTest::keyClick(term, Qt::Key_Return);
        //The synthetic echo feeds the emulator inside the commit; the
        //pending line is gone either way.
        QVERIFY(term->screenText().find("Bob") != std::string::npos);
        QVERIFY(term->pendingLine().isEmpty());

        QVERIFY(QTest::qWaitFor([&] {
            return term->screenText().find("Hi Bob") != std::string::npos;
        }, 30000));
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 0)"), 30000);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
        QVERIFY(term->mode() == terminal::TerminalWidget::Mode::Idle);
    }

    void testRunWithoutBuildWarns() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());  // no .npkg on disk

        inExec([&] { answerMessageBox(QMessageBox::Ok); });
        act(window, "actStartRunning")->trigger();

        //The warning aborted the run before anything was touched.
        QCOMPARE(runTerminal(window)->screenText(), std::string());
    }

    void testBuildFailingSource() {
        MainWindow window;
        QTemporaryDir dir;

        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();

        currentCode(window)->setPlainText(
            "public int main() {\n"
            "    return undefined_name;\n"
            "}\n");
        act(window, "actBuild")->trigger();

        //ncc ran and exited nonzero: the failed-exit path of the status
        //line, plus a diagnostic the log browser could navigate.
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build failed"));
        QVERIFY(window.findChild<CompileLogBrowser*>("txtCompileOut")
                    ->toPlainText()
                    .contains("Error"));
        QVERIFY(!QFileInfo::exists(
            QDir(dir.path()).filePath("App.npkg")));
    }

    void testStopRunningKillsProcess() {
        MainWindow window;
        QTemporaryDir dir;

        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();

        currentCode(window)->setPlainText(
            "public int main() {\n"
            "    while (1 < 2) {\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        act(window, "actBuild")->trigger();
        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("App.npkg")));

        //beginTerminalRun's Start is synchronous: past the trigger, the
        //child is either running or was never spawned.
        act(window, "actStartRunning")->trigger();
        QVERIFY(act(window, "actStopRunning")->isEnabled());
        QVERIFY(!act(window, "actStartRunning")->isEnabled());

        act(window, "actStopRunning")->trigger();
        //Kill terminates the child; the Finished signal then reports
        //the crash on the terminal and updateMenuState restores Start.
        terminal::TerminalWidget* executeTerminal = runTerminal(window);
        QVERIFY(QTest::qWaitFor([&] {
            return executeTerminal->screenText()
                .find("The process crashed.") != std::string::npos;
        }, 15000));
        QVERIFY(act(window, "actStartRunning")->isEnabled());
        QVERIFY(!act(window, "actStopRunning")->isEnabled());
    }

    void testClearBuild() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());

        window.findChild<CompileLogBrowser*>("txtCompileOut")
            ->append("stale build output");
        runTerminal(window)->feedUtf8("stale run output");

        act(window, "actClearBuild")->trigger();

        QCOMPARE(window.findChild<CompileLogBrowser*>("txtCompileOut")
                     ->toPlainText(),
                 QString());
        QCOMPARE(runTerminal(window)->screenText(), std::string());
    }

    //--- debugging (real ncc + ndb) ---

    void testRunShortcutMoved() {
        MainWindow window;
        //F5 is the debugger now; plain Run moved to Ctrl+F5.
        QCOMPARE(act(window, "actStartRunning")->shortcut().toString(),
                 QString("Ctrl+F5"));
        QCOMPARE(act(window, "actStartDebug")->shortcut().toString(),
                 QString("F5"));
        QCOMPARE(act(window, "actStopDebug")->shortcut().toString(),
                 QString("Shift+F5"));
        QCOMPARE(act(window, "actStepInto")->shortcut().toString(),
                 QString("F11"));
        QCOMPARE(act(window, "actStepOver")->shortcut().toString(),
                 QString("F10"));
        QCOMPARE(act(window, "actStepOut")->shortcut().toString(),
                 QString("Shift+F11"));
        QCOMPARE(act(window, "actToggleBreakpoint")->shortcut().toString(),
                 QString("F9"));
    }

    void testGutterClickTogglesBreakpoint() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_gut.n");
        writeFile(path, kDebugSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        code->resize(400, 300);

        //A click in the leftmost gutter column toggles line 1. The line's
        //y comes from cursorRect (public); the gutter's LineArea and the
        //viewport share the same y origin inside the editor.
        const QTextCursor firstLineCursor(code->document()->firstBlock());
        const int firstLineY = code->cursorRect(firstLineCursor).center().y();
        QTest::mouseClick(
            code->lineArea(), Qt::LeftButton, Qt::NoModifier,
            QPoint(CodeEditor::kBreakpointColumnWidth / 2, firstLineY));
        QVERIFY2(code->breakpointLines() == QSet<int>{1},
                 "line 1 must carry the breakpoint");
        //Write-through: the store reached QSettings (path + line).
        const QStringList entries = breakpointEntries();
        QCOMPARE(entries.size(), 1);
        QVERIFY(entries.first().contains(QStringLiteral("dbg_gut.n")));
        QVERIFY(entries.first().endsWith(QLatin1String("\t1")));

        //The gutter paints a red dot (antialiasing keeps the core red).
        bool redFound = false;
        const QImage gutterShot = code->grab().toImage();
        for (int y = 0; y < gutterShot.height() && !redFound; ++y) {
            for (int x = 0; x < CodeEditor::kBreakpointColumnWidth; ++x) {
                const QColor c = gutterShot.pixelColor(x, y);
                if (c.red() > 180 && c.green() < 90 && c.blue() < 90) {
                    redFound = true;
                    break;
                }
            }
        }
        QVERIFY(redFound);

        //A press on the line-number area toggles nothing.
        QTest::mouseClick(
            code->lineArea(), Qt::LeftButton, Qt::NoModifier,
            QPoint(CodeEditor::kBreakpointColumnWidth + 4, firstLineY));
        QVERIFY2(code->breakpointLines() == QSet<int>{1},
                 "line-number press must not toggle");

        //Second click removes it (and empties the persisted entry).
        QTest::mouseClick(
            code->lineArea(), Qt::LeftButton, Qt::NoModifier,
            QPoint(CodeEditor::kBreakpointColumnWidth / 2, firstLineY));
        QVERIFY2(code->breakpointLines().isEmpty(),
                 "second click must remove the breakpoint");
        QVERIFY(breakpointEntries().isEmpty());
    }

    void testF9TogglesBreakpointOnCurrentLine() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_f9.n");
        writeFile(path, kDebugSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);

        //Cursor on line 2: F9 puts the breakpoint THERE, not on line 1.
        QTextCursor cursor = code->textCursor();
        cursor.movePosition(QTextCursor::Start);
        cursor.movePosition(QTextCursor::NextBlock);
        code->setTextCursor(cursor);
        act(window, "actToggleBreakpoint")->trigger();
        QVERIFY2(code->breakpointLines() == QSet<int>{2}, "F9 marks line 2");

        //Line 3 joins; a second F9 on line 3 removes it again.
        cursor.movePosition(QTextCursor::NextBlock);
        code->setTextCursor(cursor);
        act(window, "actToggleBreakpoint")->trigger();
        QVERIFY2(code->breakpointLines() == QSet<int>({2, 3}),
                 "lines 2 and 3 marked");
        act(window, "actToggleBreakpoint")->trigger();
        QVERIFY2(code->breakpointLines() == QSet<int>{2},
                 "line 3 removed again");
    }

    void testDebugActionsFollowState() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QAction* startDebug = act(window, "actStartDebug");
        QAction* stopDebug = act(window, "actStopDebug");
        QAction* stepInto = act(window, "actStepInto");
        QAction* startRunning = act(window, "actStartRunning");
        QAction* buildAction = act(window, "actBuild");

        //Nothing open: no debug target, so every debug action is off.
        QVERIFY(!startDebug->isEnabled());
        QVERIFY(!stopDebug->isEnabled());
        QVERIFY(!stepInto->isEnabled());

        //A standalone target: Start is on, the session controls stay off.
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_state.n");
        writeFile(path, kSpinSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        QVERIFY(startDebug->isEnabled());
        QVERIFY(!stopDebug->isEnabled());
        QVERIFY(!stepInto->isEnabled());
        QVERIFY(startRunning->isEnabled());
        QVERIFY(buildAction->isEnabled());

        //Live session: Stop is on; Start is off until a pause makes it
        //the Continue button, and the steps need a pause too. Build/Run
        //gate off as well -- a mid-session rebuild would rewrite the
        //.ncu the debugger is executing.
        startDebug->trigger();  // synchronous build + launch
        QVERIFY(stopDebug->isEnabled());
        QVERIFY(!startDebug->isEnabled());
        QVERIFY(!stepInto->isEnabled());
        QVERIFY(!startRunning->isEnabled());
        QVERIFY(!buildAction->isEnabled());

        //User stop: the session converges and retires; Start is back.
        stopDebug->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChildren<DebugClient*>().isEmpty(), 30000);
        QVERIFY(startDebug->isEnabled());
        QVERIFY(!stopDebug->isEnabled());
        QVERIFY(!stepInto->isEnabled());
        QVERIFY(startRunning->isEnabled());
        QVERIFY(buildAction->isEnabled());
        QCOMPARE(window.findChild<QLabel*>("lblDebugStatus")->text(),
                 MainWindow::tr("Debug stopped"));
    }

    void testDebugPagePopulatesOnStop() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_page.n");
        writeFile(path, kDebugSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);

        //Breakpoint on line 6 (total = total + 2), then debug.
        QTextCursor cursor = code->textCursor();
        cursor.movePosition(QTextCursor::Start);
        for (int i = 0; i < 5; ++i)  // 0-based block 5 == line 6
            cursor.movePosition(QTextCursor::NextBlock);
        code->setTextCursor(cursor);
        act(window, "actToggleBreakpoint")->trigger();
        act(window, "actStartDebug")->trigger();  // synchronous build

        //The pause flips to the debug page.
        QTabWidget* output = window.findChild<QTabWidget*>("tabOutput");
        QVERIFY(output != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            output->currentWidget()
                == window.findChild<QWidget*>("tabDebug"),
            30000);
        //The stop lands on line 6: paused line marked, caret moved there.
        CodeEditor* stoppedEditor = currentCode(window);
        QVERIFY(stoppedEditor != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(stoppedEditor->stoppedLine() == 6, 30000);
        QCOMPARE(stoppedEditor->textCursor().blockNumber(), 5);
        //Stack tree: the innermost frame is main.
        QTreeWidget* stack = window.findChild<QTreeWidget*>("tvwDebugStack");
        QVERIFY(stack != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(stack->topLevelItemCount() >= 1, 10000);
        QCOMPARE(stack->topLevelItem(0)->text(1), QString("dbg_page.main"));
        //Variables tree: total == 40 (int) at the pause.
        QTreeWidget* vars = window.findChild<QTreeWidget*>("tvwDebugVars");
        QVERIFY(vars != nullptr);
        const auto hasTotalRow = [&] {
            for (int i = 0; i < vars->topLevelItemCount(); ++i) {
                const QTreeWidgetItem* item = vars->topLevelItem(i);
                if (item->text(0) == QLatin1String("total")
                    && item->text(1) == QLatin1String("int")
                    && item->text(2) == QLatin1String("40"))
                    return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(hasTotalRow(), 10000);
        //Program output landed on the terminal before the pause --
        //verbatim: io.printLine rides in as a text half plus a newline half,
        //so the reset screen holds exactly "hi" (ScreenText drops
        //trailing blank rows; the newline only moved the cursor).
        QCOMPARE(runTerminal(window)->screenText(), std::string("hi"));
        //Paused session: F5 doubles as Continue, the steps are live.
        QVERIFY(act(window, "actStartDebug")->isEnabled());
        QVERIFY(act(window, "actStopDebug")->isEnabled());
        QVERIFY(act(window, "actStepInto")->isEnabled());
        //Build/Run stay gated off for the whole live session.
        QVERIFY(!act(window, "actStartRunning")->isEnabled());
        QVERIFY(!act(window, "actBuild")->isEnabled());

        //Continue: the program runs to its exit and the session retires.
        act(window, "actStartDebug")->trigger();
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
        QVERIFY(!act(window, "actStopDebug")->isEnabled());
        QVERIFY(act(window, "actStartRunning")->isEnabled());
        QVERIFY(act(window, "actBuild")->isEnabled());
        //The paused-line highlight did not survive the session.
        QCOMPARE(stoppedEditor->stoppedLine(), 0);
    }

    //K5: a stop on a spawned context lists every context of the run in
    //the new left pane, with the selection marker on the stopped one and
    //the stack/variables still addressing the stopped context.
    void testDebugPageShowsContextsOnStop() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_ctx.n");
        writeFile(path, kDebugConcurrencySource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        moveCursorToLine(code, 10);
        act(window, "actToggleBreakpoint")->trigger();
        act(window, "actStartDebug")->trigger();  // synchronous build

        //Deterministic stop: the worker hit the breakpoint (context 1),
        //main is parked in the empty-channel recv (context 0).
        QTreeWidget* contexts =
            window.findChild<QTreeWidget*>("tvwDebugContexts");
        QVERIFY(contexts != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(contexts->topLevelItemCount() == 2, 30000);
        QCOMPARE(contexts->topLevelItem(0)->text(0), QString("0"));
        QVERIFY2(contexts->topLevelItem(0)->text(1).contains("parked"),
                 "main must list as parked in the empty-channel recv");
        QCOMPARE(contexts->topLevelItem(1)->text(0), QString("1"));
        QVERIFY(contexts->currentItem() != nullptr);
        QCOMPARE(contexts->currentItem()->text(0), QString("1"));
        //The stack and variables address the STOPPED context: the
        //worker's run() frame and its loop counter.
        QTreeWidget* stack = window.findChild<QTreeWidget*>("tvwDebugStack");
        QTRY_VERIFY_WITH_TIMEOUT(
            stack->topLevelItemCount() >= 1
                && stack->topLevelItem(0)->text(1) == QString("run"),
            10000);
        QTreeWidget* vars = window.findChild<QTreeWidget*>("tvwDebugVars");
        const auto hasLocal = [&vars](const char* name, const char* value) {
            for (int i = 0; i < vars->topLevelItemCount(); ++i) {
                const QTreeWidgetItem* item = vars->topLevelItem(i);
                if (item->text(0) == QLatin1String(name)
                    && item->text(2) == QLatin1String(value))
                    return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(hasLocal("k", "50"), 10000);

        //Continue: the program exits and the session teardown clears
        //all three debug trees.
        act(window, "actStartDebug")->trigger();  // F5 = Continue
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QTRY_VERIFY_WITH_TIMEOUT(contexts->topLevelItemCount() == 0, 10000);
        QCOMPARE(stack->topLevelItemCount(), 0);
        QCOMPARE(vars->topLevelItemCount(), 0);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
    }

    //K5: clicking a context row switches the stack/variables/editor to
    //that context AND arms it as the step target -- F10 on the selected
    //PARKED context releases the others and stops it at its next
    //statement after the recv wakes (selection-armed stepping, end to
    //end through nide).
    void testContextRowClickSwitchesViewAndSteps() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_ctx.n");
        writeFile(path, kDebugConcurrencySource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        moveCursorToLine(code, 10);
        act(window, "actToggleBreakpoint")->trigger();
        act(window, "actStartDebug")->trigger();  // synchronous build

        QTreeWidget* contexts =
            window.findChild<QTreeWidget*>("tvwDebugContexts");
        QVERIFY(contexts != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(contexts->topLevelItemCount() == 2, 30000);
        QTreeWidget* stack = window.findChild<QTreeWidget*>("tvwDebugStack");
        QTreeWidget* vars = window.findChild<QTreeWidget*>("tvwDebugVars");

        //Click the parked main row. Invoked at slot level: this suite
        //never shows the window, so a geometric click has no laid-out
        //target to hit (the slot call still drives the full real chain
        //of DebugClient -> ndb child -> events -> trees).
        QMetaObject::invokeMethod(&window, "on_tvwDebugContexts_itemClicked",
            Q_ARG(QTreeWidgetItem*, contexts->topLevelItem(0)),
            Q_ARG(int, 0));
        //Stack and variables re-address to context 0: main's frame and
        //the parked recv's declared-unassigned local (int 0).
        QTRY_VERIFY_WITH_TIMEOUT(
            stack->topLevelItemCount() >= 1
                && stack->topLevelItem(0)->text(1) == QString("dbg_ctx.main"),
            10000);
        const auto hasLocal = [&vars](const char* name, const char* value) {
            for (int i = 0; i < vars->topLevelItemCount(); ++i) {
                const QTreeWidgetItem* item = vars->topLevelItem(i);
                if (item->text(0) == QLatin1String(name)
                    && item->text(2) == QLatin1String(value))
                    return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(hasLocal("v", "0"), 10000);
        //The editor jumped to main's parked statement (line 19).
        QCOMPARE(currentCode(window)->textCursor().blockNumber(), 18);
        //The status names the inspected context.
        QVERIFY(window.findChild<QLabel*>("lblDebugStatus")->text()
                    .contains(QLatin1String("Context 0")));

        //Re-clicking the selected row is an idempotent refresh: main's
        //one frame reloads exactly once (no ghost rows from a missed
        //clear, no duplicate frames from a data echo).
        QMetaObject::invokeMethod(&window, "on_tvwDebugContexts_itemClicked",
            Q_ARG(QTreeWidgetItem*, contexts->topLevelItem(0)),
            Q_ARG(int, 0));
        QTRY_VERIFY_WITH_TIMEOUT(
            stack->topLevelItemCount() == 1
                && stack->topLevelItem(0)->text(1) == QString("dbg_ctx.main"),
            10000);

        //F10 steps the selected parked context: the worker runs on and
        //finishes, main wakes from recv and stops at line 20 -- the
        //statement after the parked call -- and the marker follows the
        //new stop back to context 0.
        act(window, "actStepOver")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            currentCode(window)->stoppedLine() == 20, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(
            contexts->currentItem() != nullptr
                && contexts->currentItem()->text(0) == QString("0"),
            10000);

        //Continue to the exit: join returns at once (worker finished).
        act(window, "actStartDebug")->trigger();  // F5 = Continue
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
    }

    void testStopButtonEndsInfiniteLoop() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_spin.n");
        writeFile(path, kSpinSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actStartDebug")->trigger();  // synchronous build

        act(window, "actStopDebug")->trigger();
        //The child must be gone (no orphan ndb) and the user-initiated
        //stop reports as the normal end it was, not as a crash.
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChildren<DebugClient*>().isEmpty(), 30000);
        QCOMPARE(window.findChild<QLabel*>("lblDebugStatus")->text(),
                 MainWindow::tr("Debug stopped"));
    }

    void testCloseEventKillsDebugChild() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        window.show();
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_close.n");
        writeFile(path, kSpinSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        act(window, "actStartDebug")->trigger();  // synchronous build
        QVERIFY(!window.findChildren<DebugClient*>().isEmpty());

        //Closing the window kills the live session without prompts.
        window.close();
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChildren<DebugClient*>().isEmpty(), 30000);
        QVERIFY(!window.isVisible());
    }

    //Toggle ON+OFF inside the launch window, before ndb's receipt for
    //the add can arrive: the remove lookup finds no wire id yet, so the
    //receipt handler must retire the materialized breakpoint -- without
    //that self-heal ndb ghosts on line 6 and stops there.
    void testToggleOffInLaunchWindowLeavesNoGhost() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_ghost.n");
        writeFile(path, kDebugSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        moveCursorToLine(code, 6);

        //The trigger is synchronous and no event turn runs after the
        //launch, so both toggles land while ndb's receipt is in flight.
        act(window, "actStartDebug")->trigger();
        act(window, "actToggleBreakpoint")->trigger();  // on  -> `b` out
        act(window, "actToggleBreakpoint")->trigger();  // off -> id unknown
        QVERIFY(code->breakpointLines().isEmpty());

        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QCOMPARE(code->stoppedLine(), 0);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
    }

    //Toggle a breakpoint ON while Running, reach the next stop: the
    //queued add replays there and behaves like a real breakpoint (bound
    //dot, then an actual hit when the line runs).
    void testQueuedBreakpointReplaysAtNextStop() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_qadd.n");
        writeFile(path, kLoopSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        moveCursorToLine(code, 10);  // the post-loop freeze line
        act(window, "actToggleBreakpoint")->trigger();  // prelude bp

        act(window, "actStartDebug")->trigger();
        QVERIFY(!window.findChildren<DebugClient*>().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            window.findChildren<DebugClient*>().first()->state(),
            DebugClient::State::Running, 30000);

        //Running: the toggle must queue (store flips now, wire waits).
        moveCursorToLine(code, 2);
        act(window, "actToggleBreakpoint")->trigger();
        QCOMPARE(code->breakpointLines(), QSet<int>({2, 10}));

        //The loop ends, the line-10 prelude stop lands, the queue
        //replays: the line-2 breakpoint binds (dot goes filled).
        QTRY_VERIFY_WITH_TIMEOUT(code->stoppedLine() == 10, kLoopStopTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(
            code->boundBreakpointLines().contains(2), 10000);

        //Resume: the replayed breakpoint actually hits in touch().
        act(window, "actStartDebug")->trigger();  // Continue
        QTRY_VERIFY_WITH_TIMEOUT(code->stoppedLine() == 2, 30000);
        act(window, "actStartDebug")->trigger();  // Continue
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
    }

    //Toggle ON and OFF while Running (the issue shape: the add and its
    //undo replay back to back at the next stop, where the remove cannot
    //know the add's wire id yet): the receipt handler must retire the
    //ghost or the resumed program stops on the removed line.
    void testQueuedAddRemoveLeavesNoGhost() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_qghost.n");
        writeFile(path, kLoopSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        moveCursorToLine(code, 10);
        act(window, "actToggleBreakpoint")->trigger();  // prelude bp

        act(window, "actStartDebug")->trigger();
        QVERIFY(!window.findChildren<DebugClient*>().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            window.findChildren<DebugClient*>().first()->state(),
            DebugClient::State::Running, 30000);

        //Both toggles queue (no stop in between); only the prelude
        //breakpoint on line 10 remains in the store.
        moveCursorToLine(code, 2);
        act(window, "actToggleBreakpoint")->trigger();  // on
        act(window, "actToggleBreakpoint")->trigger();  // off
        QCOMPARE(code->breakpointLines(), QSet<int>{10});

        //The stop replays the add; its receipt arrives after the undo
        //lookup, so the receipt handler must delete the materialized bp.
        QTRY_VERIFY_WITH_TIMEOUT(code->stoppedLine() == 10, kLoopStopTimeoutMs);
        act(window, "actStartDebug")->trigger();  // Continue
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QCOMPARE(code->stoppedLine(), 0);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
    }

    //F9 auto-repeat on/off/on in ONE Running phase: three toggles queue
    //for the same line, and the flush must replay only the NET effect --
    //exactly one breakpoint reaches ndb. The stop hits once, the
    //toggle-off retires it, and the resumed program exits without any
    //further stop.
    void testTripleToggleLeavesExactlyOneBreakpoint() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_3tog.n");
        writeFile(path, kLoopSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        moveCursorToLine(code, 10);
        act(window, "actToggleBreakpoint")->trigger();  // prelude bp

        act(window, "actStartDebug")->trigger();
        QVERIFY(!window.findChildren<DebugClient*>().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            window.findChildren<DebugClient*>().first()->state(),
            DebugClient::State::Running, 30000);

        //Three toggles, no stop in between: on / off / on.
        moveCursorToLine(code, 2);
        act(window, "actToggleBreakpoint")->trigger();  // on
        act(window, "actToggleBreakpoint")->trigger();  // off
        act(window, "actToggleBreakpoint")->trigger();  // on
        QCOMPARE(code->breakpointLines(), QSet<int>({2, 10}));

        //The stop coalesces the queue; the single breakpoint binds.
        QTRY_VERIFY_WITH_TIMEOUT(code->stoppedLine() == 10, kLoopStopTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(
            code->boundBreakpointLines().contains(2), 10000);

        //Resume: the one breakpoint hits in touch().
        act(window, "actStartDebug")->trigger();  // Continue
        QTRY_VERIFY_WITH_TIMEOUT(code->stoppedLine() == 2, 30000);

        //Toggle-off (immediate in the stop window), then resume: no
        //second breakpoint may linger -- the program just exits.
        moveCursorToLine(code, 2);
        act(window, "actToggleBreakpoint")->trigger();
        QCOMPARE(code->breakpointLines(), QSet<int>{10});
        act(window, "actStartDebug")->trigger();  // Continue
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QCOMPARE(code->stoppedLine(), 0);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
    }

    //A child line can still drain after the session is torn down
    //(closeEvent stops and tears down synchronously while ndb is still
    //running, so a buffered stop/bp-receipt line can dispatch into a
    //released client): the debug slots must tolerate a dead session,
    //like their on_* siblings that guard m_debugClient.
    void testDebugSlotsTolerateDeadSession() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_dead.n");
        writeFile(path, kDebugSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        QVERIFY(currentCode(window) != nullptr);
        QVERIFY(window.findChildren<DebugClient*>().isEmpty());  // no session

        //Direct slot invocation with no live session (m_debugClient is
        //null): neither call may dereference it.
        QVERIFY(QMetaObject::invokeMethod(&window, "onDebugStopped",
            Q_ARG(QString, QStringLiteral("breakpoint")), Q_ARG(int, 1),
            Q_ARG(QString, QStringLiteral("dbg_dead.main")),
            Q_ARG(QString, path), Q_ARG(int, 6), Q_ARG(int, 1),
            Q_ARG(int, 1), Q_ARG(int, 0)));
        QVERIFY(QMetaObject::invokeMethod(&window, "onDebugBreakpointBound",
            Q_ARG(int, 1), Q_ARG(QString, path), Q_ARG(int, 6),
            Q_ARG(bool, true)));
    }

    //Toggle a known-id breakpoint OFF while Running: the queued remove
    //replays at the next stop and the line must not hit afterwards.
    void testQueuedRemoveReplaysAtNextStop() {
        clearBreakpointStore();  //before the ctor, which loads the store
        MainWindow window;
        QTemporaryDir dir;
        const QString path = QDir(dir.path()).filePath("dbg_qrem.n");
        writeFile(path, kLoopSource);
        inExec([&path] { acceptFileDialog(path); });
        act(window, "actOpenFile")->trigger();
        CodeEditor* code = currentCode(window);
        QVERIFY(code != nullptr);
        moveCursorToLine(code, 2);
        act(window, "actToggleBreakpoint")->trigger();  // bp in touch
        moveCursorToLine(code, 10);
        act(window, "actToggleBreakpoint")->trigger();  // post-loop bp

        act(window, "actStartDebug")->trigger();
        QVERIFY(!window.findChildren<DebugClient*>().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(
            window.findChildren<DebugClient*>().first()->state(),
            DebugClient::State::Running, 30000);

        //Running: undo the touch breakpoint (its wire id is known); only
        //the prelude breakpoint on line 10 remains in the store.
        moveCursorToLine(code, 2);
        act(window, "actToggleBreakpoint")->trigger();
        QCOMPARE(code->breakpointLines(), QSet<int>{10});

        //The line-10 stop replays the remove; resuming must NOT hit the
        //removed touch breakpoint.
        QTRY_VERIFY_WITH_TIMEOUT(code->stoppedLine() == 10, kLoopStopTimeoutMs);
        act(window, "actStartDebug")->trigger();  // Continue
        QLabel* status = window.findChild<QLabel*>("lblDebugStatus");
        QVERIFY(status != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(
            status->text() == MainWindow::tr("Exited (code 42)"), 30000);
        QCOMPARE(code->stoppedLine(), 0);
        QTRY_VERIFY(window.findChildren<DebugClient*>().isEmpty());
    }

    //--- compile-log navigation ---

    void testCompileLogNavigation() {
        MainWindow window;
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        const QString mainPath = QDir(dir.path()).filePath("App/main.n");

        CompileLogItemInfo info;
        info.filePath = mainPath;
        info.line = 2;      // "    return 42;"
        info.column = 3;
        info.message = "Error: boom";
        CompileLogBrowser* log =
            window.findChild<CompileLogBrowser*>("txtCompileOut");
        //moc records the signal's parameter type as written (without
        //the namespace), so the Q_ARG spelling must match that.
        QMetaObject::invokeMethod(log, "lineSelected",
                                  Q_ARG(CompileLogItemInfo, info));

        //The editor opened at the error site (QTextCursor is 0-based).
        QCOMPARE(tabCodes(window)->count(), 1);
        QCOMPARE(currentCode(window)->textCursor().blockNumber(), 1);
        QCOMPARE(currentCode(window)->textCursor().columnNumber(), 2);
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Error: boom"));
    }

    //--- close event ---

    void testCloseEventPromptsOnDirtyEditor() {
        QTemporaryDir dir;

        //Cancel on the single prompt (the dirty editor; the implicit
        //wrapper never prompts on its own) keeps the window open.
        {
            MainWindow window;
            window.show();
            openFixtureProject(window, dir.path());
            QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
                Q_ARG(QModelIndex, firstFileIndex(window)));
            currentCode(window)->appendPlainText("    int x = 1;");

            ModalTripwire promptGuard(
                [] { answerMessageBox(QMessageBox::Cancel); });
            window.close();
            QVERIFY(window.isVisible());
        }

        //Discard answers the editor prompt (and any second prompt a
        //regression might reintroduce) and the window closes.
        {
            MainWindow window;
            window.show();
            openFixtureProject(window, dir.path());
            QMetaObject::invokeMethod(solutionView(window), "doubleClicked",
                Q_ARG(QModelIndex, firstFileIndex(window)));
            currentCode(window)->appendPlainText("    int x = 1;");

            ModalTripwire promptGuard(
                [] { answerMessageBox(QMessageBox::Discard); });
            window.close();
            QVERIFY(!window.isVisible());
            QCOMPARE(tabCodes(window)->count(), 0);
        }
    }

    //The literal 0.7.6 complaint: an opened project (implicit wrapper)
    //plus an opened standalone file, zero edits -- quitting must not
    //claim unsaved changes.
    void testCloseEventSilentWithoutUserChanges() {
        MainWindow window;
        window.show();
        QTemporaryDir dir;
        openFixtureProject(window, dir.path());
        const QString soloPath = QDir(dir.path()).filePath("solo.n");
        writeFile(soloPath, kMainSource);
        inExec([&] { acceptFileDialog(soloPath); });
        act(window, "actOpenFile")->trigger();
        QCOMPARE(tabCodes(window)->count(), 1);  // open, not dirty

        ModalTripwire noPhantomPrompt(
            [] { failOnMessageBox("quit must stay silent when nothing "
                                  "user-visible changed"); });
        window.close();
        QVERIFY(!window.isVisible());
    }

    //--- icons (Step 8) ---

    void testActionAndTreeIcons() {
        MainWindow window;

        //The 14 icon-bearing actions. Force a real pixmap
        //load -- QIcon(path).isNull() stays false even for a missing
        //file (the engine is lazy), a null pixmap does not.
        const char* const iconActions[] = {
            "actNewFile",     "actOpenFile",      "actSaveFile",
            "actNewProject",  "actOpenProject",   "actAddExistFile",
            "actAddNewFile",  "actRemoveFile",    "actProjectProp",
            "actBuild",       "actStartRunning",  "actStopRunning",
            "actSaveAll",     "actSaveProject",
        };
        for (const char* name : iconActions) {
            QVERIFY2(!act(window, name)->icon()
                          .pixmap(QSize(16, 16))
                          .isNull(),
                     name);
        }

        //The solution tree decorates its three node kinds.
        QTemporaryDir dir;
        const QModelIndex projectIndex =
            openFixtureProject(window, dir.path());
        QAbstractItemModel* model = solutionView(window)->model();
        const QModelIndex solutionIndex = projectIndex.parent();
        const QModelIndex fileIndex =
            model->index(0, 0, projectIndex);
        for (const QModelIndex& index :
             {solutionIndex, projectIndex, fileIndex}) {
            QVERIFY(!index.data(Qt::DecorationRole)
                         .value<QIcon>()
                         .pixmap(QSize(16, 16))
                         .isNull());
        }
    }

    //--- translations (Step 8) ---

    void testInstallTranslations() {
        QApplication* app = static_cast<QApplication*>(qApp);

        //zh_CN: the English-authored code strings flip to Chinese.
        //Escapes keep this file pure ASCII (MSVC reads BOM-less
        //sources in the system codepage): 构建成功 is
        //"Build succeeded" in Chinese, 就绪 is "Ready".
        QTranslator* zh = nlang::installTranslations(app, QLocale("zh_CN"));
        QVERIFY(zh != nullptr);
        QCOMPARE(MainWindow::tr("Build succeeded"),
                 QString::fromUtf16(u"\u6784\u5EFA\u6210\u529F"));
        QCOMPARE(MainWindow::tr("Ready"),
                 QString::fromUtf16(u"\u5C31\u7EEA"));
        //Debug session strings land in the C++ context (one pin each;
        //the debugger chapter wording).
        QCOMPARE(MainWindow::tr("Debug stopped"),
                 QString::fromUtf16(u"\u8C03\u8BD5\u5DF2\u505C\u6B62"));
        QCOMPARE(MainWindow::tr("Exited (code %1)").arg(42),
                 QString::fromUtf16(u"\u5DF2\u9000\u51FA\uFF08\u8FD4\u56DE\u7801 %1\uFF09").arg(42));
        //Default names stay untranslated so they match the (also
        //untranslated) default file names.
        QCOMPARE(MainWindow::tr("Solution1"), QString("Solution1"));
        qApp->removeTranslator(zh);
        delete zh;

        //en_US: the Chinese-authored .ui strings flip to English
        //(uic-generated setupUi translates in the "MainWindow"
        //context; 文件(&F) is the menu title "文件(&F)").
        QTranslator* en = nlang::installTranslations(app, QLocale("en_US"));
        QVERIFY(en != nullptr);
        QCOMPARE(QApplication::translate("MainWindow",
                                         u8"\u6587\u4EF6(&F)"),
                 QString("&File"));
        //The debug actions group (uic context) flips to English too.
        QCOMPARE(QApplication::translate("MainWindow",
                                         u8"\u542F\u52A8\u8C03\u8BD5"),
                 QString("Start Debugging"));
        QCOMPARE(QApplication::translate("MainWindow",
                                         u8"\u5207\u6362\u65AD\u70B9"),
                 QString("Toggle Breakpoint"));
        qApp->removeTranslator(en);
        delete en;

        //A locale without a catalog installs nothing; the authored
        //strings show through unchanged.
        QVERIFY(nlang::installTranslations(app, QLocale("fr_FR"))
                == nullptr);
        QCOMPARE(MainWindow::tr("Build succeeded"),
                 QString("Build succeeded"));
    }

    //--- view menu ---

    void testViewToggles() {
        MainWindow window;
        window.show();

        QTabWidget* output = window.findChild<QTabWidget*>("tabOutput");
        QAction* viewOutput = act(window, "actViewOutput");
        QVERIFY(viewOutput->isChecked());
        QVERIFY(output->isVisible());

        viewOutput->trigger();
        QVERIFY(!output->isVisible());
        viewOutput->trigger();
        QVERIFY(output->isVisible());

        //Hiding the dock via its close button un-checks the view action.
        QDockWidget* dock = window.findChild<QDockWidget*>("dckSolution");
        QVERIFY(act(window, "actViewSolution")->isChecked());
        dock->hide();
        QVERIFY(!act(window, "actViewSolution")->isChecked());
    }

    //--- help (docs site in the embedded viewer) ---

    void testToolbarIconSizeAppliedFromPersistedSettings() {
        //The ctor applies the persisted icon size to the toolbar; the
        //Options accept path reuses the same applyToolbarIconSize, so
        //the construction case pins the shared glue.
        QSettings settings;
        settings.setValue("ide/toolbarIconSize", "large");
        MainWindow window;
        QToolBar* bar = window.findChild<QToolBar*>("mainToolBar");
        QVERIFY(bar != nullptr);
        QCOMPARE(bar->iconSize(), QSize(48, 48));
        settings.remove("ide");
        MainWindow unset;
        QCOMPARE(unset.findChild<QToolBar*>("mainToolBar")->iconSize(),
                 QSize(32, 32));
    }

    void testLocateHelpPageFindsDevTreeSite() {
        // nlang_docs generates <build>/docs/site/{zh,en}; the test exe
        // sits at <build>/tests/Release -- the ancestor walk finds the
        // trees two hops up. The language setting picks the primary
        // tree; the other language is the fallback for pages whose
        // translation has not landed yet (pending-list state).
        if (locateHelpPage("specification/index").isEmpty())
            QSKIP("docs site not built (NLANG_BUILD_DOCS=OFF)");
        QSettings settings;
        settings.setValue("ide/language", "zh");
        QVERIFY(locateHelpPage("getting-started/what-is-nlang")
                     .endsWith("/zh/getting-started/what-is-nlang.html"));
        QVERIFY(locateHelpPage("specification/index")
                     .endsWith("/zh/specification/index.html"));
        QVERIFY(locateHelpPage("vm-architecture/overview")
                     .endsWith("/zh/vm-architecture/overview.html"));
        QVERIFY(locateHelpPage("cli-tools/overview")
                     .endsWith("/zh/cli-tools/overview.html"));
        settings.setValue("ide/language", "en");
        QVERIFY(locateHelpPage("specification/index")
                     .endsWith("/en/specification/index.html"));
        QVERIFY(locateHelpPage("cli-tools/overview")
                     .endsWith("/en/cli-tools/overview.html"));
        QVERIFY(locateHelpPage("getting-started/what-is-nlang")
                     .endsWith("/en/getting-started/what-is-nlang.html"));
        QVERIFY(locateHelpPage("no-such-document").isEmpty());
        settings.remove("ide");
    }

    void testHelpOpensEmbeddedBrowser() {
        const QString page = locateHelpPage("specification/index");
        if (page.isEmpty())
            QSKIP("docs site not built (NLANG_BUILD_DOCS=OFF)");
        MainWindow window;
        //A Help entry opens the in-IDE viewer (never the system
        //browser) on the requested page.
        act(window, "actHelpLanguageSpec")->trigger();
        HelpBrowser* browser = window.findChild<HelpBrowser*>();
        QVERIFY(browser != nullptr);
        QVERIFY(browser->isVisible());
        QVERIFY(browser->windowTitle() == HelpBrowser::tr("NLang Help"));
        QWebEngineView* view =
            browser->findChild<QWebEngineView*>("helpWebView");
        QVERIFY(view != nullptr);
        QVERIFY(page.endsWith("/specification/index.html"));
        //Loading is asynchronous Chromium work; the view's url flips
        //once the load starts, which is all this asserts.
        QTRY_COMPARE(view->url(), QUrl::fromLocalFile(page));
        //A second entry reuses the same window and navigates it.
        act(window, "actHelpGettingStarted")->trigger();
        QCOMPARE(window.findChildren<HelpBrowser*>().size(), 1);
        const QString gettingStarted =
            locateHelpPage("getting-started/what-is-nlang");
        QVERIFY(gettingStarted.endsWith("/getting-started/what-is-nlang.html"));
        QTRY_COMPARE(view->url(), QUrl::fromLocalFile(gettingStarted));
        //The Command-line Tools entry mirrors the chapter entries.
        QVERIFY(act(window, "actHelpCliTools") != nullptr);
        act(window, "actHelpCliTools")->trigger();
        QCOMPARE(window.findChildren<HelpBrowser*>().size(), 1);
        QTRY_COMPARE(view->url(), QUrl::fromLocalFile(
                         locateHelpPage("cli-tools/overview")));
    }

    void testHelpSearchFindsResults() {
        //Over file:// material's search cannot fetch the JSON index; it
        //script-tags search/search_index.js (defining __index) instead,
        //which the docs pipeline must therefore generate (the mkdocs
        //search plugin emits only the .json). A real query must surface
        //real results, covering index load and the search run in one go.
#ifdef _DEBUG
        //Qt 5.15's DEBUG QtWebEngineProcessd dies ~1.6s after load on
        //a Blink CHECK (LocalFrameView::updateLifecyclePhasesInternal
        //reentrance; captured via --enable-logging=stderr) — every
        //post-load runJavaScript callback is then dropped, so this
        //JS-bridge test cannot run against the Debug renderer at all.
        //Third-party crash, not our wiring: testHelpOpensEmbeddedBrowser
        //(load + view wiring) stays live in Debug; full coverage runs
        //in Release builds.
        QSKIP("Qt 5.15 Debug WebEngine renderer CHECK-crashes after load");
#endif
        if (locateHelpPage("specification/index").isEmpty())
            QSKIP("docs site not built (NLANG_BUILD_DOCS=OFF)");
        MainWindow window;
        act(window, "actHelpLanguageSpec")->trigger();
        QWebEngineView* view = window.findChild<QWebEngineView*>("helpWebView");
        QVERIFY(view != nullptr);
        //The spy attaches synchronously right after trigger(), while
        //loadFinished reaches the page asynchronously over Chromium IPC
        //-- so it can never be missed (a later attach, after the url
        //has flipped, could lose a fast local load and dead-wait).
        QSignalSpy loaded(view->page(), &QWebEnginePage::loadFinished);
        //The url flips at load START; the search form only exists once
        //the document finished parsing.
        QTRY_VERIFY(view->url().toString().endsWith(".html"));
        QTRY_VERIFY_WITH_TIMEOUT(loaded.count() > 0,
                                 kHelpPageLoadTimeoutMs);
        //Type into the real search box and let material react to the
        //input event the way a user's keystrokes arrive. Material
        //binds its search handler only once its bundle has run, so the
        //typing retries IN THE PAGE (a setTimeout loop reporting into
        //window.__helpSearch) -- one bridge call to start it, then
        //throttled flag reads, instead of a runJavaScript per poll.
        const char* const kickSearchJs =
            "(()=>{"
            "const type=()=>{const q=document.querySelector("
            "'[data-md-component=\"search-query\"]');"
            "if(!q)return 'no-input';"
            "q.focus();q.value='foreach';"
            "q.dispatchEvent(new Event('focus',{bubbles:true}));"
            "q.dispatchEvent(new Event('input',{bubbles:true}));"
            "return 'typed';};"
            //Result entries by their wrapping link, not bare articles:
            //material renders <a ...><article>...</article></a>, and
            //the queryless help placeholder counts as an article.
            "const resultCount=()=>document.querySelectorAll("
            "'.md-search-result__list a[href$=\".html\"] article').length;"
            "window.__helpSearch='waiting';"
            "let tries=0;"
            "const attempt=()=>{const typed=type();"
            "if(typed!=='typed'){window.__helpSearch=typed;return;}"
            "const hits=resultCount();"
            "if(hits>0){window.__helpSearch='ok:'+hits;return;}"
            "if(++tries>=40){window.__helpSearch='timeout:'+hits;return;}"
            "setTimeout(attempt,300);};"
            "attempt();return 'kicked';})()";
        QString kickStatus;
        view->page()->runJavaScript(QLatin1String(kickSearchJs),
            [&](const QVariant& v){ kickStatus = v.toString(); });
        QTRY_VERIFY_WITH_TIMEOUT(kickStatus == QLatin1String("kicked"),
                                 kHelpPageLoadTimeoutMs);
        QString searchState;
        QElapsedTimer sinceProbe;
        sinceProbe.start();
        QVERIFY2(QTest::qWaitFor([&]() {
            if (sinceProbe.hasExpired(kHelpSearchProbeMs)) {
                sinceProbe.restart();
                view->page()->runJavaScript(
                    QLatin1String("window.__helpSearch || ''"),
                    [&](const QVariant& v){ searchState = v.toString(); });
            }
            return searchState.startsWith(QLatin1String("ok:"));
        }, kHelpSearchTimeoutMs), qPrintable(searchState));
    }

    void testHelpLinksNavigateToHtmlPages() {
        //Regression for the directory-listing bug: every internal link in
        //the site must land on a .html page, never a directory index.
#ifdef _DEBUG
        //Same Debug-renderer crash as testHelpSearchFindsResults: the
        //click dispatch rides a runJavaScript round trip the crashed
        //Debug renderer never answers.
        QSKIP("Qt 5.15 Debug WebEngine renderer CHECK-crashes after load");
#endif
        if (locateHelpPage("specification/index").isEmpty())
            QSKIP("docs site not built (NLANG_BUILD_DOCS=OFF)");
        MainWindow window;
        act(window, "actHelpLanguageSpec")->trigger();
        QWebEngineView* view = window.findChild<QWebEngineView*>("helpWebView");
        QVERIFY(view != nullptr);
        //Same early-spy rationale as in testHelpSearchFindsResults.
        QSignalSpy loaded(view->page(), &QWebEnginePage::loadFinished);
        //The url flips at load START; anchors only exist once the
        //document finished parsing.
        QTRY_VERIFY(view->url().toString().endsWith(".html"));
        QTRY_VERIFY_WITH_TIMEOUT(loaded.count() > 0,
                                 kHelpPageLoadTimeoutMs);
        QString clickedUrl;
        bool clicked = false;
        view->page()->runJavaScript(
            "(()=>{const a=[...document.querySelectorAll('a[href]')]"
            ".find(a=>a.getAttribute('href').endsWith('.html'));"
            "if(a){a.click();return a.href;}return '';})()",
            [&](const QVariant& v){ clickedUrl = v.toString(); clicked = true; });
        //QTRY's 5s default is a Release-shaped ceiling; a Debug
        //WebEngine round trip on the material page can outlast it.
        QTRY_VERIFY_WITH_TIMEOUT(clicked, kHelpPageLoadTimeoutMs);
        QVERIFY(!clickedUrl.isEmpty());
        QTRY_COMPARE(view->url().toString(), clickedUrl);
        QVERIFY(view->url().toString().endsWith(".html"));
    }

    //--- user journey (Step 10) ---

    //The plan's IDE checklist walked as ONE continuous session: new
    //solution -> new project -> new file -> edit & save -> syntax
    //highlight -> build -> run -> error navigation. The earlier tests
    //cover each slice in isolation; this one proves they compose
    //through the real actions, dialogs, ncc and nvm.
    void testUserJourneyE2E() {
        MainWindow window;
        QTemporaryDir dir;

        //New solution: the tree roots at Solution1.
        act(window, "actNewSolution")->trigger();
        QAbstractItemModel* model = solutionView(window)->model();
        QCOMPARE(model->index(0, 0).data().toString(),
                 QString("Solution1"));

        //New project through the real properties dialog.
        inExec([&] { acceptProjectDialog("App", dir.path()); });
        act(window, "actNewProject")->trigger();
        const QModelIndex projectIndex =
            model->index(0, 0, model->index(0, 0));
        QCOMPARE(projectIndex.data().toString(), QString("App"));

        //New file through the real new-file dialog; it opens in the
        //editor.
        inExec([&] { acceptNewFileDialog("main.n"); });
        act(window, "actAddNewFile")->trigger();
        CodeEditor* editor = currentCode(window);
        QCOMPARE(tabCodes(window)->tabText(0), QString("main.n"));

        //Edit and explicitly save: the typed program reaches the disk.
        editor->setPlainText(kMainSource);
        act(window, "actSaveFile")->trigger();
        //Scoped so the read handle closes at the brace: the next Build
        //auto-saves the then-dirty editor atomically (QSaveFile renames
        //over the target), and Windows refuses that rename while any
        //handle holds the file open.
        {
            QFile saved(QDir(dir.path()).filePath("main.n"));
            QVERIFY(saved.open(QIODevice::ReadOnly | QIODevice::Text));
            QCOMPARE(QString::fromUtf8(saved.readAll()),
                     QString(kMainSource));
        }

        //The compiler's lexer colored the program: keyword blue,
        //number dark cyan.
        QCOMPARE(colorAt(editor->document()->firstBlock(), 0),
                 QColor(Qt::blue));                          // "public"
        const QTextBlock returnBlock =
            editor->document()->firstBlock().next();
        QCOMPARE(colorAt(returnBlock, 4), QColor(Qt::blue));      // "return"
        QCOMPARE(colorAt(returnBlock, 11), QColor(Qt::darkCyan)); // "42"

        //Build: ncc really ran (package on disk).
        act(window, "actBuild")->trigger();
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build succeeded"));
        QVERIFY(QFileInfo::exists(QDir(dir.path()).filePath("App.npkg")));

        //Run: nvm propagates main's exit code to the terminal.
        act(window, "actStartRunning")->trigger();
        terminal::TerminalWidget* executeTerminal = runTerminal(window);
        QVERIFY(QTest::qWaitFor([&] {
            return executeTerminal->screenText()
                .find("Program exited with code 42") != std::string::npos;
        }, 15000));

        //Break the source and rebuild: the diagnostic lands in the log
        //browser, and double-clicking that line opens the error site.
        editor->setPlainText(
            "public int main() {\n"
            "    return undefined_name;\n"
            "}\n");
        act(window, "actBuild")->trigger();
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Build failed"));
        CompileLogBrowser* log =
            window.findChild<CompileLogBrowser*>("txtCompileOut");
        QVERIFY(log->toPlainText().contains("Error"));

        //A real double-click on the diagnostic line. Lazy layout means
        //no valid geometry before resize + adjustSize (the un-shown
        //dock never ran a layout), and the click targets the viewport
        //with viewport-relative coordinates, as QTextEdit's mouse
        //handlers expect.
        log->resize(600, 200);
        log->document()->adjustSize();
        //Guard BEFORE cursor construction: a QTextCursor built from a
        //null QTextBlock dereferences a null document handle (an access
        //violation, not a test failure), so a regression that drops the
        //positioned "(line ...)" diagnostic must fail cleanly here.
        const QTextBlock diagnosticBlock =
            log->document()->find("(line ").block();
        QVERIFY2(diagnosticBlock.isValid(),
            "diagnostics must carry a source position for navigation");
        const QTextCursor diagnostic(diagnosticBlock);
        QVERIFY(!diagnostic.isNull());
        log->setTextCursor(diagnostic);
        QTest::mouseDClick(log->viewport(), Qt::LeftButton, Qt::NoModifier,
                           log->cursorRect(diagnostic).center());
        QCOMPARE(editor->textCursor().blockNumber(), 1);
    }
};

//QTEST_MAIN cannot host the embedded help browser: QtWebEngine
//requires AA_ShareOpenGLContexts before the QApplication exists.
//Otherwise this mirrors QTEST_MAIN's widget branch (AA_Use96Dpi,
//straight qExec; the keypad-navigation clause compiles to nothing in
//this Qt build).
int main(int argc, char* argv[]) {
    QApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QApplication app(argc, argv);
    app.setAttribute(Qt::AA_Use96Dpi, true);
    TestMainWindow tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "test_mainwindow.moc"
