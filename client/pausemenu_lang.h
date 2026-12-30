// pausemenu_lang.h: the pause menu entries' words in the game's language (pausemenu_rows.h), no game needed.
//
// GET_CURRENT_LANGUAGE answers the hash (one-at-a-time, lowercased, as every name of the game) of a locale name such as
// "es-MX" (seen in the game, 2026-12-23: 0xA39448F0) or, with none, "en". The names below are the ones the game's own
// package lists, and the bare languages. A language that is not here is English.
#pragma once
#include <cctype>
#include <cstdint>
#include <string_view>

namespace pausemenu_lang {

struct Words {
    const char* language;     // the locale names that take it start with this
    const char* disconnect;   // the entry, and its page's title
    const char* leaveYes;     // the entry that does it
    const char* quit;
    const char* quitYes;
    const char* quitUnsaved;  // instead of quitYes in the story, where the game may have unsaved progress
};

// UTF-8. The first is the one for any other language.
inline constexpr Words kWords[] = {
    {"en", "Disconnect", "Yes, leave the server", "Quit Game", "Yes, close the game",
     "Yes, close the game (unsaved progress is lost)"},
    {"es", "Desconectarse", "Sí, salir del servidor", "Salir del juego", "Sí, cerrar el juego",
     "Sí, cerrar el juego (se pierde lo no guardado)"},
    {"pt-br", "Desconectar", "Sim, sair do servidor", "Sair do jogo", "Sim, fechar o jogo",
     "Sim, fechar o jogo (o que não foi salvo será perdido)"},
    {"pt", "Desligar", "Sim, sair do servidor", "Sair do jogo", "Sim, fechar o jogo",
     "Sim, fechar o jogo (o que não foi guardado perde-se)"},
    {"fr", "Se déconnecter", "Oui, quitter le serveur", "Quitter le jeu", "Oui, fermer le jeu",
     "Oui, fermer le jeu (la progression non sauvegardée sera perdue)"},
    {"de", "Verbindung trennen", "Ja, Server verlassen", "Spiel beenden", "Ja, Spiel schließen",
     "Ja, Spiel schließen (nicht Gespeichertes geht verloren)"},
    {"it", "Disconnetti", "Sì, esci dal server", "Esci dal gioco", "Sì, chiudi il gioco",
     "Sì, chiudi il gioco (i progressi non salvati andranno persi)"},
    {"pl", "Rozłącz", "Tak, opuść serwer", "Wyjdź z gry", "Tak, zamknij grę",
     "Tak, zamknij grę (niezapisane postępy przepadną)"},
    {"ru", "Отключиться", "Да, покинуть сервер", "Выйти из игры", "Да, закрыть игру",
     "Да, закрыть игру (несохранённый прогресс будет потерян)"},
    {"ko", "연결 끊기", "예, 서버에서 나갑니다", "게임 종료", "예, 게임을 종료합니다",
     "예, 게임을 종료합니다 (저장하지 않은 진행 상황은 사라집니다)"},
    {"ja", "切断", "はい、サーバーから退出します", "ゲームを終了", "はい、ゲームを終了します",
     "はい、ゲームを終了します(未保存の進行状況は失われます)"},
    {"zh-hans", "断开连接", "是,离开服务器", "退出游戏", "是,关闭游戏", "是,关闭游戏(未保存的进度将会丢失)"},
    {"zh", "中斷連線", "是,離開伺服器", "退出遊戲", "是,關閉遊戲", "是,關閉遊戲(未儲存的進度將會遺失)"},
};

inline constexpr std::string_view kLocales[] = {
    "en", "en-US", "en-GB", "en-AU", "en-CA", "en-NZ", "en-IE", "en-HK", "en-SG", "en-IN", "en-SA", "en-ZA", "en-AE",
    "en-IL", "en-CZ", "en-HU", "en-SK", "en-GR", "fr", "fr-FR", "fr-CA", "fr-BE", "fr-CH", "de", "de-DE", "de-AT",
    "de-CH", "it", "it-IT", "it-CH", "ko", "ko-KR", "ja", "ja-JP", "pl", "pl-PL", "pt", "pt-PT", "pt-BR", "ru", "ru-RU",
    "es", "es-419", "es-MX", "es-ES", "es-US", "es-AR", "es-CL", "es-CO", "es-PE", "es-VE", "es-UY", "es-EC", "es-BO",
    "es-PY", "es-CR", "es-PA", "es-GT", "es-HN", "es-NI", "es-SV", "es-DO", "es-PR", "zh", "zh-HK", "zh-TW", "zh-SG",
    "zh-CN", "zh-Hans", "zh-Hant", "zh-MO"};

inline uint32_t hash(std::string_view name) {
    uint32_t h = 0;
    for (char c : name) {
        h += static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(c)));
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}

// The locale name behind GET_CURRENT_LANGUAGE's answer; empty when it is not one we know.
inline std::string_view localeOf(uint32_t language) {
    for (std::string_view l : kLocales)
        if (hash(l) == language) return l;
    return {};
}

inline bool startsWith(std::string_view text, std::string_view with) {
    if (text.size() < with.size()) return false;
    for (size_t i = 0; i < with.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(text[i])) != with[i]) return false;
    return text.size() == with.size() || text[with.size()] == '-';
}

inline const Words& wordsFor(std::string_view locale) {
    // Mainland China and Singapore write simplified Chinese under a name that does not say so.
    if (startsWith(locale, "zh-cn") || startsWith(locale, "zh-sg")) locale = "zh-hans";
    for (const Words& w : kWords)
        if (startsWith(locale, w.language)) return w;
    return kWords[0];
}

}  // namespace pausemenu_lang
