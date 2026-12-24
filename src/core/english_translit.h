#pragma once
#include <string>
#include <string_view>

namespace holos {

// Транслітерація англійських слів/абревіатур до української практичної
// транскрипції. Відомий словник має пріоритет; невідомі all-caps абревіатури
// до 6 літер спеллюються; решта чисто латинських слів транслітерується
// правилами + таблицею поширених винятків. Токени з цифрами лишаються як є.
std::string transliterate_english_text(std::string_view text);

}  // namespace holos
