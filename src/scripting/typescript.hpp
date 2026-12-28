// Runs TypeScript without a compiler: it removes the types, and it changes `import` and `export`, so that a file becomes
// one JavaScript function.
//
//   const auto module = to_javascript("lib.ts", "import { cut } from './cut'\nexport const f = (s: string): string => cut(s)");
//   module->imports     { "./cut" }
//   module->code        (function (__import, __exports) { … const { cut: cut, } = __import("./cut");
//
//                              const f = (s        )         => cut(s)
//                       })
//
// Spaces replace the types, so the text keeps its positions: line N of the file is line N + 1 of the code, and the columns
// are the same. Enumerations, namespaces, and parameter properties need new code, so they give an error.
#pragma once
#include "../base/core.hpp"

namespace cex {

struct JavaScript {
    std::string              code;
    std::vector<std::string> imports;        // The names of the other modules, each one time.
    bool                     fetch = false;  // The code can use the network.
};

// `file` selects the language (".ts" and ".mts" have types) and is a part of the messages: "SyntaxError: lib.ts:2:7: …".
Result<JavaScript> to_javascript(std::string_view file, std::string_view source);

}  // namespace cex
