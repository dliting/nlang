/* flex version = 2.6.4 */
%option nounistd
%option nodefault noyywrap yylineno reentrant
%option bison-bridge bison-locations
%option header-file="nlang.lex.h"
%option never-interactive

/* Include stdint.h before flex defines its own INT8_MIN etc. macros.
   MSVC does not define __STDC_VERSION__ in C++ mode, causing flex to
   enter the non-C99 branch and define conflicting macros. */
%top{
#include <stdint.h>
}

%{

#include "nlang.tab.h"
#include "ScriptScanner.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <cassert>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <nlang/runtime/PrimitiveTypes.h>  // Utf8EncodeCodePoint (0.7.5)

/* handle locations */
#define YY_USER_ACTION														\
do {																		\
    yylloc->m_pTransUnit = scanner.TransUnit();								\
    if (!bConcatToken)														\
    {																		\
        yylloc->m_nStartLine    = yylineno;									\
        yylloc->m_nStartCol     = yycolumn + 1;								\
    }																		\
    yycolumn += yyleng;														\
    yylloc->m_nEndLine  = yylineno;											\
    yylloc->m_nEndCol   = yycolumn;											\
} while(0);																	


#define BEGIN_STATE(s)														\
do {																		\
    BEGIN(s);																\
    scanner.StartState(s);														\
} while(0)

#define APPEND_TEXT(s)                                                     \
do {                                                                     \
    if (scanner.ScanType() == nlang::ScriptScanner::CT_Compiler)          \
        scanner.AppendStringCtx(s);                                       \
} while(0)

#define SET_TEXT(s)															\
do {																		\
    if (scanner.ScanType() == nlang::ScriptScanner::CT_Compiler)							\
    {																		\
        yylval->v_pStr = new std::string(s);								\
    }																		\
} while(0)

/*Module-path segment position: a '.' (or the `import` keyword) arms the
 *one-shot flag on ScriptScanner; the next keyword lands here and, with
 *the flag set, re-reads as the very identifier the Name rule would
 *produce, so `web.static`, `import web.static;` and every other dot-
 *joined segment may spell a reserved word. The body mirrors the Name
 *rule token for token (text capture, built-in generic name flag,
 *spelling probe), so a soft-read segment leaves the scanner state
 *identical to an ordinary identifier's — and skips the arming side
 *effects of `class`/`func`, which a name position never triggers. */
#define PATH_SEGMENT_SOFT()                                       \
do {                                                              \
    if (scanner.TakePendingPathSegment())                         \
    {                                                             \
        SET_TEXT(yytext);                                         \
        scanner.PendingGenericOpen(                               \
            !scanner.TakePendingClassDeclName()                   \
            && nlang::IsBuiltinGenericTypeName(yytext));          \
        scanner.ProbeTypeArgumentOpener(yylineno, yycolumn);      \
        return TT_Identifier;                                     \
    }                                                             \
} while(0)

#define FREE_TEXT()                                                      \
do {                                                                     \
    if (scanner.ScanType() == nlang::ScriptScanner::CT_Compiler)          \
        scanner.DiscardStringCtx();                                       \
} while(0)

#define DEFER_EOF(deferToken, deferState)									\
do {																		\
    if (!scanner.DeferEof())												\
    {																		\
        scanner.DeferEof(true);												\
        return deferToken;													\
    }																		\
    else																	\
    {																		\
        BEGIN_STATE(deferState);											\
        scanner.DeferEof(false);											\
        return 0;															\
    }																		\
} while(0)


/*0.7.5 value-range tiering: <=INT32_MAX stays int, then long, then
  ulong — the five narrow tokens retired (constant-fit at the cast
  site replaces lexical tiering into byte/short). Unsigned-only:
  literal signs are retired ('-'/'+' are unary operators), so the
  signed DEAL tier is dead and removed with them.*/
#define DEAL_UINT_TOKEN(n)													\
do {																		\
    if (n <= INT32_MAX)														\
    {																		\
        yylval->v_Int = (nlang::int32)n;									\
        return TT_Int;														\
    }																		\
    if (n <= INT64_MAX)														\
    {																		\
        yylval->v_Long = (nlang::int64)n;									\
        return TT_Long;														\
    }																		\
    yylval->v_ULong = n;													\
    return TT_ULong;														\
} while(0)


/*0.7.5 char/string \uXXXX support. Hex value of exactly 4
  digits; the pattern side has already bounded the shape. */
static unsigned ParseHex4(const char* p)
{
    unsigned v = 0;
    for (int i = 0; i < 4; ++i)
    {
        const char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9')
            v |= unsigned(c - '0');
        else if (c >= 'a' && c <= 'f')
            v |= unsigned(c - 'a' + 10);
        else
            v |= unsigned(c - 'A' + 10);
    }
    return v;
}

/*Decode one char-literal body (the bytes between the quotes) into a
  Unicode scalar value. The flex pattern bounds the byte span; this
  action enforces the semantics: a bare segment must decode to exactly
  one UTF-8 code point (minimal length, non-surrogate, <= 0x10FFFF),
  escapes resolve by table, \uXXXX is BMP non-surrogate only. */
static bool DecodeCharLiteral(const char* p, int len, nlang::nchar& out)
{
    if (len >= 2 && p[0] == '\\')
    {
        if (len == 2)
        {
            switch (p[1])
            {
            case 'n':   out = 0x0A; return true;
            case 'r':   out = 0x0D; return true;
            case 't':   out = 0x09; return true;
            case '\'':   out = 0x27; return true;
            case '\\':  out = 0x5C; return true;
            default:    return false;
            }
        }
        if (len == 6 && p[1] == 'u')
        {
            const unsigned v = ParseHex4(p + 2);
            if (v >= 0xD800 && v <= 0xDFFF)
                return false;
            out = nlang::nchar(v);
            return true;
        }
        return false;
    }
    if (len < 1 || len > 4)
        return false;
    const unsigned char b0 = (unsigned char)p[0];
    unsigned cp;
    int n;
    if (b0 < 0x80)                   { cp = b0;          n = 1; }
    else if ((b0 & 0xE0) == 0xC0)    { cp = b0 & 0x1F;   n = 2; }
    else if ((b0 & 0xF0) == 0xE0)    { cp = b0 & 0x0F;   n = 3; }
    else if ((b0 & 0xF8) == 0xF0)    { cp = b0 & 0x07;   n = 4; }
    else                             { return false; }
    if (len != n)
        return false;
    for (int i = 1; i < n; ++i)
    {
        const unsigned char bi = (unsigned char)p[i];
        if ((bi & 0xC0) != 0x80)
            return false;
        cp = (cp << 6) | (bi & 0x3F);
    }
    static const unsigned kMinCp[5] = { 0, 0, 0x80, 0x800, 0x10000 };
    if (cp < kMinCp[n] || cp > 0x10FFFF)
        return false;
    if (cp >= 0xD800 && cp <= 0xDFFF)
        return false;
    out = nlang::nchar(cp);
    return true;
}

%}
%option extra-type="nlang::ScriptScanner*"

%x COMMENT_S
%x STRING_S

Blanks  	[ \t]+
Alpha		[_A-Za-z]
DecDigit	[0-9]
HexDigit    ({DecDigit}|[a-fA-F])
DecInt      {DecDigit}+
HexInt      (0x|0X){HexDigit}+
Float       {DecDigit}*"."{DecDigit}+([eE][-+]?{DecDigit}+)?[fF]?|{DecDigit}+[eE][-+]?{DecDigit}+[fF]?
Name		{Alpha}({Alpha}|{DecDigit})*
LineComment	\/\/[^\n]*

/*Stage-2 rectangular arrays: the rules section folds a bracketed comma
  run into ONE token (OT_BracketsND) carrying the comma count, mirroring
  the OT_Brackets fold — the type suffix never reaches the grammar as
  separate characters, which keeps the statement-head positions free of
  reduce/reduce conflicts with subscript expressions.*/

%%
	#define scanner (*yyextra)
	bool bConcatToken = false;
	BEGIN(scanner.StartState());

{Blanks}    /* skip blanks and tabs */

            /* keywords */
"bool"      { PATH_SEGMENT_SOFT(); return KT_Bool; }
"as"        { PATH_SEGMENT_SOFT(); return KT_As; }
"assert"    { PATH_SEGMENT_SOFT(); return KT_Assert; }
"is"        { PATH_SEGMENT_SOFT(); return KT_Is; }
"break"     { PATH_SEGMENT_SOFT(); return KT_Break; }
"byte"      { PATH_SEGMENT_SOFT(); return KT_Byte; }
"case"      { PATH_SEGMENT_SOFT(); return KT_Case; }
"catch"     { PATH_SEGMENT_SOFT(); return KT_Catch; }
"char"      { PATH_SEGMENT_SOFT(); return KT_Char; }
"class"     {
                /* The class NAME follows: the identifier rule must not
                 * arm the generic-open flag there, or a prelude
                 * declaration like `class List<T>` would lex its
                 * parameter brackets as the OT_TypeLt type-argument
                 * opener. See MarkClassDeclHead(). */
                PATH_SEGMENT_SOFT();
                scanner.MarkClassDeclHead();
                scanner.NoteTypeBodyHeader(
                    nlang::ScriptScanner::TB_Class);
                return KT_Class;
            }
"const"     { PATH_SEGMENT_SOFT(); return KT_Const; }
"continue"  { PATH_SEGMENT_SOFT(); return KT_Continue; }
"do"        { PATH_SEGMENT_SOFT(); return KT_Do; }
"default"   { PATH_SEGMENT_SOFT(); return KT_Default; }
"defer"     { PATH_SEGMENT_SOFT(); return KT_Defer; }
"double"    { PATH_SEGMENT_SOFT(); return KT_Double; }
"else"      { PATH_SEGMENT_SOFT(); return KT_Else; }
"enum"      { PATH_SEGMENT_SOFT(); return KT_Enum; }
"false"     { PATH_SEGMENT_SOFT(); return KT_False; }
"finally"   { PATH_SEGMENT_SOFT(); return KT_Finally; }
"float"     { PATH_SEGMENT_SOFT(); return KT_Float; }
"for"       { PATH_SEGMENT_SOFT(); return KT_For; }
"foreach"   { PATH_SEGMENT_SOFT(); return KT_Foreach; }
"fp32"      {
                /*0.13.1c primitive type aliases: a pure spelling layer
                 * mapping to the primitive tokens (fp64 below); AST and
                 * descriptor spellings stay canonical. */
                PATH_SEGMENT_SOFT();
                return KT_Float;
            }
"fp64"      { PATH_SEGMENT_SOFT(); return KT_Double; }
"func"      {
                /* 0.8.3: keyword form of the function type. Same
                 * pending-open flag as the List/Dict identifier rule
                 * so `func<...>` opens a type-argument list (the '<'
                 * rule consumes the flag; ">>" splits rely on the
                 * depth staying balanced). */
                PATH_SEGMENT_SOFT();
                scanner.PendingGenericOpen(true);
                return KT_Func;
            }
"if"        { PATH_SEGMENT_SOFT(); return KT_If; }
"implements" { PATH_SEGMENT_SOFT(); return KT_Implements; }
"import"    { PATH_SEGMENT_SOFT(); scanner.ArmPathSegment(); return KT_Import; }
"in"        { PATH_SEGMENT_SOFT(); return KT_In; }
"int"       { PATH_SEGMENT_SOFT(); return KT_Int; }
"int8"      { PATH_SEGMENT_SOFT(); return KT_Byte; }
"int16"     { PATH_SEGMENT_SOFT(); return KT_Short; }
"int32"     { PATH_SEGMENT_SOFT(); return KT_Int; }
"int64"     { PATH_SEGMENT_SOFT(); return KT_Long; }
"interface" {
                PATH_SEGMENT_SOFT();
                scanner.NoteTypeBodyHeader(
                    nlang::ScriptScanner::TB_Interface);
                return KT_Interface;
            }
"long"      { PATH_SEGMENT_SOFT(); return KT_Long; }
"native"    { PATH_SEGMENT_SOFT(); return KT_Native; }
"null"      { PATH_SEGMENT_SOFT(); return KT_Null; }
"number"    {
                //v0.13.19 (D-1/D-3): the built-in kind-family names of
                //the type-parameter constraint position (`class Sum<T:
                //number>`). Keywords, not identifiers, so they cannot
                //be shadowed into ambiguity; zero standard-library
                //identifier usage verified at spec time.
                PATH_SEGMENT_SOFT();
                return KT_Number;
            }
"ordered"   { PATH_SEGMENT_SOFT(); return KT_Ordered; }
"out"       { PATH_SEGMENT_SOFT(); return KT_Out; }
"private"   { PATH_SEGMENT_SOFT(); return KT_Private; }
"protected" { PATH_SEGMENT_SOFT(); return KT_Protected; }
"public"    { PATH_SEGMENT_SOFT(); return KT_Public; }
"return"    { PATH_SEGMENT_SOFT(); return KT_Return; }
"short"     { PATH_SEGMENT_SOFT(); return KT_Short; }
"static"    { PATH_SEGMENT_SOFT(); return KT_Static; }
"string"    { PATH_SEGMENT_SOFT(); return KT_String; }
"struct"    {
                PATH_SEGMENT_SOFT();
                scanner.NoteTypeBodyHeader(
                    nlang::ScriptScanner::TB_Struct);
                return KT_Struct;
            }
"super"     { PATH_SEGMENT_SOFT(); return KT_Super; }
"switch"    { PATH_SEGMENT_SOFT(); return KT_Switch; }
"this"      { PATH_SEGMENT_SOFT(); return KT_This; }
"throw"     { PATH_SEGMENT_SOFT(); return KT_Throw; }
"true"      { PATH_SEGMENT_SOFT(); return KT_True; }
"try"       { PATH_SEGMENT_SOFT(); return KT_Try; }
"typeName"  { PATH_SEGMENT_SOFT(); return KT_TypeName; }
"ubyte"     { PATH_SEGMENT_SOFT(); return KT_Ubyte; }
"uint"      { PATH_SEGMENT_SOFT(); return KT_Uint; }
"uint8"     { PATH_SEGMENT_SOFT(); return KT_Ubyte; }
"uint16"    { PATH_SEGMENT_SOFT(); return KT_Ushort; }
"uint32"    { PATH_SEGMENT_SOFT(); return KT_Uint; }
"uint64"    { PATH_SEGMENT_SOFT(); return KT_ULong; }
"ulong"     { PATH_SEGMENT_SOFT(); return KT_ULong; }
"ushort"    { PATH_SEGMENT_SOFT(); return KT_Ushort; }
"using"     { PATH_SEGMENT_SOFT(); return KT_Using; }
"virtual"   { PATH_SEGMENT_SOFT(); return KT_Virtual; }
"override"  { PATH_SEGMENT_SOFT(); return KT_Override; }
"void"      { PATH_SEGMENT_SOFT(); return KT_Void; }
"while"     { PATH_SEGMENT_SOFT(); return KT_While; }
"when"      { PATH_SEGMENT_SOFT(); return KT_When; }

            /* double-character operators */
"<<"        { return OT_LSH; }
"<<="       { return OT_LSHS; }
">>"        {
                /* C#-style split: while closing type-argument lists,
                 * ">>" must reach the parser as two '>' tokens so
                 * `List<List<int>>` parses. yyless(1) rescans the
                 * second '>' through the single-'>' rule below, which
                 * decrements the depth again (so ">>>" closes three
                 * levels via repeated re-matching). */
                if (scanner.GenericDepth() > 0)
                {
                    int n = yyleng;
                    yyless(1);
                    /* YY_USER_ACTION already advanced yycolumn by n;
                     * the rescan adds one more, so compensate to keep
                     * column tracking exact. */
                    yycolumn -= n - 1;
                    scanner.DecGenericDepth();
                    return '>';
                }
                /* At an undecided plain '<', let GLR consume the first
                 * angle as a type closer or join it to the next '>' for
                 * a shift. Editor-mode callers still receive OT_RSH. */
                if (scanner.ScanType() == nlang::ScriptScanner::CT_Compiler)
                {
                    yyless(1);
                    --yycolumn;
                    return OT_GluedGt;
                }
                return OT_RSH;
            }
">>="       {
                /* Same split as ">>" above: inside a type-argument list
                 * the first '>' closes one level and the remaining
                 * ">=" rescans through its own rule as OT_GE, so
                 * closers like `List<List<int>>=` never lose the
                 * depth balance. Outside generics the longest match
                 * delivers the shift-assign token. yyless(1) consumes
                 * one char here, so the same yycolumn compensation
                 * applies. */
                if (scanner.GenericDepth() > 0)
                {
                    int n = yyleng;
                    yyless(1);
                    yycolumn -= n - 1;
                    scanner.DecGenericDepth();
                    return '>';
                }
                return OT_RSHS;
            }
"<="        { return OT_LE; }
">="        { return OT_GE; }
"!="        { return OT_NE; }
"=="        { return OT_EQ; }
"->"        { return OT_Arrow; }
"&&"        { return OT_AND; }
"||"        { return OT_OR; }
"&"         { return '&'; }
"|"         { return '|'; }
"^"         { return '^'; }
"~"         { return '~'; }
"%="        { return OT_MODS; }
"&="        { return OT_BANDS; }
"*="        { return OT_MULS; }
"+="        { return OT_INCS; }
"-="        { return OT_DECS; }
"/="        { return OT_DIVS; }
"|="        { return OT_BORS; }
"^="        { return OT_BXORS; }

            /* single-char angle brackets with generic-depth tracking */
"<"         {
                /* Three openers: a '<' directly after a flagged generic
                 * name (the built-in generics; func via its keyword
                 * rule), or after an identifier whose forward probe
                 * matched the expression-position spelling shape
                 * (0.13.1a: `Pair<int, string>.sig()` — declared
                 * generics cannot live in a scan-time set, so the
                 * probe substitutes for the flag; see
                 * ProbeTypeArgumentOpener) reach the parser as the
                 * dedicated OT_TypeLt — the type-bracket reading
                 * distinct from the comparison '<' in expression
                 * states. Any other '<' arrives plain; TYPE-context
                 * generic use (declared generics such as `Box<int> b;`)
                 * parses on the plain spelling — a declared generic's
                 * name cannot live in a scan-time set. Only dedicated openers
                 * increment the depth counter, which makes ">>" split
                 * into two '>' tokens inside a type-argument list.
                 * Both flags are consumed unconditionally: the probe
                 * guarantees '<' immediately follows its identifier,
                 * but a builtin-flag hit must not leave the receiver
                 * flag armed for a later comparison '<'. */
                const bool bReceiverLt = scanner.TakePendingReceiverLt();
                if (scanner.TakePendingGenericOpen() || bReceiverLt)
                {
                    scanner.IncGenericDepth();
                    return OT_TypeLt;
                }
                return '<';
            }
">"         {
                scanner.DecGenericDepth();
                return '>';
            }

\[\]        { return OT_Brackets; }
\[,+\]      { yylval->v_Int = static_cast<nlang::int32>(yyleng) - 2; return OT_BracketsND; }

{Name}      {
                /*The arm from a '.' or `import` ends at this
                 *identifier: consume the flag so the next token
                 *reads as a keyword again (see PATH_SEGMENT_SOFT). */
                scanner.TakePendingPathSegment();
                SET_TEXT(yytext);
                /* Flag the built-in generic names so a following '<'
                 * opens a type-argument list (see the '<' rule); the
                 * declared generics (Promise, user classes) are
                 * deliberately not here — their use sites parse on the
                 * grammar's plain-'<' type arms. Since the phase-2
                 * source-of-truth migration the prelude DECLares these
                 * names, so the class-head one-shot flag suppresses the
                 * arming in the class-name position (`class List<T>`
                 * parses its parameter brackets plain). Every identifier
                 * rewrites this flag, so it can only reach a '<' across
                 * blanks/comments. */
                /*Flex action code runs in the global namespace, so the
                 *predicate is qualified with nlang:: (it lives in the
                 *runtime namespace). */
                scanner.PendingGenericOpen(
                    !scanner.TakePendingClassDeclName()
                    && nlang::IsBuiltinGenericTypeName(yytext));
                /* 0.13.1a Task 3: expression-position spelling probe.
                 * YY_USER_ACTION has advanced yycolumn past this
                 * identifier, so (yylineno, yycolumn) is the first byte
                 * after it — exactly where the probe starts reading. */
                scanner.ProbeTypeArgumentOpener(yylineno, yycolumn);
                return TT_Identifier;
            }

{Float}     {
                /*0.7.5: an f/F suffix selects the float carrier, an
                 *unsuffixed literal (dot or exponent form) is double.
                 *The pattern validated the shape, so pEnd lands on
                 *the suffix or the NUL. */
                char* pEnd = NULL;
                double full = strtod(yytext, &pEnd);
                if (*pEnd == 'f' || *pEnd == 'F')
                {
                    yylval->v_Float = static_cast<float>(full);
                    return TT_Float;
                }
                yylval->v_Double = full;
                return TT_Double;
            }

{DecInt}    {
                /*Full-value 64-bit parse (0.7.5): literals are
                 *unsigned (signs are unary operators), exponent forms
                 *live in {Float}; beyond UINT64_MAX is a lexical
                 *error. */
                errno = 0;
                nlang::uint64 n = strtoull(yytext, NULL, 10);
                if (errno == ERANGE) return TT_Error;
                DEAL_UINT_TOKEN(n);
            }

{HexInt}    {
                /*Full-value 64-bit parse (0.7.5), unsigned-only like
                 *DecInt. */
                errno = 0;
                nlang::uint64 n = strtoull(yytext, NULL, 16);
                if (errno == ERANGE) return TT_Error;
                DEAL_UINT_TOKEN(n);
            }

'([^'\n\r\t\\]{1,4}|\\u[0-9a-fA-F]{4}|\\[nrt'\\])'   {
                //0.7.5: one rule for the whole char-literal family.
                //Flex bracket classes match BYTES, so {1,4} covers
                //any single UTF-8 code point (1-4 bytes) without
                //scanner state; this action then enforces "exactly
                //one Unicode scalar value" (rejects multi-point
                //spans, truncated sequences, surrogate \uXXXX).
                nlang::nchar cp;
                if (!DecodeCharLiteral(yytext + 1, yyleng - 2, cp))
                    return TT_Error;
                yylval->v_Char = cp;
                return TT_Char;
            }

{LineComment}	{
                if (scanner.ScanType() == nlang::ScriptScanner::CT_Editor)
                    return TT_Comment;
            }

"/*"		{
                bConcatToken = true;
                BEGIN_STATE(COMMENT_S);
            }

\"			{
                bConcatToken = true;
                scanner.BeginStringCtx();
                BEGIN_STATE(STRING_S);
            }

\n          {
                scanner.ResetCol();
            }

<INITIAL><<EOF>>  {
                return 0;
            }

<INITIAL>"." {
                /*The dot arms the module-path segment position for the
                 *token right after it (see PATH_SEGMENT_SOFT); this
                 *rule must stay above the single-char catch-all, which
                 *would otherwise win the same-length match. */
                scanner.ArmPathSegment();
                return yytext[0];
            }

<INITIAL>"{" {
                if (scanner.InInterp())
                    scanner.MarkInterpBraceOpen();
                scanner.TakePendingPathSegment();
                scanner.NoteBraceOpen();
                return '{';
            }

<INITIAL>"}" {
                bool bEndsInterp = false;
                if (scanner.InterpBraceCloseOrEnd(bEndsInterp)) {
                    if (bEndsInterp) {
                        BEGIN_STATE(STRING_S);
                        return OT_InterpEnd;
                    }
                }
                scanner.TakePendingPathSegment();
                scanner.NoteBraceClose();
                return '}';
            }

<INITIAL>"(" {
                /*v0.15.0.f3: the class-body retired direct-init probe
                 * (see ScriptScanner::RetiredInitParenthesis). Only a
                 * shape that cannot be a formal list swaps the token;
                 * everything else keeps the plain '(' and the
                 * historical parse. */
                scanner.TakePendingPathSegment();
                if (scanner.RetiredInitParenthesis(yylineno, yycolumn))
                    return OT_RetiredInitOpen;
                return '(';
            }

<INITIAL>.  {
                /*Every other single-char token ('*', ';', brackets,
                 *...) ends the path-segment position. */
                scanner.TakePendingPathSegment();
                return yytext[0];
            }

<COMMENT_S>"*/"	{
                //The comment is complete: the next token must own its
                //start location (compiler diagnostics point at the token,
                //not at the comment). Same idiom as the STRING_S closing
                //rule; the returned TT_Comment keeps the span opened at
                //"/*" because YY_USER_ACTION has already run.
                bConcatToken = false;
                BEGIN_STATE(INITIAL);
                if (scanner.ScanType() == nlang::ScriptScanner::CT_Editor)
                    return TT_Comment;
            }

<COMMENT_S>\n	{
                //Restart column tracking on each comment line so tokens on
                //the closing line carry real columns; keep concatenating
                //(the comment token still spans). Raw yycolumn only --
                //ResetCol would stomp the in-progress comment location.
                yycolumn = 0;
                bConcatToken = true;
            }

<COMMENT_S>([^*\n]*)|("*"+[^*/\n]*)	{
                bConcatToken = true;
            }

<COMMENT_S><<EOF>>	{
                if (scanner.ScanType() == nlang::ScriptScanner::CT_Editor)
                    DEFER_EOF(TT_Comment, COMMENT_S);
                else
                    DEFER_EOF(TT_Error, INITIAL);
            }


<STRING_S>\$\$ {
                APPEND_TEXT("$$");
            }

<STRING_S>\$\{ {
                std::string *pPiece = scanner.TakeStringPiece();
                if (pPiece != nullptr) {
                    yylval->v_pStr = pPiece;
                    yyless(0);
                    yycolumn -= 2;
                    return TT_StringPiece;
                }
                scanner.MarkStringInterp();
                scanner.BeginInterpFrame();
                BEGIN_STATE(INITIAL);
                return OT_InterpStart;
            }

<STRING_S>"\\n"	{
                APPEND_TEXT("\n");
            }

<STRING_S>"\\r"	{
                APPEND_TEXT("\r");
            }

<STRING_S>"\\t" {
                APPEND_TEXT("\t");
            }

<STRING_S>"\\\""    {
                APPEND_TEXT("\"");
            }

<STRING_S>"\\\\"	{
                APPEND_TEXT("\\");
            }

<STRING_S>"\\'"	{
                APPEND_TEXT("'");
            }

<STRING_S>"\\0"	{
                APPEND_TEXT(std::string(1, '\0'));
            }

<STRING_S>"\\a"	{
                APPEND_TEXT(std::string(1, '\a'));
            }

<STRING_S>"\\b"	{
                APPEND_TEXT(std::string(1, '\b'));
            }

<STRING_S>"\\f"	{
                APPEND_TEXT(std::string(1, '\f'));
            }

<STRING_S>"\\v"	{
                APPEND_TEXT(std::string(1, '\v'));
            }

<STRING_S>"\\u"[dD][89aAbB][0-9a-fA-F]{2}"\\u"[dD][cdefCDEF][0-9a-fA-F]{2}	{
                //0.7.5: adjacent surrogate pair (Java-style) combines
                //into one non-BMP code point (4 UTF-8 bytes). Longer
                //than the singleton rule, so longest-match picks it.
                const unsigned hi = ParseHex4(yytext + 2);
                const unsigned lo = ParseHex4(yytext + 8);
                const unsigned cp = 0x10000u
                    + ((hi - 0xD800u) << 10) + (lo - 0xDC00u);
                APPEND_TEXT(nlang::Utf8EncodeCodePoint(cp));
            }

<STRING_S>"\\u"[0-9a-fA-F]{4}	{
                //0.7.5: \uXXXX - BMP only; a lone surrogate is an
                //error (pairing requires adjacency, matched above).
                const unsigned cp = ParseHex4(yytext + 2);
                if (cp >= 0xD800 && cp <= 0xDFFF)
                {
                    FREE_TEXT();
                    bConcatToken = false;
                    BEGIN_STATE(INITIAL);
                    return TT_Error;
                }
                APPEND_TEXT(nlang::Utf8EncodeCodePoint(cp));
            }

<STRING_S>\\\$\{ {
                //v0.15.0.f2: a backslash followed by an interpolation
                //opener is not an escape the string family defines
                //(write `$$` for a literal dollar). It used to reach the
                //unknown-escape catch-all and surface as a bare syntax
                //error; the scanner hands the parser a named sentence
                //instead. Braces ride char codes because a literal one
                //inside an action confuses flex's action scanner.
                FREE_TEXT();
                bConcatToken = false;
                BEGIN_STATE(INITIAL);
                std::string named = "\\$";
                named += static_cast<char>(123);
                named += " is not a supported escape; write $$ for a "
                    "literal $";
                scanner.SetPendingLexError(named);
                return TT_Error;
            }

<STRING_S>"\\".    {
                //Unknown escape — reject instead of silently emitting a
                //literal backslash (the pre-fix catch-all behavior).
                FREE_TEXT();
                bConcatToken = false;
                BEGIN_STATE(INITIAL);
                return TT_Error;
            }

<STRING_S>\n	{
                FREE_TEXT();
                bConcatToken = false;
                BEGIN_STATE(INITIAL);
                return TT_Error;
            }

<STRING_S>\"	{
                bConcatToken = false;
                bool bUsedInterp = false;
                yylval->v_pStr = scanner.EndStringCtx(bUsedInterp);
                BEGIN_STATE(INITIAL);
                return bUsedInterp ? OT_InterpStringEnd : TT_String;
            }

<STRING_S><<EOF>>   {
                DEFER_EOF(TT_Error, INITIAL);
            }

<STRING_S>. {
                APPEND_TEXT(yytext);
            }

%%

