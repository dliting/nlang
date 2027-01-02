/*bison version 3.8.2 */
%require "3.0"
%glr-parser
%expect 44
%expect-rr 64
%define api.pure
%parse-param { nlang::ScriptParser &parser }
%parse-param { yyscan_t yyscanner }
%lex-param { yyscan_t yyscanner }
%locations
%debug
/* GLR policy (v0.16.3). Counts pin potential splits only. The corpus
gate rejects unresolved parses. Dynamic priorities apply only to alternatives
of the same nonterminal over the same input:
  TopItem: rejected formal prefix > module variable > script statement >
           const function diagnostic > modifier-led function.
  Statement: dedicated invoke/declaration > expression wrapper.
  Expression: qualified cast > direct call/member/group > postfix fallback.
  Members and module variables keep the specific modifier arm (including
  its source range); primitive constraint keywords retain their diagnostic.
The old LALR ledger below records the origins of these overlaps. */

/*The 2026-12-26 eighth-merge re-measure (bison 3.8.2; the dev line's
v0.16.1..v0.16.25 tree joined master wholesale) reads 44 shift/reduce +
64 reduce/reduce: restoring the zero-argument direct-initialization
arms trades the empty-ConcreteParamList reduce/reduce pairs of the
TT_Identifier '(' states for shift/reduce splits of ')' against the
empty FormalParamList (the formal-header reading those states keep),
and the six KT_Is type-test arms take %dprec 3 like their KT_As
twins, so the qualified target outranks the postfix '.'. */

/*The 2026-12-24 v0.16.0 merge re-measure (bison 3.8.2) reads
77 shift/reduce + 46 reduce/reduce. The two lines' shapes first
joined at 79 s/r + 51 r/r (dev's 75/51 contract-bearing grammar plus
the tensor line's 78/51); the four retired direct-initialization arms
then took a dedicated RetiredInitArgList instead of ConcreteParamList.
That argument list accepts the dotted spelling the module-scope state
reduces to QualifiedType beside the bare-function header (the old
arms could not, so `T name(a.b);` at module scope died on a bare
syntax error before its retirement diagnostic), and it resolves the
empty-list-vs-FormalParamList alternatives these arms used to share:
-2 s/r and -5 r/r, no new conflict state of any other kind. The
zero-argument shapes got explicit arms in the struct and class bodies
(the removed epsilon no longer supplies them). */
/*The 2026-12-24 re-measure (bison 3.8.2, the verification-line
contract grammar invariant/decreases riding TT_Identifier) reads
75 shift/reduce + 51 reduce/reduce; the record had stayed at the
2026-12-18 v0.13.21 Task 5 value below because the contract arms
joined without a re-measure run.
The grammar carries accepted conflicts (2026-12-18 v0.13.21 Task 5
re-measure, bison 3.8.2: 74 shift/reduce + 51 reduce/reduce; the
2026-12-08 v0.13.19 Task 1 state was 74 s/r + 38 r/r; the
2026-11-30 merged-grammar state was 74 s/r + 12 r/r, the dev
line's 2026-11-29 D-1 state was 70 s/r + 12 r/r, the master line's
2026-11-28 state 59 s/r + 12 r/r, the 2026-11-27 Task 5 state
62 s/r + 12 r/r, the 2026-11-17 state 35 s/r + 12 r/r — the
2026-11-20 entry recorded 50/12 for the lambda cover arm without running
bison, see the ledger's 2026-11-27 entries).
The 2026-12-01 Task 11 re-measure (three as-func target arms) stayed
74/12: the arms ride the scan-flagged OT_TypeLt opener, so they add no
state showdown of their own.
The 2026-12-02 Task 5 re-measure (six func element array as-target
arms — the three func signatures × OT_Brackets/OT_BracketsND, riding
the scan-flagged OT_TypeLt opener like their bare twins) stayed 74/12:
the bracket suffix tokens lead no Expression continuation set, so the
arms join the same shift states the generic-target array twins occupy.
The 2026-12-06 M-1 re-measure (the sized-allocation '[' continuation on
QualifiedGenericReceiver) stayed 74/12; the 86 bracketed conflict entries
have the same tokens and productions as the preceding grammar.
The 2026-12-08 v0.13.19 Task 1 re-measure (the type-parameter constraint
position: ConstraintOpt/TypeConstraint with the number/ordered family
arms, the nominal ConstraintName family, and the 14 type-keyword
rejection arms) moved the totals to 74 s/r + 38 r/r (+26 r/r, zero
s/r): each of the 13 type keywords that also leads an IdentifierExpr
arm shows `TypeConstraint: KT_* .` vs `IdentifierExpr: KT_* .` on the
two lookaheads that close the constraint position (',' and '>'), and
bison's r/r declaration-order rule takes the rejection arm (the
ledger's 2026-12-08 entry has the full analysis).
The 2026-12-12 v0.13.23 Task 2 re-measure (the DeferStmt arm
`KT_Defer Expression ';'`, and CatchClause's CatchTypeList /
WhenClauseOpt slots) stayed 74 s/r + 38 r/r: the defer ';' shift lives
in a KT_Defer-entry state no other rule reaches, and the catch
alternatives and filter ride the parenthesis-isolated clause head, so
no new production joins a showdown — the -v report audit shows none of
the three productions' items or reductions in any conflicted state.
The 2026-12-14 Task 10
re-measure (the default(Type) expression arm + the KT_Default-below-
':' precedence cut) stays at 74 s/r + 38 r/r: the new KT_Default-vs-
CaseClause conflict is precedence-RESOLVED, and bison does not count
precedence-resolved conflicts (the no-precedence variant measures 75).
The 2026-12-18 v0.13.21 Task 3 re-measure (the generic-struct
declaration twin: TypeParamsOpt on both StructDeclCore arms) stays at
74 s/r + 38 r/r: after `struct <name>` the '<' lookahead has no
competing production in declaration context (the same discipline as
the class arm's TypeParamsOpt), so the epsilon-arm shift/reduce never
materializes.
The 2026-12-18 v0.13.21 Task 5 re-measure (the multi-constraint
conjunction: TypeConstraintList's '&' continuation) moves the counts
to 74 s/r + 51 r/r. The +13 r/r are no new shape: the 13 type-keyword
arms with an IdentifierExpr twin each gain the '&' lookahead on the
same keyword-vs-identifier showdown that ':'/','/'>' already carry
(one r/r counted per arm on the new lookahead), and the resolution
stays the declaration-order named rejection — '&' after a constraint
can only join the conjunction (the list rule), never an identifier
continuation.
The 2026-12-19 v0.13.24 merge re-measure (the fused grammar: the dev
line's defer/when/catch-alternative productions on top of the master
line's constraint-conjunction and generic-struct productions) stays at
74 s/r + 51 r/r: the per-state conflict profile equals the dev line's
74/38 state sequence except that the 13 constraint-arm states each show
3 r/r instead of 2 - the exact shape by which the master line's own
2026-12-18 re-measure exceeds its base - so both families are on file
with no new conflict state (the lambda-cover 22-s/r and 16-s/r states
and the defer/when states are unchanged).
The lambda cover grammar's 22 s/r are the lambda-body
extension state (`ParenPrefix OT_Arrow Expression` shares the Expression
continuation items): every conflicting lookahead is an operator, `as`,
`.`, `[` or `(` — one that must extend the body (greedy-body binding,
like assignment in C) — and bison's shift default resolves all of them to
exactly that; the body terminators (`,` `)` `;` `]`) are not Expression
continuations and never conflict, and the resolution is pinned by
TestGreedyBody in test_compiler/test_lambda_parse.cpp. The group's
identifier state stays conflict-free on purpose: the typed-param arm
rides ParenHeadType (the group twin of HeadType), whose lookahead set
never overlaps the expression continuations on '.'/'&'/'<' — see the
ParenHeadType block.
The D-1 module-variable group (2026-11-29: +8 s/r, r/r back to the
baseline) is the arm showdowns between the module-variable and the
statement-declaration readings of one file-level head: after the shared
`HeadType TT_Identifier` prefix (also reached with `= Expression`), the
`;`-class lookaheads can shift the TopModuleVar terminator or reduce
the old top-level `LocalDeclList`; bison's shift default takes the
module variable — file-level `int x;`/`int x = e;` are module-variable
declarations, not script-paragraph statements (D-1's semantic ruling).
The `static`/`const` spellings add six showdowns of the same shape:
those two keywords also lead the top-level statement arm, so the module
reading of each prefix — bare `static`, `static const`, bare `const` —
rides a dedicated keyword arm (see the TopModuleVar block) shifting
from the same states, and its `;`/`=` terminators beat the pending
LocalDeclList reductions. Function bodies reach the same items from
their own core, where no TopModuleVar item is present, and are
unchanged. The head slot
deliberately says `HeadType`, not `Type`: a `Type` slot adds the
first-listed `NameExpr` twin reduction of the same token prefix to
those cores, and the r/r tiebreak (lower rule number wins) starves the
`HeadType` reduction every file-level function header needs — the
parser then reported a syntax error at the first `(` of each
modifier-guided non-void file-level function (the stdlib thread.n
regression: `native bool isFailed(`; the KT_Void spellings survived on
their dedicated arms, which is why only some of the file's native
declarations broke).
The 16-conflict shift/reduce state is `IdentifierExpr '<' .` between
reducing the empty-args marker (`x<>`) and shifting a type name into
the TypeList: shift — the non-empty argument list — is the resolution
for all 16 type-starting lookaheads, and `>` leaves only the `$@2`
reduce. The group's readings are pinned by test_compiler/
test_module_var.cpp (every TopModuleVar spelling including named-type
and `func<>` heads) and the module_var_* e2e family.
End of the historical LALR summary.*/

%code requires {

#include "ScriptLocation.h"
#include "SyntaxTree.h"

typedef void *yyscan_t;

namespace nlang
{

class ScriptParser;

//The %union stores ImportSpec pointers; the full definition is in
//TranslationUnit.h, included by the parser prologue below.
struct ImportSpec;

//Same treatment: the union stores TypeParamElem and SnTypeConstraint
//pointers; the full definitions are in the parser prologue below
//(TypeParamElem) and in SnData.h (SnTypeConstraint, reached through
//SyntaxTree.h's include chain).
struct TypeParamElem;

} //namespace nlang

} /*%code requires */

%{

/*Text code parser for N-Language parser by yacc/bison */
#include "ScriptParser.h"
#include "TranslationUnit.h"  //complete ImportSpec for the import actions
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cctype>
#include <string>
#include <vector>
#include "SnExpressions.h"
#include "SyntaxTree.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/runtime/RnData.h>
#include <nlang/runtime/Config.h>
#include <nlang/runtime/StackDump.h>
//NodeFlagInfo lives in Utils.h, whose %code provides include lands after
//this prologue in the generated file; the modifier-rejection helper below
//needs the name here, so the prologue includes it directly (#pragma once
//makes the later %code provides include a no-op).
#include "Utils.h"
using namespace nlang;

//v0.15.0.f2: the lexer's named-diagnosis channel (flex's extra data is
//the ScriptScanner; see nlang.l's escape rule). The definition is a C++
//function emitted with the lexer, whose extra-type return is
//`ScriptScanner*` — the declaration must name that exact type or the
//link fails on the mangled name.
nlang::ScriptScanner* yyget_extra(void* yyscanner);

//Rank cap at the single production point: compare the full comma
//count before the uint8 truncation, so a 256+ comma literal cannot
//wrap to a small rank. Both OT_BracketsND productions route through
//this one factory.
static SnArrayTypeExpr* MakeArrayTypeND(SnFieldExpr *pElem,
	const ISourceLocation& loc, int commaCount, ScriptParser& parser)
{
	const int rank = commaCount + 1;
	if (rank > kMaxArrayRank)
		parser.Log(CLL_Error, loc,
			"array rank %d exceeds the maximum of %d.",
			rank, kMaxArrayRank);
	return new SnArrayTypeExpr(pElem, loc, static_cast<uint8_t>(
		rank > kMaxArrayRank ? kMaxArrayRank : rank));
}

//Body-position normalization: a single-statement body behaves exactly
//like a braced body holding that one statement (the mainstream
//reading — C#/Go/C++ all scope the embedded statement to the
//construct), so every body production wraps its body into a paragraph
//at this single point: loops since 0.13.10, and the try region, each
//catch body and the finally region since v0.13.23 Task 14 (D-3's
//block set lists them — the bare body must be a defer block exactly
//like the braced one). Downstream body-shape consumers — head
//scoping, capture displays, per-iteration activation, the defer-block
//bracket — then see one shape instead of branching per site on
//dynamic_cast and silently skipping the non-block form (the
//single-statement capture crash). A null body (the warned empty
//statement ';') becomes an empty paragraph, which the construct
//constructors' non-null body assertions already require.
static SnStatement* WrapBodyParagraph(SnStatement *pBody,
	const ISourceLocation &loc)
{
	if (dynamic_cast<SnParagraph*>(pBody))
		return pBody;
	UniquePtrList<SnStatement> stmts;
	if (pBody)
		stmts.Add(pBody);
	return new SnParagraph(std::move(stmts), loc);
}

//v0.13.13b D-1 (module variables): the hidden per-module holder class is not
//in an inheritance hierarchy (no dispatch target for `virtual`) and field
//slots carry no native body channel (no `native`), so those two spellings
//have no meaning here. The grammar arms reuse NodeFlagsNonEmpty to keep the
//duplicate-modifier diagnostic and the const/static spellings free of a
//second modifier matrix, so the action rejects the two meaningless flags.
//The loc parameter is non-const by necessity: ScriptParser::Log takes the
//location by non-const reference (the MakeArrayTypeND precedent above).
static void RejectModuleVarModifiers(ScriptParser &parser, NodeBits flags,
	const ISourceLocation &loc)
{
	if ((flags & NF_Virtual) != 0)
		parser.Log(CLL_Error, loc,
			"The \"%s\" modifier is not allowed on module variables.",
			NodeFlagInfo::NameOf(NF_Virtual));
	if ((flags & NF_Native) != 0)
		parser.Log(CLL_Error, loc,
			"The \"%s\" modifier is not allowed on module variables.",
			NodeFlagInfo::NameOf(NF_Native));
	if ((flags & NF_Override) != 0)
		parser.Log(CLL_Error, loc,
			"The \"%s\" modifier is not allowed on module variables.",
			NodeFlagInfo::NameOf(NF_Override));
}

//0.13.10 lambda cover grammar (spec D9): the unified `( InnerList )`
//prefix feeds both the plain parenthesized group and the lambda
//parameter list. These helpers serve the two consuming actions.

//Frees one parameter item's nodes on a reject path (the grammar owns
//the nodes until SnLambdaExpr's constructor takes them).
static void DisposeLambdaParam(nlang::LambdaParam &param)
{
	delete param.pType;
	delete param.pValueExpr;
}

//Folds the arrow-confirmed group's bare identifier items into their name
//slots (the "bare identifier" parameter form); other raw expression
//items stay in pValueExpr for the resolver's parameter gate.
//The '&' declarator has no grammar arm in a group (the expression
//reading owns the '&' lookahead — see ParenHeadType), so `int& x`
//parses as the binary `int & x`. Once the arrow confirms the parameter
//reading, a bitwise binary over two bare identifiers reinterprets as a
//reference parameter: the left identifier becomes the type (kept as the
//same node, preserving its type kind — `int` carries NK_Int32), the
//right identifier's spelling becomes the name, NF_Ref rides the type
//wrapper. Deeper bit-and chains stay raw for the parameter gate.
//v0.13.20 Task 11 (spec D-10): a user-generic annotation head
//(`Box<int> b`, spelled with the plain '<' the group twin excludes)
//reinterprets through the same channel — see FoldGenericHeadParam.

//v0.13.20 Task 11 (spec D-10): reinterprets one raw-expression item
//shaped as the user-generic annotation head. The plain-'<' spelling
//cannot ride ParenHeadType (the twin's documented exclusion), so
//`Box<int> b` parses as the expression reading and reaches the arrow
//as the left-associative comparison residue `((Box < Int32) > b)`.
//The inner '<' binary is the generic head — a bare base identifier
//plus ONE type-argument leaf (the group's item comma splits
//multi-argument spellings into separate items long before any tree
//forms, and a nested spelling leaves a comparison residue this shape
//judgment never matches); the outer '>' binary's right side is the
//parameter name. The leaves reuse the Type rule's products: the base
//wraps in SnNameExpr, the type argument wraps the same way (keeping
//keyword kinds such as NK_Int32). Every other operand shape stays
//raw for the parameter gate. Returns false when the item does not
//match and must stay raw.
static bool FoldGenericHeadParam(nlang::LambdaParam &param,
	nlang::SnBinaryExpr *pOuter, const ISourceLocation &loc)
{
	if (pOuter->Op() != nlang::SnBinaryExpr::OP_Greater
		|| pOuter->Right()->Kind() != NK_IdentifierExpr
		|| pOuter->Left()->Kind() != NK_BinaryExpr)
		return false;
	auto *pHead = static_cast<nlang::SnBinaryExpr *>(pOuter->Left());
	if (pHead->Op() != nlang::SnBinaryExpr::OP_Less
		|| pHead->Left()->Kind() != NK_IdentifierExpr
		|| pHead->Right()->Kind() != NK_IdentifierExpr)
		return false;
	//Salvage the reused leaves before the spliced binaries die (the
	//'&' arm's detach-left pattern, extended over the head's two
	//children); the outer node keeps owning the name leaf until the
	//name copy is taken.
	pOuter->DetachChild(pHead);
	auto *pBase = static_cast<nlang::SnIdentifierExpr *>(pHead->Left());
	auto *pArg = static_cast<nlang::SnIdentifierExpr *>(pHead->Right());
	pHead->DetachChild(pBase);
	pHead->DetachChild(pArg);
	param.name = static_cast<nlang::SnIdentifierExpr *>(
		pOuter->Right())->Name();
	delete pHead;
	delete pOuter;
	param.pType = new nlang::SnGenericTypeExpr(
		new nlang::SnNameExpr(pBase, loc),
		new std::vector<nlang::SnFieldExpr *>{
			new nlang::SnNameExpr(pArg, loc) },
		loc);
	param.pValueExpr = nullptr;
	return true;
}

static void FoldBareIdentifierParams(std::vector<nlang::LambdaParam> &params,
	const ISourceLocation &loc)
{
	for (auto &param : params)
	{
		if (!param.pValueExpr)
			continue;
		if (param.pValueExpr->Kind() == NK_BinaryExpr)
		{
			auto *pBinary = static_cast<nlang::SnBinaryExpr *>(
				param.pValueExpr);
			if (pBinary->Op() == nlang::SnBinaryExpr::OP_BitAnd
				&& pBinary->Left()->Kind() == NK_IdentifierExpr
				&& pBinary->Right()->Kind() == NK_IdentifierExpr)
			{
				auto *pLeft = static_cast<nlang::SnIdentifierExpr *>(
					pBinary->Left());
				//Detach the reused left node before the binary's
				//destructor walks its remaining children.
				pBinary->DetachChild(pLeft);
				param.name = static_cast<nlang::SnIdentifierExpr *>(
					pBinary->Right())->Name();
				delete pBinary;
				param.pType = new nlang::SnNameExpr(pLeft, loc);
				param.pType->AddFlags(nlang::NF_Ref);
				param.pValueExpr = nullptr;
				continue;
			}
			//The user-generic annotation head reinterprets the same
			//arrow-confirmed way (spec D-10).
			if (FoldGenericHeadParam(param, pBinary, loc))
				continue;
		}
		if (param.pValueExpr->Kind() == NK_IdentifierExpr)
		{
			param.name = static_cast<nlang::SnIdentifierExpr*>(
				param.pValueExpr)->Name();
			delete param.pValueExpr;
			param.pValueExpr = nullptr;
		}
	}
}

//The non-lambda paren-group post-check (review N3a/N3b/N3c): exactly one
//raw-expression item yields its value — today's `'( Expression ')'
//semantics; the shapes the old grammar rejected as syntax errors get
//semantic diagnostics here. The placeholder returned on the reject paths
//is never resolved (HasError aborts the build before the resolver runs).
static SnExpression* ParenGroupAsExpression(ScriptParser &parser,
	std::vector<nlang::LambdaParam> *pParams, const ISourceLocation& loc)
{
	if (pParams->empty())
	{
		parser.Log(CLL_Error, loc,
			"empty parenthesized group is not an expression.");
		//No elements to sweep on this path; free the shell before the
		//placeholder takes over (v0.16.27 parse-lifetime settlement).
		delete pParams;
		return new SnLiteralExpr(*RnInt32::Instance(), 0, loc);
	}
	if (pParams->size() == 1 && (*pParams)[0].pValueExpr)
	{
		//The parenthesized value: ownership passes to the caller.
		SnExpression* pInner = (*pParams)[0].pValueExpr;
		delete pParams;
		return pInner;
	}
	if (pParams->size() == 1)
		parser.Log(CLL_Error, loc,
			"a type annotation is not valid in a parenthesized expression.");
	else
		parser.Log(CLL_Error, loc,
			"a parenthesized group with multiple items is not an expression.");
	for (auto &param : *pParams)
		DisposeLambdaParam(param);
	delete pParams;
	return new SnLiteralExpr(*RnInt32::Instance(), 0, loc);
}

//Literal segments inside an interpolated string keep $$ pairs until
//this point (the lexer only splits on a real ${ opener).
static std::string InterpUnescapeDollar(const std::string &text)
{
	std::string out;
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == '\x01')
		{
			out.push_back('$');
			continue;
		}
		out.push_back(text[i]);
		if (text[i] == '$' && i + 1 < text.size() && text[i + 1] == '$')
			++i;
	}
	return out;
}

static SnExpression* InterpFirstPart(SnExpression *pExpr,
	const ISourceLocation &loc)
{
	SnExpression *pEmpty = new SnLiteralExpr(*RnString::Instance(),
		new std::string(""), loc);
	return new SnBinaryExpr(SnBinaryExpr::OP_Add, pEmpty, pExpr, loc);
}

static SnExpression* InterpAppendPart(SnExpression *pBase,
	SnExpression *pPart, const ISourceLocation &loc)
{
	return new SnBinaryExpr(SnBinaryExpr::OP_Add, pBase, pPart, loc);
}

static SnExpression* InterpLiteralPart(std::string *pText,
	const ISourceLocation &loc)
{
	std::string sUnescaped = InterpUnescapeDollar(*pText);
	delete pText;
	return new SnLiteralExpr(*RnString::Instance(),
		new std::string(sUnescaped), loc);
}

//Phase 9b: scan string literal content for ${identifier} interpolation.
//Returns SnLiteralExpr if no ${...} found; otherwise builds OP_Add tree.
//$$ escape: $$ -> $ (literal dollar).
static SnExpression* BuildStringExpr(
	std::string* pRawText, const ISourceLocation& loc, ScriptParser& parser)
{
	//Fast path: no '$' at all -> plain literal. Transfer pRawText ownership.
	if (pRawText->find('$') == std::string::npos)
		return new SnLiteralExpr(*RnString::Instance(), pRawText, loc);

	//Interpolation path: copy content then free lexer's buffer.
	std::string s = *pRawText;
	delete pRawText;
	const size_t n = s.size();

	//NLang identifier rule: [A-Za-z_][A-Za-z0-9_]*  (matches lexer Name rule).
	auto isValidIdent = [](const std::string& nm) {
		if (nm.empty()) return false;
		char c0 = nm[0];
		if (!(std::isalpha(static_cast<unsigned char>(c0))
		      || c0 == '_')) return false;
		for (size_t k = 1; k < nm.size(); ++k) {
			char c = nm[k];
			if (!(std::isalnum(static_cast<unsigned char>(c))
			      || c == '_')) return false;
		}
		return true;
	};

	std::vector<SnExpression*> parts;
	std::string lit;
	size_t i = 0;
	while (i < n)
	{
		if (s[i] == '$' && i + 1 < n)
		{
			if (s[i + 1] == '$') { lit.push_back('$'); i += 2; continue; }
			if (s[i + 1] == '{')
			{
				//Flush accumulated literal (if non-empty).
				if (!lit.empty()) {
					parts.push_back(new SnLiteralExpr(
						*RnString::Instance(), new std::string(InterpUnescapeDollar(lit)), loc));
					lit.clear();
				}
				//Balanced scan for the closing '}'. Nested braces in the
				//expression (struct/init literals) stay inside; string and
				//char literals inside ${...} need the raw-text channel and
				//are rejected with a named diagnostic for now.
				size_t j = i + 2;
				int depth = 1;
				bool bBadInnerLiteral = false;
				while (j < n)
				{
					const char ch = s[j];
					if (ch == '"' || ch == '\'')
					{
						bBadInnerLiteral = true;
						break;
					}
					if (ch == '{')
						++depth;
					else if (ch == '}')
					{
						--depth;
						if (depth == 0)
							break;
					}
					++j;
				}
				if (!bBadInnerLiteral && (j >= n || depth != 0))
				{
					parser.Log(CLL_Error, loc,
						"unterminated interpolation: missing '}' in \"${...}\".");
					for (auto* p : parts) delete p;
					return new SnLiteralExpr(*RnString::Instance(),
						new std::string(""), loc);
				}
				if (bBadInnerLiteral)
				{
					parser.Log(CLL_Error, loc,
						"string and char literals inside ${...} are "
						"not supported yet.");
				}
				else
				{
					std::string inner = s.substr(i + 2, j - i - 2);
					bool bBlank = true;
					for (char ch : inner)
						if (!std::isspace(static_cast<unsigned char>(ch)))
							bBlank = false;
					if (bBlank)
					{
						parser.Log(CLL_Error, loc,
							"empty interpolation ${}: expression required.");
					}
					else if (isValidIdent(inner))
					{
						parts.push_back(new SnIdentifierExpr(
							new std::string(inner), loc));
					}
					else
					{
						std::vector<SnExpression*> args;
						const bool bParsed =
							ScriptParser::ParseExpressionFragment(
								inner,
								static_cast<const ScriptLocation&>(loc),
								args);
						if (!bParsed || args.size() != 1)
						{
							parser.Log(CLL_Error, loc,
								"invalid interpolation expression in ${...}: %s",
								inner.c_str());
							for (auto* p : args) delete p;
						}
						else
						{
							SnExpression* pExpr = args[0];
							const NodeKind k = pExpr->Kind();
							if (k == NK_NamedArgExpr || k == NK_OutArgExpr
								|| k == NK_InitListExpr)
							{
								parser.Log(CLL_Error, loc,
									"invalid interpolation expression in ${...}.");
								delete pExpr;
							}
							else
								parts.push_back(pExpr);
						}
					}
				}
				i = j + 1;
				continue;
			}
		}
		lit.push_back(s[i]);
		++i;
	}
	//Flush trailing literal.
	if (!lit.empty()) {
		parts.push_back(new SnLiteralExpr(
			*RnString::Instance(), new std::string(InterpUnescapeDollar(lit)), loc));
	}

	//No interpolation parts (e.g., only invalid ${} that logged errors).
	if (parts.empty())
		return new SnLiteralExpr(*RnString::Instance(),
			new std::string(""), loc);

	//If first part is an identifier (not string literal), prepend empty
	//string literal "" to force string context. Otherwise two int
	//identifiers would produce arithmetic OP_Add instead of concat.
	//   "${a}${b}" with a,b both int -> Add(Add("", a), b) -> string ctx.
	if (parts[0]->Kind() != NK_LiteralExpr) {
		auto* pEmpty = new SnLiteralExpr(*RnString::Instance(),
			new std::string(""), loc);
		parts.insert(parts.begin(), pEmpty);
	}

	//Left-associative fold: ((p0 + p1) + p2) + ...
	SnExpression* result = parts[0];
	for (size_t k = 1; k < parts.size(); ++k) {
		result = new SnBinaryExpr(SnBinaryExpr::OP_Add, result, parts[k], loc);
	}
	return result;
}

//0.8.3: the func keyword's generic spellings share one builder — the
//keyword is not an identifier token, so the base-name node is created
//from kBuiltinFuncTypeName; the resolver's generic dispatch matches on
//that base name (IsBuiltinGenericTypeName).
static SnGenericTypeExpr* MakeFuncType(
	std::vector<SnFieldExpr*> *pArgs, const ISourceLocation &loc)
{
	auto* pBase = new SnIdentifierExpr(new std::string(kBuiltinFuncTypeName), loc);
	return new SnGenericTypeExpr(new SnNameExpr(pBase, loc), pArgs, loc);
}

//Phase 4b: flatten a MemberExpr point-chain (a.b.c) into identifier
//segments for a qualified type reference. The chain is parsed with the
//normal member-access shifts, then converted only when it is reduced in
//a type position — this keeps a lone identifier a plain NameExpr and
//avoids a reduce/reduce over a single token (a dedicated dotted category
//at a statement head steals '.' from member access; a 2026-09-29 probe
//grammar with such a category measured +2 shift/reduce on '.').
//Returns false when the chain is not made of identifiers (a call, a
//subscript, a parenthesised outer) — the caller marks the node malformed
//and ExprResolver reports it, so no unchecked downcast happens here.
static bool CollectQualifiedSegments(
		SnExpression *pExpr, std::vector<std::string> &out)
{
	if (pExpr->Kind() == NK_IdentifierExpr)
	{
		out.push_back(static_cast<SnIdentifierExpr*>(pExpr)->Name());
		return true;
	}
	if (pExpr->Kind() != NK_MemberExpr)
		return false;
	auto& member = static_cast<SnMemberExpr&>(*pExpr);
	SnExpression* pInner = member.Inner();
	if (pInner == nullptr || pInner->Kind() != NK_IdentifierExpr)
		return false;   //a.b() — the inner side is an InvokeExpr
	if (!CollectQualifiedSegments(member.Outer(), out))
		return false;
	out.push_back(static_cast<SnIdentifierExpr*>(pInner)->Name());
	return true;
}

//v0.13.23 (D-2): the defer operand must be a stand-alone call — the
//shapes the InvokeStmt production takes as calls. Named and value-
//expression calls arrive as NK_InvokeExpr; a member call arrives as
//NK_MemberExpr wrapping an InvokeExpr (IsNameExpr() tells the bare
//`obj.field` access from the call); the generic-receiver spelling
//`wide<int>(7)` arrives as the constructor-shape NK_NewExpr, and the
//span-text stamp is set only by the QualifiedGenericReceiver arms, so
//a non-empty SpanText() identifies that spelling.
static bool IsDeferrableCall(SnExpression *pExpr)
{
	switch (pExpr->Kind())
	{
	case NK_InvokeExpr:
		return true;
	case NK_MemberExpr:
		return !static_cast<SnMemberExpr*>(pExpr)->IsNameExpr();
	case NK_NewExpr:
		return !static_cast<SnNewExpr*>(pExpr)->SpanText().empty();
	default:
		return false;
	}
}

//v0.13.14 (T5): shared tail for the deferred qualified chains — the
//plain MemberExpr arms (HeadType/ParenHeadType) and the new generic
//instance arms (`lib.Box<int> b;`). Converts the point-chain to an
//SnQualifiedTypeExpr when every link is an identifier; otherwise keeps
//a typed malformed node so the resolver owns the diagnostic. Consumes
//the chain either way.
static SnQualifiedTypeExpr* MakeQualifiedChainBase(
	SnExpression *pChain, const ISourceLocation &loc)
{
	std::vector<std::string> segs;
	SnQualifiedTypeExpr* pQ = nullptr;
	if (CollectQualifiedSegments(pChain, segs) && segs.size() >= 2)
	{
		pQ = new SnQualifiedTypeExpr(segs[0], segs[1], loc);
		for (size_t k = 2; k < segs.size(); ++k)
			pQ->AppendSegment(segs[k]);
	}
	else
	{
		//Not an identifier chain (a call, a subscript, a parenthesised
		//outer). Keep a typed, unresolved node on the tree so the
		//resolver owns the diagnostic.
		pQ = new SnQualifiedTypeExpr(std::string(), std::string(), loc);
		pQ->MarkMalformed();
	}
	delete pChain;
	return pQ;
}
//v0.13.20 Task 4: the CALL-position chain base — the `this.` receiver
//keeps its MemberExpr (the explicit-spelling rewriter reopens the
//head as the method call the user wrote; a value head never folds to
//a qualified name). Every other chain takes the qualified conversion
//the type positions use.
static SnFieldExpr* MakeCallReceiverChainBase(
	SnExpression *pChain, const ISourceLocation &loc)
{
	if (pChain->Kind() == NK_MemberExpr)
	{
		auto& member = static_cast<SnMemberExpr&>(*pChain);
		SnExpression* pOuter = member.Outer();
		//v0.13.20 in-version fix: an instantiated type-name receiver
		//keeps the member chain just like `this`:
		//`Tag<float>.echo<int>(5)`, `Pair<int,string>.echo<R>(v)`.
		//The chain tail is already a SnGenericTypeExpr; flattening it
		//as a dotted qualified TYPE loses the member-call boundary and
		//produces the false name "Tag<Float>.echo". The generic-call
		//pre-pass owns this complete receiver shape and rebuilds the
		//member invoke; no new grammar category is needed.
		if (pOuter && (pOuter->Kind() == NK_ThisExpr
			|| pOuter->Kind() == NK_GenericTypeExpr))
			//A member expression is a field expression (the compound
			//hierarchy); the cast is the checked down-face of the
			//Kind() test above.
			return static_cast<SnFieldExpr*>(pChain);
	}
	return MakeQualifiedChainBase(pChain, loc);
}


namespace nlang
{

//v0.13.19 (D-1): one parsed type parameter as the declaration's list
//collects it — the parameter name plus its optional constraint. The
//list stays index-aligned by construction (every element carries both
//halves); the declaration actions split it into the AST's parallel
//names/constraints channels.
struct TypeParamElem
{
	std::string name;
	//v0.13.21 (D-5): the parameter's '&' conjunction; the same-form
	//family fold happens when the declaration's lists split
	//(ApplyTypeParams).
	std::vector<SnTypeConstraint> constraints;
};

} //namespace nlang

//v0.13.19 (D-1): the constraint position rejects the 14 type keywords
//with a named diagnostic. Grammar fact (p23 probe): 13 of them (12
//scalars plus string) would otherwise flow through the
//IdentifierExpr -> NameExpr -> TypeName chain into the nominal arm
//and mis-place the diagnosis — the implements-position twin reports
//"Int32" is not an interface type. — and void has no IdentifierExpr
//arm at all, so it would be a bare syntax error. Each keyword arm of
//TypeConstraint routes here; the arm still reduces (a None-kind
//constraint) so the parse recovers past the declaration and the
//build fails on the diagnostic.
static SnTypeConstraint* RejectTypeKeywordConstraint(
	ScriptParser &parser, const ISourceLocation &loc)
{
	parser.Log(CLL_Error, loc,
		"a type keyword cannot name a constraint; use \"number\"/"
		"\"ordered\" or a class or interface name.");
	return new SnTypeConstraint();
}

//v0.13.19 (D-1): split one parsed type-parameter list into the
//declaration's parallel AST channels — the names vector and the
//index-aligned constraints vector. Every declaration arm with a
//type-parameter slot routes through here so the split stays
//single-sourced; a null list (the omitted optional bracket) touches
//nothing, which keeps the unconstrained path unchanged.
template<typename TDecl>
static void ApplyTypeParams(TDecl *pDecl,
	std::vector<nlang::TypeParamElem> *pParams)
{
	if (pParams == nullptr)
		return;
	std::vector<std::string> names;
	std::vector<std::vector<nlang::SnTypeConstraint>> constraints;
	names.reserve(pParams->size());
	constraints.reserve(pParams->size());
	for (auto &elem : *pParams)
	{
		names.push_back(std::move(elem.name));
		//v0.13.21 (D-5): same-form FAMILY duplicates fold here —
		//"number & number" is one check, so a dropped duplicate never
		//reaches the instantiation point to double-report. Nominal
		//same-target folding rides the argument-point walk instead
		//(the resolved pTargetDecl identity; raw spellings do not
		//canonicalize at grammar time).
		std::vector<nlang::SnTypeConstraint> folded;
		for (auto &constraint : elem.constraints)
		{
			bool duplicate = false;
			if (constraint.kind == nlang::TypeParamConstraintKind::Family)
			{
				for (auto &kept : folded)
				{
					if (kept.kind == nlang::TypeParamConstraintKind::Family
						&& kept.family == constraint.family)
					{
						duplicate = true;
						break;
					}
				}
			}
			if (!duplicate)
				folded.push_back(std::move(constraint));
		}
		constraints.push_back(std::move(folded));
	}
	delete pParams;
	pDecl->SetTypeParamNames(std::move(names));
	pDecl->SetTypeParamConstraints(std::move(constraints));
}

static void AppendLoopClause(ScriptParser &parser, SnFunction::ContractList &clauses,
    std::string *raw, SnExpression *condition, const ISourceLocation &loc)
{
    std::unique_ptr<std::string> name(raw);
    using Mode = SnAssertStmt::Mode;
    if ((*name != "invariant" && *name != "decreases") ||
        (clauses.empty() && *name != "invariant") ||
        (!clauses.empty() && clauses.back()->AssertionMode() == Mode::Decreases))
        parser.Log(CLL_Error, loc, "Expected loop invariants followed by an optional decreases clause.");
    clauses.push_back(std::make_unique<SnAssertStmt>(condition, loc,
        *name == "invariant" ? Mode::Invariant : Mode::Decreases));
}

static void AppendContract(ScriptParser &parser, SnFunction::ContractList &clauses,
	std::string *pName, SnExpression *pCondition, const ISourceLocation &loc)
{
	std::unique_ptr<std::string> name(pName);
	using Mode = SnAssertStmt::Mode;
	if (*name != "requires" && *name != "ensures" && *name != "invariant" && *name != "decreases")
		parser.Log(CLL_Error, loc, "Unknown contract annotation '@%s'.", name->c_str());
	clauses.push_back(std::make_unique<SnAssertStmt>(pCondition, loc,
		*name == "decreases" ? Mode::Decreases : *name == "invariant" ? Mode::Invariant : (*name == "requires" ? Mode::Requires : Mode::Ensures)));
}

static void AttachContracts(ScriptParser &parser, SnField *pTarget,
	SnFunction::ContractList *pClauses, const ISourceLocation &loc)
{
	std::unique_ptr<SnFunction::ContractList> clauses(pClauses);
	bool measured = false;
    for (const auto& clause : *clauses) {
        if (clause->AssertionMode() == SnAssertStmt::Mode::Decreases) {
            if (measured) parser.Log(CLL_Error, loc, "Duplicate recursion measure.");
            measured = true;
        }
        if (clause->AssertionMode() == SnAssertStmt::Mode::Invariant)
            parser.Log(CLL_Error, loc, "An invariant requires a class or loop.");
    }
    if (pTarget->Kind() != NK_Function)
		parser.Log(CLL_Error, loc, "Contract annotations require a function.");
	else
		static_cast<SnFunction *>(pTarget)->SetContracts(std::move(*clauses));
}
%}

/*data value union */
%union {
	nlang::SnFunction::ContractList *v_pContracts;
    nlang::nchar           					v_Char;
    nlang::int32        					v_Int;
    nlang::int64        					v_Long;
    nlang::uint64      					v_ULong;
    float               					v_Float;
    double             					v_Double;
    std::string *           				v_pStr;
    nlang::SnUsing *						v_pUsing;
    nlang::PtrList<nlang::SnUsing> *		v_pUsingList;
    std::vector<nlang::ImportSpec> *		v_pImportList;
	nlang::TypeParamElem *					v_pTypeParamElem;
	std::vector<nlang::TypeParamElem> *		v_pTypeParamList;
	nlang::SnTypeConstraint *				v_pTypeConstraint;
	std::vector<nlang::SnTypeConstraint> *	v_pConstraintList;
    nlang::ImportSpec *						v_pImportSpec;
    nlang::SnFunction  *      				v_pFunction;
	nlang::PtrList<nlang::SnFormalParam> *	v_pFormalParamList;
	nlang::SnFormalParam *					v_pFormalParam;
    nlang::SnStatement *					v_pStatement;
    nlang::SnParagraph  *					v_pParagraph;
    nlang::PtrList<nlang::SnStatement> *	v_pStatementList;
	nlang::PtrList<nlang::SnExpression> *	v_pExpressionList;
    nlang::SnExpression *					v_pExpression;
	nlang::SnMemberExpr *					v_pMemberExpr;
	nlang::SnInvokeExpr *					v_pInvokeExpr;
	nlang::SnIdentifierExpr *				v_pIdentifierExpr;
	nlang::SnNameExpr *						v_pNameExpr;
	nlang::SnFieldExpr *					v_pFieldExpr;
	nlang::SnBinaryExpr *					v_pBinaryExpr;
	nlang::SnLocalDeclStmt *				v_pLocalDeclStmt;
	nlang::SnAssignStmt *					v_pAssignStmt;
	nlang::SnCompoundAssignStmt *			v_pCompoundAssignStmt;
	nlang::SnSubscriptAssignStmt *			v_pSubscriptAssignStmt;
	nlang::SnSubscriptExpr *				v_pSubscriptExpr;
	nlang::SnNewArrayExpr *					v_pNewArrayExpr;
	nlang::SnIfStmt *						v_pIfStmt;
	nlang::SnWhileStmt *					v_pWhileStmt;
	nlang::SnDoStmt *						v_pDoStmt;
	nlang::SnForStmt *						v_pForStmt;
	nlang::SnForeachStmt *					v_pForeachStmt;
	nlang::SnSwitchStmt *					v_pSwitchStmt;
	nlang::SnCaseClause *					v_pCaseClause;
	std::vector<nlang::SnCaseClause*> *		v_pCaseClauseList;
	nlang::SnTryStmt *						v_pTryStmt;
	nlang::SnCatchClause *					v_pCatchClause;
	std::vector<nlang::SnCatchClause*> *	v_pCatchClauseList;
	nlang::SnThrowStmt *					v_pThrowStmt;
	nlang::SnDeferStmt *					v_pDeferStmt;
	std::vector<nlang::SnFieldExpr*> *		v_pCatchTypeList;
	nlang::SnBreakStmt *					v_pBreakStmt;
	nlang::SnContinueStmt *				v_pContinueStmt;
	nlang::SnEnumDecl *					v_pEnumDecl;
	nlang::SnEnumMember *				v_pEnumMember;
	nlang::PtrList<nlang::SnEnumMember> *	v_pEnumMemberList;
	nlang::PtrList<nlang::SnFunction> *	v_pEnumMethodList;
	nlang::SnStructDecl *				v_pStructDecl;
	nlang::SnStructField *				v_pStructField;
	nlang::PtrList<nlang::SnField> *	v_pStructMemberList;
	nlang::SnClassDecl *				v_pClassDecl;
	nlang::PtrList<nlang::SnField> *	v_pClassMemberList;
	nlang::SnInterfaceDecl *			v_pInterfaceDecl;
	nlang::PtrList<nlang::SnFieldExpr> *	v_pNameExprList;
	std::vector<nlang::SnFieldExpr*>*	v_pFieldExprVec;
	std::vector<nlang::SnLocalDeclStmt::LocalDecl> * v_pLocalDeclList;
    nlang::PtrList<nlang::SnField> *		v_pMemberList;
	nlang::SnField *						v_pField;
	nlang::SyntaxNode *						v_pSyntaxNode;
	std::vector<nlang::SyntaxNode*>	*v_pSyntaxNodeVec;
	nlang::NodeBits							v_NodeFlags;
	nlang::FieldAccessType					v_AccessType;
	std::vector<nlang::InitEntry>*			v_pInitEntryList;
	nlang::InitEntry*						v_pInitEntry;
	std::vector<nlang::LambdaParam>*		v_pLambdaParamList;
	nlang::LambdaParam*						v_pLambdaParam;
}

%destructor { } <v_Char> <v_Int> <v_Long> <v_ULong> <v_Float> <v_Double>
%destructor { } <v_NodeFlags> <v_AccessType>
//v0.16.27 parse-lifetime settlement (design
//docs/dev/deferred_settlement_v01627_design.md 3, family D): a
//list-valued semantic value owns both its container and its elements
//until a consuming action drains the elements into a node and deletes
//the emptied shell. These overrides run where the parser DISCARDS a
//value instead — abort cleanup, error recovery (yyrecoverSyntaxError)
//and GLR alternative elimination — so they free the elements too; the
//<*> fallback below would free only the container and orphan every
//element. NULL IS A LEGAL VALUE for the optional-list spellings
//(TypeParamsOpt / ImplementsOpt / ConstraintOpt empty arms), so every
//element drain is null-guarded — `delete $$` alone was null-safe, a
//range-for is not (parser_corpus pinned this: SEGV at the TypeParamsOpt
//discard). The
//struct-element containers drain member-wise, deleting only
//parser-allocated slots (resolver-owned ones like
//SnTypeConstraint::pTargetDecl are still null on every discard path,
//so they are left alone). The two lists that hold no nodes at all
//(v_pImportList of strings, v_pContracts of unique_ptr) stay on the
// <*> line: plain container deletion is already exact for them.
%destructor { if ($$) { for (auto *p : *$$) delete p; } delete $$; } <v_pUsingList> <v_pFormalParamList> <v_pExpressionList> <v_pStatementList> <v_pEnumMemberList> <v_pEnumMethodList> <v_pStructMemberList> <v_pClassMemberList> <v_pNameExprList> <v_pSyntaxNodeVec> <v_pCatchClauseList> <v_pCatchTypeList> <v_pCaseClauseList> <v_pFieldExprVec>
%destructor { if ($$) { for (auto &e : *$$) { delete e.pKey; delete e.pValue; } } delete $$; } <v_pInitEntryList>
%destructor { if ($$) { for (auto &e : *$$) { delete e.pType; delete e.pValueExpr; } } delete $$; } <v_pLambdaParamList>
%destructor { if ($$) { for (auto &c : *$$) delete c.pTarget; } delete $$; } <v_pConstraintList>
%destructor { if ($$) { for (auto &e : *$$) { for (auto &c : e.constraints) delete c.pTarget; } } delete $$; } <v_pTypeParamList>
%destructor { if ($$) { for (auto &c : $$->constraints) delete c.pTarget; } delete $$; } <v_pTypeParamElem>
//Single-struct values with owning member slots — the same member-wise
//drain as their list forms above (pTargetDecl is resolver-owned and
//null on every discard path, so it is left alone).
%destructor { if ($$) delete $$->pTarget; delete $$; } <v_pTypeConstraint>
%destructor { if ($$) { delete $$->pKey; delete $$->pValue; } delete $$; } <v_pInitEntry>
%destructor { if ($$) { delete $$->pType; delete $$->pValueExpr; } delete $$; } <v_pLambdaParam>
%destructor { if ($$) { for (auto &d : *$$) { delete d.pInitExpr; delete d.pArraySize; if (d.pCtorArgs) { for (auto *p : *d.pCtorArgs) delete p; delete d.pCtorArgs; } } } delete $$; } <v_pLocalDeclList>
%destructor { delete $$; } <*>

%printer { fprintf (yyoutput, "%d", $$); } <v_Int>
%printer { fprintf (yyoutput, "%lld", (long long)$$); } <v_Long>
%printer { fprintf (yyoutput, "%llu", (unsigned long long)$$); } <v_ULong>
%printer { fprintf (yyoutput, "%g", $$); } <v_Float>
%printer { fprintf (yyoutput, "%g", $$); } <v_Double>
%printer { fprintf (yyoutput, "%u", $$); } <v_AccessType>
%printer { fprintf (yyoutput, "%llu", (unsigned long long)$$); } <v_NodeFlags>
%printer { fprintf (yyoutput, "\"%s\"", $$->c_str()); } <v_pStr>
%printer { fprintf (yyoutput, "&%p", (void*)$$); } <*>

/*declare nonterminals */
%type <v_AccessType>    		AccessType
%type <v_AccessType>			AccessTypeNonEmpty
%type <v_AccessType>			AccessTypeEmpty
%type <v_NodeFlags>    			NodeFlag
%type <v_NodeFlags>				NodeFlagsNonEmpty
%type <v_pNameExpr>				NameExpr
%type <v_pFieldExpr>				Type TypeArg QualifiedType HeadType ParenHeadType TypeName ImplementsName BaseName ConstraintName
%type <v_pFieldExpr>				AsGenericTarget
%type <v_pFieldExpr>				QualifiedGenericReceiver
%type <v_pFieldExpr>				TypeRef FuncTypeArg
%type <v_pFieldExprVec>			TypeList FuncTypeList
%type <v_pIdentifierExpr>		IdentifierExpr
%type <v_pInvokeExpr>			InvokeExpr
%type <v_pMemberExpr>			MemberExpr
%type <v_pUsing>				Using
%type <v_pUsingList>			UsingList
%type <v_pImportList>			ImportList
%type <v_pImportSpec>			ImportPath ImportTail
%type <v_pField>				NamespaceMember
%type <v_pField>				TopModuleVar
%type <v_pContracts> Contracts LoopClauses
%type <v_pField> RawClassMember RawInterfaceMember
%type <v_pFunction> RawEnumMethod
%type <v_pSyntaxNode>			TopItem
%type <v_pSyntaxNodeVec>		TopMemberList
%type <v_pFormalParam>			FormalParam
%type <v_pFormalParamList>		FormalParamList
%type <v_pExpression>			Expression ParenthesesExpr LiteralExpr SubscriptExpr StringExpr InterpBody
%type <v_pExpressionList>		ConcreteParamList RetiredInitArgList SubscriptItemList
%type <v_pExpression>			ConcreteParam RetiredInitArg BracedInitExpr SubscriptItem
%type <v_pExpression>			SliceItem SliceHead SliceStop SliceStepOpt SliceStep
%type <v_pInitEntryList>		InitEntries InitEntryList
%type <v_pInitEntry>			InitEntry
%type <v_pLambdaParamList>		InnerList ParenPrefix
%type <v_pLambdaParam>			InnerListElem
%type <v_pExpression>			LambdaExpr
%type <v_pFunction>				TopBareFunc TopModFunc TopBareHeader TopModHeader TopGenericBareHeader TopGenericModHeader
%type <v_pParagraph>			Paragraph DefaultCase FunctionBodyOrSemi
%type <v_pStatementList>		StatementList
%type <v_pStatement>			Statement ReturnStmt InvokeStmt LocalDeclStmt DeclLocalConst AssignStmt CompoundAssignStmt AssertStmt SubscriptAssignStmt IfStmt WhileStmt InitFor FiniFor TryStmt ThrowStmt SuperCallStmt FinallyClauseOpt
%type <v_pForStmt>		ForStmt
%type <v_pForeachStmt>	ForeachStmt
%type <v_pCatchClause>		CatchClause
%type <v_pCatchClauseList>	CatchClauseList
%type <v_pCatchTypeList>		CatchTypeList
%type <v_pExpression>		WhenClauseOpt
%type <v_pDeferStmt>			DeferStmt
%type <v_pDoStmt>		DoStmt
%type <v_pSwitchStmt>	SwitchStmt
%type <v_pExpressionList>	CaseLabelList
%type <v_pCaseClause>	CaseClause
%type <v_pCaseClauseList>	CaseClauseList
%type <v_pBreakStmt>		BreakStmt
%type <v_pContinueStmt>	ContinueStmt
%type <v_pLocalDeclList>		LocalDeclList
%type <v_pEnumDecl>			EnumDecl
%type <v_pEnumDecl>			EnumDeclCore
%type <v_pEnumMember>		EnumMember
%type <v_pEnumMemberList>	EnumMemberList
%type <v_pEnumMethodList>	EnumMethodSection EnumMethodList
%type <v_pFunction>		EnumMethod
%type <v_pStructDecl>		StructDecl
%type <v_pStructDecl>		StructDeclCore
%type <v_pStructField>		StructField
%type <v_pField>			StructMember
%type <v_pFunction>		StructCtor
%type <v_pStructMemberList>	StructMemberList
%type <v_pClassDecl>		ClassDecl
%type <v_pClassDecl>		ClassDeclCore
%type <v_pTypeParamList>		TypeParamsOpt TypeParams TypeParamRests
%type <v_pTypeParamElem>		TypeParam
%type <v_pConstraintList>	ConstraintOpt TypeConstraintList
%type <v_pTypeConstraint>	TypeConstraint
%type <v_pInterfaceDecl>	InterfaceDecl
%type <v_pInterfaceDecl>	InterfaceDeclCore
%type <v_pNameExprList>		ImplementsOpt NameList
%type <v_pClassMemberList>	InterfaceMemberList
%type <v_pField>			InterfaceMember
%type <v_pField>			ClassMember
%type <v_pClassMemberList>	ClassMemberList
%type <v_pFieldExpr>			ClassInheritOpt

%start CompileUnit

/*declare tokens */
%token <v_Char>		TT_Char
%token <v_pStr>		TT_Identifier
%token <v_pStr>		TT_String /*Note: TT_String is not KT_String */
%token <v_pStr>		TT_StringPiece
%token				OT_InterpStart OT_InterpEnd
%token <v_pStr>		OT_InterpStringEnd
%token <v_Int>		TT_Int
%token <v_Long>		TT_Long
%token <v_ULong>	TT_ULong
%token <v_Float>	TT_Float
%token <v_Double>	TT_Double
%token TT_Comment	TT_Error

/*keyword type */
/*NOTE: keyword tokens KT_Bool..KT_When must stay one contiguous
  block -- nide's SyntaxHighlighter colors the whole [KT_Bool, KT_When]
  number range as keywords. */
%token KT_Bool
%token KT_As
%token KT_Is
%token KT_Assert
%token KT_Break
%token KT_Byte
%token KT_Case
%token KT_Catch
%token KT_Char
%token KT_Class
%token KT_Const
%token KT_Continue
%token KT_Do
%token KT_Default
%token KT_Defer
%token KT_Double
%token KT_Else
%token KT_Enum
%token KT_False
%token KT_Finally
%token KT_Float
%token KT_For
%token KT_Foreach
%token KT_Func
%token KT_If
%token KT_Implements
%token KT_Import
%token KT_In
%token KT_Int
%token KT_Interface
%token KT_Long
%token KT_Native
%token KT_Null
%token KT_Number
%token KT_Ordered
%token KT_Out
%token KT_Private
%token KT_Protected
%token KT_Public
%token KT_Return
%token KT_Short
%token KT_Static
%token KT_String
%token KT_Struct
%token KT_Super
%token KT_Switch
%token KT_This
%token KT_Throw
%token KT_True
%token KT_Try
%token KT_TypeName
%token KT_Ubyte
%token KT_Uint
%token KT_ULong
%token KT_Ushort
%token KT_Using
%token KT_Virtual
%token KT_Override
%token KT_Void
%token KT_While
%token KT_When

/*double-character operator type */
//v0.15.0.f3: the lexer swaps this token for '(' only when a class
//body's `Type name (` cannot open a formal list (see
//ScriptScanner::RetiredInitParenthesis); the member arm keyed on it
//reports the retired direct-initialization spelling.
%token OT_RetiredInitOpen

%token OT_LSH
%token OT_RSH
%token OT_LSHS
%token OT_RSHS
%token OT_LE
%token OT_GE
%token OT_NE
%token OT_EQ
%token OT_Arrow
%token OT_AND
%token OT_OR
%token OT_MODS
%token OT_BANDS
%token OT_MULS
%token OT_INCS
%token OT_DECS
%token OT_DIVS
%token OT_BORS
%token OT_BXORS
%token OT_Brackets
%token <v_Int>	OT_BracketsND
%token OT_TypeLt

//v0.13.20 Task 10: the default(Type) expression shares its leading
//token with the switch default-case label, so the two can collide in
//a statement continuation state after a case body (state: CaseClause
//complete, KT_Default on the lookahead — shift would open the
//expression, reduce would close the clause). Give the two label
//families' final terminal ':' a precedence just above KT_Default:
//every clause rule ending in ':' then reduces on a KT_Default
//lookahead instead of shifting the expression, while every other
//shift state (statement starts, expression continuations) keeps the
//bison default — the tokens lead no operator production, so no
//existing expression or declaration behavior changes.
%nonassoc KT_Default
%nonassoc ':'

%nonassoc P_Then
%nonassoc KT_Else

// Shift '<' and '.' into a cast target; lambda bodies consume operators greedily.
%precedence P_TypePrefix
%precedence OT_Arrow
%right OT_BXORS OT_BORS OT_DIVS OT_DECS OT_INCS OT_MULS OT_BANDS OT_MODS
%left OT_OR
%left OT_AND
%left '|'
%left '^'
%left '&'
%left OT_EQ OT_NE KT_Is
%left OT_GE '>' OT_LE '<'
%left OT_RSH OT_LSH OT_GluedGt
%left '-' '+'
%left '/' '*' '%'
%right '~' P_Minus '!'
%left KT_As

%nonassoc P_NonMember
%left '.' '['
%nonassoc P_Field
%nonassoc '(' ')'
%nonassoc P_ClassMethod
%nonassoc P_ClassField

%code provides {

#include "TranslationUnit.h"
#include "BuildEnvironment.h"
#include "Utils.h"

#ifndef YY_USER_DEFS_
#define YY_USER_DEFS_

namespace nlang
{

typedef yyscan_t NScanInfo;
typedef YYSTYPE NToken;
static_assert(std::is_trivially_copyable_v<NToken>);

} //namespace nlang

void yyerror(YYLTYPE *loc, nlang::ScriptParser&, yyscan_t, const char *s, ...);

extern int yylex \
    (YYSTYPE *yylval_param, YYLTYPE *yylloc_param, yyscan_t yyscanner);


#endif //YY_USER_DEFS_

}

%%

CompileUnit:	ImportList UsingList TopMemberList {
						//v0.9.1 script mode: split top-level items into unit members (functions
						//and type declarations) and script statements. The statement paragraph is
						//later wrapped into a synthesized int main() by ModuleBuilder (D2).
						//v0.13.13b D-1: module variables form the third lane — neither
						//flat unit members (that would seat them in the bare-name
						//function/type tables) nor script statements (a pure-variable
						//file must lose its script entry through the empty-paragraph
						//skip in SynthesizeScriptEntries). They move into one hidden
						//holder class per unit: a $-prefixed name (outside the user
						//identifier charset, so zero collision surface) from a build-wide
						//counter (the module index is not assigned yet while parsing
						//runs; several parser instances share the sequence — see
						//ScriptParser::NextModuleHolderIndex). The class name is the
						//consumption-side identity (NCU carries no extra flag byte).
						TranslationUnit *pTransUnit = parser.TransUnit();
						PtrList<SnField>* pMembers = new PtrList<SnField>();
						PtrList<SnStatement>* pStmts = new PtrList<SnStatement>();
						PtrList<SnField>* pVars = new PtrList<SnField>();
						for (nlang::SyntaxNode* pItem : *$3)
						{
							if (nlang::IsUnitMemberKind(pItem->Kind()))
								pMembers->push_back(static_cast<SnField*>(pItem));
							else if (pItem->Kind() == NK_ClassField
								&& static_cast<SnField*>(pItem)
									->ContainFlags(NF_ModuleVar))
								pVars->push_back(static_cast<SnField*>(pItem));
							else
								pStmts->push_back(static_cast<SnStatement*>(pItem));
						}
						if (!pVars->empty())
						{
							auto *pHolder = new SnClassDecl(new std::string(
								"$mod_" + std::to_string(
									parser.NextModuleHolderIndex())),
								nullptr, pVars, @3);
							pHolder->AddFlags(NF_ModuleHolder | NF_Generated);
							pMembers->push_back(pHolder);
						}
						else
							delete pVars;
						pTransUnit->Init($2, pMembers, @3);
						pTransUnit->SetImports($1);
						if (!pStmts->empty())
							pTransUnit->SetScriptParagraph(new SnParagraph(pStmts, @3));
						else
							delete pStmts;
						delete $3;
					} ;

ImportList:	ImportList KT_Import ImportTail ';' {
						$1->push_back(*($3));
						delete $3;
						$$ = $1;
					} |
					ImportList KT_Import TT_String ';' {
						//The string form is removed. Keep the production so the
						//diagnostic names the mistake instead of a generic
						//syntax error.
						parser.Log(CLL_Error, @3,
							"String import is removed. Use "
							"'import <module>;' with an identifier path.");
						delete $3;
						$$ = $1;
					} |
					{
						/*on empty */
						$$ = new std::vector<ImportSpec>();
					} ;

ImportTail:	ImportPath {
						$$ = $1;
					} |
					ImportPath '.' '*' {
						$1->wildcard = true;
						$$ = $1;
					} ;

ImportPath:	TT_Identifier {
						$$ = new ImportSpec();
						$$->segments.push_back(*($1));
						delete $1;
					} |
					ImportPath '.' TT_Identifier {
						$1->segments.push_back(*($3));
						delete $3;
						$$ = $1;
					} ;

UsingList:	UsingList Using {
					$1->push_back($2);
					$$ = $1;
				} |
				{
					/*on empty */
					$$ = new PtrList<SnUsing>();
				} ;

Using:	KT_Using NameExpr ';' {
			   $$ = new SnUsing($2, @2);
			} |
			//Phase 13: type alias form. The NameExpr is the alias name; the
			//Type is the aliased target, expanded at use sites by the TU-level
			//alias pre-pass (runs before translation units are merged).
			KT_Using NameExpr '=' Type ';' {
			   $$ = new SnUsing($2, $4, @2);
			} ;

//v0.9.1 script mode: top-level list mixing declarations and script statements.
TopMemberList:	TopMemberList TopItem {
						if ($2 != nullptr)
							$1->push_back($2);
						$$ = $1;
					} |
					{
						/*on empty */
						$$ = new std::vector<nlang::SyntaxNode*>();
					} ;

Contracts: '@' TT_Identifier '(' Expression ')' {
				$$ = new SnFunction::ContractList();
				AppendContract(parser, *$$, $2, $4, @1);
			} |
			Contracts '@' TT_Identifier '(' Expression ')' {
				$$ = $1;
				AppendContract(parser, *$$, $3, $5, @2);
			} ;

// At file scope the first constructor argument also starts a formal
// parameter. The retirement carrier (Statement -> LocalDeclStmt's
// LocalDeclList arm) finishes the same spellings, so the rejection arms
// rank below it (dprec 2 < Statement's 3): every module-scope
// direct-initialization shape both readings can finish reports the named
// retirement diagnostic the manual and the top-level corpus rows pin
// (v0.16.26 probes: the plain-type, dotted, bare-identifier and
// incomplete-generic spellings all report it; err_top_level_rel_arg is
// the pin that moved with them). The bare rejection survives where the
// statement reading dies first - the closed generic-qualified
// `a.b<int>` shape, whose comparison chain cannot close as an
// expression, keeps it.
RejectedFormal: QualifiedType { delete $1; }
              | IdentifierExpr '<' Type { delete $1; delete $3; } ;

TopItem:    HeadType TT_Identifier '(' RejectedFormal ')' ';' %dprec 2 {
                    parser.Log(CLL_Error, @5, "syntax error");
                    parser.Log(CLL_Error, @1, "Invalid statement.");
                    delete $1; delete $2; $$ = nullptr;
                } |
                HeadType TT_Identifier '(' RejectedFormal ',' ConcreteParamList ')' ';' %dprec 2 {
                    parser.Log(CLL_Error, @5, "syntax error");
                    parser.Log(CLL_Error, @1, "Invalid statement.");
                    delete $1; delete $2;
                    for (auto *pExpr : *$6) delete pExpr;
                    delete $6; $$ = nullptr;
                } |
                Contracts ClassDecl {
                        std::unique_ptr<SnFunction::ContractList> clauses($1);
                        for (const auto& clause : *clauses)
                            if (clause->AssertionMode() != SnAssertStmt::Mode::Invariant)
                                parser.Log(CLL_Error, @1, "Only invariants may annotate classes.");
                        $2->Invariants() = std::move(*clauses);
                        $$ = $2;
                    } |
                    Contracts TopBareFunc {
						AttachContracts(parser, $2, $1, @1);
						$$ = $2;
					} |
					Contracts TopModFunc {
						AttachContracts(parser, $2, $1, @1);
						$$ = $2;
					} |
					NamespaceMember {
						$$ = $1;
					} |
					Statement %dprec 3 {
						$$ = $1;
					} |
					TopBareFunc {
						$$ = $1;
					} |
					TopModFunc %dprec 1 {
						$$ = $1;
					} |
					//v0.13.13b D-1: a file-level variable declaration reads as a
					//module variable (CompileUnit routes the field into the hidden
					//module holder). The shape is the local-declaration statement's
					//spelling; prefer module storage to script locals. No
					//parenthesized arm rides here, so the retired direct-init
					//spellings never compete at this rule (v0.16.26 note: an
					//earlier attempt raised this to 6 on the wrong theory that
					//this rule carried them; the real ruling sits on the
					//RejectedFormal arms above).
					TopModuleVar %dprec 4 {
						$$ = $1;
					} |
					//v0.13.0 D5: bare const-led function shapes parse here so
					//the rejection can name the rule — otherwise the shape
					//rides the statement path and dies at the body or param
					//tokens with a bare syntax error. Top-level only: the
					//in-body `const T p();` zero-argument construction keeps
					//its LocalDeclList reading. The public spellings create an
					//SnFunction and are named by the resolver contract check.
					//Adds one shared-paren conflict state (1 s/r + 2 r/r) of
					//the accepted epsilon family — see the FormalParamList
					//comment and the ledger header counts.
					KT_Const HeadType TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
						parser.Log(CLL_Error, @1,
							"const is not allowed on functions; declare it without const.");
						//This arm is the shape's only surviving parse, so
						//it owns every RHS value; release them here — the
						//parameter list's elements first, then its shell,
						//the head expression and the name spelling
						//(v0.16.27 parse-lifetime settlement).
						delete $2;
						delete $3;
						for (auto *pParam : *$5)
							delete pParam;
						delete $5;
						delete $7;
						$$ = nullptr;
					} |
					KT_Const KT_Void TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
						parser.Log(CLL_Error, @1,
							"const is not allowed on functions; declare it without const.");
						//Same release as the HeadType arm above; $2 is
						//the untyped KT_Void token, so it owns nothing.
						delete $3;
						for (auto *pParam : *$5)
							delete pParam;
						delete $5;
						delete $7;
						$$ = nullptr;
					} ;

// The nullable parameter lists share the empty prefix. A following
// body selects a function; a bare T name(); constructs a value.
TopBareFunc:	TopBareHeader Paragraph {
						$1->Body($2);
						$$ = $1;
					} |
					KT_Func TopBareHeader ';' {
						$2->AddFlags(NF_Abstract);
						$$ = $2;
					} |
					//0.13.1a: the generic spellings ride the same Paragraph /
					//abstract ';' assemblies as the plain header.
					TopGenericBareHeader Paragraph {
						$1->Body($2);
						$$ = $1;
					} |
					KT_Func TopGenericBareHeader ';' {
						$2->AddFlags(NF_Abstract);
						$$ = $2;
					} ;

//0.13.1a: generic free function declarations. A REQUIRED TypeParams
//bracket on arms of its own — NOT the optional TypeParamsOpt the class
//head uses. After `Type name` the '(' lookahead must keep the baseline
//deferred decision between the function-formals reading and the
//constructor-initializer local reading (LocalDeclList shares this state);
//an epsilon bracket there would lose to shift-preference and hijack every
//ordinary function definition into LocalDeclList. The '<'-family
//lookaheads (plain '<' for unknown names, OT_TypeLt for probe-matched
//spellings like `f<T>(`) have no competing derivation in this state.
TopGenericBareHeader:	HeadType TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction(FA_Default, NF_NONE, $1, $2, $5, @1);
							ApplyTypeParams($$, $3);
						} |

						//v0.13.9 phase 3: `T& pick<T>(...)` — the '&' mark rides
						//the return-type node (same convention as the out mark).
						HeadType '&' TT_Identifier TypeParams '(' FormalParamList ')' {
							$1->AddFlags(NF_Ref);
							$$ = new SnFunction(FA_Default, NF_NONE, $1, $3, $6, @1);
							ApplyTypeParams($$, $4);
						} |

						KT_Void TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction(FA_Default, NF_NONE | NF_ExplicitVoid, nullptr, $2, $5, @1);
							ApplyTypeParams($$, $3);
						} ;

TopBareHeader:	HeadType TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction(FA_Default, NF_NONE, $1, $2, $4, @1);
					} |

					//v0.13.9 phase 3: `int& f()` — inline '&' arm; the mark
					//rides the return-type node.
					HeadType '&' TT_Identifier '(' FormalParamList ')' {
						$1->AddFlags(NF_Ref);
						$$ = new SnFunction(FA_Default, NF_NONE, $1, $3, $5, @1);
					} |

					KT_Void TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction(FA_Default, NF_NONE | NF_ExplicitVoid, nullptr, $2, $4, @1);
					} ;

//Modifier-led top-level function. The modifier slot never derives empty:
//(A,empty) enters on a literal access keyword, (empty,F) on a flag keyword
//(the AccessType epsilon reduces only on flag lookaheads, none of which
//starts a statement), (A,F) on both.
TopModFunc:	TopModHeader FunctionBodyOrSemi {
						if ($2 == nullptr)
							$1->AddFlags(NF_Abstract);
						else
							$1->Body($2);
						$$ = $1;
					} |
					TopGenericModHeader FunctionBodyOrSemi {
						if ($2 == nullptr)
							$1->AddFlags(NF_Abstract);
						else
							$1->Body($2);
						$$ = $1;
					} ;

//Generic variants of the modifier-led header — same matrix, required
//TypeParams bracket, same reasoning as TopGenericBareHeader above.
//v0.13.9 phase 3: each type-slot arm gains an inline-'&' twin (`static
//int& f()`, `static T& pick<T>(...)`); the mark rides the type node.
//KT_Void keeps no twin: `void&` is structurally meaningless.
TopGenericModHeader:	AccessTypeNonEmpty HeadType TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction($1, NF_NONE, $2, $3, $6, @2);
							ApplyTypeParams($$, $4);
						} |
						AccessTypeNonEmpty HeadType '&' TT_Identifier TypeParams '(' FormalParamList ')' {
							$2->AddFlags(NF_Ref);
							$$ = new SnFunction($1, NF_NONE, $2, $4, $7, @2);
							ApplyTypeParams($$, $5);
						} |
						AccessTypeNonEmpty KT_Void TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction($1, NF_NONE | NF_ExplicitVoid, nullptr, $3, $6, @2);
							ApplyTypeParams($$, $4);
						} |
						AccessTypeEmpty NodeFlagsNonEmpty HeadType TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction($1, $2, $3, $4, $7, @3);
							ApplyTypeParams($$, $5);
						} |
						AccessTypeEmpty NodeFlagsNonEmpty HeadType '&' TT_Identifier TypeParams '(' FormalParamList ')' {
							$3->AddFlags(NF_Ref);
							$$ = new SnFunction($1, $2, $3, $5, $8, @3);
							ApplyTypeParams($$, $6);
						} |
						AccessTypeEmpty NodeFlagsNonEmpty KT_Void TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $7, @3);
							ApplyTypeParams($$, $5);
						} |
						AccessTypeNonEmpty NodeFlagsNonEmpty HeadType TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction($1, $2, $3, $4, $7, @3);
							ApplyTypeParams($$, $5);
						} |
						AccessTypeNonEmpty NodeFlagsNonEmpty HeadType '&' TT_Identifier TypeParams '(' FormalParamList ')' {
							$3->AddFlags(NF_Ref);
							$$ = new SnFunction($1, $2, $3, $5, $8, @3);
							ApplyTypeParams($$, $6);
						} |
						AccessTypeNonEmpty NodeFlagsNonEmpty KT_Void TT_Identifier TypeParams '(' FormalParamList ')' {
							$$ = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $7, @3);
							ApplyTypeParams($$, $5);
						} ;

TopModHeader:	AccessTypeNonEmpty HeadType TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction($1, NF_NONE, $2, $3, $5, @2);
					} |
					AccessTypeNonEmpty HeadType '&' TT_Identifier '(' FormalParamList ')' {
						$2->AddFlags(NF_Ref);
						$$ = new SnFunction($1, NF_NONE, $2, $4, $6, @2);
					} |
					AccessTypeNonEmpty KT_Void TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction($1, NF_NONE | NF_ExplicitVoid, nullptr, $3, $5, @2);
					} |
					AccessTypeEmpty NodeFlagsNonEmpty HeadType TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction($1, $2, $3, $4, $6, @3);
					} |
					AccessTypeEmpty NodeFlagsNonEmpty HeadType '&' TT_Identifier '(' FormalParamList ')' {
						$3->AddFlags(NF_Ref);
						$$ = new SnFunction($1, $2, $3, $5, $7, @3);
					} |
					AccessTypeEmpty NodeFlagsNonEmpty KT_Void TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $6, @3);
					} |
					AccessTypeNonEmpty NodeFlagsNonEmpty HeadType TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction($1, $2, $3, $4, $6, @3);
					} |
					AccessTypeNonEmpty NodeFlagsNonEmpty HeadType '&' TT_Identifier '(' FormalParamList ')' {
						$3->AddFlags(NF_Ref);
						$$ = new SnFunction($1, $2, $3, $5, $7, @3);
					} |
					AccessTypeNonEmpty NodeFlagsNonEmpty KT_Void TT_Identifier '(' FormalParamList ')' {
						$$ = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $6, @3);
					} ;

//v0.9.1: epsilon-only access slot for the (empty,F) header arm. Keeps flag
//keywords out of the classic AccessType follow set (they would collide
//with AccessTypeNonEmpty as a same-string double derivation).
AccessTypeEmpty:	{ $$ = FA_Default; } ;

AccessTypeNonEmpty:	KT_Private { $$ = FA_Private; } |
					KT_Protected { $$ = FA_Protected; } |
					KT_Public { $$ = FA_Public; } ;

NodeFlagsNonEmpty:	NodeFlagsNonEmpty NodeFlag {
						const NodeBits toAdd = $2;
						if (($1 & toAdd) != 0)
						{
							parser.Log(CLL_Error, @2, "Duplicate modifier \"%s\".",
								NodeFlagInfo::NameOf(toAdd));
							$$ = $1;
						}
						else
							$$ = $1 | toAdd;
					} |
					NodeFlag {
						$$ = $1;
					} ;

//File-top member table; the container is the file's own package (the
//path-derived unit — Phase 5 removed the `namespace` shell syntax).
NamespaceMember:	EnumDecl {
							$$ = $1;
						} |
						StructDecl {
							$$ = $1;
						} |
						ClassDecl {
							$$ = $1;
						} |
						InterfaceDecl {
							$$ = $1;
						} ;

FormalParamList:	FormalParamList ',' FormalParam {
							if ($1->empty())
							{
								parser.Log(CLL_Error, @1, "Unexpected ',' in a param list.");
								delete $3;
							}
							else
								$1->push_back($3);
							$$ = $1;
						} |
						FormalParam {
							$$ = new PtrList<SnFormalParam>();
							$$->push_back($1);
						} |
						{
							/*on empty */
							$$ = new PtrList<SnFormalParam>();
							} ;

FormalParam:	NodeFlagsNonEmpty TypeRef TT_Identifier '=' Expression {
						$$ = new SnFormalParam($1, $2, $3, $5, @1);
						$$->SetNameLocation(@3);
					} |
					NodeFlagsNonEmpty TypeRef TT_Identifier {
						$$ = new SnFormalParam($1, $2, $3, nullptr, @1);
						$$->SetNameLocation(@3);
					} |
					/*v0.9.1: bare arms. Type must open the production so a
					 * dot-before-Type item lives in the shared paren state;
					 * without it the epsilon suppression kills "int f(int x)".
					 * v0.13.9 phase 3: TypeRef — the arms also accept the
					 * reference '&' mark (`int& v`); the out arms below keep
					 * plain Type, so `out int& v` stays a syntax error.*/
					TypeRef TT_Identifier '=' Expression {
						$$ = new SnFormalParam(NF_NONE, $1, $2, $4, @1);
						$$->SetNameLocation(@2);
					} |
					TypeRef TT_Identifier {
						$$ = new SnFormalParam(NF_NONE, $1, $2, nullptr, @1);
						$$->SetNameLocation(@2);
					} |
					/* Phase 9e: out parameter. v0.13.9 phase 4: diagnostic
					 * anchor only — ResolveFunctionFormals reports the
					 * retirement for every NF_Out formal. No default-value
					 * form exists, so `out T x = d` stays a syntax error. */
					NodeFlagsNonEmpty KT_Out Type TT_Identifier {
						$$ = new SnFormalParam($1, $3, $4, nullptr, @2);
						$$->AddFlags(NF_Out);
					} |
					KT_Out Type TT_Identifier {
						$$ = new SnFormalParam(NF_NONE, $2, $3, nullptr, @1);
						$$->AddFlags(NF_Out);
					} ;

Paragraph:	'{' StatementList '}' {
					$$ = new SnParagraph($2, @$);
				} ;

//v0.13.13b D-1 (module variables): `[private|protected|public] [modifiers]
//Type IDENT ['=' Expression] ';'` at file level. The modifier matrix follows
//TopModHeader's AccessTypeEmpty/AccessTypeNonEmpty split so the access slot
//and the flag keywords keep separate derivations (see AccessTypeEmpty's
//comment); the type slot reuses HeadType — the statement-head twin — not
//Type: the file-level cores already carry the function-header items (all
//HeadType-based except the dedicated KT_Void arms), and a Type slot would
//add the `NameExpr: IdentifierExpr` twin reduce to the shared identifier
//states, whose reduce/reduce tie (lower rule number) picks NameExpr and
//starves every modifier-led non-void header (the 2026-11-29 thread.n
//regression: `native bool isFailed(` died at the '('. HeadType covers
//every value-type spelling (primitives ride IdentifierExpr; named,
//generic, func, qualified and array spellings have their own arms) and
//excludes void exactly as a local declaration does — `void q;` stays a
//syntax error. The field shape otherwise mirrors the class-field arms.
//NF_Static is always set — a module variable reuses the class-static-field
//machinery (slot, lazy init, OP_LoadStatic/StoreStatic) wholesale, which
//makes a spelled `static` a redundant flag — and NF_ModuleVar marks the
//routing/conflict/resolution arm. const rides the flags and takes effect;
//virtual/native are rejected by the action. static/const spellings take
//dedicated keyword arms (see the comment at their head): the ε +
//NodeFlagsNonEmpty derivation loses the shift/reduce against the statement
//arms that share those two keywords, while native/virtual and the
//access-qualified modifier-led forms have no statement rival and stay on
//it. The '&' declarator and
//comma-separated multi-declarator lists stay on the statement path (no new
//arm derives the comma). These rules precede the statement family so the
//top-level reduce/reduce ties name the module-variable reading; inside
//function bodies the statement states are reached from a different item-set
//core and keep the local-declaration reading.
//Default access: the arms with no spelled access modifier pass
//FA_Public, not FA_Default. A module variable is a namespace-level
//member that merely rides the synthesized holder class, and
//OnAddedToParent resolves FA_Default by the parent's kind — under the
//holder it would take the class-member private default, silently
//diverging from the module's public-by-default surface. The spelled
//private/protected/public opt-outs stay on the AccessTypeNonEmpty arms.
TopModuleVar:	HeadType TT_Identifier ';' {
					$$ = new SnClassField($1, $2, FA_Public, @1);
					$$->AddFlags(NF_Static | NF_ModuleVar);
				} |
				HeadType TT_Identifier '=' Expression ';' {
					$$ = new SnClassField($1, $2, FA_Public, @1, $4);
					$$->AddFlags(NF_Static | NF_ModuleVar);
				} |
				AccessTypeNonEmpty HeadType TT_Identifier ';' {
					$$ = new SnClassField($2, $3, $1, @1);
					$$->AddFlags(NF_Static | NF_ModuleVar);
				} |
				AccessTypeNonEmpty HeadType TT_Identifier '=' Expression ';' {
					$$ = new SnClassField($2, $3, $1, @1, $5);
					$$->AddFlags(NF_Static | NF_ModuleVar);
				} |
				//Dedicated static/const arms. `static`/`const` are also the
				//lead keywords of the top-level statement arms (the
				//LocalDeclStmt family), so in the file-level core those two
				//lookaheads are a shift/reduce that the ε-reduce opening
				//the flag slot loses — bison shifts, the module reading
				//needs its own shift path to survive. A module variable is
				//not a statement, so TopItem's default cannot pick it; the
				//arms carry the keywords directly and let the same
				//shift-default decide the terminators, exactly like the
				//bare arms above: in the states after `static`/`const` +
				//HeadType + identifier the ';'/'=' shifts toward these arms
				//beat the pending LocalDeclList reduces, while ','-lists,
				//'&' declarators and sized declarators have no arm here and
				//keep the statement reading. `const` keeps the D5
				//function-header arm's `'('` shift untouched (a header
				//diverges from these arms at the `'('`).
				KT_Static HeadType TT_Identifier ';' %dprec 2 {
					$$ = new SnClassField($2, $3, FA_Public, @1);
					$$->AddFlags(NF_Static | NF_ModuleVar);
				} |
				KT_Static HeadType TT_Identifier '=' Expression ';' %dprec 2 {
					$$ = new SnClassField($2, $3, FA_Public, @1, $5);
					$$->AddFlags(NF_Static | NF_ModuleVar);
				} |
				KT_Static KT_Const HeadType TT_Identifier ';' %dprec 2 {
					$$ = new SnClassField($3, $4, FA_Public, @1);
					$$->AddFlags(NF_Static | NF_Const | NF_ModuleVar);
				} |
				KT_Static KT_Const HeadType TT_Identifier '=' Expression ';' %dprec 2 {
					$$ = new SnClassField($3, $4, FA_Public, @1, $6);
					$$->AddFlags(NF_Static | NF_Const | NF_ModuleVar);
				} |
				KT_Const HeadType TT_Identifier ';' %dprec 2 {
					$$ = new SnClassField($2, $3, FA_Public, @1);
					$$->AddFlags(NF_Static | NF_Const | NF_ModuleVar);
				} |
				KT_Const HeadType TT_Identifier '=' Expression ';' %dprec 2 {
					$$ = new SnClassField($2, $3, FA_Public, @1, $5);
					$$->AddFlags(NF_Static | NF_Const | NF_ModuleVar);
				} |
				AccessTypeEmpty NodeFlagsNonEmpty HeadType TT_Identifier ';' %dprec 1 {
					RejectModuleVarModifiers(parser, $2, @2);
					$$ = new SnClassField($3, $4, FA_Public, @1);
					$$->AddFlags($2 | NF_Static | NF_ModuleVar);
				} |
				AccessTypeEmpty NodeFlagsNonEmpty HeadType TT_Identifier '=' Expression ';' %dprec 1 {
					RejectModuleVarModifiers(parser, $2, @2);
					$$ = new SnClassField($3, $4, FA_Public, @1, $6);
					$$->AddFlags($2 | NF_Static | NF_ModuleVar);
				} |
				AccessTypeNonEmpty NodeFlagsNonEmpty HeadType TT_Identifier ';' {
					RejectModuleVarModifiers(parser, $2, @2);
					$$ = new SnClassField($3, $4, $1, @1);
					$$->AddFlags($2 | NF_Static | NF_ModuleVar);
				} |
				AccessTypeNonEmpty NodeFlagsNonEmpty HeadType TT_Identifier '=' Expression ';' {
					RejectModuleVarModifiers(parser, $2, @2);
					$$ = new SnClassField($3, $4, $1, @1, $6);
					$$->AddFlags($2 | NF_Static | NF_ModuleVar);
				} ;

LoopClauses: '@' TT_Identifier '(' Expression ')' {
                    $$ = new SnFunction::ContractList();
                    AppendLoopClause(parser, *$$, $2, $4, @1);
                } |
                LoopClauses '@' TT_Identifier '(' Expression ')' {
                    $$ = $1;
                    AppendLoopClause(parser, *$$, $3, $5, @2);
                } ;

StatementList: StatementList LoopClauses WhileStmt {
                        std::unique_ptr<SnFunction::ContractList> clauses($2);
                        for (auto &clause : *clauses) $1->push_back(clause.release());
                        $1->push_back($3);
                        $$ = $1;
                    } |
                    StatementList LoopClauses ForStmt {
                        std::unique_ptr<SnFunction::ContractList> clauses($2);
                        for (auto &clause : *clauses) $1->push_back(clause.release());
                        $1->push_back($3);
                        $$ = $1;
                    } |
                    StatementList '@' KT_Assert '(' Expression ')' ';' {
						$1->push_back(new SnAssertStmt($5, @2, SnAssertStmt::Mode::Verify));
						$$ = $1;
					} |
					StatementList Statement {
						if ($2 != nullptr)
							$1->push_back($2);
						$$ = $1;
					} |
					{
						//on empty
						$$ = new PtrList<SnStatement>();
					} ;

Statement:	';' {
					parser.Log(CLL_Warn, @1, "Empty statement will be ignored.");
					$$ = nullptr;
				} |
				ReturnStmt {
					$$ = $1;
				} |
				InvokeStmt %dprec 2 {
					$$ = $1;
				} |
				LocalDeclStmt %dprec 2 {
					$$ = $1;
				} |
				DeclLocalConst {
					$$ = $1;
				} |
				AssignStmt {
					$$ = $1;
				} |
				CompoundAssignStmt {
					$$ = $1;
				} |
				AssertStmt {
					$$ = $1;
				} |
				SubscriptAssignStmt {
					$$ = $1;
				} |
				IfStmt {
					$$ = $1;
				} |
				WhileStmt {
					$$ = $1;
				} |
				DoStmt {
					$$ = $1;
				} |
				ForStmt {
					$$ = $1;
				} |
				ForeachStmt {
					$$ = $1;
				} |
				SwitchStmt {
					$$ = $1;
				} |
				BreakStmt {
					$$ = $1;
				} |
				ContinueStmt {
					$$ = $1;
				} |
				TryStmt {
					$$ = $1;
				} |
				ThrowStmt {
					$$ = $1;
				} |
				SuperCallStmt {
					$$ = $1;
				} |
				DeferStmt {
					$$ = $1;
				} |
				//v0.13.13a D-3: a call on a general callee expression as a
				//statement (`fns[0](1);`, `mk(1)(2);`). Named call
				//statements never reach this arm: after an `InvokeExpr`
				//the ';' shifts into the InvokeStmt arms (conflict ②,
				//shift wins), so they keep their existing shape. Only a
				//call may stand as a statement — a bare value expression
				//(`g;`) still fails, now with an exact diagnosis.
				Expression ';' %dprec 1 {
					if ($1->Kind() != NK_InvokeExpr)
					{
						parser.Log(CLL_Error, @1,
							"only a call can be an expression statement.");
						delete $1;
						$$ = nullptr;
					}
					else
						$$ = new SnInvokeStmt(
							static_cast<SnInvokeExpr *>($1), @1);
				} |
				Paragraph {
					$$ = $1;
				} |
				error ';'
				{
					parser.Log(CLL_Error, @1, "Invalid statement.");
					parser.Scanner().ClearGenericDepth();
					$$ = nullptr;
				} ;

ReturnStmt: KT_Return Expression ';' {
					$$ = new SnReturnStmt($2, @1);
				} |
				//0.9.0: bare brace return — the enclosing function's return
				//type is the init list's target (resolver-side inference).
				KT_Return BracedInitExpr ';' {
					$$ = new SnReturnStmt($2, @1);
				} |
				//Void support: bare `return;` for early exit from void functions.
				KT_Return ';' {
					$$ = new SnReturnStmt(nullptr, @1);
				} ;

InvokeStmt: InvokeExpr ';' { $$ = new SnInvokeStmt($1, @1); } |
				MemberExpr ';' { $$ = new SnInvokeStmt($1, @1); } |
				//v0.13.14 (T6): the generic-receiver statement arm —
				//`wide<int>(7);` and `lib.identity<int>(7);` at statement
				//scope. The shape is the constructor-call spelling the
				//Expression arm parses (SnNewExpr carrying the explicit
				//type-argument head and the span bytes); the resolver's
				//generic-call pre-pass rewrites it to the invoke the user
				//wrote, and a declined rewrite resolves as a discarded
				//construction — the shape split is the resolver's, not
				//the grammar's. A void generic function with no
				//inferable parameter has no other call form, so the
				//statement spelling must parse.
				//LALR: zero conflicts. The ';' shift stands alone in
				//the statement receiver state: every expression
				//context (return, conditions, argument lists) enters
				//the receiver spine through a core without the
				//InvokeStmt item, so its ';' lookaheads ride a
				//different spine; and within this spine no statement
				//rule puts ';' directly after the completed
				//Expression (InvokeStmt takes InvokeExpr and
				//MemberExpr, never a bare Expression), so the
				//Expression reduce never fires on ';'.
				QualifiedGenericReceiver '(' ConcreteParamList ')' ';' {
					auto *pNew = new SnNewExpr($1, $3, @1);
					//The span bytes cover the constructor shape exactly
					//like the Expression arm (through ')') — the
					//comparison rescue and the rewrite probe both read
					//them.
					pNew->SpanText(parser.CaptureSpanText(@1, @4));
					$$ = new SnInvokeStmt(pNew, @1);
				} ;

/*
v0.13.23 (exception surface): `defer <call>;` schedules the call to run
when the enclosing function exits (registration and LIFO execution are
emitted in Tasks 4-5; this task owns the parse shape). The operand
rides the general Expression channel — every D-2-pinned call spelling
(named, member, value-expression like `fns[0](1)` or `(() -> {...})()`,
and the generic receiver `wide<int>(7)`) reaches it through the same
spine the `Expression ';'` statement arm uses — and the shape gate
mirrors that production (see IsDeferrableCall): a bare value or member
access reports the named diagnosis instead of parsing to a no-op
statement. Assignments are not expressions, so `defer x = 1;` stays a
plain syntax error.
	LALR: the ';' shift after the completed Expression stands in the
	state reached only through KT_Defer — a distinct kernel from the
	statement-entry and InvokeStmt states (the reduce items differ), so
	no new shift/reduce decision appears.
*/
DeferStmt:	KT_Defer Expression ';' {
					if (!IsDeferrableCall($2))
					{
						parser.Log(CLL_Error, @1,
							"only a call can be deferred.");
						delete $2;
						$$ = nullptr;
					}
					else
						$$ = new SnDeferStmt($2, @1);
				} ;

/*
Local variable declaration statement.
Phase 9a: `const Type decls;` form marks all locals as const (NF_Const).
*/
LocalDeclStmt: KT_Static HeadType '&' LocalDeclList ';' {
                        parser.Log(CLL_Error, @3, "syntax error");
                        parser.Log(CLL_Error, @1, "Invalid statement.");
                        $$ = new SnLocalDeclStmt($2, $4, @1);
                    } |
                    HeadType '&' OT_Brackets LocalDeclList ';' {
                        parser.Log(CLL_Error, @3, "syntax error");
                        parser.Log(CLL_Error, @1, "Invalid statement.");
                        $$ = new SnLocalDeclStmt($1, $4, @1);
                    } |
                    HeadType LocalDeclList ';' {
						$$ = new SnLocalDeclStmt($1, $2, @1);
					} |
					//v0.13.9 phase 3: reference local declarations. The
					//'&' is an INLINE arm after the head — no wrapper
					//nonterminal — so the post-type state holds only
					//shift actions and never conflicts with the plain
					//declarator or the expression readings. The mark
					//rides the type node; identifier-led heads reach the
					//same shift through the HeadType completion (the
					//accepted reduce/reduce at the statement-head
					//identifier state resolves to it — see the conflict
					//ledger in this file's header).
					HeadType '&' LocalDeclList ';' {
						$1->AddFlags(NF_Ref);
						$$ = new SnLocalDeclStmt($1, $3, @1);
					} |
					KT_Const HeadType LocalDeclList ';' {
						$$ = new SnLocalDeclStmt($2, $3, true, @1);
					} |
					//v0.12.6: static locals and local static constants.
					//Fixed order `static const`; `const static` stays a
					//syntax error. The resolver (StatementResolverDecls)
					//validates placement; slot-backed storage arrives with
					//the static-local tasks.
					KT_Static HeadType LocalDeclList ';' {
						$$ = new SnLocalDeclStmt($2, $3, NF_Static, @1);
					} |
					KT_Static KT_Const HeadType LocalDeclList ';' {
						$$ = new SnLocalDeclStmt($3, $4, NF_Static | NF_Const, @1);
					} ;

//v0.13.9 phase 3 Task 9: the const read-only reference form. The '&'
//rides the type node exactly like the plain reference arm above, and
//the const bit rides the statement — the resolver's write gates key on
//the descriptor's NF_Const, while the binding judgment relaxes its
//const-storage arm for a const binding (RefBindJudgment).
DeclLocalConst:	KT_Const HeadType '&' LocalDeclList ';' {
				$2->AddFlags(NF_Ref);
				$$ = new SnLocalDeclStmt($2, $4, true, @1);
			} ;

LocalDeclList: LocalDeclList ',' TT_Identifier {
						$1->push_back({*$3, nullptr});
						delete $3;
						$$ = $1;
					} |
					LocalDeclList ',' TT_Identifier '=' Expression {
						$1->push_back({*$3, $5});
						delete $3;
						$$ = $1;
					} |
					//0.10.7 D1: brace-init continuation `T a, b = {…};` —
					//the declared type becomes the init list's target
					//(resolver-side inference, same as the first arm).
					LocalDeclList ',' TT_Identifier '=' BracedInitExpr {
						$1->push_back({*$3, $5});
						delete $3;
						$$ = $1;
					} |
					//0.10.7 D1: direct-init continuation `T a, b(args);` —
					//the ctor-arg payload rides the same slot as the first
					//arm; the resolver dispatches per declarator.
					LocalDeclList ',' TT_Identifier '(' RetiredInitArgList ')' {
						parser.Log(CLL_Error, @2,
							"direct initialization is retired; write 'T name = T(args);'.");
						$1->push_back({*$3, nullptr, $5, nullptr});
						delete $3;
						$$ = $1;
					} |
					//0.10.7 D1: zero-argument direct-init continuation
					//`T a, b();` — explicit empty parens (0.9.15 reading).
					LocalDeclList ',' TT_Identifier '(' ')' {
						parser.Log(CLL_Error, @2,
							"direct initialization is retired; write 'T name = T();'.");
						$1->push_back({*$3, nullptr, new PtrList<SnExpression>(), nullptr});
						delete $3;
						$$ = $1;
					} |
					//0.10.7 D1: sized continuation `T a, b[n];` (and the
					//partial-init form). 0.10.7 D2: the size types only
					//its own declarator — siblings keep the head type.
					LocalDeclList ',' TT_Identifier '[' Expression ']' {
						$1->push_back({*$3, nullptr, nullptr, $5});
						delete $3;
						$$ = $1;
					} |
					LocalDeclList ',' TT_Identifier '[' Expression ']' '=' Expression {
						$1->push_back({*$3, $8, nullptr, $5});
						delete $3;
						$$ = $1;
					} |
					//0.10.7 D3: brace form on a sized continuation
					//declarator — parses so the resolver can name the
					//form violation.
					LocalDeclList ',' TT_Identifier '[' Expression ']' '=' BracedInitExpr {
						$1->push_back({*$3, $8, nullptr, $5});
						delete $3;
						$$ = $1;
					} |
					//0.11.3: comma sizes on a continuation declarator
					//get the same named reject as the first one.
					LocalDeclList ',' TT_Identifier '[' Expression
					',' ConcreteParamList ']' {
						parser.Log(CLL_Error, @6,
							"array declarations take one size per "
							"bracket; multi-dimensional arrays use the "
							"creation expression int[2, 3]");
						for (auto* pExpr : *$7)
							delete pExpr;
						delete $7;
						$1->push_back({*$3, nullptr, nullptr, $5});
						delete $3;
						$$ = $1;
					} |
					LocalDeclList ',' TT_Identifier '[' Expression
					',' ConcreteParamList ']' '=' Expression {
						parser.Log(CLL_Error, @6,
							"array declarations take one size per "
							"bracket; multi-dimensional arrays use the "
							"creation expression int[2, 3]");
						for (auto* pExpr : *$7)
							delete pExpr;
						delete $7;
						$1->push_back({*$3, $10, nullptr, $5});
						delete $3;
						$$ = $1;
					} |
					LocalDeclList ',' TT_Identifier '[' Expression
					',' ConcreteParamList ']' '=' BracedInitExpr {
						parser.Log(CLL_Error, @6,
							"array declarations take one size per "
							"bracket; multi-dimensional arrays use the "
							"creation expression int[2, 3]");
						for (auto* pExpr : *$7)
							delete pExpr;
						delete $7;
						$1->push_back({*$3, $10, nullptr, $5});
						delete $3;
						$$ = $1;
					} |
					TT_Identifier '=' Expression {
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, $3});
						delete $1;
					} |
					//0.9.0: bare brace declaration initializer — decomposed
					//into the same AssignStmt as the Expression arm, and the
					//declared type becomes the init list's target.
					TT_Identifier '=' BracedInitExpr {
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, $3});
						delete $1;
					} |
					//0.9.0: direct-init declaration `T name(args);` — the
					//resolver decomposes it into the same tree as
					//`T name = new T(args);`. Single declarator only: the
					//ctor-arg payload attaches to this arm alone.
					TT_Identifier '(' RetiredInitArgList ')' {
						parser.Log(CLL_Error, @2,
							"direct initialization is retired; write 'T name = T(args);'.");
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, nullptr, $3, nullptr});
						delete $1;
					} |
					//0.9.15: zero-argument direct-init `T name();` — the
					//explicit empty-parens arms make ')' a shift instead of
					//the double-epsilon reduce that forced the function
					//header reading; the token after ')' decides.
					TT_Identifier '(' ')' {
						parser.Log(CLL_Error, @2,
							"direct initialization is retired; write 'T name = T();'.");
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, nullptr, new PtrList<SnExpression>(), nullptr});
						delete $1;
					} |
					//0.9.0: C-style sized array declaration `T name[n];`
					//(and the partial-init form `T name[n] = [e1, e2];`).
					//The size rides the pArraySize payload slot; the resolver
					//synthesizes `name = new T[n]` plus one subscript assign
					//per initializer entry. 0.10.7 D2: a size payload types
					//only its own declarator; siblings keep the head type.
					TT_Identifier '[' Expression ']' {
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, nullptr, nullptr, $3});
						delete $1;
					} |
					TT_Identifier '[' Expression ']' '=' Expression {
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, $6, nullptr, $3});
						delete $1;
					} |
					//0.10.7 D3: the brace form parses so the resolver can
					//name the form violation (array initializers keep the
					//bracket form — 0.9.11 D6 single-shape design).
					TT_Identifier '[' Expression ']' '=' BracedInitExpr {
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, $6, nullptr, $3});
						delete $1;
					} |
					//0.11.3: comma sizes parse so the parser can name the
					//C-style form and point at the creation twin. The first
					//size rides the array-size payload (0.10.7 D3 precedent)
					//so the subtree joins the owning AST; the ConcreteParamList
					//is released here — deleting each element frees its whole
					//subtree (ImmutableNodeList ownership), so the reject
					//leaks nothing even in a long-lived host (nide).
					TT_Identifier '[' Expression ',' ConcreteParamList ']' {
						parser.Log(CLL_Error, @4,
							"array declarations take one size per "
							"bracket; multi-dimensional arrays use the "
							"creation expression int[2, 3]");
						for (auto* pExpr : *$5)
							delete pExpr;
						delete $5;
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, nullptr, nullptr, $3});
						delete $1;
					} |
					TT_Identifier '[' Expression ',' ConcreteParamList ']'
					'=' Expression {
						parser.Log(CLL_Error, @4,
							"array declarations take one size per "
							"bracket; multi-dimensional arrays use the "
							"creation expression int[2, 3]");
						for (auto* pExpr : *$5)
							delete pExpr;
						delete $5;
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, $8, nullptr, $3});
						delete $1;
					} |
					TT_Identifier '[' Expression ',' ConcreteParamList ']'
					'=' BracedInitExpr {
						parser.Log(CLL_Error, @4,
							"array declarations take one size per "
							"bracket; multi-dimensional arrays use the "
							"creation expression int[2, 3]");
						for (auto* pExpr : *$5)
							delete pExpr;
						delete $5;
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, $8, nullptr, $3});
						delete $1;
					} |
					TT_Identifier {
						$$ = new std::vector<SnLocalDeclStmt::LocalDecl>();
						$$->push_back({*$1, nullptr});
						delete $1;
					} ;

/*
Assignment statement.
*/
AssignStmt: IdentifierExpr '=' Expression ';' {
					$$ = new SnAssignStmt($1, $3, @1);
				} |
				//0.9.0: bare brace assignment RHS — the LHS's type is the
				//init list's target (resolver-side inference).
				IdentifierExpr '=' BracedInitExpr ';' {
					$$ = new SnAssignStmt($1, $3, @1);
				} |
				MemberExpr '=' Expression ';' {
					$$ = new SnAssignStmt($1, $3, @1);
				} |
				MemberExpr '=' BracedInitExpr ';' {
					$$ = new SnAssignStmt($1, $3, @1);
				} ;

/*
Compound assignment statement (e.g. x += 1).
Phase 9a: left-value is evaluated only once.
0.8.4: bare-subscript lvalues (arr[i] += v) — SubscriptExpr left,
base and index each evaluated exactly once (read-modify-write).
*/
CompoundAssignStmt: IdentifierExpr OT_INCS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Add, $1, $3, @1);
				} |
				IdentifierExpr OT_DECS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Sub, $1, $3, @1);
				} |
				IdentifierExpr OT_MULS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mul, $1, $3, @1);
				} |
				IdentifierExpr OT_DIVS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Div, $1, $3, @1);
				} |
				IdentifierExpr OT_MODS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mod, $1, $3, @1);
				} |
				//0.9.10: shift compound assignment (<<=, >>=). The operator
				//rides the same SnCompoundAssignStmt node; resolver gates and
				//emission join the arithmetic family in later stages.
				IdentifierExpr OT_LSHS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shl, $1, $3, @1);
				} |
				IdentifierExpr OT_RSHS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shr, $1, $3, @1);
				} |
				//v0.13.7: bitwise compound forms (&=, |=, ^=). The operator
				//rides the same SnCompoundAssignStmt node; resolver gates and
				//emission join the compound family in the later stages.
				IdentifierExpr OT_BANDS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitAnd, $1, $3, @1);
				} |
				IdentifierExpr OT_BORS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitOr, $1, $3, @1);
				} |
				IdentifierExpr OT_BXORS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitXor, $1, $3, @1);
				} |
				MemberExpr OT_INCS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Add, $1, $3, @1);
				} |
				MemberExpr OT_DECS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Sub, $1, $3, @1);
				} |
				MemberExpr OT_MULS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mul, $1, $3, @1);
				} |
				MemberExpr OT_DIVS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Div, $1, $3, @1);
				} |
				MemberExpr OT_MODS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mod, $1, $3, @1);
				} |
				MemberExpr OT_LSHS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shl, $1, $3, @1);
				} |
				MemberExpr OT_RSHS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shr, $1, $3, @1);
				} |
				MemberExpr OT_BANDS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitAnd, $1, $3, @1);
				} |
				MemberExpr OT_BORS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitOr, $1, $3, @1);
				} |
				MemberExpr OT_BXORS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitXor, $1, $3, @1);
				} |
				SubscriptExpr OT_INCS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Add, $1, $3, @1);
				} |
				SubscriptExpr OT_DECS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Sub, $1, $3, @1);
				} |
				SubscriptExpr OT_MULS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mul, $1, $3, @1);
				} |
				SubscriptExpr OT_DIVS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Div, $1, $3, @1);
				} |
				SubscriptExpr OT_MODS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mod, $1, $3, @1);
				} |
				SubscriptExpr OT_LSHS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shl, $1, $3, @1);
				} |
				SubscriptExpr OT_RSHS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shr, $1, $3, @1);
				} |
				SubscriptExpr OT_BANDS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitAnd, $1, $3, @1);
				} |
				SubscriptExpr OT_BORS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitOr, $1, $3, @1);
				} |
				SubscriptExpr OT_BXORS Expression ';' {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitXor, $1, $3, @1);
				} ;

/*
Assert statement: assert(cond); - exit(1) on failure.
Phase 9a: simple runtime check.
*/
AssertStmt: KT_Assert '(' Expression ')' ';' {
					$$ = new SnAssertStmt($3, @1);
				} ;

/*
Phase 9d: try/catch statement. Phase 9d-2 adds the optional finally
clause (full Java semantics: finally runs on normal, catch, break/
continue/return, and exception paths).
The try body, each catch body and the finally body are normalized to
paragraphs (WrapBodyParagraph, v0.13.23 D-3): the bare single-statement
spellings are blocks like the braced ones.
CatchClauseList allows zero or more catch clauses (zero is meaningful
only together with finally — `try {} finally {}`; a resolver-stage check
rejects try with neither catches nor finally).
*/
TryStmt: KT_Try Statement CatchClauseList FinallyClauseOpt {
					$$ = new SnTryStmt(WrapBodyParagraph($2, @2), $3, $4, @1);
				} ;

CatchClauseList: /* empty */ {
					$$ = new std::vector<SnCatchClause*>();
				} | CatchClauseList CatchClause {
					$$ = $1;
					if ($2) $$->push_back($2);
				} ;

/*
v0.13.23: `catch (A | B e) when (filter) body`. CatchTypeList keeps the
alternatives in declaration order (a single type rides the same list —
one path, no special case); WhenClauseOpt carries the filter expression
or nullptr. LALR: '|' joins the type-list state only (no existing type
context shifts it), and after ')' the When shift meets no statement
starter (KT_When never opens a Statement), so the empty-arm reduce of
WhenClauseOpt is lookahead-clean.
*/
CatchClause: KT_Catch '(' CatchTypeList TT_Identifier ')' WhenClauseOpt Statement {
					//($6 filter, $7 body) against the ctor's body-before-
					//filter parameter order — the clause reads naturally,
					//the ctor keeps the child registration order stable.
					$$ = new SnCatchClause(*$3, *$4,
						WrapBodyParagraph($7, @7), $6, @1);
					delete $3;
					//The variable name was copied into the clause's
					//by-value member; the token spelling dies here.
					delete $4;
				} ;

CatchTypeList: Type {
					$$ = new std::vector<SnFieldExpr*>();
					$$->push_back($1);
				} | CatchTypeList '|' Type {
					$$ = $1;
					$$->push_back($3);
				} ;

WhenClauseOpt: /* empty */ {
					$$ = nullptr;
				} | KT_When '(' Expression ')' {
					$$ = $3;
				} ;

FinallyClauseOpt: /* empty */ {
					$$ = nullptr;
				} | KT_Finally Statement {
					$$ = WrapBodyParagraph($2, @2);
				} ;

/*
Phase 9d: throw statement. `throw <expr>;` raises the given Exception
instance; `throw;` (no operand) re-raises the in-flight exception of the
enclosing catch handler.
*/
ThrowStmt: KT_Throw Expression ';' {
					$$ = new SnThrowStmt($2, @1);
				} | KT_Throw ';' {
					$$ = new SnThrowStmt(nullptr, @1);
				} ;

/*
Phase 9d-2: super(...) call statement — forwards constructor arguments
to the direct parent class constructor. Legal anywhere inside a user
constructor (not required to be the first statement). Reuses
ConcreteParamList (positional args; named args are rejected by the
resolver).
*/
SuperCallStmt: KT_Super '(' ConcreteParamList ')' ';' {
					$$ = new SnSuperCallStmt(*$3, @1);
					//The statement adopted every argument as a
					//child; the grammar-owned list shell dies
					//here (v0.16.27 parse-lifetime settlement).
					delete $3;
				} ;

/*
Array subscript assignment statement (e.g. arr[i] = value).
v0.12.7 Task 11: rides the unified SubscriptItemList, so slice lvalues
(m[1:3, :] = v) parse here and are rejected by the resolver with the
slice-assignment diagnostic (stores through a slice are not supported
yet — a writable view needs materialization semantics first).
*/
SubscriptAssignStmt: Expression '[' SubscriptItemList ']' '=' Expression ';' {
					$$ = new SnSubscriptAssignStmt($1, $3, $6, @1);
				} |
				//0.9.0: bare brace stored value — the base's element type is
				//the init list's target (resolver-side inference).
				Expression '[' SubscriptItemList ']' '=' BracedInitExpr ';' {
					$$ = new SnSubscriptAssignStmt($1, $3, $6, @1);
				} ;

/*
If/else statement.
*/
//Empty statements and error recovery both yield null. Preserve a required
//then branch even when the parser is recovering from a misplaced annotation.
IfStmt:	KT_If '(' Expression ')' Statement %prec P_Then {
				$$ = new SnIfStmt($3, $5 ? $5 : WrapBodyParagraph(nullptr, @5), nullptr, @1);
			} |
			KT_If '(' Expression ')' Statement KT_Else Statement {
				$$ = new SnIfStmt($3, $5 ? $5 : WrapBodyParagraph(nullptr, @5), $7, @1);
			} ;


/*
While loop statement.
*/
WhileStmt:	KT_While '(' Expression ')' Statement {
					$$ = new SnWhileStmt($3, WrapBodyParagraph($5, @5), @1);
				} ;

/*
Do-while loop statement.
*/
DoStmt:	KT_Do Statement KT_While '(' Expression ')' ';' {
				$$ = new SnDoStmt($5, WrapBodyParagraph($2, @2), @1);
			} ;

/*
For loop statement.
*/
ForStmt:	KT_For '(' InitFor ';' Expression ';' FiniFor ')' Statement {
					$$ = new SnForStmt($3, $5, $7, WrapBodyParagraph($9, @9), @1);
				} ;

InitFor:	{
					/* on empty */
					$$ = nullptr;
				} |
				Type LocalDeclList {
					$$ = new SnLocalDeclStmt($1, $2, @1);
				} |
				InvokeExpr {
					$$ = new SnInvokeStmt($1, @1);
				} |
				IdentifierExpr '=' Expression {
					$$ = new SnAssignStmt($1, $3, @1);
				} ;

FiniFor:	{
					/* on empty */
					$$ = nullptr;
				} |
				InvokeExpr {
					$$ = new SnInvokeStmt($1, @1);
				} |
				IdentifierExpr '=' Expression {
					$$ = new SnAssignStmt($1, $3, @1);
				} |
				IdentifierExpr OT_INCS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Add, $1, $3, @1);
				} |
				IdentifierExpr OT_DECS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Sub, $1, $3, @1);
				} |
				IdentifierExpr OT_MULS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mul, $1, $3, @1);
				} |
				IdentifierExpr OT_DIVS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Div, $1, $3, @1);
				} |
				IdentifierExpr OT_MODS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Mod, $1, $3, @1);
				} |
				//0.9.10: shift compound forms in the for-update slot.
				IdentifierExpr OT_LSHS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shl, $1, $3, @1);
				} |
				IdentifierExpr OT_RSHS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_Shr, $1, $3, @1);
				} |
				IdentifierExpr OT_BANDS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitAnd, $1, $3, @1);
				} |
				IdentifierExpr OT_BORS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitOr, $1, $3, @1);
				} |
				IdentifierExpr OT_BXORS Expression {
					$$ = new SnCompoundAssignStmt(SnBinaryExpr::OP_BitXor, $1, $3, @1);
				} ;

/*
Foreach loop statement (Phase 8e-5).
Iterates Array / List<T> / Dict<K,V> (keys).
*/
ForeachStmt:	KT_Foreach '(' TypeRef TT_Identifier KT_In Expression ')' Statement {
					$$ = new SnForeachStmt($3, *$4, $6, WrapBodyParagraph($8, @8), @1);
					//The loop variable name was copied into the
					//statement's by-value member; free the token
					//spelling (v0.16.27 parse-lifetime settlement).
					delete $4;
				} |
				//0.9.13 B1: bare brace source for foreach.
				//v0.13.9 phase 3: TypeRef — `foreach (int& v in xs)` marks
				//the element binding as a reference.
				KT_Foreach '(' TypeRef TT_Identifier KT_In BracedInitExpr ')' Statement {
					$$ = new SnForeachStmt($3, *$4, $6, WrapBodyParagraph($8, @8), @1);
					//The loop variable name was copied into the
					//statement's by-value member; free the token
					//spelling (v0.16.27 parse-lifetime settlement).
					delete $4;
				} ;

/*
Break statement.
*/
BreakStmt:	KT_Break ';' {
					$$ = new SnBreakStmt(@1);
				} ;

/*
Continue statement.
*/
ContinueStmt:	KT_Continue ';' {
					$$ = new SnContinueStmt(@1);
				} ;

/*
Switch statement.
*/
SwitchStmt:	KT_Switch '(' Expression ')' '{' CaseClauseList DefaultCase '}' {
				$$ = new SnSwitchStmt($3, $6, $7, @1);
			} ;

CaseClauseList:	CaseClauseList CaseClause {
					$1->push_back($2);
					$$ = $1;
				} |
				{
					/*on empty */
					$$ = new std::vector<SnCaseClause*>();
				} ;

//Phase 12: comma-separated case labels — `case 1, 2:` enters the clause
//body when ANY label matches. PtrList<SnExpression> follows ConcreteParamList.
CaseLabelList:	CaseLabelList ',' Expression {
					$1->push_back($3);
					$$ = $1;
			} |
				Expression {
					$$ = new PtrList<SnExpression>();
					$$->push_back($1);
			} ;

CaseClause:	KT_Case CaseLabelList ':' StatementList {
				$$ = new SnCaseClause($2, $4, @1);
			} ;

DefaultCase:	{
					/*on empty */
					$$ = nullptr;
				} |
				KT_Default ':' StatementList {
					$$ = new SnParagraph($3, @1);
				} ;
/*
Enum type declaration. The access-prefix layer (0.13.8 item 5, D5.4)
wraps every top-level type-declaration family: only AccessTypeNonEmpty
leads — it never derives empty, so the bare core stays the no-prefix
reading and no epsilon reduction enters the type-decl follow sets. The
setter runs in the wrapper action because the decl node does not exist
until its core reduces. The const-aggregate spelling stays inside the
struct/class cores, so the single accepted sr this layer adds is the
KT_Const shift in the access-keyword state (the ledger re-measure has
the row).
*/
EnumDecl:	AccessTypeNonEmpty EnumDeclCore {
					$2->AccessType($1);
					$$ = $2;
				} |
			EnumDeclCore ;

EnumDeclCore:	KT_Enum TT_Identifier '{' EnumMemberList EnumMethodSection '}' {
					$$ = new SnEnumDecl($2, $4, $5, @1);
				} ;

EnumMemberList:	EnumMemberList ',' EnumMember {
					$1->push_back($3);
					$$ = $1;
				} |
				EnumMember {
					$$ = new PtrList<SnEnumMember>();
					$$->push_back($1);
				} ;

EnumMember:	TT_Identifier {
				$$ = new SnEnumMember($1, nullptr, @1);
				} |
				TT_Identifier '=' Expression {
					$$ = new SnEnumMember($1, $3, @1);
				} ;

/*
Optional method table, separated from the member list by a ';' tail.
The lone ';' production accepts the Java-style "enum E { A; }" closing
separator with no methods following.
*/
EnumMethodSection:	';' EnumMethodList {
				$$ = $2;
			} |
				';' {
				$$ = new PtrList<SnFunction>();
			} |
				/* empty */ {
				$$ = new PtrList<SnFunction>();
			} ;

EnumMethodList:	EnumMethodList EnumMethod {
				$1->push_back($2);
				$$ = $1;
			} |
				EnumMethod {
				$$ = new PtrList<SnFunction>();
				$$->push_back($1);
			} ;

/*
Enum methods take no NodeFlag modifiers (no static/override/native),
unlike ClassMember. Bodyless declarations still parse (FunctionBodyOrSemi)
so the resolver can reject them with a proper diagnostic.
*/
EnumMethod: RawEnumMethod { $$ = $1; } |
		Contracts RawEnumMethod {
			AttachContracts(parser, $2, $1, @1);
			$$ = $2;
		} ;

RawEnumMethod:	AccessType TypeRef TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
				auto* func = new SnFunction($1, NF_NONE, $2, $3, $5, @2);
				if ($7 == nullptr)
					func->AddFlags(NF_Abstract);
				else
					func->Body($7);
				$$ = func;
			} |
				AccessType KT_Void TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
				auto* func = new SnFunction($1, NF_NONE | NF_ExplicitVoid, nullptr, $3, $5, @2);
				if ($7 == nullptr)
					func->AddFlags(NF_Abstract);
				else
					func->Body($7);
				$$ = func;
			} |
				//v0.13.20 Task 5 review: generic enum methods — the same
				//TypeParams bracket the class-method header takes
				//(TopGenericModHeader). Enum methods keep their no-NodeFlag
				//rule, so only the two return-slot arms gain generic twins;
				//the no-'&' rule carries over with them.
				AccessType TypeRef TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi {
				auto* func = new SnFunction($1, NF_NONE, $2, $3, $6, @2);
				ApplyTypeParams(func, $4);
				if ($8 == nullptr)
					func->AddFlags(NF_Abstract);
				else
					func->Body($8);
				$$ = func;
			} |
				AccessType KT_Void TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi {
				auto* func = new SnFunction($1, NF_NONE | NF_ExplicitVoid, nullptr, $3, $6, @2);
				ApplyTypeParams(func, $4);
				if ($8 == nullptr)
					func->AddFlags(NF_Abstract);
				else
					func->Body($8);
				$$ = func;
			} ;

/*
Struct type declaration. Access-prefix wrapper per the EnumDecl comment.
*/
StructDecl:	AccessTypeNonEmpty StructDeclCore {
					$2->AccessType($1);
					$$ = $2;
				} |
			StructDeclCore ;

StructDeclCore:	KT_Struct TT_Identifier TypeParamsOpt '{' StructMemberList '}' {
					auto* pStruct = new SnStructDecl($2, $5, @1);
					ApplyTypeParams(pStruct, $3);
					$$ = pStruct;
				} |
			//v0.13.21: the generic-struct declaration twin
			//(`struct Pair<K, V>`). The TypeParamsOpt nullable sits in
			//declaration context only (right after `struct <name>`, same
			//discipline as the class arm) — the leading '<' has no
			//competing production here, so the epsilon-arm shift/reduce
			//resolves deterministically.
			//v0.12.4 D1: const-aggregate prefix (const struct) — a
			//declaration-level marker bit, no member-level semantics.
			KT_Const KT_Struct TT_Identifier TypeParamsOpt '{' StructMemberList '}' {
					auto* pStruct = new SnStructDecl($3, $6, @2);
					ApplyTypeParams(pStruct, $4);
					pStruct->SetConstAggregate();
					$$ = pStruct;
				} ;

StructMemberList:	StructMemberList StructMember {
					$1->push_back($2);
					$$ = $1;
				} |
					StructMember {
					$$ = new PtrList<SnField>();
					$$->push_back($1);
				} ;

StructMember:	StructField {
					$$ = $1;
				} |
					StructCtor {
					$$ = $1;
				} ;

StructField:	Type TT_Identifier ';' {
					$$ = new SnStructField($1, $2, FA_Default, @1);
				} |

				//0.9.11 D4: a struct field initializer is a compile-time
				//default applied at every allocation. The grammar admits the
				//shape; the constant-surface check (FieldInitializerChecks.hpp)
				//runs in the Access(SnStructDecl&) field loop. LALR: the state
				//reached after `Type TT_Identifier` inside a struct body has a
				//core of StructField items only, distinct from the local-
				//declaration state (whose Declarator items attach '=' to the
				//declarator), so the states never merge and the '=' shift is
				//unconflicted.
				Type TT_Identifier '=' Expression ';' {
					$$ = new SnStructField($1, $2, FA_Default, @1, $4);
				} |

				//0.9.12 D7 (D-new-2): struct members are public-only, but the
				//modifier spellings must reach the declaration contract (the
				//precise "must be public" error) instead of a bare syntax
				//error. The AccessTypeNonEmpty split mirrors StructCtor: the
				//epsilon AccessType layer cannot prefix these arms because its
				//empty reduction would conflict with the Type->TT_Identifier
				//shift at the member position. After the keyword the state
				//keeps the field arms and the StructCtor arms open until the
				//name/'(' lookahead decides, so no new conflict is introduced.
				AccessTypeNonEmpty Type TT_Identifier ';' {
					$$ = new SnStructField($2, $3, $1, @1);
				} |
				AccessTypeNonEmpty Type TT_Identifier '=' Expression ';' {
					$$ = new SnStructField($2, $3, $1, @1, $5);
				} |
				//v0.15.0.f2: the retired direct-initialization spelling
				//inside a struct body (`Vec p(base.x);`) — the type name
				//precedes the declarator here, so the shape is not a
				//constructor and would otherwise dead-end as a bare syntax
				//error. Parse it and report the retirement by name; the
				//field keeps the declaration shape so later passes run.
				Type TT_Identifier '(' RetiredInitArgList ')' ';' {
					parser.Log(CLL_Error, @2,
						"direct initialization is retired; write 'T name = T(args);'.");
					$$ = new SnStructField($1, $2, FA_Default, @1);
					for (auto* pExpr : *$4)
						delete pExpr;
					delete $4;
				} |
				Type TT_Identifier '(' ')' ';' {
					parser.Log(CLL_Error, @2,
						"direct initialization is retired; write 'T name = T();'.");
					$$ = new SnStructField($1, $2, FA_Default, @1);
				} ;

//0.9.11 D2: struct constructor spelling -- no return type, the same
//member shape as the class constructor arms; whether the member name
//matches the struct (constructor) or not is decided by the declaration
//contract. LALR: at the member position '(' after the leading identifier
//separates the constructor from the field's `Type name ';'` (after a
//reduced Type the parser needs a name token, not '('). The classic
//AccessType layer cannot prefix these arms the way it prefixes
//ClassMember (whose every arm shares the AccessType prefix): its epsilon
//would have to reduce on the TT_Identifier lookahead that the field's
//Type->TT_Identifier shift claims, and bison's shift default would hide
//default-access constructors. The access slot is therefore split the way
//TopModHeader splits it: AccessTypeNonEmpty never derives empty, the bare
//arms carry FA_Default in the action, and NodeFlagsNonEmpty (never
//empty) covers one-or-more modifiers.
StructCtor:	TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction(FA_Default, NF_NONE, nullptr, $1, $3, @1);
					if ($5 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($5);
					$$ = func;
				} |
					NodeFlagsNonEmpty TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction(FA_Default, $1, nullptr, $2, $4, @2);
					if ($6 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($6);
					$$ = func;
				} |
					AccessTypeNonEmpty TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE, nullptr, $2, $4, @2);
					if ($6 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($6);
					$$ = func;
				} |
					AccessTypeNonEmpty NodeFlagsNonEmpty TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, $2, nullptr, $3, $5, @3);
					if ($7 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($7);
					$$ = func;
				} ;


/*
Class type declaration. Access-prefix wrapper per the EnumDecl comment.
*/
ClassDecl:	AccessTypeNonEmpty ClassDeclCore {
					$2->AccessType($1);
					$$ = $2;
				} |
			ClassDeclCore ;

ClassDeclCore:	KT_Class TT_Identifier TypeParamsOpt ClassInheritOpt ImplementsOpt '{' ClassMemberList '}' {
					auto* pClass = new SnClassDecl($2, $4, $7, @1);
					if ($5)
					{
						for (auto *pNode : *$5)
							pClass->AddImplementsName(pNode);
						//The name expressions were adopted as children;
						//the grammar-owned list shell dies here
						//(v0.16.27 parse-lifetime settlement).
						delete $5;
					}
					ApplyTypeParams(pClass, $3);
					$$ = pClass;
				} |
			//Empty body (marker classes): the separate alternative is the
			//InterfaceDecl shape — an empty ClassMemberList arm would
			//reintroduce the epsilon-list conflict family the accepted-
			//conflict ledger records as removed.
KT_Class	TT_Identifier TypeParamsOpt ClassInheritOpt ImplementsOpt '{' '}' {
					auto* pClass = new SnClassDecl($2, $4, new PtrList<SnField>(), @1);
					if ($5)
					{
						for (auto *pNode : *$5)
							pClass->AddImplementsName(pNode);
						//The name expressions were adopted as children;
						//the grammar-owned list shell dies here
						//(v0.16.27 parse-lifetime settlement).
						delete $5;
					}
					ApplyTypeParams(pClass, $3);
					$$ = pClass;
				} |
			//v0.12.4 D1: const-aggregate prefix (const class) — same two
			//body shapes with a leading KT_Const; the marker bit lands on
			//the declaration node (inheritance propagates it at query time).
			KT_Const KT_Class TT_Identifier TypeParamsOpt ClassInheritOpt ImplementsOpt '{' ClassMemberList '}' {
					auto* pClass = new SnClassDecl($3, $5, $8, @2);
					if ($6)
					{
						for (auto *pNode : *$6)
							pClass->AddImplementsName(pNode);
						//Same shell release as the non-const arm above.
						delete $6;
					}
					ApplyTypeParams(pClass, $4);
					pClass->SetConstAggregate();
					$$ = pClass;
				} |
			KT_Const KT_Class TT_Identifier TypeParamsOpt ClassInheritOpt ImplementsOpt '{' '}' {
					auto* pClass = new SnClassDecl($3, $5, new PtrList<SnField>(), @2);
					if ($6)
					{
						for (auto *pNode : *$6)
							pClass->AddImplementsName(pNode);
						//Same shell release as the non-const arm above.
						delete $6;
					}
					ApplyTypeParams(pClass, $4);
					pClass->SetConstAggregate();
					$$ = pClass;
				} ;

//Type parameter names of a generic class declaration: `class Name<T, U>`
//— and since v0.13.19 each parameter may carry one inline constraint
//(`class Sum<T: number>`, spec D-1). Declaration context only (right
//after `class <name>`), so the leading '<' has no competing production;
//measured conflict delta goes in the ledger.
TypeParamsOpt:	TypeParams { $$ = $1; } |
				{ $$ = nullptr; } ;

//Generic-declaration openers are always plain '<' (2026-10-28 merge):
//declared generics (Promise, user `class C<T>`) are not in the
//scanner's flag set — no scan-time set can know a module's class
//declarations — and the flagged built-ins are never class-declared, so
//no other spelling is reachable here. Use sites split the same way:
//flagged names open on OT_TypeLt, declared names on plain '<' (the
//Type/HeadType twin arms).
//
//The parameter list is the standard list idiom — a head parameter plus
//zero or more (',' parameter) rests, closed by one '>'. The previous
//shape (a self-recursive arm that re-opened with '<') made every
//declaration with two or more parameters a syntax error: after
//`class C<K` the parser needed '>' to reduce the base arm, so the ','
//had no action (0.11.0 shipped single-parameter-only; the spec's
//TypeParams EBNF always described the list).
// A declared generic opener may still be a comparison on another
// stack. Never change shared lexer state from a deferred reduction.
// Only adjacent right angles can also form a shift expression.
TypeClose: '>' | OT_GluedGt ;

TypeParams:	'<' TypeParam TypeParamRests TypeClose {
					$$ = $3;
					$$->insert($$->begin(), *$2);
					delete $2;
				} |
				OT_TypeLt TypeParam TypeParamRests TypeClose {
					/*0.13.1a: the probe-matched spelling. A generic
					 *FUNCTION declaration `f<T>(...)` scans as OT_TypeLt —
					 *the forward probe sees identifier '<' ids '>' '(' and
					 *cannot see the declaration/expression distinction —
					 *while a generic CLASS declaration `c<T>` arrives
					 *plain. The declaration-side list accepts both
					 *openers; both incremented the scan-time depth, so
					 *">>" splits identically inside. */
					$$ = $3;
					$$->insert($$->begin(), *$2);
					delete $2;
				} ;

TypeParamRests:	{
					$$ = new std::vector<nlang::TypeParamElem>;
				} |
				TypeParamRests ',' TypeParam {
					$$ = $1;
					$$->push_back(*$3);
					delete $3;
				} ;

//One type parameter: its name plus the optional constraint slot
//(`T`, `T: number`, `T: Pred`, `T: Comparable<T>`). An absent
//ConstraintOpt leaves the default None-kind constraint, so the
//declaration's constraints stay index-aligned with the names without a
//sparse side channel.
TypeParam:	TT_Identifier ConstraintOpt {
					$$ = new nlang::TypeParamElem();
					$$->name = std::move(*$1);
					delete $1;
					if ($2 != nullptr)
					{
						$$->constraints = std::move(*$2);
						delete $2;
					}
				} ;

//The optional constraint slot of one type parameter. The ':' state is
//closed (the class-base ':' sits behind the closing '>', in a
//different state), so the epsilon/shift decision is deterministic on
//the ','/'>'/':' lookaheads.
ConstraintOpt:	{ $$ = nullptr; } |
				':' TypeConstraintList { $$ = $2; } ;

//v0.13.21 (D-5): the parameter's constraint conjunction — one or more
//'&'-joined constraints (Swift protocol composition / Java multiple
//bounds spelling). After a constraint the '&' can only join another
//constraint, so the left-recursive list is unambiguous; the
//expression-continuation '&' never reaches this closed state.
TypeConstraintList:	TypeConstraint {
						$$ = new std::vector<nlang::SnTypeConstraint>();
						$$->push_back(std::move(*$1));
						delete $1;
					} |
					TypeConstraintList '&' TypeConstraint {
						$$ = $1;
						$$->push_back(std::move(*$3));
						delete $3;
					} ;

/*
The constraint itself (v0.13.19 spec D-1): one of the two built-in
kind-family keywords (spec D-3) or a nominal target — a class or
interface name, bare/qualified/instantiated — through ConstraintName.
The 14 type-keyword arms are the named rejection (spec section six
errata, p23): 13 keywords (12 scalars plus string) ride the
IdentifierExpr -> NameExpr -> TypeName chain into ConstraintName's
bare arm and would silently become the nominal target (the
implements-position twin mis-fires as `"Int32" is not an interface
type.`), and void has no IdentifierExpr arm so it would be a bare
syntax error. The arms reduce through RejectTypeKeywordConstraint, so
the parse continues and the build fails on the named diagnostic.
LALR consequence — each keyword arm with an IdentifierExpr twin is a
reduce/reduce on the shared lookaheads before ','/'>' , resolved by
declaration order — these arms sit far above IdentifierExpr (near
this grammar's end), so the rejection wins; see the ledger entry in
the header.
*/
TypeConstraint:	KT_Number {
						$$ = new nlang::SnTypeConstraint{
							nlang::TypeParamConstraintKind::Family,
							nlang::TypeParamConstraintFamily::Number,
							nullptr};
					} |
					KT_Ordered {
						$$ = new nlang::SnTypeConstraint{
							nlang::TypeParamConstraintKind::Family,
							nlang::TypeParamConstraintFamily::Ordered,
							nullptr};
					} |
					ConstraintName %dprec 1 {
						$$ = new nlang::SnTypeConstraint{
							nlang::TypeParamConstraintKind::Nominal,
							nlang::TypeParamConstraintFamily::Number,
							$1};
					} |
					KT_Int %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Byte %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Ubyte %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Short %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Ushort %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Uint %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Long %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_ULong %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Float %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Double %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_String %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Bool %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Char %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); } |
					KT_Void %dprec 2 { $$ = RejectTypeKeywordConstraint(parser, @1); }
				;

/*
The nominal constraint target: a mirror of BaseName's arm set (bare /
qualified / instantiated, both angle spellings — the position-local
discipline the ClassInheritOpt comment below records, with the
position-local generic arms sharing TypeClose).
*/
ConstraintName:	TypeName { $$ = $1; } |
				IdentifierExpr OT_TypeLt TypeList TypeClose {
					$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
						$3, @1);
				} |
				IdentifierExpr '<' TypeList TypeClose {
						$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
							$3, @1);
					} |
				QualifiedType OT_TypeLt TypeList TypeClose {
					$$ = new SnGenericTypeExpr($1, $3, @1);
				} |
				QualifiedType '<' TypeList TypeClose {
						$$ = new SnGenericTypeExpr($1, $3, @1);
					} ;

/*
Optional ": Base" clause. Since 0.13.15 the base may also be a generic
instantiation spelling (`Sub : Box<int>`, `Wrap<T> : Box<T>`). The four
generic arms live on the ':' arm's body nonterminal (BaseName below),
NOT on TypeName and NOT as ClassInheritOpt alternatives: TypeName is
shared with the as-expression position (arming it would widen the '<'
shift-default to every as-target spelling at once), and ClassInheritOpt
alternatives never close over the ':' state — after ':' only the
':'-arm body is live, so alternatives hanging beside the ':' arm are
reachable solely through the TypeParamsOpt state, arming a bogus
colon-less base spelling instead of the intended one. The base position
is unambiguous (after ':' a '<' following a type head can only open
type arguments), so the dual angle spellings follow the Type rule's
own discipline: OT_TypeLt for scan-flagged names, plain '<' for user-declared generics. Both create the same
SnGenericTypeExpr the type path builds, so the base resolves through
the one generic-use path and the class binds the INSTANTIATED base
(the 0.13.15 spec's D-C mapping).
*/
ClassInheritOpt:	':' BaseName { $$ = $2; } |
					{ $$ = nullptr; } ;

/*
The ':'-arm body: a type name plus the generic instantiation spellings
of the base position. Same arm shape as ImplementsName — see the
ClassInheritOpt comment above for why the arms live position-local
here.
*/
BaseName:	TypeName { $$ = $1; } |
			IdentifierExpr OT_TypeLt TypeList TypeClose {
				$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
					$3, @1);
			} |
			IdentifierExpr '<' TypeList TypeClose {
					$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
						$3, @1);
				} |
			QualifiedType OT_TypeLt TypeList TypeClose {
				$$ = new SnGenericTypeExpr($1, $3, @1);
			} |
			QualifiedType '<' TypeList TypeClose {
					$$ = new SnGenericTypeExpr($1, $3, @1);
				} ;

//A type spelled at a position that has a unique leading token (':' after a
//class name, `as`, `implements`): the dotted chain may be reduced freely,
//so NameExpr and QualifiedType both derive here without fighting over '.'.
//Measured: +2 shift/reduce, both on '.', both benign — no production
//expects a '.' AFTER a type name, so bison's shift default is the only
//correct reading. A statement head cannot use this shape (see the
//HeadType comment above).
TypeName:	NameExpr %prec P_TypePrefix { $$ = $1; } |
			QualifiedType %prec P_TypePrefix { $$ = $1; } ;

/*
Optional "implements I1, I2" clause on a class. Empty when omitted.
The list carries SnFieldExpr* type names (dotted chains allowed for
imported interfaces) resolved to interface decls during semantic analysis.
*/
ImplementsOpt:	KT_Implements NameList {
					$$ = $2;
				} |
				{
					$$ = nullptr;
				} ;

/*
One implements-clause entry: a plain type name, or the generic
spelling `I<Args>` (0.13.1c; the qualified `lib.I<Args>` twin arrived
with v0.13.14 T5). The generic arms live HERE, not on TypeName:
TypeName is shared with the `as`-expression position, and arming it
would widen the '<' shift-default to every as-target spelling at
once. The bare as-position comparison already dies through
AsGenericTarget's shift-default (the accepted state-353 conflict);
the qualified `x as lib.y < z` was the one legal comparison left
there, and the v0.13.14 qualified as-arms narrow it by design (the
generic_as_comparison_qualified e2e pin). Keeping the generic arms
position-local is what leaves the remaining non-generic as-targets
untouched. The implements position is unambiguous (a '<' after an
entry's head can only open type arguments), so the dual angle
spellings follow the Type rule exactly: OT_TypeLt for scan-flagged
names, plain '<' for user-declared
generics. Both create the same SnGenericTypeExpr the type path builds,
so the clause resolves through the one generic-use path and the class
binds the INSTANTIATED interface.
*/
ImplementsName:	TypeName { $$ = $1; } |
				IdentifierExpr OT_TypeLt TypeList TypeClose {
					$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
						$3, @1);
				} |
				IdentifierExpr '<' TypeList TypeClose {
						$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
							$3, @1);
					} |
				//v0.13.14 (T5): the qualified twin —
				//`implements lib.Pair<int, string>`. Same dual angle
				//spellings as the bare arms above.
				QualifiedType OT_TypeLt TypeList TypeClose {
					$$ = new SnGenericTypeExpr($1, $3, @1);
				} |
				QualifiedType '<' TypeList TypeClose {
						$$ = new SnGenericTypeExpr($1, $3, @1);
					} ;

/*
Comma-separated list of ImplementsName values (for the implements
clause). Returns a PtrList<SnFieldExpr> owning the type-name
expressions.
*/
NameList:	ImplementsName {
					$$ = new PtrList<SnFieldExpr>();
					$$->push_back($1);
				} |
				NameList ',' ImplementsName {
					$1->push_back($3);
					$$ = $1;
				} ;

/*
Interface type declaration. Members are method signatures; only a
static member may carry a body (resolver-enforced). An interface
establishes a contract that implementing classes must satisfy. The
optional type-parameter list (0.13.1c) mirrors the ClassDecl shape:
declaration context only, so the leading '<' has no competing
production. The access-prefix wrapper follows the EnumDecl comment.
*/
InterfaceDecl:	AccessTypeNonEmpty InterfaceDeclCore {
						$2->AccessType($1);
						$$ = $2;
					} |
				InterfaceDeclCore ;

InterfaceDeclCore:	KT_Interface TT_Identifier TypeParamsOpt '{' InterfaceMemberList '}' {
					auto* pIface = new SnInterfaceDecl($2, $5, @1);
					ApplyTypeParams(pIface, $3);
					$$ = pIface;
				} |
				KT_Interface TT_Identifier TypeParamsOpt '{' '}' {
					auto* pIface = new SnInterfaceDecl($2,
						new PtrList<SnField>(), @1);
					ApplyTypeParams(pIface, $3);
					$$ = pIface;
				} ;

InterfaceMemberList:	InterfaceMemberList InterfaceMember {
					$1->push_back($2);
					$$ = $1;
				} |
				InterfaceMember {
					$$ = new PtrList<SnField>();
					$$->push_back($1);
				} ;

//Interface members share ClassMember's FunctionBodyOrSemi shape: the
//bodyless form still sets NF_Abstract, and a parsed body is kept for
//the resolver to admit (static) or reject (instance) per the 0.9.10
//declaration contract.
InterfaceMember: RawInterfaceMember { $$ = $1; } |
		Contracts RawInterfaceMember {
			AttachContracts(parser, $2, $1, @1);
			$$ = $2;
		} ;

RawInterfaceMember:	AccessType NodeFlagsNonEmpty Type TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, $2, $3, $4, $6, @2);
					if ($8 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($8);
					$$ = func;
				} |
				//v0.13.9 phase 3 (v3 grammar): inline '&' twins — same
				//shape-for-shape mirror as ClassMember's.
				AccessType NodeFlagsNonEmpty Type '&' TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					$3->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, $2, $3, $5, $7, @2);
					if ($9 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType Type TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE, $2, $3, $5, @2);
					if ($7 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($7);
					$$ = func;
				} |
				AccessType Type '&' TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					$2->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, NF_NONE, $2, $4, $6, @2);
					if ($8 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($8);
					$$ = func;
				}
				| AccessType NodeFlagsNonEmpty KT_Void TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $6, @2);
					if ($8 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($8);
					$$ = func;
				}
				| AccessType KT_Void TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE | NF_ExplicitVoid, nullptr, $3, $5, @2);
					if ($7 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($7);
					$$ = func;
				} |
				//0.9.10 D3: interface member variables exist only as
				//`static const` constants folded at compile time. The
				//declaration contract (StatementResolverTypes.cpp)
				//enforces the flag set, foldability, type compatibility
				//and the method-name clash.
				AccessType NodeFlagsNonEmpty Type TT_Identifier '=' Expression ';' {
					auto* field = new SnClassField($3, $4, $1, @1, $6);
					field->AddFlags($2);
					$$ = field;
				} |
				//0.10.7 D4: the field shapes with missing parts parse
				//and hit the declaration contract (StatementResolver-
				//Types.cpp): zero-flag forms report "must be static
				//const", the no-initializer form reports the missing
				//constant expression. Isomorphic to ClassMember's
				//field arms — the ';'/`=`/`(` lookahead split is
				//proven conflict-free in the class body.
				AccessType Type TT_Identifier '=' Expression ';' {
					$$ = new SnClassField($2, $3, $1, @1, $5);
				} |
				AccessType Type TT_Identifier ';' {
					$$ = new SnClassField($2, $3, $1, @1);
				} |
				AccessType NodeFlagsNonEmpty Type TT_Identifier ';' {
					auto* field = new SnClassField($3, $4, $1, @1);
					field->AddFlags($2);
					$$ = field;
				} ;

ClassMemberList:	ClassMemberList ClassMember {
					$1->push_back($2);
					$$ = $1;
				} |
					ClassMember {
					$$ = new PtrList<SnField>();
					$$->push_back($1);
				} ;

//0.13.1c: a bodyless non-native method IS an abstract method — there
//is no separate keyword. Abstract implies virtual, so the pair
//NF_Abstract | NF_Virtual is created together here (grammar-time, like
//the explicit `virtual` keyword: PropagateVirtualOverrides reads the
//ancestor's flag at derived-resolution time, and the class bases are
//only pointer-bound by then). Native declarations are record-only
//(isNative) and never abstract.
ClassMember: RawClassMember { $$ = $1; } |
		Contracts RawClassMember {
			AttachContracts(parser, $2, $1, @1);
			$$ = $2;
		} ;

RawClassMember:	AccessType NodeFlag Type TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
					auto* func = new SnFunction($1, $2, $3, $4, $6, @2);
					if ($8 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($8);
					$$ = func;
				} |
				//v0.13.9 phase 3 (v3 grammar): inline '&' twins of the
				//plain-type method arms. A TypeRef wrapper here would put
				//a `TypeRef: Type` reduction into the shared post-type
				//state and lose it to the field-arm identifier shifts,
				//dead-ending every plain-type method; the twins instead
				//shift '&' directly in that state.
				AccessType NodeFlag Type '&' TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
					$3->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, $2, $3, $5, $7, @2);
					if ($9 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType NodeFlagsNonEmpty Type TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 1 {
					auto* func = new SnFunction($1, $2, $3, $4, $6, @3);
					if ($8 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($8);
					$$ = func;
				} |
				AccessType NodeFlagsNonEmpty Type '&' TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 1 {
					$3->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, $2, $3, $5, $7, @3);
					if ($9 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType Type TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE, $2, $3, $5, @2);
					if ($7 == nullptr)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($7);
					$$ = func;
				} |
				AccessType Type '&' TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					$2->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, NF_NONE, $2, $4, $6, @2);
					if ($8 == nullptr)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($8);
					$$ = func;
				} |

				AccessType NodeFlag KT_Void TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
					auto* func = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $6, @2);
					if ($8 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($8);
					$$ = func;
				}
				| AccessType NodeFlagsNonEmpty KT_Void TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 1 {
					auto* func = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $6, @3);
					if ($8 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($8);
					$$ = func;
				}
				| AccessType KT_Void TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE | NF_ExplicitVoid, nullptr, $3, $5, @2);
					if ($7 == nullptr)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($7);
					$$ = func;
				} |

				//v0.13.20: generic member methods — the required-bracket
				//twins of the nine method arms above, mirroring the free-
				//function declaration shape (`R pick<R>(...)`). In the member
				//state after `AccessType [flags] Type name` the existing
				//lookahead splits are '(' / ';' / '=' — '<' has no competing
				//derivation there (the field arms close at ';'/'=', the
				//ctor-spelling arms carry no reduced Type), so the required
				//TypeParams is a plain shift like the free-function twins; the
				//method spelling `m<R>(` probe-matches and arrives on
				//OT_TypeLt, so the scanner's depth bookkeeping applies
				//unchanged and no mid-rule hook is needed. The ctor-spelling
				//arms keep no twin: a constructor's type parameters are the
				//owning class's, never its own.
				AccessType NodeFlag Type TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
					auto* func = new SnFunction($1, $2, $3, $4, $7, @2);
					ApplyTypeParams(func, $5);
					if ($9 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType NodeFlag Type '&' TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
					$3->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, $2, $3, $5, $8, @2);
					ApplyTypeParams(func, $6);
					if ($10 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($10);
					$$ = func;
				} |
				AccessType NodeFlagsNonEmpty Type TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi %dprec 1 {
					auto* func = new SnFunction($1, $2, $3, $4, $7, @3);
					ApplyTypeParams(func, $5);
					if ($9 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType NodeFlagsNonEmpty Type '&' TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi %dprec 1 {
					$3->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, $2, $3, $5, $8, @3);
					ApplyTypeParams(func, $6);
					if ($10 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($10);
					$$ = func;
				} |
				AccessType Type TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE, $2, $3, $6, @2);
					ApplyTypeParams(func, $4);
					if ($8 == nullptr)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($8);
					$$ = func;
				} |
				AccessType Type '&' TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi {
					$2->AddFlags(NF_Ref);
					auto* func = new SnFunction($1, NF_NONE, $2, $4, $7, @2);
					ApplyTypeParams(func, $5);
					if ($9 == nullptr)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType NodeFlag KT_Void TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
					auto* func = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $7, @2);
					ApplyTypeParams(func, $5);
					if ($9 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType NodeFlagsNonEmpty KT_Void TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi %dprec 1 {
					auto* func = new SnFunction($1, $2 | NF_ExplicitVoid, nullptr, $4, $7, @3);
					ApplyTypeParams(func, $5);
					if ($9 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($9);
					$$ = func;
				} |
				AccessType KT_Void TT_Identifier TypeParams '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE | NF_ExplicitVoid, nullptr, $3, $6, @2);
					ApplyTypeParams(func, $4);
					if ($8 == nullptr)
						func->AddFlags(NF_Abstract | NF_Virtual);
					else
						func->Body($8);
					$$ = func;
				} |

				//0.9.11 D1: constructor spelling -- no return type. Whether a
				//no-return member is a constructor is decided semantically
				//(member name == class name); a non-matching name is rejected
				//by the declaration contract. LALR: '(' after the identifier
				//separates this shape from the typed productions (after a
				//reduced Type the parser needs a name token, not '(').
				//The three ctor-spelling arms (no return type): whether the
				//member is a constructor is semantic (name == class name),
				//so the abstract pair stops at NF_Abstract here — NF_Virtual
				//is dispatch bookkeeping a constructor must never carry
				//(the ctor flag contract rejects it), and the resolver's
				//abstract contract pass names the ctor conflict itself.
				AccessType NodeFlag TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 2 {
					auto* func = new SnFunction($1, $2, nullptr, $3, $5, @2);
					if ($7 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract);
					else
						func->Body($7);
					$$ = func;
				} |
				AccessType NodeFlagsNonEmpty TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi %dprec 1 {
					auto* func = new SnFunction($1, $2, nullptr, $3, $5, @3);
					if ($7 == nullptr && ($2 & NF_Native) == 0)
						func->AddFlags(NF_Abstract);
					else
						func->Body($7);
					$$ = func;
				} |
				AccessType TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi {
					auto* func = new SnFunction($1, NF_NONE, nullptr, $2, $4, @2);
					if ($6 == nullptr)
						func->AddFlags(NF_Abstract);
					else
						func->Body($6);
					$$ = func;
				} |

				//v0.15.0.f3: the retired direct-initialization spelling in
				//a class body (`Vec p(base.x);`). The lexer's two-token
				//probe only substitutes the token for shapes that cannot be
				//a formal list, so this arm is the sole shift on it and the
				//conflict ledger stays at 78/51.
				AccessType Type TT_Identifier OT_RetiredInitOpen
					RetiredInitArgList ')' ';' {
					parser.Log(CLL_Error, @2,
						"direct initialization is retired; write 'T name = T(args);'.");
					$$ = new SnClassField($2, $3, $1, @1);
					for (auto* pExpr : *$5)
						delete pExpr;
					delete $5;
				} |
				AccessType Type TT_Identifier OT_RetiredInitOpen ')' ';' {
					parser.Log(CLL_Error, @2,
						"direct initialization is retired; write 'T name = T();'.");
					$$ = new SnClassField($2, $3, $1, @1);
				} |
				AccessType Type TT_Identifier ';' {
					$$ = new SnClassField($2, $3, $1, @1);
				} |

				//0.9.11 D4: a class field initializer is a compile-time
				//default. The grammar admits the shape; the constant-surface
				//check (FieldInitializerChecks.hpp) runs at Access(SnClassField&)
				//and the injection that applies the default runs later.
				AccessType Type TT_Identifier '=' Expression ';' {
					$$ = new SnClassField($2, $3, $1, @1, $5);
				} |

				//v0.12.6 D1 ruling: the singular-flag twins of the field
				//arms below. ClassMember — unlike InterfaceMember — also
				//carries singular NodeFlag FUNCTION arms, and the flag
				//overlap resolves by shifting on type openers (the 16-
				//conflict family at the `AccessType NodeFlag .` state):
				//without these arms `static int x;` dies inside the
				//function arm waiting for '('. The ';'/`=`/`(` split after
				//`AccessType NodeFlag Type TT_Identifier` is the same clean
				//token split as the plural arms.
				AccessType NodeFlag Type TT_Identifier ';' %dprec 2 {
					auto* field = new SnClassField($3, $4, $1, @1);
					field->AddFlags($2);
					$$ = field;
				} |
				AccessType NodeFlag Type TT_Identifier '=' Expression ';' %dprec 2 {
					auto* field = new SnClassField($3, $4, $1, @1, $6);
					field->AddFlags($2);
					$$ = field;
				} |

				//v0.12.6 D1: static fields on classes. The flagged shapes
				//mirror InterfaceMember's field arms — the ';'/`=`/`(`
				//lookahead split after `AccessType NodeFlagsNonEmpty Type
				//TT_Identifier` is the same one proven in the interface
				//body. The member contract (StatementResolverTypes.cpp)
				//admits only NF_Static and NF_Static|NF_Const here.
				AccessType NodeFlagsNonEmpty Type TT_Identifier ';' %dprec 1 {
					auto* field = new SnClassField($3, $4, $1, @1);
					field->AddFlags($2);
					$$ = field;
				} |
				AccessType NodeFlagsNonEmpty Type TT_Identifier '=' Expression ';' %dprec 1 {
					auto* field = new SnClassField($3, $4, $1, @1, $6);
					field->AddFlags($2);
					$$ = field;
				} ;

FunctionBodyOrSemi:	Paragraph { $$ = $1; } |
				';' { $$ = nullptr; } ;


NodeFlag:	KT_Const 		{ $$ = NF_Const;    	} |
				KT_Static       { $$ = NF_Static;       } |
				KT_Virtual      { $$ = NF_Virtual;      } |
				KT_Override     { $$ = NF_Override;     } |
				KT_Native       { $$ = NF_Native;       } ;

AccessType:	KT_Private  	{ $$ = FA_Private;      } |
				KT_Protected    { $$ = FA_Protected;    } |
				KT_Public       { $$ = FA_Public;       } |
								{ $$ = FA_Default;	/*on empty */	} ;

//NameExpr is identifier-only by design. It formerly also derived
//MemberExpr (for `A.B` qualified types) — zero usage in the language,
//and the dual parentage (NameExpr|Expression both deriving MemberExpr)
//was the dominant source of reduce/reduce conflicts. Removing it (plus
//the InterfaceDecl empty-body production) took the grammar from 75 rr
//conflicts down to none, as the re-measure below shows. Removed in the
//Phase 10 audit; do not re-add without a real use.
//Historical LALR ledger (superseded by the GLR policy above).
//Accepted-conflict ledger (re-measured 2026-10-28, bison 3.8.2, on the
//0.11 merge grammar): 30 shift/reduce, 3 reduce/reduce. Re-measured
//unchanged 2026-10-29 (v0.12.1, bison 3.8.2): the Type arm's mid-rule
//depth marker adds one state; the totals hold. Re-measured 2026-11-02
//(v0.12.6, bison 3.8.2): the two static local statement arms add ONE
//shift/reduce — the second conflict of the top-level boundary state —
//moving the totals to 31/3. Re-measured 2026-11-05 (v0.12.7 Task 11,
//bison 3.8.2): unifying the two subscript
//arms into SubscriptItemList REMOVES the two `ConcreteParam: Expression
//.' shift/reduce conflicts — ConcreteParam no longer lives in the
//bracket context — moving the totals to 29/3; every other conflict is
//unchanged in kind. Re-measured
//2026-11-13 (v0.13.7 dead-token teardown, bison 3.8.2): removing the
//KT_Elseif/KT_State/OT_INC/OT_DEC/OT_AEQ declarations and their
//precedence entries — no production ever consumed them — holds the
//totals at 29/3 unchanged. History: dev's
//line measured 27/3 with every generic opener on the 0.10.8 D1
//OT_TypeLt token; master's declared-generics line re-adopted the
//plain-'<' family because a user-declared generic class name cannot
//live in any scan-time set. The merge keeps BOTH openers with disjoint
//duties: OT_TypeLt survives where the name is scan-time-known and the
//opener must never compete with the comparison '<' (the anchored
//literal `List<int>{...}`, an Expression production — a plain-'<' opener
//there flips every `a < b` state to the generic reading), and Type/
//HeadType carry twin arms on both spellings so user-declared generics
//parse in type positions. The total moves 27/3 → 30/3. The same
//re-measure also replaced TypeParams' base arm with the standard list
//idiom (TypeParamRests) — the old self-recursive shape rejected every
//declaration with two or more parameters without touching these
//counts. Every one
//resolved by bison's default to the intended reading. Deterministic
//parsers cannot use %expect alongside r/r conflicts, so no %expect pins
//these numbers: the build passes -Wno-conflicts-sr/-Wno-conflicts-rr to
//stay silent, and the counts are guarded by re-measuring (the
//conflicts: lines of a `bison -v` .output) on every grammar edit —
//compare against this ledger and never bump it silently. Conflicts are
//identified by their productions and resolution, never by automaton
//state number: state numbers shift with every grammar change, while a
//production-named row stays findable in any .output (grep the item).
//Re-measured 2026-11-15 (cross-module completion Task 2, bison 3.8.2).
//Two corrections first, both found while verifying this re-measure:
//(1) the true merge (14e824dd, 2026-11-14) moved the totals 29/3 to
//32/5 (+3 sr, +2 rr) without a ledger entry — verified by regenerating
//the .output at 073a3538 (29/3 exact, so the 2026-11-13 entry held)
//and at 14e824dd (32/5). The three new families are master-side
//v0.13.7-era arms the merge brought over: the const-flagged top-level
//header (`const T name(` — +1 sr +2 rr), the generic-header
//empty-parens shape (`f<T>(` — +1 sr), and the plain-'<' arm in `as`
//position splitting out of the direct-init family (+1 sr); the
//v0.12.7 comma-index rows stay absent. (2) the itemized list had also
//gone stale on its own: the totals moved twice since the 2026-11-02
//re-derivation (v0.12.7's -2 among them) without the list being
//re-derived, so its rows no longer summed to the header. The list is
//re-derived below in full from the current .output. Task 2's own
//change — the access-prefix wrapper layer on the four top-level
//type-decl families — adds ZERO conflicts (32/5 before, 32/5 after,
//identical conflict-shape multiset): AccessTypeNonEmpty's reduce sits
//in an isolated single-item state, so it reduces by default before
//any continuation token is ever seen; every continuation lives in the
//GOTO states on AccessTypeNonEmpty (top-level and struct-body) where
//only shifts compete; and since an elaborated type spelling after an
//access prefix (`private Box<int>`) is not in the language, no '<'
//FOLLOW ever reaches those states.
//- the top-level boundary vs AccessTypeEmpty's epsilon reduce (2 sr):
//  v0.9.1's `const` member: `const int x = 5;` lives (shift
//  opens the statement) and `const int f(){}` is rejected. v0.12.6's
//  `static` twin is the same trade one keyword later: `static int x =
//  1;` parses as a top-level statement (the resolver's static-local
//  placement contract then rejects it), while a `static`-flagged
//  top-level function header is unparseable — the pre-declared cost
//  of putting KT_Static in FIRST(Statement), zero corpus hits.
//- the '<' shapes in head position (1 sr each) — an explicit generic
//  type head (`Box<int> b;`) and the void-return func spellings, on
//  the plain-'<' arms. Shift keeps the generic reading; the comparison
//  reading loses only in these head states — never in pure expression
//  states (the anchored literal holds OT_TypeLt).
//- catch/finally after a nested `try` statement (2 sr) — the
//  dangling-clause shape; shift binds the clause to the innermost try.
//- after `T name(` and its `const T name(` twin (1 sr + 2 rr each) —
//  ')' shifts to the explicit empty-parens arm, and FormalParamList's
//  vs ConcreteParamList's empty productions both reduce on ')' and ','
//  — the function header wins (earlier-declared rule), so a bodyless
//  bare `T name();` is always a construction, never a declaration;
//  forward declarations carry the explicit `func` marker for that
//  reason. The const twin arrived with the merge (master's
//  const-flagged top-level header arms).
//- ':' / `as` followed by a dotted type name (1 sr each, added with
//  TypeName) — '.' shifts to continue the chain, the default reduces
//  TypeName. Nothing may follow a type name with '.', so the default
//  is the intended reading.
//- '<' in `as` position (1 sr) — NameExpr vs the AsGenericTarget
//  plain-'<' arm; shift keeps the generic-cast reading. Arrived with
//  the merge, when the as-generic family split out of the direct-init
//  family.
//- the empty-parens shape on the body-context first declarator
//  (`T name();` inside a body) and the top-level header alone (1 sr
//  each, added with 0.9.15) — ')' shifts to the explicit empty arm;
//  same reading as the `T name(` family above.
//- NameExpr vs Expression on '.'/'<' after a top-level direct-init
//  first argument (1 sr + 1 rr) — NameExpr wins, so `T name(a.b);`
//  fails cleanly on the type path; the workaround is
//  `T name = T(a.b);`. Function bodies are unaffected.
//- the same empty-parens shape on a generic header (`f<T>(` — arrived
//  with the merge's declared-generics line) and on a continuation
//  declarator (1 sr each, added with 0.10.7 D1) — after `T a, b(`,
//  ')' shifts to the explicit empty-parens continuation arm;
//  `T a, b();` is a zero-argument construction, same reading as the
//  first arm.
//- ClassMember's NodeFlag-singular vs NodeFlagsNonEmpty-plural
//  productions overlap on the flag/type first tokens (16 sr) — both
//  derivations parse the same member; shift keeps reading flags. The
//  v0.9.1 epsilon-layer removal deleted the NodeFlags empty arm,
//  taking this family from 20 down to 16.
//Re-measured 2026-11-17 (v0.13.9 phase 3 Task 1, bison 3.8.2): the
//reference-'&' declarator grammar (the v3 shape — inline
//`HeadType '&' ...` arms on every declarator consumer, no wrapper
//nonterminals) moves the totals 32/5 → 35/12. Each new conflict was
//read from the state tables and resolves as intended:
//- `HeadType: MemberExpr .` vs `Expression: MemberExpr .` over '&'
//  (1 rr each, new) — HeadType wins (earlier rule), so
//  `ns.Point& r = ...;` routes into the declarator arms; the
//  ';'/assign/compound-assign shifts in the statement-head twin are
//  untouched.
//- the same '&' reduce/reduce on the identifier spellings (1 sr + 1 rr
//  each) — HeadType wins, so `Point& r = p;` and `Box<int>& r = q;`
//  reach the declarator route while every expression continuation
//  keeps its shift. The sr row is the pre-existing generic-head '<'
//  family.
//- '&' joins the NameExpr-vs-Expression family in the top-level
//  direct-init argument position (1 sr + 2 rr) — NameExpr wins, so
//  `T name(a & b);` fails cleanly on the type path exactly like
//  `T name(a.b);` already did; the workaround is the init form
//  `T name = T(a & b);`, whose context holds no HeadType/NameExpr-type
//  items and keeps the bitwise reading.
//- the '&'-header empty-parens family (new; the plain arm adds 1 sr +
//  2 rr, the two generic twins 1 sr each) — after `int& f(` and its
//  generic twin `int& f<T>(`, ')' shifts to the explicit empty arm;
//  the plain arm's two rr rows are FormalParamList's vs
//  ConcreteParamList's epsilon reduces, the accepted `T name(` shape
//  on the new arm.
//Route note: '&' never shifts in any expression-completion state. The
//statement-head/init-context bitwise readings reduce through
//Expression-only states (no HeadType items), and the three bitwise
//guards in tests/test_compiler/test_ref_declarator.cpp (init,
//subscript, call) pin that. Deleted with this change: the Route C
//wrapper family DeclLocal/HeadTypeScan/HeadTypeScanRef/HeadTypeMarked/
//ReturnSlot/ReturnSlotFlagged (interim measurement 44 sr + 8 rr,
//rejected). Also removed with it: the `%prec P_Then` on
//`Expression: IdentifierExpr` (Route C baggage; the identifier
//state's only conflict is the '&' reduce/reduce, resolved by rule
//order) and the ScriptScanner probe extension that armed
//`Box<int>&`-shaped openers (unnecessary — the plain-'<' HeadType arms
//complete HeadType directly and the '&' declarator shift follows).
//Re-measured 2026-11-27 (v0.13.13a Task 4 review, bison 3.8.2): the
//totals are 56 shift/reduce + 12 reduce/reduce. The 2026-11-20 header
//bump (35 → 50, "the lambda cover grammar's 15 s/r") was written
//without a bison run: the lambda cover commit itself measures 56/12
//— its parent 92b07199 measures 35/12, and neither later grammar edit
//(5ec27b96, 892901c3) moved the counts. The +21 sits entirely in the
//new lambda-body extension state, not +15; the header's mechanism
//note held throughout, only its counts were wrong. Full census
//re-derived from the then-current .output, every family identity
//verified from its state-table items; the 2026-11-17 families' homes:
//- the top-level boundary vs the AccessTypeEmpty epsilon reduce (2 sr).
//- `HeadType: MemberExpr .` vs `Expression: MemberExpr .` over '&'
//  (1 rr each, statement-head and expression twins).
//- the same '&' rr on the identifier spellings, plus the generic-head
//  '<' sr row (1 sr + 1 rr each).
//- catch/finally after a nested try (2 sr).
//- the `T name(` empty-parens family (1 sr + 2 rr).
//- '.' continuation after a dotted type name (TypeName vs
//  QualifiedType, both spellings; 1 sr each).
//- '<' in `as` position (AsGenericTarget; 1 sr).
//- the lambda cover (21 sr, NEW): `LambdaExpr: ParenPrefix OT_Arrow
//  Expression .` vs every Expression continuation lookahead
//  (arithmetic, relational, bitwise, `as`, '.', '[' — 21 tokens; the
//  body terminators ',' ')' ';' ']' are not continuations and stay
//  conflict-free); shift extends the body greedily (TestGreedyBody).
//- the const-flagged twin of the empty-parens family (1 sr + 2 rr).
//- the empty-parens body-context first declarator (LocalDeclList; 1 sr).
//- the empty-parens top-level header alone (1 sr).
//- NameExpr vs Expression in the top-level direct-init argument
//  ('&'/'.'/'<'; 1 sr + 2 rr).
//- the empty-parens generic header `f<T>(` (1 sr).
//- the '&'-header empty-parens family (epsilon rr pair; 1 sr + 2 rr).
//- the '&'-header and '&'-generic-header empty-parens alones (1 sr
//  each).
//- the empty-parens continuation declarator (`T a, b(`; 1 sr).
//- ClassMember's NodeFlag-singular vs NodeFlagsNonEmpty-plural
//  overlap (16 sr).
//Sums: 56 sr + 12 rr exactly; nothing new was accepted beyond the
//lambda cover's already-described family.
//Re-measured 2026-11-27 (v0.13.13a Task 5, bison 3.8.2): the postfix-
//call arms — `Expression: Expression '(' ConcreteParamList ')'` and the
//`Statement: Expression ';'` wrapper — move the totals 56/12 → 62/12.
//The six new shift/reduce conflicts, each read from the state tables
//and resolved as intended:
//- '(' after a bare identifier in the plain expression-head, the
//  named-argument and the arm-restricted identifier contexts —
//  `InvokeExpr: TT_Identifier . '('` shifts against the
//  `IdentifierExpr: TT_Identifier .` default reduce (the reduce's
//  lookahead gained '(' from the new postfix arm). Shift keeps the
//  named-call name shape, so `mk(1)` never degrades into the
//  callee-expression shape. Pinned by the ToString shape legs in
//  tests/test_compiler/test_lambda_parse.cpp TestPostfixCallShapes
//  (the `mk(1)` name shape vs the `(cb)(1)` parenthesized callee
//  shape) and by every e2e named-call leg.
//- ';' after a MemberExpr in statement position — `InvokeStmt:
//  MemberExpr . ';'` shifts against `Expression: MemberExpr .`. Shift
//  keeps the member-statement shape, so `d.set(1, 10);` stays an
//  InvokeStmt(MemberExpr) instead of falling into the new
//  expression-statement arm's diagnostic. Pinned by every member-call
//  statement leg — e.g. the `d.set(1, 10);` statements of
//  tests/e2e/dict_int_int_basic.n.
//- ';' after an InvokeExpr — `InvokeStmt: InvokeExpr . ';'` shifts
//  against `Expression: InvokeExpr .`. Both readings build the same
//  SnInvokeStmt; the shift just keeps the existing shorter path.
//  Pinned by every call-statement leg, e.g. the `fns[0](7);` leg of
//  tests/e2e/lang_value_call_chain.n.
//- '(' joins the lambda-body extension set — the greedy body absorbs
//  a call suffix instead of closing the lambda: `(int n) -> fns[0](n)`
//  calls `fns[0]` inside the body. Pinned by the call-suffix leg
//  added to TestGreedyBody in tests/test_compiler/test_lambda_parse.cpp.
//Sums: 62 sr + 12 rr exactly.
//Re-measured 2026-11-28 (v0.13.14 Task 5, bison 3.8.2): the qualified
//generic spellings move the totals 56/12 -> 59/12 (+3 sr, +0 rr).
//Correction first, found while verifying this re-measure: the
//2026-11-20 header entry had misrecorded the lambda cover grammar as
//+15 sr (50/12); regenerating the .output commit-by-commit measures
//042d4100 (the lambda cover commit) at +21 sr (56/12) — the greedy-body
//state alone carries 21 operator lookaheads, so the prose above stood
//and only the two counts were wrong. The three new conflicts, all sr,
//all resolved by bison's shift default to the generic reading:
//- the statement-head member-chain states (1 sr each, joining their
//  pre-existing '&' rr) — HeadType's new `MemberExpr '<'` arms shift
//  against Expression's comparison reduce, so `lib.Box<int> b;` parses
//  as a declaration. The member-chain twin of the identifier states'
//  pre-existing generic-head '<' family; bare comparison statements
//  were already rejected outright, so the narrowing is zero — only
//  dead spellings become declarations.
//- the as-position TypeName state (1 sr, joining the pre-existing '.'
//  sr) — the qualified AsGenericTarget twin and the as-family OT_TypeLt
//  arm shift '<' against the TypeName reduce, the qualified twin of
//  the bare family. This is the generic_as_comparison_qualified flip
//  pin: the last comparison-shaped `as` spelling turns red by design.
//The qualified receiver arm (QualifiedGenericReceiver's MemberExpr
//member, the call/construction/static-continuation spellings) adds
//ZERO conflicts — OT_TypeLt never competes with a comparison reduce
//(the conflict-identity multiset is unchanged, verified by diffing the
//[reduce using rule N (Name)] marks of both revisions).
//Re-measured 2026-11-30 (dual-line merge closeout, bison 3.8.2): the
//union of both lines' accepted families measures 74 sr + 12 rr —
//one more sr than the arithmetic of the two ledgers (73). The extra
//conflict is a genuine cross-line interaction, not a family drift: in
//statement position, a QUALIFIED generic receiver postfix call
//(`lib.mk<int>(1);`) now holds `InvokeStmt: QualifiedGenericReceiver
//'(' ConcreteParamList ')' ';'` shifting ';' against
//`Expression: QualifiedGenericReceiver '(' ConcreteParamList ')' .` —
//dev's expression-statement wrapper (the postfix-call statement arm)
//meeting the master line's qualified receiver arm; neither grammar
//alone reaches the state (the master line's receiver arm measured zero
//because the Expression-statement wrapper did not exist there, and dev
//has no QualifiedGenericReceiver at all). Shift resolves to the
//InvokeStmt reading, the same discipline as the unqualified InvokeExpr
//';' twin. Everything else is the two ledgers' documented families
//landing in shared cores — the statement-head MemberExpr core now
//carries dev's ';' and the master line's '<' over the same Expression
//reduce, and the as-position TypeName '<' keeps its single qualified
//twin. Sums verified from the regenerated .output by token-level
//multiset diff against both parent revisions: +2 '<' and +1 TypeName
//(master's qualified-generic families) and +1 ';' (the interaction)
//over the dev line; rr unchanged at 12.
//Re-measured 2026-11-30 (v0.13.15 Task 1, bison 3.8.2): the generic
//base spellings — four arms on the ':' arm's body nonterminal BaseName
//(mirroring the ImplementsName family: `: Name<Args>` /
//`: lib.Name<Args>`, both angle spellings, plain-'<' with the mid-rule
//depth increment) — add ZERO conflicts: the totals hold at 74 sr + 12
//rr. After ':' a '<' following a type head has no competing production
//(no comparison or lambda continuation is reachable in the base
//position), so bison's shift default never faces a rival reading.
//Placement lesson from the first attempt: the arms must hang on the
//':' arm's BODY, not beside it as ClassInheritOpt alternatives —
//after ':' the state's closure contains only the ':'-arm item, so
//sibling alternatives are reachable solely through the
//TypeParamsOpt-preceding state and arm a bogus colon-less base
//spelling (the parser reported a syntax error on the '<' while the
//tables looked armed; the .output's per-state goto exposed it).
//TypeName remains un-armed, so the as-position families are untouched.
//Re-measured 2026-12-08 (v0.13.19 Task 1, bison 3.8.2): the type-
//parameter constraint position — `TypeParam: TT_Identifier ConstraintOpt`,
//`ConstraintOpt: ':' TypeConstraint`, TypeConstraint's kind-family arms
//(KT_Number/KT_Ordered), the nominal ConstraintName family (a verbatim
//mirror of the BaseName arm set, plain-'<' arm included with the mid-rule
//depth increment) and the 14 type-keyword rejection arms — moves the
//totals 74/12 -> 74/38 (+26 rr, zero sr). The 26 new rr rows, each read
//from the state tables: after ':' the closure of the ConstraintOpt item
//spans the whole type-name chain down to `IdentifierExpr: KT_* .`, so
//each of the 13 type keywords that also leads an IdentifierExpr arm
//(the 12 scalar kinds + KT_String; KT_Void leads no expression arm, so
//it keeps a conflict-free single-item state) puts both reduces into one
//state, and they collide on exactly the two lookaheads that close a
//constraint — ',' (a next parameter follows) and '>' (the list ends).
//Bison resolves r/r by declaration order and the TypeConstraint arms
//sit above the expression grammar at this file's bottom, so the
//rejection arm wins on both closers: `class Bad<T: int>` reports the
//constraint diagnostic instead of silently reading the keyword as a
//nominal target (which resolved into a wrong-position class error).
//Isolation: the merged state is reachable only through the ConstraintOpt
//item — the type-argument spellings (`Array<int>`, `f<int>(...)`) and
//every expression spelling shift the keywords from their own states and
//keep the IdentifierExpr reductions, so no other position sees the
//resolution and the unconstrained generic path is untouched. The
//ConstraintOpt epsilon and the family arms add zero sr: after ':' in
//the parameter position no expression continuation is reachable (the
//same ':'-arm-body isolation the 2026-11-30 v0.13.15 entry records for
//BaseName), and the number/ordered keywords lead no IdentifierExpr arm,
//so they reduce by default with no rival reading. Pinned by
//tests/e2e/generic_constraint_decl_ok.n (all three declaration surfaces
//parse and run) and tests/e2e/err_generic_constraint_type_keyword.n
//(the rejection diagnostic).
NameExpr:	IdentifierExpr %prec P_TypePrefix { $$ = new SnNameExpr($1, @1); } ;

//Type non-terminal used in type contexts (declarations, params, fields).
//Uses OT_Brackets ('[]' as single token) to disambiguate array type
//suffix from subscript expression (arr[i]).
//The array suffix produces a dedicated SnArrayTypeExpr node, keeping
//SnNameExpr focused on plain name expressions.
//Phase 8e-3: the generic spellings produce SnGenericTypeExpr for
//generic types like List<T>. Both angle spellings exist (2026-10-28
//merge): OT_TypeLt for scan-flagged names (built-ins + Promise) and
//plain '<' for user-declared generics, whose names cannot live in a
//scan-time set. The openers are distinct tokens, so the sister
//productions never compete over one lookahead.
// Plain openers use TypeClose without touching scanner state.
Type:	NameExpr		{ $$ = $1; } |
				QualifiedType	{ $$ = $1; } |
				IdentifierExpr OT_TypeLt TypeList TypeClose	{ $$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $3, @1); } |
				IdentifierExpr '<' TypeList TypeClose	{ $$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $3, @1); } |
				//v0.13.14 (T5): the qualified-instance spellings —
				//`lib.Box<int>` at type positions (fields, params,
				//return types, type arguments). The base rides
				//QualifiedType, so the generic use resolves through the
				//module-anchored template lookup; both angle spellings
				//mirror the bare arms above (OT_TypeLt covers a
				//scan-flagged member name such as a module's own List,
				//plain '<' with TypeClose covers
				//declared templates).
				QualifiedType OT_TypeLt TypeList TypeClose	{ $$ = new SnGenericTypeExpr($1, $3, @1); } |
				QualifiedType '<' TypeList TypeClose	{ $$ = new SnGenericTypeExpr($1, $3, @1); } |
				//Phase 13: void in the first type-arg slot (func's return
				//slot). KT_Void never derives Type, so the void spellings
				//need their own sister productions; the void node must be a
				//real type argument so `func<void,int>` and `func<int>`
				//produce different GenericInstKeys.
				IdentifierExpr OT_TypeLt KT_Void TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
						$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
							new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
					} |
				IdentifierExpr '<' KT_Void TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
						$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
							new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
					} |
				IdentifierExpr OT_TypeLt KT_Void ',' TypeList TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
						$5->insert($5->begin(), pVoid);
						$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $5, @1);
					} |
				IdentifierExpr '<' KT_Void ',' TypeList TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
						$5->insert($5->begin(), pVoid);
						$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $5, @1);
					} |
				//0.8.3: func is a keyword; its generic spellings mirror
				//the NameExpr ones above but start from KT_Func and create
				//the base-name node from kBuiltinFuncTypeName. The func
				//keyword is always scan-flagged, so only the OT_TypeLt
				//spelling is reachable here. v0.13.9 phase 3: the argument
				//slots ride FuncTypeList so `func<int&>` parses.
				KT_Func OT_TypeLt FuncTypeList TypeClose	{
						$$ = MakeFuncType($3, @1);
					} |
				KT_Func OT_TypeLt KT_Void TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
						$$ = MakeFuncType(
							new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
					} |
				KT_Func OT_TypeLt KT_Void ',' FuncTypeList TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
						$5->insert($5->begin(), pVoid);
						$$ = MakeFuncType($5, @1);
					} |
				Type OT_Brackets	{ $$ = new SnArrayTypeExpr($1, @2); } |
				Type OT_BracketsND	{ $$ = MakeArrayTypeND($1, @2, $2, parser); } ;

//v0.13.9 phase 3: the '&' reference mark rides a Type wherever the
//grammar holds only type items (formal params, foreach heads, member
//methods, enum methods). Expression-context heads never read '&' here —
//they route through the statement-head/DeclHeader arms instead, which
//keeps '&' out of Type's lookahead in the shared statement-head states.
TypeRef:	Type	{ $$ = $1; } |
			Type '&'	{ $1->AddFlags(NF_Ref); $$ = $1; } ;

//Qualified type reference for UNAMBIGUOUS type positions (params, fields,
//catch, foreach, return types, type arguments, new): "ns.Type" /
//"a.b.Type". It starts from a NameExpr and requires at least one '.', so
//a lone identifier stays a plain NameExpr and never collides over a
//single token. These positions do not pass through the statement-head
//state where a declaration and an expression statement are ambiguous,
//so the NameExpr-led chain does not create a reduce/reduce there. The
//segments drive ExprResolver's module lookup. Generic/array suffixes
//stay on the outer Type rule.
QualifiedType:	NameExpr '.' TT_Identifier {
					auto* pFirst = static_cast<SnIdentifierExpr*>($1->Expr());
					$$ = new SnQualifiedTypeExpr(pFirst->Name(), *$3, @1);
					delete $1;
					delete $3;
				} |
				QualifiedType '.' TT_Identifier {
					auto* pQ = static_cast<SnQualifiedTypeExpr*>($1);
					pQ->AppendSegment(*$3);
					delete $3;
					$$ = $1;
				} ;

//HeadType: a type at a STATEMENT HEAD (a local declaration), where a
//declaration and an expression statement are otherwise
//indistinguishable. The dotted chain is parsed with the normal member-
//access shifts (bison keeps shifting '.'), and is reduced to a type
//only once the token after the chain proves it is a declaration — that
//token is the variable-name identifier (`a.b c;`); '=' / ';' / '.' / an
//operator instead mean an expression statement (`a.b;`, `a.b = ...;`).
//LALR keeps only the viable reduction per lookahead. Plain/generic/
//array spellings are included so all local declarations route here.
HeadType:	IdentifierExpr {
				$$ = new SnNameExpr($1, @1);
			} |
			//Dual angle spellings, same rule as Type above: OT_TypeLt
			//for scan-flagged names, plain '<' for user-declared
			//generics. Distinct openers, no shared lookahead.
			//v0.13.9 phase 3 (v3 grammar): every '&'-declarator consumer
			//holds an INLINE `HeadType '&' ...` arm, so post-type states
			//keep shift-only '&' actions. The accepted reduce/reduce at
			//the statement-head identifier state resolves HeadType-first
			//(earlier rule) and routes into those declarator arms;
			//init contexts hold no HeadType items, so bitwise '&' stays
			//an expression operator there. See the conflict ledger in
			//this file's header.
			IdentifierExpr OT_TypeLt TypeList TypeClose {
				$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $3, @1);
			} |
			IdentifierExpr '<' TypeList TypeClose {
				$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $3, @1);
			} |
			IdentifierExpr OT_TypeLt KT_Void TypeClose {
				auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
				$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
					new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
			} |
			IdentifierExpr '<' KT_Void TypeClose {
				auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
				$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
					new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
			} |
			IdentifierExpr OT_TypeLt KT_Void ',' TypeList TypeClose {
				auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
				$5->insert($5->begin(), pVoid);
				$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $5, @1);
			} |
			IdentifierExpr '<' KT_Void ',' TypeList TypeClose {
				auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
				$5->insert($5->begin(), pVoid);
				$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $5, @1);
			} |
			MemberExpr {
				$$ = MakeQualifiedChainBase($1, @1);
			} |
			//v0.13.14 (T5): the qualified-instance declaration —
			//`lib.Box<int> b;`. The dot chain rides MemberExpr like the
			//arm above, and both angle spellings then wrap the qualified
			//base in the generic node. Statement-head comparison shapes
			//are unaffected: a bare comparison is not a legal statement
			//form (probed 2026-11-28: `3 < z;` dies at the statement
			//rule), so these arms only turn dead spellings into
			//declarations.
			MemberExpr OT_TypeLt TypeList TypeClose {
				$$ = new SnGenericTypeExpr(MakeQualifiedChainBase($1, @1), $3, @1);
			} |
			MemberExpr '<' TypeList TypeClose {
				$$ = new SnGenericTypeExpr(MakeQualifiedChainBase($1, @1), $3, @1);
			} |
			//0.8.3: func is a keyword; its generic spellings mirror
			//the IdentifierExpr ones above but start from KT_Func and
			//create the base-name node from kBuiltinFuncTypeName. The
			//keyword is always scan-flagged, so only the OT_TypeLt
			//spelling is reachable. v0.13.9 phase 3: the argument
			//slots ride FuncTypeList so `func<int&>` parses.
			KT_Func OT_TypeLt FuncTypeList TypeClose {
				$$ = MakeFuncType($3, @1);
			} |
			KT_Func OT_TypeLt KT_Void TypeClose {
				auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
				$$ = MakeFuncType(
					new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
			} |
			KT_Func OT_TypeLt KT_Void ',' FuncTypeList TypeClose {
				auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
				$5->insert($5->begin(), pVoid);
				$$ = MakeFuncType($5, @1);
			} |
			HeadType OT_Brackets {
				$$ = new SnArrayTypeExpr($1, @2);
			} |
			HeadType OT_BracketsND {
				$$ = MakeArrayTypeND($1, @2, $2, parser);
			} ;

//ParenHeadType: the group-position twin of HeadType (lambda/closure
//plan Task 2). Same deferred-reduction shape — dotted chains ride
//MemberExpr and only the parameter-name identifier proves the type
//reading — but with a different ambiguity policy, because a
//parenthesized group is an EXPRESSION position while a statement head
//is a declaration position. HeadType's identifier state resolves the
//accepted reduce/reduce HeadType-first and its consumers hold inline
//'&' declarator arms, so statement heads read ident-first as
//declarations. The twin deliberately omits the plain-'<' generic arms
//and any '&' declarator: '.', '&' and '<' then have no type-side
//viability in the twin's identifier state and route to member access,
//bitwise-and and comparison — the pre-existing parenthesized-expression
//behavior every existing source relies on (stdlib/regex.n's
//`(mFlags & kFlagDot)` idiom, `(mPos < mCpCount)` guards). What remains
//type-only (ident-followed-by-ident, OT_TypeLt generics, OT_Brackets
//arrays) keeps the twin's identifier state conflict-free. A lambda
//parameter typed `int&` therefore arrives as the binary `int & x`;
//the LambdaExpr action reinterprets it once the arrow confirms the
//parameter reading (FoldBareIdentifierParams). A user-generic head
//spelled with plain '<' reinterprets through the same channel
//(v0.13.20 Task 11, FoldGenericHeadParam); the NESTED user spelling
//stays unreachable — the scanner arms the glued-closer depth only
//through scan-flagged names, so a user name's `>>` emits the shift
//operator and no parse shape reaches the reinterpretation — while
//OT_TypeLt (scan-flagged builtin names) arms directly. v0.13.14 T5
//(D6): the
//qualified instance spellings are deferred at this position in both
//angle forms — the plain spelling is the one the probe cannot arm
//here (the parameter-name identifier follows the '>'), and admitting
//an OT_TypeLt MemberExpr arm would disturb the twin's conflict-free
//identifier state for an exotic shape (a scan-flagged member name in
//a qualified chain as a group-parameter type).
ParenHeadType:	IdentifierExpr {
					$$ = new SnNameExpr($1, @1);
				} |
				IdentifierExpr OT_TypeLt TypeList TypeClose {
					$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $3, @1);
				} |
				IdentifierExpr OT_TypeLt KT_Void TypeClose {
					auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
					$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1),
						new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
				} |
				IdentifierExpr OT_TypeLt KT_Void ',' TypeList TypeClose {
					auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
					$5->insert($5->begin(), pVoid);
					$$ = new SnGenericTypeExpr(new SnNameExpr($1, @1), $5, @1);
				} |
				MemberExpr {
					$$ = MakeQualifiedChainBase($1, @1);
				} |
				KT_Func OT_TypeLt FuncTypeList TypeClose {
					$$ = MakeFuncType($3, @1);
				} |
				KT_Func OT_TypeLt KT_Void TypeClose {
					auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
					$$ = MakeFuncType(
						new std::vector<nlang::SnFieldExpr*>{ pVoid }, @1);
				} |
				KT_Func OT_TypeLt KT_Void ',' FuncTypeList TypeClose {
					auto* pVoid = new SnIdentifierExpr(NK_Void, @3);
					$5->insert($5->begin(), pVoid);
					$$ = MakeFuncType($5, @1);
				} |
				ParenHeadType OT_Brackets {
					$$ = new SnArrayTypeExpr($1, @2);
				} |
				ParenHeadType OT_BracketsND {
					$$ = MakeArrayTypeND($1, @2, $2, parser);
				} ;

//A single type argument inside `<...>`: a plain type, or an
//out-marked type. v0.13.9 phase 4: the out arms are diagnostic
//anchors only — RejectInvalidTypeArg reports the retirement on every
//NF_Out node; nothing keys or compares the flag anymore.
TypeArg:	Type {
						$$ = $1;
					} |
					KT_Out Type {
						$2->AddFlags(NF_Out);
						$$ = $2;
					} ;

//Comma-separated list of type arguments inside `<...>`. Used by
//the generic Type rule above and the anchored `func<...>(...)` arm.
TypeList:	TypeArg {
						$$ = new std::vector<nlang::SnFieldExpr*>{ $1 };
					} |
					TypeList ',' TypeArg {
						$1->push_back($3);
						$$ = $1;
					} ;

//v0.13.9 phase 3: argument list of a func TYPE spelling. Sister of
//TypeArg with the '&' mark added; `out int&` stays a syntax error and
//plain generic arms keep plain TypeList, so `List<int&>` is rejected.
FuncTypeArg:	Type {
						$$ = $1;
					} |
					KT_Out Type {
						$2->AddFlags(NF_Out);
						$$ = $2;
					} |
					Type '&' {
						$1->AddFlags(NF_Ref);
						$$ = $1;
					} ;

FuncTypeList:	FuncTypeArg {
						$$ = new std::vector<nlang::SnFieldExpr*>{ $1 };
					} |
					FuncTypeList ',' FuncTypeArg {
						$1->push_back($3);
						$$ = $1;
					} ;

Expression:	ParenthesesExpr	%dprec 2 { $$ = $1; } |
				MemberExpr		%dprec 2 { $$ = $1; } |
				LiteralExpr		{ $$ = $1; } |
				InvokeExpr		%dprec 2 { $$ = $1; } |
				IdentifierExpr	{ $$ = $1; } |
				SubscriptExpr		{ $$ = $1; } |
				KT_This		{ $$ = new SnThisExpr(@1); } |
				KT_Null		{ auto* _nl = new SnLiteralExpr(*RnInt32::Instance(), 0, @1); _nl->AddFlags(NF_NullLiteral); $$ = _nl; } |
				//v0.13.1 D4: typeName(Type) — the canonical name of a
				//type as a string. KT_TypeName leads no other rule, so the
				//parenthesized Type (the same nonterminal the unambiguous
				//type positions use) needs no dedicated state.
				KT_TypeName '(' Type ')'	{ $$ = new SnTypeNameExpr($3, @1); } |
				//v0.13.20 Task 10 (spec D-9): default(Type) — the
				//documented zero of the named type. KT_Default also
				//leads the switch DefaultCase arm, but the two never
				//compete on one lookahead: '(' continues here, ':'
				//continues DefaultCase.
				KT_Default '(' Type ')'	{ $$ = new SnDefaultExpr($3, @1); } |
				//Phase 8e-6: bare `[...]` array/list literal. Only the bracket
				//form is allowed bare; dict/struct `{...}` requires an anchored
				//type (`Vec{...}`) because bare `{...}` would LALR-conflict
				//with Paragraph (block statement).
				'[' InitEntries ']'	{ $$ = new SnInitListExpr(nullptr, *$2, true, @1); delete $2; } |
				//0.9.13 B5: the lexer collapses `[]` into one OT_Brackets token.
				OT_Brackets	{ auto* pEmpty = new std::vector<nlang::InitEntry>(); $$ = new SnInitListExpr(nullptr, *pEmpty, true, @1); delete pEmpty; } |
				//0.9.0: anchored brace init `Vec{x: 1, y: 2}`. The identifier
				//reads as a type name at resolve time.
				//No LALR conflict: a legal
				//program never places '{' after a completed expression.
				TT_Identifier '{' InitEntries '}' {
					auto* pId = new SnIdentifierExpr($1, @1);
					auto* pName = new SnNameExpr(pId, @1);
					$$ = new SnInitListExpr(pName, *$3, false, @1);
					delete $3;
				} |
				//0.10.8 D1: anchored generic instantiation literal
				//`List<int>{60}`. The opener is the dedicated OT_TypeLt
				//(scan-flagged generic names only): as an Expression
				//production it must never compete with the comparison
				//'<' — a plain-'<' opener here would flip every
				//`a < b` expression state to the generic reading
				//(0.11 merge re-measure). Since 0.13.1a Task 3 declared
				//generics gained expression-position use too, through
				//QualifiedGenericReceiver on the probe-created OT_TypeLt
				//(below); their type contexts still parse on the
				//plain-'<' arms. In this state '{' shifts
				//(the literal) and a name reduces the type.
				IdentifierExpr OT_TypeLt TypeList TypeClose '{' InitEntries '}' {
					$$ = new SnInitListExpr(
						new SnGenericTypeExpr(new SnNameExpr($1, @1), $3, @1),
						*$6, false, @1);
					delete $6;
				} |
				//0.13.1a Task 3: constructor call on an explicit
				//instantiation — `Hold<int>(5)`. The receiver is the
				//probe-created QualifiedGenericReceiver; SnNewExpr takes
				//the class name as a SnFieldExpr and the argument list
				//exactly like the SnInvokeExpr arm does.
				QualifiedGenericReceiver '(' ConcreteParamList ')' {
					//0.13.1c identity rescue: keep the verbatim bytes —
					//when this spelling turns out to be a misread
					//comparison shape, the rescue re-parses exactly what
					//was written, not an AST re-render.
					auto *pNew = new SnNewExpr($1, $3, @1);
					pNew->SpanText(parser.CaptureSpanText(@1, @4));
					$$ = pNew;
				} |
				//v0.13.13a D-3: the call suffix joins the general postfix
				//chain — any value expression can be called if it
				//resolves to a func<...> value (`fns[0](1)`, `(cb)(1)`,
				//`mk(1)(2)`). The identifier position never reaches this
				//arm: after `TT_Identifier` the '(' shifts into the
				//InvokeExpr arm (conflict ①, shift wins), so bare named
				//calls keep their SnInvokeExpr name shape. The callee-
				//expression resolution gates the type and the resolver
				//reports the not-callable diagnostic (value-call channel,
				//ExprResolverInvoke.cpp).
				Expression '(' ConcreteParamList ')' %dprec 1 {
					$$ = new SnInvokeExpr($1, $3, @1);
				} |
				Expression '+' Expression	%dprec 1 { $$ = new SnBinaryExpr(SnBinaryExpr::OP_Add, $1, $3, @1); } |
				Expression '-' Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Sub, $1, $3, @1); } |
				Expression '*' Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Mul, $1, $3, @1); } |
				Expression '/' Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Div, $1, $3, @1); } |
				Expression '%' Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Mod, $1, $3, @1); } |
				Expression '<' Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Less, $1, $3, @1); } |
				Expression OT_LE Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_LessEqual, $1, $3, @1); } |
				Expression '>' Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Greater, $1, $3, @1); } |
				Expression OT_GE Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_GreaterEqual, $1, $3, @1); } |
				//0.9.9: shift operators; tokens and precedence existed since
				//0.7.5 (between relational and additive), productions did not.
				Expression OT_LSH Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Shl, $1, $3, @1); } |
				Expression OT_GluedGt '>' Expression %prec OT_RSH { $$ = new SnBinaryExpr(SnBinaryExpr::OP_Shr, $1, $4, @1); } |
                Expression OT_RSH Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Shr, $1, $3, @1); } |
				//v0.13.7: bitwise family; tokens and precedence existed
				//since 0.7.5, productions did not (same history as shift).
				Expression '&' Expression		{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_BitAnd, $1, $3, @1); } |
				Expression '^' Expression		{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_BitXor, $1, $3, @1); } |
				Expression '|' Expression		{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_BitOr, $1, $3, @1); } |
				Expression OT_EQ Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Equal, $1, $3, @1); } |
				Expression OT_NE Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_NotEqual, $1, $3, @1); } |
				Expression OT_AND Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_LogicalAnd, $1, $3, @1); } |
				Expression OT_OR Expression	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_LogicalOr, $1, $3, @1); } |
				'-' Expression %prec P_Minus	{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_Neg, $2, @1); } |
				'+' Expression %prec P_Minus	{ $$ = $2; } |
				'!' Expression					{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_LogicalNot, $2, @1); } |
				'~' Expression					{ $$ = new SnBinaryExpr(SnBinaryExpr::OP_BitNot, $2, @1); } |
				Expression KT_As TypeName		%dprec 3 { $$ = new SnAsExpr($1, $3, @2); } |
				//v0.14.31: `expr is Type` — a type test in bool position.
				//The node reuses SnAsExpr's operand/target slots under the
				//type-test flag; the resolver classifies it as bool.
				Expression KT_Is TypeName		%dprec 3 { $$ = new SnAsExpr($1, $3, @2, true); } |
				Expression KT_Is AsGenericTarget %dprec 3
					{ $$ = new SnAsExpr($1, $3, @2, true); } |
				Expression KT_Is TypeName OT_Brackets %dprec 3
					{ $$ = new SnAsExpr($1, new SnArrayTypeExpr($3, @4), @2, true); } |
				Expression KT_Is TypeName OT_BracketsND %dprec 3
					{ $$ = new SnAsExpr($1,
						MakeArrayTypeND($3, @4, $4, parser), @2, true); } |
				Expression KT_Is AsGenericTarget OT_Brackets %dprec 3
					{ $$ = new SnAsExpr($1, new SnArrayTypeExpr($3, @4), @2, true); } |
				Expression KT_Is AsGenericTarget OT_BracketsND %dprec 3
					{ $$ = new SnAsExpr($1,
						MakeArrayTypeND($3, @4, $4, parser), @2, true); } |
				//v0.13.15 Task 11: the as-target gains the func spellings —
				//`o as func<int, int>` binds the target signature into the
				//TypeDesc constant pool (OP_CheckCastFunc). The keyword is
				//always scan-flagged, so only the OT_TypeLt spelling exists
				//(the Type-context func arms' rule); the node is the same
				//MakeFuncType generic spelling the type positions build, and
				//the resolver's builtin-generic dispatch resolves it.
				Expression KT_As KT_Func OT_TypeLt FuncTypeList TypeClose	{
						$$ = new SnAsExpr($1, MakeFuncType($5, @3), @2);
					} |
				Expression KT_As KT_Func OT_TypeLt KT_Void TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @4);
						$$ = new SnAsExpr($1,
							MakeFuncType(
								new std::vector<nlang::SnFieldExpr*>{ pVoid }, @3),
							@2);
					} |
				Expression KT_As KT_Func OT_TypeLt KT_Void ',' FuncTypeList TypeClose	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @4);
						$7->insert($7->begin(), pVoid);
						$$ = new SnAsExpr($1, MakeFuncType($7, @3), @2);
					} |
				//v0.13.16 Task 5 (D-7): the func element arrays —
				//`o as func<int, int>[]` and the OT_BracketsND twin.
				//The same three signatures as the bare arms above,
				//mirrored with the array suffix twins of the generic
				//targets (see the IdentifierExpr OT_Brackets family
				//below). The keyword is always scan-flagged, so the
				//opener is OT_TypeLt only (no plain-'<' twin — the
				//func spelling never reaches AsGenericTarget) and the
				//scanner's keyword rule already opened the generic
				//depth, so no mid-rule depth action belongs here.
				Expression KT_As KT_Func OT_TypeLt FuncTypeList TypeClose OT_Brackets	{
						$$ = new SnAsExpr($1,
							new SnArrayTypeExpr(MakeFuncType($5, @3), @7), @2);
					} |
				Expression KT_As KT_Func OT_TypeLt KT_Void TypeClose OT_Brackets	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @4);
						$$ = new SnAsExpr($1,
							new SnArrayTypeExpr(
								MakeFuncType(
									new std::vector<nlang::SnFieldExpr*>{ pVoid }, @3),
								@7),
							@2);
					} |
				Expression KT_As KT_Func OT_TypeLt KT_Void ',' FuncTypeList TypeClose OT_Brackets	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @4);
						$7->insert($7->begin(), pVoid);
						$$ = new SnAsExpr($1,
							new SnArrayTypeExpr(MakeFuncType($7, @3), @9), @2);
					} |
				Expression KT_As KT_Func OT_TypeLt FuncTypeList TypeClose OT_BracketsND	{
						$$ = new SnAsExpr($1,
							MakeArrayTypeND(MakeFuncType($5, @3), @7, $7, parser), @2);
					} |
				Expression KT_As KT_Func OT_TypeLt KT_Void TypeClose OT_BracketsND	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @4);
						$$ = new SnAsExpr($1,
							MakeArrayTypeND(
								MakeFuncType(
									new std::vector<nlang::SnFieldExpr*>{ pVoid }, @3),
								@7, $7, parser),
							@2);
					} |
				Expression KT_As KT_Func OT_TypeLt KT_Void ',' FuncTypeList TypeClose OT_BracketsND	{
						auto* pVoid = new SnIdentifierExpr(NK_Void, @4);
						$7->insert($7->begin(), pVoid);
						$$ = new SnAsExpr($1,
							MakeArrayTypeND(MakeFuncType($7, @3), @9, $9, parser), @2);
					} |
				//v0.13.1 D5: the as-target gains the generic spelling —
				//`o as Box<int>` distinguishes instantiations of one erased
				//template row (the descriptor check joins OP_CheckCast).
				//Both angle spellings mirror Type's generic arms: OT_TypeLt
				//for scan-flagged names (built-ins), plain '<' for user-declared templates.
				Expression KT_As IdentifierExpr OT_TypeLt TypeList TypeClose	{
						$$ = new SnAsExpr($1,
							new SnGenericTypeExpr(new SnNameExpr($3, @3), $5, @3), @2);
					} |
				//v0.13.14 (T5): the qualified twin —
				//`h as lib.Pair<string, int>`. The OT_TypeLt spelling
				//arms here; the plain-'<' twin rides AsGenericTarget
				//below so the bracket variants inherit it too.
				Expression KT_As QualifiedType OT_TypeLt TypeList TypeClose	{
						$$ = new SnAsExpr($1,
							new SnGenericTypeExpr($3, $5, @3), @2);
					} |
				//v0.13.1 D5: the plain-'<' generic target routes through
				//AsGenericTarget (one mid-rule depth increment for the
				//whole family — see its rule).
				Expression KT_As AsGenericTarget	{
						$$ = new SnAsExpr($1, $3, @2);
					} |
				//v0.13.1 D5: the annotated array of instantiations —
				//`o as Box<string>[]`. The element check joins the rank
				//check (OP_CheckArrayType + the element descriptor row).
				Expression KT_As IdentifierExpr OT_TypeLt TypeList TypeClose OT_Brackets	{
						$$ = new SnAsExpr($1,
							new SnArrayTypeExpr(
								new SnGenericTypeExpr(new SnNameExpr($3, @3), $5, @3), @7),
							@2);
					} |
				Expression KT_As AsGenericTarget OT_Brackets
					{ $$ = new SnAsExpr($1, new SnArrayTypeExpr($3, @4), @2); } |
				Expression KT_As IdentifierExpr OT_TypeLt TypeList TypeClose OT_BracketsND	{
						$$ = new SnAsExpr($1,
							MakeArrayTypeND(
								new SnGenericTypeExpr(new SnNameExpr($3, @3), $5, @3),
								@7, $7, parser), @2);
					} |
				Expression KT_As AsGenericTarget OT_BracketsND
					{ $$ = new SnAsExpr($1, MakeArrayTypeND($3, @4, $4, parser), @2); } |
				//v0.12.7: the as-target gains the bracket spellings — the
				//boundary rank check (OP_CheckArrayRank) is the whole point
				//of `dyn as int[]`. The generic spelling adds nothing as a
				//target (it is unannotated — no check, no conversion), so
				//only the annotation forms exist here.
				Expression KT_As TypeName OT_Brackets
					{ $$ = new SnAsExpr($1, new SnArrayTypeExpr($3, @4), @2); } |
				Expression KT_As TypeName OT_BracketsND
					{ $$ = new SnAsExpr($1, MakeArrayTypeND($3, @4, $4, parser), @2); } |
				//0.9.0: `func<...>(...)` at value positions keeps the anchored
				//resolver reject (func types have no by-name constructor; bind
				//a reference) - the diagnostic experience inherited from the
				//removed `new func<...>()` spelling. KT_Func is a keyword, so
				//this arm cannot collide with the generic-name parses; the
				//keyword is always scan-flagged, so only the OT_TypeLt
				//spelling is reachable.
				KT_Func OT_TypeLt FuncTypeList TypeClose '(' ConcreteParamList ')' {
					$$ = new SnNewExpr(MakeFuncType($3, @1), $6, @1);
				} ;

//0.13.10 D9: the unified prefix for parenthesized groups and lambda
//parameter lists. `( InnerList )` always reduces to ParenPrefix; on the
//OT_Arrow lookahead the parser then shifts into LambdaExpr, on anything
//else it reduces ParenthesesExpr and the post-check decides the group
//shape. `->` sits in no existing expression FOLLOW set, so the split
//stays conflict-free.
ParenPrefix:	'(' InnerList ')'	{ $$ = $2; } ;

InnerList:	/* empty */
					{ $$ = new std::vector<nlang::LambdaParam>(); } |
				InnerListElem {
						auto* pVec = new std::vector<nlang::LambdaParam>();
						pVec->push_back(std::move(*$1));
						delete $1;
						$$ = pVec;
					} |
				InnerList ',' InnerListElem {
						$1->push_back(std::move(*$3));
						delete $3;
						$$ = $1;
					} ;

InnerListElem:	Expression {
						auto* pElem = new nlang::LambdaParam();
						pElem->pValueExpr = $1;
						$$ = pElem;
					} |
				//The typed-param arm rides ParenHeadType (the group-position
				//twin of HeadType, see there), not TypeRef: QualifiedType
				//would put '.' in the type lookahead of the group's
				//identifier state, and the reduce/reduce there resolves
				//ident '.' to the earlier type rule — every parenthesized
				//member access `(t.length)` would die as a qualified-type
				//chain. Keyword types are IdentifierExprs, so
				//`int`/`func<...>` ride the same arm. The reference
				//declarator `int& x` has no grammar arm here (the expression
				//reading owns '&'); it parses as the binary `int & x` and
				//the LambdaExpr action reinterprets it after the arrow.
				ParenHeadType TT_Identifier {
						auto* pElem = new nlang::LambdaParam();
						pElem->pType = $1;
						pElem->name = *$2;
						delete $2;
						$$ = pElem;
					} ;

ParenthesesExpr:	ParenPrefix {
						$$ = ParenGroupAsExpression(parser, $1, @1);
					} |
					LambdaExpr	{ $$ = $1; } ;

LambdaExpr:	ParenPrefix OT_Arrow Expression {
						FoldBareIdentifierParams(*$1, @1);
						$$ = new SnLambdaExpr(std::move(*$1), $3, nullptr, @1);
						delete $1;
					} |
				ParenPrefix OT_Arrow Paragraph {
						FoldBareIdentifierParams(*$1, @1);
						$$ = new SnLambdaExpr(std::move(*$1), nullptr, $3, @1);
						delete $1;
					} ;

// Share the plain-angle target between the scalar and array arms.
AsGenericTarget:	IdentifierExpr '<' TypeList TypeClose	{
						$$ = new SnGenericTypeExpr(
							new SnNameExpr($1, @1), $3, @1);
					} |
					//v0.13.14 (T5): the qualified twin — plain-'<'
					//spelling only (the OT_TypeLt one arms directly in
					//the as-family). A qualified base routes the generic
					//use through the module-anchored template lookup, and
					//the as-family's bracket variants inherit this arm.
					QualifiedType '<' TypeList TypeClose	{
						$$ = new SnGenericTypeExpr($1, $3, @1);
					} ;

//0.13.1a Task 3: expression-position generic spelling on a declared
//generic name — `Pair<int, string>.sig()` (static member call),
//`Hold<int>(5)` (constructor call), and `Box<int>[2]` (sized array
//creation). The opener is the dedicated OT_TypeLt created by the
//scanner's spelling probe (an identifier followed by a balanced <...>
//whose terminator is '.', '(' or '[' — the C# "grammar ambiguities"
//resolution), so this nonterminal never competes with the plain-'<'
//comparison arms. Base + args create like the as-target arms;
//continuations live in MemberExpr ('.'), the Expression constructor
//arm ('('), and the SubscriptExpr array-creation arm ('[').
QualifiedGenericReceiver:
				IdentifierExpr OT_TypeLt TypeList TypeClose	{
					$$ = new SnGenericTypeExpr(
						new SnNameExpr($1, @1), $3, @1);
				} |
				//v0.13.14 (T5): the qualified-chain twin — the explicit
				//type-argument spelling on a member chain: the call
				//`lib.identity<int>(7)`, the construction
				//`lib.Box<int>(5)` and the static continuation
				//`lib.Box<int>.tag()`. The member chain converts to the
				//module-anchored qualified base (MakeQualifiedChainBase,
				//the HeadType arms' helper), so the receiver resolves
				//through the same template lookup as the type positions;
				//the constructor, static member, and sized-allocation
				//continuations carry the qualified base unchanged.
				//OT_TypeLt is the probe's dedicated token (the balanced
				//body terminates on '.', '(' or '['), so this arm never
				//competes with the comparison '<'.
				MemberExpr OT_TypeLt TypeList TypeClose	{
					$$ = new SnGenericTypeExpr(
						MakeCallReceiverChainBase($1, @1), $3, @1);
				} ;

MemberExpr:	Expression '.' InvokeExpr		{
					$$ = new SnMemberExpr($1, $3, @1);
				} |
				Expression '.' IdentifierExpr	{
					$$ = new SnMemberExpr($1, $3, @1);
				} |
				//0.13.1a Task 3: explicit type-argument spelling on a
				//static member call — `Pair<int, string>.sig()`. The
				//receiver creates through the same SnGenericTypeExpr the
				//as-target arms use, so the resolver's existing
				//Access(SnGenericTypeExpr&) arm resolves it.
				QualifiedGenericReceiver '.' InvokeExpr	{
					$$ = new SnMemberExpr($1, $3, @1);
				} |
				QualifiedGenericReceiver '.' IdentifierExpr	{
					$$ = new SnMemberExpr($1, $3, @1);
				} ;

LiteralExpr:	TT_Int		{ $$ = new SnLiteralExpr(*RnInt32::Instance(),	$1,	@1);	} |
					TT_Long		{ $$ = new SnLiteralExpr(*RnLong::Instance(),	$1,	@1);	} |
					TT_ULong	{ $$ = new SnLiteralExpr(*RnULong::Instance(),	$1,	@1);	} |
					TT_Float	{ $$ = new SnLiteralExpr(*RnFloat::Instance(),	$1,	@1);	} |
					TT_Double	{ $$ = new SnLiteralExpr(*RnDouble::Instance(),	$1,	@1);	} |
					TT_Char		{ $$ = new SnLiteralExpr(*RnChar::Instance(),	$1,	@1);	} |
					KT_True		{ $$ = new SnLiteralExpr(*RnBool::Instance(),	1,	@1);	} |
					KT_False	{ $$ = new SnLiteralExpr(*RnBool::Instance(),	0,	@1);	} |
					StringExpr	{ $$ = $1; } ;

StringExpr:	TT_String 	{ $$ = BuildStringExpr($1, @1, parser); } |
					InterpBody OT_InterpStringEnd {
						SnExpression *pBody = $1;
						if ($2 != nullptr && !$2->empty())
							pBody = InterpAppendPart(pBody,
								InterpLiteralPart($2, @2), @2);
						else
							delete $2;
						$$ = pBody;
					} |
					OT_InterpStart OT_InterpEnd {
						parser.Log(CLL_Error, @1,
							"empty interpolation ${}: expression required.");
						$$ = new SnLiteralExpr(*RnString::Instance(),
							new std::string(""), @1);
					} ;

InterpBody:	TT_StringPiece {
						$$ = InterpLiteralPart($1, @1);
					} |
					OT_InterpStart Expression OT_InterpEnd {
						$$ = InterpFirstPart($2, @1);
					} |
					InterpBody TT_StringPiece {
						$$ = InterpAppendPart($1,
							InterpLiteralPart($2, @2), @2);
					} |
					InterpBody OT_InterpStart Expression OT_InterpEnd {
						$$ = InterpAppendPart($1, $3, @2);
					} |
					InterpBody OT_InterpStart OT_InterpEnd {
						parser.Log(CLL_Error, @2,
							"empty interpolation ${}: expression required.");
						$$ = $1;
					} ;

InvokeExpr:	TT_Identifier '(' ConcreteParamList ')' {
					$$ = new SnInvokeExpr($1, $3, @1);
				} ;

IdentifierExpr:	TT_Identifier	{ $$ = new SnIdentifierExpr($1, @1);			} |
					KT_Int   		{ $$ = new SnIdentifierExpr(NK_Int32, @1);	} |
					KT_Byte		{ $$ = new SnIdentifierExpr(NK_Byte, @1);	} | 
					KT_Ubyte	{ $$ = new SnIdentifierExpr(NK_UByte, @1);	} | 
					KT_Short	{ $$ = new SnIdentifierExpr(NK_Short, @1);	} | 
					KT_Ushort	{ $$ = new SnIdentifierExpr(NK_UShort, @1);	} | 
					KT_Uint		{ $$ = new SnIdentifierExpr(NK_UInt32, @1);	} | 
					KT_Long		{ $$ = new SnIdentifierExpr(NK_Long, @1);	} | 
					KT_ULong	{ $$ = new SnIdentifierExpr(NK_ULong, @1);	} | 
					KT_Float		{ $$ = new SnIdentifierExpr(NK_Float, @1);	} |
					KT_Double	{ $$ = new SnIdentifierExpr(NK_Double, @1);	} |
					KT_String		{ $$ = new SnIdentifierExpr(NK_String, @1);	} |
					KT_Bool		{ $$ = new SnIdentifierExpr(NK_Bool, @1);	} |
					KT_Char		{ $$ = new SnIdentifierExpr(NK_Char, @1);	} ;


//v0.12.7 Task 11: single unified arm. Scalar subscripts ride
//SubscriptItem: Expression, comma lists ride SubscriptItemList, slices
//ride SliceItem (resolver-side: any slice item -> view result, all
//scalar -> element). Behavior change vs. the former two arms: named/out
//subscript forms (which rode ConcreteParamList and were rejected by the
//resolver) are now parse errors — the diagnosis moved from resolve to
//parse time (ledger note in the accepted-conflict ledger above).
//v0.13.16 (M-1): sized allocation on a generic head — `Box<int>[2]`
//and the qualified `lib.Box<int>[2]`. The probe arms '<' on '[' for
//this arm (the receiver successor set); the node is the SAME
//SnSubscriptExpr the plain arm builds, so the resolver's existing
//TrySizedArrayCreation channel takes it unchanged — zero resolver
//change. Ambiguity pin: `a < b > [1]` also takes the type-argument
//reading; the comparison reading's right side is an array literal the
//array-comparison gate rejects anyway (C# §6.2.5 resolution — the
//resolver names the non-generic head).
SubscriptExpr:	Expression '[' SubscriptItemList ']' {
					$$ = new SnSubscriptExpr($1, $3, @1);
				} |
				QualifiedGenericReceiver '[' SubscriptItemList ']' {
					$$ = new SnSubscriptExpr($1, $3, @1);
				} ;

/*
Subscript item list (v0.12.7 Task 11): one or more comma-separated
items, each a scalar expression or a slice item. Deliberately no empty
production — unlike ConcreteParamList's empty arm for zero-argument
calls, `[]` is not a subscript, and keeping the epsilon out keeps the
shared bracket states unambiguous.
*/
SubscriptItemList:	SubscriptItem {
						$$ = new PtrList<SnExpression>();
						$$->push_back($1);
					} |
					SubscriptItemList ',' SubscriptItem {
						$1->push_back($3);
						$$ = $1;
					} ;

SubscriptItem:	Expression {
					$$ = $1;
				} |
				SliceItem {
					$$ = $1;
				} ;

/*
Slice item h:s:st with every part optional (`:`, `:s`, `h:`, `h:s`,
`::st`, ...). Absent parts stay null — presence itself carries the
slice's meaning; the emitter folds part presence into the mask word.
*/
SliceItem:	SliceHead ':' SliceStop SliceStepOpt {
				$$ = new SnSliceItemExpr($1, $3, $4, @$);
			} ;

SliceHead:	{
				$$ = nullptr;
			} |
			Expression {
				$$ = $1;
			} ;

SliceStop:	{
				$$ = nullptr;
			} |
			Expression {
				$$ = $1;
			} ;

SliceStepOpt:	{
					$$ = nullptr;
				} |
				':' SliceStep {
					$$ = $2;
				} ;

SliceStep:	{
				$$ = nullptr;
			} |
			Expression {
				$$ = $1;
			} ;

//0.9.0: bare `{...}` initializer for the value positions wired below
//(declaration/assignment RHS, subscript store, call argument, return,
//nested list element). Deliberately NOT an Expression arm: a statement-
//head `{` is the Paragraph block, and hanging the brace off Expression
//reintroduces the LALR conflict that restriction bought (see the
//Expression `[...]` arm). The node carries no type — the resolver's
//target-type inference (InferredTarget) binds it from context.
BracedInitExpr:	'{' InitEntries '}' {
					$$ = new SnInitListExpr(nullptr, *$2, false, @1);
					delete $2;
				} ;

//0.10.10: one comma-separated entry list shared by both forms (`[...]`
//and `{...}`). Each entry carries an optional key expression and a value
//expression; the target shape (array/List/Dict/struct/class) decides how
//the key is read — absent, a value slot, or a field name. The list may be
//empty (matches `[]` and `{}`).
InitEntries:	{
						$$ = new std::vector<nlang::InitEntry>();
					} |
					InitEntryList {
						$$ = $1;
					} ;

InitEntryList:	InitEntry {
						auto* pVec = new std::vector<nlang::InitEntry>();
						pVec->push_back(std::move(*$1));
						delete $1;
						$$ = pVec;
					} |
					InitEntryList ',' InitEntry {
						$1->push_back(std::move(*$3));
						delete $3;
						$$ = $1;
					} ;

InitEntry:	//Keyed entry. The key is any expression; the target shape
					//decides how it is read (Dict value slot / struct-class
					//field name). No ternary operator exists, so `Expression
					//':'` is unambiguous.
					Expression ':' Expression {
						auto* pE = new nlang::InitEntry();
						pE->pKey = $1;
						pE->pValue = $3;
						$$ = pE;
					} |
					//0.10.8 D4: keyed entry with a bare brace value. The
					//slot type (Dict value / struct-class field) supplies
					//the nested target (PropagateNestedInitListTargets);
					//array-typed fields keep the bracket form via the
					//existing array-form gate.
					Expression ':' BracedInitExpr {
						auto* pE = new nlang::InitEntry();
						pE->pKey = $1;
						pE->pValue = $3;
						$$ = pE;
					} |
					//Value-only entry (List/array elements, positional
					//struct fields). The resolver rejects a value-only
					//entry on Dict and class targets.
					Expression {
						auto* pE = new nlang::InitEntry();
						pE->pValue = $1;
						$$ = pE;
					} |
					//0.9.13 B6: nested bare brace entry.
					BracedInitExpr {
						auto* pE = new nlang::InitEntry();
						pE->pValue = $1;
						$$ = pE;
					} ;

ConcreteParamList:	ConcreteParamList ',' ConcreteParam {
							if ($1->empty())
							{
								parser.Log(CLL_Error, @2, "Invalid concrete param list, "
									"expected a param before ','.");
								delete $3;
							}
							else
								$1->push_back($3);
							$$ = $1;
						} |
						ConcreteParam {
							$$ = new PtrList<SnExpression>();
							$$->push_back($1);
						} |
						{
							//on empty
							$$ = new PtrList<SnExpression>();
								} ;

//Phase 9c: a concrete parameter is either a positional argument (any
//expression) or a named argument `name = expr`. The `=` here is at the
//call-site parameter level — NLang has no assignment-as-expression, so
//inside `foo(...)` the form `Identifier '=' Expression` is unambiguous.
ConcreteParam:	TT_Identifier '=' BracedInitExpr {
						$$ = new SnNamedArgExpr($1, $3, @1);
					} |
					TT_Identifier '=' Expression {
						$$ = new SnNamedArgExpr($1, $3, @1);
					} |
					/* Phase 9e: out argument. v0.13.9 phase 4: the marker is
					 * retired; the arm still parses `out ident` so the resolver
					 * rejects it with the named retirement diagnostic instead
					 * of a bare syntax error. */
					KT_Out TT_Identifier {
						auto* pId = new SnIdentifierExpr($2, @2);
						$$ = new SnOutArgExpr(pId, @1);
					} |
					//0.9.0: bare brace argument — resolution defers until an
					//overload is chosen; the formal's type is the target.
					BracedInitExpr {
						$$ = $1;
					} |
					Expression {
						$$ = $1;
					} ;

//The retired direct-initialization arms parse their payload with a wider
//argument nonterminal than InvokeExpr's. The dotted spelling is the one
//shape both readings can complete - `a.b` reaches RetiredInitArg as a
//member-expression ConcreteParam AND as a QualifiedType - so the GLR
//merge at RetiredInitArg needs a dynamic-precedence ruling: the value
//(member) reading outranks the qualified-type one, because the payload
//feeds the resolver's `T name = T(args);` decomposition and the type
//reading only ever rides alongside it (every state that consumes this
//list keeps the full expression continuations). The type arm still
//carries the shapes the value reading cannot finish: the generic-qualified
//`a.b<int>` (a comparison chain, not an expression, once closed) and the
//module-scope state beside the bare-function header, where a dotted
//spelling reduces to QualifiedType only.
RetiredInitArg:	ConcreteParam %dprec 2 {
					$$ = $1;
				} |
				QualifiedType %dprec 1 {
					$$ = $1;
				} ;

RetiredInitArgList:	RetiredInitArgList ',' RetiredInitArg {
						$1->push_back($3);
						$$ = $1;
					} |
					RetiredInitArg {
						$$ = new PtrList<SnExpression>();
						$$->push_back($1);
					} ;

%%

void yyerror(YYLTYPE *pLoc, nlang::ScriptParser &parser, yyscan_t yyscanner, const char *szFmt, ...)
{
    NLANG_ASSERT(pLoc);
    //A TT_Error token may carry a named sentence (the `\${` escape);
    //it replaces the bare "syntax error" for that token.
    auto* pScanner = static_cast<nlang::ScriptScanner*>(
        yyget_extra(yyscanner));
    std::string pending = pScanner ? pScanner->TakePendingLexError()
                                   : std::string();
    if (!pending.empty()) {
        //Master's form passed the YYLTYPE pointer straight to Env().Log,
        //which assumed YYLTYPE was ScriptLocation itself; the GLR span type
        //binds through ParserSpan's ScriptLocation conversion instead, so
        //the diagnostic rides ScriptParser::Log like every grammar arm.
        parser.Log(CLL_Error, *pLoc, "%s", pending.c_str());
        return;
    }
    va_list ap;
    va_start(ap, szFmt);
    parser.Env().VLog(CLL_Error, *pLoc, szFmt, ap);
    va_end(ap);
}
