/*---
    ScriptScannerProbe.h - the text-probe helpers shared by the scanner
    proper and the retired-direct-initialization probe (split out of
    ScriptScanner.cpp when that file hit the 500-line source-size guard,
    v0.15.0.f3). Internal to the compiler; not a public header.
---*/
#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace nlang
{
namespace scanner_probe
{

//Skips whitespace and both comment forms from the offset; returns the
//next content offset (the text size at end of input).
inline size_t SkipBlanksAndComments(const std::string& text, size_t offset)
{
	const size_t size = text.size();
	while (offset < size)
	{
		const char c = text[offset];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
		{
			++offset;
			continue;
		}
		if (c == '/' && offset + 1 < size && text[offset + 1] == '/')
		{
			while (offset < size && text[offset] != '\n')
				++offset;
			continue;
		}
		if (c == '/' && offset + 1 < size && text[offset + 1] == '*')
		{
			offset += 2;
			while (offset + 1 < size
				&& !(text[offset] == '*' && text[offset + 1] == '/'))
				++offset;
			offset = (offset + 2 < size) ? offset + 2 : size;
			continue;
		}
		break;
	}
	return offset;
}

//Identifier bytes for the probes: ASCII name characters plus every
//non-ASCII byte (UTF-8 identifiers). Deliberately permissive — an
//uncertain shape declines and keeps the historical reading.
inline bool IsIdentStart(char c)
{
	const unsigned char u = static_cast<unsigned char>(c);
	return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z')
		|| u == '_' || u >= 0x80;
}

inline bool IsIdentChar(char c)
{
	const unsigned char u = static_cast<unsigned char>(c);
	return IsIdentStart(c) || (u >= '0' && u <= '9');
}

inline size_t SkipIdent(const std::string& text, size_t offset)
{
	while (offset < text.size() && IsIdentChar(text[offset]))
		++offset;
	return offset;
}

//v0.15.0.f3: the class-body retired direct-initialization probe's body
//(contract in ScriptScanner::RetiredInitParenthesis). `line`/`column`
//are flex's token position, where the column is one past the token.
bool RetiredInitParenthesis(const std::string& text,
	const std::vector<size_t>& lineStarts, size_t line, size_t column);

} //namespace scanner_probe
} //namespace nlang
