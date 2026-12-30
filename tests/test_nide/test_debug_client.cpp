/*--- test_debug_client.cpp - DebugClient session tests ---
Real tools only, no mocks (mirrors test_mainwindow's real-tools
pattern): a real ncc compiles the fixture .n sources, a real
`ndb --machine` child runs each session. The exe paths arrive as
compile definitions (CMake generator expressions, forward slashes). ---*/
#include "DebugClient.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using nlang::DebugClient;

namespace {

constexpr int kSessionTimeoutMs = 30000;
constexpr int kKillTimeoutMs = 5000;
constexpr int kToolTimeoutMs = 60000;

//prog.n: prints, then computes 42. The line-7 breakpoint freezes the
//session before `total = total + i * 6` executes.
const char kProgSource[] =
    "import io;\n"                 //1
    "\n"                           //2
    "int main() {\n"               //3
    "    int total = 0;\n"         //4
    "    int i = 7;\n"             //5
    "    io.printLine(\"hi\");\n"      //6
    "    total = total + i * 6;\n" //7
    "    return total;\n"          //8
    "}\n";                         //9

//spin.n: never terminates, so only kill() can end the session.
const char kSpinSource[] =
    "int main() {\n"            //1
    "    int i = 0;\n"          //2
    "    while (true) {\n"      //3
    "        i = i + 1;\n"      //4
    "    }\n"                   //5
    "    return i;\n"           //6
    "}\n";                      //7

//throw.n: an uncaught NLang exception ends the session via the error
//event (ndb exits 1, no exited event).
const char kThrowSource[] =
    "int main() {\n"                       //1
    "    throw Exception(\"boom\");\n" //2
    "}\n";                                 //3

//deferThrow.n (v0.13.23 Task 12, spec D-10): the trigger throw freezes
//once (normal leg); the deferred boomB throws inside the unwinding
//search and must not freeze again — the replacement propagates to the
//outer catch and the run exits 0.
const char kDeferThrowSource[] =
    "const class BoomA : Exception {\n"         //1
    "    public BoomA() { super(\"boom-a\"); }\n"  //2
    "}\n"                                       //3
    "\n"                                        //4
    "const class BoomB : Exception {\n"         //5
    "    public BoomB() { super(\"boom-b\"); }\n"  //6
    "}\n"                                       //7
    "\n"                                        //8
    "void boomB() {\n"                          //9
    "    throw BoomB();\n"                      //10
    "}\n"                                       //11
    "\n"                                        //12
    "int main() {\n"                            //13
    "    try {\n"                               //14
    "        try {\n"                           //15
    "            defer boomB();\n"              //16
    "            throw BoomA();\n"              //17
    "        } catch (BoomA a) {\n"             //18
    "        }\n"                               //19
    "    } catch (BoomB b) {\n"                 //20
    "    }\n"                                   //21
    "    return 0;\n"                           //22
    "}\n";                                      //23

//point.n: a class with a method, so a stop freezes a method frame
//(whose only slot is the receiver `this`) over a main frame holding a
//real local p.
const char kPointSource[] =
    "class Point {\n"                       //1
    "    int x;\n"                          //2
    "    int y;\n"                          //3
    "\n"                                    //4
    "    public Point(int a, int b) {\n"    //5
    "        this.x = a;\n"                 //6
    "        this.y = b;\n"                 //7
    "\n"                                    //8
    "    }\n"                               //9
    "\n"                                    //10
    "    public int manhattan() {\n"        //11
    "        return x + y;\n"               //12
    "    }\n"                               //13
    "}\n"                                   //14
    "\n"                                    //15
    "int main() {\n"                        //16
    "    Point p = Point(2, 5);\n"      //17
    "    return p.manhattan();\n"           //18
    "}\n";                                  //19

//echo.n: parks in io.readLine, so the session stays Running until a
//stdin line arrives — then the reply proves the input reached the
//program through the machine channel.
const char kEchoSource[] =
    "import io;\n"                          //1
    "\n"                                    //2
    "int main() {\n"                        //3
    "    io.write(\"Name: \");\n"           //4
    "    string n = io.readLine();\n"       //5
    "    io.printLine(\"Hi \" + n);\n"          //6
    "    return 0;\n"                       //7
    "}\n";                                  //8

//spawn.n: main spawns the worker, then parks on the empty channel's
//recv; the worker runs into the line-6 breakpoint. On the single-carrier
//ndb this is deterministic AT the stop: the worker is the stopped
//context (held by carrier 0) and main is parked (carrier -1). The
//reverse construction (bp in main, worker parked) is not deterministic
//-- the worker may still sit in the runnable queue.
const char kSpawnSource[] =
    "import concurrent;\n"                  //1
    "import thread;\n"                      //2
    "class Worker {\n"                      //3
    "    public Channel<int> ch;\n"         //4
    "    public void run() {\n"             //5
    "        int k = 7;\n"                  //6
    "        ch.send(9);\n"                 //7
    "    }\n"                               //8
    "}\n"                                   //9
    "int main() {\n"                        //10
    "    Worker w = Worker();\n"            //11
    "    w.ch = {};\n"                      //12
    "    Thread t = thread.spawn(w.run);\n" //13
    "    int x = w.ch.recv();\n"            //14
    "    thread.join(t);\n"                 //15
    "    return x;\n"                       //16
    "}\n";                                  //17

} // namespace

class TestDebugClient : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void fullSessionRunsToTheExitCode();
    void stdinReachesReadLineWhileRunning();
    void breakpointAddedWhileStoppedHitsLater();
    void killGuaranteeOnAnInfiniteLoop();
    void loadFailureReportsErrorBeforeHello();
    void uncaughtThrowEndsWithTheErrorEvent();
    void stateGuardsAndLaunchRejection();
    void failedToLaunchWhenNdbIsMissing();
    void breakOnThrowStopsAtTheThrowSite();
    void breakOnThrowSilentDuringUnwind();
    void deleteBreakpointRemovesTheHit();
    void launchPassesLibraryDirsAsIArgs();
    void stackQueriesDoNotDuplicateFramesAndShowThis();
    void contextsListAndSelectSwitchInspection();
    void contextCommandsObeyTheWindowGuards();

private:
    //Void-on-purpose: QVERIFY/QFAIL expand to `return;`, so helpers
    //using them must not return a value -- the product lands in
    //*modPathOut.
    bool buildModule(const char* tag, const char* source,
        QString* modPathOut) const;

    QTemporaryDir m_dir;
    QString m_progNmod;
    QString m_progSource;
    QString m_spinNmod;
    QString m_throwNmod;
    QString m_deferThrowNmod;
    QString m_pointNmod;
    QString m_pointSource;
    QString m_echoNmod;
    QString m_spawnSource;
    QString m_spawnNmod;
};

void TestDebugClient::initTestCase() {
    QVERIFY(m_dir.isValid());
    m_progSource = m_dir.filePath("prog.n");
    QVERIFY(buildModule("prog", kProgSource, &m_progNmod));
    QVERIFY(buildModule("spin", kSpinSource, &m_spinNmod));
    QVERIFY(buildModule("throw", kThrowSource, &m_throwNmod));
    QVERIFY(buildModule("deferThrow", kDeferThrowSource, &m_deferThrowNmod));
    m_pointSource = m_dir.filePath("point.n");
    QVERIFY(buildModule("point", kPointSource, &m_pointNmod));
    QVERIFY(buildModule("echo", kEchoSource, &m_echoNmod));
    m_spawnSource = m_dir.filePath("spawn.n");
    QVERIFY(buildModule("spawn", kSpawnSource, &m_spawnNmod));
}

//Write the source, compile with the real ncc, store the .ncu path.
//-o is explicit: without it ncc drops the module into the process CWD.
//Uses QTest::qFail (not QVERIFY/QFAIL, which expand to a void return)
//so the bool result carries the failure back to the caller's QVERIFY.
bool TestDebugClient::buildModule(
    const char* tag, const char* source, QString* modPathOut) const {
    const QString srcPath = m_dir.filePath(QLatin1String(tag) + ".n");
    const QString modPath = m_dir.filePath(QLatin1String(tag) + ".ncu");
    {
        QFile src(srcPath);
        if (!src.open(QIODevice::WriteOnly | QIODevice::Text)
            || src.write(source) <= 0) {
            QTest::qFail(qPrintable(QStringLiteral(
                "cannot write %1").arg(srcPath)), __FILE__, __LINE__);
            return false;
        }
    }

    QProcess ncc;
    ncc.setProcessChannelMode(QProcess::MergedChannels);
    ncc.start(QString::fromUtf8(NCC_EXE),
        {QStringLiteral("build"), srcPath, QStringLiteral("-o"), modPath});
    if (!ncc.waitForFinished(kToolTimeoutMs)) {
        QTest::qFail(qPrintable(QStringLiteral(
            "ncc timed out for %1").arg(tag)), __FILE__, __LINE__);
        return false;
    }
    if (ncc.exitCode() != 0) {
        QTest::qFail(qPrintable(QStringLiteral("ncc failed for %1: %2")
            .arg(tag, QString::fromUtf8(ncc.readAll()))),
            __FILE__, __LINE__);
        return false;
    }
    if (!QFileInfo::exists(modPath)) {
        QTest::qFail(qPrintable(QStringLiteral(
            "ncc produced no %1").arg(modPath)), __FILE__, __LINE__);
        return false;
    }
    *modPathOut = modPath;
    return true;
}

void TestDebugClient::fullSessionRunsToTheExitCode() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy hello(&client, &DebugClient::helloReceived);
    QSignalSpy bound(&client, &DebugClient::breakpointBound);
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy output(&client, &DebugClient::outputReceived);
    QSignalSpy exited(&client, &DebugClient::exited);
    QSignalSpy failed(&client, &DebugClient::commandFailed);
    QSignalSpy abnormal(&client, &DebugClient::abnormallyExited);

    QVERIFY(client.launch(m_progNmod));
    QCOMPARE(client.state(), DebugClient::State::Launching);
    QVERIFY(client.addBreakpoint(m_progSource, 7));
    QVERIFY(client.run());   //deferred until hello + the bp receipt

    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    //Exactly one user-facing stop: the protocol's initial stop was
    //consumed with an automatic continue; this is the line-7 hit.
    QCOMPARE(stoppedSpy.count(), 1);
    QCOMPARE(bound.count(), 1);
    QCOMPARE(bound.first().at(0).toInt(), 1);   //bound -> id 1
    QCOMPARE(bound.first().at(3).toBool(), true);
    const QList<QVariant> stop = stoppedSpy.first();
    QCOMPARE(stop.at(0).toString(), QStringLiteral("breakpoint"));
    QCOMPARE(stop.at(1).toInt(), 1);
    QCOMPARE(stop.at(2).toString(), QStringLiteral("prog.main"));
    QCOMPARE(stop.at(4).toInt(), 7);
    QCOMPARE(stop.at(5).toInt(), 1);   //depth: 1-based
    QCOMPARE(stop.at(6).toInt(), 1);   //frameCount
    QCOMPARE(stop.at(7).toInt(), 0);   //contextId: the main context
    //Program output streamed while running to the breakpoint.
    QString joined;
    for (const QList<QVariant>& o : output)
        joined += o.at(0).toString();
    QVERIFY(joined.contains(QLatin1String("hi")));

    QSignalSpy btReady(&client, &DebugClient::backtraceReady);
    QSignalSpy frames(&client, &DebugClient::frameReceived);
    QVERIFY(client.requestBacktrace());
    QTRY_COMPARE_WITH_TIMEOUT(btReady.count(), 1, kSessionTimeoutMs);
    QCOMPARE(frames.count(), 1);   //main-only program: exactly frame 0
    QCOMPARE(frames.first().at(0).toInt(), 0);
    QCOMPARE(frames.first().at(1).toString(), QStringLiteral("prog.main"));

    QSignalSpy localsReady(&client, &DebugClient::localsReady);
    QSignalSpy locals(&client, &DebugClient::localReceived);
    QVERIFY(client.requestLocals(0));
    QTRY_COMPARE_WITH_TIMEOUT(localsReady.count(), 1, kSessionTimeoutMs);
    //Line 7 has not executed yet: total=0, i=7.
    bool sawTotal = false, sawI = false;
    for (const QList<QVariant>& l : locals) {
        if (l.at(0).toString() == QLatin1String("total")
            && l.at(1).toString() == QLatin1String("int")
            && l.at(2).toString() == QLatin1String("0"))
            sawTotal = true;
        if (l.at(0).toString() == QLatin1String("i")
            && l.at(2).toString() == QLatin1String("7"))
            sawI = true;
    }
    QVERIFY(sawTotal);
    QVERIFY(sawI);
    QCOMPARE(client.state(), DebugClient::State::Stopped);

    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(exited.count(), 1);
    QCOMPARE(exited.first().at(0).toInt(), 42);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(abnormal.count(), 0);
}

//0.7.7: sendStdin delivers one program input line over the machine
//channel. The program parks in io.readLine (session stays Running with
//no stop), the line goes in, and the program's reply comes back as
//ordinary output events. Also pins the state guard: Idle rejects.
void TestDebugClient::stdinReachesReadLineWhileRunning() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy output(&client, &DebugClient::outputReceived);
    QSignalSpy exited(&client, &DebugClient::exited);

    //No session yet: the input has nowhere to go.
    QVERIFY(!client.sendStdin(QStringLiteral("no session")));

    QVERIFY(client.launch(m_echoNmod));
    QVERIFY(client.run());
    //Running means past the auto-continued initial stop: the program
    //is parked in io.readLine now.
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Running, kSessionTimeoutMs);

    QVERIFY(client.sendStdin(QStringLiteral("Alice")));

    QString joined;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        joined.clear();
        for (const QList<QVariant>& o : output)
            joined += o.at(0).toString();
        return joined.contains(QLatin1String("Hi Alice"));
    }(), kSessionTimeoutMs);
    //The write prompt streamed too (io.write -> one output event).
    QVERIFY(joined.contains(QLatin1String("Name: ")));

    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(exited.first().at(0).toInt(), 0);
    //The read never froze the session into a user-facing stop.
    QCOMPARE(stoppedSpy.count(), 0);
}

void TestDebugClient::breakpointAddedWhileStoppedHitsLater() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy bound(&client, &DebugClient::breakpointBound);
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy exited(&client, &DebugClient::exited);
    //Pins the one-shot run gate: a stopped-window bp receipt must NOT
    //re-fire `run` (the server would answer err and this spy would see
    //it, even though the session survives).
    QSignalSpy failed(&client, &DebugClient::commandFailed);

    QVERIFY(client.launch(m_progNmod));
    QVERIFY(client.addBreakpoint(m_progSource, 7));
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);

    //Gutter click while frozen: the receipt still arrives, the line-8
    //breakpoint hits on the next resume.
    QVERIFY(client.addBreakpoint(m_progSource, 8));
    QTRY_COMPARE_WITH_TIMEOUT(bound.count(), 2, kSessionTimeoutMs);
    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 2);
    QCOMPARE(stoppedSpy.last().at(4).toInt(), 8);

    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(exited.first().at(0).toInt(), 42);
    QCOMPARE(failed.count(), 0);
}

void TestDebugClient::killGuaranteeOnAnInfiniteLoop() {
    //THE hard requirement: a run with no breakpoints must stay
    //terminable -- stop() kills, finished() converges, unconditionally.
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy exited(&client, &DebugClient::exited);

    QVERIFY(client.launch(m_spinNmod));
    QVERIFY(client.run());   //no breakpoints: run goes out after hello
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Running, kSessionTimeoutMs);
    client.stop();
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kKillTimeoutMs);
    //The spin never stopped nor exited on its own.
    QCOMPARE(stoppedSpy.count(), 0);
    QCOMPARE(exited.count(), 0);
}

void TestDebugClient::loadFailureReportsErrorBeforeHello() {
    //Module load failure: the error event PRECEDES hello (there is no
    //hello), and the session converges Ended on the error alone.
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy hello(&client, &DebugClient::helloReceived);
    QSignalSpy errorSpy(&client, &DebugClient::errorReceived);
    QSignalSpy exited(&client, &DebugClient::exited);
    QSignalSpy abnormal(&client, &DebugClient::abnormallyExited);

    QVERIFY(client.launch(m_dir.filePath("missing.ncu")));
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(errorSpy.count(), 1);
    QVERIFY(!errorSpy.first().at(0).toString().isEmpty());
    QCOMPARE(hello.count(), 0);
    QCOMPARE(exited.count(), 0);   //error is the session-end channel
    QCOMPARE(abnormal.count(), 0);
}

void TestDebugClient::uncaughtThrowEndsWithTheErrorEvent() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy hello(&client, &DebugClient::helloReceived);
    QSignalSpy errorSpy(&client, &DebugClient::errorReceived);
    QSignalSpy exited(&client, &DebugClient::exited);

    QVERIFY(client.launch(m_throwNmod));
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(hello.count(), 1);
    QCOMPARE(errorSpy.count(), 1);
    //The report survives the wire with its embedded newlines decoded:
    //"boom\n  at main (<abs path>throw.n:2)" — the thrown exception's
    //own message (v0.8.5; the old fixed text "user throw" is gone).
    const QString report = errorSpy.first().at(0).toString();
    QVERIFY(report.contains(QLatin1String("boom")));
    QVERIFY(report.contains(QLatin1Char('\n')));
    QCOMPARE(exited.count(), 0);
}

void TestDebugClient::stateGuardsAndLaunchRejection() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    //Nothing is live yet: every session command rejects from Idle.
    QVERIFY(!client.addBreakpoint(QStringLiteral("x.n"), 1));
    QVERIFY(!client.run());
    QVERIFY(!client.continueRun());
    QVERIFY(!client.stepInto());
    QVERIFY(!client.requestBacktrace());
    QVERIFY(!client.requestLocals(0));
    QVERIFY(!client.requestContexts());
    QVERIFY(!client.selectContext(0));
    QVERIFY(!client.setBreakOnThrow(true));
    QVERIFY(!client.deleteBreakpoint(1));
    client.stop();   //no-op, must not crash
    QCOMPARE(client.state(), DebugClient::State::Idle);

    QVERIFY(client.launch(m_progNmod));
    QVERIFY(!client.launch(m_progNmod));   //one session per client
    QCOMPARE(client.state(), DebugClient::State::Launching);
    client.stop();   //tidy: kill the idle-at-hello child
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kKillTimeoutMs);
}

//breakthrow on turns an uncaught throw into a frozen stop at the throw
//site (the full stack is still alive); resuming then converges the
//session through the error channel, exactly like the default-off path.
void TestDebugClient::breakOnThrowStopsAtTheThrowSite() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy errorSpy(&client, &DebugClient::errorReceived);
    QSignalSpy failed(&client, &DebugClient::commandFailed);

    QVERIFY(client.launch(m_throwNmod));
    QVERIFY(client.setBreakOnThrow(true));   //prelude window
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);
    const QList<QVariant> stop = stoppedSpy.first();
    QCOMPARE(stop.at(0).toString(), QStringLiteral("throw"));
    QCOMPARE(stop.at(4).toInt(), 2);   //the throw site line
    //The error event has not fired yet: the exception is still frozen.
    QCOMPARE(errorSpy.count(), 0);

    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(errorSpy.count(), 1);   //the (still uncaught) throw
    QCOMPARE(failed.count(), 0);
}

//v0.13.23 Task 12 (spec D-10): same breakOnThrow arming, but the run's
//second throw fires inside the unwinding search (the deferred boomB).
//The freeze stays silent through the drain window: exactly one stop for
//the whole session -- the trigger throw on the normal leg -- and the
//replacement reaches the outer catch (exit 0, no error event).
void TestDebugClient::breakOnThrowSilentDuringUnwind() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy errorSpy(&client, &DebugClient::errorReceived);
    QSignalSpy exited(&client, &DebugClient::exited);
    QSignalSpy failed(&client, &DebugClient::commandFailed);

    QVERIFY(client.launch(m_deferThrowNmod));
    QVERIFY(client.setBreakOnThrow(true));
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);
    const QList<QVariant> stop = stoppedSpy.first();
    QCOMPARE(stop.at(0).toString(), QStringLiteral("throw"));
    QCOMPARE(stop.at(4).toInt(), 17);   //the trigger throw line

    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);   //the drain-window throw is silent
    QCOMPARE(exited.first().at(0).toInt(), 0);
    QCOMPARE(errorSpy.count(), 0);     //the replacement found its handler
    QCOMPARE(failed.count(), 0);
}

//`d <id>` mid-session really removes the hit: the continued run runs to
//the exit code with no second stop. An unknown id answers err and the
//session survives.
void TestDebugClient::deleteBreakpointRemovesTheHit() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy bound(&client, &DebugClient::breakpointBound);
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy exited(&client, &DebugClient::exited);
    QSignalSpy failed(&client, &DebugClient::commandFailed);

    QVERIFY(client.launch(m_progNmod));
    QVERIFY(client.addBreakpoint(m_progSource, 7));
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);
    const int id = bound.first().at(0).toInt();
    QVERIFY(id > 0);

    QVERIFY(client.deleteBreakpoint(id));   //stopped window
    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);   //the deleted line never hits again
    QCOMPARE(exited.first().at(0).toInt(), 42);

    //A second client for the err path (the first session is over):
    //deleting an unknown id fails the command, not the session.
    DebugClient second(QString::fromUtf8(NDB_EXE));
    QSignalSpy secondFailed(&second, &DebugClient::commandFailed);
    QSignalSpy secondAbnormal(&second, &DebugClient::abnormallyExited);
    QVERIFY(second.launch(m_progNmod));
    QVERIFY(second.addBreakpoint(m_progSource, 7));
    QVERIFY(second.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        second.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QVERIFY(second.deleteBreakpoint(id + 1000));
    QTRY_COMPARE_WITH_TIMEOUT(secondFailed.count(), 1, kSessionTimeoutMs);
    QVERIFY(!secondFailed.first().at(0).toString().isEmpty());
    QCOMPARE(secondAbnormal.count(), 0);
    second.stop();
}

//The IDE stack view appends every frameReceived, so the wire contract
//is: frame events belong exclusively to bt responses. requestLocals
//issues `frame <n>` per stack-row click -- that selection command must
//stay data-silent (done only), or every click appends a phantom
//duplicate row (the 0.7.6 nide bug). And the method frame's only slot
//is the receiver, so locals must surface `this` -- otherwise the
//variables pane of every method frame is empty.
void TestDebugClient::stackQueriesDoNotDuplicateFramesAndShowThis() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy frames(&client, &DebugClient::frameReceived);
    QSignalSpy btReady(&client, &DebugClient::backtraceReady);
    QSignalSpy localsReady(&client, &DebugClient::localsReady);
    QSignalSpy locals(&client, &DebugClient::localReceived);
    QSignalSpy exited(&client, &DebugClient::exited);

    QVERIFY(client.launch(m_pointNmod));
    QVERIFY(client.addBreakpoint(m_pointSource, 12));   //manhattan body
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);
    QCOMPARE(stoppedSpy.first().at(2).toString(),
        QStringLiteral("manhattan"));

    QVERIFY(client.requestBacktrace());
    QTRY_COMPARE_WITH_TIMEOUT(btReady.count(), 1, kSessionTimeoutMs);
    QCOMPARE(frames.count(), 2);   //manhattan + main, exactly once

    //Click-equivalent: select each stack row in turn.
    QVERIFY(client.requestLocals(0));
    QTRY_COMPARE_WITH_TIMEOUT(localsReady.count(), 1, kSessionTimeoutMs);
    QCOMPARE(frames.count(), 2);   //RED before the fix: 3
    bool sawThis = false;
    for (const QList<QVariant>& l : locals) {
        if (l.at(0).toString() == QLatin1String("this")
            && l.at(1).toString() == QLatin1String("class")
            && l.at(2).toString().contains(
                QLatin1String("Point{x=2, y=5}")))
            sawThis = true;
    }
    QVERIFY(sawThis);   //RED before the fix: no local events at all

    QVERIFY(client.requestLocals(1));
    QTRY_COMPARE_WITH_TIMEOUT(localsReady.count(), 2, kSessionTimeoutMs);
    QCOMPARE(frames.count(), 2);   //RED before the fix: 4
    bool sawP = false;
    for (const QList<QVariant>& l : locals) {
        if (l.at(0).toString() == QLatin1String("p")
            && l.at(2).toString().contains(
                QLatin1String("Point{x=2, y=5}")))
            sawP = true;
    }
    QVERIFY(sawP);

    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(exited.first().at(0).toInt(), 7);
}

//Machine-protocol context queries (K5). The deterministic spawn fixture
//pins the whole surface at one stop: the contexts rows carry the parked
//main (state, carrier -1, recv line) and the stopped worker (carrier 0,
//breakpoint line); stopped and frame events pass their trailing
//contextId through; selectContext re-addresses bt/locals to the chosen
//context (a parked context's registry frames ARE inspectable); a stale
//id fails the command without failing the session.
void TestDebugClient::contextsListAndSelectSwitchInspection() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);
    QSignalSpy contextsReady(&client, &DebugClient::contextsReady);
    QSignalSpy contexts(&client, &DebugClient::contextReceived);
    QSignalSpy btReady(&client, &DebugClient::backtraceReady);
    QSignalSpy frames(&client, &DebugClient::frameReceived);
    QSignalSpy localsReady(&client, &DebugClient::localsReady);
    QSignalSpy locals(&client, &DebugClient::localReceived);
    QSignalSpy exited(&client, &DebugClient::exited);
    QSignalSpy failed(&client, &DebugClient::commandFailed);

    QVERIFY(client.launch(m_spawnNmod));
    QVERIFY(client.addBreakpoint(m_spawnSource, 6));   //run() body
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Stopped, kSessionTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 1);
    //The worker is the stopped context; main is context 0.
    const QList<QVariant> stop = stoppedSpy.first();
    QCOMPARE(stop.at(2).toString(), QStringLiteral("run"));
    QCOMPARE(stop.at(4).toInt(), 6);
    QCOMPARE(stop.at(7).toInt(), 1);

    //The frozen run lists both contexts, registry order (id ascending).
    QVERIFY(client.requestContexts());
    QTRY_COMPARE_WITH_TIMEOUT(contextsReady.count(), 1, kSessionTimeoutMs);
    QCOMPARE(contexts.count(), 2);
    const QList<QVariant> mainRow = contexts.at(0);
    const QList<QVariant> workerRow = contexts.at(1);
    QCOMPARE(mainRow.at(0).toInt(), 0);
    QCOMPARE(mainRow.at(1).toString(), QStringLiteral("parked-chan-recv"));
    QCOMPARE(mainRow.at(2).toInt(), -1);   //parked: no window holds it
    QCOMPARE(mainRow.at(3).toString(), QStringLiteral("spawn.main"));
    QVERIFY(mainRow.at(4).toString().endsWith(QLatin1String("spawn.n")));
    QCOMPARE(mainRow.at(5).toInt(), 14);   //the recv park line
    QCOMPARE(workerRow.at(0).toInt(), 1);
    QCOMPARE(workerRow.at(1).toString(), QStringLiteral("runnable"));
    QCOMPARE(workerRow.at(2).toInt(), 0);  //carrier 0 holds the stop
    QCOMPARE(workerRow.at(3).toString(), QStringLiteral("run"));
    QCOMPARE(workerRow.at(5).toInt(), 6);

    //Frames pass their contextId through (arg 4 of the signal): bt
    //addresses the stopped worker, whose stack is exactly run().
    QVERIFY(client.requestBacktrace());
    QTRY_COMPARE_WITH_TIMEOUT(btReady.count(), 1, kSessionTimeoutMs);
    QCOMPARE(frames.count(), 1);
    QCOMPARE(frames.first().at(1).toString(), QStringLiteral("run"));
    QCOMPARE(frames.first().at(4).toInt(), 1);

    //Worker locals: the method frame's only executed slot is `this`.
    QVERIFY(client.requestLocals(0));
    QTRY_COMPARE_WITH_TIMEOUT(localsReady.count(), 1, kSessionTimeoutMs);
    bool sawThis = false;
    for (const QList<QVariant>& l : locals)
        if (l.at(0).toString() == QLatin1String("this"))
            sawThis = true;
    QVERIFY(sawThis);

    //Select the parked main: bt re-addresses to main's registry frame
    //(one frame, main itself), frames now carry contextId 0, and the
    //locals are main's (w holds the Worker instance).
    QVERIFY(client.selectContext(0));
    QVERIFY(client.requestBacktrace());
    QTRY_COMPARE_WITH_TIMEOUT(btReady.count(), 2, kSessionTimeoutMs);
    QCOMPARE(frames.count(), 2);
    QCOMPARE(frames.last().at(1).toString(), QStringLiteral("spawn.main"));
    QCOMPARE(frames.last().at(4).toInt(), 0);
    QVERIFY(client.requestLocals(0));
    QTRY_COMPARE_WITH_TIMEOUT(localsReady.count(), 2, kSessionTimeoutMs);
    bool sawW = false;
    for (const QList<QVariant>& l : locals)
        if (l.at(0).toString() == QLatin1String("w"))
            sawW = true;
    QVERIFY(sawW);

    //Cross-pin: contexts and bt in the same stopped window stay on
    //their own channels (context rows never masquerade as frames).
    QVERIFY(client.requestContexts());
    QTRY_COMPARE_WITH_TIMEOUT(contextsReady.count(), 2, kSessionTimeoutMs);
    QCOMPARE(contexts.count(), 4);
    QCOMPARE(frames.count(), 2);

    //A stale id fails the command, not the session (still Stopped).
    QVERIFY(client.selectContext(99));
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, kSessionTimeoutMs);
    QCOMPARE(client.state(), DebugClient::State::Stopped);

    //Back to the worker, then the run converges through the channel:
    //the worker sends 9, main's recv returns it as the exit code.
    QVERIFY(client.selectContext(1));
    QVERIFY(client.requestBacktrace());
    QTRY_COMPARE_WITH_TIMEOUT(btReady.count(), 3, kSessionTimeoutMs);
    QCOMPARE(frames.last().at(1).toString(), QStringLiteral("run"));
    QCOMPARE(frames.last().at(4).toInt(), 1);

    QVERIFY(client.continueRun());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kSessionTimeoutMs);
    QCOMPARE(exited.first().at(0).toInt(), 9);
}

//Context queries obey the same window as bt/locals: Running rejects
//(the frozen run is the only world view, matching the server's
//RequireFrozenWindow), so a stale UI refresh cannot race a resume.
void TestDebugClient::contextCommandsObeyTheWindowGuards() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    QSignalSpy contexts(&client, &DebugClient::contextReceived);
    QSignalSpy stoppedSpy(&client, &DebugClient::stopped);

    QVERIFY(client.launch(m_spinNmod));
    QVERIFY(client.run());
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Running, kSessionTimeoutMs);
    QVERIFY(!client.requestContexts());
    QVERIFY(!client.selectContext(0));
    QCOMPARE(contexts.count(), 0);

    client.stop();
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kKillTimeoutMs);
    QCOMPARE(stoppedSpy.count(), 0);
}

void TestDebugClient::failedToLaunchWhenNdbIsMissing() {
    DebugClient client(m_dir.filePath("no-such-ndb.exe"));
    QSignalSpy failedToLaunch(&client, &DebugClient::failedToLaunch);
    QVERIFY(client.launch(m_progNmod));
    QTRY_COMPARE_WITH_TIMEOUT(
        client.state(), DebugClient::State::Ended, kToolTimeoutMs);
    QCOMPARE(failedToLaunch.count(), 1);
}

//Library dirs passed to launch reach ndb as interleaved "-I <dir>" args,
//and the module argument is still present after them.
void TestDebugClient::launchPassesLibraryDirsAsIArgs() {
    DebugClient client(QString::fromUtf8(NDB_EXE));
    const QString libDir = m_dir.filePath(QStringLiteral("libs"));
    QVERIFY(client.launch(m_progNmod, {libDir}));

    QProcess* child = client.findChild<QProcess*>();
    QVERIFY(child != nullptr);
    const QStringList args = child->arguments();
    const int iPos = args.indexOf(QStringLiteral("-I"));
    QVERIFY(iPos >= 0);
    QCOMPARE(args.value(iPos + 1), libDir);
    QVERIFY(args.contains(m_progNmod));
    client.stop();
}

QTEST_GUILESS_MAIN(TestDebugClient)
#include "test_debug_client.moc"
