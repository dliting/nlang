/*---
    TypeArgInference.h — 调用点类型实参推断（0.13.1a Task 2）：把模板行
    静态成员的形参签名与一次调用的实参已解析类型对齐，为每个类型参数
    占位符绑定一个实参类型字段，供创建（GetDeclaredGenericClassDecl）
    直接消费。Task 5补齐推断臂：数组、嵌套实例化、返回位（从赋值目标
    发布的期望类型），并携带具名诊断所需的冲突/未绑定细节。
---*/
#pragma once
#include <functional>
#include <string>
#include <vector>
#include <stddef.h> //size_t: MSVC pulls it in via windows.h; GCC does not.

namespace nlang
{

class GenericInstanceRegistry;
class SnExpression;
class SnField;
class SnFunction;

//v0.13.20 Task 4: the spelled-seed applicability check. A call that
//SPELLS a type argument (pick<float>(0.5)) fixes that parameter; a
//formal whose actual type disagrees with the spelled seed accepts the
//seed when the ordinary call-surface conversion admits the actual
//(the constant-fit literal 0.5 binds float exactly like the plain
//non-generic surface does — C# explicit-type-argument semantics: no
//inference on the spelled ordinal, ordinary applicability instead).
//A non-fitting actual keeps the exact-match conflict. The predicate
//is the resolver's per-argument distance check; inference (no
//spelling) never consults it.
using SpelledSeedFits =
    std::function<bool(SnExpression& caller, const SnField& seed)>;

//The outcome of one candidate's unification: Bound fills bindings;
//Unbound means a type parameter got no actual from this call (the
//call site names the parameter and points at the fix); Mismatched
//means shapes conflicted (the ordinary binding path's per-argument
//notes are the precise report — unless two formals disagreed on one
//placeholder, which is the named conflict case below). ArityMismatch
//(v0.13.14 T6) declines before unification: the call spelled more or
//fewer explicit type arguments than the template declares
//(spelledTypeArgCount carries the spelled side).
enum class TypeArgInferenceResult
{
	Bound,
	Unbound,
	Mismatched,
	ArityMismatch,
};

//Named-diagnostic detail for a Mismatched outcome where two formals
//bound the SAME placeholder to DIFFERENT actuals (max(3, 7.0)) —
//exact-match unification, no implicit numeric promotion. Shape
//mismatches (List<T> formal vs int actual) leave this empty: the
//ordinary per-argument notes are the report there.
struct TypeArgConflict
{
	size_t ordinal = 0;
	const SnField* pFirst = nullptr;   //the earlier formal's binding
	const SnField* pSecond = nullptr;  //the actual that refused it
};

//One candidate's full unification outcome for the sweep and its
//diagnostics. bindings is indexed by placeholder ordinal (nullptr =
//unbound; drives the unbound diagnostic); bReturnOnlyUnbound marks an
//unbound ordinal whose only tree mention is the return type (drives
//the return-position hint); bMentionedInDeferredFormal (v0.13.14 T6,
//D7 stage 1) marks an unbound ordinal a skipped deferred argument's
//formal mentions — the deferred-binding shape: the formal does mention
//the parameter, so the return-position hint would misdirect; the
//diagnosis names the function and the parameter instead. Fields are
//the registry's own entries, ready for GetDeclaredGenericClassDecl.
struct TypeArgInferenceOutcome
{
	TypeArgInferenceResult result = TypeArgInferenceResult::Mismatched;
	std::vector<SnField*> bindings;
	TypeArgConflict conflict;
	bool bReturnOnlyUnbound = false;
	bool bMentionedInDeferredFormal = false;
	//v0.13.14 (T6): the spelled side of an ArityMismatch (the declared
	//side is the template's own type-parameter count).
	size_t spelledTypeArgCount = 0;
};

//The template's type-parameter count: a free function names its own
//parameters on the declaration; a template-row member inherits the
//owning class's. Zero = nothing to infer. v0.13.14 (T6): public for
//the candidate sweep's explicit-spelling arity check.
size_t TemplateTypeParamArity(const SnFunction& tmplMember);

//v0.13.20 Task 3: the template ROW a call-site generic binding keys
//on — the declaration whose parameters the binding table indexes.
//A generic free function is its own row; a generic method's instance
//CLONE answers the row that interned its placeholders
//(RecordOwnerOfMember — the clone carries no typeParamNames of its
//own, so TemplateTypeParamArity on it would read the owner class's).
//The unification surface stays the CANDIDATE the caller addressed
//nevertheless (the mainstream substituted-member model: the clone's
//owner-class leaves are baked concrete, so its signature only
//mentions method-own placeholders and the row's name vector sizes the
//same ordinal table). Nullptr = not a generic call shape.
SnFunction* TemplateRowOfCallCandidate(
    const GenericInstanceRegistry& generics, SnFunction& candidate);

//v0.13.20 Task 5: does this placeholder's ordinal read route to the
//frame's method-own cell (bit 7)? True when the template that interned
//the placeholder is a FUNCTION (a method's own table or a generic free
//function's — the re-routed owner-less form); owner class/interface
//tables stay on the first cell. The four runtime-ordinal encode
//channels key on this one test.
bool PlaceholderRidesOwnSlot(const GenericInstanceRegistry& generics,
    const SnField& type);

//The type parameter's declared name at an ordinal ("T" when the
//declaration spelled none) — the row's own naming surface, shared by
//the invoke's generic-failure diagnostics (the conflict and unbound
//wordings).
std::string ParamDisplayName(const SnFunction& failed, size_t ordinal);

//Unify one template-row member's formal signature against the call's
//actual types. Every type-parameter placeholder in the signature binds
//to the actual type field at its position — a direct leaf formal binds
//the whole actual, an array/array or instantiation/instantiation formal
//recurses position-wise. v0.13.14 (T6, D7) stage 1: a deferred actual
//(bare brace list, lambda — the IsDeferredInvokeActual roster) has no
//type until the chosen formal publishes one, so its slot SKIPS the
//unification while every other actual keeps its positional alignment;
//the placeholder it would bind must come from the non-deferred actuals
//(stage 2 substitutes the bound argument into the deferred formal).
//Placeholders still unbound after the formals unify against
//pExpectedType (the assign-published expected type; null when the call
//has none) through the return-type tree. outcome.bindings on Bound is
//indexed by placeholder ordinal and sized to the template's
//type-parameter count. v0.13.14 (T6): pExplicitTypeArgs pre-fills the
//bindings with the call's SPELLED type arguments before formal
//unification — UnifyFormalLeaf's exact-match check then validates the
//actuals against the seed (a disagreement is the existing named
//conflict), a seeded ordinal can never be unbound, and the
//return-position scratch-copy discipline keeps a conflicting expected
//type from overwriting the seed. Null / empty = inference from actuals
//only (the default). v0.13.20 Task 3: pAritySource splits the two
//surfaces of a generic-method call — tmplMember is the UNIFICATION
//surface (the instance clone the caller addressed: its signature
//carries only method-own placeholders, so the ordinal table stays
//single-space), pAritySource the ARITY/names source (the template
//row via TemplateRowOfCallCandidate; the clone's own arity read would
//fall to the owner class's count). Null = tmplMember's own arity (the
//free-function and template-row-static-call shapes, where the two
//surfaces coincide). v0.13.20 Task 4: pSpelledSeedFits admits a
//disagreeing actual into a SPELLED seed through the ordinary
//call-surface conversion (see SpelledSeedFits); null = the exact-
//match rule governs every disagreement.
TypeArgInferenceOutcome InferTypeArgsForCall(
    const GenericInstanceRegistry& generics, const SnFunction& tmplMember,
    const std::vector<SnExpression*>& actuals,
    const SnField* pExpectedType = nullptr,
    const std::vector<SnField*>* pExplicitTypeArgs = nullptr,
    const SnFunction* pAritySource = nullptr,
    const SpelledSeedFits* pSpelledSeedFits = nullptr);

} //namespace nlang
