/*--- ProjectFile.h - the .nproj project file reader -----------------
 *
 * Phase 10 Step 0 introduced the reader inside ncc; v0.16.25 moved it
 * here (nlang_pkg, design D9) so npkg and ncc share ONE .nproj parser
 * - never a second implementation. v0.16.25 also extends the shape
 * (design D2): the <Project> element may carry a version attribute
 * (its presence opts the project into embedding a manifest and into
 * publishing) and a <Dependencies> block of <Dep name range/> rows.
 */
#pragma once

#include <string>
#include <vector>

#include "nlang/pkg/Manifest.h"

namespace nlang::pkg {

//A compiled unit set described by a .nproj XML file.
//  <?xml version="1.0" encoding="UTF-8"?>
//  <Project name="Hello" version="1.2.0" outputDir="bin" intermediateDir="obj">
//    <Sources>
//      <File path="main.n"/>
//    </Sources>
//    <ImportPaths>
//      <Dir path="libs"/>
//    </ImportPaths>
//    <Natives>
//      <Native path="libs/nlang_net.dll"/>
//    </Natives>
//    <Dependencies>
//      <Dep name="json" range="^1.0.0"/>
//    </Dependencies>
//  </Project>
//Paths are relative to the .nproj's directory and resolved to absolute on
//load. intermediateDir is IDE-facing and ignored by ncc, which only
//consumes name/outputDir/sources/importPaths/nativeMembers. version and
//dependencies feed the package manager (v0.16.25): a declared version
//embeds a manifest at build time and enables publish; dependencies
//declare third-party requirements resolved by npkg install.
struct ProjectFile {
    std::string name;        //module/output name; defaults to the file stem
    std::string projectDir;  //absolute directory of the .nproj file
    std::string outputDir;   //relative output dir ("" -> project dir)
    std::string version;     //declared package version ("" -> none)
    std::vector<std::string> sources;  //absolute .n paths, project-file order
    //Optional <ImportPaths>: directories searched for library .n sources
    //and native DLLs; absolute, project-file order (de-duplicated later by
    //the search-path builder).
    std::vector<std::string> importPaths;
    //Optional <Natives>: native library files packed into the
    //distribution archive beside the unit images; absolute, project-file
    //order. The package member key is the file name and no import name
    //ever resolves to them.
    std::vector<std::string> nativeMembers;
    //Optional <Dependencies>: third-party requirements (file order; the
    //embedded manifest sorts them when serializing).
    std::vector<ManifestDependency> dependencies;

    //Parses and validates. Returns false with a user-facing errorMessage
    //(missing file, XML error, wrong root, empty Sources, missing path
    //attr, bad version, bad dependency name/range, duplicate <Dep>).
    static bool Load(const std::string& projectPath, ProjectFile& out,
                     std::string& errorMessage);
};

//The project's declared identity as the embedded manifest member bytes
//(v0.16.25 design D2/D3): name + parsed version + dependencies through
//the serializer's golden template. No declared version = no manifest,
//so true with empty memberBytes (the "embedded iff version declared"
//rule). A declared version that fails to parse is false with a
//user-facing error - defense in depth: Load validated it already, but
//this seam must not assume its caller did. Dependencies ride in
//project order; SerializeManifest owns the name sort.
bool BuildProjectManifestMember(const ProjectFile& project,
                                std::string& memberBytes,
                                std::string& errorMessage);

} //namespace nlang::pkg
