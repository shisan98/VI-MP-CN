// pausemenu_lang.h without the game: which words each language of the game gets.
#include "pausemenu_lang.h"

#include <cstdio>
#include <string>

namespace {
int g_fail = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}
}  // namespace

int main() {
    using namespace pausemenu_lang;
    const auto lang = [](std::string_view l) { return std::string(wordsFor(l).language); };
    check(localeOf(0xA39448F0u) == "es-MX", "what the game answered in Mexican Spanish");
    check(localeOf(0x08659ED8u) == "en", "the game's own default");
    check(localeOf(0).empty() && lang(localeOf(0)) == "en", "an unknown language is English");
    check(lang("es-MX") == "es" && lang("es-CL") == "es" && lang("es") == "es", "every Spanish");
    check(lang("pt-BR") == "pt-br" && lang("pt-PT") == "pt" && lang("pt") == "pt", "the two Portuguese");
    check(lang("zh-TW") == "zh" && lang("zh-HK") == "zh" && lang("zh-CN") == "zh-hans" && lang("zh-Hans") == "zh-hans",
          "the two Chinese");
    check(lang("fr-CA") == "fr" && lang("de-AT") == "de" && lang("est") == "en" && lang("e") == "en", "by whole subtags");
    bool all = true, unique = true;
    for (const Words& w : kWords)
        for (const char* s : {w.disconnect, w.leaveYes, w.quit, w.quitYes, w.quitUnsaved}) all = all && s && *s;
    for (std::string_view a : kLocales)
        for (std::string_view b : kLocales) unique = unique && (a == b || hash(a) != hash(b));
    check(all, "no language lacks a word");
    check(unique, "no two locales share a hash");
    if (g_fail) std::printf("%d failed\n", g_fail);
    else std::printf("all passed\n");
    return g_fail ? 1 : 0;
}
