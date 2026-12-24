#include "english_translit.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace holos {
namespace {

bool ascii_ieq(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x + ('a' - 'A'));
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y + ('a' - 'A'));
        if (x != y) return false;
    }
    return true;
}

bool ascii_alpha(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

bool ascii_digit(char c) { return c >= '0' && c <= '9'; }

char ascii_lower_char(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

std::string ascii_lower(std::string_view s) {
    std::string r;
    r.reserve(s.size());
    for (char c : s) r.push_back(ascii_lower_char(c));
    return r;
}

bool is_vow(char c) {
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u';
}

bool is_vowy(char c) { return is_vow(c) || c == 'y'; }

bool is_consonant(char c) {
    return c >= 'a' && c <= 'z' && !is_vowy(c);
}

int vowel_groups(std::string_view w) {
    int n = 0;
    bool prev = false;
    for (char c : w) {
        bool v = is_vowy(c);
        if (v && !prev) ++n;
        prev = v;
    }
    return n;
}

// Чи останній UTF-8 codepoint рядка — українська голосна.
bool last_uk_vowel(const std::string& s) {
    if (s.empty()) return false;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp = c;
    if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
        cp = (static_cast<uint32_t>(c & 0x1F) << 6) |
             (static_cast<unsigned char>(s[i + 1]) & 0x3F);
    } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
        cp = (static_cast<uint32_t>(c & 0x0F) << 12) |
             (static_cast<uint32_t>(static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
             (static_cast<unsigned char>(s[i + 2]) & 0x3F);
    }
    switch (cp) {
        case 0x0430: case 0x0435: case 0x0454: case 0x0438: case 0x0456:
        case 0x0457: case 0x043E: case 0x0443: case 0x044E: case 0x044F:
            return true;
        default:
            return false;
    }
}

// Відомий словник (історичний get_uk) — перший пріоритет.
const char* english_dictionary_uk(std::string_view w) {
    if (ascii_ieq(w, "I")) return "ай";
    if (ascii_ieq(w, "NATO")) return "\u043d\u0430\u0442\u043e";
    if (ascii_ieq(w, "UN")) return "\u044e \u0435\u043d";
    if (ascii_ieq(w, "EU")) return "\u0454\u0432\u0440\u043e\u0441\u043e\u044e\u0437";
    if (ascii_ieq(w, "USA")) return "\u044e \u0435\u0441 \u0435";
    if (ascii_ieq(w, "UK")) return "\u044e \u043a\u0435\u0439";
    if (ascii_ieq(w, "USSR")) return "\u0435\u0441 \u0435\u0441 \u0435\u0440";
    if (ascii_ieq(w, "UNESCO")) return "\u044e\u043d\u0435\u0441\u043a\u043e";
    if (ascii_ieq(w, "WHO")) return "ху";
    if (ascii_ieq(w, "HTML")) return "\u0445 \u0442 \u043c \u043b";
    if (ascii_ieq(w, "CSS")) return "\u0446 \u0441 \u0441";
    if (ascii_ieq(w, "JS")) return "\u0434\u0436 \u0441";
    if (ascii_ieq(w, "API")) return "\u0435 \u043f \u0456";
    if (ascii_ieq(w, "URL")) return "\u044e \u0435\u0440 \u043b";
    if (ascii_ieq(w, "HTTP")) return "\u0445 \u0442 \u0442 \u043f";
    if (ascii_ieq(w, "HTTPS")) return "\u0445 \u0442 \u0442 \u043f \u0441";
    if (ascii_ieq(w, "SQL")) return "\u0435\u0441 \u043a\u044e \u043b";
    if (ascii_ieq(w, "AI")) return "\u0435 \u0456";
    if (ascii_ieq(w, "ML")) return "\u0435\u043c \u043b";
    if (ascii_ieq(w, "GPU")) return "\u0433 \u043f \u044e";
    if (ascii_ieq(w, "CPU")) return "\u0446 \u043f \u044e";
    if (ascii_ieq(w, "RAM")) return "\u0440\u0435\u043c";
    if (ascii_ieq(w, "SSD")) return "\u0435\u0441 \u0435\u0441 \u0434\u0456";
    if (ascii_ieq(w, "USB")) return "\u044e \u0435\u0441 \u0431";
    if (ascii_ieq(w, "WiFi")) return "\u0432\u0430\u0439 \u0444\u0430\u0439";
    if (ascii_ieq(w, "Bluetooth")) return "\u0431\u043b\u044e\u0442\u0443\u0437";
    if (ascii_ieq(w, "GPS")) return "\u0433 \u043f \u0435\u0441";
    if (ascii_ieq(w, "PDF")) return "\u043f \u0434 \u0444";
    if (ascii_ieq(w, "XML")) return "\u0456\u043a\u0441 \u043c \u043b";
    if (ascii_ieq(w, "JSON")) return "\u0434\u0436\u0435\u0439 \u0441\u0430\u043d";
    if (ascii_ieq(w, "FAQ")) return "\u0444 \u0430 \u043a\u044e\u044e";
    if (ascii_ieq(w, "DIY")) return "\u0434 \u0456 \u0432\u0430";
    if (ascii_ieq(w, "ASAP")) return "\u0435\u0441 \u0435\u0439 \u043f";
    if (ascii_ieq(w, "CEO")) return "\u0441\u0456 \u0456 \u043e";
    if (ascii_ieq(w, "CTO")) return "\u0441\u0456 \u0442\u0456 \u043e";
    if (ascii_ieq(w, "CFO")) return "\u0441\u0456 \u0435\u0444 \u043e";
    if (ascii_ieq(w, "HR")) return "\u0445 \u0440";
    if (ascii_ieq(w, "PR")) return "\u043f \u0440";
    if (ascii_ieq(w, "QA")) return "\u043a\u044c\u044e \u0435";
    if (ascii_ieq(w, "DevOps")) return "\u0434\u0435\u0432 \u043e\u043f\u0441";
    if (ascii_ieq(w, "Frontend")) return "\u0444\u0440\u043e\u043d\u0442\u0435\u043d\u0434";
    if (ascii_ieq(w, "Backend")) return "\u0431\u0435\u043a\u0435\u043d\u0434";
    if (ascii_ieq(w, "Fullstack")) return "\u0444\u0443\u043b\u0441\u0442\u0435\u043a";
    if (ascii_ieq(w, "SDK")) return "\u0435\u0441 \u0434\u0456 \u043a\u0435\u0439";
    if (ascii_ieq(w, "CLI")) return "\u0446\u0456 \u0435\u043b\u044c \u0430\u0439";
    if (ascii_ieq(w, "GUI")) return "\u0433\u044e \u0430\u0439";
    if (ascii_ieq(w, "IDE")) return "\u0430\u0439 \u0434\u0456 \u0456";
    if (ascii_ieq(w, "OS")) return "\u043e \u0435\u0441";
    if (ascii_ieq(w, "DB")) return "\u0434 \u0431";
    if (ascii_ieq(w, "CRUD")) return "\u043a\u0440\u0430\u0434";
    if (ascii_ieq(w, "ORM")) return "\u043e\u0440\u043c";
    if (ascii_ieq(w, "MVC")) return "\u0435\u043c \u0432\u0456 \u0446\u0456";
    if (ascii_ieq(w, "REST")) return "\u0440\u0435\u0441\u0442";
    if (ascii_ieq(w, "GraphQL")) return "\u0433\u0440\u0430\u0444 \u043a\u044e \u043b";
    if (ascii_ieq(w, "WebSocket")) return "\u0432\u0435\u0431 \u0441\u043e\u043a\u0435\u0442";
    if (ascii_ieq(w, "OAuth")) return "\u043e \u043e\u0442";
    if (ascii_ieq(w, "JWT")) return "\u0434\u0436 \u0432 \u0442";
    if (ascii_ieq(w, "CI/CD")) return "\u0441\u0456 \u0430\u0439 \u0446\u0456 \u0434\u0456";
    if (ascii_ieq(w, "Docker")) return "\u0434\u043e\u043a\u0435\u0440";
    if (ascii_ieq(w, "Kubernetes")) return "\u043a\u0443\u0431\u0435\u0440\u043d\u0435\u0442\u0435\u0441";
    if (ascii_ieq(w, "Linux")) return "лінукс";
    if (ascii_ieq(w, "Windows")) return "віндоус";
    if (ascii_ieq(w, "macOS")) return "\u043c\u0430\u043a \u043e \u0435\u0441";
    if (ascii_ieq(w, "Android")) return "\u0430\u043d\u0434\u0440\u043e\u0457\u0434";
    if (ascii_ieq(w, "iOS")) return "\u0430\u0439 \u043e \u0435\u0441";
    if (ascii_ieq(w, "Python")) return "\u043f\u0430\u0439\u0442\u043e\u043d";
    if (ascii_ieq(w, "JavaScript")) return "\u044f\u0432\u0430\u0441\u043a\u0440\u0438\u043f\u0442";
    if (ascii_ieq(w, "TypeScript")) return "\u0442\u0430\u0439\u043f\u0441\u043a\u0440\u0438\u043f\u0442";
    if (ascii_ieq(w, "React")) return "\u0440\u0435\u0430\u043a\u0442";
    if (ascii_ieq(w, "Vue")) return "\u0432\u0027\u044e";
    if (ascii_ieq(w, "Angular")) return "\u0430\u043d\u0433\u0443\u043b\u044f\u0440";
    if (ascii_ieq(w, "Node")) return "\u043d\u043e\u0443\u0434";
    if (ascii_ieq(w, "npm")) return "\u0435\u043d \u043f \u043c";
    if (ascii_ieq(w, "yarn")) return "\u044f\u0440\u043d";
    if (ascii_ieq(w, "Git")) return "\u0433\u0456\u0442";
    if (ascii_ieq(w, "GitHub")) return "\u0433\u0456\u0442 \u0445\u0430\u0431";
    if (ascii_ieq(w, "GitLab")) return "\u0433\u0456\u0442 \u043b\u0430\u0431";
    if (ascii_ieq(w, "IntelliJ")) return "\u0456\u043d\u0442\u0435\u043b\u0438\u0434\u0436\u0435\u0439";
    if (ascii_ieq(w, "Postman")) return "\u043f\u043e\u0441\u0442\u043c\u0435\u043d";
    if (ascii_ieq(w, "Swagger")) return "\u0441\u0432\u0430\u0433\u0435\u0440";
    if (ascii_ieq(w, "Kafka")) return "\u043a\u0430\u0444\u043a\u0430";
    if (ascii_ieq(w, "Redis")) return "\u0440\u0435\u0434\u0456\u0441";
    if (ascii_ieq(w, "PostgreSQL")) return "\u043f\u043e\u0441\u0442\u0433\u0440\u0435\u0441 \u043a\u044e \u043b";
    if (ascii_ieq(w, "MySQL")) return "\u043c\u0430\u0439 \u043a\u044e \u043b";
    if (ascii_ieq(w, "MongoDB")) return "\u043c\u043e\u043d\u0433\u043e \u0434 \u0431";
    if (ascii_ieq(w, "AWS")) return "\u0435 \u0432\u0456 \u0435\u0441";
    if (ascii_ieq(w, "GCP")) return "\u0433 \u0441\u0456 \u043f";
    if (ascii_ieq(w, "Azure")) return "\u0430\u0436\u0443\u0440";
    if (ascii_ieq(w, "Terraform")) return "\u0442\u0435\u0440\u0440\u0430\u0444\u043e\u0440\u043c";
    if (ascii_ieq(w, "Ansible")) return "\u0435\u043d\u0441\u0438\u0431\u043b";
    if (ascii_ieq(w, "Jenkins")) return "\u0434\u0436\u0435\u043a\u0438\u043d\u0441";
    if (ascii_ieq(w, "Prometheus")) return "\u043f\u0440\u043e\u043c\u0435\u0442\u0435\u0443\u0441";
    if (ascii_ieq(w, "Grafana")) return "\u0433\u0440\u0430\u0444\u0430\u043d\u0430";
    if (ascii_ieq(w, "Elasticsearch")) return "\u0435\u043b\u0430\u0441\u0442\u0438\u043a \u0441\u0435\u0440\u0447";
    if (ascii_ieq(w, "Logstash")) return "\u043b\u043e\u0433\u0441\u0442\u0435\u0448";
    if (ascii_ieq(w, "Kibana")) return "\u043a\u0456\u0431\u0430\u043d\u0430";
    if (ascii_ieq(w, "Hello")) return "\u0445\u0435\u043b\u043e";
    if (ascii_ieq(w, "World")) return "\u0432\u043e\u0440\u043b\u0434";
    if (ascii_ieq(w, "Welcome")) return "велком";
    if (ascii_ieq(w, "Thanks")) return "\u0441\u0435\u043d\u043a\u0441";
    if (ascii_ieq(w, "Please")) return "\u043f\u043b\u0456\u0437";
    if (ascii_ieq(w, "Sorry")) return "\u0441\u043e\u0440\u0440\u0456";
    if (ascii_ieq(w, "Bye")) return "\u0431\u0430\u0439";
    if (ascii_ieq(w, "Goodbye")) return "\u0433\u0443\u0434\u0431\u0430\u0439";
    if (ascii_ieq(w, "Yes")) return "\u0454\u0441";
    if (ascii_ieq(w, "No")) return "\u043d\u043e\u0443";
    if (ascii_ieq(w, "OK")) return "\u043e\u0443 \u043a\u0435\u0439";
    if (ascii_ieq(w, "Okay")) return "\u043e\u0443 \u043a\u0435\u0439";
    if (ascii_ieq(w, "Sure")) return "шор";
    if (ascii_ieq(w, "Great")) return "\u0433\u0440\u0435\u0439\u0442";
    if (ascii_ieq(w, "Cool")) return "\u043a\u0443\u043b";
    if (ascii_ieq(w, "Awesome")) return "осом";
    if (ascii_ieq(w, "Perfect")) return "\u043f\u0435\u0440\u0444\u0435\u043a\u0442";
    if (ascii_ieq(w, "Fantastic")) return "фантастик";
    if (ascii_ieq(w, "Wonderful")) return "\u0432\u0430\u043d\u0434\u0435\u0440\u0444\u0443\u043b";
    if (ascii_ieq(w, "Excellent")) return "\u0435\u043a\u0441\u0435\u043b\u0435\u043d\u0442";
    if (ascii_ieq(w, "Server")) return "\u0441\u0435\u0440\u0432\u0435\u0440";
    if (ascii_ieq(w, "Client")) return "\u043a\u043b\u0456\u0454\u043d\u0442";
    if (ascii_ieq(w, "Database")) return "\u0434\u0430\u0442\u0430\u0431\u0435\u0439\u0437";
    if (ascii_ieq(w, "Network")) return "\u043d\u0435\u0442\u0432\u043e\u0440\u043a";
    if (ascii_ieq(w, "Protocol")) return "\u043f\u0440\u043e\u0442\u043e\u043a\u043e\u043b";
    if (ascii_ieq(w, "Interface")) return "\u0456\u043d\u0442\u0435\u0440\u0444\u0435\u0439\u0441";
    if (ascii_ieq(w, "Framework")) return "\u0444\u0440\u0435\u0439\u043c\u0432\u043e\u0440\u043a";
    if (ascii_ieq(w, "Library")) return "лайбрері";
    if (ascii_ieq(w, "Module")) return "\u043c\u043e\u0434\u0443\u043b\u044c";
    if (ascii_ieq(w, "Package")) return "пекідж";
    if (ascii_ieq(w, "Function")) return "\u0444\u0443\u043d\u043a\u0448\u043d";
    if (ascii_ieq(w, "Variable")) return "веріабл";
    if (ascii_ieq(w, "Class")) return "\u043a\u043b\u0430\u0441";
    if (ascii_ieq(w, "Object")) return "об'єкт";
    if (ascii_ieq(w, "Method")) return "\u043c\u0435\u0442\u043e\u0434";
    if (ascii_ieq(w, "Property")) return "\u043f\u0440\u043e\u043f\u0435\u0440\u0442\u0456";
    if (ascii_ieq(w, "Event")) return "\u0456\u0432\u0435\u043d\u0442";
    if (ascii_ieq(w, "Handler")) return "\u0445\u0435\u043d\u0434\u043b\u0435\u0440";
    if (ascii_ieq(w, "Callback")) return "\u043a\u043e\u043b\u0431\u0435\u043a";
    if (ascii_ieq(w, "Promise")) return "\u043f\u0440\u043e\u043c\u0438\u0441";
    if (ascii_ieq(w, "Async")) return "ейсінк";
    if (ascii_ieq(w, "Await")) return "\u0430\u0432\u0435\u0439\u0442";
    if (ascii_ieq(w, "Import")) return "\u0456\u043c\u043f\u043e\u0440\u0442";
    if (ascii_ieq(w, "Export")) return "\u0435\u043a\u0441\u043f\u043e\u0440\u0442";
    if (ascii_ieq(w, "Default")) return "\u0434\u0435\u0444\u043e\u043b\u0442";
    if (ascii_ieq(w, "Const")) return "\u043a\u043e\u043d\u0441\u0442";
    if (ascii_ieq(w, "Let")) return "\u043b\u0435\u0442";
    if (ascii_ieq(w, "Var")) return "\u0432\u0430\u0440";
    if (ascii_ieq(w, "If")) return "\u0456\u0444";
    if (ascii_ieq(w, "Else")) return "\u0435\u043b\u0441";
    if (ascii_ieq(w, "For")) return "\u0444\u043e\u0440";
    if (ascii_ieq(w, "While")) return "\u0432\u0430\u0439\u043b";
    if (ascii_ieq(w, "Return")) return "\u0440\u0438\u0442\u0435\u0440\u043d";
    if (ascii_ieq(w, "Try")) return "\u0442\u0440\u0430\u0439";
    if (ascii_ieq(w, "Catch")) return "\u043a\u0435\u0442\u0447";
    if (ascii_ieq(w, "Finally")) return "файналі";
    if (ascii_ieq(w, "Throw")) return "\u0442\u0440\u043e\u0443";
    if (ascii_ieq(w, "New")) return "\u043d\u044c\u044e";
    if (ascii_ieq(w, "This")) return "зіс";
    if (ascii_ieq(w, "Super")) return "\u0441\u0443\u043f\u0435\u0440";
    if (ascii_ieq(w, "Extends")) return "\u0435\u043a\u0441\u0442\u0435\u043d\u0434\u0437";
    if (ascii_ieq(w, "Implements")) return "\u0456\u043c\u043f\u043b\u0435\u043c\u0435\u043d\u0441";
    if (ascii_ieq(w, "Abstract")) return "\u0430\u0431\u0441\u0442\u0440\u0430\u043a\u0442";
    if (ascii_ieq(w, "Static")) return "\u0441\u0442\u0430\u0442\u0438\u043a";
    if (ascii_ieq(w, "Public")) return "\u043f\u0430\u0431\u043b\u0456\u043a";
    if (ascii_ieq(w, "Private")) return "\u043f\u0440\u0430\u0439\u0432\u0430\u0442";
    if (ascii_ieq(w, "Protected")) return "\u043f\u0440\u043e\u0442\u0435\u043a\u0442\u0435\u0434";
    if (ascii_ieq(w, "C++")) return "сі плюс плюс";
    if (ascii_ieq(w, "C#")) return "сі шарп";
    if (ascii_ieq(w, "PHP")) return "п х п";
    if (ascii_ieq(w, "VPN")) return "в п н";
    if (ascii_ieq(w, "IP")) return "і п";
    if (ascii_ieq(w, "DNS")) return "д н ес";
    if (ascii_ieq(w, "LAN")) return "лан";
    if (ascii_ieq(w, "WAN")) return "ван";
    if (ascii_ieq(w, "VSCode")) return "ві ес код";
    if (ascii_ieq(w, "Wi-Fi")) return "вай фай";
    if (ascii_ieq(w, "email")) return "імейл";
    if (ascii_ieq(w, "Emoji")) return "емодзі";
    if (ascii_ieq(w, "Google")) return "ґуґл";
    if (ascii_ieq(w, "YouTube")) return "ютуб";
    if (ascii_ieq(w, "Telegram")) return "телеграм";
    if (ascii_ieq(w, "Instagram")) return "інстаграм";
    if (ascii_ieq(w, "Facebook")) return "фейсбук";
    if (ascii_ieq(w, "Twitter")) return "твітер";
    if (ascii_ieq(w, "Wikipedia")) return "вікіпедія";
    if (ascii_ieq(w, "ChatGPT")) return "чат дж п т";
    if (ascii_ieq(w, "OpenAI")) return "опен ей ай";
    if (ascii_ieq(w, "LLM")) return "ел ел ем";
    if (ascii_ieq(w, "TTS")) return "ет те ес";
    if (ascii_ieq(w, "STT")) return "ес те те";
    if (ascii_ieq(w, "iPhone")) return "айфон";
    if (ascii_ieq(w, "iPad")) return "айпад";
    return nullptr;
    return nullptr;
}

// Таблиця винятків/поширених слів (нижній регістр, без ключів зі словника).
const std::unordered_map<std::string_view, std::string_view>& english_extra_table() {
    static const std::unordered_map<std::string_view, std::string_view> kExtra = {
        {"about", "абаут"},
        {"above", "абав"},
        {"access", "аксес"},
        {"account", "акаунт"},
        {"active", "актів"},
        {"activity", "актівіті"},
        {"address", "адрес"},
        {"admission", "едмішен"},
        {"advantage", "адвантідж"},
        {"adventure", "едвенчер"},
        {"adventures", "едвенчерз"},
        {"african", "афрікан"},
        {"again", "агейн"},
        {"against", "агейнст"},
        {"aged", "ейджід"},
        {"ago", "агоу"},
        {"agreement", "агрімент"},
        {"ahead", "ахед"},
        {"alive", "алайв"},
        {"all", "ол"},
        {"allow", "алау"},
        {"alloy", "алой"},
        {"almost", "олмост"},
        {"alphabet", "елфабет"},
        {"already", "олреді"},
        {"also", "олсоу"},
        {"alternative", "олтернатів"},
        {"although", "олзоу"},
        {"altogether", "олтугезер"},
        {"always", "олвейс"},
        {"amanda", "аманда"},
        {"amazon", "амазон"},
        {"american", "амерікан"},
        {"among", "аманг"},
        {"analogue", "аналог"},
        {"and", "енд"},
        {"anger", "енгер"},
        {"animal", "енімал"},
        {"animals", "енімалз"},
        {"another", "аназер"},
        {"answer", "ансер"},
        {"answered", "ансерд"},
        {"answers", "ансерз"},
        {"anthony", "ентоні"},
        {"antique", "антік"},
        {"any", "ені"},
        {"anyone", "еніван"},
        {"anything", "енісінг"},
        {"anywhere", "енівер"},
        {"apartment", "апартмент"},
        {"apple", "еппл"},
        {"application", "аплікейшен"},
        {"applications", "аплікейшенз"},
        {"applied", "аплайд"},
        {"applies", "аплайз"},
        {"apply", "аплай"},
        {"april", "ейпріл"},
        {"arabic", "арабік"},
        {"archive", "аркайв"},
        {"are", "ар"},
        {"area", "еріа"},
        {"areas", "еріаз"},
        {"aren't", "арент"},
        {"argue", "арг'ю"},
        {"argument", "арг'юмент"},
        {"arrange", "арейндж"},
        {"arrive", "арайв"},
        {"ashley", "ешлі"},
        {"asian", "ейжен"},
        {"attractive", "атрактів"},
        {"audi", "ауді"},
        {"aught", "от"},
        {"august", "огст"},
        {"autumn", "отум"},
        {"available", "авейлабл"},
        {"average", "еведж"},
        {"balloon", "балун"},
        {"balm", "бам"},
        {"bank", "банк"},
        {"barbara", "барбара"},
        {"baroque", "барок"},
        {"basic", "бейсік"},
        {"be", "бі"},
        {"bear", "бер"},
        {"beautiful", "б'ютіфул"},
        {"beauty", "б'юті"},
        {"because", "бікоз"},
        {"bed", "бед"},
        {"begin", "бігін"},
        {"belief", "біліф"},
        {"believe", "білів"},
        {"beloved", "білавд"},
        {"berlin", "берлін"},
        {"betty", "бетті"},
        {"bill", "біл"},
        {"billion", "біліон"},
        {"bled", "блед"},
        {"blessed", "блесід"},
        {"blockchain", "блокчейн"},
        {"blood", "блад"},
        {"blower", "блоуер"},
        {"blown", "блоун"},
        {"blue", "блу"},
        {"bmw", "бі ем дабл-ю"},
        {"body", "баді"},
        {"bought", "бот"},
        {"bowl", "боул"},
        {"bread", "бред"},
        {"break", "брейк"},
        {"breakfast", "брекфаст"},
        {"breath", "брес"},
        {"breathe", "бріз"},
        {"bringer", "брінгер"},
        {"british", "брітіш"},
        {"brother", "бразер"},
        {"brought", "брот"},
        {"browser", "браузер"},
        {"browsers", "браузерз"},
        {"build", "білд"},
        {"built", "білт"},
        {"bull", "бул"},
        {"buried", "берід"},
        {"bush", "буш"},
        {"business", "бізнес"},
        {"businesses", "бізнесіз"},
        {"busy", "бізі"},
        {"but", "бат"},
        {"button", "батн"},
        {"buttons", "батнз"},
        {"cadillac", "каділак"},
        {"calf", "каф"},
        {"calm", "кам"},
        {"can't", "кант"},
        {"canoe", "кену"},
        {"captain", "кептен"},
        {"capture", "кепчер"},
        {"captured", "кепчерд"},
        {"card", "кард"},
        {"carol", "керол"},
        {"carried", "керід"},
        {"casual", "кежуал"},
        {"catalogue", "каталог"},
        {"caught", "кот"},
        {"certain", "сертен"},
        {"chalk", "чок"},
        {"challenge", "чалендж"},
        {"change", "чейндж"},
        {"changed", "чейнджд"},
        {"changing", "чейнджінг"},
        {"channel", "ченел"},
        {"channels", "ченелз"},
        {"character", "карактер"},
        {"characters", "карактерз"},
        {"charles", "чарльз"},
        {"cheque", "чек"},
        {"chevrolet", "шевроле"},
        {"child", "чайлд"},
        {"children", "чилдрен"},
        {"chinese", "чайніз"},
        {"choose", "чуз"},
        {"classify", "класіфай"},
        {"clients", "клайентс"},
        {"climb", "клайм"},
        {"close", "клоуз"},
        {"closure", "клоужер"},
        {"cloud", "клауд"},
        {"clue", "клу"},
        {"coffee", "кофі"},
        {"college", "коледж"},
        {"color", "колор"},
        {"colour", "колор"},
        {"column", "колом"},
        {"comb", "коум"},
        {"come", "кам"},
        {"comment", "комен"},
        {"comments", "коменз"},
        {"communication", "ком'юнікейшен"},
        {"community", "ком'юніті"},
        {"company", "компані"},
        {"competitive", "компетітів"},
        {"computer", "комп'ютер"},
        {"computers", "комп'ютерз"},
        {"conclusion", "конклужен"},
        {"condition", "кондішен"},
        {"conditions", "кондішенз"},
        {"conservative", "консерватів"},
        {"contact", "контакт"},
        {"continue", "контін'ю"},
        {"continued", "контін'юд"},
        {"cookie", "кукі"},
        {"copied", "копід"},
        {"copy", "копі"},
        {"correct", "корект"},
        {"correction", "корекшен"},
        {"cottage", "котідж"},
        {"could", "куд"},
        {"couldn't", "кудент"},
        {"country", "кантрі"},
        {"coupe", "купе"},
        {"couple", "капл"},
        {"course", "корс"},
        {"cousin", "казін"},
        {"create", "кріейт"},
        {"created", "кріейтід"},
        {"creates", "кріейтс"},
        {"creating", "кріейтінг"},
        {"creation", "кріейшен"},
        {"creative", "кріейтів"},
        {"creator", "кріейтор"},
        {"creature", "крічер"},
        {"creatures", "крічерз"},
        {"cried", "крайд"},
        {"crooked", "крукід"},
        {"culture", "калчер"},
        {"cultures", "калчерз"},
        {"cure", "к'юр"},
        {"current", "каррент"},
        {"cursed", "керсід"},
        {"cushion", "кушн"},
        {"cut", "кат"},
        {"cute", "к'ют"},
        {"cyrillic", "сірілік"},
        {"damage", "дамедж"},
        {"danger", "дейнджер"},
        {"dangerous", "дейнджерес"},
        {"daniel", "деніел"},
        {"danish", "дейніш"},
        {"dashboard", "дашборд"},
        {"data", "дейта"},
        {"date", "дейт"},
        {"daughter", "дотер"},
        {"david", "дейвід"},
        {"day", "дей"},
        {"dead", "дед"},
        {"deadline", "дедлайн"},
        {"deadlines", "дедлайнз"},
        {"death", "дес"},
        {"deborah", "дебора"},
        {"debt", "дет"},
        {"december", "десембер"},
        {"decision", "десіжен"},
        {"decisions", "десіженз"},
        {"delete", "діліт"},
        {"deleted", "ділітед"},
        {"denied", "денайд"},
        {"denies", "денайз"},
        {"deny", "денай"},
        {"department", "діпартмент"},
        {"departure", "діпарчер"},
        {"depression", "депрешен"},
        {"derive", "дерайв"},
        {"design", "дизайн"},
        {"designer", "дизайнер"},
        {"designers", "дизайнерз"},
        {"designs", "дизайнз"},
        {"determine", "детермін"},
        {"developer", "девелопер"},
        {"developers", "девелоперз"},
        {"development", "девелопмент"},
        {"dialogue", "діалог"},
        {"didn't", "дідент"},
        {"die", "дай"},
        {"died", "дайд"},
        {"diet", "дайет"},
        {"difference", "діференс"},
        {"different", "діферент"},
        {"direct", "дайрект"},
        {"direction", "дайрекшен"},
        {"directions", "дайрекшена"},
        {"directly", "дайректлі"},
        {"director", "дайректор"},
        {"directory", "дайректорі"},
        {"discipline", "дисциплін"},
        {"discussion", "діскашен"},
        {"dive", "дайв"},
        {"division", "дівіжен"},
        {"do", "ду"},
        {"doctor", "доктор"},
        {"document", "док'юмент"},
        {"documents", "док'юментс"},
        {"dodge", "додж"},
        {"does", "даз"},
        {"doesn't", "дазент"},
        {"dogged", "догід"},
        {"don't", "донт"},
        {"donald", "дональд"},
        {"done", "дан"},
        {"donkey", "донкі"},
        {"door", "дор"},
        {"double", "дабл"},
        {"doubt", "даут"},
        {"dove", "дав"},
        {"download", "даунлоуд"},
        {"downloads", "даунлоудз"},
        {"drive", "драйв"},
        {"due", "д'ю"},
        {"dutch", "дач"},
        {"early", "ерлі"},
        {"earn", "ерн"},
        {"earth", "ерс"},
        {"edited", "едітід"},
        {"educate", "ед'юкейт"},
        {"education", "ед'юкейшен"},
        {"effective", "ефектів"},
        {"eight", "ейт"},
        {"either", "айзер"},
        {"element", "елемент"},
        {"elements", "елементс"},
        {"eleven", "елевен"},
        {"elizabeth", "елізабет"},
        {"elon", "ілон"},
        {"emily", "емілі"},
        {"encourage", "енкарідж"},
        {"encouraged", "енкаріджд"},
        {"energies", "енерджіз"},
        {"energy", "енерджі"},
        {"engine", "енджін"},
        {"engineer", "енджінір"},
        {"engineers", "енджінірз"},
        {"english", "інгліш"},
        {"enough", "енаф"},
        {"ensure", "еншур"},
        {"ensured", "еншурд"},
        {"environment", "енвайронмент"},
        {"epilogue", "епілог"},
        {"equipment", "еквіпмент"},
        {"especially", "еспешелі"},
        {"europe", "юроп"},
        {"european", "юропіан"},
        {"evening", "івнінг"},
        {"events", "івентс"},
        {"every", "еврі"},
        {"everybody", "еврібаді"},
        {"everyone", "евріван"},
        {"everything", "еврісінг"},
        {"everywhere", "еврівер"},
        {"examine", "егзамін"},
        {"exchange", "ексчейндж"},
        {"executive", "егзек'ютів"},
        {"expensive", "експенсів"},
        {"experience", "експіріенс"},
        {"experiment", "експерімент"},
        {"exposure", "експоужер"},
        {"expression", "експрешн"},
        {"eye", "ай"},
        {"eyes", "айз"},
        {"failure", "фейлюр"},
        {"false", "фолс"},
        {"families", "фаміліз"},
        {"family", "фамілі"},
        {"famous", "феймес"},
        {"fashion", "фешен"},
        {"fashionable", "фешенебл"},
        {"fastapi", "фастапі"},
        {"favorite", "фейворіт"},
        {"favourite", "фейворіт"},
        {"feather", "фезер"},
        {"feature", "фічер"},
        {"features", "фічерз"},
        {"february", "фебруарі"},
        {"fed", "фед"},
        {"feedback", "фідбек"},
        {"ferrari", "феррарі"},
        {"few", "ф'ю"},
        {"field", "філд"},
        {"file", "файл"},
        {"files", "файлз"},
        {"final", "файнал"},
        {"find", "файнд"},
        {"finger", "фінгер"},
        {"finnish", "фінніш"},
        {"five", "файв"},
        {"fled", "флед"},
        {"flood", "флад"},
        {"floor", "флор"},
        {"flour", "флауер"},
        {"flown", "флоун"},
        {"flute", "флут"},
        {"focus", "фоукас"},
        {"foe", "фоу"},
        {"folder", "фолдер"},
        {"folders", "фолдерз"},
        {"folk", "фоук"},
        {"ford", "форд"},
        {"forest", "форест"},
        {"forget", "форгет"},
        {"four", "фор"},
        {"freelance", "фріланс"},
        {"freelancer", "фрілансер"},
        {"french", "френч"},
        {"friday", "фрайді"},
        {"fried", "фрайд"},
        {"friend", "френд"},
        {"friendly", "френдлі"},
        {"friends", "френдз"},
        {"from", "фром"},
        {"front", "франт"},
        {"fuel", "ф'юел"},
        {"full", "фул"},
        {"functions", "фанкшнз"},
        {"future", "ф'ючер"},
        {"futures", "ф'ючерз"},
        {"gadget", "гаджет"},
        {"gadgets", "гаджетс"},
        {"game", "гейм"},
        {"games", "геймз"},
        {"gates", "гейтс"},
        {"gear", "гір"},
        {"generation", "дженерейшен"},
        {"generations", "дженерейшенз"},
        {"george", "джордж"},
        {"german", "джерман"},
        {"get", "гет"},
        {"gets", "гетс"},
        {"getting", "гетінг"},
        {"gift", "гіфт"},
        {"gifts", "гіфтс"},
        {"girl", "герл"},
        {"girls", "герлз"},
        {"give", "гів"},
        {"given", "гівен"},
        {"glove", "глав"},
        {"glue", "глу"},
        {"go", "гоу"},
        {"goes", "гоуз"},
        {"going", "гоуінг"},
        {"gone", "гон"},
        {"government", "гавернмент"},
        {"gpt", "дж п т"},
        {"greek", "грік"},
        {"group", "груп"},
        {"groups", "групз"},
        {"grown", "гроун"},
        {"guess", "гес"},
        {"guest", "гест"},
        {"guide", "гайд"},
        {"guideline", "гайдлайн"},
        {"guitar", "гітар"},
        {"guys", "гайз"},
        {"hadn't", "гедент"},
        {"half", "хаф"},
        {"halt", "холт"},
        {"happened", "хапенд"},
        {"hardware", "хардвер"},
        {"has", "гез"},
        {"hasn't", "гезент"},
        {"hatred", "хейтрід"},
        {"have", "гев"},
        {"haven't", "гевент"},
        {"he", "хі"},
        {"he'd", "хід"},
        {"he'll", "хіл"},
        {"he's", "хіз"},
        {"head", "гед"},
        {"headline", "хедлайн"},
        {"health", "гелс"},
        {"healthy", "гелсі"},
        {"heard", "херд"},
        {"heart", "харт"},
        {"heavy", "геві"},
        {"hebrew", "хібру"},
        {"help", "хелп"},
        {"here", "хір"},
        {"here's", "хірз"},
        {"heritage", "херітідж"},
        {"hero", "хіроу"},
        {"heroes", "хіроуз"},
        {"hindi", "хінді"},
        {"his", "гіз"},
        {"hive", "гайв"},
        {"honda", "хонда"},
        {"honey", "гані"},
        {"hotel", "хоутел"},
        {"hour", "ауер"},
        {"how", "хау"},
        {"however", "гауевер"},
        {"huge", "х'юдж"},
        {"human", "х'юман"},
        {"humans", "х'юманз"},
        {"hundred", "хандред"},
        {"hunger", "гангер"},
        {"hurried", "херід"},
        {"hyundai", "хюндай"},
        {"i'd", "айд"},
        {"i'll", "айл"},
        {"i'm", "айм"},
        {"i've", "айв"},
        {"idea", "айдіа"},
        {"ideas", "айдіаз"},
        {"identify", "ідентіфай"},
        {"identities", "ідентітіз"},
        {"identity", "ідентіті"},
        {"image", "ідж"},
        {"images", "іджіз"},
        {"imagination", "імаджінейшен"},
        {"imagine", "імаджін"},
        {"implement", "імплемент"},
        {"important", "імпортант"},
        {"impression", "імпрешн"},
        {"improvement", "імпрувмент"},
        {"include", "інклуд"},
        {"income", "інкам"},
        {"individual", "індівіджуал"},
        {"individuals", "індівіджуалз"},
        {"information", "інформейшен"},
        {"install", "інстол"},
        {"installer", "інстолер"},
        {"instead", "інстед"},
        {"instrument", "інструмент"},
        {"insurance", "іншуренс"},
        {"international", "інтернешенал"},
        {"internet", "інтернет"},
        {"interview", "інтерв'ю"},
        {"into", "інту"},
        {"introduce", "інтрад'юс"},
        {"is", "із"},
        {"island", "айленд"},
        {"islands", "айлендз"},
        {"isn't", "ізент"},
        {"issue", "іш'ю"},
        {"it'd", "ітід"},
        {"it'll", "ітл"},
        {"it's", "ітс"},
        {"italian", "італіан"},
        {"james", "джеймс"},
        {"january", "дженьюарі"},
        {"japanese", "джапеніз"},
        {"jeep", "джип"},
        {"jennifer", "дженніфер"},
        {"jessica", "джессіка"},
        {"jobs", "джобс"},
        {"john", "джон"},
        {"johnson", "джонсон"},
        {"joseph", "джозеф"},
        {"journal", "джорнал"},
        {"journey", "джерні"},
        {"july", "джулай"},
        {"june", "джун"},
        {"justice", "джастіс"},
        {"justify", "джастіфай"},
        {"karen", "карен"},
        {"kenneth", "кеннет"},
        {"key", "кі"},
        {"keyboard", "кіборд"},
        {"keys", "кіз"},
        {"kimberly", "кімберлі"},
        {"kindred", "кіндред"},
        {"knowledge", "нолідж"},
        {"known", "ноун"},
        {"korean", "кореан"},
        {"label", "лейбел"},
        {"lamborghini", "ламборгіні"},
        {"language", "ленгвідж"},
        {"languages", "ленгвіджіз"},
        {"laptop", "лептоп"},
        {"latin", "латін"},
        {"laugh", "лаф"},
        {"lazy", "лейзі"},
        {"lead", "лід"},
        {"leader", "лідер"},
        {"league", "ліг"},
        {"learn", "лерн"},
        {"learned", "лернід"},
        {"let's", "летс"},
        {"letter", "летер"},
        {"license", "лайсенс"},
        {"lie", "лай"},
        {"lied", "лайд"},
        {"limited", "лімітід"},
        {"linda", "лінда"},
        {"lisa", "ліза"},
        {"listen", "лісен"},
        {"listened", "лісенд"},
        {"live", "лів"},
        {"local", "лоукал"},
        {"login", "логін"},
        {"logout", "логаут"},
        {"london", "лондон"},
        {"longer", "лонгер"},
        {"lose", "луз"},
        {"love", "лав"},
        {"lovely", "лавлі"},
        {"lower", "лоуер"},
        {"machine", "машін"},
        {"magazine", "мегезін"},
        {"major", "мейджор"},
        {"malt", "молт"},
        {"manage", "менедж"},
        {"management", "менеджмент"},
        {"manager", "менеджер"},
        {"managers", "менеджерз"},
        {"many", "мені"},
        {"march", "марч"},
        {"margaret", "маргарет"},
        {"mark", "марк"},
        {"market", "маркет"},
        {"marketing", "маркетинг"},
        {"marriage", "маррідж"},
        {"married", "марід"},
        {"mary", "мері"},
        {"massive", "масів"},
        {"matthew", "метью"},
        {"may", "мей"},
        {"maybe", "мейбі"},
        {"mazda", "мазда"},
        {"me", "мі"},
        {"measure", "межер"},
        {"measured", "межерд"},
        {"medicine", "медісін"},
        {"meeting", "мітинг"},
        {"meetings", "мітингз"},
        {"melissa", "меліса"},
        {"member", "мембер"},
        {"members", "мемберз"},
        {"menu", "меню"},
        {"mercedes", "мерседес"},
        {"message", "меседж"},
        {"messages", "меседжіз"},
        {"methods", "месодз"},
        {"michael", "майкл"},
        {"michelle", "мішель"},
        {"microsoft", "майкрософт"},
        {"mild", "майлд"},
        {"million", "міліон"},
        {"minister", "міністер"},
        {"minute", "мініт"},
        {"minutes", "мінітс"},
        {"mission", "мішен"},
        {"missions", "мішенз"},
        {"modify", "модіфай"},
        {"modules", "модульз"},
        {"moment", "момент"},
        {"monday", "манді"},
        {"money", "мані"},
        {"monitor", "монітор"},
        {"monkey", "манкі"},
        {"monologue", "монолог"},
        {"month", "манс"},
        {"monument", "монумент"},
        {"morning", "морнінг"},
        {"mosque", "моск"},
        {"mother", "мазер"},
        {"mountain", "маунтен"},
        {"mouse", "маус"},
        {"move", "мув"},
        {"movement", "мувмент"},
        {"movie", "муві"},
        {"movies", "мувіз"},
        {"mown", "моун"},
        {"music", "м'юзік"},
        {"musical", "м'юзікал"},
        {"musk", "маск"},
        {"mustn't", "мастент"},
        {"naked", "нейкед"},
        {"nancy", "ненсі"},
        {"nation", "нейшен"},
        {"national", "нешенел"},
        {"native", "нейтів"},
        {"natural", "нечерал"},
        {"naturally", "нечералі"},
        {"nature", "нейчер"},
        {"natures", "нейчерз"},
        {"nearby", "нірбай"},
        {"nearest", "ніріст"},
        {"nearly", "нірлі"},
        {"negative", "негатів"},
        {"neither", "найзер"},
        {"netflix", "нетфлікс"},
        {"networks", "нетворкс"},
        {"news", "ньюс"},
        {"newspaper", "ньюспейпер"},
        {"night", "найт"},
        {"nine", "найн"},
        {"nissan", "ніссан"},
        {"nobody", "ноубаді"},
        {"none", "нан"},
        {"norwegian", "норвегіан"},
        {"not", "нот"},
        {"nothing", "натінг"},
        {"notice", "ноутіс"},
        {"notification", "ноутіфікейшен"},
        {"notifications", "ноутіфікейшенз"},
        {"notify", "ноутіфай"},
        {"november", "новембер"},
        {"now", "нау"},
        {"nowhere", "ноувер"},
        {"number", "намбер"},
        {"objective", "обджектів"},
        {"objects", "об'єктс"},
        {"occur", "акар"},
        {"occurred", "акард"},
        {"occurring", "акарінг"},
        {"occurs", "акарз"},
        {"ocean", "оушен"},
        {"october", "октоубер"},
        {"of", "ов"},
        {"office", "офіс"},
        {"officer", "офісер"},
        {"offline", "офлайн"},
        {"often", "офен"},
        {"once", "ванс"},
        {"one", "ван"},
        {"online", "онлайн"},
        {"only", "онлі"},
        {"onto", "онту"},
        {"opaque", "опейк"},
        {"open", "оупен"},
        {"opened", "оупенд"},
        {"opening", "оупенінг"},
        {"operation", "оперейшен"},
        {"operations", "оперейшенз"},
        {"opportunity", "опортуніті"},
        {"option", "опшен"},
        {"options", "опшенз"},
        {"or", "ор"},
        {"orange", "орандж"},
        {"order", "ордер"},
        {"organization", "організейшен"},
        {"other", "азер"},
        {"otherwise", "азервайз"},
        {"ought", "от"},
        {"our", "ауер"},
        {"overview", "оуверв'ю"},
        {"own", "оун"},
        {"owned", "оунд"},
        {"owner", "оунер"},
        {"owners", "оунерз"},
        {"owning", "оунінг"},
        {"page", "пейдж"},
        {"pages", "пейджіз"},
        {"palm", "пам"},
        {"paper", "пейпер"},
        {"paragraph", "параграф"},
        {"parent", "перент"},
        {"parents", "перентс"},
        {"particular", "партік'юлар"},
        {"particularly", "партік'юларлі"},
        {"passage", "пасідж"},
        {"passive", "пасів"},
        {"password", "пассворд"},
        {"passwords", "пассвордз"},
        {"paste", "пейст"},
        {"patient", "пейшент"},
        {"patients", "пейшентс"},
        {"patricia", "патріша"},
        {"paul", "пол"},
        {"payment", "пеймент"},
        {"pear", "пер"},
        {"people", "піпл"},
        {"percentage", "персентідж"},
        {"permission", "пермішен"},
        {"photo", "фото"},
        {"photos", "фотоуз"},
        {"picture", "пікчер"},
        {"pictures", "пікчерз"},
        {"pie", "пай"},
        {"plague", "плейг"},
        {"plan", "план"},
        {"plaque", "плак"},
        {"player", "плейер"},
        {"pleasure", "плежер"},
        {"plugin", "плагін"},
        {"podcast", "подкаст"},
        {"podcasts", "подкастс"},
        {"police", "поліс"},
        {"polish", "поліш"},
        {"poor", "пур"},
        {"popular", "поп'юлар"},
        {"population", "поп'юлейшен"},
        {"porsche", "порше"},
        {"position", "позішен"},
        {"positions", "позішенз"},
        {"positive", "позітів"},
        {"possible", "посібл"},
        {"possibly", "посіблі"},
        {"pour", "пор"},
        {"practice", "практис"},
        {"prepared", "преперд"},
        {"president", "презідент"},
        {"pressure", "прешер"},
        {"prestige", "престиж"},
        {"preview", "прев'ю"},
        {"price", "прайс"},
        {"print", "прінт"},
        {"printer", "прінтер"},
        {"privacy", "прайвасі"},
        {"problem", "проблем"},
        {"process", "процес"},
        {"processes", "процесез"},
        {"procession", "процешен"},
        {"produce", "прод'юс"},
        {"product", "продакт"},
        {"profession", "профешен"},
        {"professional", "профешенал"},
        {"profile", "проуфайл"},
        {"program", "програм"},
        {"programs", "програмз"},
        {"project", "проджект"},
        {"projects", "проджектс"},
        {"prove", "прув"},
        {"pudding", "пудінг"},
        {"pull", "пул"},
        {"pure", "п'юр"},
        {"purpose", "перпес"},
        {"push", "пуш"},
        {"put", "пут"},
        {"qualify", "кволіфай"},
        {"quality", "кволіті"},
        {"quarter", "квортер"},
        {"question", "квесчен"},
        {"questions", "квесченз"},
        {"queue", "к'ю"},
        {"quiet", "квайет"},
        {"quite", "квайт"},
        {"ragged", "раґед"},
        {"range", "рейндж"},
        {"rather", "разер"},
        {"read", "рід"},
        {"ready", "реді"},
        {"real", "ріал"},
        {"realistic", "ріалістік"},
        {"reality", "ріеліті"},
        {"realize", "ріалайз"},
        {"realized", "ріалайзд"},
        {"really", "ріалі"},
        {"receive", "рісів"},
        {"received", "рісівд"},
        {"receives", "рісівз"},
        {"recent", "рісент"},
        {"recently", "рісентлі"},
        {"red", "ред"},
        {"reduce", "ред'юс"},
        {"region", "ріджен"},
        {"regions", "рідженз"},
        {"regular", "регулар"},
        {"regularly", "регуларлі"},
        {"relation", "рілейшен"},
        {"relations", "рілейшенз"},
        {"relationship", "рілейшеншіп"},
        {"relationships", "рілейшеншіпс"},
        {"relative", "релатів"},
        {"relied", "релайд"},
        {"relies", "релайз"},
        {"rely", "релай"},
        {"remember", "ріменбер"},
        {"remembered", "ріменберд"},
        {"remembers", "ріменберз"},
        {"replace", "ріплейс"},
        {"replied", "ріплайд"},
        {"replies", "ріплайз"},
        {"reply", "ріплай"},
        {"report", "репорт"},
        {"request", "ріквест"},
        {"requests", "ріквестс"},
        {"require", "ріквайер"},
        {"required", "ріквайерд"},
        {"requirement", "ріквайермент"},
        {"requirements", "ріквайерментс"},
        {"requires", "ріквайерз"},
        {"research", "рісерч"},
        {"resource", "рісорс"},
        {"responsibility", "ріспонсібіліті"},
        {"result", "резалт"},
        {"reveal", "рівіл"},
        {"revealed", "рівілд"},
        {"review", "рев'ю"},
        {"revive", "ревайв"},
        {"richard", "річард"},
        {"robert", "роберт"},
        {"robot", "роубот"},
        {"rogue", "роуг"},
        {"rough", "раф"},
        {"router", "роутер"},
        {"routine", "рутін"},
        {"rude", "руд"},
        {"rugged", "раґед"},
        {"rule", "рул"},
        {"russian", "рашен"},
        {"sacred", "сейкред"},
        {"said", "сед"},
        {"salmon", "саман"},
        {"salt", "солт"},
        {"sandra", "сандра"},
        {"sarah", "сара"},
        {"satisfied", "сатісфайд"},
        {"satisfy", "сатісфай"},
        {"saturday", "сатерді"},
        {"save", "сейв"},
        {"saved", "сейвд"},
        {"says", "сез"},
        {"scanner", "сканер"},
        {"scene", "сін"},
        {"scenes", "сінз"},
        {"schedule", "скеджул"},
        {"school", "скул"},
        {"science", "сайенс"},
        {"scientific", "сайентіфік"},
        {"scientist", "сайентіст"},
        {"search", "серч"},
        {"second", "секонд"},
        {"secure", "сек'юр"},
        {"security", "сек'юріті"},
        {"select", "селект"},
        {"sensitive", "сенсітів"},
        {"sentence", "сентенс"},
        {"september", "септембер"},
        {"series", "сіріз"},
        {"serious", "сіріес"},
        {"seriously", "сіріесли"},
        {"servers", "серверз"},
        {"service", "сервіс"},
        {"services", "сервісіз"},
        {"session", "сешен"},
        {"sessions", "сешенз"},
        {"settings", "сеттінгз"},
        {"settlement", "сетлмент"},
        {"seven", "севен"},
        {"she", "ші"},
        {"she'd", "шід"},
        {"she'll", "шіл"},
        {"she's", "шіз"},
        {"shed", "шед"},
        {"shoe", "шу"},
        {"shoes", "шуз"},
        {"should", "шуд"},
        {"shoulder", "шоулдер"},
        {"shouldn't", "шудент"},
        {"shove", "шав"},
        {"shown", "шоун"},
        {"sign", "сайн"},
        {"signup", "сайнап"},
        {"simplify", "сімпліфай"},
        {"singer", "сінгер"},
        {"situation", "січуейшен"},
        {"situations", "січуейшенз"},
        {"six", "сікс"},
        {"sled", "след"},
        {"slow", "слоу"},
        {"slower", "слоуер"},
        {"smartphone", "смартфон"},
        {"smartphones", "смартфонз"},
        {"smith", "сміт"},
        {"snow", "сноу"},
        {"so", "соу"},
        {"social", "сошел"},
        {"society", "сосайеті"},
        {"software", "софтвер"},
        {"soldier", "соулджер"},
        {"soldiers", "соулджерз"},
        {"solemn", "солем"},
        {"solve", "солв"},
        {"some", "сам"},
        {"somebody", "самбаді"},
        {"someone", "самван"},
        {"something", "самсінг"},
        {"sometimes", "самтаймс"},
        {"somewhere", "самвер"},
        {"son", "сан"},
        {"song", "сонг"},
        {"songs", "сонгз"},
        {"soup", "суп"},
        {"sour", "сауер"},
        {"source", "сорс"},
        {"sown", "соун"},
        {"spanish", "спаніш"},
        {"specify", "спесіфай"},
        {"sphere", "сфір"},
        {"spotify", "спотіфай"},
        {"stalk", "сток"},
        {"startup", "стартап"},
        {"startups", "стартапс"},
        {"statement", "стейтмент"},
        {"steak", "стейк"},
        {"steve", "стів"},
        {"storage", "сторідж"},
        {"strange", "стрейндж"},
        {"streaming", "стрімінг"},
        {"strive", "страйв"},
        {"stronger", "стронгер"},
        {"structure", "стракчер"},
        {"structures", "стракчерз"},
        {"student", "студент"},
        {"students", "студентс"},
        {"studied", "стадід"},
        {"subaru", "субару"},
        {"subject", "сабджект"},
        {"subscribe", "сабскрайб"},
        {"subtle", "сатл"},
        {"success", "саксес"},
        {"successful", "саксесфул"},
        {"suddenly", "садденлі"},
        {"sugar", "шугар"},
        {"suggest", "саджест"},
        {"suggested", "саджестід"},
        {"suggestion", "саджестшен"},
        {"suggests", "саджестс"},
        {"sunday", "санді"},
        {"supplied", "саплайд"},
        {"supplies", "саплайз"},
        {"supply", "саплай"},
        {"support", "сапорт"},
        {"suppose", "сапоуз"},
        {"surely", "шурлі"},
        {"survive", "сервайв"},
        {"susan", "сюзан"},
        {"swedish", "свідіш"},
        {"talk", "ток"},
        {"target", "таргет"},
        {"taught", "тот"},
        {"teacher", "тічер"},
        {"team", "тім"},
        {"tear", "тір"},
        {"technical", "технікал"},
        {"technique", "текнік"},
        {"technology", "технолоджі"},
        {"television", "телевіжен"},
        {"ten", "тен"},
        {"terms", "термз"},
        {"tesla", "тесла"},
        {"thai", "тай"},
        {"than", "зен"},
        {"thank", "сенк"},
        {"that", "зет"},
        {"that's", "зетс"},
        {"the", "зе"},
        {"theater", "сіатер"},
        {"theatre", "сіатер"},
        {"them", "зем"},
        {"themselves", "земселвз"},
        {"then", "зен"},
        {"theoretical", "сіоретікал"},
        {"theories", "сіоріз"},
        {"theory", "сіорі"},
        {"there", "зер"},
        {"there's", "зерз"},
        {"therefore", "зерфор"},
        {"these", "зіз"},
        {"they", "зей"},
        {"they'd", "зейд"},
        {"they'll", "зейл"},
        {"they're", "зейр"},
        {"they've", "зейв"},
        {"thing", "сінг"},
        {"things", "сінгз"},
        {"think", "сінк"},
        {"thinking", "сінкінг"},
        {"thinks", "сінкс"},
        {"third", "серд"},
        {"thirdly", "сердлі"},
        {"thirteen", "сертін"},
        {"thirty", "серті"},
        {"thomas", "томас"},
        {"those", "зоуз"},
        {"though", "зоу"},
        {"thought", "сот"},
        {"thousand", "саузанд"},
        {"threat", "срет"},
        {"threats", "сретс"},
        {"three", "срі"},
        {"thrive", "срайв"},
        {"throat", "сроут"},
        {"through", "сру"},
        {"throughout", "сруаут"},
        {"thrown", "сроун"},
        {"thursday", "серзді"},
        {"thus", "зас"},
        {"tie", "тай"},
        {"tied", "тайд"},
        {"time", "тайм"},
        {"tissue", "тіш'ю"},
        {"to", "ту"},
        {"today", "тудей"},
        {"toe", "тоу"},
        {"together", "тугезер"},
        {"tomb", "тум"},
        {"tomorrow", "тумороу"},
        {"tomorrow's", "тумороуз"},
        {"ton", "тан"},
        {"tongue", "танг"},
        {"tonight", "тунайт"},
        {"touch", "тач"},
        {"tough", "таф"},
        {"tour", "тур"},
        {"toward", "туворд"},
        {"toyota", "тойота"},
        {"tradition", "традішен"},
        {"traditional", "традішенал"},
        {"treasure", "трежер"},
        {"treatment", "трітмент"},
        {"tried", "трайд"},
        {"trouble", "трабл"},
        {"true", "тру"},
        {"truth", "трус"},
        {"truthful", "трусфул"},
        {"tube", "т'юб"},
        {"tuesday", "тьюзді"},
        {"turkish", "тюркіш"},
        {"twelve", "твелв"},
        {"twenty", "твенті"},
        {"two", "ту"},
        {"ua", "уа"},
        {"ukraine", "юкрейн"},
        {"ukrainian", "юкрейніан"},
        {"uniform", "юніформ"},
        {"union", "юніон"},
        {"unique", "юнік"},
        {"unit", "юніт"},
        {"unite", "юнайт"},
        {"united", "юнайтід"},
        {"universe", "юніверс"},
        {"university", "юніверсіті"},
        {"unknown", "анноун"},
        {"update", "апдейт"},
        {"updates", "апдейтс"},
        {"upload", "аплоуд"},
        {"use", "юз"},
        {"used", "юзд"},
        {"useful", "юсфул"},
        {"useless", "юслес"},
        {"user", "юзер"},
        {"username", "юзернейм"},
        {"users", "юзерз"},
        {"usual", "южуал"},
        {"usually", "южуелі"},
        {"vague", "вейг"},
        {"valley", "велі"},
        {"valuable", "валюабл"},
        {"value", "валю"},
        {"values", "валюз"},
        {"variables", "веріаблз"},
        {"variety", "верайеті"},
        {"various", "веріес"},
        {"vary", "вері"},
        {"verify", "веріфай"},
        {"version", "вержен"},
        {"versions", "верженз"},
        {"very", "вері"},
        {"video", "відіо"},
        {"videos", "відіоз"},
        {"vietnamese", "в'єтнаміз"},
        {"view", "в'ю"},
        {"village", "віледж"},
        {"violence", "вайоленс"},
        {"violent", "вайолент"},
        {"vision", "віжен"},
        {"visited", "візітід"},
        {"visual", "віжуал"},
        {"vogue", "воуг"},
        {"volkswagen", "фольксваген"},
        {"volvo", "вольво"},
        {"walk", "вок"},
        {"wallet", "волет"},
        {"wander", "вондер"},
        {"want", "вонт"},
        {"wanted", "вонтід"},
        {"wants", "вонтс"},
        {"war", "вор"},
        {"ward", "ворд"},
        {"warm", "ворм"},
        {"warn", "ворн"},
        {"was", "воз"},
        {"wash", "вош"},
        {"wasn't", "возент"},
        {"wasp", "восп"},
        {"waste", "вейст"},
        {"watch", "воч"},
        {"water", "вотер"},
        {"we", "ві"},
        {"we'd", "від"},
        {"we'll", "віл"},
        {"we're", "вір"},
        {"we've", "вів"},
        {"wealth", "велс"},
        {"weapon", "вепен"},
        {"weapons", "вепенз"},
        {"wear", "вер"},
        {"weather", "везер"},
        {"website", "вебсайт"},
        {"websites", "вебсайтс"},
        {"wednesday", "вензді"},
        {"week", "вік"},
        {"weekend", "вікенд"},
        {"weekends", "вікендз"},
        {"weird", "вірд"},
        {"were", "вер"},
        {"weren't", "верент"},
        {"what", "вот"},
        {"what's", "вотс"},
        {"whatever", "вотевер"},
        {"when", "вен"},
        {"when's", "венз"},
        {"whenever", "веневр"},
        {"where", "вер"},
        {"where's", "верз"},
        {"wherever", "веревр"},
        {"whether", "везер"},
        {"who's", "хуз"},
        {"whoever", "хуевер"},
        {"whole", "хоул"},
        {"wholly", "хоулі"},
        {"whom", "хум"},
        {"whose", "хуз"},
        {"why", "вай"},
        {"wicked", "вікед"},
        {"widget", "віджет"},
        {"wild", "вайлд"},
        {"william", "вільям"},
        {"wind", "вінд"},
        {"window", "віндоу"},
        {"with", "віз"},
        {"within", "візін"},
        {"without", "візаут"},
        {"wolf", "вольф"},
        {"woman", "воман"},
        {"womb", "вум"},
        {"women", "вімен"},
        {"won", "ван"},
        {"won't", "вонт"},
        {"wonder", "вондер"},
        {"word", "ворд"},
        {"words", "вордз"},
        {"work", "ворк"},
        {"worried", "ворід"},
        {"worry", "ворі"},
        {"worse", "ворс"},
        {"worth", "ворс"},
        {"would", "вуд"},
        {"wouldn't", "вудент"},
        {"wretched", "речід"},
        {"write", "райт"},
        {"writer", "райтер"},
        {"written", "рітен"},
        {"wrong", "ронг"},
        {"wrote", "роут"},
        {"yeah", "єа"},
        {"year", "єр"},
        {"yearly", "єрлі"},
        {"years", "єрз"},
        {"yellow", "єлоу"},
        {"yesterday", "єстердей"},
        {"yolk", "йоук"},
        {"york", "йорк"},
        {"you", "ю"},
        {"you'd", "юд"},
        {"you'll", "юл"},
        {"you're", "йор"},
        {"you've", "юв"},
        {"young", "янг"},
        {"younger", "янгер"},
        {"your", "йор"},
        {"yours", "йорз"},
        {"yourself", "йорселф"},
        {"yourselves", "йорселвз"},
        {"youth", "юс"},
        {"zero", "зіроу"},
        {"zombie", "зумбі"},
        {"zuckerberg", "закерберг"},
    };
    return kExtra;
}

std::string voiced_suffix(std::string_view base) {
    if (base.empty()) return "д";
    if (base.ends_with("sh") || base.ends_with("ch") || base.ends_with("tch") ||
        base.ends_with("th") || base.ends_with("ph"))
        return "т";
    char c = base.back();
    if (c == 'p' || c == 'k' || c == 'f' || c == 'c' || c == 'x' || c == 's')
        return "т";
    return "д";
}

bool is_voiced_s_base(std::string_view w) {
    static constexpr std::string_view kWords[] = {
        "use", "close", "raise", "cause", "choose", "lose", "rose", "nose",
        "phase", "phrase", "wise", "advise", "revise", "surprise", "exercise",
        "please", "praise", "tease", "freeze", "seize", "house", "mouse",
    };
    for (auto x : kWords)
        if (w == x) return true;
    return false;
}

template <typename Existing>
std::string transliterate_english_word(std::string_view raw_word, Existing&& existing) {
    const auto& extra = english_extra_table();

    auto translate = [&](auto&& self, std::string_view raw, bool use_existing) -> std::string {
        std::string w = ascii_lower(raw);
        if (w.empty()) return {};
        if (use_existing) {
            if (const char* uk = existing(std::string_view(w))) return std::string(uk);
        }
        if (auto it = extra.find(std::string_view(w)); it != extra.end())
            return std::string(it->second);

        const size_t n = w.size();
        if (n == 1) {
            switch (w[0]) {
                case 'a': return "а";
                case 'e': return "е";
                case 'i': return "і";
                case 'o': return "о";
                case 'u': return "у";
                case 'y': return "і";
                case 'b': return "б";
                case 'c': return "к";
                case 'd': return "д";
                case 'f': return "ф";
                case 'g': return "г";
                case 'h': return "х";
                case 'j': return "дж";
                case 'k': return "к";
                case 'l': return "л";
                case 'm': return "м";
                case 'n': return "н";
                case 'p': return "п";
                case 'q': return "к";
                case 'r': return "р";
                case 's': return "с";
                case 't': return "т";
                case 'v': return "в";
                case 'w': return "в";
                case 'x': return "кс";
                case 'z': return "з";
                default: return std::string(1, w[0]);
            }
        }

        // --- -ed past suffix (safe subset) ---------------------------------
        if (n >= 4 && w.ends_with("ed") && !w.ends_with("eed")) {
            if (w.ends_with("ted") || w.ends_with("ded")) {
                return self(self, std::string_view(w).substr(0, n - 1), false) + "ід";
            }
            std::string_view stem_no_e = std::string_view(w).substr(0, n - 2);
            if (!stem_no_e.empty() && is_vowy(stem_no_e.back())) {
                return self(self, stem_no_e, true) + "д";
            }
            std::string_view base_e = std::string_view(w).substr(0, n - 1);
            bool known_base = extra.find(base_e) != extra.end() ||
                              existing(base_e) != nullptr;
            bool short_cvc = stem_no_e.size() >= 2 && stem_no_e.size() <= 4 &&
                             is_consonant(stem_no_e.back()) &&
                             is_vowy(stem_no_e[stem_no_e.size() - 2]);
            if (known_base || short_cvc) {
                std::string bt = self(self, base_e, true);
                std::string_view core = base_e;
                if (core.ends_with("e")) core.remove_suffix(1);
                std::string suf = (core.ends_with("s") && is_voiced_s_base(base_e))
                                      ? "д"
                                      : voiced_suffix(core);
                return bt + suf;
            }
            return self(self, stem_no_e, true) + voiced_suffix(stem_no_e);
        }

        std::vector<unsigned char> long_idx(n, 0);
        if (n >= 3 && w.back() == 'e' && !w.ends_with("gue") && !w.ends_with("que")) {
            if (w.ends_with("nge") && n >= 4 && w[n - 4] == 'a') {
                long_idx[n - 4] = 1;
            } else if (w[n - 2] == 'l' && n >= 4 && !is_vowy(w[n - 3]) &&
                       is_vowy(w[n - 4])) {
                long_idx[n - 4] = 1;
            } else if (!is_vowy(w[n - 2]) && is_vowy(w[n - 3])) {
                long_idx[n - 3] = 1;
            }
        }

        std::string out;
        out.reserve(n * 2);
        auto emit = [&out](std::string_view s) { out.append(s); };
        auto starts = [&](size_t pos, std::string_view lit) {
            return pos + lit.size() <= n && w.compare(pos, lit.size(), lit) == 0;
        };

        size_t i = 0;
        while (i < n) {
            char c = w[i];

            // --- multi-letter special endings/rules -------------------------
            if (starts(i, "eigh")) { emit("ей"); i += 4; continue; }
            if (starts(i, "aught")) { emit("от"); i += 5; continue; }
            if (starts(i, "ought")) { emit("от"); i += 5; continue; }
            if (starts(i, "augh")) { emit("аф"); i += 4; continue; }
            if (starts(i, "ough")) { emit("о"); i += 4; continue; }
            if (starts(i, "igh")) { emit("ай"); i += 3; continue; }
            if (starts(i, "tch")) { emit("ч"); i += 3; continue; }
            if (starts(i, "dge")) { emit("дж"); i += 3; continue; }
            if (starts(i, "ation")) { emit("ейшен"); i += 5; continue; }
            if (starts(i, "ition")) { emit("ішен"); i += 5; continue; }
            if (starts(i, "ution")) { emit("юшен"); i += 5; continue; }
            if (starts(i, "ction")) { emit("кшен"); i += 5; continue; }
            if (starts(i, "ssion")) { emit("шен"); i += 5; continue; }
            if (starts(i, "sion")) { emit("жен"); i += 4; continue; }
            if (starts(i, "tion")) { emit("шен"); i += 4; continue; }
            if (starts(i, "cial")) { emit("шел"); i += 4; continue; }
            if (starts(i, "tial")) { emit("шел"); i += 4; continue; }
            if (starts(i, "cious")) { emit("шес"); i += 5; continue; }
            if (starts(i, "tious")) { emit("шес"); i += 5; continue; }
            if (starts(i, "ture")) { emit("чер"); i += 4; continue; }
            if (starts(i, "sure")) { emit("жер"); i += 4; continue; }
            if (starts(i, "sch")) { emit("ск"); i += 3; continue; }
            if (starts(i, "sc") && i + 2 < n &&
                (w[i + 2] == 'e' || w[i + 2] == 'i' || w[i + 2] == 'y')) {
                emit("с"); i += 2; continue;
            }
            if (starts(i, "chr")) { emit("кр"); i += 3; continue; }
            if (starts(i, "chl")) { emit("кл"); i += 3; continue; }
            if (starts(i, "que") && i + 3 == n) { emit("к"); i += 3; continue; }
            if (starts(i, "gue") && i + 3 == n) { emit("г"); i += 3; continue; }
            if (starts(i, "nge") && i + 3 == n) { emit("ндж"); i += 3; continue; }
            if (starts(i, "kn") && i == 0) { emit("н"); i += 2; continue; }
            if (starts(i, "gn") && i == 0) { emit("н"); i += 2; continue; }
            if (starts(i, "wr") && i == 0) { emit("р"); i += 2; continue; }
            if (starts(i, "rh") && i == 0) { emit("р"); i += 2; continue; }
            if (starts(i, "wh")) { emit("в"); i += 2; continue; }
            if (starts(i, "ph")) { emit("ф"); i += 2; continue; }
            if (starts(i, "sh")) { emit("ш"); i += 2; continue; }
            if (starts(i, "ch")) { emit("ч"); i += 2; continue; }
            if (starts(i, "th")) { emit("т"); i += 2; continue; }
            if (starts(i, "qu")) { emit("кв"); i += 2; continue; }
            if (starts(i, "ck")) { emit("к"); i += 2; continue; }
            if (starts(i, "cc")) {
                emit((i + 2 < n && (w[i + 2] == 'e' || w[i + 2] == 'i' || w[i + 2] == 'y'))
                         ? "кс" : "к");
                i += 2; continue;
            }
            if (starts(i, "ng")) { emit("нг"); i += 2; continue; }
            if (starts(i, "nk")) { emit("нк"); i += 2; continue; }
            if (starts(i, "gh")) {
                if (i + 2 < n && is_vowy(w[i + 2])) emit("г");
                i += 2; continue;
            }
            if (starts(i, "mb") && i + 2 == n) { emit("м"); i += 2; continue; }
            if (starts(i, "mn") && i + 2 == n) { emit("м"); i += 2; continue; }

            // ind/ild long i (find, kind, mind, child, wild, mild)
            if (c == 'i' && (starts(i, "ind") || starts(i, "ild")) &&
                (i + 3 == n || !is_vowy(w[i + 3]))) {
                emit(w[i + 1] == 'n' ? "айнд" : "айлд");
                i += 3; continue;
            }

            // a special (before l + consonant/end)
            if (c == 'a') {
                if (starts(i, "alk")) { emit("ок"); i += 3; continue; }
                if (starts(i, "alf") && (i + 3 == n || !is_vowy(w[i + 3]))) {
                    emit("аф"); i += 3; continue;
                }
                if (starts(i, "als") && (i + 3 == n || !is_vowy(w[i + 3]))) {
                    emit("олс"); i += 3; continue;
                }
                if (starts(i, "alt") && (i + 3 == n || !is_vowy(w[i + 3]))) {
                    emit("олт"); i += 3; continue;
                }
                if (starts(i, "all") && (i + 3 == n || !is_vowy(w[i + 3]))) {
                    emit("ол"); i += 3; continue;
                }
                if (starts(i, "alw")) { emit("олв"); i += 3; continue; }
            }

            if (is_vowy(c)) {
                if (c == 'o' && starts(i, "ous") && i + 3 == n) {
                    emit("ес"); i += 3; continue;
                }
                if (c == 'e' && i == n - 1 && n >= 3) {
                    i += 1; continue;
                }
                if (c == 'i' && starts(i, "ire")) {
                    if (i + 3 == n) {
                        emit("айер"); i += 3; continue;
                    }
                    if (!is_vowy(w[i + 3])) {
                        emit("айре"); i += 3; continue;
                    }
                }
                if (c == 'o' && starts(i, "ore") &&
                    (i + 3 == n || !is_vowy(w[i + 3]))) {
                    emit("ор"); i += 3; continue;
                }
                if (c == 'a' && starts(i, "are") &&
                    (i + 3 == n || !is_vowy(w[i + 3]))) {
                    emit("ер"); i += 3; continue;
                }
                if (c == 'o' && starts(i, "oar")) { emit("ор"); i += 3; continue; }
                if (c == 'a' && starts(i, "air")) { emit("ер"); i += 3; continue; }
                if (c == 'e' && starts(i, "ear")) {
                    char after = (i + 3 < n) ? w[i + 3] : '\0';
                    emit((after && !is_vowy(after)) ? "ер" : "ір");
                    i += 3; continue;
                }
                if (c == 'e' && starts(i, "eer")) { emit("ір"); i += 3; continue; }
                if (c == 'o' && starts(i, "oor")) { emit("ор"); i += 3; continue; }
                if (starts(i, "our")) { emit("ор"); i += 3; continue; }
                if (c == 'e' && starts(i, "eath")) { emit("ес"); i += 4; continue; }
                if (c == 'e' && starts(i, "ealth")) { emit("елс"); i += 5; continue; }
                if (c == 'a' && starts(i, "ar")) { emit("ар"); i += 2; continue; }
                if (c == 'o' && starts(i, "or")) { emit("ор"); i += 2; continue; }
                if (c == 'e' && starts(i, "er")) { emit("ер"); i += 2; continue; }
                if (c == 'i' && starts(i, "ir")) { emit("ер"); i += 2; continue; }
                if (c == 'u' && starts(i, "ur")) { emit("ер"); i += 2; continue; }
                if (c == 'e' && starts(i, "ee")) { emit("і"); i += 2; continue; }
                if (c == 'e' && starts(i, "ea")) { emit("і"); i += 2; continue; }
                if (c == 'i' && starts(i, "ie")) { emit("і"); i += 2; continue; }
                if (c == 'o' && starts(i, "oo")) { emit("у"); i += 2; continue; }
                if (c == 'o' && starts(i, "ou")) { emit("ау"); i += 2; continue; }
                if (c == 'o' && starts(i, "oa")) { emit("оу"); i += 2; continue; }
                if (c == 'o' && (starts(i, "oi") || starts(i, "oy"))) {
                    emit("ой"); i += 2; continue;
                }
                if (c == 'a' && (starts(i, "au") || starts(i, "aw"))) {
                    emit("о"); i += 2; continue;
                }
                if (c == 'a' && (starts(i, "ai") || starts(i, "ay"))) {
                    emit("ей"); i += 2; continue;
                }
                if (c == 'e' && starts(i, "ey")) {
                    emit((i + 2 == n && vowel_groups(w) >= 2) ? "і" : "ей");
                    i += 2; continue;
                }
                if (c == 'e' && starts(i, "ei")) { emit("ей"); i += 2; continue; }
                if (c == 'e' && (starts(i, "eu") || starts(i, "ew"))) {
                    if (starts(i, "ew")) {
                        char after = (i + 2 < n) ? w[i + 2] : '\0';
                        if (after && is_vowy(after)) emit("у");
                        else if (i > 0 && (w[i - 1] == 'r' || w[i - 1] == 'l')) emit("у");
                        else emit("ю");
                    } else {
                        emit("ю");
                    }
                    i += 2; continue;
                }
                if (c == 'u' && starts(i, "ue")) {
                    char prev = (i > 0) ? w[i - 1] : '\0';
                    emit((prev == 'r' || prev == 'l') ? "у" : "ю");
                    i += 2; continue;
                }
                if (c == 'o' && starts(i, "oe")) { emit("оу"); i += 2; continue; }
                if (c == 'u' && starts(i, "ui")) { emit("у"); i += 2; continue; }
                if (c == 'o' && starts(i, "ow")) {
                    char nxt = (i + 2 < n) ? w[i + 2] : '\0';
                    if (nxt == 'n' || nxt == 's') emit("ау");
                    else if (nxt == 'e') emit("ау");
                    else emit("оу");
                    i += 2; continue;
                }

                if (c == 'y') {
                    if (i == 0) {
                        char nx = (i + 1 < n) ? w[i + 1] : '\0';
                        if (nx == 'a') { emit("я"); i += 2; continue; }
                        if (nx == 'e') { emit("є"); i += 2; continue; }
                        if (nx == 'i') { emit("ї"); i += 2; continue; }
                        if (nx == 'o') { emit("йо"); i += 2; continue; }
                        if (nx == 'u') { emit("ю"); i += 2; continue; }
                        if (is_vowy(nx)) { emit("й"); i += 1; continue; }
                        emit("і"); i += 1; continue;
                    }
                    if (i + 1 < n && is_vowy(w[i + 1])) {
                        emit("й"); i += 1; continue;
                    }
                    if (i == n - 1) {
                        if (n >= 2 && w[n - 2] == 'f') emit("ай");
                        else emit(vowel_groups(w) <= 1 ? "ай" : "і");
                        i += 1; continue;
                    }
                    if (long_idx[i]) { emit("ай"); i += 1; continue; }
                    emit("і"); i += 1; continue;
                }

                if (long_idx[i]) {
                    if (c == 'a') emit("ей");
                    else if (c == 'e') emit("і");
                    else if (c == 'i') emit("ай");
                    else if (c == 'o') emit("оу");
                    else if (c == 'u') {
                        char prev = (i > 0) ? w[i - 1] : '\0';
                        emit((prev == 'r' || prev == 'l' || prev == 'j') ? "у" : "ю");
                    } else emit("і");
                    i += 1; continue;
                }

                if (c == 'u' && i == n - 1 && i > 0) {
                    emit((w[i - 1] == 'r' || w[i - 1] == 'l') ? "у" : "ю");
                    i += 1; continue;
                }
                if (c == 'a') emit("а");
                else if (c == 'e') emit("е");
                else if (c == 'i') emit("і");
                else if (c == 'o') emit("о");
                else if (c == 'u') emit("а");
                else emit("і");
                i += 1; continue;
            }

            // --- consonants -------------------------------------------------
            if (c == 'w') {
                if (starts(i, "wa") && i + 2 < n &&
                    (w[i + 2] == 'n' || w[i + 2] == 't' ||
                     w[i + 2] == 's' || w[i + 2] == 'l')) {
                    emit("во"); i += 2; continue;
                }
                emit("в"); i += 1; continue;
            }
            if (c == 's') {
                char nxt = (i + 1 < n) ? w[i + 1] : '\0';
                if (nxt == 's') { emit("с"); i += 2; continue; }
                if (last_uk_vowel(out) && is_vowy(nxt) && nxt != 'y') {
                    emit("з"); i += 1; continue;
                }
                emit("с"); i += 1; continue;
            }
            if (c == 'c') {
                char nx = (i + 1 < n) ? w[i + 1] : '\0';
                emit((nx == 'e' || nx == 'i' || nx == 'y') ? "с" : "к");
                i += 1; continue;
            }
            if (c == 'g') {
                char nx = (i + 1 < n) ? w[i + 1] : '\0';
                if (nx == 'g') { emit("г"); i += 2; continue; }
                emit((nx == 'e' || nx == 'i' || nx == 'y') ? "дж" : "г");
                i += 1; continue;
            }
            if (c == 'h') { emit("х"); i += 1; continue; }
            if (c == 'j') { emit("дж"); i += 1; continue; }
            if (c == 'q') { emit("к"); i += 1; continue; }
            if (c == 'x') { emit("кс"); i += 1; continue; }
            if (c == 'b' || c == 'd' || c == 'f' || c == 'k' || c == 'l' ||
                c == 'm' || c == 'n' || c == 'p' || c == 'r' || c == 't' ||
                c == 'v' || c == 'z') {
                if (i + 1 < n && w[i + 1] == c) i += 1;
                switch (c) {
                    case 'b': emit("б"); break;
                    case 'd': emit("д"); break;
                    case 'f': emit("ф"); break;
                    case 'k': emit("к"); break;
                    case 'l': emit("л"); break;
                    case 'm': emit("м"); break;
                    case 'n': emit("н"); break;
                    case 'p': emit("п"); break;
                    case 'r': emit("р"); break;
                    case 't': emit("т"); break;
                    case 'v': emit("в"); break;
                    case 'z': emit("з"); break;
                }
                i += 1; continue;
            }
            out.push_back(c);
            i += 1;
        }
        return out;
    };

    return translate(translate, raw_word, true);
}

}  // namespace

std::string transliterate_english_text(std::string_view text) {
    static const std::string_view letter_names[26] = {
        "а", "б", "ц", "д", "е", "еф", "ґ", "га", "і", "й", "ка", "ель", "ем",
        "ен", "о", "пе", "кю", "ер", "ес", "те", "у", "в", "дубль-в", "ікс",
        "ігрек", "зет"
    };

    auto spell_acronym = [&](std::string_view acronym) {
        std::string r;
        for (size_t k = 0; k < acronym.size(); ++k) {
            if (k) r.push_back(' ');
            r.append(letter_names[acronym[k] - 'A']);
        }
        return r;
    };

    auto translate_letter_run = [&](std::string_view run) -> std::string {
        if (const char* uk = english_dictionary_uk(run)) return std::string(uk);
        bool caps = !run.empty() && run.size() <= 6;
        for (char ch : run) {
            if (ch < 'A' || ch > 'Z') { caps = false; break; }
        }
        if (caps) return spell_acronym(run);
        return transliterate_english_word(run, english_dictionary_uk);
    };

    auto translate_token = [&](std::string_view word) -> std::string {
        std::string out;
        size_t k = 0;
        while (k < word.size()) {
            if (ascii_alpha(word[k])) {
                size_t start = k;
                while (k < word.size() && ascii_alpha(word[k])) ++k;
                out += translate_letter_run(word.substr(start, k - start));
            } else {
                out.push_back(word[k]);
                ++k;
            }
        }
        return out;
    };

    std::string result;
    result.reserve(text.size());
    size_t i = 0;
    const size_t n = text.size();
    while (i < n) {
        char c = text[i];
        if (!ascii_alpha(c) && !ascii_digit(c)) {
            result.push_back(c);
            ++i;
            continue;
        }

        size_t j = i;
        while (j < n) {
            char d = text[j];
            if (ascii_alpha(d) || ascii_digit(d) || d == '#' || d == '+' ||
                d == '/' || d == '-') {
                ++j;
                continue;
            }
            if (d == '\'' && j > i && j + 1 < n &&
                ascii_alpha(text[j - 1]) && ascii_alpha(text[j + 1])) {
                ++j;
                continue;
            }
            break;
        }
        std::string_view word = text.substr(i, j - i);
        bool has_digit = false;
        for (char ch : word) {
            if (ascii_digit(ch)) { has_digit = true; break; }
        }
        if (has_digit) {
            result.append(word);
            i = j;
            continue;
        }
        if (const char* uk = english_dictionary_uk(word)) {
            result += uk;
            i = j;
            continue;
        }
        size_t core_len = word.size();
        while (core_len > 0) {
            char d = word[core_len - 1];
            if (d == '#' || d == '+' || d == '/' || d == '-') --core_len;
            else break;
        }
        if (core_len > 0 && core_len < word.size()) {
            if (const char* uk = english_dictionary_uk(word.substr(0, core_len))) {
                result += uk;
                result.append(word.substr(core_len));
                i = j;
                continue;
            }
        }
        bool all_caps = core_len > 0 && core_len <= 6;
        for (size_t k = 0; all_caps && k < core_len; ++k) {
            if (word[k] < 'A' || word[k] > 'Z') all_caps = false;
        }
        if (all_caps) {
            result += spell_acronym(word.substr(0, core_len));
            result.append(word.substr(core_len));
            i = j;
            continue;
        }
        std::string lower = ascii_lower(word);
        const auto& extra = english_extra_table();
        if (auto it = extra.find(std::string_view(lower)); it != extra.end()) {
            result.append(it->second);
            i = j;
            continue;
        }
        result += translate_token(word);
        i = j;
    }
    return result;
}

}  // namespace holos
