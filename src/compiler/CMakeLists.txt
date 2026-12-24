# Generate lexer and parser from grammar files
set(GRAMMAR_DIR ${CMAKE_CURRENT_SOURCE_DIR}/grammar)
set(GENERATED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/generated)
file(MAKE_DIRECTORY ${GENERATED_DIR})

# Require Flex and Bison for grammar generation
if(NOT FLEX_EXE OR NOT BISON_EXE)
    message(FATAL_ERROR
        "Flex and Bison are required to generate the parser/lexer.\n"
        "Set -DFLEX_EXE=<path> and -DBISON_EXE=<path> on Windows, "
        "or ensure they are on PATH.\n"
        "Windows users: download from https://github.com/lexxmark/winflexbison")
endif()

add_custom_command(
    OUTPUT ${GENERATED_DIR}/nlang.tab.cpp ${GENERATED_DIR}/nlang.tab.h
    #The grammar carries accepted conflicts (2026-11-30 merged-grammar
    #re-measure: the counts live in the header ledger in nlang.y), and
    #deterministic parsers cannot
    #use %expect alongside any r/r conflict, so the conflict notices are
    #silenced here; the counts are pinned by the accepted-conflict ledger
    #in nlang.y and its re-measurement gate.
    COMMAND ${BISON_EXE} -d --header=${GENERATED_DIR}/nlang.tab.h
        -Wno-conflicts-sr -Wno-conflicts-rr
        -o ${GENERATED_DIR}/nlang.tab.cpp ${GRAMMAR_DIR}/nlang.y
    DEPENDS ${GRAMMAR_DIR}/nlang.y
    COMMENT "Generating Bison parser"
)

add_custom_command(
    OUTPUT ${GENERATED_DIR}/nlang.lex.cpp ${GENERATED_DIR}/nlang.lex.h
    COMMAND ${FLEX_EXE} --header-file=nlang.lex.h
        -o nlang.lex.cpp ${GRAMMAR_DIR}/nlang.l
    WORKING_DIRECTORY ${GENERATED_DIR}
    DEPENDS ${GRAMMAR_DIR}/nlang.l ${GENERATED_DIR}/nlang.tab.h
    COMMENT "Generating Flex lexer"
)

#The embedded prelude TUs are hard sources of nlang_compiler: the build
#generates them from stdlib/lang.n and stdlib/containers.n (the
#declarations' source of truth), so editing those files re-embeds on
#the next build.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(LANG_PRELUDE_SRC ${PROJECT_SOURCE_DIR}/stdlib/lang.n)
set(LANG_PRELUDE_EMBED ${CMAKE_CURRENT_BINARY_DIR}/generated/lang_embedded.cpp)
add_custom_command(
    OUTPUT ${LANG_PRELUDE_EMBED}
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/embed_source.py
            ${LANG_PRELUDE_SRC} ${LANG_PRELUDE_EMBED} kLangPreludeSource
    DEPENDS ${LANG_PRELUDE_SRC} ${PROJECT_SOURCE_DIR}/tools/embed_source.py
    COMMENT "Embedding stdlib/lang.n"
)
set(CONTAINERS_PRELUDE_SRC ${PROJECT_SOURCE_DIR}/stdlib/containers.n)
set(CONTAINERS_PRELUDE_EMBED
    ${CMAKE_CURRENT_BINARY_DIR}/generated/containers_embedded.cpp)
add_custom_command(
    OUTPUT ${CONTAINERS_PRELUDE_EMBED}
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/embed_source.py
            ${CONTAINERS_PRELUDE_SRC} ${CONTAINERS_PRELUDE_EMBED}
            kContainersPreludeSource
    DEPENDS ${CONTAINERS_PRELUDE_SRC} ${PROJECT_SOURCE_DIR}/tools/embed_source.py
    COMMENT "Embedding stdlib/containers.n"
)

add_library(nlang_compiler
    ${GENERATED_DIR}/nlang.tab.cpp
    ${GENERATED_DIR}/nlang.lex.cpp
    ${LANG_PRELUDE_EMBED}
    ${CONTAINERS_PRELUDE_EMBED}
    SyntaxNode.cpp
    SyntaxTree.cpp
    TranslationUnit.cpp
    ScriptParser.cpp
    ScriptScanner.cpp
    ScriptScannerProbe.cpp
    ScriptLocation.cpp
    Utf8.cpp
    BuildEnvironment.cpp
    BuildEnvironmentTypeMembers.cpp
    ModuleBuilder.cpp
    ModuleBuilderScriptEntries.cpp
    ModuleBuilderImports.cpp
    ModuleBuilderExternalImports.cpp
    ModuleBuilderArtifactCache.cpp
    ModuleBuilderImportCycles.cpp
    ModuleBuilderChecks.cpp
    ModuleBuilderMethodContracts.cpp
    ModuleBuilderOverrideContracts.cpp
    ModuleBuilderInterfaceContracts.cpp
    GenericDeclContracts.cpp
    GenericInstanceRegistry.cpp
    builder/BindingTable.cpp
    builder/ExprResolverTypeArgs.cpp
    builder/ExprResolverGenericUse.cpp
    builder/ExprResolverGenericMiss.cpp
    builder/ExprResolverGenericRewrite.cpp
    ModuleBuilderStaticNamespace.cpp
    ModuleBuilderUnits.cpp
    ModuleBuilderOwnerTags.cpp
    Logger.cpp
    CastInfo.cpp
    SnArrayTypeToken.cpp
    SnTypes.cpp
    SnData.cpp
    SnExpressions.cpp
    SnExpressionsInvoke.cpp
    SnExpressionsLambda.cpp
    SnExpressionsValues.cpp
    SnExpressionsDefault.cpp
    SnChildSync.cpp
    SnStatements.cpp
    SnStatementsFlow.cpp
    SnStatementsException.cpp
    SnExtraTypes.cpp
    SnMisc.cpp
    SnClassDecls.cpp
    SnTypeDecls.cpp
    Utils.cpp
    builder/ExprResolver.cpp
    builder/ExprResolverStdLib.cpp
    builder/ExprResolverTypeMemberHint.cpp
    builder/ExprResolverQualified.cpp
    builder/ExprResolverQualifiedMember.cpp
    builder/ExprResolverPackageAdmission.cpp
    builder/ExprResolverMember.cpp
    builder/ExprResolverMemberBuiltins.cpp
    builder/ExprResolverStreamBuiltins.cpp
    builder/ExprResolverMemberProtocol.cpp
    builder/ExprResolverMemberFunc.cpp
    builder/ExprResolverMemberFields.cpp
    builder/ExprResolverTypeNameLookup.cpp
    builder/ExprResolverVisibilityDiag.cpp
    builder/ExprResolverTypes.cpp
    builder/ExprResolverGenerics.cpp
    builder/ExprResolverGenericInstantiation.cpp
    builder/ExprResolverTypeParamBind.cpp
    builder/ExprResolverGenericEdges.cpp
    builder/ExprResolverGenericInstantiationIface.cpp
    builder/ExprResolverGenericDefaults.cpp
    builder/ExprResolverBuiltinClasses.cpp
    builder/ExprResolverStaticFace.cpp
    builder/ExprResolverThreadNs.cpp
    builder/ExprResolverTypedSpawn.cpp
    builder/ExprResolverFuncRef.cpp
    builder/ExprResolverFuncRefGeneric.cpp
    builder/ExprResolverFuncRefUnify.cpp
    builder/ExprResolverLambda.cpp
    builder/ExprResolverValues.cpp
    builder/ExprResolverIsTest.cpp
    builder/ExprResolverDefault.cpp
    builder/TypeArgSpelling.cpp
    builder/TypeArgInference.cpp
    builder/TypeParamConstraintChecks.cpp
    builder/TypeParamConstraintJudgments.cpp
    builder/TypeParamConstraintTargets.cpp
    builder/ExprResolverSubscript.cpp
    builder/ExprResolverFancyRead.cpp
    builder/FancyIndexLadder.cpp
    builder/ExprResolverAlias.cpp
    builder/ExprResolverBinary.cpp
    builder/ExprResolverEnumOps.cpp

    builder/ExprResolverArrayOps.cpp
    builder/ExprResolverBitwise.cpp
    builder/ExprResolverTypeGates.cpp
    builder/ExprResolverTypeParamOperand.cpp
    builder/ExprResolverGenericInstantiationStruct.cpp
    builder/ExprResolverNew.cpp
    builder/ExprResolverNewArray.cpp
    builder/ExprResolverNewCtor.cpp
    builder/ExprResolverInitList.cpp
    builder/ExprResolverInitListTarget.cpp
    builder/ExprResolverInitListCtor.cpp
    builder/ExprResolverInitListForm.cpp
    builder/ExprResolverInvoke.cpp
    builder/ExprResolverInvokeNamed.cpp
    builder/ExprResolverInvokeDiag.cpp
    builder/ExprResolverInvokeMatch.cpp
    builder/ExprResolverInvokeScopes.cpp
    builder/ExprResolverInvokeReceiver.cpp
    builder/ExprResolverDelegate.cpp
    builder/ExprResolverCast.cpp
    builder/ExprResolverSubstStaging.cpp
    builder/ExprResolverBinding.cpp
    builder/ExprResolverCastFit.cpp
    builder/StatementResolver.cpp
    verification/Verification.cpp
    verification/Encoding.cpp
    verification/ContractAudit.cpp
    verification/CallSession.cpp
    verification/Solver.cpp
    verification/SolverProcess.cpp
    builder/ContractChecker.cpp
    builder/StatementResolverDecls.cpp
    builder/StatementResolverFunctionModifiers.cpp
    builder/StatementResolverDeclCtor.cpp
    builder/StatementResolverDeclEnum.cpp
    builder/StatementResolverDeclArray.cpp
    builder/StatementResolverDeclDefaults.cpp
    builder/StatementResolverDeclStatic.cpp
    builder/StatementResolverTypes.cpp
    builder/StatementResolverInterface.cpp
    builder/StatementResolverAssign.cpp
    builder/StatementResolverTensorAssign.cpp
    builder/StatementResolverReturn.cpp
    builder/StatementResolverCompound.cpp
    builder/StatementResolverFlow.cpp
    builder/StatementResolverRef.cpp
    builder/RefBindJudgment.cpp
    builder/StatementResolverSwitch.cpp
    builder/StatementResolverException.cpp
    builder/StatementResolverSuper.cpp
    builder/StatementResolverStoreGates.cpp
    builder/ClassFieldInitializerInjection.cpp
    builder/MemberRefInitializerFold.cpp
    builder/StaticInitSynthesis.cpp
    builder/LambdaCaptureAnalysis.cpp
    builder/LambdaCaptureClassify.cpp
    builder/LambdaCaptureRecord.cpp
    builder/LambdaDisplaySynthesis.cpp
    builder/SynthResolvedTypes.cpp
    builder/ModuleRegistry.cpp
    builder/ModuleRegistryGate.cpp
    builder/ModuleRegistryModuleVars.cpp
    builder/ModuleRegistryVisibility.cpp
    builder/ImportCycleCheck.cpp

    #Bytecode codegen backend (moved from src/vm/backend
    #with the library layering split, docs/dev/library_layering_
    #design.md §6); the duplicate RegisterStructs.cpp row of the
    #old vm table is listed once here.
    codegen/DescriptorSpelling.cpp
    codegen/VmBackend.cpp
    codegen/VmBackendSignatures.cpp
    codegen/WriteModuleArtifact.cpp
    codegen/DeclPredicates.cpp
    codegen/GenerateUnits.cpp
    codegen/Register.cpp
    codegen/RegisterStructs.cpp
    codegen/Slots.cpp
    codegen/RegisterArrayTypes.cpp
    codegen/RegisterClass.cpp
    codegen/RegisterClassMethods.cpp
    codegen/RegisterClassEdges.cpp
    codegen/ResolveBareIdentifier.cpp
    codegen/EmitStaticInit.cpp
    codegen/RegisterInterfaces.cpp
    codegen/RegisterEnums.cpp
    codegen/BuiltinClasses.cpp
    codegen/Types.cpp
    codegen/VmBackendExprDesc.cpp
    codegen/EmitCall.cpp
    codegen/EmitCtorCall.cpp
    codegen/WalkersExpr.cpp
    codegen/WalkersExprRef.cpp
    codegen/WalkersStmt.cpp
    codegen/WalkersMaxArgs.cpp
    codegen/EmitExprCore.cpp
    codegen/EmitExprDelegate.cpp
    codegen/EmitExprIdent.cpp
    codegen/EmitExprCast.cpp
    codegen/EmitExprCastBox.cpp
    codegen/EmitExprSubscript.cpp
    codegen/EmitExprBinary.cpp
    codegen/EmitExprShortCircuit.cpp
    codegen/EmitExprTypeParamArith.cpp
    codegen/EmitExprNew.cpp
    codegen/EmitExprInitList.cpp
    codegen/EmitExprInitListND.cpp
    codegen/EmitInitListAggregate.cpp
    codegen/EmitExprMember.cpp
    codegen/EmitExprMemberFieldLoad.cpp
    codegen/FieldOffsets.cpp
    codegen/EmitExprMemberCall.cpp
    codegen/EmitMethodSignature.cpp
    codegen/EmitExprMemberStatic.cpp
    codegen/EmitExprMemberString.cpp
    codegen/EmitGenericBoxing.cpp
    codegen/EmitExprMemberArray.cpp
    codegen/EmitArrayBoundary.cpp
    codegen/EmitArrayOpcodes.cpp
    codegen/EmitStmtDecl.cpp
    codegen/EmitStmtAssign.cpp
    codegen/EmitStmtRef.cpp
    codegen/EmitExprRef.cpp
    codegen/EmitCapture.cpp
    codegen/EmitCaptureStorage.cpp
    codegen/EmitCaptureFrame.cpp
    codegen/EmitStmtCompound.cpp
    codegen/EmitStmtStore.cpp
    codegen/EmitStmtFlow.cpp
    codegen/LineTableEmit.cpp
    codegen/EmitStmtForeach.cpp
    codegen/EmitStmtForeachString.cpp
    codegen/EmitStmtSwitch.cpp
    codegen/EmitStmtTry.cpp
    codegen/EmitStmtDefer.cpp
    codegen/TypeDescBuild.cpp
)

target_include_directories(nlang_compiler
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        #nlang.tab.h (yytokentype) is the token vocabulary behind
        #ScriptScanner::NextToken -- tool consumers (IDE highlighting)
        #need it. Its prologue includes ScriptLocation.h/SyntaxTree.h by
        #bare name, so the compiler header subdir must be public too.
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/generated>
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include/nlang/compiler>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/builder
        ${CMAKE_CURRENT_SOURCE_DIR}/codegen
)

target_link_libraries(nlang_compiler
    #nlang_runtime arrives transitively through nlang_core (library
    #layering split, docs/dev/library_layering_design.md §6): the module
    #image / bytecode vocabulary lives in core, so the compiler's public
    #edge is core, not the runtime it wraps.
    PUBLIC nlang_core
    PRIVATE nlang_langservice
)

target_compile_definitions(nlang_compiler
    PRIVATE NLANG_COMPILER_EXPORT
    PRIVATE YY_NO_UNISTD_H     # Prevent flex-generated .h from including <unistd.h>
)

if(NLANG_ENABLE_LLVM)
    target_compile_definitions(nlang_compiler PRIVATE NLANG_ENABLE_LLVM)
    target_include_directories(nlang_compiler PRIVATE ${LLVM_INCLUDE_DIRS})
    target_link_libraries(nlang_compiler PRIVATE ${LLVM_LIBRARIES})
endif()
