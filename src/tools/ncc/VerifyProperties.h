/*---
    VerifyProperties.h — contract property collection shared by the CI
    policy runner (Assertions/Properties), split from VerifyCommand.cpp
    to keep that translation unit under the size guard.
---*/
#pragma once
#include <nlang/compiler/SnMisc.h>
#include <map>
#include <string>
namespace nlang {
std::map<std::string, size_t> Properties(const SnFunction& fn);
}
