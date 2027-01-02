#include "CastInfo.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "SnExpressions.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

TypeCastKind TypeCastInfo::s_CastTable[NK_DT_COUNT][NK_DT_COUNT];

//0.7.5: one derivation rule per scalar pair replaces the hand-written
//matrix — the source of truth is the registry's category+rank.
static TypeCastKind DeriveScalarCast(const ScalarPrimInfo &src,
                                     const ScalarPrimInfo &dst)
{
	if (src.kind == dst.kind)
		return TCK_Same;
	//bool is isolated: no implicit or explicit scalar conversion in
	//either direction (comparisons produce bool; nothing consumes it
	//numerically). `b as bool`-style identities are Same above.
	if (src.category == PC_Bool || dst.category == PC_Bool)
		return TCK_None;
	//char: implicit target is string only (the anchor row in StaticInit);
	//char ↔ numeric is explicit both ways (`c as int` = code point,
	//`n as char` validates the scalar value at run time).
	if (src.category == PC_Char || dst.category == PC_Char)
		return TCK_Explicit;
	//integer → float of any width: implicit (Java/C# convention, the
	//lossy pairs warn — the value-range warnings land with the integer
	//family); float → integer: explicit.
	if (PrimCategoryIsNumeric(src.category)
		&& PrimCategoryIsNumeric(dst.category))
	{
		bool srcInt = src.category != PC_Float;
		bool dstInt = dst.category != PC_Float;
		if (srcInt && !dstInt) return TCK_Auto;              // int → f32/f64
		if (!srcInt && dstInt) return TCK_Explicit;          // f32/f64 → int
		if (PrimDomainContained(src.category, src.rank,
			dst.category, dst.rank))
			return TCK_Auto;                                  // widening
		return TCK_Explicit;                                  // narrowing / sign-change
	}
	return TCK_None;
}

//The →string column and the string row: every scalar coerces to string
//(Auto — the runtime rendering family); string converts to nothing
//(None) — spec §2.2 lists string→number as an explicit `as` conversion,
//but 0.7.5 ships it as the toInt/toLong/toDouble/toFloat/toBool METHODS
//only, so `s as int` stays a compile error this release (marked spec
//deviation, the known-limitations page records it).
static void InitStringColumn(
	TypeCastKind (&table)[NK_DT_COUNT][NK_DT_COUNT])
{
	table[NK_Int32][NK_String]  = TCK_Auto;
	table[NK_Float][NK_String]  = TCK_Auto;
	table[NK_Byte][NK_String]   = TCK_Auto;
	table[NK_UByte][NK_String]  = TCK_Auto;
	table[NK_Short][NK_String]  = TCK_Auto;
	table[NK_UShort][NK_String] = TCK_Auto;
	table[NK_UInt32][NK_String] = TCK_Auto;
	table[NK_Long][NK_String]   = TCK_Auto;
	table[NK_ULong][NK_String]  = TCK_Auto;
	table[NK_Double][NK_String] = TCK_Auto;
	//bool → string renders "true"/"false".
	table[NK_Bool][NK_String]   = TCK_Auto;
	//char → string: Auto (encodes one UTF-8 code point, 1–4 bytes).
	table[NK_Char][NK_String]   = TCK_Auto;
	table[NK_String][NK_Int32]  = TCK_None;
	table[NK_String][NK_Float]  = TCK_None;
	table[NK_String][NK_String] = TCK_Same;
}

void TypeCastInfo::StaticInit()
{
	//Rule-derived primitive matrix (spec §2.2). Row/col range covers all
	//data-type kinds; non-scalar cells stay TCK_None (their verdicts are
	//computed by CalcCastKind's special paths, never this table).
	for (size_t i = 0; i < NK_DT_COUNT; ++i)
		for (size_t j = 0; j < NK_DT_COUNT; ++j)
			s_CastTable[i][j] = TCK_None;

	for (size_t i = 0; i < kScalarPrimCount; ++i)
	{
		const auto &src = kScalarPrims[i];
		for (size_t j = 0; j < kScalarPrimCount; ++j)
		{
			const auto &dst = kScalarPrims[j];
			s_CastTable[src.kind][dst.kind] =
				DeriveScalarCast(src, dst);
		}
	}
	InitStringColumn(s_CastTable);
	//void row/col (Phase 13 comment preserved): all None except Same.
	s_CastTable[NK_Void][NK_Void]     = TCK_Same;
	//type row/col: Same on the diagonal only (already None elsewhere).
	s_CastTable[NK_Type][NK_Type]     = TCK_Same;
#ifndef NDEBUG
	for (size_t i = 0; i < NK_DT_COUNT; ++i)
		for (size_t j = 0; j < NK_DT_COUNT; ++j)
		{
			NLANG_ASSERT(s_CastTable[i][j] != 0 &&
				"The cast table is not initialized properly");
		}
#endif
}

//v0.13.15 Task 11: does the resolved target's argument tree still
//carry a type parameter? The runtime checks are concrete-only this
//version — an open leaf has no leaf identity to compare (the record
//would have to bind at its own instantiation, a future shape), so
//such targets keep the generic not-allowed reject. Walks the tree
//through nested generic instantiations, class and interface rows
//alike (the interface arm joined at v0.13.16 Task 7).
static bool TypeTreeHasTypeParam(const SnField* pNode)
{
	if (!pNode)
		return false;
	if (pNode->Kind() == NK_ClassDecl)
	{
		const auto* pClass = static_cast<const SnClassDecl*>(pNode);
		if (pClass->IsTypeParamPlaceholder())
			return true;
		if (pClass->IsGenericInstantiation())
			for (const SnField* pArg : pClass->GenericTypeArgs())
				if (TypeTreeHasTypeParam(pArg))
					return true;
	}
	if (pNode->Kind() == NK_InterfaceDecl)
	{
		const auto* pFace = static_cast<const SnInterfaceDecl*>(pNode);
		if (pFace->IsGenericInstantiation())
			for (const SnField* pArg : pFace->GenericTypeArgs())
				if (TypeTreeHasTypeParam(pArg))
					return true;
	}
	return false;
}

void TypeCastInfo::CalcCastKind()
{
	if (!m_pSource || !m_pTarget)
	{
		m_Kind = TCK_None;
		return;
	}
	auto srcKind = m_pSource->Kind();
	auto tgtKind = m_pTarget->Kind();
	//0.7.3 B: interned array tokens never enter the enum remap or the
	//dense cast table — pointer identity rules, same as the struct
	//branch below.
	if (srcKind == NK_ArrayTypeToken || tgtKind == NK_ArrayTypeToken)
	{
		if (srcKind == NK_ArrayTypeToken && tgtKind == NK_ArrayTypeToken)
		{
			//Same interned token → Same; different element → None.
			m_Kind = (m_pSource == m_pTarget) ? TCK_Same : TCK_None;
			return;
		}
		//Array → string = Auto (all-position toString coercion,
		//mirroring the class → string branch below).
		if (srcKind == NK_ArrayTypeToken && tgtKind == NK_String)
		{
			m_Kind = TCK_Auto;
			return;
		}
		//Null bridge: int source (the null literal's type) × array
		//target = Auto no-op; FixupExprType's null-only gate rejects
		//the non-null int. Mirrors the int → ClassDecl bridge below.
		if (srcKind == NK_Int32 && tgtKind == NK_ArrayTypeToken)
		{
			m_Kind = TCK_Auto;
			return;
		}
		//v0.12.7: token × Array<E> — the two spellings of the single
		//array type are the same type. TCK_Same both directions: the
		//generic spelling is unannotated (any token rank flows through,
		//the bracket annotation rides the value); the boundary rank
		//check is the `as` cast's runtime job, not this table's.
		if (SameArrayType(m_pSource, m_pTarget))
		{
			m_Kind = TCK_Same;
			return;
		}
		//v0.12.7 Task 5: token × Object — the zero-alloc upcast (spec
		//4.1: Array<E> <: Object). An array handle IS the Object
		//reference; no boxing record. The generic spelling (Array<E>)
		//rides the class branch above, so this arm completes the
		//annotated spelling.
		if (srcKind == NK_ArrayTypeToken && tgtKind == NK_ClassDecl
			&& m_pTarget && m_pTarget->Name() == "Object")
		{
			m_Kind = TCK_Same;
			return;
		}
		//v0.12.7 Task 5: Object × token — the explicit downcast (`as`
		//only; implicit flows reject TCK_Downcast). The runtime verifies
		//kind and array-type identity (OP_CheckArrayType), so both the
		//rank and the element type of the value must match.
		if (srcKind == NK_ClassDecl && tgtKind == NK_ArrayTypeToken
			&& m_pSource && m_pSource->Name() == "Object")
		{
			m_Kind = TCK_Downcast;
			return;
		}
		m_Kind = TCK_None;
		return;
	}
	//Enum types are int32 at runtime — see CastOperandKind().
	srcKind = CastOperandKind(srcKind);
	tgtKind = CastOperandKind(tgtKind);
	//Struct types: same struct type → TCK_Same; otherwise incompatible.
	if (srcKind == NK_StructDecl && tgtKind == NK_StructDecl)
	{
		m_Kind = (m_pSource == m_pTarget) ? TCK_Same : TCK_None;
		return;
	}
	//Struct → string = Auto (the default field render).
	if (srcKind == NK_StructDecl && tgtKind == NK_String)
	{ m_Kind = TCK_Auto; return; }
	if (srcKind == NK_StructDecl || tgtKind == NK_StructDecl)
	{
		//v0.13.15: a struct value entering an Object slot is the
		//implicit box — the same TCK_Box channel a primitive takes
		//(Object recognized by name; a struct has no class chain).
		if (srcKind == NK_StructDecl && tgtKind == NK_ClassDecl
			&& m_pTarget && m_pTarget->Name() == "Object")
		{
			m_Kind = TCK_Box;
			return;
		}
		//v0.13.15: the Object → struct out-cast, `as` only like every
		//TCK_Unbox verdict (the implicit gate keeps Same/Auto/Box, so
		//this never flows implicitly). Emitted as OP_UnboxStruct: the
		//target struct row verifies the boxed record's identity and
		//deep-copies the payload out (design D-H).
		if (tgtKind == NK_StructDecl && srcKind == NK_ClassDecl
			&& m_pSource && m_pSource->Name() == "Object")
		{
			m_Kind = TCK_Unbox;
			return;
		}
		//Every other struct boundary stays incompatible.
		m_Kind = TCK_None;
		return;
	}
	//Class types: same class → TCK_Same; subclass to parent → TCK_Same (implicit upcast);
	//parent to subclass → TCK_Downcast (explicit, via `as`); otherwise incompatible.
	if (srcKind == NK_ClassDecl && tgtKind == NK_ClassDecl)
	{
		if (m_pSource == m_pTarget)
		{
			m_Kind = TCK_Same;
			return;
		}
		//Phase 13: function handles do not participate in class
		//upcasting. v0.13.15 opens exactly one direction: a func value
		//entering an Object slot is a handle passthrough (the Object
		//special case below yields the zero-emission TCK_Same — the
		//func's closure record is a heap reference like any instance).
		//The guard keeps rejecting every other func boundary: a func
		//target (the Object → func out direction is `as`-only) and a
		//func source into any non-Object class.
		const bool bSrcIsFunc =
			static_cast<const SnClassDecl*>(m_pSource)->IsFuncType();
		const bool bTgtIsFunc =
			static_cast<const SnClassDecl*>(m_pTarget)->IsFuncType();
		const bool bTgtIsObject = m_pTarget
			&& m_pTarget->Name() == "Object";
		if (bSrcIsFunc && bTgtIsFunc)
		{
			m_Kind = TCK_None;
			return;
		}
		//v0.13.15 Task 11: Object → func — the explicit outbound cast
		//(`as` only; the implicit gate rejects TCK_Downcast). The emitter
		//registers the concrete target signature in the TypeDesc constant
		//pool and emits OP_CheckCastFunc; the runtime matches the func
		//record's resolved signature. A target whose argument tree still
		//carries a type parameter keeps the reject below (concrete-only
		//this version).
		if (bTgtIsFunc && m_pSource && m_pSource->Name() == "Object"
			&& !TypeTreeHasTypeParam(m_pTarget))
		{
			m_Kind = TCK_Downcast;
			return;
		}
		if (bTgtIsFunc)
		{
			m_Kind = TCK_None;
			return;
		}
		if (bSrcIsFunc && !bTgtIsObject)
		{
			m_Kind = TCK_None;
			return;
		}
		//v0.13.15: a placeholder source entering an Object slot is the
		//descriptor-dispatched box — TCK_Box with the emitters switching
		//to OP_Box_ObjectTypeArg + the frame ordinal (design D-K). The
		//TCK_Same passthrough below would hand the raw frame value to
		//the Object slot: correct for class/array/func bindings only;
		//a scalar binding's raw bits would masquerade as a handle and a
		//struct binding would alias the source record. Every other
		//placeholder boundary keeps its verdict below (a placeholder
		//into a user class stays None — the runtime kind decides
		//nothing there).
		if (m_pSource
			&& m_pTarget && m_pTarget->Name() == "Object"
			&& static_cast<const SnClassDecl*>(m_pSource)
				->IsTypeParamPlaceholder())
		{
			m_Kind = TCK_Box;
			return;
		}
		//Phase 8e-1: implicit upcast to Object — TCK_Same (no-op, same heap
		//idx). User classes reach the declared Object through the generic
		//chain walk below since the builtin-decls migration; this name
		//check stays for the sources whose AST chain STOPS SHORT of it:
		//the synthesized builtin stubs (ByteStream/FileStream) and generic
		//instantiation decls carry no AST SuperClass().
		if (m_pTarget && m_pTarget->Name() == "Object")
		{
			m_Kind = TCK_Same;
			return;
		}
		//Upcast check: walk SOURCE's chain, find target → TCK_Same (implicit, no-op).
		auto *pSrc = static_cast<const SnClassDecl*>(m_pSource);
		auto *pParent = pSrc->SuperClass();
		while (pParent)
		{
			if (pParent == m_pTarget)
			{
				m_Kind = TCK_Same;
				return;
			}
			pParent = pParent->SuperClass();
		}
		//Phase 8e-1.5: Downcast check: walk TARGET's chain, find source → TCK_Downcast.
		//Means: target IS-A source (source is an ancestor of target). Honored only via
		//`expr as SubClass` (SnAsExpr); FixupExprType rejects TCK_Downcast for implicit flows.
		auto *pTgt = static_cast<const SnClassDecl*>(m_pTarget);
		auto *pCur = pTgt->SuperClass();
		while (pCur)
		{
			if (pCur == m_pSource)
			{
				m_Kind = TCK_Downcast;
				return;
			}
			pCur = pCur->SuperClass();
		}
		//Phase 8e-1.5: implicit downcast from Object. Symmetric to the
		//upcast special-case above: Object → any user class is a downcast
		//(runtime-checked via OP_CheckCast in `o as Foo`). The name check
		//(not the target chain walk) covers the user classes whose chain
		//stops at a synthesized stub — a stub's SuperClass() never names
		//the declared Object.
		if (m_pSource && m_pSource->Name() == "Object")
		{
			m_Kind = TCK_Downcast;
			return;
		}
		m_Kind = TCK_None;
		return;
	}
	//v0.13.16 Task 7 (D-7): Object → interface — the explicit outbound
	//cast (`as` only; the implicit gate rejects TCK_Downcast). The
	//runtime walks the operand class chain's implements edges, and an
	//instantiated face (`o as Pred<int>`) additionally proves the
	//binding's arguments through the edge-args environment walk
	//(CheckCastInterfaceInstantiation) — the same single entry the
	//as-T arm runs. A target whose argument tree still carries an open
	//type parameter keeps the reject below (the direct pool row is
	//concrete-only; frame-composed targets are the as-T channel's).
	if (srcKind == NK_ClassDecl && tgtKind == NK_InterfaceDecl
		&& m_pSource && m_pSource->Name() == "Object"
		&& !TypeTreeHasTypeParam(m_pTarget))
	{
		m_Kind = TCK_Downcast;
		return;
	}
	//Class to interface: implicit upcast when the class (or any ancestor)
	//declares "implements <target>". Same pointer at runtime — no cast.
	if (srcKind == NK_ClassDecl && tgtKind == NK_InterfaceDecl)
	{
		auto *pSrc = static_cast<const SnClassDecl*>(m_pSource);
		auto *pCur = pSrc;
		while (pCur)
		{
			for (auto *pIface : pCur->ImplementsList())
			{
				if (pIface == m_pTarget)
				{
					m_Kind = TCK_Same;
					return;
				}
			}
			pCur = pCur->SuperClass();
		}
		m_Kind = TCK_None;
		return;
	}
	//Allow int (null literal, KT_Null is int32) to be assigned to interface type.
	if (srcKind == NK_Int32 && tgtKind == NK_InterfaceDecl)
	{
		m_Kind = TCK_Auto;
		return;
	}
	//Interface to interface: identity only.
	if (srcKind == NK_InterfaceDecl && tgtKind == NK_InterfaceDecl)
	{
		m_Kind = (m_pSource == m_pTarget) ? TCK_Same : TCK_None;
		return;
	}
	if (srcKind == NK_ClassDecl || tgtKind == NK_ClassDecl)
	{
		//v0.13.15: interface handle → Object = passthrough (TCK_Same).
		//An interface value is a heap reference exactly like a class
		//instance; the Object slot stores the same handle, no conversion
		//op. The interface-to-class pair reaches this gate (the target
		//is the Object class decl) and would fall to the generic reject.
		if (srcKind == NK_InterfaceDecl && tgtKind == NK_ClassDecl
			&& m_pTarget && m_pTarget->Name() == "Object")
		{
			m_Kind = TCK_Same;
			return;
		}
		//Phase 8e-1: primitive (registry scalar or string) → Object =
		//implicit box. 0.7.5: the hardcoded int/float/string triple is
		//registry-driven now — every scalar primitive (bool today, the
		//full integer family in P4) boxes without touching this file.
		//Must be checked BEFORE the generic null-literal rule below so that
		//`Object o = 5` produces TCK_Box (and emits OP_Box), not TCK_Auto
		//(which would skip boxing entirely and store the raw int).
		//Primitives have no class chain, so Object is recognized by name.
		if ((ScalarPrimIndexOf(srcKind) >= 0 || srcKind == NK_String)
			&& tgtKind == NK_ClassDecl
			&& m_pTarget && m_pTarget->Name() == "Object")
		{
			m_Kind = TCK_Box;
			return;
		}
		//Allow int (null literal) to be assigned to class type.
		//Fires for `Foo f = null` (non-Object class targets) where source
		//is the int-typed null literal. TCK_Auto is a no-op at runtime
		//(null stays as heap idx 0).
		if (srcKind == NK_Int32 && tgtKind == NK_ClassDecl)
		{
			m_Kind = TCK_Auto;
			return;
		}
		//Phase 8e-1.5: Object → primitive = explicit unbox (TCK_Unbox).
		//Only honored through `o as int` (SnAsExpr). Assignments from Object
		//to primitive still reject (TCK_None) to keep implicit flows safe.
		//0.7.5: registry-driven target set (see the box branch above).
		//v0.13.1 D6: a type-parameter placeholder converts to string via
		//the runtime kind dispatch (OP_TypeArg_to_str) — checked before
		//the Object-name arm because a parameter may be literally named
		//"Object", and before the generic class→string arm below because
		//a placeholder has no virtual toString to call.
		if (srcKind == NK_ClassDecl && tgtKind == NK_String
			&& static_cast<SnClassDecl *>(m_pSource)
				->IsTypeParamPlaceholder())
		{
			m_Kind = TCK_Auto;
			return;
		}
		if (srcKind == NK_ClassDecl && m_pSource && m_pSource->Name() == "Object"
			&& (ScalarPrimIndexOf(tgtKind) >= 0 || tgtKind == NK_String))
		{
			m_Kind = TCK_Unbox;
			return;
		}
		//Phase 8e-9b: any class → string = TCK_Auto. VmBackend SnCastExpr emits
		//a virtual toString() call. Mirrors 8e-9a primitive→string coercion.
		if (srcKind == NK_ClassDecl && tgtKind == NK_String)
		{
			m_Kind = TCK_Auto;
			return;
		}
		m_Kind = TCK_None;
		return;
	}
	if (srcKind >= NK_DT_COUNT || tgtKind >= NK_DT_COUNT)
	{
		m_Kind = TCK_None;
		return;
	}
	const auto k = s_CastTable[srcKind][tgtKind];
	m_Kind = k;
}


} //namespace nlang
