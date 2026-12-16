#include "ui_lang.h"

#include "ui_lang_fr.h"
#include "ui_lang_it.h"
#include "ui_lang_ja.h"

#include <atomic>
#include <cstring>
#include <span>

namespace frontend::ui {

namespace {

enum class Lang { En, Fr, It, Ja };

std::atomic<Lang> g_lang{Lang::En};

struct ExtraText {
    const char *en;
    const char *fr;
    const char *it;
    const char *ja;
};

// 3DS-specific strings not present in the DS catalogue.
constexpr ExtraText kExtra[] = {
    {"Playing", "En jeu", "In gioco", "プレイ中"},
    {"Paused", "En pause", "In pausa", "一時停止中"},
    {"Resume", "Reprendre", "Riprendi", "再開"},
    {"Restart", "Redémarrer", "Riavvia", "再起動"},
    {"Quit", "Quitter", "Esci", "終了"},
    {"Display", "Affichage", "Schermo", "表示"},
    {"Sound", "Son", "Audio", "サウンド"},
    {"Controls", "Commandes", "Comandi", "操作"},
    {"General", "Général", "Generale", "一般"},
    {"Fullscreen", "Plein écran", "Schermo intero", "フルスクリーン"},
    {"VSync", "Synchro verticale", "VSync", "垂直同期"},
    {"Widescreen", "Écran large", "Schermo ampio", "ワイドスクリーン"},
    {"Screen layout", "Disposition des écrans", "Disposizione schermi", "画面レイアウト"},
    {"Hybrid", "Hybride", "Ibrido", "ハイブリッド"},
    {"Stacked", "Empilés", "Impilati", "上下"},
    {"Side by side", "Côte à côte", "Affiancati", "左右"},
    {"Single screen", "Un seul écran", "Schermo singolo", "単一画面"},
    {"Swap screens", "Inverser les écrans", "Scambia schermi", "画面入替"},
    {"Small screen", "Petit écran", "Schermo piccolo", "小画面"},
    {"Smart layout", "Disposition adaptative", "Layout adattivo", "自動レイアウト"},
    {"3D resolution", "Résolution 3D", "Risoluzione 3D", "3D解像度"},
    {"Native 3DS (400x240)", "3DS d'origine (400x240)", "3DS originale (400x240)", "3DSオリジナル (400x240)"},
    {"Screen filter", "Filtre d'écran", "Filtro schermo", "画面フィルター"},
    {"Pixel", "Pixel", "Pixel", "ピクセル"},
    {"Smooth", "Lissé", "Morbido", "スムース"},
    {"Sharp", "Net", "Nitido", "シャープ"},
    {"60 FPS interpolation", "Interpolation 60 ips", "Interpolazione 60 fps", "60 FPS補間"},
    {"GPU renderer", "Rendu GPU", "Renderer GPU", "GPUレンダラー"},
    {"HUD size", "Taille du HUD", "Dimensione HUD", "HUDサイズ"},
    {"Camera zoom", "Zoom caméra", "Zoom telecamera", "カメラズーム"},
    {"Volume", "Volume", "Volume", "音量"},
    {"Mute", "Couper le son", "Muto", "ミュート"},
    {"Mute in background", "Couper le son hors fenêtre", "Silenzia in background", "バックグラウンドで消音"},
    {"Mono audio", "Son mono", "Audio mono", "モノラル音声"},
    {"Audio buffering", "Mémoire tampon audio", "Buffer audio", "オーディオバッファ"},
    {"Low", "Faible", "Basso", "低"},
    {"Normal", "Normal", "Normale", "標準"},
    {"High", "Élevé", "Alto", "高"},
    {"Interface language", "Langue de l'interface", "Lingua interfaccia", "表示言語"},
    {"Console language", "Langue de la console 3DS", "Lingua console 3DS", "3DS本体言語"},
    {"Button icons", "Icônes des boutons", "Icone pulsanti", "ボタンアイコン"},
    {"Keyboard", "Clavier", "Tastiera", "キーボード"},
    {"Gamepad", "Manette", "Controller", "コントローラー"},
    {"Shortcuts", "Raccourcis", "Scorciatoie", "ショートカット"},
    {"Reset controls", "Réinitialiser les commandes", "Ripristina comandi", "操作を初期化"},
    {"Press a key or Esc to cancel...", "Appuyez sur une touche (Échap pour annuler)...",
     "Premi un tasto (Esc per annullare)...", "キーを押してください (Escでキャンセル)..."},
    {"Press a button or Esc to cancel...", "Appuyez sur un bouton (Échap pour annuler)...",
     "Premi un pulsante (Esc per annullare)...", "ボタンを押してください (Escでキャンセル)..."},
    {"Circle Pad Up", "Pad circulaire haut", "Pad scorrevole su", "スライドパッド上"},
    {"Circle Pad Down", "Pad circulaire bas", "Pad scorrevole giù", "スライドパッド下"},
    {"Circle Pad Left", "Pad circulaire gauche", "Pad scorrevole sinistra", "スライドパッド左"},
    {"Circle Pad Right", "Pad circulaire droite", "Pad scorrevole destra", "スライドパッド右"},
    {"D-Pad Up", "Croix haut", "Croce su", "十字ボタン上"},
    {"D-Pad Down", "Croix bas", "Croce giù", "十字ボタン下"},
    {"D-Pad Left", "Croix gauche", "Croce sinistra", "十字ボタン左"},
    {"D-Pad Right", "Croix droite", "Croce destra", "十字ボタン右"},
    {"Pause menu", "Menu pause", "Menu pausa", "ポーズメニュー"},
    {"Screenshot", "Capture d'écran", "Screenshot", "スクリーンショット"},
    {"Takes effect on restart", "Pris en compte au redémarrage", "Attivo al riavvio", "再起動後に反映"},
    {"Auto", "Auto", "Auto", "自動"},
    {"On", "Activé", "Attivo", "オン"},
    {"Off", "Désactivé", "Disattivato", "オフ"},
    {"Clear", "Effacer", "Cancella", "クリア"},
    {"Navigate", "Naviguer", "Naviga", "移動"},
    {"Select", "Valider", "Seleziona", "決定"},
    {"Back", "Retour", "Indietro", "戻る"},
};

std::span<const ntr::UiText> catalogue(Lang l) {
    switch (l) {
    case Lang::Fr: return ntr::kUiFrench;
    case Lang::It: return ntr::kUiItalian;
    case Lang::Ja: return ntr::kUiJapanese;
    default: return {};
    }
}

const char *lookup_catalogue(Lang l, const char *en) {
    const std::span<const ntr::UiText> table = catalogue(l);
    const ntr::UiText *lo = table.data();
    size_t count = table.size();
    while (count > 0) {
        size_t half = count / 2;
        int c = std::strcmp(lo[half].en, en);
        if (c == 0) return lo[half].tr;
        if (c < 0) {
            lo += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    return nullptr;
}

} // namespace

void set_language_code(const std::string &code) {
    if (code.rfind("fr", 0) == 0) g_lang.store(Lang::Fr, std::memory_order_relaxed);
    else if (code.rfind("it", 0) == 0) g_lang.store(Lang::It, std::memory_order_relaxed);
    else if (code.rfind("ja", 0) == 0) g_lang.store(Lang::Ja, std::memory_order_relaxed);
    else g_lang.store(Lang::En, std::memory_order_relaxed);
}

const char *language_code() {
    switch (g_lang.load(std::memory_order_relaxed)) {
    case Lang::Fr: return "fr";
    case Lang::It: return "it";
    case Lang::Ja: return "ja";
    default: return "en";
    }
}

const char *L(const char *en) {
    if (!en) return "";
    Lang l = g_lang.load(std::memory_order_relaxed);
    if (l == Lang::En) return en;
    for (const ExtraText &e : kExtra) {
        if (std::strcmp(e.en, en) == 0) {
            switch (l) {
            case Lang::Fr: return e.fr;
            case Lang::It: return e.it;
            case Lang::Ja: return e.ja;
            default: return en;
            }
        }
    }
    if (const char *tr = lookup_catalogue(l, en)) return tr;
    return en;
}

} // namespace frontend::ui
