#pragma once

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>

#include <string>

#include "core/pipeline.h"

namespace holos::mcp {

struct Options {
    std::string version;
    size_t max_nonstream_chars = 50000;
    size_t max_text_chars = 50000;
};

// Stateless MCP Streamable HTTP endpoint (POST /mcp, JSON-RPC 2.0, JSON-відповіді).
drogon::HttpResponsePtr handle_http(const drogon::HttpRequestPtr& req, Pipeline& pipeline,
                                    const Options& opt);

}  // namespace holos::mcp
