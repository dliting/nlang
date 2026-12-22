/*---
    Verification-only command entry point.
---*/
#pragma once
#include <string>
namespace nlang {
int VerifyCommand(int argc, char** argv, const std::string& stdlib);
}
