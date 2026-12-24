// Standalone Release-active unit tests for 6-language UI catalogues and glossary alignment (3DS-55b / I18N-14).

#include "frontend/ui/ui_lang.h"
#include "frontend/ui/ui_lang_de.h"
#include "frontend/ui/ui_lang_es.h"
#include "frontend/ui/ui_lang_fr.h"
#include "frontend/ui/ui_lang_it.h"
#include "frontend/ui/ui_lang_ja.h"
#include "frontend/ui/ui_text.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

static std::vector<std::string> extract_printf_specs(const char *s) {
    std::vector<std::string> specs;
    for (size_t i = 0; s[i] != '\0'; ++i) {
        if (s[i] != '%') continue;
        if (s[i + 1] == '%') {
            specs.emplace_back("%%");
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (s[j] && (s[j] == '-' || s[j] == '+' || s[j] == '.' || (s[j] >= '0' && s[j] <= '9'))) ++j;
        if (s[j] == 'd' || s[j] == 's' || s[j] == 'f' || s[j] == 'u' || s[j] == 'x' || s[j] == 'X') {
            specs.emplace_back(s + i, j - i + 1);
            i = j;
        }
    }
    return specs;
}

static bool contains_ci(const std::string &haystack, const std::string &needle) {
    if (needle.empty() || needle.size() > haystack.size()) return false;
    auto low = [](unsigned char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : char(c); };
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (low(static_cast<unsigned char>(haystack[i + j])) != low(static_cast<unsigned char>(needle[j]))) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

static void test_catalogue_order_parity_and_glossary() {
    const size_t n_fr = std::size(ntr::kUiFrench);
    const size_t n_it = std::size(ntr::kUiItalian);
    const size_t n_ja = std::size(ntr::kUiJapanese);
    const size_t n_es = std::size(ntr::kUiSpanish);
    const size_t n_de = std::size(ntr::kUiGerman);
    CHECK(n_fr > 400);
    CHECK(n_fr == n_it);
    CHECK(n_fr == n_ja);
    CHECK(n_fr == n_es);
    CHECK(n_fr == n_de);

    for (size_t i = 0; i < n_fr; ++i) {
        const char *en_fr = ntr::kUiFrench[i].en;
        const char *en_it = ntr::kUiItalian[i].en;
        const char *en_ja = ntr::kUiJapanese[i].en;
        const char *en_es = ntr::kUiSpanish[i].en;
        const char *en_de = ntr::kUiGerman[i].en;
        CHECK(en_fr != nullptr && en_fr[0] != '\0');
        CHECK(std::strcmp(en_fr, en_it) == 0);
        CHECK(std::strcmp(en_fr, en_ja) == 0);
        CHECK(std::strcmp(en_fr, en_es) == 0);
        CHECK(std::strcmp(en_fr, en_de) == 0);

        const char *tr_fr = ntr::kUiFrench[i].tr;
        const char *tr_it = ntr::kUiItalian[i].tr;
        const char *tr_ja = ntr::kUiJapanese[i].tr;
        const char *tr_es = ntr::kUiSpanish[i].tr;
        const char *tr_de = ntr::kUiGerman[i].tr;
        CHECK(tr_fr != nullptr && tr_fr[0] != '\0');
        CHECK(tr_it != nullptr && tr_it[0] != '\0');
        CHECK(tr_ja != nullptr && tr_ja[0] != '\0');
        CHECK(tr_es != nullptr && tr_es[0] != '\0');
        CHECK(tr_de != nullptr && tr_de[0] != '\0');

        // Strict ascending raw UTF-8 byte order required by ui_lang.cpp binary search.
        if (i > 0) {
            CHECK(std::strcmp(ntr::kUiFrench[i - 1].en, en_fr) < 0);
        }

        // Strict printf format-specifier parity across all six languages.
        const auto en_specs = extract_printf_specs(en_fr);
        CHECK(extract_printf_specs(tr_fr) == en_specs);
        CHECK(extract_printf_specs(tr_it) == en_specs);
        CHECK(extract_printf_specs(tr_ja) == en_specs);
        CHECK(extract_printf_specs(tr_es) == en_specs);
        CHECK(extract_printf_specs(tr_de) == en_specs);

        // Glossary forbidden forms check.
        const std::string en(en_fr), fr(tr_fr), it(tr_it), ja(tr_ja), es(tr_es), de(tr_de);
        CHECK(!contains_ci(en, "full screen"));
        CHECK(!contains_ci(en, "savestate"));
        CHECK(en.find("«") == std::string::npos && en.find("»") == std::string::npos);

        CHECK(!contains_ci(fr, "savestate"));
        CHECK(fr.find("anticrénelage") == std::string::npos);

        CHECK(!contains_ci(it, "schermo largo") && !contains_ci(it, "schermo ampio"));
        CHECK(!contains_ci(it, "la 3d"));
        CHECK(it.find("Ibrida") == std::string::npos && it.find("Cubica") == std::string::npos);
        CHECK(!contains_ci(it, "savestate"));
        CHECK(!contains_ci(it, "avanti veloce"));
        CHECK(!contains_ci(it, "menu di pausa"));
        CHECK(!contains_ci(it, "sincronia verticale"));

        CHECK(ja.find("ワイド画面") == std::string::npos);
        CHECK(ja.find("オート") == std::string::npos);
        CHECK(ja.find("ゲームパッド") == std::string::npos);
        CHECK(ja.find("まだ未対応") == std::string::npos);
        CHECK(ja.find("セーブステート") == std::string::npos);

        CHECK(!contains_ci(es, "savestate"));
        CHECK(!contains_ci(es, "gamepad"));
        CHECK(es.find("...") == std::string::npos);

        CHECK(!contains_ci(de, "savestate"));
        CHECK(!contains_ci(de, "gamepad"));
        CHECK(de.find("...") == std::string::npos);
    }
}

static void test_runtime_lookup_and_canonical_terms() {
    using namespace frontend::ui;

    struct Expected {
        const char *en;
        const char *fr;
        const char *it;
        const char *ja;
        const char *es;
        const char *de;
    };
    const Expected canonical[] = {
        {"Fullscreen", "Plein écran", "Schermo intero", "フルスクリーン", "Pantalla completa", "Vollbild"},
        {"Widescreen", "Écran large", "Schermo panoramico", "ワイドスクリーン", "Pantalla panorámica", "Breitbild"},
        {"VSync", "Synchro verticale", "VSync", "垂直同期", "Sincronización vertical", "VSync"},
        {"Auto", "Auto", "Auto", "自動", "Auto", "Auto"},
        {"On", "Activé", "Attivo", "オン", "Activado", "Ein"},
        {"Off", "Désactivé", "Disattivo", "オフ", "Desactivado", "Aus"},
        {"3D resolution", "Résolution 3D", "Risoluzione 3D", "3D解像度", "Resolución 3D", "3D-Auflösung"},
        {"Original 3DS", "3DS d'origine", "3DS originale", "3DSオリジナル", "3DS original", "Original-3DS"},
        {"Original DS", "DS d'origine", "DS originale", "DSオリジナル", "DS original", "Original-DS"},
        {"Screen filter", "Filtre d'écran", "Filtro schermo", "画面フィルター", "Filtro de pantalla", "Bildschirmfilter"},
        {"Renderer", "Moteur de rendu", "Motore di rendering", "レンダラー", "Motor de renderizado", "Renderer"},
        {"Screen layout", "Disposition des écrans", "Disposizione degli schermi", "画面レイアウト", "Disposición de pantallas", "Bildschirmanordnung"},
        {"Hybrid", "Hybride", "Ibrido", "ハイブリッド", "Híbrido", "Hybrid"},
        {"Cubic", "Cubique", "Cubico", "キュービック", "Cúbico", "Kubisch"},
        {"Quick save", "Sauvegarde rapide", "Salvataggio rapido", "クイックセーブ", "Guardado rápido", "Schnellspeicherung"},
        {"Restart", "Redémarrer", "Riavvia", "再起動", "Reiniciar", "Neu starten"},
        {"Pause menu", "Menu pause", "Menu pausa", "ポーズメニュー", "Menú de pausa", "Pausenmenü"},
        {"Controller", "Manette", "Controller", "コントローラー", "Mando", "Controller"},
        {"Button icons", "Icônes des boutons", "Icone dei pulsanti", "ボタンアイコン", "Iconos de botones", "Tastensymbole"},
        {"Cursor speed", "Vitesse du curseur", "Velocità del cursore", "カーソル速度", "Velocidad del cursor", "Zeigergeschwindigkeit"},
        {"Achievement notifications", "Notifications de succès", "Notifiche obiettivi", "実績通知", "Notificaciones de logros", "Erfolgsbenachrichtigungen"},
        {"Press a key…", "Appuie sur une touche…", "Premi un tasto…", "キーを押してください…", "Pulsa una tecla…", "Taste drücken…"},
        {"ZL", "ZL", "ZL", "ZL", "ZL", "ZL"},
        {"ZR", "ZR", "ZR", "ZR", "ZR", "ZR"},
    };

    for (const Expected &e : canonical) {
        set_language_code("en");
        CHECK(std::strcmp(language_code(), "en") == 0);
        CHECK(std::strcmp(L(e.en), e.en) == 0);

        set_language_code("fr-FR");
        CHECK(std::strcmp(language_code(), "fr") == 0);
        CHECK(std::strcmp(L(e.en), e.fr) == 0);

        set_language_code("it");
        CHECK(std::strcmp(language_code(), "it") == 0);
        CHECK(std::strcmp(L(e.en), e.it) == 0);

        set_language_code("ja-JP");
        CHECK(std::strcmp(language_code(), "ja") == 0);
        CHECK(std::strcmp(L(e.en), e.ja) == 0);

        set_language_code("es-ES");
        CHECK(std::strcmp(language_code(), "es") == 0);
        CHECK(std::strcmp(L(e.en), e.es) == 0);

        set_language_code("de-DE");
        CHECK(std::strcmp(language_code(), "de") == 0);
        CHECK(std::strcmp(L(e.en), e.de) == 0);
    }

    // Null, unknown keys, and unsupported language codes fall back cleanly without crashing.
    CHECK(std::strcmp(L(nullptr), "") == 0);
    CHECK(std::strcmp(L("__unknown_key__"), "__unknown_key__") == 0);
    for (const char *code : {"", "sv", "auto", "-"}) {
        set_language_code(code);
        CHECK(std::strcmp(language_code(), "en") == 0);
    }
}

// The languages players translated: any way to write the code, English for what they lack, their credits.
static void test_community_languages() {
    using namespace frontend::ui;
    const auto languages = frontend::ui::languages();
    CHECK(languages.size() >= 8);
    CHECK(std::strcmp(languages[0].code, "en") == 0 && languages[0].texts.empty());
    const char *project[] = {"en", "fr", "it", "ja", "es", "de"};
    for (size_t n = 0; n < languages.size(); n++) {
        const ntr::UiLanguage &l = languages[n];
        CHECK(l.name[0] != 0);
        CHECK((l.authors[0] == 0) == (n < std::size(project)));
        if (n < std::size(project)) CHECK(std::strcmp(l.code, project[n]) == 0);
        for (size_t i = 0; i < l.texts.size(); i++) {
            if (i > 0) CHECK(std::strcmp(l.texts[i - 1].en, l.texts[i].en) < 0);
            CHECK(l.texts[i].tr[0] != 0);
            if (n >= std::size(project) && !std::strstr(l.texts[i].en, "%Y"))
                CHECK(extract_printf_specs(l.texts[i].tr) == extract_printf_specs(l.texts[i].en));
        }
        set_language_code(l.code);
        CHECK(std::strcmp(language_code(), l.code) == 0);
    }
    for (const char *code : {"pt-BR", "pt-br", "pt_BR.UTF-8", "pt", "pt-PT"}) {
        set_language_code(code);
        CHECK(std::strcmp(language_code(), "pt-BR") == 0);
    }
    CHECK(std::strcmp(L("Language"), "Idioma") == 0);
    CHECK(std::strcmp(L_in("pl", "Language"), "Język") == 0);
    CHECK(std::strcmp(L("__missing__"), "__missing__") == 0);
    CHECK(std::strcmp(L_file("Language"), "Idioma") == 0);
    CHECK(std::strcmp(L_file(nullptr), "") == 0);
    // the project's languages have their own words in the data files: nothing to look up
    set_language_code("fr");
    CHECK(std::strcmp(L_file("Language"), "Language") == 0);
    set_language_code("en");
}

int main() {
    test_catalogue_order_parity_and_glossary();
    test_runtime_lookup_and_canonical_terms();
    test_community_languages();
    std::printf("test_ui_lang: all checks passed\n");
    return 0;
}
