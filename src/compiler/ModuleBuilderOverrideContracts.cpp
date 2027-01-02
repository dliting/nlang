/*---
    ModuleBuilderOverrideContracts.cpp — v0.14.32 `override` validation.
    A same-signature method over an inherited virtual/abstract method or an
    interface method must carry `override`; `override` without such a target
    is an error. Runs after bases are resolved and before codegen, so the
    implicit NF_Virtual it stamps drives signature dispatch.
---*/
#include "ModuleBuilder.h"
#include "ModuleBuilderChecks.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "builder/ModuleRegistry.h"
#include <set>
#include <string>
#include <vector>

namespace nlang
{

namespace {

//Slot identity without the return: params (with & marks on the type
//node) plus the own type-parameter count.
bool ParamsIdentical(const SnFunction &a, const SnFunction &b,
    const GenericInstanceRegistry &generics) {
    if (a.ContainFlags(NF_Static) != b.ContainFlags(NF_Static))
        return false;
    if (a.Params().size() != b.Params().size())
        return false;
    if (OwnTypeParamCount(generics, a) != OwnTypeParamCount(generics, b))
        return false;
    std::vector<const SnFormalParam*> pa, pb;
    for (auto &p : a.Params()) pa.push_back(&p);
    for (auto &p : b.Params()) pb.push_back(&p);
    for (size_t i = 0; i < pa.size(); ++i)
        if (!TypeExprsIdentical(generics, pa[i]->Type(), pb[i]->Type()))
            return false;
    return true;
}

bool ReturnTypesIdentical(const SnFunction &a, const SnFunction &b,
    const GenericInstanceRegistry &generics) {
    return TypeExprsIdentical(generics, a.ReturnType(), b.ReturnType());
}

bool IsConstructorOf(const SnClassDecl &cls, const SnFunction &fn) {
    return !fn.ContainFlags(NF_Static) && fn.Name() == cls.Name();
}

//One ancestor virtual/abstract method with the exact override identity.
const SnFunction *FindAncestorTarget(const SnClassDecl &cls,
    const SnFunction &own, const GenericInstanceRegistry &generics,
    std::string &ownerName) {
    std::set<const SnClassDecl*> seen;
    for (auto *pSuper = cls.SuperClass(); pSuper && !seen.count(pSuper);
        pSuper = pSuper->SuperClass()) {
        seen.insert(pSuper);
        if (pSuper->IsBuiltinClass())
            break;
        for (auto &member : pSuper->Members()) {
            if (member.Kind() != NK_Function
                || member.ContainFlags(NF_Static))
                continue;
            const auto &candidate = static_cast<const SnFunction&>(member);
            if (!(candidate.ContainFlags(NF_Virtual)
                  || candidate.ContainFlags(NF_Abstract)))
                continue;
            if (candidate.Name() == own.Name()
                && ParamsIdentical(own, candidate, generics)) {
                ownerName = pSuper->Name();
                return &candidate;
            }
        }
    }
    return nullptr;
}

const SnFunction *FindInterfaceTarget(const SnClassDecl &cls,
    const SnFunction &own, const GenericInstanceRegistry &generics,
    std::string &ownerName) {
    std::vector<const SnInterfaceDecl*> ifaces;
    CollectChainImplements(cls, ifaces);
    for (auto *pIface : ifaces)
        for (auto &member : pIface->Members()) {
            if (member.Kind() != NK_Function
                || member.ContainFlags(NF_Static))
                continue;
            const auto &candidate = static_cast<const SnFunction&>(member);
            if (candidate.Name() == own.Name()
                && ParamsIdentical(own, candidate, generics)) {
                ownerName = pIface->Name();
                return &candidate;
            }
        }
    return nullptr;
}

void LogTarget(BuildEnvironment &env, const SnFunction &target,
               const std::string &ownerName) {
    env.Log(CLL_More, target.Location(),
        "See also the declaration of \"%s.%s\".",
        ownerName.c_str(),
        FormatSignature(target.Name(), target).c_str());
}

void ReportMissingOverride(SnFunction &own, const SnFunction &target,
    const std::string &ownerName, BuildEnvironment &env) {
    env.Log(CLL_Error, own.Location(),
        "The method \"%s\" overrides \"%s.%s\"; add the "
        "'override' modifier.",
        FormatSignature(own.Name(), own).c_str(),
        ownerName.c_str(),
        FormatSignature(target.Name(), target).c_str());
    LogTarget(env, target, ownerName);
}

void ReportReturnMismatch(SnFunction &own, const SnFunction &target,
    const std::string &ownerName, BuildEnvironment &env) {
    env.Log(CLL_Error, own.Location(),
        "The method \"%s\" overrides \"%s.%s\" with a different "
        "return type. Return types are part of the declaration "
        "identity; align them or rename the method.",
        FormatSignature(own.Name(), own).c_str(),
        ownerName.c_str(),
        FormatSignature(target.Name(), target).c_str());
    LogTarget(env, target, ownerName);
}

void CheckOneMethod(SnClassDecl &cls, SnFunction &own,
    const GenericInstanceRegistry &generics, BuildEnvironment &env) {
    if (own.ContainFlags(NF_Static)) {
        if (own.ContainFlags(NF_Override))
            env.Log(CLL_Error, own.Location(),
                "The static method \"%s\" cannot be 'override': static "
                "members have no virtual slot.",
                FormatSignature(own.Name(), own).c_str());
        return;
    }
    const bool bOverride = own.ContainFlags(NF_Override);
    if (bOverride && own.ContainFlags(NF_Virtual)
        && !own.ContainFlags(NF_Abstract)) {
        env.Log(CLL_Error, own.Location(),
            "'virtual' and 'override' are redundant; an override is "
            "virtual already.");
        env.Log(CLL_More, own.Location(),
            "Remove the 'virtual' modifier from \"%s\".",
            FormatSignature(own.Name(), own).c_str());
        return;
    }
    std::string ownerName;
    const SnFunction *pTarget = FindAncestorTarget(cls, own, generics,
                                                   ownerName);
    if (!pTarget)
        pTarget = FindInterfaceTarget(cls, own, generics, ownerName);
    if (pTarget) {
        if (!ReturnTypesIdentical(own, *pTarget, generics)) {
            ReportReturnMismatch(own, *pTarget, ownerName, env);
            return;
        }
        if (!bOverride) {
            ReportMissingOverride(own, *pTarget, ownerName, env);
            return;
        }
        own.AddFlags(NF_Virtual);
        return;
    }
    if (bOverride) {
        env.Log(CLL_Error, own.Location(),
            "The method \"%s\" is marked 'override' but does not override "
            "anything. An overload with a different signature does not "
            "override.",
            FormatSignature(own.Name(), own).c_str());
    }
}

} // namespace

void CheckOverrideModifiers(SnClassDecl &cls, BuildEnvironment &env) {
    auto &generics = env.Registry().DeclaredGenerics();
    std::vector<SnFunction*> instanceMethods;
    for (auto &member : cls.Members()) {
        if (member.Kind() != NK_Function)
            continue;
        auto &fn = static_cast<SnFunction&>(member);
        if (IsConstructorOf(cls, fn)) {
            if (fn.ContainFlags(NF_Override))
                env.Log(CLL_Error, fn.Location(),
                    "The constructor \"%s\" cannot be 'override': a "
                    "constructor allocates, it does not dispatch.",
                    cls.Name().c_str());
            continue;
        }
        CheckOneMethod(cls, fn, generics, env);
        if (!fn.ContainFlags(NF_Static))
            instanceMethods.push_back(&fn);
    }
    //Same-class same-parameter family with different returns: one slot,
    //two declarations — reject the second.
    for (size_t i = 0; i < instanceMethods.size(); ++i)
        for (size_t j = i + 1; j < instanceMethods.size(); ++j) {
            auto *a = instanceMethods[i];
            auto *b = instanceMethods[j];
            if (a->Name() != b->Name()
                || !ParamsIdentical(*a, *b, generics)
                || ReturnTypesIdentical(*a, *b, generics))
                continue;
            env.Log(CLL_Error, b->Location(),
                "The method \"%s\" differs from \"%s.%s\" only in its "
                "return type; one parameter list cannot carry two returns.",
                FormatSignature(b->Name(), *b).c_str(),
                cls.Name().c_str(),
                FormatSignature(a->Name(), *a).c_str());
        }
}

} // namespace nlang
