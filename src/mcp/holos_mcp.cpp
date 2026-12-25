// holos-mcp — stdio <-> Streamable HTTP (POST /mcp) проксі для holos-server.
// Читає newline-delimited JSON-RPC 2.0 зі stdin, пересилає кожне повідомлення
// POST-ом на HOLOS_MCP_URL (типово http://127.0.0.1:8004/mcp), друкує
// відповіді в stdout. Логи — лише в stderr (stdio-транспорт MCP).
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
static constexpr socket_t kInvalidSocket = INVALID_SOCKET;
#else
#include <netdb.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
using socket_t = int;
static constexpr socket_t kInvalidSocket = -1;
#endif

#ifndef HOLOS_VERSION
#define HOLOS_VERSION "0.9.1"
#endif

namespace {

using json = nlohmann::json;

struct Url {
    std::string host;
    std::string port = "80";
    std::string path = "/";
    std::string authority;
};

bool parse_url(const std::string& raw, Url& out, std::string& err) {
    std::string s = raw;
    const std::string scheme = "http://";
    if (s.rfind(scheme, 0) != 0) {
        err = "підтримується лише http:// URL (отримано: " + raw + ")";
        return false;
    }
    s.erase(0, scheme.size());
    const size_t slash = s.find('/');
    std::string authority = slash == std::string::npos ? s : s.substr(0, slash);
    out.path = slash == std::string::npos ? "/" : s.substr(slash);
    if (authority.empty()) {
        err = "URL без хоста: " + raw;
        return false;
    }
    out.authority = authority;
    if (authority.front() == '[') {
        const size_t close = authority.find(']');
        if (close == std::string::npos) {
            err = "некоректний IPv6 у URL: " + raw;
            return false;
        }
        out.host = authority.substr(1, close - 1);
        if (close + 1 < authority.size() && authority[close + 1] == ':')
            out.port = authority.substr(close + 2);
    } else {
        const size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            out.host = authority.substr(0, colon);
            out.port = authority.substr(colon + 1);
        } else {
            out.host = authority;
        }
    }
    if (out.host.empty() || out.port.empty()) {
        err = "некоректний URL: " + raw;
        return false;
    }
    return true;
}

void close_socket(socket_t s) {
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

bool send_all(socket_t s, const char* data, size_t n) {
    size_t sent = 0;
    while (sent < n) {
#ifdef MSG_NOSIGNAL
        const int flags = MSG_NOSIGNAL;
#else
        const int flags = 0;
#endif
        const auto r = ::send(s, data + sent, static_cast<int>(n - sent), flags);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
}

std::string lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim_cr(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) ++b;
    return s.substr(b);
}

bool dechunk(const std::string& in, std::string& out) {
    size_t pos = 0;
    out.clear();
    while (pos < in.size()) {
        const size_t line_end = in.find("\r\n", pos);
        if (line_end == std::string::npos) return false;
        std::string size_line = in.substr(pos, line_end - pos);
        const size_t semi = size_line.find(';');
        if (semi != std::string::npos) size_line.resize(semi);
        size_line = trim_cr(size_line);
        if (size_line.empty()) return false;
        char* endp = nullptr;
        const unsigned long long len = std::strtoull(size_line.c_str(), &endp, 16);
        if (endp == size_line.c_str() || *endp != '\0') return false;
        pos = line_end + 2;
        if (len == 0) {
            // trailing headers / CRLF
            return true;
        }
        if (pos + len + 2 > in.size()) return false;
        out.append(in, pos, static_cast<size_t>(len));
        pos += static_cast<size_t>(len);
        if (in.compare(pos, 2, "\r\n") != 0) return false;
        pos += 2;
    }
    return true;
}

struct HttpResult {
    int status = 0;
    std::string body;
};

bool http_post(const Url& url, const std::string& body, HttpResult& res, std::string& err) {
    struct addrinfo hints {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* ai = nullptr;
    const int gai = getaddrinfo(url.host.c_str(), url.port.c_str(), &hints, &ai);
    if (gai != 0 || !ai) {
        err = "не вдалося розв'язати хост " + url.host + ":" + url.port;
        return false;
    }

    socket_t sock = kInvalidSocket;
    for (struct addrinfo* p = ai; p; p = p->ai_next) {
        sock = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock == kInvalidSocket) continue;
        if (::connect(sock, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
        close_socket(sock);
        sock = kInvalidSocket;
    }
    freeaddrinfo(ai);
    if (sock == kInvalidSocket) {
        err = "не вдалося підключитися до " + url.host + ":" + url.port;
        return false;
    }

    std::ostringstream req;
    req << "POST " << url.path << " HTTP/1.1\r\n"
        << "Host: " << url.authority << "\r\n"
        << "Content-Type: application/json\r\n"
        << "Accept: application/json, text/event-stream\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    const std::string req_str = req.str();
    if (!send_all(sock, req_str.data(), req_str.size())) {
        close_socket(sock);
        err = "помилка відправки HTTP-запиту";
        return false;
    }

    std::string raw;
    char buf[8192];
    for (;;) {
        const auto n = ::recv(sock, buf, sizeof(buf), 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<size_t>(n));
    }
    close_socket(sock);

    const size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) {
        err = "некоректна HTTP-відповідь (немає заголовків)";
        return false;
    }
    const std::string head = raw.substr(0, hdr_end);
    std::string payload = raw.substr(hdr_end + 4);
    std::istringstream hs(head);
    std::string status_line;
    std::getline(hs, status_line);
    if (!status_line.empty() && status_line.back() == '\r') status_line.pop_back();
    {
        std::istringstream ss(status_line);
        std::string httpver;
        ss >> httpver >> res.status;
        if (!ss || res.status == 0) {
            err = "некоректний HTTP status line";
            return false;
        }
    }
    std::map<std::string, std::string> headers;
    std::string line;
    while (std::getline(hs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string k = lower_ascii(line.substr(0, colon));
        std::string v = trim_cr(line.substr(colon + 1));
        headers[k] = v;
    }
    auto it_te = headers.find("transfer-encoding");
    if (it_te != headers.end() && lower_ascii(it_te->second).find("chunked") != std::string::npos) {
        std::string decoded;
        if (!dechunk(payload, decoded)) {
            err = "не вдалося декодувати chunked HTTP-відповідь";
            return false;
        }
        payload.swap(decoded);
    } else {
        auto it_len = headers.find("content-length");
        if (it_len != headers.end()) {
            const unsigned long long len = std::strtoull(it_len->second.c_str(), nullptr, 10);
            if (payload.size() > len) payload.resize(static_cast<size_t>(len));
        }
    }
    res.body = std::move(payload);
    return true;
}

std::string make_error(const json& id, int code, const std::string& message) {
    json j;
    j["jsonrpc"] = "2.0";
    j["id"] = id.is_null() ? json(nullptr) : id;
    j["error"] = {{"code", code}, {"message", message}};
    return j.dump();
}

void usage(std::ostream& os) {
    os << "holos-mcp " << HOLOS_VERSION
       << " — stdio-проксі до MCP Streamable HTTP сервера holos-server\n"
       << "Usage: holos-mcp [--url http://127.0.0.1:8004/mcp]\n"
       << "Env: HOLOS_MCP_URL (типово http://127.0.0.1:8004/mcp)\n";
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "holos-mcp: WSAStartup failed\n";
        return 1;
    }
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    std::string url_str = "http://127.0.0.1:8004/mcp";
    if (const char* env = std::getenv("HOLOS_MCP_URL"); env && *env) url_str = env;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--help" || a == "-h") {
            usage(std::cout);
#ifdef _WIN32
            WSACleanup();
#endif
            return 0;
        }
        if (a == "--version") {
            std::cout << HOLOS_VERSION << "\n";
#ifdef _WIN32
            WSACleanup();
#endif
            return 0;
        }
        if (a == "--url") {
            if (i + 1 >= argc) {
                std::cerr << "holos-mcp: --url потребує значення\n";
#ifdef _WIN32
                WSACleanup();
#endif
                return 2;
            }
            url_str = argv[++i];
            continue;
        }
        std::cerr << "holos-mcp: невідомий аргумент: " << a << "\n";
        usage(std::cerr);
#ifdef _WIN32
        WSACleanup();
#endif
        return 2;
    }

    Url url;
    std::string parse_err;
    if (!parse_url(url_str, url, parse_err)) {
        std::cerr << "holos-mcp: " << parse_err << "\n";
#ifdef _WIN32
        WSACleanup();
#endif
        return 2;
    }

    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string line;
    while (std::getline(std::cin, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty()) continue;
        json msg;
        try {
            msg = json::parse(line);
        } catch (const std::exception& e) {
            std::cout << make_error(nullptr, -32700, std::string("Parse error: ") + e.what()) << "\n"
                      << std::flush;
            continue;
        }
        const bool has_id = msg.is_object() && msg.contains("id");
        const json id = has_id ? msg["id"] : json(nullptr);
        HttpResult res;
        std::string err;
        if (!http_post(url, line, res, err)) {
            std::cerr << "holos-mcp: " << err << "\n";
            if (has_id)
                std::cout << make_error(id, -32000, "holos-mcp: " + err) << "\n" << std::flush;
            continue;
        }
        if (!res.body.empty()) {
            std::cout << res.body;
            if (res.body.back() != '\n') std::cout << "\n";
            std::cout << std::flush;
        } else if (has_id) {
            std::cout << make_error(id, -32603, "порожня відповідь сервера (HTTP " +
                                                    std::to_string(res.status) + ")")
                      << "\n"
                      << std::flush;
        }
        if (res.status >= 400) {
            std::cerr << "holos-mcp: HTTP " << res.status << " від " << url_str << "\n";
        }
    }
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}
