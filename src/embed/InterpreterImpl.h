/*---
    InterpreterImpl.h — Interpreter pimpl：生命周期/装载/执行/调用
    解析与宿主函数表、I/O 转发器的持有点。
---*/
#pragma once
#include "nlang/embed/NLang.h"
#include "HostFunctionTable.h"
#include "IHostIo.h"
#include "NcuLoader.h"
#include "NcuLinker.h"
#include "VmExecutor.h"
#include "SourceCompiler.h"
#include <memory>

namespace nlang {

struct Interpreter::Impl {
    VmExecutor executor;
    HostFunctionTable hostFunctions;   //⑤宿主函数表（executor 双向接线）
    std::unique_ptr<IHostIo> ioForwarder;   //④输出转发器（装设时稳定地址）
    CompiledModule module;
    bool loaded = false;
    bool ran = false;
    bool running = false;      //再入守卫（HostFn 内再入 run/call → BadValue）
    std::vector<std::string> importDirs;

    void Load(const std::filesystem::path& artifact);
    int Run();
    //ad-hoc 源码入口（spec 2026-10-15 §3 五步）的归一实现；源形态
    //由 in 区分（字符串/文件二选一）。
    int RunAdHoc(const SourceCompiler::Input& in);
    Value Call(const char* funcName, const std::vector<Value>& args);

    //call() 目标解析：全限定键校验 → 同名候选（数量可吸收、缺席形参
    //有可用默认）→ 多候选时 kind 试探编组淘汰 → 拒绝项（out 形参）。
    //全部失败路径抛 BadValue（含零候选/歧义）。
    int ResolveCallTarget(const char* funcName,
                          const std::vector<Value>& args);

    //call() 的编组两翼：实参 → 帧单元格（字符串铸柄/null=柄 0/标量按
    //形参 kind/参考透传或物化）；返回单元格 → Value（void→Null/string
    //→拷出/参考→有根代理——登记 GC 根，故非 const）。
    std::vector<uint8_t> EncodeArgs(const CompiledFunction& f,
                                    const std::vector<Value>& args);
    Value DecodeResult(const CompiledFunction& f,
                       const uint8_t resultCell[kFrameSlotBytes]);

    //call/run 共享：NLangThrow → nlang::Exception（读实例的 message
    //字段与类名；backtrace 取 executor.Backtrace()）。Impl 的成员——
    //Exception 的友元是本类型，成员函数才能写 m_heapIdx。
    static Exception TranslateNLangThrow(VmExecutor& executor,
                                         const struct NLangThrow& t);
    //v0.17.1: run/call's shared terminal throw. A Cancelled script object
    //is mapped to nlang::Cancelled (reason from field 3); everything else
    //keeps the nlang::Exception mapping.
    [[noreturn]] static void ThrowTranslated(VmExecutor& executor,
                                             const struct NLangThrow& t);
};

//环境类失败的判别（spec §5：原生绑定族 → LoadError；集中一处维护）
bool IsEnvironmentFailure(const std::string& message);

}  // namespace nlang
