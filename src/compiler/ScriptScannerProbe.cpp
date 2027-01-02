/*---
    ScriptScannerProbe.cpp - the retired-direct-initialization text
    probe (script-side two-token lookahead). Split from
    ScriptScanner.cpp when that file hit the 500-line source-size guard
    (v0.15.0.f3); the behavior is unchanged.
---*/
#include "ScriptScannerProbe.h"

namespace nlang
{
namespace scanner_probe
{

namespace
{

//True when the text immediately before `open` on this line ends with
//two identifiers (`Type name (`), separated only by blanks.
bool TwoIdentifiersBefore(const std::string& text, size_t lineStart,
                          size_t open)
{
	size_t p = open;
	while (p > lineStart
		&& (text[p - 1] == ' ' || text[p - 1] == '\t'))
		--p;
	const size_t secondEnd = p;
	while (p > lineStart && IsIdentChar(text[p - 1]))
		--p;
	if (p == secondEnd || !IsIdentStart(text[p]))
		return false;
	while (p > lineStart
		&& (text[p - 1] == ' ' || text[p - 1] == '\t'))
		--p;
	const size_t firstEnd = p;
	while (p > lineStart && IsIdentChar(text[p - 1]))
		--p;
	return p != firstEnd && IsIdentStart(text[p]);
}

//True when the first argument cannot be a formal: a literal, a
//parenthesized/unary-led expression, or an identifier chain with no
//trailing name. `Type name`, `Type[] name`, `Type<T> name`, `Type? name`
//and `Type& name` all decline (the historical parse stays).
bool FirstArgumentIsNonFormal(const std::string& text, size_t open)
{
	size_t arg = SkipBlanksAndComments(text, open + 1);
	if (arg >= text.size())
		return false;
	const char lead = text[arg];
	if (lead == '"' || lead == '\'' || lead == '(' || lead == '['
		|| lead == '{' || lead == '-' || lead == '+' || lead == '!'
		|| lead == '~' || lead == '.')
		return true;
	if (lead >= '0' && lead <= '9')
		return true;
	if (!IsIdentStart(lead))
		return false;
	size_t chain = SkipIdent(text, arg);
	for (;;)
	{
		const size_t dot = SkipBlanksAndComments(text, chain);
		if (dot >= text.size() || text[dot] != '.')
			break;
		const size_t next = SkipBlanksAndComments(text, dot + 1);
		if (next >= text.size() || !IsIdentStart(text[next]))
			break;
		chain = SkipIdent(text, next);
	}
	const size_t follow = SkipBlanksAndComments(text, chain);
	if (follow >= text.size())
		return false;
	const char cont = text[follow];
	if (cont == '&' || cont == '[' || cont == '<' || cont == '?'
		|| IsIdentStart(cont))
		return false;
	return true;
}

} //namespace

bool RetiredInitParenthesis(const std::string& text,
	const std::vector<size_t>& lineStarts, size_t line, size_t column)
{
	if (text.empty() || line == 0 || line > lineStarts.size()
		|| column == 0)
		return false;
	//YY_USER_ACTION advanced the column past the token, so the '(' byte
	//sits at (line, column - 1) on the retained text grid.
	const size_t lineStart = lineStarts[line - 1];
	const size_t open = lineStart + column - 1;
	if (open >= text.size() || text[open] != '(')
		return false;
	if (!TwoIdentifiersBefore(text, lineStart, open))
		return false;
	return FirstArgumentIsNonFormal(text, open);
}

} //namespace scanner_probe
} //namespace nlang
