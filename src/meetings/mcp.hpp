// The meetings for AI agents: a server for the Model Context Protocol. A message is one line of JSON. The server only reads
// the library, and it reads the files again for each request, so an agent can follow a meeting that runs.
#pragma once
#include "library.hpp"

namespace cex {

class McpServer {
  public:
    explicit McpServer(MeetingLibrary library) : library_(std::move(library)) {}
    // Takes the next bytes of the input and returns the answers, one line for each. `end`: no more input comes.
    std::string feed(std::string_view bytes, bool end = false);
    // Answers one message. Empty for a notification.
    [[nodiscard]] std::string answer(std::string_view message, int64_t now) const;

  private:
    std::string finish_line();

    MeetingLibrary library_;
    std::string    line_;
    bool           too_long_ = false;
};

// `cex mcp [--meetings-dir PATH]`: serves until the end of the input.
void serve_mcp(MeetingLibrary library, int input = 0, int output = 1);

}  // namespace cex
