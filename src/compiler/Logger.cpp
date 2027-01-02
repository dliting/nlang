/*-----------------------------------------------------------------------------
	ncomp/intf/Logger.cpp
	This file define the implementation of compile logs.
-----------------------------------------------------------------------------*/

#include "Logger.h"
#include <ostream>
#include <cassert>
#include <iosfwd>
#include <sstream>
#include <cstdarg>
#include <cstdio>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

struct MakeLogHeader
{
	MakeLogHeader(CompileLogLevel level, 
		const ISourceLocation* pLocation):
		m_Level(level), m_pLocation(pLocation)
	{
	}

	const CompileLogLevel m_Level;
	const ISourceLocation* m_pLocation;
};

std::ostream& operator<<(std::ostream& os, const MakeLogHeader& maker)
{
	if (maker.m_Level == CLL_More)
		os << '\t';
	bool bEmptyHeader = true;
	if (maker.m_pLocation)
	{
		const std::string sLocation = maker.m_pLocation->ToString();
		if (!sLocation.empty())
			os << sLocation << ": ";
	}
	const char* szLevelName = CompileLogger::LOG_LEVEL_NAMES[maker.m_Level];
	if (szLevelName[0] != '\0')
		os << szLevelName << ": ";
	return os;
}

const char* CompileLogger::LOG_LEVEL_NAMES[CLL_COUNT] =
{
	"", //info
	"Warning",
	"Error",
	"Fatal error",
	"" //more
};

//Definition of the pure virtual destructor: a pure virtual function cannot
//carry a body in its class definition ([class.pure]), and base-subobject
//destruction in derived destructors calls it, so the definition must exist.
CompileLogger::~CompileLogger() {}

void CompileLogger::Log(CompileLogLevel level, const char* szFormat, ...)
{
	va_list ap;
	va_start(ap, szFormat);
	VLog(level, nullptr, szFormat, ap);
	va_end(ap);
}

void CompileLogger::Log(CompileLogLevel level, 
	const ISourceLocation* pLocation, const char* szFormat, ...)
{
	va_list ap;
	va_start(ap, szFormat);
	VLog(level, pLocation, szFormat, ap);
	va_end(ap);
}

void CompileLogger::VLog(CompileLogLevel level, 
	const ISourceLocation* pLocation, const char* szFormat, va_list& ap)
{
	NLANG_ASSERT(szFormat);
	static const size_t MAX_MSG_LENGTH = 1024;
	char szMessage[MAX_MSG_LENGTH];
	vsnprintf(szMessage, MAX_MSG_LENGTH, szFormat, ap);
	szMessage[MAX_MSG_LENGTH - 1] = '\0';
	WriteLog(level, pLocation, szMessage);
	if (level == CLL_Warn)
		m_nWarnings++;
	else if (level == CLL_Error)
		m_nErrors++;
	else if (level == CLL_Fatal)
		m_nFatals++;
}

CompileLogItem::CompileLogItem(CompileLogLevel level,
	ISourceLocation* pLocation, const char* szMessage) :
	m_Level(level),
	m_upLocation(pLocation),
	m_upMessage(std::make_unique<std::string>(szMessage))
{
}

CompileLogItem::~CompileLogItem()
{
	// m_upLocation and m_upMessage are unique_ptr - auto-deleted
}

std::string CompileLogItem::FullMessage() const
{
	NLANG_ASSERT(m_Level < CLL_COUNT);
	std::stringstream ss;
	ss << MakeLogHeader(m_Level, m_upLocation.get()) << *m_upMessage;
	return ss.str();
}

ListCompileLogger::ListCompileLogger() :
	m_upItems(new ItemList())
{
}

ListCompileLogger::~ListCompileLogger()
{
	clear();
	// m_upItems is now unique_ptr - auto-deleted
}

void ListCompileLogger::clear()
{
	//v0.16.27: the items hold unique_ptr — clear() releases them all.
	m_upItems->clear();
}

void ListCompileLogger::WriteLog(CompileLogLevel level,
	const ISourceLocation* pLocation, const char* szMessage)
{
	//v0.16.27 pattern B: the location clone and the item are held
	//uniquely until the list adopts them — the item ctor's raw hand-off
	//is the public-signature face, so the clone releases into it.
	auto upLoc = pLocation ? pLocation->Clone() : nullptr;
	m_upItems->push_back(std::make_unique<CompileLogItem>(
		level, upLoc.release(), szMessage));
}


StreamCompileLogger::StreamCompileLogger(std::ostream& os): m_Stream(os)
{
}

void StreamCompileLogger::WriteLog(CompileLogLevel level, 
	const ISourceLocation* pLocation, const char* szMessage)
{
	m_Stream << MakeLogHeader(level, pLocation) << szMessage << std::endl;
}

} //namespace nlang
