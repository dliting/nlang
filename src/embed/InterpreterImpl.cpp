/*---
    InterpreterImpl.cpp — 生命周期/装载/执行/调用解析。
---*/
#include "InterpreterImpl.h"
#include "CallMarshalling.h"
#include "Marshalling.h"
#include <nlang/runtime/Runtime.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nlang {

//--- 进程级 initialize/shutdown ------------------------------------------

static bool s_initialized = false;

void initialize() {
    if (s_initialized)
        return;
    Runtime::StaticInit();
    s_initialized = true;
    //spec §9: shutdown auto-registers via atexit — hosts need not call
    //it, but may. Registration happens once, with initialization.
    std::atexit(&shutdown);
}

void shutdown() {
    if (!s_initialized)
        return;
    Runtime::StaticFini();
    s_initialized = false;
}

//--- Interpreter 公共面 ---------------------------------------------------

namespace {

//④输出转发器：out/err 两通道分离（IHostIo::OnError 覆写）。输入侧不
//覆写——基类默认即 NoChannel（装了 handler 的输入语义：首读抛
//IOException，executor 侧锁存 HasMore false）。回调不得抛（IHostIo
//契约：执行线程上逃逸会打进 executor）——抛出被吞并后该批字节回退
//真实通道，不静默消失；回退＝整批重发——回调半写后抛出时宿主可能
//已见部分字节。空 fn 通道同样回退真实通道：「空＝该通道不重定向」
//的公共注释语义＝保持默认 stdio 行为（质量审查 I-1）。
class HostIoForwarder final : public IHostIo {
public:
    HostIoForwarder(WriteFn out, WriteFn err)
        : m_out(std::move(out)), m_err(std::move(err)) {}

    void OnOutput(std::string_view text) override {
        if (!Dispatch(m_out, text))
            WriteRealChannel(stdout, text);
    }
    void OnError(std::string_view text) override {
        if (!Dispatch(m_err, text))
            WriteRealChannel(stderr, text);
    }

private:
    //true＝已交付宿主；false＝空 fn 或回调抛出，调用方回退真实通道。
    static bool Dispatch(const WriteFn& fn, std::string_view text) {
        if (!fn)
            return false;
        try {
            fn(std::string(text).c_str());
            return true;
        } catch (...) {
            return false;   //不得抛契约——吞并，字节回退真实通道
        }
    }
    static void WriteRealChannel(std::FILE* stream, std::string_view text) {
        std::fwrite(text.data(), 1, text.size(), stream);
        //逐写冲刷（质量审查 I-1）：对齐无 host 默认路径的 fwrite＋fflush
        //（VmExecutorNativeHost.cpp:118-119）——重定向的全缓冲 stdout 下，
        //不冲刷则字节迟至进程退出才可见（io_native.cpp 的 prompt 保证）。
        std::fflush(stream);
    }

    WriteFn m_out;
    WriteFn m_err;
};

}   // namespace

Interpreter::Interpreter() : m_upImpl(std::make_unique<Impl>()) {
    initialize();
    //⑤双向接线：表用 executor 编组/抛异常，executor 的 CallNative
    //先问表（宿主注册优先于 DLL native）。
    m_upImpl->hostFunctions.AttachExecutor(&m_upImpl->executor);
    m_upImpl->executor.SetHostFunctions(&m_upImpl->hostFunctions);
}
Interpreter::~Interpreter() = default;

void Interpreter::load(const std::filesystem::path& artifact) {
    m_upImpl->Load(artifact);
}
void Interpreter::addImportDir(const std::filesystem::path& d) {
    if (m_upImpl->loaded)
        throw BadValue(
            "addImportDir must be called before load() (closures "
            "resolve at load time)");
    m_upImpl->importDirs.push_back(d.string());
}
int Interpreter::run() { return m_upImpl->Run(); }
int Interpreter::runSource(const std::string& utf8Source) {
    SourceCompiler::Input in;
    in.utf8Source = utf8Source;
    in.moduleName = "script";   //D3：合成名可读（诊断 script.n:1:9）
    return m_upImpl->RunAdHoc(in);
}
int Interpreter::runFile(const std::filesystem::path& script) {
    SourceCompiler::Input in;
    in.scriptFile = script;
    in.moduleName = script.stem().string();
    return m_upImpl->RunAdHoc(in);
}
Value Interpreter::call(const char* funcName,
                        const std::vector<Value>& args) {
    return m_upImpl->Call(funcName, args);
}
void Interpreter::registerHostFunction(const char* ns, const char* name,
                                       HostFn fn) {
    //任意时序：表在适配层，不随装载/初始化清空
    m_upImpl->hostFunctions.Register(std::string(ns) + "." + name,
                                      std::move(fn));
}
void Interpreter::setOutputHandler(WriteFn out, WriteFn err) {
    //④输出重定向：两回调皆空＝卸装（回到真实 stdio）；否则装分离通道
    //转发器。转发器由 Impl 持有（SetHostIo 存裸指针，地址须稳定）。
    if (!out && !err) {
        m_upImpl->ioForwarder.reset();
        m_upImpl->executor.SetHostIo(nullptr);
        return;
    }
    m_upImpl->ioForwarder =
        std::make_unique<HostIoForwarder>(std::move(out), std::move(err));
    m_upImpl->executor.SetHostIo(m_upImpl->ioForwarder.get());
}
//builder 语义（spec §6）：宿主侧暂存元素，每次 call 跨越物化为全新
//堆实例（无缓存）；builder 不入 GC 根表。
Value Interpreter::newList() {
    return detail::RefFactory::MakeBuilder(m_upImpl->executor,
                                           Value::Kind::List);
}
Value Interpreter::newDict() {
    return detail::RefFactory::MakeBuilder(m_upImpl->executor,
                                           Value::Kind::Dict);
}

//--- NLangThrow 翻译 ------------------------------------------------------

bool IsEnvironmentFailure(const std::string& m) {
    //Substring (not prefix) match: the native-binding family spans two
    //throw sites with different message framing — the loader's
    //"cannot find/failed to load native module" and the executor's
    //NLang-VM-prefixed "native function not registered" — so a prefix test
    //would miss the executor's message. The phrases are distinctive
    //enough that a mid-string hit is unambiguous.
    static const char* kMarkers[] = {
        "cannot find native module '",
        "failed to load native module '",
        "native module '",
        "native function not registered: ",
    };
    for (const char* p : kMarkers)
        if (m.find(p) != std::string::npos)
            return true;
    return false;
}

//Exception family layout (Exception ctor intrinsic): slot[0]=class idx,
//field 0 (cell 1)=message handle. Reads go through the field bridge; a
//non-instance payload degrades to the carrier text instead of failing
//the translation (the host still learns an exception happened).
Exception Interpreter::Impl::TranslateNLangThrow(
        VmExecutor& executor, const struct NLangThrow& t) {
    std::string message = t.what();
    std::string exceptionClass = "Exception";
    if (t.heapIdx > 0) {
        try {
            exceptionClass = executor.HostClassName(t.heapIdx);
            uint8_t msgCell[8] = {};
            executor.HostFieldCellGet(t.heapIdx, 0, msgCell);
            int32_t msgHandle = 0;
            std::memcpy(&msgHandle, msgCell, sizeof(msgHandle));
            if (msgHandle != 0)
                message = executor.StrValCopy(msgHandle);
        } catch (const std::runtime_error&) {
            //degrade: keep the carrier text
        }
    }
    Exception ex(std::move(message), executor.Backtrace(),
                 std::move(exceptionClass));
    ex.m_heapIdx = t.heapIdx;   //friend: rethrowable identity
    return ex;
}

void Interpreter::Impl::ThrowTranslated(VmExecutor& executor,
                                        const struct NLangThrow& t) {
    Exception ex = TranslateNLangThrow(executor, t);
    auto readListStrings = [&](int fieldIdx) {
        std::vector<std::string> out;
        try {
            uint8_t cell[8] = {};
            executor.HostFieldCellGet(t.heapIdx, fieldIdx, cell);
            int32_t listIdx = 0;
            std::memcpy(&listIdx, cell, sizeof(listIdx));
            if (listIdx > 0) {
                const uint32_t count = executor.HostListSize(listIdx);
                for (uint32_t i = 0; i < count; ++i)
                    out.push_back(executor.StrValCopy(
                        executor.HostListGet(listIdx, i)));
            }
        } catch (const std::runtime_error&) {
        }
        return out;
    };
    if (ex.exceptionClass() == "Cancelled" && t.heapIdx > 0) {
        std::string reason;
        try {
            uint8_t cell[8] = {};
            executor.HostFieldCellGet(t.heapIdx, 5, cell);   //reason
            int32_t handle = 0;
            std::memcpy(&handle, cell, sizeof(handle));
            if (handle != 0)
                reason = executor.StrValCopy(handle);
        } catch (const std::runtime_error&) {
        }
        Cancelled cancelled(ex.message(), ex.backtrace(), std::move(reason));
        cancelled.m_async = readListStrings(4);   //asyncBacktrace
        throw cancelled;
    }
    if (ex.exceptionClass() == "ExceptionGroup" && t.heapIdx > 0) {
        std::vector<std::string> inner;
        try {
            uint8_t cell[8] = {};
            executor.HostFieldCellGet(t.heapIdx, 5, cell);   //exceptions
            int32_t listIdx = 0;
            std::memcpy(&listIdx, cell, sizeof(listIdx));
            if (listIdx > 0) {
                const uint32_t count = executor.HostListSize(listIdx);
                for (uint32_t i = 0; i < count; ++i) {
                    const int32_t child = executor.HostListGet(listIdx, i);
                    std::string line = "Exception";
                    try {
                        line = executor.HostClassName(child);
                        uint8_t mcell[8] = {};
                        executor.HostFieldCellGet(child, 0, mcell);
                        int32_t mh = 0;
                        std::memcpy(&mh, mcell, sizeof(mh));
                        if (mh != 0)
                            line += ": " + executor.StrValCopy(mh);
                    } catch (const std::runtime_error&) {
                    }
                    inner.push_back(std::move(line));
                }
            }
        } catch (const std::runtime_error&) {
        }
        ExceptionGroup group(ex.message(), ex.backtrace(), std::move(inner));
        group.m_heapIdx = t.heapIdx;
        group.m_async = readListStrings(4);
        throw group;
    }
    ex.m_async = readListStrings(4);
    throw ex;
}

//--- Impl ------------------------------------------------------------------

//Re-entry guard as RAII: every exit path from run()/call() — including
//the BadValue throws from the resolver/marshaller, which inherit
//logic_error and therefore bypass the runtime_error/NLangThrow catch
//chains — must reset `running`. The pre-RAII version left the flag set
//after a failed call() and every later call on the same Interpreter
//failed with a bogus "re-entering" BadValue.
namespace {
class RunningGuard {
public:
    explicit RunningGuard(bool& flag) : m_flag(flag) { m_flag = true; }
    ~RunningGuard() { m_flag = false; }
private:
    bool& m_flag;
};
}   // namespace

//ad-hoc 源码入口（spec 2026-10-15 §3 五步）。编译失败不消耗唯一
//来源（loaded 仍 false，同 Load 失败路径）；装载成功后无论执行成
//败，来源已定。
int Interpreter::Impl::RunAdHoc(const SourceCompiler::Input& in) {
    if (loaded)
        throw BadValue(
            "the program source may be defined once per Interpreter "
            "(load()/runSource()/runFile())");

    //生效搜索表＝宿主 addImportDir 列表＋（仅文件形态）脚本所在
    //目录；absolute＋lexically_normal——诊断与装载解析不随 CWD 漂
    //移（spec §3）。无 NLANG_PATH/exe 目录/cwd 默认（spec §4）。
    std::vector<std::string> searchDirs = importDirs;
    if (!in.scriptFile.empty()) {
        const std::filesystem::path scriptDir =
            std::filesystem::absolute(in.scriptFile)
                .lexically_normal().parent_path();
        //重试卫生（质量审查 M-2）：装载失败后 importDirs 已并入脚本
        //目录——再走文件形态时避免重复累计。
        if (std::find(searchDirs.begin(), searchDirs.end(),
                scriptDir.string()) == searchDirs.end())
            searchDirs.push_back(scriptDir.string());
    }

    //步骤 1-2：落源＋编译（临时目录 RAII；异常路径同样删除）。
    SourceCompiler compiler;
    const SourceCompiler::Output out = compiler.Compile(in, searchDirs);

    //步骤 3：装载。装载前把生效搜索表并入 importDirs（内部直推
    //成员——loaded 仍 false，不触发公共 addImportDir 的迟到检查；
    //与宿主已加目录重复无害）——编译/装载同一张表，杜绝「编译期
    //命中脚本旁库、装载期解析到别处」的静默分叉。
    importDirs = searchDirs;
    Load(out.artifact);
    //装载后模块已在内存，临时目录自此不再被引用（RAII 删除）。

    //步骤 4（接线 native）在 Load 内：searchDirs 逐项
    //executor.AddNativeSearchDir（v1 load() 路径同修，spec D6）。
    //步骤 5：执行——RunningGuard/NLangThrow 翻译/退出码解码复用。
    return Run();
}

void Interpreter::Impl::Load(const std::filesystem::path& artifact) {
    if (loaded)
        throw BadValue("load() may be called once per Interpreter");
    NcuLoader::Options opts;
    opts.searchDirs = importDirs;
    opts.searchDirs.push_back(artifact.parent_path().string());
    //Native 解析接线（spec 2026-10-15 D6）：VmExecutor 的 native 解
    //析默认只搜 exe 目录——不接线则标准库放任意 addImportDir 目录
    //时首个 native 调用报 cannot find native module；v1 测试此前能
    //跑纯靠 DLL 恰被拷到测试 exe 旁的布局巧合。与装载搜索表同源
    //（ONE-list，对齐工具 ScriptRunner.h:242-243）。Load 失败重试会使
    //executor 搜索表重复累计——无害（exe 目录居首、仅多余 stat），接受。
    for (const auto& dir : opts.searchDirs)
        executor.AddNativeSearchDir(dir);
    try {
        const NcuLoader::Result loaded =
            NcuLoader::LoadClosure(artifact.string(), opts);
        for (const auto& cacheDir : loaded.nativeCacheDirs)
            executor.AddNativeSearchDir(cacheDir);
        module = NcuLinker::Link(loaded.units, loaded.entryKey);
    } catch (const std::runtime_error& e) {
        //装载器契约：全部失败抛 runtime_error（NcuLoader.h:37-39）
        throw LoadError(e.what());
    }
    if (module.entryPoint < 0)
        throw LoadError("module has no entry point (no main)");
    executor.InitializeForRun(module);
    loaded = true;
}

int Interpreter::Impl::Run() {
    if (!loaded)
        throw BadValue("run() before load()");
    if (ran)
        throw BadValue("run() may be called once per Interpreter");
    if (running)
        throw BadValue("re-entering the interpreter is not supported");
    RunningGuard guard(running);
    int exitCode = 0;
    try {
        //K1 Slice 10: run through the scheduler carrier (NOT the
        //CallFunctionByIdx nested window — suspensions would all reject).
        //InitializeForRun already ran at load(); ExecuteLoadedEntry does
        //not re-initialize, so host-held values and GC roots created
        //between load() and run() survive. A main that parks with
        //nothing left to run surfaces as the catchable deadlock error.
        uint8_t resultCell[kFrameSlotBytes] = {};
        executor.ExecuteLoadedEntry(
            static_cast<uint16_t>(module.entryPoint), resultCell);
        std::memcpy(&exitCode, resultCell, sizeof(exitCode));
    } catch (const NLangThrow& t) {
        ThrowTranslated(executor, t);
    } catch (std::runtime_error& e) {
        if (IsEnvironmentFailure(e.what()))
            throw LoadError(e.what());
        throw;
    }
    ran = true;
    return exitCode;
}

Value Interpreter::Impl::Call(const char* funcName,
                              const std::vector<Value>& args) {
    if (!loaded)
        throw BadValue("call() before load()");
    if (running)
        throw BadValue("re-entering the interpreter is not supported");
    RunningGuard guard(running);
    try {
        const int target = ResolveCallTarget(funcName, args);
        const CompiledFunction& f =
            module.functions[static_cast<size_t>(target)];
        std::vector<uint8_t> cells = EncodeArgs(f, args);
        uint8_t resultCell[kFrameSlotBytes] = {};
        executor.CallFunctionByIdx(static_cast<uint16_t>(target),
                                   cells.data(),
                                   static_cast<uint32_t>(args.size()),
                                   resultCell);
        return DecodeResult(f, resultCell);
    } catch (const NLangThrow& t) {
        ThrowTranslated(executor, t);
    } catch (std::runtime_error& e) {
        if (IsEnvironmentFailure(e.what()))
            throw LoadError(e.what());
        throw;
    }
}

//缺席形参（超出实参个数的形参）须全部有可常量重建的默认值。
//RTK_Void＝无默认；RTK_Unfoldable＝有默认表达式但超出 ExprDesc 子集；
//RTK_Expr＝v2.3 表达式默认值（形参引用/产模块调用，须 VM 求值）——
//嵌入入口按位置传参，无法求值表达式默认，三者一律前置拒绝（spec §13
//定为 BadValue），不放行到防御性 runtime_error。
namespace {
bool MissingParamsHaveUsableDefaults(const CompiledFunction& f,
                                     size_t argc) {
    for (uint32_t i = static_cast<uint32_t>(argc); i < f.paramCount; ++i) {
        if (i >= f.defaultValues.size())
            return false;
        const uint16_t tag = f.defaultValues[i].tag;
        if (tag == RTK_Void || tag == RTK_Unfoldable || tag == RTK_Expr)
            return false;
    }
    return true;
}
}   // namespace

//键规则即防线：模块链接后的自由函数键是「TU 词干.名」，类方法不走
//本入口（宿主方法调用属未来增量），故不另查 classes[].methodIndices。
//intrinsics 无独立可调体（CallFunctionByIdx 亦拒之），扫描时跳过。
int Interpreter::Impl::ResolveCallTarget(const char* funcName,
                                         const std::vector<Value>& args) {
    if (!std::strchr(funcName, '.'))
        throw BadValue(std::string(funcName) +
            ": call() keys are package-qualified (unit-stem.name)");
    std::vector<int> candidates;
    for (size_t i = 0; i < module.functions.size(); ++i) {
        const CompiledFunction& f = module.functions[i];
        if (f.name != funcName || f.intrinsicId != INTR_None)
            continue;
        if (args.size() <= f.paramCount
                && MissingParamsHaveUsableDefaults(f, args.size()))
            candidates.push_back(static_cast<int>(i));
    }
    if (candidates.empty())
        throw BadValue(std::string("no overload of ") + funcName
            + " accepts " + std::to_string(args.size()) + " argument(s)");
    if (candidates.size() > 1) {
        //多候选淘汰：试探编组（EncodeScalarCell 的 kind/值域检查抛
        //BadValue 者出局）；淘汰后仍多则歧义。
        std::vector<int> survivors;
        for (int idx : candidates) {
            try {
                EncodeArgs(module.functions[static_cast<size_t>(idx)],
                           args);
                survivors.push_back(idx);
            } catch (const BadValue&) {
            }
        }
        candidates = std::move(survivors);
        if (candidates.empty())
            throw BadValue(std::string("no overload of ") + funcName
                + " accepts these argument kinds");
        if (candidates.size() > 1)
            throw BadValue(std::string("ambiguous call to ") + funcName);
    }
    const CompiledFunction& f =
        module.functions[static_cast<size_t>(candidates.front())];
    for (const ParamTypeDesc& p : f.paramTypeDescs)
        if (p.flags & PTDF_Ref)
            throw BadValue(std::string(funcName)
                + " has reference parameters; the Value model"
                " cannot carry them");
    return candidates.front();
}

//实参编组：委托共享单元编组（与宿主函数直派同一声明驱动规则；
//完整 TypeDesc 供 builder 物化的元素校验与容器错配检查）。
std::vector<uint8_t> Interpreter::Impl::EncodeArgs(
        const CompiledFunction& f, const std::vector<Value>& args) {
    std::vector<uint8_t> cells(args.size() * kFrameSlotBytes, 0);
    for (size_t i = 0; i < args.size(); ++i)
        embed::ValueIntoCell(executor, args[i], embed::DeclaredParamKind(f, i),
                             cells.data() + i * kFrameSlotBytes,
                             embed::DeclaredParamType(f, i));
    return cells;
}

//结果解码：void→Null、string→宿主拷贝（值语义）、参考→有根代理。
Value Interpreter::Impl::DecodeResult(
        const CompiledFunction& f,
        const uint8_t resultCell[kFrameSlotBytes]) {
    if (f.returnTypeKind == RTK_Void)
        return Value();
    return embed::ValueFromCell(executor, f.returnTypeKind, resultCell);
}

//--- 一次性便捷层（spec 2026-10-15 D4）----------------------------------

int runScript(const std::string& utf8Source, const ScriptOptions& opts) {
    Interpreter itp;
    for (const auto& d : opts.importDirs)
        itp.addImportDir(d);
    if (opts.out || opts.err)
        itp.setOutputHandler(opts.out, opts.err);
    return itp.runSource(utf8Source);
}

int runScriptFile(const std::filesystem::path& script,
                  const ScriptOptions& opts) {
    Interpreter itp;
    for (const auto& d : opts.importDirs)
        itp.addImportDir(d);
    if (opts.out || opts.err)
        itp.setOutputHandler(opts.out, opts.err);
    return itp.runFile(script);
}

}  // namespace nlang
